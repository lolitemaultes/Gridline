// Gridline - shared pitch core: streaming TD-PSOLA pitch shifter (K-84 phase 0).
//
// Moved verbatim out of Autox (src/packs/autox/autox_core.h, where it was `core::Studio`, the
// Studio engine). Only the namespace (gl::pitch) and the class name (PsolaShifter) differ; Autox
// keeps its old name through an alias in autox_core.h and test_pitch_core pins its output hash.
// Pitch marks are tracked by cross-correlation, Hann grains (Tukey when pitching down) are placed
// every period / ratio, grain resampling moves the formants; constant latency; stereo linked.
// Every buffer is allocated in the constructor; configure(), clear() and process() never allocate.
// Plain C++ (no Gridline types).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include "Yin.h"  // Ring, kPi
#include "../../core/ClampSafe.h"

namespace gl::pitch {

// ------------------------------------------------------------------ Studio engine
class PsolaShifter {
 public:
  static constexpr int kBits = 16, kMarks = 1024;
  PsolaShifter() {
    inL_.init(kBits), inR_.init(kBits), ana_.init(kBits), lp_.init(kBits), outL_.init(kBits), outR_.init(kBits);
    ratio_.init(kBits), g_.init(kBits), wt_.init(kBits);
  }
  // Latency (samples) for this sample rate and lowest pitch.
  static int latency(double sampleRate, double fmin) {
    const double tmax = std::ceil(sampleRate / fmin), hmax = std::ceil(1.15 * tmax);
    return static_cast<int>(hmax + std::max(hmax, std::ceil(1.7 * tmax))) + 8;
  }
  // K-400b E4: a short, fixed latency for singing through it. Grains are at most half the budget
  // wide (a full period for notes down to about 0.8 x the range's middle pitch, shorter below that) and use the
  // newest pitch marks found; the formants stay where they are as in configure().
  static int lowLatency(double sampleRate, double fmin, double fmax) {
    const double fc = std::sqrt(std::max(1.0, fmin) * std::max(1.0, fmax));
    return static_cast<int>(std::min(0.012 * sampleRate, std::ceil(2.5 * sampleRate / fc) + 10.0));
  }
  void configureLowLatency(double sampleRate, double fmin, double fmax) {
    configure(sampleRate, fmin);
    L_ = lowLatency(sampleRate, fmin, fmax);
    hmax_ = std::max(16.0, std::floor((L_ - 10) * 0.5));
    clear();
  }
  void configure(double sampleRate, double fmin) {
    sr_ = sampleRate;
    tmax_ = std::ceil(sampleRate / fmin);
    hmax_ = std::ceil(1.15 * tmax_);
    L_ = latency(sampleRate, fmin);
    uv_ = std::max(32.0, std::round(128.0 * sampleRate / 48000.0));
    lpc_ = 1.0 - std::exp(-2.0 * kPi * 700.0 / sampleRate);
    clear();
  }
  void clear() {
    inL_.clear(), inR_.clear(), ana_.clear(), lp_.clear(), outL_.clear(), outR_.clear();
    ratio_.clear(), g_.clear(), wt_.clear();
    w_ = 0;
    last_ = -1;
    head_ = count_ = 0;
    syn_ = -1;
    l1_ = l2_ = 0;
  }
  int latency() const { return L_; }
  // K-400b E5 (off by default, so other callers keep their exact output): smooth voicing changes. Where
  // grains of different spacing overlap (voiced to unvoiced and back), the overlap-add is divided by the
  // summed window weight where that sum goes above one, so no bump is left. (Carrying the last voiced
  // mark's phase across short gaps was tried and dropped: on the vocal bench it added clicks on vibrato
  // with a slow retune.) Round 2: an unvoiced grain reads the input at its own output place instead of
  // at its mark, so sibilants and breath come out at their level (no comb from repeated noise).
  void setSmoothVoicing(bool on) { smooth_ = on; }
  // K-466 round 5 (off by default, so other callers keep their exact output): a period longer than the grains
  // can reach (a low voice at a short latency) cut each grain to the reach, and the window's floor of 0.6 x reach
  // on its ramps then left a gap every period, a soft click a period. With this on, such a grain's ramps are
  // exactly the overlap with the next one (down to a quarter of the reach), so the grains still add up to one.
  void setReachFit(bool on) { reachFit_ = on; }
  // K-466 round 5 (off by default): unvoiced grains take the formant factor too, so a voice that drops out of
  // voicing for a moment (the turn of a wide vibrato) keeps its formants instead of flicking back to the sung ones.
  void setUnvoicedFormant(bool on) { uvFormant_ = on; }
  // T: detected period (full-rate samples) when voiced; ratio: pitch ratio; g: grain resampling
  // (formant) factor; lead: how far behind the input the detector's view lies (samples), so each
  // grain gets the correction worked out for its own stretch of the voice, not the newest one.
  // y*: the processed output; d*: the input delayed by the latency.
  void process(float xl, float xr, double T, bool voiced, double ratio, double g, double lead, float& yl, float& yr, float& dl, float& dr) {
    inL_.at(w_) = xl, inR_.at(w_) = xr;
    ratio_.at(w_) = static_cast<float>(std::clamp(ratio, 0.25, 4.0));
    g_.at(w_) = static_cast<float>(std::clamp(g, 0.5, 2.0));
    lead_ = gl::clampSafe(lead, 0.0, static_cast<double>(L_) - hmax_);
    const float m = 0.5f * (xl + xr);
    ana_.at(w_) = m;
    l1_ += (m - l1_) * lpc_;
    l2_ += (l1_ - l2_) * lpc_;
    lp_.at(w_) = static_cast<float>(l2_);
    ++w_;
    place(gl::clampSafe(T, 32.0, tmax_), voiced);
    const int64_t o = w_ - 1 - L_;  // the input sample L_ before this one
    if (syn_ < static_cast<double>(o) - 2 * hmax_) syn_ = static_cast<double>(o);
    while (count_ > 0 && syn_ <= static_cast<double>(o) + hmax_ + 1) {
      const int64_t at = std::min(w_ - 1, static_cast<int64_t>(syn_ + lead_));
      grain(ratio_.get(at), g_.get(at));
    }
    yl = outL_.get(o), yr = outR_.get(o);
    if (smooth_) {
      const float wsum = wt_.get(o);
      if (wsum > 1.0f) yl /= wsum, yr /= wsum;
      wt_.at(o) = 0;
    }
    outL_.at(o) = 0, outR_.at(o) = 0;
    dl = inL_.get(o), dr = inR_.get(o);
  }

