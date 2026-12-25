// Gridline — K-259 (GitHub #58): clean-room offline Audio-to-MIDI engine. See AudioToMidi.h.
#include "AudioToMidi.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <numeric>
#include "../core/ClipRate.h"
#include "../core/NoteTools.h"
#include "../core/PluginInfo.h"
#include "../core/PluginParams.h"
#include "ClipSource.h"
#include "Dsp.h"
#include "../core/ClampSafe.h"

namespace gl::a2m {

namespace fs = std::filesystem;

namespace {

using cplx = std::complex<double>;
constexpr double kTwoPi = dsp::kTwoPi;
constexpr int kWaveBins = 320;

bool isCancelled(const std::atomic<bool>* cancel) { return cancel && cancel->load(std::memory_order_relaxed); }

int nextPow2(int v) {
  int n = 1;
  while (n < v && n < (1 << 24)) n <<= 1;
  return n;
}

// Self-contained radix-2 iterative Cooley-Tukey FFT (offline only).
class Fft {
 public:
  explicit Fft(int n) : n_(n), rev_(static_cast<size_t>(n)), tw_(static_cast<size_t>(n / 2)) {
    int bits = 0;
    while ((1 << bits) < n_) ++bits;
    for (int i = 0; i < n_; ++i) {
      int r = 0;
      for (int b = 0; b < bits; ++b) r = (r << 1) | ((i >> b) & 1);
      rev_[static_cast<size_t>(i)] = r;
    }
    for (int k = 0; k < n_ / 2; ++k) {
      const double a = -kTwoPi * static_cast<double>(k) / static_cast<double>(n_);
      tw_[static_cast<size_t>(k)] = cplx(std::cos(a), std::sin(a));
    }
  }

  int size() const { return n_; }

  void forward(std::vector<cplx>& a) const { run(a, false); }
  void inverse(std::vector<cplx>& a) const { run(a, true); }

 private:
  void run(std::vector<cplx>& a, bool inv) const {
    for (int i = 0; i < n_; ++i) {
      const int j = rev_[static_cast<size_t>(i)];
      if (i < j) std::swap(a[static_cast<size_t>(i)], a[static_cast<size_t>(j)]);
    }
    for (int len = 2; len <= n_; len <<= 1) {
      const int half = len >> 1;
      const int step = n_ / len;
      for (int i = 0; i < n_; i += len) {
        for (int k = 0; k < half; ++k) {
          cplx w = tw_[static_cast<size_t>(k * step)];
          if (inv) w = std::conj(w);
          const cplx u = a[static_cast<size_t>(i + k)];
          const cplx v = a[static_cast<size_t>(i + k + half)] * w;
          a[static_cast<size_t>(i + k)] = u + v;
          a[static_cast<size_t>(i + k + half)] = u - v;
        }
      }
    }
    if (inv) {
      const double scale = 1.0 / static_cast<double>(n_);
      for (cplx& v : a) v *= scale;
    }
  }

  int n_ = 0;
  std::vector<int> rev_;
  std::vector<cplx> tw_;
};

std::vector<double> makeHann(int n) {
  std::vector<double> w(static_cast<size_t>(n), 0.0);
  if (n <= 1) return w;
  for (int i = 0; i < n; ++i) w[static_cast<size_t>(i)] = 0.5 * (1.0 - std::cos(kTwoPi * static_cast<double>(i) / static_cast<double>(n)));
  return w;
}

double freqToMidi(double hz) {
  if (hz <= 0.0) return -1.0;
  return 69.0 + 12.0 * std::log2(hz / 440.0);
}

double medianOf(std::vector<double>& v) {
  if (v.empty()) return 0.0;
  const size_t mid = v.size() / 2;
  std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(mid), v.end());
  return v[mid];
}

// Builds a compact min/max peak and RMS waveform summary for UI preview rendering.
void buildWavePreview(const std::vector<float>& clean, std::vector<float>& outMin, std::vector<float>& outMax,
                      std::vector<float>& outRms) {
  outMin.assign(static_cast<size_t>(kWaveBins), 0.0f);
  outMax.assign(static_cast<size_t>(kWaveBins), 0.0f);
  outRms.assign(static_cast<size_t>(kWaveBins), 0.0f);
  if (clean.empty()) return;
  float peak = 0.0f;
  for (float v : clean) peak = std::max(peak, std::fabs(v));
  const float inv = peak > 1e-6f ? 1.0f / peak : 1.0f;
  const size_t n = clean.size();
  for (int b = 0; b < kWaveBins; ++b) {
    const size_t i0 = (static_cast<size_t>(b) * n) / static_cast<size_t>(kWaveBins);
    const size_t i1 = std::min(n, std::max(i0 + 1, ((static_cast<size_t>(b + 1) * n) / static_cast<size_t>(kWaveBins))));
    float lo = 0.0f, hi = 0.0f;
    double sqSum = 0.0;
    const size_t cnt = i1 > i0 ? (i1 - i0) : 0;
    for (size_t i = i0; i < i1; ++i) {
      const float v = clean[i] * inv;
      lo = std::min(lo, v);
      hi = std::max(hi, v);
      sqSum += static_cast<double>(v) * static_cast<double>(v);
    }
    const float cLo = std::clamp(lo, -1.0f, 1.0f);
    const float cHi = std::clamp(hi, -1.0f, 1.0f);
    const float rms = cnt > 0 ? static_cast<float>(std::sqrt(sqSum / static_cast<double>(cnt))) : 0.0f;
    const float envPeak = std::max(std::fabs(cLo), std::fabs(cHi));
    outMin[static_cast<size_t>(b)] = cLo;
    outMax[static_cast<size_t>(b)] = cHi;
    outRms[static_cast<size_t>(b)] = gl::clampSafe(rms, 0.0f, envPeak);
  }
}

// Sanitises input audio (replaces NaN/Inf, clamps extreme values, strips DC)
// and computes global peak amplitude.
std::vector<float> preprocessMono(const float* src, size_t frames, double sampleRate, double& outPeak) {
  outPeak = 0.0;
  std::vector<float> x(frames, 0.0f);
  if (!src || frames == 0) return x;
  double sum = 0.0;
  for (size_t i = 0; i < frames; ++i) {
    float v = src[i];
    if (!std::isfinite(v)) v = 0.0f;
    v = std::clamp(v, -64.0f, 64.0f);
    x[i] = v;
    sum += static_cast<double>(v);
  }
  const double mean = sum / static_cast<double>(frames);
  for (size_t i = 0; i < frames; ++i) x[i] = static_cast<float>(static_cast<double>(x[i]) - mean);

  // Gentle 1-pole DC blocker (~18 Hz) to eliminate slow drift without altering bass fundamentals.
  const double r = std::exp(-kTwoPi * 18.0 / std::max(1000.0, sampleRate));
  double x1 = 0.0, y1 = 0.0;
  for (size_t i = 0; i < frames; ++i) {
    const double cur = static_cast<double>(x[i]);
    const double y = cur - x1 + r * y1;
    x1 = cur;
    y1 = std::fabs(y) < 1e-24 ? 0.0 : y;
    x[i] = static_cast<float>(y1);
    outPeak = std::max(outPeak, std::fabs(y1));
  }
  return x;
}

// Maps per-note loudness to MIDI velocity [1..127], preserving monotonic ordering.
int mapVelocity(double level, double maxLevel) {
  if (!(level > 0.0) || !(maxLevel > 0.0)) return 80;
  const double rel = std::clamp(level / maxLevel, 0.0, 1.0);
  const double absDb = dsp::gainToDb(maxLevel);
  const double absFactor = std::clamp((absDb + 42.0) / 36.0, 0.0, 1.0);
  const double peakVel = 48.0 + 74.0 * absFactor;  // 48..122
  const double v = 22.0 + (peakVel - 22.0) * std::pow(rel, 0.65);
  return std::clamp(static_cast<int>(std::lround(v)), 1, 127);
}

// Per-frame short-window RMS centred on frame k * hop.
std::vector<double> computeFrameRms(const std::vector<float>& x, int hop, int halfWin, size_t numFrames, double& maxRms) {
  std::vector<double> rms(numFrames, 0.0);
  maxRms = 0.0;
  const int64_t n = static_cast<int64_t>(x.size());
  for (size_t k = 0; k < numFrames; ++k) {
    const int64_t c = static_cast<int64_t>(k) * hop;
    const int64_t a = std::max<int64_t>(0, c - halfWin);
    const int64_t b = std::min<int64_t>(n, c + halfWin);
    if (b <= a) continue;
    double acc = 0.0;
    for (int64_t i = a; i < b; ++i) {
      const double v = static_cast<double>(x[static_cast<size_t>(i)]);
      acc += v * v;
    }
    const double r = std::sqrt(acc / static_cast<double>(b - a));
    rms[k] = r;
    maxRms = std::max(maxRms, r);
  }
  return rms;
}

// Log-compressed positive spectral flux per frame (for onset detection).
std::vector<double> computeSpectralFlux(const std::vector<float>& x, int nfft, int hop, size_t numFrames, bool hiWeight,
                                        const std::atomic<bool>* cancel) {
  std::vector<double> flux(numFrames, 0.0);
  const Fft fft(nfft);
  const std::vector<double> win = makeHann(nfft);
  const int bins = nfft / 2;
  std::vector<double> prev(static_cast<size_t>(bins), 0.0);
  std::vector<cplx> buf(static_cast<size_t>(nfft));
  const int64_t n = static_cast<int64_t>(x.size());
  const double invN = 1.0 / static_cast<double>(nfft);

  for (size_t k = 0; k < numFrames; ++k) {
    if ((k & 31) == 0 && isCancelled(cancel)) return flux;
    const int64_t c0 = static_cast<int64_t>(k) * hop - nfft / 2;
    for (int i = 0; i < nfft; ++i) {
      const int64_t idx = c0 + i;
      const double v = (idx >= 0 && idx < n) ? static_cast<double>(x[static_cast<size_t>(idx)]) * win[static_cast<size_t>(i)] : 0.0;
      buf[static_cast<size_t>(i)] = cplx(v, 0.0);
    }
    fft.forward(buf);
    double sum = 0.0;
    for (int b = 1; b < bins; ++b) {
      const double mag = std::abs(buf[static_cast<size_t>(b)]) * invN;
      const double lm = std::log1p(120.0 * mag);
      const double diff = lm - prev[static_cast<size_t>(b)];
      if (diff > 0.0) {
        const double w = hiWeight ? (1.0 + 0.8 * static_cast<double>(b) / static_cast<double>(bins)) : 1.0;
        sum += diff * w;
      }
      prev[static_cast<size_t>(b)] = lm;
    }
    flux[k] = sum;
  }
  return flux;
}

// Refines a rough onset sample backwards to the true attack start via short RMS rise.
int64_t refineOnsetSample(const std::vector<float>& x, int64_t approxSample, int64_t minSample, double sr) {
  const int64_t n = static_cast<int64_t>(x.size());
  if (n <= 0) return 0;
  const int64_t lookBack = static_cast<int64_t>(std::llround(sr * 0.018));
  const int64_t lookAhead = static_cast<int64_t>(std::llround(sr * 0.014));
  const int64_t s0 = std::max<int64_t>(std::max<int64_t>(0, minSample), approxSample - lookBack);
  const int64_t s1 = std::min<int64_t>(n, approxSample + lookAhead);
  const int E = std::max(16, static_cast<int>(std::llround(sr * 0.0012)));
  if (s1 - s0 < 2 * E) return gl::clampSafe<int64_t>(approxSample, std::max<int64_t>(0, minSample), n - 1);

  const size_t len = static_cast<size_t>(s1 - s0);
  std::vector<double> env(len, 0.0);
  double acc = 0.0;
  for (size_t i = 0; i < len; ++i) {
    const double v = static_cast<double>(x[static_cast<size_t>(s0) + i]);
    acc += v * v;
    if (static_cast<int>(i) >= E) {
      const double o = static_cast<double>(x[static_cast<size_t>(s0) + i - static_cast<size_t>(E)]);
      acc -= o * o;
    }
    env[i] = std::sqrt(std::max(0.0, acc) / static_cast<double>(E));
  }
  const size_t pk = static_cast<size_t>(std::max_element(env.begin(), env.end()) - env.begin());
  const double base = *std::min_element(env.begin(), env.begin() + static_cast<std::ptrdiff_t>(pk) + 1);
  const double thr = base + 0.14 * (env[pk] - base);
  size_t on = pk;
  while (on > 0 && env[on] > thr) --on;
  if (on < pk && env[on] < thr) ++on;
  int64_t pos = s0 + static_cast<int64_t>(on);
  for (int64_t i = std::max(s0, pos - E); i <= pos; ++i) {
    if (std::fabs(static_cast<double>(x[static_cast<size_t>(i)])) >= thr * 0.45) {
      pos = i;
      break;
    }
  }
  return gl::clampSafe<int64_t>(pos, std::max<int64_t>(0, minSample), n - 1);
}

// ============================================================================
// Mode 1: Melody (Monophonic) — FFT-accelerated YIN + Flux Onsets
// ============================================================================

struct RawNote {
  double startSec = 0.0;
  double endSec = 0.0;
  int pitch = 60;
  int fine = 0;  // cents
  double level = 0.0;
  std::vector<std::pair<double, double>> pitchTrack;  // (relSec, semisFromPitch)
};

// FFT-accelerated exact YIN pitch estimator for one analysis frame.
struct YinWorkspace {
  int M = 0;
  int tauMin = 2;
  int tauMax = 1024;
  int W = 0;
  Fft fft;
  std::vector<cplx> A, B;
  std::vector<double> sq, d, dn;

