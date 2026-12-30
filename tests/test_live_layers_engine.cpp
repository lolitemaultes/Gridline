// Gridline - the Live layer grid through the engine (Clip Sources in Live mode): a parent launch
// keeps an exact layer playing without restarting it, replaces a different layer in the same
// channel row at its loop end, queues one launch per row (and cancels it), plays Fill once and
// restores the loop it replaced, and gives each row its own loop length.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/PluginInfo.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"

using namespace gl;

namespace {

constexpr int kSr = 44100;
constexpr int kBlock = 64;
constexpr int kRows = 1024;
constexpr int kParents = 64;

ObjectId addChannel(Song& s, const char* name = "synth") {
  Channel c;
  c.id = s.allocateId();
  c.name = name;
  c.plugin = defaultPluginState("gl.synth");
  c.mixerTrack = s.masterId();
  s.channels.push_back(c);
  return c.id;
}

// A one-beat pattern (96 ticks at 96 PPQ, 1/4): one note at 0 and one at 48.
ObjectId addPattern(Song& s, ObjectId ch, const char* name) {
  Pattern p;
  p.id = s.allocateId();
  p.name = name;
  p.bars = 1;
  p.stepsPerBar = 16;
  p.meterNum = 1;
  p.meterDen = 4;
  p.notes[ch] = {Note(0, 24, 60, 100), Note(48, 24, 64, 100)};
  s.patterns.push_back(p);
  return p.id;
}

struct Rig {
  Song s;
  ProgramBuilder b;
  AudioEngine eng{kSr};
  long clock = 0;
  void start() {
    eng.setProgram(b.build(s));
    eng.setMode(PlayMode::Live);
    eng.play();
  }
  void run(double untilTick) {
    std::vector<float> L(kBlock), R(kBlock);
    while (eng.position() + 1e-9 < untilTick) {
      eng.process(L.data(), R.data(), kBlock);
      clock += kBlock;
      if (clock > kSr * 60) break;  // never hang
    }
  }
  AudioEngine::LiveLayerView row(ObjectId ch) {
    AudioEngine::LiveLayerView v[kRows];
    const int n = eng.liveLayers(v, kRows);
    for (int i = 0; i < n; ++i)
      if (v[i].channel == ch) return v[i];
    return {};
  }
  AudioEngine::LiveParentView parent(ObjectId pat, bool* found = nullptr) {
    AudioEngine::LiveParentView v[kParents];
    const int n = eng.liveParents(v, kParents);
    for (int i = 0; i < n; ++i)
      if (v[i].pattern == pat) {
        if (found) *found = true;
        return v[i];
      }
    if (found) *found = false;
    return {};
  }
};

void testQueueAndSwitch() {
  Rig r;
  r.s = makeEmptySong();
  r.s.tempo = 120;
  const ObjectId ch = addChannel(r.s);
  const ObjectId p1 = addPattern(r.s, ch, "One");
  const ObjectId p2 = addPattern(r.s, ch, "Two");
  r.start();
  r.eng.launchLiveLayer(p1, ch);
  r.run(50);
  AudioEngine::LiveLayerView v = r.row(ch);
  expect(v.active == p1 && v.origin == 0 && v.length == 96, "live layer: the first layer plays from tick 0");
  r.eng.launchLiveLayer(p2, ch);
  r.run(60);
  v = r.row(ch);
  expect(v.active == p1 && v.queued == p2 && v.queuedAt == 96, "live layer: another layer waits for the loop end");
  r.run(110);
  v = r.row(ch);
  expect(v.active == p2 && v.queued == kNoId && v.origin == 96, "live layer: the queued layer starts at the boundary");
}

void testCancelQueued() {
  Rig r;
  r.s = makeEmptySong();
  r.s.tempo = 120;
  const ObjectId ch = addChannel(r.s);
  const ObjectId p1 = addPattern(r.s, ch, "One");
  const ObjectId p2 = addPattern(r.s, ch, "Two");
  r.start();
  r.eng.launchLiveLayer(p1, ch);
  r.run(50);
  r.eng.launchLiveLayer(p2, ch);
  r.run(60);
  r.eng.cancelLiveLayer(ch);
  r.run(70);
  AudioEngine::LiveLayerView v = r.row(ch);
  expect(v.active == p1 && v.queued == kNoId, "live layer: a queued launch is cancelled");
  r.run(110);
  v = r.row(ch);
  expect(v.active == p1, "live layer: the playing layer goes on after the cancel");
}

void testParentContinuesExactLayer() {
  Rig r;
  r.s = makeEmptySong();
  r.s.tempo = 120;
  const ObjectId ch = addChannel(r.s);
  const ObjectId p1 = addPattern(r.s, ch, "One");
  (void)addPattern(r.s, ch, "Two");
  r.start();
  r.eng.launchLiveLayer(p1, ch);
  r.run(50);
  const AudioEngine::LiveLayerView before = r.row(ch);
  r.eng.launchLiveParent(p1);
  r.run(60);
  const AudioEngine::LiveLayerView after = r.row(ch);
  bool found = false;
  const AudioEngine::LiveParentView pv = r.parent(p1, &found);
  expect(found && pv.length == 96, "live layer: the parent run is shown");
  expect(after.active == p1 && after.queued == kNoId && after.origin == before.origin,
         "live layer: a parent launch keeps its exact layer playing, no restart");
}

void testParentReplacesDifferentLayer() {
  Rig r;
  r.s = makeEmptySong();
  r.s.tempo = 120;
  const ObjectId ch = addChannel(r.s);
  const ObjectId p1 = addPattern(r.s, ch, "One");
  const ObjectId p2 = addPattern(r.s, ch, "Two");
  r.start();
  r.eng.launchLiveLayer(p2, ch);
  r.run(50);
  expect(r.row(ch).active == p2, "live layer: another pattern's layer plays");
  r.eng.launchLiveParent(p1);
  r.run(60);
  expect(r.row(ch).active == p2 && r.row(ch).queued == p1, "live layer: the different layer is queued by the parent");
  r.run(110);
  const AudioEngine::LiveLayerView v = r.row(ch);
  expect(v.active == p1 && v.origin == 96 && v.queued == kNoId, "live layer: the parent's layer replaces it at the loop end");
}

void testFillRestores() {
  Rig r;
  r.s = makeEmptySong();
  r.s.tempo = 120;
  const ObjectId ch = addChannel(r.s);
  const ObjectId p1 = addPattern(r.s, ch, "One");
  const ObjectId p2 = addPattern(r.s, ch, "Two");
  r.s.liveLayers[ch].style = LiveLayerStyle::Fill;
  r.start();
  r.eng.launchLiveLayer(p1, ch);
  r.run(50);
  r.eng.launchLiveLayer(p2, ch);
  r.run(110);
  AudioEngine::LiveLayerView v = r.row(ch);
  expect(v.active == p2 && v.fill && v.previous == p1 && v.origin == 96, "live layer: Fill plays once, the old loop kept");
  r.run(200);
  v = r.row(ch);
  expect(v.active == p1 && !v.fill && v.previous == kNoId && v.origin == 0, "live layer: Fill restores the loop in its phase");
}

void testDifferentLoopLengths() {
  Rig r;
  r.s = makeEmptySong();
  r.s.tempo = 120;
  const ObjectId ch1 = addChannel(r.s, "short"), ch2 = addChannel(r.s, "long");
  Pattern p;
  p.id = r.s.allocateId();
  p.name = "Mixed";
  p.bars = 1;
  p.stepsPerBar = 16;
  p.meterNum = 1;
  p.meterDen = 4;
  p.notes[ch1] = {Note(0, 12, 60, 100)};
  p.notes[ch2] = {Note(0, 24, 64, 100)};
  p.stepLoop[ch1] = 1;  // one step of its own meter
  r.s.patterns.push_back(p);
  r.start();
  r.eng.launchLiveParent(p.id);
  r.run(10);
  const AudioEngine::LiveLayerView a = r.row(ch1), b = r.row(ch2);
  const Tick shortLen = r.s.ticksPerStep(r.s.patterns.back());
  expect(a.active == p.id && b.active == p.id && a.length == shortLen && b.length == 96,
         "live layer: each row keeps its own loop length");
  expect(a.origin == 0 && b.origin == 0, "live layer: the same origin keeps different loops in phase");
}

void testReverseView() {
  NoteEv a;
  a.on = 0, a.off = 10, a.pitch = 60;
  NoteEv b;
  b.on = 40, b.off = 50, b.pitch = 64;
  std::vector<NoteEv> rev = reversedLayerEvents({a, b}, 96);
  expect(rev.size() == 2 && rev[0].on == 46 && rev[1].on == 86, "reverse: the note order is mirrored in the loop");
  expect(rev[0].off - rev[0].on == 10 && rev[1].off - rev[1].on == 10, "reverse: note lengths are kept");
  NoteEv late;
  late.on = 90, late.off = 120;
  rev = reversedLayerEvents({late}, 96);
  expect(rev.size() == 1 && rev[0].on == 0 && rev[0].off == 6, "reverse: a note past the loop end is clamped to it");
}

void testSubdivisionRepeats() {
  auto count = [](int subdiv) {
    Rig r;
    r.s = makeEmptySong();
    r.s.tempo = 120;
    const ObjectId ch = addChannel(r.s);
    Pattern p;
    p.id = r.s.allocateId();
    p.bars = 1;
    p.stepsPerBar = 16;
    p.meterNum = 1;
    p.meterDen = 4;
    p.notes[ch] = {Note(0, 10, 60, 100)};
    r.s.patterns.push_back(p);
    r.s.liveLayers[ch].fx.subdiv = subdiv;
    r.start();
    r.eng.launchLiveLayer(p.id, ch);
    r.run(95);
    return r.eng.liveLayerNoteCount();
  };
  const uint64_t once = count(1), four = count(4);
  expect(once == 1, "subdivision: the loop's note plays once a pass");
  expect(four == 4, "subdivision: 4x repeats the first quarter four times a pass");
}

void testStopAndRestart() {
  Rig r;
  r.s = makeEmptySong();
  r.s.tempo = 120;
  const ObjectId ch = addChannel(r.s);
  const ObjectId p1 = addPattern(r.s, ch, "One");
  r.start();
  r.eng.launchLiveLayer(p1, ch);
  r.run(50);
  r.eng.stopLiveLayer(ch);
  r.run(60);
  AudioEngine::LiveLayerView v = r.row(ch);
  expect(v.active == p1 && v.stopping, "live layer: a stop waits for the loop end");
  r.run(110);
  v = r.row(ch);
  expect(v.active == kNoId && !v.stopping, "live layer: the row stops at the boundary");
  r.eng.launchLiveLayer(p1, ch);
  r.run(200);
  v = r.row(ch);
  expect(v.active == p1, "live layer: it starts again after a stop");
}

void testFirstNoteFromStart() {
  Rig r;
  r.s = makeEmptySong();
  r.s.tempo = 120;
  const ObjectId ch = addChannel(r.s);
  const ObjectId p = addPattern(r.s, ch, "One");
  r.s.liveLayers[ch].quant = LaunchGrid::Now;
  r.start();
  r.run(10);
  r.eng.launchLiveLayer(p, ch);
  r.run(20);
  expect(r.eng.liveLayerNoteCount() == 1, "live layer: a launch in the middle of a block still plays its first note");
}

void testClipLengthAligns() {
  Rig r;
  r.s = makeEmptySong();
  r.s.tempo = 120;
  const ObjectId ch = addChannel(r.s);
  const ObjectId p = addPattern(r.s, ch, "One");
  r.start();
  r.run(10);
  r.eng.launchLiveLayer(p, ch);
  r.run(20);
  const AudioEngine::LiveLayerView v = r.row(ch);
  expect(v.active == kNoId && v.queued == p && v.queuedAt == 96,
         "live layer: an idle launch waits for the next line of its length");
  r.run(100);
  expect(r.eng.liveLayerNoteCount() >= 1, "live layer: and then it plays from its start");
}

}  // namespace

int main() {
  test::hermeticTestEnv("live_layers_engine");
  testQueueAndSwitch();
  testCancelQueued();
  testParentContinuesExactLayer();
  testParentReplacesDifferentLayer();
  testFillRestores();
  testDifferentLoopLengths();
  testReverseView();
  testSubdivisionRepeats();
  testStopAndRestart();
  testFirstNoteFromStart();
  testClipLengthAligns();
  return finish();
}
