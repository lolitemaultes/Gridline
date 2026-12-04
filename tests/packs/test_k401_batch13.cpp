// Gridline - the redrawn dynamics and multi-effect editors (Crest gl.master, Loudness gl.emphasis, Pedal
// Rack gl.amprack, Multi FX gl.effector): the editors change the drawing only. This checks that the plugins
// keep every parameter (count, names, ranges, defaults), that the editors take the plugin header's title
// band (the window header leaves the name out), and that the default state, every factory preset and each
// engine or rack model process finite audio, silence in giving silence out, block-size independent.
//
// Dev modes (not run by ctest), used to prove that the sound did not change:
//   gridline_test_k401_batch13 --hashes          prints one line per type, preset and engine: a hash of the
//                                                processed samples (run with the build before and after the
//                                                editor change and compare the two outputs)
//   gridline_test_k401_batch13 --states <file>   writes one fixture line per type (a state with every
//                                                parameter away from its default, and the parameter table)
//                                                in the format of tests/fixtures/k401_main_states.json
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include "../../src/core/Json.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Project.h"
#include "../../src/engine/Effects.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/dynamics/dynamics.h"
#include "../../src/packs/dynamics/maximus_ref.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::dynamics;

namespace {

const char* const kTypes[4] = {"gl.master", "gl.emphasis", "gl.amprack", "gl.effector"};
const size_t kCounts[4] = {295, 25, 347, 24};
constexpr double kSr = 48000.0;

struct Out {
  std::vector<float> L, R;
  bool finite = true;
  float peak = 0;
};

// A test signal: a decaying chord with a noise burst every 250 ms (drives limiters, gates and envelopes).
void signal(std::vector<float>& L, std::vector<float>& R, bool silent) {
  uint32_t s = 12345;
  for (size_t i = 0; i < L.size(); ++i) {
    if (silent) {
      L[i] = R[i] = 0.f;
      continue;
    }
    s ^= s << 13, s ^= s >> 17, s ^= s << 5;
    const double t = static_cast<double>(i) / kSr, ph = std::fmod(t, 0.25);
    const double env = std::exp(-ph * 14.0);
    const double n = static_cast<double>(static_cast<int32_t>(s)) / 2147483648.0;
    const double c = 0.3 * std::sin(2 * M_PI * 110 * t) + 0.2 * std::sin(2 * M_PI * 440 * t) + 0.12 * std::sin(2 * M_PI * 3300 * t);
    L[i] = static_cast<float>(0.9 * env * (c + 0.4 * n));
    R[i] = static_cast<float>(0.9 * env * (c * 0.8 - 0.3 * n));
  }
}

Out render(const PluginState& st, int total, int block, bool silent = false) {
  Out o;
  o.L.assign(static_cast<size_t>(total), 0.f);
  o.R.assign(static_cast<size_t>(total), 0.f);
  signal(o.L, o.R, silent);
  auto fx = packs::createEffect(st.type);
  if (!fx) {
    o.finite = false;
    return o;
  }
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120.0;
  ctx.playing = true;
  for (int pos = 0; pos < total; pos += block) {
    const int n = std::min(block, total - pos);
    ctx.tick = static_cast<double>(pos) / kSr * 2.0 * ctx.ppq;
    fx->processAux(st, aux, ctx, o.L.data() + pos, o.R.data() + pos, n);
  }
  for (size_t i = 0; i < o.L.size(); ++i) {
    if (!std::isfinite(o.L[i]) || !std::isfinite(o.R[i])) o.finite = false;
    o.peak = std::max({o.peak, std::fabs(o.L[i]), std::fabs(o.R[i])});
  }
  return o;
}

uint64_t hashOf(const Out& o) {
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < o.L.size(); ++i)
    for (float v : {o.L[i], o.R[i]}) {
      uint32_t b;
      std::memcpy(&b, &v, 4);
      h = (h ^ b) * 1099511628211ull;
    }
  return h;
}

