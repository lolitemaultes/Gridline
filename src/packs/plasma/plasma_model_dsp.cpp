// Gridline — "plasma" pack: the data model kept in PluginState::data (JSON):
// custom wavetables, drawn LFO shapes and paths, velocity / note graphs, matrix
// curves, LFO point modulation, effect rack layout, arpeggiator and clip banks,
// voice-control sequence, macro names, tuning. Also the point-curve helpers,
// the factory LFO shapes and arpeggiator note orders.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include "../../core/Json.h"
#include "../../core/Platform.h"
#include "plasma.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::plasma {

// ------------------------------------------------------------------ curves
double bendCurve(double t, double c) {
  t = std::clamp(t, 0.0, 1.0);
  if (std::fabs(c) < 1e-6) return t;
  // exponential bend: c > 0 bows upwards (fast start), c < 0 downwards
  const double k = c * 8.0;
  return (1.0 - std::exp(-k * t)) / (1.0 - std::exp(-k));
}

double curveAt(const Curve& c, double x) {
  if (c.empty()) return std::clamp(x, 0.0, 1.0);
  if (x <= c.front().x) return c.front().y;
  for (size_t i = 1; i < c.size(); ++i) {
    const CurvePt& a = c[i - 1];
    const CurvePt& b = c[i];
    if (x <= b.x) {
      const double w = b.x - a.x;
      if (w <= 1e-9) return b.y;
      const double t = bendCurve((x - a.x) / w, b.c);
      return a.y + (b.y - a.y) * t;
    }
  }
  return c.back().y;
}

Curve linearCurve() { return {{0, 0, 0}, {1, 1, 0}}; }

Curve lfoFactoryShape(int shape) {
  switch (shape) {
    case 1: return {{0, 0, 0}, {0.5f, 1, 0}, {1, 0, 0}};                       // triangle
    case 2: return {{0, 0.5f, 0}, {0.25f, 1, 0.45f}, {0.5f, 0.5f, -0.45f}, {0.75f, 0, 0.45f}, {1, 0.5f, -0.45f}};  // sine-ish
    case 3: return {{0, 0, 0}, {1, 1, 0}};                                     // ramp up
    case 4: return {{0, 1, 0}, {1, 0, 0}};                                     // ramp down
    case 5: return {{0, 1, 0}, {0.5f, 1, 0}, {0.5f, 0, 0}, {1, 0, 0}};         // square
    case 6: return {{0, 1, 0}, {0.25f, 1, 0}, {0.25f, 0, 0}, {1, 0, 0}};       // pulse 25
    case 7: return {{0, 1, 0}, {1, 0, 0.7f}};                                  // exp down
    case 8: return {{0, 0, 0}, {1, 1, -0.7f}};                                 // exp up
    case 9: return {{0, 0, 0}, {0.5f, 1, 0.6f}, {1, 0, -0.6f}};                // bounce
    case 10: return {{0, 0, 0}, {0.25f, 0, 0}, {0.25f, 0.333f, 0}, {0.5f, 0.333f, 0}, {0.5f, 0.667f, 0}, {0.75f, 0.667f, 0}, {0.75f, 1, 0}, {1, 1, 0}};
    case 11: {
      Curve c;
      const float v[8] = {0.f, 0.57f, 0.29f, 1.f, 0.14f, 0.71f, 0.43f, 0.86f};
      for (int i = 0; i < 8; ++i) {
        c.push_back({i / 8.f, v[i], 0});
        c.push_back({(i + 1) / 8.f, v[i], 0});
      }
      return c;
    }
    case 12: {
      Curve c;
      for (int i = 0; i < 8; ++i) {
        c.push_back({i / 8.f, i / 7.f, 0});
        c.push_back({(i + 1) / 8.f, i / 7.f, 0});
      }
      return c;
    }
    case 13: return {{0, 0, 0}, {0.5f, 1, 0.5f}, {1, 0, -0.5f}};               // half sine
    case 14: return {{0, 0, 0}, {0.02f, 1, 0}, {1, 0, 0.75f}};                 // pump (sidechain-like)
    case 15: return {{0, 0, 0}, {0.15f, 1, -0.5f}, {1, 0, 0.5f}};
    case 16: return {{0, 1, 0}, {0.5f, 1, 0}, {0.5f, 0, 0}, {1, 0, 0}};        // gate 1/2
    case 17: return {{0, 1, 0}, {0.375f, 1, 0}, {0.375f, 0, 0}, {0.5f, 0, 0}, {0.5f, 1, 0}, {0.875f, 1, 0}, {0.875f, 0, 0}, {1, 0, 0}};
    case 18: {
      Curve c;
      const bool on[8] = {true, false, true, true, false, true, false, true};
      for (int i = 0; i < 8; ++i) {
        const float y = on[i] ? 1.f : 0.f;
        c.push_back({i / 8.f, y, 0});
        c.push_back({(i + 0.85f) / 8.f, y, 0});
        c.push_back({(i + 0.85f) / 8.f, 0, 0});
        c.push_back({(i + 1) / 8.f, 0, 0});
      }
      return c;
    }
    case 19: return {{0, 0.5f, 0}, {0.125f, 1, 0.5f}, {0.375f, 0, 0}, {0.625f, 1, 0}, {0.875f, 0, 0}, {1, 0.5f, -0.5f}};
    case 20: return {{0, 0, 0}, {0.8f, 1, -0.6f}, {1, 0, 0}};                  // shark fin
    case 21: return {{0, 0, 0}, {0.25f, 1, 0.5f}, {0.5f, 0, -0.5f}, {0.75f, 0.6f, 0.5f}, {1, 0, -0.5f}};
    case 22: return {{0, 0.3f, 0}, {0.2f, 0.9f, 0.4f}, {0.45f, 0.1f, -0.4f}, {0.7f, 0.7f, 0.4f}, {1, 0.3f, -0.4f}};
    case 23: return {{0, 0.6f, 0}, {0.25f, 0.6f, 0}, {0.25f, 0.1f, 0}, {0.5f, 0.1f, 0}, {0.5f, 0.9f, 0}, {0.75f, 0.9f, 0}, {0.75f, 0.35f, 0}, {1, 0.35f, 0}};
    default: return {{0, 0, 0}, {0.5f, 1, 0}, {1, 0, 0}};
  }
}

// ------------------------------------------------------------------ base64 (float frames as 16-bit)
namespace {
const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
std::string b64(const std::vector<uint8_t>& in) {
  std::string out;
  out.reserve((in.size() + 2) / 3 * 4);
  size_t i = 0;
  for (; i + 2 < in.size(); i += 3) {
    const uint32_t v = (static_cast<uint32_t>(in[i]) << 16) | (static_cast<uint32_t>(in[i + 1]) << 8) | in[i + 2];
    out += kB64[(v >> 18) & 63];
    out += kB64[(v >> 12) & 63];
    out += kB64[(v >> 6) & 63];
    out += kB64[v & 63];
  }
  if (i < in.size()) {
    uint32_t v = static_cast<uint32_t>(in[i]) << 16;
    if (i + 1 < in.size()) v |= static_cast<uint32_t>(in[i + 1]) << 8;
    out += kB64[(v >> 18) & 63];
    out += kB64[(v >> 12) & 63];
    out += i + 1 < in.size() ? kB64[(v >> 6) & 63] : '=';
    out += '=';
  }
  return out;
}
std::vector<uint8_t> unb64(const std::string& s) {
  std::vector<uint8_t> out;
  out.reserve(s.size() / 4 * 3);
  uint32_t acc = 0;
  int bits = 0;
  for (char c : s) {
    int v;
    if (c >= 'A' && c <= 'Z') v = c - 'A';
    else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
    else if (c >= '0' && c <= '9') v = c - '0' + 52;
    else if (c == '+') v = 62;
    else if (c == '/') v = 63;
    else continue;
    acc = (acc << 6) | static_cast<uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
    }
  }
  return out;
}
std::string framesToText(const std::vector<std::vector<float>>& frames) {
  std::vector<uint8_t> raw;
  raw.reserve(frames.size() * kFrameSize * 2);
  for (const auto& f : frames)
    for (int i = 0; i < kFrameSize; ++i) {
      const float x = i < static_cast<int>(f.size()) ? f[static_cast<size_t>(i)] : 0.f;
      const int v = static_cast<int>(std::lround(std::clamp(x, -1.f, 1.f) * 32767.f));
      const uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(v));
      raw.push_back(static_cast<uint8_t>(u & 0xFF));
      raw.push_back(static_cast<uint8_t>(u >> 8));
    }
  return b64(raw);
}
std::vector<std::vector<float>> framesFromText(const std::string& s) {
  const auto raw = unb64(s);
  const size_t per = kFrameSize * 2;
  const size_t n = std::min<size_t>(raw.size() / per, 256);
  std::vector<std::vector<float>> out(n, std::vector<float>(kFrameSize));
  for (size_t f = 0; f < n; ++f)
    for (size_t i = 0; i < kFrameSize; ++i) {
      const size_t o = f * per + i * 2;
      const int16_t v = static_cast<int16_t>(static_cast<uint16_t>(raw[o] | (raw[o + 1] << 8)));
      out[f][i] = static_cast<float>(v) / 32767.f;
    }
  return out;
}

// ------------------------------------------------------------------ JSON helpers
Json num(double v) { return Json::makeNumber(v); }
Json str(const std::string& v) { return Json::makeString(v); }
Json boolean(bool b) {
  Json j;
  j.type = Json::Type::Bool;
  j.boolean = b;
  return j;
}
bool getBool(const Json& o, const char* k, bool d) {
  const Json* v = o.find(k);
  if (!v) return d;
  if (v->is(Json::Type::Bool)) return v->boolean;
  if (v->is(Json::Type::Number)) return v->number != 0;
  return d;
}
int getInt(const Json& o, const char* k, int d, int lo, int hi) {
  const Json* v = o.find(k);
  if (!v || !v->is(Json::Type::Number)) return d;
  return gl::clampSafe(jsonInt<int>(v->number), lo, hi);
}
float getF(const Json& o, const char* k, float d, float lo, float hi) {
  const Json* v = o.find(k);
  if (!v || !v->is(Json::Type::Number) || !std::isfinite(v->number)) return d;
  return gl::clampSafe(static_cast<float>(v->number), lo, hi);
}

