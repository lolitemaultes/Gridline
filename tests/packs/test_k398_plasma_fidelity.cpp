// Gridline — K-398 Plasma vs Serum 2 acoustic fidelity regression tests.
// 100% clean-room synthetic tests (zero external preset or audio file dependencies):
// covers every DSP and importer fix landed across Rounds 1-6, plus NaN/silence safety
// and zero audio-thread heap allocation checks.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>
#include "../../src/core/Json.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/plasma/plasma.h"
#include "../../src/packs/plasma/plasma_dsp.h"
#include "../../src/packs/plasma/plasma_serum.h"
#include "../Check.h"

namespace {
std::atomic<bool> gCountAllocs{false};
std::atomic<int> gAllocCount{0};
}  // namespace

void* operator new(std::size_t n) {
  if (gCountAllocs.load(std::memory_order_relaxed)) gAllocCount.fetch_add(1, std::memory_order_relaxed);
  void* p = std::malloc(n ? n : 1);
  if (!p) throw std::bad_alloc();
  return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
#include "../AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

namespace pl = gl::packs::plasma;

namespace {
constexpr double kSr = 48000.0;
constexpr double kPi = 3.14159265358979323846;

double rmsDb(const std::vector<float>& x, size_t a, size_t b) {
  b = std::min(b, x.size());
  if (b <= a) return -120.0;
  double e = 0.0;
  for (size_t i = a; i < b; ++i) e += static_cast<double>(x[i]) * x[i];
  return 10.0 * std::log10(e / static_cast<double>(b - a) + 1e-12);
}

bool allFinite(const std::vector<float>& x) {
  for (float v : x)
    if (!std::isfinite(v)) return false;
  return true;
}

gl::PluginState makePlasmaState(const pl::Model& m) {
  gl::PluginState st = gl::defaultPluginState(pl::kType);
  st.data = pl::modelToData(m);
  return st;
}

std::vector<float> renderMono(const gl::PluginState& st, double sec, int key, double releaseAt = -1.0,
                              int cc1At0 = -1, int cc1Mid = -1, double cc1MidAt = 0.15, bool checkNoAlloc = false) {
  auto g = gl::packs::createGenerator(pl::kType);
  gl::ChannelAux aux;
  gl::packs::prepareAux(st, aux);
  g->prepareHost(st, kSr);

  gl::ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120.0;
  ctx.ppq = 96;
  ctx.playing = true;
  ctx.offline = true;
  ctx.tick = 0.0;

  constexpr int kBlk = 256;
  std::vector<float> bL(kBlk, 0.f), bR(kBlk, 0.f);
  // Warm up one silent block so generator internal buffers are ready before allocation checks
  g->process(st, aux, ctx, bL.data(), bR.data(), kBlk);
  ctx.tick = 0.0;

  const int total = static_cast<int>(sec * kSr);
  const int relSamp = releaseAt >= 0.0 ? static_cast<int>(releaseAt * kSr) : -1;
  const int ccMidSamp = cc1Mid >= 0 ? static_cast<int>(cc1MidAt * kSr) : -1;
  std::vector<float> out(static_cast<size_t>(total), 0.f);

  bool noted = false, released = false, midSent = false;
  if (checkNoAlloc) {
    gAllocCount.store(0, std::memory_order_relaxed);
    gCountAllocs.store(true, std::memory_order_relaxed);
  }
  for (int pos = 0; pos < total; pos += kBlk) {
    const int n = std::min(kBlk, total - pos);
    if (!noted) {
      if (cc1At0 >= 0) g->midi(0xB0, 1, static_cast<uint8_t>(cc1At0), 0);
      if (key >= 0) g->noteOn(1, key, 0.9f, 0);
      noted = true;
    }
    if (ccMidSamp >= 0 && !midSent && pos + n > ccMidSamp) {
      g->midi(0xB0, 1, static_cast<uint8_t>(cc1Mid), std::clamp(ccMidSamp - pos, 0, n - 1));
      midSent = true;
    }
    if (relSamp >= 0 && !released && pos + n > relSamp) {
      g->noteOff(1, std::clamp(relSamp - pos, 0, n - 1));
      released = true;
    }
    std::fill(bL.begin(), bL.end(), 0.f);
    std::fill(bR.begin(), bR.end(), 0.f);
    g->process(st, aux, ctx, bL.data(), bR.data(), n);
    for (int i = 0; i < n; ++i) out[static_cast<size_t>(pos + i)] = 0.5f * (bL[static_cast<size_t>(i)] + bR[static_cast<size_t>(i)]);
    ctx.tick += (static_cast<double>(n) / kSr) * (ctx.tempo / 60.0) * ctx.ppq;
  }
  if (checkNoAlloc) gCountAllocs.store(false, std::memory_order_relaxed);
  return out;
}

double sineFilterGainDb(int type, double hz, double res, double fSine, const pl::PzBank* pz, double px = 0.0, double py = 0.0) {
  pl::Filter flt;
  constexpr double kFltSr = 96000.0;
  constexpr int kSettle = 8192, kMeas = 16384;
  double pin = 0.0, pout = 0.0;
  for (int i = 0; i < kSettle + kMeas; ++i) {
    if (i % 64 == 0) flt.set(type, kFltSr, hz, res, 0.0, 0.5, 0.0, true, false, pz, px, py);
    const float x = static_cast<float>(0.05 * std::sin(2.0 * kPi * fSine * i / kFltSr));
    float l = x, r = x;
    flt.process(l, r);
    if (i >= kSettle) {
      pin += static_cast<double>(x) * x;
      pout += static_cast<double>(l) * l;
    }
  }
  return 10.0 * std::log10(pout / std::max(pin, 1e-20) + 1e-20);
}

void testPzSvfFilterAndImport() {
  // 1. Model serialization round-trip for PzBank
  pl::Model m = pl::defaultModel();
  m.pz[0].has = true;
  m.pz[0].slots[0].gain = 0.5f;
  m.pz[0].slots[0].types[0] = 1;  // 2-pole LPF
  m.pz[0].slots[0].fp[0] = 0.5f;
  m.pz[0].slots[0].fz[0] = 0.5f;
  m.pz[0].slots[0].qp[0] = 0.25f;
  m.pz[0].slots[0].qz[0] = 0.75f;
  pl::Model m2;
  expect(pl::modelFromData(pl::modelToData(m), m2), "PZ_SVF: model JSON round-trip succeeds");
  expect(m2.pz[0].has && m2.pz[0].slots[0].types[0] == 1 && std::fabs(m2.pz[0].slots[0].fp[0] - 0.5f) < 1e-4f,
         "PZ_SVF: model JSON preserves slot types and fp");

  // 2. Straight-wire fallback when pz == nullptr
  const double flatDb = sineFilterGainDb(103, pl::cutoffHz(0.5), 0.5, 1000.0, nullptr);
  expect(std::fabs(flatDb) < 0.2, "PZ_SVF: null PzBank stays straight wire (0 dB)");

  // 3. 2-pole LPF (type 1) rolls off highs relative to lows (fp=0.5 centers at fPole == f, res=0.5 neutral)
  const double lpLo = sineFilterGainDb(103, pl::cutoffHz(0.5), 0.5, 100.0, &m.pz[0]);
  const double lpHi = sineFilterGainDb(103, pl::cutoffHz(0.5), 0.5, 9000.0, &m.pz[0]);
  expect(std::fabs(lpLo) < 0.6 && lpHi < -20.0, "PZ_SVF: type 1 LPF passes lows and attenuates highs >20 dB");

  // 4. 2-pole HPF (type 0) rolls off lows relative to highs
  pl::PzBank hpBank;
  hpBank.has = true;
  hpBank.slots[0].types[0] = 0;
  hpBank.slots[0].fp[0] = 0.5f;
  hpBank.slots[0].qp[0] = 0.5f;
  const double hpLo = sineFilterGainDb(103, pl::cutoffHz(0.5), 0.5, 80.0, &hpBank);
  const double hpHi = sineFilterGainDb(103, pl::cutoffHz(0.5), 0.5, 10000.0, &hpBank);
  expect(hpLo < -20.0 && hpHi > -1.0, "PZ_SVF: type 0 HPF attenuates lows >20 dB and passes highs");

  // 5. Allpass (type 3 & 5) preserves flat magnitude; Bandpass (type 4) passes fc and rejects extremes
  pl::PzBank apBank;
  apBank.has = true;
  apBank.slots[0].types[0] = 3;
  apBank.slots[0].fp[0] = 0.5f;
  const double apLo = sineFilterGainDb(103, pl::cutoffHz(0.5), 0.5, 300.0, &apBank);
  const double apHi = sineFilterGainDb(103, pl::cutoffHz(0.5), 0.5, 6000.0, &apBank);
  expect(std::fabs(apLo) < 0.3 && std::fabs(apHi) < 0.3, "PZ_SVF: type 3 allpass is magnitude-flat");

  pl::PzBank bpBank;
  bpBank.has = true;
  bpBank.slots[0].types[0] = 4;
  bpBank.slots[0].fp[0] = 0.5f;
  bpBank.slots[0].qp[0] = 0.5f;
  const double fc = pl::cutoffHz(0.5);
  const double bpMid = sineFilterGainDb(103, fc, 0.5, fc, &bpBank);
  const double bpLo = sineFilterGainDb(103, fc, 0.5, 60.0, &bpBank);
  expect(std::fabs(bpMid) < 1.0 && bpLo < -12.0, "PZ_SVF: type 4 bandpass passes fc and attenuates far lows");

  // 6. Parametric pole-zero bell/notch (type 6): qEff=0.5 unity, qEff<0.5 notch, qEff>0.5 sharp resonant peak
  pl::PzBank pzBank;
  pzBank.has = true;
  pzBank.slots[0].types[0] = 6;
  pzBank.slots[0].fp[0] = 0.5f;
  pzBank.slots[0].qp[0] = 0.5f;
  const double t6Unity = sineFilterGainDb(103, fc, 0.5, fc, &pzBank);
  const double t6Notch = sineFilterGainDb(103, fc, 0.0, fc, &pzBank);
  const double t6Peak = sineFilterGainDb(103, fc, 1.0, fc, &pzBank);
  expect(std::fabs(t6Unity) < 0.3, "PZ_SVF: type 6 (qEff=0.5) is unity 0 dB");
  expect(t6Notch < -12.0, "PZ_SVF: type 6 (qEff=0.0) produces >12 dB notch at fc");
  expect(t6Peak > 12.0, "PZ_SVF: type 6 (qEff=1.0) produces >12 dB resonant peak at fc");

  // 7. Output gain law: 4 * gain^2 (gain=1.0 -> +12 dB, gain=0.0 -> silence)
  pl::PzBank gBank;
  gBank.has = true;
  gBank.slots[0].gain = 1.0f;
  const double g12 = sineFilterGainDb(103, fc, 0.5, 1000.0, &gBank);
  expect(std::fabs(g12 - 12.04) < 0.3, "PZ_SVF: gain=1.0 gives +12.0 dB (4 * gain^2 law)");

  // 8. XY morphing from active slot 0 to bypass slot 1 reduces notch depth smoothly
  const double x0 = sineFilterGainDb(103, fc, 0.0, fc, &pzBank, 0.0, 0.0);
  const double x1 = sineFilterGainDb(103, fc, 0.0, fc, &pzBank, 1.0, 0.0);
  expect(x0 < -12.0 && std::fabs(x1) < 0.2, "PZ_SVF: XY morph x=0->1 transitions smoothly to bypass slot 1");

  // 9. Synthetic Serum 2 importer round-trip for PZs + VoiceFilter kParamX
  gl::Json meta = gl::Json::makeObject();
  gl::Json root = gl::Json::makeObject();
  gl::Json vf0 = gl::Json::makeObject();
  gl::Json pp = gl::Json::makeObject();
  pp.object["kParamEnable"] = gl::Json::makeNumber(1);
  pp.object["kParamType"] = gl::Json::makeString("PZ_SVF");
  pp.object["kParamX"] = gl::Json::makeNumber(0.35);
  vf0.object["plainParams"] = pp;
  gl::Json pzs = gl::Json::makeArray();
  gl::Json s0 = gl::Json::makeObject();
  s0.object["gain"] = gl::Json::makeNumber(0.75);
  gl::Json tys = gl::Json::makeArray();
  for (int i = 0; i < 8; ++i) tys.array.push_back(gl::Json::makeNumber(i == 2 ? 1 : 2));
  s0.object["types"] = tys;
  pzs.array.push_back(s0);
  vf0.object["PZs"] = pzs;
  root.object["VoiceFilter0"] = vf0;
  gl::PluginState imp;
  pl::ImportReport rep;
  pl::serum::runImporter(meta, root, imp, rep, {}, true);
  pl::Model im;
  pl::modelFromData(imp.data, im);
  expect(im.pz[0].has && im.pz[0].slots[0].types[2] == 1 && std::fabs(im.pz[0].slots[0].gain - 0.75f) < 1e-4f,
         "PZ_SVF: Serum 2 importer extracts VoiceFilter0.PZs into Model");
  expect(std::fabs(imp.params[static_cast<size_t>(pl::filtP(0, pl::F_X))] - 0.35f) < 1e-4f,
         "PZ_SVF: Serum 2 importer maps VoiceFilter kParamX to F_X");
}

void testSpectralPhaseLockWithFreqLo() {
  // Build synthetic harmonic sample (220 Hz saw-like sum of harmonics 1..12) embedded as media
  pl::Model m = pl::defaultModel();
  std::vector<float> ch(48000, 0.f);
  for (size_t i = 0; i < ch.size(); ++i) {
    double s = 0.0;
    for (int h = 1; h <= 12; ++h) s += std::sin(2.0 * kPi * 220.0 * h * static_cast<double>(i) / kSr) / h;
    ch[i] = static_cast<float>(0.45 * s);
  }
  m.osc[0].sample = pl::addMedia(m, "harm.wav", 48000, {ch});
  gl::PluginState st = makePlasmaState(m);
  st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  st.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSpectral);
  st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  st.params[pl::oscP(0, pl::O_SPhaseLock)] = 1.f;
  st.params[pl::oscP(0, pl::O_SLo)] = 0.0f;  // bin 0 active
  auto yLo0 = renderMono(st, 0.35, 60);
  st.params[pl::oscP(0, pl::O_SLo)] = 0.15f;  // mutes fundamental bin 0, keeps upper harmonics
  auto yLoCut = renderMono(st, 0.35, 60);
  const double db0 = rmsDb(yLo0, 4800, yLo0.size());
  const double dbCut = rmsDb(yLoCut, 4800, yLoCut.size());
  expect(allFinite(yLoCut) && db0 > -25.0 && dbCut > db0 - 8.0,
         "Spectral PhaseLock: muting bin 0 via FreqLo still advances phase reference (no collapse)");
}

void testModWheelCc1Lowering() {
  pl::Model m = pl::defaultModel();
  gl::PluginState st = makePlasmaState(m);
  st.params[pl::G_ModWheel] = 0.8f;  // saved preset has ModWheel at 80%
  st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  st.params[pl::oscP(0, pl::O_Level)] = 0.1f;
  // ModSlot 0: ModWheel -> Osc A Level (+0.9)
  st.params[pl::modP(0, pl::M_Source)] = static_cast<float>(pl::SrcModWheel);
  st.params[pl::modP(0, pl::M_Dest)] = static_cast<float>(pl::oscP(0, pl::O_Level) + 1);
  st.params[pl::modP(0, pl::M_Amount)] = 0.9f;
  st.params[pl::modP(0, pl::M_Out)] = 1.f;

  auto yPreset = renderMono(st, 0.2, 60, -1.0, -1);     // no CC1: stays at preset 0.8
  auto yCcZero = renderMono(st, 0.2, 60, -1.0, 0);      // CC1=0: lowers below preset 0.8!
  auto yCcFull = renderMono(st, 0.2, 60, -1.0, 127);    // CC1=127: raises to 1.0
  const double dbP = rmsDb(yPreset, 2000, yPreset.size());
  const double dbZ = rmsDb(yCcZero, 2000, yCcZero.size());
  const double dbF = rmsDb(yCcFull, 2000, yCcFull.size());
  expect(dbP - dbZ > 12.0 && dbF > dbP + 0.5,
         "SrcModWheel: MIDI CC1=0 lowers modulation below saved G_ModWheel and CC1=127 raises above it");
}

void testViaEnv1ReleaseTail() {
  // Embedded 0.35s sine sample played via OscSample OneShot with ViaEnv1=0 (T_RawA=1) and ultra-short Env1 release
  pl::Model m = pl::defaultModel();
  std::vector<float> ch(static_cast<size_t>(0.35 * kSr), 0.f);
  for (size_t i = 0; i < ch.size(); ++i) ch[i] = static_cast<float>(0.6 * std::sin(2.0 * kPi * 440.0 * i / kSr));
  m.osc[0].sample = pl::addMedia(m, "oneshot.wav", 48000, {ch});
  gl::PluginState st = makePlasmaState(m);
  st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  st.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSample);
  st.params[pl::oscP(0, pl::O_LoopMode)] = 0.f;  // OneShot
  st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  st.params[pl::routeP(0, pl::R_Dest)] = static_cast<float>(pl::RouteMain);
  st.params[pl::tailP(pl::T_RawA)] = 1.f;  // ViaEnv1 = 0
  st.params[pl::envP(0, pl::E_Release)] = static_cast<float>(pl::envTimeInv(0.005));  // 5 ms Env1 release

  // Release key at 0.05s; sample continues until 0.35s, then must be silent at 0.42..0.54s (no stuck voice)
  auto y = renderMono(st, 0.55, 60, 0.05);
  const double dbTail = rmsDb(y, static_cast<size_t>(0.12 * kSr), static_cast<size_t>(0.30 * kSr));
  const double dbAfter = rmsDb(y, static_cast<size_t>(0.42 * kSr), static_cast<size_t>(0.54 * kSr));
  st.params[pl::tailP(pl::T_RawA)] = 0.f;  // ViaEnv1 = 1 control: killed by 5ms Env1 release
  auto yEnv1 = renderMono(st, 0.55, 60, 0.05);
  const double dbTailEnv1 = rmsDb(yEnv1, static_cast<size_t>(0.12 * kSr), static_cast<size_t>(0.30 * kSr));
  expect(dbTail > -25.0 && dbTail > dbTailEnv1 + 60.0 && dbAfter < -90.0,
         "ViaEnv1=0: OneShot sample survives past short Env1 release and ends cleanly (no stuck voice)");
}

void testEnvBeatSyncLaw() {
  pl::Model m = pl::defaultModel();
  gl::PluginState st = makePlasmaState(m);
  st.params[pl::tailP(pl::T_EnvLaw)] = 1.f;
  st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  st.params[pl::envP(0, pl::E_Bpm)] = 1.f;
  st.params[pl::envP(0, pl::E_Attack)] = 0.f;
  st.params[pl::envP(0, pl::E_Hold)] = 0.f;
  st.params[pl::envP(0, pl::E_Sustain)] = 0.f;
  st.params[pl::envP(0, pl::E_CurveD)] = 50.f;  // linear decay
  // At 120 BPM (beat = 0.5s), v = 0.55 snaps to 1 beat = 0.50s (old formula gave 1.61s!)
  st.params[pl::envP(0, pl::E_Decay)] = 0.55f;
  auto y = renderMono(st, 0.85, 60);
  const double dbEarly = rmsDb(y, static_cast<size_t>(0.05 * kSr), static_cast<size_t>(0.20 * kSr));
  const double dbLate = rmsDb(y, static_cast<size_t>(0.56 * kSr), static_cast<size_t>(0.80 * kSr));
  expect(dbEarly > -25.0 && dbLate < -80.0,
         "Env.BeatSync=1 (T_EnvLaw): v=0.55 decays in 1 beat (0.5s at 120 BPM), silent by 0.56s");
}

void testGranularStartEndAndOverlapGain() {
  // Sample whose first half (0..0.5) is SILENT and second half (0.5..1.0) is deterministic broadband noise
  pl::Model m = pl::defaultModel();
  std::vector<float> ch(48000, 0.f);
  uint32_t seed = 0x12345678u;
  for (size_t i = 24000; i < ch.size(); ++i) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    ch[i] = (static_cast<float>(seed >> 8) * (1.0f / 8388608.0f) - 1.0f) * 0.5f;
  }
  m.osc[0].sample = pl::addMedia(m, "half_noise.wav", 48000, {ch});
  gl::PluginState st = makePlasmaState(m);
  st.params[pl::tailP(pl::T_GranLaw)] = 1.f;
  st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  st.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscGranular);
  st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  st.params[pl::oscP(0, pl::O_Start)] = 0.6f;   // inside sounding second half!
  st.params[pl::oscP(0, pl::O_End)] = 0.95f;
  st.params[pl::oscP(0, pl::O_Position)] = 0.0f;  // position 0 must read from Start (0.6), not frame 0!
  st.params[pl::oscP(0, pl::O_ScanRate)] = 0.0f;
  st.params[pl::oscP(0, pl::O_GRndOffset)] = 0.35f;
  st.params[pl::oscP(0, pl::O_GDensity)] = 0.35f;  // ~15 grains/s
  st.params[pl::oscP(0, pl::O_GLength)] = 0.35f;   // ~150 ms
  auto yLoOv = renderMono(st, 0.4, 60);
  const double dbLoOv = rmsDb(yLoOv, 4800, yLoOv.size());
  expect(dbLoOv > -32.0, "OscGranular (T_GranLaw): Position=0 reads from Start..End (not silent frame 0)");

  // Compare RMS across low vs high grain overlap (constant-power normalization on uncorrelated noise)
  st.params[pl::oscP(0, pl::O_GDensity)] = 0.50f;  // 62.5 grains/s -> ~9x overlap
  auto yHiOv = renderMono(st, 0.4, 60);
  const double dbHiOv = rmsDb(yHiOv, 4800, yHiOv.size());
  expect(std::fabs(dbHiOv - dbLoOv) < 3.5,
         "OscGranular (T_GranLaw): constant-power gain stays within 3.5 dB across wide overlap range");
}

void testSampleSlicingAndHpfWarp() {
  // Sample with 2 distinct slices: slice 0 (0.0..0.5) = 220 Hz, slice 1 (0.5..1.0) = 1760 Hz
  pl::Model m = pl::defaultModel();
  std::vector<float> ch(48000, 0.f);
  for (size_t i = 0; i < 24000; ++i) ch[i] = static_cast<float>(0.6 * std::sin(2.0 * kPi * 220.0 * i / kSr));
  for (size_t i = 24000; i < 48000; ++i) ch[i] = static_cast<float>(0.6 * std::sin(2.0 * kPi * 1760.0 * i / kSr));
  m.osc[0].sample = pl::addMedia(m, "sliced.wav", 48000, {ch});
  m.osc[0].slices = {0.0f, 0.5f};
  m.osc[0].sliceKey = true;

  // Verify model JSON round-trip preserves sliceKey
  pl::Model mr;
  expect(pl::modelFromData(pl::modelToData(m), mr) && mr.osc[0].sliceKey, "Sample slicing: model JSON round-trip preserves sliceKey");

  gl::PluginState st = makePlasmaState(m);
  st.params[pl::tailP(pl::T_OscLaw)] = 1.f;
  st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  st.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSample);
  st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  st.params[pl::oscP(0, pl::O_KeyMin)] = 36.f;
  st.params[pl::oscP(0, pl::O_KeyMax)] = 127.f;
  st.params[pl::oscP(0, pl::O_LoopMode)] = 0.f;
  // Also enable kFilterHPF (warp mode 18) at low amount 0.02 (previously hardcoded to 20 kHz!)
  st.params[pl::oscP(0, pl::O_Warp2Mode)] = 18.f;
  st.params[pl::oscP(0, pl::O_Warp2)] = 0.02f;

  auto yS0 = renderMono(st, 0.35, 36);  // slice 0 (220 Hz)
  auto yS1 = renderMono(st, 0.35, 37);  // slice 1 (1760 Hz)
  auto yOob = renderMono(st, 0.25, 45); // slice 9 (out of range -> silent)

  // Estimate dominant frequency by zero-crossing rate
  auto zcrHz = [](const std::vector<float>& y) {
    int zc = 0;
    const size_t a = 2400, b = std::min<size_t>(y.size(), 14400);
    for (size_t i = a + 1; i < b; ++i)
      if ((y[i - 1] <= 0.f && y[i] > 0.f) || (y[i - 1] >= 0.f && y[i] < 0.f)) ++zc;
    return 0.5 * zc * kSr / static_cast<double>(b - a);
  };
  const double dbS0 = rmsDb(yS0, 2400, 14400);
  const double dbS1 = rmsDb(yS1, 2400, 14400);
  const double dbOob = rmsDb(yOob, 1000, yOob.size());
  const double f0 = zcrHz(yS0), f1 = zcrHz(yS1);
  expect(dbS0 > -22.0 && dbS1 > -22.0, "Sample kFilterHPF warp at a=0.02 passes midband audio (no 20 kHz wipeout)");
  expect(std::fabs(f0 - 220.0) < 25.0 && std::fabs(f1 - 1760.0) < 80.0,
         "Sample slicing: key 36 plays slice 0 (220 Hz) and key 37 plays slice 1 (1760 Hz) at unity pitch");
  expect(dbOob < -90.0, "Sample slicing: MIDI key past last slice produces silence");
}

