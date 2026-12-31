// Gridline — "synths" pack, J-22 group "dco": catalogue entries and factory
// presets of DCO Synth (gl.dcosynth), Warm Trio (gl.warmsynth) and FM Duo
// (gl.fmduo). Continuous controls keep the reference's 0..1 positions (shown
// as %); the editors and runtimes apply the value laws (see the *_dsp.cpp
// headers).
#include <string>
#include <vector>
#include "../Packs.h"
#include "dco.h"

namespace gl::packs::synths {

namespace {

using namespace dco;

ParamDesc pct(const std::string& n, double d) { return ParamDesc{n, "%", 0, 1, d, ParamKind::Continuous, ParamScale::Linear, {}}; }
ParamDesc lin(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc tog(const std::string& n, bool d) { return ParamDesc{n, "", 0, 1, d ? 1.0 : 0.0, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(const std::string& n, std::vector<std::string> c, int d) {
  const double hi = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, hi, static_cast<double>(d), ParamKind::Choice, ParamScale::Linear, std::move(c)};
}

// ------------------------------------------------------------ DCO Synth
// Defaults: the reference's own initial patch (one saw, gate VCA, open filter).
constexpr float kDcDefaults[151] = {
    0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 0.5f, 0, 0.5f, 0.33f,                              // 0..14
    1, 0, 1, 0.5f, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0,                                     // 15..29
    0, 0, 1, 1, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0,                                        // 30..44
    0, 0, 0.5f, 0.5369f, 0, 0, 0, 0, 0, 0.5f, 0, 0, 0, 0, 0,                            // 45..59
    0, 0, 0.5f, 0.5f, 0, 0, 0.5f, 0.5f, 0, 0, 0, 1, 0.6311f, 0.7504f, 0.5f,             // 60..74
    0, 0, 0, 0, 0, 0, 0, 0, 0.5f, 0, 0, 0.5f, 1, 0, 0,                                  // 75..89
    1, 0, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0, 0.5f, 0.5f, 0.5f, 0.5f,    // 90..104
    0.5f, 0.5f, 0.2376f, 0.5f, 0.7823f, 0, 0, 0.5f, 0.6072f, 0.5003f, 0.507f, 0.7498f, 0, 0.5f, 0,  // 105..119
    0.75f, 0, 0.2013f, 0.7865f, 0, 0.5231f, 0.5231f, 0.7762f, 0.382f, 0.2256f, 0.5231f, 0.8003f, 0.8003f,
    0.5231f, 0,                                                                         // 120..134
    0, 0, 0, 0, 0, 0.4977f, 0.4977f, 0.4977f, 0.4977f, 0.5f, 0, 0.8058f, 0.16f, 0.5023f, 1,  // 135..149
    0.5f};                                                                               // 150

}  // namespace

// Matrix sources in the reference's index order (choice = index + 1).
std::vector<std::string> dcoSourceNames() {
  return {"None",           "LFO 1 bi (tri)",  "LFO 2 bi",        "Env 1",          "Env 2",        "Velocity",
          "Rel. velocity",  "Mod X bi",        "Mod Y bi",        "Gate",           "Gate inverted", "LFO 1 bi (sine)",
          "LFO 1 uni",      "LFO 2 uni",       "Key bi",          "LFO 1 delayed",  "LFO 2 delayed", "LFO 1 sine delayed",
          "LFO 1 uni delayed", "LFO 2 uni delayed", "Alternate",  "Key uni",        "Random",        "Mod X uni",
          "Mod Y uni"};
}

PluginInfo dcoSynthInfo() {
  PluginInfo p{"gl.dcosynth", "DCO Synth", "Synth", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(DcCount);
  const std::vector<std::string> pwSrc = {"LFO", "Manual", "Env"};
  // Reference order (the classic engine of older states reads its own order).
  const std::vector<std::string> xShapes = {"Sine", "Triangle", "Pulse", "Noise", "DCO 1 out", "(osc out)"};
  const std::vector<std::string> lfo2Shapes = {"Triangle", "Ramp up", "Ramp down", "Sine", "Random", "Random glide"};
  auto def = [&](int i) { return static_cast<double>(kDcDefaults[i]); };
  auto P = [&](int i, const char* n) { q[static_cast<size_t>(i)] = pct(n, def(i)); };
  auto T = [&](int i, const char* n) { q[static_cast<size_t>(i)] = tog(n, def(i) >= 0.5); };
  auto C = [&](int i, const char* n, std::vector<std::string> c) {
    const int k = static_cast<int>(c.size());
    q[static_cast<size_t>(i)] = ch(n, std::move(c), static_cast<int>(def(i) * (k - 1) + 0.5));
  };
  P(DcLfo1ToDco1, "DCO 1 LFO 1");
  T(DcLfo1ToDco1Wide, "DCO 1 LFO 1 wide");
  P(DcLfo2ToDco1, "DCO 1 LFO 2");
  T(DcLfo2ToDco1Wide, "DCO 1 LFO 2 wide");
  P(DcEnv2ToDco1, "DCO 1 env 2");
  P(DcDco1Pw, "DCO 1 PW");
  C(DcDco1PwSrc, "DCO 1 PW source", pwSrc);
  T(DcDco1Pulse, "DCO 1 pulse");
  T(DcDco1Saw, "DCO 1 saw");
  T(DcDco1Sub, "DCO 1 sub");
  P(DcDco1SubLevel, "DCO 1 sub level");
  P(DcDco1SubPhase, "DCO 1 sub phase");
  T(DcDco2On, "DCO 2 on");
  P(DcDco2Semi, "DCO 2 semitones");
  P(DcDco2Detune, "DCO 2 detune");
  T(DcDco2Saw, "DCO 2 saw");
  T(DcDco2Sub, "DCO 2 sub");
  P(DcDco2SubLevel, "DCO 2 sub level");
  P(DcDco2SubPhase, "DCO 2 sub phase");
  P(DcDco2Pw, "DCO 2 PW");
  P(DcLfo1ToDco2, "DCO 2 LFO 1");
  T(DcLfo1ToDco2Wide, "DCO 2 LFO 1 wide");
  P(DcLfo2ToDco2, "DCO 2 LFO 2");
  T(DcLfo2ToDco2Wide, "DCO 2 LFO 2 wide");
  P(DcEnv2ToDco2, "DCO 2 env 2");
  C(DcDco2PwSrc, "DCO 2 PW source", pwSrc);
  T(DcDco2Pulse, "DCO 2 pulse");
  T(DcSync, "Hard sync");
  P(DcXmod12, "Cross mod 1>2");
  P(DcXmod21, "Cross mod 2>1");
  C(DcXmod12Shape, "Cross mod 1>2 shape", xShapes);
  C(DcXmod21Shape, "Cross mod 2>1 shape", xShapes);
  P(DcDco1Level, "DCO 1 level");
  P(DcDco2Level, "DCO 2 level");
  P(DcNoise, "Noise");
  P(DcAm, "DCO 1/2 AM");
  P(DcHpf, "High pass");
  P(DcCutoff, "Cutoff");
  P(DcReso, "Resonance");
  P(DcKeyFollow, "Key follow");
  C(DcSlope, "Slope", {"6 dB", "12 dB", "18 dB", "24 dB"});
  P(DcFilterFm, "Filter FM");
  C(DcFilterFmShape, "Filter FM source", xShapes);
  C(DcEnvPolarity, "Env polarity", {"Normal", "Inverted"});
  P(DcEnv1ToCut, "Env 1 > cutoff");
  P(DcLfo1ToCut, "LFO 1 > cutoff");
  P(DcLfo2ToCut, "LFO 2 > cutoff");
  C(DcVcaSrc, "VCA", {"Env 1", "Gate", "Env 2"});
  P(DcLfo1Rate, "LFO 1 rate");
  T(DcLfo1Sync, "LFO 1 tempo sync");
  P(DcLfo1Delay, "LFO 1 delay");
  C(DcLfo1Trig, "LFO 1 trigger", {"Free", "Key"});
  T(DcLfo1PhaseOn, "LFO 1 retrig phase");
  P(DcLfo1Phase, "LFO 1 phase");
  P(DcLfo2Rate, "LFO 2 rate");
  T(DcLfo2Sync, "LFO 2 tempo sync");
  P(DcLfo2Delay, "LFO 2 delay");
  C(DcLfo2Trig, "LFO 2 trigger", {"Free", "Key"});
  C(DcLfo2Shape, "LFO 2 shape", lfo2Shapes);
  T(DcLfo2PhaseOn, "LFO 2 retrig phase");
  P(DcLfo2Phase, "LFO 2 phase");
  const char* envN[8] = {"Env 1 attack", "Env 1 decay", "Env 1 sustain", "Env 1 release",
                         "Env 2 attack", "Env 2 decay", "Env 2 sustain", "Env 2 release"};
  for (int i = 0; i < 8; ++i) P(DcEnv1A + i, envN[i]);
  C(DcChorus, "Chorus", {"Off", "I", "II", "I+II"});
  P(DcChorusNoise, "Chorus noise");
  T(DcChorusGate, "Chorus noise gate");
  P(DcVolume, "Volume");
  P(DcVelVol, "Velocity > volume");
  P(DcPan, "Pan");
  T(DcMono, "Mono");
  T(DcLegato, "Legato");
  T(DcRetrig, "Retrigger envelopes");
  T(DcRelease, "Restart envelopes on release");
  C(DcPortaMode, "Portamento mode", {"Exponential", "Linear"});
  P(DcPorta, "Portamento");
  T(DcLfoTrigger, "LFO trigger");
  T(DcHold, "Hold");
  C(DcOctave, "Octave", {"-1", "0", "+1"});
  P(DcBend, "Bend range");
  T(DcArpOn, "Arpeggiator");
  P(DcArpRate, "Arp rate");
  T(DcArpSync, "Arp tempo sync");
  C(DcArpRange, "Arp range", {"1 oct", "2 oct", "3 oct"});
  C(DcArpMode, "Arp mode",
    {"Up", "Down", "Up & down", "Random 1", "Random 2", "Random 3", "As played up", "As played down", "As played up & down"});
  P(DcArpGate, "Arp gate");
  T(DcArpVariant, "Arp classic order");
  for (int r = 0; r < kDcMatrix; ++r) P(DcMxAmt1 + r, ("Matrix " + std::to_string(r + 1) + " amount").c_str());
  T(DcEqOn, "EQ");
  const char* eqN[9] = {"EQ low Q", "EQ mid Q", "EQ high Q", "EQ low gain", "EQ mid gain", "EQ high gain",
                        "EQ low freq", "EQ mid freq", "EQ high freq"};
  for (int i = 0; i < 9; ++i) P(DcEqQLo + i, eqN[i]);
  T(DcDlyOn, "Delay");
  T(DcDlySync, "Delay tempo sync");
  P(DcDlyInput, "Delay input");
  P(DcDlyTime, "Delay time");
  P(DcDlyRightTap, "Delay right tap");
  P(DcDlyFb, "Delay feedback");
  P(DcDlyFbCut, "Delay feedback cutoff");
  C(DcDlyFbType, "Delay feedback filter", {"Low pass", "High pass", "Band pass", "Off"});
  P(DcDlyStereo, "Delay stereo");
  P(DcDlyBlur, "Delay blur");
  P(DcDlyTone, "Delay tone");
  T(DcRevOn, "Reverb");
  const char* revN[12] = {"Reverb low cut", "Reverb high cut", "Reverb predelay", "Reverb predelay feedback",
                          "Reverb size", "Reverb diffusion", "Reverb decay", "Reverb damping",
                          "Reverb width", "Reverb dry", "Reverb early", "Reverb wet"};
  for (int i = 0; i < 12; ++i) P(DcRevLowCut + i, revN[i]);
  T(DcSatOn, "Saturation");
  P(DcSatAmount, "Saturation amount");
  C(DcSatPost, "Saturation position", {"Pre", "Post"});
  T(DcEnsOn, "Ensemble");
  const char* ensN[11] = {"Ensemble delay", "Ensemble feedback", "Ensemble rate", "Ensemble depth",
                          "Ensemble movement", "Ensemble movement rate", "", "Ensemble low pass",
                          "Ensemble high pass", "Ensemble mix", "Ensemble phase"};
  for (int i = 0; i < 11; ++i)
    if (i != 6) P(DcEnsDelay + i, ensN[i]);
  C(DcEnsLines, "Ensemble lines", {"2", "4"});
  P(DcXOffset, "X offset");
  P(DcYOffset, "Y offset");
  q[DcVcaSmooth] = tog("VCA smooth", false);
  q[DcSatHq] = tog("Saturation HQ", false);
  q[DcMasterTune] = pct("Master tune", 0.5);
  q[DcHpfOn] = tog("High pass on", true);
  std::vector<std::string> dst;
  dst.reserve(kDcDestCount);
  dst.push_back("None");
  for (int t = 0; t < kDcTags; ++t) dst.push_back(q[static_cast<size_t>(t)].name);
  dst.push_back("DCO 1 pitch");
  dst.push_back("DCO 2 pitch");
  for (int r = 0; r < kDcMatrix; ++r) {
    q[static_cast<size_t>(DcMxSrc1 + r)] = ch("Matrix " + std::to_string(r + 1) + " source", dcoSourceNames(), 0);
    q[static_cast<size_t>(DcMxDst1 + r)] = ch("Matrix " + std::to_string(r + 1) + " target", dst, 0);
  }
  q[DcPanel] = ch("Panel", {"Two DCO", "One DCO"}, PanelTwo);
  q[DcArpQuantize] = tog("Arp quantize first step", false);
  q[DcModel] = ch("Engine", {"Classic (J-22)", "Reference"}, 1);
  p.legacyModelParam = DcModel;
  q[DcOutLevel] = pct("Output level", 1);
  q[DcOutLevel].hidden = true;  // no control: Volume is the one to turn (this only keeps older songs at their level)
  p.legacyDefaults.push_back({DcOutLevel, static_cast<float>(kDcLevel079)});  // states saved until 0.7.9

  using V = std::vector<std::pair<int, float>>;
  p.presets = {
      {"Init", {}},
      {"Polar Strings",
       V{{DcDco1Pulse, 1}, {DcDco1Saw, 1}, {DcDco1Pw, 0.55f}, {DcDco1PwSrc, 0}, {DcDco2On, 1}, {DcDco2Saw, 1},
         {DcDco2Detune, 0.42f}, {DcCutoff, 0.62f}, {DcReso, 0.12f}, {DcEnv1ToCut, 0.18f}, {DcVcaSrc, 0},
         {DcEnv1A, 0.32f}, {DcEnv1D, 0.6f}, {DcEnv1S, 0.8f}, {DcEnv1R, 0.48f}, {DcChorus, 3}, {DcLfo1Rate, 0.42f},
         {DcRevOn, 1}, {DcRevWet, 0.42f}}},
      {"Rubber Bass",
       V{{DcDco1Pulse, 1}, {DcDco1Saw, 1}, {DcDco1Sub, 1}, {DcDco1SubLevel, 0.8f}, {DcCutoff, 0.28f}, {DcReso, 0.45f},
         {DcEnv1ToCut, 0.62f}, {DcVcaSrc, 0}, {DcEnv1A, 0}, {DcEnv1D, 0.5f}, {DcEnv1S, 0.15f}, {DcEnv1R, 0.18f},
         {DcMono, 1}, {DcLegato, 1}, {DcPorta, 0.12f}, {DcOctave, 1}, {DcEqOn, 0}}},  // K-481: an octave up (its sub sat at 16 Hz)
      {"Glass Sync Lead",
       V{{DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Semi, 0.62f}, {DcSync, 1}, {DcEnv2ToDco2, 0.78f}, {DcEnv2A, 0},
         {DcEnv2D, 0.45f}, {DcEnv2S, 0}, {DcDco1Level, 0.4f}, {DcCutoff, 0.8f}, {DcVcaSrc, 1}, {DcMono, 1},
         {DcPorta, 0.08f}, {DcDlyOn, 1}, {DcDlyInput, 0.35f}, {DcHpf, 0.05f}}},  // K-481: high pass (hard sync left a DC offset)
      {"Night Arp",
       V{{DcDco1Pulse, 1}, {DcDco1Saw, 0}, {DcDco1Pw, 0.3f}, {DcDco1PwSrc, 1}, {DcCutoff, 0.45f}, {DcReso, 0.35f},
         {DcEnv1ToCut, 0.5f}, {DcVcaSrc, 0}, {DcEnv1D, 0.3f}, {DcEnv1S, 0}, {DcArpOn, 1}, {DcArpMode, 2},
         {DcArpRange, 1}, {DcArpSync, 1}, {DcArpRate, 0.75f}, {DcChorus, 1}, {DcDlyOn, 1}}},
      {"Warm Pad One",
       V{{DcPanel, PanelOne}, {DcDco1Saw, 1}, {DcDco1Sub, 1}, {DcDco1SubLevel, 0.5f}, {DcCutoff, 0.5f},
         {DcEnv1ToCut, 0.2f}, {DcVcaSrc, 0}, {DcEnv1A, 0.45f}, {DcEnv1D, 0.6f}, {DcEnv1S, 0.7f}, {DcEnv1R, 0.55f},
         {DcChorus, 2}}},
  };
  {  // K-481 bank (2026-12-13): the rest of the 48. Volume is fitted to -13 LUFS on the category phrase.
    auto st = [](int semis) { return 0.5f + static_cast<float>(semis) / 96.f; };  // DCO 2 semitones: +-48 over 0..1
    auto A = [&](const char* n, V v) { p.presets.push_back({n, std::move(v)}); };
    const float hp = 0.05f;  // a light high pass on pulse-heavy sounds (the pulse can leave a DC offset)
    // Bass
    A("Sub Pulse Bass", V{{DcDco1Pulse, 1}, {DcDco1Saw, 0}, {DcDco1Pw, 0.5f}, {DcDco1PwSrc, 1}, {DcDco1Sub, 1}, {DcDco1SubLevel, 0.7f},
                          {DcCutoff, 0.6f}, {DcEnv1ToCut, 0.4f}, {DcVcaSrc, 0}, {DcEnv1D, 0.4f}, {DcEnv1S, 0.2f}, {DcEnv1R, 0.1f},
                          {DcMono, 1}, {DcHpf, hp}, {DcVolume, 0.933f}});
    A("Bouncy Bass", V{{DcDco1Saw, 1}, {DcCutoff, 0.66f}, {DcReso, 0.4f}, {DcEnv1ToCut, 0.7f}, {DcVcaSrc, 0}, {DcEnv1D, 0.5f},
                       {DcEnv1S, 0.45f}, {DcEnv1R, 0.1f}, {DcMono, 1}, {DcDco1Sub, 1}, {DcDco1SubLevel, 0.5f}, {DcVolume, 1}});
    A("Fat Two Bass", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Detune, 0.45f}, {DcCutoff, 0.63f}, {DcReso, 0.2f},
                        {DcEnv1ToCut, 0.45f}, {DcVcaSrc, 0}, {DcEnv1D, 0.45f}, {DcEnv1S, 0.3f}, {DcEnv1R, 0.12f}, {DcMono, 1}, {DcVolume, 0.99f}});
    A("Deep Glide", V{{DcDco1Saw, 1}, {DcDco1Sub, 1}, {DcDco1SubLevel, 0.6f}, {DcCutoff, 0.582f}, {DcEnv1ToCut, 0.3f}, {DcVcaSrc, 1},
                      {DcMono, 1}, {DcLegato, 1}, {DcPorta, 0.2f}, {DcVolume, 0.875f}});
    A("Octave Pulse Bass", V{{DcDco1Pulse, 1}, {DcDco1Saw, 0}, {DcDco1PwSrc, 1}, {DcDco1Pw, 0.35f}, {DcDco2On, 1}, {DcDco2Saw, 1},
                             {DcDco2Semi, st(-12)}, {DcDco2Detune, 0.35f}, {DcCutoff, 0.63f}, {DcEnv1ToCut, 0.5f}, {DcVcaSrc, 0},
                             {DcEnv1D, 0.35f}, {DcEnv1S, 0.15f}, {DcEnv1R, 0.1f}, {DcMono, 1}, {DcHpf, hp}, {DcVolume, 0.942f}});
    A("Resonant Bass", V{{DcDco1Saw, 1}, {DcCutoff, 0.65f}, {DcReso, 0.7f}, {DcEnv1ToCut, 0.55f}, {DcVcaSrc, 0}, {DcEnv1D, 0.5f},
                         {DcEnv1S, 0.5f}, {DcEnv1R, 0.1f}, {DcMono, 1}, {DcSatOn, 1}, {DcSatAmount, 0.3f}, {DcVolume, 0.98f}});
    A("Driven Bass", V{{DcDco1Saw, 1}, {DcDco1Sub, 1}, {DcDco1SubLevel, 0.5f}, {DcCutoff, 0.63f}, {DcReso, 0.3f}, {DcEnv1ToCut, 0.4f},
                       {DcVcaSrc, 0}, {DcEnv1D, 0.4f}, {DcEnv1S, 0.3f}, {DcEnv1R, 0.1f}, {DcMono, 1}, {DcSatOn, 1}, {DcSatAmount, 0.6f}, {DcVolume, 0.767f}});
    // Lead
    A("Smooth Lead", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Detune, 0.4f}, {DcCutoff, 0.78f}, {DcReso, 0.15f},
                       {DcVcaSrc, 1}, {DcMono, 1}, {DcPorta, 0.1f}, {DcLfo1ToDco1, 0.04f}, {DcLfo1ToDco2, 0.04f}, {DcLfo1Delay, 0.5f},
                       {DcDlyOn, 1}, {DcDlyInput, 0.3f}, {DcVolume, 0.759f}});
    A("Pulse Lead", V{{DcDco1Pulse, 1}, {DcDco1Saw, 0}, {DcDco1PwSrc, 0}, {DcDco1Pw, 0.4f}, {DcLfo1Rate, 0.45f}, {DcCutoff, 0.81f},
                      {DcVcaSrc, 1}, {DcMono, 1}, {DcHpf, hp}, {DcDlyOn, 1}, {DcDlyInput, 0.25f}, {DcVolume, 0.648f}});
    A("Fifths Lead", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Semi, st(7)}, {DcDco2Level, 0.7f}, {DcCutoff, 0.75f},
                       {DcReso, 0.2f}, {DcEnv1ToCut, 0.2f}, {DcVcaSrc, 0}, {DcEnv1S, 0.8f}, {DcMono, 1}, {DcPorta, 0.06f}, {DcVolume, 0.829f}});
    A("Cross Mod Lead", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Semi, st(12)}, {DcXmod12, 0.35f}, {DcXmod12Shape, 4},
                          {DcCutoff, 0.81f}, {DcVcaSrc, 1}, {DcMono, 1}, {DcHpf, hp}, {DcRevOn, 1}, {DcRevWet, 0.25f}, {DcVolume, 0.788f}});
    A("Whistle Lead", V{{DcDco1Saw, 0}, {DcDco1Pulse, 1}, {DcDco1PwSrc, 1}, {DcDco1Pw, 0.1f}, {DcCutoff, 0.72f}, {DcKeyFollow, 0.8f},
                        {DcVcaSrc, 0}, {DcEnv1A, 0.15f}, {DcEnv1S, 0.9f}, {DcEnv1R, 0.2f}, {DcMono, 1}, {DcHpf, hp},
                        {DcLfo1ToDco1, 0.03f}, {DcLfo1Delay, 0.4f}, {DcRevOn, 1}, {DcRevWet, 0.3f}, {DcVolume, 0.699f}});
    // Pad
    A("Chorus Pad", V{{DcDco1Saw, 1}, {DcDco1Pulse, 1}, {DcDco1PwSrc, 0}, {DcCutoff, 0.75f}, {DcVcaSrc, 0}, {DcEnv1A, 0.45f},
                      {DcEnv1D, 0.6f}, {DcEnv1S, 0.8f}, {DcEnv1R, 0.55f}, {DcChorus, 3}, {DcHpf, hp}, {DcVolume, 0.647f}});
    A("Dark Ensemble", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Detune, 0.4f}, {DcCutoff, 0.66f}, {DcReso, 0.15f},
                         {DcVcaSrc, 0}, {DcEnv1A, 0.5f}, {DcEnv1D, 0.6f}, {DcEnv1S, 0.85f}, {DcEnv1R, 0.6f}, {DcEnsOn, 1},
                         {DcRevOn, 1}, {DcRevWet, 0.35f}, {DcVolume, 0.774f}});
    A("Rising Pad", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Detune, 0.38f}, {DcCutoff, 0.6f}, {DcEnv1ToCut, 0.5f},
                      {DcVcaSrc, 0}, {DcEnv1A, 0.6f}, {DcEnv1D, 0.7f}, {DcEnv1S, 0.6f}, {DcEnv1R, 0.6f}, {DcChorus, 2},
                      {DcRevOn, 1}, {DcRevWet, 0.4f}, {DcVolume, 0.598f}});
    A("Fifth Pad", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Semi, st(7)}, {DcDco2Level, 0.6f}, {DcCutoff, 0.72f},
                     {DcVcaSrc, 0}, {DcEnv1A, 0.45f}, {DcEnv1S, 0.85f}, {DcEnv1R, 0.55f}, {DcChorus, 1}, {DcRevOn, 1}, {DcVolume, 0.644f}});
    A("Slow PWM Pad", V{{DcDco1Pulse, 1}, {DcDco1Saw, 0}, {DcDco1PwSrc, 0}, {DcLfo1Rate, 0.3f}, {DcDco2On, 1}, {DcDco2Pulse, 1},
                        {DcDco2Saw, 0}, {DcDco2PwSrc, 0}, {DcDco2Detune, 0.4f}, {DcCutoff, 0.75f}, {DcVcaSrc, 0}, {DcEnv1A, 0.5f},
                        {DcEnv1S, 0.85f}, {DcEnv1R, 0.6f}, {DcHpf, hp}, {DcChorus, 1}, {DcVolume, 0.477f}});
    A("Wide Wash", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Semi, st(12)}, {DcDco2Detune, 0.42f}, {DcCutoff, 0.78f},
                     {DcVcaSrc, 0}, {DcEnv1A, 0.55f}, {DcEnv1S, 0.9f}, {DcEnv1R, 0.65f}, {DcChorus, 3}, {DcDlyOn, 1},
                     {DcDlyInput, 0.3f}, {DcRevOn, 1}, {DcRevWet, 0.5f}, {DcVolume, 0.551f}});
    A("Noise Pad", V{{DcDco1Saw, 1}, {DcNoise, 0.25f}, {DcCutoff, 0.69f}, {DcReso, 0.3f}, {DcLfo2ToCut, 0.2f}, {DcLfo2Rate, 0.25f},
                     {DcVcaSrc, 0}, {DcEnv1A, 0.5f}, {DcEnv1S, 0.85f}, {DcEnv1R, 0.6f}, {DcChorus, 2}, {DcRevOn, 1}, {DcRevWet, 0.4f}, {DcVolume, 0.787f}});
    // Keys
    A("Poly Keys", V{{DcDco1Saw, 1}, {DcDco1Pulse, 1}, {DcDco1PwSrc, 1}, {DcDco1Pw, 0.3f}, {DcCutoff, 0.66f}, {DcEnv1ToCut, 0.35f},
                     {DcVcaSrc, 0}, {DcEnv1D, 0.55f}, {DcEnv1S, 0.3f}, {DcEnv1R, 0.3f}, {DcChorus, 1}, {DcHpf, hp}, {DcVolume, 0.705f}});
    A("Square Piano", V{{DcDco1Pulse, 1}, {DcDco1Saw, 0}, {DcDco1PwSrc, 1}, {DcDco1Pw, 0.5f}, {DcCutoff, 0.69f}, {DcEnv1ToCut, 0.3f},
                        {DcVcaSrc, 0}, {DcEnv1D, 0.6f}, {DcEnv1S, 0.1f}, {DcEnv1R, 0.35f}, {DcHpf, hp}, {DcVolume, 0.675f}});
    A("Organ Stack", V{{DcDco1Pulse, 1}, {DcDco1Saw, 0}, {DcDco1PwSrc, 1}, {DcDco1Pw, 0.5f}, {DcDco1Sub, 1}, {DcDco1SubLevel, 0.5f},
                       {DcDco2On, 1}, {DcDco2Pulse, 1}, {DcDco2Saw, 0}, {DcDco2PwSrc, 1}, {DcDco2Semi, st(12)}, {DcCutoff, 0.78f},
                       {DcVcaSrc, 1}, {DcChorus, 2}, {DcHpf, hp}, {DcVolume, 0.458f}});
    A("Bell Keys", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Semi, st(19)}, {DcDco2Level, 0.5f}, {DcCutoff, 0.78f},
                     {DcVcaSrc, 0}, {DcEnv1D, 0.6f}, {DcEnv1S, 0.15f}, {DcEnv1R, 0.4f}, {DcChorus, 1}, {DcVolume, 0.668f}});
    A("Funk Stab", V{{DcDco1Saw, 1}, {DcCutoff, 0.67f}, {DcReso, 0.45f}, {DcEnv1ToCut, 0.55f}, {DcVcaSrc, 0}, {DcEnv1D, 0.45f},
                     {DcEnv1S, 0.45f}, {DcEnv1R, 0.15f}, {DcVolume, 0.976f}});
    // Pluck
    A("Saw Pluck", V{{DcDco1Saw, 1}, {DcCutoff, 0.64f}, {DcEnv1ToCut, 0.6f}, {DcVcaSrc, 0}, {DcEnv1D, 0.35f}, {DcEnv1S, 0},
                     {DcEnv1R, 0.25f}, {DcVolume, 1}});
    A("Pulse Pluck", V{{DcDco1Pulse, 1}, {DcDco1Saw, 0}, {DcDco1PwSrc, 1}, {DcDco1Pw, 0.3f}, {DcCutoff, 0.63f}, {DcEnv1ToCut, 0.55f},
                       {DcVcaSrc, 0}, {DcEnv1D, 0.3f}, {DcEnv1S, 0}, {DcEnv1R, 0.25f}, {DcHpf, hp}, {DcDlyOn, 1}, {DcDlyInput, 0.3f}, {DcVolume, 0.924f}});
    A("Chorus Pluck", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Detune, 0.38f}, {DcCutoff, 0.618f}, {DcEnv1ToCut, 0.55f},
                        {DcVcaSrc, 0}, {DcEnv1D, 0.35f}, {DcEnv1S, 0}, {DcEnv1R, 0.3f}, {DcChorus, 3}, {DcVolume, 0.745f}});
    A("Resonant Drop", V{{DcDco1Saw, 1}, {DcCutoff, 0.65f}, {DcReso, 0.5f}, {DcEnv1ToCut, 0.6f}, {DcVcaSrc, 0}, {DcEnv1D, 0.45f},
                         {DcEnv1S, 0.35f}, {DcEnv1R, 0.2f}, {DcSatOn, 1}, {DcSatAmount, 0.4f}, {DcVolume, 0.865f}});
    A("Echo Pluck", V{{DcDco1Saw, 1}, {DcCutoff, 0.66f}, {DcEnv1ToCut, 0.5f}, {DcVcaSrc, 0}, {DcEnv1D, 0.32f}, {DcEnv1S, 0},
                      {DcEnv1R, 0.25f}, {DcDlyOn, 1}, {DcDlyInput, 0.45f}, {DcDlyFb, 0.55f}, {DcVolume, 1}});
    A("Soft Harp", V{{DcDco1Pulse, 1}, {DcDco1Saw, 0}, {DcDco1PwSrc, 1}, {DcDco1Pw, 0.5f}, {DcCutoff, 0.66f}, {DcEnv1ToCut, 0.3f},
                     {DcVcaSrc, 0}, {DcEnv1D, 0.55f}, {DcEnv1S, 0}, {DcEnv1R, 0.5f}, {DcHpf, hp}, {DcRevOn, 1}, {DcRevWet, 0.35f}, {DcVolume, 0.794f}});
    // Bell
    A("Sync Bell", V{{DcDco2On, 1}, {DcDco2Saw, 1}, {DcSync, 1}, {DcDco2Semi, st(24)}, {DcDco1Level, 0.3f}, {DcCutoff, 0.87f},
                     {DcVcaSrc, 0}, {DcEnv1D, 0.65f}, {DcEnv1S, 0}, {DcEnv1R, 0.55f}, {DcHpf, hp}, {DcRevOn, 1}, {DcRevWet, 0.3f}, {DcVolume, 0.724f}});
    A("Cross Bell", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Semi, st(17)}, {DcXmod21, 0.4f}, {DcXmod21Shape, 0},
                      {DcCutoff, 0.81f}, {DcVcaSrc, 0}, {DcEnv1D, 0.65f}, {DcEnv1S, 0}, {DcEnv1R, 0.55f}, {DcHpf, hp},
                      {DcDlyOn, 1}, {DcDlyInput, 0.25f}, {DcVolume, 0.669f}});
    A("AM Chime", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Semi, st(19)}, {DcAm, 0.6f}, {DcCutoff, 0.84f},
                    {DcVcaSrc, 0}, {DcEnv1D, 0.6f}, {DcEnv1S, 0}, {DcEnv1R, 0.5f}, {DcChorus, 1}, {DcRevOn, 1}, {DcVolume, 0.642f}});
    // Brass & Strings
    A("Brass Stab", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Detune, 0.38f}, {DcCutoff, 0.63f}, {DcEnv1ToCut, 0.5f},
                      {DcVcaSrc, 0}, {DcEnv1A, 0.12f}, {DcEnv1D, 0.45f}, {DcEnv1S, 0.55f}, {DcEnv1R, 0.25f}, {DcVolume, 0.643f}});
    A("Soft Strings", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Detune, 0.4f}, {DcCutoff, 0.72f}, {DcVcaSrc, 0},
                        {DcEnv1A, 0.35f}, {DcEnv1S, 0.85f}, {DcEnv1R, 0.45f}, {DcEnsOn, 1}, {DcVolume, 0.624f}});
    A("Slow Brass", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Detune, 0.36f}, {DcCutoff, 0.582f}, {DcEnv1ToCut, 0.45f},
                      {DcVcaSrc, 0}, {DcEnv1A, 0.35f}, {DcEnv1D, 0.6f}, {DcEnv1S, 0.6f}, {DcEnv1R, 0.35f}, {DcChorus, 1}, {DcVolume, 0.561f}});
    // Sequence
    A("Up Arp", V{{DcDco1Saw, 1}, {DcCutoff, 0.66f}, {DcEnv1ToCut, 0.4f}, {DcVcaSrc, 0}, {DcEnv1D, 0.3f}, {DcEnv1S, 0.1f},
                  {DcArpOn, 1}, {DcArpMode, 0}, {DcArpRange, 1}, {DcArpSync, 1}, {DcArpRate, 0.75f}, {DcDlyOn, 1}, {DcVolume, 0.942f}});
    A("Random Arp", V{{DcDco1Pulse, 1}, {DcDco1Saw, 0}, {DcDco1PwSrc, 1}, {DcDco1Pw, 0.4f}, {DcCutoff, 0.69f}, {DcReso, 0.3f},
                      {DcVcaSrc, 0}, {DcEnv1D, 0.3f}, {DcEnv1S, 0.2f}, {DcArpOn, 1}, {DcArpMode, 3}, {DcArpRange, 2},
                      {DcArpSync, 1}, {DcArpRate, 0.75f}, {DcHpf, hp}, {DcChorus, 1}, {DcVolume, 0.867f}});
    A("Gated Chords", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Detune, 0.4f}, {DcCutoff, 0.72f}, {DcVcaSrc, 0},
                        {DcEnv1D, 0.25f}, {DcEnv1S, 0}, {DcEnv1R, 0.1f}, {DcArpOn, 1}, {DcArpMode, 6}, {DcArpSync, 1},
                        {DcArpRate, 0.75f}, {DcArpGate, 0.5f}, {DcVolume, 0.932f}});
    // Texture
    A("Filter Drift", V{{DcDco1Saw, 1}, {DcDco2On, 1}, {DcDco2Saw, 1}, {DcDco2Detune, 0.45f}, {DcCutoff, 0.66f}, {DcReso, 0.4f},
                        {DcLfo2ToCut, 0.3f}, {DcLfo2Shape, 5}, {DcLfo2Rate, 0.35f}, {DcVcaSrc, 0}, {DcEnv1A, 0.5f}, {DcEnv1S, 0.9f},
                        {DcEnv1R, 0.6f}, {DcDlyOn, 1}, {DcDlyInput, 0.35f}, {DcRevOn, 1}, {DcRevWet, 0.4f}, {DcVolume, 0.782f}});
    A("Noise Breath", V{{DcDco1Saw, 0}, {DcNoise, 0.8f}, {DcCutoff, 0.72f}, {DcReso, 0.55f}, {DcKeyFollow, 0.7f}, {DcVcaSrc, 0},
                        {DcEnv1A, 0.45f}, {DcEnv1S, 0.8f}, {DcEnv1R, 0.55f}, {DcChorus, 3}, {DcRevOn, 1}, {DcRevWet, 0.45f}, {DcVolume, 0.873f}});
    // FX
    A("Pitch Sweep", V{{DcDco1Saw, 1}, {DcEnv2ToDco1, 0.8f}, {DcEnv2A, 0}, {DcEnv2D, 0.6f}, {DcEnv2S, 0}, {DcCutoff, 0.81f},
                       {DcVcaSrc, 0}, {DcEnv1D, 0.6f}, {DcEnv1S, 0.3f}, {DcEnv1R, 0.3f}, {DcDlyOn, 1}, {DcDlyInput, 0.4f}, {DcVolume, 1}});
  }
  p.editorWidth = 1080;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  // K-481 batch 2 (2026-12-12): each preset's level, fitted to -13 LUFS on its category phrase (true peak at
  // most -0.5 dBTP): replaces the preset's own value, or adds one.
  for (const auto& [name, level] : std::initializer_list<std::pair<const char*, float>>{
      {"Polar Strings", 0.6475f},
      {"Init", 0.7470f},
      {"Glass Sync Lead", 0.9825f},
      {"Night Arp", 0.8803f},
      {"Warm Pad One", 0.8901f},
      {"Rubber Bass", 1.0000f}})
    for (auto& pr : p.presets)
      if (pr.name == name) {
        bool set = false;
        for (auto& kv : pr.values)
          if (kv.first == DcVolume) kv.second = level, set = true;
        if (!set) pr.values.push_back({DcVolume, level});
      }
  return p;
}

