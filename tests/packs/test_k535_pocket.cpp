// Gridline - K-535: Pocket Synth (gl.pocketsynth) in Lead. Press C, press E, release C, release E:
// the voice glided back to C and kept sounding, because releasing C found no voice carrying its id
// (the legato voice had moved on to E) and returned before clearing the held key.
#include <algorithm>
#include <cmath>
#include <memory>
#include <cstdio>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/synths/pocket.h"
#include "../Check.h"

using namespace gl;
namespace pk = gl::packs::synths::pocket;

namespace {
constexpr double kSr = 48000;
struct Rig {
  PluginState s = defaultPluginState("gl.pocketsynth");
  std::unique_ptr<Generator> g;
  ChannelAux aux;
  ProcessContext ctx;
  std::vector<float> L, R;
  explicit Rig(float mode) {
    s.params[static_cast<size_t>(pk::PkVoiceMode)] = mode;
    g = packs::createGenerator(s.type);
    packs::prepareAux(s, aux);
    ctx.sampleRate = kSr;
    ctx.tempo = 120;
  }
  double run(double secs) {  // RMS of the last 0.1 s
    const size_t n = static_cast<size_t>(secs * kSr);
    L.assign(n, 0.f), R.assign(n, 0.f);
    for (size_t p = 0; p < n; p += 256) g->process(s, aux, ctx, L.data() + p, R.data() + p, static_cast<int>(std::min<size_t>(256, n - p)));
    double e = 0;
    const size_t a = n - static_cast<size_t>(0.1 * kSr);
    for (size_t i = a; i < n; ++i) e += static_cast<double>(L[i]) * L[i] + static_cast<double>(R[i]) * R[i];
    return std::sqrt(e / static_cast<double>(2 * (n - a)));
  }
};
}  // namespace

int main() {
  const struct { float mode; const char* name; } modes[] = {{0.f, "poly"}, {0.5f, "mono"}, {1.f, "lead"}};
  for (const auto& m : modes) {
    // Earlier key released first.
    Rig r(m.mode);
    r.g->noteOn(1, 60, 0.9f, 0);
    r.run(0.3);
    r.g->noteOn(2, 64, 0.9f, 0);
    const double both = r.run(0.3);
    r.g->noteOff(1, 0);
    r.run(0.3);
    r.g->noteOff(2, 0);
    const double after = r.run(6.0);
    std::printf("%s, first key up first: playing %.4f, 6 s after the last key %.7f, active %d\n", m.name, both, after, r.g->active() ? 1 : 0);
    expect(both > 1e-3, (std::string(m.name) + ": it plays").c_str());
    expect(after < 1e-5, (std::string(m.name) + ": silent once both keys are up (first key released first)").c_str());

    // Later key released first: Lead glides back to the first key, which then ends the voice.
    Rig q(m.mode);
    q.g->noteOn(1, 60, 0.9f, 0);
    q.run(0.3);
    q.g->noteOn(2, 64, 0.9f, 0);
    q.run(0.3);
    q.g->noteOff(2, 0);
    const double back = q.run(0.3);
    q.g->noteOff(1, 0);
    const double after2 = q.run(6.0);
    std::printf("%s, later key up first: still held %.4f, 6 s after the last key %.7f\n", m.name, back, after2);
    if (m.mode != 0.5f) expect(back > 1e-3, (std::string(m.name) + ": the first key still sounds while held").c_str());
    expect(after2 < 1e-5, (std::string(m.name) + ": silent once both keys are up (later key released first)").c_str());
  }
  // LFO -> Osc mod at full depth pushes the second reader of kinds 1, 3 and 4 up to 25 octaves; its phase
  // increment was cast from a double far past 2^32 (undefined behaviour: -fsanitize=float-cast-overflow reports it here on the old code).
  for (float kind : {1.f / 9, 3.f / 9, 4.f / 9}) {
    Rig r(0);
    r.s.params[static_cast<size_t>(pk::PkOscKind)] = kind + 0.01f;
    r.s.params[static_cast<size_t>(pk::PkOscMod)] = 1;
    r.s.params[static_cast<size_t>(pk::PkLfoDest)] = 1;    // Osc
    r.s.params[static_cast<size_t>(pk::PkLfoAmount)] = 1;  // full depth
    r.s.params[static_cast<size_t>(pk::PkLfoShape)] = 1;  // square: full depth from the first block
    r.g->noteOn(1, 108, 1.f, 0);
    const double a = r.run(2.0);
    bool finite = true;
    for (size_t i = 0; i < r.L.size(); ++i) finite = finite && std::isfinite(r.L[i]) && std::isfinite(r.R[i]);
    std::printf("kind %.0f, LFO -> Osc at full depth, key 108: RMS %.4f, finite %d\n", kind * 9, a, finite ? 1 : 0);
    expect(finite && a > 1e-4, "LFO -> Osc at full depth: sound stays finite");
  }
  // The chorus's right tap read half a sample past the newest one (+-d samples, not +-d of the 10 ms buffer like the left), so its
  // delay never moved. The wet signal (chorus on less chorus off) is found in the dry sum at the lag of best match,
  // window by window: on each side that lag must sweep through many places.
  {
    auto rig = [](float on) {
      auto r = std::make_unique<Rig>(0.f);
      r->s.params[static_cast<size_t>(pk::PkNoise)] = 1;  // noise: one clear match per window
      r->s.params[static_cast<size_t>(pk::PkCutoff)] = 1;
      r->s.params[static_cast<size_t>(pk::PkChorus)] = on;
      r->s.params[static_cast<size_t>(pk::PkChorusDepth)] = 1;
      r->s.params[static_cast<size_t>(pk::PkChorusMix)] = 1;
      r->s.params[static_cast<size_t>(pk::PkChorusRate)] = 0.5f;
      r->s.params[static_cast<size_t>(pk::PkLfoAmount)] = 0.5f;  // no LFO
      r->g->noteOn(1, 60, 1.f, 0);
      r->run(2.0);
      return r;
    };
    const auto wet = rig(1), dry = rig(0);
    auto lagSpread = [&](const std::vector<float>& w) {
      const size_t win = 1024;
      std::vector<double> lags;
      for (size_t p = static_cast<size_t>(0.5 * kSr); p + win < w.size(); p += win) {
        int best = 0;
        double bc = -1;
        for (int lag = 0; lag <= 600; ++lag) {
          double c = 0, e = 0;
          for (size_t i = p; i < p + win; ++i) {
            const double d = static_cast<double>(dry->L[i - static_cast<size_t>(lag)]) + dry->R[i - static_cast<size_t>(lag)];
            c += (static_cast<double>(w[i]) - (&w == &wet->L ? dry->L[i] : dry->R[i])) * d, e += d * d;
          }
          c /= std::sqrt(std::max(1e-12, e));
          if (c > bc) bc = c, best = lag;
        }
        lags.push_back(best);
      }
      std::vector<int> bins;  // distinct lags, in 8-sample bins
      for (double l : lags)
        if (std::find(bins.begin(), bins.end(), static_cast<int>(l) / 8) == bins.end()) bins.push_back(static_cast<int>(l) / 8);
      return static_cast<double>(bins.size());
    };
    const double sl = lagSpread(wet->L), sr = lagSpread(wet->R);
    std::printf("chorus: the wet delay takes %.0f places on the left, %.0f on the right\n", sl, sr);
    expect(sl >= 8, "chorus: the left tap sweeps");
    expect(sr >= 8, "chorus: the right tap sweeps too (it sat between the newest and the oldest sample)");
  }
  return finish();
}
