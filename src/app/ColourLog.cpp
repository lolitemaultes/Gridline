#include "ColourLog.h"
#include "ColourKeep.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "../../third_party/imgui/imgui_internal.h"

namespace gl::colourlog {

const char* path() {
  static const char* p = std::getenv("GRIDLINE_COLOUR_LOG");
  return p && *p ? p : nullptr;
}
bool allOn() {
  static const bool on = std::getenv("GRIDLINE_COLOUR_LOG_ON") != nullptr;
  return on;
}

namespace {
std::vector<Kept> gBoxes;
}  // namespace
void begin() {
  gBoxes.clear();
  gKept = path() ? &gBoxes : nullptr;
}

namespace {
struct Shape {
  const char* kind = "";
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  double area = 0, r = 0, g = 0, b = 0, a = 0;  // colour sums weighted by area and alpha; a: area times alpha
  unsigned lo = 0, hi = 0;                      // the vertices it uses: the next triangle belongs to it when it shares one
};

void write(FILE* f, const Shape& s, ImVec2 pos) {
  if (s.area < 0.5 || s.a <= 0) return;
  const auto c = [&](double v) { return static_cast<int>(std::lround(std::clamp(v / s.a, 0.0, 255.0))); };
  std::fprintf(f, "S\t%s\t%.0f\t%.0f\t%.0f\t%.0f\t%.1f\t%02X%02X%02X\t%.2f\n", s.kind, static_cast<double>(s.x0 - pos.x), static_cast<double>(s.y0 - pos.y),
               static_cast<double>(s.x1 - s.x0), static_cast<double>(s.y1 - s.y0), s.area, c(s.r), c(s.g), c(s.b), s.a / s.area);
}

std::string oneLine(std::string s) {
  std::replace_if(s.begin(), s.end(), [](char c) { return c == '\t' || c == '\n' || c == '\r'; }, ' ');
  return s;
}
}  // namespace

void page(const std::string& type, const std::string& state, ImVec2 pos, ImVec2 size, bool dark, const audit::Report& r) {
  ImGuiContext* g = ImGui::GetCurrentContext();
  ImGuiWindow* root = ImGui::FindWindowByName("##thumbgen");
  FILE* f = path() ? std::fopen(path(), "ab") : nullptr;
  if (!f || !g || !root) {
    if (f) std::fclose(f);
    return;
  }
  std::fprintf(f, "P\t%s\t%s\t%.0f\t%.0f\t%s\n", type.c_str(), oneLine(state).c_str(), static_cast<double>(size.x), static_cast<double>(size.y), dark ? "dark" : "light");
  ImFontAtlas* atlas = g->IO.Fonts;
  const ImTextureID font = atlas->TexRef.GetTexID();
  const ImVec2 white = atlas->TexUvWhitePixel;
  ImVec4 lines = atlas->TexUvLines[0];
  for (const ImVec4& l : atlas->TexUvLines)
    lines = ImVec4(std::min(lines.x, l.x), std::min(lines.y, l.y), std::max(lines.z, l.z), std::max(lines.w, l.w));
  for (const ImGuiWindow* w : g->Windows) {
    if (!w->Active || w->RootWindow != root) continue;
    const ImDrawList* dl = w->DrawList;
    for (const ImDrawCmd& cmd : dl->CmdBuffer) {
      if (cmd.UserCallback) continue;
      const bool own = cmd.TexRef.GetTexID() == font;
      Shape s;
      bool open = false;
      for (unsigned i = cmd.IdxOffset; i + 2 < cmd.IdxOffset + cmd.ElemCount; i += 3) {
        const ImDrawVert* v[3];
        unsigned lo = ~0u, hi = 0;
        for (unsigned k = 0; k < 3; ++k) {
          const unsigned at = cmd.VtxOffset + dl->IdxBuffer[static_cast<int>(i + k)];
          v[k] = &dl->VtxBuffer[static_cast<int>(at)];
          lo = std::min(lo, at), hi = std::max(hi, at);
        }
        const ImVec2 uv((v[0]->uv.x + v[1]->uv.x + v[2]->uv.x) / 3, (v[0]->uv.y + v[1]->uv.y + v[2]->uv.y) / 3);
        const char* kind = !own ? "image"
                           : std::fabs(uv.x - white.x) < 1e-5f && std::fabs(uv.y - white.y) < 1e-5f ? "solid"
                           : uv.x >= lines.x && uv.x <= lines.z && uv.y >= lines.y && uv.y <= lines.w ? "line"
                                                                                                      : "glyph";
        if (open && (kind != s.kind || lo > s.hi || hi < s.lo)) write(f, s, pos), open = false;
        if (!open) s = Shape{}, s.kind = kind, s.x0 = s.y0 = 1e9f, s.x1 = s.y1 = -1e9f, s.lo = lo, s.hi = hi, open = true;
        s.lo = std::min(s.lo, lo), s.hi = std::max(s.hi, hi);
        // The area inside the clip rectangle, estimated from the part of the triangle's box that is inside.
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (const ImDrawVert* p : v) x0 = std::min(x0, p->pos.x), y0 = std::min(y0, p->pos.y), x1 = std::max(x1, p->pos.x), y1 = std::max(y1, p->pos.y);
        const float cx0 = std::max(x0, cmd.ClipRect.x), cy0 = std::max(y0, cmd.ClipRect.y), cx1 = std::min(x1, cmd.ClipRect.z), cy1 = std::min(y1, cmd.ClipRect.w);
        if (cx1 <= cx0 || cy1 <= cy0) continue;
        const double part = static_cast<double>((cx1 - cx0) * (cy1 - cy0)) / static_cast<double>((x1 - x0) * (y1 - y0));
        const double area = part * std::fabs(static_cast<double>((v[1]->pos.x - v[0]->pos.x) * (v[2]->pos.y - v[0]->pos.y) - (v[2]->pos.x - v[0]->pos.x) * (v[1]->pos.y - v[0]->pos.y))) / 2;
        s.x0 = std::min(s.x0, cx0), s.y0 = std::min(s.y0, cy0), s.x1 = std::max(s.x1, cx1), s.y1 = std::max(s.y1, cy1);
        s.area += area;
        for (const ImDrawVert* p : v) {
          const double a = area / 3 * static_cast<double>((p->col >> IM_COL32_A_SHIFT) & 255) / 255;
          s.a += a;
          s.r += a * static_cast<double>((p->col >> IM_COL32_R_SHIFT) & 255), s.g += a * static_cast<double>((p->col >> IM_COL32_G_SHIFT) & 255);
          s.b += a * static_cast<double>((p->col >> IM_COL32_B_SHIFT) & 255);
        }
      }
      if (open) write(f, s, pos);
    }
  }
  static const char* const kinds[] = {"other", "knob", "slider", "button", "selector", "field", "pad"};
  const auto box = [&](float x0, float y0, float x1, float y1) {
    std::fprintf(f, "%.0f\t%.0f\t%.0f\t%.0f\t", static_cast<double>(x0 - pos.x), static_cast<double>(y0 - pos.y), static_cast<double>(x1 - x0), static_cast<double>(y1 - y0));
  };
  for (const align::Ctl& c : r.scene.ctls) {
    std::fprintf(f, "C\t%s\t", kinds[std::min<size_t>(c.kind, 6)]);
    box(c.r.x0, c.r.y0, c.r.x1, c.r.y1);
    std::fprintf(f, "%s\n", oneLine(c.what).c_str());
  }
  for (size_t i = 0; i < r.frames.size(); ++i) {
    std::fprintf(f, "F\t");
    box(r.frames[i].x0, r.frames[i].y0, r.frames[i].x1, r.frames[i].y1);
    std::fprintf(f, "%s\n", oneLine(r.frameWhat[i]).c_str());
  }
  for (const align::Text& t : r.scene.texts) {
    std::fprintf(f, "T\t");
    box(t.r.x0, t.r.y0, t.r.x1, t.r.y1);
    std::fprintf(f, "%s\n", oneLine(t.str).c_str());
  }
  for (const Kept& k : gBoxes) {
    std::fprintf(f, "K\t");
    box(k.p0.x, k.p0.y, k.p1.x, k.p1.y);
    std::fprintf(f, "%s\n", oneLine(k.what).c_str());
  }
  std::fclose(f);
}

}  // namespace gl::colourlog
