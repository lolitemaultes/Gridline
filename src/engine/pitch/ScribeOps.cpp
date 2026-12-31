// Gridline - Scribe edit ops (see ScribeOps.h and analysis/reports/k084-scribe/MODEL.md section 4).
#include "ScribeOps.h"
#include "../../core/ClampSafe.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace gl::pitch::scribe::edit {

namespace {

bool picked(const std::vector<std::string>& ids, const std::string& id) { return ids.empty() || std::find(ids.begin(), ids.end(), id) != ids.end(); }

double refOffset(const Globals& g) { return 12.0 * std::log2(std::max(1.0, g.ref) / 440.0); }

double sr(const Model& m) { return m.src.sampleRate > 0 ? m.src.sampleRate : 48000.0; }

int64_t minLen(const Model& m) { return static_cast<int64_t>(std::ceil(kMinNoteSeconds * sr(m))); }

// Index of a note by id, -1 when gone.
int at(const Model& m, const std::string& id) { return id.empty() ? -1 : m.index(id); }

// Notes in output order (by output start; the model is sorted by t0, offsets may reorder nothing as
// moveTime never crosses a neighbour, but a collaborator's concurrent edits might).
std::vector<size_t> outOrder(const Model& m) {
  std::vector<size_t> o(m.notes.size());
  for (size_t i = 0; i < o.size(); ++i) o[i] = i;
  std::stable_sort(o.begin(), o.end(), [&](size_t a, size_t b) { return outStart(m.notes[a]) < outStart(m.notes[b]); });
  return o;
}

}  // namespace

// ---------------------------------------------------------------- snapping ----
const char* snapName(Snap s) {
  switch (s) {
    case Snap::Off: return "off";
    case Snap::Scale: return "scale";
    case Snap::Semitone: return "semitone";
    case Snap::Chord: return "chord";
    default: return "off";
  }
}

bool parseSnap(const std::string& s, Snap& out) {
  for (int i = 0; i < static_cast<int>(Snap::Count); ++i)
    if (s == snapName(static_cast<Snap>(i))) {
      out = static_cast<Snap>(i);
      return true;
    }
  return false;
}

double snapPitch(const Model& m, const NoteEdit& n, double midi, Snap s, const ChordAt& chordAt) {
  if (!std::isfinite(midi)) return n.pitch;
  const double off = refOffset(m.g);
  switch (s) {
    case Snap::Off: return midi;
    case Snap::Semitone: return std::round(midi - off) + off;
    case Snap::Scale: return nearestScalePitch(m.g, midi);
    case Snap::Chord: {
      std::array<bool, 12> pcs{};
      if (chordAt) pcs = chordAt(n);
      bool any = false;
      for (bool b : pcs) any = any || b;
      if (!any) return nearestScalePitch(m.g, midi);
      const double x = midi - off;
      const int base = static_cast<int>(std::floor(x));
      double best = std::round(x), bd = 1e9;
      for (int k = base - 12; k <= base + 13; ++k) {
        if (!pcs[static_cast<size_t>(((k % 12) + 12) % 12)]) continue;
        const double d = std::fabs(k - x);
        if (d < bd) bd = d, best = k;
      }
      return best + off;
    }
    default: return midi;
  }
}

// ---------------------------------------------------------------- pitch ----
int setPitch(Model& m, const std::vector<std::string>& ids, double p) {
  if (!std::isfinite(p)) return 0;
  int k = 0;
  const float v = static_cast<float>(std::clamp(p, 0.0, 127.0));
  for (NoteEdit& n : m.notes)
    if (picked(ids, n.id) && !n.locked && n.pitch != v) n.pitch = v, ++k;
  return k;
}

int dragPitch(Model& m, const std::vector<std::string>& ids, const std::vector<float>& from, double semis, Snap s, const ChordAt& chordAt, bool relative) {
  if (!std::isfinite(semis)) return 0;
  if (relative && s == Snap::Semitone) {  // whole steps from where each note was: its own cents kept
    const double st = std::round(semis);
    int k = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
      const int ix = at(m, ids[i]);
      if (ix < 0) continue;
      NoteEdit& n = m.notes[static_cast<size_t>(ix)];
      if (n.locked) continue;
      const double base = i < from.size() && std::isfinite(from[i]) ? static_cast<double>(from[i]) : static_cast<double>(n.pitch);
      const float v = static_cast<float>(std::clamp(base + st, 0.0, 127.0));
      if (n.pitch != v) n.pitch = v, ++k;
    }
    return k;
  }
  int k = 0;
  for (size_t i = 0; i < ids.size(); ++i) {
    const int ix = at(m, ids[i]);
    if (ix < 0) continue;
    NoteEdit& n = m.notes[static_cast<size_t>(ix)];
    if (n.locked) continue;
    const double base = i < from.size() && std::isfinite(from[i]) ? static_cast<double>(from[i]) : static_cast<double>(n.pitch);
    const float v = static_cast<float>(std::clamp(snapPitch(m, n, base + semis, s, chordAt), 0.0, 127.0));
    if (n.pitch != v) n.pitch = v, ++k;
  }
  return k;
}

