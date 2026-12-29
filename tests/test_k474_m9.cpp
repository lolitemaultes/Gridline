// Gridline - K-474 M9: plugins in their own process (the sandbox) and the engine's threads.
//   T-W1  waiting is not working: a sandboxed effect's wait for its process is counted as waiting (not as
//         the task's CPU work) in what the parallel gate is given; the same plugin inside Gridline is work.
//   T-W2  the gate shares a block out for the waits of sandboxed plugins (they overlap only when shared
//         out), at a small block size where the same time as CPU work stays on one thread.
//   T-W3  the same load as CPU work (the plugin inside Gridline) at that block size: mostly one thread.
//   T-E1  early dispatch: two sandboxed instruments are both handed their blocks at the top of the graph
//         in every block (state: holds under any load). T-E1t ("dispatchtime", perf label): each taking
//         1.5 ms of a 5.8 ms block, on ONE thread:
//         handed their blocks at the start of the graph, their processes compute at the same time, so a
//         block takes about one plugin's time, not two.
//   T-E2  the same song in real time with early dispatch on and off, and rendered offline: bit-identical.
//   T-E3  instruments inside Gridline are never handed over early (nothing to overlap).
//   T-E4  bit-identical with early dispatch on and off for channels that rest between sparse notes, for
//         blocks split at notes ("process maximum size buffers" off: those blocks are not handed over
//         early) and for a plugin on fixed-size buffers (a FIFO: never handed over early).
//   gridline_tests_k474_m9 [wait|gate|dispatch|dispatchtime|readback|all]
//   K474_M9_OLD=1 (or 2) runs the engine as before M9: the gate before M6 (or with M6's lines) on work and
//   waits together, and no early dispatch. T-W2, T-W3 and T-E1 must fail then (fail-first check).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#if defined(__linux__)
#include <sched.h>
#endif
#include "Check.h"
#include "Hermetic.h"
#include "core/Document.h"
#include "core/PluginParams.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Effects.h"
#include "engine/Program.h"
#include "engine/WaitClock.h"
#include "host/Backend.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/PluginScan.h"
#include "host/sandbox/Sandbox.h"
#ifdef _WIN32
namespace {
int setenv(const char* n, const char* v, int) { return _putenv_s(n, v); }
int unsetenv(const char* n) { return _putenv_s(n, ""); }
}  // namespace
#endif

using namespace gl;

