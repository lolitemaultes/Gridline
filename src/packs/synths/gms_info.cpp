// Gridline — "synths" pack: Groove Synth catalogue entry, factory presets and
// the wave-file data text.
#include <sstream>
#include <string>
#include <vector>
#include "../Packs.h"
#include "gms.h"

namespace gl::packs::synths {

namespace {

using namespace gms;

ParamDesc lin(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc lg(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Log, {}};
}
ParamDesc tog(const std::string& n, bool d) { return ParamDesc{n, "", 0, 1, d ? 1.0 : 0.0, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(const std::string& n, std::vector<std::string> c, int d) {
  const double hi = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, hi, static_cast<double>(d), ParamKind::Choice, ParamScale::Linear, std::move(c)};
}

}  // namespace

PluginInfo gmsInfo() {
  PluginInfo p{"gl.gms", "Hybrid Synth", "Synth", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(GCount);
  q[GVolume] = lin("Volume", "dB", -60, 20, 0);
  q[GPan] = lin("Pan", "", -1, 1, 0);
  q[GPitch] = lin("Pitch", "st", -24, 24, 0);
  q[GOctave] = lin("Octave", "oct", -2, 2, 0);
  q[GLevel] = lin("Level", "dB", -25, 25, 0);
  q[GVelVol] = tog("Velocity > level", true);
  q[GBend] = lin("Bend range", "st", 0, 12, 2);
  q[GAmpA] = lg("Attack", "s", 0.001, 50, 0.002);
  q[GAmpD] = lg("Decay", "s", 0.001, 50, 1.5);
  q[GAmpS] = lin("Sustain", "%", 0, 1, 0.8);
  q[GAmpR] = lg("Release", "s", 0.001, 30, 0.4);
  q[GSlide] = tog("Slide", false);
  q[GSlideTime] = lg("Slide time", "s", 0.001, 2, 0.06);
  q[GMono] = tog("Mono", false);
  q[GCutoff] = lg("Cutoff", "Hz", 14, 20000, 9000);
  q[GReso] = lin("Resonance", "%", 0, 1, 0.1);
  q[GKey] = lin("Key track", "%", 0, 1, 0);
  q[GFltType] = ch("Filter type", {"Low pass", "Band pass", "High pass"}, GfLowPass);
  const std::vector<std::string> egDest = {"Cutoff", "Mod amount", "Pitch", "LFO depth"};
  const std::vector<std::string> lfoDest = {"Cutoff", "Mod amount", "Pitch", "Volume"};
  const std::vector<std::string> shapes = {"Sine", "Triangle", "Saw", "Square"};
  const std::vector<std::string> divs = {"1/32", "1/16", "3/32", "1/8", "3/16", "1/4", "1/2", "1 bar", "2 bars"};
  for (int k = 0; k < 2; ++k) {
    const std::string e = "Env " + std::to_string(k + 1) + " ", l = "LFO " + std::to_string(k + 1) + " ";
    q[eg(k, EgAmt)] = lin(e + "amount", "", -1, 1, 0);
    q[eg(k, EgAtt)] = lg(e + "attack", "s", 0.001, 300, 0.001);
    q[eg(k, EgDec)] = lg(e + "decay", "s", 0.001, 70, 0.6);
    q[eg(k, EgDest)] = ch(e + "target", egDest, k == 0 ? EdCutoff : EdMod);
    q[lfo(k, LfAmt)] = lin(l + "amount", "", -1, 1, 0);
    q[lfo(k, LfShape)] = ch(l + "shape", shapes, LsSine);
    q[lfo(k, LfRate)] = lg(l + "rate", "Hz", 0.01, 25, 4);
    q[lfo(k, LfSync)] = ch(l + "sync", {"Free", "Beats", "Beats x4"}, LyFree);
    q[lfo(k, LfDiv)] = ch(l + "division", divs, 3);
    q[lfo(k, LfRetrig)] = tog(l + "retrigger", false);
    q[lfo(k, LfDest)] = ch(l + "target", lfoDest, k == 0 ? LdCutoff : LdPitch);
  }
  q[GUniVoices] = lin("Unison", "", 1, 16, 1);
  q[GUniDetune] = lin("Unison detune", "%", 0, 1, 0.25);
  q[GUniStereo] = lin("Unison stereo", "%", 0, 1, 0.5);
  q[GUniPhase] = lin("Unison phase", "%", 0, 1, 0);
  q[GUniRetrig] = tog("Unison phase reset", false);
  q[GNoise] = lin("Noise", "%", 0, 1, 0);
  q[GOsc2Mix] = lin("Osc 2 mix", "%", 0, 1, 0);
  q[GOsc3Mix] = lin("Osc 3 mix", "%", 0, 1, 0);
  q[GModAmt] = lin("Mod amount", "%", 0, 1, 0);
  q[GModKind] = ch("Mod type", {"Sync", "FM", "AM"}, GkFm);
  q[GOsc2Phase] = lin("Osc 2 phase", "cyc", 0, 0.5, 0);
  q[GOsc2Retrig] = tog("Osc 2 phase reset", false);
  q[GOsc2Invert] = tog("Osc 2 invert", false);
  const std::vector<std::string> waves = {"Sine", "Triangle", "Saw", "Square", "Pulse 25", "Pulse 10", "Soft saw",
                                          "Hollow", "Organ", "Bell", "Sub saw", "Formant", "Spike", "File"};
  for (int k = 0; k < kOscs; ++k) {
    const std::string o = "Osc " + std::to_string(k + 1) + " ";
    q[osc(k, OsWave)] = ch(o + "wave", waves, WvSaw);
    q[osc(k, OsSemi)] = lin(o + "semitones", "st", -36, 36, 0);
    q[osc(k, OsCents)] = lin(o + "cents", "ct", -50, 50, 0);
  }
  q[GVelAmt] = lin("Velocity amount", "", -1, 1, 0);
  q[GVelDest] = ch("Velocity target", {"None", "Cutoff", "Resonance", "Mod amount", "Env 1 attack", "Env 1 decay", "Env 1 amount",
                                       "Env 2 attack", "Env 2 decay", "Env 2 amount", "LFO 1 rate", "LFO 1 amount", "LFO 2 rate",
                                       "LFO 2 amount", "Amp attack", "Amp decay"},
                   VdNone);
  q[GEqOn] = tog("EQ", false);
  for (int b = 0; b < kEqBands; ++b) q[GEq1 + b] = lin("EQ band " + std::to_string(b + 1), "dB", -12, 12, 0);
  for (int k = 0; k < kFxSlots; ++k) {
    const std::string f = std::string(kFxNames[k]) + " ";
    q[fx(k, FfOn)] = tog(f + "on", false);
    q[fx(k, FfX)] = lin(f + kFxX[k], "%", 0, 1, 0.5);
    q[fx(k, FfY)] = lin(f + kFxY[k], "%", 0, 1, 0.5);
    q[fx(k, FfDiv)] = ch(f + (k == FxDelay ? "Echo time" : "LFO division"), divs, 5);  // (K-535: the Delay's echo time)
    q[fx(k, FfShape)] = ch(f + "LFO shape", {"Sine", "Triangle", "Saw up", "Square"}, 0);
    q[fx(k, FfX4)] = tog(f + "LFO x4", false);
    q[fx(k, FfLfo)] = lin(f + "LFO amount", "", -1, 1, 0);
  }
  using Ov = std::vector<std::pair<int, float>>;
  p.presets = {
      {"Init", {}},
      {"Wide stack", Ov{{GVolume, 3.5f}, {GUniVoices, 7}, {GUniDetune, 0.35f}, {GUniStereo, 0.9f}, {GOsc2Mix, 0.4f}, {osc(1, OsSemi), 12}, {GCutoff, 4200},
                        {GReso, 0.2f}, {eg(0, EgAmt), 0.3f}, {eg(0, EgDec), 0.8f}, {GAmpR, 0.6f}, {fx(7, FfOn), 1}, {fx(7, FfX), 0.55f}}},
      {"Sync lead", Ov{{GModKind, GkSync}, {GModAmt, 0.35f}, {eg(1, EgDest), EdMod}, {eg(1, EgAmt), 0.6f}, {eg(1, EgDec), 0.5f},
                       {GMono, 1}, {GSlide, 1}, {GCutoff, 6000}, {lfo(1, LfAmt), 0.08f}, {lfo(1, LfRate), 5.5f}, {fx(6, FfOn), 1},
                       {fx(6, FfX), 0.45f}}},
      {"FM bell keys", Ov{{osc(0, OsWave), WvSine}, {osc(1, OsWave), WvSine}, {osc(1, OsSemi), 19}, {GModKind, GkFm}, {GModAmt, 0.25f},
                          {eg(0, EgDest), EdMod}, {eg(0, EgAmt), 0.7f}, {eg(0, EgDec), 1.2f}, {GAmpS, 0}, {GAmpD, 6}, {GAmpR, 2}}},
      {"Acid bite", Ov{{osc(0, OsWave), WvSquare}, {GCutoff, 300}, {GReso, 0.75f}, {eg(0, EgAmt), 0.55f}, {eg(0, EgDec), 0.35f}, {GMono, 1},
                       {GSlide, 1}, {GOctave, -1}, {fx(0, FfOn), 1}, {fx(0, FfX), 0.45f}, {fx(0, FfY), 0.7f}}},
      {"Gated pad", Ov{{GVolume, 8.5f}, {osc(0, OsWave), WvSoftSaw}, {GOsc3Mix, 0.35f}, {osc(2, OsWave), WvFormant}, {osc(2, OsSemi), 7}, {GAmpA, 2},
                       {GAmpR, 4}, {GUniVoices, 4}, {GCutoff, 2500}, {fx(9, FfOn), 1}, {fx(9, FfX), 0.6f}, {fx(9, FfY), 0.5f},
                       {fx(7, FfOn), 1}}},
  };
  // K-481 bank (2026-12-14).
  const auto e1 = [](int f) { return eg(0, f); };
  const auto e2 = [](int f) { return eg(1, f); };
  const auto l1 = [](int f) { return lfo(0, f); };
  const auto l2 = [](int f) { return lfo(1, f); };
  const auto o = [](int k, int f) { return osc(k, f); };
  const auto x = [](int k, int f) { return fx(k, f); };
  const std::vector<PluginInfo::Preset> more = {
      // Bass
      {"Round sub", Ov{{o(0, OsWave), WvSine}, {GOsc2Mix, 0.3f}, {o(1, OsWave), WvTriangle}, {GMono, 1}, {GCutoff, 900}, {GAmpR, 0.12f}, {GVolume, 2.476f}}},
      {"Rubber bass", Ov{{o(0, OsWave), WvSaw}, {GMono, 1}, {GOctave, -1}, {GCutoff, 220}, {GReso, 0.45f}, {e1(EgAmt), 0.45f},
                         {e1(EgDec), 0.25f}, {GAmpR, 0.1f}, {GVolume, 8.78f}}},
      {"Growl bass", Ov{{o(0, OsWave), WvSaw}, {GOsc2Mix, 0.6f}, {o(1, OsWave), WvSquare}, {o(1, OsCents), 9}, {GMono, 1}, {GOctave, -1},
                        {GCutoff, 500}, {GReso, 0.35f}, {l1(LfAmt), 0.25f}, {l1(LfSync), LyBeats}, {l1(LfDiv), 3}, {x(0, FfOn), 1},
                        {x(0, FfX), 0.4f}, {x(0, FfY), 0.5f}, {GVolume, -4.819f}}},
      {"Pluck bass", Ov{{o(0, OsWave), WvPulse25}, {GMono, 1}, {GOctave, -1}, {GCutoff, 300}, {GReso, 0.05f}, {e1(EgAmt), 0.35f},
                        {e1(EgDec), 0.18f}, {GAmpS, 0.4f}, {GAmpD, 0.4f}, {GAmpR, 0.08f}, {x(0, FfOn), 1}, {x(0, FfX), 0.3f}, {x(0, FfY), 0.6f}, {GVolume, 10.961f}}},
      {"FM thump", Ov{{o(0, OsWave), WvSine}, {o(1, OsWave), WvSine}, {o(1, OsSemi), 12}, {GModKind, GkFm}, {GModAmt, 0.1f}, {e2(EgAmt), 0.6f},
                      {e2(EgDec), 0.2f}, {GMono, 1}, {GOctave, -1}, {GCutoff, 3000}, {GAmpR, 0.1f}, {GVolume, 1.875f}}},
      {"Wide sub saw", Ov{{o(0, OsWave), WvSubSaw}, {GUniVoices, 3}, {GUniDetune, 0.15f}, {GUniStereo, 0.4f}, {GMono, 1}, {GCutoff, 700},
                          {GReso, 0.15f}, {e1(EgAmt), 0.2f}, {e1(EgDec), 0.3f}, {GAmpR, 0.12f}, {GVolume, -1.256f}}},
      {"Slide bass", Ov{{o(0, OsWave), WvSquare}, {GMono, 1}, {GSlide, 1}, {GSlideTime, 0.08f}, {GOctave, -1}, {GCutoff, 400}, {GReso, 0.55f},
                        {e1(EgAmt), 0.35f}, {e1(EgDec), 0.3f}, {GAmpR, 0.1f}, {GVolume, 6.413f}}},
      {"Hollow bass", Ov{{o(0, OsWave), WvHollow}, {GOsc2Mix, 0.4f}, {o(1, OsWave), WvSine}, {o(1, OsSemi), -12}, {GMono, 1}, {GCutoff, 1500},
                         {GAmpR, 0.1f}, {GVolume, 4.715f}}},
      // Lead
      {"Soft square lead", Ov{{o(0, OsWave), WvSquare}, {GMono, 1}, {GSlide, 1}, {GCutoff, 3000}, {GReso, 0.15f}, {l2(LfAmt), 0.012f},
                              {l2(LfRate), 5}, {x(6, FfOn), 1}, {x(6, FfX), 0.4f}, {x(6, FfY), 0.3f}, {GVolume, -0.743f}}},
      {"Bright saw lead", Ov{{GUniVoices, 3}, {GUniDetune, 0.2f}, {GMono, 1}, {GCutoff, 7000}, {GReso, 0.2f}, {l2(LfAmt), 0.01f},
                             {l2(LfRate), 5.5f}, {x(7, FfOn), 1}, {x(7, FfX), 0.35f}, {GVolume, 2.382f}}},
      {"Ring lead", Ov{{o(1, OsSemi), 7}, {GModKind, GkAm}, {GModAmt, 0.6f}, {GMono, 1}, {GCutoff, 5000}, {x(6, FfOn), 1}, {x(6, FfX), 0.35f}, {GVolume, 1.046f}}},
      {"Formant lead", Ov{{o(0, OsWave), WvFormant}, {GOsc2Mix, 0.3f}, {o(1, OsWave), WvSaw}, {o(1, OsCents), 7}, {GMono, 1}, {GSlide, 1},
                          {GCutoff, 4500}, {l1(LfAmt), 0.08f}, {l1(LfRate), 0.5f}, {GVolume, 6.126f}}},
      {"Screaming sync", Ov{{GModKind, GkSync}, {GModAmt, 0.6f}, {l2(LfDest), LdMod}, {l2(LfAmt), 0.2f}, {l2(LfRate), 0.3f}, {GMono, 1},
                            {GCutoff, 8000}, {x(0, FfOn), 1}, {x(0, FfX), 0.3f}, {x(7, FfOn), 1}, {x(7, FfX), 0.3f}, {GVolume, -11.026f}}},
      {"Whistle", Ov{{o(0, OsWave), WvSine}, {GNoise, 0.08f}, {GMono, 1}, {GSlide, 1}, {GAmpA, 0.04f}, {GCutoff, 6000}, {l2(LfAmt), 0.015f},
                     {l2(LfRate), 6}, {x(7, FfOn), 1}, {x(7, FfX), 0.45f}, {GVolume, -0.031f}}},
      {"Pulse lead", Ov{{o(0, OsWave), WvPulse10}, {GOsc2Mix, 0.5f}, {o(1, OsWave), WvPulse25}, {o(1, OsCents), -8}, {GMono, 1},
                        {GCutoff, 4000}, {e1(EgAmt), 0.15f}, {e1(EgDec), 0.4f}, {x(6, FfOn), 1}, {x(6, FfX), 0.3f}, {GVolume, 7.006f}}},
      // Pad
      {"Warm pad", Ov{{o(0, OsWave), WvSoftSaw}, {GUniVoices, 4}, {GUniDetune, 0.3f}, {GUniStereo, 0.8f}, {GAmpA, 0.8f}, {GAmpR, 1.8f},
                      {GCutoff, 1800}, {x(7, FfOn), 1}, {x(7, FfX), 0.6f}, {GVolume, -4.945f}}},
      {"Glass pad", Ov{{o(0, OsWave), WvBell}, {GOsc2Mix, 0.5f}, {o(1, OsWave), WvSine}, {o(1, OsSemi), 12}, {GAmpA, 1.2f}, {GAmpR, 2.5f},
                       {GCutoff, 5000}, {x(2, FfOn), 1}, {x(7, FfOn), 1}, {x(7, FfX), 0.65f}, {GVolume, -0.976f}}},
      {"Slow sweep", Ov{{GUniVoices, 5}, {GUniDetune, 0.3f}, {GUniStereo, 0.9f}, {GUniPhase, 1}, {GAmpA, 1.5f}, {GAmpR, 2}, {GCutoff, 900}, {GReso, 0.05f},
                        {l1(LfAmt), 0.3f}, {l1(LfRate), 0.08f}, {l1(LfShape), LsTriangle}, {x(7, FfOn), 1}, {GVolume, -4.04f}}},
      {"Organ pad", Ov{{o(0, OsWave), WvOrgan}, {GOsc2Mix, 0.4f}, {o(1, OsWave), WvOrgan}, {o(1, OsSemi), 12}, {o(1, OsCents), 6},
                       {GAmpA, 0.5f}, {GAmpR, 1.2f}, {GCutoff, 3500}, {x(3, FfOn), 1}, {x(7, FfOn), 1}, {GVolume, -8.094f}}},
      {"Dark choir", Ov{{o(0, OsWave), WvFormant}, {GOsc3Mix, 0.5f}, {o(2, OsWave), WvFormant}, {o(2, OsCents), 12}, {GUniVoices, 3},
                        {GAmpA, 1}, {GAmpR, 2}, {GCutoff, 2200}, {x(7, FfOn), 1}, {x(7, FfX), 0.7f}, {GVolume, 1.052f}}},
      {"Pulse pad", Ov{{o(0, OsWave), WvPulse25}, {GOsc2Mix, 0.5f}, {o(1, OsWave), WvSquare}, {o(1, OsCents), 10}, {GAmpA, 0.6f},
                       {GAmpR, 1.5f}, {GCutoff, 2400}, {l2(LfDest), LdVolume}, {l2(LfAmt), 0.15f}, {l2(LfRate), 3}, {x(7, FfOn), 1}, {GVolume, -0.898f}}},
      // Keys
      {"Soft EP", Ov{{o(0, OsWave), WvSine}, {o(1, OsWave), WvSine}, {o(1, OsSemi), 12}, {GModKind, GkFm}, {GModAmt, 0.12f},
                     {e2(EgAmt), 0.5f}, {e2(EgDec), 0.8f}, {GAmpS, 0}, {GAmpD, 3}, {GAmpR, 0.5f}, {x(3, FfOn), 1}, {GVolume, -2.713f}}},
      {"Drawbar keys", Ov{{o(0, OsWave), WvOrgan}, {GOsc2Mix, 0.3f}, {o(1, OsWave), WvSine}, {o(1, OsSemi), 19}, {GAmpA, 0.005f},
                          {GAmpS, 1}, {GAmpR, 0.08f}, {x(8, FfOn), 1}, {GVolume, -3.521f}}},
      {"Clav keys", Ov{{o(0, OsWave), WvPulse25}, {GCutoff, 1500}, {GReso, 0.2f}, {e1(EgAmt), 0.35f}, {e1(EgDec), 0.15f}, {GAmpS, 0},
                       {GAmpD, 0.6f}, {GAmpR, 0.1f}, {x(0, FfOn), 1}, {x(0, FfX), 0.3f}, {x(0, FfY), 0.6f}, {GVolume, 3.724f}}},
      {"Tine keys", Ov{{o(0, OsWave), WvSine}, {o(1, OsWave), WvSine}, {o(1, OsSemi), 24}, {GModKind, GkFm}, {GModAmt, 0.18f},
                       {e2(EgAmt), 0.7f}, {e2(EgDec), 0.3f}, {GAmpS, 0}, {GAmpD, 2.5f}, {GAmpR, 0.4f}, {x(7, FfOn), 1}, {x(7, FfX), 0.3f}, {GVolume, 0.918f}}},
      {"Poly keys", Ov{{GOsc2Mix, 0.4f}, {o(1, OsWave), WvSquare}, {o(1, OsCents), 7}, {GCutoff, 1400}, {e1(EgAmt), 0.3f}, {e1(EgDec), 0.5f},
                       {GAmpS, 0.5f}, {GAmpD, 1}, {GAmpR, 0.3f}, {x(2, FfOn), 1}, {GVolume, 3.213f}}},
      // Pluck
      {"Short pluck", Ov{{GCutoff, 500}, {GReso, 0.25f}, {e1(EgAmt), 0.5f}, {e1(EgDec), 0.2f}, {GAmpS, 0}, {GAmpD, 0.4f}, {GAmpR, 0.2f},
                         {x(7, FfOn), 1}, {x(7, FfX), 0.35f}, {GVolume, 11.672f}}},
      {"Wide pluck", Ov{{GUniVoices, 5}, {GUniDetune, 0.25f}, {GUniStereo, 1}, {GCutoff, 700}, {e1(EgAmt), 0.45f}, {e1(EgDec), 0.25f},
                        {GAmpS, 0}, {GAmpD, 0.5f}, {GAmpR, 0.25f}, {x(6, FfOn), 1}, {x(6, FfX), 0.35f}, {GVolume, 5.042f}}},
      {"Wood pluck", Ov{{o(0, OsWave), WvTriangle}, {GNoise, 0.04f}, {GCutoff, 1500}, {e1(EgAmt), 0.3f}, {e1(EgDec), 0.1f}, {GAmpS, 0},
                        {GAmpD, 0.5f}, {GAmpR, 0.12f}, {GVolume, 9.408f}}},
      {"Sync pluck", Ov{{GModKind, GkSync}, {GModAmt, 0.2f}, {e2(EgAmt), 0.6f}, {e2(EgDec), 0.15f}, {GCutoff, 4000}, {GAmpS, 0},
                        {GAmpD, 0.35f}, {GAmpR, 0.15f}, {x(6, FfOn), 1}, {x(6, FfX), 0.3f}, {GVolume, 10.188f}}},
      {"Bit pluck", Ov{{o(0, OsWave), WvSquare}, {GCutoff, 2500}, {e1(EgAmt), 0.3f}, {e1(EgDec), 0.15f}, {GAmpS, 0}, {GAmpD, 0.3f},
                       {GAmpR, 0.1f}, {x(1, FfOn), 1}, {x(1, FfX), 0.5f}, {x(1, FfY), 0.4f}, {GVolume, 9.614f}}},
      // Bell
      {"Clear bell", Ov{{o(0, OsWave), WvSine}, {o(1, OsWave), WvSine}, {o(1, OsSemi), 31}, {GModKind, GkFm}, {GModAmt, 0.2f},
                        {e2(EgAmt), 0.4f}, {e2(EgDec), 2}, {GAmpS, 0}, {GAmpD, 4}, {GAmpR, 2}, {x(7, FfOn), 1}, {x(7, FfX), 0.5f}, {GVolume, 2.579f}}},
      {"Toy bell", Ov{{o(0, OsWave), WvBell}, {GOsc2Mix, 0.3f}, {o(1, OsWave), WvSine}, {o(1, OsSemi), 24}, {GAmpS, 0}, {GAmpD, 1.2f},
                      {GAmpR, 0.8f}, {x(6, FfOn), 1}, {x(6, FfX), 0.3f}, {GVolume, 9.109f}}},
      // Brass & Strings
      {"Brass stab", Ov{{GOsc2Mix, 0.5f}, {o(1, OsCents), 8}, {GOsc2Phase, 0.3f}, {GAmpA, 0.03f}, {GCutoff, 900}, {e1(EgAmt), 0.35f}, {e1(EgAtt), 0.05f},
                        {e1(EgDec), 0.4f}, {GAmpS, 0.7f}, {GAmpR, 0.2f}, {GVolume, 4.333f}}},
      {"Slow strings", Ov{{o(0, OsWave), WvSoftSaw}, {GUniVoices, 6}, {GUniDetune, 0.35f}, {GUniStereo, 1}, {GAmpA, 0.6f}, {GAmpR, 1.2f},
                          {GCutoff, 3500}, {x(2, FfOn), 1}, {x(7, FfOn), 1}, {x(7, FfX), 0.55f}, {GVolume, -3.45f}}},
      {"Horn swell", Ov{{GOsc2Mix, 0.4f}, {o(1, OsWave), WvSquare}, {o(1, OsCents), -6}, {GAmpA, 0.3f}, {GAmpR, 0.4f}, {GCutoff, 700},
                        {e1(EgAmt), 0.3f}, {e1(EgAtt), 0.4f}, {e1(EgDec), 1}, {l2(LfAmt), 0.008f}, {l2(LfRate), 5}, {GVolume, 0.094f}}},
      // Texture
      {"Noise wash", Ov{{GNoise, 0.6f}, {o(0, OsWave), WvSine}, {GAmpA, 1.5f}, {GAmpR, 2.5f}, {GCutoff, 1500}, {GReso, 0.5f},
                        {GFltType, GfBandPass}, {l1(LfAmt), 0.35f}, {l1(LfRate), 0.1f}, {x(7, FfOn), 1}, {x(7, FfX), 0.75f}, {GVolume, 4.756f}}},
      {"Bubble field", Ov{{o(0, OsWave), WvSine}, {GModKind, GkFm}, {GModAmt, 0.3f}, {o(1, OsSemi), 5}, {l1(LfDest), LdMod},
                          {l1(LfAmt), 0.5f}, {l1(LfShape), LsSquare}, {l1(LfRate), 7}, {GAmpA, 0.4f}, {GAmpR, 1.5f}, {x(6, FfOn), 1},
                          {x(7, FfOn), 1}, {GVolume, -4.809f}}},
      // Sequence
      {"Square seq", Ov{{GOsc2Mix, 0.4f}, {o(1, OsWave), WvSquare}, {o(1, OsSemi), 12}, {GOsc2Phase, 0.25f}, {GCutoff, 1500}, {GReso, 0.2f},
                        {e1(EgAmt), 0.25f}, {e1(EgDec), 0.1f}, {GAmpS, 0.3f}, {GAmpD, 0.2f}, {GAmpR, 0.1f}, {x(6, FfOn), 1}, {x(6, FfX), 0.3f},
                        {x(0, FfOn), 1}, {x(0, FfX), 0.3f}, {x(0, FfY), 0.6f}, {GVolume, 8.071f}}},
      {"Bounce seq", Ov{{o(0, OsWave), WvPulse25}, {GCutoff, 800}, {GReso, 0.2f}, {e1(EgAmt), 0.3f}, {e1(EgDec), 0.12f}, {GAmpS, 0.2f},
                        {GAmpD, 0.25f}, {GAmpR, 0.1f}, {x(6, FfOn), 1}, {x(6, FfX), 0.45f}, {x(6, FfY), 0.45f}, {x(0, FfOn), 1}, {x(0, FfX), 0.3f}, {x(0, FfY), 0.6f}, {GVolume, 7.777f}}},
      // FX
      {"Riser", Ov{{GNoise, 0.4f}, {GUniVoices, 3}, {GAmpA, 1.2f}, {GAmpR, 1}, {GCutoff, 300}, {e1(EgAmt), 0.6f}, {e1(EgAtt), 2},
                   {e1(EgDec), 0.5f}, {e2(EgDest), EdPitch}, {e2(EgAmt), 0.5f}, {e2(EgAtt), 2}, {x(7, FfOn), 1}, {x(0, FfOn), 1}, {x(0, FfX), 0.3f}, {x(0, FfY), 0.6f}, {GVolume, -0.169f}}},
      {"Laser drop", Ov{{o(0, OsWave), WvSquare}, {e2(EgDest), EdPitch}, {e2(EgAmt), 1}, {e2(EgDec), 0.25f}, {GAmpS, 0.4f}, {GAmpD, 0.5f},
                        {GAmpR, 0.2f}, {x(6, FfOn), 1}, {x(6, FfX), 0.4f}, {x(0, FfOn), 1}, {x(0, FfX), 0.3f}, {x(0, FfY), 0.6f}, {GVolume, -3.001f}}},
  };
  p.presets.insert(p.presets.end(), more.begin(), more.end());
  p.editorWidth = 1060;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  return p;
}

namespace gms {

WaveFiles parseWaveFiles(const std::string& data) {
  WaveFiles w;
  std::istringstream in(data);
  std::string line;
  if (!std::getline(in, line) || line.rfind("gms ", 0) != 0) return w;
  while (std::getline(in, line)) {
    if (line.size() < 5 || line[0] != 'w' || line[1] != ' ') continue;
    const int k = line[2] - '0';
    if (k < 0 || k >= kOscs || line[3] != ' ') continue;
    w.path[k] = line.substr(4);
  }
  return w;
}

std::string serializeWaveFiles(const WaveFiles& w) {
  std::string s;
  for (int k = 0; k < kOscs; ++k)
    if (!w.path[k].empty()) s += "w " + std::to_string(k) + " " + w.path[k] + "\n";
  return s.empty() ? "" : "gms 1\n" + s;
}

}  // namespace gms

}  // namespace gl::packs::synths
