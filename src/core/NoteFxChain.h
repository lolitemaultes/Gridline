// Gridline - K-630: the note effect chain as one element: which arrangement its place holds, where its blocks
// stand and what a drag or a key press means. Pure (no ImGui): tests/test_k630_notefx_chain.cpp.
//
//   Row    the effects side by side in playing order (notes in, 1, 2, ..., +, the instrument), going on in a next
//          line where the width ends;
//   List   one effect per line, for a narrow window; the two ends' names are left out (the order is top to bottom);
//   (the Device chain's small form is a card of its own: a strip per effect, drawn there.)
//
// The arrangement depends on the place and on the longest effect name there is in this language, never on which
// effects the chain holds: Row from two of the widest blocks beside each other, back to Row from List only
// kSpare px later, and it stays while a block is dragged.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>
#include "ClampSafe.h"

namespace gl::nfchain {

enum class Arrange : unsigned char { None = 0, Row = 1, List = 2 };

constexpr float kBlockH = 28;   // a block (its controls are 22 high)
constexpr float kArrowW = 20;   // between two blocks of a line: the arrow, with its air
constexpr float kLineGap = 8;   // between two lines
constexpr float kSpare = 16;    // back to the wider arrangement only this much later
constexpr float kListMinW = 180;  // the list's smallest width (icon, name, switch, menu)

struct Box {
  float x = 0, y = 0, w = 0, h = 0;
  float right() const { return x + w; }
  float cx() const { return x + w * 0.5f; }
  float cy() const { return y + h * 0.5f; }
};

// `widest`: the block of the longest effect name.
inline float rowMinW(float widest) { return 2 * widest + 2 * kArrowW; }

inline Arrange pick(float width, float widest, Arrange was, bool dragging) {
  const float need = rowMinW(widest);
  if (was == Arrange::Row) return width >= need ? Arrange::Row : Arrange::List;
  if (was == Arrange::List) return width >= need + kSpare && !dragging ? Arrange::Row : Arrange::List;
  return width >= need ? Arrange::Row : Arrange::List;
}

struct Parts {
  std::vector<float> blocks;  // the widths the effects' blocks ask for
  float lead = 0;             // "Notes in" (0: none)
  float add = 0;              // the add button
  float tail = 0;             // the instrument's name (0: none)
};
struct Layout {
  Arrange arrange = Arrange::Row;
  Box lead, add, tail;        // (w 0: not shown)
  std::vector<Box> blocks;
  std::vector<Box> arrows;    // the arrow behind the lead, behind each block and behind the add button
  std::vector<int> line;      // each block's line
  int lines = 0;
  float height = 0;
};

// Places everything from 0,0 in `width`.
inline Layout layout(Arrange a, const Parts& p, float width) {
  Layout L;
  L.arrange = a;
  if (a == Arrange::List) {
    float y = 0;
    for (size_t k = 0; k < p.blocks.size(); ++k) {
      L.blocks.push_back({0, y, width, kBlockH});
      L.line.push_back(static_cast<int>(k));
      y += kBlockH + 4;
    }
    if (p.add <= 0) {  // (its button stands elsewhere)
      L.lines = static_cast<int>(p.blocks.size());
      L.height = std::max(0.0f, y - 4);
      return L;
    }
    if (!p.blocks.empty()) y += 4;  // 8 above the add button
    L.add = {0, y, std::min(p.add, width), kBlockH};
    L.lines = static_cast<int>(p.blocks.size()) + 1;
    L.height = y + kBlockH;
    return L;
  }
  float x = 0, y = 0;
  int line = 0;
  // An element and the arrow behind it; the arrow may stand at the line's end, so it counts for the fit.
  auto put = [&](float w, bool arrow) {
    w = std::min(w, width);
    if (x > 0 && x + w + (arrow ? kArrowW : 0) > width + 0.5f) x = 0, y += kBlockH + kLineGap, ++line;
    const Box b{x, y, w, kBlockH};
    x += w;
    if (arrow) L.arrows.push_back({x, y, kArrowW, kBlockH}), x += kArrowW;
    return b;
  };
  if (p.lead > 0) L.lead = put(p.lead, true);
  for (float w : p.blocks) {
    L.blocks.push_back(put(w, true));
    L.line.push_back(line);
  }
  L.add = put(p.add, p.tail > 0);
  if (p.tail > 0) L.tail = put(p.tail, false);
  L.lines = line + 1;
  L.height = y + kBlockH;
  return L;
}

// The place 0..n a drop at (x, y) goes into: in front of the first block whose middle is behind the pointer.
inline int insertAt(const Layout& L, float x, float y) {
  const int n = static_cast<int>(L.blocks.size());
  if (n == 0) return 0;
  if (L.arrange == Arrange::List) {
    int k = 0;
    while (k < n && y > L.blocks[static_cast<size_t>(k)].cy()) ++k;
    return k;
  }
  // The line nearest to the pointer.
  int line = L.line[0];
  float best = 1e9f;
  for (int k = 0; k < n; ++k) {
    const Box& b = L.blocks[static_cast<size_t>(k)];
    const float d = std::fabs(y - b.cy());
    if (d < best - 0.01f) best = d, line = L.line[static_cast<size_t>(k)];
  }
  int k = 0;
  while (k < n && (L.line[static_cast<size_t>(k)] < line || (L.line[static_cast<size_t>(k)] == line && x > L.blocks[static_cast<size_t>(k)].cx()))) ++k;
  return k;
}

// The mark of a drop at place `at`: a 2 px line between two blocks (vertical in a row, horizontal in a list).
inline Box dropMark(const Layout& L, int at) {
  const int n = static_cast<int>(L.blocks.size());
  if (L.arrange == Arrange::List) {
    if (n == 0) return {0, L.add.y - 3, L.add.w, 2};
    const bool end = at >= n;
    const Box& b = L.blocks[static_cast<size_t>(end ? n - 1 : std::max(0, at))];
    return {b.x, end ? b.y + b.h + 1 : std::max(0.0f, b.y - 3), b.w, 2};
  }
  if (n == 0 || at >= n) {
    const Box& b = n ? L.blocks[static_cast<size_t>(n - 1)] : L.add;
    return {n ? b.right() + kArrowW * 0.5f - 1 : b.x - 3, b.y, 2, b.h};
  }
  const Box& b = L.blocks[static_cast<size_t>(std::max(0, at))];
  return {b.x > 0 ? b.x - kArrowW * 0.5f - 1 : 0, b.y, 2, b.h};
}

// Whether the drop's mark stands on this arrow (which then is not drawn).
inline bool covers(const Box& arrow, const Box& mark) {
  return mark.w > 0 && mark.x < arrow.right() && mark.right() > arrow.x && mark.y < arrow.y + arrow.h && mark.y + mark.h > arrow.y;
}

// The place an effect at `from` ends at when dropped into place `at` (0..n); `from` itself: nothing moves.
inline int moveTo(int from, int at) { return at > from ? at - 1 : at; }
// A step by key: the place one earlier or later, or the same at an end.
inline int stepTo(int from, int dir, int n) { return clampSafe(from + (dir < 0 ? -1 : 1), 0, std::max(0, n - 1)); }

}  // namespace gl::nfchain
