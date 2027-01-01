// Gridline - K-535: Mini Volley's and Rewind's delay lines are a fixed size (user decision: keep them), so a
// long Volley tap (Time x Ratio up to 8 s) or a long Rewind segment (1 bar below ~88 BPM at 48 kHz) is cut at
// what the line holds, while the editor read the set time. Both now take the time held from one law
// (volleyHeldMs / rewindHeldMs) that the DSP's rings are sized by; the read-outs show that time.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Effects.h"
#include "packs/mini/mini.h"

using namespace gl;
namespace mn = gl::packs::mini;

int main() {
  const double sr = 48000;
  // Volley at 48 kHz, Time 2000 ms x Ratio 4: the right tap asks for 8000 ms.
  const double heldR = mn::volleyHeldMs(8000, sr), heldL = mn::volleyHeldMs(2000, sr);
  PluginState st = defaultPluginState("gl.minivolley");
  st.params[mn::volley::Time] = 2000, st.params[mn::volley::Ratio] = 4, st.params[mn::volley::Feedback] = 0;
  st.params[mn::volley::Cross] = 0, st.params[mn::volley::Mix] = 1;
  auto fx = createEffect("gl.minivolley");
  ProcessContext ctx;
  ctx.sampleRate = sr;
  ctx.tempo = 120;
  const size_t n = static_cast<size_t>(6.5 * sr);
  std::vector<float> L(n, 0.f), R(n, 0.f);
  L[0] = R[0] = 1.f;
  for (size_t p = 0; p < n; p += 512) fx->process(st, ctx, L.data() + p, R.data() + p, static_cast<int>(std::min<size_t>(512, n - p)));
  size_t peakR = 0;
  for (size_t i = 1; i < n; ++i)
    if (std::fabs(R[i]) > std::fabs(R[peakR])) peakR = i;
  const double echoMs = peakR * 1000.0 / sr;
  std::printf("# volley right tap: set 8000 ms, the law holds %.1f ms, the echo comes at %.1f ms (left: %.1f ms held)\n", heldR, echoMs, heldL);
  expect(heldL == 2000.0, "volley: a time the line holds is shown as set");
  expect(heldR < 8000.0 && std::fabs(echoMs - heldR) < 2.0, "volley: the echo comes where the law says (the read-out's time)");
  // Rewind at 48 kHz: a segment plays back from a line twice its length.
  const double rw = mn::rewindHeldMs(3000, sr);
  std::printf("# rewind: 3000 ms set, %.1f ms held at 48 kHz; 1000 ms held %.1f\n", rw, mn::rewindHeldMs(1000, sr));
  expect(std::fabs(rw - ((mn::kRewindRing - 4.0) * 0.5 - 4.0) / sr * 1000.0) < 1e-9 && rw < 3000, "rewind: a long segment is held to half the line");
  expect(mn::rewindHeldMs(1000, sr) == 1000.0, "rewind: a segment the line holds is shown as set");
  return finish();
}
