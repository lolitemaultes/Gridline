// Gridline - a narrow vertical piano (and, at the end, a horizontal one), shared by the packs that show one beside a pitch view (Scribe's
// keys, Autox's note lanes). Pitch runs up the screen; `yOf(v)` maps a pitch (MIDI note number, .5 is a
// row edge) to a screen y. The white keys take the full width, each reaching halfway into a black
// neighbour's row, with a seam under each; the black keys lie over them, shorter, from the outer (left)
// edge. Below a few pixels a semitone a caller draws plain rows instead (`piano` false). The callers
// draw their own gutter marks and names; the geometry below is what the tests check.
#pragma once
#include <algorithm>
#include <cmath>
#include "../../third_party/imgui/imgui.h"
#include "../core/ClampSafe.h"

namespace gl::packs::vkeys {

constexpr bool isBlack(int pc) { return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10; }
constexpr int pcOf(int m) { return ((m % 12) + 12) % 12; }
// The black keys' length, as a share of the piano's width.
constexpr float kBlackShare = 0.6f;

// A white key's span (top above bottom on screen): its own row, grown into the rows of black neighbours
// up to their middle. With `piano` false, just the row.
template <class YOf>
void whiteSpan(int m, bool piano, const YOf& yOf, float& top, float& bottom) {
  top = static_cast<float>(yOf(m + 0.5));
  bottom = static_cast<float>(yOf(m - 0.5));
  if (!piano) return;
  if (m < 127 && isBlack(pcOf(m + 1))) top = static_cast<float>(yOf(m + 1.0));
  if (m > 0 && isBlack(pcOf(m - 1))) bottom = static_cast<float>(yOf(m - 1.0));
}
// A black key's span: its row, half a pixel in at each end so neighbouring seams show.
template <class YOf>
void blackSpan(int m, const YOf& yOf, float& top, float& bottom) {
  top = static_cast<float>(yOf(m + 0.5)) + 0.5f;
  bottom = static_cast<float>(yOf(m - 0.5)) - 0.5f;
}
// The black keys' width for a piano x0..x1 (whole pixels).
inline float blackWidth(float x0, float x1) { return std::round((x1 - x0) * kBlackShare); }

// The seam between white keys: opaque, between the white and black key colours, so neighbouring white
// keys read as keys against any background (a white key on a white canvas still shows its edges).
inline ImU32 seamColour(ImU32 white, ImU32 black) {
  const ImVec4 w = ImGui::ColorConvertU32ToFloat4(white), b = ImGui::ColorConvertU32ToFloat4(black);
  const float t = 0.45f;
  return ImGui::ColorConvertFloat4ToU32(ImVec4(w.x + (b.x - w.x) * t, w.y + (b.y - w.y) * t, w.z + (b.z - w.z) * t, 1.0f));
}

// Draws keys lo..hi in x0..x1: `face(m)` gives each key's colour, `seam` the line under each white key and
// along the piano's left edge (`seamW` px), `blackRound` the black keys' outer corner rounding (px).
template <class YOf, class Face>
void draw(ImDrawList* dl, float x0, float x1, int lo, int hi, bool piano, const YOf& yOf, const Face& face, ImU32 seam, float blackRound,
          float seamW = 1.0f) {
  seamW = std::max(1.0f, std::round(seamW));
  for (int m = lo; m <= hi; ++m) {
    if (piano && isBlack(pcOf(m))) continue;
    float yt = 0, yb = 0;
    whiteSpan(m, piano, yOf, yt, yb);
    dl->AddRectFilled(ImVec2(x0, yt), ImVec2(x1, yb), face(m));
    const float sy = std::round(yb) - seamW;
    dl->AddRectFilled(ImVec2(x0, sy), ImVec2(x1, sy + seamW), seam);
  }
  dl->AddRectFilled(ImVec2(x0, static_cast<float>(yOf(hi + 0.5))), ImVec2(x0 + seamW, static_cast<float>(yOf(lo - 0.5))), seam);
  if (!piano) return;
  const float bw = blackWidth(x0, x1);
  for (int m = lo; m <= hi; ++m)
    if (isBlack(pcOf(m))) {
      float yt = 0, yb = 0;
      blackSpan(m, yOf, yt, yb);
      dl->AddRectFilled(ImVec2(x0, yt), ImVec2(x0 + bw, yb), face(m), blackRound, ImDrawFlags_RoundCornersRight);
    }
}

// ---- the horizontal piano (Autox's Needle view): pitch runs left to right, the white keys share the
// width evenly, the black keys lie over the white keys' upper part, centred on the seam between their two
// white neighbours. lo and hi must be white keys (a C at lo, a B at hi).
struct HRect {
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  bool contains(float x, float y) const { return x >= x0 && x < x1 && y >= y0 && y < y1; }
};
struct HLayout {
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  int lo = 0, hi = 0;
  float wk = 0, bw = 0, bh = 0;  // a white key's width, a black key's width and length
};
// The black keys' width (of a white key's) and length (of the piano's height).
constexpr float kHBlackWidth = 0.6f, kHBlackLength = 0.6f;
inline int whiteKeysIn(int lo, int hi) {
  int n = 0;
  for (int m = lo; m <= hi; ++m) n += isBlack(pcOf(m)) ? 0 : 1;
  return n;
}
inline HLayout hLayout(float x0, float y0, float x1, float y1, int lo, int hi) {
  HLayout L;
  L.x0 = x0, L.y0 = y0, L.x1 = x1, L.y1 = y1, L.lo = lo, L.hi = hi;
  const int n = std::max(1, whiteKeysIn(lo, hi));
  L.wk = (x1 - x0) / static_cast<float>(n);
  L.bw = L.wk * kHBlackWidth;
  L.bh = (y1 - y0) * kHBlackLength;
  return L;
}
// The white keys left of m (m's own index when m is white; for a black key, the white key after it).
inline int whiteIndex(const HLayout& L, int m) { return whiteKeysIn(L.lo, m - 1); }
// A key's face: a white key the full height, a black key its upper part.
inline HRect hKeyRect(const HLayout& L, int m) {
  HRect r;
  const float sx = L.x0 + L.wk * static_cast<float>(whiteIndex(L, m));
  if (isBlack(pcOf(m))) {
    r.x0 = sx - L.bw * 0.5f, r.x1 = sx + L.bw * 0.5f, r.y0 = L.y0, r.y1 = L.y0 + L.bh;
  } else {
    r.x0 = sx, r.x1 = sx + L.wk, r.y0 = L.y0, r.y1 = L.y1;
  }
  return r;
}
// The parts of a key a click reaches, none overlapping another key's: a black key its face; a white key its
// lower part (under the black keys) and the strip of its upper part between its black neighbours.
// Returns the count (1 or 2).
inline int hHitRects(const HLayout& L, int m, HRect out[2]) {
  const HRect f = hKeyRect(L, m);
  if (isBlack(pcOf(m))) {
    out[0] = f;
    return 1;
  }
  out[0] = f;
  out[0].y0 = L.y0 + L.bh;
  HRect up = f;
  up.y1 = L.y0 + L.bh;
  if (m - 1 >= L.lo && isBlack(pcOf(m - 1))) up.x0 = hKeyRect(L, m - 1).x1;
  if (m + 1 <= L.hi && isBlack(pcOf(m + 1))) up.x1 = hKeyRect(L, m + 1).x0;
  out[1] = up;
  return up.x1 > up.x0 ? 2 : 1;
}
// The key under a point, or -1 outside the piano.
inline int hKeyAt(const HLayout& L, float x, float y) {
  if (!(x >= L.x0 && x < L.x1 && y >= L.y0 && y < L.y1)) return -1;
  for (int m = L.lo; m <= L.hi; ++m)
    if (isBlack(pcOf(m)) && hKeyRect(L, m).contains(x, y)) return m;
  const int wi = gl::clampSafe(static_cast<int>((x - L.x0) / L.wk), 0, whiteKeysIn(L.lo, L.hi) - 1);
  for (int m = L.lo, i = 0; m <= L.hi; ++m)
    if (!isBlack(pcOf(m)) && i++ == wi) return m;
  return -1;
}

}  // namespace gl::packs::vkeys
