// Gridline - K-457: the plugin skins in the Light theme. A plugin's skin is
// its reference palette, written for dark faces; in Light every role of it is
// taken from the theme instead (panel, cards, fields, displays, text, lines),
// and only its lit colours carry through, deepened until they read on the
// light faces. In Dark every function here returns its input unchanged, so the
// Dark editors stay identical to the pixel.
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>
#include "PluginSkin.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "Theme.h"

namespace gl::skin {

namespace {

float sat01(ImU32 c) {
  const float r = static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFF), g = static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFF),
              b = static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFF);
  const float hi = std::max({r, g, b}), lo = std::min({r, g, b});
  return hi <= 0.0f ? 0.0f : (hi - lo) / hi;
}
float lum01(ImU32 c) {
  return (0.299f * static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFF) + 0.587f * static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFF) +
          0.114f * static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFF)) / 255.0f;
}
ImU32 opaque(ImU32 c) { return c | IM_COL32_A_MASK; }
ImU32 keepAlpha(ImU32 to, ImU32 from) { return (to & ~IM_COL32_A_MASK) | (from & IM_COL32_A_MASK); }

}  // namespace

bool lightFaces() { return !theme::pal().dark; }

namespace light {

ImU32 panel() { return theme::pal().surface900; }
ImU32 card() { return theme::pal().surface800; }
ImU32 face() { return theme::pal().surface700; }
ImU32 field() { return theme::pal().field; }
ImU32 line() { return theme::pal().line; }
ImU32 text() { return theme::pal().text; }
ImU32 textDim() { return theme::pal().textDim; }
ImU32 grid(float strength) { return theme::mix(theme::pal().field, theme::pal().text, std::clamp(strength, 0.0f, 1.0f)); }

ImU32 pick(ImU32 dark, ImU32 lightCol) { return lightFaces() ? lightCol : dark; }

ImU32 accent(ImU32 c, float minContrast) {
  if (c == 0 || !lightFaces()) return c;
  const theme::Palette& P = theme::pal();
  const ImU32 o = opaque(c);
  // Neutral value colours (the silver arcs and white handles of dark panels) take the theme's knob ink.
  if (sat01(o) < 0.16f) return keepAlpha(lum01(o) > 0.45f ? P.knobFill : o, c);
  if (theme::contrastRatio(o, P.surface800) >= minContrast) return c;  // reads already (and keeps themed() idempotent)
  // Deepen by value at the same hue with a little more saturation (mixing toward black turns orange into brown).
  const ImVec4 v = theme::vec(o);
  float h = 0, sa = 0, val = 0;
  ImGui::ColorConvertRGBtoHSV(v.x, v.y, v.z, h, sa, val);
  sa = std::min(1.0f, sa * 1.15f + 0.05f);
  auto at = [&](float vv) {
    float r = 0, g = 0, b = 0;
    ImGui::ColorConvertHSVtoRGB(h, sa, vv, r, g, b);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, 1.0f));
  };
  float lo = 0.05f, hi = val;
  ImU32 x = at(lo);
  for (int i = 0; i < 14; ++i) {  // the brightest value that still reads
    const float mid = 0.5f * (lo + hi);
    if (theme::contrastRatio(at(mid), P.surface800) >= minContrast) x = at(mid), lo = mid;
    else hi = mid;
  }
  return keepAlpha(x, c);
}

ImU32 ink(ImU32 c) {
  if (c == 0 || !lightFaces()) return c;
  const theme::Palette& P = theme::pal();
  const ImU32 o = opaque(c);
  if (sat01(o) < 0.25f) return lum01(o) < 0.45f ? c : keepAlpha(lum01(o) > 0.55f ? P.text : P.textDim, c);
  return accent(c, 4.5f);
}

ImU32 surface(ImU32 c) {
  if (c == 0 || !lightFaces()) return c;
  const theme::Palette& P = theme::pal();
  const ImU32 o = opaque(c);
  if (sat01(o) >= 0.45f && lum01(o) > 0.35f) return c;  // a lit plate (a pressed switch): keep it lit
  if (lum01(o) > 0.6f) return c;                        // light already
  // Darkest (recessed displays) -> field, mid slate -> cards, lighter slate -> raised faces.
  const float l = lum01(o);
  const ImU32 to = l < 0.13f ? P.field : l < 0.30f ? P.surface800 : P.surface700;
  return keepAlpha(to, c);
}

