// Gridline - K-481: an instrument's output carries no DC offset.
//   A held note's steady-state mean (0.5 s .. 1.5 s, Hann-weighted) stays below 1 % of its RMS. Twin VA's pulse
//   oscillators with an off-centre width (Rubber Bass: 42 % and 25 %) used to add their mean
//   (2 * width - 1) to the signal: 10.9 % DC of full scale on the preset check. Batch 1c: Acid, Analog and
//   Hybrid carried the same kind of offset (up to 29 % of RMS on a held note). Lattice's Fold Bass reads 0.1 % here; its
//   offset is in the note attacks, so it is fixed in the preset (its own "Remove DC offset" switch), not tested here.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/engine/Program.h"
#include "../../src/packs/Packs.h"
#include "../Check.h"

using namespace gl;

namespace {

const PluginInfo* infoOf(const std::string& type) {
  for (const auto& p : pluginCatalog())
    if (p.type == type) return &p;
  return nullptr;
}

// Mean / RMS (in %) of a held note's steady state, left channel.
double dcRatio(const std::string& type, const std::string& preset, double pitch) {
  const PluginInfo* info = infoOf(type);
  if (!info) return 1e9;
  size_t idx = info->presets.size();
  for (size_t i = 0; i < info->presets.size(); ++i)
    if (info->presets[i].name == preset) idx = i;
  if (idx == info->presets.size()) return 1e9;
  PluginState st = presetState(*info, idx);
  auto g = gl::createGenerator(type);  // core engines and packs
  if (!g) return 1e9;
  ChannelAux aux;
  prepareChannelAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = 48000;
  ctx.tempo = 120;
  const int total = 72000, block = 256;
  std::vector<float> L(total, 0.f), R(total, 0.f);
  for (int pos = 0; pos < total; pos += block) {
    const int n = std::min(block, total - pos);
    if (pos == 0) g->noteOn(1, pitch, 0.8f, 0);
    g->process(st, aux, ctx, L.data() + pos, R.data() + pos, n);
  }
  // Hann-weighted mean: keeps a true offset exactly, and stops a part cycle of a deep bass note (a 16 Hz sub
  // octave fills 16.x cycles of the window) from reading as DC.
  double sum = 0, wsum = 0, sq = 0;
  const int i0 = 24000, len = total - i0;
  for (int i = 0; i < len; ++i) {
    const double x = L[static_cast<size_t>(i0 + i)], w = 0.5 - 0.5 * std::cos(6.283185307179586 * (i + 0.5) / len);
    sum += w * x, wsum += w, sq += x * x;
  }
  const double rms = std::sqrt(sq / len);
  return rms > 1e-9 ? 100.0 * std::fabs(sum / wsum) / rms : 0.0;
}

}  // namespace

int main() {
  struct Case {
    const char* type;
    const char* preset;
    double pitch;
  };
  const Case cases[] = {{"gl.twinva", "Rubber Bass", 36}, {"gl.twinva", "Arp Pluck", 48}, {"gl.twinva", "Sync Lead", 60},
                        {"gl.twinva", "Init", 48},
                        // K-481 batch 1c: the same fault in Acid, Analog, Lattice and Hybrid
                        {"gl.acid", "Classic", 36}, {"gl.acid", "Squelch", 36}, {"gl.acid", "Dirty", 36},
                        {"gl.analog", "Rubber Bass", 36}, {"gl.analog", "Sync Scream", 60}, {"gl.analog", "Wobble Bass", 36},
                        {"gl.gms", "Sync lead", 60}};
  for (const auto& c : cases) {
    const double r = dcRatio(c.type, c.preset, c.pitch);
    std::printf("%s / %s: DC %.2f %% of RMS\n", c.type, c.preset, r);
    expect(r < 1.0, (std::string(c.type) + " / " + c.preset + ": held note DC below 1 % of RMS").c_str());
  }
  return finish();
}
