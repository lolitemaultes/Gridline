// Gridline - K-321 d: Loupe keeps the Track Receipt's trail through its edits.
// A file opened in Loupe starts with a trail that names its own seconds; every edit maps that
// trail (packs/edison mapProv with the edit's EditMap): delete, insert silence, paste of another
// file's part, reverse, stretch, resample, crop, trim silence, a silenced range, a gain. A version
// saved or exported (WAV or FLAC, whole or a range) writes the trail beside it, a file saved by
// Loupe opens again from its own trail (so a second edit adds no step), and an edit that made
// new audio without mapping the trail leaves no trail (never a wrong one, and a stale sidecar of
// the same name goes). Undo and redo bring each version's own trail back, and an edit after an undo
// maps the trail of the version shown. The same trail through the Tracker's sample editor (its wave edits and
// commitWave, Save range), an edit of a clip's file (Cut, Silence, a warp) and the silence removal
// of a channel's sample. "Derive, then measure = measure the original": a project that plays the
// edited file counts exactly the seconds of the originals that it holds.
#include <algorithm>
#include "../../src/core/ReceiptHashes.h"
#include "../../src/core/ReceiptOrigin.h"
#include "../../src/engine/ClipAudioEdit.h"
#include "../../src/engine/ProvenanceRender.h"
#include "../../src/engine/Silence.h"
#include "../../src/packs/edison/edison.h"
#include "../../src/packs/tracker/tracker.h"
#include "track_receipt_projects.h"

namespace {

using namespace prj;
namespace ed = gl::packs::edison;
using Prov = std::shared_ptr<const OriginV2>;

void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }

HashCache& hashes() {
  static HashCache h("");
  return h;
}

int64_t fr(const ed::Content& c, double s) { return static_cast<int64_t>(std::llround(s * c.rate())); }
ed::Range rg(const ed::Content& c, double a, double b) { return {fr(c, a), fr(c, b)}; }

ed::Content open(const std::string& path) {
  ed::Content c;
  std::string err;
  ed::loadContent(path, c, &err);
  return c;
}
// `after` with its trail mapped from `before` (what Loupe's edit step does).
ed::Content mapped(const ed::Content& before, ed::Content after, const ed::EditMap& m, const std::string& op = {}) {
  ed::setProv(after, ed::mapProv(before, after, m, op));
  return after;
}

const SourceMap* mapOf(const Prov& p, const std::string& source) {
  if (!p) return nullptr;
  for (const SourceMap& m : p->maps)
    if (m.source == source) return &m;
  return nullptr;
}
std::string segsText(const SourceMap* m) {
  if (!m) return "(no map)";
  std::string s;
  char b[96];
  for (const Seg& g : receipt::expand(*m)) {
    std::snprintf(b, sizeof b, "[%.3f %.3f <- %.3f %.3f] ", g[0], g[1], g[2], g[3]);
    s += b;
  }
  return s;
}
// The map's segments, within 1 ms (2 ms for a stretched or resampled part).
bool segsAre(const Prov& p, const std::string& source, std::vector<Seg> want, const std::string& what, double tol = 0.001) {
  const SourceMap* m = mapOf(p, source);
  std::vector<Seg> got = m ? receipt::expand(*m) : std::vector<Seg>{};
  bool ok = got.size() == want.size() && p && p->complete;
  for (size_t i = 0; ok && i < got.size(); ++i)
    for (int k = 0; k < 4; ++k) ok = ok && std::fabs(got[i][k] - want[i][k]) <= tol;
  if (!ok) std::printf("  %s: got %s (complete=%d)\n", what.c_str(), segsText(m).c_str(), p ? p->complete : -1);
  return ok;
}

// The original seconds a project uses, per source file name.
struct Fig {
  double seconds = -1;
  Ranges used;
};
Fig figure(const Song& s) {
  PassOptions o;
  o.sampleRate = kRate;
  o.hashes = &hashes();
  const Report r = build(measure(s, o), savedFromJson(s.trackReceipt), "test");
  Fig f;
  if (const SongRow* row = songOf(r, kSongA)) {
    f.seconds = row->seconds;
    for (const Timeline& t : row->timelines)
      for (const Range& x : t.used) f.used.push_back(x);
    f.used = unite(f.used, 0.002);
  }
  return f;
}
Fig figureOfFile(const std::string& file) {
  SamplePtr sp = sampleCache().get(file);
  const double len = sp ? sp->seconds() : 0.0;
  Song s = base();
  addClip(s, audioChannel(s, file, "edit"), 0.0, len, 0.0);
  return figure(s);
}
bool sameFig(const Fig& got, double seconds, const Ranges& used, const std::string& what) {
  bool ok = std::fabs(got.seconds - seconds) <= 0.05 && got.used.size() == used.size();
  for (size_t i = 0; ok && i < used.size(); ++i) ok = std::fabs(got.used[i].a - used[i].a) <= 0.012 && std::fabs(got.used[i].b - used[i].b) <= 0.012;
  if (!ok) std::printf("  %s: want %.3f s [%s], got %.3f s [%s]\n", what.c_str(), seconds, rangesText(used).c_str(), got.seconds, rangesText(got.used).c_str());
  return ok;
}

