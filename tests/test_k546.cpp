// Gridline - K-546: what hosting third-party plugins costs, fixed (Phase 2). Uses the heavy CLAP test plugin
// (GridlineHeavy.clap, tests/clap/HeavyPlugin.cpp).
//   park      (fix 1) the engine's threads park when they have nothing to do in a block instead of spinning:
//             P-1  bit-identical output with parking on and off (four tracks, 4 threads, 64 and 256 frames);
//             P-2  threads with nothing to do park and are woken (counts), never left to the timeout alone;
//             P-5  threads parked behind a track that must run on the audio thread are woken when it takes it.
//   parkcpu   (fix 1, perf label: real CPU time, run on an idle machine)
//             P-3  four sandboxed effects waiting on their processes, 4 threads: Gridline's CPU stays within
//                  1.5x (+ 5 points) of the same song on 1 thread (before K-546: about 10x);
//             P-4  four effects inside Gridline on twice as many threads as cores: CPU within 1.5x (+ 5
//                  points) of 1 thread (before: about 10x);
//             P-6  every track kept on the audio thread: the others are not woken for each of them.
//   sandbox   (fix 2) S-1  a plugin in its own process runs with the same float mode as Gridline's own DSP
//             threads (denormals flushed), as it does inside Gridline.
//   sandboxcpu (fix 2, perf label) S-2  a sandboxed plugin that answers in tens of microseconds costs
//             Gridline's audio thread at most 45 us a 64-frame block (before K-546: 54-65, a 50 us spin first).
//   rest      (fix 4) a hosted effect rests while the transport plays, by its reported tail:
//             R-1  silence in and out for longer than its tail and a hold: it is left out (process calls stop),
//                  and the playback is sample-exact against an offline render (which never rests);
//             R-2  an echo that comes back within its reported tail is never cut (tail 2 s, echo 1.5 s);
//             R-3  an unknown tail (no tail extension, no sleep answer) or an infinite one: never left out;
//             R-4  it runs again in the block of a parameter change (wantsBlock), a transport jump, or sound on
//                  its side input; sample-exact;
//             R-5  a hosted instrument in a one-bar loop (2 s, its hold) rests between notes (a loop going
//                  round no longer starts its quiet count over); sample-exact.
//             R-7  (fix 4b) a plugin that makes sound from the transport alone (a burst at beat 1.5 of every 4,
//                  3 s of silence first, nothing coming in): never cut, sample-exact; once heard it never rests;
//             R-8  (fix 4b) a note held through 6 s of silent output (a gated pad): not left out, sample-exact;
//                  a sustain pedal down counts as a note held.
//   restcpu   (fix 4, perf label) R-6  an idle-heavy plugin (300 us a block) on a silent track while playing:
//             Gridline's CPU falls to a fraction (before: every block, about 6 % of a core).
//   rpc       (fix 5) a plugin in its own process, from the UI thread:
//             RP-1 eight automated parameters cost one message a frame (before: a waited-for call each);
//             RP-2 playing with no interface open, it is polled about 10 times a second (before: every frame);
//             RP-3 it rests while playing by its tail too (its tail asked in its process), sample-exact;
//             RP-4 a helper of another protocol version is refused with a clear reason (never a hang);
//             RP-2b stopped with no interface open, it is polled once a second (K-142, kept);
//             RP-6 values set reach it before whatever follows them (its state read or saved, a state loaded);
//             RP-7 values still waiting when its process died, or the instance closes, are dropped, never written.
//   params    PA-1 a VST3 block's parameter queues are found by id (fix 6); PA-2 values are sent once, and all again once prepared;
//   paramscpu PC-1 2048 queues in O(1) each; PC-2 a block with nothing changed costs no more at 2048 parameters (perf).
//   flood     FL-1 more parameter changes in one block than the plugin's list holds: none lost (fix 7);
//             FL-2 one a plugin takes in no block is counted and shown in the plugin report;
//   paramsrace PR-1 prepares on one thread while blocks run on another (for ASan / TSan runs).
//   rpcold    RP-5 a real helper of an older Gridline (K546_OLD_HELPER) is refused cleanly (ctest: Skipped without one).
//   gridline_tests_k546 [park|parkcpu|sandbox|sandboxcpu|rest|restcpu|rpc|all]; K546_SPIN=1 runs the engine's threads as before K-546 (fail-first).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <ctime>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>
#if defined(__linux__)
#include <dirent.h>
#include <sched.h>
#include <fstream>
#include <iterator>
#endif
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif
#include "Check.h"
#include "common/HeavyProbeOf.h"
#include "Hermetic.h"
#include "core/Document.h"
#include "core/PluginParams.h"
#include "core/Platform.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/BenchSongs.h"
#include "engine/Denormals.h"
#include "engine/Effects.h"
#include "engine/Program.h"
#include "host/Backend.h"
#include "host/Dylib.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/PluginReport.h"
#include "host/PluginScan.h"
#include "host/sandbox/Sandbox.h"
#include "host/vst3/Vst3HostObjects.h"
#include "host/vst3/Vst3Editor.h"

#ifdef _WIN32
namespace {
int setenv(const char* n, const char* v, int) { return _putenv_s(n, v); }
int unsetenv(const char* n) { return _putenv_s(n, ""); }
}  // namespace
#endif

using namespace gl;

namespace {

constexpr double kSr = 48000;
const std::string kHeavyFx = "clap:org.gridline.heavy.fx";
const std::string kHeavySynth = "clap:org.gridline.heavy.synth";

[[maybe_unused]] bool spinAsBefore() {  // (its one use is Linux only)
  const char* e = std::getenv("K546_SPIN");
  return e && *e == '1';
}

bool registerHeavy() {
  const host::Format* f = host::findFormat("clap");
  host::ScanResult r = f ? f->scanInProcess(GRIDLINE_CLAP_HEAVYPLUG) : host::ScanResult{};
  if (r.ok) host::registerScanResult(r);
  return r.ok;
}

// Four tracks, each a kick into the heavy effect, playing.
Song fourTracks() {
  Document d(makeEmptySong());
  d.setParam(songParam(SongParam::Tempo), 120.0, false);
  const Song& s = d.song();
  ObjectId pat = s.patterns[0].id;
  for (int t = 0; t < 4; ++t) {
    ObjectId a = d.addChannel("k" + std::to_string(t), "gl.kick");
    d.routeChannel(a, s.mixer[static_cast<size_t>(t + 1)].id);
    for (int st = 0; st < 16; st += 2) d.setStep(pat, a, st, 120);
  }
  d.addClip(pat, 0, 0);
  Song out = d.song();
  for (int t = 1; t <= 4; ++t) out.mixer[static_cast<size_t>(t)].slots[0].plugin = defaultPluginState(kHeavyFx);
  return out;
}

// The same with waits that do not depend on the machine: track 1 has the effect twice, and six tracks after it (twice
// too) can only start when it is through. So three threads wait for track 1, and two while the last of the six run: at least
// one effect's time each, well over what a thread spins before it parks and well under the parking's time-out.
Song unevenTracks() {
  Song s = fourTracks();
  const auto two = [&](int t) {
    for (int k = 0; k < 2; ++k) s.mixer[static_cast<size_t>(t)].slots[static_cast<size_t>(k)].plugin = defaultPluginState(kHeavyFx);
  };
  two(1);
  s.mixer[1].sends.clear();
  for (int t : {5, 6, 7, 8, 9, 10}) two(t), s.mixer[1].sends.push_back({s.mixer[static_cast<size_t>(t)].id, 0.2f, false});
  return s;
}

#if defined(__linux__)
uint64_t schedstat(const std::string& path) {
  std::ifstream f(path);
  unsigned long long ns = 0;
  f >> ns;
  return ns;
}
uint64_t processCpu(int pid) {
  const std::string dir = "/proc/" + std::to_string(pid) + "/task";
  uint64_t sum = 0;
  if (DIR* d = opendir(dir.c_str())) {
    while (dirent* e = readdir(d))
      if (e->d_name[0] != '.') sum += schedstat(dir + "/" + e->d_name + "/schedstat");
    closedir(d);
  }
  return sum;
}
#endif

struct Run {
  std::vector<float> out;
  uint64_t parks = 0, wakes = 0, timeouts = 0;
  uint64_t shared = 0, alone = 0, wakeups = 0;  // blocks shared out over the threads / on one thread; pool threads woken for a block
  double cpuPct = 0;  // Gridline's process, % of one core (Linux)
  double blockMs = 0;  // a block's time, mean
};

// `blocks` blocks of `frames`; paced in real time when `paced` (the CPU then means something).
Run play(const Song& s, int threads, int frames, int blocks, bool parking, bool paced, const std::map<ObjectId, double>& weights = {}) {
  ProgramBuilder b;
  b.setTaskWeights(weights);
  b.setSampleRate(kSr);
  b.setPdc(true);
  AudioEngine e(kSr);
  e.setThreads(threads);
  e.setWorkerParking(parking);
  e.setProgram(b.build(s));
  e.setMode(PlayMode::Pattern);
  e.setPattern(s.patterns[0].id);
  e.play();
  Run r;
  r.out.resize(static_cast<size_t>(frames) * 2 * static_cast<size_t>(blocks));
  const auto period = std::chrono::nanoseconds(static_cast<int64_t>(1e9 * frames / kSr));
  std::vector<float> warm(static_cast<size_t>(frames) * 2);
  for (int k = 0; k < 20; ++k) e.processInterleaved(warm.data(), frames);  // (processes start, the gate settles)
#if defined(__linux__)
  const uint64_t c0 = processCpu(getpid());
#endif
  const uint64_t shared0 = e.parallelBlocks(), alone0 = e.serialBlocks(), wakeups0 = e.workerWakeups();
  const auto t0 = std::chrono::steady_clock::now();
  for (int k = 0; k < blocks; ++k) {
    const auto b0 = std::chrono::steady_clock::now();
    e.processInterleaved(r.out.data() + static_cast<size_t>(k) * static_cast<size_t>(frames) * 2, frames);
    r.blockMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - b0).count() / blocks;
    if (paced) std::this_thread::sleep_until(t0 + period * (k + 1));
  }
  const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
#if defined(__linux__)
  r.cpuPct = 100.0 * static_cast<double>(processCpu(getpid()) - c0) / 1e9 / wall;
#else
  (void)wall;
#endif
  r.shared = e.parallelBlocks() - shared0, r.alone = e.serialBlocks() - alone0, r.wakeups = e.workerWakeups() - wakeups0;
  r.parks = e.taskParking().parks() + e.doneParking().parks();
  r.wakes = e.taskParking().wakes() + e.doneParking().wakes();
  r.timeouts = e.taskParking().timeouts() + e.doneParking().timeouts();
  return r;
}