  YinWorkspace(double sr, int minPitch, int maxPitch, size_t totalFrames)
      : M(0),
        tauMin(2),
        tauMax(1024),
        W(0),
        fft(initSizes(sr, minPitch, maxPitch, totalFrames, M, tauMin, tauMax, W)) {
    const size_t nfft = static_cast<size_t>(fft.size());
    A.resize(nfft);
    B.resize(nfft);
    sq.resize(static_cast<size_t>(W + 1), 0.0);
    d.resize(static_cast<size_t>(tauMax + 1), 0.0);
    dn.resize(static_cast<size_t>(tauMax + 1), 1.0);
  }

  static int initSizes(double sr, int minPitch, int maxPitch, size_t totalFrames, int& outM, int& outTauMin, int& outTauMax, int& outW) {
    const double minHz = std::max(27.5, midiToFreq(std::clamp(minPitch - 1, 12, 115)));
    const double maxHz = std::min(sr * 0.42, midiToFreq(std::clamp(maxPitch + 1, 24, 127)));
    outTauMin = std::max(2, static_cast<int>(std::floor(sr / std::max(minHz + 1.0, maxHz))) - 1);
    outTauMax = gl::clampSafe(static_cast<int>(std::ceil(sr / minHz)) + 2, outTauMin + 4, 2048);
    if (totalFrames > 0 && static_cast<int>(totalFrames / 2) - 2 < outTauMax) {
      outTauMax = std::max(outTauMin + 4, static_cast<int>(totalFrames / 2) - 2);
    }
    outM = std::max(std::min(1024, static_cast<int>(std::max<size_t>(64, totalFrames / 2))), outTauMax);
    outW = outM + outTauMax;
    return nextPow2(outW + outM);
  }

