// Gridline - K-492: the ink audit, see InkAudit.h.
#include "InkAudit.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <map>
#include <utility>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "Theme.h"

namespace gl::inkaudit {
namespace {

struct Request {
  std::string window, label;
};
std::vector<Request>& pending() {
  static std::vector<Request> r;
  return r;
}

struct Tri {
  ImVec2 p[3];
  ImVec4 c[3];
  ImVec4 clip;
};
struct Run {
  ImVec2 min{1e9f, 1e9f}, max{-1e9f, -1e9f};
  ImU32 col = 0;
  size_t behind = 0;  // solid triangles drawn before it
  float glyphH = 0;
  std::string text;  // the glyphs' characters (ASCII; others as '?'), for the report
};

// The character of a glyph quad, found by its texture coordinates among the atlas's baked glyphs.
std::map<std::pair<int, int>, char> glyphChars(const ImFontAtlas* atlas) {
  std::map<std::pair<int, int>, char> m;
  if (!atlas->Builder) return m;
  const auto& pool = atlas->Builder->BakedPool;
  for (int i = 0; i < pool.Size; ++i)
    for (const ImFontGlyph& g : pool[i].Glyphs) {
      const unsigned c = g.Codepoint;
      m[{static_cast<int>(std::lround(g.U0 * 65536.0f)), static_cast<int>(std::lround(g.V0 * 65536.0f))}] = c >= 32 && c < 127 ? static_cast<char>(c) : '?';
    }
  return m;
}

bool near(ImVec2 a, ImVec2 b) { return std::fabs(a.x - b.x) < 1e-6f && std::fabs(a.y - b.y) < 1e-6f; }
bool inRect(ImVec2 uv, const ImVec4& r) { return uv.x >= r.x - 1e-6f && uv.x <= r.z + 1e-6f && uv.y >= r.y - 1e-6f && uv.y <= r.w + 1e-6f; }

float cross(ImVec2 a, ImVec2 b, ImVec2 p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); }
// The triangle's colour at p (barycentric), or false when p lies outside it or its clip.
bool colourAt(const Tri& t, ImVec2 p, ImVec4& out) {
  if (p.x < t.clip.x || p.y < t.clip.y || p.x >= t.clip.z || p.y >= t.clip.w) return false;
  const float d = cross(t.p[0], t.p[1], t.p[2]);
  if (std::fabs(d) < 1e-6f) return false;
  const float w0 = cross(t.p[1], t.p[2], p) / d, w1 = cross(t.p[2], t.p[0], p) / d, w2 = 1.0f - w0 - w1;
  if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) return false;
  out = ImVec4(t.c[0].x * w0 + t.c[1].x * w1 + t.c[2].x * w2, t.c[0].y * w0 + t.c[1].y * w1 + t.c[2].y * w2,
               t.c[0].z * w0 + t.c[1].z * w1 + t.c[2].z * w2, t.c[0].w * w0 + t.c[1].w * w1 + t.c[2].w * w2);
  return true;
}

ImU32 toU32(const ImVec4& v) { return ImGui::ColorConvertFloat4ToU32(ImVec4(v.x, v.y, v.z, 1.0f)); }
unsigned rgbHex(ImU32 c) { return ((c & 0xFF) << 16) | (c & 0xFF00) | ((c >> 16) & 0xFF); }

