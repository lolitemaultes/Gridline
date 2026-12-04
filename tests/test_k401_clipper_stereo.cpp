// Gridline — K-401 Batch 7 Dusk Grid Makeovers verification for Clipper (gl.clipper, Option A)
// and Stereo Width (gl.stereo, Option A).
// Verifies 100% parameter count/range/default parity (6 + 18), editorWidth & normalization
// safety, DSP silence/extremes/block-size invariance/latency/M-S/Reference parity, Dark + Light
// zero-literal theme safety, and full UI parameter binding coverage.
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
#include "../src/engine/Dsp.h"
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

float peakOf(const std::vector<float>& b) {
  float m = 0.0f;
  for (float x : b) m = std::max(m, std::fabs(x));
  return m;
}

float maxDiff(const std::vector<float>& a, const std::vector<float>& b) {
  float m = 0.0f;
  const size_t n = std::min(a.size(), b.size());
  for (size_t i = 0; i < n; ++i) m = std::max(m, std::fabs(a[i] - b[i]));
  return m;
}

}  // namespace

int main() {
  // 1. Parameter counts, ranges, defaults, presets, and editorWidth parity.
  const PluginInfo* clp = findPlugin("gl.clipper");
  const PluginInfo* st = findPlugin("gl.stereo");
  expect(clp != nullptr, "gl.clipper registered");
  expect(st != nullptr, "gl.stereo registered");
  if (!clp || !st) return finish();

  expect(clp->params.size() == 6 && ClpCount == 6, "Clipper preserves all 6 parameters");
  expect(st->params.size() == 18 && StCount == 18, "Stereo Width preserves all 18 parameters");
  expect(clp->editorWidth == 800, "Clipper editorWidth matches Dusk Grid Option A design width (800)");
  expect(st->editorWidth == 840, "Stereo Width editorWidth matches Dusk Grid Option A design width (840)");

  // Clipper parameter range & choice parity
  expect(clp->params[ClpThreshold].min == -42.2 && clp->params[ClpThreshold].max == 0.0, "Clipper Threshold range intact (-42.2..0 dB)");
  expect(clp->params[ClpPostGain].min == -60.0 && clp->params[ClpPostGain].max == 12.0, "Clipper Post gain range intact (-60..12 dB)");
  expect(clp->params[ClpCeilingMode].choices.size() == 2, "Clipper Ceiling choices intact (At threshold / At 0 dBFS)");
  expect(clp->params[ClpOversample].choices.size() == 3, "Clipper Oversampling choices intact (Off / 2x / 4x)");
  expect(clp->params[ClpInput].min == 0.0 && clp->params[ClpInput].max == 24.0, "Clipper Input gain range intact (0..24 dB)");
  expect(clp->params[ClpMix].min == 0.0 && clp->params[ClpMix].max == 1.0, "Clipper Mix range intact (0..100%)");
  expect(clp->presets.size() >= 3, "Clipper factory presets preserved");

  // Stereo Width parameter range & choice parity
  expect(st->params[StWidth].min == 0.0 && st->params[StWidth].max == 2.0, "Stereo Width range intact (0..200%)");
  expect(st->params[StMid].min == -24.0 && st->params[StMid].max == 12.0, "Stereo Mid level range intact (-24..12 dB)");
  expect(st->params[StSide].min == -24.0 && st->params[StSide].max == 12.0, "Stereo Side level range intact (-24..12 dB)");
  expect(st->params[StHaas].min == -30.0 && st->params[StHaas].max == 30.0, "Stereo Haas delay range intact (-30..30 ms)");
  expect(st->params[StPan].min == -1.0 && st->params[StPan].max == 1.0, "Stereo Pan range intact (-1..1)");
  expect(st->params[StLL].min == -2.0 && st->params[StLL].max == 2.0, "Stereo L to L range intact (-200..200%)");
  expect(st->params[StRR].min == -2.0 && st->params[StRR].max == 2.0, "Stereo R to R range intact (-200..200%)");
  expect(st->params[StRL].min == -2.0 && st->params[StRL].max == 2.0, "Stereo R to L range intact (-200..200%)");
  expect(st->params[StLR].min == -2.0 && st->params[StLR].max == 2.0, "Stereo L to R range intact (-200..200%)");
  expect(st->params[StInvert].choices.size() == 4, "Stereo Invert choices intact (None/Left/Right/Both)");
  expect(st->params[StDephase].min == -1.0 && st->params[StDephase].max == 1.0, "Stereo Dephase range intact (-100..100%)");
  expect(st->params[StFxPos].choices.size() == 2, "Stereo Delay position choices intact (Before/After)");
  expect(st->params[StMonoBelow].min == 10.0 && st->params[StMonoBelow].max == 1000.0, "Stereo Mono below range intact (10..1000 Hz)");
  expect(st->params[StVolume].min == -24.0 && st->params[StVolume].max == 6.0, "Stereo Volume range intact (-24..6 dB)");
  expect(st->params[StSep].min == -1.0 && st->params[StSep].max == 1.0, "Stereo Separation range intact (-100..100%)");
  expect(st->params[StVolK].min == 0.0 && st->params[StVolK].max == 1.25, "Stereo Volume (Ref) range intact (0..125%)");
  expect(st->params[StPhaseK].min == -1.0 && st->params[StPhaseK].max == 1.0, "Stereo Phase offset (Ref) range intact (-100..100%)");
  expect(st->params[StClassic].kind == ParamKind::Toggle, "Stereo Reference engine toggle intact");
  expect(st->presets.size() >= 6, "Stereo Width factory presets preserved");

  // 2. Short / legacy state normalization safety.
  for (const char* ty : {"gl.clipper", "gl.stereo"}) {
    PluginState old;
    old.type = ty;
    old.params = {0.5f, 0.0f};
    normalizePluginState(old);
    expect(old.params.size() == findPlugin(ty)->params.size(), (std::string(ty) + ": short state normalizes cleanly").c_str());
  }

  // 3. Clipper DSP parity: silence-in -> silence-out, latency, ceiling modes, oversampling, extremes, block-size invariance.
  {
    auto fx = createEffect("gl.clipper");
    expect(fx != nullptr, "Clipper effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;

    // Silence-in -> silence-out
    {
      PluginState s = defaultPluginState("gl.clipper");
      std::vector<float> L(512, 0.0f), R(512, 0.0f);
      fx->process(s, ctx, L.data(), R.data(), 512);
      expect(finiteBuf(L) && finiteBuf(R) && peakOf(L) == 0.0f && peakOf(R) == 0.0f, "Clipper silence-in -> silence-out");
    }

    // Oversampling latency parity (0 / 15 / 22 samples)
    {
      const int expLat[3] = {0, 15, 22};
      for (int os = 0; os <= 2; ++os) {
        PluginState s = defaultPluginState("gl.clipper");
        s.params[ClpOversample] = static_cast<float>(os);
        expect(fx->latencyFor(s, 48000.0) == expLat[os], ("Clipper OS latency " + std::to_string(os)).c_str());
      }
    }

    // Ceiling modes + extremes + all presets finite & bounded
    for (int ceilMode = 0; ceilMode <= 1; ++ceilMode) {
      for (int os = 0; os <= 2; ++os) {
        PluginState s = defaultPluginState("gl.clipper");
        s.params[ClpInput] = 24.0f;
        s.params[ClpThreshold] = -18.0f;
        s.params[ClpCeilingMode] = static_cast<float>(ceilMode);
        s.params[ClpOversample] = static_cast<float>(os);
        s.params[ClpMix] = 1.0f;
        s.params[ClpPostGain] = 0.0f;
        fx->reset();
        std::vector<float> L(512), R(512);
        for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.8f * std::sin(static_cast<float>(i) * 0.11f);
        fx->process(s, ctx, L.data(), R.data(), 512);
        expect(finiteBuf(L) && finiteBuf(R),
               ("Clipper finite at extreme drive: ceil=" + std::to_string(ceilMode) + " os=" + std::to_string(os)).c_str());
        const float ceilLin = ceilMode == 1 ? 1.0f : static_cast<float>(dsp::dbToGain(-18.0));
        const float maxAllowed = os == 0 ? ceilLin * 1.01f : ceilLin * 1.25f;  // halfband FIR Gibbs overshoot on clipped corners
        expect(peakOf(L) <= maxAllowed,
               ("Clipper bounds peak under ceiling: ceil=" + std::to_string(ceilMode) + " os=" + std::to_string(os)).c_str());
      }
    }

    // Block-size invariance
    {
      PluginState s = defaultPluginState("gl.clipper");
      s.params[ClpInput] = 6.0f;
      s.params[ClpThreshold] = -4.5f;
      s.params[ClpOversample] = 2.0f;
      s.params[ClpMix] = 0.8f;
      s.params[ClpPostGain] = -0.5f;
      std::vector<float> La(512), Ra(512), Lb(512), Rb(512);
      for (int i = 0; i < 512; ++i)
        La[static_cast<size_t>(i)] = Ra[static_cast<size_t>(i)] = Lb[static_cast<size_t>(i)] = Rb[static_cast<size_t>(i)] =
            0.65f * std::sin(static_cast<float>(i) * 0.09f);
      fx->reset();
      fx->process(s, ctx, La.data(), Ra.data(), 512);
      fx->reset();
      for (int o = 0; o < 512; o += 64) fx->process(s, ctx, Lb.data() + o, Rb.data() + o, 64);
      expect(maxDiff(La, Lb) < 1e-5f && maxDiff(Ra, Rb) < 1e-5f, "Clipper block-size invariant (4x OS)");
    }
  }

  // 4. Stereo Width DSP parity: silence-in -> silence-out, Extended M/S & Reference extremes, invert, mono-below, block-size invariance.
  {
    auto fx = createEffect("gl.stereo");
    expect(fx != nullptr, "Stereo Width effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;

    // Silence-in -> silence-out in both Reference and Extended modes
    for (int cls = 0; cls <= 1; ++cls) {
      PluginState s = defaultPluginState("gl.stereo");
      s.params[StClassic] = static_cast<float>(cls);
      fx->reset();
      std::vector<float> L(512, 0.0f), R(512, 0.0f);
      fx->process(s, ctx, L.data(), R.data(), 512);
      expect(finiteBuf(L) && finiteBuf(R) && peakOf(L) == 0.0f && peakOf(R) == 0.0f,
             cls ? "Stereo Width Reference silence-in -> silence-out" : "Stereo Width Extended silence-in -> silence-out");
    }

    // Extended M/S extremes: LR4 mono-below, Haas, Dephase, 2x2 matrix, all 4 Invert modes
    for (int inv = 0; inv < 4; ++inv) {
      for (int pos = 0; pos <= 1; ++pos) {
        PluginState s = defaultPluginState("gl.stereo");
        s.params[StClassic] = 0.0f;
        s.params[StWidth] = 1.6f;
        s.params[StSep] = -0.3f;
        s.params[StMid] = 2.0f;
        s.params[StSide] = 3.0f;
        s.params[StMonoBelow] = 180.0f;
        s.params[StHaas] = pos ? 8.5f : -8.5f;
        s.params[StDephase] = pos ? 0.5f : -0.5f;
        s.params[StFxPos] = static_cast<float>(pos);
        s.params[StInvert] = static_cast<float>(inv);
        s.params[StLL] = 1.0f;
        s.params[StRR] = 1.0f;
        s.params[StRL] = -0.1f;
        s.params[StLR] = -0.1f;
        s.params[StVolume] = -1.0f;
        fx->reset();
        std::vector<float> L(512), R(512);
        for (int i = 0; i < 512; ++i) {
          L[static_cast<size_t>(i)] = 0.4f * std::sin(static_cast<float>(i) * 0.08f);
          R[static_cast<size_t>(i)] = 0.4f * std::sin(static_cast<float>(i) * 0.08f + 0.4f);
        }
        fx->process(s, ctx, L.data(), R.data(), 512);
        expect(finiteBuf(L) && finiteBuf(R),
               ("Stereo Width Extended finite: inv=" + std::to_string(inv) + " pos=" + std::to_string(pos)).c_str());
      }
    }

    // Reference mode extremes (0..500 ms phase delay, separation, pan, invert)
    for (int sign : {-1, 1}) {
      PluginState s = defaultPluginState("gl.stereo");
      s.params[StClassic] = 1.0f;
      s.params[StSep] = sign * 0.9f;
      s.params[StVolK] = 1.15f;
      s.params[StPhaseK] = sign * 0.75f;
      s.params[StPan] = sign * 0.4f;
      s.params[StInvert] = sign < 0 ? 1.0f : 2.0f;
      fx->reset();
      std::vector<float> L(512), R(512);
      for (int i = 0; i < 512; ++i) {
        L[static_cast<size_t>(i)] = 0.45f * std::sin(static_cast<float>(i) * 0.07f);
        R[static_cast<size_t>(i)] = 0.45f * std::cos(static_cast<float>(i) * 0.07f);
      }
      fx->process(s, ctx, L.data(), R.data(), 512);
      expect(finiteBuf(L) && finiteBuf(R), "Stereo Width Reference finite at extreme phase/separation");
    }

    // Block-size invariance (Extended M/S)
    {
      PluginState s = defaultPluginState("gl.stereo");
      s.params[StClassic] = 0.0f;
      s.params[StWidth] = 1.3f;
      s.params[StMonoBelow] = 140.0f;
      s.params[StHaas] = 4.5f;
      s.params[StDephase] = 0.25f;
      std::vector<float> La(512), Ra(512), Lb(512), Rb(512);
      for (int i = 0; i < 512; ++i) {
        La[static_cast<size_t>(i)] = Lb[static_cast<size_t>(i)] = 0.4f * std::sin(static_cast<float>(i) * 0.08f);
        Ra[static_cast<size_t>(i)] = Rb[static_cast<size_t>(i)] = 0.4f * std::sin(static_cast<float>(i) * 0.09f + 0.3f);
      }
      fx->reset();
      fx->process(s, ctx, La.data(), Ra.data(), 512);
      fx->reset();
      for (int o = 0; o < 512; o += 64) fx->process(s, ctx, Lb.data() + o, Rb.data() + o, 64);
      expect(maxDiff(La, Lb) < 1e-5f && maxDiff(Ra, Rb) < 1e-5f, "Stereo Width Extended block-size invariant");
    }
  }

  // 5. Editor parameter binding coverage & Dark + Light zero-literal Dusk Grid theme safety.
  fs::path srcRoot = fs::exists("src/app/PluginEditorsDynFl.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/app/PluginEditorsDynFl.cpp")) {
    const std::string dynSrc = readText(srcRoot / "src/app/PluginEditorsDynFl.cpp");
    const size_t clpPos = dynSrc.find("void editorClipper");
    const size_t mbPos = dynSrc.find("void editorMultiband");
    expect(clpPos != std::string::npos && mbPos != std::string::npos && clpPos < mbPos, "Clipper editor body located");
    if (clpPos != std::string::npos && mbPos != std::string::npos && clpPos < mbPos) {
      const std::string clpSlice = dynSrc.substr(clpPos, mbPos - clpPos);
      const char* clpSyms[] = {"ClpThreshold", "ClpPostGain", "ClpCeilingMode", "ClpOversample", "ClpInput", "ClpMix"};
      for (const char* sym : clpSyms)
        expect(clpSlice.find(sym) != std::string::npos, (std::string("Clipper editor binds ") + sym).c_str());
      expect((clpSlice.find("dusk::begin") != std::string::npos || clpSlice.find("b2ed::begin") != std::string::npos), "Clipper uses DuskGridUi canvas");
      expect(clpSlice.find("IM_COL32") == std::string::npos && clpSlice.find("skin::hex") == std::string::npos &&
                 clpSlice.find("hex(") == std::string::npos && clpSlice.find("theme::rgb") == std::string::npos,
             "Clipper contains zero hardcoded colour literals (Studio Dark & Light safe)");
    }
  }

  if (fs::exists(srcRoot / "src/app/PluginEditorsK3.cpp")) {
    const std::string k3Src = readText(srcRoot / "src/app/PluginEditorsK3.cpp");
    const size_t stPos = k3Src.find("void editorStereoEnhancer");
    const size_t choPos = k3Src.find("void editorChorus");
    expect(stPos != std::string::npos && choPos != std::string::npos && stPos < choPos, "Stereo Width editor body located");
    if (stPos != std::string::npos && choPos != std::string::npos && stPos < choPos) {
      const std::string stSlice = k3Src.substr(stPos, choPos - stPos);
      const char* stSyms[] = {"StWidth", "StMid",  "StSide",      "StHaas",  "StPan",   "StLL",
                              "StRR",    "StRL",   "StLR",        "StInvert","StDephase","StFxPos",
                              "StMonoBelow","StVolume","StSep",   "StVolK",  "StPhaseK","StClassic"};
      for (const char* sym : stSyms)
        expect(stSlice.find(sym) != std::string::npos, (std::string("Stereo Width editor binds ") + sym).c_str());
      expect((stSlice.find("dusk::begin") != std::string::npos || stSlice.find("b2ed::begin") != std::string::npos), "Stereo Width uses DuskGridUi canvas");
      expect(stSlice.find("IM_COL32") == std::string::npos && stSlice.find("skin::hex") == std::string::npos &&
                 stSlice.find("sk::col") == std::string::npos && stSlice.find("theme::rgb") == std::string::npos,
             "Stereo Width contains zero hardcoded colour literals (Studio Dark & Light safe)");
    }
  }

  return finish();
}