  // Runs YIN starting at sample `s0` (zero-pads safely past buffer bounds).
  double estimate(const std::vector<float>& x, int64_t s0, double sr, double threshold, double& outConf) {
    outConf = 0.0;
    if (tauMax <= tauMin + 2 || M < 16) return 0.0;
    const int64_t n = static_cast<int64_t>(x.size());
    const int nfft = fft.size();

    sq[0] = 0.0;
    for (int i = 0; i < W; ++i) {
      const int64_t idx = s0 + i;
      const double v = (idx >= 0 && idx < n) ? static_cast<double>(x[static_cast<size_t>(idx)]) : 0.0;
      sq[static_cast<size_t>(i + 1)] = sq[static_cast<size_t>(i)] + v * v;
      B[static_cast<size_t>(i)] = cplx(v, 0.0);
      if (i < M) A[static_cast<size_t>(i)] = cplx(v, 0.0);
    }
    if (sq[static_cast<size_t>(M)] < 1e-12) return 0.0;

    for (int i = M; i < nfft; ++i) A[static_cast<size_t>(i)] = cplx(0.0, 0.0);
    for (int i = W; i < nfft; ++i) B[static_cast<size_t>(i)] = cplx(0.0, 0.0);

    fft.forward(A);
    fft.forward(B);
    for (int k = 0; k < nfft; ++k) B[static_cast<size_t>(k)] = std::conj(A[static_cast<size_t>(k)]) * B[static_cast<size_t>(k)];
    fft.inverse(B);

    const double e0 = sq[static_cast<size_t>(M)];
    double run = 0.0;
    dn[0] = 1.0;
    for (int tau = 1; tau <= tauMax; ++tau) {
      const double eTau = sq[static_cast<size_t>(M + tau)] - sq[static_cast<size_t>(tau)];
      const double val = std::max(0.0, e0 + eTau - 2.0 * B[static_cast<size_t>(tau)].real());
      d[static_cast<size_t>(tau)] = val;
      run += val;
      dn[static_cast<size_t>(tau)] = run > 1e-18 ? (val * static_cast<double>(tau) / run) : 1.0;
    }

    int best = -1;
    for (int tau = tauMin; tau < tauMax; ++tau) {
      if (dn[static_cast<size_t>(tau)] < threshold) {
        while (tau + 1 < tauMax && dn[static_cast<size_t>(tau + 1)] < dn[static_cast<size_t>(tau)]) ++tau;
        best = tau;
        break;
      }
    }
    if (best < 0) {
      double bestVal = 1e9;
      for (int tau = tauMin; tau < tauMax; ++tau) {
        if (dn[static_cast<size_t>(tau)] < bestVal) {
          bestVal = dn[static_cast<size_t>(tau)];
          best = tau;
        }
      }
      if (best < 0 || bestVal > std::min(0.42, threshold + 0.16)) return 0.0;
    }

    outConf = std::clamp(1.0 - dn[static_cast<size_t>(best)], 0.0, 1.0);
    double refinedTau = static_cast<double>(best);
    if (best > 1 && best < tauMax) {
      const double y0 = dn[static_cast<size_t>(best - 1)];
      const double y1 = dn[static_cast<size_t>(best)];
      const double y2 = dn[static_cast<size_t>(best + 1)];
      const double den = y0 - 2.0 * y1 + y2;
      if (std::fabs(den) > 1e-12) refinedTau += std::clamp(0.5 * (y0 - y2) / den, -0.5, 0.5);
    }
    return refinedTau > 0.0 ? sr / refinedTau : 0.0;
  }
};

std::vector<RawNote> analyzeMelody(const std::vector<float>& x, double sr, const Options& opts, const std::atomic<bool>* cancel) {
  std::vector<RawNote> out;
  const size_t n = x.size();
  const int hop = std::max(64, static_cast<int>(std::lround(sr * 0.0058)));  // ~256 at 44.1 kHz
  const size_t numFrames = (n + static_cast<size_t>(hop) - 1) / static_cast<size_t>(hop);
  if (numFrames < 2) return out;

  const double sens = std::clamp(static_cast<double>(opts.sensitivity), 0.0, 1.0);
  const int halfRms = std::max(32, static_cast<int>(std::lround(sr * 0.005)));  // +-5 ms short envelope
  double maxRms = 0.0;
  const std::vector<double> rms = computeFrameRms(x, hop, halfRms, numFrames, maxRms);
  if (maxRms < 1e-5) return out;

  // Exponential dB-linear gate: -18 dB at sens=0 .. -46 dB at sens=1 (at 0.65: -36.2 dB).
  const double gateDb = -18.0 - 28.0 * sens;
  const double rmsFloor = std::max(5e-4, maxRms * dsp::dbToGain(gateDb));

  // Spectral flux for detecting repeated same-pitch re-articulations.
  const int fluxFft = sr >= 32000.0 ? 1024 : 512;
  const std::vector<double> flux = computeSpectralFlux(x, fluxFft, hop, numFrames, false, cancel);
  if (isCancelled(cancel)) return out;
  const double maxFlux = *std::max_element(flux.begin(), flux.end());

  std::vector<bool> fluxOnset(numFrames, false);
  if (maxFlux > 1e-9) {
    const double delta = maxFlux * (0.34 - 0.24 * sens);
    const int minGapF = std::max(3, static_cast<int>(std::lround(sr * 0.055 / static_cast<double>(hop))));
    int lastOn = -minGapF * 2;
    for (size_t k = 2; k + 2 < numFrames; ++k) {
      if (rms[k] < rmsFloor && rms[k + 1] < rmsFloor) continue;
      const double v = flux[k];
      bool isMax = true;
      for (size_t j = (k > 3 ? k - 3 : 0); j <= std::min(numFrames - 1, k + 3); ++j) {
        if (flux[j] > v) {
          isMax = false;
          break;
        }
      }
      if (!isMax) continue;
      std::vector<double> win;
      for (size_t j = (k > 8 ? k - 8 : 0); j <= std::min(numFrames - 1, k + 8); ++j) win.push_back(flux[j]);
      const double med = medianOf(win);
      // Require genuine re-attack energy rise so sustained vibrato never false-splits.
      const double preRms = std::min(rms[k - 1], rms[k - 2]);
      const double postRms = std::max(rms[k], rms[k + 1]);
      if (v > med * 1.7 + delta && postRms > preRms * 1.18 && static_cast<int>(k) - lastOn >= minGapF) {
        fluxOnset[k] = true;
        lastOn = static_cast<int>(k);
      }
    }
  }

  const int loPitch = std::clamp(std::min(opts.minPitch, opts.maxPitch), 12, 120);
  const int hiPitch = gl::clampSafe(std::max(opts.minPitch, opts.maxPitch), loPitch, 127);
  YinWorkspace yin(sr, loPitch, hiPitch, n);
  const double yinThresh = 0.14 + 0.10 * sens;  // 0.14 .. 0.24
  const double confMin = 0.56 - 0.18 * sens;    // 0.56 .. 0.38

  std::vector<double> rawMidi(numFrames, -1.0);
  std::vector<double> conf(numFrames, 0.0);
  for (size_t k = 0; k < numFrames; ++k) {
    if ((k & 15) == 0 && isCancelled(cancel)) return out;
    if (rms[k] < rmsFloor) continue;
    const int64_t center = static_cast<int64_t>(k) * hop;
    // Near a silence->sound onset, align YIN window forward so the note attack isn't blurred by leading silence.
    const bool nearRise = (k == 0) || (rms[k - 1] < rmsFloor * 0.9) || (k >= 2 && rms[k - 2] < rmsFloor * 0.9);
    int64_t s0 = nearRise ? center : (center - yin.M / 2);
    if (static_cast<int64_t>(n) >= yin.W) s0 = gl::clampSafe<int64_t>(s0, 0, static_cast<int64_t>(n) - yin.W);
    else s0 = 0;
    double c = 0.0;
    const double hz = yin.estimate(x, s0, sr, yinThresh, c);
    if (hz > 0.0 && c >= confMin) {
      const double m = freqToMidi(hz);
      if (m >= static_cast<double>(loPitch) - 0.6 && m <= static_cast<double>(hiPitch) + 0.6) {
        rawMidi[k] = m;
        conf[k] = c;
      }
    }
  }

  // 5-frame median smoothing over voiced frames (bridges 1-frame dropouts and removes attack glitches).
  std::vector<double> smoothMidi(numFrames, -1.0);
  for (size_t k = 0; k < numFrames; ++k) {
    if (rms[k] < rmsFloor) continue;
    std::vector<double> win;
    for (size_t j = (k > 2 ? k - 2 : 0); j <= std::min(numFrames - 1, k + 2); ++j) {
      if (rawMidi[j] >= 0.0) win.push_back(rawMidi[j]);
    }
    if (win.size() >= 2 || (win.size() == 1 && rawMidi[k] >= 0.0)) smoothMidi[k] = medianOf(win);
  }

  // Segment voiced frames into discrete notes.
  struct Seg {
    size_t f0 = 0;
    size_t f1 = 0;  // exclusive
  };
  std::vector<Seg> segs;
  const int stableConfirm = 3;  // require >=3 frames (~17 ms) at a new semitone before splitting
  bool inNote = false;
  size_t curStart = 0;
  int curSemi = -1;
  int unvoicedRun = 0;

  for (size_t k = 0; k < numFrames; ++k) {
    const bool voiced = smoothMidi[k] >= 0.0 && rms[k] >= rmsFloor;
    if (!inNote) {
      if (voiced) {
        inNote = true;
        curStart = k;
        curSemi = static_cast<int>(std::lround(smoothMidi[k]));
        unvoicedRun = 0;
      }
      continue;
    }

    if (!voiced) {
      ++unvoicedRun;
      if (unvoicedRun >= 2) {
        const size_t endF = k + 1 - static_cast<size_t>(unvoicedRun);
        if (endF > curStart) segs.push_back({curStart, endF});
        inNote = false;
        curSemi = -1;
        unvoicedRun = 0;
      }
      continue;
    }

    unvoicedRun = 0;
    const int semi = static_cast<int>(std::lround(smoothMidi[k]));

    // Check for pitch change held for at least `stableConfirm` frames.
    bool pitchSplit = false;
    if (semi != curSemi) {
      int match = 0;
      for (size_t j = k; j < std::min(numFrames, k + static_cast<size_t>(stableConfirm)); ++j) {
        if (smoothMidi[j] >= 0.0 && static_cast<int>(std::lround(smoothMidi[j])) == semi) ++match;
      }
      if (match >= stableConfirm) pitchSplit = true;
    }

    // Check for repeated-note re-articulation via flux onset.
    const bool reartic = !pitchSplit && fluxOnset[k] && (k >= curStart + 6);
    if (pitchSplit || reartic) {
      if (k > curStart) segs.push_back({curStart, k});
      curStart = k;
      curSemi = semi;
    }
  }
  if (inNote) {
    const size_t endF = numFrames - static_cast<size_t>(unvoicedRun);
    if (endF > curStart) segs.push_back({curStart, endF});
  }

  // Refine timings, compute median pitch, velocity, and optional fine-pitch/vibrato curve.
  int64_t prevEndSample = 0;
  for (const Seg& sg : segs) {
    if (sg.f1 <= sg.f0) continue;
    int64_t sStart = static_cast<int64_t>(sg.f0) * hop;
    const int64_t sEnd = std::min<int64_t>(static_cast<int64_t>(n), static_cast<int64_t>(sg.f1) * hop);
    if (sg.f0 == 0 || rms[sg.f0 - 1] < rmsFloor || fluxOnset[sg.f0]) {
      sStart = refineOnsetSample(x, sStart, prevEndSample, sr);
    }
    if (sEnd <= sStart + 32) continue;

    // Collect stable interior pitch estimates (skip brief attack/release transients when long enough).
    const size_t lenF = sg.f1 - sg.f0;
    const size_t trimA = lenF >= 8 ? lenF / 7 : 0;
    const size_t trimB = lenF >= 8 ? lenF / 10 : 0;
    std::vector<double> pitches;
    pitches.reserve(lenF);
    for (size_t k = sg.f0 + trimA; k + trimB < sg.f1; ++k) {
      if (rawMidi[k] >= 0.0) pitches.push_back(rawMidi[k]);
      else if (smoothMidi[k] >= 0.0) pitches.push_back(smoothMidi[k]);
    }
    if (pitches.empty()) {
      for (size_t k = sg.f0; k < sg.f1; ++k)
        if (smoothMidi[k] >= 0.0) pitches.push_back(smoothMidi[k]);
    }
    if (pitches.empty()) continue;

    const double medMidi = medianOf(pitches);
    const int midi = gl::clampSafe(static_cast<int>(std::lround(medMidi)), loPitch, hiPitch);

    // Note RMS loudness over its audio span.
    double acc = 0.0;
    for (int64_t i = sStart; i < sEnd; ++i) {
      const double v = static_cast<double>(x[static_cast<size_t>(i)]);
      acc += v * v;
    }
    const double noteRms = std::sqrt(acc / static_cast<double>(sEnd - sStart));

    RawNote rn;
    rn.startSec = static_cast<double>(sStart) / sr;
    rn.endSec = static_cast<double>(sEnd) / sr;
    rn.pitch = midi;
    rn.level = noteRms;
    if (opts.captureFinePitch) {
      rn.fine = std::clamp(static_cast<int>(std::lround((medMidi - static_cast<double>(midi)) * 100.0)), -50, 50);
      // Record pitch deviation contour if vibrato / scoop exceeds 15 cents.
      double maxDev = 0.0;
      for (size_t k = sg.f0; k < sg.f1; ++k) {
        if (smoothMidi[k] >= 0.0) maxDev = std::max(maxDev, std::fabs(smoothMidi[k] - medMidi));
      }
      if (maxDev >= 0.15 && lenF >= 6) {
        const size_t step = std::max<size_t>(1, lenF / 16);
        for (size_t k = sg.f0; k < sg.f1; k += step) {
          if (smoothMidi[k] >= 0.0) {
            const double relSec = std::max(0.0, static_cast<double>(static_cast<int64_t>(k) * hop - sStart) / sr);
            const double semis = std::clamp(smoothMidi[k] - static_cast<double>(midi), -12.0, 12.0);
            rn.pitchTrack.emplace_back(relSec, semis);
          }
        }
      }
    }
    out.push_back(std::move(rn));
    prevEndSample = sEnd;
  }
  return out;
}

// ============================================================================
// Mode 2: Chords (Polyphonic) — Log-Freq Spectral Salience + Harmonic Subtraction
// ============================================================================

// Evaluates interpolated peak magnitude near `hz` inside a ±0.38-semitone tolerance band.
double samplePeakNearHz(const std::vector<double>& spec, double hz, double sr, int nfft, int* outBin = nullptr) {
  const int maxBin = static_cast<int>(spec.size()) - 1;
  const double fb = hz * static_cast<double>(nfft) / sr;
  if (fb < 1.0 || fb >= static_cast<double>(maxBin)) {
    if (outBin) *outBin = -1;
    return 0.0;
  }
  // ±0.38 semitones (~2.2%) tolerance, at least 1 bin.
  const int rad = std::max(1, static_cast<int>(std::ceil(fb * 0.022)));
  const int b0 = std::max(1, static_cast<int>(std::floor(fb)) - rad);
  const int b1 = std::min(maxBin - 1, static_cast<int>(std::ceil(fb)) + rad);
  int best = b0;
  double bestVal = spec[static_cast<size_t>(b0)];
  for (int b = b0 + 1; b <= b1; ++b) {
    if (spec[static_cast<size_t>(b)] > bestVal) {
      bestVal = spec[static_cast<size_t>(b)];
      best = b;
    }
  }
  if (outBin) *outBin = best;
  // Parabolic peak height refinement when `best` is a strict local peak.
  if (best > 1 && best < maxBin - 1 && bestVal >= spec[static_cast<size_t>(best - 1)] && bestVal >= spec[static_cast<size_t>(best + 1)]) {
    const double y0 = spec[static_cast<size_t>(best - 1)];
    const double y1 = bestVal;
    const double y2 = spec[static_cast<size_t>(best + 1)];
    const double den = y0 - 2.0 * y1 + y2;
    if (std::fabs(den) > 1e-12) {
      const double p = std::clamp(0.5 * (y0 - y2) / den, -0.5, 0.5);
      return std::max(bestVal, y1 - 0.25 * (y0 - y2) * p);
    }
  }
  return bestVal;
}

// Subtracts a Hann-windowed spectral peak centred at bin `peakBin` with amplitude `amount`.
void subtractSpectralPeak(std::vector<double>& residual, int peakBin, double amount) {
  if (peakBin <= 0 || amount <= 0.0) return;
  const int maxBin = static_cast<int>(residual.size()) - 1;
  // Hann main-lobe magnitude profile at bin offsets 0, ±1, ±2: [1.0, 0.55, 0.12].
  static constexpr double kLobe[3] = {1.0, 0.58, 0.14};
  for (int d = -2; d <= 2; ++d) {
    const int b = peakBin + d;
    if (b < 1 || b >= maxBin) continue;
    const double sub = amount * kLobe[std::abs(d)];
    residual[static_cast<size_t>(b)] = std::max(0.0, residual[static_cast<size_t>(b)] - sub);
  }
}

std::vector<RawNote> analyzeChords(const std::vector<float>& x, double sr, const Options& opts, const std::atomic<bool>* cancel) {
  std::vector<RawNote> out;
  const size_t n = x.size();
  const int nfft = sr >= 32000.0 ? 8192 : 4096;
  const int hop = nfft / 8;  // 1024 at 44.1 kHz (~23.2 ms)
  const size_t numFrames = std::max<size_t>(1, (n + static_cast<size_t>(hop) - 1) / static_cast<size_t>(hop));

  const double sens = std::clamp(static_cast<double>(opts.sensitivity), 0.0, 1.0);
  double maxRms = 0.0;
  const std::vector<double> rms = computeFrameRms(x, hop, hop / 2, numFrames, maxRms);
  if (maxRms < 1e-5) return out;

  const double gateDb = -20.0 - 26.0 * sens;
  const double rmsFloor = std::max(5e-4, maxRms * dsp::dbToGain(gateDb));

  // Detect strong chord re-articulations via spectral flux.
  const std::vector<double> flux = computeSpectralFlux(x, sr >= 32000.0 ? 2048 : 1024, hop, numFrames, false, cancel);
  if (isCancelled(cancel)) return out;
  const double maxFlux = *std::max_element(flux.begin(), flux.end());
  std::vector<bool> chordOnset(numFrames, false);
  if (maxFlux > 1e-9) {
    const double delta = maxFlux * (0.38 - 0.20 * sens);
    const int minGapF = std::max(2, static_cast<int>(std::lround(sr * 0.08 / static_cast<double>(hop))));
    int lastOn = -minGapF * 2;
    for (size_t k = 1; k + 1 < numFrames; ++k) {
      if (rms[k] < rmsFloor) continue;
      if (flux[k] >= flux[k - 1] && flux[k] >= flux[k + 1] && flux[k] > delta && static_cast<int>(k) - lastOn >= minGapF) {
        std::vector<double> win;
        for (size_t j = (k > 5 ? k - 5 : 0); j <= std::min(numFrames - 1, k + 5); ++j) win.push_back(flux[j]);
        if (flux[k] > medianOf(win) * 1.9 + delta * 0.4) {
          chordOnset[k] = true;
          lastOn = static_cast<int>(k);
        }
      }
    }
  }

  const int loPitch = std::clamp(std::min(opts.minPitch, opts.maxPitch), 24, 115);
  const int hiPitch = gl::clampSafe(std::max(opts.minPitch, opts.maxPitch), loPitch, 120);
  const int bins = nfft / 2;
  const Fft fft(nfft);
  const std::vector<double> win = makeHann(nfft);
  const double invNorm = 4.0 / static_cast<double>(nfft);  // Hann coherent gain normalisation (~1.0 for unit sine)

  std::vector<cplx> buf(static_cast<size_t>(nfft));
  std::vector<double> mag(static_cast<size_t>(bins), 0.0);
  std::vector<double> residual(static_cast<size_t>(bins), 0.0);

  // Per-frame active pitch amplitude matrix: activeAmp[frame * 128 + pitch].
  std::vector<float> activeAmp(numFrames * 128, 0.0f);
  constexpr int kMaxVoices = 6;
  const double stopRatio = 0.46 - 0.30 * sens;   // 0.46 .. 0.16 of frame peak salience
  const double fundFloor = 0.24 - 0.15 * sens;   // 0.24 .. 0.09 of frame peak spectrum

  for (size_t k = 0; k < numFrames; ++k) {
    if ((k & 7) == 0 && isCancelled(cancel)) return out;
    if (rms[k] < rmsFloor) continue;

    // Centre the FFT window inside the active audio without bleeding outside bounds.
    const int64_t center = static_cast<int64_t>(k) * hop;
    const int64_t c0 = (static_cast<int64_t>(n) >= nfft)
                           ? gl::clampSafe<int64_t>(center - nfft / 2, 0, static_cast<int64_t>(n) - nfft)
                           : (center - nfft / 2);
    for (int i = 0; i < nfft; ++i) {
      const int64_t idx = c0 + i;
      const double v = (idx >= 0 && idx < static_cast<int64_t>(n)) ? static_cast<double>(x[static_cast<size_t>(idx)]) * win[static_cast<size_t>(i)] : 0.0;
      buf[static_cast<size_t>(i)] = cplx(v, 0.0);
    }
    fft.forward(buf);

    double framePeakMag = 0.0;
    const int loBin = std::max(1, static_cast<int>(std::floor(midiToFreq(loPitch) * 0.85 * nfft / sr)));
    const int hiBin = std::min(bins - 1, static_cast<int>(std::ceil(midiToFreq(hiPitch) * 1.15 * nfft / sr)));
    for (int b = 0; b < bins; ++b) {
      const double m = std::abs(buf[static_cast<size_t>(b)]) * invNorm;
      mag[static_cast<size_t>(b)] = m;
      residual[static_cast<size_t>(b)] = m;
      if (b >= loBin && b <= hiBin) framePeakMag = std::max(framePeakMag, m);
    }
    if (framePeakMag < rmsFloor * 0.25) continue;

    bool chosen[128] = {};
    double firstSal = 0.0;

    for (int voice = 0; voice < kMaxVoices; ++voice) {
      // Pre-compute fundamental energy E1 for every candidate note so we can enforce semitone local-max.
      double e1Arr[128] = {};
      for (int m = loPitch; m <= hiPitch; ++m) {
        if (!chosen[m]) e1Arr[m] = samplePeakNearHz(residual, midiToFreq(m), sr, nfft);
      }

      int bestPitch = -1;
      double bestSal = 0.0;
      double bestE1 = 0.0;
      for (int m = loPitch; m <= hiPitch; ++m) {
        if (chosen[m]) continue;
        const double e1 = e1Arr[m];
        if (e1 < framePeakMag * fundFloor) continue;
        // Semitone local-peak guard prevents leakage skirts of strong notes from spawning adjacent semitones.
        const double leftE = (m > loPitch) ? e1Arr[m - 1] : 0.0;
        const double rightE = (m < hiPitch) ? e1Arr[m + 1] : 0.0;
        if (e1 < leftE * 0.92 || e1 < rightE * 0.92) continue;

        const double f0 = midiToFreq(m);
        double sal = e1;
        for (int h = 2; h <= 6; ++h) {
          const double fh = f0 * static_cast<double>(h);
          if (fh >= sr * 0.48) break;
          const double eh = samplePeakNearHz(residual, fh, sr, nfft);
          sal += (0.55 / std::pow(static_cast<double>(h), 0.75)) * std::min(eh, e1 * 0.9);
        }
        if (sal > bestSal) {
          bestSal = sal;
          bestPitch = m;
          bestE1 = e1;
        }
      }

      if (bestPitch < 0) break;
      if (voice == 0) {
        firstSal = bestSal;
      } else if (bestSal < firstSal * stopRatio || bestE1 < framePeakMag * fundFloor) {
        break;
      }

      chosen[bestPitch] = true;
      activeAmp[k * 128 + static_cast<size_t>(bestPitch)] = static_cast<float>(bestE1);

      // Subtract the winning note's fundamental and expected harmonic series (2f..8f) from the residual
      // so harmonic overtones cannot be misidentified as separate chord notes.
      const double f0 = midiToFreq(bestPitch);
      for (int h = 1; h <= 8; ++h) {
        const double fh = f0 * static_cast<double>(h);
        if (fh >= sr * 0.48) break;
        int pbin = -1;
        const double pk = samplePeakNearHz(residual, fh, sr, nfft, &pbin);
        if (pbin < 0 || pk <= 0.0) continue;
        const double cap = (h == 1) ? pk : (bestE1 * (1.18 / static_cast<double>(h)));
        subtractSpectralPeak(residual, pbin, std::min(pk, cap));
      }
    }
  }

  // Bridge isolated 1-frame dropouts per pitch and extract continuous polyphonic note spans.
  for (int m = loPitch; m <= hiPitch; ++m) {
    for (size_t k = 1; k + 1 < numFrames; ++k) {
      const float cur = activeAmp[k * 128 + static_cast<size_t>(m)];
      const float prv = activeAmp[(k - 1) * 128 + static_cast<size_t>(m)];
      const float nxt = activeAmp[(k + 1) * 128 + static_cast<size_t>(m)];
      if (cur <= 0.0f && prv > 0.0f && nxt > 0.0f && !chordOnset[k] && rms[k] >= rmsFloor) {
        activeAmp[k * 128 + static_cast<size_t>(m)] = 0.5f * (prv + nxt);
      }
    }

    bool active = false;
    size_t fStart = 0;
    double ampSum = 0.0;
    size_t ampCount = 0;

    auto flush = [&](size_t fEnd) {
      const size_t lenF = fEnd - fStart;
      // Require >= 2 frames unless the entire sample is ultra-short (< 4 frames).
      if (lenF >= 2 || (numFrames < 4 && lenF >= 1)) {
        int64_t s0 = static_cast<int64_t>(fStart) * hop;
        const int64_t s1 = std::min<int64_t>(static_cast<int64_t>(n), static_cast<int64_t>(fEnd) * hop);
        if (fStart == 0 || chordOnset[fStart] || rms[fStart - 1] < rmsFloor) {
          s0 = refineOnsetSample(x, s0, 0, sr);
        }
        if (s1 > s0 + 32) {
          RawNote rn;
          rn.startSec = static_cast<double>(s0) / sr;
          rn.endSec = static_cast<double>(s1) / sr;
          rn.pitch = m;
          rn.level = ampCount > 0 ? (ampSum / static_cast<double>(ampCount)) : 0.5;
          out.push_back(std::move(rn));
        }
      }
      active = false;
      ampSum = 0.0;
      ampCount = 0;
    };

    for (size_t k = 0; k < numFrames; ++k) {
      const float a = activeAmp[k * 128 + static_cast<size_t>(m)];
      if (a > 0.0f) {
        if (!active) {
          active = true;
          fStart = k;
          ampSum = static_cast<double>(a);
          ampCount = 1;
        } else if (chordOnset[k] && k >= fStart + 3) {
          flush(k);
          active = true;
          fStart = k;
          ampSum = static_cast<double>(a);
          ampCount = 1;
        } else {
          ampSum += static_cast<double>(a);
          ++ampCount;
        }
      } else if (active) {
        flush(k);
      }
    }
    if (active) flush(numFrames);
  }

  return out;
}

// ============================================================================
// Mode 3: Rhythm (Drums / Percussive) — Flux Transients + 3-Band Classifier
// ============================================================================

int classifyDrumHit3Band(const std::vector<float>& x, int64_t onsetSample, double sr, const Fft& fft, const std::vector<double>& win) {
  const int nfft = fft.size();
  const int64_t n = static_cast<int64_t>(x.size());
  std::vector<cplx> buf(static_cast<size_t>(nfft));
  for (int i = 0; i < nfft; ++i) {
    const int64_t idx = onsetSample + i;
    const double v = (idx >= 0 && idx < n) ? static_cast<double>(x[static_cast<size_t>(idx)]) * win[static_cast<size_t>(i)] : 0.0;
    buf[static_cast<size_t>(i)] = cplx(v, 0.0);
  }
  fft.forward(buf);

  const int bins = nfft / 2;
  const double binHz = sr / static_cast<double>(nfft);
  double eLow = 0.0, eMid = 0.0, eHigh = 0.0;
  double numCent = 0.0, denCent = 0.0;

  for (int b = 1; b < bins; ++b) {
    const double hz = static_cast<double>(b) * binHz;
    const double mag = std::abs(buf[static_cast<size_t>(b)]);
    const double p = mag * mag;
    numCent += hz * mag;
    denCent += mag;
    if (hz < 220.0) eLow += p;
    else if (hz < 3500.0) eMid += p;
    else eHigh += p;
  }

  const double eTot = eLow + eMid + eHigh;
  const double centroid = denCent > 1e-12 ? (numCent / denCent) : 1000.0;
  if (eTot <= 1e-20) return kRhythmSnarePitch;

  if (eLow / eTot >= 0.45 || centroid < 380.0) return kRhythmKickPitch;
  if (eHigh / eTot >= 0.42 || centroid > 4000.0) return kRhythmHatPitch;
  return kRhythmSnarePitch;
}

std::vector<RawNote> analyzeRhythm(const std::vector<float>& x, double sr, const Options& opts, const std::atomic<bool>* cancel) {
  std::vector<RawNote> out;
  const size_t n = x.size();
  const int nfft = sr >= 32000.0 ? 1024 : 512;
  const int hop = std::max(64, nfft / 8);  // 128 at 44.1 kHz (~2.9 ms)
  const size_t numFrames = (n + static_cast<size_t>(hop) - 1) / static_cast<size_t>(hop);
  if (numFrames < 2) return out;

  const double sens = std::clamp(static_cast<double>(opts.sensitivity), 0.0, 1.0);
  double maxRms = 0.0;
  const std::vector<double> rms = computeFrameRms(x, hop, hop, numFrames, maxRms);
  if (maxRms < 1e-5) return out;

  // Perceptual 3-band normalised spectral flux (Low / Mid / High) so narrowband
  // kicks and snares trigger with the same strength as broadband hi-hats.
  const Fft fluxFft(nfft);
  const std::vector<double> fluxWin = makeHann(nfft);
  const int bins = nfft / 2;
  const double binHz = sr / static_cast<double>(nfft);
  const double invN = 1.0 / static_cast<double>(nfft);
  std::vector<double> prev(static_cast<size_t>(bins), 0.0);
  std::vector<cplx> buf(static_cast<size_t>(nfft));
  std::vector<double> fluxBand[3];
  for (int b = 0; b < 3; ++b) fluxBand[b].assign(numFrames, 0.0);
  double peakBandE[3] = {0.0, 0.0, 0.0};
  const int64_t n64 = static_cast<int64_t>(n);

  for (size_t k = 0; k < numFrames; ++k) {
    if ((k & 31) == 0 && isCancelled(cancel)) return out;
    const int64_t c0 = static_cast<int64_t>(k) * hop - nfft / 2;
    for (int i = 0; i < nfft; ++i) {
      const int64_t idx = c0 + i;
      const double v = (idx >= 0 && idx < n64) ? static_cast<double>(x[static_cast<size_t>(idx)]) * fluxWin[static_cast<size_t>(i)] : 0.0;
      buf[static_cast<size_t>(i)] = cplx(v, 0.0);
    }
    fluxFft.forward(buf);
    double eBand[3] = {0.0, 0.0, 0.0};
    double fBand[3] = {0.0, 0.0, 0.0};
    for (int b = 1; b < bins; ++b) {
      const double mag = std::abs(buf[static_cast<size_t>(b)]) * invN;
      const double lm = std::log1p(120.0 * mag);
      const double diff = std::max(0.0, lm - prev[static_cast<size_t>(b)]);
      prev[static_cast<size_t>(b)] = lm;
      const double hz = static_cast<double>(b) * binHz;
      const int band = (hz < 240.0) ? 0 : (hz < 3500.0 ? 1 : 2);
      fBand[band] += diff;
      eBand[band] += mag * mag;
    }
    for (int band = 0; band < 3; ++band) {
      fluxBand[band][k] = fBand[band];
      peakBandE[band] = std::max(peakBandE[band], eBand[band]);
    }
  }
  if (isCancelled(cancel)) return out;

  const double maxBandE = std::max({peakBandE[0], peakBandE[1], peakBandE[2]});
  std::vector<double> flux(numFrames, 0.0);
  for (int band = 0; band < 3; ++band) {
    if (peakBandE[band] <= maxBandE * 0.005) continue;
    const double mx = *std::max_element(fluxBand[band].begin(), fluxBand[band].end());
    if (mx <= 1e-9) continue;
    for (size_t k = 0; k < numFrames; ++k) flux[k] = std::max(flux[k], fluxBand[band][k] / mx);
  }
  const double maxFlux = *std::max_element(flux.begin(), flux.end());
  if (maxFlux <= 1e-9) return out;

  const double gateDb = -20.0 - 26.0 * sens;
  const double peakFloor = std::max(5e-4, maxRms * dsp::dbToGain(gateDb));
  const double delta = maxFlux * (0.34 - 0.28 * sens);
  const double medMult = 2.1 - 0.85 * sens;

  // Minimum refractory gap between transient peaks (at least 38 ms, respects minNoteLen).
  const double bpm = std::clamp(opts.bpm, 20.0, 400.0);
  const double tempoScale = std::clamp(opts.tempoScale, 0.125, 8.0);
  const double ticksPerSec = (bpm / 60.0) * static_cast<double>(std::max(1, opts.ppq)) * tempoScale;
  const Tick minT = minNoteLenTicks(opts.minNoteLen, opts.ppq, bpm, tempoScale);
  const double minGapSec = std::max(0.038, static_cast<double>(minT) / std::max(1.0, ticksPerSec) * 0.72);
  const int minGapF = std::max(4, static_cast<int>(std::lround(minGapSec * sr / static_cast<double>(hop))));

  std::vector<size_t> peaks;
  int lastPeak = -minGapF * 2;
  for (size_t k = 0; k < numFrames; ++k) {
    const double v = flux[k];
    if (v <= delta) continue;
    bool isMax = true;
    for (size_t j = (k > 4 ? k - 4 : 0); j <= std::min(numFrames - 1, k + 4); ++j) {
      if (flux[j] > v) {
        isMax = false;
        break;
      }
    }
    if (!isMax) continue;
    std::vector<double> win;
    for (size_t j = (k > 10 ? k - 10 : 0); j <= std::min(numFrames - 1, k + 10); ++j) win.push_back(flux[j]);
    const double med = medianOf(win);
    if (v > med * medMult + delta && static_cast<int>(k) - lastPeak >= minGapF) {
      peaks.push_back(k);
      lastPeak = static_cast<int>(k);
    }
  }

  const int classNfft = sr >= 32000.0 ? 1024 : 512;
  const Fft classFft(classNfft);
  const std::vector<double> classWin = makeHann(classNfft);
  const int64_t hitWin = std::max<int64_t>(64, static_cast<int64_t>(std::llround(sr * 0.025)));
  const double defaultHitSec = std::max(0.04, static_cast<double>(std::max<Tick>(1, opts.ppq / 4)) / std::max(1.0, ticksPerSec));

  std::vector<int64_t> refinedOnsets;
  refinedOnsets.reserve(peaks.size());
  int64_t prevOn = -1;
  for (size_t pk : peaks) {
    const int64_t approx = static_cast<int64_t>(pk) * hop;
    const int64_t on = refineOnsetSample(x, approx, prevOn < 0 ? 0 : prevOn + std::max<int64_t>(32, hitWin / 2), sr);
    if (prevOn >= 0 && on - prevOn < static_cast<int64_t>(std::llround(minGapSec * sr * 0.85))) continue;
    // Verify hit peak amplitude exceeds noise floor.
    double hitPeak = 0.0;
    for (int64_t i = on; i < std::min<int64_t>(static_cast<int64_t>(n), on + hitWin); ++i) {
      hitPeak = std::max(hitPeak, std::fabs(static_cast<double>(x[static_cast<size_t>(i)])));
    }
    if (hitPeak < peakFloor) continue;
    refinedOnsets.push_back(on);
    prevOn = on;
  }

  for (size_t i = 0; i < refinedOnsets.size(); ++i) {
    const int64_t on = refinedOnsets[i];
    const double startSec = static_cast<double>(on) / sr;
    double endSec = startSec + defaultHitSec;
    if (i + 1 < refinedOnsets.size()) {
      const double nextSec = static_cast<double>(refinedOnsets[i + 1]) / sr;
      endSec = std::min(endSec, std::max(startSec + 0.015, nextSec));
    }
    endSec = std::min(endSec, static_cast<double>(n) / sr);

    double hitPeak = 0.0;
    for (int64_t j = on; j < std::min<int64_t>(static_cast<int64_t>(n), on + hitWin); ++j) {
      hitPeak = std::max(hitPeak, std::fabs(static_cast<double>(x[static_cast<size_t>(j)])));
    }

    RawNote rn;
    rn.startSec = startSec;
    rn.endSec = std::max(startSec + 0.01, endSec);
    rn.level = hitPeak;
    rn.pitch = opts.rhythmThreeBand ? classifyDrumHit3Band(x, on, sr, classFft, classWin) : std::clamp(opts.rhythmPitch, 0, 127);
    out.push_back(std::move(rn));
  }
  return out;
}

// ============================================================================
// Post-processing: Tick Conversion, Scale Snap, Min-Length Pruning, Quantize
// ============================================================================

std::vector<Note> finalizeNotes(const std::vector<RawNote>& raw, const Options& opts, Tick durationTicks) {
  std::vector<Note> notes;
  if (raw.empty()) return notes;

  const double bpm = std::clamp(opts.bpm, 20.0, 400.0);
  const int ppq = std::max(1, opts.ppq);
  const double tempoScale = std::clamp(opts.tempoScale, 0.125, 8.0);
  const double ticksPerSec = (bpm / 60.0) * static_cast<double>(ppq) * tempoScale;
  const Tick minTicks = minNoteLenTicks(opts.minNoteLen, ppq, bpm, tempoScale);
  const Tick gridTicks = quantizeGridTicks(opts.quantize, ppq);
  const int loPitch = std::clamp(std::min(opts.minPitch, opts.maxPitch), 0, 127);
  const int hiPitch = gl::clampSafe(std::max(opts.minPitch, opts.maxPitch), loPitch, 127);

  double maxLevel = 0.0;
  for (const RawNote& r : raw) maxLevel = std::max(maxLevel, r.level);

  notes.reserve(raw.size());
  for (const RawNote& r : raw) {
    Tick st = std::max<Tick>(0, static_cast<Tick>(std::llround(r.startSec * ticksPerSec)));
    Tick en = std::max<Tick>(st + 1, static_cast<Tick>(std::llround(r.endSec * ticksPerSec)));
    Tick len = en - st;

    // Minimum note length filtering (Rhythm keeps short percussive hits when quantized or free).
    if (opts.mode != Mode::Rhythm && len < minTicks) continue;
    if (opts.mode == Mode::Rhythm && len < std::max<Tick>(1, minTicks / 2)) len = std::max<Tick>(1, minTicks);

    int pitch = std::clamp(r.pitch, 0, 127);
    if (opts.mode != Mode::Rhythm) {
      if (pitch < loPitch || pitch > hiPitch) continue;
      if (opts.scaleIndex > 0) {
        pitch = tools::snapPitchToScale(pitch, ((opts.scaleRoot % 12) + 12) % 12, opts.scaleIndex);
        pitch = gl::clampSafe(pitch, loPitch, hiPitch);
      }
    }

    if (gridTicks > 0) {
      st = std::max<Tick>(0, static_cast<Tick>(std::llround(static_cast<double>(st) / static_cast<double>(gridTicks))) * gridTicks);
      len = std::max<Tick>(gridTicks, static_cast<Tick>(std::llround(static_cast<double>(len) / static_cast<double>(gridTicks))) * gridTicks);
    }
    if (durationTicks > 0 && st >= durationTicks && gridTicks == 0) st = std::max<Tick>(0, durationTicks - 1);

    Note nt(st, std::max<Tick>(1, len), pitch, mapVelocity(r.level, maxLevel));
    if (opts.mode == Mode::Melody && opts.captureFinePitch) {
      nt.fine = r.fine;
      for (const auto& [relSec, semis] : r.pitchTrack) {
        const float relTick = static_cast<float>(relSec * ticksPerSec);
        if (relTick >= 0.0f && relTick <= static_cast<float>(nt.length)) {
          nt.bend.emplace_back(relTick, static_cast<float>(semis));
        }
      }
    }
    notes.push_back(std::move(nt));
  }

  std::sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) {
    if (a.start != b.start) return a.start < b.start;
    if (a.pitch != b.pitch) return a.pitch < b.pitch;
    return a.velocity > b.velocity;
  });

  // Deduplicate simultaneous notes of the exact same pitch (can happen after quantization).
  std::vector<Note> dedup;
  dedup.reserve(notes.size());
  for (Note& nt : notes) {
    if (!dedup.empty() && dedup.back().start == nt.start && dedup.back().pitch == nt.pitch) {
      dedup.back().length = std::max(dedup.back().length, nt.length);
      dedup.back().velocity = std::max(dedup.back().velocity, nt.velocity);
      continue;
    }
    dedup.push_back(std::move(nt));
  }

  // Keep monophonic Melody notes non-overlapping cleanly.
  if (opts.mode == Mode::Melody) {
    for (size_t i = 0; i + 1 < dedup.size(); ++i) {
      if (dedup[i].start + dedup[i].length > dedup[i + 1].start) {
        dedup[i].length = std::max<Tick>(1, dedup[i + 1].start - dedup[i].start);
      }
    }
  } else {
    // In polyphonic/rhythm modes, trim same-pitch overlaps so MIDI stays valid.
    for (size_t i = 0; i < dedup.size(); ++i) {
      for (size_t j = i + 1; j < dedup.size(); ++j) {
        if (dedup[j].pitch == dedup[i].pitch) {
          if (dedup[i].start + dedup[i].length > dedup[j].start) {
            dedup[i].length = std::max<Tick>(1, dedup[j].start - dedup[i].start);
          }
          break;
        }
      }
    }
  }
  return dedup;
}

}  // namespace

