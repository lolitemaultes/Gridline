// Gridline - K-626: the flat kinds of ui::Knob (KnobKinds.h) on the shared flat face (KnobFace.h).
#include "KnobKinds.h"
#include <algorithm>
#include "Theme.h"
#include "icons/IconTexture.h"

namespace gl::ui {
namespace {

knobface::Colours colours(bool hov, bool act, const theme::KnobSeat& seat) {
  const auto& P = theme::pal();
  knobface::Colours k = knobface::colours(P, P.knobFill, hov, act);
  k.cap = hov || act ? theme::knobCapHot(P, seat) : theme::knobCap(P, seat);
  return k;
}

struct WholeStrokes {  // whole and half widths by the same strokes, as KnobFace.h draws its ring
  ImDrawList* dl;
  ImDrawListFlags flags;
  explicit WholeStrokes(ImDrawList* d) : dl(d), flags(d->Flags) { dl->Flags &= ~ImDrawListFlags_AntiAliasedLinesUseTex; }
  ~WholeStrokes() { dl->Flags = flags; }
};

}  // namespace

void DrawKnobKind(ImDrawList* dl, ImVec2 c, float radius, float norm, KnobKind kind, bool bipolar, bool hov, bool act, const char* icon, const theme::KnobSeat& seat) {
  const auto& P = theme::pal();
  const knobface::Geo g = knobface::geo(radius * 2);
  const knobkind::Value v = knobkind::value(norm, bipolar);
  knobface::Colours k = colours(hov, act, seat);
  if (kind == KnobKind::FlatWell && P.dark) k.ring = theme::mix(P.field, P.surface600, 0.6f);  // the list is as dark as the ring
  const ImU32 lit = k.lit;
  if (icon) k.pointer = 0;
  if (icon && !v.lit) k.lit = 0;  // (a mark shows a small turn, below)
  knobface::draw(dl, c, g, norm, bipolar, k);
  if (!icon) return;
  if (!v.lit) {
    const WholeStrokes strokes(dl);
    const float mid = g.radius - g.ring * 0.5f, turn = std::fabs(v.at - v.from), s = ImGui::GetIO().DisplayFramebufferScale.x, d = s > 0 ? s : 1.0f;
    if (bipolar && turn * g.radius * d < 0.25f) {  // in the middle: sharp
      const knobkind::Bar b = knobkind::middleMark(c.x, c.y, g.radius, g.ring, d);
      dl->AddRectFilled(ImVec2(b.x0 / d, b.y0 / d), ImVec2(b.x1 / d, b.y1 / d), lit);
    } else if (bipolar && turn <= knobkind::kMark * 0.5f / mid) {  // beside it: the same bar, turned
      const ImVec2 dir(std::cos(v.at), std::sin(v.at));
      dl->PathLineTo(ImVec2(c.x + dir.x * (g.radius - g.ring), c.y + dir.y * (g.radius - g.ring)));
      dl->PathLineTo(ImVec2(c.x + dir.x * g.radius, c.y + dir.y * g.radius));
      dl->PathStroke(lit, ImDrawFlags_None, knobkind::kMark);
    } else {
      const knobkind::Span span = knobkind::light(v, bipolar, mid);
      dl->PathArcTo(c, mid, span.a0, span.a1, 6);
      dl->PathStroke(lit, ImDrawFlags_None, g.ring);
    }
  }
  icons::drawTrue(dl, icon, c, std::floor(radius * 2 * knobkind::kIconBox), P.text);
}

ImU32 FocusedCap(const theme::Palette& p, const theme::KnobSeat& seat) {
  const ImU32 cap = theme::knobCap(p, seat), to = p.dark ? p.paper : p.ink;
  ImU32 out = p.focus;
  for (int i = 1; i <= 20 && theme::contrastRatio(out, cap) < 3.05f; ++i) out = theme::mix(p.focus, to, 0.05f * static_cast<float>(i));
  return out;
}

void DrawFocusedCap(ImDrawList* dl, ImVec2 c, float radius, float norm, const char* icon, const theme::KnobSeat& seat) {
  const auto& P = theme::pal();
  const ImU32 fill = FocusedCap(P, seat);
  const ImU32 mark = theme::contrastRatio(P.ink, fill) > theme::contrastRatio(P.paper, fill) ? P.ink : P.paper;
  knobface::draw(dl, c, knobface::geo(radius * 2), norm, false, {0, 0, fill, icon ? 0 : mark});
  if (icon) icons::drawTrue(dl, icon, c, std::floor(radius * 2 * knobkind::kIconBox), mark);
}

void DrawKnobDisc(ImDrawList* dl, ImVec2 c, float radius, bool hov, bool act, const theme::KnobSeat& seat) {
  const knobface::Geo g = knobface::geo(radius * 2);
  const knobface::Colours k = colours(hov, act, seat);
  {
    const WholeStrokes strokes(dl);
    dl->PathArcTo(c, g.radius - g.ring * 0.5f, 0.0f, 6.28318531f, 64);
    dl->PathStroke(act || hov ? theme::pal().hot : k.ring, ImDrawFlags_None, g.ring);
  }
  dl->AddCircleFilled(c, g.cap, k.cap, 48);
}

}  // namespace gl::ui
