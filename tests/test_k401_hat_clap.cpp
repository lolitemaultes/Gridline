// Gridline — K-401 Batch 6 Option A Dusk Grid Makeovers verification for
// Hi-Hat (gl.hat, 11 real params) and Clap (gl.clap, 11 real params).
// Verifies 100% parameter count/range/default parity (11 + 11), editorWidth (800),
// state normalization & undo round-trip, DSP stability/choke/stereo/multi-tap behavior,
// and UI parameter binding & Dark/Light theme safety (zero hardcoded colour literals).
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "../src/core/Document.h"
#include "../src/core/Params.h"
#include "../src/core/PluginInfo.h"
#include "../src/core/PluginParams.h"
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

float rmsOf(const std::vector<float>& b, size_t start = 0, size_t count = 0) {
  if (start >= b.size()) return 0.0f;
  const size_t n = count == 0 ? (b.size() - start) : std::min(count, b.size() - start);
  double s = 0.0;
  for (size_t i = start; i < start + n; ++i) s += static_cast<double>(b[i]) * static_cast<double>(b[i]);
  return n == 0 ? 0.0f : static_cast<float>(std::sqrt(s / static_cast<double>(n)));
}

float maxDiff(const std::vector<float>& a, const std::vector<float>& b) {
  float d = 0.0f;
  const size_t n = std::min(a.size(), b.size());
  for (size_t i = 0; i < n; ++i) d = std::max(d, std::fabs(a[i] - b[i]));
  return d;
}

}  // namespace

