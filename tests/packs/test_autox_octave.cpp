// Gridline - Autox octave reliability (K-466): how often the live pitch detector, as Autox runs it,
// reads a note an octave (or a twelfth) away from the one sung.
//
// Synthetic part (always runs, asserted): voices whose exact pitch is known, built to tempt a detector
// into octave slips - a weak fundamental under a strong second harmonic (a first formant sitting on
// it), fast arpeggios with octave leaps on a closed vowel, period-to-period alternation (a little
// roughness), fast wide vibrato, low male notes near the bottom of the range, breath noise. Every
// voiced frame of the detector is compared with the truth at the time its window is centred on.
//
// Real-voice part (optional): AUTOX_OCTAVE_CLIPS=<folder of mono or stereo .wav> runs the same count
// against labelled reference frames made by `label()` below, and prints one line per clip; with
// AUTOX_OCTAVE_STRICT=1 it also asserts the 1 % target per clip. Nothing is skipped silently: without
// the variable the test says so. The clips are never part of the repository.
// AUTOX_OCTAVE_ENGINE=<0 Live, 1 Studio, 2 Live HQ> runs the detector as that engine sets it up (Live by
// default; today all three set it up alike).
//
// How the reference frames are labelled (offline, no listening; every frame is 5 ms):
//   1. Candidates from three independent views: a McLeod normalised-square-difference tracker
//      (46 ms window, the first key maximum within 0.9 of the best, median of 5), Scribe's offline
//      melodic analysis (probabilistic YIN with a Viterbi path, engine/pitch/MelodicAnalysis), and a
//      subharmonic summation over a 46 ms spectrum (harmonics 1-15, weight 0.84^(k-1), square-root
//      amplitudes, 1/8-semitone grid from 55 Hz to 1.1 kHz).
//   2. The McLeod candidate f is first moved by harmonic evidence, on a window of six of its periods
//      (25-80 ms): the energy at the half-integer multiples (f/2, 3f/2, ...) against the integer ones
//      ("half": a voice at f has nothing between its harmonics, one at f/2 has as much there), and the
//      odd harmonics against the even ones ("odd": a voice at 2f has no odd harmonics of f). It moves
//      down while half is within 6 dB, up while odd is 15 dB or more down.
//   3. Vote: two of the three views within a semitone of each other name the note; with no two
//      agreeing the frame is left out ("disagree").
//   4. The evidence must allow the vote. At the candidate's own octave: half 20 dB or more down (12 dB
//      when all three views agree) and odd no more than 12 dB down. An octave under the candidate (the
//      McLeod view read a strong second harmonic): half no more than 20 dB down, and odd at the lower
//      note no more than 12 dB down. Otherwise the frame is left out ("ambiguous").
//   The labeller is itself checked here on a synthetic voice it is not told about: every labelled
//   frame away from note changes must sit on the truth. The real-clip labels were also checked by
//   hand on the frames where views disagreed (the fast arpeggios: the labelled notes follow the
//   arpeggio's own chord tones, and a note sung on a strong second harmonic is labelled at the sung
//   note, not the harmonic).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/Yin.h"
#include "../../src/packs/autox/autox.h"
#include "../../src/packs/autox/autox_core.h"
#include "../Check.h"

namespace ax = gl::packs::autox;
namespace core = gl::packs::autox::core;

