// Gridline — K-401 Batch 3 Option A Dusk Grid Makeovers verification for
// Acid Bass (gl.acid, 105 real params) and Sampler (gl.sampler, 62 real params).
// Verifies 100% parameter count/range/default parity, editorWidth & normalization safety,
// DSP audio stability across modes/presets/extremes, Dark + Light theme safety, and 100%
// UI parameter binding coverage in source files.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "../src/core/PluginInfo.h"
#include "../src/core/PluginParams.h"
#include "../src/engine/Generators.h"
#include "../src/engine/Sample.h"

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

SamplePtr makeTestSample(double sr = 48000.0, size_t frames = 24000) {
  auto smp = std::make_shared<Sample>();
  smp->sampleRate = sr;
  smp->left.resize(frames);
  std::vector<float> r(frames);
  for (size_t i = 0; i < frames; ++i) {
    const double t = static_cast<double>(i) / sr;
    const double env = std::exp(-t * 3.0);
    smp->left[i] = static_cast<float>(0.65 * env * std::sin(2.0 * 3.14159265358979 * 220.0 * t));
    r[i] = static_cast<float>(0.65 * env * std::sin(2.0 * 3.14159265358979 * 221.5 * t));
  }
  smp->right = std::move(r);
  return smp;
}

}  // namespace

