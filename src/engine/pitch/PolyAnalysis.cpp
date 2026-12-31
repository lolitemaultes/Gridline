// Gridline - Scribe polyphonic analysis. See PolyAnalysis.h for the steps.
#include "PolyAnalysis.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>
#include "ScribePool.h"
#include "Yin.h"
#include "../../core/ClampSafe.h"

namespace gl::pitch {

namespace {

constexpr int kN = 2048;      // window (decimated samples)
constexpr int kNfft = 4096;   // zero-padded
constexpr int kBins = kNfft / 2;
constexpr int kHop = 256;
constexpr int kPartials = 12;
constexpr double kStep = 0.1;  // salience grid, semitones

bool cancelled(const std::atomic<bool>* c) { return c && c->load(std::memory_order_relaxed); }
double midiHz(double m, double a4) { return a4 * std::exp2((m - 69.0) / 12.0); }

struct Pick {
  float pitch = 0;     // MIDI, fractional
  float sal = 0;       // salience when picked
  float amp = 0;       // the strongest of its first three partials (whitened magnitude)
  bool weak = false;   // under the thresholds by less than half: only extends a note found elsewhere
};
constexpr int kMaxPicks = 8;
struct FramePicks {
  Pick p[kMaxPicks];
  uint8_t n = 0;
  float first = 0;  // the frame's first salience
};

// Per-thread state for one frame: FFT, spectra, whitening gains, salience.
class Frame {
 public:
  void configure(double dsr, const PolySettings& s) {
    dsr_ = dsr, s_ = s;
    fft_.setSize(kNfft);
    win_.resize(kN);
    for (int j = 0; j < kN; ++j) win_[static_cast<size_t>(j)] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * kPi * (j + 0.5) / kN));
    re_.assign(kNfft, 0.f), im_.assign(kNfft, 0.f);
    X_.assign(kBins, 0.f), R_.assign(kBins, 0.f), gain_.assign(kBins, 0.f);
    // third-octave triangular bands, 60 Hz .. 10 kHz (or the band edge)
    for (double c = 60; c < std::min(10000.0, 0.48 * dsr); c *= std::exp2(1.0 / 3.0)) centres_.push_back(c);
    grid_ = static_cast<int>(std::lround((s.hiMidi - s.loMidi) / kStep)) + 1;
    sal_.assign(static_cast<size_t>(grid_), 0.f);
    // per grid point: bin positions of its partials, plain and stretched (piano-like B by register)
    pos_.assign(static_cast<size_t>(grid_) * kPartials * 2, -1.f);
    wt_.assign(static_cast<size_t>(grid_) * kPartials, 0.f);
    for (int g = 0; g < grid_; ++g) {
      const double m = s.loMidi + g * kStep, f = midiHz(m, s.a4);
      const double B = std::clamp(4e-4 * std::exp2(-(m - 36) / 24.0), 5e-5, 4e-4);
      for (int h = 1; h <= kPartials; ++h) {
        const size_t i = (static_cast<size_t>(g) * kPartials + static_cast<size_t>(h - 1));
        const double f1 = h * f, f2 = h * f * std::sqrt(1 + B * h * h);
        if (f2 < 0.45 * dsr) {
          pos_[2 * i] = static_cast<float>(f1 * kNfft / dsr);
          pos_[2 * i + 1] = static_cast<float>(f2 * kNfft / dsr);
          wt_[i] = static_cast<float>((f + 27.0) / (h * f + 320.0));
        }
      }
    }
  }
  int grid() const { return grid_; }

