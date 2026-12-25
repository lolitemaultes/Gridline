// Gridline - K-541 Furrow (gl.furrow): what the notch engine and the effects share: values that glide from tick to tick, and
// the band edges.
#pragma once
#include <algorithm>
#include <cmath>
#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#elif defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace gl::packs::furrow {

inline constexpr int kTick = 32;
inline constexpr double kNothing = 1e-15;  // -300 dB: no sound this small changes a bit of the next one
inline constexpr double kPi = 3.14159265358979323846;

// Left and right at once.
struct Both {
#if defined(__SSE2__) || defined(_M_X64)
  __m128d v;
  static Both of(const double* p) { return {_mm_loadu_pd(p)}; }
  static Both all(double x) { return {_mm_set1_pd(x)}; }
  void to(double* p) const { _mm_storeu_pd(p, v); }
  friend Both operator+(Both a, Both b) { return {_mm_add_pd(a.v, b.v)}; }
  friend Both operator-(Both a, Both b) { return {_mm_sub_pd(a.v, b.v)}; }
  friend Both operator*(Both a, Both b) { return {_mm_mul_pd(a.v, b.v)}; }
#elif defined(__aarch64__) && defined(__ARM_NEON)
  float64x2_t v;
  static Both of(const double* p) { return {vld1q_f64(p)}; }
  static Both all(double x) { return {vdupq_n_f64(x)}; }
  void to(double* p) const { vst1q_f64(p, v); }
  friend Both operator+(Both a, Both b) { return {vaddq_f64(a.v, b.v)}; }
  friend Both operator-(Both a, Both b) { return {vsubq_f64(a.v, b.v)}; }
  friend Both operator*(Both a, Both b) { return {vmulq_f64(a.v, b.v)}; }
#else
  double v[2];
  static Both of(const double* p) { return {{p[0], p[1]}}; }
  static Both all(double x) { return {{x, x}}; }
  void to(double* p) const { p[0] = v[0], p[1] = v[1]; }
  friend Both operator+(Both a, Both b) { return {{a.v[0] + b.v[0], a.v[1] + b.v[1]}}; }
  friend Both operator-(Both a, Both b) { return {{a.v[0] - b.v[0], a.v[1] - b.v[1]}}; }
  friend Both operator*(Both a, Both b) { return {{a.v[0] * b.v[0], a.v[1] * b.v[1]}}; }
#endif
};

// A value that follows its target with a one-pole step per tick, and is ramped across the tick.
struct Glider {
  double from = 0, to = 0;
  void jump(double v) { from = to = v; }
  void step(double target, double coef, double eps) {
    from = to;
    to += (target - to) * coef;
    if (std::fabs(target - to) < eps) to = target;
  }
  double at(int pos) const { return from + (to - from) * (static_cast<double>(pos + 1) / kTick); }
  bool still() const { return from == to; }
};

// A band edge: a crossover of two equal filters in a row on each side, at 12 dB/oct (one-pole pairs) or 24 dB/oct
// (Butterworth pairs). Both sides are in phase at every frequency, so they add up to the level that came in; only the
// phase turns around the edge. (Taking one side away from the sound instead would leave a side that falls by 6 dB/oct
// only, whatever the filter: an octave below the edge the notches would still have 0.73 of the sound.)
class EdgeSplit {
 public:
  void reset() { *this = EdgeSplit(); }
  double loudest() const {
    double most = 0;
    for (const State* s : {&in_, &past_}) {
      for (const auto& v : s->one) most = std::max({most, std::fabs(v[0]), std::fabs(v[1])});
      for (const auto& v : s->two)
        for (const auto& w : v) most = std::max({most, std::fabs(w[0]), std::fabs(w[1])});
    }
    return most;
  }
  void hush() { in_ = past_ = State(); }  // (forgets the sound, keeps the edge)
  // `edge` is where the kept side is 3 dB down. The two filters in a row are 6 dB down where they cross, further on:
  // `side` 1 when the low side is kept, -1 when the high side is.
  void aim(double edge, int side, double fs, bool now) {
    auto at = [&](double further) { return std::tan(kPi * std::min(edge * (side > 0 ? further : 1 / further), 0.49 * fs) / fs); };
    const double g1 = at(1.5538), g = at(1.2465);  // 1 / sqrt(sqrt 2 - 1), and the root of that
    const double a1 = 1 / (1 + g * (g + kRoot2));
    const double t[4] = {g1 / (1 + g1), a1, g * a1, g * g * a1};
    for (int i = 0; i < 4; ++i) now ? c_[i].jump(t[i]) : c_[i].step(t[i], 1, 0);
  }
  // `steep` 0..1: from 12 to 24 dB/oct.
  void split(Both x, int pos, double steep, Both& low, Both& high) {
    const Edge at = edge(pos);
    const Both st = Both::all(steep), r2 = Both::all(kRoot2);
    const Both l1 = one(x, in_.one[0], at), h1 = x - l1, l2 = one(l1, in_.one[1], at), h2 = h1 - one(h1, in_.one[2], at);
    Both b, l = two(x, in_.two[0], at, b);
    const Both h = x - r2 * b - l, l4 = two(l, in_.two[1], at, b);
    const Both hl = two(h, in_.two[2], at, b), h4 = h - r2 * b - hl;
    low = l2 + st * (l4 - l2);
    high = st * (h4 + h2) - h2;  // (the gentle one's sides are half a turn apart: one is turned over)
  }
  // What split() does to the phase of a sound that does not go through it: a third band stays in step with the other two.
  Both turn(Both x, int pos, double steep) {
    const Edge at = edge(pos);
    Both b;
    const Both p = Both::all(2) * one(x, past_.one[0], at) - x;
    two(x, past_.two[0], at, b);
    return p + Both::all(steep) * (x - Both::all(2 * kRoot2) * b - p);
  }

 private:
  static constexpr double kRoot2 = 1.4142135623730951;
  struct State {
    double one[3][2] = {}, two[3][2][2] = {};  // ..[left, right]
  };
  struct Edge {
    Both g, a1, a2, a3;
  };
  Edge edge(int pos) const { return {Both::all(c_[0].at(pos)), Both::all(c_[1].at(pos)), Both::all(c_[2].at(pos)), Both::all(c_[3].at(pos))}; }
  static Both one(Both x, double (&mem)[2], const Edge& at) {
    const Both s = Both::of(mem), v = (x - s) * at.g, low = v + s;
    (low + v).to(mem);
    return low;
  }
  static Both two(Both x, double (&mem)[2][2], const Edge& at, Both& band) {
    const Both s0 = Both::of(mem[0]), s1 = Both::of(mem[1]), v3 = x - s1, v1 = at.a1 * s0 + at.a2 * v3, v2 = s1 + at.a2 * s0 + at.a3 * v3;
    (v1 + v1 - s0).to(mem[0]), (v2 + v2 - s1).to(mem[1]);
    band = v1;
    return v2;
  }
  Glider c_[4];
  State in_, past_;
};

}  // namespace gl::packs::furrow
