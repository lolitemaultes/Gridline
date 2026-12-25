// K-544 (coordinator 12-17): a row of knob cells: even knobs when the widest label fits an equal cell; label-sized
// cells otherwise; never a label wider than its cell.
#include <cmath>
#include "../Check.h"
#include "../../src/packs/samplers/knob_cells.h"

int main() {
  using gl::packs::samplers::knobCells;
  float cx[4], cw[4];
  {  // English: Transpose / Fine / Bend / Glide, the widest fits a quarter of 264
    const float need[4] = {60, 34, 36, 38};
    knobCells(0, 264, need, 4, cx, cw);
    bool even = true, fits = true;
    for (int i = 1; i < 4; ++i) even = even && std::fabs((cx[i] - cx[i - 1]) - 66.0f) <= 1.0f;
    for (int i = 0; i < 4; ++i) fits = fits && need[i] <= cw[i] + 0.01f;
    expect(even, "the widest label fits an equal cell: the knob centres are evenly spaced");
    expect(fits, "no label wider than its cell (equal cells)");
  }
  {  // German: Transponieren is wider than a quarter
    const float need[4] = {86, 34, 36, 38};
    knobCells(0, 264, need, 4, cx, cw);
    bool fits = true;
    for (int i = 0; i < 4; ++i) fits = fits && need[i] <= cw[i] + 0.01f;
    expect(fits, "no label wider than its cell (label-sized cells)");
    expect(std::fabs(cx[3] + cw[3] * 0.5f - 264.0f) < 0.01f, "the cells fill the row");
  }
  return finish();
}
