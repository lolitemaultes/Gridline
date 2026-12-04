// Gridline - shared pitch core: FFT and YIN pitch detector (K-84 phase 0).
//
// Moved verbatim out of Autox (src/packs/autox/autox_core.h, where it was `core::Detector`) so the
// Scribe note analysis and Autox use one detector. The code is unchanged line for line: only the
// namespace (gl::pitch) and the class name (YinDetector) differ; Autox keeps its old names through
// aliases in autox_core.h, and test_pitch_core pins Autox's output hash before and after the move.
// When Autox's detector is improved, change it here (it is Autox's code; Scribe's offline analysis
// in MelodicAnalysis.cpp has its own frame-wise YIN and only shares Fft / Ring).
//
//   Ring         power-of-two ring buffer with a 4-point Hermite read
//   Fft          radix-2 complex FFT, tables built once (up to 8192 points)
//   FftF         the same in float, twiddles stored per stage so the butterflies vectorise (K-400b round 2)
//   YinDetector  streaming YIN: difference function by FFT autocorrelation, cumulative-mean
//                normalisation, absolute threshold, parabolic interpolation, an octave guard; input
//                decimated to about 48 kHz; window = one period of the lowest pitch looked for
// Every buffer is allocated in the constructors; configure(), clear() and push() never allocate.
// Plain C++ (no Gridline types), so offline tools and tests can run it.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace gl::pitch {

inline constexpr double kPi = 3.14159265358979323846;

// ------------------------------------------------------------------ ring buffer
struct Ring {
  std::vector<float> d;
  int64_t mask = 0;
  void init(int bits) {
    d.assign(static_cast<size_t>(1) << bits, 0.f);
    mask = (static_cast<int64_t>(1) << bits) - 1;
  }
  void clear() { std::fill(d.begin(), d.end(), 0.f); }
  float& at(int64_t i) { return d[static_cast<size_t>(i & mask)]; }
  float get(int64_t i) const { return d[static_cast<size_t>(i & mask)]; }
  // 4-point Hermite.
  float cubic(double pos) const {
    const double f = std::floor(pos);
    const int64_t i = static_cast<int64_t>(f);
    const float t = static_cast<float>(pos - f);
    const float xm1 = get(i - 1), x0 = get(i), x1 = get(i + 1), x2 = get(i + 2);
    const float c1 = 0.5f * (x1 - xm1), c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * t + c2) * t + c1) * t + x0;
  }
};

// ------------------------------------------------------------------ FFT
class Fft {
 public:
  static constexpr int kMaxBits = 13, kMax = 1 << kMaxBits;
  Fft() : cos_(kMax / 2), sin_(kMax / 2), rev_(kMax) {
    for (int k = 0; k < kMax / 2; ++k) {
      cos_[static_cast<size_t>(k)] = std::cos(2.0 * kPi * k / kMax);
      sin_[static_cast<size_t>(k)] = std::sin(2.0 * kPi * k / kMax);
    }
    setSize(1024);
  }
  void setSize(int n) {
    n_ = std::clamp(n, 2, kMax);
    bits_ = 0;
    while ((1 << bits_) < n_) ++bits_;
    n_ = 1 << bits_;
    for (int i = 0; i < n_; ++i) {
      int r = 0;
      for (int b = 0; b < bits_; ++b)
        if (i & (1 << b)) r |= 1 << (bits_ - 1 - b);
      rev_[static_cast<size_t>(i)] = r;
    }
  }
  int size() const { return n_; }
  // In place; inverse is unscaled.
  void run(double* re, double* im, bool inverse) const {
    for (int i = 0; i < n_; ++i) {
      const int j = rev_[static_cast<size_t>(i)];
      if (i < j) std::swap(re[i], re[j]), std::swap(im[i], im[j]);
    }
    const double sg = inverse ? 1.0 : -1.0;
    for (int len = 2; len <= n_; len <<= 1) {
      const int half = len >> 1, step = kMax / len;
      for (int i = 0; i < n_; i += len)
        for (int j = 0; j < half; ++j) {
          const double wr = cos_[static_cast<size_t>(j * step)], wi = sg * sin_[static_cast<size_t>(j * step)];
          double& ar = re[i + j];
          double& ai = im[i + j];
          double& br = re[i + j + half];
          double& bi = im[i + j + half];
          const double tr = br * wr - bi * wi, ti = br * wi + bi * wr;
          br = ar - tr, bi = ai - ti;
          ar += tr, ai += ti;
        }
    }
  }