// ============================================================================
// Public API
// ============================================================================

const char* modeName(Mode m) {
  switch (m) {
    case Mode::Melody: return "Melody";
    case Mode::Chords: return "Chords";
    case Mode::Rhythm: return "Rhythm";
    default: return "Melody";
  }
}

const char* minNoteLenName(MinNoteLen l) {
  switch (l) {
    case MinNoteLen::Free: return "Free";
    case MinNoteLen::ThirtySecond: return "1/32";
    case MinNoteLen::Sixteenth: return "1/16";
    case MinNoteLen::Eighth: return "1/8";
    default: return "1/16";
  }
}

const char* quantizeGridName(QuantizeGrid g) {
  switch (g) {
    case QuantizeGrid::Off: return "Off";
    case QuantizeGrid::Sixteenth: return "1/16";
    case QuantizeGrid::Eighth: return "1/8";
    case QuantizeGrid::Quarter: return "1/4";
    default: return "Off";
  }
}

Tick minNoteLenTicks(MinNoteLen l, int ppq, double bpm, double tempoScale) {
  const int p = std::max(1, ppq);
  switch (l) {
    case MinNoteLen::ThirtySecond: return std::max<Tick>(1, p / 8);
    case MinNoteLen::Sixteenth: return std::max<Tick>(1, p / 4);
    case MinNoteLen::Eighth: return std::max<Tick>(1, p / 2);
    case MinNoteLen::Free:
    default: {
      const double ticksPerSec = (std::clamp(bpm, 20.0, 400.0) / 60.0) * static_cast<double>(p) * std::clamp(tempoScale, 0.125, 8.0);
      return std::max<Tick>(1, static_cast<Tick>(std::llround(0.035 * ticksPerSec)));
    }
  }
}

