// Gridline — K-560: the music font's signs on whole pixels. See SignFont.h.
#include "SignFont.h"
#include <algorithm>
#include <cmath>
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "../../third_party/imgui/imgui_internal.h"
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wpragmas"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#pragma warning(disable : 4505)
#endif
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
namespace gl::signfont {  // (its names clash with the interface library's own copy)
#include "../../third_party/imgui/imstb_truetype.h"
}
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace gl::signfont {

namespace {

struct Edge {
  size_t point;     // the segment ends there
  float at;         // where it stands across
  float from, to;   // and along
  bool rising;      // which way it is drawn: a stroke's two sides are drawn in opposite ways
  bool used = false;
};
struct Stroke {
  size_t a, b;  // its two sides
  float at, width;
  float fitAt = 0, fitWidth = 0;  // in pixels
};

// One direction: `along` false fits the upright strokes (in x), true the level ones (in y).
void fitAcross(std::vector<Point>& o, float scale, float most, bool along) {
  auto across = [&](Point& p) -> float& { return along ? p.y : p.x; };
  auto run = [&](const Point& p) { return along ? p.x : p.y; };
  auto each = [&](Point& p, const auto& fn) {
    fn(across(p));
    if (p.kind == Point::Kind::Quad || p.kind == Point::Kind::Cubic) fn(along ? p.cy : p.cx);
    if (p.kind == Point::Kind::Cubic) fn(along ? p.cy1 : p.cx1);
  };
  const float shortest = most * 0.4f;
  std::vector<Edge> edges;
  for (size_t i = 1; i < o.size(); ++i) {
    if (o[i].kind == Point::Kind::Move) continue;
    const float len = run(o[i]) - run(o[i - 1]), lean = std::fabs(len) * 0.03f + 1.0f, start = across(o[i - 1]);
    if (std::fabs(len) < shortest) continue;
    float lo = start, hi = start;
    each(o[i], [&](float& v) { lo = std::min(lo, v), hi = std::max(hi, v); });
    if (hi - lo > lean) continue;
    edges.push_back({i, (start + across(o[i])) * 0.5f, std::min(run(o[i - 1]), run(o[i])), std::max(run(o[i - 1]), run(o[i])), len > 0});
  }
  // The strokes: two sides that face each other, the thinnest first.
  std::vector<Stroke> strokes;
  for (size_t a = 0; a < edges.size(); ++a)
    for (size_t b = 0; b < edges.size(); ++b) {
      const float width = edges[b].at - edges[a].at;
      if (width > 0 && width <= most && edges[a].rising != edges[b].rising && std::min(edges[a].to, edges[b].to) - std::max(edges[a].from, edges[b].from) > shortest * 0.5f)
        strokes.push_back({a, b, (edges[a].at + edges[b].at) * 0.5f, width});
    }
  std::stable_sort(strokes.begin(), strokes.end(), [](const Stroke& x, const Stroke& y) { return x.width < y.width; });
  std::vector<Stroke> kept;
  bool side = false;  // which way a stroke is drawn: as the thinnest one's
  for (const Stroke& s : strokes) {
    if (edges[s.a].used || edges[s.b].used || (!kept.empty() && edges[s.a].rising != side)) continue;
    if (kept.empty()) side = edges[s.a].rising;
    const bool over = std::any_of(kept.begin(), kept.end(), [&](const Stroke& k) {
      return std::fabs(k.at - s.at) > 1.0f && std::fabs(k.at - s.at) < (k.width + s.width) * 0.5f;
    });
    if (over) continue;
    edges[s.a].used = edges[s.b].used = true;
    kept.push_back(s);
  }
  if (kept.empty()) return;
  std::stable_sort(kept.begin(), kept.end(), [](const Stroke& x, const Stroke& y) { return x.at < y.at; });
  // On whole pixels: the first where it is nearest, the next ones at a whole number of pixels from it.
  for (size_t i = 0; i < kept.size(); ++i) {
    Stroke& s = kept[i];
    s.fitWidth = std::max(1.0f, std::round(s.width * scale));
    const float left = s.at * scale - s.fitWidth * 0.5f;
    const float same = i ? kept[i - 1].fitAt + std::round((s.at - s.width * 0.5f - kept[i - 1].at + kept[i - 1].width * 0.5f) * scale) : 0.0f;
    s.fitAt = i ? same : std::round(left);
  }
  // Everything else goes along with the strokes beside it.
  struct Pin {
    float from, to;
  };
  std::vector<Pin> pins;
  for (const Stroke& s : kept) {
    const Pin a{s.at - s.width * 0.5f, s.fitAt / scale}, b{s.at + s.width * 0.5f, (s.fitAt + s.fitWidth) / scale};
    if (!pins.empty() && a.from <= pins.back().from) continue;  // (two pieces of the same stroke)
    pins.push_back(a), pins.push_back(b);
  }
  auto moved = [&](float v) {
    if (v <= pins.front().from) return v + pins.front().to - pins.front().from;
    for (size_t i = 1; i < pins.size(); ++i)
      if (v <= pins[i].from) return pins[i - 1].to + (v - pins[i - 1].from) * (pins[i].to - pins[i - 1].to) / (pins[i].from - pins[i - 1].from);
    return v + pins.back().to - pins.back().from;
  };
  std::vector<std::pair<size_t, float>> straight;  // a side that leans a little stands up
  for (const Stroke& s : kept)
    for (const size_t e : {s.a, s.b}) {
      const float side = e == s.a ? s.at - s.width * 0.5f : s.at + s.width * 0.5f, to = (e == s.a ? s.fitAt : s.fitAt + s.fitWidth) / scale;
      for (const Edge& piece : edges)  // (a side may be drawn in pieces)
        if (piece.rising == edges[e].rising && std::fabs(piece.at - side) <= s.width * 0.1f + 1.0f) straight.push_back({piece.point, to});
    }
  for (Point& p : o) each(p, [&](float& v) { v = moved(v); });
  for (const auto& [p, to] : straight) {
    const float at = to;
    each(o[p], [&](float& v) { v = at; });
    across(o[p - 1]) = at;
  }
}

struct Source {
  stbtt_fontinfo info;
  float scale = 1;  // of a size in the atlas
};

Source* of(ImFontConfig* src) { return static_cast<Source*>(src->FontLoaderData); }

bool srcInit(ImFontAtlas*, ImFontConfig* src) {
  Source* s = IM_NEW(Source);
  const auto* data = static_cast<const unsigned char*>(src->FontData);
  const int at = stbtt_GetFontOffsetForIndex(data, src->FontNo);
  if (at < 0 || !stbtt_InitFont(&s->info, data, at)) {
    IM_DELETE(s);
    return false;
  }
  s->scale = stbtt_ScaleForPixelHeight(&s->info, 1.0f);
  src->FontLoaderData = s;
  return true;
}
void srcDestroy(ImFontAtlas*, ImFontConfig* src) {
  IM_DELETE(of(src));
  src->FontLoaderData = nullptr;
}
bool contains(ImFontAtlas*, ImFontConfig* src, ImWchar cp) { return stbtt_FindGlyphIndex(&of(src)->info, static_cast<int>(cp)) != 0; }
bool bakedInit(ImFontAtlas*, ImFontConfig* src, ImFontBaked* baked, void*) {
  int ascent = 0, descent = 0, gap = 0;
  stbtt_GetFontVMetrics(&of(src)->info, &ascent, &descent, &gap);
  baked->Ascent = std::ceil(static_cast<float>(ascent) * of(src)->scale * baked->Size);
  baked->Descent = std::floor(static_cast<float>(descent) * of(src)->scale * baked->Size);
  return true;
}

constexpr float kFine = 8.0f;  // stb's points are whole numbers: finer ones

bool loadGlyph(ImFontAtlas* atlas, ImFontConfig* src, ImFontBaked* baked, void*, ImWchar cp, ImFontGlyph* out, float* outAdvance) {
  const Source& s = *of(src);
  const int glyph = stbtt_FindGlyphIndex(&s.info, static_cast<int>(cp));
  if (glyph == 0) return false;
  int advance = 0, bearing = 0;
  stbtt_GetGlyphHMetrics(&s.info, glyph, &advance, &bearing);
  const float layout = s.scale * baked->Size, density = src->RasterizerDensity * baked->RasterizerDensity, scale = layout * density;
  if (outAdvance) {
    *outAdvance = static_cast<float>(advance) * layout;
    return true;
  }
  out->Codepoint = cp;
  out->AdvanceX = static_cast<float>(advance) * layout;

  stbtt_vertex* shape = nullptr;
  const int count = stbtt_GetGlyphShape(&s.info, glyph, &shape);
  std::vector<Point> o;
  for (int i = 0; i < count; ++i) {
    const stbtt_vertex& v = shape[i];
    const Point::Kind kind = v.type == STBTT_vmove ? Point::Kind::Move : v.type == STBTT_vline ? Point::Kind::Line : v.type == STBTT_vcurve ? Point::Kind::Quad : Point::Kind::Cubic;
    o.push_back({kind, static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.cx), static_cast<float>(v.cy), static_cast<float>(v.cx1), static_cast<float>(v.cy1)});
  }
  if (shape) stbtt_FreeShape(&s.info, shape);
  if (o.empty()) return true;
  fit(o, scale, 0.15f / stbtt_ScaleForMappingEmToPixels(&s.info, 1.0f));  // (0.6 of a staff space, a quarter of an em)

  // Its box in pixels: y goes down there.
  float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
  for (size_t i = 0; i < o.size(); ++i) {
    const Point& p = o[i];
    const int steps = i == 0 || p.kind == Point::Kind::Move || p.kind == Point::Kind::Line ? 1 : 16;
    for (int k = 1; k <= steps; ++k) {
      const float t = static_cast<float>(k) / static_cast<float>(steps), u = 1.0f - t;
      float x = p.x, y = p.y;
      if (steps > 1 && p.kind == Point::Kind::Quad) x = u * u * o[i - 1].x + 2 * u * t * p.cx + t * t * p.x, y = u * u * o[i - 1].y + 2 * u * t * p.cy + t * t * p.y;
      if (steps > 1 && p.kind == Point::Kind::Cubic)
        x = u * u * u * o[i - 1].x + 3 * u * u * t * p.cx + 3 * u * t * t * p.cx1 + t * t * t * p.x, y = u * u * u * o[i - 1].y + 3 * u * u * t * p.cy + 3 * u * t * t * p.cy1 + t * t * t * p.y;
      x0 = std::min(x0, x * scale), x1 = std::max(x1, x * scale), y0 = std::min(y0, -y * scale), y1 = std::max(y1, -y * scale);
    }
  }
  constexpr float kNear = 0.01f;  // (a fitted side is on its pixel's edge but for the rounding)
  const int px0 = static_cast<int>(std::floor(x0 + kNear)), py0 = static_cast<int>(std::floor(y0 + kNear));
  const int w = static_cast<int>(std::ceil(x1 - kNear)) - px0, h = static_cast<int>(std::ceil(y1 - kNear)) - py0;
  if (w <= 0 || h <= 0) return true;
  const ImFontAtlasRectId pack = ImFontAtlasPackAddRect(atlas, w, h);
  if (pack == ImFontAtlasRectId_Invalid) return false;
  ImTextureRect* r = ImFontAtlasPackGetRect(atlas, pack);
  std::vector<stbtt_vertex> fine(o.size());
  auto whole = [](float v) { return static_cast<stbtt_vertex_type>(std::clamp(std::round(v * kFine), -32000.0f, 32000.0f)); };
  for (size_t i = 0; i < o.size(); ++i) {
    const Point& p = o[i];
    const unsigned char type = p.kind == Point::Kind::Move ? STBTT_vmove : p.kind == Point::Kind::Line ? STBTT_vline : p.kind == Point::Kind::Quad ? STBTT_vcurve : STBTT_vcubic;
    fine[i] = {whole(p.x), whole(p.y), whole(p.cx), whole(p.cy), whole(p.cx1), whole(p.cy1), type, 0};
  }
  std::vector<unsigned char> pixels(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
  stbtt__bitmap map{w, h, w, pixels.data()};
  stbtt_Rasterize(&map, 0.1f, fine.data(), static_cast<int>(fine.size()), scale / kFine, scale / kFine, 0, 0, px0, py0, 1, nullptr);
  const float base = std::round(baked->Ascent);
  out->X0 = static_cast<float>(px0) / density;
  out->Y0 = static_cast<float>(py0) / density + base;
  out->X1 = static_cast<float>(px0 + w) / density;
  out->Y1 = static_cast<float>(py0 + h) / density + base;
  out->Visible = true;
  out->PackId = pack;
  ImFontAtlasBakedSetFontGlyphBitmap(atlas, baked, src, out, r, pixels.data(), ImTextureFormat_Alpha8, w);
  return true;
}

}  // namespace

void fit(std::vector<Point>& outline, float scale, float most) {
  if (outline.size() < 3 || !(scale > 0)) return;
  fitAcross(outline, scale, most, false);
  fitAcross(outline, scale, most, true);
}

const ImFontLoader* loader() {
  static const ImFontLoader l = [] {
    ImFontLoader x;
    x.Name = "Gridline signs";
    x.FontSrcInit = srcInit;
    x.FontSrcDestroy = srcDestroy;
    x.FontSrcContainsGlyph = contains;
    x.FontBakedInit = bakedInit;
    x.FontBakedLoadGlyph = loadGlyph;
    return x;
  }();
  return &l;
}

}  // namespace gl::signfont