 private:
  std::vector<double> cos_, sin_;
  std::vector<int> rev_;
  int n_ = 0, bits_ = 0;
};

// ------------------------------------------------------------------ float FFT (K-400b round 2)
// Radix-2, in place, inverse unscaled. Each stage's twiddles sit together (cos then -sin), so the inner
// butterfly loop runs over contiguous memory and the compiler can use SIMD. A stage's table depends only on
// its length, so one set serves every size; setSize() builds the bit-reversal for n and n / 2.
class FftF {
 public:
  static constexpr int kMaxBits = 13, kMax = 1 << kMaxBits;
  FftF() : tw_(2 * kMax), revA_(kMax), revB_(kMax / 2) {
    for (int len = 2; len <= kMax; len <<= 1) {
      const int half = len >> 1;
      float* t = &tw_[static_cast<size_t>(len - 2)];
      for (int j = 0; j < half; ++j) {
        t[j] = static_cast<float>(std::cos(2.0 * kPi * j / len));
        t[half + j] = static_cast<float>(-std::sin(2.0 * kPi * j / len));
      }
    }
    setSize(1024);
  }
  void setSize(int n) {
    int bits = 1;
    while ((1 << bits) < std::clamp(n, 4, kMax)) ++bits;
    n_ = 1 << bits;
    auto build = [](std::vector<int>& rev, int b) {
      for (int i = 0; i < (1 << b); ++i) {
        int r = 0;
        for (int k = 0; k < b; ++k)
          if (i & (1 << k)) r |= 1 << (b - 1 - k);
        rev[static_cast<size_t>(i)] = r;
      }
    };
    build(revA_, bits);
    build(revB_, bits - 1);
  }
  int size() const { return n_; }
  // Stage `len`: cos(2 pi k / len) at [len - 2 + k], -sin(2 pi k / len) at [len - 2 + len / 2 + k].
  const float* stage(int len) const { return &tw_[static_cast<size_t>(len - 2)]; }
  // n: size() or size() / 2.
  void run(float* re, float* im, int n, bool inverse) const {
    const int* rev = n == n_ ? revA_.data() : revB_.data();
    for (int i = 0; i < n; ++i) {
      const int j = rev[i];
      if (i < j) std::swap(re[i], re[j]), std::swap(im[i], im[j]);
    }
    const float sg = inverse ? -1.0f : 1.0f;
    for (int len = 2; len <= n; len <<= 1) {
      const int half = len >> 1;
      const float* wr = stage(len);
      const float* wi = wr + half;
      for (int i = 0; i < n; i += len) {
        float* ar = re + i;
        float* ai = im + i;
        float* br = re + i + half;
        float* bi = im + i + half;
        for (int j = 0; j < half; ++j) {
          const float c = wr[j], sn = sg * wi[j];
          const float tr = br[j] * c - bi[j] * sn, ti = br[j] * sn + bi[j] * c;
          br[j] = ar[j] - tr, bi[j] = ai[j] - ti;
          ar[j] += tr, ai[j] += ti;
        }
      }
    }
  }

 private:
  std::vector<float> tw_;
  std::vector<int> revA_, revB_;
  int n_ = 0;
};

