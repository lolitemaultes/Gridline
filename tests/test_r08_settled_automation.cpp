// Gridline - R08-01: one short automation lane must not make a bounce several times slower.
// The engine renders on a 64-frame control grid while links or automation could change a value;
// where every lane holds its value it renders long blocks, with the same output.
//   - AutomationLane::constantBetween: before the first point, after the last, past a clip's end,
//     before the first clip; false across a ramp, a point, an instance start or a looping clip.
//   - A stretch between points of one value, and a Hold up to its point, hold too.
//   - The same song renders the same with long blocks after the lane's last point as with control
//     blocks to the end (forced by a second, looping lane that keeps the master's separation where it is).
//   - Render time with one two-point lane stays within 1.5 times the time without it, or (on a
//     loaded computer) within half the extra time of control blocks everywhere.
//   - K-317: lanes that move only strip gains (mixer / channel volume and pan) render in long blocks
//     while they move, ramping through each control block's gains: a fast bus volume lane, a fast
//     bus pan lane under the Stage pan law (cross gains) and a fast channel pan lane render the same
//     as in 64-frame blocks, and a fast bus lane costs little over the song without it.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Automation.h"
#include "core/Params.h"
#include "core/Project.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"
#include "engine/Render.h"

using namespace gl;

namespace {
void expect(bool ok, const std::string& name) { expect(ok, name.c_str()); }

void addLane(Song& s, ChannelParam param, std::vector<AutoPoint> pts, Tick length, Tick loop) {
  AutomationClip a;
  a.id = s.allocateId();
  a.owner = s.channels.front().id;
  a.index = static_cast<uint32_t>(param);
  a.points = std::move(pts);
  a.loop = loop;
  s.automations.push_back(a);
  Clip c;
  c.id = s.allocateId(), c.kind = ClipKind::Automation, c.source = a.id, c.start = 0, c.length = length, c.track = 0;
  c.loop = loop > 0;
  s.playlist.push_back(c);
}

void addLaneTo(Song& s, ObjectId owner, uint32_t index, std::vector<AutoPoint> pts, Tick length, Tick loop) {
  AutomationClip a;
  a.id = s.allocateId();
  a.owner = owner;
  a.index = index;
  a.points = std::move(pts);
  a.loop = loop;
  s.automations.push_back(a);
  Clip c;
  c.id = s.allocateId(), c.kind = ClipKind::Automation, c.source = a.id, c.start = 0, c.length = length, c.track = 0;
  c.loop = loop > 0;
  s.playlist.push_back(c);
}

// A looping lane that holds the master's stereo separation at its centre (no change to the sound):
// not a strip gain, so the whole song renders in 64-frame control blocks.
void forceControlBlocks(Song& s) {
  addLaneTo(s, s.masterId(), static_cast<uint32_t>(MixerParam::StereoSep), {{0, 0.5f}, {48, 0.5f}}, std::max<Tick>(s.lengthTicks(), 768), 96);
}

// A point every `step` ticks, alternating between two values, over the song.
std::vector<AutoPoint> fastPoints(Tick length, Tick step) {
  std::vector<AutoPoint> v;
  for (Tick t = 0; t <= length; t += step) {
    v.push_back({t, (t / step) % 2 ? 0.3f : 0.9f});
  }
  return v;
}

bool sameAudio(const AudioBuffer& a, const AudioBuffer& b) {
  bool same = a.frames == b.frames && a.frames > 0;
  for (size_t i = 0; same && i < a.frames; ++i) {
    same = a.at(0, i) == b.at(0, i) && a.at(1, i) == b.at(1, i);
  }
  return same;
}

// K-326: timed renders take turns (each render once per turn): at least kMinTurns, at most kMaxTurns.
constexpr int kMinTurns = 3, kMaxTurns = 8;

double renderMs(const Song& s, const RenderOptions& o, AudioBuffer* out) {
  const auto t0 = std::chrono::steady_clock::now();
  AudioBuffer b = renderSong(s, o);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  if (out) *out = std::move(b);
  return ms;
}

// Engine blocks to play three seconds in buffers of `host` frames.
uint64_t songBlocks(const Song& s, int host) {
  ProgramBuilder b;
  b.setSampleRate(48000);
  AudioEngine e(48000);
  e.setThreads(1);
  e.setProgram(b.build(s));
  e.setMode(PlayMode::Song);
  e.setLooping(false);
  e.play();
  std::vector<float> L(static_cast<size_t>(host)), R(static_cast<size_t>(host));
  for (int i = 0; i < 48000 * 3; i += host) e.process(L.data(), R.data(), host);
  return e.serialBlocks() + e.parallelBlocks();
}
}  // namespace

