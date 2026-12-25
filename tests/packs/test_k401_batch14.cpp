// Gridline - the redrawn sampler and stand-in editors (Folio gl.waveprogram, Multisampler gl.multisampler,
// Preset Stand-in gl.flex): the editors change the drawing only. This checks that the plugins keep every
// parameter (count, ids, names, ranges, defaults), that the editors take the plugin header's title band (the
// window header leaves the name out), that the default state, every factory preset and a program with every
// Folio bus on render finite, audible, block-size independent audio, that Folio's program switches (kept in
// the plugin's data, edited by the new editor) change only the field they name, and that the stand-in's table
// of the controls it plays (the editor greys the others) matches what the engine really reads.
//
// Dev modes (not run by ctest), used to prove that the sound did not change:
//   gridline_test_k401_batch14 --hashes          one line per type and state: a hash of the rendered samples
//   gridline_test_k401_batch14 --states <file>   one fixture line per type for tests/fixtures/k401_main_states.json
//   gridline_test_k401_batch14 --reads           per stand-in engine, the controls whose change changes the sound
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include "../../src/core/FlexStandin.h"
#include "../../src/core/Json.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Project.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/flex/flex_reads.h"
#include "../../src/packs/samplers/dwave.h"
#include "../../src/packs/samplers/dwave_edit.h"
#include "../../src/packs/samplers/samplers.h"
#include "../Check.h"

using namespace gl;