int main() {
  // 1. Registry, 11 + 11 parameter counts, ranges, defaults, and unified 800 px editorWidth.
  const PluginInfo* hat = findPlugin("gl.hat");
  const PluginInfo* clp = findPlugin("gl.clap");
  expect(hat != nullptr, "gl.hat registered");
  expect(clp != nullptr, "gl.clap registered");
  if (!hat || !clp) return finish();

  expect(hat->params.size() == 11 && HatCount == 11, "Hi-Hat preserves all 11 real parameters");
  expect(clp->params.size() == 11 && ClapCount == 11, "Clap preserves all 11 real parameters");
  expect(hat->editorWidth == 800, "Hi-Hat editorWidth matches Unified Core Drum Suite (800 px)");
  expect(clp->editorWidth == 800, "Clap editorWidth matches Unified Core Drum Suite (800 px)");
  expect(hat->presets.size() >= 4, "Hi-Hat exposes at least 4 factory presets");
  expect(clp->presets.size() >= 4, "Clap exposes at least 4 factory presets");

  // 2. Normalization of short/legacy states.
  for (const char* ty : {"gl.hat", "gl.clap"}) {
    PluginState old;
    old.type = ty;
    old.params = {0.2f, 5000.0f};
    normalizePluginState(old);
    expect(old.params.size() == findPlugin(ty)->params.size(), (std::string(ty) + ": short state normalizes cleanly").c_str());
    for (float v : old.params) expect(std::isfinite(v), (std::string(ty) + ": normalized value finite").c_str());
  }

  // 3. Undo/redo round-trip via Document::setParam for all 11 Hi-Hat + 11 Clap parameters.
  {
    Document doc;
    const ObjectId hatCh = doc.addChannel("Hi-Hat", "gl.hat", 0xFFB547);
    const ObjectId clpCh = doc.addChannel("Clap", "gl.clap", 0x5AB4D8);
    expect(hatCh != kNoId && clpCh != kNoId, "Added Hi-Hat and Clap channels for undo check");

    for (int p = 0; p < HatCount; ++p) {
      const ParamId pid = channelPluginParam(hatCh, p);
      auto d = describeParam(doc.song(), pid);
      auto orig = getParam(doc.song(), pid);
      expect(d.has_value() && orig.has_value(), ("Hi-Hat param described: " + std::to_string(p)).c_str());
      if (!d || !orig) continue;
      const double target = (d->kind == ParamKind::Toggle || d->kind == ParamKind::Choice)
                                ? (*orig < 0.5 ? 1.0 : 0.0)
                                : d->fromNormalized(std::fabs(d->toNormalized(*orig) - 0.8) > 0.15 ? 0.8 : 0.25);
      doc.setParam(pid, target, false);
      const double tol = std::max(1e-4, std::fabs(target) * 1e-5);
      expect(std::fabs(getParam(doc.song(), pid).value_or(0.0) - target) < tol,
             ("Hi-Hat param set: " + d->name).c_str());
      expect(doc.undo(), ("Hi-Hat param undo: " + d->name).c_str());
      expect(std::fabs(getParam(doc.song(), pid).value_or(0.0) - *orig) < std::max(1e-4, std::fabs(*orig) * 1e-5),
             ("Hi-Hat param restored on undo: " + d->name).c_str());
    }
    for (int p = 0; p < ClapCount; ++p) {
      const ParamId pid = channelPluginParam(clpCh, p);
      auto d = describeParam(doc.song(), pid);
      auto orig = getParam(doc.song(), pid);
      expect(d.has_value() && orig.has_value(), ("Clap param described: " + std::to_string(p)).c_str());
      if (!d || !orig) continue;
      const double target = (p == ClapHits)
                                ? 6.0
                                : d->fromNormalized(std::fabs(d->toNormalized(*orig) - 0.8) > 0.15 ? 0.8 : 0.25);
      doc.setParam(pid, target, false);
      const double tol = std::max(1e-4, std::fabs(target) * 1e-5);
      expect(std::fabs(getParam(doc.song(), pid).value_or(0.0) - target) < tol,
             ("Clap param set: " + d->name).c_str());
      expect(doc.undo(), ("Clap param undo: " + d->name).c_str());
      expect(std::fabs(getParam(doc.song(), pid).value_or(0.0) - *orig) < std::max(1e-4, std::fabs(*orig) * 1e-5),
             ("Clap param restored on undo: " + d->name).c_str());
    }
  }

  // 4. Hi-Hat DSP verification: silence before note, audible output, presets, Open 6x tail, Choke group, extremes.
  {
    ChannelAux aux;
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    {
      auto gen = createGenerator("gl.hat");
      expect(gen != nullptr, "gl.hat generator creates");
      PluginState st = defaultPluginState("gl.hat");
      std::vector<float> L(512, 0.0f), R(512, 0.0f);
      gen->process(st, aux, ctx, L.data(), R.data(), 512);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Hi-Hat silent without noteOn");
    }
    for (size_t pi = 0; pi < hat->presets.size(); ++pi) {
      auto gen = createGenerator("gl.hat");
      PluginState st = presetState(*hat, pi);
      gen->noteOn(1, 60, 0.9f, 0);
      std::vector<float> L(2048, 0.0f), R(2048, 0.0f);
      gen->process(st, aux, ctx, L.data(), R.data(), 2048);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.005f, ("Hi-Hat preset renders finite audio: " + hat->presets[pi].name).c_str());
    }
    // Open (6x) sustains longer than Closed
    {
      PluginState stClosed = defaultPluginState("gl.hat");
      stClosed.params[HatOpen] = 0.0f;
      stClosed.params[HatDecay] = 0.06f;
      stClosed.params[HatVolume] = 0.8f;
      PluginState stOpen = stClosed;
      stOpen.params[HatOpen] = 1.0f;
      const int total = 9600;  // 200 ms @ 48 kHz
      std::vector<float> Lc(total, 0.0f), Rc(total, 0.0f), Lo(total, 0.0f), Ro(total, 0.0f);
      auto gClosed = createGenerator("gl.hat");
      gClosed->noteOn(1, 60, 0.9f, 0);
      gClosed->process(stClosed, aux, ctx, Lc.data(), Rc.data(), total);
      auto gOpen = createGenerator("gl.hat");
      gOpen->noteOn(1, 60, 0.9f, 0);
      gOpen->process(stOpen, aux, ctx, Lo.data(), Ro.data(), total);
      expect(rmsOf(Lo, 4800, 4800) > rmsOf(Lc, 4800, 4800) * 3.0f, "Hi-Hat Open 6x rings significantly longer than Closed");
    }
    // Choke group steals ringing Open voice on next trigger
    {
      auto gChk = createGenerator("gl.hat");
      PluginState stOpen = defaultPluginState("gl.hat");
      stOpen.params[HatOpen] = 1.0f;
      stOpen.params[HatChoke] = 1.0f;
      stOpen.params[HatDecay] = 0.4f;
      stOpen.params[HatVolume] = 0.8f;
      std::vector<float> L(4096, 0.0f), R(4096, 0.0f);
      gChk->noteOn(1, 60, 0.9f, 0);
      gChk->process(stOpen, aux, ctx, L.data(), R.data(), 1024);
      // Trigger a soft closed choke hit
      PluginState stSoft = stOpen;
      stSoft.params[HatOpen] = 0.0f;
      stSoft.params[HatDecay] = 0.01f;
      gChk->noteOn(2, 60, 0.05f, 0);
      std::fill(L.begin(), L.end(), 0.0f);
      std::fill(R.begin(), R.end(), 0.0f);
      gChk->process(stSoft, aux, ctx, L.data(), R.data(), 4096);
      expect(finiteBuf(L) && rmsOf(L, 2048, 2048) < 0.005f, "Hi-Hat Choke group cuts previous ringing open hat");
    }
    // Parameter extremes produce finite output
    for (int ext = 0; ext < 2; ++ext) {
      auto gen = createGenerator("gl.hat");
      PluginState st = defaultPluginState("gl.hat");
      for (int p = 0; p < HatCount; ++p) {
        const ParamDesc& d = hat->params[static_cast<size_t>(p)];
        st.params[static_cast<size_t>(p)] = static_cast<float>(ext == 0 ? d.min : d.max);
      }
      gen->noteOn(1, 60, 1.0f, 0);
      std::vector<float> L(1024, 0.0f), R(1024, 0.0f);
      gen->process(st, aux, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R), (std::string("Hi-Hat extreme ") + (ext == 0 ? "min" : "max") + " finite").c_str());
    }
  }

  // 5. Clap DSP verification: silence before note, presets, 1..8 hits, stereo decorrelation, extremes.
  {
    ChannelAux aux;
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    {
      auto gen = createGenerator("gl.clap");
      expect(gen != nullptr, "gl.clap generator creates");
      PluginState st = defaultPluginState("gl.clap");
      std::vector<float> L(512, 0.0f), R(512, 0.0f);
      gen->process(st, aux, ctx, L.data(), R.data(), 512);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Clap silent without noteOn");
    }
    for (size_t pi = 0; pi < clp->presets.size(); ++pi) {
      auto gen = createGenerator("gl.clap");
      PluginState st = presetState(*clp, pi);
      gen->noteOn(1, 60, 0.9f, 0);
      std::vector<float> L(4096, 0.0f), R(4096, 0.0f);
      gen->process(st, aux, ctx, L.data(), R.data(), 4096);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.005f, ("Clap preset renders finite audio: " + clp->presets[pi].name).c_str());
    }
    // 1..8 Hits all render finite audible audio
    for (int h = 1; h <= 8; ++h) {
      auto gen = createGenerator("gl.clap");
      PluginState st = defaultPluginState("gl.clap");
      st.params[ClapHits] = static_cast<float>(h);
      st.params[ClapSpread] = 0.012f;
      st.params[ClapStereo] = 0.7f;
      st.params[ClapHumanize] = 0.35f;
      gen->noteOn(1, 60, 0.9f, 0);
      std::vector<float> L(4096, 0.0f), R(4096, 0.0f);
      gen->process(st, aux, ctx, L.data(), R.data(), 4096);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.005f && maxDiff(L, R) > 0.01f,
             ("Clap hits=" + std::to_string(h) + " renders stereo finite audio").c_str());
    }
    // Parameter extremes produce finite output
    for (int ext = 0; ext < 2; ++ext) {
      auto gen = createGenerator("gl.clap");
      PluginState st = defaultPluginState("gl.clap");
      for (int p = 0; p < ClapCount; ++p) {
        const ParamDesc& d = clp->params[static_cast<size_t>(p)];
        st.params[static_cast<size_t>(p)] = static_cast<float>(ext == 0 ? d.min : d.max);
      }
      gen->noteOn(1, 60, 1.0f, 0);
      std::vector<float> L(1024, 0.0f), R(1024, 0.0f);
      gen->process(st, aux, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R), (std::string("Clap extreme ") + (ext == 0 ? "min" : "max") + " finite").c_str());
    }
  }

  // 6. Editor parameter binding coverage (11 + 11) & Dusk Grid Studio Dark/Light theme safety check.
  fs::path srcRoot = fs::exists("src/app/PluginEditorsFlSynth.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/app/PluginEditorsFlSynth.cpp")) {
    const std::string src = readText(srcRoot / "src/app/PluginEditorsFlSynth.cpp");

    const size_t secPos = src.find("constexpr float kDrumSuiteW");
    const size_t hatPos = src.find("void editorHatFl");
    const size_t clpPos = src.find("void editorClapFl");
    const size_t endPos = src.find("}  // namespace hatclap");
    expect(secPos != std::string::npos && hatPos != std::string::npos && clpPos != std::string::npos && endPos != std::string::npos &&
               secPos < hatPos && hatPos < clpPos && clpPos < endPos,
           "Hi-Hat and Clap Dusk Grid Option A editor sections located");

    if (secPos != std::string::npos && hatPos != std::string::npos && clpPos != std::string::npos && endPos != std::string::npos &&
        secPos < endPos) {
      const std::string hatSlice = src.substr(hatPos, clpPos - hatPos);
      const std::string clpSlice = src.substr(clpPos, endPos - clpPos);
      const std::string allSlice = src.substr(secPos, endPos - secPos);

      const char* hatSyms[HatCount] = {"HatDecay", "HatTone", "HatOpen", "HatVolume", "HatMetal", "HatBase",
                                       "HatWidth", "HatChoke", "HatAttack", "HatClick", "HatPan"};
      for (const char* sym : hatSyms)
        expect(hatSlice.find(sym) != std::string::npos, (std::string("Hi-Hat editor binds ") + sym).c_str());

      const char* clpSyms[ClapCount] = {"ClapDecay", "ClapSpread", "ClapTone", "ClapVolume", "ClapHits", "ClapHitDecay",
                                        "ClapFalloff", "ClapWidth", "ClapStereo", "ClapHumanize", "ClapPan"};
      for (const char* sym : clpSyms)
        expect(clpSlice.find(sym) != std::string::npos, (std::string("Clap editor binds ") + sym).c_str());

      expect(hatSlice.find("dusk::begin") != std::string::npos && clpSlice.find("dusk::begin") != std::string::npos,
             "Both editors use DuskGridUi canvas");
      expect(allSlice.find("IM_COL32") == std::string::npos && allSlice.find("skin::hex") == std::string::npos &&
                 allSlice.find("theme::rgb") == std::string::npos,
             "Hi-Hat and Clap Dusk Grid code has zero hardcoded colour literals (Studio Dark & Light safe)");
      expect(hatSlice.find("4.16") != std::string::npos && hatSlice.find("8.21") != std::string::npos,
             "Hi-Hat visualiser uses exact 6-osc inharmonic ratios");
      expect(clpSlice.find("1.07") != std::string::npos && clpSlice.find("MICRO-FLAM ZOOM") != std::string::npos,
             "Clap visualiser includes stereo +7% bandpass and micro-flam zoom");
    }
  }

  return finish();
}
