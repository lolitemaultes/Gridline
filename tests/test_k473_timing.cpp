// Gridline - K-473 S3: a plugin in its own process keeps time with the sound card.
//   T-L1  a sandboxed effect's latency goes 300 -> 50 -> 300; delay compensation follows, and a latent path
//         beside a parallel inverted one cancels exactly at the master, through the sandbox (as test_pdc 1.).
//   T-L2  a plugin that takes far longer than the block (slow:<us>) at 64 / 128 / 256 frames: no call into
//         it outlasts its budget (0.8 of the block), so the mix keeps up and only that plugin goes silent;
//         the misses are counted for the plugin report.
//   T-L3  offline (export) the same slow plugin is waited for: the render is bit-identical to the plugin
//         inside Gridline.
//   T-L5  ("ticks", Linux; K-830) T-L2 with poll()'s time-outs ending on 10 ms ticks, as NetBSD's and OpenBSD's kernels
//         end them; a plugin that keeps time is still waited for asleep there; two late plugins at once; a late one
//         with one processor for all. In the usual run nothing is ever watched for awake (0 blocks) on other systems.
//   gridline_tests_k473_timing [ticks]
//   T-L4  the real-time request travels over the pipe (no shared-memory change; test_k323_bridge32_abi
//         pins the block layout).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "fixtures/TestSong.h"
#include "core/Document.h"
#include "core/PluginParams.h"
#include "core/Project.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Effects.h"
#include "engine/Program.h"
#include "host/Backend.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/PluginReport.h"
#include "host/PluginScan.h"
#include "host/sandbox/Sandbox.h"
#if !defined(_WIN32)
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#endif
#if defined(__APPLE__)
#include <pthread/qos.h>
#include <sys/event.h>
#include <unistd.h>
#endif
#ifdef _WIN32
namespace {
int setenv(const char* n, const char* v, int) { return _putenv_s(n, v); }
int unsetenv(const char* n) { return _putenv_s(n, ""); }
}  // namespace
#endif

using namespace gl;

#if defined(__linux__)
// T-L5: takes poll()'s place in this program. A time-out ends on a tick and a tick late, as NetBSD's: 4 ms take 10 to 20.
static bool gTicks = false;
extern "C" int poll(pollfd* fds, nfds_t n, int ms) {
  timespec left{ms / 1000, (ms % 1000) * 1000000L};
  if (gTicks && ms > 0) {
    constexpr int64_t kTick = 10'000'000;
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    const int64_t at = now.tv_sec * int64_t{1'000'000'000} + now.tv_nsec, ticks = (ms * int64_t{1'000'000} + kTick - 1) / kTick + 1;
    const int64_t wait = (at / kTick + ticks) * kTick - at;
    left.tv_sec = static_cast<time_t>(wait / 1'000'000'000), left.tv_nsec = static_cast<long>(wait % 1'000'000'000);
  }
  return ppoll(fds, n, ms < 0 ? nullptr : &left, nullptr);
}
#endif

namespace {

const std::string kClapBundle = GRIDLINE_CLAP_TESTPLUG;
const std::string kClapGain = "clap:org.gridline.test.gain";
constexpr double kSr = 44100;

bool registerBundle(const char* format, const std::string& bundle) {
  const host::Format* f = host::findFormat(format);
  host::ScanResult r = f ? f->scanInProcess(bundle) : host::ScanResult{};
  if (r.ok) host::registerScanResult(r);
  return r.ok;
}

// Two kicks on inserts 1 and 2; insert 2 is inverted, so the master is silent once both line up.
Song twinSong() {
  Document d(makeEmptySong());
  d.setParam(songParam(SongParam::Tempo), 120.0, false);
  const Song& s = d.song();
  ObjectId pat = s.patterns[0].id;
  ObjectId a = d.addChannel("a", "gl.kick");
  ObjectId b = d.addChannel("b", "gl.kick");
  d.routeChannel(a, s.mixer[1].id);
  d.routeChannel(b, s.mixer[2].id);
  for (int st = 0; st < 16; ++st) {
    d.setStep(pat, a, st, 120);
    d.setStep(pat, b, st, 120);
  }
  d.addClip(pat, 0, 0);
  Song out = d.song();
  for (auto& c : out.channels)
    if (c.plugin.type == "gl.kick" && c.plugin.params.size() > pp::KickClick) c.plugin.params[pp::KickClick] = 0.f;
  out.mixer[2].invertPolarity = true;
  return out;
}

float peak(const std::vector<float>& x, size_t from = 0) {
  float p = 0;
  for (size_t i = from; i < x.size(); ++i) p = std::max(p, std::fabs(x[i]));
  return p;
}

struct Runner {
  ProgramBuilder builder;
  AudioEngine engine;
  explicit Runner(const Song& s, bool offline) : engine(kSr) {
    builder.setSampleRate(kSr);
    builder.setPdc(true);
    engine.setOffline(offline);
    engine.setThreads(1);
    engine.setProgram(builder.build(s));
    engine.setMode(PlayMode::Pattern);
    engine.setPattern(s.patterns[0].id);
    engine.play();
  }
  void run(std::vector<float>& L, std::vector<float>& R, int frames, int block = 256) {
    std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block));
    for (int done = 0; done < frames; done += block) {
      const int n = std::min(block, frames - done);
      engine.process(l.data(), r.data(), n);
      L.insert(L.end(), l.begin(), l.begin() + n);
      R.insert(R.end(), r.begin(), r.begin() + n);
    }
  }
};