// The states each plugin is checked in: default, every factory preset, and the other engines / rack models.
struct Case {
  std::string name;
  PluginState st;
};
std::vector<Case> cases(const PluginInfo& info) {
  std::vector<Case> v;
  v.push_back({"(default)", defaultPluginState(info.type)});
  for (size_t pi = 0; pi < info.presets.size(); ++pi) v.push_back({info.presets[pi].name, presetState(info, pi)});
  auto with = [&](const char* name, std::vector<std::pair<int, float>> kv) {
    PluginState s = defaultPluginState(info.type);
    for (auto& [k, x] : kv) s.params[static_cast<size_t>(k)] = x;
    v.push_back({name, s});
  };
  if (info.type == "gl.master") {
    with("legacy engine", {{MsRef0 + MrModel, 0.f}});
    with("legacy drawn", {{MsRef0 + MrModel, 0.f}, {msExt(3, MxCurveMode), 1.f}, {msExt(1, MxCurveMode), 1.f}});
    with("linear phase 4x", {{MsRef0 + MrLin, 1.f}, {MsRef0 + MrOversample, 2.f}});
  } else if (info.type == "gl.emphasis") {
    with("legacy engine", {{EmModel, 0.f}});
  } else if (info.type == "gl.amprack") {
    with("module rack", {{RkModel, 1.f}, {DrCount, 2.f}, {drParam(1, DmKind), 1.f}});
    with("pedal board", {{RkModel, 2.f}, {PbValue0 + 45, 1.f}, {PbValue0 + 46, 2.f}, {PbValue0 + 39, 1.f}, {PbValue0 + 40, 1.f}});
  } else if (info.type == "gl.effector") {
    with("legacy engine", {{EfModel, 0.f}});
    with("legacy filter", {{EfModel, 0.f}, {EfKind, 4.f}, {EfModX, 0.5f}});
  }
  return v;
}

// A value of parameter d away from its default (deterministic): the next choice, the other toggle state,
// or a point of the range picked by `salt`.
float awayFrom(const ParamDesc& d, uint32_t salt) {
  if (d.kind == ParamKind::Choice) {
    const int n = static_cast<int>(d.choices.size());
    return n > 1 ? static_cast<float>((static_cast<int>(std::lround(d.def)) + 1 + static_cast<int>(salt % static_cast<uint32_t>(n - 1))) % n)
                 : static_cast<float>(d.def);
  }
  if (d.kind == ParamKind::Toggle) return d.def >= 0.5 ? 0.0f : 1.0f;
  const double f = 0.05 + 0.9 * static_cast<double>((salt * 2654435761u) >> 8 & 0xFFFF) / 65535.0;
  double v = d.min + (d.max - d.min) * f;
  if (std::fabs(v - d.def) < (d.max - d.min) * 0.02) v = d.min + (d.max - d.min) * (f < 0.5 ? f + 0.3 : f - 0.3);
  v = std::round(v * 1000.0) / 1000.0;
  return static_cast<float>(d.clamp(v));
}

