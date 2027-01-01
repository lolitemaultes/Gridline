// Gridline — "dynamics" pack: catalogue entries.
#include "../Packs.h"
#include "dynamics.h"
#include "maximus_ref.h"
#include <array>
#include <functional>
#include "modrack_ref.h"

namespace gl::packs::dynamics {

namespace {

ParamDesc lin(std::string n, const char* u, double mn, double mx, double d) {
  return ParamDesc{std::move(n), u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc lg(std::string n, const char* u, double mn, double mx, double d) {
  return ParamDesc{std::move(n), u, mn, mx, d, ParamKind::Continuous, ParamScale::Log, {}};
}
ParamDesc tog(std::string n, double d) { return ParamDesc{std::move(n), "", 0, 1, d, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(std::string n, std::vector<std::string> c, double d) {
  double mx = static_cast<double>(c.size() - 1);
  return ParamDesc{std::move(n), "", 0, mx, d, ParamKind::Choice, ParamScale::Linear, std::move(c)};
}

using Vals = std::vector<std::pair<int, float>>;

const std::vector<std::string> kOs = {"Off", "2x", "4x"};

// ------------------------------------------------------------------ master
// J-35: the reference block (raw integers in the reference's own ranges).
void addMaxRef(std::vector<ParamDesc>& ps, int base) {
  ps[static_cast<size_t>(base + MrModel)] = ch("Engine", {"Legacy", "Reference"}, 0);
  static const char* gn[7] = {"Low / mid split", "Low slope", "Mid / high split", "High slope", "Band look-ahead", "Band mix", "Low cut"};
  static const double glo[7] = {0, 0, 0, 0, 0, 0, -1}, ghi[7] = {65536, 1, 65536, 1, 10000, 1000, 65536},
                      gdef[7] = {19800, 1, 48065, 1, 1115, 1000, 32768};
  for (int k = 0; k < 7; ++k) ps[static_cast<size_t>(base + MrRaw0 + k)] = lin(std::string(gn[k]) + " (ref.)", "", glo[k], ghi[k], gdef[k]);
  ps[static_cast<size_t>(base + MrRaw0 + 1)] = ch("Low slope (ref.)", {"12 dB", "24 dB"}, 1);
  ps[static_cast<size_t>(base + MrRaw0 + 3)] = ch("High slope (ref.)", {"12 dB", "24 dB"}, 1);
  static const char* bn[13] = {"mode", "pre gain", "post gain", "separation", "saturation", "ceiling", "attack", "release 2",
                               "attack curve", "release", "release curve", "window", "detector"};
  static const double blo[13] = {0, 0, 0, -1000, -1000, 0, 0, 0, 1, 0, 1, 0, 0}, bhi[13] = {3, 2000, 2000, 1000, 1000, 2000, 10000, 10000, 8, 10000, 8, 10000, 1},
                      bdef[13] = {0, 1000, 1000, 0, 0, 1000, 1115, 0, 2, 5000, 3, 2882, 0};
  static const char* names[kMsBands] = {"Low", "Mid", "High", "Master"};
  for (int b = 0; b < kMsBands; ++b)
    for (int k = 0; k < 13; ++k)
    {
      ps[static_cast<size_t>(base + MrRaw0 + 7 + b * 13 + k)] = lin(std::string(names[b]) + " " + bn[k] + " (ref.)", "", blo[k], bhi[k], bdef[k]);
      if (k == 0) ps[static_cast<size_t>(base + MrRaw0 + 7 + b * 13)] = ch(std::string(names[b]) + " mode (ref.)", {"Compress", "No compression", "Mute", "Off"}, 0);
      if (k == 12) ps[static_cast<size_t>(base + MrRaw0 + 7 + b * 13 + 12)] = ch(std::string(names[b]) + " detector (ref.)", {"Peak", "RMS"}, 0);
    }
  ps[static_cast<size_t>(base + MrSolo)] = tog("Solo (ref.)", 0);
  ps[static_cast<size_t>(base + MrTarget)] = ch("Selected band (ref.)", {"Low", "Mid", "High", "Master"}, 0);
  ps[static_cast<size_t>(base + MrMasterMid)] = tog("Mid on whole input (ref.)", 0);
  ps[static_cast<size_t>(base + MrSafetyOff)] = tog("No ceiling safety (ref.)", 0);
  ps[static_cast<size_t>(base + MrFir)] = tog("Linear-phase split, legacy (ref.)", 0);
  ps[static_cast<size_t>(base + MrLin)] = tog("Linear-phase split (ref.)", 0);
  ps[static_cast<size_t>(base + MrLinQuality)] = ch("Linear-phase quality (ref.)", {"Lowest", "Low", "Normal", "High", "Higher", "Highest"}, 2);
  ps[static_cast<size_t>(base + MrLinSpeed)] = ch("Linear-phase change speed (ref.)", {"Normal", "Fast", "Faster", "Ultra"}, 0);
  ps[static_cast<size_t>(base + MrOversample)] = ch("Oversampling (ref.)", {"Off", "2x", "4x", "8x"}, 0);
  ps[static_cast<size_t>(base + MrRevision)] = ch("Engine revision (ref.)", {"Before K-8", "Current"}, 1);
  for (int b = 0; b < kMsBands; ++b)
    for (int i = 0; i < kMsCurvePts; ++i)
      ps[static_cast<size_t>(base + MrPtType0 + b * kMsCurvePts + i)] = ch(std::string(names[b]) + " point type (ref.)",
                                                                       {"Single", "Double", "Hold", "Stairs", "Smooth stairs", "Pulse", "Wave", "Single 2", "Double 2",
                                                                        "Half sine", "Smooth", "Single 3", "Double 3"},
                                                                       0);
}

void addMaster(std::vector<PluginInfo>& v) {
  PluginInfo p{"gl.master", "Crest", "Dynamics", PluginKind::Effect, {}, false, {}};
  p.params.resize(kMsTotal);
  addMaxRef(p.params, MsRef0);
  p.params[MsLowFreq] = lg("Low / mid split", "Hz", 40, 1000, 160);
  p.params[MsHighFreq] = lg("Mid / high split", "Hz", 800, 16000, 3500);
  p.params[MsLowSlope] = ch("Low split slope", {"6 dB", "12 dB", "24 dB"}, 2);
  p.params[MsHighSlope] = ch("High split slope", {"6 dB", "12 dB", "24 dB"}, 2);
  p.params[MsLookahead] = lin("Look-ahead", "ms", 0, 10, 2);
  p.params[MsBandMix] = lin("Band mix", "%", 0, 1, 1);
  p.params[MsLowCut] = lg("Low cut", "Hz", 10, 300, 10);
  p.params[MsSolo] = ch("Solo", {"Off", "Low", "Mid", "High"}, 0);
  p.params[MsOversample] = ch("Oversampling", kOs, 1);
  static const char* names[kMsBands] = {"Low", "Mid", "High", "Master"};
  for (int b = 0; b < kMsBands; ++b) {
    std::string n = names[b];
    bool m = b == 3;
    p.params[msParam(b, MbMode)] = ch(n + " mode", {"Bypass", "Active", "Mute", "No compression", "Merged"}, 1);
    p.params[msParam(b, MbPre)] = lin(n + " pre gain", "dB", -24, 24, 0);
    p.params[msParam(b, MbPost)] = lin(n + " post gain", "dB", -24, 24, 0);
    p.params[msParam(b, MbAttack)] = lg(n + " attack", "ms", 0.1, 300, m ? 2 : 10);
    p.params[msParam(b, MbRelease)] = lg(n + " release", "ms", 5, 3000, m ? 120 : 180);
    p.params[msParam(b, MbThreshHi)] = lin(n + " threshold", "dB", -60, 0, m ? -3 : -14);
    p.params[msParam(b, MbRatioHi)] = lg(n + " ratio", "x", 1, 30, m ? 10 : 2);
    p.params[msParam(b, MbKnee)] = lin(n + " knee", "dB", 0, 24, 6);
    p.params[msParam(b, MbThreshLo)] = lin(n + " low threshold", "dB", -80, 0, -60);
    p.params[msParam(b, MbRatioLo)] = lg(n + " below ratio", "x", 0.25, 8, 1);
    p.params[msParam(b, MbGate)] = lin(n + " gate", "dB", -90, -20, -90);
    p.params[msParam(b, MbSatThresh)] = lin(n + " saturation", "dB", -24, 0, m ? -1.5 : 0);
    p.params[msParam(b, MbSatCeil)] = lin(n + " ceiling", "dB", -24, 12, m ? -0.1 : 6);
    p.params[msParam(b, MbStereo)] = lin(n + " stereo", "%", -1, 1, 0);
    p.params[msParam(b, MbWindow)] = lin(n + " RMS window", "ms", 0, 100, 0);
    // κ2 extension block (reference maximizer features).
    p.params[msExt(b, MxRelease2)] = lin(n + " release 2", "ms", 0, 2000, 0);
    p.params[msExt(b, MxAtkCurve)] = ch(n + " attack curve", {"1", "2", "3", "4", "5", "6", "7", "8"}, 1);
    p.params[msExt(b, MxRelCurve)] = ch(n + " release curve", {"1", "2", "3", "4", "5", "6", "7", "8"}, 2);
    p.params[msExt(b, MxEnvMode)] = ch(n + " detector", {"Peak window", "RMS window"}, 1);
    p.params[msExt(b, MxSatMode)] = ch(n + " saturation mode", {"Off", "A", "B"}, 1);
    p.params[msExt(b, MxCurveMode)] = ch(n + " engine", {"Parametric", "Drawn curve"}, 0);
    p.params[msExt(b, MxPoints)] = lin(n + " curve points", "", 2, kMsCurvePts, 3);
    const double defX[kMsCurvePts] = {0, 0.5, 1, 1, 1, 1, 1, 1}, defY[kMsCurvePts] = {0, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5};
    for (int k = 0; k < kMsCurvePts; ++k) {
      std::string pn = n + " point " + std::to_string(k + 1);
      p.params[msExt(b, MxPt0 + k * 3)] = lin(pn + " x", "", 0, 1, defX[k]);
      p.params[msExt(b, MxPt0 + k * 3 + 1)] = lin(pn + " y", "", 0, 1, defY[k]);
      p.params[msExt(b, MxPt0 + k * 3 + 2)] = lin(pn + " tension", "", -1, 1, 0);
    }
  }
  // K-S: new instances run the reference engine; older states keep the engine and laws they were saved with.
  p.params[MsRef0 + MrModel].def = 1;
  p.params[MsRef0 + MrTarget].def = 3;
  p.legacyModelParam = MsRef0 + MrModel;
  p.legacyDefaults.push_back({MsRef0 + MrRevision, 0.f});
  p.defaultData = kMsMoveLawWord;  // K-46: new instances move as the reference does
  // Presets (Gridline's own settings, on the stored words of the reference engine).
  auto W = [](int b, int tag) { return MsRef0 + MrRaw0 + maxref::rawIndex(b, tag); };
  auto dbX = [](double db) { return static_cast<float>(std::log(2.0 * std::pow(10.0, db / 20.0) + 1.0) / std::log(9.0)); };
  auto gainWord = [](double db) { return static_cast<float>(std::round(1000.0 * std::log(6.0 * std::pow(10.0, db / 20.0) + 1.0) / std::log(7.0))); };
  auto timeWord = [](double ms) { return static_cast<float>(std::round(1e4 * std::log(ms / 2.0 + 1.0) / std::log(501.0))); };
  auto setCurve = [&](Vals& v, int b, std::vector<std::array<float, 3>> pts) {
    v.push_back({msExt(b, MxPoints), static_cast<float>(pts.size())});
    for (size_t k = 0; k < pts.size(); ++k) {
      const int i = static_cast<int>(k);
      v.push_back({msExt(b, MxPt0 + i * 3), pts[k][0]}), v.push_back({msExt(b, MxPt0 + i * 3 + 1), pts[k][1]}), v.push_back({msExt(b, MxPt0 + i * 3 + 2), pts[k][2]});
    }
  };
  // A knee at thr dB, then ratio:1 up to the top of the curve (+12 dB in).
  auto knee = [&](double thr, double ratio, float tension = 0) {
    return std::vector<std::array<float, 3>>{{0.f, 0.f, 0.f}, {dbX(thr), dbX(thr), 0.f}, {1.f, dbX(thr + (12.0 - thr) / ratio), tension}};
  };
  Vals glue, loud, deEss, lift, tight, soft;
  for (int b = 0; b < 3; ++b) {
    setCurve(glue, b, knee(-18, 2));
    glue.push_back({W(b, maxref::TAtt), timeWord(15)}), glue.push_back({W(b, maxref::TRel), timeWord(100)});
    setCurve(loud, b, knee(-14, 3));
    loud.push_back({W(b, maxref::TPre), gainWord(3)}), loud.push_back({W(b, maxref::TAtt), timeWord(8)});
    setCurve(lift, b, {{0.f, 0.f, 0.f}, {dbX(-70), dbX(-70), 0.f}, {dbX(-42), dbX(-30), 0.f}, {dbX(-6), dbX(-6), 0.f}, {0.5f, 0.5f, 0.f}, {1.f, 0.5f, 0.f}});
    setCurve(soft, b, {{0.f, 0.f, 0.f}, {0.38f, 0.38f, 0.f}, {0.62f, 0.47f, 0.3f}, {1.f, 0.5f, 0.f}});
    soft.push_back({W(b, maxref::TPre), gainWord(3)});
  }
  loud.push_back({W(3, maxref::TPre), gainWord(4)}), loud.push_back({W(3, maxref::TSatThr), 300.f});
  deEss.push_back({MsRef0 + MrRaw0 + 2, static_cast<float>(std::round(std::log2(5500.0 / 30.0) / 0.000138227748))});
  deEss.push_back({W(0, maxref::TMode), 1.f}), deEss.push_back({W(1, maxref::TMode), 1.f}), deEss.push_back({W(3, maxref::TMode), 1.f});
  setCurve(deEss, 2, knee(-32, 8));
  deEss.push_back({W(2, maxref::TAtt), timeWord(0.5)}), deEss.push_back({W(2, maxref::TRel), timeWord(30)});
  deEss.push_back({MsRef0 + MrTarget, 2.f});
  tight.push_back({MsRef0 + MrRaw0 + 6, static_cast<float>(std::round(16384.0 * std::log2(30.0 / 5.0)))});
  setCurve(tight, 0, {{0.f, 0.f, 0.f}, {dbX(-58), 0.f, 0.f}, {dbX(-50), dbX(-50), 0.f}, {dbX(-24), dbX(-24), 0.f}, {1.f, dbX(-24 + 36.0 / 5.0), 0.f}});
  tight.push_back({W(0, maxref::TAtt), timeWord(25)}), tight.push_back({W(0, maxref::TSep), -1000.f});
  tight.push_back({MsRef0 + MrTarget, 0.f});
  // K-481: master post gain levels the presets against their input.
  glue.push_back({W(3, maxref::TPost), gainWord(2.5)}), tight.push_back({W(3, maxref::TPost), gainWord(2)});
  soft.push_back({W(3, maxref::TPost), gainWord(-1.5)});
  p.presets = {{"Gentle glue", glue}, {"Loud master", loud}, {"De-esser", deEss}, {"Upward lift", lift}, {"Tight low end", tight}, {"Soft multiband glue", soft}};
  // K-481 batch 15 (2026-12-15): ten more on the same three-band knee curves (target 16); the master post gain
  // levels each against its input.
  auto crest = [&](double thr, double ratio, double att, double rel, double pre, double post) {
    Vals v;
    for (int b = 0; b < 3; ++b) {
      setCurve(v, b, knee(thr, ratio));
      v.push_back({W(b, maxref::TAtt), timeWord(att)}), v.push_back({W(b, maxref::TRel), timeWord(rel)});
      if (pre != 0) v.push_back({W(b, maxref::TPre), gainWord(pre)});
    }
    v.push_back({W(3, maxref::TPost), gainWord(post)});
    return v;
  };
  p.presets.push_back({"Light master", crest(-12, 1.5, 20, 150, 0, 0.5f)});
  p.presets.push_back({"Slow glue", crest(-16, 2, 30, 300, 0, 1.5f)});
  p.presets.push_back({"Fast glue", crest(-16, 2, 5, 60, 0, 1.5f)});
  p.presets.push_back({"Drum crest", crest(-20, 4, 10, 80, 0, 5.44f)});
  p.presets.push_back({"Bass hold", crest(-22, 3, 25, 200, 0, 6.97f)});
  p.presets.push_back({"Vocal crest", crest(-24, 3, 3, 120, 0, 8.69f)});
  p.presets.push_back({"Heavy multiband", crest(-30, 8, 2, 60, 3, 16.02f)});
  p.presets.push_back({"Deep squeeze", crest(-30, 6, 1, 40, 0, 15.74f)});
  p.presets.push_back({"Breathing bands", crest(-28, 6, 5, 600, 0, 15.86f)});
  p.presets.push_back({"Even master", crest(-14, 2.5, 10, 200, 2, 0.f)});
  p.editorWidth = 980;  // Dusk Grid editor, 980 x 664
  p.ownTitleBand = true;
  v.push_back(p);
}

// ------------------------------------------------------------------ loudness
void addLoudness(std::vector<PluginInfo>& v) {
  PluginInfo p{"gl.emphasis", "Loudness", "Dynamics", PluginKind::Effect, {}, false, {}};
  p.params.resize(EmCount);
  p.params[EmInput] = lin("Input gain", "dB", 0, 24, 0);
  p.params[EmCeiling] = lin("Ceiling", "dB", -12, 0, -0.3);
  p.params[EmRelease] = lg("Release", "ms", 10, 1000, 120);
  p.params[EmCharacter] = ch("Character", {"Balanced", "Loud", "Punchy", "Smooth"}, 0);
  p.params[EmLowEmph] = lin("Low emphasis", "dB", -6, 6, 0);
  p.params[EmHighEmph] = lin("High emphasis", "dB", -6, 6, 0);
  p.params[EmClip] = lin("Clipper share", "%", 0, 1, 0.3);
  p.params[EmClipHard] = tog("Hard clip", 0);
  p.params[EmLink] = lin("Stereo link", "%", 0, 1, 1);
  p.params[EmStereoMode] = ch("Channels", {"L / R", "M / S"}, 0);
  p.params[EmDcBlock] = tog("DC block", 1);
  p.params[EmOversample] = ch("Oversampling", kOs, 1);
  p.params[EmLevelMatch] = tog("Level match", 0);
  p.params[EmDelta] = tog("Delta", 0);
  p.params[EmModel] = ch("Engine", {"Legacy", "Reference"}, 1);
  p.params[EmBypass] = tog("Bypass", 0);
  p.params[EmOrder] = ch("Envelope order", {"1", "2", "3", "4"}, 0);
  p.params[EmTruePeak] = tog("True peak", 0);
  p.params[EmMode] = ch("Mode", {"Versatile", "Loud", "Transient", "Steady"}, 0);
  p.params[EmAmount] = lin("Amount", "%", 0, 1, 1);
  p.params[EmCeilKnob] = lin("Ceiling", "", 0, 1, 0.9912f);  // gain (11^v - 1) / 10
  p.params[EmHardness] = ch("Hardness", {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"}, 7);
  p.params[EmOs5] = ch("Oversampling", {"Off", "2x", "4x", "8x", "16x"}, 2);
  p.params[EmLowLatency] = tog("Low latency", 0);
  p.params[EmInstant] = tog("Instant recovery", 1);
  p.legacyModelParam = EmModel;
  p.presets = {
      {"Transparent", {}},
      {"Push it", {{EmInput, 6.f}, {EmMode, 1.f}, {EmHardness, 8.f}, {EmTruePeak, 1.f}}},
      {"Snappy drums", {{EmMode, 2.f}, {EmAmount, 0.6f}, {EmHardness, 6.f}, {EmOs5, 0.f}}},
      {"Round clip", {{EmMode, 3.f}, {EmHardness, 4.f}, {EmInput, 3.f}, {EmOs5, 1.f}}},
      {"Wide bus", {{EmStereoMode, 1.f}, {EmLink, 0.7f}, {EmInput, 2.f}, {EmTruePeak, 1.f}}},
  };
  // K-481 batch 15 (2026-12-15): more modes and drive (target 16); the ceiling knob levels each against its input.
  p.presets.push_back({"Gentle lift", {{EmInput, 1.f}, {EmCeilKnob, 0.9912f}}});
  p.presets.push_back({"Mid side lift", {{EmStereoMode, 1.f}, {EmLink, 0.5f}, {EmInput, 1.5f}, {EmCeilKnob, 0.9912f}}});
  p.presets.push_back({"Drum loud", {{EmMode, 2.f}, {EmInput, 4.f}, {EmHardness, 7.f}, {EmCeilKnob, 0.836f}}});
  p.presets.push_back({"Transient keep", {{EmMode, 2.f}, {EmAmount, 0.5f}, {EmInput, 3.f}, {EmCeilKnob, 0.878f}}});
  p.presets.push_back({"Unlinked loud", {{EmLink, 0.f}, {EmInput, 2.5f}, {EmCeilKnob, 0.878f}}});
  p.presets.push_back({"Vocal forward", {{EmInput, 5.f}, {EmTruePeak, 1.f}, {EmCeilKnob, 0.797f}}});
  p.presets.push_back({"Bus loud", {{EmMode, 1.f}, {EmInput, 3.f}, {EmTruePeak, 1.f}, {EmCeilKnob, 0.9912f}}});
  p.presets.push_back({"Master steady", {{EmMode, 3.f}, {EmInput, 4.f}, {EmTruePeak, 1.f}, {EmCeilKnob, 0.9912f}}});
  p.presets.push_back({"Hard push", {{EmMode, 1.f}, {EmInput, 9.f}, {EmHardness, 9.f}, {EmCeilKnob, 0.701f}}});
  p.presets.push_back({"Soft push", {{EmMode, 3.f}, {EmInput, 8.f}, {EmHardness, 2.f}, {EmCeilKnob, 0.75f}}});
  p.presets.push_back({"Half amount loud", {{EmAmount, 0.5f}, {EmInput, 6.f}, {EmCeilKnob, 0.76f}}});
  p.editorWidth = 900;  // Dusk Grid editor, 900 x 540
  p.ownTitleBand = true;
  v.push_back(p);
}

// ------------------------------------------------------------------ enhance
void addEnhance(std::vector<PluginInfo>& v) {
  PluginInfo p{"gl.enhance", "Enhance", "Dynamics", PluginKind::Effect, {}, false, {}};
  p.params.resize(EnCount);
  p.params[EnAmount] = lin("Amount", "%", 0, 1, 0.6);
  p.params[EnMode] = ch("Voicing", {"A", "B", "C", "D"}, 0);
  p.params[EnCustom] = ch("Program", {"Built-in voicing", "Imported program", "Peak emphasis", "Reference program"}, 0);
  addMaxRef(p.params, EnRef0);
  // Embedded program: the Mastering Dynamics parameter block (same names, prefixed).
  for (const PluginInfo& m : v)
    if (m.type == "gl.master")
      for (size_t k = 0; k < m.params.size() && static_cast<int>(k) < kMsCount; ++k) {
        ParamDesc d = m.params[k];
        d.name = "Program: " + d.name;
        p.params[static_cast<size_t>(EnProg0) + k] = d;
      }
  p.legacyDefaults.push_back({EnRef0 + MrRevision, 0.f});  // K-S: older states keep the laws they were saved with
  p.params[EnPeakIn] = lin("Input gain", "dB", 0, 24, 0);
  p.params[EnPeakEmph] = lin("Emphasis", "%", 0, 1, 0.5);
  p.params[EnPeakSoft] = tog("Soft clipping", 0);
  p.params[EnPeakMatch] = tog("Level matching", 0);
  p.params[EnPeakOut] = lin("Output gain", "x", 0, 1, 1);
  p.params[EnPeakBypass] = tog("Bypass", 0);
  p.presets = {{"Default", {}},
               {"Subtle", {{EnAmount, 0.3f}}},
               {"Punch", {{EnMode, 1.f}, {EnAmount, 0.7f}}},
               {"Air", {{EnMode, 2.f}, {EnAmount, 0.6f}}},
               {"Dense", {{EnMode, 3.f}, {EnAmount, 0.8f}}}};
  // K-481 batch 15 (2026-12-15): more voicing strengths and the peak-emphasis program (target 16).
  p.presets.push_back({"Medium voicing", {{EnAmount, 0.45f}}});
  p.presets.push_back({"Light punch", {{EnMode, 1.f}, {EnAmount, 0.2f}}});
  p.presets.push_back({"Light air", {{EnMode, 2.f}, {EnAmount, 0.3f}}});
  p.presets.push_back({"Full air", {{EnMode, 2.f}, {EnAmount, 1.f}}});
  p.presets.push_back({"Light density", {{EnMode, 3.f}, {EnAmount, 0.4f}}});
  p.presets.push_back({"Full density", {{EnMode, 3.f}, {EnAmount, 1.f}}});
  p.presets.push_back({"Full voicing A", {{EnAmount, 0.75f}}});
  p.presets.push_back({"Air hint", {{EnMode, 2.f}, {EnAmount, 0.15f}}});
  p.presets.push_back({"Peak soft clip", {{EnCustom, 2.f}, {EnPeakIn, 6.f}, {EnPeakSoft, 1.f}, {EnPeakEmph, 0.6f}, {EnPeakMatch, 1.f}}});
  p.presets.push_back({"Dense touch", {{EnMode, 3.f}, {EnAmount, 0.2f}}});
  p.presets.push_back({"Peak drive", {{EnCustom, 2.f}, {EnPeakIn, 9.f}, {EnPeakSoft, 1.f}, {EnPeakOut, 0.42f}}});
  p.editorWidth = 560;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  v.push_back(p);
}

// ------------------------------------------------------------------ amp rack
void slotVals(Vals& out, int slot, int type, bool on, float mix = 1.f, std::vector<std::pair<int, float>> knobs = {}) {
  out.push_back({rkParam(slot, RsType), static_cast<float>(type)});
  out.push_back({rkParam(slot, RsOn), on ? 1.f : 0.f});
  out.push_back({rkParam(slot, RsMix), mix});
  for (int k = 0; k < kRackKnobs; ++k) out.push_back({rkParam(slot, RsK0 + k), static_cast<float>(rackKnobDefault(type, k))});
  for (auto& kv : knobs) out.push_back({rkParam(slot, RsK0 + kv.first), kv.second});
}

void addRack(std::vector<PluginInfo>& v) {
  PluginInfo p{"gl.amprack", "Pedal Rack", "Distortion", PluginKind::Effect, {}, false, {}};
  p.params.resize(kRkCount);
  p.params[RkInput] = lin("Input", "dB", -24, 24, 0);
  p.params[RkOutput] = lin("Output", "dB", -24, 24, 0);
  p.params[RkSoftClip] = tog("Soft clip output", 1);
  p.params[RkOversample] = ch("Oversampling", kOs, 1);
  std::vector<std::string> types;
  for (int t = 0; t < RmCount; ++t) types.push_back(rackModuleName(t));
  static const int defType[kRackSlots] = {RmOverdrive, RmAmp, RmEq, RmChorus, RmDelay, RmReverb};
  static const bool defOn[kRackSlots] = {true, true, true, false, false, true};
  for (int s = 0; s < kRackSlots; ++s) {
    std::string n = "Slot " + std::to_string(s + 1);
    p.params[rkParam(s, RsType)] = ch(n + " module", types, defType[s]);
    p.params[rkParam(s, RsOn)] = tog(n + " on", defOn[s] ? 1 : 0);
    for (int k = 0; k < kRackKnobs; ++k)
      p.params[rkParam(s, RsK0 + k)] = lin(n + " knob " + std::to_string(k + 1), "%", 0, 1, rackKnobDefault(defType[s], k));
    p.params[rkParam(s, RsMix)] = lin(n + " mix", "%", 0, 1, defType[s] == RmReverb ? 0.35 : 1);
  }
  Vals crunch, clean, fuzz, ambient, funk, surf;
  slotVals(crunch, 0, RmGate, true);
  slotVals(crunch, 1, RmOverdrive, true, 1, {{0, 0.65f}});
  slotVals(crunch, 2, RmAmp, true, 1, {{0, 0.6f}, {2, 0.6f}, {4, 0.6f}});
  slotVals(crunch, 3, RmEq, true);
  slotVals(crunch, 4, RmDelay, false);
  slotVals(crunch, 5, RmReverb, true, 0.25f);
  slotVals(clean, 0, RmCompressor, true);
  slotVals(clean, 1, RmAmp, true, 1, {{0, 0.15f}, {3, 0.6f}, {4, 0.3f}});
  slotVals(clean, 2, RmChorus, true, 0.6f);
  slotVals(clean, 3, RmEmpty, false);
  slotVals(clean, 4, RmDelay, true, 0.3f);
  slotVals(clean, 5, RmReverb, true, 0.3f);
  slotVals(fuzz, 0, RmGate, true, 1, {{0, 0.45f}});
  slotVals(fuzz, 1, RmFuzz, true, 1, {{0, 0.85f}});
  slotVals(fuzz, 2, RmAmp, true, 1, {{0, 0.7f}, {4, 0.7f}});
  slotVals(fuzz, 3, RmEq, true, 1, {{1, 0.65f}, {2, 0.35f}});
  slotVals(fuzz, 4, RmEmpty, false);
  slotVals(fuzz, 5, RmReverb, true, 0.2f);
  slotVals(ambient, 0, RmCompressor, true);
  slotVals(ambient, 1, RmOverdrive, true, 1, {{0, 0.3f}});
  slotVals(ambient, 2, RmAmp, true, 1, {{0, 0.35f}});
  slotVals(ambient, 3, RmPhaser, true, 0.5f);
  slotVals(ambient, 4, RmDelay, true, 0.45f, {{1, 0.55f}, {4, 1.f}});
  slotVals(ambient, 5, RmReverb, true, 0.5f, {{0, 0.85f}, {1, 0.7f}});
  slotVals(funk, 0, RmCompressor, true, 1, {{0, 0.5f}, {1, 0.5f}});
  slotVals(funk, 1, RmWah, true, 1, {{1, 0.7f}});
  slotVals(funk, 2, RmAmp, true, 1, {{0, 0.25f}, {3, 0.65f}});
  slotVals(funk, 3, RmEmpty, false);
  slotVals(funk, 4, RmEmpty, false);
  slotVals(funk, 5, RmReverb, true, 0.2f);
  slotVals(surf, 0, RmAmp, true, 1, {{0, 0.3f}, {3, 0.7f}, {4, 0.1f}});
  slotVals(surf, 1, RmTremolo, true, 1, {{0, 0.55f}, {1, 0.7f}});
  slotVals(surf, 2, RmEmpty, false);
  slotVals(surf, 3, RmEmpty, false);
  slotVals(surf, 4, RmDelay, true, 0.25f, {{0, 0.3f}});
  slotVals(surf, 5, RmReverb, true, 0.45f, {{0, 0.7f}, {2, 0.2f}});
  // J-35: module rack and pedal board reference blocks.
  p.params[RkModel] = ch("Rack model", {"Guitar rack", "Module rack", "Pedal board"}, 0);
  p.params[DrSoftClip] = tog("Soft clip output (modules)", 1);
  p.params[DrCount] = lin("Modules", "", 0, kDrModules, 0);
  for (int k = 0; k < kDrModules; ++k) p.params[DrSlot0 + k] = lin("Module " + std::to_string(k + 1) + " automation block", "", 0, 3, k);
  {
    static const char* mn[DmP0] = {"kind", "algorithm", "oversampling", "remove DC", "disabled", "filter type", "smoothing", "impulse", "chorus mode"};
    static const double mlo[DmP0] = {0, 0, 0, 0, 0, 0, 0, 0, 0}, mhi[DmP0] = {3, 17, 4, 1, 1, 22, 1, 58, 2}, mdef[DmP0] = {0, 0, 0, 0, 0, 0, 1, 0, 0};
    static const double plo[kDrParams] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 64, 1, 0, 0, 0, 1, 0, 0, -500, 0, -1000, 500, 0,
                                          0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1000, -1000, 0, 0, 0, 0, 0, -3000};
    static const double phi[kDrParams] = {10000, 10000, 10000, 10000, 10000, 1, 10000, 10000, 10000, 10000, 10000, 10000, 10000, 10000, 10000, 1,
                                          192, 10, 128, 128, 1, 127, 160, 1000, 500, 2000, 1000, 1100, 10000, 10000, 10000, 10000, 10000, 1,
                                          10000, 10000, 10000, 10000, 10000, 10000, 10000, 1000, 1000, 768, 6000, 6000, 6000, 6000, 3000};
    drack::ModuleState d;
    drack::moduleDefaults(d);
    for (int m = 0; m < kDrModules; ++m) {
      const std::string pre = "Module " + std::to_string(m + 1) + " ";
      for (int k = 0; k < DmP0; ++k) p.params[drParam(m, k)] = lin(pre + mn[k], "", mlo[k], mhi[k], mdef[k]);
      for (int k = 0; k < kDrParams; ++k) p.params[drParam(m, DmP0 + k)] = lin(pre + "p" + std::to_string(k), "", plo[k], phi[k], d.p[k]);
    }
  }
  {
    static const float pdef[50] = {0.5f, 0.5f, 0, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f,
                                   0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f,
                                   0.5f, 0.5f, 0.5f, 1, 1, 1, 1, 1, 0.5f, 1, 0, 0, 0, 0};
    // The reference's 50 stored values. 12, 38 and 44 are padding between its sections and 17, 22, 27, 32, 37
    // are the boxes' fifth knobs, which no pedal type has: the reference reads none of them (J-35 study), so
    // they are reserved, kept only for the FL round trip and hidden in the editor (ParamAudit: "never read").
    for (int k = 0; k < 50; ++k) {
      double hi = k == 11 ? 20 : (k >= 45 ? 11 : 1);
      p.params[PbValue0 + k] = lin("Board value " + std::to_string(k), "", k >= 45 ? -1 : 0, hi, pdef[k]);
    }
  }
  // K-481: the rack output levels each preset against its input.
  crunch.push_back({RkOutput, -16.f}), clean.push_back({RkOutput, -7.f}), fuzz.push_back({RkOutput, -14.5f});
  ambient.push_back({RkOutput, -11.5f}), funk.push_back({RkOutput, -7.5f}), surf.push_back({RkOutput, -8.5f});
  p.presets = {{"Crunch stack", crunch}, {"Clean shimmer", clean}, {"Fuzz wall", fuzz},
               {"Ambient lead", ambient}, {"Funk wah", funk},     {"Surf tremolo", surf}};
  // K-481 batch 13 (2026-12-15): fourteen more chains (target 20); the rack output levels each against its input.
  auto chain = [](std::initializer_list<std::function<void(Vals&, int)>> mods, float out) {
    Vals v;
    int slot = 0;
    for (const auto& m : mods) m(v, slot++);
    for (; slot < kRackSlots; ++slot) slotVals(v, slot, RmEmpty, false);
    v.push_back({RkOutput, out});
    return v;
  };
  p.presets.push_back({"Light amp", chain({[](Vals& v, int s) { slotVals(v, s, RmAmp, true, 1, {{0, 0.2f}}); }, [](Vals& v, int s) { slotVals(v, s, RmEq, true); }, [](Vals& v, int s) { slotVals(v, s, RmReverb, true, 0.2f); }}, -8.f)});
  p.presets.push_back({"Clean comp", chain({[](Vals& v, int s) { slotVals(v, s, RmCompressor, true); }, [](Vals& v, int s) { slotVals(v, s, RmAmp, true, 1, {{0, 0.1f}}); }, [](Vals& v, int s) { slotVals(v, s, RmReverb, true, 0.15f); }}, -8.f)});
  p.presets.push_back({"Drum crunch rack", chain({[](Vals& v, int s) { slotVals(v, s, RmCompressor, true, 1, {{0, 0.4f}, {1, 0.6f}}); }, [](Vals& v, int s) { slotVals(v, s, RmOverdrive, true, 1, {{0, 0.4f}}); }, [](Vals& v, int s) { slotVals(v, s, RmEq, true, 1, {{0, 0.6f}, {5, 0.6f}}); }}, -1.18f)});
  p.presets.push_back({"Bass amp", chain({[](Vals& v, int s) { slotVals(v, s, RmCompressor, true); }, [](Vals& v, int s) { slotVals(v, s, RmAmp, true, 1, {{0, 0.4f}, {1, 0.7f}, {3, 0.3f}, {4, 0.75f}}); }, [](Vals& v, int s) { slotVals(v, s, RmEq, true, 1, {{0, 0.6f}}); }}, -14.24f)});
  p.presets.push_back({"Bass fuzz octave", chain({[](Vals& v, int s) { slotVals(v, s, RmFuzz, true, 0.6f, {{0, 0.6f}, {3, 0.7f}}); }, [](Vals& v, int s) { slotVals(v, s, RmEq, true, 1, {{0, 0.65f}, {5, 0.4f}}); }}, 6.41f)});
  p.presets.push_back({"Vocal chorus amp", chain({[](Vals& v, int s) { slotVals(v, s, RmCompressor, true); }, [](Vals& v, int s) { slotVals(v, s, RmChorus, true, 0.4f); }, [](Vals& v, int s) { slotVals(v, s, RmReverb, true, 0.3f); }}, 1.23f)});
  p.presets.push_back({"Telephone rack", chain({[](Vals& v, int s) { slotVals(v, s, RmEq, true, 1, {{0, 0.f}, {1, 0.2f}, {3, 0.8f}, {5, 0.f}}); }, [](Vals& v, int s) { slotVals(v, s, RmOverdrive, true, 1, {{0, 0.3f}}); }}, -0.83f)});
  p.presets.push_back({"Bus warmth rack", chain({[](Vals& v, int s) { slotVals(v, s, RmOverdrive, true, 0.5f, {{0, 0.15f}}); }, [](Vals& v, int s) { slotVals(v, s, RmEq, true); }}, 0.54f)});
  p.presets.push_back({"Octave fuzz", chain({[](Vals& v, int s) { slotVals(v, s, RmFuzz, true, 1, {{0, 0.8f}, {3, 1.f}}); }, [](Vals& v, int s) { slotVals(v, s, RmAmp, true); }, [](Vals& v, int s) { slotVals(v, s, RmReverb, true, 0.2f); }}, -4.75f)});
  p.presets.push_back({"Phase wash", chain({[](Vals& v, int s) { slotVals(v, s, RmPhaser, true, 0.6f); }, [](Vals& v, int s) { slotVals(v, s, RmDelay, true, 0.4f); }, [](Vals& v, int s) { slotVals(v, s, RmReverb, true, 0.5f); }}, 3.14f)});
  p.presets.push_back({"Auto wah funk", chain({[](Vals& v, int s) { slotVals(v, s, RmWah, true, 1, {{1, 0.8f}}); }, [](Vals& v, int s) { slotVals(v, s, RmAmp, true, 1, {{0, 0.3f}}); }}, -11.27f)});
  p.presets.push_back({"Trem delay", chain({[](Vals& v, int s) { slotVals(v, s, RmTremolo, true, 1, {{0, 0.6f}, {1, 0.8f}}); }, [](Vals& v, int s) { slotVals(v, s, RmDelay, true, 0.35f); }, [](Vals& v, int s) { slotVals(v, s, RmReverb, true, 0.3f); }}, 6.25f)});
  p.presets.push_back({"Gated fuzz", chain({[](Vals& v, int s) { slotVals(v, s, RmGate, true, 1, {{0, 0.6f}}); }, [](Vals& v, int s) { slotVals(v, s, RmFuzz, true, 1, {{0, 0.9f}}); }, [](Vals& v, int s) { slotVals(v, s, RmAmp, true); }}, -13.50f)});
  p.presets.push_back({"Small box amp", chain({[](Vals& v, int s) { slotVals(v, s, RmAmp, true, 1, {{0, 0.5f}, {4, 1.f}}); }, [](Vals& v, int s) { slotVals(v, s, RmReverb, true, 0.15f); }}, -12.26f)});
  p.editorWidth = 1048;  // Dusk Grid editor, 1048 x 620
  p.ownTitleBand = true;
  v.push_back(p);
}

// ------------------------------------------------------------------ distortions
void addDistortions(std::vector<PluginInfo>& v) {
  {
    PluginInfo p{"gl.overdrive", "Overdrive", "Distortion", PluginKind::Effect, {}, false, {}};
    p.params.resize(OdCount);
    p.params[OdPreBand] = lin("Pre band", "%", 0, 1, 0);
    p.params[OdColor] = lin("Colour", "%", 0, 1, 0.5);
    p.params[OdPreAmp] = lin("Pre amp", "%", 0, 1, 0.3);
    p.params[OdBoost] = tog("x100 boost", 0);
    p.params[OdPostFilter] = lin("Post filter", "%", 0, 1, 0);
    p.params[OdPostGain] = lin("Post gain", "dB", -36, 6, -6);
    p.params[OdOversample] = ch("Oversampling", kOs, 1);
    p.params[OdModel] = ch("Engine", {"Legacy", "Reference"}, 1);
    p.params[OdPostGainK] = lin("Post gain", "%", 0, 1, 0.7);
    p.legacyModelParam = OdModel;
    p.presets = {{"Warm push", {}},
                 {"Bite", {{OdPreBand, 0.5f}, {OdPreAmp, 0.6f}, {OdPostGainK, 0.5f}}},
                 {"Fat and dark", {{OdPostFilter, 0.6f}, {OdColor, 0.75f}, {OdPreAmp, 0.5f}, {OdPostGainK, 0.48f}}},
                 {"Screamer", {{OdBoost, 1.f}, {OdPreAmp, 0.15f}, {OdPostFilter, 0.4f}, {OdPreBand, 0.35f}, {OdPostGainK, 0.39f}}},
                 {"Legacy tube", {{OdModel, 0.f}, {OdPreAmp, 0.45f}, {OdPostGain, -13.5f}}}};
    // K-481 batch 13 (2026-12-15): more across the effect categories (target 20).
    p.presets.push_back({"Light push", {{OdPreAmp, 0.1f}, {OdPostGainK, 0.805f}}});
    p.presets.push_back({"Clean boost tone", {{OdPreAmp, 0.05f}, {OdColor, 0.7f}, {OdPostGainK, 0.803f}}});
    p.presets.push_back({"Drum crunch", {{OdPreAmp, 0.6f}, {OdPreBand, 0.2f}, {OdPostGainK, 0.428f}}});
    p.presets.push_back({"Snare grit", {{OdPreAmp, 0.5f}, {OdPreBand, 0.7f}, {OdPostGainK, 0.6f}}});
    p.presets.push_back({"Bass warmth", {{OdPreAmp, 0.4f}, {OdColor, 0.2f}, {OdPostFilter, 0.5f}, {OdPostGainK, 0.6f}}});
    p.presets.push_back({"Bass growl", {{OdPreAmp, 0.7f}, {OdPreBand, 0.3f}, {OdColor, 0.3f}, {OdPostGainK, 0.393f}}});
    p.presets.push_back({"Vocal warmth", {{OdPreAmp, 0.25f}, {OdColor, 0.6f}, {OdPostFilter, 0.3f}, {OdPostGainK, 0.711f}}});
    p.presets.push_back({"Vocal bite", {{OdPreAmp, 0.4f}, {OdPreBand, 0.6f}, {OdPostGainK, 0.738f}}});
    p.presets.push_back({"Bus drive", {{OdPreAmp, 0.15f}, {OdColor, 0.5f}, {OdPostFilter, 0.2f}, {OdPostGainK, 0.794f}}});
    p.presets.push_back({"Full drive", {{OdPreAmp, 1.f}, {OdPostGainK, 0.335f}}});
    p.presets.push_back({"Dark full drive", {{OdPreAmp, 0.9f}, {OdPostFilter, 0.9f}, {OdColor, 0.8f}, {OdPostGainK, 0.382f}}});
    p.presets.push_back({"Bright full drive", {{OdPreAmp, 0.9f}, {OdPreBand, 0.9f}, {OdColor, 0.1f}, {OdPostGainK, 0.6f}}});
    p.presets.push_back({"Legacy crunch", {{OdModel, 0.f}, {OdPreAmp, 0.7f}, {OdPostGain, -18.f}}});
    p.presets.push_back({"Mid push", {{OdPreAmp, 0.5f}, {OdPreBand, 1.f}, {OdPostGainK, 0.773f}}});
    p.presets.push_back({"Dark drive", {{OdPreAmp, 0.6f}, {OdPostFilter, 1.f}, {OdPostGainK, 0.443f}}});
    p.editorWidth = 600;
    p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
    // K-2: new instances start at the reference plugin's defaults.
    setReferenceDefaults(p, {{OdPreAmp, 0}, {OdPostGain, 0}, {OdPostGainK, 1}});
    v.push_back(p);
  }
  {
    PluginInfo p{"gl.fastdist", "Clip Dist", "Distortion", PluginKind::Effect, {}, false, {}};
    p.params.resize(FdCount);
    p.params[FdPreAmp] = lin("Pre amp", "dB", -12, 24, 0);
    p.params[FdThreshold] = lin("Threshold", "%", 0.05, 1, 1);
    p.params[FdType] = ch("Type", {"A", "B"}, 0);  // reference A / B (legacy engine: clip / fold)
    p.params[FdMix] = lin("Mix", "%", 0, 1, 1);
    p.params[FdPost] = lin("Post gain", "dB", -24, 12, 0);
    p.params[FdPreK] = lin("Pre amp", "%", 0.5, 1.5, 1);
    p.params[FdDrive] = lin("Threshold", "", 1, 10, 10);
    p.params[FdMixK] = lin("Mix", "%", 0, 1, 1);
    p.params[FdPostK] = lin("Post gain", "%", 0, 1, 1);
    p.params[FdClassic] = tog("Reference engine", 1);
    p.presets = {{"Neutral", {{FdPostK, 0.665f}}},
                 {"Warm drive", {{FdPreK, 0.64f}, {FdDrive, 7.f}}},
                 {"Fuzz", {{FdPreK, 1.5f}, {FdType, 1.f}, {FdPostK, 0.52f}}},
                 {"Gentle squash", {{FdPreK, 1.4f}, {FdDrive, 3.f}, {FdMixK, 0.85f}, {FdPostK, 0.725f}}},
                 {"Light clip", {{FdClassic, 0.f}, {FdThreshold, 0.6f}, {FdPreAmp, 4.f}, {FdPost, -3.f}}},
                 {"Parallel grit", {{FdClassic, 0.f}, {FdMix, 0.4f}, {FdPreAmp, 15.f}, {FdThreshold, 0.2f}, {FdPost, -1.f}}}};
    // K-481 batch 13 (2026-12-15): more across the effect categories (target 20).
    p.presets.push_back({"Touch of clip", {{FdPreK, 0.8f}, {FdDrive, 9.f}, {FdMixK, 0.5f}, {FdPostK, 1.f}}});
    p.presets.push_back({"Soft pinch clip", {{FdPreK, 1.f}, {FdDrive, 8.f}, {FdMixK, 0.4f}, {FdPostK, 1.f}}});
    p.presets.push_back({"Kit clip", {{FdPreK, 1.3f}, {FdDrive, 5.f}, {FdPostK, 0.7f}}});
    p.presets.push_back({"Snappy fold", {{FdType, 1.f}, {FdPreK, 1.f}, {FdDrive, 6.f}, {FdMixK, 0.5f}, {FdPostK, 1.f}}});
    p.presets.push_back({"Bass clip", {{FdPreK, 1.2f}, {FdDrive, 6.f}, {FdMixK, 0.7f}, {FdPostK, 0.881f}}});
    p.presets.push_back({"Vocal edge", {{FdPreK, 0.9f}, {FdDrive, 7.f}, {FdMixK, 0.3f}, {FdPostK, 1.f}}});
    p.presets.push_back({"Bus clip", {{FdPreK, 1.1f}, {FdDrive, 9.f}, {FdPostK, 0.7f}}});
    p.presets.push_back({"Bus glue clip", {{FdPreK, 1.2f}, {FdDrive, 8.f}, {FdMixK, 0.6f}, {FdPostK, 0.897f}}});
    p.presets.push_back({"Hard fold", {{FdType, 1.f}, {FdPreK, 1.5f}, {FdDrive, 2.f}, {FdPostK, 0.7f}}});
    p.presets.push_back({"Fold grit", {{FdType, 1.f}, {FdPreK, 1.3f}, {FdDrive, 4.f}, {FdPostK, 0.7f}}});
    p.presets.push_back({"Brick clip", {{FdPreK, 1.5f}, {FdDrive, 1.f}, {FdPostK, 0.7f}}});
    p.presets.push_back({"Legacy fold", {{FdClassic, 0.f}, {FdType, 1.f}, {FdPreAmp, 10.f}, {FdThreshold, 0.4f}, {FdPost, -6.f}}});
    p.presets.push_back({"Legacy soft clip", {{FdClassic, 0.f}, {FdPreAmp, 6.f}, {FdThreshold, 0.8f}, {FdMix, 0.7f}, {FdPost, -3.f}}});
    p.presets.push_back({"Half fuzz", {{FdType, 1.f}, {FdPreK, 1.5f}, {FdMixK, 0.5f}, {FdPostK, 0.7f}}});
    p.editorWidth = 560;
    p.ownTitleBand = true;
    v.push_back(p);
  }
  {
    PluginInfo p{"gl.squeeze", "Pinch", "Distortion", PluginKind::Effect, {}, false, {}};
    p.params.resize(SqCount);
    p.params[SqGain] = lin("Gain", "dB", -24, 12, 0);
    p.params[SqMix] = lin("Mix", "%", 0, 1, 1);
    p.params[SqSquare] = lin("Squarize", "%", 0, 1, 0);
    p.params[SqSteps] = lg("Steps", "", 2, 4096, 4096);
    p.params[SqPunchAmount] = lin("Punch", "%", 0, 1, 0);
    p.params[SqPreserve] = lg("Preserve", "ms", 0.1, 40, 2);
    p.params[SqImpact] = lin("Impact", "ms", 0, 500, 0);
    p.params[SqRelation] = ch("Relation", {"Flip", "Skip", "Half", "Root"}, 0);
    p.params[SqRingFreq] = lg("Ring frequency", "Hz", 20, 5000, 440);
    p.params[SqRingAmount] = lin("Ring amount", "%", 0, 1, 0);
    p.params[SqRateDiv] = lin("Rate divide", "", 1, 32, 1);
    p.params[SqFilterOn] = tog("Filter", 0);
    p.params[SqFilterType] = ch("Filter type", {"Low pass", "High pass", "Band pass", "Notch", "Peak / LP-HP"}, 0);
    p.params[SqCutoff] = lg("Cutoff", "Hz", 40, 18000, 2000);
    p.params[SqResonance] = lin("Resonance", "%", 0, 1, 0.2);
    p.params[SqFilterPos] = ch("Filter position", {"Pre", "Post"}, 1);
    p.params[SqModel] = ch("Engine", {"Legacy", "Reference"}, 1);
    p.params[SqGainRef] = lin("Gain", "%", 0, 160.0 / 127.0, 1);
    p.params[SqStepsRef] = lg("Steps", "", 1, 32768, 32768);
    p.params[SqCutoffPos] = lin("Cutoff", "%", 0, 1, 0.5);
    p.params[SqImpactMs] = lin("Impact", "ms", 0, 1000, 0);
    p.params[SqPreserveMs] = lin("Preserve", "ms", 0, 1000, 0.117);
    p.params[SqAmountRef] = lin("Amount", "%", 0, 1, 0);
    p.legacyModelParam = SqModel;
    p.presets = {{"Clean", {}},
                 {"Step crunch", {{SqStepsRef, 24.f}, {SqMix, 0.85f}}},
                 {"Gate punch", {{SqImpactMs, 4.f}, {SqPreserveMs, 9.f}, {SqAmountRef, 0.1f}}},
                 {"Squeak", {{SqStepsRef, 6.f}, {SqFilterOn, 1.f}, {SqResonance, 0.7f}, {SqCutoffPos, 0.36f}, {SqMix, 0.5f}}},
                 {"Ring radio", {{SqModel, 0.f}, {SqRingAmount, 0.7f}, {SqRingFreq, 900.f}, {SqFilterOn, 1.f}, {SqFilterType, 2.f}, {SqCutoff, 1500.f}, {SqGain, 3.5f}}},
                 {"Low rate", {{SqModel, 0.f}, {SqRateDiv, 8.f}, {SqFilterOn, 1.f}, {SqCutoff, 3000.f}}}};
    // K-481 batch 13 (2026-12-15): more across the effect categories (target 20).
    p.presets.push_back({"Light steps", {{SqStepsRef, 96.f}, {SqMix, 0.35f}, {SqGainRef, 1.f}}});
    p.presets.push_back({"Faint grain", {{SqStepsRef, 160.f}, {SqMix, 0.5f}, {SqGainRef, 1.f}}});
    p.presets.push_back({"Punch gate", {{SqImpactMs, 10.f}, {SqPreserveMs, 20.f}, {SqAmountRef, 0.3f}, {SqGainRef, 1.f}}});
    p.presets.push_back({"Snap steps", {{SqStepsRef, 48.f}, {SqMix, 0.8f}, {SqGainRef, 1.f}}});
    p.presets.push_back({"Bass steps", {{SqStepsRef, 64.f}, {SqFilterOn, 1.f}, {SqCutoffPos, 0.3f}, {SqMix, 0.6f}, {SqGainRef, 1.f}}});
    p.presets.push_back({"Vocal fizz", {{SqStepsRef, 128.f}, {SqFilterOn, 1.f}, {SqFilterType, 2.f}, {SqCutoffPos, 0.6f}, {SqMix, 0.25f}, {SqGainRef, 1.26f}}});
    p.presets.push_back({"Bus grain", {{SqStepsRef, 64.f}, {SqMix, 0.2f}, {SqGainRef, 1.f}}});
    p.presets.push_back({"Eight steps", {{SqStepsRef, 8.f}, {SqGainRef, 1.f}}});
    p.presets.push_back({"Resonant squeak", {{SqStepsRef, 12.f}, {SqFilterOn, 1.f}, {SqResonance, 0.9f}, {SqCutoffPos, 0.5f}, {SqGainRef, 1.f}}});
    p.presets.push_back({"High pass steps", {{SqStepsRef, 16.f}, {SqFilterOn, 1.f}, {SqFilterType, 1.f}, {SqCutoffPos, 0.5f}, {SqMix, 0.35f}, {SqGainRef, 1.26f}}});
    p.presets.push_back({"Notch steps", {{SqStepsRef, 20.f}, {SqFilterOn, 1.f}, {SqFilterType, 3.f}, {SqCutoffPos, 0.45f}, {SqGainRef, 1.f}}});
    p.presets.push_back({"Legacy rate crush", {{SqModel, 0.f}, {SqRateDiv, 4.f}, {SqSteps, 64.f}, {SqGain, 0.f}}});
    p.presets.push_back({"Legacy ring", {{SqModel, 0.f}, {SqRingAmount, 0.5f}, {SqRingFreq, 220.f}, {SqGain, 4.2f}}});
    p.presets.push_back({"Peak steps", {{SqStepsRef, 32.f}, {SqFilterOn, 1.f}, {SqFilterType, 4.f}, {SqCutoffPos, 0.55f}, {SqMix, 0.6f}, {SqGainRef, 1.f}}});
    p.editorWidth = 652;
    p.ownTitleBand = true;
    // K-2: new instances start at the reference plugin's defaults.
    setReferenceDefaults(p, {{SqMix, 0.5}, {SqResonance, 0.5}, {SqFilterPos, 0}});
    v.push_back(p);
  }
}

// ------------------------------------------------------------------ effector
void addEffector(std::vector<PluginInfo>& v) {
  PluginInfo p{"gl.effector", "Multi FX", "Misc", PluginKind::Effect, {}, false, {}};
  p.params.resize(EfCount);
  std::vector<std::string> kinds;
  for (int k = 0; k < kEfKinds; ++k) kinds.push_back(effectorKindName(k));
  p.params[EfKind] = ch("Effect", kinds, 0);
  p.params[EfX] = lin("X", "%", 0, 1, 0.5);
  p.params[EfY] = lin("Y", "%", 0, 1, 0.5);
  p.params[EfModX] = lin("X modulation", "%", -1, 1, 0);
  p.params[EfModY] = lin("Y modulation", "%", -1, 1, 0);
  p.params[EfModShape] = ch("Mod shape", {"Sine", "Triangle", "Ramp", "Square", "Random", "Smooth"}, 0);
  p.params[EfModRate] = ch("Mod rate", {"1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars", "4 bars", "8 bars"}, 4);
  p.params[EfInput] = lin("Input", "dB", -24, 12, 0);
  p.params[EfOutput] = lin("Output", "dB", -24, 12, 0);
  p.params[EfMix] = lin("Wet", "%", 0, 1, 1);
  p.params[EfBypass] = tog("Bypass effect", 0);
  p.params[EfModel] = ch("Engine", {"Legacy", "Reference"}, 1);
  p.params[EfRawKind] = lin("Effect", "", 0, 1, 0);  // kind = round(11 v)
  p.params[EfRawBypass] = tog("Bypass effect", 0);
  p.params[EfRawMix] = lin("Wet", "%", 0, 1, 1);
  p.params[EfRawX] = lin("X", "%", 0, 1, 0.5);
  p.params[EfRawY] = lin("Y", "%", 0, 1, 0.5);
  p.params[EfRawRate] = lin("Mod rate", "", 0, 1, 0.125);  // choice = round(8 v): 1/8 .. 8 beats
  p.params[EfRawTempoRed] = lin("Tempo reduce", "%", 0, 1, 0);
  p.params[EfRawModX] = lin("X modulation", "%", 0, 1, 0.5);  // amount (2v - 1)|2v - 1|
  p.params[EfRawModY] = lin("Y modulation", "%", 0, 1, 0.5);
  p.params[EfRawShape] = lin("Mod shape", "", 0, 1, 0);  // round(2 v): sine, saw, square
  p.params[EfRawIn] = lin("Input", "%", 0, 1, 1);         // gain v²
  p.params[EfRawOut] = lin("Output", "%", 0, 1, 0.5);     // 10^(2.4 v - 1.2)
  p.legacyModelParam = EfModel;
  auto kd = [](int k) { return static_cast<float>(k / 11.0); };
  p.presets = {{"Grit", {{EfRawX, 0.62f}, {EfRawY, 0.35f}, {EfRawOut, 0.25f}}},
               {"Filter sweep", {{EfRawKind, kd(4)}, {EfRawX, 0.45f}, {EfRawY, 0.4f}, {EfRawModX, 0.9f}, {EfRawRate, 0.625f}, {EfRawOut, 0.57f}}},
               {"Phase drift", {{EfRawKind, kd(3)}, {EfRawY, 0.6f}, {EfRawModX, 0.85f}, {EfRawShape, 0.5f}, {EfRawRate, 0.75f}, {EfRawOut, 0.385f}}},
               {"Stutter quarter", {{EfRawKind, kd(9)}, {EfRawRate, 0.125f}, {EfRawOut, 0.406f}}},
               {"Vowel talk", {{EfRawKind, kd(10)}, {EfRawX, 0.3f}, {EfRawModX, 0.85f}, {EfRawRate, 0.5f}, {EfRawOut, 0.298f}}},
               {"Dub echo", {{EfRawKind, kd(5)}, {EfRawX, 0.75f}, {EfRawY, 0.35f}, {EfRawMix, 0.5f}, {EfRawRate, 0.375f}}},
               {"Lo-fi wobble", {{EfRawKind, kd(1)}, {EfRawX, 0.5f}, {EfRawY, 0.5f}, {EfRawOut, 0.5f}}},
               {"Flanger jet", {{EfRawKind, kd(2)}, {EfRawX, 0.4f}, {EfRawY, 0.6f}, {EfRawModX, 0.9f}, {EfRawRate, 0.625f}, {EfRawOut, 0.5f}}},
               {"Big room", {{EfRawKind, kd(6)}, {EfRawX, 0.7f}, {EfRawY, 0.5f}, {EfRawMix, 0.4f}, {EfRawOut, 0.5f}}},
               {"Tremolo eighths", {{EfRawKind, kd(11)}, {EfRawX, 0.5f}, {EfRawRate, 0.25f}, {EfRawOut, 0.54f}}}};
  p.editorWidth = 860;  // Dusk Grid editor, 860 x 512
  p.ownTitleBand = true;
  v.push_back(p);
}

// ------------------------------------------------------------------ transient split
void addTransplit(std::vector<PluginInfo>& v) {
  PluginInfo p{"gl.transplit", "Transient Split", "Dynamics", PluginKind::Effect, {}, false, {}};
  p.params.resize(TsCount);
  p.params[TsSplitFreq] = lg("Split", "Hz", 20, 16000, 20);
  p.params[TsBalance] = lin("Split balance", "%", -1, 1, 0);
  p.params[TsAttack] = lin("Transient level", "%", -1, 1, 0.3);
  p.params[TsAttackShape] = ch("Detection", {"Sharp", "Medium", "Soft"}, 1);
  p.params[TsRelease] = lin("Sustain level", "%", -1, 1, 0);
  p.params[TsReleaseShape] = ch("Release", {"Short", "Medium", "Long"}, 1);
  p.params[TsDrive] = lin("Drive", "%", 0, 1, 0);
  p.params[TsMix] = lin("Mix", "%", 0, 1, 1);
  p.params[TsGain] = lin("Gain", "dB", -18, 18, 0);
  p.params[TsSensitivity] = lin("Sensitivity", "%", 0, 1, 0.5);
  p.params[TsHold] = lin("Hold", "ms", 0, 50, 0);
  p.params[TsTransTilt] = lin("Transient tilt", "%", -1, 1, 0);
  p.params[TsSusTilt] = lin("Sustain tilt", "%", -1, 1, 0);
  const std::vector<std::string> fx = {"Saturate", "Bounce", "Diffuse", "Blur", "Echo", "Off"};
  for (int side = 0; side < 2; ++side) {
    const int o = side * kTsSlotStride;
    const std::string n = side ? "Sustain " : "Transient ";
    p.params[static_cast<size_t>(TsTransFx + o)] = ch(n + "effect", fx, TsFxOff);
    p.params[static_cast<size_t>(TsTransFxMix + o)] = lin(n + "effect mix", "%", 0, 1, 0.5);
    p.params[static_cast<size_t>(TsTransFxA + o)] = lin(n + "effect A", "%", 0, 1, 0.5);
    p.params[static_cast<size_t>(TsTransFxB + o)] = lin(n + "effect B", "%", 0, 1, 0.5);
  }
  p.params[TsLookahead] = tog("Look-ahead", 0);
  p.params[TsStereoLink] = tog("Stereo link", 1);
  p.params[TsTransOn] = tog("Transient on", 1);
  p.params[TsSusOn] = tog("Sustain on", 1);
  p.params[TsTransSync] = tog("Transient echo sync", 0);
  p.params[TsSusSync] = tog("Sustain echo sync", 0);
  {
    static const char* tn[42] = {"Sensitivity", "Hold", "Release", "Transient level", "Sustain level", "Transient tilt", "Sustain tilt",
                                 "T diffusion mix", "T diffusion depth", "T diffusion delay", "S diffusion mix", "S diffusion depth",
                                 "S diffusion delay", "T saturation mix", "T saturation drive", "T saturation warmth", "S saturation mix",
                                 "S saturation drive", "S saturation warmth", "T bounce mix", "T bounce amp curve", "T bounce time curve",
                                 "S bounce mix", "S bounce amp curve", "S bounce time curve", "T delay mix", "T delay time",
                                 "T delay synced time", "T delay feedback", "S delay mix", "S delay time", "S delay synced time",
                                 "S delay feedback", "Look-ahead", "Stereo link", "Detection mode", "Transient on", "Sustain on",
                                 "Transient effect", "Sustain effect", "T delay sync", "S delay sync"};
    for (int k = 0; k < 42; ++k) {
      ParamDesc d = lin(std::string("Ref ") + tn[k], "", kTsRawMin[k], kTsRawMax[k], kTsRawDef[k]);
      if (kTsRawMax[k] <= 5) {
        std::vector<std::string> c;
        if (k == 38 || k == 39) c = {"Saturation", "Bounce", "Diffusion", "Blur", "Delay", "Off"};
        else if (k == 35) c = {"Smooth", "Balanced", "Dense"};
        else c = {"Off", "On"};
        d = ch(std::string("Ref ") + tn[k], c, kTsRawDef[k]);
      }
      p.params[static_cast<size_t>(tsRaw(k))] = d;
    }
  }
  p.params[TsModel] = ch("Engine", {"Gridline", "Reference"}, 0);
  p.params[TsSendT] = lin("Transient send route", "", 0, 500, 0);
  p.params[TsSendS] = lin("Sustain send route", "", 0, 500, 0);
  p.params[TsScIn] = lin("Detection source", "", -1, 500, -1);
  p.sendParams = {TsSendT, TsSendS};
  p.routeModeParam = kRouteIndexAlways;
  p.sideInParam = TsScIn;
  p.legacyModelParam = TsModel;
  p.presets = {{"Snap", {{TsGain, -3.5f}}},
               {"Tighten tails", {{TsAttack, 0.1f}, {TsRelease, -0.6f}}},
               {"Soften hits", {{TsAttack, -0.5f}, {TsAttackShape, 2.f}, {TsGain, 2.f}}},
               {"Crisp highs", {{TsSplitFreq, 2000.f}, {TsBalance, 1.f}, {TsAttack, 0.6f}, {TsTransTilt, 0.4f}, {TsGain, -3.5f}}},
               {"Fat drums", {{TsGain, -8.f}, {TsAttack, 0.4f}, {TsRelease, 0.3f}, {TsSusFx, static_cast<float>(TsFxSaturate)}, {TsSusFxMix, 0.6f},
                              {TsSusFxA, 0.4f}, {TsReleaseShape, 2.f}}},
               {"Echo tails", {{TsAttack, 0.f}, {TsSusFx, static_cast<float>(TsFxEcho)}, {TsSusFxMix, 0.35f}, {TsSusFxA, 0.45f},
                               {TsSusFxB, 0.62f}, {TsSusSync, 1.f}}}};
  // K-481 batch 15 (2026-12-15): more across the effect categories (target 16).
  p.presets.push_back({"Gentle snap", {{TsAttack, 0.5f}, {TsGain, -5.15f}}});
  p.presets.push_back({"Soft tails", {{TsRelease, -0.3f}, {TsGain, -2.75f}}});
  p.presets.push_back({"Hard attack", {{TsAttack, 1.f}, {TsAttackShape, 0.f}, {TsGain, -9.63f}}});
  p.presets.push_back({"Room trim", {{TsRelease, -0.9f}, {TsReleaseShape, 0.f}, {TsGain, -3.00f}}});
  p.presets.push_back({"Low punch", {{TsSplitFreq, 200.f}, {TsBalance, -1.f}, {TsAttack, 0.7f}, {TsGain, 0.f}}});
  p.presets.push_back({"Bass pluck", {{TsSplitFreq, 300.f}, {TsBalance, -1.f}, {TsAttack, 0.5f}, {TsRelease, -0.3f}, {TsGain, 0.f}}});
  p.presets.push_back({"Vocal tame", {{TsAttack, -0.4f}, {TsSensitivity, 0.3f}, {TsGain, 0.f}}});
  p.presets.push_back({"Bus punch", {{TsAttack, 0.3f}, {TsMix, 0.5f}, {TsGain, -3.00f}}});
  p.presets.push_back({"All sustain", {{TsAttack, -1.f}, {TsRelease, 0.8f}, {TsGain, -6.06f}}});
  p.presets.push_back({"Driven hits", {{TsAttack, 0.6f}, {TsDrive, 0.6f}, {TsGain, -11.97f}}});
  p.editorWidth = 740;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark)
  v.push_back(p);
}

}  // namespace

namespace {
// J-45 Hit Looper (gl.hitloop).
void addHitLoop(std::vector<PluginInfo>& v) {
  PluginInfo p{"gl.hitloop", "Hit Repeater", "Delay & reverb", PluginKind::Effect, {}, false, {}};
  p.params.resize(HlCount);
  static const char* names[22] = {"Dry level", "Loop A level", "Loop B level", "Reverse chance", "Octave chance", "Octave up chance",
                                  "Spread / auto-pan", "Minimum length", "A / B ratio", "Hit sensitivity", "Bounce", "Hold loops",
                                  "Clear loops", "Length mode", "Bypass", "Retrigger A", "Retrigger B", "Retrigger A + B", "Fixed choices",
                                  "Tempo length", "Tempo trigger", "Skip chance"};
  static const std::vector<std::string> notes = {"1 bar", "1/2", "1/4", "1/8", "1/16", "1/32", "1/2 dot", "1/4 dot", "1/8 dot", "1/16 dot",
                                                 "1/32 dot", "1/2 tri", "1/4 tri", "1/8 tri", "1/16 tri", "1/32 tri", "1/5", "1/10", "1/20",
                                                 "1/40", "1/80"};
  for (int k = 0; k < 22; ++k) p.params[static_cast<size_t>(k)] = lin(names[k], "", kHlRawMin[k], kHlRawMax[k], kHlRawDef[k]);
  p.params[HlFreeze] = tog(names[HlFreeze], 0);
  p.params[HlFlush] = tog(names[HlFlush], 0);
  p.params[HlBypass] = tog(names[HlBypass], 0);
  p.params[HlUpdateA] = tog(names[HlUpdateA], 0);
  p.params[HlUpdateB] = tog(names[HlUpdateB], 0);
  p.params[HlUpdateAB] = tog(names[HlUpdateAB], 0);
  p.params[HlFixed] = ch(names[HlFixed], {"Random", "Fixed"}, 0);
  p.params[HlMode] = ch(names[HlMode], {"Hits", "Bounce", "Adapt", "Tempo"}, 0);
  p.params[HlTempoLength] = ch(names[HlTempoLength], notes, 0);
  std::vector<std::string> trig = notes;
  trig.push_back("Off");
  p.params[HlTempoTrigger] = ch(names[HlTempoTrigger], trig, 21);
  p.params[HlSource] = ch("Detect from", {"Left", "Right", "Both"}, 2);
  p.params[HlStereo] = ch("Capture", {"Mono", "Stereo"}, 1);
  p.params[HlFlushOnStop] = tog("Clear on stop", 1);
  p.params[HlLookahead] = tog("Look-ahead", 1);
  p.params[HlSendTo] = lin("Loops to route", "", 0, 500, 0);
  p.params[HlInput] = lin("Detection route", "", -1, 500, 0);
  p.sendParams = {HlSendTo};
  p.routeModeParam = kRouteIndexAlways;
  p.sideInParam = HlInput;
  // K-481 batch 2 (2026-12-12): Hit repeats a little under full level (it was 3 LU over its input), Backwards hits
  // keeps some dry signal and loop B (it was 6 LU under).
  p.presets = {{"Hit repeats", {{HlDry, 11000.f}, {HlLevelA, 11000.f}, {HlLevelB, 11000.f}}},
               {"Backwards hits", {{HlDry, 10500.f}, {HlReverse, 10000.f}, {HlSpread, 768.f}, {HlSensitivity, 1024.f},
                                   {HlMode, 3.f}, {HlFixed, 1.f}}},
               {"Octave scatter", {{HlDry, 0.f}, {HlOctave, 2000.f}, {HlOctaveUp, 5000.f}, {HlSpread, 1024.f}, {HlMode, 3.f},
                                   {HlTempoLength, 1.f}, {HlRatio, 0.f}}},
               {"Drifting echoes", {{HlLevelA, 8000.f}, {HlLevelB, 8000.f}, {HlReverse, 5000.f}, {HlOctave, 10000.f}, {HlMinLength, 2000.f},
                                    {HlRatio, 2.f}, {HlMode, 2.f}, {HlFixed, 1.f}}}};
  // K-481 batch 12 (2026-12-15): more across the effect categories (target 24).
  p.presets.push_back({"Faint repeats", {{HlDry, 12000.f}, {HlLevelA, 5000.f}, {HlLevelB, 5000.f}}});
  p.presets.push_back({"Light stutter", {{HlDry, 11500.f}, {HlLevelA, 7000.f}, {HlLevelB, 7000.f}, {HlMode, 3.f}, {HlTempoLength, 4.f}}});
  p.presets.push_back({"Eighth repeats", {{HlDry, 10500.f}, {HlLevelA, 10000.f}, {HlLevelB, 10000.f}, {HlMode, 3.f}, {HlTempoLength, 3.f}}});
  p.presets.push_back({"Quarter repeats", {{HlDry, 10500.f}, {HlLevelA, 10000.f}, {HlLevelB, 10000.f}, {HlMode, 3.f}, {HlTempoLength, 2.f}}});
  p.presets.push_back({"Triplet repeats", {{HlDry, 10500.f}, {HlLevelA, 10000.f}, {HlLevelB, 10000.f}, {HlMode, 3.f}, {HlTempoLength, 13.f}}});
  p.presets.push_back({"Dotted repeats", {{HlDry, 10500.f}, {HlLevelA, 10000.f}, {HlLevelB, 10000.f}, {HlMode, 3.f}, {HlTempoLength, 8.f}}});
  p.presets.push_back({"Half repeats", {{HlDry, 12800.f}, {HlLevelA, 10000.f}, {HlLevelB, 10000.f}, {HlMode, 3.f}, {HlTempoLength, 1.f}}});
  p.presets.push_back({"Snare stutter", {{HlDry, 12800.f}, {HlLevelA, 11500.f}, {HlLevelB, 11500.f}, {HlSensitivity, 800.f}, {HlMinLength, 100.f}}});
  p.presets.push_back({"Kick bounce", {{HlDry, 10500.f}, {HlLevelA, 10000.f}, {HlLevelB, 10000.f}, {HlMode, 1.f}, {HlBounce, 800.f}}});
  p.presets.push_back({"Sixteenth rolls", {{HlDry, 10500.f}, {HlLevelA, 10000.f}, {HlLevelB, 10000.f}, {HlMode, 3.f}, {HlTempoLength, 4.f}, {HlFixed, 1.f}, {HlRatio, 16.f}}});
  p.presets.push_back({"Vocal chops", {{HlDry, 12800.f}, {HlLevelA, 11500.f}, {HlLevelB, 11500.f}, {HlMode, 2.f}, {HlMinLength, 800.f}}});
  p.presets.push_back({"Reverse tails", {{HlDry, 11000.f}, {HlLevelA, 9000.f}, {HlLevelB, 9000.f}, {HlReverse, 6000.f}, {HlSpread, 800.f}}});
  p.presets.push_back({"Bass chops", {{HlDry, 11000.f}, {HlLevelA, 9000.f}, {HlLevelB, 9000.f}, {HlMode, 3.f}, {HlTempoLength, 2.f}, {HlSensitivity, 400.f}}});
  p.presets.push_back({"Octave rain", {{HlDry, 11500.f}, {HlLevelA, 10000.f}, {HlLevelB, 10000.f}, {HlOctaveUp, 7000.f}, {HlOctave, 3000.f}, {HlSpread, 1000.f}}});
  p.presets.push_back({"Skip glitch", {{HlDry, 12800.f}, {HlLevelA, 11500.f}, {HlLevelB, 11500.f}, {HlIgnore, 5000.f}, {HlMode, 3.f}, {HlTempoLength, 4.f}}});
  p.presets.push_back({"Down octave hits", {{HlDry, 12800.f}, {HlLevelA, 11500.f}, {HlLevelB, 11500.f}, {HlOctave, 8000.f}}});
  p.presets.push_back({"Full reverse", {{HlDry, 12800.f}, {HlLevelA, 11500.f}, {HlLevelB, 11500.f}, {HlReverse, 10000.f}, {HlFixed, 1.f}}});
  p.presets.push_back({"Mono capture", {{HlDry, 11000.f}, {HlLevelA, 10000.f}, {HlLevelB, 10000.f}, {HlStereo, 0.f}}});
  p.presets.push_back({"Wide auto-pan", {{HlDry, 11000.f}, {HlLevelA, 10000.f}, {HlLevelB, 10000.f}, {HlSpread, 1024.f}}});
  p.presets.push_back({"Long loops", {{HlDry, 12800.f}, {HlLevelA, 11500.f}, {HlLevelB, 11500.f}, {HlMinLength, 2000.f}, {HlMode, 2.f}}});
  p.editorWidth = 830;
  p.ownTitleBand = true;
  v.push_back(std::move(p));
}
}  // namespace

void appendInfos(std::vector<PluginInfo>& v) {
  addHitLoop(v);
  addMaster(v);
  addLoudness(v);
  addEnhance(v);
  addRack(v);
  addDistortions(v);
  addEffector(v);
  addTransplit(v);
  appendPocketInfo(v);
}

}  // namespace gl::packs::dynamics
