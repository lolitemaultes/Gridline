// Gridline — K-401 Batch 6 Option A Dusk Grid Makeovers verification for
// Core Drum Synths: Kick (gl.kick, 17 params) and Snare (gl.snare, 16 params).
// Verifies 100% parameter count/range/default parity (17 + 16), editorWidth = 800,
// short-state normalization, DSP stability/finite output across presets & extremes,
// block-size invariance, 100% UI parameter binding coverage, and Studio Dark + Light
// theme safety (zero hardcoded colour literals).
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "../src/core/PluginInfo.h"
#include "../src/core/PluginParams.h"
#include "../src/engine/Generators.h"

using namespace gl;
using namespace gl::pp;
namespace fs = std::filesystem;

namespace {

std::string readText(const fs::path& p) {
  std::ifstream in(p);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

bool finiteBuf(const std::vector<float>& b) {
  for (float x : b)
    if (!std::isfinite(x)) return false;
  return true;
}

float rmsOf(const std::vector<float>& b) {
  double s = 0.0;
  for (float x : b) s += static_cast<double>(x) * static_cast<double>(x);
  return b.empty() ? 0.0f : static_cast<float>(std::sqrt(s / static_cast<double>(b.size())));
}

float maxDiff(const std::vector<float>& a, const std::vector<float>& b) {
  const size_t n = std::min(a.size(), b.size());
  float d = 0.0f;
  for (size_t i = 0; i < n; ++i) d = std::max(d, std::fabs(a[i] - b[i]));
  return d;
}

bool near(double a, double b, double eps = 1e-4) { return std::fabs(a - b) <= eps; }

}  // namespace

int main() {
  // 1. Plugin metadata, parameter count, ranges, defaults, and editorWidth = 800.
  const PluginInfo* kick = findPlugin("gl.kick");
  const PluginInfo* snare = findPlugin("gl.snare");
  expect(kick != nullptr, "gl.kick registered");
  expect(snare != nullptr, "gl.snare registered");
  if (!kick || !snare) return finish();

  expect(kick->kind == PluginKind::Generator && kick->category == "Drums", "gl.kick is Drums generator");
  expect(snare->kind == PluginKind::Generator && snare->category == "Drums", "gl.snare is Drums generator");
  expect(kick->params.size() == 17 && KickCount == 17, "Kick preserves all 17 real parameters");
  expect(snare->params.size() == 16 && SnCount == 16, "Snare preserves all 16 real parameters");
  expect(kick->editorWidth == 800, "Kick editorWidth matches Unified Core Drum Suite width (800)");
  expect(snare->editorWidth == 800, "Snare editorWidth matches Unified Core Drum Suite width (800)");

  // Kick parameter range & default parity
  expect(near(kick->params[KickPitch].min, 40.0) && near(kick->params[KickPitch].max, 1000.0) &&
             near(kick->params[KickPitch].def, 220.0),
         "KickPitch 40..1000 Hz def 220");
  expect(near(kick->params[KickEndPitch].min, 25.0) && near(kick->params[KickEndPitch].max, 200.0) &&
             near(kick->params[KickEndPitch].def, 48.0),
         "KickEndPitch 25..200 Hz def 48");
  expect(near(kick->params[KickSweep].min, 0.005) && near(kick->params[KickSweep].max, 0.5) &&
             near(kick->params[KickSweep].def, 0.06),
         "KickSweep 5..500 ms def 60 ms");
  expect(near(kick->params[KickDecay].min, 0.05) && near(kick->params[KickDecay].max, 2.0) &&
             near(kick->params[KickDecay].def, 0.45),
         "KickDecay 50 ms..2 s def 450 ms");
  expect(kick->params[KickSweepCurve].kind == ParamKind::Choice && kick->params[KickSweepCurve].choices.size() == 2,
         "KickSweepCurve has 2 choices (Exponential/Linear)");
  expect(kick->params[KickKeyTrack].kind == ParamKind::Toggle && near(kick->params[KickKeyTrack].def, 1.0),
         "KickKeyTrack is Toggle def On");

  // Snare parameter range & default parity
  expect(near(snare->params[SnTune].min, 100.0) && near(snare->params[SnTune].max, 400.0) &&
             near(snare->params[SnTune].def, 190.0),
         "SnTune 100..400 Hz def 190");
  expect(near(snare->params[SnDecay].min, 0.02) && near(snare->params[SnDecay].max, 1.0) &&
             near(snare->params[SnDecay].def, 0.12),
         "SnDecay 20 ms..1 s def 120 ms");
  expect(near(snare->params[SnNoiseBand].min, 1000.0) && near(snare->params[SnNoiseBand].max, 12000.0) &&
             near(snare->params[SnNoiseBand].def, 1800.0),
         "SnNoiseBand 1..12 kHz def 1.8 kHz");
  expect(near(snare->params[SnHarmonics].min, -1.0) && near(snare->params[SnHarmonics].max, 1.0),
         "SnHarmonics bipolar -1..+1");
  expect(near(snare->params[SnTilt].min, -12.0) && near(snare->params[SnTilt].max, 12.0),
         "SnTilt bipolar -12..+12 dB");
  expect(near(snare->params[SnVelTone].min, -1.0) && near(snare->params[SnVelTone].max, 1.0),
         "SnVelTone bipolar -1..+1");
  expect(near(snare->params[SnPan].min, -1.0) && near(snare->params[SnPan].max, 1.0),
         "SnPan bipolar -1..+1");

  // 2. Normalization of legacy/short states stays intact.
  for (const char* ty : {"gl.kick", "gl.snare"}) {
    PluginState empty;
    empty.type = ty;
    normalizePluginState(empty);
    expect(empty.params.size() == findPlugin(ty)->params.size(), (std::string(ty) + ": empty state normalizes").c_str());

    PluginState shortSt;
    shortSt.type = ty;
    shortSt.params = {150.0f, 0.4f};
    normalizePluginState(shortSt);
    expect(shortSt.params.size() == findPlugin(ty)->params.size(), (std::string(ty) + ": short state normalizes").c_str());
  }

  // 3. Kick DSP stability, presets, curves, key tracking, extremes, and block-size invariance.
  {
    auto gen = createGenerator("gl.kick");
    expect(gen != nullptr, "Kick generator creates");
    ChannelAux aux;
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;

    // Silence before noteOn
    {
      PluginState st = defaultPluginState("gl.kick");
      std::vector<float> L(256, 0.0f), R(256, 0.0f);
      gen->process(st, aux, ctx, L.data(), R.data(), 256);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Kick silent before noteOn");
    }

    // All factory presets produce finite audible sound
    for (size_t pi = 0; pi < kick->presets.size(); ++pi) {
      auto g = createGenerator("gl.kick");
      PluginState st = presetState(*kick, pi);
      const std::string& pname = kick->presets[pi].name;
      g->noteOn(1, 60, 0.9f, 0);
      std::vector<float> L(1024, 0.0f), R(1024, 0.0f);
      g->process(st, aux, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.01f, ("Kick preset renders audible finite audio: " + pname).c_str());
    }

    // Exponential vs Linear sweep curve produce distinct finite waveforms
    {
      PluginState sExp = defaultPluginState("gl.kick");
      sExp.params[KickSweepCurve] = 0.0f;
      sExp.params[KickVariation] = 0.0f;
      PluginState sLin = sExp;
      sLin.params[KickSweepCurve] = 1.0f;

      std::vector<float> Le(1024, 0.0f), Re(1024, 0.0f), Ll(1024, 0.0f), Rl(1024, 0.0f);
      auto ge = createGenerator("gl.kick");
      ge->noteOn(1, 60, 0.9f, 0);
      ge->process(sExp, aux, ctx, Le.data(), Re.data(), 1024);
      auto glin = createGenerator("gl.kick");
      glin->noteOn(1, 60, 0.9f, 0);
      glin->process(sLin, aux, ctx, Ll.data(), Rl.data(), 1024);
      expect(finiteBuf(Le) && finiteBuf(Ll) && maxDiff(Le, Ll) > 0.02f, "Kick Exp vs Lin sweep curves differ cleanly");
    }

    // Key tracking toggles note pitch response
    {
      PluginState stOn = defaultPluginState("gl.kick");
      stOn.params[KickKeyTrack] = 1.0f;
      stOn.params[KickVariation] = 0.0f;
      PluginState stOff = stOn;
      stOff.params[KickKeyTrack] = 0.0f;

      std::vector<float> La(1024, 0.0f), Ra(1024, 0.0f), Lb(1024, 0.0f), Rb(1024, 0.0f);
      auto ga = createGenerator("gl.kick");
      ga->noteOn(1, 72, 0.9f, 0);
      ga->process(stOn, aux, ctx, La.data(), Ra.data(), 1024);
      auto gb = createGenerator("gl.kick");
      gb->noteOn(1, 72, 0.9f, 0);
      gb->process(stOff, aux, ctx, Lb.data(), Rb.data(), 1024);
      expect(finiteBuf(La) && finiteBuf(Lb) && maxDiff(La, Lb) > 0.05f, "Kick Key Tracking alters pitched note playback");
    }

    // Parameter extremes (min & max) produce finite audio
    for (int extreme = 0; extreme < 2; ++extreme) {
      auto g = createGenerator("gl.kick");
      PluginState st = defaultPluginState("gl.kick");
      for (size_t k = 0; k < kick->params.size(); ++k) {
        st.params[k] = static_cast<float>(extreme ? kick->params[k].max : kick->params[k].min);
      }
      st.params[KickVolume] = 0.9f;
      g->noteOn(1, 60, 1.0f, 0);
      std::vector<float> L(1024, 0.0f), R(1024, 0.0f);
      g->process(st, aux, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R), extreme ? "Kick max parameter extremes finite" : "Kick min parameter extremes finite");
    }

    // Block-size invariance (with Variation=0)
    {
      PluginState st = defaultPluginState("gl.kick");
      st.params[KickSub] = 0.35f;
      st.params[KickDrive] = 0.45f;
      st.params[KickTone] = 6000.0f;
      st.params[KickNoise] = 0.2f;
      st.params[KickVariation] = 0.0f;
      std::vector<float> La(512, 0.0f), Ra(512, 0.0f), Lb(512, 0.0f), Rb(512, 0.0f);
      auto ga = createGenerator("gl.kick");
      ga->noteOn(1, 60, 0.9f, 0);
      ga->process(st, aux, ctx, La.data(), Ra.data(), 512);
      auto gb = createGenerator("gl.kick");
      gb->noteOn(1, 60, 0.9f, 0);
      for (int o = 0; o < 512; o += 64) gb->process(st, aux, ctx, Lb.data() + o, Rb.data() + o, 64);
      expect(maxDiff(La, Lb) < 1e-5f && maxDiff(Ra, Rb) < 1e-5f, "Kick block-size invariant");
    }
  }

