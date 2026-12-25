// Gridline - Scribe engine versions. See ScribeEngine.h.
#include "ScribeEngine.h"
#include <algorithm>
#include <cmath>
#include "CurveRender.h"
#include "FrozenEngines.h"
#include "PolyAnalysis.h"

namespace gl::pitch {

uint32_t analyserToRun(uint32_t version) {
  if (version == 0) return kMelodicAnalyserVersion;
  if (version > kMelodicAnalyserVersion) return 0;
  if (version <= 2) return 2;  // (1: development builds only, re-made with 2)
  return version;
}

uint32_t analyserToRun(uint32_t version, uint8_t mode) {
  if (mode == 0) return analyserToRun(version);
  if (mode != 1 || version > kPolyAnalyserVersion) return 0;
  return kPolyAnalyserVersion;  // (0: a model that never named one)
}

bool analyseVersion(uint32_t version, const float* mono, int64_t n, double sampleRate, const MelodicSettings& s, MelodicAnalysis& out,
                    const std::function<void(float)>& progress, const std::atomic<bool>* cancel) {
  if (s.mode == 0) return analyseMelodicVersion(version, mono, n, sampleRate, s, out, progress, cancel);
  if (analyserToRun(version, s.mode) == 0) {
    out = MelodicAnalysis{};
    return false;
  }
  PolySettings ps;  // (its own range, E1 to C7: a melodic range would cut the bass and the top of the chords)
  ps.sensitivity = std::clamp(s.sensitivity, 0.0, 1.0);
  ps.a4 = s.a4;
  return analysePolyphonic(mono, n, sampleRate, ps, out, progress, cancel);
}

bool analyseMelodicVersion(uint32_t version, const float* mono, int64_t n, double sampleRate, const MelodicSettings& s, MelodicAnalysis& out,
                           const std::function<void(float)>& progress, const std::atomic<bool>* cancel) {
  const uint32_t v = analyserToRun(version);
  if (v == kMelodicAnalyserVersion) return analyseMelodic(mono, n, sampleRate, s, out, progress, cancel);
  if (v == 2) return frozen::analyseMelodicV2(mono, n, sampleRate, s, out, progress, cancel);
  out = MelodicAnalysis{};
  return false;
}

namespace scribe {

uint32_t rendererFor(const Model& m) { return std::clamp<uint32_t>(m.ana.renderer, 1, kRendererVersion); }

bool engineOutdated(const Model& m) {
  return !m.notes.empty() && m.ana.mode == "melodic" && ((m.ana.version < kMelodicAnalyserVersion) || m.ana.renderer < kRendererVersion);
}

namespace {

// Anything the person set on the note (sound or not).
bool edited(const NoteEdit& n) {
  return !n.neutral() || n.locked || n.octave != 0 || n.vibDepth != 0 || n.vibOnset != 0 || n.glideIn != 0 || n.glideOut != 0 ||
         (n.extra.is(Json::Type::Object) && !n.extra.object.empty());
}

}  // namespace

EngineUpdate mapEdits(const Model& old, const MelodicAnalysis& fresh, const AnalysisRef& freshRef) {
  EngineUpdate up;
  Model m = seedFromAnalysis(fresh, old.src, freshRef);
  m.g = old.g;
  m.extra = old.extra;
  // Every (old edited note, new note) pair overlapping at least half the old note, largest overlap first.
  struct Pair {
    int64_t ov;
    size_t o, n;
  };
  std::vector<Pair> pairs;
  std::vector<size_t> editedOld;
  for (size_t i = 0; i < old.notes.size(); ++i) {
    const NoteEdit& o = old.notes[i];
    if (!edited(o)) continue;
    editedOld.push_back(i);
    const int64_t len = std::max<int64_t>(1, o.t1 - o.t0);
    for (size_t k = 0; k < m.notes.size(); ++k) {
      const int64_t ov = std::min(o.t1, m.notes[k].t1) - std::max(o.t0, m.notes[k].t0);
      if (2 * ov >= len) pairs.push_back({ov, i, k});
    }
  }
  std::stable_sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.ov != b.ov ? a.ov > b.ov : a.o != b.o ? a.o < b.o : a.n < b.n; });
  std::vector<int> oldTo(old.notes.size(), -1);
  std::vector<bool> taken(m.notes.size(), false);
  for (const Pair& p : pairs) {
    if (oldTo[p.o] >= 0 || taken[p.n]) continue;
    oldTo[p.o] = static_cast<int>(p.n);
    taken[p.n] = true;
  }
  const double off = 12.0 * std::log2(std::max(1.0, old.g.ref) / 440.0);  // the model's tuning, semitones
  for (size_t i : editedOld) {
    if (oldTo[i] < 0) {
      up.unmapped.push_back(old.notes[i].id);
      continue;
    }
    const NoteEdit& o = old.notes[i];
    NoteEdit& n = m.notes[static_cast<size_t>(oldTo[i])];
    const std::string id = n.id;
    const int64_t t0 = n.t0, t1 = n.t1;
    const float orig = n.orig;
    n = o;  // every edit field, then what belongs to the new note
    n.id = id, n.t0 = t0, n.t1 = t1, n.orig = orig;
    const double onGrid = std::fabs((o.pitch - off) - std::round(o.pitch - off));
    if (o.pitch != o.orig && onGrid < 0.005) n.pitch = o.pitch;  // placed on a semitone: stays there
    else n.pitch = static_cast<float>(orig + (o.pitch - o.orig));
    n.o0 = o.o0 ? o.t0 + o.o0 - t0 : 0;  // a moved note: its start and end sound where they did
    n.o1 = o.o1 ? o.t1 + o.o1 - t1 : 0;
    n.curve.clear();
    for (const CurvePoint& c : o.curve) {
      const int64_t t = c.t + o.t0 - t0;
      if (t >= 0 && t <= t1 - t0) n.curve.push_back({t, c.st});
    }
    ++up.mapped;
  }
  normalize(m);
  up.model = std::move(m);
  return up;
}

const Note* analysisNote(const MelodicAnalysis& a, const NoteEdit& n) {
  if (n.id.size() > 2 && n.id.compare(0, 2, "a.") == 0) {
    uint64_t i = 0;
    bool ok = true;
    for (size_t k = 2; k < n.id.size() && ok; ++k) {
      const char c = n.id[k];
      const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : -1;
      ok = d >= 0 && i < (uint64_t{1} << 40);
      i = i * 36 + static_cast<uint64_t>(std::max(d, 0));
    }
    if (ok && i < a.notes.size()) {
      const Note& an = a.notes[static_cast<size_t>(i)];
      if (an.start < n.t1 && n.t0 < an.end) return &an;
    }
  }
  const Note* best = nullptr;
  int64_t bestOv = 0;
  float bestDist = 0;
  for (const Note& an : a.notes) {
    const int64_t ov = std::min(an.end, n.t1) - std::max(an.start, n.t0);
    const float dist = std::fabs(an.pitch - n.orig);
    if (ov > 0 && (!best || ov > bestOv || (ov == bestOv && dist < bestDist))) best = &an, bestOv = ov, bestDist = dist;
  }
  return best;
}

int voiceOf(const MelodicAnalysis& a, const NoteEdit& n) {
  if (a.mode != 1) return -1;
  const Note* an = analysisNote(a, n);
  return an ? an->voice : -1;
}

}  // namespace scribe
}  // namespace gl::pitch