// P-1, P-2
void parkSame() {
  setenv("GRIDLINE_HEAVY_IIR", "4", 1);  // (its filters make the effect's output depend on every sample)
  registerHeavy();
  const Song s = fourTracks(), uneven = unevenTracks();
  for (int frames : {64, 256}) {
    // A tenth of the block each (the gate then shares the block out).
    setenv("GRIDLINE_HEAVY_DSP_US", std::to_string(static_cast<int>(1e5 * frames / kSr)).c_str(), 1);
    const int blocks = static_cast<int>(2.0 * kSr / frames);
    const Run on = play(s, 4, frames, blocks, true, false);
    const Run off = play(s, 4, frames, blocks, false, false);
    float pk = 0;
    for (float v : on.out) pk = std::max(pk, std::fabs(v));
    char why[220];
    std::snprintf(why, sizeof why, "P-1: %d frames, 4 threads: bit-identical with the threads parking and spinning (peak %.2f)", frames, static_cast<double>(pk));
    expect(on.out.size() == off.out.size() && std::memcmp(on.out.data(), off.out.data(), on.out.size() * 4) == 0 && pk > 0.05f, why);
    // P-2: four equal tracks may end within the threads' short spin (then nobody has to park), so the waits are made.
    setenv("GRIDLINE_HEAVY_DSP_US", std::to_string(std::min(250, static_cast<int>(1e5 * frames / kSr))).c_str(), 1);
    const Run wait = play(uneven, 4, frames, blocks, true, false);
    std::snprintf(why, sizeof why, "P-2: %d frames: threads with nothing to do park and are woken (%llu parks, %llu woken, %llu timed out); spinning: none", frames,
                  static_cast<unsigned long long>(wait.parks), static_cast<unsigned long long>(wait.wakes), static_cast<unsigned long long>(wait.timeouts));
    expect(wait.parks > 0 && wait.wakes > 0 && wait.timeouts * 20 <= wait.parks && off.parks == 0, why);
    std::snprintf(why, sizeof why, "P-2: %d frames: the blocks were shared out (%llu shared, %llu on one thread, %llu threads woken for them)", frames,
                  static_cast<unsigned long long>(wait.shared), static_cast<unsigned long long>(wait.alone), static_cast<unsigned long long>(wait.wakeups));
    expect(wait.shared > 0 && wait.alone * 20 <= wait.shared && wait.wakeups > 0, why);
  }
  unsetenv("GRIDLINE_HEAVY_DSP_US");
  unsetenv("GRIDLINE_HEAVY_IIR");
}

// P-5: a mixer track kept on the audio thread ("Threaded" off) holds the queue's head until that thread takes
// it; the threads that parked behind it are told then, not left to the timeout.
void parkBehindOwnTrack() {
  setenv("GRIDLINE_HEAVY_DSP_US", "600", 1);
  registerHeavy();
  // The audio thread starts with the heaviest: an instrument into the master, with nothing waiting for it alone. The
  // others play the kicks meanwhile and park behind track 1.
  Document d(fourTracks());
  const ObjectId synth = d.addChannel("synth", kHeavySynth);
  d.routeChannel(synth, d.song().mixer[0].id);
  for (int st = 0; st < 16; ++st) d.setStep(d.song().patterns[0].id, synth, st, 100);
  Song s = d.song();
  std::map<ObjectId, double> weights;
  for (const auto& c : s.channels) weights[c.id] = c.id == synth ? 100 : 1;
  const int frames = 256, blocks = static_cast<int>(3.0 * kSr / frames);
  const Run all = play(s, 4, frames, blocks, true, true, weights);
  s.mixer[1].threaded = false;
  const Run own = play(s, 4, frames, blocks, true, true, weights);
  const Run spin = play(s, 4, frames, blocks, false, true, weights);
  std::printf("# P-5: a block takes %.2f ms with every track on any thread, %.2f ms with one kept on the audio thread (spinning: %.2f ms)\n", all.blockMs, own.blockMs,
              spin.blockMs);
  char why[220];
  std::snprintf(why, sizeof why, "P-5: a track kept on the audio thread: the threads parked behind it are woken (%llu parks, %llu woken, %llu timed out)",
                static_cast<unsigned long long>(own.parks), static_cast<unsigned long long>(own.wakes), static_cast<unsigned long long>(own.timeouts));
  expect(own.parks > 0 && own.timeouts * 20 <= own.parks, why);
  unsetenv("GRIDLINE_HEAVY_DSP_US");
}

// P-3, P-4
void parkCpu() {
#if defined(__linux__)
  const bool park = !spinAsBefore();
  setenv("GRIDLINE_HEAVY_DSP_US", "400", 1);
  registerHeavy();
  const Song s = fourTracks();
  const int frames = 256, blocks = static_cast<int>(3.0 * kSr / frames);
  {  // P-3: sandboxed
    host::setRunInSandbox(kHeavyFx, true);
    const Run one = play(s, 1, frames, blocks, park, true);
    const Run four = play(s, 4, frames, blocks, park, true);
    host::setRunInSandbox(kHeavyFx, false);
    char why[240];
    std::snprintf(why, sizeof why, "P-3: four sandboxed effects, 4 threads: Gridline's CPU %.1f%% against %.1f%% on 1 thread (limit 1.5x + 5)", four.cpuPct, one.cpuPct);
    expect(four.cpuPct <= one.cpuPct * 1.5 + 5.0, why);
  }
  {  // P-4: inside, twice as many threads as cores (at most the pool's)
    const int cores = std::max(1, static_cast<int>(std::thread::hardware_concurrency()));
    const int many = std::min(2 * cores, 15);
    const Run one = play(s, 1, frames, blocks, park, true);
    const Run lots = play(s, many, frames, blocks, park, true);
    char why[240];
    std::snprintf(why, sizeof why, "P-4: four effects inside, %d threads on %d cores: Gridline's CPU %.1f%% against %.1f%% on 1 thread (limit 1.5x + 5)", many, cores,
                  lots.cpuPct, one.cpuPct);
    expect(lots.cpuPct <= one.cpuPct * 1.5 + 5.0, why);
  }
  {  // P-6: every track kept on the audio thread: nothing behind them is for the others
    setenv("GRIDLINE_HEAVY_DSP_US", "200", 1);
    registerHeavy();
    Song own = fourTracks();
    for (auto& m : own.mixer) m.threaded = false;
    const int n64 = static_cast<int>(3.0 * kSr / 64);
    const Run r = play(own, 4, 64, n64, park, true);
    const double perBlock = static_cast<double>(r.wakes) / n64;
    char why[240];
    std::snprintf(why, sizeof why, "P-6: every track kept on the audio thread, 4 threads, 64 frames: %.1f wake-ups a block (limit 7), Gridline's CPU %.1f%%", perBlock, r.cpuPct);
    expect(perBlock <= 7.0, why);
  }
  unsetenv("GRIDLINE_HEAVY_DSP_US");
#else
  std::printf("# parkcpu: Linux only (it reads every thread's CPU from /proc)\n");
#endif
}

// S-1
void sandboxFtz() {
  setenv("GRIDLINE_HEAVY_FTZ_OUT", "1", 1);
  for (bool sandbox : {false, true}) {
    host::setRunInSandbox(kHeavyFx, sandbox);
    auto fx = createEffect(kHeavyFx);
    host::HostedInstance* hi = fx ? host::hostedInstance(fx.get()) : nullptr;
    float v = -1;
    if (hi) {
      PluginState st = defaultPluginState(kHeavyFx);
      fx->prepareHost(st, kSr);
      ProcessContext c;
      c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = true;
      std::vector<float> L(64, 0.1f), R(64, 0.1f);
      const ScopedFlushDenormals ftz;  // (as every engine thread runs; inside Gridline the plugin runs on them)
      for (int k = 0; k < 8; ++k) fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 64);
      v = L[10];
    }
    char why[200];
    std::snprintf(why, sizeof why, "S-1: %s: the plugin's processing thread flushes denormals (it says %.2f: 1 = yes, 0.5 = no)",
                  sandbox ? "in its own process" : "inside Gridline", static_cast<double>(v));
    expect(hi && hi->sandboxed() == sandbox && v == 1.0f, why);
    host::setRunInSandbox(kHeavyFx, false);
  }
  unsetenv("GRIDLINE_HEAVY_FTZ_OUT");
}