Json curveJson(const Curve& c) {
  Json a = Json::makeArray();
  for (const auto& p : c) {
    a.array.push_back(num(p.x));
    a.array.push_back(num(p.y));
    a.array.push_back(num(p.c));
  }
  return a;
}
Curve curveFrom(const Json* j) {
  Curve c;
  if (!j || !j->is(Json::Type::Array)) return c;
  const size_t n = std::min<size_t>(j->array.size() / 3, 512);
  for (size_t i = 0; i < n; ++i) {
    const auto& x = j->array[i * 3], &y = j->array[i * 3 + 1], &k = j->array[i * 3 + 2];
    if (!x.is(Json::Type::Number) || !y.is(Json::Type::Number) || !k.is(Json::Type::Number)) continue;
    auto fin = [](double v, double lo, double hi) { return std::isfinite(v) ? static_cast<float>(gl::clampSafe(v, lo, hi)) : 0.f; };
    CurvePt p{fin(x.number, 0, 1), fin(y.number, 0, 1), fin(k.number, -1, 1)};
    if (!c.empty() && p.x < c.back().x) p.x = c.back().x;  // keep x sorted
    c.push_back(p);
  }
  return c;
}
Json floats(const std::vector<float>& v) {
  Json a = Json::makeArray();
  for (float f : v) a.array.push_back(num(f));
  return a;
}
std::vector<float> floatsFrom(const Json* j, size_t maxN, float lo, float hi) {
  std::vector<float> v;
  if (!j || !j->is(Json::Type::Array)) return v;
  for (const auto& e : j->array) {
    if (v.size() >= maxN) break;
    if (e.is(Json::Type::Number) && std::isfinite(e.number)) v.push_back(gl::clampSafe(static_cast<float>(e.number), lo, hi));
  }
  return v;
}

// ------------------------------------------------------------------ embedded media
constexpr const char kMediaPrefix[] = "media:";
uint64_t fnv(uint64_t h, const void* p, size_t n) {
  const auto* b = static_cast<const uint8_t*>(p);
  for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}
std::string hex16(uint64_t h) {
  char b[24];
  std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(h));
  return b;
}
std::string addEntry(Model& m, Media e) {
  for (const auto& x : m.media)
    if (x.id == e.id) return kMediaPrefix + e.id;
  m.media.push_back(std::move(e));
  return kMediaPrefix + m.media.back().id;
}
// 32-bit float WAV (keeps levels above full scale).
bool writeFloatWav(const std::string& path, const std::vector<std::vector<float>>& ch, int rate) {
  const uint16_t nc = static_cast<uint16_t>(ch.size());
  const uint32_t frames = static_cast<uint32_t>(ch.empty() ? 0 : ch[0].size());
  std::string out;
  auto u32 = [&](uint32_t v) {
    for (int i = 0; i < 4; ++i) out += static_cast<char>((v >> (8 * i)) & 0xFF);
  };
  auto u16 = [&](uint16_t v) {
    out += static_cast<char>(v & 0xFF);
    out += static_cast<char>(v >> 8);
  };
  const uint32_t data = frames * nc * 4u;
  out += "RIFF";
  u32(36 + data);
  out += "WAVEfmt ";
  u32(16), u16(3), u16(nc), u32(static_cast<uint32_t>(rate)), u32(static_cast<uint32_t>(rate) * nc * 4u), u16(static_cast<uint16_t>(nc * 4)), u16(32);
  out += "data";
  u32(data);
  out.reserve(out.size() + data);
  for (uint32_t i = 0; i < frames; ++i)
    for (uint16_t c = 0; c < nc; ++c) {
      uint32_t u;
      std::memcpy(&u, &ch[c][i], 4);
      u32(u);
    }
  // written under a temporary name, then moved into place (another thread may extract the same entry)
  const std::string tmp = path + ".tmp";
  {
    std::ofstream f(std::filesystem::u8path(tmp), std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(out.data(), static_cast<std::streamsize>(out.size()));
    if (!f) return false;
  }
  std::error_code ec;
  std::filesystem::rename(std::filesystem::u8path(tmp), std::filesystem::u8path(path), ec);
  if (ec) std::filesystem::remove(std::filesystem::u8path(tmp), ec);
  return !ec;
}
}  // namespace

std::string mediaCacheDir() {
  if (const char* e = std::getenv("GRIDLINE_CACHE_DIR"); e && *e) return std::string(e) + "/plasma-media";
  if (const std::string c = platform::cacheRoot(); !c.empty()) return c + "/gridline/plasma-media";
  std::error_code ec;
  return (std::filesystem::temp_directory_path(ec) / "gridline-plasma-media").string();
}

bool isMediaRef(const std::string& ref) { return ref.compare(0, sizeof(kMediaPrefix) - 1, kMediaPrefix) == 0; }

const Media* findMedia(const Model& m, const std::string& ref) {
  if (!isMediaRef(ref)) return nullptr;
  const std::string id = ref.substr(sizeof(kMediaPrefix) - 1);
  for (const auto& e : m.media)
    if (e.id == id) return &e;
  return nullptr;
}

std::string addMedia(Model& m, const std::string& name, int rate, const std::vector<std::vector<float>>& channels) {
  Media e;
  e.name = name;
  e.rate = std::clamp(rate, 1000, 384000);
  e.channels = static_cast<int>(std::clamp<size_t>(channels.size(), 1, 2));
  e.frames = channels.empty() ? 0 : static_cast<int64_t>(channels[0].size());
  float peak = 0;
  for (int c = 0; c < e.channels && c < static_cast<int>(channels.size()); ++c)
    for (float v : channels[static_cast<size_t>(c)])
      if (std::isfinite(v)) peak = std::max(peak, std::fabs(v));
  e.peak = peak > 0 ? peak : 1.f;
  std::vector<uint8_t> raw;
  raw.reserve(static_cast<size_t>(e.frames) * static_cast<size_t>(e.channels) * 2);
  for (int64_t i = 0; i < e.frames; ++i)
    for (int c = 0; c < e.channels; ++c) {
      const auto& ch = channels[static_cast<size_t>(std::min<int>(c, static_cast<int>(channels.size()) - 1))];
      const float x = static_cast<size_t>(i) < ch.size() && std::isfinite(ch[static_cast<size_t>(i)]) ? ch[static_cast<size_t>(i)] / e.peak : 0.f;
      const int v = static_cast<int>(std::lround(std::clamp(x, -1.f, 1.f) * 32767.f));
      const uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(v));
      raw.push_back(static_cast<uint8_t>(u & 0xFF));
      raw.push_back(static_cast<uint8_t>(u >> 8));
    }
  uint64_t h = 1469598103934665603ull;
  h = fnv(h, raw.data(), raw.size());
  h = fnv(h, &e.rate, sizeof e.rate);
  h = fnv(h, &e.channels, sizeof e.channels);
  h = fnv(h, &e.peak, sizeof e.peak);
  e.id = hex16(h);
  e.pcm = b64(raw);
  return addEntry(m, std::move(e));
}

std::string addMediaMap(Model& m, const std::string& name, const std::string& sfzText) {
  Media e;
  e.name = name;
  e.channels = 0;
  e.sfz = sfzText;
  e.id = hex16(fnv(0x9e3779b97f4a7c15ull, sfzText.data(), sfzText.size()));
  return addEntry(m, std::move(e));
}

bool mediaAudio(const Media& e, std::vector<std::vector<float>>& channels) {
  channels.clear();
  if (e.channels < 1 || e.channels > 2 || e.frames <= 0) return false;
  const auto raw = unb64(e.pcm);
  const size_t nc = static_cast<size_t>(e.channels);
  const size_t frames = std::min<size_t>(static_cast<size_t>(e.frames), raw.size() / (2 * nc));
  if (!frames) return false;
  channels.assign(nc, std::vector<float>(frames));
  for (size_t i = 0; i < frames; ++i)
    for (size_t c = 0; c < nc; ++c) {
      const size_t o = (i * nc + c) * 2;
      const int16_t v = static_cast<int16_t>(static_cast<uint16_t>(raw[o] | (raw[o + 1] << 8)));
      channels[c][i] = static_cast<float>(v) / 32767.f * e.peak;
    }
  return true;
}

std::string mediaFile(const Model& m, const std::string& ref) {
  if (!isMediaRef(ref)) return ref;
  const Media* e = findMedia(m, ref);
  if (!e) return "";
  namespace fs = std::filesystem;
  static std::recursive_mutex mu;  // a multisample map extracts its members through this function
  std::lock_guard<std::recursive_mutex> lk(mu);
  const std::string dir = mediaCacheDir();
  std::error_code ec;
  fs::create_directories(fs::u8path(dir), ec);
  if (e->sfz.empty()) {
    const std::string path = dir + "/" + e->id + ".wav";
    if (fs::is_regular_file(fs::u8path(path), ec)) return path;
    std::vector<std::vector<float>> ch;
    if (!mediaAudio(*e, ch) || !writeFloatWav(path, ch, e->rate)) return "";
    return path;
  }
  // multisample map: its samples first, then the map with their file names
  std::string text = e->sfz;
  for (size_t at = text.find(kMediaPrefix); at != std::string::npos; at = text.find(kMediaPrefix, at)) {
    const size_t idAt = at + sizeof(kMediaPrefix) - 1;
    const std::string id = text.substr(idAt, 16);
    const std::string file = mediaFile(m, kMediaPrefix + id);
    // the map refers to its samples by file name (they sit next to it)
    const std::string name = file.empty() ? id + ".missing" : fs::u8path(file).filename().u8string();
    text.replace(at, sizeof(kMediaPrefix) - 1 + id.size(), name);
    at += name.size();
  }
  const std::string path = dir + "/" + e->id + ".sfz";
  if (fs::is_regular_file(fs::u8path(path), ec)) return path;
  const std::string tmp = path + ".tmp";
  {
    std::ofstream f(fs::u8path(tmp), std::ios::binary | std::ios::trunc);
    if (!f) return "";
    f << text;
  }
  fs::rename(fs::u8path(tmp), fs::u8path(path), ec);
  return ec ? "" : path;
}

// ------------------------------------------------------------------ model
Model defaultModel() {
  Model m;
  for (auto& p : m.fxProxy) p.fill(-1);
  for (int i = 0; i < kMacros; ++i) m.macroName[static_cast<size_t>(i)] = "Macro " + std::to_string(i + 1);
  for (auto& a : m.arp) {
    a.shape = ArpUp;
    a.rate = 7;  // 1/16
  }
  for (size_t i = 0; i < m.arp.size(); ++i) m.arp[i].name = "Arp " + std::to_string(i + 1);
  for (size_t i = 0; i < m.clip.size(); ++i) m.clip[i].name = "Clip " + std::to_string(i + 1);
  return m;
}

std::string dataForPreset(const std::string& preset, const std::string& current) {
  std::array<int, kFxSlots> marks{};
  if (!preset.empty()) {
    Model p = defaultModel();
    if (!modelFromData(preset, p)) return preset;
    for (size_t s = 0; s < marks.size(); ++s) marks[s] = p.fxExtra[s].v, p.fxExtra[s].v = 0;
    if (modelToData(p) != modelToData(defaultModel())) return preset;  // it has data of its own
  }
  if (current.empty()) return preset;
  Model m = defaultModel();
  if (!modelFromData(current, m)) return preset;
  bool same = true;
  for (size_t s = 0; s < marks.size(); ++s) same = same && m.fxExtra[s].v == marks[s], m.fxExtra[s].v = marks[s];
  return same ? current : modelToData(m);
}

