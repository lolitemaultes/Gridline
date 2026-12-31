// Gridline - Scribe renderer (K-84 phase 3). See CurveRender.h for the signal path.
#include "CurveRender.h"
#include <signalsmith-stretch/signalsmith-stretch.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "AnalysisFile.h"  // fnv1a64
#include "FrozenEngines.h"
#include "ScribeEngine.h"
#include "PolyRender.h"
#include "ScribePool.h"
#include "Kernel.h"
#include "Yin.h"  // kPi
#include "../../core/ClampSafe.h"

namespace gl::pitch {

namespace {

constexpr int kC = 32;  // control hop (source samples)
constexpr long kSeed = 0x73637269;
using Spectral = signalsmith::stretch::SignalsmithStretch<float>;

struct Run {
  size_t first = 0, last = 0;  // mark indices, inclusive
  int64_t a = 0, b = 0;        // first and last mark
};
struct Anchor {
  double s = 0, o = 0;
};
struct Seg {
  int64_t s0 = 0, s1 = 0;  // source boundaries
  int64_t o0 = 0, o1 = 0;  // output boundaries (current model)
  uint64_t hash = 0;
  bool done = false, neutral = true;
  std::vector<std::vector<float>> le, re;  // the render around o0 and around o1 (2 * kX frames each)
};
struct Grain {
  double t = 0, src = 0, g = 1;
  double hl = 0, hr = 0;                  // support either side (output frames)
  double lf = 0, lr = 0, rf = 0, rr = 0;  // window: flat part and ramp, left and right
  bool gap = false;
};

double midiHz(double m, double a4) { return a4 * std::exp2((m - 69.0) / 12.0); }
float dbLin(double db) { return db <= -60 ? 0.f : static_cast<float>(std::pow(10.0, db / 20.0)); }
double rc(double u) {  // raised cosine 0..1 over u in [0, 1]
  u = std::clamp(u, 0.0, 1.0);
  return 0.5 - 0.5 * std::cos(kPi * u);
}
double sideW(double a, double flat, double ramp) {
  if (a <= flat) return 1.0;
  if (ramp > 0 && a < flat + ramp) return 0.5 + 0.5 * std::cos(kPi * (a - flat) / ramp);
  return 0.0;
}

// Input view for Signalsmith: channels of the source from `offset`, silence outside.
struct PadIn {
  const std::vector<std::vector<float>>* x;
  int64_t n, offset;
  struct Ch {
    const float* p;
    int64_t n, offset;
    float operator[](int i) const {
      const int64_t k = offset + i;
      return k >= 0 && k < n ? p[k] : 0.0f;
    }
  };
  Ch operator[](int c) const { return Ch{(*x)[static_cast<size_t>(c)].data(), n, offset}; }
};
struct OutV {
  std::vector<std::vector<float>>* y;
  int64_t offset;
  struct Ch {
    float* p;
    float& operator[](int i) const { return p[i]; }
  };
  Ch operator[](int c) const { return Ch{(*y)[static_cast<size_t>(c)].data() + offset}; }
};

}  // namespace

std::string takeKey(const scribe::Model& m, double outRate) {
  const std::string body = jsonCompact(scribe::toJson(m));
  uint64_t h = fnv1a64(body.data(), body.size());
  h = fnv1a64(m.src.id.data(), m.src.id.size(), h);
  h = fnv1a64(m.ana.hash.data(), m.ana.hash.size(), h);
  const uint32_t v = scribe::rendererFor(m);  // K-470 K1: the model's own renderer (1: the key as before 1.1)
  h = fnv1a64(&v, sizeof v, h);
  h = fnv1a64(&outRate, sizeof outRate, h);
  if (m.g.songKey >= 0) {  // K-477 H5: a take on the song's key (only then: every other key is as before)
    const int32_t sk[2] = {m.g.songKey, m.g.songMask};
    h = fnv1a64(sk, sizeof sk, h);
  }
  char buf[17];
  std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
  return buf;
}

struct CurveRenderer::Impl {
  std::shared_ptr<const std::vector<std::vector<float>>> audio;
  std::shared_ptr<const MelodicAnalysis> an;
  RenderOptions opt;
  double sr = 48000, a4 = 440;
  int nch = 0;
  int64_t N = 0;
  int kX = 192, M = 1920;
  double uv = 240;
  std::vector<int64_t> marks;
  std::vector<Run> runs;
  std::vector<int64_t> cuts;
  scribe::Model model;
  std::vector<float> shift, fmt, gain;
  std::vector<Anchor> map;
  bool identity = true;
  std::vector<int> anNote;
  std::vector<float> conf;
  std::vector<char> fb;
  std::vector<Seg> segs;
  std::vector<std::vector<float>> take;
  int lastR = 0, lastC = 0;

  // ---------------------------------------------------------------- analysis access
  double f0At(double s) const { return an->pitchAt(static_cast<int64_t>(std::llround(s))); }
  double centreAt(double s) const {
    const auto& c = an->centre;
    if (c.empty() || an->hop <= 0) return 0;
    const double fi = s / an->hop;
    const int64_t i = static_cast<int64_t>(std::floor(fi));
    if (i < 0 || i + 1 >= static_cast<int64_t>(c.size())) return 0;
    const float a = c[static_cast<size_t>(i)], b = c[static_cast<size_t>(i + 1)];
    if (a <= 0 || b <= 0) return a > 0 ? a : b;
    return a + (b - a) * (fi - static_cast<double>(i));
  }
  // ---------------------------------------------------------------- map
  double srcAt(double o) const {
    if (identity || map.size() < 2) return o;
    if (o <= map.front().o) return map.front().s + (o - map.front().o);
    if (o >= map.back().o) return map.back().s + (o - map.back().o);
    auto it = std::upper_bound(map.begin(), map.end(), o, [](double v, const Anchor& a) { return v < a.o; });
    const Anchor& b = *it;
    const Anchor& a = *(it - 1);
    return b.o > a.o ? a.s + (b.s - a.s) * (o - a.o) / (b.o - a.o) : a.s;
  }
  double outAt(double s) const {
    if (identity || map.size() < 2) return s;
    if (s <= map.front().s) return map.front().o + (s - map.front().s);
    if (s >= map.back().s) return map.back().o + (s - map.back().s);
    auto it = std::upper_bound(map.begin(), map.end(), s, [](double v, const Anchor& a) { return v < a.s; });
    const Anchor& b = *it;
    const Anchor& a = *(it - 1);
    return b.s > a.s ? a.o + (b.o - a.o) * (s - a.s) / (b.s - a.s) : a.o;
  }
  // ---------------------------------------------------------------- controls
  float ctl(const std::vector<float>& v, double s, float dflt) const {
    if (v.empty()) return dflt;
    const double fi = std::max(0.0, s) / kC;
    const size_t i = std::min(static_cast<size_t>(fi), v.size() - 2);
    const double u = std::min(1.0, fi - static_cast<double>(i));
    return static_cast<float>(v[i] + (v[i + 1] - v[i]) * u);
  }
  int runAt(double s) const {
    if (runs.empty()) return -1;
    auto it = std::upper_bound(runs.begin(), runs.end(), s, [](double v, const Run& r) { return v < static_cast<double>(r.a); });
    if (it == runs.begin()) return -1;
    const Run& r = *(it - 1);
    return s <= static_cast<double>(r.b) ? static_cast<int>(it - 1 - runs.begin()) : -1;
  }
  int nextRun(double s) const {
    auto it = std::upper_bound(runs.begin(), runs.end(), s, [](double v, const Run& r) { return v < static_cast<double>(r.a); });
    return it == runs.end() ? -1 : static_cast<int>(it - runs.begin());
  }
  size_t nearestMark(const Run& r, double s) const {
    auto b = marks.begin() + static_cast<long>(r.first), e = marks.begin() + static_cast<long>(r.last) + 1;
    auto it = std::lower_bound(b, e, static_cast<int64_t>(std::ceil(s)));
    size_t i = static_cast<size_t>(it - marks.begin());
    if (i > r.last) i = r.last;
    if (i > r.first && std::fabs(static_cast<double>(marks[i - 1]) - s) <= std::fabs(static_cast<double>(marks[i]) - s)) --i;
    return i;
  }

