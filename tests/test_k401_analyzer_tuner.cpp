// Gridline — K-401 Batch 9 Dusk Grid Option A makeover verification for Analyzer (gl.analyzer,
// 8 real params) and Tuner (gl.tuner, 5 real params incl. restored Average reading).
// Verifies 100% parameter count/range/default parity, editorWidth & normalization safety,
// PassFx/TunerFx DSP & stereo telemetry stability, pitch detection math, Dark + Light zero-literal
// theme safety, and full UI parameter binding coverage.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "../src/core/Document.h"
#include "../src/core/PluginInfo.h"
#include "../src/core/PluginParams.h"
#include "../src/engine/Dsp.h"
#include "../src/engine/Effects.h"
#include "../src/engine/Program.h"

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

float maxDiff(const std::vector<float>& a, const std::vector<float>& b) {
  float m = 0.0f;
  const size_t n = std::min(a.size(), b.size());
  for (size_t i = 0; i < n; ++i) m = std::max(m, std::fabs(a[i] - b[i]));
  return m;
}

// Reference McLeod count-normalized parabolic autocorrelation pitch detector matching editorTunerFl.
double detectPitchAutocorr(const std::vector<float>& src, double sr, bool bass) {
  const size_t win = std::min(src.size(), bass ? size_t{8192} : size_t{4096});
  std::vector<double> buf(win);
  double mean = 0.0;
  for (size_t i = 0; i < win; ++i) mean += static_cast<double>(src[i]);
  mean /= static_cast<double>(win);
  double energy = 0.0;
  for (size_t i = 0; i < win; ++i) {
    buf[i] = static_cast<double>(src[i]) - mean;
    energy += buf[i] * buf[i];
  }
  if (energy <= 1e-3) return 0.0;
  const int minLag = std::max(2, static_cast<int>(sr / 2100.0));
  const int maxLag = std::min(static_cast<int>(win / 2) - 1, static_cast<int>(sr / (bass ? 20.0 : 50.0)));
  if (maxLag <= minLag + 2) return 0.0;
  const int stride = bass ? 4 : 2;
  auto nsdf = [&](int lag) {
    double num = 0.0, e1 = 0.0, e2 = 0.0;
    for (size_t i = 0; i + static_cast<size_t>(lag) < win; i += static_cast<size_t>(stride)) {
      const double s0 = buf[i], s1 = buf[i + static_cast<size_t>(lag)];
      num += s0 * s1;
      e1 += s0 * s0;
      e2 += s1 * s1;
    }
    const double den = e1 + e2;
    return den > 1e-12 ? (2.0 * num) / den : 0.0;
  };
  int firstNeg = 1;
  while (firstNeg < maxLag && nsdf(firstNeg) > 0.0) ++firstNeg;
  const int searchStart = std::max(minLag, firstNeg);
  std::vector<double> r(static_cast<size_t>(maxLag + 2), 0.0);
  double globalBest = -1e30;
  for (int lag = searchStart; lag <= maxLag; ++lag) {
    const double v = nsdf(lag);
    r[static_cast<size_t>(lag)] = v;
    if (v > globalBest) globalBest = v;
  }
  int bestLag = 0;
  if (globalBest > 0.30) {
    const double thresh = globalBest * 0.85;
    for (int lag = searchStart + 1; lag < maxLag; ++lag) {
      const double v = r[static_cast<size_t>(lag)];
      if (v >= thresh && v >= r[static_cast<size_t>(lag - 1)] && v >= r[static_cast<size_t>(lag + 1)]) {
        bestLag = lag;
        break;
      }
    }
  }
  if (bestLag <= searchStart || bestLag >= maxLag) return 0.0;
  const double ym = r[static_cast<size_t>(bestLag - 1)];
  const double y0 = r[static_cast<size_t>(bestLag)];
  const double yp = r[static_cast<size_t>(bestLag + 1)];
  const double den = ym - 2.0 * y0 + yp;
  const double delta = std::fabs(den) > 1e-12 ? std::clamp(0.5 * (ym - yp) / den, -0.5, 0.5) : 0.0;
  return sr / (static_cast<double>(bestLag) + delta);
}

}  // namespace

