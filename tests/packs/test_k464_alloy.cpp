// Gridline - K-464: Alloy's reverb low cut, high cut, predelay, diffusion and damping work.
//   1. old states: a state saved before K-464 (shorter parameter vector) loads with the classic
//      reverb and renders bit for bit as before, whatever values the five controls held
//      (hashes taken from the build before the change: GL_K464_PRINT=1 prints the table);
//   2. the neutral settings the factory presets use are the classic reverb bit for bit (the
//      default and preset renders themselves are pinned by test_k401_models_b11);
//   3. each control changes the reverb measurably (band energies, onset, crest factor);
//   4. extremes stay finite; 5. block-size invariance; 6. live sweeps stay finite.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Dsp.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/models/metal.h"
#include "../Check.h"
#include "../RenderPrint.h"

using namespace gl;
using namespace gl::packs::models::metal;

namespace {

constexpr int kOldCount = 119;  // Alloy's parameter count before K-464

uint64_t fnv(uint64_t h, const void* p, size_t n) {
  const auto* b = static_cast<const unsigned char*>(p);
  for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}

struct Out {
  std::vector<float> L, R;
  uint64_t hash = 0;
  bool finite = true;
};

// Two notes, `seconds` at `sr` in `block`-sample blocks.
Out render(const PluginState& st, int block = 256, double seconds = 2.5, double sr = 44100, double tempo = 120) {
  Out o;
  auto g = packs::createGenerator(st.type);
  if (!g) return o;
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = sr;
  ctx.tempo = tempo;
  const int total = static_cast<int>(seconds * sr);
  const int on2 = static_cast<int>(0.25 * sr), off1 = static_cast<int>(0.5 * sr), off2 = static_cast<int>(0.75 * sr);
  std::vector<float> L(static_cast<size_t>(block)), R(static_cast<size_t>(block));
  uint64_t h = 1469598103934665603ull;
  for (int pos = 0; pos < total; pos += block) {
    const int n = std::min(block, total - pos);
    if (pos == 0) g->noteOn(1, 60, 0.8f, 0);
    if (pos <= on2 && on2 < pos + n) g->noteOn(2, 67, 0.6f, on2 - pos);
    if (pos <= off1 && off1 < pos + n) g->noteOff(1, off1 - pos);
    if (pos <= off2 && off2 < pos + n) g->noteOff(2, off2 - pos);
    std::fill(L.begin(), L.end(), 0.0f);
    std::fill(R.begin(), R.end(), 0.0f);
    g->process(st, aux, ctx, L.data(), R.data(), n);
    for (int i = 0; i < n; ++i) {
      o.finite = o.finite && std::isfinite(L[static_cast<size_t>(i)]) && std::isfinite(R[static_cast<size_t>(i)]);
      o.L.push_back(L[static_cast<size_t>(i)]);
      o.R.push_back(R[static_cast<size_t>(i)]);
    }
    h = fnv(h, L.data(), sizeof(float) * static_cast<size_t>(n));
    h = fnv(h, R.data(), sizeof(float) * static_cast<size_t>(n));
  }
  o.hash = h;
  return o;
}

// An Alloy state as saved before K-464: kOldCount values, the reverb on and the five controls
// (plus the tempo predelay switch) at values that did nothing then.
struct OldCase {
  float lowCut, highCut, predelay, diffusion, damp, tempo, room, decay;
};
const OldCase kOld[] = {
    {75, 40, 0, 100, 40, 0, 40, 15},      // the defaults
    {19, 5, 384, 0, 5, 0, 70, 60},        // minima / maxima
    {3000, 221, 384, 0, 221, 1, 100, 200},
    {400, 120, 96, 50, 20, 0, 55, 40},    // typical values an FL import holds
    {150, 60, 48, 80, 90, 1, 30, 25},
    {1200, 15, 200, 10, 180, 0, 80, 120},
};

PluginState oldState(const OldCase& c) {
  PluginState s = defaultPluginState("gl.alloy");
  s.params.resize(kOldCount);
  s.params[AlSeed1] = 812, s.params[AlSeed2] = 77;  // a fixed timbre (seed 0 is random per note)
  s.params[AlRvOn] = 1, s.params[AlRvWet] = 70;
  s.params[AlRvLowCut] = c.lowCut, s.params[AlRvHighCut] = c.highCut, s.params[AlRvPredelay] = c.predelay;
  s.params[AlRvDiffusion] = c.diffusion, s.params[AlRvDamp] = c.damp, s.params[AlRvTempo] = c.tempo;
  s.params[AlRvRoom] = c.room, s.params[AlRvDecay] = c.decay;
  normalizePluginState(s);
  return s;
}

const uint64_t kOldHash[] = {
#include "k464_alloy_old.inc"
    0};
// The same renders as portable prints (RenderPrint.h), for machines whose last bits differ.
const char* const kOldPrint[] = {
#include "k464_alloy_old_prints.inc"
    nullptr};

// A new Alloy with the reverb on (wet, long), the five controls neutral; chorus and delay off so the
// reverb is the only effect.
PluginState fresh() {
  PluginState s = defaultPluginState("gl.alloy");
  s.params[AlSeed1] = 812, s.params[AlSeed2] = 77;
  s.params[AlChOrder] = 0, s.params[AlDlOn] = 0;
  s.params[AlRvOn] = 1, s.params[AlRvWet] = 128, s.params[AlRvRoom] = 70, s.params[AlRvDecay] = 60;
  s.params[AlRvLowCut] = 19, s.params[AlRvHighCut] = 221, s.params[AlRvPredelay] = 0, s.params[AlRvDiffusion] = 100, s.params[AlRvDamp] = 40;
  return s;
}
// The reverb's own output: the render minus the same render with the reverb off.
std::vector<float> wetOf(const PluginState& s, double sr = 44100, double tempo = 120) {
  PluginState dry = s;
  dry.params[AlRvOn] = 0;
  const Out a = render(s, 256, 2.5, sr, tempo), b = render(dry, 256, 2.5, sr, tempo);
  std::vector<float> w(a.L.size());
  for (size_t i = 0; i < w.size(); ++i) w[i] = a.L[i] - b.L[i];
  return w;
}
// Energy of x in [from, to) samples after a 2nd-order filter (0 none, 1 low pass, 2 high pass at hz).
double bandEnergy(const std::vector<float>& x, size_t from, size_t to, int kind, double hz, double sr = 44100) {
  dsp::Biquad f[4];  // 48 dB/oct, so the strong low partials do not leak into a high band
  for (auto& b : f)
    if (kind) b.set(kind == 1 ? dsp::Biquad::LowPass : dsp::Biquad::HighPass, sr, hz, 0.707, 0);
  double e = 0;
  for (size_t i = 0; i < std::min(to, x.size()); ++i) {
    double y = x[i];
    if (kind)
      for (auto& b : f) y = b.process(y);
    if (i >= from) e += y * y;
  }
  return e;
}
size_t onset(const std::vector<float>& w, float thr = 1e-4f) {
  for (size_t i = 0; i < w.size(); ++i)
    if (std::fabs(w[i]) > thr) return i;
  return w.size();
}
double db(double a, double b) { return 10.0 * std::log10(std::max(a, 1e-30) / std::max(b, 1e-30)); }

}  // namespace

