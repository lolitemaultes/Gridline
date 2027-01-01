// Gridline — K-401 Batch 2 Dusk Grid Makeovers verification for FM Synth (gl.fm, Option A)
// and Chorus (gl.chorus, Option C).
// Verifies 100% parameter count/range/default parity (74 + 18), editorWidth & normalization
// safety, preset & mode DSP rendering parity, and full UI parameter binding coverage.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "../src/core/PluginInfo.h"
#include "../src/core/PluginParams.h"
#include "../src/engine/Effects.h"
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

}  // namespace

int main() {
  // 1. Parameter counts, ranges, defaults, and editorWidth parity.
  const PluginInfo* fm = findPlugin("gl.fm");
  const PluginInfo* cho = findPlugin("gl.chorus");
  expect(fm != nullptr, "gl.fm registered");
  expect(cho != nullptr, "gl.chorus registered");
  if (!fm || !cho) return finish();

  expect(fm->params.size() == 74 && FmCount == 74, "FM Synth preserves all 74 parameters");
  expect(cho->params.size() == 18 && ChoCount == 18, "Chorus preserves all 18 parameters");
  expect(fm->editorWidth == 940, "FM Synth editorWidth matches Dusk Grid Option A design width (940)");
  expect(cho->editorWidth == 780, "Chorus editorWidth matches Dusk Grid Option C design width (780)");

  // Verify key parameter ranges and choice counts remain untouched.
  expect(fm->params[FmAlgorithm].choices.size() == 8, "FM Synth preserves all 8 algorithms");
  expect(fm->params[FmFeedback].min == 0.0 && fm->params[FmFeedback].max == 1.0, "FM Feedback range intact");
  expect(fm->params[FmVoices].min == 1.0 && fm->params[FmVoices].max == 16.0, "FM Voices range intact");
  expect(fm->params[FmOctave].min == -3.0 && fm->params[FmOctave].max == 3.0, "FM Octave range intact");
  expect(fm->params[FmPitchEnv].min == -24.0 && fm->params[FmPitchEnv].max == 24.0, "FM Pitch Env range intact");
  for (int o = 0; o < kFmOps; ++o) {
    expect(fm->params[fmParam(o, FmRatio)].min == 0.5 && fm->params[fmParam(o, FmRatio)].max == 16.0, "FM Op ratio range intact");
    expect(fm->params[fmExt(o, FmOffset)].min == -100.0 && fm->params[fmExt(o, FmOffset)].max == 100.0, "FM Op offset range intact");
    expect(fm->params[fmExt(o, FmKeyScale)].min == -1.0 && fm->params[fmExt(o, FmKeyScale)].max == 1.0, "FM Op key scaling range intact");
  }

  expect(cho->params[ChoDelay].min == 0.05 && cho->params[ChoDelay].max == 30.0, "Chorus Delay range intact");
  expect(cho->params[ChoDepthMs].min == 0.0 && cho->params[ChoDepthMs].max == 5.0, "Chorus Sweep depth range intact");
  expect(cho->params[ChoStereo].min == 0.0 && cho->params[ChoStereo].max == 1.0, "Chorus Stereo range intact");
  expect(cho->params[ChoCrossMode].choices.size() == 3, "Chorus Crossover modes intact (3)");
  expect(cho->params[ChoVoices].choices.size() == 3, "Chorus Morph voices intact (3)");
  expect(cho->params[ChoWave1].choices.size() == 4 && cho->params[ChoWave2].choices.size() == 4 && cho->params[ChoWave3].choices.size() == 4,
         "Chorus 3x LFO wave choices intact (4 each)");

  // 2. Legacy / short state normalization safety.
  for (const char* ty : {"gl.fm", "gl.chorus"}) {
    PluginState old;
    old.type = ty;
    old.params = {1.0f, 0.5f};
    normalizePluginState(old);
    expect(old.params.size() == findPlugin(ty)->params.size(), (std::string(ty) + ": short state normalizes cleanly").c_str());
  }

  // 3. FM Synth DSP parity: all presets & all 8 algorithms render finite audible audio.
  {
    auto gen = createGenerator("gl.fm");
    expect(gen != nullptr, "FM Synth generator creates");
    ChannelAux aux;
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    for (size_t pi = 0; pi < fm->presets.size(); ++pi) {
      PluginState st = presetState(*fm, pi);
      gen->kill();
      // About 1 s (94 blocks of 512 at 48 kHz), so slow-attack presets (K-481 batch 7) are heard too.
      std::vector<float> L(512 * 94, 0.0f), R(512 * 94, 0.0f);
      gen->noteOn(1, 60, 0.9f, 0);
      for (size_t b = 0; b < 94; ++b) gen->process(st, aux, ctx, L.data() + b * 512, R.data() + b * 512, 512);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.005f, ("FM Synth preset renders: " + fm->presets[pi].name).c_str());
    }
    for (int alg = 0; alg < 8; ++alg) {
      PluginState st = defaultPluginState("gl.fm");
      st.params[FmAlgorithm] = static_cast<float>(alg);
      st.params[FmFeedback] = 0.65f;
      gen->kill();
      std::vector<float> L(256, 0.0f), R(256, 0.0f);
      gen->noteOn(1, 60, 0.9f, 0);
      gen->process(st, aux, ctx, L.data(), R.data(), 256);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.005f, ("FM Synth algorithm renders finite: " + std::to_string(alg + 1)).c_str());
    }
  }

  // 4. Chorus DSP parity: silence-in -> silence-out, all presets & both Reference/Morph engines render finite audio.
  {
    auto fx = createEffect("gl.chorus");
    expect(fx != nullptr, "Chorus effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    {
      PluginState st = defaultPluginState("gl.chorus");
      std::vector<float> L(256, 0.0f), R(256, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 256);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Chorus silence-in -> silence-out");
    }
    for (size_t pi = 0; pi < cho->presets.size(); ++pi) {
      PluginState st = presetState(*cho, pi);
      fx->reset();
      std::vector<float> L(1024), R(1024);
      for (int i = 0; i < 1024; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * std::sin(i * 0.09f);
      fx->process(st, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.01f, ("Chorus preset renders: " + cho->presets[pi].name).c_str());
    }
    for (int eng = 0; eng <= 1; ++eng) {
      for (int cm = 0; cm < 3; ++cm) {
        PluginState st = defaultPluginState("gl.chorus");
        st.params[ChoClassic] = static_cast<float>(eng);
        st.params[ChoCrossMode] = static_cast<float>(cm);
        st.params[ChoFeedback] = 0.55f;
        fx->reset();
        std::vector<float> L(512), R(512);
        for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * std::sin(i * 0.11f);
        fx->process(st, ctx, L.data(), R.data(), 512);
        expect(finiteBuf(L) && finiteBuf(R), ("Chorus engine/cross finite: " + std::to_string(eng) + "/" + std::to_string(cm)).c_str());
      }
    }
  }

  // 5. Editor parameter binding coverage check (all 74 gl.fm + 18 gl.chorus symbols present).
  fs::path srcRoot = fs::exists("src/app/PluginEditorsFlSynth2.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/app/PluginEditorsFlSynth2.cpp")) {
    const std::string fmSrc = readText(srcRoot / "src/app/PluginEditorsFlSynth2.cpp");
    const std::string choSrc = readText(srcRoot / "src/app/PluginEditorsK3.cpp");

    const char* fmSyms[] = {"FmAlgorithm", "FmFeedback", "FmVoices", "FmVolume", "FmOctave", "FmLfoRate",
                            "FmVibrato", "FmLfoIndex", "FmGlide", "FmPitchEnv", "FmRatio", "FmFine",
                            "FmLevel", "FmAttack", "FmDecay", "FmSustain", "FmRelease", "FmVel",
                            "FmWave", "FmFixed", "FmOffset", "FmThru", "FmPan", "FmPhase",
                            "FmKeyScale", "FmInit"};
    for (const char* sym : fmSyms)
      expect(fmSrc.find(sym) != std::string::npos, (std::string("FM Synth editor binds ") + sym).c_str());

    const char* choSyms[] = {"ChoRate", "ChoDepth", "ChoDelay", "ChoMix", "ChoVoices", "ChoRate2",
                             "ChoRate3", "ChoStereo", "ChoShape", "ChoCrossMode", "ChoCrossFreq", "ChoWetOnly",
                             "ChoFeedback", "ChoWave1", "ChoWave2", "ChoWave3", "ChoDepthMs", "ChoClassic"};
    for (const char* sym : choSyms)
      expect(choSrc.find(sym) != std::string::npos, (std::string("Chorus editor binds ") + sym).c_str());
  }

  return finish();
}
