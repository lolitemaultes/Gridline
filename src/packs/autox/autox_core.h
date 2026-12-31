// Gridline - Autox DSP core (plain C++: no Gridline types, so offline tools and tests can run it).
//
//   (Fft, Detector and Studio live in src/engine/pitch/Yin.h and Psola.h, shared with Scribe;
//   the names below are aliases, the code is unchanged)
//   Fft         radix-2 complex FFT, tables built once (up to 8192 points)
//   Detector    YIN: difference function by FFT autocorrelation, cumulative-mean normalisation,
//               absolute threshold, parabolic interpolation, an octave guard; input decimated to
//               about 48 kHz; window = one period of the lowest pitch looked for
//   LiveShifter delay-line read head at the pitch ratio, re-spliced by whole periods (refined by
//               cross-correlation), one-period crossfade; stereo linked
//   Studio      streaming TD-PSOLA: pitch marks tracked by cross-correlation, Hann grains (Tukey
//               when pitching down) placed every period / ratio, grain resampling for formants;
//               constant latency; stereo linked
//   Controller  target note, retune glide, Humanize, Flex, natural and added vibrato, Transpose
//   Processor   all of the above for one instance
// Every buffer is allocated in the constructors; configure(), clear() and process() never allocate.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include "../../engine/pitch/Psola.h"
#include "../../engine/pitch/Yin.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::autox::core {

inline constexpr double kPi = 3.14159265358979323846;

inline double smoothstep(double x) {
  x = std::clamp(x, 0.0, 1.0);
  return x * x * (3.0 - 2.0 * x);
}

// ------------------------------------------------------------------ ring buffer, FFT, YIN detector
// Now shared with Scribe (K-84 phase 0): src/engine/pitch/Yin.h holds them verbatim.
using gl::pitch::Ring;
using gl::pitch::Fft;
using Detector = gl::pitch::YinDetector;