  void prepareMarks() {
    marks = an->marks;
    runs.clear();
    const double tmax = sr / std::max(20.0, an->settings.fminHz) * 1.6;
    size_t i = 0;
    while (i < marks.size()) {
      Run r;
      r.first = i;
      while (i + 1 < marks.size()) {
        const double d = static_cast<double>(marks[i + 1] - marks[i]);
        const double prev = i > r.first ? static_cast<double>(marks[i] - marks[i - 1]) : d;
        const double mid = 0.5 * static_cast<double>(marks[i] + marks[i + 1]);
        if (d > tmax || d > 1.6 * prev || d < 0.6 * prev || f0At(mid) <= 0) break;
        ++i;
      }
      r.last = i;
      r.a = marks[r.first], r.b = marks[r.last];
      if (r.last > r.first) runs.push_back(r);
      ++i;
    }
  }
  void prepareCuts() {
    cuts.clear();
    const auto& f = an->f0;
    const int hop = std::max(1, an->hop);
    const int64_t minRun = static_cast<int64_t>(0.05 * sr / hop) + 1;
    const int64_t minSeg = static_cast<int64_t>(0.1 * sr);
    int64_t i = 0, last = 0;
    const int64_t F = static_cast<int64_t>(f.size());
    while (i < F) {
      while (i < F && f[static_cast<size_t>(i)] > 0) ++i;
      const int64_t a = i;
      while (i < F && f[static_cast<size_t>(i)] <= 0) ++i;
      if (i - a < minRun) continue;
      const int64_t c = (a + i) / 2 * hop;
      // keep it clear of marks (a grain's tail) and of the ends
      if (c < M || c > N - M || c - last < minSeg) continue;
      if (runAt(static_cast<double>(c)) >= 0) continue;
      cuts.push_back(c);
      last = c;
    }
    if (!cuts.empty() && N - cuts.back() < minSeg) cuts.pop_back();
    segs.assign(cuts.size() + 1, Seg{});
    for (size_t k = 0; k < segs.size(); ++k) {
      segs[k].s0 = k == 0 ? 0 : cuts[k - 1];
      segs[k].s1 = k == cuts.size() ? N : cuts[k];
    }
  }

