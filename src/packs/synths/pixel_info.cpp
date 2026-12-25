// Gridline — "synths" pack, J-33 group "pixel": catalogue entry, factory
// presets and the picture text of Pixel Tone (gl.pixeltone).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include "../../../third_party/stb/gridline_stb_pictures.h"
#include "../Packs.h"
#include "pixel.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::synths {

namespace pixel {

std::string formatPicture(const Picture& p) {
  std::string s = "P " + std::to_string(p.w) + " " + std::to_string(p.h) + "\n";
  static const char* hx = "0123456789ABCDEF";
  for (int y = 0; y < p.h; ++y) {
    for (int x = 0; x < p.w; ++x)
      for (int c = 0; c < 3; ++c) {
        const uint8_t v = p.rgb[(static_cast<size_t>(y) * static_cast<size_t>(p.w) + static_cast<size_t>(x)) * 3 + static_cast<size_t>(c)];
        s += hx[v >> 4];
        s += hx[v & 15];
      }
    s += "\n";
  }
  if (!p.name.empty()) {  // J-184: the source line
    std::string n = p.name.substr(0, 200);
    for (char& c : n)
      if (c == '\n' || c == '\r') c = ' ';
    s += "N " + std::to_string(p.srcW) + " " + std::to_string(p.srcH) + " " + n + "\n";
  }
  return s;
}

bool parsePicture(const std::string& text, Picture& p) {
  p = Picture{};
  std::istringstream in(text);
  std::string line;
  if (!std::getline(in, line) || line.size() < 2 || line[0] != 'P') return false;
  int w = 0, h = 0;
  if (std::sscanf(line.c_str() + 1, "%d %d", &w, &h) != 2 || w < 1 || h < 1 || w > 100000 || h > kMaxRows) return false;
  p.w = w, p.h = h;
  p.rgb.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 3, 0);
  auto nib = [](char c) { return c >= '0' && c <= '9' ? c - '0' : (c >= 'A' && c <= 'F' ? c - 'A' + 10 : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : 0)); };
  for (int y = 0; y < h && std::getline(in, line); ++y)
    for (size_t i = 0; i + 1 < line.size() && i / 2 < static_cast<size_t>(w) * 3; i += 2)
      p.rgb[static_cast<size_t>(y) * static_cast<size_t>(w) * 3 + i / 2] = static_cast<uint8_t>(nib(line[i]) * 16 + nib(line[i + 1]));
  while (std::getline(in, line)) {  // J-184: "N <source w> <source h> <name>"
    if (line.size() < 2 || line[0] != 'N' || line[1] != ' ') continue;
    int sw = 0, sh = 0, used = 0;
    if (std::sscanf(line.c_str() + 2, "%d %d %n", &sw, &sh, &used) < 2) continue;
    p.srcW = std::max(0, sw), p.srcH = std::max(0, sh);
    p.name = line.substr(std::min(line.size(), static_cast<size_t>(2 + used)));
    while (!p.name.empty() && (p.name.back() == '\r' || p.name.back() == ' ')) p.name.pop_back();
    break;
  }
  return true;
}

// ---------------------------------------------------------------- J-184 pictures

void pictureSize(int w, int h, int maxRows, int& outW, int& outH) {
  outW = outH = 0;
  if (w < 1 || h < 1) return;
  maxRows = std::clamp(maxRows, 1, kMaxRows);
  double nh = std::min(h, maxRows);
  double nw = static_cast<double>(w) * nh / static_cast<double>(h);
  if (nw > kMaxColumns) {
    nh = nh * kMaxColumns / nw;
    nw = kMaxColumns;
  }
  if (nw * nh > kMaxPixels) {
    const double k = std::sqrt(kMaxPixels / (nw * nh));
    nw *= k, nh *= k;
  }
  outW = gl::clampSafe(static_cast<int>(std::lround(nw)), 1, std::min(w, kMaxColumns));
  outH = gl::clampSafe(static_cast<int>(std::lround(nh)), 1, std::min(h, maxRows));
  while (static_cast<int64_t>(outW) * outH > kMaxPixels) outW > outH ? --outW : --outH;  // rounding up past the budget
}

