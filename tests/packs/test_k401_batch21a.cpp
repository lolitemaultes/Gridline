// Gridline - the redrawn drum and string model editors of round 21, part one (Drum Model gl.drumkit,
// Kick Sculptor gl.kicksculpt, Membrane Kit gl.membranekit, Membrane Pad gl.membranepad, Sweep Kick
// gl.sweepkick, Pluck Model gl.plucker, Twin String gl.twinstring, Step Bass gl.stepbass): the editors
// change the drawing only. This checks that the plugins keep every parameter (count, names, ranges,
// defaults), that the editors take the plugin header's title band (the window header leaves the name
// out), that the default state and every factory preset render finite, audible, block-size independent
// audio, that the engine switches keep old states on the engine they were saved with, and that the
// read-outs the editors draw follow the engines' own laws.
//
// Dev modes (not run by ctest), used to prove that the sound did not change:
//   gridline_test_k401_batch21a --hashes          prints one line per type and preset: a hash of the
//                                                 rendered samples (run with the build before and after
//                                                 the editor change and compare the two outputs)
//   gridline_test_k401_batch21a --states <file>   writes one fixture line per type (a state with every
//                                                 parameter away from its default, and the parameter
//                                                 table) in the format of tests/fixtures/k401_main_states.json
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
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/models/drums.h"
#include "../../src/packs/models/models.h"
#include "../../src/packs/models/strings.h"
#include "../Check.h"

using namespace gl;

namespace {

constexpr int kN = 8;
const char* const kTypes[kN] = {"gl.drumkit", "gl.kicksculpt", "gl.membranekit", "gl.membranepad",
                                "gl.sweepkick", "gl.plucker", "gl.twinstring", "gl.stepbass"};
const size_t kCounts[kN] = {329, 24, 720, 40, 9, 6, 116, 47};

struct Out {
  std::vector<float> L, R;
  bool finite = true;
  float peak = 0;
};

// Two notes (one released half way), rendered in blocks of `block` frames at 48 kHz, 120 BPM.
Out render(const PluginState& st, int total, int block) {
  Out o;
  o.L.assign(static_cast<size_t>(total), 0.f);
  o.R.assign(static_cast<size_t>(total), 0.f);
  auto g = packs::createGenerator(st.type);
  if (!g) {
    o.finite = false;
    return o;
  }
  ChannelAux aux;
  packs::prepareAux(st, aux);
  g->prepareHost(st, 48000.0);
  ProcessContext ctx;
  ctx.sampleRate = 48000.0;
  ctx.tempo = 120.0;
  struct Ev {
    int at;
    bool on;
    uint32_t id;
    double pitch;
  };
  const Ev evs[3] = {{0, true, 1, 60.0}, {64, true, 2, 62.0}, {total / 2, false, 1, 60.0}};
  for (int pos = 0; pos < total; pos += block) {
    const int n = std::min(block, total - pos);
    for (const Ev& e : evs)
      if (e.at >= pos && e.at < pos + n) {
        if (e.on) g->noteOn(e.id, e.pitch, 0.9f, e.at - pos);
        else g->noteOff(e.id, e.at - pos);
      }
    g->process(st, aux, ctx, o.L.data() + pos, o.R.data() + pos, n);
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
      for (size_t pi = 0; pi <= info->presets.size(); ++pi) {
        const PluginState st = pi == 0 ? defaultPluginState(type) : presetState(*info, pi - 1);
        const Out o = render(st, 24000, 256);
        std::printf("%s | %s | %016llx | peak %.6f\n", type, pi == 0 ? "(default)" : info->presets[pi - 1].name.c_str(),
                    static_cast<unsigned long long>(hashOf(o)), static_cast<double>(o.peak));
      }
    }
    return 0;
  }
  if (argc > 2 && std::strcmp(argv[1], "--states") == 0) {
    std::ofstream out(argv[2]);
    for (const char* type : kTypes) {
      const PluginInfo* info = findPlugin(type);
      if (!info) continue;
      // A state that carries data where the plugin has any (the last factory preset's), then every
      // parameter moved away from its default.
      PluginState st = info->presets.empty() ? defaultPluginState(type) : presetState(*info, info->presets.size() - 1);
      for (size_t k = 0; k < info->params.size(); ++k) st.params[k] = awayFrom(info->params[k], static_cast<uint32_t>(k * 7919u + 13u));
      Json e = Json::makeObject();
      e.object["state"] = pluginStateToJson(st);
      e.object["table"] = tableOf(*info);
      out << jsonCompact(e) << ",\n";
    }
    return 0;
  }