void testEachEdit(const std::string& dir) {
  const std::string master = writeFile(dir, nameA("Master")), drums = writeFile(dir, nameA("Drums"));
  const ed::Content c = open(master);
  check(c.frames() == 10 * kRate, "edits: the file opens");
  check(segsAre(ed::trailOf(c), master, {{0, 10, 0, 10}}, "open"), "edits: a file opened in Loupe names its own seconds");

  {  // delete 2..3 s
    const ed::Range r = rg(c, 2, 3);
    const ed::Content d = mapped(c, ed::deleteRange(c, r), ed::EditMap::replace(r), "Delete");
    check(segsAre(ed::trailOf(d), master, {{0, 2, 0, 2}, {2, 9, 3, 10}}, "delete"), "edits: delete");
  }
  {  // 1 s of silence inserted at 4 s
    const int64_t at = fr(c, 4);
    const ed::Content d = mapped(c, ed::insertSilence(c, at, kRate), ed::EditMap::insertSilence({at, at}));
    check(segsAre(ed::trailOf(d), master, {{0, 4, 0, 4}, {5, 11, 4, 10}}, "insert silence"), "edits: insert silence");
  }
  {  // a range silenced (same length): those seconds play nothing of the file
    const ed::Range r = rg(c, 0, 1);
    const ed::Content d = mapped(c, ed::silenceRange(c, r), ed::EditMap::insertSilence(r));
    check(segsAre(ed::trailOf(d), master, {{1, 10, 1, 10}}, "silence"), "edits: silence a range");
    // then trim the side silence: what is left is 1..10 s of the file at 0 s
    const ed::Content t = mapped(d, ed::trimSilence(d, -60), ed::EditMap::trimSilence(-60));
    check(segsAre(ed::trailOf(t), master, {{0, 9, 1, 10}}, "trim silence", 0.002), "edits: trim silence");
  }
  {  // paste 1..2 s of another file at 5 s
    const ed::Content other = open(drums);
    const ed::Range from = rg(other, 1, 2);
    const Prov clip = ed::sliceProv(other, from);
    check(segsAre(clip, drums, {{0, 1, 1, 2}}, "copy"), "edits: a copied part keeps its trail");
    const int64_t at = fr(c, 5);
    const ed::Content d = mapped(c, ed::insertAudio(c, at, ed::extract(other.a(), from)), ed::EditMap::paste({at, at}, clip), "Paste");
    const Prov p = ed::trailOf(d);
    check(segsAre(p, master, {{0, 5, 0, 5}, {6, 11, 5, 10}}, "paste: master") && segsAre(p, drums, {{5, 6, 1, 2}}, "paste: drums"),
          "edits: paste names both files");
    // pasted audio whose trail is not known: the edit keeps which parts, not where
    const ed::Content u = mapped(c, ed::insertAudio(c, at, ed::extract(other.a(), from)), ed::EditMap::paste({at, at}, nullptr));
    const Prov q = ed::trailOf(u);
    check(q && !q->complete && mapOf(q, master) && !mapOf(q, master)->ranges.empty(), "edits: paste of unknown audio keeps the ranges only");
  }
  {  // reverse 2..4 s
    const ed::Range r = rg(c, 2, 4);
    const ed::Content d = mapped(c, ed::reverse(c, r), ed::EditMap::reverse(r), "Reverse");
    const Prov p = ed::trailOf(d);
    check(segsAre(p, master, {{0, 2, 0, 2}, {2, 4, 4, 2}, {4, 10, 4, 10}}, "reverse"), "edits: reverse");
    check(p && std::find(p->ops.begin(), p->ops.end(), "Reverse") != p->ops.end(), "edits: the reverse is noted");
  }
  {  // stretch 2..4 s to twice its length (tape: an octave down)
    const ed::Range r = rg(c, 2, 4);
    const ed::Content d = mapped(c, ed::stretch(c, r, 2.0, -12.0, ed::Stretch::Tape), ed::EditMap::replace(r), "Stretch");
    const double grown = d.a().seconds() - 10.0;
    check(segsAre(ed::trailOf(d), master, {{0, 2, 0, 2}, {2, 4 + grown, 2, 4}, {4 + grown, 10 + grown, 4, 10}}, "stretch", 0.002), "edits: stretch");
  }
  {  // resample to 22,050 Hz: the same seconds
    const ed::Content d = mapped(c, ed::resample(c, 22050.0), ed::EditMap::scale(), "Resample");
    check(segsAre(ed::trailOf(d), master, {{0, 10, 0, 10}}, "resample", 0.002), "edits: resample");
  }
  {  // crop to 1..3 s
    const ed::Range r = rg(c, 1, 3);
    const ed::Content d = mapped(c, ed::cropTo(c, r), ed::EditMap::crop(r));
    check(segsAre(ed::trailOf(d), master, {{0, 2, 1, 3}}, "crop"), "edits: crop");
  }
  {  // a gain: same seconds, noted
    const ed::Content d = mapped(c, ed::gain(c, rg(c, 0, 10), -6.0), ed::EditMap{}, "Gain");
    const Prov p = ed::trailOf(d);
    check(segsAre(p, master, {{0, 10, 0, 10}}, "gain") && p && !p->ops.empty() && p->ops.back() == "Gain", "edits: gain keeps the trail and notes it");
  }
  {  // an edit that made new audio without mapping the trail: no trail (never a stale one)
    const ed::Content d = ed::deleteRange(c, rg(c, 2, 3));
    check(!ed::trailOf(d), "edits: an unmapped edit leaves no trail");
    // and a later mapped edit of it stays unknown
    check(!ed::mapProv(d, ed::gain(d, rg(d, 0, 1), -3), ed::EditMap{}, "Gain"), "edits: a lost trail is not found again");
    // a marker edit keeps the audio, so the trail
    check(ed::trailOf(ed::addMarker(c, 10, "m")) != nullptr, "edits: a marker keeps the trail");
  }
}

