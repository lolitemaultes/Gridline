// Gridline - K-541 Furrow (gl.furrow): the four effects behind the notches - Filter, Drive, Span (three bands of dynamics)
// and EQ - in any order, with no latency. Header only; no allocation, plain state that can be copied.
//
// What cannot glide (order, types, switches) changes by a second chain that starts as a copy of the first: both play for
// 15 ms while one fades into the other. Everything else glides, once a tick.
//
// Filter's and Drive's own gain is made up for: turned up, they get dirtier, not louder (measured with a sound of -14 dB).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include "../../core/ClampSafe.h"
#include "../../engine/EqDesign.h"
#include "furrow.h"
#include "furrow_engine_parts.h"

namespace gl::packs::furrow {

inline constexpr int kFxFirst = FwOrder, kFxCount = FwEqOut - FwOrder + 1;

// What the effects are told every tick: the values of FwOrder .. FwEqOut.
struct FxSettings {
  std::array<double, kFxCount> v{};
  std::array<bool, kFxCount> quick{};  // values an LFO moves; they have their glide behind them
  int key = -1;                        // the last note
  double operator[](Param p) const { return v[static_cast<size_t>(p - kFxFirst)]; }
  bool on(Param p) const { return (*this)[p] >= 0.5; }
};

enum FxModule { FxFilter = 0, FxDrive, FxSpan, FxEq };
enum FilterType { FiLow = 0, FiBand, FiHigh, FiNotch, FiHowl };
enum DriveType { DrSoft = 0, DrValve, DrEdge, DrFold, DrRectify, DrTape, DrBits, kDriveTypes };

// What a chain is made of; all of it changes by a fade.
struct FxPlan {
  int order = 0, filter = 0, drive = 0;
  bool on[4] = {}, hq = true, bends = false;  // bends: Filter's drive is above 0 dB
  bool any() const { return on[0] || on[1] || on[2] || on[3]; }
  // (of what is off, nothing counts)
  bool operator==(const FxPlan& o) const {
    int running = 0;
    for (int i = 0; i < 4; ++i) {
      if (on[i] != o.on[i]) return false;
      running += on[i];
    }
    if (on[FxFilter] && (filter != o.filter || bends != o.bends)) return false;
    if (on[FxDrive] && (drive != o.drive || hq != o.hq)) return false;
    return running < 2 || order == o.order;
  }
};
inline std::array<int, 4> fxOrder(int index) {  // lexicographic, as the names in furrow_info.cpp
  std::array<int, 4> left = {0, 1, 2, 3}, out{};
  int n = std::clamp(index, 0, 23), f = 6;
  for (int i = 0; i < 4; ++i) {
    const int k = n / f;
    n %= f;
    out[static_cast<size_t>(i)] = left[static_cast<size_t>(k)];
    for (int j = k; j < 3; ++j) left[static_cast<size_t>(j)] = left[static_cast<size_t>(j + 1)];
    if (i < 2) f /= 3 - i;
  }
  return out;
}

// ---- The curves of Drive, their slope at 0 is 1 -------------------------------------------------------------------------------
inline double lnCosh(double u) { return std::fabs(u) + std::log1p(std::exp(-2 * std::fabs(u))) - 0.6931471805599453; }
// `c`: what Rectify makes of the lower half (1 leaves it, 0 cuts it, -1 turns it up), and Bits' steps.
inline double driveCurve(int type, double u, double c) {
  switch (type) {
    case DrValve: return u > 0 ? 1 - std::exp(-u) : 2 * std::tanh(0.5 * u);
    case DrEdge: return std::clamp(u, -1.0, 1.0);
    case DrFold: return std::sin(u);
    case DrRectify: return u > 0 ? u : c * u;
    case DrTape: return u / std::sqrt(1 + u * u);
    case DrBits: return std::round(u * c) / c;
    default: return std::tanh(u);
  }
}
// Its integral from 0 (not for Bits).
inline double driveArea(int type, double u, double c) {
  switch (type) {
    case DrValve: return u > 0 ? u + std::exp(-u) - 1 : 4 * lnCosh(0.5 * u);
    case DrEdge: return std::fabs(u) < 1 ? 0.5 * u * u : std::fabs(u) - 0.5;
    case DrFold: return 1 - std::cos(u);
    case DrRectify: return (u > 0 ? 0.5 : 0.5 * c) * u * u;
    case DrTape: return std::sqrt(1 + u * u) - 1;
    default: return lnCosh(u);
  }
}
struct DriveCurve {
  int type = DrSoft;
  double gain = 1, bias = 0, c = 1, level = 1;  // `level` gives a sound of -14 dB its loudness back
};
inline int fxStages(double fs) { return fs > 170000 ? 0 : fs > 80000 ? 1 : 2; }
inline DriveCurve driveSetting(int type, double db, double bias) {
  DriveCurve d;
  d.type = type;
  if (type == DrFold) db *= 2.0 / 3;  // (it folds over and over soon enough)
  d.gain = type == DrRectify || type == DrBits ? 1 : std::pow(10.0, db / 20);
  d.bias = 0.6 * bias;
  if (type == DrRectify) d.c = 1 - db / 18;
  if (type == DrBits) d.c = std::pow(2.0, 15 - db / 3), d.bias /= d.c;  // 16 bits .. 4 bits
  // Over the bell of a sound's values, 0.2 on average.
  double sum = 0, square = 0, weight = 0;
  for (int i = -20; i < 20; ++i) {
    const double at = 0.15 * (i + 0.5), w = std::exp(-0.5 * at * at), y = driveCurve(type, d.gain * 0.2 * at + d.bias, d.c);
    sum += w * y, square += w * y * y, weight += w;
  }
  const double rms = std::sqrt(std::max(0.0, square / weight - sum * sum / (weight * weight)));
  d.level = std::clamp(0.2 / std::max(rms, 1e-3), 0.02, 4.0);
  return d;
}
// The curve without most of the false tones a bent wave folds back: the mean between two frames instead of the value at one.
// Only for several times the sample rate: at one time it would take the highs with it.
struct Bent {
  double u = 0, area = 0;
  int was = -1;
  double run(int type, double now, double c, bool smooth) {
    if (type == DrBits || !smooth) return u = now, was = -1, driveCurve(type, now, c);
    if (type != was || type == DrRectify) was = type, area = driveArea(type, u, c);  // (Rectify's own curve moves)
    const double a = driveArea(type, now, c), step = now - u;
    const double y = std::fabs(step) > 1e-5 ? (a - area) / step : driveCurve(type, 0.5 * (now + u), c);
    u = now, area = a;
    return y;
  }
};

// ---- Twice the sample rate and back: two rows of all-passes (elliptic half-band; no latency but a turned phase) --------------
template <int N>
struct HalfBandPair {
  double x[N] = {}, y[N] = {};
  static double pass(double in, double c, double& x1, double& y1) {
    const double out = c * (in - y1) + x1;
    x1 = in, y1 = out;
    return out;
  }
  void both(const double (&c)[N], double& a, double& b) {
    for (int i = 0; i < N; i += 2) a = pass(a, c[i], x[i], y[i]);
    for (int i = 1; i < N; i += 2) b = pass(b, c[i], x[i], y[i]);
  }
};
// 91 dB from 0.28 of the higher rate on, and 79 dB from 0.38 on.
inline constexpr double kHalfNear[8] = {0.04728985311135087, 0.1727806110388108, 0.3385179584541845, 0.5069776791910869,
                                        0.6552730687675898, 0.7764899191923345, 0.874512613158122, 0.9589457184297295};
inline constexpr double kHalfFar[4] = {0.06701349064582354, 0.2468767582326931, 0.499129126676343, 0.8095984263834161};
struct FourTimes {
  HalfBandPair<8> up, down;
  HalfBandPair<4> up2, down2;
  // f at 1, 2 or 4 times the rate (stages 0..2).
  template <typename F>
  double run(double in, int stages, F&& f) {
    if (stages == 0) return f(in);
    double a = in, b = in;
    up.both(kHalfNear, a, b);
    if (stages == 1) a = f(a), b = f(b);
    else a = twice(a, f), b = twice(b, f);
    down.both(kHalfNear, b, a);
    return 0.5 * (a + b);
  }

