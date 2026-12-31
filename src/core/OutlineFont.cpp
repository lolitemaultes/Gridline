// Gridline — K-560: a font's outlines. See OutlineFont.h.
#include "OutlineFont.h"
#include <algorithm>
#include <assert.h>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <math.h>
#include <stdlib.h>
#include <string.h>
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
namespace gl::outline::stb {  // (its names clash with the interface library's own copy)
#include "../../third_party/imgui/imstb_truetype.h"
}
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace gl::outline {

struct Font::Impl {
  std::vector<unsigned char> own;
  stb::stbtt_fontinfo info{};
  float em = 0.001f;
  std::map<int, Path> paths;
  std::map<int, Box> boxes;
};
Font::Font() : d_(std::make_unique<Impl>()) {}
Font::~Font() = default;
Font::Font(Font&&) noexcept = default;
Font& Font::operator=(Font&&) noexcept = default;

namespace {
// The tables lie in the file (the reader below trusts them).
bool whole(const unsigned char* d, size_t size) {
  auto u16 = [&](size_t i) { return i + 2 <= size ? static_cast<size_t>(d[i]) * 256 + d[i + 1] : 0; };
  auto u32 = [&](size_t i) { return u16(i) * 65536 + u16(i + 2); };
  if (size < 16) return false;
  size_t at = 0;
  if (u32(0) == 0x74746366) at = u32(12);  // "ttcf": the first of several
  if (at + 12 > size || (u32(at) != 0x4F54544F && u32(at) != 0x00010000 && u32(at) != 0x74727565)) return false;
  bool head = false, cmap = false, shapes = false;
  for (size_t t = 0, n = u16(at + 4); t < n; ++t) {
    const size_t rec = at + 12 + t * 16, from = u32(rec + 8), len = u32(rec + 12), tag = u32(rec);
    if (from >= size || len > size - from) return false;
    head = head || tag == 0x68656164, cmap = cmap || tag == 0x636D6170, shapes = shapes || tag == 0x676C7966 || tag == 0x43464620;
  }
  return head && cmap && shapes;
}
}  // namespace

bool Font::load(const std::string& path) {
  ok_ = false;
  std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
  if (!in) return false;
  std::vector<unsigned char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (!use(data.data(), data.size())) return false;
  d_->own = std::move(data);  // (its bytes stay where they are)
  return true;
}
bool Font::use(const unsigned char* data, size_t size) {
  d_ = std::make_unique<Impl>();
  ok_ = data && whole(data, size) && stb::stbtt_InitFont(&d_->info, data, stb::stbtt_GetFontOffsetForIndex(data, 0)) != 0;
  if (ok_) d_->em = stb::stbtt_ScaleForMappingEmToPixels(&d_->info, 1.0f);
  return ok_;
}
int Font::glyph(uint32_t cp) const { return ok_ ? stb::stbtt_FindGlyphIndex(&d_->info, static_cast<int>(cp)) : 0; }
float Font::advance(int glyph) const {
  int w = 0, left = 0;
  if (ok_) stb::stbtt_GetGlyphHMetrics(&d_->info, glyph, &w, &left);
  return static_cast<float>(w) * d_->em;
}
float Font::kern(int glyph, int next) const { return ok_ ? static_cast<float>(stb::stbtt_GetGlyphKernAdvance(&d_->info, glyph, next)) * d_->em : 0.0f; }

const Path& Font::path(int glyph) const {
  static const Path kNone;
  if (!ok_) return kNone;
  const auto [it, fresh] = d_->paths.try_emplace(glyph);
  if (!fresh) return it->second;
  stb::stbtt_vertex* v = nullptr;
  const int n = stb::stbtt_GetGlyphShape(&d_->info, glyph, &v);
  const float s = d_->em;
  Point at;
  for (int i = 0; i < n; ++i) {
    Point p;
    p.x = static_cast<float>(v[i].x) * s, p.y = -static_cast<float>(v[i].y) * s;
    const float cx = static_cast<float>(v[i].cx) * s, cy = -static_cast<float>(v[i].cy) * s;
    if (v[i].type == stb::STBTT_vline) p.kind = Point::Kind::Line;
    if (v[i].type == stb::STBTT_vcurve) {
      p.kind = Point::Kind::Cubic;
      p.x1 = at.x + (cx - at.x) * 2.0f / 3.0f, p.y1 = at.y + (cy - at.y) * 2.0f / 3.0f;
      p.x2 = p.x + (cx - p.x) * 2.0f / 3.0f, p.y2 = p.y + (cy - p.y) * 2.0f / 3.0f;
    }
    if (v[i].type == stb::STBTT_vcubic) {
      p.kind = Point::Kind::Cubic;
      p.x1 = cx, p.y1 = cy, p.x2 = static_cast<float>(v[i].cx1) * s, p.y2 = -static_cast<float>(v[i].cy1) * s;
    }
    it->second.push_back(p);
    at = p;
  }
  stb::stbtt_FreeShape(&d_->info, v);
  return it->second;
}
Box Font::box(int glyph) const {
  if (!ok_) return {};
  const auto [it, fresh] = d_->boxes.try_emplace(glyph);
  if (fresh) it->second = boxOf(path(glyph));
  return it->second;
}

Box boxOf(const Path& path) {
  if (path.empty()) return {};
  Box b{1e9f, 1e9f, -1e9f, -1e9f};
  auto add = [&](float x, float y) { b.x0 = std::min(b.x0, x), b.y0 = std::min(b.y0, y), b.x1 = std::max(b.x1, x), b.y1 = std::max(b.y1, y); };
  Point at;
  for (const Point& p : path) {
    add(p.x, p.y);
    if (p.kind == Point::Kind::Cubic)  // (a curve stays inside its control points: where it turns, by steps)
      for (int i = 1; i < 16; ++i) {
        const float t = static_cast<float>(i) / 16.0f, u = 1.0f - t;
        add(u * u * u * at.x + 3 * u * u * t * p.x1 + 3 * u * t * t * p.x2 + t * t * t * p.x, u * u * u * at.y + 3 * u * u * t * p.y1 + 3 * u * t * t * p.y2 + t * t * t * p.y);
      }
    at = p;
  }
  return b;
}

std::vector<uint32_t> codePoints(const std::string& s) {
  std::vector<uint32_t> out;
  for (size_t i = 0; i < s.size();) {
    const auto c = static_cast<unsigned char>(s[i]);
    const int more = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
    uint32_t cp = more <= 0 ? c : c & (0x3Fu >> more);
    size_t k = 1;
    for (; more > 0 && k <= static_cast<size_t>(more) && i + k < s.size() && (static_cast<unsigned char>(s[i + k]) & 0xC0) == 0x80; ++k) cp = cp << 6 | (static_cast<unsigned char>(s[i + k]) & 0x3Fu);
    out.push_back(more < 0 || k != static_cast<size_t>(more) + 1 ? 0xFFFD : cp);
    i += k;
  }
  return out;
}

void Coverage::paint(const Path& path, float scale, float x, float y) {
  const Box b = boxOf(path);
  if (b.empty()) return;
  const int x0 = std::max(0, static_cast<int>(std::floor(b.x0 * scale + x))), y0 = std::max(0, static_cast<int>(std::floor(b.y0 * scale + y)));
  const int x1 = std::min(width, static_cast<int>(std::ceil(b.x1 * scale + x)) + 1), y1 = std::min(height, static_cast<int>(std::ceil(b.y1 * scale + y)) + 1);
  if (x0 >= x1 || y0 >= y1) return;
  // The filler takes whole numbers: the finest the longer side has room for.
  const float most = std::max({std::fabs(b.x0), std::fabs(b.y0), std::fabs(b.x1), std::fabs(b.y1), 1e-3f}) * 1.5f, unit = 32000.0f / most;
  auto whole = [&](float v) { return static_cast<short>(std::lround(std::clamp(v * unit, -32000.0f, 32000.0f))); };
  std::vector<stb::stbtt_vertex> v(path.size());
  for (size_t i = 0; i < path.size(); ++i) {
    const Point& p = path[i];
    v[i] = {};
    v[i].x = whole(p.x), v[i].y = whole(-p.y);
    v[i].type = p.kind == Point::Kind::Move ? stb::STBTT_vmove : p.kind == Point::Kind::Line ? stb::STBTT_vline : stb::STBTT_vcubic;
    if (p.kind == Point::Kind::Cubic) v[i].cx = whole(p.x1), v[i].cy = whole(-p.y1), v[i].cx1 = whole(p.x2), v[i].cy1 = whole(-p.y2);
  }
  const int w = x1 - x0, h = y1 - y0;
  std::vector<unsigned char> tile(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
  stb::stbtt__bitmap bm{};
  bm.w = w, bm.h = h, bm.stride = w, bm.pixels = tile.data();
  stb::stbtt_Rasterize(&bm, 0.2f, v.data(), static_cast<int>(v.size()), scale / unit, scale / unit, x - static_cast<float>(x0), y - static_cast<float>(y0), 0, 0, 1, nullptr);
  for (int r = 0; r < h; ++r)
    for (int c = 0; c < w; ++c) {
      uint8_t& d = px[static_cast<size_t>(y0 + r) * static_cast<size_t>(width) + static_cast<size_t>(x0 + c)];
      const int a = d, t = tile[static_cast<size_t>(r) * static_cast<size_t>(w) + static_cast<size_t>(c)];
      d = static_cast<uint8_t>(a + t - a * t / 255);
    }
}

}  // namespace gl::outline