Tick quantizeGridTicks(QuantizeGrid g, int ppq) {
  const int p = std::max(1, ppq);
  switch (g) {
    case QuantizeGrid::Sixteenth: return std::max<Tick>(1, p / 4);
    case QuantizeGrid::Eighth: return std::max<Tick>(1, p / 2);
    case QuantizeGrid::Quarter: return static_cast<Tick>(p);
    case QuantizeGrid::Off:
    default: return 0;
  }
}

AudioInput extractFromSample(const Sample& sample, double startSec, double endSec, bool reversed, double tempoScale,
                             const std::string& name) {
  AudioInput out;
  out.sampleRate = sample.sampleRate > 0.0 ? sample.sampleRate : 44100.0;
  out.tempoScale = std::clamp(tempoScale, 0.125, 8.0);
  out.name = name;
  const size_t total = sample.frames();
  if (total == 0) return out;
  size_t a = startSec > 0.0 ? static_cast<size_t>(std::llround(startSec * out.sampleRate)) : 0;
  size_t b = endSec > 0.0 ? static_cast<size_t>(std::llround(endSec * out.sampleRate)) : total;
  a = std::min(a, total);
  b = gl::clampSafe(b, a, total);
  if (b <= a) return out;

  out.mono.resize(b - a);
  if (sample.mono()) {
    std::copy(sample.left.begin() + static_cast<std::ptrdiff_t>(a), sample.left.begin() + static_cast<std::ptrdiff_t>(b), out.mono.begin());
  } else {
    for (size_t i = a; i < b; ++i) out.mono[i - a] = 0.5f * (sample.left[i] + sample.right[i]);
  }
  if (reversed) std::reverse(out.mono.begin(), out.mono.end());
  return out;
}