  // ---------------------------------------------------------------- model -> controls
  void buildControls() {
    const size_t K = static_cast<size_t>(N / kC + 3);
    const scribe::Globals& g = model.g;
    shift.assign(K, 0.f);
    fmt.assign(K, g.formant);
    gain.assign(K, 1.f);
    const auto& notes = model.notes;
    const int64_t minLen = static_cast<int64_t>(0.005 * sr);
    std::vector<size_t> act;
    for (size_t i = 0; i < notes.size(); ++i)
      if (!notes[i].noise && notes[i].t1 - notes[i].t0 >= minLen) act.push_back(i);
    // analysis notes under each model note (most overlap)
    anNote.assign(notes.size(), -1);
    for (size_t i = 0; i < notes.size(); ++i) {
      int64_t best = 0;
      for (size_t k = 0; k < an->notes.size(); ++k) {
        const int64_t ov = std::min(notes[i].t1, an->notes[k].end) - std::max(notes[i].t0, an->notes[k].start);
        if (ov > best) best = ov, anNote[i] = static_cast<int>(k);
      }
    }
    const double Wauto = std::max(0.03, static_cast<double>(g.glide)) * sr;
    const double legato = 0.01 * sr;
    for (size_t ai = 0; ai < act.size(); ++ai) {
      const scribe::NoteEdit& n = notes[act[ai]];
      const scribe::NoteEdit* p = ai > 0 ? &notes[act[ai - 1]] : nullptr;
      const scribe::NoteEdit* q = ai + 1 < act.size() ? &notes[act[ai + 1]] : nullptr;
      const double len = static_cast<double>(n.t1 - n.t0);
      double ia, ib, oa, ob;
      if (p && static_cast<double>(n.t0 - p->t1) < legato) {
        double W = std::max({Wauto, static_cast<double>(p->glideOut) * sr, static_cast<double>(n.glideIn) * sr});
        W = std::min(W, 0.9 * std::min(len, static_cast<double>(p->t1 - p->t0)));
        const double mid = 0.5 * static_cast<double>(p->t1 + n.t0);
        ia = mid - W / 2, ib = mid + W / 2;
      } else {
        const double gap = p ? static_cast<double>(n.t0 - p->t1) : static_cast<double>(n.t0);
        const double w = std::min(std::max(Wauto, static_cast<double>(n.glideIn) * sr), gap / 2);
        ia = static_cast<double>(n.t0) - w, ib = static_cast<double>(n.t0);
      }
      if (q && static_cast<double>(q->t0 - n.t1) < legato) {
        double W = std::max({Wauto, static_cast<double>(n.glideOut) * sr, static_cast<double>(q->glideIn) * sr});
        W = std::min(W, 0.9 * std::min(len, static_cast<double>(q->t1 - q->t0)));
        const double mid = 0.5 * static_cast<double>(n.t1 + q->t0);
        oa = mid - W / 2, ob = mid + W / 2;
      } else {
        const double gap = q ? static_cast<double>(q->t0 - n.t1) : static_cast<double>(N - n.t1);
        const double w = std::min(std::max(Wauto, static_cast<double>(n.glideOut) * sr), gap / 2);
        oa = static_cast<double>(n.t1), ob = static_cast<double>(n.t1) + w;
      }
      auto env = [&](double s) {
        if (s < ia || s > ob) return 0.0;
        if (s < ib) return ib > ia ? rc((s - ia) / (ib - ia)) : 1.0;
        if (s > oa) return ob > oa ? 1.0 - rc((s - oa) / (ob - oa)) : 1.0;
        return 1.0;
      };
      const int an_ = anNote[act[ai]];
      const Note* A = an_ >= 0 ? &an->notes[static_cast<size_t>(an_)] : nullptr;
      const double P = scribe::targetCentre(model, n);
      const double base = P - n.orig;
      const double keep = static_cast<double>(n.drift) * g.steady;
      const double synthDepth = n.vibDepth > 0 ? n.vibDepth : (A && A->vibDepth > 0 ? A->vibDepth : 0.3);
      const bool pitchNeutral = n.on && base == 0 && keep == 1 && n.vib == 1 && n.vibStart == 1 && n.vibEnd == 1 && n.vibRate == 0 && n.curve.empty();
      const int64_t k0 = std::max<int64_t>(0, static_cast<int64_t>(std::floor(ia / kC))), k1 = std::min<int64_t>(static_cast<int64_t>(K) - 1, static_cast<int64_t>(std::ceil(ob / kC)));
      for (int64_t k = k0; k <= k1; ++k) {
        const double s = static_cast<double>(k * kC);
        const double e = env(s);
        if (e <= 0) continue;
        if (n.formant != 0) fmt[static_cast<size_t>(k)] += static_cast<float>(e * n.formant);
        if (pitchNeutral || !n.on) continue;
        double v = base;
        const double F = f0At(s);
        double Cn = centreAt(s);
        if (F > 0) {
          if (Cn <= 0) Cn = F;
          v += (keep - 1.0) * (Cn - n.orig);
          const double u = std::clamp((s - static_cast<double>(n.t0)) / std::max(1.0, len), 0.0, 1.0);
          const double shape = n.vibStart + (n.vibEnd - n.vibStart) * u;
          if (n.vibRate > 0) {
            const double ts = (s - static_cast<double>(n.t0)) / sr;
            const double on = std::clamp((ts - n.vibOnset) / 0.15, 0.0, 1.0);
            v += -(F - Cn) + synthDepth * n.vib * shape * on * std::sin(2.0 * kPi * n.vibRate * ts);
          } else {
            v += (n.vib * shape - 1.0) * (F - Cn);
          }
        }
        if (!n.curve.empty()) {
          const double rel = s - static_cast<double>(n.t0);
          const auto& c = n.curve;
          const double ramp = 0.01 * sr;
          double cv = 0;
          if (rel < static_cast<double>(c.front().t)) cv = c.front().st * (1.0 - std::min(1.0, (static_cast<double>(c.front().t) - rel) / ramp));
          else if (rel > static_cast<double>(c.back().t)) cv = c.back().st * (1.0 - std::min(1.0, (rel - static_cast<double>(c.back().t)) / ramp));
          else
            for (size_t j = 0; j + 1 < c.size(); ++j)
              if (rel <= static_cast<double>(c[j + 1].t)) {
                const double sp = static_cast<double>(c[j + 1].t - c[j].t);
                cv = c[j].st + (c[j + 1].st - c[j].st) * (sp > 0 ? (rel - static_cast<double>(c[j].t)) / sp : 0.0);
                break;
              }
          if (c.size() == 1 && rel >= static_cast<double>(c[0].t)) cv = c[0].st * (1.0 - std::min(1.0, (rel - static_cast<double>(c[0].t)) / ramp));
          v += cv;
        }
        shift[static_cast<size_t>(k)] += static_cast<float>(e * std::clamp(v, -24.0, 24.0));
      }
      // level
      const bool levelNeutral = n.on && n.gainDb == 0 && n.fadeIn == 0 && n.fadeOut == 0 && n.trem == 0;
      if (!levelNeutral) {
        const double edge = (n.on ? 0.005 : 0.01) * sr;
        const double t0 = static_cast<double>(n.t0), t1 = static_cast<double>(n.t1);
        const double lv = n.on ? dbLin(n.gainDb) : 0.0;
        const double tremRate = n.vibRate > 0 ? n.vibRate : (A && A->vibRate > 0 ? A->vibRate : 5.5);
        const int64_t g0 = std::max<int64_t>(0, static_cast<int64_t>(std::floor((t0 - edge) / kC)));
        const int64_t g1 = std::min<int64_t>(static_cast<int64_t>(K) - 1, static_cast<int64_t>(std::ceil((t1 + edge) / kC)));
        for (int64_t k = g0; k <= g1; ++k) {
          const double s = static_cast<double>(k * kC);
          const double e = std::min(rc((s - (t0 - edge / 2)) / edge), 1.0 - rc((s - (t1 - edge / 2)) / edge));
          if (e <= 0) continue;
          double v = lv;
          if (n.on) {
            if (n.fadeIn > 0) v *= std::clamp((s - t0) / (n.fadeIn * sr), 0.0, 1.0);
            if (n.fadeOut > 0) v *= std::clamp((t1 - s) / (n.fadeOut * sr), 0.0, 1.0);
            if (n.trem > 0) v *= 1.0 - n.trem * 0.5 * (1.0 + std::sin(2.0 * kPi * tremRate * (s - t0) / sr));
          }
          gain[static_cast<size_t>(k)] *= static_cast<float>(1.0 + e * (v - 1.0));
        }
      }
    }
    // consonant and breath spans
    for (const ConsonantSpan& cs : an->consonants) {
      const scribe::NoteEdit* owner = nullptr;
      for (size_t ai = 0; ai < act.size(); ++ai) {
        const scribe::NoteEdit& n = notes[act[ai]];
        if (n.t0 >= cs.end - kC && static_cast<double>(n.t0 - cs.end) < 0.5 * sr) {
          owner = &n;
          if (ai > 0) {  // a span nearer the previous note's end belongs to it (a final consonant)
            const scribe::NoteEdit& pr = notes[act[ai - 1]];
            if (pr.t1 <= cs.start + kC && cs.start - pr.t1 < n.t0 - cs.end) owner = &pr;
          }
          break;
        }
      }
      if (!owner && !act.empty()) {
        const scribe::NoteEdit& l = notes[act.back()];
        if (l.t1 <= cs.start + kC) owner = &l;
      }
      const bool breath = cs.kind == SpanKind::Breath;
      const double db = (breath ? g.breathDb : g.consDb) + (owner ? (breath ? owner->breathDb : owner->consDb) : 0.f);
      if (owner && !owner->on) continue;  // silenced with its note already
      if (db == 0) continue;
      const double lv = dbLin(db), edge = 0.005 * sr;
      const double a = static_cast<double>(cs.start), b = static_cast<double>(cs.end);
      const int64_t g0 = std::max<int64_t>(0, static_cast<int64_t>(std::floor((a - edge) / kC)));
      const int64_t g1 = std::min<int64_t>(static_cast<int64_t>(K) - 1, static_cast<int64_t>(std::ceil((b + edge) / kC)));
      for (int64_t k = g0; k <= g1; ++k) {
        const double s = static_cast<double>(k * kC);
        const double e = std::min(rc((s - (a - edge / 2)) / edge), 1.0 - rc((s - (b - edge / 2)) / edge));
        if (e > 0) gain[static_cast<size_t>(k)] *= static_cast<float>(1.0 + e * (lv - 1.0));
      }
    }
  }

