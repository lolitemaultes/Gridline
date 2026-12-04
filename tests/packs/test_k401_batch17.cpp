// Gridline - the redrawn delay, modulation, pitch, stereo, filter and clip editors (Multi Delay, Band Delay,
// Ensemble, Bucket Chorus, Swirl, Retro Phaser, Pitch Shifter, Stereo Spread, Octa Filter, Clip Dist): the
// editors change the drawing only. This checks that every plugin keeps its parameters (count, names, ranges,
// defaults), that each editor takes the plugin header's title band (the window header leaves the name out),
// and that the default state and every factory preset process finite, block-size independent audio, with
// silence in giving silence out.
//
// Dev modes (not run by ctest), used to prove that the sound did not change:
//   gridline_test_k401_batch17 --hashes   prints one line per type and preset: a hash of the processed
//                                         samples (run with the build before and after the editor change
//                                         and compare the two outputs)
//   gridline_test_k401_batch17 --states <file>   writes one fixture line per type (a state with every
//                                         parameter away from its default, and the parameter table) in
//                                         the format of tests/fixtures/k401_main_states.json
//   gridline_test_k401_batch17 --ids      prints the switch and knob parameter numbers that
//                                         tests/k401_batch17_app.cmake drives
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
#include "../../src/packs/creative/creative.h"
#include "../../src/packs/dynamics/dynamics.h"
#include "../../src/packs/spacefx/spacefx.h"
#include "../../src/packs/spectral/spectral.h"
#include "../Check.h"

using namespace gl;

