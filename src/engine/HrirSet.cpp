// Gridline - K-480: HRIR sets (see HrirSet.h).
#include "HrirSet.h"
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>

namespace gl::spatial {

namespace {
uint32_t u32(const uint8_t* p) { return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24; }
float f32(const uint8_t* p) {
  const uint32_t v = u32(p);
  float f;
  std::memcpy(&f, &v, sizeof f);
  return f;
}
bool bad(std::string* err, const char* why) {
  if (err) *err = why;
  return false;
}
}  // namespace

double HrirSet::angle(int d) const {
  double a = std::fmod(static_cast<double>(d) * step, 360.0);
  return a > 180.0 ? a - 360.0 : a;
}

bool parseHrirSet(const uint8_t* b, size_t n, HrirSet& out, std::string* err) {
  constexpr size_t kHead = 32;
  if (!b || n < kHead || std::memcmp(b, "GLHRIR\0\0", 8) != 0) return bad(err, "not an HRIR set");
  if (u32(b + 8) != 1) return bad(err, "unknown HRIR set version");
  const uint32_t rate = u32(b + 12), taps = u32(b + 16), count = u32(b + 20);
  const float step = f32(b + 24);
  if (rate < 8000 || rate > 384000) return bad(err, "sample rate out of range");
  if (taps < 16 || taps > 4096) return bad(err, "tap count out of range");
  if (count < 1 || count > 720) return bad(err, "direction count out of range");
  if (!std::isfinite(step) || std::fabs(static_cast<double>(step) * count - 360.0) > 1e-3) return bad(err, "directions do not cover the circle evenly");
  const size_t floats = static_cast<size_t>(count) * 2 * taps;
  if (n != kHead + floats * 4) return bad(err, "size does not match the header");
  HrirSet s;
  s.rate = static_cast<int>(rate), s.taps = static_cast<int>(taps), s.count = static_cast<int>(count), s.step = step;
  s.data.resize(floats);
  for (size_t i = 0; i < floats; ++i) {
    const float v = f32(b + kHead + i * 4);
    if (!std::isfinite(v)) return bad(err, "a tap is not finite");
    s.data[i] = v;
  }
  out = std::move(s);
  return true;
}

bool loadHrirSet(const std::string& path, HrirSet& out, std::string* err) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return bad(err, "cannot open the HRIR set");
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  return parseHrirSet(bytes.data(), bytes.size(), out, err);
}

}  // namespace gl::spatial
