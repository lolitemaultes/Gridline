// Gridline - Scribe melodic analysis, analyser 2, FROZEN (K-470 K1). Do not edit.
//
// MelodicAnalysis.cpp exactly as analyser 2 shipped (main 4dbb863f), kept compiled so that every Scribe made with
// analyser 2 keeps its notes when its analysis file has to be made again (a project copied without its Audio
// folder). The live analyser (MelodicAnalysis.cpp) may change freely once kMelodicAnalyserVersion is bumped; this
// file never changes. Changes from the original are mechanical only: the namespace (gl::pitch::frozen), the entry
// point and its two helpers renamed (analyseMelodicV2, estimateTuningV2, detectKeyV2), the shared
// MelodicAnalysis::pitchAt replaced by a copy of its own (pitchAtV2), and the result marked as analyser 2. It still
// reads the shared pitch core (Yin.h, pinned by test_pitch_core) and the stretch engine's onset helper;
// test_scribe_golden and test_scribe_versions prove its output bit for bit against the golden analysis.
#include "FrozenEngines.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include "../TimeStretch.h"
#include "Yin.h"
#include "../../core/ClampSafe.h"

namespace gl::pitch::frozen {


namespace {

constexpr int kMaxCands = 8;
constexpr int kThresholds = 100;

double hzToMidi(double hz, double a4) { return 69.0 + 12.0 * std::log2(hz / a4); }

bool cancelled(const std::atomic<bool>* c) { return c && c->load(std::memory_order_relaxed); }

struct Cand {
  float midi = 0;  // refined pitch
  float tau = 0;   // refined lag (decimated samples)
  float p = 0;     // probability
};

// Frame-wise YIN over a decimated mono signal. Reused across frames (no allocation per frame).
class FrameYin {
 public:
  void configure(double dsr, double fmin, double fmax, double sensitivity, double a4) {
    dsr_ = dsr;
    a4_ = a4;
    tmax_ = std::min(static_cast<int>(std::ceil(dsr / fmin)) + 1, Fft::kMax / 2 - 4);
    tmin_ = std::max(2, static_cast<int>(std::floor(dsr / fmax)));
    w_ = tmax_;
    m_ = w_ + tmax_ + 2;
    int n = 1;
    while (n < m_) n <<= 1;
    fft_.setSize(n);
    const size_t N = static_cast<size_t>(fft_.size());
    re_.assign(N, 0), im_.assign(N, 0), pr_.assign(N, 0), pi_.assign(N, 0);
    pre_.assign(static_cast<size_t>(m_) + 1, 0);
    d_.assign(static_cast<size_t>(tmax_) + 3, 0);
    dn_.assign(static_cast<size_t>(tmax_) + 3, 1);
    // Threshold prior: a beta(2, b) distribution over 0..1 (mean about 0.1 at the middle setting);
    // more sensitive = a wider spread toward higher thresholds (breathier sound counts as pitched).
    const double b = 24.0 - 12.0 * std::clamp(sensitivity, 0.0, 1.0);
    double sum = 0;
    for (int j = 0; j < kThresholds; ++j) {
      const double s = (j + 1) / static_cast<double>(kThresholds);
      prior_[j] = s * std::pow(std::max(0.0, 1.0 - s), b - 1.0);
      sum += prior_[j];
    }
    for (double& v : prior_) v /= sum;
  }
  int tmax() const { return tmax_; }
  double lastMin() const { return lastMin_; }
  int window() const { return w_; }
  int span() const { return m_; }
  // y: span() samples. Returns the number of candidates written to out (at most kMaxCands).
  int analyse(const float* y, Cand* out) {
    const int N = fft_.size(), M = m_, W = w_;
    double e1 = 0;
    pre_[0] = 0;
    for (int j = 0; j < M; ++j) {
      const double v = y[j];
      pre_[static_cast<size_t>(j + 1)] = pre_[static_cast<size_t>(j)] + v * v;
      if (j < W) e1 += v * v;
    }
    if (e1 <= 1e-14 * W) return 0;
    for (int j = 0; j < N; ++j) {
      re_[static_cast<size_t>(j)] = j < W ? y[j] : 0.0;
      im_[static_cast<size_t>(j)] = j < M ? y[j] : 0.0;
    }
    fft_.run(re_.data(), im_.data(), false);
    for (int k = 0; k < N; ++k) {
      const int q = (N - k) & (N - 1);
      const double zr = re_[static_cast<size_t>(k)], zi = im_[static_cast<size_t>(k)];
      const double cr = re_[static_cast<size_t>(q)], ci = -im_[static_cast<size_t>(q)];
      const double ar = 0.5 * (zr + cr), ai = 0.5 * (zi + ci);
      const double yr = 0.5 * (zi - ci), yi = -0.5 * (zr - cr);
      pr_[static_cast<size_t>(k)] = ar * yr + ai * yi;
      pi_[static_cast<size_t>(k)] = ar * yi - ai * yr;
    }
    fft_.run(pr_.data(), pi_.data(), true);
    const double inv = 1.0 / N;
    d_[0] = 0;
    dn_[0] = 1;
    double run = 0;
    for (int tau = 1; tau <= tmax_ + 1; ++tau) {
      const double e2 = pre_[static_cast<size_t>(tau + W)] - pre_[static_cast<size_t>(tau)];
      const double dt = std::max(0.0, e1 + e2 - 2.0 * pr_[static_cast<size_t>(tau)] * inv);
      d_[static_cast<size_t>(tau)] = dt;
      run += dt;
      dn_[static_cast<size_t>(tau)] = run > 1e-20 ? dt * tau / run : 1.0;
    }
    // Every dip below 1, in lag order.
    struct Dip {
      int tau;
      double v;
      double p;
    };
    Dip dips[64];
    int nd = 0;
    for (int tau = std::max(tmin_, 2); tau <= tmax_ && nd < 64; ++tau) {
      const double v = dn_[static_cast<size_t>(tau)];
      if (v < 1.0 && v < dn_[static_cast<size_t>(tau - 1)] && v <= dn_[static_cast<size_t>(tau + 1)]) dips[nd++] = {tau, v, 0.0};
    }
    if (nd == 0) return 0;
    lastMin_ = 1.0;
    for (int k = 0; k < nd; ++k) lastMin_ = std::min(lastMin_, dips[k].v);
    // A dip takes the prior mass of every threshold under which it is the first dip below it.
    double prevMin = 1e9;
    int gmin = 0;
    for (int k = 0; k < nd; ++k) {
      double p = 0;
      for (int j = 0; j < kThresholds; ++j) {
        const double s = (j + 1) / static_cast<double>(kThresholds);
        if (s > dips[k].v && s <= prevMin) p += prior_[j];
      }
      dips[k].p = p;
      prevMin = std::min(prevMin, dips[k].v);
      if (dips[k].v < dips[gmin].v) gmin = k;
    }
    // Thresholds under every dip: a little of their mass to the deepest one (it may still be a
    // note, only a rough one).
    {
      double p = 0;
      for (int j = 0; j < kThresholds; ++j)
        if ((j + 1) / static_cast<double>(kThresholds) <= dips[gmin].v) p += prior_[j];
      dips[gmin].p += 0.01 * p;
    }
    // A strong harmonic (a formant on the 2nd or 3rd, or hard clipping) can dip first at a
    // fraction of the period: when a dip at 2..5 times the lag is far deeper, most of the mass
    // belongs to the deepest such multiple (the live detector has the same rule for 2). A deep
    // first dip needs a far deeper multiple: a clean high voice dips near zero at its period and
    // somewhat deeper still at twice it, which must not pull the pitch an octave down.
    for (int k = 0; k < nd; ++k) {
      if (dips[k].p <= 0) continue;
      int to = -1;
      for (int mul = 2; mul <= 5; ++mul) {
        const int tm = mul * dips[k].tau, tol = 1 + mul;
        for (int q = k + 1; q < nd; ++q)
          if (std::abs(dips[q].tau - tm) <= tol && dips[q].v < (dips[k].v > 0.1 ? 0.4 : 0.25) * dips[k].v && dips[k].v - dips[q].v > 0.02 && (to < 0 || dips[q].v < dips[to].v)) to = q;
      }
      if (to >= 0) {
        dips[to].p += 0.9 * dips[k].p;
        dips[k].p *= 0.1;
      }
    }
    // Keep the likeliest few.
    int idx[64];
    for (int k = 0; k < nd; ++k) idx[k] = k;
    std::stable_sort(idx, idx + nd, [&](int a, int b) { return dips[a].p > dips[b].p; });
    int no = 0;
    for (int r = 0; r < nd && no < kMaxCands; ++r) {
      const Dip& dp = dips[idx[r]];
      if (dp.p < 1e-4) break;
      // Parabola on the raw difference (less biased than on the normalised one).
      const int t = dp.tau;
      const double a = d_[static_cast<size_t>(t - 1)], b = d_[static_cast<size_t>(t)], c = d_[static_cast<size_t>(t + 1)];
      const double den = a - 2 * b + c, off = std::fabs(den) > 1e-20 ? 0.5 * (a - c) / den : 0.0;
      const double tr = t + std::clamp(off, -0.5, 0.5);
      out[no].tau = static_cast<float>(tr);
      out[no].midi = static_cast<float>(hzToMidi(dsr_ / tr, a4_));
      out[no].p = static_cast<float>(std::min(1.0, dp.p));
      ++no;
    }
    return no;
  }