int main() {
  const bool print = std::getenv("GL_K464_PRINT") != nullptr;
  // 1. Old states keep their sound.
  const size_t nOld = sizeof kOld / sizeof kOld[0];
  for (size_t i = 0; i < nOld; ++i) {
    const Out o = render(oldState(kOld[i]));
    if (print) std::printf("0x%016llxull,\n", static_cast<unsigned long long>(o.hash));
    const std::string pr = test::renderPrint(o.L, o.R);
    if (std::getenv("GL_RENDER_PRINTS")) std::printf("\"%s\",\n", pr.c_str());
    const bool printSame = i < sizeof kOldPrint / sizeof kOldPrint[0] - 1 && test::printsClose(kOldPrint[i], pr);
    expect(i < sizeof kOldHash / sizeof kOldHash[0] - 1 && (kOldHash[i] == o.hash || printSame),
           ("old state " + std::to_string(i) + ": renders bit for bit as before K-464").c_str());
  }
  {
    // The 119 parameters from before are unchanged (the hash test_k401_models_b11 recorded for them).
    const PluginInfo* info = findPlugin("gl.alloy");
    uint64_t h = 1469598103934665603ull;
    for (size_t k = 0; info && k < static_cast<size_t>(kOldCount) && k < info->params.size(); ++k) {
      const ParamDesc& d = info->params[k];
      h = fnv(h, d.name.data(), d.name.size());
      h = fnv(h, d.unit.data(), d.unit.size());
      const double nums[3] = {d.min, d.max, d.def};
      h = fnv(h, nums, sizeof nums);
      const int kind = static_cast<int>(d.kind), scale = static_cast<int>(d.scale);
      h = fnv(h, &kind, sizeof kind);
      h = fnv(h, &scale, sizeof scale);
      for (const std::string& c : d.choices) h = fnv(h, c.data(), c.size());
    }
    expect(h == 0x5a5117a0012b103dull, "the parameters from before K-464 are unchanged");
    PluginState sh = defaultPluginState("gl.alloy");
    sh.params.resize(kOldCount);
    normalizePluginState(sh);
    expect(sh.params.size() == static_cast<size_t>(AlParamCount) && sh.params[AlRvClassic] == 1.0f, "an old state loads with the classic reverb");
    PluginState now = defaultPluginState("gl.alloy");
    expect(now.params[AlRvClassic] == 0.0f, "a new instance has every reverb control active");
    PluginState full = now;
    normalizePluginState(full);
    expect(full.params == now.params, "a state saved now loads unchanged");
    // The engine treats an unnormalised short vector as classic too.
    PluginState raw = oldState(kOld[3]);
    PluginState rawShort = raw;
    rawShort.params.resize(kOldCount);
    expect(render(rawShort).hash == render(raw).hash, "an unnormalised old vector plays the classic reverb");
    // Classic on a new state: the five controls do nothing.
    PluginState c1 = raw, c2 = raw;
    c2.params[AlRvLowCut] = 2000, c2.params[AlRvHighCut] = 10, c2.params[AlRvPredelay] = 300, c2.params[AlRvDiffusion] = 0,
    c2.params[AlRvDamp] = 6, c2.params[AlRvTempo] = 1;
    expect(render(c1).hash == render(c2).hash, "Classic leaves out low cut, high cut, predelay, tempo, diffusion and damping");
  }
  // 2. The neutral settings (low cut 19 = off, high cut 221 = off, no predelay, diffusion 100,
  //    damping 40) are the classic reverb bit for bit: the factory presets use them.
  {
    PluginState a = fresh(), b = fresh();
    b.params[AlRvClassic] = 1, b.params[AlRvLowCut] = 900, b.params[AlRvDamp] = 7;
    expect(render(a).hash == render(b).hash, "neutral reverb controls = the classic reverb");
    PluginState c = fresh();
    c.params[AlRvLowCut] = 20;
    expect(render(c).hash != render(a).hash, "low cut just above its minimum acts");
  }
  // 3. Each control changes the reverb audibly.
  const size_t tail0 = 44100, tail1 = 110250;  // 1.0 .. 2.5 s (the notes end at 0.75 s)
  const std::vector<float> ref = wetOf(fresh());
  const double refAll = bandEnergy(ref, tail0, tail1, 0, 0);
  std::printf("# reference reverb tail energy %.3g\n", refAll);
  expect(refAll > 1e-3, "the reverb tail is there");
  {
    PluginState s = fresh();
    s.params[AlRvLowCut] = 1500;
    const std::vector<float> w = wetOf(s);
    const double d = db(bandEnergy(w, tail0, tail1, 1, 400), bandEnergy(ref, tail0, tail1, 1, 400));
    std::printf("# low cut 1500 Hz: energy below 400 Hz %+.1f dB\n", d);
    expect(d < -12, "low cut removes the low end of the reverb");
    s.params[AlRvLowCut] = 3000;
    expect(bandEnergy(wetOf(s), tail0, tail1, 2, 6000) > 0.3 * bandEnergy(ref, tail0, tail1, 2, 6000), "low cut keeps the top");
  }
  {
    PluginState s = fresh();
    s.params[AlRvHighCut] = 10;  // 1 kHz
    const std::vector<float> w = wetOf(s);
    const double d = db(bandEnergy(w, tail0, tail1, 2, 4000), bandEnergy(ref, tail0, tail1, 2, 4000));
    std::printf("# high cut 1 kHz: energy above 4 kHz %+.1f dB\n", d);
    expect(d < -15, "high cut removes the top of the reverb");
    PluginState m = fresh();
    m.params[AlRvHighCut] = 40;  // the default 4 kHz
    const double dm = db(bandEnergy(wetOf(m), tail0, tail1, 2, 4000), bandEnergy(ref, tail0, tail1, 2, 4000));
    std::printf("# high cut 4 kHz: energy above 4 kHz %+.1f dB\n", dm);
    expect(dm < -2 && dm > d, "the default high cut (4 kHz) darkens less than 1 kHz");
  }
  {
    PluginState s = fresh();
    s.params[AlRvPredelay] = 192;  // 0.5 s
    const size_t o0 = onset(ref), o1 = onset(wetOf(s));
    std::printf("# predelay 192: reverb onset %zu -> %zu samples\n", o0, o1);
    expect(o1 >= o0 + 21000 && o1 <= o0 + 23100, "predelay 192 holds the reverb back by half a second");
    s.params[AlRvTempo] = 1;  // 192 = one beat: 0.5 s at 120 BPM, 1 s at 60 BPM
    const size_t t120 = onset(wetOf(s, 44100, 120)), t60 = onset(wetOf(s, 44100, 60));
    std::printf("# tempo predelay 1 beat: onset %zu at 120 BPM, %zu at 60 BPM\n", t120, t60);
    expect(t120 >= o0 + 21000 && t120 <= o0 + 23100 && t60 >= o0 + 43000 && t60 <= o0 + 45300, "Tempo predelay follows the beat");
    PluginState mx = fresh();
    mx.params[AlRvPredelay] = 384, mx.params[AlRvTempo] = 1;
    const size_t tmax = onset(wetOf(mx, 44100, 20));  // 2 beats at 20 BPM = 6 s: held at 2 s
    expect(tmax >= o0 + 87000 && tmax <= o0 + 89300, "predelay stops at its 2 s buffer");
  }
  {
    PluginState s = fresh();
    s.params[AlRvDiffusion] = 0;
    const std::vector<float> w = wetOf(s);
    double diff = 0;
    for (size_t i = 0; i < w.size(); ++i) diff += (w[i] - ref[i]) * (w[i] - ref[i]);
    const double d = db(diff, bandEnergy(ref, 0, ref.size(), 0, 0));
    std::printf("# diffusion 0: difference %+.1f dB of the reverb\n", d);
    expect(d > -10, "diffusion changes the reverb");
    // The all-passes are flat in level: diffusion reshapes the reverb in time, not its loudness.
    const double le = db(bandEnergy(w, tail0, tail1, 0, 0), refAll);
    std::printf("# diffusion 0: tail level %+.1f dB\n", le);
    expect(std::fabs(le) < 8, "diffusion keeps the reverb's level");
  }
  {
    PluginState dark = fresh(), bright = fresh();
    dark.params[AlRvDamp] = 5, bright.params[AlRvDamp] = 221;
    const std::vector<float> wd = wetOf(dark), wb = wetOf(bright);
    const double hd = bandEnergy(wd, tail0, tail1, 2, 3000), hb = bandEnergy(wb, tail0, tail1, 2, 3000), hr = bandEnergy(ref, tail0, tail1, 2, 3000);
    std::printf("# damping: tail above 3 kHz %+.1f dB at 5, %+.1f dB at 221 (against 40)\n", db(hd, hr), db(hb, hr));
    expect(db(hd, hr) < -6, "more damping darkens the tail");
    expect(db(hb, hr) > 3, "less damping brightens the tail");
  }
  // 4. Extremes stay finite (every sample rate, the five controls and room / decay at both ends).
  for (double sr : {44100.0, 48000.0, 96000.0, 192000.0})
    for (int pass = 0; pass < 4; ++pass) {
      PluginState s = fresh();
      const bool hi = pass & 1, alt = pass & 2;
      s.params[AlRvLowCut] = hi ? 3000 : 20, s.params[AlRvHighCut] = alt ? 221 : (hi ? 220 : 5), s.params[AlRvPredelay] = hi ? 384 : 1;
      s.params[AlRvDiffusion] = alt ? 100 : 0, s.params[AlRvDamp] = hi ? 221 : 5, s.params[AlRvTempo] = alt;
      s.params[AlRvRoom] = hi ? 100 : 1, s.params[AlRvDecay] = hi ? 200 : 1;
      const Out o = render(s, 256, 1.0, sr, alt ? 10 : 300);
      float pk = 0;
      for (float v : o.L) pk = std::max(pk, std::fabs(v));
      expect(o.finite && pk < 8.0f, ("extreme reverb settings stay finite and bounded at " + std::to_string(static_cast<int>(sr)) + " Hz, pass " +
                                     std::to_string(pass)).c_str());
    }
  // 5. Block-size invariance (the filters and predelay run per sample).
  {
    PluginState s = fresh();
    s.params[AlRvLowCut] = 300, s.params[AlRvHighCut] = 30, s.params[AlRvPredelay] = 77, s.params[AlRvDiffusion] = 35, s.params[AlRvDamp] = 90;
    const Out a = render(s, 64, 1.5), b = render(s, 512, 1.5), c = render(s, 1000, 1.5);
    double m = 0;
    for (size_t i = 0; i < a.L.size(); ++i) m = std::max({m, static_cast<double>(std::fabs(a.L[i] - b.L[i])), static_cast<double>(std::fabs(a.L[i] - c.L[i]))});
    std::printf("# block sizes 64 / 512 / 1000: max difference %.2g\n", m);
    expect(m < 1e-3, "block-size invariant");
  }
  // 6. Live change: moving predelay / low cut mid-note stays finite (no reallocation).
  {
    auto g = packs::createGenerator("gl.alloy");
    PluginState s = fresh();
    ChannelAux aux;
    packs::prepareAux(s, aux);
    ProcessContext ctx;
    ctx.sampleRate = 48000, ctx.tempo = 120;
    std::vector<float> L(128), R(128);
    bool fin = true;
    g->noteOn(1, 60, 0.9f, 0);
    for (int b = 0; b < 600; ++b) {
      s.params[AlRvPredelay] = static_cast<float>((b * 7) % 385), s.params[AlRvLowCut] = static_cast<float>(19 + (b * 53) % 2981);
      s.params[AlRvHighCut] = static_cast<float>(5 + (b * 11) % 217), s.params[AlRvDamp] = static_cast<float>(5 + (b * 13) % 217);
      s.params[AlRvClassic] = (b / 100) % 2 ? 1.0f : 0.0f;
      std::fill(L.begin(), L.end(), 0.0f), std::fill(R.begin(), R.end(), 0.0f);
      g->process(s, aux, ctx, L.data(), R.data(), 128);
      for (int i = 0; i < 128; ++i) fin = fin && std::isfinite(L[static_cast<size_t>(i)]) && std::fabs(L[static_cast<size_t>(i)]) < 8;
    }
    expect(fin, "sweeping the reverb controls and Classic live stays finite");
  }
  return finish();
}