// ------------------------------------------------------------------ Live engine
class LiveShifter {
 public:
  static constexpr int kBits = 16;
  LiveShifter() {
    l_.init(kBits);
    r_.init(kBits);
    m_.init(kBits);
    // E3: a 16-tap windowed-sinc reader (Kaiser, cut at 0.94 of Nyquist), 256 phases plus the end one
    sinc_.assign(static_cast<size_t>((kPhases + 1) * kTaps), 0.0f);
    auto bessel0 = [](double x) {
      double sum = 1, term = 1;
      for (int k = 1; k < 30; ++k) term *= (x / (2 * k)) * (x / (2 * k)), sum += term;
      return sum;
    };
    const double beta = 7.0, fc = 0.94, i0b = bessel0(beta);
    for (int p = 0; p <= kPhases; ++p) {
      const double f = static_cast<double>(p) / kPhases;
      double sum = 0;
      for (int k = 0; k < kTaps; ++k) {
        const double x = static_cast<double>(k - (kTaps / 2 - 1)) - f, u = x / (kTaps / 2);
        const double w = std::fabs(u) >= 1 ? 0.0 : bessel0(beta * std::sqrt(1 - u * u)) / i0b;
        const double sn = std::fabs(x) < 1e-9 ? 1.0 : std::sin(kPi * fc * x) / (kPi * fc * x);
        sinc_[static_cast<size_t>(p * kTaps + k)] = static_cast<float>(fc * sn * w);
        sum += fc * sn * w;
      }
      for (int k = 0; k < kTaps; ++k) sinc_[static_cast<size_t>(p * kTaps + k)] = static_cast<float>(sinc_[static_cast<size_t>(p * kTaps + k)] / sum);
    }
  }
  // The read head's resting delay (samples) for a voice range: half a period of the range's middle
  // note past the minimum. The head wanders within half a period of it while correcting; this is the
  // latency the host is told, and the dry signal is delayed by it so Mix blends line up.
  static int restDelay(double sampleRate, double fmin, double fmax) {
    const double fc = std::sqrt(std::max(1.0, fmin) * std::max(1.0, fmax));
    return static_cast<int>(std::lround(6.0 + 0.5 * sampleRate / fc));
  }
  void configure(double sampleRate, int restDelay) {
    sr_ = sampleRate;
    rest_ = std::max(8, restDelay);
    clear();
  }
  void clear() {
    l_.clear(), r_.clear(), m_.clear();
    w_ = 0;
    d_ = od_ = 0;
    fade_ = 0;
    F_ = 1;
    exact_ = 0;
  }
  // P: the period (full-rate samples) the splices jump by. `settle` (round 2, unvoiced sound with the head
  // at the input's speed): the head eases onto a whole sample and the output fades to the exact sample
  // there, so breath and sibilants keep their top octave (a fractional read loses up to 0.7 dB of it).
  void process(float xl, float xr, double ratio, double P, float& yl, float& yr, bool settle = false) {
    l_.at(w_) = xl, r_.at(w_) = xr, m_.at(w_) = 0.5f * (xl + xr);
    ++w_;
    const double s = sr_ / 48000.0;
    P = gl::clampSafe(P, 32.0 * s, 1600.0 * s);
    const int Fl = gl::clampSafe(static_cast<int>(P), static_cast<int>(96 * s), static_cast<int>(576 * s));
    const double dmin = (smooth_ ? 10.0 : 6.0) + std::max(0.0, ratio - 1.0) * Fl;  // (the sinc reader needs 8 ahead)
    const double dmax = static_cast<double>((int64_t(1) << kBits) - 64);
    if (d_ <= 0) d_ = static_cast<double>(rest_);
    d_ += 1.0 - ratio;
    if (fade_ > 0) od_ += 1.0 - ratio;
    if (fade_ == 0 && (d_ < dmin || d_ > dmin + P)) {
      double cand = d_ < dmin ? d_ + P * std::ceil((dmin - d_) / P) : d_ - P * std::floor((d_ - dmin) / P);
      double best = cand, bc = -2;
      if (smooth_) {
        // E3: a wider search (a quarter period either way) over a window of a full period, scored by
        // similarity with a small pull towards the nominal splice.
        const int rr = static_cast<int>(P * 0.25), win = std::max(static_cast<int>(160 * s), static_cast<int>(P));
        double bs = -1e9;
        for (int k = -rr; k <= rr; ++k) {
          const double c2 = cand + k;
          if (c2 < dmin || c2 > dmax) continue;
          const double c = corr(d_, c2, win);
          const double sc = c - 0.15 * std::fabs(static_cast<double>(k)) / std::max(1, rr);
          if (sc > bs) bs = sc, bc = c, best = c2;
        }
      } else {
        const int rr = static_cast<int>(P * 0.12), win = static_cast<int>(160 * s);
        for (int k = -rr; k <= rr; ++k) {
          const double c2 = cand + k;
          if (c2 < dmin || c2 > dmax) continue;
          const double c = corr(d_, c2, win);
          if (c > bc) bc = c, best = c2;
        }
      }
      od_ = d_;
      d_ = std::min(best, dmax);
      fade_ = F_ = Fl;
    }
    const double base = static_cast<double>(w_ - 1);
    bool whole = false;
    if (smooth_) {
      if (settle && fade_ == 0 && std::fabs(ratio - 1.0) < 1e-4) {
        const double r = std::round(d_);
        d_ += std::clamp(r - d_, -0.02, 0.02);
        if (std::fabs(d_ - r) < 1e-9) d_ = r, whole = true;
      }
      exact_ += ((whole ? 1.0f : 0.0f) - exact_) * 0.02f;
      if (!whole && exact_ < 1e-4f) exact_ = 0;
    }
    float a, b;
    read(base - d_, a, b);
    if (exact_ > 0) {  // (only while the head sits on a whole sample)
      const int64_t i = static_cast<int64_t>(std::llround(base - d_));
      a += (l_.get(i) - a) * exact_, b += (r_.get(i) - b) * exact_;
    }
    if (fade_ > 0) {
      const float t = static_cast<float>(fade_) / static_cast<float>(F_);
      const double p = base - std::max(smooth_ ? 9.0 : 2.0, od_);
      if (smooth_) {  // a raised-cosine crossfade: no corner at either end
        float pa, pb;
        read(p, pa, pb);
        const float go = 0.5f - 0.5f * std::cos(3.14159265f * t), gi = 1 - go;
        a = a * gi + pa * go;
        b = b * gi + pb * go;
      } else {
        a = a * (1 - t) + l_.cubic(p) * t;
        b = b * (1 - t) + r_.cubic(p) * t;
      }
      --fade_;
    }
    yl = a, yr = b;
  }
  // The input as it was the resting delay ago (the dry path at the reported latency).
  void dry(float& dl, float& dr) const {
    const int64_t i = w_ - 1 - rest_;
    dl = l_.get(i), dr = r_.get(i);
  }
  int rest() const { return rest_; }
  double delay() const { return d_; }
  // K-400b E3 (on in Autox): wider, similarity-scored splices, raised-cosine crossfades and a sinc reader.
  // (Equal-power crossfades on weak matches were tried and dropped: they clicked on vocal fry.)
  void setSmooth(bool on) { smooth_ = on; }

