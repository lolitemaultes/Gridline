// Gridline - K-100: the Pads view's performance model (core/Perform.h): the crossfader (curves, the
// song parameter, project round trip, the engine's gain stage), the song-wide performance macros
// (parameters, links through core/Macros.h, the engine reading them), loop layers (add, mute, solo,
// gain, undo newest, clear, the 16-layer limit, Merge into the clip's pattern, undo of each as one
// step, the engine playing a layer's notes with the clip), "Make a clip grid from this song", old
// projects saving byte for byte as before, and no allocation on the audio thread while layered clips
// and the crossfader play.
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <new>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/Document.h"
#include "core/Macros.h"
#include "core/Params.h"
#include "core/Perform.h"
#include "core/Project.h"
#include "core/TrackModes.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"

// ---- allocation counter (the audio thread must not allocate) ----
namespace {
thread_local bool gCount = false;
std::atomic<long> gAllocs{0};
}  // namespace
void* operator new(std::size_t n) {
  if (gCount) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (gCount) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "../AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;

namespace {

constexpr double kSr = 48000.0;
constexpr int kBlock = 256;

// A song with a clip grid: track 0 plays a kick channel (on mixer track 1) whose clip sits in scene 1.
struct GridSong {
  Document d{makeEmptySong()};
  ObjectId ch = kNoId, pat = kNoId, clip = kNoId, mixer = kNoId;
  GridSong() {
    ch = d.addChannel("Kick", "gl.kick");
    mixer = d.song().mixer[1].id;
    d.routeChannel(ch, mixer);
    pat = d.song().patterns.front().id;
    d.addNote(pat, ch, Note{0, 48, 60, 100});
    const Tick bar = d.song().barTicks();
    d.editSong("grid", [&](Song& s) {
      trackmodes::makeInstrumentTrack(s, 0, ch);
      Clip c;
      c.id = s.allocateId();
      c.pattern = pat;
      c.track = 0;
      c.start = 0;
      c.length = bar;
      s.playlist.push_back(c);
      clip = c.id;
      s.live.areaEnd = trackmodes::sceneTicksOf(s);
    });
  }
};

float peak(const std::vector<float>& v, size_t from = 0) {
  float p = 0;
  for (size_t i = from; i < v.size(); ++i) p = std::max(p, std::fabs(v[i]));
  return p;
}

// Plays `frames` and returns the left channel; counts allocations inside process().
std::vector<float> run(AudioEngine& e, int frames, long* allocs) {
  std::vector<float> out;
  out.reserve(static_cast<size_t>(frames) + kBlock);
  std::vector<float> l(kBlock), r(kBlock);
  for (int f = 0; f < frames; f += kBlock) {
    gAllocs = 0;
    gCount = true;
    e.process(l.data(), r.data(), kBlock);
    gCount = false;
    if (allocs) *allocs += gAllocs.load();
    out.insert(out.end(), l.begin(), l.end());
  }
  return out;
}

void testCrossfaderCurves() {
  using perform::xfadeGain;
  expect(xfadeGain(0.3f, 0, 0) == 1.0f, "a track with no side is never faded");
  expect(std::fabs(xfadeGain(0.0f, 0, 1) - 1.0f) < 1e-6f && xfadeGain(0.0f, 0, 2) < 1e-6f, "all the way left: A full, B silent");
  expect(std::fabs(xfadeGain(1.0f, 0, 2) - 1.0f) < 1e-6f && xfadeGain(1.0f, 0, 1) < 1e-6f, "all the way right: B full, A silent");
  const float m = xfadeGain(0.5f, 0, 1);
  expect(std::fabs(m * m + xfadeGain(0.5f, 0, 2) * xfadeGain(0.5f, 0, 2) - 1.0f) < 1e-4f, "smooth: equal power in the middle");
  expect(xfadeGain(0.5f, 1, 1) == 1.0f && xfadeGain(0.5f, 1, 2) == 1.0f && xfadeGain(0.98f, 1, 1) < 1.0f, "sharp cut: both full until the far end");
  expect(std::fabs(xfadeGain(0.25f, 2, 1) - 0.75f) < 1e-6f, "linear: straight");
  expect(xfadeGain(-3.0f, 0, 1) == 1.0f && xfadeGain(7.0f, 2, 2) == 1.0f, "positions out of range are clamped");
}

void testParamsAndProject() {
  Song empty = makeEmptySong();
  const std::string t0 = projectToText(empty);
  expect(t0.find("\"perform\"") == std::string::npos && t0.find("\"layers\"") == std::string::npos && t0.find("\"xfade\"") == std::string::npos,
         "a project without performance data writes none of it");
  Song back;
  std::string err;
  expect(loadProjectText(t0, "x.gridline", back, &err) && projectToText(back) == t0, "and loads and saves byte for byte as before");

  GridSong g;
  Document& d = g.d;
  auto desc = describeParam(d.song(), perform::xfadeParam());
  expect(desc && desc->min == 0 && desc->max == 1 && desc->def == 0.5, "the crossfader is a song parameter 0..1 (default the middle)");
  expect(paramDisplayName(d.song(), perform::xfadeParam()) == "Pads › Crossfader", "its name in lists");
  const size_t u0 = d.history().position();
  d.setParam(perform::xfadeParam(), 0.2, true);
  d.setParam(perform::xfadeParam(), 0.1, true);
  d.endGesture();
  expect(std::fabs(d.song().perform.xfade - 0.1f) < 1e-6f && d.history().position() == u0 + 1, "a crossfader drag is one undo step");
  expect(perform::setTrackSide(d, 0, 2) && d.song().tracks[0].xfade == 2 && d.history().position() == u0 + 2, "a track's side is one step");
  expect(!perform::setTrackSide(d, 0, 2), "setting the same side changes nothing");
  expect(perform::setXfadeCurve(d, 2) && d.song().perform.xfadeCurve == 2, "the curve is song data");
  d.setParam(perform::macroParam(3), 0.75, false);
  expect(perform::renameMacro(d, 3, "Filter sweep") && perform::macroName(d.song(), 3) == "Filter sweep", "a macro is named");
  expect(perform::macroName(d.song(), 1) == "Macro 2", "an unnamed macro is numbered");
  auto md = describeParam(d.song(), perform::macroParam(3));
  expect(md && md->name == "Filter sweep", "a performance macro is a song parameter with its name");
  // A macro drives a knob through the macro links (one step), and a loop is refused.
  const ParamId vol = channelParam(g.ch, ChannelParam::Volume);
  const size_t u1 = d.history().position();
  expect(macro::link(d, vol, kSongId, 3) && d.history().position() == u1 + 1, "linking a knob to a performance macro is one step");
  ObjectId owner = kNoId;
  int k = -1;
  expect(macro::linkedMacro(d.song(), vol, &owner, &k) && owner == kSongId && k == 3, "the knob reports the performance macro");
  expect(perform::macroLinks(d.song(), 3).size() == 1, "the macro lists its link");
  expect(!macro::link(d, perform::macroParam(3), kSongId, 3), "a macro cannot drive itself");
  bool listed = false;
  for (const ParamId& p : listParams(d.song())) listed = listed || p == perform::macroParam(3);
  expect(listed, "an assigned macro shows in the automation list");

  const std::string text = projectToText(d.song());
  Song r;
  expect(loadProjectText(text, "x.gridline", r, &err), "a project with performance data loads");
  expect(r.perform == d.song().perform && r.tracks[0].xfade == 2 && r.modLinks == d.song().modLinks, "the crossfader, its sides and the macros come back");
  expect(projectToText(r) == text, "and save byte for byte");
}

void testLayers() {
  GridSong g;
  Document& d = g.d;
  std::map<ObjectId, std::vector<Note>> pass;
  pass[g.ch] = {Note{96, 24, 62, 90}, Note{192, 24, 64, 90}};
  const size_t u0 = d.history().position();
  const size_t pats0 = d.song().patterns.size();
  expect(perform::addMidiLayer(d, g.clip, pass), "a MIDI pass becomes a layer");
  const Clip* c = d.song().clip(g.clip);
  expect(c && c->layers.size() == 1 && c->layers[0].pass == 1 && d.song().patterns.size() == pats0 + 1, "with a pattern of its own");
  expect(d.history().position() == u0 + 1, "a recorded pass is one undo step");
  expect(!perform::addMidiLayer(d, g.clip, {}), "an empty pass makes no layer");
  perform::addMidiLayer(d, g.clip, {{g.ch, {Note{288, 24, 67, 80}}}});
  c = d.song().clip(g.clip);
  expect(c->layers.size() == 2 && c->layers[1].pass == 2, "passes are numbered");
  expect(perform::setLayerMuted(d, g.clip, 0, true) && !perform::layerAudible(*d.song().clip(g.clip), 0), "mute a layer");
  expect(perform::setLayerSolo(d, g.clip, 1, true) && perform::audibleLayers(*d.song().clip(g.clip)) == 1, "solo a layer");
  perform::setLayerSolo(d, g.clip, 1, false);
  const size_t u1 = d.history().position();
  perform::setLayerGain(d, g.clip, 1, 0.5f);
  perform::setLayerGain(d, g.clip, 1, 0.4f);
  d.endGesture();
  expect(std::fabs(d.song().clip(g.clip)->layers[1].gain - 0.4f) < 1e-6f && d.history().position() == u1 + 1, "a gain drag is one step");

  // The engine plays the clip's own notes and the audible layers' with it.
  {
    ProgramBuilder b;
    b.setSampleRate(kSr);
    auto prog = b.build(d.song());
    const int li = prog->liveClipIndex(g.clip);
    expect(li >= 0 && prog->liveClips[static_cast<size_t>(li)].notes.size() == 2 && prog->liveClips[static_cast<size_t>(li)].layers == 2,
           "the compiled clip holds its own note and the unmuted layer's");
  }

  // Undo layer takes the newest away (and its pattern), as one step; undo brings it back.
  const size_t u2 = d.history().position();
  expect(perform::undoLayer(d, g.clip) && d.song().clip(g.clip)->layers.size() == 1 && d.history().position() == u2 + 1, "Undo layer: one step");
  d.undo();
  expect(d.song().clip(g.clip)->layers.size() == 2, "undoing it brings the layer back");

  // Merge: the audible layers join the pattern (the muted one is left out), as one step.
  const size_t notes0 = d.song().pattern(g.pat)->notes.at(g.ch).size();
  const size_t u3 = d.history().position();
  expect(perform::mergeMidi(d, g.clip), "Merge layers");
  c = d.song().clip(g.clip);
  expect(c->layers.empty() && d.song().pattern(c->pattern)->notes.at(g.ch).size() == notes0 + 1 && d.history().position() == u3 + 1,
         "the audible layer's notes are in the clip's pattern, the layers gone, in one step");
  expect(d.song().patterns.size() == pats0, "the layer patterns are gone");
  d.undo();
  expect(d.song().clip(g.clip)->layers.size() == 2, "undo brings the layers back");

  // The limit: 16 layers, then "Merge layers" first.
  for (int i = 0; i < 20; ++i) perform::addMidiLayer(d, g.clip, {{g.ch, {Note{static_cast<Tick>(i * 12), 12, 70, 90}}}});
  expect(static_cast<int>(d.song().clip(g.clip)->layers.size()) == kMaxClipLayers, "at most 16 layers a clip");
  expect(perform::clearLayers(d, g.clip) && d.song().clip(g.clip)->layers.empty() && d.song().patterns.size() == pats0, "Clear removes them all");

  // A pattern another clip plays is copied before a merge, so that clip sounds as before.
  d.editSong("second", [&](Song& s) {
    Clip x = *s.clip(g.clip);
    x.id = s.allocateId();
    x.start = trackmodes::sceneTicksOf(s) * 2;
    x.layers.clear();
    s.playlist.push_back(x);
  });
  perform::addMidiLayer(d, g.clip, pass);
  perform::mergeMidi(d, g.clip);
  expect(d.song().clip(g.clip)->pattern != g.pat && d.song().pattern(g.pat)->notes.at(g.ch).size() == 1, "a shared pattern is copied for the merge");

  // Project round trip with layers.
  perform::addMidiLayer(d, g.clip, pass);
  perform::setLayerGain(d, g.clip, 0, 1.5f);
  std::string err;
  Song r;
  const std::string text = projectToText(d.song());
  expect(loadProjectText(text, "x.gridline", r, &err) && r.clip(g.clip) && r.clip(g.clip)->layers == d.song().clip(g.clip)->layers,
         "layers are saved and loaded");
}

void testMakeGrid() {
  Document d(makeEmptySong());
  expect(perform::makeClipGrid(d) == 4 && d.song().live.areaEnd == trackmodes::sceneTicksOf(d.song()) * 4, "an empty song gets an empty grid of four scenes");
  Document e(makeEmptySong());
  const ObjectId ch = e.addChannel("Kick", "gl.kick");
  const ObjectId pat = e.song().patterns.front().id;
  e.addNote(pat, ch, Note{0, 48, 60, 100});
  e.editSong("song", [&](Song& s) {
    for (int i = 0; i < 3; ++i) {
      Clip c;
      c.id = s.allocateId();
      c.pattern = pat;
      c.track = 0;
      c.start = s.barTicks() * 4 * i;
      s.playlist.push_back(c);
    }
  });
  const size_t u = e.history().position();
  expect(perform::makeClipGrid(e) >= 1 && e.song().live.areaEnd > 0 && e.history().position() == u + 1, "a song's clips become the grid in one step");
}

void testEngine() {
  GridSong g;
  Document& d = g.d;
  perform::addMidiLayer(d, g.clip, {{g.ch, {Note{192, 24, 64, 100}}}});
  perform::setTrackSide(d, 0, 1);  // A
  d.setParam(perform::macroParam(0), 0.0, false);
  macro::link(d, channelParam(g.ch, ChannelParam::Pan), kSongId, 0);
  ProgramBuilder b;
  b.setSampleRate(kSr);
  AudioEngine e(kSr);
  e.setSessionOverArrangement(true);
  e.setProgram(b.build(d.song()));
  {
    auto p = e.program();
    expect(p->xfadeUsed && p->mixer[1].xfSide == 1, "the track's mixer track takes the crossfader side");
  }
  e.setMode(PlayMode::Song);
  e.play();
  long allocs = 0;
  run(e, kBlock * 8, &allocs);
  e.launchClip(g.clip);
  const int bar = static_cast<int>(kSr * 60.0 / d.song().tempo * 4);
  std::vector<float> out = run(e, bar * 3, &allocs);
  expect(e.liveActive(0) == g.clip, "the clip plays");
  expect(peak(out) > 0.01f, "the clip and its layer sound with the crossfader on A's side");
  expect(allocs == 0, "no allocation on the audio thread while a layered clip and the crossfader play");
  // The crossfader all the way to B silences side A (a new program, as an edit makes it).
  d.setParam(perform::xfadeParam(), 1.0, false);
  e.setProgram(b.build(d.song()));
  run(e, kBlock * 16, nullptr);
  out = run(e, bar * 2, &allocs);
  expect(peak(out) < 1e-4f, "with the crossfader on B, side A is silent");
  d.setParam(perform::xfadeParam(), 0.0, false);
  e.setProgram(b.build(d.song()));
  run(e, kBlock * 16, nullptr);
  out = run(e, bar * 2, &allocs);
  expect(peak(out) > 0.01f, "back on A it sounds again");
  // The performance macro moves its linked knob on the audio thread.
  d.setParam(perform::macroParam(0), 1.0, false);
  e.setProgram(b.build(d.song()));
  run(e, kBlock * 8, &allocs);
  const ModLink* ml = findModLink(d.song(), g.ch, static_cast<uint32_t>(ChannelParam::Pan));
  auto pd = describeParam(d.song(), channelParam(g.ch, ChannelParam::Pan));
  const int ci = d.song().channelIndex(g.ch);
  expect(ml && pd && ci >= 0 && std::fabs(e.program()->channels[static_cast<size_t>(ci)].modPan - static_cast<float>(pd->fromNormalized(ml->max))) < 1e-3f,
         "a performance macro drives its linked knob in the engine");
  expect(allocs == 0, "still no allocation on the audio thread");
}

}  // namespace

int main() {
  testCrossfaderCurves();
  testParamsAndProject();
  testLayers();
  testMakeGrid();
  testEngine();
  return finish();
}
