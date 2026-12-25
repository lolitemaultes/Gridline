// Gridline - K-542 (user 2026-12-17): the one button face, drawn the same way by every shared helper (ui::TextButton,
// pui::choiceButtons / toggleButton / segmented, the Dusk Grid and plugin-skin helpers, the pack widget headers).
// Colours come from theme::segmentLook / switchLook (Theme.h); this file only draws them and notes each face in the
// toggle draw-log (ToggleLog.h). No lit border, no coloured underline: a chosen segment and an "on" switch are the
// accent's soft tint with the label in the accent.
#pragma once
#include <algorithm>
#include <cmath>
#include "BarFace.h"
#include "../../third_party/imgui/imgui.h"
#include "PixelGrid.h"
#include "Theme.h"
#include "ToggleLog.h"

namespace gl::audit {
void track(ImVec2 p0, ImVec2 p1);  // LayoutAudit.h (K-544): the track's box for the crowding check
}

namespace gl::ui::face {

// K-628: a face with one hairline round it, both on whole device pixels: the hairline's box with the face's box inside,
// so the line is as strong in the corners as along the sides (a stroked line is blurred there).
inline void hairBox(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 fill, ImU32 edge, float r, float line = 1.0f) {
  const float s = pixelgrid::frameScale(), w = pixelgrid::whole(line, s);
  a = ImVec2(pixelgrid::edge(a.x, s), pixelgrid::edge(a.y, s)), b = ImVec2(pixelgrid::edge(b.x, s), pixelgrid::edge(b.y, s));
  if (edge && (fill & IM_COL32_A_MASK) != IM_COL32_A_MASK) {  // a see-through face: the line alone can only be stroked
    if (fill & IM_COL32_A_MASK) dl->AddRectFilled(a, b, fill, r);
    return dl->AddRect(a, b, edge, r, 0, w);
  }
  const float fringe = dl->_FringeScale;  // (one device pixel of smoothing, so the straight sides stay as strong as the corners)
  dl->_FringeScale = 1.0f / s;
  dl->AddRectFilled(a, b, edge ? edge : fill, r);
  if (edge) dl->AddRectFilled(ImVec2(a.x + w, a.y + w), ImVec2(b.x - w, b.y - w), fill, r > w ? r - w : 0.0f);
  dl->_FringeScale = fringe;
}

// A lit or lifted face inside a track: its fill, and in high contrast its ring.
inline void segmentFace(ImDrawList* dl, ImVec2 a, ImVec2 b, const theme::FaceLook& l, float r) {
  if (l.ring) hairBox(dl, a, b, l.face, l.ring, r, 2.0f);
  else if (l.face) dl->AddRectFilled(a, b, l.face, r);
}

// The track of a choice row (one of N): the dark well its segments sit in.
inline void track(ImDrawList* dl, ImVec2 a, ImVec2 b, float r) {
  audit::track(a, b);
  const auto& P = theme::pal();
  const ImU32 e = theme::trackEdge(P);
  if (!e) {
    dl->AddRectFilled(a, b, theme::trackFill(P), r);
    return;
  }
  // K-536: the hairline lies on whole device pixels and is softened over one of them. At 125 % and up it was paler on the
  // straight sides than in the curve: a dark dot in every corner.
  const float soft = dl->_FringeScale, sc = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);
  const auto grid = [sc](float v) { return std::round(v * sc) / sc; };
  a = ImVec2(grid(a.x), grid(a.y)), b = ImVec2(grid(b.x), grid(b.y));
  const float th = std::round(sc) / sc;
  dl->_FringeScale = std::min(soft, 1.0f / sc);
  dl->AddRectFilled(a, b, theme::trackFill(P), r);
  dl->PathRect(ImVec2(a.x + th * 0.5f, a.y + th * 0.5f), ImVec2(b.x - th * 0.5f, b.y - th * 0.5f), r);
  dl->PathStroke(e, th, ImDrawFlags_Closed);
  dl->_FringeScale = soft;
}

// Segment `i` of `n` across a track [a, b], inset `inset` px from the track (and `gap` between segments).
inline void segmentRect(ImVec2 a, ImVec2 b, int n, int i, float inset, ImVec2* s0, ImVec2* s1, float gap = 0.0f) {
  const float w = (b.x - a.x - inset * 2.0f - gap * static_cast<float>(n - 1)) / static_cast<float>(n);
  const float x0 = a.x + inset + (w + gap) * static_cast<float>(i);
  *s0 = ImVec2(x0, a.y + inset);
  *s1 = ImVec2(x0 + w, b.y - inset);
}