  // x: the decimated signal; centre: the frame's centre there. Fills `out`.
  // env: one value per semitone from loMidi (the first four partials' whitened level, before any subtraction).
  void analyse(const float* x, int64_t n, int64_t centre, FramePicks& out, float* env, int semis) {
    out = FramePicks{};
    for (int m = 0; m < semis; ++m) env[m] = 0.f;
    const int64_t st = centre - kN / 2;
    double e = 0;
    for (int j = 0; j < kNfft; ++j) {
      const int64_t k = st + j;
      const float v = j < kN && k >= 0 && k < n ? x[k] * win_[static_cast<size_t>(j)] : 0.f;
      re_[static_cast<size_t>(j)] = v, im_[static_cast<size_t>(j)] = 0.f;
      e += static_cast<double>(v) * v;
    }
    if (e < 1e-10) return;
    fft_.run(re_.data(), im_.data(), kNfft, false);
    for (int k = 0; k < kBins; ++k) X_[static_cast<size_t>(k)] = std::hypot(re_[static_cast<size_t>(k)], im_[static_cast<size_t>(k)]);
    whiten();
    for (int k = 0; k < kBins; ++k) R_[static_cast<size_t>(k)] = X_[static_cast<size_t>(k)] * gain_[static_cast<size_t>(k)];
    for (int m = 0; m < semis; ++m) {
      const int g = static_cast<int>(std::lround((std::ceil(s_.loMidi - 0.5) + m - s_.loMidi) / kStep));
      if (g >= grid_) break;
      float e = 0;
      for (int h = 0; h < 4; ++h) {
        const size_t i = static_cast<size_t>(g) * kPartials + static_cast<size_t>(h);
        if (pos_[2 * i] < 0) break;
        e += peakNear(pos_[2 * i]);
      }
      env[m] = e;
    }
    // the noise floor of the whitened spectrum (median), for the absolute threshold
    {
      tmp_.assign(R_.begin() + 4, R_.begin() + std::min<int>(kBins, static_cast<int>(8000.0 * kNfft / dsr_)));
      std::nth_element(tmp_.begin(), tmp_.begin() + static_cast<std::ptrdiff_t>(tmp_.size() / 2), tmp_.end());
      floor_ = std::max(1e-9f, tmp_[tmp_.size() / 2]);
    }
    const double rel = 0.30 - 0.15 * (s_.sensitivity - 0.5);  // of the first salience
    const double absMin = (14.0 - 6.0 * (s_.sensitivity - 0.5)) * floor_;
    for (int v = 0; v < std::min(kMaxPicks, s_.maxVoices); ++v) {
      salience();
      int best = -1;
      float bv = 0;
      for (int g = 0; g < grid_; ++g) {
        if (sal_[static_cast<size_t>(g)] <= bv) continue;
        bool near = false;  // never within half a semitone of a note already taken
        for (int q = 0; q < out.n && !near; ++q) near = std::fabs(s_.loMidi + g * kStep - out.p[q].pitch) < 0.5;
        if (!near) bv = sal_[static_cast<size_t>(g)], best = g;
      }
      if (best < 0) break;
      if (v == 0) out.first = bv;
      const bool weak = bv < absMin || bv < rel * out.first;
      if (bv < 0.5 * absMin || bv < 0.5 * rel * out.first) break;
      // refine by a parabola on the grid
      double off = 0;
      if (best > 0 && best + 1 < grid_) {
        const double a = sal_[static_cast<size_t>(best - 1)], b = sal_[static_cast<size_t>(best)], c = sal_[static_cast<size_t>(best + 1)];
        const double den = a - 2 * b + c;
        if (std::fabs(den) > 1e-12) off = std::clamp(0.5 * (a - c) / den, -0.5, 0.5);
      }
      Pick& pk = out.p[out.n++];
      pk.pitch = static_cast<float>(s_.loMidi + (best + off) * kStep);
      pk.sal = bv;
      pk.weak = weak;
      pk.amp = subtract(best);
    }
  }

