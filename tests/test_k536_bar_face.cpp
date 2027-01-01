// Gridline - K-536 tests: how a value field shows its level (BarFace.h, theme::barLook). The user (2026-12-22, 12-23): no
// underline, no marks, clean. So: one rounded shape and nothing else, set in from the field's edge on all four sides, on
// whole device pixels; nothing at the zero point; weaker than a chosen segment; the texts read at 4.5:1 on it.
#include <cstdio>
#include <string>
#include "Check.h"
#include "../src/app/BarFace.h"
#include "../src/app/Theme.h"
#include "../third_party/imgui/imgui_internal.h"

namespace {
constexpr ImU32 kFill = IM_COL32(1, 0, 0, 255);
// The solid colour over a point (0: none): the last triangle that covers it within its clip.
ImU32 at(const ImDrawList& dl, ImVec2 p) {
  ImU32 top = 0;
  auto cross = [](ImVec2 a, ImVec2 b, ImVec2 q) { return (b.x - a.x) * (q.y - a.y) - (b.y - a.y) * (q.x - a.x); };
  for (const ImDrawCmd& c : dl.CmdBuffer) {
    if (p.x < c.ClipRect.x || p.x >= c.ClipRect.z || p.y < c.ClipRect.y || p.y >= c.ClipRect.w) continue;
    for (unsigned i = c.IdxOffset; i + 2 < c.IdxOffset + c.ElemCount; i += 3) {
      const ImDrawVert& a = dl.VtxBuffer[static_cast<int>(c.VtxOffset + dl.IdxBuffer[static_cast<int>(i)])];
      const ImDrawVert& b = dl.VtxBuffer[static_cast<int>(c.VtxOffset + dl.IdxBuffer[static_cast<int>(i + 1)])];
      const ImDrawVert& d = dl.VtxBuffer[static_cast<int>(c.VtxOffset + dl.IdxBuffer[static_cast<int>(i + 2)])];
      const float area = cross(a.pos, b.pos, d.pos);
      if (std::fabs(area) < 1e-6f) continue;
      const float wa = cross(b.pos, d.pos, p) / area, wb = cross(d.pos, a.pos, p) / area, wd = 1.0f - wa - wb;
      if (wa < 0 || wb < 0 || wd < 0) continue;
      const float al = wa * static_cast<float>(a.col >> 24) + wb * static_cast<float>(b.col >> 24) + wd * static_cast<float>(d.col >> 24);
      if (al > 128.0f) top = a.col | IM_COL32_A_MASK;
    }
  }
  return top;
}
bool inField(ImVec2 p, ImVec2 a, ImVec2 b, float r) {
  const float cx = std::max(a.x + r, std::min(p.x, b.x - r)), cy = std::max(a.y + r, std::min(p.y, b.y - r));
  return std::hypot(p.x - cx, p.y - cy) <= r + 0.75f;
}
}  // namespace