namespace {

constexpr double kPi = 3.14159265358979323846;
double midiHz(double m) { return 440.0 * std::exp2((m - 69.0) / 12.0); }
double hzMidi(double hz) { return 69.0 + 12.0 * std::log2(hz / 440.0); }

struct Audio {
  double sr = 48000;
  std::vector<float> x;
};

// ------------------------------------------------------------------ the detector as Autox runs it
struct DetTrack {
  std::vector<double> t, midi;  // estimate time (middle of the analysed span, s), MIDI or -1 unvoiced
};
DetTrack detect(const Audio& a, int voice, double tracking = 0.5) {
  // Same calls, same order as core::Processor (constructor, then configure, then process).
  static core::Processor p;  // (large: built once)
  p.configure(a.sr, ax::kVoiceLo[voice], ax::kVoiceHi[voice], std::getenv("AUTOX_OCTAVE_ENGINE") ? std::atoi(std::getenv("AUTOX_OCTAVE_ENGINE")) : ax::EnLive);
  DetTrack d;
  core::Detector probe = p.detector();  // (a copy, before any audio: configured exactly as Autox's own)
  probe.setTracking(tracking);
  if (std::getenv("AUTOX_OCTAVE_BEFORE")) probe.setHarmonicCheck(false);  // (the detector before K-466, for comparisons)
  for (size_t i = 0; i < a.x.size(); ++i)
    if (probe.push(a.x[i])) {
      const double t = static_cast<double>(i) / a.sr - (probe.window() + (probe.voiced() ? probe.period() : 0)) * 0.5 / a.sr;
      d.t.push_back(t), d.midi.push_back(probe.voiced() ? hzMidi(probe.hz()) : -1);
    }
  return d;
}
double detAt(const DetTrack& d, double t) {
  if (d.t.empty() || t < d.t.front()) return -1;
  const size_t j = static_cast<size_t>(std::upper_bound(d.t.begin(), d.t.end(), t) - d.t.begin()) - 1;
  return d.midi[j];
}

// ------------------------------------------------------------------ labeller (see the top)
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
  double half = 0, odd = 0;  // dB: half-integer vs integer multiples, odd vs even harmonics
  bool ok = false;
};
Evidence evidence(const Audio& a, double t, double f) {
  Evidence e;
  const int N = static_cast<int>(std::clamp(6.0 * a.sr / f, 0.025 * a.sr, 0.08 * a.sr));
  const long s0 = static_cast<long>(t * a.sr) - N / 2;
  if (s0 < 0 || s0 + N >= static_cast<long>(a.x.size())) return e;
  std::vector<double> win(static_cast<size_t>(N));
  for (int i = 0; i < N; ++i) win[static_cast<size_t>(i)] = 0.5 - 0.5 * std::cos(2 * kPi * i / (N - 1));
  auto peak = [&](double g) {  // the largest power within 20 ct (pitch movement inside the window)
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
  std::vector<int> status;      // 0 unvoiced, 1 labelled, 2 harmonic evidence ambiguous, 3 the views disagree
  std::vector<Evidence> ev;
  std::vector<double> cand, pyin, shs;  // per frame (for dumps): the candidate after the octave moves, the other two views
};

// McLeod NSDF per frame (no smoothing); -1 unvoiced.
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
  std::vector<double> m = out;  // median of 5 over voiced neighbours
  for (size_t i = 2; i + 2 < out.size(); ++i) {
    double v[5];
    int c = 0;
    for (size_t k = i - 2; k <= i + 2; ++k)
      if (out[k] > 0) v[c++] = out[k];
    if (out[i] > 0 && c >= 3) std::sort(v, v + c), m[i] = v[c / 2];
  }
  return m;
}

// Subharmonic summation on a 46 ms spectrum: the best pitch (MIDI), -1 when there is no signal.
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
    L.t.push_back(t), L.midi.push_back(-1), L.ev.push_back({}), L.cand.push_back(-1), L.shs.push_back(-1);
    const double py = ma.sampleRate > 0 ? ma.pitchAt(static_cast<int64_t>(t * a.sr)) : 0.0;
    L.pyin.push_back(py);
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
    L.ev.back() = e;
    L.cand.back() = hzMidi(c);
    const double sh = shs(a, t, fft, re, im);
    L.shs.back() = sh;
    if (!e.ok || sh < 0) {
      L.status.push_back(2);
      continue;
    }
    // The vote: two of the three views within a semitone of each other name the note.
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
    // ...and the harmonic evidence must allow it: at the candidate's own octave there is nothing
    // between the harmonics (20 dB down, or 12 dB when all three views agree) and the odd ones are there
    // (no more than 12 dB under the even ones); an octave under the candidate, there is something
    // between them (no more than 20 dB down) and the odd harmonics there are present too.
    const double dOct = (m - m0) / 12.0;
    bool ok = false;
    const bool all = std::fabs(m0 - py) <= 1.0 && std::fabs(m0 - sh) <= 1.0;
    if (std::fabs(dOct) < 1.0 / 12.0) ok = (e.half <= -20 || (all && e.half <= -12)) && e.odd >= -12;
    else if (std::fabs(dOct + 1) < 1.0 / 12.0) ok = e.half > -20 && evidence(a, t, c * 0.5).odd >= -12;
    if (!ok) {
      L.status.push_back(2);
      continue;
    }
    if (std::fabs(dOct + 1) < 1.0 / 12.0) m = m0 - 12;  // (the candidate's fine pitch, an octave down)
    L.status.push_back(1);
    L.midi.back() = m;
  }
  return L;
}

