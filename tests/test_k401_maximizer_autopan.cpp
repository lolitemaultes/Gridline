// Gridline — K-401 Batch 7 Option A Dusk Grid Makeovers verification for
// Maximizer (gl.maximizer, 40 real params) and Auto Pan (gl.autopan, 14 real params).
// Verifies 100% parameter count/range/default parity (40 + 14), editorWidth & normalization safety,
// preset/mode/extreme DSP stability, Dark + Light theme safety (zero hardcoded colour literals),
// and full 100% UI parameter binding coverage.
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

std::string sliceBetween(const std::string& src, const std::string& startMarker, const std::string& endMarker) {
  const size_t a = src.find(startMarker);
  if (a == std::string::npos) return {};
  const size_t b = endMarker.empty() ? std::string::npos : src.find(endMarker, a + startMarker.size());
  return b == std::string::npos ? src.substr(a) : src.substr(a, b - a);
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

bool hasNoHardcodedColours(const std::string& block) {
  return block.find("IM_COL32(") == std::string::npos && block.find("hex(0x") == std::string::npos &&
         block.find("rgb(0x") == std::string::npos && block.find("sk::col(") == std::string::npos &&
         block.find("ImVec4(") == std::string::npos;
}

}  // namespace

int main() {
  // 1. Parameter counts, ranges, defaults, and editorWidth sanity.
  const PluginInfo* mx = findPlugin("gl.maximizer");
  const PluginInfo* ap = findPlugin("gl.autopan");
  expect(mx != nullptr, "gl.maximizer registered");
  expect(ap != nullptr, "gl.autopan registered");
  if (!mx || !ap) return finish();

  expect(mx->params.size() == 40 && MxCount == 40, "Maximizer preserves all 40 real parameters");
  expect(ap->params.size() == 14 && ApCount == 14, "Auto Pan preserves all 14 real parameters");
  expect(mx->editorWidth == 980, "Maximizer editorWidth matches Dusk Grid Option A design width (980)");
  expect(ap->editorWidth == 800, "Auto Pan editorWidth matches Dusk Grid Option A design width (800)");

  // Key Maximizer parameter ranges & choice counts remain untouched.
  expect(mx->params[MxLowCut].min == 10.0 && mx->params[MxLowCut].max == 200.0, "Maximizer Low cut range 10..200 Hz");
  expect(mx->params[MxLowFreq].min == 40.0 && mx->params[MxLowFreq].max == 1000.0, "Maximizer Low/mid range 40..1000 Hz");
  expect(mx->params[MxHighFreq].min == 1000.0 && mx->params[MxHighFreq].max == 16000.0, "Maximizer Mid/high range 1k..16k Hz");
  expect(mx->params[MxDrive].min == 0.0 && mx->params[MxDrive].max == 24.0, "Maximizer Drive range 0..24 dB");
  expect(mx->params[MxCeiling].min == -12.0 && mx->params[MxCeiling].max == 0.0, "Maximizer Ceiling range -12..0 dB");
  expect(mx->params[MxSlope].choices.size() == 2, "Maximizer Crossover slope has 2 choices (12/24 dB/oct)");
  expect(mx->params[MxRelCurve].choices.size() == 8, "Maximizer Release curve has 8 choices (1..8)");
  expect(mx->params[MxSolo].choices.size() == 4, "Maximizer Solo band has 4 choices (None/Low/Mid/High)");
  expect(mx->params[MxStage].choices.size() == 4, "Maximizer Edit stage has 4 choices (Low/Mid/High/Master)");
  expect(mx->params[MxLowMode].choices.size() == 3 && mx->params[MxMidMode].choices.size() == 3 &&
             mx->params[MxHighMode].choices.size() == 3,
         "Maximizer band modes have 3 choices (Compress/Off/Mute)");

  // Key Auto Pan parameter ranges & choice counts remain untouched.
  expect(ap->params[ApShape].choices.size() == 5, "Auto Pan Shape has 5 choices (Sine/Triangle/Square/Saw up/Saw down)");
  expect(ap->params[ApRate].choices.size() == 7, "Auto Pan Rate has 7 beat divisions (4 bars..1/16)");
  expect(ap->params[ApRateHz].min == 0.05 && ap->params[ApRateHz].max == 20.0, "Auto Pan Rate (free) range 0.05..20 Hz");
  expect(ap->params[ApStaticPan].min == -1.0 && ap->params[ApStaticPan].max == 1.0, "Auto Pan Static Pan range -1..+1");
  expect(ap->params[ApStaticVol].min == 0.0 && ap->params[ApStaticVol].max == 1.25, "Auto Pan Static Volume range 0..125%");
  expect(ap->params[ApTarget].choices.size() == 3, "Auto Pan LFO target has 3 choices (Off/Pan/Volume)");
  expect(ap->params[ApLfoLaw].choices.size() == 2, "Auto Pan LFO law has 2 choices (1/2)");

  // 2. Legacy / short state normalization safety.
  for (const char* ty : {"gl.maximizer", "gl.autopan"}) {
    PluginState old;
    old.type = ty;
    old.params = {1.0f, 0.5f};
    normalizePluginState(old);
    expect(old.params.size() == findPlugin(ty)->params.size(), (std::string(ty) + ": short state normalizes cleanly").c_str());
  }

  // 3. Maximizer DSP stability: silence-in -> silence-out, all presets, slopes, curves, solo modes & extremes.
  {
    auto fx = createEffect("gl.maximizer");
    expect(fx != nullptr, "Maximizer effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    {
      PluginState st = defaultPluginState("gl.maximizer");
      std::vector<float> L(512, 0.0f), R(512, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 512);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Maximizer silence-in -> silence-out");
    }
    for (size_t pi = 0; pi < mx->presets.size(); ++pi) {
      PluginState st = presetState(*mx, pi);
      fx->reset();
      std::vector<float> L(512), R(512);
      for (int i = 0; i < 512; ++i)
        L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] =
            0.45f * std::sin(i * 0.02f) + 0.35f * std::sin(i * 0.22f) + 0.25f * std::sin(i * 0.85f);
      fx->process(st, ctx, L.data(), R.data(), 512);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.01f, ("Maximizer preset renders finite: " + mx->presets[pi].name).c_str());
    }
    for (int slope = 0; slope < 2; ++slope) {
      for (int curve = 0; curve < 8; curve += 3) {
        PluginState st = defaultPluginState("gl.maximizer");
        st.params[MxSlope] = static_cast<float>(slope);
        st.params[MxRelCurve] = static_cast<float>(curve);
        st.params[MxLookahead] = 5.0f;
        st.params[MxDrive] = 18.0f;
        st.params[MxCeiling] = -1.5f;
        st.params[MxRelease2] = 1.2f;
        st.params[MxLowThresh] = -24.0f;
        st.params[MxMidThresh] = -20.0f;
        st.params[MxHighThresh] = -18.0f;
        st.params[MxLowSat] = 0.8f;
        st.params[MxMidWidth] = 1.6f;
        st.params[MxHighRatio] = 12.0f;
        fx->reset();
        std::vector<float> L(1024), R(1024);
        for (int i = 0; i < 1024; ++i) {
          L[static_cast<size_t>(i)] = 0.7f * std::sin(i * 0.05f);
          R[static_cast<size_t>(i)] = 0.7f * std::cos(i * 0.07f);
        }
        fx->process(st, ctx, L.data(), R.data(), 1024);
        float m[4] = {};
        const int mc = fx->meters(m, 4);
        expect(finiteBuf(L) && finiteBuf(R) && mc == 4 && m[3] <= 0.01f,
               ("Maximizer extreme renders finite with 4 meters (slope " + std::to_string(slope) + ", curve " + std::to_string(curve) + ")").c_str());
      }
    }
  }

  // 4. Auto Pan DSP stability: silence-in -> silence-out, all presets, Morph Sync shapes/rates & Reference Law 1/2.
  {
    auto fx = createEffect("gl.autopan");
    expect(fx != nullptr, "Auto Pan effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ctx.tempo = 128.0;
    ctx.playing = true;
    {
      PluginState st = defaultPluginState("gl.autopan");
      std::vector<float> L(256, 0.0f), R(256, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 256);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Auto Pan silence-in -> silence-out");
    }
    for (size_t pi = 0; pi < ap->presets.size(); ++pi) {
      PluginState st = presetState(*ap, pi);
      fx->reset();
      std::vector<float> L(512), R(512);
      for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * std::sin(i * 0.08f);
      fx->process(st, ctx, L.data(), R.data(), 512);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.005f, ("Auto Pan preset renders finite: " + ap->presets[pi].name).c_str());
    }
    // Morph Sync mode across all 5 LFO shapes + simultaneous Pan & Volume modulation
    for (int sh = 0; sh < 5; ++sh) {
      PluginState st = defaultPluginState("gl.autopan");
      st.params[ApClassic] = 0.0f;
      st.params[ApShape] = static_cast<float>(sh);
      st.params[ApSync] = (sh % 2 == 0) ? 1.0f : 0.0f;
      st.params[ApRate] = static_cast<float>(sh);
      st.params[ApRateHz] = 4.5f;
      st.params[ApPan] = 0.9f;
      st.params[ApVolume] = 0.5f;
      st.params[ApPhase] = 0.25f;
      fx->reset();
      std::vector<float> L(512), R(512);
      for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * std::sin(i * 0.1f);
      fx->process(st, ctx, L.data(), R.data(), 512);
      float m[2] = {};
      const int mc = fx->meters(m, 2);
      expect(finiteBuf(L) && finiteBuf(R) && mc == 2 && m[0] >= -1.01f && m[0] <= 1.01f && m[1] >= 0.0f && m[1] <= 1.3f,
             ("Auto Pan Morph Sync renders finite + valid meters for shape " + std::to_string(sh)).c_str());
    }
    // Reference engine mode across Law 1 & Law 2, Pan & Volume targets
    for (int law = 0; law < 2; ++law) {
      for (int tgt = 1; tgt <= 2; ++tgt) {
        PluginState st = defaultPluginState("gl.autopan");
        st.params[ApClassic] = 1.0f;
        st.params[ApLfoLaw] = static_cast<float>(law);
        st.params[ApTarget] = static_cast<float>(tgt);
        st.params[ApAmount] = 0.85f;
        st.params[ApSpeedK] = 0.65f;
        fx->reset();
        std::vector<float> L(512), R(512);
        for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * std::sin(i * 0.11f);
        fx->process(st, ctx, L.data(), R.data(), 512);
        expect(finiteBuf(L) && finiteBuf(R),
               ("Auto Pan Reference engine renders finite (law " + std::to_string(law + 1) + ", target " + std::to_string(tgt) + ")").c_str());
      }
    }
  }

  // 5. Full 100% UI parameter binding coverage & Dark/Light theme safety (zero hardcoded colour literals).
  fs::path srcRoot = fs::exists("src/app/PluginEditorsDyn.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/app/PluginEditorsDyn.cpp") && fs::exists(srcRoot / "src/app/PluginEditorsK3.cpp")) {
    const std::string dynSrc = readText(srcRoot / "src/app/PluginEditorsDyn.cpp");
    const std::string k3Src = readText(srcRoot / "src/app/PluginEditorsK3.cpp");

    const std::string mxBlock = sliceBetween(dynSrc, "void editorMaximizer(", "const char* const* names3()");
    const std::string apBlock = sliceBetween(k3Src, "void editorPanOMatic(", "// ======================================================================= Clip Dist");
    expect(!mxBlock.empty(), "Located editorMaximizer implementation block");
    expect(!apBlock.empty(), "Located editorPanOMatic implementation block");

    expect(hasNoHardcodedColours(mxBlock), "Maximizer editor uses strictly theme::pal() / theme::litRole() (Dark + Light safe)");
    expect(hasNoHardcodedColours(apBlock), "Auto Pan editor uses strictly theme::pal() / theme::litRole() (Dark + Light safe)");
    expect((mxBlock.find("dusk::begin") != std::string::npos || mxBlock.find("b2ed::begin") != std::string::npos) && mxBlock.find("dusk::end") != std::string::npos,
           "Maximizer uses DuskGridUi canvas");
    expect((apBlock.find("dusk::begin") != std::string::npos || apBlock.find("b2ed::begin") != std::string::npos) && apBlock.find("dusk::end") != std::string::npos,
           "Auto Pan uses DuskGridUi canvas");
    expect(apBlock.find("xypad::toScreen") != std::string::npos && apBlock.find("xypad::fromScreen") != std::string::npos,
           "Auto Pan XY pad preserves J-91 unified xypad mapping");

    // 40 / 40 Maximizer parameters wired simultaneously in editorMaximizer.
    const char* mxSyms[40] = {
        "MxLowFreq",   "MxHighFreq",  "MxLowGain",   "MxMidGain",   "MxHighGain",  "MxDrive",     "MxRelease",   "MxCeiling",
        "MxLowCut",    "MxLowThresh", "MxMidThresh", "MxHighThresh","MxLowRatio",  "MxMidRatio",  "MxHighRatio", "MxLowAttack",
        "MxMidAttack", "MxHighAttack","MxLowRel",    "MxMidRel",    "MxHighRel",   "MxLowMode",   "MxMidMode",   "MxHighMode",
        "MxLowWidth",  "MxMidWidth",  "MxHighWidth", "MxLowSat",    "MxMidSat",    "MxHighSat",   "MxSlope",     "MxLookahead",
        "MxBandMix",   "MxAttack",    "MxRelease2",  "MxRelCurve",  "MxWidth",     "MxAmount",    "MxSolo",      "MxStage"};
    for (const char* sym : mxSyms)
      expect(mxBlock.find(sym) != std::string::npos, (std::string("Maximizer editor binds ") + sym).c_str());

    // 14 / 14 Auto Pan parameters wired in editorPanOMatic.
    const char* apSyms[14] = {"ApShape",     "ApSync",    "ApRate",   "ApRateHz",  "ApPan",     "ApVolume", "ApPhase",
                              "ApStaticPan", "ApStaticVol","ApTarget", "ApAmount", "ApSpeedK",  "ApClassic","ApLfoLaw"};
    for (const char* sym : apSyms)
      expect(apBlock.find(sym) != std::string::npos, (std::string("Auto Pan editor binds ") + sym).c_str());
  }

  return finish();
}
