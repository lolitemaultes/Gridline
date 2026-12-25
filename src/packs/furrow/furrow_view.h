// Gridline - K-541 Furrow: what its window draws, worked out from the engine's own numbers (no drawing in here).
//   NotchView    where the notches are now and how closely they stand, from the engine's Live;
//   SpectrumRow  one line of the running picture, from the newest samples of a tap.
// UI thread only.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "../../engine/Scope.h"
#include "furrow_engine.h"

namespace gl::packs::furrow {

// Places on the axis of both pictures: 0 = 20 Hz, 1 = 20 kHz, evenly in octaves.
inline double axisHz(double x) { return 20.0 * std::exp(x * Axis::log1000()); }
inline double axisAt(double hz) { return std::log(std::max(hz, 1.0) / 20.0) / Axis::log1000(); }

// The last three seconds of the trigger: how far the sound stands above what went before it, and the hits.
struct Hits {
  static constexpr int kColumns = 384;
  static constexpr double kSeconds = 3, kTop = 20;  // dB, the picture's upper edge
  std::array<float, kColumns> db{};                 // the oldest first
  std::array<bool, kColumns> hit{};
};
inline double hitThreshold(double sens) { return 18 - 15 * sens; }  // dB, as Detector::aim

struct NotchView {
  static constexpr int kPoints = 720, kMost = 160;
  int count = 0;
  float at[kMost] = {}, depth[kMost] = {};  // each notch: its place, and how deep it is (0 .. 1)
  float dense[kPoints] = {};                // the line: how closely a ladder stands there (0 .. 1)

  // The notches of one side (0 left, 1 right), as they sound: the places where the whole comb is quietest.
  void work(const Live& l, double stereo = 0) {
    count = 0;
    if (l.fs <= 0) return;
    if (turn_.turns == 0 || fs_ != l.fs) turn_.set(l.fs), fs_ = l.fs;
    std::array<double, kPoints> level;
    level.fill(1);
    std::array<std::complex<double>, kPoints> y;
    y.fill(1.0);
    for (int n = 0; n < kMaxLayers && l.layers > n; ++n) {
      const double ahead = l.spread * n / std::max(1.0, l.layers) + stereo, share = std::min(1.0, l.layers - n);
      ladder_.build(l.shape, l.place + ahead * (1 - l.shift), l.fs);
      for (int i = 0; i < kPoints; ++i) {
        const double w = 2 * kPi * std::min(axisHz((i + 0.5) / kPoints), 0.49 * l.fs) / l.fs;
        const std::complex<double> z = std::polar(1.0, -w), zz = z * z;
        std::complex<double> h = 1;
        for (int k = 0; k < ladder_.n; ++k) {
          const double mid = ladder_.k1[k] * (1 + ladder_.k2[k]);
          h *= 1.0 + ladder_.g[k] * ((ladder_.k2[k] + mid * z + zz) / (1.0 + mid * z + ladder_.k2[k] * zz) - 1.0);
        }
        if (l.shift > 0) h *= 1.0 + l.shift * (std::polar(1.0, turn_.phase(w * l.fs / (2 * kPi), l.fs) + 2 * kPi * (l.turn + ahead)) - 1.0);
        y[static_cast<size_t>(i)] *= 1.0 + share * 0.5 * (h - 1.0);
      }
    }
    for (size_t i = 0; i < level.size(); ++i) level[i] = std::abs(y[i]);
    for (int i = 1; i + 1 < kPoints && count < kMost; ++i) {
      const double a = level[static_cast<size_t>(i - 1)], b = level[static_cast<size_t>(i)], c = level[static_cast<size_t>(i + 1)];
      if (b >= a || b > c || b > 0.7) continue;
      const double bend = a - 2 * b + c, off = bend > 0 ? 0.5 * (a - c) / bend : 0;  // between the points
      at[count] = static_cast<float>((i + 0.5 + off) / kPoints), depth[count++] = static_cast<float>(1 - b);
    }
  }

  // How closely the ladder `s` stands at each place: evenly spread places, sent through Focus, Pinch, Spacing and Skew.
  // The window gives it the values as they are set: the line is what its ring moves, and the ring sits on it.
  void line(const LadderShape& s, double fs) {
    const Axis axis(s, fs);
    std::fill(std::begin(dense), std::end(dense), 0.0f);
    constexpr int kPlaces = 240;
    constexpr double kWide = 0.035;
    for (int k = 0; k < kPlaces; ++k) {
      const double q = axisAt(axis.hz((k + 0.5) / kPlaces));
      for (const double p : {q, -q, 2 - q}) {  // (mirrored at both ends: the ladder goes on past them, so the line does not fall off)
        const int i0 = std::max(0, static_cast<int>((p - 3 * kWide) * kPoints)), i1 = std::min(kPoints - 1, static_cast<int>((p + 3 * kWide) * kPoints));
        for (int i = i0; i <= i1; ++i) {
          const double u = ((i + 0.5) / kPoints - p) / kWide;
          dense[i] += static_cast<float>(std::exp(-u * u) / (kPlaces * kWide * 1.7724539));
        }
      }
    }
    for (float& d : dense) d = d / (d + 2.2f);  // (1, an even spread, stands a third high; a pinch rises from there)
  }
  // Where the line stands at `place` in a map `high` px high, from its top: room for the whole ring at either end.
  static constexpr float kRing = 8;  // px from the ring's middle to its outer edge
  float lineY(double place, float high) const { return high - kRing - lineAt(place) * (high - 2 * kRing) / 0.91f; }  // (0.9: the tightest pinch at an end)
  float lineAt(double place) const {
    const double x = std::clamp(place * kPoints - 0.5, 0.0, kPoints - 1.0);
    const int i = std::min(static_cast<int>(x), kPoints - 2);
    return dense[i] + static_cast<float>(x - i) * (dense[i + 1] - dense[i]);
  }