int correctToScale(Model& m, const std::vector<std::string>& ids, double amount, Snap s, const ChordAt& chordAt) {
  if (!std::isfinite(amount)) return 0;
  amount = std::clamp(amount, 0.0, 1.0);
  if (s == Snap::Off) s = Snap::Semitone;
  int k = 0;
  for (NoteEdit& n : m.notes) {
    if (!picked(ids, n.id) || n.locked || !n.on || n.noise) continue;
    const double t = snapPitch(m, n, n.pitch, s, chordAt);
    const float v = static_cast<float>(std::clamp(amount >= 1.0 ? t : n.pitch + amount * (t - n.pitch), 0.0, 127.0));
    if (n.pitch != v) n.pitch = v, ++k;
  }
  return k;
}

int centre(Model& m, const std::vector<std::string>& ids, Snap s, const ChordAt& chordAt) {
  if (s == Snap::Off) s = Snap::Semitone;
  int k = 0;
  for (NoteEdit& n : m.notes) {
    if (!picked(ids, n.id) || n.locked || n.noise) continue;
    const float v = static_cast<float>(std::clamp(snapPitch(m, n, n.pitch, s, chordAt), 0.0, 127.0));
    if (n.pitch != v) n.pitch = v, ++k;
  }
  return k;
}

bool handEdited(const NoteEdit& n) {
  return n.pitch != n.orig || n.drift != 1 || n.vib != 1 || n.vibStart != 1 || n.vibEnd != 1 || n.vibRate != 0 || n.o0 != 0 || n.o1 != 0 || !n.curve.empty();
}

int correct(Model& m, const std::vector<std::string>& ids, const CorrectOpts& o, const ChordAt& chordAt) {
  if (!std::isfinite(o.centre) || !std::isfinite(o.drift)) return 0;
  const double amount = std::clamp(o.centre, 0.0, 1.0), drift = std::clamp(o.drift, 0.0, 1.0);
  const Snap s = o.snap == Snap::Off ? Snap::Semitone : o.snap;
  int k = 0;
  for (NoteEdit& n : m.notes) {
    if (!picked(ids, n.id) || n.locked || !n.on || n.noise) continue;
    if (o.skipEdited && handEdited(n)) continue;
    bool ch = false;
    if (amount > 0) {
      const double t = snapPitch(m, n, n.pitch, s, chordAt);
      const float v = static_cast<float>(std::clamp(amount >= 1.0 ? t : n.pitch + amount * (t - n.pitch), 0.0, 127.0));
      if (n.pitch != v) n.pitch = v, ch = true;
    }
    if (drift > 0) {
      const float keep = std::min(n.drift, static_cast<float>(1.0 - drift));
      if (n.drift != keep) n.drift = keep, ch = true;
    }
    k += ch ? 1 : 0;
  }
  return k;
}

// ---------------------------------------------------------------- fields ----
namespace {
struct FieldInfo {
  const char* key;
  const char* name;
  float def, lo, hi;
};
const FieldInfo kFields[] = {
    {"dr", "drift", 1, 0, 2},          {"vb", "vibrato", 1, 0, 2},      {"gi", "transition_in", 0, 0, 1}, {"go", "transition_out", 0, 0, 1},
    {"gn", "level", 0, -60, 12},       {"f", "formant", 0, -12, 12},    {"vr", "vibrato_rate", 0, 0, 12}, {"tr", "tremolo", 0, 0, 1},
    {"fi", "fade_in", 0, 0, 10},       {"fo", "fade_out", 0, 0, 10},    {"cs", "consonants", 0, -60, 12}, {"br", "breath", 0, -60, 12},
};
static_assert(sizeof kFields / sizeof kFields[0] == static_cast<size_t>(Field::Count), "one entry per field");
const FieldInfo& info(Field f) { return kFields[static_cast<size_t>(std::clamp(static_cast<int>(f), 0, static_cast<int>(Field::Count) - 1))]; }
float* fieldPtr(NoteEdit& n, Field f) {
  switch (f) {
    case Field::Drift: return &n.drift;
    case Field::Vibrato: return &n.vib;
    case Field::GlideIn: return &n.glideIn;
    case Field::GlideOut: return &n.glideOut;
    case Field::Level: return &n.gainDb;
    case Field::Formant: return &n.formant;
    case Field::VibRate: return &n.vibRate;
    case Field::Tremolo: return &n.trem;
    case Field::FadeIn: return &n.fadeIn;
    case Field::FadeOut: return &n.fadeOut;
    case Field::Consonants: return &n.consDb;
    case Field::Breath: return &n.breathDb;
    default: return nullptr;
  }
}
}  // namespace

const char* fieldKey(Field f) { return info(f).key; }
const char* fieldName(Field f) { return info(f).name; }
float fieldDefault(Field f) { return info(f).def; }
void fieldRange(Field f, float& lo, float& hi) {
  lo = info(f).lo;
  hi = info(f).hi;
}
bool parseField(const std::string& name, Field& out) {
  for (int i = 0; i < static_cast<int>(Field::Count); ++i)
    if (name == kFields[i].name || name == kFields[i].key) {
      out = static_cast<Field>(i);
      return true;
    }
  return false;
}
float fieldValue(const NoteEdit& n, Field f) {
  NoteEdit& x = const_cast<NoteEdit&>(n);
  const float* p = fieldPtr(x, f);
  return p ? *p : 0.f;
}

