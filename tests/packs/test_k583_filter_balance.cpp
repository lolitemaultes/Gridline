// Gridline - K-583: Plasma's Balance of the two filter routes ("Filter 1 Balance", "Filter 2 Balance") changes nothing:
// a filter's output goes whole into the other filter, through the effects, past them, or nowhere. So the editor shows
// no control for it (k164_plasma_editor), and the parameter stays for saved files and automation. Checked bit by bit in
// all four "Goes to" positions, for Plasma's own state, a .vital import and a Serum import. The same balance on a layer's
// route is heard, so the check can fail.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Generators.h"
#include "packs/Packs.h"
#include "packs/plasma/plasma.h"
#include "packs/plasma/plasma_dsp.h"
#include "packs/plasma/plasma_vital.h"

using namespace gl;
namespace pl = gl::packs::plasma;

namespace {
constexpr double kSr = 48000.0;

// ------------------------------------------------------------------ Serum 2 container writer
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
  void str(const std::string& s) {
    head(3, s.size());
    b.insert(b.end(), s.begin(), s.end());
  }
  void num(double d) {
    if (d == std::floor(d) && std::fabs(d) < 1e9) {
      if (d >= 0) head(0, static_cast<uint64_t>(d));
      else head(1, static_cast<uint64_t>(-d - 1));
      return;
    }
    const float f = static_cast<float>(d);
    if (static_cast<double>(f) == d) {
      uint32_t u;
      std::memcpy(&u, &f, 4);
      b.push_back(0xFA);
      for (int s = 24; s >= 0; s -= 8) b.push_back(static_cast<uint8_t>(u >> s));
      return;
    }
    b.push_back(0xFB);
    uint64_t u;
    std::memcpy(&u, &d, 8);
    for (int s = 56; s >= 0; s -= 8) b.push_back(static_cast<uint8_t>(u >> s));
  }
};
void cborJson(Cbor& c, const Json& j) {
  switch (j.type) {
    case Json::Type::Object:
      c.head(5, j.object.size());
      for (const auto& kv : j.object) {
        c.str(kv.first);
        cborJson(c, kv.second);
      }
      break;
    case Json::Type::Array:
      c.head(4, j.array.size());
      for (const auto& v : j.array) cborJson(c, v);
      break;
    case Json::Type::String: c.str(j.str); break;
    case Json::Type::Number: c.num(j.number); break;
    case Json::Type::Bool: c.b.push_back(j.boolean ? 0xF5 : 0xF4); break;
    default: c.b.push_back(0xF6); break;
  }
}
std::vector<uint8_t> zstdRaw(const std::vector<uint8_t>& data) {
  std::vector<uint8_t> f = {0x28, 0xB5, 0x2F, 0xFD, 0xA0};
  const uint32_t n = static_cast<uint32_t>(data.size());
  for (int s = 0; s < 32; s += 8) f.push_back(static_cast<uint8_t>(n >> s));
  size_t pos = 0;
  do {
    const size_t len = std::min<size_t>(data.size() - pos, 100000);
    const uint32_t hdr = (static_cast<uint32_t>(len) << 3) | (pos + len >= data.size() ? 1u : 0u);
    f.push_back(static_cast<uint8_t>(hdr));
    f.push_back(static_cast<uint8_t>(hdr >> 8));
    f.push_back(static_cast<uint8_t>(hdr >> 16));
    f.insert(f.end(), data.begin() + static_cast<std::ptrdiff_t>(pos), data.begin() + static_cast<std::ptrdiff_t>(pos + len));
    pos += len;
  } while (pos < data.size());
  return f;
}
std::vector<uint8_t> container(const Json& body) {
  Cbor c;
  cborJson(c, body);
  const std::string meta = "{\"fileType\":\"SerumPreset\",\"presetName\":\"Fidelity\",\"product\":\"Serum2\",\"version\":1}";
  std::vector<uint8_t> out = {'X', 'f', 'e', 'r', 'J', 's', 'o', 'n', 0};
  const uint64_t ml = meta.size();
  for (int s = 0; s < 64; s += 8) out.push_back(static_cast<uint8_t>(ml >> s));
  out.insert(out.end(), meta.begin(), meta.end());
  const uint32_t un = static_cast<uint32_t>(c.b.size());
  for (int s = 0; s < 32; s += 8) out.push_back(static_cast<uint8_t>(un >> s));
  for (int s = 0; s < 32; s += 8) out.push_back(static_cast<uint8_t>(2u >> s));
  const auto z = zstdRaw(c.b);
  out.insert(out.end(), z.begin(), z.end());
  return out;
}
Json obj(std::initializer_list<std::pair<const char*, Json>> kv) {
  Json j = Json::makeObject();
  for (const auto& p : kv) j.object[p.first] = p.second;
  return j;
}
Json num(double d) { return Json::makeNumber(d); }
Json str(const std::string& s) { return Json::makeString(s); }
Json plain(std::initializer_list<std::pair<const char*, Json>> kv) { return obj({{"plainParams", obj(kv)}}); }