bool pictureFromRgba(const uint8_t* rgba, int w, int h, int maxRows, Picture& out) {
  out = Picture{};
  if (!rgba || w < 1 || h < 1) return false;
  int W = 0, H = 0;
  pictureSize(w, h, maxRows, W, H);
  if (W < 1 || H < 1) return false;
  out.w = W, out.h = H, out.srcW = w, out.srcH = h;
  out.rgb.assign(static_cast<size_t>(W) * static_cast<size_t>(H) * 3, 0);
  // Box filter: each new row sums its band of source rows (colour × alpha, so
  // transparency lies on black), then each new pixel its band of columns.
  std::vector<uint32_t> acc(static_cast<size_t>(w) * 3);
  std::vector<int> xs(static_cast<size_t>(W) + 1);
  for (int x = 0; x <= W; ++x) xs[static_cast<size_t>(x)] = static_cast<int>(static_cast<int64_t>(x) * w / W);
  for (int Y = 0; Y < H; ++Y) {
    const int y0 = static_cast<int>(static_cast<int64_t>(Y) * h / H);
    const int y1 = std::max(y0 + 1, static_cast<int>(static_cast<int64_t>(Y + 1) * h / H));
    std::fill(acc.begin(), acc.end(), 0u);
    for (int y = y0; y < y1; ++y) {
      const uint8_t* row = rgba + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
      uint32_t* a = acc.data();
      for (int x = 0; x < w; ++x, row += 4, a += 3) {
        const uint32_t al = row[3];
        a[0] += row[0] * al, a[1] += row[1] * al, a[2] += row[2] * al;
      }
    }
    for (int X = 0; X < W; ++X) {
      const int x0 = xs[static_cast<size_t>(X)], x1 = std::max(x0 + 1, xs[static_cast<size_t>(X) + 1]);
      uint64_t s[3] = {0, 0, 0};
      for (int x = x0; x < x1; ++x)
        for (int c = 0; c < 3; ++c) s[c] += acc[static_cast<size_t>(x) * 3 + static_cast<size_t>(c)];
      const uint64_t n = static_cast<uint64_t>(y1 - y0) * static_cast<uint64_t>(x1 - x0) * 255u;
      uint8_t* o = &out.rgb[(static_cast<size_t>(Y) * static_cast<size_t>(W) + static_cast<size_t>(X)) * 3];
      for (int c = 0; c < 3; ++c) o[c] = static_cast<uint8_t>(std::min<uint64_t>(255, (s[c] + n / 2) / n));
    }
  }
  return true;
}

bool decodePicture(const std::string& bytes, int maxRows, Picture& out, std::string* err) {
  out = Picture{};
  auto fail = [&](const std::string& why) {
    if (err) *err = why;
    return false;
  };
  if (bytes.empty()) return fail("the file is empty");
  if (bytes.size() > kMaxFileBytes || bytes.size() > static_cast<size_t>(INT32_MAX)) return fail("the file is too large");
  const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
  const int len = static_cast<int>(bytes.size());
  int w = 0, h = 0;
  if (!gl_picture_info(data, len, &w, &h) || w < 1 || h < 1) return fail("not a picture Gridline can read (PNG, JPEG, BMP, GIF, TGA, PSD or HDR)");
  if (static_cast<int64_t>(w) * h > kMaxSourcePixels) return fail("the picture is too large (" + std::to_string(w) + " x " + std::to_string(h) + ")");
  unsigned char* px = gl_picture_decode(data, len, &w, &h);
  if (!px) {
    const char* why = gl_picture_failure();
    return fail(std::string("the picture could not be read") + (why && *why ? std::string(" (") + why + ")" : std::string()));
  }
  const bool ok = pictureFromRgba(px, w, h, maxRows, out);
  gl_picture_free(px);
  return ok || fail("the picture could not be read");
}

bool loadPictureFile(const std::string& path, int maxRows, Picture& out, std::string* err) {
  out = Picture{};
  namespace fs = std::filesystem;
  const fs::path fp = fs::u8path(path);
  std::error_code ec;
  if (!fs::is_regular_file(fp, ec)) {
    if (err) *err = "the file was not found";
    return false;
  }
  const auto size = fs::file_size(fp, ec);
  if (ec || size > kMaxFileBytes) {
    if (err) *err = ec ? "the file could not be read" : "the file is too large";
    return false;
  }
  std::ifstream in(fp, std::ios::binary);
  std::string bytes(static_cast<size_t>(size), '\0');
  if (!in || !in.read(&bytes[0], static_cast<std::streamsize>(bytes.size()))) {
    if (err) *err = "the file could not be read";
    return false;
  }
  if (!decodePicture(bytes, maxRows, out, err)) return false;
  out.name = fp.filename().u8string();
  return true;
}

const std::vector<std::string>& pictureExtensions() {
  static const std::vector<std::string> e = {".png", ".jpg", ".jpeg", ".jpe", ".bmp", ".gif", ".tga", ".psd", ".hdr"};
  return e;
}

