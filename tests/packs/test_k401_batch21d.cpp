// Gridline - the redrawn effect editors of round 21, part four (Pinch gl.squeeze, Reverb gl.reverb, Hit Repeater
// gl.hitloop, Pocket FX gl.pocketrack, Band Splitter gl.splitter, Stereo Matrix gl.stereomatrix, Mute gl.mute): the
// editors change the drawing only. This checks that every plugin keeps its parameters (count, names, ranges,
// defaults), that each editor takes the plugin header's title band (the window header leaves the name out), that
// the default state and every factory preset process finite, block-size independent audio with silence in giving
// silence out, that Hit Repeater's look-ahead switch now reaches the engine (on by default, so nothing that was
// saved changes), and that the graph gestures of the Reverb and Band Splitter editors bind and snap as drawn.
//
// Dev modes (not run by ctest), used to prove that the sound did not change:
//   gridline_test_k401_batch21d --hashes          one line per type and preset: a hash of the processed samples
//                                                 (run with the build before and after the editor change and
//                                                 compare the two outputs)
//   gridline_test_k401_batch21d --states <file>   one fixture line per type (a state with every parameter away
//                                                 from its default, and the parameter table) in the format of
//                                                 tests/fixtures/k401_main_states.json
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
#include "../../src/core/PluginParams.h"
#include "../../src/core/Project.h"
#include "../../src/engine/Effects.h"
#include "../../src/engine/ReverbRoomViz.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/dynamics/dynamics.h"
#include "../../src/packs/spectral/spectral.h"
#include "../../src/packs/spectral/splitter_graph.h"
#include "../../src/packs/utility/utility.h"
#include "../Check.h"

using namespace gl;