 private:
  Fft fft_;
  std::vector<double> re_, im_, pr_, pi_, pre_, d_, dn_;
  double prior_[kThresholds] = {};
  double dsr_ = 48000, a4_ = 440, lastMin_ = 1.0;
  int tmin_ = 40, tmax_ = 600, w_ = 600, m_ = 1202;
};

double median(std::vector<double>& v) {
  if (v.empty()) return 0;
  const size_t h = v.size() / 2;
  std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(h), v.end());
  return v[h];
}

// Weighted median of (value, weight) pairs.
double weightedMedian(std::vector<std::pair<double, double>>& v) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  double tot = 0;
  for (auto& p : v) tot += p.second;
  double acc = 0;
  for (auto& p : v) {
    acc += p.second;
    if (acc >= 0.5 * tot) return p.first;
  }
  return v.back().first;
}

// Least-squares fit of a + b sin + c cos at a fixed rate; returns the amplitude, fills r2.
double sineFit(const std::vector<double>& t, const std::vector<double>& y, size_t a, size_t b, double rate, double& r2, double* phaseOut = nullptr) {
  double S[3][3] = {}, R[3] = {}, yy = 0, ym = 0;
  const size_t n = b - a;
  if (n < 4) return r2 = 0, 0.0;
  for (size_t i = a; i < b; ++i) ym += y[i];
  ym /= static_cast<double>(n);
  for (size_t i = a; i < b; ++i) {
    const double w = 2 * kPi * rate * t[i];
    const double f[3] = {1.0, std::sin(w), std::cos(w)};
    for (int r = 0; r < 3; ++r) {
      for (int c = 0; c < 3; ++c) S[r][c] += f[r] * f[c];
      R[r] += f[r] * y[i];
    }
    yy += (y[i] - ym) * (y[i] - ym);
  }
  // Solve 3x3 by Cramer's rule.
  auto det3 = [](const double m[3][3]) {
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
           m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
  };
  const double D = det3(S);
  if (std::fabs(D) < 1e-12) return r2 = 0, 0.0;
  double x[3];
  for (int k = 0; k < 3; ++k) {
    double M[3][3];
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 3; ++c) M[r][c] = c == k ? R[r] : S[r][c];
    x[k] = det3(M) / D;
  }
  double res = 0;
  for (size_t i = a; i < b; ++i) {
    const double w = 2 * kPi * rate * t[i];
    const double e = y[i] - (x[0] + x[1] * std::sin(w) + x[2] * std::cos(w));
    res += e * e;
  }
  r2 = yy > 1e-12 ? std::max(0.0, 1.0 - res / yy) : 0.0;
  if (phaseOut) *phaseOut = std::atan2(x[2], x[1]);
  return std::hypot(x[1], x[2]);
}

}  // namespace

double pitchAtV2(const MelodicAnalysis& an, int64_t sample) {
  if (an.hop <= 0 || an.f0.empty()) return 0;
  const double fi = static_cast<double>(sample) / an.hop;
  const int64_t i = static_cast<int64_t>(std::floor(fi));
  if (i < 0 || i >= static_cast<int64_t>(an.f0.size())) return 0;
  const float a = an.f0[static_cast<size_t>(i)];
  if (i + 1 >= static_cast<int64_t>(an.f0.size())) return a;
  const float b = an.f0[static_cast<size_t>(i + 1)];
  if (a <= 0 || b <= 0) return fi - static_cast<double>(i) < 0.5 ? a : b;
  return a + (b - a) * (fi - static_cast<double>(i));
}

double estimateTuningV2(const std::vector<Note>& notes) {
  double c = 0, s = 0;
  for (const Note& n : notes) {
    if (n.pitch <= 0 || n.end <= n.start) continue;
    const double w = static_cast<double>(n.end - n.start), a = 2.0 * kPi * (n.pitch - std::round(n.pitch));
    c += w * std::cos(a), s += w * std::sin(a);
  }
  if (c == 0 && s == 0) return 0.0;
  return std::atan2(s, c) / (2.0 * kPi);
}

