// Gridline — K-427 clean-room test suite for Vital (.vital / .vitalbank) preset
// compatibility, wavetable synthesis, DSP fidelity extensions, and default Vital
// folder discovery in Plasma. All test fixtures are generated synthetically in-test
// (zero third-party presets or binary assets).
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <numeric>
#include <string>
#include <vector>

#include "../Check.h"
#include "../../src/core/BrowserIndex.h"
#include "../../src/core/Json.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Presets.h"
#include "../../src/core/Zip.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/plasma/plasma.h"
#include "../../src/packs/plasma/plasma_dsp.h"
#include "../../src/packs/plasma/plasma_vital.h"
#ifdef _WIN32
namespace {
[[maybe_unused]] int setenv(const char* n, const char* v, int) { return _putenv_s(n, v); }
[[maybe_unused]] int unsetenv(const char* n) { return _putenv_s(n, ""); }
}  // namespace
#endif

namespace pl = gl::packs::plasma;
namespace fs = std::filesystem;

namespace {

std::atomic<bool> gAudioWatch{false};
std::atomic<long> gAudioAllocs{0};

}  // namespace

void* operator new(size_t sz) {
  if (gAudioWatch.load(std::memory_order_relaxed)) gAudioAllocs.fetch_add(1, std::memory_order_relaxed);
  void* p = std::malloc(sz ? sz : 1);
  if (!p) throw std::bad_alloc();
  return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
#include "../AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

namespace {

constexpr double kPi = 3.14159265358979323846;

gl::Json jsonBool(bool b) {
  gl::Json j;
  j.type = gl::Json::Type::Bool;
  j.boolean = b;
  return j;
}

std::string b64Encode(const uint8_t* data, size_t len) {
  static const char* kTab = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((len + 2) / 3) * 4);
  for (size_t i = 0; i < len; i += 3) {
    const uint32_t b0 = data[i];
    const uint32_t b1 = (i + 1 < len) ? data[i + 1] : 0u;
    const uint32_t b2 = (i + 2 < len) ? data[i + 2] : 0u;
    const uint32_t v = (b0 << 16) | (b1 << 8) | b2;
    out.push_back(kTab[(v >> 18) & 63]);
    out.push_back(kTab[(v >> 12) & 63]);
    out.push_back((i + 1 < len) ? kTab[(v >> 6) & 63] : '=');
    out.push_back((i + 2 < len) ? kTab[v & 63] : '=');
  }
  return out;
}

std::string f32Base64(const std::vector<float>& samples) {
  std::vector<uint8_t> bytes(samples.size() * 4);
  for (size_t i = 0; i < samples.size(); ++i) std::memcpy(bytes.data() + i * 4, &samples[i], 4);
  return b64Encode(bytes.data(), bytes.size());
}

std::string pcm16Base64(const std::vector<float>& samples) {
  std::vector<uint8_t> bytes(samples.size() * 2);
  for (size_t i = 0; i < samples.size(); ++i) {
    const int16_t s = static_cast<int16_t>(std::lround(std::clamp(samples[i], -1.0f, 1.0f) * 32767.0f));
    bytes[i * 2] = static_cast<uint8_t>(s & 0xFF);
    bytes[i * 2 + 1] = static_cast<uint8_t>((static_cast<uint16_t>(s) >> 8) & 0xFF);
  }
  return b64Encode(bytes.data(), bytes.size());
}

std::string makeWavBase64(const std::vector<float>& mono, int sampleRate) {
  const uint32_t dataBytes = static_cast<uint32_t>(mono.size() * 2);
  const uint32_t riffSize = 36 + dataBytes;
  std::vector<uint8_t> w;
  w.reserve(44 + dataBytes);
  auto put4 = [&](const char* s) { w.insert(w.end(), s, s + 4); };
  auto put32 = [&](uint32_t v) {
    w.push_back(static_cast<uint8_t>(v & 0xFF));
    w.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    w.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    w.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
  };
  auto put16 = [&](uint16_t v) {
    w.push_back(static_cast<uint8_t>(v & 0xFF));
    w.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
  };
  put4("RIFF"); put32(riffSize); put4("WAVE");
  put4("fmt "); put32(16); put16(1); put16(1); put32(static_cast<uint32_t>(sampleRate));
  put32(static_cast<uint32_t>(sampleRate * 2)); put16(2); put16(16);
  put4("data"); put32(dataBytes);
  for (float f : mono) {
    const int16_t s = static_cast<int16_t>(std::lround(std::clamp(f, -1.0f, 1.0f) * 32767.0f));
    put16(static_cast<uint16_t>(s));
  }
  return b64Encode(w.data(), w.size());
}

std::vector<float> makeSineFrame() {
  std::vector<float> f(2048);
  for (int i = 0; i < 2048; ++i) f[static_cast<size_t>(i)] = std::sin(2.0 * kPi * i / 2048.0);
  return f;
}

std::vector<float> makeSawFrame() {
  std::vector<float> f(2048);
  for (int i = 0; i < 2048; ++i) f[static_cast<size_t>(i)] = 1.0f - 2.0f * static_cast<float>(i) / 2048.0f;
  return f;
}

gl::Json makeWaveSourceWt(const std::string& name, const std::vector<float>& f0, const std::vector<float>& f255, int interp = 1) {
  using gl::Json;
  Json wt = Json::makeObject();
  wt.object["name"] = Json::makeString(name);
  wt.object["remove_all_dc"] = jsonBool(true);
  wt.object["full_normalize"] = jsonBool(true);
  Json groups = Json::makeArray();
  Json grp = Json::makeObject();
  Json comps = Json::makeArray();
  Json ws = Json::makeObject();
  ws.object["type"] = Json::makeString("Wave Source");
  ws.object["interpolation"] = Json::makeNumber(interp);
  ws.object["interpolation_style"] = Json::makeNumber(interp == 3 ? 2 : 0);
  Json kfs = Json::makeArray();
  {
    Json kf = Json::makeObject();
    kf.object["position"] = Json::makeNumber(0);
    kf.object["wave_data"] = Json::makeString(f32Base64(f0));
    kfs.array.push_back(std::move(kf));
  }
  if (!f255.empty()) {
    Json kf = Json::makeObject();
    kf.object["position"] = Json::makeNumber(255);
    kf.object["wave_data"] = Json::makeString(f32Base64(f255));
    kfs.array.push_back(std::move(kf));
  }
  ws.object["keyframes"] = std::move(kfs);
  comps.array.push_back(std::move(ws));
  grp.object["components"] = std::move(comps);
  groups.array.push_back(std::move(grp));
  wt.object["groups"] = std::move(groups);
  return wt;
}

gl::Json makeBaseVitalPreset(const std::string& author = "CleanRoom", const std::string& style = "Lead") {
  using gl::Json;
  Json root = Json::makeObject();
  root.object["author"] = Json::makeString(author);
  root.object["comments"] = Json::makeString("Synthetic K-427 verification preset");
  root.object["preset_style"] = Json::makeString(style);
  root.object["synth_version"] = Json::makeString("1.5.5");
  root.object["macro1"] = Json::makeString("BRIGHT");
  root.object["macro2"] = Json::makeString("MOTION");
  root.object["macro3"] = Json::makeString("SPACE");
  root.object["macro4"] = Json::makeString("GRIT");

  Json s = Json::makeObject();
  s.object["volume"] = Json::makeNumber(5473.0);  // ~0 dB in Vital's sqrt-dB scale
  s.object["polyphony"] = Json::makeNumber(8.0);
  s.object["pitch_bend_range"] = Json::makeNumber(2.0);
  s.object["velocity_track"] = Json::makeNumber(0.0);
  s.object["portamento_time"] = Json::makeNumber(-10.0);
  s.object["legato"] = Json::makeNumber(0.0);
  s.object["effect_chain_order"] = Json::makeNumber(0.0);

  // Osc 1 enabled (sine), Osc 2/3 off by default
  s.object["osc_1_on"] = Json::makeNumber(1.0);
  s.object["osc_1_level"] = Json::makeNumber(0.7071);
  s.object["osc_1_pan"] = Json::makeNumber(0.0);
  s.object["osc_1_transpose"] = Json::makeNumber(0.0);
  s.object["osc_1_tune"] = Json::makeNumber(0.0);
  s.object["osc_1_wave_frame"] = Json::makeNumber(0.0);
  s.object["osc_1_unison_voices"] = Json::makeNumber(1.0);
  s.object["osc_1_unison_detune"] = Json::makeNumber(0.0);
  s.object["osc_1_destination"] = Json::makeNumber(3.0);  // Direct out
  s.object["osc_1_phase"] = Json::makeNumber(0.0);
  s.object["osc_1_random_phase"] = Json::makeNumber(0.0);
  s.object["osc_2_on"] = Json::makeNumber(0.0);
  s.object["osc_3_on"] = Json::makeNumber(0.0);

  // Env 1: instant attack, full sustain, short release
  s.object["env_1_delay"] = Json::makeNumber(0.0);
  s.object["env_1_attack"] = Json::makeNumber(0.0);
  s.object["env_1_hold"] = Json::makeNumber(0.0);
  s.object["env_1_decay"] = Json::makeNumber(1.0);
  s.object["env_1_sustain"] = Json::makeNumber(1.0);
  s.object["env_1_release"] = Json::makeNumber(0.15);
  s.object["env_1_attack_power"] = Json::makeNumber(0.0);
  s.object["env_1_decay_power"] = Json::makeNumber(0.0);
  s.object["env_1_release_power"] = Json::makeNumber(0.0);

  // Wavetables (3)
  Json wts = Json::makeArray();
  wts.array.push_back(makeWaveSourceWt("SineToSaw", makeSineFrame(), makeSawFrame(), 1));
  wts.array.push_back(makeWaveSourceWt("Saw", makeSawFrame(), {}, 1));
  wts.array.push_back(makeWaveSourceWt("Sine", makeSineFrame(), {}, 1));
  s.object["wavetables"] = std::move(wts);

  // LFOs (1 triangle)
  Json lfos = Json::makeArray();
  {
    Json l = Json::makeObject();
    l.object["name"] = Json::makeString("Triangle");
    l.object["num_points"] = Json::makeNumber(3);
    Json pts = Json::makeArray();
    for (double v : {0.0, 1.0, 0.5, 0.0, 1.0, 1.0}) pts.array.push_back(Json::makeNumber(v));
    Json pwr = Json::makeArray();
    for (double v : {0.0, 0.0, 0.0}) pwr.array.push_back(Json::makeNumber(v));
    l.object["points"] = std::move(pts);
    l.object["powers"] = std::move(pwr);
    l.object["smooth"] = jsonBool(false);
    lfos.array.push_back(std::move(l));
  }
  s.object["lfos"] = std::move(lfos);

  // Modulations array
  s.object["modulations"] = Json::makeArray();
  root.object["settings"] = std::move(s);
  return root;
}

struct RenderOut {
  std::vector<float> L, R;
  bool allFinite = true;
  float peak = 0.f;
  double rmsL = 0.0, rmsR = 0.0;
  long allocs = 0;
};

RenderOut renderVitalState(const gl::PluginState& st, int midiKey = 69, float vel = 0.9f,
                           int holdFrames = 12000, int releaseFrames = 6000, double sr = 48000.0, bool watchAllocs = false) {
  RenderOut out;
  auto gen = gl::packs::createGenerator(pl::kType);
  if (!gen) return out;
  pl::setSleepAllowed(gen.get(), false);
  gl::ChannelAux caux;
  gl::packs::prepareAux(st, caux);
  gen->prepareHost(st, sr);

  gl::ProcessContext ctx;
  ctx.sampleRate = sr;
  ctx.tempo = 120.0;
  ctx.ppq = 96.0;
  ctx.playing = true;
  ctx.offline = true;

  const int total = holdFrames + releaseFrames;
  out.L.assign(static_cast<size_t>(total), 0.f);
  out.R.assign(static_cast<size_t>(total), 0.f);

  gen->noteOn(1u, static_cast<double>(midiKey), vel, 0);

  constexpr int kBlk = 128;
  bool released = false;
  gAudioAllocs.store(0, std::memory_order_relaxed);
  for (int pos = 0; pos < total; pos += kBlk) {
    if (!released && pos >= holdFrames) {
      gen->noteOff(1u, 0);
      released = true;
    }
    const int n = std::min(kBlk, total - pos);
    ctx.tick = pos / sr * 2.0 * ctx.ppq;
    if (watchAllocs && pos > 0) gAudioWatch.store(true, std::memory_order_relaxed);
    gen->process(st, caux, ctx, out.L.data() + pos, out.R.data() + pos, n);
    gAudioWatch.store(false, std::memory_order_relaxed);
  }
  out.allocs = gAudioAllocs.exchange(0, std::memory_order_relaxed);
  double eL = 0.0, eR = 0.0;
  for (int i = 0; i < total; ++i) {
    const float l = out.L[static_cast<size_t>(i)];
    const float r = out.R[static_cast<size_t>(i)];
    if (!std::isfinite(l) || !std::isfinite(r)) out.allFinite = false;
    out.peak = std::max(out.peak, std::max(std::fabs(l), std::fabs(r)));
    eL += static_cast<double>(l) * l;
    eR += static_cast<double>(r) * r;
  }
  out.rmsL = std::sqrt(eL / std::max(1, total));
  out.rmsR = std::sqrt(eR / std::max(1, total));
  return out;
}

double measureZeroCrossHz(const std::vector<float>& x, int start, int len, double sr) {
  std::vector<double> crossings;
  const int end = std::min(static_cast<int>(x.size()) - 1, start + len);
  for (int i = start; i < end; ++i) {
    if (x[static_cast<size_t>(i)] <= 0.f && x[static_cast<size_t>(i + 1)] > 0.f) {
      const double a = x[static_cast<size_t>(i)];
      const double b = x[static_cast<size_t>(i + 1)];
      const double frac = (b - a) > 1e-9 ? (-a / (b - a)) : 0.0;
      crossings.push_back(static_cast<double>(i) + frac);
    }
  }
  if (crossings.size() < 4) return 0.0;
  const double span = crossings.back() - crossings.front();
  const double cycles = static_cast<double>(crossings.size() - 1);
  return span > 0.0 ? (cycles * sr / span) : 0.0;
}

double spectralCentroidHz(const std::vector<float>& x, int start, int N, double sr) {
  if (start + N > static_cast<int>(x.size())) return 0.0;
  pl::Fft fft;
  fft.init(N);
  std::vector<pl::cpx> buf(static_cast<size_t>(N));
  for (int i = 0; i < N; ++i) {
    const float w = 0.5f - 0.5f * std::cos(static_cast<float>(2.0 * kPi * i / N));
    buf[static_cast<size_t>(i)] = pl::cpx(x[static_cast<size_t>(start + i)] * w, 0.f);
  }
  fft.forward(buf.data());
  double num = 0.0, den = 0.0;
  for (int k = 1; k < N / 2; ++k) {
    const double mag = std::abs(buf[static_cast<size_t>(k)]);
    const double hz = static_cast<double>(k) * sr / N;
    num += hz * mag;
    den += mag;
  }
  return den > 1e-12 ? num / den : 0.0;
}

double windowRms(const std::vector<float>& x, int start, int len) {
  const int end = std::min(static_cast<int>(x.size()), start + len);
  if (end <= start) return 0.0;
  double s = 0.0;
  for (int i = start; i < end; ++i) s += static_cast<double>(x[static_cast<size_t>(i)]) * x[static_cast<size_t>(i)];
  return std::sqrt(s / static_cast<double>(end - start));
}

bool importFromJson(const gl::Json& j, gl::PluginState& st, pl::ImportReport& rep) {
  const std::string text = gl::jsonCompact(j);
  std::vector<uint8_t> bytes(text.begin(), text.end());
  return pl::importVitalBytes(bytes, "test.vital", st, rep);
}

}  // namespace

