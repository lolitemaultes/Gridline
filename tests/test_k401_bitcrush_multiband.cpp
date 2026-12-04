// Gridline — K-401 Batch 4 Option A Dusk Grid Makeovers verification for
// Bitcrusher (gl.bitcrush, 16 real params) and Multiband Compressor (gl.multiband, 37 real params).
// Verifies 100% parameter count/range/default parity (16 + 37), editorWidth & normalization safety,
// preset/mode/extreme DSP stability, Dark + Light theme safety (zero hardcoded literals in our editors),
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
#include "../src/engine/GraphModels.h"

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

}  // namespace

int main() {
  // 1. Parameter counts, ranges, defaults, and editorWidth sanity.
  const PluginInfo* bc = findPlugin("gl.bitcrush");
  const PluginInfo* mb = findPlugin("gl.multiband");
  expect(bc != nullptr, "gl.bitcrush registered");
  expect(mb != nullptr, "gl.multiband registered");
  if (!bc || !mb) return finish();

  expect(bc->params.size() == 16 && BcCount == 16, "Bitcrusher preserves all 16 real parameters");
  expect(mb->params.size() == 37 && MbCount == 37, "Multiband Compressor preserves all 37 real parameters (29 active + 8 legacy)");
  expect(bc->editorWidth == 800, "Bitcrusher editorWidth matches Dusk Grid Option A design width (800)");
  expect(mb->editorWidth == 980, "Multiband Compressor editorWidth matches Dusk Grid Option A design width (980)");

  // Key parameter ranges & choice counts remain untouched.
  expect(bc->params[BcBits].min == 1.0 && bc->params[BcBits].max == 24.0, "Bitcrusher Bits range 1..24");
  expect(bc->params[BcRate].min == kBcRateMin && bc->params[BcRate].max == kBcRateOff, "Bitcrusher Rate range 50..48000");
  expect(bc->params[BcFilterType].choices.size() == 4, "Bitcrusher Tone Filter has 4 modes (LP/HP/BP/Notch)");
  expect(bc->params[BcFilterPos].choices.size() == 2, "Bitcrusher Filter position has 2 modes (Before/After)");
  expect(bc->params[BcOutput].min == -24.0 && bc->params[BcOutput].max == 12.0, "Bitcrusher Output range -24..+12 dB");

  expect(mb->params[MbFilterType].choices.size() == 3, "Multiband has 3 crossover topologies (Butterworth/Linear FIR/LR4)");
  expect(mb->params[MbEdgeMode].choices.size() == 2, "Multiband has 2 edge modes (Linked/Independent)");
  expect(mb->params[MbLowState].choices.size() == 3 && mb->params[MbMidState].choices.size() == 3 && mb->params[MbHighState].choices.size() == 3,
         "Multiband band states have 3 choices (Compress/Bypass/Mute)");
  expect(mb->params[MbLowXover].min == 20.0 && mb->params[MbHighXover].max == 20000.0, "Multiband crossover edges span 20 Hz..20 kHz");
  expect(mb->params[MbOutput].min == -24.0 && mb->params[MbOutput].max == 9.54, "Multiband Output range intact");

  // 2. Legacy / short state normalization safety.
  for (const char* ty : {"gl.bitcrush", "gl.multiband"}) {
    PluginState old;
    old.type = ty;
    old.params = {1.0f, 0.5f};
    normalizePluginState(old);
    expect(old.params.size() == findPlugin(ty)->params.size(), (std::string(ty) + ": short state normalizes cleanly").c_str());
  }

  // 3. Bitcrusher DSP stability: silence-in -> silence-out, all presets, all filter modes & extremes.
  {
    auto fx = createEffect("gl.bitcrush");
    expect(fx != nullptr, "Bitcrusher effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    {
      PluginState st = defaultPluginState("gl.bitcrush");
      std::vector<float> L(256, 0.0f), R(256, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 256);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Bitcrusher silence-in -> silence-out");
    }
    for (size_t pi = 0; pi < bc->presets.size(); ++pi) {
      PluginState st = presetState(*bc, pi);
      fx->reset();
      std::vector<float> L(512), R(512);
      for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.55f * std::sin(i * 0.07f);
      fx->process(st, ctx, L.data(), R.data(), 512);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.005f, ("Bitcrusher preset renders finite: " + bc->presets[pi].name).c_str());
    }
    // Parameter extremes: 1-bit + 50 Hz + Squarize + Dither + AA + Smooth + Punch/Preserve/Impact + all 4 filter modes Pre/Post.
    for (int ftype = 0; ftype < 4; ++ftype) {
      for (int fpos = 0; fpos < 2; ++fpos) {
        PluginState st = defaultPluginState("gl.bitcrush");
        st.params[BcBits] = 1.0f;
        st.params[BcRate] = static_cast<float>(kBcRateMin);
        st.params[BcSquarize] = 1.0f;
        st.params[BcDither] = 1.0f;
        st.params[BcAntiAlias] = 1.0f;
        st.params[BcSmooth] = 1.0f;
        st.params[BcFilterOn] = 1.0f;
        st.params[BcFilterType] = static_cast<float>(ftype);
        st.params[BcFilterFreq] = 1800.0f;
        st.params[BcFilterReso] = 0.95f;
        st.params[BcFilterPos] = static_cast<float>(fpos);
        st.params[BcPunch] = 1.0f;
        st.params[BcPreserve] = 0.05f;
        st.params[BcImpact] = 0.1f;
        st.params[BcMix] = 1.0f;
        st.params[BcOutput] = 6.0f;
        fx->reset();
        std::vector<float> L(512), R(512);
        for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.7f * std::sin(i * 0.09f);
        fx->process(st, ctx, L.data(), R.data(), 512);
        expect(finiteBuf(L) && finiteBuf(R),
               ("Bitcrusher extreme renders finite (type " + std::to_string(ftype) + ", pos " + std::to_string(fpos) + ")").c_str());
      }
    }
  }

  // 4. Multiband Compressor DSP stability: silence-in -> silence-out, all presets, all 3 filter topologies,
  //    Linked/Independent edges, band states, limiter, and graphmodel band responses.
  {
    auto fx = createEffect("gl.multiband");
    expect(fx != nullptr, "Multiband Compressor effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    {
      PluginState st = defaultPluginState("gl.multiband");
      std::vector<float> L(256, 0.0f), R(256, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 256);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Multiband silence-in -> silence-out");
    }
    for (size_t pi = 0; pi < mb->presets.size(); ++pi) {
      PluginState st = presetState(*mb, pi);
      fx->reset();
      std::vector<float> L(512), R(512);
      for (int i = 0; i < 512; ++i)
        L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.4f * std::sin(i * 0.02f) + 0.3f * std::sin(i * 0.25f) + 0.2f * std::sin(i * 0.9f);
      fx->process(st, ctx, L.data(), R.data(), 512);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.005f, ("Multiband preset renders finite: " + mb->presets[pi].name).c_str());
    }
    for (int ftype = 0; ftype < 3; ++ftype) {
      PluginState st = defaultPluginState("gl.multiband");
      st.params[MbFilterType] = static_cast<float>(ftype);
      st.params[MbEdgeMode] = (ftype == 1) ? 1.0f : 0.0f;
      st.params[MbLowXover] = 180.0f;
      st.params[MbMidLowEdge] = 220.0f;
      st.params[MbMidHighEdge] = 3600.0f;
      st.params[MbHighXover] = 4200.0f;
      st.params[MbLowRatio] = 1000.0f;
      st.params[MbMidThresh] = -42.0f;
      st.params[MbHighGain] = 12.0f;
      st.params[MbLimiter] = 1.0f;
      st.params[MbOutput] = 6.0f;
      fx->reset();
      std::vector<float> L(512), R(512);
      for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.6f * std::sin(i * 0.11f);
      fx->process(st, ctx, L.data(), R.data(), 512);
      expect(finiteBuf(L) && finiteBuf(R), ("Multiband topology renders finite: " + std::to_string(ftype)).c_str());
      const double hz[4] = {60.0, 400.0, 2000.0, 12000.0};
      double lo[4] = {}, mi[4] = {}, hi[4] = {};
      graphmodel::multibandBandResponses(st, 48000.0, hz, 4, lo, mi, hi);
      bool respOk = true;
      for (int k = 0; k < 4; ++k)
        respOk = respOk && std::isfinite(lo[k]) && std::isfinite(mi[k]) && std::isfinite(hi[k]) && lo[k] >= 0.0 && mi[k] >= 0.0 && hi[k] >= 0.0;
      expect(respOk, ("Multiband graphmodel responses finite for topology " + std::to_string(ftype)).c_str());
    }
  }

  // 5. Full 100% UI parameter binding coverage & Dark/Light theme safety (zero hardcoded literals).
  fs::path srcRoot = fs::exists("src/app/PluginEditorsFl.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/app/PluginEditorsFl.cpp") && fs::exists(srcRoot / "src/app/PluginEditorsDynFl.cpp")) {
    const std::string flSrc = readText(srcRoot / "src/app/PluginEditorsFl.cpp");
    const std::string dynSrc = readText(srcRoot / "src/app/PluginEditorsDynFl.cpp");

    const std::string bcBlock = sliceBetween(flSrc, "void editorBitcrush(", "// ================================================================ Low Lifter");
    const std::string mbBlock = sliceBetween(dynSrc, "void editorMultiband(", "// ======================================================================= Transient shaper");
    expect(!bcBlock.empty(), "Located editorBitcrush implementation block");
    expect(!mbBlock.empty(), "Located editorMultiband implementation block");

    // Dark + Light theme compliance: zero hex(...), IM_COL32(...), or rgb(...) literals in either Dusk Grid editor.
    expect(bcBlock.find("IM_COL32(") == std::string::npos && bcBlock.find("hex(0x") == std::string::npos && bcBlock.find("rgb(0x") == std::string::npos,
           "Bitcrusher editor uses strictly theme::pal() / theme::litRole() (Dark + Light safe)");
    expect(mbBlock.find("IM_COL32(") == std::string::npos && mbBlock.find("hex(0x") == std::string::npos && mbBlock.find("rgb(0x") == std::string::npos,
           "Multiband editor uses strictly theme::pal() / theme::litRole() (Dark + Light safe)");
    expect((bcBlock.find("dusk::begin") != std::string::npos || bcBlock.find("b2ed::begin") != std::string::npos), "Bitcrusher uses DuskGridUi canvas");
    expect((mbBlock.find("dusk::begin") != std::string::npos || mbBlock.find("b2ed::begin") != std::string::npos), "Multiband uses DuskGridUi canvas");

    // 16 / 16 Bitcrusher parameters wired in editorBitcrush.
    const char* bcSyms[16] = {"BcBits",       "BcRate",       "BcMix",      "BcFilterOn", "BcFilterType", "BcFilterFreq",
                              "BcFilterReso", "BcFilterPos",  "BcOutput",   "BcPunch",    "BcPreserve",   "BcImpact",
                              "BcSquarize",   "BcAntiAlias",  "BcSmooth",   "BcDither"};
    for (const char* sym : bcSyms)
      expect(bcBlock.find(sym) != std::string::npos, (std::string("Bitcrusher editor binds ") + sym).c_str());

    // 37 / 37 Multiband Compressor parameters wired in editorMultiband (29 active + 8 legacy standby).
    const char* mbSyms[37] = {"MbLowXover",   "MbHighXover",  "MbMidLowEdge", "MbMidHighEdge", "MbEdgeMode", "MbFilterType",
                              "MbLowState",   "MbMidState",   "MbHighState",  "MbLowThresh",   "MbMidThresh", "MbHighThresh",
                              "MbLowRatio",   "MbMidRatio",   "MbHighRatio",  "MbLowHard",     "MbMidHard",   "MbHighHard",
                              "MbLowAtk",     "MbMidAtk",     "MbHighAtk",    "MbLowRel",      "MbMidRel",    "MbHighRel",
                              "MbLowGain",    "MbMidGain",    "MbHighGain",   "MbLimiter",     "MbOutput",    "MbAttack",
                              "MbRelease",    "MbLowTime",    "MbMidTime",    "MbHighTime",    "MbLowKnee",   "MbMidKnee",
                              "MbHighKnee"};
    for (const char* sym : mbSyms)
      expect(mbBlock.find(sym) != std::string::npos, (std::string("Multiband editor binds ") + sym).c_str());
  }

  return finish();
}
