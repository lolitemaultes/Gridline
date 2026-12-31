// Gridline - Scribe measurement helpers (K-470 K0 / K-486 T0): the numbers every engine slice is judged by.
//
//   * frame scores of a pitch track against a truth (voicing, raw pitch and chroma accuracy within 50 cents,
//     octave and gross errors, cents error percentiles);
//   * note scores (onset within 50 ms and pitch within half a semitone, one to one) and note-count ratios;
//   * polyphonic scores of a note list against a polyphonic truth (precision against any sounding note, recall
//     of the top and the bottom part, ghost and octave-off notes);
//   * a polyphony hint: the share of voiced frames that hold a second strong pitch (harmonic sum, pick and
//     subtract) - a first look at the chords hint of K-470 3.3, measured on solo and chord material;
//   * the comparison suite (K-486 2.3): alignment by cross-correlation, null depth, click count, per-note
//     level and pitch, spectral-envelope distance between two renders.
// Plain C++ over the engine's own analysis; no files, no threads.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/Yin.h"

namespace scribe_bench {

constexpr double kPi = 3.14159265358979323846;

inline double pctile(std::vector<double> v, double q) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[std::min(v.size() - 1, static_cast<size_t>(q * static_cast<double>(v.size() - 1) + 0.5))];
}

// ---- frames ----
struct FrameScore {
  long frames = 0, both = 0, tp = 0, fp = 0, fn = 0;  // voicing
  long rpa = 0, rca = 0, octave = 0, gross = 0;       // over `both`
  std::vector<double> cents;                          // |error| where both are voiced
  void add(const FrameScore& o) {
    frames += o.frames, both += o.both, tp += o.tp, fp += o.fp, fn += o.fn, rpa += o.rpa, rca += o.rca, octave += o.octave, gross += o.gross;
    cents.insert(cents.end(), o.cents.begin(), o.cents.end());
  }
  double pct(long v) const { return both ? 100.0 * static_cast<double>(v) / static_cast<double>(both) : 0.0; }
  double voicingF() const {
    const double p = tp + fp ? static_cast<double>(tp) / static_cast<double>(tp + fp) : 0, r = tp + fn ? static_cast<double>(tp) / static_cast<double>(tp + fn) : 0;
    return p + r > 0 ? 2 * p * r / (p + r) : 0;
  }
};

// One estimate against one truth (MIDI; <= 0 unvoiced). `edge`: frames near a truth voicing change are skipped.
inline void scoreFrame(FrameScore& s, double est, double truth) {
  ++s.frames;
  const bool ev = est > 0, tv = truth > 0;
  if (ev && tv) {
    ++s.tp, ++s.both;
    const double e = (est - truth) * 100;
    const double a = std::fabs(e);
    s.cents.push_back(a);
    if (a <= 50) ++s.rpa;
    else ++s.gross;
    const double ch = std::fabs(std::remainder(e, 1200.0));
    if (ch <= 50) ++s.rca;
    if (a > 600 && ch <= 50) ++s.octave;  // a whole number of octaves off
  } else if (ev) {
    ++s.fp;
  } else if (tv) {
    ++s.fn;
  }
}

// The analysis' frames against a per-time truth; frames within `edgeSec` of a truth voicing change are skipped.
inline FrameScore scoreTrack(const gl::pitch::MelodicAnalysis& a, const std::function<double(double)>& truthAt, double edgeSec = 0.012) {
  FrameScore s;
  for (size_t i = 0; i < a.f0.size(); ++i) {
    const double t = a.frameSeconds(static_cast<int64_t>(i));
    const double tm = truthAt(t);
    if ((truthAt(t - edgeSec) > 0) != (tm > 0) || (truthAt(t + edgeSec) > 0) != (tm > 0)) continue;
    scoreFrame(s, a.f0[i], tm);
  }
  return s;
}

// ---- notes ----
struct TruthNote {
  double t0 = 0, t1 = 0, midi = 0;
  int voice = 0;
};
struct NoteScore {
  long truth = 0, found = 0, matched = 0;
  std::vector<double> onsetMs, pitchCt;
  void add(const NoteScore& o) {
    truth += o.truth, found += o.found, matched += o.matched;
    onsetMs.insert(onsetMs.end(), o.onsetMs.begin(), o.onsetMs.end());
    pitchCt.insert(pitchCt.end(), o.pitchCt.begin(), o.pitchCt.end());
  }
  double f() const {
    const double p = found ? static_cast<double>(matched) / static_cast<double>(found) : 0, r = truth ? static_cast<double>(matched) / static_cast<double>(truth) : 0;
    return p + r > 0 ? 2 * p * r / (p + r) : 0;
  }
  double ratio() const { return truth ? static_cast<double>(found) / static_cast<double>(truth) : 0; }
};