void detectKeyV2(const std::vector<Note>& notes, double sampleRate, KeyGuess& best, KeyGuess& second, double tuning) {
  // Krumhansl-Kessler probe-tone ratings (published listening-test data), C major / C minor.
  static const double kMaj[12] = {6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88};
  static const double kMin[12] = {6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17};
  // Weights: length times (square root of) level; a phrase's first and last note count more (phrases
  // tend to start and settle on the key's main notes).
  double h[12] = {};
  for (size_t i = 0; i < notes.size(); ++i) {
    const Note& n = notes[i];
    const double dur = sampleRate > 0 ? static_cast<double>(n.end - n.start) / sampleRate : 0.0;
    if (dur <= 0 || n.pitch <= 0) continue;
    const int pc = ((static_cast<int>(std::lround(n.pitch - tuning)) % 12) + 12) % 12;
    const double gap = 0.15 * sampleRate;
    const bool last = i + 1 == notes.size() || static_cast<double>(notes[i + 1].start - n.end) > gap;
    const bool first = i == 0 || static_cast<double>(n.start - notes[i - 1].end) > gap;
    const double w = (last ? 2.0 : 1.0) * (first ? 1.5 : 1.0);
    h[pc] += w * dur * std::pow(10.0, std::clamp(static_cast<double>(n.levelDb), -80.0, 20.0) / 40.0);
  }
  double total = 0;
  for (double v : h) total += v;
  best = KeyGuess{};
  second = KeyGuess{};
  if (total <= 0) return;
  // How much of the weight lies on the key's scale (natural minor; its raised 7th at half credit),
  // which settles keys a fifth apart that the profiles alone confuse on short melodies.
  auto inScale = [&](bool minor, int root) {
    static const double kMajS[12] = {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1};
    static const double kMinS[12] = {1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0.5};
    double in = 0;
    for (int i = 0; i < 12; ++i) in += h[(i + root) % 12] * (minor ? kMinS[i] : kMajS[i]);
    return in / total;
  };
  auto corr = [&](const double* prof, int root) {
    double mx = 0, mp = 0;
    for (int i = 0; i < 12; ++i) mx += h[i], mp += prof[i];
    mx /= 12, mp /= 12;
    double sxy = 0, sxx = 0, syy = 0;
    for (int i = 0; i < 12; ++i) {
      const double x = h[(i + root) % 12] - mx, y = prof[i] - mp;
      sxy += x * y, sxx += x * x, syy += y * y;
    }
    return sxx > 0 && syy > 0 ? sxy / std::sqrt(sxx * syy) : 0.0;
  };
  best.score = second.score = -1e9f;
  for (int m = 0; m < 2; ++m)
    for (int r = 0; r < 12; ++r) {
      const KeyGuess g{r, m == 1, static_cast<float>(corr(m ? kMin : kMaj, r) + 1.5 * inScale(m == 1, r) - 1.5)};
      if (g.score > best.score) second = best, best = g;
      else if (g.score > second.score) second = g;
    }
}