void testSaveAndMeasure(const std::string& dir) {
  const std::string master = writeFile(dir, nameA("Master")), drums = writeFile(dir, nameA("Drums"));
  const ed::Content c = open(master), other = open(drums);
  // delete 2..3, reverse what is now 5..6 (6..7 s of the file), paste drums 2.2..2.6 at 8 s (the
  // stems share the song's timeline: the drums add the 0.4 s the master's edit no longer holds)
  ed::Content e = mapped(c, ed::deleteRange(c, rg(c, 2, 3)), ed::EditMap::replace(rg(c, 2, 3)));
  e = mapped(e, ed::reverse(e, rg(e, 5, 6)), ed::EditMap::reverse(rg(e, 5, 6)));
  const ed::Range from = rg(other, 2.2, 2.6);
  e = mapped(e, ed::insertAudio(e, fr(e, 8), ed::extract(other.a(), from)), ed::EditMap::paste({fr(e, 8), fr(e, 8)}, ed::sliceProv(other, from)));
  const std::string saved = dir + "/" + nameA("Edit");
  check(ed::writeWavFile(saved, e, 24), "save: written");
  OriginV2 side;
  check(receipt::readOriginV2(saved, side) && side.version >= 2 && side.complete, "save: Save writes the trail beside the file");
  // the project that plays the edit counts 9 s of the master and 0.4 s of the drums
  const Ranges all{{0, 2}, {2.2, 2.6}, {3, 10}};
  check(sameFig(figureOfFile(saved), 9.4, all, "save"), "save: derive, then measure = measure the originals");

  // export a range as FLAC: names the part of the file it holds (1..4 s of the edit = 1..2, 3..5 s)
  const std::string flac = dir + "/" + nameA("Part") + ".flac";
  check(ed::exportFile(flac, e, rg(e, 1, 4), ed::FileFormat::Flac, 24), "export: FLAC written");
  check(sameFig(figureOfFile(flac), 3.0, Ranges{{1, 2}, {3, 5}}, "export flac"), "export: a FLAC range names the seconds it holds");
  const std::string wav = dir + "/" + nameA("Whole");
  check(ed::exportFile(wav, e, {}, ed::FileFormat::Wav, 16), "export: WAV written");
  check(sameFig(figureOfFile(wav), 9.4, all, "export wav"), "export: a WAV export names what it holds");

  // a saved version opens from its own trail: cropping it again names the master, one step
  const ed::Content again = open(saved);
  const Prov p0 = ed::trailOf(again);
  check(mapOf(p0, master) != nullptr && !mapOf(p0, saved), "reopen: a file saved by Loupe opens from its own trail");
  const ed::Content cropped = mapped(again, ed::cropTo(again, rg(again, 0, 2)), ed::EditMap::crop(rg(again, 0, 2)));
  check(segsAre(ed::trailOf(cropped), master, {{0, 2, 0, 2}}, "reopen crop"), "reopen: an edit of it maps to the master");
  const std::string saved2 = dir + "/" + nameA("Edit2");
  ed::writeWavFile(saved2, cropped, 24);
  check(sameFig(figureOfFile(saved2), 2.0, Ranges{{0, 2}}, "reopen save"), "reopen: saved again, it still counts the master's seconds");

  // saving over that file with audio of no known trail removes the old sidecar
  const ed::Content lost = ed::deleteRange(c, rg(c, 0, 1));
  ed::writeWavFile(saved2, lost, 24);
  OriginV2 gone;
  check(!receipt::readOriginV2(saved2, gone) || gone.maps.empty(), "save: no trail known, the old sidecar goes");
}


