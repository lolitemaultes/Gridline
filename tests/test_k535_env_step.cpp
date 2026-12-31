// K-535 (Q-17): an envelope's Step mode paints every cell a drag passes over.
// Before, each frame painted only the cell under the pointer, so a fast drag (the pointer several cells further
// on in one frame) left the cells in between as they were.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "Check.h"
#include "../src/engine/MEnvStep.h"

using namespace gl;

namespace {

constexpr double kCell = 1.0 / 8.0;  // 8 cells over one unit (snap 8)

// A flat envelope at 0.5 over 0..1.
menv::Env<64> flat() {
  menv::Env<64> e;
  e.add(0.0, 0.5f);
  e.add(1.0, 0.5f);
  e.prepare();
  return e;
}

double at(menv::Env<64>& e, int cellIdx) {
  e.prepare();
  return e.eval((cellIdx + 0.5) * kCell);
}

// A painted cell is a flat step: the same height near its start and near its end.
bool flatAt(menv::Env<64>& e, int cellIdx, double want) {
  e.prepare();
  const double a = e.eval((cellIdx + 0.1) * kCell), b = e.eval((cellIdx + 0.9) * kCell);
  return std::fabs(a - want) < 2e-3 && std::fabs(b - want) < 2e-3;
}

}  // namespace

int main() {
  {  // a press, then one fast frame across the whole width
    menv::Env<64> e = flat();
    menv::paintStep(e, kCell, 1.0, 0.05, 0.2f, false, 0.0, 0.0f);
    menv::paintStep(e, kCell, 1.0, 0.95, 0.9f, true, 0.05, 0.2f);
    // Each cell holds the height on the line from the press (x 0.05, 0.2) to the pointer (x 0.95, 0.9), at its middle.
    int flatCells = 0;
    for (int k = 0; k < 8; ++k) {
      const double mid = (k + 0.5) * kCell, f = std::clamp((mid - 0.05) / 0.9, 0.0, 1.0);
      if (flatAt(e, k, 0.2 + 0.7 * f) || (k == 0 && flatAt(e, 0, 0.2)) || (k == 7 && flatAt(e, 7, 0.9))) ++flatCells;
    }
    char name[160];
    std::snprintf(name, sizeof name, "a fast drag paints all 8 cells as steps on the line (%d of 8)", flatCells);
    expect(flatCells == 8, name);
    expect(std::fabs(at(e, 0) - 0.2) < 1e-3 && std::fabs(at(e, 7) - 0.9) < 1e-3, "the end cells hold the press and the pointer heights");
  }
  {  // backwards, right to left
    menv::Env<64> e = flat();
    menv::paintStep(e, kCell, 1.0, 0.9, 0.8f, false, 0.0, 0.0f);
    menv::paintStep(e, kCell, 1.0, 0.1, 0.1f, true, 0.9, 0.8f);
    int flatCells = 0;
    for (int k = 0; k < 8; ++k) {
      e.prepare();
      if (std::fabs(e.eval((k + 0.1) * kCell) - e.eval((k + 0.9) * kCell)) < 2e-3) ++flatCells;
    }
    const bool painted = flatCells == 8;
    expect(painted, "a fast drag to the left paints every cell too");
  }
  {  // a slow drag inside one cell: only that cell
    menv::Env<64> e = flat();
    menv::paintStep(e, kCell, 1.0, 0.30, 0.7f, false, 0.0, 0.0f);
    menv::paintStep(e, kCell, 1.0, 0.32, 0.6f, true, 0.30, 0.7f);
    menv::Env<64> one = flat();
    menv::paintStep(one, kCell, 1.0, 0.32, 0.6f, false, 0.0, 0.0f);
    bool same = e.n == one.n;
    for (int k = 0; same && k < e.n; ++k) same = std::fabs(e.x[k] - one.x[k]) < 1e-12 && e.y[k] == one.y[k];
    expect(flatAt(e, 2, 0.6) && same, "a drag inside one cell repaints only that cell");
  }
  {  // past the ends: clamped to the first and last cells, never outside 0..xMax
    menv::Env<64> e = flat();
    menv::paintStep(e, kCell, 1.0, -0.4, 0.3f, false, 0.0, 0.0f);
    menv::paintStep(e, kCell, 1.0, 1.7, 0.3f, true, -0.4, 0.3f);
    bool inside = true;
    for (int k = 0; k < e.n; ++k) inside = inside && e.x[k] >= -1e-9 && e.x[k] <= 1.0 + 1e-9;
    expect(inside && e.n <= 64, "a drag past both ends stays inside the envelope");
  }
  {  // a full envelope: painting never writes past its capacity
    menv::Env<8> e;
    e.add(0.0, 0.5f);
    e.add(1.0, 0.5f);
    menv::paintStep(e, 1.0 / 64.0, 1.0, 0.0, 0.2f, false, 0.0, 0.0f);
    menv::paintStep(e, 1.0 / 64.0, 1.0, 1.0, 0.9f, true, 0.0, 0.2f);
    expect(e.n <= 8, "a long drag on a small envelope stays within its points");
  }
  return finish();
}