namespace {

const char* const kTypes[3] = {"gl.waveprogram", "gl.multisampler", "gl.flex"};
const size_t kCounts[3] = {32, 33, 50};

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

// A Folio program with two zones (the built-in tone) and every program bus, drive and option switched on.
std::string folioProgram() {
  using namespace packs::samplers::dw;
  DwProgram p;
  p.name = "Test program";
  p.playMode = 0, p.glideAuto = true, p.driveOn[0] = p.driveOn[1] = true, p.delayOn = p.pingPong = p.revOn = p.choOn = true, p.hq = true;
  p.plfo[0].wave = 2, p.plfo[1].wave = 4, p.plfo[1].sync = true;
  DwZone lo, hi;
  lo.path = hi.path = "builtin:tomlo";
  lo.name = "Low", hi.name = "High";
  lo.lo = 0, lo.hi = 63, lo.root = 48, lo.loopMode = 2, lo.loopStart = 2000, lo.loopEnd = 9000;
  hi.lo = 64, hi.hi = 127, hi.root = 72, hi.vlo = 40;
  hi.f[0].type = 1, hi.f[0].cut = 0.6f, hi.f[0].res = 0.4f, hi.f[1].type = 2, hi.f[1].cut = 0.3f;
  p.zones = {lo, hi};
  return formatProgram(p);
}

// The states the sound is compared on: default, every preset, and (per type) one with drawn data.
std::vector<std::pair<std::string, PluginState>> statesOf(const std::string& type) {
  std::vector<std::pair<std::string, PluginState>> v;
  const PluginInfo* info = findPlugin(type);
  if (!info) return v;
  v.push_back({"(default)", defaultPluginState(type)});
  for (size_t pi = 0; pi < info->presets.size(); ++pi) v.push_back({info->presets[pi].name, presetState(*info, pi)});
  PluginState d = defaultPluginState(type);
  if (type == "gl.waveprogram") {
    d.data = folioProgram();
    for (int k = 0; k < packs::samplers::dw::DwCount; ++k) d.params[static_cast<size_t>(k)] = 0.3f + 0.02f * static_cast<float>(k % 17);
    v.push_back({"(program with every bus)", d});
  } else if (type == "gl.flex") {
    for (const char* preset : {"Warm Analog Pad", "Grand Piano", "Glass Bell", "Big Room Kit", "Nylon Guitar", "Sub Wobble Bass"}) {
      PluginState s = defaultPluginState(type);
      s.data = flex::makeData("Test pack", preset);
      v.push_back({std::string("(") + preset + ")", s});
    }
  } else if (type == "gl.multisampler") {
    d.params[packs::samplers::MsFilterType] = 1, d.params[packs::samplers::MsLfoPitch] = 40, d.params[packs::samplers::MsLfoPan] = 0.5f;
    v.push_back({"(filter and LFO)", d});
  }
  return v;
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

// One category per stand-in engine.
int catOfEngine(int e) {
  for (int c = 1; c < flex::CatCount; ++c)
    if (flex::engineOf(c) == e) return c;
  return flex::Neutral;
}

// Does moving control k (to 15 % and to 85 % of its range from its default) change what the stand-in of
// category `cat` plays? `loud` raises the stand-in's level by 12 dB (the limiter acts above -6 dBFS).
bool changesSound(int cat, int k, bool loud = false) {
  PluginState base = defaultPluginState(flex::kType);
  base.data = flex::makeData("Test pack", "Test preset");
  base.params[flex::PTemplate] = static_cast<float>(cat);
  if (loud) base.params[flex::PLevel] = 12.0f;
  const ParamDesc& d = findPlugin(flex::kType)->params[static_cast<size_t>(k)];
  // Three seconds (a note held for one and a half): long enough for the delay's first echoes and the release.
  const Out ref = render(base, 144000, 512);
  for (double f : {0.15, 0.85}) {
    PluginState s = base;
    s.params[static_cast<size_t>(k)] = static_cast<float>(d.min + (d.max - d.min) * f);
    const Out o = render(s, 144000, 512);
    for (size_t i = 0; i < o.L.size(); ++i)
      if (std::fabs(o.L[i] - ref.L[i]) > 1e-7f || std::fabs(o.R[i] - ref.R[i]) > 1e-7f) return true;
  }
  return false;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 1 && std::strcmp(argv[1], "--hashes") == 0) {
    for (const char* type : kTypes)
      for (const auto& [name, st] : statesOf(type)) {
        const Out o = render(st, 24000, 256);
        std::printf("%s | %s | %016llx | peak %.6f\n", type, name.c_str(), static_cast<unsigned long long>(hashOf(o)), static_cast<double>(o.peak));
      }
    return 0;
  }
  if (argc > 2 && std::strcmp(argv[1], "--states") == 0) {
    std::ofstream out(argv[2]);
    for (const char* type : kTypes) {
      const PluginInfo* info = findPlugin(type);
      if (!info) continue;
      PluginState st = statesOf(type).back().second;  // the one with drawn data
      for (size_t k = 0; k < info->params.size(); ++k) st.params[k] = awayFrom(info->params[k], static_cast<uint32_t>(k * 7919u + 13u));
      Json e = Json::makeObject();
      e.object["state"] = pluginStateToJson(st);
      e.object["table"] = tableOf(*info);
      out << jsonCompact(e) << ",\n";
    }
    return 0;
  }
  if (argc > 1 && std::strcmp(argv[1], "--reads") == 0) {
    for (int e = 0; e < flex::EngineCount; ++e) {
      const int cat = catOfEngine(e);
      std::printf("engine %s (category %s):", flex::engineName(e), flex::catName(cat));
      for (int k = 0; k < flex::PCount; ++k)
        if (k != flex::PTemplate && !changesSound(cat, k)) std::printf(" -%s", findPlugin(flex::kType)->params[static_cast<size_t>(k)].name.c_str());
      std::printf("\n");
    }
    return 0;
  }

  for (int i = 0; i < 3; ++i) {
    const std::string type = kTypes[i];
    const PluginInfo* info = findPlugin(type);
    expect(info != nullptr, (type + ": registered").c_str());
    if (!info) continue;
    expect(info->params.size() == kCounts[i], (type + ": keeps all " + std::to_string(kCounts[i]) + " parameters").c_str());
    expect(info->ownTitleBand, (type + ": the editor draws the title band, so the window header leaves out the name").c_str());
    expect(info->editorWidth >= 900 && info->editorWidth <= 1100, (type + ": editor width fits a 1280 px screen").c_str());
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
    for (const auto& [name, st] : statesOf(type)) {
      const Out o = render(st, 24000, 256);
      expect(o.finite && o.peak > 1e-3f && o.peak < 8.0f, (type + " " + name + ": renders finite, audible audio").c_str());
    }
    {
      const PluginState st = statesOf(type).back().second;
      const Out a = render(st, 12000, 64), b = render(st, 12000, 997);
      float diff = 0;
      for (size_t k = 0; k < a.L.size(); ++k) diff = std::max(diff, std::fabs(a.L[k] - b.L[k]));
      expect(a.finite && b.finite && diff < 1e-4f, (type + ": the same sound in blocks of 64 and 997 frames").c_str());
    }
  }

  // Folio: the editor's program switches live in the plugin data (WP1 text). An edit changes the one field
  // and keeps every other one (zones, names, paths, trigger groups, MIDI state), byte for byte where unchanged.
  {
    using namespace packs::samplers::dw;
    const std::string text = folioProgram();
    DwProgram a;
    expect(parseProgram(text, a) && formatProgram(a) == text, "Folio: the program text reads and writes back unchanged");
    std::string edited = text;
    expect(editProgram(edited, [](DwProgram& p) { p.pingPong = !p.pingPong; }), "Folio: a program switch edit applies");
    DwProgram b;
    expect(parseProgram(edited, b) && b.pingPong != a.pingPong, "Folio: the edit changes ping-pong");
    b.pingPong = a.pingPong;
    expect(formatProgram(b) == text, "Folio: the edit changes nothing else");
    std::string same = text;
    expect(!editProgram(same, [](DwProgram&) {}) && same == text, "Folio: an edit that changes nothing leaves the data alone");
    std::string empty;
    expect(editProgram(empty, [](DwProgram& p) { p.playMode = 1; }), "Folio: an empty state takes an edit");
    DwProgram c;
    expect(parseProgram(empty, c) && c.playMode == 1 && c.zones.empty(), "Folio: the empty state keeps no zones (the built-in tone plays)");
    PluginState st = defaultPluginState("gl.waveprogram");
    st.data = empty;
    const Out o = render(st, 12000, 256);
    expect(o.finite && o.peak > 1e-3f, "Folio: the edited empty state still plays the built-in tone");
  }

  // K-535: Flex's delay modulation/tone and reverb modulation/rate reach the stand-in's delay and reverb. The
  // parameter audit renders 0.6 s, before the first echo, so it cannot hear them: here each one is moved from 0.1
  // to 0.9 over a 3 s render (a note held for 1.5 s, the default two-beat echo and the reverb tail).
  {
    using namespace flex;
    PluginState base = defaultPluginState(kType);
    base.data = makeData("Test pack", "Test preset");
    base.params[PTemplate] = static_cast<float>(catOfEngine(EAnalog));
    base.params[DlyOn] = 1, base.params[RevOn] = 1, base.params[DlyMix] = 0.8f, base.params[RevMix] = 0.8f;
    const struct { int k; const char* name; } fx4[4] = {
        {DlyMod, "Delay modulation"}, {DlyColor, "Delay tone"}, {RevMod, "Reverb modulation"}, {RevModSpeed, "Reverb modulation rate"}};
    for (const auto& c : fx4) {
      PluginState lo = base, hi = base;
      lo.params[static_cast<size_t>(c.k)] = 0.1f, hi.params[static_cast<size_t>(c.k)] = 0.9f;
      if (c.k == RevModSpeed) lo.params[RevMod] = hi.params[RevMod] = 0.9f;  // the rate needs some depth
      const Out a = render(lo, 144000, 512), b = render(hi, 144000, 512);
      double diff = 0;
      for (size_t i = 0; i < a.L.size(); ++i) diff = std::max(diff, static_cast<double>(std::fabs(a.L[i] - b.L[i])));
      expect(a.finite && b.finite && diff > 1e-4, (std::string("Flex: ") + c.name + " changes the 3 s render (max difference " +
                                                   std::to_string(diff) + ")").c_str());
    }
  }

  // The stand-in's table of controls it plays matches the engine, control by control, for every engine. The
  // limiter switch is level dependent (transparent below -6 dBFS): it is checked on a loud stand-in.
  for (int e = 0; e < flex::EngineCount; ++e) {
    const int cat = catOfEngine(e);
    int wrong = 0;
    std::string which;
    for (int k = 0; k < flex::PCount; ++k) {
      if (k == flex::PTemplate || k == flex::PPlainFx) continue;  // (PPlainFx: hidden, no control)
      const bool plays = packs::flexpack::controlPlays(cat, k);
      if (plays != changesSound(cat, k, k == flex::LimOn)) ++wrong, which += " " + findPlugin(flex::kType)->params[static_cast<size_t>(k)].name;
    }
    expect(wrong == 0, (std::string("stand-in on ") + flex::engineName(e) + ": the editor greys exactly the controls the engine ignores" +
                        (wrong ? " (wrong:" + which + ")" : std::string()))
                           .c_str());
  }
  return finish();
}
