// Gridline - Scribe engine versions (K-470 K1): every Scribe keeps the analyser and renderer it was made with; the
// newest is used only through "Update the note engine", which carries the edits over.
//   1. which analyser re-makes a version; an unknown newer one is refused (never silently the newest)
//   2. guards: while the newest analyser / renderer has the same version number as a frozen copy, the live engine
//      must equal that copy bit for bit (a slice that changes the live engine must bump the version first)
//   3. the model keeps "renderer" (absent = 1) and unknown "ana" keys; an old model's JSON is unchanged
//   4. an analysis file keeps the version of the analyser that made it
//   5. the analysis worker runs the version asked for, and refuses an unknown newer one
//   6. engineOutdated; mapEdits (overlap, one to one, pitch moves, notes on a semitone, time moves, curves, globals,
//      unmapped edits listed)
//   7. the service: "Update the note engine" end to end (a new shared file, edits on the new notes); a missing file
//      of an unknown newer analyser fails with a message instead of waiting forever
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include "../../src/core/Json.h"
#include "../../src/core/Sha256.h"
#include "../../src/engine/pitch/AnalysisFile.h"
#include "../../src/engine/pitch/AnalysisWorker.h"
#include "../../src/engine/pitch/CurveRender.h"
#include "../../src/engine/pitch/FrozenEngines.h"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/ScribeEngine.h"
#include "../../src/engine/pitch/ScribeLink.h"
#include "../../src/engine/pitch/ScribeModel.h"
#include "../Check.h"
#include "scribe_synth.h"

namespace gp = gl::pitch;
namespace sc = gl::pitch::scribe;
namespace lk = gl::pitch::link;
namespace fs = std::filesystem;

namespace {

constexpr double kSr = 24000;

std::vector<std::vector<float>> phrase(uint64_t seed, double seconds) {
  scribe_synth::Opts o;
  o.seed = seed, o.seconds = seconds, o.sr = kSr, o.lo = 55, o.hi = 70, o.root = 2;
  const scribe_synth::Voice v = scribe_synth::sing(o);
  std::vector<std::vector<float>> ch(2, v.x);
  for (float& s : ch[1]) s *= 0.8f;
  return ch;
}
std::vector<float> monoOf(const std::vector<std::vector<float>>& ch) {
  std::vector<float> m(ch[0].size());
  for (size_t i = 0; i < m.size(); ++i) m[i] = 0.5f * (ch[0][i] + ch[1][i]);
  return m;
}
gl::SamplePtr sampleOf(const std::vector<std::vector<float>>& ch) {
  auto s = std::make_shared<gl::Sample>();
  s->sampleRate = kSr;
  s->left = ch[0];
  s->right = ch[1];
  return s;
}
bool sameTakes(const std::vector<std::vector<float>>& a, const std::vector<std::vector<float>>& b) {
  if (a.size() != b.size()) return false;
  for (size_t c = 0; c < a.size(); ++c)
    if (a[c] != b[c]) return false;
  return true;
}

}  // namespace

