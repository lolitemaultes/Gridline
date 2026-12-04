// Gridline - "modulation" pack: the Sidechain Ducker's (gl.scduck) laws as the editor draws them. They are the
// engine's own (SidechainDucker::process in modulation_dsp.cpp): a fast 10 ms peak detector on the key, the static
// curve gr = min(range, over * (1 - 1 / ratio)) above the threshold, and the reduction smoothed with Attack while it
// grows and Release while it falls. The tests run the engine on a steady input with the same key and compare.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace gl::packs::modulation::duckgraph {

inline double coef(double seconds, double sr) { return seconds <= 0 ? 1.0 : 1.0 - std::exp(-1.0 / (seconds * sr)); }

struct Law {
  double threshold = -24, ratio = 4, range = 60, attack = 0.003, release = 0.15;
};

// The static curve: the level out for a key level in (dB), with the key on the track itself.
inline double transfer(const Law& l, double inDb) {
  const double over = inDb - l.threshold;
  return inDb - (over > 0 ? std::min(l.range, over * (1.0 - 1.0 / std::max(1.0, l.ratio))) : 0.0);
}

// The test key: a kick (a 55 Hz body sweeping down from 165 Hz, 70 ms decay) every `period` seconds.
inline double kickKey(double t, double period = 0.5) {
  const double ph = std::fmod(t, period);
  return 0.9 * std::exp(-ph / 0.07) * std::fabs(std::sin(2.0 * 3.14159265358979323846 * 55.0 * ph * (1.0 + 2.0 * std::exp(-ph / 0.02))));
}
// The kick's level (its decay, dB), as the over-time graph draws it.
inline double kickLevelDb(double t, double period = 0.5) {
  const double ph = std::fmod(t, period);
  return 20.0 * std::log10(std::max(1e-6, 0.9 * std::exp(-ph / 0.07)));
}

// The gain reduction (dB, >= 0) per sample for the key samples `key` at rate `sr`, from rest.
inline void reduction(const Law& l, const double* key, int n, double sr, double* grOut) {
  const double det = coef(0.01, sr), atk = coef(l.attack, sr), rel = coef(l.release, sr);
  const double ratio = std::max(1.0, l.ratio);
  double env = 0, gs = 0;
  for (int i = 0; i < n; ++i) {
    const double x = std::fabs(key[i]);
    env = x > env ? x : env + (x - env) * det;
    const double lev = env > 1e-9 ? 20.0 * std::log10(env) : -180.0;
    const double over = lev - l.threshold;
    const double gr = over > 0 ? std::min(l.range, over * (1.0 - 1.0 / ratio)) : 0.0;
    gs += (gr - gs) * (gr > gs ? atk : rel);
    grOut[i] = gs;
  }
}

}  // namespace gl::packs::modulation::duckgraph
