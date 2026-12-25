// Gridline - K-474 M1/M3 (0.8.0): the paced engine driver and the dropout counter.
//   dropouts  (T-5) DeadlineCounter's verdicts, and the engine's CallbackClock counting device callbacks,
//             misses and near misses (a callback held past its deadline is one miss; no deadline, none).
//   identity  (T-1) the realtime path (gate, rest, heavy estimate as in the app) with every block forced
//             onto every thread: 1, 2, 4 and 8 threads give bit-identical output at 64, 256 and 1024 frames.
//             Until now that was proven for offline renders only.
//   paced     the paced driver itself: a short paced run of the "light" set keeps time (callbacks as many
//             as the seconds ask, a wake jitter it reports, a hash), and every benchmark set builds.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include "Check.h"
#include "fixtures/TestSong.h"
#include "../src/engine/AudioEngine.h"
#include "../src/engine/BenchSongs.h"
#include "../src/engine/DeadlineCounter.h"
#include "../src/engine/PacedDriver.h"
#include "../src/engine/Program.h"
#include "../src/core/RealtimeThread.h"
#include "../src/engine/WorkerPool.h"

using namespace gl;

namespace {

void sincePlay() {  // I-1: the Performance window's count since playback began
  DropoutsSincePlay d;
  d.update(false, 5, 2);
  expect(d.dropouts(5) == 5, "since play: before any play, everything the engine counted");
  d.update(true, 5, 2);
  expect(d.dropouts(5) == 0 && d.xruns(2) == 0, "since play: starting to play starts from zero");
  d.update(true, 8, 3);
  expect(d.dropouts(8) == 3 && d.xruns(3) == 1, "since play: dropouts and xruns while playing are counted");
  d.update(false, 8, 3);
  expect(d.dropouts(8) == 3, "since play: stopped, the last run's count stays");
  d.update(true, 8, 3);
  expect(d.dropouts(9) == 1, "since play: playing again starts again");
  DropoutsSincePlay r;
  r.update(true, 10, 0);
  expect(r.dropouts(2) == 2, "since play: an engine that started over (a new device) counts from its own start");
}

void dropouts() {
  expect(DeadlineCounter::judge(0.5e-3, 1e-3) == DeadlineCounter::InTime, "judge: half the period is in time");
  expect(DeadlineCounter::judge(0.8e-3, 1e-3) == DeadlineCounter::InTime, "judge: exactly 80 % is still in time");
  expect(DeadlineCounter::judge(0.85e-3, 1e-3) == DeadlineCounter::Near, "judge: 85 % is a near miss");
  expect(DeadlineCounter::judge(1e-3, 1e-3) == DeadlineCounter::Near, "judge: exactly the period is a near miss, not a dropout");
  expect(DeadlineCounter::judge(1.01e-3, 1e-3) == DeadlineCounter::Missed, "judge: over the period is a dropout");
  expect(DeadlineCounter::judge(5.0, 0.0) == DeadlineCounter::InTime, "judge: no period (no deadline) is never a dropout");
  expect(DeadlineCounter::judge(std::nan(""), 1e-3) == DeadlineCounter::InTime, "judge: a time that is not a number counts as in time");

  AudioEngine eng(44100);
  expect(eng.deviceCallbacks() == 0 && eng.deadlineMisses() == 0, "engine: nothing counted at the start");
  {  // a 64-frame callback (1.45 ms) held for 10 ms: one dropout
    const AudioEngine::CallbackClock c(eng, 64);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  expect(eng.deviceCallbacks() == 1 && eng.deadlineMisses() == 1 && eng.deadlineNearMisses() == 0, "engine: a callback held past its deadline is one dropout");
  {  // a one-second buffer that returns at once: in time
    const AudioEngine::CallbackClock c(eng, 44100);
  }
  expect(eng.deviceCallbacks() == 2 && eng.deadlineMisses() == 1, "engine: a quick callback is counted and in time");
  {  // no deadline (a freewheeling driver): not counted at all
    const AudioEngine::CallbackClock c(eng, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  expect(eng.deviceCallbacks() == 2 && eng.deadlineMisses() == 1, "engine: a callback with no deadline is not counted");
  // processInterleaved times itself: an empty engine handing out 1024-frame buffers at 8 kHz (128 ms each).
  AudioEngine slow(8000);
  std::vector<float> out(2048);
  for (int k = 0; k < 20; ++k) slow.processInterleaved(out.data(), 1024);
  expect(slow.deviceCallbacks() == 20 && slow.deadlineMisses() == 0, "engine: processInterleaved counts each device callback");
  std::vector<float> out4(4096);
  slow.processInterleaved(out4.data(), 1024, 4);  // the multichannel device path counts once, too
  expect(slow.deviceCallbacks() == 21, "engine: the multichannel processInterleaved counts one callback");
}

// The realtime path, unpaced, forced parallel: the output's hash. Each run builds its own Program: the
// instruments and effects live in it, so a second engine on the same Program would start from the first
// one's voices and tails.
uint64_t realtimeHash(const Song& song, int threads, int frames, double seconds, uint64_t* parallel) {
  ProgramBuilder b;
  b.setSampleRate(48000);
  b.setPdc(true);
  const auto prog = b.build(song);
  auto eng = std::make_unique<AudioEngine>(48000);
  eng->setTestWallClock(0);  // the block's wall time is the same in every run
  eng->setProgram(prog);
  eng->setLooping(true);
  eng->setMode(PlayMode::Song);
  eng->setThreads(threads);
  eng->setForceParallel(true);
  eng->play();
  PacedOptions o;
  o.frames = frames;
  o.sampleRate = 48000;
  o.seconds = seconds;
  o.warmup = 0;
  o.fastForward = true;
  const PacedResult r = runPaced(*eng, o);
  if (parallel) *parallel = r.parallelBlocks;
  return r.hash;
}

void identity() {
  const Song song = makeTestSong();
  for (int frames : {64, 256, 1024}) {
    uint64_t par1 = 0;
    const uint64_t ref = realtimeHash(song, 1, frames, 8.0, &par1);
    const uint64_t again = realtimeHash(song, 1, frames, 8.0, nullptr);
    char name[160];
    std::snprintf(name, sizeof name, "realtime path, %d frames: one thread gives the same output twice", frames);
    expect(ref == again, name);
    for (int th : {2, 4, 8}) {
      uint64_t par = 0;
      const uint64_t h = realtimeHash(song, th, frames, 8.0, &par);
      std::snprintf(name, sizeof name, "realtime path, %d frames: %d threads bit-identical to one (%llu blocks shared out)", frames, th,
                    static_cast<unsigned long long>(par));
      expect(h == ref, name);
      std::snprintf(name, sizeof name, "realtime path, %d frames, %d threads: blocks really were shared out", frames, th);
      expect(par > 0, name);
    }
    std::snprintf(name, sizeof name, "realtime path, %d frames: one thread shares nothing out", frames);
    expect(par1 == 0, name);
  }
}

void paced() {
  for (const auto& n : benchsongs::names()) {
    if (n == "XL") continue;  // writes 300 MB of samples: the benchmark scripts make it
    Song s;
    std::string err;
    const bool ok = benchsongs::make(n, s, &err);
    expect(ok && !s.channels.empty(), ("benchmark set builds: " + n).c_str());
  }
  {
    Song a, b, c;
    benchsongs::make("M", a);
    benchsongs::make("M", b);
    benchsongs::make("M", c, nullptr, "", 2);
    expect(projectToText(a) == projectToText(b), "benchmark set M: the same seed gives the same project");
    expect(projectToText(a) != projectToText(c), "benchmark set M: another seed gives another project");
    std::printf("# M sizes: %zu channels, %zu clips, %zu notes, %zu mixer tracks\n", a.channels.size(), a.playlist.size(),
                benchsongs::noteCount(a), a.mixer.size());
    expect(a.channels.size() == 60 && a.playlist.size() == 410 && benchsongs::noteCount(a) == 20000 && a.mixer.size() == makeEmptySong().mixer.size() + 40,
           "benchmark set M: 60 channels, 400 + 10 clips, 20 000 notes, 40 tracks added to the empty song's mixer");
  }
  Song s;
  benchsongs::make("light", s);
  ProgramBuilder b;
  b.setSampleRate(48000);
  const auto prog = b.build(s);
  auto eng = std::make_unique<AudioEngine>(48000);
  eng->setProgram(prog);
  eng->setLooping(true);
  eng->setMode(PlayMode::Pattern);
  eng->setPattern(s.patterns[0].id);
  eng->setThreads(2);
  eng->play();
  PacedOptions o;
  o.frames = 256;
  o.sampleRate = 48000;
  o.seconds = 1.0;
  o.warmup = 0.2;
  const PacedResult r = runPaced(*eng, o);
  std::printf("# paced light: %llu callbacks, p50 %.3f p99 %.3f max %.3f, wake p99 %.0f us, wall %.3f s, misses %llu\n",
              static_cast<unsigned long long>(r.callbacks), r.p50, r.p99, r.max, r.wakeP99Us, r.wallSec,
              static_cast<unsigned long long>(r.misses));
  expect(r.callbacks == 188, "paced: one second of 256-frame buffers at 48 kHz is 188 callbacks");
  expect(r.wallSec > 0.9 && r.wallSec < 3.0, "paced: the measured part takes about its own length (paced, not flat out)");
  expect(r.p50 > 0 && r.p50 < 1.0 && r.max >= r.p99 && r.p99 >= r.p50, "paced: callback shares are ordered and below the period at the median");
  uint64_t inHist = 0;
  for (uint32_t h : r.histogram) inHist += h;
  expect(inHist == r.callbacks && r.histogram.size() == 41, "paced: every callback lands in the histogram");
  expect(r.hash != 0 && r.serialBlocks + r.parallelBlocks > 0, "paced: the engine played (blocks run, output hashed)");
  expect(eng->deviceCallbacks() >= r.callbacks, "paced: the engine's own dropout counter saw the callbacks too");
}

// T-3 (I-5, critical path first): the order tasks are handed out in follows measured weights, and never
// the sound. The bus set (a graph with depth) built with no weights, with weights by id and with the
// opposite weights renders bit-identical offline and on the realtime path with every block shared out
// over 4 threads; the weightings really do change the order.
uint64_t renderHash(const Song& s, const std::map<ObjectId, double>& w, bool realtime, std::vector<int>* seed) {
  ProgramBuilder b;
  b.setSampleRate(48000);
  b.setPdc(true);
  b.setTaskWeights(w);
  const auto prog = b.build(s);
  if (seed) *seed = prog->graph.seedOrder;
  auto eng = std::make_unique<AudioEngine>(48000);
  eng->setOffline(!realtime);
  eng->setTestWallClock(0);
  eng->setProgram(prog);
  eng->setLooping(true);
  eng->setMode(PlayMode::Pattern);
  eng->setPattern(s.patterns[0].id);
  eng->setThreads(4);
  if (realtime) eng->setForceParallel(true);
  eng->play();
  std::vector<float> out(2 * 256);
  uint64_t h = 1469598103934665603ull;
  for (int k = 0; k < 48000 * 3 / 256; ++k) {
    eng->processInterleaved(out.data(), 256);
    for (float v : out) {
      uint32_t u;
      std::memcpy(&u, &v, 4);
      h = (h ^ u) * 1099511628211ull;
    }
  }
  return h;
}

void criticalPath() {
  Song s;
  benchsongs::make("bus", s);
  std::map<ObjectId, double> byId, opposite;
  double k = 1;
  for (const auto& c : s.channels) byId[c.id] = k, opposite[c.id] = 1000 - k, k += 1;
  for (const auto& m : s.mixer) byId[m.id] = k, opposite[m.id] = 1000 - k, k += 1;
  const std::map<ObjectId, double> none;
  std::vector<int> seedNone, seedById, seedOpp;
  const uint64_t ref = renderHash(s, none, false, &seedNone);
  expect(renderHash(s, byId, false, &seedById) == ref, "critical path: offline, weights by id: bit-identical");
  expect(renderHash(s, opposite, false, &seedOpp) == ref, "critical path: offline, the opposite weights: bit-identical");
  expect(seedById != seedOpp, "critical path: the weightings change the order tasks are handed out in");
  const uint64_t rt = renderHash(s, none, true, nullptr);
  expect(renderHash(s, byId, true, nullptr) == rt, "critical path: realtime, 4 threads, weights by id: bit-identical");
  expect(renderHash(s, opposite, true, nullptr) == rt, "critical path: realtime, 4 threads, the opposite weights: bit-identical");
  // The order itself: the heaviest remaining path comes first, ties in serial order, the same every build.
  ProgramBuilder b;
  b.setSampleRate(48000);
  b.setTaskWeights(opposite);
  const auto p1 = b.build(s);
  const auto p2 = b.build(s);
  expect(p1->graph.seedOrder == p2->graph.seedOrder, "critical path: the same weights give the same order");
  bool sorted = true;
  for (size_t i = 1; i < p1->graph.seedOrder.size(); ++i)
    sorted = sorted && p1->graph.priority[static_cast<size_t>(p1->graph.seedOrder[i - 1])] >= p1->graph.priority[static_cast<size_t>(p1->graph.seedOrder[i])];
  expect(sorted && !p1->graph.seedOrder.empty(), "critical path: the ready queue starts with the heaviest remaining paths");
  bool depsSorted = true;
  for (const auto& ds : p1->graph.dependents)
    for (size_t i = 1; i < ds.size(); ++i) depsSorted = depsSorted && p1->graph.priority[static_cast<size_t>(ds[i - 1])] >= p1->graph.priority[static_cast<size_t>(ds[i])];
  expect(depsSorted, "critical path: tasks unblocked together are queued heaviest first");
  size_t seeded = 0;
  for (int t : p1->graph.serial) seeded += p1->graph.deps[static_cast<size_t>(t)] == 0;
  expect(seeded == p1->graph.seedOrder.size(), "critical path: every task without predecessors is seeded once");
  // The Performance view hands its measured weights over only when they changed enough.
  const std::map<ObjectId, double> w0{{1, 1.0}, {2, 0.5}};
  expect(!ProgramBuilder::taskWeightsDiffer(w0, w0), "weights: the same weights are not handed over again");
  expect(!ProgramBuilder::taskWeightsDiffer(w0, {{1, 1.04}, {2, 0.49}}), "weights: a move under 5 % is not handed over");
  expect(ProgramBuilder::taskWeightsDiffer(w0, {{1, 1.2}, {2, 0.5}}), "weights: a move over 5 % is handed over");
  expect(ProgramBuilder::taskWeightsDiffer(w0, {{1, 1.0}, {3, 0.5}}) && ProgramBuilder::taskWeightsDiffer(w0, {{1, 1.0}}),
         "weights: another set of tracks is handed over");
  expect(ProgramBuilder::taskWeightsDiffer({}, w0), "weights: the first weights are handed over");
}

// T-4 (I-3): the workers' scheduling follows the device buffer: setPeriod bumps a generation (only for a new
// value), an idle pool stays asleep (no wakeups), and each real-time worker applies it at its next wake.
void noopJob(void*, int) {}
void period() {
  WorkerPool pool;
  pool.setRealtime(true);
  pool.ensureThreads(2);
  pool.run(&noopJob, nullptr, 2);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  const uint64_t gen0 = pool.periodGeneration(), wake0 = pool.wakeups(), applied0 = pool.periodApplies();
  pool.setPeriod(5333333);
  expect(pool.periodGeneration() == gen0 + 1 && pool.periodNs() == 5333333, "period: a new buffer length bumps the generation");
  pool.setPeriod(5333333);
  expect(pool.periodGeneration() == gen0 + 1, "period: the same length again changes nothing");
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  expect(pool.wakeups() == wake0 && pool.periodApplies() == applied0, "period: an idle pool stays asleep (no wakeups, nothing applied)");
  // Where the policy is built from the period (macOS), each real-time worker applies a new one once, at
  // a wake; elsewhere (Windows' MMCSS task, SCHED_FIFO) the policy has no period and is never redone.
  const uint64_t want = gl::threads::policyUsesPeriod() ? static_cast<uint64_t>(pool.realtimeThreads()) : 0;
  for (int k = 0; k < 20; ++k) {
    pool.run(&noopJob, nullptr, 2);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (want > 0 && pool.periodApplies() >= applied0 + want) break;
  }
  std::printf("# period: %d real-time workers, applied %llu\n", pool.realtimeThreads(), static_cast<unsigned long long>(pool.periodApplies() - applied0));
  expect(pool.periodApplies() == applied0 + want,
         "period: re-applied once per real-time worker where the policy uses the period, never elsewhere");
  // The rule per platform (pure logic: the macOS and Windows code itself is not built here).
  using gl::threads::Platform;
  expect(gl::threads::policyUsesPeriod(Platform::MacOS), "period: macOS re-applies its time-constraint policy for a new period");
  expect(!gl::threads::policyUsesPeriod(Platform::Windows), "period: Windows keeps its one MMCSS task (no new handle per period change)");
  expect(!gl::threads::policyUsesPeriod(Platform::Linux) && !gl::threads::policyUsesPeriod(Platform::Bsd),
         "period: Linux and the BSDs keep SCHED_FIFO (no period in it)");
#if defined(__linux__)
  expect(gl::threads::thisPlatform() == Platform::Linux, "period: this build knows it is Linux");
#endif
  // The engine hands the device buffer's length to its workers at each callback (a change only).
  AudioEngine eng(48000);
  eng.setThreads(2);
  std::vector<float> out(2 * 512);
  eng.processInterleaved(out.data(), 128);
  expect(eng.workerPeriodNs() == static_cast<uint64_t>(1e9 * 128 / 48000), "period: the engine's device callback sets its workers' period");
  eng.processInterleaved(out.data(), 512);
  expect(eng.workerPeriodNs() == static_cast<uint64_t>(1e9 * 512 / 48000), "period: a new buffer size follows");
}

// T-8: P-bus played in real time (64 frames, 4 threads, every block shared out), its buses' latencies
// changing 0 -> 300 -> 50 -> 5000 -> 0 while it plays: no NaN or runaway level, every compensation line
// settled on its delay (aligned) once the change has had time, and the dropouts counted (information:
// no device, so they say nothing here).
void latencyChanges() {
  Song s;
  benchsongs::make("bus", s);
  ProgramBuilder b;
  b.setSampleRate(48000);
  b.setPdc(true);
  std::vector<size_t> buses;  // the tracks the set gives a manual latency (64 / 300 / 1024)
  for (size_t i = 1; i < s.mixer.size(); ++i)
    if (s.mixer[i].id != s.masterId() && s.mixer[i].latencyOffset != 0) buses.push_back(i);
  expect(!buses.empty(), "the bus set has tracks with a latency");
  auto setLatency = [&](int d) {
    for (size_t i : buses) s.mixer[i].latencyOffset = d;
  };
  auto eng = std::make_unique<AudioEngine>(48000);
  eng->setProgram(b.build(s));
  eng->setLooping(true);
  eng->setMode(PlayMode::Pattern);
  eng->setPattern(s.patterns[0].id);
  eng->setThreads(4);
  eng->setForceParallel(true);
  eng->play();
  std::vector<float> out(2 * 64);
  auto play = [&](int frames, bool& finite, float& peakOut) {
    for (int done = 0; done < frames; done += 64) {
      eng->processInterleaved(out.data(), 64);
      for (float v : out) {
        if (!std::isfinite(v)) finite = false;
        peakOut = std::max(peakOut, std::fabs(v));
      }
    }
  };
  auto aligned = [&]() {
    const auto p = eng->program();
    int lines = 0, off = 0;
    for (const auto& m : p->mixer)
      for (const auto& in : m.inputs)
        if (in.tap.line) {
          ++lines;
          if (in.tap.line->current() != in.tap.delay) ++off;
        }
    return std::make_pair(lines, off);
  };
  bool finite = true;
  float pk = 0;
  play(48000, finite, pk);
  bool anyLines = false;
  for (int d : {0, 300, 50, 5000, 0}) {
    setLatency(d);
    eng->setProgram(b.build(s));
    bool fin = true;
    float peakOut = 0;
    play(48000 + d + 2048, fin, peakOut);  // the change, then its delay, the cross-fade and a margin
    const auto [lines, off] = aligned();
    anyLines = anyLines || lines > 0;
    char name[200];
    std::snprintf(name, sizeof name, "latency %d: no NaN, a bounded level (peak %.2f)", d, static_cast<double>(peakOut));
    expect(fin && peakOut > 0.001f && peakOut < 8.0f, name);
    std::snprintf(name, sizeof name, "latency %d: every compensation line settled on its delay (%d of %d off)", d, off, lines);
    expect(off == 0, name);
    std::printf("# latency %d: output latency %d, %d lines, dropouts %llu (no device: information only)\n", d, eng->outputLatency(), lines,
                static_cast<unsigned long long>(eng->deadlineMisses()));
  }
  expect(anyLines, "the bus set has compensation lines to check");
  expect(finite, "before the changes: no NaN");
}

}  // namespace

// T-2 (I-9): the gate's lines per buffer class, pure logic. Blocks of up to 128 frames open later
// (over 0.45 of the block, two in a row) and close sooner (64 blocks under 0.4); 256 frames and more
// keep 0.3 / 0.2; an unknown class (0) is the 256-frame one. Urgent stays the same for every class.
void gateClasses() {
  expect(ParallelGate::linesFor(32).enter == ParallelGate::kEnterSmall && ParallelGate::linesFor(128).enter == ParallelGate::kEnterSmall,
         "gate classes: 32 and 128 frames are small blocks");
  expect(ParallelGate::linesFor(129).enter == ParallelGate::kEnter && ParallelGate::linesFor(256).enter == ParallelGate::kEnter &&
             ParallelGate::linesFor(4096).enter == ParallelGate::kEnter && ParallelGate::linesFor(0).enter == ParallelGate::kEnter,
         "gate classes: 129, 256, 4096 frames and unknown keep the usual lines");
  for (int frames : {32, 64, 128, 256, 512, 1024}) {
    const ParallelGate::Lines l = ParallelGate::linesFor(frames);
    expect(l.leave < l.enter && l.enter < ParallelGate::kUrgent, "gate classes: leave under enter under urgent");
    const double block = 1e9 * frames / 48000.0;
    const auto ns = [&](double share) { return static_cast<uint64_t>(share * block); };
    char name[200];
    // A narrow graph near 0.35 of the block: shared out from 256 frames, kept on one thread below.
    ParallelGate g;
    bool opened = false;
    for (int i = 0; i < 200; ++i) opened = g.update(ns(0.35), 1, block, frames) || opened;
    std::snprintf(name, sizeof name, "gate classes, %d frames: a steady 0.35 load %s", frames, frames <= 128 ? "stays on one thread" : "is shared out");
    expect(opened == (frames > 128), name);
    // Two blocks over the class's enter line open it, at every class.
    ParallelGate o;
    std::snprintf(name, sizeof name, "gate classes, %d frames: two blocks over the enter line open it", frames);
    expect(!o.update(ns(l.enter + 0.02), 3, block, frames) && o.update(ns(l.enter + 0.02), 3, block, frames), name);
    // Open, a load between the two lines of the 256-frame class (0.3): small blocks close after 64
    // calm blocks, larger ones stay open.
    int open = 0;
    for (int i = 0; i < 64; ++i) open += o.update(ns(0.3), 0, block, frames);
    std::snprintf(name, sizeof name, "gate classes, %d frames: a 0.3 load after opening %s", frames, frames <= 128 ? "closes after 64 blocks" : "keeps it open");
    expect(frames <= 128 ? (open == 63 && !o.open()) : (open == 64 && o.open()), name);
    // A sudden load near the deadline with two heavy tasks opens it at once, at every class.
    ParallelGate u;
    std::snprintf(name, sizeof name, "gate classes, %d frames: a sudden 0.9 load with two heavy tasks opens it at once", frames);
    expect(u.update(ns(0.9), 2, block, frames), name);
    // No flapping on a load around the small class's lines.
    ParallelGate f;
    int flips = 0;
    bool was = false;
    for (int i = 0; i < 4000; ++i) {
      const bool now = f.update(ns(i < 2 ? l.enter + 0.05 : i % 2 ? l.enter - 0.02 : l.leave - 0.05), 3, block, frames);
      flips += now != was;
      was = now;
    }
    std::snprintf(name, sizeof name, "gate classes, %d frames: a load around the lines opens once and never flaps (%d changes)", frames, flips);
    expect(flips == 1, name);
  }
}

// K-474 M9 (pure logic): waiting is not working. A small block whose tasks waited 0.38 of it for
// sandboxed plugins is judged on work and waits with the usual lines (it opens: the waits overlap when
// shared out); counted as M6 did (work and waits together on the small lines) it stays closed. With no
// wait, the same 0.38 of CPU work keeps the small lines (closed).
void gateWaits() {
  for (int frames : {32, 64, 128}) {
    const double block = 1e9 * frames / 48000.0;
    const auto ns = [&](double share) { return static_cast<uint64_t>(share * block); };
    char name[200];
    ParallelGate m9;
    bool opened = false;
    for (int i = 0; i < 10; ++i) opened = m9.update(ns(0.03), 0, block, frames, ns(0.35), 2) || opened;
    std::snprintf(name, sizeof name, "gate waits, %d frames: 0.35 of waits (two tasks) and a little work share the block out", frames);
    expect(opened, name);
    ParallelGate m6;
    opened = false;
    for (int i = 0; i < 10; ++i) opened = m6.update(ns(0.38), 0, block, frames) || opened;
    std::snprintf(name, sizeof name, "gate waits, %d frames: the same counted as work (M6) stays on one thread", frames);
    expect(!opened, name);
    ParallelGate one;
    opened = false;
    for (int i = 0; i < 10; ++i) opened = one.update(ns(0.03), 0, block, frames, ns(0.35), 1) || opened;
    std::snprintf(name, sizeof name, "gate waits, %d frames: one task waiting is judged the same way (its wait overlaps the other tasks' work)", frames);
    expect(opened, name);
    // Open on waits; the waits end (the plugin left): the small lines on work alone close it after 64 blocks.
    int open = 0;
    for (int i = 0; i < 64; ++i) open += m9.update(ns(0.3), 0, block, frames);
    std::snprintf(name, sizeof name, "gate waits, %d frames: once nothing waits, 0.3 of work closes it after 64 blocks", frames);
    expect(open == 63 && !m9.open(), name);
  }
  // 256 frames and more: the same lines either way.
  ParallelGate g;
  const double block = 1e9 * 256 / 48000.0;
  bool opened = false;
  for (int i = 0; i < 10; ++i) opened = g.update(static_cast<uint64_t>(0.05 * block), 0, block, 256, static_cast<uint64_t>(0.3 * block), 2) || opened;
  expect(opened, "gate waits, 256 frames: work and waits over the usual line share it out");
}

int main(int argc, char** argv) {
  const std::string part = argc > 1 ? argv[1] : "all";
  if (part == "dropouts" || part == "all") dropouts(), sincePlay();
  if (part == "identity" || part == "all") identity();
  if (part == "paced" || part == "all") paced();
  if (part == "latency" || part == "all") latencyChanges();
  if (part == "period" || part == "all") period();
  if (part == "critical" || part == "all") criticalPath();
  if (part == "gate" || part == "all") gateClasses(), gateWaits();
  return finish();
}
