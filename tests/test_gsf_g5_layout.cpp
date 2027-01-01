// Gridline - GSF G5 (K-530): the GSF layout model (core/GsfLayout.h), headless: the 880 / 600 px breakpoints with their
// 16 px band, and the parts' boxes in the wide and narrow layouts (whole px, inside the body, never overlapping, the
// stacking order kept, the remainder in the last column).
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "Check.h"
#include "core/GsfLayout.h"

using namespace gl::gsf::layout;

namespace {
bool whole(float v) { return std::fabs(v - std::round(v)) < 1e-4f; }
bool overlaps(const Box& a, const Box& b) { return a.x < b.x1() && b.x < a.x1() && a.y < b.y1() && b.y < a.y1(); }
}  // namespace

int main() {
  // ---- breakpoints
  expect(pick(880, Size::Narrow) == Size::Wide && pick(879, Size::Narrow) == Size::Narrow, "880 px is wide, 879 narrow");
  expect(pick(600, Size::Narrow) == Size::Narrow && pick(420, Size::Wide) == Size::Narrow, "600 and under are narrow");
  Size s = Size::Narrow;
  std::string seq;
  for (float w : {870.f, 879.f, 880.f, 872.f, 866.f, 864.f, 863.f, 870.f, 879.f, 880.f}) {
    s = pick(w, s);
    seq += s == Size::Wide ? 'W' : 'n';
  }
  expect(seq == "nnWWWWnnnW", ("across 880 with the 16 px band: no flicker (" + seq + ")").c_str());
  expect(std::string(sizeName(Size::Wide)) == "wide" && std::string(sizeName(Size::Narrow)) == "narrow", "size names");

  // ---- boxes
  const std::vector<PartSpec> parts = {{"spectrum", 180, 0, 2}, {"notches", 120, 1, 1}, {"motion", 90, 1, 1}, {"effects", 60, 0, 2}};
  std::vector<Box> b;
  const float hw = place(parts, Size::Wide, 880, 8, b);
  bool ok = b.size() == parts.size(), in = true, wh = true, sep = true;
  for (size_t i = 0; i < b.size(); ++i) {
    in = in && b[i].x >= 0 && b[i].x1() <= 880.0f + 1e-4f && b[i].y >= 0;
    wh = wh && whole(b[i].x) && whole(b[i].y) && whole(b[i].w) && whole(b[i].h);
    for (size_t j = i + 1; j < b.size(); ++j) sep = sep && !overlaps(b[i], b[j]);
  }
  expect(ok && in && wh && sep, "wide: boxes on whole px, inside the body, none overlapping");
  expect(b[0].x == 0 && b[3].x == 0 && b[3].y == b[0].y1() + 8, "wide: a column stacks its parts in order, 8 px apart");
  expect(b[1].x == b[0].x1() + 8 && b[2].y == b[1].y1() + 8, "wide: the second column starts a gap after the first");
  expect(b[1].x1() == 880.0f, "wide: the last column takes the rounding remainder (ends at the body's edge)");
  expect(std::fabs(b[0].w - 2.0f * b[1].w) <= 2.0f, "wide: column widths follow the weights (2 : 1)");
  expect(hw == std::max(b[3].y1(), b[2].y1()), "wide: the height used is the tallest column's");

  const float hn = place(parts, Size::Narrow, 640, 8, b);
  bool stacked = true;
  for (size_t i = 0; i < b.size(); ++i) {
    stacked = stacked && b[i].x == 0 && b[i].w == 640.0f;
    if (i) stacked = stacked && b[i].y == b[i - 1].y1() + 8;
  }
  expect(stacked, "narrow: every part full width, stacked in the order given, 8 px apart");
  expect(hn == b.back().y1(), "narrow: the height used ends at the last part");
  place(parts, Size::Narrow, 420, 8, b);
  expect(b[0].w == 600.0f, "under 600 px the narrow layout keeps 600 px (the editor zoom scales it down)");
  std::vector<Box> none;
  expect(place({}, Size::Wide, 880, 8, none) == 0.0f && none.empty(), "no parts: nothing placed");
  return finish();
}
