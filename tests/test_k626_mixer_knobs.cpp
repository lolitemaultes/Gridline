// Gridline - K-626: the flat kinds of ui::Knob, drawn: what the ring shows at every value, with a pointer and with a
// symbol on the cap; the cap's contrast on a plain and on a selected strip in every palette; the symbols' files; and a
// Mixer strip's two columns (the real app's layout is k626_mixer_knobs_app.py).
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "../src/app/CountBadge.h"
#include "../src/app/KnobKinds.h"
#include "../src/app/MixerKnobWords.h"
#include "../src/app/MixerKnobs.h"
#include "../src/app/StripEqGraph.h"
#include "../src/app/Theme.h"
#include "../third_party/imgui/imgui.h"
#include "Check.h"

using namespace gl;
using namespace gl::ui::knobkind;
using gl::mixknob::Columns;
using gl::mixknob::columns;

namespace {
bool near(float a, float b, float e = 1e-4f) { return std::fabs(a - b) < e; }
constexpr float kTop = kFrom + kSweep * 0.5f;

// The light on the ring, from the drawn triangles: the angles and radii covered by vertices of the lit colour.
struct Light {
  int n = 0;
  float a0 = 1e9f, a1 = -1e9f, r0 = 1e9f, r1 = 0;
  bool bar = false;
};
Light draw(float norm, bool bipolar, const char* icon, float radius = 11) {
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const int from = dl->VtxBuffer.Size;
  const ImVec2 c(200, 200);
  ui::DrawKnobKind(dl, c, radius, norm, ui::KnobKind::Flat, bipolar, false, false, icon);
  Light l;
  const float inner = knobface::geo(radius * 2).cap + 0.6f;  // outside the cap: its ring only
  for (int i = from; i < dl->VtxBuffer.Size; ++i) {
    const ImDrawVert& v = dl->VtxBuffer[i];
    const float x = v.pos.x - c.x, y = v.pos.y - c.y, r = std::sqrt(x * x + y * y);
    if (v.col != theme::pal().knobFill || r < inner) continue;
    float a = std::atan2(y, x);
    while (a < kFrom - 0.4f) a += 6.28318531f;
    ++l.n, l.a0 = std::min(l.a0, a), l.a1 = std::max(l.a1, a), l.r0 = std::min(l.r0, r), l.r1 = std::max(l.r1, r);
  }
  if (l.n && l.r1 - l.r0 > 2.0f) {  // the straight bar: its soft edge lies along its sides (the arc's along the ring's)
    const float mid = (l.a0 + l.a1) * 0.5f, half = kMark * 0.5f / 9.75f;
    l.a0 = mid - half, l.a1 = mid + half, l.bar = true;
  }
  return l;
}
std::string text(const std::string& path) {
  std::ifstream f(path);
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}
}  // namespace