int main() {
  using gl::Json;
  // ------------------------------------------------------------------ 1. Core math & Vital schema helpers
  {
    expect(std::fabs(pl::vitalPowerScale(0.0, 5.0) - 0.0) < 1e-9, "powerScale(0) == 0");
    expect(std::fabs(pl::vitalPowerScale(1.0, 5.0) - 1.0) < 1e-9, "powerScale(1) == 1");
    expect(std::fabs(pl::vitalPowerScale(0.5, 0.0) - 0.5) < 1e-9, "powerScale linear at p=0");
    expect(pl::vitalPowerScale(0.5, 4.0) < 0.25, "powerScale p>0 is convex (slow start)");
    expect(pl::vitalPowerScale(0.5, -4.0) > 0.75, "powerScale p<0 is concave (fast start)");

    int ord[9] = {};
    pl::decodeVitalFxOrder(0.0, ord);
    bool idOk = true;
    for (int i = 0; i < 9; ++i) idOk = idOk && (ord[i] == i);
    expect(idOk, "Lehmer code 0 decodes to identity 0..8");

    // Non-trivial Lehmer code: swap first element to 8 (Reverb) -> 8 * 8! = 322560
    pl::decodeVitalFxOrder(322560.0, ord);
    expect(ord[0] == 8, "Lehmer code 8*8! places Reverb (8) first");
    int seenMask = 0;
    for (int i = 0; i < 9; ++i) seenMask |= (1 << ord[i]);
    expect(seenMask == 0x1FF, "Lehmer code produces a bijection over 0..8");

    // Line generator Y-axis inversion: vital_y=0 (top) -> plasma_y=1, vital_y=1 (bottom) -> plasma_y=0
    gl::Json lj = gl::Json::makeObject();
    lj.object["num_points"] = gl::Json::makeNumber(3);
    gl::Json pts = gl::Json::makeArray();
    for (double v : {0.0, 1.0, 0.5, 0.0, 1.0, 1.0}) pts.array.push_back(gl::Json::makeNumber(v));
    gl::Json pwr = gl::Json::makeArray();
    for (double v : {0.0, 0.0, 0.0}) pwr.array.push_back(gl::Json::makeNumber(v));
    lj.object["points"] = std::move(pts);
    lj.object["powers"] = std::move(pwr);
    lj.object["smooth"] = jsonBool(false);
    pl::LfoData ld;
    std::vector<float> powers;
    bool smooth = false;
    expect(pl::vital::decodeLineGenerator(lj, ld.pts, &powers, &smooth), "decodeLineGenerator succeeds");
    expect(std::fabs(pl::vital::evalLineGenerator(ld.pts, powers, false, 0.0) - 0.0) < 1e-4, "LFO Y-invert: vital y=1 -> 0");
    expect(std::fabs(pl::vital::evalLineGenerator(ld.pts, powers, false, 0.5) - 1.0) < 1e-4, "LFO Y-invert: vital y=0 -> 1");
    expect(std::fabs(pl::vital::evalLineGenerator(ld.pts, powers, false, 1.0) - 0.0) < 1e-4, "LFO Y-invert: vital y=1 -> 0 at end");
  }

  // ------------------------------------------------------------------ 2. Wavetable synthesis (4 sources + 6 modifiers)
  {
    using gl::Json;
    // Wave Source with Spectral interpolation + all 6 modifiers
    Json wt = makeWaveSourceWt("ModifiedWT", makeSineFrame(), makeSawFrame(), 3);
    auto& comps = wt.object["groups"].array[0].object["components"].array;

    auto addMod = [&](const std::string& type, const std::vector<std::pair<std::string, double>>& kv) {
      Json m = Json::makeObject();
      m.object["type"] = Json::makeString(type);
      Json kfs = Json::makeArray();
      Json kf = Json::makeObject();
      kf.object["position"] = Json::makeNumber(0);
      for (const auto& [k, v] : kv) kf.object[k] = Json::makeNumber(v);
      kfs.array.push_back(std::move(kf));
      m.object["keyframes"] = std::move(kfs);
      comps.push_back(std::move(m));
    };
    addMod("Phase Shift", {{"phase", 0.7}});
    addMod("Wave Window", {{"left_position", 0.05}, {"right_position", 0.95}});
    addMod("Frequency Filter", {{"cutoff", 6.0}, {"shape", 0.5}});
    addMod("Slew Limiter", {{"up_run_rise", 0.05}, {"down_run_rise", 0.05}});
    addMod("Wave Folder", {{"fold_boost", 2.0}});
    addMod("Wave Warp", {{"horizontal_power", 1.5}, {"vertical_power", 0.5}});

    std::vector<std::vector<float>> frames;
    std::string wtName;
    expect(pl::vital::compileWavetable(wt, frames, wtName), "compileWavetable with 6 modifiers succeeds");
    expect(frames.size() >= 2 && frames[0].size() == 2048, "compiled wavetable has 2048-sample frames");
    bool finiteOk = true;
    float maxAbs = 0.f;
    for (const auto& fr : frames)
      for (float v : fr) {
        if (!std::isfinite(v)) finiteOk = false;
        maxAbs = std::max(maxAbs, std::fabs(v));
      }
    expect(finiteOk && maxAbs > 0.1f && maxAbs <= 1.05f, "compiled modified wavetable is finite & normalized");

    // Line Source + Audio File Source + Shepard Tone Source
    auto testSource = [&](Json srcComp, const char* label) {
      Json w = Json::makeObject();
      w.object["name"] = Json::makeString(label);
      w.object["full_normalize"] = jsonBool(true);
      Json gs = Json::makeArray(), g = Json::makeObject(), cs = Json::makeArray();
      cs.array.push_back(std::move(srcComp));
      g.object["components"] = std::move(cs);
      gs.array.push_back(std::move(g));
      w.object["groups"] = std::move(gs);
      std::vector<std::vector<float>> frs;
      std::string nm;
      const bool ok = pl::vital::compileWavetable(w, frs, nm);
      float pk = 0.f;
      for (const auto& fr : frs)
        for (float v : fr) pk = std::max(pk, std::fabs(v));
      expect(ok && !frs.empty() && pk > 0.1f, label);
    };
    {
      Json ls = Json::makeObject();
      ls.object["type"] = Json::makeString("Line Source");
      Json kfs = Json::makeArray(), kf = Json::makeObject();
      kf.object["position"] = Json::makeNumber(0);
      kf.object["num_points"] = Json::makeNumber(3);
      Json pts = Json::makeArray(), pwr = Json::makeArray();
      for (double v : {0.0, 1.0, 0.5, 0.0, 1.0, 1.0}) pts.array.push_back(Json::makeNumber(v));
      for (double v : {0.0, 0.0, 0.0}) pwr.array.push_back(Json::makeNumber(v));
      kf.object["points"] = std::move(pts);
      kf.object["powers"] = std::move(pwr);
      kfs.array.push_back(std::move(kf));
      ls.object["keyframes"] = std::move(kfs);
      testSource(std::move(ls), "Line Source wavetable compiles");
    }
    {
      Json af = Json::makeObject();
      af.object["type"] = Json::makeString("Audio File Source");
      std::vector<float> audio(4096);
      for (size_t i = 0; i < audio.size(); ++i) audio[i] = std::sin(2.0 * kPi * static_cast<double>(i) / 512.0);
      af.object["audio_file"] = Json::makeString(pcm16Base64(audio));
      af.object["window_size"] = Json::makeNumber(512);
      Json kfs = Json::makeArray(), kf = Json::makeObject();
      kf.object["position"] = Json::makeNumber(0);
      kf.object["start_position"] = Json::makeNumber(0);
      kfs.array.push_back(std::move(kf));
      af.object["keyframes"] = std::move(kfs);
      testSource(std::move(af), "Audio File Source wavetable compiles");
    }
    {
      Json sh = Json::makeObject();
      sh.object["type"] = Json::makeString("Shepard Tone Source");
      testSource(std::move(sh), "Shepard Tone Source wavetable compiles");
    }
  }

  // ------------------------------------------------------------------ 3. Full schema import & Model::vital JSON round-trip
  {
    using gl::Json;
    Json j = makeBaseVitalPreset("TrackC", "Bass");
    auto& s = j.object["settings"].object;
    // Enable all 3 oscs with rich settings
    s["osc_1_unison_voices"] = Json::makeNumber(7.0);
    s["osc_1_unison_detune"] = Json::makeNumber(3.5);
    s["osc_1_unison_blend"] = Json::makeNumber(0.75);
    s["osc_1_stereo_spread"] = Json::makeNumber(0.8);
    s["osc_1_detune_power"] = Json::makeNumber(2.0);
    s["osc_1_stack_style"] = Json::makeNumber(6.0);  // Major Chord
    s["osc_1_spectral_morph_type"] = Json::makeNumber(3.0);
    s["osc_1_spectral_morph_amount"] = Json::makeNumber(0.65);
    s["osc_1_distortion_type"] = Json::makeNumber(2.0);  // Formant
    s["osc_1_distortion_amount"] = Json::makeNumber(0.6);
    s["osc_1_destination"] = Json::makeNumber(2.0);  // Dual full send
    s["osc_2_on"] = Json::makeNumber(1.0);
    s["osc_2_transpose"] = Json::makeNumber(-12.0);
    s["osc_2_destination"] = Json::makeNumber(0.0);
    s["osc_3_on"] = Json::makeNumber(1.0);
    s["osc_3_transpose"] = Json::makeNumber(7.0);
    s["osc_3_destination"] = Json::makeNumber(1.0);

    // Embedded sample WAV
    std::vector<float> smp(2048);
    for (size_t i = 0; i < smp.size(); ++i) smp[i] = 0.6f * std::sin(2.0 * kPi * static_cast<double>(i) * 440.0 / 44100.0);
    Json smpObj = Json::makeObject();
    smpObj.object["name"] = Json::makeString("ToneSample");
    smpObj.object["sample_rate"] = Json::makeNumber(44100);
    smpObj.object["samples"] = Json::makeString(makeWavBase64(smp, 44100));
    s["sample"] = std::move(smpObj);
    s["sample_on"] = Json::makeNumber(1.0);
    s["sample_level"] = Json::makeNumber(0.5);
    s["sample_loop"] = Json::makeNumber(1.0);
    s["sample_bounce"] = Json::makeNumber(1.0);
    s["sample_keytrack"] = Json::makeNumber(1.0);

    // Filters 1 & 2
    s["filter_1_on"] = Json::makeNumber(1.0);
    s["filter_1_model"] = Json::makeNumber(5.0);  // Formant 2D
    s["filter_1_formant_x"] = Json::makeNumber(0.35);
    s["filter_1_formant_y"] = Json::makeNumber(0.75);
    s["filter_1_keytrack"] = Json::makeNumber(0.5);
    s["filter_2_on"] = Json::makeNumber(1.0);
    s["filter_2_model"] = Json::makeNumber(6.0);  // Comb +/-
    s["filter_2_blend"] = Json::makeNumber(1.8);
    s["filter_2_filter_input"] = Json::makeNumber(1.0);  // Serial F1 -> F2

    // Env 1..6 + Random 1..4
    s["env_1_delay"] = Json::makeNumber(0.02);
    s["env_1_attack_power"] = Json::makeNumber(-3.0);
    s["env_5_attack"] = Json::makeNumber(0.05);
    s["env_5_decay"] = Json::makeNumber(0.3);
    s["env_5_sustain"] = Json::makeNumber(0.5);
    s["env_5_release"] = Json::makeNumber(0.2);
    s["random_1_style"] = Json::makeNumber(0.0);  // Perlin
    s["random_1_stereo"] = Json::makeNumber(1.0);
    s["random_2_style"] = Json::makeNumber(3.0);  // Lorenz

    // Modulations (incl. power, stereo, bipolar, random_1, env_5, stereo source, note_in_octave, bypassed)
    auto addModSlot = [&](int idx, const std::string& src, const std::string& dst, double amt, bool bi, bool st, double pwr, bool byp = false) {
      Json m = Json::makeObject();
      m.object["source"] = Json::makeString(src);
      m.object["destination"] = Json::makeString(dst);
      s["modulations"].array.push_back(std::move(m));
      const std::string p = "modulation_" + std::to_string(idx);
      s[p + "_amount"] = Json::makeNumber(amt);
      s[p + "_bipolar"] = Json::makeNumber(bi ? 1.0 : 0.0);
      s[p + "_stereo"] = Json::makeNumber(st ? 1.0 : 0.0);
      s[p + "_power"] = Json::makeNumber(pwr);
      s[p + "_bypass"] = Json::makeNumber(byp ? 1.0 : 0.0);
    };
    addModSlot(1, "lfo_1", "filter_1_cutoff", 0.5, true, true, 2.0);
    addModSlot(2, "env_5", "filter_1_formant_x", 0.4, false, false, -1.5);
    addModSlot(3, "random_1", "osc_1_pan", 0.6, true, false, 0.0);
    addModSlot(4, "stereo", "filter_2_cutoff", 0.25, false, false, 0.0);
    addModSlot(5, "note_in_octave", "osc_2_tune", 0.3, false, false, 0.0);
    addModSlot(6, "macro_control_1", "distortion_drive", 0.5, false, false, 0.0);
    addModSlot(7, "lfo_1", "osc_1_level", 0.5, false, false, 0.0, true);  // bypassed

    // All 9 FX enabled + custom Lehmer chain order
    s["effect_chain_order"] = Json::makeNumber(322560.0);  // Reverb first
    s["chorus_on"] = Json::makeNumber(1.0);
    s["chorus_voices"] = Json::makeNumber(3.0);  // 12 voices
    s["chorus_feedback"] = Json::makeNumber(-0.4);
    s["compressor_on"] = Json::makeNumber(1.0);
    s["compressor_enabled_bands"] = Json::makeNumber(0.0);
    s["compressor_mix"] = Json::makeNumber(0.8);
    s["delay_on"] = Json::makeNumber(1.0);
    s["delay_style"] = Json::makeNumber(3.0);  // Mid Ping-Pong
    s["delay_feedback"] = Json::makeNumber(-0.35);
    s["distortion_on"] = Json::makeNumber(1.0);
    s["distortion_type"] = Json::makeNumber(4.0);  // Bit Crush
    s["distortion_drive"] = Json::makeNumber(12.0);
    s["eq_on"] = Json::makeNumber(1.0);
    s["eq_band_gain"] = Json::makeNumber(4.5);
    s["filter_fx_on"] = Json::makeNumber(1.0);
    s["filter_fx_model"] = Json::makeNumber(6.0);
    s["flanger_on"] = Json::makeNumber(1.0);
    s["flanger_feedback"] = Json::makeNumber(-0.5);
    s["phaser_on"] = Json::makeNumber(1.0);
    s["reverb_on"] = Json::makeNumber(1.0);

    gl::PluginState st;
    pl::ImportReport rep;
    expect(importFromJson(j, st, rep), "full Vital preset imports cleanly");
    expect(rep.ok && rep.format == "Vital preset", "ImportReport marks Vital preset");
    expect(static_cast<int>(st.params.size()) == pl::kParamCount, "imported state matches kParamCount");
    expect(pl::warpCount() == 104, "warpCount invariant preserved (104)");

    // Round-trip Model::vital serialization
    pl::Model m1, m2;
    expect(pl::modelFromData(st.data, m1), "modelFromData succeeds on Vital state");
    expect(m1.vital.active, "Model::vital.active is true");
    expect(m1.vital.osc[0].stackStyle == 6 && m1.vital.osc[0].dualFullSend, "osc 1 stackStyle & dualFullSend parsed");
    expect(m1.vital.filt[0].model == 5 && std::fabs(m1.vital.filt[0].formantX - 0.35f) < 1e-3f, "filter 1 Formant 2D parsed");
    expect(m1.vital.filt[1].model == 6 && std::fabs(m1.vital.filt[1].blend - 1.8f) < 1e-3f, "filter 2 Comb blend parsed");
    expect(m1.vital.sampleBounce, "sample_bounce parsed");
    expect(m1.vital.comp.active && m1.vital.eq.active && m1.vital.dist.active && m1.vital.dist.type == 4, "FX extensions parsed");
    expect(m1.vital.delay.active && m1.vital.delay.style == 3 && m1.vital.delay.feedback < 0.f, "delay MidPingPong + neg FB parsed");
    expect(m1.fx.size() == 9 && st.params[static_cast<size_t>(pl::fxP(m1.fx[0].slot, pl::X_Type))] == static_cast<float>(pl::FxReverb),
           "Lehmer effect_chain_order puts Reverb first in FX rack");
    const std::string reJson = pl::modelToData(m1);
    expect(pl::modelFromData(reJson, m2), "modelFromData round-trip succeeds");
    expect(m2.vital.active && m2.vital.filt[0].model == 5 && m2.vital.dist.type == 4 && m2.vital.sampleBounce,
           "Model::vital survives JSON round-trip");

    // Full complex patch renders finite non-silent stereo audio with ZERO audio-thread allocations
    const auto r = renderVitalState(st, 48, 0.9f, 8000, 4000, 48000.0, true);
    expect(r.allFinite && r.peak > 0.01f, "full 3-osc + 2-filter + 9-FX Vital patch renders finite non-silent audio");
    expect(r.allocs == 0, "zero audio-thread allocations during full Vital patch render");
  }

  // ------------------------------------------------------------------ 4. Acoustic DSP verification probes
  // 4a. Pitch accuracy (A4 = 440 Hz, C4 = 261.63 Hz)
  {
    gl::Json j = makeBaseVitalPreset();
    gl::PluginState st;
    pl::ImportReport rep;
    expect(importFromJson(j, st, rep), "pure sine Vital preset imports");
    const auto rA4 = renderVitalState(st, 69, 0.9f, 16000, 1000, 48000.0);
    const double hzA4 = measureZeroCrossHz(rA4.L, 2000, 12000, 48000.0);
    const double centsA4 = 1200.0 * std::log2(std::max(1.0, hzA4) / 440.0);
    std::printf("[K-427 PROBE] Pitch A4: %.2f Hz (%.2f cents)\n", hzA4, centsA4);
    expect(rA4.allFinite && std::fabs(centsA4) < 3.0, "A4 pitch accurate within +-3 cents");

    const auto rC4 = renderVitalState(st, 60, 0.9f, 16000, 1000, 48000.0);
    const double hzC4 = measureZeroCrossHz(rC4.L, 2000, 12000, 48000.0);
    const double centsC4 = 1200.0 * std::log2(std::max(1.0, hzC4) / 261.625565);
    std::printf("[K-427 PROBE] Pitch C4: %.2f Hz (%.2f cents)\n", hzC4, centsC4);
    expect(rC4.allFinite && std::fabs(centsC4) < 3.0, "C4 pitch accurate within +-3 cents");
  }

  // 4b. Filter brightness sweep + all 8 Vital filter models (incl. 2D Formant & Comb +/- blend)
  {
    auto renderFilt = [&](int model, int style, double cutMidi, double res, double blend, double fx = 0.5, double fy = 0.5) {
      gl::Json j = makeBaseVitalPreset();
      auto& s = j.object["settings"].object;
      s["osc_1_wave_frame"] = Json::makeNumber(255.0);  // Saw wave
      s["osc_1_destination"] = Json::makeNumber(0.0);   // Filter 1
      s["filter_1_on"] = Json::makeNumber(1.0);
      s["filter_1_model"] = Json::makeNumber(model);
      s["filter_1_style"] = Json::makeNumber(style);
      s["filter_1_cutoff"] = Json::makeNumber(cutMidi);
      s["filter_1_resonance"] = Json::makeNumber(res);
      s["filter_1_blend"] = Json::makeNumber(blend);
      s["filter_1_formant_x"] = Json::makeNumber(fx);
      s["filter_1_formant_y"] = Json::makeNumber(fy);
      s["filter_1_mix"] = Json::makeNumber(1.0);
      gl::PluginState st;
      pl::ImportReport rep;
      importFromJson(j, st, rep);
      return renderVitalState(st, 48, 0.9f, 10000, 1000, 48000.0);
    };
    const auto rLo = renderFilt(0, 0, 48.0, 0.2, 0.0);
    const auto rHi = renderFilt(0, 0, 108.0, 0.2, 0.0);
    const double cLo = spectralCentroidHz(rLo.L, 4096, 4096, 48000.0);
    const double cHi = spectralCentroidHz(rHi.L, 4096, 4096, 48000.0);
    std::printf("[K-427 PROBE] Filter Analog LP Centroid: cut48=%.1f Hz, cut108=%.1f Hz\n", cLo, cHi);
    expect(rLo.allFinite && rHi.allFinite && cHi > cLo * 2.5, "Filter cutoff sweep increases spectral brightness");

    // All 8 filter models produce finite non-silent output
    for (int m = 0; m < 8; ++m) {
      const auto rm = renderFilt(m, 0, 72.0, 0.55, 0.4, 0.2, 0.8);
      expect(rm.allFinite && rm.peak > 0.005f, "Vital filter model finite & non-silent");
    }
    // 2D Formant (A vs I) shifts spectral centroid
    const auto rFormA = renderFilt(5, 0, 60.0, 0.5, 0.0, 0.0, 0.0);
    const auto rFormI = renderFilt(5, 0, 60.0, 0.5, 0.0, 0.0, 1.0);
    const double cfA = spectralCentroidHz(rFormA.L, 4096, 4096, 48000.0);
    const double cfI = spectralCentroidHz(rFormI.L, 4096, 4096, 48000.0);
    std::printf("[K-427 PROBE] Formant 2D Centroid: A(0,0)=%.1f Hz, I(0,1)=%.1f Hz\n", cfA, cfI);
    expect(std::fabs(cfA - cfI) > 100.0, "2D Formant (X,Y) shifts formant spectrum");

    // Comb + vs Comb - blend morph flips odd/even comb peaks (measure spectral L2 diff)
    const auto rCombP = renderFilt(6, 0, 64.0, 0.75, 0.0);
    const auto rCombN = renderFilt(6, 0, 64.0, 0.75, 2.0);
    double combDiff = 0.0, combNorm = 0.0;
    {
      constexpr int N = 4096;
      pl::Fft fft;
      fft.init(N);
      std::vector<pl::cpx> a(N), b(N);
      for (int i = 0; i < N; ++i) {
        const float w = 0.5f - 0.5f * std::cos(static_cast<float>(2.0 * kPi * i / N));
        a[static_cast<size_t>(i)] = pl::cpx(rCombP.L[static_cast<size_t>(4096 + i)] * w, 0.f);
        b[static_cast<size_t>(i)] = pl::cpx(rCombN.L[static_cast<size_t>(4096 + i)] * w, 0.f);
      }
      fft.forward(a.data());
      fft.forward(b.data());
      for (int k = 1; k < N / 2; ++k) {
        const double ma = std::abs(a[static_cast<size_t>(k)]), mb = std::abs(b[static_cast<size_t>(k)]);
        combDiff += (ma - mb) * (ma - mb);
        combNorm += ma * ma + mb * mb;
      }
    }
    const double combRelDiff = std::sqrt(combDiff / std::max(1e-12, combNorm));
    std::printf("[K-427 PROBE] Comb +/- Blend Spectral Diff: %.4f\n", combRelDiff);
    expect(combRelDiff > 0.20, "Comb +/- blend morph alters harmonic comb response");
  }

  // 4c. Envelope delay + attack/release power curve
  {
    gl::Json j = makeBaseVitalPreset();
    auto& s = j.object["settings"].object;
    // Vital stores envelope times as seconds^(1/4)
    s["env_1_delay"] = gl::Json::makeNumber(std::pow(0.05, 0.25));   // 50 ms = 2400 samples @ 48k
    s["env_1_attack"] = gl::Json::makeNumber(std::pow(0.10, 0.25));  // 100 ms = 4800 samples
    s["env_1_sustain"] = gl::Json::makeNumber(1.0);
    s["env_1_release"] = gl::Json::makeNumber(std::pow(0.10, 0.25));
    gl::PluginState st;
    pl::ImportReport rep;
    importFromJson(j, st, rep);
    const auto r = renderVitalState(st, 69, 0.9f, 12000, 8000, 48000.0);
    const double rmsDelay = windowRms(r.L, 0, 1800);
    const double rmsMidAtk = windowRms(r.L, 4200, 1000);
    const double rmsSus = windowRms(r.L, 9000, 2000);
    const double rmsLateRel = windowRms(r.L, 17500, 2000);
    std::printf("[K-427 PROBE] Env Delay/Atk/Sus/Rel RMS: delay=%.5f midAtk=%.4f sus=%.4f lateRel=%.5f\n",
                rmsDelay, rmsMidAtk, rmsSus, rmsLateRel);
    expect(r.allFinite && rmsDelay < 1e-4, "Envelope delay stage stays silent before attack");
    expect(rmsMidAtk > 0.02 && rmsSus > rmsMidAtk * 1.2, "Envelope rises through attack to sustain");
    expect(rmsLateRel < rmsSus * 0.05, "Envelope releases cleanly to silence");
  }

  // 4d. LFO movement & Stereo modulation width
  {
    gl::Json j = makeBaseVitalPreset();
    auto& s = j.object["settings"].object;
    s["osc_1_wave_frame"] = gl::Json::makeNumber(255.0);
    s["osc_1_destination"] = gl::Json::makeNumber(0.0);
    s["filter_1_on"] = gl::Json::makeNumber(1.0);
    s["filter_1_cutoff"] = gl::Json::makeNumber(68.0);
    s["filter_1_resonance"] = Json::makeNumber(0.4);
    s["lfo_1_sync"] = gl::Json::makeNumber(0.0);
    s["lfo_1_frequency"] = gl::Json::makeNumber(2.0);  // 4 Hz
    s["lfo_1_stereo"] = gl::Json::makeNumber(0.5);     // 180 deg L/R offset
    gl::Json m = gl::Json::makeObject();
    m.object["source"] = gl::Json::makeString("lfo_1");
    m.object["destination"] = gl::Json::makeString("filter_1_cutoff");
    s["modulations"].array.push_back(std::move(m));
    s["modulation_1_amount"] = gl::Json::makeNumber(0.75);
    s["modulation_1_bipolar"] = gl::Json::makeNumber(1.0);
    s["modulation_1_stereo"] = gl::Json::makeNumber(1.0);

    gl::PluginState st;
    pl::ImportReport rep;
    importFromJson(j, st, rep);
    const auto r = renderVitalState(st, 48, 0.9f, 16000, 1000, 48000.0);
    double diffSq = 0.0, sumSq = 0.0;
    for (int i = 2000; i < 14000; ++i) {
      const double d = static_cast<double>(r.L[static_cast<size_t>(i)] - r.R[static_cast<size_t>(i)]);
      const double u = static_cast<double>(r.L[static_cast<size_t>(i)] + r.R[static_cast<size_t>(i)]);
      diffSq += d * d;
      sumSq += u * u;
    }
    const double stereoRatio = std::sqrt(diffSq / std::max(1e-12, sumSq));
    std::printf("[K-427 PROBE] Stereo LFO Modulation L-R/L+R ratio: %.4f\n", stereoRatio);
    expect(r.allFinite && stereoRatio > 0.05, "Stereo LFO modulation produces audible L/R stereo width");
  }

  // 4e. Real-time wavetable spectral & phase morph + OTT Compressor + BitCrush + Delay wet/dry
  {
    // Spectral morph changes waveform vs off
    auto renderMorph = [&](int specType, int distType) {
      gl::Json j = makeBaseVitalPreset();
      auto& s = j.object["settings"].object;
      s["osc_1_wave_frame"] = gl::Json::makeNumber(255.0);
      s["osc_1_spectral_morph_type"] = gl::Json::makeNumber(specType);
      s["osc_1_spectral_morph_amount"] = gl::Json::makeNumber(0.8);
      s["osc_1_distortion_type"] = gl::Json::makeNumber(distType);
      s["osc_1_distortion_amount"] = gl::Json::makeNumber(0.8);
      gl::PluginState st;
      pl::ImportReport rep;
      importFromJson(j, st, rep);
      return renderVitalState(st, 57, 0.9f, 8000, 500, 48000.0);
    };
    const auto rBase = renderMorph(0, 0);
    const auto rSpec = renderMorph(3, 0);  // Harmonic Stretch
    const auto rForm = renderMorph(0, 2);  // Formant phase distortion
    const double cBase = spectralCentroidHz(rBase.L, 2048, 4096, 48000.0);
    const double cSpec = spectralCentroidHz(rSpec.L, 2048, 4096, 48000.0);
    const double cForm = spectralCentroidHz(rForm.L, 2048, 4096, 48000.0);
    std::printf("[K-427 PROBE] WT Morph Centroids: base=%.1f Hz, HarmStretch=%.1f Hz, FormantDist=%.1f Hz\n", cBase, cSpec, cForm);
    expect(rSpec.allFinite && std::fabs(cSpec - cBase) > 80.0, "Real-time Vital spectral morph alters harmonic spectrum");
    expect(rForm.allFinite && std::fabs(cForm - cBase) > 80.0, "Real-time Vital Formant phase distortion alters spectrum");

    // BitCrush Distortion wet=0 vs wet=1 on pure sine
    auto renderDist = [&](double mix) {
      gl::Json j = makeBaseVitalPreset();
      auto& s = j.object["settings"].object;
      s["distortion_on"] = gl::Json::makeNumber(1.0);
      s["distortion_type"] = gl::Json::makeNumber(4.0);  // Bit Crush
      s["distortion_drive"] = gl::Json::makeNumber(22.0);
      s["distortion_mix"] = gl::Json::makeNumber(mix);
      gl::PluginState st;
      pl::ImportReport rep;
      importFromJson(j, st, rep);
      return renderVitalState(st, 69, 0.9f, 8000, 500, 48000.0);
    };
    const auto rDry = renderDist(0.0);
    const auto rWet = renderDist(1.0);
    const double cDry = spectralCentroidHz(rDry.L, 2048, 4096, 48000.0);
    const double cWet = spectralCentroidHz(rWet.L, 2048, 4096, 48000.0);
    std::printf("[K-427 PROBE] BitCrush Centroid: dry=%.1f Hz, wet=%.1f Hz\n", cDry, cWet);
    expect(rWet.allFinite && cWet > cDry * 1.5, "BitCrush distortion adds high-frequency grit over dry sine");

    // 3-Band OTT Compressor: compresses loud signal & boosts quiet signal
    auto renderOtt = [&](double level, double mix) {
      gl::Json j = makeBaseVitalPreset();
      auto& s = j.object["settings"].object;
      s["osc_1_wave_frame"] = gl::Json::makeNumber(255.0);
      s["osc_1_level"] = gl::Json::makeNumber(level);
      s["compressor_on"] = gl::Json::makeNumber(1.0);
      s["compressor_enabled_bands"] = gl::Json::makeNumber(0.0);
      s["compressor_band_upper_threshold"] = gl::Json::makeNumber(-30.0);
      s["compressor_band_lower_threshold"] = gl::Json::makeNumber(-35.0);
      s["compressor_band_upper_ratio"] = gl::Json::makeNumber(0.9);
      s["compressor_band_lower_ratio"] = gl::Json::makeNumber(0.85);
      s["compressor_low_upper_threshold"] = gl::Json::makeNumber(-30.0);
      s["compressor_low_lower_threshold"] = gl::Json::makeNumber(-35.0);
      s["compressor_low_upper_ratio"] = gl::Json::makeNumber(0.9);
      s["compressor_low_lower_ratio"] = gl::Json::makeNumber(0.85);
      s["compressor_high_upper_threshold"] = gl::Json::makeNumber(-30.0);
      s["compressor_high_lower_threshold"] = gl::Json::makeNumber(-35.0);
      s["compressor_high_upper_ratio"] = gl::Json::makeNumber(0.9);
      s["compressor_high_lower_ratio"] = gl::Json::makeNumber(0.85);
      s["compressor_mix"] = gl::Json::makeNumber(mix);
      // neutral band gains (Vital's defaults add 16 / 12 / 16 dB of make-up gain)
      s["compressor_low_gain"] = gl::Json::makeNumber(0.0);
      s["compressor_band_gain"] = gl::Json::makeNumber(0.0);
      s["compressor_high_gain"] = gl::Json::makeNumber(0.0);
      gl::PluginState st;
      pl::ImportReport rep;
      importFromJson(j, st, rep);
      return renderVitalState(st, 57, 0.9f, 10000, 500, 48000.0);
    };
    const auto rQuietDry = renderOtt(0.012, 0.0);
    const auto rQuietOtt = renderOtt(0.012, 1.0);
    const auto rLoudDry = renderOtt(0.95, 0.0);
    const auto rLoudOtt = renderOtt(0.95, 1.0);
    std::printf("[K-427 PROBE] OTT RMS: quiet(dry=%.5f, ott=%.5f), loud(dry=%.4f, ott=%.4f)\n",
                rQuietDry.rmsL, rQuietOtt.rmsL, rLoudDry.rmsL, rLoudOtt.rmsL);
    expect(rQuietOtt.allFinite && rQuietOtt.rmsL > rQuietDry.rmsL * 1.5, "3-Band OTT boosts quiet signal upward");
    expect(rLoudOtt.allFinite && rLoudOtt.rmsL < rLoudDry.rmsL * 0.8, "3-Band OTT compresses loud signal downward");

    // Delay wet/dry produces tail echo after note release
    auto renderDly = [&](double mix) {
      gl::Json j = makeBaseVitalPreset();
      auto& s = j.object["settings"].object;
      s["env_1_release"] = gl::Json::makeNumber(0.01);
      s["delay_on"] = gl::Json::makeNumber(1.0);
      s["delay_sync"] = gl::Json::makeNumber(0.0);
      s["delay_frequency"] = gl::Json::makeNumber(3.0);  // 2^3 = 8 Hz -> 0.125 s = 6000 samples
      s["delay_style"] = gl::Json::makeNumber(3.0);       // Mid Ping-Pong
      s["delay_feedback"] = gl::Json::makeNumber(0.5);
      s["delay_dry_wet"] = gl::Json::makeNumber(mix);
      gl::PluginState st;
      pl::ImportReport rep;
      importFromJson(j, st, rep);
      return renderVitalState(st, 69, 0.9f, 2000, 14000, 48000.0);
    };
    const auto rDlyDry = renderDly(0.0);
    const auto rDlyWet = renderDly(0.7);
    const double tailDry = windowRms(rDlyDry.L, 6000, 8000);
    const double tailWet = windowRms(rDlyWet.L, 6000, 8000);
    std::printf("[K-427 PROBE] Delay Tail RMS: dry=%.6f, wet=%.4f\n", tailDry, tailWet);
    expect(rDlyWet.allFinite && tailWet > tailDry + 0.01, "Vital Delay wet=0.7 produces audible echo tail");
  }

  // ------------------------------------------------------------------ 5. .vitalbank ZIP, Folder Discovery, Drag-Drop & Fuzz Safety
  {
    const fs::path tmpRoot = fs::temp_directory_path() / "gl_k427_vital_test";
    std::error_code ec;
    fs::remove_all(tmpRoot, ec);
    const fs::path vitalDir = tmpRoot / "Vital";
    const fs::path factoryDir = vitalDir / "Factory" / "Presets" / "Leads";
    const fs::path userDir = vitalDir / "User" / "Presets" / "Bass";
    const fs::path tablesDir = vitalDir / "Factory" / "Wavetables";
    fs::create_directories(factoryDir, ec);
    fs::create_directories(userDir, ec);
    fs::create_directories(tablesDir, ec);

    // Write standalone .vital presets
    {
      std::ofstream f(factoryDir / "Neon Lead.vital", std::ios::binary);
      f << gl::jsonCompact(makeBaseVitalPreset("ArtistA", "Lead"));
    }
    {
      std::ofstream f(userDir / "Deep Sub.vital", std::ios::binary);
      f << gl::jsonCompact(makeBaseVitalPreset("ArtistB", "Bass"));
    }
    // Write standalone .vitaltable
    const fs::path wtPath = tablesDir / "SyntheticWave.vitaltable";
    {
      std::ofstream f(wtPath, std::ios::binary);
      f << gl::jsonCompact(makeWaveSourceWt("SyntheticWave", makeSineFrame(), makeSawFrame(), 1));
    }
    expect(pl::tableFileReadable(wtPath.u8string()), ".vitaltable passes tableFileReadable()");
    auto loadedWt = pl::loadTableFile(wtPath.u8string());
    expect(loadedWt != nullptr && loadedWt->frames >= 2, "loadTableFile() loads .vitaltable directly");

    // Create a .vitalbank ZIP archive (plus a path-traversal entry to verify security)
    const fs::path bankPath = vitalDir / "CustomPack.vitalbank";
    {
      gl::ZipWriter zw;
      expect(zw.open(bankPath.u8string()), "ZipWriter opens synthetic .vitalbank");
      const std::string p1 = gl::jsonCompact(makeBaseVitalPreset("BankMaker", "Pad"));
      const std::string p2 = gl::jsonCompact(makeBaseVitalPreset("BankMaker", "Keys"));
      const std::string p3 = gl::jsonCompact(makeBaseVitalPreset("BankMaker", "Bass"));
      auto toBytes = [](const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); };
      zw.add("CustomPack/Presets/Pads/Cloud Pad.vital", toBytes(p1));
      zw.add("CustomPack/Presets/Keys/Glass Keys.vital", toBytes(p2));
      zw.add("CustomPack/Presets/Bass/Growl.vital", toBytes(p3));
      zw.add("../../evil.vital", toBytes(p1));
      expect(zw.close(), "ZipWriter closes synthetic .vitalbank");
    }

    // Snapshot original .vitalbank bytes to verify ZERO mutation
    std::vector<uint8_t> bankBefore;
    {
      std::ifstream in(bankPath, std::ios::binary);
      bankBefore.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    const auto entries = pl::listVitalBankPresets(bankPath.u8string());
    expect(entries.size() == 3, ".vitalbank lists 3 safe .vital presets and rejects path traversal");

    // Scan Vital root & verify folder tree + non-mutating bank indexing
    const auto presets = pl::scanLibrary({vitalDir.u8string()});
    expect(presets.size() == 5, "scanLibrary discovers 2 .vital files + 3 .vitalbank entries");
    int countVital = 0, countBank = 0;
    for (const auto& p : presets) {
      if (p.format == pl::PresetFormat::Vital) ++countVital;
      if (p.format == pl::PresetFormat::VitalBankEntry) ++countBank;
    }
    expect(countVital == 2 && countBank == 3, "scanLibrary classifies Vital vs VitalBankEntry formats");

    // Open a preset directly from .vitalbank without mutating the bank
    gl::PluginState bankSt;
    pl::ImportReport bankRep;
    expect(pl::openPresetBankEntry(bankPath.u8string(), entries[0], bankSt, bankRep),
           "openPresetBankEntry opens preset directly from .vitalbank");
    std::vector<uint8_t> bankAfter;
    {
      std::ifstream in(bankPath, std::ios::binary);
      bankAfter.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    expect(bankBefore == bankAfter, ".vitalbank archive is byte-for-byte unmutated after scan & open");

    // K-808: a damaged bank whose directory claims an enormous preset is refused with a message (it threw, uncaught).
    {
      const std::string damaged = (tmpRoot / "Damaged.vitalbank").u8string(), name = "Bank/Pad.vital";
      gl::ZipWriter zw;
      expect(zw.open(damaged) && zw.add(name, {'{', '}'}) && zw.close(), "K-808: the bank is written");
      std::ifstream in(fs::u8path(damaged), std::ios::binary);
      std::string z((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      in.close();
      const size_t dir = z.find("PK\x01\x02"), end = z.find("PK\x05\x06");
      const bool found = dir != std::string::npos && end != std::string::npos;
      expect(found, "K-808: the bank's directory is found");
      if (found) {
        std::string rec = z.substr(dir, end - dir), tail = z.substr(end), extra(20, '\0');
        const auto put = [](std::string& s, size_t at, uint64_t v, int n) {
          for (int i = 0; i < n; ++i) s[at + static_cast<size_t>(i)] = static_cast<char>((v >> (8 * i)) & 0xFF);
        };
        put(extra, 0, 1, 2), put(extra, 2, 16, 2), put(extra, 4, uint64_t{1} << 62, 8), put(extra, 12, (uint64_t{1} << 62) / 1032, 8);
        put(rec, 20, 0xFFFFFFFFu, 4), put(rec, 24, 0xFFFFFFFFu, 4), put(rec, 30, extra.size(), 2);
        rec.insert(46 + name.size(), extra);
        put(tail, 12, rec.size(), 4);
        std::ofstream(fs::u8path(damaged), std::ios::binary) << z.substr(0, dir) << rec << tail;
        gl::PluginState st;
        pl::ImportReport rep;
        bool opened = true;
        std::string thrown;
        try {
          opened = pl::openPresetFile(damaged, st, rep, {});
        } catch (const std::exception& x) {
          thrown = x.what();
        }
        expect(!opened && !rep.error.empty() && thrown.empty(), ("K-808: the damaged bank is refused with a message (" + rep.error + thrown + ")").c_str());
      }
    }

    // A preset in a bank has the limit of a preset file (128 MB).
    {
      const std::string large = (tmpRoot / "Large.vitalbank").u8string();
      gl::ZipWriter zw;
      expect(zw.open(large) && zw.add("Bank/Pad.vital", std::vector<uint8_t>((size_t{128} << 20) + 1, ' ')) && zw.close(), "too large: the bank is written");
      gl::PluginState st;
      pl::ImportReport rep;
      const bool opened = pl::openPresetFile(large, st, rep, {});
      expect(!opened && rep.error.find("too large") != std::string::npos, ("too large: a preset over 128 MB in a bank is refused (" + rep.error + ")").c_str());
      fs::remove(fs::u8path(large));
    }

    // Verify libraryFolderTree + libraryPresetsIn + browserFilter
    pl::LibrarySnapshot snap;
    snap.roots = {vitalDir.u8string()};
    snap.presets = presets;
    const auto tree = pl::libraryFolderTree(snap);
    expect(tree.size() >= 4, "libraryFolderTree builds Vital bank & subfolder tree");
    const auto allInVital = pl::libraryPresetsIn(snap, "serum:" + vitalDir.u8string());
    expect(allInVital.size() == 5, "libraryPresetsIn returns all 5 Vital presets under root");

    // Verify GL_PLASMA_VITAL_ROOTS environment override discovery
    setenv("GL_PLASMA_VITAL_ROOTS", vitalDir.u8string().c_str(), 1);
    const auto envRoots = pl::defaultVitalRoots();
    expect(envRoots.size() == 1 && envRoots[0] == vitalDir.u8string(), "GL_PLASMA_VITAL_ROOTS override discovered");

    // Verify zero crash when Vital is NOT installed (missing path)
    setenv("GL_PLASMA_VITAL_ROOTS", (tmpRoot / "nonexistent_vital_folder").u8string().c_str(), 1);
    const auto emptyRoots = pl::defaultVitalRoots();
    expect(emptyRoots.empty(), "missing Vital folder returns empty roots cleanly without crash");
    unsetenv("GL_PLASMA_VITAL_ROOTS");

    // Verify core BrowserIndex + Presets + Plasma drag-drop hooks
    expect(gl::browse::kindOf("Neon Lead.vital") == gl::browse::Kind::Preset, "BrowserIndex classifies .vital as Preset");
    expect(gl::browse::kindOf("CustomPack.vitalbank") == gl::browse::Kind::Preset, "BrowserIndex classifies .vitalbank as Preset");
    expect(gl::isForeignPresetFile("Neon Lead.vital"), "isForeignPresetFile accepts .vital");
    expect(gl::isForeignPresetFile("CustomPack.vitalbank"), "isForeignPresetFile accepts .vitalbank");
    expect(gl::foreignPresetType("Neon Lead.vital") == pl::kType, "foreignPresetType routes .vital to gl.plasma");
    expect(gl::foreignPresetType("CustomPack.vitalbank") == pl::kType, "foreignPresetType routes .vitalbank to gl.plasma");
    expect(pl::isOpenableName("Neon Lead.vital") && pl::isOpenableName("CustomPack.vitalbank"), "isOpenableName accepts .vital & .vitalbank");

    // Fuzz safety: malformed JSON, truncated base64, corrupt ZIP, empty input
    {
      gl::PluginState badSt;
      pl::ImportReport badRep;
      const std::string junk = "{not valid json!!!";
      expect(!pl::importVitalBytes({junk.begin(), junk.end()}, "bad.vital", badSt, badRep), "malformed JSON rejected cleanly");
      expect(!pl::importVitalBytes({}, "empty.vital", badSt, badRep), "empty buffer rejected cleanly");
      const std::string noSettings = "{\"author\":\"x\"}";
      expect(!pl::importVitalBytes({noSettings.begin(), noSettings.end()}, "noset.vital", badSt, badRep), "JSON without settings rejected cleanly");

      // Truncated base64 in wavetable & sample must not crash
      gl::Json trunc = makeBaseVitalPreset();
      trunc.object["settings"].object["wavetables"].array[0].object["groups"].array[0]
          .object["components"].array[0].object["keyframes"].array[0].object["wave_data"] = gl::Json::makeString("!!!truncated_b64");
      gl::Json smpBad = gl::Json::makeObject();
      smpBad.object["samples"] = gl::Json::makeString("ABCD");
      trunc.object["settings"].object["sample"] = std::move(smpBad);
      expect(importFromJson(trunc, badSt, badRep), "preset with truncated base64 degrades gracefully without crash");

      // Corrupt .vitalbank ZIP
      const fs::path badBank = tmpRoot / "corrupt.vitalbank";
      {
        std::ofstream bf(badBank, std::ios::binary);
        bf << "PK\x03\x04corrupt_zip_payload";
      }
      expect(pl::listVitalBankPresets(badBank.u8string()).empty(), "corrupt .vitalbank returns empty list safely");
      expect(!pl::openPresetFile(badBank.u8string(), badSt, badRep), "corrupt .vitalbank fails open cleanly");
    }

    fs::remove_all(tmpRoot, ec);
  }

  return finish();
}