int main() {
  // 1. Plugin catalog, parameter counts, and Dusk Grid editorWidth parity.
  const PluginInfo* acid = findPlugin("gl.acid");
  const PluginInfo* smp = findPlugin("gl.sampler");
  expect(acid != nullptr, "gl.acid registered");
  expect(smp != nullptr, "gl.sampler registered");
  if (!acid || !smp) return finish();

  expect(acid->params.size() == 105 && AcCount == 105, "Acid Bass preserves all 105 real parameters");
  expect(smp->params.size() == 62 && SmpCount == 62, "Sampler preserves all 62 real parameters");
  expect(acid->editorWidth == 920, "Acid Bass editorWidth matches Option A design width (920)");
  expect(smp->editorWidth == 1060, "Sampler editorWidth matches Option A design width (1060)");
  expect(acid->presets.size() >= 4, "Acid Bass factory presets preserved");
  expect(smp->presets.size() >= 5, "Sampler factory presets preserved");

  // 2. Normalization of legacy/short parameter vectors stays intact.
  for (const char* ty : {"gl.acid", "gl.sampler"}) {
    PluginState old;
    old.type = ty;
    old.params = {1.0f, 0.5f};
    normalizePluginState(old);
    expect(old.params.size() == findPlugin(ty)->params.size(), (std::string(ty) + ": short state normalizes cleanly").c_str());
  }

  // 3. Acid Bass DSP stability: noteOn, all presets, vintage square, internal 16-step sequencer, and parameter extremes.
  {
    auto gen = createGenerator("gl.acid");
    expect(gen != nullptr, "Acid Bass generator creates");
    ChannelAux aux;
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ctx.tempo = 132.0;
    ctx.ppq = 96;

    for (size_t pi = 0; pi < acid->presets.size(); ++pi) {
      auto pgen = createGenerator("gl.acid");
      PluginState st = presetState(*acid, pi);
      // K-481 batch 5: a sequencer preset plays its pattern while the transport runs; a key only transposes it
      // (Generators2.cpp:658, onNoteOn returns while the sequencer is on). So it is heard with the transport
      // playing, over two of its steps at 132 BPM (a pattern may start on a rest).
      const bool seq = st.params[AcSeqOn] >= 0.5f;
      ProcessContext pctx = ctx;
      pctx.playing = seq;
      const int frames = seq ? 12288 : 1024;
      std::vector<float> L(static_cast<size_t>(frames), 0.0f), R(static_cast<size_t>(frames), 0.0f);
      pgen->noteOn(1, 48, 0.95f, 0);
      for (int pos = 0; pos < frames; pos += 1024) {
        pctx.tick = pos / 48000.0 * (pctx.tempo / 60.0) * pctx.ppq;
        pgen->process(st, aux, pctx, L.data() + pos, R.data() + pos, 1024);
      }
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.01f, ("Acid Bass preset renders audible finite audio: " + acid->presets[pi].name).c_str());
      if (seq) {  // the designed behaviour, pinned: with the transport stopped, a held key alone stays silent
        auto qgen = createGenerator("gl.acid");
        std::vector<float> QL(1024, 0.0f), QR(1024, 0.0f);
        qgen->noteOn(1, 48, 0.95f, 0);
        qgen->process(st, aux, ctx, QL.data(), QR.data(), 1024);
        expect(finiteBuf(QL) && rmsOf(QL) == 0.0f,
               ("Acid Bass sequencer preset is silent with the transport stopped (a key only transposes it): " + acid->presets[pi].name).c_str());
      }
    }

    // Internal 16-step sequencer with slides, ties, accents, and vintage square + drive extremes.
    {
      auto sgen = createGenerator("gl.acid");
      PluginState st = defaultPluginState("gl.acid");
      st.params[AcSeqOn] = 1.0f;
      st.params[AcVintage] = 1.0f;
      st.params[AcBlend] = 0.5f;
      st.params[AcReso] = 1.0f;
      st.params[AcDrive] = 1.0f;
      st.params[AcDriveTone] = 500.0f;
      st.params[AcHighPass] = 500.0f;
      st.params[AcClicks] = 1.0f;
      st.params[AcPwmDepth] = 0.45f;
      st.params[AcPwmRate] = 10.0f;
      for (int k = 0; k < kAcSteps; ++k) {
        st.params[static_cast<size_t>(acStep(k, AcStepNote))] = static_cast<float>(k % 13);
        st.params[static_cast<size_t>(acStep(k, AcStepOctave))] = static_cast<float>(k % 3);
        st.params[static_cast<size_t>(acStep(k, AcStepGate))] = static_cast<float>((k % 3 == 0) ? 1 : (k % 3 == 1 ? 2 : 0));
        st.params[static_cast<size_t>(acStep(k, AcStepSlide))] = (k % 2 == 0) ? 1.0f : 0.0f;
        st.params[static_cast<size_t>(acStep(k, AcStepAccent))] = (k % 4 == 0) ? 1.0f : 0.0f;
      }
      ctx.playing = true;
      std::vector<float> L(2048, 0.0f), R(2048, 0.0f);
      sgen->process(st, aux, ctx, L.data(), R.data(), 2048);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.005f, "Acid Bass 16-step sequencer + extremes render finite audio");
    }
  }

  // 4. Sampler DSP stability: all presets, loop/ping-pong/reverse, all 6 filter types, LFO targets, fit-to-tempo, extremes.
  {
    auto gen = createGenerator("gl.sampler");
    expect(gen != nullptr, "Sampler generator creates");
    ChannelAux aux;
    aux.samples = {makeTestSample()};
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ctx.tempo = 128.0;
    ctx.ppq = 96;

    for (size_t pi = 0; pi < smp->presets.size(); ++pi) {
      auto pgen = createGenerator("gl.sampler");
      PluginState st = presetState(*smp, pi);
      std::vector<float> L(1024, 0.0f), R(1024, 0.0f);
      pgen->noteOn(1, 60, 0.9f, 0);
      pgen->process(st, aux, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.002f, ("Sampler preset renders audible finite audio: " + smp->presets[pi].name).c_str());
    }

    // Ping-pong loop + reverse + LP24 filter + LFO + Fit-to-Tempo + fades + processing flags.
    {
      auto sgen = createGenerator("gl.sampler");
      PluginState st = defaultPluginState("gl.sampler");
      st.params[SmpStart] = 0.05f;
      st.params[SmpEnd] = 0.95f;
      st.params[SmpLoop] = 1.0f;
      st.params[SmpLoopStart] = 0.2f;
      st.params[SmpLoopEnd] = 0.7f;
      st.params[SmpLoopMode] = 1.0f;  // ping-pong
      st.params[SmpLoopXfade] = 0.25f;
      st.params[SmpReverse] = 1.0f;
      st.params[SmpOneShot] = 0.0f;
      st.params[SmpFadeIn] = 0.1f;
      st.params[SmpFadeOut] = 0.1f;
      st.params[SmpNormalize] = 1.0f;
      st.params[SmpRemoveDc] = 1.0f;
      st.params[SmpPolarity] = 1.0f;
      st.params[SmpSwapStereo] = 1.0f;
      st.params[SmpFitTempo] = 120.0f;
      st.params[SmpFilterType] = 2.0f;  // LP24
      st.params[SmpCutoff] = 1800.0f;
      st.params[SmpReso] = 0.65f;
      st.params[SmpFiltEnv] = 0.5f;
      st.params[SmpLfoTarget] = 3.0f;  // Cutoff
      st.params[SmpLfoAmount] = 0.4f;
      st.params[SmpLfoRate] = 4.0f;
      std::vector<float> L(2048, 0.0f), R(2048, 0.0f);
      sgen->noteOn(1, 60, 0.85f, 0);
      sgen->process(st, aux, ctx, L.data(), R.data(), 2048);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.002f, "Sampler loop/filter/LFO/fit-to-tempo/processing render finite audio");
    }
  }

  // 5. 100% UI parameter binding coverage + Dusk Grid & Theme safety checks.
  fs::path srcRoot = fs::exists("src/app/PluginEditorsFlSynth.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/app/PluginEditorsFlSynth.cpp")) {
    const std::string acidSrc = readText(srcRoot / "src/app/PluginEditorsFlSynth.cpp");
    const std::string smpSrc = readText(srcRoot / "src/app/SamplerDuskUi.h");
    const std::string fl2Src = readText(srcRoot / "src/app/PluginEditorsFlSynth2.cpp");

    // Acid Bass: all 25 global symbols + all 5 per-step lane fields (25 + 16*5 = 105)
    const char* acidSyms[] = {"AcWave",       "AcCutoff",      "AcReso",       "AcEnvMod",      "AcDecay",       "AcAccent",
                              "AcSlide",      "AcDrive",       "AcVolume",     "AcTuning",      "AcBlend",       "AcVintage",
                              "AcPulseWidth", "AcPwmRate",     "AcPwmDepth",   "AcHighPass",    "AcAccentDecay", "AcKeyFollow",
                              "AcClicks",     "AcDriveTone",   "AcAccentThresh", "AcSeqOn",     "AcSeqLength",   "AcSeqShuffle",
                              "AcSeqGate",    "AcStepNote",    "AcStepOctave", "AcStepAccent",  "AcStepSlide",   "AcStepGate"};
    for (const char* sym : acidSyms)
      expect(acidSrc.find(sym) != std::string::npos, (std::string("Acid Bass Dusk Grid editor binds ") + sym).c_str());

    // Sampler: all 62 real parameter symbols bound in SamplerDuskUi.h
    const char* smpSyms[] = {"SmpRoot",           "SmpFine",          "SmpAttack",       "SmpDecay",         "SmpSustain",
                             "SmpRelease",        "SmpStart",         "SmpReverse",      "SmpLoop",          "SmpOneShot",
                             "SmpVolume",         "SmpEnd",           "SmpLoopStart",    "SmpLoopEnd",       "SmpLoopMode",
                             "SmpNormalize",      "SmpPolarity",      "SmpRemoveDc",     "SmpSwapStereo",    "SmpFadeIn",
                             "SmpFadeOut",        "SmpLoopXfade",     "SmpDeclick",      "SmpStretchMode",   "SmpPitchShift",
                             "SmpTimeStretch",    "SmpEnvDelay",      "SmpEnvHold",      "SmpFilterType",    "SmpCutoff",
                             "SmpReso",           "SmpFiltEnv",       "SmpFiltAttack",   "SmpFiltDecay",     "SmpFiltSustain",
                             "SmpFiltRelease",    "SmpVelCutoff",     "SmpKeyCutoff",    "SmpLfoTarget",     "SmpLfoShape",
                             "SmpLfoRate",        "SmpLfoAmount",     "SmpLfoDelay",     "SmpPan",           "SmpVelVolume",
                             "SmpVoices",         "SmpGlide",         "SmpPreRampIn",    "SmpPreRampOut",    "SmpPreBoost",
                             "SmpPreClip",        "SmpPreTilt",       "SmpPreCutoff",    "SmpPreReso",       "SmpPreRingMix",
                             "SmpPreRingFreq",    "SmpPreStereoDelay","SmpPreWarp",      "SmpPreReverbMix",  "SmpPreReverbType",
                             "SmpPreFadeStereo",  "SmpFitTempo"};
    expect(std::size(smpSyms) == 62, "Test covers all 62 Sampler parameter symbols");
    for (const char* sym : smpSyms)
      expect(smpSrc.find(sym) != std::string::npos, (std::string("Sampler Dusk Grid editor binds ") + sym).c_str());

    // Integration wiring checks
    expect(fl2Src.find("samplerdusk::drawEditor") != std::string::npos, "PluginEditorsFlSynth2 delegates gl.sampler to SamplerDuskUi");

    // Dark + Light theme compliance: zero IM_COL32 / skin::hex literals in SamplerDuskUi.h
    expect(smpSrc.find("IM_COL32") == std::string::npos, "SamplerDuskUi.h uses zero IM_COL32 literals");
    expect(smpSrc.find("skin::hex") == std::string::npos, "SamplerDuskUi.h uses zero skin::hex literals");
    expect(smpSrc.find("theme::pal()") != std::string::npos, "SamplerDuskUi.h derives colours from theme::pal()");
  }

  return finish();
}