namespace {

const std::string kClapBundle = GRIDLINE_CLAP_TESTPLUG;
const std::string kClapGain = "clap:org.gridline.test.gain";
const std::string kClapSynth = "clap:org.gridline.test.synth";
constexpr double kSr = 44100;

bool registerBundle(const char* format, const std::string& bundle) {
  const host::Format* f = host::findFormat(format);
  host::ScanResult r = f ? f->scanInProcess(bundle) : host::ScanResult{};
  if (r.ok) host::registerScanResult(r);
  return r.ok;
}

// Two kicks on inserts 1 and 2, the test gain first on each.
Song twoGains() {
  Document d(makeEmptySong());
  d.setParam(songParam(SongParam::Tempo), 120.0, false);
  const Song& s = d.song();
  ObjectId pat = s.patterns[0].id;
  ObjectId a = d.addChannel("a", "gl.kick");
  ObjectId b = d.addChannel("b", "gl.kick");
  d.routeChannel(a, s.mixer[1].id);
  d.routeChannel(b, s.mixer[2].id);
  for (int st = 0; st < 16; st += 4) {
    d.setStep(pat, a, st, 120);
    d.setStep(pat, b, st, 120);
  }
  d.addClip(pat, 0, 0);
  Song out = d.song();
  out.mixer[1].slots[0].plugin = defaultPluginState(kClapGain);
  out.mixer[2].slots[0].plugin = defaultPluginState(kClapGain);
  return out;
}

struct Played {
  uint64_t parallel = 0, serial = 0, work = 0, wait = 0;
  int waiters = 0;
  bool sandboxed = false;
};

// K474_M9_OLD: the engine as before M9 (see the top).
void asBefore(AudioEngine& e) {
  const char* old = std::getenv("K474_M9_OLD");
  if (!old || !*old) return;
  e.setGateMode(std::atoi(old) == 2 ? 2 : 1);
  e.setEarlyDispatch(false);
}

// The song in real time (not paced: the gate judges the measured work, not the clock), `blocks` blocks of
// `frames` on two threads.
Played play(const Song& s, bool sandbox, int frames, int blocks) {
  host::setRunInSandbox(kClapGain, sandbox);
  ProgramBuilder b;
  b.setSampleRate(kSr);
  b.setPdc(true);
  AudioEngine e(kSr);
  e.setThreads(2);
  asBefore(e);
  e.setProgram(b.build(s));
  e.setMode(PlayMode::Pattern);
  e.setPattern(s.patterns[0].id);
  e.play();
  Played r;
  if (auto rt = b.effectRuntime(s.mixer[1].id, 0); rt && rt->fx)
    if (host::HostedInstance* hi = host::hostedInstance(rt->fx.get())) r.sandboxed = hi->sandboxed();
  std::vector<float> out(static_cast<size_t>(frames) * 2);
  for (int k = 0; k < 20; ++k) e.processInterleaved(out.data(), frames);  // (the processes start up)
  const uint64_t p0 = e.parallelBlocks(), s0 = e.serialBlocks();
  for (int k = 0; k < blocks; ++k) e.processInterleaved(out.data(), frames);
  r.parallel = e.parallelBlocks() - p0;
  r.serial = e.serialBlocks() - s0;
  e.lastGateInput(r.work, r.wait, r.waiters);
  host::setRunInSandbox(kClapGain, false);
  return r;
}

// T-W1
void waitIsNotWork() {
  // The plugin takes 400 us of each 256-frame block (5.8 ms): well inside its budget.
  setenv("GRIDLINE_TEST_PLUGIN_FAULT", "slow:400", 1);
  const Song s = twoGains();
  {  // the clock itself: what a sandboxed call waited, on this thread
    host::setRunInSandbox(kClapGain, true);
    auto fx = createEffect(kClapGain);
    host::HostedInstance* hi = fx ? host::hostedInstance(fx.get()) : nullptr;
    expect(hi && hi->sandboxed(), "T-W1: the test gain runs in its own process");
    if (hi) {
      PluginState st = defaultPluginState(kClapGain);
      fx->prepareHost(st, kSr);
      ProcessContext c;
      c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = false;
      std::vector<float> L(256, 0.1f), R(256, 0.1f);
      for (int k = 0; k < 5; ++k) fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 256);
      const uint64_t w0 = waits::now();
      for (int k = 0; k < 20; ++k) fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 256);
      const double perCallUs = static_cast<double>(waits::now() - w0) / 20e3;
      char why[160];
      std::snprintf(why, sizeof why, "T-W1: a sandboxed call counts its wait on the calling thread (%.0f us a call, the plugin takes 400)", perCallUs);
      expect(perCallUs >= 380 && perCallUs < 5000, why);
    }
    host::setRunInSandbox(kClapGain, false);
  }
#if defined(__linux__)
  {  // On one core the wake-up itself hands the core to the plugin's process, which is done before the call is back:
     // that is waiting too (it was booked as the caller's work; with other programs running, on any core).
    cpu_set_t all, one;
    CPU_ZERO(&one);
    if (sched_getaffinity(0, sizeof all, &all) == 0) {
      for (int k = 0; k < CPU_SETSIZE && CPU_COUNT(&one) == 0; ++k)
        if (CPU_ISSET(k, &all)) CPU_SET(k, &one);
      expect(sched_setaffinity(0, sizeof one, &one) == 0, "T-W1: caller and plugin on one core");
      host::setRunInSandbox(kClapGain, true);
      double least = 1e9;
      {
        auto fx = createEffect(kClapGain);
        PluginState st = defaultPluginState(kClapGain);
        if (fx) fx->prepareHost(st, kSr);
        ProcessContext c;
        c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = false;
        std::vector<float> L(256, 0.1f), R(256, 0.1f);
        for (int k = 0; k < 25 && fx; ++k) {
          const uint64_t w0 = waits::now();
          fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 256);
          if (k >= 5) least = std::min(least, static_cast<double>(waits::now() - w0) / 1e3);
        }
      }
      host::setRunInSandbox(kClapGain, false);
      sched_setaffinity(0, sizeof all, &all);
      char why[160];
      std::snprintf(why, sizeof why, "T-W1: ... on one core every call counts it (the least %.0f us, the plugin takes 400)", least);
      expect(least >= 380 && least < 1e9, why);
    }
  }
