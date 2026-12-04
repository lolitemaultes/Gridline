// Gridline - K-112c: the Live layout's session grid keeps one gap between neighbouring cells:
// across columns, between slot rows, under the titles and above the stop row, all kGap made a
// whole number of device pixels, with every edge on a device pixel, whatever the panel's origin
// (fractional window positions at 1280, 1440 and 1920 wide screens, scrolled or not) and at the
// interface scales 100 %, 125 %, 150 % and 200 % (1, 1.25, 1.5 and 2 device px per logical px).
// c080-clips-c: at every tile size (View > Clip tiles: compact, normal, large); and the sizes themselves:
// normal by default, an unknown size reads as normal, the steps grow from compact to large with one gap and
// one header height, and the scene column follows a one-column drop column when the tracks leave room.
#include <cmath>
#include <cstdio>
#include "Check.h"
#include "app/LiveGrid.h"

using namespace gl::livegrid;

namespace {
float dppNow = 1.0f;
bool near(float a, float b) { return std::fabs(a - b) < 1e-3f; }
bool onDevice(float v) { return near(v * dppNow, std::round(v * dppNow)); }
bool wholeCell(const Cell& c) { return onDevice(c.x0) && onDevice(c.y0) && onDevice(c.x1) && onDevice(c.y1); }
}  // namespace