// S-2
#if defined(__linux__)
// Every thread of a process on one core (0: this thread alone).
void pinTo(int pid, int core) {
  cpu_set_t set;
  CPU_ZERO(&set);
  CPU_SET(static_cast<size_t>(core), &set);
  if (pid == 0) {
    sched_setaffinity(0, sizeof set, &set);
    return;
  }
  if (DIR* d = opendir(("/proc/" + std::to_string(pid) + "/task").c_str())) {
    while (dirent* e = readdir(d))
      if (e->d_name[0] != '.') sched_setaffinity(std::atoi(e->d_name), sizeof set, &set);
    closedir(d);
  }
}
// This process's children, from /proc (pgrep is not on every system: Debian's and Fedora's plain images have none).
std::vector<int> childProcesses() {
  std::vector<int> found;
  if (DIR* d = opendir("/proc")) {
    while (dirent* e = readdir(d)) {
      const int pid = std::atoi(e->d_name);
      if (pid <= 0) continue;
      std::ifstream st("/proc/" + std::to_string(pid) + "/stat");
      std::string all((std::istreambuf_iterator<char>(st)), std::istreambuf_iterator<char>());
      const size_t close = all.rfind(')');
      int ppid = 0;
      char state = 0;
      if (close != std::string::npos && std::sscanf(all.c_str() + close + 1, " %c %d", &state, &ppid) == 2 && ppid == getpid()) found.push_back(pid);
    }
    closedir(d);
  }
  return found;
}
// The plugin's process: the newest child of this one (0: none found).
int pluginProcess() {
  const std::vector<int> all = childProcesses();
  return all.empty() ? 0 : *std::max_element(all.begin(), all.end());
}
#endif
// What the plugin's block costs Gridline: the CPU inside the call, and whatever Gridline's other threads used. The
// paced loop's own sleep is left out (20-25 us a block on a virtual machine, as much as what is measured), and the two
// sides are kept on two cores: left to the system they sometimes share one, where the answer is there before
// Gridline waits and a block costs a quarter, so runs of the same build gave anything from 28 to 57 us.
// The plugin works 30 us a block, so that it answers in tens of microseconds on every machine, which is what is promised.
// Without that the answer took as long as the system needs to wake a process: over 50 us on a virtual machine whose cores
// sleep, 10 us on GitHub's arm64 machines, where even the old wait had next to nothing to spin for (0.82 for the right code).
void sandboxCpu() {
#if defined(__linux__)
  setenv("GRIDLINE_HEAVY_PARAMS", "16", 1);
  setenv("GRIDLINE_HEAVY_DSP_US", "30", 1);
  registerHeavy();
  host::setRunInSandbox(kHeavyFx, true);
  auto fx = createEffect(kHeavyFx);
  host::HostedInstance* hi = fx ? host::hostedInstance(fx.get()) : nullptr;
  constexpr double kMostRatio = 0.8, kRoundSeconds = 0.12;
  constexpr int kPairs = 90;
  double ratio = -1;
  bool apart = false;
  double perBlockUs = -1, looks[2] = {-1, -1};  // looks: whether the answer is there, a block (0: this wait, 1: the old one)
  std::vector<double> us[2];
  if (hi && hi->sandboxed()) {
    PluginState st = defaultPluginState(kHeavyFx);
    fx->prepareHost(st, kSr);
    ProcessContext c;
    c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = false;
    const int frames = 64, blocks = static_cast<int>(kRoundSeconds * kSr / frames);
    std::vector<float> L(frames, 0.1f), R(frames, 0.1f);
    const auto period = std::chrono::nanoseconds(static_cast<int64_t>(1e9 * frames / kSr));
    for (int k = 0; k < 200; ++k) fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), frames);
    cpu_set_t before;
    CPU_ZERO(&before);
    sched_getaffinity(0, sizeof before, &before);
    std::vector<int> cores;
    for (int k = 0; k < CPU_SETSIZE && cores.size() < 2; ++k)
      if (CPU_ISSET(static_cast<size_t>(k), &before)) cores.push_back(k);
    const int child = pluginProcess();
    apart = cores.size() == 2 && child > 0;
    expect(child > 0, "S-2: the plugin's process is found");
    if (apart) pinTo(0, cores[0]), pinTo(child, cores[1]);
    auto threadCpu = [] {
      timespec t{};
      clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
      return static_cast<double>(t.tv_sec) * 1e6 + static_cast<double>(t.tv_nsec) / 1e3;
    };
    // Many short rounds, the two waits in turn (this, old, old, this, ...): a pair runs within a quarter of a second, so
    // whatever else the machine does meets both alike, and one bad pair does not move the median of the pairs' ratios.
    // (Three rounds of a second each: 3 of 25 runs of the same build came out over the limit.)
    // K546_S2_RUNS: more pairs, K546_S2_OLD=1: the old wait in place of this one (fail-first), for a comparison by hand.
    double sleepUs = 0;
    const char* more = std::getenv("K546_S2_RUNS");
    const bool bothOld = std::getenv("K546_S2_OLD") != nullptr;
    const int runs = std::max(kPairs, more ? std::atoi(more) : 0);
    std::vector<double> looked1[2];
    for (int turn = 0; turn < 2 * runs; ++turn) {
      const int old = ((turn + 1) / 2) & 1;
      host::sandboxTestSpinAlways(old != 0 || bothOld);
      const uint64_t looked = host::sandboxTestLooks();
      const double p0 = static_cast<double>(processCpu(getpid())) / 1e3, all0 = threadCpu();
      double inCall = 0;
      const auto t0 = std::chrono::steady_clock::now();
      for (int k = 0; k < blocks; ++k) {
        const double c0 = threadCpu();
        fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), frames);
        inCall += threadCpu() - c0;
        std::this_thread::sleep_until(t0 + period * (k + 1));
      }
      const double thread = threadCpu() - all0;
      const double others = std::max(0.0, static_cast<double>(processCpu(getpid())) / 1e3 - p0 - thread);
      const double p = (inCall + others) / blocks;
      if (!old && (perBlockUs < 0 || p < perBlockUs)) perBlockUs = p, sleepUs = (thread - inCall) / blocks;
      us[old].push_back(p);
      looked1[old].push_back(static_cast<double>(host::sandboxTestLooks() - looked) / blocks);
    }
    host::sandboxTestSpinAlways(false);
    std::vector<double> pairs;
    for (size_t k = 0; k < us[0].size(); ++k) pairs.push_back(us[0][k] / us[1][k]);
    auto median = [](std::vector<double> v) {
      std::sort(v.begin(), v.end());
      return v[v.size() / 2];
    };
    for (int old = 0; old < 2; ++old) {
      looks[old] = median(looked1[old]);
      std::printf("# S-2: %s: median %.1f us a block, %.1f looks a block (%zu rounds)\n", old ? "the wait from before K-546" : "this wait", median(us[old]),
                  looks[old], us[old].size());
    }
    sched_setaffinity(0, sizeof before, &before);
    ratio = median(pairs);
    std::printf("# S-2: this wait to the old one, median of the pairs: %.3f (at most %.1f); the medians' ratio: %.3f\n", ratio, kMostRatio,
                median(us[0]) / median(us[1]));
    std::printf("# S-2: on %s; the loop's own sleep, left out: %.1f us a block\n", apart ? "two cores" : "one core", sleepUs);
  }
  host::setRunInSandbox(kHeavyFx, false);
  char why[200];
  // K-546: the us follow the machine (41 to 69 for the same build on three), the ratio does not: only it decides
  // (the user, 2026-12-22; before: at most 45 us).
  std::printf("# S-2: %.1f us a 64-frame block on another core, the least round\n", perBlockUs);
  std::snprintf(why, sizeof why, "S-2: a sandboxed plugin costs Gridline %.2f of what it did with the wait from before K-546 (median of pairs, at most %.1f)", ratio, kMostRatio);
  expect(perBlockUs >= 0 && ratio > 0 && (!apart || ratio <= kMostRatio), why);  // (on one core the answer is there before either waits)
  // The same without a clock: how often it looks for the answer. Asleep on the pipe it looks when it starts to wait
  // and when it is woken (the byte can come late or twice); spinning, hundreds of times.
  std::snprintf(why, sizeof why, "S-2: it waits asleep: %.1f looks for the answer a block (at most 8; %.0f with the wait from before K-546)", looks[0], looks[1]);
  expect(looks[0] > 0 && looks[0] <= 8, why);
  unsetenv("GRIDLINE_HEAVY_DSP_US");
  unsetenv("GRIDLINE_HEAVY_PARAMS");
#else
  std::printf("# sandboxcpu: Linux only (it reads every thread's CPU from /proc)\n");
#endif
}

// ---------------------------------------------------------------- fix 4
GridlineHeavyProbe* heavyProbe() {
  static GridlineHeavyProbe* pr = test::heavyProbeOf(GRIDLINE_CLAP_HEAVYPLUG);
  return pr;
}

// A kick on channel 0 into insert 1 at step 0 of a one-bar pattern (at 15 BPM: one bar is 16 s), the heavy
// effect on insert 1; `side`: a second kick (step 8) on insert 2 sent to insert 1's side input only.
Song oneHit(double bpm, bool side) {
  Document d(makeEmptySong());
  d.setParam(songParam(SongParam::Tempo), bpm, false);
  const Song& s = d.song();
  ObjectId pat = s.patterns[0].id;
  ObjectId a = d.addChannel("k", "gl.kick");
  d.routeChannel(a, s.mixer[1].id);
  d.setStep(pat, a, 0, 120);
  if (side) {
    ObjectId b = d.addChannel("s", "gl.kick");
    d.routeChannel(b, s.mixer[2].id);
    d.setStep(pat, b, 8, 120);
  }
  d.addClip(pat, 0, 0);
  Song out = d.song();
  out.mixer[1].slots[0].plugin = defaultPluginState(kHeavyFx);
  if (side) {
    out.mixer[2].sends.clear();
    Send snd;
    snd.to = out.mixer[1].id;
    snd.sidechain = true;
    out.mixer[2].sends.push_back(snd);
  }
  return out;
}

struct Played2 {
  std::vector<float> out;
  uint64_t calls = 0;  // the heavy plugin's process calls
  int blocks = 0;
};
// `blocks` blocks of `frames`, real time (resting on) or offline (never resting); `atBlock` / `doAt`: a change
// made before that block (a parameter, a jump).
template <class F>
Played2 render(const Song& s, bool offline, int frames, int blocks, int atBlock, F doAt) {
  ProgramBuilder b;
  b.setSampleRate(kSr);
  b.setPdc(true);
  AudioEngine e(kSr);
  e.setOffline(offline);
  e.setThreads(1);
  const auto prog = b.build(s);
  e.setProgram(prog);
  e.setMode(PlayMode::Pattern);
  e.setPattern(s.patterns[0].id);
  e.play();
  Played2 r;
  r.blocks = blocks;
  std::vector<float> out(static_cast<size_t>(frames) * 2);
  GridlineHeavyProbe* pr = heavyProbe();
  const uint64_t c0 = pr ? pr->process.load() : 0;
  for (int k = 0; k < blocks; ++k) {
    if (k == atBlock) doAt(e, *prog);
    e.processInterleaved(out.data(), frames);
    r.out.insert(r.out.end(), out.begin(), out.end());
  }
  r.calls = pr ? pr->process.load() - c0 : 0;
  return r;
}
Played2 render(const Song& s, bool offline, int frames, int blocks) {
  return render(s, offline, frames, blocks, -1, [](AudioEngine&, const Program&) {});
}
bool same(const Played2& a, const Played2& b) { return a.out.size() == b.out.size() && std::memcmp(a.out.data(), b.out.data(), a.out.size() * 4) == 0; }
float peakFrom(const Played2& a, size_t from) {
  float p = 0;
  for (size_t i = from; i < a.out.size(); ++i) p = std::max(p, std::fabs(a.out[i]));
  return p;
}

