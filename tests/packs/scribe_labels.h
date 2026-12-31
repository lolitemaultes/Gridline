// Gridline - reference pitch labels for real recordings, made without Scribe (K-470 K0 harness).
//
// Real voices have no written truth, so frames are labelled offline by two views that share nothing with
// Scribe's own analysis (the same method as the Autox octave test's labeller, tests/packs/test_autox_octave.cpp,
// less its third view, which is Scribe itself; a Scribe benchmark must not vote for its own answer):
//   1. a McLeod normalised-square-difference tracker (46 ms window, the first key maximum within 0.9 of the
//      best, median of 5), its candidate then moved by harmonic evidence on a window of six periods: the
//      energy between the harmonics (half-integer multiples) against on them ("half"), and the odd harmonics
//      against the even ones ("odd"). It moves down while half is within 6 dB, up while odd is 15 dB down;
//   2. a subharmonic summation over a 46 ms spectrum (harmonics 1-15, weight 0.84^(k-1), square-root
//      amplitudes, 1/8-semitone grid, 55 Hz to 1.1 kHz).
// A frame is labelled when both views name the same note (within a semitone) and the evidence allows that
// octave (half 12 dB or more down, odd no more than 12 dB down). Otherwise it is "ambiguous" (evidence) or
// "disagree" (views), and left out of every count. Frames are 5 ms apart.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "../../src/engine/pitch/Yin.h"