bool extractFromClip(const Song& song, ObjectId clipId, AudioInput& out, std::string* err) {
  out = AudioInput{};
  const Clip* c = song.clip(clipId);
  const Channel* ch = (c && c->kind == ClipKind::Audio) ? song.channel(c->source) : nullptr;
  if (!ch) {
    if (err) *err = "Not an audio clip";
    return false;
  }
  ClipSource src;
  double a = 0.0, b = 0.0;
  if (!clipWindow(song, *c, &src, a, b) || !src.ok()) {
    if (err) *err = "The clip's audio could not be read";
    return false;
  }
  const bool rev = clipPlaysReversed(*ch, *c);
  const double totalSec = src.seconds();
  // clipWindow returns [a, b) in clip direction; map to file coordinates before optional reversal.
  const double fA = rev ? std::max(0.0, totalSec - b) : a;
  const double fB = rev ? std::min(totalSec, totalSec - a) : b;

  // Respect clip time-stretching / tempo sync via clipRate.
  const ClipRate cr = clipRate(*ch, *c);
  double speed = cr.speed;
  if (c->syncBpm > 1.0 && song.tempo > 1.0) speed = (song.tempo / c->syncBpm) / cr.timeFactor;
  const double rate = std::clamp(speed, 0.125, 8.0);
  // If playback reads `rate` source seconds per played second, played duration = sourceSec / rate,
  // so source time `t` lands at played time `t / rate` (tempoScale = 1.0 / rate).
  const std::string label = !c->name.empty() ? c->name : (!ch->name.empty() ? ch->name : fs::path(ch->plugin.data).stem().string());
  out = extractFromSample(*src.sample, fA, fB, rev, 1.0 / rate, label);
  if (out.mono.empty()) {
    if (err) *err = "The clip holds no audio";
    return false;
  }
  return true;
}