int main() {
  const auto audio = std::make_shared<const std::vector<std::vector<float>>>(phrase(77, 7));
  const std::vector<float> mono = monoOf(*audio);
  const gl::SamplePtr smp = sampleOf(*audio);
  const std::string srcId = lk::soundId(*smp);

  // 1. which analyser
  expect(gp::analyserToRun(0) == gp::kMelodicAnalyserVersion, "a model that names no analyser: the newest");
  expect(gp::analyserToRun(1) == 2, "analyser 1 (development builds only) is made again with 2");
  expect(gp::analyserToRun(2) == 2, "analyser 2 is made with 2");
  expect(gp::analyserToRun(gp::kMelodicAnalyserVersion + 1) == 0, "an analyser newer than this build cannot be run here");
  {
    gp::MelodicAnalysis a;
    expect(!gp::analyseMelodicVersion(gp::kMelodicAnalyserVersion + 1, mono.data(), static_cast<int64_t>(mono.size()), kSr, {}, a),
           "analysing with an unknown newer version fails (never silently the newest)");
  }

  // 2. guards: live == frozen while their versions are equal
  auto live = std::make_shared<gp::MelodicAnalysis>();
  expect(gp::analyseMelodic(mono.data(), static_cast<int64_t>(mono.size()), kSr, {}, *live), "the live analyser runs");
  {
    gp::MelodicAnalysis v2;
    expect(gp::analyseMelodicVersion(2, mono.data(), static_cast<int64_t>(mono.size()), kSr, {}, v2), "analyser 2 runs by version");
    expect(v2.analyserVersion == 2 && live->analyserVersion == gp::kMelodicAnalyserVersion, "each analysis names the analyser that made it");
    gp::MelodicAnalysis fz;
    expect(gp::frozen::analyseMelodicV2(mono.data(), static_cast<int64_t>(mono.size()), kSr, {}, fz), "the frozen analyser 2 runs");
    expect(gp::encodeAnalysis(fz, srcId) == gp::encodeAnalysis(v2, srcId), "analyser 2 by version is the frozen copy");
    if (gp::kMelodicAnalyserVersion == 2)
      expect(gp::encodeAnalysis(*live, srcId) == gp::encodeAnalysis(fz, srcId),
             "GUARD: the live analyser still says version 2, so it must equal the frozen analyser 2 bit for bit (bump kMelodicAnalyserVersion)");
  }
  sc::Model seed = sc::seedFromAnalysis(*live, {srcId, kSr, static_cast<int64_t>(mono.size()), 2}, {});
  seed.ana.version = live->analyserVersion;
  expect(seed.notes.size() >= 6, "the phrase has notes");
  if (seed.notes.size() < 6) return finish();
  sc::Model edited = seed;
  edited.notes[1].pitch += 2, edited.notes[2].formant = 2, edited.notes[3].o1 = static_cast<int64_t>(0.03 * kSr), edited.notes[0].gainDb = -4;
  {
    gp::CurveRenderer cr;
    gp::frozen::RendererV1 fz;
    gp::RenderOptions o1;
    o1.version = 1;
    expect(cr.prepare(audio, kSr, live, o1) && fz.prepare(audio, kSr, live), "both renderers prepare");
    expect(cr.version() == 1, "the renderer asked for version 1 is version 1");
    cr.setModel(edited), fz.setModel(edited);
    expect(cr.render() && fz.render(), "both renderers render");
    expect(sameTakes(cr.take(), fz.take()), "renderer 1 by version is the frozen copy");
    gp::CurveRenderer lv;
    expect(lv.prepare(audio, kSr, live) && lv.version() == gp::kRendererVersion, "the default is the newest renderer");
    lv.setModel(edited);
    lv.render();
    if (gp::kRendererVersion == 1)
      expect(sameTakes(lv.take(), fz.take()), "GUARD: the live renderer still says version 1, so it must equal the frozen renderer 1 bit for bit (bump kRendererVersion)");
    // the frozen renderer's own bookkeeping answers like the live one
    expect(fz.segmentCount() == lv.segmentCount() && fz.length() == lv.length() && fz.channels() == 2, "the frozen renderer reports its segments");
    gp::Preview pa, pb;
    expect(cr.renderPreview(1, pa) && lv.renderPreview(1, pb) && pa.data == pb.data, "previews: renderer 1 by version equals the live one");
  }
  {
    gp::RenderOptions o99;
    o99.version = 99;
    gp::CurveRenderer cr;
    expect(cr.prepare(audio, kSr, live, o99) && cr.version() == gp::kRendererVersion, "a newer renderer than this build: the newest it has");
  }

  // 3. the model's versions
  {
    gl::Json j = sc::toJson(edited);
    const gl::Json* a = j.find("ana");
    expect(a && !a->find("renderer"), "renderer 1 is not written (an old model's JSON and take key stay as they were)");
    sc::Model r;
    expect(sc::fromJson(j, r) && r.ana.renderer == 1, "no renderer key reads as renderer 1");
    sc::Model m2 = edited;
    m2.ana.renderer = 2;
    gl::Json j2 = sc::toJson(m2);
    expect(j2.find("ana") && j2.find("ana")->find("renderer") && sc::fromJson(j2, r) && r.ana.renderer == 2, "renderer 2 is written and read back");
    expect(sc::rendererFor(r) == std::min<uint32_t>(2, gp::kRendererVersion), "rendererFor: the model's own, at most the newest");
    gl::Json j3 = j;
    j3.object["ana"].object["later"] = gl::Json::makeString("x");
    expect(sc::fromJson(j3, r) && gl::jsonCompact(sc::toJson(r)) == gl::jsonCompact(j3), "unknown analysis keys are kept (a newer build's fields survive)");
    expect(gl::jsonCompact(sc::toJson(r)) != gl::jsonCompact(j), "(and they are really there)");
  }

  // 4. an analysis file keeps its analyser's version
  {
    gp::MelodicAnalysis a = *live;
    a.analyserVersion = 1;
    const std::vector<uint8_t> b = gp::encodeAnalysis(a, srcId);
    gp::MelodicAnalysis d;
    gp::AnalysisFileInfo info;
    expect(gp::decodeAnalysis(b.data(), b.size(), d, &info), "it decodes");
    expect(info.analyserVersion == 1 && d.analyserVersion == 1, "an analysis made by analyser 1 says 1 in its file (not the writer's newest)");
    expect(gp::encodeAnalysis(d, srcId) == b, "decoded and encoded again: the same bytes");
  }

  // 5. the analysis worker by version
  {
    gp::AnalysisWorker w;
    auto m = std::make_shared<const std::vector<float>>(mono);
    auto j2 = w.request(srcId, m, kSr, {}, 2);
    auto j9 = w.request(srcId, m, kSr, {}, gp::kMelodicAnalyserVersion + 7);
    w.waitIdle(60000);
    expect(j2->state() == gp::AnalysisJob::Done && j2->result() && j2->result()->analyserVersion == 2, "the worker runs analyser 2 when asked for it");
    expect(j9->state() == gp::AnalysisJob::Failed, "the worker refuses an analyser newer than this build");
    expect(j2->key() != j9->key(), "jobs of different versions are different jobs");
  }

  // 6. outdated and the edit mapping
  {
    sc::Model cur = edited;
    cur.ana.version = gp::kMelodicAnalyserVersion, cur.ana.renderer = gp::kRendererVersion;
    expect(!sc::engineOutdated(cur), "the newest engines: not outdated");
    sc::Model old = cur;
    old.ana.version = 1;
    expect(sc::engineOutdated(old), "analyser 1: outdated");
    expect(!sc::engineOutdated(sc::Model{}), "an unseeded Scribe is never outdated");
  }
  {
    // the old notes: the seed; the fresh analysis: the same notes a little later, one split in two, one gone
    gp::MelodicAnalysis fresh = *live;
    const int64_t d = 120;
    for (gp::Note& n : fresh.notes) n.start = std::min(n.start + d, n.end - 1);
    const size_t splitAt = 4, goneAt = 5;
    {
      gp::Note a = fresh.notes[splitAt], b = a;
      const int64_t mid = (a.start + a.end) / 2 + (a.end - a.start) / 8;  // the first half is the larger one
      a.end = mid, b.start = mid;
      fresh.notes[splitAt] = a;
      fresh.notes.insert(fresh.notes.begin() + static_cast<long>(splitAt) + 1, b);
    }
    fresh.notes.erase(fresh.notes.begin() + static_cast<long>(goneAt) + 1);  // (the old note goneAt, after the split)
    for (gp::Note& n : fresh.notes) n.pitch += 0.1f;  // read 10 cents higher by the new engine
    sc::Model old = seed;
    old.ana.version = 1;
    old.g.pull = 0.7f, old.g.key = 5;
    old.notes[1].pitch = old.notes[1].orig + 2;                       // a move of 2 semitones
    old.notes[2].pitch = static_cast<float>(std::round(old.notes[2].orig + 1)); // placed on a semitone
    old.notes[3].o0 = 200, old.notes[3].o1 = 300;                     // moved in time
    const int64_t len4 = old.notes[4].t1 - old.notes[4].t0;
    old.notes[4].curve = {{len4 / 4, 0.5f}, {len4 / 2, -0.5f}};  // a drawn curve (the split note)
    old.notes[4].formant = 1.5f;
    old.notes[5].gainDb = -6;                                         // its note is gone
    old.notes[0].locked = true;                                       // a lock is an edit too
    sc::AnalysisRef ref;
    ref.version = gp::kMelodicAnalyserVersion, ref.renderer = gp::kRendererVersion, ref.file = "Audio/new.glpitch", ref.hash = "h";
    const sc::EngineUpdate up = sc::mapEdits(old, fresh, ref);
    const sc::Model& m = up.model;
    std::printf("# mapEdits: %d mapped, %zu unmapped, %zu notes\n", up.mapped, up.unmapped.size(), m.notes.size());
    expect(m.notes.size() == fresh.notes.size(), "the new model has the new notes");
    expect(m.ana.version == gp::kMelodicAnalyserVersion && m.ana.file == "Audio/new.glpitch" && m.ana.renderer == gp::kRendererVersion,
           "the new model names the new analysis and the newest engines");
    expect(m.g.pull == 0.7f && m.g.key == 5, "the global wheels and the key are kept");
    expect(up.mapped == 5 && up.unmapped.size() == 1 && up.unmapped[0] == old.notes[5].id, "every edit found its note but the gone one's, which is listed");
    auto near = [](double a, double b) { return std::fabs(a - b) < 1e-4; };
    expect(m.notes[0].locked, "a lock is carried over");
    expect(near(m.notes[1].pitch, m.notes[1].orig + 2), "a pitch move keeps its size from the newly read centre");
    expect(near(m.notes[2].pitch, old.notes[2].pitch), "a note placed on a semitone stays on it");
    expect(m.notes[3].t0 + m.notes[3].o0 == old.notes[3].t0 + 200 && m.notes[3].t1 + m.notes[3].o1 == old.notes[3].t1 + 300,
           "a note moved in time sounds where it did");
    expect(m.notes[4].formant == 1.5f && m.notes[4].curve.size() == 2 && m.notes[4].curve[0].t + m.notes[4].t0 == old.notes[4].t0 + len4 / 4,
           "the split note's larger half takes its edits; the curve stays where it was in time");
    expect(m.notes[5].neutral(), "the split note's other half has no edits");
    const sc::EngineUpdate again = sc::mapEdits(old, fresh, ref);
    expect(gl::jsonCompact(sc::toJson(again.model)) == gl::jsonCompact(sc::toJson(m)), "the mapping is deterministic");
    sc::Model same = seed;
    same.notes[1].pitch += 1;
    const sc::EngineUpdate id = sc::mapEdits(same, *live, ref);
    expect(id.mapped == 1 && id.unmapped.empty() && id.model.notes[1].pitch == same.notes[1].pitch, "the same analysis: the edits land on the same notes");
  }

  // 7. the service
  {
    const fs::path tmp = fs::temp_directory_path() / ("gl_scribe_versions_" + std::to_string(static_cast<long long>(std::chrono::steady_clock::now().time_since_epoch().count())));
    std::error_code ec;
    fs::create_directories(tmp / "p" / "Audio", ec);
    lk::Service& svc = lk::Service::get();
    svc.setFolders((tmp / "p").string(), (tmp / "c").string());
    // the old Scribe: analyser 1's notes (development builds), its file in the project
    gp::MelodicAnalysis a1 = *live;
    a1.analyserVersion = 1;
    const std::vector<uint8_t> b1 = gp::encodeAnalysis(a1, srcId);
    const std::string f1 = "Audio/" + gl::sha256Hex(b1.data(), b1.size()) + ".glpitch";
    gp::writeAnalysisFile((tmp / "p" / f1).string(), a1, srcId);
    sc::Model old = edited;
    old.ana.version = 1, old.ana.file = f1, old.ana.hash = "old";
    expect(sc::engineOutdated(old), "the old Scribe offers the update");
    const std::string owner = "versions:up";
    sc::Model wb;
    for (int i = 0; i < 200 && !svc.analysis(owner); ++i) {
      svc.update(owner, smp, old, &wb);
      svc.waitIdle(50);
    }
    expect(svc.analysis(owner) && svc.analysis(owner)->analyserVersion == 1, "the old Scribe reads its own analysis file");
    expect(svc.startEngineUpdate(owner, smp, old), "the update starts");
    sc::EngineUpdate up;
    std::string err;
    int r = 0;
    for (int i = 0; i < 1200 && r == 0; ++i) {
      r = svc.pollEngineUpdate(owner, &up, &err);
      svc.waitIdle(50);
    }
    expect(r == 1, ("the update finishes " + err).c_str());
    expect(up.model.ana.version == gp::kMelodicAnalyserVersion && up.model.ana.renderer == gp::kRendererVersion && !sc::engineOutdated(up.model),
           "the updated Scribe uses the newest engines");
    expect(up.model.ana.file != f1 && fs::exists(tmp / "p" / up.model.ana.file), "the newest analysis is a shared file in the project");
    expect(up.mapped == 4 && up.unmapped.empty(), "the same sound read again: every edit lands");
    expect(up.model.notes[1].pitch == up.model.notes[1].orig + (edited.notes[1].pitch - edited.notes[1].orig), "the pitch move is carried over");
    expect(svc.pollEngineUpdate(owner, &up, &err) == -1, "a finished update is handed over once");
    // a missing file of a newer analyser than this build: a message, not a wait
    sc::Model future = edited;
    future.ana.version = gp::kMelodicAnalyserVersion + 3, future.ana.file = "Audio/0000.glpitch";
    lk::Status st;
    for (int i = 0; i < 200; ++i) {
      svc.update("versions:future", smp, future, &wb);
      st = svc.status("versions:future");
      if (st.phase == lk::Phase::Failed) break;
      svc.waitIdle(50);
    }
    expect(st.phase == lk::Phase::Failed && !st.error.empty(), "a newer Scribe's missing analysis: failed with a message (the original plays)");
    expect(!svc.take("versions:future2", future, smp, true), "and an export plays the original");
    svc.reset();
    fs::remove_all(tmp, ec);
  }
  return finish();
}