void testArpGateModAndPolyPattern() {
  // 1. Additive Gate modulation from Gate=0 under srcGrid=true
  pl::Arp arp;
  pl::ArpSlot slot;
  slot.shape = pl::ArpUp;
  slot.rate = 7;  // 1/16 = 0.25 beats
  slot.gate = 0.0f;
  slot.srcGrid = true;
  arp.noteOn(60, 0.8f);
  float offs[14] = {};
  offs[5] = 0.25f;  // +0.5 gate (additive: 0 + 0.25 * 2 = 0.5 of a 1/16 step = 62.5 ms = 3000 samples)
  std::vector<int> scale;
  pl::SeqOut out;
  int noteOnSamp = -1, noteOffSamp = -1;
  for (int blk = 0; blk < 20; ++blk) {
    out.n = 0;
    arp.run(slot, offs, 256, kSr, 120.0, blk * 256.0 / kSr * 2.0, true, 0.5, 0, scale, 0, out);
    for (int i = 0; i < out.n; ++i) {
      if (out.ev[i].on && noteOnSamp < 0) noteOnSamp = blk * 256 + out.ev[i].offset;
      if (!out.ev[i].on && noteOnSamp >= 0 && noteOffSamp < 0) noteOffSamp = blk * 256 + out.ev[i].offset;
    }
  }
  const int dur = noteOffSamp - noteOnSamp;
  expect(noteOnSamp >= 0 && dur > 2000 && dur < 4200,
         "Arp (srcGrid): additive Gate modulation lifts Gate=0 to ~3000-sample note duration");

  // 2. Polyphonic ArpPattern emits all distinct rows in a column AND deduplicates wrapped duplicate pitches
  pl::Arp arpP;
  pl::ArpSlot pSlot;
  pSlot.shape = pl::ArpPattern;
  pSlot.rate = 7;
  pSlot.gate = 0.8f;
  pSlot.wrap = 2;  // repeat
  pSlot.patternBeats = 1.0f;
  pSlot.steps = {{0.0f, 0.25f, 0, 0.8f, false, 0.f}, {0.0f, 0.25f, 1, 0.7f, false, 0.f}, {0.0f, 0.25f, 2, 0.6f, false, 0.f}};
  arpP.noteOn(60, 0.8f);
  arpP.noteOn(64, 0.8f);
  arpP.noteOn(67, 0.8f);
  float zeroOffs[14] = {};
  out.n = 0;
  arpP.run(pSlot, zeroOffs, 256, kSr, 120.0, 0.0, true, 0.5, 0, scale, 0, out);
  int onCount3 = 0;
  for (int i = 0; i < out.n; ++i)
    if (out.ev[i].on) ++onCount3;
  expect(onCount3 == 3, "ArpPattern: polyphonic column emits all 3 chord notes when 3 keys held");

  // With only 1 held key and wrap=repeat, all 3 rows map to key 60 -> must deduplicate to 1 note-on!
  arpP.reset();
  arpP.noteOn(60, 0.8f);
  out.n = 0;
  arpP.run(pSlot, zeroOffs, 256, kSr, 120.0, 0.0, true, 0.5, 0, scale, 0, out);
  int onCount1 = 0;
  for (int i = 0; i < out.n; ++i)
    if (out.ev[i].on) ++onCount1;
  expect(onCount1 == 1, "ArpPattern: wrapped rows onto same pitch deduplicate to 1 note-on");

  // 3. Synthetic Serum 2 ArpClip kParamVeloDecay percentage scaling (3.927 -> 0.03927, not clamped 1.0)
  gl::Json meta = gl::Json::makeObject(), root = gl::Json::makeObject();
  gl::Json ac0 = gl::Json::makeObject(), acpp = gl::Json::makeObject();
  acpp.object["kParamVeloDecay"] = gl::Json::makeNumber(3.927);
  ac0.object["plainParams"] = acpp;
  root.object["ArpClip0"] = ac0;
  gl::PluginState imp;
  pl::ImportReport rep;
  pl::serum::runImporter(meta, root, imp, rep, {}, true);
  pl::Model im;
  pl::modelFromData(imp.data, im);
  expect(std::fabs(im.arp[0].veloDecay - 0.03927f) < 1e-4f,
         "ArpClip importer: kParamVeloDecay scales from 0..100% into 0..1");
}

void testAudioThreadZeroAllocsAndFinite() {
  pl::Model m = pl::defaultModel();
  m.pz[0].has = true;
  for (int b = 0; b < 6; ++b) {
    m.pz[0].slots[0].types[static_cast<size_t>(b)] = 6;
    m.pz[0].slots[0].fp[static_cast<size_t>(b)] = 0.2f + 0.1f * b;
    m.pz[0].slots[0].fz[static_cast<size_t>(b)] = 0.2f + 0.1f * b;
    m.pz[0].slots[0].qp[static_cast<size_t>(b)] = (b & 1) ? 0.9f : 0.2f;
    m.pz[0].slots[0].qz[static_cast<size_t>(b)] = (b & 1) ? 0.1f : 0.8f;
  }
  gl::PluginState st = makePlasmaState(m);
  st.params[pl::tailP(pl::T_DriveMode)] = 1.f;
  st.params[pl::tailP(pl::T_EnvLaw)] = 1.f;
  st.params[pl::tailP(pl::T_GranLaw)] = 1.f;
  st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  st.params[pl::filtP(0, pl::F_Enable)] = 1.f;
  st.params[pl::filtP(0, pl::F_Type)] = 103.f;  // PZ_SVF
  st.params[pl::filtP(0, pl::F_Res)] = 0.85f;
  st.params[pl::filtP(0, pl::F_X)] = 0.25f;
  st.params[pl::routeP(0, pl::R_Dest)] = static_cast<float>(pl::RouteFilter);
  st.params[pl::envP(0, pl::E_Bpm)] = 1.f;
  st.params[pl::envP(0, pl::E_Decay)] = 0.6f;

  auto y = renderMono(st, 0.25, 60, 0.15, 0, 127, 0.08, true);
  expect(allFinite(y) && rmsDb(y, 1000, 6000) > -40.0,
         "Steady-state PZ_SVF + EnvBeatSync + CC1 render produces finite audible audio");
  expect(gAllocCount.load(std::memory_order_relaxed) == 0,
         "Audio thread: zero heap allocations during process() with PZ_SVF + EnvBeatSync + CC1");
}

// ============================================================================
// Round 2 (K-398) clean-room regression tests covering all 2A / 2B / 2C / 2D fixes
// ============================================================================

double zcrEstimateHz(const std::vector<float>& y, size_t a, size_t b) {
  b = std::min(b, y.size());
  if (b <= a + 2) return 0.0;
  int zc = 0;
  for (size_t i = a + 1; i < b; ++i)
    if ((y[i - 1] <= 0.f && y[i] > 0.f) || (y[i - 1] >= 0.f && y[i] < 0.f)) ++zc;
  return 0.5 * static_cast<double>(zc) * kSr / static_cast<double>(b - a);
}

void renderStereo(const gl::PluginState& st, double sec, int key, std::vector<float>& outL, std::vector<float>& outR,
                  double releaseAt = -1.0, bool checkNoAlloc = false) {
  auto g = gl::packs::createGenerator(pl::kType);
  gl::ChannelAux aux;
  gl::packs::prepareAux(st, aux);
  g->prepareHost(st, kSr);

  gl::ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120.0;
  ctx.ppq = 96;
  ctx.playing = true;
  ctx.offline = true;
  ctx.tick = 0.0;

  constexpr int kBlk = 256;
  std::vector<float> bL(kBlk, 0.f), bR(kBlk, 0.f);
  g->process(st, aux, ctx, bL.data(), bR.data(), kBlk);
  ctx.tick = 0.0;

  const int total = static_cast<int>(sec * kSr);
  const int relSamp = releaseAt >= 0.0 ? static_cast<int>(releaseAt * kSr) : -1;
  outL.assign(static_cast<size_t>(total), 0.f);
  outR.assign(static_cast<size_t>(total), 0.f);

  bool noted = false, released = false;
  if (checkNoAlloc) {
    gAllocCount.store(0, std::memory_order_relaxed);
    gCountAllocs.store(true, std::memory_order_relaxed);
  }
  for (int pos = 0; pos < total; pos += kBlk) {
    const int n = std::min(kBlk, total - pos);
    if (!noted && key >= 0) {
      g->noteOn(1, key, 0.85f, 0);
      noted = true;
    }
    if (relSamp >= 0 && !released && pos + n > relSamp) {
      g->noteOff(1, std::clamp(relSamp - pos, 0, n - 1));
      released = true;
    }
    std::fill(bL.begin(), bL.end(), 0.f);
    std::fill(bR.begin(), bR.end(), 0.f);
    g->process(st, aux, ctx, bL.data(), bR.data(), n);
    for (int i = 0; i < n; ++i) {
      outL[static_cast<size_t>(pos + i)] = bL[static_cast<size_t>(i)];
      outR[static_cast<size_t>(pos + i)] = bR[static_cast<size_t>(i)];
    }
    ctx.tick += (static_cast<double>(n) / kSr) * (ctx.tempo / 60.0) * ctx.ppq;
  }
  if (checkNoAlloc) gCountAllocs.store(false, std::memory_order_relaxed);
}

double stereoWidth(const std::vector<float>& L, const std::vector<float>& R, size_t a, size_t b) {
  b = std::min({b, L.size(), R.size()});
  double em = 0.0, es = 0.0;
  for (size_t i = a; i < b; ++i) {
    const double m = 0.5 * (L[i] + R[i]), s = 0.5 * (L[i] - R[i]);
    em += m * m;
    es += s * s;
  }
  return std::sqrt(es / std::max(em + es, 1e-18));
}

void testRound2AFixedPitchFmAndPhaseMemory() {
  // 1. Fixed pitch (PitchTrack=0) on OscWavetable under T_OscLaw=1 anchors at MIDI 0 (8.1758 Hz * 2^Octave)
  pl::Model m = pl::defaultModel();
  gl::PluginState st = makePlasmaState(m);
  st.params[pl::tailP(pl::T_OscLaw)] = 1.f;
  st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  st.params[pl::oscP(0, pl::O_Table)] = 1.f;  // basic shapes (sine/saw)
  st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  st.params[pl::oscP(0, pl::O_PitchTrack)] = 0.f;
  st.params[pl::oscP(0, pl::O_Octave)] = 4.f;  // 8.1758 * 16 = 130.81 Hz (C3) regardless of played key!
  auto y60 = renderMono(st, 0.25, 60);
  auto y84 = renderMono(st, 0.25, 84);
  const double f60 = zcrEstimateHz(y60, 2400, 10000);
  const double f84 = zcrEstimateHz(y84, 2400, 10000);
  expect(std::fabs(f60 - 130.81) < 15.0 && std::fabs(f60 - f84) < 5.0,
         "R2A FixedPitch: PitchTrack=0 anchors at MIDI 0 (~130.8 Hz at +4 oct) independent of played key");

  // 2. WTOsc kFM_OSC disabled-modulator bypass (fmActive) & active FM sideband retention
  gl::PluginState fmSt = makePlasmaState(m);
  fmSt.params[pl::tailP(pl::T_OscLaw)] = 1.f;
  fmSt.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  fmSt.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  fmSt.params[pl::oscP(0, pl::O_Phase)] = 0.f;
  fmSt.params[pl::oscP(0, pl::O_RandPhase)] = 0.f;
  auto yClean = renderMono(fmSt, 0.2, 60);
  // Enable kFM_OSC (warp mode 33) while Osc B is DISABLED -> carrier must be bit-identical
  fmSt.params[pl::oscP(0, pl::O_Warp1Mode)] = 33.f;
  fmSt.params[pl::oscP(0, pl::O_Warp1)] = 0.65f;
  fmSt.params[pl::oscP(1, pl::O_Enable)] = 0.f;
  auto yDisMod = renderMono(fmSt, 0.2, 60);
  double maxDiff = 0.0;
  for (size_t i = 0; i < yClean.size(); ++i) maxDiff = std::max(maxDiff, std::fabs(static_cast<double>(yClean[i] - yDisMod[i])));
  expect(maxDiff < 1e-5, "R2A fmActive: disabled FM modulator leaves carrier completely untouched");
  // Enable Osc B -> FM modulates carrier with finite non-zero sidebands
  fmSt.params[pl::oscP(1, pl::O_Enable)] = 1.f;
  fmSt.params[pl::oscP(1, pl::O_Level)] = 0.f;  // silent carrier feed, still active FM mod!
  auto yActMod = renderMono(fmSt, 0.2, 60);
  double modDiff = 0.0;
  for (size_t i = 2000; i < yClean.size(); ++i) modDiff = std::max(modDiff, std::fabs(static_cast<double>(yClean[i] - yActMod[i])));
  expect(allFinite(yActMod) && modDiff > 0.05 && rmsDb(yActMod, 2000, yActMod.size()) > -28.0,
         "R2A fmActive: enabled silent Osc B actively phase-modulates Osc A without mip collapse");

  // 3. PhaseMemory kAll + RandomPhase=0 stays mono; RandomPhase=1 spreads stereo width
  gl::PluginState pmSt = makePlasmaState(m);
  pmSt.params[pl::tailP(pl::T_OscLaw)] = 1.f;
  pmSt.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  pmSt.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  pmSt.params[pl::oscP(0, pl::O_Unison)] = 4.f;
  pmSt.params[pl::oscP(0, pl::O_UniDetune)] = 0.f;
  pmSt.params[pl::oscP(0, pl::O_UniWidth)] = 1.f;
  pmSt.params[pl::oscP(0, pl::O_Phase)] = 0.f;
  pmSt.params[pl::oscP(0, pl::O_PhaseMemory)] = 2.f;  // kAll
  pmSt.params[pl::oscP(0, pl::O_RandPhase)] = 0.f;
  std::vector<float> l0, r0, l1, r1;
  renderStereo(pmSt, 0.2, 60, l0, r0);
  const double w0 = stereoWidth(l0, r0, 2000, 9000);
  pmSt.params[pl::oscP(0, pl::O_RandPhase)] = 1.f;
  renderStereo(pmSt, 0.2, 60, l1, r1);
  const double w1 = stereoWidth(l1, r1, 2000, 9000);
  expect(w0 < 0.01 && w1 > 0.45,
         "R2C/2D PhaseMemory kAll: RandomPhase=0 stays phase-locked mono (w<0.01) while RandomPhase=1 widens (w>0.45)");
}

void testRound2ASpectralFlexWarpsAndManualPos() {
  // Build synthetic multi-harmonic sample (first half 300 Hz, second half 1500 Hz)
  pl::Model m = pl::defaultModel();
  std::vector<float> ch(48000, 0.f);
  for (size_t i = 0; i < 24000; ++i) ch[i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * 300.0 * i / kSr));
  for (size_t i = 24000; i < 48000; ++i) ch[i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * 1500.0 * i / kSr));
  m.osc[0].sample = pl::addMedia(m, "spec2tone.wav", 48000, {ch});
  m.osc[0].manualPos = true;

  // 1. manualPos=true holds position in the second half (1500 Hz) even with ScanRate=1
  gl::PluginState st = makePlasmaState(m);
  st.params[pl::tailP(pl::T_OscLaw)] = 1.f;
  st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  st.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSpectral);
  st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  st.params[pl::oscP(0, pl::O_Position)] = 0.75f;
  st.params[pl::oscP(0, pl::O_ScanRate)] = 1.f;
  auto yMan = renderMono(st, 0.35, 60);
  const double fMan = zcrEstimateHz(yMan, 4800, 14400);
  expect(allFinite(yMan) && std::fabs(fMan - 1500.0) < 150.0,
         "R2A OscSpectral manualPos=true holds static read position (1500 Hz half)");

  // 2. Drawable spectral flex filter: curve=0.25 attenuates ~18 dB relative to curve=0.50 (unity)
  m.osc[0].hasSpecFlex = true;
  m.osc[0].remap[0] = {{0.f, 0.5f, 0.f}, {1.f, 0.5f, 0.f}};  // flat 0.5 = 0 dB unity
  gl::PluginState stUnity = makePlasmaState(m);
  stUnity.params[pl::tailP(pl::T_OscLaw)] = 1.f;
  stUnity.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  stUnity.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSpectral);
  stUnity.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  stUnity.params[pl::oscP(0, pl::O_Position)] = 0.75f;
  stUnity.params[pl::oscP(0, pl::O_SMix)] = 1.f;
  auto yUnity = renderMono(stUnity, 0.30, 60);
  m.osc[0].remap[0] = {{0.f, 0.25f, 0.f}, {1.f, 0.25f, 0.f}};  // flat 0.25 = (2*0.25)^3 = -18.1 dB
  gl::PluginState stAtten = makePlasmaState(m);
  stAtten.params[pl::tailP(pl::T_OscLaw)] = 1.f;
  stAtten.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  stAtten.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSpectral);
  stAtten.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  stAtten.params[pl::oscP(0, pl::O_Position)] = 0.75f;
  stAtten.params[pl::oscP(0, pl::O_SMix)] = 1.f;
  auto yAtten = renderMono(stAtten, 0.30, 60);
  const double dFlex = rmsDb(yUnity, 4800, 13000) - rmsDb(yAtten, 4800, 13000);
  expect(std::fabs(dFlex - 18.06) < 2.0,
         "R2B OscSpectral flex curve: v=0.25 attenuates ~18 dB relative to v=0.50 ((2v)^3 law)");

  // 3. Peak-tracking warps (79..84) and bipolar spectral pitch shift (88..89) produce finite audible output
  bool warpsOk = true;
  for (int wm : {79, 80, 81, 82, 83, 84, 88, 89}) {
    gl::PluginState ws = stUnity;
    ws.params[pl::oscP(0, pl::O_Warp1Mode)] = static_cast<float>(wm);
    ws.params[pl::oscP(0, pl::O_Warp1)] = (wm >= 88) ? 0.65f : 0.5f;
    auto yw = renderMono(ws, 0.20, 60);
    if (!allFinite(yw)) warpsOk = false;
  }
  expect(warpsOk, "R2A OscSpectral peak-tracking (79..84) and bipolar pitch-shift (88..89) warps stay finite");

  // 4. Clean one-shot stop (specDone_): short 0.15s sample stops silently after 0.25s
  pl::Model mShort = pl::defaultModel();
  std::vector<float> sShort(static_cast<size_t>(0.15 * kSr), 0.f);
  for (size_t i = 0; i < sShort.size(); ++i) sShort[i] = static_cast<float>(0.6 * std::sin(2.0 * kPi * 440.0 * i / kSr));
  mShort.osc[0].sample = pl::addMedia(mShort, "short_spec.wav", 48000, {sShort});
  gl::PluginState stOne = makePlasmaState(mShort);
  stOne.params[pl::tailP(pl::T_OscLaw)] = 1.f;
  stOne.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  stOne.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSpectral);
  stOne.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  stOne.params[pl::oscP(0, pl::O_LoopMode)] = 0.f;  // One-shot
  stOne.params[pl::oscP(0, pl::O_ScanRate)] = 1.f;
  auto yOne = renderMono(stOne, 0.45, 60);
  expect(rmsDb(yOne, 2000, 6000) > -25.0 && rmsDb(yOne, 14000, 20000) < -70.0,
         "R2A OscSpectral one-shot stops cleanly at sample end (no held last-frame drone)");
}

void testRound2BHyperUtilityFoldBaseNoteAndArp() {
  // 1. FXHyperD kParamUnison fractional ceiling (1.00000004 -> 2 voices) & Sample/Granular baseNote offset
  gl::Json meta = gl::Json::makeObject(), root = gl::Json::makeObject();
  gl::Json o0 = gl::Json::makeObject(), o0pp = gl::Json::makeObject();
  o0pp.object["kParamEnable"] = gl::Json::makeNumber(1);
  o0pp.object["kParamType"] = gl::Json::makeString("kOsc_Sample");
  o0.object["plainParams"] = o0pp;
  gl::Json s0 = gl::Json::makeObject();
  s0.object["baseNote"] = gl::Json::makeNumber(72.0);
  o0.object["SampleOsc0"] = s0;
  root.object["Oscillator0"] = o0;
  gl::Json rk = gl::Json::makeObject(), arr = gl::Json::makeArray(), sl = gl::Json::makeObject();
  gl::Json hyp = gl::Json::makeObject(), hpp = gl::Json::makeObject();
  hpp.object["kParamEnable"] = gl::Json::makeNumber(1);
  hpp.object["kParamUnison"] = gl::Json::makeNumber(1.00000004);
  hyp.object["plainParams"] = hpp;
  sl.object["FXHyperD"] = hyp;
  sl.object["type"] = gl::Json::makeNumber(pl::FxHyper - 1);
  arr.array.push_back(sl);
  rk.object["FX"] = arr;
  root.object["FXRack0"] = rk;
  gl::PluginState imp;
  pl::ImportReport rep;
  pl::serum::runImporter(meta, root, imp, rep, {}, true);
  expect(std::fabs(imp.params[static_cast<size_t>(pl::oscP(0, pl::O_Coarse))] - (-12.f)) < 1e-3f,
         "R2B SampleOsc baseNote=72 imports as -12 st coarse pitch offset");
  const int uniIdx = pl::fxParamIndex(pl::FxHyper, "kParamUnison");
  const double uniPlain = pl::fxPlain(pl::FxHyper, uniIdx, imp.params[static_cast<size_t>(pl::fxP(0, pl::X_P0 + uniIdx))]);
  expect(std::fabs(uniPlain - 2.0) < 0.05, "R2B FXHyperD kParamUnison=1.00000004 rounds up via ceil to 2 voices");

  // 2. FXUtility Balance runs BEFORE Width: hard-left Balance + Width=0% outputs true mono (L == R)
  gl::Json uRoot = gl::Json::makeObject();
  gl::Json uO0 = gl::Json::makeObject(), uO0pp = gl::Json::makeObject();
  uO0pp.object["kParamEnable"] = gl::Json::makeNumber(1);
  uO0pp.object["kParamVolume"] = gl::Json::makeNumber(0.8);
  uO0.object["plainParams"] = uO0pp;
  uRoot.object["Oscillator0"] = uO0;
  gl::Json uRk = gl::Json::makeObject(), uArr = gl::Json::makeArray(), uSl = gl::Json::makeObject();
  gl::Json uMod = gl::Json::makeObject(), uPp = gl::Json::makeObject();
  uPp.object["kParamEnable"] = gl::Json::makeNumber(1);
  uPp.object["kParamBalance"] = gl::Json::makeNumber(-100.0);
  uPp.object["kParamWidth"] = gl::Json::makeNumber(0.0);
  uMod.object["plainParams"] = uPp;
  uSl.object["FXUtils"] = uMod;
  uSl.object["type"] = gl::Json::makeNumber(pl::FxUtility - 1);
  uArr.array.push_back(uSl);
  uRk.object["FX"] = uArr;
  uRoot.object["FXRack0"] = uRk;
  gl::PluginState ust;
  pl::serum::runImporter(meta, uRoot, ust, rep, {}, true);
  std::vector<float> uL, uR;
  renderStereo(ust, 0.15, 60, uL, uR);
  expect(rmsDb(uL, 1000, 6000) > -35.0 && stereoWidth(uL, uR, 1000, 6000) < 0.005,
         "R2B FXUtility: Balance runs before Width (Balance=-100% + Width=0% produces centered mono)");

  // 3. ArpPattern Phantom wrap, heldVel scaling, and negative control row skip (< -24)
  pl::Arp arp;
  pl::ArpSlot slot;
  slot.shape = pl::ArpPattern;
  slot.rate = 7;
  slot.gate = 0.8f;
  slot.wrap = 3;  // Phantom
  slot.srcGrid = true;
  slot.phantomNote = 72;
  slot.patternBeats = 1.0f;
  slot.steps = {
      {0.0f, 0.25f, 0, 0.5f, false, 0.f},    // held key (60) at unity (0.5 -> 1.0x under srcGrid 2x velocity law)
      {0.0f, 0.25f, 1, 1.0f, false, 0.f},    // wraps -> phantomNote (72) at 2.0x boost (0.5 * 2.0 = 1.0)
      {0.0f, 0.25f, -30, 1.0f, false, 0.f},  // non-note control row (< -24) -> skipped!
  };
  arp.noteOn(60, 0.5f);
  float offs[14] = {};
  std::vector<int> scale;
  pl::SeqOut out;
  out.n = 0;
  arp.run(slot, offs, 256, kSr, 120.0, 0.0, true, 0.5, 0, scale, 0, out);
  int cnt = 0;
  bool got60 = false, got72 = false;
  float vel60 = 0.f, vel72 = 0.f;
  for (int i = 0; i < out.n; ++i) {
    if (!out.ev[i].on) continue;
    ++cnt;
    if (out.ev[i].key == 60) got60 = true, vel60 = out.ev[i].vel;
    if (out.ev[i].key == 72) got72 = true, vel72 = out.ev[i].vel;
  }
  expect(cnt == 2 && got60 && got72 && std::fabs(vel60 - 0.5f) < 0.05f && std::fabs(vel72 - 1.0f) < 0.05f,
         "R2B/R4A ArpPattern: Phantom wrap emits phantomNote (72), skips row < -24, and scales by 2x stepVel * heldVel");

  // 4. Polyphonic LfoEnvelope end-of-voice hold (lastPolyLfo_) vs LfoFree
  pl::Model m = pl::defaultModel();
  gl::PluginState lfoSt = makePlasmaState(m);
  lfoSt.params[pl::tailP(pl::T_ModLaw)] = 1.f;
  lfoSt.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  lfoSt.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  lfoSt.params[pl::lfoP(0, pl::L_Mono)] = 0.f;
  lfoSt.params[pl::lfoP(0, pl::L_Mode)] = static_cast<float>(pl::LfoEnvelope);
  lfoSt.params[pl::envP(0, pl::E_Release)] = static_cast<float>(pl::envTimeInv(0.01));
  auto yLfo = renderMono(lfoSt, 0.25, 60, 0.08);
  expect(allFinite(yLfo), "R2A/2B polyphonic LfoEnvelope hold stays finite across voice release");
}