// One to one: each truth note takes the nearest unused found note whose onset is within `tolSec` and pitch within
// half a semitone (after `tuning` semitones are taken off the found pitch).
inline NoteScore scoreNotes(const std::vector<gl::pitch::Note>& found, double sr, const std::vector<TruthNote>& truth, double tolSec = 0.05, double tuning = 0) {
  NoteScore s;
  s.truth = static_cast<long>(truth.size());
  s.found = static_cast<long>(found.size());
  std::vector<bool> used(found.size(), false);
  for (const TruthNote& t : truth) {
    int best = -1;
    double bd = 1e9;
    for (size_t k = 0; k < found.size(); ++k) {
      if (used[k]) continue;
      const double d = std::fabs(static_cast<double>(found[k].start) / sr - t.t0);
      if (d <= tolSec && std::fabs(found[k].pitch - tuning - t.midi) < 0.5 && d < bd) bd = d, best = static_cast<int>(k);
    }
    if (best < 0) continue;
    used[static_cast<size_t>(best)] = true;
    ++s.matched;
    s.onsetMs.push_back(bd * 1000);
    s.pitchCt.push_back(std::fabs(found[static_cast<size_t>(best)].pitch - tuning - t.midi) * 100);
  }
  return s;
}

// ---- polyphonic material read by a note list ----
struct PolyScore {
  long found = 0, onAny = 0, ghosts = 0, octaveOff = 0;  // found notes: on a sounding truth note / on none / an octave off one
  long top = 0, topHit = 0, bass = 0, bassHit = 0;       // truth notes of the top / bottom part, and how many were found
  void add(const PolyScore& o) {
    found += o.found, onAny += o.onAny, ghosts += o.ghosts, octaveOff += o.octaveOff, top += o.top, topHit += o.topHit, bass += o.bass, bassHit += o.bassHit;
  }
  static double pct(long a, long b) { return b ? 100.0 * static_cast<double>(a) / static_cast<double>(b) : 0.0; }
};
inline PolyScore scorePoly(const std::vector<gl::pitch::Note>& found, double sr, const std::vector<TruthNote>& truth, int topVoice) {
  PolyScore s;
  s.found = static_cast<long>(found.size());
  for (const gl::pitch::Note& n : found) {
    const double a = static_cast<double>(n.start) / sr, b = static_cast<double>(n.end) / sr;
    bool on = false, oct = false;
    for (const TruthNote& t : truth) {
      const double ov = std::min(b, t.t1) - std::max(a, t.t0);
      if (ov <= 0.5 * (b - a)) continue;
      const double d = n.pitch - t.midi;
      if (std::fabs(d) < 0.5) on = true;
      else if (std::fabs(std::fabs(d) - 12) < 0.5 || std::fabs(std::fabs(d) - 24) < 0.5) oct = true;
    }
    if (on) ++s.onAny;
    else if (oct) ++s.octaveOff;
    else ++s.ghosts;
  }
  for (const TruthNote& t : truth) {
    const bool isTop = t.voice == topVoice, isBass = t.voice == 0;
    if (!isTop && !isBass) continue;
    bool hit = false;
    for (const gl::pitch::Note& n : found) {
      const double a = static_cast<double>(n.start) / sr, b = static_cast<double>(n.end) / sr;
      if (std::min(b, t.t1) - std::max(a, t.t0) > 0.5 * (t.t1 - t.t0) && std::fabs(n.pitch - t.midi) < 0.5) hit = true;
    }
    if (isTop) ++s.top, s.topHit += hit;
    if (isBass) ++s.bass, s.bassHit += hit;
  }
  return s;
}