namespace scribe_labels {

constexpr double kPi = 3.14159265358979323846;
inline double midiHz(double m) { return 440.0 * std::exp2((m - 69.0) / 12.0); }
inline double hzMidi(double hz) { return 69.0 + 12.0 * std::log2(hz / 440.0); }

struct Audio {
  double sr = 48000;
  std::vector<float> x;
};

inline double dtftPow(const Audio& a, long s0, int N, double f, const std::vector<double>& win) {
  if (f <= 0 || f >= a.sr * 0.5) return 0;
  const double w = 2 * kPi * f / a.sr, cw = std::cos(w), sw = std::sin(w);
  double c = 1, s = 0, re = 0, im = 0;
  for (int i = 0; i < N; ++i) {
    const double v = a.x[static_cast<size_t>(s0 + i)] * win[static_cast<size_t>(i)];
    re += v * c, im -= v * s;
    const double c2 = c * cw - s * sw;
    s = s * cw + c * sw, c = c2;
  }
  return re * re + im * im;
}

struct Evidence {
  double half = 0, odd = 0;  // dB
  bool ok = false;
};
inline Evidence evidence(const Audio& a, double t, double f) {
  Evidence e;
  const int N = static_cast<int>(std::clamp(6.0 * a.sr / f, 0.025 * a.sr, 0.08 * a.sr));
  const long s0 = static_cast<long>(t * a.sr) - N / 2;
  if (s0 < 0 || s0 + N >= static_cast<long>(a.x.size())) return e;
  std::vector<double> win(static_cast<size_t>(N));
  for (int i = 0; i < N; ++i) win[static_cast<size_t>(i)] = 0.5 - 0.5 * std::cos(2 * kPi * i / (N - 1));
  auto peak = [&](double g) {
    const double d = std::exp2(20.0 / 1200.0);
    return std::max({dtftPow(a, s0, N, g / d, win), dtftPow(a, s0, N, g, win), dtftPow(a, s0, N, g * d, win)});
  };
  const int K = std::clamp(static_cast<int>(3500.0 / f), 4, 10);
  double ei = 0, eh = 0, eo = 0, ee = 0;
  for (int k = 1; k <= K; ++k) {
    const double p = peak(k * f);
    ei += p;
    (k % 2 ? eo : ee) += p;
    eh += peak((k - 0.5) * f);
  }
  e.half = 10 * std::log10((eh + 1e-30) / (ei + 1e-30));
  e.odd = 10 * std::log10((eo + 1e-30) / (ee + 1e-30));
  e.ok = ei > 0;
  return e;
}

inline std::vector<double> nsdfTrack(const Audio& a, double hop, double win, std::vector<double>& times) {
  const int W = static_cast<int>(a.sr * win), H = static_cast<int>(a.sr * hop);
  const int tmax = std::min(W - 2, static_cast<int>(a.sr / 55.0) + 2), tmin = static_cast<int>(a.sr / 1200.0);
  std::vector<double> out, nsdf(static_cast<size_t>(tmax + 2));
  for (int s = 0; s + W + tmax < static_cast<int>(a.x.size()); s += H) {
    times.push_back((s + W * 0.5) / a.sr);
    const float* x = a.x.data() + s;
    double e = 0;
    for (int i = 0; i < W; ++i) e += x[i] * x[i];
    if (std::sqrt(e / W) < 0.004) {
      out.push_back(-1);
      continue;
    }
    for (int tau = 0; tau <= tmax; ++tau) {
      double r = 0, m = 0;
      for (int i = 0; i < W; ++i) r += x[i] * x[i + tau], m += x[i] * x[i] + x[i + tau] * x[i + tau];
      nsdf[static_cast<size_t>(tau)] = m > 0 ? 2 * r / m : 0;
    }
    std::vector<std::pair<int, double>> peaks;
    int tau = 1;
    while (tau < tmax && nsdf[static_cast<size_t>(tau)] > 0) ++tau;
    while (tau < tmax) {
      while (tau < tmax && nsdf[static_cast<size_t>(tau)] <= 0) ++tau;
      int bi = -1;
      double bv = -1;
      while (tau < tmax && nsdf[static_cast<size_t>(tau)] > 0) {
        if (nsdf[static_cast<size_t>(tau)] > bv) bv = nsdf[static_cast<size_t>(tau)], bi = tau;
        ++tau;
      }
      if (bi > 0) peaks.push_back({bi, bv});
    }
    double best = 0, res = -1;
    for (auto& p : peaks) best = std::max(best, p.second);
    if (best > 0.75)
      for (auto& p : peaks)
        if (p.second >= 0.9 * best && p.first >= tmin) {
          const int k = p.first;
          const double a0 = nsdf[static_cast<size_t>(k - 1)], b0 = nsdf[static_cast<size_t>(k)], c0 = nsdf[static_cast<size_t>(k + 1)];
          const double den = a0 - 2 * b0 + c0, off = std::fabs(den) > 1e-12 ? 0.5 * (a0 - c0) / den : 0;
          res = hzMidi(a.sr / (k + std::clamp(off, -0.5, 0.5)));
          break;
        }
    out.push_back(res);
  }
  std::vector<double> m = out;
  for (size_t i = 2; i + 2 < out.size(); ++i) {
    double v[5];
    int c = 0;
    for (size_t k = i - 2; k <= i + 2; ++k)
      if (out[k] > 0) v[c++] = out[k];
    if (out[i] > 0 && c >= 3) std::sort(v, v + c), m[i] = v[c / 2];
  }
  return m;
}

inline double shs(const Audio& a, double t, gl::pitch::Fft& fft, std::vector<double>& re, std::vector<double>& im) {
  const int N = static_cast<int>(0.046 * a.sr), F = 8192;
  const long s0 = static_cast<long>(t * a.sr) - N / 2;
  if (s0 < 0 || s0 + N >= static_cast<long>(a.x.size()) || N > F) return -1;
  fft.setSize(F);
  for (int i = 0; i < F; ++i) {
    re[static_cast<size_t>(i)] = i < N ? a.x[static_cast<size_t>(s0 + i)] * (0.5 - 0.5 * std::cos(2 * kPi * i / (N - 1))) : 0.0;
    im[static_cast<size_t>(i)] = 0;
  }
  fft.run(re.data(), im.data(), false);
  std::vector<double> mag(F / 2);
  for (int k = 0; k < F / 2; ++k)
    mag[static_cast<size_t>(k)] = std::sqrt(std::sqrt(re[static_cast<size_t>(k)] * re[static_cast<size_t>(k)] + im[static_cast<size_t>(k)] * im[static_cast<size_t>(k)]));
  const double bin = a.sr / F;
  auto at = [&](double f) {
    const int k = static_cast<int>(std::lround(f / bin));
    if (k < 1 || k + 1 >= F / 2) return 0.0;
    return std::max({mag[static_cast<size_t>(k - 1)], mag[static_cast<size_t>(k)], mag[static_cast<size_t>(k + 1)]});
  };
  double best = -1, bs = 0;
  for (double m = hzMidi(55); m <= hzMidi(1100); m += 0.125) {
    const double f = midiHz(m);
    double s = 0, w = 1;
    for (int k = 1; k <= 15 && k * f < 5000; ++k, w *= 0.84) s += w * at(k * f);
    if (s > bs) bs = s, best = m;
  }
  return best;
}

struct Labels {
  double hop = 0.005;
  std::vector<double> t, midi;  // midi < 0: not labelled
  std::vector<int> status;      // 0 unvoiced, 1 labelled, 2 evidence ambiguous, 3 the views disagree
  int count(int s) const { return static_cast<int>(std::count(status.begin(), status.end(), s)); }
};

inline Labels label(const Audio& a) {
  Labels L;
  std::vector<double> times;
  const std::vector<double> mpm = nsdfTrack(a, L.hop, 0.046, times);
  gl::pitch::Fft fft;
  std::vector<double> re(8192), im(8192);
  for (size_t i = 0; i < mpm.size(); ++i) {
    const double t = times[i];
    L.t.push_back(t), L.midi.push_back(-1);
    if (mpm[i] < 0) {
      L.status.push_back(0);
      continue;
    }
    double c = midiHz(mpm[i]);
    Evidence e = evidence(a, t, c);
    for (int step = 0; step < 3 && e.ok; ++step) {
      if (e.half > -6 && c * 0.5 >= 50) c *= 0.5;
      else if (e.odd < -15 && c * 2 <= 1300) c *= 2;
      else break;
      e = evidence(a, t, c);
    }
    const double sh = shs(a, t, fft, re, im);
    if (!e.ok || sh < 0) {
      L.status.push_back(2);
      continue;
    }
    const double m0 = hzMidi(c);
    if (std::fabs(m0 - sh) > 1.0) {
      L.status.push_back(3);
      continue;
    }
    if (!(e.half <= -12 && e.odd >= -12)) {
      L.status.push_back(2);
      continue;
    }
    L.status.push_back(1);
    L.midi.back() = m0;
  }
  return L;
}

// ---- WAV in and out (PCM 16 / 24 / 32 and float 32; channels mixed to mono) ----
inline bool readWavMono(const std::string& p, std::vector<float>& x, double& sr) {
  FILE* f = std::fopen(p.c_str(), "rb");
  if (!f) return false;
  std::vector<uint8_t> b;
  uint8_t buf[1 << 16];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) b.insert(b.end(), buf, buf + n);
  std::fclose(f);
  if (b.size() < 44 || std::memcmp(b.data(), "RIFF", 4) != 0 || std::memcmp(b.data() + 8, "WAVE", 4) != 0) return false;
  auto u16 = [&](size_t o) { return static_cast<uint32_t>(b[o] | (b[o + 1] << 8)); };
  auto u32 = [&](size_t o) { return static_cast<uint32_t>(b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (static_cast<uint32_t>(b[o + 3]) << 24)); };
  size_t o = 12;
  int fmt = 0, ch = 0, bits = 0;
  while (o + 8 <= b.size()) {
    const uint32_t len = u32(o + 4);
    if (std::memcmp(b.data() + o, "fmt ", 4) == 0 && o + 24 <= b.size()) {
      fmt = static_cast<int>(u16(o + 8)), ch = static_cast<int>(u16(o + 10)), sr = u32(o + 12), bits = static_cast<int>(u16(o + 22));
      if (fmt == 0xFFFE && o + 34 <= b.size()) fmt = static_cast<int>(u16(o + 32));
    } else if (std::memcmp(b.data() + o, "data", 4) == 0) {
      if (ch <= 0 || bits <= 0) return false;
      const size_t bps = static_cast<size_t>(bits / 8), frames = std::min<size_t>(len, b.size() - o - 8) / (bps * static_cast<size_t>(ch));
      x.assign(frames, 0.f);
      const uint8_t* d = b.data() + o + 8;
      for (size_t i = 0; i < frames; ++i) {
        double s = 0;
        for (int c = 0; c < ch; ++c) {
          const uint8_t* q = d + (i * static_cast<size_t>(ch) + static_cast<size_t>(c)) * bps;
          double v = 0;
          if (fmt == 3 && bits == 32) {
            float fv;
            std::memcpy(&fv, q, 4);
            v = fv;
          } else if (bits == 16) {
            v = static_cast<int16_t>(q[0] | (q[1] << 8)) / 32768.0;
          } else if (bits == 24) {
            int32_t iv = q[0] | (q[1] << 8) | (q[2] << 16);
            if (iv & 0x800000) iv -= 0x1000000;
            v = iv / 8388608.0;
          } else if (bits == 32) {
            int32_t iv;
            std::memcpy(&iv, q, 4);
            v = iv / 2147483648.0;
          } else {
            return false;
          }
          s += v;
        }
        x[i] = static_cast<float>(s / ch);
      }
      return true;
    }
    o += 8 + len + (len & 1);
  }
  return false;
}

