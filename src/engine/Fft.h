// Gridline - K-321i: a small in-place complex FFT (iterative radix 2), for analysis off the audio
// thread (the Track Receipt's fingerprints). `n` must be a power of two.
#pragma once
#include <cmath>
#include <complex>
#include <cstddef>
#include <utility>
#include <vector>

namespace gl::fft {

inline void transform(std::vector<std::complex<float>>& x) {
  const size_t n = x.size();
  if (n < 2) return;
  for (size_t i = 1, j = 0; i < n; ++i) {  // bit reversal
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(x[i], x[j]);
  }
  for (size_t len = 2; len <= n; len <<= 1) {
    const double a = -2.0 * 3.14159265358979323846 / static_cast<double>(len);
    const std::complex<float> w(static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a)));
    for (size_t i = 0; i < n; i += len) {
      std::complex<float> wk(1.0f, 0.0f);
      for (size_t k = 0; k < len / 2; ++k) {
        const std::complex<float> u = x[i + k], v = x[i + k + len / 2] * wk;
        x[i + k] = u + v;
        x[i + k + len / 2] = u - v;
        wk *= w;
      }
    }
  }
}

}  // namespace gl::fft