// ------------------------------------------------------------------ counting
struct Count {
  int frames = 0, voiced = 0, octave = 0, gross = 0;
  double pct() const { return voiced ? 100.0 * octave / voiced : 0.0; }
  double coverage() const { return frames ? 100.0 * voiced / frames : 0.0; }
};
// truthAt(t): the true MIDI pitch at t, or < 0 where nothing is to be scored.
Count score(const DetTrack& d, const std::vector<double>& times, const std::function<double(double)>& truthAt, bool dump = false) {
  Count c;
  for (double t : times) {
    const double tr = truthAt(t);
    if (tr < 0) continue;
    ++c.frames;
    const double m = detAt(d, t);
    if (m < 0) continue;
    ++c.voiced;
    const double e = std::fabs(m - tr) * 100;
    if (e >= 1050) {
      ++c.octave;
      if (dump) std::printf("#  octave slip at %.3f s: truth %.2f, detector %.2f\n", t, tr, m);
    }
    if (e > 50) ++c.gross;
  }
  return c;
}

// ------------------------------------------------------------------ synthetic voices
struct Voice {
  std::function<double(double)> midi;    // pitch over time
  std::function<double(double, double)> amp;  // harmonic amplitude at (frequency, f0)
  double seconds = 3, breath = 0, alternate = 0, sr = 48000;
};
// A vowel: a cascade of three resonances (centre F, bandwidth B, unit gain at 0 Hz) over a glottal
// source falling about 12 dB per octave, plus 6 dB per octave of lip radiation.
double vowelGain(double f, const double* F, const double* B) {
  double g = 1;
  for (int i = 0; i < 3; ++i) g *= F[i] * F[i] / std::sqrt((F[i] * F[i] - f * f) * (F[i] * F[i] - f * f) + B[i] * f * B[i] * f);
  return g * 100.0 / std::max(f, 50.0);
}
Audio render(const Voice& v) {
  Audio a{v.sr, std::vector<float>(static_cast<size_t>(v.seconds * v.sr))};
  double ph = 0, lp = 0, amp[64] = {};
  int K = 0, cyc = 0;
  uint32_t seed = 11;
  for (size_t i = 0; i < a.x.size(); ++i) {
    const double t = static_cast<double>(i) / v.sr, f0 = midiHz(v.midi(t));
    if (i % 32 == 0) {
      K = std::min(64, static_cast<int>(5000.0 / f0));
      for (int k = 1; k <= K; ++k) amp[k - 1] = v.amp(k * f0, f0);
    }
    ph += 2 * kPi * f0 / v.sr;
    if (ph > 2 * kPi) ph -= 2 * kPi, ++cyc;
    double s = 0;
    for (int k = 1; k <= K; ++k) s += amp[k - 1] * std::sin(k * ph);
    if (v.alternate > 0) s *= 1.0 + (cyc % 2 ? v.alternate : -v.alternate);  // every other period louder
    seed = seed * 1664525u + 1013904223u;
    lp += ((static_cast<double>(seed >> 8) / 8388608.0 - 1.0) - lp) * 0.35;
    s += v.breath * lp * 4.0;
    a.x[i] = static_cast<float>(0.1 * s * std::min({1.0, t / 0.02, (v.seconds - t) / 0.02}));
  }
  return a;
}
// An arpeggio: notes of `len` seconds with a `glide` into each, optional vibrato.
std::function<double(double)> arpeggio(std::vector<double> notes, double len, double glide, double vibCt = 0, double vibHz = 5.5) {
  return [=](double t) {
    const int n = static_cast<int>(notes.size());
    const int k = std::clamp(static_cast<int>(t / len), 0, n - 1);
    const double since = t - k * len;
    double m = notes[static_cast<size_t>(k)];
    if (k > 0 && since < glide) {
      const double p = notes[static_cast<size_t>(k - 1)];
      m = p + (m - p) * (0.5 - 0.5 * std::cos(kPi * since / glide));
    }
    return m + vibCt / 100.0 * std::sin(2 * kPi * vibHz * t);
  };
}

