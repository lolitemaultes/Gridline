// Gridline — K-505 (GitHub #49): a Kerf loop sent to Seltmann.
//   1. The model: one Seltmann region per Kerf region with the same start and end, the grid at
//      Kerf's tempo, the sequence playing every region once, in order, as long as the region
//      (whole steps when the regions fill them, own lengths when they do not), the regions'
//      pitch / gain / reverse; it survives the text form.
//   2. Kerf's detected beats become the grid; with warp markers the regions and the beats are
//      where the warped loop plays them, mapped back to the file.
//   3. The project: one undo step adds a Seltmann channel right after Kerf on Kerf's mixer track
//      (or fills a Seltmann channel that is there); Kerf never changes; undo and redo.
//   4. Sound: the sent sequence, at the loop's own tempo, lasts exactly the loop.
//   5. Collaboration: the step reaches a collaborator, and one undo takes it back there too.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>
#include "../../src/core/Document.h"
#include "../../src/core/Project.h"
#include "../../src/core/SampleWarp.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/seltmann/seltmann.h"
#include "../Check.h"
#include "../collab/CollabSim.h"
#include "seltmann_synth.h"

using namespace gl;
namespace sm = gl::packs::seltmann;

namespace {

const Channel* chan(const Song& s, ObjectId id) {
  for (const Channel& c : s.channels)
    if (c.id == id) return &c;
  return nullptr;
}

double stepsBeats(const sm::Model& m) {
  double b = 0;
  for (int i = 0; i < static_cast<int>(m.pattern.steps.size()); ++i) b += sm::stepBeats(m.pattern, i);
  return b;
}

void testStraight() {
  seltsynth::LoopSpec sp;
  sp.bpm = 96;
  sp.bars = 2;
  const auto song = seltsynth::loop(sp);
  const Sample& s = *song.sample;
  const int64_t n = static_cast<int64_t>(s.frames());
  const double fpb = 60.0 * s.sampleRate / 96.0;
  // regions on the beats and half beats (a 2-bar loop, 8 beats): whole steps of a half beat
  sm::KerfLoop k;
  for (double b : {0.0, 1.0, 1.5, 2.0, 3.0, 4.0, 5.5, 6.0, 7.0}) k.cuts.push_back(static_cast<int64_t>(std::llround(b * fpb)));
  k.bpm = 96;
  k.pitch = {0, 2, 0, -3};
  k.gain = {0, 0, -6};
  k.reverse = {false, false, false, false, true};
  sm::Model m;
  expect(sm::modelFromKerf(s, k, m), "straight: a model");
  expect(m.slices.size() == k.cuts.size(), "straight: one region per Kerf region");
  bool same = true;
  for (size_t i = 0; i < m.slices.size(); ++i) {
    same = same && m.slices[i].start == k.cuts[i];
    same = same && m.slices[i].end == (i + 1 < k.cuts.size() ? k.cuts[i + 1] : n);
  }
  expect(same, "straight: every region starts and ends where Kerf's does");
  expect(m.regionStart == k.cuts.front() && m.regionEnd == n, "straight: the chopped part is the whole loop");
  expect(m.chop.mode == sm::ChopManual && m.analysed, "straight: cut by hand on a grid Seltmann keeps");
  expect(std::fabs(m.grid.bpm - 96) < 0.05, "straight: the grid is at Kerf's tempo");
  expect(std::fabs(sm::beatAt(m.grid, static_cast<double>(k.cuts[2])) - 1.5) < 1e-3, "straight: a region at beat 1.5 sits on beat 1.5");
  bool order = m.pattern.steps.size() == m.slices.size();
  for (size_t i = 0; order && i < m.pattern.steps.size(); ++i)
    order = sm::stepSlice(m.pattern, m.pattern.steps[i], static_cast<int>(m.slices.size())) == static_cast<int>(i);
  expect(order, "straight: the sequence plays every region once, in order");
  expect(std::fabs(m.pattern.unitBeats - 0.5) < 1e-9 && !m.pattern.ownLengths(), "straight: whole steps of half a beat");
  bool lens = true;
  for (int i = 0; i < static_cast<int>(m.slices.size()); ++i) {
    const auto& sl = m.slices[static_cast<size_t>(i)];
    const double rb = sm::beatAt(m.grid, static_cast<double>(sl.end)) - sm::beatAt(m.grid, static_cast<double>(sl.start));
    lens = lens && std::fabs(sm::stepBeats(m.pattern, i) - rb) < 0.02;
  }
  expect(lens, "straight: each step lasts its region");
  expect(std::fabs(sm::cycleBeats(m) - 8.0) < 0.02, "straight: the sequence lasts the loop (8 beats)");
  expect(m.slices[1].pitch == 2 && m.slices[3].pitch == -3 && m.slices[2].gain == -6 && m.slices[4].reverse && !m.slices[5].reverse,
         "straight: the regions' pitch, gain and reverse carry over");
  sm::Model back;
  expect(sm::modelFromText(sm::modelToText(m), back) && back.slices == m.slices && back.pattern == m.pattern &&
             std::fabs(back.grid.bpm - m.grid.bpm) < 1e-6 && back.analysed,
         "straight: the model survives its text form");

  // regions at the hits, off any grid: the steps keep the regions' own lengths
  sm::KerfLoop h;
  for (double b : {0.0, 0.93, 2.07, 3.41, 5.02, 6.66}) h.cuts.push_back(static_cast<int64_t>(std::llround(b * fpb)));
  h.bpm = 96;
  sm::Model mh;
  expect(sm::modelFromKerf(s, h, mh) && mh.slices.size() == h.cuts.size(), "hits: a model with every region");
  bool exact = true;
  for (int i = 0; i < static_cast<int>(mh.slices.size()); ++i) {
    const auto& sl = mh.slices[static_cast<size_t>(i)];
    const double rb = sm::beatAt(mh.grid, static_cast<double>(sl.end)) - sm::beatAt(mh.grid, static_cast<double>(sl.start));
    exact = exact && std::fabs(sm::stepBeats(mh.pattern, i) - rb) < 1e-4;
  }
  expect(mh.pattern.ownLengths() && exact, "hits: each step lasts exactly its region");
  expect(std::fabs(stepsBeats(mh) - 8.0) < 1e-3, "hits: the steps add up to the loop");
  // a region shorter than Seltmann can play joins the one before; a part of a loop (end) is kept
  sm::KerfLoop t;
  t.cuts = {0, 4, 22050, 44100};
  t.end = 66150;
  t.bpm = 96;
  sm::Model mt;
  expect(sm::modelFromKerf(s, t, mt) && mt.slices.size() == 3 && mt.slices[0].end == 22050 && mt.regionEnd == 66150,
         "short region joins the one before; Kerf's end is kept");
  sm::KerfLoop none;
  expect(!sm::modelFromKerf(s, none, mt), "no regions: nothing to send");
}

void testGridAndWarp() {
  seltsynth::LoopSpec sp;
  sp.bpm = 100;
  sp.bars = 2;
  const auto song = seltsynth::loop(sp);
  const Sample& s = *song.sample;
  const double rate = s.sampleRate;
  // Kerf's detected beats (beat-grid slicing): the grid is those beats
  auto an = std::make_shared<sm::Analysis>();
  for (int b = 0; b < 8; ++b) an->beats.push_back(1000.0 + b * 26460.0 + (b % 2) * 300.0);
  an->beatsPerBar = 4;
  an->bar1 = 0;
  sm::KerfLoop k;
  k.cuts = {1000, 27760, 53920};
  k.bpm = 100;
  k.beats = an;
  sm::Model m;
  expect(sm::modelFromKerf(s, k, m), "detected beats: a model");
  expect(m.grid.beats == an->beats && m.grid.beatsPerBar == 4 && m.grid.bar1 == 0, "detected beats: the grid is Kerf's beats");
  expect(m.slices[1].start == 27760, "detected beats: the regions stay where Kerf cut");

  // warp markers: the first second of the file plays in 0.8 s, the rest unchanged
  const double fileSec = static_cast<double>(s.frames()) / rate;
  sm::KerfLoop w;
  w.warp = {{1, 0.0, 0.0}, {2, 1.0, 0.8}, {3, fileSec, fileSec - 0.2}};
  w.bpm = 100;
  const double warpedLen = sampleWarpLength(w.warp, fileSec);
  expect(std::fabs(warpedLen - (fileSec - 0.2)) < 1e-6, "warp: the warped loop is 0.2 s shorter");
  // Kerf cuts the warped loop at 0.4 s, 0.8 s and 1.5 s of warped time
  for (double sec : {0.0, 0.4, 0.8, 1.5}) w.cuts.push_back(static_cast<int64_t>(std::llround(sec * rate)));
  sm::Model mw;
  expect(sm::modelFromKerf(s, w, mw) && mw.slices.size() == 4, "warp: a model");
  auto fileAt = [&](double warpedSec) { return static_cast<int64_t>(std::llround(sampleWarpSourceAt(w.warp, warpedSec) * rate)); };
  expect(mw.slices[1].start == fileAt(0.4) && mw.slices[2].start == fileAt(0.8) && mw.slices[3].start == fileAt(1.5),
         "warp: each region starts at the file frame the warped loop plays there");
  expect(std::llabs(mw.slices[2].start - static_cast<int64_t>(std::llround(1.0 * rate))) <= 1, "warp: warped 0.8 s is file second 1");
  expect(std::llabs(mw.regionEnd - static_cast<int64_t>(s.frames())) <= 1, "warp: the last region ends at the file's end");
  // the beats: every 0.6 s of warped time (100 BPM), mapped to the file
  bool beats = mw.grid.beats.size() >= 4;
  for (size_t i = 0; beats && i < 4; ++i) beats = std::fabs(mw.grid.beats[i] - sampleWarpSourceAt(w.warp, i * 0.6) * rate) < 1.0;
  expect(beats, "warp: the grid's beats are where the warped loop plays them");
  expect(std::fabs(sm::beatAt(mw.grid, sampleWarpSourceAt(w.warp, 1.2) * rate) - 2.0) < 1e-3,
         "warp: the file frame the warped loop plays at 1.2 s is beat 2");
}

void testProject() {
  Document d;
  d.reset(makeEmptySong());
  const ObjectId other = d.addChannel("Other", "gl.synth");
  const ObjectId kerf = d.addChannel("Break", "gl.slicer");
  const ObjectId after = d.addChannel("After", "gl.synth");
  (void)other, (void)after;
  ObjectId mixerId = kNoId;
  if (d.song().mixer.size() > 3) mixerId = d.song().mixer[3].id;
  d.editChannel(kerf, "set", [&](Channel& c) {
    c.plugin.data = "/loops/Break 96.wav";
    c.mixerTrack = mixerId;
  });
  seltsynth::LoopSpec sp;
  sp.bpm = 96;
  const auto song = seltsynth::loop(sp);
  sm::KerfLoop k;
  k.cuts = {0, 27563, 55125, 82688};
  k.bpm = 96;
  sm::Model m;
  expect(sm::modelFromKerf(*song.sample, k, m), "project: a model");
  const Song before = d.song();
  const Channel kerfBefore = *chan(before, kerf);
  const size_t undoBefore = d.history().size();
  const ObjectId id = sm::sendKerfLoop(d, kerf, kNoId, "/loops/Break 96.wav", m);
  const Song& s1 = d.song();
  expect(id != kNoId && s1.channels.size() == before.channels.size() + 1, "project: a new channel");
  const int ki = s1.channelIndex(kerf);
  expect(ki >= 0 && static_cast<size_t>(ki + 1) < s1.channels.size() && s1.channels[static_cast<size_t>(ki + 1)].id == id,
         "project: right after the Kerf channel");
  const Channel* c = chan(s1, id);
  expect(c && c->plugin.type == sm::kType && c->name == "Break 96", "project: a Seltmann channel named after the loop");
  expect(c && c->mixerTrack == mixerId, "project: on Kerf's mixer track");
  std::string path;
  sm::Model got;
  expect(c && sm::parseData(c->plugin.data, path, got) && path == "/loops/Break 96.wav" && got.slices == m.slices && got.pattern == m.pattern,
         "project: it holds the loop and the regions");
  expect(*chan(s1, kerf) == kerfBefore, "project: Kerf is untouched");
  expect(d.history().size() == undoBefore + 1, "project: one undo step");
  d.undo();
  expect(d.song().channels.size() == before.channels.size() && !chan(d.song(), id) && *chan(d.song(), kerf) == kerfBefore,
         "project: one undo takes it all back");
  d.redo();
  expect(chan(d.song(), id) && chan(d.song(), id)->plugin.data == c->plugin.data, "project: redo brings it back");

  // fill a Seltmann channel that is there
  const ObjectId selt = d.addChannel("Chops", sm::kType);
  d.editChannel(selt, "set", [&](Channel& ch) { ch.plugin.data = "/loops/Other.wav"; });
  const size_t nCh = d.song().channels.size();
  const size_t h0 = d.history().size();
  sm::KerfLoop k2 = k;
  k2.cuts = {0, 55125};
  sm::Model m2;
  expect(sm::modelFromKerf(*song.sample, k2, m2), "fill: a model");
  expect(sm::sendKerfLoop(d, kerf, selt, "/loops/Break 96.wav", m2) == selt, "fill: the channel that is there");
  expect(d.song().channels.size() == nCh && d.history().size() == h0 + 1, "fill: no new channel, one undo step");
  expect(sm::parseData(chan(d.song(), selt)->plugin.data, path, got) && path == "/loops/Break 96.wav" && got.slices.size() == 2,
         "fill: it holds the loop and its regions now");
  expect(chan(d.song(), selt)->name == "Chops", "fill: its name stays");
  d.undo();
  expect(chan(d.song(), selt)->plugin.data == "/loops/Other.wav", "fill: undo gives its own loop back");
  // never Kerf itself, nor another kind of channel
  const size_t h1 = d.history().size();
  expect(sm::sendKerfLoop(d, kerf, kerf, "/loops/Break 96.wav", m2) == kNoId && sm::sendKerfLoop(d, kerf, after, "/x.wav", m2) == kNoId,
         "fill: only into a Seltmann channel");
  expect(d.history().size() == h1 && *chan(d.song(), kerf) == kerfBefore, "fill: a refused send changes nothing");
}

void testSound() {
  seltsynth::LoopSpec sp;
  sp.bpm = 96;
  sp.bars = 2;
  const auto song = seltsynth::loop(sp);
  const double fpb = 60.0 * song.sample->sampleRate / 96.0;
  sm::KerfLoop k;
  for (double b : {0.0, 0.93, 2.07, 3.41, 5.02, 6.66}) k.cuts.push_back(static_cast<int64_t>(std::llround(b * fpb)));
  k.bpm = 96;
  sm::Model m;
  expect(sm::modelFromKerf(*song.sample, k, m), "sound: a model");
  sm::RenderOpts o;
  o.sampleRate = song.sample->sampleRate;
  o.tempo = 96;
  o.sync = sm::SyncOriginal;
  std::vector<float> L, R;
  expect(sm::renderPatternLoop(m, song.sample, o, L, R), "sound: the sequence renders");
  expect(std::llabs(static_cast<int64_t>(L.size()) - static_cast<int64_t>(song.sample->frames())) <= 2, "sound: it lasts exactly the loop");
  double e = 0;
  for (float v : L) e += static_cast<double>(v) * v;
  bool finite = true;
  for (float v : L) finite = finite && std::isfinite(v);
  expect(e > 1.0 && finite, "sound: it plays the loop");
}

void testCollab() {
  using namespace sim;
  Clock clock;
  Net net(505);
  Peer A, B;
  A.label = "Alex";
  B.label = "Sam";
  for (Peer* p : {&A, &B}) p->id = crypto::Identity::generate();
  A.doc.reset(makeEmptySong());
  A.folder = tmpDir("k505_a");
  B.folder = tmpDir("k505_b");
  std::string err;
  A.s = Session::create(A.doc, config(A.folder, A.id, A.label, &clock), &err);
  net.add(&A);
  B.s = Session::join(B.doc, config(B.folder, B.id, B.label, &clock), ticketOf(*A.s), &err);
  A.s->admitMember(memberOf(B));
  net.add(&B);
  net.connect(&A, &B);
  auto sync = [&] { settle(net, {&A, &B}, clock); };
  sync();
  const ObjectId kerf = A.doc.addChannel("Break", "gl.slicer");
  A.doc.editChannel(kerf, "set", [&](Channel& c) { c.plugin.data = "/loops/Break 96.wav"; });
  sync();
  seltsynth::LoopSpec sp;
  sp.bpm = 96;
  const auto song = seltsynth::loop(sp);
  sm::KerfLoop k;
  k.cuts = {0, 27563, 55125};
  k.bpm = 96;
  sm::Model m;
  expect(sm::modelFromKerf(*song.sample, k, m), "collab: a model");
  const size_t nB = B.doc.song().channels.size();
  const ObjectId id = sm::sendKerfLoop(A.doc, kerf, kNoId, "/loops/Break 96.wav", m);
  sync();
  const Channel* cb = chan(B.doc.song(), id);
  // K-566: the loop's file is not on this computer, so the collaborator gets its name, never its folder.
  const auto shared = [](std::string x) {
    for (size_t at; (at = x.find("/loops/")) != std::string::npos;) x.erase(at, 7);
    return x;
  };
  expect(cb && cb->plugin.type == sm::kType && cb->plugin.data == shared(chan(A.doc.song(), id)->plugin.data) && B.doc.song().channels.size() == nB + 1,
         "collab: the Seltmann channel reaches the collaborator");
  A.doc.undo();
  sync();
  expect(!chan(B.doc.song(), id) && B.doc.song().channels.size() == nB, "collab: one undo takes it back for the collaborator");
  expect(shared(songText(A)) == songText(B), "collab: both projects end identical, but for the folder");
}

}  // namespace