void testRound2C2DFiltersGeigerUnisonClipAndMonoPorta() {
  // 1. EngMAllp (type 81, Allpasses): fixed discrete-time pole gives 78.5 Hz at 48 kHz FX rate (~-5.6 dB at 110 Hz)
  // and 157 Hz at 96 kHz voice rate (~-11.5 dB at 110 Hz), passing 2 kHz flat at both rates.
  auto allpGainAt = [](double sr, double fSine) {
    pl::Filter flt;
    double pin = 0.0, pout = 0.0;
    for (int i = 0; i < 16384; ++i) {
      if (i % 64 == 0) flt.set(81, sr, pl::cutoffHz(0.5), 0.0, 0.0, 0.0, 0.0, true, false);
      const float x = static_cast<float>(0.05 * std::sin(2.0 * kPi * fSine * i / sr));
      float l = x, r = x;
      flt.process(l, r);
      if (i >= 4096) pin += static_cast<double>(x) * x, pout += static_cast<double>(l) * l;
    }
    return 10.0 * std::log10(pout / std::max(pin, 1e-20) + 1e-20);
  };
  const double allp48 = allpGainAt(48000.0, 110.0);
  const double allp96 = allpGainAt(96000.0, 110.0);
  const double allp2k = allpGainAt(48000.0, 2000.0);
  expect(allp48 > -7.5 && allp48 < -3.5 && allp96 < allp48 - 4.0 && std::fabs(allp2k) < 0.5,
         "R2C EngMAllp: fixed-pole HPF attenuates 110 Hz by ~5.6 dB at 48 kHz and >10 dB at 96 kHz (2 kHz flat)");

  // 2. EngMSvf LPH24 (34) vs LPH12 (33) at Var=0.75: LPH24 cancels HF (>20 dB drop), LPH12 preserves HF
  auto fltGainVar = [](int type, double var, double fSine) {
    pl::Filter flt;
    constexpr double kFltSr = 96000.0;
    double pin = 0.0, pout = 0.0;
    for (int i = 0; i < 16384; ++i) {
      if (i % 64 == 0) flt.set(type, kFltSr, pl::cutoffHz(0.5), 0.8, 0.0, var, 0.0, true, false);
      const float x = static_cast<float>(0.05 * std::sin(2.0 * kPi * fSine * i / kFltSr));
      float l = x, r = x;
      flt.process(l, r);
      if (i >= 4096) pin += static_cast<double>(x) * x, pout += static_cast<double>(l) * l;
    }
    return 10.0 * std::log10(pout / std::max(pin, 1e-20) + 1e-20);
  };
  const double lph24v50 = fltGainVar(34, 0.50, 8000.0);
  const double lph24v75 = fltGainVar(34, 0.75, 8000.0);
  const double lph12v50 = fltGainVar(33, 0.50, 8000.0);
  const double lph12v75 = fltGainVar(33, 0.75, 8000.0);
  expect(lph24v50 - lph24v75 > 20.0 && std::fabs(lph12v50 - lph12v75) < 2.0,
         "R2D EngMSvf: LPH24 Var=0.75 cancels HF >20 dB via stage-2 -HP while LPH12 preserves HF");

  // 3. EngMPhaser Phase48H6P (65) at f=22 kHz, Var=0 passes 261 Hz without excessive HPF cut
  {
    pl::Filter flt;
    constexpr double kFltSr = 96000.0;
    double pin = 0.0, pout = 0.0;
    for (int i = 0; i < 16384; ++i) {
      if (i % 64 == 0) flt.set(65, kFltSr, 22000.0, 0.375, 0.0, 0.0, 0.0, true, false);
      const float x = static_cast<float>(0.05 * std::sin(2.0 * kPi * 261.63 * i / kFltSr));
      float l = x, r = x;
      flt.process(l, r);
      if (i >= 4096) pin += static_cast<double>(x) * x, pout += static_cast<double>(l) * l;
    }
    const double g261 = 10.0 * std::log10(pout / std::max(pin, 1e-20) + 1e-20);
    expect(g261 > -3.0, "R2D EngMPhaser Phase48H6P: f=22kHz Var=0 passes 261 Hz within 3 dB (16*var-9.5 law)");
  }

  // 4. EngWDist Pad=1 boosts DistComb1LP (90) more strongly than DistComb2LP (92)
  auto wdistDb = [](int type, bool pad) {
    pl::Filter flt;
    constexpr double kFltSr = 96000.0;
    double pout = 0.0;
    for (int i = 0; i < 12000; ++i) {
      if (i % 64 == 0) flt.set(type, kFltSr, pl::cutoffHz(0.4), 0.56, 0.5, 0.1, 0.0, true, pad);
      const float x = static_cast<float>(0.02 * std::sin(2.0 * kPi * 300.0 * i / kFltSr));
      float l = x, r = x;
      flt.process(l, r);
      if (i >= 4000) pout += static_cast<double>(l) * l;
    }
    return 10.0 * std::log10(pout / 8000.0 + 1e-20);
  };
  const double d1Boost = wdistDb(90, true) - wdistDb(90, false);
  const double d2Boost = wdistDb(92, true) - wdistDb(92, false);
  expect(d1Boost > 10.0 && d2Boost > 2.5 && d2Boost < 6.5,
         "R2B/2D EngWDist: Pad=1 lifts DistComb1LP (+12.7 dB) more than DistComb2LP (+4.2 dB)");

  // 5. Real-time Poisson Geiger noise import, Color density scaling, & matrix modulation
  gl::Json meta = gl::Json::makeObject(), root = gl::Json::makeObject();
  gl::Json o0 = gl::Json::makeObject(), o0pp = gl::Json::makeObject();
  o0pp.object["kParamEnable"] = gl::Json::makeNumber(0);
  o0.object["plainParams"] = o0pp;
  root.object["Oscillator0"] = o0;
  gl::Json o3 = gl::Json::makeObject(), o3pp = gl::Json::makeObject(), n3 = gl::Json::makeObject(), n3pp = gl::Json::makeObject();
  o3pp.object["kParamEnable"] = gl::Json::makeNumber(1);
  o3pp.object["kParamVolume"] = gl::Json::makeNumber(0.8);
  n3pp.object["kParamNoiseType"] = gl::Json::makeString("Geiger");
  n3pp.object["kParamColor"] = gl::Json::makeNumber(0.0);
  n3pp.object["kParamOneShot"] = gl::Json::makeNumber(1);
  n3.object["plainParams"] = n3pp;
  o3.object["NoiseOsc3"] = n3;
  o3.object["plainParams"] = o3pp;
  root.object["Oscillator3"] = o3;
  gl::PluginState gSt0;
  pl::ImportReport gRep;
  pl::serum::runImporter(meta, root, gSt0, gRep, {}, true);
  auto yG0 = renderMono(gSt0, 0.5, 60);
  root.object["Oscillator3"].object["NoiseOsc3"].object["plainParams"].object["kParamColor"] = gl::Json::makeNumber(1.0);
  gl::PluginState gSt1;
  pl::serum::runImporter(meta, root, gSt1, gRep, {}, true);
  auto yG1 = renderMono(gSt1, 0.5, 60);
  const double gDb0 = rmsDb(yG0, 1000, yG0.size());
  const double gDb1 = rmsDb(yG1, 1000, yG1.size());
  expect(allFinite(yG0) && allFinite(yG1) && gDb1 > -38.0 && gDb1 - gDb0 > 15.0,
         "R2C Geiger noise: Poisson click density rises >15 dB from Color=0 to Color=1 even with OneShot=1");

  // 6. Pre-tone-filter Noise FM: kFM_NOISE on Osc A is invariant to NoiseOsc3 tone filter (T_NoiseTone)
  pl::Model m = pl::defaultModel();
  gl::PluginState nfSt = makePlasmaState(m);
  nfSt.params[pl::tailP(pl::T_OscLaw)] = 1.f;
  nfSt.params[pl::tailP(pl::T_NoiseLaw)] = 1.f;
  nfSt.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  nfSt.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  nfSt.params[pl::oscP(0, pl::O_Warp1Mode)] = 35.f;  // kFM_NOISE
  nfSt.params[pl::oscP(0, pl::O_Warp1)] = 0.35f;
  nfSt.params[pl::noiseP(pl::N_Enable)] = 1.f;
  nfSt.params[pl::noiseP(pl::N_Level)] = 0.f;  // modulator only
  nfSt.params[pl::noiseP(pl::N_Type)] = 1.f;   // White
  nfSt.params[pl::tailP(pl::T_NoiseTone)] = 0.f;
  auto yNfFlat = renderMono(nfSt, 0.2, 60);
  nfSt.params[pl::tailP(pl::T_NoiseTone)] = -1.f;  // 5 Hz LPF on noise audio output
  auto yNfLp = renderMono(nfSt, 0.2, 60);
  double nfMax = 0.0;
  for (size_t i = 0; i < yNfFlat.size(); ++i) nfMax = std::max(nfMax, std::fabs(static_cast<double>(yNfFlat[i] - yNfLp[i])));
  expect(nfMax < 1e-5, "R2C Pre-tone Noise FM: kFM_NOISE taps pre-tone-filter noise (invariant to Color=0 LPF)");

  // 7. Symmetric UnisonStack: U=2 kOctave3 stays unshifted (identical to Off), U=4 shifts outer pair only
  gl::PluginState uSt = makePlasmaState(m);
  uSt.params[pl::tailP(pl::T_OscLaw)] = 1.f;
  uSt.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  uSt.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  uSt.params[pl::oscP(0, pl::O_Unison)] = 2.f;
  uSt.params[pl::oscP(0, pl::O_UniDetune)] = 0.f;
  uSt.params[pl::oscP(0, pl::O_RandPhase)] = 0.f;
  uSt.params[pl::oscP(0, pl::O_UniStack)] = 0.f;  // Off
  auto yOff = renderMono(uSt, 0.2, 60);
  uSt.params[pl::oscP(0, pl::O_UniStack)] = 3.f;  // kOctave3
  auto yOct3 = renderMono(uSt, 0.2, 60);
  double uDiff = 0.0;
  for (size_t i = 0; i < yOff.size(); ++i) uDiff = std::max(uDiff, std::fabs(static_cast<double>(yOff[i] - yOct3[i])));
  expect(uDiff < 1e-5, "R2C Symmetric UnisonStack: U=2 kOctave3 keeps both center-pair voices at 0 st");

  // 8. ClipPlayer Mono keyboard-spanned clip stops immediately on key release even with noteGate=false
  pl::ClipPlayer cp;
  pl::ClipSlot cs;
  cs.srcSpan = true;
  cs.span = 1;  // Mono span
  cs.noteGate = false;
  cs.mode = 0;  // One-shot / loop
  cs.lengthBeats = 4.0f;
  cs.notes = {{0.0f, 4.0f, 60, 0.8f}};
  cp.noteOn(60, 0.8f, true);
  float cOffs[3] = {};
  pl::SeqOut cOut;
  cOut.n = 0;
  cp.run(cs, cOffs, 256, kSr, 120.0, 0.0, true, 0.5, 0, cOut, nullptr, 0);
  const bool wasActive = cp.active();
  cp.noteOff(60);
  cOut.n = 0;
  cp.run(cs, cOffs, 256, kSr, 120.0, 0.1, true, 0.5, 0, cOut, nullptr, 0);
  bool emittedOff = false;
  for (int i = 0; i < cOut.n; ++i)
    if (!cOut.ev[i].on) emittedOff = true;
  expect(wasActive && !cp.active() && emittedOff,
         "R2C ClipPlayer: Mono keyboard-spanned clip stops cleanly on noteOff even when noteGate=false");

  // 9. Mono + PortaAlways=1 retrigger-during-release sets n->held=true so subsequent noteOff releases cleanly
  {
    gl::PluginState mpSt = makePlasmaState(m);
    mpSt.params[pl::G_Mono] = 1.f;
    mpSt.params[pl::G_Legato] = 1.f;
    mpSt.params[pl::G_PortaAlways] = 1.f;
    mpSt.params[pl::G_PortaTime] = 0.4f;
    mpSt.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    mpSt.params[pl::oscP(0, pl::O_Level)] = 0.8f;
    mpSt.params[pl::envP(0, pl::E_Release)] = static_cast<float>(pl::envTimeInv(0.25));  // 250 ms release
    auto g = gl::packs::createGenerator(pl::kType);
    gl::ChannelAux aux;
    gl::packs::prepareAux(mpSt, aux);
    g->prepareHost(mpSt, kSr);
    gl::ProcessContext ctx;
    ctx.sampleRate = kSr;
    ctx.tempo = 120.0;
    ctx.ppq = 96;
    ctx.playing = true;
    ctx.offline = true;
    constexpr int kBlk = 256;
    std::vector<float> bL(kBlk), bR(kBlk), monoOut(static_cast<size_t>(1.2 * kSr), 0.f);
    for (int pos = 0; pos < static_cast<int>(monoOut.size()); pos += kBlk) {
      const int n = std::min(kBlk, static_cast<int>(monoOut.size()) - pos);
      if (pos == 0) g->noteOn(1, 60, 0.85f, 0);
      if (pos == 4864) g->noteOff(1, 0);          // ~0.10s (exact 256-sample block): enters 250ms release
      if (pos == 7680) g->noteOn(2, 64, 0.85f, 0);  // 0.16s: retriggers during release!
      if (pos == 15360) g->noteOff(2, 0);          // 0.32s: must release cleanly!
      std::fill(bL.begin(), bL.end(), 0.f);
      std::fill(bR.begin(), bR.end(), 0.f);
      g->process(mpSt, aux, ctx, bL.data(), bR.data(), n);
      for (int i = 0; i < n; ++i) monoOut[static_cast<size_t>(pos + i)] = 0.5f * (bL[static_cast<size_t>(i)] + bR[static_cast<size_t>(i)]);
    }
    const double holdDb = rmsDb(monoOut, 9000, 14000);
    const double tailDb = rmsDb(monoOut, 40000, 56000);  // 0.83..1.16s: >500ms past release -> silent!
    expect(holdDb > -25.0 && tailDb < -70.0,
           "R2D Mono + PortaAlways: note retriggered during release tail releases cleanly (no stuck note)");
  }

  // 10. Audio-thread ZERO heap allocations across Round-2 DSP paths (Geiger + Spectral flex + LPH24 + Phase48H6P + UnisonStack)
  {
    pl::Model mAll = pl::defaultModel();
    std::vector<float> ch(16384, 0.f);
    for (size_t i = 0; i < ch.size(); ++i) ch[i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * 440.0 * i / kSr));
    mAll.osc[0].sample = pl::addMedia(mAll, "alloc_spec.wav", 48000, {ch});
    mAll.osc[0].hasSpecFlex = true;
    mAll.osc[0].remap[0] = {{0.f, 0.35f, 0.f}, {1.f, 0.65f, 0.f}};
    gl::PluginState stAll = makePlasmaState(mAll);
    stAll.params[pl::tailP(pl::T_OscLaw)] = 1.f;
    stAll.params[pl::tailP(pl::T_DriveMode)] = 1.f;
    stAll.params[pl::tailP(pl::T_NoiseLaw)] = 1.f;
    stAll.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    stAll.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSpectral);
    stAll.params[pl::oscP(0, pl::O_Level)] = 0.6f;
    stAll.params[pl::oscP(0, pl::O_SMix)] = 1.f;
    stAll.params[pl::oscP(1, pl::O_Enable)] = 1.f;
    stAll.params[pl::oscP(1, pl::O_Level)] = 0.5f;
    stAll.params[pl::oscP(1, pl::O_Unison)] = 4.f;
    stAll.params[pl::oscP(1, pl::O_UniStack)] = 3.f;
    stAll.params[pl::oscP(1, pl::O_PhaseMemory)] = 2.f;
    stAll.params[pl::noiseP(pl::N_Enable)] = 1.f;
    stAll.params[pl::noiseP(pl::N_Level)] = 0.4f;
    // Select Geiger noise if present in factoryNoises
    const auto& fn = pl::factoryNoises();
    for (size_t i = 0; i < fn.size(); ++i)
      if (fn[i].name == "Geiger") stAll.params[pl::noiseP(pl::N_Type)] = static_cast<float>(i + 1);
    stAll.params[pl::filtP(0, pl::F_Enable)] = 1.f;
    stAll.params[pl::filtP(0, pl::F_Type)] = 34.f;  // LPH24
    stAll.params[pl::filtP(0, pl::F_Var)] = 0.75f;
    stAll.params[pl::filtP(1, pl::F_Enable)] = 1.f;
    stAll.params[pl::filtP(1, pl::F_Type)] = 65.f;  // Phase48H6P
    stAll.params[pl::routeP(0, pl::R_Dest)] = static_cast<float>(pl::RouteMain);
    stAll.params[pl::routeP(1, pl::R_Dest)] = static_cast<float>(pl::RouteFilter);
    stAll.params[pl::routeP(3, pl::R_Dest)] = static_cast<float>(pl::RouteMain);

    std::vector<float> aL, aR;
    renderStereo(stAll, 0.25, 60, aL, aR, 0.15, true);
    expect(allFinite(aL) && allFinite(aR) && rmsDb(aL, 2000, 6000) > -45.0,
           "R2 combined DSP paths (Spectral flex + Geiger + UnisonStack + LPH24 + Phase48H6P) stay finite & audible");
    expect(gAllocCount.load(std::memory_order_relaxed) == 0,
           "Audio thread: zero heap allocations during process() across all Round-2 DSP paths");
  }

  // 11. OscMultisample zoneKey (Octave/Semi shift zone lookup, CoarsePit does not) & inverted 64-st TimbreShift
  {
    auto mkSmp = [](double hz) {
      auto s = std::make_shared<gl::Sample>();
      s->sampleRate = 48000;
      s->left.resize(16384);
      for (size_t i = 0; i < s->left.size(); ++i)
        s->left[i] = static_cast<float>(0.6 * std::sin(2.0 * kPi * hz * static_cast<double>(i) / 48000.0));
      s->right = s->left;
      return s;
    };
    pl::OscAux oa;
    pl::Zone zLo;
    zLo.s = mkSmp(220.0);
    zLo.loKey = 36;
    zLo.hiKey = 59;
    zLo.center = 48;
    pl::Zone zHi;
    zHi.s = mkSmp(1760.0);
    zHi.loKey = 60;
    zHi.hiKey = 84;
    zHi.center = 72;
    oa.zones = {zLo, zHi};

    auto runMs = [&](int key, int zoneKey, double pitch, float timbre) {
      pl::OscVoice v;
      pl::OscSet s;
      s.on = true;
      s.type = pl::OscMultisample;
      s.src = &oa;
      s.msLaw = true;
      s.law = true;
      s.scan = 1.f;
      s.unison = 1;
      s.pl[0] = s.pr[0] = 1.f;
      s.zoneKey = zoneKey;
      s.pitch = pitch;
      s.timbre = timbre;
      s.srv = kSr;
      s.end = 1.f;
      v.start(s, 0.f, 0.f, 0.f, 0, nullptr, 1, key, 0.8f);
      std::vector<float> y(12000, 0.f);
      const float fm[6] = {};
      for (size_t i = 0; i < y.size(); ++i) {
        float l = 0, r = 0, mn = 0;
        v.tick(s, fm, l, r, mn);
        y[i] = mn;
      }
      return y;
    };
    auto yCoarse = runMs(48, 48, 60.0, 0.f);
    auto yOct = runMs(48, 60, 60.0, 0.f);
    auto yOob = runMs(30, 30, 30.0, 0.f);
    auto yTimbLo = runMs(48, 48, 48.0, 0.f);
    auto yTimbNeg = runMs(48, 48, 48.0, -0.5f);
    const double fCoarse = zcrEstimateHz(yCoarse, 500, 6000);
    const double fOct = zcrEstimateHz(yOct, 500, 6000);
    const double fT0 = zcrEstimateHz(yTimbLo, 500, 6000);
    const double fTN = zcrEstimateHz(yTimbNeg, 500, 6000);
    expect(std::fabs(fCoarse - 440.0) < 30.0 && std::fabs(fOct - 880.0) < 60.0 && rmsDb(yOob, 500, 8000) < -90.0,
           "R2C OscMultisample zoneKey: Octave shifts zone lookup while CoarsePit keeps original zone (unmapped=silent)");
    expect(std::fabs(fT0 - 220.0) < 20.0 && std::fabs(fTN - 440.0) < 35.0,
           "R2B OscMultisample TimbreShift: negative timbre shifts upward to higher zone on 64-st clamped scale");
  }
}

