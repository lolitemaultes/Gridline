// Gridline - K-541 Furrow: the notch engine (slices 1 to 3: Glide and Shift, layers, comb offset, feedback, kept bands,
// levels) and the detector of the Trigger tab.
//
// A notch is an all-pass section: the signal plus the same signal through the section cancels where the section
// turns it by half a turn. A ladder of sections stands on a log axis, `count` of them between 20 Hz and 20 kHz; it
// goes on below to 2 Hz and above to just under half the sample rate, where each section fades to an exact pass-through.
// The motion slides the ladder; a section that leaves at one end has faded out, so it starts again at the other end
// unheard, and the motion never ends and adds no latency.
//
// Everything that moves is worked out every kTick samples, counted from reset() and not from the block's start, and
// ramped in between: the output does not depend on how the host cuts its blocks.
//
// The sections are normalised lattices (each stage is a rotation, so a moving section cannot gain energy), both
// channels side by side. Fixed arrays only: nothing here allocates after construction.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include "furrow_fx.h"

namespace gl::packs::furrow {

inline constexpr int kMaxLayers = 4;

// Where the ladder's sections stand.
struct LadderShape {
  double count = 8, focus = 900, pinch = 0, sharp = 1.6, spacing = 0, skew = 0;
};

// Places on the axis (0 = 20 Hz, 1 = 20 kHz, evenly in octaves), and the frequency a shape puts there.
struct Axis {
  double lo = 0, hi = 0;  // how far the ladder goes on below 0 and above 1: to 2 Hz and to just under half the rate
  double top = 0, focus = 0, bend = 1, spacing = 0, skew = 0;
  static double log1000() {
    static const double v = std::log(1000.0);
    return v;
  }
  Axis(const LadderShape& s, double fs)
      : lo(std::log(10.0) / log1000()), hi(std::max(0.0, std::log(0.49 * fs / 20000.0) / log1000())), top(0.49 * fs),
        focus(std::clamp(std::log(s.focus / 20.0) / log1000(), 0.0, 1.0)), bend(std::pow(4.0, s.pinch)), spacing(s.spacing), skew(s.skew) {
    if (spacing <= 0 || bend == 1.0 || focus <= 0 || focus >= 1) return;
    // With Spacing, Focus stands elsewhere on the scale: where the mix of both scales reaches it. Newton from above (the
    // mix rises and bends upward, so no step passes the place): the scale in octaves alone, or its even part alone.
    const double hz = std::clamp(s.focus, 20.0, 20000.0);
    focus = std::min(focus, (hz - 20.0) / (19980.0 * std::min(spacing, 1.0)));
    for (int i = 0; i < 24; ++i) {
      const double log = 20.0 * std::exp(focus * log1000());
      const double off = log + spacing * (20.0 + focus * 19980.0 - log) - hz, step = off / ((1 - spacing) * log * log1000() + spacing * 19980.0);
      focus = std::clamp(focus - step, 0.0, 1.0);
      if (std::fabs(step) < 1e-12) break;
    }
  }
  double hz(double q) const {
    double at = q;
    if (q >= 0 && q <= 1 && bend != 1.0) {  // the pinch moves the sections toward the focus, or away from it
      if (q < focus) at = focus - focus * std::pow((focus - q) / focus, bend);
      else if (focus < 1) at = focus + (1 - focus) * std::pow((q - focus) / (1 - focus), bend);
    }
    double f = 20.0 * std::exp(at * log1000());
    if (spacing > 0 && q >= 0 && q <= 1) f += spacing * (20.0 + at * 19980.0 - f);
    return clampSafe(f + skew, 2.0, top);
  }
  double fade(double q) const {  // from nothing at the ladder's ends to 1 on the axis
    return q < 0 ? 0.5 - 0.5 * std::cos(kPi * (q + lo) / lo) : q > 1 ? 0.5 - 0.5 * std::cos(kPi * (1 + hi - q) / hi) : 1.0;
  }
};

// The ladder at one place of the motion: the sections with slots j0 .. j0 + n - 1.
struct Ladder {
  static constexpr int kMax = 60;  // 32 x (1 + 1/3 + the top's extension at 192 kHz) and one more
  int64_t j0 = 0;
  int n = 0;
  double k1[kMax], c1[kMax], k2[kMax], c2[kMax], g[kMax];

