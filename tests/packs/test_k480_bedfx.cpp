// K-480 S6a: effects on a surround bed (the Master, a surround bus). With a 5.1 / 7.1 layout the bed goes
// through the strip's effects:
//   - the limiter and the compressor run linked: one detector over every channel but the LFE, one gain on
//     all of them (every channel stays under the ceiling; a loud surround channel ducks the fronts too);
//   - other built-ins run as copies per pair (L/R, Ls/Rs, Lb/Rb) and per channel (C, LFE, as dual mono):
//     a per-pair EQ is exactly two stereo runs;
//   - an installed (hosted) plugin is stereo-only: bypassed in surround (the strip says so), active in
//     stereo.
// The stereo part of the strip (tracks that are not placed) joins the bed before the effects. Surround off:
// nothing changes (the S0 goldens).
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Effects.h"
#include "engine/Program.h"
#include "engine/Spatial.h"

using namespace gl;

namespace {

constexpr int kRate = 48000;

// The test effects: a steady sine (param 0 Hz, param 1 peak) the same on both sides; a stereo-only stub
// "installed plugin" that mutes what it gets.
class TestSine final : public Effect {
 public:
  void process(const PluginState& s, const ProcessContext&, float* L, float* R, int n) override {
    const double f = s.params.size() > 0 ? s.params[0] : 100.0, a = s.params.size() > 1 ? s.params[1] : 0.25;
    for (int i = 0; i < n; ++i, ++t_) L[i] = R[i] = static_cast<float>(a * std::sin(6.283185307179586 * f * static_cast<double>(t_) / kRate));
  }
  void reset() override { t_ = 0; }

 private:
  long t_ = 0;
};
class StubHosted final : public Effect {
 public:
  void process(const PluginState&, const ProcessContext&, float* L, float* R, int n) override {
    for (int i = 0; i < n; ++i) L[i] = R[i] = 0.0f;
  }
  void reset() override {}
};
// A one-sample click (1.0 on both sides) at the effect's own frame param 0.
class TestClick final : public Effect {
 public:
  void process(const PluginState& s, const ProcessContext&, float* L, float* R, int n) override {
    const long at = s.params.empty() ? 1000 : static_cast<long>(s.params[0]);
    for (int i = 0; i < n; ++i, ++t_) L[i] = R[i] = t_ == at ? 1.0f : 0.0f;
  }
  void reset() override { t_ = 0; }

 private:
  long t_ = 0;
};
// A stereo-only "installed plugin" that reports kLat samples of latency and delays by exactly that.
constexpr int kLat = 77;
class LatencyHosted final : public Effect {
 public:
  void process(const PluginState&, const ProcessContext&, float* L, float* R, int n) override {
    for (int i = 0; i < n; ++i) {
      const float l = L[i], r = R[i];
      L[i] = l_[pos_], R[i] = r_[pos_];
      l_[pos_] = l, r_[pos_] = r;
      pos_ = (pos_ + 1) % kLat;
    }
  }
  int latencySamples() const override { return kLat; }
  void reset() override {
    for (int i = 0; i < kLat; ++i) l_[i] = r_[i] = 0.0f;
    pos_ = 0;
  }