  void buildMap() {
    const auto& notes = model.notes;
    std::vector<Anchor> pts;
    struct A2 {
      double s, o;
      int pri;  // a note's start wins over the previous note's end at the same source position
    };
    std::vector<A2> raw;
    raw.push_back({0, 0, 3});
    raw.push_back({static_cast<double>(N), static_cast<double>(N), 3});
    bool any = false;
    std::vector<size_t> act;
    for (size_t i = 0; i < notes.size(); ++i)
      if (!notes[i].noise && notes[i].t1 > notes[i].t0) act.push_back(i);
    for (size_t i : act) {
      const auto& n = notes[i];
      any = any || n.o0 || n.o1;
      raw.push_back({static_cast<double>(n.t0), static_cast<double>(n.t0 + n.o0), n.o0 ? 2 : 1});
      raw.push_back({static_cast<double>(n.t1), static_cast<double>(n.t1 + n.o1), n.o1 ? 2 : 0});
    }
    if (!any) {
      identity = true;
      map.clear();
      return;
    }
    // consonant spans move rigidly with the nearer note edge
    for (const ConsonantSpan& cs : an->consonants) {
      double best = 1e18, d = 0;
      for (size_t i : act) {
        const auto& n = notes[i];
        const double dn = static_cast<double>(n.t0 - cs.end), dp = static_cast<double>(cs.start - n.t1);
        if (dn >= -kC && dn < best) best = dn, d = static_cast<double>(n.o0);
        if (dp >= -kC && dp < best) best = dp, d = static_cast<double>(n.o1);
      }
      if (d == 0 || best > 0.5 * sr) continue;
      raw.push_back({static_cast<double>(cs.start), static_cast<double>(cs.start) + d, 1});
      raw.push_back({static_cast<double>(cs.end), static_cast<double>(cs.end) + d, 1});
    }
    std::stable_sort(raw.begin(), raw.end(), [](const A2& a, const A2& b) { return a.s != b.s ? a.s < b.s : a.pri > b.pri; });
    for (const A2& a : raw)
      if (pts.empty() || a.s > pts.back().s) pts.push_back({a.s, a.o});
    // monotone, slopes in [0.25, 4], ends fixed
    for (int pass = 0; pass < 3; ++pass) {
      for (size_t k = 1; k < pts.size(); ++k) {
        const double ds = pts[k].s - pts[k - 1].s;
        pts[k].o = gl::clampSafe(pts[k].o, pts[k - 1].o + 0.25 * ds, pts[k - 1].o + 4.0 * ds);
      }
      pts.back().o = static_cast<double>(N);
      for (size_t k = pts.size() - 1; k-- > 0;) {
        const double ds = pts[k + 1].s - pts[k].s;
        pts[k].o = gl::clampSafe(pts[k].o, pts[k + 1].o - 4.0 * ds, pts[k + 1].o - 0.25 * ds);
      }
      pts.front().o = 0;
    }
    map = std::move(pts);
    identity = true;
    for (const Anchor& a : map) identity = identity && a.s == a.o;
  }

  void buildConfidence() {
    const auto& notes = model.notes;
    conf.assign(notes.size(), 1.f);
    fb.assign(notes.size(), 0);
    for (size_t i = 0; i < notes.size(); ++i) {
      const auto& n = notes[i];
      const int a = anNote.size() > i ? anNote[i] : -1;
      double c = a >= 0 ? an->notes[static_cast<size_t>(a)].confidence : 0.0;
      // mark regularity: spacings within 15 % of the period the pitch track gives
      auto lo = std::lower_bound(marks.begin(), marks.end(), n.t0), hi = std::lower_bound(marks.begin(), marks.end(), n.t1);
      long good = 0, all = 0;
      for (auto it = lo; it != hi && it + 1 != hi; ++it) {
        const double mid = 0.5 * static_cast<double>(*it + *(it + 1));
        const double F = f0At(mid);
        if (F <= 0) continue;
        const double T = sr / midiHz(F, a4), d = static_cast<double>(*(it + 1) - *it);
        ++all;
        if (std::fabs(d / T - 1.0) < 0.15) ++good;
      }
      const double reg = all >= 3 ? static_cast<double>(good) / static_cast<double>(all) : 0.0;
      c = std::min(c, reg);
      conf[i] = static_cast<float>(c);
      const bool edited = !(n.pitch == n.orig && n.drift == 1 && model.g.steady == 1 && model.g.pull == 0 && n.vib == 1 && n.vibStart == 1 &&
                            n.vibEnd == 1 && n.vibRate == 0 && n.curve.empty() && n.formant == 0 && model.g.formant == 0);
      if (!n.on || n.noise || !edited || opt.noFallback) continue;
      fb[i] = opt.forceFallback || c < opt.fallbackConfidence;
    }
  }

  // ---------------------------------------------------------------- segment hashing
  void segRange(const Seg& sg, int64_t& lo, int64_t& hi) const {
    lo = sg.o0 - M;
    hi = sg.o1 + M;
  }
  uint64_t hashSeg(Seg& sg) const {
    int64_t lo, hi;
    segRange(sg, lo, hi);
    uint64_t h = fnv1a64(&kRendererVersion, sizeof kRendererVersion);
    const int64_t oo[2] = {sg.o0, sg.o1};
    h = fnv1a64(oo, sizeof oo, h);
    const double sa = srcAt(static_cast<double>(lo)) - 0.05 * sr, sb = srcAt(static_cast<double>(hi)) + 0.05 * sr;
    const size_t k0 = static_cast<size_t>(gl::clampSafe<double>(std::floor(sa / kC), 0.0, static_cast<double>(shift.size() - 1)));
    const size_t k1 = static_cast<size_t>(gl::clampSafe<double>(std::ceil(sb / kC), 0.0, static_cast<double>(shift.size() - 1)));
    bool neutral = true;
    for (size_t k = k0; k <= k1; ++k)
      if (shift[k] != 0 || fmt[k] != 0 || gain[k] != 1) {
        neutral = false;
        break;
      }
    const size_t nb = (k1 - k0 + 1) * sizeof(float);
    h = fnv1a64(shift.data() + k0, nb, h);
    h = fnv1a64(fmt.data() + k0, nb, h);
    h = fnv1a64(gain.data() + k0, nb, h);
    if (!identity) {
      for (int64_t o = lo; o <= hi + 63; o += 64) {
        const double s = srcAt(static_cast<double>(o));
        h = fnv1a64(&s, sizeof s, h);
        if (s != static_cast<double>(o)) neutral = false;
      }
      for (const Anchor& a : map)
        if (a.o >= static_cast<double>(lo) && a.o <= static_cast<double>(hi) && a.s != a.o) neutral = false;
    }
    for (size_t i = 0; i < model.notes.size(); ++i) {
      const auto& n = model.notes[i];
      if (!fb[i] || n.t1 < static_cast<int64_t>(sa) || n.t0 > static_cast<int64_t>(sb)) continue;
      const int64_t span[2] = {n.t0, n.t1};  // a note on the fallback, and where
      h = fnv1a64(span, sizeof span, h);
    }
    const char flags[2] = {static_cast<char>(opt.neverCopy ? 1 : 0), 0};
    h = fnv1a64(flags, sizeof flags, h);
    sg.neutral = neutral && !opt.neverCopy;
    return h;
  }