// ------------------------------------------------------------ Warm Trio
PluginInfo warmSynthInfo() {
  PluginInfo p{"gl.warmsynth", "Warm Trio", "Synth", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(WmCount);
  for (int k = 0; k < 3; ++k) {
    const std::string o = "Osc " + std::to_string(k + 1) + " ";
    q[static_cast<size_t>(WmOsc1Level + 3 * k)] = pct(o + "level", 0.5);
    q[static_cast<size_t>(WmOsc1Lfo + 3 * k)] = pct(o + "LFO", 0.5);
    q[static_cast<size_t>(WmOsc1Env + 3 * k)] = pct(o + "env", 0.5);
    q[static_cast<size_t>(WmOsc1Pw + 3 * k)] = pct(o + "pulse width", 0.5);
    q[static_cast<size_t>(WmOsc1Coarse + 3 * k)] = lin(o + "coarse", "st", -24, 24, 0);
    q[static_cast<size_t>(WmOsc1Fine + 3 * k)] = pct(o + "fine", 0.5);
    q[static_cast<size_t>(WmOsc1On + k)] = tog(o + "on", k == 0);
    q[static_cast<size_t>(WmOsc1Oct1 + 3 * k)] = tog(o + "+1 octave", false);
    q[static_cast<size_t>(WmOsc1Oct2 + 3 * k)] = tog(o + "+2 octaves", false);
    q[static_cast<size_t>(WmOsc1Warm + 3 * k)] = tog(o + "warm", false);
    q[static_cast<size_t>(WmOsc1Shape + k)] = ch(o + "shape", {"Pulse", "Saw", "Triangle", "Noise", "Sine"}, WsSaw);
  }
  q[WmLfoDelay] = pct("LFO delay", 0);
  q[WmLfoRate] = pct("LFO rate", 0.5);
  q[WmCut] = pct("Cutoff", 0.5);
  q[WmEmph] = pct("Emphasis", 0);
  q[WmSvfEnv] = pct("Filter env", 0.5);
  q[WmSvfLfo] = pct("Filter LFO", 0.5);
  q[WmSvfHigh] = pct("Filter high", 0);
  q[WmSvfBand] = pct("Filter band", 0);
  q[WmAmpA] = pct("Attack", 0);
  q[WmAmpD] = pct("Decay", 0.5);
  q[WmAmpS] = pct("Sustain", 0.5);
  q[WmAmpR] = pct("Release", 10000.0 / 65535.0);
  q[WmVcaVel] = pct("Velocity", 1);
  q[WmSvfA] = pct("Filter attack", 0);
  q[WmSvfD] = pct("Filter decay", 0.5);
  q[WmSvfS] = pct("Filter sustain", 0.5);
  q[WmSvfR] = pct("Filter release", 10000.0 / 65535.0);
  q[WmSvfKb] = pct("Filter key track", 0);
  q[WmChorus] = tog("Chorus", false);
  q[WmRetrig] = tog("Retrigger", false);
  q[WmTrackAmp] = tog("Filter tracks amp", false);
  q[WmLfoOn] = tog("LFO", false);
  q[WmSvfOn] = tog("Filter", false);
  q[WmRing] = tog("Ring 1x2", false);
  q[WmLfoShape] = ch("LFO shape", {"Square", "Ramp", "Triangle", "Random"}, 2);
  using V = std::vector<std::pair<int, float>>;
  // K-481 batch 2 (2026-12-12): levels on the oscillators (Warm Trio has no master level), -13 to -15 LUFS on the
  // category phrase. The sine shape morphs towards sine^4 on the width knob (at 0.5 it is half sine^4, a DC
  // offset), so the presets' sines run at width 0; the pulse's centre on its width law is 0.48.
  p.presets = {
      {"Init", {{WmOsc1Level, 0.7f}}},
      {"Soft Brass",
       V{{WmOsc1Shape, WsSaw}, {WmOsc1Level, 0.35f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw}, {WmOsc2Fine, 0.53f}, {WmOsc2Level, 0.35f}, {WmSvfOn, 1},
         {WmCut, 0.3f}, {WmEmph, 0.25f}, {WmSvfEnv, 0.75f}, {WmSvfA, 0.12f}, {WmSvfD, 0.35f}, {WmSvfS, 0.4f},
         {WmAmpA, 0.08f}, {WmAmpS, 0.85f}, {WmChorus, 1}}},
      {"Hollow Organ",
       V{{WmOsc1Shape, WsTriangle}, {WmOsc1Oct1, 1}, {WmOsc1Oct2, 1}, {WmOsc2On, 1}, {WmOsc2Shape, WsSine}, {WmOsc2Coarse, 12},
         {WmOsc2Pw, 0.f}, {WmOsc1Level, 0.35f}, {WmOsc2Level, 0.35f}, {WmAmpS, 1}, {WmAmpD, 0.3f}, {WmChorus, 1}, {WmLfoOn, 1}, {WmOsc1Lfo, 0.53f}, {WmLfoRate, 0.75f}}},
      {"Ring Bell",
       V{{WmOsc1Shape, WsSine}, {WmOsc1Pw, 0.f}, {WmOsc1Level, 0.7f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSine}, {WmOsc2Pw, 0.f},
         {WmOsc2Level, 0.7f}, {WmOsc2Coarse, 19}, {WmRing, 1}, {WmAmpD, 0.62f},
         {WmAmpS, 0}, {WmAmpR, 0.4f}}},
      {"Warm Bass",
       V{{WmOsc1Shape, WsPulse}, {WmOsc1Pw, 0.48f}, {WmOsc1Warm, 1}, {WmOsc1Coarse, -12}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw},
         {WmOsc2Coarse, -12}, {WmOsc2Fine, 0.47f}, {WmSvfOn, 1}, {WmCut, 0.22f}, {WmEmph, 0.4f}, {WmSvfEnv, 0.8f},
         {WmSvfD, 0.3f}, {WmSvfS, 0.1f}, {WmAmpS, 0.9f}}},
  };
  // K-481 bank (2026-12-14): new presets by category. Levels sit on the oscillators (no master level), fitted to
  // -13 LUFS on the category phrase; sines run at width 0 (see above).
  const V filt = {{WmSvfOn, 1}};
  const auto cat = [](V a, const V& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
  };
  const std::vector<PluginInfo::Preset> more = {
      // Bass
      {"Velour Bass", cat(filt, V{{WmOsc1Shape, WsSaw}, {WmOsc1Coarse, -12}, {WmOsc1Level, 0.6837f}, {WmOsc2On, 1}, {WmOsc2Shape, WsPulse}, {WmOsc2Pw, 0.48f},
                                  {WmOsc2Coarse, -12}, {WmOsc2Level, 0.5698f}, {WmCut, 0.18f}, {WmEmph, 0.3f}, {WmSvfEnv, 0.75f}, {WmSvfD, 0.25f},
                                  {WmSvfS, 0.05f}, {WmAmpS, 1}, {WmAmpR, 0.12f}})},
      {"Low Sine", V{{WmOsc1Shape, WsSine}, {WmOsc1Pw, 0.f}, {WmOsc1Coarse, 0}, {WmOsc1Level, 0.7491f}, {WmOsc2On, 1}, {WmOsc2Shape, WsTriangle},
                       {WmOsc2Level, 0.2341f}, {WmAmpS, 1}, {WmAmpR, 0.1f}}},
      {"Warm Thud", cat(filt, V{{WmOsc1Shape, WsSaw}, {WmOsc1Pw, 0.3f}, {WmOsc1Warm, 0}, {WmOsc1Coarse, 0}, {WmOsc1Level, 0.8158f}, {WmCut, 0.12f},
                                 {WmEmph, 0.2f}, {WmSvfEnv, 0.85f}, {WmSvfD, 0.18f}, {WmSvfS, 0.f}, {WmAmpD, 0.35f}, {WmAmpS, 0.5f},
                                 {WmAmpR, 0.1f}})},
      {"Double Saw Low", cat(filt, V{{WmOsc1Shape, WsSaw}, {WmOsc1Coarse, 0}, {WmOsc1Level, 0.5312f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw},
                                    {WmOsc2Coarse, 0}, {WmOsc2Fine, 0.54f}, {WmOsc2Level, 0.5312f}, {WmCut, 0.3f}, {WmEmph, 0.2f},
                                    {WmSvfEnv, 0.65f}, {WmSvfD, 0.3f}, {WmSvfS, 0.3f}, {WmAmpS, 1}, {WmAmpR, 0.12f}})},
      {"Reso Drop", cat(filt, V{{WmOsc1Shape, WsSaw}, {WmOsc1Coarse, 0}, {WmOsc1Level, 0.6689f}, {WmCut, 0.15f}, {WmEmph, 0.45f}, {WmSvfEnv, 0.9f},
                                {WmSvfD, 0.22f}, {WmSvfS, 0.f}, {WmAmpS, 0.8f}, {WmAmpR, 0.1f}})},
      // Lead
      {"Silk Lead", V{{WmOsc1Shape, WsSaw}, {WmOsc1Level, 0.4825f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw}, {WmOsc2Fine, 0.53f}, {WmOsc2Level, 0.4825f},
                      {WmAmpS, 1}, {WmAmpR, 0.15f}, {WmLfoOn, 1}, {WmLfoDelay, 0.4f}, {WmLfoRate, 0.6f}, {WmOsc1Lfo, 0.52f}, {WmOsc2Lfo, 0.52f}}},
      {"Tri Whistle", V{{WmOsc1Shape, WsTriangle}, {WmOsc1Pw, 0.48f}, {WmOsc1Oct1, 1}, {WmOsc1Level, 0.5774f}, {WmAmpS, 1}, {WmAmpA, 0.15f},
                          {WmAmpR, 0.2f}, {WmLfoOn, 1}, {WmLfoRate, 0.62f}, {WmOsc1Lfo, 0.52f}}},
      {"Open Fifths", cat(filt, V{{WmOsc1Shape, WsSaw}, {WmOsc1Level, 0.5021f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw}, {WmOsc2Coarse, 7}, {WmOsc2Level, 0.4015f},
                                 {WmCut, 0.55f}, {WmEmph, 0.3f}, {WmSvfEnv, 0.6f}, {WmAmpS, 1}, {WmAmpR, 0.15f}})},
      {"Ring Lead Trio", V{{WmOsc1Shape, WsTriangle}, {WmOsc1Level, 0.7386f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw}, {WmOsc2Coarse, 5}, {WmOsc2Level, 0.7386f},
                           {WmRing, 1}, {WmAmpS, 1}, {WmAmpR, 0.15f}}},
      // Pad
      {"Dusk Pad", cat(filt, V{{WmOsc1Shape, WsSaw}, {WmOsc1Level, 0.3629f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw}, {WmOsc2Fine, 0.54f}, {WmOsc2Level, 0.3629f},
                               {WmOsc3On, 1}, {WmOsc3Shape, WsSaw}, {WmOsc3Fine, 0.46f}, {WmOsc3Level, 0.3629f}, {WmCut, 0.4f}, {WmAmpA, 0.45f},
                               {WmAmpS, 1}, {WmAmpR, 0.45f}, {WmChorus, 1}})},
      {"Haze Trio", V{{WmOsc1Shape, WsTriangle}, {WmOsc1Pw, 0.4f}, {WmOsc1Level, 0.4081f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw}, {WmOsc2Pw, 0.56f},
                            {WmOsc2Fine, 0.53f}, {WmOsc2Level, 0.4081f}, {WmAmpA, 0.4f}, {WmAmpS, 1}, {WmAmpR, 0.45f}, {WmChorus, 1},
                            {WmLfoOn, 1}, {WmLfoRate, 0.3f}, {WmOsc1Lfo, 0.5f}}},
      {"Sine Choir", V{{WmOsc1Shape, WsSine}, {WmOsc1Pw, 0.f}, {WmOsc1Level, 0.4863f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSine}, {WmOsc2Pw, 0.f},
                       {WmOsc2Coarse, 12}, {WmOsc2Fine, 0.52f}, {WmOsc2Level, 0.3403f}, {WmOsc3On, 1}, {WmOsc3Shape, WsTriangle},
                       {WmOsc3Coarse, 7}, {WmOsc3Level, 0.2431f}, {WmAmpA, 0.5f}, {WmAmpS, 1}, {WmAmpR, 0.5f}, {WmChorus, 1}}},
      {"Opening Pad", cat(filt, V{{WmOsc1Shape, WsSaw}, {WmOsc1Level, 0.4199f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw}, {WmOsc2Pw, 0.48f},
                                      {WmOsc2Level, 0.3734f}, {WmCut, 0.25f}, {WmEmph, 0.35f}, {WmSvfEnv, 0.75f}, {WmSvfA, 0.55f}, {WmSvfD, 0.6f},
                                      {WmSvfS, 0.5f}, {WmAmpA, 0.4f}, {WmAmpS, 1}, {WmAmpR, 0.5f}, {WmOsc2Fine, 0.53f}})},
      // Keys
      {"Warm Keys", cat(filt, V{{WmOsc1Shape, WsTriangle}, {WmOsc1Pw, 0.48f}, {WmOsc1Level, 0.5096f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw}, {WmOsc2Level, 0.3568f},
                                {WmCut, 0.35f}, {WmSvfEnv, 0.7f}, {WmSvfD, 0.4f}, {WmSvfS, 0.2f}, {WmAmpD, 0.55f}, {WmAmpS, 0.3f},
                                {WmAmpR, 0.2f}, {WmChorus, 1}})},
      {"Tine Trio", V{{WmOsc1Shape, WsSine}, {WmOsc1Pw, 0.f}, {WmOsc1Level, 0.6149f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSine}, {WmOsc2Pw, 0.f},
                      {WmOsc2Coarse, 24}, {WmOsc2Level, 0.3072f}, {WmOsc2Env, 0.3f}, {WmAmpD, 0.6f}, {WmAmpS, 0.f}, {WmAmpR, 0.25f}}},
      {"Saw Harmonium", V{{WmOsc1Shape, WsSaw}, {WmOsc1Pw, 0.44f}, {WmOsc1Level, 0.4135f}, {WmOsc2On, 1}, {WmOsc2Shape, WsTriangle}, {WmOsc2Pw, 0.52f},
                       {WmOsc2Coarse, 12}, {WmOsc2Level, 0.4135f}, {WmAmpS, 1}, {WmAmpR, 0.1f}, {WmChorus, 1}}},
      // Pluck
      {"Felt Pluck", cat(filt, V{{WmOsc1Shape, WsTriangle}, {WmOsc1Level, 0.8437f}, {WmCut, 0.3f}, {WmSvfEnv, 0.75f}, {WmSvfD, 0.2f}, {WmSvfS, 0.f},
                                 {WmAmpD, 0.4f}, {WmAmpS, 0.f}, {WmAmpR, 0.2f}})},
      {"Saw Pluck Trio", cat(filt, V{{WmOsc1Shape, WsSaw}, {WmOsc1Level, 0.4757f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw}, {WmOsc2Fine, 0.54f},
                                     {WmOsc2Level, 0.4757f}, {WmCut, 0.25f}, {WmEmph, 0.3f}, {WmSvfEnv, 0.85f}, {WmSvfD, 0.22f}, {WmSvfS, 0.f},
                                     {WmAmpD, 0.4f}, {WmAmpS, 0.f}, {WmAmpR, 0.2f}, {WmChorus, 1}})},
      {"Glass Tap", V{{WmOsc1Shape, WsSine}, {WmOsc1Pw, 0.f}, {WmOsc1Oct1, 1}, {WmOsc1Level, 0.6648f}, {WmOsc2On, 1}, {WmOsc2Shape, WsTriangle},
                      {WmOsc2Coarse, 19}, {WmOsc2Level, 0.3324f}, {WmAmpD, 0.35f}, {WmAmpS, 0.f}, {WmAmpR, 0.2f}}},
      // Bell
      {"Bronze Chime", V{{WmOsc1Shape, WsSine}, {WmOsc1Pw, 0.f}, {WmOsc1Level, 0.7062f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSine}, {WmOsc2Pw, 0.f},
                         {WmOsc2Coarse, 17}, {WmOsc2Level, 0.7062f}, {WmRing, 1}, {WmAmpD, 0.7f}, {WmAmpS, 0.f}, {WmAmpR, 0.45f}}},
      {"Tiny Bell", V{{WmOsc1Shape, WsSine}, {WmOsc1Pw, 0.f}, {WmOsc1Oct2, 1}, {WmOsc1Level, 0.5391f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSine},
                      {WmOsc2Pw, 0.f}, {WmOsc2Coarse, 7}, {WmOsc2Oct2, 1}, {WmOsc2Level, 0.2694f}, {WmAmpD, 0.5f}, {WmAmpS, 0.f},
                      {WmAmpR, 0.35f}}},
      // Brass & Strings
      {"Rising Brass", cat(filt, V{{WmOsc1Shape, WsSaw}, {WmOsc1Level, 0.3709f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw}, {WmOsc2Fine, 0.53f}, {WmOsc2Level, 0.3709f},
                                  {WmCut, 0.22f}, {WmEmph, 0.2f}, {WmSvfEnv, 0.8f}, {WmSvfA, 0.35f}, {WmSvfD, 0.5f}, {WmSvfS, 0.6f},
                                  {WmAmpA, 0.25f}, {WmAmpS, 1}, {WmAmpR, 0.25f}})},
      {"Trio Strings", V{{WmOsc1Shape, WsSaw}, {WmOsc1Level, 0.3653f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw}, {WmOsc2Fine, 0.55f}, {WmOsc2Level, 0.3653f},
                             {WmOsc3On, 1}, {WmOsc3Shape, WsSaw}, {WmOsc3Coarse, 12}, {WmOsc3Fine, 0.45f}, {WmOsc3Level, 0.2740f},
                             {WmAmpA, 0.35f}, {WmAmpS, 1}, {WmAmpR, 0.4f}, {WmChorus, 1}}},
      {"Stab Horns", cat(filt, V{{WmOsc1Shape, WsTriangle}, {WmOsc1Pw, 0.48f}, {WmOsc1Level, 0.5313f}, {WmOsc2On, 1}, {WmOsc2Shape, WsSaw}, {WmOsc2Level, 0.5313f},
                                 {WmCut, 0.3f}, {WmSvfEnv, 0.75f}, {WmSvfD, 0.3f}, {WmSvfS, 0.3f}, {WmAmpA, 0.08f}, {WmAmpD, 0.4f},
                                 {WmAmpS, 0.5f}, {WmAmpR, 0.15f}})},
      // Texture
      {"Wind Noise", cat(filt, V{{WmOsc1Shape, WsNoise}, {WmOsc1Level, 0.5909f}, {WmCut, 0.45f}, {WmEmph, 0.6f}, {WmSvfBand, 1.f}, {WmSvfLfo, 0.7f},
                                 {WmLfoOn, 1}, {WmLfoRate, 0.15f}, {WmAmpA, 0.5f}, {WmAmpS, 1}, {WmAmpR, 0.5f}})},
      // Sequence
      {"Tick Seq", cat(filt, V{{WmOsc1Shape, WsSaw}, {WmOsc1Pw, 0.3f}, {WmOsc1Level, 0.6863f}, {WmCut, 0.3f}, {WmEmph, 0.45f}, {WmSvfEnv, 0.8f},
                               {WmSvfD, 0.15f}, {WmSvfS, 0.f}, {WmAmpD, 0.3f}, {WmAmpS, 0.1f}, {WmAmpR, 0.1f}})},
      // FX
      {"Zap Trio", V{{WmOsc1Shape, WsSaw}, {WmOsc1Level, 0.8017f}, {WmOsc1Env, 0.9f}, {WmAmpD, 0.35f}, {WmAmpS, 0.f}, {WmAmpR, 0.2f}}},
  };
  p.presets.insert(p.presets.end(), more.begin(), more.end());
  p.editorWidth = 940;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  return p;
}