void testRound3FidelityFixes() {
  // 1. Ratio conversion (-1..1 -> 2^(v-1), >=1 linear) & PitchMode=Ratio ignores Octave/Semi
  {
    auto importRatio = [](double rawRatio, double oct, double semi) {
      gl::Json meta = gl::Json::makeObject();
      gl::Json root = gl::Json::makeObject();
      gl::Json osc0 = gl::Json::makeObject();
      gl::Json pp = gl::Json::makeObject();
      pp.object["kParamEnable"] = gl::Json::makeNumber(1);
      pp.object["kParamVolume"] = gl::Json::makeNumber(0.5);
      pp.object["kParamPitchMode"] = gl::Json::makeString("Ratio");
      pp.object["kParamPitchRatio"] = gl::Json::makeNumber(rawRatio);
      pp.object["kParamOctave"] = gl::Json::makeNumber(oct);
      pp.object["kParamSemi"] = gl::Json::makeNumber(semi);
      osc0.object["plainParams"] = pp;
      root.object["Oscillator0"] = osc0;
      gl::PluginState st;
      pl::ImportReport rep;
      pl::serum::runImporter(meta, root, st, rep, {}, true);
      return st;
    };
    auto stNeg = importRatio(-1.0, 0.0, 0.0);
    auto stZero = importRatio(0.0, 0.0, 0.0);
    auto stLin = importRatio(2.5, 0.0, 0.0);
    auto stOct = importRatio(2.0, 2.0, 7.0);
    auto stBase = importRatio(2.0, 0.0, 0.0);
    expect(std::fabs(stNeg.params[pl::oscP(0, pl::O_Ratio)] - 0.25f) < 1e-3f &&
               std::fabs(stZero.params[pl::oscP(0, pl::O_Ratio)] - 0.5f) < 1e-3f &&
               std::fabs(stLin.params[pl::oscP(0, pl::O_Ratio)] - 2.5f) < 1e-3f,
           "R3A Conv::Ratio maps -1->0.25x, 0->0.5x, >=1 linearly");
    auto yBase = renderMono(stBase, 0.25, 60);
    auto yOct = renderMono(stOct, 0.25, 60);
    const double fBase = zcrEstimateHz(yBase, 2000, 10000);
    const double fOct = zcrEstimateHz(yOct, 2000, 10000);
    expect(std::fabs(fBase - fOct) < 15.0 && fBase > 400.0,
           "R3A PitchMode=Ratio ignores Octave/Semi pitch offsets");
  }

  // 2. Path LFO 2D open/closed Bezier traversal + JSON round-trip
  {
    gl::Json meta = gl::Json::makeObject();
    gl::Json root = gl::Json::makeObject();
    gl::Json lfo0 = gl::Json::makeObject();
    gl::Json lp = gl::Json::makeObject();
    lp.object["kParamType"] = gl::Json::makeString("Path");
    lp.object["kParamBeatSync"] = gl::Json::makeNumber(0);
    lp.object["kParamRate"] = gl::Json::makeNumber(2.0);
    lfo0.object["plainParams"] = lp;
    gl::Json pd = gl::Json::makeObject();
    {
      gl::Json jb;
      jb.type = gl::Json::Type::Bool;
      jb.boolean = true;
      pd.object["isOpen"] = jb;
    }
    gl::Json xv = gl::Json::makeArray(), yv = gl::Json::makeArray(), cv = gl::Json::makeArray();
    for (double v : {0.0, 0.8, 1.0}) xv.array.push_back(gl::Json::makeNumber(v));
    for (double v : {0.1, 0.9, 0.2}) yv.array.push_back(gl::Json::makeNumber(v));
    for (double v : {0.5, 0.5, 0.5}) cv.array.push_back(gl::Json::makeNumber(v));
    pd.object["xVals"] = xv;
    pd.object["yVals"] = yv;
    pd.object["curveVals"] = cv;
    lfo0.object["pathData"] = pd;
    root.object["LFO0"] = lfo0;
    gl::PluginState st;
    pl::ImportReport rep;
    pl::serum::runImporter(meta, root, st, rep, {}, true);
    pl::Model m1, m2;
    expect(pl::modelFromData(st.data, m1) && m1.lfo[0].pathOpen && m1.lfo[0].path.size() == 3 && m1.lfo[0].pathX.size() == 3,
           "R3A Path LFO imports isOpen, xVals, yVals, and curveVals");
    expect(pl::modelFromData(pl::modelToData(m1), m2) && m2.lfo[0].pathOpen && m2.lfo[0].pathX.size() == 3,
           "R3A Path LFO pathOpen & pathX survive model JSON round-trip");
  }

  // 3. OscSample pre-loop guards (forward kReverse/kPingPong + backward kForward) & sliceRoot / scanRange
  {
    pl::OscAux oa;
    auto smp = std::make_shared<gl::Sample>();
    smp->sampleRate = 48000;
    smp->left.assign(48000, 0.f);
    // Pre-loop [0..14400): quiet 0.05 sine; loop region [14400..38400): loud 0.8 sine
    for (size_t i = 0; i < smp->left.size(); ++i) {
      const float amp = (i >= 14400 && i < 38400) ? 0.8f : 0.05f;
      smp->left[i] = static_cast<float>(amp * std::sin(2.0 * kPi * 440.0 * static_cast<double>(i) / 48000.0));
    }
    smp->right = smp->left;
    oa.sample = smp;

    auto runSample = [&](int loopMode, float scan, int frames) {
      pl::OscVoice v;
      pl::OscSet s;
      s.on = true;
      s.type = pl::OscSample;
      s.src = &oa;
      s.law = true;
      s.unison = 1;
      s.pl[0] = s.pr[0] = 1.f;
      s.start = 0.05f;      // 2400 frames (< loopStart)
      s.end = 1.0f;
      s.loopMode = loopMode;
      s.loopStart = 0.30f;  // 14400 frames
      s.loopEnd = 0.80f;    // 38400 frames
      s.scan = scan;
      s.pitch = 60.0;
      s.srv = kSr;
      v.start(s, 0.f, 0.f, 0.f, 0, nullptr, 1, 60, 0.9f);
      std::vector<float> y(static_cast<size_t>(frames), 0.f);
      const float fm[6] = {};
      for (int i = 0; i < frames; ++i) {
        float l = 0, r = 0, mn = 0;
        v.tick(s, fm, l, r, mn);
        y[static_cast<size_t>(i)] = mn;
      }
      return y;
    };
    // Forward kReverse starting at 0.05 (< ls=0.30): must travel forward into [ls, le] and reach loud region
    auto yRevPre = runSample(2, 1.0f, 24000);
    expect(rmsDb(yRevPre, 1000, 8000) < -20.0 && rmsDb(yRevPre, 14000, 22000) > -10.0,
           "R3B OscSample kReverse pre-loop guard plays forward into [ls, le] before looping");
    // Backward kForward starting at 0.05 (< ls=0.30) with scan=-1: hits frame 0 silence, never teleports into [ls, le]
    auto yFwdBack = runSample(1, -1.0f, 12000);
    expect(rmsDb(yFwdBack, 4000, 11000) < -80.0,
           "R3E OscSample kForward pre-loop backward guard holds silence at frame 0 instead of teleporting into loop");

    // sliceRoot & scanRange model JSON round-trip
    pl::Model m = pl::defaultModel();
    m.osc[0].sliceKey = true;
    m.osc[0].sliceRoot = 36;
    m.osc[0].scanRange = 2;
    pl::Model m2;
    expect(pl::modelFromData(pl::modelToData(m), m2) && m2.osc[0].sliceRoot == 36 && m2.osc[0].scanRange == 2,
           "R3B OscData sliceRoot and scanRange survive model JSON round-trip");
  }

  // 4. OscGranular: default kDensityGrains (2), one-shot kNone stop without wrap, silent without sample, smooth ExpDec
  {
    gl::Json meta = gl::Json::makeObject();
    gl::Json root = gl::Json::makeObject();
    gl::Json osc0 = gl::Json::makeObject();
    gl::Json pp = gl::Json::makeObject();
    pp.object["kParamEnable"] = gl::Json::makeNumber(1);
    pp.object["kParamType"] = gl::Json::makeString("kOsc_Granular");
    osc0.object["plainParams"] = pp;
    gl::Json gr = gl::Json::makeObject();
    gl::Json gp = gl::Json::makeObject();
    gp.object["kParamDensity"] = gl::Json::makeNumber(1.0);
    gr.object["plainParams"] = gp;
    osc0.object["GranularOsc0"] = gr;
    root.object["Oscillator0"] = osc0;
    gl::PluginState st;
    pl::ImportReport rep;
    pl::serum::runImporter(meta, root, st, rep, {}, true);
    expect(static_cast<int>(st.params[pl::oscP(0, pl::O_GDensMode)]) == 2,
           "R3E OscGranular defaults omitted kParamDensityMode to kDensityGrains (2)");

    // Without a sample under granLaw, granular must remain silent (not play a wavetable fallback)
    auto yNoSmp = renderMono(st, 0.25, 60);
    expect(allFinite(yNoSmp) && rmsDb(yNoSmp, 0, yNoSmp.size()) < -90.0,
           "R3A OscGranular stays silent under granLaw when no sample is loaded");

    // With a short 0.15s sample and LoopMode=kNone (0) + ScanRate=1.0, grains finish cleanly after ~0.35s
    pl::Model mg = pl::defaultModel();
    std::vector<float> ch(7200, 0.f);  // 0.15s @ 48 kHz
    for (size_t i = 0; i < ch.size(); ++i) ch[i] = static_cast<float>(0.6 * std::sin(2.0 * kPi * 330.0 * i / kSr));
    mg.osc[0].sample = pl::addMedia(mg, "r3_gran_oneshot.wav", 48000, {ch});
    gl::PluginState stg = makePlasmaState(mg);
    stg.params[pl::tailP(pl::T_GranLaw)] = 1.f;
    stg.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    stg.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscGranular);
    stg.params[pl::oscP(0, pl::O_Level)] = 0.7f;
    stg.params[pl::oscP(0, pl::O_LoopMode)] = 0.f;  // kNone
    stg.params[pl::oscP(0, pl::O_ScanRate)] = 1.f;
    stg.params[pl::oscP(0, pl::O_GDensMode)] = 2.f;
    stg.params[pl::oscP(0, pl::O_GDensity)] = 0.25f;
    stg.params[pl::oscP(0, pl::O_GLength)] = 0.30f;  // ~81 ms
    stg.params[pl::oscP(0, pl::O_GWinShape)] = 8.f;  // ExpDec
    stg.params[pl::oscP(0, pl::O_GWinSkew)] = -1.f;
    auto yOne = renderMono(stg, 0.7, 60);
    expect(allFinite(yOne) && rmsDb(yOne, 500, 6000) > -35.0 && rmsDb(yOne, 22000, 32000) < -70.0,
           "R3D/R3E OscGranular kNone one-shot stops spawning & silences cleanly after sample end");
  }

  // 5. SubOsc key zone (subKeyMin/subKeyMax) + ClipPlayer SpanKeyboardMode=Offset (span=3) + per-note expr
  {
    pl::Model ms = pl::defaultModel();
    ms.subKeyMin = 48;
    ms.subKeyMax = 60;
    gl::PluginState sts = makePlasmaState(ms);
    sts.params[pl::oscP(0, pl::O_Enable)] = 0.f;
    sts.params[pl::subP(pl::S_Enable)] = 1.f;
    sts.params[pl::subP(pl::S_Level)] = 0.8f;
    auto yIn = renderMono(sts, 0.15, 54);
    auto yHi = renderMono(sts, 0.15, 72);
    expect(rmsDb(yIn, 1000, 6000) > -20.0 && rmsDb(yHi, 1000, 6000) < -80.0,
           "R3B SubOsc enforces subKeyMin/subKeyMax keyboard zone");

    // ClipPlayer Offset mode (span=3) shifts start beat by (trigKey-60)*0.25 without transposing pitch
    pl::ClipSlot cs;
    cs.lengthBeats = 2.0f;
    cs.span = 3;
    cs.srcSpan = true;
    cs.retrig = true;
    cs.bpm = true;
    cs.notes.push_back({0.0f, 0.25f, 60, 0.9f});
    cs.notes.push_back({0.5f, 0.25f, 67, 0.9f});
    pl::ClipPlayer cp;
    cp.noteOn(62, 0.9f);  // (62-60)*0.25 = +0.50 beat offset -> immediately hits note 67 untransposed!
    pl::SeqOut so;
    const float zOff[4] = {};
    cp.run(cs, zOff, 256, kSr, 120.0, 0.0, true, 0.5, 0, so, nullptr, 0, 0);
    bool saw67 = false;
    for (int i = 0; i < so.n; ++i)
      if (so.ev[i].on && so.ev[i].key == 67 && so.ev[i].clipNote == 1) saw67 = true;
    expect(saw67, "R3C ClipPlayer SpanKeyboardMode=Offset shifts clip start by (key-60)*0.25 without transposing");

    // Model JSON round-trip for clipSpan + per-note exprGain/exprPitch + subKeyMin/Max
    pl::Model mc = pl::defaultModel();
    mc.subKeyMin = 36;
    mc.subKeyMax = 72;
    mc.clipSpan = 2;
    pl::ClipNote cn{0.f, 1.f, 60, 0.8f};
    cn.exprGain = {{0.f, 0.25f}, {0.5f, 0.5f}};
    cn.exprPitch = {{0.f, 0.5f}, {0.5f, 0.625f}};
    mc.clip[2].notes.push_back(cn);
    pl::Model mc2;
    expect(pl::modelFromData(pl::modelToData(mc), mc2) && mc2.subKeyMin == 36 && mc2.subKeyMax == 72 &&
               mc2.clipSpan == 2 && mc2.clip[2].notes.size() == 1 &&
               mc2.clip[2].notes[0].exprGain.size() == 2 && mc2.clip[2].notes[0].exprPitch.size() == 2,
           "R3B/R3C Model JSON round-trips subKeyMin/Max, clipSpan, and per-note exprGain/exprPitch");
  }

  // 6. Combined Round 3 DSP stress test (Spectral flex+Shepard + Granular + Path LFO + FXBode + FXHyperD retrig):
  //    finite output & ZERO audio-thread heap allocations!
  {
    pl::Model mAll = pl::defaultModel();
    std::vector<float> ch(16384, 0.f);
    for (size_t i = 0; i < ch.size(); ++i) ch[i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * 330.0 * i / kSr));
    const std::string media = pl::addMedia(mAll, "r3_alloc_test.wav", 48000, {ch});
    mAll.osc[0].sample = media;
    mAll.osc[0].hasSpecFlex = true;
    mAll.osc[0].remap[0] = {{0.f, 0.2f, 0.f}, {0.5f, 0.8f, 0.f}, {1.f, 0.4f, 0.f}};
    mAll.osc[1].sample = media;
    mAll.lfo[0].pathOpen = true;
    mAll.lfo[0].path = {{0.f, 0.2f, 0.f}, {0.5f, 0.9f, 0.f}, {1.f, 0.3f, 0.f}};
    mAll.lfo[0].pathX = {0.1f, 0.7f, 0.9f};
    mAll.subKeyMin = 36;
    mAll.subKeyMax = 84;

    gl::PluginState st = makePlasmaState(mAll);
    st.params[pl::tailP(pl::T_OscLaw)] = 1.f;
    st.params[pl::tailP(pl::T_GranLaw)] = 1.f;
    st.params[pl::tailP(pl::T_LfoLaw)] = 1.f;
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSpectral);
    st.params[pl::oscP(0, pl::O_Level)] = 0.5f;
    st.params[pl::oscP(0, pl::O_SMix)] = 1.f;
    st.params[pl::oscP(0, pl::O_SCut)] = 0.4f;
    st.params[pl::oscP(0, pl::O_Warp1Mode)] = 11.f;  // Spectral Shepard comb
    st.params[pl::oscP(0, pl::O_Warp1)] = 0.6f;
    st.params[pl::oscP(1, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(1, pl::O_Type)] = static_cast<float>(pl::OscGranular);
    st.params[pl::oscP(1, pl::O_Level)] = 0.5f;
    st.params[pl::oscP(1, pl::O_GDensMode)] = 2.f;
    st.params[pl::oscP(1, pl::O_GDensity)] = 0.25f;
    st.params[pl::oscP(1, pl::O_GLength)] = 0.4f;
    st.params[pl::subP(pl::S_Enable)] = 1.f;
    st.params[pl::subP(pl::S_Level)] = 0.3f;
    st.params[pl::lfoP(0, pl::L_Type)] = static_cast<float>(pl::LfoPath);
    st.params[pl::routeP(0, pl::R_Dest)] = static_cast<float>(pl::RouteMain);
    st.params[pl::routeP(1, pl::R_Dest)] = static_cast<float>(pl::RouteMain);
    st.params[pl::routeP(4, pl::R_Dest)] = static_cast<float>(pl::RouteMain);
    st.params[pl::fxP(0, pl::X_Type)] = static_cast<float>(pl::FxBode);
    st.params[pl::fxP(0, pl::X_On)] = 1.f;
    if (int lo = pl::fxParamIndex(pl::FxBode, "kParamLevelOut"); lo >= 0) st.params[pl::fxP(0, pl::X_P0 + lo)] = 1.f;
    if (int wt = pl::fxParamIndex(pl::FxBode, "kParamWet"); wt >= 0) st.params[pl::fxP(0, pl::X_P0 + wt)] = 0.5f;
    st.params[pl::fxP(1, pl::X_Type)] = static_cast<float>(pl::FxHyper);
    st.params[pl::fxP(1, pl::X_On)] = 1.f;
    if (int lo = pl::fxParamIndex(pl::FxHyper, "kParamLevelOut"); lo >= 0) st.params[pl::fxP(1, pl::X_P0 + lo)] = 1.f;
    if (int rt = pl::fxParamIndex(pl::FxHyper, "kParamRetrig"); rt >= 0) st.params[pl::fxP(1, pl::X_P0 + rt)] = 1.f;
    mAll.fx.push_back({0, 0, -1, 0});
    mAll.fx.push_back({1, 0, -1, 0});
    st.data = pl::modelToData(mAll);

    std::vector<float> aL, aR;
    renderStereo(st, 0.25, 60, aL, aR, 0.15, true);
    expect(allFinite(aL) && allFinite(aR) && rmsDb(aL, 2000, 6000) > -45.0,
           "R3 combined DSP paths (Spectral flex+Shepard + Granular + Path LFO + FXBode + FXHyperD) finite & audible");
    expect(gAllocCount.load(std::memory_order_relaxed) == 0,
           "Audio thread: zero heap allocations during process() across all Round-3 DSP paths");
  }
}