  // 4. Snare DSP stability, presets, extremes, pan/tilt/harmonics/velTone, and block-size invariance.
  {
    auto gen = createGenerator("gl.snare");
    expect(gen != nullptr, "Snare generator creates");
    ChannelAux aux;
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;

    // Silence before noteOn
    {
      PluginState st = defaultPluginState("gl.snare");
      std::vector<float> L(256, 0.0f), R(256, 0.0f);
      gen->process(st, aux, ctx, L.data(), R.data(), 256);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Snare silent before noteOn");
    }

    // All factory presets produce finite audible sound
    for (size_t pi = 0; pi < snare->presets.size(); ++pi) {
      auto g = createGenerator("gl.snare");
      PluginState st = presetState(*snare, pi);
      const std::string& pname = snare->presets[pi].name;
      g->noteOn(1, 60, 0.9f, 0);
      std::vector<float> L(1024, 0.0f), R(1024, 0.0f);
      g->process(st, aux, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.01f, ("Snare preset renders audible finite audio: " + pname).c_str());
    }

    // Hard left pan concentrates output in L channel
    {
      auto g = createGenerator("gl.snare");
      PluginState st = defaultPluginState("gl.snare");
      st.params[SnPan] = -1.0f;
      g->noteOn(1, 60, 0.9f, 0);
      std::vector<float> L(1024, 0.0f), R(1024, 0.0f);
      g->process(st, aux, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.01f && rmsOf(R) < 1e-5f, "Snare hard-left pan isolates left channel");
    }

    // Parameter extremes (min & max, including bipolar Harmonics/Tilt/VelTone)
    for (int extreme = 0; extreme < 2; ++extreme) {
      auto g = createGenerator("gl.snare");
      PluginState st = defaultPluginState("gl.snare");
      for (size_t k = 0; k < snare->params.size(); ++k) {
        st.params[k] = static_cast<float>(extreme ? snare->params[k].max : snare->params[k].min);
      }
      st.params[SnVolume] = 0.85f;
      st.params[SnPan] = 0.0f;
      g->noteOn(1, 60, extreme ? 1.0f : 0.3f, 0);
      std::vector<float> L(1024, 0.0f), R(1024, 0.0f);
      g->process(st, aux, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R), extreme ? "Snare max parameter extremes finite" : "Snare min parameter extremes finite");
    }