bool isPictureFile(const std::string& path) {
  std::string e = std::filesystem::u8path(path).extension().u8string();
  for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  const auto& v = pictureExtensions();
  return std::find(v.begin(), v.end(), e) != v.end();
}

void flipColumns(Picture& p) {
  for (int y = 0; y < p.h; ++y)
    for (int x = 0; x < p.w / 2; ++x)
      for (int c = 0; c < 3; ++c)
        std::swap(p.rgb[(static_cast<size_t>(y) * static_cast<size_t>(p.w) + static_cast<size_t>(x)) * 3 + static_cast<size_t>(c)],
                  p.rgb[(static_cast<size_t>(y) * static_cast<size_t>(p.w) + static_cast<size_t>(p.w - 1 - x)) * 3 + static_cast<size_t>(c)]);
}

void flipRows(Picture& p) {
  const size_t stride = static_cast<size_t>(p.w) * 3;
  for (int y = 0; y < p.h / 2; ++y)
    std::swap_ranges(p.rgb.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(y) * stride),
                     p.rgb.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(y + 1) * stride),
                     p.rgb.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(p.h - 1 - y) * stride));
}

void invertColours(Picture& p) {
  for (uint8_t& v : p.rgb) v = static_cast<uint8_t>(255 - v);
}

int columnSamples44(int length) {
  const float x = static_cast<float>(length) / 4096.f;
  return static_cast<int>(std::lround(256.f * (std::pow(33.f, x) - 1.f))) + 64;
}

}  // namespace pixel

namespace {

using namespace pixel;

ParamDesc lin(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc tog(const std::string& n, bool d) { return ParamDesc{n, "", 0, 1, d ? 1.0 : 0.0, ParamKind::Toggle, ParamScale::Linear, {}}; }

// A small original picture: rising and falling diagonal strokes.
std::string defaultPicture() {
  Picture p;
  p.w = 48, p.h = 16;
  p.rgb.assign(static_cast<size_t>(p.w * p.h * 3), 0);
  for (int x = 0; x < p.w; ++x) {
    const int y1 = 15 - (x % 16), y2 = x % 16;
    for (int y : {y1, y2}) {
      uint8_t* px = &p.rgb[static_cast<size_t>((y * p.w + x) * 3)];
      px[0] = static_cast<uint8_t>(y == y1 ? 255 : 120), px[1] = static_cast<uint8_t>(y == y2 ? 255 : 120), px[2] = 0;
    }
  }
  return formatPicture(p);
}

// K-481: the factory presets' own pictures, drawn here (original, procedural). f(column, row) gives a level 0..1,
// drawn centred (red = green) at gain × full brightness.
std::string drawPicture(int w, int h, float gain, const std::function<float(int, int)>& f) {
  Picture p;
  p.w = w, p.h = h;
  p.rgb.assign(static_cast<size_t>(w * h * 3), 0);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const float v = std::clamp(f(x, y) * gain, 0.f, 1.f);
      uint8_t* px = &p.rgb[static_cast<size_t>((y * w + x) * 3)];
      px[0] = px[1] = static_cast<uint8_t>(std::lround(255.f * v));
    }
  return formatPicture(p);
}
// Rows on a semitone grid: 25 log rows over 2400 cents, row 12 = the played note, row 12 - n = n semitones up.
constexpr int kSemiRows = 25;
inline int semi(int n) { return 12 - n; }
// Harmonic rows: 16 rows, row 16 - k = harmonic k of the note two octaves down (row 12 = the note).
constexpr int kHarmRows = 16;
inline int harm(int k) { return 16 - k; }
// A small harmonic grid for single-line voices (fewer rows, more level): 8 rows, row 8 - k = harmonic k (row 4 = the
// note; harmonics 4 : 5 : 6 make a just major triad, 8 the octave).
constexpr int kH8Rows = 8;
inline int h8(int k) { return 8 - k; }
// A deterministic hash in 0..1 for scattered pictures.
inline float hash01(int x, int y, int seed) {
  uint32_t h = static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u ^ static_cast<uint32_t>(seed) * 83492791u;
  h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
  return static_cast<float>(h & 0xffffu) / 65535.f;
}

}  // namespace