 private:
  void whiten() {
    const size_t B = centres_.size();
    std::vector<double>& sig = bandSig_;
    sig.assign(B, 0.0);
    for (size_t b = 0; b < B; ++b) {
      const double lo = b ? centres_[b - 1] : centres_[b] / std::exp2(1.0 / 3.0), c = centres_[b], hi = b + 1 < B ? centres_[b + 1] : c * std::exp2(1.0 / 3.0);
      const int k0 = std::max(1, static_cast<int>(lo * kNfft / dsr_)), k1 = std::min(kBins - 1, static_cast<int>(hi * kNfft / dsr_) + 1);
      double num = 0, den = 0;
      for (int k = k0; k <= k1; ++k) {
        const double f = k * dsr_ / kNfft;
        const double w = f < c ? (f - lo) / (c - lo) : (hi - f) / (hi - c);
        if (w <= 0) continue;
        num += w * X_[static_cast<size_t>(k)] * X_[static_cast<size_t>(k)], den += w;
      }
      sig[b] = den > 0 ? std::sqrt(num / den) : 0.0;
    }
    double mx = 0;
    for (double v : sig) mx = std::max(mx, v);
    const double fl = std::max(mx * 1e-4, 1e-9);
    for (int k = 0; k < kBins; ++k) {
      const double f = k * dsr_ / kNfft;
      size_t b = 0;
      while (b + 1 < B && centres_[b + 1] <= f) ++b;
      double g;
      if (f <= centres_[0]) g = std::pow(std::max(sig[0], fl), wexp_);
      else if (b + 1 >= B) g = std::pow(std::max(sig[B - 1], fl), wexp_);
      else {
        const double u = (f - centres_[b]) / (centres_[b + 1] - centres_[b]);
        g = (1 - u) * std::pow(std::max(sig[b], fl), wexp_) + u * std::pow(std::max(sig[b + 1], fl), wexp_);
      }
      gain_[static_cast<size_t>(k)] = static_cast<float>(g);
    }
  }
  float peakNear(float pos) const {
    if (pos < 1) return 0.f;
    const int k = static_cast<int>(pos + 0.5f);
    float v = 0;
    for (int q = std::max(1, k - 1); q <= std::min(kBins - 1, k + 1); ++q) v = std::max(v, R_[static_cast<size_t>(q)]);
    return v;
  }
  void salience() {
    for (int g = 0; g < grid_; ++g) {
      double a = 0, b = 0;
      const size_t base = static_cast<size_t>(g) * kPartials;
      for (int h = 0; h < kPartials; ++h) {
        const size_t i = base + static_cast<size_t>(h);
        if (pos_[2 * i] < 0) break;
        a += wt_[i] * peakNear(pos_[2 * i]);
        b += wt_[i] * peakNear(pos_[2 * i + 1]);
      }
      sal_[static_cast<size_t>(g)] = static_cast<float>(std::max(a, b));
    }
  }
  // Takes the partials of grid point g out of the residual (each limited to the mean of its neighbours: the
  // spectral smoothness of one note's partials). Returns the strongest of its first three partials.
  float subtract(int g) {
    const size_t base = static_cast<size_t>(g) * kPartials;
    // the layout (plain or stretched) that read more
    double a = 0, b = 0;
    for (int h = 0; h < kPartials; ++h) {
      const size_t i = base + static_cast<size_t>(h);
      if (pos_[2 * i] < 0) break;
      a += wt_[i] * peakNear(pos_[2 * i]), b += wt_[i] * peakNear(pos_[2 * i + 1]);
    }
    const int lay = b > a ? 1 : 0;
    float amp[kPartials + 2] = {};
    int H = 0;
    for (int h = 0; h < kPartials; ++h) {
      const size_t i = base + static_cast<size_t>(h);
      if (pos_[2 * i] < 0) break;
      amp[h + 1] = peakNear(pos_[2 * i + static_cast<size_t>(lay)]);
      H = h + 1;
    }
    float strong = 0;
    for (int h = 1; h <= H; ++h) {
      const float nb = h == 1 ? amp[1] : (amp[h - 1] + amp[h] + amp[h + 1 <= H ? h + 1 : h]) / 3.f;
      const float take = std::min(amp[h], 1.5f * nb);
      if (h <= 3) strong = std::max(strong, amp[h]);
      const float pos = pos_[2 * (base + static_cast<size_t>(h - 1)) + static_cast<size_t>(lay)];
      const int k0 = static_cast<int>(pos + 0.5f);
      for (int k = std::max(1, k0 - 4); k <= std::min(kBins - 1, k0 + 4); ++k) {
        const float d = std::fabs(k - pos);
        const float w = d < 4.f ? 0.5f + 0.5f * std::cos(static_cast<float>(kPi) * d / 4.f) : 0.f;  // Hann main lobe (zero-padded x2)
        R_[static_cast<size_t>(k)] = std::max(0.f, R_[static_cast<size_t>(k)] - take * w);
      }
    }
    return strong;
  }

  FftF fft_;
  double dsr_ = 24000;
  PolySettings s_;
  std::vector<float> win_, re_, im_, X_, R_, gain_, sal_, pos_, wt_, tmp_;
  std::vector<double> centres_, bandSig_;
  int grid_ = 0;
  float floor_ = 1e-9f;
  double wexp_ = -0.4;  // each band's level to the power 0.6 (measured: stronger whitening raises ghosts)
};

}  // namespace