// ---- polyphony hint (46 ms frames every 20 ms) ----
// Per frame: the harmonic sum (square-root magnitudes, 10 harmonics, weights 0.84^(k-1)) on a 1/8-semitone grid
// from 55 Hz to 1.1 kHz; the best pitch is taken, its harmonics are removed from the spectrum (bins within 2 %
// of k f0), and the best pitch of the rest is looked for more than a semitone away from the first and not on its
// octave. Returns the share of frames with sound whose second salience is at least `ratio` of the first.
inline double polyHint(const float* x, int64_t n, double sr, double ratio = 0.6) {
  const int N = static_cast<int>(0.046 * sr), F = 8192;
  if (N > F || n < N) return 0;
  gl::pitch::Fft fft;
  fft.setSize(F);
  std::vector<double> re(F), im(F), mag(F / 2);
  const double bin = sr / F;
  long frames = 0, poly = 0;
  auto sal = [&](double f, const std::vector<double>& m) {
    double s = 0, w = 1;
    for (int k = 1; k <= 10 && k * f < 5000; ++k, w *= 0.84) {
      const int b = static_cast<int>(std::lround(k * f / bin));
      if (b < 1 || b + 1 >= F / 2) break;
      s += w * std::max({m[static_cast<size_t>(b - 1)], m[static_cast<size_t>(b)], m[static_cast<size_t>(b + 1)]});
    }
    return s;
  };
  for (int64_t s0 = 0; s0 + N < n; s0 += static_cast<int64_t>(0.02 * sr)) {
    double e = 0;
    for (int i = 0; i < N; ++i) e += static_cast<double>(x[s0 + i]) * x[s0 + i];
    if (std::sqrt(e / N) < 0.01) continue;
    for (int i = 0; i < F; ++i) {
      re[static_cast<size_t>(i)] = i < N ? x[s0 + i] * (0.5 - 0.5 * std::cos(2 * kPi * i / (N - 1))) : 0.0;
      im[static_cast<size_t>(i)] = 0;
    }
    fft.run(re.data(), im.data(), false);
    for (int k = 0; k < F / 2; ++k) mag[static_cast<size_t>(k)] = std::sqrt(std::sqrt(re[static_cast<size_t>(k)] * re[static_cast<size_t>(k)] + im[static_cast<size_t>(k)] * im[static_cast<size_t>(k)]));
    double f1 = 0, s1 = 0;
    for (double m = 33; m <= 85; m += 0.125) {
      const double f = 440.0 * std::exp2((m - 69) / 12);
      const double v = sal(f, mag);
      if (v > s1) s1 = v, f1 = f;
    }
    if (s1 <= 0) continue;
    ++frames;
    std::vector<double> rest = mag;
    for (int k = 1; k * f1 < sr * 0.5; ++k) {
      const int a = static_cast<int>(std::floor(k * f1 * 0.98 / bin)), b = static_cast<int>(std::ceil(k * f1 * 1.02 / bin));
      for (int j = std::max(0, a); j <= b && j < F / 2; ++j) rest[static_cast<size_t>(j)] = 0;
    }
    double s2 = 0;
    for (double m = 33; m <= 85; m += 0.125) {
      const double f = 440.0 * std::exp2((m - 69) / 12);
      const double d = 12 * std::log2(f / f1);
      if (std::fabs(d) < 1 || std::fabs(std::remainder(d, 12.0)) < 0.5) continue;
      s2 = std::max(s2, sal(f, rest));
    }
    if (s2 >= ratio * s1) ++poly;
  }
  return frames ? static_cast<double>(poly) / static_cast<double>(frames) : 0;
}

// ---- the comparison suite (two renders of the same take) ----
// Best lag of b against a (samples, |lag| <= maxLag), by cross-correlation of 8x decimated absolute values.
inline long alignLag(const std::vector<float>& a, const std::vector<float>& b, long maxLag) {
  const int D = 8;
  auto dec = [&](const std::vector<float>& v) {
    std::vector<double> o(v.size() / D);
    for (size_t i = 0; i < o.size(); ++i) {
      double s = 0;
      for (int k = 0; k < D; ++k) s += std::fabs(v[i * D + static_cast<size_t>(k)]);
      o[i] = s;
    }
    return o;
  };
  const std::vector<double> da = dec(a), db = dec(b);
  long best = 0;
  double bv = -1;
  const long L = maxLag / D;
  for (long l = -L; l <= L; ++l) {
    double s = 0;
    for (size_t i = 0; i < da.size(); ++i) {
      const long j = static_cast<long>(i) + l;
      if (j >= 0 && j < static_cast<long>(db.size())) s += da[i] * db[static_cast<size_t>(j)];
    }
    if (s > bv) bv = s, best = l;
  }
  // refine on full rate within +-D
  long fine = best * D;
  double fv = -1e300;
  for (long l = best * D - D; l <= best * D + D; ++l) {
    double s = 0;
    for (size_t i = 0; i < a.size(); i += 2) {
      const long j = static_cast<long>(i) + l;
      if (j >= 0 && j < static_cast<long>(b.size())) s += static_cast<double>(a[i]) * b[static_cast<size_t>(j)];
    }
    if (s > fv) fv = s, fine = l;
  }
  return fine;
}

// Null depth (dB) of a - b (b shifted by lag) relative to b's level, over [from, to) of a.
inline double nullDb(const std::vector<float>& a, const std::vector<float>& b, long lag, size_t from = 0, size_t to = ~size_t(0)) {
  double e = 0, r = 0;
  to = std::min(to, a.size());
  for (size_t i = from; i < to; ++i) {
    const long j = static_cast<long>(i) + lag;
    const double bv = j >= 0 && j < static_cast<long>(b.size()) ? b[static_cast<size_t>(j)] : 0.0;
    e += (a[i] - bv) * (a[i] - bv), r += bv * bv;
  }
  if (e <= 0) return -400;
  return 10 * std::log10(e / std::max(r, 1e-30));
}