void restPlaying() {
  // (15 BPM: one bar is 16 s; 15 s runs stay inside it, no loop round. K-546 fix 4b: the hold while playing
  // is the tail and 4 s.)
  const int frames = 256, blocks = static_cast<int>(15.0 * kSr / frames);
  setenv("GRIDLINE_HEAVY_PARAMS", "16", 1);
  {  // R-1
    setenv("GRIDLINE_HEAVY_TAIL", "4800", 1);
    registerHeavy();
    const Song s = oneHit(15, false);
    const Played2 rt = render(s, false, frames, blocks), off = render(s, true, frames, blocks);
    char why[240];
    std::snprintf(why, sizeof why, "R-1: tail 0.1 s: left out while playing once silent (%llu of %d blocks run); sample-exact against offline (peak %.2f)",
                  static_cast<unsigned long long>(rt.calls), blocks, static_cast<double>(peakFrom(off, 0)));
    expect(same(rt, off) && rt.calls > 0 && rt.calls < static_cast<uint64_t>(blocks) / 2 && off.calls >= static_cast<uint64_t>(blocks) && peakFrom(off, 0) > 0.05f, why);
  }
  {  // R-2
    setenv("GRIDLINE_HEAVY_TAIL", "96000", 1);
    setenv("GRIDLINE_HEAVY_ECHO_MS", "1500", 1);
    registerHeavy();
    const Song s = oneHit(15, false);
    const Played2 rt = render(s, false, frames, blocks), off = render(s, true, frames, blocks);
    const size_t echoAt = static_cast<size_t>(1.4 * kSr) * 2;
    char why[240];
    // (its echo coming back out of silence marks it as making sound by itself (fix 4b): it is not left out
    // again; the safe side)
    std::snprintf(why, sizeof why, "R-2: tail 2 s, an echo after 1.5 s of silence: never cut (echo peak %.2f live, %.2f offline), sample-exact; %llu of %d blocks run",
                  static_cast<double>(peakFrom(rt, echoAt)), static_cast<double>(peakFrom(off, echoAt)), static_cast<unsigned long long>(rt.calls), blocks);
    expect(same(rt, off) && peakFrom(off, echoAt) > 0.05f, why);
    unsetenv("GRIDLINE_HEAVY_ECHO_MS");
  }
  for (const char* t : {"", "inf"}) {  // R-3
    if (*t) setenv("GRIDLINE_HEAVY_TAIL", t, 1);
    else unsetenv("GRIDLINE_HEAVY_TAIL");
    registerHeavy();
    const Song s = oneHit(15, false);
    const Played2 rt = render(s, false, frames, blocks);
    char why[200];
    std::snprintf(why, sizeof why, "R-3: %s tail: never left out while playing (%llu of %d blocks run)", *t ? "an infinite" : "an unknown",
                  static_cast<unsigned long long>(rt.calls), blocks);
    expect(rt.calls >= static_cast<uint64_t>(blocks), why);
  }
  {  // R-4: wakes on a parameter change, a jump, its side input
    setenv("GRIDLINE_HEAVY_TAIL", "0", 1);
    registerHeavy();
    {  // the rule itself, on the instance
      auto fx = createEffect(kHeavyFx);
      PluginState st = defaultPluginState(kHeavyFx);
      bool before = true, changed = false, after = true;
      if (fx) {
        fx->prepareHost(st, kSr);
        ProcessContext c;
        c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = false;
        std::vector<float> L(64, 0.f), R(64, 0.f);
        for (int k = 0; k < 4; ++k) fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 64);
        before = fx->wantsBlock(st);
        st.params[0] = 0.25f;
        changed = fx->wantsBlock(st);
        fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 64);
        after = fx->wantsBlock(st);
      }
      expect(fx && !before && changed && !after, "R-4: a parameter value it was not sent makes it run (wantsBlock), and once sent no more");
      expect(fx && fx->restFramesNow() == static_cast<int>(4.0 * kSr), "R-4: tail 0: it may rest after its tail and the 4 s hold");
    }
    const Song s = oneHit(15, false);
    // A parameter change while it rests: it runs that block.
    auto setLevel = [](AudioEngine& e, const Program& prog) {
      (void)e;
      for (const auto& m : prog.mixer)
        for (const auto& sl : m.slots)
          if (sl.rt && sl.plugin.type == kHeavyFx && !sl.plugin.params.empty()) {  // (as a parameter patch does: the slot's values)
            const_cast<ProgSlot&>(sl).plugin.params[0] = 0.5f;
            if (!sl.live.params.empty()) const_cast<ProgSlot&>(sl).live.params[0] = 0.5f;
          }
    };
    GridlineHeavyProbe* pr = heavyProbe();
    uint64_t atChange = 0, afterChange = 0;
    {
      ProgramBuilder b;
      b.setSampleRate(kSr);
      AudioEngine e(kSr);
      e.setThreads(1);
      const auto prog = b.build(s);
      e.setProgram(prog);
      e.setMode(PlayMode::Pattern);
      e.setPattern(s.patterns[0].id);
      e.play();
      std::vector<float> out(static_cast<size_t>(frames) * 2);
      // (until it rests: a block of silence that does not run it, at most 2600 blocks)
      uint64_t restingCalls = 1;
      for (int k = 0; k < 2600 && restingCalls != 0; ++k) {
        const uint64_t c0 = pr ? pr->process.load() : 0;
        e.processInterleaved(out.data(), frames);
        restingCalls = pr ? pr->process.load() - c0 : 1;
      }
      setLevel(e, *prog);
      const uint64_t c1 = pr ? pr->process.load() : 0;
      e.processInterleaved(out.data(), frames);
      atChange = pr ? pr->process.load() - c1 : 0;
      const uint64_t c2 = pr ? pr->process.load() : 0;
      e.processInterleaved(out.data(), frames);
      afterChange = pr ? pr->process.load() - c2 : 0;
      char why[220];
      std::snprintf(why, sizeof why, "R-4: resting (%llu calls in a silent block), a parameter change runs it in that very block (%llu), then it rests again (%llu)",
                    static_cast<unsigned long long>(restingCalls), static_cast<unsigned long long>(atChange), static_cast<unsigned long long>(afterChange));
      expect(restingCalls == 0 && atChange == 1 && afterChange == 0, why);
      // A jump of the transport (a locate): it runs in that block.
      const uint64_t c3 = pr ? pr->process.load() : 0;
      e.setPosition(96 * 2, true);
      e.processInterleaved(out.data(), frames);
      const uint64_t atJump = pr ? pr->process.load() - c3 : 0;
      std::snprintf(why, sizeof why, "R-4: a locate runs it in the block of the jump (%llu call)", static_cast<unsigned long long>(atJump));
      expect(atJump == 1, why);
    }
    {  // side input: the kick on insert 2 (step 8: 8 s) reaches it only through its side input
      setenv("GRIDLINE_HEAVY_SIDECHAIN", "1", 1);
      registerHeavy();
      const Song sc = oneHit(15, true);
      const Played2 rt = render(sc, false, frames, blocks), off = render(sc, true, frames, blocks);
      const size_t sideAt = static_cast<size_t>(8.0 * kSr) * 2;
      char why[240];
      std::snprintf(why, sizeof why, "R-4: sound on its side input wakes it: sample-exact against offline (side hit peak %.2f, %llu of %d blocks run)",
                    static_cast<double>(peakFrom(off, sideAt)), static_cast<unsigned long long>(rt.calls), blocks);
      expect(same(rt, off) && peakFrom(off, sideAt) > 0.05f && rt.calls < static_cast<uint64_t>(blocks), why);
      unsetenv("GRIDLINE_HEAVY_SIDECHAIN");
    }
  }
  {  // R-5: a hosted instrument with nothing to play in a one-bar loop of 2 s (its hold is 2 s)
    unsetenv("GRIDLINE_HEAVY_TAIL");
    registerHeavy();
    Document d(makeEmptySong());
    d.setParam(songParam(SongParam::Tempo), 120.0, false);
    const Song& s0 = d.song();
    ObjectId pat = s0.patterns[0].id;
    ObjectId a = d.addChannel("k", "gl.kick");
    d.setStep(pat, a, 0, 120);  // (a kick, so the loop has a sound; the synth channel has no notes)
    d.addChannel("syn", "gl.kick");
    d.addClip(pat, 0, 0);
    Song s = d.song();
    s.channels[1].plugin = defaultPluginState(kHeavySynth);
    const int lb = static_cast<int>(12.0 * kSr / frames);
    const Played2 rt = render(s, false, frames, lb), off = render(s, true, frames, lb);
    char why[240];
    std::snprintf(why, sizeof why, "R-5: a silent hosted synth in a 2 s loop rests after its hold (%llu of %d blocks run; before: every block); sample-exact (peak %.2f)",
                  static_cast<unsigned long long>(rt.calls), lb, static_cast<double>(peakFrom(off, 0)));
    expect(same(rt, off) && rt.calls < static_cast<uint64_t>(lb) / 2 && peakFrom(off, 0) > 0.05f, why);
  }
  {  // R-7: a burst from the transport alone, after 3 s of silence (tail 0: the plugin says it has none)
    setenv("GRIDLINE_HEAVY_TAIL", "0", 1);
    setenv("GRIDLINE_HEAVY_PULSE_BEATS", "4:1.5:0.1", 1);
    registerHeavy();
    Document d(makeEmptySong());
    d.setParam(songParam(SongParam::Tempo), 30.0, false);
    const Song& s0 = d.song();
    ObjectId a = d.addChannel("k", "gl.kick");  // (no notes: nothing comes into the effect)
    d.routeChannel(a, s0.mixer[1].id);
    d.addClip(s0.patterns[0].id, 0, 0);
    Song s = d.song();
    s.mixer[1].slots[0].plugin = defaultPluginState(kHeavyFx);
    const int lb = static_cast<int>(12.0 * kSr / frames);  // (the bar is 8 s: bursts at 3 s and 11 s)
    const Played2 rt = render(s, false, frames, lb), off = render(s, true, frames, lb);
    auto peakIn = [](const Played2& p, double a0, double a1) {
      float pk = 0;
      for (size_t i = static_cast<size_t>(a0 * kSr) * 2; i < std::min(p.out.size(), static_cast<size_t>(a1 * kSr) * 2); ++i) pk = std::max(pk, std::fabs(p.out[i]));
      return pk;
    };
    char why[260];
    std::snprintf(why, sizeof why, "R-7: bursts from the transport alone after 3 s of silence: never cut (3 s: %.2f live, %.2f offline; 11 s: %.2f, %.2f), sample-exact; %llu of %d blocks run",
                  static_cast<double>(peakIn(rt, 2.9, 3.4)), static_cast<double>(peakIn(off, 2.9, 3.4)), static_cast<double>(peakIn(rt, 10.9, 11.4)),
                  static_cast<double>(peakIn(off, 10.9, 11.4)), static_cast<unsigned long long>(rt.calls), lb);
    expect(same(rt, off) && peakIn(off, 2.9, 3.4) > 0.3f && peakIn(off, 10.9, 11.4) > 0.3f, why);
    // once heard coming out of its own silence it never rests again (8.1 s .. 10.9 s: silent, still run)
    expect(rt.calls >= static_cast<uint64_t>(lb) - static_cast<uint64_t>(4.0 * kSr / frames) - 2,
           "R-7: once heard coming out of its own silence, it is never left out again (every block after the first burst runs)");
    unsetenv("GRIDLINE_HEAVY_PULSE_BEATS");
  }
  {  // R-8: a note held through 6 s of silent output (a gated pad: it sounds only from beat 3 to 3.5, 6 s .. 7 s)
    unsetenv("GRIDLINE_HEAVY_TAIL");
    setenv("GRIDLINE_HEAVY_PULSE_BEATS", "4:3:0.5", 1);
    registerHeavy();
    Document d(makeEmptySong());
    d.setParam(songParam(SongParam::Tempo), 30.0, false);
    const Song& s0 = d.song();
    ObjectId pat = s0.patterns[0].id;
    ObjectId a = d.addChannel("pad", "gl.kick");
    Note held;
    held.start = 0;
    held.length = s0.ppq * 15 / 4;  // 3.75 beats: 7.5 s
    held.pitch = 69;
    d.addNote(pat, a, held);
    d.addClip(pat, 0, 0);
    Song s = d.song();
    s.channels[0].plugin = defaultPluginState(kHeavySynth);
    const int lb = static_cast<int>(7.8 * kSr / frames);
    const Played2 rt = render(s, false, frames, lb), off = render(s, true, frames, lb);
    char why[240];
    std::snprintf(why, sizeof why, "R-8: a note held through 6 s of silent output (a gated pad): not left out (%llu of %d blocks run), sample-exact (pad peak %.2f)",
                  static_cast<unsigned long long>(rt.calls), lb, static_cast<double>(peakFrom(off, static_cast<size_t>(5.9 * kSr) * 2)));
    expect(same(rt, off) && rt.calls >= static_cast<uint64_t>(lb) - 2 && peakFrom(off, static_cast<size_t>(5.9 * kSr) * 2) > 0.1f, why);
    unsetenv("GRIDLINE_HEAVY_PULSE_BEATS");
    // a sustain pedal down counts as a note held (CC 64), up again it does not
    registerHeavy();
    auto g = createGenerator(kHeavySynth);
    bool none = true, down = false, up = true;
    if (g) {
      PluginState st = defaultPluginState(kHeavySynth);
      g->prepareHost(st, kSr);
      ProcessContext c;
      c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = true;
      std::vector<float> L(64), R(64);
      g->process(st, ChannelAux{}, c, L.data(), R.data(), 64);
      none = !g->notesHeld();
      g->midi(0xB0, 64, 127, 0);
      g->process(st, ChannelAux{}, c, L.data(), R.data(), 64);
      down = g->notesHeld();
      g->midi(0xB0, 64, 0, 0);
      g->process(st, ChannelAux{}, c, L.data(), R.data(), 64);
      up = !g->notesHeld();
    }
    expect(g && none && down && up, "R-8: a sustain pedal down (CC 64) counts as a note held, up again it does not");
  }
  unsetenv("GRIDLINE_HEAVY_TAIL");
  unsetenv("GRIDLINE_HEAVY_PARAMS");
  registerHeavy();
}