 private:
  static constexpr int kTaps = 16, kPhases = 256;
  // Both channels at a fractional position: the cubic of before, or (E3) the sinc reader, which keeps
  // the top octave (breath, sibilants) at its level.
  void read(double pos, float& a, float& b) const {
    if (!smooth_) {
      a = l_.cubic(pos), b = r_.cubic(pos);
      return;
    }
    const double fl = std::floor(pos);
    const double ph = (pos - fl) * kPhases;
    const int pi = std::min(kPhases - 1, static_cast<int>(ph));
    const float t = static_cast<float>(ph - pi);
    const float* k0 = &sinc_[static_cast<size_t>(pi * kTaps)];
    const float* k1 = k0 + kTaps;
    const int64_t i0 = static_cast<int64_t>(fl) - (kTaps / 2 - 1);
    float sa = 0, sb = 0;
    for (int k = 0; k < kTaps; ++k) {
      const float c = k0[k] + t * (k1[k] - k0[k]);
      sa += l_.get(i0 + k) * c, sb += r_.get(i0 + k) * c;
    }
    a = sa, b = sb;
  }
  double corr(double d1, double d2, int win) const {
    const int64_t b = w_ - 1;
    double s = 0, e1 = 0, e2 = 0;
    for (int i = 0; i < win; i += 2) {
      const double x = m_.get(b - static_cast<int64_t>(d1) - i), y = m_.get(b - static_cast<int64_t>(d2) - i);
      s += x * y, e1 += x * x, e2 += y * y;
    }
    return s / std::sqrt(e1 * e2 + 1e-20);
  }
  Ring l_, r_, m_;
  int64_t w_ = 0;
  double sr_ = 48000, d_ = 0, od_ = 0;
  int fade_ = 0, F_ = 1, rest_ = 64;
  float exact_ = 0;
  bool smooth_ = false;
  std::vector<float> sinc_;
};

// ------------------------------------------------------------------ Studio engine
// Streaming TD-PSOLA: now the shared gl::pitch::PsolaShifter (src/engine/pitch/Psola.h, K-84).
using Studio = gl::pitch::PsolaShifter;

// ------------------------------------------------------------------ controller
struct Settings {
  uint16_t tunePcs = 0xFFF, passPcs = 0;  // effective note states
  bool midiTargets = false, midiOctave = false, anyHeld = false;
  uint16_t heldPcs = 0;
  uint64_t held[2] = {0, 0};  // held MIDI notes 0..127
  bool hold = false;
  double speedMs = 25, humanize = 0, flexSemis = 0, natVib = 0;
  double vibDepthSemis = 0, vibRateHz = 5.5, vibDelayS = 0.25;
  double shiftSemis = 0;  // Transpose + Fine
  double a4 = 440;
  // K-400b
  bool flexSmooth = false;     // Flex as a smooth amount instead of a dead zone
  double detune[12] = {};      // per pitch class, semitones added to the target
  int vibShape = 0;            // 0 sine, 1 triangle, 2 soft square
  double vibOnsetS = 0.15;     // the added vibrato's fade-in
  double vibVariation = 0;     // 0..1 random drift of its rate and depth
  // K-477 H5: Song chords: these tones (a subset of tunePcs) win unless another is preferBias nearer
  uint16_t preferPcs = 0;
  double preferBias = 0;
  bool isHeld(int k) const { return k >= 0 && k < 128 && ((held[k >> 6] >> (k & 63)) & 1); }
};

