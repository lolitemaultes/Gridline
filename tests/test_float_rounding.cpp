// The compiler keeps the rounding to float between two filters that run one behind the other on left and right.
//
// GCC 11.4, 12.3 and 13.1 leave it out at -O3 (they compute left and right as a pair and hand the unrounded
// double on), so the same song rendered to other last bits there. CMakeLists.txt switches that pairing off for
// them; this test is red when a compiler of a build does it again.
#include <cstdio>
#include <cstring>
#include <vector>

#include "Check.h"

namespace {

struct Filter {
  double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1[2]{}, z2[2]{};
  float run(int c, float x) {
    const double y = b0 * x + z1[c];
    z1[c] = b1 * x - a1 * y + z2[c];
    z2[c] = b2 * x - a2 * y;
    return static_cast<float>(y);
  }
};

struct Chain {
  Filter first, second, low;
};

Chain chain() {
  Chain c;
  c.first.b0 = 0.93, c.first.b1 = -1.86, c.first.b2 = 0.93, c.first.a1 = -1.85, c.first.a2 = 0.87;
  c.second = c.low = c.first;
  return c;
}

#if defined(__GNUC__)
#define KEEP_APART __attribute__((noinline))
#else
#define KEEP_APART
#endif

// As the effects do it: both channels in one loop.
KEEP_APART void together(Chain& u, float* L, float* R, int n, double hpf, bool lowest, double lpf, float g) {
  for (int i = 0; i < n; ++i) {
    const float m = (L[i] + R[i]) * g, s = (L[i] - R[i]) * g;
    float l = m + s, r = m - s;
    if (hpf > 1.5 || lowest) l = u.second.run(0, u.first.run(0, l)), r = u.second.run(1, u.first.run(1, r));
    if (lpf < 19900) l = u.low.run(0, l), r = u.low.run(1, r);
    L[i] = l * g;
    R[i] = r * g;
  }
}

// The same with every value between two steps written to memory as a float, which no compiler may skip.
KEEP_APART void oneByOne(Chain& u, float* L, float* R, int n, float g) {
  for (int i = 0; i < n; ++i) {
    volatile float m = (L[i] + R[i]) * g, s = (L[i] - R[i]) * g;
    volatile float l = m + s, r = m - s;
    l = u.first.run(0, l);
    l = u.second.run(0, l);
    r = u.first.run(1, r);
    r = u.second.run(1, r);
    L[i] = l * g;
    R[i] = r * g;
  }
}

}  // namespace

int main() {
  constexpr int kN = 4096;
  std::vector<float> L(kN), R(kN);
  unsigned seed = 1;
  for (int i = 0; i < kN; ++i) {
    seed = seed * 1664525u + 1013904223u;
    L[static_cast<size_t>(i)] = static_cast<float>(seed >> 8) / 8388608.f - 1.f;
    R[static_cast<size_t>(i)] = L[static_cast<size_t>(i)] * 0.7f;
  }
  auto L2 = L, R2 = R;
  Chain a = chain(), b = chain();
  together(a, L.data(), R.data(), kN, 30, false, 20000, 0.5f);
  oneByOne(b, L2.data(), R2.data(), kN, 0.5f);
  int differ = 0;
  for (size_t i = 0; i < L.size(); ++i) differ += std::memcmp(&L[i], &L2[i], 4) != 0 || std::memcmp(&R[i], &R2[i], 4) != 0;
  std::printf("# %d of %d samples differ\n", differ, kN);
  expect(differ == 0, "the rounding to float between two filters is kept");
  return finish();
}
