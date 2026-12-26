// K-619: the flat knob face (app/KnobFace.h) at 22, 26, 30 and 40 px, both ring kinds, from 80 % to 200 %.
#include <cstdio>
#include <string>
#include "../src/app/KnobFace.h"
#include "Check.h"

namespace {
using namespace gl::knobface;
constexpr ImU32 kRing = IM_COL32(1, 0, 0, 255), kLit = IM_COL32(2, 0, 0, 255), kCap = IM_COL32(3, 0, 0, 255), kTip = IM_COL32(4, 0, 0, 255);

// The colour of the last solid shape over a point (0: none). A shape is triangles that share their edges, and a point can
// lie right on one (the pointer's middle does): which side of an edge it is on is worked out without rounding (screen
// positions are floats, so doubles hold their differences and products whole), and an edge belongs to both its triangles.
// With floats the last digit decided, and on processors that round a product and a sum once (Apple Silicon) the point
// fell between the two.
ImU32 topAt(const ImDrawList& dl, ImVec2 p) {
  ImU32 top = 0;
  auto cross = [](ImVec2 a, ImVec2 b, ImVec2 q) {
    const double ax = static_cast<double>(a.x), ay = static_cast<double>(a.y);
    const double l = (static_cast<double>(b.x) - ax) * (static_cast<double>(q.y) - ay), r = (static_cast<double>(b.y) - ay) * (static_cast<double>(q.x) - ax);
    return l - r;
  };
  for (int i = 0; i + 2 < dl.IdxBuffer.Size; i += 3) {
    const ImDrawVert &a = dl.VtxBuffer[static_cast<int>(dl.IdxBuffer[i])], &b = dl.VtxBuffer[static_cast<int>(dl.IdxBuffer[i + 1])], &d = dl.VtxBuffer[static_cast<int>(dl.IdxBuffer[i + 2])];
    const double area = cross(a.pos, b.pos, d.pos), turn = area < 0 ? -1.0 : 1.0;
    if (std::fabs(area) < 1e-6) continue;
    const double ea = cross(b.pos, d.pos, p) * turn, eb = cross(d.pos, a.pos, p) * turn, ed = cross(a.pos, b.pos, p) * turn;
    if (ea < 0 || eb < 0 || ed < 0) continue;
    const double al = (ea * (a.col >> 24) + eb * (b.col >> 24) + ed * (d.col >> 24)) / std::fabs(area);
    if (al > 128.0) top = a.col | IM_COL32_A_MASK;
  }
  return top;
}
struct FakePalette {
  bool dark = true, high = false;
  ImU32 field = 0xFF000001, lineStrong = 0xFF000002, surface700 = 0xFF404040, surface800 = 0xFF202020, text = 0xFFFFFFFF, textFaint = 0xFF808080;
};
}  // namespace

int main() {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(400, 200), io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  const ImVec2 c(100, 100);
  for (const float d : {kMixer, kDense, kStandard, kLarge}) {
    const Geo g = geo(d);
    const std::string of = " (" + std::to_string(static_cast<int>(d)) + " px)";
    expect(g.radius * 2 == d, ("as wide as asked" + of).c_str());
    expect(std::fabs(g.radius - g.ring - g.cap - 1.5f) < 0.01f, ("1.5 px free between ring and cap" + of).c_str());
    expect(g.tipOut + g.pointer * 0.5f <= g.cap - 0.4f && g.tipIn > g.pointer * 0.5f, ("the pointer stays in the cap, clear of its middle" + of).c_str());
    expect(g.tipOut - g.tipIn + g.pointer >= 4.0f, ("a pointer of 4 px or more" + of).c_str());
    for (const float z : {0.8f, 1.0f, 2.0f})
      for (const bool bi : {false, true})
        for (const float v : {0.0f, 0.25f, 0.5f, 0.8f, 1.0f}) {
          ImGui::NewFrame();
          ImDrawList& dl = *ImGui::GetForegroundDrawList();
          draw(&dl, c, g, v, bi, {kRing, kLit, kCap, kTip}, z);
          char at[96];
          std::snprintf(at, sizeof at, " (%.0f px, %.0f %%, %s, value %.2f)", static_cast<double>(d), static_cast<double>(z * 100), bi ? "from the middle" : "from the start", static_cast<double>(v));
          auto pt = [&](float n, float r) {
            const float a = 3.14159265f * (0.75f + 1.5f * n);
            return ImVec2(c.x + std::cos(a) * r * z, c.y + std::sin(a) * r * z);
          };
          bool in = true, ring = true;
          for (const ImDrawVert& q : dl.VtxBuffer) in = in && std::hypot(q.pos.x - c.x, q.pos.y - c.y) <= g.radius * z + 1.05f;  // (1 px soft edge)
          const float from = bi ? 0.5f : 0.0f, lo = std::min(from, v), hi = std::max(from, v);
          for (float n = 0.01f; n < 1.0f; n += 0.02f) {
            if (std::fabs(n - lo) < 0.015f || std::fabs(n - hi) < 0.015f) continue;
            const bool lit = n > lo && n < hi;
            ring = ring && topAt(dl, pt(n, g.radius - g.ring * 0.5f)) == (lit ? kLit : kRing);
          }
          expect(in, (std::string("nothing outside its circle") + at).c_str());
          expect(ring, (std::string("the ring is lit from its start to the value, no further") + at).c_str());
          expect(topAt(dl, pt(v, (g.tipIn + g.tipOut) * 0.5f)) == kTip && topAt(dl, pt(v, -(g.tipIn + g.tipOut) * 0.5f)) == kCap, (std::string("the pointer shows the value") + at).c_str());
          // The way it points: the middle between its two sides, a quarter of a degree at a time.
          float first = 0, last = 0;
          bool any = false;
          for (float deg = -45.0f; deg <= 45.0f; deg += 0.25f)
            if (topAt(dl, pt(v + deg / 270.0f, (g.tipIn + g.tipOut) * 0.5f)) == kTip) first = any ? first : deg, last = deg, any = true;
          expect(any && std::fabs(first + last) * 0.5f <= 1.0f, (std::string("the pointer is no more than a degree off") + at).c_str());
          ImGui::EndFrame();
        }
  }
  FakePalette p;
  const ImU32 val = 0xFF0080FF;
  const Colours rest = colours(p, val), hov = colours(p, val, true), act = colours(p, val, true, true), off = colours(p, val, true, true, true);
  expect(rest.ring == p.field && rest.lit == val && rest.cap == p.surface700 && rest.pointer == p.text, "at rest: the theme's roles and the value's colour");
  expect(hov.cap != rest.cap && hov.lit == rest.lit, "pointed at: the cap alone");
  expect(act.cap == hov.cap && act.lit != rest.lit, "dragged: the lit ring too");
  expect(off.lit == p.textFaint && off.pointer == p.textFaint, "off: grey, whatever the pointer does");
  p.dark = false;
  expect(colours(p, val).ring == p.lineStrong, "Light: the unlit ring is a strong line, not a white field");
  ImGui::DestroyContext();
  return finish();
}