  void build(const LadderShape& s, double theta, double fs) {
    n = 0;
    j0 = static_cast<int64_t>(std::ceil(-theta));
    if (s.count <= 0) return;
    const Axis axis(s, fs);
    const double strength = std::min(1.0, s.count);  // fewer than one notch: shallower, none at 0
    const double w = 2 * kPi / fs, halfQ = 0.5 / s.sharp;
    for (int64_t j = j0; n < kMax; ++j, ++n) {
      const double q = (static_cast<double>(j) + theta) / s.count - axis.lo;
      if (q >= 1 + axis.hi) break;
      const double w0 = w * axis.hz(q), sn = std::sin(w0), alpha = sn * halfQ;
      k1[n] = -std::cos(w0);
      c1[n] = sn;
      k2[n] = (1 - alpha) / (1 + alpha);
      c2[n] = 2 * std::sqrt(alpha) / (1 + alpha);
      g[n] = strength * axis.fade(q);
    }
  }
};

// Two chains of all-passes whose outputs stand a quarter turn apart from 20 Hz up to 20 Hz below half the sample rate
// (an elliptic half-band design, worked out for the rate in use: less than 0.7 degrees off at any rate to 192 kHz).
// Turned by an angle they shift every frequency's phase alike. No latency, but the pair itself turns the low end by
// `turns` cycles between 20 Hz and 20 kHz.
struct TurnDesign {
  static constexpr int kN = 10;
  double a[kN] = {}, turns = 0;
  void set(double fs) {
    const double k = std::pow(std::tan((1 - 4 * 20 / fs) * kPi / 4), 2), root = std::sqrt(std::sqrt(1 - k * k)), e = 0.5 * (1 - root) / (1 + root);
    const double q = e + 2 * std::pow(e, 5) + 15 * std::pow(e, 9) + 150 * std::pow(e, 13);
    for (int c = 1; c <= kN; ++c) {
      const double at = c * kPi / (2 * kN + 1);
      double num = 0, den = 0.5;
      for (int i = 0; i < 24; ++i) num += (i & 1 ? -1 : 1) * std::pow(q, i * (i + 1)) * std::sin((2 * i + 1) * at);
      for (int i = 1; i < 24; ++i) den += (i & 1 ? -1 : 1) * std::pow(q, i * i) * std::cos(2 * i * at);
      num *= std::pow(q, 0.25);
      const double w = num * num / (den * den), x = std::sqrt((1 - w * k) * (1 - w / k)) / (1 + w);
      a[c - 1] = (1 - x) / (1 + x);
    }
    turns = (phase(20, fs) - phase(std::min(20000.0, 0.49 * fs), fs)) / (2 * kPi);
  }
  // The straight chain's phase at a frequency (it only ever falls).
  double phase(double f, double fs) const {
    const double w = 4 * kPi * f / fs;  // the sections work on every second sample
    double p = 0;
    for (int i = 0; i < kN; i += 2) p += kPi - w + 2 * std::atan2(-a[i] * std::sin(w), 1 - a[i] * std::cos(w));
    return p;
  }
};

// Auto level: how much louder the notches' output has to be to sound as loud as its input, worked out from the
// sections themselves: the response of the whole ladder at kTones frequencies, evenly in octaves, at kPlaces places of
// the motion. The lift is the mean over the motion, so it stands still while the notches move. It stops where one of
// these frequencies would come out more than 6 dB louder than it came in (between them it can be up to 2 dB more).
class LevelMeter {
 public:
  // The way back of the feedback: its gain, its length in frames, its lowpass (tan of the corner).
  struct Round {
    double gain = 0, frames = 0, damp = 1;
  };
  void reset(double fs, const TurnDesign& turn) {
    fs_ = fs;
    for (int k = 0; k < kTones; ++k) turn_[k] = turn.phase(20 * std::exp((k + 0.5) / kTones * Axis::log1000()), fs);
    for (int k = 0; k < kTones; ++k) tone_[k] = std::tan(kPi * 20 * std::exp((k + 0.5) / kTones * Axis::log1000()) / fs);
  }
  // The lift at this tick. The layers' shares count at once; the sections' places are gone through kPerTick rows a tick
  // while anything `moves` (a few ms for all of them), so that turning a knob costs little.
  double liftDb(const LadderShape& s, double layers, double spread, double shift, const Round& loop, bool moves, bool all) {
    if (moves) stale_ = kRows;
    if (loop.gain != loop_.gain || loop.frames != loop_.frames || loop.damp != loop_.damp) aim(loop);
    if (stale_ > 0 || fresh_) {
      fresh_ = false;
      const Axis axis(s, fs_);
      for (int i = all ? kRows : kPerTick; i > 0 && stale_ > 0; --i, --stale_, next_ = (next_ + 1) % kRows) {
        const int l = next_ % kMaxLayers, place = next_ / kMaxLayers;
        if (l >= layers) {
          if (!all) ++i;  // (no layer there: costs nothing)
          std::fill(re_[next_], re_[next_] + kTones, 1.0), std::fill(im_[next_], im_[next_] + kTones, 0.0);
        } else if (l > 0 && spread == 0) {
          if (!all) ++i;
          std::copy(re_[next_ - l], re_[next_ - l] + kTones, re_[next_]), std::copy(im_[next_ - l], im_[next_ - l] + kTones, im_[next_]);
        } else if (s.count <= 0 && shift <= 0) {
          std::fill(re_[next_], re_[next_] + kTones, 1.0), std::fill(im_[next_], im_[next_] + kTones, 0.0);
        } else {
          chain(axis, s, kPlace[place] + spread * l / std::max(1.0, layers), shift, re_[next_], im_[next_]);
        }
      }
      double power = 0, loudest = 0;
      for (int k = 0; k < kPlaces; ++k) {
        double a[kTones], b[kTones];  // all layers in a row
        std::fill(a, a + kTones, 1.0), std::fill(b, b + kTones, 0.0);
        for (int l = 0; l < kMaxLayers && l < layers; ++l) {
          const double half = 0.5 * std::min(1.0, layers - l);  // (a layer that is coming in has its share)
          const double *re = re_[k * kMaxLayers + l], *im = im_[k * kMaxLayers + l];
          for (int t = 0; t < kTones; ++t) {
            const double r = 1 + half * (re[t] - 1), i = half * im[t], x = a[t] * r - b[t] * i;
            b[t] = a[t] * i + b[t] * r, a[t] = x;
          }
        }
        for (int t = 0; t < kTones; ++t) {
          const double p = a[t] * a[t] + b[t] * b[t];
          loudest = std::max(loudest, p);
          power += loop.gain == 0 ? p : p * ring(a[t] * roundRe_[t] - b[t] * roundIm_[t], p * roundPower_[t], roundBlur_[t]);
        }
      }
      lift_ = std::min(-10 * std::log10(power / (kPlaces * kTones)), 6 - 10 * std::log10(loudest + 1e-9));
    }
    return lift_;
  }

