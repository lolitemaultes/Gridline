// Gridline - Scribe melodic analysis (K-84 phase 1). See MelodicAnalysis.h for the steps.
#include "MelodicAnalysis.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include "../TimeStretch.h"
#include "ScribePool.h"
#include "Yin.h"
#include "../../core/ClampSafe.h"

namespace gl::pitch {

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

// Analyser 3 (K-470 K3): the octave check. A magnitude spectrum of the frame (Hann; 2048 points at about 48 kHz,
// 4096 when a candidate is low, so neighbouring harmonics of a low voice stay apart) tells a pitch from its
// sub-harmonics: a candidate at f / m (m = 2, 3) has energy only on every m-th of its harmonics (those of f), a
// true pitch on all of them; and a candidate at 2 f has the odd harmonics of f between its own.
class FrameSpec {
 public:
  void configure(double dsr) {
    dsr_ = dsr;
    fft_.setSize(4096);
    for (int b = 0; b < 2; ++b) {
      const int n = b ? 4096 : 2048;
      win_[b].resize(static_cast<size_t>(n));
      for (int j = 0; j < n; ++j) win_[b][static_cast<size_t>(j)] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * kPi * (j + 0.5) / n));
    }
    re_.assign(4096, 0.f), im_.assign(4096, 0.f), mag_.assign(2049, 0.f);
  }
  // x: the decimated signal (n samples); centre: the frame's centre sample there.
  void analyse(const float* x, int64_t n, int64_t centre, bool low) {
    n_ = low ? 4096 : 2048;
    const std::vector<float>& w = win_[low ? 1 : 0];
    const int64_t st = centre - n_ / 2;
    for (int j = 0; j < n_; ++j) {
      const int64_t k = st + j;
      re_[static_cast<size_t>(j)] = k >= 0 && k < n ? x[k] * w[static_cast<size_t>(j)] : 0.f;
      im_[static_cast<size_t>(j)] = 0.f;
    }
    fft_.run(re_.data(), im_.data(), n_, false);
    for (int k = 0; k <= n_ / 2; ++k) mag_[static_cast<size_t>(k)] = std::hypot(re_[static_cast<size_t>(k)], im_[static_cast<size_t>(k)]);
  }
  // The largest magnitude within a bin of hz.
  double at(double hz) const {
    const int b = static_cast<int>(std::lround(hz * n_ / dsr_));
    double v = 0;
    for (int k = std::max(1, b - 1); k <= std::min(n_ / 2 - 1, b + 1); ++k) v = std::max(v, static_cast<double>(mag_[static_cast<size_t>(k)]));
    return v;
  }
  // Mean magnitude on the harmonics k f (k = 1..up to 4.5 kHz, at most 12) that are not multiples of m, over the
  // mean on those that are: near 0 when f is a sub-harmonic (f = true / m), around 1 for a true pitch.
  double purity(double f, int m) const {
    const int K = gl::clampSafe(static_cast<int>(4500.0 / f), m, 12);
    double a = 0, b = 0;
    int na = 0, nb = 0;
    for (int k = 1; k <= K; ++k) {
      const double v = at(k * f);
      if (k % m) a += v, ++na;
      else b += v, ++nb;
    }
    if (na == 0 || nb == 0 || b <= 1e-12) return 1.0;
    return (a / na) / (b / nb);
  }

 private:
  FftF fft_;
  std::vector<float> win_[2], re_, im_, mag_;
  double dsr_ = 48000;
  int n_ = 2048;
};

// Analyser 3: notes as the best piecewise fit of the pitch line. Splits y[0..L) (semitones, one value per frame) into segments minimising sum(cost) + P per segment, where a
// segment's cost is its squared error around a constant, or around a constant plus a sinusoid at a vibrato rate
// (4..7.5 Hz) for segments long enough to hold 1.5 cycles (plus Pv). Boundaries every `step` frames, segments at
// least `minLen` frames. PELT pruning keeps it near linear.
struct NoteFit {
  static constexpr int kRates = 15;
  static constexpr int kSums = 17;  // per rate: the vibrato regressors and their products, prefix-summed
  double fr = 400;  // frames per second
  int step = 2, minLen = 20;
  double P = 6, Pv = 6, ramp = 2;
  std::vector<double> s1, sy, syy;  // prefix sums
  std::vector<double> pv;           // [(i * kRates + j) * kSums + q]
  double rate[kRates] = {};
  int L = 0;

