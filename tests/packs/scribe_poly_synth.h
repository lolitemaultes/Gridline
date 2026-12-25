// Gridline - polyphonic test material with exact truth, for the Scribe 1.1 engine work (K-470 K0).
//
// Every piece is generated (no recordings): a progression of chords in a key, voiced three to six notes
// deep, played by one of five instruments, with the truth of every note (start, end, MIDI pitch, voice,
// doubled or not). The instruments are built to test what a polyphonic reader must handle:
//   * Keys:   a piano-like tone: partials stretched by inharmonicity (f_k = k f0 sqrt(1 + B k^2), B up to
//             4e-4 in the bass), each decaying faster the higher it is, a short hammer thump. Decaying chords.
//   * Pluck:  a plucked string: bright attack, harmonics with a pluck-position comb and fast decay, played as
//             broken chords (an arpeggio over each chord) with every note ringing on.
//   * Pad:    two slightly detuned saw-like tones per note, slow attack and release, steady: sustained chords.
//   * Choir:  three sung parts (soprano, alto, bass line) with vowel formants, vibrato and drift, each part a
//             melody of its own over the chords (the parts cross the chord changes at different times).
//   * Double: one sung melody doubled at the unison (a second take: slightly detuned, a little late) or at the
//             octave below; the truth marks the pair as one doubled note.
// Deterministic for a seed (integer random numbers; maths in double). Sizes are small: a few seconds each.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include "scribe_synth.h"

