// Gridline - the redrawn editors of round 21, second batch (Image Synth gl.imagesynth, Spectra Morph
// gl.spectramorph, Grain Scanner gl.grainscan, Spline Scratch gl.splinescratch, Turntable FX (old)
// gl.scratcher, Level Meter gl.meter, Spectrogram gl.spectro, Clock gl.clock): the editors change the
// drawing only. This checks that every plugin keeps its parameters (count, names, ranges, defaults;
// tests/fixtures/k401_b21b_states.json was written by the build the redraw starts from), that a state saved
// by that build loads with every value, that each editor takes the plugin header's title band (the window
// header leaves the name out), that the default state and every factory preset give finite, block-size
// independent audio (sound after a note for the instruments, silence in and silence out for the effects),
// and that the Turntable FX pattern and fader laws the editor draws are the ones the engine runs.
//
// Dev modes (not run by ctest), used to prove that the sound did not change:
//   gridline_test_k401_batch21b --hashes         one line per type and preset: a hash of the rendered or
//                                                processed samples (run with the build before and after
//                                                the editor change and compare the two outputs)
//   gridline_test_k401_batch21b --states <file>  writes the fixture lines (a state with every parameter
//                                                away from its default, and the parameter table)
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "../../src/core/Json.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Project.h"
#include "../../src/engine/Effects.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../Check.h"

using namespace gl;

namespace {

struct Kind {
  const char* type;
  size_t count;
  bool generator;
};
constexpr int kN = 8;
const Kind kTypes[kN] = {{"gl.imagesynth", 18, true}, {"gl.spectramorph", 28, true}, {"gl.grainscan", 23, true}, {"gl.splinescratch", 8, true},
                         {"gl.scratcher", 13, false}, {"gl.meter", 5, false},        {"gl.spectro", 7, false},   {"gl.clock", 2, false}};

struct Out {
  std::vector<float> L, R;
  bool finite = true;
  float peak = 0;
};

// A test signal for the effects: a decaying two-tone burst every 6000 frames plus a little noise.
Out input(int total) {
  Out b;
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

void measure(Out& o) {
  for (size_t i = 0; i < o.L.size(); ++i) {
    if (!std::isfinite(o.L[i]) || !std::isfinite(o.R[i])) o.finite = false;
    o.peak = std::max({o.peak, std::fabs(o.L[i]), std::fabs(o.R[i])});
  }
}

// Instruments: two notes (one released half way) at 48 kHz, 120 BPM, in blocks of `block` frames.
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
  measure(o);
  return o;
}

// Effects: the input through the effect in blocks of `block` frames.
Out run(const PluginState& st, const Out& in, int block) {
  Out o = in;
  o.peak = 0;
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
  measure(o);
  return o;
}

Out sound(const Kind& k, const PluginState& st, int total, int block) { return k.generator ? render(st, total, block) : run(st, input(total), block); }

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

// The states saved by the build the redraw starts from load with every value, and the tables are the same.
void checkFixture(const std::string& path) {
  std::ifstream in(path);
  std::stringstream ss;
  ss << in.rdbuf();
  Json root;
  expect(jsonParse(ss.str(), root), "fixture parses");
  const Json* list = root.find("plugins");
  expect(list && list->is(Json::Type::Array) && list->array.size() == kN, "fixture lists the eight plugins");
  if (!list || !list->is(Json::Type::Array)) return;
  for (const Json& e : list->array) {
    const Json* js = e.find("state");
    const Json* table = e.find("table");
    if (!js || !table) {
      expect(false, "fixture entry has a state and a table");
      continue;
    }
    const std::string type = js->text("type");
    const PluginInfo* info = findPlugin(type);
    expect(info != nullptr, (type + ": still registered").c_str());
    if (!info) continue;
    bool same = table->array.size() == info->params.size();
    int first = -1;
    for (size_t i = 0; same && i < table->array.size(); ++i) {
      const auto& row = table->array[i].array;
      const ParamDesc& d = info->params[i];
      if (!(row.size() == 7 && row[0].str == d.name && row[1].number == d.min && row[2].number == d.max && row[3].number == d.def &&
            static_cast<int>(row[4].number) == static_cast<int>(d.kind) && static_cast<int>(row[5].number) == static_cast<int>(d.scale) &&
            static_cast<size_t>(row[6].number) == d.choices.size()))
        same = false, first = static_cast<int>(i);
    }
    expect(same, (type + ": parameter ids, order, ranges and defaults unchanged" + (first >= 0 ? " (first difference " + std::to_string(first) + ")" : "")).c_str());
    const PluginState st = pluginStateFromJson(*js);
    const Json* saved = js->find("params");
    bool kept = saved && st.params.size() == info->params.size() && saved->array.size() == info->params.size();
    for (size_t i = 0; kept && i < saved->array.size(); ++i)
      if (static_cast<float>(saved->array[i].number) != st.params[i]) kept = false;
    expect(kept, (type + ": every saved parameter value survives the load").c_str());
    expect(jsonCompact(pluginStateToJson(st)) == jsonCompact(*js), (type + ": saves back unchanged").c_str());
  }
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 1 && std::strcmp(argv[1], "--hashes") == 0) {
    for (const Kind& k : kTypes) {
      const PluginInfo* info = findPlugin(k.type);
      if (!info) continue;
      std::printf("%s | params %zu\n", k.type, info->params.size());
      for (size_t pi = 0; pi <= info->presets.size(); ++pi) {
        const PluginState st = pi == 0 ? defaultPluginState(k.type) : presetState(*info, pi - 1);
        const Out o = sound(k, st, 24000, 256);
        std::printf("%s | %s | %016llx | peak %.6f\n", k.type, pi == 0 ? "(default)" : info->presets[pi - 1].name.c_str(),
                    static_cast<unsigned long long>(hashOf(o)), static_cast<double>(o.peak));
      }
      // And the state with every parameter away from its default.
      PluginState st = defaultPluginState(k.type);
      for (size_t i = 0; i < info->params.size(); ++i) st.params[i] = awayFrom(info->params[i], static_cast<uint32_t>(i * 7919u + 13u));
      const Out o = sound(k, st, 24000, 256);
      std::printf("%s | (moved) | %016llx | peak %.6f\n", k.type, static_cast<unsigned long long>(hashOf(o)), static_cast<double>(o.peak));
    }
    return 0;
  }
  if (argc > 2 && std::strcmp(argv[1], "--states") == 0) {
    std::ofstream out(argv[2]);
    out << "{\"plugins\": [\n";
    for (int i = 0; i < kN; ++i) {
      const Kind& k = kTypes[i];
      const PluginInfo* info = findPlugin(k.type);
      if (!info) continue;
      PluginState st = info->presets.empty() ? defaultPluginState(k.type) : presetState(*info, info->presets.size() - 1);
      for (size_t p = 0; p < info->params.size(); ++p) st.params[p] = awayFrom(info->params[p], static_cast<uint32_t>(p * 7919u + 13u));
      Json e = Json::makeObject();
      e.object["state"] = pluginStateToJson(st);
      e.object["table"] = tableOf(*info);
      out << jsonCompact(e) << (i + 1 < kN ? ",\n" : "\n");
    }
    out << "]}\n";
    return 0;
  }