 private:
  static constexpr int kTones = 80, kPlaces = 4, kRows = kPlaces * kMaxLayers, kPerTick = 2;
  // Not evenly spaced: layers spread by a quarter, a third or half a cycle must not stand at each other's places, or all
  // four show the same picture and what is louder between them is never seen.
  static constexpr double kPlace[kPlaces] = {0, 0.1875, 0.390625, 0.578125};
  // What a round of the feedback does to each tone.
  void aim(const Round& loop) {
    loop_ = loop, fresh_ = true;
    for (int t = 0; t < kTones && loop.gain != 0; ++t) {
      const double x = tone_[t] / loop.damp, m = loop.gain / (1 + x * x), turn = 2 * std::atan(tone_[t]) * loop.frames, re = std::cos(turn), im = -std::sin(turn);
      roundRe_[t] = m * (re + x * im), roundIm_[t] = m * (im - x * re), roundPower_[t] = m * loop.gain;
      roundBlur_[t] = 0.93 * std::exp(-0.5 * turn * Axis::log1000() / kTones);  // (0.93: what the notches turn between two tones)
    }
  }
  // The sound going round: |1 / (1 - z)|^2, z one round (its real part and its power), on average over the tone's share
  // of the axis. Over all phases that would be 1 / (1 - |z|^2); what is left of the phase, `blur` tells.
  static double ring(double re, double power, double blur) {
    power = std::min(power, 0.9999);
    const double w = power * blur * blur;
    return (1 - w) / ((1 - power) * (1 - 2 * blur * re + w));
  }
  // All sections of one layer, in a row.
  void chain(const Axis& axis, const LadderShape& s, double place, double shift, double* re, double* im) const {
    std::fill(re, re + kTones, 1.0), std::fill(im, im + kTones, 0.0);
    const double b = 1 / s.sharp, strength = std::min(1.0, s.count);
    const double theta = (place - std::floor(place)) * (1 - shift);
    for (int j = 0; j < Ladder::kMax && s.count > 0; ++j) {
      const double q = (j + theta) / s.count - axis.lo;
      if (q >= 1 + axis.hi) break;
      const double at = std::tan(kPi * axis.hz(q) / fs_), up = 1 / at, share = 2 * b * strength * axis.fade(q);
      for (int t = 0; t < kTones; ++t) {  // 1 + g (A - 1), A the section's turn at this frequency
        const double a = at / tone_[t] - tone_[t] * up, m = share / (a * a + b * b);
        const double r = 1 - m * b, i = -m * a, x = re[t] * r - im[t] * i;
        im[t] = re[t] * i + im[t] * r;
        re[t] = x;
      }
    }
    if (shift <= 0) return;
    for (int t = 0; t < kTones; ++t) {  // turned by the pair
      const double p = turn_[t] + 2 * kPi * place, r = 1 + shift * (std::cos(p) - 1), i = shift * std::sin(p), x = re[t] * r - im[t] * i;
      im[t] = re[t] * i + im[t] * r;
      re[t] = x;
    }
  }
  double fs_ = 48000;
  double tone_[kTones] = {}, turn_[kTones] = {};
  double re_[kRows][kTones] = {}, im_[kRows][kTones] = {};  // each layer's response at each place
  int next_ = 0, stale_ = 0;
  double lift_ = 0;
  Round loop_;
  bool fresh_ = false;
  double roundRe_[kTones] = {}, roundIm_[kTones] = {}, roundPower_[kTones] = {}, roundBlur_[kTones] = {};
};

// One layer's sections, both channels. A section keeps its place in the chain while it slides.
class Sections {
 public:
  static constexpr int kPool = 64;
  void reset() {
    for (Section& s : pool_) s = Section();
  }
  // The next tick's targets; `lane` 0 or 1. `now`: no ramp (the first tick).
  void aim(int lane, const Ladder& l, bool now) {
    std::array<int, kPool> want;
    want.fill(-1);
    for (int i = 0; i < l.n; ++i) want[static_cast<size_t>((l.j0 + i) & (kPool - 1))] = i;
    for (int p = 0; p < kPool; ++p) {
      Section& s = pool_[static_cast<size_t>(p)];
      const int i = want[static_cast<size_t>(p)];
      if (i < 0 && !s.on[lane]) continue;  // (empty: it left with no ramp)
      const bool stays = i >= 0 && (!s.on[lane] || s.slot[lane] == l.j0 + i);
      double t[kValues];
      if (stays) {
        t[K1] = l.k1[i], t[C1] = l.c1[i], t[K2] = l.k2[i], t[C2] = l.c2[i], t[G] = l.g[i];
        if (!s.on[lane]) {  // comes in: silent, with an empty memory
          s.on[lane] = true;
          s.slot[lane] = l.j0 + i;
          s.s1[lane] = s.s2[lane] = 0;
          for (int v = 0; v < G; ++v) s.to[v][lane] = t[v];
          s.to[G][lane] = now ? t[G] : 0;
        }
      } else {  // leaves: fades where it stands, then waits
        for (int v = 0; v < G; ++v) t[v] = s.to[v][lane];
        t[G] = 0;
        if (s.on[lane] && s.to[G][lane] == 0) s.on[lane] = false;
      }
      for (int v = 0; v < kValues; ++v) {
        s.at[v][lane] = s.to[v][lane];
        s.inc[v][lane] = (t[v] - s.to[v][lane]) / kTick;
        s.to[v][lane] = t[v];
      }
    }
  }
  // The slots' numbers move with the motion's when it is wound back (a multiple of kPool).
  void renumber(int64_t by) {
    for (Section& s : pool_) s.slot[0] += by, s.slot[1] += by;
  }
  // m frames through every section in turn. Several at a time: each waits for its own last frame, and the next one works
  // meanwhile (the same numbers either way).
  void run(double (*x)[2], int m) {
    Section* on[kPool];
    int n = 0;
    bool ramps = false;
    for (Section& s : pool_) {
      if (!s.on[0] && !s.on[1]) continue;
      on[n++] = &s;
      for (int v = 0; v < kValues && !ramps; ++v) ramps = s.inc[v][0] != 0 || s.inc[v][1] != 0;
    }
    ramps ? row<true>(on, n, x, m) : row<false>(on, n, x, m);
  }
  bool silent() const {
    for (const Section& s : pool_)
      for (int c = 0; c < 2; ++c)
        if (s.on[c] && std::max(std::fabs(s.s1[c]), std::fabs(s.s2[c])) > kNothing) return false;
    return true;
  }
  void hush() {
    for (Section& s : pool_) s.s1[0] = s.s1[1] = s.s2[0] = s.s2[1] = 0;
  }
  // As run() over m frames of silence: only the ramps go on.
  void pass(int m) {
    for (Section& s : pool_)
      if (s.on[0] || s.on[1])
        for (int i = 0; i < m; ++i)
          for (int v = 0; v < kValues; ++v) s.at[v][0] += s.inc[v][0], s.at[v][1] += s.inc[v][1];
  }

 private:
  enum { K1, C1, K2, C2, G, kValues };
  struct Section {
    double s1[2] = {0, 0}, s2[2] = {0, 0};
    double at[kValues][2] = {}, inc[kValues][2] = {}, to[kValues][2] = {};
    int64_t slot[2] = {0, 0};
    bool on[2] = {false, false};
  };
  template <bool Ramps>
  static void row(Section* const* on, int n, double (*x)[2], int m) {
    int i = 0;
    for (; i + 3 <= n; i += 3) pass<3, Ramps>(on + i, x, m);
    if (i + 2 <= n) pass<2, Ramps>(on + i, x, m), i += 2;
    if (i < n) pass<1, Ramps>(on + i, x, m);
  }
  template <int N, bool Ramps>
  static void pass(Section* const* on, double (*x)[2], int m) {
    Both s1[N], s2[N], at[N][kValues], inc[N][kValues];
    for (int k = 0; k < N; ++k) {
      s1[k] = Both::of(on[k]->s1), s2[k] = Both::of(on[k]->s2);
      for (int v = 0; v < kValues; ++v) at[k][v] = Both::of(on[k]->at[v]), inc[k][v] = Both::of(on[k]->inc[v]);
    }
    for (int i = 0; i < m; ++i) {
      Both in = Both::of(x[i]);
      for (int k = 0; k < N; ++k) {
        if constexpr (Ramps)
          for (int v = 0; v < kValues; ++v) at[k][v] = at[k][v] + inc[k][v];
        const Both k1 = at[k][K1], c1 = at[k][C1], k2 = at[k][K2], c2 = at[k][C2], g = at[k][G];
        const Both f1 = c2 * in - k2 * s2[k], out = k2 * in + c2 * s2[k], f0 = c1 * f1 - k1 * s1[k];
        s2[k] = k1 * f1 + c1 * s1[k];
        s1[k] = f0;
        in = in + g * (out - in);
      }
      in.to(x[i]);
    }
    for (int k = 0; k < N; ++k) {
      s1[k].to(on[k]->s1), s2[k].to(on[k]->s2);
      for (int v = 0; v < kValues; ++v) at[k][v].to(on[k]->at[v]);
    }
  }
  std::array<Section, kPool> pool_;
};

// A short delay read between its samples (0 = the sample just written).
class ShortDelay {
 public:
  static constexpr int kSize = 2048;  // 10 ms at 192 kHz and the reader's margin
  void reset() {
    for (auto& f : buf_) f[0] = f[1] = 0;
    at_ = 0;
  }
  void write(double l, double r) {
    at_ = (at_ + 1) & (kSize - 1);
    buf_[static_cast<size_t>(at_)][0] = l, buf_[static_cast<size_t>(at_)][1] = r;
  }
  double read(double d, int c) const {
    if (d <= 0) return tap(0, c);
    d = std::min(d, static_cast<double>(kSize - 4));
    const int i = static_cast<int>(d);
    const double t = d - i;
    if (t == 0) return tap(i, c);
    if (i == 0) return tap(0, c) * (1 - t) * (2 - t) * 0.5 + tap(1, c) * t * (2 - t) + tap(2, c) * t * (t - 1) * 0.5;  // (no sample after the last)
    const double a = tap(i - 1, c), b = tap(i, c), e = tap(i + 1, c), f = tap(i + 2, c);
    return b + 0.5 * t * (e - a + t * (2 * a - 5 * b + 4 * e - f + t * (3 * (b - e) + f - a)));
  }