int setField(Model& m, const std::vector<std::string>& ids, Field f, float v) {
  if (!std::isfinite(v)) return 0;
  const FieldInfo& fi = info(f);
  v = gl::clampSafe(v, fi.lo, fi.hi);
  if (f == Field::VibRate && v > 0 && v < 1) v = 1;  // the renderer's floor (normalize)
  int k = 0;
  for (NoteEdit& n : m.notes) {
    if (!picked(ids, n.id) || n.locked) continue;
    float* p = fieldPtr(n, f);
    if (p && *p != v) *p = v, ++k;
  }
  return k;
}

// ---------------------------------------------------------------- timing ----
int64_t moveTime(Model& m, const std::vector<std::string>& ids, int64_t samples) {
  if (!samples || m.notes.empty()) return 0;
  const int64_t N = m.src.frames > 0 ? m.src.frames : INT64_MAX / 4;
  const int64_t lim = static_cast<int64_t>(sr(m) * 4.0);  // normalize keeps offsets within 4 s
  // the selected notes move together: the move is limited by every gap to an unselected neighbour
  const std::vector<size_t> o = outOrder(m);
  int64_t d = samples;
  bool any = false;
  for (size_t k = 0; k < o.size(); ++k) {
    const NoteEdit& n = m.notes[o[k]];
    if (!picked(ids, n.id)) continue;
    if (n.locked) return 0;
    any = true;
    const int64_t s0 = n.t0 + n.o0, s1 = n.t1 + n.o1;
    int64_t lo = -s0, hi = N - s1;  // the take's edges
    if (k > 0 && !picked(ids, m.notes[o[k - 1]].id)) lo = std::max(lo, static_cast<int64_t>(outEnd(m.notes[o[k - 1]])) - s0);
    if (k + 1 < o.size() && !picked(ids, m.notes[o[k + 1]].id)) hi = std::min(hi, static_cast<int64_t>(outStart(m.notes[o[k + 1]])) - s1);
    lo = std::max(lo, -lim - std::min(n.o0, n.o1));
    hi = std::min(hi, lim - std::max(n.o0, n.o1));
    d = gl::clampSafe(d, std::min<int64_t>(0, lo), std::max<int64_t>(0, hi));
  }
  if (!any || !d) return 0;
  for (NoteEdit& n : m.notes)
    if (picked(ids, n.id)) n.o0 += d, n.o1 += d;
  return d;
}

int64_t stretch(Model& m, const std::string& id, int edge, int64_t samples) {
  const int ix = at(m, id);
  if (ix < 0 || !samples) return 0;
  NoteEdit& n = m.notes[static_cast<size_t>(ix)];
  if (n.locked) return 0;
  const int64_t N = m.src.frames > 0 ? m.src.frames : INT64_MAX / 4;
  const int64_t len = std::max<int64_t>(1, n.t1 - n.t0);
  const int64_t lim = static_cast<int64_t>(sr(m) * 4.0);
  const int64_t minOut = std::max(minLen(m), (len + 3) / 4), maxOut = len * 4;
  const int64_t s0 = n.t0 + n.o0, s1 = n.t1 + n.o1;
  const std::vector<size_t> o = outOrder(m);
  size_t k = 0;
  while (k < o.size() && o[k] != static_cast<size_t>(ix)) ++k;
  int64_t lo, hi;
  if (edge == 0) {
    lo = std::max<int64_t>(-s0, s1 - maxOut - s0);
    hi = s1 - minOut - s0;
    if (k > 0) lo = std::max(lo, static_cast<int64_t>(outEnd(m.notes[o[k - 1]])) - s0);
    lo = std::max(lo, -lim - n.o0);
    hi = std::min(hi, lim - n.o0);
  } else {
    lo = s0 + minOut - s1;
    hi = std::min<int64_t>(N - s1, s0 + maxOut - s1);
    if (k + 1 < o.size()) hi = std::min(hi, static_cast<int64_t>(outStart(m.notes[o[k + 1]])) - s1);
    lo = std::max(lo, -lim - n.o1);
    hi = std::min(hi, lim - n.o1);
  }
  const int64_t d = gl::clampSafe(samples, std::min<int64_t>(0, lo), std::max<int64_t>(0, hi));
  if (!d) return 0;
  (edge == 0 ? n.o0 : n.o1) += d;
  return d;
}

