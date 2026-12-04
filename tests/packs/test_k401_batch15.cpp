// Gridline - the redrawn editors of batch 15 (Shaper gl.shaper, Utility gl.utility, Hardware Insert
// gl.hwinsert, MIDI Out gl.midiout, Pixel Tone gl.pixeltone, Finger Bass gl.fingerbass, Enhance gl.enhance,
// Overdrive gl.overdrive): the editors change the drawing only. This checks that the plugins keep every
// parameter (count, ids, names, ranges, defaults; tests/fixtures/k401_b15_states.json was written by the
// build the redraw starts from), that a state saved by that build loads with every value, that the
// editors take the plugin header's title band, and that the default state and every factory preset
// render finite, block-size independent audio (silence in, silence out for the effects).
//
// Dev modes (not run by ctest), used to prove that the sound did not change:
//   gridline_test_k401_batch15 --hashes          one line per type and preset: a hash of the rendered
//                                                samples (run with the build before and after the editor
//                                                change and compare the two outputs)
//   gridline_test_k401_batch15 --states <file>   writes the fixture lines (a state with every parameter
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
#include "../../src/core/PluginParams.h"
#include "../../src/core/Project.h"
#include "../../src/engine/Effects.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/dynamics/dynamics.h"
#include "../../src/packs/synths/pixel.h"
#include "../../src/packs/synths/va.h"
#include "../Check.h"

using namespace gl;