 private:
  Ladder ladder_;
  TurnDesign turn_;
  double fs_ = 0;
};

// One line of the picture: levels 0 .. 1 at kColumns places. Two looks at the sound: a long one that tells low notes
// apart and a short one that keeps up with the highs, one fading into the other between 400 Hz and 1.6 kHz.
class SpectrumRow {
 public:
  static constexpr int kColumns = 800;
  bool work(const ScopeTap& tap, double fs, uint8_t* out) {
    if (fs <= 0 || !tap.read(in_.data(), kLong)) return false;
    look(kLong, long_), look(kShort, short_);
    for (int c = 0; c < kColumns; ++c) {
      const double hz = axisHz((c + 0.5) / kColumns), wide = hz * Axis::log1000() / kColumns;
      const double blend = std::clamp(std::log2(hz / 400) / 2, 0.0, 1.0);
      const double power = (1 - blend) * read(long_, kLong, hz, wide, fs) + blend * read(short_, kShort, hz, wide, fs);
      const double db = 10 * std::log10(power + 1e-12) + 3 * std::log2(hz / 1000);  // (music falls about 3 dB an octave)
      out[c] = static_cast<uint8_t>(std::lround(255 * std::clamp((db + 84) / 78, 0.0, 1.0)));
    }
    return true;
  }

 private:
  static constexpr int kLong = 8192, kShort = 2048;
  static_assert(kLong <= static_cast<int>(ScopeTap::kSize));
  void look(int n, std::vector<double>& power) {
    work_.resize(static_cast<size_t>(n));
    const float* from = in_.data() + (kLong - n);
    for (int i = 0; i < n; ++i) work_[static_cast<size_t>(i)] = static_cast<double>(from[i]) * (0.5 - 0.5 * std::cos(2 * kPi * i / n));
    transform();
    power.resize(static_cast<size_t>(n / 2));
    const double scale = 4.0 / n;  // (a sine at full level reads 1)
    for (int i = 0; i < n / 2; ++i) power[static_cast<size_t>(i)] = std::norm(work_[static_cast<size_t>(i)] * scale);
  }
  void transform() {
    const size_t n = work_.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
      size_t bit = n >> 1;
      for (; j & bit; bit >>= 1) j ^= bit;
      j ^= bit;
      if (i < j) std::swap(work_[i], work_[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
      const std::complex<double> step = std::polar(1.0, -2 * kPi / static_cast<double>(len));
      for (size_t i = 0; i < n; i += len) {
        std::complex<double> w = 1;
        for (size_t k = 0; k < len / 2; ++k, w *= step) {
          const auto a = work_[i + k], b = work_[i + k + len / 2] * w;
          work_[i + k] = a + b, work_[i + k + len / 2] = a - b;
        }
      }
    }
  }
  // The loudest of the bins a column covers; between two bins where it covers none.
  static double read(const std::vector<double>& p, int n, double hz, double wide, double fs) {
    const double bin = hz * n / fs, half = 0.5 * wide * n / fs;
    const auto last = static_cast<int>(p.size()) - 2;
    if (bin >= last) return 0;
    const int lo = static_cast<int>(std::ceil(bin - half)), hi = static_cast<int>(std::floor(bin + half));
    if (hi > lo) return *std::max_element(p.begin() + std::max(0, lo), p.begin() + std::min(hi, last) + 1);
    const int b = static_cast<int>(bin);
    const double t = bin - b;
    return std::pow(p[static_cast<size_t>(b)] + 1e-12, 1 - t) * std::pow(p[static_cast<size_t>(b) + 1] + 1e-12, t);  // (evenly in dB)
  }
  std::array<float, kLong> in_{};
  std::vector<std::complex<double>> work_;
  std::vector<double> long_, short_;
};

// A range of Offset in words, each said once: "Wet 0.00 – 0.14 ms", "Dry 0.14 – 0.00 ms", "Dry 0.10 – Wet 0.14 ms".
inline std::string offsetRange(double lo, double hi, const char* wet, const char* dry, int decimals = 2) {
  const bool dryEnd = lo < -0.005, wetEnd = hi > 0.005;  // (nearer to 0 is shown as 0.00)
  char s[96];
  std::snprintf(s, sizeof s, "%s%s%.*f \xE2\x80\x93 %s%s%.*f ms", dryEnd ? dry : wetEnd ? wet : "", dryEnd || wetEnd ? " " : "", decimals, std::fabs(lo), dryEnd && wetEnd ? wet : "", dryEnd && wetEnd ? " " : "", decimals, std::fabs(hi));
  return s;
}

}  // namespace gl::packs::furrow