// ---------------------------------------------------------------- FM Duo
PluginInfo fmDuoInfo() {
  PluginInfo p{"gl.fmduo", "FM Duo", "Synth", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(FdCount);
  const double u = 1.0 / 65536.0;
  q[FdAttack] = pct("Attack", 0);
  q[FdDecay] = pct("Decay", 42598 * u);
  q[FdRelease] = pct("Release", 28901 * u);
  for (int k = 0; k < 2; ++k) {
    const int b = k == 0 ? FdM1Coarse : FdM2Coarse;
    const std::string m = "Mod " + std::to_string(k + 1) + " ";
    q[static_cast<size_t>(b)] = pct(m + "coarse", 55706 * u);
    q[static_cast<size_t>(b + 1)] = pct(m + "fine", 21561 * u);
    q[static_cast<size_t>(b + 2)] = pct(m + "init", k == 0 ? 15073 * u : 0.0);
    q[static_cast<size_t>(b + 3)] = pct(m + "time", 52429 * u);
    q[static_cast<size_t>(b + 4)] = pct(m + "sustain", k == 0 ? 3277 * u : 0.0);
    q[static_cast<size_t>(b + 5)] = pct(m + "release", 52429 * u);
    q[static_cast<size_t>(b + 6)] = pct(m + "velocity", 58982 * u);
  }
  q[FdVibrato] = pct("Vibrato", 0);
  q[FdWaveform] = pct("Waveform", 29295 * u);
  q[FdModThru] = pct("Mod thru", 0);
  q[FdLfoRate] = pct("LFO rate", 27132 * u);
  q[FdOctave] = lin("Octave", "", -3, 3, 0);
  q[FdLevel] = lin("Level", "%", 0, 2, 1);  // K-481: the output level (100 %: as before)
  using V = std::vector<std::pair<int, float>>;
  p.presets = {
      {"Init", {}},
      {"Tine Piano",
       V{{FdDecay, 0.72f}, {FdRelease, 0.45f}, {FdM1Coarse, 0.0f}, {FdM1Fine, 0.0f}, {FdM1Init, 0.45f},
         {FdM1Time, 0.55f}, {FdM1Sustain, 0.1f}, {FdM2Coarse, 0.62f}, {FdM2Init, 0.3f}, {FdM2Time, 0.3f},
         {FdM2Sustain, 0}, {FdWaveform, 0.2f}}},
      {"Wood Bass",
       V{{FdDecay, 0.55f}, {FdRelease, 0.25f}, {FdM1Coarse, 0.16f}, {FdM1Fine, 0.0f}, {FdM1Init, 0.55f}, {FdM1Time, 0.45f},
         {FdM1Sustain, 0.12f}, {FdOctave, 0}}},  // K-481: exact 1:1 ratio (a 0.02 detune left a drifting offset), octave 0
      {"Steel Bell",
       V{{FdDecay, 0.85f}, {FdRelease, 0.7f}, {FdM1Coarse, 0.56f}, {FdM1Fine, 0.2f}, {FdM1Init, 0.5f},
         {FdM1Time, 0.75f}, {FdM1Sustain, 0.2f}, {FdM2Coarse, 0.8f}, {FdM2Fine, 0.9f}, {FdM2Init, 0.25f},
         {FdM2Time, 0.6f}, {FdModThru, 0.2f}}},
      {"Vibe Organ",
       V{{FdDecay, 1.0f}, {FdRelease, 0.3f}, {FdM1Coarse, 0.23f}, {FdM1Fine, 0.0f}, {FdM1Init, 0.2f}, {FdM1Sustain, 0.2f},
         {FdVibrato, 0.35f}, {FdLfoRate, 0.45f}}},  // K-481: exact 2:1 ratio (a 0.02 detune left a drifting offset)

      // K-481 bank (2026-12-14): new presets by category (exact integer ratios: coarse = sqrt((n + 0.5) / 40.1)).
      {"Round FM Bass", V{{FdDecay, 0.6f}, {FdRelease, 0.4f}, {FdM1Coarse, 0.193f}, {FdM1Fine, 0.f}, {FdM1Init, 0.5f}, {FdM1Time, 0.4f}, {FdM1Sustain, 0.15f}, {FdOctave, -1}, {FdLevel, 2}}},
      {"Growl Duo", V{{FdDecay, 0.99f}, {FdRelease, 0.4f}, {FdM1Coarse, 0.193f}, {FdM1Fine, 0.f}, {FdM1Init, 0.35f}, {FdM1Sustain, 0.35f}, {FdM2Coarse, 0.250f}, {FdM2Fine, 0.f}, {FdM2Init, 0.3f}, {FdM2Sustain, 0.2f}, {FdOctave, -1}, {FdLevel, 2}}},
      {"Slap Duo", V{{FdDecay, 0.5f}, {FdRelease, 0.35f}, {FdM1Coarse, 0.295f}, {FdM1Fine, 0.f}, {FdM1Init, 0.5f}, {FdM1Time, 0.25f}, {FdM1Sustain, 0.05f}, {FdOctave, -1}, {FdLevel, 2}}},
      {"Reed Duo", V{{FdDecay, 0.99f}, {FdRelease, 0.5f}, {FdAttack, 0.6f}, {FdM1Coarse, 0.250f}, {FdM1Fine, 0.f}, {FdM1Init, 0.3f}, {FdM1Sustain, 0.3f}, {FdVibrato, 0.3f}, {FdLfoRate, 0.45f}, {FdLevel, 0.987f}}},
      {"Bright Duo Lead", V{{FdDecay, 0.99f}, {FdRelease, 0.5f}, {FdM1Coarse, 0.193f}, {FdM1Fine, 0.f}, {FdM1Init, 0.45f}, {FdM1Sustain, 0.4f}, {FdM2Coarse, 0.295f}, {FdM2Fine, 0.f}, {FdM2Init, 0.2f}, {FdM2Sustain, 0.15f}, {FdVibrato, 0.25f}, {FdLfoRate, 0.47f}, {FdLevel, 1.382f}}},
      {"Flute Duo", V{{FdDecay, 0.99f}, {FdRelease, 0.55f}, {FdAttack, 0.68f}, {FdM1Coarse, 0.193f}, {FdM1Fine, 0.f}, {FdM1Init, 0.15f}, {FdM1Sustain, 0.12f}, {FdVibrato, 0.35f}, {FdLfoRate, 0.44f}, {FdLevel, 1.263f}}},
      {"Silver Pad", V{{FdDecay, 0.99f}, {FdRelease, 0.85f}, {FdAttack, 0.9f}, {FdM1Coarse, 0.193f}, {FdM1Fine, 0.f}, {FdM1Init, 0.f}, {FdM1Time, 0.85f}, {FdM1Sustain, 0.25f}, {FdM2Coarse, 0.250f}, {FdM2Fine, 0.f}, {FdM2Sustain, 0.12f}, {FdM2Time, 0.9f}, {FdVibrato, 0.15f}, {FdLfoRate, 0.3f}, {FdLevel, 0.807f}}},
      {"Hollow Duo Pad", V{{FdDecay, 0.99f}, {FdRelease, 0.85f}, {FdAttack, 0.88f}, {FdM1Coarse, 0.250f}, {FdM1Fine, 0.f}, {FdM1Init, 0.1f}, {FdM1Sustain, 0.2f}, {FdM1Time, 0.8f}, {FdWaveform, 0.3f}, {FdLevel, 0.636f}}},
      {"Mellow Tine", V{{FdDecay, 0.75f}, {FdRelease, 0.5f}, {FdM1Coarse, 0.193f}, {FdM1Fine, 0.f}, {FdM1Init, 0.35f}, {FdM1Time, 0.5f}, {FdM1Sustain, 0.05f}, {FdM2Coarse, 0.601f}, {FdM2Fine, 0.f}, {FdM2Init, 0.15f}, {FdM2Time, 0.2f}, {FdLevel, 0.772f}}},
      {"Duo Clav", V{{FdDecay, 0.55f}, {FdRelease, 0.4f}, {FdM1Coarse, 0.295f}, {FdM1Fine, 0.f}, {FdM1Init, 0.55f}, {FdM1Time, 0.35f}, {FdM1Sustain, 0.2f}, {FdWaveform, 0.2f}, {FdLevel, 0.799f}}},
      {"Drawbar Duo", V{{FdDecay, 0.99f}, {FdRelease, 0.4f}, {FdM1Coarse, 0.193f}, {FdM1Fine, 0.f}, {FdM1Init, 0.2f}, {FdM1Sustain, 0.2f}, {FdModThru, 0.6f}, {FdM2Coarse, 0.295f}, {FdM2Fine, 0.f}, {FdM2Init, 0.15f}, {FdM2Sustain, 0.15f}, {FdLevel, 0.701f}}},
      {"Koto Duo", V{{FdDecay, 0.55f}, {FdRelease, 0.45f}, {FdM1Coarse, 0.250f}, {FdM1Fine, 0.f}, {FdM1Init, 0.55f}, {FdM1Time, 0.3f}, {FdM1Sustain, 0.f}, {FdLevel, 1.313f}}},
      {"Harp Duo", V{{FdDecay, 0.65f}, {FdRelease, 0.55f}, {FdM1Coarse, 0.193f}, {FdM1Fine, 0.f}, {FdM1Init, 0.35f}, {FdM1Time, 0.35f}, {FdM1Sustain, 0.f}, {FdLevel, 1.196f}}},
      {"Glass Duo Bell", V{{FdDecay, 0.85f}, {FdRelease, 0.75f}, {FdM1Coarse, 0.295f}, {FdM1Fine, 0.72f}, {FdM1Init, 0.4f}, {FdM1Time, 0.7f}, {FdM1Sustain, 0.1f}, {FdLevel, 0.784f}}},
      {"Gong Duo", V{{FdDecay, 0.9f}, {FdRelease, 0.8f}, {FdOctave, 0}, {FdM1Coarse, 0.193f}, {FdM1Fine, 0.8f}, {FdM1Init, 0.5f}, {FdM1Time, 0.8f}, {FdM1Sustain, 0.2f}, {FdM2Coarse, 0.250f}, {FdM2Fine, 0.9f}, {FdM2Init, 0.3f}, {FdM2Time, 0.7f}, {FdLevel, 0.81f}}},
      {"Duo Brass", V{{FdDecay, 0.99f}, {FdRelease, 0.5f}, {FdAttack, 0.65f}, {FdM1Coarse, 0.193f}, {FdM1Fine, 0.f}, {FdM1Init, 0.15f}, {FdM1Time, 0.55f}, {FdM1Sustain, 0.45f}, {FdLevel, 0.884f}}},
      {"Duo Strings", V{{FdDecay, 0.99f}, {FdRelease, 0.7f}, {FdAttack, 0.82f}, {FdM1Coarse, 0.193f}, {FdM1Fine, 0.f}, {FdM1Init, 0.f}, {FdM1Time, 0.75f}, {FdM1Sustain, 0.35f}, {FdVibrato, 0.25f}, {FdLfoRate, 0.45f}, {FdLevel, 0.793f}}},
      {"Ripple Field", V{{FdDecay, 0.99f}, {FdRelease, 0.85f}, {FdAttack, 0.85f}, {FdM1Coarse, 0.193f}, {FdM1Fine, 0.35f}, {FdM1Init, 0.f}, {FdM1Time, 0.95f}, {FdM1Sustain, 0.45f}, {FdM2Coarse, 0.370f}, {FdM2Fine, 0.3f}, {FdM2Sustain, 0.2f}, {FdM2Time, 0.9f}, {FdLevel, 0.69f}}},
      {"Laser Duo", V{{FdDecay, 0.6f}, {FdRelease, 0.4f}, {FdM1Coarse, 0.193f}, {FdM1Fine, 0.f}, {FdM1Init, 0.9f}, {FdM1Time, 0.5f}, {FdM1Sustain, 0.f}, {FdOctave, 1}, {FdLevel, 1.327f}}},
  };
  p.editorWidth = 760;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  // K-481 batch 3 (2026-12-12): each failing preset's level (the new Level), fitted to -13 LUFS on its category
  // phrase (true peak at most -0.5 dBTP): replaces the preset's own value, or adds one.
  for (const auto& [name, level] : std::initializer_list<std::pair<const char*, float>>{
      {"Tine Piano", 0.6884f},
      {"Wood Bass", 2.0000f},
      {"Steel Bell", 0.6636f},
      {"Vibe Organ", 0.6733f}})
    for (auto& pr : p.presets)
      if (pr.name == name) {
        bool set = false;
        for (auto& kv : pr.values)
          if (kv.first == FdLevel) kv.second = level, set = true;
        if (!set) pr.values.push_back({FdLevel, level});
      }
  return p;
}

void appendDcoInfos(std::vector<PluginInfo>& v) {
  v.push_back(dcoSynthInfo());
  v.push_back(warmSynthInfo());
  v.push_back(fmDuoInfo());
}

}  // namespace gl::packs::synths
