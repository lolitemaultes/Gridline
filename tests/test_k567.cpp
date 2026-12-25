// Gridline - K-567: cut groups on installed plugins. A plugin keeps its voices to itself: a cut has to
// end its release tails, latched notes and raw MIDI notes too, without a click, at the place the cut is
// heard (the plugin's latency), and without silencing anything a cut group must leave alone.
// The in-tree CLAP test synth with GRIDLINE_TEST_SYNTH (tests/clap/TestPlugin.cpp: a release tail, a drone,
// a latency, deaf to every "sound off" message), in this process and in the sandbox; the VST3 test synth.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "clap/Probe.h"
#include "core/Document.h"
#include "core/PluginParams.h"
#include "core/Project.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"
#include "host/CutGate.h"
#include "host/Dylib.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/PluginScan.h"

using namespace gl;

namespace {

const std::string kClapBundle = GRIDLINE_CLAP_TESTPLUG;
const std::string kVst3Bundle = GRIDLINE_TESTPLUG_BUNDLE;
const std::string kClapSynth = "clap:org.gridline.test.synth";
const std::string kVst3Synth = "vst3:47524944" "4C494E45" "54535931" "00000001";
constexpr int kRate = 48000, kBlock = 256;
constexpr int kFade = 192;  // 4 ms

GridlineClapProbe* clapProbe() {
#if defined(__APPLE__)
  const std::string bin = kClapBundle + "/Contents/MacOS/GridlineTest";
#else
  const std::string bin = kClapBundle;
#endif
  void* h = host::dl::loaded(bin);
  if (!h) h = host::dl::open(bin, nullptr, true);
  void* f = h ? host::dl::sym(h, "gridline_clap_probe") : nullptr;
  return f ? host::toFunction<GridlineClapProbe* (*)()>(f)() : nullptr;
}
void synthIs(const char* wishes) {
#if defined(_WIN32)
  _putenv_s("GRIDLINE_TEST_SYNTH", wishes);
#else
  if (*wishes) setenv("GRIDLINE_TEST_SYNTH", wishes, 1);
  else unsetenv("GRIDLINE_TEST_SYNTH");
#endif
}

float peak(const std::vector<float>& v, int from, int to) {
  float p = 0;
  for (int i = std::max(0, from); i < to && i < static_cast<int>(v.size()); ++i) p = std::max(p, std::fabs(v[static_cast<size_t>(i)]));
  return p;
}
float jump(const std::vector<float>& v, int from, int to) {  // the largest step from one sample to the next
  float p = 0;
  for (int i = std::max(1, from); i < to && i < static_cast<int>(v.size()); ++i)
    p = std::max(p, std::fabs(v[static_cast<size_t>(i)] - v[static_cast<size_t>(i - 1)]));
  return p;
}

// A plugin's channel ("victim") cut by the group of a muted built-in channel ("cutter").
struct Rig {
  Document d{makeEmptySong()};
  ObjectId victim = kNoId, cutter = kNoId;
  ProgramBuilder pb;
  AudioEngine eng{kRate};
  std::shared_ptr<const Program> prog;
  std::vector<float> out, right, aux;  // everything heard so far; the plugin's second output
  explicit Rig(const std::string& type) {
    victim = d.addChannel("victim", type);
    cutter = d.addChannel("cutter", "gl.synth");
    d.editChannel(victim, "cut by", [](Channel& c) { c.cutBy = 2; });
    d.editChannel(cutter, "cuts", [](Channel& c) { c.cutGroup = 2, c.muted = true; });
    pb.setSampleRate(kRate);
    eng.setOffline(true);
    build();
  }
  void build() {
    prog = pb.build(d.song());
    eng.setProgram(prog);
  }
  Generator* gen() const {
    for (const ProgChannel& c : prog->channels)
      if (c.id == victim && c.rt) return c.rt->gen.get();
    return nullptr;
  }
  ChannelRuntime* rt() const {
    for (const ProgChannel& c : prog->channels)
      if (c.id == victim) return c.rt.get();
    return nullptr;
  }
  int now() const { return static_cast<int>(out.size()); }
  void run(int blocks) {
    float L[kBlock], R[kBlock];
    for (int b = 0; b < blocks; ++b) {
      eng.process(L, R, kBlock);
      out.insert(out.end(), L, L + kBlock);
      right.insert(right.end(), R, R + kBlock);
      const float *aL = nullptr, *aR = nullptr;
      Generator* g = gen();
      if (g && g->auxOutputCount() > 0 && g->auxOutput(0, aL, aR)) aux.insert(aux.end(), aL, aL + kBlock);
      else aux.insert(aux.end(), static_cast<size_t>(kBlock), 0.0f);
    }
  }
  void seconds(double s) { run(static_cast<int>(std::ceil(s * kRate / kBlock))); }
  void cut() { eng.noteOn(cutter, 60, 0.8f); }
};

// ---------------------------------------------------------------- held and ringing notes, what the plugin is told

void testCut(const char* where) {
  const std::string at = std::string(" (") + where + ")";
  synthIs("release=4");
  for (const bool letGo : {false, true}) {
    Rig r(kClapSynth);
    r.eng.noteOn(r.victim, 69, 0.8f);
    r.run(20);
    if (letGo) r.eng.noteOff(r.victim, 69), r.run(4);
    const int c = r.now();
    const std::string which = (letGo ? "a note let go and ringing" : "a held note") + at;
    expect(peak(r.out, c - 1024, c) > 0.05f && peak(r.aux, c - 1024, c) > 0.05f, ("rings before the cut: " + which).c_str());
    r.cut();
    r.seconds(1.5);
    expect(peak(r.out, c, c + kFade / 2) > 0.02f, ("fades, not a step: " + which).c_str());
    expect(peak(r.out, c + kFade, r.now()) < 1e-6f, ("silent 4 ms after the cut: " + which).c_str());
    expect(peak(r.aux, c + kFade, r.now()) < 1e-6f, ("its second output too: " + which).c_str());
    const float before = jump(r.out, c - 1024, c), after = jump(r.out, c, r.now());
    expect(after <= before * 1.15f, ("no click at the cut (largest step " + std::to_string(after) + ", before " + std::to_string(before) + "): " + which).c_str());
    const int on = r.now();
    r.eng.noteOn(r.victim, 72, 0.8f);
    r.run(8);
    expect(peak(r.out, on, on + 48) > 0.02f, ("the next note plays from its first sample, at full level: " + which).c_str());
    const float open = peak(r.out, on, on + 256), later = peak(r.out, on + 1024, on + 2048);
    expect(open > 0.95f * later, ("... " + std::to_string(open) + " of " + std::to_string(later)).c_str());
  }
}

// The probe's counters at one moment (the probe itself can't be copied: it holds atomics).
struct Counts {
  int noteOffs, allNotesOff, allSoundOff, sustainOff, chokes, chokesAll;
  explicit Counts(const GridlineClapProbe& p)
      : noteOffs(p.noteOffs), allNotesOff(p.allNotesOff), allSoundOff(p.allSoundOff), sustainOff(p.sustainOff), chokes(p.chokes),
        chokesAll(p.chokesAll) {}
};

void testMessages(GridlineClapProbe* cp) {
  synthIs("release=4");
  {
    Rig r(kClapSynth);
    r.eng.noteOn(r.victim, 60, 0.8f), r.eng.noteOn(r.victim, 64, 0.8f);
    r.run(4);
    r.eng.noteOff(r.victim, 64);
    r.run(4);
    const Counts a(*cp);
    r.cut();
    r.eng.noteOn(r.cutter, 67, 0.8f);  // a chord of the cutting channel cuts once
    r.run(8);
    expect(cp->chokesAll - a.chokesAll == 1 && cp->chokes - a.chokes == 1, "CLAP notes: one choke for every port, channel and key");
    expect(cp->noteOffs - a.noteOffs == 1, "CLAP notes: the held note gets its note-off, once");
    expect(cp->allSoundOff == a.allSoundOff && cp->allNotesOff == a.allNotesOff && cp->sustainOff == a.sustainOff,
           "CLAP notes: no MIDI messages");
  }
  synthIs("release=4,midi");
  {
    Rig r(kClapSynth);
    r.eng.noteOn(r.victim, 60, 0.8f);
    r.run(4);
    r.eng.setMidiTarget(r.victim);
    const Counts a(*cp);
    cp->soundOffChannels = 0;
    const int c = r.now();
    r.cut();
    r.run(8);
    expect(cp->allNotesOff - a.allNotesOff == 1 && cp->allSoundOff - a.allSoundOff == 1 && cp->sustainOff - a.sustainOff == 1 && cp->chokes == a.chokes,
           "MIDI notes: sustain up, All Notes Off, All Sound Off, once");
    expect(cp->soundOffChannels == 1u, "MIDI notes: only on the channel it was played on");
    expect(peak(r.out, c + kFade, r.now()) < 1e-6f, "MIDI notes: silent 4 ms after the cut");
  }
}

// The voice limit and mono end their own notes only: today's note-off, nothing else (the user decides on them).
void testLimitAndMono(GridlineClapProbe* cp) {
  synthIs("release=4");
  Rig r(kClapSynth);
  r.d.editChannel(r.victim, "two voices", [](Channel& c) { c.polyphony = 2; });
  r.build();
  for (int key : {60, 64}) r.eng.noteOn(r.victim, static_cast<float>(key), 0.8f), r.run(2), r.eng.noteOff(r.victim, static_cast<float>(key)), r.run(2);
  const int chokes = cp->chokes, c = r.now();
  r.eng.noteOn(r.victim, 67, 0.0f);
  r.run(8);
  expect(cp->chokes == chokes && peak(r.out, c + 1024, r.now()) > 0.02f, "voice limit: the other notes' tails ring on");
  r.d.editChannel(r.victim, "mono", [](Channel& c2) { c2.polyphony = 0, c2.mono = true; });
  r.build();
  r.eng.noteOn(r.victim, 62, 0.8f);
  r.run(4);
  r.eng.noteOn(r.victim, 65, 0.8f);
  r.run(8);
  expect(cp->chokes == chokes, "mono: nothing but its note-off");
}

// ---------------------------------------------------------------- latency

void testLatency(const char* where) {
  const std::string at = std::string(" (") + where + ")";
  constexpr int kLat = 3000;
  synthIs("release=4,latency=3000");
  Rig r(kClapSynth);
  expect(r.gen() && r.gen()->latencySamples() == kLat, ("the synth reports its latency" + at).c_str());
  r.eng.noteOn(r.victim, 69, 0.8f);
  r.run(40);
  const int c = r.now();
  const float steady = peak(r.out, c - 1024, c);
  r.cut();
  r.run(2);
  const int on = r.now();  // the next note comes while the old sound is still on its way
  r.eng.noteOn(r.victim, 76, 0.8f);
  r.run(40);
  expect(peak(r.out, c + kLat - 512, c + kLat) > 0.95f * steady, ("latency: what was played before the cut is still heard" + at).c_str());
  expect(peak(r.out, c + kLat + kFade, on + kLat) < 1e-6f, ("latency: silent from the cut's own place on" + at).c_str());
  expect(peak(r.out, on + kLat, on + kLat + 256) > 0.9f * steady, ("latency: the next note at its own place, at full level" + at).c_str());
  expect(peak(r.aux, c + kLat + kFade, on + kLat) < 1e-6f && peak(r.aux, on + kLat, on + kLat + 512) > 0.05f, ("latency: the second output alike" + at).c_str());
}

// ---------------------------------------------------------------- the pedal, notes on the same sample, raw MIDI notes

void testPedal() {
  synthIs("release=0.01,midi");
  Rig r(kClapSynth);
  r.eng.setMidiTarget(r.victim);
  r.eng.midiEvent(0xB0, 64, 127);
  r.eng.midiEvent(0x90, 60, 100);
  r.run(4);
  r.eng.midiEvent(0x80, 60, 0);
  r.run(20);
  const int c = r.now();
  expect(peak(r.out, c - 1024, c) > 0.05f, "pedal: the note is held by the pedal");
  r.cut();
  r.run(40);
  expect(peak(r.out, c + kFade, r.now()) < 1e-6f, "pedal: the cut ends it");
  r.eng.midiEvent(0x90, 64, 100);
  r.run(4);
  r.eng.midiEvent(0x80, 64, 0);
  r.run(40);
  expect(peak(r.out, r.now() - 1024, r.now()) > 0.05f, "pedal: still down: it holds the note played after the cut");
  r.eng.midiEvent(0xB0, 64, 0);
  r.run(40);
  expect(peak(r.out, r.now() - 1024, r.now()) < 1e-6f, "pedal: up at last: it ends");
}

void testRawNote(const std::string& type, const char* name) {
  synthIs("release=4");
  Rig r(type);
  r.eng.setMidiTarget(r.victim);
  r.eng.midiEvent(0x90, 62, 100);
  r.run(20);
  const int c = r.now();
  expect(peak(r.out, c - 1024, c) > 0.02f, (std::string("a key held on a MIDI keyboard sounds: ") + name).c_str());
  r.cut();
  r.seconds(2.5);
  expect(peak(r.out, c + kFade, r.now()) < 1e-6f, (std::string("... and is cut, for good: ") + name).c_str());
}

// Sequenced: bar 1 a long chord on the victim; the cutter at beat 3 together with a new victim note (which
// stays); the cutter alone at beat 4. Any block size, live and offline: the same samples.
Song sequencedSong(bool selfCut) {
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  const ObjectId pat = d.song().patterns[0].id;
  const ObjectId v = d.addChannel("victim", kClapSynth);
  d.addNote(pat, v, Note{0, bar / 4, 60, 100});
  d.addNote(pat, v, Note{0, bar / 4, 64, 100});
  d.addNote(pat, v, Note{bar / 2, bar / 8, 72, 100});
  if (selfCut) {
    d.editChannel(v, "self", [](Channel& c) { c.cutBy = c.cutGroup = 3; });
  } else {
    const ObjectId k = d.addChannel("cutter", "gl.synth");
    d.editChannel(v, "cut by", [](Channel& c) { c.cutBy = 3; });
    d.editChannel(k, "cuts", [](Channel& c) { c.cutGroup = 3, c.muted = true; });
    d.addNote(pat, k, Note{bar / 2, bar / 16, 60, 100});
    d.addNote(pat, k, Note{bar / 2, bar / 16, 67, 100});
    d.addNote(pat, k, Note{3 * bar / 4, bar / 16, 60, 100});
  }
  d.addClip(pat, 0, 0);
  Song s = d.song();
  s.tempo = 120;
  return s;
}
std::vector<float> playSong(const Song& s, int block, bool offline) {
  ProgramBuilder pb;
  pb.setSampleRate(kRate);
  AudioEngine eng{kRate};
  eng.setOffline(offline);
  eng.setProgram(pb.build(s));
  eng.setMode(PlayMode::Song);
  eng.play();
  const int frames = 96000;
  std::vector<float> L(static_cast<size_t>(frames)), R(static_cast<size_t>(block));
  for (int pos = 0; pos < frames; pos += block) eng.process(L.data() + pos, R.data(), std::min(block, frames - pos));
  return L;
}
void testSequenced() {
  synthIs("release=4");
  const std::vector<float> a = playSong(sequencedSong(false), 512, true);
  expect(peak(a, 40000, 47900) > 0.02f, "sequenced: the chord's tail rings up to the cut");
  expect(peak(a, 48000, 48100) > 0.02f && peak(a, 50000, 54000) > 0.05f, "sequenced: a note that starts with the cut stays");
  {  // ... alone: the chord's tail is gone (the same song without the chord)
    Song only = sequencedSong(false);
    for (auto& [ch, notes] : only.patterns[0].notes)
      notes.erase(std::remove_if(notes.begin(), notes.end(), [](const Note& n) { return n.start == 0; }), notes.end());
    const std::vector<float> b = playSong(only, 512, true);
    float apart = 0;
    for (size_t i = 48000; i < a.size(); ++i) apart = std::max(apart, std::fabs(a[i] - b[i]));
    expect(apart < 1e-6f, ("sequenced: ... and nothing of the chord is left under it (" + std::to_string(apart) + ")").c_str());
  }
  expect(peak(a, 72000 + kFade, 96000) < 1e-6f, "sequenced: the second cut silences it");
  for (int block : {64, 333, 1000}) {
    const std::vector<float> b = playSong(sequencedSong(false), block, true);
    expect(a == b, ("sequenced: the same samples in blocks of " + std::to_string(block)).c_str());
  }
  expect(a == playSong(sequencedSong(false), 512, false), "sequenced: playback and export are the same samples");
  const std::vector<float> self = playSong(sequencedSong(true), 512, true);
  float apart = 0;
  for (size_t i = 48000; i < 72000; ++i) apart = std::max(apart, std::fabs(a[i] - self[i]));
  expect(apart < 1e-6f && peak(self, 80000, 96000) > 0.01f, "sequenced: a channel that cuts itself: the new note alone, with its own tail");
}

// ---------------------------------------------------------------- when the output opens again

void testOwnSound() {
  synthIs("drone");
  {
    Rig r(kClapSynth);
    r.seconds(0.5);
    const int c = r.now();
    r.cut();
    r.seconds(2);
    expect(peak(r.out, c + kFade, c + kRate - 64) < 1e-6f, "a drone: silent for the second after the cut");
    expect(peak(r.out, c + kRate + 2400, r.now()) > 0.05f, "... then it is back");
    expect(jump(r.out, c, r.now()) <= 1.05f * jump(r.out, 0, c), "... without a click either way");
  }
  synthIs("drone,dronetrem=0.5");  // full depth, one swell in two seconds
  {
    Rig r(kClapSynth);
    r.seconds(0.5);
    const int c = r.now();
    r.cut();
    r.seconds(6);
    expect(peak(r.out, c + kFade, c + kRate) < 1e-6f && peak(r.out, c + 5 * kRate, r.now()) > 0.05f, "a drone with a slow swell: silent, then back");
  }
  // Dying sounds of a plugin deaf to every message stay cut to the end. (release: seconds to -60 dB)
  for (const char* tail : {"ignore,release=30", "ignore,release=12,trem=0.5", "ignore,release=20,trem=0.23", "ignore,release=12,trem=3"}) {
    synthIs(tail);
    Rig r(kClapSynth);
    r.eng.noteOn(r.victim, 69, 1.0f);
    r.run(8);
    r.eng.noteOff(r.victim, 69);
    r.seconds(1);
    const int c = r.now();
    expect(peak(r.out, 0, c) > 0.05f, (std::string("rings: ") + tail).c_str());
    r.cut();
    r.seconds(25);
    const float back = peak(r.out, c + kFade, r.now());
    expect(back < 2e-4f, ("a dying sound does not come back (" + std::string(tail) + ": " + std::to_string(back) + ")").c_str());
  }
  // ... except under a new note: that one is Gridline's to play. Stated in the report, not promised away.
  synthIs("ignore,release=12");
  {
    Rig r(kClapSynth);
    r.eng.noteOn(r.victim, 69, 0.8f);
    r.run(20);
    const int c = r.now();
    r.cut();
    r.run(40);
    expect(peak(r.out, c + kFade, r.now()) < 1e-6f, "a plugin deaf to every message: silent after the cut");
    const int on = r.now();
    r.eng.noteOn(r.victim, 81, 0.4f);
    r.run(40);
    std::printf("# deaf plugin: old tail before the cut %.3f; with the next note (alone %.3f) %.3f\n", static_cast<double>(peak(r.out, c - 1024, c)), 0.1,
                static_cast<double>(peak(r.out, on + 1024, r.now())));
    expect(jump(r.out, on, r.now()) < 0.05f, "... its old tail comes back under the next note without a click");
  }
}

// What the plugin already sent into the mixer is not the plugin's any more: an echo there rings on.
void testMixerEcho() {
  synthIs("release=4");
  Rig r(kClapSynth);
  const ObjectId track = r.d.addMixerTrack();
  r.d.routeChannel(r.victim, track);
  r.d.setSlotPlugin(track, 0, "gl.delay");
  r.build();
  r.eng.noteOn(r.victim, 69, 0.8f);
  r.seconds(1);
  const int c = r.now();
  r.cut();
  r.seconds(1);
  expect(peak(r.out, c + 2 * kFade, r.now()) > 0.01f, "an echo on the mixer track rings on after the cut");
}

// ---------------------------------------------------------------- cost: a silent plugin rests

void testRest(GridlineClapProbe* cp) {
  synthIs("release=0.2");
  Rig r(kClapSynth);
  r.eng.setOffline(false);  // (an export never rests anything)
  r.eng.noteOn(r.victim, 69, 0.8f);
  r.run(20);
  r.eng.noteOff(r.victim, 69);
  int chokesLate = 0;
  for (int k = 0; k < 40; ++k) {  // the cutter four times a second for ten seconds
    const int before = cp->chokes;
    r.cut();
    r.seconds(0.25);
    if (k >= 12) chokesLate += cp->chokes - before;
  }
  expect(r.rt() && r.rt()->restingUi.load(), "a silent plugin rests although its cutter plays on");
  expect(chokesLate == 0, "... and is not told again and again");
  const int c = r.now();
  r.eng.noteOn(r.victim, 69, 0.8f);
  r.run(20);
  expect(peak(r.out, c, r.now()) > 0.05f, "... and wakes for its next note");
  const int c2 = r.now();
  r.cut();
  r.run(20);
  expect(peak(r.out, c2 + kFade, r.now()) < 1e-6f, "... which is cut again");
}

// ---------------------------------------------------------------- the gate alone

void testGate() {
  host::CutGate g;
  g.configure(kRate);
  std::vector<float> x(kRate * 3, 0.5f);
  float* ch[1];
  auto run = [&](int64_t from, int n) { ch[0] = x.data() + from, g.process(from, n, ch, 1); };
  expect(g.idle(), "gate: open at first");
  g.close(1000), g.open(1000);
  run(0, 2000);
  expect(g.idle() && peak(x, 0, 2000) == 0.5f && x[1100] == 0.5f, "gate: a note on the cut's own sample: nothing fades");
  g.close(3000), g.open(3050);
  run(2000, 2000);
  expect(jump(x, 2000, 4000) <= 0.5f / kFade * 1.01f && x[3049] < 0.5f && x[3049] > 0.3f && x[3999] == 0.5f, "gate: opened again in the middle of its fade, without a step");
  for (int k = 0; k < 500; ++k) g.close(5000 + k), g.open(5000 + k + 1);  // (far more than it can hold: it ends open)
  run(4000, 4000);
  expect(g.idle() && x[7999] == 0.5f, "gate: more cuts than it holds: it still ends open");
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k567");
  GridlineClapProbe* cp = clapProbe();
  host::registerScanResult(host::findFormat("clap")->scanInProcess(kClapBundle));
  host::registerScanResult(host::findFormat("vst3")->scanInProcess(kVst3Bundle));
  expect(cp != nullptr, "the test CLAP plugin loads");
  if (!cp) return finish();
  testGate();
  testCut("in this process");
  testMessages(cp);
  testLimitAndMono(cp);
  testLatency("in this process");
  testPedal();
  testRawNote(kClapSynth, "CLAP");
  testRawNote(kVst3Synth, "VST3");
  testSequenced();
  testOwnSound();
  testMixerEcho();
  testRest(cp);
  host::setChildExecutable(GRIDLINE_CLI_EXE);
  host::setRunInSandbox(kClapSynth, true);
  testCut("in its own process");
  testLatency("in its own process");
  host::setRunInSandbox(kClapSynth, false);
  synthIs("");
  return finish();
}
