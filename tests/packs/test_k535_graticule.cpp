// Gridline - K-535: Graticule's wave view holds at most 16384 frames, so above ~0.34 s (at 48 kHz) it shows
// less than the set window, while its label printed the set value. The label now prints the span shown;
// both wave views (legacy and reference) take their frame count and label from one law.
#include <cmath>
#include <cstdio>
#include "../Check.h"
#include "packs/utility/utility.h"

using namespace gl::packs::utility;

int main() {
  // Under the cap the view shows exactly the set window.
  expect(scopeWaveFrames(0.04, 48000, 16) == 1920, "graticule: 40 ms at 48 kHz is 1920 frames");
  expect(std::fabs(scopeWaveShownSec(0.04, 48000, 16) - 0.04) < 1e-9, "graticule: 40 ms is shown as 40 ms");
  // Over it, 16384 frames: 341 ms at 48 kHz, 372 ms at 44.1 kHz, 171 ms at 96 kHz.
  expect(scopeWaveFrames(0.5, 48000, 16) == 16384, "graticule: the wave view holds at most 16384 frames");
  const double s48 = scopeWaveShownSec(0.5, 48000, 16), s44 = scopeWaveShownSec(0.5, 44100, 64), s96 = scopeWaveShownSec(0.3, 96000, 64);
  std::printf("# 0.5 s window shows %.1f ms at 48 kHz, %.1f ms at 44.1 kHz; 0.3 s at 96 kHz shows %.1f ms\n", s48 * 1000, s44 * 1000, s96 * 1000);
  expect(std::fabs(s48 - 16384.0 / 48000) < 1e-9, "graticule: a 0.5 s window at 48 kHz is labelled 341 ms");
  expect(std::fabs(s44 - 16384.0 / 44100) < 1e-9, "graticule: a 0.5 s window at 44.1 kHz is labelled 372 ms");
  expect(std::fabs(s96 - 16384.0 / 96000) < 1e-9, "graticule: a 0.3 s window at 96 kHz is labelled 171 ms");
  // The floor: very short windows still draw a minimum number of frames.
  expect(scopeWaveFrames(0.005, 4000, 64) == 64, "graticule: the legacy view draws at least 64 frames");
  expect(std::fabs(scopeWaveShownSec(0.2, 0, 16) - 0.2) < 1e-12, "graticule: no sample rate yet: the set window");
  return finish();
}