namespace {

struct Kind {
  const char* type;
  bool effect;
  bool audible;  // renders sound offline (MIDI Out sends MIDI; Hardware Insert needs the audio device)
};
const Kind kTypes[8] = {{"gl.shaper", true, true},      {"gl.utility", true, true},    {"gl.hwinsert", true, false},
                        {"gl.midiout", false, false},   {"gl.pixeltone", false, true}, {"gl.fingerbass", false, true},
                        {"gl.enhance", true, true},     {"gl.overdrive", true, true}};

struct Out {
  std::vector<float> L, R;
  bool finite = true;
  float peak = 0;
};

// The effects' input: two sines and a decaying noise burst every 6000 frames (deterministic), stereo.
float inputAt(int i, int ch) {
  const double t = i / 48000.0;
  uint32_t h = static_cast<uint32_t>(i) * 2654435761u + static_cast<uint32_t>(ch) * 40503u;
  h ^= h >> 13;
  h *= 0x5bd1e995u;
  const double noise = (static_cast<double>(h & 0xFFFF) / 32767.5 - 1.0) * std::exp(-(i % 6000) / 600.0);
  return static_cast<float>(0.35 * std::sin(6.283185307 * (ch ? 220.0 : 110.0) * t) + 0.2 * std::sin(6.283185307 * 1730.0 * t) + 0.25 * noise);
}

// Rendered in blocks of `block` frames at 48 kHz, 120 BPM, playing from the song start (the Shaper's steps
// follow the transport). Instruments: two notes, one released half way. `silent`: no input / no notes.
Out render(const PluginState& st, bool effect, int total, int block, bool silent = false) {
  Out o;
  o.L.assign(static_cast<size_t>(total), 0.f);
  o.R.assign(static_cast<size_t>(total), 0.f);
  if (!silent && effect)
    for (int i = 0; i < total; ++i) o.L[static_cast<size_t>(i)] = inputAt(i, 0), o.R[static_cast<size_t>(i)] = inputAt(i, 1);
  ProcessContext ctx;
  ctx.sampleRate = 48000.0;
  ctx.tempo = 120.0;
  ctx.ppq = 96;
  ctx.playing = true;
  ctx.offline = true;
  ChannelAux aux;
  packs::prepareAux(st, aux);
  if (effect) {
    auto fx = createEffect(st.type);
    if (!fx) {
      o.finite = false;
      return o;
    }
    fx->prepareHost(st, 48000.0);
    for (int pos = 0; pos < total; pos += block) {
      const int n = std::min(block, total - pos);
      ctx.tick = pos / 48000.0 * (ctx.tempo / 60.0) * ctx.ppq;
      ctx.jumped = pos == 0;
      fx->processAux(st, aux, ctx, o.L.data() + pos, o.R.data() + pos, n);
    }
  } else {
    auto g = createGenerator(st.type);
    if (!g) {
      o.finite = false;
      return o;
    }
    g->prepareHost(st, 48000.0);
    struct Ev {
      int at;
      bool on;
      uint32_t id;
      double pitch;
    };
    const Ev evs[3] = {{0, true, 1, 48.0}, {64, true, 2, 55.0}, {total / 2, false, 1, 48.0}};
    for (int pos = 0; pos < total; pos += block) {
      const int n = std::min(block, total - pos);
      ctx.tick = pos / 48000.0 * (ctx.tempo / 60.0) * ctx.ppq;
      ctx.jumped = pos == 0;
      if (!silent)
        for (const Ev& e : evs)
          if (e.at >= pos && e.at < pos + n) {
            if (e.on) g->noteOn(e.id, e.pitch, 0.9f, e.at - pos);
            else g->noteOff(e.id, e.at - pos);
          }
      g->process(st, aux, ctx, o.L.data() + pos, o.R.data() + pos, n);
    }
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

// A value of parameter d away from its default (deterministic).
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

// States saved by the build before the redraw load unchanged; the parameter tables are the same.
void stateCompat() {
  std::ifstream in("tests/fixtures/k401_b15_states.json");
  std::stringstream ss;
  ss << in.rdbuf();
  Json root;
  expect(jsonParse(ss.str(), root), "fixture k401_b15_states.json parses");
  const Json* list = root.find("plugins");
  expect(list && list->is(Json::Type::Array) && list->array.size() == 8, "fixture lists the eight plugins");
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
    bool sameTable = table->array.size() == info->params.size();
    std::string firstDiff;
    for (size_t i = 0; sameTable && i < table->array.size(); ++i) {
      const auto& row = table->array[i].array;
      const ParamDesc& d = info->params[i];
      const bool same = row.size() == 7 && row[0].str == d.name && row[1].number == d.min && row[2].number == d.max &&
                        row[3].number == d.def && static_cast<int>(row[4].number) == static_cast<int>(d.kind) &&
                        static_cast<int>(row[5].number) == static_cast<int>(d.scale) && static_cast<size_t>(row[6].number) == d.choices.size();
      if (!same) sameTable = false, firstDiff = " (first difference at parameter " + std::to_string(i) + ")";
    }
    expect(sameTable, (type + ": all " + std::to_string(info->params.size()) + " parameter ids, names, ranges and defaults unchanged" + firstDiff).c_str());
    const PluginState st = pluginStateFromJson(*js);
    const Json* saved = js->find("params");
    bool allKept = saved && st.params.size() == info->params.size() && saved->array.size() == info->params.size();
    int lost = -1;
    for (size_t i = 0; allKept && i < saved->array.size(); ++i)
      if (static_cast<float>(saved->array[i].number) != st.params[i]) allKept = false, lost = static_cast<int>(i);
    expect(allKept, (type + ": every saved parameter value survives the load" + (lost >= 0 ? " (lost " + std::to_string(lost) + ")" : "")).c_str());
    expect(st.data == js->text("data"), (type + ": the saved data text survives the load").c_str());
    expect(jsonCompact(pluginStateToJson(st)) == jsonCompact(*js), (type + ": saves back unchanged").c_str());
  }
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 1 && std::strcmp(argv[1], "--hashes") == 0) {
    for (const Kind& k : kTypes) {
      const PluginInfo* info = findPlugin(k.type);
      if (!info) continue;
      for (size_t pi = 0; pi <= info->presets.size(); ++pi) {
        const PluginState st = pi == 0 ? defaultPluginState(k.type) : presetState(*info, pi - 1);
        const Out o = render(st, k.effect, 48000, 256);
        std::printf("%s | %s | %016llx | peak %.6f\n", k.type, pi == 0 ? "(default)" : info->presets[pi - 1].name.c_str(),
                    static_cast<unsigned long long>(hashOf(o)), static_cast<double>(o.peak));
      }
      // Every parameter away from its default (the fixture's state).
      PluginState st = info->presets.empty() ? defaultPluginState(k.type) : presetState(*info, info->presets.size() - 1);
      for (size_t q = 0; q < info->params.size(); ++q) st.params[q] = awayFrom(info->params[q], static_cast<uint32_t>(q * 7919u + 13u));
      const Out o = render(st, k.effect, 48000, 256);
      std::printf("%s | (every parameter moved) | %016llx | peak %.6f\n", k.type, static_cast<unsigned long long>(hashOf(o)),
                  static_cast<double>(o.peak));
    }
    return 0;
  }
  if (argc > 2 && std::strcmp(argv[1], "--states") == 0) {
    std::ofstream out(argv[2]);
    out << "{\"plugins\": [\n";
    for (size_t i = 0; i < 8; ++i) {
      const PluginInfo* info = findPlugin(kTypes[i].type);
      if (!info) continue;
      PluginState st = info->presets.empty() ? defaultPluginState(kTypes[i].type) : presetState(*info, info->presets.size() - 1);
      for (size_t k = 0; k < info->params.size(); ++k) st.params[k] = awayFrom(info->params[k], static_cast<uint32_t>(k * 7919u + 13u));
      Json e = Json::makeObject();
      e.object["state"] = pluginStateToJson(st);
      e.object["table"] = tableOf(*info);
      out << jsonCompact(e) << (i + 1 < 8 ? ",\n" : "\n");
    }
    out << "]}\n";
    return 0;
  }

  // tests/k401_batch15_app.cmake drives these parameters by number (a switch and a knob per editor).
  {
    using namespace pp;
    expect(ShChain == 81 && ShDrive == 57, "app test: Shaper chain / drive are 81 / 57");
    expect(UtlMono == 10 && UtlGain == 0, "app test: Utility mono / gain are 10 / 0");
    expect(HwReturnMono == 2 && HwSendGain == 3, "app test: Hardware Insert return mono / send level are 2 / 3");
    expect(MoVelCurve == 7 && moKnob(0, MoKnobValue) == 8, "app test: MIDI Out velocity curve / knob 1 are 7 / 8");
    expect(packs::synths::pixel::PxLoop == 5 && packs::synths::pixel::PxRange == 0, "app test: Pixel Tone loop / span are 5 / 0");
    expect(packs::synths::va::BbBass == 0 && packs::synths::va::BbTreble == 2, "app test: Finger Bass bass / treble are 0 / 2");
    expect(packs::dynamics::EnMode == 1 && packs::dynamics::EnAmount == 0, "app test: Enhance voicing / amount are 1 / 0");
    expect(packs::dynamics::OdBoost == 3 && packs::dynamics::OdPreAmp == 2, "app test: Overdrive x100 / pre amp are 3 / 2");
  }
  stateCompat();
  for (const Kind& k : kTypes) {
    const std::string type = k.type;
    const PluginInfo* info = findPlugin(type);
    expect(info != nullptr, (type + ": registered").c_str());
    if (!info) continue;
    expect(info->ownTitleBand, (type + ": the editor draws the title band, so the window header leaves out the name").c_str());
    expect(info->editorWidth >= 400 && info->editorWidth <= 1100, (type + ": editor width fits a 1280 px screen").c_str());
    if (type != "gl.midiout")  // a routing tool: its sound is the device it plays, so it keeps no presets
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

    {
      const Out o = render(defaultPluginState(type), k.effect, 4096, 256, true);
      expect(o.finite && o.peak < 1e-6f, (type + (k.effect ? ": silence in, silence out" : ": silent without notes")).c_str());
    }
    for (size_t pi = 0; pi <= info->presets.size(); ++pi) {
      const PluginState st = pi == 0 ? defaultPluginState(type) : presetState(*info, pi - 1);
      const std::string name = pi == 0 ? "default" : info->presets[pi - 1].name;
      const Out o = render(st, k.effect, 24000, 256);
      expect(o.finite && o.peak < 8.0f && (!k.audible || o.peak > 1e-3f), (type + " " + name + ": renders finite" + (k.audible ? ", audible" : "") + " audio").c_str());
    }
    {
      PluginState st = defaultPluginState(type);
      for (size_t q = 0; q < info->params.size(); ++q)
        if (info->params[q].kind != ParamKind::Choice) st.params[q] = static_cast<float>(q % 2 ? info->params[q].max : info->params[q].min);
      const Out o = render(st, k.effect, 12000, 256);
      expect(o.finite, (type + ": parameters at their extremes render finite audio").c_str());
    }
    if (type != "gl.shaper") {  // the Shaper's steps follow the transport per block (block-dependent by design)
      const PluginState st = defaultPluginState(type);
      const Out a = render(st, k.effect, 12000, 64), b = render(st, k.effect, 12000, 997);
      float diff = 0;
      for (size_t q = 0; q < a.L.size(); ++q) diff = std::max(diff, std::fabs(a.L[q] - b.L[q]));
      expect(a.finite && b.finite && diff < 1e-4f, (type + ": the same sound in blocks of 64 and 997 frames").c_str());
    }
  }
  return finish();
}
