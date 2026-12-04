// Gridline - Autox listening-test renderer (K-466 listening round).
//
// Renders real vocal clips through Autox (createEffect, 48 kHz, 256-sample blocks, stereo with L = R) for a
// listening page and measures each render. Nothing here changes Autox; it is a bench and render tool.
//
// Without environment variables it runs a small self-check on a synthetic voice (asserted): the render
// path, the loudness match and the pitch measurements.
//
// AUTOX_LISTEN_ANALYZE=<folder of 48 kHz .wav>  AUTOX_LISTEN_OUT=<folder>
//   per clip: the reference pitch frames (the labeller of test_autox_octave, copied here), the heard key
//   (guessKey on the labelled notes), the detector's octave slips against the labels, and hard-tune renders on
//   Live, Studio and Live HQ with their click and pitch-glitch times. Writes <out>/analyze/<clip>.txt.
//   AUTOX_LISTEN_ONLY=<substring> limits the clips.
// AUTOX_LISTEN_PLAN=<plan.tsv>  AUTOX_LISTEN_OUT=<folder>
//   lines "C <clip id> <wav path> <start s> <length s> <voice>" pick the clip and window (the dry file is
//   written), lines "R <setting id> <param>=<value> ..." render it with those Autox parameters (the rest at
//   their defaults). Each render: <out>/wav/<clip>__<setting>.wav (32-bit float, mono, the latency taken off,
//   loudness-matched to the dry clip), <out>/track/<clip>__<setting>.csv (time, input, output and target
//   pitch, MIDI) and one JSON line of metrics in <out>/metrics.jsonl.
//
// Loudness: ITU-R BS.1770 K-weighted, gated integrated loudness; every dry clip is set to -20 LUFS and every
// render to the loudness of its dry clip (stereo renders are summed to mono first, (L + R) / 2).
// The clips are never part of the repository (VocalSet clips: analysis/autox-vocals, see SOURCES.md there).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Effects.h"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/Yin.h"
#include "../../src/packs/autox/autox.h"
#include "../../src/packs/autox/autox_core.h"
#include "../Check.h"

using namespace gl;
namespace ax = gl::packs::autox;
namespace core = gl::packs::autox::core;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTargetLufs = -20.0;
constexpr int kBlock = 256;
double midiHz(double m) { return 440.0 * std::exp2((m - 69.0) / 12.0); }
double hzMidi(double hz) { return 69.0 + 12.0 * std::log2(hz / 440.0); }

struct Audio {
  double sr = 48000;
  std::vector<float> x;
};

// ------------------------------------------------------------------ files
bool readWavMono(const std::string& p, Audio& a) {
  FILE* f = std::fopen(p.c_str(), "rb");
  if (!f) return false;
  std::vector<unsigned char> d;
  unsigned char buf[65536];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) d.insert(d.end(), buf, buf + n);
  std::fclose(f);
  if (d.size() < 44 || std::memcmp(d.data(), "RIFF", 4) || std::memcmp(d.data() + 8, "WAVE", 4)) return false;
  size_t pos = 12;
  int ch = 1, bits = 16, fmt = 1;
  while (pos + 8 <= d.size()) {
    const uint32_t sz = d[pos + 4] | d[pos + 5] << 8 | d[pos + 6] << 16 | static_cast<uint32_t>(d[pos + 7]) << 24;
    if (!std::memcmp(d.data() + pos, "fmt ", 4)) {
      fmt = d[pos + 8] | d[pos + 9] << 8;
      ch = std::max(1, d[pos + 10] | d[pos + 11] << 8);
      a.sr = d[pos + 12] | d[pos + 13] << 8 | d[pos + 14] << 16 | d[pos + 15] << 24;
      bits = d[pos + 22] | d[pos + 23] << 8;
    } else if (!std::memcmp(d.data() + pos, "data", 4)) {
      const size_t bps = static_cast<size_t>(bits / 8), frames = std::min<size_t>(sz, d.size() - pos - 8) / (bps * static_cast<size_t>(ch));
      a.x.resize(frames);
      for (size_t i = 0; i < frames; ++i) {
        double v = 0;
        for (int c = 0; c < ch; ++c) {
          const unsigned char* q = d.data() + pos + 8 + (i * static_cast<size_t>(ch) + static_cast<size_t>(c)) * bps;
          if (bits == 16) v += static_cast<int16_t>(q[0] | q[1] << 8) / 32768.0;
          else if (bits == 24) v += static_cast<int32_t>(static_cast<uint32_t>(q[0]) << 8 | static_cast<uint32_t>(q[1]) << 16 | static_cast<uint32_t>(q[2]) << 24) / 2147483648.0;
          else if (bits == 32 && fmt == 3) {
            float fv;
            std::memcpy(&fv, q, 4);
            v += fv;
          } else if (bits == 32) v += static_cast<int32_t>(q[0] | q[1] << 8 | q[2] << 16 | static_cast<uint32_t>(q[3]) << 24) / 2147483648.0;
        }
        a.x[i] = static_cast<float>(v / ch);
      }
      return true;
    }
    pos += 8 + sz + (sz & 1);
  }
  return false;
}
void writeWavF32(const std::string& p, const std::vector<float>& x, double sr) {
  FILE* f = std::fopen(p.c_str(), "wb");
  if (!f) {
    std::printf("# cannot write %s\n", p.c_str());
    return;
  }
  const uint32_t n = static_cast<uint32_t>(x.size()), bytes = n * 4, srI = static_cast<uint32_t>(sr), br = srI * 4;
  auto w32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
  auto w16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
  std::fwrite("RIFF", 1, 4, f), w32(36 + bytes), std::fwrite("WAVEfmt ", 1, 8, f), w32(16), w16(3), w16(1), w32(srI), w32(br), w16(4), w16(32);
  std::fwrite("data", 1, 4, f), w32(bytes);
  std::fwrite(x.data(), 4, x.size(), f);
  std::fclose(f);
}

// ------------------------------------------------------------------ loudness (BS.1770, 48 kHz K-weighting)
double lufs(const std::vector<float>& x, double sr) {
  // the K-weighting coefficients are specified at 48 kHz (every file here is 48 kHz)
  (void)sr;
  const double b1[3] = {1.53512485958697, -2.69169618940638, 1.19839281085285}, a1[3] = {1, -1.69065929318241, 0.73248077421585};
  const double b2[3] = {1, -2, 1}, a2[3] = {1, -1.99004745483398, 0.99007225036621};
  std::vector<double> y(x.size());
  double s1[2] = {0, 0}, s2[2] = {0, 0};
  for (size_t i = 0; i < x.size(); ++i) {
    const double v = x[i];
    const double u = b1[0] * v + s1[0];
    s1[0] = b1[1] * v - a1[1] * u + s1[1];
    s1[1] = b1[2] * v - a1[2] * u;
    const double w = b2[0] * u + s2[0];
    s2[0] = b2[1] * u - a2[1] * w + s2[1];
    s2[1] = b2[2] * u - a2[2] * w;
    y[i] = w * w;
  }
  const size_t B = 19200, H = 4800;  // 400 ms blocks, 75 % overlap
  std::vector<double> z;
  for (size_t s = 0; s + B <= y.size(); s += H) {
    double e = 0;
    for (size_t k = 0; k < B; ++k) e += y[s + k];
    z.push_back(e / B);
  }
  auto loud = [](double e) { return -0.691 + 10 * std::log10(e + 1e-30); };
  double sum = 0;
  int n = 0;
  for (double e : z)
    if (loud(e) > -70) sum += e, ++n;
  if (!n) return -120;
  const double rel = loud(sum / n) - 10;
  sum = 0, n = 0;
  for (double e : z)
    if (loud(e) > -70 && loud(e) > rel) sum += e, ++n;
  return n ? loud(sum / n) : -120;
}
float peakOf(const std::vector<float>& x) {
  float p = 0;
  for (float v : x) p = std::max(p, std::fabs(v));
  return p;
}