int main() {
  // ---- constantBetween
  {
    Song s = makeEmptySong();
    AutomationClip a;
    a.id = s.allocateId();
    a.owner = s.masterId();
    a.index = static_cast<uint32_t>(MixerParam::Volume);
    a.points = {{96, 0.2f}, {384, 0.8f}};
    s.automations.push_back(a);
    Clip c;
    c.id = s.allocateId(), c.kind = ClipKind::Automation, c.source = a.id, c.start = 192, c.length = 768;
    s.playlist = {c};
    const auto lanes = automationLanes(s);
    expect(lanes.size() == 1, "one lane");
    const AutomationLane& L = lanes[0];
    expect(L.constantBetween(0, 191) && !L.constantBetween(0, 192), "before the first clip: its start value (to its start, not including it)");
    expect(L.constantBetween(192, 288), "before the first point");
    expect(!L.constantBetween(250, 300), "across the first point");
    expect(!L.constantBetween(300, 400), "along a ramp");
    expect(L.constantBetween(576, 900) && L.constantBetween(960, 5000), "after the last point and past the clip's end");
    expect(L.constantBetween(900, 576), "either order");
    {  // K-684: all points on one tick: the first one's value up to there, the last one's after it
      Song j = s;
      j.automations[0].points = {{96, 0.2f}, {96, 0.8f}};
      const AutomationLane J = automationLanes(j)[0];
      expect(J.valueAt(288) != J.valueAt(289), "a jump on one tick");
      expect(!J.constantBetween(288, 300) && !J.constantBetween(280, 288.5), "across a jump on one tick");
      expect(J.constantBetween(200, 288) && J.constantBetween(288.5, 400), "up to the jump and after it");
    }
    s.automations[0].loop = 384;
    s.playlist[0].loop = true;
    expect(!automationLanes(s)[0].constantBetween(700, 900), "a looping clip is never treated as held");
    Clip c2 = c;
    c2.id = s.allocateId(), c2.start = 2000;
    s.automations[0].loop = 0;
    s.playlist = {c, c2};
    expect(!automationLanes(s)[0].constantBetween(1500, 2100), "a range that meets the next clip's start");
  }

  // ---- constantBetween: flat stretches between points
  for (const bool fl : {true, false}) {
    const std::string kind = fl ? " (FL curves)" : " (earlier curves)";
    Song s = makeEmptySong();
    AutomationClip a;
    a.id = s.allocateId();
    a.owner = s.masterId();
    a.index = static_cast<uint32_t>(MixerParam::Volume);
    a.flCurves = fl;
    a.points = {{0, 0.2f}, {100, 0.6f}, {200, 0.6f}, {300, 0.6f}, {400, 0.9f}, {500, 0.3f}};
    a.points[2].shape = AutoShape::Wave;
    a.points[5].shape = AutoShape::Hold;
    s.automations.push_back(a);
    Clip c;
    c.id = s.allocateId(), c.kind = ClipKind::Automation, c.source = a.id, c.start = 0, c.length = 768;
    s.playlist = {c};
    const auto lanes = automationLanes(s);
    const AutomationLane& L = lanes[0];
    expect(L.constantBetween(110, 190) && L.constantBetween(100, 300), "between points of one value, both ends included" + kind);
    expect(!L.constantBetween(99, 150) && !L.constantBetween(250, 301), "not into the ramps around them" + kind);
    expect(L.constantBetween(400, 499) && !L.constantBetween(400, 500), "a Hold up to its point, not including it" + kind);
    bool right = true;
    for (int from = 0; from < 520; from += 7) {
      for (int to = from; to < 520; to += 13) {
        if (!L.constantBetween(from, to)) continue;
        for (int t = from; t <= to; ++t) right = right && L.valueAt(t) == L.valueAt(from);
      }
    }
    expect(right, "every range it calls constant has one value" + kind);
  }

  // ---- render: same output, no large slowdown
  Song base;
  std::string err;
  if (!loadProject("tests/fixtures/test_song.gridline.json", base, &err) || base.channels.empty()) {
    expect(false, "fixture song: " + err);
    return finish();
  }
  RenderOptions o;
  o.threads = 4;
  Song early = base;
  addLane(early, ChannelParam::Volume, {{0, 0.64f}, {699, 0.75f}}, 768, 0);
  Song held = early;
  forceControlBlocks(held);
  expect(held.lengthTicks() == early.lengthTicks(), "the looping lane does not lengthen the song");
  // The three renders take turns, best of each: a loaded computer slows all three alike. (With
  // other programs running, every 64-frame block of the mixer threads waits longer for its turn;
  // the lane's own control-block stretch then costs more, but no more than its share of the
  // song rendered all in control blocks, which `held` measures under the same load.)
  // K-326: each render's fastest time over at least three and up to eight turns, stopping once the
  // bound holds (a busy or shared machine only ever adds time; a real regression stays over it).
  // Unloaded, the lane costs at most half again the time without it. Loaded, the extra time is at
  // most half the extra of rendering the whole song in control blocks (the lane's points cover
  // 768 ticks of it): long blocks after the lane's last point are still in use.
  AudioBuffer a, b, n;
  double tNone = 1e18, tLane = 1e18, tHeld = 1e18;
  auto laneOk = [&] { return tLane <= tNone * 1.5 + 5.0 || tLane - tNone <= 0.5 * (tHeld - tNone); };
  for (int k = 0; k < kMaxTurns && (k < kMinTurns || !laneOk()); ++k) {
    tNone = std::min(tNone, renderMs(base, o, k == 0 ? &n : nullptr));
    tLane = std::min(tLane, renderMs(early, o, k == 0 ? &a : nullptr));
    tHeld = std::min(tHeld, renderMs(held, o, k == 0 ? &b : nullptr));
  }
  bool same = a.frames == b.frames && a.frames > 0;
  for (size_t i = 0; same && i < a.frames; ++i) same = a.at(0, i) == b.at(0, i) && a.at(1, i) == b.at(1, i);
  expect(same, "a lane that holds its value renders the same in long blocks as in control blocks");
  bool differs = false;
  for (size_t i = 0; !differs && i < std::min(a.frames, n.frames); ++i) differs = a.at(0, i) != n.at(0, i);
  expect(differs, "the lane is heard (the render differs from the song without it)");
  std::printf("render ms: none %.1f, one lane %.1f, all in control blocks %.1f\n", tNone, tLane, tHeld);
  expect(laneOk(),
         "one two-point lane costs at most half again the time without it (or, on a loaded computer, half the cost of control blocks everywhere)");

  // ---- a lane with a flat stretch between ramps
  {
    Song flat = base;
    addLaneTo(flat, flat.masterId(), static_cast<uint32_t>(MixerParam::StereoSep), {{0, 0.3f}, {96, 0.7f}, {600, 0.7f}, {696, 0.4f}}, 768, 0);
    Song flatGrid = flat;
    addLane(flatGrid, ChannelParam::Mute, {{0, 0.0f}, {48, 0.0f}}, std::max<Tick>(base.lengthTicks(), 768), 96);
    AudioBuffer x, y;
    renderMs(flat, o, &x);
    renderMs(flatGrid, o, &y);
    expect(sameAudio(x, y), "a flat stretch between ramps renders the same in long blocks as in control blocks");
    expect(songBlocks(flat, 1024) * 2 < songBlocks(flatGrid, 1024), "and in far fewer blocks");
  }

  // ---- K-317: strip gain lanes that move render in long blocks, the same as in control blocks
  {
    const Tick len = base.lengthTicks();
    const ObjectId bus = base.channels.front().mixerTrack;
    expect(bus != kNoId && bus != base.masterId(), "the fixture's first channel plays through an insert");
    Song fast = base;
    addLaneTo(fast, bus, static_cast<uint32_t>(MixerParam::Volume), fastPoints(len, 24), len, 0);
    Song fastGrid = fast;
    forceControlBlocks(fastGrid);
    Song stage = base;
    stage.panLaw = PanLaw::Stage;
    addLaneTo(stage, bus, static_cast<uint32_t>(MixerParam::Pan), fastPoints(len, 12), len, 0);
    addLaneTo(stage, base.channels.front().id, static_cast<uint32_t>(ChannelParam::Pan), fastPoints(len, 36), len, 0);
    Song stageGrid = stage;
    forceControlBlocks(stageGrid);
    AudioBuffer f, fg, st, sg;
    double tFast = 1e18, tGrid = 1e18, tBase = 1e18;
    auto fastOk = [&] { return tFast <= tBase * 1.25 + 5.0 || tFast - tBase <= 0.25 * (tGrid - tBase); };
    for (int k = 0; k < kMaxTurns && (k < kMinTurns || !fastOk()); ++k) {  // (K-326: as above)
      tBase = std::min(tBase, renderMs(base, o, nullptr));
      tFast = std::min(tFast, renderMs(fast, o, k == 0 ? &f : nullptr));
      tGrid = std::min(tGrid, renderMs(fastGrid, o, k == 0 ? &fg : nullptr));
    }
    renderMs(stage, o, &st);
    renderMs(stageGrid, o, &sg);
    expect(sameAudio(f, fg), "a fast bus volume lane renders the same in long blocks as in control blocks");
    expect(sameAudio(st, sg), "fast bus and channel pan lanes (Stage pan law) render the same in long blocks as in control blocks");
    bool heard = false;
    for (size_t i = 0; !heard && i < std::min(f.frames, n.frames); ++i) {
      heard = f.at(0, i) != n.at(0, i);
    }
    expect(heard, "the fast bus lane is heard");
    std::printf("render ms: none %.1f, fast bus lane %.1f, the same in control blocks %.1f\n", tBase, tFast, tGrid);
    expect(fastOk(),
           "a fast bus lane costs at most a quarter again the time without it (or, loaded, a quarter of the cost of control blocks)");
  }
  return finish();
}
