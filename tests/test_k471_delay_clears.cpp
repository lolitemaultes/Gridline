// Gridline - K-471 P7: a delay line nothing has written to since it was zeroed is not zeroed again.
// Opening a project warms every new effect up (a block of no frames where allocation is allowed, then
// reset()): the Delay's reference model allocates two 18 s lines there and its reset() zeroed them again,
// twice (init's own reset and the warm-up's), ~14 MB of stores per Delay for nothing (project L: 80 Delays,
// about 0.3 s of the frame that swaps the project in). The sound is unchanged: a reset after real audio
// still clears what was written, and the output after a reset is sample for sample a fresh instance's.
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include "../src/core/PluginInfo.h"
#include "../src/core/PluginParams.h"
#include "../src/engine/Effects.h"
#include "../src/engine/Program.h"
#include "Check.h"

using namespace gl;

namespace {

constexpr double kRate = 48000.0;

// An impulse then silence, in blocks of 256, through `fx`: the left and right outputs.
std::vector<float> run(Effect& fx, const PluginState& s, int blocks) {
  ProcessContext ctx;
  ctx.sampleRate = kRate;
  ctx.tempo = 120.0;
  std::vector<float> out;
  std::vector<float> l(256), r(256);
  for (int b = 0; b < blocks; ++b) {
    std::fill(l.begin(), l.end(), 0.f);
    std::fill(r.begin(), r.end(), 0.f);
    if (b == 0) l[0] = r[0] = 1.f;
    fx.process(s, ctx, l.data(), r.data(), 256);
    out.insert(out.end(), l.begin(), l.end());
    out.insert(out.end(), r.begin(), r.end());
  }
  return out;
}

}  // namespace

int main() {
  for (int model : {1, 0}) {
    const std::string name = model == 1 ? "reference model" : "original model";
    PluginState s = defaultPluginState("gl.delay");
    expect(s.params.size() > static_cast<size_t>(pp::DlyModel), (name + ": the Delay has its parameters").c_str());
    s.params[pp::DlyModel] = static_cast<float>(model);
    std::unique_ptr<Effect> fx = createEffect("gl.delay");
    expect(fx != nullptr, (name + ": the Delay is made").c_str());
    if (!fx) continue;
    ChannelAux aux;
    resetEffectLineClears();
    warmUpBuiltin(*fx, "gl.delay", s, aux, kRate);
    std::printf("# %s: %llu line clears in the warm-up\n", name.c_str(), static_cast<unsigned long long>(effectLineClears()));
    expect(effectLineClears() == 0, (name + ": warming a new Delay up zeroes no line again (they are new)").c_str());

    const std::vector<float> first = run(*fx, s, 120);  // (0.64 s: the echoes are in the lines)
    bool echoed = false;
    for (size_t i = 2 * 256; i < first.size(); ++i) echoed = echoed || std::fabs(first[i]) > 1e-4f;
    expect(echoed, (name + ": the Delay echoes").c_str());
    resetEffectLineClears();
    fx->reset();
    expect(effectLineClears() >= 2, (name + ": a reset after audio clears the lines written").c_str());
    const std::vector<float> again = run(*fx, s, 120);
    std::unique_ptr<Effect> fresh = createEffect("gl.delay");
    const std::vector<float> fromNew = run(*fresh, s, 120);
    expect(again == first, (name + ": after a reset the output is the first run's, sample for sample").c_str());
    expect(fromNew == first, (name + ": a fresh Delay's output is the same, sample for sample").c_str());
  }
  return finish();
}
