// Gridline tests: made-up saved states and preset files of the plugins that have a stand-in (Serum, Serum 2, Kickstart 2),
// built here byte by byte. Shared by test_standin.cpp and test_k484_single_parts.cpp.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>
#include "core/Json.h"
#include "host/HostedPlugins.h"

namespace gl::test::standinfix {

// ---- containers -----------------------------------------------------------
struct Cbor {
  std::vector<uint8_t> b;
  void head(int mt, uint64_t v) {
    if (v < 24) b.push_back(static_cast<uint8_t>(mt << 5 | v));
    else if (v < 256) b.push_back(static_cast<uint8_t>(mt << 5 | 24)), b.push_back(static_cast<uint8_t>(v));
    else if (v < 65536) b.push_back(static_cast<uint8_t>(mt << 5 | 25)), b.push_back(static_cast<uint8_t>(v >> 8)), b.push_back(static_cast<uint8_t>(v));
    else {
      b.push_back(static_cast<uint8_t>(mt << 5 | 26));
      for (int s = 24; s >= 0; s -= 8) b.push_back(static_cast<uint8_t>(v >> s));
    }
  }
  void value(const Json& j) {
    switch (j.type) {
      case Json::Type::Object:
        head(5, j.object.size());
        for (const auto& kv : j.object) {
          head(3, kv.first.size());
          b.insert(b.end(), kv.first.begin(), kv.first.end());
          value(kv.second);
        }
        break;
      case Json::Type::Array:
        head(4, j.array.size());
        for (const auto& v : j.array) value(v);
        break;
      case Json::Type::String:
        head(3, j.str.size());
        b.insert(b.end(), j.str.begin(), j.str.end());
        break;
      case Json::Type::Number: {
        const double d = j.number;
        if (d == std::floor(d) && std::fabs(d) < 1e9) {
          if (d >= 0) head(0, static_cast<uint64_t>(d));
          else head(1, static_cast<uint64_t>(-d - 1));
          break;
        }
        b.push_back(0xFB);
        uint64_t u;
        std::memcpy(&u, &d, 8);
        for (int s = 56; s >= 0; s -= 8) b.push_back(static_cast<uint8_t>(u >> s));
        break;
      }
      default: b.push_back(0xF6); break;
    }
  }
};

inline std::vector<uint8_t> zstdRaw(const std::vector<uint8_t>& data) {
  std::vector<uint8_t> f = {0x28, 0xB5, 0x2F, 0xFD, 0xA0};
  const uint32_t n = static_cast<uint32_t>(data.size());
  for (int s = 0; s < 32; s += 8) f.push_back(static_cast<uint8_t>(n >> s));
  const uint32_t hdr = (n << 3) | 1u;  // one raw block, last
  f.push_back(static_cast<uint8_t>(hdr));
  f.push_back(static_cast<uint8_t>(hdr >> 8));
  f.push_back(static_cast<uint8_t>(hdr >> 16));
  f.insert(f.end(), data.begin(), data.end());
  return f;
}

// "XferJson" container (.SerumPreset files and Serum 2 plugin states).
inline std::vector<uint8_t> xferJson(const Json& body, const std::string& name) {
  Cbor c;
  c.value(body);
  const std::string meta = "{\"fileType\":\"SerumPreset\",\"presetName\":\"" + name + "\",\"presetAuthor\":\"Test\",\"product\":\"Serum2\",\"version\":1}";
  std::vector<uint8_t> out = {'X', 'f', 'e', 'r', 'J', 's', 'o', 'n', 0};
  const uint64_t ml = meta.size();
  for (int s = 0; s < 64; s += 8) out.push_back(static_cast<uint8_t>(ml >> s));
  out.insert(out.end(), meta.begin(), meta.end());
  const uint32_t un = static_cast<uint32_t>(c.b.size());
  for (int s = 0; s < 32; s += 8) out.push_back(static_cast<uint8_t>(un >> s));
  for (int s = 0; s < 32; s += 8) out.push_back(static_cast<uint8_t>(2u >> s));
  auto z = zstdRaw(c.b);
  out.insert(out.end(), z.begin(), z.end());
  return out;
}

// zlib stream of stored deflate blocks.
inline std::vector<uint8_t> zlibStored(const std::vector<uint8_t>& data) {
  std::vector<uint8_t> z = {0x78, 0x01};
  size_t pos = 0;
  do {
    const size_t len = std::min<size_t>(data.size() - pos, 65535);
    z.push_back(pos + len >= data.size() ? 1 : 0);
    z.push_back(static_cast<uint8_t>(len));
    z.push_back(static_cast<uint8_t>(len >> 8));
    z.push_back(static_cast<uint8_t>(~len));
    z.push_back(static_cast<uint8_t>(~len >> 8));
    z.insert(z.end(), data.begin() + static_cast<std::ptrdiff_t>(pos), data.begin() + static_cast<std::ptrdiff_t>(pos + len));
    pos += len;
  } while (pos < data.size());
  uint32_t a = 1, b = 0;
  for (uint8_t v : data) a = (a + v) % 65521, b = (b + a) % 65521;
  const uint32_t ad = b << 16 | a;
  for (int s = 24; s >= 0; s -= 8) z.push_back(static_cast<uint8_t>(ad >> s));
  return z;
}

inline Json obj(std::initializer_list<std::pair<const char*, Json>> kv) {
  Json j = Json::makeObject();
  for (const auto& p : kv) j.object[p.first] = p.second;
  return j;
}
inline Json num(double d) { return Json::makeNumber(d); }
inline Json str(const char* s) { return Json::makeString(s); }

// A Serum 2 document: osc A at level 0.36 (plain), filter 1 low-pass at 0.4.
inline Json serum2Body() {
  Json osc0 = obj({{"plainParams", obj({{"kParamEnable", num(1)}, {"kParamVolume", num(0.36)}, {"kParamUnison", num(3)}})}});
  Json filt = obj({{"plainParams", obj({{"kParamEnable", num(1)}, {"kParamType", str("L24")}, {"kParamFreq", num(0.4)}})}});
  return obj({{"Oscillator0", osc0}, {"VoiceFilter0", filt}});
}

// Serum 1 chunk: parameters at 0x3460 (0..227) and 0x4AE0 (228..298), name at 0x4972.
inline std::vector<uint8_t> serum1Fxp(const std::vector<std::pair<int, float>>& values, const std::string& name) {
  std::vector<uint8_t> st(20704, 0);
  auto put = [&](int i, float v) {
    const size_t at = i < 228 ? 0x3460 + 4 * static_cast<size_t>(i) : 0x4AE0 + 4 * static_cast<size_t>(i - 228);
    std::memcpy(st.data() + at, &v, 4);
  };
  for (int i = 0; i < 299; ++i) put(i, 0.0f);
  for (const auto& [i, v] : values) put(i, v);
  for (int i = 0; i < 10; ++i) {  // effect rack order: the default (Hyper first)
    const uint32_t p = i == 9 ? 0 : static_cast<uint32_t>(i + 1);
    std::memcpy(st.data() + 0x3BE0 + 4 * static_cast<size_t>(i), &p, 4);
  }
  std::memcpy(st.data() + 0x4972, name.data(), std::min<size_t>(name.size(), 31));
  const auto chunk = zlibStored(st);
  std::vector<uint8_t> f = {'C', 'c', 'n', 'K', 0, 0, 0, 0, 'F', 'P', 'C', 'h', 0, 0, 0, 1, 'X', 'f', 's', 'X', 0, 0, 0, 1, 0, 0, 0, 1};
  f.resize(0x38, 0);
  std::memcpy(f.data() + 0x1C, name.data(), std::min<size_t>(name.size(), 27));
  const uint32_t n = static_cast<uint32_t>(chunk.size());
  for (int s = 24; s >= 0; s -= 8) f.push_back(static_cast<uint8_t>(n >> s));
  f.insert(f.end(), chunk.begin(), chunk.end());
  const uint32_t total = static_cast<uint32_t>(f.size() - 8);
  for (int k = 0; k < 4; ++k) f[4 + static_cast<size_t>(k)] = static_cast<uint8_t>(total >> (24 - 8 * k));
  return f;
}

// JUCE value tree writer (Kickstart 2 states).
struct Vt {
  std::vector<uint8_t> b;
  void cint(int64_t v) {
    uint64_t u = static_cast<uint64_t>(v < 0 ? -v : v);
    uint8_t bytes[8];
    int n = 0;
    while (u) bytes[n++] = static_cast<uint8_t>(u), u >>= 8;
    b.push_back(static_cast<uint8_t>(n | (v < 0 ? 0x80 : 0)));
    b.insert(b.end(), bytes, bytes + n);
  }
  void string(const std::string& s) {
    b.insert(b.end(), s.begin(), s.end());
    b.push_back(0);
  }
  void varInt(int v) {
    cint(5);
    b.push_back(1);
    uint8_t x[4];
    std::memcpy(x, &v, 4);
    b.insert(b.end(), x, x + 4);
  }
  void varDouble(double v) {
    cint(9);
    b.push_back(4);
    uint8_t x[8];
    std::memcpy(x, &v, 8);
    b.insert(b.end(), x, x + 8);
  }
  void varBool(bool v) {
    cint(1);
    b.push_back(v ? 2 : 3);
  }
  void varString(const std::string& s) {
    cint(static_cast<int64_t>(s.size()) + 2);
    b.push_back(5);
    string(s);
  }
  // {type, props {id, value}}, no children
  void leafInt(const char* id, int v) {
    string("int"), cint(2), string("id"), varString(id), string("value"), varInt(v), cint(0);
  }
  void leafFloat(const char* id, double v) {
    string("float"), cint(2), string("id"), varString(id), string("value"), varDouble(v), cint(0);
  }
  void leafBool(const char* id, bool v) {
    string("bool"), cint(2), string("id"), varString(id), string("value"), varBool(v), cint(0);
  }
};

// Kickstart 2 state: loop 1/2, mix 0.6, band on, curve 0 a straight duck.
inline std::string kick2State() {
  Vt t;
  t.string("PluginState"), t.cint(1), t.string("version"), t.varString("4");
  t.cint(6);
  t.leafInt("loopLength", 2);
  t.leafInt("usedWave", 0);
  t.leafFloat("mix", 0.6);
  t.leafBool("bandOn", true);
  t.leafFloat("bandFrequency", 0.25);
  // waves: one curve, points (x, y)
  t.string("enumeration"), t.cint(1), t.string("id"), t.varString("waves"), t.cint(1);
  t.string("IndexedWaveStateModel"), t.cint(0), t.cint(1);
  t.string("enumeration"), t.cint(1), t.string("id"), t.varString("points");
  const int xs[3] = {0, 4096, 8191};
  const double ys[3] = {-1.0, 1.0, 1.0};
  t.cint(3);
  for (int i = 0; i < 3; ++i) {
    t.string("Point"), t.cint(0), t.cint(2);
    t.leafInt("x", xs[i]);
    t.leafFloat("y", ys[i]);
  }
  const auto z = zlibStored(t.b);
  std::string comp = std::string("#zip#", 5) + std::string(1, '\0');
  comp.append(reinterpret_cast<const char*>(z.data()), z.size());
  return host::encodeState(comp, "");
}

inline std::string serum2State() {
  const auto x = xferJson(serum2Body(), "Hosted Lead");
  return host::encodeState(std::string(x.begin(), x.end()), "");
}

}  // namespace gl::test::standinfix