#endif
  {
    host::setRunInSandbox(kClapGain, false);
    auto fx = createEffect(kClapGain);
    PluginState st = defaultPluginState(kClapGain);
    if (fx) fx->prepareHost(st, kSr);
    ProcessContext c;
    c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = false;
    std::vector<float> L(256, 0.1f), R(256, 0.1f);
    const uint64_t w0 = waits::now();
    for (int k = 0; k < 5 && fx; ++k) fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 256);
    expect(fx && waits::now() == w0, "T-W1: the same plugin inside Gridline waits for nothing (its time is work)");
  }
  const Played own = play(s, true, 256, 50);
  char why[220];
  std::snprintf(why, sizeof why, "T-W1: in the engine, the gate gets both tasks' waits as waiting (%d waiters, wait %.0f us, work %.0f us)", own.waiters,
                static_cast<double>(own.wait) / 1e3, static_cast<double>(own.work) / 1e3);
  expect(own.sandboxed && own.waiters == 2 && own.wait >= 760000 && own.work < own.wait, why);
  const Played inside = play(s, false, 256, 50);
  std::snprintf(why, sizeof why, "T-W1: inside Gridline the same time is work (%d waiters, work %.0f us)", inside.waiters, static_cast<double>(inside.work) / 1e3);
  expect(!inside.sandboxed && inside.waiters == 0 && inside.wait == 0 && inside.work >= 760000, why);
  unsetenv("GRIDLINE_TEST_PLUGIN_FAULT");
}

// T-W2 and T-W3 at 128 frames (2.9 ms), the plugin on each of the two tracks. T-W2: 420 us each, about 0.35
// of the block as measured (round trips included): over the usual line (0.3), under the small blocks'
// lines (0.45 to open, 0.4 to close), so only a gate that tells waiting from working shares it out.
// T-W3: about 480 us each inside Gridline, 0.36 of CPU work with the engine's own: over the usual line, under the small blocks'.
void gateSharesWaits() {
  const Song s = twoGains();
  setenv("GRIDLINE_TEST_PLUGIN_FAULT", "slow:420", 1);
  for (int attempt = 0; attempt < 2; ++attempt) {
    const Played own = play(s, true, 128, 400);
    const double share = static_cast<double>(own.parallel) / static_cast<double>(std::max<uint64_t>(1, own.parallel + own.serial));
    char why[200];
    std::snprintf(why, sizeof why, "T-W2: waits of sandboxed plugins share 128-frame blocks out (%.0f %% shared, %d waiters)", 100 * share, own.waiters);
    if (share < 0.5 && attempt == 0) {
      std::printf("# %s: tried again\n", why);
      continue;
    }
    expect(own.sandboxed && share >= 0.5, why);
    break;
  }
  // (K-830: what the engine itself needs for a block, its readings of the clock included, is measured first and the
  // plugins take the rest. In a virtual machine whose clock takes 10 to 20 us to read, as NetBSD's, two fixed 480 us
  // came to over 0.45: the gate rightly shared that out, and the test had not set the load it speaks of.)
  setenv("GRIDLINE_TEST_PLUGIN_FAULT", "slow:0", 1);
  std::vector<double> bare;
  for (int k = 0; k < 15; ++k) bare.push_back(static_cast<double>(play(s, false, 128, 20).work) / 1e3);
  std::sort(bare.begin(), bare.end());
  const double wantUs = 0.36 * 128 / kSr * 1e6, bareUs = bare[bare.size() / 2];
  const int slowUs = std::clamp(static_cast<int>((wantUs - bareUs) / 2), 0, 480);
  std::printf("# T-W3: the engine alone %.0f us, so %d us in each plugin: %.0f us in all\n", bareUs, slowUs, bareUs + 2 * slowUs);
  const double part = (bareUs + 2 * slowUs) * 1e-6 * kSr / 128;
  expect(slowUs > 0 && part > 0.33 && part < 0.39, "T-W3: that is over the usual line (0.3) and under the small blocks' (0.45, 0.4 to close)");
  setenv("GRIDLINE_TEST_PLUGIN_FAULT", ("slow:" + std::to_string(slowUs)).c_str(), 1);
  for (int attempt = 0; attempt < 2; ++attempt) {
    const Played inside = play(s, false, 128, 400);
    const double share = static_cast<double>(inside.parallel) / static_cast<double>(std::max<uint64_t>(1, inside.parallel + inside.serial));
    char why[200];
    std::snprintf(why, sizeof why, "T-W3: the same time as CPU work keeps 128-frame blocks mostly on one thread (%.0f %% shared)", 100 * share);
    if (share > 0.25 && attempt == 0) {  // (a loaded machine stretches the work over the line now and then)
      std::printf("# %s: tried again\n", why);
      continue;
    }
    expect(!inside.sandboxed && share <= 0.25, why);
    break;
  }
  unsetenv("GRIDLINE_TEST_PLUGIN_FAULT");
}