 private:
  float l_[kLat] = {}, r_[kLat] = {};
  int pos_ = 0;
};
std::unique_ptr<Effect> testFactory(const std::string& type) {
  if (type == "test.sine") return std::make_unique<TestSine>();
  if (type == "test.click") return std::make_unique<TestClick>();
  if (type == "vst3:test.stub") return std::make_unique<StubHosted>();
  if (type == "vst3:test.latency") return std::make_unique<LatencyHosted>();
  return nullptr;
}

int paramIndex(const std::string& type, const std::string& name) {
  const PluginInfo* p = findPlugin(type);
  if (p)
    for (size_t i = 0; i < p->params.size(); ++i)
      if (p->params[i].name == name) return static_cast<int>(i);
  std::fprintf(stderr, "no parameter %s on %s\n", name.c_str(), type.c_str());
  return -1;
}
PluginState fx(const std::string& type, std::vector<std::pair<std::string, float>> set = {}) {
  PluginState s = defaultPluginState(type);
  for (const auto& [name, v] : set) {
    const int k = paramIndex(type, name);
    if (k >= 0) s.params[static_cast<size_t>(k)] = v;
  }
  return s;
}

// Insert i plays a `hz` sine at `peak`, placed at `az` (unplaced: az NaN).
void addSine(Song& s, int i, double hz, double peak, double az) {
  s.mixer[static_cast<size_t>(i)].slots[0].plugin.type = "test.sine";
  s.mixer[static_cast<size_t>(i)].slots[0].plugin.params = {static_cast<float>(hz), static_cast<float>(peak)};
  if (!std::isnan(az)) {
    s.mixer[static_cast<size_t>(i)].az = static_cast<float>(az);
    s.mixer[static_cast<size_t>(i)].placed = true;
  }
}

struct Run {
  std::vector<float> L, R;
  std::vector<std::vector<float>> bed;
};
Run render(const Song& s, int frames, int block = 256) {
  ProgramBuilder b;
  AudioEngine e(kRate);
  b.setSampleRate(kRate);
  e.setProgram(b.build(s));
  e.setMode(PlayMode::Pattern);
  if (!s.patterns.empty()) e.setPattern(s.patterns[0].id);
  e.play();
  Run r;
  r.bed.assign(spatial::kMaxBed, {});
  std::vector<float> L(static_cast<size_t>(block)), R(static_cast<size_t>(block));
  std::vector<std::vector<float>> bp(spatial::kMaxBed, std::vector<float>(static_cast<size_t>(block)));
  float* bed[spatial::kMaxBed];
  for (int c = 0; c < spatial::kMaxBed; ++c) bed[c] = bp[static_cast<size_t>(c)].data();
  for (int done = 0; done < frames; done += block) {
    const int n = std::min(block, frames - done);
    e.process(L.data(), R.data(), n, nullptr, bed);
    r.L.insert(r.L.end(), L.begin(), L.begin() + n);
    r.R.insert(r.R.end(), R.begin(), R.begin() + n);
    for (int c = 0; c < spatial::kMaxBed; ++c)
      r.bed[static_cast<size_t>(c)].insert(r.bed[static_cast<size_t>(c)].end(), bp[static_cast<size_t>(c)].begin(), bp[static_cast<size_t>(c)].begin() + n);
  }
  return r;
}
double peak(const std::vector<float>& x, size_t from = 4800) {
  double p = 0;
  for (size_t i = from; i < x.size(); ++i) p = std::max(p, static_cast<double>(std::fabs(x[i])));
  return p;
}
double rms(const std::vector<float>& x, size_t from = 4800) {
  double s = 0;
  size_t c = 0;
  for (size_t i = from; i < x.size(); ++i) s += static_cast<double>(x[i]) * x[i], ++c;
  return c ? std::sqrt(s / static_cast<double>(c)) : 0.0;
}
double db(double a) { return 20.0 * std::log10(std::max(a, 1e-12)); }

// 1. The Master's limiter keeps every bed channel under its ceiling: placed tracks on Rs and C, and a track
// that is not placed (the stereo part), all loud.
void testLinkedLimiterCeiling() {
  for (SurroundLayout lay : {SurroundLayout::S51, SurroundLayout::S71}) {
    Song s = makeEmptySong();
    s.surround.layout = lay;
    addSine(s, 1, 220, 0.9, 110);           // Rs (5.1) / near Rs (7.1)
    addSine(s, 2, 330, 0.9, 0);             // C
    addSine(s, 3, 440, 0.9, std::nan(""));  // the stereo part
    s.mixer[0].slots[0].plugin = fx("gl.limiter", {{"Ceiling", -6.0f}});
    const Run r = render(s, kRate);
    const int nc = lay == SurroundLayout::S71 ? 8 : 6;
    double worst = 0;
    for (int c = 0; c < nc; ++c) worst = std::max(worst, peak(r.bed[static_cast<size_t>(c)]));
    char what[120];
    std::snprintf(what, sizeof what, "%s: every bed channel stays under the limiter's -6 dB ceiling (worst %.2f dB)",
                  lay == SurroundLayout::S71 ? "7.1" : "5.1", db(worst));
    expect(worst > 0.1 && db(worst) <= -6.0 + 0.01, what);
  }
}

// 2. One detector: the same block gain on every channel (a loud Rs ducks a quiet L by as much).
void testOneDetector() {
  auto lim = createEffect("gl.limiter");
  expect(lim && lim->prepareBed(), "the limiter runs linked on a bed");
  auto cmp = createEffect("gl.comp");
  expect(cmp && cmp->prepareBed(), "the compressor runs linked on a bed");
  if (!lim || !cmp) return;
  for (auto* e : {lim.get(), cmp.get()}) {
    const bool isLim = e == lim.get();
    PluginState st = isLim ? fx("gl.limiter", {{"Ceiling", -12.0f}}) : fx("gl.comp", {{"Threshold", -30.0f}, {"Ratio", 8.0f}});
    e->reset();
    ProcessContext ctx;
    ctx.sampleRate = kRate;
    const int n = 256, blocks = 200;
    std::vector<std::vector<float>> p(6, std::vector<float>(n));
    float* planes[6];
    double inL = 0, outL = 0, inRs = 0, outRs = 0;
    long t = 0;
    for (int b = 0; b < blocks; ++b) {
      for (int i = 0; i < n; ++i, ++t) {
        const double ph = 6.283185307179586 * 500.0 * static_cast<double>(t) / kRate;
        for (auto& c : p) c[static_cast<size_t>(i)] = 0;
        p[spatial::kL][static_cast<size_t>(i)] = static_cast<float>(0.05 * std::sin(ph));
        p[spatial::kBackR][static_cast<size_t>(i)] = static_cast<float>(0.9 * std::sin(ph));
      }
      if (b >= blocks / 2)
        for (int i = 0; i < n; ++i) inL += std::fabs(p[spatial::kL][static_cast<size_t>(i)]), inRs += std::fabs(p[spatial::kBackR][static_cast<size_t>(i)]);
      for (int c = 0; c < 6; ++c) planes[c] = p[static_cast<size_t>(c)].data();
      e->processBed(st, ctx, planes, 6, spatial::kLfe, n);
      if (b >= blocks / 2)
        for (int i = 0; i < n; ++i) outL += std::fabs(p[spatial::kL][static_cast<size_t>(i)]), outRs += std::fabs(p[spatial::kBackR][static_cast<size_t>(i)]);
    }
    const double gL = db(outL / inL), gRs = db(outRs / inRs);
    char what[160];
    std::snprintf(what, sizeof what, "%s: one detector: a loud Rs ducks a quiet L by as much (L %.2f dB, Rs %.2f dB)",
                  isLim ? "limiter" : "compressor", gL, gRs);
    expect(gRs < -3.0 && std::fabs(gL - gRs) < 0.2, what);
  }
}

// 3. The LFE is not in the detector: a loud LFE alone leaves the other channels as they were.
void testLfeNotDetected() {
  for (const char* type : {"gl.limiter", "gl.comp"}) {
    auto e = createEffect(type);
    if (!e || !e->prepareBed()) {
      expect(false, (std::string(type) + ": runs linked (for the LFE check)").c_str());
      continue;
    }
    const bool isLim = std::string(type) == "gl.limiter";
    // (The compressor's output limiter, a 0 dBFS safety stage, hears every channel: off here, see below.)
    PluginState st = isLim ? fx(type, {{"Ceiling", -12.0f}}) : fx(type, {{"Threshold", -30.0f}, {"Ratio", 8.0f}, {"Output limiter", 0.0f}});
    e->reset();
    ProcessContext ctx;
    ctx.sampleRate = kRate;
    const int n = 256, blocks = 200;
    std::vector<std::vector<float>> p(6, std::vector<float>(n));
    float* planes[6];
    double inL = 0, outL = 0;
    long t = 0;
    for (int b = 0; b < blocks; ++b) {
      for (int i = 0; i < n; ++i, ++t) {
        for (auto& c : p) c[static_cast<size_t>(i)] = 0;
        p[spatial::kL][static_cast<size_t>(i)] = static_cast<float>(0.01 * std::sin(6.283185307179586 * 500.0 * static_cast<double>(t) / kRate));
        p[spatial::kLfe][static_cast<size_t>(i)] = static_cast<float>(0.9 * std::sin(6.283185307179586 * 50.0 * static_cast<double>(t) / kRate));
      }
      if (b >= blocks / 2)
        for (int i = 0; i < n; ++i) inL += std::fabs(p[spatial::kL][static_cast<size_t>(i)]);
      for (int c = 0; c < 6; ++c) planes[c] = p[static_cast<size_t>(c)].data();
      e->processBed(st, ctx, planes, 6, spatial::kLfe, n);
      if (b >= blocks / 2)
        for (int i = 0; i < n; ++i) outL += std::fabs(p[spatial::kL][static_cast<size_t>(i)]);
    }
    char what[140];
    std::snprintf(what, sizeof what, "%s: the LFE is not in the detector (a loud LFE leaves L at %.2f dB)", type, db(outL / inL));
    expect(std::fabs(db(outL / inL)) < 0.1, what);
  }
}

// 3b. The compressor's output limiter (on by default) keeps every channel, the LFE too, at or under 0 dBFS.
void testCompOutputLimiter() {
  auto e = createEffect("gl.comp");
  if (!e || !e->prepareBed()) return;
  PluginState st = fx("gl.comp", {{"Makeup", 12.0f}});
  e->reset();
  ProcessContext ctx;
  ctx.sampleRate = kRate;
  const int n = 256;
  std::vector<std::vector<float>> p(6, std::vector<float>(n));
  float* planes[6];
  double worst = 0;
  long t = 0;
  for (int b = 0; b < 200; ++b) {
    for (int i = 0; i < n; ++i, ++t)
      for (int c = 0; c < 6; ++c)
        p[static_cast<size_t>(c)][static_cast<size_t>(i)] = static_cast<float>(0.7 * std::sin(6.283185307179586 * (60.0 + 90.0 * c) * static_cast<double>(t) / kRate));
    for (int c = 0; c < 6; ++c) planes[c] = p[static_cast<size_t>(c)].data();
    e->processBed(st, ctx, planes, 6, spatial::kLfe, n);
    if (b > 20)
      for (const auto& c : p)
        for (float v : c) worst = std::max(worst, static_cast<double>(std::fabs(v)));
  }
  char what[120];
  std::snprintf(what, sizeof what, "compressor: its output limiter keeps every bed channel at or under 0 dBFS (worst %.2f dB)", db(worst));
  expect(worst > 0.5 && worst <= 1.0, what);
}

// 4. A per-pair EQ is exactly two stereo runs (and C, LFE each a dual-mono run).
void testPerPairEq() {
  Song s = makeEmptySong();
  s.surround.layout = SurroundLayout::S51;
  addSine(s, 1, 1000, 0.3, 30);    // R
  addSine(s, 2, 1500, 0.3, -110);  // Ls
  addSine(s, 3, 700, 0.3, 0);      // C
  s.mixer[3].sub = 1.0f;           // and the LFE
  const Run dry = render(s, kRate / 2);
  const PluginState eq = fx("gl.eq", {{"Band 3 gain", 12.0f}, {"Band 3 freq", 1000.0f}, {"Band 1 gain", -6.0f}});
  s.mixer[0].slots[0].plugin = eq;
  const Run wet = render(s, kRate / 2);
  auto stereoRun = [&](int a, int b) {
    auto e = createEffect("gl.eq");
    e->reset();
    ProcessContext ctx;
    ctx.sampleRate = kRate;
    std::vector<float> x = dry.bed[static_cast<size_t>(a)], y = dry.bed[static_cast<size_t>(b)];
    for (size_t o = 0; o < x.size(); o += 256) e->process(eq, ctx, x.data() + o, y.data() + o, static_cast<int>(std::min<size_t>(256, x.size() - o)));
    double d = 0;
    for (size_t i = 0; i < x.size(); ++i)
      d = std::max(d, static_cast<double>(std::max(std::fabs(x[i] - wet.bed[static_cast<size_t>(a)][i]), std::fabs(y[i] - wet.bed[static_cast<size_t>(b)][i]))));
    return d;
  };
  const double front = stereoRun(spatial::kL, spatial::kR), back = stereoRun(spatial::kBackL, spatial::kBackR);
  const double c = stereoRun(spatial::kC, spatial::kC), lfe = stereoRun(spatial::kLfe, spatial::kLfe);
  char what[200];
  std::snprintf(what, sizeof what, "per-pair EQ: L/R and Ls/Rs equal two stereo runs, C and LFE dual-mono runs (max diff %.1e %.1e %.1e %.1e)", front,
                back, c, lfe);
  expect(front < 1e-5 && back < 1e-5 && c < 1e-5 && lfe < 1e-5 && rms(wet.bed[spatial::kBackL]) > 1e-3, what);
  expect(std::fabs(rms(wet.bed[spatial::kR]) - rms(dry.bed[spatial::kR])) > 1e-3, "per-pair EQ: the EQ changes the bed");
}

// 5. A stereo-only installed plugin (the stub mutes): active in stereo, bypassed in surround (the slot says so).
void testHostedBypass() {
  Song s = makeEmptySong();
  addSine(s, 1, 300, 0.3, std::nan(""));
  s.mixer[0].slots[0].plugin.type = "vst3:test.stub";
  const Run st = render(s, kRate / 4);
  expect(peak(st.L, 0) == 0 && peak(st.R, 0) == 0, "stereo: the installed plugin on the Master is active (the stub mutes)");
  s.surround.layout = SurroundLayout::S51;
  s.mixer[1].az = 30, s.mixer[1].placed = true;
  const Run sur = render(s, kRate / 4);
  expect(rms(sur.bed[spatial::kR]) > 1e-3, "5.1: the stereo-only plugin is bypassed on the bed");
  ProgramBuilder b;
  b.setSampleRate(kRate);
  auto prog = b.build(s);
  expect(prog && !prog->mixer.empty() && prog->mixer[0].slots[0].bedMode == BedFx::Bypassed, "5.1: the Master's slot is marked bypassed (stereo only)");
  Song off = s;
  off.surround.layout = SurroundLayout::Off;
  auto progOff = b.build(off);
  expect(progOff && progOff->mixer[0].slots[0].bedMode == BedFx::None, "stereo: no bed mode");
  s.mixer[0].slots[0].plugin = fx("gl.limiter");
  s.mixer[0].slots[1].plugin = fx("gl.eq");
  auto prog2 = b.build(s);
  expect(prog2 && prog2->mixer[0].slots[0].bedMode == BedFx::Linked && prog2->mixer[0].slots[1].bedMode == BedFx::Pairs,
         "5.1: the limiter runs linked, the EQ per pair");
}

// 6. A bypassed installed plugin's latency stays compensated on the bed: a click placed into a surround bus
// that holds a latency-reporting plugin and a click placed straight on the Master land on the same sample
// (the delay compensation holds the Master's other inputs back by the bus's latency, so the bus's bed must
// be held back by it too, on every channel). Stereo: the same two clicks also land together.
long onset(const std::vector<float>& x) {
  for (size_t i = 0; i < x.size(); ++i)
    if (std::fabs(x[i]) > 1e-3f) return static_cast<long>(i);
  return -1;
}
void testBypassedLatency() {
  for (SurroundLayout lay : {SurroundLayout::S51, SurroundLayout::S71}) {
    for (int block : {64, 256, 1000}) {
      Song s = makeEmptySong();
      s.surround.layout = lay;
      for (int i : {1, 2}) {
        s.mixer[static_cast<size_t>(i)].slots[0].plugin.type = "test.click";
        s.mixer[static_cast<size_t>(i)].slots[0].plugin.params = {2000.0f};
        s.mixer[static_cast<size_t>(i)].placed = true;
      }
      s.mixer[1].az = -30;  // L, through the bus
      s.mixer[2].az = 30;   // R, straight on the Master
      s.mixer[3].sbus = true;
      s.mixer[3].slots[0].plugin.type = "vst3:test.latency";
      s.mixer[1].sends.clear();
      Send sd;
      sd.to = s.mixer[3].id;
      s.mixer[1].sends.push_back(sd);
      const Run r = render(s, kRate / 8, block);
      const long viaBus = onset(r.bed[spatial::kL]), direct = onset(r.bed[spatial::kR]);
      char what[160];
      std::snprintf(what, sizeof what, "%s, block %d: the click through the bus (bypassed plugin, %d samples) lands with the direct one (%ld, %ld)",
                    lay == SurroundLayout::S71 ? "7.1" : "5.1", block, kLat, viaBus, direct);
      expect(viaBus >= 0 && viaBus == direct, what);
      ProgramBuilder b;
      b.setSampleRate(kRate);
      auto prog = b.build(s);
      expect(prog && prog->mixer.size() > 3 && prog->mixer[3].slots[0].bedMode == BedFx::Bypassed, "the bus's installed plugin is bypassed on the bed");
    }
  }
}

}  // namespace

int main() {
  setTestEffectFactory(testFactory);
  testLinkedLimiterCeiling();
  testOneDetector();
  testLfeNotDetected();
  testCompOutputLimiter();
  testPerPairEq();
  testHostedBypass();
  testBypassedLatency();
  return finish();
}