 private:
  template <typename F>
  double twice(double in, F& f) {
    double a = in, b = in;
    up2.both(kHalfFar, a, b);
    a = f(a), b = f(b);
    down2.both(kHalfFar, b, a);
    return 0.5 * (a + b);
  }
};

// ---- The values, glided once a tick; frequencies as logarithms -----------------------------------------------------------------
class FxKnobs {
 public:
  void tick(const FxSettings& s, double fs, bool now) {
    const double c = 1 - std::exp(-kTick / (fs * 0.020));
    for (int p = kFxFirst; p < kFxFirst + kFxCount; ++p) {
      const auto i = static_cast<size_t>(p - kFxFirst);
      const double v = logarithm(p) ? std::log(s.v[i]) : s.v[i];
      now ? g_[i].jump(v) : g_[i].step(v, s.quick[i] ? 1 : c, 1e-6);
    }
  }
  const Glider& operator[](Param p) const { return g_[static_cast<size_t>(p - kFxFirst)]; }
  double to(Param p) const { return (*this)[p].to; }
  double gain(Param p) const { return std::pow(10.0, to(p) / 20); }

 private:
  static constexpr bool logarithm(int p) {
    return p == FwFiCutoff || p == FwSpLowX || p == FwSpHighX || p == FwEqLoFreq || p == FwEqBellFreq || p == FwEqBellQ || p == FwEqHiFreq;
  }
  std::array<Glider, kFxCount> g_{};
};

// ---- Filter -------------------------------------------------------------------------------------------------------------------
class FxFilterUnit {
 public:
  void aim(const FxKnobs& k, int type, bool bends, int key, double fs, bool now) {
    if (bends && !bends_) bent_[0] = bent_[1] = Bent(), four_[0] = four_[1] = straight_[0] = straight_[1] = FourTimes();
    type_ = type, bends_ = bends, stages_ = fxStages(fs);
    const double track = key >= 0 ? k.to(FwFiTrack) * (key - 60) / 12.0 : 0;
    now ? track_.jump(track) : track_.step(track, 1 - std::exp(-kTick / (fs * 0.010)), 1e-6);
    for (int c = 0; c < 2; ++c) {
      const double hz = clampSafe(std::exp(k.to(FwFiCutoff) + kLn2 * (track_.to + (c ? 0.5 : -0.5) * k.to(FwFiSpread) / 12)), 10.0, std::min(20000.0, 0.45 * fs));
      set(g_[c], std::tan(kPi * hz / fs), now);
      calm_[c] = 9.2 / (2 * kPi * hz);  // (rings out in a second and a half)
    }
    const double r = k.to(FwFiReso);
    set(damp_, type == FiHowl ? 2 - 2.15 * r : 2 * std::pow(0.05, r), now);
    // Drive bends what goes in; at 0 dB it is the sound itself.
    const double a = std::pow(10.0, k.to(FwFiDrive) / 20) - 1, u = 0.2 * a;
    set(bend_, a, now), set(level_, std::sqrt(1 + u * u), now);
    set(mix_, k.to(FwFiMix), now);
    release_ = std::exp(-1 / (0.1 * fs));
  }
  void run(double (*x)[2], int m, int pos) {
    for (int i = 0; i < m; ++i) {
      const int p = pos + i;
      const double mix = mix_.at(p), damp = damp_.at(p);
      for (int c = 0; c < 2; ++c) {
        double in = x[i][c], v = in;
        if (bends_) {  // (the dry share goes the same way, as in Drive)
          const double a = std::max(bend_.at(p), 1e-3);
          v = four_[c].run(in, stages_, [&](double u) { return bent_[c].run(DrSoft, a * u, 1, true); }) / a * level_.at(p);
          if (mix < 1) in = straight_[c].run(in, stages_, [](double u) { return u; });
        }
        const double g = g_[c].at(p);
        double (&s)[2] = s_[c];
        double k = damp, band = 0;
        auto solve = [&] { band = (s[0] + g * (v - s[1])) / (1 + g * (g + k)); };
        if (type_ == FiHowl) {  // its damping grows with the swing: it finds a level of its own; it sings while a sound comes in
          double& e = heard_[c];
          e = std::max(std::fabs(in), e * release_);
          const double still = damp + (1 - e / (e + 3e-5)) * (calm_[c] + std::max(0.0, -damp));
          band = was_[c];
          for (int again = 0; again < 2; ++again) k = std::min(still + 2.2 * band * band, 6.0), solve();
          was_[c] = band;
        }
        solve();
        const double low = s[1] + g * band;
        s[0] = 2 * band - s[0], s[1] = 2 * low - s[1];
        double y;
        switch (type_) {
          case FiBand: y = k * band; break;
          case FiHigh: y = v - k * band - low; break;
          case FiNotch: y = v - k * band; break;
          default: y = low; break;
        }
        x[i][c] = in + mix * (y - in);
      }
    }
  }