  // ---------------------------------------------------------------- the render of one output range
  void readGrain(const Grain& gr, int64_t lo, int64_t hi, bool fast, float gainMul, std::vector<std::vector<float>>& num, std::vector<double>& den) const {
    const auto& x = *audio;
    const SincTable& tab = table(Quality::Realtime);
    const int64_t k0 = std::max<int64_t>(lo, static_cast<int64_t>(std::ceil(gr.t - gr.lf - gr.lr)));
    const int64_t k1 = std::min<int64_t>(hi - 1, static_cast<int64_t>(std::floor(gr.t + gr.rf + gr.rr)));
    for (int64_t k = k0; k <= k1; ++k) {
      const double off = static_cast<double>(k) - gr.t;
      const double w = off < 0 ? sideW(-off, gr.lf, gr.lr) : sideW(off, gr.rf, gr.rr);
      if (w <= 0) continue;
      const size_t j = static_cast<size_t>(k - lo);
      den[j] += w;
      const double pos = gr.src + off * gr.g;
      if (pos <= -2 || pos >= static_cast<double>(N) + 1) continue;
      const double rp = std::floor(pos + 0.5);
      const float wg = static_cast<float>(w) * gainMul;
      if (gr.g == 1.0 && std::fabs(pos - rp) < 1e-9) {
        const int64_t i = static_cast<int64_t>(rp);
        if (i >= 0 && i < N)
          for (int c = 0; c < nch; ++c) num[static_cast<size_t>(c)][j] += wg * x[static_cast<size_t>(c)][static_cast<size_t>(i)];
      } else if (fast) {
        const double fl = std::floor(pos);
        const int64_t i = static_cast<int64_t>(fl);
        const float t = static_cast<float>(pos - fl);
        for (int c = 0; c < nch; ++c) {
          const float* p = x[static_cast<size_t>(c)].data();
          auto at = [&](int64_t q) { return q >= 0 && q < N ? p[q] : 0.f; };
          const float xm1 = at(i - 1), x0 = at(i), x1 = at(i + 1), x2 = at(i + 2);
          const float c1 = 0.5f * (x1 - xm1), c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
          num[static_cast<size_t>(c)][j] += wg * (((c3 * t + c2) * t + c1) * t + x0);
        }
      } else {
        for (int c = 0; c < nch; ++c) num[static_cast<size_t>(c)][j] += wg * read(x[static_cast<size_t>(c)].data(), N, pos, std::max(1.0, gr.g), tab);
      }
    }
  }