std::string modelToData(const Model& m) {
  Json r = Json::makeObject();
  r.object["plasma"] = num(1);
  Json oscs = Json::makeArray();
  for (const auto& o : m.osc) {
    Json j = Json::makeObject();
    if (!o.table.empty()) j.object["table"] = str(o.table);
    if (!o.tableName.empty()) j.object["tableName"] = str(o.tableName);
    if (!o.frames.empty()) j.object["frames"] = str(framesToText(o.frames));
    if (!o.sample.empty()) j.object["sample"] = str(o.sample);
    if (!o.sfz.empty()) j.object["sfz"] = str(o.sfz);
    if (!o.slices.empty()) j.object["slices"] = floats(o.slices);
    if (o.sliceKey) j.object["sliceKey"] = boolean(true);
    if (o.sliceRoot >= 0) j.object["sliceRoot"] = num(o.sliceRoot);
    if (o.scanRange > 0) j.object["scanRange"] = num(o.scanRange);
    if (o.manualPos) j.object["manualPos"] = boolean(true);
    if (o.hasSpecFlex) j.object["specFlex"] = boolean(true);
    if (o.velTrackOv) j.object["velTrackOv"] = boolean(true);
    if (o.scanBpmRate) j.object["scanBpmRate"] = boolean(true);
    if (o.pitchSource != 3) j.object["pitchSource"] = num(o.pitchSource);
    Json rm = Json::makeArray();
    bool any = false;
    for (const auto& c : o.remap) {
      rm.array.push_back(curveJson(c));
      any = any || !c.empty();
    }
    if (any) j.object["remap"] = rm;
    oscs.array.push_back(j);
  }
  r.object["osc"] = oscs;
  if (m.subKeyMin != 0) r.object["subKeyMin"] = num(m.subKeyMin);
  if (m.subKeyMax != 127) r.object["subKeyMax"] = num(m.subKeyMax);
  if (m.subVelMin != 0) r.object["subVelMin"] = num(m.subVelMin);
  if (m.subVelMax != 127) r.object["subVelMax"] = num(m.subVelMax);
  auto pzBankJson = [&](const PzBank& b) {
    Json bj = Json::makeObject();
    bj.object["has"] = boolean(b.has);
    if (b.has) {
      Json sls = Json::makeArray();
      for (const auto& s : b.slots) {
        Json sj = Json::makeObject();
        Json ty = Json::makeArray(), fp = Json::makeArray(), fz = Json::makeArray(), qp = Json::makeArray(), qz = Json::makeArray();
        for (int k = 0; k < 8; ++k) {
          ty.array.push_back(num(s.types[static_cast<size_t>(k)]));
          fp.array.push_back(num(s.fp[static_cast<size_t>(k)]));
          fz.array.push_back(num(s.fz[static_cast<size_t>(k)]));
          qp.array.push_back(num(s.qp[static_cast<size_t>(k)]));
          qz.array.push_back(num(s.qz[static_cast<size_t>(k)]));
        }
        sj.object["t"] = ty;
        sj.object["fp"] = fp;
        sj.object["fz"] = fz;
        sj.object["qp"] = qp;
        sj.object["qz"] = qz;
        sj.object["g"] = num(s.gain);
        sls.array.push_back(sj);
      }
      bj.object["slots"] = sls;
    }
    return bj;
  };
  bool anyPz = false;
  for (const auto& b : m.pz) anyPz = anyPz || b.has;
  if (anyPz) {
    Json pza = Json::makeArray();
    for (const auto& b : m.pz) pza.array.push_back(pzBankJson(b));
    r.object["pz"] = pza;
  }
  if (!m.noiseFile.empty()) r.object["noiseFile"] = str(m.noiseFile);
  Json lfos = Json::makeArray();
  for (const auto& l : m.lfo) {
    Json j = Json::makeObject();
    if (!l.pts.empty()) j.object["pts"] = curveJson(l.pts);
    if (l.loop >= 0) j.object["loop"] = num(l.loop);
    if (!l.path.empty()) j.object["path"] = curveJson(l.path);
    if (!l.pathX.empty()) j.object["pathX"] = floats(l.pathX);
    if (l.pathOpen) j.object["pathOpen"] = boolean(true);
    if (!l.name.empty()) j.object["name"] = str(l.name);
    lfos.array.push_back(j);
  }
  r.object["lfo"] = lfos;
  if (!m.velo.empty()) r.object["velo"] = curveJson(m.velo);
  if (!m.note.empty()) r.object["note"] = curveJson(m.note);
  Json mc = Json::makeObject();
  for (int s = 0; s < kModSlots; ++s) {
    if (!m.modCurve[static_cast<size_t>(s)].empty()) mc.object["c" + std::to_string(s)] = curveJson(m.modCurve[static_cast<size_t>(s)]);
    if (!m.auxCurve[static_cast<size_t>(s)].empty()) mc.object["a" + std::to_string(s)] = curveJson(m.auxCurve[static_cast<size_t>(s)]);
  }
  if (!mc.object.empty()) r.object["modCurves"] = mc;
  if (!m.busLinks.empty()) {
    Json a = Json::makeArray();
    for (const auto& b : m.busLinks) {
      Json j = Json::makeObject();
      j.object["lfo"] = num(b.lfo);
      j.object["pt"] = num(b.point);
      j.object["axis"] = num(b.axis);
      j.object["bus"] = num(b.bus);
      j.object["depth"] = num(b.depth);
      a.array.push_back(j);
    }
    r.object["busLinks"] = a;
  }
  Json fx = Json::makeArray();
  for (const auto& n : m.fx) {
    Json j = Json::makeObject();
    j.object["slot"] = num(n.slot);
    j.object["rack"] = num(n.rack);
    if (n.parent >= 0) {
      j.object["parent"] = num(n.parent);
      j.object["band"] = num(n.band);
    }
    fx.array.push_back(j);
  }
  r.object["fx"] = fx;
  Json fe = Json::makeObject();
  for (int s = 0; s < kFxSlots; ++s) {
    const FxExtra& e = m.fxExtra[static_cast<size_t>(s)];
    if (e.ir.empty() && e.shapeA.empty() && e.shapeB.empty() && !e.pz.has && !e.hasHyperPh && e.v < 2) continue;
    Json j = Json::makeObject();
    if (!e.ir.empty()) j.object["ir"] = str(e.ir);
    if (!e.shapeA.empty()) j.object["shapeA"] = curveJson(e.shapeA);
    if (!e.shapeB.empty()) j.object["shapeB"] = curveJson(e.shapeB);
    if (e.pz.has) j.object["pz"] = pzBankJson(e.pz);
    if (e.v >= 2) j.object["v"] = num(e.v);
    if (e.hasHyperPh) {
      Json hp = Json::makeArray();
      for (int ch = 0; ch < 2; ++ch)
        for (int v = 0; v < 7; ++v) hp.array.push_back(num(e.hyperPh[static_cast<size_t>(ch)][static_cast<size_t>(v)]));
      j.object["hyperPh"] = std::move(hp);
    }
    fe.object[std::to_string(s)] = j;
  }
  if (!fe.object.empty()) r.object["fxExtra"] = fe;
  Json px = Json::makeArray();
  bool anyProxy = false;
  for (const auto& rack : m.fxProxy) {
    Json a = Json::makeArray();
    for (int v : rack) {
      a.array.push_back(num(v));
      anyProxy = anyProxy || v >= 0;
    }
    px.array.push_back(a);
  }
  if (anyProxy) r.object["fxProxy"] = px;
  Json arps = Json::makeArray();
  for (const auto& a : m.arp) {
    Json j = Json::makeObject();
    j.object["shape"] = num(a.shape);
    j.object["rate"] = num(a.rate);
    j.object["hz"] = num(a.hz);
    j.object["bpm"] = boolean(a.bpm);
    j.object["trip"] = boolean(a.trip);
    j.object["dot"] = boolean(a.dot);
    j.object["shift"] = num(a.shift);
    j.object["range"] = num(a.range);
    j.object["rangeShape"] = num(a.rangeShape);
    j.object["latch"] = boolean(a.latch);
    j.object["thru"] = boolean(a.thru);
    j.object["offset"] = num(a.offset);
    j.object["repeats"] = num(a.repeats);
    j.object["gate"] = num(a.gate);
    j.object["chance"] = num(a.chance);
    j.object["chancePre"] = boolean(a.chancePre);
    j.object["rtLaunch"] = boolean(a.retrigLaunch);
    if (a.srcGrid) j.object["srcGrid"] = boolean(true);
    j.object["rtRate"] = boolean(a.retrigRate);
    j.object["rtNote"] = boolean(a.retrigNote);
    j.object["rtFirst"] = boolean(a.retrigFirst);
    j.object["rtDiv"] = num(a.retrigDiv);
    j.object["velo"] = boolean(a.velo);
    j.object["veloRetrig"] = boolean(a.veloRetrig);
    j.object["veloDecay"] = num(a.veloDecay);
    j.object["veloTarget"] = num(a.veloTarget);
    if (!a.steps.empty()) {
      Json st = Json::makeArray();
      for (const auto& s : a.steps) {
        Json e = Json::makeArray();
        e.array = {num(s.time), num(s.len), num(s.row), num(s.vel), num(s.accent ? 1 : 0), num(s.strum)};
        st.array.push_back(e);
      }
      j.object["steps"] = st;
    }
    j.object["patBeats"] = num(a.patternBeats);
    j.object["patMode"] = num(a.patMode);
    j.object["stepMode"] = num(a.stepMode);
    j.object["wrap"] = num(a.wrap);
    j.object["wrapPitch"] = num(a.wrapPitch);
    j.object["rangeWrap"] = num(a.rangeWrap);
    if (a.phantomNote != 60) j.object["phantomNote"] = num(a.phantomNote);
    if (a.stepAction != 0) j.object["stepAction"] = num(a.stepAction);
    j.object["patTime"] = num(a.patTime);
    j.object["name"] = str(a.name);
    arps.array.push_back(j);
  }
  r.object["arp"] = arps;
  r.object["arpActive"] = num(m.arpActive);
  r.object["arpQuant"] = num(m.arpLaunchQuant);
  if (m.arpKeyMin != 0) r.object["arpKeyMin"] = num(m.arpKeyMin);
  if (m.arpKeyMax != 127) r.object["arpKeyMax"] = num(m.arpKeyMax);
  Json clips = Json::makeArray();
  for (const auto& c : m.clip) {
    Json j = Json::makeObject();
    Json notes = Json::makeArray();
    for (const auto& n : c.notes) {
      Json e = Json::makeArray();
      e.array = {num(n.start), num(n.len), num(n.key), num(n.vel), num(n.mute ? 1 : 0)};
      if (!n.plain())
        for (float a : {n.chance, n.octCh, n.oct, n.semiCh, n.semi, n.velRand, n.relVel}) e.array.push_back(num(a));
      notes.array.push_back(e);
    }
    j.object["notes"] = notes;
    Json ne = Json::makeObject();
    for (size_t ni = 0; ni < c.notes.size(); ++ni) {
      const auto& n = c.notes[ni];
      if (n.exprGain.empty() && n.exprPitch.empty()) continue;
      Json e = Json::makeObject();
      auto writePairs = [](const std::vector<std::pair<float, float>>& v) {
        Json a = Json::makeArray();
        for (const auto& p : v) a.array.push_back(num(p.first)), a.array.push_back(num(p.second));
        return a;
      };
      if (!n.exprGain.empty()) e.object["g"] = writePairs(n.exprGain);
      if (!n.exprPitch.empty()) e.object["p"] = writePairs(n.exprPitch);
      ne.object[std::to_string(ni)] = std::move(e);
    }
    if (!ne.object.empty()) j.object["noteExpr"] = std::move(ne);
    if (!c.lanes.empty()) {
      Json lanes = Json::makeArray();
      for (const auto& l : c.lanes) {
        Json e = Json::makeObject();
        e.object["target"] = num(l.target);
        Json pts = Json::makeArray();
        for (const auto& p : l.pts) {
          pts.array.push_back(num(p.first));
          pts.array.push_back(num(p.second));
        }
        e.object["pts"] = pts;
        lanes.array.push_back(e);
      }
      j.object["lanes"] = lanes;
    }
    j.object["len"] = num(c.lengthBeats);
    j.object["span"] = num(c.span);
    j.object["transpose"] = num(c.transpose);
    j.object["mode"] = num(c.mode);
    j.object["modeTime"] = num(c.modeTime);
    j.object["rate"] = num(c.rate);
    j.object["bpm"] = boolean(c.bpm);
    j.object["trip"] = boolean(c.trip);
    j.object["dot"] = boolean(c.dot);
    j.object["quant"] = num(c.launchQuant);
    j.object["retrig"] = boolean(c.retrig);
    j.object["veloTrig"] = boolean(c.veloTrig);
    j.object["noteGate"] = boolean(c.noteGate);
    j.object["startOffset"] = num(c.startOffset);
    if (c.srcSpan) j.object["srcSpan"] = boolean(true);
    j.object["name"] = str(c.name);
    clips.array.push_back(j);
  }
  r.object["clip"] = clips;
  r.object["clipActive"] = num(m.clipActive);
  r.object["clipPoly"] = boolean(m.clipPoly);
  if (m.clipRun) r.object["clipRun"] = num(static_cast<double>(m.clipRun));
  if (m.clipSpan >= 0) r.object["clipSpan"] = num(m.clipSpan);
  Json vs = Json::makeArray();
  for (const auto& s : m.voiceSeq) {
    Json e = Json::makeArray();
    e.array = {num(s.pan), num(s.detune), num(s.cutoff), num(s.env), num(s.mod1), num(s.mod2)};
    vs.array.push_back(e);
  }
  r.object["voiceSeq"] = vs;
  Json mn = Json::makeArray();
  for (const auto& n : m.macroName) mn.array.push_back(str(n));
  r.object["macroNames"] = mn;
  if (!m.patchPos.empty()) {
    Json pp = Json::makeArray();
    for (const auto& [id, xy] : m.patchPos) {
      Json e = Json::makeArray();
      e.array = {num(id), num(xy[0]), num(xy[1])};
      pp.array.push_back(e);
    }
    r.object["patchPos"] = pp;
  }
  if (!m.tuning.empty()) {
    r.object["tuning"] = str(m.tuning);
    r.object["tuningName"] = str(m.tuningName);
  }
  if (!m.presetName.empty()) r.object["name"] = str(m.presetName);
  if (!m.author.empty()) r.object["author"] = str(m.author);
  if (!m.description.empty()) r.object["description"] = str(m.description);
  if (!m.tags.empty()) {
    Json t = Json::makeArray();
    for (const auto& s : m.tags) t.array.push_back(str(s));
    r.object["tags"] = t;
  }
  if (!m.openFormat.empty()) {
    Json o = Json::makeObject();
    o.object["format"] = str(m.openFormat);
    Json notes = Json::makeArray(), missing = Json::makeArray();
    for (const auto& s : m.openNotes) notes.array.push_back(str(s));
    for (const auto& s : m.openMissing) missing.array.push_back(str(s));
    o.object["notes"] = notes;
    o.object["missing"] = missing;
    r.object["openReport"] = o;
  }
  r.object["mpeXYZ"] = boolean(m.mpeXYZtoMacros);
  r.object["mpeYZ"] = boolean(m.mpeYZtoMacros);
  r.object["mpeYWheel"] = boolean(m.mpeYtoModWheel);
  r.object["mpeBendX"] = boolean(m.mpeBendToX);
  r.object["lockFx"] = boolean(m.lockFx);
  if (!m.media.empty()) {
    // only what the sound still uses (a replaced sample leaves its entry behind)
    std::string refs;
    for (const auto& o : m.osc) refs += o.sample + "\n" + o.sfz + "\n";
    refs += m.noiseFile + "\n";
    for (const auto& e : m.fxExtra) refs += e.ir + "\n";
    for (const auto& e : m.media)
      if (!e.sfz.empty() && refs.find(kMediaPrefix + e.id) != std::string::npos) refs += e.sfz;
    Json md = Json::makeArray();
    for (const auto& e : m.media) {
      if (refs.find(kMediaPrefix + e.id) == std::string::npos) continue;
      Json j = Json::makeObject();
      j.object["id"] = str(e.id);
      if (!e.name.empty()) j.object["name"] = str(e.name);
      if (!e.sfz.empty()) {
        j.object["sfz"] = str(e.sfz);
      } else {
        j.object["rate"] = num(e.rate);
        j.object["channels"] = num(e.channels);
        j.object["frames"] = num(static_cast<double>(e.frames));
        j.object["peak"] = num(e.peak);
        j.object["pcm"] = str(e.pcm);
      }
      md.array.push_back(std::move(j));
    }
    r.object["media"] = std::move(md);
  }
  if (m.vital.active) {
    const VitalState& v = m.vital;
    Json vj = Json::makeObject();
    vj.object["active"] = boolean(true);
    if (v.velocityTrack != 0.f) vj.object["velTrack"] = num(v.velocityTrack);
    if (v.sampleBounce) vj.object["smpBounce"] = boolean(true);
    if (v.sampleDualFull) vj.object["smpDual"] = boolean(true);
    Json vo = Json::makeArray();
    for (const auto& o : v.osc) {
      Json j = Json::makeObject();
      j.object["dt"] = num(o.distType), j.object["da"] = num(o.distAmount), j.object["dp"] = num(o.distPhase), j.object["ds"] = num(o.distSpread);
      j.object["st"] = num(o.specType), j.object["sa"] = num(o.specAmount), j.object["ss"] = num(o.specSpread);
      j.object["detP"] = num(o.detunePower), j.object["stk"] = num(o.stackStyle);
      if (o.dualFullSend) j.object["dual"] = boolean(true);
      if (o.randPhaseVital) j.object["rpv"] = boolean(true);
      vo.array.push_back(std::move(j));
    }
    vj.object["osc"] = std::move(vo);
    auto filtJson = [](const VitalFiltExt& f) {
      Json j = Json::makeObject();
      j.object["on"] = boolean(f.active);
      j.object["m"] = num(f.model), j.object["s"] = num(f.style);
      j.object["bl"] = num(f.blend), j.object["bt"] = num(f.blendTranspose);
      j.object["kt"] = num(f.keytrack), j.object["dr"] = num(f.driveDb);
      j.object["fx"] = num(f.formantX), j.object["fy"] = num(f.formantY);
      j.object["ft"] = num(f.formantTranspose), j.object["fr"] = num(f.formantRes), j.object["fs"] = num(f.formantSpread);
      return j;
    };
    Json vf = Json::makeArray();
    for (const auto& f : v.filt) vf.array.push_back(filtJson(f));
    vj.object["filt"] = std::move(vf);
    if (v.filtFx.active) vj.object["filtFx"] = filtJson(v.filtFx);
    Json ve = Json::makeArray();
    for (const auto& e : v.env) {
      Json j = Json::makeObject();
      j.object["dl"] = num(e.delay), j.object["ap"] = num(e.atkPower), j.object["dp"] = num(e.decPower), j.object["rp"] = num(e.relPower);
      j.object["a"] = num(e.attack), j.object["h"] = num(e.hold), j.object["d"] = num(e.decay), j.object["s"] = num(e.sustain), j.object["r"] = num(e.release);
      ve.array.push_back(std::move(j));
    }
    vj.object["env"] = std::move(ve);
    Json vl = Json::makeArray();
    for (const auto& l : v.lfo) {
      Json j = Json::makeObject();
      if (l.smoothCurve) j.object["sc"] = boolean(true);
      if (l.stereo != 0.f) j.object["st"] = num(l.stereo);
      if (l.smoothTime != 0.f) j.object["smt"] = num(l.smoothTime);
      if (l.syncMode != 0) j.object["sm"] = num(l.syncMode);
      if (l.keytrackSemi != 0.f) j.object["ks"] = num(l.keytrackSemi);
      if (!l.powers.empty()) j.object["pw"] = floats(l.powers);
      vl.array.push_back(std::move(j));
    }
    vj.object["lfo"] = std::move(vl);
    Json vr = Json::makeArray();
    for (const auto& rr : v.rand) {
      Json j = Json::makeObject();
      j.object["st"] = num(rr.style), j.object["f"] = num(rr.freqHz), j.object["tb"] = num(rr.tempoBeats);
      j.object["sy"] = num(rr.sync), j.object["syt"] = num(rr.syncType);
      if (rr.stereo) j.object["ste"] = boolean(true);
      if (rr.keytrackSemi != 0.f) j.object["ks"] = num(rr.keytrackSemi);
      vr.array.push_back(std::move(j));
    }
    vj.object["rand"] = std::move(vr);
    Json vm = Json::makeObject();
    for (int s = 0; s < kModSlots; ++s) {
      const auto& md = v.mod[static_cast<size_t>(s)];
      if (md.power == 0.f && !md.stereo && md.vitalSrc == 0 && md.vitalDest == 0) continue;
      Json j = Json::makeObject();
      if (md.power != 0.f) j.object["p"] = num(md.power);
      if (md.stereo) j.object["st"] = boolean(true);
      if (md.vitalSrc != 0) j.object["vs"] = num(md.vitalSrc);
      if (md.vitalDest != 0) j.object["vd"] = num(md.vitalDest), j.object["sp"] = num(md.vitalSpan);
      vm.object[std::to_string(s)] = std::move(j);
    }
    if (!vm.object.empty()) vj.object["mod"] = std::move(vm);
    if (v.comp.active) {
      Json j = Json::makeObject();
      j.object["eb"] = num(v.comp.enabledBands), j.object["a"] = num(v.comp.attack), j.object["r"] = num(v.comp.release), j.object["m"] = num(v.comp.mix);
      j.object["ut"] = floats({v.comp.upperThresh[0], v.comp.upperThresh[1], v.comp.upperThresh[2]});
      j.object["lt"] = floats({v.comp.lowerThresh[0], v.comp.lowerThresh[1], v.comp.lowerThresh[2]});
      j.object["ur"] = floats({v.comp.upperRatio[0], v.comp.upperRatio[1], v.comp.upperRatio[2]});
      j.object["lr"] = floats({v.comp.lowerRatio[0], v.comp.lowerRatio[1], v.comp.lowerRatio[2]});
      j.object["g"] = floats({v.comp.gainDb[0], v.comp.gainDb[1], v.comp.gainDb[2]});
      vj.object["comp"] = std::move(j);
    }
    if (v.eq.active) {
      Json j = Json::makeObject();
      j.object["lf"] = num(v.eq.lowHz), j.object["lg"] = num(v.eq.lowGainDb), j.object["lr"] = num(v.eq.lowReso), j.object["lm"] = num(v.eq.lowMode);
      j.object["bf"] = num(v.eq.bandHz), j.object["bg"] = num(v.eq.bandGainDb), j.object["br"] = num(v.eq.bandReso), j.object["bm"] = num(v.eq.bandMode);
      j.object["hf"] = num(v.eq.highHz), j.object["hg"] = num(v.eq.highGainDb), j.object["hr"] = num(v.eq.highReso), j.object["hm"] = num(v.eq.highMode);
      vj.object["eq"] = std::move(j);
    }
    if (v.dist.active) {
      Json j = Json::makeObject();
      j.object["t"] = num(v.dist.type), j.object["dr"] = num(v.dist.driveDb), j.object["m"] = num(v.dist.mix);
      j.object["fo"] = num(v.dist.filtOrder), j.object["fc"] = num(v.dist.filtCutoffHz), j.object["fr"] = num(v.dist.filtReso), j.object["fb"] = num(v.dist.filtBlend);
      vj.object["dist"] = std::move(j);
    }
    if (v.delay.active) {
      Json j = Json::makeObject();
      j.object["s"] = num(v.delay.style), j.object["fb"] = num(v.delay.feedback), j.object["fc"] = num(v.delay.cutoffHz), j.object["sp"] = num(v.delay.spread);
      vj.object["delay"] = std::move(j);
    }
    if (v.chorus.active) {
      Json j = Json::makeObject();
      j.object["v"] = num(v.chorus.voices), j.object["fb"] = num(v.chorus.feedback), j.object["fc"] = num(v.chorus.cutoffHz), j.object["sp"] = num(v.chorus.spread);
      vj.object["chorus"] = std::move(j);
    }
    if (v.flanger.active) {
      Json j = Json::makeObject();
      j.object["c"] = num(v.flanger.centerHz), j.object["fb"] = num(v.flanger.feedback);
      vj.object["flanger"] = std::move(j);
    }
    r.object["vital"] = std::move(vj);
  }
  return jsonStringify(r, 0);
}

