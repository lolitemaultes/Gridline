// Gridline - the acid synth's (gl.acid) step sequencer clock, shared by the engine and its editor (K-538: the
// editor's step light took the plain 16th and lit an off-beat step early under Shuffle).
#pragma once
#include <cmath>

namespace gl::acidstep {

// The sequencer's 16th count at `beat` (song beats) with `shuffle` 0..1 (an off-beat 16th starts shuffle / 2 of a
// 16th late) and, in `local`, how far into that step it is (in 16ths, from the step's own start).
inline long stepAt(double beat, double shuffle, double& local) {
  const double stepF = beat * 4.0;
  long k = static_cast<long>(std::floor(stepF));
  local = stepF - static_cast<double>(k);
  if (k % 2 != 0) {  // shuffle delays the off-beat 16ths
    const double delay = shuffle * 0.5;
    if (local < delay) {
      --k;
      local += 1.0;
    } else {
      local -= delay;
    }
  }
  return k;
}

// The step index 0 .. len-1 of a 16th count.
inline int stepIndex(long k, int len) { return static_cast<int>(((k % len) + len) % len); }

}  // namespace gl::acidstep
