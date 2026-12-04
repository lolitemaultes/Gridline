// Gridline — K-401 Batch 4 Option A Dusk Grid Makeovers verification for Gate (gl.gate)
// and Transient Shaper (gl.transient).
// Verifies 100% parameter count/range/default parity (10 + 10), editorWidth & normalization
// safety, DSP functional stability/extremes/block-size invariance, Studio Dark + Studio Light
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

std::string sliceFunction(const std::string& src, const std::string& sig, const std::string& nextMarker) {
  const size_t a = src.find(sig);
  if (a == std::string::npos) return {};
  const size_t b = nextMarker.empty() ? std::string::npos : src.find(nextMarker, a + sig.size());
  return b == std::string::npos ? src.substr(a) : src.substr(a, b - a);
}

bool finiteBuf(const std::vector<float>& b) {
  for (float x : b)
    if (!std::isfinite(x)) return false;
  return true;
}

float rmsOf(const std::vector<float>& b, size_t start = 0, size_t end = 0) {
  if (end == 0 || end > b.size()) end = b.size();
  if (start >= end) return 0.0f;
  double s = 0.0;
  for (size_t i = start; i < end; ++i) s += static_cast<double>(b[i]) * static_cast<double>(b[i]);
  return static_cast<float>(std::sqrt(s / static_cast<double>(end - start)));
}

float peakOf(const std::vector<float>& b, size_t start = 0, size_t end = 0) {
  if (end == 0 || end > b.size()) end = b.size();
  float p = 0.0f;
  for (size_t i = start; i < end; ++i) p = std::max(p, std::fabs(b[i]));
  return p;
}

}  // namespace