int quantize(Model& m, const std::vector<std::string>& ids, const std::function<double(double)>& grid, double strength, bool keepJoined) {
  if (!grid || !std::isfinite(strength) || m.notes.empty()) return 0;
  strength = std::clamp(strength, 0.0, 1.0);
  if (strength <= 0) return 0;
  const int64_t N = m.src.frames > 0 ? m.src.frames : INT64_MAX / 4;
  const int64_t lim = static_cast<int64_t>(sr(m) * 4.0), mn = minLen(m), touch = static_cast<int64_t>(0.002 * sr(m));
  const std::vector<size_t> o = outOrder(m);
  const size_t K = o.size();
  std::vector<int64_t> s0(K), s1(K), n0(K), n1(K);
  std::vector<char> sel(K, 0);
  for (size_t k = 0; k < K; ++k) {
    const NoteEdit& n = m.notes[o[k]];
    s0[k] = n0[k] = static_cast<int64_t>(outStart(n));
    s1[k] = n1[k] = static_cast<int64_t>(outEnd(n));
    sel[k] = picked(ids, n.id) && !n.locked && n.on && !n.noise ? 1 : 0;
  }
  // New starts in order: after the previous note's (new) start, never into a fixed note.
  for (size_t k = 0; k < K; ++k) {
    if (!sel[k]) continue;
    const NoteEdit& n = m.notes[o[k]];
    const double g = grid(static_cast<double>(s0[k]));
    if (!std::isfinite(g)) continue;
    const int64_t want = static_cast<int64_t>(std::llround(static_cast<double>(s0[k]) + strength * (g - static_cast<double>(s0[k]))));
    int64_t lo = std::max<int64_t>(0, n.t0 - lim), hi = std::min<int64_t>(n.t0 + lim, s1[k] - mn);
    if (k > 0) {
      const NoteEdit& p = m.notes[o[k - 1]];
      const bool pJoined = std::llabs(s1[k - 1] - s0[k]) <= touch;
      if (sel[k - 1] || (keepJoined && pJoined && !p.locked)) lo = std::max(lo, n0[k - 1] + mn);
      else lo = std::max(lo, s1[k - 1]);
    }
    if (k + 1 < K && !sel[k + 1]) hi = std::min(hi, s0[k + 1] - mn);
    if (lo > hi) continue;
    n0[k] = gl::clampSafe(want, lo, hi);
  }
  // Ends: a joined note follows the next note's new start; a moved note keeps its length.
  for (size_t k = 0; k < K; ++k) {
    const NoteEdit& n = m.notes[o[k]];
    if (n.locked) continue;
    const bool joined = k + 1 < K && std::llabs(s1[k] - s0[k + 1]) <= touch;
    int64_t e;
    if (joined && keepJoined) e = n0[k + 1];
    else if (sel[k]) e = s1[k] + (n0[k] - s0[k]);
    else continue;
    const int64_t len = std::max<int64_t>(1, n.t1 - n.t0);
    int64_t lo = n0[k] + std::max(mn, (len + 3) / 4), hi = std::min<int64_t>(N, n0[k] + len * 4);
    if (k + 1 < K) hi = std::min(hi, n0[k + 1]);
    lo = std::max(lo, n.t1 - lim), hi = std::min(hi, n.t1 + lim);
    if (lo > hi) continue;
    n1[k] = gl::clampSafe(e, lo, hi);
  }
  int changed = 0;
  for (size_t k = 0; k < K; ++k) {
    NoteEdit& n = m.notes[o[k]];
    if ((n0[k] == s0[k] && n1[k] == s1[k]) || n1[k] - n0[k] < mn) continue;
    n.o0 = n0[k] - n.t0;
    n.o1 = n1[k] - n.t1;
    ++changed;
  }
  return changed;
}

bool moveBorder(Model& m, const std::string& aId, const std::string& bId, int64_t s) {
  const int ia = at(m, aId), ib = at(m, bId);
  if (ia < 0 || ib < 0 || ia == ib) return false;
  NoteEdit& a = m.notes[static_cast<size_t>(ia)];
  NoteEdit& b = m.notes[static_cast<size_t>(ib)];
  const int64_t mn = minLen(m);
  if (a.locked || b.locked || a.t1 != b.t0 || b.t1 - a.t0 < 2 * mn) return false;
  s = gl::clampSafe(s, a.t0 + mn, b.t1 - mn);
  if (s == a.t1) return false;
  const int64_t old = a.t1;
  a.t1 = s;
  b.t0 = s;
  std::vector<CurvePoint> ca;
  for (const CurvePoint& p : a.curve)
    if (p.t <= s - a.t0) ca.push_back(p);
  a.curve = std::move(ca);
  std::vector<CurvePoint> cb;
  for (const CurvePoint& p : b.curve) {
    const int64_t t = p.t + (old - s);
    if (t >= 0 && t <= b.t1 - b.t0) cb.push_back({t, p.st});
  }
  b.curve = std::move(cb);
  return true;
}

int setTransition(Model& m, const std::string& aId, const std::string& bId, float seconds) {
  if (!std::isfinite(seconds)) return 0;
  seconds = std::clamp(seconds, 0.f, 1.f);
  int k = 0;
  for (const auto& [id, out] : {std::pair<const std::string*, bool>{&aId, true}, std::pair<const std::string*, bool>{&bId, false}}) {
    const int ix = at(m, *id);
    if (ix < 0) continue;
    NoteEdit& n = m.notes[static_cast<size_t>(ix)];
    float& f = out ? n.glideOut : n.glideIn;
    if (!n.locked && f != seconds) f = seconds, ++k;
  }
  return k;
}

