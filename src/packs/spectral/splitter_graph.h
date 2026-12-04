// Gridline — "spectral" pack: the pure maths behind Band Splitter's interactive graph (gl.splitter):
// snapping a crossover to the nearest note of equal temperament (A4 = 440 Hz), keyboard nudges by a
// semitone (Shift: a tenth), level nudges in dB, note names for the read-out, and the hit test that
// finds the split line or band under the pointer. No ImGui here, so the tests can check it.
#pragma once
#include <algorithm>
#include <cmath>
#include <string>

namespace gl::packs::spectral::splitgraph {

inline constexpr double kLoHz = 20.0, kHiHz = 20000.0;

// The nearest equal-tempered note frequency to hz (kept inside 20 Hz .. 20 kHz).
inline double snapToNote(double hz) {
  const double n = std::round(12.0 * std::log2(std::max(hz, 1e-3) / 440.0));
  return std::clamp(440.0 * std::exp2(n / 12.0), kLoHz, kHiHz);
}

// One keyboard nudge of a crossover: `dir` semitones (a tenth of one when fine).
inline double nudge(double hz, int dir, bool fine) {
  return std::clamp(hz * std::exp2(static_cast<double>(dir) / (fine ? 120.0 : 12.0)), kLoHz, kHiHz);
}

// One keyboard or wheel nudge of a band level: 1 dB (fine: 0.1 dB).
inline double levelStep(double db, int dir, bool fine) { return db + static_cast<double>(dir) * (fine ? 0.1 : 1.0); }

// The nearest note's name ("A4"; C4 = 261.63 Hz).
inline std::string noteName(double hz) {
  static const char* names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  const int midi = static_cast<int>(std::lround(69.0 + 12.0 * std::log2(std::max(hz, 1e-3) / 440.0)));
  return std::string(names[((midi % 12) + 12) % 12]) + std::to_string(midi / 12 - 1);
}

// Cents from the nearest note (-50 .. 50).
inline double centsOff(double hz) {
  const double semis = 12.0 * std::log2(std::max(hz, 1e-3) / 440.0);
  return (semis - std::round(semis)) * 100.0;
}

// xs[0..nb]: the band edges on screen (xs[k + 1] is split line k). The split line within `reach` px of x
// that is nearest to it, or -1.
inline int hitCrossover(const float* xs, int nb, float x, float reach) {
  int best = -1;
  float bd = reach;
  for (int k = 0; k + 1 < nb; ++k) {
    const float d = std::fabs(x - xs[k + 1]);
    if (d <= bd) bd = d, best = k;
  }
  return best;
}

// The band whose range holds x (clamped to the first and last band).
inline int bandAt(const float* xs, int nb, float x) {
  for (int b = 0; b < nb - 1; ++b)
    if (x < xs[b + 1]) return b;
  return nb - 1;
}

}  // namespace gl::packs::spectral::splitgraph
