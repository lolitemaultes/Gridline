// Gridline — K-560: the Score's music signs (the music font's, or stand-in outlines). See ScoreGlyphs.h.
#include "ScoreGlyphs.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <vector>
#include "PixelGrid.h"
#include "SignFont.h"

namespace gl::scoreglyphs {

namespace {

// Fills the outline in the path. (ImGui fills an outline drawn the other way round as its hull: turned first.)
void fill(ImDrawList* dl, ImU32 col) {
  float area = 0.0f;
  const int n = dl->_Path.Size;
  for (int i = 0; i < n; ++i) {
    const ImVec2 a = dl->_Path[i], b = dl->_Path[(i + 1) % n];
    area += a.x * b.y - b.x * a.y;
  }
  if (area < 0.0f) std::reverse(dl->_Path.begin(), dl->_Path.end());
  dl->PathFillConcave(col);
}

// Draws in staff spaces from `at`.
struct Pen {
  ImDrawList* dl;
  ImVec2 at;
  float sp;
  ImU32 col;
  float flip = 1.0f;  // -1: upside down

  ImVec2 p(float x, float y) const { return ImVec2(at.x + x * sp, at.y + y * sp * flip); }
  // A closed outline: a start, then curves of three points each.
  void shape(ImVec2 from, std::initializer_list<float> c) const {
    dl->PathLineTo(p(from.x, from.y));
    const float* v = c.begin();
    for (size_t i = 0; i + 5 < c.size(); i += 6) dl->PathBezierCubicCurveTo(p(v[i], v[i + 1]), p(v[i + 2], v[i + 3]), p(v[i + 4], v[i + 5]));
    fill(dl, col);
  }
  void stroke(ImVec2 from, std::initializer_list<float> c, float w) const {
    dl->PathLineTo(p(from.x, from.y));
    const float* v = c.begin();
    for (size_t i = 0; i + 5 < c.size(); i += 6) dl->PathBezierCubicCurveTo(p(v[i], v[i + 1]), p(v[i + 2], v[i + 3]), p(v[i + 4], v[i + 5]));
    dl->PathStroke(col, 0, w * sp);
  }
  // A line that swells: curves of three points each, and the width at the start and at every curve's end.
  void swell(ImVec2 from, std::initializer_list<float> c, std::initializer_list<float> widths) const {
    constexpr int kSteps = 14, kMax = 128;
    ImVec2 at_[kMax], side[kMax];
    float half[kMax];
    int n = 0;
    ImVec2 a = from;
    const float* v = c.begin();
    const float* w = widths.begin();
    for (size_t i = 0, k = 0; i + 5 < c.size() && k + 1 < widths.size(); i += 6, ++k) {
      const ImVec2 b(v[i], v[i + 1]), d(v[i + 2], v[i + 3]), e(v[i + 4], v[i + 5]);
      for (int j = i ? 1 : 0; j <= kSteps && n < kMax; ++j) {
        const float t = static_cast<float>(j) / kSteps, u = 1.0f - t;
        at_[n] = ImVec2(u * u * u * a.x + 3 * u * u * t * b.x + 3 * u * t * t * d.x + t * t * t * e.x,
                        u * u * u * a.y + 3 * u * u * t * b.y + 3 * u * t * t * d.y + t * t * t * e.y);
        const ImVec2 dir(u * u * (b.x - a.x) + 2 * u * t * (d.x - b.x) + t * t * (e.x - d.x), u * u * (b.y - a.y) + 2 * u * t * (d.y - b.y) + t * t * (e.y - d.y));
        const float len = std::max(1e-4f, std::sqrt(dir.x * dir.x + dir.y * dir.y));
        side[n] = ImVec2(-dir.y / len, dir.x / len);
        const float s = t * t * (3.0f - 2.0f * t);
        half[n++] = (w[k] + (w[k + 1] - w[k]) * s) * 0.5f;
      }
      a = e;
    }
    for (int i = 0; i < n; ++i) dl->PathLineTo(p(at_[i].x + side[i].x * half[i], at_[i].y + side[i].y * half[i]));
    for (int i = n - 1; i >= 0; --i) dl->PathLineTo(p(at_[i].x - side[i].x * half[i], at_[i].y - side[i].y * half[i]));
    fill(dl, col);
  }
  void line(float x0, float y0, float x1, float y1, float w) const { dl->AddLine(p(x0, y0), p(x1, y1), col, w * sp); }
  void dot(float x, float y, float r) const { dl->AddCircleFilled(p(x, y), r * sp, col); }
};

void ellipse(const Pen& g, float rx, float ry, float turn, bool hole, float hx, float hy) {
  const float c = std::cos(turn), s = std::sin(turn);
  constexpr int kN = 36;
  auto at = [&](float ax, float ay, int i) {
    const float t = 6.2831853f * static_cast<float>(i) / static_cast<float>(kN);
    const float x = std::cos(t) * ax, y = std::sin(t) * ay;
    return g.p(x * c - y * s, x * s + y * c);
  };
  if (!hole) {
    for (int i = 0; i < kN; ++i) g.dl->PathLineTo(at(rx, ry, i));
    g.dl->PathFillConvex(g.col);
    return;
  }
  // A ring as one outline: around the outside, across, back around the hole.
  for (int i = 0; i <= kN; ++i) g.dl->PathLineTo(at(rx, ry, i));
  for (int i = kN; i >= 0; --i) g.dl->PathLineTo(at(hx, hy, i));
  fill(g.dl, g.col);
}

void sharp(const Pen& g) {
  g.line(-0.19f, -1.20f, -0.19f, 1.36f, 0.13f);
  g.line(0.19f, -1.36f, 0.19f, 1.20f, 0.13f);
  for (float d : {-0.45f, 0.45f}) g.line(-0.47f, d + 0.16f, 0.47f, d - 0.16f, 0.27f);
}
void flat(const Pen& g, float x) {
  g.line(x - 0.30f, -1.75f, x - 0.30f, 0.66f, 0.13f);
  g.shape({x - 0.30f, -0.18f}, {x - 0.02f, -0.62f, x + 0.50f, -0.62f, x + 0.44f, -0.14f, x + 0.40f, 0.22f, x + 0.02f, 0.42f, x - 0.30f, 0.70f,
                                x - 0.30f, 0.62f, x - 0.30f, 0.50f, x - 0.30f, 0.46f, x - 0.02f, 0.26f, x + 0.16f, 0.06f, x + 0.16f, -0.16f,
                                x + 0.16f, -0.42f, x - 0.10f, -0.32f, x - 0.30f, -0.02f});
}
void natural(const Pen& g) {
  g.line(-0.27f, -1.36f, -0.27f, 0.62f, 0.13f);
  g.line(0.27f, -0.62f, 0.27f, 1.36f, 0.13f);
  for (float d : {-0.45f, 0.45f}) g.line(-0.33f, d + 0.10f, 0.33f, d - 0.10f, 0.27f);
}

void treble(Pen g) {  // drawn from the bottom line; at: the G line, one above
  g.at.y += g.sp;
  g.swell({-0.36f, -0.66f}, {-0.78f, -1.00f, -0.56f, -1.84f, 0.12f, -1.84f, 0.76f, -1.84f, 1.02f, -1.38f, 0.98f, -0.92f,
                             0.94f, -0.36f, 0.48f, -0.06f, -0.04f, -0.06f, -0.84f, -0.06f, -1.32f, -0.66f, -1.32f, -1.36f,
                             -1.32f, -2.56f, 0.30f, -3.10f, 0.62f, -4.60f, 0.78f, -5.40f, 0.72f, -6.06f, 0.52f, -6.40f},
          {0.10f, 0.36f, 0.34f, 0.13f, 0.44f, 0.36f, 0.08f});
  g.swell({0.52f, -6.40f}, {0.10f, -6.10f, -0.06f, -5.30f, 0.02f, -4.60f, 0.14f, -3.40f, 0.34f, -1.40f, 0.52f, 0.62f,
                            0.62f, 1.62f, -0.28f, 1.90f, -0.60f, 1.36f},
          {0.08f, 0.17f, 0.15f, 0.10f});
  g.dot(-0.46f, 1.16f, 0.27f);
}
void bass(Pen g) {  // drawn from the top line; at: the F line, one below
  g.at.y -= g.sp;
  g.dot(-0.62f, 1.02f, 0.33f);
  g.shape({-0.95f, 0.95f}, {-0.92f, 0.28f, -0.40f, -0.05f, 0.10f, -0.05f, 1.35f, -0.05f, 1.42f, 2.15f, -1.05f, 3.45f,
                            0.35f, 2.35f, 0.66f, 1.75f, 0.62f, 1.0f, 0.60f, 0.42f, 0.38f, 0.13f, 0.02f, 0.13f,
                            -0.40f, 0.13f, -0.72f, 0.42f, -0.70f, 0.82f});
  g.dot(1.55f, 0.5f, 0.19f);
  g.dot(1.55f, 1.5f, 0.19f);
}

void restHooks(const Pen& g, int n) {  // the lowest hook hangs in the second space from the bottom's side
  const float up = static_cast<float>(n - 1), low = n > 1 ? 2.0f : 1.0f;
  for (int k = 0; k < n; ++k) {
    const float y = static_cast<float>(k) - std::floor(up * 0.5f);
    const float lean = -0.21f * static_cast<float>(k);
    g.dot(-0.30f + lean, y - 0.52f, 0.23f);
    g.stroke({-0.42f + lean, y - 0.40f}, {-0.08f + lean, y - 0.20f, 0.22f + lean, y - 0.31f, 0.45f + lean, y - 0.72f}, 0.13f);
  }
  const float top = -std::floor(up * 0.5f) - 0.72f, bottom = low;
  g.line(0.45f, top, 0.45f - 0.25f * (bottom - top), bottom, 0.15f);
}

}  // namespace

namespace {

constexpr const char* kFontName = "Score signs";
// The atlas in use has its own (each open Gridline plugin draws with one of its own).
ImFont* musicFont() {
  const ImVector<ImFont*>& all = ImGui::GetIO().Fonts->Fonts;
  for (int i = all.Size - 1; i >= 0; --i)
    if (all[i]->Sources.Size > 0 && std::strcmp(all[i]->Sources[0]->Name, kFontName) == 0) return all[i];
  return nullptr;
}
float gLineOfEm = 1.0f;  // the font's line height (what a size in the atlas means) in ems

// The font's line height in ems, from its own tables (hhea: ascender, descender; head: units per em); 0: not a font.
float lineOfEm(const std::vector<unsigned char>& d) {
  auto u16 = [&](size_t i) { return i + 2 <= d.size() ? d[i] * 256 + d[i + 1] : 0; };
  auto s16 = [&](size_t i) { const int v = u16(i); return v >= 32768 ? v - 65536 : v; };
  auto u32 = [&](size_t i) { return static_cast<size_t>(u16(i)) * 65536 + static_cast<size_t>(u16(i + 2)); };
  if (d.size() < 12 || (u32(0) != 0x4F54544F && u32(0) != 0x00010000)) return 0.0f;  // "OTTO" or TrueType
  size_t head = 0, hhea = 0, cmap = 0;
  for (size_t t = 0, n = static_cast<size_t>(u16(4)); t < n; ++t) {
    const size_t rec = 12 + t * 16, at = u32(rec + 8), len = u32(rec + 12);
    if (at >= d.size() || len > d.size() - at) return 0.0f;  // cut short
    if (u32(rec) == 0x68656164) head = at;
    if (u32(rec) == 0x68686561) hhea = at;
    if (u32(rec) == 0x636D6170) cmap = at;
  }
  if (!head || !hhea || !cmap || u16(head + 18) <= 0) return 0.0f;
  return static_cast<float>(s16(hhea + 4) - s16(hhea + 6)) / static_cast<float>(u16(head + 18));
}

// The sign of a code point from the font: its box's middle at at.x (or its own left side), its baseline at at.y.
bool fontSign(ImDrawList* dl, unsigned cp, ImVec2 at, float sp, ImU32 col, bool middle) {
  ImFont* f = musicFont();
  if (!f || !f->IsGlyphInFont(static_cast<ImWchar>(cp))) return false;
  const float size = 4.0f * sp * gLineOfEm;  // (SMuFL: an em is four staff spaces)
  const float dpp = pixelgrid::frameScale();
  ImFontBaked* b = f->GetFontBaked(size, dpp);  // (this font is never the current one: it does not get the screen's scale by itself)
  const ImFontGlyph* g = b ? b->FindGlyphNoFallback(static_cast<ImWchar>(cp)) : nullptr;
  if (!g) return false;
  if (!g->Visible) return true;
  const float base = std::round(b->Ascent);
  const float x = at.x + (middle ? (g->X0 - g->X1) * 0.5f : g->X0), y = at.y + (g->Y0 - base);
  const ImVec2 p(pixelgrid::edge(x, dpp), pixelgrid::edge(y, dpp));
  dl->PrimReserve(6, 4);
  dl->PrimRectUV(p, ImVec2(p.x + g->X1 - g->X0, p.y + g->Y1 - g->Y0), ImVec2(g->U0, g->V0), ImVec2(g->U1, g->V1), col);
  return true;
}

}  // namespace

bool loadFont(const std::string& path) {
  std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
  if (!in) return false;
  const std::vector<unsigned char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  const float line = lineOfEm(data);
  if (line <= 0.0f) return false;
  void* own = IM_ALLOC(data.size());  // (the atlas frees it)
  std::memcpy(own, data.data(), data.size());
  ImFontConfig cfg;
  cfg.OversampleH = cfg.OversampleV = 1;  // (every sign stands on whole pixels)
  cfg.FontLoader = signfont::loader();  // (thin strokes on whole pixels)
  std::strcpy(cfg.Name, kFontName);
  if (!ImGui::GetIO().Fonts->AddFontFromMemoryTTF(own, static_cast<int>(data.size()), 32.0f, &cfg)) return false;
  gLineOfEm = line;
  return true;
}

bool standIn() { return musicFont() == nullptr; }

unsigned codePoint(Sign s) {
  switch (s) {
    case Sign::TrebleClef: return 0xE050;
    case Sign::BassClef: return 0xE062;
    case Sign::Head: return 0xE0A4;
    case Sign::HeadHalf: return 0xE0A3;
    case Sign::HeadWhole: return 0xE0A2;
    case Sign::DoubleFlat: return 0xE264;
    case Sign::Flat: return 0xE260;
    case Sign::Natural: return 0xE261;
    case Sign::Sharp: return 0xE262;
    case Sign::DoubleSharp: return 0xE263;
    case Sign::RestWhole: return 0xE4E3;
    case Sign::RestHalf: return 0xE4E4;
    case Sign::RestQuarter: return 0xE4E5;
    case Sign::RestEighth: return 0xE4E6;
    case Sign::RestSixteenth: return 0xE4E7;
    case Sign::RestThirtySecond: return 0xE4E8;
    case Sign::MiddleClef: return 0xE05C;
    case Sign::DrumClef: return 0xE069;
    case Sign::HeadCross: return 0xE0A9;
    case Sign::HeadCrossHalf: return 0xE0A8;
    case Sign::HeadRinged: return 0xE0B3;
    case Sign::HeadRingedHalf: return 0xE0B2;
    case Sign::HeadTriangle: return 0xE0BE;
    case Sign::HeadTriangleHalf: return 0xE0BC;
    case Sign::HeadDiamond: return 0xE0DB;
    case Sign::HeadDiamondHalf: return 0xE0D9;
    case Sign::FlagUp: return 0xE240;    // (then one pair for each further flag)
    case Sign::FlagDown: return 0xE241;
  }
  return 0;
}

bool fromFont(Sign s) {
  ImFont* f = musicFont();
  return f && f->IsGlyphInFont(static_cast<ImWchar>(codePoint(s)));
}

Sign headOf(notation::Value v, notation::DrumHead shape) {
  if (shape != notation::DrumHead::Round)
    return static_cast<Sign>(static_cast<int>(Sign::HeadCross) + 2 * (static_cast<int>(shape) - 1) + (v <= notation::Value::Half ? 1 : 0));
  return v == notation::Value::Whole ? Sign::HeadWhole : v == notation::Value::Half ? Sign::HeadHalf : Sign::Head;
}
Sign restOf(notation::Value v) { return static_cast<Sign>(static_cast<int>(Sign::RestWhole) + static_cast<int>(v)); }
Sign accidentalOf(int a) { return static_cast<Sign>(static_cast<int>(Sign::Natural) + std::clamp(a, -2, 2)); }

void draw(ImDrawList* dl, Sign s, ImVec2 at, float sp, ImU32 col) {
  const bool flag = s == Sign::FlagUp || s == Sign::FlagDown;
  // (A whole rest hangs from the line above the middle one: a music font puts its zero there.)
  if (fontSign(dl, codePoint(s), ImVec2(at.x, at.y - (s == Sign::RestWhole ? sp : 0.0f)), sp, col, !flag)) return;
  Pen g{dl, at, sp, col};
  switch (s) {
    case Sign::TrebleClef: treble(g); break;
    case Sign::BassClef: bass(g); break;
    case Sign::Head: ellipse(g, 0.64f, 0.47f, -0.384f, false, 0, 0); break;
    case Sign::HeadHalf: ellipse(g, 0.64f, 0.47f, -0.384f, true, 0.51f, 0.245f); break;
    case Sign::HeadWhole: ellipse(g, 0.80f, 0.50f, 0.0f, true, 0.40f, 0.39f); break;
    case Sign::DoubleFlat: flat(g, -0.30f); flat(g, 0.32f); break;
    case Sign::Flat: flat(g, 0.0f); break;
    case Sign::Natural: natural(g); break;
    case Sign::Sharp: sharp(g); break;
    case Sign::DoubleSharp:
      g.line(-0.38f, -0.38f, 0.38f, 0.38f, 0.17f);
      g.line(-0.38f, 0.38f, 0.38f, -0.38f, 0.17f);
      for (float x : {-0.36f, 0.36f})
        for (float y : {-0.36f, 0.36f}) dl->AddRectFilled(g.p(x - 0.14f, y - 0.14f), g.p(x + 0.14f, y + 0.14f), col);
      break;
    case Sign::MiddleClef:
      dl->AddRectFilled(g.p(-1.35f, -2.0f), g.p(-0.85f, 2.0f), col);
      dl->AddRectFilled(g.p(-0.60f, -2.0f), g.p(-0.45f, 2.0f), col);
      for (const float f : {1.0f, -1.0f}) {
        g.stroke({-0.45f, 0.0f}, {-0.10f, -0.10f * f, 0.00f, -0.45f * f, 0.05f, -0.75f * f}, 0.16f);
        g.stroke({0.05f, -0.45f * f}, {0.90f, -0.10f * f, 1.35f, -1.90f * f, 0.30f, -1.90f * f}, 0.30f);
        g.dot(0.10f, -1.65f * f, 0.27f);
      }
      break;
    case Sign::DrumClef:
      dl->AddRectFilled(g.p(-0.62f, -1.0f), g.p(-0.17f, 1.0f), col);
      dl->AddRectFilled(g.p(0.17f, -1.0f), g.p(0.62f, 1.0f), col);
      break;
    case Sign::HeadRinged: case Sign::HeadRingedHalf: dl->AddCircle(at, sp * 0.52f, col, 0, std::max(1.0f, sp * 0.10f)); [[fallthrough]];
    case Sign::HeadCross: case Sign::HeadCrossHalf: {
      const float r = s == Sign::HeadCross || s == Sign::HeadCrossHalf ? 0.50f : 0.36f, w = s == Sign::HeadCrossHalf || s == Sign::HeadRingedHalf ? 0.11f : 0.17f;
      g.line(-r, -r, r, r, w);
      g.line(-r, r, r, -r, w);
      break;
    }
    case Sign::HeadTriangle: dl->AddTriangleFilled(g.p(-0.60f, 0.5f), g.p(0.0f, -0.55f), g.p(0.60f, 0.5f), col); break;
    case Sign::HeadTriangleHalf: dl->AddTriangle(g.p(-0.52f, 0.44f), g.p(0.0f, -0.46f), g.p(0.52f, 0.44f), col, std::max(1.0f, sp * 0.13f)); break;
    case Sign::HeadDiamond: dl->AddQuadFilled(g.p(-0.58f, 0.0f), g.p(0.0f, -0.55f), g.p(0.58f, 0.0f), g.p(0.0f, 0.55f), col); break;
    case Sign::HeadDiamondHalf: dl->AddQuad(g.p(-0.50f, 0.0f), g.p(0.0f, -0.47f), g.p(0.50f, 0.0f), g.p(0.0f, 0.47f), col, std::max(1.0f, sp * 0.13f)); break;
    case Sign::RestWhole: dl->AddRectFilled(g.p(-0.65f, -1.0f), g.p(0.65f, -0.48f), col); break;
    case Sign::RestHalf: dl->AddRectFilled(g.p(-0.65f, -0.52f), g.p(0.65f, 0.0f), col); break;
    case Sign::RestQuarter:
      dl->PathLineTo(g.p(-0.22f, -1.5f));
      dl->PathLineTo(g.p(0.48f, -0.55f));
      dl->PathBezierCubicCurveTo(g.p(0.05f, -0.05f), g.p(0.1f, 0.25f), g.p(0.55f, 0.82f));
      dl->PathLineTo(g.p(0.48f, 0.90f));
      dl->PathBezierCubicCurveTo(g.p(0.05f, 0.72f), g.p(-0.22f, 0.85f), g.p(0.18f, 1.5f));
      dl->PathBezierCubicCurveTo(g.p(-0.62f, 1.05f), g.p(-0.55f, 0.42f), g.p(0.12f, 0.52f));
      dl->PathLineTo(g.p(-0.48f, -0.25f));
      dl->PathBezierCubicCurveTo(g.p(-0.02f, -0.7f), g.p(0.0f, -1.0f), g.p(-0.30f, -1.42f));
      fill(dl, col);
      break;
    case Sign::RestEighth: restHooks(g, 1); break;
    case Sign::RestSixteenth: restHooks(g, 2); break;
    case Sign::RestThirtySecond: restHooks(g, 3); break;
    case Sign::FlagDown: g.flip = -1.0f; [[fallthrough]];
    case Sign::FlagUp:
      g.shape({-0.05f, 0.0f}, {0.1f, 0.95f, 1.05f, 1.3f, 0.62f, 2.75f, 0.60f, 2.75f, 0.58f, 2.74f, 0.55f, 2.72f, 0.75f, 1.75f, 0.3f, 1.35f, -0.05f, 1.2f});
      break;
  }
}

namespace {
constexpr unsigned kDigits = 0xE080;  // 0, then 1 to 9
constexpr float kDigitWide = 1.80f, kOneWide = 1.40f;
float digitWide(char c) { return c == '1' ? kOneWide : kDigitWide; }
}  // namespace

float digitsWidth(int number) {
  float w = 0.0f;
  for (const char c : std::to_string(std::max(0, number))) w += digitWide(c);
  return w;
}

void digits(ImDrawList* dl, int number, ImVec2 at, float sp, ImU32 col, ImFont* text) {
  const std::string t = std::to_string(std::max(0, number));
  bool all = true;
  ImFont* f = musicFont();
  for (const char c : t) all = all && f && f->IsGlyphInFont(static_cast<ImWchar>(kDigits + static_cast<unsigned>(c - '0')));
  if (!all) {  // (a figure of the interface's font is 0.727 of its size high)
    if (!text) return;
    const float size = std::round(sp * 2.62f);
    const ImVec2 box = text->CalcTextSizeA(size, 1e9f, 0, t.c_str());
    dl->AddText(text, size, ImVec2(std::round(at.x - box.x * 0.5f), std::round(at.y - box.y * 0.5f)), col, t.c_str());
    return;
  }
  float x = at.x - digitsWidth(number) * 0.5f * sp;
  for (const char c : t) {
    fontSign(dl, kDigits + static_cast<unsigned>(c - '0'), ImVec2(x + digitWide(c) * 0.5f * sp, at.y), sp, col, true);
    x += digitWide(c) * sp;
  }
}

void flags(ImDrawList* dl, bool up, int count, ImVec2 tip, float sp, ImU32 col) {
  if (count <= 0) return;
  const Sign one = up ? Sign::FlagUp : Sign::FlagDown;
  if (fontSign(dl, codePoint(one) + 2u * static_cast<unsigned>(count - 1), tip, sp, col, false)) return;
  for (int f = 0; f < count; ++f) draw(dl, one, ImVec2(tip.x, tip.y + (up ? 1.0f : -1.0f) * kFlagStep * sp * static_cast<float>(f)), sp, col);
}

void tie(ImDrawList* dl, float x0, float x1, float y, bool up, float sp, ImU32 col) {
  const float d = up ? -1.0f : 1.0f, m = (x0 + x1) * 0.5f;
  const float bend = std::min(1.15f, 0.45f + (x1 - x0) / sp * 0.04f) * sp * d, thick = 0.2f * sp * d;
  y += d * 0.60f * sp;
  dl->PathLineTo(ImVec2(x0, y));
  dl->PathBezierQuadraticCurveTo(ImVec2(m, y + 2.0f * bend + thick), ImVec2(x1, y));
  dl->PathBezierQuadraticCurveTo(ImVec2(m, y + 2.0f * bend - thick), ImVec2(x0, y));
  dl->_Path.pop_back();  // (the start again: it would make this end thicker than the other)
  fill(dl, col);
}

void brace(ImDrawList* dl, float x, float y0, float y1, float sp, ImU32 col) {
  const float u = sp / 8.0f, m = (y0 + y1) * 0.5f, e = std::min(34.0f * u, (m - y0) * 0.5f);
  auto p = [&](float dx, float y) { return ImVec2(x + dx * u, y); };
  for (const float end : {y0, y1}) {  // each half on its own, the same shape (one outline would touch itself at the tip)
    const float d = end < m ? e : -e;
    dl->PathLineTo(p(0, end));
    dl->PathBezierCubicCurveTo(p(-13, end + d), p(3, m - d), p(-10, m));
    dl->PathBezierCubicCurveTo(p(9, m - d * 0.9f), p(-7, end + d), p(0, end));
    dl->_Path.pop_back();  // (the start again)
    fill(dl, col);
  }
}

}  // namespace gl::scoreglyphs