bool extractFromChannel(const Song& song, ObjectId channelId, AudioInput& out, std::string* err) {
  out = AudioInput{};
  const Channel* ch = song.channel(channelId);
  if (!ch) {
    if (err) *err = "Channel not found";
    return false;
  }
  const ClipSource src = clipSource(*ch);
  if (!src.ok()) {
    if (err) *err = "The channel's sample could not be read";
    return false;
  }
  const bool rev = ch->plugin.params.size() > static_cast<size_t>(pp::SmpReverse) && ch->plugin.params[pp::SmpReverse] >= 0.5f;
  double tempoScale = 1.0;
  if (ch->plugin.params.size() > static_cast<size_t>(pp::SmpTimeStretch)) {
    const double ts = static_cast<double>(ch->plugin.params[pp::SmpTimeStretch]);
    if (ts > 0.05 && ts < 16.0) tempoScale = ts;
  }
  if (ch->plugin.params.size() > static_cast<size_t>(pp::SmpFitTempo)) {
    const double fit = static_cast<double>(ch->plugin.params[pp::SmpFitTempo]);
    if (fit > 1.0 && song.tempo > 1.0) tempoScale *= (fit / song.tempo);
  }
  const std::string label = !ch->name.empty() ? ch->name : fs::path(ch->plugin.data).stem().string();
  out = extractFromSample(*src.sample, src.start, src.end, rev, tempoScale, label);
  if (out.mono.empty()) {
    if (err) *err = "The sample holds no audio";
    return false;
  }
  return true;
}

AnalysisResult analyze(const float* mono, size_t frames, double sampleRate, const Options& opts, const std::atomic<bool>* cancel) {
  AnalysisResult res;
  if (!mono || frames == 0 || !(sampleRate >= 1000.0)) return res;

  const double bpm = std::clamp(opts.bpm, 20.0, 400.0);
  const int ppq = std::max(1, opts.ppq);
  const double tempoScale = std::clamp(opts.tempoScale, 0.125, 8.0);
  res.durationSec = (static_cast<double>(frames) / sampleRate) * tempoScale;
  res.durationTicks = std::max<Tick>(1, static_cast<Tick>(std::llround(res.durationSec * (bpm / 60.0) * static_cast<double>(ppq))));

  double peak = 0.0;
  const std::vector<float> clean = preprocessMono(mono, frames, sampleRate, peak);
  buildWavePreview(clean, res.waveMin, res.waveMax, res.waveRms);
  if (frames < 64 || peak < 1e-5) return res;
  if (isCancelled(cancel)) {
    res.cancelled = true;
    return res;
  }

  std::vector<RawNote> raw;
  switch (opts.mode) {
    case Mode::Melody: raw = analyzeMelody(clean, sampleRate, opts, cancel); break;
    case Mode::Chords: raw = analyzeChords(clean, sampleRate, opts, cancel); break;
    case Mode::Rhythm: raw = analyzeRhythm(clean, sampleRate, opts, cancel); break;
    default: raw = analyzeMelody(clean, sampleRate, opts, cancel); break;
  }

  if (isCancelled(cancel)) {
    res.cancelled = true;
    return res;
  }

  res.notes = finalizeNotes(raw, opts, res.durationTicks);
  for (const Note& n : res.notes) {
    res.lowestPitch = (res.lowestPitch < 0) ? n.pitch : std::min(res.lowestPitch, n.pitch);
    res.highestPitch = (res.highestPitch < 0) ? n.pitch : std::max(res.highestPitch, n.pitch);
  }
  return res;
}

