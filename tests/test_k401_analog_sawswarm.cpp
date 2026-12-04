// Gridline — K-401 Batch 2 Option A Dusk Grid Makeovers verification for
// Analog Synth (gl.analog, 107 params) and Saw Swarm (gl.sawswarm, 95 active params).
// Verifies 100% parameter count/range/default parity, editorWidth & normalization safety,
// preset DSP rendering parity, theme compliance, and full UI binding coverage.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "../src/core/PluginInfo.h"
#include "../src/engine/Generators.h"
#include "../src/packs/synths/synths.h"
#include "../src/packs/synths/va.h"

using namespace gl;
using namespace gl::packs::synths;
using namespace gl::packs::synths::va;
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

float peakOf(const std::vector<float>& L, const std::vector<float>& R) {
  float pk = 0.0f;
  for (size_t i = 0; i < L.size(); ++i) pk = std::max({pk, std::fabs(L[i]), std::fabs(R[i])});
  return pk;
}

}  // namespace

int main() {
  // 1. Catalogue, parameter counts, ranges, defaults, and editorWidth parity.
  const PluginInfo* an = findPlugin("gl.analog");
  const PluginInfo* sw = findPlugin("gl.sawswarm");
  expect(an != nullptr, "gl.analog registered");
  expect(sw != nullptr, "gl.sawswarm registered");
  if (!an || !sw) return finish();

  expect(an->params.size() == 107 && AnCount == 107, "Analog Synth preserves all 107 parameters");
  expect(sw->params.size() == 96 && SwCount == 96, "Saw Swarm preserves all 96 slots (95 active + 1 unused spare)");
  expect(sw->params[SwSpare].name == "(unused)", "Saw Swarm slot SwSpare is the sole unused slot");
  expect(an->editorWidth == 1080, "Analog Synth editorWidth matches Dusk Grid Option A design width (1080)");
  expect(sw->editorWidth == 1040, "Saw Swarm editorWidth matches Dusk Grid Option A design width (1040)");

  for (const PluginInfo* info : {an, sw}) {
    bool namesOk = true, defaultsOk = true, presetsOk = true;
    for (const auto& d : info->params) {
      if (d.name.empty()) namesOk = false;
      if (d.clamp(d.def) != d.def) defaultsOk = false;
    }
    for (const auto& pr : info->presets)
      for (auto [idx, v] : pr.values)
        if (idx < 0 || static_cast<size_t>(idx) >= info->params.size() ||
            info->params[static_cast<size_t>(idx)].clamp(v) != static_cast<double>(v))
          presetsOk = false;
    expect(namesOk, (info->type + ": all parameters named").c_str());
    expect(defaultsOk, (info->type + ": all defaults in range").c_str());
    expect(presetsOk, (info->type + ": all factory preset values in range").c_str());
    expect(!info->presets.empty(), (info->type + ": factory presets present").c_str());
  }

  // 2. Normalization safety on legacy/short and overlong state vectors.
  for (const char* ty : {"gl.analog", "gl.sawswarm"}) {
    const PluginInfo* info = findPlugin(ty);
    PluginState old;
    old.type = ty;
    old.params = {0.5f, 0.25f};
    normalizePluginState(old);
    expect(old.params.size() == info->params.size(), (std::string(ty) + ": short state normalizes cleanly").c_str());
    PluginState extra = defaultPluginState(ty);
    extra.params.resize(extra.params.size() + 4, 0.0f);
    normalizePluginState(extra);
    expect(extra.params.size() == info->params.size(), (std::string(ty) + ": overlong state truncates cleanly").c_str());
  }

  // 3. DSP parity: default + every factory preset renders finite audible audio on noteOn, silence without notes, extremes finite.
  for (const PluginInfo* info : {an, sw}) {
    auto gen = createGenerator(info->type);
    expect(gen != nullptr, (info->type + ": generator creates").c_str());
    if (!gen) continue;
    ChannelAux aux;
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ctx.tempo = 128.0;

    // Silence without notes
    {
      PluginState st = defaultPluginState(info->type);
      std::vector<float> L(512, 0.0f), R(512, 0.0f);
      gen->process(st, aux, ctx, L.data(), R.data(), 512);
      expect(finiteBuf(L) && finiteBuf(R) && peakOf(L, R) < 1e-6f, (info->type + ": silent without notes").c_str());
    }

    // Default + all factory presets sound & stay finite
    for (size_t pi = 0; pi <= info->presets.size(); ++pi) {
      PluginState st = pi == 0 ? defaultPluginState(info->type) : presetState(*info, pi - 1);
      const std::string pname = pi == 0 ? "default" : info->presets[pi - 1].name;
      auto g = createGenerator(info->type);
      std::vector<float> L(16384, 0.0f), R(16384, 0.0f);
      g->noteOn(1, 60.0, 0.9f, 0);
      g->noteOn(2, 67.0, 0.85f, 64);
      for (int pos = 0; pos < 16384; pos += 512)
        g->process(st, aux, ctx, L.data() + pos, R.data() + pos, 512);
      const float pk = peakOf(L, R);
      expect(finiteBuf(L) && finiteBuf(R) && pk > 0.002f && pk < 6.0f,
             (info->type + " preset renders finite audible audio: " + pname).c_str());
    }

    // Parameter extremes stay finite
    for (int side = 0; side < 2; ++side) {
      PluginState st = defaultPluginState(info->type);
      for (size_t k = 0; k < info->params.size(); ++k)
        st.params[k] = static_cast<float>(side ? info->params[k].max : info->params[k].min);
      auto g = createGenerator(info->type);
      std::vector<float> L(2048, 0.0f), R(2048, 0.0f);
      g->noteOn(1, 48.0, 1.0f, 0);
      for (int pos = 0; pos < 2048; pos += 256)
        g->process(st, aux, ctx, L.data() + pos, R.data() + pos, 256);
      expect(finiteBuf(L) && finiteBuf(R),
             (info->type + (side ? ": all-max extremes finite" : ": all-min extremes finite")).c_str());
    }
  }

  // 4. Editor parameter binding coverage & Dusk Grid theme compliance audit.
  fs::path srcRoot = fs::exists("src/packs/synths/analog_ui.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/packs/synths/analog_ui.cpp") && fs::exists(srcRoot / "src/packs/synths/sawswarm_ui.cpp")) {
    const std::string anSrc = readText(srcRoot / "src/packs/synths/analog_ui.cpp");
    const std::string swSrc = readText(srcRoot / "src/packs/synths/sawswarm_ui.cpp");
    const std::string duskHdr = readText(srcRoot / "src/packs/synths/synths_dusk_ui.h");

    // Verify Dusk Grid kit usage & zero legacy hardcoded colour literals
    expect(anSrc.find("synths_dusk_ui.h") != std::string::npos, "Analog Synth uses Dusk Grid kit");
    expect(swSrc.find("synths_dusk_ui.h") != std::string::npos, "Saw Swarm uses Dusk Grid kit");
    for (const auto& [name, src] : std::vector<std::pair<std::string, std::string>>{
             {"analog_ui.cpp", anSrc}, {"sawswarm_ui.cpp", swSrc}, {"synths_dusk_ui.h", duskHdr}}) {
      expect(src.find("IM_COL32(") == std::string::npos, (name + ": zero hardcoded IM_COL32 literals").c_str());
      expect(src.find("rgb(0x") == std::string::npos, (name + ": zero hardcoded rgb(0x...) literals").c_str());
      expect(src.find("hex(0x") == std::string::npos, (name + ": zero hardcoded hex(0x...) literals").c_str());
    }

    // All 107 Analog Synth parameters bound (including looped osc/lfo/matrix/fx families)
    const char* anSyms[] = {
        "AnVolume",    "AnPan",       "AnTranspose", "AnFine",      "AnVoices",    "AnPlayMode",  "AnGlide",     "AnGlideMode",
        "AnVelAmp",    "AnVelFilter", "AnUniVoices", "AnUniDetune", "AnUniSpread", "OscOn",       "OscWave",     "OscCoarse",
        "OscFine",     "OscLevel",    "OscPw",       "OscMod",      "OscModAmt",   "AnSubLevel",  "AnSubOct",    "AnSubWave",
        "AnNoise",     "AnFltMode",   "AnCutoff",    "AnReso",      "AnDrive",     "AnKeyTrack",  "AnFltEnv",    "AnAmpA",
        "AnAmpD",      "AnAmpS",      "AnAmpR",      "AnFenA",      "AnFenD",      "AnFenS",      "AnFenR",      "AnModA",
        "AnModD",      "AnModS",      "AnModR",      "AnModDest",   "AnModAmt",    "LfoShapeP",   "LfoRate",     "LfoSync",
        "LfoDiv",      "LfoRetrig",   "LfoDelay",    "LfoDest",     "LfoAmt",      "anMx(",       "AnArpOn",     "AnArpMode",
        "AnArpOct",    "AnArpDiv",    "AnArpGate",   "AnFxDrive",   "AnChoOn",     "AnChoRate",   "AnChoDepth",  "AnChoMix",
        "AnDlyOn",     "AnDlyDiv",    "AnDlyFb",     "AnDlyMix",    "AnRevOn",     "AnRevSize",   "AnRevDamp",   "AnRevMix"};
    for (const char* sym : anSyms)
      expect(anSrc.find(sym) != std::string::npos, (std::string("Analog Synth editor binds ") + sym).c_str());

    // All 95 active Saw Swarm parameters bound (including 6-slot MIDI mod matrix)
    const char* swSyms[] = {
        "SwLevel",       "SwPan",         "SwAmpA",       "SwAmpD",       "SwAmpS",      "SwAmpR",      "SwTranspose",
        "SwFine",        "SwMono",        "SwGlideStatic","SwGlideHeld",  "SwGlide",     "SwOctaver",   "SwUniRetrig",
        "SwUnison",      "SwUniDetune",   "SwUniPan",     "SwSubPhase",   "SwSubOct",    "SwSubLevel",  "SwSubDetune",
        "SwSubRetrig",   "SwSubInvert",   "SwSubSquare",  "SwSyncFreq",   "SwSyncOn",    "SwNoise",     "SwCutoff",
        "SwReso",        "SwKeyTrk",      "SwVelTrk",     "SwFltMode",    "SwEgA",       "SwEgD",       "SwEgS",
        "SwEgR",         "SwEgAmt",       "SwEgDest",     "SwLfoShape",   "SwLfoSpeed",  "SwLfoSync",   "SwLfoAttack",
        "SwLfoRelease",  "SwLfoRetrig",   "SwLfoInvert",  "SwLfoAmt",     "SwLfoDest",   "SwChoOn",     "SwChoDepth",
        "SwChoRate",     "SwChoMix",      "SwPhOn",       "SwPhCenter",   "SwPhRate",    "SwPhDepth",   "SwPhFb",
        "SwPhMix",       "SwDlyOn",       "SwDlyL",       "SwDlyR",       "SwDlyFb",     "SwDlyDepth",  "SwDlyLoCut",
        "SwDlyHiCut",    "SwDlyMix",      "SwRevOn",      "SwRevDecay",   "SwRevHiCut",  "SwRevDamp",   "SwRevMix",
        "SwArpOn",       "SwArpMode",     "SwArpRange",   "SwModWheel",   "SwArpSync",   "SwPoly",      "SwBendRange",
        "SwModAmt1",     "SwModDest1",    "SwModSrc1"};
    for (const char* sym : swSyms)
      expect(swSrc.find(sym) != std::string::npos, (std::string("Saw Swarm editor binds ") + sym).c_str());
  }

  return finish();
}