ImU32 role(ImU32 c) {
  if (c == 0 || !lightFaces()) return c;
  const theme::Palette& P = theme::pal();
  const ImU32 o = opaque(c);
  const float l = lum01(o), sa = sat01(o);
  const float chroma = static_cast<float>(std::max({(o >> IM_COL32_R_SHIFT) & 0xFF, (o >> IM_COL32_G_SHIFT) & 0xFF, (o >> IM_COL32_B_SHIFT) & 0xFF}) -
                                          std::min({(o >> IM_COL32_R_SHIFT) & 0xFF, (o >> IM_COL32_G_SHIFT) & 0xFF, (o >> IM_COL32_B_SHIFT) & 0xFF})) /
                       255.0f;
  if (sa < 0.16f || chroma < 0.07f) {  // neutral (a near-black slate counts): an inversion of depth (darkest -> field, light -> ink)
    if (l > 0.6f) return keepAlpha(l > 0.75f ? P.text : P.textDim, c);
    if (l > 0.45f) return keepAlpha(P.textDim, c);  // a mid grey on dark faces is dim text or a hairline, never a surface
    return keepAlpha(l < 0.13f ? P.field : l < 0.30f ? P.surface800 : P.surface700, c);
  }
  if (l < 0.32f && sa < 0.7f) return keepAlpha(theme::mix(P.surface800, accent(o), 0.12f), c);  // a dark tinted panel
  return accent(c);
}