// "sent <project> <kerf starts, comma separated>" (k505_kerf_seltmann_app.cmake): the saved project has a
// Seltmann channel right after the Kerf channel, holding Kerf's loop, its regions starting where
// Kerf's do; Kerf still holds its loop. Prints what it finds; exit 0 when it all holds.
int sentCheck(const char* project, const char* startsCsv) {
  Song s;
  std::string err;
  if (!loadProject(project, s, &err)) {
    std::printf("sent: cannot load %s: %s\n", project, err.c_str());
    return 1;
  }
  std::vector<int64_t> want;
  {
    std::string csv = startsCsv, item;
    std::stringstream ss(csv);
    while (std::getline(ss, item, ',')) want.push_back(std::strtoll(item.c_str(), nullptr, 10));
  }
  int ki = -1, si = -1;
  for (size_t i = 0; i < s.channels.size(); ++i) {
    if (s.channels[i].plugin.type == "gl.slicer" && ki < 0) ki = static_cast<int>(i);
    if (s.channels[i].plugin.type == sm::kType && si < 0) si = static_cast<int>(i);
  }
  std::printf("sent: kerf=%d seltmann=%d\n", ki, si);
  if (ki < 0 || si < 0) return 1;
  const Channel& kc = s.channels[static_cast<size_t>(ki)];
  const Channel& sc = s.channels[static_cast<size_t>(si)];
  std::string path;
  sm::Model m;
  if (!sm::parseData(sc.plugin.data, path, m)) {
    std::printf("sent: the Seltmann channel holds no model\n");
    return 1;
  }
  std::string got;
  for (const auto& sl : m.slices) got += (got.empty() ? "" : ",") + std::to_string(static_cast<long long>(sl.start));
  std::printf("sent: path=%s regions=%zu starts=%s kerfdata=%s mixer=%llu/%llu steps=%zu\n", path.c_str(), m.slices.size(), got.c_str(),
              kc.plugin.data.c_str(), static_cast<unsigned long long>(sc.mixerTrack), static_cast<unsigned long long>(kc.mixerTrack),
              m.pattern.steps.size());
  bool ok = si == ki + 1 && kc.plugin.data.rfind(path, 0) == 0 && m.slices.size() == want.size() && sc.mixerTrack == kc.mixerTrack &&
            m.pattern.steps.size() == m.slices.size();
  for (size_t i = 0; ok && i < want.size(); ++i) ok = m.slices[i].start == want[i];
  return ok ? 0 : 1;
}

int main(int argc, char** argv) {
  if (argc > 3 && std::string(argv[1]) == "sent") return sentCheck(argv[2], argv[3]);
  testStraight();
  testGridAndWarp();
  testProject();
  testSound();
  testCollab();
  return finish();
}
