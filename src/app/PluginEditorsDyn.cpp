// Gridline — dynamics editor dispatch: the FL-form / Dusk Grid editors in
// PluginEditorsDynFl.cpp, plus the K-401 Batch 7 Option A Dusk Grid Maximizer
// editor (Ceiling History, 3-Band Crossover & Dual-Release Lab, 40 real params).
#include "app/PluginUI.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include "../engine/Dsp.h"
#include "DuskGridUi.h"
#include "HeaderPartsTable.h"
#include "PluginEditorsB2.h"
#include "PluginEditorsCommon.h"
#include "PluginEditorsDynFl.h"
#include "../core/ClampSafe.h"
#include "../core/KeyCaps.h"

namespace gl {

using namespace pp;

const char* const* names3();

namespace {

using namespace ed;

// 2nd-order Butterworth / Linkwitz-Riley magnitude response matching MaximizerFx (Effects3.cpp).
double bqMag(bool isHp, double f, double fc, double q) {
  const double r = f / std::max(1.0, fc);
  const double num = isHp ? r * r : 1.0;
  const double d1 = 1.0 - r * r;
  const double d2 = r / std::max(0.05, q);
  return num / std::sqrt(d1 * d1 + d2 * d2);
}

void lrBandMagnitudes(double f, double f1, double f2, bool lr4, double (&out)[3]) {
  const double q = lr4 ? 0.7071067811865475 : 0.5;
  const double lp1 = bqMag(false, f, f1, q), hp1 = bqMag(true, f, f1, q);
  const double lp2 = bqMag(false, f, f2, q), hp2 = bqMag(true, f, f2, q);
  out[0] = lr4 ? lp1 * lp1 : lp1;
  const double rest = lr4 ? hp1 * hp1 : hp1;
  out[1] = rest * (lr4 ? lp2 * lp2 : lp2);
  out[2] = rest * (lr4 ? hp2 * hp2 : hp2);
}

// Compact vertical peak/GR bar with custom coral rose GR styling (theme-derived).
void mxMeterBar(const dusk::Canvas& cv, float x, float y, float w, float h, float db, bool reduction, ImU32 roseCol, float rangeDb = 24.0f) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, cv.d(2.0f));
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, cv.d(2.0f), 0, 1.0f);
  const float pad = cv.d(1.2f);
  const float ix0 = p0.x + pad, ix1 = p1.x - pad, iy0 = p0.y + pad, iy1 = p1.y - pad;
  const float ih = std::max(1.0f, iy1 - iy0);
  if (reduction) {
    const float frac = std::clamp(-db / rangeDb, 0.0f, 1.0f);
    if (frac > 0.004f) {
      const float fh = std::max(cv.d(2.0f), ih * frac);
      cv.dl->AddRectFilledMultiColor(ImVec2(ix0, iy0), ImVec2(ix1, iy0 + fh), cv.c.danger, cv.c.danger, roseCol, roseCol);
    }
  } else {
    const float frac = std::clamp((db + 24.0f) / 31.5f, 0.0f, 1.0f);
    if (frac > 0.004f) {
      const float fh = std::max(cv.d(2.0f), ih * frac);
      const float fy0 = iy1 - fh;
      const ImU32 topCol = db > 0.0f ? cv.c.danger : db > -6.0f ? cv.c.hot : cv.c.led;
      cv.dl->AddRectFilledMultiColor(ImVec2(ix0, fy0), ImVec2(ix1, iy1), topCol, topCol, cv.c.meterLow, cv.c.meterLow);
    }
  }
}

struct MxPreview {
  static constexpr int kN = 140;
  float inDb[kN] = {};
  float outDb[kN] = {};
  float grDb[kN] = {};
  float env2Db[kN] = {};
  float maxGr = 0.0f;
  float maxInDb = -24.0f;
  float maxOutDb = -24.0f;
};

// Deterministic DSP preview of MaximizerFx look-ahead peak limiter + dual release + tanh soft ceiling
// when transport is idle (reacts live to Drive, Ceiling, M.Attack, Release, Release 2, Rel Curve, Amount).
MxPreview computeMxPreview(double driveDb, double ceilDb, double mAtkS, double relS, double rel2S, int relCurve, double amount) {
  MxPreview r;
  constexpr double kDt = 0.012;  // 1.68 s total window
  const double ceilG = dsp::dbToGain(ceilDb);
  const double driveG = dsp::dbToGain(driveDb);
  const double attC = std::exp(-kDt / std::max(0.0001, mAtkS));
  const double relC = std::exp(-kDt / std::max(0.01, relS));
  const double relR = 60.0 * kDt / std::max(0.01, relS);
  const double rel2C = std::exp(-kDt / std::max(0.001, rel2S));
  struct Burst {
    double t, w, a;
  };
  static constexpr Burst kBursts[6] = {{0.10, 0.045, 0.68}, {0.26, 0.032, 0.50}, {0.42, 0.058, 0.84},
                                       {0.58, 0.036, 0.58}, {0.74, 0.052, 0.78}, {0.88, 0.040, 0.64}};
  double env = 0.0, env2 = 0.0;
  for (int i = 0; i < MxPreview::kN; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(MxPreview::kN - 1);
    double raw = 0.24 + 0.07 * std::sin(u * 29.0) + 0.04 * std::cos(u * 61.0);
    for (const Burst& b : kBursts) {
      if (u >= b.t) {
        const double d = u - b.t;
        raw += b.a * std::exp(-d / b.w) * (1.0 - std::exp(-d / 0.008));
      }
    }
    const double driven = raw * driveG;
    const double want = driven > ceilG ? dsp::gainToDb(ceilG / driven) : 0.0;
    if (want < env)
      env = want + (env - want) * attC;
    else
      env = dsp::curveStep(env, want, relC, relR, relCurve);
    double effEnv = env;
    if (rel2S > 0.0005) {
      env2 = want < env2 ? want : want + (env2 - want) * rel2C;
      effEnv = std::min(env, env2 * 0.5 + env * 0.5);
    } else {
      env2 = env;
    }
    const double limOut = driven * dsp::dbToGain(effEnv);
    const double softOut = ceilG * std::tanh(limOut / std::max(1e-6, ceilG));
    const double outLin = raw * (1.0 - amount) + softOut * amount;
    r.inDb[i] = static_cast<float>(dsp::gainToDb(driven));
    r.outDb[i] = static_cast<float>(dsp::gainToDb(outLin));
    r.grDb[i] = static_cast<float>(effEnv);
    r.env2Db[i] = static_cast<float>(env2);
    r.maxGr = std::min(r.maxGr, r.grDb[i]);
    r.maxInDb = std::max(r.maxInDb, r.inDb[i]);
    r.maxOutDb = std::max(r.maxOutDb, r.outDb[i]);
  }
  return r;
}