AnalysisResult analyze(const Sample& sample, const Options& opts, const std::atomic<bool>* cancel) {
  const AudioInput in = extractFromSample(sample, 0.0, 0.0, false, opts.tempoScale, "");
  return analyze(in.mono.data(), in.mono.size(), in.sampleRate, opts, cancel);
}

AnalysisResult analyze(const AudioInput& input, const Options& opts, const std::atomic<bool>* cancel) {
  Options eff = opts;
  eff.tempoScale = input.tempoScale;
  return analyze(input.mono.data(), input.mono.size(), input.sampleRate, eff, cancel);
}

ApplyResult apply(Document& doc, const std::vector<Note>& notes, const ApplyOptions& opts) {
  ApplyResult out;
  if (notes.empty()) return out;

  const Rgb newChanCol = doc.newChannelColor();
  const Rgb newPatCol = doc.newPatternColor();

  doc.editSong("Convert to MIDI", [&](Song& s) {
    // 1. Resolve or create target channel.
    ObjectId chId = kNoId;
    if (opts.targetChannel == TargetChannel::CurrentChannel && s.channel(opts.sourceChannel)) {
      chId = opts.sourceChannel;
    } else if (opts.targetChannel == TargetChannel::ExistingChannel && s.channel(opts.existingChannel)) {
      chId = opts.existingChannel;
    } else {
      Channel nc;
      nc.id = s.allocateId();
      const std::string base = opts.sourceName.empty() ? std::string("Sample") : opts.sourceName;
      nc.name = base + " MIDI";
      nc.color = newChanCol;
      const char* pluginType = (opts.mode == Mode::Rhythm && opts.rhythmThreeBand) ? "gl.pads" : "gl.keys";
      nc.plugin = defaultPluginState(pluginType);
      if (nc.plugin.type.empty()) nc.plugin = defaultPluginState("gl.synth");
      s.channels.push_back(std::move(nc));
      chId = s.channels.back().id;
    }

    // 2. Compute required bar length for the extracted notes.
    Tick maxEnd = 0;
    for (const Note& n : notes) maxEnd = std::max(maxEnd, n.start + std::max<Tick>(1, n.length));
    const Tick barTicks = std::max<Tick>(1, s.barTicks());
    const int needBars = std::clamp(static_cast<int>((maxEnd + barTicks - 1) / barTicks), 1, kMaxPatternBars);

    // 3. Resolve or create target pattern.
    Pattern* pat = nullptr;
    if (opts.targetPattern == TargetPattern::CurrentPattern) {
      pat = s.pattern(opts.currentPattern);
      if (!pat && !s.patterns.empty()) pat = &s.patterns.front();
    }
    if (!pat) {
      Pattern np;
      np.id = s.allocateId();
      const std::string base = opts.sourceName.empty() ? std::string("Sample") : opts.sourceName;
      np.name = base + " MIDI";
      np.color = newPatCol;
      np.stepsPerBar = 16;
      np.bars = needBars;
      s.patterns.push_back(std::move(np));
      pat = &s.patterns.back();
    } else if (needBars > pat->bars) {
      pat->bars = needBars;
    }

    // 4. Write sorted notes into the pattern for the target channel.
    std::vector<Note> finalNotes = notes;
    if (!opts.replaceExisting && pat->notes.count(chId)) {
      const auto& prev = pat->notes[chId];
      finalNotes.insert(finalNotes.end(), prev.begin(), prev.end());
    }
    std::sort(finalNotes.begin(), finalNotes.end(), [](const Note& a, const Note& b) {
      return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
    });
    pat->notes[chId] = std::move(finalNotes);
    if (opts.replaceExisting) {
      pat->steps.erase(chId);
      pat->stepProps.erase(chId);
    }

    out.channel = chId;
    out.pattern = pat->id;
    out.noteCount = notes.size();
  });

  return out;
}

SamplePtr synthesizePreview(const std::vector<Note>& notes, const Options& opts, double sampleRate) {
  const double sr = std::clamp(sampleRate, 8000.0, 192000.0);
  auto smp = std::make_shared<Sample>();
  smp->sampleRate = sr;
  if (notes.empty()) return smp;

  const double bpm = std::clamp(opts.bpm, 20.0, 400.0);
  const int ppq = std::max(1, opts.ppq);
  const double secPerTick = 60.0 / (bpm * static_cast<double>(ppq));

  double maxEndSec = 0.0;
  for (const Note& n : notes) {
    maxEndSec = std::max(maxEndSec, static_cast<double>(n.start + std::max<Tick>(1, n.length)) * secPerTick);
  }
  // Cap audition render at 30 seconds to keep preview snappy and bounded in memory.
  const double totalSec = std::min(30.0, maxEndSec + 0.35);
  const size_t totalFrames = std::max<size_t>(1, static_cast<size_t>(std::llround(totalSec * sr)));
  smp->left.assign(totalFrames, 0.0f);

  dsp::Noise noise;
  noise.seed(0x524D259u);

  for (const Note& n : notes) {
    const double t0 = static_cast<double>(n.start) * secPerTick;
    if (t0 >= totalSec) continue;
    const double dur = std::max(0.03, static_cast<double>(std::max<Tick>(1, n.length)) * secPerTick);
    const double vel = std::clamp(static_cast<double>(n.velocity) / 127.0, 0.05, 1.0);
    const size_t i0 = static_cast<size_t>(std::llround(t0 * sr));

    if (opts.mode == Mode::Rhythm) {
      // Synthesise crisp drum preview voices (Kick / Snare / Hat).
      const bool isKick = opts.rhythmThreeBand ? (n.pitch == kRhythmKickPitch) : false;
      const bool isHat = opts.rhythmThreeBand ? (n.pitch == kRhythmHatPitch) : false;
      const double hitDur = isHat ? 0.09 : (isKick ? 0.24 : 0.18);
      const size_t len = std::min(totalFrames - i0, static_cast<size_t>(std::llround(hitDur * sr)));
      double phase = 0.0;
      double prevNoise = 0.0;
      for (size_t i = 0; i < len; ++i) {
        const double t = static_cast<double>(i) / sr;
        double s = 0.0;
        if (isKick) {
          const double f = 48.0 + 130.0 * std::exp(-t * 36.0);
          phase += kTwoPi * f / sr;
          s = std::sin(phase) * std::exp(-t * 14.0) * 0.65;
        } else if (isHat) {
          const double w = static_cast<double>(noise.next());
          const double hp = w - prevNoise;
          prevNoise = w;
          s = hp * std::exp(-t * 48.0) * 0.35;
        } else {
          // Snare / single-pitch percussive hit.
          const double baseHz = opts.rhythmThreeBand ? 190.0 : std::clamp(midiToFreq(n.pitch), 80.0, 880.0);
          phase += kTwoPi * (baseHz * (1.0 + 0.5 * std::exp(-t * 40.0))) / sr;
          const double body = std::sin(phase) * std::exp(-t * 22.0) * 0.35;
          const double snap = static_cast<double>(noise.next()) * std::exp(-t * 32.0) * 0.25;
          s = body + snap;
        }
        smp->left[i0 + i] += static_cast<float>(s * vel);
      }
    } else {
      // Warm electric-piano / harmonic synth voice for Melody and Chords.
      const double midiExact = static_cast<double>(n.pitch) + static_cast<double>(n.fine) * 0.01;
      const double hz = 440.0 * std::pow(2.0, (midiExact - 69.0) / 12.0);
      const double rel = 0.14;
      const double voiceDur = dur + rel;
      const size_t len = std::min(totalFrames - i0, static_cast<size_t>(std::llround(voiceDur * sr)));
      const double gain = (opts.mode == Mode::Chords ? 0.22 : 0.34) * vel;
      double phase = 0.0;
      for (size_t i = 0; i < len; ++i) {
        const double t = static_cast<double>(i) / sr;
        double env = 1.0;
        if (t < 0.008) env = t / 0.008;
        else if (t < dur) env = 0.65 + 0.35 * std::exp(-(t - 0.008) * 3.5);
        else env = (0.65 + 0.35 * std::exp(-(dur - 0.008) * 3.5)) * std::exp(-(t - dur) * 20.0);
        phase += kTwoPi * hz / sr;
        const double bright = std::exp(-t * 6.0);
        const double tone = std::sin(phase) + 0.32 * bright * std::sin(2.0 * phase) + 0.14 * bright * std::sin(3.0 * phase);
        smp->left[i0 + i] += static_cast<float>(tone * env * gain);
      }
    }
  }

  // Soft-limit output so dense chords never clip.
  float peak = 0.0f;
  for (float v : smp->left) peak = std::max(peak, std::fabs(v));
  if (peak > 0.92f) {
    const float sc = 0.92f / peak;
    for (float& v : smp->left) v *= sc;
  }
  smp->setMono();
  return smp;
}

}  // namespace gl::a2m