 private:
  struct Mark {
    int64_t pos = 0;
    double T = 128;
    bool v = false;
  };
  const Mark& mark(int back) const { return marks_[(head_ - 1 - back + kMarks) % kMarks]; }
  double ncc(int64_t a, int64_t b, int half) const {
    double s = 0, ea = 0, eb = 0;
    for (int k = -half; k <= half; k += 2) {
      const double x = ana_.get(a + k), y = ana_.get(b + k);
      s += x * y, ea += x * x, eb += y * y;
    }
    return s / std::sqrt(ea * eb + 1e-20);
  }
  void place(double T, bool v) {
    if (last_ < 0) last_ = w_ - 1;
    for (;;) {
      int64_t pos;
      if (v) {
        const int half = static_cast<int>(T * 0.5);
        const int64_t lo = last_ + static_cast<int64_t>(0.8 * T), hi = last_ + static_cast<int64_t>(1.2 * T) + 1;
        if (hi + half >= w_) break;
        pos = last_ + static_cast<int64_t>(T + 0.5);
        if (count_ > 0 && mark(0).v) {  // keep the waveform's phase from mark to mark
          double bv = -2;
          for (int64_t k = lo; k <= hi; ++k) {
            const double c = ncc(last_, k, half);
            if (c > bv) bv = c, pos = k;
          }
        } else {  // the first voiced mark: the largest low-passed peak
          float pk = -1e30f;
          for (int64_t k = lo; k <= hi; ++k)
            if (lp_.get(k) > pk) pk = lp_.get(k), pos = k;
        }
      } else {
        pos = last_ + static_cast<int64_t>(uv_);
        if (pos >= w_) break;
      }
      Mark& mk = marks_[head_];
      mk.pos = pos;
      mk.T = v ? T : uv_;
      mk.v = v;
      head_ = (head_ + 1) % kMarks;
      count_ = std::min(count_ + 1, kMarks);
      last_ = pos;
    }
  }
  void grain(double ratio, double g) {
    // the latest mark at or before syn (and the one after it, for the period)
    int bi = count_ - 1;
    for (int k = 0; k < count_; ++k)
      if (static_cast<double>(mark(k).pos) <= syn_) {
        bi = k;
        break;
      }
    const Mark& m = mark(bi);
    double Ta = m.T;
    if (m.v && bi > 0 && mark(bi - 1).v) Ta = static_cast<double>(mark(bi - 1).pos - m.pos);
    const double H = m.v ? Ta / ratio : uv_;
    // K-400b: a voiced grain spans one analysis period either side of its mark, whatever the spacing:
    // a wider grain carries the neighbouring pulses along, and pitching down by a lot (an octave) then
    // repeated the source period instead of the new one (the octave below stayed at the sung pitch).
    double h = m.v ? std::min(hmax_, Ta) : uv_;
    const double gg = m.v || uvFormant_ ? g : 1.0;
    if (gg > 1.0) h = std::min(h, hmax_ / gg);
    // Hann over 2h when the grains overlap (overlap sum h/H, scaled back). Further apart (pitching
    // down) the window gets a flat top inside the same span, so up to 1.4 h apart the grains still
    // add up to exactly one; beyond that the ramps stay at least 0.6 h long (a gap opens between
    // grains, as it must for a lower pitch) and the level is partly made up.
    double flat = 0, ramp = h, gain = std::min(1.0, H / h);
    if (H > h) {
      const bool cut = reachFit_ && m.v && Ta > hmax_ && ratio > 0.94;  // (cut by the reach, not pitching down)
      ramp = std::max(2 * h - H, (cut ? 0.25 : 0.6) * h);
      flat = 2 * (h - ramp);
      const double area = flat + ramp;  // the window's integral
      gain = std::sqrt(std::max(1.0, H / std::max(1.0, area)));
    }
    const double s = syn_;
    const int64_t k0 = static_cast<int64_t>(std::ceil(s - h)), k1 = static_cast<int64_t>(std::floor(s + h));
    for (int64_t k = k0; k <= k1; ++k) {
      const double off = static_cast<double>(k) - s, a = std::fabs(off);
      double wv;
      if (a <= flat * 0.5) wv = 1.0;
      else if (ramp > 0 && a < flat * 0.5 + ramp) wv = 0.5 + 0.5 * std::cos(kPi * (a - flat * 0.5) / ramp);
      else wv = 0.0;
      if (wv <= 0) continue;
      // (E5, round 2: an unvoiced grain reads the input at its own place, so noise adds up exactly)
      const double src = (smooth_ && !m.v ? s : static_cast<double>(m.pos)) + off * gg;
      const float wg = static_cast<float>(wv * gain);
      outL_.at(k) += inL_.cubic(src) * wg;
      outR_.at(k) += inR_.cubic(src) * wg;
      if (smooth_) wt_.at(k) += static_cast<float>(wv * std::min(1.0, H / h));  // the overlap weight (make-up gain left out)
    }
    syn_ += std::max(H, 8.0);
  }
  Ring inL_, inR_, ana_, lp_, outL_, outR_, ratio_, g_, wt_;
  bool smooth_ = false, reachFit_ = false, uvFormant_ = false;
  Mark marks_[kMarks];
  int head_ = 0, count_ = 0, L_ = 1000;
  int64_t w_ = 0, last_ = -1;
  double sr_ = 48000, tmax_ = 600, hmax_ = 690, uv_ = 128, syn_ = -1, lpc_ = 0.1, l1_ = 0, l2_ = 0, lead_ = 0;
};

}  // namespace gl::pitch