// ---------------------------------------------------------------- level ----
int evenLevels(Model& m, const std::vector<std::string>& ids, double amount, const std::function<double(const NoteEdit&)>& levelOf) {
  if (!levelOf || !std::isfinite(amount)) return 0;
  amount = std::clamp(amount, 0.0, 1.0);
  auto use = [&](const NoteEdit& n, double& l) {
    if (!picked(ids, n.id) || n.locked || !n.on || n.noise) return false;
    l = levelOf(n);
    return std::isfinite(l) && l > -90;
  };
  double sum = 0, l = 0;
  int cnt = 0;
  for (const NoteEdit& n : m.notes)
    if (use(n, l)) sum += l + n.gainDb, ++cnt;
  if (cnt < 2 || amount <= 0) return 0;
  const double mean = sum / cnt;
  int k = 0;
  for (NoteEdit& n : m.notes) {
    if (!use(n, l)) continue;
    const float v = static_cast<float>(std::clamp(static_cast<double>(n.gainDb) + amount * (mean - (l + n.gainDb)), -60.0, 12.0));
    if (std::fabs(v - n.gainDb) > 1e-4f) n.gainDb = v, ++k;
  }
  return k;
}

double noteLevelDb(const MelodicAnalysis& a, const NoteEdit& n) {
  if (a.hop <= 0 || a.levelDb.empty()) return -120;
  const int64_t f0 = std::max<int64_t>(0, n.t0 / a.hop), f1 = std::min<int64_t>(static_cast<int64_t>(a.levelDb.size()), (n.t1 + a.hop - 1) / a.hop);
  double e = 0;
  int64_t c = 0;
  for (int64_t f = f0; f < f1; ++f) e += std::pow(10.0, a.levelDb[static_cast<size_t>(f)] / 10.0), ++c;
  return c ? 10.0 * std::log10(e / static_cast<double>(c) + 1e-14) : -120.0;
}

// ---------------------------------------------------------------- humanize ----
namespace {
// A number in [-1, 1] from a note id, a seed and a salt (FNV-1a, then a mix): the same on every peer.
double noise1(const std::string& id, uint64_t seed, uint64_t salt) {
  uint64_t h = 1469598103934665603ull ^ (seed * 0x9E3779B97F4A7C15ull) ^ salt;
  for (unsigned char c : id) h = (h ^ c) * 1099511628211ull;
  h ^= h >> 33, h *= 0xff51afd7ed558ccdull, h ^= h >> 33, h *= 0xc4ceb9fe1a85ec53ull, h ^= h >> 33;
  return static_cast<double>(h >> 11) / static_cast<double>(1ull << 53) * 2.0 - 1.0;
}
}  // namespace

int humanize(Model& m, const std::vector<std::string>& ids, double cents, double ms, uint64_t seed) {
  if (!std::isfinite(cents) || !std::isfinite(ms)) return 0;
  cents = std::clamp(cents, 0.0, 100.0), ms = std::clamp(ms, 0.0, 100.0);
  int k = 0;
  for (const std::string& id : existing(m, ids)) {
    const int ix = at(m, id);
    if (ix < 0) continue;
    NoteEdit& n = m.notes[static_cast<size_t>(ix)];
    if (n.locked || !n.on || n.noise) continue;
    bool ch = false;
    if (cents > 0) {
      const float v = static_cast<float>(std::clamp(static_cast<double>(n.pitch) + noise1(id, seed, 1) * cents / 100.0, 0.0, 127.0));
      if (v != n.pitch) n.pitch = v, ch = true;
    }
    if (ms > 0) {
      const int64_t d = static_cast<int64_t>(std::llround(noise1(id, seed, 2) * ms * 0.001 * sr(m)));
      if (d && moveTime(m, {id}, d)) ch = true;
    }
    k += ch ? 1 : 0;
  }
  return k;
}

// ---------------------------------------------------------------- segmentation ----
std::string mintId(const Model& m, uint64_t site) {
  const std::string pre = idBase36(site) + ".";
  uint64_t top = 0;
  for (const NoteEdit& n : m.notes) {
    if (n.id.compare(0, pre.size(), pre) != 0) continue;
    const uint64_t v = std::strtoull(n.id.c_str() + pre.size(), nullptr, 36);
    top = std::max(top, v);
  }
  return pre + idBase36(top + 1);
}

