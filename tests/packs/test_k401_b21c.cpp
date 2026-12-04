// Gridline - the redrawn EQ, filter and dynamics editors of round 21, batch 3 (Parametric EQ, Curve EQ,
// Morph EQ, Biquad Filter, Quick Lowpass, Bass Boost, Limiter, Transient Split): the editors change the
// drawing only. This checks that every plugin keeps its parameters (count, names, ranges, defaults), that
// each editor takes the plugin header's title band (the window header leaves the name out), and that the
// default state and every factory preset process finite, block-size independent audio, with silence in
// giving silence out.
//
// Dev modes (not run by ctest), used to prove that the sound did not change:
//   gridline_test_k401_b21c --hashes   prints one line per type and preset: a hash of the processed
//                                      samples (run with the build before and after the editor change
//                                      and compare the two outputs)
//   gridline_test_k401_b21c --states <file>   writes one fixture line per type (a state with every
//                                      parameter away from its default, and the parameter table) in
//                                      the format of tests/fixtures/k401_main_states.json
//   gridline_test_k401_b21c --ids      prints the switch and knob parameter numbers that
//                                      tests/k401_b21c_app.cmake drives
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
#include "../../src/core/PluginParams.h"
#include "../../src/packs/dynamics/dynamics.h"
#include "../../src/packs/utility/utility.h"
#include "../Check.h"

using namespace gl;

namespace {

struct Kind {
  const char* type;
  size_t count;
};
const Kind kTypes[8] = {{"gl.eq", 86},     {"gl.drawneq", 99},   {"gl.bankeq", 945},  {"gl.freefilter", 7},
                        {"gl.fastlp", 5},  {"gl.bassboost", 3},  {"gl.limiter", 26},  {"gl.transplit", 73}};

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
  uint32_t seed = 21321u;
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
  auto fx = gl::createEffect(st.type);  // the engine's own effects (Parametric EQ, Limiter) and the packs'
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
    std::printf("eq switch %d knob %d graph %d %d wheel %d\n", pp::EqHQ, pp::eqParam(3, pp::EqFreq), pp::eqParam(4, pp::EqFreq),
                pp::eqParam(4, pp::EqGain), pp::eqFl(4, pp::EqWidth));
    std::printf("drawneq switch %d knob %d point %d morph %d %d\n", int(utility::CePhase), int(utility::CeShift), utility::cePoint(0, 11),
                int(utility::CeMorphX), int(utility::CeMorphY));
    std::printf("bankeq switch %d knob %d band %d\n", int(utility::BqOversample), int(utility::BqSmooth), utility::bqValue(0, 0, 15));
    std::printf("freefilter switch %d knob %d graph %d %d\n", int(utility::FfDc), int(utility::FfFreq), int(utility::FfFreq), int(utility::FfQK));
    std::printf("fastlp switch %d knob %d graph %d %d\n", int(utility::QlModel), int(utility::QlCutK), int(utility::QlCutK), int(utility::QlResK));
    std::printf("bassboost switch %d knob %d graph %d %d\n", int(utility::BbModel), int(utility::BbAmount), int(utility::BbFreq), int(utility::BbAmount));
    std::printf("limiter switch %d knob %d view %d knee %d\n", int(pp::LimSafety), int(pp::LimGain), int(pp::LimView), int(pp::LimCompKnee));
    std::printf("transplit switch %d knob %d\n", int(dynamics::TsLookahead), int(dynamics::TsSensitivity));
    return 0;
  }
  {  // tests/k401_b21c_app.cmake drives these parameters by number (a switch and a knob per editor, the graphs' parameters).
    using namespace packs;
    expect(pp::EqHQ == 66 && pp::eqParam(3, pp::EqFreq) == 16, "app test: Parametric EQ high quality / band 4 frequency are 66 / 16");
    expect(pp::eqParam(4, pp::EqFreq) == 21 && pp::eqParam(4, pp::EqGain) == 22 && pp::eqFl(4, pp::EqWidth) == 60,
           "app test: Parametric EQ band 5 frequency / gain / width are 21 / 22 / 60");
    expect(utility::CePhase == 98 && utility::CeShift == 95 && utility::cePoint(0, 11) == 11 && utility::CeMorphX == 92 && utility::CeMorphY == 93,
           "app test: Curve EQ phase / shift / point A12 / morph X, Y are 98 / 95 / 11 / 92, 93");
    expect(utility::BqOversample == 6 && utility::BqSmooth == 3 && utility::bqValue(0, 0, 15) == 29, "app test: Morph EQ oversample / smooth / band 16 are 6 / 3 / 29");
    expect(utility::FfDc == 4 && utility::FfFreq == 1 && utility::FfQK == 6, "app test: Biquad Filter remove DC / frequency / Q are 4 / 1 / 6");
    expect(utility::QlModel == 2 && utility::QlCutK == 3 && utility::QlResK == 4, "app test: Quick Lowpass engine / cutoff / resonance are 2 / 3 / 4");
    expect(utility::BbModel == 2 && utility::BbAmount == 1 && utility::BbFreq == 0, "app test: Bass Boost engine / amount / frequency are 2 / 1 / 0");
    expect(pp::LimSafety == 18 && pp::LimGain == 0 && pp::LimView == 19 && pp::LimCompKnee == 10, "app test: Limiter safety / gain / page / knee are 18 / 0 / 19 / 10");
    expect(dynamics::TsLookahead == 21 && dynamics::TsSensitivity == 9 && dynamics::TsModel == 27,
           "app test: Transient Split look-ahead / sensitivity / engine are 21 / 9 / 27");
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
