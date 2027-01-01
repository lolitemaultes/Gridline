// Gridline - K-476 M3: board sources (LFO, Chaos, Random, Envelope) on installed plugins' parameters.
//   1. CLAP: a board source moves a modulatable parameter softly (CLAP_EVENT_PARAM_MOD): the plugin
//      keeps the song's value; the source switched off or unlinked brings the modulation back to 0.
//      A stepped or choice parameter is moved by value. Nothing allocates while it plays.
//   2. VST3 (by value, as before): switched off or unlinked, the plugin gets the song's value back.
//   3. Built-in targets: switched off, the knob is back at its own value.
// The in-tree test plugins (tests/clap, tests/vst3), loaded in this process.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "clap/Probe.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/Project.h"
#include "core/Lfo.h"
#include "core/ModLayer.h"
#include "core/Params.h"
#include "core/PluginParams.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"
#include "host/Dylib.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/PluginScan.h"
#include "host/vst3/Vst3Scan.h"

static std::atomic<long> gAllocs{0};
static std::atomic<bool> gCounting{false};
void* operator new(std::size_t n) {
  if (gCounting.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (gCounting.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;

namespace {

const std::string kClapBundle = GRIDLINE_CLAP_TESTPLUG;
const std::string kVst3Bundle = GRIDLINE_TESTPLUG_BUNDLE;
const std::string kClapSynth = "clap:org.gridline.test.synth";
const std::string kClapGain = "clap:org.gridline.test.gain";
const std::string kVst3Synth = "vst3:47524944" "4C494E45" "54535931" "00000001";

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

std::string clapBinary() {
#if defined(__APPLE__)
  return kClapBundle + "/Contents/MacOS/GridlineTest";
#else
  return kClapBundle;
#endif
}
GridlineClapProbe* clapProbe() {
  void* h = host::dl::loaded(clapBinary());
  if (!h) h = host::dl::open(clapBinary(), nullptr, true);
  void* f = h ? host::dl::sym(h, "gridline_clap_probe") : nullptr;
  return f ? host::toFunction<GridlineClapProbe* (*)()>(f)() : nullptr;
}

// A song with one channel playing `type`, a fast sine LFO linked to its plugin parameter `param`.
struct Rig {
  Document d{makeEmptySong()};
  ObjectId ch = kNoId, lfo = kNoId;
  ProgramBuilder pb;
  AudioEngine eng{48000};
  std::shared_ptr<const Program> prog;
  std::vector<float> l = std::vector<float>(256), r = std::vector<float>(256);
  // A loaded song (the channel and the LFO by id).
  Rig(const Song& song, ObjectId channel, ObjectId source) : d(song), ch(channel), lfo(source) {
    pb.setSampleRate(48000);
    rebuild();
    eng.play();
  }
  Rig(const std::string& type, int param, float amount, bool linked = true) {
    ch = d.addChannel("Plug", type);
    SongLfo x = lfo::makeDefault(d.song(), LfoKind::Lfo);
    x.tempoSync = false, x.rateHz = 7.0f;
    lfo = d.addLfo(x);
    if (linked) lfo::link(d, lfo, channelPluginParam(ch, param), amount);
    pb.setSampleRate(48000);
    rebuild();
    eng.play();
  }
  void rebuild() {
    prog = pb.build(d.song());
    eng.setProgram(prog);
  }
  void run(int blocks) {
    for (int k = 0; k < blocks; ++k) eng.process(l.data(), r.data(), 256);
  }
  host::HostedInstance* hosted() {
    for (const ProgChannel& c : prog->channels)
      if (c.id == ch && c.rt && c.rt->gen) return host::hostedInstance(c.rt->gen.get());
    return nullptr;
  }
  // The plugin's own value of its parameter `param` (normalized), as it reports it.
  double own(int param) {
    host::HostedInstance* h = hosted();
    if (!h) return -1;
    host::UiUpdate u;  // (as the app does every frame: a VST3 controller takes the values here)
    h->pumpUi(u);
    return h->backend()->paramNormalized(h->hostedClass().params[static_cast<size_t>(param)].id);
  }
};

// ---------------------------------------------------------------- 1. CLAP: soft by default

void testClap() {
  GridlineClapProbe* cp = clapProbe();
  host::ScanResult sr = host::findFormat("clap")->scanInProcess(kClapBundle);
  host::registerScanResult(sr);
  expect(cp != nullptr && sr.ok, "the test CLAP plugin loads");
  if (!cp) return;
  expect(!host::hostOptions(kClapSynth).modulation, "the plugin's own \"modulation\" option stays off (its default)");
  Rig g(kClapSynth, 0, 0.3f);  // Gain (modulatable), song value 0.5
  expect(g.hosted() != nullptr, "the CLAP synth is hosted on the channel");
  double lo = 1, hi = 0, modMin = 1, modMax = -1;
  for (int k = 0; k < 60; ++k) {
    g.run(1);
    lo = std::min(lo, g.own(0)), hi = std::max(hi, g.own(0));
    modMin = std::min(modMin, cp->lastMod), modMax = std::max(modMax, cp->lastMod);
  }
  std::printf("# CLAP Gain: own %.3f..%.3f, modulation %.3f..%.3f\n", lo, hi, modMin, modMax);
  expect(near(lo, 0.5, 1e-6) && near(hi, 0.5, 1e-6), "a board LFO leaves the CLAP plugin's own value at the song's 0.5");
  expect(modMax > 0.2 && modMin < -0.2, "it moves Gain as modulation (CLAP_EVENT_PARAM_MOD), both ways");
  // No allocation while it plays.
  gAllocs = 0;
  gCounting = true;
  g.run(40);
  gCounting = false;
  expect(gAllocs.load() == 0, "no allocation on the audio thread while a board LFO modulates a CLAP parameter");
  // Switched off: the modulation goes back to 0, the plugin's value stays the song's.
  g.d.editLfo(g.lfo, "off", [](SongLfo& x) { x.on = false; });
  g.rebuild();
  g.run(8);
  expect(near(cp->lastMod, 0, 1e-9) && near(g.own(0), 0.5, 1e-6), "switched off: modulation 0, the plugin at the song's value");
  // On again, then unlinked: the same.
  g.d.editLfo(g.lfo, "on", [](SongLfo& x) { x.on = true; });
  g.rebuild();
  g.run(8);
  expect(std::fabs(cp->lastMod) > 1e-6, "on again: it modulates again");
  g.d.removeLfoLink(g.lfo, channelPluginParam(g.ch, 0));
  g.rebuild();
  g.run(8);
  expect(near(cp->lastMod, 0, 1e-9) && near(g.own(0), 0.5, 1e-6), "unlinked: modulation 0, the plugin at the song's value");

  // A stepped parameter (Mode, a choice of 3) is moved by value: it is not modulatable.
  Rig s(kClapSynth, 2, 1.0f);
  double mlo = 1, mhi = 0;
  for (int k = 0; k < 60; ++k) s.run(1), mlo = std::min(mlo, s.own(2)), mhi = std::max(mhi, s.own(2));
  std::printf("# CLAP Mode: own %.3f..%.3f\n", mlo, mhi);
  expect(mhi > mlo, "a choice parameter is moved by value");
}

// ---------------------------------------------------------------- 1b. CLAP in the sandbox

// The same in the sandbox (the plugin in its own process; modulation through the sandbox's shared
// memory, as it already was for links). Offline, so a slow machine's late block is not silence.
void testClapSandbox() {
  host::setChildExecutable(GRIDLINE_CLI_EXE);
  host::setRunInSandbox(kClapSynth, true);
  Rig g(kClapSynth, 0, 0.3f);
  g.eng.setOffline(true);
  host::HostedInstance* h = g.hosted();
  expect(h && h->sandboxed(), "the CLAP synth runs in the sandbox");
  if (!h) {
    host::setRunInSandbox(kClapSynth, false);
    return;
  }
  g.eng.noteOn(g.ch, 69, 1.0f);
  float lo = 2, hi = 0;
  double ownLo = 1, ownHi = 0;
  int readBacks = 0;
  for (int k = 0; k < 60; ++k) {
    g.run(1);
    // The plugin's own Gain, as the sandbox reads it from the plugin's process (Backend::paramNormalized).
    const double own = h->backend()->paramNormalized(h->hostedClass().params[0].id);
    ++readBacks, ownLo = std::min(ownLo, own), ownHi = std::max(ownHi, own);
    host::UiUpdate u;  // (the frame's pump, as the app runs it; its read-back printed for information)
    h->pumpUi(u);
    if (u.readback && !u.values.empty()) std::printf("# sandbox pump read-back at %d: Gain %.3f\n", k, static_cast<double>(u.values[0]));
    if (k < 4) continue;  // (the note's start)
    float pk = 0;
    for (float x : g.l) pk = std::max(pk, std::fabs(x));
    lo = std::min(lo, pk), hi = std::max(hi, pk);
  }
  std::printf("# sandbox CLAP: block peaks %.3f..%.3f, own Gain read %d times %.3f..%.3f\n", static_cast<double>(lo), static_cast<double>(hi),
              readBacks, ownLo, ownHi);
  expect(hi > 0.7f && lo < 0.3f, "sandbox: the board LFO moves the plugin's sound (Gain 0.2 .. 0.8)");
  expect(readBacks > 0 && near(ownLo, 0.5, 1e-6) && near(ownHi, 0.5, 1e-6), "sandbox: the plugin's own Gain, read back, stays the song's 0.5");
  host::setRunInSandbox(kClapSynth, false);
}

// ---------------------------------------------------------------- 1b2. read-back is the base

// A hosted plugin's values read back (the frame pump's first read-back, which the app takes into the
// song, and the plugin's own) are the song's: with no link, and with a board LFO linked at depth 0.3 (the
// base, not base plus modulation). In this process and in the sandbox.
void testReadBack() {
  host::setChildExecutable(GRIDLINE_CLI_EXE);
  for (int sandbox = 0; sandbox < 2; ++sandbox) {
    host::setRunInSandbox(kClapSynth, sandbox == 1);
    for (int linked = 0; linked < 2; ++linked) {
      Rig g(kClapSynth, 0, 0.3f, linked == 1);
      g.eng.setOffline(true);
      host::HostedInstance* h = g.hosted();
      if (!h) continue;
      double pumpLo = 9, pumpHi = -9, ownLo = 9, ownHi = -9;
      int pumps = 0;
      for (int k = 0; k < 24; ++k) {
        g.run(1);
        host::UiUpdate u;
        h->pumpUi(u);
        if (u.readback && !u.values.empty())
          ++pumps, pumpLo = std::min(pumpLo, static_cast<double>(u.values[0])), pumpHi = std::max(pumpHi, static_cast<double>(u.values[0]));
        const double own = h->backend()->paramNormalized(h->hostedClass().params[0].id);
        ownLo = std::min(ownLo, own), ownHi = std::max(ownHi, own);
      }
      char what[160];
      std::snprintf(what, sizeof what, "%s, %s: the read-back is the song's Gain 0.5 (pump %d x %.3f..%.3f, own %.3f..%.3f)",
                    sandbox ? "sandbox" : "in process", linked ? "LFO linked at 0.3" : "no link", pumps, pumpLo, pumpHi, ownLo, ownHi);
      expect(pumps > 0 && near(pumpLo, 0.5, 1e-6) && near(pumpHi, 0.5, 1e-6) && near(ownLo, 0.5, 1e-6) && near(ownHi, 0.5, 1e-6), what);
    }
  }
  host::setRunInSandbox(kClapSynth, false);
}

// A plugin that already has saved state and a link: the project is saved and opened again, a NEW link
// is added after it opened, and the song keeps its value (the read-back and the plugin's own value stay
// the song's 0.5). In this process and in the sandbox.
void testSavedState() {
  host::setChildExecutable(GRIDLINE_CLI_EXE);
  for (int sandbox = 0; sandbox < 2; ++sandbox) {
    host::setRunInSandbox(kClapSynth, sandbox == 1);
    Song saved;
    ObjectId ch = kNoId, lfo1 = kNoId;
    {
      Rig a(kClapSynth, 0, 0.3f);  // linked at 0.3
      a.eng.setOffline(true);
      a.run(4);
      std::string data;
      host::HostedInstance* h = a.hosted();
      expect(h && h->captureState(data) && !data.empty(), "the plugin gives its state");
      a.d.editChannel(a.ch, "state", [&](Channel& c) { c.plugin.data = data; });
      Json jr;
      std::string err;
      expect(jsonParse(jsonCompact(songToJson(a.d.song())), jr) && songFromJson(jr, saved, &err), ("saved and opened again " + err).c_str());
      ch = a.ch, lfo1 = a.lfo;
    }
    Rig b(saved, ch, lfo1);
    b.eng.setOffline(true);
    host::HostedInstance* h = b.hosted();
    if (!h) continue;
    b.run(4);
    // A new link after opening: a second LFO on Gain.
    SongLfo x = lfo::makeDefault(b.d.song(), LfoKind::Lfo);
    x.tempoSync = false, x.rateHz = 3.0f;
    const ObjectId lfo2 = b.d.addLfo(x);
    expect(lfo::link(b.d, lfo2, channelPluginParam(ch, 0), 0.2f), "a new link after opening");
    b.rebuild();
    double pumpLo = 9, pumpHi = -9, ownLo = 9, ownHi = -9;
    int pumps = 0;
    for (int k = 0; k < 24; ++k) {
      b.run(1);
      host::UiUpdate u;
      h->pumpUi(u);
      if (u.readback && !u.values.empty())
        ++pumps, pumpLo = std::min(pumpLo, static_cast<double>(u.values[0])), pumpHi = std::max(pumpHi, static_cast<double>(u.values[0]));
      const double own = h->backend()->paramNormalized(h->hostedClass().params[0].id);
      ownLo = std::min(ownLo, own), ownHi = std::max(ownHi, own);
    }
    const float song = b.d.song().channel(ch)->plugin.params[0];
    char what[200];
    std::snprintf(what, sizeof what, "%s, saved state, a new link after opening: the song keeps Gain 0.5 (song %.3f, read-back %d x %.3f..%.3f, own %.3f..%.3f)",
                  sandbox ? "sandbox" : "in process", static_cast<double>(song), pumps, pumps ? pumpLo : 0.5, pumps ? pumpHi : 0.5, ownLo, ownHi);
    expect(near(song, 0.5, 1e-6) && (pumps == 0 || (near(pumpLo, 0.5, 1e-6) && near(pumpHi, 0.5, 1e-6))) && near(ownLo, 0.5, 1e-6) && near(ownHi, 0.5, 1e-6),
           what);
  }
  host::setRunInSandbox(kClapSynth, false);
}

// ---------------------------------------------------------------- 1c. ramps and smoothing

// A value a board source moves reaches the plugin at the end of its control block (a two-point
// ramp: plugins that read their parameter queue sample by sample glide from the last block's value
// instead of stepping), on a mixer slot's effect too. New links to an installed plugin's parameter
// smooth over 5 ms; built-in targets keep 0.
void testRampsAndSmoothing() {
  GridlineClapProbe* cp = clapProbe();
  if (!cp) return;
  Document d(makeEmptySong());
  const ObjectId t1 = d.song().mixer[1].id;
  d.setSlotPlugin(t1, 0, kClapGain);
  SongLfo x = lfo::makeDefault(d.song(), LfoKind::Lfo);
  x.tempoSync = false, x.rateHz = 7.0f;
  const ObjectId id = d.addLfo(x);
  const ParamId level = slotParam(t1, 0, 0);
  expect(lfo::link(d, id, level, 0.3f), "a board LFO links to a CLAP effect's Level on a mixer slot");
  const ModLink* m = findLfoLink(d.song(), id, level.owner, level.index);
  expect(m && near(m->smoothMs, 5, 1e-6), "a new link to an installed plugin's parameter smooths over 5 ms");
  const ObjectId ch = d.addChannel("Lead", "gl.synth");
  lfo::link(d, id, channelParam(ch, ChannelParam::Pan), 0.3f);
  const ModLink* mp = findLfoLink(d.song(), id, ch, static_cast<uint32_t>(ChannelParam::Pan));
  expect(mp && mp->smoothMs == 0, "a new link to a built-in control keeps no smoothing");
  ProgramBuilder pb;
  pb.setSampleRate(48000);
  AudioEngine eng(48000);
  eng.setProgram(pb.build(d.song()));
  eng.play();
  std::vector<float> l(64), r(64);
  int atEnd = 0, seen = 0;
  for (int k = 0; k < 40; ++k) {
    cp->lastParamTime = -1;
    eng.process(l.data(), r.data(), 64);
    if (cp->lastParamTime >= 0) ++seen, atEnd += cp->lastParamTime == 63;
  }
  std::printf("# Level events seen %d, at the block's end %d\n", seen, atEnd);
  expect(seen > 20 && atEnd == seen, "every value the board LFO sets reaches the effect at its block's end (frame 63 of 64)");
}

// ---------------------------------------------------------------- 1d. stepped parameters warn

// An installed plugin's stepped parameter without value names (a count, a mode by number) can be
// linked; the drop warns that it jumps between its steps, as a choice's does. A smooth one: no warning.
void testSteppedWarning() {
  host::ScanResult r;
  r.ok = true;
  r.format = "clap";
  r.bundle = "/nonexistent/k476-steps.clap";
  host::ScannedClass c;
  c.uid = "org.gridline.test.k476steps";
  c.name = "K476 Steps";
  c.inputChannels = c.outputChannels = 2;
  host::ScannedParam voices;
  voices.id = 1, voices.title = "Voices", voices.stepCount = 7;
  host::ScannedParam drive;
  drive.id = 2, drive.title = "Drive";
  c.params = {voices, drive};
  r.classes.push_back(c);
  host::registerScanResult(r);
  Document d(makeEmptySong());
  const ObjectId t1 = d.song().mixer[1].id;
  d.setSlotPlugin(t1, 0, "clap:org.gridline.test.k476steps");
  const ObjectId id = d.addLfo(lfo::makeDefault(d.song(), LfoKind::Lfo));
  const Song& s = d.song();
  std::string why, warn;
  const bool a = mod::canLink(s, mod::boardSource(s, id), slotParam(t1, 0, 0), &why, &warn);
  std::printf("# stepped: %d \"%s\"\n", a ? 1 : 0, warn.c_str());
  expect(a && warn.find("8 steps") != std::string::npos, "a stepped parameter of 8 values can be linked, with a warning that it jumps");
  warn.clear();
  expect(mod::canLink(s, mod::boardSource(s, id), slotParam(t1, 0, 1), &why, &warn) && warn.empty(), "a smooth one: no warning");
}

// ---------------------------------------------------------------- 2. VST3: by value, the song's value back

void testVst3() {
  host::ScanResult sr = vst3::scanBundleInProcess(kVst3Bundle);
  host::registerScanResult(sr);
  expect(sr.ok, "the test VST3 plugins are scanned");
  if (!sr.ok) return;
  Rig g(kVst3Synth, 0, 0.3f);  // Gain, song value 0.5
  double lo = 1, hi = 0;
  for (int k = 0; k < 60; ++k) g.run(1), lo = std::min(lo, g.own(0)), hi = std::max(hi, g.own(0));
  std::printf("# VST3 Gain: own %.3f..%.3f\n", lo, hi);
  expect(hi - lo > 0.3, "a board LFO moves the VST3 plugin's value");
  g.d.editLfo(g.lfo, "off", [](SongLfo& x) { x.on = false; });
  g.rebuild();
  g.run(8);
  expect(near(g.own(0), 0.5, 1e-3), "switched off: the VST3 plugin is back at the song's value");
  g.d.editLfo(g.lfo, "on", [](SongLfo& x) { x.on = true; });
  g.rebuild();
  g.run(20);
  g.d.removeLfoLink(g.lfo, channelPluginParam(g.ch, 0));
  g.rebuild();
  g.run(8);
  expect(near(g.own(0), 0.5, 1e-3), "unlinked: the VST3 plugin is back at the song's value");
}

// ---------------------------------------------------------------- 3. built-in targets

void testBuiltin() {
  Document d(makeEmptySong());
  const ObjectId ch = d.addChannel("Lead", "gl.synth");
  SongLfo x = lfo::makeDefault(d.song(), LfoKind::Lfo);
  x.tempoSync = false, x.rateHz = 7.0f;
  const ObjectId id = d.addLfo(x);
  const ParamId pan = channelParam(ch, ChannelParam::Pan);
  lfo::link(d, id, pan, 0.5f);
  ProgramBuilder pb;
  AudioEngine eng(48000);
  auto prog = pb.build(d.song());
  eng.setProgram(prog);
  eng.play();
  std::vector<float> l(256), r(256);
  for (int k = 0; k < 13; ++k) eng.process(l.data(), r.data(), 256);
  double moved = 0;
  const bool was = pb.lfoValue(pan, moved);
  const float heard = prog->channels[0].modPan;
  d.editLfo(id, "off", [](SongLfo& y) { y.on = false; });
  prog = pb.build(d.song());
  eng.setProgram(prog);
  for (int k = 0; k < 4; ++k) eng.process(l.data(), r.data(), 256);
  double now = -1;
  const bool still = pb.lfoValue(pan, now);
  const float after = prog->channels[0].modPan;
  std::printf("# built-in pan: moved %d %.3f (heard %.3f), after off %d %.3f (heard %.3f)\n", was ? 1 : 0, moved, static_cast<double>(heard),
              still ? 1 : 0, now, static_cast<double>(after));
  expect(was && !near(moved, 0, 1e-3) && !near(heard, 0, 1e-3), "a board LFO moves a built-in knob");
  expect(near(after, 0, 1e-6), "switched off: the built-in knob plays its own value");
  expect(!still || near(now, 0, 1e-6), "switched off: the knob no longer shows the LFO's value");
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k476_hosted");
  testClap();
  testClapSandbox();
  testReadBack();
  testSavedState();
  testRampsAndSmoothing();
  testSteppedWarning();
  testVst3();
  testBuiltin();
  return finish();
}
