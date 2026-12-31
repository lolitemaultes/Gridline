// Gridline — the Tuner editor's pitch detector (UI thread only).
// K-538: the detector used to read the newest 4096/8192 samples straight from the effect's ScopeTap,
// so its lowest pitch rose with the sample rate (bass mode reached only ~47 Hz at 192 kHz, the
// normal mode ~94 Hz). TunerFeed keeps its own history of the tap, box-averaged down to about
// 48 kHz, so the detector sees the same span of audio (and does the same work) at any rate.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

#include "../engine/Scope.h"

namespace gl::tuner {

// Decimation factor for a sample rate: 1 at 44.1/48 kHz, 2 at 88.2/96 kHz, 4 at 176.4/192 kHz.
inline int decimationFor(double sr) { return std::max(1, static_cast<int>(std::lround(sr / 48000.0))); }

class TunerFeed {
 public:
  static constexpr size_t kCap = 8192;  // decimated samples kept (the bass window)

  // Appends what the tap gained since the last pull. Returns false while the tap has never been written.
  bool pull(const ScopeTap& tap, double sr) {
    const size_t w = tap.written();
    if (w == 0) return false;
    if (sr != sr_ || w < lastW_) restart(sr, w);
    size_t n = w - lastW_;
    if (n > ScopeTap::kSize) {  // frames were skipped: the history has a hole, start it again
      restart(sr, w);
      n = std::min(w, ScopeTap::kSize);
    }
    if (n > 0) {
      if (tmp_.size() < ScopeTap::kSize) tmp_.resize(ScopeTap::kSize);
      tap.read(tmp_.data(), n);
      for (size_t i = 0; i < n; ++i) {
        acc_ += static_cast<double>(tmp_[i]);
        if (++accN_ == dec_) {
          ring_[pos_ & (kCap - 1)] = static_cast<float>(acc_ / static_cast<double>(dec_));
          ++pos_;
          acc_ = 0.0;
          accN_ = 0;
        }
      }
    }
    lastW_ = w;
    return true;
  }
  // Copies the newest min(win, filled) decimated samples, oldest first, and returns that count
  // (right after a restart the history is shorter than the window: zeros would bias the detector).
  size_t window(float* out, size_t win) const {
    win = std::min({win, kCap, pos_});
    for (size_t i = 0; i < win; ++i) out[i] = ring_[(pos_ + kCap - win + i) & (kCap - 1)];
    return win;
  }
  double rate() const { return sr_ / static_cast<double>(dec_); }
  int decimation() const { return dec_; }

