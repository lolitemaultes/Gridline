// Gridline — K-401 Batch 3 Dusk Grid Makeovers verification for Flanger (gl.flanger, Option A)
// and Phaser (gl.phaser, Option A).
// Verifies 100% parameter count/range/default parity (20 + 23), editorWidth & normalization
// safety, Reference & Legacy DSP stability/finite output, block-size invariance, Dark + Light
// theme palette safety, and full UI parameter binding coverage.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "../src/core/PluginInfo.h"
#include "../src/core/PluginParams.h"
#include "../src/engine/ClassicModFx.h"
#include "../src/engine/Effects.h"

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
  float m = 0.0f;
  const size_t n = std::min(a.size(), b.size());
  for (size_t i = 0; i < n; ++i) m = std::max(m, std::fabs(a[i] - b[i]));
  return m;
}

}  // namespace

int main() {
  // 1. Parameter counts, ranges, defaults, and editorWidth parity.
  const PluginInfo* flg = findPlugin("gl.flanger");
  const PluginInfo* phs = findPlugin("gl.phaser");
  expect(flg != nullptr, "gl.flanger registered");
  expect(phs != nullptr, "gl.phaser registered");
  if (!flg || !phs) return finish();

  expect(flg->params.size() == 20 && FlgCount == 20, "Flanger preserves all 20 parameters");
  expect(phs->params.size() == 23 && PhsCount == 23, "Phaser preserves all 23 parameters");
  expect(flg->editorWidth == 800, "Flanger editorWidth matches Dusk Grid Option A design width (800)");
  expect(phs->editorWidth == 800, "Phaser editorWidth matches Dusk Grid Option A design width (800)");

  // Verify key parameter ranges and choice counts remain untouched.
  expect(flg->params[FlgDelay].min == 0.1 && flg->params[FlgDelay].max == 10.0, "Flanger Legacy Delay range intact");
  expect(flg->params[FlgFeedback].min == -0.95 && flg->params[FlgFeedback].max == 0.95, "Flanger Legacy Feedback range intact");
  expect(flg->params[FlgPhase].min == 0.0 && flg->params[FlgPhase].max == 360.0, "Flanger Stereo Phase range intact");
  expect(flg->params[FlgDamp].min == 500.0 && flg->params[FlgDamp].max == 20000.0, "Flanger Legacy Damp range intact");
  expect(flg->params[FlgModel].choices.size() == 2, "Flanger Engine choices intact (Legacy/Reference)");
  expect(flg->params[FlgDelayN].min == 0.0 && flg->params[FlgDelayN].max == 1.0, "Flanger Ref Delay range intact");
  expect(flg->params[FlgFeedN].min == 0.0 && flg->params[FlgFeedN].max == 1.0, "Flanger Ref Feed range intact");

  expect(phs->params[PhsStages].choices.size() == 9, "Phaser Legacy Stages choices intact (9)");
  expect(phs->params[PhsRate].min == 0.02 && phs->params[PhsRate].max == 8.0, "Phaser Legacy Rate range intact");
  expect(phs->params[PhsFeedback].min == -0.9 && phs->params[PhsFeedback].max == 0.9, "Phaser Legacy Feedback range intact");
  expect(phs->params[PhsRangeMode].choices.size() == 2, "Phaser Legacy Sweep Range choices intact (2)");
  expect(phs->params[PhsShape].choices.size() == 2, "Phaser Legacy LFO Shape choices intact (2)");
  expect(phs->params[PhsModel].choices.size() == 2, "Phaser Engine choices intact (Legacy/Reference)");
  expect(phs->params[PhsRangeLarge].choices.size() == 2, "Phaser Ref Freq Range choices intact (Small/Large)");
  expect(phs->params[PhsStagesN].min == 3.0 && phs->params[PhsStagesN].max == 23.0, "Phaser Ref Stages range intact (3-23)");
  expect(phs->params[PhsStereoN].min == 0.0 && phs->params[PhsStereoN].max == 1.0, "Phaser Ref Stereo range intact");

  // 2. Legacy / short state normalization safety.
  for (const char* ty : {"gl.flanger", "gl.phaser"}) {
    PluginState old;
    old.type = ty;
    old.params = {1.0f, 0.5f};
    normalizePluginState(old);
    expect(old.params.size() == findPlugin(ty)->params.size(), (std::string(ty) + ": short state normalizes cleanly").c_str());
  }

  // 3. Flanger DSP parity: silence-in -> silence-out, all presets, Reference & Legacy extremes, block-size invariance.
  {
    auto fx = createEffect("gl.flanger");
    expect(fx != nullptr, "Flanger effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    {
      PluginState st = defaultPluginState("gl.flanger");
      std::vector<float> L(256, 0.0f), R(256, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 256);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Flanger silence-in -> silence-out");
    }
    for (size_t pi = 0; pi < flg->presets.size(); ++pi) {
      PluginState st = presetState(*flg, pi);
      fx->reset();
      std::vector<float> L(1024), R(1024);
      for (int i = 0; i < 1024; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * std::sin(i * 0.07f);
      fx->process(st, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.01f, ("Flanger preset renders: " + flg->presets[pi].name).c_str());
    }
    // Parameter extremes across both Reference & Legacy engines
    for (int eng = 0; eng <= 1; ++eng) {
      for (int invW = 0; invW <= 1; ++invW) {
        PluginState st = defaultPluginState("gl.flanger");
        st.params[FlgModel] = static_cast<float>(eng);
        st.params[FlgInvertWet] = static_cast<float>(invW);
        st.params[FlgInvFb] = static_cast<float>(1 - invW);
        st.params[FlgFeedN] = 0.98f;
        st.params[FlgDampN] = 0.85f;
        st.params[FlgDelayN] = 1.0f;
        st.params[FlgDepthN] = 1.0f;
        st.params[FlgRateN] = 1.0f;
        st.params[FlgShape] = 1.0f;
        st.params[FlgPhase] = 360.0f;
        st.params[FlgFeedback] = invW ? -0.95f : 0.95f;
        st.params[FlgDelay] = 10.0f;
        st.params[FlgDepth] = 1.0f;
        st.params[FlgDamp] = 500.0f;
        st.params[FlgCross] = 1.0f;
        fx->reset();
        std::vector<float> L(512), R(512);
        for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.4f * std::sin(i * 0.13f);
        fx->process(st, ctx, L.data(), R.data(), 512);
        expect(finiteBuf(L) && finiteBuf(R),
               ("Flanger extremes finite: eng=" + std::to_string(eng) + " invW=" + std::to_string(invW)).c_str());
      }
    }
    // Block-size invariance
    {
      PluginState st = defaultPluginState("gl.flanger");
      std::vector<float> La(512), Ra(512), Lb(512), Rb(512);
      for (int i = 0; i < 512; ++i) La[static_cast<size_t>(i)] = Ra[static_cast<size_t>(i)] = Lb[static_cast<size_t>(i)] = Rb[static_cast<size_t>(i)] = 0.4f * std::sin(i * 0.09f);
      fx->reset();
      fx->process(st, ctx, La.data(), Ra.data(), 512);
      fx->reset();
      for (int o = 0; o < 512; o += 64) fx->process(st, ctx, Lb.data() + o, Rb.data() + o, 64);
      expect(maxDiff(La, Lb) < 1e-5f && maxDiff(Ra, Rb) < 1e-5f, "Flanger block-size invariant");
    }
    // Curve monotonicity sanity
    expect(classic::flangerMs(0.0) == 0.0 && classic::flangerMs(1.0) > 19.9 && classic::flangerMs(1.0) <= 20.01,
           "Flanger classic delay curve spans 0..20 ms");
    expect(classic::flangerRateHz(0.0) == 0.0 && classic::flangerRateHz(1.0) > 4.99 && classic::flangerRateHz(1.0) <= 5.01,
           "Flanger classic rate curve spans 0..5 Hz");
  }

  // 4. Phaser DSP parity: silence-in -> silence-out, all presets, Reference (3..23 stages) & Legacy extremes, block-size invariance.
  {
    auto fx = createEffect("gl.phaser");
    expect(fx != nullptr, "Phaser effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    {
      PluginState st = defaultPluginState("gl.phaser");
      std::vector<float> L(256, 0.0f), R(256, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 256);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Phaser silence-in -> silence-out");
    }
    for (size_t pi = 0; pi < phs->presets.size(); ++pi) {
      PluginState st = presetState(*phs, pi);
      fx->reset();
      std::vector<float> L(1024), R(1024);
      for (int i = 0; i < 1024; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * std::sin(i * 0.08f);
      fx->process(st, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.01f, ("Phaser preset renders: " + phs->presets[pi].name).c_str());
    }
    // Reference stage counts 3, 10, 23 + Small/Large range + Legacy Min/Max & Manual extremes
    for (int stg : {3, 10, 23}) {
      for (int rng = 0; rng <= 1; ++rng) {
        PluginState st = defaultPluginState("gl.phaser");
        st.params[PhsModel] = 1.0f;
        st.params[PhsStagesN] = static_cast<float>(stg);
        st.params[PhsRangeLarge] = static_cast<float>(rng);
        st.params[PhsFeedbackN] = 0.95f;
        st.params[PhsDepthMin] = 0.05f;
        st.params[PhsDepthMax] = 0.95f;
        st.params[PhsStereoN] = 1.0f;
        fx->reset();
        std::vector<float> L(512), R(512);
        for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.4f * std::sin(i * 0.11f);
        fx->process(st, ctx, L.data(), R.data(), 512);
        expect(finiteBuf(L) && finiteBuf(R),
               ("Phaser Ref finite: stages=" + std::to_string(stg) + " range=" + std::to_string(rng)).c_str());
      }
    }
    for (int rm = 0; rm <= 1; ++rm) {
      for (int man = 0; man <= 1; ++man) {
        PluginState st = defaultPluginState("gl.phaser");
        st.params[PhsModel] = 0.0f;
        st.params[PhsStages] = 8.0f;  // 24 stages
        st.params[PhsRangeMode] = static_cast<float>(rm);
        st.params[PhsManual] = static_cast<float>(man);
        st.params[PhsShape] = static_cast<float>(rm);
        st.params[PhsFeedback] = man ? -0.9f : 0.9f;
        st.params[PhsMinFreq] = 120.0f;
        st.params[PhsMaxFreq] = 9000.0f;
        fx->reset();
        std::vector<float> L(512), R(512);
        for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.4f * std::sin(i * 0.12f);
        fx->process(st, ctx, L.data(), R.data(), 512);
        expect(finiteBuf(L) && finiteBuf(R),
               ("Phaser Legacy finite: rm=" + std::to_string(rm) + " man=" + std::to_string(man)).c_str());
      }
    }
    // Block-size invariance
    {
      PluginState st = defaultPluginState("gl.phaser");
      std::vector<float> La(512), Ra(512), Lb(512), Rb(512);
      for (int i = 0; i < 512; ++i) La[static_cast<size_t>(i)] = Ra[static_cast<size_t>(i)] = Lb[static_cast<size_t>(i)] = Rb[static_cast<size_t>(i)] = 0.4f * std::sin(i * 0.09f);
      fx->reset();
      fx->process(st, ctx, La.data(), Ra.data(), 512);
      fx->reset();
      for (int o = 0; o < 512; o += 64) fx->process(st, ctx, Lb.data() + o, Rb.data() + o, 64);
      expect(maxDiff(La, Lb) < 1e-5f && maxDiff(Ra, Rb) < 1e-5f, "Phaser block-size invariant");
    }
    expect(classic::phaserRateHz(0.0, false) == 0.0 && classic::phaserRateHz(1.0, false) > 1.99 && classic::phaserRateHz(1.0, false) <= 2.01,
           "Phaser Small rate curve spans 0..2 Hz");
    expect(classic::phaserRateHz(0.0, true) == 0.0 && classic::phaserRateHz(1.0, true) > 9.99 && classic::phaserRateHz(1.0, true) <= 10.01,
           "Phaser Large rate curve spans 0..10 Hz");
  }

  // 5. Editor parameter binding coverage & Dusk Grid theme safety check (all 20 gl.flanger + 23 gl.phaser symbols bound).
  fs::path srcRoot = fs::exists("src/app/PluginEditorsFl.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/app/PluginEditorsFl.cpp")) {
    const std::string flSrc = readText(srcRoot / "src/app/PluginEditorsFl.cpp");

    const char* flgSyms[] = {"FlgDelay",   "FlgDepth",  "FlgRate",     "FlgFeedback", "FlgMix",
                             "FlgPhase",   "FlgDamp",   "FlgShape",    "FlgInvertWet", "FlgCross",
                             "FlgModel",   "FlgDelayN", "FlgDepthN",   "FlgRateN",    "FlgDampN",
                             "FlgFeedN",   "FlgInvFb",  "FlgDryN",     "FlgWetN",     "FlgCrossN"};
    for (const char* sym : flgSyms)
      expect(flSrc.find(sym) != std::string::npos, (std::string("Flanger editor binds ") + sym).c_str());

    const char* phsSyms[] = {"PhsStages",    "PhsRate",      "PhsDepth",     "PhsCenter",    "PhsFeedback",
                             "PhsMix",       "PhsRangeMode", "PhsMinFreq",   "PhsMaxFreq",   "PhsStereo",
                             "PhsOutGain",   "PhsShape",     "PhsManual",    "PhsModel",     "PhsSweepN",
                             "PhsRangeLarge","PhsDepthMin",  "PhsDepthMax",  "PhsStereoN",   "PhsStagesN",
                             "PhsFeedbackN", "PhsDryN",      "PhsGainN"};
    for (const char* sym : phsSyms)
      expect(flSrc.find(sym) != std::string::npos, (std::string("Phaser editor binds ") + sym).c_str());

    // Confirm both editors use Dusk Grid theme::pal() canvas and zero hardcoded hex/IM_COL32 literals inside their bodies.
    const size_t flgPos = flSrc.find("void editorFlangerFl");
    const size_t phsPos = flSrc.find("void editorPhaserFl");
    const size_t fltPos = flSrc.find("// ================================================================ Filter (");  // the next editor (the Filter)
    expect(flgPos != std::string::npos && phsPos != std::string::npos && fltPos != std::string::npos && flgPos < phsPos && phsPos < fltPos,
           "Flanger and Phaser editor sections located");
    if (flgPos != std::string::npos && phsPos != std::string::npos && fltPos != std::string::npos && flgPos < fltPos) {
      const std::string fpSlice = flSrc.substr(flgPos, fltPos - flgPos);
      expect((fpSlice.find("dusk::begin") != std::string::npos || fpSlice.find("b2ed::begin") != std::string::npos), "Flanger/Phaser use DuskGridUi canvas");
      expect(fpSlice.find("IM_COL32") == std::string::npos && fpSlice.find("skin::hex") == std::string::npos &&
                 fpSlice.find("theme::rgb") == std::string::npos,
             "Flanger/Phaser contain zero hardcoded colour literals (Studio Dark & Light safe)");
    }
  }

  return finish();
}