// ---------------------------------------------------------------- fix 5
void sandboxRpc() {
  setenv("GRIDLINE_HEAVY_PARAMS", "64", 1);
  registerHeavy();
  host::setRunInSandbox(kHeavyFx, true);
  {  // RP-1, RP-2
    auto fx = createEffect(kHeavyFx);
    host::HostedInstance* hi = fx ? host::hostedInstance(fx.get()) : nullptr;
    expect(hi && hi->sandboxed(), "RP: the heavy effect runs in its own process");
    if (hi) {
      PluginState st = defaultPluginState(kHeavyFx);
      fx->prepareHost(st, kSr);
      ProcessContext c;
      c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = false;
      std::vector<float> L(256, 0.01f), R(256, 0.01f);
      auto stats = [&] {
        host::Backend::SandboxStats x;
        hi->backend()->sandboxStats(x);
        return x;
      };
      auto frame = [&](int k, bool automate) {  // a UI frame: three blocks, then the frame's pump
        if (automate)
          for (int a = 1; a <= 8; ++a) st.params[static_cast<size_t>(a)] = 0.5f + 0.4f * std::sin(0.3f * static_cast<float>(k) + static_cast<float>(a));
        for (int b = 0; b < 3; ++b) fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 256);
        host::UiUpdate u;
        hi->pumpUi(u);
      };
      for (int k = 0; k < 10; ++k) frame(k, false);
      const auto a0 = stats();
      const int frames = 60;
      for (int k = 0; k < frames; ++k) frame(k, true);
      const auto a1 = stats();
      const double perFrame = static_cast<double>(a1.calls - a0.calls) / frames;
      char why[200];
      std::snprintf(why, sizeof why, "RP-1: eight automated parameters: %.2f calls to its process a frame, %u of them idle polls (limit 1.5; before: 9)", perFrame,
                    a1.idles - a0.idles);
      expect(perFrame <= 1.5, why);
      // RP-2: 2 s of frames at 60 a second, playing, nothing automated, no interface
      const auto b0 = stats();
      const auto t0 = std::chrono::steady_clock::now();
      for (int k = 0; k < 120; ++k) {
        frame(k, false);
        std::this_thread::sleep_until(t0 + std::chrono::microseconds(16667) * (k + 1));
      }
      const auto b1 = stats();
      std::snprintf(why, sizeof why, "RP-2: playing, no interface open: %u idle polls in 2 s of frames (limit 25; before: 120)", b1.idles - b0.idles);
      expect(b1.idles - b0.idles <= 25, why);
      // RP-2b: stopped (no blocks), no interface: polled once a second (K-142, unchanged by fix 5)
      const auto s0 = stats();
      const auto t1 = std::chrono::steady_clock::now();
      for (int k = 0; k < 120; ++k) {
        host::UiUpdate u;
        hi->pumpUi(u);
        std::this_thread::sleep_until(t1 + std::chrono::microseconds(16667) * (k + 1));
      }
      const auto s1 = stats();
      std::snprintf(why, sizeof why, "RP-2b: stopped, no interface open: %u idle polls, %u calls in 2 s of frames (limit 3 each)", s1.idles - s0.idles,
                    s1.calls - s0.calls);
      expect(s1.idles - s0.idles <= 3 && s1.calls - s0.calls <= 3, why);
    }
  }
  {  // RP-3: it rests while playing by its tail (asked in its process): R-1's song, the effect in its own process
    setenv("GRIDLINE_HEAVY_TAIL", "4800", 1);
    registerHeavy();
    const Song s = oneHit(15, false);
    const int frames = 256, blocks = static_cast<int>(15.0 * kSr / frames);
    auto sentBlocks = [&](bool offline) {
      Played2 r;
      ProgramBuilder b;
      b.setSampleRate(kSr);
      AudioEngine e(kSr);
      e.setOffline(offline);
      e.setThreads(1);
      host::sandboxTestWaitForAnswers(true);  // (what it plays, not how fast the machine is)
      const auto prog = b.build(s);
      e.setProgram(prog);
      e.setMode(PlayMode::Pattern);
      e.setPattern(s.patterns[0].id);
      e.play();
      host::HostedInstance* hi = nullptr;
      for (const auto& m : prog->mixer)
        for (const auto& sl : m.slots)
          if (sl.rt && sl.rt->fx && !hi) hi = host::hostedInstance(sl.rt->fx.get());
      std::vector<float> out(static_cast<size_t>(frames) * 2);
      for (int k = 0; k < blocks; ++k) {
        e.processInterleaved(out.data(), frames);
        r.out.insert(r.out.end(), out.begin(), out.end());
        if (hi && (k % 3) == 2) {  // (the UI's frames: its tail is asked there)
          host::UiUpdate u;
          hi->pumpUi(u);
        }
      }
      host::Backend::SandboxStats x;
      if (hi) hi->backend()->sandboxStats(x);
      r.calls = x.blocks;
      host::sandboxTestWaitForAnswers(false);
      return r;
    };
    const Played2 rt = sentBlocks(false), off = sentBlocks(true);
    char why[220];
    std::snprintf(why, sizeof why, "RP-3: in its own process, tail 0.1 s: left out while playing once silent (%llu of %d blocks sent), sample-exact against offline",
                  static_cast<unsigned long long>(rt.calls), blocks);
    expect(same(rt, off) && rt.calls > 0 && rt.calls < static_cast<uint64_t>(blocks) / 2, why);
    unsetenv("GRIDLINE_HEAVY_TAIL");
  }
  {  // RP-4: a helper of another protocol version
    setenv("GRIDLINE_SANDBOX_TEST_PROTOCOL", "4", 1);
    const auto t0 = std::chrono::steady_clock::now();
    auto fx = createEffect(kHeavyFx);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const std::string err = host::lastError();
    unsetenv("GRIDLINE_SANDBOX_TEST_PROTOCOL");
    host::HostedInstance* hi = fx ? host::hostedInstance(fx.get()) : nullptr;
    const bool refused = !fx || (hi && hi->crashed());
    const std::string reason = !fx ? err : hi ? hi->crashReason() : std::string();
    char why[400];
    std::snprintf(why, sizeof why, "RP-4: a helper of another protocol version is refused in %.1f s with a clear reason (\"%s\")", secs, reason.c_str());
    expect(refused && secs < 15 && reason.find("another version") != std::string::npos, why);
  }
  {  // RP-6: values reach the plugin before whatever follows them (VST3 test effect: Linear shows in its state)
    const host::Format* f3 = host::findFormat("vst3");
    host::ScanResult r3 = f3 ? f3->scanInProcess(GRIDLINE_TESTPLUG_BUNDLE) : host::ScanResult{};
    if (r3.ok) host::registerScanResult(r3);
    const std::string kGainFx = "vst3:47524944" "4C494E45" "54535931" "00000003";
    const uint32_t kLinear = 13;
    host::setRunInSandbox(kGainFx, true);
    auto fx = createEffect(kGainFx);
    host::HostedInstance* hi = fx ? host::hostedInstance(fx.get()) : nullptr;
    expect(r3.ok && hi && hi->sandboxed(), "RP-6: the VST3 test effect runs in its own process");
    if (hi) {
      PluginState st = defaultPluginState(kGainFx);
      fx->prepareHost(st, kSr);
      host::Backend* b = hi->backend();
      std::string s0, s1, s2, s3, c1;
      b->getState(s0);
      b->setParamNormalized(kLinear, 1.0);  // straight away, no UI frame between:
      const bool got = b->getState(s1);      // its state has the value
      b->setParamNormalized(kLinear, 0.0);
      b->getState(s2);
      b->setParamNormalized(kLinear, 1.0);  // as the project save reads it (the hosted instance's capture)
      hi->captureState(c1);
      // the same state with Linear off (its flags, the last 4 bytes of its component state: bit 4 cleared)
      std::string sOff;
      if (std::string comp, ctrl; host::decodeState(s1, comp, ctrl) && comp.size() == 28) {
        int32_t flags = 0;
        std::memcpy(&flags, comp.data() + 24, 4);
        flags &= ~4;
        std::memcpy(&comp[24], &flags, 4);
        sOff = host::encodeState(comp, ctrl);
      }
      b->setParamNormalized(kLinear, 0.0);
      b->setParamNormalized(kLinear, 1.0);  // a value, then at once a state that says otherwise: the state came second, it wins
      b->setState(sOff);
      b->getState(s3);
      expect(got && s1 != s0 && s2 == s0, "RP-6: a value set, then the plugin's state read at once: the state has it (and has it no more once set back)");
      expect(c1 == s1 && c1 != s0, "RP-6: a value set, then the project's save of the plugin at once: the save has it");
      expect(!sOff.empty() && s3 == sOff, "RP-6: a value set, then a state loaded at once: the plugin got them in that order (the state's Linear off wins)");
      // RP-7: values still waiting when the process is gone, or the instance closes: dropped, never written
      b->setParamNormalized(kLinear, 1.0);
      host::Backend::SandboxStats x0, x1;
      b->sandboxStats(x0);
      bool killed = false;
#if defined(__linux__)
      for (const int pid : childProcesses()) killed = ::kill(pid, SIGKILL) == 0 || killed;
#elif !defined(_WIN32)
      killed = std::system(("exec pkill -KILL -P " + std::to_string(getpid())).c_str()) == 0;  // (macOS, the BSDs; exec: no shell of its own among the children)
#else
      if (const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); all != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W e{};
        e.dwSize = sizeof e;
        for (BOOL more = Process32FirstW(all, &e); more; more = Process32NextW(all, &e)) {
          if (e.th32ParentProcessID != GetCurrentProcessId()) continue;
          if (const HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, e.th32ProcessID)) {
            killed = TerminateProcess(p, 9) != 0 || killed;
            CloseHandle(p);
          }
        }
        CloseHandle(all);
      }
#endif
      for (int k = 0; k < 300 && !hi->crashed(); ++k) std::this_thread::sleep_for(std::chrono::milliseconds(10));
      const auto t0 = std::chrono::steady_clock::now();
      b->setParamNormalized(kLinear, 0.0);
      b->flushParamValues();
      b->sandboxStats(x1);
      fx.reset();
      const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      char why[200];
      std::snprintf(why, sizeof why, "RP-7: values waiting when its process died: dropped (%u calls made), closed in %.2f s", x1.calls - x0.calls, secs);
      expect(killed && x1.calls == x0.calls && secs < 1.5, why);
      // a live instance closed with values waiting: closes at once, nothing waited for
      auto fx2 = createEffect(kGainFx);
      if (host::HostedInstance* h2 = fx2 ? host::hostedInstance(fx2.get()) : nullptr) {
        fx2->prepareHost(st, kSr);
        for (int k = 0; k < 4; ++k) h2->backend()->setParamNormalized(kLinear, (k & 1) ? 1.0 : 0.0);
        const auto t2 = std::chrono::steady_clock::now();
        fx2.reset();
        const double s2c = std::chrono::duration<double>(std::chrono::steady_clock::now() - t2).count();
        std::snprintf(why, sizeof why, "RP-7: a live instance closed with values waiting: closed in %.2f s (they are dropped on purpose)", s2c);
        expect(s2c < 1.5, why);
      } else {
        expect(false, "RP-7: a second instance of the VST3 test effect starts");
      }
    }
    host::setRunInSandbox(kGainFx, false);
  }
  host::setRunInSandbox(kHeavyFx, false);
  unsetenv("GRIDLINE_HEAVY_PARAMS");
  registerHeavy();
}

