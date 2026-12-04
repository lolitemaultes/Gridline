// Gridline - synthetic sung melodies with exact truth, for the Scribe analysis tests (K-84).
//
// An additive voice (harmonics with a glottal tilt and three vowel formants that change per note)
// sings a random melody in a key, in phrases of 4..8 notes that settle on a tonic-chord note (half
// of them on the tonic) before a breath: legato glides between notes, scoops into some notes, delayed
// vibrato on long notes, slow drift, level changes, breath noise in the voice, and gaps that hold a
// sibilant, a breath, a plosive burst or silence. The truth is the pitch per sample, the glottal
// epochs, the notes (boundaries in the middle of each glide) and the consonant spans.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace scribe_synth {

constexpr double kPi = 3.14159265358979323846;

struct Rng {
  uint64_t s;
  explicit Rng(uint64_t seed) : s(seed * 2862933555777941757ull + 3037000493ull) {}
  double uni() {
    s = s * 6364136223846793005ull + 1442695040888963407ull;
    return static_cast<double>(s >> 11) / 9007199254740992.0;
  }
  double range(double a, double b) { return a + (b - a) * uni(); }
  double noise() { return 2.0 * uni() - 1.0; }
};

struct TNote {
  double t0, t1, midi;
};
struct TSpan {
  double t0, t1;
  int kind;  // 0 sibilant, 1 plosive, 2 breath
};

struct Voice {
  double sr = 48000;
  std::vector<float> x;
  std::vector<float> midi;  // per sample, 0 = unvoiced
  std::vector<double> epochs;
  std::vector<TNote> notes;
  std::vector<TSpan> spans;
  double midiAt(double t) const {
    const int64_t i = static_cast<int64_t>(t * sr);
    return i >= 0 && i < static_cast<int64_t>(midi.size()) ? midi[static_cast<size_t>(i)] : 0.0;
  }
};

struct Opts {
  uint64_t seed = 1;
  double lo = 55, hi = 74;  // MIDI range
  int root = 0;
  bool minor = false;
  double seconds = 20;
  double sr = 48000;
  double vibProb = 0.6;
  double breath = 0.004;     // breath noise in the voice (relative)
  bool consonants = true;
  bool fast = false;         // short notes (a fast run)
  bool gaps = true;
  bool single = false;       // one long note over the whole length (lo is its pitch)
  double detune = 0;         // the singer's own tuning, semitones off A4 = 440
};

inline double formantEnv(double f, int vowel) {
  static const double F[3][3] = {{730, 1090, 2440}, {530, 1840, 2480}, {570, 840, 2410}};
  static const double B[3] = {110, 140, 200}, A[3] = {1.0, 0.5, 0.3};
  double e = 0.02;
  for (int k = 0; k < 3; ++k) e += A[k] / (1.0 + std::pow((f - F[vowel][k]) / B[k], 2));
  return e;
}

