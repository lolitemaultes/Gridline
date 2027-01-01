// Gridline - the Live layout's session grid geometry (K-112c): where a title, slot or stop cell
// lies. Every edge is an unsnapped position (the grid's origin plus whole steps) snapped once to a
// device pixel, then inset by a whole number of device pixels (K-276, app/PixelGrid.h), so the gap
// between neighbouring cells is the same across columns and rows, under the titles and above the
// stop row, at any window size and interface scale. Pure geometry, so a test can measure it.
// c080-clips-c ("Stage tiles"): clips are tiles of three sizes (View > Clip tiles: compact, normal,
// large); the track headers are two rows (the name, then a level meter and a volume knob).
#pragma once
#include "PixelGrid.h"

namespace gl::livegrid {

constexpr float kPad = 8;

// One tile size's measures. Every size keeps one gap and one header height, and its stop squares centre
// on its launch keys, so a column's parts share their edges whatever the size.
struct Metrics {
  float titleH;     // the track header: the name row and the meter row (GitHub #91: 48, the meter row holds a 22 px knob)
  float nameH;      // the header's name row (the meter and volume row is the rest)
  float gap;        // between columns, slot rows, under the headers and above the stop row
  float cellH;      // a tile's height
  float colW;       // a column's step (its tile plus one gap)
  float mainW;      // the scene column's step
  float launchW;    // a tile's launch key, from the tile's left
  float launchCx;   // the launch key's centre, from the tile's left (the stop squares centre there too)
  float sceneKeyW;  // a scene's launch key
  float slotH() const { return cellH + gap; }
};

enum TileSize : int { kTilesCompact = 0, kTilesNormal = 1, kTilesLarge = 2, kTileSizes = 3 };

inline Metrics metricsFor(int size) {
  switch (size) {
    case kTilesCompact: return {48, 22, 4, 24, 124, 184, 24.5f, 12, 32};
    case kTilesLarge: return {48, 22, 4, 56, 180, 232, 38.5f, 19, 46};
    default: return {48, 22, 4, 40, 152, 208, 30.5f, 15, 38};
  }
}
// The tile size in use (the app sets it from the setting each frame; normal by default).
inline int& tileSizeRef() {
  static int s = kTilesNormal;
  return s;
}
inline int tileSize() { return tileSizeRef() < 0 || tileSizeRef() >= kTileSizes ? static_cast<int>(kTilesNormal) : tileSizeRef(); }
// c080-pads-dock: a grid that flexes its columns to its width (the Pads window) sets these measures while it
// draws; null: the tile size's own.
inline const Metrics*& metricsOverride() {
  static const Metrics* p = nullptr;
  return p;
}
inline const Metrics& metrics() {
  static const Metrics m[kTileSizes] = {metricsFor(kTilesCompact), metricsFor(kTilesNormal), metricsFor(kTilesLarge)};
  if (metricsOverride()) return *metricsOverride();
  return m[tileSize()];
}

struct Cell {
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

// A position on the nearest device-pixel edge (`dpp`: device px per logical px).
inline float snap(float v, float dpp = 1.0f) { return pixelgrid::edge(v, dpp); }

// Column t's drawn span: its own edge snapped, the gap taken off its right end.
inline pixelgrid::Span column(float originX, int t, float dpp = 1.0f) {
  const Metrics& m = metrics();
  const float a = snap(originX, dpp) + kPad + static_cast<float>(t) * m.colW;  // the origin snapped first: one rounding for every column
  return pixelgrid::block(a, a + m.colW, dpp, 0.0f, m.gap);
}
inline float columnX(float originX, int t, float dpp = 1.0f) { return column(originX, t, dpp).x0; }
// The title row's top and bottom.
inline float titleY(float originY, float dpp = 1.0f) { return snap(snap(originY, dpp) + kPad, dpp); }
inline float titleBottom(float originY, float dpp = 1.0f) { return snap(snap(originY, dpp) + kPad + metrics().titleH, dpp); }
// The header's name row's bottom (its meter row under it).
inline float nameBottom(float originY, float dpp = 1.0f) { return snap(snap(originY, dpp) + kPad + metrics().nameH, dpp); }
// Slot row k's drawn span (k == rows: the stop row): the gap taken off its top, so the first row
// sits one gap under the titles.
inline pixelgrid::Span row(float originY, int k, float dpp = 1.0f) {
  const Metrics& m = metrics();
  const float a = snap(originY, dpp) + kPad + m.titleH + static_cast<float>(k) * m.slotH();
  return pixelgrid::block(a, a + m.slotH(), dpp, m.gap, 0.0f);
}
inline float rowY(float originY, int k, float dpp = 1.0f) { return row(originY, k, dpp).x0; }

inline Cell title(float ox, float oy, int t, float dpp = 1.0f) {
  const pixelgrid::Span c = column(ox, t, dpp);
  return {c.x0, titleY(oy, dpp), c.x1, titleBottom(oy, dpp)};
}
inline Cell slot(float ox, float oy, int t, int k, float dpp = 1.0f) {
  const pixelgrid::Span c = column(ox, t, dpp), r = row(oy, k, dpp);
  return {c.x0, r.x0, c.x1, r.x1};
}

// The scene column's left edge: pinned flush at the panel's right edge, one pad in, as the track columns
// start one pad in at the left (c080-pads-dock, user 2026-11-30: Main stays at the right edge; the
// columns fill from the left, they scroll under it, and the space between is the drop area). The
// scene column's drawn width is its step less 8, so its right edge is `visX0 + availW - kPad`.
inline float sceneX(float visX0, float availW, float dpp = 1.0f) {
  return snap(visX0 + availW - kPad - metrics().mainW + 8, dpp);
}

}  // namespace gl::livegrid
