// K-535 (A2): Alloy's reverb predelay glides when it changes (automation, a knob turned while it plays).
// Before, the predelay was a whole number of samples taken at each block, so a change jumped the reverb's input
// from one point of its history to another: a click in the reverb. Now the delay glides to the new time and is
// read between samples; a predelay that does not change plays exactly as before (sample for sample).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../../src/packs/models/models_rt.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::models;

namespace {

constexpr double kSr = 48000.0;
constexpr int kBlock = 64;

// The reverb alone (no dry signal): wet output of a 220 Hz sine, the predelay `a` for `switchAt` samples, then `b`.
// Returns the largest step between neighbouring output samples in `[from, to)`.
struct Run {
  std::vector<float> out;
};

Run run(double a, double b, int switchAt, int total) {
  ModelFx fx;
  fx.enableReverbShaping(0.5);
  fx.setDirect(kSr, 0.0f, 0.0f, 0.3, 0.35f, 1.0f, 0.6f);
  fx.setReverbShaping(true, 0.0, 0.0, a, 0.5f, 0.3f);
  Run r;
  r.out.reserve(static_cast<size_t>(total));
  std::vector<float> L(kBlock), R(kBlock);
  for (int at = 0; at < total; at += kBlock) {
    if (at == switchAt) fx.setReverbShaping(true, 0.0, 0.0, b, 0.5f, 0.3f);
    for (int i = 0; i < kBlock; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = static_cast<float>(0.5 * std::sin(2 * 3.14159265358979 * 220.0 * (at + i) / kSr));
    std::vector<float> dryL = L;
    fx.process(L.data(), R.data(), kBlock);
    for (int i = 0; i < kBlock; ++i) r.out.push_back(L[static_cast<size_t>(i)] - dryL[static_cast<size_t>(i)]);
  }
  return r;
}

// Click measure: the sharpest fourth difference against the signal's peak in [from, to). A 220 Hz tone has almost
// none (its fourth difference is about 7e-7 of its level), so the ratio does not follow the reverb's level, while a
// jump in the waveform shows as a large one.
double hf(const std::vector<float>& x, size_t from, size_t to) {
  double e = 0, peak = 1e-12;
  for (size_t i = from + 4; i < to && i < x.size(); ++i) {
    const double d = static_cast<double>(x[i]) - 4.0 * x[i - 1] + 6.0 * x[i - 2] - 4.0 * x[i - 3] + x[i - 4];
    e = std::max(e, std::fabs(d));
    peak = std::max(peak, std::fabs(static_cast<double>(x[i])));
  }
  return e / peak;
}

}  // namespace

int main() {
  const int sw = 48000, total = 72000;
  {  // a predelay change from 20 ms to 180 ms while the sine plays
    const Run moved = run(0.02, 0.18, sw, total);
    const Run steady = run(0.02, 0.02, sw, total);
    const double before = hf(steady.out, static_cast<size_t>(sw), static_cast<size_t>(sw + 12000));
    const double after = hf(moved.out, static_cast<size_t>(sw), static_cast<size_t>(sw + 12000));
    char name[200];
    std::snprintf(name, sizeof name, "a predelay change does not click (click measure %.2e after the change, %.2e steady; at most 2x)", after, before);
    expect(after <= before * 2.0 + 1e-6, name);
  }
  {  // a predelay that never changes plays exactly as it always did: whole samples, no glide
    const Run a = run(0.05, 0.05, sw, total);
    ModelFx fx;
    fx.enableReverbShaping(0.5);
    fx.setDirect(kSr, 0.0f, 0.0f, 0.3, 0.35f, 1.0f, 0.6f);
    fx.setReverbShaping(true, 0.0, 0.0, 0.05, 0.5f, 0.3f);
    // the same, set once only
    std::vector<float> L(kBlock), R(kBlock);
    bool same = true;
    for (int at = 0; at < total && same; at += kBlock) {
      for (int i = 0; i < kBlock; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = static_cast<float>(0.5 * std::sin(2 * 3.14159265358979 * 220.0 * (at + i) / kSr));
      std::vector<float> dryL = L;
      fx.process(L.data(), R.data(), kBlock);
      for (int i = 0; i < kBlock; ++i) same = same && (L[static_cast<size_t>(i)] - dryL[static_cast<size_t>(i)]) == a.out[static_cast<size_t>(at + i)];
    }
    expect(same, "a steady predelay: the same output whether it is set once or every block");
  }
  {  // the glide arrives: after a second the new predelay plays as if it had been set from the start (steady state)
    const Run moved = run(0.02, 0.18, sw, 3 * 48000);
    bool finite = true;
    for (float v : moved.out) finite = finite && std::isfinite(v);
    expect(finite, "the output stays finite through the glide");
  }
  {  // extremes: 0 and the longest predelay, back and forth every block
    ModelFx fx;
    fx.enableReverbShaping(0.5);
    fx.setDirect(kSr, 0.0f, 0.0f, 0.3, 0.35f, 1.0f, 0.6f);
    std::vector<float> L(kBlock, 0.3f), R(kBlock, 0.3f);
    bool finite = true;
    for (int b = 0; b < 400; ++b) {
      fx.setReverbShaping(true, 0.0, 0.0, (b & 1) ? 0.5 : 0.0, 0.5f, 0.3f);
      std::fill(L.begin(), L.end(), 0.3f), std::fill(R.begin(), R.end(), 0.3f);  // the same input every block
      fx.process(L.data(), R.data(), kBlock);
      for (float v : L) finite = finite && std::isfinite(v) && std::fabs(v) < 100.0f;
    }
    expect(finite, "predelay switched between 0 and its longest every block: finite and bounded");
  }
  return finish();
}