// ------------------------------------------------------------------ YIN detector
class YinDetector {
 public:
  static constexpr int kRingBits = 14;
  YinDetector()
      : re_(Fft::kMax), im_(Fft::kMax), pr_(Fft::kMax), pi_(Fft::kMax), y_(Fft::kMax), pre_(Fft::kMax + 1), d_(Fft::kMax),
        fr_(FftF::kMax), fi_(FftF::kMax), fpr_(FftF::kMax), fpi_(FftF::kMax), hann_(Fft::kMax) {
    ring_.init(kRingBits);
  }
  // fmin..fmax: the pitches looked for (Hz).
  void configure(double sampleRate, double fmin, double fmax) {
    sr_ = sampleRate;
    cfgLo_ = fmin, cfgHi_ = fmax;
    decim_ = std::max(1, static_cast<int>(std::lround(sampleRate / 48000.0)));
    if (light_) {  // round 2: down to about 22-24 kHz while the highest pitch keeps 20 lags or more
      decim_ = 1;
      while (sampleRate / (decim_ * 2) >= 20000.0 && sampleRate / (decim_ * 2) / fmax >= 20.0) decim_ *= 2;
      // anti-alias low-pass at 0.43 x the decimated rate (4th-order Butterworth, two biquads)
      const double w = 2.0 * kPi * 0.43 * (sampleRate / decim_) / sampleRate, cw = std::cos(w), sw = std::sin(w);
      const double qs[2] = {0.5411961, 1.3065630};
      for (int k = 0; k < 2; ++k) {
        const double al = sw / (2.0 * qs[k]), a0 = 1.0 + al;
        bq_[k][0] = (1.0 - cw) * 0.5 / a0, bq_[k][1] = (1.0 - cw) / a0, bq_[k][2] = bq_[k][0];
        bq_[k][3] = -2.0 * cw / a0, bq_[k][4] = (1.0 - al) / a0;
      }
      eK_ = 1.0 - std::exp(-1.0 / (0.01 * sampleRate));
    }
    dsr_ = sampleRate / decim_;
    tmax_ = std::min(static_cast<int>(std::ceil(dsr_ / fmin)) + 1, Fft::kMax / 2 - 4);
    tmin_ = std::max(2, static_cast<int>(std::floor(dsr_ / fmax)));
    w_ = tmax_;
    m_ = w_ + tmax_ + 2;
    int n = 1;
    while (n < m_) n <<= 1;
    fft_.setSize(n);
    if (light_) fftf_.setSize(n);
    hop_ = std::max(16, static_cast<int>(std::lround(dsr_ / 375.0)));
    // K-466: the harmonic check may take a period up to 1.3 x shorter than the highest pitch looked for
    // (a falsetto note a little above the range reads at its own pitch, not an octave under it)
    tminH_ = std::max(2, static_cast<int>(std::floor(dsr_ / (fmax * 1.3))));
    creakMax_ = std::max(1, static_cast<int>(std::lround(0.3 * dsr_ / hop_)));
    for (int j = 0; j < m_; ++j) hann_[static_cast<size_t>(j)] = 0.5 - 0.5 * std::cos(2.0 * kPi * j / std::max(1, m_ - 1));
    clear();
  }
  // 0..1: higher lets breathier / noisier sound count as a note.
  void setTracking(double t) {
    t = std::clamp(t, 0.0, 1.0);
    thr_ = 0.08 + 0.14 * t;
    vthr_ = 0.20 + 0.25 * t;
    gate_ = std::pow(10.0, (-48.0 - 16.0 * t) / 20.0);
  }
  void clear() {
    ring_.clear();
    n_ = 0;
    cnt_ = phase_ = 0;
    acc_ = 0;
    voiced_ = false;
    tau_ = 0;
    conf_ = 0;
    h2_ = 0;
    creakRef_ = 0, creakN_ = 0;
    for (auto& z : bz_) z[0] = z[1] = 0;
    eAll_ = eLow_ = 0;
  }
  // One input sample; true when a new estimate was made.
  bool push(double x) {
    if (light_ && decim_ > 1) {
      const double x0 = x;
      for (int k = 0; k < 2; ++k) {  // transposed direct form II
        const double* c = bq_[k];
        const double yv = c[0] * x + bz_[k][0];
        bz_[k][0] = c[1] * x - c[3] * yv + bz_[k][1];
        bz_[k][1] = c[2] * x - c[4] * yv;
        x = yv;
      }
      eAll_ += (x0 * x0 - eAll_) * eK_, eLow_ += (x * x - eLow_) * eK_;
      if (++phase_ < decim_) return false;
      phase_ = 0;
      ring_.at(n_++) = static_cast<float>(x);
      if (++cnt_ < hop_ || n_ < m_) return false;
      cnt_ = 0;
      analyse();
      return true;
    }
    acc_ += x;
    if (++phase_ < decim_) return false;
    phase_ = 0;
    ring_.at(n_++) = static_cast<float>(acc_ / decim_);
    acc_ = 0;
    if (++cnt_ < hop_ || n_ < m_) return false;
    cnt_ = 0;
    analyse();
    return true;
  }
  // K-400b E2 (off by default, so other callers keep their exact output): before a period is taken
  // that is twice the one the voice just held (the octave below), the window's level at the new
  // fundamental is compared with its level at the old one; with almost nothing there (a sub-octave
  // the voice does not sing) the old octave stays. `voteDb`: how far below it counts as nothing.
  void setOctaveCheck(bool on, double voteDb = 12.0) {
    octCheck_ = on;
    octFloor_ = std::pow(10.0, -std::fabs(voteDb) / 10.0);
  }
  // K-400b round 2 (off by default, so other callers keep their exact output; call before configure()):
  // a lighter analysis for live use. Float FFT with SIMD-friendly stages, the real correlation by a
  // half-size inverse, and the input brought down to about 22-24 kHz (after a low-pass) when the highest
  // pitch looked for still spans 20 lags there. Same algorithm and decisions, at about 60 % of the cost;
  // the period is refined on the raw difference (no bias at the lower rate, within 0.12 ct on steady
  // notes), and a frame whose energy sits mostly above the low-pass (a sibilant) is unvoiced.
  void setLight(bool on) {
    if (on == light_) return;
    light_ = on;
    if (cfgHi_ > 0) configure(sr_, cfgLo_, cfgHi_);  // set after configure: configure again (not on the audio thread)
  }
  // K-466 (off by default, so other callers keep their exact output): before a period is taken, the
  // frame's harmonics decide its octave. A period P that is twice (three times) a shorter lag with a
  // dip of its own is the voice's only when the frame carries energy at the odd multiples of 1/P (at
  // the multiples of 1/P that 3 does not divide): a voice at the shorter period has nothing there. So
  // a rough or creaky voice whose every other period differs a little, a strong second harmonic, or a
  // note just above the range no longer reads an octave (or a twelfth) under the note sung. The other
  // way, a period 1.5 to 4 x longer with a markedly deeper dip is taken when the frame does carry those
  // harmonics (no more than 15 dB under the rest): the reading was a strong harmonic, not the note.
  // floorDb: how far under the other harmonics that energy must sit to count as nothing.
  void setHarmonicCheck(bool on, double floorDb = 20.0) {
    harmCheck_ = on;
    harmFloor_ = std::pow(10.0, -std::fabs(floorDb) / 10.0);
  }
  // K-466 round 5 (off by default, so other callers keep their exact output): creak and unclear periods. A
  // reading that is no clean period (its dip 0.05 or more) is checked against the last period held: when the
  // frame still repeats far better there (a dip under a quarter as deep), the voice is still on that note and
  // the reading was a formant ringing between irregular pulses, so the last period is kept (followed within 5 %).
  // When it does not, the reading is more than a fifth above the last period, and 2 % or more of the frame's
  // energy lies under 0.6 x the reading's pitch (the voice is below the reading: a creak, or a note under the
  // lowest pitch looked for), the frame is unvoiced, for up to 0.3 s in a row, so the voice passes through as it
  // is instead of being moved by a wrong period. (On the vocal fry clip of the listening round these frames
  // had 0.02 to 0.1 of their energy there, clean frames under 0.002.)
  void setCreakGuard(bool on) { creakGuard_ = on; }
  bool voiced() const { return voiced_; }
  double hz() const { return voiced_ ? dsr_ / tau_ : 0.0; }
  double period() const { return voiced_ ? tau_ * decim_ : 0.0; }  // full-rate samples
  double confidence() const { return conf_; }
  double hopSeconds() const { return hop_ * decim_ / sr_; }
  int window() const { return w_ * decim_; }  // full-rate samples
  // K-466 round 4 (reads only; changes nothing the detector decides): the newest frame's normalised
  // difference at a period (full-rate samples), the lowest within a lag either side; 1 when out of reach
  // or when the newest frame was unvoiced. Near 0: the waveform repeats as well at that period.
  // K-466 round 4: the newest voiced frame's period came from the harmonic check's vocal-fry rule (5 to 8
  // times the period first read, a formant ringing between widely spaced pulses).
  bool fryRead() const { return voiced_ && fry_; }
  double dipAt(double period) const {
    if (!voiced_ || period <= 0) return 1.0;
    const int c = static_cast<int>(std::lround(period / decim_));
    if (c - 1 < 1 || c + 1 > tmax_ + 1) return 1.0;
    return std::min({d_[static_cast<size_t>(c - 1)], d_[static_cast<size_t>(c)], d_[static_cast<size_t>(c + 1)]});
  }