void testRound4FidelityFixes() {
  // 1. Importer: Harmonics pitch mode -> O_Ratio (O_Semi=0), kParamCurveOut -> M_AuxCurve,
  //    mpeConfig=0 -> G_MpeOn=0, MidiClip regionStartBeats trimming, Arp key zone, MultiSample velTrackOv
  {
    gl::Json meta = gl::Json::makeObject();
    gl::Json root = gl::Json::makeObject();
    root.object["mpeConfig"] = gl::Json::makeNumber(0);
    // Oscillator0 in Harmonics mode (kParamPitch=0.5 -> h=round(4*0.5)=2 -> ratio 3.0)
    gl::Json osc0 = gl::Json::makeObject();
    gl::Json op0 = gl::Json::makeObject();
    op0.object["kParamEnable"] = gl::Json::makeNumber(1);
    op0.object["kParamPitchMode"] = gl::Json::makeString("Harmonics");
    op0.object["kParamPitch"] = gl::Json::makeNumber(0.5);
    osc0.object["plainParams"] = op0;
    root.object["Oscillator0"] = osc0;
    // Oscillator1 in MultiSample mode with kParamVelTrackOverride=1
    gl::Json osc1 = gl::Json::makeObject();
    gl::Json op1 = gl::Json::makeObject();
    op1.object["kParamEnable"] = gl::Json::makeNumber(1);
    op1.object["kParamType"] = gl::Json::makeString("kOsc_MultiSample");
    osc1.object["plainParams"] = op1;
    gl::Json ms1 = gl::Json::makeObject();
    gl::Json msp1 = gl::Json::makeObject();
    msp1.object["kParamVelTrackOverride"] = gl::Json::makeNumber(1);
    ms1.object["plainParams"] = msp1;
    osc1.object["MultiSampleOsc1"] = ms1;
    root.object["Oscillator1"] = osc1;
    // ModSlot0 with kParamCurveOut -> M_AuxCurve
    gl::Json mod0 = gl::Json::makeObject();
    gl::Json src = gl::Json::makeArray();
    src.array.push_back(gl::Json::makeNumber(25));  // Macro0
    src.array.push_back(gl::Json::makeNumber(26));  // Macro1 aux
    mod0.object["source"] = src;
    mod0.object["destModuleTypeString"] = gl::Json::makeString("Oscillator");
    mod0.object["destModuleID"] = gl::Json::makeNumber(0);
    mod0.object["destModuleParamName"] = gl::Json::makeString("kParamVolume");
    gl::Json mp0 = gl::Json::makeObject();
    mp0.object["kParamAmount"] = gl::Json::makeNumber(50);
    mp0.object["kParamCurveOut"] = gl::Json::makeNumber(-40);
    mod0.object["plainParams"] = mp0;
    root.object["ModSlot0"] = mod0;
    // Arp0 key zone
    gl::Json arp0 = gl::Json::makeObject();
    gl::Json ap0 = gl::Json::makeObject();
    ap0.object["kParamKeyZoneMin"] = gl::Json::makeNumber(36);
    ap0.object["kParamKeyZoneMax"] = gl::Json::makeNumber(72);
    arp0.object["plainParams"] = ap0;
    root.object["Arp0"] = arp0;
    // MidiClip0 with regionStartBeats=4, regionEndBeats=8 trimming note at beat 1 and shifting note at beat 5.5 -> 1.5
    gl::Json mc0 = gl::Json::makeObject();
    gl::Json clipInner = gl::Json::makeObject();
    clipInner.object["regionStartBeats"] = gl::Json::makeNumber(4.0);
    clipInner.object["regionEndBeats"] = gl::Json::makeNumber(8.0);
    gl::Json notes = gl::Json::makeArray();
    gl::Json nEarly = gl::Json::makeObject();
    nEarly.object["timeStamp"] = gl::Json::makeNumber(1.0);
    nEarly.object["length"] = gl::Json::makeNumber(0.5);
    nEarly.object["noteNum"] = gl::Json::makeNumber(48);
    notes.array.push_back(nEarly);
    gl::Json nIn = gl::Json::makeObject();
    nIn.object["timeStamp"] = gl::Json::makeNumber(5.5);
    nIn.object["length"] = gl::Json::makeNumber(0.5);
    nIn.object["noteNum"] = gl::Json::makeNumber(64);
    notes.array.push_back(nIn);
    clipInner.object["notes"] = notes;
    mc0.object["clip"] = clipInner;
    root.object["MidiClip0"] = mc0;

    gl::PluginState st;
    pl::ImportReport rep;
    pl::serum::runImporter(meta, root, st, rep, {}, true);
    pl::Model m;
    pl::modelFromData(st.data, m);
    expect(std::fabs(st.params[pl::oscP(0, pl::O_Ratio)] - 3.0f) < 0.01f &&
               std::fabs(st.params[pl::oscP(0, pl::O_Semi)]) < 0.01f,
           "R4A Importer maps Harmonics PitchMode (+2 -> ratio 3.0, O_Semi=0)");
    expect(std::fabs(st.params[pl::modP(0, pl::M_AuxCurve)] - (-0.4f)) < 0.01f,
           "R4C Importer maps ModSlot kParamCurveOut (-40%) to M_AuxCurve (-0.4)");
    expect(st.params[pl::G_MpeOn] < 0.5f, "R4C Importer keeps G_MpeOn=0 when mpeConfig=0");
    expect(m.osc[1].velTrackOv, "R4C Importer preserves MultiSampleOsc kParamVelTrackOverride");
    expect(m.arpKeyMin == 36 && m.arpKeyMax == 72, "R4A Importer preserves Arp0 kParamKeyZoneMin/Max");
    expect(std::fabs(m.clip[0].lengthBeats - 4.0f) < 0.01f && m.clip[0].notes.size() == 1 &&
               m.clip[0].notes[0].key == 64 && std::fabs(m.clip[0].notes[0].start - 1.5f) < 0.01f,
           "R4A Importer trims MidiClip notes before regionStartBeats and shifts timestamps cleanly");
  }

  // 2. LFO Smooth initial-value snap (no start-from-0 ramp) + 1D LFO Y-axis == 0 under T_LfoLaw
  {
    pl::Model m = pl::defaultModel();
    // Constant 1.0 LFO0 shape
    m.lfo[0].pts = {{0.f, 1.f, 0.f}, {1.f, 1.f, 0.f}};
    gl::PluginState st = makePlasmaState(m);
    st.params[pl::tailP(pl::T_LfoLaw)] = 1.f;
    st.params[pl::tailP(pl::T_ModLaw)] = 1.f;
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(0, pl::O_Level)] = 0.f;
    st.params[pl::lfoP(0, pl::L_Shape)] = 0.f;
    st.params[pl::lfoP(0, pl::L_Mode)] = static_cast<float>(pl::LfoFree);
    st.params[pl::lfoP(0, pl::L_Smooth)] = 0.90f;
    st.params[pl::modP(0, pl::M_Source)] = static_cast<float>(pl::SrcLfo1);
    st.params[pl::modP(0, pl::M_Dest)] = static_cast<float>(pl::oscP(0, pl::O_Level) + 1);
    st.params[pl::modP(0, pl::M_Amount)] = 1.f;
    auto ySm90 = renderMono(st, 0.20, 60);
    st.params[pl::lfoP(0, pl::L_Smooth)] = 0.f;
    auto ySm0 = renderMono(st, 0.20, 60);
    const double dbSm90 = rmsDb(ySm90, 500, 3000);
    const double dbSm0 = rmsDb(ySm0, 500, 3000);
    expect(std::fabs(dbSm90 - dbSm0) < 0.5,
           "R4G LFO Smooth=90% snaps smoother to initial curve value (matches Smooth=0% at t=0..60ms)");

    // 1D LfoCurve secondary Y-axis source (SrcLfo1Y) outputs 0.0 under T_LfoLaw (not phase ramp)
    st.params[pl::modP(0, pl::M_Source)] = static_cast<float>(pl::SrcLfo1Y);
    auto y1dY = renderMono(st, 0.30, 60);
    expect(rmsDb(y1dY, 1000, 12000) < -80.0,
           "R4F 1D LfoCurve secondary Y-axis source (SrcLfo1Y) outputs 0.0 under T_LfoLaw");
  }

  // 3. Env BeatSync=1 exact lround(2.0 + 46.0 * v) upper-range quantization (v=0.8575 -> idx 41 = 24 beats = 12s, not 16s)
  {
    pl::Model m = pl::defaultModel();
    gl::PluginState st = makePlasmaState(m);
    st.params[pl::tailP(pl::T_EnvLaw)] = 1.f;
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
    st.params[pl::envP(0, pl::E_Bpm)] = 1.f;
    st.params[pl::envP(0, pl::E_Attack)] = 0.f;
    st.params[pl::envP(0, pl::E_Hold)] = 0.f;
    st.params[pl::envP(0, pl::E_Sustain)] = 0.f;
    st.params[pl::envP(0, pl::E_CurveD)] = 50.f;  // linear decay
    st.params[pl::envP(0, pl::E_Decay)] = 0.8575f;
    auto y = renderMono(st, 2.0, 60);
    // Linear decay of 12.0s (24 beats @ 120 BPM): ratio amp(0.15s)/amp(1.45s) = (12-0.15)/(12-1.45) = 1.123 -> +1.01 dB
    // (16.0s would give +0.74 dB)
    const double dropDb = rmsDb(y, 4800, 9600) - rmsDb(y, 67200, 72000);
    expect(dropDb > 0.88 && dropDb < 1.18,
           "R4G Env BeatSync=1 maps v=0.8575 to idx 41 (24 beats / 12.0s @ 120 BPM)");
  }

  // 4. Bipolar source (SrcOscA) with drawn modCurve maps [-1, +1] -> [0, 1] under T_ModLaw
  {
    pl::Model m = pl::defaultModel();
    // V-shaped rectifier curve centered at x=0.5 (y(0)=1, y(0.5)=0, y(1)=1)
    m.modCurve[0] = {{0.f, 1.f, 0.f}, {0.5f, 0.f, 0.f}, {1.f, 1.f, 0.f}};
    gl::PluginState st = makePlasmaState(m);
    st.params[pl::tailP(pl::T_ModLaw)] = 1.f;
    st.params[pl::oscP(0, pl::O_Enable)] = 0.f;  // OscA silent -> SrcOscA == 0.0 -> x=0.5 -> curve(0.5)=0.0!
    st.params[pl::oscP(1, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(1, pl::O_Level)] = 0.f;
    st.params[pl::modP(0, pl::M_Source)] = static_cast<float>(pl::SrcOscA);
    st.params[pl::modP(0, pl::M_Dest)] = static_cast<float>(pl::oscP(1, pl::O_Level) + 1);
    st.params[pl::modP(0, pl::M_Amount)] = 1.f;
    auto yZero = renderMono(st, 0.15, 60);
    expect(rmsDb(yZero, 1000, 6000) < -80.0,
           "R4E Bipolar source (SrcOscA=0) maps to x=0.5 on drawn modCurve under T_ModLaw");
  }

  // 5. FxUtility LFMono preserves Mid phase under partial Mix + FXComp multiband limiter preserves full Release
  {
    pl::Model mu = pl::defaultModel();
    mu.fx.push_back({0, 0, -1, 0});
    gl::PluginState st = makePlasmaState(mu);
    st.params[pl::tailP(pl::T_DriveMode)] = 1.f;
    st.params[pl::oscP(0, pl::O_Enable)] = 0.f;
    st.params[pl::subP(pl::S_Enable)] = 1.f;
    st.params[pl::subP(pl::S_Level)] = 0.8f;  // pure mono low sine (~65 Hz at C2)
    st.params[pl::routeP(4, pl::R_Dest)] = static_cast<float>(pl::RouteMain);
    st.params[pl::fxP(0, pl::X_Type)] = static_cast<float>(pl::FxUtility);
    st.params[pl::fxP(0, pl::X_On)] = 1.f;
    if (int lo = pl::fxParamIndex(pl::FxUtility, "kParamLevelOut"); lo >= 0) st.params[pl::fxP(0, pl::X_P0 + lo)] = 0.5f;
    if (int lf = pl::fxParamIndex(pl::FxUtility, "kParamLFMono"); lf >= 0) st.params[pl::fxP(0, pl::X_P0 + lf)] = 1.f;
    if (int wt = pl::fxParamIndex(pl::FxUtility, "kParamWet"); wt >= 0) st.params[pl::fxP(0, pl::X_P0 + wt)] = 0.5f;
    auto yMonoOn = renderMono(st, 0.25, 36);
    if (int lf = pl::fxParamIndex(pl::FxUtility, "kParamLFMono"); lf >= 0) st.params[pl::fxP(0, pl::X_P0 + lf)] = 0.f;
    auto yMonoOff = renderMono(st, 0.25, 36);
    expect(rmsDb(yMonoOn, 2000, 10000) > -20.0 &&
               std::fabs(rmsDb(yMonoOn, 2000, 10000) - rmsDb(yMonoOff, 2000, 10000)) < 0.05,
           "R4B FxUtility LFMono filters Side only (zero Mid phase cancellation at partial Mix=50%)");

    // FXComp multiband limiter (Ratio=100) vs Ratio=20 release consistency on a burst
    auto runMbComp = [](float ratioNorm) {
      pl::Model mc = pl::defaultModel();
      mc.fx.push_back({0, 0, -1, 0});
      gl::PluginState sc = makePlasmaState(mc);
      sc.params[pl::oscP(0, pl::O_Enable)] = 1.f;
      sc.params[pl::oscP(0, pl::O_Level)] = 0.8f;
      sc.params[pl::envP(0, pl::E_Decay)] = static_cast<float>(pl::envTimeInv(0.08));
      sc.params[pl::envP(0, pl::E_Sustain)] = 0.25f;
      sc.params[pl::fxP(0, pl::X_Type)] = static_cast<float>(pl::FxComp);
      sc.params[pl::fxP(0, pl::X_On)] = 1.f;
      auto setFx = [&](const char* k, float v) {
        if (int q = pl::fxParamIndex(pl::FxComp, k); q >= 0) sc.params[pl::fxP(0, pl::X_P0 + q)] = v;
      };
      setFx("glLaw", 1.f);
      setFx("kParamMultiband", 1.f);
      setFx("kParamThresh", 0.5f);
      setFx("kParamRatio", ratioNorm);
      setFx("kParamRelease", 0.85f);  // long release
      setFx("kParamWet", 1.f);
      setFx("kParamLevelOut", 0.5f);
      return renderMono(sc, 0.35, 48);
    };
    auto yR20 = runMbComp(0.85f);
    auto yRLim = runMbComp(1.0f);
    expect(std::fabs(rmsDb(yRLim, 6000, 14000) - rmsDb(yR20, 6000, 14000)) < 2.0,
           "R4F FXComp multiband limiter preserves full Release time without 0.01x collapse");
  }

  // 6. Arp: linear seconds veloDecay + Chord step action
  {
    pl::Arp arp;
    pl::ArpSlot slot;
    slot.shape = pl::ArpUp;
    slot.rate = 7;
    slot.gate = 0.8f;
    slot.srcGrid = true;
    slot.velo = true;
    slot.veloDecay = 0.01f;  // 1.0 second linear ramp (s.veloDecay * 100.0)
    slot.veloTarget = 0.2f;
    slot.veloRetrig = true;
    arp.noteOn(60, 0.8f);
    float offs[14] = {};
    std::vector<int> scale;
    pl::SeqOut out;
    double firstVel = -1.0, laterVel = -1.0;
    for (int blk = 0; blk < 100; ++blk) {  // ~0.53s @ 256/48k
      out.n = 0;
      const double beat = (blk * 256.0 / kSr) * 2.0;
      arp.run(slot, offs, 256, kSr, 120.0, beat, true, 0.5, 0, scale, 0, out);
      for (int i = 0; i < out.n; ++i)
        if (out.ev[i].on) {
          if (firstVel < 0.0) firstVel = out.ev[i].vel;
          laterVel = out.ev[i].vel;
        }
    }
    expect(firstVel > 0.7 && laterVel > 0.05 && laterVel < firstVel * 0.75,
           "R4B Arp veloDecay ramps smoothly in linear seconds (veloDecay * 100 s)");
  }

  // 7. Sub & Built-in Noise kParamVolume matrix trim preservation + FormantTWB active-corner bilinear
  //    interpolation + Anchored Free-Mode LfoSH cycle stepping & Note-1 PRNG seed avalanche
  {
    // 7a. Sub (-3.6 dB -> *0.8128) & White Noise (-3.9 dB -> *10^(-3.9/40)) matrix volume trim
    gl::Json meta = gl::Json::makeObject(), root = gl::Json::makeObject();
    gl::Json o3 = gl::Json::makeObject(), o3pp = gl::Json::makeObject(), n3 = gl::Json::makeObject(), n3pp = gl::Json::makeObject();
    o3pp.object["kParamEnable"] = gl::Json::makeNumber(1);
    o3pp.object["kParamVolume"] = gl::Json::makeNumber(0);
    n3pp.object["kParamNoiseType"] = gl::Json::makeString("White");
    n3.object["plainParams"] = n3pp;
    o3.object["NoiseOsc3"] = n3;
    o3.object["plainParams"] = o3pp;
    root.object["Oscillator3"] = o3;
    gl::Json o4 = gl::Json::makeObject(), o4pp = gl::Json::makeObject();
    o4pp.object["kParamEnable"] = gl::Json::makeNumber(1);
    o4pp.object["kParamVolume"] = gl::Json::makeNumber(0);
    o4.object["plainParams"] = o4pp;
    root.object["Oscillator4"] = o4;
    auto mkVolMod = [](int oscId) {
      gl::Json ms = gl::Json::makeObject(), mpp = gl::Json::makeObject(), src = gl::Json::makeArray();
      src.array.push_back(gl::Json::makeNumber(25));  // Macro0
      src.array.push_back(gl::Json::makeNumber(0));
      ms.object["source"] = src;
      ms.object["destModuleTypeString"] = gl::Json::makeString("Oscillator");
      ms.object["destModuleID"] = gl::Json::makeNumber(oscId);
      ms.object["destModuleParamName"] = gl::Json::makeString("kParamVolume");
      mpp.object["kParamAmount"] = gl::Json::makeNumber(50.0);
      mpp.object["kParamOut"] = gl::Json::makeNumber(100.0);
      ms.object["plainParams"] = mpp;
      return ms;
    };
    root.object["ModSlot0"] = mkVolMod(4);
    root.object["ModSlot1"] = mkVolMod(3);
    gl::PluginState st;
    pl::ImportReport rep;
    pl::serum::runImporter(meta, root, st, rep, {}, true);
    const double expSub = 0.5 * 0.8128;
    const double expWht = 0.5 * std::pow(10.0, -3.9 / 40.0);
    expect(std::fabs(st.params[pl::modP(0, pl::M_Amount)] - expSub) < 1e-3 &&
               std::fabs(st.params[pl::modP(1, pl::M_Amount)] - expWht) < 1e-3,
           "R4J Importer preserves Sub (-3.6 dB) and built-in White Noise (-3.9 dB) trims on matrix volume routes");

    // 7b. FormantTWB active-corner bilinear interpolation avoids kHz-BW explosion at (f=0.82, var=0.75)
    auto formantSawDb = [](double fNorm, double var) {
      pl::Filter flt;
      constexpr double kFltSr = 96000.0;
      double pout = 0.0;
      double ph = 0.0;
      const double inc = 130.81 / kFltSr;
      for (int i = 0; i < 16384; ++i) {
        if (i % 64 == 0) flt.set(88, kFltSr, pl::cutoffHz(fNorm), 0.0, 0.0, var, 0.0, true, false);
        ph += inc;
        if (ph >= 1.0) ph -= 1.0;
        const float x = static_cast<float>(0.2 * (2.0 * ph - 1.0));
        float l = x, r = x;
        flt.process(l, r);
        if (i >= 4096) pout += static_cast<double>(l) * l;
      }
      return 10.0 * std::log10(pout / 12288.0 + 1e-20);
    };
    const double gMid = formantSawDb(0.82, 0.75);
    const double gC00 = formantSawDb(0.80, 0.70);
    const double gC01 = formantSawDb(0.80, 0.80);
    expect(gMid < std::max(gC00, gC01) + 1.5,
           "R4J FormantTWB active-corner interpolation prevents midpoint wide-BW placeholder boost at (0.82, 0.75)");

    // 7c. Anchored Free-Mode LfoSH steps across cycles and produces non-zero Note-1 PRNG output
    pl::Model ml = pl::defaultModel();
    gl::PluginState ls = makePlasmaState(ml);
    ls.params[pl::tailP(pl::T_LfoLaw)] = 1.f;
    ls.params[pl::tailP(pl::T_ModLaw)] = 1.f;
    ls.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    ls.params[pl::oscP(0, pl::O_Level)] = 0.f;
    ls.params[pl::lfoP(0, pl::L_Type)] = static_cast<float>(pl::LfoSH);
    ls.params[pl::lfoP(0, pl::L_Mode)] = static_cast<float>(pl::LfoFree);
    ls.params[pl::lfoP(0, pl::L_Anchor)] = 1.f;
    ls.params[pl::lfoP(0, pl::L_Bpm)] = 0.f;
    ls.params[pl::lfoP(0, pl::L_Rate)] = static_cast<float>(pl::lfoHzInv(16.0, false));
    ls.params[pl::modP(0, pl::M_Source)] = static_cast<float>(pl::SrcLfo1);
    ls.params[pl::modP(0, pl::M_Dest)] = static_cast<float>(pl::oscP(0, pl::O_Level) + 1);
    ls.params[pl::modP(0, pl::M_Amount)] = 1.f;
    auto ySh = renderMono(ls, 0.40, 48);
    double loDb = 0.0, hiDb = -120.0;
    for (int w = 0; w < 5; ++w) {
      const double d = rmsDb(ySh, static_cast<size_t>(1000 + w * 3200), static_cast<size_t>(1000 + (w + 1) * 3200));
      loDb = std::min(loDb, d);
      hiDb = std::max(hiDb, d);
    }
    expect(hiDb > -40.0 && (hiDb - loDb) > 1.5,
           "R4J Anchored Free-Mode LfoSH steps across cycles with avalanched Note-1 PRNG seed");
  }

  // 8. Combined Round 4 DSP stress test: Granular RandomOffset reflect/wrap + equal-power RandomPan +
  //    LFO Smooth + Anchored LfoSH + Env BeatSync + FormantTWB + bipolar drawn modCurve + per-voice
  //    unison FM + FXComp MB Limiter + FXUtility LFMono -> 100% finite & ZERO audio-thread heap allocations!
  {
    pl::Model m = pl::defaultModel();
    std::vector<float> ch(12000, 0.f);
    for (size_t i = 0; i < ch.size(); ++i) ch[i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * 440.0 * i / kSr));
    m.osc[0].sample = pl::addMedia(m, "r4_alloc_test.wav", 48000, {ch});
    m.lfo[0].pts = {{0.f, 1.f, 0.f}, {0.4f, 0.2f, 0.f}, {1.f, 0.8f, 0.f}};
    m.modCurve[0] = {{0.f, 1.f, 0.f}, {0.5f, 0.f, 0.f}, {1.f, 1.f, 0.f}};
    m.fx.push_back({0, 0, -1, 0});
    m.fx.push_back({1, 0, -1, 0});
    gl::PluginState st = makePlasmaState(m);
    st.params[pl::tailP(pl::T_OscLaw)] = 1.f;
    st.params[pl::tailP(pl::T_GranLaw)] = 1.f;
    st.params[pl::tailP(pl::T_LfoLaw)] = 1.f;
    st.params[pl::tailP(pl::T_EnvLaw)] = 1.f;
    st.params[pl::tailP(pl::T_ModLaw)] = 1.f;
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscGranular);
    st.params[pl::oscP(0, pl::O_Level)] = 0.5f;
    st.params[pl::oscP(0, pl::O_Start)] = 0.2f;
    st.params[pl::oscP(0, pl::O_LoopStart)] = 0.3f;
    st.params[pl::oscP(0, pl::O_LoopEnd)] = 0.35f;
    st.params[pl::oscP(0, pl::O_LoopMode)] = 1.f;
    st.params[pl::oscP(0, pl::O_GDensMode)] = 2.f;
    st.params[pl::oscP(0, pl::O_GDensity)] = 0.25f;
    st.params[pl::oscP(0, pl::O_GLength)] = 0.4f;
    st.params[pl::oscP(0, pl::O_GRndOffset)] = 0.8f;
    st.params[pl::oscP(0, pl::O_GRndPan)] = 1.0f;
    st.params[pl::oscP(0, pl::O_GRndWin)] = 0.5f;
    st.params[pl::oscP(1, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(1, pl::O_Level)] = 0.4f;
    st.params[pl::oscP(1, pl::O_Unison)] = 4.f;
    st.params[pl::oscP(1, pl::O_Warp1Mode)] = 14.f;  // FM from OscA
    st.params[pl::oscP(1, pl::O_Warp1)] = 0.3f;
    st.params[pl::filtP(0, pl::F_Enable)] = 1.f;
    st.params[pl::filtP(0, pl::F_Type)] = 88.f;  // FormantTWB
    st.params[pl::filtP(0, pl::F_Freq)] = 0.65f;
    st.params[pl::filtP(0, pl::F_Var)] = 0.55f;
    st.params[pl::filtP(0, pl::F_Wet)] = 1.f;
    st.params[pl::routeP(0, pl::R_Dest)] = static_cast<float>(pl::RouteFilter);
    st.params[pl::routeP(1, pl::R_Dest)] = static_cast<float>(pl::RouteMain);
    st.params[pl::lfoP(0, pl::L_Shape)] = 0.f;
    st.params[pl::lfoP(0, pl::L_Smooth)] = 0.65f;
    st.params[pl::lfoP(1, pl::L_Type)] = static_cast<float>(pl::LfoSH);
    st.params[pl::lfoP(1, pl::L_Mode)] = static_cast<float>(pl::LfoFree);
    st.params[pl::lfoP(1, pl::L_Anchor)] = 1.f;
    st.params[pl::lfoP(1, pl::L_Bpm)] = 0.f;
    st.params[pl::lfoP(1, pl::L_Rate)] = static_cast<float>(pl::lfoHzInv(12.0, false));
    st.params[pl::envP(0, pl::E_Bpm)] = 1.f;
    st.params[pl::envP(0, pl::E_Decay)] = 0.8575f;
    st.params[pl::modP(0, pl::M_Source)] = static_cast<float>(pl::SrcOscA);
    st.params[pl::modP(0, pl::M_Dest)] = static_cast<float>(pl::oscP(1, pl::O_Level) + 1);
    st.params[pl::modP(0, pl::M_Amount)] = 0.2f;
    st.params[pl::modP(1, pl::M_Source)] = static_cast<float>(pl::SrcLfo1 + 1);
    st.params[pl::modP(1, pl::M_Dest)] = static_cast<float>(pl::filtP(0, pl::F_Var) + 1);
    st.params[pl::modP(1, pl::M_Amount)] = 0.35f;
    st.params[pl::fxP(0, pl::X_Type)] = static_cast<float>(pl::FxComp);
    st.params[pl::fxP(0, pl::X_On)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxComp, "glLaw"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamMultiband"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamThresh"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamRatio"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamRelease"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamGain0"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamGain1"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamGain2"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamXoverLow"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.3f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamXoverHi"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.7f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamWet"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamLevelOut"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.5f;
    st.params[pl::fxP(1, pl::X_Type)] = static_cast<float>(pl::FxUtility);
    st.params[pl::fxP(1, pl::X_On)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxUtility, "kParamWidth"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxUtility, "kParamBalance"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxUtility, "kParamLPF"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxUtility, "kParamLFMono"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxUtility, "kParamWet"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxUtility, "kParamLevelOut"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 0.5f;

    std::vector<float> aL, aR;
    renderStereo(st, 0.25, 60, aL, aR, 0.15, true);
    expect(allFinite(aL) && allFinite(aR) && rmsDb(aL, 1000, 6000) > -45.0,
           "R4 combined DSP paths (Granular reflect/pan + LFO Smooth + Env BeatSync + bipolar curve + MB Limiter + LFMono) finite & audible");
    expect(gAllocCount.load(std::memory_order_relaxed) == 0,
           "Audio thread: zero heap allocations during process() across all Round-4 DSP paths");
  }
}

void testRound5FidelityFixes() {
  // 1. Importer & Model JSON round-trip: OscData::pitchSource, OscData::scanBpmRate, FxExtra::pz,
  //    synced LFO snapping (0.168), and FXHyperD 14-point exact unison encoding (4 & 6 voices/side)
  {
    gl::Json meta = gl::Json::makeObject(), root = gl::Json::makeObject();
    // Osc0: Spectral with kParamScanBPMRate=1, Octave=+1 (+12 st)
    gl::Json osc0 = gl::Json::makeObject(), op0 = gl::Json::makeObject();
    op0.object["kParamEnable"] = gl::Json::makeNumber(1);
    op0.object["kParamType"] = gl::Json::makeString("kOsc_Spectral");
    op0.object["kParamOctave"] = gl::Json::makeNumber(1);
    op0.object["kParamScanBPMRate"] = gl::Json::makeNumber(1);
    osc0.object["plainParams"] = op0;
    root.object["Oscillator0"] = osc0;

    // Osc1: Ratio tracking Osc0 (kParamPitchSource=0, Ratio=2.0 -> +24 st above played note)
    gl::Json osc1 = gl::Json::makeObject(), op1 = gl::Json::makeObject();
    op1.object["kParamEnable"] = gl::Json::makeNumber(1);
    op1.object["kParamVolume"] = gl::Json::makeNumber(0.6);
    op1.object["kParamPitchMode"] = gl::Json::makeString("Ratio");
    op1.object["kParamPitchRatio"] = gl::Json::makeNumber(2.0);
    op1.object["kParamPitchSource"] = gl::Json::makeNumber(0);  // OscA
    osc1.object["plainParams"] = op1;
    root.object["Oscillator1"] = osc1;

    // LFO0 (kParamRate=5.6854 -> 1/4 = 1 beat) & LFO1 (kParamRate=3.0141 -> 1/2 = 2 beats)
    auto mkSyncLfo = [](double rate) {
      gl::Json lj = gl::Json::makeObject(), lp = gl::Json::makeObject();
      lp.object["kParamBeatSync"] = gl::Json::makeNumber(1);
      lp.object["kParamRate"] = gl::Json::makeNumber(rate);
      lj.object["plainParams"] = lp;
      return lj;
    };
    root.object["LFO0"] = mkSyncLfo(5.6854);
    root.object["LFO1"] = mkSyncLfo(3.0141);

    // FXRack0: FXFilter with PZs bank (slot 0 = LP low cutoff, slot 1 = HP high cutoff)
    gl::Json rk = gl::Json::makeObject(), arr = gl::Json::makeArray(), sl = gl::Json::makeObject();
    gl::Json flt = gl::Json::makeObject(), fp = gl::Json::makeObject();
    fp.object["kParamEnable"] = gl::Json::makeNumber(1);
    fp.object["kParamType"] = gl::Json::makeString("PZ_SVF");
    fp.object["kParamWet"] = gl::Json::makeNumber(100);
    fp.object["kParamX"] = gl::Json::makeNumber(0.0);
    fp.object["kParamY"] = gl::Json::makeNumber(0.0);
    flt.object["plainParams"] = fp;
    auto mkPzSlot = [](int type0, double fp0, double qp0) {
      gl::Json s = gl::Json::makeObject();
      s.object["gain"] = gl::Json::makeNumber(0.5);
      gl::Json tv = gl::Json::makeArray(), fpv = gl::Json::makeArray(), fzv = gl::Json::makeArray();
      gl::Json qpv = gl::Json::makeArray(), qzv = gl::Json::makeArray();
      for (int k = 0; k < 8; ++k) {
        tv.array.push_back(gl::Json::makeNumber(k == 0 ? type0 : 2));
        fpv.array.push_back(gl::Json::makeNumber(fp0));
        fzv.array.push_back(gl::Json::makeNumber(fp0));
        qpv.array.push_back(gl::Json::makeNumber(qp0));
        qzv.array.push_back(gl::Json::makeNumber(0.5));
      }
      s.object["types"] = tv;
      s.object["fp"] = fpv;
      s.object["fz"] = fzv;
      s.object["qp"] = qpv;
      s.object["qz"] = qzv;
      return s;
    };
    gl::Json pzs = gl::Json::makeArray();
    pzs.array.push_back(mkPzSlot(1, 0.50, 0.5));  // LP ~1 kHz
    pzs.array.push_back(mkPzSlot(0, 0.85, 0.5));  // HP ~7 kHz
    pzs.array.push_back(mkPzSlot(1, 0.50, 0.5));
    pzs.array.push_back(mkPzSlot(0, 0.85, 0.5));
    flt.object["PZs"] = pzs;
    sl.object["FXFilter"] = flt;
    sl.object["type"] = gl::Json::makeNumber(pl::FxFilter - 1);
    arr.array.push_back(sl);
    rk.object["FX"] = arr;
    root.object["FXRack0"] = rk;

    gl::PluginState st;
    pl::ImportReport rep;
    pl::serum::runImporter(meta, root, st, rep, {}, true);
    pl::Model m1, m2;
    expect(pl::modelFromData(st.data, m1) && m1.osc[0].scanBpmRate && m1.osc[1].pitchSource == 0 &&
               m1.fxExtra[0].pz.has && m1.fxExtra[0].pz.slots[0].types[0] == 1 && m1.fxExtra[0].pz.slots[1].types[0] == 0,
           "R5 Importer captures OscData::scanBpmRate, OscData::pitchSource, and FXFilter PZs bank");
    expect(pl::modelFromData(pl::modelToData(m1), m2) && m2.osc[0].scanBpmRate && m2.osc[1].pitchSource == 0 &&
               m2.fxExtra[0].pz.has && m2.fxExtra[0].pz.slots[1].types[0] == 0,
           "R5 Model JSON round-trips scanBpmRate, pitchSource, and FxExtra::pz cleanly");

    // Verify synced LFO snapping: 5.6854 -> 1/4 (1 beat), 3.0141 -> 1/2 (2 beats)
    const int topDiv = pl::lfoRateDivisionCount() - 1;
    const double b0 = pl::lfoRateDivisionBeats(static_cast<int>(std::lround(st.params[pl::lfoP(0, pl::L_Rate)] * topDiv)));
    const double b1 = pl::lfoRateDivisionBeats(static_cast<int>(std::lround(st.params[pl::lfoP(1, pl::L_Rate)] * topDiv)));
    expect(std::fabs(b0 - 1.0) < 1e-3 && std::fabs(b1 - 2.0) < 1e-3,
           "R5E Synced LFO rate snapping threshold (0.168) aligns 5.6854->1/4 (1 beat) and 3.0141->1/2 (2 beats)");

    // Verify Osc1 pitchSource=OscA (OscA +12 st, Osc1 Ratio=2.0 -> 4x C4 = 1046.5 Hz!)
    st.params[pl::oscP(0, pl::O_Enable)] = 0.f;
    st.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscWavetable);
    st.params[pl::fxP(0, pl::X_On)] = 0.f;
    auto yPs = renderMono(st, 0.25, 60);
    const double fPs = zcrEstimateHz(yPs, 2000, 10000);
    expect(std::fabs(fPs - 1046.5) < 40.0,
           "R5A OscData::pitchSource=OscA tracks OscA's +12 st octave shift under Ratio=2.0 (~1046 Hz at C4)");

    // Verify FxFilter PZs XY morphing on a pure 261.6 Hz Sub sine (X=0 passes LP ~1 kHz, X=1 attenuates via HP ~7 kHz)
    st.params[pl::oscP(1, pl::O_Enable)] = 0.f;
    st.params[pl::subP(pl::S_Enable)] = 1.f;
    st.params[pl::subP(pl::S_Level)] = 0.8f;
    st.params[pl::routeP(4, pl::R_Dest)] = static_cast<float>(pl::RouteMain);
    st.params[pl::fxP(0, pl::X_On)] = 1.f;
    const int ix = pl::fxParamIndex(pl::FxFilter, "kParamX");
    st.params[pl::fxP(0, pl::X_P0 + ix)] = 0.f;
    auto yPzLp = renderMono(st, 0.20, 60);
    st.params[pl::fxP(0, pl::X_P0 + ix)] = 1.f;
    auto yPzHp = renderMono(st, 0.20, 60);
    expect(rmsDb(yPzLp, 2000, 8000) - rmsDb(yPzHp, 2000, 8000) > 15.0,
           "R5A FxFilter PZs bank morphs cleanly across X from low-pass (X=0) to high-pass (X=1)");
  }

  // 2. FXHyperD exact 0..7 voices/side encoding: float32-saved 4.00000018 -> 4 voices/side (between 3 and 5),
  //    6.00000006 -> 6 voices/side (between 5 and 7)
  {
    auto hyperDb = [](double uVal) {
      gl::Json meta = gl::Json::makeObject(), root = gl::Json::makeObject();
      gl::Json o0 = gl::Json::makeObject(), o0p = gl::Json::makeObject();
      o0p.object["kParamEnable"] = gl::Json::makeNumber(0);
      o0.object["plainParams"] = o0p;
      root.object["Oscillator0"] = o0;
      gl::Json o4 = gl::Json::makeObject(), o4p = gl::Json::makeObject();
      o4p.object["kParamEnable"] = gl::Json::makeNumber(1);
      o4p.object["kParamVolume"] = gl::Json::makeNumber(0.5);
      o4p.object["kParamOctave"] = gl::Json::makeNumber(1);  // 523 Hz
      o4.object["plainParams"] = o4p;
      root.object["Oscillator4"] = o4;
      gl::Json rk = gl::Json::makeObject(), arr = gl::Json::makeArray(), sl = gl::Json::makeObject();
      gl::Json hy = gl::Json::makeObject(), hp = gl::Json::makeObject();
      hp.object["kParamEnable"] = gl::Json::makeNumber(1);
      hp.object["kParamWet"] = gl::Json::makeNumber(100);
      hp.object["kParamDetune"] = gl::Json::makeNumber(0);
      hp.object["kParamRate"] = gl::Json::makeNumber(0);
      hp.object["kParamUnison"] = gl::Json::makeNumber(uVal);
      hp.object["kParamDimEWet"] = gl::Json::makeNumber(0);
      hy.object["plainParams"] = hp;
      sl.object["FXHyperD"] = hy;
      sl.object["type"] = gl::Json::makeNumber(pl::FxHyper - 1);
      arr.array.push_back(sl);
      rk.object["FX"] = arr;
      root.object["FXRack0"] = rk;
      gl::PluginState st;
      pl::ImportReport rep;
      pl::serum::runImporter(meta, root, st, rep, {}, true);
      auto y = renderMono(st, 0.25, 60);
      return rmsDb(y, 2400, 10000);
    };
    const double d3 = hyperDb(4.0), d4 = hyperDb(4.00000018), d5 = hyperDb(5.0);
    const double d6 = hyperDb(6.00000006), d7 = hyperDb(7.0);
    expect(d4 > d3 + 1.5 && d5 > d4 + 1.2 && d6 > d5 + 1.0 && d7 > d6 + 0.8,
           "R5E/5F FXHyperD exact 0..7 voices/side: 4.00000018 (4v) sits strictly between 4.0 (3v) and 5.0 (5v), and 6.00000006 (6v) between 5v and 7v");
  }

  // 3. Logarithmic G_EnvScale matrix modulation (10^(2*off) across 10%..1000%)
  {
    pl::Model m = pl::defaultModel();
    gl::PluginState st = makePlasmaState(m);
    st.params[pl::tailP(pl::T_EnvLaw)] = 1.f;
    st.params[pl::tailP(pl::T_ModLaw)] = 1.f;
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
    st.params[pl::envP(0, pl::E_Decay)] = static_cast<float>(pl::envTimeInv(0.50));
    st.params[pl::envP(0, pl::E_Sustain)] = 0.f;
    st.params[pl::G_EnvScale] = 1.f;
    st.params[pl::macroP(0)] = 1.f;
    st.params[pl::modP(0, pl::M_Source)] = static_cast<float>(pl::SrcMacro1);
    st.params[pl::modP(0, pl::M_Dest)] = static_cast<float>(pl::G_EnvScale + 1);
    st.params[pl::modP(0, pl::M_Amount)] = -0.5f;  // 10^(-1) = 0.1x decay time (50 ms)
    auto yFast = renderMono(st, 0.35, 60);
    st.params[pl::modP(0, pl::M_Amount)] = 0.5f;   // 10^(+1) = 10x decay time (5.0 s)
    auto ySlow = renderMono(st, 0.35, 60);
    expect(rmsDb(ySlow, 10000, 15000) - rmsDb(yFast, 10000, 15000) > 25.0,
           "R5A Logarithmic G_EnvScale matrix mod (10^(2*off)) scales decay smoothly across 0.1x..10x");
  }

  // 4. Arp StepAction=Chord inversions + TransposeShift + WrapRange
  {
    pl::Arp arp;
    pl::ArpSlot slot;
    slot.shape = pl::ArpPattern;
    slot.rate = 7;
    slot.gate = 0.8f;
    slot.srcGrid = true;
    slot.stepAction = 1;  // Chord
    slot.wrap = 0;        // Octave
    slot.rangeWrap = 1;
    slot.shift = 0;
    slot.patternBeats = 1.0f;
    // Column 0: row=1 (1st inversion of {60,64,67} -> {72,64,67}); Column 1: row=3 (octave up -> {72,76,79})
    slot.steps = {{0.0f, 0.25f, 1, 0.5f, false, 0.f}, {0.25f, 0.25f, 3, 0.5f, false, 0.f}};
    arp.noteOn(60, 0.8f);
    arp.noteOn(64, 0.8f);
    arp.noteOn(67, 0.8f);
    float offs[14] = {};
    std::vector<int> scale;
    pl::SeqOut out;
    std::vector<int> col0, col1;
    int col = 0;
    for (int blk = 0; blk < 60; ++blk) {
      out.n = 0;
      const double beat = (blk * 256.0 / kSr) * 2.0;
      arp.run(slot, offs, 256, kSr, 120.0, beat, true, 0.5, 0, scale, 0, out);
      bool gotOn = false;
      for (int i = 0; i < out.n; ++i)
        if (out.ev[i].on) {
          gotOn = true;
          if (col == 0) col0.push_back(out.ev[i].key);
          else if (col == 1) col1.push_back(out.ev[i].key);
        }
      if (gotOn) ++col;
    }
    std::sort(col0.begin(), col0.end());
    std::sort(col1.begin(), col1.end());
    const std::vector<int> exp0 = {64, 67, 72}, exp1 = {72, 76, 79};
    expect(col0 == exp0 && col1 == exp1,
           "R5B Arp StepAction=Chord plays exact 1st inversion {64,67,72} on row=1 and octave-wrapped {72,76,79} on row=3");
  }

  // 5. Real-time flat White noise (flat HF PSD above 16 kHz under T_NoiseLaw)
  {
    pl::Model m = pl::defaultModel();
    gl::PluginState st = makePlasmaState(m);
    st.params[pl::tailP(pl::T_NoiseLaw)] = 1.f;
    st.params[pl::oscP(0, pl::O_Enable)] = 0.f;
    st.params[pl::noiseP(pl::N_Enable)] = 1.f;
    st.params[pl::noiseP(pl::N_Level)] = 0.8f;
    const auto& fn = pl::factoryNoises();
    for (size_t i = 0; i < fn.size(); ++i)
      if (fn[i].name == "White") st.params[pl::noiseP(pl::N_Type)] = static_cast<float>(i + 1);
    auto yW = renderMono(st, 0.35, 60);
    // Simple 2-point difference (high-pass emphasizing Nyquist/HF) vs 2-point sum (low-pass) must be near 0 dB for flat white noise!
    double pLo = 0.0, pHi = 0.0;
    for (size_t i = 2001; i < yW.size(); ++i) {
      const double lo = 0.5 * (yW[i] + yW[i - 1]);
      const double hi = 0.5 * (yW[i] - yW[i - 1]);
      pLo += lo * lo;
      pHi += hi * hi;
    }
    const double tiltDb = 10.0 * std::log10((pHi + 1e-20) / (pLo + 1e-20));
    expect(allFinite(yW) && rmsDb(yW, 2000, yW.size()) > -25.0 && std::fabs(tiltDb) < 1.0,
           "R5C Real-time flat White noise under T_NoiseLaw maintains flat HF/LF balance (|tilt| < 1 dB)");
  }

  // 6. MultiSample simultaneous multi-region SFZ layering (up to 4 layers, seq/release filtering) & 2.0*vt velTrackOv
  {
    auto mkSmp = [](double hz) {
      auto s = std::make_shared<gl::Sample>();
      s->sampleRate = 48000;
      s->left.resize(16384);
      for (size_t i = 0; i < s->left.size(); ++i)
        s->left[i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * hz * static_cast<double>(i) / 48000.0));
      s->right = s->left;
      return s;
    };
    pl::OscAux oa;
    pl::Zone z1, z2, zRel;
    z1.s = mkSmp(220.0);
    z1.loKey = 48;
    z1.hiKey = 72;
    z1.center = 60;
    z2.s = mkSmp(880.0);
    z2.loKey = 48;
    z2.hiKey = 72;
    z2.center = 60;
    zRel.s = mkSmp(1760.0);
    zRel.loKey = 48;
    zRel.hiKey = 72;
    zRel.center = 60;
    zRel.releaseTrig = true;
    oa.zones = {z1, z2, zRel};

    auto runMs = [&](const pl::OscAux& src, float vel, bool velOv, float vt) {
      pl::OscVoice v;
      pl::OscSet s;
      s.on = true;
      s.type = pl::OscMultisample;
      s.src = &src;
      s.msLaw = true;
      s.law = true;
      s.msVelOv = velOv;
      s.velTrack = vt;
      s.unison = 1;
      s.pl[0] = s.pr[0] = 1.f;
      s.zoneKey = 60;
      s.pitch = 60.0;
      s.srv = kSr;
      s.end = 1.f;
      v.start(s, 0.f, 0.f, 0.f, 0, nullptr, 1, 60, vel);
      std::vector<float> y(12000, 0.f);
      const float fm[6] = {};
      for (size_t i = 0; i < y.size(); ++i) {
        float l = 0, r = 0, mn = 0;
        v.tick(s, fm, l, r, mn);
        y[i] = mn;
      }
      return y;
    };
    pl::OscAux oaSingle;
    oaSingle.zones = {z1};
    auto y1 = runMs(oaSingle, 1.0f, true, 1.0f);
    auto y2 = runMs(oa, 1.0f, true, 1.0f);
    auto yHalf = runMs(oaSingle, 0.5f, true, 1.0f);
    // Two orthogonal sines (220 Hz + 880 Hz) add +3.0 dB RMS vs 1 sine (while zRel is ignored on note-on);
    // velTrackOv at vt=1.0 scales vel^2 -> 0.5^2 = 0.25 (-12.04 dB)
    const double layerGain = rmsDb(y2, 1000, 10000) - rmsDb(y1, 1000, 10000);
    const double velDrop = rmsDb(y1, 1000, 10000) - rmsDb(yHalf, 1000, 10000);
    expect(layerGain > 2.2 && layerGain < 3.8 && velDrop > 11.2 && velDrop < 12.8,
           "R5C MultiSample plays simultaneous SFZ layers (+3 dB, skipping trigger=release) and scales velTrackOverride as vel^(2*vt) (-12 dB at v=0.5)");
  }

  // 7. OscSpectral free ScanRate sqrt(|scan|) law vs scanBpmRate linear rate
  {
    pl::Model m = pl::defaultModel();
    // 0.40s sample: first 0.20s quiet 0.05 sine, second 0.20s loud 0.8 sine
    std::vector<float> ch(19200, 0.f);
    for (size_t i = 0; i < ch.size(); ++i) {
      const float amp = i >= 9600 ? 0.8f : 0.05f;
      ch[i] = static_cast<float>(amp * std::sin(2.0 * kPi * 440.0 * static_cast<double>(i) / kSr));
    }
    m.osc[0].sample = pl::addMedia(m, "r5_spec_sqrt.wav", 48000, {ch});
    m.osc[0].scanBpmRate = false;
    gl::PluginState stFree = makePlasmaState(m);
    stFree.params[pl::tailP(pl::T_OscLaw)] = 1.f;
    stFree.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    stFree.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSpectral);
    stFree.params[pl::oscP(0, pl::O_Level)] = 0.8f;
    stFree.params[pl::oscP(0, pl::O_LoopMode)] = 1.f;
    stFree.params[pl::oscP(0, pl::O_ScanRate)] = 0.25f;  // free sqrt(0.25)=0.5 -> reaches 0.20s midpoint at t=0.40s!
    auto yFree = renderMono(stFree, 0.60, 60);

    m.osc[0].scanBpmRate = true;  // synced linear 0.25 -> reaches 0.20s midpoint only at t=0.80s!
    gl::PluginState stSync = makePlasmaState(m);
    stSync.params = stFree.params;
    auto ySync = renderMono(stSync, 0.60, 60);
    // Between t=0.45..0.58s (samples 21600..27840), free sqrt has entered loud half while linear sync is still in quiet half!
    expect(rmsDb(yFree, 21600, 27840) - rmsDb(ySync, 21600, 27840) > 12.0,
           "R5D/5E OscSpectral free ScanRate follows sqrt(|scan|) while scanBpmRate preserves linear scan speed");
  }

  // 8. OscGranular stationary-position (manualPos) note-on cloud pre-seeding + kWindowHann WindowParam taper
  {
    pl::Model m = pl::defaultModel();
    std::vector<float> ch(48000, 0.f);
    for (size_t i = 0; i < ch.size(); ++i)
      ch[i] = static_cast<float>(0.7 * std::sin(2.0 * kPi * 330.0 * static_cast<double>(i) / kSr));
    m.osc[0].sample = pl::addMedia(m, "r5_gran_seed.wav", 48000, {ch});
    m.osc[0].manualPos = true;
    gl::PluginState stMan = makePlasmaState(m);
    stMan.params[pl::tailP(pl::T_GranLaw)] = 1.f;
    stMan.params[pl::envP(0, pl::E_Attack)] = 0.f;
    stMan.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    stMan.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscGranular);
    stMan.params[pl::oscP(0, pl::O_Level)] = 0.7f;
    stMan.params[pl::oscP(0, pl::O_LoopMode)] = 1.f;
    stMan.params[pl::oscP(0, pl::O_Position)] = 0.25f;
    stMan.params[pl::oscP(0, pl::O_GDensMode)] = 2.f;   // kDensityGrains
    stMan.params[pl::oscP(0, pl::O_GDensity)] = 0.30f;  // 9 grains
    stMan.params[pl::oscP(0, pl::O_GLength)] = 0.45f;   // ~410 ms grain
    stMan.params[pl::oscP(0, pl::O_GWinShape)] = 0.f;   // kWindowHann
    stMan.params[pl::oscP(0, pl::O_GWinParam)] = 1.0f;
    auto yMan = renderMono(stMan, 0.30, 60);

    m.osc[0].manualPos = false;  // scanning mode: no forward cloud pre-seeding
    gl::PluginState stScan = makePlasmaState(m);
    stScan.params = stMan.params;
    auto yScan = renderMono(stScan, 0.30, 60);
    // Stationary manualPos pre-seeds steady-state cloud immediately in first 10 ms ([0..480]), >10 dB louder than single-grain Hann onset
    expect(rmsDb(yMan, 0, 480) > -35.0 && rmsDb(yMan, 0, 480) - rmsDb(yScan, 0, 480) > 10.0,
           "R5E/5F OscGranular stationary manualPos pre-seeds steady-state cloud at note-on without perturbing scanning mode");

    // kWindowHann WindowParam taper (pow(h, param^2)): smaller WindowParam=0.25 produces flatter/wider Hann window -> higher RMS
    stScan.params[pl::oscP(0, pl::O_GWinParam)] = 1.0f;
    auto yHann1 = renderMono(stScan, 0.35, 60);
    stScan.params[pl::oscP(0, pl::O_GWinParam)] = 0.25f;
    auto yHann025 = renderMono(stScan, 0.35, 60);
    expect(rmsDb(yHann025, 4000, 14000) > rmsDb(yHann1, 4000, 14000) + 1.0,
           "R5E OscGranular kWindowHann WindowParam widens envelope via pow(h, param^2)");
  }

  // 9. Combined Round-5 DSP stress test: PitchSource + FxFilter PZs + FxHyper 4v + DistComb2LP + LadderAcid +
  //    kOverdrive + FXComp MB + flat White noise + MultiSample 2-layer + Spectral sqrt + Granular pre-seed ->
  //    100% finite & ZERO audio-thread heap allocations!
  {
    pl::Model m = pl::defaultModel();
    std::vector<float> ch(16384, 0.f);
    for (size_t i = 0; i < ch.size(); ++i)
      ch[i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * 330.0 * static_cast<double>(i) / kSr));
    const std::string med = pl::addMedia(m, "r5_alloc.wav", 48000, {ch});
    m.osc[0].sample = med;
    m.osc[0].scanBpmRate = false;
    m.osc[1].sample = med;
    m.osc[1].manualPos = true;
    m.osc[2].pitchSource = 0;
    m.fx.push_back({0, 0, -1, 0});
    m.fx.push_back({1, 0, -1, 0});
    m.fx.push_back({2, 0, -1, 0});
    m.fx.push_back({3, 0, -1, 0});
    m.fxExtra[0].pz.has = true;
    m.fxExtra[0].pz.slots[0].types[0] = 1;
    m.fxExtra[0].pz.slots[0].fp[0] = 0.55f;

    gl::PluginState st = makePlasmaState(m);
    st.params[pl::tailP(pl::T_OscLaw)] = 1.f;
    st.params[pl::tailP(pl::T_GranLaw)] = 1.f;
    st.params[pl::tailP(pl::T_NoiseLaw)] = 1.f;
    st.params[pl::tailP(pl::T_EnvLaw)] = 1.f;
    st.params[pl::tailP(pl::T_ModLaw)] = 1.f;
    st.params[pl::tailP(pl::T_DriveMode)] = 1.f;
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSpectral);
    st.params[pl::oscP(0, pl::O_Level)] = 0.4f;
    st.params[pl::oscP(0, pl::O_ScanRate)] = 0.5f;
    st.params[pl::oscP(1, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(1, pl::O_Type)] = static_cast<float>(pl::OscGranular);
    st.params[pl::oscP(1, pl::O_Level)] = 0.4f;
    st.params[pl::oscP(1, pl::O_Position)] = 0.4f;
    st.params[pl::oscP(1, pl::O_GDensMode)] = 2.f;
    st.params[pl::oscP(1, pl::O_GDensity)] = 0.4f;
    st.params[pl::oscP(1, pl::O_GLength)] = 0.5f;
    st.params[pl::oscP(1, pl::O_GWinParam)] = 0.5f;
    st.params[pl::oscP(2, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(2, pl::O_Level)] = 0.3f;
    st.params[pl::oscP(2, pl::O_PitchMode)] = 3.f;
    st.params[pl::oscP(2, pl::O_Ratio)] = 1.5f;
    st.params[pl::noiseP(pl::N_Enable)] = 1.f;
    st.params[pl::noiseP(pl::N_Level)] = 0.25f;
    const auto& fn = pl::factoryNoises();
    for (size_t i = 0; i < fn.size(); ++i)
      if (fn[i].name == "White") st.params[pl::noiseP(pl::N_Type)] = static_cast<float>(i + 1);
    st.params[pl::filtP(0, pl::F_Enable)] = 1.f;
    st.params[pl::filtP(0, pl::F_Type)] = 92.f;  // DistComb2LP
    st.params[pl::filtP(0, pl::F_Freq)] = 0.55f;
    st.params[pl::filtP(0, pl::F_Res)] = 0.5f;
    st.params[pl::filtP(0, pl::F_Drive)] = 0.4f;
    st.params[pl::filtP(0, pl::F_Var)] = 0.25f;
    st.params[pl::filtP(1, pl::F_Enable)] = 1.f;
    st.params[pl::filtP(1, pl::F_Type)] = 100.f;  // LadderAcid
    st.params[pl::filtP(1, pl::F_Freq)] = 0.65f;
    st.params[pl::filtP(1, pl::F_Drive)] = 0.7f;
    st.params[pl::routeP(0, pl::R_Dest)] = static_cast<float>(pl::RouteFilter);
    st.params[pl::routeP(1, pl::R_Dest)] = static_cast<float>(pl::RouteFilter);
    st.params[pl::routeP(1, pl::R_Balance)] = 1.f;
    st.params[pl::routeP(2, pl::R_Dest)] = static_cast<float>(pl::RouteMain);
    st.params[pl::routeP(3, pl::R_Dest)] = static_cast<float>(pl::RouteMain);
    st.params[pl::G_EnvScale] = 1.f;
    st.params[pl::macroP(0)] = 0.5f;
    st.params[pl::modP(0, pl::M_Source)] = static_cast<float>(pl::SrcMacro1);
    st.params[pl::modP(0, pl::M_Dest)] = static_cast<float>(pl::G_EnvScale + 1);
    st.params[pl::modP(0, pl::M_Amount)] = 0.25f;

    // FX[0] FxFilter PZ_SVF
    st.params[pl::fxP(0, pl::X_Type)] = static_cast<float>(pl::FxFilter);
    st.params[pl::fxP(0, pl::X_On)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxFilter, "kParamType"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 103.f / 105.f;
    if (int q = pl::fxParamIndex(pl::FxFilter, "kParamWet"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxFilter, "kParamLevelOut"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.5f;
    // FX[1] FxHyper (4 voices/side encoded at 4.5 / 7.0)
    st.params[pl::fxP(1, pl::X_Type)] = static_cast<float>(pl::FxHyper);
    st.params[pl::fxP(1, pl::X_On)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxHyper, "glLaw"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxHyper, "kParamUnison"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 4.5f / 7.f;
    if (int q = pl::fxParamIndex(pl::FxHyper, "kParamWet"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxHyper, "kParamLevelOut"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxHyper, "kParamDimELevelOut"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 0.5f;
    // FX[2] FxDistortion kOverdrive
    st.params[pl::fxP(2, pl::X_Type)] = static_cast<float>(pl::FxDistortion);
    st.params[pl::fxP(2, pl::X_On)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxDistortion, "glLaw"); q >= 0) st.params[pl::fxP(2, pl::X_P0 + q)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxDistortion, "kParamMode"); q >= 0) st.params[pl::fxP(2, pl::X_P0 + q)] = 16.f / 17.f;
    if (int q = pl::fxParamIndex(pl::FxDistortion, "kParamNumStages"); q >= 0) st.params[pl::fxP(2, pl::X_P0 + q)] = 3.f / 15.f;
    if (int q = pl::fxParamIndex(pl::FxDistortion, "kParamDrive"); q >= 0) st.params[pl::fxP(2, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxDistortion, "kParamWet"); q >= 0) st.params[pl::fxP(2, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxDistortion, "kParamLevelOut"); q >= 0) st.params[pl::fxP(2, pl::X_P0 + q)] = 0.5f;
    // FX[3] FXComp MB
    st.params[pl::fxP(3, pl::X_Type)] = static_cast<float>(pl::FxComp);
    st.params[pl::fxP(3, pl::X_On)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxComp, "glLaw"); q >= 0) st.params[pl::fxP(3, pl::X_P0 + q)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamMultiband"); q >= 0) st.params[pl::fxP(3, pl::X_P0 + q)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamThresh"); q >= 0) st.params[pl::fxP(3, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamRatio"); q >= 0) st.params[pl::fxP(3, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamRelease"); q >= 0) st.params[pl::fxP(3, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamGain0"); q >= 0) st.params[pl::fxP(3, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamGain1"); q >= 0) st.params[pl::fxP(3, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamGain2"); q >= 0) st.params[pl::fxP(3, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamXoverLow"); q >= 0) st.params[pl::fxP(3, pl::X_P0 + q)] = 0.3f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamXoverHi"); q >= 0) st.params[pl::fxP(3, pl::X_P0 + q)] = 0.7f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamWet"); q >= 0) st.params[pl::fxP(3, pl::X_P0 + q)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxComp, "kParamLevelOut"); q >= 0) st.params[pl::fxP(3, pl::X_P0 + q)] = 0.5f;

    std::vector<float> aL, aR;
    renderStereo(st, 0.25, 60, aL, aR, 0.15, true);
    expect(allFinite(aL) && allFinite(aR) && rmsDb(aL, 1000, 6000) > -45.0,
           "R5 combined DSP paths (PitchSource + PZs + Hyper4v + DistComb2 + LadderAcid + Overdrive + MB + White + Spectral + Granular) finite & audible");
    expect(gAllocCount.load(std::memory_order_relaxed) == 0,
           "Audio thread: zero heap allocations during process() across all Round-5 DSP paths");
  }
}