 private:
  static constexpr double kLn2 = 0.6931471805599453;
  static void set(Glider& g, double v, bool now) { now ? g.jump(v) : g.step(v, 1, 0); }
  int type_ = 0;
  double s_[2][2] = {}, was_[2] = {}, heard_[2] = {}, calm_[2] = {}, release_ = 0;
  bool bends_ = false;
  int stages_ = 2;
  FourTimes four_[2], straight_[2];
  Bent bent_[2];
  Glider g_[2], damp_, bend_, level_, mix_, track_;
};

// ---- Drive --------------------------------------------------------------------------------------------------------------------
class FxDriveUnit {
 public:
  void aim(const FxKnobs& k, int type, bool hq, double fs, bool now) {
    if (now || type != curve_.type || !k[FwDrDrive].still() || !k[FwDrBias].still()) curve_ = driveSetting(type, k.to(FwDrDrive), k.to(FwDrBias));
    if (now) bent_[0].u = bent_[1].u = curve_.bias;  // (silence stays silence)
    stages_ = hq ? fxStages(fs) : 0;
    set(gain_, curve_.gain, now), set(bias_, curve_.bias, now), set(c_, curve_.c, now), set(level_, curve_.level, now);
    set(out_, k.gain(FwDrOut), now), set(mix_, k.to(FwDrMix), now);
    set(low_, std::pow(10.0, -k.to(FwDrTone) / 20), now), set(high_, std::pow(10.0, k.to(FwDrTone) / 20), now);
    tilt_ = 1 - std::exp(-2 * kPi * 800 / fs);
    dc_ = 1 - std::exp(-2 * kPi * 4 / fs);
    memory_ = 1 - std::exp(-2 * kPi * 120 / (fs * (1 << stages_)));
  }
  void run(double (*x)[2], int m, int pos) {
    const int type = curve_.type;
    for (int i = 0; i < m; ++i) {
      const int p = pos + i;
      const double gain = gain_.at(p), bias = bias_.at(p), curve = c_.at(p), level = level_.at(p), mix = mix_.at(p), out = out_.at(p), lo = low_.at(p), hi = high_.at(p);
      const double rest = driveCurve(type, bias, curve);
      for (int c = 0; c < 2; ++c) {
        const double wet = four_[c].run(x[i][c], stages_, [&](double v) {
          double u = gain * v + bias;
          if (type == DrTape) u += 0.4 * held_[c];
          const double y = bent_[c].run(type, u, curve, stages_ > 0) - rest;
          if (type == DrTape) held_[c] += (y - held_[c]) * memory_;
          return y;
        });
        // The dry share goes up and down as the wet one does: they stay in step. (Its first frames, from standing still, have next to no share.)
        const double dry = mix < 1 ? straight_[c].run(x[i][c], stages_, [](double v) { return v; }) : 0;
        slow_[c] += (wet - slow_[c]) * dc_;
        const double y = wet - slow_[c];
        lows_[c] += (y - lows_[c]) * tilt_;
        x[i][c] = (1 - mix) * dry + mix * out * level * (lo * lows_[c] + hi * (y - lows_[c]));
      }
    }
  }