namespace {

struct Kind {
  const char* type;
  size_t count;
};
const Kind kTypes[10] = {{"gl.multidelay", 257}, {"gl.banddelay", 24}, {"gl.ensemble", 24}, {"gl.bbdchorus", 19}, {"gl.swirl", 16},
                         {"gl.vphaser", 44},     {"gl.pitch", 24},     {"gl.spread", 18},   {"gl.octafilter", 481}, {"gl.fastdist", 10}};

struct Buf {
  std::vector<float> L, R;
  bool finite = true;
  float peak = 0;
};

// A test signal: a decaying two-tone burst every 6000 frames plus a little noise (deterministic).
Buf input(int total) {
  Buf b;
  b.L.assign(static_cast<size_t>(total), 0.f);
  b.R.assign(static_cast<size_t>(total), 0.f);
  uint32_t seed = 22222u;
  for (int i = 0; i < total; ++i) {
    const int ph = i % 6000;
    const double env = std::exp(-ph / 1500.0);
    seed = seed * 1664525u + 1013904223u;
    const double nz = (static_cast<double>(seed >> 8) / 16777216.0 - 0.5) * 0.04;
    b.L[static_cast<size_t>(i)] = static_cast<float>(env * 0.5 * std::sin(i * 0.031) + nz);
    b.R[static_cast<size_t>(i)] = static_cast<float>(env * 0.5 * std::sin(i * 0.047 + 0.3) - nz);
  }
  return b;
}

Buf run(const PluginState& st, const Buf& in, int block) {
  Buf o = in;
  auto fx = packs::createEffect(st.type);
  if (!fx) {
    o.finite = false;
    return o;
  }
  ChannelAux aux;
  packs::prepareAux(st, aux);
  fx->prepareHost(st, 48000.0);
  ProcessContext ctx;
  ctx.sampleRate = 48000.0;
  ctx.tempo = 120.0;
  const int total = static_cast<int>(in.L.size());
  for (int pos = 0; pos < total; pos += block) {
    const int n = std::min(block, total - pos);
    fx->processAux(st, aux, ctx, o.L.data() + pos, o.R.data() + pos, n);
  }
  for (size_t i = 0; i < o.L.size(); ++i) {
    if (!std::isfinite(o.L[i]) || !std::isfinite(o.R[i])) o.finite = false;
    o.peak = std::max({o.peak, std::fabs(o.L[i]), std::fabs(o.R[i])});
  }
  return o;
}

uint64_t hashOf(const Buf& o) {
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < o.L.size(); ++i)
    for (float v : {o.L[i], o.R[i]}) {
      uint32_t b;
      std::memcpy(&b, &v, 4);
      h = (h ^ b) * 1099511628211ull;
    }
  return h;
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
    const Buf in = input(24000);
    for (const Kind& k : kTypes) {
      const PluginInfo* info = findPlugin(k.type);
      if (!info) continue;
      std::printf("%s | params %zu\n", k.type, info->params.size());
      for (size_t pi = 0; pi <= info->presets.size(); ++pi) {
        const PluginState st = pi == 0 ? defaultPluginState(k.type) : presetState(*info, pi - 1);
        const Buf o = run(st, in, 256);
        std::printf("%s | %s | %016llx | peak %.6f\n", k.type, pi == 0 ? "(default)" : info->presets[pi - 1].name.c_str(),
                    static_cast<unsigned long long>(hashOf(o)), static_cast<double>(o.peak));
      }
    }
    return 0;
  }
  if (argc > 2 && std::strcmp(argv[1], "--states") == 0) {
    std::ofstream out(argv[2]);
    for (const Kind& k : kTypes) {
      const PluginInfo* info = findPlugin(k.type);
      if (!info) continue;
      // A state that carries drawn data where the plugin has any (the last factory preset's), then every
      // parameter moved away from its default.
      PluginState st = info->presets.empty() ? defaultPluginState(k.type) : presetState(*info, info->presets.size() - 1);
      for (size_t i = 0; i < info->params.size(); ++i) st.params[i] = awayFrom(info->params[i], static_cast<uint32_t>(i * 7919u + 13u));
      Json e = Json::makeObject();
      e.object["state"] = pluginStateToJson(st);
      e.object["table"] = tableOf(*info);
      out << jsonCompact(e) << ",\n";
    }
    return 0;
  }
  if (argc > 1 && std::strcmp(argv[1], "--ids") == 0) {
    using namespace packs;
    std::printf("multidelay %d %d\nbanddelay %d %d\nensemble %d %d\nbbdchorus %d %d\nswirl %d %d\nvphaser %d %d\npitch %d %d\nspread %d %d\noctafilter %d %d\nfastdist %d %d\n",
                int(spacefx::MdOversample), int(spacefx::MdWet), int(spacefx::BdKeepPitch), int(spacefx::BdDry), int(spacefx::EnModel), int(spacefx::EnK0),
                int(spacefx::BcMonoIn), int(spacefx::BcHiss), int(spacefx::SwModel), int(spacefx::SwDepthK), int(spacefx::VpHq), int(spacefx::VpFeedback),
                int(spectral::PsEngine), int(spectral::PsPitch), int(spectral::SrPreMonitor), int(spectral::SrSpread), creative::unitParam(0, creative::UAlt),
                creative::unitParam(0, creative::UCut), int(dynamics::FdClassic), int(dynamics::FdPreK));
    return 0;
  }
  {  // tests/k401_batch17_app.cmake drives these parameters by number (a switch and a knob per editor).
    using namespace packs;
    expect(spacefx::MdOversample == 198 && spacefx::MdWet == 2, "app test: Multi Delay oversample / wet are 198 / 2");
    expect(spacefx::BdKeepPitch == 5 && spacefx::BdDry == 9, "app test: Band Delay keep pitch / dry are 5 / 9");
    expect(spacefx::EnModel == 12 && spacefx::EnK0 == 13, "app test: Ensemble engine / delay are 12 / 13");
    expect(spacefx::BcMonoIn == 13 && spacefx::BcHiss == 11, "app test: Bucket Chorus mono in / noise are 13 / 11");
    expect(spacefx::SwModel == 15 && spacefx::SwDepthK == 8, "app test: Swirl engine / depth are 15 / 8");
    expect(spacefx::VpHq == 33 && spacefx::VpFeedback == 5, "app test: Retro Phaser high quality / feedback are 33 / 5");
    expect(spectral::PsEngine == 11 && spectral::PsPitch == 1, "app test: Pitch Shifter engine / pitch are 11 / 1");
    expect(spectral::SrPreMonitor == 16 && spectral::SrSpread == 1, "app test: Stereo Spread input scope / spread are 16 / 1");
    expect(creative::unitParam(0, creative::UAlt) == 30 && creative::unitParam(0, creative::UCut) == 17, "app test: Octa Filter unit 1 alt / cutoff are 30 / 17");
    expect(dynamics::FdClassic == 9 && dynamics::FdPreK == 5, "app test: Clip Dist reference / pre amp are 9 / 5");
  }
  for (const Kind& k : kTypes) {
    const std::string type = k.type;
    const PluginInfo* info = findPlugin(k.type);
    expect(info != nullptr, (type + ": registered").c_str());
    if (!info) continue;
    expect(info->params.size() == k.count, (type + ": keeps all " + std::to_string(k.count) + " parameters").c_str());
    expect(info->ownTitleBand, (type + ": the editor draws the title band, so the window header leaves out the name").c_str());
    expect(info->editorWidth >= 540 && info->editorWidth <= 1000, (type + ": editor width fits a 1280 px screen").c_str());
    expect(info->presets.size() >= 2, (type + ": factory presets").c_str());
    bool rangesOk = true;
    for (const ParamDesc& d : info->params)
      if (d.name.empty() || d.clamp(d.def) != d.def) rangesOk = false;
    expect(rangesOk, (type + ": every parameter named, every default inside its range").c_str());

    // Old and short states normalise to the full table and still process.
    PluginState shortSt;
    shortSt.type = type;
    shortSt.params = {0.5f, 0.25f};
    normalizePluginState(shortSt);
    expect(shortSt.params.size() == info->params.size(), (type + ": a short state normalises to the full table").c_str());
    {
      const Buf o = run(shortSt, input(6000), 256);
      expect(o.finite, (type + ": a short (old) state processes finite audio").c_str());
    }

    // Silence in, silence out (after the tails have gone).
    {
      Buf z;
      z.L.assign(48000, 0.f);
      z.R.assign(48000, 0.f);
      const Buf o = run(defaultPluginState(k.type), z, 256);
      float tail = 0;
      for (size_t i = 24000; i < o.L.size(); ++i) tail = std::max({tail, std::fabs(o.L[i]), std::fabs(o.R[i])});
      expect(o.finite && tail < 1e-4f, (type + ": silence in gives silence out").c_str());
    }
    // Default and every preset: finite, bounded output.
    const Buf in = input(24000);
    for (size_t pi = 0; pi <= info->presets.size(); ++pi) {
      const PluginState st = pi == 0 ? defaultPluginState(k.type) : presetState(*info, pi - 1);
      const std::string name = pi == 0 ? "default" : info->presets[pi - 1].name;
      const Buf o = run(st, in, 256);
      expect(o.finite && o.peak < 16.0f, (type + " " + name + ": processes finite audio").c_str());
    }
    // Every parameter at its minimum, then at its maximum: still finite.
    for (int side = 0; side < 2; ++side) {
      PluginState st = defaultPluginState(k.type);
      for (size_t i = 0; i < info->params.size() && i < st.params.size(); ++i)
        st.params[i] = static_cast<float>(side == 0 ? info->params[i].min : info->params[i].max);
      const Buf o = run(st, input(12000), 256);
      expect(o.finite, (type + (side == 0 ? ": every parameter at its minimum" : ": every parameter at its maximum") + " gives finite audio").c_str());
    }
    // Block-size invariance.
    {
      const PluginState st = defaultPluginState(k.type);
      const Buf in2 = input(12000);
      const Buf a = run(st, in2, 64), b = run(st, in2, 997);
      float diff = 0;
      for (size_t i = 0; i < a.L.size(); ++i) diff = std::max({diff, std::fabs(a.L[i] - b.L[i]), std::fabs(a.R[i] - b.R[i])});
      expect(a.finite && b.finite && diff < 1e-3f, (type + ": the same output in blocks of 64 and 997 frames").c_str());
    }
  }
  return finish();
}