void testTracker(const std::string& dir) {
  namespace tp = gl::packs::trackerpack;
  const std::string master = writeFile(dir, nameA("Master"));
  tp::InstrumentAux inst;
  inst.files[0] = sampleCache().get(master);
  tp::Edit e;
  tp::Wave w;
  check(tp::waveOf(e, 0, inst, w) && w.prov, "tracker: a slot's wave starts from its file's trail");
  const int32_t s1 = static_cast<int32_t>(kRate);
  {  // Save range: the first half
    const std::string half = dir + "/" + nameA("Half");
    check(tp::writeWaveFile(half, w, tp::Span{0, 5 * s1}), "tracker: Save range written");
    check(sameFig(figureOfFile(half), 5.0, Ranges{{0, 5}}, "tracker save range"), "tracker: Save range names the seconds it holds");
  }
  // delete 2..3 s, the first second copied to the end, reversed, an echo, an octave resample
  check(tp::waveDelete(w, tp::Span{2 * s1, 3 * s1}), "tracker: delete");
  const tp::Wave clip = tp::waveCopy(w, tp::Span{0, s1});
  check(tp::wavePaste(w, tp::Span{w.frames(), w.frames()}, clip), "tracker: paste");
  check(segsAre(w.prov, master, {{0, 2, 0, 2}, {2, 9, 3, 10}, {9, 10, 0, 1}}, "tracker edits"), "tracker: delete and paste map the trail");
  check(tp::waveReverse(w, tp::Span{9 * s1, 10 * s1}), "tracker: reverse");
  check(tp::waveEcho(w, 1, s1 / 2, 0.5, false), "tracker: echo");
  check(w.prov && std::find(w.prov->ops.begin(), w.prov->ops.end(), "Echo") != w.prov->ops.end(), "tracker: the echo is noted");
  check(tp::waveResample(w, 12), "tracker: resample");
  const std::string path = tp::commitWave(e, 0, w, dir + "/edited", "wave");
  check(!path.empty(), "tracker: commitWave writes the file");
  check(sameFig(figureOfFile(path), 9.0, Ranges{{0, 2}, {3, 10}}, "tracker commit"), "tracker: the committed file counts the original's seconds");
  // an effect's tail past the end reads no other second
  tp::Wave v;
  tp::waveOf(e, 0, inst, v);
  tp::Wave other;
  other.rate = kRate, other.L.assign(static_cast<size_t>(s1), 0.1f);
  check(tp::waveMix(v, other, 0.5) && !v.prov, "tracker: mixed with audio of no known trail, the trail is not known");
}

void testClipEdits(const std::string& dir) {
  const std::string master = writeFile(dir, nameA("Master"));
  using gl::clipedit::Op;
  const gl::clipedit::Args args;
  const auto edited = [&](Op op, double a, double b, const gl::clipedit::Args& g) {
    const gl::clipedit::Result r = gl::clipedit::apply(master, static_cast<int64_t>(a * kRate), static_cast<int64_t>(b * kRate), op, g, dir + "/clip");
    return r.path;
  };
  check(sameFig(figureOfFile(edited(Op::Cut, 2, 3, args)), 9.0, Ranges{{0, 2}, {3, 10}}, "clip cut"), "clip edit: Cut");
  check(sameFig(figureOfFile(edited(Op::Silence, 0, 1, args)), 9.0, Ranges{{1, 10}}, "clip silence"), "clip edit: Silence");
  check(sameFig(figureOfFile(edited(Op::Reverse, 0, 4, args)), 10.0, Ranges{{0, 10}}, "clip reverse"), "clip edit: Reverse");
  gl::clipedit::Args warp;
  warp.warp = {{1, 0.0, 0.0}, {2, 5.0, 2.5}, {3, 10.0, 7.5}};
  const std::string warped = edited(Op::ApplyWarp, 0, 0, warp);
  OriginV2 o;
  check(receipt::readOriginV2(warped, o) && o.complete, "clip edit: a warp writes an exact trail");
  const Prov p = std::make_shared<const OriginV2>(o);
  check(segsAre(p, master, {{0, 2.5, 0, 5}, {2.5, 7.5, 5, 10}}, "clip warp", 0.003), "clip edit: a warp maps each section");
}

