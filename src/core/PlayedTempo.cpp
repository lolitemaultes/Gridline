// Gridline — K-479 P4: the tempo guess (see PlayedTempo.h).
#include "PlayedTempo.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <tuple>

namespace gl::played {

namespace {
constexpr double kGroup = 0.030;  // notes within this make one onset
constexpr double kSigma = 0.025;
constexpr double kMinBpm = 60, kMaxBpm = 200, kStep = 0.25;
constexpr int kPhases = 32;
constexpr double kMinScore = 0.35;  // (a steady beat scores well above; rubato below)
constexpr size_t kMaxOnsets = 512;  // (the newest)

double gauss(double d) { return std::exp(-d * d / (2 * kSigma * kSigma)); }

struct Fit {
  double score = 0;
  double phase = 0;  // a beat time
};

// How well `on` sits on a beat grid of `bpm` (the best of kPhases phases).
Fit fitAt(const std::vector<Onset>& on, double bpm, double meanW) {
  const double T = 60.0 / bpm;
  const double t0 = on.front().t;
  const double span = on.back().t - t0;
  const int beats = static_cast<int>(std::floor(span / T)) + 2;
  double W = 0;
  for (const Onset& o : on) W += o.w;
  Fit best;
  std::vector<double> a(static_cast<size_t>(beats) + 2);
  for (int j = 0; j < kPhases; ++j) {
    const double ph = t0 + T * j / kPhases;
    std::fill(a.begin(), a.end(), 0.0);
    double fit = 0;
    for (const Onset& o : on) {
      const double x = (o.t - ph) / T;
      auto dist = [&](double n) { return std::fabs(x * n - std::round(x * n)) * T / n; };
      const double gb = gauss(dist(1));
      const double f = std::max({gb, 0.8 * gauss(dist(2)), 0.6 * gauss(dist(3)), 0.5 * gauss(dist(4))});
      fit += o.w * f;
      const long k = std::lround(x) + 1;
      // (a beat's strength: the weight of the onsets near it, not how near: humanising is not unevenness)
      if (k >= 0 && k < static_cast<long>(a.size()) && dist(1) <= 2 * kSigma) a[static_cast<size_t>(k)] += o.w;
    }
    fit /= std::max(1e-9, W);
    // the beats: strong and even (a beat on nothing, or on a weak note, pulls it down)
    double m = 0, s = 0;
    int n = 0;
    const long first = std::lround((on.front().t - ph) / T) + 1, last = std::lround((on.back().t - ph) / T) + 1;
    for (long k = std::max(0L, first); k <= std::min<long>(last, static_cast<long>(a.size()) - 1); ++k) m += a[static_cast<size_t>(k)], ++n;
    if (n == 0) continue;
    m /= n;
    for (long k = std::max(0L, first); k <= std::min<long>(last, static_cast<long>(a.size()) - 1); ++k) s += (a[static_cast<size_t>(k)] - m) * (a[static_cast<size_t>(k)] - m);
    s = std::sqrt(s / n);
    const double reg = std::clamp((m - s) / std::max(1e-9, meanW), 0.0, 2.0);  // (beats on the accents: above 1)
    const double score = fit * reg;
    if (score > best.score) best = Fit{score, ph};
  }
  return best;
}

bool octaveOf(double a, double b) {  // b is a (or a half, double, 2/3 or 3/2 of it) within 4 %
  for (double r : {1.0, 0.5, 2.0, 2.0 / 3.0, 1.5})
    if (std::fabs(b - a * r) <= 0.04 * a * r) return true;
  return false;
}
}  // namespace

std::vector<Onset> onsetsOf(const std::vector<PlayedNote>& notes) {
  std::vector<std::pair<double, double>> on;
  for (const PlayedNote& n : notes) on.push_back({n.on, static_cast<double>(n.velocity)});
  std::sort(on.begin(), on.end());
  std::vector<Onset> out;
  for (const auto& [t, w] : on) {
    if (!out.empty() && t - out.back().t <= kGroup) out.back().w += w;
    else out.push_back(Onset{t, w});
  }
  return out;
}

TempoGuess guessTempo(const std::vector<Onset>& all, double songBpm) {
  TempoGuess g;
  std::vector<Onset> on = all.size() > kMaxOnsets ? std::vector<Onset>(all.end() - static_cast<std::ptrdiff_t>(kMaxOnsets), all.end()) : all;
  g.onsets = static_cast<int>(on.size());
  if (on.size() < 8 || on.back().t - on.front().t < 3.0) return g;
  double meanW = 0;
  for (const Onset& o : on) meanW += o.w;
  meanW /= static_cast<double>(on.size());
  std::vector<std::pair<double, Fit>> fits;
  for (double b = kMinBpm; b <= kMaxBpm + 1e-9; b += kStep) fits.push_back({b, fitAt(on, b, meanW)});
  size_t bi = 0;
  for (size_t i = 1; i < fits.size(); ++i)
    if (fits[i].second.score > fits[bi].second.score) bi = i;
  if (std::getenv("GRIDLINE_K479_TEMPO_TRACE")) {
    auto near = [&](double c) {
      double s = 0, at = 0;
      for (const auto& [b, f] : fits)
        if (std::fabs(b - c) <= 0.02 * c && f.score > s) s = f.score, at = b;
      return std::make_pair(at, s);
    };
    const double b0 = fits[bi].first;
    const auto h = near(b0 / 2), d = near(b0 * 2);
    std::fprintf(stderr, "tempo: raw best %.2f %.3f | half %.2f %.3f | double %.2f %.3f\n", b0, fits[bi].second.score, h.first, h.second, d.first, d.second);
  }
  double bpm = fits[bi].first;
  double best = fits[bi].second.score;
  double phase = fits[bi].second.phase;
  // Into 80-160, unless the other octave is clearly better.
  auto refine = [&](double target) {  // the best candidate near `target` (+-3 %)
    double bb = target, bs = -1, bp = phase;
    for (const auto& [b, f] : fits)
      if (std::fabs(b - target) <= 0.03 * target && f.score > bs) bb = b, bs = f.score, bp = f.phase;
    return std::make_tuple(bb, bs, bp);
  };
  if (bpm < 80 || bpm > 160) {
    const double other = bpm < 80 ? bpm * 2 : bpm / 2;
    if (other >= kMinBpm && other <= kMaxBpm) {
      const auto [ob, os, op] = refine(other);
      if (os >= 0 && best <= os * 1.15) bpm = ob, best = os, phase = op;
    }
  }
  // Confidence: against the best reading that is no octave of this one.
  double rival = 0;
  for (const auto& [b, f] : fits)
    if (!octaveOf(bpm, b) && std::fabs(b - bpm) > 0.03 * bpm) rival = std::max(rival, f.score);
  g.confidence = rival > 0 ? best / rival : 10.0;
  g.score = best;
  if (std::getenv("GRIDLINE_K479_TEMPO_TRACE"))
    std::fprintf(stderr, "tempo: best %.2f score %.3f rival %.3f song %.2f -> %.3f\n", bpm, best, rival, songBpm, [&] {
      double ss = 0;
      for (const auto& [b, f] : fits)
        if (std::fabs(b - songBpm) <= 0.6 * kStep) ss = std::max(ss, f.score);
      return ss;
    }());
  if (g.confidence < kMinConfidence || best < kMinScore) return g;
  // The song's own tempo, when it fits about as well (within 5 % of the best score).
  if (songBpm >= kMinBpm && songBpm <= kMaxBpm) {
    double ss = -1, sp = phase;
    for (const auto& [b, f] : fits)
      if (std::fabs(b - songBpm) <= 0.6 * kStep && f.score > ss) ss = f.score, sp = f.phase;
    if (ss >= 0.95 * best) {
      g.songTempo = true;
      bpm = songBpm;
      phase = sp;
    }
  }
  // Fine tempo: the onsets' own spacing around the chosen candidate (a least-squares beat line).
  {
    const double T = 60.0 / bpm;
    double sx = 0, sy = 0, sxx = 0, sxy = 0, n = 0;
    for (const Onset& o : on) {
      const double x = (o.t - phase) / T;
      const double k = std::round(x * 2) / 2;  // beats and halves
      if (std::fabs(x - k) * T > 2 * kSigma) continue;
      sx += k, sy += o.t, sxx += k * k, sxy += k * o.t, ++n;
    }
    const double den = n * sxx - sx * sx;
    if (n >= 4 && den > 1e-9 && !g.songTempo) {
      const double slope = (n * sxy - sx * sy) / den;  // seconds a beat
      if (slope > 0 && std::fabs(60.0 / slope - bpm) <= 0.03 * bpm) {
        bpm = 60.0 / slope;
        phase = (sy - slope * sx) / n;
      }
    }
  }
  g.ok = true;
  g.bpm = bpm;
  g.beat = phase;
  const double T = 60.0 / bpm;
  g.downbeat = on.front().t;
  for (const Onset& o : on) {
    const double x = (o.t - phase) / T;
    if (std::fabs(x - std::round(x)) * T <= 2 * kSigma) {
      g.downbeat = o.t;
      break;
    }
  }
  return g;
}

}  // namespace gl::played
