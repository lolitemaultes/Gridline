// K-538: Plasma's moving dots sit on the lines they ride (the user: "the dot that moves across the
// visualised lfo line doesn't follow the line properly").
//   1. The engine publishes where it reads the LFO's shape: with the LFO running in reverse, the
//      output is the shape at that position (the editors draw the dot there, on the line), not at the
//      raw phase.
//   2. The Synth page's envelope tile puts its dot on the drawn picture at the engine's progress
//      through the stage: it travels along the decay and the release instead of standing at their middle.
//   3. The Envelopes page draws the envelope the engine plays (its stage law and tempo sync) and puts
//      the playing dot on that line at the engine's progress through the stage; its handles set the
//      knob that gives the time dragged to, tempo sync included.
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/plasma/plasma.h"
#include "../../src/packs/plasma/plasma_graph.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::plasma;

namespace {

constexpr int kSr = 44100;

void setP(PluginState& s, int k, float v) {
  if (static_cast<size_t>(k) >= s.params.size()) s.params.resize(static_cast<size_t>(k) + 1, 0.f);
  s.params[static_cast<size_t>(k)] = v;
}

void testLfoRead() {
  for (const int dir : {0, 1, 2}) {  // Forward, Reverse, Ping-pong
    PluginState st = defaultPluginState("gl.plasma");
    setP(st, lfoP(0, L_Type), LfoNormal);
    setP(st, lfoP(0, L_Shape), 3);  // ramp up: reading it backwards is plain to see
    setP(st, lfoP(0, L_Mode), LfoRetrig);
    setP(st, lfoP(0, L_Bpm), 0);
    setP(st, lfoP(0, L_Rate), 0.5f);
    setP(st, lfoP(0, L_Smooth), 0);
    setP(st, lfoP(0, L_Rise), 0);
    setP(st, lfoP(0, L_Delay), 0);
    setP(st, lfoP(0, L_Dir), static_cast<float>(dir));
    ChannelAux aux;
    packs::prepareAux(st, aux);
    std::unique_ptr<Generator> g = createGenerator("gl.plasma");
    g->prepareHost(st, kSr);
    ProcessContext ctx;
    ctx.sampleRate = kSr;
    ctx.tempo = 120;
    ctx.ppq = 96;
    std::vector<float> L(256), R(256);
    const Curve shape = lfoFactoryShape(3);
    g->noteOn(1, 60, 0.8f, 0);
    double worst = 0;
    int seen = 0;
    for (int pos = 0; pos < kSr * 2; pos += 256) {
      g->process(st, aux, ctx, L.data(), R.data(), 256);
      LiveView lv;
      if (!liveView(g.get(), lv) || lv.voices == 0) continue;
      worst = std::max(worst, std::fabs(curveAt(shape, lv.lfoRead[0]) - lv.lfo[0]));
      ++seen;
    }
    const std::string name = std::string("LFO ") + (dir == 0 ? "forward" : dir == 1 ? "reverse" : "ping-pong") +
                             ": the published read position gives the output on the drawn shape";
    std::printf("# %s: worst %.4f over %d blocks\n", name.c_str(), worst, seen);
    expect(seen > 100 && worst < 0.01, name.c_str());
  }
}

void testMiniEnvDot() {
  namespace gr = gl::packs::plasma::graph;
  gr::MiniEnv m;
  m.a = 0.3f, m.d = 0.7f, m.hold = 0.45f, m.r = 0.9f, m.s = 0.4f;
  const double A = 0.2, H = 0.0, D = 1.0, R = 2.0;
  // The engine's decay from 1 to the sustain with its own curve; the dot must sit on the picture.
  for (const int stage : {1, 3, 5}) {
    const double len = stage == 1 ? A : stage == 3 ? D : R;
    float prevT = -1;
    bool moves = true, onLine = true;
    for (int i = 1; i <= 9; ++i) {
      const double secs = len * i / 10.0;
      const float engineLevel = stage == 1 ? static_cast<float>(i / 10.0) : stage == 3 ? 1.f - 0.6f * std::pow(static_cast<float>(i / 10.0), 0.5f)
                                                                                    : 0.4f * (1.f - static_cast<float>(i / 10.0));
      const gr::Dot dot = gr::miniEnvDot(m, stage, secs, engineLevel, A, H, D, R);
      if (dot.t <= prevT) moves = false;
      prevT = dot.t;
      if (std::fabs(dot.level - gr::miniEnvLevel(m, dot.t)) > 1e-4f) onLine = false;
    }
    const char* nm = stage == 1 ? "attack" : stage == 3 ? "decay" : "release";
    expect(moves, (std::string("envelope tile: the dot travels through the ") + nm).c_str());
    expect(onLine, (std::string("envelope tile: the dot is on the drawn line in the ") + nm).c_str());
  }
  {
    const gr::Dot dot = gr::miniEnvDot(m, 4, 0.5, 0.4f, A, H, D, R);
    expect(std::fabs(dot.level - m.s) < 1e-6f && std::fabs(dot.level - gr::miniEnvLevel(m, dot.t)) < 1e-6f, "envelope tile: the sustain dot is on the sustain line");
  }
}

// One envelope setting: the Envelopes page's line against the engine's level, and the dot on the line.
void envCase(const char* name, bool steep, bool bpm, float cA, float cD, float cR) {
  namespace gr = gl::packs::plasma::graph;
  PluginState st = defaultPluginState("gl.plasma");
  setP(st, G_EnvScale, 1);
  setP(st, tailP(T_EnvLaw), steep ? 1.f : 0.f);
  setP(st, envP(0, E_Bpm), bpm ? 1.f : 0.f);
  setP(st, envP(0, E_Attack), static_cast<float>(envTimeInv(bpm ? 0.15 : 0.3)));
  setP(st, envP(0, E_Hold), 0);
  setP(st, envP(0, E_Decay), static_cast<float>(envTimeInv(bpm ? 0.2 : 0.4)));
  setP(st, envP(0, E_Sustain), 0.6f);
  setP(st, envP(0, E_Release), static_cast<float>(envTimeInv(bpm ? 0.25 : 0.5)));
  setP(st, envP(0, E_CurveA), cA);
  setP(st, envP(0, E_CurveD), cD);
  setP(st, envP(0, E_CurveR), cR);
  setP(st, envP(0, E_Start), 0);
  setP(st, envP(0, E_End), 0);
  ChannelAux aux;
  packs::prepareAux(st, aux);
  std::unique_ptr<Generator> g = createGenerator("gl.plasma");
  g->prepareHost(st, kSr);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 100;  // one beat 0.6 s: synced times differ from the knob's seconds
  ctx.ppq = 96;
  const gr::EnvLine line = gr::envLineFor(st.params, 0, 100);
  std::vector<float> L(64), R(64);
  g->noteOn(1, 60, 0.8f, 0);
  double worst = 0, worstDot = 0;
  int seen[6] = {};
  bool released = false;
  for (int pos = 0; pos < kSr * 3; pos += 64) {
    if (!released && pos >= kSr * 3 / 2) g->noteOff(1, 0), released = true;
    g->process(st, aux, ctx, L.data(), R.data(), 64);
    LiveView lv;
    if (!liveView(g.get(), lv) || lv.voices == 0) continue;
    const int stage = lv.envStage[0];
    if (stage != 1 && stage != 3 && stage != 5) continue;
    const gr::EnvDot dot = gr::envLineDot(line, stage, lv.envTime[0], lv.envProgress[0], lv.env[0]);
    worst = std::max(worst, std::fabs(static_cast<double>(lv.env[0]) - gr::envLineLevel(line, dot.t)));
    worstDot = std::max(worstDot, std::fabs(dot.level - gr::envLineLevel(line, dot.t)));
    ++seen[stage];
  }
  std::printf("# envelope page %s: line vs sound worst %.4f, dot off line %.6f, blocks a/d/r %d/%d/%d\n", name, worst, worstDot, seen[1], seen[3], seen[5]);
  expect(seen[1] > 5 && seen[3] > 5 && seen[5] > 5, (std::string("envelope page ") + name + ": attack, decay and release seen").c_str());
  expect(worst < 0.02, (std::string("envelope page ") + name + ": the line is the envelope the engine plays").c_str());
  expect(worstDot < 1e-6, (std::string("envelope page ") + name + ": the playing dot is on the line").c_str());
  // The handles: dragging a stage's end to the line's own length gives back the knob that drew it.
  const double beat = 0.6;
  for (const int k : {E_Attack, E_Decay, E_Release}) {
    const double v = st.params[static_cast<size_t>(envP(0, k))];
    const double sec = gr::envStageSeconds(v, bpm, steep, beat, 1);
    const double back = gr::envStageSeconds(gr::envStageKnob(sec, bpm, steep, beat, 1), bpm, steep, beat, 1);
    expect(std::fabs(back - sec) < 1e-6 * (1 + sec), (std::string("envelope page ") + name + ": a handle dragged to a stage's end keeps its length").c_str());
  }
}

void testEnvPage() {
  envCase("plain", false, false, 50, 50, 50);
  envCase("bent", false, false, 80, 20, 70);
  envCase("steep law", true, false, 80, 20, 70);
  envCase("tempo sync", false, true, 66, 30, 40);
  envCase("steep law + tempo sync", true, true, 80, 20, 70);
}

}  // namespace

int main() {
  testMiniEnvDot();
  testLfoRead();
  testEnvPage();
  return finish();
}