// ---------------------------------------------------------------- fix 6
// Thread CPU time of this thread (ns).
uint64_t threadNs() {
#if !defined(_WIN32)
  timespec ts{};
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
  return static_cast<uint64_t>(ts.tv_sec) * 1000000000ull + static_cast<uint64_t>(ts.tv_nsec);
#else
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}
// An id spread that also collides in the low bits (a hash of the id's low bits alone would chain).
uint32_t spreadId(int k) { return (k & 1) ? static_cast<uint32_t>(k) * 65536u : static_cast<uint32_t>(k) * 4099u + 7u; }

void paramsSame() {
  {  // PA-1: the VST3 queues of a block: found again by id, in order, within capacity, cleared
    vst3::ParameterChanges pc(2048);
    bool order = true, again = true, data = true;
    for (int k = 0; k < 2048; ++k) {
      Steinberg::int32 idx = -1;
      auto* q = pc.addParameterData(spreadId(k), idx);
      order = order && q && idx == k && q->getParameterId() == spreadId(k);
    }
    for (int k = 2047; k >= 0; --k) {
      Steinberg::int32 idx = -1;
      auto* q = pc.addParameterData(spreadId(k), idx);
      again = again && q && idx == k && pc.getParameterData(k) == q;
      data = data && pc.queueFor(spreadId(k)) == q;
    }
    Steinberg::int32 idx = -1;
    const bool full = pc.addParameterData(0xFFFFFFF0u, idx) == nullptr && pc.getParameterCount() == 2048;
    pc.clear();
    auto* q0 = pc.addParameterData(spreadId(5), idx);
    const bool cleared = q0 && idx == 0 && pc.getParameterCount() == 1 && q0->getParameterId() == spreadId(5) && q0->getPointCount() == 0;
    vst3::ParameterChanges none(0);
    const bool empty = none.addParameterData(1, idx) == nullptr;
    expect(order && again && data, "PA-1: 2048 parameters changed in a block: each its own queue, in order, found again by its id");
    expect(full && cleared && empty, "PA-1: a full list takes no new id, clear empties it, no queues takes none");
  }
  {  // PA-2: values are sent once; a prepared instance sends every one again (also more than a block takes)
    for (const int nParams : {64, 2048}) {
      setenv("GRIDLINE_HEAVY_PARAMS", std::to_string(nParams).c_str(), 1);
      registerHeavy();
      auto fx = createEffect(kHeavyFx);
      GridlineHeavyProbe* pr = heavyProbe();
      if (!fx || !pr) {
        expect(false, "PA-2: the heavy effect and its probe");
        continue;
      }
      PluginState st = defaultPluginState(kHeavyFx);
      fx->prepareHost(st, kSr);
      ProcessContext c;
      c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true;
      std::vector<float> L(128, 0.01f), R(128, 0.01f);
      auto events = [&](int blocks) {
        const uint64_t e0 = pr->paramEvents.load();
        for (int k = 0; k < blocks; ++k) fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 128);
        return pr->paramEvents.load() - e0;
      };
      const uint64_t block1 = events(1);
      const uint64_t first = block1 + events(39);  // (everything once, over as many blocks as it takes)
      const uint64_t quiet = events(40);    // nothing changed
      st.params[5] = st.params[5] > 0.5f ? 0.25f : 0.75f;
      const uint64_t one = events(1);       // one value moved
      const uint64_t quiet2 = events(20);
      // what was sent starts over: its own state taken, then none (the song's values are the truth again)
      host::HostedInstance* hi = host::hostedInstance(fx.get());
      std::string own;
      if (hi) hi->captureState(own);
      st.data = own;
      fx->prepareHost(st, kSr);
      const uint64_t loaded = events(20);
      st.data.clear();
      fx->prepareHost(st, kSr);
      const uint64_t all = events(40);
      const uint64_t quiet3 = events(20);
      char why[300];
      std::snprintf(why, sizeof why, "PA-2: %d parameters (%zu in the song): %llu sent at first (%llu in the first block), then %llu with nothing changed, %llu for one moved, %llu after it, "
                    "%llu once its own state loaded, %llu again with none, then %llu",
                    nParams, st.params.size(), static_cast<unsigned long long>(first), static_cast<unsigned long long>(block1), static_cast<unsigned long long>(quiet),
                    static_cast<unsigned long long>(one), static_cast<unsigned long long>(quiet2), static_cast<unsigned long long>(loaded), static_cast<unsigned long long>(all),
                    static_cast<unsigned long long>(quiet3));
      // (an effect's song holds at most host::kMaxEffectParams of them)
      const uint64_t inSong = static_cast<uint64_t>(std::min(nParams, host::kMaxEffectParams));
      expect(!own.empty() && st.params.size() == inSong && first == inSong && quiet == 0 && one == 1 && quiet2 == 0 && loaded == 0 && all == inSong && quiet3 == 0, why);
    }
    unsetenv("GRIDLINE_HEAVY_PARAMS");
    registerHeavy();
  }
  {  // PA-3: a parameter's text is asked of the plugin once for a value, again when the value moves or a second on
    registerHeavy();
    auto fx = createEffect(kHeavyFx);
    GridlineHeavyProbe* pr = heavyProbe();
    host::HostedInstance* hi = fx ? host::hostedInstance(fx.get()) : nullptr;
    if (!fx || !pr || !hi) {
      expect(false, "PA-3: the heavy effect, its instance and its probe");
    } else {
      PluginState st = defaultPluginState(kHeavyFx);
      fx->prepareHost(st, kSr);
      const float v = st.params.size() > 3 ? st.params[3] : 0.5f;
      auto asks = [&](int times, float value, int index = 3) {
        const uint64_t t0 = pr->paramText.load();
        std::string text;
        for (int k = 0; k < times; ++k) text = hi->paramText(index, value);
        return std::make_pair(pr->paramText.load() - t0, text);
      };
      const auto same = asks(100, v);             // a list drawn 100 frames: one text
      const auto moved = asks(100, v > 0.5f ? 0.25f : 0.75f);  // its value moved: asked again, once
      std::this_thread::sleep_for(std::chrono::milliseconds(1100));
      const auto later = asks(100, v > 0.5f ? 0.25f : 0.75f);  // a second on: asked again (a text may change by itself)
      char why[240];
      std::snprintf(why, sizeof why, "PA-3: 100 frames of the same value: %llu asks (1; before K-546: 100), moved: %llu (1), a second later: %llu (1); text '%s'",
                    static_cast<unsigned long long>(same.first), static_cast<unsigned long long>(moved.first), static_cast<unsigned long long>(later.first),
                    same.second.c_str());
      expect(same.first == 1 && moved.first == 1 && later.first == 1 && !same.second.empty() && same.second != moved.second, why);

      // PA-4: a text that depends on another parameter (the heavy plugin's parameter 2 is in bars once parameter 1 is
      // at 0.75 or more, as a rate on a sync switch): that one moved from Gridline's side, the next frame asks again
      const float v2 = st.params.size() > 2 ? st.params[2] : 0.5f;
      const auto before = asks(10, v2, 2);
      ProcessContext c;
      c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true;
      std::vector<float> L(128, 0.01f), R(128, 0.01f);
      st.params[1] = 1.0f;  // as from automation or a knob: the engine sends it
      for (int k = 0; k < 4; ++k) fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 128);
      host::UiUpdate u;
      hi->pumpUi(u);  // the frame's pump: the controller is told
      const auto after = asks(10, v2, 2);
      char why4[260];
      std::snprintf(why4, sizeof why4, "PA-4: parameter 1 moved from Gridline's side: parameter 2 asked %llu times in the next 10 frames (1; stale: 0), "
                    "text '%s' -> '%s'", static_cast<unsigned long long>(after.first), before.second.c_str(), after.second.c_str());
      expect(before.first <= 1 && after.first == 1 && after.second.find("bars") != std::string::npos, why4);

      // PA-5 (a perf line, no behaviour change): the latency / tail asks of 60 interface frames a second (GitHub #92's
      // look every 15 frames: latency, tail, rest tail; the coordinator 12-18 kept it as is)
      const uint64_t k0 = host::latencyTailAsks();
      const auto t0 = std::chrono::steady_clock::now();
      for (int f = 0; f < 60; ++f) {
        host::UiUpdate uf;
        hi->pumpUi(uf);
        std::this_thread::sleep_for(std::chrono::microseconds(16667));
      }
      const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      const double perSec = static_cast<double>(host::latencyTailAsks() - k0) / secs;
      char why5[200];
      std::snprintf(why5, sizeof why5, "PA-5: latency and tail asks at 60 frames a second: %.1f a second (12 expected: 4 looks x 3 asks; at most 15)", perSec);
      expect(perSec > 0 && perSec <= 15.0, why5);
    }
  }
}

// ---------------------------------------------------------------- K-546: minimised VST3 interfaces (X11 run loop)
#if !defined(__APPLE__) && !defined(_WIN32)
// A plugin's timer handler that counts its ticks.
class CountTimer final : public Steinberg::Linux::ITimerHandler {
 public:
  std::atomic<int> ticks{0};
  void PLUGIN_API onTimer() override { ++ticks; }
  Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID, void** obj) override {
    *obj = nullptr;
    return Steinberg::kNoInterface;
  }
  Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
  Steinberg::uint32 PLUGIN_API release() override { return 1; }
};
// VL-1: two editors' plugins each register a 10 ms timer through their own frame's run loop; one window is minimised:
// its timer slows to 4 a second (250 ms apart) while the other keeps its pace, and is back to its pace once restored.
void vst3Loop() {
  vst3::PlugFrame a, b;
  void* ra = nullptr;
  void* rb = nullptr;
  a.queryInterface(Steinberg::Linux::IRunLoop::iid, &ra);
  b.queryInterface(Steinberg::Linux::IRunLoop::iid, &rb);
  auto* la = static_cast<Steinberg::Linux::IRunLoop*>(ra);
  auto* lb = static_cast<Steinberg::Linux::IRunLoop*>(rb);
  if (!la || !lb) {
    expect(false, "VL-1: each frame gives its plugin a run loop");
    return;
  }
  CountTimer ta, tb;
  la->registerTimer(&ta, 10);
  lb->registerTimer(&tb, 10);
  auto run = [&](double seconds) {  // the UI thread's pump, about 200 times a second
    const int a0 = ta.ticks, b0 = tb.ticks;
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < end) {
      vst3::runLoop()->pump();
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return std::make_pair(static_cast<double>(ta.ticks - a0) / seconds, static_cast<double>(tb.ticks - b0) / seconds);
  };
  const auto shown = run(1.0);
  a.setHidden(true);
  const auto hidden = run(2.0);
  a.setHidden(false);
  const auto back = run(1.0);
  la->unregisterTimer(&ta);
  lb->unregisterTimer(&tb);
  la->release();
  lb->release();
  char why[300];
  std::snprintf(why, sizeof why, "VL-1: 10 ms timers, ticks a second (a / b): shown %.0f / %.0f, a minimised %.1f / %.0f (a at most 5: 250 ms apart and the tick as it hides; b at least 40), "
                "a restored %.0f / %.0f (a at least 40)", shown.first, shown.second, hidden.first, hidden.second, back.first, back.second);
  expect(shown.first >= 40 && hidden.first <= 5.0 && hidden.first >= 1.0 && hidden.second >= 40 && back.first >= 40, why);
}
#else
void vst3Loop() {}
#endif