// 16-bit mono (rounded, clipped).
inline bool writeWav16(const std::string& p, const std::vector<float>& x, int sr) {
  FILE* f = std::fopen(p.c_str(), "wb");
  if (!f) return false;
  auto w32 = [&](uint32_t v) { std::fputc(static_cast<int>(v & 255), f), std::fputc(static_cast<int>((v >> 8) & 255), f), std::fputc(static_cast<int>((v >> 16) & 255), f), std::fputc(static_cast<int>(v >> 24), f); };
  auto w16 = [&](uint32_t v) { std::fputc(static_cast<int>(v & 255), f), std::fputc(static_cast<int>((v >> 8) & 255), f); };
  const uint32_t data = static_cast<uint32_t>(x.size() * 2);
  std::fwrite("RIFF", 1, 4, f), w32(36 + data), std::fwrite("WAVEfmt ", 1, 8, f), w32(16), w16(1), w16(1), w32(static_cast<uint32_t>(sr)), w32(static_cast<uint32_t>(sr) * 2), w16(2), w16(16);
  std::fwrite("data", 1, 4, f), w32(data);
  for (float v : x) {
    const long q = std::lround(std::clamp(static_cast<double>(v), -1.0, 1.0) * 32767.0);
    w16(static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int16_t>(q))));
  }
  return std::fclose(f) == 0;
}

}  // namespace scribe_labels