// A small WAV reader (PCM 16/24/32, float 32), channels averaged.
bool readWavMono(const std::string& p, std::vector<float>& x, double& sr) {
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
      sr = d[pos + 12] | d[pos + 13] << 8 | d[pos + 14] << 16 | d[pos + 15] << 24;
      bits = d[pos + 22] | d[pos + 23] << 8;
    } else if (!std::memcmp(d.data() + pos, "data", 4)) {
      const size_t bps = static_cast<size_t>(bits / 8), frames = std::min<size_t>(sz, d.size() - pos - 8) / (bps * static_cast<size_t>(ch));
      x.resize(frames);
      for (size_t i = 0; i < frames; ++i) {
        double s = 0;
        for (int c = 0; c < ch; ++c) {
          const unsigned char* q = d.data() + pos + 8 + (i * static_cast<size_t>(ch) + static_cast<size_t>(c)) * bps;
          double v = 0;
          if (bits == 16) v = static_cast<int16_t>(q[0] | q[1] << 8) / 32768.0;
          else if (bits == 24) v = static_cast<int32_t>(static_cast<uint32_t>(q[0]) << 8 | static_cast<uint32_t>(q[1]) << 16 | static_cast<uint32_t>(q[2]) << 24) / 2147483648.0;
          else if (bits == 32 && fmt == 3) {
            float fv;
            std::memcpy(&fv, q, 4);
            v = fv;
          } else if (bits == 32) v = static_cast<int32_t>(q[0] | q[1] << 8 | q[2] << 16 | static_cast<uint32_t>(q[3]) << 24) / 2147483648.0;
          s += v;
        }
        x[i] = static_cast<float>(s / ch);
      }
      return true;
    }
    pos += 8 + sz + (sz & 1);
  }
  return false;
}

void writeWav16(const std::string& p, const Audio& a) {
  FILE* f = std::fopen(p.c_str(), "wb");
  if (!f) return;
  const uint32_t n = static_cast<uint32_t>(a.x.size()), bytes = n * 2, srI = static_cast<uint32_t>(a.sr), br = srI * 2;
  auto w32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
  auto w16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
  std::fwrite("RIFF", 1, 4, f), w32(36 + bytes), std::fwrite("WAVEfmt ", 1, 8, f), w32(16), w16(1), w16(1), w32(srI), w32(br), w16(2), w16(16);
  std::fwrite("data", 1, 4, f), w32(bytes);
  for (float v : a.x) w16(static_cast<uint16_t>(static_cast<int16_t>(std::lround(std::clamp(v, -1.f, 1.f) * 32767.f))));
  std::fclose(f);
}

}  // namespace