// ---------------------------------------------------------------- fix 7
// The plugin's own values (CLAP: read from the plugin) equal the song's, parameter by parameter.
int valuesDiffer(Generator& g, const PluginState& st) {
  host::HostedInstance* hi = host::hostedInstance(&g);
  if (!hi) return -1;
  host::Backend* b = hi->backend();
  const auto& ps = b->params();
  int differ = 0;
  for (size_t k = 0; k < ps.size() && k < st.params.size(); ++k)
    if (std::fabs(b->paramNormalized(ps[k].id) - static_cast<double>(st.params[k])) > 1e-6) ++differ;
  return differ;
}

void paramFlood() {  // FL-1: more changes in one block than the plugin's list holds: none lost, in order
  for (const bool sandboxed : {false, true}) {
  setenv("GRIDLINE_HEAVY_PARAMS", "4096", 1);
  registerHeavy();
  host::setRunInSandbox(kHeavySynth, sandboxed);
  if (sandboxed) host::sandboxTestWaitForAnswers(true);  // (every block answered: what arrives, not how fast)
  auto g = createGenerator(kHeavySynth);
  GridlineHeavyProbe* pr = heavyProbe();
  if (!g || !pr) {
    expect(false, "FL-1: the heavy instrument (4096 parameters) and its probe");
  } else {
    PluginState st = defaultPluginState(kHeavySynth);
    g->prepareHost(st, kSr);
    ProcessContext c;
    c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true;
    std::vector<float> L(128), R(128);
    auto run = [&](int blocks) {
      const uint64_t e0 = pr->paramEvents.load();
      for (int k = 0; k < blocks; ++k) g->process(st, ChannelAux{}, c, L.data(), R.data(), 128);
      return pr->paramEvents.load() - e0;
    };
    const uint64_t first = run(10);  // every value once (a new instance: the song's values are the truth)
    const int differFirst = valuesDiffer(*g, st);
    uint64_t changed = 0;
    for (size_t k = 0; k < st.params.size(); ++k) {  // all moved in one block (those that land on their old value are not sent)
      const float v = 0.1f + 0.8f * static_cast<float>((k * 37) % 101) / 100.0f;
      changed += v != st.params[k] ? 1 : 0;
      st.params[k] = v;
    }
    const uint64_t moved = run(10);
    const int differMoved = valuesDiffer(*g, st);
    char why[300];
    std::snprintf(why, sizeof why, "FL-1%s: %zu parameters, all sent in one block into a list of 2048: %llu arrived at first (%d differ), %llu of %llu changed after all moved (%d differ)",
                  sandboxed ? " (in its own process)" : "", st.params.size(), static_cast<unsigned long long>(first), differFirst, static_cast<unsigned long long>(moved),
                  static_cast<unsigned long long>(changed), differMoved);
    // (in its own process the probe counts in the other process: the plugin's values are what is checked)
    expect(st.params.size() == 4096 && (sandboxed || (first == 4096 && moved == changed)) && changed > 4000 && differFirst == 0 && differMoved == 0, why);
  }
  g.reset();
  host::sandboxTestWaitForAnswers(false);
  host::setRunInSandbox(kHeavySynth, false);
  }
  unsetenv("GRIDLINE_HEAVY_PARAMS");
  registerHeavy();
}

// FL-2: a plugin that takes no change at all in a block (its list holds none): the change it never took is
// counted, and the plugin report says so (text and JSON).
void refusedCounted() {
  setenv("GRIDLINE_TEST_CLAP_EVENT_CAP", "0", 1);
  registerHeavy();
  const Song s = oneHit(15, false);
  ProgramBuilder b;
  b.setSampleRate(kSr);
  AudioEngine e(kSr);
  e.setOffline(true);
  e.setThreads(1);
  const auto prog = b.build(s);
  e.setProgram(prog);
  e.setMode(PlayMode::Pattern);
  e.setPattern(s.patterns[0].id);
  e.play();
  std::vector<float> out(256);
  e.processInterleaved(out.data(), 128);  // one block: every value is due, none fits
  const host::report::Report r = host::report::collect(s, *prog, kSr);
  const host::report::Row* row = nullptr;
  for (const auto& x : r.rows)
    if (x.type == kHeavyFx) row = &x;
  const std::string health = row ? host::report::healthText(*row) : std::string();
  const std::string text = host::report::toText(r);
  const Json j = host::report::toJson(r);
  bool inJson = false;
  if (const Json* rows = j.find("plugins"))
    for (const Json& x : rows->array)
      if (const Json* d = x.find("droppedChanges"); d && d->number == 1) inJson = true;
  char why[300];
  std::snprintf(why, sizeof why, "FL-2: a plugin whose list takes no change: %d change counted as lost after one block, the report says \"%s\"",
                row ? row->droppedChanges : -1, health.c_str());
  expect(row && row->droppedChanges == 1 && health == "Refused 1 parameter change: it was lost" && text.find(health) != std::string::npos && inJson, why);
  unsetenv("GRIDLINE_TEST_CLAP_EVENT_CAP");
  registerHeavy();
}

// Sanitizer check: one thread prepares (its state, then none; another sample rate) while another runs blocks.
void paramsRace() {
  setenv("GRIDLINE_HEAVY_PARAMS", "256", 1);
  registerHeavy();
  auto fx = createEffect(kHeavyFx);
  if (!fx) {
    expect(false, "PR-1: the heavy effect");
    return;
  }
  PluginState st = defaultPluginState(kHeavyFx);
  fx->prepareHost(st, kSr);
  std::string own;
  if (auto* hi = host::hostedInstance(fx.get())) hi->captureState(own);
  std::atomic<bool> stop{false};
  std::atomic<uint64_t> blocks{0};
  PluginState audioSt = st;  // (the audio thread's own copy of the song's values, as the engine has)
  std::thread audio([&] {
    ProcessContext c;
    c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true;
    std::vector<float> L(128, 0.01f), R(128, 0.01f);
    uint64_t k = 0;
    while (!stop.load()) {
      audioSt.params[static_cast<size_t>(k % 8)] = 0.3f + 0.4f * static_cast<float>(k % 5) / 5.0f;
      fx->processAux(audioSt, ChannelAux{}, c, L.data(), R.data(), 128);
      ++k;
      blocks.fetch_add(1);
    }
  });
  int prepares = 0;
  const auto t0 = std::chrono::steady_clock::now();
  while (std::chrono::steady_clock::now() - t0 < std::chrono::seconds(3)) {
    PluginState p = st;
    p.data = (prepares % 2) ? own : std::string();
    fx->prepareHost(p, (prepares % 3) == 2 ? 44100.0 : kSr);
    ++prepares;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  stop.store(true);
  audio.join();
  char why[200];
  std::snprintf(why, sizeof why, "PR-1: %d prepares while %llu blocks ran on another thread (run under ASan / TSan: no report)", prepares,
                static_cast<unsigned long long>(blocks.load()));
  expect(prepares > 50 && blocks.load() > 1000, why);
  unsetenv("GRIDLINE_HEAVY_PARAMS");
  registerHeavy();
}

void paramsCpu() {
  {  // PC-1: 2048 parameters changed in one block of a VST3 plugin: their queues found in O(1) each
    vst3::ParameterChanges pc(2048);
    uint64_t best = UINT64_MAX;
    for (int round = 0; round < 20; ++round) {
      const uint64_t t0 = threadNs();
      for (int k = 0; k < 2048; ++k) pc.queueFor(spreadId(k));
      pc.clear();
      best = std::min(best, threadNs() - t0);
    }
    char why[200];
    std::snprintf(why, sizeof why, "PC-1: the queues of 2048 parameters changed in a block: %.1f us (limit 200; before: 1.1 ms)", static_cast<double>(best) / 1e3);
    expect(best < 200000, why);
  }
  {  // PC-2: a block with nothing changed costs no more with 2048 parameters than with 4
    // Four instances of each, measured in turns in many short rounds, the best of each kind (K-795): a burst of other
    // work meets both kinds alike, and about one instance in a few hundred is 0.6 us a block slower for as long as it
    // lives, whatever its parameters, by the physical memory it got. (Before: one kind after the other, the 4 parameters
    // with two instances to be the best of, the 2048 with one.)
    struct Fx {
      std::unique_ptr<Effect> fx;
      PluginState st;
    };
    std::vector<Fx> few, many;
    std::vector<float> L(128, 0.01f), R(128, 0.01f);
    ProcessContext c;
    c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true;
    const ScopedFlushDenormals ftz;
    auto blockUs = [&](Fx& f, int count) {
      const uint64_t t0 = threadNs();
      for (int k = 0; k < count; ++k) f.fx->processAux(f.st, ChannelAux{}, c, L.data(), R.data(), 128);
      return static_cast<double>(threadNs() - t0) / 1e3 / count;
    };
    auto start = [&](std::vector<Fx>& to, int nParams) {
      setenv("GRIDLINE_HEAVY_PARAMS", std::to_string(nParams).c_str(), 1);
      registerHeavy();
      for (int k = 0; k < 4; ++k) {
        Fx f;
        f.fx = createEffect(kHeavyFx);
        if (!f.fx) return false;
        f.st = defaultPluginState(kHeavyFx);
        f.fx->prepareHost(f.st, kSr);
        blockUs(f, 100);
        to.push_back(std::move(f));
      }
      return true;
    };
    const bool made = start(few, 4) && start(many, 2048);
    double bestFew = 1e9, bestMany = 1e9;
    for (int round = 0; made && round < 100; ++round)
      for (size_t k = 0; k < few.size(); ++k) {
        bestFew = std::min(bestFew, blockUs(few[k], 200));
        bestMany = std::min(bestMany, blockUs(many[k], 200));
      }
    char why[220];
    std::snprintf(why, sizeof why, "PC-2: a block with nothing changed: %.2f us with 2048 parameters (990 in the song), %.2f us with 4 (at most 0.8 us more; before: 2.3 us more)", bestMany, bestFew);
    expect(made && many[0].st.params.size() > 900 && bestMany - bestFew < 0.8, why);
    unsetenv("GRIDLINE_HEAVY_PARAMS");
    registerHeavy();
  }
}

// RP-5: a real helper of an older Gridline (K546_OLD_HELPER=<its gridline executable>, protocol 4) with this
// one: refused cleanly with a clear reason, no crash, no hang; then this Gridline's own helper starts it.
// Returns false (ctest: Skipped, exit 77) without one: the old helper is kept outside the repository.
bool sandboxOldHelper() {
  const char* old = std::getenv("K546_OLD_HELPER");
  if (!old || !*old) {
    std::printf("# SKIP RP-5: K546_OLD_HELPER is not set (the gridline executable of a Gridline from before K-546 fix 5)\n");
    return false;
  }
  setenv("GRIDLINE_HEAVY_PARAMS", "64", 1);
  registerHeavy();
  host::setRunInSandbox(kHeavyFx, true);
  host::setChildExecutable(old);
  const auto t0 = std::chrono::steady_clock::now();
  auto fx = createEffect(kHeavyFx);
  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  const std::string err = host::lastError();
  host::setChildExecutable(GRIDLINE_CLI_EXE);
  char why[400];
  std::snprintf(why, sizeof why, "RP-5: an older Gridline's helper is refused in %.1f s with a clear reason (\"%s\")", secs, err.c_str());
  expect(!fx && secs < 15 && err.find("another version") != std::string::npos, why);
  auto again = createEffect(kHeavyFx);
  expect(again && host::hostedInstance(again.get()) && host::hostedInstance(again.get())->sandboxed(), "RP-5: then this Gridline's own helper starts it as usual");
  host::setRunInSandbox(kHeavyFx, false);
  unsetenv("GRIDLINE_HEAVY_PARAMS");
  registerHeavy();
  return true;
}

// R-6
void restCpu() {
#if defined(__linux__)
  setenv("GRIDLINE_HEAVY_DSP_US", "300", 1);
  setenv("GRIDLINE_HEAVY_TAIL", "0", 1);
  setenv("GRIDLINE_HEAVY_PARAMS", "16", 1);
  registerHeavy();
  const Song s = oneHit(15, false);
  ProgramBuilder b;
  b.setSampleRate(kSr);
  AudioEngine e(kSr);
  e.setThreads(1);
  e.setProgram(b.build(s));
  e.setMode(PlayMode::Pattern);
  e.setPattern(s.patterns[0].id);
  e.play();
  const int frames = 256;
  std::vector<float> out(static_cast<size_t>(frames) * 2);
  for (int k = 0; k < static_cast<int>(6.5 * kSr / frames); ++k) e.processInterleaved(out.data(), frames);  // (the kick, then silence past the 4 s hold)
  const auto period = std::chrono::nanoseconds(static_cast<int64_t>(1e9 * frames / kSr));
  const int blocks = static_cast<int>(4.0 * kSr / frames);  // (still inside the 16 s bar)
  const uint64_t c0 = processCpu(getpid());
  const auto t0 = std::chrono::steady_clock::now();
  for (int k = 0; k < blocks; ++k) {
    e.processInterleaved(out.data(), frames);
    std::this_thread::sleep_until(t0 + period * (k + 1));
  }
  const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  const double pct = 100.0 * static_cast<double>(processCpu(getpid()) - c0) / 1e9 / wall;
  char why[200];
  std::snprintf(why, sizeof why, "R-6: an idle-heavy plugin (300 us a block) silent while playing: Gridline %.1f%% of a core (limit 2; before about 6.5)", pct);
  expect(pct <= 2.0, why);
  unsetenv("GRIDLINE_HEAVY_DSP_US");
  unsetenv("GRIDLINE_HEAVY_TAIL");
  unsetenv("GRIDLINE_HEAVY_PARAMS");
  registerHeavy();
#else
  std::printf("# restcpu: Linux only (it reads every thread's CPU from /proc)\n");
#endif
}

}  // namespace