 private:
  static void set(Glider& g, double v, bool now) { now ? g.jump(v) : g.step(v, 1, 0); }
  DriveCurve curve_;
  int stages_ = 2;
  FourTimes four_[2], straight_[2];
  Bent bent_[2];
  double held_[2] = {}, slow_[2] = {}, lows_[2] = {}, tilt_ = 0, dc_ = 0, memory_ = 0;
  Glider gain_, bias_, c_, level_, out_, mix_, low_, high_;
};

// ---- Span: three bands, each lifted where it is quiet and tamed where it is loud ----------------------------------------------
inline constexpr double kSpanLow = -32, kSpanHigh = -17, kSpanFloor = -78;  // dB
// dB for a band at `db`; `lift` and `tame` 0..1.
inline double spanGain(double db, double lift, double tame) {
  const double up = std::min(0.75 * std::max(0.0, kSpanLow - db), 24.0) * std::clamp((db - kSpanFloor) / 18, 0.0, 1.0);  // (hiss and silence stay down)
  return lift * up - tame * 0.9 * std::max(0.0, db - kSpanHigh);
}
class FxSpanUnit {
 public:
  void aim(const FxKnobs& k, double fs, bool now) {
    // (EdgeSplit takes the edge 3 dB down; the splits here are where the bands meet, 6 dB down)
    low_.aim(std::exp(k.to(FwSpLowX)) / 1.2465, 1, fs, now);
    high_.aim(std::exp(k.to(FwSpHighX)) / 1.2465, 1, fs, now);
    lift_ = 2 * k.to(FwSpDepth) * k.to(FwSpLift), tame_ = 2 * k.to(FwSpDepth) * k.to(FwSpTame);
    lift_ = std::min(lift_, 1.0), tame_ = std::min(tame_, 1.0);
    const double speed = k.to(FwSpSpeed), attack = 0.030 * std::pow(1.0 / 30, speed), release = 0.300 * std::pow(20.0 / 300, speed);
    rise_ = 1 - std::exp(-1 / (0.2 * attack * fs)), fall_ = 1 - std::exp(-1 / (release * fs));
    down_ = 1 - std::exp(-kStep / (attack * fs)), up_ = 1 - std::exp(-kStep / (0.3 * release * fs));
    set(out_, k.gain(FwSpOut), now), set(mix_, k.to(FwSpMix), now);
  }
  void run(double (*x)[2], int m, int pos) {
    for (int i = 0; i < m; ++i) {
      const int p = pos + i;
      if (p % kStep == 0)
        for (int b = 0; b < 3; ++b) {
          const double want = level_[b] > 1e-6 ? spanGain(20 * std::log10(level_[b]), lift_, tame_) : 0;
          db_[b] += (want - db_[b]) * (want < db_[b] ? down_ : up_);
          if (std::fabs(db_[b]) < 1e-6) db_[b] = 0;
          const double g = std::pow(10.0, db_[b] / 20);
          from_[b] = to_[b], to_[b] = g;
        }
      const double at = (p % kStep + 1) / static_cast<double>(kStep), mix = mix_.at(p), out = out_.at(p);
      double band[3][2];
      Both l, rest, middle, h;
      low_.split(Both::of(x[i]), p, 1, l, rest);
      high_.turn(l, p, 1).to(band[0]);
      high_.split(rest, p, 1, middle, h);
      middle.to(band[1]), h.to(band[2]);
      x[i][0] = x[i][1] = 0;
      for (int b = 0; b < 3; ++b) {
        const double now = std::max(std::fabs(band[b][0]), std::fabs(band[b][1]));
        level_[b] += (now - level_[b]) * (now > level_[b] ? rise_ : fall_);
        if (level_[b] < 1e-12) level_[b] = 0;
        const double g = 1 - mix + mix * out * (from_[b] + (to_[b] - from_[b]) * at);
        x[i][0] += g * band[b][0], x[i][1] += g * band[b][1];
      }
    }
  }
  double gainDb(int band) const { return db_[band]; }
  double levelDb(int band) const { return level_[band] > 1e-6 ? 20 * std::log10(level_[band]) : -120; }