host::HostedInstance* gainOn(Runner& run, const Song& s) {
  auto rt = run.builder.effectRuntime(s.mixer[1].id, 0);
  return rt && rt->fx ? host::hostedInstance(rt->fx.get()) : nullptr;
}

// T-L1
void latencyFollows() {
  setenv("GRIDLINE_TEST_GAIN_LATENCY", "300:50", 1);
  host::setRunInSandbox(kClapGain, true);
  Song s = twinSong();
  s.mixer[1].slots[0].plugin = defaultPluginState(kClapGain);
  Runner run(s, true);
  host::HostedInstance* hi = gainOn(run, s);
  expect(hi && hi->sandboxed(), "T-L1: the effect runs in its own process");
  if (!hi) return;
  std::vector<float> L, R;
  run.run(L, R, 22050);
  const auto p = run.engine.program();
  expect(p && p->outputLatency == 300, ("T-L1: latency 300 reported through the sandbox (output latency " + std::to_string(p ? p->outputLatency : -1) + ")").c_str());
  expect(peak(L) == 0.f && peak(R) == 0.f, "T-L1: latent sandboxed path and parallel path cancel exactly (300)");
  // Long on: the plugin asks for a restart, its latency becomes 50, the program is built again for it.
  auto settle = [&](float longOn, int want, const char* what) {
    s.mixer[1].slots[0].plugin.params[2] = longOn;
    run.engine.setProgram(run.builder.build(s));
    bool changed = false;
    for (int k = 0; k < 200 && !changed; ++k) {
      std::vector<float> l, r;
      run.run(l, r, 256);
      host::UiUpdate u;
      hi->pumpUi(u);
      changed = run.builder.latencyChanged();
    }
    expect(changed, (std::string("T-L1: ") + what + ": the latency change reaches the program").c_str());
    run.engine.setProgram(run.builder.build(s));
    hi = gainOn(run, s);
    const auto q = run.engine.program();
    expect(q && q->outputLatency == want, (std::string("T-L1: ") + what + ": delay compensation follows (output latency " + std::to_string(q ? q->outputLatency : -1) + ")").c_str());
    std::vector<float> l, r;
    run.run(l, r, 22050);
    // (the first second after a restart holds what was in flight; from then on the paths line up again)
    expect(peak(l, 8192) == 0.f && peak(r, 8192) == 0.f, (std::string("T-L1: ") + what + ": the paths cancel exactly again").c_str());
  };
  settle(1.f, 50, "300 -> 50");
  if (hi) settle(0.f, 300, "50 -> 300");
  host::setRunInSandbox(kClapGain, false);
  unsetenv("GRIDLINE_TEST_GAIN_LATENCY");
}