// Two test synths on inserts 1 and 2, a note on every step (they never rest between them).
Song twoSynths() {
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
    if (st % 2 == 0) d.setStep(pat, b, st, 100);
  }
  d.addClip(pat, 0, 0);
  Song out = d.song();
  for (auto& c : out.channels) c.plugin = defaultPluginState(kClapSynth);
  return out;
}

struct Rendered {
  std::vector<float> out;
  double medianBlockMs = 0;
  uint64_t early = 0;
  bool sandboxed = false;
};

// `blocks` blocks of `frames` (real time unless `offline`), one thread unless `threads`.
Rendered renderSynths(const Song& s, bool sandbox, bool early, bool offline, int frames, int blocks, int threads = 1, bool rest = false) {
  host::setRunInSandbox(kClapSynth, sandbox);
  ProgramBuilder b;
  b.setSampleRate(kSr);
  b.setPdc(true);
  AudioEngine e(kSr);
  e.setOffline(offline);
  e.setThreads(threads);
  e.setRestInstruments(rest);
  e.setEarlyDispatch(early);
  asBefore(e);
  e.setTestWallClock(0);
  const auto prog = b.build(s);
  e.setProgram(prog);
  e.setMode(PlayMode::Pattern);
  e.setPattern(s.patterns[0].id);
  e.play();
  Rendered r;
  for (const auto& c : prog->channels)
    if (c.rt && c.rt->gen)
      if (host::HostedInstance* hi = host::hostedInstance(c.rt->gen.get())) r.sandboxed = hi->sandboxed();
  std::vector<float> out(static_cast<size_t>(frames) * 2);
  std::vector<double> ms;
  for (int k = 0; k < blocks; ++k) {
    const auto t0 = std::chrono::steady_clock::now();
    e.processInterleaved(out.data(), frames);
    ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    r.out.insert(r.out.end(), out.begin(), out.end());
  }
  std::sort(ms.begin(), ms.end());
  r.medianBlockMs = ms.empty() ? 0 : ms[ms.size() / 2];
  r.early = e.earlyBlocks();
  host::setRunInSandbox(kClapSynth, false);
  return r;
}

// T-E1 (state): both sandboxed synths are handed their blocks at the top of the graph (before either is
// collected) in every block with early dispatch on, and never with it off. This holds whatever else the
// machine runs; whether the two processes then compute at the same time needs free cores (T-E1t).
void earlyHandedOver() {
  setenv("GRIDLINE_TEST_PLUGIN_FAULT", "synth-slow:1500", 1);
  const Song s = twoSynths();
  const Rendered on = renderSynths(s, true, true, false, 256, 120);
  const Rendered off = renderSynths(s, true, false, false, 256, 120);
  char why[240];
  std::snprintf(why, sizeof why, "T-E1: two sandboxed synths are both handed over at the top of the graph in every block (%llu of %d early; off: %llu)",
                static_cast<unsigned long long>(on.early), 2 * 120, static_cast<unsigned long long>(off.early));
  expect(on.sandboxed && on.early >= 200 && off.early == 0, why);
  unsetenv("GRIDLINE_TEST_PLUGIN_FAULT");
}