 private:
  void analyse() {
    const int N = fft_.size(), M = m_, W = w_;
    double e1 = 0;
    pre_[0] = 0;
    for (int j = 0; j < M; ++j) {
      const double v = ring_.get(n_ - 1 - j);
      y_[static_cast<size_t>(j)] = v;
      pre_[static_cast<size_t>(j + 1)] = pre_[static_cast<size_t>(j)] + v * v;
      if (j < W) e1 += v * v;
    }
    if (std::sqrt(e1 / W) < gate_) return unvoice();
    if (light_ && decim_ > 1 && eAll_ - eLow_ > eLow_) return unvoice();
    if (light_) {
      correlateLight(N, M, W);
    } else {
    for (int j = 0; j < N; ++j) {
      re_[static_cast<size_t>(j)] = j < W ? y_[static_cast<size_t>(j)] : 0.0;
      im_[static_cast<size_t>(j)] = j < M ? y_[static_cast<size_t>(j)] : 0.0;
    }
    fft_.run(re_.data(), im_.data(), false);
    // Split the two real transforms (window a in re, the whole frame y in im), then conj(A)·Y.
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
    }
    const double inv = 1.0 / N;
    // Cumulative-mean-normalised difference.
    d_[0] = 1;
    double run = 0;
    for (int tau = 1; tau <= tmax_ + 1; ++tau) {
      const double e2 = pre_[static_cast<size_t>(tau + W)] - pre_[static_cast<size_t>(tau)];
      const double dt = std::max(0.0, e1 + e2 - 2.0 * pr_[static_cast<size_t>(tau)] * inv);
      run += dt;
      d_[static_cast<size_t>(tau)] = run > 1e-20 ? dt * tau / run : 1.0;
    }
    int best = -1;
    for (int tau = tmin_; tau <= tmax_; ++tau)
      if (d_[static_cast<size_t>(tau)] < thr_) {
        while (tau + 1 <= tmax_ && d_[static_cast<size_t>(tau + 1)] < d_[static_cast<size_t>(tau)]) ++tau;
        best = tau;
        break;
      }
    if (best < 0) {
      double mv = 1e9;
      for (int tau = tmin_; tau <= tmax_; ++tau)
        if (d_[static_cast<size_t>(tau)] < mv) mv = d_[static_cast<size_t>(tau)], best = tau;
      if (best < 0 || mv > vthr_) return unvoice();
      // the shortest period whose dip is nearly as deep (a multiple of the period dips as deep)
      for (int tau = tmin_; tau < best; ++tau)
        if (d_[static_cast<size_t>(tau)] < mv * 1.15 + 0.02 && d_[static_cast<size_t>(tau)] <= d_[static_cast<size_t>(tau - 1)] &&
            d_[static_cast<size_t>(tau)] <= d_[static_cast<size_t>(tau + 1)]) {
          best = tau;
          break;
        }
    }
    // A strong second harmonic (a vowel's first formant on it) can dip below the threshold at half
    // the period: when the dip at twice the lag is far deeper, that is the period.
    if (2 * best + 1 <= tmax_) {
      int b2 = 2 * best;
      for (int tau = 2 * best - 2; tau <= 2 * best + 2; ++tau)
        if (tau >= tmin_ && tau <= tmax_ && d_[static_cast<size_t>(tau)] < d_[static_cast<size_t>(b2)]) b2 = tau;
      if (d_[static_cast<size_t>(b2)] < 0.4 * d_[static_cast<size_t>(best)]) best = b2;
    }
    // Octave guard: a jump to twice the last period while that period still fits well stays at the
    // last one (a jump to half the period is the first dip YIN asks for, so it is believed: guarding
    // both ways pins a wrong octave for good).
    if (voiced_ && tau_ > 0) {
      const double r = best / tau_;
      if (r > 1.88 && r < 2.12) {
        const int lo = std::max(tmin_, static_cast<int>(tau_ * 0.95)), hi = std::min(tmax_, static_cast<int>(tau_ * 1.05) + 1);
        int alt = -1;
        double av = 1e9;
        for (int tau = lo; tau <= hi; ++tau)
          if (d_[static_cast<size_t>(tau)] < av) av = d_[static_cast<size_t>(tau)], alt = tau;
        if (alt > 0 && av < 1.5 * d_[static_cast<size_t>(best)] + 0.02) best = alt;
      }
    }
    // E2: an octave drop against the last two estimates (which agree) needs energy at the new
    // fundamental; without it the period near the last one is kept.
    if (octCheck_ && voiced_ && tau_ > 0 && h2_ > 0 && std::fabs(tau_ / h2_ - 1.0) < 0.06) {
      const double r = best / tau_;
      if (r > 1.85 && r < 2.15) {
        const double eLow = tone(M, best), eHigh = tone(M, tau_);  // the whole frame: two cycles of the low one
        if (eLow < octFloor_ * eHigh) {
          const int lo = std::max(tmin_, static_cast<int>(tau_ * 0.95)), hi = std::min(tmax_, static_cast<int>(tau_ * 1.05) + 1);
          int alt = -1;
          double av = 1e9;
          for (int tau = lo; tau <= hi; ++tau)
            if (d_[static_cast<size_t>(tau)] < av) av = d_[static_cast<size_t>(tau)], alt = tau;
          if (alt > 0 && av < vthr_ + 0.1) best = alt;
        }
      }
    }
    if (harmCheck_) {
      const int b0 = best;
      best = harmonicOctave(best, M);
      fry_ = best > 4.5 * b0;  // (the fry rule below took it: 5 to 8 x the reading)
    }
    if (creakGuard_ && d_[static_cast<size_t>(best)] >= kCreakDip) {
      const int c = creakCheck(best, M, W);
      if (c < 0) {  // passed through: the period held stays the reference for up to creakMax_ frames
        const double r = creakRef_;
        unvoice();
        creakRef_ = r, creakN_ = -c;
        return;
      }
      if (c != best) fry_ = false;
      best = c;
    }
    if (best <= std::min(tmin_, harmCheck_ ? tminH_ : tmin_) - 1 || best >= tmax_ + 1) return unvoice();
    const double a = d_[static_cast<size_t>(best - 1)], b = d_[static_cast<size_t>(best)], c = d_[static_cast<size_t>(best + 1)];
    double den = a - 2 * b + c, off = std::fabs(den) > 1e-12 ? 0.5 * (a - c) / den : 0.0;
    if (light_) {
      const double inv = 1.0 / fft_.size();
      auto raw = [&](int t) {
        return e1 + (pre_[static_cast<size_t>(t + W)] - pre_[static_cast<size_t>(t)]) - 2.0 * pr_[static_cast<size_t>(t)] * inv;
      };
      const double ra = raw(best - 1), rb = raw(best), rc = raw(best + 1);
      den = ra - 2 * rb + rc;
      if (den > 1e-12 * e1) off = 0.5 * (ra - rc) / den;
    }
    h2_ = voiced_ ? tau_ : 0.0;
    creakRef_ = 0, creakN_ = 0;
    tau_ = best + std::clamp(off, -0.5, 0.5);
    conf_ = std::clamp(1.0 - b, 0.0, 1.0);
    voiced_ = true;
  }
  // The light path's correlation (see setLight): pr_[tau] = N x sum over the window of y[j] y[j + tau].
  void correlateLight(int N, int M, int W) {
    float* re = fr_.data();
    float* im = fi_.data();
    for (int j = 0; j < N; ++j) {
      const float v = j < M ? static_cast<float>(y_[static_cast<size_t>(j)]) : 0.0f;
      re[j] = j < W ? v : 0.0f;
      im[j] = v;
    }
    fftf_.run(re, im, N, false);
    float* pr = fpr_.data();
    float* pi = fpi_.data();
    for (int k = 0; k < N; ++k) {  // split the two real transforms, then conj(A) Y
      const int q = (N - k) & (N - 1);
      const float zr = re[k], zi = im[k], cr = re[q], ci = -im[q];
      const float ar = 0.5f * (zr + cr), ai = 0.5f * (zi + ci);
      const float yr = 0.5f * (zi - ci), yi = -0.5f * (zr - cr);
      pr[k] = ar * yr + ai * yi;
      pi[k] = ar * yi - ai * yr;
    }
    // The correlation is real: fold its spectrum into a half-size complex one (even lags in the real
    // part, odd in the imaginary), invert that, and unfold.
    const int H = N / 2;
    const float* wr = fftf_.stage(N);
    const float* wi = wr + H;
    for (int k = 0; k < H; ++k) {
      const float er = 0.5f * (pr[k] + pr[k + H]), ei = 0.5f * (pi[k] + pi[k + H]);
      const float dr = 0.5f * (pr[k] - pr[k + H]), di = 0.5f * (pi[k] - pi[k + H]);
      const float c = wr[k], sn = -wi[k];  // e^(+2 pi i k / N)
      const float orr = dr * c - di * sn, oi = dr * sn + di * c;
      re[k] = er - oi, im[k] = ei + orr;
    }
    fftf_.run(re, im, H, true);
    const int top = std::min(H, tmax_ / 2 + 2);
    for (int n = 0; n < top; ++n) {
      pr_[static_cast<size_t>(2 * n)] = 2.0 * re[n];
      pr_[static_cast<size_t>(2 * n + 1)] = 2.0 * im[n];
    }
  }
  // K-466: see setHarmonicCheck. Only frames with a dip near best / 2 or best / 3 pay for the Goertzels.
  int harmonicOctave(int best, int M) const {
    double hp[6];
    int nh = -1;  // the harmonics of best, worked out once for both tests (when a test needs them)
    for (int q = 2; q <= 3; ++q) {
      const double h = static_cast<double>(best) / q;
      const int lo = std::max(tminH_, static_cast<int>(std::floor(h * 0.93))), hi = std::min(tmax_, static_cast<int>(std::ceil(h * 1.07)));
      if (lo > hi) continue;
      int hb = -1;
      double hv = 1e9;
      for (int tau = lo; tau <= hi; ++tau)
        if (d_[static_cast<size_t>(tau)] < hv) hv = d_[static_cast<size_t>(tau)], hb = tau;
      // a dip of its own (not the slope of the one at best), and deep enough to be a period at all
      if (hb <= lo || hb >= hi || hv > 0.5) continue;
      if (nh < 0) nh = harmonics(M, best, hp);
      double other = 0, mult = 0;
      for (int k = 1; k <= nh; ++k) (k % q ? other : mult) += hp[k - 1];
      if (mult > 0 && other < harmFloor_ * mult) return hb;
    }
    // The other way: a longer period P = m x best (m = 4, 3, 2, 1.5, the longest first) with a markedly
    // deeper dip of its own is the voice's when the frame carries the harmonics of 1 / P that a period
    // half or a third as long would not have: the odd ones, and those 3 does not divide, each no more
    // than 15 dB under the rest. The reading was then a strong harmonic (a formant on it, or on the
    // third harmonic for m = 1.5), and P is the note.
    // K-466 round 4: also m = 8 to 5, for vocal fry (widely spaced pulses, each ringing at the first
    // formant, read as the formant's period), but only when best is no clean period itself (its dip 0.1
    // or more; a clear voice dips far below that).
    const double db = d_[static_cast<size_t>(best)];
    static constexpr double kMul[8] = {8.0, 7.0, 6.0, 5.0, 4.0, 3.0, 2.0, 1.5};
    for (double mul : kMul) {
      if (mul > 4.0 && db < 0.1) continue;
      const int c = static_cast<int>(std::lround(mul * best)), r = static_cast<int>(mul) + 1;
      if (c + r + 1 > tmax_) continue;
      int hb = -1;
      double hv = 1e9;
      for (int tau = c - r; tau <= c + r; ++tau)
        if (d_[static_cast<size_t>(tau)] < hv) hv = d_[static_cast<size_t>(tau)], hb = tau;
      if (hb <= c - r || hb >= c + r || hv > 0.5 || hv > 0.6 * db) continue;
      double odd = 0, even = 0, n3 = 0, m3 = 0;
      const int n = harmonics(M, hb, hp);
      for (int k = 1; k <= n; ++k) {
        const double e = hp[k - 1];
        (k % 2 ? odd : even) += e;
        (k % 3 ? n3 : m3) += e;
      }
      if (odd > kHarmDown * even && n3 > kHarmDown * m3) return hb;
    }
    return best;
  }
  // Goertzel powers of the newest len samples (Hann, from the table) at harmonics 1..6 of period P (lags),
  // up to the decimation low-pass (a harmonic period of at least 2.4 lags). The six run side by side in
  // one pass over the samples. Returns how many were worked out (out[k - 1]: harmonic k).
  int harmonics(int len, int P, double* out) const {
    const int n = std::min(6, static_cast<int>(std::floor(P / 2.4)));
    double c[6], s1[6] = {}, s2[6] = {};
    for (int k = 0; k < 6; ++k) c[k] = 2.0 * std::cos(2.0 * kPi * (k + 1) / P);
    for (int j = 0; j < len; ++j) {
      const double x = y_[static_cast<size_t>(j)] * hann_[static_cast<size_t>(j)];
      for (int k = 0; k < 6; ++k) {
        const double s0 = x + c[k] * s1[k] - s2[k];
        s2[k] = s1[k], s1[k] = s0;
      }
    }
    for (int k = 0; k < n; ++k) out[k] = s1[k] * s1[k] + s2[k] * s2[k] - c[k] * s1[k] * s2[k];
    return n;
  }
  // K-466 round 5: see setCreakGuard. Returns the period to take (best, or one near the last period), or -1 for
  // an unvoiced frame.
  int creakCheck(int best, int M, int W) {
    const double db = d_[static_cast<size_t>(best)];
    const double ref = voiced_ && tau_ > 0 ? tau_ : creakRef_;  // the last period held (kept across frames this guard unvoiced)
    if (ref <= 0) return best;
    {
      const int lo = std::max(tmin_, static_cast<int>(ref * 0.95)), hi = std::min(tmax_, static_cast<int>(std::ceil(ref * 1.05)));
      int alt = -1;
      double av = 1e9;
      for (int tau = lo; tau <= hi; ++tau)
        if (d_[static_cast<size_t>(tau)] < av) av = d_[static_cast<size_t>(tau)], alt = tau;
      if (alt > 0 && alt != best && av < kCreakHold * db) return alt;
    }
    if (best * 1.5 > ref) return best;  // (a reading less than a fifth above the last period: a note change)
    // the share of the newest W samples' energy under 0.6 x the reading's pitch (4th-order Butterworth low-pass,
    // run over the whole frame so it has settled; a voice's own fundamental there is 18 dB down)
    double el = 0, et = 0, z[2][2] = {};
    const double w = 2.0 * kPi * 0.6 / best, cw = std::cos(w), sw = std::sin(w);
    const double qs[2] = {0.5411961, 1.3065630};
    double c[2][5];
    for (int k = 0; k < 2; ++k) {
      const double al = sw / (2.0 * qs[k]), a0 = 1.0 + al;
      c[k][0] = (1.0 - cw) * 0.5 / a0, c[k][1] = (1.0 - cw) / a0, c[k][2] = c[k][0], c[k][3] = -2.0 * cw / a0, c[k][4] = (1.0 - al) / a0;
    }
    for (int j = M - 1; j >= 0; --j) {
      const double x = y_[static_cast<size_t>(j)];
      double y = x;
      for (int k = 0; k < 2; ++k) {
        const double v = c[k][0] * y + z[k][0];
        z[k][0] = c[k][1] * y - c[k][3] * v + z[k][1];
        z[k][1] = c[k][2] * y - c[k][4] * v;
        y = v;
      }
      if (j < W) el += y * y, et += x * x;
    }
    if (el > kCreakLow * et && creakN_ < creakMax_) {
      const int n = creakN_ + 1;
      creakRef_ = ref;
      return -n;  // (the caller keeps the count)
    }
    return best;
  }
  void unvoice() {
    creakRef_ = 0, creakN_ = 0;
    voiced_ = false;
    conf_ = 0;
    h2_ = 0;
  }
  // Energy of the newest W samples (Hann) at the frequency of period `period` (Goertzel, Hann).
  double tone(int W, double period) const {
    const double w = 2.0 * 3.14159265358979323846 / period, c = 2.0 * std::cos(w);
    double s1 = 0, s2 = 0;
    for (int j = 0; j < W; ++j) {
      const double h = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979323846 * j / std::max(1, W - 1));
      const double s0 = y_[static_cast<size_t>(j)] * h + c * s1 - s2;
      s2 = s1, s1 = s0;
    }
    return s1 * s1 + s2 * s2 - c * s1 * s2;
  }
  Fft fft_;
  Ring ring_;
  std::vector<double> re_, im_, pr_, pi_, y_, pre_, d_;
  double cfgLo_ = 0, cfgHi_ = 0;
  double sr_ = 48000, dsr_ = 48000, acc_ = 0, tau_ = 0, conf_ = 0;
  double thr_ = 0.15, vthr_ = 0.32, gate_ = 1e-3;
  double h2_ = 0, octFloor_ = 0.063;
  static constexpr double kHarmDown = 0.0316;  // -15 dB
  bool octCheck_ = false, light_ = false, harmCheck_ = false;
  bool fry_ = false;  // K-466 round 4 (see fryRead)
  bool creakGuard_ = false;  // K-466 round 5 (see setCreakGuard)
  double creakRef_ = 0;       // the period held before the frames the guard passed through (0: none)
  int creakN_ = 0, creakMax_ = 100;  // how many in a row, and at most (0.3 s, set in configure())
  static constexpr double kCreakDip = 0.05, kCreakHold = 0.25, kCreakLow = 0.02;
  double harmFloor_ = 0.01;
  int tminH_ = 2;
  FftF fftf_;
  std::vector<float> fr_, fi_, fpr_, fpi_;
  std::vector<double> hann_;  // K-466: Hann over the analysed frame (m_ samples), built in configure()
  double bq_[2][5] = {}, bz_[2][2] = {}, eAll_ = 0, eLow_ = 0, eK_ = 0.002;
  int decim_ = 1, tmin_ = 40, tmax_ = 600, w_ = 600, m_ = 1202, hop_ = 128, cnt_ = 0, phase_ = 0;
  int64_t n_ = 0;
  bool voiced_ = false;
};

}  // namespace gl::pitch