// ------------------------------------------------------------------ the reference pitch (test_autox_octave's labeller)
double dtftPow(const Audio& a, long s0, int N, double f, const std::vector<double>& win) {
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
  double half = 0, odd = 0;
  bool ok = false;
};
Evidence evidence(const Audio& a, double t, double f) {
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
struct Labels {
  double hop = 0.005;
  std::vector<double> t, midi;  // midi < 0: not labelled
  std::vector<int> status;      // 0 unvoiced, 1 labelled, 2 ambiguous, 3 the views disagree
};
std::vector<double> nsdfTrack(const Audio& a, double hop, double win, std::vector<double>& times) {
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
double shs(const Audio& a, double t, gl::pitch::Fft& fft, std::vector<double>& re, std::vector<double>& im) {
  const int N = static_cast<int>(0.046 * a.sr), F = 8192;
  const long s0 = static_cast<long>(t * a.sr) - N / 2;
  if (s0 < 0 || s0 + N >= static_cast<long>(a.x.size())) return -1;
  fft.setSize(F);
  for (int i = 0; i < F; ++i) {
    re[static_cast<size_t>(i)] = i < N ? a.x[static_cast<size_t>(s0 + i)] * (0.5 - 0.5 * std::cos(2 * kPi * i / (N - 1))) : 0.0;
    im[static_cast<size_t>(i)] = 0;
  }
  fft.run(re.data(), im.data(), false);
  std::vector<double> mag(F / 2);
  for (int k = 0; k < F / 2; ++k) mag[static_cast<size_t>(k)] = std::sqrt(std::sqrt(re[static_cast<size_t>(k)] * re[static_cast<size_t>(k)] + im[static_cast<size_t>(k)] * im[static_cast<size_t>(k)]));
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
Labels label(const Audio& a) {
  Labels L;
  std::vector<double> times;
  const std::vector<double> mpm = nsdfTrack(a, L.hop, 0.046, times);
  gl::pitch::MelodicSettings ms;
  ms.fminHz = 55, ms.fmaxHz = 1100;
  gl::pitch::MelodicAnalysis ma;
  gl::pitch::analyseMelodic(a.x.data(), static_cast<int64_t>(a.x.size()), a.sr, ms, ma);
  gl::pitch::Fft fft;
  std::vector<double> re(8192), im(8192);
  for (size_t i = 0; i < mpm.size(); ++i) {
    const double t = times[i];
    L.t.push_back(t), L.midi.push_back(-1);
    const double py = ma.sampleRate > 0 ? ma.pitchAt(static_cast<int64_t>(t * a.sr)) : 0.0;
    if (mpm[i] < 0 || py <= 0) {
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
    const double vs[3] = {m0, py, sh};
    double m = -1;
    for (int x = 0; x < 3 && m < 0; ++x)
      for (int y = x + 1; y < 3; ++y)
        if (std::fabs(vs[x] - vs[y]) <= 1.0) {
          m = x == 0 ? m0 : vs[x];
          break;
        }
    if (m < 0) {
      L.status.push_back(3);
      continue;
    }
    const double dOct = (m - m0) / 12.0;
    bool ok = false;
    const bool all = std::fabs(m0 - py) <= 1.0 && std::fabs(m0 - sh) <= 1.0;
    if (std::fabs(dOct) < 1.0 / 12.0) ok = (e.half <= -20 || (all && e.half <= -12)) && e.odd >= -12;
    else if (std::fabs(dOct + 1) < 1.0 / 12.0) ok = e.half > -20 && evidence(a, t, c * 0.5).odd >= -12;
    if (!ok) {
      L.status.push_back(2);
      continue;
    }
    if (std::fabs(dOct + 1) < 1.0 / 12.0) m = m0 - 12;
    L.status.push_back(1);
    L.midi.back() = m;
  }
  return L;
}
double labelAt(const Labels& L, double t) {
  if (L.t.empty()) return -1;
  const long k = std::lround((t - L.t.front()) / L.hop);
  if (k < 0 || k >= static_cast<long>(L.t.size())) return -1;
  return L.midi[static_cast<size_t>(k)];
}

// ------------------------------------------------------------------ the detector as Autox runs it
struct DetTrack {
  std::vector<double> t, midi;
};
DetTrack detect(const Audio& a, int voice, int engine) {
  static core::Processor p;  // (large: built once)
  p.configure(a.sr, ax::kVoiceLo[voice], ax::kVoiceHi[voice], engine);
  core::Detector probe = p.detector();
  probe.setTracking(0.5);
  DetTrack d;
  for (size_t i = 0; i < a.x.size(); ++i)
    if (probe.push(a.x[i])) {
      d.t.push_back(static_cast<double>(i) / a.sr - (probe.window() + (probe.voiced() ? probe.period() : 0)) * 0.5 / a.sr);
      d.midi.push_back(probe.voiced() ? hzMidi(probe.hz()) : -1);
    }
  return d;
}
double detAt(const DetTrack& d, double t) {
  if (d.t.empty() || t < d.t.front()) return -1;
  const size_t j = static_cast<size_t>(std::upper_bound(d.t.begin(), d.t.end(), t) - d.t.begin()) - 1;
  return d.midi[j];
}
// The detector's octave slips against the labels (labelled frames inside the voice range, as test_autox_octave).
struct Slips {
  int frames = 0, voiced = 0, octave = 0;
  std::vector<double> at;
  double pct() const { return voiced ? 100.0 * octave / voiced : 0.0; }
};
Slips slips(const DetTrack& d, const Labels& L, int voice, double t0, double t1) {
  Slips s;
  const double lo = hzMidi(ax::kVoiceLo[voice]) - 1.0, hi = hzMidi(ax::kVoiceHi[voice] * 1.3);
  for (size_t i = 0; i < L.t.size(); ++i) {
    if (L.status[i] != 1 || L.t[i] < t0 || L.t[i] >= t1 || L.midi[i] < lo || L.midi[i] > hi) continue;
    ++s.frames;
    const double m = detAt(d, L.t[i]);
    if (m < 0) continue;
    ++s.voiced;
    if (std::fabs(m - L.midi[i]) >= 10.5) ++s.octave, s.at.push_back(L.t[i]);
  }
  return s;
}

// ------------------------------------------------------------------ clicks (the bench's definition, with times)
// tolMs > 0: the input side is the loudest input window within tolMs either side. Round 5: the strict count
// uses kStrictTolMs, so a click the singer made, which Live's moving read head carries a few ms off its
// nominal latency, is not counted as Autox's (m3_caro_straight at 36.44 s). The soft count is unchanged.
constexpr double kStrictTolMs = 4.0;
// Round 5: the soft count compares with the loudest input within 2 ms as well. A shifted voice moves its pulses in
// time (by up to a period, and Live splices read the input up to a period away), so a pulse that lands in a 2 ms
// stretch where the input's own pulse was a moment earlier was counted as a click: on the round-4 renders nearly
// every soft count was that (m2_long_straight_e Live: 11 to 31 counted, none against the input the head was reading).
constexpr double kSoftTolMs = 2.0;
std::vector<double> clickTimes(const std::vector<float>& in, const std::vector<float>& out, double sr, int lat, double factor, double tolMs = 0) {
  const int W = static_cast<int>(sr * 0.002);
  std::vector<double> eo, ei;
  for (size_t s = static_cast<size_t>(W + lat + 2); s + static_cast<size_t>(W) < out.size(); s += static_cast<size_t>(W)) {
    double a = 0, b = 0;
    for (int k = 0; k < W; ++k) {
      const size_t i = s + static_cast<size_t>(k);
      const double d2o = out[i] - 2 * out[i - 1] + out[i - 2];
      const size_t j = i - static_cast<size_t>(lat);
      const double d2i = j >= 2 && j < in.size() ? in[j] - 2 * in[j - 1] + in[j - 2] : 0.0;
      a += d2o * d2o, b += d2i * d2i;
    }
    eo.push_back(a / W + 1e-14), ei.push_back(b / W + 1e-14);
  }
  if (tolMs > 0) {
    const int nw = static_cast<int>(tolMs / 2.0);
    std::vector<double> m(ei.size(), 0.0);
    for (size_t k = 0; k < ei.size(); ++k)
      for (int q = -nw; q <= nw; ++q) {
        const long j = static_cast<long>(k) + q;
        if (j >= 0 && j < static_cast<long>(ei.size())) m[k] = std::max(m[k], ei[static_cast<size_t>(j)]);
      }
    ei = m;
  }
  std::vector<double> r;
  for (size_t k = 3; k + 3 < eo.size(); ++k) {
    const double nb = (eo[k - 3] + eo[k - 2] + eo[k + 2] + eo[k + 3]) / 4;
    if (eo[k] > factor * ei[k] && eo[k] > factor * nb && eo[k] > 1e-8)
      r.push_back(static_cast<double>(k * static_cast<size_t>(W) + static_cast<size_t>(W + 2)) / sr - static_cast<double>(lat) / sr);
  }
  return r;
}

// ------------------------------------------------------------------ rendering
PluginState stateOf(const std::vector<std::pair<int, double>>& v) {
  PluginState s = defaultPluginState(ax::kType);
  for (const auto& [k, x] : v)
    if (k >= 0 && static_cast<size_t>(k) < s.params.size()) s.params[static_cast<size_t>(k)] = static_cast<float>(x);
  return s;
}
int ipar(const PluginState& s, int k) { return static_cast<int>(std::lround(s.params[static_cast<size_t>(k)])); }

struct Rendered {
  std::vector<float> y;  // mono (L + R) / 2, latency taken off, same span as the input
  int latency = 0;
  double cpu = 0;
};
// Renders `in` (the processed span: pre-roll, window, tail) at block size kBlock; the output is moved back by
// the reported latency, so y[i] lines up with in[i].
Rendered render(const PluginState& st, const Audio& in) {
  Rendered r;
  auto fx = createEffect(st.type);
  ProcessContext ctx;
  ctx.sampleRate = in.sr;
  fx->prepareHost(st, in.sr);
  r.latency = fx->latencyFor(st, in.sr);
  const int n = static_cast<int>(in.x.size()) + r.latency;
  std::vector<float> L(static_cast<size_t>(n), 0.f), R;
  std::copy(in.x.begin(), in.x.end(), L.begin());
  R = L;
  const auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < n; i += kBlock) fx->process(st, ctx, L.data() + i, R.data() + i, std::min(kBlock, n - i));
  const auto t1 = std::chrono::steady_clock::now();
  r.cpu = 100.0 * std::chrono::duration<double>(t1 - t0).count() / (n / in.sr);
  r.y.resize(in.x.size());
  for (size_t i = 0; i < r.y.size(); ++i) r.y[i] = 0.5f * (L[i + static_cast<size_t>(r.latency)] + R[i + static_cast<size_t>(r.latency)]);
  return r;
}

// The note Autox aims at for a sung pitch m (its own rule: the nearest tuned note, ties to the nearer side),
// -1 when the note passes through. The caller adds the hysteresis.
int targetFor(double m, uint16_t tunePcs, uint16_t passPcs, double a4) {
  m += 12.0 * std::log2(440.0 / a4);
  const int c = static_cast<int>(std::lround(m));
  if (((passPcs >> (((c % 12) + 12) % 12)) & 1) || tunePcs == 0) return -1;
  for (int d = 0; d <= 36; ++d) {
    const int lo = c - d, hi = c + d;
    const bool al = lo >= 0 && ((tunePcs >> (lo % 12)) & 1), ah = hi <= 127 && ((tunePcs >> (hi % 12)) & 1);
    if (al && ah) return (m - lo <= hi - m) ? lo : hi;
    if (al) return lo;
    if (ah) return hi;
  }
  return -1;
}
void pcsOf(const PluginState& st, uint16_t& tune, uint16_t& pass) {
  const uint16_t scalePcs = ax::scalePitchClasses(ipar(st, ax::AxKey), ipar(st, ax::AxScale));
  tune = pass = 0;
  for (int k = 0; k < 12; ++k) {
    const int e = ax::effectiveNoteState(ipar(st, ax::AxNote0 + k), scalePcs, k);
    if (e == ax::NsTune) tune = static_cast<uint16_t>(tune | (1 << k));
    if (e == ax::NsPass) pass = static_cast<uint16_t>(pass | (1 << k));
  }
}

double quant(std::vector<double> v, double q) {
  if (v.empty()) return -1;
  std::sort(v.begin(), v.end());
  return v[std::min(v.size() - 1, static_cast<size_t>(q * static_cast<double>(v.size() - 1) + 0.5))];
}
std::string jsonTimes(const std::vector<double>& t, size_t cap = 40) {
  std::string s = "[";
  char b[32];
  for (size_t i = 0; i < t.size() && i < cap; ++i) {
    std::snprintf(b, sizeof b, "%s%.3f", i ? "," : "", t[i]);
    s += b;
  }
  return s + "]";
}
// Runs of frames (5 ms each) as [start, end] pairs, joined across gaps under 30 ms.
std::vector<std::pair<double, double>> runs(const std::vector<double>& t) {
  std::vector<std::pair<double, double>> r;
  for (double x : t) {
    if (!r.empty() && x - r.back().second < 0.03) r.back().second = x;
    else r.push_back({x, x});
  }
  return r;
}

struct Measured {
  double inMed = -1, inP90 = -1, outMed = -1, outP90 = -1;  // cents to the target
  double wrongOct = 0;                                       // % of compared frames an octave or more off the target
  int compared = 0, outLabelled = 0, inLabelled = 0;
  std::vector<double> glitch;  // frames > 75 ct off the target where the input was within 35 ct of it
  std::vector<double> lost;    // frames where the input has a clear pitch and the output has none (garbled or broken up)
  std::vector<double> octave;
  double glitchMs = 0;
};
// Pitch of output against target: in and out are the reference labels of input and (aligned) output, over
// the window [w0, w1) of the processed span; shift = Transpose + Fine (st).
Measured measure(const Labels& Li, const Labels& Lo, const PluginState& st, double w0, double w1, FILE* track) {
  Measured m;
  uint16_t tune, pass;
  pcsOf(st, tune, pass);
  const double a4 = st.params[ax::AxReference];
  const double shift = st.params[ax::AxTranspose] + st.params[ax::AxFine] / 100.0;
  const double ref = 12.0 * std::log2(a4 / 440.0);  // the target grid's offset from A440 (st)
  std::vector<double> ein, eout;
  int prev = -1;
  double lastT = -1;
  for (size_t i = 0; i < Li.t.size(); ++i) {
    const double t = Li.t[i];
    const double mi = Li.midi[i];
    // Autox's hysteresis: the note held so far stays while the voice is within 0.15 st of the midpoint past it
    // (followed on every labelled frame, from the start of the span; a gap over 0.3 s starts afresh)
    int n = -1;
    if (mi > 0) {
      n = targetFor(mi, tune, pass, a4);
      const double mm = mi + 12.0 * std::log2(440.0 / a4);
      if (prev >= 0 && t - lastT < 0.3 && n >= 0 && ((tune >> (prev % 12)) & 1) && std::fabs(mm - prev) <= std::fabs(mm - n) + 0.15) n = prev;
      prev = n, lastT = t;
    }
    if (t < w0 || t >= w1) continue;
    const double mo = labelAt(Lo, t);
    double tg = -1;
    if (mi > 0) {
      ++m.inLabelled;
      tg = n >= 0 ? n + ref : mi;  // a passed note: its own pitch is the target
      ein.push_back(std::fabs(mi - tg) * 100);
    }
    if (mo > 0) ++m.outLabelled;
    if (track && (i % 2 == 0)) std::fprintf(track, "%.3f,%.3f,%.3f,%.3f\n", t - w0, mi, mo, tg > 0 ? tg + shift : -1.0);
    if (mi > 0 && mo > 0) {
      ++m.compared;
      const double e = std::fabs(mo - (tg + shift));
      eout.push_back(e * 100);
      if (e >= 10.5) m.octave.push_back(t - w0);
      if (e > 0.75 && std::fabs(mi - tg) < 0.35) m.glitch.push_back(t - w0);
    }
    if (mi > 0 && mo < 0) m.lost.push_back(t - w0);
  }
  m.inMed = quant(ein, 0.5), m.inP90 = quant(ein, 0.9), m.outMed = quant(eout, 0.5), m.outP90 = quant(eout, 0.9);
  m.wrongOct = m.compared ? 100.0 * static_cast<double>(m.octave.size()) / m.compared : 0.0;
  // glitch time: runs of at least 3 frames (15 ms)
  std::vector<double> keep;
  for (auto& r : runs(m.glitch))
    if (r.second - r.first >= 0.0099) m.glitchMs += (r.second - r.first) * 1000 + 5, keep.push_back(r.first);
  m.glitch = keep;
  return m;
}

// The starts of runs of lost frames that last 50 ms or more.
std::vector<double> lostRuns(const std::vector<double>& lost) {
  std::vector<double> r;
  for (auto& q : runs(lost))
    if (q.second - q.first >= 0.045) r.push_back(q.first);
  return r;
}

void fade(std::vector<float>& x, double sr) {
  const size_t F = static_cast<size_t>(0.01 * sr);
  for (size_t i = 0; i < F && i < x.size(); ++i) {
    const float g = static_cast<float>(0.5 - 0.5 * std::cos(kPi * static_cast<double>(i) / static_cast<double>(F)));
    x[i] *= g, x[x.size() - 1 - i] *= g;
  }
}

// ------------------------------------------------------------------ plan mode
struct ClipCtx {
  std::string id;
  Audio span;          // pre-roll + window + tail
  double w0 = 0, w1 = 0;  // the window inside the span (s)
  int voice = ax::VcAltoTenor;
  Labels labels;
  std::vector<float> dry;  // the window, faded, at the target loudness
  double dryGain = 1, dryLufs = 0;
  DetTrack det[ax::VcCount];
  bool detDone[ax::VcCount] = {};
};

void renderOne(ClipCtx& c, const std::string& sid, const std::vector<std::pair<int, double>>& params, const std::string& out, FILE* jl) {
  const PluginState st = stateOf(params);
  const Rendered r = render(st, c.span);
  Audio aligned;
  aligned.sr = c.span.sr;
  aligned.x = r.y;
  const Labels Lo = label(aligned);
  const std::string name = c.id + "__" + sid;
  FILE* track = std::fopen((out + "/track/" + name + ".csv").c_str(), "w");
  if (track) std::fprintf(track, "t,in,out,target\n");
  const Measured m = measure(c.labels, Lo, st, c.w0, c.w1, track);
  if (track) std::fclose(track);
  // clicks on the window (aligned: latency 0), the input faded as the output is
  const size_t i0 = static_cast<size_t>(c.w0 * c.span.sr), i1 = std::min(c.span.x.size(), static_cast<size_t>(c.w1 * c.span.sr));
  std::vector<float> win(r.y.begin() + static_cast<long>(i0), r.y.begin() + static_cast<long>(i1));
  std::vector<float> inWin(c.span.x.begin() + static_cast<long>(i0), c.span.x.begin() + static_cast<long>(i1));
  const std::vector<double> soft = clickTimes(inWin, win, c.span.sr, 0, 10, kSoftTolMs), strict = clickTimes(inWin, win, c.span.sr, 0, 100, kStrictTolMs);
  const size_t strictRaw = clickTimes(inWin, win, c.span.sr, 0, 100).size();  // (the meter of rounds 1 to 4)
  const size_t softRaw = clickTimes(inWin, win, c.span.sr, 0, 10).size();  // (the soft meter of rounds 1 to 4)
  fade(win, c.span.sr);
  const double l = lufs(win, c.span.sr);
  const double g = std::pow(10.0, (c.dryLufs + 20 * std::log10(c.dryGain) - l) / 20.0);
  for (float& v : win) v = static_cast<float>(v * g);
  writeWavF32(out + "/wav/" + name + ".wav", win, c.span.sr);
  // the detector's octave slips at this setting's voice range
  const int voice = std::clamp(ipar(st, ax::AxVoice), 0, ax::VcCount - 1);
  if (!c.detDone[voice]) c.det[voice] = detect(c.span, voice, std::clamp(ipar(st, ax::AxEngine), 0, ax::EnCount - 1)), c.detDone[voice] = true;
  Slips sl = slips(c.det[voice], c.labels, voice, c.w0, c.w1);
  for (double& t : sl.at) t -= c.w0;
  std::fprintf(jl,
               "{\"clip\":\"%s\",\"setting\":\"%s\",\"file\":\"%s\",\"latency\":%d,\"cpu\":%.2f,\"gainDb\":%.2f,\"peak\":%.3f,"
               "\"softClicks\":%zu,\"strictClicks\":%zu,\"strictRaw\":%zu,\"softRaw\":%zu,\"softAt\":%s,\"strictAt\":%s,"
               "\"wrongOctavePct\":%.2f,\"octaveAt\":%s,\"detectorOctavePct\":%.2f,\"detectorOctaveAt\":%s,"
               "\"inMedCt\":%.1f,\"inP90Ct\":%.1f,\"outMedCt\":%.1f,\"outP90Ct\":%.1f,\"compared\":%d,\"inLabelled\":%d,\"outLabelled\":%d,"
               "\"glitchMs\":%.0f,\"glitchAt\":%s,\"lostPct\":%.2f,\"lostAt\":%s}\n",
               c.id.c_str(), sid.c_str(), name.c_str(), r.latency, r.cpu, 20 * std::log10(g), peakOf(win), soft.size(), strict.size(), strictRaw, softRaw,
               jsonTimes(soft).c_str(), jsonTimes(strict).c_str(), m.wrongOct, jsonTimes(m.octave).c_str(), sl.pct(), jsonTimes(sl.at).c_str(), m.inMed,
               m.inP90, m.outMed, m.outP90, m.compared, m.inLabelled, m.outLabelled, m.glitchMs, jsonTimes(m.glitch).c_str(),
               m.inLabelled ? 100.0 * static_cast<double>(m.lost.size()) / m.inLabelled : 0.0, jsonTimes(lostRuns(m.lost)).c_str());
  std::fflush(jl);
  std::printf("render %s cpu=%.1f%% soft=%zu strict=%zu oct=%.2f out=%.0f/%.0fct glitch=%.0fms\n", name.c_str(), r.cpu, soft.size(), strict.size(), m.wrongOct, m.outMed,
              m.outP90, m.glitchMs);
}

bool loadClip(ClipCtx& c, const std::string& path, double start, double len, const std::string& out) {
  Audio full;
  if (!readWavMono(path, full) || full.sr != 48000) {
    std::printf("# cannot read %s (48 kHz expected)\n", path.c_str());
    return false;
  }
  const double dur = static_cast<double>(full.x.size()) / full.sr;
  start = std::clamp(start, 0.0, dur);
  const double end = std::min(dur, start + len);
  const double pre = std::min(0.5, start), post = std::min(0.3, dur - end);
  const size_t s0 = static_cast<size_t>((start - pre) * full.sr), s1 = static_cast<size_t>((end + post) * full.sr);
  c.span.sr = full.sr;
  c.span.x.assign(full.x.begin() + static_cast<long>(s0), full.x.begin() + static_cast<long>(std::min(s1, full.x.size())));
  c.w0 = pre, c.w1 = pre + (end - start);
  c.labels = label(c.span);
  for (bool& d : c.detDone) d = false;
  const size_t i0 = static_cast<size_t>(c.w0 * c.span.sr), i1 = std::min(c.span.x.size(), static_cast<size_t>(c.w1 * c.span.sr));
  c.dry.assign(c.span.x.begin() + static_cast<long>(i0), c.span.x.begin() + static_cast<long>(i1));
  fade(c.dry, c.span.sr);
  c.dryLufs = lufs(c.dry, c.span.sr);
  c.dryGain = std::pow(10.0, (kTargetLufs - c.dryLufs) / 20.0);
  for (float& v : c.dry) v = static_cast<float>(v * c.dryGain);
  if (out.empty()) return true;  // (check mode: nothing written)
  writeWavF32(out + "/wav/" + c.id + "__dry.wav", c.dry, c.span.sr);
  FILE* tr = std::fopen((out + "/track/" + c.id + "__dry.csv").c_str(), "w");
  if (tr) {
    std::fprintf(tr, "t,in\n");
    for (size_t i = 0; i < c.labels.t.size(); i += 2)
      if (c.labels.t[i] >= c.w0 && c.labels.t[i] < c.w1) std::fprintf(tr, "%.3f,%.3f\n", c.labels.t[i] - c.w0, c.labels.midi[i]);
    std::fclose(tr);
  }
  std::printf("clip %s %.2f..%.2f s lufs %.1f gain %.1f dB peak %.3f\n", c.id.c_str(), start, end, c.dryLufs, 20 * std::log10(c.dryGain), peakOf(c.dry));
  return true;
}

int runPlan(const char* plan, const std::string& out) {
  FILE* f = std::fopen(plan, "r");
  if (!f) return 2;
  FILE* jl = std::fopen((out + "/metrics.jsonl").c_str(), "a");
  if (!jl) return 2;
  ClipCtx c;
  bool ok = false;
  char line[4096];
  while (std::fgets(line, sizeof line, f)) {
    std::vector<std::string> tok;
    for (char* p = std::strtok(line, "\t\n"); p; p = std::strtok(nullptr, "\t\n")) tok.push_back(p);
    if (tok.empty()) continue;
    if (tok[0] == "C" && tok.size() >= 6) {
      c.id = tok[1];
      c.voice = std::atoi(tok[5].c_str());
      ok = loadClip(c, tok[2], std::atof(tok[3].c_str()), std::atof(tok[4].c_str()), out);
    } else if (tok[0] == "R" && tok.size() >= 2 && ok) {
      std::vector<std::pair<int, double>> p;
      for (size_t k = 2; k < tok.size(); ++k) {
        const size_t e = tok[k].find('=');
        if (e != std::string::npos) p.push_back({std::atoi(tok[k].substr(0, e).c_str()), std::atof(tok[k].substr(e + 1).c_str())});
      }
      renderOne(c, tok[1], p, out, jl);
    }
  }
  std::fclose(f);
  std::fclose(jl);
  return 0;
}

// ------------------------------------------------------------------ analyze mode
void analyzeClip(const std::string& path, const std::string& name, const std::string& out) {
  Audio a;
  if (!readWavMono(path, a)) return;
  const int voice = name[0] == 'm' ? ax::VcLowMale : ax::VcAltoTenor;
  const Labels L = label(a);
  const double dur = static_cast<double>(a.x.size()) / a.sr;
  FILE* f = std::fopen((out + "/analyze/" + name + ".txt").c_str(), "w");
  if (!f) return;
  float pc[12] = {};
  int lab = 0;
  for (size_t i = 0; i < L.t.size(); ++i)
    if (L.status[i] == 1) {
      ++lab;
      const double r = std::round(L.midi[i]);
      if (std::fabs(L.midi[i] - r) < 0.35) pc[static_cast<int>(r) % 12] += static_cast<float>(L.hop);
    }
  int key = 0, scale = 0;
  float share = 0;
  const bool keyOk = ax::guessKey(pc, key, scale, share);
  std::fprintf(f, "duration %.3f\nvoice %d\nlabelled %d\nkey %d %d %.3f %d\n", dur, voice, lab, key, scale, share, keyOk ? 1 : 0);
  const DetTrack d = detect(a, voice, ax::EnLive);
  const Slips sl = slips(d, L, voice, 0, dur);
  std::fprintf(f, "detector_octave %.3f %d %s\n", sl.pct(), sl.voiced, jsonTimes(sl.at, 400).c_str());
  const int engines[3] = {ax::EnLive, ax::EnStudio, ax::EnLiveHq};
  const char* names[3] = {"live", "studio", "livehq"};
  for (int e = 0; e < 3; ++e) {
    const PluginState st = stateOf({{ax::AxSpeed, 1}, {ax::AxEngine, engines[e]}, {ax::AxVoice, voice}});
    const Rendered r = render(st, a);
    const std::vector<double> soft = clickTimes(a.x, r.y, a.sr, 0, 10, kSoftTolMs), strict = clickTimes(a.x, r.y, a.sr, 0, 100, kStrictTolMs);
    Audio o;
    o.sr = a.sr, o.x = r.y;
    const Labels Lo = label(o);
    const Measured m = measure(L, Lo, st, 0, dur, nullptr);
    std::fprintf(f, "%s cpu %.2f soft %zu strict %zu oct %.3f outmed %.1f outp90 %.1f glitchms %.0f\n", names[e], r.cpu, soft.size(), strict.size(), m.wrongOct, m.outMed,
                 m.outP90, m.glitchMs);
    std::fprintf(f, "%s_soft %s\n%s_strict %s\n%s_octave %s\n%s_glitch %s\n", names[e], jsonTimes(soft, 400).c_str(), names[e], jsonTimes(strict, 400).c_str(),
                 names[e], jsonTimes(m.octave, 400).c_str(), names[e], jsonTimes(m.glitch, 400).c_str());
  }
  // the labels, 10 ms apart: time and MIDI (-1 not labelled)
  std::fprintf(f, "labels");
  for (size_t i = 0; i < L.t.size(); i += 2) std::fprintf(f, " %.2f:%.2f", L.t[i], L.midi[i]);
  std::fprintf(f, "\n");
  std::fclose(f);
  std::printf("analyzed %s\n", name.c_str());
}

// ------------------------------------------------------------------ self-check
Audio synthVoice(double seconds, double sr) {
  Audio a;
  a.sr = sr;
  a.x.resize(static_cast<size_t>(seconds * sr));
  double ph = 0;
  for (size_t i = 0; i < a.x.size(); ++i) {
    const double t = static_cast<double>(i) / sr;
    const double m = 57.3 + 0.25 * std::sin(2 * kPi * 0.8 * t);  // around A3, 30 ct sharp, drifting
    ph += midiHz(m) / sr;
    ph -= std::floor(ph);
    double v = 0;
    for (int k = 1; k <= 12; ++k) v += std::sin(2 * kPi * k * ph) / k * (k == 3 ? 1.5 : 1.0);
    const double env = std::clamp(t / 0.05, 0.0, 1.0) * std::clamp((seconds - t) / 0.05, 0.0, 1.0);
    a.x[i] = static_cast<float>(0.2 * v * env);
  }
  return a;
}

// Round 5: the times (s) of the 10 ms frames where the output's rise in level, averaged over the bins from 200 Hz to
// 6 kHz of a 1024-point spectrum (dB), beats the input's at the same time by more than 3 dB: a voice whose grains
// break up into a buzz (the spectrum smears with every broken grain), not the notes and consonants the input has too.
std::vector<double> buzzTimes(const std::vector<float>& in, const std::vector<float>& out, double sr) {
  static gl::pitch::Fft fft;
  constexpr int N = 1024;
  fft.setSize(N);
  const size_t H = static_cast<size_t>(0.01 * sr);
  const int b0 = static_cast<int>(200.0 * N / sr), b1 = static_cast<int>(6000.0 * N / sr);
  auto flux = [&](const std::vector<float>& x) {
    std::vector<double> f, prev, cur(static_cast<size_t>(b1 - b0)), re(N), im(N);
    for (size_t s = 0; s + N <= x.size(); s += H) {
      for (int i = 0; i < N; ++i)
        re[static_cast<size_t>(i)] = x[s + static_cast<size_t>(i)] * (0.5 - 0.5 * std::cos(2 * kPi * i / N)), im[static_cast<size_t>(i)] = 0;
      fft.run(re.data(), im.data(), false);
      double v = 0;
      for (int b = b0; b < b1; ++b) {
        const size_t j = static_cast<size_t>(b - b0);
        cur[j] = 10 * std::log10(re[static_cast<size_t>(b)] * re[static_cast<size_t>(b)] + im[static_cast<size_t>(b)] * im[static_cast<size_t>(b)] + 1e-14);
        if (!prev.empty()) v += std::max(0.0, cur[j] - prev[j]);
      }
      f.push_back(v / (b1 - b0));
      prev = cur;
    }
    return f;
  };
  const std::vector<double> fi = flux(in), fo = flux(out);
  std::vector<double> r;
  for (size_t k = 1; k < std::min(fi.size(), fo.size()); ++k)
    if (fo[k] - fi[k] > 3.0) r.push_back(static_cast<double>(k * H) / sr);
  return r;
}

// ------------------------------------------------------------------ check mode (round 5)
// AUTOX_LISTEN_CHECK=<folder of the 48 kHz clips>: the listening round's problem windows, rendered as the plan
// renders them and asserted. Each check was written to fail on the build before its fix (see the round-5 report).
// AUTOX_LISTEN_CHECK_ONLY=<substring> limits them.
struct Got {
  Measured m;
  std::vector<double> soft, strict;  // (window times, s)
  size_t strictRaw = 0, softRaw = 0;
  std::vector<double> buzz;  // (window times, s)
};
using Ps = std::vector<std::pair<int, double>>;
struct Check {
  std::string name;  // "<fix>: <clip>/<setting>"
  std::string clip;
  double start, len;
  int voice;
  Ps params;
  std::function<bool(const Got&)> ok;
};
size_t countIn(const std::vector<double>& t, double a, double b) {
  return static_cast<size_t>(std::count_if(t.begin(), t.end(), [&](double x) { return x >= a && x < b; }));
}
bool near(const std::vector<double>& t, double at, double tol) {
  return std::any_of(t.begin(), t.end(), [&](double x) { return std::fabs(x - at) <= tol; });
}
std::vector<Check> windowChecks() {
  using namespace ax;
  const Ps fry = {{AxVoice, VcLowMale}, {AxKey, 11}, {AxScale, 1}};
  auto with = [](Ps a, const Ps& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
  };
  std::vector<Check> c;
  // 6: the singer's own mouth click (36.44 s in the full clip) is not a strict click of Live's
  c.push_back({"6: m3_caro_straight/live_hard", "m3_caro_straight", 29.25, 9.0, VcLowMale,
               {{AxVoice, VcLowMale}, {AxEngine, EnLive}, {AxSpeed, 1}},
               [](const Got& g) { return g.strict.empty() && g.strictRaw >= 1; }});
  // 1: a low male voice sinking into creak: under 1 % of frames an octave off on every engine, no new clicks
  {
    const double win[2] = {11.75, 9.0};
    struct E {
      const char* n;
      Ps p;
      size_t soft;  // the soft clicks of the build before (not to grow; the round-5 meter)
    };
    const E es[] = {{"live_hard", {{AxEngine, EnLive}, {AxSpeed, 1}}, 2},
                    {"studio_hard", {{AxEngine, EnStudio}, {AxSpeed, 1}}, 0},
                    {"livehq_hard", {{AxEngine, EnLiveHq}, {AxSpeed, 1}}, 0},
                    {"livehq_natural", {{AxEngine, EnLiveHq}, {AxSpeed, 40}, {AxHumanize, 0.4}}, 0},
                    {"studio_hard_bass", {{AxEngine, EnStudio}, {AxSpeed, 1}, {AxVoice, VcBass}}, 0}};
    for (const E& e : es) {
      const size_t soft = e.soft;
      c.push_back({std::string("1: m3_scales_vocal_fry_o/") + e.n, "m3_scales_vocal_fry_o", win[0], win[1], VcLowMale, with(fry, e.p),
                   [soft](const Got& g) { return g.m.wrongOct < 1.0 && g.strict.empty() && g.soft.size() <= soft; }});
    }
  }
  // 2: Live HQ does not flicker an octave for a single period on fast loud runs
  c.push_back({"2: m4_arpeggios_f_fast_forte_u/livehq_hard", "m4_arpeggios_f_fast_forte_u", 0.0, 3.375, VcLowMale,
               {{AxVoice, VcLowMale}, {AxEngine, EnLiveHq}, {AxSpeed, 1}},
               [](const Got& g) { return !near(g.m.octave, 2.10, 0.04) && !near(g.m.octave, 2.30, 0.04) && g.m.wrongOct < 0.25; }});
  c.push_back({"2: m10_scales_belt_u/livehq_hard", "m10_scales_belt_u", 0.0, 5.812, VcLowMale, {{AxVoice, VcLowMale}, {AxEngine, EnLiveHq}, {AxSpeed, 1}},
               [](const Got& g) { return !near(g.m.octave, 2.31, 0.04) && g.m.wrongOct < 0.35; }});
  // 3: Studio with Throat +4 on a loud belt with a wide vibrato does not break into a buzz (from 3.7 s); the same
  // render without Throat stays free of it
  {
    const Ps belt = {{AxVoice, VcLowMale}, {AxEngine, EnStudio}, {AxSpeed, 25}};
    c.push_back({"3: m10_scales_belt_u/studio_throat_up4", "m10_scales_belt_u", 0.0, 5.812, VcLowMale, with(belt, {{AxThroat, 4}}),
                 [](const Got& g) { return countIn(g.buzz, 3.6, 5.7) <= 4 && g.strict.empty(); }});
    c.push_back({"3: m10_scales_belt_u/studio25", "m10_scales_belt_u", 0.0, 5.812, VcLowMale, belt,
                 [](const Got& g) { return g.buzz.size() <= 3 && g.strict.empty(); }});
  }
  // 4: Live on a low held note: the soft clicks counted at 0.3 to 2.0 s were the voice's own pulses read a moment
  // off by the head (none against the input the head was reading), not splices; the round-5 meter counts none
  for (const auto& e : {std::make_pair("live_hard", Ps{{AxSpeed, 1}}), std::make_pair("live_natural", Ps{{AxSpeed, 40}, {AxHumanize, 0.4}})})
    c.push_back({std::string("4: m2_long_straight_e/") + e.first, "m2_long_straight_e", 0.25, 9.0, VcLowMale,
                 with({{AxVoice, VcLowMale}, {AxEngine, EnLive}}, e.second),
                 [](const Got& g) { return countIn(g.soft, 0.3, 2.0) == 0 && g.softRaw >= 5 && g.strict.empty(); }});
  // 5: Studio a fifth down: no tick at the note start at 0.75 s (the note read an octave and a fifth up for 40 ms),
  // no buzz on the wide vibrato
  {
    const Ps down = {{AxEngine, EnStudio}, {AxSpeed, 25}, {AxTranspose, -7}};
    c.push_back({"5: m2_dona_straight/shift_down7", "m2_dona_straight", 11.25, 9.0, VcLowMale, with(down, {{AxVoice, VcLowMale}}),
                 [](const Got& g) { return countIn(g.buzz, 0.7, 0.9) == 0 && g.strict.empty(); }});
    // (not fixed in round 5, kept from growing: the build before had buzz 5 and 0 here)
    c.push_back({"5: f3_scales_belt_e/shift_down7", "f3_scales_belt_e", 1.5, 9.0, VcAltoTenor, with(down, {{AxVoice, VcAltoTenor}}),
                 [](const Got& g) { return g.buzz.size() <= 5 && g.strict.empty(); }});
    c.push_back({"5: m7_arpeggios_vibrato_e/shift_down7", "m7_arpeggios_vibrato_e", 0.25, 9.0, VcLowMale,
                 with(down, {{AxVoice, VcLowMale}, {AxKey, 1}, {AxScale, 1}}), [](const Got& g) { return g.buzz.empty() && g.strict.empty(); }});
  }
  return c;
}
int runChecks(const std::string& dir) {
  const char* only = std::getenv("AUTOX_LISTEN_CHECK_ONLY");
  std::string last;
  ClipCtx c;
  bool loaded = false;
  for (const Check& k : windowChecks()) {
    if (only && k.name.find(only) == std::string::npos) continue;
    const std::string key = k.clip + "@" + std::to_string(k.start);
    if (key != last) {
      c.id = k.clip;
      c.voice = k.voice;
      loaded = loadClip(c, dir + "/" + k.clip + ".wav", k.start, k.len, "");
      last = key;
    }
    if (!loaded) {
      expect(false, ("clip found: " + k.clip).c_str());
      continue;
    }
    const PluginState st = stateOf(k.params);
    const Rendered r = render(st, c.span);
    Audio o;
    o.sr = c.span.sr, o.x = r.y;
    Got g;
    g.m = measure(c.labels, label(o), st, c.w0, c.w1, nullptr);
    const size_t i0 = static_cast<size_t>(c.w0 * c.span.sr), i1 = std::min(c.span.x.size(), static_cast<size_t>(c.w1 * c.span.sr));
    const std::vector<float> win(r.y.begin() + static_cast<long>(i0), r.y.begin() + static_cast<long>(i1));
    const std::vector<float> inWin(c.span.x.begin() + static_cast<long>(i0), c.span.x.begin() + static_cast<long>(i1));
    g.soft = clickTimes(inWin, win, c.span.sr, 0, 10, kSoftTolMs);
    g.softRaw = clickTimes(inWin, win, c.span.sr, 0, 10).size();
    g.strict = clickTimes(inWin, win, c.span.sr, 0, 100, kStrictTolMs);
    g.strictRaw = clickTimes(inWin, win, c.span.sr, 0, 100).size();
    g.buzz = buzzTimes(inWin, win, c.span.sr);
    std::printf("# %s: octave %.2f %% %s soft %zu %s (raw %zu) strict %zu (raw %zu) buzz %zu %s glitch %.0f ms lost %.1f %% out %.1f/%.1f ct\n",
                k.name.c_str(), g.m.wrongOct, jsonTimes(g.m.octave, 12).c_str(), g.soft.size(), jsonTimes(g.soft, 12).c_str(), g.softRaw,
                g.strict.size(), g.strictRaw, g.buzz.size(), jsonTimes(g.buzz, 60).c_str(), g.m.glitchMs,
                g.m.inLabelled ? 100.0 * static_cast<double>(g.m.lost.size()) / g.m.inLabelled : 0.0, g.m.outMed, g.m.outP90);
    expect(k.ok(g), k.name.c_str());
  }
  return finish();
}

// ------------------------------------------------------------------ dump mode (round 5, a diagnostic)
// AUTOX_LISTEN_DUMP="<wav> <start s> <len s> <voice> <engine> <key> <scale> <speed ms> <transpose> <throat>":
// the core Processor (hard settings only: no Humanize, Flex or vibrato) run sample by sample; one line per
// detector estimate with the detector's view, the controller and the shift, and the reference labels of the input
// and of the aligned output at that time (window time, s).
int runDump(const char* spec) {
  char path[2048];
  double start, len, speed, tr, throat;
  int voice, engine, key, scale;
  if (std::sscanf(spec, "%2047s %lf %lf %d %d %d %d %lf %lf %lf", path, &start, &len, &voice, &engine, &key, &scale, &speed, &tr, &throat) != 10) return 2;
  ClipCtx c;
  c.id = "dump";
  if (!loadClip(c, path, start, len, "")) return 2;
  static core::Processor p;
  if (std::getenv("AUTOX_LISTEN_NO_CREAK")) p.setCreakGuard(false);  // (the detector as before round 5)
  p.configure(c.span.sr, ax::kVoiceLo[voice], ax::kVoiceHi[voice], engine);
  core::Detector probe = p.detector();
  probe.setTracking(0.5);
  core::Settings s;
  const uint16_t pcs = ax::scalePitchClasses(key, scale);
  s.tunePcs = pcs, s.passPcs = 0, s.speedMs = speed, s.shiftSemis = tr;
  core::Frame f;
  f.engine = engine, f.voice = voice, f.throatSemis = engine != ax::EnLive ? throat : 0.0;
  std::vector<float> L(c.span.x.size() + 20000, 0.f), R;
  std::copy(c.span.x.begin(), c.span.x.end(), L.begin());
  R = L;
  struct Row {
    double t, midi, conf, dh, dd, sung, shift, sp;
    int v, fry, target;
  };
  std::vector<Row> rows;
  double prevP = 0;
  // the share of the frame's newest half under 0.6 x the reading's pitch (the creak guard's 4th-order low-pass)
  auto lowShare = [&](size_t end, double hz) {
    const size_t M = static_cast<size_t>(2 * probe.window());
    if (hz <= 0 || end < M) return -1.0;
    const double w = 2 * kPi * 0.6 * hz / c.span.sr, cw = std::cos(w), sw = std::sin(w);
    const double qs[2] = {0.5411961, 1.3065630};
    double cf[2][5], z[2][2] = {}, el = 0, et = 0;
    for (int k = 0; k < 2; ++k) {
      const double al = sw / (2 * qs[k]), a0 = 1 + al;
      cf[k][0] = (1 - cw) * 0.5 / a0, cf[k][1] = (1 - cw) / a0, cf[k][2] = cf[k][0], cf[k][3] = -2 * cw / a0, cf[k][4] = (1 - al) / a0;
    }
    for (size_t j = end - M; j < end; ++j) {
      const double x = c.span.x[j];
      double y = x;
      for (int k = 0; k < 2; ++k) {
        const double v = cf[k][0] * y + z[k][0];
        z[k][0] = cf[k][1] * y - cf[k][3] * v + z[k][1];
        z[k][1] = cf[k][2] * y - cf[k][4] * v;
        y = v;
      }
      if (j >= end - M / 2) el += y * y, et += x * x;
    }
    return et > 0 ? el / et : -1.0;
  };
  double lastD = -1;
  std::vector<double> heads(L.size(), 0.0);
  for (size_t i = 0; i < L.size(); ++i) {
    p.process(s, f, &L[i], &R[i], 1);
    if (engine == ax::EnLive) {  // Live's splices: the read head jumping (output time, s)
      const double d = p.liveDelay();
      heads[i] = d;
      if (lastD >= 0 && std::fabs(d - lastD) > 4) std::printf("splice %.4f %.1f -> %.1f\n", (static_cast<double>(i) - p.latency()) / c.span.sr - c.w0, lastD, d);
      lastD = d;
    }
    if (i < c.span.x.size() && probe.push(c.span.x[i])) {
      const double P = probe.period();
      Row r{static_cast<double>(i) / c.span.sr - (probe.window() + (probe.voiced() ? P : 0)) * 0.5 / c.span.sr - c.w0,
            probe.voiced() ? hzMidi(probe.hz()) : -1, probe.confidence(), probe.dipAt(prevP), lowShare(i + 1, probe.hz()),
            p.controller().voiced() ? p.controller().sung() : -1, p.lastShift(), p.synthPeriod(), probe.voiced() ? 1 : 0, probe.fryRead() ? 1 : 0,
            p.controller().target()};
      rows.push_back(r);
      if (probe.voiced()) prevP = P;
    }
  }
  const int lat = p.latency();
  Audio o;
  o.sr = c.span.sr;
  o.x.assign(L.begin() + lat, L.begin() + lat + static_cast<long>(c.span.x.size()));
  const Labels Lo = label(o);
  if (engine == ax::EnLive) {
    // soft clicks against the input where the read head actually reads it (not at the nominal latency)
    std::vector<float> src(o.x.size(), 0.f);
    for (size_t i = 0; i < src.size(); ++i) {
      const double pos = static_cast<double>(i + static_cast<size_t>(lat)) - heads[i + static_cast<size_t>(lat)];
      const long a = static_cast<long>(std::floor(pos));
      const double fr = pos - static_cast<double>(a);
      if (a >= 0 && a + 1 < static_cast<long>(c.span.x.size()))
        src[i] = static_cast<float>(c.span.x[static_cast<size_t>(a)] * (1 - fr) + c.span.x[static_cast<size_t>(a + 1)] * fr);
    }
    const size_t i0 = static_cast<size_t>(c.w0 * c.span.sr), i1 = std::min(o.x.size(), static_cast<size_t>(c.w1 * c.span.sr));
    const std::vector<float> ow(o.x.begin() + static_cast<long>(i0), o.x.begin() + static_cast<long>(i1));
    const std::vector<float> iw(c.span.x.begin() + static_cast<long>(i0), c.span.x.begin() + static_cast<long>(i1));
    const std::vector<float> sw(src.begin() + static_cast<long>(i0), src.begin() + static_cast<long>(i1));
    std::printf("soft_nominal %s\nsoft_at_head %s\n", jsonTimes(clickTimes(iw, ow, c.span.sr, 0, 10), 80).c_str(),
                jsonTimes(clickTimes(sw, ow, c.span.sr, 0, 10), 80).c_str());
  }
  std::printf("t det conf fry dipOld lowShare sung target shift synthP inLabel outLabel\n");
  for (const Row& r : rows)
    if (r.t >= -0.1 && r.t < c.w1 - c.w0 + 0.1)
      std::printf("%.4f %.2f %.3f %d %.3f %.3f %.2f %d %.2f %.1f %.2f %.2f\n", r.t, r.midi, r.conf, r.fry, r.dh, r.dd, r.sung, r.target, r.shift, r.sp,
                  labelAt(c.labels, r.t + c.w0), labelAt(Lo, r.t + c.w0));
  return 0;
}

}  // namespace

int main() {
  if (const char* dir = std::getenv("AUTOX_LISTEN_CHECK")) return runChecks(dir);
  if (const char* spec = std::getenv("AUTOX_LISTEN_DUMP")) return runDump(spec);
  const char* outDir = std::getenv("AUTOX_LISTEN_OUT");
  if (const char* plan = std::getenv("AUTOX_LISTEN_PLAN")) {
    if (!outDir) return 2;
    return runPlan(plan, outDir);
  }
  if (const char* dir = std::getenv("AUTOX_LISTEN_ANALYZE")) {
    if (!outDir) return 2;
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
      const std::string n = e.path().filename().string();
      if (n.size() > 4 && n.compare(n.size() - 4, 4, ".wav") == 0) names.push_back(n);
    }
    std::sort(names.begin(), names.end());
    const char* only = std::getenv("AUTOX_LISTEN_ONLY");
    for (const std::string& n : names)
      if (!only || n.find(only) != std::string::npos) analyzeClip(std::string(dir) + "/" + n, n.substr(0, n.size() - 4), outDir);
    return 0;
  }

  // ---- self-check: a synthetic voice 30 ct sharp, hard-tuned on Studio, measured as the listening renders are
  ClipCtx c;
  c.id = "selfcheck";
  c.span = synthVoice(2.5, 48000);
  c.w0 = 0.3, c.w1 = 2.3;
  c.labels = label(c.span);
  int lab = 0;
  for (int s : c.labels.status) lab += s == 1;
  expect(lab > 300, "the labeller reads the synthetic voice");
  const PluginState st = stateOf({{ax::AxSpeed, 1}, {ax::AxEngine, ax::EnStudio}, {ax::AxVoice, ax::VcLowMale}});
  const Rendered r = render(st, c.span);
  expect(r.latency > 0 && r.y.size() == c.span.x.size(), "the render is aligned to its input");
  Audio o;
  o.sr = 48000, o.x = r.y;
  const Labels Lo = label(o);
  const Measured m = measure(c.labels, Lo, st, c.w0, c.w1, nullptr);
  std::printf("# self-check: in %.0f/%.0f ct, out %.0f/%.0f ct, octave %.2f %%, glitch %.0f ms, cpu %.1f %%\n", m.inMed, m.inP90, m.outMed, m.outP90, m.wrongOct,
              m.glitchMs, r.cpu);
  expect(m.inMed > 15 && m.outMed >= 0 && m.outMed < 8, "hard tune pulls the voice onto the note (median error under 8 ct)");
  expect(m.outP90 >= 0 && m.outP90 < 15 && m.glitchMs == 0, "no frame of the tuned voice is left off the note (p90 under 15 ct)");
  expect(m.wrongOct == 0, "no octave errors on a plain voice");
  std::vector<float> y(r.y.begin() + 14400, r.y.begin() + 110400), x(c.span.x.begin() + 14400, c.span.x.begin() + 110400);
  const double lx = lufs(x, 48000), ly = lufs(y, 48000);
  expect(std::isfinite(lx) && std::isfinite(ly) && std::fabs(lx - ly) < 1.0, "loudness is kept within 1 LU by the correction");
  // a 1 kHz sine at -20 dBFS RMS reads about -20 LUFS (+0.6 for the K-weighting's lift at 1 kHz)
  std::vector<float> sine(48000 * 3);
  for (size_t i = 0; i < sine.size(); ++i) sine[i] = static_cast<float>(0.1414 * std::sin(2 * kPi * 1000.0 * static_cast<double>(i) / 48000.0));
  const double ls = lufs(sine, 48000);
  std::printf("# 1 kHz at -20 dB RMS: %.2f LUFS\n", ls);
  expect(std::fabs(ls - (-20.0 + 0.0)) < 1.0, "the loudness meter reads a known tone");
  expect(clickTimes(x, y, 48000, 0, 100).empty(), "no strict clicks on the synthetic voice");
  // round 5: a click in the input that the output carries 3 ms late (Live's read head) is the singer's, not a
  // strict click; one the input does not have at all still is
  {
    std::vector<float> in(48000);
    for (size_t i = 0; i < in.size(); ++i) in[i] = static_cast<float>(0.05 * std::sin(2 * kPi * 150.0 * static_cast<double>(i) / 48000.0));
    std::vector<float> late = in;
    in[24000] += 0.5f, late[24144] += 0.5f;
    expect(!clickTimes(in, late, 48000, 0, 100).empty(), "the old meter counts a click carried 3 ms late");
    expect(clickTimes(in, late, 48000, 0, 100, kStrictTolMs).empty(), "the strict meter leaves out a click carried 3 ms late");
    std::vector<float> extra = in;
    extra[12000] += 0.5f;
    expect(!clickTimes(in, extra, 48000, 0, 100, kStrictTolMs).empty(), "the strict meter still counts a click the input does not have");
    expect(!clickTimes(in, extra, 48000, 0, 10, kSoftTolMs).empty(), "the soft meter still counts a click the input does not have");
    // a sharp pulse train (a voice's pulses) played back 1.5 ms later, as a shift moves them: not a click
    std::vector<float> pu(48000, 0.f), pl(48000, 0.f);
    for (size_t i = 200; i + 80 < pu.size(); i += 400) pu[i] = 0.4f, pl[i + 72] = 0.4f;
    expect(!clickTimes(pu, pl, 48000, 0, 10).empty(), "the old soft meter counts pulses moved 1.5 ms");
    expect(clickTimes(pu, pl, 48000, 0, 10, kSoftTolMs).empty(), "the soft meter leaves out pulses moved 1.5 ms");
  }
  return finish();
}
