// Gridline - Crest (gl.master, reference engine): "Mid on whole input" with a linear-phase split.
// The mid band's detector hears the split's output, which a linear-phase split delays; the whole input the
// band works on went past it undelayed. So the sound came out ahead of the reported latency, and for as long
// as the split's delay every sound after a pause got the gain meant for silence (up to +86 dB).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Effects.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/dynamics/dynamics.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::dynamics;

namespace {
constexpr int kSr = 44100, kPause = kSr / 2;

PluginState crest(bool legacyLinear, bool linear, int oversampling, float silenceOut) {
  PluginState s = defaultPluginState("gl.master");
  s.params[MsRef0 + MrMasterMid] = 1;
  s.params[MsRef0 + MrFir] = legacyLinear, s.params[MsRef0 + MrLin] = linear;
  s.params[MsRef0 + MrOversample] = static_cast<float>(oversampling);
  s.params[MsRef0 + MrRaw0 + 7 + 3 * 13] = 1;  // the master band: no compression (nothing catches a peak)
  s.params[static_cast<size_t>(msExt(1, MxPt0 + 1))] = silenceOut;  // the mid curve's first point
  return s;
}
struct Ran {
  std::vector<float> out;
  int latency = 0;
};
// Half a second of silence, then `in` on both sides.
Ran run(const PluginState& s, const std::vector<float>& in, int block) {
  Ran r;
  auto fx = createEffect(s.type);
  fx->prepareHost(s, kSr);
  ProcessContext c;
  c.sampleRate = kSr, c.playing = true;
  std::vector<float> L(static_cast<size_t>(kPause), 0.f);
  L.insert(L.end(), in.begin(), in.end());
  std::vector<float> R = L;
  for (size_t i = 0; i < L.size(); i += static_cast<size_t>(block))
    fx->process(s, c, L.data() + i, R.data() + i, static_cast<int>(std::min(static_cast<size_t>(block), L.size() - i)));
  r.latency = fx->latencyFor(s, kSr);
  r.out.assign(L.begin() + kPause, L.end());
  return r;
}
std::vector<float> noise(float level) {
  std::mt19937 rng(5);
  std::vector<float> v(static_cast<size_t>(kSr));
  for (float& x : v) x = level * (static_cast<float>(rng() % 20001) / 10000.0f - 1.0f);
  return v;
}
float peak(const std::vector<float>& v) {
  float p = 0;
  for (float x : v) p = std::max(p, std::isfinite(x) ? std::fabs(x) : 1e30f);
  return p;
}
// How many samples after `in` the output comes: the lag at which it matches best.
int lateBy(const Ran& q, const std::vector<float>& in) {
  double best = -1;
  int lag = -1;
  for (int d = 0; d < q.latency + 200; ++d) {
    double sum = 0;
    for (size_t i = 4000; i < 24000; ++i) sum += static_cast<double>(q.out[i]) * static_cast<double>(in[i - static_cast<size_t>(d)]);
    if (sum > best) best = sum, lag = d;
  }
  return lag;
}
}  // namespace

int main() {
  const std::vector<float> loud = noise(1.0f), quiet = noise(0.05f);  // quiet: below the default curve's knee
  const float normal = peak(run(crest(false, false, 0, 0.81f), loud, 64).out);
  const struct {
    const char* name;
    bool legacy, linear;
    int os;
  } cases[] = {{"normal split", false, false, 0},          {"legacy linear-phase split", true, false, 0}, {"legacy linear-phase split, 4x", true, false, 2},
               {"linear-phase split", false, true, 0}, {"linear-phase split, 2x", false, true, 1}};
  for (const auto& c : cases) {
    // The whole input comes out where the reported latency says.
    const Ran q = run(crest(c.legacy, c.linear, c.os, 0.0f), quiet, 64);
    const int lag = lateBy(q, quiet);
    char t[160];
    std::snprintf(t, sizeof t, "%s: the sound comes out %d samples late, %d reported", c.name, lag, q.latency);
    expect(std::abs(lag - q.latency) <= (c.os ? 1 : 0), t);
    // A curve that lifts silence: the detector hears a sound before the band's gain reaches it.
    const Ran p = run(crest(c.legacy, c.linear, c.os, 0.81f), loud, 64);
    std::snprintf(t, sizeof t, "%s: the first sound after a pause peaks at %.4g, with the normal split at %.4g", c.name, static_cast<double>(peak(p.out)), static_cast<double>(normal));
    expect(peak(p.out) <= 1.5f * normal, t);
    std::snprintf(t, sizeof t, "%s: the same in blocks of 441", c.name);
    expect(run(crest(c.legacy, c.linear, c.os, 0.81f), loud, 441).out == p.out, t);
  }
  // The older linear-phase split with Low and High off: the mid band is the whole input too, with the switch or without.
  for (const bool whole : {false, true})
    for (const int os : {0, 1}) {
      PluginState s = crest(true, false, os, 0.0f);
      s.params[MsRef0 + MrMasterMid] = whole;
      s.params[MsRef0 + MrRaw0 + 7] = s.params[MsRef0 + MrRaw0 + 7 + 2 * 13] = 3;  // Low, High: Off
      const Ran q = run(s, quiet, 64);
      const int lag = lateBy(q, quiet);
      char t[160];
      std::snprintf(t, sizeof t, "legacy linear-phase split, Low and High off, whole input %s, %dx: %d samples late, %d reported", whole ? "on" : "off", 1 << os, lag, q.latency);
      expect(std::abs(lag - q.latency) <= (os ? 1 : 0), t);
    }
  return finish();
}