  // from: where the grain stepping starts (<= lo); grains are placed from there on, so a range
  // rendered from its segment's start lines up with the segment's own render grain for grain.
  void psola(int64_t lo, int64_t hi, bool fast, std::vector<std::vector<float>>& y, int64_t from) const {
    const int64_t len = hi - lo;
    std::vector<Grain> gs;
    double ts = static_cast<double>(std::min(from, lo));
    {
      const double cs = srcAt(ts);
      const int r = runAt(cs);
      if (r >= 0) ts = outAt(static_cast<double>(marks[nearestMark(runs[static_cast<size_t>(r)], cs)]));
    }
    const double end = static_cast<double>(hi) + 0.035 * sr;
    gs.reserve(static_cast<size_t>(static_cast<double>(len) / 64.0) + 16);
    while (ts < end) {
      const double cs = srcAt(ts);
      const int ri = runAt(cs);
      Grain g;
      g.t = ts;
      if (ri >= 0) {
        const Run& r = runs[static_cast<size_t>(ri)];
        const size_t i = nearestMark(r, cs);
        const double Tl = static_cast<double>(i > r.first ? marks[i] - marks[i - 1] : marks[i + 1] - marks[i]);
        const double Tr = static_cast<double>(i < r.last ? marks[i + 1] - marks[i] : Tl);
        const double ratio = std::clamp(std::exp2(ctl(shift, cs, 0.f) / 12.0), 0.25, 4.0);
        const double gf = std::clamp(std::exp2(ctl(fmt, cs, 0.f) / 12.0), 0.5, 2.0);
        // Nothing to change here (ratio 1, no formant shift, the map at speed 1): the grain is read in
        // place, so unedited stretches come out as the source exactly, whatever the grain phase.
        const bool inPlace = ratio == 1.0 && gf == 1.0 && std::fabs(srcAt(ts + Tr) - cs - Tr) < 1e-6;
        g.src = inPlace ? cs : static_cast<double>(marks[i]);
        g.g = gf;
        g.hl = Tl / gf, g.hr = Tr / gf;
        gs.push_back(g);
        ts += std::max(Tr / ratio, 8.0);
      } else {
        g.src = cs;
        g.g = 1.0;
        g.hl = g.hr = uv;
        gs.push_back(g);
        double next = ts + uv;
        const int nr = nextRun(cs);
        if (nr >= 0) {
          const double ofs = outAt(static_cast<double>(runs[static_cast<size_t>(nr)].a));
          // land exactly on the run's first mark (never further than one unvoiced step, so the
          // windows on either side still meet)
          if (ofs > ts + 0.25 && ofs <= ts + uv) next = ofs;
        }
        ts = next;
      }
    }
    // windows per pair of neighbours; gapSpans: pairs left apart on purpose (pitching down a lot)
    std::vector<std::pair<double, double>> gapSpans;
    if (!gs.empty()) {
      gs.front().lf = 0, gs.front().lr = gs.front().hl;
      gs.back().rf = 0, gs.back().rr = gs.back().hr;
    }
    for (size_t j = 0; j + 1 < gs.size(); ++j) {
      Grain& A = gs[j];
      Grain& B = gs[j + 1];
      const double H = B.t - A.t, hA = A.hr, hB = B.hl;
      if (H <= std::min(hA, hB) + 1e-9) {
        A.rf = 0, A.rr = hA;
        B.lf = 0, B.lr = hB;
        continue;
      }
      const double L = hA + hB - H, Rmin = 0.5 * std::min(hA, hB);
      if (L >= Rmin) {
        const double R = std::min({L, hA, hB});
        const double c = 0.5 * ((B.t - hB) + (A.t + hA)) - 0.5 * R;
        A.rf = std::max(0.0, c - A.t), A.rr = R;
        B.lf = std::max(0.0, B.t - (c + R)), B.lr = R;
      } else {
        A.rf = 0.5 * hA, A.rr = 0.5 * hA;
        B.lf = 0.5 * hB, B.lr = 0.5 * hB;
        A.gap = B.gap = true;
        gapSpans.push_back({A.t, B.t});
      }
    }
    std::vector<std::vector<float>> num(static_cast<size_t>(nch), std::vector<float>(static_cast<size_t>(len), 0.f));
    std::vector<double> den(static_cast<size_t>(len), 0.0);
    for (size_t j = 0; j < gs.size(); ++j) {
      const Grain& g = gs[j];
      float mk = 1.f;
      if (g.gap) {  // grains far apart (pitching down a lot): make up the level the gaps take away
        const double sp = 0.5 * ((j > 0 ? g.t - gs[j - 1].t : g.hl) + (j + 1 < gs.size() ? gs[j + 1].t - g.t : g.hr));
        const double area = g.lf + 0.5 * g.lr + g.rf + 0.5 * g.rr;
        mk = static_cast<float>(std::sqrt(std::max(1.0, sp / std::max(1.0, area))));
      }
      readGrain(g, lo, hi, fast, mk, num, den);
    }
    // Normalised by the summed window weight (grains rebuild the source exactly at ratio 1, and
    // uneven neighbours still sum to one), except inside the gaps left on purpose, which keep their
    // dip (normalising there would stretch the tails of the pulses).
    std::vector<char> gapAt(static_cast<size_t>(len), 0);
    for (const auto& gsp : gapSpans)
      for (int64_t k = std::max<int64_t>(lo, static_cast<int64_t>(std::ceil(gsp.first))); k <= std::min<int64_t>(hi - 1, static_cast<int64_t>(std::floor(gsp.second))); ++k)
        gapAt[static_cast<size_t>(k - lo)] = 1;
    y.assign(static_cast<size_t>(nch), std::vector<float>(static_cast<size_t>(len), 0.f));
    for (int64_t k = 0; k < len; ++k) {
      const double dn = den[static_cast<size_t>(k)];
      const double div = gapAt[static_cast<size_t>(k)] ? std::max(1.0, dn) : (dn > 1e-6 ? dn : 1.0);
      for (int c = 0; c < nch; ++c)
        y[static_cast<size_t>(c)][static_cast<size_t>(k)] = static_cast<float>(num[static_cast<size_t>(c)][static_cast<size_t>(k)] / div);
    }
  }

  // The spectral fallback for one note over output [za, zb).
  // lead: frames before the note itself starts (the engine settles on the note's own transposition there).
  void spectral(int64_t za, int64_t zb, int64_t lead, std::vector<std::vector<float>>& z) const {
    const int64_t len = zb - za;
    z.assign(static_cast<size_t>(nch), std::vector<float>(static_cast<size_t>(len), 0.f));
    if (len <= 0) return;
    Spectral e(kSeed);
    e.configure(nch, static_cast<int>(std::lround(0.12 * sr)), static_cast<int>(std::lround(0.03 * sr)));
    e.setFormantBase(0);
    auto x = [&](int64_t q) { return srcAt(static_cast<double>(za + q)); };
    auto params = [&](int64_t q) {
      const double cs = x(q);
      e.setTransposeFactor(static_cast<float>(std::clamp(std::exp2(ctl(shift, cs, 0.f) / 12.0), 0.25, 4.0)));
      e.setFormantFactor(static_cast<float>(std::clamp(std::exp2(ctl(fmt, cs, 0.f) / 12.0), 0.5, 2.0)), true);
      // The analysis' pitch as the formant analysis' fundamental: left to guess it, the engine sometimes
      // fitted an envelope fine enough to resolve the harmonics, and putting that back undid the transposition.
      const double F = f0At(cs);
      if (F > 0) e.setFormantBase(static_cast<float>(midiHz(F, a4)));
    };
    const int inLat = e.inputLatency(), outLat = e.outputLatency();
    params(lead);
    const int64_t base = static_cast<int64_t>(std::floor(x(0)));
    const int seekLen = static_cast<int>(gl::clampSafe<int64_t>(std::llround(x(outLat) + inLat) - base, inLat, 1 << 20));
    e.outputSeek(PadIn{audio.get(), N, base}, seekLen);
    int64_t fed = base + seekLen;
    const int64_t blk = 256;
    for (int64_t q = 0; q < len; q += blk) {
      const int64_t m = std::min(blk, len - q);
      params(std::max(q + m / 2 + outLat, lead));  // the frames being analysed now (measured best)
      const int64_t want = std::llround(x(q + m + outLat) + inLat);
      const int64_t give = std::clamp<int64_t>(want - fed, 0, 1 << 20);
      e.process(PadIn{audio.get(), N, fed}, static_cast<int>(give), OutV{&z, q}, static_cast<int>(m));
      fed += give;
    }
  }

  // Renders output [lo, hi) with every stage (PSOLA, fallback notes, level).
  void renderRange(int64_t lo, int64_t hi, bool fast, bool allowFallback, std::vector<std::vector<float>>& y, int64_t from) const {
    psola(lo, hi, fast, y, from);
    if (allowFallback) {
      const double xf = 0.01 * sr, pad = 0.15 * sr;
      for (size_t i = 0; i < model.notes.size(); ++i) {
        if (!fb[i]) continue;
        const auto& n = model.notes[i];
        const double fa = outAt(static_cast<double>(n.t0)), fz = outAt(static_cast<double>(n.t1));
        if (fz + xf < static_cast<double>(lo) || fa - xf > static_cast<double>(hi)) continue;
        const int64_t za = static_cast<int64_t>(std::floor(fa - pad)), zb = static_cast<int64_t>(std::ceil(fz + pad));
        std::vector<std::vector<float>> z;
        spectral(za, zb, static_cast<int64_t>(fa) - za, z);
        const int64_t b0 = std::max<int64_t>(lo, static_cast<int64_t>(std::floor(fa - xf / 2)));
        const int64_t b1 = std::min<int64_t>(hi, static_cast<int64_t>(std::ceil(fz + xf / 2)));
        for (int64_t k = b0; k < b1; ++k) {
          const double kd = static_cast<double>(k);
          const double w = std::min(rc((kd - (fa - xf / 2)) / xf), 1.0 - rc((kd - (fz - xf / 2)) / xf));
          if (w <= 0) continue;
          for (int c = 0; c < nch; ++c) {
            float& d = y[static_cast<size_t>(c)][static_cast<size_t>(k - lo)];
            d = static_cast<float>(d * (1.0 - w) + w * z[static_cast<size_t>(c)][static_cast<size_t>(k - za)]);
          }
        }
      }
    }
    for (int64_t k = lo; k < hi; ++k) {
      const float gv = ctl(gain, srcAt(static_cast<double>(k)), 1.f);
      if (gv == 1.f) continue;
      for (int c = 0; c < nch; ++c) y[static_cast<size_t>(c)][static_cast<size_t>(k - lo)] *= gv;
    }
  }

