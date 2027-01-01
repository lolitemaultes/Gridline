// Gridline - K-535: Envelope Mod (gl.envctl, simple model). A note released after its envelope has
// reached the sustain point or run past the last point must still run the release; a synced LFO
// locks to the transport whenever no note drives it, not only before the first note.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/modulation/modulation.h"

using namespace gl;
namespace md = gl::packs::modulation;

namespace {
constexpr double kSr = 48000;

void setP(PluginState& s, int k, float v) { s.params[static_cast<size_t>(k)] = v; }

// The envelope's output (articulator 1) sampled every block while `ev` fires events at sample offsets.
struct Run {
  PluginState s;
  std::unique_ptr<Generator> g;
  ChannelAux aux;
  ProcessContext ctx;
  std::vector<float> L, R;
  explicit Run(PluginState st) : s(std::move(st)), g(packs::createGenerator(s.type)) {
    packs::prepareAux(s, aux);
    ctx.sampleRate = kSr;
    ctx.tempo = 120;
    L.assign(256, 0.f), R.assign(256, 0.f);
  }
  float out() const {
    float o[8] = {};
    return g->controlOutputs(o, 8) > 0 ? o[0] : -1.f;
  }
  // runs `secs` seconds; returns the output at the end
  float run(double secs) {
    const int blocks = static_cast<int>(secs * kSr / 256);
    for (int b = 0; b < blocks; ++b) {
      g->process(s, aux, ctx, L.data(), R.data(), 256);
      if (ctx.playing) ctx.tick += 256 / (kSr * 60.0 / (ctx.tempo * ctx.ppq));
    }
    return out();
  }
};

// Envelope 1: four points 10 ms / level 1, 10 ms / 0.6, 10 ms / 0.6, 50 ms / 0; base 0, amount 1, LFO off.
PluginState envState(int sustain) {
  PluginState s = defaultPluginState("gl.envctl");
  setP(s, md::EcModel, 0);
  setP(s, md::envParam(0, md::EaNumPoints), 4);
  setP(s, md::envParam(0, md::EaSustain), static_cast<float>(sustain));
  setP(s, md::envParam(0, md::EaLoop), 0);
  setP(s, md::envParam(0, md::EaBase), 0), setP(s, md::envParam(0, md::EaEnvAmt), 1), setP(s, md::envParam(0, md::EaLfoAmt), 0);
  setP(s, md::envParam(0, md::EaMode), 0);
  const float t[4] = {0.01f, 0.01f, 0.01f, 0.05f}, l[4] = {1, 0.6f, 0.6f, 0};
  for (int k = 0; k < 4; ++k) setP(s, md::envPointTime(0, k), t[k]), setP(s, md::envPointLevel(0, k), l[k]);
  return s;
}

void releaseRuns() {
  for (int sus : {2, 3}) {
    Run r(envState(sus));
    r.g->noteOn(1, 60, 1.0f, 0);
    const float held = r.run(0.5);
    r.g->noteOff(1, 0);
    const float after = r.run(0.5);
    std::printf("sustain point %d: held %.3f, 0.5 s after release %.3f\n", sus, held, after);
    expect(std::fabs(held - 0.6f) < 0.02f, ("sustain point " + std::to_string(sus) + ": holds its level").c_str());
    expect(after < 0.01f, ("sustain point " + std::to_string(sus) + ": the release runs to the last point").c_str());
  }
  {  // sustain on the last point: release has nowhere to go but the last point's level stays held
    PluginState s = envState(4);
    setP(s, md::envPointLevel(0, 3), 0.3f);
    Run r(s);
    r.g->noteOn(1, 60, 1.0f, 0);
    const float held = r.run(0.5);
    r.g->noteOff(1, 0);
    const float after = r.run(0.5);
    std::printf("sustain on the last point: held %.3f, after release %.3f\n", held, after);
  }
  {  // no sustain: the envelope runs through once, the note held past its end
    Run r(envState(0));
    r.g->noteOn(1, 60, 1.0f, 0);
    const float held = r.run(0.5);
    r.g->noteOff(1, 0);
    const float after = r.run(0.5);
    std::printf("no sustain: held %.3f, after release %.3f\n", held, after);
  }
}

// Continuous output, envelope amount 0, a synced LFO (1 beat, sine) at full amount: the output is the LFO alone.
// A note played off the beat, whose short envelope then ends: afterwards the LFO must sit on the transport's
// phase again, as it does with no note at all.
void lfoSyncAfterNote() {
  auto st = [] {
    PluginState s = envState(0);
    setP(s, md::EcContinuous, 1);
    setP(s, md::envParam(0, md::EaEnvAmt), 0), setP(s, md::envParam(0, md::EaBase), 0.5f);
    setP(s, md::envParam(0, md::EaLfoAmt), 1), setP(s, md::envParam(0, md::EaLfoSync), 1), setP(s, md::envParam(0, md::EaLfoDelay), 0);
    return s;
  };
  Run a(st()), b(st());
  a.ctx.playing = b.ctx.playing = true;
  a.run(0.3), b.run(0.3);  // 0.3 s = 0.6 beat at 120 BPM: off the beat
  b.g->noteOn(1, 60, 1.0f, 0);
  a.run(0.05), b.run(0.05);
  b.g->noteOff(1, 0);
  float worst = 0;
  for (int i = 0; i < 40; ++i) worst = std::max(worst, std::fabs(a.run(0.05) - b.run(0.05)));  // from 0.4 s: the envelope ended
  std::printf("synced LFO after a note: largest difference from the transport-locked LFO %.3f\n", worst);
  expect(worst < 1e-3f, "a synced LFO locks to the transport again once the note's envelope has ended");
}

}  // namespace

int main() {
  releaseRuns();
  lfoSyncAfterNote();
  return finish();
}
