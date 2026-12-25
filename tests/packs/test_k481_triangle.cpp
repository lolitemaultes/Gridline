// Gridline - K-481 batch 1d: the band-limited triangle (dsp::Osc, Shape::Triangle) starts centred.
//   The triangle is a leaky integral of a band-limited square. Its integrator used to start at 0 whatever the
//   phase, so a note's first cycles swung 0..+1 instead of -1..+1: a +0.5 offset that leaked away over about 20
//   cycles (Tercet's Soft Pad: 4.5 % of full scale at every chord onset). It now starts at the triangle's own
//   value for its phase. The settled wave is unchanged: after the old start's offset has leaked away, both
//   starts give the same samples.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Dsp.h"
#include "../../src/engine/Generators.h"
#include "../../src/engine/Program.h"
#include "../../src/packs/Packs.h"
#include "../Check.h"

using namespace gl::dsp;

namespace {

constexpr double kSr = 48000.0;

// The old start: the same leaky integral of the same band-limited square, from 0.
struct OldTriangle {
  double phase = 0, state = 0;
  double next(double dt) {
    double sq = phase < 0.5 ? 1.0 : -1.0;
    sq += polyBlep(phase, dt);
    sq -= polyBlep(std::fmod(phase + 0.5, 1.0), dt);
    state = dt * 4.0 * sq + (1.0 - dt * 0.05) * state;
    phase += dt;
    if (phase >= 1.0) phase -= std::floor(phase);
    return state;
  }
};

// A real preset that plays the triangle: Tercet (gl.synth) with HQ on is the only dsp::Osc user of it, and Soft
// Pad is the only Tercet preset that picks it (Osc 1). Mean over the first 0.25 s after a note-on, in % of the
// window's RMS. No render hash pins a Tercet triangle note start, so this is the end-to-end check.
double softPadOnsetDc(double pitch) {
  const gl::PluginInfo* info = nullptr;
  for (const auto& p : gl::pluginCatalog())
    if (p.type == "gl.synth") info = &p;
  if (!info) return 1e9;
  size_t idx = info->presets.size();
  for (size_t i = 0; i < info->presets.size(); ++i)
    if (info->presets[i].name == "Soft Pad") idx = i;
  if (idx == info->presets.size()) return 1e9;
  gl::PluginState st = gl::presetState(*info, idx);
  auto g = gl::createGenerator("gl.synth");
  if (!g) return 1e9;
  gl::ChannelAux aux;
  gl::prepareChannelAux(st, aux);
  gl::ProcessContext ctx;
  ctx.sampleRate = 48000;
  ctx.tempo = 120;
  const int total = 12032, block = 256;  // 0.25 s, whole blocks
  std::vector<float> L(total, 0.f), R(total, 0.f);
  for (int pos = 0; pos < total; pos += block) {
    if (pos == 0) g->noteOn(1, pitch, 0.8f, 0);
    g->process(st, aux, ctx, L.data() + pos, R.data() + pos, std::min(block, total - pos));
  }
  double sum = 0, sq = 0;
  for (float x : L) sum += x, sq += double(x) * x;
  const double rms = std::sqrt(sq / total);
  return rms > 1e-9 ? 100.0 * std::fabs(sum / total) / rms : 0.0;
}

}  // namespace

int main() {
  Noise nz;
  for (double hz : {65.41, 261.63, 1046.5})
    for (double start : {0.0, 0.25, 0.6}) {
      const double dt = hz / kSr;
      Osc o;
      o.phase = start;
      OldTriangle ref;
      ref.phase = start;
      // The first 0.25 s: mean over whole cycles (so a part cycle does not read as an offset).
      const int cycles = static_cast<int>(0.25 * hz), n = static_cast<int>(cycles / dt + 0.5);
      double sum = 0, peak = 0;
      for (int i = 0; i < n; ++i) {
        const double y = o.next(Shape::Triangle, dt, nz);
        ref.next(dt);
        sum += y, peak = std::max(peak, std::fabs(y));
      }
      const double mean = sum / n;
      char what[160];
      std::snprintf(what, sizeof what, "triangle %.0f Hz from phase %.2f: mean of the first 0.25 s %.4f (of peak %.2f) is about 0",
                    hz, start, mean, peak);
      std::printf("%s\n", what);
      expect(std::fabs(mean) < 0.01 && peak > 0.9 && peak < 1.1, what);
      // Settled: run both on until the old start's offset is below 1e-12, then the samples match.
      const int settle = static_cast<int>(std::log(1e12) / (dt * 0.05)) + 1;
      for (int i = 0; i < settle; ++i) o.next(Shape::Triangle, dt, nz), ref.next(dt);
      double worst = 0;
      for (int i = 0; i < 4800; ++i) worst = std::max(worst, std::fabs(o.next(Shape::Triangle, dt, nz) - ref.next(dt)));
      std::snprintf(what, sizeof what, "triangle %.0f Hz from phase %.2f: settled samples as before (worst %.1e)", hz, start, worst);
      expect(worst < 1e-9, what);
    }
  // A restarted oscillator (a voice reused for a new note) starts centred again.
  {
    const double dt = 130.81 / kSr;
    Osc o;
    for (int i = 0; i < 20000; ++i) o.next(Shape::Triangle, dt, nz);
    o.restart(0.4);
    double sum = 0;
    const int n = static_cast<int>(32 / dt + 0.5);
    for (int i = 0; i < n; ++i) sum += o.next(Shape::Triangle, dt, nz);
    expect(std::fabs(sum / n) < 0.01, "a restarted triangle starts centred");
  }
  for (double pitch : {48.0, 60.0, 72.0}) {
    const double dc = softPadOnsetDc(pitch);
    char what[120];
    std::snprintf(what, sizeof what, "Tercet Soft Pad note %.0f: the first 0.25 s is centred (mean %.2f %% of RMS)", pitch, dc);
    std::printf("%s\n", what);
    expect(dc < 2.0, what);
  }
  return finish();
}
