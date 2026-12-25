// Gridline - K-536 tests: the inner shadow of a recessed face (InsetShadow.h) stays inside the face's rounded outline and
// keeps its bands. The draw list is read back sample by sample (a small rasteriser: each triangle inside its clip).
#include <cmath>
#include <cstdio>
#include <string>
#include "Check.h"
#include "../src/app/InsetShadow.h"
#include "../third_party/imgui/imgui_internal.h"

namespace {
// The darkness (0..1) the list lays on a point.
float darkAt(const ImDrawList& dl, ImVec2 p) {
  float acc = 0;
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
      const float al = (wa * static_cast<float>(a.col >> 24) + wb * static_cast<float>(b.col >> 24) + wd * static_cast<float>(d.col >> 24)) / 255.0f;
      acc += (1.0f - acc) * al;
    }
  }
  return acc;
}
// How far a point lies outside the rounded outline (<= 0: inside).
float outside(ImVec2 p, ImVec2 p0, ImVec2 p1, float r) {
  const float cx = std::max(p0.x + r, std::min(p.x, p1.x - r)), cy = std::max(p0.y + r, std::min(p.y, p1.y - r));
  return std::hypot(p.x - cx, p.y - cy) - r;
}
// The frame a recessed face had before: strokes of ImGui's own rectangle, cut by the face's square box. Its straight parts
// are the reference (only the corners were wrong).
void oldFrame(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float r, float depth, float strength) {
  dl->PushClipRect(p0, p1, true);
  dl->Flags &= ~ImDrawListFlags_AntiAliasedLinesUseTex;  // (darkAt reads vertices, not the line texture)
  const int n = std::max(2, std::min(3, static_cast<int>(depth)));
  for (int i = 0; i < n; ++i) {
    const float k = static_cast<float>(i) / static_cast<float>(n), a = strength * 0.5f * (1.0f - k) * (1.0f - k), o = depth * k;
    dl->AddRect(ImVec2(p0.x - 0.5f + o * 0.35f, p0.y + 0.5f + o), ImVec2(p1.x + 0.5f - o * 0.35f, p1.y + depth * 2.0f), IM_COL32(0, 0, 0, static_cast<int>(a * 255)), r, 0,
                1.0f + depth / static_cast<float>(n));
  }
  dl->PopClipRect();
}
}  // namespace

