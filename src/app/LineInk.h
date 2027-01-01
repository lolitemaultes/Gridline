#pragma once
// Gridline - the overlap crawl's line check (K-539): a drawn line whose pixels run over the letters of a word. A curve's box
// says nothing (it encloses the words beside it), so its triangles are looked at, with their real thickness, against the
// letters' own pixels (the font atlas): the space over a small letter or under the line is no letter.
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "AlignCheck.h"

namespace gl::lineink {
enum Group { kCurve = 0, kGrid = 1, kFrame = 2 };  // a curve, wave or handle; a grid or zero line of a display; a frame or divider
struct Hit {
  Group group = kCurve;
  align::Box line;  // in the draw list's own space
  int pixels = 0;   // letter pixels the line covers
  float alpha = 0;  // the line's strongest opacity there, as seen
  bool after = false;  // drawn over the word (else under it)
};
// The lines through the run `t` (AlignCheck.h Text: its list and vertex range), at most one per group: the piece with the
// most pixels, and the pixels of all. `displays`: the graph boxes, where a level or upright line is a grid line. A line under a plate drawn before the word
// counts for what the plate lets through; a hint's caret and the glow round a handle are no lines.
std::vector<Hit> through(const align::Text& t, const std::vector<align::Box>& displays);
// How much of the word (per cent of its letter pixels, 0 = none) lies under fills or pictures drawn after it: letters that
// cannot be read, with no line near. A pill or a ground under its own number is drawn before the number and hides nothing.
int hidden(const align::Text& t);
// What the crawl makes of a word under or beside a fill: letters hidden are a finding with or without a line; a box that only
// touches the word's box is one when a line, a cut or an overlap of the same word agrees, else a row to look at.
enum class Covered { No, Unconfirmed, Finding };
inline Covered covered(int hiddenPercent, bool boxTouches, bool otherCheckAgrees) {
  if (hiddenPercent > 0) return Covered::Finding;
  return !boxTouches ? Covered::No : otherCheckAgrees ? Covered::Finding : Covered::Unconfirmed;
}
}  // namespace gl::lineink