class Controller {
 public:
  void configure(double sampleRate) {
    sr_ = sampleRate;
    reset();
  }
  void reset() {
    voiced_ = false;
    target_ = -1;
    corr_ = desired_ = mc_ = vib_ = sung_ = vc_ = vt_ = 0;
    age_ = 0;
    quiet_ = 1e9;
    phase_ = 0;
    vibNorm_ = 0;
    rnd_ = 0x2545F491u, driftRate_ = driftDepth_ = 0;
    np_ = 0;
  }
  // A new detector estimate (dt: seconds since the last one). `predictS` (K-400b E1, Live): how far the
  // estimate lags the sound being played now; the moving pitch is carried that far along its slope.
  void update(bool voiced, double hz, double dt, const Settings& s, double predictS = 0) {
    if (!voiced || hz <= 0) {
      voiced_ = false;
      vib_ = vt_ = 0;
      np_ = 0;
      return;
    }
    const double m = 69.0 + 12.0 * std::log2(hz / s.a4);
    double mp = m;
    if (predictS > 0) {
      pm_[2] = pm_[1], pm_[1] = pm_[0], pm_[0] = m;
      np_ = std::min(np_ + 1, 3);
      if (np_ == 3) {
        // the slope of the last three estimates, believed only on a smooth path (no jump, a steady bend)
        const double d1 = pm_[0] - pm_[1], d2 = pm_[1] - pm_[2];
        if (std::fabs(d1) < 0.6 && std::fabs(d2) < 0.6 && std::fabs(d1 - d2) < 0.25) {
          const double slope = 0.5 * (d1 + d2) / std::max(1e-4, dt);
          mp = m + std::clamp(slope * predictS, -0.6, 0.6);
        }
      }
    }
    if (!voiced_) {
      if (quiet_ > 0.06) corr_ = vc_ = 0, target_ = -1;  // a new phrase starts uncorrected
      mc_ = m;
      age_ = 0;
      phase_ = 0;
    }
    voiced_ = true;
    quiet_ = 0;
    sung_ = m;
    mc_ += (m - mc_) * (1.0 - std::exp(-dt * 2.0 * kPi * 3.0));  // the note's centre (vibrato removed)
    vib_ = mp - mc_;  // (E1: on the predicted pitch, in step with the correction)
    // The heard key: time spent on steady notes, per pitch class (forgets over about two minutes).
    {
      const double r = std::round(mc_);
      if (std::fabs(mc_ - r) < 0.35 && r > 0) {
        const double k = std::exp(-dt / 120.0);
        for (double& v : heard_) v *= k;
        heard_[static_cast<int>(r) % 12] += dt;
      }
    }
    if (!(s.hold && target_ >= 0)) choose(m, s);
    if (target_ < 0) {
      desired_ = vt_ = 0;
      return;
    }
    // The correction has two parts that glide at the same speed: the note's centre onto the
    // target (Flex applies to it), and the vibrato around the centre taken out (together they
    // pull the pitch itself onto the note at a fast speed).
    auto flex = [&](double c) {
      if (s.flexSemis <= 0) return c;
      if (s.flexSmooth) return c * smoothstep(std::fabs(c) / (2.0 * s.flexSemis));  // none at the note, all of it at twice Flex
      return std::fabs(c) <= s.flexSemis ? 0.0 : c - std::copysign(s.flexSemis, c);
    };
    const double tgt = target_ + s.detune[target_ % 12];
    desired_ = flex(tgt - mc_);
    vt_ = flex(tgt - mp) - desired_;
  }
  // One sample: the total shift in semitones.
  double tick(const Settings& s) {
    const double dt = 1.0 / sr_;
    if (voiced_) age_ += dt;
    else quiet_ += dt;
    const double ms = s.speedMs + s.humanize * 250.0 * smoothstep((age_ - 0.12) / 0.25);
    const double a = 1.0 - std::exp(-1000.0 / (std::max(0.05, ms) * sr_));
    corr_ += (desired_ - corr_) * a;
    vc_ += (vt_ - vc_) * a;
    double v = 0;
    vibNorm_ = 0;
    if (s.vibDepthSemis > 0 && voiced_) {
      double rate = s.vibRateHz, depth = s.vibDepthSemis;
      if (s.vibVariation > 0) {  // slow random drift (about 0.7 Hz) of the rate and the depth
        rnd_ = rnd_ * 1664525u + 1013904223u;
        const double w = static_cast<double>(rnd_ >> 8) / 8388608.0 - 1.0;
        const double c = 1.0 - std::exp(-2.0 * kPi * 0.7 * dt);
        driftRate_ += (w - driftRate_) * c;
        rnd_ = rnd_ * 1664525u + 1013904223u;
        const double w2 = static_cast<double>(rnd_ >> 8) / 8388608.0 - 1.0;
        driftDepth_ += (w2 - driftDepth_) * c;
        rate *= 1.0 + 0.6 * s.vibVariation * driftRate_;
        depth *= std::max(0.0, 1.0 + 1.5 * s.vibVariation * driftDepth_);
      }
      phase_ += 2.0 * kPi * rate * dt;
      if (phase_ > 2.0 * kPi) phase_ -= 2.0 * kPi;
      double wave = std::sin(phase_);
      if (s.vibShape == 1) wave = (2.0 / kPi) * std::asin(wave);
      else if (s.vibShape == 2) wave = std::tanh(3.0 * wave) / std::tanh(3.0);
      const double env = smoothstep((age_ - s.vibDelayS) / std::max(1e-4, s.vibOnsetS));
      vibNorm_ = env * wave;
      v = depth * env * wave;
    }
    // Natural vibrato: below 0 scales down the vibrato that is left (to none at -100 %), above 0
    // adds the sung vibrato back on top (all of it again at +100 %).
    const double left = vib_ + vc_;
    const double nv = voiced_ ? (s.natVib < 0 ? s.natVib * left : s.natVib * vib_) : 0.0;
    applied_ = corr_ + vc_ + nv + v;
    return std::clamp(applied_ + s.shiftSemis, -24.0, 24.0);
  }
  bool voiced() const { return voiced_; }
  double sung() const { return sung_; }
  int target() const { return target_; }
  double applied() const { return applied_; }  // semitones, without Transpose / Fine
  double vibNorm() const { return vibNorm_; }  // the added vibrato now, -1..1 (its fade-in included)
  const double* heard() const { return heard_; }
  void forgetHeard() {
    for (double& v : heard_) v = 0;
  }

