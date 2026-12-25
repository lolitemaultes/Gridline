// K-480 S0 (tests only): measurements of a two-ear (or two-speaker) impulse response, for spatial
// renders (K-480 binaural, K-207 headphones): the interaural time difference, the level difference
// per band, the spectral difference of two directions (front / back) and the loudness. Offline,
// double precision, plain DFT (responses are a few hundred samples).
#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace gl::k480test {

// Magnitude spectrum (bins 0..N/2) of `x` zero-padded to `n` points.
inline std::vector<double> magnitude(const std::vector<double>& x, size_t n = 1024) {
  std::vector<double> m(n / 2 + 1, 0.0);
  for (size_t k = 0; k <= n / 2; ++k) {
    std::complex<double> s = 0;
    for (size_t i = 0; i < x.size() && i < n; ++i) s += x[i] * std::polar(1.0, -2.0 * M_PI * static_cast<double>(k * i) / static_cast<double>(n));
    m[k] = std::abs(s);
  }
  return m;
}

// Energy of `x` between fLo and fHi (Hz).
inline double bandEnergy(const std::vector<double>& x, double sampleRate, double fLo, double fHi, size_t n = 1024) {
  const std::vector<double> m = magnitude(x, n);
  double e = 0;
  for (size_t k = 0; k < m.size(); ++k) {
    const double f = static_cast<double>(k) * sampleRate / static_cast<double>(n);
    if (f >= fLo && f < fHi) e += m[k] * m[k];
  }
  return e;
}

// Interaural time difference in seconds: how much later the left signal arrives than the right
// (> 0: a source on the right). Peak of the cross-correlation within +-maxLag seconds, refined by a
// parabola through the peak and its neighbours.
inline double itdSeconds(const std::vector<double>& left, const std::vector<double>& right, double sampleRate, double maxLag = 0.0015) {
  const int lag = static_cast<int>(std::ceil(maxLag * sampleRate));
  const int n = static_cast<int>(std::min(left.size(), right.size()));
  auto xc = [&](int d) {  // sum left[i] * right[i - d]: peaks at d = the left signal's extra delay
    double s = 0;
    for (int i = 0; i < n; ++i)
      if (i - d >= 0 && i - d < n) s += left[static_cast<size_t>(i)] * right[static_cast<size_t>(i - d)];
    return s;
  };
  int best = 0;
  double bv = -1e300;
  for (int d = -lag; d <= lag; ++d)
    if (const double v = xc(d); v > bv) bv = v, best = d;
  const double ym = xc(best - 1), y0 = bv, yp = xc(best + 1), den = ym - 2 * y0 + yp;
  const double frac = std::fabs(den) > 1e-30 ? 0.5 * (ym - yp) / den : 0.0;
  return (best + std::clamp(frac, -0.5, 0.5)) / sampleRate;
}

// Interaural level difference in dB in a band: right over left (> 0: louder on the right).
inline double ildDb(const std::vector<double>& left, const std::vector<double>& right, double sampleRate, double fLo, double fHi) {
  const double el = bandEnergy(left, sampleRate, fLo, fHi), er = bandEnergy(right, sampleRate, fLo, fHi);
  return 10.0 * std::log10((er + 1e-30) / (el + 1e-30));
}

// Mean absolute difference in dB of two magnitude spectra between fLo and fHi (a front and a back
// response of one ear: the cue that tells them apart).
inline double spectralDifferenceDb(const std::vector<double>& a, const std::vector<double>& b, double sampleRate, double fLo = 1000,
                                   double fHi = 12000, size_t n = 1024) {
  const std::vector<double> ma = magnitude(a, n), mb = magnitude(b, n);
  double s = 0;
  int c = 0;
  for (size_t k = 0; k < ma.size(); ++k) {
    const double f = static_cast<double>(k) * sampleRate / static_cast<double>(n);
    if (f < fLo || f >= fHi) continue;
    s += std::fabs(20.0 * std::log10((ma[k] + 1e-30) / (mb[k] + 1e-30)));
    ++c;
  }
  return c ? s / c : 0.0;
}

// Loudness of a two-ear response in dB (energy of both ears; a level match across angles compares these).
inline double loudnessDb(const std::vector<double>& left, const std::vector<double>& right) {
  double e = 0;
  for (double v : left) e += v * v;
  for (double v : right) e += v * v;
  return 10.0 * std::log10(e + 1e-30);
}

}  // namespace gl::k480test