#if !defined(_WIN32)
// How late waits of 4 ms end on this thread, in ms: the middle and the worst of 25.
template <class Wait>
std::string lateness(Wait wait) {
  std::vector<double> late;
  for (int k = 0; k < 25; ++k) {
    const auto t0 = std::chrono::steady_clock::now();
    wait();
    late.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() - 4.0);
  }
  std::sort(late.begin(), late.end());
  char b[64];
  std::snprintf(b, sizeof b, "%.2f / %.2f", late[late.size() / 2], late.back());
  return b;
}
#endif
// Printed when calls were late, so that a red run on a computer nobody here has names its cause: is it this system's
// waits that end late, or is this thread not let run?
void sayWhy(std::vector<double> over) {  // (seconds past the budget, of the late calls)
  std::sort(over.begin(), over.end());
  std::printf("# T-L2: the late calls end past the budget by %.2f to %.2f ms, %.2f in the middle; %u processors\n", over.front() * 1e3,
              over.back() * 1e3, over[over.size() / 2] * 1e3, std::thread::hardware_concurrency());
#if !defined(_WIN32)
  int policy = 0;
  sched_param sp{};
  pthread_getschedparam(pthread_self(), &policy, &sp);
  std::printf("# T-L2: thread policy %d, priority %d; a wait of 4 ms ends late by (middle / worst): poll %s", policy, sp.sched_priority,
              lateness([] { ::poll(nullptr, 0, 4); }).c_str());
#if defined(__APPLE__)
  if (const int q = ::kqueue(); q >= 0) {
    std::printf(", critical timer %s", lateness([q] {
                  struct kevent set, got;
                  EV_SET(&set, 1, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_CRITICAL, 4, nullptr);
                  ::kevent(q, &set, 1, &got, 1, nullptr);
                }).c_str());
    ::close(q);
  }
  std::printf(", quality of service %#x", static_cast<unsigned>(qos_class_self()));
#endif
  double load[1] = {0};
  if (::getloadavg(load, 1) == 1) std::printf("; load %.1f", load[0]);
  std::printf("\n");
#endif
}

// macOS: while it lives, this thread has the scheduling of the one Gridline's sound comes from there (SDL's: round
// robin, priority 45), so that the calls are timed as the program makes them and not at an ordinary thread's priority.
struct AsAudioThread {
#if defined(__APPLE__)
  int policy = 0;
  sched_param before{};
  bool had = pthread_getschedparam(pthread_self(), &policy, &before) == 0;
  AsAudioThread() {
    sched_param sp = before;
    sp.sched_priority = 45;
    if (had && pthread_setschedparam(pthread_self(), SCHED_RR, &sp) != 0) std::printf("# the audio thread's priority was refused\n");
  }
  ~AsAudioThread() {
    if (had) pthread_setschedparam(pthread_self(), policy, &before);
  }
#else
  AsAudioThread() {}
#endif
};

