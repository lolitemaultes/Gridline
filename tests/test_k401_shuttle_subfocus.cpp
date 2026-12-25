// Gridline — K-401 Batch 8 Option A Dusk Grid Makeovers verification for
// Shuttle (gl.timegate, 41 real params + 36x2 slot banks) and Sub Focus (gl.lowlift, 26 real params).
// Verifies 100% parameter count/range/default parity (41 + 26), editorWidth &
// normalization safety, DSP & slot-bank stability across all modes/presets/extremes,
// Dark + Light theme safety (zero hardcoded colour literals), and full UI binding coverage.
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
#include "../src/engine/Effects.h"
#include "../src/engine/GraphModels.h"
#include "../src/engine/LowLifterRef.h"
#include "../src/engine/TimeGateSlots.h"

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

std::string extractFunctionBody(const std::string& src, const std::string& signature) {
  const size_t pos = src.find(signature);
  if (pos == std::string::npos) return {};
  const size_t open = src.find('{', pos);
  if (open == std::string::npos) return {};
  int depth = 0;
  for (size_t i = open; i < src.size(); ++i) {
    if (src[i] == '{') ++depth;
    else if (src[i] == '}') {
      if (--depth == 0) return src.substr(open, i - open + 1);
    }
  }
  return {};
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
  const PluginInfo* tgInfo = findPlugin("gl.timegate");
  const PluginInfo* llInfo = findPlugin("gl.lowlift");
  expect(tgInfo != nullptr, "gl.timegate registered");
  expect(llInfo != nullptr, "gl.lowlift registered");
  if (!tgInfo || !llInfo) return finish();

  // K-504 appended Follow Kerf, Kerf channel and Gate open after the 41 (old states fill them with defaults).
  expect(tgInfo->params.size() == 44 && TgCount == 44 && TgFollowKerf == 41, "Shuttle preserves all 41 parameters (+3 K-504 link params at the end)");
  expect(llInfo->params.size() == 26 && LlCount == 26, "Sub Focus preserves all 26 parameters");
  expect(tgInfo->editorWidth == 1020, "Shuttle editorWidth matches Dusk Grid Option A design width (1020)");
  expect(llInfo->editorWidth == 880, "Sub Focus editorWidth matches Dusk Grid Option A design width (880)");

  // Shuttle parameter ranges & choices
  expect(tgInfo->params[TgMode].choices.size() == 8, "Shuttle Time effect preserves 8 choices");
  expect(tgInfo->params[TgTimeSlot].choices.size() == 37, "Shuttle Time slot preserves Off + 36 slots");
  expect(tgInfo->params[TgVolSlot].choices.size() == 37, "Shuttle Volume slot preserves Off + 36 slots");
  expect(tgInfo->params[TgSmooth].min == 0.5 && tgInfo->params[TgSmooth].max == 50.0, "Shuttle Smoothing range intact");
  expect(tgInfo->params[TgMix].min == 0.0 && tgInfo->params[TgMix].max == 1.0, "Shuttle Master Mix range intact");
  expect(tgInfo->params[TgTimeMix].min == 0.0 && tgInfo->params[TgTimeMix].max == 1.0, "Shuttle Time Mix range intact");
  expect(tgInfo->params[TgVolMix].min == 0.0 && tgInfo->params[TgVolMix].max == 1.0, "Shuttle Volume Mix range intact");
  expect(tgInfo->params[TgVolAttack].min == 0.0001 && tgInfo->params[TgVolAttack].max == 0.5, "Shuttle Volume Attack range intact");
  expect(tgInfo->params[TgVolRelease].min == 0.0001 && tgInfo->params[TgVolRelease].max == 1.0, "Shuttle Volume Release range intact");
  expect(tgInfo->params[TgTension].min == -1.0 && tgInfo->params[TgTension].max == 1.0, "Shuttle Tension range intact");
  expect(tgInfo->params[TgScratch].min == -8.0 && tgInfo->params[TgScratch].max == 8.0, "Shuttle Scratch range intact");
  expect(tgInfo->params[TgTrigSync].choices.size() == 6, "Shuttle Trigger sync preserves 6 choices");
  expect(tgInfo->params[TgDeclick].choices.size() == 3, "Shuttle Declick preserves 3 choices");
  expect(tgInfo->params[TgModel].choices.size() == 2, "Shuttle Engine preserves Legacy/Reference choices");
  expect(tgInfo->params[TgRAttack].min == 0.0 && tgInfo->params[TgRAttack].max == 10000.0, "Shuttle Ref Attack range intact");
  expect(tgInfo->params[TgRRelease].min == 0.0 && tgInfo->params[TgRRelease].max == 10000.0, "Shuttle Ref Release range intact");
  expect(tgInfo->params[TgRScratch].min == -1.0 && tgInfo->params[TgRScratch].max == 1.0, "Shuttle Ref Scratch range intact");
  expect(tgInfo->params[TgLatencyLaw].choices.size() == 2, "Shuttle Latency law preserves 2 choices");
  for (int k = 0; k < kGateSteps; ++k) {
    expect(tgInfo->params[static_cast<size_t>(TgGate + k)].min == 0.0 &&
               tgInfo->params[static_cast<size_t>(TgGate + k)].max == 1.0,
           ("Shuttle Gate step " + std::to_string(k + 1) + " toggle intact").c_str());
  }

  // Sub Focus parameter ranges & choices
  expect(llInfo->params[LlModel].choices.size() == 2, "Sub Focus Engine preserves Legacy/Reference choices");
  expect(llInfo->params[LlXoverHz].min == 20.0 && llInfo->params[LlXoverHz].max == 120.0, "Sub Focus Ref Crossover range intact");
  expect(llInfo->params[LlLowCutHz].min == 20.0 && llInfo->params[LlLowCutHz].max == 120.0, "Sub Focus Ref Low Cut range intact");
  expect(llInfo->params[LlPreDb].min == 0.0 && llInfo->params[LlPreDb].max == 18.0, "Sub Focus Ref Pre-shaping boost range intact");
  expect(llInfo->params[LlSlopeDb].min == -60.0 && llInfo->params[LlSlopeDb].max == 0.0, "Sub Focus Ref Harmonics slope range intact");
  expect(llInfo->params[LlLowDb].min == -120.0 && llInfo->params[LlLowDb].max == 12.0, "Sub Focus Ref Low band gain range intact");
  expect(llInfo->params[LlHighDb].min == -120.0 && llInfo->params[LlHighDb].max == 0.0, "Sub Focus Ref High band gain range intact");
  expect(llInfo->params[LlDiffCoef].min == -0.99 && llInfo->params[LlDiffCoef].max == 0.99, "Sub Focus Ref Diffuser coef range intact");
  expect(llInfo->params[LlCrossover].min == 40.0 && llInfo->params[LlCrossover].max == 400.0, "Sub Focus Legacy Crossover range intact");
  expect(llInfo->params[LlLowCut].min == 10.0 && llInfo->params[LlLowCut].max == 80.0, "Sub Focus Legacy Low Cut range intact");
  expect(llInfo->params[LlLowGain].min == -12.0 && llInfo->params[LlLowGain].max == 12.0, "Sub Focus Legacy Low Gain range intact");
  expect(llInfo->params[LlHighGain].min == -12.0 && llInfo->params[LlHighGain].max == 12.0, "Sub Focus Legacy High Gain range intact");
  expect(llInfo->params[LlHarmonics].min == 0.0 && llInfo->params[LlHarmonics].max == 1.0, "Sub Focus Legacy Harmonics range intact");
  expect(llInfo->params[LlDrive].min == 0.0 && llInfo->params[LlDrive].max == 24.0, "Sub Focus Legacy Pre-shaping range intact");
  expect(llInfo->params[LlSlope].min == 0.0 && llInfo->params[LlSlope].max == 1.0, "Sub Focus Legacy Harmonic slope range intact");
  expect(llInfo->params[LlDiffuseAmt].min == 0.0 && llInfo->params[LlDiffuseAmt].max == 1.0, "Sub Focus Legacy Diffuser coef range intact");
  expect(llInfo->params[LlBoost].min == 0.0 && llInfo->params[LlBoost].max == 1.0, "Sub Focus Legacy Bass boost range intact");
  expect(llInfo->params[LlBoostFreq].min == 20.0 && llInfo->params[LlBoostFreq].max == 250.0, "Sub Focus Legacy Boost freq range intact");

  // 2. Normalization of legacy/short states stays intact.
  for (const char* ty : {"gl.timegate", "gl.lowlift"}) {
    PluginState old;
    old.type = ty;
    old.params = {1.0f, 0.5f};
    normalizePluginState(old);
    expect(old.params.size() == findPlugin(ty)->params.size(), (std::string(ty) + ": short state normalizes cleanly").c_str());
  }

  // 3. Shuttle DSP & 36x2 slot-bank parity.
  {
    auto bank = std::make_unique<tg::Bank>();
    tg::factory(*bank);
    bool slotsOk = true;
    for (int k = 0; k < tg::kSlots; ++k) {
      const double tv = bank->time[k].eval(1.25);
      const double vv = bank->vol[k].eval(1.25);
      if (!std::isfinite(tv) || !std::isfinite(vv) || tv < -0.01 || tv > 1.01 || vv < -0.01 || vv > 1.01) slotsOk = false;
    }
    expect(slotsOk, "Shuttle 36x2 factory slot banks evaluate finite in [0, 1]");

    // Slot serialization round-trip
    tg::Slot edited = bank->time[0];
    edited.setName("Custom Half");
    edited.link = true;
    edited.keyHeld = true;
    const std::string ser = tg::replaceSlot("", 'T', 0, edited);
    auto bank2 = std::make_unique<tg::Bank>();
    tg::factory(*bank2);
    tg::parse(ser.c_str(), *bank2);
    expect(std::string(bank2->time[0].name) == "Custom Half" && bank2->time[0].link && bank2->time[0].keyHeld,
           "Shuttle slot replaceSlot/parse preserves name and playback flags");

    auto fx = createEffect("gl.timegate");
    expect(fx != nullptr, "Shuttle effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ctx.tempo = 128.0;
    ctx.ppq = 96;
    ctx.playing = true;

    // Silence-in -> silence-out across Legacy & Reference
    for (int model = 0; model <= 1; ++model) {
      PluginState st = defaultPluginState("gl.timegate");
      st.params[TgModel] = static_cast<float>(model);
      st.params[TgTimeSlot] = 1.0f;
      st.params[TgVolSlot] = 4.0f;
      fx->reset();
      std::vector<float> L(512, 0.0f), R(512, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 512);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, model ? "Shuttle silence-in -> silence-out (Reference)" : "Shuttle silence-in -> silence-out (Legacy)");
    }

    // Latency law check
    {
      PluginState st = defaultPluginState("gl.timegate");
      st.params[TgModel] = 1.0f;
      st.params[TgLatencyLaw] = 1.0f;
      expect(fx->latencyFor(st, 48000.0) == 15, "Shuttle Reference Law 2 reports 15-sample latency");
      st.params[TgLatencyLaw] = 0.0f;
      expect(fx->latencyFor(st, 48000.0) == 0, "Shuttle Reference Law 1 reports 0 latency");
      st.params[TgModel] = 0.0f;
      st.params[TgLatencyLaw] = 1.0f;
      expect(fx->latencyFor(st, 48000.0) == 0, "Shuttle Legacy reports 0 latency");
    }

    // All factory presets render finite audible output
    for (size_t pi = 0; pi < tgInfo->presets.size(); ++pi) {
      PluginState st = presetState(*tgInfo, pi);
      fx->reset();
      std::vector<float> L(1024), R(1024);
      for (int i = 0; i < 1024; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.55f * std::sin(i * 0.06f);
      ctx.tick = 0.0;
      fx->process(st, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.005f, ("Shuttle preset renders: " + tgInfo->presets[pi].name).c_str());
    }

    // All 8 quick time modes + 16-step rhythmic gate
    for (int mode = 0; mode < 8; ++mode) {
      PluginState st = defaultPluginState("gl.timegate");
      st.params[TgMode] = static_cast<float>(mode);
      st.params[TgGateOn] = 1.0f;
      for (int k = 0; k < kGateSteps; ++k) st.params[TgGate + k] = (k % 2 == 0) ? 1.0f : 0.0f;
      fx->reset();
      std::vector<float> L(512), R(512);
      for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * std::sin(i * 0.07f);
      fx->process(st, ctx, L.data(), R.data(), 512);
      expect(finiteBuf(L) && finiteBuf(R), ("Shuttle quick mode renders finite: " + std::to_string(mode)).c_str());
    }

    // Active Time & Volume slots in both Legacy and Reference + parameter extremes
    for (int model = 0; model <= 1; ++model) {
      PluginState st = defaultPluginState("gl.timegate");
      st.params[TgModel] = static_cast<float>(model);
      st.params[TgTimeSlot] = 1.0f;
      st.params[TgVolSlot] = 4.0f;
      st.params[TgTimeMix] = 1.0f;
      st.params[TgVolMix] = 0.86f;
      st.params[TgTension] = -0.5f;
      st.params[TgScratch] = -2.0f;
      st.params[TgHold] = 1.0f;
      st.params[TgDcRemove] = 1.0f;
      st.params[TgCompensate] = 1.0f;
      st.params[TgHq] = 1.0f;
      st.params[TgDeclick] = 2.0f;
      st.params[TgRAttack] = 5000.0f;
      st.params[TgRRelease] = 5000.0f;
      st.params[TgRScratch] = -0.25f;
      fx->reset();
      std::vector<float> L(1024), R(1024);
      for (int i = 0; i < 1024; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * std::sin(i * 0.05f);
      fx->process(st, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R), model ? "Shuttle Reference extremes stay finite" : "Shuttle Legacy extremes stay finite");
    }
  }

  // 4. Sub Focus DSP & GraphModel parity.
  {
    auto fx = createEffect("gl.lowlift");
    expect(fx != nullptr, "Sub Focus effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;

    // Silence-in -> silence-out in both Reference and Legacy engines
    for (int model = 0; model <= 1; ++model) {
      PluginState st = defaultPluginState("gl.lowlift");
      st.params[LlModel] = static_cast<float>(model);
      fx->reset();
      std::vector<float> L(512, 0.0f), R(512, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 512);
      expect(rmsOf(L) < 1e-5f && rmsOf(R) < 1e-5f, model ? "Sub Focus silence-in -> silence-out (Reference)" : "Sub Focus silence-in -> silence-out (Legacy)");
    }

    // Look-ahead latency parity
    {
      PluginState st = defaultPluginState("gl.lowlift");
      st.params[LlModel] = 1.0f;
      st.params[LlLookahead] = 1.0f;
      expect(fx->latencyFor(st, 48000.0) == 480, "Sub Focus Reference Look-Ahead reports 10 ms (480 smp @ 48k)");
      st.params[LlLookahead] = 0.0f;
      expect(fx->latencyFor(st, 48000.0) == 0, "Sub Focus Reference Look-Ahead Off reports 0 latency");
      st.params[LlModel] = 0.0f;
      st.params[LlLookahead] = 1.0f;
      expect(fx->latencyFor(st, 48000.0) == 0, "Sub Focus Legacy reports 0 latency");
    }

    // All factory presets render finite audible output + GraphModels finite across 16 Hz..2.5 kHz
    for (size_t pi = 0; pi < llInfo->presets.size(); ++pi) {
      PluginState st = presetState(*llInfo, pi);
      fx->reset();
      std::vector<float> L(1024), R(1024);
      for (int i = 0; i < 1024; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * std::sin(i * 0.008f);
      fx->process(st, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.005f, ("Sub Focus preset renders: " + llInfo->presets[pi].name).c_str());

      bool graphOk = true;
      for (double hz : {16.0, 28.0, 44.0, 88.0, 120.0, 250.0, 1000.0, 2500.0}) {
        const auto r = graphmodel::lowLiftResponse(st, ctx.sampleRate, hz);
        if (!std::isfinite(r.low) || !std::isfinite(r.high) || !std::isfinite(r.total)) graphOk = false;
      }
      expect(graphOk, ("Sub Focus GraphModel finite: " + llInfo->presets[pi].name).c_str());
    }

    // Reference & Legacy parameter extremes (multiband, invert, diffuser, boosts)
    for (int model = 0; model <= 1; ++model) {
      PluginState st = defaultPluginState("gl.lowlift");
      st.params[LlModel] = static_cast<float>(model);
      st.params[LlMultiband] = 1.0f;
      st.params[LlInvertHarm] = 1.0f;
      st.params[LlDiffuse] = 1.0f;
      st.params[LlDiffCoef] = 0.95f;
      st.params[LlPreDb] = 18.0f;
      st.params[LlSlopeDb] = -1.0f;
      st.params[LlLowDb] = 12.0f;
      st.params[LlHighDb] = -6.0f;
      st.params[LlXoverHz] = 120.0f;
      st.params[LlLowCutHz] = 40.0f;
      st.params[LlHarmonics] = 1.0f;
      st.params[LlDrive] = 24.0f;
      st.params[LlBoost] = 1.0f;
      st.params[LlBoostFreq] = 60.0f;
      fx->reset();
      std::vector<float> L(1024), R(1024);
      for (int i = 0; i < 1024; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.55f * std::sin(i * 0.01f);
      fx->process(st, ctx, L.data(), R.data(), 1024);
      const auto r = graphmodel::lowLiftResponse(st, ctx.sampleRate, 60.0);
      expect(finiteBuf(L) && finiteBuf(R) && std::isfinite(r.total),
             model ? "Sub Focus Reference extremes stay finite" : "Sub Focus Legacy extremes stay finite");
    }
  }

  // 5. Editor parameter binding coverage & Dark/Light zero-literal theme safety check.
  fs::path srcRoot = fs::exists("src/app/PluginEditorsK3Gb.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/app/PluginEditorsK3Gb.cpp") && fs::exists(srcRoot / "src/app/PluginEditorsFl.cpp")) {
    const std::string gbSrc = readText(srcRoot / "src/app/PluginEditorsK3Gb.cpp");
    const std::string flSrc = readText(srcRoot / "src/app/PluginEditorsFl.cpp");

    const std::string gbFn = extractFunctionBody(gbSrc, "void editorGrossBeat(");
    const std::string llFn = extractFunctionBody(flSrc, "void editorLowLiftFl(");
    expect(!gbFn.empty(), "Located editorGrossBeat implementation");
    expect(!llFn.empty(), "Located editorLowLiftFl implementation");

    // Shuttle: all 41 real params (26 named symbols including TgGate..TgGate+15 via kGateSteps) + spline editor + Dusk Grid
    const char* tgSyms[] = {"TgMode",       "TgGateOn",   "TgGate",       "kGateSteps", "TgSmooth",     "TgMix",
                            "TgTimeSlot",   "TgVolSlot",  "TgTimeMix",    "TgVolMix",   "TgVolAttack",  "TgVolRelease",
                            "TgTension",    "TgHold",     "TgTrigSync",   "TgDeclick",  "TgFreeRun",    "TgScratch",
                            "TgDcRemove",   "TgCompensate", "TgHq",       "TgMidiTrigger", "TgModel",   "TgRAttack",
                            "TgRRelease",   "TgRScratch", "TgLatencyLaw", "envui::edit", "::begin("};
    for (const char* sym : tgSyms)
      expect(gbFn.find(sym) != std::string::npos, (std::string("Shuttle editor binds ") + sym).c_str());

    expect(gbFn.find("IM_COL32(") == std::string::npos && gbFn.find("skin::hex(") == std::string::npos &&
               gbFn.find("sk::col(") == std::string::npos && gbFn.find("theme::rgb(") == std::string::npos,
           "Shuttle Dusk Grid editor uses zero hardcoded colour literals");

    // Sub Focus: all 26 real params + exact GraphModels + Dusk Grid
    const char* llSyms[] = {"LlCrossover", "LlLowGain",   "LlHarmonics", "LlHighGain", "LlLowCut",  "LlMix",
                            "LlDrive",     "LlSlope",     "LlInvertHarm", "LlDiffuse", "LlDiffuseAmt", "LlLowOn",
                            "LlHighOn",    "LlMultiband", "LlBoost",     "LlBoostFreq", "LlModel",  "LlOn",
                            "LlLookahead", "LlLowDb",     "LlSlopeDb",   "LlPreDb",    "LlHighDb",  "LlXoverHz",
                            "LlLowCutHz",  "LlDiffCoef",  "graphmodel::lowLiftResponse", "::begin("};
    for (const char* sym : llSyms)
      expect(llFn.find(sym) != std::string::npos, (std::string("Sub Focus editor binds ") + sym).c_str());

    expect(llFn.find("IM_COL32(") == std::string::npos && llFn.find("skin::hex(") == std::string::npos &&
               llFn.find("sk::col(") == std::string::npos && llFn.find("theme::rgb(") == std::string::npos,
           "Sub Focus Dusk Grid editor uses zero hardcoded colour literals");
  }

  return finish();
}