 private:
  void choose(double m, const Settings& s) {
    const int c = static_cast<int>(std::lround(m));
    auto allowed = [&](int k) {
      if (k < 0 || k > 127) return false;
      if (s.midiTargets) return s.midiOctave ? s.isHeld(k) : ((s.heldPcs >> (k % 12)) & 1) != 0;
      return ((s.tunePcs >> (k % 12)) & 1) != 0;
    };
    bool pass = false;
    if (s.midiTargets) pass = !s.anyHeld;
    else pass = ((s.passPcs >> (((c % 12) + 12) % 12)) & 1) != 0 || s.tunePcs == 0;
    if (pass) {
      target_ = -1;
      return;
    }
    int nearest = -1;
    for (int d = 0; d <= 36 && nearest < 0; ++d) {
      const int lo = c - d, hi = c + d;
      const bool al = allowed(lo), ah = allowed(hi);
      if (al && ah) nearest = (m - lo <= hi - m) ? lo : hi;
      else if (al) nearest = lo;
      else if (ah) nearest = hi;
    }
    if (nearest < 0) {
      target_ = -1;
      return;
    }
    if (s.preferPcs && !s.midiTargets && !((s.preferPcs >> (nearest % 12)) & 1)) {  // K-477 H5: a chord tone close enough wins
      int best = -1;
      for (int d = 0; d <= 12 && best < 0; ++d) {
        const int lo = c - d, hi = c + d;
        auto pref = [&](int k) { return allowed(k) && ((s.preferPcs >> (k % 12)) & 1); };
        const bool pl = pref(lo), ph = pref(hi);
        if (pl && ph) best = (m - lo <= hi - m) ? lo : hi;
        else if (pl) best = lo;
        else if (ph) best = hi;
      }
      if (best >= 0 && std::fabs(m - best) <= std::fabs(m - nearest) + s.preferBias) nearest = best;
    }
    if (target_ >= 0 && allowed(target_) && std::fabs(m - target_) <= std::fabs(m - nearest) + 0.15) return;  // hysteresis
    if (nearest != target_) age_ = 0;
    target_ = nearest;
  }
  double sr_ = 48000, corr_ = 0, desired_ = 0, mc_ = 0, vib_ = 0, vc_ = 0, vt_ = 0, sung_ = 0, age_ = 0, quiet_ = 1e9, phase_ = 0, applied_ = 0;
  double vibNorm_ = 0, driftRate_ = 0, driftDepth_ = 0, heard_[12] = {}, pm_[3] = {};
  int np_ = 0;
  uint32_t rnd_ = 0x2545F491u;
  int target_ = -1;
  bool voiced_ = false;
};

// ------------------------------------------------------------------ harmony (K-400b)
// Up to two extra voices from Studio's pitch marks: each its own Studio shifter on the input, at the
// main shift plus its interval (and a slow humanizing drift), so it follows the tuned voice's every
// move; Double is a unison with a small drift and a short delay. Studio only (same latency).
struct HarmonySettings {
  int mode = 0;           // HarmMode
  int iv[2] = {0, 10};    // HarmInterval per voice (10: none)
  double gain = 0.5;      // linear
  double spread = 0.5, humanize = 0.3;
  uint16_t scalePcs = 0xFFF;
  int midiNotes[2] = {-1, -1};  // MIDI chord: the held notes the voices go to (-1: none)
};

// ------------------------------------------------------------------ one instance
struct Frame {
  int engine = 0, voice = 1;
  double tracking = 0.5, throatSemis = 0, mix = 1, outGain = 1;
  bool keepFormants = true;
  // K-400b
  bool on = true;              // false: the input at the same latency (ramped)
  bool correctionOnly = false; // the output minus the input
  double vibLevel = 0, vibFormant = 0;
  HarmonySettings harm;
  bool predict = true;         // E1: Live carries the pitch across the detector's lag (false: as before K-400b)
};

// Semitones from `note` to the harmony interval in the scale (scale steps; chromatic or empty: the
// major interval). The octave is always 12.
inline int harmonyInterval(int note, int interval, uint16_t scalePcs) {
  static const int major[4] = {4, 5, 7, 9};  // 3rd, 4th, 5th, 6th
  if (interval == 4) return 12;
  if (interval == 9) return -12;
  if (interval < 0 || interval > 9) return 0;
  const bool up = interval < 4;
  const int steps = (up ? interval : interval - 5) + 2;  // a 3rd is two scale steps
  int count = 0;
  for (int k = 0; k < 12; ++k) count += (scalePcs >> k) & 1;
  if (count == 0 || count == 12) return up ? major[steps - 2] : -major[steps - 2];
  int d = 0, n = note, taken = 0;
  while (taken < steps && std::abs(d) < 24) {
    d += up ? 1 : -1;
    n = note + d;
    if ((scalePcs >> (((n % 12) + 12) % 12)) & 1) ++taken;
  }
  return d;
}