namespace scribe_poly {

using scribe_synth::kPi;
using scribe_synth::Rng;

enum class Kind : int { Keys = 0, Pluck, Pad, Choir, Double, Count };
inline const char* kindName(Kind k) {
  static const char* n[] = {"keys", "pluck", "pad", "choir", "double"};
  return n[static_cast<int>(k)];
}

struct PNote {
  double t0 = 0, t1 = 0;  // seconds: sounding from the attack to the end of its release (where the level is < -40 dB)
  double midi = 60;       // the played pitch (MIDI; 440 Hz grid)
  int voice = 0;          // part index (0 = the lowest)
  bool doubled = false;   // a unison or octave double of another note (that note carries it too)
};

struct Piece {
  double sr = 48000;
  std::vector<float> x;
  std::vector<PNote> notes;  // sorted by start
  Kind kind = Kind::Keys;
  // The notes sounding at time t (their indexes).
  std::vector<size_t> activeAt(double t) const {
    std::vector<size_t> out;
    for (size_t i = 0; i < notes.size(); ++i)
      if (notes[i].t0 <= t && t < notes[i].t1) out.push_back(i);
    return out;
  }
};

struct Opts {
  uint64_t seed = 1;
  Kind kind = Kind::Keys;
  double seconds = 8;
  double sr = 48000;
  int root = 0;          // key
  bool minor = false;
  int maxVoices = 4;     // chord depth (3..6)
  double chordSec = 1.6; // one chord this long
  bool octaveDouble = false;  // Double: an octave below instead of a unison
};

namespace detail {

inline double hz(double midi) { return 440.0 * std::exp2((midi - 69.0) / 12.0); }

// Chord tones of degree `deg` (0..6) of the key: a triad or a seventh, voiced from `bass` upwards.
inline std::vector<int> chord(int root, bool minor, int deg, int voices, int bass, Rng& r) {
  static const int kMaj[7] = {0, 2, 4, 5, 7, 9, 11}, kMin[7] = {0, 2, 3, 5, 7, 8, 10};
  const int* sc = minor ? kMin : kMaj;
  auto degPc = [&](int d) { return (root + sc[((d % 7) + 7) % 7]) % 12; };
  std::vector<int> pcs = {degPc(deg), degPc(deg + 2), degPc(deg + 4)};
  if (voices >= 4 && r.uni() < 0.6) pcs.push_back(degPc(deg + 6));  // a seventh now and then
  std::vector<int> out;
  int m = bass;
  while (((m % 12) + 12) % 12 != pcs[0]) ++m;  // the root in the bass
  out.push_back(m);
  size_t k = 1;
  int last = m;
  while (static_cast<int>(out.size()) < voices) {
    const int pc = pcs[k % pcs.size()];
    int n = last + 3;  // at least a minor third above the last (no clusters)
    while (((n % 12) + 12) % 12 != pc) ++n;
    out.push_back(n);
    last = n;
    ++k;
  }
  return out;
}

// A sung part (the scribe_synth voice model, one note): adds into x.
inline void singNote(std::vector<float>& x, double sr, double t0, double t1, double midi, double level, int vowel, double vibDepth,
                     double vibRate, double detuneCt, double& ph, Rng& r) {
  const int64_t a = static_cast<int64_t>(t0 * sr), b = std::min<int64_t>(static_cast<int64_t>(x.size()), static_cast<int64_t>(t1 * sr));
  const double drift = r.range(0, 2 * kPi);
  for (int64_t k = a; k < b; ++k) {
    const double rel = (k - a) / sr, rem = (b - k) / sr;
    const double env = level * std::min({1.0, rel / 0.04, rem / 0.06});
    const double m = midi + detuneCt / 100.0 + 0.06 * std::sin(2 * kPi * 0.5 * rel + drift) +
                     vibDepth * std::clamp((rel - 0.25) / 0.3, 0.0, 1.0) * std::sin(2 * kPi * vibRate * rel);
    const double f0 = hz(m);
    ph += f0 / sr;
    const double w = 2 * kPi * (ph - std::floor(ph));
    const int K = std::min(30, static_cast<int>(0.45 * sr / f0));
    double y = 0;
    for (int h = 1; h <= K; ++h) y += scribe_synth::formantEnv(h * f0, vowel) / h * std::sin(h * w);
    x[static_cast<size_t>(k)] += static_cast<float>(0.25 * env * y);
  }
}

}  // namespace detail

// One piece of `o.kind`.
inline Piece make(const Opts& o) {
  using namespace detail;
  Rng r(o.seed * 7477 + static_cast<uint64_t>(o.kind) * 131 + 17);
  Piece p;
  p.sr = o.sr;
  p.kind = o.kind;
  const int64_t N = static_cast<int64_t>(o.seconds * o.sr);
  p.x.assign(static_cast<size_t>(N), 0.f);
  const int voices = std::clamp(o.maxVoices, 2, 6);
  // The progression: I, vi, IV, V, ... (degrees), one chord per chordSec.
  static const int kProg[8] = {0, 5, 3, 4, 0, 3, 1, 4};
  std::vector<std::vector<int>> chords;
  std::vector<double> at;
  for (double t = 0.15; t + o.chordSec * 0.6 < o.seconds - 0.2; t += o.chordSec) {
    const int deg = kProg[chords.size() % 8];
    chords.push_back(chord(o.root, o.minor, deg, voices, 43 + static_cast<int>(r.uni() * 4), r));
    at.push_back(t);
  }
  auto addNote = [&](double t0, double t1, double midi, int voice, bool doubled) {
    t1 = std::min(t1, o.seconds - 0.01);
    if (t1 - t0 > 0.05) p.notes.push_back({t0, t1, midi, voice, doubled});
  };
  switch (o.kind) {
    case Kind::Keys:
    case Kind::Pluck:
    case Kind::Pad: {
      for (size_t c = 0; c < chords.size(); ++c) {
        const std::vector<int>& ch = chords[c];
        for (size_t v = 0; v < ch.size(); ++v) {
          const double midi = ch[v];
          const double f0 = hz(midi);
          double t0 = at[c] + (o.kind == Kind::Keys ? r.range(0, 0.012) : 0.0);
          if (o.kind == Kind::Pluck) t0 = at[c] + 0.11 * static_cast<double>(v);  // broken chord, low to high
          double hold = o.chordSec * (o.kind == Kind::Pad ? 0.97 : 0.92) - (t0 - at[c]);
          const double level = r.range(0.5, 0.8) / std::sqrt(static_cast<double>(ch.size()));
          const int64_t a = static_cast<int64_t>(t0 * o.sr);
          // Sounding time: the keys' and the pluck's level falls to -40 dB inside the hold (the note ends there).
          const double decay = o.kind == Kind::Keys ? std::clamp(2.2 - (midi - 48) * 0.03, 0.6, 2.4) : o.kind == Kind::Pluck ? std::clamp(1.4 - (midi - 48) * 0.02, 0.4, 1.4) : 1e9;
          const double sounding = std::min(hold, decay * 4.6);  // (where the fundamental is 40 dB down)
          const double rel = o.kind == Kind::Pad ? 0.12 : 0.03;
          const int64_t b = std::min<int64_t>(N, static_cast<int64_t>((t0 + hold + rel) * o.sr));
          const double B = o.kind == Kind::Keys ? std::clamp(4e-4 * std::exp2(-(midi - 36) / 24.0), 5e-5, 4e-4) : o.kind == Kind::Pluck ? 2e-5 : 0.0;
          const int K = std::min(24, static_cast<int>(0.45 * o.sr / f0));
          const double pluckPos = 0.13 + 0.05 * r.uni();
          std::vector<double> amp(static_cast<size_t>(K) + 1), fk(static_cast<size_t>(K) + 1), dk(static_cast<size_t>(K) + 1), phs(static_cast<size_t>(K) + 1);
          for (int k = 1; k <= K; ++k) {
            const size_t s = static_cast<size_t>(k);
            fk[s] = k * f0 * std::sqrt(1 + B * k * k);
            if (o.kind == Kind::Keys) amp[s] = 1.0 / std::pow(k, 1.1) * (k == 1 ? 0.8 : 1.0);
            else if (o.kind == Kind::Pluck) amp[s] = std::fabs(std::sin(kPi * k * pluckPos)) / k;
            else amp[s] = 1.0 / k * (1.0 / (1 + std::pow(fk[s] / 2500.0, 2)));
            dk[s] = o.kind == Kind::Pad ? 0.0 : (1.0 + 0.35 * (k - 1)) / decay;
            phs[s] = r.range(0, 2 * kPi);
          }
          for (int64_t i = a; i < b; ++i) {
            const double tt = (i - a) / o.sr;
            double env;
            if (o.kind == Kind::Pad) env = std::min(1.0, tt / 0.25) * std::min(1.0, std::max(0.0, (t0 + hold + rel - (i / o.sr)) / rel));
            else env = std::min(1.0, tt / 0.002) * std::min(1.0, std::max(0.0, (t0 + hold + rel - (i / o.sr)) / rel));
            double y = 0;
            for (int k = 1; k <= K; ++k) {
              const size_t s = static_cast<size_t>(k);
              const double e = o.kind == Kind::Pad ? 1.0 : std::exp(-dk[s] * tt);
              if (e < 1e-4) continue;
              y += amp[s] * e * std::sin(2 * kPi * fk[s] * tt + phs[s]);
              if (o.kind == Kind::Pad) y += amp[s] * 0.7 * std::sin(2 * kPi * fk[s] * std::exp2(7.0 / 1200.0) * tt + phs[s] * 1.7);
            }
            if (o.kind == Kind::Keys && tt < 0.01) y += 0.3 * r.noise() * (1 - tt / 0.01);  // hammer
            p.x[static_cast<size_t>(i)] += static_cast<float>(0.3 * level * env * y);
          }
          addNote(t0, t0 + (o.kind == Kind::Pad ? hold : sounding), midi, static_cast<int>(v), false);
        }
      }
      break;
    }
    case Kind::Choir: {
      // Three parts: the bass line on the chord roots, an alto and a soprano melody on chord tones, each part
      // changing at its own times (the soprano moves twice per chord).
      static const int kVow[3] = {0, 2, 1};
      for (int part = 0; part < 3; ++part) {
        double ph = r.uni();
        const int steps = part == 2 ? 2 : 1;
        for (size_t c = 0; c < chords.size(); ++c) {
          for (int s = 0; s < steps; ++s) {
            const std::vector<int>& ch = chords[c];
            int midi = ch[0];
            if (part == 1) midi = ch[std::min<size_t>(1, ch.size() - 1)] + 12;
            if (part == 2) midi = ch[std::min<size_t>(static_cast<size_t>(1 + s), ch.size() - 1)] + 12 + (ch.size() > 3 ? 0 : 12);
            while (part == 2 && midi < 64) midi += 12;
            while (part == 1 && midi < 55) midi += 12;
            const double len = o.chordSec / steps;
            const double t0 = at[c] + s * len + 0.03 * part, t1 = t0 + len - 0.09;
            singNote(p.x, o.sr, t0, t1, midi, 0.7, kVow[part], 0.25 + 0.1 * part, 5.0 + 0.4 * part, r.range(-8, 8), ph, r);
            addNote(t0, t1, midi, part, false);
          }
        }
      }
      break;
    }
    case Kind::Double: {
      scribe_synth::Opts so;
      so.seed = o.seed;
      so.seconds = o.seconds;
      so.sr = o.sr;
      so.root = o.root;
      so.minor = o.minor;
      so.consonants = false;
      so.lo = 57, so.hi = 72;
      const scribe_synth::Voice lead = scribe_synth::sing(so);
      for (size_t i = 0; i < lead.x.size(); ++i) p.x[i] += lead.x[i];
      double ph = 0.3;
      Rng r2(o.seed * 977 + 3);  // the second take: the same melody sung again, its own vibrato and timing
      for (const scribe_synth::TNote& n : lead.notes) {
        const double late = r2.range(0.008, 0.025);
        const double midi = n.midi - (o.octaveDouble ? 12 : 0);
        singNote(p.x, o.sr, n.t0 + late, n.t1 + late * 0.5, midi, 0.55, 1, 0.2, 5.4, o.octaveDouble ? 0.0 : r2.range(6, 14), ph, r2);
        addNote(n.t0, n.t1, n.midi, 1, true);
        addNote(n.t0 + late, n.t1 + late * 0.5, midi, 0, true);
      }
      break;
    }
    case Kind::Count: break;
  }
  std::sort(p.notes.begin(), p.notes.end(), [](const PNote& a, const PNote& b) { return a.t0 < b.t0 || (a.t0 == b.t0 && a.midi < b.midi); });
  // Normalise to -3 dBFS peak (the same loudness for every kind).
  float pk = 0;
  for (float v : p.x) pk = std::max(pk, std::fabs(v));
  if (pk > 0) {
    const float g = 0.708f / pk;
    for (float& v : p.x) v *= g;
  }
  return p;
}

}  // namespace scribe_poly