// ---------------------------------------------------------------- faint tails (K-471 P9 / user decision 12-18 (4))
// Project L (gridline bench --make-project L: 120 tracks of EQ, compressor, delay, chorus, reverb and limiter)
// opened and left stopped, the engine realtime: the time until every built-in effect is left out of the
// blocks (resting by K-64's exact silence or by the faint rule), and the engine's processing time over
// the first 10 s. FT-1: every effect rests within 10 s of the open (the K-142 idle checks' settle).
void faintTails() {
  Song s;
  std::string err;
  if (!benchsongs::make("L", s, &err)) {
    expect(false, ("FT: project L: " + err).c_str());
    return;
  }
  ProgramBuilder b;
  b.setSampleRate(kSr);
  AudioEngine e(kSr);
  e.setThreads(1);
  const auto prog = b.build(s);
  e.setProgram(prog);
  constexpr int kBlock = 512;
  std::vector<float> out(static_cast<size_t>(kBlock) * 2);
  auto running = [&](std::map<std::string, int>* byType) {
    int n = 0;
    for (const auto& m : prog->mixer)
      for (const auto& sl : m.slots) {
        if (!sl.rt || !sl.rt->fx || !sl.enabled) continue;
        const bool rested = sl.rt->resting || (sl.restFrames > 0 && sl.rt->quiet >= sl.restFrames);
        if (rested) continue;
        ++n;
        if (byType) ++(*byType)[sl.rt->type];
      }
    return n;
  };
  const int total = running(nullptr);
  const int blocksPerSec = static_cast<int>(kSr / kBlock);
  double allAt = -1, cpu10 = 0;
  std::string trace;
  for (int sec = 0; sec < 60 && allAt < 0; ++sec) {
    const auto t0 = std::chrono::steady_clock::now();
    for (int k = 0; k < blocksPerSec; ++k) {
      e.processInterleaved(out.data(), kBlock);
      if (allAt < 0 && running(nullptr) == 0) allAt = sec + static_cast<double>(k + 1) / blocksPerSec;
    }
    if (sec < 10) cpu10 += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    e.collectGarbage();
    std::map<std::string, int> by;
    const int r = running(&by);
    char line[300];
    int len = std::snprintf(line, sizeof line, "%ds %d", sec + 1, r);
    for (const auto& [t, c] : by) len += std::snprintf(line + len, sizeof line - static_cast<size_t>(len), " %s %d", t.c_str() + 3, c);
    trace += std::string("#   ") + line + "\n";
  }
  std::fputs(trace.c_str(), stdout);
  char why[300];
  std::snprintf(why, sizeof why, "FT-1: project L stopped after the open: all %d built-in effects rest %.1f s after it (limit 10 s); "
                "the engine took %.0f ms over the first 10 s (%.1f%% of one core)", total, allAt, cpu10 * 1000.0, cpu10 * 10.0);
  expect(allAt >= 0 && allAt <= 10.0, why);
}

// FT-2: a delay rests only once its repeats are at or below -120 dBFS. Model 1, 2 s, 90 % feedback after one kick
// hit, stopped: the engine with resting on against resting off (lockstep), 300 s: the outputs never differ
// above -120 dBFS, and from the block it rested on, the never-resting run's output stays at or below it.
// FT-3: the delay's faint gap follows its time: 300 ms, then 2.5 s.
void delayFaint() {
  using namespace pp;
  Document d(makeEmptySong());
  const ObjectId ch = d.addChannel("Kick", "gl.kick");
  Song s = d.song();
  s.channel(ch)->mixerTrack = s.mixer[1].id;
  PluginState dl = defaultPluginState("gl.delay");
  auto set = [&](PluginState& st, int k, float v) {
    if (st.params.size() <= static_cast<size_t>(k)) st.params.resize(static_cast<size_t>(k) + 1, 0.f);
    st.params[static_cast<size_t>(k)] = v;
  };
  set(dl, DlyModel, 1), set(dl, DlySync, 0), set(dl, DlyTimeMs, 2000), set(dl, DlyFeedback, 0.9f), set(dl, DlyDry, 1), set(dl, DlyWet, 1);
  s.mixer[1].slots[0].plugin = dl;
  struct Run {
    ProgramBuilder b;
    AudioEngine e{kSr};
    std::shared_ptr<const Program> prog;
  };
  Run on, off;
  for (Run* r : {&on, &off}) {
    r->b.setSampleRate(kSr);
    r->e.setThreads(1);
    r->e.setRestInstruments(r == &on);
    r->prog = r->b.build(s);
    r->e.setProgram(r->prog);
    r->e.noteOn(ch, 36, 1.0f);
  }
  const EffectRuntime* rt = on.prog->mixer[1].slots[0].rt.get();
  constexpr int kBlock = 512;
  std::vector<float> a(kBlock * 2), b(kBlock * 2);
  double worst = 0, afterRest = 0, restAt = -1, peak = 0;
  const int blocks = static_cast<int>(300 * kSr / kBlock);
  for (int k = 0; k < blocks; ++k) {
    on.e.processInterleaved(a.data(), kBlock);
    off.e.processInterleaved(b.data(), kBlock);
    double bp = 0;
    for (int i = 0; i < kBlock * 2; ++i) {
      worst = std::max(worst, static_cast<double>(std::fabs(a[static_cast<size_t>(i)] - b[static_cast<size_t>(i)])));
      bp = std::max(bp, static_cast<double>(std::fabs(b[static_cast<size_t>(i)])));
    }
    peak = std::max(peak, bp);
    if (restAt < 0 && rt && rt->resting) restAt = (k + 1) * kBlock / kSr;
    if (restAt >= 0) afterRest = std::max(afterRest, bp);
    if ((k & 255) == 0) {
      on.e.collectGarbage();
      off.e.collectGarbage();
    }
  }
  char why[300];
  std::snprintf(why, sizeof why, "FT-2: a 2 s delay at 90 %% feedback after one hit (peak %.2f): rested at %.1f s; the never-resting run after that "
                "peaks %.3g (%.1f dBFS, limit -120); worst difference over 300 s %.3g", peak, restAt, afterRest, 20 * std::log10(std::max(afterRest, 1e-12)), worst);
  expect(peak > 0.1 && restAt > 0 && afterRest <= 1e-6 && worst <= 1e-6, why);
  // FT-3
  std::unique_ptr<Effect> fx = createEffect("gl.delay");
  PluginState st = dl;
  set(st, DlyTimeMs, 300);
  ProcessContext c;
  c.sampleRate = kSr, c.tempo = 120, c.ppq = 96;
  std::vector<float> L(256, 0.f), R(256, 0.f);
  fx->process(st, c, L.data(), R.data(), 256);
  const int g300 = fx->faintGap();
  set(st, DlyTimeMs, 2500);
  fx->process(st, c, L.data(), R.data(), 256);
  const int g2500 = fx->faintGap();
  std::snprintf(why, sizeof why, "FT-3: the delay's faint gap follows its time: 300 ms -> %.2f s, 2.5 s -> %.2f s (was 12.5 s whatever the time)",
                g300 / kSr, g2500 / kSr);
  expect(g300 >= 0.3 * kSr && g300 < 1.0 * kSr && g2500 >= 2.5 * kSr && g2500 < 3.5 * kSr, why);
}

int main(int argc, char** argv) {
  gl::test::hermeticTestEnv("k546");
  // K546_CHILD_EXE: the sandbox's child from another build (fail-first: a build from before a fix).
  const char* child = std::getenv("K546_CHILD_EXE");
  host::setChildExecutable(child && *child ? child : GRIDLINE_CLI_EXE);
  expect(registerHeavy(), "the heavy CLAP test plugin registers");
  const std::string part = argc > 1 ? argv[1] : "all";
  if (part == "park" || part == "all") parkSame();
  if (part == "park" || part == "all") parkBehindOwnTrack();
  if (part == "parkcpu" || part == "all") parkCpu();
  if (part == "sandbox" || part == "all") sandboxFtz();
  if (part == "sandboxcpu" || part == "all") sandboxCpu();
  if (part == "rest" || part == "all") restPlaying();
  if (part == "restcpu" || part == "all") restCpu();
  if (part == "rpc" || part == "all") sandboxRpc();
  if (part == "params" || part == "all") paramsSame();
  if (part == "vst3loop" || part == "all") vst3Loop();
  if (part == "flood" || part == "all") {
    paramFlood();
    refusedCounted();
  }
  if (part == "paramsrace") paramsRace();
  if (part == "faint" || part == "all") {
    faintTails();
    delayFaint();
  }
  if (part == "paramscpu" || part == "all") paramsCpu();
  if (part == "rpcold" && !sandboxOldHelper()) {
    finish();
    return 77;  // (ctest: Skipped)
  }
  return finish();
}