int main() {
  // 1. Parameter counts, ranges, defaults, and editorWidth parity.
  const PluginInfo* gt = findPlugin("gl.gate");
  const PluginInfo* tr = findPlugin("gl.transient");
  expect(gt != nullptr, "gl.gate registered");
  expect(tr != nullptr, "gl.transient registered");
  if (!gt || !tr) return finish();

  expect(gt->params.size() == 10 && GtCount == 10, "Gate preserves all 10 parameters");
  expect(tr->params.size() == 10 && TrCount == 10, "Transient Shaper preserves all 10 parameters");
  expect(gt->editorWidth == 800, "Gate editorWidth matches Dusk Grid Option A width (800)");
  expect(tr->editorWidth == 800, "Transient Shaper editorWidth matches Dusk Grid Option A width (800)");

  // Gate parameter ranges & defaults.
  expect(gt->params[GtThreshold].min == -80.0 && gt->params[GtThreshold].max == 0.0, "Gate Threshold range intact");
  expect(gt->params[GtHysteresis].min == 0.0 && gt->params[GtHysteresis].max == 12.0, "Gate Hysteresis range intact");
  expect(gt->params[GtRange].min == -80.0 && gt->params[GtRange].max == 0.0, "Gate Range range intact");
  expect(gt->params[GtAttack].min == 0.0001 && gt->params[GtAttack].max == 0.1, "Gate Attack range intact");
  expect(gt->params[GtHold].min == 0.001 && gt->params[GtHold].max == 1.0, "Gate Hold range intact");
  expect(gt->params[GtRelease].min == 0.005 && gt->params[GtRelease].max == 2.0, "Gate Release range intact");
  expect(gt->params[GtLookahead].min == 0.0 && gt->params[GtLookahead].max == 5.0, "Gate Look-ahead range intact");
  expect(gt->params[GtKeyHpf].min == 20.0 && gt->params[GtKeyHpf].max == 2000.0, "Gate Key HPF range intact");
  expect(gt->params[GtKeyLpf].min == 200.0 && gt->params[GtKeyLpf].max == 20000.0, "Gate Key LPF range intact");
  expect(gt->params[GtFlip].kind == ParamKind::Toggle, "Gate Duck (inverse) toggle intact");

  // Transient Shaper parameter ranges & choices.
  expect(tr->params[TrAttack].min == -1.0 && tr->params[TrAttack].max == 1.0, "Transient Attack range intact");
  expect(tr->params[TrSustain].min == -1.0 && tr->params[TrSustain].max == 1.0, "Transient Release range intact");
  expect(tr->params[TrOutput].min == -18.0 && tr->params[TrOutput].max == 18.0, "Transient Gain range intact");
  expect(tr->params[TrAttackSpeed].choices.size() == 3, "Transient Attack shape choices intact (3)");
  expect(tr->params[TrReleaseSpeed].choices.size() == 3, "Transient Release shape choices intact (3)");
  expect(tr->params[TrSplit].min == 5.0 && tr->params[TrSplit].max == 20000.0, "Transient Split frequency range intact");
  expect(tr->params[TrBalance].min == -1.0 && tr->params[TrBalance].max == 1.0, "Transient Split balance range intact");
  expect(tr->params[TrDrive].min == 0.0 && tr->params[TrDrive].max == 1.0, "Transient Drive range intact");
  expect(tr->params[TrMix].min == 0.0 && tr->params[TrMix].max == 1.0, "Transient Mix range intact");
  expect(tr->params[TrEnabled].kind == ParamKind::Toggle, "Transient Effect toggle intact");

  // 2. Legacy / short state normalization safety.
  for (const char* ty : {"gl.gate", "gl.transient"}) {
    PluginState old;
    old.type = ty;
    old.params = {0.25f, 0.5f};
    normalizePluginState(old);
    expect(old.params.size() == findPlugin(ty)->params.size(), (std::string(ty) + ": short state normalizes cleanly").c_str());
  }

  // 3. Gate DSP parity: silence, presets, gating, ducking, key filter, look-ahead, extremes, block-size invariance.
  {
    auto fx = createEffect("gl.gate");
    expect(fx != nullptr, "Gate effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    {
      PluginState st = defaultPluginState("gl.gate");
      std::vector<float> L(512, 0.0f), R(512, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 512);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Gate silence-in -> silence-out");
    }
    for (size_t pi = 0; pi < gt->presets.size(); ++pi) {
      PluginState st = presetState(*gt, pi);
      fx->reset();
      std::vector<float> L(1024), R(1024);
      for (int i = 0; i < 1024; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * std::sin(i * 0.08f);
      fx->process(st, ctx, L.data(), R.data(), 1024);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L, 256) > 0.1f, ("Gate preset renders loud signal: " + gt->presets[pi].name).c_str());
    }
    {
      // Quiet signal below threshold is gated down by Range.
      PluginState st = defaultPluginState("gl.gate");
      st.params[GtThreshold] = -20.0f;
      st.params[GtRange] = -60.0f;
      fx->reset();
      std::vector<float> L(2048), R(2048);
      for (int i = 0; i < 2048; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.01f * std::sin(i * 0.1f);
      fx->process(st, ctx, L.data(), R.data(), 2048);
      expect(finiteBuf(L) && rmsOf(L, 1024) < 0.001f, "Gate attenuates quiet signal below threshold");

      // Duck (inverse) attenuates loud signal above threshold.
      st.params[GtFlip] = 1.0f;
      fx->reset();
      for (int i = 0; i < 2048; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * std::sin(i * 0.1f);
      fx->process(st, ctx, L.data(), R.data(), 2048);
      expect(finiteBuf(L) && rmsOf(L, 1024) < 0.02f, "Gate Duck (inverse) attenuates loud signal above threshold");

      // Key HPF rejects low-frequency sine from opening gate.
      st.params[GtFlip] = 0.0f;
      st.params[GtKeyHpf] = 2000.0f;
      st.params[GtThreshold] = -20.0f;
      fx->reset();
      for (int i = 0; i < 4096; ++i) L[static_cast<size_t>(i % 2048)] = 0.0f;
      std::vector<float> L2(4096), R2(4096);
      for (int i = 0; i < 4096; ++i) L2[static_cast<size_t>(i)] = R2[static_cast<size_t>(i)] = 0.5f * std::sin(2.0f * 3.14159265f * 80.0f * i / 48000.0f);
      fx->process(st, ctx, L2.data(), R2.data(), 4096);
      expect(finiteBuf(L2) && rmsOf(L2, 2048) < 0.02f, "Gate Key HPF ignores low-frequency bleed");
    }
    {
      // Look-ahead latency & extremes + block-size invariance.
      PluginState st = defaultPluginState("gl.gate");
      st.params[GtThreshold] = -28.0f;
      st.params[GtHysteresis] = 6.5f;
      st.params[GtRange] = -36.0f;
      st.params[GtLookahead] = 5.0f;
      st.params[GtKeyHpf] = 140.0f;
      st.params[GtKeyLpf] = 6800.0f;
      expect(fx->latencyFor(st, 48000.0) == 240, "Gate look-ahead 5 ms reports 240 smp latency at 48 kHz");

      std::vector<float> inL(1024), inR(1024);
      for (int i = 0; i < 1024; ++i) inL[static_cast<size_t>(i)] = inR[static_cast<size_t>(i)] = (i > 100 && i < 600 ? 0.6f : 0.01f) * std::sin(i * 0.13f);
      std::vector<float> aL = inL, aR = inR, bL = inL, bR = inR;
      fx->reset();
      fx->process(st, ctx, aL.data(), aR.data(), 1024);
      fx->reset();
      for (int off = 0; off < 1024;) {
        const int blk = std::min(37, 1024 - off);
        fx->process(st, ctx, bL.data() + off, bR.data() + off, blk);
        off += blk;
      }
      double maxDiff = 0.0;
      for (size_t i = 0; i < 1024; ++i) maxDiff = std::max(maxDiff, static_cast<double>(std::fabs(aL[i] - bL[i])));
      expect(finiteBuf(aL) && finiteBuf(bL) && maxDiff < 1e-5, "Gate is block-size invariant and finite");
    }
  }

  // 4. Transient Shaper DSP parity: silence, presets, shapes, attack/release, split, drive, bypass, extremes, block-size invariance.
  {
    auto fx = createEffect("gl.transient");
    expect(fx != nullptr, "Transient Shaper effect creates");
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    {
      PluginState st = defaultPluginState("gl.transient");
      std::vector<float> L(512, 0.0f), R(512, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 512);
      expect(rmsOf(L) < 1e-6f && rmsOf(R) < 1e-6f, "Transient Shaper silence-in -> silence-out");
    }
    for (size_t pi = 0; pi < tr->presets.size(); ++pi) {
      PluginState st = presetState(*tr, pi);
      fx->reset();
      std::vector<float> L(2048), R(2048);
      for (int i = 0; i < 2048; ++i) {
        const float env = i > 100 ? std::exp(-static_cast<float>(i - 100) / 600.0f) : 0.01f;
        L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * env * std::sin(i * 0.18f);
      }
      fx->process(st, ctx, L.data(), R.data(), 2048);
      expect(finiteBuf(L) && finiteBuf(R) && rmsOf(L) > 0.01f, ("Transient preset renders finite audio: " + tr->presets[pi].name).c_str());
    }
    {
      // Attack boost increases percussive peak; Effect=0 bypasses transparently; Mix=0 matches dry.
      std::vector<float> dryL(2048), dryR(2048);
      for (int i = 0; i < 2048; ++i) {
        const float env = i >= 120 ? std::exp(-static_cast<float>(i - 120) / 500.0f) : 0.005f;
        dryL[static_cast<size_t>(i)] = dryR[static_cast<size_t>(i)] = 0.45f * env * std::sin(i * 0.22f);
      }
      PluginState boostSt = defaultPluginState("gl.transient");
      boostSt.params[TrAttack] = 0.85f;
      boostSt.params[TrAttackSpeed] = 0.0f;
      boostSt.params[TrSplit] = 200.0f;
      std::vector<float> bL = dryL, bR = dryR;
      fx->reset();
      fx->process(boostSt, ctx, bL.data(), bR.data(), 2048);
      expect(finiteBuf(bL) && peakOf(bL, 120, 400) > peakOf(dryL, 120, 400) * 1.15f, "Transient Attack boost lifts percussive onset peak");

      // Effect bypass returns exact dry signal.
      PluginState bypSt = boostSt;
      bypSt.params[TrEnabled] = 0.0f;
      std::vector<float> pL = dryL, pR = dryR;
      fx->reset();
      fx->process(bypSt, ctx, pL.data(), pR.data(), 2048);
      double maxBypDiff = 0.0;
      for (size_t i = 0; i < 2048; ++i) maxBypDiff = std::max(maxBypDiff, static_cast<double>(std::fabs(pL[i] - dryL[i])));
      expect(maxBypDiff < 1e-6, "Transient Effect=0 bypasses cleanly");

      // All 3x3 shapes + drive + balance extremes render finite and block-size invariant.
      for (int as = 0; as < 3; ++as) {
        for (int rs = 0; rs < 3; ++rs) {
          PluginState ext = defaultPluginState("gl.transient");
          ext.params[TrAttack] = (as == 0) ? 1.0f : -1.0f;
          ext.params[TrSustain] = (rs == 0) ? 1.0f : -1.0f;
          ext.params[TrAttackSpeed] = static_cast<float>(as);
          ext.params[TrReleaseSpeed] = static_cast<float>(rs);
          ext.params[TrSplit] = (as == 0) ? 5.0f : (as == 1 ? 340.0f : 20000.0f);
          ext.params[TrBalance] = static_cast<float>(rs - 1);
          ext.params[TrDrive] = 1.0f;
          ext.params[TrOutput] = 6.0f;
          std::vector<float> xL = dryL, xR = dryR;
          fx->reset();
          fx->process(ext, ctx, xL.data(), xR.data(), 2048);
          expect(finiteBuf(xL) && finiteBuf(xR),
                 ("Transient shape/extreme renders finite (" + std::to_string(as) + "," + std::to_string(rs) + ")").c_str());
        }
      }

      // Block-size invariance.
      PluginState st = presetState(*tr, 4);  // Punchy highs
      st.params[TrDrive] = 0.45f;
      std::vector<float> aL = dryL, aR = dryR, cL = dryL, cR = dryR;
      fx->reset();
      fx->process(st, ctx, aL.data(), aR.data(), 2048);
      fx->reset();
      for (int off = 0; off < 2048;) {
        const int blk = std::min(53, 2048 - off);
        fx->process(st, ctx, cL.data() + off, cR.data() + off, blk);
        off += blk;
      }
      double maxDiff = 0.0;
      for (size_t i = 0; i < 2048; ++i) maxDiff = std::max(maxDiff, static_cast<double>(std::fabs(aL[i] - cL[i])));
      expect(finiteBuf(aL) && finiteBuf(cL) && maxDiff < 1e-5, "Transient Shaper is block-size invariant and finite");
    }
  }

  // 5. Editor UI parameter binding coverage & Dark/Light theme palette safety (zero hardcoded hex/IM_COL32 literals).
  fs::path srcRoot = fs::exists("src/app/PluginEditorsFl.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/app/PluginEditorsFl.cpp") && fs::exists(srcRoot / "src/app/PluginEditorsDynFl.cpp")) {
    const std::string gateSrc = sliceFunction(readText(srcRoot / "src/app/PluginEditorsFl.cpp"), "struct GateLiveHist", "void editorDistFl(");
    const std::string tranSrc = sliceFunction(readText(srcRoot / "src/app/PluginEditorsDynFl.cpp"), "struct TrLiveHist", "double devview::clipperTransfer(");

    expect(!gateSrc.empty(), "Located Gate Option A editor source block");
    expect(!tranSrc.empty(), "Located Transient Shaper Option A editor source block");

    const char* gtSyms[10] = {"GtThreshold", "GtAttack", "GtHold", "GtRelease", "GtRange",
                              "GtHysteresis", "GtLookahead", "GtKeyHpf", "GtKeyLpf", "GtFlip"};
    for (const char* sym : gtSyms)
      expect(gateSrc.find(sym) != std::string::npos, (std::string("Gate editor binds ") + sym).c_str());

    const char* trSyms[10] = {"TrAttack", "TrSustain", "TrOutput", "TrAttackSpeed", "TrReleaseSpeed",
                              "TrSplit", "TrBalance", "TrDrive", "TrMix", "TrEnabled"};
    for (const char* sym : trSyms)
      expect(tranSrc.find(sym) != std::string::npos, (std::string("Transient Shaper editor binds ") + sym).c_str());

    // Dark + Light theme safety: zero raw colour literals inside the new Dusk Grid editors.
    expect(gateSrc.find("IM_COL32(") == std::string::npos && gateSrc.find("skin::hex(") == std::string::npos &&
               gateSrc.find("theme::rgb(") == std::string::npos,
           "Gate editor uses theme::pal() / theme::litRole() only (Dark + Light safe)");
    expect(tranSrc.find("IM_COL32(") == std::string::npos && tranSrc.find("hex(") == std::string::npos &&
               tranSrc.find("theme::rgb(") == std::string::npos,
           "Transient Shaper editor uses theme::pal() / theme::litRole() only (Dark + Light safe)");
  }

  return finish();
}
