// Gridline - K-631: the Braid board's places. A long chain continues on the next line; an opened card takes
// several places of its line (or the whole line in a narrow panel) and pushes what is below it down.
// Where a card is drawn and which place lies under the pointer are the two directions of the same sums.
//
// Pure header (no ImGui / SDL dependency), unit-tested in tests/test_k631_braid_place.cpp.
#pragma once
#include <algorithm>
#include <cmath>

#include "ClampSafe.h"

namespace gl::braidplace {

struct Wrap {
  float ox = 0, oy = 0, z = 1;                                  // the first place's corner, the zoom
  float cellW = 176, cardW = 148, cellH = 86, cardH = 60, lineGap = 22;  // at 100 %
  int per = 1000, rows = 1;                                     // places on a line, rows of a line
  int openCol = -1, openRow = -1, span = 1;                     // the opened card and how many places it takes
  float openH = 0;                                              // its height (screen px)

  float rowGap() const { return cellH - cardH; }
  bool open() const { return openCol >= 0; }
  int reach() const { return clampSafe(span, 1, std::max(1, per)); }
  // Column <-> place in drawing order. An opened card that no longer fits on its line starts the next one.
  int openPlace() const { return openCol % per + reach() > per ? (openCol / per + 1) * per : openCol; }
  int placeOf(int col) const { return !open() || col < openCol ? col : col == openCol ? openPlace() : openPlace() + reach() + col - openCol - 1; }
  int colOf(int place) const {
    if (!open() || place < openCol) return place;
    const int end = openPlace() + reach();
    return place < end ? openCol : place - end + openCol + 1;
  }
  int lineOf(int place) const { return place / per; }
  float push() const { return open() ? std::max(0.0f, openH - cardH * z) : 0.0f; }  // what the opened card pushes down
  float lineTop(int line) const {
    return oy + static_cast<float>(line) * (static_cast<float>(rows) * cellH + lineGap) * z + (open() && line > lineOf(openPlace()) ? push() : 0.0f);
  }
  float lineBottom(int line) const {
    return lineTop(line) + (static_cast<float>(rows) * cellH - rowGap()) * z + (open() && line == lineOf(openPlace()) ? push() : 0.0f);
  }
  float x(int place) const { return ox + static_cast<float>(place % per) * cellW * z; }
  float y(int place, int row) const {
    const int line = lineOf(place);
    return lineTop(line) + static_cast<float>(row) * cellH * z + (open() && line == lineOf(openPlace()) && row > openRow ? push() : 0.0f);
  }
};

struct Place {
  int col = 0, row = 0;
  int place = 0, line = 0;  // in drawing order
  bool turn = false;        // right of a line's last card: the first place of the next line, marked where the pointer is
  bool operator==(const Place& o) const { return col == o.col && row == o.row && place == o.place && line == o.line && turn == o.turn; }
};

constexpr float kLineRest = 4.0f;  // the pointer has to be this far past the border between two lines to change line

// The place under the pointer, kept to the columns lo .. hi. `last` is the last column on the board, `was` the line
// the pointer was on in the frame before (-1: none).
inline Place placeAt(const Wrap& w, float px, float py, int lo, int hi, int last, int was = -1) {
  const int lines = w.lineOf(w.placeOf(std::max(0, last))) + 1;
  auto border = [&](int line) { return (w.lineBottom(line) + w.lineTop(line + 1)) * 0.5f; };
  Place r;
  while (r.line + 1 < lines && py >= border(r.line)) ++r.line;
  if (was >= 0 && was < lines && was != r.line) {
    const float b = border(was < r.line ? was : was - 1);
    if (std::fabs(py - b) < kLineRest) r.line = was;
  }
  const int at = static_cast<int>(std::floor((px - w.ox + (w.cellW - w.cardW) * 0.5f * w.z) / (w.cellW * w.z)));
  r.turn = at >= w.per && r.line + 1 < lines;
  r.place = r.line * w.per + clampSafe(at, 0, r.turn ? w.per : w.per - 1);
  r.col = w.colOf(r.place);
  if (r.col < lo || r.col > hi) r.col = clampSafe(r.col, lo, std::max(lo, hi)), r.turn = false;
  if (!r.turn) r.place = w.placeOf(r.col), r.line = w.lineOf(r.place);
  float dy = py - w.lineTop(r.line);
  if (w.open() && r.line == w.lineOf(w.openPlace()) && dy > (static_cast<float>(w.openRow) * w.cellH + w.cardH) * w.z) dy = std::max((static_cast<float>(w.openRow) * w.cellH + w.cardH) * w.z, dy - w.push());
  r.row = clampSafe(static_cast<int>(std::floor((dy + w.rowGap() * 0.5f * w.z) / (w.cellH * w.z))), 0, r.line + 1 < lines ? w.rows - 1 : w.rows);
  return r;
}

// One step with the arrow keys from (col, row): sideways along the chain, up and down through the rows and lines.
inline Place step(const Wrap& w, int col, int row, int dx, int dy, int lo, int hi, int last) {
  const int lines = w.lineOf(w.placeOf(std::max(0, last))) + 1;
  Place r;
  r.col = clampSafe(col + dx, lo, std::max(lo, hi)), r.row = row + dy;
  const int place = w.placeOf(r.col), line = w.lineOf(place);
  if (r.row < 0) {
    r.row = 0;
    if (line > 0) r.col = clampSafe(w.colOf(place - w.per), lo, std::max(lo, hi)), r.row = w.rows - 1;
  } else if (r.row >= w.rows) {
    if (line + 1 < lines) r.col = clampSafe(w.colOf(place + w.per), lo, std::max(lo, hi)), r.row = 0;
    else r.row = w.rows;
  }
  r.place = w.placeOf(r.col), r.line = w.lineOf(r.place);
  return r;
}

}  // namespace gl::braidplace
