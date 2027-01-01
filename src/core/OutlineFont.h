// Gridline — K-560: the outlines of a font file, for paper: the sheet music draws its signs and letters as filled outlines,
// so that the file needs no font to be shown. Sizes are ems, y runs down from the baseline.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace gl::outline {

struct Point {
  enum class Kind : uint8_t { Move, Line, Cubic } kind = Kind::Move;
  float x = 0, y = 0;                      // where it goes to
  float x1 = 0, y1 = 0, x2 = 0, y2 = 0;    // a cubic's two control points
};
using Path = std::vector<Point>;  // closed contours, each from its Move; filled where they wind around (non-zero)

struct Box {
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  float width() const { return x1 - x0; }
  bool empty() const { return x1 <= x0 || y1 <= y0; }
};
Box boxOf(const Path& p);

class Font {
 public:
  Font();
  ~Font();
  Font(Font&&) noexcept;
  Font& operator=(Font&&) noexcept;
  bool load(const std::string& path);                      // false: no such file, or not a font
  bool use(const unsigned char* data, size_t size);        // the same of a font that is in memory and stays there
  explicit operator bool() const { return ok_; }
  int glyph(uint32_t codePoint) const;  // 0: it has none
  float advance(int glyph) const;
  float kern(int glyph, int next) const;
  const Path& path(int glyph) const;    // (kept: a page asks for the same few again and again)
  Box box(int glyph) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> d_;
  bool ok_ = false;
};

std::vector<uint32_t> codePoints(const std::string& utf8);

// A grey picture of paths: how much of each pixel they cover, 0 .. 255. What is painted twice is no darker than black.
struct Coverage {
  int width = 0, height = 0;
  std::vector<uint8_t> px;
  Coverage(int w, int h) : width(w), height(h), px(static_cast<size_t>(w) * static_cast<size_t>(h), 0) {}
  // Paints `p`, scaled and moved to (x, y), in pixels.
  void paint(const Path& p, float scale, float x, float y);
};

}  // namespace gl::outline