// Clicks: samples whose step from the last one is over `factor` times the median step of the 10 ms around it and
// over -50 dBFS; returned as times (s), at most one per 5 ms.
inline std::vector<double> clicks(const std::vector<float>& x, double sr, double factor = 12) {
  std::vector<double> out;
  const size_t W = static_cast<size_t>(0.005 * sr);
  if (x.size() < 4 * W) return out;
  std::vector<float> step(x.size(), 0.f);
  for (size_t i = 1; i < x.size(); ++i) step[i] = std::fabs(x[i] - x[i - 1]);
  // block medians every W samples (each over 2W samples), interpolated by the nearest block
  std::vector<float> med;
  for (size_t b = 0; b + 2 * W <= x.size(); b += W) {
    std::vector<float> v(step.begin() + static_cast<long>(b), step.begin() + static_cast<long>(b + 2 * W));
    std::nth_element(v.begin(), v.begin() + static_cast<long>(W), v.end());
    med.push_back(v[W]);
  }
  double lastT = -1;
  for (size_t i = W; i + W < x.size(); ++i) {
    const size_t blk = std::min(med.size() - 1, (i - W / 2) / W);
    const double m = std::max(1e-6f, med[blk]);
    if (step[i] > factor * m && step[i] > 0.00316) {
      const double t = static_cast<double>(i) / sr;
      if (t - lastT > 0.005) out.push_back(t), lastT = t;
    }
  }
  return out;
}

// Level (dB) of x over [t0, t1) seconds.
inline double levelDb(const std::vector<float>& x, double sr, double t0, double t1) {
  const size_t a = static_cast<size_t>(std::max(0.0, t0 * sr)), b = std::min(x.size(), static_cast<size_t>(std::max(0.0, t1 * sr)));
  double e = 0;
  for (size_t i = a; i < b; ++i) e += static_cast<double>(x[i]) * x[i];
  return b > a ? 10 * std::log10(e / static_cast<double>(b - a) + 1e-30) : -300;
}

// Spectral-envelope distance (dB RMS over 200 Hz .. 5 kHz) of two spans: magnitude spectra of 4096-point frames
// averaged over the span, smoothed over a third of an octave, compared in dB after removing the mean difference.
inline double envelopeDistance(const std::vector<float>& a, const std::vector<float>& b, double sr, double t0, double t1) {
  const int F = 4096;
  gl::pitch::Fft fft;
  fft.setSize(F);
  auto spec = [&](const std::vector<float>& x) {
    std::vector<double> acc(F / 2, 0.0), re(F), im(F);
    int frames = 0;
    for (double t = t0; t + F / sr <= t1; t += 0.5 * F / sr) {
      const size_t s0 = static_cast<size_t>(t * sr);
      if (s0 + F > x.size()) break;
      for (int i = 0; i < F; ++i) re[static_cast<size_t>(i)] = x[s0 + static_cast<size_t>(i)] * (0.5 - 0.5 * std::cos(2 * kPi * i / (F - 1))), im[static_cast<size_t>(i)] = 0;
      fft.run(re.data(), im.data(), false);
      for (int k = 0; k < F / 2; ++k) acc[static_cast<size_t>(k)] += re[static_cast<size_t>(k)] * re[static_cast<size_t>(k)] + im[static_cast<size_t>(k)] * im[static_cast<size_t>(k)];
      ++frames;
    }
    std::vector<double> sm(F / 2, 0.0);
    for (int k = 1; k < F / 2; ++k) {
      const int lo = std::max(1, static_cast<int>(k / 1.122)), hi = std::min(F / 2 - 1, static_cast<int>(k * 1.122) + 1);
      double s = 0;
      for (int j = lo; j <= hi; ++j) s += acc[static_cast<size_t>(j)];
      sm[static_cast<size_t>(k)] = 10 * std::log10(s / (hi - lo + 1) + 1e-20);
    }
    return std::make_pair(frames, sm);
  };
  const auto [fa, sa] = spec(a);
  const auto [fb, sb] = spec(b);
  if (!fa || !fb) return -1;
  const int k0 = static_cast<int>(200 * F / sr), k1 = static_cast<int>(5000 * F / sr);
  double mean = 0;
  for (int k = k0; k < k1; ++k) mean += sa[static_cast<size_t>(k)] - sb[static_cast<size_t>(k)];
  mean /= (k1 - k0);
  double e = 0;
  for (int k = k0; k < k1; ++k) {
    const double d = sa[static_cast<size_t>(k)] - sb[static_cast<size_t>(k)] - mean;
    e += d * d;
  }
  return std::sqrt(e / (k1 - k0));
}

}  // namespace scribe_bench