void testSilenceRemoval(const std::string& dir) {
  const std::string master = writeFile(dir, nameA("Master"));
  // 2 s of silence inside (a file saved by Loupe: its trail names the master)
  ed::Content c = open(master);
  const int64_t at = fr(c, 3);
  c = mapped(c, ed::insertSilence(c, at, 2 * kRate), ed::EditMap::insertSilence({at, at}));
  const std::string gap = dir + "/" + nameA("Gap");
  ed::writeWavFile(gap, c, 24);
  Song s = base();
  const ObjectId ch = addChannel(s, "gl.sampler", gap, "gap");
  std::string why;
  const std::string out = gl::silence::applyToChannel(s, ch, true, gl::silence::Options{}, dir + "/silence", &why);
  check(!out.empty(), "silence: removed (" + why + ")");
  SamplePtr sp = sampleCache().get(out);
  check(sp && sp->seconds() < 10.2, "silence: the gap went");
  check(sameFig(figureOfFile(out), 10.0, Ranges{{0, 10}}, "silence"), "silence: the new file counts the master's seconds");
  OriginV2 o;
  check(receipt::readOriginV2(out, o) && o.complete && o.maps.size() == 1 && o.maps[0].source == master, "silence: its trail names the master");
}

void testUndoRedo(const std::string& dir) {
  const std::string master = writeFile(dir, nameA("Master"));
  const ed::Content c0 = open(master);
  ed::History h(c0);
  const auto step = [&](const std::string& label, ed::Content next, const ed::EditMap& m) {
    const ed::Content before = h.cur();
    h.push(label, mapped(before, std::move(next), m, label));
  };
  const ed::Range cut = rg(c0, 2, 3);
  step("Delete", ed::deleteRange(c0, cut), ed::EditMap::replace(cut));
  const Prov p1 = ed::trailOf(h.cur());
  const ed::Range rv = rg(h.cur(), 0, 4);
  step("Reverse", ed::reverse(h.cur(), rv), ed::EditMap::reverse(rv));
  const Prov p2 = ed::trailOf(h.cur());
  check(p1 && p2 && p1 != p2, "undo: two edits, two trails");
  h.undo();
  check(ed::trailOf(h.cur()) == p1, "undo: the version before has its own trail back");
  h.undo();
  check(segsAre(ed::trailOf(h.cur()), master, {{0, 10, 0, 10}}, "undo to the file"), "undo: back to the file, its trail is the file's");
  h.redo();
  check(ed::trailOf(h.cur()) == p1, "redo: the redone version has its trail");
  h.redo();
  check(ed::trailOf(h.cur()) == p2, "redo: the last version has its trail");
  // an edit after an undo maps the version shown (not the one undone)
  h.undo();
  const ed::Range cr = rg(h.cur(), 0, 2);
  step("Trim to selection", ed::cropTo(h.cur(), cr), ed::EditMap::crop(cr));
  check(segsAre(ed::trailOf(h.cur()), master, {{0, 2, 0, 2}}, "edit after undo"), "undo: an edit after an undo maps the version shown");
  // and the version saved after an undo writes that version's trail
  h.undo();
  const std::string saved = dir + "/" + nameA("Undone");
  ed::writeWavFile(saved, h.cur(), 24);
  check(sameFig(figureOfFile(saved), 9.0, Ranges{{0, 2}, {3, 10}}, "save after undo"), "undo: saved after an undo, the file counts that version's seconds");
}

}  // namespace

int main() {
  const std::string dir = (fs::temp_directory_path() / "gl_k321d_edits").string();
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  testEachEdit(dir + "/each");
  testSaveAndMeasure(dir + "/save");
  testUndoRedo(dir + "/undo");
  testTracker(dir + "/tracker");
  testClipEdits(dir + "/clip");
  testSilenceRemoval(dir + "/silence");
  fs::remove_all(dir, ec);
  return finish();
}