 private:
  void restart(double sr, size_t w) {
    ring_.fill(0.f);
    pos_ = 0;
    acc_ = 0.0;
    accN_ = 0;
    sr_ = sr;
    dec_ = decimationFor(sr);
    lastW_ = w > ScopeTap::kSize ? w - ScopeTap::kSize : 0;
  }
  std::array<float, kCap> ring_{};
  std::vector<float> tmp_;
  size_t pos_ = 0;
  size_t lastW_ = 0;
  double sr_ = 0.0;
  int dec_ = 1;
  double acc_ = 0.0;
  int accN_ = 0;
};

struct DetectResult {
  double hz = 0.0;  // 0 = no pitch
  double lagMs = 0.0;
  float acMaxMs = 5.0f;
  bool acValid = false;
};

// McLeod NSDF pitch detection over buf[0..win) (made zero-mean in place) at rate `sr`.
// acCurve (nPts points) receives the NSDF curve for the monitor when a pitch is found.
inline DetectResult detect(float* buf, size_t win, double sr, bool bass, std::vector<double>& acWork, float* acCurve,
                           int nPts) {
  DetectResult r;
  if (win < 8) return r;
  double mean = 0.0;
  for (size_t i = 0; i < win; ++i) mean += static_cast<double>(buf[i]);
  mean /= static_cast<double>(win);
  double energy = 0.0;
  for (size_t i = 0; i < win; ++i) {
    const double d = static_cast<double>(buf[i]) - mean;
    buf[i] = static_cast<float>(d);
    energy += d * d;
  }
  if (energy <= 1e-3) return r;
  const int minLag = std::max(2, static_cast<int>(sr / 2100.0));
  const int maxLag = std::min(static_cast<int>(win / 2) - 1, static_cast<int>(sr / (bass ? 20.0 : 50.0)));
  if (maxLag <= minLag + 2) return r;
  if (static_cast<int>(acWork.size()) <= maxLag + 2) acWork.resize(static_cast<size_t>(maxLag + 4), 0.0);
  const int stride = bass ? 4 : 2;
  // McLeod Normalized Square Difference Function (NSDF): exact +1.0 at true period T regardless of cycle truncation.
  auto nsdf = [&](int lag) {
    double num = 0.0, e1 = 0.0, e2 = 0.0;
    for (size_t i = 0; i + static_cast<size_t>(lag) < win; i += static_cast<size_t>(stride)) {
      const double s0 = static_cast<double>(buf[i]);
      const double s1 = static_cast<double>(buf[i + static_cast<size_t>(lag)]);
      num += s0 * s1;
      e1 += s0 * s0;
      e2 += s1 * s1;
    }
    const double den = e1 + e2;
    return den > 1e-12 ? (2.0 * num) / den : 0.0;
  };
  // Leave the zero-lag main lobe (first negative crossing) before searching for the period peak.
  int firstNeg = 1;
  while (firstNeg < maxLag && nsdf(firstNeg) > 0.0) ++firstNeg;
  const int searchStart = std::max(minLag, firstNeg);
  double globalBest = -1e30;
  for (int lag = searchStart; lag <= maxLag; ++lag) {
    const double v = nsdf(lag);
    acWork[static_cast<size_t>(lag)] = v;
    if (v > globalBest) globalBest = v;
  }
  // McLeod key-maximum: pick the first strong local maximum (>= 85% of global peak) to avoid octave jumps.
  int bestLag = 0;
  if (globalBest > 0.30) {
    const double thresh = globalBest * 0.85;
    for (int lag = searchStart + 1; lag < maxLag; ++lag) {
      const double v = acWork[static_cast<size_t>(lag)];
      if (v >= thresh && v >= acWork[static_cast<size_t>(lag - 1)] && v >= acWork[static_cast<size_t>(lag + 1)]) {
        bestLag = lag;
        break;
      }
    }
  }
  if (bestLag > searchStart && bestLag < maxLag) {
    const double ym = acWork[static_cast<size_t>(bestLag - 1)];
    const double y0 = acWork[static_cast<size_t>(bestLag)];
    const double yp = acWork[static_cast<size_t>(bestLag + 1)];
    const double den = ym - 2.0 * y0 + yp;
    const double delta = std::fabs(den) > 1e-12 ? std::clamp(0.5 * (ym - yp) / den, -0.5, 0.5) : 0.0;
    const double exactLag = static_cast<double>(bestLag) + delta;
    if (exactLag > 1.0 && sr / exactLag <= 2050.0) {
      r.hz = sr / exactLag;
      r.lagMs = exactLag * 1000.0 / sr;
      // Sample NSDF curve across 0 .. 2.2 * exactLag for the autocorrelation detector monitor.
      const double maxShowLag = std::min(static_cast<double>(maxLag), std::max(exactLag * 2.2, sr * 0.004));
      r.acMaxMs = static_cast<float>(maxShowLag * 1000.0 / sr);
      for (int p = 0; p < nPts; ++p) {
        const int lg = static_cast<int>(std::lround(maxShowLag * static_cast<double>(p) / static_cast<double>(nPts - 1)));
        const double cvVal = (lg >= searchStart && lg <= maxLag) ? acWork[static_cast<size_t>(lg)] : nsdf(lg);
        acCurve[p] = static_cast<float>(std::clamp(cvVal, -1.0, 1.0));
      }
      r.acValid = true;
    }
  }
  return r;
}

}  // namespace gl::tuner