namespace {

struct Kind {
  const char* type;
  size_t count;
};
const Kind kTypes[7] = {{"gl.squeeze", 23}, {"gl.reverb", 38}, {"gl.hitloop", 28}, {"gl.pocketrack", 140},
                        {"gl.splitter", 53}, {"gl.stereomatrix", 11}, {"gl.mute", 3}};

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
  auto fx = createEffect(st.type);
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

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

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
      // Each model / engine of the plugins whose editor binds controls by engine, at its defaults.
      auto engine = [&](int param, int n) {
        for (int m = 0; m < n; ++m) {
          PluginState st = defaultPluginState(k.type);
          st.params[static_cast<size_t>(param)] = static_cast<float>(m);
          const Buf o = run(st, in, 256);
          std::printf("%s | engine %d=%d | %016llx | peak %.6f\n", k.type, param, m, static_cast<unsigned long long>(hashOf(o)),
                      static_cast<double>(o.peak));
        }
      };
      const std::string ty = k.type;
      if (ty == "gl.squeeze") engine(packs::dynamics::SqModel, 2);
      if (ty == "gl.reverb") engine(pp::RvbModel, 3);
      if (ty == "gl.splitter") engine(packs::spectral::SpModel, 2);
      if (ty == "gl.stereomatrix") engine(packs::utility::SmClassic, 2);
    }
    return 0;
  }
  if (argc > 2 && std::strcmp(argv[1], "--states") == 0) {
    std::ofstream out(argv[2]);
    for (const Kind& k : kTypes) {
      const PluginInfo* info = findPlugin(k.type);
      if (!info) continue;
      PluginState st = info->presets.empty() ? defaultPluginState(k.type) : presetState(*info, info->presets.size() - 1);
      for (size_t i = 0; i < info->params.size(); ++i) st.params[i] = awayFrom(info->params[i], static_cast<uint32_t>(i * 7919u + 13u));
      Json e = Json::makeObject();
      e.object["state"] = pluginStateToJson(st);
      e.object["table"] = tableOf(*info);
      out << jsonCompact(e) << ",\n";
    }
    return 0;
  }

  for (const Kind& k : kTypes) {
    const std::string type = k.type;
    const PluginInfo* info = findPlugin(k.type);
    expect(info != nullptr, (type + ": registered").c_str());
    if (!info) continue;
    expect(info->params.size() == k.count, (type + ": keeps all " + std::to_string(k.count) + " parameters").c_str());
    expect(info->ownTitleBand, (type + ": the editor draws the title band, so the window header leaves out the name").c_str());
    expect(info->editorWidth >= 480 && info->editorWidth <= 1000, (type + ": editor width fits a 1280 px screen").c_str());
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
      const Buf o = run(shortSt, input(6000), 256);
      expect(o.finite, (type + ": a short (old) state processes finite audio").c_str());
    }
    {
      Buf z;
      z.L.assign(96000, 0.f);
      z.R.assign(96000, 0.f);
      const Buf o = run(defaultPluginState(k.type), z, 256);
      float tail = 0;
      for (size_t i = 72000; i < o.L.size(); ++i) tail = std::max({tail, std::fabs(o.L[i]), std::fabs(o.R[i])});
      expect(o.finite && tail < 1e-4f, (type + ": silence in gives silence out").c_str());
    }
    const Buf in = input(24000);
    for (size_t pi = 0; pi <= info->presets.size(); ++pi) {
      const PluginState st = pi == 0 ? defaultPluginState(k.type) : presetState(*info, pi - 1);
      const std::string name = pi == 0 ? "default" : info->presets[pi - 1].name;
      const Buf o = run(st, in, 256);
      expect(o.finite && o.peak < 16.0f, (type + " " + name + ": processes finite audio").c_str());
    }
    for (int side = 0; side < 2; ++side) {
      PluginState st = defaultPluginState(k.type);
      for (size_t i = 0; i < info->params.size() && i < st.params.size(); ++i)
        st.params[i] = static_cast<float>(side == 0 ? info->params[i].min : info->params[i].max);
      const Buf o = run(st, input(12000), 256);
      expect(o.finite, (type + (side == 0 ? ": every parameter at its minimum" : ": every parameter at its maximum") + " gives finite audio").c_str());
    }
    {
      const PluginState st = defaultPluginState(k.type);
      const Buf in2 = input(12000);
      const Buf a = run(st, in2, 64), b = run(st, in2, 997);
      float diff = 0;
      for (size_t i = 0; i < a.L.size(); ++i) diff = std::max({diff, std::fabs(a.L[i] - b.L[i]), std::fabs(a.R[i] - b.R[i])});
      expect(a.finite && b.finite && diff < 1e-3f, (type + ": the same output in blocks of 64 and 997 frames").c_str());
    }
  }

  // Hit Repeater: the look-ahead switch reaches the engine. On (the default, and every state saved so far that
  // the engine played with look-ahead) keeps the 5 ms latency and the sound; off plays without the delay.
  {
    using namespace packs::dynamics;
    const PluginState on = defaultPluginState("gl.hitloop");
    expect(on.params[HlLookahead] >= 0.5f, "gl.hitloop: look-ahead is on by default");
    PluginState off = on;
    off.params[HlLookahead] = 0.0f;
    auto fx = createEffect("gl.hitloop");
    expect(fx && fx->latencyFor(on, 48000.0) == 240, "gl.hitloop: look-ahead on reports 5 ms of latency");
    expect(fx && fx->latencyFor(off, 48000.0) == 0, "gl.hitloop: look-ahead off reports no latency");
    const Buf in = input(12000);
    const Buf a = run(on, in, 256), b = run(off, in, 256);
    expect(a.finite && b.finite && hashOf(a) != hashOf(b), "gl.hitloop: look-ahead off changes the sound (the dry path is not delayed)");
    // The dry path without look-ahead: the first burst comes out without the 240-frame delay.
    PluginState dry = off;
    dry.params[HlLevelA] = 0.f, dry.params[HlLevelB] = 0.f;
    PluginState dryOn = on;
    dryOn.params[HlLevelA] = 0.f, dryOn.params[HlLevelB] = 0.f;
    const Buf c = run(dry, in, 256), d = run(dryOn, in, 256);
    float early = 0, earlyOn = 0;
    for (size_t i = 20; i < 200; ++i) early = std::max(early, std::fabs(c.L[i])), earlyOn = std::max(earlyOn, std::fabs(d.L[i]));
    expect(early > 0.01f && earlyOn < 1e-3f, "gl.hitloop: without look-ahead the dry sound starts at once; with it, 5 ms later");
  }

  // Reverb room graph: up / down sets the room size, left / right the decay, the wheel the damping, each bound to
  // the parameter the state's model plays (the full model has its own).
  {
    const auto hall = roomviz::graphParams(false), full = roomviz::graphParams(true);
    expect(hall.vertical == pp::RvbSize && hall.horizontal == pp::RvbDecayTime && hall.wheel == pp::RvbDampHz,
           "gl.reverb: the room graph drives size, decay time and damping on Hall and Plate");
    expect(full.vertical == pp::RvbFRoom && full.horizontal == pp::RvbFDecay && full.wheel == pp::RvbFDamp,
           "gl.reverb: the room graph drives the full model's own room, decay and damping");
    expect(roomviz::roomDragParam(false) == hall.vertical && roomviz::roomDragParam(true) == full.vertical,
           "gl.reverb: the vertical drag stays the room size it always was");
  }

  // Band Splitter graph: note snapping, semitone nudges and the hit test of the handles.
  {
    namespace sg = packs::spectral::splitgraph;
    expect(near(sg::snapToNote(445.0), 440.0, 1e-9), "gl.splitter graph: 445 Hz snaps to A4 (440 Hz)");
    expect(near(sg::snapToNote(200.0), 196.0 - 0.0022, 0.01), "gl.splitter graph: 200 Hz snaps to G3 (196 Hz)");
    expect(near(sg::snapToNote(15.0), 20.0, 1e-9) && near(sg::snapToNote(25000.0), 20000.0, 1e-9),
           "gl.splitter graph: snapping stays inside 20 Hz .. 20 kHz");
    expect(near(sg::nudge(440.0, 1, false), 440.0 * std::exp2(1.0 / 12.0), 1e-6), "gl.splitter graph: a nudge moves one semitone");
    expect(near(sg::nudge(440.0, -1, true), 440.0 * std::exp2(-1.0 / 120.0), 1e-6), "gl.splitter graph: Shift nudges a tenth of a semitone");
    expect(sg::noteName(440.0) == "A4" && sg::noteName(261.63) == "C4", "gl.splitter graph: note names of the read-out");
    const float xs[5] = {0.f, 100.f, 300.f, 500.f, 0.f};
    expect(sg::hitCrossover(xs, 3, 104.f, 8.f) == 0 && sg::hitCrossover(xs, 3, 296.f, 8.f) == 1 && sg::hitCrossover(xs, 3, 200.f, 8.f) == -1,
           "gl.splitter graph: the pointer finds the nearest split line within reach");
    expect(sg::bandAt(xs, 3, 50.f) == 0 && sg::bandAt(xs, 3, 200.f) == 1 && sg::bandAt(xs, 3, 450.f) == 2,
           "gl.splitter graph: the pointer finds the band under it");
    expect(near(sg::levelStep(0.0, 1, false), 1.0, 1e-9) && near(sg::levelStep(0.0, -1, true), -0.1, 1e-9),
           "gl.splitter graph: level nudges are 1 dB (Shift: 0.1 dB)");
  }
  return finish();
}