inline Voice sing(const Opts& o) {
  Rng r(o.seed);
  Voice v;
  v.sr = o.sr;
  const int64_t N = static_cast<int64_t>(o.seconds * o.sr);
  v.x.assign(static_cast<size_t>(N), 0.f);
  v.midi.assign(static_cast<size_t>(N), 0.f);
  static const int kMaj[7] = {0, 2, 4, 5, 7, 9, 11}, kMin[7] = {0, 2, 3, 5, 7, 8, 10};
  const int* sc = o.minor ? kMin : kMaj;
  // Scale notes in range.
  std::vector<int> pool;
  for (int m = static_cast<int>(std::ceil(o.lo)); m <= static_cast<int>(std::floor(o.hi)); ++m)
    for (int d = 0; d < 7; ++d)
      if (((m - o.root) % 12 + 12) % 12 == sc[d]) pool.push_back(m);
  if (pool.empty()) pool.push_back(static_cast<int>(o.lo));
  auto isTonicish = [&](int m) {
    const int pc = ((m - o.root) % 12 + 12) % 12;
    return pc == 0 || pc == 7 || pc == (o.minor ? 3 : 4);
  };
  // Note plan: (start, end, midi, gapBefore kind) - each note owns [t0, t1), gaps sit between.
  struct Plan {
    double t0, t1;
    int midi;
    bool gapBefore;
    int vowel;
    double level, vibRate, vibDepth, vibDelay, driftPh, glide;
    bool scoop;
  };
  std::vector<Plan> plan;
  size_t idx = 0;
  for (size_t i = 0; i < pool.size(); ++i)
    if (((pool[i] - o.root) % 12 + 12) % 12 == 0) {
      idx = i;
      if (pool[i] >= (o.lo + o.hi) / 2 - 6) break;
    }
  double t = 0.25;
  int count = 0, inPhrase = 0, phraseLen = 5;
  bool endPhrase = false;
  while (!o.single) {
    // Phrases of 4..8 notes; the last one settles on a note of the tonic chord, held, then a breath.
    const bool phraseEnd = inPhrase + 1 >= phraseLen;
    double dur = o.fast ? r.range(0.11, 0.24) : r.range(0.18, 0.75);
    if (phraseEnd) dur = o.fast ? r.range(0.3, 0.5) : r.range(0.5, 0.9);
    bool gap = count == 0 || endPhrase || (o.gaps && r.uni() < 0.3);
    const int prev = plan.empty() ? -1 : plan.back().midi;
    // Melodic step on the scale (mostly small), pulled to the tonic triad now and then.
    if (count > 0) {
      const double u = r.uni();
      int step = u < 0.35 ? 1 : u < 0.7 ? -1 : u < 0.82 ? 2 : u < 0.94 ? -2 : (r.uni() < 0.5 ? 4 : -4);
      if (r.uni() < 0.1) step = r.uni() < 0.5 ? 7 : -7;  // an octave leap
      long ni = static_cast<long>(idx) + step;
      if (ni < 0 || ni >= static_cast<long>(pool.size())) ni = static_cast<long>(idx) - step;
      ni = std::clamp<long>(ni, 0, static_cast<long>(pool.size()) - 1);
      if (phraseEnd && r.uni() < 0.5) {  // half the phrases settle on the tonic itself
        long bestI = ni;
        for (long d = 0; d < 8; ++d) {
          if (ni + d < static_cast<long>(pool.size()) && ((pool[static_cast<size_t>(ni + d)] - o.root) % 12 + 12) % 12 == 0) { bestI = ni + d; break; }
          if (ni - d >= 0 && ((pool[static_cast<size_t>(ni - d)] - o.root) % 12 + 12) % 12 == 0) { bestI = ni - d; break; }
        }
        ni = bestI;
      } else if (phraseEnd || r.uni() < 0.3) {  // land on a tonic-triad note nearby
        for (long d = 0; d < 3; ++d) {
          if (ni + d < static_cast<long>(pool.size()) && isTonicish(pool[static_cast<size_t>(ni + d)])) { ni += d; break; }
          if (ni - d >= 0 && isTonicish(pool[static_cast<size_t>(ni - d)])) { ni -= d; break; }
        }
      }
      idx = static_cast<size_t>(ni);
    }
    const int m = pool[idx];
    if (m == prev) gap = true;  // the same note again needs a break
    double gapLen = gap && count > 0 ? (endPhrase ? r.range(0.2, 0.35) : r.range(0.07, 0.17)) : 0.0;
    const double t0 = t + gapLen, t1 = t0 + dur;
    if (t1 > o.seconds - 0.3) break;
    Plan p;
    p.t0 = t0, p.t1 = t1, p.midi = m, p.gapBefore = gap;
    p.vowel = static_cast<int>(r.uni() * 3) % 3;
    p.level = r.range(0.55, 1.0);
    const bool vib = dur >= 0.4 && r.uni() < o.vibProb;
    p.vibRate = vib ? r.range(4.8, 6.5) : 0.0;
    p.vibDepth = vib ? r.range(0.25, 0.6) : 0.0;
    p.vibDelay = r.range(0.12, 0.28);
    p.driftPh = r.range(0, 2 * kPi);
    p.glide = r.range(0.03, 0.07);
    p.scoop = gap && r.uni() < 0.3;
    plan.push_back(p);
    t = t1;
    ++count;
    endPhrase = phraseEnd;
    inPhrase = phraseEnd ? 0 : inPhrase + 1;
    if (phraseEnd) phraseLen = 4 + static_cast<int>(r.uni() * 5);
  }
  if (o.single) {
    Plan p;
    p.t0 = 0.2, p.t1 = o.seconds - 0.2, p.midi = static_cast<int>(o.lo), p.gapBefore = true, p.vowel = 0, p.level = 0.9;
    p.vibRate = 5.6, p.vibDepth = 0.45, p.vibDelay = 0.3, p.driftPh = 0.5, p.glide = 0.05, p.scoop = false;
    plan.push_back(p);
  }
  // Truth notes.
  for (size_t i = 0; i < plan.size(); ++i) {
    TNote tn{plan[i].t0, plan[i].t1, static_cast<double>(plan[i].midi)};
    v.notes.push_back(tn);
  }
  // Gaps: consonants.
  for (size_t i = 1; i < plan.size(); ++i) {
    if (!plan[i].gapBefore || !o.consonants) continue;
    const double g0 = plan[i - 1].t1, g1 = plan[i].t0;
    const double u = r.uni();
    if (u < 0.3) v.spans.push_back({g0 + 0.015, g1 - 0.01, 0});
    else if (u < 0.5 && g1 - g0 > 0.06) v.spans.push_back({g1 - 0.03, g1 - 0.022, 1});
    else if (u < 0.75) v.spans.push_back({g0 + 0.02, g1 - 0.015, 2});
  }
  // Pitch, level and vowel per sample over the voiced notes.
  std::vector<float> lvl(static_cast<size_t>(N), 0.f);
  std::vector<uint8_t> vow(static_cast<size_t>(N), 0);
  for (size_t i = 0; i < plan.size(); ++i) {
    const Plan& p = plan[i];
    const bool joinNext = i + 1 < plan.size() && !plan[i + 1].gapBefore;
    const int64_t a = static_cast<int64_t>(p.t0 * o.sr), b = static_cast<int64_t>(p.t1 * o.sr);
    for (int64_t k = a; k < b && k < N; ++k) {
      const double tt = k / o.sr, rel = tt - p.t0;
      double m = p.midi;
      // Glide into the next note (centred on the boundary) and out of the previous one.
      if (joinNext) {
        const double g = plan[i + 1].glide, d = p.t1 - tt;
        if (d < g / 2) m += (plan[i + 1].midi - p.midi) * 0.5 * (1 - std::cos(kPi * (0.5 - d / g)));
      }
      if (i > 0 && !p.gapBefore) {
        const double g = p.glide;
        if (rel < g / 2) m += (plan[i - 1].midi - p.midi) * 0.5 * (1 - std::cos(kPi * (0.5 - rel / g)));
      }
      if (p.scoop) m -= 0.8 * std::exp(-rel / 0.035);
      m += 0.08 * std::sin(2 * kPi * 0.6 * rel + p.driftPh);
      if (p.vibDepth > 0) {
        const double fade = std::clamp((rel - p.vibDelay) / 0.2, 0.0, 1.0);
        m += p.vibDepth * fade * std::sin(2 * kPi * p.vibRate * rel);
      }
      v.midi[static_cast<size_t>(k)] = static_cast<float>(m + o.detune);
      double l = p.level;
      if (p.gapBefore) l *= std::min(1.0, rel / 0.015);
      if (!joinNext) l *= std::min(1.0, (p.t1 - tt) / 0.015);
      lvl[static_cast<size_t>(k)] = static_cast<float>(l * (1.0 + 0.04 * std::sin(2 * kPi * 3.1 * tt)));
      vow[static_cast<size_t>(k)] = static_cast<uint8_t>(p.vowel);
    }
  }
  // Voice.
  double ph = 0, lpN = 0;
  for (int64_t k = 0; k < N; ++k) {
    const double m = v.midi[static_cast<size_t>(k)];
    double y = 0;
    if (m > 0) {
      const double f0 = 440.0 * std::exp2((m - 69.0) / 12.0);
      const double prev = ph;
      ph += f0 / o.sr;
      if (std::floor(ph) != std::floor(prev)) v.epochs.push_back((k - 1) + (std::floor(ph) - prev) / (ph - prev));
      const int K = std::min(40, static_cast<int>(0.45 * o.sr / f0));
      const double w = 2 * kPi * (ph - std::floor(ph));
      for (int h = 1; h <= K; ++h) y += formantEnv(h * f0, vow[static_cast<size_t>(k)]) / h * std::sin(h * w);
      y *= 0.35 * lvl[static_cast<size_t>(k)];
      lpN += (r.noise() - lpN) * 0.3;
      y += o.breath * 8.0 * lpN * lvl[static_cast<size_t>(k)];
    }
    v.x[static_cast<size_t>(k)] = static_cast<float>(y + 1e-5 * r.noise());
  }
  // Consonants.
  for (const TSpan& s : v.spans) {
    const int64_t a = static_cast<int64_t>(s.t0 * o.sr), b = std::min<int64_t>(N, static_cast<int64_t>(s.t1 * o.sr));
    double z1 = 0, z2 = 0, lp = 0;
    for (int64_t k = a; k < b; ++k) {
      const double rel = (k - a) / o.sr, rem = (b - k) / o.sr;
      const double n = r.noise();
      double y = 0;
      if (s.kind == 0) {  // sibilant: twice-differenced noise (bright)
        const double d1 = n - z1, d2 = d1 - z2;
        z1 = n, z2 = d1;
        y = 0.06 * d2 * std::min({1.0, rel / 0.01, rem / 0.01});
      } else if (s.kind == 1) {  // plosive: a short burst
        y = 0.35 * n * std::exp(-rel / 0.002);
      } else {  // breath: soft, darker noise
        lp += (n - lp) * 0.25;
        y = 0.012 * lp * std::min({1.0, rel / 0.02, rem / 0.02});
      }
      v.x[static_cast<size_t>(k)] += static_cast<float>(y);
    }
  }
  return v;
}

}  // namespace scribe_synth