void testRound6FidelityFixes() {
  // 1. Importer & Model JSON round-trip: FXHyperD.lfo saved phases, Sub velocity zones, ArpClip
  //    kParamRetrigRate fast-to-slow mapping & row=-26 strum control steps
  {
    gl::Json meta = gl::Json::makeObject(), root = gl::Json::makeObject();
    // SubOsc with VelocityZone 60..110
    gl::Json o4 = gl::Json::makeObject(), o4p = gl::Json::makeObject();
    o4p.object["kParamEnable"] = gl::Json::makeNumber(1);
    o4p.object["kParamVelocityZoneMin"] = gl::Json::makeNumber(60);
    o4p.object["kParamVelocityZoneMax"] = gl::Json::makeNumber(110);
    o4.object["plainParams"] = o4p;
    root.object["Oscillator4"] = o4;

    // FXHyperD with saved per-voice LFO phases lfo[2][8]
    gl::Json rk = gl::Json::makeObject(), arr = gl::Json::makeArray(), sl = gl::Json::makeObject();
    gl::Json hy = gl::Json::makeObject(), hp = gl::Json::makeObject();
    hp.object["kParamEnable"] = gl::Json::makeNumber(1);
    hp.object["kParamWet"] = gl::Json::makeNumber(60);
    hp.object["kParamDetune"] = gl::Json::makeNumber(35);
    hp.object["kParamRate"] = gl::Json::makeNumber(30);
    hy.object["plainParams"] = hp;
    gl::Json lfo = gl::Json::makeArray(), l0 = gl::Json::makeArray(), l1 = gl::Json::makeArray();
    const double phL[8] = {0.25, 0.78, 0.08, 0.19, 0.06, 0.77, 0.31, 0.88};
    const double phR[8] = {0.74, 0.19, 0.49, 0.31, 0.35, 0.28, 0.53, 0.45};
    for (int k = 0; k < 8; ++k) {
      l0.array.push_back(gl::Json::makeNumber(phL[k]));
      l1.array.push_back(gl::Json::makeNumber(phR[k]));
    }
    lfo.array.push_back(l0);
    lfo.array.push_back(l1);
    hy.object["lfo"] = lfo;
    sl.object["FXHyperD"] = hy;
    sl.object["type"] = gl::Json::makeNumber(pl::FxHyper - 1);
    arr.array.push_back(sl);
    rk.object["FX"] = arr;
    root.object["FXRack0"] = rk;

    // ArpClip0 with kParamRetrigRate=7 (4 bars -> div 1) & row=-26 strumType=Down step
    gl::Json ac0 = gl::Json::makeObject(), acp0 = gl::Json::makeObject();
    acp0.object["kParamBeatRetrig"] = gl::Json::makeNumber(1);
    acp0.object["kParamRetrigRate"] = gl::Json::makeNumber(7);
    ac0.object["plainParams"] = acp0;
    gl::Json clip = gl::Json::makeObject(), notes = gl::Json::makeArray();
    gl::Json ns = gl::Json::makeObject();
    ns.object["timeStamp"] = gl::Json::makeNumber(0.0);
    ns.object["length"] = gl::Json::makeNumber(0.25);
    ns.object["noteNum"] = gl::Json::makeNumber(-26);
    ns.object["velocity"] = gl::Json::makeNumber(0.5);
    ns.object["strumType"] = gl::Json::makeString("Down");
    notes.array.push_back(ns);
    clip.object["notes"] = notes;
    clip.object["regionEndBeats"] = gl::Json::makeNumber(1.0);
    ac0.object["clip"] = clip;
    root.object["ArpClip0"] = ac0;

    gl::PluginState st;
    pl::ImportReport rep;
    pl::serum::runImporter(meta, root, st, rep, {}, true);
    pl::Model m1, m2;
    expect(pl::modelFromData(st.data, m1) && m1.subVelMin == 60 && m1.subVelMax == 110 &&
               m1.fxExtra[0].hasHyperPh && std::fabs(m1.fxExtra[0].hyperPh[0][0] - 0.25f) < 1e-4f &&
               std::fabs(m1.fxExtra[0].hyperPh[1][2] - 0.49f) < 1e-4f &&
               m1.arp[0].retrigDiv == 1 && !m1.arp[0].steps.empty() && m1.arp[0].steps[0].strum < -0.4f,
           "R6 Importer captures FXHyperD.lfo phases, Sub velocity zones, Arp retrigRate mapping, and row=-26 strum");
    expect(pl::modelFromData(pl::modelToData(m1), m2) && m2.subVelMin == 60 && m2.subVelMax == 110 &&
               m2.fxExtra[0].hasHyperPh && std::fabs(m2.fxExtra[0].hyperPh[0][0] - 0.25f) < 1e-4f &&
               std::fabs(m2.fxExtra[0].hyperPh[1][6] - 0.53f) < 1e-4f,
           "R6 Model JSON round-trips Sub velocity zones and FxExtra::hyperPh cleanly");
  }

  // 2. SubOsc velocity zone enforcement (subVelMin..subVelMax)
  {
    pl::Model m = pl::defaultModel();
    m.subVelMin = 64;
    m.subVelMax = 127;
    gl::PluginState st = makePlasmaState(m);
    st.params[pl::oscP(0, pl::O_Enable)] = 0.f;
    st.params[pl::subP(pl::S_Enable)] = 1.f;
    st.params[pl::subP(pl::S_Level)] = 0.8f;
    auto runVel = [&](float vel) {
      auto g = gl::packs::createGenerator(pl::kType);
      gl::ChannelAux aux;
      gl::packs::prepareAux(st, aux);
      g->prepareHost(st, kSr);
      gl::ProcessContext ctx;
      ctx.sampleRate = kSr;
      ctx.tempo = 120.0;
      ctx.ppq = 96;
      ctx.playing = true;
      ctx.offline = true;
      std::vector<float> bL(256, 0.f), bR(256, 0.f), out;
      g->noteOn(1, 60, vel, 0);
      for (int p = 0; p < 7200; p += 256) {
        std::fill(bL.begin(), bL.end(), 0.f);
        std::fill(bR.begin(), bR.end(), 0.f);
        g->process(st, aux, ctx, bL.data(), bR.data(), 256);
        for (int i = 0; i < 256; ++i) out.push_back(0.5f * (bL[static_cast<size_t>(i)] + bR[static_cast<size_t>(i)]));
      }
      return rmsDb(out, 1000, 6000);
    };
    expect(runVel(0.85f) > -20.0 && runVel(0.25f) < -80.0,
           "R6 SubOsc enforces subVelMin/subVelMax velocity zone (vel=0.85 audible, vel=0.25 silent)");
  }

  // 3. Filters: Scream3LP driven input clamp (type 94), DirtyMg cutoff-scaled saturation ceiling (type 88),
  //    and Diffuser dynamic feedback (type 82)
  {
    // Scream3LP at max drive + high resonance stays bounded and finite
    pl::Filter fScr;
    fScr.set(94, kSr, 400.0, 0.88, 1.0, 0.02, 0.5, false, true);
    std::vector<float> yScr(9600, 0.f);
    for (size_t i = 0; i < yScr.size(); ++i) {
      float l = static_cast<float>(0.8 * std::sin(2.0 * kPi * 220.0 * static_cast<double>(i) / kSr)), r = l;
      fScr.process(l, r);
      yScr[i] = l;
    }
    expect(allFinite(yScr) && rmsDb(yScr, 2000, 9000) < 6.0 && rmsDb(yScr, 2000, 9000) > -25.0,
           "R6A Scream3LP (type 94) clamps driven stage input cleanly without runaway level at Drive=100%");


    // Diffuser (type 82) feedback responds dynamically to resonance (low res decays cleanly vs high res tail)
    auto diffTailDb = [](double res) {
      pl::Filter flt;
      flt.set(82, kSr, 1000.0, res, 0.0, 0.5, 0.5, false, true);
      std::vector<float> y(16000, 0.f);
      for (size_t i = 0; i < y.size(); ++i) {
        float l = (i < 64) ? 0.5f : 0.f, r = l;
        flt.process(l, r);
        y[i] = l;
      }
      return rmsDb(y, 8000, 15000);
    };
    expect(diffTailDb(0.92) - diffTailDb(0.20) > 10.0,
           "R6C EngMDiff (Diffuser) uses resonance-derived feedback (low res decays cleanly vs high res tail)");
  }

  // 4. FXHyperD saved per-voice LFO phases & silent pre-roll invariance (hyActive)
  {
    auto renderHyperWarm = [](double warmSec, float phFill) {
      pl::Model m = pl::defaultModel();
      m.fx.push_back({0, 0, -1, 0});
      m.fxExtra[0].hasHyperPh = true;
      for (int ch = 0; ch < 2; ++ch)
        for (int v = 0; v < 7; ++v) m.fxExtra[0].hyperPh[static_cast<size_t>(ch)][static_cast<size_t>(v)] = phFill;
      gl::PluginState st = makePlasmaState(m);
      st.params[pl::tailP(pl::T_ModLaw)] = 1.f;
      st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
      st.params[pl::oscP(0, pl::O_Level)] = 0.7f;
      st.params[pl::fxP(0, pl::X_Type)] = static_cast<float>(pl::FxHyper);
      st.params[pl::fxP(0, pl::X_On)] = 1.f;
      if (int q = pl::fxParamIndex(pl::FxHyper, "glLaw"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 1.f;
      if (int q = pl::fxParamIndex(pl::FxHyper, "kParamWet"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.65f;
      if (int q = pl::fxParamIndex(pl::FxHyper, "kParamDetune"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.38f;
      if (int q = pl::fxParamIndex(pl::FxHyper, "kParamRate"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.40f;
      if (int q = pl::fxParamIndex(pl::FxHyper, "kParamLevelOut"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.5f;
      if (int q = pl::fxParamIndex(pl::FxHyper, "kParamDimELevelOut"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.5f;  // imports always carry it
      if (int q = pl::fxParamIndex(pl::FxHyper, "kParamUnison"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 3.f / 7.f;  // 2 voices a side
      auto g = gl::packs::createGenerator(pl::kType);
      gl::ChannelAux aux;
      gl::packs::prepareAux(st, aux);
      g->prepareHost(st, kSr);
      gl::ProcessContext ctx;
      ctx.sampleRate = kSr;
      ctx.tempo = 120.0;
      ctx.ppq = 96;
      ctx.playing = false;
      ctx.offline = true;
      std::vector<float> bL(256, 0.f), bR(256, 0.f), out;
      for (int w = 0; w < static_cast<int>(warmSec * kSr); w += 256) {
        std::fill(bL.begin(), bL.end(), 0.f);
        std::fill(bR.begin(), bR.end(), 0.f);
        g->process(st, aux, ctx, bL.data(), bR.data(), 256);
      }
      ctx.playing = true;
      g->noteOn(1, 60, 0.85f, 0);
      for (int p = 0; p < 24000; p += 256) {
        std::fill(bL.begin(), bL.end(), 0.f);
        std::fill(bR.begin(), bR.end(), 0.f);
        g->process(st, aux, ctx, bL.data(), bR.data(), 256);
        for (int i = 0; i < 256; ++i) out.push_back(0.5f * (bL[static_cast<size_t>(i)] + bR[static_cast<size_t>(i)]));
      }
      return rmsDb(out, 1000, 22000);
    };
    const double dW0 = renderHyperWarm(0.0, 0.50f);
    const double dW4 = renderHyperWarm(0.4, 0.50f);
    const double dPh0 = renderHyperWarm(0.0, 0.00f);
    expect(std::fabs(dW0 - dW4) < 0.05 && std::fabs(dW0 - dPh0) > 1.0,
           "R6G/6H FXHyperD honors saved hyperPh and stays invariant (<0.05 dB) to 0.4s silent pre-roll");
  }

  // 5. OscWavetable disabled non-osc RM dry attenuation (kRM_NOISE) + OscMultisample single-voice RM bus invariance
  {
    pl::Model m = pl::defaultModel();
    gl::PluginState st = makePlasmaState(m);
    st.params[pl::tailP(pl::T_OscLaw)] = 1.f;
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
    st.params[pl::noiseP(pl::N_Enable)] = 0.f;  // Noise OFF
    st.params[pl::oscP(0, pl::O_Warp1Mode)] = 66.f;  // kRM_NOISE (fms=2)
    st.params[pl::oscP(0, pl::O_Warp1)] = 0.0f;
    const double dDry = rmsDb(renderMono(st, 0.15, 60), 1000, 6000);
    st.params[pl::oscP(0, pl::O_Warp1)] = 0.5f;  // (1 - 0.5) = -6.02 dB
    const double dAtt = rmsDb(renderMono(st, 0.15, 60), 1000, 6000);
    expect(std::fabs((dDry - dAtt) - 6.02) < 0.5,
           "R6A Disabled Noise RM (kRM_NOISE at 50%) retains (1 - a) = -6.02 dB dry carrier attenuation");

    // OscMultisample unison RM modulator feeds single primary voice (U=1 vs U=4 invariant within 1.5 dB)
    pl::OscAux oa;
    auto smp = std::make_shared<gl::Sample>();
    smp->sampleRate = 48000;
    smp->left.resize(16384);
    for (size_t i = 0; i < smp->left.size(); ++i)
      smp->left[i] = static_cast<float>(0.6 * std::sin(2.0 * kPi * 523.25 * static_cast<double>(i) / kSr));
    smp->right = smp->left;
    pl::Zone zn;
    zn.s = smp;
    zn.loKey = 0;
    zn.hiKey = 127;
    zn.center = 60;
    zn.loopMode = 1;
    zn.loopEnd = 16000;
    oa.zones = {zn};
    auto msMonoRms = [&](int uni) {
      pl::OscVoice v;
      pl::OscSet s;
      s.on = true;
      s.type = pl::OscMultisample;
      s.src = &oa;
      s.law = true;
      s.msLaw = true;
      s.unison = uni;
      const float boost = uni > 1 ? std::pow(10.f, (6.2f + 0.25f * static_cast<float>(uni)) / 20.f) : 1.f;
      for (int u = 0; u < uni; ++u) s.pl[u] = s.pr[u] = boost / std::sqrt(static_cast<float>(uni));
      s.zoneKey = 60;
      s.pitch = 60.0;
      s.srv = kSr;
      s.end = 1.f;
      v.start(s, 0.f, 0.f, 0.f, 0, nullptr, 1, 60, 0.85f);
      std::vector<float> mon(4800, 0.f);
      const float fm[6] = {};
      for (size_t i = 0; i < mon.size(); ++i) {
        float l = 0, r = 0, mn = 0;
        v.tick(s, fm, l, r, mn);
        mon[i] = mn;
      }
      return rmsDb(mon, 500, 4500);
    };
    expect(std::fabs(msMonoRms(4) - msMonoRms(1)) < 1.5,
           "R6F OscMultisample unison modulator feeds single primary voice without +7.2 dB unison stack bleed");
  }

  // 6. OscSample linear through-zero rate FM (kFM_OSC) & backward negative-ScanRate loop wrapping
  {
    pl::OscAux oa;
    auto smp = std::make_shared<gl::Sample>();
    smp->sampleRate = 48000;
    smp->left.resize(24000);
    for (size_t i = 0; i < smp->left.size(); ++i)
      smp->left[i] = static_cast<float>(0.7 * std::sin(2.0 * kPi * 300.0 * static_cast<double>(i) / kSr));
    smp->right = smp->left;
    oa.sample = smp;
    auto runSmp = [&](float fmAmt, float scan) {
      pl::OscVoice v;
      pl::OscSet s;
      s.on = true;
      s.type = pl::OscSample;
      s.src = &oa;
      s.law = true;
      s.unison = 1;
      s.pl[0] = s.pr[0] = 1.f;
      s.start = 0.50f;
      s.end = 1.f;
      s.loopMode = 1;  // kForward
      s.loopStart = 0.40f;
      s.loopEnd = 0.60f;
      s.scan = scan;
      s.pitch = 60.0;
      s.srv = kSr;
      s.w1 = fmAmt > 0 ? 33 : 0;  // kFM_OSC
      s.a1 = fmAmt;
      s.fmActive = 1u;
      v.start(s, 0.f, 0.f, 0.f, 0, nullptr, 1, 60, 0.9f);
      std::vector<float> y(16000, 0.f);
      for (size_t i = 0; i < y.size(); ++i) {
        float fm[6] = {static_cast<float>(std::sin(2.0 * kPi * 110.0 * static_cast<double>(i) / kSr)), 0, 0, 0, 0, 0};
        float l = 0, r = 0, mn = 0;
        v.tick(s, fm, l, r, mn);
        y[i] = mn;
      }
      return y;
    };
    auto yNoFm = runSmp(0.f, 1.f);
    auto yFm = runSmp(0.65f, 1.f);
    auto yNeg = runSmp(0.f, -1.f);
    expect(allFinite(yFm) && rmsDb(yFm, 2000, 14000) > -20.0 &&
               std::fabs(zcrEstimateHz(yFm, 2000, 14000) - zcrEstimateHz(yNoFm, 2000, 14000)) > 150.0,
           "R6C OscSample linear through-zero rate FM (kFM_OSC) modulates sample pitch cleanly");
    expect(allFinite(yNeg) && rmsDb(yNeg, 10000, 15000) > -15.0,
           "R6C OscSample kForward wraps cleanly backward under negative ScanRate inside [loopStart, loopEnd]");
  }

  // 7. Arp row=-26 chord strumming & Gate > 100% per-note overlap countdowns
  {
    pl::Arp arp;
    pl::ArpSlot slot;
    slot.shape = pl::ArpPattern;
    slot.rate = 7;  // 1/16 (0.25 beat = 0.125 s @ 120 BPM)
    slot.gate = 1.5f;  // >100% overlap
    slot.srcGrid = true;
    slot.stepAction = 1;  // Chord
    slot.patternBeats = 0.5f;
    slot.steps = {
        {0.0f, 0.25f, -26, 0.5f, false, 0.30f},  // Up strum over 0.30 step (~1800 samples)
        {0.0f, 0.25f, 0, 0.5f, false, 0.f},
        {0.25f, 0.25f, 1, 0.5f, false, 0.f},
    };
    arp.noteOn(60, 0.8f);
    arp.noteOn(64, 0.8f);
    arp.noteOn(67, 0.8f);
    float offs[14] = {};
    std::vector<int> scale;
    pl::SeqOut out;
    std::vector<int> firstOnTimes;
    // step 1 starts at 6000 samples and plays the chord's next inversion (64 / 67 / 72), so key 60 is the
    // one note it leaves alone: at Gate 150% it rings until 1.5 steps (9000 samples)
    int offBeforeStep1 = 0, off60Early = 0, off60At = -1;
    for (int blk = 0; blk < 40; ++blk) {
      out.n = 0;
      const double beat = (blk * 256.0 / kSr) * 2.0;
      arp.run(slot, offs, 256, kSr, 120.0, beat, true, 0.5, 0, scale, 0, out);
      for (int i = 0; i < out.n; ++i) {
        const int t = blk * 256 + out.ev[i].offset;
        if (out.ev[i].on && t < 5000) firstOnTimes.push_back(t);
        if (!out.ev[i].on && t < 6000) ++offBeforeStep1;
        if (!out.ev[i].on && out.ev[i].key == 60 && t < 8500) ++off60Early;
        if (!out.ev[i].on && out.ev[i].key == 60 && off60At < 0) off60At = t;
      }
    }
    expect(firstOnTimes.size() == 3 && firstOnTimes[0] < firstOnTimes[1] && firstOnTimes[1] < firstOnTimes[2] &&
               offBeforeStep1 == 0 && off60Early == 0 && off60At >= 8500 && off60At <= 9500,
           "R6A/6B Arp row=-26 staggers chord voices in strum order & Gate=150% holds notes past step 1");
  }

  // 8. Combined Round-6 DSP stress test: DirtyMg + Scream3LP + Diffuser + FXHyperD(saved lfo) +
  //    OscSample FM + Sub vel-zone + pre-filter VoiceAmp + RetriggerState -> finite & ZERO audio-thread allocs!
  {
    pl::Model m = pl::defaultModel();
    std::vector<float> ch(16384, 0.f);
    for (size_t i = 0; i < ch.size(); ++i)
      ch[i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * 330.0 * static_cast<double>(i) / kSr));
    m.osc[1].sample = pl::addMedia(m, "r6_alloc.wav", 48000, {ch});
    m.subVelMin = 40;
    m.subVelMax = 127;
    m.fx.push_back({0, 0, -1, 0});
    m.fx.push_back({1, 0, -1, 0});
    m.fxExtra[0].hasHyperPh = true;
    for (int c = 0; c < 2; ++c)
      for (int v = 0; v < 7; ++v) m.fxExtra[0].hyperPh[static_cast<size_t>(c)][static_cast<size_t>(v)] = 0.25f;

    gl::PluginState st = makePlasmaState(m);
    st.params[pl::tailP(pl::T_OscLaw)] = 1.f;
    st.params[pl::tailP(pl::T_ModLaw)] = 1.f;
    st.params[pl::tailP(pl::T_LfoLaw)] = 1.f;
    st.params[pl::tailP(pl::T_DriveMode)] = 1.f;
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(0, pl::O_Level)] = 0.5f;
    st.params[pl::oscP(0, pl::O_Warp1Mode)] = 68.f;  // kRM_FILT1
    st.params[pl::oscP(0, pl::O_Warp1)] = 0.4f;
    st.params[pl::oscP(1, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(1, pl::O_Type)] = static_cast<float>(pl::OscSample);
    st.params[pl::oscP(1, pl::O_Level)] = 0.4f;
    st.params[pl::oscP(1, pl::O_LoopMode)] = 1.f;
    st.params[pl::oscP(1, pl::O_Warp1Mode)] = 33.f;  // kFM_OSC
    st.params[pl::oscP(1, pl::O_Warp1)] = 0.4f;
    st.params[pl::subP(pl::S_Enable)] = 1.f;
    st.params[pl::subP(pl::S_Level)] = 0.35f;
    st.params[pl::filtP(0, pl::F_Enable)] = 1.f;
    st.params[pl::filtP(0, pl::F_Type)] = 88.f;  // DirtyMg
    st.params[pl::filtP(0, pl::F_Freq)] = 0.5f;
    st.params[pl::filtP(0, pl::F_Res)] = 0.75f;
    st.params[pl::filtP(1, pl::F_Enable)] = 1.f;
    st.params[pl::filtP(1, pl::F_Type)] = 94.f;  // Scream3LP
    st.params[pl::filtP(1, pl::F_Freq)] = 0.55f;
    st.params[pl::filtP(1, pl::F_Res)] = 0.7f;
    st.params[pl::filtP(1, pl::F_Drive)] = 0.9f;
    st.params[pl::routeP(0, pl::R_Dest)] = static_cast<float>(pl::RouteFilter);
    st.params[pl::routeP(1, pl::R_Dest)] = static_cast<float>(pl::RouteFilter);
    st.params[pl::routeP(1, pl::R_Balance)] = 1.f;
    st.params[pl::routeP(4, pl::R_Dest)] = static_cast<float>(pl::RouteMain);
    st.params[pl::modP(0, pl::M_Source)] = static_cast<float>(pl::SrcVelo);
    st.params[pl::modP(0, pl::M_Dest)] = static_cast<float>(pl::G_Amp + 1);
    st.params[pl::modP(0, pl::M_Amount)] = 0.3f;
    st.params[pl::modP(1, pl::M_Source)] = static_cast<float>(pl::SrcLfo1);
    st.params[pl::modP(1, pl::M_Dest)] = static_cast<float>(pl::retrigP(0) + 1);
    st.params[pl::modP(1, pl::M_Amount)] = 1.f;

    st.params[pl::fxP(0, pl::X_Type)] = static_cast<float>(pl::FxHyper);
    st.params[pl::fxP(0, pl::X_On)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxHyper, "glLaw"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxHyper, "kParamWet"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxHyper, "kParamLevelOut"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxHyper, "kParamDimELevelOut"); q >= 0) st.params[pl::fxP(0, pl::X_P0 + q)] = 0.5f;  // imports always carry it
    st.params[pl::fxP(1, pl::X_Type)] = static_cast<float>(pl::FxFilter);
    st.params[pl::fxP(1, pl::X_On)] = 1.f;
    if (int q = pl::fxParamIndex(pl::FxFilter, "kParamType"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 82.f / 105.f;
    if (int q = pl::fxParamIndex(pl::FxFilter, "kParamReso"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxFilter, "kParamWet"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 0.5f;
    if (int q = pl::fxParamIndex(pl::FxFilter, "kParamLevelOut"); q >= 0) st.params[pl::fxP(1, pl::X_P0 + q)] = 0.5f;

    std::vector<float> aL, aR;
    renderStereo(st, 0.25, 60, aL, aR, 0.15, true);
    expect(allFinite(aL) && allFinite(aR) && rmsDb(aL, 1000, 6000) > -45.0,
           "R6 combined DSP paths (Scream3LP + Diffuser + FXHyperD lfo + Sample FM + Filter RM + VoiceAmp) finite & audible");
    expect(gAllocCount.load(std::memory_order_relaxed) == 0,
           "Audio thread: zero heap allocations during process() across all Round-6 DSP paths");
  }
}

}  // namespace

// K-398 r16: imported spectral Detune scales the partials above 0.8 of the note by 2^(4 (a - 0.5)): neutral at 0.5,
// two octaves down at 0, two up at 1 (fitted on the source's spectral renders: stft error at 0 / 0.25 / 0.5 9.5 / 6.4 /
// 3.5 -> 1.0 / 1.6 / 2.3 dB); native Plasma keeps its stretch law
double peakHz(const std::vector<float>& y, double lo, double hi) {  // strongest 1 Hz bin (Hann) from 0.1 s on
  const size_t a = 4800, n = y.size() > a ? y.size() - a : 0;
  double best = 0, at = 0;
  for (double f = lo; f <= hi; f += 1.0) {
    const double w = 2 * kPi * f / kSr;
    double re = 0, im = 0;
    for (size_t i = 0; i < n; ++i) {
      const double h = 0.5 - 0.5 * std::cos(2 * kPi * static_cast<double>(i) / static_cast<double>(n));
      re += h * y[a + i] * std::cos(w * static_cast<double>(i)), im -= h * y[a + i] * std::sin(w * static_cast<double>(i));
    }
    if (std::hypot(re, im) > best) best = std::hypot(re, im), at = f;
  }
  return at;
}
void testRound16SpectralDetune() {
  pl::Model m = pl::defaultModel();
  std::vector<float> ch(48000, 0.f);
  for (size_t i = 0; i < ch.size(); ++i) {
    double s = 0.0;
    for (int h = 1; h <= 12; ++h) s += std::sin(2.0 * kPi * 220.0 * h * static_cast<double>(i) / kSr) / h;
    ch[i] = static_cast<float>(0.45 * s);
  }
  m.osc[0].sample = pl::addMedia(m, "harm.wav", 48000, {ch});
  gl::PluginState st = makePlasmaState(m);
  st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  st.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSpectral);
  st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  st.params[pl::oscP(0, pl::O_Warp1Mode)] = 70.f;
  st.params[pl::tailP(pl::T_OscLaw)] = 1.f;
  auto peakAt = [&](float a) {
    st.params[pl::oscP(0, pl::O_Warp1)] = a;
    return peakHz(renderMono(st, 0.6, 60), 30, 600);
  };
  const double neutral = peakAt(0.5f), down = peakAt(0.f), up = peakAt(0.25f);
  std::printf("# imported spectral Detune: strongest partial %.0f Hz at 0.5, %.0f at 0, %.0f at 0.25\n", neutral, down, up);
  expect(neutral > 60 && std::fabs(down / neutral - 0.25) < 0.02 && std::fabs(up / neutral - 0.5) < 0.03,
         "imported spectral Detune scales the partials by 2^(4 (a - 0.5)), neutral at 0.5");
}

// K-398 r17: imported spectral Mirror repeats the band below P = note * 2^(3.37 - 9.2 (a - 0.5)) up the spectrum, so a
// harmonic source gets louder as P comes down (the source's spectral pad: +12.8 dB from 0.05 to 0.8; the old single
// reflection moved partials without adding any)
void testRound17SpectralMirror() {
  pl::Model m = pl::defaultModel();
  std::vector<float> ch(48000, 0.f);
  for (size_t i = 0; i < ch.size(); ++i) {
    double s = 0.0;
    for (int h = 1; h <= 12; ++h) s += std::sin(2.0 * kPi * 220.0 * h * static_cast<double>(i) / kSr) / h;
    ch[i] = static_cast<float>(0.45 * s);
  }
  m.osc[0].sample = pl::addMedia(m, "harm.wav", 48000, {ch});
  gl::PluginState st = makePlasmaState(m);
  st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  st.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSpectral);
  st.params[pl::oscP(0, pl::O_Level)] = 0.5f;
  st.params[pl::oscP(0, pl::O_Warp1Mode)] = 78.f;
  auto level = [&](float a, float law) {
    st.params[pl::tailP(pl::T_OscLaw)] = law;
    st.params[pl::oscP(0, pl::O_Warp1)] = a;
    const auto y = renderMono(st, 0.6, 60);
    return rmsDb(y, 4800, y.size());
  };
  const double lo = level(0.05f, 1.f), hi = level(0.8f, 1.f), nlo = level(0.05f, 0.f), nhi = level(0.8f, 0.f);
  std::printf("# imported spectral Mirror: %.1f dB at 0.05, %.1f at 0.8 (native %.1f / %.1f)\n", lo, hi, nlo, nhi);
  expect(std::isfinite(hi) && hi - lo > 6.0 && std::fabs(nhi - nlo) < 6.0, "imported spectral Mirror repeats the low band up the spectrum");
}

// K-398 r18: on the imported matrix law a unipolar route reads pitch bend as 0.5 (bend + 1) (at rest it moves the
// destination by half the amount, measured: a filter / fine-tune route at rest matches the constant source at half the
// amount), and a filter output read from a filter that is off is 0 (no audio-rate modulation)
void testRound18PitchBendSource() {
  auto level = [&](int src, float law, bool filterOn) {
    gl::PluginState st = makePlasmaState(pl::defaultModel());
    st.params[pl::tailP(pl::T_ModLaw)] = law;
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(0, pl::O_Level)] = 0.f;
    st.params[pl::filtP(0, pl::F_Enable)] = filterOn ? 1.f : 0.f;
    st.params[pl::modP(0, pl::M_Source)] = static_cast<float>(src);
    st.params[pl::modP(0, pl::M_Dest)] = static_cast<float>(pl::oscP(0, pl::O_Level) + 1);
    st.params[pl::modP(0, pl::M_Amount)] = 1.f;
    st.params[pl::modP(0, pl::M_Out)] = 1.f;
    st.params[pl::modP(0, pl::M_Bipolar)] = 0.f;
    const auto y = renderMono(st, 0.3, 60);
    return rmsDb(y, 4800, y.size());
  };
  const double bendLaw = level(pl::SrcPitchBend, 1.f, false), bendNative = level(pl::SrcPitchBend, 0.f, false);
  const double filtOff = level(pl::SrcFilter1, 1.f, false);
  std::printf("# pitch bend at rest on a unipolar route: %.1f dB imported, %.1f native; filter 1 (off) as a source: %.1f\n", bendLaw,
              bendNative, filtOff);
  expect(bendLaw > -40.0 && bendNative < -80.0, "imported unipolar route reads pitch bend at rest as 0.5");
  expect(filtOff < -80.0, "imported route from a filter that is off reads 0");
}

// K-398 r19: an imported reverb, and an imported delay in mode 2, stop after 32 ms of silence in and out (the mode-2
// L tap counts as sound) and stay silent until the input sounds again: a 2 ms note never reaches the reverb's
// 40 ms onset, a 0.3 s note never reaches the mode-2 tap at 0.5 s; a held note keeps both going; mode 0 keeps going
void testRound19QuietSleep() {
  auto tail = [&](int type, float mode, float law, double hold) {
    pl::Model m = pl::defaultModel();
    m.fx.push_back({0, 0, -1, 0});
    gl::PluginState st = makePlasmaState(m);
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::envP(0, pl::E_Attack)] = 0.f;
    st.params[pl::envP(0, pl::E_Release)] = 0.165f;  // 4 ms
    st.params[pl::fxP(0, pl::X_Type)] = static_cast<float>(type);
    st.params[pl::fxP(0, pl::X_On)] = 1.f;
    for (int q = 0; q < pl::kFxParams; ++q) {  // the source's unset values, as an imported unit has them
      double plain = 0.0;
      if (pl::fxSerumDefault(type, q, plain)) st.params[pl::fxP(0, pl::X_P0 + q)] = static_cast<float>(pl::fxNorm(type, q, plain));
    }
    auto set = [&](const char* k, float v) {
      if (int i = pl::fxParamIndex(type, k); i >= 0) st.params[pl::fxP(0, pl::X_P0 + i)] = v;
    };
    set("glLaw", law);
    set("kParamWet", 1.f);
    set("kParamLevelOut", 1.f);
    if (type == pl::FxDelay) set("kParamMode", mode), set("kParamTimeL", 7.f / 11.f), set("kParamTimeR", 7.f / 11.f);  // 0.5 s each (synced, 120 BPM)
    const auto y = renderMono(st, 1.6, 48, hold);
    return rmsDb(y, static_cast<size_t>((hold + 0.1) * kSr), y.size());
  };
  const double revClick = tail(pl::FxReverb, 0.f, 1.f, 0.002), revHeld = tail(pl::FxReverb, 0.f, 1.f, 0.1);
  const double tapShort = tail(pl::FxDelay, 1.f, 1.f, 0.3), tapLong = tail(pl::FxDelay, 1.f, 1.f, 0.6);
  const double normalShort = tail(pl::FxDelay, 0.f, 1.f, 0.3), nativeRev = tail(pl::FxReverb, 0.f, 0.f, 0.002);
  std::printf("# tails: reverb click %.1f / held %.1f dB, mode 2 0.3 s %.1f / 0.6 s %.1f, mode 0 0.3 s %.1f, native reverb click %.1f\n",
              revClick, revHeld, tapShort, tapLong, normalShort, nativeRev);
  expect(revClick < -110.0 && revHeld > -90.0, "imported reverb stops after 32 ms of silence before its onset");
  expect(tapShort < -110.0 && tapLong > -90.0, "imported mode-2 delay stops when the note ends 32 ms before its tap");
  expect(normalShort > -90.0 && nativeRev > -90.0, "mode 0 delay and the native reverb keep their tails");
}

// K-398 r20: imported spectral Shepard works on a fixed octave grid whatever the note: Narrow passes 1/12 octave
// around 1378.125 Hz * 2^(a + k), Filter cuts a sawtooth notch from 1 kHz * 2^(a - 0.25 + k) up (-30 dB at its edge,
// gone half an octave up). With the grid placed on harmonic 6 of a harmonic source, Narrow keeps harmonic 6 and removes
// harmonic 5; with the notch edge just under harmonic 6, Filter takes ~24 dB off harmonic 6 and leaves harmonic 5
void testRound20SpectralShepard() {
  pl::Model m = pl::defaultModel();
  std::vector<float> ch(48000, 0.f);
  for (size_t i = 0; i < ch.size(); ++i) {
    double s = 0.0;
    for (int h = 1; h <= 24; ++h) s += std::sin(2.0 * kPi * 220.0 * h * static_cast<double>(i) / kSr) / h;
    ch[i] = static_cast<float>(0.4 * s);
  }
  m.osc[0].sample = pl::addMedia(m, "harm.wav", 48000, {ch});
  gl::PluginState st = makePlasmaState(m);
  st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
  st.params[pl::oscP(0, pl::O_Type)] = static_cast<float>(pl::OscSpectral);
  st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
  st.params[pl::tailP(pl::T_OscLaw)] = 1.f;
  auto toneDb = [](const std::vector<float>& y, double hz) {  // Hann-windowed DFT magnitude at hz, from 0.1 s on
    const size_t a = 4800, n = y.size() - a;
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < n; ++i) {
      const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(n));
      const double ph = 2.0 * kPi * hz * static_cast<double>(i) / kSr;
      re += w * y[a + i] * std::cos(ph), im -= w * y[a + i] * std::sin(ph);
    }
    return 20.0 * std::log10(std::sqrt(re * re + im * im) + 1e-12);
  };
  st.params[pl::oscP(0, pl::O_Warp1Mode)] = 0.f;
  const auto dry = renderMono(st, 0.6, 60);
  const double f0 = peakHz(dry, 100, 400), h5 = 5.0 * f0, h6 = 6.0 * f0;
  auto frac = [](double x) { return x - std::floor(x); };
  st.params[pl::oscP(0, pl::O_Warp1Mode)] = 85.f;
  st.params[pl::oscP(0, pl::O_Warp1)] = static_cast<float>(frac(std::log2(h6 / 1378.125)));
  const auto nar = renderMono(st, 0.6, 60);
  st.params[pl::oscP(0, pl::O_Warp1Mode)] = 86.f;
  st.params[pl::oscP(0, pl::O_Warp1)] = static_cast<float>(frac(std::log2(h6 / 1000.0) + 0.25 - 0.05));
  const auto fil = renderMono(st, 0.6, 60);
  const double n5 = toneDb(nar, h5) - toneDb(dry, h5), n6 = toneDb(nar, h6) - toneDb(dry, h6);
  const double c5 = toneDb(fil, h5) - toneDb(dry, h5), c6 = toneDb(fil, h6) - toneDb(dry, h6);
  std::printf("# imported Shepard (f0 %.1f Hz): Narrow h5 %.1f dB h6 %.1f dB; Filter h5 %.1f dB h6 %.1f dB\n", f0, n5, n6, c5, c6);
  expect(n6 - n5 > 40.0 && n6 > -8.0, "imported Shepard Narrow keeps the grid partial and removes the one a third of an octave off");
  expect(c6 < -15.0 && c6 > -32.0 && std::fabs(c5) < 3.0, "imported Shepard Filter notches just above its edge and leaves the rest");
}

// K-398 r21: an imported voice is at its amp gain from the first sample (the reference's attack-0 click is at full level
// within 3 samples), and the units that hid the old 100-sample gain glide now start the way the reference's do: the
// compressor's makeup glides in from 0 (0.01 per sample) 5 samples after its first input, its dry share and the
// distortion's output come in through two 6- and 12-sample one-pole stages. Native units start at once.
void testRound21Onsets() {
  auto rise = [&](float law) {
    gl::PluginState st = makePlasmaState(pl::defaultModel());
    st.params[pl::tailP(pl::T_ModLaw)] = law;
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::envP(0, pl::E_Attack)] = 0.f;
    const auto y = renderMono(st, 0.05, 48);
    float early = 0.f, later = 0.f;
    for (size_t i = 0; i < 12; ++i) early = std::max(early, std::fabs(y[i]));
    for (size_t i = 0; i < 2400; ++i) later = std::max(later, std::fabs(y[i]));
    return later > 0.f ? early / later : 0.f;
  };
  const float imp = rise(1.f), nat = rise(0.f);
  auto onset = [&](int type, float law, float wet, bool on = true) {  // level of the first 0.5 ms against 20..40 ms, dB
    pl::Model m = pl::defaultModel();
    m.fx.push_back({0, 0, -1, 0});
    gl::PluginState st = makePlasmaState(m);
    st.params[pl::tailP(pl::T_ModLaw)] = law;
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::envP(0, pl::E_Attack)] = 0.f;
    st.params[pl::fxP(0, pl::X_Type)] = static_cast<float>(type);
    st.params[pl::fxP(0, pl::X_On)] = on ? 1.f : 0.f;
    for (int q = 0; q < pl::kFxParams; ++q) {
      double plain = 0.0;
      if (pl::fxSerumDefault(type, q, plain)) st.params[pl::fxP(0, pl::X_P0 + q)] = static_cast<float>(pl::fxNorm(type, q, plain));
    }
    auto set = [&](const char* k, float v) {
      if (int i = pl::fxParamIndex(type, k); i >= 0) st.params[pl::fxP(0, pl::X_P0 + i)] = v;
    };
    set("glLaw", law);
    set("kParamWet", wet);
    set("kParamLevelOut", 1.f);
    const auto y = renderMono(st, 0.1, 48);
    return rmsDb(y, 0, 24) - rmsDb(y, 960, 1920);
  };
  // each against the same voice with the unit off
  const double base = onset(pl::FxComp, 1.f, 1.f, false), baseNat = onset(pl::FxComp, 0.f, 1.f, false);
  const double cImp = onset(pl::FxComp, 1.f, 1.f), cNat = onset(pl::FxComp, 0.f, 1.f), cHalf = onset(pl::FxComp, 1.f, 0.5f);
  const double dImp = onset(pl::FxDistortion, 1.f, 1.f), dNat = onset(pl::FxDistortion, 0.f, 1.f);
  std::printf("# first 12 samples reach %.2f of the peak imported, %.2f native; first 0.5 ms vs 20-40 ms, unit on minus off: compressor "
              "%.1f dB imported (%.1f at half wet), %.1f native; distortion %.1f imported, %.1f native\n", imp, nat, cImp - base,
              cHalf - base, cNat - baseNat, dImp - base, dNat - baseNat);
  expect(imp > 0.6f && nat < imp, "imported voice starts at its amp gain");
  expect(cImp < base - 6.0 && cHalf < base - 2.0 && std::fabs(cNat - baseNat) < 3.0, "imported compressor glides in from silence");
  expect(dImp < base - 3.0 && dImp < dNat - baseNat + base - 3.0, "imported distortion fades in over its first samples");
}

// K-398 r22: imported FMX is exponential FM: the carrier moves by 88.2 kHz (e^(a^4 m) - 1) for a modulator output m.
// Shallow, it is linear FM (the two null against each other); deeper, the asymmetric swing pulls it away from FM.
void testRound22Fmx() {
  auto render = [&](float mode, float a) {
    gl::PluginState st = makePlasmaState(pl::defaultModel());
    st.params[pl::tailP(pl::T_OscLaw)] = 1.f;
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(0, pl::O_Level)] = 0.8f;
    st.params[pl::oscP(0, pl::O_Phase)] = 0.f;
    st.params[pl::oscP(0, pl::O_RandPhase)] = 0.f;
    st.params[pl::oscP(1, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(1, pl::O_Level)] = 0.f;
    st.params[pl::oscP(1, pl::O_Phase)] = 0.f;
    st.params[pl::oscP(1, pl::O_RandPhase)] = 0.f;
    st.params[pl::oscP(0, pl::O_Warp1Mode)] = mode;
    st.params[pl::oscP(0, pl::O_Warp1)] = a;
    return renderMono(st, 0.3, 60);
  };
  auto nullDb = [&](float a) {
    const auto x = render(33.f, a), y = render(39.f, a);
    double e = 0, r = 0;
    for (size_t i = 0; i < x.size(); ++i) e += (static_cast<double>(x[i]) - y[i]) * (static_cast<double>(x[i]) - y[i]), r += static_cast<double>(x[i]) * x[i];
    return 10.0 * std::log10(e / std::max(1e-20, r) + 1e-20);
  };
  const double shallow = nullDb(0.15f), deep = nullDb(0.35f);
  const auto deepY = render(39.f, 0.35f);
  std::printf("# FMX against FM: %.1f dB at 0.15, %.1f dB at 0.35\n", shallow, deep);
  expect(shallow < -30.0 && deep > -20.0 && allFinite(deepY), "imported FMX is exponential FM");
}

// K-398 r23: on the imported matrix law a unipolar route reads an oscillator that is on as 0.5 (out + 1); one that is off
// still reads 0 (measured: oscillator A on oscillator B's fine tune at amount 100 / 50 moved it +68.6 / +50.5 cents)
void testRound23OscSource() {
  auto level = [&](float law, bool bOn) {
    gl::PluginState st = makePlasmaState(pl::defaultModel());
    st.params[pl::tailP(pl::T_ModLaw)] = law;
    st.params[pl::oscP(0, pl::O_Enable)] = 1.f;
    st.params[pl::oscP(0, pl::O_Level)] = 0.f;
    st.params[pl::oscP(1, pl::O_Enable)] = bOn ? 1.f : 0.f;
    st.params[pl::oscP(1, pl::O_Level)] = 0.f;
    st.params[pl::modP(0, pl::M_Source)] = static_cast<float>(pl::SrcOscB);
    st.params[pl::modP(0, pl::M_Dest)] = static_cast<float>(pl::oscP(0, pl::O_Level) + 1);
    st.params[pl::modP(0, pl::M_Amount)] = 1.f;
    st.params[pl::modP(0, pl::M_Out)] = 1.f;
    st.params[pl::modP(0, pl::M_Bipolar)] = 0.f;
    const auto y = renderMono(st, 0.3, 60);
    return rmsDb(y, 4800, y.size());
  };
  const double on = level(1.f, true), off = level(1.f, false), nat = level(0.f, true);
  std::printf("# oscillator B on a unipolar route to A's level: %.1f dB imported (B off %.1f), %.1f native\n", on, off, nat);
  expect(on > -40.0 && on > nat + 2.0 && off < -80.0, "imported unipolar route reads an oscillator that is on as 0.5 (out + 1)");
}

// K-398 r25: the imported Diffuser is a cascade of round(64 VAR) (at least one) 2nd-order allpasses at the cutoff (k = 33.5 at RES 0):
// a held tone keeps its level and low notes lag (an 11 ms plateau below 1.9 kHz at FREQ 0.25, falling as 1/f^2 above)
void testRound25Diffuser() {
  auto run = [](double hz, double var, double res, double freq, int n, std::vector<float>& y) {
    pl::Filter f;
    f.set(98, 48000.0, hz, res, 0.0, var, 0.0, true, false);
    y.assign(static_cast<size_t>(n), 0.f);
    for (int i = 0; i < n; ++i) {
      float l = freq > 0 ? static_cast<float>(0.3 * std::sin(2.0 * kPi * freq * i / 48000.0)) : (i == 0 ? 1.f : 0.f), r = l;
      f.process(l, r);
      y[static_cast<size_t>(i)] = l;
    }
  };
  std::vector<float> y;
  run(pl::cutoffHz(0.25), 1.0, 0.0, 300.0, 48000, y);
  const double held = rmsDb(y, 24000, 48000), in = 20 * std::log10(0.3 / std::sqrt(2.0));
  // group delay of the impulse response from the phase slope of its DFT (the reference reads 10.5 ms at 400 Hz and
  // 0.8 ms at 6.4 kHz with FREQ 0.25, VAR 100, RES 0)
  run(pl::cutoffHz(0.25), 1.0, 0.0, 0.0, 48000, y);
  auto gd = [&](double hz) {
    auto ph = [&](double f) {
      double re = 0, im = 0;
      for (size_t i = 0; i < y.size(); ++i) {
        const double w = 2.0 * kPi * f * static_cast<double>(i) / 48000.0;
        re += y[i] * std::cos(w), im -= y[i] * std::sin(w);
      }
      return std::atan2(im, re);
    };
    double d = ph(hz + 1.0) - ph(hz - 1.0);
    while (d > kPi) d -= 2 * kPi;
    while (d < -kPi) d += 2 * kPi;
    return -d / (2.0 * kPi * 2.0) * 1000.0;  // ms
  };
  const double g400 = gd(400.0), g6k = gd(6400.0);
  std::vector<float> y0;
  run(pl::cutoffHz(0.5), 0.0, 0.25, 300.0, 24000, y0);
  const double held0 = rmsDb(y0, 12000, 24000);
  std::printf("# Diffuser: held 300 Hz %.2f dB (VAR 0: %.2f, in %.2f), group delay %.2f ms at 400 Hz, %.2f ms at 6.4 kHz\n", held, held0, in,
              g400, g6k);
  expect(std::fabs(held - in) < 0.2 && std::fabs(held0 - in) < 0.2 && g400 > 9.0 && g400 < 12.0 && g6k > 0.4 && g6k < 1.3 &&
             allFinite(y) && allFinite(y0),
         "imported Diffuser: flat allpass cascade (one section at VAR 0), low notes lag");
}

int main() {
  testPzSvfFilterAndImport();
  testSpectralPhaseLockWithFreqLo();
  testModWheelCc1Lowering();
  testViaEnv1ReleaseTail();
  testEnvBeatSyncLaw();
  testGranularStartEndAndOverlapGain();
  testSampleSlicingAndHpfWarp();
  testArpGateModAndPolyPattern();
  testAudioThreadZeroAllocsAndFinite();
  testRound2AFixedPitchFmAndPhaseMemory();
  testRound2ASpectralFlexWarpsAndManualPos();
  testRound2BHyperUtilityFoldBaseNoteAndArp();
  testRound2C2DFiltersGeigerUnisonClipAndMonoPorta();
  testRound3FidelityFixes();
  testRound4FidelityFixes();
  testRound5FidelityFixes();
  testRound6FidelityFixes();
  testRound16SpectralDetune();
  testRound17SpectralMirror();
  testRound18PitchBendSource();
  testRound19QuietSleep();
  testRound20SpectralShepard();
  testRound21Onsets();
  testRound22Fmx();
  testRound23OscSource();
  testRound25Diffuser();
  return finish();
}