 private:
  static constexpr int kStep = 8;
  static void set(Glider& g, double v, bool now) { now ? g.jump(v) : g.step(v, 1, 0); }
  EdgeSplit low_, high_;
  double level_[3] = {}, db_[3] = {}, from_[3] = {1, 1, 1}, to_[3] = {1, 1, 1};
  double lift_ = 0, tame_ = 0, rise_ = 0, fall_ = 0, down_ = 0, up_ = 0;
  Glider out_, mix_;
};

// ---- EQ -----------------------------------------------------------------------------------------------------------------------
class FxEqUnit {
 public:
  void aim(const FxKnobs& k, double fs, bool now) {
    auto one = [&](int i, eqref::Kind kind, Param f, Param g, double q) {
      dsp::Biquad b;
      eqref::matched(b, kind, std::exp(k.to(f)), fs, q, std::pow(10.0, k.to(g) / 40));
      const double c[5] = {b.b0, b.b1, b.b2, b.a1, b.a2};
      for (int j = 0; j < 5; ++j) now ? c_[i][j].jump(c[j]) : c_[i][j].step(c[j], 1, 0);
    };
    if (now || !k[FwEqLoFreq].still() || !k[FwEqLoGain].still() || again_) one(0, eqref::LShelf, FwEqLoFreq, FwEqLoGain, 0.7071);
    if (now || !k[FwEqBellFreq].still() || !k[FwEqBellGain].still() || !k[FwEqBellQ].still() || again_) one(1, eqref::Peak, FwEqBellFreq, FwEqBellGain, std::exp(k.to(FwEqBellQ)));
    if (now || !k[FwEqHiFreq].still() || !k[FwEqHiGain].still() || again_) one(2, eqref::HShelf, FwEqHiFreq, FwEqHiGain, 0.7071);
    again_ = false;
    for (auto& b : c_)
      for (Glider& g : b) again_ = again_ || !g.still();  // (one more time after the last move, so the ramp ends)
    const double out = k.gain(FwEqOut);
    now ? out_.jump(out) : out_.step(out, 1, 0);
  }
  void run(double (*x)[2], int m, int pos) {
    for (int i = 0; i < m; ++i) {
      const int p = pos + i;
      for (int b = 0; b < 3; ++b) {
        const double b0 = c_[b][0].at(p), b1 = c_[b][1].at(p), b2 = c_[b][2].at(p), a1 = c_[b][3].at(p), a2 = c_[b][4].at(p);
        for (int c = 0; c < 2; ++c) {
          double (&s)[4] = s_[b][c];
          const double in = x[i][c], y = b0 * in + b1 * s[0] + b2 * s[1] - a1 * s[2] - a2 * s[3];
          s[1] = s[0], s[0] = in, s[3] = s[2], s[2] = std::fabs(y) < 1e-20 ? 0 : y;
          x[i][c] = y;
        }
      }
      for (int c = 0; c < 2; ++c) x[i][c] *= out_.at(p);
    }
  }