 private:
  double tap(int back, int c) const { return buf_[static_cast<size_t>((at_ - back) & (kSize - 1))][c]; }
  std::array<double[2], kSize> buf_{};
  int at_ = 0;
};

// The part of the sound Auto level lifts, 12 dB/oct at both ends: from the ladder's lower end up to about 26 kHz (20 kHz
// at a sample rate of 48 kHz). Below it there is an offset or a rumble no notch takes away; above it the ladder fades out
// and leaves most of the sound alone, which a lift would only make louder.
class LiftBand {
 public:
  void reset(double fs) {
    low_.aim(16 / fs), high_.aim(std::min(26000 / fs, 0.417));
  }
  double run(double x, int c) {
    double band = 0;
    const double rumble = low_.low(x, c, band), above = x - kRoot2 * band - rumble;
    return high_.low(above, c, band);
  }
  double loudest() const { return std::max(low_.loudest(), high_.loudest()); }
  void hush() { low_.hush(), high_.hush(); }

 private:
  static constexpr double kRoot2 = 1.4142135623730951;
  struct Corner {
    double g = 0, a1 = 1, s[2][2] = {};
    void aim(double turns) { *this = Corner(), g = std::tan(kPi * turns), a1 = 1 / (1 + g * (g + kRoot2)); }
    double low(double x, int c, double& band) {
      const double v3 = x - s[c][1], v1 = a1 * (s[c][0] + g * v3), v2 = s[c][1] + g * v1;
      s[c][0] = 2 * v1 - s[c][0], s[c][1] = 2 * v2 - s[c][1];
      band = v1;
      return v2;
    }
    double loudest() const { return std::max({std::fabs(s[0][0]), std::fabs(s[0][1]), std::fabs(s[1][0]), std::fabs(s[1][1])}); }
    void hush() { s[0][0] = s[0][1] = s[1][0] = s[1][1] = 0; }
  };
  Corner low_, high_;
};

// The pair at work, one channel.
class TurnPair {
 public:
  void reset() { *this = TurnPair(); }
  void run(const TurnDesign& d, double x, double& straight, double& quarter) {
    double u = x, v = x;
    for (int i = 0; i < TurnDesign::kN; i += 2) u = pass(d.a[i], u, s_[i]), v = pass(d.a[i + 1], v, s_[i + 1]);
    straight = u, quarter = late_, late_ = v;
  }
  double loudest() const {
    double most = std::fabs(late_);
    for (const auto& s : s_) most = std::max({most, std::fabs(s[0]), std::fabs(s[1])});
    return most;
  }

 private:
  static double pass(double a, double x, double (&s)[2]) {  // (a - z^-2) / (1 - a z^-2)
    const double y = a * x + s[1];
    s[1] = s[0];
    s[0] = a * y - x;
    return y;
  }
  double s_[TurnDesign::kN][2] = {}, late_ = 0;
};

// The way back of the feedback: up to a quarter of a second, a lowpass, a DC filter and a soft limit. Nothing in it is
// louder than what goes in, and neither is a layer (half the sound, half the sound through all-passes): with a gain under
// 1 the loop always dies away, soft limit or not.
class LoopBack {
 public:
  static constexpr int kSize = 1 << 16;  // 250 ms at 192 kHz and the reader's margin
  static constexpr double kLongest = 48100, kShortest = 2;
  LoopBack() : buf_(2 * static_cast<size_t>(kSize)) {}
  void reset(double fs) {
    const double g = std::tan(kPi * 5 / fs);
    dcCoef_ = g / (1 + g);
    written_ = 0;  // (what is still in the memory is not read again: no long clearing on the audio thread)
    for (int c = 0; c < 2; ++c) damp_[c] = dc_[c] = 0;
    before_ = after_ = slowBefore_ = slowAfter_ = 0, left_ = 1;
  }
  double loudest() const { return std::max({std::fabs(damp_[0]), std::fabs(damp_[1]), std::fabs(dc_[0]), std::fabs(dc_[1])}); }
  void hush() { written_ = 0, damp_[0] = damp_[1] = dc_[0] = dc_[1] = 0; }
  void write(double l, double r) {
    at_ = (at_ + 1) & (kSize - 1);
    buf_[2 * static_cast<size_t>(at_)] = static_cast<float>(l), buf_[2 * static_cast<size_t>(at_) + 1] = static_cast<float>(r);
    if (written_ < kSize) ++written_;
  }
  // The sound `d` frames before the one that comes `ahead` frames after the next to be written (d >= ahead + 2).
  double read(double d, int ahead, int c) const {
    const int whole = static_cast<int>(d), i = whole - 1 - ahead;
    const double t = d - whole, a = tap(i - 1, c), b = tap(i, c), e = tap(i + 1, c), f = tap(i + 2, c);
    return b + 0.5 * t * (e - a + t * (2 * a - 5 * b + 4 * e - f + t * (3 * (b - e) + f - a)));
  }
  // `damp` the lowpass's step, `dc` and `clip` 0..1: how much of the DC filter and of the soft limit at `ceiling`.
  double shape(double x, int c, double damp, double dc, double clip, double ceiling) {
    const double v = (x - damp_[c]) * damp, low = v + damp_[c];
    damp_[c] = low + v;
    const double u = (low - dc_[c]) * dcCoef_, slow = u + dc_[c];
    dc_[c] = slow + u;
    double y = low - dc * slow;
    before_ += y * y;
    // Rounded at the plain rate. At the hardest setting (97 %, the ceiling at -24 dB, a loud 5 kHz tone) false tones
    // reach -38 dB; as it opens they are at -124 dB. A smoother curve gained nothing. Oversampling would help, but its
    // filters delay the loop: every echo would come later, and the shortest times (from 0.1 ms) could not be had.
    if (clip > 0) y += clip * (ceiling * std::tanh(y / ceiling) - y);
    after_ += y * y;
    return std::clamp(y, -16.0, 16.0);  // (24 dB above full scale: only a sound that came in louder than that meets it)
  }