bool split(Model& m, const std::string& id, int64_t s, const std::string& newId) {
  const int ix = at(m, id);
  if (ix < 0 || newId.empty() || m.index(newId) >= 0 || m.notes.size() >= kMaxNotes) return false;
  NoteEdit& n = m.notes[static_cast<size_t>(ix)];
  if (n.locked || s - n.t0 < minLen(m) || n.t1 - s < minLen(m)) return false;
  NoteEdit b = n;
  b.id = newId;
  b.extra = Json();
  const double u = static_cast<double>(s - n.t0) / static_cast<double>(n.t1 - n.t0);
  const int64_t om = static_cast<int64_t>(std::llround(static_cast<double>(n.o0) + u * static_cast<double>(n.o1 - n.o0)));
  b.t0 = s;
  b.o0 = om;
  n.t1 = s;
  n.o1 = om;
  // drawn offsets follow their time; each part gets the interpolated value at the cut
  if (!n.curve.empty()) {
    const int64_t cut = s - n.t0;
    std::vector<CurvePoint> left, right;
    float atCut = n.curve.front().st;
    for (size_t i = 0; i < n.curve.size(); ++i) {
      const CurvePoint& p = n.curve[i];
      if (p.t <= cut) atCut = p.st;
      if (p.t < cut) left.push_back(p);
      else right.push_back({p.t - cut, p.st});
      if (i + 1 < n.curve.size() && p.t < cut && n.curve[i + 1].t > cut) {
        const double w = static_cast<double>(cut - p.t) / static_cast<double>(n.curve[i + 1].t - p.t);
        atCut = static_cast<float>(p.st + w * (n.curve[i + 1].st - p.st));
      }
    }
    if (!left.empty() && left.back().t != cut) left.push_back({cut, atCut});
    if (!right.empty() && right.front().t != 0) right.insert(right.begin(), {0, atCut});
    n.curve = std::move(left);
    b.curve = std::move(right);
  }
  // the fades belong to the outer edges
  n.fadeOut = 0;
  b.fadeIn = 0;
  m.notes.insert(m.notes.begin() + ix + 1, std::move(b));
  return true;
}

std::string nextNote(const Model& m, const std::string& id) {
  const int ix = at(m, id);
  if (ix < 0) return {};
  const NoteEdit& n = m.notes[static_cast<size_t>(ix)];
  const NoteEdit* best = nullptr;
  for (const NoteEdit& x : m.notes)
    if (&x != &n && x.t0 >= n.t1 - 1 && (!best || x.t0 < best->t0 || (x.t0 == best->t0 && x.id < best->id))) best = &x;
  return best ? best->id : std::string();
}

bool join(Model& m, const std::string& aId, const std::string& bId) {
  const int ia = at(m, aId), ib = at(m, bId);
  if (ia < 0 || ib < 0 || ia == ib || nextNote(m, aId) != bId) return false;
  NoteEdit& a = m.notes[static_cast<size_t>(ia)];
  const NoteEdit b = m.notes[static_cast<size_t>(ib)];
  if (a.locked || b.locked) return false;
  const double la = static_cast<double>(std::max<int64_t>(1, a.t1 - a.t0)), lb = static_cast<double>(std::max<int64_t>(1, b.t1 - b.t0));
  const float origA = a.orig;
  a.orig = static_cast<float>((a.orig * la + b.orig * lb) / (la + lb));
  if (a.pitch == origA) a.pitch = a.orig;  // an unedited note stays unedited
  const int64_t shift = b.t0 - a.t0;
  for (const CurvePoint& p : b.curve)  // (a split leaves both parts a point at the cut: keep one)
    if (a.curve.empty() || p.t + shift > a.curve.back().t) a.curve.push_back({p.t + shift, p.st});
  a.t1 = b.t1;
  a.o1 = b.o1;
  a.fadeOut = b.fadeOut;
  a.glideOut = b.glideOut;
  m.notes.erase(m.notes.begin() + ib);
  return true;
}

// ---------------------------------------------------------------- on / reset ----
int setOn(Model& m, const std::vector<std::string>& ids, bool on) {
  int k = 0;
  for (NoteEdit& n : m.notes)
    if (picked(ids, n.id) && !n.locked && n.on != on) n.on = on, ++k;
  return k;
}

int reset(Model& m, const std::vector<std::string>& ids) {
  int k = 0;
  for (NoteEdit& n : m.notes) {
    if (!picked(ids, n.id) || n.locked) continue;
    NoteEdit d;
    d.id = n.id, d.t0 = n.t0, d.t1 = n.t1, d.orig = n.orig, d.pitch = n.orig, d.extra = n.extra;
    d.on = n.on, d.noise = n.noise, d.octave = n.octave, d.locked = n.locked;
    NoteEdit probe = n;  // neutral() also asks for on and not noise, which a reset keeps
    probe.on = true, probe.noise = false;
    if (!probe.neutral() || n.glideIn != 0 || n.glideOut != 0 || n.vibDepth != 0 || n.vibOnset != 0) ++k;
    n = d;
  }
  return k;
}

const char* aspectName(Aspect a) {
  switch (a) {
    case Aspect::Pitch: return "pitch";
    case Aspect::Timing: return "timing";
    case Aspect::Level: return "level";
    case Aspect::Formant: return "formant";
    default: return "all";
  }
}

bool parseAspect(const std::string& s, Aspect& out) {
  for (int i = 0; i < static_cast<int>(Aspect::Count); ++i)
    if (s == aspectName(static_cast<Aspect>(i))) {
      out = static_cast<Aspect>(i);
      return true;
    }
  return false;
}