bool modelFromData(const std::string& data, Model& m) {
  m = defaultModel();
  if (data.empty() || data[0] != '{') return false;
  Json r;
  if (!jsonParse(data, r) || !r.is(Json::Type::Object) || !r.find("plasma")) return false;
  if (const Json* oscs = r.find("osc"); oscs && oscs->is(Json::Type::Array)) {
    for (size_t i = 0; i < std::min<size_t>(oscs->array.size(), kOscs); ++i) {
      const Json& j = oscs->array[i];
      if (!j.is(Json::Type::Object)) continue;
      OscData& o = m.osc[i];
      o.table = j.text("table");
      o.tableName = j.text("tableName");
      if (const Json* f = j.find("frames"); f && f->is(Json::Type::String)) o.frames = framesFromText(f->str);
      o.sample = j.text("sample");
      o.sfz = j.text("sfz");
      o.slices = floatsFrom(j.find("slices"), 256, 0, 1);
      std::sort(o.slices.begin(), o.slices.end());
      o.sliceKey = getBool(j, "sliceKey", false);
      o.sliceRoot = getInt(j, "sliceRoot", -1, -1, 127);
      o.scanRange = getInt(j, "scanRange", 0, 0, 2);
      o.manualPos = getBool(j, "manualPos", false);
      o.hasSpecFlex = getBool(j, "specFlex", false);
      o.velTrackOv = getBool(j, "velTrackOv", false);
      o.scanBpmRate = getBool(j, "scanBpmRate", false);
      o.pitchSource = getInt(j, "pitchSource", 3, 0, 4);
      if (const Json* rm = j.find("remap"); rm && rm->is(Json::Type::Array))
        for (size_t k = 0; k < std::min<size_t>(rm->array.size(), 4); ++k) o.remap[k] = curveFrom(&rm->array[k]);
    }
  }
  m.subKeyMin = getInt(r, "subKeyMin", 0, 0, 127);
  m.subKeyMax = getInt(r, "subKeyMax", 127, 0, 127);
  m.subVelMin = getInt(r, "subVelMin", 0, 0, 127);
  m.subVelMax = getInt(r, "subVelMax", 127, 0, 127);
  if (const Json* pza = r.find("pz"); pza && pza->is(Json::Type::Array)) {
    for (size_t f = 0; f < std::min<size_t>(pza->array.size(), kFilters); ++f) {
      const Json& bj = pza->array[f];
      if (!bj.is(Json::Type::Object) || !getBool(bj, "has", false)) continue;
      PzBank& bank = m.pz[f];
      bank.has = true;
      if (const Json* sls = bj.find("slots"); sls && sls->is(Json::Type::Array)) {
        for (size_t s = 0; s < std::min<size_t>(sls->array.size(), 4); ++s) {
          const Json& sj = sls->array[s];
          if (!sj.is(Json::Type::Object)) continue;
          PzSlot& sl = bank.slots[s];
          sl.gain = getF(sj, "g", 0.5f, 0.f, 1.f);
          auto readArr = [&](const char* key, std::array<float, 8>& dst) {
            if (const Json* a = sj.find(key); a && a->is(Json::Type::Array))
              for (size_t k = 0; k < std::min<size_t>(a->array.size(), 8); ++k)
                if (a->array[k].is(Json::Type::Number) && std::isfinite(a->array[k].number))
                  dst[k] = static_cast<float>(std::clamp(a->array[k].number, 0.0, 1.0));
          };
          readArr("fp", sl.fp);
          readArr("fz", sl.fz);
          readArr("qp", sl.qp);
          readArr("qz", sl.qz);
          if (const Json* a = sj.find("t"); a && a->is(Json::Type::Array))
            for (size_t k = 0; k < std::min<size_t>(a->array.size(), 8); ++k)
              if (a->array[k].is(Json::Type::Number) && std::isfinite(a->array[k].number))
                sl.types[k] = static_cast<uint8_t>(std::clamp(jsonInt<int>(a->array[k].number), 0, 15));
        }
      }
    }
  }
  m.noiseFile = r.text("noiseFile");
  if (const Json* lfos = r.find("lfo"); lfos && lfos->is(Json::Type::Array)) {
    for (size_t i = 0; i < std::min<size_t>(lfos->array.size(), kLfos); ++i) {
      const Json& j = lfos->array[i];
      if (!j.is(Json::Type::Object)) continue;
      LfoData& l = m.lfo[i];
      l.pts = curveFrom(j.find("pts"));
      l.loop = getInt(j, "loop", -1, -1, 511);
      if (l.loop >= static_cast<int>(l.pts.size())) l.loop = -1;
      l.path = curveFrom(j.find("path"));
      l.pathX = floatsFrom(j.find("pathX"), 512, 0, 1);
      l.pathOpen = getBool(j, "pathOpen", false);
      l.name = j.text("name");
    }
  }
  m.velo = curveFrom(r.find("velo"));
  m.note = curveFrom(r.find("note"));
  if (const Json* mc = r.find("modCurves"); mc && mc->is(Json::Type::Object))
    for (int s = 0; s < kModSlots; ++s) {
      m.modCurve[static_cast<size_t>(s)] = curveFrom(mc->find("c" + std::to_string(s)));
      m.auxCurve[static_cast<size_t>(s)] = curveFrom(mc->find("a" + std::to_string(s)));
    }
  if (const Json* bl = r.find("busLinks"); bl && bl->is(Json::Type::Array))
    for (const auto& j : bl->array) {
      if (!j.is(Json::Type::Object) || m.busLinks.size() >= 256) continue;
      BusLink b;
      b.lfo = getInt(j, "lfo", 0, 0, kLfos - 1);
      b.point = getInt(j, "pt", 0, 0, 511);
      b.axis = getInt(j, "axis", 1, 0, 5);
      b.bus = getInt(j, "bus", 0, 0, kLfoBusses - 1);
      b.depth = getF(j, "depth", 1, -1, 1);
      m.busLinks.push_back(b);
    }
  if (const Json* fx = r.find("fx"); fx && fx->is(Json::Type::Array)) {
    std::array<bool, kFxSlots> seen{};
    for (const auto& j : fx->array) {
      if (!j.is(Json::Type::Object)) continue;
      FxNode n;
      n.slot = getInt(j, "slot", -1, -1, kFxSlots - 1);
      if (n.slot < 0 || seen[static_cast<size_t>(n.slot)]) continue;
      seen[static_cast<size_t>(n.slot)] = true;
      n.rack = getInt(j, "rack", 0, 0, 2);
      n.parent = getInt(j, "parent", -1, -1, kFxSlots - 1);
      if (n.parent == n.slot) n.parent = -1;
      n.band = getInt(j, "band", 0, 0, 2);
      m.fx.push_back(n);
    }
  }
  if (const Json* fe = r.find("fxExtra"); fe && fe->is(Json::Type::Object))
    for (int s = 0; s < kFxSlots; ++s) {
      const Json* j = fe->find(std::to_string(s));
      if (!j || !j->is(Json::Type::Object)) continue;
      FxExtra& e = m.fxExtra[static_cast<size_t>(s)];
      e.ir = j->text("ir");
      e.v = std::clamp(static_cast<int>(j->num("v", 0)), 0, 99);
      e.shapeA = curveFrom(j->find("shapeA"));
      e.shapeB = curveFrom(j->find("shapeB"));
      if (const Json* bj = j->find("pz"); bj && bj->is(Json::Type::Object) && getBool(*bj, "has", false)) {
        e.pz.has = true;
        if (const Json* sls = bj->find("slots"); sls && sls->is(Json::Type::Array)) {
          for (size_t si = 0; si < std::min<size_t>(sls->array.size(), 4); ++si) {
            const Json& sj = sls->array[si];
            if (!sj.is(Json::Type::Object)) continue;
            PzSlot& sl = e.pz.slots[si];
            sl.gain = getF(sj, "g", 0.5f, 0.f, 1.f);
            auto readArr = [&](const char* key, std::array<float, 8>& dst) {
              if (const Json* a = sj.find(key); a && a->is(Json::Type::Array))
                for (size_t k = 0; k < std::min<size_t>(a->array.size(), 8); ++k)
                  if (a->array[k].is(Json::Type::Number) && std::isfinite(a->array[k].number))
                    dst[k] = static_cast<float>(std::clamp(a->array[k].number, 0.0, 1.0));
            };
            readArr("fp", sl.fp);
            readArr("fz", sl.fz);
            readArr("qp", sl.qp);
            readArr("qz", sl.qz);
            if (const Json* a = sj.find("t"); a && a->is(Json::Type::Array))
              for (size_t k = 0; k < std::min<size_t>(a->array.size(), 8); ++k)
                if (a->array[k].is(Json::Type::Number) && std::isfinite(a->array[k].number))
                  sl.types[k] = static_cast<uint8_t>(std::clamp(jsonInt<int>(a->array[k].number), 0, 15));
          }
        }
      }
      if (const Json* hp = j->find("hyperPh"); hp && hp->is(Json::Type::Array) && hp->array.size() >= 14) {
        e.hasHyperPh = true;
        for (int ch = 0; ch < 2; ++ch)
          for (int v = 0; v < 7; ++v) {
            const Json& x = hp->array[static_cast<size_t>(ch * 7 + v)];
            if (x.is(Json::Type::Number) && std::isfinite(x.number))
              e.hyperPh[static_cast<size_t>(ch)][static_cast<size_t>(v)] = static_cast<float>(std::clamp(x.number, 0.0, 1.0));
          }
      }
    }
  if (const Json* px = r.find("fxProxy"); px && px->is(Json::Type::Array))
    for (size_t rk = 0; rk < std::min<size_t>(px->array.size(), 3); ++rk) {
      const Json& a = px->array[rk];
      if (!a.is(Json::Type::Array)) continue;
      for (size_t i = 0; i < std::min<size_t>(a.array.size(), 16); ++i)
        m.fxProxy[rk][i] = a.array[i].is(Json::Type::Number) ? std::clamp(jsonInt<int>(a.array[i].number), -1, kFxSlots * 64 - 1) : -1;
    }
  if (const Json* arps = r.find("arp"); arps && arps->is(Json::Type::Array))
    for (size_t i = 0; i < std::min<size_t>(arps->array.size(), kArpSlots); ++i) {
      const Json& j = arps->array[i];
      if (!j.is(Json::Type::Object)) continue;
      ArpSlot& a = m.arp[i];
      a.shape = getInt(j, "shape", a.shape, 0, ArpShapeCount - 1);
      a.rate = getInt(j, "rate", a.rate, 0, 31);
      a.hz = getF(j, "hz", a.hz, 0.05f, 100);
      a.bpm = getBool(j, "bpm", a.bpm);
      a.trip = getBool(j, "trip", false);
      a.dot = getBool(j, "dot", false);
      a.shift = getInt(j, "shift", 0, -48, 48);
      a.range = getInt(j, "range", 0, 0, 8);
      a.rangeShape = getInt(j, "rangeShape", 0, 0, 3);
      a.latch = getBool(j, "latch", false);
      a.thru = getBool(j, "thru", false);
      a.offset = getInt(j, "offset", 0, -32, 32);
      a.repeats = getInt(j, "repeats", 0, 0, 64);
      a.gate = getF(j, "gate", 1, 0.01f, 4);
      a.chance = getF(j, "chance", 1, 0, 1);
      a.chancePre = getBool(j, "chancePre", false);
      a.retrigLaunch = getBool(j, "rtLaunch", true);
      a.srcGrid = getBool(j, "srcGrid", false);
      a.retrigRate = getBool(j, "rtRate", false);
      a.retrigNote = getBool(j, "rtNote", false);
      a.retrigFirst = getBool(j, "rtFirst", false);
      a.retrigDiv = getInt(j, "rtDiv", 6, 0, 15);
      a.velo = getBool(j, "velo", false);
      a.veloRetrig = getBool(j, "veloRetrig", false);
      a.veloDecay = getF(j, "veloDecay", 0.5f, 0, 1);
      a.veloTarget = getF(j, "veloTarget", 0.5f, 0, 1);
      a.steps.clear();
      if (const Json* st = j.find("steps"); st && st->is(Json::Type::Array))
        for (const auto& e : st->array) {
          if (!e.is(Json::Type::Array) || e.array.size() < 6 || a.steps.size() >= 256) continue;
          auto f = [&](size_t k, double lo, double hi) {
            return e.array[k].is(Json::Type::Number) && std::isfinite(e.array[k].number)
                       ? static_cast<float>(gl::clampSafe(e.array[k].number, lo, hi)) : static_cast<float>(lo);
          };
          ArpSlot::Step s;
          s.time = f(0, 0, 64);
          s.len = std::max(0.001f, f(1, 0, 64));
          s.row = static_cast<int>(f(2, -48, 48));
          s.vel = f(3, 0, 1);
          s.accent = f(4, 0, 1) >= 0.5f;
          s.strum = f(5, -1, 1);
          a.steps.push_back(s);
        }
      a.patternBeats = getF(j, "patBeats", 4, 0.25f, 64);
      a.patMode = getInt(j, "patMode", 0, 0, 3);
      a.stepMode = getInt(j, "stepMode", 0, 0, 3);
      a.wrap = getInt(j, "wrap", 0, 0, 3);
      a.wrapPitch = getInt(j, "wrapPitch", 12, -48, 48);
      a.rangeWrap = getInt(j, "rangeWrap", 0, 0, 3);
      a.phantomNote = getInt(j, "phantomNote", 60, 0, 127);
      a.stepAction = getInt(j, "stepAction", 0, 0, 1);
      a.patTime = getF(j, "patTime", 1, 0.0625f, 16);
      a.name = j.text("name", a.name);
    }
  m.arpActive = getInt(r, "arpActive", 0, 0, kArpSlots - 1);
  m.arpLaunchQuant = getInt(r, "arpQuant", 6, 0, 15);
  m.arpKeyMin = getInt(r, "arpKeyMin", 0, 0, 127);
  m.arpKeyMax = getInt(r, "arpKeyMax", 127, 0, 127);
  if (const Json* clips = r.find("clip"); clips && clips->is(Json::Type::Array))
    for (size_t i = 0; i < std::min<size_t>(clips->array.size(), kClipSlots); ++i) {
      const Json& j = clips->array[i];
      if (!j.is(Json::Type::Object)) continue;
      ClipSlot& c = m.clip[i];
      c.notes.clear();
      if (const Json* ns = j.find("notes"); ns && ns->is(Json::Type::Array))
        for (const auto& e : ns->array) {
          if (!e.is(Json::Type::Array) || e.array.size() < 5 || c.notes.size() >= 4096) continue;
          auto f = [&](size_t k, double lo, double hi, double d) {
            return e.array[k].is(Json::Type::Number) && std::isfinite(e.array[k].number) ? gl::clampSafe(e.array[k].number, lo, hi) : d;
          };
          ClipNote n;
          n.start = static_cast<float>(f(0, 0, 1024, 0));
          n.len = static_cast<float>(f(1, 1.0 / 256, 1024, 0.25));
          n.key = static_cast<int>(f(2, 0, 127, 60));
          n.vel = static_cast<float>(f(3, 0, 1, 0.8));
          n.mute = f(4, 0, 1, 0) >= 0.5;
          if (e.array.size() >= 12) {
            n.chance = static_cast<float>(f(5, 0, 1, 1)), n.octCh = static_cast<float>(f(6, 0, 1, 0));
            n.oct = static_cast<float>(f(7, 0, 1, 0.5)), n.semiCh = static_cast<float>(f(8, 0, 1, 0));
            n.semi = static_cast<float>(f(9, 0, 1, 0.5)), n.velRand = static_cast<float>(f(10, 0, 1, 0));
            n.relVel = static_cast<float>(f(11, 0, 1, 0.5));
          }
          c.notes.push_back(n);
        }
      if (const Json* ne = j.find("noteExpr"); ne && ne->is(Json::Type::Object)) {
        auto readPairs = [](const Json* a, std::vector<std::pair<float, float>>& dst) {
          if (!a || !a->is(Json::Type::Array)) return;
          for (size_t k = 0; k + 1 < a->array.size() && dst.size() < 64; k += 2)
            if (a->array[k].is(Json::Type::Number) && a->array[k + 1].is(Json::Type::Number) &&
                std::isfinite(a->array[k].number) && std::isfinite(a->array[k + 1].number))
              dst.push_back({static_cast<float>(std::clamp(a->array[k].number, 0.0, 1024.0)),
                             static_cast<float>(std::clamp(a->array[k + 1].number, 0.0, 1.0))});
        };
        for (const auto& [ks, val] : ne->object) {
          if (!val.is(Json::Type::Object)) continue;
          char* endp = nullptr;
          const long idx = std::strtol(ks.c_str(), &endp, 10);
          if (!endp || *endp != '\0' || idx < 0 || static_cast<size_t>(idx) >= c.notes.size()) continue;
          readPairs(val.find("g"), c.notes[static_cast<size_t>(idx)].exprGain);
          readPairs(val.find("p"), c.notes[static_cast<size_t>(idx)].exprPitch);
        }
      }
      c.lanes.clear();
      if (const Json* ls = j.find("lanes"); ls && ls->is(Json::Type::Array))
        for (const auto& e : ls->array) {
          if (!e.is(Json::Type::Object) || c.lanes.size() >= 32) continue;
          ClipLane l;
          l.target = getInt(e, "target", -1, -1, kParamCount - 1);
          if (const Json* pts = e.find("pts"); pts && pts->is(Json::Type::Array))
            for (size_t k = 0; k + 1 < pts->array.size() && l.pts.size() < 1024; k += 2)
              if (pts->array[k].is(Json::Type::Number) && pts->array[k + 1].is(Json::Type::Number) &&
                  std::isfinite(pts->array[k].number) && std::isfinite(pts->array[k + 1].number))
                l.pts.push_back({static_cast<float>(std::clamp(pts->array[k].number, 0.0, 1024.0)),
                                 static_cast<float>(std::clamp(pts->array[k + 1].number, 0.0, 1.0))});
          c.lanes.push_back(l);
        }
      c.lengthBeats = getF(j, "len", 4, 0.25f, 1024);
      c.span = getInt(j, "span", 0, 0, 3);
      c.transpose = getInt(j, "transpose", 0, -48, 48);
      c.mode = getInt(j, "mode", 0, 0, 8);
      c.modeTime = getF(j, "modeTime", 1, 0.0625f, 64);
      c.rate = getF(j, "rate", 1, 1.0f / 128, 128);
      c.bpm = getBool(j, "bpm", true);
      c.trip = getBool(j, "trip", false);
      c.dot = getBool(j, "dot", false);
      c.launchQuant = getInt(j, "quant", 6, -1, 15);  // -1: starts at once
      c.retrig = getBool(j, "retrig", true);
      c.veloTrig = getBool(j, "veloTrig", false);
      c.noteGate = getBool(j, "noteGate", false);
      c.startOffset = getF(j, "startOffset", 0, 0, 1024);
      c.srcSpan = getBool(j, "srcSpan", false);
      c.name = j.text("name", c.name);
    }
  m.clipActive = getInt(r, "clipActive", 0, 0, kClipSlots - 1);
  m.clipPoly = getBool(r, "clipPoly", false);
  m.clipRun = static_cast<uint32_t>(getInt(r, "clipRun", 0, 0, (1 << kClipSlots) - 1));
  m.clipSpan = getInt(r, "clipSpan", -1, -1, kClipSlots - 1);
  if (const Json* vs = r.find("voiceSeq"); vs && vs->is(Json::Type::Array))
    for (size_t i = 0; i < std::min<size_t>(vs->array.size(), 8); ++i) {
      const Json& e = vs->array[i];
      if (!e.is(Json::Type::Array) || e.array.size() < 6) continue;
      auto f = [&](size_t k) {
        return e.array[k].is(Json::Type::Number) && std::isfinite(e.array[k].number) ? static_cast<float>(std::clamp(e.array[k].number, -1.0, 1.0)) : 0.f;
      };
      m.voiceSeq[i] = {f(0), f(1), f(2), f(3), f(4), f(5)};
    }
  if (const Json* mn = r.find("macroNames"); mn && mn->is(Json::Type::Array))
    for (size_t i = 0; i < std::min<size_t>(mn->array.size(), kMacros); ++i)
      if (mn->array[i].is(Json::Type::String)) m.macroName[i] = mn->array[i].str.substr(0, 64);
  if (const Json* pp = r.find("patchPos"); pp && pp->is(Json::Type::Array))
    for (const auto& e : pp->array) {
      if (!e.is(Json::Type::Array) || e.array.size() < 3) continue;
      bool ok = true;
      for (size_t k = 0; k < 3; ++k) ok = ok && e.array[k].is(Json::Type::Number) && std::isfinite(e.array[k].number);
      if (!ok || e.array[0].number < 0 || e.array[0].number > 899) continue;
      m.patchPos[static_cast<int>(e.array[0].number)] = {static_cast<float>(std::clamp(e.array[1].number, -20000.0, 20000.0)),
                                                         static_cast<float>(std::clamp(e.array[2].number, -20000.0, 20000.0))};
    }
  m.tuning = r.text("tuning");
  m.tuningName = r.text("tuningName");
  m.presetName = r.text("name");
  m.author = r.text("author");
  m.description = r.text("description");
  if (const Json* t = r.find("tags"); t && t->is(Json::Type::Array))
    for (const auto& e : t->array)
      if (e.is(Json::Type::String) && m.tags.size() < 32) m.tags.push_back(e.str);
  if (const Json* o = r.find("openReport"); o && o->is(Json::Type::Object)) {
    m.openFormat = o->text("format");
    for (const char* key : {"notes", "missing"})
      if (const Json* a = o->find(key); a && a->is(Json::Type::Array))
        for (const auto& e : a->array)
          if (e.is(Json::Type::String) && m.openNotes.size() + m.openMissing.size() < 256)
            (key[0] == 'n' ? m.openNotes : m.openMissing).push_back(e.str.substr(0, 512));
  }
  m.mpeXYZtoMacros = getBool(r, "mpeXYZ", false);
  m.mpeYZtoMacros = getBool(r, "mpeYZ", false);
  m.mpeYtoModWheel = getBool(r, "mpeYWheel", false);
  m.mpeBendToX = getBool(r, "mpeBendX", false);
  m.lockFx = getBool(r, "lockFx", false);
  if (const Json* md = r.find("media"); md && md->is(Json::Type::Array))
    for (const auto& j : md->array) {
      if (!j.is(Json::Type::Object) || m.media.size() >= 256) continue;
      Media e;
      e.id = j.text("id").substr(0, 16);
      if (e.id.size() != 16 || e.id.find_first_not_of("0123456789abcdef") != std::string::npos) continue;
      e.name = j.text("name").substr(0, 512);
      e.sfz = j.text("sfz");
      e.rate = std::clamp(jsonInt<int>(j.num("rate", 44100)), 1000, 384000);
      e.channels = std::clamp(jsonInt<int>(j.num("channels", 1)), 0, 2);
      e.frames = std::max<int64_t>(0, jsonInt<int64_t>(j.num("frames", 0)));
      const double pk = j.num("peak", 1);
      e.peak = std::isfinite(pk) && pk > 0 && pk < 1e6 ? static_cast<float>(pk) : 1.f;
      e.pcm = j.text("pcm");
      m.media.push_back(std::move(e));
    }
  if (const Json* vj = r.find("vital"); vj && vj->is(Json::Type::Object) && getBool(*vj, "active", false)) {
    VitalState& v = m.vital;
    v.active = true;
    v.velocityTrack = getF(*vj, "velTrack", 0.f, 0.f, 1.f);
    v.sampleBounce = getBool(*vj, "smpBounce", false);
    v.sampleDualFull = getBool(*vj, "smpDual", false);
    if (const Json* vo = vj->find("osc"); vo && vo->is(Json::Type::Array))
      for (size_t i = 0; i < std::min<size_t>(vo->array.size(), kOscs); ++i) {
        const Json& j = vo->array[i];
        if (!j.is(Json::Type::Object)) continue;
        VitalOscExt& o = v.osc[i];
        o.distType = getInt(j, "dt", 0, 0, 14);
        o.distAmount = getF(j, "da", 0.5f, 0.f, 1.f);
        o.distPhase = getF(j, "dp", 0.5f, 0.f, 1.f);
        o.distSpread = getF(j, "ds", 0.f, -0.5f, 0.5f);
        o.specType = getInt(j, "st", 0, 0, 11);
        o.specAmount = getF(j, "sa", 0.5f, 0.f, 1.f);
        o.specSpread = getF(j, "ss", 0.f, -0.5f, 0.5f);
        o.detunePower = getF(j, "detP", 1.5f, -5.f, 5.f);
        o.stackStyle = getInt(j, "stk", 0, 0, 10);
        o.dualFullSend = getBool(j, "dual", false);
        o.randPhaseVital = getBool(j, "rpv", false);
      }
    auto readFilt = [&](const Json& j, VitalFiltExt& f) {
      f.active = getBool(j, "on", false);
      f.model = getInt(j, "m", 0, 0, 7);
      f.style = getInt(j, "s", 0, 0, 5);
      f.blend = getF(j, "bl", 0.f, 0.f, 2.f);
      f.blendTranspose = getF(j, "bt", 42.f, 0.f, 84.f);
      f.keytrack = getF(j, "kt", 0.f, -1.f, 1.f);
      f.driveDb = getF(j, "dr", 0.f, 0.f, 20.f);
      f.formantX = getF(j, "fx", 0.5f, 0.f, 1.f);
      f.formantY = getF(j, "fy", 0.5f, 0.f, 1.f);
      f.formantTranspose = getF(j, "ft", 0.f, -12.f, 12.f);
      f.formantRes = getF(j, "fr", 0.85f, 0.3f, 1.f);
      f.formantSpread = getF(j, "fs", 0.f, -1.f, 1.f);
    };
    if (const Json* vf = vj->find("filt"); vf && vf->is(Json::Type::Array))
      for (size_t i = 0; i < std::min<size_t>(vf->array.size(), kFilters); ++i)
        if (vf->array[i].is(Json::Type::Object)) readFilt(vf->array[i], v.filt[i]);
    if (const Json* ff = vj->find("filtFx"); ff && ff->is(Json::Type::Object)) readFilt(*ff, v.filtFx);
    if (const Json* ve = vj->find("env"); ve && ve->is(Json::Type::Array))
      for (size_t i = 0; i < std::min<size_t>(ve->array.size(), 6); ++i) {
        const Json& j = ve->array[i];
        if (!j.is(Json::Type::Object)) continue;
        VitalEnvExt& e = v.env[i];
        e.delay = getF(j, "dl", 0.f, 0.f, 4.f);
        e.atkPower = getF(j, "ap", 0.f, -20.f, 20.f);
        e.decPower = getF(j, "dp", 0.f, -20.f, 20.f);
        e.relPower = getF(j, "rp", 0.f, -20.f, 20.f);
        e.attack = getF(j, "a", 0.0015f, 0.f, 32.f);
        e.hold = getF(j, "h", 0.f, 0.f, 4.f);
        e.decay = getF(j, "d", 1.f, 0.f, 32.f);
        e.sustain = getF(j, "s", 1.f, 0.f, 1.f);
        e.release = getF(j, "r", 0.015f, 0.f, 32.f);
      }
    if (const Json* vl = vj->find("lfo"); vl && vl->is(Json::Type::Array))
      for (size_t i = 0; i < std::min<size_t>(vl->array.size(), 8); ++i) {
        const Json& j = vl->array[i];
        if (!j.is(Json::Type::Object)) continue;
        VitalLfoExt& l = v.lfo[i];
        l.smoothCurve = getBool(j, "sc", false);
        l.stereo = getF(j, "st", 0.f, -0.5f, 0.5f);
        l.smoothTime = getF(j, "smt", 0.f, 0.f, 20.f);
        l.syncMode = getInt(j, "sm", 0, 0, 4);
        l.keytrackSemi = getF(j, "ks", 0.f, -60.f, 60.f);
        l.powers = floatsFrom(j.find("pw"), 512, -20.f, 20.f);
      }
    if (const Json* vr = vj->find("rand"); vr && vr->is(Json::Type::Array))
      for (size_t i = 0; i < std::min<size_t>(vr->array.size(), 4); ++i) {
        const Json& j = vr->array[i];
        if (!j.is(Json::Type::Object)) continue;
        VitalRandExt& rr = v.rand[i];
        rr.style = getInt(j, "st", 0, 0, 3);
        rr.freqHz = getF(j, "f", 1.f, 0.001f, 512.f);
        rr.tempoBeats = getF(j, "tb", 1.f, 0.015625f, 128.f);
        rr.sync = getInt(j, "sy", 0, 0, 4);
        rr.syncType = getInt(j, "syt", 0, 0, 1);
        rr.stereo = getBool(j, "ste", false);
        rr.keytrackSemi = getF(j, "ks", 0.f, -60.f, 60.f);
      }
    if (const Json* vm = vj->find("mod"); vm && vm->is(Json::Type::Object))
      for (int s = 0; s < kModSlots; ++s) {
        const Json* j = vm->find(std::to_string(s));
        if (!j || !j->is(Json::Type::Object)) continue;
        VitalModExt& md = v.mod[static_cast<size_t>(s)];
        md.power = getF(*j, "p", 0.f, -10.f, 10.f);
        md.stereo = getBool(*j, "st", false);
        md.vitalSrc = getInt(*j, "vs", 0, 0, 8);
        md.vitalDest = getInt(*j, "vd", 0, 0, 16);
        md.vitalSpan = getF(*j, "sp", 1.f, -256.f, 256.f);
      }
    if (const Json* jc = vj->find("comp"); jc && jc->is(Json::Type::Object)) {
      v.comp.active = true;
      v.comp.enabledBands = getInt(*jc, "eb", 0, 0, 3);
      v.comp.attack = getF(*jc, "a", 0.5f, 0.f, 1.f);
      v.comp.release = getF(*jc, "r", 0.5f, 0.f, 1.f);
      v.comp.mix = getF(*jc, "m", 1.f, 0.f, 1.f);
      auto r3 = [](const Json* a, float out[3], float lo, float hi) {
        auto fv = floatsFrom(a, 3, lo, hi);
        for (size_t k = 0; k < fv.size(); ++k) out[k] = fv[k];
      };
      r3(jc->find("ut"), v.comp.upperThresh, -80.f, 0.f);
      r3(jc->find("lt"), v.comp.lowerThresh, -80.f, 0.f);
      r3(jc->find("ur"), v.comp.upperRatio, 0.f, 1.f);
      r3(jc->find("lr"), v.comp.lowerRatio, 0.f, 1.f);
      r3(jc->find("g"), v.comp.gainDb, -30.f, 30.f);
    }
    if (const Json* je = vj->find("eq"); je && je->is(Json::Type::Object)) {
      v.eq.active = true;
      v.eq.lowHz = getF(*je, "lf", 120.f, 10.f, 22000.f);
      v.eq.lowGainDb = getF(*je, "lg", 0.f, -24.f, 24.f);
      v.eq.lowReso = getF(*je, "lr", 0.3f, 0.f, 1.f);
      v.eq.lowMode = getInt(*je, "lm", 0, 0, 1);
      v.eq.bandHz = getF(*je, "bf", 1000.f, 10.f, 22000.f);
      v.eq.bandGainDb = getF(*je, "bg", 0.f, -24.f, 24.f);
      v.eq.bandReso = getF(*je, "br", 0.5f, 0.f, 1.f);
      v.eq.bandMode = getInt(*je, "bm", 0, 0, 1);
      v.eq.highHz = getF(*je, "hf", 4000.f, 10.f, 22000.f);
      v.eq.highGainDb = getF(*je, "hg", 0.f, -24.f, 24.f);
      v.eq.highReso = getF(*je, "hr", 0.3f, 0.f, 1.f);
      v.eq.highMode = getInt(*je, "hm", 0, 0, 1);
    }
    if (const Json* jd = vj->find("dist"); jd && jd->is(Json::Type::Object)) {
      v.dist.active = true;
      v.dist.type = getInt(*jd, "t", 0, 0, 5);
      v.dist.driveDb = getF(*jd, "dr", 0.f, -30.f, 30.f);
      v.dist.mix = getF(*jd, "m", 1.f, 0.f, 1.f);
      v.dist.filtOrder = getInt(*jd, "fo", 0, 0, 2);
      v.dist.filtCutoffHz = getF(*jd, "fc", 2000.f, 10.f, 22000.f);
      v.dist.filtReso = getF(*jd, "fr", 0.5f, 0.f, 1.f);
      v.dist.filtBlend = getF(*jd, "fb", 0.f, 0.f, 2.f);
    }
    if (const Json* jdl = vj->find("delay"); jdl && jdl->is(Json::Type::Object)) {
      v.delay.active = true;
      v.delay.style = getInt(*jdl, "s", 0, 0, 3);
      v.delay.feedback = getF(*jdl, "fb", 0.5f, -1.f, 1.f);
      v.delay.cutoffHz = getF(*jdl, "fc", 2000.f, 10.f, 22000.f);
      v.delay.spread = getF(*jdl, "sp", 1.f, 0.f, 1.f);
    }
    if (const Json* jch = vj->find("chorus"); jch && jch->is(Json::Type::Object)) {
      v.chorus.active = true;
      v.chorus.voices = getInt(*jch, "v", 4, 4, 16);
      v.chorus.feedback = getF(*jch, "fb", 0.4f, -0.95f, 0.95f);
      v.chorus.cutoffHz = getF(*jch, "fc", 2000.f, 10.f, 22000.f);
      v.chorus.spread = getF(*jch, "sp", 1.f, 0.f, 1.f);
    }
    if (const Json* jfl = vj->find("flanger"); jfl && jfl->is(Json::Type::Object)) {
      v.flanger.active = true;
      v.flanger.centerHz = getF(*jfl, "c", 261.63f, 8.f, 20000.f);
      v.flanger.feedback = getF(*jfl, "fb", 0.5f, -1.f, 1.f);
    }
  }
  return true;
}