  // What the soft limit leaves of the loop's gain, over the last tenth of a second: Auto level counts with that. Once a tick.
  double left(double fs) {
    const double k = std::exp(-kTick / (0.1 * fs));
    slowBefore_ = k * slowBefore_ + before_, slowAfter_ = k * slowAfter_ + after_;
    before_ = after_ = 0;
    const double now = slowBefore_ > 1e-9 ? std::sqrt(slowAfter_ / slowBefore_) : 1;
    if (std::fabs(now - left_) > 0.1 * (1.001 - std::min(now, left_)) || (now == 1 && left_ != 1)) left_ = now;  // (small changes are not worth working the level out again)
    return left_;
  }

 private:
  double tap(int back, int c) const { return back < written_ ? static_cast<double>(buf_[2 * static_cast<size_t>((at_ - back) & (kSize - 1)) + static_cast<size_t>(c)]) : 0; }
  std::vector<float> buf_;
  int at_ = 0, written_ = 0;
  double damp_[2] = {}, dc_[2] = {}, dcCoef_ = 0;
  double before_ = 0, after_ = 0, slowBefore_ = 0, slowAfter_ = 0, left_ = 1;
};

// Finds the hits in a sound: a fast envelope that stands well above a slow one. A hit counts once: the next can only come
// after the hold time, and after the fast envelope has been back.
class Detector {
 public:
  void reset() { fast_ = slow_ = 0, wait_ = 0, armed_ = true; }
  void aim(double fs, double sens, double attackMs, double releaseMs, double holdMs) {
    auto coef = [&](double ms) { return 1 - std::exp(-1 / (fs * 0.001 * ms)); };
    up_ = coef(attackMs), down_ = coef(5), slowUp_ = coef(30), slowDown_ = coef(releaseMs);
    ratio_ = std::pow(10.0, (18 - 15 * sens) / 20);
    hold_ = static_cast<int>(holdMs * 0.001 * fs);
  }
  bool run(double level) {
    fast_ += (level - fast_) * (level > fast_ ? up_ : down_);
    slow_ += (level - slow_) * (level > slow_ ? slowUp_ : slowDown_);
    if (wait_ > 0) --wait_;
    const bool over = fast_ > kFloor && fast_ > slow_ * ratio_;
    if (!over && fast_ <= std::max(kFloor, slow_ * (1 + 0.5 * (ratio_ - 1)))) armed_ = true;
    if (!over || !armed_ || wait_ > 0) return false;
    armed_ = false;
    wait_ = hold_;
    return true;
  }
  double fast() const { return fast_; }
  double slow() const { return slow_; }

  static constexpr double kFloor = 0.001;  // -60 dB: quieter is noise, not a hit

 private:
  double fast_ = 0, slow_ = 0, up_ = 0, down_ = 0, slowUp_ = 0, slowDown_ = 0, ratio_ = 2;
  int hold_ = 0, wait_ = 0;
  bool armed_ = true;
};

// What the engine is asked for at a tick (plain values, already within their ranges).
struct Settings {
  LadderShape shape;
  bool shift = false;         // the notches move evenly in Hz, not in octaves
  double rate = -0.25;        // cycles per second
  double phase = 0;           // cycles
  double stereo = 0;          // cycles the right side is ahead
  int layers = 1;
  double spread = 0;
  double offsetMs = 0;
  double loop = 0;            // the feedback's gain, -0.995..0.995; 0 = off
  double loopMs = 6, loopDamp = 0.2, ceilingDb = -3;
  bool loopClip = true, loopDc = true;
  bool lowOn = false, highOn = false, steep = false;  // (steep: 24 dB/oct, else 12)
  double lowFreq = 120, highFreq = 8000;
  double wetDb = 0, mix = 1, outDb = 0;
  bool autoLevel = true;
  bool scope = false;  // the kept bands skip the effects too
  FxSettings fx;
  uint32_t quick = 0;  // Quick bits: values an LFO moves; they have their glide behind them
};
enum Quick : uint32_t {
  kQuickCount = 1u << 0, kQuickFocus = 1u << 1, kQuickPinch = 1u << 2, kQuickSharp = 1u << 3, kQuickSpacing = 1u << 4, kQuickSkew = 1u << 5,
  kQuickRate = 1u << 6, kQuickPhase = 1u << 7, kQuickStereo = 1u << 8, kQuickSpread = 1u << 9, kQuickOffset = 1u << 10, kQuickLowFreq = 1u << 11,
  kQuickHighFreq = 1u << 12, kQuickWet = 1u << 13, kQuickMix = 1u << 14, kQuickOut = 1u << 15, kQuickLoop = 1u << 16, kQuickLoopTime = 1u << 17,
  kQuickLoopDamp = 1u << 18,
};

// What the editor's pictures need to work out where the notches are (NotchView in furrow_view.h).
struct Live {
  LadderShape shape;                 // the ladder, moved by the LFOs (Shift: as many sections fewer as its pair brings)
  double place = 0, turn = 0;        // cycles: the ladder's place, and the turn of the sound in Shift
  double shift = 0;                  // 0 Glide .. 1 Shift
  double layers = 1, spread = 0;
  double fs = 0;                     // 0: has not run yet
  double spanDb[3] = {-120, -120, -120}, spanGain[3] = {};  // Span's bands: how loud they come in, and what it does (dB)
  double lfoAt[4] = {-1, -1, -1, -1}, lfoOut[4] = {};       // the LFOs: the place in the cycle (0 .. 1; -1: moves nothing), the value there
  double key = -1;                                          // the last note
};

class Engine {
 public:
  void reset(double fs) {
    fs_ = fs;
    for (auto& l : layers_) l.reset();
    level_ = LevelMeter();
    turn_.set(fs);
    for (auto& l : pairs_) l[0].reset(), l[1].reset();
    level_.reset(fs, turn_);
    held_ = 0;
    lifts_.reset(fs);
    lifted_.jump(0);
    delay_.reset();
    loop_.reset(fs);
    fix_ = 0;
    lowEdge_.reset(), highEdge_.reset();
    fx_.reset();
    quiet_ = 0, skipped_ = 0, asleep_ = false;
    pos_ = 0;
    first_ = true;
    theta_ = 0;
  }
  // The frames until the next tick; tick() is due when it is kTick.
  int left() const { return kTick - pos_; }
  bool due() const { return pos_ == 0; }
  double theta() const { return theta_; }
  double lift() const { return lift_; }  // Auto level, dB
  const Live& live() const { return live_; }  // as of the last tick
  bool asleep() const { return asleep_; }     // silence came in until nothing was left: the notches wait for the next sound