bool analysePolyphonic(const float* mono, int64_t n, double sr, const PolySettings& sIn, MelodicAnalysis& out,
                       const std::function<void(float)>& progress, const std::atomic<bool>* cancel) {
  out = MelodicAnalysis{};
  if (!mono || n < 64 || !std::isfinite(sr) || sr < 8000 || sr > 768000) return false;
  PolySettings s = sIn;
  s.loMidi = std::clamp(std::isfinite(s.loMidi) ? s.loMidi : 28.0, 21.0, 90.0);
  s.hiMidi = gl::clampSafe(std::isfinite(s.hiMidi) ? s.hiMidi : 96.0, s.loMidi + 12, 108.0);
  s.maxVoices = std::clamp(s.maxVoices, 1, kMaxPicks);
  s.sensitivity = std::clamp(std::isfinite(s.sensitivity) ? s.sensitivity : 0.5, 0.0, 1.0);
  s.a4 = std::clamp(std::isfinite(s.a4) ? s.a4 : 440.0, 380.0, 500.0);
  auto report = [&](double f) {
    if (progress) progress(static_cast<float>(std::clamp(f, 0.0, 1.0)));
  };

  // ---- 1. clean copy, decimated to about 24 kHz through a windowed-sinc low-pass
  const int dec = std::max(1, static_cast<int>(std::lround(sr / 24000.0)));
  const double dsr = sr / dec;
  const int64_t nd = n / dec;
  std::vector<float> xd(static_cast<size_t>(std::max<int64_t>(nd, 1)), 0.f);
  {
    const int taps = dec == 1 ? 1 : 16 * dec + 1, half = taps / 2;
    std::vector<double> h(static_cast<size_t>(taps), 1.0);
    if (dec > 1) {
      double sum = 0;
      const double fc = 0.45 / dec;
      for (int j = 0; j < taps; ++j) {
        const double t = j - half, sinc = t == 0 ? 2 * fc : std::sin(2 * kPi * fc * t) / (kPi * t);
        h[static_cast<size_t>(j)] = sinc * (0.42 - 0.5 * std::cos(2 * kPi * j / (taps - 1)) + 0.08 * std::cos(4 * kPi * j / (taps - 1)));
        sum += h[static_cast<size_t>(j)];
      }
      for (double& v : h) v /= sum;
    }
    for (int64_t i = 0; i < nd; ++i) {
      double acc = 0;
      const int64_t c = i * dec;
      for (int j = 0; j < taps; ++j) {
        const int64_t k = c + j - half;
        if (k < 0 || k >= n) continue;
        const float v = mono[k];
        acc += h[static_cast<size_t>(j)] * (std::isfinite(v) ? std::clamp(v, -8.f, 8.f) : 0.f);
      }
      xd[static_cast<size_t>(i)] = static_cast<float>(acc);
    }
  }
  if (cancelled(cancel)) return out = MelodicAnalysis{}, false;

  // ---- 2-4. frames on the pool
  const int64_t F = nd / kHop + 1;
  std::vector<FramePicks> picks(static_cast<size_t>(F));
  std::vector<float> frameLev(static_cast<size_t>(F), -120.f);
  const int semiLo = static_cast<int>(std::ceil(s.loMidi - 0.5)), semis = static_cast<int>(std::floor(s.hiMidi + 0.5)) - semiLo + 1;
  std::vector<float> env(static_cast<size_t>(F) * static_cast<size_t>(semis), 0.f);  // per frame, per semitone
  {
    constexpr int64_t kChunk = 64;
    const int chunks = static_cast<int>((F + kChunk - 1) / kChunk);
    std::unique_ptr<Frame> frames[ScribePool::kMaxThreads];
    std::atomic<int64_t> done{0};
    const std::function<void(int, int)> task = [&](int ci, int slot) {
      if (!frames[slot]) {
        frames[slot] = std::make_unique<Frame>();
        frames[slot]->configure(dsr, s);
      }
      const int64_t a = static_cast<int64_t>(ci) * kChunk, b = std::min(F, a + kChunk);
      for (int64_t f = a; f < b; ++f) {
        const int64_t c = f * kHop;
        double e = 0;
        int cnt = 0;
        for (int64_t k = std::max<int64_t>(0, c - kHop); k < std::min(nd, c + kHop); ++k) e += static_cast<double>(xd[static_cast<size_t>(k)]) * xd[static_cast<size_t>(k)], ++cnt;
        frameLev[static_cast<size_t>(f)] = static_cast<float>(10.0 * std::log10(e / std::max(1, cnt) + 1e-14));
        frames[slot]->analyse(xd.data(), nd, c, picks[static_cast<size_t>(f)], &env[static_cast<size_t>(f) * static_cast<size_t>(semis)], semis);
      }
      const int64_t d = done.fetch_add(b - a, std::memory_order_relaxed) + (b - a);
      if (slot == 0) report(0.85 * static_cast<double>(d) / static_cast<double>(F));
    };
    if (!ScribePool::get().run(chunks, task, cancel) || cancelled(cancel)) return out = MelodicAnalysis{}, false;
  }
  // frames with too little level are empty (the gate, 60 dB under the loudest)
  {
    float peak = -200;
    for (float v : frameLev) peak = std::max(peak, v);
    for (int64_t f = 0; f < F; ++f)
      if (frameLev[static_cast<size_t>(f)] < std::max(-80.f, peak - 60.f)) picks[static_cast<size_t>(f)].n = 0;
  }

  // ---- 5. notes per semitone
  const double fps = dsr / kHop;
  auto frames = [&](double ms) { return std::max<int64_t>(1, static_cast<int64_t>(std::lround(ms * 0.001 * fps))); };
  struct Raw {
    int64_t a, b;  // frames [a, b)
    int semi;
    double pitch, conf, amp;
  };
  std::vector<Raw> raw;
  {
    const int lo = static_cast<int>(std::ceil(s.loMidi - 0.5)), hi = static_cast<int>(std::floor(s.hiMidi + 0.5));
    std::vector<float> obs(static_cast<size_t>(F)), amp(static_cast<size_t>(F)), pit(static_cast<size_t>(F));
    std::vector<uint8_t> on(static_cast<size_t>(F)), weakAt(static_cast<size_t>(F));
    std::vector<uint8_t> back(static_cast<size_t>(F) * 2);
    const double kSwitch = 3.0;
    const int64_t minLen = frames(50), bridge = frames(30);
    for (int m = lo; m <= hi; ++m) {
      bool any = false;
      for (int64_t f = 0; f < F; ++f) {
        const FramePicks& fp = picks[static_cast<size_t>(f)];
        float o = 0, a = 0, p = 0;
        bool w = false;
        for (int q = 0; q < fp.n; ++q) {
          if (std::fabs(fp.p[q].pitch - m) >= 0.5f) continue;
          if (fp.p[q].weak) {
            w = true;
            continue;
          }
          if (fp.p[q].sal / std::max(1e-9f, fp.first) > o) o = fp.p[q].sal / std::max(1e-9f, fp.first), a = fp.p[q].amp, p = fp.p[q].pitch;
        }
        obs[static_cast<size_t>(f)] = o, amp[static_cast<size_t>(f)] = a, pit[static_cast<size_t>(f)] = p;
        weakAt[static_cast<size_t>(f)] = w || o > 0;
        any = any || o > 0;
      }
      if (!any) continue;
      // two-state Viterbi: on costs -log(p), off costs -log(1 - p), p from the picked salience share
      double cOff = 0, cOn = 1e9;
      for (int64_t f = 0; f < F; ++f) {
        const double o = obs[static_cast<size_t>(f)];
        const double p = o > 0 ? std::clamp(0.55 + 0.45 * o, 0.05, 0.98) : 0.03;
        const double eOn = -std::log(p), eOff = -std::log(1 - p);
        const double offFromOff = cOff, offFromOn = cOn + kSwitch, onFromOn = cOn, onFromOff = cOff + kSwitch;
        back[static_cast<size_t>(f) * 2] = offFromOn < offFromOff ? 1 : 0;
        back[static_cast<size_t>(f) * 2 + 1] = onFromOff < onFromOn ? 0 : 1;
        const double nOff = std::min(offFromOff, offFromOn) + eOff, nOn = std::min(onFromOn, onFromOff) + eOn;
        const double mn = std::min(nOff, nOn);
        cOff = nOff - mn, cOn = nOn - mn;
      }
      int st = cOn < cOff ? 1 : 0;
      for (int64_t f = F - 1; f >= 0; --f) {
        on[static_cast<size_t>(f)] = static_cast<uint8_t>(st);
        st = back[static_cast<size_t>(f) * 2 + static_cast<size_t>(st)];
      }
      // runs, short gaps bridged, split at re-strikes (the partials' level rising 6 dB within 40 ms after a dip)
      int64_t f = 0;
      std::vector<std::pair<int64_t, int64_t>> runs;
      while (f < F) {
        while (f < F && !on[static_cast<size_t>(f)]) ++f;
        if (f >= F) break;
        const int64_t a = f;
        while (f < F && on[static_cast<size_t>(f)]) ++f;
        if (!runs.empty() && a - runs.back().second <= bridge) runs.back().second = f;
        else runs.push_back({a, f});
      }
      for (size_t r = 0; r < runs.size(); ++r) {
        // the edges through frames where the pitch was still (or already) there, only weakly
        int64_t a = runs[r].first, b = runs[r].second;
        const int64_t prevEnd = r ? runs[r - 1].second : 0, nextStart = r + 1 < runs.size() ? runs[r + 1].first : F;
        while (a > prevEnd && a - runs[r].first > -frames(300) && weakAt[static_cast<size_t>(a - 1)]) --a;
        while (b < nextStart && b - runs[r].second < frames(300) && weakAt[static_cast<size_t>(b)]) ++b;
        // this semitone's own level (its first partials, before any subtraction), dB, smoothed over 3 frames
        const size_t mi = static_cast<size_t>(m - semiLo);
        auto E = [&](int64_t f) {
          double v = 0;
          int c = 0;
          for (int64_t q = std::max<int64_t>(0, f - 1); q <= std::min(F - 1, f + 1); ++q) v += env[static_cast<size_t>(q) * static_cast<size_t>(semis) + mi], ++c;
          return 20.0 * std::log10(v / std::max(1, c) + 1e-9);
        };
        std::vector<int64_t> cuts{a};
        // a dip of 6 dB or more under the level on both sides (within 300 ms), rising again: a new attack
        {
          const int64_t look = frames(300);
          int64_t last = a;
          for (int64_t g = a + minLen; g < b - minLen; ++g) {
            const double v = E(g);
            if (v > E(g - 1) || v > E(g + 1)) continue;
            double l = -1e9, rr = -1e9;
            for (int64_t q = std::max(a, g - look); q < g; ++q) l = std::max(l, E(q));
            for (int64_t q = g + 1; q < std::min(b, g + look); ++q) rr = std::max(rr, E(q));
            if (l - v < 6 || rr - v < 6) continue;
            int64_t at = g;
            double best = 0;
            for (int64_t q = g + 1; q < std::min(b, g + frames(150)); ++q) {
              const double d = E(q) - E(q - 1);
              if (d > best) best = d, at = q;
            }
            if (at - last >= frames(80) && b - at >= minLen) cuts.push_back(at), last = at;
          }
        }
        cuts.push_back(b);
        for (size_t c = 0; c + 1 < cuts.size(); ++c) {
          const int64_t x0 = cuts[c], x1 = cuts[c + 1];
          if (x1 - x0 < minLen) continue;
          std::vector<float> ps;
          double conf = 0, am = 0;
          int cnt = 0;
          for (int64_t g = x0; g < x1; ++g) {
            if (pit[static_cast<size_t>(g)] > 0) ps.push_back(pit[static_cast<size_t>(g)]);
            conf += obs[static_cast<size_t>(g)], am = std::max(am, static_cast<double>(amp[static_cast<size_t>(g)]));
            ++cnt;
          }
          if (ps.empty()) continue;
          std::nth_element(ps.begin(), ps.begin() + static_cast<std::ptrdiff_t>(ps.size() / 2), ps.end());
          raw.push_back({x0, x1, m, ps[ps.size() / 2], conf / std::max(1, cnt), am});
        }
      }
      if (cancelled(cancel)) return out = MelodicAnalysis{}, false;
    }
  }
  report(0.92);

  // ---- notes, sorted by start then pitch; voices; doubled parts
  std::sort(raw.begin(), raw.end(), [](const Raw& a, const Raw& b) { return a.a != b.a ? a.a < b.a : a.semi < b.semi; });
  // A note an octave above another that starts and ends with it (within 40 / 120 ms), several times in a row in
  // parallel, is the same part doubled: one note (the upper, the melody) marked doubled; the lower is dropped.
  std::vector<bool> drop(raw.size(), false);
  std::vector<int> pairUp(raw.size(), -1);
  for (size_t i = 0; i < raw.size(); ++i)
    for (size_t j = 0; j < raw.size(); ++j) {
      if (raw[j].semi != raw[i].semi + 12) continue;
      if (std::llabs(raw[j].a - raw[i].a) <= frames(40) && std::llabs(raw[j].b - raw[i].b) <= frames(120)) pairUp[i] = static_cast<int>(j);
    }
  for (size_t i = 0; i < raw.size(); ++i) {
    if (pairUp[i] < 0) continue;
    // parallel: the next note of this lower line (the next start after this one ends) is paired too, or the
    // previous one is
    auto pairedNear = [&](bool after) {
      for (size_t k = 0; k < raw.size(); ++k) {
        if (k == i || pairUp[k] < 0) continue;
        const int64_t gap = after ? raw[k].a - raw[i].b : raw[i].a - raw[k].b;
        if (gap >= -frames(40) && gap <= frames(250) && std::abs(raw[k].semi - raw[i].semi) <= 7) return true;
      }
      return false;
    };
    if (pairedNear(true) || pairedNear(false)) drop[i] = true;
  }
  // A note on a partial of a louder, clearer note sounding with it (an octave, a twelfth, two octaves, a major
  // seventeenth or a nineteenth above, most of its length) is that note's partial left over: dropped. K-470 K6: so is
  // such a note under 300 ms however loud (whitening lifts a sustained note's upper partials into short notes;
  // measured: fewer octave-off notes on every generated set, pads and sung parts most).
  for (size_t i = 0; i < raw.size(); ++i) {
    if (drop[i]) continue;
    for (size_t j = 0; j < raw.size() && !drop[i]; ++j) {
      if (j == i || drop[j]) continue;
      const double d = raw[i].pitch - raw[j].pitch;
      bool partial = false;
      for (double iv : {12.0, 19.02, 24.0, 27.86, 31.02}) partial = partial || std::fabs(d - iv) < 0.6;
      if (!partial) continue;
      const int64_t ov = std::min(raw[i].b, raw[j].b) - std::max(raw[i].a, raw[j].a);
      const bool brief = raw[i].b - raw[i].a < frames(300);
      if (ov >= (raw[i].b - raw[i].a) * 7 / 10 && (brief || (raw[i].amp < raw[j].amp && raw[i].conf < raw[j].conf))) drop[i] = true;
    }
  }
  // K-470 K6, a melody doubled an octave below: the lower part's own fundamental is weak beside the melody, and every
  // even partial of it is a partial of the melody, so what reads is the melody and the lower part's third partial (a
  // fifth above the melody, starting and ending with it). That fifth is dropped and the melody marked doubled when
  // the sound shows the lower part (its fundamental, and its fifth or seventh partial, which belong to neither note,
  // standing out of the spectrum around them) and no note was found there (a chord with its root an octave below
  // reads that root).
  std::vector<bool> octDouble(raw.size(), false);
  {
    FftF fft;
    constexpr int W = 4096;
    fft.setSize(W);
    std::vector<float> re(static_cast<size_t>(W)), im(static_cast<size_t>(W));
    std::vector<double> pw(static_cast<size_t>(W / 2 + 1));
    // the lower part's partials 1, 5, 7 over the frames [a, b) (of note `self`): each one's peak over the spectrum
    // around it, dB; a partial that another note sounding there explains (one of its first ten partials) does not count
    auto lowerShows = [&](size_t self, int64_t a, int64_t b, double f0) {
      std::vector<double> others;
      for (size_t k = 0; k < raw.size(); ++k)
        if (k != self && !drop[k] && std::min(raw[k].b, b) - std::max(raw[k].a, a) > 0) others.push_back(midiHz(raw[k].pitch, s.a4));
      auto explained = [&](double fh) {
        for (double fo : others)
          for (int g = 1; g <= 10; ++g)
            if (std::fabs(fh / (g * fo) - 1.0) < 0.015) return true;
        return false;
      };
      std::fill(pw.begin(), pw.end(), 0.0);
      int cnt = 0;
      const int64_t step = std::max<int64_t>(1, (b - a) / 6);
      for (int64_t f = a + step / 2; f < b && cnt < 6; f += step, ++cnt) {
        const int64_t st = f * kHop - W / 2;
        for (int j = 0; j < W; ++j) {
          const int64_t q = st + j;
          const float w = 0.5f - 0.5f * std::cos(2.f * static_cast<float>(kPi) * static_cast<float>(j) / W);
          re[static_cast<size_t>(j)] = q >= 0 && q < nd ? xd[static_cast<size_t>(q)] * w : 0.f;
          im[static_cast<size_t>(j)] = 0.f;
        }
        fft.run(re.data(), im.data(), W, false);
        for (int k = 0; k <= W / 2; ++k) pw[static_cast<size_t>(k)] += static_cast<double>(re[static_cast<size_t>(k)]) * re[static_cast<size_t>(k)] + static_cast<double>(im[static_cast<size_t>(k)]) * im[static_cast<size_t>(k)];
      }
      const double bin = dsr / W;
      auto stands = [&](int h) {
        const double fh = h * f0;
        if (fh * 1.3 >= dsr / 2 || explained(fh)) return -100.0;
        double peak = 0;
        for (int k = static_cast<int>(fh * 0.985 / bin); k <= static_cast<int>(fh * 1.015 / bin) + 1; ++k) peak = std::max(peak, pw[static_cast<size_t>(k)]);
        std::vector<double> around;
        for (int k = static_cast<int>(fh * 0.8 / bin); k <= static_cast<int>(fh * 1.2 / bin); ++k)
          if (std::fabs(k * bin - fh) > 0.04 * fh) around.push_back(pw[static_cast<size_t>(k)]);
        if (around.empty()) return -100.0;
        std::nth_element(around.begin(), around.begin() + static_cast<std::ptrdiff_t>(around.size() / 2), around.end());
        return 10.0 * std::log10((peak + 1e-20) / (around[around.size() / 2] + 1e-20));
      };
      return stands(1) >= 12 && std::max(stands(5), stands(7)) >= 6;
    };
    for (size_t i = 0; i < raw.size(); ++i) {
      if (drop[i]) continue;
      for (size_t j = 0; j < raw.size(); ++j) {
        if (j == i || drop[j] || std::fabs(raw[i].pitch - raw[j].pitch - 7.02) > 0.4) continue;
        if (std::llabs(raw[i].a - raw[j].a) > frames(80) || std::llabs(raw[i].b - raw[j].b) > frames(200) || raw[i].amp >= raw[j].amp) continue;
        bool found = false;  // a note an octave under the melody, sounding with it
        for (size_t k = 0; k < raw.size() && !found; ++k)
          found = !drop[k] && std::fabs(raw[k].pitch - (raw[j].pitch - 12)) < 0.5 && std::min(raw[k].b, raw[j].b) - std::max(raw[k].a, raw[j].a) > (raw[j].b - raw[j].a) / 2;
        if (found || !lowerShows(j, raw[j].a, raw[j].b, midiHz(raw[j].pitch - 12, s.a4))) continue;
        drop[i] = true;
        octDouble[j] = true;
        break;
      }
    }
    // the same lower part where neither it nor its third partial read as a note (notes of 150 ms or more)
    for (size_t j = 0; j < raw.size(); ++j) {
      if (drop[j] || octDouble[j] || raw[j].b - raw[j].a < frames(150)) continue;
      bool found = false;
      for (size_t k = 0; k < raw.size() && !found; ++k)
        found = !drop[k] && std::fabs(raw[k].pitch - (raw[j].pitch - 12)) < 0.5 && std::min(raw[k].b, raw[j].b) - std::max(raw[k].a, raw[j].a) > (raw[j].b - raw[j].a) / 2;
      if (!found && lowerShows(j, raw[j].a, raw[j].b, midiHz(raw[j].pitch - 12, s.a4))) octDouble[j] = true;
    }
  }
  const int hop = kHop * dec;
  for (size_t i = 0; i < raw.size(); ++i) {
    if (drop[i]) continue;
    Note nt;
    nt.start = std::min<int64_t>(n, std::max<int64_t>(0, raw[i].a * hop - hop / 2));
    nt.end = std::min<int64_t>(n, raw[i].b * hop + hop / 2);
    nt.pitch = static_cast<float>(raw[i].pitch);
    nt.levelDb = static_cast<float>(20.0 * std::log10(raw[i].amp + 1e-9));
    nt.confidence = static_cast<float>(std::clamp(raw[i].conf, 0.0, 1.0));
    bool dbl = octDouble[i];
    for (size_t k = 0; k < raw.size(); ++k)
      if (drop[k] && pairUp[k] == static_cast<int>(i)) dbl = true;
    nt.doubled = dbl;
    out.notes.push_back(nt);
  }
  std::sort(out.notes.begin(), out.notes.end(), [](const Note& a, const Note& b) { return a.start != b.start ? a.start < b.start : a.pitch < b.pitch; });
  // Voices: notes that overlap by half the shorter one or more sound together (joined into groups); within a
  // group the notes are numbered by pitch, 0 the lowest.
  {
    const size_t N = out.notes.size();
    std::vector<size_t> up(N);
    for (size_t i = 0; i < N; ++i) up[i] = i;
    auto root = [&](size_t i) {
      while (up[i] != i) i = up[i] = up[up[i]];
      return i;
    };
    for (size_t i = 0; i < N; ++i)
      for (size_t j = i + 1; j < N && out.notes[j].start < out.notes[i].end; ++j) {
        const Note &a = out.notes[i], &b = out.notes[j];
        const int64_t ov = std::min(a.end, b.end) - std::max(a.start, b.start), shorter = std::min(a.end - a.start, b.end - b.start);
        if (2 * ov >= shorter) up[root(j)] = root(i);
      }
    std::vector<std::vector<size_t>> groups(N);
    for (size_t i = 0; i < N; ++i) groups[root(i)].push_back(i);
    for (auto& g : groups) {
      std::stable_sort(g.begin(), g.end(), [&](size_t a, size_t b) { return out.notes[a].pitch < out.notes[b].pitch; });
      for (size_t r = 0; r < g.size(); ++r) out.notes[g[r]].voice = static_cast<uint8_t>(std::min<size_t>(r, 255));
    }
  }

  // ---- the frame grid of a melodic analysis (2.5 ms), level only
  out.mode = 1;
  out.analyserVersion = kPolyAnalyserVersion;
  out.sampleRate = sr;
  out.frames = n;
  out.hop = std::max(1, static_cast<int>(std::lround(0.0025 * sr)));
  out.settings.fminHz = midiHz(s.loMidi, s.a4), out.settings.fmaxHz = midiHz(s.hiMidi, s.a4), out.settings.sensitivity = s.sensitivity, out.settings.a4 = s.a4;
  const int64_t G = (n + out.hop - 1) / out.hop;
  out.f0.assign(static_cast<size_t>(G), 0.f);
  out.centre.assign(static_cast<size_t>(G), 0.f);
  out.voicing.assign(static_cast<size_t>(G), 0.f);
  out.levelDb.assign(static_cast<size_t>(G), -120.f);
  for (int64_t g = 0; g < G; ++g) {
    const int64_t f = gl::clampSafe<int64_t>((g * out.hop) / hop, 0, F - 1);
    out.levelDb[static_cast<size_t>(g)] = frameLev[static_cast<size_t>(f)];
    out.voicing[static_cast<size_t>(g)] = picks[static_cast<size_t>(f)].n ? 1.f : 0.f;
  }
  out.tuning = static_cast<float>(estimateTuning(out.notes));
  detectKeyFromNotes(out.notes, sr, out.key, out.key2, out.tuning);
  {
    double dev = 0;
    for (const Note& nt : out.notes) dev += std::fabs(nt.pitch - std::round(nt.pitch));
    out.meanDeviation = out.notes.empty() ? 0.f : static_cast<float>(dev / static_cast<double>(out.notes.size()));
  }
  report(1.0);
  return true;
}