int resetAspect(Model& m, const std::vector<std::string>& ids, Aspect a) {
  if (a == Aspect::All) return reset(m, ids);
  int k = 0;
  for (NoteEdit& n : m.notes) {
    if (!picked(ids, n.id) || n.locked) continue;
    const EditSet before = copyEdits(n);
    const float p0 = n.pitch;
    const int64_t a0 = n.o0, a1 = n.o1;
    const size_t c0 = n.curve.size();
    switch (a) {
      case Aspect::Pitch:
        n.pitch = n.orig, n.drift = 1, n.vib = 1, n.vibStart = 1, n.vibEnd = 1, n.vibRate = 0, n.vibDepth = 0, n.vibOnset = 0;
        n.glideIn = 0, n.glideOut = 0, n.curve.clear();
        break;
      case Aspect::Timing: n.o0 = 0, n.o1 = 0; break;
      case Aspect::Level: n.gainDb = 0, n.fadeIn = 0, n.fadeOut = 0, n.trem = 0, n.consDb = 0, n.breathDb = 0; break;
      case Aspect::Formant: n.formant = 0; break;
      default: break;
    }
    const EditSet after = copyEdits(n);
    if (std::memcmp(&before, &after, sizeof before) != 0 || p0 != n.pitch || a0 != n.o0 || a1 != n.o1 || c0 != n.curve.size()) ++k;
  }
  return k;
}

// ---------------------------------------------------------------- copy / paste edits ----
EditSet copyEdits(const NoteEdit& n) {
  EditSet e;
  e.drift = n.drift, e.vib = n.vib, e.vibStart = n.vibStart, e.vibEnd = n.vibEnd, e.vibRate = n.vibRate, e.vibDepth = n.vibDepth, e.vibOnset = n.vibOnset;
  e.trem = n.trem, e.formant = n.formant, e.gainDb = n.gainDb, e.fadeIn = n.fadeIn, e.fadeOut = n.fadeOut, e.glideIn = n.glideIn, e.glideOut = n.glideOut;
  e.consDb = n.consDb, e.breathDb = n.breathDb;
  return e;
}

int pasteEdits(Model& m, const std::vector<std::string>& ids, const EditSet& e) {
  int k = 0;
  for (NoteEdit& n : m.notes) {
    if (!picked(ids, n.id) || n.locked) continue;
    const EditSet before = copyEdits(n);
    n.drift = std::clamp(e.drift, 0.f, 2.f), n.vib = std::clamp(e.vib, 0.f, 2.f), n.vibStart = std::clamp(e.vibStart, 0.f, 2.f), n.vibEnd = std::clamp(e.vibEnd, 0.f, 2.f);
    n.vibRate = e.vibRate > 0 ? std::clamp(e.vibRate, 1.f, 12.f) : 0.f, n.vibDepth = std::clamp(e.vibDepth, 0.f, 3.f), n.vibOnset = std::clamp(e.vibOnset, 0.f, 10.f);
    n.trem = std::clamp(e.trem, 0.f, 1.f), n.formant = std::clamp(e.formant, -12.f, 12.f), n.gainDb = std::clamp(e.gainDb, -60.f, 12.f);
    n.fadeIn = std::clamp(e.fadeIn, 0.f, 10.f), n.fadeOut = std::clamp(e.fadeOut, 0.f, 10.f), n.glideIn = std::clamp(e.glideIn, 0.f, 1.f), n.glideOut = std::clamp(e.glideOut, 0.f, 1.f);
    n.consDb = std::clamp(e.consDb, -60.f, 12.f), n.breathDb = std::clamp(e.breathDb, -60.f, 12.f);
    const EditSet after = copyEdits(n);
    if (std::memcmp(&before, &after, sizeof before) != 0) ++k;
  }
  return k;
}

namespace {
struct EditKey {
  const char* key;
  float EditSet::*f;
  float def;
};
const EditKey kEditKeys[] = {{"dr", &EditSet::drift, 1},   {"vb", &EditSet::vib, 1},      {"vs", &EditSet::vibStart, 1}, {"ve", &EditSet::vibEnd, 1},
                             {"vr", &EditSet::vibRate, 0}, {"vd", &EditSet::vibDepth, 0}, {"vo", &EditSet::vibOnset, 0}, {"tr", &EditSet::trem, 0},
                             {"f", &EditSet::formant, 0},  {"gn", &EditSet::gainDb, 0},   {"fi", &EditSet::fadeIn, 0},   {"fo", &EditSet::fadeOut, 0},
                             {"gi", &EditSet::glideIn, 0}, {"go", &EditSet::glideOut, 0}, {"cs", &EditSet::consDb, 0},   {"br", &EditSet::breathDb, 0}};
}  // namespace

Json editSetToJson(const EditSet& e) {
  Json j = Json::makeObject();
  for (const EditKey& k : kEditKeys)
    if (e.*(k.f) != k.def) j.object[k.key] = Json::makeNumber(static_cast<double>(e.*(k.f)));
  return j;
}

bool editSetFromJson(const Json& j, EditSet& e) {
  if (!j.is(Json::Type::Object)) return false;
  e = EditSet{};
  for (const EditKey& k : kEditKeys) {
    const double v = j.num(k.key, k.def);
    if (std::isfinite(v)) e.*(k.f) = static_cast<float>(v);
  }
  return true;
}

// ---------------------------------------------------------------- selection helpers ----
std::vector<std::string> samePitch(const Model& m, const std::string& id) {
  std::vector<std::string> out;
  const int ix = at(m, id);
  if (ix < 0) return out;
  const long p = std::lround(targetCentre(m, m.notes[static_cast<size_t>(ix)]));
  for (const NoteEdit& n : m.notes)
    if (n.on && !n.noise && std::lround(targetCentre(m, n)) == p) out.push_back(n.id);
  return out;
}