  // ---------------------------------------------------------------- segments into the take
  void copyRange(int64_t lo, int64_t hi, std::vector<std::vector<float>>& y) const {
    y.assign(static_cast<size_t>(nch), std::vector<float>(static_cast<size_t>(hi - lo), 0.f));
    for (int c = 0; c < nch; ++c)
      for (int64_t k = lo; k < hi; ++k)
        if (k >= 0 && k < N) y[static_cast<size_t>(c)][static_cast<size_t>(k - lo)] = (*audio)[static_cast<size_t>(c)][static_cast<size_t>(k)];
  }
  void renderSeg(Seg& sg) {
    int64_t lo, hi;
    segRange(sg, lo, hi);
    std::vector<std::vector<float>> y;
    if (sg.neutral) copyRange(lo, hi, y);
    else renderRange(lo, hi, false, true, y, lo);
    const int64_t a = sg.o0 == 0 ? 0 : sg.o0 + kX, b = sg.o1 == N ? N : sg.o1 - kX;
    for (int c = 0; c < nch; ++c) {
      auto& t = take[static_cast<size_t>(c)];
      const auto& v = y[static_cast<size_t>(c)];
      for (int64_t k = std::max<int64_t>(0, a); k < std::min<int64_t>(N, b); ++k) t[static_cast<size_t>(k)] = v[static_cast<size_t>(k - lo)];
    }
    auto edge = [&](int64_t at, std::vector<std::vector<float>>& e) {
      e.assign(static_cast<size_t>(nch), std::vector<float>(static_cast<size_t>(2 * kX), 0.f));
      for (int c = 0; c < nch; ++c)
        for (int i = 0; i < 2 * kX; ++i) e[static_cast<size_t>(c)][static_cast<size_t>(i)] = y[static_cast<size_t>(c)][static_cast<size_t>(at - kX + i - lo)];
    };
    edge(sg.o0, sg.le);
    edge(sg.o1, sg.re);
    sg.done = true;
  }
  void join(size_t j) {  // the boundary between segs[j - 1] and segs[j]
    if (j == 0 || j >= segs.size()) return;
    const Seg& L = segs[j - 1];
    const Seg& R = segs[j];
    if (!L.done || !R.done || L.re.empty() || R.le.empty()) return;
    const int64_t P = R.o0;
    for (int c = 0; c < nch; ++c)
      for (int i = 0; i < 2 * kX; ++i) {
        const int64_t k = P - kX + i;
        if (k < 0 || k >= N) continue;
        const double w = rc((i + 0.5) / (2.0 * kX));
        take[static_cast<size_t>(c)][static_cast<size_t>(k)] =
            static_cast<float>(L.re[static_cast<size_t>(c)][static_cast<size_t>(i)] * (1.0 - w) + R.le[static_cast<size_t>(c)][static_cast<size_t>(i)] * w);
      }
  }
};

CurveRenderer::CurveRenderer() : d_(std::make_unique<Impl>()) {}
CurveRenderer::~CurveRenderer() = default;

uint32_t CurveRenderer::version() const { return poly_ ? kPolyRendererVersion : v1_ ? 1u : kRendererVersion; }

bool CurveRenderer::prepare(std::shared_ptr<const std::vector<std::vector<float>>> audio, double sampleRate,
                            std::shared_ptr<const MelodicAnalysis> analysis, const RenderOptions& opt) {
  // K-470 K1: an older renderer than the live one is the frozen copy of that version.
  if (analysis && analysis->mode == 1) {  // K-470 K5: chords and parts
    v1_.reset();
    if (!poly_) poly_ = std::make_unique<PolyRenderer>();
    return poly_->prepare(std::move(audio), sampleRate, std::move(analysis));
  }
  poly_.reset();
  const uint32_t want = opt.version ? std::min(opt.version, kRendererVersion) : kRendererVersion;
  if (want < kRendererVersion) {
    if (!v1_) v1_ = std::make_unique<frozen::RendererV1>();
    return v1_->prepare(std::move(audio), sampleRate, std::move(analysis), opt);
  }
  v1_.reset();
  Impl& d = *d_;
  if (!audio || audio->empty() || !analysis || !(sampleRate > 0)) return false;
  const size_t n = (*audio)[0].size();
  for (const auto& c : *audio)
    if (c.size() != n) return false;
  d.audio = std::move(audio);
  d.an = std::move(analysis);
  d.opt = opt;
  d.sr = sampleRate;
  d.a4 = d.an->settings.a4 > 0 ? d.an->settings.a4 : 440.0;
  d.nch = static_cast<int>(d.audio->size());
  d.N = static_cast<int64_t>(n);
  d.kX = std::max(16, static_cast<int>(std::lround(0.004 * sampleRate)));
  d.M = std::max(4 * d.kX, static_cast<int>(std::lround(0.04 * sampleRate)));
  d.uv = std::max(32.0, std::round(0.005 * sampleRate));
  d.prepareMarks();
  d.prepareCuts();
  d.take = *d.audio;
  d.model = scribe::Model{};
  d.model.src.frames = d.N;
  d.model.src.sampleRate = sampleRate;
  d.buildControls();
  d.buildMap();
  d.buildConfidence();
  for (Seg& sg : d.segs) {
    sg.o0 = sg.s0, sg.o1 = sg.s1;
    sg.hash = d.hashSeg(sg);
    sg.done = !opt.neverCopy;  // the take starts as the source, which is what a neutral model renders
    d.copyRange(sg.o0 - d.kX, sg.o0 + d.kX, sg.le);
    d.copyRange(sg.o1 - d.kX, sg.o1 + d.kX, sg.re);
  }
  return true;
}

void CurveRenderer::setModel(const scribe::Model& m) {
  if (poly_) return poly_->setModel(m);
  if (v1_) return v1_->setModel(m);
  Impl& d = *d_;
  if (!d.audio) return;
  d.model = m;
  d.model.src.frames = d.N;
  if (!(d.model.src.sampleRate > 0)) d.model.src.sampleRate = d.sr;
  scribe::normalize(d.model);
  d.buildControls();
  d.buildMap();
  d.buildConfidence();
  for (Seg& sg : d.segs) {
    sg.o0 = sg.s0 == 0 ? 0 : static_cast<int64_t>(std::llround(d.outAt(static_cast<double>(sg.s0))));
    sg.o1 = sg.s1 == d.N ? d.N : static_cast<int64_t>(std::llround(d.outAt(static_cast<double>(sg.s1))));
    const uint64_t h = d.hashSeg(sg);
    if (h != sg.hash) sg.done = false;
    sg.hash = h;
  }
}

bool CurveRenderer::render(int64_t focus, const std::function<void(float)>& progress, const std::atomic<bool>* cancel) {
  if (poly_) return poly_->render(progress, cancel);
  if (v1_) return v1_->render(focus, progress, cancel);
  Impl& d = *d_;
  d.lastR = d.lastC = 0;
  std::vector<size_t> todo;
  for (size_t i = 0; i < d.segs.size(); ++i)
    if (!d.segs[i].done) todo.push_back(i);
  std::stable_sort(todo.begin(), todo.end(), [&](size_t a, size_t b) {
    auto dist = [&](size_t i) {
      const Seg& s = d.segs[i];
      return focus < s.o0 ? s.o0 - focus : focus > s.o1 ? focus - s.o1 : 0;
    };
    return dist(a) < dist(b);
  });
  // K-470 K2: segments are independent (each reads only the source, the controls and the map, and writes its own
  // stretch of the take and its own edges), so they render on the Scribe pool, nearest the focus claimed first;
  // the joins between neighbours follow in order. The take is the same for any number of threads.
  std::atomic<int> finished{0};
  const std::function<void(int, int)> one = [&](int n, int slot) {
    d.renderSeg(d.segs[todo[static_cast<size_t>(n)]]);
    const int k = finished.fetch_add(1, std::memory_order_relaxed) + 1;
    if (progress && slot == 0) progress(static_cast<float>(k) / static_cast<float>(todo.size()));  // (the calling thread)
  };
  const bool all = ScribePool::get().run(static_cast<int>(todo.size()), one, cancel);
  for (size_t i : todo) {
    const Seg& sg = d.segs[i];
    if (!sg.done) continue;
    (sg.neutral ? d.lastC : d.lastR)++;
    d.join(i);
    d.join(i + 1);
  }
  if (!all) return false;
  if (progress && !todo.empty()) progress(1.f);
  return true;
}

const std::vector<std::vector<float>>& CurveRenderer::take() const { return poly_ ? poly_->take() : v1_ ? v1_->take() : d_->take; }
int64_t CurveRenderer::length() const { return poly_ ? poly_->length() : v1_ ? v1_->length() : d_->N; }
int CurveRenderer::channels() const { return poly_ ? poly_->channels() : v1_ ? v1_->channels() : d_->nch; }

bool CurveRenderer::renderPreview(size_t note, Preview& out) const {
  if (poly_) return false;
  if (v1_) return v1_->renderPreview(note, out);
  const Impl& d = *d_;
  if (!d.audio || note >= d.model.notes.size()) return false;
  const auto& n = d.model.notes[note];
  const int64_t lo = std::max<int64_t>(0, static_cast<int64_t>(std::floor(d.outAt(static_cast<double>(n.t0)))) - d.M);
  const int64_t hi = std::min<int64_t>(d.N, static_cast<int64_t>(std::ceil(d.outAt(static_cast<double>(n.t1)))) + d.M);
  if (hi <= lo) return false;
  // step the grains from the start of the segment the note is in, so the preview lines up with the take
  int64_t from = lo;
  for (const Seg& sg : d.segs)
    if (sg.o0 <= lo + d.M && lo + d.M < sg.o1) from = sg.o0 - d.M;
  d.renderRange(lo, hi, true, false, out.data, from);
  out.start = lo;
  out.fade = d.M / 2;
  return true;
}

size_t CurveRenderer::segmentCount() const { return poly_ ? 0 : v1_ ? v1_->segmentCount() : d_->segs.size(); }
size_t CurveRenderer::dirtyCount() const {
  if (poly_) return 0;
  if (v1_) return v1_->dirtyCount();
  size_t n = 0;
  for (const Seg& s : d_->segs) n += s.done ? 0 : 1;
  return n;
}
int CurveRenderer::lastRendered() const { return poly_ ? poly_->lastRendered() : v1_ ? v1_->lastRendered() : d_->lastR; }
int CurveRenderer::lastCopied() const { return poly_ ? 0 : v1_ ? v1_->lastCopied() : d_->lastC; }
size_t CurveRenderer::memoryBytes() const {
  if (poly_) return poly_->memoryBytes();
  if (v1_) return v1_->memoryBytes();
  const Impl& d = *d_;
  size_t b = (d.shift.capacity() + d.fmt.capacity() + d.gain.capacity()) * sizeof(float);
  b += d.marks.capacity() * sizeof(int64_t) + d.runs.capacity() * sizeof(Run) + d.map.capacity() * sizeof(Anchor);
  for (const auto& c : d.take) b += c.capacity() * sizeof(float);
  for (const Seg& s : d.segs) {
    b += sizeof(Seg);
    for (const auto& c : s.le) b += c.capacity() * sizeof(float);
    for (const auto& c : s.re) b += c.capacity() * sizeof(float);
  }
  return b;
}
double CurveRenderer::srcAt(double out) const { return poly_ ? out : v1_ ? v1_->srcAt(out) : d_->srcAt(out); }
double CurveRenderer::outAt(double src) const { return poly_ ? src : v1_ ? v1_->outAt(src) : d_->outAt(src); }
float CurveRenderer::shiftAt(int64_t src) const { return poly_ ? 0.f : v1_ ? v1_->shiftAt(src) : d_->ctl(d_->shift, static_cast<double>(src), 0.f); }
float CurveRenderer::formantAt(int64_t src) const { return poly_ ? 0.f : v1_ ? v1_->formantAt(src) : d_->ctl(d_->fmt, static_cast<double>(src), 0.f); }
float CurveRenderer::gainAt(int64_t src) const { return poly_ ? 1.f : v1_ ? v1_->gainAt(src) : d_->ctl(d_->gain, static_cast<double>(src), 1.f); }
bool CurveRenderer::usesFallback(size_t note) const { return poly_ ? false : v1_ ? v1_->usesFallback(note) : note < d_->fb.size() && d_->fb[note]; }
float CurveRenderer::noteConfidence(size_t note) const { return poly_ ? 0.f : v1_ ? v1_->noteConfidence(note) : note < d_->conf.size() ? d_->conf[note] : 0.f; }

}  // namespace gl::pitch