double chordShare(const MelodicAnalysis& a) {
  if (a.sampleRate <= 0 || a.frames <= 0 || a.notes.empty()) return 0;
  const int64_t hop = std::max<int64_t>(1, static_cast<int64_t>(std::lround(0.01 * a.sampleRate)));
  const int64_t minLen = static_cast<int64_t>(std::lround(0.15 * a.sampleRate));
  std::vector<const Note*> on;
  for (const Note& nt : a.notes)
    if (nt.end - nt.start >= minLen) on.push_back(&nt);
  auto harmonic = [](double d) {
    for (double h : {0.0, 12.0, 19.02, 24.0})
      if (std::fabs(d - h) < 0.5) return true;
    return false;
  };
  int64_t sounding = 0, chords = 0;
  std::vector<const Note*> now;
  for (int64_t t = 0; t < a.frames; t += hop) {
    now.clear();
    for (const Note* p : on)
      if (p->start <= t && t < p->end) now.push_back(p);
    if (now.empty()) continue;
    ++sounding;
    const Note* lo = now[0];
    for (const Note* p : now) lo = p->pitch < lo->pitch ? p : lo;
    for (const Note* p : now) {
      const double d = static_cast<double>(p->pitch) - static_cast<double>(lo->pitch);
      if (p != lo && d <= 24.5 && !harmonic(d)) {
        ++chords;
        break;
      }
    }
  }
  return sounding ? static_cast<double>(chords) / static_cast<double>(sounding) : 0;
}

}  // namespace gl::pitch