int main() {
  // ---- synthetic octave traps, exact truth
  static const double kU[3] = {320, 800, 2240}, kUb[3] = {60, 80, 120};    // a closed "u"
  static const double kA[3] = {730, 1090, 2440}, kAb[3] = {90, 110, 160};  // an open "a"
  static const double kI[3] = {280, 2250, 2900}, kIb[3] = {60, 100, 150};  // an "ee"
  auto vowel = [](const double* F, const double* B, double fundDb) {
    return [=](double f, double f0) {
      const double g = vowelGain(f, F, B);
      return f < 1.5 * f0 ? g * std::pow(10.0, fundDb / 20.0) : g;  // the fundamental raised or cut
    };
  };
  struct Case {
    const char* name;
    Voice v;
    int voice;
  };
  const std::vector<double> arpLow = {48, 52, 55, 60, 64, 67, 72, 67, 64, 60, 55, 52, 48, 55, 60, 48};  // C3..C5 and back
  const std::vector<double> arpMid = {55, 59, 62, 67, 71, 74, 79, 74, 71, 67, 62, 59, 55, 62, 67, 55};
  std::vector<Case> cases = {
      {"male u arpeggio, weak fundamental", {arpeggio(arpLow, 0.14, 0.03), vowel(kU, kUb, -12), 2.3}, ax::VcLowMale},
      {"male u arpeggio, fundamental -20 dB", {arpeggio(arpLow, 0.14, 0.03), vowel(kU, kUb, -20), 2.3}, ax::VcLowMale},
      {"male ee arpeggio, alto/tenor range", {arpeggio(arpLow, 0.12, 0.025), vowel(kI, kIb, -8), 2.0}, ax::VcAltoTenor},
      {"male a arpeggio with breath", {arpeggio(arpLow, 0.14, 0.03), vowel(kA, kAb, -10), 2.3, 0.04}, ax::VcLowMale},
      {"male octave leaps", {arpeggio({48, 60, 48, 60, 50, 62, 50, 62, 47, 59, 47, 59}, 0.18, 0.02), vowel(kU, kUb, -12), 2.2}, ax::VcLowMale},
      {"male rough voice (alternating periods)", {arpeggio({50, 53, 57, 53, 50}, 0.4, 0.04), vowel(kA, kAb, -6), 2.0, 0.01, 0.06}, ax::VcLowMale},
      {"male wide fast vibrato", {arpeggio({52, 55, 59, 55}, 0.5, 0.05, 90, 6.5), vowel(kU, kUb, -10), 2.0}, ax::VcLowMale},
      {"female u arpeggio", {arpeggio(arpMid, 0.12, 0.025), vowel(kU, kUb, 0), 2.0}, ax::VcAltoTenor},
      {"female ee, strong fundamental", {arpeggio(arpMid, 0.14, 0.03), vowel(kI, kIb, 6), 2.3}, ax::VcAltoTenor},
      {"bass low notes", {arpeggio({40, 43, 47, 52, 47, 43, 40}, 0.25, 0.04), vowel(kA, kAb, -12), 1.8}, ax::VcBass},
  };
  const bool dump = std::getenv("AUTOX_OCTAVE_DUMP") != nullptr;
  Count all;
  for (const Case& c : cases) {
    const Audio a = render(c.v);
    const DetTrack d = detect(a, c.voice);
    std::vector<double> times;
    for (double t = 0.06; t < c.v.seconds - 0.06; t += 0.005) times.push_back(t);
    // truth: the pitch at the frame (frames within 15 ms of a note change are left out: the detector's
    // window holds both notes there, so neither is "the" answer)
    const Voice& v = c.v;
    auto truth = [&](double t) {
      const double m0 = v.midi(t - 0.015), m1 = v.midi(t + 0.015);
      return std::fabs(m0 - m1) > 1.5 ? -1.0 : v.midi(t);
    };
    const Count k = score(d, times, truth, dump);
    if (const char* w = std::getenv("AUTOX_OCTAVE_WRITE")) {  // (the voices as .wav, for the scratch probe)
      std::string fn = std::string(w) + "/syn_" + std::to_string(&c - cases.data()) + ".wav";
      writeWav16(fn, a);
    }
    if (dump) {  // the harmonic evidence at the truth (median over the scored frames)
      std::vector<double> hv, ov;
      for (double t : times)
        if (truth(t) > 0) {
          const Evidence e = evidence(a, t, midiHz(truth(t)));
          hv.push_back(e.half), ov.push_back(e.odd);
        }
      std::sort(hv.begin(), hv.end()), std::sort(ov.begin(), ov.end());
      if (!hv.empty()) std::printf("#  evidence at the truth: half %.1f dB, odd %.1f dB (medians)\n", hv[hv.size() / 2], ov[ov.size() / 2]);
    }
    std::printf("# synthetic %-40s voiced %5.1f %%  octave %5.2f %%  gross %5.2f %%\n", c.name, k.coverage(), k.pct(), k.voiced ? 100.0 * k.gross / k.voiced : 0.0);
    expect(k.coverage() > 90, (std::string("found voiced: ") + c.name).c_str());
    expect(k.pct() < 1.0, (std::string("octave slips under 1 %: ") + c.name).c_str());
    all.frames += k.frames, all.voiced += k.voiced, all.octave += k.octave, all.gross += k.gross;
  }
  std::printf("# synthetic total: octave %.2f %% of %d voiced frames\n", all.pct(), all.voiced);
  expect(all.pct() < 0.5, "octave slips under 0.5 % over all synthetic voices");

  // ---- the labeller itself, on a synthetic voice it does not know (its labels must match the truth)
  {
    Voice v{arpeggio(arpLow, 0.14, 0.03), vowel(kU, kUb, -12), 2.3, 0.0, 0.0, 44100};
    const Audio a = render(v);
    const Labels L = label(a);
    int n = 0, bad = 0;
    for (size_t i = 0; i < L.t.size(); ++i)
      if (L.status[i] == 1 && std::fabs(v.midi(L.t[i] - 0.025) - v.midi(L.t[i] + 0.025)) < 1.5) {  // (not across a note change)
        ++n;
        if (std::fabs(L.midi[i] - v.midi(L.t[i])) > 0.5) ++bad;
      }
    std::printf("# labeller on a known voice: %d labelled frames, %d off the truth by more than 50 ct\n", n, bad);
    expect(n > 200 && bad <= n / 100, "the labeller's frames match the truth");
  }

  // ---- real voices (optional)
  const char* dir = std::getenv("AUTOX_OCTAVE_CLIPS");
  if (!dir) {
    std::printf("# real voices: skipped (set AUTOX_OCTAVE_CLIPS to a folder of .wav files)\n");
    return finish();
  }
  const bool strict = std::getenv("AUTOX_OCTAVE_STRICT") != nullptr;
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
    const std::string n = e.path().filename().string();
    if (n.size() > 4 && n.compare(n.size() - 4, 4, ".wav") == 0) names.push_back(n);
  }
  std::sort(names.begin(), names.end());
  for (const std::string& n : names) {
    Audio a;
    if (!readWavMono(std::string(dir) + "/" + n, a.x, a.sr)) continue;
    const Labels L = label(a);
    // VocalSet names start with f (female) or m (male); others are taken as alto/tenor
    int voice = n[0] == 'm' ? ax::VcLowMale : ax::VcAltoTenor;
    if (const char* v = std::getenv("AUTOX_OCTAVE_VOICE")) voice = std::clamp(std::atoi(v), 0, ax::VcCount - 1);  // (every clip in one range)
    const DetTrack d = detect(a, voice);
    int st[4] = {0, 0, 0, 0};
    for (int s : L.status) ++st[s];
    std::vector<double> times;
    std::vector<double> truthV;
    // Notes outside the voice range the clip is run with (vocal fry under it, a falsetto far over it)
    // are not the detector's to find; they are counted apart (the detector looks up to 1.3 x the top).
    int outside = 0;
    const double lo = hzMidi(ax::kVoiceLo[voice]) - 1.0, hi = hzMidi(ax::kVoiceHi[voice] * 1.3);
    for (size_t i = 0; i < L.t.size(); ++i)
      if (L.status[i] == 1) {
        if (L.midi[i] < lo || L.midi[i] > hi) {
          ++outside;
          continue;
        }
        times.push_back(L.t[i]), truthV.push_back(L.midi[i]);
      }
    size_t q = 0;
    auto truth = [&](double) { return truthV[q++]; };
    const Count k = score(d, times, truth, dump);
    const int voicedRef = st[1] + st[2] + st[3];
    std::printf("clip %s outside=%d labelled=%d ambiguous=%d disagree=%d label_cover=%.1f det_voiced=%.1f octave=%.2f gross=%.2f\n", n.c_str(), outside, st[1], st[2], st[3],
                voicedRef ? 100.0 * st[1] / voicedRef : 0.0, k.coverage(), k.pct(), k.voiced ? 100.0 * k.gross / k.voiced : 0.0);
    if (strict) expect(k.pct() < 1.0, ("real voice octave slips under 1 %: " + n).c_str());
  }
  return finish();
}