Json tableOf(const PluginInfo& info) {
  Json t = Json::makeArray();
  for (const ParamDesc& d : info.params) {
    Json row = Json::makeArray();
    row.array.push_back(Json::makeString(d.name));
    row.array.push_back(Json::makeNumber(d.min));
    row.array.push_back(Json::makeNumber(d.max));
    row.array.push_back(Json::makeNumber(d.def));
    row.array.push_back(Json::makeNumber(static_cast<double>(static_cast<int>(d.kind))));
    row.array.push_back(Json::makeNumber(static_cast<double>(static_cast<int>(d.scale))));
    row.array.push_back(Json::makeNumber(static_cast<double>(d.choices.size())));
    t.array.push_back(row);
  }
  return t;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 1 && std::strcmp(argv[1], "--hashes") == 0) {
    for (const char* type : kTypes) {
      const PluginInfo* info = findPlugin(type);
      if (!info) continue;
      for (const Case& c : cases(*info)) {
        const Out o = render(c.st, 48000, 256);
        std::printf("%s | %s | %016llx | peak %.6f\n", type, c.name.c_str(), static_cast<unsigned long long>(hashOf(o)),
                    static_cast<double>(o.peak));
      }
    }
    return 0;
  }
  if (argc > 2 && std::strcmp(argv[1], "--states") == 0) {
    std::ofstream out(argv[2]);
    for (const char* type : kTypes) {
      const PluginInfo* info = findPlugin(type);
      if (!info) continue;
      PluginState st = info->presets.empty() ? defaultPluginState(type) : presetState(*info, info->presets.size() - 1);
      for (size_t k = 0; k < info->params.size(); ++k) st.params[k] = awayFrom(info->params[k], static_cast<uint32_t>(k * 7919u + 13u));
      Json e = Json::makeObject();
      e.object["state"] = pluginStateToJson(st);
      e.object["table"] = tableOf(*info);
      out << jsonCompact(e) << ",\n";
    }
    return 0;
  }

  // tests/k401_batch13_app.cmake drives these parameters by number (a switch and a knob per editor).
  expect(MsRef0 + MrLin == 258 && MsRef0 + MrRaw0 + maxref::rawIndex(3, maxref::TPre) == 241,
         "app test: Crest linear phase / master pre gain are 258 / 241");
  expect(EmTruePeak == 17 && EmInput == 0, "app test: Loudness true peak / input gain are 17 / 0");
  expect(RkSoftClip == 2 && rkParam(0, RsK0) == 6, "app test: Pedal Rack soft clip / slot 1 knob 1 are 2 / 6");
  expect(EfRawBypass == 13 && EfRawOut == 23, "app test: Multi FX bypass / output are 13 / 23");

  for (int i = 0; i < 4; ++i) {
    const std::string type = kTypes[i];
    const PluginInfo* info = findPlugin(type);
    expect(info != nullptr, (type + ": registered").c_str());
    if (!info) continue;
    expect(info->params.size() == kCounts[i], (type + ": keeps all " + std::to_string(kCounts[i]) + " parameters").c_str());
    expect(info->ownTitleBand, (type + ": the editor draws the title band, so the window header leaves out the name").c_str());
    expect(info->editorWidth >= 840 && info->editorWidth <= 1080, (type + ": editor width fits a 1280 px screen").c_str());
    expect(info->presets.size() >= 2, (type + ": factory presets").c_str());
    bool rangesOk = true;
    for (const ParamDesc& d : info->params)
      if (d.name.empty() || d.clamp(d.def) != d.def) rangesOk = false;
    expect(rangesOk, (type + ": every parameter named, every default inside its range").c_str());

    PluginState shortSt;
    shortSt.type = type;
    shortSt.params = {0.5f, 0.25f};
    normalizePluginState(shortSt);
    expect(shortSt.params.size() == info->params.size(), (type + ": a short state normalises to the full table").c_str());

    for (const Case& c : cases(*info)) {
      const Out o = render(c.st, 24000, 256);
      expect(o.finite && o.peak > 1e-3f && o.peak < 8.0f, (type + " " + c.name + ": processes to finite, audible audio").c_str());
      const Out z = render(c.st, 12000, 256, true);
      float tail = 0;
      for (size_t k = 6000; k < z.L.size(); ++k) tail = std::max({tail, std::fabs(z.L[k]), std::fabs(z.R[k])});
      expect(z.finite && tail < 1e-4f, (type + " " + c.name + ": silence in, silence out").c_str());
    }
    {
      const PluginState st = defaultPluginState(type);
      const Out a = render(st, 12000, 64), b = render(st, 12000, 997);
      float diff = 0;
      for (size_t k = 0; k < a.L.size(); ++k) diff = std::max(diff, std::fabs(a.L[k] - b.L[k]));
      expect(a.finite && b.finite && diff < 1e-3f, (type + ": the same output in blocks of 64 and 997 frames").c_str());
    }
  }
  return finish();
}