  // `song`: the place of the motion the song asks for (cycles), when `follow`. `restart`: the motion starts over, within a
  // few ms and the short way round.
  void tick(const Settings& s, bool follow, double song, bool restart = false) {
    auto coef = [&](double ms) { return 1 - std::exp(-kTick / (fs_ * 0.001 * ms)); };
    const double c10 = coef(10), c15 = coef(15), c20 = coef(20), c30 = coef(30), c40 = coef(40), c50 = coef(50);
    auto to = [&](Glider& g, double v, double c, double eps, uint32_t quick = 0) { first_ ? g.jump(v) : g.step(v, s.quick & quick ? 1 : c, eps); };
    to(count_, s.shape.count, c40, 1e-5, kQuickCount);
    to(focus_, std::log(s.shape.focus), c30, 1e-6, kQuickFocus);
    to(pinch_, s.shape.pinch, c30, 1e-6, kQuickPinch);
    to(sharp_, std::log(s.shape.sharp), c30, 1e-6, kQuickSharp);
    to(spacing_, s.shape.spacing, c30, 1e-6, kQuickSpacing);
    to(skew_, s.shape.skew, c30, 1e-4, kQuickSkew);
    to(rate_, s.rate, c30, 1e-7, kQuickRate);
    to(phase_, s.phase, c20, 1e-7, kQuickPhase);
    to(stereo_, s.stereo, c20, 1e-7, kQuickStereo);
    to(depth_, s.layers, c30, 1e-4);
    to(spread_, s.spread, c30, 1e-6, kQuickSpread);
    to(offset_, s.offsetMs * 0.001 * fs_, c50, 1e-4, kQuickOffset);
    to(lowOn_, s.lowOn ? 1 : 0, c10, 1e-5);
    to(highOn_, s.highOn ? 1 : 0, c10, 1e-5);
    to(steep_, s.steep ? 1 : 0, c15, 1e-5);
    to(lowFreq_, std::log(s.lowFreq), c30, 1e-6, kQuickLowFreq);
    to(highFreq_, std::log(s.highFreq), c30, 1e-6, kQuickHighFreq);
    // With both bands kept, the notches have what lies between the edges. It fades out over the last third of an octave
    // before the edges meet: edges that meet or cross leave nothing, and the sound passes as it came in.
    const double gap = std::clamp(3 * std::log2(s.highFreq / s.lowFreq), 0.0, 1.0);
    to(shut_, s.lowOn && s.highOn ? 1 - gap * gap * (3 - 2 * gap) : 0, c10, 1e-6);
    to(wetDb_, s.wetDb, c20, 1e-4, kQuickWet);
    to(mix_, s.mix, c20, 1e-6, kQuickMix);
    to(outDb_, s.outDb, c20, 1e-4, kQuickOut);
    to(auto_, s.autoLevel ? 1 : 0, c30, 1e-5);

    theta_ += rate_.to * kTick / fs_;
    if (follow && (rate_.still() || (s.quick & kQuickRate))) {  // to the song's place the short way round, within a few ms
      double e = song - theta_;
      e -= std::round(e);
      theta_ += first_ ? e : e * coef(5);
    }
    if (restart) fix_ = theta_ - std::round(theta_);
    if (fix_ != 0) {
      const double d = std::fabs(fix_) < 1e-7 ? fix_ : fix_ * coef(5);
      theta_ -= d, fix_ -= d;
    }
    if (std::fabs(theta_) > 256) {  // (a whole number of cycles: the same place)
      const double by = std::trunc(theta_);
      theta_ -= by;
      for (auto& l : angle_)
        for (Glider& g : l) g.from -= 2 * kPi * by, g.to -= 2 * kPi * by;
    }

    // The feedback. A wet level above 0 dB counts after the loop, one below it in the loop too.
    const double corner = std::tan(kPi * std::min(20000 * std::pow(0.025, s.loopDamp), 0.49 * fs_) / fs_);
    to(loopGain_, s.loop * std::min(1.0, std::pow(10.0, s.wetDb / 20)), c15, 1e-6, kQuickLoop);
    to(loopTime_, std::log(std::clamp(s.loopMs * 0.001 * fs_, LoopBack::kShortest, LoopBack::kLongest)), c50, 1e-6, kQuickLoopTime);
    const double frames = std::clamp(std::exp(loopTime_.to), LoopBack::kShortest, LoopBack::kLongest);
    first_ ? loopFrames_.jump(frames) : loopFrames_.step(frames, 1, 0);
    to(loopDamp_, corner / (1 + corner), c30, 1e-6, kQuickLoopDamp);
    to(loopClip_, s.loopClip ? 1 : 0, c15, 1e-5);
    to(loopDc_, s.loopDc || s.shift ? 1 : 0, c15, 1e-5);  // (Shift's pair is no quarter turn apart at 0 Hz: an offset could grow)
    to(ceiling_, std::pow(10.0, s.ceilingDb / 20), c20, 1e-6);

    // Shift: the ladder goes to its first place and stands; every layer's sound is turned by the motion instead. The
    // pair that turns it brings `turns` notches of its own, so the ladder has that many fewer.
    to(shift_, s.shift ? 1 : 0, c20, 1e-5);
    const double shift = shift_.to, share = std::min(1.0, count_.to);  // (fewer than one notch: shallower)
    turnShare_.step(shift * share, 1, 0);
    if (first_) turnShare_.jump(shift * share);
    const LadderShape shape{std::max(0.0, count_.to - shift * std::min(count_.to, turn_.turns)), std::exp(focus_.to), pinch_.to, std::exp(sharp_.to), spacing_.to, skew_.to};
    const bool still = count_.still() && focus_.still() && pinch_.still() && sharp_.still() && spacing_.still() && skew_.still() && depth_.still() && spread_.still() && shift_.still();
    const double lift = level_.liftDb(shape, depth_.to, spread_.to, turnShare_.to, {loopGain_.to * loop_.left(fs_), loopFrames_.to, loopDamp_.to / (1 - loopDamp_.to)}, first_ || !still, first_);
    lift_ = first_ || lift < lift_ + 1e-4 ? lift : lift_ + (lift - lift_) * c50;  // down at once, up gently
    if (first_) held_ = s.shift ? 0 : theta_;
    else if (s.shift) held_ -= (held_ - std::round(held_)) * c20;  // to the nearest whole cycle: the same ladder
    else held_ += rate_.to * kTick / fs_, held_ += (theta_ - held_ - std::round(theta_ - held_)) * (shift > 0 ? c20 : 1);
    if (std::fabs(held_) > 4 * Sections::kPool) {
      const auto by = static_cast<int64_t>(held_ / Sections::kPool) * Sections::kPool;
      held_ -= static_cast<double>(by);
      for (auto& l : layers_) l.renumber(by);
      for (Stand& k : past_) k.move(-static_cast<double>(by));
    }
    const double base = held_ + phase_.to * (1 - shift);
    past_[2] = past_[1], past_[1] = past_[0], past_[0].shape = shape;
    live_ = {shape, base, theta_ + phase_.to, turnShare_.to, depth_.to, spread_.to, fs_, {}, {}, {-1, -1, -1, -1}, {}, -1};
    for (int b = 0; b < 3; ++b) fx_.spanSeen(b, live_.spanDb[b], live_.spanGain[b]);
    double built = 0;
    bool have = false;
    for (int n = 0; n < kMaxLayers; ++n) {
      const bool runs = n == 0 || depth_.to > n || depth_.from > n;
      if (!runs) {
        if (running_[n]) layers_[n].reset(), pairs_[n][0].reset(), pairs_[n][1].reset();
        running_[n] = false, ran_[n] = 0;
        continue;
      }
      const bool fresh = first_ || !running_[n];  // (a layer that comes in is at 0 of its share)
      running_[n] = true, ran_[n] = fresh ? 1 : std::min(ran_[n] + 1, 3);
      for (int c = 0; c < 2; ++c) {
        const double ahead = spread_.to * n / std::max(1.0, depth_.to) + (c ? stereo_.to : 0), at = base + ahead * (1 - shift);
        const double turn = 2 * kPi * (theta_ + phase_.to + ahead);
        const bool starts = fresh || (turnShare_.from == 0 && turnShare_.to > 0);
        if (starts) pairs_[n][c].reset();
        starts ? angle_[n][c].jump(turn) : angle_[n][c].step(turn, 1, 0);
        if (!asleep_ && (turnShare_.from != 0 || turnShare_.to != 0)) osc_[n][c].set(angle_[n][c].from, (angle_[n][c].to - angle_[n][c].from) / kTick);
        // (nothing has moved for two ticks: the sections stand where they should, and no ramp is left)
        stood_[n][c] = still && !fresh && at == stands_[n][c] ? std::min(stood_[n][c] + 1, 3) : 0;
        stands_[n][c] = past_[0].at[n][c] = at;
        if (stood_[n][c] > 2 || asleep_) continue;
        if (!have || at != built) ladder_.build(shape, at, fs_), built = at, have = true;
        layers_[n].aim(c, ladder_, fresh);
      }
    }
    lowEdge_.aim(std::exp(lowFreq_.to), 1, fs_, first_);
    highEdge_.aim(std::exp(highFreq_.to), -1, fs_, first_);
    const double gain = std::pow(10.0, auto_.to * lift_ / 20), wet = std::pow(10.0, wetDb_.to / 20), out = std::pow(10.0, outDb_.to / 20);
    first_ ? wet_.jump(wet) : wet_.step(wet, 1, 0);
    lifted_.to == 0 ? lifted_.jump(gain) : lifted_.step(gain, 1, 0);
    first_ ? out_.jump(out) : out_.step(out, 1, 0);
    to(scope_, s.scope ? 1 : 0, c15, 1e-5);
    fx_.tick(s.fx, fs_, first_);
    first_ = false;
    skipped_ = 0;
    if (!asleep_ && quiet_ > 0.26 * fs_ && nothingLeft()) {  // (longer than either delay line reaches back)
      for (auto& l : layers_) l.hush();
      for (auto& l : pairs_) l[0].reset(), l[1].reset();
      delay_.reset(), loop_.hush(), lowEdge_.hush(), highEdge_.hush(), lifts_.hush();
      asleep_ = true;
    }
  }

