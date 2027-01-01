// Gridline - K-535: String Model's bowed and breathed notes rang on at the full Decay after release, while
// the voice still ended when the release envelope did (~2.9 x Release), so the note was cut off while it
// was still loud (about -13 dB for "Breath Lead"). Released bowed / breathed strings now damp with Release,
// as plucked ones do, and fade out before the voice ends.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Generators.h"
#include "engine/Program.h"
#include "packs/models/models.h"

using namespace gl;
namespace md = gl::packs::models;

namespace {

constexpr double kSr = 44100;

// Peak of the note while held, and the loudest sample 100 ms before the voice has faded below -120 dB.
void cutLevel(int exciter, double& held, double& atEnd, double& endSec) {
  PluginState s = defaultPluginState("gl.string");
  if (const PluginInfo* info = findPlugin("gl.string"))
    for (const auto& pr : info->presets)
      if (pr.name == std::string("Breath Lead"))
        for (const auto& [i, v] : pr.values) s.params[static_cast<size_t>(i)] = v;
  s.params[md::StExciter] = static_cast<float>(exciter);
  s.params[md::StBowForce] = 1.f;
  s.params[md::StRelease] = 0.3f;
  s.params[md::StDecay] = 30.f;  // a long-ringing string shows the cut most
  for (int f = 0; f < md::FxCount; ++f) s.params[static_cast<size_t>(md::StFx + f)] = 0.f;  // dry: no effect tails
  auto g = createGenerator(s.type);
  ChannelAux aux;
  prepareChannelAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  const size_t n = static_cast<size_t>(6.0 * kSr), off = static_cast<size_t>(0.6 * kSr);
  std::vector<float> L(n, 0.f), R(n, 0.f);
  g->noteOn(1, 60, 1.f, 0);
  size_t last = n;  // end of the first block after which no voice sounds
  for (size_t pos = 0; pos < n; pos += 256) {
    const int k = static_cast<int>(std::min<size_t>(256, n - pos));
    if (off >= pos && off < pos + static_cast<size_t>(k)) g->noteOff(1, static_cast<int>(off - pos));
    g->process(s, aux, ctx, L.data() + pos, R.data() + pos, k);
    if (pos > off && !g->active()) {
      last = pos + static_cast<size_t>(k) - 1;
      break;
    }
  }
  held = 0;
  for (size_t i = 0; i < off; ++i) held = std::max({held, static_cast<double>(std::fabs(L[i])), static_cast<double>(std::fabs(R[i]))});
  if (last >= n) last = n - 1;
  // The last sample above -120 dB (re the held peak): a faded note gets there slowly, a cut one at once.
  while (last > off && std::fabs(L[last]) < held * 1e-6 && std::fabs(R[last]) < held * 1e-6) --last;
  atEnd = 0;
  // The 20 ms that end 100 ms before that point: a note fading with a 0.3 s release is ~-100 dB there.
  const size_t b = last > 4410 + off ? last - 4410 : off;
  for (size_t i = b > 882 + off ? b - 882 : off; i <= b; ++i)
    atEnd = std::max({atEnd, static_cast<double>(std::fabs(L[i])), static_cast<double>(std::fabs(R[i]))});
  endSec = static_cast<double>(last) / kSr;
  bool finite = true;
  for (size_t i = 0; i < n; ++i) finite = finite && std::isfinite(L[i]) && std::isfinite(R[i]);
  expect(finite, "string release: finite output");
}

}  // namespace

int main() {
  const char* names[] = {"bow", "breath"};
  int k = 0;
  for (int ex : {md::ExBow, md::ExBreath}) {
    double held, atEnd, endSec;
    cutLevel(ex, held, atEnd, endSec);
    std::printf("# %s: held peak %.4f, 100 ms before the end %.6f (%.1f dB), ends at %.2f s\n", names[k], held, atEnd,
                20 * std::log10(std::max(1e-12, atEnd / std::max(1e-12, held))), endSec);
    expect(held > 1e-3, "string release: the note sounds");
    expect(atEnd < held * 1e-2, "string release: the note fades out (below -40 dB 100 ms before it ends)");
    expect(endSec < 5.5, "string release: the voice ends");
    ++k;
  }
  return finish();
}