// T-L2 and T-L4: real time, a plugin far slower than the block.
void slowPluginKeepsTime() {
  setenv("GRIDLINE_TEST_PLUGIN_FAULT", "slow:20000", 1);  // 20 ms a block, longer than any of these blocks
  host::setRunInSandbox(kClapGain, true);
  for (int block : {64, 128, 256})
    for (int attempt = 0; attempt < 2; ++attempt) {  // (one more try when the machine held the test back)
    auto fx = createEffect(kClapGain);
    host::HostedInstance* hi = fx ? host::hostedInstance(fx.get()) : nullptr;
    expect(hi && hi->sandboxed(), ("T-L2: " + std::to_string(block) + " frames: the slow effect runs in its own process").c_str());
    if (!hi) continue;
    PluginState st = defaultPluginState(kClapGain);
    fx->prepareHost(st, kSr);
    host::Backend::SandboxStats s0;
    expect(hi->backend()->sandboxStats(s0) && s0.realtimeAsked, "T-L4: its process was asked over the pipe to play in real time");
    ProcessContext c;
    c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = false;
    std::vector<float> L(static_cast<size_t>(block), 0.1f), R(static_cast<size_t>(block), 0.1f);
    const double blockSec = block / kSr, budget = 0.8 * blockSec;
    double worst = 0;
    int over = 0;
    const int calls = 200;
    const AsAudioThread asAudio;
    std::vector<double> late;  // the calls counted in `over`: how far past the budget
    for (int k = 0; k < calls; ++k) {
      std::fill(L.begin(), L.end(), 0.1f), std::fill(R.begin(), R.end(), 0.1f);
      const auto t0 = std::chrono::steady_clock::now();
      fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), block);
      const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      worst = std::max(worst, took);
      // (a loaded test machine can hold any thread back now and then; the budget itself is what counts)
      if (took > budget + 0.002) ++over, late.push_back(took - budget);
      std::this_thread::sleep_until(t0 + std::chrono::duration<double>(blockSec));  // the sound card's pace
    }
    host::Backend::SandboxStats st1;
    hi->backend()->sandboxStats(st1);
    char why[200];
    std::snprintf(why, sizeof why, "T-L2: %d frames: no call outlasts the budget %.2f ms (worst %.2f ms, %d of %d over)", block, budget * 1e3, worst * 1e3, over,
                  calls);
    if (over > calls / 50) sayWhy(late);
    if (over > calls / 50 && attempt == 0) {
      std::printf("# %s: tried again\n", why);
      continue;
    }
    expect(over <= calls / 50, why);
    std::snprintf(why, sizeof why, "T-L2: %d frames: the late blocks are counted (%u missed of %u sent, budget %.2f ms)", block, st1.missed, st1.blocks,
                  st1.budgetUs / 1000.0);
    expect(st1.missed >= 3 && st1.missed <= st1.blocks && st1.budgetUs <= static_cast<uint32_t>(budget * 1e6) + 1, why);
    break;
  }
  host::setRunInSandbox(kClapGain, false);
  unsetenv("GRIDLINE_TEST_PLUGIN_FAULT");
}

