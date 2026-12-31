// Gridline — K-401 Batch 8 Option A Dusk Grid Makeovers verification for
// #29 Pluck (gl.pluck, 9 real params) and #30 Granular (gl.granular, 22 real params + Sample Load).
// Verifies 100% parameter count/range/default parity, editorWidth & normalization safety,
// DSP stability & finite audible output across presets/modes/extremes, Dark + Light zero-literal
// theme safety, and complete UI binding + sample-loading coverage.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <regex>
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

int countLightNeutralLiterals(const std::string& src) {
  static const std::regex col32(R"(IM_COL32\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*(?:,\s*(\d+)\s*)?\))");
  static const std::regex fn(R"(\b(?:rgb|hex|litRole|content|lit)\(\s*0x([0-9A-Fa-f]{6})\b\s*(?:,\s*([0-9.]+)f?)?)");
  static const std::regex vec4(R"(ImVec4\(\s*([0-9.]+)f?\s*,\s*([0-9.]+)f?\s*,\s*([0-9.]+)f?\s*,\s*([0-9.]+)f?\s*\))");
  auto isLightNeutral = [](int r, int g, int b, float a) {
    const float lum = (0.2126f * static_cast<float>(r) + 0.7152f * static_cast<float>(g) + 0.0722f * static_cast<float>(b)) / 255.0f;
    return lum >= 0.6f && std::max({r, g, b}) - std::min({r, g, b}) < 48 && a >= 0.35f;
  };
  int count = 0;
  std::istringstream in(src);
  std::string line;
  while (std::getline(in, line)) {
    if (const auto c = line.find("//"); c != std::string::npos) line.resize(c);
    for (auto it = std::sregex_iterator(line.begin(), line.end(), col32); it != std::sregex_iterator(); ++it) {
      const float a = (*it)[4].matched ? std::stof((*it)[4].str()) / 255.0f : 1.0f;
      if (isLightNeutral(std::stoi((*it)[1].str()), std::stoi((*it)[2].str()), std::stoi((*it)[3].str()), a)) ++count;
    }
    for (auto it = std::sregex_iterator(line.begin(), line.end(), fn); it != std::sregex_iterator(); ++it) {
      const unsigned v = static_cast<unsigned>(std::stoul((*it)[1].str(), nullptr, 16));
      const float a = (*it)[2].matched ? std::stof((*it)[2].str()) : 1.0f;
      if (isLightNeutral(static_cast<int>((v >> 16) & 255), static_cast<int>((v >> 8) & 255), static_cast<int>(v & 255), a)) ++count;
    }
    for (auto it = std::sregex_iterator(line.begin(), line.end(), vec4); it != std::sregex_iterator(); ++it) {
      float c[4];
      bool unit = true;
      for (int k = 0; k < 4; ++k) c[k] = std::stof((*it)[k + 1].str()), unit = unit && c[k] <= 1.0f;
      if (unit && isLightNeutral(static_cast<int>(c[0] * 255), static_cast<int>(c[1] * 255), static_cast<int>(c[2] * 255), c[3])) ++count;
    }
  }
  return count;
}

SamplePtr makeTestStereoSample() {
  auto smp = std::make_shared<Sample>();
  smp->path = "test_pad.wav";
  smp->sampleRate = 44100.0;
  constexpr size_t kN = 44100;
  smp->left.resize(kN);
  smp->right.resize(kN);
  constexpr double kTwoPi = 6.28318530717958647692;
  for (size_t i = 0; i < kN; ++i) {
    const double t = static_cast<double>(i) / 44100.0;
    smp->left[i] = static_cast<float>(0.55 * std::sin(kTwoPi * 220.0 * t) + 0.25 * std::sin(kTwoPi * 440.0 * t));
    smp->right[i] = static_cast<float>(0.55 * std::sin(kTwoPi * 220.5 * t + 0.3) + 0.25 * std::sin(kTwoPi * 440.8 * t));
  }
  return smp;
}

}  // namespace

