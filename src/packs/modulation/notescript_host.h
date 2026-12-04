// Gridline — "modulation" pack: Note Script 2's host functions: their ids (the compiler emits them, the engine
// answers them) and the pure scale / chord / rhythm helpers both sides use. Realtime-safe (no allocation).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "modulation.h"

namespace gl::packs::modulation::ns {

enum HostId : int {
  HSnap, HSnapUp, HSnapDown, HInScale, HDegree, HFromDegree, HPc, HOct, HTranspose, HNearest, HChord, HChordSize, HDiatonic,
  HEvery, HSwing, HPhase, HEuclid, HRand, HRandInt, HGauss, HChoose, HChanceF, HWalk, HShuffle, HCount, HToggle, HHold,
  HHeld, HHeldNote, HLowest, HHighest
};

struct Scale {
  int root = 0;
  unsigned mask = 0xFFF;
  bool in(int p) const { return (mask >> (((p - root) % 12 + 12) % 12)) & 1u; }
  int count() const {
    int n = 0;
    for (int k = 0; k < 12; ++k) n += (mask >> k) & 1u;
    return std::max(1, n);
  }
  // The k-th scale note above the root (0-based, within one octave).
  int note(int k) const {
    int seen = 0;
    for (int s = 0; s < 12; ++s)
      if ((mask >> s) & 1u) {
        if (seen == k) return s;
        ++seen;
      }
    return 0;
  }
  int up(int p) const {
    for (int d = 0; d < 12; ++d)
      if (in(p + d)) return p + d;
    return p;
  }
  int down(int p) const {
    for (int d = 0; d < 12; ++d)
      if (in(p - d)) return p - d;
    return p;
  }
  int nearest(int p) const {  // up first at each distance (as Key Remap's Nearest)
    for (int d = 0; d < 12; ++d) {
      if (in(p + d)) return p + d;
      if (in(p - d)) return p - d;
    }
    return p;
  }
  // Scale degree of p (0 = the root) and the octave base it counts from.
  int degree(int p) const {
    const int q = down(p);
    const int rel = ((q - root) % 12 + 12) % 12;
    int d = 0;
    for (int s = 0; s < rel; ++s) d += (mask >> s) & 1u;
    return d;
  }
  // Absolute degree index (degrees from the root of octave -1), for stepping.
  int absDegree(int p) const {
    const int q = down(p);
    const int base = static_cast<int>(std::floor((q - root) / 12.0));
    return base * count() + degree(q);
  }
  int fromAbs(int ad) const {
    const int c = count();
    const int o = static_cast<int>(std::floor(static_cast<double>(ad) / c));
    return root + 12 * o + note(ad - o * c);
  }
};

inline double clampPitch(double p) { return std::clamp(p, 0.0, 127.0); }

// One of k hits spread over n steps (step 0 is a hit).
inline bool euclidHit(int k, int n, int step) {
  if (n <= 0 || k <= 0) return false;
  k = std::min(k, n);
  const int s = ((step % n) + n) % n;
  return (s * k) % n < k;
}

}  // namespace gl::packs::modulation::ns