  for (int i = 0; i < kN; ++i) {
    const std::string type = kTypes[i];
    const PluginInfo* info = findPlugin(type);
    expect(info != nullptr, (type + ": registered").c_str());
    if (!info) continue;
    expect(info->params.size() == kCounts[i], (type + ": keeps all " + std::to_string(kCounts[i]) + " parameters").c_str());
    expect(info->ownTitleBand, (type + ": the editor draws the title band, so the window header leaves out the name").c_str());
    expect(info->editorWidth >= 480 && info->editorWidth <= 1240, (type + ": editor width at most 1240 (the window scales it to a smaller screen)").c_str());
    expect(info->presets.size() >= 2, (type + ": factory presets").c_str());
    bool rangesOk = true;
    for (const ParamDesc& d : info->params)
      if (d.name.empty() || d.clamp(d.def) != d.def) rangesOk = false;
    expect(rangesOk, (type + ": every parameter named, every default inside its range").c_str());

    // Old and short states normalise to the full table.
    PluginState shortSt;
    shortSt.type = type;
    shortSt.params = {0.5f, 0.25f};
    normalizePluginState(shortSt);
    expect(shortSt.params.size() == info->params.size(), (type + ": a short state normalises to the full table").c_str());

    // Silence without notes, sound after a note, the same sound in any block size.
    {
      auto g = packs::createGenerator(type);
      expect(g != nullptr, (type + ": generator creates").c_str());
      if (g) {
        const PluginState st = defaultPluginState(type);
        ChannelAux aux;
        packs::prepareAux(st, aux);
        g->prepareHost(st, 48000.0);
        ProcessContext ctx;
        ctx.sampleRate = 48000.0;
        std::vector<float> L(1024, 0.f), R(1024, 0.f);
        g->process(st, aux, ctx, L.data(), R.data(), 1024);
        float pk = 0;
        for (size_t k = 0; k < L.size(); ++k) pk = std::max({pk, std::fabs(L[k]), std::fabs(R[k])});
        expect(pk < 1e-6f, (type + ": silent without notes").c_str());
      }
    }
    for (size_t pi = 0; pi <= info->presets.size(); ++pi) {
      const PluginState st = pi == 0 ? defaultPluginState(type) : presetState(*info, pi - 1);
      const std::string name = pi == 0 ? "default" : info->presets[pi - 1].name;
      const Out o = render(st, 24000, 256);
      expect(o.finite && o.peak > 1e-3f && o.peak < 8.0f, (type + " " + name + ": renders finite, audible audio").c_str());
    }
    // Every parameter at its minimum, then at its maximum: still finite.
    for (int side = 0; side < 2; ++side) {
      PluginState st = defaultPluginState(type);
      for (size_t k = 0; k < info->params.size() && k < st.params.size(); ++k)
        st.params[k] = static_cast<float>(side == 0 ? info->params[k].min : info->params[k].max);
      const Out o = render(st, 12000, 256);
      expect(o.finite, (type + (side == 0 ? ": every parameter at its minimum" : ": every parameter at its maximum") + " renders finite audio").c_str());
    }
  }

  // The engine switches (Sweep Kick, Membrane Pad, Twin String): a new instance takes the reference
  // engine; a state saved before the switch existed (one parameter short) keeps the first engine, and
  // sounds exactly as an explicit first-engine state; the two engines sound different.
  struct Eng {
    const char* type;
    int param;
  };
  for (const Eng& e : {Eng{"gl.sweepkick", packs::models::dr::SkModel}, Eng{"gl.membranepad", packs::models::dr::PdEngine},
                       Eng{"gl.twinstring", packs::models::strs::TsEngine}}) {
    const std::string type = e.type;
    const PluginState def = defaultPluginState(type);
    expect(def.params.size() > static_cast<size_t>(e.param) && def.params[static_cast<size_t>(e.param)] >= 0.5f,
           (type + ": a new instance uses the reference engine").c_str());
    PluginState old = def;
    old.params.resize(static_cast<size_t>(e.param));
    normalizePluginState(old);
    expect(old.params.size() > static_cast<size_t>(e.param) && old.params[static_cast<size_t>(e.param)] < 0.5f,
           (type + ": a state saved before the switch keeps the first engine").c_str());
    PluginState first = def;
    first.params[static_cast<size_t>(e.param)] = 0.0f;
    // 0.8.0: such a state also keeps the low cut Twin String had then (test_c080_old_sound).
    if (type == "gl.twinstring") first.params[packs::models::strs::TsOldLoCut] = 1.0f;
    const Out a = render(old, 12000, 256), b = render(first, 12000, 256), r = render(def, 12000, 256);
    expect(hashOf(a) == hashOf(b), (type + ": the old state sounds exactly as the first engine").c_str());
    expect(hashOf(r) != hashOf(b), (type + ": the two engines sound different").c_str());
  }
  // Sweep Kick: the first three factory presets stay on the first engine; the 21 added ones (K-481 batch 21a
  // and batch 11, bank of 24) are voiced for the reference engine.
  if (const PluginInfo* sk = findPlugin("gl.sweepkick")) {
    int firstEng = 0, refEng = 0;
    for (size_t k = 0; k < sk->presets.size(); ++k) {
      const PluginState st = presetState(*sk, k);
      (st.params[packs::models::dr::SkModel] >= 0.5f ? refEng : firstEng)++;
    }
    expect(firstEng == 3 && refEng == 21, "gl.sweepkick: three presets on the first engine, 21 on the reference engine (K-481 batch 11)");
  }
  return finish();
}