// T-E1t (timing, perf label: needs two free cores): handed over early, the two processes compute at the
// same time, so a block takes about one plugin's time, not two.
// (K-860: the time saved is what the overlap is, so at least 1 of the 1.5 ms is asked for everywhere. A block here reads the
// clock about 47 times; in a virtual machine whose clock takes 17 us to read, as NetBSD's, that alone is 0.8 ms. The price of
// a reading is measured, and both limits (2.4 and 2.8 ms) move up by 40 of them: by a few us on a real computer. Nothing else
// that makes a block slower is let through.)
double clockReadMs() {
  std::vector<double> ms;
  for (int k = 0; k < 101; ++k) {
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 9; ++i) (void)std::chrono::steady_clock::now();
    ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 10);
  }
  std::sort(ms.begin(), ms.end());
  return ms[ms.size() / 2];
}
void earlyOverlaps() {
  setenv("GRIDLINE_TEST_PLUGIN_FAULT", "synth-slow:1500", 1);
  const Song s = twoSynths();
  for (int attempt = 0; attempt < 2; ++attempt) {
    const Rendered on = renderSynths(s, true, true, false, 256, 120);
    const Rendered off = renderSynths(s, true, false, false, 256, 120);
    const double clock = clockReadMs(), over = 40 * clock, saved = off.medianBlockMs - on.medianBlockMs;
    char why[320];
    std::snprintf(why, sizeof why,
                  "T-E1t: two sandboxed synths of 1.5 ms on one thread overlap when handed over early (median block %.2f ms early, %.2f ms not: %.2f saved; "
                  "%.2f us to read the clock; %llu early blocks)",
                  on.medianBlockMs, off.medianBlockMs, saved, 1000 * clock, static_cast<unsigned long long>(on.early));
    const bool ok = on.sandboxed && on.early >= 200 && on.medianBlockMs < 2.4 + over && off.medianBlockMs > 2.8 + over && saved >= 1.0 && off.early == 0;
    if (!ok && attempt == 0) {
      std::printf("# %s: tried again\n", why);
      continue;
    }
    expect(ok, why);
    break;
  }
  unsetenv("GRIDLINE_TEST_PLUGIN_FAULT");
}

// T-E2, T-E3
void earlySameSound() {
  const Song s = twoSynths();
  for (int frames : {64, 256}) {
    for (int attempt = 0; attempt < 2; ++attempt) {
      const Rendered off = renderSynths(s, true, false, true, frames, 44100 * 2 / frames);
      const Rendered rtEarly = renderSynths(s, true, true, false, frames, 44100 * 2 / frames, 2);
      const Rendered rtLate = renderSynths(s, true, false, false, frames, 44100 * 2 / frames, 2);
      float pk = 0;
      for (float v : off.out) pk = std::max(pk, std::fabs(v));
      const bool same = off.out.size() == rtEarly.out.size() && std::memcmp(off.out.data(), rtEarly.out.data(), off.out.size() * 4) == 0 &&
                        rtLate.out.size() == rtEarly.out.size() && std::memcmp(rtLate.out.data(), rtEarly.out.data(), rtLate.out.size() * 4) == 0;
      char why[220];
      std::snprintf(why, sizeof why, "T-E2: %d frames: early dispatch is bit-identical to one call at a time and to the offline render (%llu early blocks, peak %.2f)",
                    frames, static_cast<unsigned long long>(rtEarly.early), static_cast<double>(pk));
      if (!same && attempt == 0) {  // (a block the loaded machine made late is silent in real time)
        std::printf("# %s: tried again\n", why);
        continue;
      }
      expect(same && rtEarly.early > 0 && pk > 0.05f, why);
      break;
    }
  }
  const Rendered inside = renderSynths(s, false, true, false, 256, 40);
  expect(!inside.sandboxed && inside.early == 0, "T-E3: instruments inside Gridline are never handed over early");
}

// Two test synths with few notes at 40 BPM (a 6 s bar; a on step 0, b on step 4): between them each one
// stays quiet longer than the 2 s an instrument whose tail only its sound tells waits, and rests.
Song sparseSynths() {
  Document d(makeEmptySong());
  // (10 BPM: a bar is 24 s, its notes take the first 6; K-546 fix 4b: a hosted instrument waits 4 s while
  // playing before it rests, so most of each bar is still rested)
  d.setParam(songParam(SongParam::Tempo), 10.0, false);
  const Song& s = d.song();
  ObjectId pat = s.patterns[0].id;
  ObjectId a = d.addChannel("a", "gl.kick");
  ObjectId b = d.addChannel("b", "gl.kick");
  d.routeChannel(a, s.mixer[1].id);
  d.routeChannel(b, s.mixer[2].id);
  d.setStep(pat, a, 0, 120);
  d.setStep(pat, b, 4, 100);
  d.addClip(pat, 0, 0);
  Song out = d.song();
  for (auto& c : out.channels) c.plugin = defaultPluginState(kClapSynth);
  return out;
}