int main() {
  ImGui::CreateContext();
  ImGui::GetIO().Fonts->Build();
  ImGui::GetDrawListSharedData()->SetCircleTessellationMaxError(0.3f);  // (NewFrame sets it otherwise)
  for (const float k : {1.0f, 1.25f, 1.5f, 2.0f})
    for (const float h : {16.0f, 18.0f, 20.0f, 22.0f, 26.0f, 34.0f})
      for (const float f0 : {0.0f, 0.5f})
        for (const float f1 : {0.0f, 0.004f, 0.02f, 0.03f, 0.3f, 0.49f, 0.5f, 0.8f, 0.985f, 1.0f}) {
          const ImVec2 a(100, 50), b(100 + 120 * k, 50 + std::round(h * k));
          const float r = 3.0f * k, in = std::round(2.0f * k);
          ImDrawList dl(ImGui::GetDrawListSharedData());
          dl._ResetForNewFrame();
          dl.PushClipRect(ImVec2(0, 0), ImVec2(1000, 1000));
          dl.PushTexture(ImGui::GetIO().Fonts->TexRef);
          gl::barface::draw(&dl, a, b, r, f0, f1, k, kFill);
          const std::string n = "scale " + std::to_string(k) + " height " + std::to_string(h) + " " + std::to_string(f0) + " to " + std::to_string(f1);
          const gl::barface::Geo g = gl::barface::geo(a, b, r, f0, f1, k);
          const float x0 = a.x + in, x1 = std::round(b.x) - in, v = std::round(x0 + (x1 - x0) * f1), z = std::round(x0 + (x1 - x0) * f0);
          int out = 0, inside = 0, holes = 0, other = 0;
          for (float y = a.y - 2.5f; y < b.y + 3; y += 1)
            for (float x = a.x - 2.5f; x < b.x + 3; x += 1) {
              const ImU32 c = at(dl, ImVec2(x, y));
              if (c && c != kFill) ++other;
              if (c && !inField(ImVec2(x, y), ImVec2(x0, a.y + in), ImVec2(x1, b.y - in), std::max(r - in, 2.0f * k))) ++out;
              if (c && (x < std::min(v, z) || x > std::max(v, z))) ++out;  // no longer than the value
              inside += c != 0;
              // solid between its corners: one shape, not pieces
              if (!c && y > g.y0 && y < g.y1 && x > g.lo + g.r && x < g.hi - g.r) ++holes;
            }
          expect(out == 0, (n + ": nothing outside the shape's place, 2 px inside the field's edge on every side").c_str());
          expect(other == 0, (n + ": no second colour").c_str());
          expect(holes == 0, (n + ": one solid shape").c_str());
          if (std::fabs(v - z) < 2.0f * k - 0.01f) {
            expect(dl.VtxBuffer.Size == 0, (n + ": a value at its zero point, or a hair from it, draws nothing").c_str());
            continue;
          }
          expect(inside > 0, (n + ": the level shows").c_str());
          int shapes = 0;  // (one closed fill: every vertex belongs to one AddRectFilled)
          for (const ImDrawCmd& c : dl.CmdBuffer) shapes += c.ElemCount > 0;
          expect(shapes == 1, (n + ": one shape").c_str());
          expect(g.y1 - g.y0 == std::round(b.y) - a.y - 2 * in, (n + ": as tall as the field less its inset").c_str());
          if (v - z > 2 * g.r + 1 || z - v > 2 * g.r + 1) {  // both ends rounded alike
            const float yc = g.y0 + 0.3f, e = 0.3f;
            expect(!at(dl, ImVec2(g.lo + e, yc)) && !at(dl, ImVec2(g.hi - e, yc)), (n + ": both ends are rounded").c_str());
          }
        }
  // (the check itself: the old mark is found)
  {
    ImDrawList dl(ImGui::GetDrawListSharedData());
    dl._ResetForNewFrame();
    dl.PushClipRect(ImVec2(0, 0), ImVec2(1000, 1000));
    dl.PushTexture(ImGui::GetIO().Fonts->TexRef);
    dl.AddRectFilled(ImVec2(130, 50), ImVec2(132, 53), kFill);
    expect(at(dl, ImVec2(131, 50.5f)) == kFill && !inField(ImVec2(131, 50.5f), ImVec2(102, 52), ImVec2(218, 70), 2.0f), "a mark at the field's edge is seen by this check");
  }
  // The colours, in every theme, for every accent the editors use and their hover and drag.
  using namespace gl;
  for (int th = 0; th < 3; ++th) {
    theme::apply(th != 1);
    theme::setHighContrast(th == 2);
    const auto& p = theme::pal();
    for (const ImU32 acc : {ImU32(0), IM_COL32(0xF0, 0xA4, 0x3A, 255), IM_COL32(0xA3, 0xDC, 0x3F, 255), IM_COL32(0x62, 0xB4, 0xE6, 255), IM_COL32(0xE0, 0x6B, 0xF0, 255), IM_COL32(0xFF, 0x4F, 0xA8, 255), IM_COL32(0x4F, 0xC0, 0xB0, 255)})
      for (const ImU32 ground : {p.field, p.surface950, theme::mix(p.field, p.surface700, 0.28f)})
        for (int st = 0; st < 4; ++st) {
          const theme::BarLook l = theme::barLook(p, ground, acc, st == 1, st == 2, st == 3);
          const float al = static_cast<float>(l.fill >> 24) / 255.0f;
          const ImU32 on = theme::mix(ground, l.fill | IM_COL32_A_MASK, al) | IM_COL32_A_MASK;
          const std::string n = "theme " + std::to_string(th) + " state " + std::to_string(st);
          for (const ImU32 ink : {l.name, l.value}) expect(theme::contrastRatio(ink, ground) >= 4.5f && theme::contrastRatio(ink, on) >= 4.5f, (n + ": the text reads at 4.5:1").c_str());
          if (!p.high && !p.dark) {
            // Light: weaker than the lit cell of its colour, not grey, and one hue at rest, under the pointer and in a drag
            const auto hue = [](ImU32 c, float& sat) {
              float h, v;
              const ImVec4 f = ImGui::ColorConvertU32ToFloat4(c);
              ImGui::ColorConvertRGBtoHSV(f.x, f.y, f.z, h, sat, v);
              return h * 360.0f;
            };
            const theme::BarLook lift = theme::barLook(p, theme::mix(p.field, p.surface600, 0.28f), acc, st == 1, st == 2, st == 3, p.field);
            const theme::BarLook calm = theme::barLook(p, p.field, acc, false, false, false);
            const ImU32 cell = theme::onTint(p, acc, p.paper);
            float s0, s1, s2;
            const float h0 = hue(calm.fill, s0), h1 = hue(lift.fill, s1);
            hue(cell, s2);
            const auto d = [](float a, float b) { const float x = std::fabs(a - b); return std::min(x, 360.0f - x); };
            if (st != 3) expect((lift.fill >> 24) == 255 && d(h0, h1) < 6.0f, (n + ": the same hue at rest, pointed at and dragged").c_str());
            const auto off = [](ImU32 c, ImU32 from) {  // how far the colour stands from what it lies on
              int most = 0;
              for (int b = 0; b < 24; b += 8) most = std::max(most, std::abs(static_cast<int>(c >> b & 255) - static_cast<int>(from >> b & 255)));
              return most;
            };
            expect(s0 >= 0.35f * s2 && s0 >= 0.06f, (n + ": the level keeps its colour beside a lit cell").c_str());
            expect(off(calm.fill, p.field) < off(cell, p.paper) && off(lift.fill, p.field) <= off(cell, p.paper), (n + ": the level is weaker than a lit cell").c_str());
          } else if (!p.high) {
            const float lit = p.dark ? 0.25f : 0.20f, want = lit * (st == 1 || st == 2 ? 0.8f : st == 3 ? 0.3f : 0.6f);
            expect(std::fabs(al - want) < 0.006f, (n + ": the level is weaker than a chosen segment").c_str());
          }
          const theme::BarLook plain = theme::barLook(p, ground, 0, st == 1, st == 2, st == 3);
          expect(st || l.value == theme::readableOnEach(p.text, {ground, on}, 4.6f), (n + ": the value has the normal text colour").c_str());
          expect(st || theme::contrastRatio(l.value, plain.value) < 1.6f, (n + ": the same text colour whatever the accent").c_str());
        }
  }
  return finish();
}
