// Gridline — "plasma" pack: where the filter graphs put their cutoff / resonance point, and the
// resonance a drag up or down asks for (user 2026-12-17: the point's "drawing / position referring
// the parameters needs to be fixed and clean"). Kept free of ImGui so tests can check the law.
//   * The point is on the response line at the cutoff, where the cutoff's marker line crosses it.
//   * Up / down sets the resonance whose point is at the pointer's height, so the point stays on the
//     line under the pointer; past what the resonance can reach it stops at the end of its range, on
//     the line. A shape the resonance barely moves (under 0.5 dB) is dragged relative instead.
#pragma once
#include <algorithm>
#include <cmath>
#include "plasma_dsp.h"

namespace gl::packs::plasma::graph {

struct FilterNode {
  double hz = 1000.0, db = 0.0;
};

// The graphs' floor for a silent band (their curves draw -60 dB there).
inline double filterMagDb(float mag) { return mag > 1e-6f ? 20.0 * std::log10(static_cast<double>(mag)) : -60.0; }

// The point for a filter: the response at the cutoff (where the cutoff's marker line crosses the
// response; one response evaluation, Filter::responseCurve being an impulse response and an FFT).
inline FilterNode filterNode(int type, double sr, double cut, double res, double var) {
  const float hz = static_cast<float>(std::min(cut, 0.49 * sr));
  float mag = 0.f;
  Filter::responseCurve(type, sr, cut, res, var, &hz, &mag, 1);
  return {static_cast<double>(hz), filterMagDb(mag)};
}

// The resonance (0..1) whose point at cutoff `cut` is at `wantDb`. `flat`: the resonance moves the point
// less than 0.5 dB over its range (the caller drags it relative). About 22 response evaluations.
inline double filterResFor(int type, double sr, double cut, double var, double wantDb, bool& flat) {
  constexpr int kS = 11;
  double lvl[kS + 1], lo = 1e9, hi = -1e9;
  for (int i = 0; i <= kS; ++i) {
    lvl[i] = filterNode(type, sr, cut, static_cast<double>(i) / kS, var).db;
    lo = std::min(lo, lvl[i]), hi = std::max(hi, lvl[i]);
  }
  flat = hi - lo < 0.5;
  if (flat) return 0.0;
  int best = 0;
  for (int i = 1; i <= kS; ++i)
    if (std::fabs(lvl[i] - wantDb) < std::fabs(lvl[best] - wantDb)) best = i;
  // refined between the neighbouring samples (golden section on the miss: the level is smooth in r there)
  auto miss = [&](double r) { return std::fabs(filterNode(type, sr, cut, r, var).db - wantDb); };
  double a = static_cast<double>(std::max(0, best - 1)) / kS, b = static_cast<double>(std::min(kS, best + 1)) / kS;
  constexpr double g = 0.6180339887498949;
  double c = b - g * (b - a), d = a + g * (b - a), mc = miss(c), md = miss(d);
  for (int k = 0; k < 9; ++k) {
    if (mc <= md) b = d, d = c, md = mc, c = b - g * (b - a), mc = miss(c);
    else a = c, c = d, mc = md, d = a + g * (b - a), md = miss(d);
  }
  const double r = 0.5 * (a + b);
  return miss(r) < std::fabs(lvl[best] - wantDb) ? r : static_cast<double>(best) / kS;
}

}  // namespace gl::packs::plasma::graph