class Processor {
 public:
  Processor() {
    // K-400b E3, E5: smoother Live splices and Studio voicing changes (deliberate sound changes)
    live_.setSmooth(true);
    studio_.setSmoothVoicing(true);
    for (Studio& h : harm_) h.setSmoothVoicing(true);
    det_.setOctaveCheck(true);  // E2: no octave drop without energy at the lower octave
    det_.setLight(true);        // round 2: the detector at about 60 % of its cost (float FFT, decimated input)
    det_.setHarmonicCheck(true);  // K-466: the frame's harmonics decide the octave (no slips under rough or high notes)
    det_.setCreakGuard(true);     // K-466 round 5: creak and unclear periods hold the note or pass through
    studio_.setReachFit(true);    // round 5: Live HQ's grains on a period longer than they reach add up to one
    studio_.setUnvoicedFormant(true);  // round 5: Throat stays on through a moment the voice is read unvoiced
    // E11 (setSteadySkip) stays off: on the vocal bench it cost 0.4-0.7 ct of accuracy for 0.2 % of CPU
    vibRing_.init(16);
    for (auto& d : dblL_) d.init(13);
    for (auto& d : dblR_) d.init(13);
  }
  void configure(double sampleRate, double fmin, double fmax, int engine) {
    sr_ = sampleRate;
    fmin_ = fmin;
    fmax_ = fmax;
    engine_ = engine;
    det_.configure(sampleRate, fmin, fmax);
    live_.configure(sampleRate, LiveShifter::restDelay(sampleRate, fmin, fmax));
    grainMax_ = 1e9;
    if (engine == 2) {  // Live HQ (E4): the Studio engine on a short fixed latency
      studio_.configureLowLatency(sampleRate, fmin, fmax);
      for (Studio& h : harm_) h.configureLowLatency(sampleRate, fmin, fmax);
      grainMax_ = std::max(16.0, std::floor((Studio::lowLatency(sampleRate, fmin, fmax) - 10) * 0.5));  // (its grains' reach, as Psola.h sets it)
    } else {
      studio_.configure(sampleRate, fmin);
      for (Studio& h : harm_) h.configure(sampleRate, fmin);
    }
    ctl_.configure(sampleRate);
    period_ = synthPeriod_ = sampleRate / 200.0;
    livePeriod_ = pend_ = 0;
    liveRatio_ = 1;
    mixS_ = -1;
    onS_ = 1;
    vibRing_.clear();
    for (int k = 0; k < 2; ++k) dblL_[k].clear(), dblR_[k].clear(), hg_[k] = 0, hOn_[k] = false, drift_[k] = 0;
    w_ = 0;
  }
  bool configured(double sampleRate, double fmin, double fmax, int engine) const {
    return sampleRate == sr_ && fmin == fmin_ && fmax == fmax_ && engine == engine_;
  }
  void process(const Settings& s, const Frame& f, float* L, float* R, int n) {
    det_.setTracking(f.tracking);
    const double gThroat = std::pow(2.0, std::clamp(f.throatSemis, -12.0, 12.0) / 12.0);
    if (mixS_ < 0) mixS_ = f.mix, outS_ = f.outGain, onS_ = f.on ? 1.0 : 0.0;
    const double ka = 1.0 - std::exp(-1.0 / (0.01 * sr_));
    const double kOn = 1.0 - std::exp(-1.0 / (0.006 * sr_));  // ~20 ms to settle
    const int lat = latency();
    const double kLive = 1.0 - std::exp(-1.0 / (0.003 * sr_));
    // Harmony voices: which are wanted (Studio only), and their fixed part of the shift.
    bool want[2] = {false, false};
    if (engine_ != 0 && f.harm.mode != 0)
      for (int k = 0; k < 2; ++k) {
        if (f.harm.mode == 3) want[k] = k == 0 || f.harm.iv[1] != 10;  // double: voice 2 only with a second interval set
        else if (f.harm.mode == 2) want[k] = f.harm.midiNotes[k] >= 0;
        else want[k] = f.harm.iv[k] >= 0 && f.harm.iv[k] < 10;
      }
    for (int k = 0; k < 2; ++k)
      if (want[k] && !hOn_[k] && hg_[k] <= 0) harm_[k].clear(), hWarm_[k] = lat + static_cast<int>(0.01 * sr_);  // starts from silence
    const double kh = 1.0 - std::exp(-1.0 / (0.01 * sr_));
    const double pans[2] = {-f.harm.spread, f.harm.spread};
    for (int i = 0; i < n; ++i) {
      const float xl = L[i], xr = R[i];
      if (det_.push(0.5 * (static_cast<double>(xl) + xr))) {
        // Live plays the input `rest` samples late; the estimate describes the middle of its window
        // (half a window and a period back) and stands for a further half hop: predict across the gap.
        const double predict = engine_ != 1 && f.predict  // Live and Live HQ (Studio has the latency to wait)
                                   ? std::max(0.0, 0.5 * (det_.window() + period_ + det_.hopSeconds() * sr_) - latency()) / sr_
                                   : 0.0;
        ctl_.update(det_.voiced(), det_.hz(), det_.hopSeconds(), s, predict);
        if (det_.voiced()) {
          period_ = synthPeriod_ = det_.period();
          // K-466 round 4: Live HQ's grains reach at most grainMax_ either side of a mark. A longer period
          // (a low note, vocal fry, a rough voice read at its alternation) would leave the pulses between
          // the marks at the grains' edges, a dip every period heard as a soft click. Those marks go on a
          // half or a third of the period where the waveform repeats as well there; else, in vocal fry read
          // by the detector's fry rule (irregular pulses, no pitch to keep), on the smallest whole fraction
          // of it the grains reach. A sung low note keeps its own period (its pitch depends on it). (The note decided is the detector's; only
          // where Live HQ cuts its grains does this apply.)
          // (round 5: the fry fold is gone. With the detector's creak guard the fry is read on its own period, and
          //  the grains' reach fit (Psola.h) keeps a long period whole; the fold flipped the marks between the
          //  period and a fraction of it from frame to frame: m3 fry Live HQ octave 7.9 -> 0.3 %, pitch lost 39 -> 12 %)
          if (synthPeriod_ > grainMax_) {
            for (int q = 2; q <= 3; ++q)
              if (det_.dipAt(period_ / q) < 0.15) {
                synthPeriod_ = period_ / q;
                break;
              }
          }
          // Live splices by a period that only jumps once a second estimate agrees (round 2: a single
          // stray estimate, a formant ringing in vocal fry, made a burst of badly matched splices)
          if (livePeriod_ <= 0 || std::fabs(std::log2(period_ / livePeriod_)) < 0.3) livePeriod_ = period_, pend_ = 0;
          else if (pend_ > 0 && std::fabs(std::log2(period_ / pend_)) < 0.15) livePeriod_ = period_, pend_ = 0;
          else pend_ = period_;
        }
        if (f.harm.mode != 0) updateHarmony(s, f.harm);
      }
      const double semis = ctl_.tick(s);
      const double ratio = std::exp2(semis / 12.0);
      const double vn = ctl_.vibNorm();
      float yl, yr, dl = xl, dr = xr;
      double vibAtOut = vn;
      if (engine_ != 0) {
        double g = f.keepFormants ? gThroat : gThroat * ratio;
        if (f.vibFormant > 0) g *= std::exp2(f.vibFormant * vn * 0.5 / 12.0);
        studio_.process(xl, xr, synthPeriod_, det_.voiced(), ratio, g, 0.5 * (det_.window() + period_), yl, yr, dl, dr);
        if (f.vibLevel > 0) {  // the level follows the vibrato of the samples coming out now
          vibRing_.at(w_) = static_cast<float>(vn);
          vibAtOut = vibRing_.get(w_ - lat);
        }
      } else {
        // Round 2: on unvoiced sound (breath, sibilants) the read head eases to the input's speed, so
        // nothing is spliced there and noise keeps its level; the correction resumes with the voice.
        liveRatio_ = ctl_.voiced() ? ratio : liveRatio_ + (1.0 - liveRatio_) * kLive;  // (eases only towards 1)
        live_.process(xl, xr, liveRatio_, ctl_.voiced() && livePeriod_ > 0 ? livePeriod_ : sr_ / 190.0, yl, yr, !ctl_.voiced());
        live_.dry(dl, dr);
      }
      ++w_;
      if (f.vibLevel > 0) {
        const float gv = static_cast<float>(1.0 + 0.5 * f.vibLevel * vibAtOut);
        yl *= gv, yr *= gv;
      }
      // harmonies (Studio): each its own shifter at the main shift plus its interval
      for (int k = 0; k < 2; ++k) {
        if (!want[k] && hg_[k] <= 0) {
          hOn_[k] = false;
          continue;
        }
        hOn_[k] = true;
        float hl, hr, hdl, hdr;
        if (f.harm.mode == 3) {  // double: a unison drifting a few cents, a little late
          drift(k, f.harm.humanize);
          const double hr0 = std::exp2((semis + drift_[k] * (0.04 + 0.12 * f.harm.humanize)) / 12.0);
          double g = f.keepFormants ? gThroat : gThroat * hr0;
          harm_[k].process(xl, xr, synthPeriod_, det_.voiced(), hr0, g, 0.5 * (det_.window() + period_), hl, hr, hdl, hdr);
          dblL_[k].at(w_) = hl, dblR_[k].at(w_) = hr;
          const double dly = (0.010 + 0.008 * k + 0.012 * f.harm.humanize) * sr_;
          hl = dblL_[k].cubic(static_cast<double>(w_) - dly), hr = dblR_[k].cubic(static_cast<double>(w_) - dly);
        } else {
          drift(k, f.harm.humanize);
          const double hs = semis + hSemis_[k] + drift_[k] * 0.08 * f.harm.humanize;
          const double hr0 = std::exp2(hs / 12.0);
          double g = f.keepFormants ? gThroat : gThroat * hr0;
          harm_[k].process(xl, xr, synthPeriod_, det_.voiced(), hr0, g, 0.5 * (det_.window() + period_), hl, hr, hdl, hdr);
        }
        const bool live = want[k] && hWarm_[k] <= 0;
        if (hWarm_[k] > 0) --hWarm_[k];
        hg_[k] += ((live ? 1.0 : 0.0) - hg_[k]) * kh;
        if (!live && hg_[k] < 1e-4) hg_[k] = 0;
        const double h = 0.5 * (static_cast<double>(hl) + hr) * hg_[k] * f.harm.gain;
        const double a = (pans[k] + 1.0) * 0.25 * kPi;  // equal power
        yl = static_cast<float>(yl + h * std::cos(a) * 1.41421356);
        yr = static_cast<float>(yr + h * std::sin(a) * 1.41421356);
      }
      mixS_ += (f.mix - mixS_) * ka;
      outS_ += (f.outGain - outS_) * ka;
      const double wet = mixS_, dry = 1.0 - mixS_;
      double ol = yl * wet + dl * dry, orr = yr * wet + dr * dry;
      if (f.correctionOnly) ol -= dl, orr -= dr;
      onS_ += ((f.on ? 1.0 : 0.0) - onS_) * kOn;
      if (f.on && onS_ > 0.99999) onS_ = 1.0;
      if (!f.on && onS_ < 1e-5) onS_ = 0.0;
      if (onS_ < 1.0) ol = ol * onS_ + dl * (1.0 - onS_), orr = orr * onS_ + dr * (1.0 - onS_);
      L[i] = static_cast<float>(ol * outS_);
      R[i] = static_cast<float>(orr * outS_);
      lastSemis_ = semis;
    }
  }
  const Controller& controller() const { return ctl_; }
  Controller& controller() { return ctl_; }
  const Detector& detector() const { return det_; }  // (tests: the detector exactly as configured here)
  int latency() const { return engine_ != 0 ? studio_.latency() : live_.rest(); }
  double liveDelay() const { return live_.delay(); }
  double lastShift() const { return lastSemis_; }
  double synthPeriod() const { return synthPeriod_; }  // (tests: the period the shifter is given now)
  void setCreakGuard(bool on) { det_.setCreakGuard(on); }  // (tests: round 5's guard off, as before it)