int main() {
  const float origins[][2] = {{308, 60}, {308.5f, 60.25f}, {307.4f, 59.6f}, {612.75f, 83.5f}, {1.0f / 3.0f, 2.0f / 3.0f}, {955.49f, 401.51f}};
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  constexpr int kCols = 12, kRows = 9;
  expect(tileSize() == kTilesNormal, "tiles: normal by default");
  for (int size = 0; size < kTileSizes; ++size)
  for (const float dpp : scales) {
    tileSizeRef() = size;
    dppNow = dpp;
    const float kGap = metrics().gap, kColW = metrics().colW, kSlotH = metrics().slotH();
    const float gap = gl::pixelgrid::whole(kGap, dpp);  // kGap as whole device px
    const float cellW = gl::pixelgrid::whole(kColW, dpp) - gap, cellH = gl::pixelgrid::whole(kSlotH, dpp) - gap;
    for (const auto& o : origins) {
      bool edges = true, cols = true, rows = true, titles = true, stop = true, sizes = true;
      for (int t = 0; t < kCols; ++t) {
        const Cell tt = title(o[0], o[1], t, dpp), first = slot(o[0], o[1], t, 0, dpp);
        edges = edges && wholeCell(tt);
        titles = titles && near(first.y0 - tt.y1, gap) && near(tt.x0, first.x0) && near(tt.x1, first.x1);
        for (int k = 0; k <= kRows; ++k) {  // k == kRows: the stop row
          const Cell c = slot(o[0], o[1], t, k, dpp);
          edges = edges && wholeCell(c);
          sizes = sizes && near(c.x1 - c.x0, cellW) && near(c.y1 - c.y0, cellH);
          if (t + 1 < kCols) cols = cols && near(slot(o[0], o[1], t + 1, k, dpp).x0 - c.x1, gap);
          if (k + 1 < kRows) rows = rows && near(slot(o[0], o[1], t, k + 1, dpp).y0 - c.y1, gap);
          if (k == kRows) stop = stop && near(c.y0 - slot(o[0], o[1], t, k - 1, dpp).y1, gap);
        }
      }
      char name[200];
      const double ox = static_cast<double>(o[0]), oy = static_cast<double>(o[1]), sc = static_cast<double>(dpp);
      std::snprintf(name, sizeof name, "tiles %d scale %.2f origin %.2f,%.2f: every edge on a device pixel", size, sc, ox, oy);
      expect(edges, name);
      std::snprintf(name, sizeof name, "tiles %d scale %.2f origin %.2f,%.2f: column gaps are one width", size, sc, ox, oy);
      expect(cols, name);
      std::snprintf(name, sizeof name, "tiles %d scale %.2f origin %.2f,%.2f: row gaps are one width", size, sc, ox, oy);
      expect(rows, name);
      std::snprintf(name, sizeof name, "tiles %d scale %.2f origin %.2f,%.2f: the gap under the titles is the same", size, sc, ox, oy);
      expect(titles, name);
      std::snprintf(name, sizeof name, "tiles %d scale %.2f origin %.2f,%.2f: the gap above the stop row is the same", size, sc, ox, oy);
      expect(stop, name);
      std::snprintf(name, sizeof name, "tiles %d scale %.2f origin %.2f,%.2f: every cell is the same size", size, sc, ox, oy);
      expect(sizes, name);
    }
    char name[120];
    std::snprintf(name, sizeof name, "tiles %d scale %.2f: the gap is at least one device pixel", size, static_cast<double>(dpp));
    expect(gap * dpp >= 1.0f - 1e-3f, name);
  }
  for (int size = 0; size < kTileSizes; ++size) {
    const Metrics m = metricsFor(size);
    char name[120];
    std::snprintf(name, sizeof name, "tiles %d: the column gap equals the row gap", size);
    expect(m.colW - (m.colW - m.gap) == m.slotH() - m.cellH, name);
    std::snprintf(name, sizeof name, "tiles %d: the launch key's centre inside the key, the key inside the tile", size);
    expect(m.launchCx > 2 && m.launchCx < m.launchW && m.launchW < m.colW - m.gap, name);
    std::snprintf(name, sizeof name, "tiles %d: the header's name row inside the header, the meter row at least 18 px", size);
    expect(m.nameH > 0 && m.titleH - m.nameH >= 18, name);
    std::snprintf(name, sizeof name, "tiles %d: one gap and one header height with normal", size);
    expect(m.gap == metricsFor(kTilesNormal).gap && m.titleH == metricsFor(kTilesNormal).titleH, name);
  }
  expect(metricsFor(kTilesCompact).cellH < metricsFor(kTilesNormal).cellH && metricsFor(kTilesNormal).cellH < metricsFor(kTilesLarge).cellH,
         "tiles: compact shorter than normal, normal shorter than large");
  expect(metricsFor(kTilesCompact).colW < metricsFor(kTilesNormal).colW && metricsFor(kTilesNormal).colW < metricsFor(kTilesLarge).colW,
         "tiles: compact narrower than normal, normal narrower than large");
  expect(metricsFor(kTilesNormal).cellH == 40 && metricsFor(kTilesNormal).colW == 152, "tiles: normal tiles are about 150 x 40 (the approved concept; steps of 4 px stay whole at 125 %)");
  tileSizeRef() = 7;
  expect(tileSize() == kTilesNormal && metrics().cellH == metricsFor(kTilesNormal).cellH, "tiles: an unknown size reads as normal");
  tileSizeRef() = -1;
  expect(tileSize() == kTilesNormal, "tiles: a negative size reads as normal");
  // The scene column (c080-pads-dock, user 2026-11-30): pinned flush at the right edge whatever the tracks, its
  // right edge one pad in, as the first column's left edge is one pad in.
  tileSizeRef() = kTilesNormal;
  {
    const Metrics& m = metrics();
    const float x = sceneX(0, 1440);
    expect(x == snap(1440 - kPad - m.mainW + 8), "scene column: pinned at the right edge");
    expect(x + (m.mainW - 8) == 1440 - kPad, "scene column: its right edge one pad in from the panel's");
    expect(sceneX(100, 1440) == x + 100, "scene column: pinned while the columns scroll");
  }
  // A flexing grid's measures (the Pads window) stand in while set, then the tile size's again.
  {
    Metrics flex = metricsFor(kTilesNormal);
    flex.colW = 131;
    metricsOverride() = &flex;
    expect(metrics().colW == 131 && columnX(0, 2) == kPad + 262, "flex: the columns step by the set width");
    metricsOverride() = nullptr;
    expect(metrics().colW == 152, "flex: cleared, the tile size's width again");
  }
  return finish();
}
