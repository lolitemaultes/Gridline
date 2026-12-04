// Gridline - the redrawn synth editors of batch 16 (DCO Synth gl.dcosynth, FM Duo gl.fmduo, Hex Synth
// gl.hexsynth, Twin VA gl.twinva, Pocket Synth gl.pocketsynth, Sample Keys gl.samplekeys): the editors
// change the drawing only. This checks that the plugins
// keep every parameter (count, ids, names, ranges, defaults), that the editors take the plugin header's
// title band (the window header leaves the name out), and that the default state and every factory
// preset render finite, audible, block-size independent audio.
//
// Dev modes (not run by ctest), used to prove that the sound did not change:
//   gridline_test_k401_batch16 --hashes          prints one line per type and preset: a hash of the
//                                                rendered samples (run with the build before and after
//                                                the editor change and compare the two outputs)
//   gridline_test_k401_batch16 --states <file>   writes one fixture line per type (a state with every
//                                                parameter away from its default, and the parameter
//                                                table) in the format of tests/fixtures/k401_main_states.json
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
#include "../../src/packs/synths/dco.h"
#include "../../src/packs/synths/hex.h"
#include "../../src/packs/synths/pocket.h"
#include "../../src/packs/synths/samplekeys.h"
#include "../../src/packs/synths/va.h"
#include "../Check.h"

using namespace gl;

namespace {

constexpr int kN = 6;
const char* const kTypes[kN] = {"gl.dcosynth", "gl.fmduo", "gl.hexsynth", "gl.twinva", "gl.pocketsynth", "gl.samplekeys"};
const size_t kCounts[kN] = {174, 22, 340, 81, 43, 15};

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
  const Ev evs[3] = {{0, true, 1, 60.0}, {64, true, 2, 67.0}, {total / 2, false, 1, 60.0}};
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
      // A state that carries drawn data where the plugin has any (the last factory preset's), then every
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

  // tests/k401_batch16_app.cmake drives these parameters by number (a switch, where the plugin has one, and a
  // knob per editor).
  {
    using namespace packs::synths;
    expect(dco::DcDco2On == 12 && dco::DcReso == 38, "app test: DCO Synth DCO 2 on / resonance are 12 / 38");
    expect(dco::FdM1Coarse == 3, "app test: FM Duo modulator 1 coarse is 3");
    expect(hex::HxOscOn == 25 && hex::HxCutoff == 15, "app test: Hex Synth osc 1 on / cutoff are 25 / 15");
    expect(va::TwMono == 44 && va::TwReso == 19, "app test: Twin VA mono / resonance are 44 / 19");
    expect(pocket::PkDelay == 28 && pocket::PkPeak == 9, "app test: Pocket Synth delay on / peak are 28 / 9");
    expect(skeys::SkMuffle == 4, "app test: Sample Keys muffle is 4");
  }
  for (int i = 0; i < kN; ++i) {
    const std::string type = kTypes[i];
    const PluginInfo* info = findPlugin(type);
    expect(info != nullptr, (type + ": registered").c_str());
    if (!info) continue;
    expect(info->params.size() == kCounts[i], (type + ": keeps all " + std::to_string(kCounts[i]) + " parameters").c_str());
    expect(info->ownTitleBand, (type + ": the editor draws the title band, so the window header leaves out the name").c_str());
    expect(info->editorWidth >= 600 && info->editorWidth <= 1100, (type + ": editor width fits a 1280 px screen").c_str());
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
      // Sample Keys plays sound sets from the reference install; without one it is silent by design.
      const bool canSound = type != "gl.samplekeys" || !packs::synths::skeys::keySetNames().empty();
      expect(o.finite && (!canSound || o.peak > 1e-3f) && o.peak < 8.0f, (type + " " + name + ": renders finite, audible audio").c_str());
    }
    {
      const PluginState st = defaultPluginState(type);
      const Out a = render(st, 12000, 64), b = render(st, 12000, 997);
      float diff = 0;
      for (size_t k = 0; k < a.L.size(); ++k) diff = std::max(diff, std::fabs(a.L[k] - b.L[k]));
      expect(a.finite && b.finite && diff < 1e-4f, (type + ": the same sound in blocks of 64 and 997 frames").c_str());
    }
  }
  return finish();
}