int main() {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(400, 200), io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  const ImVec2 p0(20, 30), p1(140, 54);
  for (const float r : {2.0f, 3.0f, 5.0f})
    for (const float depth : {2.0f, 2.5f, 3.0f})
      for (const bool closed : {false, true}) {
        ImGui::NewFrame();
        ImDrawList& dl = *ImGui::GetForegroundDrawList();
        gl::look::insetShadow(&dl, p0, p1, r, depth, 0.64f, closed);
        char at[64];
        std::snprintf(at, sizeof at, " (radius %.0f, depth %.1f%s)", static_cast<double>(r), static_cast<double>(depth), closed ? ", closed" : "");
        float stub = 0;
        for (float y = p0.y - 6; y < p1.y + 8; y += 0.25f)
          for (float x = p0.x - 6; x < p1.x + 6; x += 0.25f)
            if (outside(ImVec2(x + 0.125f, y + 0.125f), p0, p1, r) > 0.13f) stub = std::max(stub, darkAt(dl, ImVec2(x + 0.125f, y + 0.125f)));
        std::printf("darkest point outside the outline: %.2f%s\n", static_cast<double>(stub), at);
        expect(stub < 0.02f, (std::string("nothing outside the rounded outline") + at).c_str());
        const float top = darkAt(dl, ImVec2(80, p0.y + 0.4f)), left = darkAt(dl, ImVec2(p0.x + 0.12f, 42)), right = darkAt(dl, ImVec2(p1.x - 0.12f, 42)),
                    mid = darkAt(dl, ImVec2(80, 42)), bottom = darkAt(dl, ImVec2(80, p1.y - 0.12f));
        expect(top > 0.25f && left > 0.12f && std::fabs(left - right) < 0.01f && mid < 0.01f, (std::string("the bands under the top edge and down the sides") + at).c_str());
        // the side band runs round the bottom corner: on the outline, 45 degrees round
        const float s = r * 0.7071f, in = 0.12f;
        const float corner = darkAt(dl, ImVec2(p0.x + r - s + in, p1.y - r + s - in));
        expect(corner > 0.5f * left, (std::string("the side band follows the bottom corner") + at).c_str());
        if (closed) expect(std::fabs(bottom - left) < 0.1f, (std::string("closed: the bottom has the sides' band") + at).c_str());
        else expect(bottom < 0.01f, (std::string("open: no band along the bottom") + at).c_str());
        // no point of a corner is darker than the darkest of its straight edges (a band laid over itself left a dark dot, K-570 e)
        float edge = 0, dot = 0;
        for (float d = 0.02f; d < 3.0f; d += 0.05f)
          edge = std::max(edge, std::max(darkAt(dl, ImVec2(p0.x + d, 42)), darkAt(dl, ImVec2(80, p0.y + d))));
        for (float y = 0.013f; y < r + 2.0f; y += 0.037f)
          for (float x = 0.017f; x < r + 2.0f; x += 0.037f)
            for (const ImVec2 q : {ImVec2(p0.x + x, p0.y + y), ImVec2(p0.x + x, p1.y - y), ImVec2(p1.x - x, p1.y - y)}) dot = std::max(dot, darkAt(dl, q));
        std::printf("darkest corner point: %.2f, edges %.2f%s\n", static_cast<double>(dot), static_cast<double>(edge), at);
        expect(dot < edge + 0.02f, (std::string("no dark dot in a corner") + at).c_str());
        ImDrawList& was = *ImGui::GetBackgroundDrawList();
        oldFrame(&was, p0, p1, r, depth, 0.64f);
        float side = 0, over = 0;
        for (float d = 0.12f; d < 3.0f; d += 0.25f) {
          side = std::max(side, std::fabs(darkAt(dl, ImVec2(p0.x + d, 42)) - darkAt(was, ImVec2(p0.x + d, 42))));
          over = std::max(over, std::fabs(darkAt(dl, ImVec2(80, p0.y + d)) - darkAt(was, ImVec2(80, p0.y + d))));
        }
        std::printf("against the old frame: sides %.2f, top %.2f%s\n", static_cast<double>(side), static_cast<double>(over), at);
        expect(side < 0.02f && over < 0.02f, (std::string("the straight sides and the top are as dark as before") + at).c_str());
        ImGui::EndFrame();
      }
  {  // a fader slot (4 px wide): the closing band would fold over itself, so its end stays open
    ImGui::NewFrame();
    ImDrawList& dl = *ImGui::GetForegroundDrawList();
    gl::look::insetShadow(&dl, ImVec2(20, 30), ImVec2(24, 90), 2.0f, 2.0f, 0.64f, true);
    float worst = 0;
    for (float y = 40; y < 88.0f; y += 0.1f) worst = std::max(worst, darkAt(dl, ImVec2(22.05f, y)));
    std::printf("down the middle of a narrow slot: %.2f\n", static_cast<double>(worst));
    expect(worst < 0.01f, "a narrow slot has no spot at its end");
    ImGui::EndFrame();
  }
  for (const float r : {2.0f, 3.0f, 5.0f}) {  // a section box: its own bottom line meets the side bands, which run straight down
    ImGui::NewFrame();
    ImDrawList& dl = *ImGui::GetForegroundDrawList();
    gl::look::insetShadow(&dl, p0, p1, r, 2.0f, 0.64f, false, true);
    ImDrawList& was = *ImGui::GetBackgroundDrawList();
    oldFrame(&was, p0, p1, r, 2.0f, 0.64f);
    float off = 0, stub = 0;
    for (float y = 42; y < p1.y; y += 0.1f)
      for (float d = 0.12f; d < 3.0f; d += 0.25f)
        for (const float x : {p0.x + d, p1.x - d}) off = std::max(off, std::fabs(darkAt(dl, ImVec2(x, y)) - darkAt(was, ImVec2(x, 42))));
    for (float y = p0.y - 6; y < p1.y + 8; y += 0.25f)
      for (float x = p0.x - 6; x < p1.x + 6; x += 0.25f) {
        const ImVec2 q(x + 0.125f, y + 0.125f);
        if (q.y > p1.y + 0.01f || (q.y < 42 ? outside(q, p0, p1, r) > 0.13f : q.x < p0.x || q.x > p1.x)) stub = std::max(stub, darkAt(dl, q));
      }
    const std::string at = " (radius " + std::to_string(static_cast<int>(r)) + ")";
    std::printf("a section box: sides off by %.2f, outside %.2f%s\n", static_cast<double>(off), static_cast<double>(stub), at.c_str());
    expect(off < 0.02f, ("to the bottom: the side bands stay as dark as before down to the last row" + at).c_str());
    expect(stub < 0.02f, ("to the bottom: nothing outside the box and its rounded top corners" + at).c_str());
    ImGui::EndFrame();
  }
  ImGui::DestroyContext();
  return finish();
}