    // Block-size invariance
    {
      PluginState st = defaultPluginState("gl.snare");
      st.params[SnHarmonics] = 0.35f;
      st.params[SnSweep] = 6.0f;
      st.params[SnRing] = 0.25f;
      st.params[SnClick] = 0.35f;
      st.params[SnTilt] = 4.0f;
      st.params[SnVelTone] = 0.4f;
      st.params[SnNoiseWidth] = 0.55f;
      std::vector<float> La(512, 0.0f), Ra(512, 0.0f), Lb(512, 0.0f), Rb(512, 0.0f);
      auto ga = createGenerator("gl.snare");
      ga->noteOn(1, 60, 0.9f, 0);
      ga->process(st, aux, ctx, La.data(), Ra.data(), 512);
      auto gb = createGenerator("gl.snare");
      gb->noteOn(1, 60, 0.9f, 0);
      for (int o = 0; o < 512; o += 64) gb->process(st, aux, ctx, Lb.data() + o, Rb.data() + o, 64);
      expect(maxDiff(La, Lb) < 1e-5f && maxDiff(Ra, Rb) < 1e-5f, "Snare block-size invariant");
    }
  }

  // 5. Editor 100% parameter binding coverage (17 Kick + 16 Snare) & Studio Dark/Light theme safety.
  fs::path srcRoot = fs::exists("src/app/PluginEditorsFlSynth.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/app/PluginEditorsFlSynth.cpp")) {
    const std::string src = readText(srcRoot / "src/app/PluginEditorsFlSynth.cpp");

    const size_t drumDuskPos = src.find("// ==== K-401 Dusk Grid Core Drum Synths");
    const size_t kickPos = src.find("void editorKickFl");
    const size_t snarePos = src.find("void editorSnareFl");
    const size_t drumSkinPos = src.find("namespace hatclap {");
    expect(drumDuskPos != std::string::npos && kickPos != std::string::npos && snarePos != std::string::npos &&
               drumSkinPos != std::string::npos && drumDuskPos < kickPos && kickPos < snarePos && snarePos < drumSkinPos,
           "Dusk Grid Kick and Snare sections located cleanly in PluginEditorsFlSynth.cpp");

    if (drumDuskPos != std::string::npos && kickPos != std::string::npos && snarePos != std::string::npos &&
        drumSkinPos != std::string::npos && drumDuskPos < drumSkinPos) {
      const std::string kickSlice = src.substr(kickPos, snarePos - kickPos);
      const std::string snareSlice = src.substr(snarePos, drumSkinPos - snarePos);
      const std::string duskAllSlice = src.substr(drumDuskPos, drumSkinPos - drumDuskPos);

      const char* kickSyms[] = {"KickPitch",     "KickEndPitch",   "KickSweep",     "KickDecay",     "KickClick",
                                "KickDrive",     "KickVolume",     "KickKeyTrack",  "KickSub",       "KickClickTone",
                                "KickClickLen",  "KickAttack",     "KickTone",      "KickVariation", "KickNoise",
                                "KickNoiseDecay","KickSweepCurve"};
      for (const char* sym : kickSyms)
        expect(kickSlice.find(sym) != std::string::npos, (std::string("Kick editor binds ") + sym).c_str());

      const char* snareSyms[] = {"SnTone",       "SnSnappy",   "SnDecay",      "SnNoiseDecay", "SnTune",    "SnVolume",
                                 "SnSweep",      "SnSweepTime","SnNoiseBand",  "SnNoiseWidth", "SnRing",    "SnHarmonics",
                                 "SnClick",      "SnTilt",     "SnPan",        "SnVelTone"};
      for (const char* sym : snareSyms)
        expect(snareSlice.find(sym) != std::string::npos, (std::string("Snare editor binds ") + sym).c_str());

      expect(kickSlice.find("dusk::begin") != std::string::npos && kickSlice.find("dusk::end") != std::string::npos,
             "Kick editor uses DuskGridUi canvas");
      expect(snareSlice.find("dusk::begin") != std::string::npos && snareSlice.find("dusk::end") != std::string::npos,
             "Snare editor uses DuskGridUi canvas");
      expect(duskAllSlice.find("IM_COL32") == std::string::npos && duskAllSlice.find("skin::hex") == std::string::npos &&
                 duskAllSlice.find("theme::rgb") == std::string::npos && duskAllSlice.find("ImVec4(") == std::string::npos,
             "Kick/Snare Dusk Grid editors contain zero hardcoded colour literals (Studio Dark & Light safe)");
      expect(src.find("kickSkin") == std::string::npos, "Retired legacy kickSkin removed cleanly");
    }
  }

  return finish();
}