  // m <= left() frames, in place.
  void run(float* L, float* R, int m) {
    while (m > 0) {  // (no more at a time than the feedback has ready)
      const int k = loops() ? std::min(m, static_cast<int>(std::min(loopFrames_.from, loopFrames_.to)) - 1) : m;
      part(L, R, k);
      L += k, R += k, m -= k;
    }
  }

 private:
  bool nothingLeft() const {
    if (std::max({lowEdge_.loudest(), highEdge_.loudest(), lifts_.loudest(), loop_.loudest()}) > kNothing) return false;
    for (int n = 0; n < kMaxLayers; ++n)
      if (running_[n] && (!layers_[n].silent() || std::max(pairs_[n][0].loudest(), pairs_[n][1].loudest()) > kNothing)) return false;
    return true;
  }
  // Silence while asleep: only the effects still work. The first sound finds everything where it would have been.
  bool sleeps(float* L, float* R, int m) {
    if (!asleep_) return false;
    if (std::all_of(L, L + m, [](float v) { return v == 0; }) && std::all_of(R, R + m, [](float v) { return v == 0; })) {
      if (fx_.active()) {
        double y[kTick][2] = {};
        fx_.run(y, m, pos_);
        for (int i = 0; i < m; ++i) L[i] = static_cast<float>(out_.at(pos_ + i) * y[i][0]), R[i] = static_cast<float>(out_.at(pos_ + i) * y[i][1]);
      }
      skipped_ += m;
      pos_ = (pos_ + m) % kTick;
      return true;
    }
    for (int n = 0; n < kMaxLayers; ++n) {  // the sections as the last three ticks left them, and the frames since
      if (!running_[n]) continue;
      layers_[n].reset();
      for (int k = ran_[n] - 1; k >= 0; --k)
        for (int c = 0; c < 2; ++c) {
          const Stand& at = past_[static_cast<size_t>(k)];
          if (c == 0 || at.at[n][1] != at.at[n][0]) ladder_.build(at.shape, at.at[n][c], fs_);
          layers_[n].aim(c, ladder_, k == ran_[n] - 1);
        }
      layers_[n].pass(skipped_);
      if (turnShare_.from == 0 && turnShare_.to == 0) continue;
      for (int c = 0; c < 2; ++c) {
        osc_[n][c].set(angle_[n][c].from, (angle_[n][c].to - angle_[n][c].from) / kTick);
        for (int i = 0; i < skipped_; ++i) osc_[n][c].next();
      }
    }
    asleep_ = false, quiet_ = 0;
    return false;
  }
  bool loops() const { return loopGain_.from != 0 || loopGain_.to != 0; }
  void part(float* L, float* R, int m) {
    if (sleeps(L, R, m)) return;
    double low[kTick][2], high[kTick][2], mid[kTick][2], dry[kTick][2], y[kTick][2], w[kTick][2];
    const bool loops = this->loops();
    for (int i = 0; i < m; ++i) {
      const int p = pos_ + i;
      const double in[2] = {static_cast<double>(L[i]), static_cast<double>(R[i])};
      const double steep = steep_.at(p), lo = lowOn_.at(p), hi = highOn_.at(p), off = offset_.at(p), shut = shut_.at(p);
      const Both x0 = Both::of(in), lows = Both::all(lo), highs = Both::all(hi);
      Both l, m1, m2, h;
      lowEdge_.split(x0, p, steep, l, m1);
      const Both kept = lows * l, rest = x0 + lows * (m1 - x0);
      highEdge_.split(rest, p, steep, m2, h);
      (kept + highs * (highEdge_.turn(kept, p, steep) - kept)).to(low[i]);
      const Both upper = highs * h, middle = rest + highs * (m2 - rest);
      (upper + Both::all(shut) * middle).to(high[i]);
      (Both::all(1 - shut) * middle).to(mid[i]);
      double x[2] = {mid[i][0], mid[i][1]};
      if (loops)
        for (int c = 0; c < 2; ++c) x[c] += loopGain_.at(p) * loop_.shape(loop_.read(loopFrames_.at(p), i, c), c, loopDamp_.at(p), loopDc_.at(p), loopClip_.at(p), ceiling_.at(p));
      delay_.write(x[0], x[1]);
      for (int c = 0; c < 2; ++c) {
        w[i][c] = delay_.read(std::max(0.0, off), c);
        dry[i][c] = delay_.read(std::max(0.0, -off), c);
      }
    }
    layers_[0].run(w, m);
    turn(0, w, m);
    for (int i = 0; i < m; ++i)
      for (int c = 0; c < 2; ++c) y[i][c] = 0.5 * (dry[i][c] + w[i][c]);
    for (int n = 1; n < kMaxLayers; ++n) {
      if (!running_[n]) continue;
      for (int i = 0; i < m; ++i) w[i][0] = y[i][0], w[i][1] = y[i][1];
      layers_[n].run(w, m);
      turn(n, w, m);
      for (int i = 0; i < m; ++i) {
        const double share = std::clamp(depth_.at(pos_ + i) - n, 0.0, 1.0);
        for (int c = 0; c < 2; ++c) y[i][c] += share * 0.5 * (w[i][c] - y[i][c]);
      }
    }
    for (int i = 0; i < m; ++i)
      quiet_ = L[i] == 0 && R[i] == 0 && std::max({std::fabs(mid[i][0]), std::fabs(mid[i][1]), std::fabs(y[i][0]), std::fabs(y[i][1])}) < kNothing ? quiet_ + 1 : 0;
    for (int i = 0; i < m; ++i) loop_.write(y[i][0], y[i][1]);  // (also while it is off: turned on, it fades in what has just sounded)
    const bool fx = fx_.active();
    for (int i = 0; i < m; ++i) {
      const int p = pos_ + i;
      const double mix = mix_.at(p), wet = wet_.at(p), out = out_.at(p), lift = lifted_.at(p);
      const double less = std::min(1.0, lift), more = std::max(1.0, lift) - 1;  // (a cut takes everything, a lift only its band)
      for (int c = 0; c < 2; ++c) {
        const double v = (1 - mix) * mid[i][c] + mix * wet * (less * y[i][c] + more * lifts_.run(y[i][c], c));
        if (!fx) {
          (c ? R : L)[i] = static_cast<float>(out * (low[i][c] + v + high[i][c]));
          continue;
        }
        const double kept = low[i][c] + high[i][c], scope = scope_.at(p);
        y[i][c] = v + (1 - scope) * kept, w[i][c] = scope * kept;
      }
    }
    if (fx) {
      fx_.run(y, m, pos_);
      for (int i = 0; i < m; ++i)
        for (int c = 0; c < 2; ++c) (c ? R : L)[i] = static_cast<float>(out_.at(pos_ + i) * (y[i][c] + w[i][c]));
    }
    pos_ = (pos_ + m) % kTick;
  }