 private:
  Glider c_[3][5], out_;
  double s_[3][2][4] = {};
  bool again_ = false;
};

// ---- The four in a row ----------------------------------------------------------------------------------------------------------
class FxChain {
 public:
  FxPlan plan;
  // `now`: nothing has sounded yet. A module that comes in starts from silence, at its values.
  void change(const FxPlan& to) {
    for (int i = 0; i < 4; ++i) fresh_[i] = to.on[i] && !plan.on[i];
    if (fresh_[FxFilter]) filter_ = FxFilterUnit();
    if (fresh_[FxDrive] || (to.on[FxDrive] && to.hq != plan.hq)) drive_ = FxDriveUnit(), fresh_[FxDrive] = true;
    if (fresh_[FxSpan]) span_ = FxSpanUnit();
    if (fresh_[FxEq]) eq_ = FxEqUnit();
    plan = to;
  }
  void aim(const FxKnobs& k, int key, double fs, bool now) {
    if (plan.on[FxFilter]) filter_.aim(k, plan.filter, plan.bends, key, fs, now || fresh_[FxFilter]);
    if (plan.on[FxDrive]) drive_.aim(k, plan.drive, plan.hq, fs, now || fresh_[FxDrive]);
    if (plan.on[FxSpan]) span_.aim(k, fs, now || fresh_[FxSpan]);
    if (plan.on[FxEq]) eq_.aim(k, fs, now || fresh_[FxEq]);
    for (bool& f : fresh_) f = false;
  }
  void run(double (*x)[2], int m, int pos) {
    for (int unit : fxOrder(plan.order)) {
      if (!plan.on[unit]) continue;
      if (unit == FxFilter) filter_.run(x, m, pos);
      if (unit == FxDrive) drive_.run(x, m, pos);
      if (unit == FxSpan) span_.run(x, m, pos);
      if (unit == FxEq) eq_.run(x, m, pos);
    }
  }