void report(const ImDrawData* dd, const Request& rq) {
  const ImFontAtlas* atlas = ImGui::GetIO().Fonts;
  const ImTextureID fontTex = atlas->TexRef.GetTexID();
  const ImVec2 white = atlas->TexUvWhitePixel;
  std::vector<Tri> solid;
  std::vector<Run> runs;
  const auto chars = glyphChars(atlas);
  int lists = 0;
  for (int li = 0; li < dd->CmdListsCount; ++li) {
    const ImDrawList* dl = dd->CmdLists[li];
    if (!dl->_OwnerName || !std::strstr(dl->_OwnerName, rq.window.c_str())) continue;
    ++lists;
    Run* open = nullptr;
    unsigned glyphTri = 0;  // glyph triangles in a row (two to a glyph)
    for (const ImDrawCmd& cmd : dl->CmdBuffer) {
      if (cmd.UserCallback || cmd.ElemCount == 0) continue;
      const bool atlasTex = cmd.GetTexID() == fontTex;
      for (unsigned i = 0; i + 2 < cmd.ElemCount; i += 3) {
        Tri t;
        ImVec2 uv[3];
        for (int k = 0; k < 3; ++k) {
          const ImDrawVert& v = dl->VtxBuffer[static_cast<int>(dl->IdxBuffer[static_cast<int>(cmd.IdxOffset + i + static_cast<unsigned>(k))] + cmd.VtxOffset)];
          t.p[k] = v.pos;
          t.c[k] = ImGui::ColorConvertU32ToFloat4(v.col);
          uv[k] = v.uv;
        }
        t.clip = cmd.ClipRect;
        const bool isWhite = near(uv[0], white) && near(uv[1], white) && near(uv[2], white);
        if (isWhite) {
          solid.push_back(t);
          glyphTri = 0;
          open = nullptr;
          continue;
        }
        if (!atlasTex) continue;  // an image: neither text nor a surface
        bool line = false;
        for (const ImVec4& r : atlas->TexUvLines)
          if (inRect(uv[0], r) && inRect(uv[1], r) && inRect(uv[2], r)) line = true;
        if (line) continue;
        // a glyph triangle (half of a glyph quad)
        const ImU32 col = ImGui::ColorConvertFloat4ToU32(t.c[0]);
        if (t.c[0].w < 0.02f) continue;
        ImVec2 mn(std::min({t.p[0].x, t.p[1].x, t.p[2].x}), std::min({t.p[0].y, t.p[1].y, t.p[2].y}));
        ImVec2 mx(std::max({t.p[0].x, t.p[1].x, t.p[2].x}), std::max({t.p[0].y, t.p[1].y, t.p[2].y}));
        // clipped away entirely: not shown
        if (mx.x <= t.clip.x || mn.x >= t.clip.z || mx.y <= t.clip.y || mn.y >= t.clip.w) continue;
        const bool joins = open && open->col == col && solid.size() == open->behind && mn.x <= open->max.x + 24.0f && mn.x >= open->min.x - 2.0f &&
                           mn.y < open->max.y + 2.0f && mx.y > open->min.y - 2.0f;
        if (!joins) {
          runs.push_back(Run{});
          open = &runs.back();
          open->col = col;
          open->behind = solid.size();
        }
        open->min = ImVec2(std::min(open->min.x, mn.x), std::min(open->min.y, mn.y));
        open->max = ImVec2(std::max(open->max.x, mx.x), std::max(open->max.y, mx.y));
        open->glyphH = std::max(open->glyphH, mx.y - mn.y);
        if (glyphTri++ % 2 == 0) {  // the first triangle of a glyph quad: its top-left texture corner names the glyph
          float u0 = std::min({uv[0].x, uv[1].x, uv[2].x}), v0 = std::min({uv[0].y, uv[1].y, uv[2].y});
          const auto it = chars.find({static_cast<int>(std::lround(u0 * 65536.0f)), static_cast<int>(std::lround(v0 * 65536.0f))});
          if (open->text.size() < 40) open->text += it != chars.end() ? it->second : '?';
        }
      }
    }
  }
  const auto& P = theme::pal();
  // faint: a disabled control's words (the theme's faint colour, or the editors' own); they may stay quieter than AA
  // but read at 3:1 at least
  const unsigned faintRgb = rgbHex(P.textFaint);
  auto quiet = [&](ImU32 col) {
    if (rgbHex(col) == faintRgb) return true;
    if (theme::isQuietInk(col)) return true;
    return false;
  };
  int low = 0, faint = 0;
  float worst = 99, worstFaint = 99;
  std::string lines;
  for (const Run& r : runs) {
    const ImVec2 c((r.min.x + r.max.x) * 0.5f, (r.min.y + r.max.y) * 0.5f);
    ImVec4 bg = ImGui::ColorConvertU32ToFloat4(P.surface900);
    for (size_t i = 0; i < r.behind; ++i) {
      ImVec4 v;
      if (!colourAt(solid[i], c, v) || v.w <= 0.001f) continue;
      const float a = std::min(1.0f, v.w);
      bg = ImVec4(bg.x * (1 - a) + v.x * a, bg.y * (1 - a) + v.y * a, bg.z * (1 - a) + v.z * a, 1.0f);
    }
    const ImVec4 tc = ImGui::ColorConvertU32ToFloat4(r.col);
    const ImVec4 ink(bg.x * (1 - tc.w) + tc.x * tc.w, bg.y * (1 - tc.w) + tc.y * tc.w, bg.z * (1 - tc.w) + tc.z * tc.w, 1.0f);
    const ImU32 inkC = toU32(ink), bgC = toU32(bg);
    const float ratio = theme::contrastRatio(inkC, bgC);
    // a control ImGui draws disabled (its words at the style's disabled alpha) is quiet too
    const int disA = static_cast<int>(std::lround(ImGui::GetStyle().DisabledAlpha * 255.0f));
    const bool isFaint = quiet(r.col) || std::abs(static_cast<int>((r.col >> IM_COL32_A_SHIFT) & 0xFF) - disA) <= 1;
    const float need = isFaint || r.glyphH >= 24.0f ? 3.0f : 4.5f;
    char b[320];
    if (rq.label.rfind("list", 0) == 0) {  // (K-631) a label that starts with "list": every run with its place, for tests that read a layout
      std::snprintf(b, sizeof b, "inkaudit %s: text %.1f,%.1f %.1f,%.1f \"%s\"\n", rq.label.c_str(), static_cast<double>(r.min.x), static_cast<double>(r.min.y),
                    static_cast<double>(r.max.x), static_cast<double>(r.max.y), r.text.c_str());
      lines += b;
    }
    if (isFaint) {
      ++faint;
      worstFaint = std::min(worstFaint, ratio);
    } else {
      worst = std::min(worst, ratio);
    }
    if (ratio + 1e-3f < need) {
      ++low;
      std::snprintf(b, sizeof b, "inkaudit %s: low %.0f,%.0f %.0fx%.0f ink #%06X on #%06X ratio %.2f raw #%08X \"%s\"\n", rq.label.c_str(), static_cast<double>(r.min.x),
                    static_cast<double>(r.min.y), static_cast<double>(r.max.x - r.min.x), static_cast<double>(r.max.y - r.min.y), rgbHex(inkC), rgbHex(bgC),
                    static_cast<double>(ratio), static_cast<unsigned>(r.col), r.text.c_str());
      if (low <= 40) lines += b;
    }
  }
  std::string quietList;
  ImU32 qs[8];
  const int qn = theme::quietInks(qs, 8);
  for (int i = 0; i < qn; ++i) {
    char q[16];
    std::snprintf(q, sizeof q, " #%06X", rgbHex(qs[i]));
    quietList += q;
  }
  std::printf("%sinkaudit %s: lists %d runs %zu low %d min %.2f faint %d faintmin %.2f (faint #%06X%s)\n", lines.c_str(), rq.label.c_str(), lists, runs.size(), low,
              static_cast<double>(runs.size() > static_cast<size_t>(faint) ? worst : 0.0f), faint, static_cast<double>(faint ? worstFaint : 0.0f), faintRgb,
              quietList.c_str());
  std::fflush(stdout);
}

}  // namespace

void request(const std::string& window, const std::string& label) { pending().push_back(Request{window, label.empty() ? window : label}); }

void afterRender() {
  if (pending().empty()) return;
  const ImDrawData* dd = ImGui::GetDrawData();
  if (dd && dd->Valid)
    for (const Request& r : pending()) report(dd, r);
  pending().clear();
}

}  // namespace gl::inkaudit
