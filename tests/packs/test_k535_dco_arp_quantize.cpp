// Gridline - K-535 triage item 4 (handoff/help/K535_ISSUES_TRIAGE.md): DCO Synth's arpeggiator Quantize (first step
// on the beat). With the arpeggiator synced to the tempo and the song playing, the first step of a new arpeggio
// waits for the next step of the song's grid instead of starting at once. Off (the default), or with the song
// stopped, or unsynced, the first step starts at once as before.
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/synths/dco.h"

using namespace gl;
namespace dc = gl::packs::synths::dco;

namespace {
constexpr double kSr = 48000;
constexpr int kBlock = 256;
// the first sample above a threshold, with a note held from the start; the song plays from `tick0`
int onset(const PluginState& s, bool playing, double tick0) {
  auto g = packs::createGenerator(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr, ctx.tempo = 120, ctx.ppq = 96, ctx.playing = playing, ctx.tick = tick0;
  std::vector<float> L(kBlock), R(kBlock);
  g->noteOn(1, 60, 0.9f, 0);
  for (int b = 0; b < 200; ++b) {
    std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
    g->process(s, aux, ctx, L.data(), R.data(), kBlock);
    for (int i = 0; i < kBlock; ++i)
      if (std::fabs(L[i]) > 1e-3f) return b * kBlock + i;
    if (playing) ctx.tick += kBlock / kSr * ctx.tempo / 60.0 * ctx.ppq;
  }
  return -1;
}
}  // namespace

int main() {
  PluginState s = defaultPluginState("gl.dcosynth");
  s.params[dc::DcArpOn] = 1, s.params[dc::DcArpSync] = 1;
  const int free = onset(s, true, 10);  // 10 ticks into the song: a 1/4-beat step grid is 24 ticks
  PluginState q = s;
  q.params[dc::DcArpQuantize] = 1;
  const int quant = onset(q, true, 10), stopped = onset(q, false, 10);
  std::printf("first step at sample %d (free), %d (quantized, playing), %d (quantized, stopped)\n", free, quant, stopped);
  expect(free >= 0 && free < 600, "without Quantize the first step starts at once");
  expect(quant > free + 1000, "with Quantize the first step waits for the song's next step");
  expect(stopped >= 0 && stopped < 600, "with the song stopped, Quantize starts at once");
  return finish();
}
