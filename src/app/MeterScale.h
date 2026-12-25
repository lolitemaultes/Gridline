// Gridline - the dB scale beside the Master meter (MixerView.cpp): where its ticks and labels go, and the
// label text. No ImGui here (tested in test_k475_theme). K-475 A3b: a tick never touches its label (3 px
// gap at 100%, scaled with the interface), and a level above 0 dB reads "+6", never "6" after a tick
// (which read as "-6").
#pragma once
#include <cstdio>

namespace gl::meterscale {

struct Geometry {
  float tickX0, tickX1;  // the tick, from the meter's right edge
  float labelX;          // the label's left edge
};
inline Geometry geometry(float meterRight, float scale = 1.0f) {
  const float s = scale > 0 ? scale : 1.0f;
  return {meterRight + 1.0f * s, meterRight + 3.0f * s, meterRight + 6.0f * s};
}
// "+6", "0", "-12" (`out` of 16 chars or more).
inline void label(char* out, int size, int db) {
  if (db > 0) std::snprintf(out, static_cast<size_t>(size), "+%d", db);
  else std::snprintf(out, static_cast<size_t>(size), "%d", db);
}

}  // namespace gl::meterscale