PluginInfo pixelToneInfo() {
  std::vector<ParamDesc> q = {lin("Frequency span", "", 24, 9600, 7200),
                              lin("Column length", "", 0, 4096, 2048),
                              ParamDesc{"Scale", "", 0, 2, 0, ParamKind::Choice, ParamScale::Linear, {"Log", "Linear", "Harmonics"}},
                              tog("Blue bends pitch", false),
                              tog("Grainy", false),
                              tog("Loop", true),
                              tog("Widen", false),
                              lin("Max rows", "", 3, 999, 23)};
  std::vector<PluginInfo::Preset> presets = {
      {"Sweep", {}},
      {"Slow Harmonics", {{PxScale, 2.f}, {PxLength, 3000.f}, {PxRange, 2400.f}}},
      {"Grain Wash", {{PxGrainy, 1.f}, {PxWiden, 1.f}, {PxLength, 2600.f}}},
  };
  // K-481 bank (2026-12-15): presets with their own pictures. Semitone-grid presets set the span to 2400 cents and
  // 25 rows; harmonic ones use the Harmonics scale on 16 rows. The gain in each picture is its level (Pixel Tone
  // has no volume control), fitted to -13 LUFS on the category phrase.
  using Pv = std::vector<std::pair<int, float>>;
  const Pv semiGrid = {{PxRange, 2400.f}, {PxMaxHeight, 25.f}};
  const Pv harmGrid = {{PxScale, 2.f}, {PxRange, 9600.f}, {PxMaxHeight, 16.f}};
  const Pv h8Grid = {{PxScale, 2.f}, {PxRange, 9600.f}, {PxMaxHeight, 8.f}};
  auto add = [&](const char* name, Pv v, const Pv& grid, std::string pic) {
    v.insert(v.begin(), grid.begin(), grid.end());
    presets.push_back({name, std::move(v), std::move(pic)});
  };
  auto rows = [](std::initializer_list<std::pair<int, float>> rs) {
    return [rs](int, int y) {
      for (const auto& [r, l] : rs)
        if (y == r) return l;
      return 0.f;
    };
  };
  auto decay = [](float per, std::function<float(int, int)> f) { return [per, f](int x, int y) { return f(x, y) * std::pow(per, static_cast<float>(x)); }; };
  // Pad
  add("Major Glow", {{PxLoop, 1.f}, {PxWiden, 1.f}}, semiGrid, drawPicture(1, kSemiRows, 0.590f, rows({{semi(0), 1.f}, {semi(4), 0.8f}, {semi(7), 0.8f}})));
  add("Minor Mist", {{PxLoop, 1.f}, {PxWiden, 1.f}}, semiGrid,
      drawPicture(1, kSemiRows, 0.602f, rows({{semi(0), 1.f}, {semi(3), 0.8f}, {semi(7), 0.8f}, {semi(12), 0.4f}})));
  add("Sus Air", {{PxLoop, 1.f}, {PxWiden, 1.f}, {PxGrainy, 1.f}, {PxLength, 3200.f}}, semiGrid,
      drawPicture(1, kSemiRows, 0.805f, rows({{semi(0), 1.f}, {semi(5), 0.7f}, {semi(7), 0.7f}, {semi(12), 0.5f}})));
  add("Harmonic Tide", {{PxLoop, 1.f}, {PxWiden, 1.f}, {PxLength, 3400.f}}, harmGrid, drawPicture(32, kHarmRows, 0.375f, [](int x, int y) {
        const int k = 16 - y;
        if (k < 2 || k > 12) return 0.f;
        const float c = 4.f + 4.f * std::sin(static_cast<float>(x) * 0.196f);  // the bright harmonic moves up and down
        return std::exp(-0.5f * (k - c) * (k - c) / 2.f) + (k == 4 ? 0.6f : 0.f);
      }));
  // Keys
  add("Seventh Keys", {}, semiGrid, drawPicture(40, kSemiRows, 0.843f, decay(0.93f, rows({{semi(0), 1.f}, {semi(4), 0.8f}, {semi(7), 0.8f}, {semi(10), 0.6f}}))));
  add("Octave Organ", {{PxLoop, 1.f}}, semiGrid, drawPicture(1, kSemiRows, 0.685f, rows({{semi(-12), 0.8f}, {semi(0), 1.f}, {semi(12), 0.6f}})));
  // Pluck
  add("Pixel Pluck", {}, h8Grid, drawPicture(20, kH8Rows, 1.000f, decay(0.87f, rows({{h8(4), 1.f}, {h8(8), 0.5f}}))));
  add("Bright Pixel Pluck", {{PxLength, 1600.f}}, h8Grid,
      drawPicture(18, kH8Rows, 1.000f, decay(0.83f, rows({{h8(4), 1.f}, {h8(6), 0.5f}, {h8(8), 0.7f}}))));
  // Sequence
  add("Rising Steps", {{PxLoop, 1.f}, {PxLength, 1800.f}}, h8Grid, drawPicture(16, kH8Rows, 1.000f, [](int x, int y) {
        static const int seq[4] = {4, 5, 6, 8};
        return y == h8(seq[(x / 4) % 4]) ? (x % 4 == 3 ? 0.3f : 1.f) : 0.f;
      }));
  add("Falling Steps", {{PxLoop, 1.f}, {PxLength, 1800.f}}, h8Grid, drawPicture(16, kH8Rows, 1.000f, [](int x, int y) {
        static const int seq[4] = {8, 6, 5, 4};
        return y == h8(seq[(x / 4) % 4]) ? (x % 4 == 3 ? 0.3f : 1.f) : 0.f;
      }));
  // Lead
  add("Pixel Lead", {{PxLoop, 1.f}}, h8Grid, drawPicture(1, kH8Rows, 0.651f, rows({{h8(4), 1.f}, {h8(8), 0.4f}, {h8(6), 0.2f}})));
  add("Fifth Pixel Lead", {{PxLoop, 1.f}, {PxWiden, 1.f}}, semiGrid, drawPicture(1, kSemiRows, 1.000f, rows({{semi(0), 1.f}, {semi(7), 0.7f}})));
  // Bass
  add("Sub Pixels", {{PxLoop, 1.f}}, h8Grid, drawPicture(1, kH8Rows, 0.999f, rows({{h8(2), 1.f}, {h8(4), 0.6f}})));
  add("Pulse Pixels", {{PxLoop, 1.f}, {PxLength, 1400.f}}, h8Grid, drawPicture(4, kH8Rows, 1.000f, [](int x, int y) {
        return (y == h8(2) || y == h8(4)) ? (x < 2 ? 1.f : 0.3f) * (y == h8(2) ? 1.f : 0.6f) : 0.f;
      }));
  // Bell
  add("Harmonic Bell", {}, harmGrid, drawPicture(60, kHarmRows, 1.000f, decay(0.95f, rows({{harm(4), 1.f}, {harm(11), 0.6f}, {harm(14), 0.45f}}))));
  add("Pixel Chime", {}, harmGrid, drawPicture(48, kHarmRows, 1.000f, decay(0.93f, rows({{harm(8), 1.f}, {harm(12), 0.7f}, {harm(15), 0.5f}}))));
  // Brass & Strings
  add("Pixel Brass", {{PxLength, 2400.f}}, harmGrid, drawPicture(120, kHarmRows, 0.452f, [](int x, int y) {
        const int k = 16 - y;
        if (k < 4 || k > 12) return 0.f;
        const float open = std::min(1.f, static_cast<float>(x) / 8.f);  // the brightness opens over the first columns
        return (k == 4 ? 1.f : 0.7f * std::max(0.f, open - 0.1f * (k - 4)));
      }));
  add("Pixel Strings", {{PxWiden, 1.f}, {PxLength, 2400.f}}, semiGrid, drawPicture(120, kSemiRows, 0.687f, [](int x, int y) {
        const float swell = std::min(1.f, static_cast<float>(x) / 14.f);
        return (y == semi(0) ? 1.f : y == semi(4) || y == semi(7) ? 0.75f : y == semi(12) ? 0.5f : 0.f) * swell;
      }));
  // Texture
  add("Fifth Drone", {{PxLoop, 1.f}, {PxGrainy, 1.f}, {PxWiden, 1.f}}, semiGrid,
      drawPicture(1, kSemiRows, 0.807f, rows({{semi(-12), 1.f}, {semi(-5), 0.7f}, {semi(0), 0.8f}})));
  add("Pixel Scatter", {{PxLoop, 1.f}, {PxWiden, 1.f}, {PxLength, 2200.f}}, semiGrid, drawPicture(48, kSemiRows, 0.590f, [](int x, int y) {
        const float h = hash01(x, y, 7);
        return h > 0.7f ? (h - 0.7f) * 3.3f : 0.f;
      }));
  // FX
  add("Glitch Burst", {{PxGrainy, 1.f}, {PxLength, 800.f}}, semiGrid, drawPicture(40, kSemiRows, 0.928f, [](int x, int y) {
        const float h = hash01(x, y, 31);
        return h > 0.75f ? 1.f - 0.015f * static_cast<float>(x) : 0.f;
      }));
  PluginInfo p{"gl.pixeltone", "Pixel Tone", "Synth", PluginKind::Generator, std::move(q), false, std::move(presets)};
  p.editorWidth = 636;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  return p;
}

std::string pixelToneDefaultData() { return defaultPicture(); }

}  // namespace gl::packs::synths