// One glyph colour of an editor in Light (see inkPass), cached per colour for the current palette.
ImU32 textInk(ImU32 c) {
  const theme::Palette& P = theme::pal();
  static ImU32 cacheKey = 0;
  static std::unordered_map<ImU32, ImU32> cache;
  const ImU32 key = P.surface900 ^ (P.textFaint << 1) ^ (P.text << 2);
  if (key != cacheKey) cache.clear(), cacheKey = key;
  if (auto it = cache.find(c); it != cache.end()) return it->second;
  ImU32 r = c;
  const ImU32 o = opaque(c);
  const float l = lum01(o), a = static_cast<float>((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
  if (l >= 0.995f) {
    // pure white: text on a lit fill
  } else if (l >= 0.72f && sat01(o) < 0.3f) {
    // a light neutral: the dark theme's dark ink taken through role() (or a surface colour): dim ink
    r = keepAlpha(P.textDim, c);
    r = (r & ~IM_COL32_A_MASK) | (std::max<ImU32>((c >> IM_COL32_A_SHIFT) & 0xFF, 153) << IM_COL32_A_SHIFT);
  } else if (l < 0.72f) {
    // a floor on the darkest card: faint (the theme's faint role, or faded) 3.2:1, any other ink 4.5:1
    const bool faint = opaque(P.textFaint) == o || a < 0.75f;
    const float need = faint ? 3.2f : 4.5f;
    auto onCard = [&](ImU32 x) { return theme::contrastRatio(theme::mix(P.surface900, opaque(x), static_cast<float>((x >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f), P.surface900); };
    if (onCard(r) < need) {
      if (a < 0.75f) r = (r & ~IM_COL32_A_MASK) | (static_cast<ImU32>(0.75f * 255.0f + 0.5f) << IM_COL32_A_SHIFT);  // faded ink: up to 75 % first
      const bool coloured = sat01(o) >= 0.3f;
      for (int i = 0; i < 24 && onCard(r) < need; ++i)
        r = coloured ? keepAlpha(accent(opaque(r), theme::contrastRatio(opaque(r), P.surface800) + 0.25f), r) : keepAlpha(theme::mix(opaque(r), P.text, 0.1f), r);
    }
  }
  if (cache.size() < 4096) cache.emplace(c, r);
  return r;
}

namespace {
// A solid triangle of a draw list (white-pixel texels), in draw order, with its box.
struct SolidTri {
  ImVec2 a, b, c;
  float x0, y0, x1, y1;
  ImU32 col;
};
bool inside(const SolidTri& t, ImVec2 p) {
  auto side = [](ImVec2 u, ImVec2 v, ImVec2 q) { return (v.x - u.x) * (q.y - u.y) - (v.y - u.y) * (q.x - u.x); };
  const float d0 = side(t.a, t.b, p), d1 = side(t.b, t.c, p), d2 = side(t.c, t.a, p);
  return !((d0 < 0 || d1 < 0 || d2 < 0) && (d0 > 0 || d1 > 0 || d2 > 0));
}
// What lies under point p before triangle `before`: the latest solid shapes there, composited
// (a translucent tint over what is under it), over the darkest card when nothing is found.
ImU32 fillUnder(const std::vector<SolidTri>& tris, size_t before, ImVec2 p, ImU32 base) {
  ImU32 layers[4];
  int n = 0;
  for (size_t k = before; k-- > 0 && n < 4;) {
    const SolidTri& t = tris[k];
    if (p.x < t.x0 || p.x > t.x1 || p.y < t.y0 || p.y > t.y1 || !inside(t, p)) continue;
    layers[n++] = t.col;
    if (((t.col >> IM_COL32_A_SHIFT) & 0xFF) >= 235) break;
  }
  ImU32 bg = base;
  if (n > 0 && ((layers[n - 1] >> IM_COL32_A_SHIFT) & 0xFF) >= 235) bg = opaque(layers[--n]);
  while (n > 0) {
    const ImU32 l = layers[--n];
    bg = theme::mix(bg, opaque(l), static_cast<float>((l >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f);
  }
  return bg;
}
}  // namespace

// The fill a draw list ends with at point p (what a child window drawn there sits on).
ImU32 fillAt(const ImDrawList* dl, ImVec2 p, ImU32 base) {
  ImFontAtlas* atlas = ImGui::GetIO().Fonts;
  if (!dl || !atlas) return base;
  const ImVec2 white = atlas->TexUvWhitePixel;
  std::vector<SolidTri> tris;
  for (const ImDrawCmd& cmd : dl->CmdBuffer) {
    if (cmd.UserCallback) continue;
    for (unsigned i = cmd.IdxOffset; i + 2 < cmd.IdxOffset + cmd.ElemCount; i += 3) {
      const ImDrawVert& v0 = dl->VtxBuffer[static_cast<int>(cmd.VtxOffset + dl->IdxBuffer[static_cast<int>(i)])];
      const ImDrawVert& v1 = dl->VtxBuffer[static_cast<int>(cmd.VtxOffset + dl->IdxBuffer[static_cast<int>(i + 1)])];
      const ImDrawVert& v2 = dl->VtxBuffer[static_cast<int>(cmd.VtxOffset + dl->IdxBuffer[static_cast<int>(i + 2)])];
      auto w = [&](const ImDrawVert& v) { return std::fabs(v.uv.x - white.x) < 1e-6f && std::fabs(v.uv.y - white.y) < 1e-6f; };
      if (!(w(v0) && w(v1) && w(v2)) || v0.col != v1.col || v1.col != v2.col || ((v0.col >> IM_COL32_A_SHIFT) & 0xFF) < 24) continue;
      tris.push_back({v0.pos, v1.pos, v2.pos, std::min({v0.pos.x, v1.pos.x, v2.pos.x}), std::min({v0.pos.y, v1.pos.y, v2.pos.y}),
                      std::max({v0.pos.x, v1.pos.x, v2.pos.x}), std::max({v0.pos.y, v1.pos.y, v2.pos.y}), v0.col});
    }
  }
  return fillUnder(tris, tris.size(), p, base);
}

ImU32 inkOn(ImU32 ink, ImU32 bg) {
  const theme::Palette& P = theme::pal();
  const float a = static_cast<float>((ink >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
  const bool faint = a < 0.75f || opaque(ink) == opaque(P.textFaint) || opaque(ink) == opaque(textInk(P.textFaint));
  const float need = faint ? 3.2f : 4.5f;
  auto seen = [&](ImU32 x, float al) { return theme::contrastRatio(theme::mix(bg, opaque(x), al), bg); };
  // K-518 (user approved 2026-12-11): a coloured readout keeps its hue, deepened on that fill until it reads (it turned plain
  // grey, losing the link to the trace it names); the theme's ink only when no shade of its hue reads.
  if (sat01(opaque(ink)) >= 0.3f && lum01(bg) > 0.5f) {
    const ImVec4 v = theme::vec(opaque(ink));
    float h = 0, sa = 0, val = 0;
    ImGui::ColorConvertRGBtoHSV(v.x, v.y, v.z, h, sa, val);
    sa = std::min(1.0f, sa * 1.1f + 0.05f);
    auto at = [&](float vv) {
      float r = 0, g = 0, b = 0;
      ImGui::ColorConvertHSVtoRGB(h, sa, vv, r, g, b);
      return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, 1.0f));
    };
    // a readout is information, not a disabled word: its shade reads at 4.5:1, opaque, even where faded ink would do with 3.2:1
    // ... and holds 3:1 on a fill 30 % darker than the one found (a lit or pressed overlay the look-up cannot see:
    // a hue on its own tint would sink there; the theme's ink below does not)
    const float al = 1.0f, needHue = std::max(need, 4.5f);
    const ImU32 darker = theme::mix(bg, opaque(P.text), 0.3f);
    auto holds = [&](ImU32 x) { return seen(x, al) >= needHue && theme::contrastRatio(x, darker) >= 3.0f; };
    if (holds(opaque(ink))) return opaque(ink);  // reads already, at full strength
    if (holds(at(0.0f))) {
      float lo = 0.0f, hi = val;
      for (int i = 0; i < 16; ++i) {  // the brightest shade that reads
        const float mid = 0.5f * (lo + hi);
        if (holds(at(mid))) lo = mid;
        else hi = mid;
      }
      return (at(lo) & ~IM_COL32_A_MASK) | (static_cast<ImU32>(al * 255.0f + 0.5f) << IM_COL32_A_SHIFT);
    }
  }
  if (seen(ink, a) >= need) return ink;
  // the stronger of the theme's ink and white on that fill (faint text stays a little faded)
  const ImU32 dark = opaque(P.text), light = IM_COL32_WHITE;
  const ImU32 pickc = seen(dark, 1.0f) >= seen(light, 1.0f) ? dark : light;
  float al = std::max(a, faint ? 0.8f : 1.0f);
  if (seen(pickc, al) < need) al = 1.0f;
  // K-492: never short of the need either (the theme's ink can be, with a low contrast tweak)
  if (seen(pickc, al) < need) return theme::readableOn(opaque(pickc), bg, need);
  return (pickc & ~IM_COL32_A_MASK) | (static_cast<ImU32>(al * 255.0f + 0.5f) << IM_COL32_A_SHIFT);
}

void inkPass(ImDrawList* dl, int vtxFrom, ImU32 base) {
  if (!dl || !lightFaces()) return;
  if (!base) base = theme::pal().surface900;
  ImFontAtlas* atlas = ImGui::GetIO().Fonts;
  if (!atlas) return;
  const ImVec2 white = atlas->TexUvWhitePixel;
  ImVec4 lines = atlas->TexUvLines[0];
  for (const ImVec4& l : atlas->TexUvLines)
    lines = ImVec4(std::min(lines.x, l.x), std::min(lines.y, l.y), std::max(lines.z, l.z), std::max(lines.w, l.w));
  const ImTextureID fontTex = atlas->TexRef.GetTexID();
  auto isWhite = [&](const ImDrawVert& v) { return std::fabs(v.uv.x - white.x) < 1e-6f && std::fabs(v.uv.y - white.y) < 1e-6f; };
  auto isLine = [&](const ImDrawVert& v) { return v.uv.x >= lines.x && v.uv.x <= lines.z && v.uv.y >= lines.y && v.uv.y <= lines.w; };
  // Pass 1: the solid triangles in draw order (fills of every texture-less shape; an anti-aliased
  // fringe, mostly transparent, is left out), and where each glyph triangle sits among them.
  static std::vector<SolidTri> tris;
  tris.clear();
  struct Glyph {
    unsigned idx;  // first index of the triangle
    const ImDrawCmd* cmd;
    size_t order;  // solid triangles drawn before it
  };
  static std::vector<Glyph> glyphs;
  glyphs.clear();
  for (const ImDrawCmd& cmd : dl->CmdBuffer) {
    if (cmd.UserCallback || cmd.TexRef.GetTexID() != fontTex) continue;  // pictures keep their tint
    const unsigned end = cmd.IdxOffset + cmd.ElemCount;
    for (unsigned i = cmd.IdxOffset; i + 2 < end; i += 3) {
      const ImDrawVert& v0 = dl->VtxBuffer[static_cast<int>(cmd.VtxOffset + dl->IdxBuffer[static_cast<int>(i)])];
      const ImDrawVert& v1 = dl->VtxBuffer[static_cast<int>(cmd.VtxOffset + dl->IdxBuffer[static_cast<int>(i + 1)])];
      const ImDrawVert& v2 = dl->VtxBuffer[static_cast<int>(cmd.VtxOffset + dl->IdxBuffer[static_cast<int>(i + 2)])];
      if (isWhite(v0) && isWhite(v1) && isWhite(v2)) {
        if (v0.col == v1.col && v1.col == v2.col && ((v0.col >> IM_COL32_A_SHIFT) & 0xFF) >= 24)
          tris.push_back({v0.pos, v1.pos, v2.pos, std::min({v0.pos.x, v1.pos.x, v2.pos.x}), std::min({v0.pos.y, v1.pos.y, v2.pos.y}),
                          std::max({v0.pos.x, v1.pos.x, v2.pos.x}), std::max({v0.pos.y, v1.pos.y, v2.pos.y}), v0.col});
        continue;
      }
      if (isWhite(v0) || isLine(v0) || isLine(v1)) continue;
      glyphs.push_back({i, &cmd, tris.size()});
    }
  }
  // Pass 2: each glyph's ink, from its colour (textInk) and the fill under it (inkOn). Glyphs of
  // one colour on one line share their fill (one look-up a run of text).
  ImU32 lastCol = 0, lastOut = 0;
  float lastY = -1e9f, lastX = -1e9f;
  static std::vector<ImU32> outs;
  outs.assign(glyphs.size(), 0);
  for (size_t gi = 0; gi < glyphs.size(); ++gi) {  // from the colours as drawn (a quad's triangles share vertices)
    const Glyph& gl = glyphs[gi];
    const ImDrawCmd& cmd = *gl.cmd;
    const ImDrawVert* v[3];
    bool ours = false;
    for (int k = 0; k < 3; ++k) {
      const int vi = static_cast<int>(cmd.VtxOffset + dl->IdxBuffer[static_cast<int>(gl.idx + static_cast<unsigned>(k))]);
      v[k] = &dl->VtxBuffer[vi];
      ours = ours || vi >= vtxFrom;
    }
    if (!ours) continue;
    const ImU32 col = v[0]->col;
    const ImVec2 c((v[0]->pos.x + v[1]->pos.x + v[2]->pos.x) / 3.0f, (v[0]->pos.y + v[1]->pos.y + v[2]->pos.y) / 3.0f);
    if (col == lastCol && std::fabs(c.y - lastY) < 3.0f && c.x >= lastX - 2.0f && c.x - lastX < 24.0f) {
      outs[gi] = lastOut;
    } else {
      if (theme::isQuietInk(col)) {
        // K-492: an editor's own disabled colour stays a disabled colour: only made readable at 3:1 on its fill
        outs[gi] = keepAlpha(theme::readableOn(opaque(col), fillUnder(tris, gl.order, c, base), 3.0f), col);
        if (outs[gi] != col) theme::quietInk(outs[gi]);
      } else {
        outs[gi] = inkOn(textInk(col), fillUnder(tris, gl.order, c, base));
      }
      lastCol = col, lastOut = outs[gi];
    }
    lastY = c.y, lastX = c.x;
  }
  for (size_t gi = 0; gi < glyphs.size(); ++gi) {
    if (!outs[gi]) continue;
    const Glyph& gl = glyphs[gi];
    for (int k = 0; k < 3; ++k)
      dl->VtxBuffer[static_cast<int>(gl.cmd->VtxOffset + dl->IdxBuffer[static_cast<int>(gl.idx + static_cast<unsigned>(k))])].col = outs[gi];
  }
}

int inkPassBegin() { return lightFaces() ? ImGui::GetCurrentWindow()->DrawList->VtxBuffer.Size : -1; }

void inkPassEnd(int from) {
  if (from < 0 || !lightFaces()) return;
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  inkPass(w->DrawList, from);
  ImGuiContext& g = *ImGui::GetCurrentContext();
  for (ImGuiWindow* c : g.Windows) {
    if (c == w || c->LastFrameActive != g.FrameCount || !(c->Flags & ImGuiWindowFlags_ChildWindow)) continue;
    for (ImGuiWindow* p = c->ParentWindow; p; p = p->ParentWindow)
      if (p == w) {  // a child: its text sits on what its parent drew under it (unless it fills itself)
        const ImVec2 at(c->Pos.x + 4.0f, c->Pos.y + 4.0f);
        inkPass(c->DrawList, 0, fillAt(c->ParentWindow->DrawList, at, theme::pal().surface900));
        break;
      }
  }
}

}  // namespace light

Skin themed(const Skin& k) {
  if (k.themedLight || !lightFaces()) return k;
  const theme::Palette& P = theme::pal();
  Skin r = k;
  r.themedLight = true;
  r.panel = P.surface900;
  r.panelHi = theme::mix(P.surface900, P.surface800, 0.5f);
  r.panelLo = theme::mix(P.surface900, P.surface950, 0.35f);
  r.bevel = P.surface800;
  r.well = P.surface800;
  r.raised = P.surface800;
  r.labelBg = P.surface700;
  r.rail = theme::mix(P.textFaint, P.surface600, 0.12f);  // a knob rail at about 3:1 on the cards
  r.cap = P.surface600;
  r.handle = theme::mix(P.paper, P.surface700, 0.25f);
  r.pointer = P.text;
  r.text = P.text;
  r.textDim = P.textDim;
  r.lcdBg = P.field;
  r.lcdText = P.text;  // displays: a light well with dark ink
  r.graphBg = P.field;
  r.graphGrid = light::grid(0.09f);
  r.graphGridStrong = light::grid(0.18f);
  r.graphText = P.textDim;
  r.fill = light::accent(k.fill);
  r.fillPressed = light::accent(k.fillPressed ? k.fillPressed : k.fill);
  r.graphCurve = light::accent(k.graphCurve ? k.graphCurve : k.fill);
  r.select = light::accent(k.select ? k.select : k.fill);
  r.selectText = theme::mix(r.select, P.ink, 0.35f);
  r.pillBg = theme::mix(P.surface800, P.surface700, 0.5f);
  r.pillText = P.textDim;
  r.valueBg = P.field;
  r.valueText = P.text;
  r.accent2 = k.accent2 ? light::accent(k.accent2) : 0;
  return r;
}

WheelLook themed(const WheelLook& w) {
  if (!lightFaces()) return w;
  const theme::Palette& P = theme::pal();
  WheelLook r = w;
  r.rail = theme::mix(P.textFaint, P.surface600, 0.12f);  // a knob rail at about 3:1 on the cards
  r.fill = light::accent(w.fill);
  r.fillPressed = light::accent(w.fillPressed);
  r.cap = P.surface600;
  r.pointer = P.text;
  return r;
}
DigiLook themed(const DigiLook& d) {
  if (!lightFaces()) return d;
  return DigiLook{theme::pal().field, light::ink(d.text)};
}
TabLook themed(const TabLook& t) {
  if (!lightFaces()) return t;
  const theme::Palette& P = theme::pal();
  return TabLook{P.surface800, P.field, P.textDim, P.text};
}
MeterLook themed(const MeterLook& m) {
  if (!lightFaces()) return m;
  const theme::Palette& P = theme::pal();
  MeterLook r = m;
  r.bg = P.well;
  r.low = P.meterLow, r.mid = P.meterMid, r.high = P.meterHigh;
  return r;
}

}  // namespace gl::skin