  const FxSpanUnit& span() const { return span_; }

 private:
  FxFilterUnit filter_;
  FxDriveUnit drive_;
  FxSpanUnit span_;
  FxEqUnit eq_;
  bool fresh_[4] = {};
};

class FxRack {
 public:
  void reset() { *this = FxRack(); }
  bool active() const { return cur_.plan.any() || fading_; }
  void spanSeen(int band, double& level, double& gain) const {  // for the editor's picture
    const bool on = cur_.plan.on[FxSpan];
    level = on ? cur_.span().levelDb(band) : -120, gain = on ? cur_.span().gainDb(band) : 0;
  }
  void tick(const FxSettings& s, double fs, bool now) {
    FxPlan want;
    want.order = static_cast<int>(s[FwOrder]), want.filter = static_cast<int>(s[FwFiType]), want.drive = static_cast<int>(s[FwDrType]);
    want.hq = s.on(FwDrHq), want.bends = s[FwFiDrive] > 1e-6;
    want.on[FxFilter] = s.on(FwFiOn), want.on[FxDrive] = s.on(FwDrOn), want.on[FxSpan] = s.on(FwSpOn), want.on[FxEq] = s.on(FwEqOn);
    const bool idle = !active();
    if (!now && idle && !want.any()) return;
    knobs_.tick(s, fs, now || idle);
    if (fading_ && fade_.to == 1) cur_ = next_, fading_ = false;
    if (now) {
      cur_.change(want);
    } else if (!fading_ && !(want == cur_.plan)) {
      next_ = cur_;
      next_.change(want);
      fading_ = true;
      fade_.jump(0);
      ticks_ = std::max(1, static_cast<int>(std::lround(0.015 * fs / kTick)));
      gone_ = 0;
    } else if (!fading_) {
      cur_.plan = want;  // (what is off may change unheard)
    }
    if (fading_) fade_.step(static_cast<double>(++gone_) / ticks_, 1, 0);
    cur_.aim(knobs_, s.key, fs, now);
    if (fading_) next_.aim(knobs_, s.key, fs, false);
  }
  void run(double (*x)[2], int m, int pos) {
    if (!fading_) return cur_.run(x, m, pos);
    double y[kTick][2];
    for (int i = 0; i < m; ++i) y[i][0] = x[i][0], y[i][1] = x[i][1];
    cur_.run(x, m, pos);
    next_.run(y, m, pos);
    for (int i = 0; i < m; ++i) {
      const double f = fade_.at(pos + i), w = f * f * (3 - 2 * f);
      for (int c = 0; c < 2; ++c) x[i][c] += w * (y[i][c] - x[i][c]);
    }
  }

 private:
  FxKnobs knobs_;
  FxChain cur_, next_;
  Glider fade_;
  bool fading_ = false;
  int ticks_ = 1, gone_ = 0;
};

}  // namespace gl::packs::furrow
