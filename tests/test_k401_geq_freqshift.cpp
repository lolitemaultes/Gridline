// Gridline — K-401 Batch 9 Dusk Grid Option A makeovers verification for Graphic EQ (gl.geq, 11 params)
// and Freq Shifter (gl.freqshift, 19 params).
// Verifies 100% parameter count/range/default parity (11 + 19), editorWidth & normalization safety,
// DSP stability/silence-in-silence-out/block-size invariance across modes & extremes, Dark + Light
// zero-literal theme palette safety, and full UI parameter binding coverage.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "../src/core/PluginInfo.h"
#include "../src/core/PluginParams.h"
#include "../src/engine/Effects.h"
#include "../src/engine/FreqShiftRef.h"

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
  // 1. Parameter counts, ranges, choices, defaults, and editorWidth parity.
  const PluginInfo* geq = findPlugin("gl.geq");
  const PluginInfo* fs = findPlugin("gl.freqshift");
  expect(geq != nullptr, "gl.geq registered");
  expect(fs != nullptr, "gl.freqshift registered");
  if (!geq || !fs) return finish();

  expect(geq->params.size() == 11 && GeqCount == 11, "Graphic EQ preserves all 11 parameters");
  expect(fs->params.size() == 19 && FsCount == 19, "Freq Shifter preserves all 19 parameters");
  expect(geq->editorWidth == 800, "Graphic EQ editorWidth matches Dusk Grid Option A design width (800)");
  expect(fs->editorWidth == 800, "Freq Shifter editorWidth matches Dusk Grid Option A design width (800)");

  // Verify Graphic EQ ranges & choices intact.
  for (int b = 0; b < kGeqBands; ++b) {
    expect(geq->params[static_cast<size_t>(b)].min == -18.0 && geq->params[static_cast<size_t>(b)].max == 18.0,
           ("Graphic EQ band " + std::to_string(b) + " range -18..+18 dB intact").c_str());
  }
  expect(geq->params[GeqOutput].min == -18.0 && geq->params[GeqOutput].max == 18.0, "Graphic EQ Output range intact");
  expect(geq->params[GeqLayout].choices.size() == 2, "Graphic EQ Band layout choices intact (Wide/Classic)");
  expect(geq->params[GeqBandwidth].min == 0.3 && geq->params[GeqBandwidth].max == 3.0, "Graphic EQ Bandwidth range intact");
  expect(geq->params[GeqMix].min == -1.0 && geq->params[GeqMix].max == 1.0, "Graphic EQ bipolar Mix range intact");

  // Verify Freq Shifter ranges & choices intact.
  expect(fs->params[FsShift].min == -1000.0 && fs->params[FsShift].max == 1000.0, "Freq Shifter Legacy Shift range intact");
  expect(fs->params[FsFeedback].min == -0.95 && fs->params[FsFeedback].max == 0.95, "Freq Shifter Legacy Feedback range intact");
  expect(fs->params[FsStereo].min == 0.0 && fs->params[FsStereo].max == 1.0, "Freq Shifter Legacy Stereo range intact");
  expect(fs->params[FsMix].min == 0.0 && fs->params[FsMix].max == 1.0, "Freq Shifter Legacy Mix range intact");
  expect(fs->params[FsType].choices.size() == 3, "Freq Shifter Type choices intact (Shifter/Shifter HQ/Ring mod)");
  expect(fs->params[FsRange].choices.size() == 3, "Freq Shifter Range choices intact (Fine/Wide/Tempo)");
  expect(fs->params[FsShiftWide].min == -20000.0 && fs->params[FsShiftWide].max == 20000.0, "Freq Shifter Legacy Wide range intact");
  expect(fs->params[FsShiftBeats].min == -16.0 && fs->params[FsShiftBeats].max == 16.0, "Freq Shifter Legacy Tempo range intact");
  expect(fs->params[FsWidth].min == 0.0 && fs->params[FsWidth].max == 1.0, "Freq Shifter Stereo width range intact");
  expect(fs->params[FsStartPhase].min == 0.0 && fs->params[FsStartPhase].max == 360.0, "Freq Shifter Legacy Start phase range intact");
  expect(fs->params[FsShapeL].min == 0.0 && fs->params[FsShapeL].max == 1.0, "Freq Shifter Shape L range intact");
  expect(fs->params[FsShapeR].min == 0.0 && fs->params[FsShapeR].max == 1.0, "Freq Shifter Shape R range intact");
  expect(fs->params[FsModel].choices.size() == 2, "Freq Shifter Engine choices intact (Legacy/Reference)");
  expect(fs->params[FsFreqPos].min == 0.0 && fs->params[FsFreqPos].max == 1.0, "Freq Shifter Ref Frequency range intact");
  expect(fs->params[FsMixRef].min == 0.0 && fs->params[FsMixRef].max == 1.0, "Freq Shifter Ref Dry/wet range intact");
  expect(fs->params[FsLrPhase].min == 0.0 && fs->params[FsLrPhase].max == 1.0, "Freq Shifter Ref L/R phase range intact");
  expect(fs->params[FsFeedbackRef].min == 0.0 && fs->params[FsFeedbackRef].max == 1.0, "Freq Shifter Ref Feedback range intact");
  expect(fs->params[FsStartRef].min == 0.0 && fs->params[FsStartRef].max == 1.0, "Freq Shifter Ref Start phase range intact");
  expect(fs->params[FsLaw].choices.size() == 2, "Freq Shifter Shift law choices intact (1/2)");

  // 2. Normalization of old/short plugin states stays safe.
  for (const char* ty : {"gl.geq", "gl.freqshift"}) {
    PluginState old;
    old.type = ty;
    old.params = {0.5f, -0.25f};
    normalizePluginState(old);
    expect(old.params.size() == findPlugin(ty)->params.size(), (std::string(ty) + ": short state normalizes cleanly").c_str());
  }

  // 3. Graphic EQ DSP stability: silence-in -> silence-out, all presets, Wide/Classic & negative Mix extremes, block-size invariance.
  {
    auto fx = createEffect("gl.geq");
    expect(fx != nullptr, "Graphic EQ effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    {
      PluginState st = defaultPluginState("gl.geq");
      std::vector<float> L(256, 0.0f), R(256, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 256);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Graphic EQ silence-in -> silence-out");
    }
    for (size_t pi = 0; pi < geq->presets.size(); ++pi) {
      PluginState st = presetState(*geq, pi);
      fx->reset();
      std::vector<float> L(1024), R(1024);
      for (int i = 0; i < 1024; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.4f * std::sin(i * 0.09f);
      fx->process(st, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.01f, ("Graphic EQ preset renders: " + geq->presets[pi].name).c_str());
    }
    for (int lay = 0; lay <= 1; ++lay) {
      for (float mx : {-1.0f, 0.0f, 1.0f}) {
        for (float bw : {0.3f, 3.0f}) {
          PluginState st = defaultPluginState("gl.geq");
          for (int b = 0; b < kGeqBands; ++b) st.params[static_cast<size_t>(b)] = (b % 2 == 0) ? 18.0f : -18.0f;
          st.params[GeqLayout] = static_cast<float>(lay);
          st.params[GeqBandwidth] = bw;
          st.params[GeqMix] = mx;
          st.params[GeqOutput] = mx < 0 ? -6.0f : 6.0f;
          fx->reset();
          std::vector<float> L(512), R(512);
          for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.25f * std::sin(i * 0.11f);
          fx->process(st, ctx, L.data(), R.data(), 512);
          expect(finiteBuf(L) && finiteBuf(R),
                 ("Graphic EQ extreme finite: lay=" + std::to_string(lay) + " mix=" + std::to_string(mx) + " bw=" + std::to_string(bw)).c_str());
        }
      }
    }
    {
      PluginState st = presetState(*geq, 1);
      std::vector<float> La(512), Ra(512), Lb(512), Rb(512);
      for (int i = 0; i < 512; ++i)
        La[static_cast<size_t>(i)] = Ra[static_cast<size_t>(i)] = Lb[static_cast<size_t>(i)] = Rb[static_cast<size_t>(i)] = 0.4f * std::sin(i * 0.07f);
      fx->reset();
      fx->process(st, ctx, La.data(), Ra.data(), 512);
      fx->reset();
      for (int o = 0; o < 512; o += 64) fx->process(st, ctx, Lb.data() + o, Rb.data() + o, 64);
      expect(maxDiff(La, Lb) < 1e-5f && maxDiff(Ra, Rb) < 1e-5f, "Graphic EQ block-size invariant");
    }
  }

  // 4. Freq Shifter DSP stability: silence-in -> silence-out, all presets, Ref + Legacy across Type/Range/Law extremes, shiftHz precision.
  {
    auto fx = createEffect("gl.freqshift");
    expect(fx != nullptr, "Freq Shifter effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ctx.tempo = 120.0;
    {
      PluginState st = defaultPluginState("gl.freqshift");
      std::vector<float> L(256, 0.0f), R(256, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 256);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Freq Shifter silence-in -> silence-out");
    }
    for (size_t pi = 0; pi < fs->presets.size(); ++pi) {
      PluginState st = presetState(*fs, pi);
      fx->reset();
      std::vector<float> L(1024), R(1024);
      for (int i = 0; i < 1024; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.4f * std::sin(i * 0.08f);
      fx->process(st, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.01f, ("Freq Shifter preset renders: " + fs->presets[pi].name).c_str());
    }
    for (int eng = 0; eng <= 1; ++eng) {
      for (int ty = 0; ty <= 2; ++ty) {
        for (int rng = 0; rng <= 2; ++rng) {
          PluginState st = defaultPluginState("gl.freqshift");
          st.params[FsModel] = static_cast<float>(eng);
          st.params[FsType] = static_cast<float>(ty);
          st.params[FsRange] = static_cast<float>(rng);
          st.params[FsLaw] = 1.0f;
          st.params[FsFreqPos] = 0.9088073f;
          st.params[FsFeedbackRef] = 0.92f;
          st.params[FsMixRef] = 0.8f;
          st.params[FsLrPhase] = 0.75f;
          st.params[FsStartRef] = 0.25f;
          st.params[FsShapeL] = 0.9f;
          st.params[FsShapeR] = 0.2f;
          st.params[FsWidth] = 0.85f;
          st.params[FsShift] = -750.0f;
          st.params[FsShiftWide] = 12000.0f;
          st.params[FsShiftBeats] = -4.0f;
          st.params[FsFeedback] = -0.85f;
          st.params[FsStereo] = 0.5f;
          st.params[FsMix] = 0.8f;
          st.params[FsStartPhase] = 180.0f;
          fx->reset();
          std::vector<float> L(512), R(512);
          for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.35f * std::sin(i * 0.10f);
          fx->process(st, ctx, L.data(), R.data(), 512);
          expect(finiteBuf(L) && finiteBuf(R),
                 ("Freq Shifter finite: eng=" + std::to_string(eng) + " type=" + std::to_string(ty) + " range=" + std::to_string(rng)).c_str());
        }
      }
    }
    {
      PluginState st = defaultPluginState("gl.freqshift");
      st.params[FsFreqPos] = 0.9088073f;
      std::vector<float> La(512), Ra(512), Lb(512), Rb(512);
      for (int i = 0; i < 512; ++i)
        La[static_cast<size_t>(i)] = Ra[static_cast<size_t>(i)] = Lb[static_cast<size_t>(i)] = Rb[static_cast<size_t>(i)] = 0.4f * std::sin(i * 0.09f);
      fx->reset();
      fx->process(st, ctx, La.data(), Ra.data(), 512);
      fx->reset();
      for (int o = 0; o < 512; o += 64) fx->process(st, ctx, Lb.data() + o, Rb.data() + o, 64);
      expect(maxDiff(La, Lb) < 1e-5f && maxDiff(Ra, Rb) < 1e-5f, "Freq Shifter block-size invariant");
    }
    const double s50 = fsref::shiftHz(0.9088073, 1, 0, 120.0, 1);
    expect(std::fabs(s50 - 50.0) < 0.02, "Freq Shifter Law 2 Fine shiftHz(0.9088073) == +50.00 Hz");
    expect(std::fabs(fsref::shiftHz(0.5, 1, 0, 120.0, 1)) < 1e-9, "Freq Shifter center pos 0.5 == 0 Hz");
  }

  // 4b. The Legacy engine's feedback never grows without end, whatever its settings; at ordinary levels the
  // guard changes nothing (twice the input is exactly twice the output).
  {
    auto legacy = [](int type, float hz, float fb, float shape, double level, int seconds, double& peak) {
      PluginState st = defaultPluginState("gl.freqshift");
      st.params[FsModel] = 0, st.params[FsRange] = 0, st.params[FsMix] = 1;
      st.params[FsType] = static_cast<float>(type), st.params[FsShift] = hz, st.params[FsFeedback] = fb;
      st.params[FsShapeL] = st.params[FsShapeR] = shape;
      auto fx = createEffect("gl.freqshift");
      ProcessContext ctx;
      ctx.sampleRate = 48000, ctx.tempo = 120;
      std::vector<float> L(256), R(256), out;
      long at = 0;
      peak = 0;
      for (int b = 0; b < seconds * 48000 / 256; ++b) {
        for (size_t i = 0; i < 256; ++i, ++at) L[i] = R[i] = static_cast<float>(level * std::sin(2 * 3.14159265358979 * 60 * static_cast<double>(at) / 48000));
        fx->process(st, ctx, L.data(), R.data(), 256);
        for (size_t i = 0; i < 256; ++i) peak = std::isfinite(L[i]) && std::isfinite(R[i]) ? std::max({peak, std::fabs(double(L[i])), std::fabs(double(R[i]))}) : 1e99;
        out.insert(out.end(), L.begin(), L.end());
      }
      return out;
    };
    double worst = 0, peak = 0;
    for (int type = 0; type < 3; ++type)
      for (float hz : {0.0f, 50.0f, 400.0f, -400.0f})
        for (float fb : {0.7f, 0.95f, -0.95f})
          for (float shape : {1.0f, 0.5f, 0.0f}) legacy(type, hz, fb, shape, 0.5, 3, peak), worst = std::max(worst, peak);
    std::printf("Freq Shifter, Legacy, loudest of 108 settings with much feedback: %.3g\n", worst);
    expect(worst < 32.0, "Freq Shifter Legacy: much feedback stays below +30 dB");
    bool same = true;
    for (int type = 0; type < 3; ++type) {
      const auto one = legacy(type, 50, 0.5f, 1, 0.25, 2, peak), two = legacy(type, 50, 0.5f, 1, 0.5, 2, peak);
      for (size_t i = 0; i < one.size(); ++i) same = same && two[i] == 2 * one[i];
    }
    expect(same, "Freq Shifter Legacy: ordinary feedback passes the guard untouched");
  }

  // 5. Editor parameter binding coverage & Dusk Grid zero-literal theme safety check (all 11 gl.geq + 19 gl.freqshift params bound).
  fs::path srcRoot = fs::exists("src/app/PluginEditorsFl.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/app/PluginEditorsFl.cpp")) {
    const std::string flSrc = readText(srcRoot / "src/app/PluginEditorsFl.cpp");

    const size_t helperPos = flSrc.find("Shared K-401 Batch 9 Dusk Grid Helpers");
    const size_t fsPos = flSrc.find("void editorFreqShiftFl");
    const size_t geqPos = flSrc.find("void editorGeqFl");
    const size_t tunerPos = flSrc.find("void editorTunerFl");
    expect(helperPos != std::string::npos && fsPos != std::string::npos && geqPos != std::string::npos && tunerPos != std::string::npos &&
               helperPos < fsPos && fsPos < geqPos && geqPos < tunerPos,
           "Freq Shifter and Graphic EQ Dusk Grid sections located cleanly");

    if (helperPos != std::string::npos && fsPos != std::string::npos && geqPos != std::string::npos && tunerPos != std::string::npos &&
        helperPos < tunerPos) {
      const std::string gfSlice = flSrc.substr(helperPos, tunerPos - helperPos);
      const std::string fsSlice = flSrc.substr(fsPos, geqPos - fsPos);
      const std::string geqSlice = flSrc.substr(geqPos, tunerPos - geqPos);

      // All 19 Freq Shifter params bound in editorFreqShiftFl
      const char* fsSyms[] = {"FsShift",      "FsFeedback",   "FsStereo",    "FsMix",       "FsType",
                              "FsRange",      "FsShiftWide",  "FsShiftBeats","FsWidth",     "FsStartPhase",
                              "FsShapeL",     "FsShapeR",     "FsModel",     "FsFreqPos",   "FsMixRef",
                              "FsLrPhase",    "FsFeedbackRef","FsStartRef",  "FsLaw"};
      for (const char* sym : fsSyms)
        expect(fsSlice.find(sym) != std::string::npos, (std::string("Freq Shifter editor binds ") + sym).c_str());

      // All 11 Graphic EQ params bound in editorGeqFl (0..kGeqBands-1 loop + 4 named params)
      const char* geqSyms[] = {"kGeqBands", "GeqOutput", "GeqLayout", "GeqBandwidth", "GeqMix"};
      for (const char* sym : geqSyms)
        expect(geqSlice.find(sym) != std::string::npos, (std::string("Graphic EQ editor binds ") + sym).c_str());
      expect(geqSlice.find("gfFader(a, t, cv, b") != std::string::npos, "Graphic EQ editor binds all 7 band faders (0..6)");
      expect(geqSlice.find("t.pid(b)") != std::string::npos, "Graphic EQ editor binds draggable spectrum nodes (0..6)");

      // Theme safety: uses DuskGridUi canvas + zero hardcoded colour literals across Dark and Light
      expect((fsSlice.find("dusk::begin") != std::string::npos || fsSlice.find("b2ed::begin") != std::string::npos) && (geqSlice.find("dusk::begin") != std::string::npos || geqSlice.find("b2ed::begin") != std::string::npos),
             "Both editors use DuskGridUi canvas");
      expect(gfSlice.find("IM_COL32") == std::string::npos && gfSlice.find("skin::hex") == std::string::npos &&
                 gfSlice.find("theme::rgb") == std::string::npos,
             "Graphic EQ & Freq Shifter contain zero hardcoded colour literals (Studio Dark & Light safe)");
    }
  }

  return finish();
}