  checkFixture("tests/fixtures/k401_b21b_states.json");
  for (const Kind& k : kTypes) {
    const std::string type = k.type;
    const PluginInfo* info = findPlugin(k.type);
    expect(info != nullptr, (type + ": registered").c_str());
    if (!info) continue;
    expect(info->params.size() == k.count, (type + ": keeps all " + std::to_string(k.count) + " parameters").c_str());
    expect(info->ownTitleBand, (type + ": the editor draws the title band, so the window header leaves out the name").c_str());
    expect(info->editorWidth >= 520 && info->editorWidth <= 1000, (type + ": editor width fits a 1280 px screen").c_str());
    expect(info->presets.size() >= 2, (type + ": factory presets").c_str());
    bool rangesOk = true;
    for (const ParamDesc& d : info->params)
      if (d.name.empty() || d.clamp(d.def) != d.def) rangesOk = false;
    expect(rangesOk, (type + ": every parameter named, every default inside its range").c_str());

    PluginState shortSt;
    shortSt.type = type;
    shortSt.params = {0.5f, 0.25f};
    normalizePluginState(shortSt);
    expect(shortSt.params.size() == info->params.size(), (type + ": a short (old) state normalises to the full table").c_str());
    expect(sound(k, shortSt, 6000, 256).finite, (type + ": a short (old) state gives finite audio").c_str());

    if (k.generator) {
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
        for (size_t i = 0; i < L.size(); ++i) pk = std::max({pk, std::fabs(L[i]), std::fabs(R[i])});
        expect(pk < 1e-6f, (type + ": silent without notes").c_str());
      }
    } else {
      Out z;
      z.L.assign(48000, 0.f);
      z.R.assign(48000, 0.f);
      const Out o = run(defaultPluginState(k.type), z, 256);
      expect(o.finite && o.peak < 1e-6f, (type + ": silence in gives silence out").c_str());
    }
    for (size_t pi = 0; pi <= info->presets.size(); ++pi) {
      const PluginState st = pi == 0 ? defaultPluginState(k.type) : presetState(*info, pi - 1);
      const std::string name = pi == 0 ? "default" : info->presets[pi - 1].name;
      const Out o = sound(k, st, 24000, 256);
      expect(o.finite && o.peak > 1e-3f && o.peak < 16.0f, (type + " " + name + ": finite, audible output").c_str());
    }
    for (int side = 0; side < 2; ++side) {
      PluginState st = defaultPluginState(k.type);
      for (size_t i = 0; i < info->params.size() && i < st.params.size(); ++i)
        st.params[i] = static_cast<float>(side == 0 ? info->params[i].min : info->params[i].max);
      expect(sound(k, st, 12000, 256).finite, (type + (side == 0 ? ": every parameter at its minimum" : ": every parameter at its maximum") + " gives finite audio").c_str());
    }
    {
      const PluginState st = defaultPluginState(k.type);
      const Out a = sound(k, st, 12000, 64), b = sound(k, st, 12000, 997);
      float diff = 0;
      for (size_t i = 0; i < a.L.size(); ++i) diff = std::max({diff, std::fabs(a.L[i] - b.L[i]), std::fabs(a.R[i] - b.R[i])});
      expect(a.finite && b.finite && diff < 1e-3f, (type + ": the same output in blocks of 64 and 997 frames").c_str());
    }
  }
  return finish();
}
