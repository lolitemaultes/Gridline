// Gridline - K-535: Tideline's Custom curve is a closed loop (the last node runs back to the first at the
// cycle's end), so a one-shot held at the default end marker (1.0) sat at the first node's level: with the
// default pump curve, at 0, fully ducked until the next trigger. A one-shot now holds the last node's level
// from that node on, as the built-in shapes come back to unity; loops keep the closing segment.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Effects.h"
#include "packs/tideline/tideline.h"

using namespace gl;
namespace bw = gl::packs::tideline;

namespace {

constexpr double kSr = 48000;

// Unity input through Tideline with a sidechain kick at `hit`; returns the left output.
std::vector<float> render(const PluginState& st, long frames, long hit) {
  std::vector<float> sc(static_cast<size_t>(frames), 0.0f);
  for (long i = 0; i < 2400; ++i) sc[static_cast<size_t>(hit + i)] = 0.9f * static_cast<float>(std::sin(2 * M_PI * 55 * i / kSr) * std::exp(-i / 900.0));
  auto fx = createEffect("gl.tideline");
  std::vector<float> L(static_cast<size_t>(frames), 1.0f), R(static_cast<size_t>(frames), 1.0f);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  ctx.ppq = 96;
  ctx.playing = true;
  for (long pos = 0; pos < frames;) {
    const int n = static_cast<int>(std::min<long>(256, frames - pos));
    ctx.tick = (pos / kSr * 2.0) * ctx.ppq;
    SideIo io;
    io.scL = sc.data() + pos, io.scR = sc.data() + pos;
    fx->setSideIo(io);
    fx->process(st, ctx, L.data() + pos, R.data() + pos, n);
    pos += n;
  }
  return L;
}

}  // namespace

int main() {
  const long frames = static_cast<long>(2.0 * kSr), hit = 4800;
  PluginState st = defaultPluginState("gl.tideline");
  st.params[bw::BwTrigger] = bw::TrigAudio;
  st.params[bw::BwShape] = static_cast<float>(bw::kShapeCustom);  // the default custom nodes: a pump
  st.params[bw::BwLoop] = 0;
  st.params[bw::BwEnd] = 1;
  std::vector<float> one = render(st, frames, hit);
  bool finite = true;
  for (float x : one) finite = finite && std::isfinite(x);
  expect(finite, "tideline custom one-shot: finite");
  const float ducked = one[static_cast<size_t>(hit + 600)], after = one[static_cast<size_t>(hit + 36000)], late = one.back();
  std::printf("# custom one-shot: %.3f just after the hit, %.3f after the cycle, %.3f at the end\n", ducked, after, late);
  expect(ducked < 0.2f, "tideline custom one-shot: ducks right after the hit");
  expect(after > 0.95f && late > 0.95f, "tideline custom one-shot: back to the last node's level (unity) after the curve");
  // Loop on: the closing segment stays (the pump repeats each cycle, ducking again at the next one).
  st.params[bw::BwLoop] = 1;
  std::vector<float> loop = render(st, frames, hit);
  expect(loop[static_cast<size_t>(hit + 24000 + 600)] < 0.2f, "tideline custom loop: ducks again at the next cycle");
  // The end marker still holds the curve where it is set (before the last node).
  st.params[bw::BwLoop] = 0;
  st.params[bw::BwEnd] = 0.05f;
  std::vector<float> held = render(st, frames, hit);
  expect(held[static_cast<size_t>(hit + 36000)] < 0.5f, "tideline custom one-shot: an early end marker holds the curve there");
  return finish();
}
