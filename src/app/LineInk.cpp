// Gridline - lines through words (LineInk.h). Reads ImGui draw lists only; no GL.
#include "LineInk.h"
#include "../core/ClampSafe.h"
#include <algorithm>
#include <cmath>
#include "../../third_party/imgui/imgui_internal.h"

namespace gl::lineink {
namespace {
float alphaOf(ImU32 c) { return static_cast<float>((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f; }
bool coloured(ImU32 c) {
  const int r = static_cast<int>((c >> IM_COL32_R_SHIFT) & 0xFF), g = static_cast<int>((c >> IM_COL32_G_SHIFT) & 0xFF), b = static_cast<int>((c >> IM_COL32_B_SHIFT) & 0xFF);
  const int hi = std::max({r, g, b}), lo = std::min({r, g, b});
  return hi >= 60 && hi - lo > hi / 3;
}
struct Shape {
  int i0 = 0, i1 = 0;  // its indices [i0, i1)
  unsigned vtx = 0;
  ImVec4 clip;
  align::Box box{1e9f, 1e9f, -1e9f, -1e9f};  // with its soft edge
  float area = 0, thick = 0, alpha = 0;
  ImU32 col = 0;
  bool line = false, frame = false, solid = false, dot = false, image = false;  // image: a picture (its own texture)
};
struct List {
  const ImDrawList* dl = nullptr;
  int frame = -1, size = -1;
  std::vector<Shape> shapes;
  std::vector<int> drawAt;
};

const List& shapesOf(const ImDrawList* dl) {
  static List c;
  const int now = ImGui::GetFrameCount();
  if (c.dl == dl && c.frame == now && c.size == dl->VtxBuffer.Size) return c;
  c.dl = dl, c.frame = now, c.size = dl->VtxBuffer.Size;
  c.shapes.clear();
  c.drawAt.assign(static_cast<size_t>(dl->VtxBuffer.Size), -1);
  if (!dl->_Data) return c;
  const ImVec2 white = dl->_Data->TexUvWhitePixel;
  const ImVec4* tl = dl->_Data->TexUvLines;
  const ImVec4 l0 = tl ? tl[0] : ImVec4(), l1 = tl ? tl[IM_DRAWLIST_TEX_LINES_WIDTH_MAX] : ImVec4();
  const float u0 = std::min(l0.x, l1.x), u1 = std::max(l0.z, l1.z), v0 = std::min(l0.y, l1.y), v1 = std::max(l0.w, l1.w);
  auto lineUv = [&](const ImVec2& uv) { return tl && uv.x >= u0 && uv.x <= u1 && uv.y >= v0 && uv.y <= v1; };
  const ImDrawVert* V = dl->VtxBuffer.Data;
  for (const ImDrawCmd& cmd : dl->CmdBuffer) {
    if (cmd.ElemCount == 0 || cmd.UserCallback) continue;
    const bool picture = !cmd.TexRef._TexData && cmd.TexRef.GetTexID() != ImTextureID_Invalid;  // (the font's atlas is ImGui's own)
    Shape cur;
    bool open = false, plain = true;
    unsigned hi = 0;
    auto close = [&](int end) {
      cur.i1 = end;
      const float bw = cur.box.w(), bh = cur.box.h();
      if (open && plain && cur.alpha > 0 && bw > 0 && bh > 0) {
        const bool sparse = cur.area < 0.5f * bw * bh;
        cur.line = cur.thick <= 8.0f && (sparse || std::min(bw, bh) <= 6.0f || std::max(bw, bh) <= 12.0f);
        cur.solid = cur.area >= 0.5f * bw * bh;  // a plate, see-through or not (a small round one fills this much of its box)
        cur.dot = cur.line && cur.solid && std::min(bw, bh) > 3.6f && std::max(bw, bh) <= 12.0f;
        if (cur.line && sparse && bw >= 14.0f && bh >= 14.0f) {  // a stroke whose every point lies on its box's edge: a frame
          cur.frame = true;
          bool corner[4] = {};
          for (int k = cur.i0; k < end && cur.frame; ++k) {
            const ImDrawVert& d = V[dl->IdxBuffer[k] + cur.vtx];
            const float in = std::min({d.pos.x - cur.box.x0, cur.box.x1 - d.pos.x, d.pos.y - cur.box.y0, cur.box.y1 - d.pos.y});
            if (in > 6.0f) cur.frame = false;
            for (int q = 0; q < 4; ++q)
              if (std::hypot(d.pos.x - (q & 1 ? cur.box.x1 : cur.box.x0), d.pos.y - (q & 2 ? cur.box.y1 : cur.box.y0)) < 8.0f) corner[q] = true;
          }
          for (bool c4 : corner) cur.frame = cur.frame && c4;  // (a slanted stroke reaches two)
        }
        c.shapes.push_back(cur);
      } else if (open && !plain && picture && cur.alpha > 0 && bw > 0 && bh > 0) {
        cur.image = true;
        c.shapes.push_back(cur);
      }
      open = false, plain = true;
    };
    for (unsigned k = 0; k + 2 < cmd.ElemCount; k += 3) {
      const int at = static_cast<int>(cmd.IdxOffset + k);
      unsigned id[3];
      for (int q = 0; q < 3; ++q) {
        id[q] = dl->IdxBuffer[at + q] + cmd.VtxOffset;
        if (c.drawAt[id[q]] < 0) c.drawAt[id[q]] = at + q;
      }
      if (!open || std::min({id[0], id[1], id[2]}) > hi) {  // a new shape starts past the last one's vertices
        close(at);
        cur = Shape{};
        cur.i0 = at, cur.vtx = cmd.VtxOffset, cur.clip = cmd.ClipRect, open = true, hi = 0;
      }
      hi = std::max({hi, id[0], id[1], id[2]});
      const ImVec2 a = V[id[0]].pos, b = V[id[1]].pos, d = V[id[2]].pos;
      const float ar = 0.5f * std::fabs((b.x - a.x) * (d.y - a.y) - (d.x - a.x) * (b.y - a.y));
      const float side = std::max({std::hypot(b.x - a.x, b.y - a.y), std::hypot(d.x - b.x, d.y - b.y), std::hypot(a.x - d.x, a.y - d.y)});
      if (side > 0) cur.thick = std::max(cur.thick, 2.0f * ar / side);
      cur.area += ar;
      for (unsigned v : id) {
        const ImDrawVert& p = V[v];
        if (!(p.uv.x == white.x && p.uv.y == white.y) && !lineUv(p.uv)) plain = false;
        const float al = alphaOf(p.col);
        if (al > cur.alpha) cur.alpha = al, cur.col = p.col;
        cur.box = align::Box{std::min(cur.box.x0, p.pos.x), std::min(cur.box.y0, p.pos.y), std::max(cur.box.x1, p.pos.x), std::max(cur.box.y1, p.pos.y)};
      }
    }
    close(static_cast<int>(cmd.IdxOffset + cmd.ElemCount));
  }
  // thin upright or level pieces side by side are the columns of one filled area (a shaded curve), not lines
  for (size_t i = 1; i < c.shapes.size(); ++i) {
    Shape &p = c.shapes[i - 1], &q = c.shapes[i];
    auto beside = [](float a0, float a1, float b0, float b1, float c0, float c1, float d0, float d1) {
      const float gap = std::max(b0 - a1, a0 - b1), both = std::min(c1, d1) - std::max(c0, d0);
      return gap < 0.6f && gap > -2.1f && both > 6.0f && both >= 0.5f * std::min(c1 - c0, d1 - d0);
    };
    const bool thinX = p.box.w() <= 6 && q.box.w() <= 6, thinY = p.box.h() <= 6 && q.box.h() <= 6;
    if ((thinX && beside(p.box.x0, p.box.x1, q.box.x0, q.box.x1, p.box.y0, p.box.y1, q.box.y0, q.box.y1)) ||
        (thinY && beside(p.box.y0, p.box.y1, q.box.y0, q.box.y1, p.box.x0, p.box.x1, q.box.x0, q.box.x1)))
      p.line = q.line = false;
  }
  return c;
}

// The atlas's opacity at a texture position.
float texAlpha(const ImTextureData* tex, float u, float v) {
  if (!tex || !tex->Pixels) return 1.0f;
  const int x = gl::clampSafe(static_cast<int>(u * static_cast<float>(tex->Width)), 0, tex->Width - 1);
  const int y = gl::clampSafe(static_cast<int>(v * static_cast<float>(tex->Height)), 0, tex->Height - 1);
  const unsigned char* p = tex->Pixels + (x + y * tex->Width) * tex->BytesPerPixel;
  return static_cast<float>(p[tex->BytesPerPixel - 1]) / 255.0f;
}
// The letters' pixels, half a pixel apart, and the box round them.
std::vector<ImVec2> letters(const ImDrawList* dl, const align::Text& t, align::Box& ink) {
  const ImTextureData* tex = ImGui::GetIO().Fonts->TexData;
  const ImDrawVert* V = dl->VtxBuffer.Data;
  ink = align::Box{1e9f, 1e9f, -1e9f, -1e9f};
  std::vector<ImVec2> px;
  for (int i = t.vBeg; i + 3 <= t.vEnd;) {
    const ImDrawVert &a = V[i], &c = V[i + 2];
    if (a.uv.x == c.uv.x || a.uv.y == c.uv.y || V[i + 1].pos.y != a.pos.y || V[i + 3].pos.x != a.pos.x) {
      ++i;
      continue;
    }
    for (float y = std::floor(a.pos.y) + 0.25f; y < c.pos.y; y += 0.5f)
      for (float x = std::floor(a.pos.x) + 0.25f; x < c.pos.x; x += 0.5f) {
        if (x < a.pos.x || y < a.pos.y) continue;
        const float u = a.uv.x + (c.uv.x - a.uv.x) * (x - a.pos.x) / (c.pos.x - a.pos.x), v = a.uv.y + (c.uv.y - a.uv.y) * (y - a.pos.y) / (c.pos.y - a.pos.y);
        if (texAlpha(tex, u, v) < 0.5f) continue;
        px.push_back(ImVec2(x, y));
        ink = align::Box{std::min(ink.x0, x), std::min(ink.y0, y), std::max(ink.x1, x), std::max(ink.y1, y)};
      }
    i += 4;
  }
  return px;
}

// The letter pixels (indices into `px`) the shape covers with at least `need` opacity.
template <class Fn>
void pixelsUnder(const ImDrawList* dl, const Shape& s, const std::vector<ImVec2>& px, const align::Box& ink, float need, float shows, Fn hit) {
  const ImTextureData* tex = ImGui::GetIO().Fonts->TexData;
  const ImDrawVert* V = dl->VtxBuffer.Data;
  if (s.box.x1 < ink.x0 || s.box.x0 > ink.x1 || s.box.y1 < ink.y0 || s.box.y0 > ink.y1) return;
  for (int k = s.i0; k + 2 < s.i1; k += 3) {
    const ImDrawVert &a = V[dl->IdxBuffer[k] + s.vtx], &b = V[dl->IdxBuffer[k + 1] + s.vtx], &c = V[dl->IdxBuffer[k + 2] + s.vtx];
    const float x0 = std::min({a.pos.x, b.pos.x, c.pos.x}), x1 = std::max({a.pos.x, b.pos.x, c.pos.x});
    const float y0 = std::min({a.pos.y, b.pos.y, c.pos.y}), y1 = std::max({a.pos.y, b.pos.y, c.pos.y});
    if (x1 < ink.x0 || x0 > ink.x1 || y1 < ink.y0 || y0 > ink.y1) continue;
    const float det = (b.pos.y - c.pos.y) * (a.pos.x - c.pos.x) + (c.pos.x - b.pos.x) * (a.pos.y - c.pos.y);
    if (std::fabs(det) < 1e-6f) continue;
    for (size_t i = 0; i < px.size(); ++i) {
      const ImVec2 p = px[i];
      if (p.x < x0 || p.x > x1 || p.y < y0 || p.y > y1 || p.x < s.clip.x || p.x > s.clip.z || p.y < s.clip.y || p.y > s.clip.w) continue;
      const float wa = ((b.pos.y - c.pos.y) * (p.x - c.pos.x) + (c.pos.x - b.pos.x) * (p.y - c.pos.y)) / det;
      const float wb = ((c.pos.y - a.pos.y) * (p.x - c.pos.x) + (a.pos.x - c.pos.x) * (p.y - c.pos.y)) / det, wc = 1.0f - wa - wb;
      if (wa < 0 || wb < 0 || wc < 0) continue;
      const float al = (wa * alphaOf(a.col) + wb * alphaOf(b.col) + wc * alphaOf(c.col)) *
                       (s.image ? 1.0f : texAlpha(tex, wa * a.uv.x + wb * b.uv.x + wc * c.uv.x, wa * a.uv.y + wb * b.uv.y + wc * c.uv.y));
      if (al * shows < need) continue;
      hit(i, al * shows);
    }
  }
}
}  // namespace

std::vector<Hit> through(const align::Text& t, const std::vector<align::Box>& displays) {
  std::vector<Hit> out;
  const ImDrawList* dl = static_cast<const ImDrawList*>(t.list);
  if (!dl || t.vBeg < 0 || t.vEnd < t.vBeg || t.vEnd >= dl->VtxBuffer.Size) return out;
  const List& L = shapesOf(dl);
  const int textAt = L.drawAt[static_cast<size_t>(t.vEnd)];
  align::Box ink;
  const std::vector<ImVec2> px = letters(dl, t, ink);
  if (px.empty()) return out;
  auto holds = [&](const align::Box& b) { return b.x0 <= ink.x0 && b.y0 <= ink.y0 && b.x1 >= ink.x1 && b.y1 >= ink.y1; };
  // The plates the word stands on: a line under one shows as much as the plate lets through.
  std::vector<const Shape*> plates;
  for (const Shape& s : L.shapes)
    if (s.solid && s.i1 <= textAt && s.alpha >= 0.1f && holds(s.box)) plates.push_back(&s);
  int best[3] = {0, 0, 0}, sum[3] = {0, 0, 0};
  Hit hit[3];
  for (const Shape& s : L.shapes) {
    if (s.image || !s.line || (s.solid && holds(s.box))) continue;
    float shows = 1.0f;
    for (const Shape* p : plates)
      if (p->i0 >= s.i1) shows *= 1.0f - p->alpha;
    const float need = s.dot ? 0.5f : 0.2f;  // (the soft glow round a handle is no line)
    if (s.alpha * shows < need) continue;
    // a text field's caret stands at the start of its hint: as tall as the line, one pixel wide
    if (s.box.w() <= 3.6f && s.box.h() <= 1.6f * t.size && s.box.cx() <= ink.x0 + 2.0f) continue;
    if (s.box.x1 < ink.x0 || s.box.x0 > ink.x1 || s.box.y1 < ink.y0 || s.box.y0 > ink.y1) continue;
    std::vector<char> seen(px.size(), 0);
    int n = 0;
    float most = 0;
    pixelsUnder(dl, s, px, ink, need, shows, [&](size_t i, float al) {
      if (!seen[i]) seen[i] = 1, ++n;
      most = std::max(most, al);
    });
    if (n == 0) continue;
    // (a dash counts as its line does; a dot of the same size is taller: a handle)
    const bool dash = std::min(s.box.w(), s.box.h()) <= 3.6f, level = s.box.h() <= 6.0f, upright = s.box.w() <= 6.0f;
    const float cx = s.box.cx(), cy = s.box.cy();
    const bool shown = std::any_of(displays.begin(), displays.end(), [&](const align::Box& d) { return cx >= d.x0 && cx <= d.x1 && cy >= d.y0 && cy <= d.y1; });
    const Group g = s.frame ? kFrame : (level != upright || (level && dash)) ? (coloured(s.col) && shown ? kCurve : shown ? kGrid : kFrame) : kCurve;
    sum[g] += n;  // (a dashed line, or a curve drawn piece by piece, is many shapes)
    if (n <= best[g]) continue;
    best[g] = n;
    hit[g] = Hit{g, s.box, 0, most, s.i0 > textAt};
  }
  for (int g = 0; g < 3; ++g)
    if (sum[g] >= 6) hit[g].pixels = std::max(1, sum[g] / 4), out.push_back(hit[g]);  // (quarter pixels: one and a half pixels of a letter)
  return out;
}

int hidden(const align::Text& t) {
  const ImDrawList* dl = static_cast<const ImDrawList*>(t.list);
  if (!dl || t.vBeg < 0 || t.vEnd < t.vBeg || t.vEnd >= dl->VtxBuffer.Size) return 0;
  const List& L = shapesOf(dl);
  const int textAt = L.drawAt[static_cast<size_t>(t.vEnd)];
  align::Box ink;
  const std::vector<ImVec2> px = letters(dl, t, ink);
  if (px.empty() || textAt < 0) return 0;
  std::vector<char> gone(px.size(), 0);  // 1: under a fill; 2: under a thin piece (a curve, a cell of a picture)
  for (const Shape& s : L.shapes) {
    if (s.i0 <= textAt || s.alpha < 0.9f) continue;
    pixelsUnder(dl, s, px, ink, 0.9f, 1.0f, [&](size_t i, float) {
      if (gone[i] != 1) gone[i] = s.line ? 2 : 1;
    });
  }
  const auto fill = std::count(gone.begin(), gone.end(), 1), thin = std::count(gone.begin(), gone.end(), 2);
  const auto all = fill + thin;
  // a line over the word is the line check's; thin pieces side by side that take half the letters hide it
  if (fill < 6 && 2 * all < static_cast<long>(px.size())) return 0;
  return static_cast<int>(std::max<long>(1, 100 * all / static_cast<long>(px.size())));
}
}  // namespace gl::lineink