  // Layer n's sound turned by the motion (Shift).
  void turn(int n, double (*x)[2], int m) {
    if (turnShare_.from == 0 && turnShare_.to == 0) return;
    for (int c = 0; c < 2; ++c) {
      for (int i = 0; i < m; ++i) {
        double straight, quarter;
        pairs_[n][c].run(turn_, x[i][c], straight, quarter);
        osc_[n][c].next();
        x[i][c] += turnShare_.at(pos_ + i) * (straight * osc_[n][c].re - quarter * osc_[n][c].im - x[i][c]);
      }
    }
  }
  // An angle that moves evenly within a tick.
  struct Osc {
    double re = 1, im = 0, cs = 1, sn = 0;
    void set(double from, double step) { re = std::cos(from), im = std::sin(from), cs = std::cos(step), sn = std::sin(step); }
    void next() {
      const double t = re * cs - im * sn;
      im = re * sn + im * cs, re = t;
    }
  };

  Live live_;
  double fs_ = 48000, theta_ = 0, held_ = 0;  // held: the ladder's place (stands still in Shift)
  double fix_ = 0;                            // what a restart still has to take back
  int pos_ = 0;
  int quiet_ = 0, skipped_ = 0;  // frames of nothing until now; frames slept since the last tick
  bool asleep_ = false;
  // Where the sections stood in the last three ticks (the newest first): asleep they are not worked out.
  struct Stand {
    LadderShape shape;
    double at[kMaxLayers][2] = {};
    void move(double by) {
      for (auto& l : at) l[0] += by, l[1] += by;
    }
  };
  std::array<Stand, 3> past_;
  int ran_[kMaxLayers] = {};  // ticks since a layer came in, up to 3
  bool first_ = true;
  bool running_[kMaxLayers] = {};
  int stood_[kMaxLayers][2] = {};
  double stands_[kMaxLayers][2] = {};
  std::array<Sections, kMaxLayers> layers_;
  std::array<std::array<TurnPair, 2>, kMaxLayers> pairs_;
  TurnDesign turn_;
  Osc osc_[kMaxLayers][2];
  Glider angle_[kMaxLayers][2], shift_, turnShare_;
  Ladder ladder_;
  ShortDelay delay_;
  LoopBack loop_;
  Glider loopGain_, loopTime_, loopFrames_, loopDamp_, loopClip_, loopDc_, ceiling_;
  EdgeSplit lowEdge_, highEdge_;
  Glider count_, focus_, pinch_, sharp_, spacing_, skew_, rate_, phase_, stereo_, depth_, spread_, offset_, lowOn_, highOn_, steep_, shut_, lowFreq_, highFreq_,
      wetDb_, mix_, outDb_, auto_, lifted_, wet_, out_, scope_;
  FxRack fx_;
  LiftBand lifts_;
  LevelMeter level_;
  double lift_ = 0;
};

}  // namespace gl::packs::furrow