// One segment's face (inside a track): the tint when chosen, a quiet lift on hover, nothing at rest.
inline theme::FaceLook segment(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, bool on, bool hov, bool held, bool disabled, ImU32 accent,
                               const char* who) {
  const theme::FaceLook l = theme::segmentLook(theme::pal(), on, hov, held, disabled, accent);
  segmentFace(dl, a, b, l, r);
  togglelog::note(who, on && !disabled, false, false, true);
  return l;
}

// An on/off switch (or a lone choice button): the tint when on, a plain raised face when off, a neutral hairline.
inline theme::FaceLook toggle(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, bool on, bool hov, bool held, bool disabled, ImU32 accent,
                              const char* who) {
  const theme::FaceLook l = theme::switchLook(theme::pal(), on, hov, held, disabled, accent);
  segmentFace(dl, a, b, l, r);
  if (l.edge && !l.ring) dl->AddRect(a, b, l.edge, r, 0, 1.0f);
  togglelog::note(who, on && !disabled, false, false, true);
  return l;
}

// A button that stands alone on a panel (Mute, Clear, Chat): as ui::TextButton paints it, with one hairline round it and
// the layout's own corners (square in the Tracker's).
inline theme::FaceLook button(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, bool on, bool hov, bool held, bool disabled, ImU32 accent,
                              const char* who) {
  const theme::FaceLook l = theme::buttonLook(theme::pal(), on, hov, held, disabled, accent);
  if (ImGui::GetStyle().FrameRounding < r) r = ImGui::GetStyle().FrameRounding;
  if (l.ring) segmentFace(dl, a, b, l, r);
  else hairBox(dl, a, b, l.face, l.edge, r);
  togglelog::note(who, on && !disabled, false, false, true);
  return l;
}

// An icon toggle (top bar, tool strips): the tint behind a lit glyph when on, a quiet lift on hover, nothing at rest.
// `lit` is the glyph's lit colour (its role colour, as before: the lit-glyph role stays); returns the glyph colour.
inline ImU32 iconToggle(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, bool on, bool hov, bool held, ImU32 lit, ImU32 idleInk, const char* who) {
  const auto& P = theme::pal();
  ImU32 bg = 0;
  if (on) bg = theme::onTint(P, lit, held ? P.surface600 : hov ? P.surface700 : P.surface800);
  else if (held) bg = P.surface600;
  else if (hov) bg = P.surface700;
  if (bg) dl->AddRectFilled(a, b, bg, r);
  togglelog::note(who, on, false, false, true);
  return on ? lit : hov ? P.text : idleInk;
}

// K-536 (user 2026-12-22, 12-23): the level of a value field in [a, b] that can be dragged, from `f0` to `f1` (0..1; f0 is
// the zero point of a +/- value): one soft rounded shape inside the field (BarFace.h), nothing else. `look`: theme::barLook.
// Drawn after the field's ground and edge, before its text. `k`: the editor's scale (screen px per design px).
inline void level(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, float f0, float f1, const theme::BarLook& look, float k = 1.0f) {
  const float px = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);
  const barface::Geo g = barface::geo(a, b, r, f0, f1, k, px);
  if (!g.any) return;
  togglelog::noteSpan("level", g.lo, g.hi);
  barface::draw(dl, a, b, r, f0, f1, k, look.fill, px);
}

// K-536 (user 2026-12-22): the ground of a value that is only shown (no drag, no click): quiet and flat, with no edge and
// no level, so it cannot be taken for a field or a button.
inline void plate(ImDrawList* dl, ImVec2 a, ImVec2 b, float r) {
  const auto& P = theme::pal();
  dl->AddRectFilled(a, b, theme::withAlpha(P.dark ? P.ink : P.text, P.dark ? 0.16f : 0.06f), r);
}

// The same over a graph's lines: the field's own ground so the words stay readable, no edge.
inline void tag(ImDrawList* dl, ImVec2 a, ImVec2 b, float r) { dl->AddRectFilled(a, b, theme::withAlpha(theme::pal().field, 0.92f), r); }

// The keyboard's focus ring round a whole control (a pair, a track): 1.5 px in the accent, drawn just outside it, so
// the face inside keeps its own look. Callers draw it while the item has keyboard focus.
inline void focusRing(ImDrawList* dl, ImVec2 a, ImVec2 b, float r) {
  dl->AddRect(ImVec2(a.x - 2.0f, a.y - 2.0f), ImVec2(b.x + 2.0f, b.y + 2.0f), theme::pal().accent, r + 2.0f, 0, 1.5f);
  togglelog::noteFocus();
}

}  // namespace gl::ui::face