std::vector<FxNode> resolvedFx(const Model& m, const std::vector<float>& params) {
  auto typeOf = [&](int s) {
    const int k = fxP(s, X_Type);
    return k < static_cast<int>(params.size()) ? std::clamp(static_cast<int>(std::lround(params[static_cast<size_t>(k)])), 0, FxTypeCount - 1) : 0;
  };
  std::vector<FxNode> out;
  std::array<bool, kFxSlots> seen{};
  for (const auto& n : m.fx) {
    if (n.slot < 0 || n.slot >= kFxSlots || seen[static_cast<size_t>(n.slot)]) continue;
    if (typeOf(n.slot) == FxNone) continue;
    FxNode c = n;
    // a band module needs a splitter parent in the same rack, listed before it
    if (c.parent >= 0) {
      bool ok = false;
      for (const auto& p : out)
        if (p.slot == c.parent && p.rack == c.rack && p.parent < 0) {
          const int pt = typeOf(p.slot);
          const int bands = pt == FxSplitLMH ? 3 : (pt == FxSplitLH || pt == FxSplitMS) ? 2 : 0;
          ok = c.band < bands;
        }
      if (!ok) c.parent = -1, c.band = 0;
    }
    seen[static_cast<size_t>(n.slot)] = true;
    out.push_back(c);
  }
  for (int s = 0; s < kFxSlots; ++s)
    if (!seen[static_cast<size_t>(s)] && typeOf(s) != FxNone) out.push_back({s, 0, -1, 0});
  return out;
}

