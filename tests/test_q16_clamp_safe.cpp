// Gridline - Q-16: gl::clampSafe gives std::clamp's result whenever lo <= hi and lo when the bounds
// cross (std::clamp is undefined there; hardened standard libraries abort). Also the two core users
// that were exposed: toIntClamped with crossed bounds and the classic delay's length before init.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>
#include "../src/core/ClampSafe.h"
#include "../src/core/SafeCast.h"
#include "../src/core/Types.h"
#include "../src/engine/ClassicDelay.h"
#include "../src/engine/Dsp.h"
#include "Check.h"

namespace {

// constexpr use (clampSafe must work in constant expressions, as std::clamp does).
static_assert(gl::clampSafe(5, 0, 10) == 5, "constexpr inside");
static_assert(gl::clampSafe(-5, 0, 10) == 0, "constexpr below");
static_assert(gl::clampSafe(50, 0, 10) == 10, "constexpr above");
static_assert(gl::clampSafe(5, 10, 0) == 10, "constexpr crossed gives lo");
static_assert(gl::clampSafe<int64_t>(7, 0, 3) == 3, "constexpr explicit type");
static_assert(noexcept(gl::clampSafe(1.0f, 0.0f, 2.0f)), "noexcept");

template <class T>
bool sameAsStd(T lo, T hi) {
  // Values below, at, inside, at and above the ordered bounds.
  const T vals[] = {static_cast<T>(lo - 1), lo, static_cast<T>(lo + (hi - lo) / 2), hi, static_cast<T>(hi + 1)};
  for (T v : vals)
    if (gl::clampSafe(v, lo, hi) != std::clamp(v, lo, hi)) return false;
  return true;
}

template <class T>
bool crossedGivesLo(T lo, T hi) {
  const T vals[] = {static_cast<T>(hi - 1), hi, static_cast<T>(hi + (lo - hi) / 2), lo, static_cast<T>(lo + 1)};
  for (T v : vals)
    if (gl::clampSafe(v, lo, hi) != lo) return false;
  return true;
}

}  // namespace

int main() {
  expect(sameAsStd<int>(0, 10) && sameAsStd<int>(-7, -2) && sameAsStd<int>(3, 3), "ordered int: same as std::clamp");
  expect(sameAsStd<int64_t>(-1000000000000LL, 1000000000000LL), "ordered int64_t: same as std::clamp");
  expect(sameAsStd<gl::Tick>(0, 96 * 4), "ordered Tick: same as std::clamp");
  expect(sameAsStd<float>(-1.5f, 2.25f) && sameAsStd<float>(0.0f, 0.0f), "ordered float: same as std::clamp");
  expect(sameAsStd<double>(1e-9, 1e9), "ordered double: same as std::clamp");
  expect(sameAsStd<size_t>(1, 100), "ordered size_t: same as std::clamp");

  expect(crossedGivesLo<int>(10, 0), "crossed int: lo for every value");
  expect(crossedGivesLo<int>(0, -1), "crossed int: an empty list's index clamp 0 .. n - 1 gives 0");
  expect(crossedGivesLo<float>(108.0f, 92.0f), "crossed float (a popup wider than its work area): lo");
  expect(crossedGivesLo<double>(1.0, 0.0), "crossed double: lo");
  expect(crossedGivesLo<int64_t>(5, -5), "crossed int64_t: lo");

  const float nan = std::numeric_limits<float>::quiet_NaN();
  expect(std::isnan(gl::clampSafe(nan, 0.0f, 1.0f)), "NaN value passes through (as std::clamp)");
  expect(gl::clampSafe(0.5f, nan, 1.0f) == 0.5f && gl::clampSafe(0.5f, 0.0f, nan) == 0.5f, "a NaN bound does not trap; the value passes");
  expect(gl::clampSafe(-std::numeric_limits<double>::infinity(), -1.0, 1.0) == -1.0, "minus infinity clamps to lo");

  // By value: binding the result to a const reference never dangles.
  const int& r = gl::clampSafe(3 + 4, 0, 5);
  expect(r == 5, "result by value");

  expect(gl::toIntClamped(5.0, 10, 0) == 10, "toIntClamped with crossed bounds gives lo");
  expect(gl::toIntClamped(5.7, 0, 10) == 5, "toIntClamped ordered: unchanged (truncates)");

  // Audio path: the classic delay's length before init() (empty buffer: hi = 0 < lo = 1). Unhardened
  // libstdc++ gave 0 samples (a zero-sample delay), a hardened library aborted the audio thread.
  gl::cdelay::Line line;
  expect(line.delaySamples(gl::cdelay::Settings{}, 120.0) == 1, "classic delay before init: 1 sample, not 0");
  line.init(48000.0);
  expect(line.delaySamples(gl::cdelay::Settings{}, 120.0) == static_cast<size_t>(std::nearbyint(48000.0 * 144 * 0.3125 / 120.0)),
         "classic delay after init: unchanged length");
  // Q-16 hoist: FilterFx computes the state-variable filter's tan() once per block (Svf::gOf) and sets each
  // filter with setG. That must give set()'s coefficients bit for bit, over a sweep that crosses both clamp
  // edges (10 Hz and 0.49 * sr), and match the arithmetic set() had before the split.
  {
    auto same = [](double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; };
    const double rates[] = {22050.0, 44100.0, 48000.0, 96000.0, 192000.0};
    const double resos[] = {-1.0, 0.0, 0.3, 0.75, 1.0, 2.0};
    int mismatches = 0, refMismatches = 0, points = 0;
    for (double sr : rates) {
      const double edge = sr * 0.49;
      std::vector<double> hz = {-100.0, 0.0, 5.0, std::nextafter(10.0, 0.0), 10.0, std::nextafter(10.0, 1e9),
                                std::nextafter(edge, 0.0), edge, std::nextafter(edge, 1e9), sr, 1e6};
      for (double f = 1.0; f < sr; f *= 1.0371) hz.push_back(f);
      for (double f : hz)
        for (double r : resos) {
          gl::dsp::Svf a, b;
          a.set(sr, f, r);
          b.setG(gl::dsp::Svf::gOf(sr, f), r);
          if (!same(a.g, b.g) || !same(a.k, b.k) || !same(a.a1, b.a1) || !same(a.a2, b.a2) || !same(a.a3, b.a3)) ++mismatches;
          const double g = std::tan(gl::dsp::kPi * gl::clampSafe(f, 10.0, sr * 0.49) / sr);
          const double k = 2.0 - 1.98 * std::clamp(r, 0.0, 1.0);
          const double a1 = 1.0 / (1.0 + g * (g + k));
          if (!same(a.g, g) || !same(a.k, k) || !same(a.a1, a1) || !same(a.a2, g * a1) || !same(a.a3, g * (g * a1))) ++refMismatches;
          ++points;
        }
    }
    expect(points > 1000, "Svf sweep covers the range");
    expect(mismatches == 0, "Svf: set() and setG(gOf()) give bit-identical coefficients");
    expect(refMismatches == 0, "Svf: set() keeps its pre-split arithmetic");
  }
  return finish();
}
