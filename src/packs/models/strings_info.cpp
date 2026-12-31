// Gridline — "models" pack, J-22 group "strings": catalogue (Twin String,
// Plucker, Step Bass). Knob parameters keep the reference's 0..1 positions
// (shown in %); the runtimes apply the value laws (strings_dsp.cpp).
#include <string>
#include "../Packs.h"
#include "strings.h"

namespace gl::packs::models {

using namespace strs;

namespace {

ParamDesc pct(const std::string& n, double d) { return ParamDesc{n, "%", 0, 1, d, ParamKind::Continuous, ParamScale::Linear, {}}; }
ParamDesc lin(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc tog(const std::string& n, bool d) { return ParamDesc{n, "", 0, 1, d ? 1.0 : 0.0, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(const std::string& n, std::vector<std::string> c, int d) {
  double hi = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, hi, static_cast<double>(d), ParamKind::Choice, ParamScale::Linear, std::move(c)};
}
using Ov = std::vector<std::pair<int, float>>;

// ------------------------------------------------------------ Twin String
PluginInfo twinString() {
  PluginInfo p{"gl.twinstring", "Twin String", "Synth", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(TsParamCount);
  q[TsLevel] = pct("Level", 0.353);
  q[TsTune] = lin("Fine tune", "", 0, 1, 0.5);
  q[TsAmpA] = pct("Amp attack", 0);
  q[TsAmpD] = pct("Amp decay", 1);
  q[TsAmpS] = pct("Amp sustain", 1);
  q[TsAmpR] = pct("Amp release", 0);
  const char* sn[2] = {"String A ", "String B "};
  for (int s = 0; s < 2; ++s) {
    const int b = s ? TsS2Decay : TsS1Decay;
    std::string n = sn[s];
    q[static_cast<size_t>(b)] = pct(n + "decay", s ? 1 : 1);
    q[static_cast<size_t>(b + 1)] = tog(n + "invert decay", false);
    q[static_cast<size_t>(b + 2)] = pct(n + "damp offset", 0);
    q[static_cast<size_t>(b + 3)] = pct(n + "damping", 0);
    q[static_cast<size_t>(b + 4)] = pct(n + "damp shape", 0);
  }
  q[TsSaturation] = pct("Saturation", 0);
  q[TsMix] = pct("String mix", 0);
  q[TsStereo] = pct("Stereo spread", 0.5);
  q[TsCombRatio] = pct("Comb ratio", 0.5);
  q[TsCombFb] = pct("Comb feedback", 0);
  q[TsCombFbInv] = tog("Comb feedback invert", false);
  q[TsCombLevel] = pct("Comb level", 0);
  q[TsCombLevelInv] = tog("Comb level invert", false);
  q[TsLoCut] = pct("Low cut", 0);
  q[TsLoRes] = pct("Low cut reso", 0);
  q[TsHiAtk] = pct("High cut attack", 0);
  q[TsHiDec] = pct("High cut decay", 0.2);
  q[TsHiSus] = pct("High cut sustain", 0);
  q[TsHiCut] = pct("High cut", 0.5);
  q[TsHiRes] = pct("High cut reso", 0);
  q[TsNoiseLevel] = pct("Noise level", 1);
  q[TsNoiseRate] = pct("Noise rate", 0);
  q[TsDrive] = pct("Exciter drive", 0);
  q[TsEgA] = pct("Env attack", 0);
  q[TsEgD] = pct("Env decay", 1);
  q[TsEgS] = pct("Env sustain", 1);
  q[TsEgR] = pct("Env release", 1);
  q[TsLfoRate] = pct("LFO rate", 0);
  for (int k = 0; k < kTsRes; ++k) {
    std::string n = "Band " + std::to_string(k + 1);
    q[static_cast<size_t>(TsResFreq1 + k)] = pct(n + " freq", 0);
    q[static_cast<size_t>(TsResFb1 + k)] = pct(n + " feedback", 0);
    q[static_cast<size_t>(TsResOn1 + k)] = tog(n + " on", false);
  }
  q[TsDlyOn] = tog("Delay", false);
  q[TsDlyTime] = pct("Delay time", 0.5);
  q[TsDlyFb] = pct("Delay feedback", 0.6);
  q[TsDlySpeed] = pct("Delay mod rate", 0.24);
  q[TsDlyDepth] = pct("Delay mod depth", 0.2);
  q[TsDlyBlur] = pct("Delay blur", 0.5);
  q[TsDlyWet] = pct("Delay wet", 0.35);
  q[TsChoOn] = tog("Chorus", false);
  q[TsChoRate] = pct("Chorus rate", 0.5);
  q[TsChoDepth] = pct("Chorus depth", 0.5);
  q[TsChoWet] = pct("Chorus wet", 0.4);
  q[TsRevOn] = tog("Reverb", false);
  q[TsRevMix] = pct("Reverb wet", 0.5);
  q[TsRevDecay] = pct("Reverb decay", 0.5);
  q[TsRevColor] = pct("Reverb tone", 0.5);
  q[TsSpare] = pct("(unused)", 0);
  q[TsSpare].hidden = true;  // K-535: a slot of the reference layout, no control
  std::vector<std::string> srcs = {"None", "Envelope", "LFO", "Mod wheel", "Pitch bend", "Pressure", "Velocity", "Key", "Release vel"};
  std::vector<std::string> dsts = {"LFO depth",     "Level",          "Pan",           "Pitch",      "Low cut",
                                   "High cut",      "HC attack",      "HC decay",      "A decay",    "B decay",
                                   "A + B decay",   "A damping",      "B damping",     "A + B damp", "Noise rate"};
  for (int k = 0; k < kTsMods; ++k) {
    std::string n = "Mod " + std::to_string(k + 1);
    q[static_cast<size_t>(tsMod(k, TmSource))] = ch(n + " source", srcs, k == 0 ? MsVelocity : k == 1 ? MsPitchWheel : MsNone);
    q[static_cast<size_t>(tsMod(k, TmAmount))] = pct(n + " amount", k < 2 ? 1 : 0);
    q[static_cast<size_t>(tsMod(k, TmNegative))] = tog(n + " negative", false);
    q[static_cast<size_t>(tsMod(k, TmDest))] = ch(n + " target", dsts, k == 0 ? MdLevel : k == 1 ? MdPitch : MdLfoDepth);
  }
  q[TsS2Ratio] = ch("String B ratio", {"B /4", "B /3", "B /2", "B = A", "B x2", "B x3", "B x4"}, 3);
  q[TsDlySync] = ch("Delay sync", {"Free", "1/16", "1/8", "3/16", "1/4", "1/2", "3/4", "1 bar", "2 bars", "4 bars"}, 0);
  q[TsTranspose] = ch("Octave", {"-3 oct", "-2 oct", "-1 oct", "0 oct", "+1 oct", "+2 oct", "+3 oct"}, 3);
  auto mod = [](int slot, int src, float amt, int dst) {
    return Ov{{tsMod(slot, TmSource), static_cast<float>(src)}, {tsMod(slot, TmAmount), amt}, {tsMod(slot, TmDest), static_cast<float>(dst)}};
  };
  auto cat = [](Ov a, const Ov& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
  };
  p.presets = {
      {"Init", {{TsDrive, 0.5f}}},  // K-481: a driven exciter (a tighter peak for its level)
      {"Nylon pluck", {{TsLevel, 0.5f}, {TsHiCut, 0.62f}, {TsHiDec, 0.16f}, {TsS1Decay, 0.82f}, {TsS1Damp, 0.45f}, {TsS1DampOfs, 0.3f},
                       {TsMix, 0.3f}, {TsS2Decay, 0.7f}, {TsS2Damp, 0.6f}, {TsS2Ratio, 4.f}, {TsResOn1, 1.f}, {TsResFreq1, 0.3f},
                       {TsResFb1, 0.45f}, {TsResOn1 + 1, 1.f}, {TsResFreq1 + 1, 0.42f}, {TsResFb1 + 1, 0.35f}, {TsRevOn, 1.f},
                       {TsRevMix, 0.25f}}},
      {"Bowed glass", cat(Ov{{TsLevel, 0.45f}, {TsHiAtk, 0.35f}, {TsHiDec, 0.6f}, {TsHiSus, 0.55f}, {TsHiCut, 0.75f}, {TsNoiseLevel, 0.6f},
                            {TsNoiseRate, 0.8f}, {TsS1Decay, 0.97f}, {TsS1Damp, 0.25f}, {TsMix, 0.5f}, {TsS2Ratio, 4.f},
                            {TsS2Decay, 0.95f}, {TsAmpA, 0.3f}, {TsAmpR, 0.45f}, {TsChoOn, 1.f}, {TsRevOn, 1.f}, {TsRevMix, 0.45f},
                            {TsRevDecay, 0.7f}},
                          mod(2, MsLfo, 0.3f, MdHiCut))},
      {"Hammered steel", {{TsLevel, 0.5f}, {TsSaturation, 0.5f}, {TsHiCut, 0.85f}, {TsHiDec, 0.08f}, {TsNoiseLevel, 0.2f}, {TsDrive, 0.3f}, {TsS1Decay, 0.9f},
                          {TsS1Damp, 0.15f}, {TsS1Sharp, 0.5f}, {TsMix, 0.5f}, {TsS2Ratio, 3.f}, {TsS2Decay, 0.88f}, {TsS2DampOfs, 0.1f},
                          {TsStereo, 0.85f}, {TsCombLevel, 0.4f}, {TsCombFb, 0.5f}, {TsCombRatio, 0.3f}, {TsDlyOn, 1.f}, {TsDlyWet, 0.2f}}},
      {"Reed pipe", cat(Ov{{TsLevel, 0.4f}, {TsHiAtk, 0.2f}, {TsHiSus, 0.7f}, {TsHiCut, 0.55f}, {TsHiRes, 0.4f}, {TsNoiseRate, 0.5f},
                          {TsS1Decay, 1.f}, {TsS1Inv, 1.f}, {TsS1Damp, 0.5f}, {TsSaturation, 0.35f}, {TsAmpA, 0.15f}, {TsAmpR, 0.25f},
                          {TsLfoRate, 0.6f}, {TsRevOn, 1.f}, {TsRevMix, 0.3f}},
                        mod(2, MsLfo, 0.08f, MdPitch))},
      {"Muted bass", {{TsLevel, 0.95f}, {TsDrive, 0.5f}, {TsMix, 0.5f}, {TsTranspose, 2.f}, {TsHiCut, 0.4f}, {TsHiDec, 0.1f}, {TsS1Decay, 0.6f}, {TsS1Damp, 0.75f},
                      {TsS1DampOfs, 0.05f}, {TsSaturation, 0.2f}, {TsAmpR, 0.1f}}},
  };
  // K-481 bank (2026-12-14): new presets by category (levels fitted in the table below).
  const Ov rev = {{TsRevOn, 1.f}, {TsRevMix, 0.3f}};
  const Ov bow = {{TsHiAtk, 0.4f}, {TsHiDec, 0.6f}, {TsHiSus, 0.6f}, {TsNoiseLevel, 0.6f}, {TsNoiseRate, 0.8f}};
  const std::vector<PluginInfo::Preset> more = {
      // Pluck
      {"Steel guitar", cat(Ov{{TsDrive, 0.6f}, {TsHiCut, 0.7f}, {TsHiDec, 0.12f}, {TsS1Decay, 0.8f}, {TsS1Damp, 0.25f}, {TsMix, 0.3f}, {TsS2Decay, 0.78f},
                              {TsAmpR, 0.4f}}, rev)},
      {"Soft harp", cat(Ov{{TsDrive, 0.6f}, {TsHiCut, 0.5f}, {TsHiDec, 0.15f}, {TsS1Decay, 0.78f}, {TsS1Damp, 0.5f}, {TsAmpR, 0.6f}, {TsRevMix, 0.4f}}, rev)},
      {"Koto", Ov{{TsStereo, 0.85f}, {TsS2Decay, 0.7f}, {TsS2Ratio, 4.f}, {TsMix, 0.4f}, {TsHiCut, 0.75f}, {TsHiDec, 0.08f}, {TsS1Decay, 0.8f}, {TsS1Damp, 0.3f}, {TsS1Sharp, 0.f}, {TsDrive, 0.6f},
                  {TsResOn1, 1.f}, {TsResFreq1, 0.45f}, {TsResFb1, 0.4f}, {TsAmpR, 0.55f}}},
      {"Banjo", Ov{{TsStereo, 0.85f}, {TsS2Decay, 0.7f}, {TsS2Ratio, 3.f}, {TsMix, 0.5f}, {TsDrive, 0.6f}, {TsHiCut, 0.85f}, {TsHiDec, 0.05f}, {TsS1Decay, 0.72f}, {TsS1Damp, 0.2f}, {TsCombLevel, 0.35f}, {TsCombFb, 0.3f},
                   {TsCombRatio, 0.2f}, {TsAmpR, 0.55f}}},
      {"Pizzicato", cat(Ov{{TsDrive, 0.6f}, {TsHiCut, 0.45f}, {TsHiDec, 0.1f}, {TsS1Decay, 0.62f}, {TsS1Damp, 0.55f}, {TsMix, 0.4f}, {TsS2Ratio, 4.f},
                           {TsS2Decay, 0.6f}, {TsAmpR, 0.3f}}, rev)},
      {"Mandolin", Ov{{TsDrive, 0.6f}, {TsHiCut, 0.8f}, {TsHiDec, 0.06f}, {TsS1Decay, 0.68f}, {TsS1Damp, 0.25f}, {TsMix, 0.5f}, {TsStereo, 0.8f},
                      {TsChoOn, 1.f}, {TsChoWet, 0.3f}, {TsAmpR, 0.3f}}},
      {"Dulcimer", cat(Ov{{TsHiCut, 0.9f}, {TsHiDec, 0.04f}, {TsS1Decay, 0.82f}, {TsS1Damp, 0.2f}, {TsDrive, 0.6f}, {TsMix, 0.5f},
                          {TsAmpR, 0.5f}}, rev)},
      {"Muted pick", Ov{{TsStereo, 0.85f}, {TsS2Decay, 0.7f}, {TsS2Ratio, 3.f}, {TsMix, 0.4f}, {TsDrive, 0.6f}, {TsHiCut, 0.55f}, {TsHiDec, 0.08f}, {TsS1Decay, 0.72f}, {TsS1Damp, 0.6f}, {TsAmpR, 0.55f}, {TsDlyOn, 1.f},
                        {TsDlySync, 3.f}, {TsDlyWet, 0.2f}, {TsDlyFb, 0.35f}}},
      {"Wire pluck", Ov{{TsHiAtk, 0.2f}, {TsDrive, 0.6f}, {TsHiCut, 0.9f}, {TsHiDec, 0.1f}, {TsS1Decay, 0.85f}, {TsS1Damp, 0.1f}, {TsSaturation, 0.f}, {TsStereo, 0.9f},
                        {TsCombLevel, 0.3f}, {TsCombFb, 0.5f}, {TsAmpR, 0.55f}}},
      // Bass
      {"Upright bass", Ov{{TsStereo, 0.8f}, {TsS2Decay, 0.72f}, {TsS2Ratio, 3.f}, {TsMix, 0.4f}, {TsTranspose, 2.f}, {TsHiCut, 0.45f}, {TsHiDec, 0.12f}, {TsS1Decay, 0.75f}, {TsS1Damp, 0.6f}, {TsDrive, 0.6f},
                          {TsAmpR, 0.3f}}},
      {"Picked low", Ov{{TsHiAtk, 0.2f}, {TsDrive, 0.6f}, {TsTranspose, 2.f}, {TsHiCut, 0.6f}, {TsHiDec, 0.08f}, {TsS1Decay, 0.75f}, {TsS1Damp, 0.4f}, {TsSaturation, 0.f},
                        {TsAmpR, 0.4f}}},
      {"Thumb bass", Ov{{TsDrive, 0.6f}, {TsTranspose, 2.f}, {TsHiCut, 0.5f}, {TsHiDec, 0.05f}, {TsS1Decay, 0.72f}, {TsS1Damp, 0.55f}, {TsMix, 0.4f},
                        {TsS2Ratio, 3.f}, {TsS2Decay, 0.68f}, {TsAmpR, 0.3f}}},
      {"Fretless", cat(Ov{{TsDrive, 0.6f}, {TsTranspose, 2.f}, {TsHiCut, 0.5f}, {TsHiDec, 0.2f}, {TsS1Decay, 0.85f}, {TsS1Damp, 0.5f}, {TsAmpR, 0.4f},
                          {TsChoOn, 1.f}, {TsChoWet, 0.25f}}, mod(2, MsVelocity, 0.3f, MdHiCut))},
      {"Bowed bass", cat(Ov{{TsSaturation, 0.3f}, {TsDrive, 0.5f}, {TsTranspose, 2.f}, {TsHiCut, 0.5f}, {TsS1Decay, 0.97f}, {TsS1Damp, 0.4f}, {TsAmpA, 0.25f}, {TsAmpR, 0.3f}}, bow)},
      // Keys
      {"String piano", cat(Ov{{TsHiCut, 0.7f}, {TsHiDec, 0.06f}, {TsS1Decay, 0.88f}, {TsS1Damp, 0.35f}, {TsDrive, 0.6f}, {TsMix, 0.5f},
                              {TsAmpR, 0.35f}}, rev)},
      {"Harpsichord", Ov{{TsDrive, 0.6f}, {TsHiCut, 0.95f}, {TsHiDec, 0.05f}, {TsS1Decay, 0.75f}, {TsS1Damp, 0.15f}, {TsS1Sharp, 0.4f}, {TsMix, 0.4f},
                         {TsS2Ratio, 4.f}, {TsS2Decay, 0.7f}, {TsLoCut, 0.4f}, {TsAmpR, 0.2f}}},
      {"Clavichord", Ov{{TsDrive, 0.6f}, {TsHiCut, 0.65f}, {TsHiDec, 0.05f}, {TsS1Decay, 0.62f}, {TsS1Damp, 0.35f}, {TsSaturation, 0.4f}, {TsLoCut, 0.5f},
                        {TsAmpR, 0.08f}}},
      {"Felt keys", cat(Ov{{TsDrive, 0.6f}, {TsHiCut, 0.35f}, {TsHiDec, 0.1f}, {TsS1Decay, 0.8f}, {TsS1Damp, 0.7f}, {TsAmpR, 0.45f}, {TsRevMix, 0.4f}}, rev)},
      {"Tine piano", cat(Ov{{TsDrive, 0.6f}, {TsHiCut, 0.6f}, {TsHiDec, 0.05f}, {TsS1Decay, 0.85f}, {TsS1Damp, 0.3f}, {TsMix, 0.35f}, {TsS2Ratio, 6.f},
                            {TsS2Decay, 0.6f}, {TsAmpR, 0.35f}, {TsChoOn, 1.f}, {TsChoWet, 0.3f}}, rev)},
      // Bell
      {"String bell", cat(Ov{{TsDrive, 0.6f}, {TsHiCut, 0.9f}, {TsHiDec, 0.05f}, {TsS1Decay, 0.9f}, {TsS1Damp, 0.1f}, {TsMix, 0.5f}, {TsS2Ratio, 6.f},
                             {TsS2Decay, 0.88f}, {TsCombLevel, 0.4f}, {TsCombFb, 0.6f}, {TsCombRatio, 0.65f}, {TsAmpR, 0.7f}}, rev)},
      {"Glass chime", cat(Ov{{TsDrive, 0.6f}, {TsHiCut, 1.f}, {TsHiDec, 0.03f}, {TsS1Decay, 0.92f}, {TsS1Damp, 0.05f}, {TsTranspose, 4.f}, {TsResOn1, 1.f},
                             {TsResFreq1, 0.8f}, {TsResFb1, 0.5f}, {TsAmpR, 0.7f}, {TsRevMix, 0.45f}}, rev)},
      {"Bronze tone", Ov{{TsDrive, 0.6f}, {TsHiCut, 0.8f}, {TsHiDec, 0.06f}, {TsS1Decay, 0.9f}, {TsS1Damp, 0.2f}, {TsMix, 0.5f}, {TsS2Ratio, 5.f},
                         {TsS2Decay, 0.85f}, {TsCombLevel, 0.3f}, {TsCombFb, 0.5f}, {TsAmpR, 0.65f}}},
      {"Music box", cat(Ov{{TsStereo, 0.85f}, {TsS2Decay, 0.9f}, {TsS2Ratio, 5.f}, {TsMix, 0.4f}, {TsDrive, 0.6f}, {TsTranspose, 4.f}, {TsHiCut, 0.85f}, {TsHiDec, 0.04f}, {TsS1Decay, 0.95f}, {TsS1Damp, 0.15f}, {TsAmpR, 0.55f},
                           {TsDlyOn, 1.f}, {TsDlyWet, 0.2f}, {TsDlyFb, 0.3f}}, rev)},
      // Brass & Strings
      {"Solo cello", cat(cat(Ov{{TsTranspose, 2.f}, {TsHiCut, 0.5f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.4f}, {TsAmpA, 0.35f}, {TsAmpR, 0.45f},
                                {TsLfoRate, 0.6f}}, bow), mod(2, MsLfo, 0.05f, MdPitch))},
      {"Violin", cat(cat(Ov{{TsHiCut, 0.6f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.3f}, {TsAmpA, 0.3f}, {TsAmpR, 0.4f}, {TsLfoRate, 0.62f}}, bow),
                     mod(2, MsLfo, 0.06f, MdPitch))},
      {"String section", cat(Ov{{TsHiCut, 0.55f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.35f}, {TsMix, 0.5f}, {TsAmpA, 0.5f},
                                {TsAmpR, 0.55f}, {TsStereo, 1.f}, {TsChoOn, 1.f}, {TsRevOn, 1.f}, {TsRevMix, 0.4f}}, bow)},
      {"Viola swell", cat(Ov{{TsHiCut, 0.5f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.45f}, {TsAmpA, 0.65f}, {TsAmpR, 0.6f}, {TsRevOn, 1.f}}, bow)},
      {"Tremolo strings", cat(cat(Ov{{TsHiCut, 0.55f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.35f}, {TsAmpA, 0.3f}, {TsAmpR, 0.5f}, {TsLfoRate, 0.72f},
                                     {TsChoOn, 1.f}, {TsRevOn, 1.f}}, bow), mod(2, MsLfo, 0.35f, MdLevel))},
      {"Breathy horn", cat(Ov{{TsHiCut, 0.45f}, {TsHiRes, 0.3f}, {TsS1Decay, 1.f}, {TsS1Inv, 1.f}, {TsS1Damp, 0.55f}, {TsSaturation, 0.3f},
                              {TsAmpA, 0.3f}, {TsAmpR, 0.3f}, {TsHiAtk, 0.3f}, {TsHiSus, 0.65f}, {TsNoiseRate, 0.4f}}, rev)},
      // Lead
      {"Bowed lead", cat(cat(Ov{{TsHiCut, 0.65f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.25f}, {TsAmpA, 0.2f}, {TsAmpR, 0.3f}, {TsLfoRate, 0.63f},
                                {TsDlyOn, 1.f}, {TsDlyWet, 0.2f}}, bow), mod(2, MsLfo, 0.07f, MdPitch))},
      {"Clarinet", cat(Ov{{TsHiCut, 0.4f}, {TsHiSus, 0.7f}, {TsHiAtk, 0.2f}, {TsS1Decay, 1.f}, {TsS1Inv, 1.f}, {TsS1Damp, 0.4f},
                          {TsSaturation, 0.25f}, {TsAmpA, 0.2f}, {TsAmpR, 0.25f}, {TsNoiseRate, 0.4f}}, mod(2, MsLfo, 0.04f, MdPitch))},
      {"Pan flute", cat(Ov{{TsHiCut, 0.35f}, {TsHiSus, 0.6f}, {TsHiAtk, 0.3f}, {TsS1Decay, 1.f}, {TsS1Inv, 1.f}, {TsS1Damp, 0.7f},
                           {TsNoiseRate, 0.9f}, {TsAmpA, 0.3f}, {TsAmpR, 0.35f}, {TsRevOn, 1.f}}, mod(2, MsLfo, 0.03f, MdPitch))},
      {"Fiddle lead", cat(cat(Ov{{TsHiCut, 0.7f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.2f}, {TsSaturation, 0.3f}, {TsAmpA, 0.12f}, {TsAmpR, 0.25f},
                                 {TsLfoRate, 0.64f}}, bow), mod(2, MsLfo, 0.08f, MdPitch))},
      // Pad
      {"Bowed pad", cat(Ov{{TsHiCut, 0.5f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.4f}, {TsMix, 0.5f}, {TsS2Ratio, 4.f}, {TsS2Decay, 0.97f},
                           {TsAmpA, 0.75f}, {TsAmpR, 0.7f}, {TsStereo, 1.f}, {TsChoOn, 1.f}, {TsRevOn, 1.f}, {TsRevMix, 0.5f},
                           {TsRevDecay, 0.75f}}, bow)},
      {"Harmonic pad", cat(Ov{{TsHiCut, 0.65f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.2f}, {TsMix, 0.5f}, {TsS2Ratio, 5.f}, {TsS2Decay, 0.97f},
                              {TsAmpA, 0.8f}, {TsAmpR, 0.75f}, {TsResOn1, 1.f}, {TsResFreq1, 0.55f}, {TsResFb1, 0.4f}, {TsRevOn, 1.f},
                              {TsRevMix, 0.5f}}, bow)},
      {"Dark strings pad", cat(Ov{{TsTranspose, 2.f}, {TsHiCut, 0.4f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.6f}, {TsMix, 0.5f}, {TsS2Ratio, 4.f},
                                  {TsAmpA, 0.8f}, {TsAmpR, 0.75f}, {TsStereo, 1.f}, {TsRevOn, 1.f}, {TsRevMix, 0.45f}}, bow)},
      {"Echo pad", cat(Ov{{TsHiCut, 0.55f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.35f}, {TsAmpA, 0.7f}, {TsAmpR, 0.7f}, {TsDlyOn, 1.f},
                          {TsDlySync, 4.f}, {TsDlyWet, 0.3f}, {TsDlyFb, 0.5f}, {TsRevOn, 1.f}}, bow)},
      // Texture
      {"Wind harp", cat(cat(Ov{{TsHiCut, 0.7f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.15f}, {TsNoiseLevel, 0.3f}, {TsAmpA, 0.85f}, {TsAmpR, 0.8f},
                               {TsLfoRate, 0.2f}, {TsStereo, 1.f}, {TsRevOn, 1.f}, {TsRevMix, 0.6f}, {TsRevDecay, 0.8f}}, bow),
                        mod(2, MsLfo, 0.3f, MdHiCut))},
      {"Rusty drone", cat(Ov{{TsTranspose, 2.f}, {TsHiCut, 0.6f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.3f}, {TsSaturation, 0.5f}, {TsCombLevel, 0.4f},
                             {TsCombFb, 0.6f}, {TsCombRatio, 0.7f}, {TsAmpA, 0.7f}, {TsAmpR, 0.7f}, {TsRevOn, 1.f}}, bow)},
      {"Shimmer field", cat(Ov{{TsTranspose, 4.f}, {TsHiCut, 0.8f}, {TsS1Decay, 0.98f}, {TsS1Damp, 0.1f}, {TsAmpA, 0.8f}, {TsAmpR, 0.8f},
                               {TsDlyOn, 1.f}, {TsDlyWet, 0.35f}, {TsDlyFb, 0.6f}, {TsDlyBlur, 0.8f}, {TsRevOn, 1.f}, {TsRevMix, 0.6f}}, bow)},
      // Sequence
      {"Pluck sequence", Ov{{TsStereo, 0.85f}, {TsS2Decay, 0.75f}, {TsS2Ratio, 4.f}, {TsMix, 0.5f}, {TsDrive, 0.6f}, {TsHiCut, 0.65f}, {TsHiDec, 0.06f}, {TsS1Decay, 0.78f}, {TsS1Damp, 0.4f}, {TsAmpR, 0.55f}, {TsDlyOn, 1.f},
                            {TsDlySync, 3.f}, {TsDlyWet, 0.25f}, {TsDlyFb, 0.4f}}},
      // FX
      {"Scrape", cat(Ov{{TsHiCut, 0.9f}, {TsHiAtk, 0.3f}, {TsHiDec, 0.5f}, {TsHiSus, 0.3f}, {TsNoiseRate, 0.3f}, {TsS1Decay, 0.9f},
                        {TsS1Damp, 0.2f}, {TsCombLevel, 0.5f}, {TsCombFb, 0.7f}, {TsAmpR, 0.5f}, {TsRevOn, 1.f}},
                     mod(2, MsEnv, 0.5f, MdPitch))},
  };
  p.presets.insert(p.presets.end(), more.begin(), more.end());
  q[TsEngine] = ch("Engine", {"Waveguide", "Reference"}, 1);
  for (auto& pr : p.presets) pr.values.push_back({TsEngine, 0.f});  // voiced for the waveguide engine
  p.legacyModelParam = TsEngine;
  q[TsOldLoCut] = tog("Low cut as before 0.8", false);
  q[TsOldLoCut].hidden = true;  // no control: songs and presets saved before 0.8.0 keep their sound
  p.legacyDefaults.push_back({TsOldLoCut, 1.f});
  p.editorWidth = 1240;
  p.ownTitleBand = true;
  // K-481 batch 2 (2026-12-12): each preset's level, fitted to -13 LUFS on its category phrase (true peak at
  // most -0.5 dBTP): replaces the preset's own value, or adds one.
  for (const auto& [name, level] : std::initializer_list<std::pair<const char*, float>>{
      {"Bowed glass", 0.2787f},
      {"Reed pipe", 0.3309f},
      {"Nylon pluck", 0.7588f},
      {"Init", 0.7830f},
      {"Hammered steel", 0.9500f},
      // K-481 bank (2026-12-14).
      {"Steel guitar", 0.8012f},
      {"Soft harp", 0.8215f},
      {"Koto", 0.7768f},
      {"Banjo", 0.7840f},
      {"Pizzicato", 0.9198f},
      {"Mandolin", 0.8442f},
      {"Dulcimer", 0.8178f},
      {"Muted pick", 0.7830f},
      {"Wire pluck", 0.5973f},
      {"Upright bass", 0.8836f},
      {"Picked low", 0.8130f},
      {"Thumb bass", 0.9536f},
      {"Fretless", 0.7680f},
      {"Bowed bass", 0.8577f},
      {"String piano", 0.7147f},
      {"Harpsichord", 0.7405f},
      {"Clavichord", 0.7665f},
      {"Felt keys", 0.8386f},
      {"Tine piano", 0.8398f},
      {"String bell", 0.7475f},
      {"Glass chime", 0.8129f},
      {"Bronze tone", 0.6992f},
      {"Music box", 0.8080f},
      {"Solo cello", 0.4141f},
      {"Violin", 0.2736f},
      {"String section", 0.3169f},
      {"Viola swell", 0.4246f},
      {"Tremolo strings", 0.3614f},
      {"Breathy horn", 0.2900f},
      {"Bowed lead", 0.3351f},
      {"Clarinet", 0.4147f},
      {"Pan flute", 0.5053f},
      {"Fiddle lead", 0.3824f},
      {"Bowed pad", 0.4336f},
      {"Harmonic pad", 0.4307f},
      {"Dark strings pad", 0.5966f},
      {"Echo pad", 0.4140f},
      {"Wind harp", 0.4609f},
      {"Rusty drone", 0.5180f},
      {"Shimmer field", 0.4213f},
      {"Pluck sequence", 0.7944f},
      {"Scrape", 0.2444f}})
    for (auto& pr : p.presets)
      if (pr.name == name) {
        bool set = false;
        for (auto& kv : pr.values)
          if (kv.first == TsLevel) kv.second = level, set = true;
        if (!set) pr.values.push_back({TsLevel, level});
      }
  return p;
}

// --------------------------------------------------------------- Plucker
PluginInfo plucker() {
  PluginInfo p{"gl.plucker", "Pluck Model", "Synth", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(PkCount);
  q[PkDecay] = lin("Decay", "", 0, 256, 128);
  q[PkColor] = lin("Colour", "", 0, 128, 64);
  q[PkNormalize] = tog("Even decay", true);
  q[PkGate] = tog("Gate", false);
  q[PkWiden] = tog("Widen", true);
  q[PkLevel] = lin("Level", "%", 0, 2, 1);  // K-481: the output level (100 %: as before)
  p.presets = {
      {"Init", {{PkDecay, 256.f}, {PkColor, 40.f}}},  // K-481 batch 3: a long, soft pluck (the defaults peaked at -19.5 LUFS)
      {"Soft harp", {{PkDecay, 190.f}, {PkColor, 40.f}}},
      {"Bright pick", {{PkDecay, 170.f}, {PkColor, 112.f}, {PkWiden, 0.f}}},
      {"Staccato", {{PkDecay, 190.f}, {PkColor, 88.f}, {PkGate, 1.f}}},
      {"Long bell", {{PkDecay, 250.f}, {PkColor, 96.f}, {PkNormalize, 0.f}}},

      // K-481 bank (2026-12-15): target 10 (two knobs, three switches), levelled below.
      {"Warm Nylon", {{PkDecay, 205.f}, {PkColor, 60.f}, {PkLevel, 0.9986f}}},
      {"Short Bright", {{PkDecay, 130.f}, {PkColor, 108.f}, {PkWiden, 0.f}, {PkLevel, 1.4786f}}},
      {"Dark Mute", {{PkDecay, 160.f}, {PkColor, 24.f}, {PkGate, 1.f}, {PkLevel, 1.2991f}}},
      {"Low Thump", {{PkDecay, 135.f}, {PkColor, 32.f}, {PkGate, 1.f}, {PkWiden, 0.f}, {PkLevel, 1.5077f}}},
      {"Wide Shimmer", {{PkDecay, 245.f}, {PkColor, 120.f}, {PkNormalize, 0.f}, {PkLevel, 0.9200f}}},
      // K-481 batch 21 (2026-12-16): fourteen more (target 24), levelled below.
      {"Low Harp", {{PkDecay, 220.f}, {PkColor, 48.f}, {PkLevel, 0.908f}}},
      {"Bright Koto", {{PkDecay, 180.f}, {PkColor, 100.f}, {PkLevel, 1.151f}}},
      {"Muted Pick", {{PkDecay, 150.f}, {PkColor, 70.f}, {PkGate, 1.f}, {PkLevel, 1.445f}}},
      {"Long Glass", {{PkDecay, 255.f}, {PkColor, 115.f}, {PkNormalize, 0.f}, {PkLevel, 0.902f}}},
      {"Soft Mallet", {{PkDecay, 200.f}, {PkColor, 30.f}, {PkLevel, 0.924f}}},
      {"Banjo Snap", {{PkDecay, 120.f}, {PkColor, 118.f}, {PkWiden, 0.f}, {PkLevel, 1.516f}}},
      {"Mono Harp", {{PkDecay, 210.f}, {PkColor, 64.f}, {PkWiden, 0.f}, {PkLevel, 1.013f}}},
      {"Gated Bright", {{PkDecay, 200.f}, {PkColor, 110.f}, {PkGate, 1.f}, {PkLevel, 1.29f}}},
      {"Dark Bell", {{PkDecay, 240.f}, {PkColor, 50.f}, {PkNormalize, 0.f}, {PkLevel, 0.875f}}},
      {"Mid Pluck", {{PkDecay, 170.f}, {PkColor, 80.f}, {PkLevel, 1.204f}}},
      {"Short Dark", {{PkDecay, 110.f}, {PkColor, 40.f}, {PkLevel, 1.621f}}},
      {"Ringing Steel", {{PkDecay, 235.f}, {PkColor, 100.f}, {PkLevel, 0.961f}}},
      {"Felt Keys", {{PkDecay, 180.f}, {PkColor, 20.f}, {PkGate, 1.f}, {PkLevel, 1.019f}}},
      {"Bright Bell", {{PkDecay, 248.f}, {PkColor, 124.f}, {PkNormalize, 0.f}, {PkWiden, 0.f}, {PkLevel, 0.916f}}},
  };
  p.editorWidth = 520;
  p.ownTitleBand = true;
  // K-481 batch 3 (2026-12-12): each failing preset's level (the new Level), fitted to -13 LUFS on its category
  // phrase (true peak at most -0.5 dBTP): replaces the preset's own value, or adds one.
  for (const auto& [name, level] : std::initializer_list<std::pair<const char*, float>>{
      {"Init", 1.0319f}})
    for (auto& pr : p.presets)
      if (pr.name == name) {
        bool set = false;
        for (auto& kv : pr.values)
          if (kv.first == PkLevel) kv.second = level, set = true;
        if (!set) pr.values.push_back({PkLevel, level});
      }
  return p;
}

// ------------------------------------------------------------- Step Bass
PluginInfo stepBass() {
  PluginInfo p{"gl.stepbass", "Step Bass", "Synth", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(SbCount);
  // Defaults: the reference's empty-program patch.
  static const float d[SbPatchCount] = {0.5f, 0.0f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.1f, 0.5f, 0.0f,
                                        0.0f, 0.2f, 1.0f, 0.25f, 0.0f, 0.497f, 1.0f, 0.303f, 0.01f, 0.496f, 0.834f, 0.496f, 0.695f,
                                        0.0f, 0.5f, 0.5f, 1.0f, 0.5f, 0.0f, 1.0f, 0.444f, 0.605f, 0.045f, 0.253f, 0.762f, 0.5f, 0.0f,
                                        0.0f};
  static const char* n[SbPatchCount] = {
      "Tuning",         "Saw / pulse",     "Cutoff",          "Key follow",      "Resonance",       "Env mod",     "Decay",
      "Accent",         "Volume",          "High pass",       "Min decay",       "Pulse width",     "PWM rate",    "PWM depth",
      "Reverb",         "Reverb low cut",  "Reverb high cut", "Reverb predelay", "Reverb pre fdbk", "Reverb size", "Reverb diffusion",
      "Reverb decay",   "Reverb damping",  "Reverb width",    "Reverb dry",      "Reverb early",    "Reverb wet",  "Distortion",
      "Dist high pass", "Dist drive",      "Dist tone",       "Dist volume",     "Delay",           "Delay sync",  "Delay amount",
      "Delay time",     "Delay right tap", "Delay feedback",  "Delay tone",      "Delay stereo",    "Clicks",
      "Classic pulse"};
  for (int k = 0; k < SbPatchCount; ++k) {
    const bool sw = k == SbRevOn || k == SbDistOn || k == SbDlyOn || k == SbDlySync || k == SbClassicPulse;
    q[static_cast<size_t>(k)] = sw ? tog(n[k], d[k] >= 0.5f) : pct(n[k], d[k]);
  }
  q[SbProgram] = lin("Program", "", 0, kSbPrograms - 1, 0);
  q[SbSeqOn] = tog("Sequencer", false);
  q[SbRoot] = lin("Sequence key", "note", 0, 127, 60);
  q[SbTempoMode] = ch("Tempo", {"Song", "Own"}, 0);
  q[SbBpm] = lin("Own tempo", "", 10, 522, 125);
  p.presets = {
      {"Init", {}},
      {"Squelch", {{SbCutoff, 0.25f}, {SbReso, 0.9f}, {SbEnvMod, 0.85f}, {SbDecay, 0.35f}, {SbAccent, 0.8f}}},
      {"Round square", {{SbWave, 1.f}, {SbCutoff, 0.45f}, {SbReso, 0.3f}, {SbEnvMod, 0.35f}, {SbDecay, 0.6f}}},
      {"Driven line", {{SbCutoff, 0.35f}, {SbReso, 0.7f}, {SbEnvMod, 0.65f}, {SbDistOn, 1.f}, {SbDistDrive, 0.7f}, {SbDistVolume, 0.4f}}},
      {"Dub echo", {{SbCutoff, 0.3f}, {SbReso, 0.6f}, {SbDlyOn, 1.f}, {SbDlyAmount, 0.45f}, {SbDlyFeedback, 0.55f}, {SbRevOn, 1.f}}},

      // K-481 bank (2026-12-14): new presets by category, levelled below.
      {"Deep Acid", {{SbCutoff, 0.2f}, {SbReso, 0.75f}, {SbEnvMod, 0.6f}, {SbDecay, 0.5f}, {SbAccent, 0.6f}, {SbVolume, 0.5548f}}},
      {"Rubber Step", {{SbCutoff, 0.3f}, {SbReso, 0.55f}, {SbEnvMod, 0.5f}, {SbDecay, 0.3f}, {SbVolume, 0.4746f}}},
      {"Soft Square Step", {{SbWave, 1.f}, {SbCutoff, 0.35f}, {SbReso, 0.15f}, {SbEnvMod, 0.25f}, {SbDecay, 0.7f}, {SbVolume, 0.4421f}}},
      {"Pulse Step", {{SbWave, 1.f}, {SbPulseWidth, 0.3f}, {SbCutoff, 0.4f}, {SbReso, 0.4f}, {SbEnvMod, 0.45f}, {SbDecay, 0.45f}, {SbVolume, 0.3959f}}},
      {"PWM Step", {{SbWave, 1.f}, {SbLfoRate, 0.4f}, {SbLfoPw, 0.5f}, {SbCutoff, 0.42f}, {SbReso, 0.3f}, {SbEnvMod, 0.35f}, {SbVolume, 0.4105f}}},
      {"Screech", {{SbCutoff, 0.35f}, {SbReso, 0.95f}, {SbEnvMod, 0.9f}, {SbDecay, 0.25f}, {SbAccent, 0.9f}, {SbVolume, 0.4019f}}},
      {"Mellow Step", {{SbCutoff, 0.25f}, {SbReso, 0.2f}, {SbEnvMod, 0.3f}, {SbDecay, 0.65f}, {SbVolume, 0.6739f}}},
      {"Fuzz Line", {{SbCutoff, 0.3f}, {SbReso, 0.6f}, {SbEnvMod, 0.6f}, {SbDistOn, 1.f}, {SbDistDrive, 0.85f}, {SbDistTone, 0.4f}, {SbDistVolume, 0.35f}, {SbVolume, 0.4414f}}},
      {"Thin Step", {{SbCutoff, 0.5f}, {SbReso, 0.5f}, {SbEnvMod, 0.4f}, {SbHighPass, 0.7f}, {SbDecay, 0.35f}, {SbVolume, 0.5621f}}},
      {"Click Step", {{SbCutoff, 0.32f}, {SbReso, 0.65f}, {SbEnvMod, 0.55f}, {SbClicks, 1.f}, {SbDecay, 0.3f}, {SbVolume, 0.4597f}}},
      {"Slow Fall", {{SbCutoff, 0.22f}, {SbReso, 0.7f}, {SbEnvMod, 0.75f}, {SbDecay, 0.9f}, {SbMinDecay, 0.4f}, {SbVolume, 0.4800f}}},
      {"Tight Blip", {{SbCutoff, 0.3f}, {SbReso, 0.5f}, {SbEnvMod, 0.7f}, {SbDecay, 0.1f}, {SbMinDecay, 0.f}, {SbVolume, 0.4905f}}},
      {"Room Step", {{SbCutoff, 0.3f}, {SbReso, 0.6f}, {SbEnvMod, 0.55f}, {SbRevOn, 1.f}, {SbRevWet, 0.3f}, {SbVolume, 0.4600f}}},
      {"Ping Step", {{SbCutoff, 0.3f}, {SbReso, 0.65f}, {SbEnvMod, 0.6f}, {SbDlyOn, 1.f}, {SbDlySync, 1.f}, {SbDlyAmount, 0.35f}, {SbDlyStereo, 0.9f}, {SbVolume, 0.4377f}}},
      {"Classic Pulse Step", {{SbWave, 1.f}, {SbClassicPulse, 1.f}, {SbCutoff, 0.38f}, {SbReso, 0.5f}, {SbEnvMod, 0.5f}, {SbVolume, 0.4378f}}},
      {"Hard Accent", {{SbCutoff, 0.28f}, {SbReso, 0.8f}, {SbEnvMod, 0.7f}, {SbAccent, 1.f}, {SbDecay, 0.4f}, {SbVolume, 0.3886f}}},
      {"Low Rumble", {{SbCutoff, 0.15f}, {SbReso, 0.4f}, {SbEnvMod, 0.25f}, {SbDecay, 0.8f}, {SbDistOn, 1.f}, {SbDistDrive, 0.5f}, {SbDistVolume, 0.45f}, {SbVolume, 0.8192f}}},
      {"Square Fuzz", {{SbWave, 1.f}, {SbCutoff, 0.4f}, {SbReso, 0.4f}, {SbEnvMod, 0.5f}, {SbDistOn, 1.f}, {SbDistDrive, 0.7f}, {SbDistVolume, 0.4f}, {SbVolume, 0.2921f}}},
      {"Acid Lead", {{SbTune, 1.f}, {SbCutoff, 0.45f}, {SbReso, 0.8f}, {SbEnvMod, 0.6f}, {SbDecay, 0.5f}, {SbDlyOn, 1.f}, {SbDlyAmount, 0.3f}, {SbVolume, 0.4258f}}},
      {"Square Lead Step", {{SbTune, 1.f}, {SbWave, 1.f}, {SbCutoff, 0.55f}, {SbReso, 0.3f}, {SbEnvMod, 0.3f}, {SbDecay, 0.7f}, {SbRevOn, 1.f}, {SbRevWet, 0.25f}, {SbVolume, 0.3086f}}},
      {"Squelch Lead", {{SbTune, 1.f}, {SbCutoff, 0.4f}, {SbReso, 0.9f}, {SbEnvMod, 0.8f}, {SbDistOn, 1.f}, {SbDistDrive, 0.5f}, {SbDistVolume, 0.4f}, {SbVolume, 0.4561f}}},
      {"Pluck Step", {{SbTune, 1.f}, {SbCutoff, 0.3f}, {SbReso, 0.5f}, {SbEnvMod, 0.8f}, {SbDecay, 0.2f}, {SbRevOn, 1.f}, {SbRevWet, 0.3f}, {SbVolume, 0.6184f}}},
      {"Square Pluck Step", {{SbTune, 1.f}, {SbWave, 1.f}, {SbCutoff, 0.35f}, {SbReso, 0.4f}, {SbEnvMod, 0.7f}, {SbDecay, 0.25f}, {SbDlyOn, 1.f}, {SbDlyAmount, 0.3f}, {SbVolume, 0.4535f}}},
      {"Echo Pluck Step", {{SbTune, 1.f}, {SbCutoff, 0.35f}, {SbReso, 0.6f}, {SbEnvMod, 0.7f}, {SbDecay, 0.25f}, {SbDlyOn, 1.f}, {SbDlyAmount, 0.45f}, {SbDlyFeedback, 0.6f}, {SbVolume, 0.4881f}}},
      {"Acid Wash", {{SbCutoff, 0.3f}, {SbReso, 0.85f}, {SbEnvMod, 0.6f}, {SbDecay, 0.8f}, {SbRevOn, 1.f}, {SbRevWet, 0.6f}, {SbRevDecay, 0.7f}, {SbDlyOn, 1.f}, {SbDlyAmount, 0.4f}, {SbVolume, 0.4447f}}},
      {"Zap Step", {{SbTune, 1.f}, {SbCutoff, 0.6f}, {SbReso, 0.95f}, {SbEnvMod, 1.f}, {SbDecay, 0.15f}, {SbAccent, 1.f}, {SbVolume, 0.3677f}}},
      {"Grind", {{SbCutoff, 0.4f}, {SbReso, 0.5f}, {SbEnvMod, 0.7f}, {SbDistOn, 1.f}, {SbDistDrive, 0.7f}, {SbDistTone, 0.7f}, {SbDistVolume, 0.55f}, {SbDistHp, 1.f}, {SbVolume, 0.4085f}}},
  };
  p.midiOutput = true;  // K-438: the sequence goes out on the channel's MIDI output port
  p.sequencerParams = {SbSeqOn};
  p.editorWidth = 920;
  p.ownTitleBand = true;
  // K-481 batch 2 (2026-12-12): each preset's level, fitted to -13 LUFS on its category phrase (true peak at
  // most -0.5 dBTP): replaces the preset's own value, or adds one.
  for (const auto& [name, level] : std::initializer_list<std::pair<const char*, float>>{
      {"Init", 0.4605f},
      {"Squelch", 0.4192f},
      {"Round square", 0.3993f},
      {"Driven line", 0.3255f},
      {"Dub echo", 0.4253f}})
    for (auto& pr : p.presets)
      if (pr.name == name) {
        bool set = false;
        for (auto& kv : pr.values)
          if (kv.first == SbVolume) kv.second = level, set = true;
        if (!set) pr.values.push_back({SbVolume, level});
      }
  return p;
}

}  // namespace

void appendStringsInfos(std::vector<PluginInfo>& v) {
  v.push_back(twinString());
  v.push_back(plucker());
  v.push_back(stepBass());
}

}  // namespace gl::packs::models