 private:
  void updateHarmony(const Settings& s, const HarmonySettings& h) {
    const int tgt = ctl_.target() >= 0 ? ctl_.target() : static_cast<int>(std::lround(ctl_.sung()));
    for (int k = 0; k < 2; ++k) {
      if (h.mode == 2) hSemis_[k] = h.midiNotes[k] >= 0 ? h.midiNotes[k] - tgt : 0;
      else if (h.mode == 1 && h.iv[k] >= 0 && h.iv[k] < 10) hSemis_[k] = harmonyInterval(tgt, h.iv[k], h.scalePcs);
    }
    (void)s;
  }
  void drift(int k, double humanize) {
    if (humanize <= 0) {
      drift_[k] = 0;
      return;
    }
    rnd_ = rnd_ * 1664525u + 1013904223u;
    const double w = static_cast<double>(rnd_ >> 8) / 8388608.0 - 1.0;
    drift_[k] += (w - drift_[k]) * (1.0 - std::exp(-2.0 * kPi * 0.5 / sr_));
  }
  Detector det_;
  LiveShifter live_;
  Studio studio_;
  Studio harm_[2];
  Controller ctl_;
  Ring vibRing_, dblL_[2], dblR_[2];
  double livePeriod_ = 0, pend_ = 0, liveRatio_ = 1;
  double sr_ = 0, fmin_ = 0, fmax_ = 0, period_ = 240, synthPeriod_ = 240, grainMax_ = 1e9, mixS_ = -1, outS_ = 1, lastSemis_ = 0, onS_ = 1;
  double hg_[2] = {0, 0}, hSemis_[2] = {0, 0}, drift_[2] = {0, 0};
  bool hOn_[2] = {false, false};
  int hWarm_[2] = {0, 0};
  int64_t w_ = 0;
  uint32_t rnd_ = 0x9E3779B9u;
  int engine_ = 0;
};

}  // namespace gl::packs::autox::core
