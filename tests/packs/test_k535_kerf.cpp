// Gridline - K-535: Kerf (gl.slicer, classic engine).
//   1. Velocity on Start: softer notes start later in the slice (the velocity source is never above 0,
//      so the old max(0, 2u) never moved it).
//   2. Fade in / out follow the playing direction: a reversed slice fades in where it starts playing
//      (the slice's end) and out where it stops (its start).
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/PluginParams.h"
#include "../../src/engine/Dsp.h"
#include "../../src/engine/Generators.h"

using namespace gl;
using namespace gl::pp;

namespace {
constexpr double kSr = 44100.0;
struct Buf {
  std::vector<float> l, r;
};
// A steady 300 Hz tone; `ramp`: the first half (slice 1) rises from silence.
SamplePtr makeSample(bool ramp) {
  auto s = std::make_shared<Sample>();
  s->sampleRate = kSr;
  s->left.resize(44100), s->right.resize(44100);
  for (size_t i = 0; i < 44100; ++i) {
    double v = 0.5 * std::sin(2 * dsp::kPi * 300.0 * static_cast<double>(i) / kSr);
    if (ramp && i < 22050) v *= static_cast<double>(i) / 22050.0;
    s->left[i] = s->right[i] = static_cast<float>(v);
  }
  return s;
}
PluginState kerf(std::initializer_list<std::pair<int, float>> set = {}) {
  PluginState s = defaultPluginState("gl.slicer");
  s.params[static_cast<size_t>(SlMode)] = static_cast<float>(SlModeManual);
  s.params[static_cast<size_t>(slMarker(0))] = 0.f;
  s.params[static_cast<size_t>(slMarker(1))] = 0.5f;
  s.params[static_cast<size_t>(SlDeclick)] = 0.f;
  for (auto [k, v] : set) s.params[static_cast<size_t>(k)] = v;
  return s;
}
Buf run(const PluginState& s, const ChannelAux& aux, size_t n, float vel = 1.f) {
  auto g = createGenerator(s.type);
  Buf out;
  out.l.assign(n, 0.f), out.r.assign(n, 0.f);
  g->noteOn(1, 60, vel, 0);
  ProcessContext c;
  c.sampleRate = kSr;
  c.tempo = 120;
  for (size_t pos = 0; pos < n; pos += 256) {
    const int k = static_cast<int>(std::min<size_t>(256, n - pos));
    g->process(s, aux, c, out.l.data() + pos, out.r.data() + pos, k);
  }
  return out;
}
double rms(const std::vector<float>& v, size_t a, size_t b) {
  double acc = 0;
  for (size_t i = a; i < b; ++i) acc += static_cast<double>(v[i]) * v[i];
  return std::sqrt(acc / static_cast<double>(b - a));
}

void velocityOnStart() {
  ChannelAux aux;
  aux.samples = {makeSample(true)};
  const float dest = static_cast<float>(SlDestStart);
  // velocity on Start with the volume left alone by velocity: only the start point can change the level
  const Buf loud = run(kerf({{SlVelDest, dest}, {SlVelocity, 1.f}}), aux, 2000, 1.f);
  const Buf soft = run(kerf({{SlVelDest, dest}, {SlVelocity, 1.f}}), aux, 2000, 0.4f);
  const Buf none = run(kerf({{SlVelDest, dest}, {SlVelocity, 0.f}}), aux, 2000, 0.4f);
  const double rl = rms(loud.l, 0, 2000), rs = rms(soft.l, 0, 2000), rn = rms(none.l, 0, 2000);
  std::printf("velocity on Start: full velocity %.4f, velocity 0.4 %.4f, amount 0 %.4f\n", rl, rs, rn);
  expect(rs > 5 * rl, "velocity on Start: a softer note starts later in the slice");
  expect(std::fabs(rn - rl) < 1e-6, "velocity on Start, amount 0: no change");
  expect(rl < 0.02, "velocity on Start: full velocity plays the slice from its start");
}

void reversedFades() {
  ChannelAux aux;
  aux.samples = {makeSample(false)};
  const size_t n = 22050;  // slice 1 (half a second), played through
  const Buf fwd = run(kerf({{SlFadeIn, 0.3f}}), aux, n);
  const Buf rev = run(kerf({{SlFadeIn, 0.3f}, {SlReverse, 1.f}}), aux, n);
  // the first 10 % played is inside the fade in, the last 10 % is not, whichever way it plays
  const double fHead = rms(fwd.l, 0, n / 10), fTail = rms(fwd.l, n - n / 5, n - n / 10);
  const double rHead = rms(rev.l, 0, n / 10), rTail = rms(rev.l, n - n / 5, n - n / 10);
  std::printf("fade in 30%%: forward head %.4f tail %.4f; reversed head %.4f tail %.4f\n", fHead, fTail, rHead, rTail);
  expect(fHead < 0.5 * fTail, "forward: the fade in is where it starts");
  expect(rHead < 0.5 * rTail, "reversed: the fade in is where it starts playing (the slice's end)");
  const Buf revOut = run(kerf({{SlFadeOut, 0.3f}, {SlReverse, 1.f}}), aux, n);
  const double oHead = rms(revOut.l, n / 20, n / 10), oTail = rms(revOut.l, n - n / 10, n - n / 20);
  std::printf("fade out 30%%, reversed: head %.4f tail %.4f\n", oHead, oTail);
  expect(oTail < 0.5 * oHead, "reversed: the fade out is where it stops (the slice's start)");
}
}  // namespace

int main() {
  velocityOnStart();
  reversedFades();
  return finish();
}