int main() {
  // 1. Registration, parameter counts, choices, sample flag, and editorWidth parity.
  const PluginInfo* plk = findPlugin("gl.pluck");
  const PluginInfo* grn = findPlugin("gl.granular");
  expect(plk != nullptr, "gl.pluck registered");
  expect(grn != nullptr, "gl.granular registered");
  if (!plk || !grn) return finish();

  expect(plk->params.size() == 9 && PlkCount == 9, "Pluck preserves all 9 real parameters");
  expect(grn->params.size() == 22 && GrCount == 22, "Granular preserves all 22 real parameters");
  expect(!plk->usesSample, "Pluck does not require sample slot");
  expect(grn->usesSample, "Granular preserves sample slot flag");
  expect(plk->editorWidth == 840, "Pluck editorWidth matches Dusk Grid Option A design width (840)");
  expect(grn->editorWidth == 920, "Granular editorWidth matches Dusk Grid Option A design width (920)");
  expect(plk->presets.size() == 24, "Pluck has 24 factory presets (K-481 batch 9)");
  expect(grn->presets.size() == 16, "Granular has 16 factory presets (K-481 batch 10)");
  expect(grn->params[GrKeyMode].choices.size() == 3, "Granular exposes Pitch/Position/Steps key modes");
  expect(grn->params[GrLevel].choices.size() == 2, "Granular exposes Classic/Balanced level modes");
  expect(grn->legacyModelParam == GrLevel, "Granular keeps K-341 legacyModelParam == GrLevel");

  // 2. Every parameter has sane bounds and default inside [min, max].
  for (size_t i = 0; i < plk->params.size(); ++i) {
    const auto& p = plk->params[i];
    expect(p.min <= p.def && p.def <= p.max, ("Pluck param default in range: " + p.name).c_str());
  }
  for (size_t i = 0; i < grn->params.size(); ++i) {
    const auto& p = grn->params[i];
    expect(p.min <= p.def && p.def <= p.max, ("Granular param default in range: " + p.name).c_str());
  }

  // 3. Normalization of legacy/short states stays intact (including Granular K-341 legacy Classic level).
  {
    PluginState oldPlk;
    oldPlk.type = "gl.pluck";
    oldPlk.params = {3.0f, 0.25f};
    normalizePluginState(oldPlk);
    expect(oldPlk.params.size() == PlkCount, "Pluck short state normalizes to 9 params");

    PluginState oldGrn;
    oldGrn.type = "gl.granular";
    oldGrn.params.assign(GrLevel, 0.5f);  // saved prior to GrLevel
    normalizePluginState(oldGrn);
    expect(oldGrn.params.size() == GrCount, "Granular short state normalizes to 22 params");
    expect(oldGrn.params[GrLevel] < 0.5f, "Granular legacy short state preserves Classic level (0)");
  }

  // 4. Pluck DSP stability: presets, normalize/gate toggles, extremes, and block-size invariance.
  {
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ChannelAux aux;

    for (size_t pi = 0; pi < plk->presets.size(); ++pi) {
      auto gen = createGenerator("gl.pluck");
      expect(gen != nullptr, "Pluck generator creates");
      PluginState st = presetState(*plk, pi);
      std::vector<float> L(2048, 0.0f), R(2048, 0.0f);
      gen->noteOn(1, 52, 0.9f, 0);
      gen->process(st, aux, ctx, L.data(), R.data(), 2048);
      expect(finiteBuf(L) && finiteBuf(R), ("Pluck preset renders finite: " + plk->presets[pi].name).c_str());
      expect(rmsOf(L) > 0.01f && rmsOf(R) > 0.01f, ("Pluck preset produces audible stereo: " + plk->presets[pi].name).c_str());
    }

    // Gate On vs Off release damping check
    auto runGateCheck = [&](bool gateOn) {
      auto gen = createGenerator("gl.pluck");
      PluginState st = defaultPluginState("gl.pluck");
      st.params[PlkDecay] = 8.0f;
      st.params[PlkRelease] = 0.01f;
      st.params[PlkGate] = gateOn ? 1.0f : 0.0f;
      std::vector<float> L(4096, 0.0f), R(4096, 0.0f);
      gen->noteOn(1, 57, 0.9f, 0);
      gen->process(st, aux, ctx, L.data(), R.data(), 1024);
      gen->noteOff(1, 0);
      std::fill(L.begin(), L.end(), 0.0f);
      std::fill(R.begin(), R.end(), 0.0f);
      gen->process(st, aux, ctx, L.data(), R.data(), 4096);
      std::vector<float> tail(L.begin() + 2048, L.end());
      expect(finiteBuf(L) && finiteBuf(R), gateOn ? "Pluck Gate On finite" : "Pluck Gate Off finite");
      return rmsOf(tail);
    };
    const float rmsGated = runGateCheck(true);
    const float rmsFree = runGateCheck(false);
    expect(rmsGated < rmsFree * 0.5f, "Pluck Gate On damps release significantly faster than Gate Off");

    // Parameter extremes (min & max)
    for (int ext = 0; ext < 2; ++ext) {
      auto gen = createGenerator("gl.pluck");
      PluginState st = defaultPluginState("gl.pluck");
      for (size_t i = 0; i < plk->params.size(); ++i)
        st.params[i] = static_cast<float>(ext == 0 ? plk->params[i].min : plk->params[i].max);
      if (ext == 0) st.params[PlkVolume] = 0.5f;
      std::vector<float> L(1024, 0.0f), R(1024, 0.0f);
      gen->noteOn(1, 60, 0.8f, 0);
      gen->process(st, aux, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R), ext == 0 ? "Pluck min extremes finite" : "Pluck max extremes finite");
    }

    // Block-size invariance (512 vs 4x128)
    {
      auto g1 = createGenerator("gl.pluck");
      auto g2 = createGenerator("gl.pluck");
      PluginState st = defaultPluginState("gl.pluck");
      std::vector<float> L1(512, 0.0f), R1(512, 0.0f), L2(512, 0.0f), R2(512, 0.0f);
      g1->noteOn(7, 60, 0.85f, 0);
      g1->process(st, aux, ctx, L1.data(), R1.data(), 512);
      g2->noteOn(7, 60, 0.85f, 0);
      for (int b = 0; b < 4; ++b) g2->process(st, aux, ctx, L2.data() + b * 128, R2.data() + b * 128, 128);
      float maxDiff = 0.0f;
      for (size_t i = 0; i < 512; ++i)
        maxDiff = std::max({maxDiff, std::fabs(L1[i] - L2[i]), std::fabs(R1[i] - R2[i])});
      expect(maxDiff < 1e-5f, "Pluck block-size invariance (512 vs 4x128)");
    }
  }

  // 5. Granular DSP stability: empty sample safety, presets, key modes, Classic/Balanced, extremes.
  {
    ProcessContext ctx;
    ctx.sampleRate = 44100.0;
    ctx.tempo = 128.0;

    // Empty sample safety
    {
      auto gen = createGenerator("gl.granular");
      expect(gen != nullptr, "Granular generator creates");
      PluginState st = defaultPluginState("gl.granular");
      ChannelAux emptyAux;
      std::vector<float> L(512, 0.0f), R(512, 0.0f);
      gen->noteOn(1, 60, 0.9f, 0);
      gen->process(st, emptyAux, ctx, L.data(), R.data(), 512);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) < 1e-6f, "Granular without sample outputs safe silence");
    }

    ChannelAux aux;
    aux.samples.push_back(makeTestStereoSample());

    for (size_t pi = 0; pi < grn->presets.size(); ++pi) {
      auto gen = createGenerator("gl.granular");
      PluginState st = presetState(*grn, pi);
      std::vector<float> L(4096, 0.0f), R(4096, 0.0f);
      gen->noteOn(1, 60, 0.9f, 0);
      gen->process(st, aux, ctx, L.data(), R.data(), 4096);
      expect(finiteBuf(L) && finiteBuf(R), ("Granular preset renders finite: " + grn->presets[pi].name).c_str());
      expect(rmsOf(L) > 0.005f && rmsOf(R) > 0.005f, ("Granular preset produces audible stereo: " + grn->presets[pi].name).c_str());
    }

    // All 3 key modes + Classic/Balanced + TempoSync + Unfrozen scan
    for (int km = 0; km < 3; ++km) {
      for (int lvl = 0; lvl < 2; ++lvl) {
        auto gen = createGenerator("gl.granular");
        PluginState st = defaultPluginState("gl.granular");
        st.params[GrKeyMode] = static_cast<float>(km);
        st.params[GrLevel] = static_cast<float>(lvl);
        st.params[GrFreeze] = (km == 0) ? 0.0f : 1.0f;
        st.params[GrTempoSync] = (lvl == 0) ? 1.0f : 0.0f;
        st.params[GrWobble] = 1.5f;
        st.params[GrJitter] = 0.25f;
        std::vector<float> L(2048, 0.0f), R(2048, 0.0f);
        gen->noteOn(1, 64, 0.9f, 0);
        gen->process(st, aux, ctx, L.data(), R.data(), 2048);
        expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.003f,
               ("Granular mode/level renders audible: km=" + std::to_string(km) + " lvl=" + std::to_string(lvl)).c_str());
      }
    }

    // Extremes (min & max across all 22 params)
    for (int ext = 0; ext < 2; ++ext) {
      auto gen = createGenerator("gl.granular");
      PluginState st = defaultPluginState("gl.granular");
      for (size_t i = 0; i < grn->params.size(); ++i)
        st.params[i] = static_cast<float>(ext == 0 ? grn->params[i].min : grn->params[i].max);
      if (ext == 0) st.params[GrVolume] = 0.5f;
      std::vector<float> L(2048, 0.0f), R(2048, 0.0f);
      gen->noteOn(1, 60, 0.9f, 0);
      gen->process(st, aux, ctx, L.data(), R.data(), 2048);
      expect(finiteBuf(L) && finiteBuf(R), ext == 0 ? "Granular min extremes finite" : "Granular max extremes finite");
    }
  }

  // 6. Dark + Light zero-literal theme safety & 100% UI binding coverage.
  fs::path srcRoot = fs::exists("src/app/PluginEditorsFlSynth.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/app/PluginEditorsFlSynth.cpp") && fs::exists(srcRoot / "src/app/PluginEditorsFlSynth2.cpp")) {
    const std::string synSrc = readText(srcRoot / "src/app/PluginEditorsFlSynth.cpp");
    const std::string syn2Src = readText(srcRoot / "src/app/PluginEditorsFlSynth2.cpp");

    const size_t plkBeg = synSrc.find("constexpr float kPluckW");
    const size_t plkEnd = synSrc.find("// ======================================================================= Acid Bass");
    expect(plkBeg != std::string::npos && plkEnd != std::string::npos && plkEnd > plkBeg, "Located Pluck Dusk Grid block");
    if (plkBeg != std::string::npos && plkEnd != std::string::npos && plkEnd > plkBeg) {
      const std::string plkBlock = synSrc.substr(plkBeg, plkEnd - plkBeg);
      expect(countLightNeutralLiterals(plkBlock) == 0, "Pluck Dusk Grid editor has 0 hardcoded light-neutral literals");
      expect((plkBlock.find("dusk::begin") != std::string::npos || plkBlock.find("b2ed::begin") != std::string::npos) && plkBlock.find("dusk::end") != std::string::npos,
             "Pluck editor uses DuskGridUi canvas");
      expect(plkBlock.find("keyglide::followItem") != std::string::npos && plkBlock.find("keylight::lights") != std::string::npos,
             "Pluck editor has playable audition strum keyboard");
      const char* plkSyms[] = {"PlkDecay", "PlkDamping", "PlkBrightness", "PlkPosition", "PlkWidth",
                               "PlkRelease", "PlkVolume", "PlkNormalize", "PlkGate"};
      for (const char* sym : plkSyms)
        expect(plkBlock.find(sym) != std::string::npos, (std::string("Pluck editor binds ") + sym).c_str());
    }

    const size_t grnBeg = syn2Src.find("constexpr float kGranW");
    const size_t grnEnd = syn2Src.find("// ======================================================================= MIDI Out");
    expect(grnBeg != std::string::npos && grnEnd != std::string::npos && grnEnd > grnBeg, "Located Granular Dusk Grid block");
    if (grnBeg != std::string::npos && grnEnd != std::string::npos && grnEnd > grnBeg) {
      const std::string grnBlock = syn2Src.substr(grnBeg, grnEnd - grnBeg);
      expect(countLightNeutralLiterals(grnBlock) == 0, "Granular Dusk Grid editor has 0 hardcoded light-neutral literals");
      expect((grnBlock.find("dusk::begin") != std::string::npos || grnBlock.find("b2ed::begin") != std::string::npos) && grnBlock.find("dusk::end") != std::string::npos,
             "Granular editor uses DuskGridUi canvas");
      expect(grnBlock.find("openSampleDialog") != std::string::npos && grnBlock.find("acceptAudioDrop") != std::string::npos &&
                 grnBlock.find("sampleCache") != std::string::npos && grnBlock.find("setPluginState") != std::string::npos,
             "Granular editor preserves sample picker, drag-and-drop, and sampleCache preview");
      const char* grnSyms[] = {"GrPosition",  "GrSpread",    "GrSize",      "GrDensity",   "GrPitchRand", "GrStereo",
                               "GrAttack",    "GrRelease",   "GrFreeze",    "GrVolume",    "GrSpeed",     "GrShape",
                               "GrLoop",      "GrKeyMode",   "GrBaseNote",  "GrTempoSync", "GrWobble",    "GrWobbleRate",
                               "GrJitter",    "GrTransientHold", "GrPitch", "GrLevel"};
      for (const char* sym : grnSyms)
        expect(grnBlock.find(sym) != std::string::npos, (std::string("Granular editor binds ") + sym).c_str());
    }
  } else {
    expect(false, "Source files readable from test working directory");
  }

  return finish();
}