bool sameOut(const Rendered& a, const Rendered& b) {
  return a.out.size() == b.out.size() && std::memcmp(a.out.data(), b.out.data(), a.out.size() * 4) == 0;
}

// T-E4
void earlySameSoundCases() {
  const int frames = 256, blocks = 44100 * 4 / frames;  // 4 s: two bars, rests between the notes
  {  // rested channels: early on and off, both in real time with resting on (50 s: two bars and more)
    const Song s = sparseSynths();
    const int restBlocks = 44100 * 50 / frames;
    for (int attempt = 0; attempt < 2; ++attempt) {
      const Rendered on = renderSynths(s, true, true, false, frames, restBlocks, 2, true);
      const Rendered off = renderSynths(s, true, false, false, frames, restBlocks, 2, true);
      float pk = 0;
      for (float v : on.out) pk = std::max(pk, std::fabs(v));
      char why[220];
      std::snprintf(why, sizeof why, "T-E4: channels that rest between notes: bit-identical early or not (%llu of %d channel blocks early, peak %.2f)",
                    static_cast<unsigned long long>(on.early), 2 * restBlocks, static_cast<double>(pk));
      const bool ok = sameOut(on, off) && on.early > 0 && on.early < static_cast<uint64_t>(2 * restBlocks) / 2 && pk > 0.05f;
      if (!ok && attempt == 0) {
        std::printf("# %s: tried again\n", why);
        continue;
      }
      expect(ok, why);
      break;
    }
  }
  const Song s = twoSynths();
  {  // blocks split at notes: "process maximum size buffers" off
    host::HostOptions o = host::hostOptions(kClapSynth);
    o.maxBuffers = false;
    host::setHostOptions(kClapSynth, o);
    for (int attempt = 0; attempt < 2; ++attempt) {
      const Rendered off = renderSynths(s, true, false, true, frames, blocks);
      const Rendered on = renderSynths(s, true, true, false, frames, blocks, 2);
      const Rendered late = renderSynths(s, true, false, false, frames, blocks, 2);
      char why[220];
      std::snprintf(why, sizeof why, "T-E4: blocks split at notes are not handed over early, the rest are; bit-identical to one call at a time and offline (%llu of %d early; same as one call at a time %d, as offline %d)",
                    static_cast<unsigned long long>(on.early), 2 * blocks, sameOut(on, late) ? 1 : 0, sameOut(on, off) ? 1 : 0);
      const bool ok = sameOut(on, off) && sameOut(on, late) && on.early > 0 && on.early < static_cast<uint64_t>(2 * blocks);
      if (!ok && attempt == 0) {
        std::printf("# %s: tried again\n", why);
        continue;
      }
      expect(ok, why);
      break;
    }
    o.maxBuffers = true;
    host::setHostOptions(kClapSynth, o);
  }
  {  // fixed-size buffers (a FIFO of 96 frames): never early, same sound
    host::HostOptions o = host::hostOptions(kClapSynth);
    o.fixedBuffers = true;
    o.fixedSize = 96;
    host::setHostOptions(kClapSynth, o);
    for (int attempt = 0; attempt < 2; ++attempt) {
      const Rendered off = renderSynths(s, true, false, true, frames, blocks);
      const Rendered on = renderSynths(s, true, true, false, frames, blocks, 2);
      const Rendered late = renderSynths(s, true, false, false, frames, blocks, 2);
      char why[200];
      std::snprintf(why, sizeof why, "T-E4: a plugin on fixed-size buffers is never handed over early, and sounds the same (%llu early)",
                    static_cast<unsigned long long>(on.early));
      const bool ok = sameOut(on, off) && sameOut(on, late) && on.early == 0;
      if (!ok && attempt == 0) {
        std::printf("# %s: tried again\n", why);
        continue;
      }
      expect(ok, why);
      break;
    }
    host::setHostOptions(kClapSynth, host::HostOptions{});
  }
}