std::vector<std::string> notesAfter(const Model& m, const std::string& id) {
  std::vector<std::string> out;
  const int ix = at(m, id);
  if (ix < 0) return out;
  const double s = outStart(m.notes[static_cast<size_t>(ix)]);
  for (const NoteEdit& n : m.notes)
    if (n.on && !n.noise && outStart(n) >= s) out.push_back(n.id);
  return out;
}

std::vector<std::string> notesBefore(const Model& m, const std::string& id) {
  std::vector<std::string> out;
  const int ix = at(m, id);
  if (ix < 0) return out;
  const double s = outStart(m.notes[static_cast<size_t>(ix)]);
  for (const NoteEdit& n : m.notes)
    if (n.on && !n.noise && outStart(n) <= s) out.push_back(n.id);
  return out;
}

std::vector<std::string> offPitch(const Model& m, double cents, Snap s, const ChordAt& chordAt) {
  std::vector<std::string> out;
  if (s == Snap::Off) s = Snap::Semitone;
  for (const NoteEdit& n : m.notes) {
    if (!n.on || n.noise) continue;
    const double p = targetCentre(m, n);
    if (std::fabs(p - snapPitch(m, n, p, s, chordAt)) * 100.0 > cents) out.push_back(n.id);
  }
  return out;
}

// ---------------------------------------------------------------- consonants ----
std::string spanOwner(const Model& m, const ConsonantSpan& cs) {
  // As the renderer reads it (CurveRender.cpp, consonant and breath spans): notes at least 5 ms long,
  // not noise; the first one starting at or after the span's end and within half a second owns it,
  // unless the span sits nearer the end of the note before (a final consonant).
  const double rate = sr(m);
  const int64_t kC = 32, mn = static_cast<int64_t>(0.005 * rate);  // (kC: the renderer's control hop)
  const NoteEdit* prev = nullptr;
  for (const NoteEdit& n : m.notes) {
    if (n.noise || n.t1 - n.t0 < mn) continue;
    if (n.t0 >= cs.end - kC) {
      if (static_cast<double>(n.t0 - cs.end) < 0.5 * rate) {
        if (prev && prev->t1 <= cs.start + kC && cs.start - prev->t1 < n.t0 - cs.end) return prev->id;
        return n.id;
      }
      return {};
    }
    prev = &n;
  }
  if (prev && prev->t1 <= cs.start + kC) return prev->id;
  return {};
}

bool setReference(Model& m, double hz) {
  if (!std::isfinite(hz)) return false;
  hz = std::clamp(hz, 400.0, 480.0);
  if (m.g.ref == hz) return false;
  m.g.ref = hz;
  return true;
}

// ---------------------------------------------------------------- scale ----
void setScale(Model& m, int key, bool minor, uint16_t mask) {
  m.g.key = ((key % 12) + 12) % 12;
  m.g.minor = minor;
  m.g.mask = static_cast<uint16_t>(mask & 0xFFF);
  if (!m.g.mask) m.g.mask = 0xFFF;
}

const std::vector<ScaleDef>& scales() {
  // pitch classes relative to the root (bit 0 = the root)
  static const std::vector<ScaleDef> v = {
      {"Major", 0xAB5, false},           {"Minor", 0x5AD, true},          {"Harmonic minor", 0x9AD, true}, {"Melodic minor", 0xAAD, true},
      {"Dorian", 0x6AD, true},           {"Phrygian", 0x5AB, true},       {"Lydian", 0xAD5, false},        {"Mixolydian", 0x6B5, false},
      {"Major pentatonic", 0x295, false}, {"Minor pentatonic", 0x4A9, true}, {"Blues", 0x4E9, true},       {"Chromatic", 0xFFF, false},
  };
  return v;
}

int scaleIndex(uint16_t mask) {
  const auto& v = scales();
  for (size_t i = 0; i < v.size(); ++i)
    if (v[i].mask == (mask & 0xFFF)) return static_cast<int>(i);
  return -1;
}

// ---------------------------------------------------------------- reading ----
std::vector<std::string> existing(const Model& m, const std::vector<std::string>& ids) {
  std::vector<std::string> out;
  for (const NoteEdit& n : m.notes)
    if (picked(ids, n.id)) out.push_back(n.id);
  return out;
}

std::string noteAtSource(const Model& m, double s, bool withDeleted) {
  for (const NoteEdit& n : m.notes)
    if ((n.on || withDeleted) && !n.noise && s >= outStart(n) && s < outEnd(n)) return n.id;
  return {};
}

std::string pitchName(double midi, bool cents) {
  static const char* const k[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  if (!std::isfinite(midi)) midi = 60;
  const int r = static_cast<int>(std::lround(std::clamp(midi, 0.0, 127.0)));
  std::string s = std::string(k[r % 12]) + std::to_string(r / 12 - 1);
  if (cents) {
    const int ct = static_cast<int>(std::lround((midi - r) * 100.0));
    char b[16];
    std::snprintf(b, sizeof b, " %+d ct", ct);
    s += b;
  }
  return s;
}

}  // namespace gl::pitch::scribe::edit