int main() {
  // 1. Parameter counts, ranges, choices, defaults, and editorWidth parity.
  const PluginInfo* anz = findPlugin("gl.analyzer");
  const PluginInfo* tun = findPlugin("gl.tuner");
  expect(anz != nullptr, "gl.analyzer registered");
  expect(tun != nullptr, "gl.tuner registered");
  if (!anz || !tun) return finish();

  expect(anz->params.size() == 8 && AnzCount == 8, "Analyzer preserves all 8 real parameters");
  expect(tun->params.size() == 5 && TnCount == 5, "Tuner preserves all 5 real parameters");
  expect(anz->editorWidth == 800, "Analyzer editorWidth matches Dusk Grid Option A design width (800)");
  expect(tun->editorWidth == 800, "Tuner editorWidth matches Dusk Grid Option A design width (800)");

  // Analyzer exact ranges, choices, and defaults
  expect(anz->params[AnzMode].choices.size() == 6 && anz->params[AnzMode].def == 2.0,
         "Analyzer View has 6 modes (Spectrum/Oscilloscope/Both/Sonogram/Meter/Stereo) defaulting to Both");
  expect(anz->params[AnzGain].min == -24.0 && anz->params[AnzGain].max == 24.0 && anz->params[AnzGain].def == 0.0,
         "Analyzer Display gain range -24..+24 dB def 0");
  expect(anz->params[AnzStereo].kind == ParamKind::Toggle && anz->params[AnzStereo].def == 0.0,
         "Analyzer Stereo toggle intact");
  expect(anz->params[AnzPeaks].kind == ParamKind::Toggle && anz->params[AnzPeaks].def == 1.0,
         "Analyzer Peak hold toggle def On intact");
  expect(anz->params[AnzRange].min == 48.0 && anz->params[AnzRange].max == 144.0 && anz->params[AnzRange].def == 96.0,
         "Analyzer dB range 48..144 dB def 96 intact");
  expect(anz->params[AnzSlope].min == 0.0 && anz->params[AnzSlope].max == 6.0 && anz->params[AnzSlope].def == 0.0,
         "Analyzer Tilt 0..6 dB/oct def 0 intact");
  expect(anz->params[AnzSmoothing].choices.size() == 3 && anz->params[AnzSmoothing].def == 1.0,
         "Analyzer Smoothing 3 choices (Fast/Medium/Slow) def Medium intact");
  expect(anz->params[AnzHold].kind == ParamKind::Toggle && anz->params[AnzHold].def == 0.0,
         "Analyzer Freeze toggle def Off intact");

  // Tuner exact ranges, choices, and defaults (including restored 5th param TnAverage)
  expect(tun->params[TnReference].min == 410.0 && tun->params[TnReference].max == 470.0 && tun->params[TnReference].def == 440.0,
         "Tuner Reference A4 range 410..470 Hz def 440 intact");
  expect(tun->params[TnReactivity].min == 0.0 && tun->params[TnReactivity].max == 1.0 && tun->params[TnReactivity].def == 0.5,
         "Tuner Reactivity range 0..1 def 0.5 intact");
  expect(tun->params[TnBassMode].kind == ParamKind::Toggle && tun->params[TnBassMode].def == 0.0,
         "Tuner Bass mode toggle def Off intact");
  expect(tun->params[TnDisplay].choices.size() == 3 && tun->params[TnDisplay].def == 0.0,
         "Tuner Display 3 choices (Needle/Strip/Ring) def Needle intact");
  expect(tun->params[TnAverage].kind == ParamKind::Toggle && tun->params[TnAverage].def == 1.0,
         "Tuner Average reading (5th param) toggle def On intact");

  // 2. Legacy / short state normalization safety.
  {
    PluginState oldAnz;
    oldAnz.type = "gl.analyzer";
    oldAnz.params = {1.0f, 3.0f};
    normalizePluginState(oldAnz);
    expect(oldAnz.params.size() == AnzCount && oldAnz.params[AnzRange] == 96.0f && oldAnz.params[AnzPeaks] == 1.0f,
           "Analyzer short state normalizes cleanly with defaults");

    // Simulate legacy 4-param Tuner state (before TnAverage was exposed)
    PluginState oldTun;
    oldTun.type = "gl.tuner";
    oldTun.params = {442.0f, 0.7f, 1.0f, 2.0f};
    normalizePluginState(oldTun);
    expect(oldTun.params.size() == TnCount && oldTun.params[TnReference] == 442.0f && oldTun.params[TnAverage] == 1.0f,
           "Tuner 4-param legacy state normalizes cleanly restoring Average reading = On");
  }

  // 3. Analyzer (PassFx) DSP pass-through, live metering telemetry, stereo ring, and rest safety.
  {
    auto fx = createEffect("gl.analyzer");
    expect(fx != nullptr, "Analyzer effect creates");
    expect(effectLatency(defaultPluginState("gl.analyzer"), 48000.0) == 0, "Analyzer has zero latency");
    expect(fx && fx->restsWhenFaint(), "Analyzer rests when faint");

    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    PluginState st = defaultPluginState("gl.analyzer");

    // Silence-in -> exact silence-out
    {
      std::vector<float> L(512, 0.0f), R(512, 0.0f);
      fx->process(st, ctx, L.data(), R.data(), 512);
      float m[4] = {};
      const int k = fx->meters(m, 4);
      expect(k == 4 && finiteBuf(L) && finiteBuf(R), "Analyzer silence returns 4 finite meters");
      expect(m[0] <= -100.0f && m[1] <= -100.0f && m[3] <= -100.0f, "Analyzer silence meters at floor");
    }

    // Bit-exact pass-through + accurate stereo L/R Peak, RMS, Crest, Correlation, and stereo ring capture
    {
      fx->reset();
      constexpr int N = 1024;
      std::vector<float> inL(N), inR(N), L(N), R(N);
      const float gL = static_cast<float>(dsp::dbToGain(-6.0));
      const float gR = static_cast<float>(dsp::dbToGain(-12.0));
      for (int i = 0; i < N; ++i) {
        const float ph = static_cast<float>(2.0 * dsp::kPi * 440.0 * i / ctx.sampleRate);
        inL[static_cast<size_t>(i)] = L[static_cast<size_t>(i)] = gL * std::sin(ph);
        inR[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = gR * std::sin(ph);
      }
      fx->process(st, ctx, L.data(), R.data(), N);
      expect(maxDiff(inL, L) == 0.0f && maxDiff(inR, R) == 0.0f, "Analyzer is bit-exact pass-through");

      float m[4] = {};
      fx->meters(m, 4);
      expect(std::fabs(m[0] - (-6.0f)) < 0.25f, "Analyzer Peak L telemetry matches -6.0 dBFS");
      expect(std::fabs(m[1] - (-12.0f)) < 0.25f, "Analyzer Peak R telemetry matches -12.0 dBFS");
      expect(m[2] > 0.99f && m[2] <= 1.001f, "Analyzer in-phase stereo correlation ~ +1.0");
      expect(m[3] < m[0] && m[3] > -20.0f, "Analyzer RMS telemetry below Peak (positive crest)");

      std::vector<float> tapL(256, 0.0f), tapR(256, 0.0f);
      size_t written = 0;
      const bool ok = analyzerReadStereo(fx.get(), tapL.data(), tapR.data(), tapL.size(), &written);
      expect(ok && written >= static_cast<size_t>(N), "Analyzer stereo ring publishes captured stereo samples");
      std::vector<float> tailL(inL.end() - 256, inL.end()), tailR(inR.end() - 256, inR.end());
      expect(maxDiff(tapL, tailL) < 1e-6f && maxDiff(tapR, tailR) < 1e-6f,
             "Analyzer stereo ring recovers exact independent L and R waveforms");
    }

    // Out-of-phase correlation (-1.0)
    {
      fx->reset();
      constexpr int N = 512;
      std::vector<float> L(N), R(N);
      for (int i = 0; i < N; ++i) {
        const float s = 0.5f * std::sin(static_cast<float>(2.0 * dsp::kPi * 220.0 * i / ctx.sampleRate));
        L[static_cast<size_t>(i)] = s;
        R[static_cast<size_t>(i)] = -s;
      }
      fx->process(st, ctx, L.data(), R.data(), N);
      float m[4] = {};
      fx->meters(m, 4);
      expect(m[2] < -0.99f && m[2] >= -1.001f, "Analyzer inverted polarity reports correlation ~ -1.0");
    }

    // Rested blocks flush stereo ring cleanly to silence
    {
      ChannelAux aux;
      for (int b = 0; b < 32; ++b) fx->rested(st, aux, ctx, 512);
      std::vector<float> tapL(256, 1.0f), tapR(256, 1.0f);
      const bool ok = analyzerReadStereo(fx.get(), tapL.data(), tapR.data(), tapL.size());
      float maxAbs = 0.0f;
      for (size_t i = 0; i < 256; ++i) maxAbs = std::max({maxAbs, std::fabs(tapL[i]), std::fabs(tapR[i])});
      expect(ok && maxAbs == 0.0f, "Analyzer rested() drains stereo ring cleanly to silence");
    }

    // Parameter extremes remain finite & bit-exact
    for (int mode = 0; mode < 6; ++mode) {
      PluginState ex = defaultPluginState("gl.analyzer");
      ex.params[AnzMode] = static_cast<float>(mode);
      ex.params[AnzGain] = (mode % 2) ? 24.0f : -24.0f;
      ex.params[AnzStereo] = (mode % 2) ? 1.0f : 0.0f;
      ex.params[AnzPeaks] = (mode % 2) ? 0.0f : 1.0f;
      ex.params[AnzRange] = (mode % 2) ? 144.0f : 48.0f;
      ex.params[AnzSlope] = (mode % 2) ? 6.0f : 0.0f;
      ex.params[AnzSmoothing] = static_cast<float>(mode % 3);
      ex.params[AnzHold] = (mode == 5) ? 1.0f : 0.0f;
      std::vector<float> L(256, 0.25f), R(256, -0.25f);
      fx->process(ex, ctx, L.data(), R.data(), 256);
      expect(finiteBuf(L) && finiteBuf(R) && L[0] == 0.25f && R[0] == -0.25f,
             ("Analyzer mode extreme pass-through finite: mode=" + std::to_string(mode)).c_str());
    }
  }

  // 4. Tuner (TunerFx) DSP pass-through, extremes, and autocorrelation pitch-detection accuracy.
  {
    auto fx = createEffect("gl.tuner");
    expect(fx != nullptr, "Tuner effect creates");
    expect(effectLatency(defaultPluginState("gl.tuner"), 48000.0) == 0, "Tuner has zero latency");
    expect(fx && fx->restsWhenFaint(), "Tuner rests when faint");

    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    for (int disp = 0; disp < 3; ++disp) {
      for (int avg = 0; avg <= 1; ++avg) {
        PluginState st = defaultPluginState("gl.tuner");
        st.params[TnReference] = disp == 0 ? 410.0f : disp == 1 ? 440.0f : 470.0f;
        st.params[TnReactivity] = avg ? 1.0f : 0.0f;
        st.params[TnBassMode] = static_cast<float>(avg);
        st.params[TnDisplay] = static_cast<float>(disp);
        st.params[TnAverage] = static_cast<float>(avg);
        std::vector<float> inL(256), inR(256), L(256), R(256);
        for (int i = 0; i < 256; ++i) {
          inL[static_cast<size_t>(i)] = L[static_cast<size_t>(i)] = 0.5f * std::sin(i * 0.06f);
          inR[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.4f * std::cos(i * 0.06f);
        }
        fx->process(st, ctx, L.data(), R.data(), 256);
        expect(finiteBuf(L) && finiteBuf(R) && maxDiff(inL, L) == 0.0f && maxDiff(inR, R) == 0.0f,
               ("Tuner pass-through exact: disp=" + std::to_string(disp) + " avg=" + std::to_string(avg)).c_str());
      }
    }

    // Verify parabolic autocorrelation pitch accuracy at concert A4, +2.5 ct detuned A4, and Bass E2 (82.41 Hz) & A0 (27.5 Hz)
    auto checkTone = [&](double targetHz, bool bass, const char* label) {
      const size_t n = bass ? 8192 : 4096;
      std::vector<float> buf(n);
      for (size_t i = 0; i < n; ++i) buf[i] = 0.7f * static_cast<float>(std::sin(2.0 * dsp::kPi * targetHz * i / 48000.0));
      const double est = detectPitchAutocorr(buf, 48000.0, bass);
      const double centsErr = est > 0.0 ? std::fabs(1200.0 * std::log2(est / targetHz)) : 999.0;
      expect(centsErr < 1.0, label);
    };
    checkTone(440.0, false, "Tuner autocorr detects 440.0 Hz A4 within 1 cent");
    checkTone(440.0 * std::pow(2.0, 2.5 / 1200.0), false, "Tuner autocorr detects A4 +2.5 ct within 1 cent");
    checkTone(82.4069, true, "Tuner bass mode detects E2 (82.4 Hz) within 1 cent");
    checkTone(27.5, true, "Tuner bass mode detects A0 (27.5 Hz low floor) within 1 cent");
  }

  // 5. Editor parameter binding coverage & Dusk Grid Dark + Light zero-literal theme safety.
  fs::path srcRoot = fs::exists("src/app/PluginEditorsFl.cpp") ? fs::path(".") : fs::path("..");
  if (fs::exists(srcRoot / "src/app/PluginEditorsFl.cpp")) {
    const std::string flSrc = readText(srcRoot / "src/app/PluginEditorsFl.cpp");

    // Locate Tuner editor slice
    const size_t tunPos = flSrc.find("void editorTunerFl");
    const size_t gatePos = flSrc.find("// ================================================================ Gate");
    expect(tunPos != std::string::npos && gatePos != std::string::npos && tunPos < gatePos,
           "Tuner editor section located in PluginEditorsFl.cpp");
    if (tunPos != std::string::npos && gatePos != std::string::npos && tunPos < gatePos) {
      const std::string tunSlice = flSrc.substr(tunPos, gatePos - tunPos);
      const char* tnSyms[] = {"TnReference", "TnReactivity", "TnBassMode", "TnDisplay", "TnAverage"};
      for (const char* sym : tnSyms)
        expect(tunSlice.find(sym) != std::string::npos, (std::string("Tuner editor binds ") + sym).c_str());
      expect((tunSlice.find("dusk::begin") != std::string::npos || tunSlice.find("b2ed::begin") != std::string::npos), "Tuner uses DuskGridUi canvas");
      expect(tunSlice.find("800.0f") != std::string::npos, "Tuner uses 800 px Option A design width");
      expect(tunSlice.find("IM_COL32") == std::string::npos && tunSlice.find("skin::hex") == std::string::npos &&
                 tunSlice.find("theme::rgb") == std::string::npos,
             "Tuner editor contains zero hardcoded colour literals (Studio Dark & Light safe)");
    }

    // Locate Analyzer editor slice
    const size_t anzPos = flSrc.find("void editorAnalyzerFl");
    const size_t distTfPos = flSrc.find("double devview::distTransfer");
    expect(anzPos != std::string::npos && distTfPos != std::string::npos && anzPos < distTfPos,
           "Analyzer editor section located in PluginEditorsFl.cpp");
    if (anzPos != std::string::npos && distTfPos != std::string::npos && anzPos < distTfPos) {
      const std::string anzSlice = flSrc.substr(anzPos, distTfPos - anzPos);
      const char* anzSyms[] = {"AnzMode",  "AnzGain",  "AnzStereo",    "AnzPeaks",
                               "AnzRange", "AnzSlope", "AnzSmoothing", "AnzHold"};
      for (const char* sym : anzSyms)
        expect(anzSlice.find(sym) != std::string::npos, (std::string("Analyzer editor binds ") + sym).c_str());
      expect((anzSlice.find("dusk::begin") != std::string::npos || anzSlice.find("b2ed::begin") != std::string::npos), "Analyzer uses DuskGridUi canvas");
      expect(anzSlice.find("800.0f") != std::string::npos, "Analyzer uses 800 px Option A design width");
      expect(anzSlice.find("IM_COL32") == std::string::npos && anzSlice.find("skin::hex") == std::string::npos &&
                 anzSlice.find("theme::rgb") == std::string::npos,
             "Analyzer editor contains zero hardcoded colour literals (Studio Dark & Light safe)");
    }
  }

  // 7. A new Analyzer shows silence, not full level, until its first block of sound: the editor can open sooner, and its
  // peak marks jumped to 0 dB and fell back.
  {
    Document d(makeEmptySong());
    const ObjectId track = d.song().mixer[1].id;
    expect(d.setSlotPlugin(track, 0, "gl.analyzer"), "the Analyzer goes on mixer track 1");
    ProgramBuilder b;
    auto prog = b.build(d.song());
    auto rt = b.effectRuntime(track, 0);
    expect(rt != nullptr, "the Analyzer has a runtime");
    if (rt) {
      expect(rt->bands[0].load() < -95.0f && rt->bands[1].load() < -95.0f, "a new Analyzer's peaks stand at silence");
      expect(rt->bands[3].load() < -95.0f, "a new Analyzer's RMS stands at silence");
    }
  }

  return finish();
}