#if defined(__linux__)
// T-L5: a plugin that takes 300 us of a 256-frame block keeps time: this thread sleeps until its answer, slow tick or not.
void promptPluginIsSleptFor() {
  setenv("GRIDLINE_TEST_PLUGIN_FAULT", "slow:300", 1);
  host::setRunInSandbox(kClapGain, true);
  auto fx = createEffect(kClapGain);
  host::HostedInstance* hi = fx ? host::hostedInstance(fx.get()) : nullptr;
  expect(hi && hi->sandboxed(), "T-L5: a plugin that keeps time runs in its own process");
  if (hi) {
    PluginState st = defaultPluginState(kClapGain);
    fx->prepareHost(st, kSr);
    ProcessContext c;
    c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = false;
    std::vector<float> L(256, 0.1f), R(256, 0.1f);
    uint64_t looks = 0;
    for (int k = 0; k < 220; ++k) {
      if (k == 20) looks = host::sandboxTestLooks();
      const auto t0 = std::chrono::steady_clock::now();
      fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 256);
      std::this_thread::sleep_until(t0 + std::chrono::microseconds(5805));
    }
    const double each = static_cast<double>(host::sandboxTestLooks() - looks) / 200;
    host::Backend::SandboxStats s;
    hi->backend()->sandboxStats(s);
    char why[160];
    std::snprintf(why, sizeof why, "T-L5: it is waited for asleep (%.1f looks a block, %u of %u missed)", each, s.missed, s.blocks);
    expect(each < 10, why);
    expect(s.missed > 0 || host::sandboxTestWatched() == 0, "T-L5: ... and never watched for awake");
  }
  host::setRunInSandbox(kClapGain, false);
  unsetenv("GRIDLINE_TEST_PLUGIN_FAULT");
}
// T-L5: `plugins` late plugins at 128 frames, each called from a thread of its own as the engine's threads do; how many of
// their 200 calls each ended more than 2 ms past the budget.
std::vector<int> lateTogether(int plugins) {
  setenv("GRIDLINE_TEST_PLUGIN_FAULT", "slow:20000", 1);
  host::setRunInSandbox(kClapGain, true);
  std::vector<std::unique_ptr<Effect>> fx;
  PluginState st = defaultPluginState(kClapGain);
  for (int k = 0; k < plugins; ++k) {
    fx.push_back(createEffect(kClapGain));
    fx.back()->prepareHost(st, kSr);
  }
  std::vector<int> over(static_cast<size_t>(plugins), 0);
  std::vector<std::thread> threads;
  for (int k = 0; k < plugins; ++k)
    threads.emplace_back([&, k] {
      ProcessContext c;
      c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = false;
      std::vector<float> L(128, 0.1f), R(128, 0.1f);
      for (int n = 0; n < 200; ++n) {
        const auto t0 = std::chrono::steady_clock::now();
        fx[static_cast<size_t>(k)]->processAux(st, ChannelAux{}, c, L.data(), R.data(), 128);
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() > 0.8 * 128 / kSr + 0.002) ++over[static_cast<size_t>(k)];
        std::this_thread::sleep_until(t0 + std::chrono::duration<double>(128 / kSr));
      }
    });
  for (std::thread& t : threads) t.join();
  host::setRunInSandbox(kClapGain, false);
  unsetenv("GRIDLINE_TEST_PLUGIN_FAULT");
  return over;
}
void lateOnesTogether() {
  if (std::thread::hardware_concurrency() < 4) {  // (two threads look, two processes compute; with fewer one of them sleeps as before)
    std::printf("# T-L5: two late plugins at once: not measured with %u processors\n", std::thread::hardware_concurrency());
    return;
  }
  for (int attempt = 0; attempt < 4; ++attempt) {
    const std::vector<int> over = lateTogether(2);
    const std::string why = "T-L5: two late plugins at once: no call outlasts the budget (" + std::to_string(over[0]) + " and " + std::to_string(over[1]) + " of 200 over)";
    const bool ok = over[0] <= 4 && over[1] <= 4;
    if (!ok && attempt < 3) {  // (this thread has no priority: about one run in 30 loses its processor to a plugin, without ticks too)
      std::printf("# %s: tried again\n", why.c_str());
      continue;
    }
    expect(ok, why.c_str());
    break;
  }
}
// T-L5: with one processor nobody watches awake (the plugin's process would not get it): the wait sleeps as before.
void lateOnOneProcessor() {
  cpu_set_t all, one;
  CPU_ZERO(&one);
  if (sched_getaffinity(0, sizeof all, &all) != 0) return;
  for (int k = 0; k < CPU_SETSIZE && CPU_COUNT(&one) == 0; ++k)
    if (CPU_ISSET(k, &all)) CPU_SET(k, &one);
  sched_setaffinity(0, sizeof one, &one);
  host::sandboxTestProcessors(1);
  const uint64_t before = host::sandboxTestWatched();
  const int over = lateTogether(1)[0];
  const std::string why = "T-L5: with one processor a late plugin is slept for, as before (" + std::to_string(over) + " of 200 calls over)";
  expect(host::sandboxTestWatched() == before, why.c_str());
  host::sandboxTestProcessors(0);
  sched_setaffinity(0, sizeof all, &all);
}
#endif