bool analyseMelodicV2(const float* mono, int64_t n, double sr, const MelodicSettings& sIn, MelodicAnalysis& out,
                    const std::function<void(float)>& progress, const std::atomic<bool>* cancel) {
  out = MelodicAnalysis{};
  if (!mono || n < 64 || !std::isfinite(sr) || sr < 4000 || sr > 768000) return false;
  MelodicSettings s = sIn;
  s.fminHz = std::clamp(std::isfinite(s.fminHz) ? s.fminHz : 65.0, 30.0, 1000.0);
  s.fmaxHz = gl::clampSafe(std::isfinite(s.fmaxHz) ? s.fmaxHz : 1100.0, s.fminHz * 1.5, std::min(3000.0, 0.4 * sr));
  s.sensitivity = std::clamp(std::isfinite(s.sensitivity) ? s.sensitivity : 0.5, 0.0, 1.0);
  s.hopSeconds = std::clamp(std::isfinite(s.hopSeconds) ? s.hopSeconds : 0.0025, 0.001, 0.02);
  s.a4 = std::clamp(std::isfinite(s.a4) ? s.a4 : 440.0, 380.0, 500.0);
  auto report = [&](double f) {
    if (progress) progress(static_cast<float>(std::clamp(f, 0.0, 1.0)));
  };

  // Clean input copy (non-finite samples read as silence).
  std::vector<float> x(static_cast<size_t>(n));
  for (int64_t i = 0; i < n; ++i) {
    const float v = mono[i];
    x[static_cast<size_t>(i)] = std::isfinite(v) ? std::clamp(v, -8.f, 8.f) : 0.f;
  }

  // DC and rumble out (zero-phase one-pole high-pass at 20 Hz, both ways).
  {
    const double c = std::exp(-2.0 * kPi * 20.0 / sr);
    for (int pass = 0; pass < 2; ++pass) {
      double xp = 0, y = 0;
      bool first = true;
      auto step = [&](float& v) {
        if (first) xp = v, first = false;
        y = c * (y + v - xp);
        xp = v;
        v = static_cast<float>(y);
      };
      if (pass == 0)
        for (int64_t i = 0; i < n; ++i) step(x[static_cast<size_t>(i)]);
      else
        for (int64_t i = n - 1; i >= 0; --i) step(x[static_cast<size_t>(i)]);
    }
  }

  // ---- 1. pitch candidates per frame
  const int dec = std::max(1, static_cast<int>(std::lround(sr / 48000.0)));
  const double dsr = sr / dec;
  const int64_t nd = n / dec;
  std::vector<float> xd(static_cast<size_t>(std::max<int64_t>(nd, 1)));
  for (int64_t i = 0; i < nd; ++i) {
    double acc = 0;
    for (int k = 0; k < dec; ++k) acc += x[static_cast<size_t>(i * dec + k)];
    xd[static_cast<size_t>(i)] = static_cast<float>(acc / dec);
  }
  const int hopD = std::max(1, static_cast<int>(std::lround(s.hopSeconds * dsr)));
  const int hop = hopD * dec;
  const int64_t F = (n + hop - 1) / hop;
  FrameYin yin;
  yin.configure(dsr, s.fminHz, s.fmaxHz, s.sensitivity, s.a4);
  const int span = yin.span(), W = yin.window(), tmax = yin.tmax();

  // Level per frame (10 ms window, full rate) and the gate.
  std::vector<double> pre(static_cast<size_t>(n) + 1, 0.0);
  for (int64_t i = 0; i < n; ++i) pre[static_cast<size_t>(i + 1)] = pre[static_cast<size_t>(i)] + static_cast<double>(x[static_cast<size_t>(i)]) * x[static_cast<size_t>(i)];
  // Half-window: 5 ms, or more so the window spans 1.5 periods of the lowest pitch (a shorter one
  // ripples with each period of a low voice and fakes dips and onsets).
  const int64_t lw = std::max<int64_t>(8, static_cast<int64_t>(std::max(0.005, 0.75 / s.fminHz) * sr));
  std::vector<float> lev(static_cast<size_t>(F));
  double peakDb = -200;
  for (int64_t f = 0; f < F; ++f) {
    const int64_t c = f * hop, a = gl::clampSafe<int64_t>(c - lw, 0, n), b = gl::clampSafe<int64_t>(c + lw, 0, n);
    const double e = b > a ? (pre[static_cast<size_t>(b)] - pre[static_cast<size_t>(a)]) / static_cast<double>(b - a) : 0.0;
    const double db = 10.0 * std::log10(e + 1e-14);
    lev[static_cast<size_t>(f)] = static_cast<float>(db);
    peakDb = std::max(peakDb, db);
  }
  const double gateDb = std::max(-72.0, peakDb - 50.0);

  std::vector<Cand> cands(static_cast<size_t>(F) * kMaxCands);
  std::vector<uint8_t> ncand(static_cast<size_t>(F), 0);
  std::vector<float> frameBuf(static_cast<size_t>(span));
  for (int64_t f = 0; f < F; ++f) {
    if ((f & 255) == 0) {
      if (cancelled(cancel)) return out = MelodicAnalysis{}, false;
      report(0.7 * static_cast<double>(f) / static_cast<double>(F));
    }
    if (lev[static_cast<size_t>(f)] < gateDb) continue;
    // Window start so the window is centred on the frame when the lag is the largest one; the
    // actual centre for a lag tau lies (tmax - tau) / 2 earlier and is corrected below.
    const int64_t c = (f * hop) / dec, st = c - (W + tmax) / 2;
    for (int j = 0; j < span; ++j) {
      const int64_t k = st + j;
      frameBuf[static_cast<size_t>(j)] = k >= 0 && k < nd ? xd[static_cast<size_t>(k)] : 0.f;
    }
    Cand* cf = &cands[static_cast<size_t>(f) * kMaxCands];
    const int nc = yin.analyse(frameBuf.data(), cf);
    ncand[static_cast<size_t>(f)] = static_cast<uint8_t>(nc);
    // Breathy voices: the dips stay shallow (noise fills the difference) so few thresholds pick
    // them, yet a dip well under the level noise reaches is periodicity. A second voicing cue from
    // the deepest dip lifts the candidates' total to at least that.
    if (nc > 0) {
      double pv = 0;
      for (int q = 0; q < nc; ++q) pv += cf[q].p;
      const double theta = 0.33 + 0.12 * (s.sensitivity - 0.5) * 2.0;
      const double pv2 = 0.97 / (1.0 + std::exp((yin.lastMin() - theta) / 0.04));
      if (pv2 > pv && pv > 1e-9) {
        const double g = pv2 / pv;
        for (int q = 0; q < nc; ++q) cf[q].p = static_cast<float>(cf[q].p * g);
      }
    }
  }
  report(0.7);

  // ---- Viterbi over candidates + an unvoiced state.
  const double kJump = 2.0;     // cost per semitone moved between frames
  const double kSwitch = 2.5;   // cost of switching voiced <-> unvoiced
  const int S = kMaxCands + 1;  // state kMaxCands = unvoiced
  std::vector<double> cost(S), next(S);
  std::vector<uint8_t> back(static_cast<size_t>(F) * S, 0);
  auto obs = [&](int64_t f, int k) {
    const int nc = ncand[static_cast<size_t>(f)];
    double pv = 0;
    for (int q = 0; q < nc; ++q) pv += cands[static_cast<size_t>(f) * kMaxCands + q].p;
    pv = std::min(pv, 0.999);
    if (k == kMaxCands) return -std::log(std::max(1.0 - pv, 1e-4));
    if (k >= nc) return 1e30;
    return -std::log(std::max(static_cast<double>(cands[static_cast<size_t>(f) * kMaxCands + k].p), 1e-4));
  };
  for (int k = 0; k < S; ++k) cost[static_cast<size_t>(k)] = obs(0, k);
  for (int64_t f = 1; f < F; ++f) {
    if ((f & 4095) == 0 && cancelled(cancel)) return out = MelodicAnalysis{}, false;
    const int pc = ncand[static_cast<size_t>(f - 1)], nc = ncand[static_cast<size_t>(f)];
    for (int k = 0; k < S; ++k) {
      next[static_cast<size_t>(k)] = 1e30;
      if (k < kMaxCands && k >= nc) continue;
      const double o = obs(f, k);
      double bestC = 1e30;
      int bestP = kMaxCands;
      for (int p = 0; p < S; ++p) {
        if (p < kMaxCands && p >= pc) continue;
        double tc = cost[static_cast<size_t>(p)];
        if (tc >= 1e29) continue;
        const bool pv = p < kMaxCands, cv = k < kMaxCands;
        if (pv && cv) {
          const double dm = std::fabs(cands[static_cast<size_t>(f) * kMaxCands + k].midi - cands[static_cast<size_t>(f - 1) * kMaxCands + p].midi);
          tc += kJump * dm;
        } else if (pv != cv) {
          tc += kSwitch;
        }
        if (tc < bestC) bestC = tc, bestP = p;
      }
      next[static_cast<size_t>(k)] = bestC + o;
      back[static_cast<size_t>(f) * S + k] = static_cast<uint8_t>(bestP);
    }
    // Renormalise to keep the numbers small.
    double mn = 1e30;
    for (double v : next) mn = std::min(mn, v);
    for (int k = 0; k < S; ++k) cost[static_cast<size_t>(k)] = next[static_cast<size_t>(k)] < 1e29 ? next[static_cast<size_t>(k)] - mn : 1e30;
  }
  std::vector<int> path(static_cast<size_t>(F), kMaxCands);
  {
    int k = kMaxCands;
    double mn = 1e30;
    for (int q = 0; q < S; ++q)
      if (cost[static_cast<size_t>(q)] < mn) mn = cost[static_cast<size_t>(q)], k = q;
    for (int64_t f = F - 1; f >= 0; --f) {
      path[static_cast<size_t>(f)] = k;
      if (f > 0) k = back[static_cast<size_t>(f) * S + k];
    }
  }
  report(0.76);

  // Picked pitch per frame at its true window centre, then resampled onto the frame grid.
  std::vector<double> tA(static_cast<size_t>(F)), mA(static_cast<size_t>(F), 0.0);
  std::vector<float> vprob(static_cast<size_t>(F), 0.f);
  for (int64_t f = 0; f < F; ++f) {
    const int nc = ncand[static_cast<size_t>(f)];
    double pv = 0;
    for (int q = 0; q < nc; ++q) pv += cands[static_cast<size_t>(f) * kMaxCands + q].p;
    vprob[static_cast<size_t>(f)] = static_cast<float>(std::min(1.0, pv));
    const int k = path[static_cast<size_t>(f)];
    tA[static_cast<size_t>(f)] = static_cast<double>(f);
    if (k < kMaxCands) {
      const Cand& c = cands[static_cast<size_t>(f) * kMaxCands + k];
      mA[static_cast<size_t>(f)] = c.midi;
      tA[static_cast<size_t>(f)] = static_cast<double>(f) + (c.tau - tmax) * 0.5 * dec / hop;
    }
  }
  std::vector<float> f0(static_cast<size_t>(F), 0.f);
  for (int64_t f = 0; f < F; ++f) {
    if (mA[static_cast<size_t>(f)] <= 0) continue;
    // Actual times run up to a few frames early: find the voiced pair around f.
    int64_t j = f;
    while (j + 1 < F && mA[static_cast<size_t>(j + 1)] > 0 && tA[static_cast<size_t>(j + 1)] <= static_cast<double>(f)) ++j;
    if (j + 1 < F && mA[static_cast<size_t>(j + 1)] > 0 && tA[static_cast<size_t>(j)] <= static_cast<double>(f) && tA[static_cast<size_t>(j + 1)] > tA[static_cast<size_t>(j)]) {
      const double u = (static_cast<double>(f) - tA[static_cast<size_t>(j)]) / (tA[static_cast<size_t>(j + 1)] - tA[static_cast<size_t>(j)]);
      f0[static_cast<size_t>(f)] = static_cast<float>(mA[static_cast<size_t>(j)] + (mA[static_cast<size_t>(j + 1)] - mA[static_cast<size_t>(j)]) * std::clamp(u, 0.0, 1.0));
    } else {
      f0[static_cast<size_t>(f)] = static_cast<float>(mA[static_cast<size_t>(j)]);
    }
  }
  // Single-frame voiced or unvoiced blips are noise.
  for (int64_t f = 1; f + 1 < F; ++f) {
    if (f0[static_cast<size_t>(f)] > 0 && f0[static_cast<size_t>(f - 1)] <= 0 && f0[static_cast<size_t>(f + 1)] <= 0) f0[static_cast<size_t>(f)] = 0;
  }

  out.sampleRate = sr;
  out.frames = n;
  out.hop = hop;
  out.settings = s;
  out.voicing = std::move(vprob);
  out.levelDb = lev;
  const double fr = sr / hop;  // frames per second
  auto msFrames = [&](double ms) { return std::max<int64_t>(1, static_cast<int64_t>(std::lround(ms * 0.001 * fr))); };

  // ---- 5a. voiced runs (gaps under 30 ms bridged)
  struct Run {
    int64_t a, b;  // frames [a, b)
  };
  std::vector<Run> runs;
  {
    const int64_t gap = msFrames(30), minRun = msFrames(40);
    int64_t f = 0;
    while (f < F) {
      while (f < F && f0[static_cast<size_t>(f)] <= 0) ++f;
      if (f >= F) break;
      const int64_t a = f;
      while (f < F && f0[static_cast<size_t>(f)] > 0) ++f;
      if (!runs.empty() && a - runs.back().b < gap) runs.back().b = f;
      else runs.push_back({a, f});
    }
    runs.erase(std::remove_if(runs.begin(), runs.end(), [&](const Run& r) { return r.b - r.a < minRun; }), runs.end());
  }
  // Bridged pitch (gaps filled linearly) and the centre line: a running median about one vibrato
  // cycle long keeps note steps where they are and removes the vibrato swing.
  std::vector<float> pb(static_cast<size_t>(F), 0.f), cen(static_cast<size_t>(F), 0.f);
  {
    const int64_t half = msFrames(90);
    std::vector<double> win;
    win.reserve(static_cast<size_t>(2 * half + 2));
    for (const Run& r : runs) {
      int64_t last = -1;
      for (int64_t f = r.a; f < r.b; ++f) {
        if (f0[static_cast<size_t>(f)] > 0) {
          if (last >= 0 && f - last > 1)
            for (int64_t g = last + 1; g < f; ++g)
              pb[static_cast<size_t>(g)] = static_cast<float>(f0[static_cast<size_t>(last)] + (f0[static_cast<size_t>(f)] - f0[static_cast<size_t>(last)]) * static_cast<double>(g - last) / static_cast<double>(f - last));
          pb[static_cast<size_t>(f)] = f0[static_cast<size_t>(f)];
          last = f;
        }
      }
      for (int64_t f = r.a; f < r.b; ++f) {
        win.clear();
        for (int64_t g = std::max(r.a, f - half); g < std::min(r.b, f + half + 1); ++g) win.push_back(pb[static_cast<size_t>(g)]);
        cen[static_cast<size_t>(f)] = static_cast<float>(median(win));
      }
    }
  }
  report(0.8);

  // ---- 3. onsets: vocal level rises merged with the stretch engine's percussive onsets
  std::vector<int64_t> onsets;
  {
    const double rise = 9.0 - 4.0 * s.sensitivity;
    const int64_t within = msFrames(25), spacing = msFrames(50);
    int64_t last = -spacing;
    for (int64_t f = within; f < F; ++f) {
      const double now = lev[static_cast<size_t>(f)];
      if (now < gateDb + 6) continue;
      double lo = now;
      for (int64_t g = f - within; g < f; ++g) lo = std::min(lo, static_cast<double>(lev[static_cast<size_t>(g)]));
      if (now - lo < rise || f - last < spacing) continue;
      // Only at the top of the rise: the frame where the next one no longer climbs much.
      if (f + 1 < F && lev[static_cast<size_t>(f + 1)] > now + 0.5) continue;
      // The steepest step of the rise is the onset.
      int64_t at = f;
      double best = -1e9;
      for (int64_t g = f - within + 1; g <= f; ++g) {
        const double d = lev[static_cast<size_t>(g)] - lev[static_cast<size_t>(g - 1)];
        if (d > best) best = d, at = g;
      }
      onsets.push_back(at * hop);
      last = f;
    }
    if (cancelled(cancel)) return out = MelodicAnalysis{}, false;
    const std::vector<int64_t> perc = gl::stretch::detectOnsets(x.data(), n, sr, s.sensitivity);
    const int64_t near = static_cast<int64_t>(0.02 * sr);
    for (int64_t p : perc) {
      bool dup = false;
      for (int64_t o : onsets)
        if (std::llabs(o - p) < near) dup = true;
      if (!dup) onsets.push_back(p);
    }
    std::sort(onsets.begin(), onsets.end());
  }
  report(0.84);

  // ---- 5b. split runs into notes
  struct Seg {
    int64_t a, b;
  };
  std::vector<Seg> segs;
  std::vector<int64_t> reattacks;  // frames where a level dip with an onset cut a run (a real new attack)
  const double thr = 0.6 - 0.3 * (s.sensitivity - 0.5);  // semitones
  {
    const int64_t hold = msFrames(40), settle = msFrames(120), back = msFrames(60);
    const double follow = 1.0 - std::exp(-1.0 / (0.15 * fr));
    for (const Run& r : runs) {
      std::vector<int64_t> cuts;
      // Level dips followed by an onset: the same pitch sung again.
      {
        const int64_t look = msFrames(150), on0 = static_cast<int64_t>(-0.01 * sr), on1 = static_cast<int64_t>(0.04 * sr);
        for (int64_t f = r.a + msFrames(60); f < r.b - msFrames(60); ++f) {
          const double v = lev[static_cast<size_t>(f)];
          if (v > lev[static_cast<size_t>(f - 1)] || v > lev[static_cast<size_t>(f + 1)]) continue;
          double l = -1e9, rr = -1e9;
          for (int64_t g = std::max(r.a, f - look); g < f; ++g) l = std::max(l, static_cast<double>(lev[static_cast<size_t>(g)]));
          for (int64_t g = f + 1; g < std::min(r.b, f + look); ++g) rr = std::max(rr, static_cast<double>(lev[static_cast<size_t>(g)]));
          if (l - v < 6 || rr - v < 6) continue;
          bool on = false;
          for (int64_t o : onsets)
            if (o - f * hop >= on0 && o - f * hop <= on1) on = true;
          if (on) cuts.push_back(f), reattacks.push_back(f);
        }
      }
      // Pitch moves of the centre line.
      int64_t start = r.a;
      double ref;
      {
        std::vector<double> w;
        for (int64_t g = r.a; g < std::min(r.b, r.a + settle); ++g) w.push_back(cen[static_cast<size_t>(g)]);
        ref = median(w);
      }
      bool settled = false;
      int64_t count = 0;
      int sign = 0;
      for (int64_t f = r.a; f < r.b; ++f) {
        const double dev = cen[static_cast<size_t>(f)] - ref;
        if (std::fabs(dev) <= thr) {
          settled = true;
          count = 0;
          ref += (cen[static_cast<size_t>(f)] - ref) * follow;
          continue;
        }
        if (!settled) continue;  // a scoop into the note's own pitch
        const int sg = dev > 0 ? 1 : -1;
        count = sg == sign ? count + 1 : 1;
        sign = sg;
        if (count < hold) continue;
        std::vector<double> w;
        for (int64_t g = f - hold + 1; g <= f; ++g) w.push_back(cen[static_cast<size_t>(g)]);
        const double nref = median(w), mid = 0.5 * (ref + nref);
        int64_t cut = f - hold + 1;
        for (int64_t g = std::max(start + 1, f - hold - back); g <= f; ++g)
          if ((cen[static_cast<size_t>(g)] - mid) * sg >= 0) {
            cut = g;
            break;
          }
        cuts.push_back(cut);
        start = cut;
        ref = nref;
        count = 0;
        sign = 0;
        settled = true;
      }
      std::sort(cuts.begin(), cuts.end());
      cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
      int64_t a = r.a;
      for (int64_t c : cuts) {
        if (c <= a || c >= r.b) continue;
        segs.push_back({a, c});
        a = c;
      }
      segs.push_back({a, r.b});
    }
  }
  // Join fragments: anything under 60 ms, and glides (under 100 ms with no steady pitch), to the
  // neighbour it touches with the nearer pitch.
  {
    auto segPitch = [&](const Seg& g) {
      std::vector<double> w;
      for (int64_t f = g.a; f < g.b; ++f) w.push_back(cen[static_cast<size_t>(f)]);
      return median(w);
    };
    auto spread = [&](const Seg& g) {
      double lo = 1e9, hi = -1e9;
      for (int64_t f = g.a; f < g.b; ++f) lo = std::min(lo, static_cast<double>(cen[static_cast<size_t>(f)])), hi = std::max(hi, static_cast<double>(cen[static_cast<size_t>(f)]));
      return hi - lo;
    };
    const int64_t minLen = msFrames(60), glideLen = msFrames(100);
    bool changed = true;
    while (changed) {
      changed = false;
      for (size_t i = 0; i < segs.size(); ++i) {
        const Seg g = segs[i];
        const int64_t len = g.b - g.a;
        if (len >= glideLen || (len >= minLen && spread(g) < thr * 0.8)) continue;
        const bool hasL = i > 0 && segs[i - 1].b == g.a, hasR = i + 1 < segs.size() && segs[i + 1].a == g.b;
        if (!hasL && !hasR) continue;
        const double pg = segPitch(g);
        bool toL = hasL;
        if (hasL && hasR) toL = std::fabs(segPitch(segs[i - 1]) - pg) <= std::fabs(segPitch(segs[i + 1]) - pg);
        if (toL) segs[i - 1].b = g.b;
        else segs[i + 1].a = g.a;
        segs.erase(segs.begin() + static_cast<std::ptrdiff_t>(i));
        changed = true;
        break;
      }
    }
    segs.erase(std::remove_if(segs.begin(), segs.end(), [&](const Seg& g) { return g.b - g.a < msFrames(40); }), segs.end());
  }
  // Fast runs: one sung run of three or more quick pitch steps (each under 200 ms, no new attack between them) is
  // one gesture, not a note per step; the steps are grouped while they keep moving the same way and
  // stay within a fifth, and a step that holds (200 ms or more), a turn of direction or a new attack
  // starts the next note. Higher sensitivity (0.75 and up) keeps every step its own note.
  if (s.sensitivity < 0.75 && segs.size() > 1) {
    std::sort(reattacks.begin(), reattacks.end());
    const int64_t quick = msFrames(200), near = msFrames(12);
    auto segPitch = [&](const Seg& g) {
      std::vector<double> w;
      for (int64_t f = g.a; f < g.b; ++f) w.push_back(cen[static_cast<size_t>(f)]);
      return median(w);
    };
    auto attackAt = [&](int64_t f) {
      auto it = std::lower_bound(reattacks.begin(), reattacks.end(), f - near);
      return it != reattacks.end() && *it <= f + near;
    };
    std::vector<double> pitch(segs.size());
    for (size_t i = 0; i < segs.size(); ++i) pitch[i] = segPitch(segs[i]);
    std::vector<Seg> grouped;
    size_t i = 0;
    while (i < segs.size()) {
      Seg g = segs[i];
      double lo = pitch[i], hi = pitch[i];
      int dir = 0;
      size_t j = i;
      while (j + 1 < segs.size()) {
        const Seg& a = segs[j];
        const Seg& b = segs[j + 1];
        if (a.b != b.a || a.b - a.a >= quick || b.b - b.a >= quick || attackAt(b.a)) break;
        const double step = pitch[j + 1] - pitch[j];
        const int d = step > 0 ? 1 : -1;
        if (dir != 0 && d != dir) break;
        const double nlo = std::min(lo, pitch[j + 1]), nhi = std::max(hi, pitch[j + 1]);
        if (nhi - nlo > 7.5) break;
        lo = nlo, hi = nhi, dir = d;
        g.b = b.b;
        ++j;
      }
      if (j < i + 2) j = i, g = segs[i];  // two quick notes are two notes: a run has three steps or more
      grouped.push_back(g);
      i = j + 1;
    }
    segs = std::move(grouped);
    // Then, with no new attack between them: a touching neighbour at the same pitch (under 35 cents
    // apart: the centre line wandered, the note went on) is the same note, and a touching
    // piece under 150 ms (a wobble or a glide step, nothing held) joins the neighbour nearer in pitch.
    const int64_t wobble = msFrames(150);
    bool changed = true;
    while (changed && segs.size() > 1) {
      changed = false;
      for (size_t k = 0; k + 1 < segs.size(); ++k) {
        if (segs[k].b != segs[k + 1].a || attackAt(segs[k + 1].a)) continue;
        if (std::fabs(segPitch(segs[k]) - segPitch(segs[k + 1])) < 0.35) {
          segs[k].b = segs[k + 1].b;
          segs.erase(segs.begin() + static_cast<std::ptrdiff_t>(k + 1));
          changed = true;
          break;
        }
      }
      if (changed) continue;
      for (size_t k = 0; k < segs.size(); ++k) {
        const Seg g = segs[k];
        if (g.b - g.a >= wobble) continue;
        const bool hasL = k > 0 && segs[k - 1].b == g.a && !attackAt(g.a), hasR = k + 1 < segs.size() && segs[k + 1].a == g.b && !attackAt(g.b);
        if (!hasL && !hasR) continue;
        const double pg = segPitch(g);
        bool toL = hasL;
        if (hasL && hasR) toL = std::fabs(segPitch(segs[k - 1]) - pg) <= std::fabs(segPitch(segs[k + 1]) - pg);
        if (toL) segs[k - 1].b = g.b;
        else segs[k + 1].a = g.a;
        segs.erase(segs.begin() + static_cast<std::ptrdiff_t>(k));
        changed = true;
        break;
      }
    }
  }
  report(0.88);

  // ---- per-note fit
  {
    std::vector<std::pair<double, double>> wm;
    std::vector<double> tt, rr;
    for (const Seg& g : segs) {
      Note nt;
      nt.start = g.a * hop;
      nt.end = std::min<int64_t>(n, g.b * hop);
      const int64_t len = g.b - g.a, trim = std::min(len / 6, msFrames(40));
      wm.clear();
      double e = 0, conf = 0;
      int cnt = 0;
      for (int64_t f = g.a; f < g.b; ++f) {
        const double w = std::pow(10.0, lev[static_cast<size_t>(f)] / 20.0);
        e += w * w;
        conf += out.voicing[static_cast<size_t>(f)];
        ++cnt;
        if (f >= g.a + trim && f < g.b - trim && f0[static_cast<size_t>(f)] > 0) wm.push_back({f0[static_cast<size_t>(f)], w});
      }
      if (wm.empty())
        for (int64_t f = g.a; f < g.b; ++f)
          if (pb[static_cast<size_t>(f)] > 0) wm.push_back({pb[static_cast<size_t>(f)], 1.0});
      nt.pitch = static_cast<float>(weightedMedian(wm));
      nt.levelDb = static_cast<float>(10.0 * std::log10(e / std::max(1, cnt) + 1e-14));
      nt.confidence = static_cast<float>(conf / std::max(1, cnt));
      double dr = 0;
      int dn = 0;
      for (int64_t f = g.a; f < g.b; ++f)
        if (cen[static_cast<size_t>(f)] > 0) dr += std::pow(cen[static_cast<size_t>(f)] - nt.pitch, 2), ++dn;
      nt.drift = static_cast<float>(dn ? std::sqrt(dr / dn) : 0.0);
      // Vibrato: the swing around the centre line.
      const double dur = static_cast<double>(len) / fr;
      if (dur >= 0.3) {
        tt.clear(), rr.clear();
        for (int64_t f = g.a; f < g.b; ++f)
          if (f0[static_cast<size_t>(f)] > 0) tt.push_back(static_cast<double>(f - g.a) / fr), rr.push_back(f0[static_cast<size_t>(f)] - cen[static_cast<size_t>(f)]);
        double bestA = 0, bestR = 0, bestR2 = 0;
        for (double rate = 3.0; rate <= 9.0 + 1e-9; rate += 0.05) {
          if (dur * rate < 1.5) continue;
          double r2 = 0;
          const double A = sineFit(tt, rr, 0, tt.size(), rate, r2);
          if (r2 > bestR2) bestR2 = r2, bestA = A, bestR = rate;
        }
        if (bestR2 > 0.4 && bestA > 0.04) {
          // The centre line keeps a little of the swing when the rate is far from the median's
          // length; refit on the raw pitch around the note's pitch line for the depth.
          nt.vibRate = static_cast<float>(bestR);
          nt.vibDepth = static_cast<float>(bestA);
          const size_t m = tt.size(), third = m / 3;
          double r2 = 0;
          nt.vibStart = static_cast<float>(sineFit(tt, rr, 0, std::max<size_t>(third, 4), bestR, r2));
          nt.vibEnd = static_cast<float>(sineFit(tt, rr, m - std::max<size_t>(third, 4), m, bestR, r2));
          // Onset: the first one-cycle window with half the depth.
          const double cyc = 1.0 / bestR;
          nt.vibOnset = static_cast<float>(dur);
          size_t a = 0;
          for (size_t b = 0; b < m; ++b) {
            while (a < b && tt[b] - tt[a] > cyc) ++a;
            if (tt[b] - tt[a] < 0.95 * cyc) continue;
            const double A = sineFit(tt, rr, a, b + 1, bestR, r2);
            if (A >= 0.5 * bestA) {
              nt.vibOnset = static_cast<float>(tt[a]);
              break;
            }
          }
        }
      }
      out.notes.push_back(nt);
    }
  }
  report(0.9);
  if (cancelled(cancel)) return out = MelodicAnalysis{}, false;

  // ---- 2. pitch marks on voiced stretches
  out.f0 = f0;  // pitchAt() reads it
  {
    // Zero-phase low-pass (two one-pole passes each way at 700 Hz) for the first mark of a stretch.
    std::vector<float> lp(x);
    const double c = 1.0 - std::exp(-2.0 * kPi * 700.0 / sr);
    for (int pass = 0; pass < 2; ++pass) {
      double y = 0;
      for (int64_t i = 0; i < n; ++i) y += (lp[static_cast<size_t>(i)] - y) * c, lp[static_cast<size_t>(i)] = static_cast<float>(y);
      y = 0;
      for (int64_t i = n - 1; i >= 0; --i) y += (lp[static_cast<size_t>(i)] - y) * c, lp[static_cast<size_t>(i)] = static_cast<float>(y);
    }
    auto ncc = [&](int64_t a, int64_t b, int half) {
      double sxy = 0, ea = 0, eb = 0;
      for (int k = -half; k <= half; ++k) {
        const int64_t ia = a + k, ib = b + k;
        const double u = ia >= 0 && ia < n ? x[static_cast<size_t>(ia)] : 0.0, v = ib >= 0 && ib < n ? x[static_cast<size_t>(ib)] : 0.0;
        sxy += u * v, ea += u * u, eb += v * v;
      }
      return sxy / std::sqrt(ea * eb + 1e-20);
    };
    auto periodAt = [&](int64_t pos) {
      const double m = pitchAtV2(out, pos);
      return m > 0 ? sr / (s.a4 * std::exp2((m - 69.0) / 12.0)) : 0.0;
    };
    int64_t f = 0;
    while (f < F) {
      while (f < F && f0[static_cast<size_t>(f)] <= 0) ++f;
      if (f >= F) break;
      const int64_t a = f;
      while (f < F && f0[static_cast<size_t>(f)] > 0) ++f;
      const int64_t sa = a * hop, sb = std::min<int64_t>(n, f * hop);
      double T = periodAt(sa);
      if (T <= 2) continue;
      int64_t pos = sa;
      float pk = -1e30f;
      for (int64_t k = sa; k < std::min<int64_t>(sb, sa + static_cast<int64_t>(T) + 1); ++k)
        if (lp[static_cast<size_t>(k)] > pk) pk = lp[static_cast<size_t>(k)], pos = k;
      out.marks.push_back(pos);
      for (;;) {
        T = periodAt(pos);
        if (T <= 2) {
          // Inside a bridged frame: step to the next voiced frame's period.
          const double m2 = pitchAtV2(out, pos + hop);
          if (m2 <= 0) break;
          T = sr / (s.a4 * std::exp2((m2 - 69.0) / 12.0));
        }
        const int half = static_cast<int>(T * 0.5);
        const int64_t lo = pos + static_cast<int64_t>(0.8 * T), hi = pos + static_cast<int64_t>(1.2 * T) + 1;
        if (lo >= sb) break;
        int64_t bestK = pos + static_cast<int64_t>(T + 0.5);
        double bv = -2;
        for (int64_t k = lo; k <= hi; ++k) {
          const double v = ncc(pos, k, half);
          if (v > bv) bv = v, bestK = k;
        }
        if (bestK >= sb) break;
        out.marks.push_back(bestK);
        pos = bestK;
      }
      if (cancelled(cancel)) return out = MelodicAnalysis{}, false;
    }
  }
  report(0.96);

  // ---- 4. consonants: unvoiced, non-silent spans
  {
    const double floorDb = std::max(gateDb, peakDb - 45.0);
    const int64_t minSpan = msFrames(5);
    int64_t f = 0;
    while (f < F) {
      while (f < F && (f0[static_cast<size_t>(f)] > 0 || lev[static_cast<size_t>(f)] < floorDb)) ++f;
      if (f >= F) break;
      const int64_t a = f;
      while (f < F && f0[static_cast<size_t>(f)] <= 0 && lev[static_cast<size_t>(f)] >= floorDb) ++f;
      if (f - a < minSpan) continue;
      ConsonantSpan cs;
      cs.start = a * hop;
      cs.end = std::min<int64_t>(n, f * hop);
      double e = 0, dsum = 0;
      for (int64_t i = std::max<int64_t>(1, cs.start); i < cs.end; ++i) {
        const double v = x[static_cast<size_t>(i)], d = v - x[static_cast<size_t>(i - 1)];
        e += v * v, dsum += d * d;
      }
      const double ratio = e > 0 ? dsum / e : 0.0;  // 2(1 - cos w) for a tone: high = bright
      cs.levelDb = static_cast<float>(10.0 * std::log10(e / std::max<int64_t>(1, cs.end - cs.start) + 1e-14));
      const double dur = static_cast<double>(cs.end - cs.start) / sr;
      // A plosive: short, its loudest moment right at the start (a burst out of silence), then dying.
      double before = a > 0 ? lev[static_cast<size_t>(a - 1)] : -120.0, peak = -200;
      int64_t peakAt = a;
      for (int64_t g = std::max<int64_t>(0, a - msFrames(10)); g < a; ++g) before = std::min(before, static_cast<double>(lev[static_cast<size_t>(g)]));
      for (int64_t g = a; g < f; ++g)
        if (lev[static_cast<size_t>(g)] > peak) peak = lev[static_cast<size_t>(g)], peakAt = g;
      const bool burst = peakAt - a <= msFrames(15) && peak - before >= 15;
      if (dur <= 0.04 && burst) cs.kind = SpanKind::Plosive;
      else if (ratio > 0.9) cs.kind = SpanKind::Sibilant;
      else cs.kind = SpanKind::Breath;
      out.consonants.push_back(cs);
    }
  }

  // ---- 6. key
  out.tuning = static_cast<float>(estimateTuningV2(out.notes));
  detectKeyV2(out.notes, sr, out.key, out.key2, out.tuning);
  {
    double dev = 0;
    for (const Note& nt : out.notes) dev += std::fabs(nt.pitch - std::round(nt.pitch));
    out.meanDeviation = out.notes.empty() ? 0.f : static_cast<float>(dev / static_cast<double>(out.notes.size()));
  }
  out.centre = std::move(cen);
  out.onsets = std::move(onsets);
  report(1.0);
  out.analyserVersion = 2;
  return true;
}

}  // namespace gl::pitch::frozen