int main() {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(400, 400);
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  for (bool dark : {true, false}) {
    theme::apply(dark);
    ImGui::NewFrame();
    const std::string th = dark ? " Dark" : " Light";
    for (const char* icon : {static_cast<const char*>(nullptr), mixknob::kPanGlyph})
      for (bool bipolar : {true, false}) {
        float before = 0;
        for (int i = 0; i <= 400; ++i) {
          const float norm = static_cast<float>(i) / 400.0f, at = kFrom + kSweep * norm, start = bipolar ? kTop : kFrom, turn = at - start;
          const Light l = draw(norm, bipolar, icon);
          const std::string who = " (" + std::to_string(norm) + (bipolar ? ", two ways" : ", one way") + (icon ? ", symbol" : ", pointer") + th + ")";
          if (!icon && std::fabs(turn) < 0.02f) {  // at the start, or in the middle of a two-way knob: a dark ring
            before = 0;
            expect(l.n == 0, ("at its start the ring is dark" + who).c_str());
            continue;
          }
          expect(l.n > 0, ("the ring shows the value" + who).c_str());
          if (!l.n) continue;
          const float edge = turn >= 0 ? l.a1 : l.a0, other = turn >= 0 ? l.a0 : l.a1, tol = 0.17f;  // (the stroke's soft edge, half the mark)
          expect(std::fabs(edge - at) <= (bipolar || !icon || turn >= kMinLit ? tol : 0.29f), ("the light ends at the value's angle" + who).c_str());
          // (8.5 to 11 on the 22 px knob; the soft edge takes half a pixel of full colour on each side)
          if (std::fabs(turn) >= kMinLit || !icon)  // (with a pointer, a small turn too: the light grows out of the start)
            expect(std::fabs(other - start) <= tol, ("the light starts at the start or the top, on one side only" + who).c_str());
          else  // (in the middle the 2.5 px ring's bar is 3 whole pixels long at 100 %)
            expect(l.bar ? l.r0 >= (i >= 199 && i <= 201 ? 8.0f : 8.48f) && l.r0 <= 8.52f && near(l.r1, 11.0f, 0.05f) : near(l.r0, 9.0f, 0.02f) && near(l.r1, 10.5f, 0.02f), ("the mark is as wide as the ring " + std::to_string(l.r0) + " " + std::to_string(l.r1) + who).c_str()), expect(l.a1 - l.a0 >= 0.2f && l.a1 - l.a0 <= 0.36f, ("the mark is no speck and no arc" + who).c_str());
          if (i > 0 && before != 0) expect(std::fabs(edge - before) <= 0.03f || (bipolar && std::fabs(turn) < 0.006f), ("the light moves on without a jump" + who).c_str());
          before = edge;
        }
      }
    ImGui::EndFrame();
  }

  // The mark in the middle: one upright bar on whole pixels, wherever the ring's middle falls.
  for (float scale : {1.0f, 1.25f, 1.5f, 2.0f})
    for (int cx = 100; cx < 140; ++cx) {
      const Bar b = middleMark(static_cast<float>(cx), 50, 11, 2.5f, scale);
      const std::string who = " (" + std::to_string(scale) + ", " + std::to_string(cx) + ")";
      const float w = b.x1 - b.x0, mid = static_cast<float>(cx) * scale, frac = mid - std::floor(mid);
      expect(near(b.x0, std::round(b.x0)) && near(b.x1, std::round(b.x1)) && near(b.y0, std::round(b.y0)) && near(b.y1, std::round(b.y1)), ("the middle mark stands on whole pixels" + who).c_str());
      expect(std::fabs((b.x0 + b.x1) * 0.5f - mid) <= (near(frac, 0) || near(frac, 0.5f) ? 0.001f : 0.26f), ("the middle mark is centred" + who).c_str());
      expect(std::fabs(w - kMark * scale) <= 1.0f, ("the middle mark is 2 px wide" + who).c_str());
      expect(near(b.y0, std::round(39 * scale)) && near(b.y1 - b.y0, std::floor(2.5f * scale + 0.5f)), ("the middle mark is as long as the ring is wide" + who).c_str());
    }

  // The cap stands out from an unselected and a selected strip, alike, in every palette.
  for (bool high : {false, true})
    for (bool dark : {true, false})
      for (float contrast : {-1.0f, 0.0f, 1.0f}) {
        theme::Tweaks t;
        t.contrast = contrast;
        const theme::Palette p = high ? theme::makePalette(dark, t, true) : theme::makePalette(dark, t);
        const float plain = theme::contrastRatio(theme::knobCap(p, false), p.surface800), sel = theme::contrastRatio(theme::knobCap(p, true), theme::selectedStrip(p));
        const std::string who = std::string(dark ? " (Dark" : " (Light") + (high ? ", high contrast" : "") + ", contrast " + std::to_string(contrast) + ": " + std::to_string(plain) + ", " + std::to_string(sel) + ")";
        expect(plain >= theme::kKnobCapContrast - 0.005f, ("the cap stands out on a strip" + who).c_str());
        expect(sel >= theme::kKnobCapContrast - 0.005f, ("the cap stands out on a selected strip" + who).c_str());
        if (!high && contrast == 0.0f) expect(std::max(plain, sel) / std::min(plain, sel) <= 1.12f, ("alike on both" + who).c_str());
        // The same on every other face a flat knob stands on, at rest and pointed at (where its shade changes visibly).
        const ImU32 list = dark ? theme::mix(p.surface900, p.surface800, 0.35f) : p.surface900;
        const struct { const char* name; theme::KnobSeat seat; } seats[] = {
            {"a strip", {}}, {"a selected strip", true}, {"a panel", {false, p.surface900}}, {"a popup", {false, theme::popupBg(p)}},
            {"the rack", {false, list}}, {"a selected row", {true, theme::mix(list, p.paper, 0.035f)}}};
        for (const auto& on : seats) {
          const ImU32 face = theme::knobGround(p, on.seat), cap = theme::knobCap(p, on.seat), hot = theme::knobCapHot(p, on.seat);
          const float rest = theme::contrastRatio(cap, face), pointed = theme::contrastRatio(hot, face), step = theme::contrastRatio(hot, cap);
          const std::string at = std::string(" on ") + on.name + (dark ? " (Dark" : " (Light") + (high ? ", high contrast" : "") + ", contrast " + std::to_string(contrast) + ": ";
          expect(rest >= theme::kKnobCapContrast - 0.005f, ("the cap stands out" + at + std::to_string(rest) + ")").c_str());
          expect(pointed >= theme::kKnobCapContrast - 0.005f, ("pointed at, the cap stands out" + at + std::to_string(pointed) + ")").c_str());
          expect(step >= 1.04f, ("the cap answers the pointer" + at + std::to_string(step) + ")").c_str());
        }
      }

  // The value shows on the ring in every palette: the lit part against the unlit one. In High contrast light the unlit
  // part stands out from every face as well (its strong line is as black as the lit part).
  // Light's limit is not a target: its approved pair measures 2.77:1 (the user's yes, 12-22); it must not get less. In
  // Dark and High contrast dark the unlit part is darker than the panel on purpose, so only the lit part is measured.
  for (bool high : {false, true})
    for (bool dark : {true, false}) {
      const theme::Palette p = high ? theme::makePalette(dark, {}, true) : theme::makePalette(dark, theme::Tweaks{});
      const knobface::Colours k = knobface::colours(p, p.knobFill);
      const std::string who = std::string(dark ? " (Dark" : " (Light") + (high ? ", high contrast" : "") + ")";
      const float value = theme::contrastRatio(k.lit, k.ring), least = high || dark ? 3.0f : 2.65f;
      expect(value >= least, ("the lit part stands out from the unlit one" + who + ": " + std::to_string(value)).c_str());
      if (!high || dark) continue;
      const knobface::Colours purple = knobface::colours(p, IM_COL32(0xA5, 0x59, 0xB5, 255)), off = knobface::colours(p, p.knobFill, false, false, true);
      const float coloured = theme::contrastRatio(purple.lit, purple.ring), grey = theme::contrastRatio(off.lit, off.ring);
      expect(coloured >= 3.0f, ("a coloured lit part stands out as well" + who + ": " + std::to_string(coloured)).c_str());
      // (Switched off it is 2.50:1, the better of the two; the value is still read from its number or tooltip. Every knob
      // that is on keeps 3:1.)
      expect(grey >= theme::contrastRatio(off.lit, p.lineStrong), ("switched off, the ring that shows more" + who + ": " + std::to_string(grey)).c_str());
      for (ImU32 face : {p.surface950, p.surface900, p.surface800, p.surface700, p.surface600})
        expect(theme::contrastRatio(k.ring, face) >= 3.0f, ("the unlit part stands out from every face" + who + ": " + std::to_string(theme::contrastRatio(k.ring, face))).c_str());
    }

  // The count on a macro's knob: a figure at 4.5:1 on the disc, dark on Gridline's own orange, and a disc without corners.
  for (bool high : {false, true})
    for (bool dark : {true, false})
      for (float contrast : {-1.0f, 0.0f, 1.0f}) {
        theme::Tweaks t;
        t.contrast = contrast;
        const theme::Palette p = high ? theme::makePalette(dark, t, true) : theme::makePalette(dark, t);
        const ImU32 ink = ui::countBadgeInk(p);
        const float seen = theme::contrastRatio(ink, p.accent);
        const std::string who = std::string(dark ? " (Dark" : " (Light") + (high ? ", high contrast" : "") + ", contrast " + std::to_string(contrast) + "): " + std::to_string(seen);
        expect(seen >= 4.5f, ("the count reads on its disc" + who).c_str());
        if (!high) expect(theme::contrastRatio(ink, IM_COL32_WHITE) > 4.5f, ("the figure is dark on the orange" + who).c_str());
      }
  {
    ImGui::NewFrame();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const int from = dl->VtxBuffer.Size;
    ui::CountBadge(dl, ImGui::GetFont(), ImVec2(100, 100), 1);
    int rim = 0;
    float most = 0, last = 0, top = 1e9f, bottom = 0;  // (and the figure's)
    for (int i = from; i < dl->VtxBuffer.Size; ++i) {
      const ImDrawVert& v = dl->VtxBuffer[i];
      if (v.col == ui::countBadgeInk(theme::pal())) top = std::min(top, v.pos.y), bottom = std::max(bottom, v.pos.y);
      if (v.col != theme::pal().accent) continue;
      const float a = std::atan2(v.pos.y - 100, v.pos.x - 100);
      if (rim++) most = std::max(most, std::fabs(std::remainder(a - last, 6.2831853f)));
      last = a;
    }
    // (an edge's middle lies r (1 - cos(half its angle)) inside the circle: less than an eighth of a device pixel at 200 %)
    expect(rim > 8 && ui::kCountBadgeR * 2 * (1 - std::cos(most * 0.5f)) <= 0.125f, ("the disc has no visible corners: " + std::to_string(rim)).c_str());
    expect(std::fabs((top + bottom) * 0.5f - 100) <= 0.8f, ("the figure stands in the disc's middle: " + std::to_string(top) + " to " + std::to_string(bottom)).c_str());
    ImGui::EndFrame();
  }

  // Keyboard focus fills a small knob's cap: 3:1 off the cap without it, on a plain and on a selected strip.
  for (bool high : {false, true})
    for (bool dark : {true, false})
      for (bool selected : {false, true}) {
        const theme::Palette p = high ? theme::makePalette(dark, {}, true) : theme::makePalette(dark, theme::Tweaks{});
        const ImU32 fill = ui::FocusedCap(p, selected);
        const float seen = theme::contrastRatio(fill, theme::knobCap(p, selected)), mark = std::max(theme::contrastRatio(fill, p.ink), theme::contrastRatio(fill, p.paper));
        const std::string who = std::string(dark ? " (Dark" : " (Light") + (high ? ", high contrast" : "") + (selected ? ", selected" : "") + "): ";
        expect(seen >= 3.0f, ("the focus shows on the cap" + who + std::to_string(seen)).c_str());
        expect(mark >= 4.5f, ("the symbol shows on the focus" + who + std::to_string(mark)).c_str());
      }

  // K-644: the equalizer's marks stand on the drawn line, and the line where the sum of the bands is (a mark's own band
  // may be off; a narrow band's tip can fall between two of the line's points, 3 px apart), at every width, near each other, at the ends of the scale and of the gain.
  for (float w : {80.0f, 113.0f, 300.0f})
    for (float g0 : {-18.0f, 0.0f, 18.0f})
      for (float g1 : {-18.0f, 0.0f, 7.0f, 18.0f})
        for (float g2 : {-18.0f, 0.0f, 18.0f})
          for (float f1 : {20.0f, 180.0f, 1000.0f, 20000.0f})
            for (float q : {0.1f, 0.7f, 2.0f}) {
              StripEqSettings s;
              s.gain = {g0, g1, g2}, s.freq = {150.0f, f1, 1200.0f}, s.q = {q, q, q};
              const stripeq::Graph g{ImVec2(10, 20), w, 88};
              const std::vector<ImVec2> line = stripeq::curve(g, s);
              for (float hz : s.freq) {
                const float x = g.x(hz), y = stripeq::yOn(line, x), sum = s.active() ? static_cast<float>(20 * std::log10(stripEqMagnitude(s, static_cast<double>(hz), 48000.0))) : 0.0f;
                const std::string who = " (" + std::to_string(w) + ", " + std::to_string(g0) + " " + std::to_string(g1) + " " + std::to_string(g2) + ", " + std::to_string(f1) + ", " + std::to_string(hz) + ")";
                expect(x >= g.at.x - 0.01f && x <= g.at.x + g.w + 0.01f && y >= g.at.y + 3.9f && y <= g.at.y + g.h - 3.9f, ("a mark stands inside the graph" + who).c_str());
                if (q < 1) expect(std::fabs(y - g.y(static_cast<double>(sum))) <= 2.0f, ("where the bands add up to" + who + ": " + std::to_string(y - g.y(static_cast<double>(sum)))).c_str());
              }
            }

  // The symbols are icon files with their source and licence on top (AGENTS.md rule 5).
  for (const char* icon : {mixknob::kPanGlyph, mixknob::kWidthGlyph}) {
    const std::string svg = text(std::string(GL_SOURCE_DIR) + "/assets/icons/ui/" + icon + ".svg");
    expect(svg.rfind("<!-- Gridline original (GPL-3.0)", 0) == 0 && svg.find("viewBox=\"0 0 24 24\"") != std::string::npos, (std::string(icon) + " is an icon file on the 24 grid, with its licence").c_str());
  }
  expect(mixknob::widthText(-1) == "0%" && mixknob::widthText(0) == "100%" && mixknob::widthText(1) == "200%", "width reads 0% (mono) to 200%");

  // Any strip width (K-629: strips are resized freely); 54, 66 and 96 are today's sizes.
  float before = 0;
  for (int px = 54; px <= 240; ++px) {
    const float w = static_cast<float>(px);
    const std::string at = " (" + std::to_string(px) + " px)";
    const Columns c = columns(100 + w * 0.5f, w, 11);
    const float left = c.x0 - 100, right = 100 + w - c.right, gap = c.x1 - (c.x0 + 22);
    expect(std::fabs(left - right) <= 1.0f, ("the two columns stand in the strip's middle" + at).c_str());
    expect(std::min(left, right) >= 4, ("at least 4 px to the strip's edges" + at).c_str());
    expect(gap >= 2 && gap <= 8, ("2 to 8 px between the columns" + at).c_str());
    expect(px == 54 || (gap >= before && gap <= before + 1), ("the columns move apart without a jump" + at).c_str());
    expect(near(c.c0, std::round(c.c0)) && near(c.c1, std::round(c.c1)), ("the columns' centres are whole pixels" + at).c_str());
    if (px == 54 || px == 66 || px == 96) expect(near(gap, px == 54 ? 2.0f : px == 66 ? 4.0f : 8.0f) && near(left, right), ("today's sizes" + at).c_str());
    before = gap;
  }
  ImGui::DestroyContext();
  return finish();
}