// ------------------------------------------------------------------ arpeggiator orders
void arpOrder(int shape, int count, const std::vector<int>& played, uint32_t& rng, std::vector<int>& out) {
  out.clear();
  if (count <= 0) return;
  auto rnd = [&]() {
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
  };
  switch (shape) {
    case ArpDown:
      for (int i = count - 1; i >= 0; --i) out.push_back(i);
      break;
    case ArpUpDown:  // no repeated ends
      for (int i = 0; i < count; ++i) out.push_back(i);
      for (int i = count - 2; i >= 1; --i) out.push_back(i);
      break;
    case ArpDownUp:
      for (int i = count - 1; i >= 0; --i) out.push_back(i);
      for (int i = 1; i < count - 1; ++i) out.push_back(i);
      break;
    case ArpUpAndDown:  // ends repeat
      for (int i = 0; i < count; ++i) out.push_back(i);
      for (int i = count - 1; i >= 0; --i) out.push_back(i);
      break;
    case ArpDownAndUp:
      for (int i = count - 1; i >= 0; --i) out.push_back(i);
      for (int i = 0; i < count; ++i) out.push_back(i);
      break;
    case ArpThumbUp:
      for (int i = 1; i < count; ++i) {
        out.push_back(0);
        out.push_back(i);
      }
      if (count == 1) out.push_back(0);
      break;
    case ArpThumbUD:
      for (int i = 1; i < count; ++i) {
        out.push_back(0);
        out.push_back(i);
      }
      for (int i = count - 2; i >= 1; --i) {
        out.push_back(0);
        out.push_back(i);
      }
      if (count == 1) out.push_back(0);
      break;
    case ArpPinkyUp:
      for (int i = 0; i < count - 1; ++i) {
        out.push_back(i);
        out.push_back(count - 1);
      }
      if (count == 1) out.push_back(0);
      break;
    case ArpPinkyUD:
      for (int i = 0; i < count - 1; ++i) {
        out.push_back(i);
        out.push_back(count - 1);
      }
      for (int i = count - 3; i >= 1; --i) {
        out.push_back(i);
        out.push_back(count - 1);
      }
      if (count == 1) out.push_back(0);
      break;
    case ArpConverge: {
      int lo = 0, hi = count - 1;
      while (lo <= hi) {
        out.push_back(lo++);
        if (lo <= hi) out.push_back(hi--);
      }
      break;
    }
    case ArpDiverge:
    case ArpConDiv: {
      int lo = 0, hi = count - 1;
      while (lo <= hi) {
        out.push_back(lo++);
        if (lo <= hi) out.push_back(hi--);
      }
      if (shape == ArpDiverge) {
        std::reverse(out.begin(), out.end());
      } else {
        const size_t n = out.size();  // converge, then back out (ends not repeated)
        for (size_t i = n >= 2 ? n - 2 : 0; i > 0; --i) out.push_back(out[i]);
      }
      break;
    }
    case ArpPlayed:
      for (int i : played)
        if (i >= 0 && i < count) out.push_back(i);
      if (out.empty())
        for (int i = 0; i < count; ++i) out.push_back(i);
      break;
    case ArpChord:
      out.push_back(-1);  // all notes at once
      break;
    case ArpRand:
      for (int i = 0; i < count; ++i) out.push_back(static_cast<int>(rnd() % static_cast<uint32_t>(count)));
      break;
    case ArpRandNoDup: {
      int last = -1;
      for (int i = 0; i < count; ++i) {
        int v = static_cast<int>(rnd() % static_cast<uint32_t>(count));
        if (count > 1 && v == last) v = (v + 1 + static_cast<int>(rnd() % static_cast<uint32_t>(count - 1))) % count;
        out.push_back(v);
        last = v;
      }
      break;
    }
    case ArpRandDrift: {
      int v = static_cast<int>(rnd() % static_cast<uint32_t>(count));
      for (int i = 0; i < count; ++i) {
        out.push_back(v);
        v = gl::clampSafe(v + ((rnd() & 1) ? 1 : -1), 0, count - 1);
      }
      break;
    }
    case ArpRandOnce: {  // a shuffle of every note (each once per cycle)
      for (int i = 0; i < count; ++i) out.push_back(i);
      for (int i = count - 1; i > 0; --i) std::swap(out[static_cast<size_t>(i)], out[rnd() % static_cast<uint32_t>(i + 1)]);
      break;
    }
    case ArpUp:
    default:
      for (int i = 0; i < count; ++i) out.push_back(i);
      break;
  }
}

}  // namespace gl::packs::plasma