  void prepare(const float* y, int n) {
    L = n;
    s1.assign(static_cast<size_t>(n) + 1, 0), sy = s1, syy = s1;
    pv.assign((static_cast<size_t>(n) + 1) * kRates * kSums, 0.0);
    for (int j = 0; j < kRates; ++j) rate[j] = 4.0 + 0.25 * j;
    for (int i = 0; i < n; ++i) {
      const double v = y[i], t = i / fr;
      const size_t k = static_cast<size_t>(i);
      s1[k + 1] = s1[k] + 1, sy[k + 1] = sy[k] + v, syy[k + 1] = syy[k] + v * v;
      for (int j = 0; j < kRates; ++j) {
        const double w = 2 * kPi * rate[j] * t, S = std::sin(w), C = std::cos(w);
        const double r[4] = {S, C, t * S, t * C};
        double add[kSums];
        int q = 0;
        for (int u = 0; u < 4; ++u) add[q++] = r[u];
        // products: SS SC CC tSS tSC tCC ttSS ttSC ttCC (tS*C = S*tC = tSC, so 9 distinct)
        add[q++] = S * S, add[q++] = S * C, add[q++] = C * C;
        add[q++] = t * S * S, add[q++] = t * S * C, add[q++] = t * C * C;
        add[q++] = t * t * S * S, add[q++] = t * t * S * C, add[q++] = t * t * C * C;
        for (int u = 0; u < 4; ++u) add[q++] = v * r[u];
        const double* prev = &pv[(k * kRates + static_cast<size_t>(j)) * kSums];
        double* cur = &pv[((k + 1) * kRates + static_cast<size_t>(j)) * kSums];
        for (int u = 0; u < kSums; ++u) cur[u] = prev[u] + add[u];
      }
    }
  }
  // Squared error of [a, b) around its best model, plus that model's penalty: a level, or (0.3 s and longer, 1.5
  // vibrato cycles at least) a level with a vibrato, or a level with a vibrato whose depth grows or fades linearly.
  double cost(int a, int b) const {
    const double n = b - a, Y = sy[static_cast<size_t>(b)] - sy[static_cast<size_t>(a)], YY = syy[static_cast<size_t>(b)] - syy[static_cast<size_t>(a)];
    const double flat = std::max(0.0, YY - Y * Y / n);
    double best = flat + P;
    if (n / fr < 0.3) return best;
    for (int j = 0; j < kRates; ++j) {
      if (n / fr * rate[j] < 1.5) continue;
      const double* A = &pv[(static_cast<size_t>(a) * kRates + static_cast<size_t>(j)) * kSums];
      const double* B = &pv[(static_cast<size_t>(b) * kRates + static_cast<size_t>(j)) * kSums];
      double d[kSums];
      for (int u = 0; u < kSums; ++u) d[u] = B[u] - A[u];
      // regressors r = S, C, tS, tC centred on their means; G = sum r r^T - (sum r)(sum r)^T / n, h = sum r y - ...
      const double R[4] = {d[0], d[1], d[2], d[3]};
      const double raw[4][4] = {{d[4], d[5], d[7], d[8]}, {d[5], d[6], d[8], d[9]}, {d[7], d[8], d[10], d[11]}, {d[8], d[9], d[11], d[12]}};
      double G[4][5];
      for (int u = 0; u < 4; ++u) {
        for (int x = 0; x < 4; ++x) G[u][x] = raw[u][x] - R[u] * R[x] / n;
        G[u][4] = d[13 + u] - R[u] * Y / n;
      }
      double h[4];
      for (int u = 0; u < 4; ++u) h[u] = G[u][4];
      // the constant-depth vibrato first (the sine and cosine alone)
      {
        const double det = G[0][0] * G[1][1] - G[0][1] * G[1][0];
        if (det > 1e-9 * n * n) {
          const double ws = (h[0] * G[1][1] - h[1] * G[0][1]) / det, wc = (h[1] * G[0][0] - h[0] * G[1][0]) / det;
          const double amp = std::hypot(ws, wc);
          if (amp >= 0.05 && amp <= 1.6) best = std::min(best, std::max(0.0, flat - (ws * h[0] + wc * h[1])) + P + Pv);
        }
      }
      // Gaussian elimination with a small ridge (a singular fit is skipped)
      bool ok = true;
      for (int u = 0; u < 4 && ok; ++u) {
        G[u][u] += 1e-9 * n;
        int piv = u;
        for (int x = u + 1; x < 4; ++x)
          if (std::fabs(G[x][u]) > std::fabs(G[piv][u])) piv = x;
        if (std::fabs(G[piv][u]) < 1e-12 * n) ok = false;
        if (!ok) break;
        if (piv != u)
          for (int x = 0; x < 5; ++x) std::swap(G[u][x], G[piv][x]);
        for (int x = u + 1; x < 4; ++x) {
          const double f = G[x][u] / G[u][u];
          for (int z = u; z < 5; ++z) G[x][z] -= f * G[u][z];
        }
      }
      if (!ok) continue;
      double w[4];
      for (int u = 3; u >= 0; --u) {
        double v = G[u][4];
        for (int x = u + 1; x < 4; ++x) v -= G[u][x] * w[x];
        w[u] = v / G[u][u];
      }
      // depth at the segment's two ends (t relative to the run start)
      const double t0 = a / fr, t1 = b / fr;
      const double d0 = std::hypot(w[0] + w[2] * t0, w[1] + w[3] * t0), d1 = std::hypot(w[0] + w[2] * t1, w[1] + w[3] * t1);
      if (std::max(d0, d1) < 0.05 || std::max(d0, d1) > 1.6) continue;
      const double gain = w[0] * h[0] + w[1] * h[1] + w[2] * h[2] + w[3] * h[3];
      best = std::min(best, std::max(0.0, flat - gain) + P + ramp * Pv);  // a growing or fading depth costs once more
    }
    return best;
  }
  // Boundaries (frame offsets, ascending, excluding 0 and L).
  std::vector<int> run() const {
    std::vector<int> cand;
    for (int t = 0; t < L; t += step) cand.push_back(t);
    if (cand.back() != L) cand.push_back(L);
    const size_t m = cand.size();
    std::vector<double> F(m, 1e300);
    std::vector<int> from(m, -1);
    F[0] = 0;
    std::vector<size_t> live{0};
    for (size_t e = 1; e < m; ++e) {
      const int b = cand[e];
      double bestF = 1e300;
      int bestS = -1;
      for (size_t s : live) {
        const int a = cand[s];
        if (b - a < minLen && !(a == 0 && b == L)) continue;
        if (F[s] >= 1e299) continue;
        const double v = F[s] + cost(a, b);
        if (v < bestF) bestF = v, bestS = static_cast<int>(s);
      }
      if (bestS < 0 && b == L) {  // a run shorter than minLen: one segment
        bestS = 0, bestF = cost(0, L);
      }
      F[e] = bestF, from[e] = bestS;
      // PELT: drop start points that can never win again
      std::vector<size_t> keep;
      for (size_t s : live) {
        const int a = cand[s];
        if (b - a < minLen || F[s] >= 1e299 || F[s] + cost(a, b) - P - Pv <= bestF) keep.push_back(s);
      }
      keep.push_back(e);
      live.swap(keep);
    }
    std::vector<int> cuts;
    for (int e = static_cast<int>(m) - 1; e > 0;) {
      const int s = from[static_cast<size_t>(e)];
      if (s < 0) break;
      if (s > 0) cuts.push_back(cand[static_cast<size_t>(s)]);
      e = s;
    }
    std::reverse(cuts.begin(), cuts.end());
    return cuts;
  }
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

double MelodicAnalysis::pitchAt(int64_t sample) const {
  if (hop <= 0 || f0.empty()) return 0;
  const double fi = static_cast<double>(sample) / hop;
  const int64_t i = static_cast<int64_t>(std::floor(fi));
  if (i < 0 || i >= static_cast<int64_t>(f0.size())) return 0;
  const float a = f0[static_cast<size_t>(i)];
  if (i + 1 >= static_cast<int64_t>(f0.size())) return a;
  const float b = f0[static_cast<size_t>(i + 1)];
  if (a <= 0 || b <= 0) return fi - static_cast<double>(i) < 0.5 ? a : b;
  return a + (b - a) * (fi - static_cast<double>(i));
}

double estimateTuning(const std::vector<Note>& notes) {
  double c = 0, s = 0;
  for (const Note& n : notes) {
    if (n.pitch <= 0 || n.end <= n.start) continue;
    const double w = static_cast<double>(n.end - n.start), a = 2.0 * kPi * (n.pitch - std::round(n.pitch));
    c += w * std::cos(a), s += w * std::sin(a);
  }
  if (c == 0 && s == 0) return 0.0;
  return std::atan2(s, c) / (2.0 * kPi);
}

void detectKeyFromNotes(const std::vector<Note>& notes, double sampleRate, KeyGuess& best, KeyGuess& second, double tuning) {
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

bool analyseMelodic(const float* mono, int64_t n, double sr, const MelodicSettings& sIn, MelodicAnalysis& out,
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
  int span = 0, W = 0, tmax = 0;
  {
    FrameYin yin;
    yin.configure(dsr, s.fminHz, s.fmaxHz, s.sensitivity, s.a4);
    span = yin.span(), W = yin.window(), tmax = yin.tmax();
  }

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
  // K-470 K2: frames are independent, so they are read in chunks on the Scribe pool, each thread with its own
  // reader; every frame writes only its own slots, so the result is the same for any number of threads.
  {
    constexpr int64_t kChunk = 256;
    const int chunks = static_cast<int>((F + kChunk - 1) / kChunk);
    std::unique_ptr<FrameYin> yins[ScribePool::kMaxThreads];
    std::vector<float> bufs[ScribePool::kMaxThreads];
    std::unique_ptr<FrameSpec> specs[ScribePool::kMaxThreads];
    std::atomic<int64_t> framesDone{0};
    // The octave check (analyser 3): a candidate whose harmonics show it is a sub-harmonic of a pitch in range, or
    // an octave above the pitch, keeps a small part of its probability.
    const double fLo = s.fminHz, fHi = s.fmaxHz;
    auto octaveCheck = [&](FrameSpec& sp, Cand* cf, int nc, int64_t centre) {
      // Only where the choice is between harmonically related candidates (a lag about 2 or 3 times another).
      bool related = false;
      for (int q = 0; q < nc && !related; ++q)
        for (int r = 0; r < nc && !related; ++r)
          for (int m = 2; m <= 3 && !related; ++m) related = std::fabs(cf[r].tau / std::max(1.0f, cf[q].tau) - m) < 0.06 * m;
      if (!related) return;
      double lowest = 1e9;
      for (int q = 0; q < nc; ++q) lowest = std::min(lowest, dsr / std::max(1.0f, cf[q].tau));
      sp.analyse(xd.data(), nd, centre, lowest < 110.0);
      for (int q = 0; q < nc; ++q) {
        const double f = dsr / std::max(1.0f, cf[q].tau);
        double g = 1.0;
        for (int m = 2; m <= 3; ++m) {
          if (f * m > fHi * 1.06) break;
          const double r = sp.purity(f, m);
          g = std::min(g, std::clamp(std::pow(r / 0.35, 2.0), 0.02, 1.0));
        }
        if (f / 2 >= fLo * 0.94) {
          const double r = sp.purity(f / 2, 2);  // energy between this candidate's harmonics: it is an octave high
          g = std::min(g, std::clamp(std::pow(0.5 / std::max(r, 1e-6), 2.0), 0.02, 1.0));
        }
        cf[q].p = static_cast<float>(cf[q].p * g);
      }
    };
    const std::function<void(int, int)> chunk = [&](int ci, int slot) {
      if (!yins[slot]) {
        yins[slot] = std::make_unique<FrameYin>();
        yins[slot]->configure(dsr, s.fminHz, s.fmaxHz, s.sensitivity, s.a4);
        bufs[slot].assign(static_cast<size_t>(span), 0.f);
        specs[slot] = std::make_unique<FrameSpec>();
        specs[slot]->configure(dsr);
      }
      FrameYin& yn = *yins[slot];
      std::vector<float>& frameBuf = bufs[slot];
      const int64_t f0c = static_cast<int64_t>(ci) * kChunk, f1c = std::min(F, f0c + kChunk);
      for (int64_t f = f0c; f < f1c; ++f) {
        if (lev[static_cast<size_t>(f)] < gateDb) continue;
        // Window start so the window is centred on the frame when the lag is the largest one; the
        // actual centre for a lag tau lies (tmax - tau) / 2 earlier and is corrected below.
        const int64_t c = (f * hop) / dec, st = c - (W + tmax) / 2;
        for (int j = 0; j < span; ++j) {
          const int64_t k = st + j;
          frameBuf[static_cast<size_t>(j)] = k >= 0 && k < nd ? xd[static_cast<size_t>(k)] : 0.f;
        }
        Cand* cf = &cands[static_cast<size_t>(f) * kMaxCands];
        const int nc = yn.analyse(frameBuf.data(), cf);
        ncand[static_cast<size_t>(f)] = static_cast<uint8_t>(nc);
        if (nc > 0) octaveCheck(*specs[slot], cf, nc, c);
        // Breathy voices: the dips stay shallow (noise fills the difference) so few thresholds pick
        // them, yet a dip well under the level noise reaches is periodicity. A second voicing cue from
        // the deepest dip lifts the candidates' total to at least that.
        if (nc > 0) {
          double pv = 0;
          for (int q = 0; q < nc; ++q) pv += cf[q].p;
          const double theta = 0.33 + 0.12 * (s.sensitivity - 0.5) * 2.0;
          const double pv2 = 0.97 / (1.0 + std::exp((yn.lastMin() - theta) / 0.04));
          if (pv2 > pv && pv > 1e-9) {
            const double g = pv2 / pv;
            for (int q = 0; q < nc; ++q) cf[q].p = static_cast<float>(cf[q].p * g);
          }
        }
      }
      const int64_t doneNow = framesDone.fetch_add(f1c - f0c, std::memory_order_relaxed) + (f1c - f0c);
      if (slot == 0) report(0.7 * static_cast<double>(doneNow) / static_cast<double>(F));  // (the calling thread)
    };
    if (!ScribePool::get().run(chunks, chunk, cancel) || cancelled(cancel)) return out = MelodicAnalysis{}, false;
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
  std::vector<float> vprob(static_cast<size_t>(F), 0.f), amb(static_cast<size_t>(F), 0.f);
  for (int64_t f = 0; f < F; ++f) {
    const int nc = ncand[static_cast<size_t>(f)];
    double pv = 0;
    for (int q = 0; q < nc; ++q) pv += cands[static_cast<size_t>(f) * kMaxCands + q].p;
    vprob[static_cast<size_t>(f)] = static_cast<float>(std::min(1.0, pv));
    const int k = path[static_cast<size_t>(f)];
    // how much of the frame's pitch probability lies off the picked candidate (another pitch competes)
    if (k < kMaxCands && pv > 1e-9) amb[static_cast<size_t>(f)] = static_cast<float>(1.0 - cands[static_cast<size_t>(f) * kMaxCands + k].p / pv);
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

  // ---- 5b. split runs into notes (analyser 3): a new attack (a level dip followed by an onset: the same pitch sung
  // again) always cuts; between attacks the bridged pitch is fitted piece by piece (NoteFit: a level, or a level
  // with vibrato), where every extra note costs a penalty, so a note boundary goes where the pitch steps and not
  // into a vibrato swing or a scoop.
  struct Seg {
    int64_t a, b;
  };
  std::vector<Seg> segs;
  std::vector<int64_t> reattacks;  // frames where a level dip with an onset cut a run (a real new attack)
  const double thr = 0.6 - 0.3 * (s.sensitivity - 0.5);  // semitones
  auto segPitch = [&](const Seg& g) {
    std::vector<double> w;
    for (int64_t f = g.a; f < g.b; ++f) w.push_back(pb[static_cast<size_t>(f)]);
    return median(w);
  };
  {
    NoteFit fit;
    fit.fr = fr;
    fit.step = std::max<int>(1, static_cast<int>(msFrames(5)));
    fit.minLen = static_cast<int>(msFrames(50));
    fit.P = 5.6 * std::exp2(-(s.sensitivity - 0.5) * 4.0) * (0.0025 * sr / hop);
    fit.Pv = 0.5 * fit.P;  // (measured: a vibrato costs half a note)
    std::vector<float> y;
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
      std::sort(cuts.begin(), cuts.end());
      cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
      std::vector<int64_t> bounds{r.a};
      for (int64_t c : cuts)
        if (c > bounds.back() && c < r.b) bounds.push_back(c);
      bounds.push_back(r.b);
      for (size_t k = 0; k + 1 < bounds.size(); ++k) {
        const int64_t pa = bounds[k], pz = bounds[k + 1];
        // the bridged pitch with single-frame slips taken out (a median of 7 frames)
        y.assign(static_cast<size_t>(pz - pa), 0.f);
        double w7[7];
        for (int64_t f = pa; f < pz; ++f) {
          int m = 0;
          for (int64_t g = std::max(pa, f - 3); g <= std::min(pz - 1, f + 3); ++g) w7[m++] = pb[static_cast<size_t>(g)];
          std::nth_element(w7, w7 + m / 2, w7 + m);
          y[static_cast<size_t>(f - pa)] = static_cast<float>(w7[m / 2]);
        }
        fit.prepare(y.data(), static_cast<int>(y.size()));
        int64_t at = pa;
        for (int c : fit.run()) {
          segs.push_back({at, pa + c});
          at = pa + c;
        }
        segs.push_back({at, pz});
      }
    }
  }
  // Each cut between two notes a step apart sits where the pitch crosses halfway between them for good (the middle
  // of the glide), searched within 80 ms of where the fit put it.
  {
    const int64_t look = msFrames(80), hold = msFrames(20);
    for (size_t k = 0; k + 1 < segs.size(); ++k) {
      Seg &A = segs[k], &B = segs[k + 1];
      if (A.b != B.a) continue;
      const double pa = segPitch(A), pz = segPitch(B), mid = 0.5 * (pa + pz), sg = pz > pa ? 1.0 : -1.0;
      if (std::fabs(pz - pa) < 0.5) continue;
      int64_t best = -1;
      for (int64_t c = std::max(A.a + 1, A.b - look); c <= std::min(B.b - 1, A.b + look); ++c) {
        if ((pb[static_cast<size_t>(c - 1)] - mid) * sg >= 0 || (pb[static_cast<size_t>(c)] - mid) * sg < 0) continue;
        bool stays = true;
        for (int64_t q = c; q < std::min(B.b, c + hold) && stays; ++q) stays = (pb[static_cast<size_t>(q)] - mid) * sg >= 0;
        if (stays && (best < 0 || std::llabs(c - A.b) < std::llabs(best - A.b))) best = c;
      }
      if (best > A.a && best < B.b) A.b = B.a = best;
    }
  }
  // Join fragments: anything under 60 ms, and glides (under 100 ms with no steady pitch), to the
  // neighbour it touches with the nearer pitch.
  {
    auto spread = [&](const Seg& g) {
      double lo = 1e9, hi = -1e9;
      for (int64_t f = g.a; f < g.b; ++f) lo = std::min(lo, static_cast<double>(pb[static_cast<size_t>(f)])), hi = std::max(hi, static_cast<double>(pb[static_cast<size_t>(f)]));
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
  // Touching neighbours at the same pitch (under 35 cents apart: the line wandered, the note went on) with no new
  // attack between them are one note.
  {
    std::sort(reattacks.begin(), reattacks.end());
    const int64_t near = msFrames(12);
    auto attackAt = [&](int64_t f) {
      auto it = std::lower_bound(reattacks.begin(), reattacks.end(), f - near);
      return it != reattacks.end() && *it <= f + near;
    };
    for (size_t k = 0; k + 1 < segs.size();) {
      if (segs[k].b == segs[k + 1].a && !attackAt(segs[k + 1].a) && std::fabs(segPitch(segs[k]) - segPitch(segs[k + 1])) < 0.35) {
        segs[k].b = segs[k + 1].b;
        segs.erase(segs.begin() + static_cast<std::ptrdiff_t>(k + 1));
      } else {
        ++k;
      }
    }
    // A short piece (under 150 ms, no new attack at its edge) that never settles on a note of its own: at either end
    // of a sung stretch within three quarters of a semitone of the note it touches (a scoop in, a fall or lift at the
    // release), inside a stretch within 0.6 semitone of a neighbour (the last swing of a vibrato, a wobble), joins
    // that note. A step of a fast run is a semitone or more from both neighbours and stays a note.
    const int64_t tail = msFrames(150);
    for (size_t k = 0; k < segs.size();) {
      const Seg g = segs[k];
      const bool hasL = k > 0 && segs[k - 1].b == g.a && !attackAt(g.a), hasR = k + 1 < segs.size() && segs[k + 1].a == g.b && !attackAt(g.b);
      const bool runEnd = (k == 0 || segs[k - 1].b != g.a) || (k + 1 == segs.size() || segs[k + 1].a != g.b);
      const double lim = runEnd ? 0.75 : 0.6, pg = segPitch(g);
      const double dl = hasL ? std::fabs(segPitch(segs[k - 1]) - pg) : 1e9, dr = hasR ? std::fabs(segPitch(segs[k + 1]) - pg) : 1e9;
      if (g.b - g.a < tail && std::min(dl, dr) < lim) {
        if (dl <= dr) segs[k - 1].b = g.b;
        else segs[k + 1].a = g.a;
        segs.erase(segs.begin() + static_cast<std::ptrdiff_t>(k));
      } else {
        ++k;
      }
    }
  }
  // A breathy note can lose its voicing for a moment: two pieces at the same pitch (under half a semitone apart),
  // under 150 ms apart, with no level dip between them (nothing under 9 dB below the quieter piece) and no onset
  // there, are one note.
  {
    const int64_t gapMax = msFrames(150);
    auto medLev = [&](const Seg& g) {
      std::vector<double> w;
      for (int64_t f = g.a; f < g.b; ++f) w.push_back(lev[static_cast<size_t>(f)]);
      return median(w);
    };
    for (size_t k = 0; k + 1 < segs.size();) {
      const Seg &A = segs[k], &B = segs[k + 1];
      bool join = B.a > A.b && B.a - A.b <= gapMax && std::fabs(segPitch(A) - segPitch(B)) < 0.5;
      if (join) {
        const double floorDb = std::min(medLev(A), medLev(B)) - 9.0;
        for (int64_t f = A.b; f < B.a && join; ++f) join = lev[static_cast<size_t>(f)] >= floorDb;
        for (int64_t o : onsets)
          if (o >= (A.b - msFrames(10)) * hop && o <= (B.a + msFrames(20)) * hop) join = false;
      }
      if (join) {
        segs[k].b = B.b;
        segs.erase(segs.begin() + static_cast<std::ptrdiff_t>(k + 1));
      } else {
        ++k;
      }
    }
  }
  // Fast scale runs: four or more quick steps (each note under 200 ms, no new attack between them) that keep going
  // the same way by at most two semitones a step, within an octave, are one sung gesture and one note to edit. A
  // melody that turns, leaps or holds keeps a note per step. Higher sensitivity (0.75 and up) keeps every step.
  if (s.sensitivity < 0.75 && segs.size() > 4) {
    const int64_t quick = msFrames(200), near = msFrames(12);
    auto attackAt = [&](int64_t f) {
      auto it = std::lower_bound(reattacks.begin(), reattacks.end(), f - near);
      return it != reattacks.end() && *it <= f + near;
    };
    std::vector<double> pitch(segs.size());
    for (size_t i = 0; i < segs.size(); ++i) pitch[i] = segPitch(segs[i]);
    std::vector<Seg> grouped;
    size_t i = 0;
    while (i < segs.size()) {
      size_t j = i;
      int dir = 0;
      double lo = pitch[i], hi = pitch[i];
      while (j + 1 < segs.size()) {
        const Seg &a = segs[j], &b = segs[j + 1];
        if (a.b != b.a || a.b - a.a >= quick || b.b - b.a >= quick || attackAt(b.a)) break;
        const double step = pitch[j + 1] - pitch[j];
        const int d = step > 0 ? 1 : -1;
        if (std::fabs(step) > 2.5 || std::fabs(step) < 0.5 || (dir != 0 && d != dir)) break;
        const double nlo = std::min(lo, pitch[j + 1]), nhi = std::max(hi, pitch[j + 1]);
        if (nhi - nlo > 12.5) break;
        lo = nlo, hi = nhi, dir = d;
        ++j;
      }
      if (j >= i + 4) {
        grouped.push_back({segs[i].a, segs[j].b});
        i = j + 1;
      } else {
        grouped.push_back(segs[i]);
        ++i;
      }
    }
    segs = std::move(grouped);
  }
  // The centre line again, within each note (a median across a note boundary would pull both notes' ends).
  {
    const int64_t half = msFrames(90);
    std::vector<double> win;
    for (const Seg& g : segs)
      for (int64_t f = g.a; f < g.b; ++f) {
        win.clear();
        for (int64_t q = std::max(g.a, f - half); q < std::min(g.b, f + half + 1); ++q) win.push_back(pb[static_cast<size_t>(q)]);
        cen[static_cast<size_t>(f)] = static_cast<float>(median(win));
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
      // Analyser 3: the confidence is the chance the note is right (pitch and start), from a logistic fit on labelled
      // generated material (solo voices of every kind, and chords read as a melody); on held-out material notes
      // given 0.4..0.6 were right half the time. Below 0.5 the strongest reason is kept for the editor.
      {
        int nv = 0;
        double am = 0;
        for (int64_t f = g.a; f < g.b; ++f)
          if (f0[static_cast<size_t>(f)] > 0) ++nv, am += amb[static_cast<size_t>(f)];
        const double vc = nt.confidence, vf = static_cast<double>(nv) / static_cast<double>(std::max<int64_t>(1, len));
        am = nv ? am / nv : 1.0;
        const double dur = static_cast<double>(len) / fr, drift = std::min(2.0, static_cast<double>(nt.drift));
        const double lr = std::max(-60.0, static_cast<double>(nt.levelDb) - peakDb) / 10.0;
        const double z = -2.7239 + 16.3034 * vc - 9.4481 * vf - 2.1539 * am - 0.0834 * std::log(std::max(dur, 0.02)) - 2.1575 * drift + 0.1439 * lr;
        nt.confidence = static_cast<float>(1.0 / (1.0 + std::exp(-z)));
        if (nt.confidence < 0.5) {
          NoteDoubt why = NoteDoubt::Unsteady;                       // the pitch reading wavers between candidates
          if (dur < 0.12) why = NoteDoubt::Short;
          else if (drift > 0.25) why = NoteDoubt::TwoPitches;         // the line jumps about inside the note
          else if (vc < 0.9 || vf < 0.97) why = NoteDoubt::Breathy;   // weakly pitched, or pitch lost in places
          nt.doubt = static_cast<uint8_t>(why);
        }
      }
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
      const double m = out.pitchAt(pos);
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
          const double m2 = out.pitchAt(pos + hop);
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
  out.tuning = static_cast<float>(estimateTuning(out.notes));
  detectKeyFromNotes(out.notes, sr, out.key, out.key2, out.tuning);
  {
    double dev = 0;
    for (const Note& nt : out.notes) dev += std::fabs(nt.pitch - std::round(nt.pitch));
    out.meanDeviation = out.notes.empty() ? 0.f : static_cast<float>(dev / static_cast<double>(out.notes.size()));
  }
  out.centre = std::move(cen);
  out.onsets = std::move(onsets);
  report(1.0);
  return true;
}

}  // namespace gl::pitch