std::vector<float> render(const PluginState& st) {
  auto gen = packs::createGenerator(pl::kType);
  pl::setSleepAllowed(gen.get(), false);
  ChannelAux aux;
  packs::prepareAux(st, aux);
  gen->prepareHost(st, kSr);
  ProcessContext ctx;
  ctx.sampleRate = kSr, ctx.tempo = 120.0, ctx.ppq = 96.0, ctx.playing = true, ctx.offline = true;
  constexpr int kN = 9600;
  std::vector<float> l(kN), r(kN);
  gen->noteOn(1u, 48.0, 0.9f, 0);
  for (int at = 0; at < kN; at += 128) {
    if (at == 6400) gen->noteOff(1u, 0);
    ctx.tick = at / kSr * 2.0 * ctx.ppq;
    gen->process(st, aux, ctx, l.data() + at, r.data() + at, std::min(128, kN - at));
  }
  l.insert(l.end(), r.begin(), r.end());
  return l;
}
double level(const std::vector<float>& x) {
  double e = 0;
  for (float v : x) e += static_cast<double>(v) * v;
  return std::sqrt(e / static_cast<double>(x.size()));
}
bool same(const std::vector<float>& a, const std::vector<float>& b) { return std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0; }

Json vitalPreset() {
  Json s = Json::makeObject();
  for (const auto& [k, v] : std::vector<std::pair<const char*, double>>{
           {"volume", 5473}, {"polyphony", 8}, {"osc_1_on", 1}, {"osc_1_level", 0.7}, {"osc_1_destination", 0}, {"filter_1_on", 1}, {"filter_1_cutoff", 68},
           {"filter_1_resonance", 0.4}, {"filter_1_mix", 1}, {"filter_2_on", 1}, {"filter_2_cutoff", 80}, {"filter_2_mix", 1}, {"env_1_sustain", 1}, {"env_1_decay", 1}})
    s.object[k] = num(v);
  return obj({{"synth_version", str("1.5.5")}, {"settings", s}});
}

void check(const std::string& what, PluginState st) {
  const auto at = [&](int k) -> float& { return st.params[static_cast<size_t>(k)]; };
  at(pl::filtP(0, pl::F_Enable)) = at(pl::filtP(1, pl::F_Enable)) = 1.f;
  at(pl::routeP(pl::RtA, pl::R_Dest)) = pl::RouteFilter, at(pl::routeP(pl::RtA, pl::R_Balance)) = 0.f;  // the layer feeds both
  const char* goes[4] = {"Filters", "Out", "Direct", "Off"};
  for (int f = 0; f < 2; ++f)
    for (int d = 0; d < 4; ++d) {
      const int other = pl::routeP(pl::RtF1 + 1 - f, pl::R_Dest), dest = pl::routeP(pl::RtF1 + f, pl::R_Dest), bal = pl::routeP(pl::RtF1 + f, pl::R_Balance);
      at(other) = pl::RouteMain, at(dest) = static_cast<float>(d);
      at(bal) = -1.f;
      const std::vector<float> ref = render(st);
      const std::string tag = what + ", filter " + std::to_string(f + 1) + " to " + goes[d] + ": ";
      expect(level(ref) > 1e-4, (tag + "sounds").c_str());
      bool eq = true;
      for (float b : {-0.4f, 0.f, 0.65f, 1.f}) at(bal) = b, eq = eq && same(ref, render(st));
      expect(eq, (tag + "its Balance changes nothing").c_str());
      at(bal) = -1.f;
    }
  // the same bar on the layer's own route is heard
  const std::vector<float> both = render(st);
  at(pl::routeP(pl::RtA, pl::R_Balance)) = 1.f;
  expect(!same(both, render(st)), (what + ": a layer's Filter 1 / 2 is heard").c_str());
}
}  // namespace

int main() {
  PluginState own = defaultPluginState(pl::kType);
  own.params[static_cast<size_t>(pl::oscP(0, pl::O_RandPhase))] = 0.f;
  own.params[static_cast<size_t>(pl::filtP(0, pl::F_Freq))] = 0.45f, own.params[static_cast<size_t>(pl::filtP(1, pl::F_Freq))] = 0.7f;
  check("Plasma", own);

  PluginState v = defaultPluginState(pl::kType);
  pl::ImportReport rep;
  expect(pl::vital::importVitalJson(vitalPreset(), "K-583", v, rep), "the .vital preset imports");
  v.params[static_cast<size_t>(pl::oscP(0, pl::O_RandPhase))] = 0.f;
  check("Imported .vital", v);

  PluginState s = defaultPluginState(pl::kType);
  pl::ImportReport rs;
  const Json body = obj({{"Oscillator0", plain({{"kParamEnable", num(1)}, {"kParamVolume", num(0.7)}})},
                         {"VoiceFilter0", plain({{"kParamEnable", num(1)}, {"kParamFreq", num(0.5)}})},
                         {"VoiceFilter1", plain({{"kParamEnable", num(1)}, {"kParamFreq", num(0.7)}})},
                         {"RoutingSlot5", plain({{"kParamFilterBalance", num(35)}})},
                         {"RoutingSlot6", plain({{"kParamFilterBalance", num(80)}})}});
  expect(pl::importSerumBytes(container(body), s, rs), "the Serum preset imports");
  std::printf("imported balances %.2f %.2f\n", static_cast<double>(s.params[static_cast<size_t>(pl::routeP(pl::RtF1, pl::R_Balance))]),
              static_cast<double>(s.params[static_cast<size_t>(pl::routeP(pl::RtF2, pl::R_Balance))]));
  s.params[static_cast<size_t>(pl::oscP(0, pl::O_RandPhase))] = 0.f;
  check("Imported Serum", s);
  return finish();
}