// Sandbox read-back (K-476 report): what a hosted instrument reads back through pumpUi, and what its
// backend reads, after the engine played it; inside Gridline and in its own process, with no saved state
// and with the state it captured.
struct ReadBack {
  bool sandboxed = false, readback = false;
  float pumped = -1;     // u.values[0] (Gain, plugin units) when a read-back came
  double backend = -1;   // backend()->paramNormalized(Gain)
};
ReadBack readBackGain(Song s, bool sandbox, int frames, int blocks, bool offline = false) {
  host::setRunInSandbox(kClapSynth, sandbox);
  ProgramBuilder b;
  b.setSampleRate(kSr);
  AudioEngine e(kSr);
  e.setThreads(1);
  e.setRestInstruments(false);
  if (offline) e.setOffline(true);
  const auto prog = b.build(s);
  e.setProgram(prog);
  e.setMode(PlayMode::Pattern);
  e.setPattern(s.patterns[0].id);
  e.play();
  ReadBack r;
  host::HostedInstance* hi = nullptr;
  for (const auto& c : prog->channels)
    if (c.rt && c.rt->gen && !hi) hi = host::hostedInstance(c.rt->gen.get());
  std::vector<float> out(static_cast<size_t>(frames) * 2);
  for (int k = 0; k < blocks && hi; ++k) {
    e.processInterleaved(out.data(), frames);
    host::UiUpdate u;
    hi->pumpUi(u);
    if (u.readback && !u.values.empty()) r.readback = true, r.pumped = u.values[0];
  }
  if (hi) {
    r.sandboxed = hi->sandboxed();
    const auto& ps = hi->backend()->params();
    if (!ps.empty()) r.backend = hi->backend()->paramNormalized(ps[0].id);
  }
  host::setRunInSandbox(kClapSynth, false);
  return r;
}