// ======================================================================= Maximizer (K-401 Batch 7 Option A)
// 980 x 602 Dusk Grid Ceiling History, 3-Band Crossover & Dual-Release Lab preserving all 40 real
// parameters simultaneously visible:
//   Top bar: Edit Stage (Low/Mid/High/Master), Solo (Off/L/M/H), Slope (12/24 dB), Look-Ahead badge, L/R meters
//   Row 1:   Ceiling History (Input/Output + coral Master GR + Rel 2) + vertical IN/GR/OUT meters,
//            interactive 3-Band LR2/LR4 Crossover & Low-Cut Spectrum with live FFT & band GR curtains,
//            and Dual-Stage Release Curve (1-8 + Rel 2) with Soft Peak Out telemetry bar
//   Row 2:   3 simultaneous colour-coded Band Cards (Low amber, Mid lime, High cyan — Mode, Gain, Thresh,
//            Ratio, Width, Attack, Release, Saturate, vertical Band GR bar & Limiter Feed readout)
//   Row 3:   Master Limiter & Soft-Ceiling Stage (Drive, Ceiling, M.Attack, Release, Release 2, M.Width,
//            Amount, 1..8 Release Curve grid) + Crossover & Look-Ahead bay (Low Cut, Low/Mid, Mid/High,
//            Look-Ahead, Band Mix).
void editorMaximizer(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 980.0f, kH = 602.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 36);
  const auto& C = cv.c;
  const ImU32 colRose = theme::mix(C.danger, theme::litRole(theme::role::kMute), 0.30f);
  const ImU32 colViolet = theme::litRole(theme::role::kLfo[0]);
  const ImU32 bandCol[3] = {C.hot, C.led, C.mod};

  const dynfl::LiveMeters m = dynfl::liveMeters(a, t);
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;
  const int stage = std::clamp(ival(st, MxStage, 3), 0, 3);
  const int solo = std::clamp(ival(st, MxSolo, 0), 0, 3);
  const bool lr4 = ival(st, MxSlope, 1) == 1;
  const double lowCut = std::clamp(static_cast<double>(val(st, MxLowCut, 20.0f)), 10.0, 200.0);
  const double f1 = std::clamp(static_cast<double>(val(st, MxLowFreq, 140.0f)), 40.0, 1000.0);
  const double f2 = std::max(f1 * 1.5, std::clamp(static_cast<double>(val(st, MxHighFreq, 4000.0f)), 1000.0, 16000.0));
  const double lookaheadMs = std::clamp(static_cast<double>(val(st, MxLookahead, 0.0f)), 0.0, 10.0);
  const double driveDb = val(st, MxDrive, 4.0f);
  const double ceilDb = val(st, MxCeiling, -0.3f);
  const double mAtkS = std::clamp(static_cast<double>(val(st, MxAttack, 0.001f)), 0.0001, 0.05);
  const double relS = std::clamp(static_cast<double>(val(st, MxRelease, 0.12f)), 0.01, 1.0);
  const double rel2S = std::clamp(static_cast<double>(val(st, MxRelease2, 0.0f)), 0.0, 3.0);
  const int relCurve = std::clamp(ival(st, MxRelCurve, 0), 0, 7);
  const double amount = std::clamp(static_cast<double>(val(st, MxAmount, 1.0f)), 0.0, 1.0);

  static constexpr int kBandMode[3] = {MxLowMode, MxMidMode, MxHighMode};
  static constexpr int kBandGain[3] = {MxLowGain, MxMidGain, MxHighGain};
  static constexpr int kBandThresh[3] = {MxLowThresh, MxMidThresh, MxHighThresh};
  static constexpr int kBandRatio[3] = {MxLowRatio, MxMidRatio, MxHighRatio};
  static constexpr int kBandWidth[3] = {MxLowWidth, MxMidWidth, MxHighWidth};
  static constexpr int kBandAttack[3] = {MxLowAttack, MxMidAttack, MxHighAttack};
  static constexpr int kBandRel[3] = {MxLowRel, MxMidRel, MxHighRel};
  static constexpr int kBandSat[3] = {MxLowSat, MxMidSat, MxHighSat};

  auto fmtHz = [](double hz) {
    char b[24];
    if (hz >= 9995.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
    else if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
    else std::snprintf(b, sizeof b, "%.0f Hz", hz);
    return std::string(b);
  };
  auto fmtSignedDb = [](double d) {
    char b[24];
    if (std::fabs(d) < 0.05) std::snprintf(b, sizeof b, "0.0 dB");
    else std::snprintf(b, sizeof b, "%+.1f dB", d);
    return std::string(b);
  };
  auto fmtDb = [](double d) {
    char b[24];
    std::snprintf(b, sizeof b, "%.1f dB", d);
    return std::string(b);
  };
  auto fmtRatio = [](double r) {
    char b[20];
    std::snprintf(b, sizeof b, "%.1f:1", r);
    return std::string(b);
  };
  auto fmtPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
    return std::string(b);
  };
  auto fmtTimeS = [](double sec) {
    char b[24];
    if (sec >= 0.9995) std::snprintf(b, sizeof b, "%.2f s", sec);
    else if (sec >= 0.0995) std::snprintf(b, sizeof b, "%.0f ms", sec * 1000.0);
    else std::snprintf(b, sizeof b, "%.1f ms", sec * 1000.0);
    return std::string(b);
  };
  auto fmtRel2S = [](double sec) {
    char b[20];
    std::snprintf(b, sizeof b, "%.2f s", sec);
    return std::string(b);
  };
  auto fmtLaMs = [](double ms) {
    char b[20];
    std::snprintf(b, sizeof b, "%.1f ms", ms);
    return std::string(b);
  };

  // Live audio telemetry (read ScopeTaps directly so idle/uninitialized rt->input never fakes live signal)
  const float inPeakDb = dusk::tapPeakDb(t.inputTap(a));
  const float outPeakDb = dusk::tapPeakDb(t.tap(a));
  const float drivenPeakDb = inPeakDb > -110.0f ? static_cast<float>(inPeakDb + driveDb) : -120.0f;
  const float masterGr = std::min(0.0f, m.gr);

  // Rolling ceiling history (UI thread only; zero audio-thread allocations)
  dynfl::ScrollHistory& hist = dynfl::history(t.key() ^ 0x4D58434800000000ull);
  static std::map<uint64_t, float> uiEnv2Map;
  float& uiEnv2 = uiEnv2Map[t.key()];
  if (b2ed::inStrip()) {
    // (the header row's strip pass: the history and envelope move once a frame, in the editor's own pass)
  } else if (rel2S > 0.0005) {
    const float c2 = static_cast<float>(std::exp(-(1.0 / 60.0) / std::max(0.001, rel2S)));
    uiEnv2 = masterGr < uiEnv2 ? masterGr : masterGr + (uiEnv2 - masterGr) * c2;
  } else {
    uiEnv2 = masterGr;
  }
  const float lanes[4] = {drivenPeakDb, outPeakDb, masterGr, uiEnv2};
  if (!b2ed::inStrip()) hist.push(0.50f, lanes, 4);

  // ---- Top Control Strip (y=8, h=30)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) dusk::card(cv, 12, 8, 956, 30);
  static const char* const kStages[4] = {"Low", "Mid", "High", "Master"};
  static const char* const kSolos[4] = {"Off", "L", "M", "H"};
  static const char* const kSlopes[2] = {"12 dB", "24 dB"};
  const ImU32 stageCol = stage < 3 ? bandCol[stage] : C.hot;
  if (b2ed::items(t)) {
  // K-543: in the body (no room on the header row) the switches start at the card's left edge, not after the title
  const float dx = b2ed::inBody(t) ? 246.0f : 0.0f;
  dusk::tintSeg(a, t, cv, MxStage, 270 - dx, 12, 232, 22, kStages, 4, stageCol, 9.0f, dusk::TintOpts().salt(100));
  {  // K-543 sheet: the caption at the segments' text size, on their baseline (it read as a smaller label)
    ImGui::PushFont(app().fontRegular, cv.font(9.0f));
    const float sy = theme::textTop(ImGui::GetFont(), cv.font(9.0f), cv.p(0, 12).y, cv.d(22.0f));
    const char* solo = i18n::tr("Solo");
    const float sw = ui::TextSizeExact(solo).x;
    cv.dl->AddText(ImVec2(std::round(cv.p(541 - dx, 0).x - sw), sy), C.textDim, solo);
    ImGui::PopFont();
  }
  dusk::tintSeg(a, t, cv, MxSolo, 548 - dx, 12, 126, 22, kSolos, 4, colRose, 9.0f, dusk::TintOpts().salt(200));
  dusk::tintSeg(a, t, cv, MxSlope, 686 - dx, 12, 120, 22, kSlopes, 2, C.mod, 9.0f, dusk::TintOpts().salt(300));
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 0);
  {
    char laBuf[64];
    const int laSmp = static_cast<int>(std::lround(lookaheadMs * 0.001 * sr));
    // K-543 sheet: named in words ("LA" read as an unlabelled code), the word at Solo's caption size and the value in
    // mono at the same size, both on the segments' baseline; the two mini meters that followed it are gone (the IN /
    // OUT meters of the history card show the same levels). In the body it follows the slope group (one run from the
    // left, the group gap); on the header row it keeps the row's right end.
    if (laSmp > 0) std::snprintf(laBuf, sizeof laBuf, "%.1f ms \xC2\xB7 %d smp", lookaheadMs, laSmp);
    else std::snprintf(laBuf, sizeof laBuf, "%.1f ms", lookaheadMs);
    const char* laWord = i18n::tr("Lookahead");
    const float fs = cv.font(9.0f), boxY = cv.p(0, 12).y, boxH = cv.d(22.0f);
    ImGui::PushFont(app().fontRegular, fs);
    const float ww = ui::TextSizeExact(laWord).x, wy = theme::textTop(ImGui::GetFont(), fs, boxY, boxH);
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, fs);
    const float vw = ui::TextSizeExact(laBuf).x, vy = theme::textTop(ImGui::GetFont(), fs, boxY, boxH);
    const float gap = cv.d(5.0f);
    const float x0 = b2ed::inBody(t) ? cv.p(806 - dx + 14, 0).x : cv.p(958, 0).x - vw - gap - ww;
    cv.dl->AddText(ImVec2(std::round(x0 + ww + gap), vy), laSmp > 0 ? colViolet : C.textDim, laBuf);
    ImGui::PopFont();
    ImGui::PushFont(app().fontRegular, fs);
    cv.dl->AddText(ImVec2(std::round(x0), wy), C.textDim, laWord);
    ImGui::PopFont();
  }
  }
  if (b2ed::inStrip()) return;

  // ---- Row 1: Upper 3-Scope Mastering Stage (y=44, h=184 -> 44..228)
  const MxPreview prev = computeMxPreview(driveDb, ceilDb, mAtkS, relS, rel2S, relCurve, amount);

  // Card 1: Ceiling History + Vertical IN / GR / OUT Meters (x=12, w=424)
  dusk::card(cv, 12, 44, 424, 184);
  bool histLive = false;
  float dispPeakOutDb = -120.0f;  // the audio passing through only (silence at rest)
  {
    const auto cw = dusk::well(cv, 20, 52, 344, 168);
    const ImVec2 vp0 = cw.first, vp1 = cw.second;
    const float vw = vp1.x - vp0.x, vh = vp1.y - vp0.y;
    const float padL = cv.d(28.0f), padR = cv.d(9.0f), padT = cv.d(20.0f), padB = cv.d(15.0f);
    const float pw = vw - padL - padR, ph = vh - padT - padB;
    constexpr float kDbMin = -24.0f, kDbMax = 7.5f;
    auto dbToY = [&](float db) {
      return vp0.y + padT + (1.0f - (std::clamp(db, kDbMin, kDbMax) - kDbMin) / (kDbMax - kDbMin)) * ph;
    };
    const float yCeil = dbToY(static_cast<float>(ceilDb));

    cv.dl->PushClipRect(ImVec2(vp0.x + 1.0f, vp0.y + 1.0f), ImVec2(vp1.x - 1.0f, vp1.y - 1.0f), true);
    ImGui::PushFont(app().fontMono, cv.font(6.6f));
    static const float kTimeU[5] = {0.0f, 0.25f, 0.50f, 0.75f, 1.0f};
    static const char* const kTimeLbl[5] = {"-1.6 s", "-1.2 s", "-0.8 s", "-0.4 s", "NOW"};
    for (int k = 0; k < 5; ++k) {
      const float gx = vp0.x + padL + kTimeU[k] * pw;
      cv.dl->AddLine(ImVec2(gx, vp0.y + padT), ImVec2(gx, vp0.y + padT + ph), C.gridSub, 1.0f);
      const ImVec2 ts = ui::TextSizeExact(kTimeLbl[k]);
      const float tx = k == 0 ? gx : (k == 4 ? gx - ts.x : gx - ts.x * 0.5f);
      cv.dl->AddText(ImVec2(tx, vp1.y - cv.d(11.5f)), C.textFaint, kTimeLbl[k]);
    }
    for (int db : {6, 0, -6, -12, -18}) {
      const float gy = dbToY(static_cast<float>(db));
      dusk::dashedLine(cv.dl, ImVec2(vp0.x + padL, gy), ImVec2(vp0.x + padL + pw, gy), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char b[8];
      std::snprintf(b, sizeof b, db > 0 ? "+%d" : "%d", db);
      const ImVec2 ts = ui::TextSizeExact(b);
      cv.dl->AddText(ImVec2(vp0.x + padL - cv.d(4.0f) - ts.x, gy - ts.y * 0.5f), db == 0 ? C.textDim : C.textFaint, b);
    }
    ImGui::PopFont();

    constexpr int kPts = MxPreview::kN;
    ImVec2 inPts[kPts], outPts[kPts], grPts[kPts], r2Pts[kPts];
    float histMaxGr = 0.0f, histMaxOut = -60.0f;
    for (int i = 0; i < kPts; ++i) {
      const int age = (kPts - 1 - i) * 2;
      const float vIn = hist.at(0, age);
      const float vOut = hist.at(1, age);
      const float vGr = hist.at(2, age);
      if (vIn > -90.0f || vOut > -90.0f || (vGr > -150.0f && vGr < -0.05f)) histLive = true;
    }
    for (int i = 0; i < kPts; ++i) {
      const float px = vp0.x + padL + (static_cast<float>(i) / static_cast<float>(kPts - 1)) * pw;
      float inV, outV, grV, r2V;
      if (histLive) {
        const int age = (kPts - 1 - i) * 2;
        inV = hist.at(0, age) > -150.0f ? hist.at(0, age) : kDbMin;
        outV = hist.at(1, age) > -150.0f ? hist.at(1, age) : kDbMin;
        grV = hist.at(2, age) > -150.0f ? std::min(0.0f, hist.at(2, age)) : 0.0f;
        r2V = hist.at(3, age) > -150.0f ? std::min(0.0f, hist.at(3, age)) : 0.0f;
        histMaxGr = std::min(histMaxGr, grV);
        histMaxOut = std::max(histMaxOut, outV);
      } else {
        inV = prev.inDb[i];
        outV = prev.outDb[i];
        grV = prev.grDb[i];
        r2V = prev.env2Db[i];
      }
      inPts[i] = ImVec2(px, dbToY(inV));
      outPts[i] = ImVec2(px, dbToY(outV));
      grPts[i] = ImVec2(px, dbToY(static_cast<float>(ceilDb) + grV));
      r2Pts[i] = ImVec2(px, dbToY(static_cast<float>(ceilDb) + r2V));
    }
    if (histLive) dispPeakOutDb = histMaxOut;

    // Rose GR curtain hanging down from Ceiling line
    dusk::fillUnder(cv.dl, grPts, kPts, yCeil, colRose, 0.30f, 0.05f, vp0.y + padT + ph);
    // Faint driven input trace
    cv.dl->AddPolyline(inPts, kPts, theme::withAlpha(C.textDim, 0.48f), 0, cv.d(1.0f));
    // Glowing lime output envelope + fill
    dusk::fillUnder(cv.dl, outPts, kPts, vp0.y + padT + ph, C.led, C.dark ? 0.24f : 0.16f, 0.01f, vp0.y + padT);
    dusk::glowPoly(cv.dl, outPts, kPts, C.led, cv.d(1.55f), C.dark);
    // Dual-stage Release 2 plateau (dashed violet)
    if (rel2S > 0.0005) {
      for (int i = 0; i + 1 < kPts; i += 2)
        cv.dl->AddLine(r2Pts[i], r2Pts[i + 1], theme::withAlpha(colViolet, 0.72f), cv.d(1.1f));
    }
    // Master GR trace (coral rose)
    dusk::glowPoly(cv.dl, grPts, kPts, colRose, cv.d(1.55f), C.dark);
    // Dashed amber Ceiling line
    dusk::dashedLine(cv.dl, ImVec2(vp0.x + padL, yCeil), ImVec2(vp0.x + padL + pw, yCeil), theme::withAlpha(C.hot, 0.88f), cv.d(3.0f), cv.d(2.5f),
                     cv.d(1.15f));

    // Scope header
    ImGui::PushFont(app().fontMonoBold, cv.font(7.0f));
    cv.dl->AddText(ImVec2(vp0.x + padL + cv.d(2.0f), vp0.y + cv.d(4.5f)), C.textFaint,
                   hist.frozen ? "CEILING HISTORY \xC2\xB7 FROZEN"
                               : (histLive ? "CEILING HISTORY \xC2\xB7 OUT \xC2\xB7 GR" : "PREVIEW \xC2\xB7 TEST SIGNAL \xC2\xB7 OUT \xC2\xB7 GR"));
    char hdrR[48];
    const float shownGr = histLive ? std::min(masterGr, histMaxGr) : prev.maxGr;
    std::snprintf(hdrR, sizeof hdrR, "CEIL %.1f \xC2\xB7 GR %.1f dB", ceilDb, shownGr);
    const ImVec2 hts = ui::TextSizeExact(hdrR);
    cv.dl->AddText(ImVec2(vp1.x - padR - hts.x, vp0.y + cv.d(4.5f)), colRose, hdrR);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(vp0);
    ImGui::InvisibleButton("##mx_ceilhist", ImVec2(vw, vh));
    if (ImGui::IsItemClicked()) hist.frozen = !hist.frozen;
    if (ImGui::IsItemHovered()) a.setHint("Ceiling history: input, soft-limited output (lime), Master GR (rose) & Rel 2 (violet) \xC2\xB7 click to freeze");
  }

  // Vertical IN / GR / OUT True-Peak Meters (x=374, 394, 414; y=54..218)
  {
    const float mIn = histLive ? drivenPeakDb : -120.0f;
    const float mGr = histLive ? masterGr : 0.0f;
    const float mOut = histLive ? outPeakDb : -120.0f;
    mxMeterBar(cv, 374, 66, 9, 136, mIn, false, colRose);
    mxMeterBar(cv, 394, 66, 9, 136, mGr, true, colRose, 18.0f);
    mxMeterBar(cv, 414, 66, 9, 136, mOut, false, colRose);

    ImGui::PushFont(app().fontMonoBold, cv.font(7.2f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(7.2f), cv.p(368, 53), cv.p(389, 64), C.textFaint, "IN");
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(7.2f), cv.p(388, 53), cv.p(409, 64), colRose, "GR");
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(7.2f), cv.p(408, 53), cv.p(429, 64), C.led, "OUT");
    ImGui::PopFont();

    char sIn[16], sGr[16], sOut[16];
    if (histLive && mIn > -90.0f) std::snprintf(sIn, sizeof sIn, "%+.1f", mIn);
    else std::snprintf(sIn, sizeof sIn, "--");
    std::snprintf(sGr, sizeof sGr, "%.1f", mGr);
    if (histLive && mOut > -90.0f) std::snprintf(sOut, sizeof sOut, "%.1f", mOut);
    else std::snprintf(sOut, sizeof sOut, "--");

    ImGui::PushFont(app().fontMono, cv.font(6.8f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(6.8f), cv.p(366, 205), cv.p(390, 218), histLive ? C.hot : C.textFaint, sIn);
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(6.8f), cv.p(387, 205), cv.p(410, 218), colRose, sGr);
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(6.8f), cv.p(407, 205), cv.p(431, 218), histLive ? C.led : C.textFaint, sOut);
    ImGui::PopFont();
  }

  // Card 2: 3-Band LR2/LR4 Crossover & Low-Cut Spectrum (x=444, w=326)
  dusk::card(cv, 444, 44, 326, 184);
  {
    const auto sw = dusk::well(cv, 452, 52, 310, 168);
    const ImVec2 vp0 = sw.first, vp1 = sw.second;
    const float vw = vp1.x - vp0.x, vh = vp1.y - vp0.y;
    const float padL = cv.d(26.0f), padR = cv.d(10.0f), padT = cv.d(19.0f), padB = cv.d(15.0f);
    const float pw = vw - padL - padR, ph = vh - padT - padB;
    constexpr double kFmin = 20.0, kFmax = 20000.0;
    const double logSpan = std::log10(kFmax / kFmin);
    auto fToX = [&](double hz) {
      return vp0.x + padL + static_cast<float>(std::clamp(std::log10(std::max(hz, kFmin) / kFmin) / logSpan, 0.0, 1.0)) * pw;
    };
    auto xToF = [&](float x) {
      const double u = std::clamp(static_cast<double>(x - (vp0.x + padL)) / std::max(1.0, static_cast<double>(pw)), 0.0, 1.0);
      return kFmin * std::pow(kFmax / kFmin, u);
    };
    const float y0db = vp0.y + padT + ph * 0.34f;
    auto dbToY = [&](double db) {
      return gl::clampSafe(y0db - static_cast<float>(db) * (ph * 0.62f / 24.0f), vp0.y + padT + 1.0f, vp0.y + padT + ph - 1.0f);
    };
    const float x1 = fToX(f1), x2 = fToX(f2);
    const float spans[3][2] = {{vp0.x + padL, x1}, {x1, x2}, {x2, vp0.x + padL + pw}};

    cv.dl->PushClipRect(ImVec2(vp0.x + 1.0f, vp0.y + 1.0f), ImVec2(vp1.x - 1.0f, vp1.y - 1.0f), true);

    // Band zone fills + live per-band GR curtains
    for (int b = 0; b < 3; ++b) {
      const bool selBand = (stage == b);
      const float zA = selBand ? (C.dark ? 0.09f : 0.11f) : (C.dark ? 0.045f : 0.06f);
      cv.dl->AddRectFilled(ImVec2(spans[b][0], vp0.y + padT), ImVec2(spans[b][1], vp0.y + padT + ph), theme::withAlpha(bandCol[b], zA));
      const float bGr = std::min(0.0f, m.b[b]);
      if (bGr < -0.1f) {
        const float yGr = dbToY(bGr);
        cv.dl->AddRectFilled(ImVec2(spans[b][0] + cv.d(2.0f), y0db), ImVec2(spans[b][1] - cv.d(2.0f), std::max(y0db + cv.d(2.0f), yGr)),
                             theme::withAlpha(bandCol[b], 0.16f));
      }
    }

    // Live FFT spectrum softly underneath crossover curves
    {
      constexpr int kSpecN = 72;
      float spec[kSpecN];
      pui::spectrum(t.tap(a), t.key(), kSpecN, spec, sr);
      ImVec2 sPts[kSpecN];
      bool hasSpec = false;
      for (int k = 0; k < kSpecN; ++k) {
        const float sx = vp0.x + padL + (static_cast<float>(k) / static_cast<float>(kSpecN - 1)) * pw;
        const float norm = std::clamp((spec[k] + 84.0f) / 90.0f, 0.0f, 1.0f);
        if (norm > 0.02f) hasSpec = true;
        sPts[k] = ImVec2(sx, vp0.y + padT + ph * (1.0f - norm));
      }
      if (hasSpec) {
        dusk::fillUnder(cv.dl, sPts, kSpecN, vp0.y + padT + ph, C.textDim, 0.12f, 0.01f, vp0.y + padT);
        cv.dl->AddPolyline(sPts, kSpecN, theme::withAlpha(C.textDim, 0.30f), 0, 1.0f);
      }
    }

    // Frequency & dB grid
    ImGui::PushFont(app().fontMono, cv.font(6.3f));
    const double gFreqs[6] = {50.0, f1, 500.0, 1000.0, f2, 12000.0};
    for (int k = 0; k < 6; ++k) {
      const bool isXo = (k == 1 || k == 4);
      const float gx = fToX(gFreqs[k]);
      dusk::dashedLine(cv.dl, ImVec2(gx, vp0.y + padT), ImVec2(gx, vp0.y + padT + ph), isXo ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[16];
      if (gFreqs[k] >= 1000.0) {
        if (isXo) std::snprintf(lb, sizeof lb, "%.1fk", gFreqs[k] / 1000.0);
        else std::snprintf(lb, sizeof lb, "%.0fk", gFreqs[k] / 1000.0);
      } else {
        std::snprintf(lb, sizeof lb, "%.0f", gFreqs[k]);
      }
      const ImVec2 ts = ui::TextSizeExact(lb);
      // Avoid tick overlap when crossover sits near a fixed frequency tick
      bool clash = false;
      if (!isXo) {
        if (std::fabs(gx - x1) < cv.d(22.0f) || std::fabs(gx - x2) < cv.d(22.0f)) clash = true;
      }
      if (!clash) cv.dl->AddText(ImVec2(gx - ts.x * 0.5f, vp1.y - cv.d(11.5f)), isXo ? C.textHi : C.textFaint, lb);
    }
    for (int db : {6, 0, -12, -24}) {
      const float gy = dbToY(static_cast<double>(db));
      dusk::dashedLine(cv.dl, ImVec2(vp0.x + padL, gy), ImVec2(vp0.x + padL + pw, gy), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char b[8];
      std::snprintf(b, sizeof b, db > 0 ? "+%d" : "%d", db);
      const ImVec2 ts = ui::TextSizeExact(b);
      cv.dl->AddText(ImVec2(vp0.x + padL - cv.d(4.0f) - ts.x, gy - ts.y * 0.5f), C.textFaint, b);
    }
    ImGui::PopFont();

    // Exact Butterworth 12 dB/oct Low-Cut + LR2/LR4 3-band magnitude responses
    constexpr int kRespN = 88;
    ImVec2 bPts[3][kRespN + 1];
    double bGain[3] = {val(st, MxLowGain), val(st, MxMidGain), val(st, MxHighGain)};
    int bMode[3] = {ival(st, MxLowMode), ival(st, MxMidMode), ival(st, MxHighMode)};
    for (int i = 0; i <= kRespN; ++i) {
      const double f = kFmin * std::pow(kFmax / kFmin, static_cast<double>(i) / static_cast<double>(kRespN));
      const float x = fToX(f);
      const double hpCut = bqMag(true, f, lowCut, 0.7071067811865475);
      double resp[3];
      lrBandMagnitudes(f, f1, f2, lr4, resp);
      for (int b = 0; b < 3; ++b) {
        const double db = dsp::gainToDb(std::max(1e-6, resp[b] * hpCut)) + bGain[b];
        bPts[b][i] = ImVec2(x, dbToY(db));
      }
    }
    for (int b = 0; b < 3; ++b) {
      const bool muted = (bMode[b] == 2) || (solo > 0 && solo - 1 != b);
      if (muted) {
        for (int i = 0; i < kRespN; i += 2)
          cv.dl->AddLine(bPts[b][i], bPts[b][i + 1], theme::withAlpha(bandCol[b], 0.30f), cv.d(1.1f));
      } else {
        dusk::fillUnder(cv.dl, bPts[b], kRespN + 1, vp0.y + padT + ph, bandCol[b], C.dark ? 0.20f : 0.14f, 0.01f, vp0.y + padT);
        dusk::glowPoly(cv.dl, bPts[b], kRespN + 1, bandCol[b], cv.d(1.45f), C.dark);
      }
    }
    // Crossover nodes
    const float xoDb = lr4 ? -6.0f : -3.0f;
    dusk::glowDot(cv.dl, ImVec2(x1, dbToY(xoDb)), cv.d(2.6f), C.textHi, C.dark);
    dusk::glowDot(cv.dl, ImVec2(x2, dbToY(xoDb)), cv.d(2.6f), C.textHi, C.dark);

    // Band GR readouts cleanly positioned above 0 dB line
    ImGui::PushFont(app().fontMonoBold, cv.font(6.5f));
    const char* bTag[3] = {"L", "MID", "HI"};
    for (int b = 0; b < 3; ++b) {
      char gb[24];
      const float g = std::min(0.0f, m.b[b]);
      if (b == 1) std::snprintf(gb, sizeof gb, "%s %.1f dB", bTag[b], g);
      else std::snprintf(gb, sizeof gb, "%s %.1f", bTag[b], g);
      const ImVec2 ts = ui::TextSizeExact(gb);
      const float cx = (spans[b][0] + spans[b][1]) * 0.5f;
      if (spans[b][1] - spans[b][0] >= ts.x + cv.d(4.0f))
        cv.dl->AddText(ImVec2(cx - ts.x * 0.5f, vp0.y + padT + cv.d(3.0f)), bandCol[b], gb);
    }
    ImGui::PopFont();

    // Header
    ImGui::PushFont(app().fontMonoBold, cv.font(6.8f));
    char xoL[48], xoR[40];
    std::snprintf(xoL, sizeof xoL, "%s CROSSOVER \xC2\xB7 HPF %.0f Hz", lr4 ? "LR4 24 dB" : "LR2 12 dB", lowCut);
    std::snprintf(xoR, sizeof xoR, "%s \xC2\xB7 %s", fmtHz(f1).c_str(), fmtHz(f2).c_str());
    cv.dl->AddText(ImVec2(vp0.x + padL, vp0.y + cv.d(4.5f)), C.textFaint, xoL);
    const ImVec2 xrTs = ui::TextSizeExact(xoR);
    cv.dl->AddText(ImVec2(vp1.x - padR - xrTs.x, vp0.y + cv.d(4.5f)), C.textDim, xoR);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    // Interactive crossover drag + click-to-select edit stage
    ImGui::SetCursorScreenPos(vp0);
    ImGui::InvisibleButton("##mx_xover", ImVec2(vw, vh));
    static int dragXo = -1;
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemActivated()) {
      dragXo = std::fabs(io.MousePos.x - x1) < cv.d(9.0f) ? 0 : std::fabs(io.MousePos.x - x2) < cv.d(9.0f) ? 1 : -1;
      if (dragXo < 0) a.doc.setParam(t.pid(MxStage), io.MousePos.x < x1 ? 0.0 : io.MousePos.x < x2 ? 1.0 : 2.0, false);
    }
    if (ImGui::IsItemActive() && dragXo >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.5f)) {
      const double hz = xToF(io.MousePos.x);
      a.doc.setParam(t.pid(dragXo == 0 ? MxLowFreq : MxHighFreq), hz, true);
    }
    if (ImGui::IsItemDeactivated()) {
      if (dragXo >= 0) a.doc.endGesture();
      dragXo = -1;
    }
    if (ImGui::IsItemHovered()) a.setHint("3-band crossover & low-cut spectrum \xC2\xB7 drag split lines to move crossovers, click a band to focus");
  }

  // Card 3: Dual-Stage Release Curve (1-8 + Rel 2) & Soft Peak Out (x=778, w=190)
  dusk::card(cv, 778, 44, 190, 184);
  {
    const auto rw = dusk::well(cv, 786, 52, 174, 132);
    const ImVec2 vp0 = rw.first, vp1 = rw.second;
    const float vw = vp1.x - vp0.x, vh = vp1.y - vp0.y;
    const float padL = cv.d(23.0f), padR = cv.d(8.0f), padT = cv.d(18.0f), padB = cv.d(15.0f);
    const float pw = vw - padL - padR, ph = vh - padT - padB;
    constexpr double kDur = 0.55;
    auto tToX = [&](double tSec) { return vp0.x + padL + static_cast<float>(tSec / kDur) * pw; };
    auto dbToY = [&](double db) {
      return vp0.y + padT + (1.0f - static_cast<float>((std::clamp(db, -12.0, 0.5) + 12.0) / 12.5)) * ph;
    };

    cv.dl->PushClipRect(ImVec2(vp0.x + 1.0f, vp0.y + 1.0f), ImVec2(vp1.x - 1.0f, vp1.y - 1.0f), true);
    ImGui::PushFont(app().fontMono, cv.font(6.2f));
    for (int db : {0, -6, -12}) {
      const float gy = dbToY(static_cast<double>(db));
      dusk::dashedLine(cv.dl, ImVec2(vp0.x + padL, gy), ImVec2(vp0.x + padL + pw, gy), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char b[8];
      std::snprintf(b, sizeof b, "%d", db);
      const ImVec2 ts = ui::TextSizeExact(b);
      cv.dl->AddText(ImVec2(vp0.x + padL - cv.d(3.5f) - ts.x, gy - ts.y * 0.5f), C.textFaint, b);
    }
    for (int ms : {0, 200, 400}) {
      char b[12];
      std::snprintf(b, sizeof b, "%d ms", ms);
      const float gx = tToX(ms * 0.001);
      const ImVec2 ts = ui::TextSizeExact(b);
      cv.dl->AddText(ImVec2(ms == 0 ? gx : gx - ts.x * 0.5f, vp1.y - cv.d(11.0f)), C.textFaint, b);
    }
    ImGui::PopFont();

    // Simulate Curve 1 (exp), Curve 8 (lin), active Curve, and Dual Rel 1 + Rel 2 plateau
    constexpr int kSteps = 72;
    const double dt = kDur / static_cast<double>(kSteps);
    const double relC = std::exp(-dt / std::max(0.01, relS));
    const double relR = 60.0 * dt / std::max(0.01, relS);
    const double rel2C = std::exp(-dt / std::max(0.001, rel2S));
    double e1 = -12.0, e8 = -12.0, eAct = -12.0, e2 = -12.0;
    ImVec2 p1[kSteps + 1], p8[kSteps + 1], pAct[kSteps + 1], pDual[kSteps + 1];
    for (int i = 0; i <= kSteps; ++i) {
      const float gx = tToX(i * dt);
      p1[i] = ImVec2(gx, dbToY(e1));
      p8[i] = ImVec2(gx, dbToY(e8));
      pAct[i] = ImVec2(gx, dbToY(eAct));
      const double dual = rel2S > 0.0005 ? std::min(eAct, e2 * 0.5 + eAct * 0.5) : eAct;
      pDual[i] = ImVec2(gx, dbToY(dual));
      e1 = dsp::curveStep(e1, 0.0, relC, relR, 0);
      e8 = dsp::curveStep(e8, 0.0, relC, relR, 7);
      eAct = dsp::curveStep(eAct, 0.0, relC, relR, relCurve);
      e2 = e2 * rel2C;
    }
    for (int i = 0; i < kSteps; i += 2) {
      cv.dl->AddLine(p1[i], p1[i + 1], theme::withAlpha(C.textDim, 0.42f), cv.d(0.9f));
      cv.dl->AddLine(p8[i], p8[i + 1], theme::withAlpha(C.textDim, 0.42f), cv.d(0.9f));
    }
    dusk::glowPoly(cv.dl, pAct, kSteps + 1, C.hot, cv.d(1.5f), C.dark);
    if (rel2S > 0.0005) dusk::glowPoly(cv.dl, pDual, kSteps + 1, colViolet, cv.d(1.65f), C.dark);

    ImGui::PushFont(app().fontMonoBold, cv.font(6.7f));
    cv.dl->AddText(ImVec2(vp0.x + padL, vp0.y + cv.d(4.0f)), C.textFaint, "REL CURVE (1-8)");
    char rcR[24];
    if (rel2S > 0.0005) std::snprintf(rcR, sizeof rcR, "C%d \xC2\xB7 R2 %.2fs", relCurve + 1, rel2S);
    else std::snprintf(rcR, sizeof rcR, "C%d \xC2\xB7 SINGLE", relCurve + 1);
    const ImVec2 rts = ui::TextSizeExact(rcR);
    cv.dl->AddText(ImVec2(vp1.x - padR - rts.x, vp0.y + cv.d(4.0f)), rel2S > 0.0005 ? colViolet : C.hot, rcR);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    // Soft Peak Out readout bar under Release Curve well
    char pkBuf[24];
    if (dispPeakOutDb <= -100.0f) std::snprintf(pkBuf, sizeof pkBuf, "-inf");
    else std::snprintf(pkBuf, sizeof pkBuf, "%.1f dBFS", static_cast<double>(dispPeakOutDb));
    const float pkFrac = std::clamp((dispPeakOutDb + 24.0f) / 24.0f, 0.0f, 1.0f);
    dusk::infoBar(cv, 786, 192, 174, 28, "Peak Out", pkBuf, pkFrac, C.led, C.led, 8.9f);
  }

  // ---- Row 2: 3 Simultaneous Colour-Coded Band Cards (y=236, h=218 -> 236..454, 24 params = 3 x 8)
  static const char* const kBandTitles[3] = {"LOW BAND", "MID BAND", "HIGH BAND"};
  static const char* const kBandShort[3] = {"LOW", "MID", "HIGH"};
  static const char* const kModes[3] = {"Comp", "Off", "Mute"};
  for (int b = 0; b < 3; ++b) {
    const float x = 12.0f + static_cast<float>(b) * 322.0f;
    const float w = 314.0f;
    const bool isSel = (stage == b);
    const int mode = std::clamp(ival(st, kBandMode[b], 0), 0, 2);
    const bool isMuted = (mode == 2) || (solo > 0 && solo - 1 != b);
    const double bGain = val(st, kBandGain[b], 0.0f);
    const float bGr = std::min(0.0f, m.b[b]);

    dusk::card(cv, x, 236, w, 218, isSel);
    dusk::cardStripe(cv, x, 236, w, isMuted ? C.textFaint : bandCol[b]);

    // Band title + live frequency span
    ImGui::PushFont(app().fontMonoBold, cv.font(9.2f));
    cv.dl->AddText(cv.p(x + 12.0f, 246.0f), isSel ? bandCol[b] : C.textFaint, kBandTitles[b]);
    ImGui::PopFont();
    {
      char sp[32];
      if (b == 0) std::snprintf(sp, sizeof sp, "%.0f - %s", lowCut, fmtHz(f1).c_str());
      else if (b == 1) std::snprintf(sp, sizeof sp, "%s - %s", fmtHz(f1).c_str(), fmtHz(f2).c_str());
      else std::snprintf(sp, sizeof sp, "%s - 20 kHz", fmtHz(f2).c_str());
      ImGui::PushFont(app().fontMono, cv.font(8.1f));
      cv.dl->AddText(cv.p(x + 74.0f, 246.5f), C.textDim, sp);
      ImGui::PopFont();
    }
    dusk::tintSeg(a, t, cv, kBandMode[b], x + 170.0f, 242.0f, 132.0f, 19.0f, kModes, 3, bandCol[b], 8.6f, dusk::TintOpts().salt(400 + b * 20).lastCol(colRose));

    // Row 1 knobs: Gain, Thresh, Ratio, Width (4 x 30 px)
    const ImU32 activeBandCol = isMuted ? C.textFaint : bandCol[b];
    dusk::knob(a, t, cv, kBandGain[b], x + 44.0f, 271.0f, 30.0f, "Gain", 64.0f, activeBandCol, false, fmtSignedDb);
    dusk::knob(a, t, cv, kBandThresh[b], x + 112.0f, 271.0f, 30.0f, "Thresh", 64.0f, activeBandCol, false, fmtDb);
    dusk::knob(a, t, cv, kBandRatio[b], x + 180.0f, 271.0f, 30.0f, "Ratio", 64.0f, activeBandCol, false, fmtRatio);
    dusk::knob(a, t, cv, kBandWidth[b], x + 248.0f, 271.0f, 30.0f, "Width", 64.0f, isMuted ? C.textFaint : C.mod, false, fmtPct);

    // Row 2 knobs: Attack, Release, Saturate (3 x 30 px)
    dusk::knob(a, t, cv, kBandAttack[b], x + 44.0f, 344.0f, 30.0f, "Attack", 64.0f, C.textDim, false, fmtTimeS);
    dusk::knob(a, t, cv, kBandRel[b], x + 112.0f, 344.0f, 30.0f, "Release", 64.0f, C.textDim, false, fmtTimeS);
    dusk::knob(a, t, cv, kBandSat[b], x + 180.0f, 344.0f, 30.0f, "Saturate", 64.0f, isMuted ? C.textFaint : colRose, false, fmtPct);

    // Vertical Band GR bar + right-aligned readout
    mxMeterBar(cv, x + 288.0f, 272.0f, 12.0f, 132.0f, bGr, true, colRose, 18.0f);
    {
      ImGui::PushFont(app().fontMonoBold, cv.font(7.8f));
      const ImVec2 lts = ui::TextSizeExact("BAND GR");
      cv.dl->AddText(ImVec2(cv.p(x + 282.0f, 0).x - lts.x, cv.p(0, 356.0f).y), C.textFaint, "BAND GR");
      ImGui::PopFont();
      char grBuf[20];
      std::snprintf(grBuf, sizeof grBuf, "%.1f dB", bGr);
      ImGui::PushFont(app().fontMonoBold, cv.font(9.8f));
      const ImVec2 gts = ui::TextSizeExact(grBuf);
      cv.dl->AddText(ImVec2(cv.p(x + 282.0f, 0).x - gts.x, cv.p(0, 371.0f).y), colRose, grBuf);
      ImGui::PopFont();
    }

    // Bottom Limiter Feed readout bar
    char feedL[28], feedR[28];
    std::snprintf(feedL, sizeof feedL, "%s Limiter Feed", kBandShort[b]);
    if (mode == 2) std::snprintf(feedR, sizeof feedR, "MUTED");
    else if (solo > 0 && solo - 1 != b) std::snprintf(feedR, sizeof feedR, "SOLO MUTED");
    else std::snprintf(feedR, sizeof feedR, "Drive %+.1f dB", bGain + driveDb);
    const float feedFrac = isMuted ? 0.0f : std::clamp(static_cast<float>((bGain + driveDb + 12.0) / 36.0), 0.05f, 1.0f);
    dusk::infoBar(cv, x + 12.0f, 420.0f, w - 24.0f, 22.0f, feedL, feedR, feedFrac, activeBandCol, isMuted ? C.textFaint : bandCol[b], 8.8f);
  }

  // ---- Row 3: Master Limiter & Soft-Ceiling Stage + Crossover & Look-Ahead (y=462, h=130 -> 462..592)
  // Left Card: Master Limiter & Soft-Ceiling Stage (8 params)
  dusk::card(cv, 12, 462, 638, 130, stage == 3);
  dusk::cardStripe(cv, 12, 462, 638, colRose);
  dusk::caption(cv, 24, 473, 614, "MASTER LIMITER & SOFT-CEILING STAGE",
                stage == 3 ? "EDITING \xC2\xB7 SOFT CEILING" : "SOFT CEILING", C.hot);

  dusk::knob(a, t, cv, MxDrive, 60, 498, 40, "Drive", 74, C.hot, stage == 3, fmtSignedDb);
  dusk::knob(a, t, cv, MxCeiling, 142, 498, 40, "Ceiling", 74, colRose, false, fmtDb);
  cv.dl->AddLine(cv.p(190, 494), cv.p(190, 578), C.gridLine, 1.0f);

  dusk::knob(a, t, cv, MxAttack, 232, 502, 32, "M.Attack", 68, C.hot, false, fmtTimeS);
  dusk::knob(a, t, cv, MxRelease, 306, 502, 32, "Release", 68, C.hot, false, fmtTimeS);
  dusk::knob(a, t, cv, MxRelease2, 380, 502, 32, "Release 2", 68, colViolet, false, fmtRel2S);
  dusk::knob(a, t, cv, MxWidth, 454, 502, 32, "M.Width", 68, C.mod, false, fmtPct);
  dusk::knob(a, t, cv, MxAmount, 528, 502, 32, "Amount", 68, C.led, false, fmtPct);

  // Release Curve 1..8 compact 2x4 grid (MxRelCurve)
  {
    ImGui::PushFont(app().fontMonoBold, cv.font(8.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(8.0f), cv.p(568, 492), cv.p(640, 504), C.textFaint, "REL CURVE");
    ImGui::PopFont();
    const ParamId rpid = t.pid(MxRelCurve);
    ImGui::PushID(MxRelCurve + 900);
    const float bw = 70.0f / 4.0f;
    // K-633: two joined rows of four, no lit border, no bar
    for (int row = 0; row < 2; ++row) dusk::segTrack(cv, cv.p(569.0f, 507.0f + 25.0f * static_cast<float>(row)), cv.p(639.0f, 529.0f + 25.0f * static_cast<float>(row)));
    for (int k = 0; k < 8; ++k) {
      const int row = k / 4, col = k % 4;
      const float bx = 569.0f + static_cast<float>(col) * bw;
      const float by = 507.0f + static_cast<float>(row) * 25.0f;
      const ImVec2 p0 = cv.p(bx, by), p1 = cv.p(bx + bw, by + 22.0f);
      ImGui::PushID(k);
      ImGui::SetCursorScreenPos(p0);
      const bool mxrcHit = ImGui::InvisibleButton("##mxrc", ImVec2(p1.x - p0.x, p1.y - p0.y)); pui::nameParamItem(rpid, k); if (mxrcHit && k != relCurve) {
        a.doc.setParam(rpid, static_cast<double>(k), false);
      }
      if (k == 0) pui::devItemHere(rpid);
      pui::paramMenuItem(a, rpid);
      const bool held = ImGui::IsItemActive(), hov = ImGui::IsItemHovered(), on = (k == relCurve);
      char num[4];
      std::snprintf(num, sizeof num, "%d", k + 1);
      dusk::segInTrack(cv, cv.p(569.0f, by), cv.p(639.0f, by + 22.0f), 4, col, on, hov, held, false, colViolet, num, 8.8f, "mxRelCurve");
      if (hov) a.setHint(keycaps::fill(i18n::N_("Release curve %s/8 (1 exponential \xE2\x86\x92 8 linear dB/s)"), {num}));
      ImGui::PopID();
    }
    ImGui::PopID();

    char cBuf[16];
    std::snprintf(cBuf, sizeof cBuf, "Curve %d/8", relCurve + 1);
    ImGui::PushFont(app().fontMono, cv.font(8.3f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(8.3f), cv.p(568, 560), cv.p(640, 574), colViolet, cBuf);
    ImGui::PopFont();
  }

  // Right Card: Crossover & Look-Ahead (5 params)
  dusk::card(cv, 658, 462, 310, 130);
  dusk::cardStripe(cv, 658, 462, 310, C.mod);
  dusk::caption(cv, 670, 473, 286, "CROSSOVER & LOOK-AHEAD", lr4 ? "24 dB/OCT LR4" : "12 dB/OCT LR2", C.mod);

  dusk::knob(a, t, cv, MxLowCut, 694, 504, 30, "Low Cut", 56, colRose, false, fmtHz);
  dusk::knob(a, t, cv, MxLowFreq, 753, 504, 30, "Low / Mid", 56, C.hot, false, fmtHz);
  dusk::knob(a, t, cv, MxHighFreq, 812, 504, 30, "Mid / High", 56, C.mod, false, fmtHz);
  dusk::knob(a, t, cv, MxLookahead, 871, 504, 30, "Look-Ahd", 56, colViolet, false, fmtLaMs);
  dusk::knob(a, t, cv, MxBandMix, 930, 504, 30, "Band Mix", 56, C.led, false, fmtPct);

  dusk::end(cv);
}

// B2: the top strip (stage, solo, slope, look-ahead, meters) on the plugin header row (b2ed strip pass).
constexpr pui::HeaderPartsEntry kHeaderParts[] = {
    {"gl.maximizer", b2ed::stripParts<editorMaximizer, 270, 960, 23>},
};

}  // namespace

pui::HeaderPartsFn dynHeaderParts(const std::string& type) { return pui::findParts(kHeaderParts, type); }

const char* const* names3() {
  static const char* n[3] = {"LOW", "MID", "HIGH"};
  return n;
}

bool drawDynamicsEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st) return false;
  const std::string& ty = st->type;
  if (drawDynamicsFlEditor(a, t, width)) return true;
  if (ty != "gl.maximizer") return false;
  editorMaximizer(a, t, width);
  return true;
}

}  // namespace gl