// T-L3
void offlineExportIdentical() {
  setenv("GRIDLINE_TEST_PLUGIN_FAULT", "slow:3000", 1);
  Song s = twinSong();
  s.mixer[2].invertPolarity = false;
  s.mixer[1].slots[0].plugin = defaultPluginState(kClapGain);
  s.mixer[1].slots[0].plugin.params[0] = 0.7f;  // level, so the plugin changes the sound
  auto render = [&](bool sandboxed) {
    host::setRunInSandbox(kClapGain, sandboxed);
    Runner run(s, true);
    host::HostedInstance* hi = gainOn(run, s);
    expect(hi && hi->sandboxed() == sandboxed, sandboxed ? "T-L3: the slow effect runs in its own process" : "T-L3: the slow effect runs inside Gridline");
    std::vector<float> L, R;
    run.run(L, R, 44100, 512);
    L.insert(L.end(), R.begin(), R.end());
    return L;
  };
  const std::vector<float> inside = render(false), own = render(true);
  expect(peak(inside) > 0.05f, "T-L3: the fixture makes sound");
  size_t diff = 0;
  for (size_t i = 0; i < inside.size() && i < own.size(); ++i) diff += inside[i] != own[i];
  expect(inside.size() == own.size() && diff == 0, ("T-L3: offline render bit-identical in its own process (" + std::to_string(diff) + " samples differ)").c_str());
  host::setRunInSandbox(kClapGain, false);
  unsetenv("GRIDLINE_TEST_PLUGIN_FAULT");
}

// The plugin report shows the late blocks of a plugin in its own process.
void reportCountsLateBlocks() {
  host::report::Row r;
  r.lateBlocks = 3;
  expect(host::report::healthText(r).find('3') != std::string::npos, "report: late blocks are in its health text");
  r.lateBlocks = 0;
  expect(host::report::healthText(r).empty(), "report: nothing to say without late blocks");
}

}  // namespace

int main(int argc, char** argv) {
  gl::test::hermeticTestEnv("k473_timing");
  host::setChildExecutable(GRIDLINE_CLI_EXE);
  expect(registerBundle("clap", kClapBundle), "the CLAP test bundle registers");
#if defined(__linux__)
  if (argc > 1 && std::string(argv[1]) == "ticks") {
    gTicks = true;
    host::sandboxTestMeasureWaits();
    const auto t0 = std::chrono::steady_clock::now();
    ::poll(nullptr, 0, 4);
    const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    expect(took >= 9.9, ("T-L5: a time-out of 4 ms ends on a slow tick here (after " + std::to_string(took) + " ms)").c_str());
    promptPluginIsSleptFor();
    std::printf("# T-L5: measured: time-outs end up to %d ms late here\n", host::sandboxCoarseWaitMs());
    expect(host::sandboxCoarseWaitMs() > 0, "T-L5: the slow tick is noticed");
    slowPluginKeepsTime();
    expect(host::sandboxTestWatched() > 0, "T-L5: the late plugin was watched for awake");
    lateOnesTogether();
    lateOnOneProcessor();
    return finish();
  }
#endif
  (void)argc, (void)argv;
  latencyFollows();
  slowPluginKeepsTime();
  offlineExportIdentical();
  reportCountsLateBlocks();
  std::printf("# time-outs here end up to %d ms late (0: on time); late plugins were watched for awake in %llu blocks\n", host::sandboxCoarseWaitMs(),
              static_cast<unsigned long long>(host::sandboxTestWatched()));
#if !defined(__NetBSD__) && !defined(__OpenBSD__)
  expect(host::sandboxCoarseWaitMs() == 0 && host::sandboxTestWatched() == 0, "K-830: time-outs end on time here, so nothing is ever watched for awake");
#endif
  return finish();
}