void sandboxReadBack() {
  Song s = twoSynths();
  for (auto& c : s.channels) c.plugin.params[0] = 0.3f;  // Gain 0.3 (the plugin's default is 0.5)
  for (bool sandbox : {false, true}) {
    const ReadBack r = readBackGain(s, sandbox, 256, 40);
    char why[220];
    std::snprintf(why, sizeof why, "readback %s, no saved state: the plugin reads Gain 0.3 back (pumpUi %.3f, backend %.3f)", sandbox ? "in its own process" : "inside",
                  static_cast<double>(r.pumped), r.backend);
    expect(r.sandboxed == sandbox && std::fabs(r.backend - 0.3) < 1e-6 && (!r.readback || std::fabs(r.pumped - 0.3f) < 1e-6f), why);
  }
  // K-476 M3 report: the engine rendering offline (an export, the K-476 tests' rig).
  for (bool sandbox : {false, true}) {
    const ReadBack r = readBackGain(s, sandbox, 256, 40, true);
    char why[220];
    std::snprintf(why, sizeof why, "readback %s, offline: the plugin reads Gain 0.3 back (pumpUi %.3f, backend %.3f)", sandbox ? "in its own process" : "inside",
                  static_cast<double>(r.pumped), r.backend);
    expect(r.sandboxed == sandbox && std::fabs(r.backend - 0.3) < 1e-6 && (!r.readback || std::fabs(r.pumped - 0.3f) < 1e-6f), why);
  }
  // K-476 M3 report, its own rig: a channel made in a document (Gain at its default 0.5), the engine
  // offline, a note held, the plugin's value read after each block's pumpUi.
  for (bool sandbox : {false, true}) {
    host::setRunInSandbox(kClapSynth, sandbox);
    Document d{makeEmptySong()};
    const ObjectId ch = d.addChannel("Plug", kClapSynth);
    ProgramBuilder pb;
    pb.setSampleRate(48000);
    AudioEngine eng(48000);
    const auto prog = pb.build(d.song());
    eng.setProgram(prog);
    eng.setOffline(true);
    eng.play();
    host::HostedInstance* hi = nullptr;
    for (const ProgChannel& c : prog->channels)
      if (c.id == ch && c.rt && c.rt->gen) hi = host::hostedInstance(c.rt->gen.get());
    eng.noteOn(ch, 69, 1.0f);
    std::vector<float> l(256), r(256);
    double lo = 2, hi2 = -1;
    for (int k = 0; k < 60 && hi; ++k) {
      eng.process(l.data(), r.data(), 256);
      host::UiUpdate u;
      hi->pumpUi(u);
      const double v = hi->backend()->paramNormalized(hi->hostedClass().params[0].id);
      lo = std::min(lo, v), hi2 = std::max(hi2, v);
    }
    char why[220];
    std::snprintf(why, sizeof why, "readback %s, a document's channel offline with a note held: Gain reads 0.5 every block (%.3f..%.3f)",
                  sandbox ? "in its own process" : "inside", lo, hi2);
    expect(hi && hi->sandboxed() == sandbox && std::fabs(lo - 0.5) < 1e-6 && std::fabs(hi2 - 0.5) < 1e-6, why);
    host::setRunInSandbox(kClapSynth, false);
  }
  // The state it captured, played again: read back from the plugin (not the song).
  for (bool sandbox : {false, true}) {
    host::setRunInSandbox(kClapSynth, sandbox);
    Song withState = s;
    {
      ProgramBuilder b;
      b.setSampleRate(kSr);
      AudioEngine e(kSr);
      const auto prog = b.build(withState);
      e.setProgram(prog);
      e.setMode(PlayMode::Pattern);
      e.setPattern(withState.patterns[0].id);
      e.play();
      std::vector<float> out(512);
      for (int k = 0; k < 10; ++k) e.processInterleaved(out.data(), 256);
      for (size_t ci = 0; ci < prog->channels.size(); ++ci)
        if (prog->channels[ci].rt && prog->channels[ci].rt->gen)
          if (host::HostedInstance* hi = host::hostedInstance(prog->channels[ci].rt->gen.get())) {
            host::UiUpdate u;
            hi->pumpUi(u);
            std::string data;
            if (hi->captureState(data)) withState.channels[ci].plugin.data = data;
          }
    }
    host::setRunInSandbox(kClapSynth, false);
    const ReadBack r = readBackGain(withState, sandbox, 256, 40);
    char why[220];
    std::snprintf(why, sizeof why, "readback %s, its own saved state: Gain 0.3 read back (pumpUi %s%.3f, backend %.3f)", sandbox ? "in its own process" : "inside",
                  r.readback ? "" : "no read-back, ", static_cast<double>(r.pumped), r.backend);
    expect(!withState.channels[0].plugin.data.empty() && std::fabs(r.backend - 0.3) < 1e-6 && r.readback && std::fabs(r.pumped - 0.3f) < 1e-6f, why);
  }
}

}  // namespace

int main(int argc, char** argv) {
  gl::test::hermeticTestEnv("k474_m9");
#if defined(__linux__)
  // K474_M9_ONE_CORE=1: this process and its plugin processes on one core (a fully loaded machine, forced):
  // the state checks must hold; T-E1t cannot (fail-first for the move of its timing out of "dispatch").
  if (const char* one = std::getenv("K474_M9_ONE_CORE"); one && *one == '1') {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(0, &set);
    sched_setaffinity(0, sizeof set, &set);
  }
#endif
  host::setChildExecutable(GRIDLINE_CLI_EXE);
  expect(registerBundle("clap", kClapBundle), "the CLAP test bundle registers");
  const std::string part = argc > 1 ? argv[1] : "all";
  if (part == "wait" || part == "all") waitIsNotWork();
  if (part == "gate" || part == "all") gateSharesWaits();
  if (part == "dispatch" || part == "all") {
    // What early dispatch does with the plugins' answers, not how fast this machine is now: real-time
    // blocks wait for the answers (a late block's silence has its own tests, k473). Under load a late
    // block made T-E2 / T-E4 differ (seen in a -j8 suite run).
    host::sandboxTestWaitForAnswers(true);
    earlyHandedOver(), earlySameSound(), earlySameSoundCases();
    host::sandboxTestWaitForAnswers(false);
  }
  if (part == "dispatchtime" || part == "all") earlyOverlaps();
  if (part == "readback" || part == "all") sandboxReadBack();
  return finish();
}
