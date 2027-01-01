// Gridline — "synths" pack, J-22 group "va": catalogue entries and factory
// presets of Twin VA, Saw Swarm, and Finger Bass. Parameter index =
// the reference control tag; each value is linear in the reference control's
// normalized position (unit "%" = 0..1, bipolar knobs −1..1, pitch in
// semitones / cents, selectors as choices).
#include <string>
#include <utility>
#include <vector>
#include "../Packs.h"
#include "va.h"

namespace gl::packs::synths {

namespace {

using namespace va;

ParamDesc pct(const std::string& n, double d) { return ParamDesc{n, "%", 0, 1, d, ParamKind::Continuous, ParamScale::Linear, {}}; }
ParamDesc bip(const std::string& n, double d) { return ParamDesc{n, "%", -1, 1, d, ParamKind::Continuous, ParamScale::Linear, {}}; }
ParamDesc lin(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc tog(const std::string& n, bool d) { return ParamDesc{n, "", 0, 1, d ? 1.0 : 0.0, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(const std::string& n, std::vector<std::string> c, int d) {
  const double hi = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, hi, static_cast<double>(d), ParamKind::Choice, ParamScale::Linear, std::move(c)};
}
ParamDesc num(const std::string& n, double mn, double mx, double d) {
  return ParamDesc{n, "", mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}

PluginInfo twinVaInfo() {
  PluginInfo p{"gl.twinva", "Twin VA", "Synth", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(TwCount);
  const std::vector<std::string> shapes = {"Saw", "Pulse"};
  const std::vector<std::string> dest5 = {"Cutoff", "Pitch A", "Pitch A+B", "Width A", "Width A+B"};
  q[TwAShape] = ch("Osc A shape", shapes, 0);
  q[TwAPw] = pct("Osc A width", 1);
  q[TwSync] = tog("Osc B sync", false);
  q[TwRing] = tog("Osc B ring", false);
  q[TwBShape] = ch("Osc B shape", shapes, 0);
  q[TwBPw] = pct("Osc B width", 1);
  q[TwBPitch] = lin("Osc B pitch", "st", -24, 24, 0);
  q[TwBDetune] = lin("Osc B detune", "ct", 0, 50, 0);
  q[TwBalance] = pct("Osc balance", 0);
  q[TwNoise] = pct("Noise balance", 0);
  q[TwEgAmt] = bip("Env amount", 0);
  q[TwEgA] = pct("Env attack", 0);
  q[TwEgD] = pct("Env decay", 1);
  q[TwEgS] = pct("Env sustain", 1);
  q[TwEgR] = pct("Env release", 1);
  q[TwGain] = lin("Gain", "dB", -20, 10, -5);
  q[TwFine] = lin("Fine", "ct", -100, 100, 0);
  q[TwTranspose] = lin("Transpose", "st", -24, 24, 0);
  q[TwCutoff] = pct("Cutoff", 1);
  q[TwReso] = pct("Resonance", 0);
  q[TwKeyTrk] = pct("Key tracking", 0);
  q[TwVelTrk] = pct("Velocity tracking", 0);
  q[TwAmpA] = pct("Amp attack", 0);
  q[TwAmpD] = pct("Amp decay", 1);
  q[TwAmpS] = pct("Amp sustain", 1);
  q[TwAmpR] = pct("Amp release", 0);
  q[TwLfoAmt] = bip("LFO amount", 0);
  q[TwLfoRetrig] = tog("LFO retrigger", false);
  q[TwLfoRate] = pct("LFO rate", 0.2);
  q[TwUniDetune] = pct("Unison detune", 0.1);
  q[TwUniPan] = pct("Unison spread", 0);
  q[TwDlyOn] = tog("Delay", false);
  q[TwDlyL] = pct("Delay left", 3.0 / 7.0);
  q[TwDlyR] = pct("Delay right", 3.0 / 7.0);
  q[TwDlyFb] = pct("Delay feedback", 0.5);
  q[TwDlyDepth] = pct("Delay depth", 0.3);
  q[TwDlyLoCut] = pct("Delay low cut", 0);
  q[TwDlyHiCut] = pct("Delay high cut", 1);
  q[TwDlyWet] = pct("Delay wet", 0.5);
  q[TwChoOn] = tog("Chorus", false);
  q[TwChoRate] = pct("Chorus rate", 0.5);
  q[TwChoDepth] = pct("Chorus depth", 0.5);
  q[TwChoWet] = pct("Chorus wet", 0.4);
  q[TwMwAmt] = bip("Wheel amount", 0);
  q[TwMono] = tog("Mono", false);
  q[TwOctaver] = tog("Octaver", false);
  q[TwGlide] = pct("Glide", 0);
  q[TwGateMix] = pct("Gate mix", 0);
  q[TwGateSmooth] = pct("Gate smooth", 0);
  for (int k = 0; k < kTwGateSteps; ++k) q[TwGate1 + k] = tog("Gate step " + std::to_string(k + 1), k % 2 == 0);
  q[TwEgDest] = ch("Env target", dest5, TdCutoff);
  q[TwFltMode] = ch("Filter mode", {"Low pass", "Band pass", "High pass"}, TfLow);
  q[TwLfoDest] = ch("LFO target", {"Cutoff", "Pitch A", "Pitch A+B", "Width A", "Width A+B", "Pan"}, TdCutoff);
  q[TwLfoShape] = ch("LFO shape", {"Saw", "Pulse", "Triangle", "Sine", "Random"}, TlTriangle);
  q[TwArpMode] = ch("Arpeggiator", {"Off", "Up", "Down", "Up + down", "Random"}, TaOff);
  q[TwArpRange] = ch("Arp range", {"1 oct", "2 oct", "3 oct", "4 oct"}, 0);
  q[TwMwDest] = ch("Wheel target", {"Cutoff", "LFO amount", "Pitch A", "Width A", "Width A+B"}, TmCutoff);
  q[TwGlideHeld] = tog("Glide held notes", false);
  q[TwGlideStatic] = tog("Glide constant time", false);
  q[TwModWheel] = pct("Mod wheel", 0);
  q[TwUnison] = num("Unison", 0, 6, 0);
  q[TwPoly] = num("Polyphony", 0, 63, 15);
  q[TwArpSync] = num("Arp step", 0, 6, 1);
  q[TwBendRange] = num("Bend range", 0, 11, 1);
  q[TwGateSync] = num("Gate step", 0, 6, 0);
  q[TwLfoSync] = num("LFO sync", 0, 10, 0);
  // Integer wheels are stored as raw indices (the reference's digit wheels).
  for (int k : {TwUnison, TwPoly, TwArpSync, TwBendRange, TwGateSync, TwLfoSync}) q[static_cast<size_t>(k)].kind = ParamKind::Continuous;
  using V = std::vector<std::pair<int, float>>;
  auto preset = [&](const char* n, V v) { p.presets.push_back({n, std::move(v)}); };
  preset("Init", {});
  preset("Rubber Bass", {{TwGain, -0.2f}, {TwAShape, 1}, {TwAPw, 0.42f}, {TwBShape, 1}, {TwBPw, 0.25f}, {TwBalance, 0.5f}, {TwEgAmt, 0.64f}, {TwEgD, 0.55f},
                         {TwEgS, 0.2f}, {TwEgR, 0.38f}, {TwCutoff, 0.12f}, {TwReso, 0.2f}, {TwAmpD, 0.65f}, {TwAmpS, 0.8f}, {TwAmpR, 0.3f},
                         {TwTranspose, -12}, {TwMono, 1}, {TwGlide, 0.18f}, {TwGlideHeld, 1}});
  preset("Gated Choir", {{TwGain, 1.f}, {TwBalance, 0.5f}, {TwBPitch, 7}, {TwBDetune, 8}, {TwUnison, 3}, {TwUniDetune, 0.3f},
                         {TwUniPan, 0.7f}, {TwCutoff, 0.55f}, {TwAmpA, 0.3f}, {TwAmpR, 0.5f}, {TwGateMix, 1}, {TwGateSmooth, 0.2f},
                         {TwChoOn, 1}, {TwDlyOn, 1}, {TwDlyWet, 0.3f}});
  preset("Sync Lead", {{TwSync, 1}, {TwBalance, 1}, {TwBPitch, 12}, {TwEgDest, TdFreqAB}, {TwEgAmt, 0.4f}, {TwEgD, 0.5f}, {TwEgS, 0},
                       {TwCutoff, 0.75f}, {TwReso, 0.3f}, {TwMono, 1}, {TwGlide, 0.15f}, {TwLfoDest, TdFreqA}, {TwLfoShape, TlSine},
                       {TwLfoAmt, 0.04f}, {TwLfoRate, 0.55f}, {TwDlyOn, 1}, {TwDlyWet, 0.25f}});
  preset("Arp Pluck", {{TwAShape, 1}, {TwAPw, 0.7f}, {TwEgAmt, 0.7f}, {TwEgD, 0.4f}, {TwEgS, 0}, {TwCutoff, 0.2f}, {TwReso, 0.4f},
                       {TwAmpD, 0.45f}, {TwAmpS, 0}, {TwAmpR, 0.3f}, {TwArpMode, TaUpDown}, {TwArpRange, 1}, {TwArpSync, 0},
                       {TwDlyOn, 1}, {TwDlyWet, 0.35f}});
  // K-481 bank (2026-12-13): the rest of the 48. Gain is fitted to -13 LUFS on the category phrase.
  // Bass
  preset("Pulse Floor", {{TwAShape, 1}, {TwAPw, 0.5f}, {TwCutoff, 0.18f}, {TwEgAmt, 0.3f}, {TwEgD, 0.4f}, {TwEgS, 0.3f}, {TwMono, 1},
                         {TwTranspose, -12}, {TwAmpR, 0.15f}, {TwGain, -1.991f}});
  preset("Detuned Low", {{TwBalance, 0.5f}, {TwBDetune, 14}, {TwCutoff, 0.22f}, {TwReso, 0.25f}, {TwEgAmt, 0.5f}, {TwEgD, 0.35f},
                         {TwEgS, 0.15f}, {TwMono, 1}, {TwTranspose, -12}, {TwGain, 2.8f}});
  preset("Octave Bass", {{TwBalance, 0.45f}, {TwBPitch, -12}, {TwCutoff, 0.25f}, {TwEgAmt, 0.4f}, {TwEgD, 0.3f}, {TwEgS, 0.2f},
                         {TwMono, 1}, {TwAmpR, 0.12f}, {TwGain, 3.43f}});
  preset("Resonant Drop", {{TwCutoff, 0.1f}, {TwReso, 0.7f}, {TwEgAmt, 0.75f}, {TwEgD, 0.3f}, {TwEgS, 0}, {TwMono, 1}, {TwGlide, 0.12f},
                           {TwTranspose, -12}, {TwGain, -0.984f}});
  preset("Soft Pick", {{TwAShape, 1}, {TwAPw, 0.35f}, {TwCutoff, 0.15f}, {TwEgAmt, 0.55f}, {TwEgD, 0.25f}, {TwEgS, 0}, {TwAmpD, 0.5f},
                       {TwAmpS, 0.4f}, {TwVelTrk, 0.6f}, {TwTranspose, -12}, {TwGain, 2.154f}});
  preset("Ring Bass", {{TwRing, 1}, {TwBalance, 0.35f}, {TwBPitch, 7}, {TwCutoff, 0.3f}, {TwEgAmt, 0.4f}, {TwEgD, 0.3f}, {TwEgS, 0.2f},
                       {TwMono, 1}, {TwTranspose, -12}, {TwGain, 4.248f}});
  preset("Sync Bass", {{TwSync, 1}, {TwBalance, 0.8f}, {TwBPitch, 7}, {TwEgDest, TdFreqAB}, {TwEgAmt, 0.3f}, {TwEgD, 0.25f}, {TwEgS, 0},
                       {TwCutoff, 0.35f}, {TwMono, 1}, {TwTranspose, -12}, {TwGain, 5.106f}});
  // Lead
  preset("Warm Lead", {{TwBalance, 0.5f}, {TwBDetune, 7}, {TwCutoff, 0.5f}, {TwReso, 0.15f}, {TwMono, 1}, {TwGlide, 0.1f},
                       {TwLfoDest, TdFreqAB}, {TwLfoShape, TlSine}, {TwLfoAmt, 0.03f}, {TwLfoRate, 0.5f}, {TwDlyOn, 1}, {TwDlyWet, 0.2f}, {TwGain, 10}});
  preset("Thin Pulse Lead", {{TwAShape, 1}, {TwAPw, 0.2f}, {TwCutoff, 0.7f}, {TwMono, 1}, {TwLfoDest, TdPwA}, {TwLfoAmt, 0.3f},
                             {TwLfoRate, 0.35f}, {TwDlyOn, 1}, {TwDlyWet, 0.2f}, {TwGain, -4.512f}});
  preset("Octaver Lead", {{TwOctaver, 1}, {TwCutoff, 0.6f}, {TwReso, 0.2f}, {TwMono, 1}, {TwGlide, 0.08f}, {TwChoOn, 1}, {TwGain, -2.147f}});
  preset("Unison Lead", {{TwUnison, 3}, {TwUniDetune, 0.25f}, {TwUniPan, 0.6f}, {TwCutoff, 0.65f}, {TwMono, 1}, {TwDlyOn, 1},
                         {TwDlyWet, 0.25f}, {TwGain, 0.927f}});
  preset("Bright Sync", {{TwSync, 1}, {TwBalance, 1}, {TwBPitch, 19}, {TwCutoff, 0.85f}, {TwMono, 1}, {TwLfoDest, TdFreqA},
                         {TwLfoShape, TlTriangle}, {TwLfoAmt, 0.15f}, {TwLfoRate, 0.25f}, {TwGain, -4.505f}});
  // Pad
  preset("Fifth Pad", {{TwBalance, 0.5f}, {TwBPitch, 7}, {TwBDetune, 6}, {TwCutoff, 0.4f}, {TwAmpA, 0.5f}, {TwAmpR, 0.55f},
                       {TwChoOn, 1}, {TwChoWet, 0.5f}, {TwGain, 3.432f}});
  preset("Unison Haze", {{TwUnison, 5}, {TwUniDetune, 0.35f}, {TwUniPan, 1}, {TwCutoff, 0.45f}, {TwAmpA, 0.45f}, {TwAmpR, 0.6f},
                         {TwChoOn, 1}, {TwGain, -1.682f}});
  preset("Slow Filter Pad", {{TwBalance, 0.5f}, {TwBDetune, 10}, {TwCutoff, 0.3f}, {TwReso, 0.3f}, {TwEgAmt, 0.5f}, {TwEgA, 0.45f},
                             {TwEgD, 0.7f}, {TwEgS, 0.4f}, {TwAmpA, 0.4f}, {TwAmpR, 0.55f}, {TwGain, -3.83f}});
  preset("Pulse Choir", {{TwAShape, 1}, {TwBShape, 1}, {TwAPw, 0.4f}, {TwBPw, 0.6f}, {TwBalance, 0.5f}, {TwCutoff, 0.35f},
                         {TwLfoDest, TdPwAB}, {TwLfoAmt, 0.35f}, {TwLfoRate, 0.2f}, {TwAmpA, 0.4f}, {TwAmpR, 0.5f}, {TwChoOn, 1}, {TwGain, 1.518f}});
  preset("Band Pass Air", {{TwFltMode, TfBand}, {TwCutoff, 0.5f}, {TwReso, 0.35f}, {TwNoise, 0.15f}, {TwUnison, 2}, {TwAmpA, 0.5f},
                           {TwAmpR, 0.6f}, {TwDlyOn, 1}, {TwDlyWet, 0.3f}, {TwGain, -1.567f}});
  preset("Moving Pad", {{TwBalance, 0.5f}, {TwBDetune, 9}, {TwCutoff, 0.3f}, {TwReso, 0.25f}, {TwLfoAmt, 0.2f}, {TwLfoRate, 0.12f},
                        {TwLfoShape, TlSine}, {TwAmpA, 0.45f}, {TwAmpR, 0.55f}, {TwChoOn, 1}, {TwGain, 7.219f}});
  // Keys
  preset("Poly Keys", {{TwBalance, 0.4f}, {TwBDetune, 5}, {TwCutoff, 0.3f}, {TwEgAmt, 0.4f}, {TwEgD, 0.5f}, {TwEgS, 0.1f}, {TwAmpD, 0.65f},
                       {TwAmpS, 0.3f}, {TwAmpR, 0.3f}, {TwVelTrk, 0.5f}, {TwGain, 0.075f}});
  preset("Square Organ", {{TwAShape, 1}, {TwBShape, 1}, {TwAPw, 0.5f}, {TwBPw, 0.5f}, {TwBPitch, 12}, {TwBalance, 0.4f},
                          {TwCutoff, 0.45f}, {TwAmpR, 0.1f}, {TwChoOn, 1}, {TwGain, -1.692f}});
  preset("Hollow Keys", {{TwAShape, 1}, {TwAPw, 0.3f}, {TwFltMode, TfBand}, {TwCutoff, 0.45f}, {TwReso, 0.2f}, {TwAmpD, 0.6f},
                         {TwAmpS, 0.2f}, {TwAmpR, 0.3f}, {TwGain, -1}});
  preset("Bright Stab", {{TwBalance, 0.5f}, {TwBPitch, 12}, {TwCutoff, 0.3f}, {TwEgAmt, 0.45f}, {TwEgD, 0.3f}, {TwEgS, 0.1f}, {TwAmpD, 0.5f},
                         {TwAmpS, 0.15f}, {TwAmpR, 0.2f}, {TwGain, 2.222f}});
  // Pluck
  preset("Short Pluck", {{TwCutoff, 0.15f}, {TwEgAmt, 0.7f}, {TwEgD, 0.3f}, {TwEgS, 0}, {TwAmpD, 0.4f}, {TwAmpS, 0}, {TwAmpR, 0.25f}, {TwGain, 2.94f}});
  preset("Wide Pluck", {{TwUnison, 2}, {TwUniPan, 1}, {TwCutoff, 0.2f}, {TwEgAmt, 0.6f}, {TwEgD, 0.35f}, {TwEgS, 0}, {TwAmpD, 0.45f},
                        {TwAmpS, 0}, {TwAmpR, 0.3f}, {TwDlyOn, 1}, {TwDlyWet, 0.25f}, {TwGain, 2.335f}});
  preset("Resonant Pluck", {{TwAShape, 1}, {TwAPw, 0.5f}, {TwCutoff, 0.12f}, {TwReso, 0.6f}, {TwEgAmt, 0.75f}, {TwEgD, 0.28f}, {TwEgS, 0},
                            {TwAmpD, 0.4f}, {TwAmpS, 0}, {TwAmpR, 0.25f}, {TwGain, -2.362f}});
  preset("Muted Pick", {{TwBalance, 0.5f}, {TwBDetune, 8}, {TwCutoff, 0.45f}, {TwEgAmt, 0}, {TwAmpD, 0.55f}, {TwAmpS, 0.4f},
                        {TwAmpR, 0.12f}, {TwGain, 8.211f}});
  preset("Delay Pluck", {{TwAShape, 1}, {TwAPw, 0.3f}, {TwCutoff, 0.25f}, {TwEgAmt, 0.5f}, {TwEgD, 0.3f}, {TwEgS, 0}, {TwAmpD, 0.4f},
                         {TwAmpS, 0.15f}, {TwAmpR, 0.3f}, {TwDlyOn, 1}, {TwDlyWet, 0.35f}, {TwDlyFb, 0.55f}, {TwGain, -0.497f}});
  // Bell
  preset("Ring Bell", {{TwRing, 1}, {TwBalance, 0.6f}, {TwBPitch, 19}, {TwCutoff, 0.7f}, {TwAmpD, 0.75f}, {TwAmpS, 0}, {TwAmpR, 0.6f},
                       {TwDlyOn, 1}, {TwDlyWet, 0.25f}, {TwGain, 2.505f}});
  preset("Glass Ring", {{TwRing, 1}, {TwBalance, 0.5f}, {TwBPitch, 24}, {TwBDetune, 12}, {TwCutoff, 0.8f}, {TwAmpD, 0.7f}, {TwAmpS, 0},
                        {TwAmpR, 0.55f}, {TwChoOn, 1}, {TwGain, 0.613f}});
  preset("Sync Chime", {{TwSync, 1}, {TwBalance, 1}, {TwBPitch, 31}, {TwCutoff, 0.6f}, {TwAmpD, 0.65f}, {TwAmpS, 0}, {TwAmpR, 0.5f},
                        {TwDlyOn, 1}, {TwDlyWet, 0.3f}, {TwGain, 5.953f}});
  preset("Dark Bell", {{TwRing, 1}, {TwBalance, 0.4f}, {TwBPitch, 5}, {TwBDetune, 20}, {TwCutoff, 0.55f}, {TwAmpD, 0.8f}, {TwAmpS, 0},
                       {TwAmpR, 0.65f}, {TwGain, 2.392f}});
  // Brass & Strings
  preset("Saw Strings", {{TwBalance, 0.5f}, {TwBDetune, 12}, {TwCutoff, 0.4f}, {TwAmpA, 0.35f}, {TwAmpR, 0.45f}, {TwChoOn, 1},
                         {TwChoWet, 0.6f}, {TwGain, 0.635f}});
  preset("Brass Swell", {{TwBalance, 0.5f}, {TwBDetune, 8}, {TwCutoff, 0.2f}, {TwEgAmt, 0.5f}, {TwEgA, 0.35f}, {TwEgD, 0.5f},
                         {TwEgS, 0.5f}, {TwAmpA, 0.2f}, {TwAmpR, 0.3f}, {TwGain, -3.876f}});
  preset("Bright Brass", {{TwBalance, 0.5f}, {TwBDetune, 6}, {TwCutoff, 0.3f}, {TwEgAmt, 0.6f}, {TwEgA, 0.15f}, {TwEgD, 0.4f},
                          {TwEgS, 0.6f}, {TwAmpA, 0.08f}, {TwAmpR, 0.25f}, {TwGain, -6.054f}});
  // Sequence
  preset("Up Arp", {{TwArpMode, TaUp}, {TwArpRange, 1}, {TwArpSync, 0}, {TwCutoff, 0.3f}, {TwEgAmt, 0.5f}, {TwEgD, 0.3f}, {TwEgS, 0},
                    {TwAmpD, 0.4f}, {TwAmpS, 0.2f}, {TwGain, 2.148f}});
  preset("Random Arp", {{TwArpMode, TaRandom}, {TwArpRange, 2}, {TwArpSync, 0}, {TwAShape, 1}, {TwCutoff, 0.3f}, {TwReso, 0.2f}, {TwAmpA, 0.05f},
                        {TwAmpD, 0.5f}, {TwAmpS, 0.6f}, {TwDlyOn, 1}, {TwDlyWet, 0.3f}, {TwGain, 10}});
  preset("Gated Stack", {{TwBalance, 0.5f}, {TwBPitch, 12}, {TwCutoff, 0.45f}, {TwGateMix, 1}, {TwGateSmooth, 0.1f}, {TwGateSync, 1}, {TwGain, 10}});
  preset("Down Arp", {{TwArpMode, TaDown}, {TwArpRange, 1}, {TwArpSync, 1}, {TwCutoff, 0.25f}, {TwReso, 0.3f}, {TwEgAmt, 0.4f},
                      {TwEgD, 0.25f}, {TwEgS, 0}, {TwAmpD, 0.4f}, {TwAmpS, 0.15f}, {TwGain, 5.825f}});
  // Texture
  preset("Noise Bed", {{TwNoise, 0.8f}, {TwFltMode, TfBand}, {TwCutoff, 0.45f}, {TwReso, 0.4f}, {TwLfoAmt, 0.3f}, {TwLfoRate, 0.1f},
                       {TwAmpA, 0.5f}, {TwAmpR, 0.6f}, {TwDlyOn, 1}, {TwDlyWet, 0.35f}, {TwGain, 5.692f}});
  preset("Pan Drift", {{TwUnison, 3}, {TwUniDetune, 0.2f}, {TwCutoff, 0.35f}, {TwLfoDest, TdPan}, {TwLfoAmt, 0.7f}, {TwLfoRate, 0.15f},
                       {TwAmpA, 0.5f}, {TwAmpR, 0.6f}, {TwChoOn, 1}, {TwGain, 3.435f}});
  preset("High Shimmer", {{TwFltMode, TfHigh}, {TwCutoff, 0.4f}, {TwBalance, 0.5f}, {TwBPitch, 12}, {TwLfoDest, TdPwAB},
                          {TwAShape, 1}, {TwBShape, 1}, {TwLfoAmt, 0.4f}, {TwLfoRate, 0.3f}, {TwAmpA, 0.4f}, {TwAmpR, 0.6f},
                          {TwDlyOn, 1}, {TwDlyWet, 0.4f}, {TwGain, -8.39f}});
  // FX
  preset("Pitch Dive", {{TwEgDest, TdFreqAB}, {TwEgAmt, -0.6f}, {TwEgD, 0.6f}, {TwEgS, 0}, {TwCutoff, 0.5f}, {TwAmpD, 0.7f},
                        {TwAmpS, 0.2f}, {TwAmpR, 0.3f}, {TwGain, -0.726f}});
  preset("Random Bleeps", {{TwLfoDest, TdFreqAB}, {TwLfoShape, TlRandom}, {TwLfoAmt, 0.5f}, {TwLfoRate, 0.6f}, {TwCutoff, 0.5f},
                           {TwReso, 0.4f}, {TwDlyOn, 1}, {TwDlyWet, 0.35f}, {TwGain, -3.873f}});
  p.editorWidth = 1000;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  return p;
}

PluginInfo sawSwarmInfo() {
  PluginInfo p{"gl.sawswarm", "Saw Swarm", "Synth", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(SwCount);
  q[SwLevel] = lin("Level", "dB", -24, 24, 0);
  q[SwPan] = bip("Pan", 0);
  q[SwAmpA] = pct("Attack", 0);
  q[SwAmpD] = pct("Decay", 1);
  q[SwAmpS] = pct("Sustain", 1);
  q[SwAmpR] = pct("Release", 0);
  q[SwTranspose] = lin("Transpose", "st", -24, 24, 0);
  q[SwFine] = lin("Fine", "ct", -100, 100, 0);
  q[SwMono] = tog("Mono", false);
  q[SwGlideStatic] = tog("Glide static time", false);
  q[SwGlideHeld] = tog("Glide held notes", false);
  q[SwGlide] = pct("Glide", 0);
  q[SwOctaver] = tog("Octaver", false);
  q[SwUniRetrig] = tog("Unison restart", false);
  q[SwUnison] = ch("Unison", {"Off", "2 voices", "4 voices", "8 voices"}, 0);
  q[SwUniDetune] = pct("Unison detune", 0.25);
  q[SwUniPan] = pct("Unison spread", 0);
  // K-481 (2026-12-14): 0.5, was 1.0. With Sub square on the phase is the pulse width of a two-saw pulse, and at 1.0
  // the two saws cancel: Sub square on Init was silent. In saw mode the phase only shifts the sub's start. States
  // saved before the parameter existed keep 1.0 (legacyDefaults below); saved values are kept as saved.
  q[SwSubPhase] = pct("Sub phase", 0.5);
  q[SwSubOct] = ch("Sub octave", {"-2 oct", "-1.5 oct", "-1 oct", "-0.5 oct", "0 oct", "+0.5 oct", "+1 oct", "+1.5 oct", "+2 oct"}, 4);
  q[SwSubLevel] = pct("Sub level", 0);
  q[SwSubDetune] = pct("Sub detune", 0);
  q[SwSubRetrig] = tog("Sub restart", false);
  q[SwSubInvert] = tog("Sub invert", false);
  q[SwSubSquare] = tog("Sub square", false);
  q[SwSyncFreq] = pct("Sync frequency", 0);
  q[SwSyncOn] = tog("Sync", false);
  q[SwNoise] = pct("Noise", 0);
  q[SwCutoff] = pct("Cutoff", 1);
  q[SwReso] = pct("Resonance", 0);
  q[SwKeyTrk] = pct("Key tracking", 0);
  q[SwVelTrk] = pct("Velocity tracking", 0);
  q[SwFltMode] = ch("Filter mode", {"LP24", "LP12", "BP", "HP"}, SfLp24);
  q[SwEgA] = pct("Filter attack", 0);
  q[SwEgD] = pct("Filter decay", 1);
  q[SwEgS] = pct("Filter sustain", 1);
  q[SwEgR] = pct("Filter release", 1);
  q[SwEgAmt] = pct("Filter env amount", 0);
  q[SwEgDest] = ch("Filter env target", {"Cutoff", "Sync frequency", "Sub phase", "Master pitch"}, SeCutoff);
  q[SwLfoShape] = ch("LFO shape", {"Triangle", "Saw", "Square", "Random"}, SsTriangle);
  q[SwLfoSpeed] = pct("LFO speed", 0.5);
  q[SwLfoSync] = tog("LFO tempo sync", false);
  q[SwLfoAttack] = pct("LFO attack", 0);
  q[SwLfoRelease] = pct("LFO release", 1);
  q[SwLfoRetrig] = tog("LFO retrigger", false);
  q[SwLfoInvert] = tog("LFO invert", false);
  q[SwLfoAmt] = pct("LFO amount", 0);
  q[SwLfoDest] = ch("LFO target", {"Cutoff", "Sync frequency", "Sub phase", "Master pitch", "Noise", "Level", "Pan"}, SlCutoff);
  q[SwChoOn] = tog("Chorus", false);
  q[SwChoDepth] = pct("Chorus depth", 0.5);
  q[SwChoRate] = pct("Chorus rate", 0.25);
  q[SwChoMix] = pct("Chorus mix", 0.3);
  q[SwPhOn] = tog("Phaser", false);
  q[SwPhCenter] = pct("Phaser centre", 0.3);
  q[SwPhRate] = pct("Phaser rate", 0.2);
  q[SwPhDepth] = pct("Phaser depth", 0.7);
  q[SwPhFb] = pct("Phaser feedback", 0);
  q[SwPhMix] = pct("Phaser mix", 0.6);
  q[SwDlyOn] = tog("Delay", false);
  q[SwDlyL] = pct("Delay left", 0.4);
  q[SwDlyR] = pct("Delay right", 0.4);
  q[SwDlyFb] = pct("Delay feedback", 0.3);
  q[SwDlyDepth] = pct("Delay depth", 0.25);
  q[SwDlyLoCut] = pct("Delay low cut", 0);
  q[SwDlyHiCut] = pct("Delay high cut", 1);
  q[SwDlyMix] = pct("Delay mix", 0.5);
  q[SwRevOn] = tog("Reverb", false);
  q[SwRevDecay] = pct("Reverb decay", 0.5);
  q[SwRevHiCut] = pct("Reverb high cut", 0.5);
  q[SwRevDamp] = pct("Reverb damp", 0.5);
  q[SwRevMix] = pct("Reverb mix", 0.5);
  q[SwArpOn] = tog("Arpeggiator", false);
  q[SwArpMode] = ch("Arp mode", {"Up", "Down", "Up + down", "Random"}, SaUp);
  q[SwArpRange] = ch("Arp range", {"1 oct", "2 oct", "3 oct", "4 oct"}, 0);
  q[SwModWheel] = pct("Mod wheel", 0);
  q[SwArpSync] = ch("Arp step", {"1/32", "1/16", "2/16", "3/16", "1/4", "2/4", "3/4"}, 1);
  q[SwPoly] = ch("Polyphony", {"4", "8", "12", "16", "20", "24"}, 1);
  q[SwBendRange] = ch("Bend range", {"Off", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "12"}, 2);
  q[SwSpare] = pct("(unused)", 0);
  q[SwSpare].hidden = true;  // K-535: a slot of the reference layout, no control
  std::vector<std::string> srcs = {"None", "Velocity", "Aftertouch", "Pitch wheel"};
  for (int c : kSwCc) srcs.push_back("CC " + std::to_string(c));
  // Matrix targets: any parameter before the matrix (its name).
  std::vector<std::string> targets;
  for (int k = 0; k < SwModAmt1; ++k) targets.push_back(q[static_cast<size_t>(k)].name);
  for (int m = 0; m < kSwModSlots; ++m) {
    const std::string s = "Mod " + std::to_string(m + 1) + " ";
    q[SwModAmt1 + m] = bip(s + "amount", 0);
    q[SwModDest1 + m] = ch(s + "target", targets, 0);
    q[SwModSrc1 + m] = ch(s + "source", srcs, 0);
  }
  using V = std::vector<std::pair<int, float>>;
  auto preset = [&](const char* n, V v) { p.presets.push_back({n, std::move(v)}); };
  preset("Init", {});
  preset("Swarm Lead", {{SwUnison, 3}, {SwUniDetune, 0.45f}, {SwUniPan, 0.8f}, {SwCutoff, 0.62f}, {SwReso, 0.15f}, {SwMono, 1},
                        {SwGlide, 0.2f}, {SwChoOn, 1}, {SwDlyOn, 1}, {SwDlyMix, 0.3f}, {SwRevOn, 1}, {SwRevMix, 0.25f}});
  preset("Twin Saw Bass", {{SwSubLevel, 1}, {SwSubOct, 2}, {SwSubPhase, 0.25f}, {SwCutoff, 0.18f}, {SwEgAmt, 0.6f}, {SwEgD, 0.4f},
                           {SwEgS, 0.1f}, {SwAmpR, 0.2f}, {SwTranspose, -12}, {SwMono, 1}});
  preset("Sync Sweep", {{SwSyncOn, 1}, {SwSyncFreq, 0.3f}, {SwEgDest, SeSyncFreq}, {SwEgAmt, 0.6f}, {SwEgD, 0.6f}, {SwEgS, 0.2f},
                        {SwLfoDest, SlSyncFreq}, {SwLfoAmt, 0.15f}, {SwLfoSpeed, 0.45f}, {SwPhOn, 1}});
  preset("Wide Pad", {{SwUnison, 3}, {SwUniDetune, 0.35f}, {SwUniPan, 1}, {SwAmpA, 0.3f}, {SwAmpR, 0.6f}, {SwCutoff, 0.45f},
                      {SwLfoAmt, 0.12f}, {SwLfoSpeed, 0.3f}, {SwChoOn, 1}, {SwRevOn, 1}, {SwRevMix, 0.45f}, {SwRevDecay, 0.75f},
                      {SwModSrc1, 5}, {SwModDest1, SwCutoff}, {SwModAmt1, 0.5f}});
  // K-481 bank (2026-12-13): the rest of the 48. Level is fitted to -13 LUFS on the category phrase.
  // Bass
  preset("Sub Saw", {{SwSubLevel, 0.8f}, {SwSubOct, 2}, {SwSubSquare, 1}, {SwSubPhase, 0.5f}, {SwCutoff, 0.22f}, {SwEgAmt, 0.3f}, {SwEgD, 0.35f},
                     {SwEgS, 0.3f}, {SwMono, 1}, {SwTranspose, -12}, {SwAmpR, 0.15f}, {SwLevel, 13.535f}});
  preset("Thick Unison Bass", {{SwUnison, 1}, {SwUniDetune, 0.2f}, {SwCutoff, 0.25f}, {SwReso, 0.2f}, {SwEgAmt, 0.45f}, {SwEgD, 0.3f},
                               {SwEgS, 0.2f}, {SwMono, 1}, {SwTranspose, -12}, {SwLevel, 12.694f}});
  preset("Low Growl", {{SwUnison, 1}, {SwUniDetune, 0.15f}, {SwCutoff, 0.2f}, {SwReso, 0.55f}, {SwEgAmt, 0.45f}, {SwEgD, 0.3f},
                       {SwEgS, 0.15f}, {SwLfoAmt, 0.1f}, {SwLfoSpeed, 0.55f}, {SwMono, 1}, {SwTranspose, -12}, {SwLevel, 10.636f}});
  preset("Plucked Low", {{SwCutoff, 0.15f}, {SwReso, 0.2f}, {SwEgAmt, 0.5f}, {SwEgD, 0.25f}, {SwEgS, 0.15f}, {SwAmpD, 0.4f}, {SwAmpS, 0.4f},
                         {SwTranspose, -12}, {SwLevel, 16.108f}});
  preset("Glide Bass", {{SwMono, 1}, {SwGlide, 0.25f}, {SwGlideHeld, 1}, {SwCutoff, 0.2f}, {SwReso, 0.35f}, {SwEgAmt, 0.4f},
                        {SwEgD, 0.4f}, {SwEgS, 0.2f}, {SwTranspose, -12}, {SwLevel, 12.417f}});
  preset("Octave Sub", {{SwOctaver, 1}, {SwCutoff, 0.28f}, {SwEgAmt, 0.3f}, {SwEgD, 0.3f}, {SwEgS, 0.3f}, {SwMono, 1}, {SwTranspose, -12}, {SwLevel, 11.816f}});
  preset("Pulsing Bass", {{SwCutoff, 0.18f}, {SwReso, 0.3f}, {SwLfoSync, 1}, {SwLfoAmt, 0.35f}, {SwLfoSpeed, 0.5f}, {SwLfoRetrig, 1},
                          {SwMono, 1}, {SwTranspose, -12}, {SwLevel, 14.503f}});
  // Lead
  preset("Bright Swarm", {{SwUnison, 2}, {SwUniDetune, 0.3f}, {SwUniPan, 0.6f}, {SwCutoff, 0.8f}, {SwMono, 1}, {SwGlide, 0.1f},
                          {SwDlyOn, 1}, {SwDlyMix, 0.25f}, {SwLevel, 9.872f}});
  preset("Narrow Lead", {{SwCutoff, 0.55f}, {SwReso, 0.2f}, {SwMono, 1}, {SwLfoDest, SlMasterFreq}, {SwLfoAmt, 0.02f},
                         {SwLfoSpeed, 0.55f}, {SwLfoAttack, 0.4f}, {SwRevOn, 1}, {SwRevMix, 0.2f}, {SwLevel, 14.829f}});
  preset("Octave Lead", {{SwOctaver, 1}, {SwUnison, 1}, {SwCutoff, 0.6f}, {SwMono, 1}, {SwGlide, 0.12f}, {SwChoOn, 1}, {SwDlyOn, 1},
                         {SwDlyMix, 0.2f}, {SwLevel, 10.863f}});
  preset("Sharp Lead", {{SwCutoff, 0.85f}, {SwReso, 0.35f}, {SwMono, 1}, {SwGlide, 0.06f}, {SwLfoDest, SlMasterFreq},
                        {SwLfoAmt, 0.02f}, {SwLfoSpeed, 0.6f}, {SwLfoAttack, 0.35f}, {SwDlyOn, 1}, {SwDlyMix, 0.2f}, {SwLevel, 6.961f}});
  // Pad
  preset("Huge Swarm Pad", {{SwUnison, 3}, {SwUniDetune, 0.55f}, {SwUniPan, 1}, {SwCutoff, 0.5f}, {SwAmpA, 0.4f}, {SwAmpR, 0.65f},
                            {SwChoOn, 1}, {SwRevOn, 1}, {SwRevMix, 0.5f}, {SwRevDecay, 0.85f}, {SwLevel, 10.557f}});
  preset("Dark Swarm Pad", {{SwUnison, 3}, {SwUniDetune, 0.3f}, {SwUniPan, 1}, {SwCutoff, 0.4f}, {SwReso, 0.2f}, {SwAmpA, 0.5f},
                            {SwAmpR, 0.65f}, {SwRevOn, 1}, {SwRevMix, 0.4f}, {SwLevel, 23.613f}});
  preset("Phased Pad", {{SwUnison, 2}, {SwUniDetune, 0.3f}, {SwCutoff, 0.45f}, {SwAmpA, 0.4f}, {SwAmpR, 0.6f}, {SwPhOn, 1},
                        {SwPhRate, 0.15f}, {SwPhFb, 0.5f}, {SwRevOn, 1}, {SwRevMix, 0.35f}, {SwLevel, 17.319f}});
  preset("Slow Swell", {{SwUnison, 2}, {SwUniDetune, 0.25f}, {SwUniPan, 1}, {SwCutoff, 0.45f}, {SwEgAmt, 0.35f}, {SwEgA, 0.6f},
                        {SwEgD, 0.7f}, {SwEgS, 0.6f}, {SwAmpA, 0.55f}, {SwAmpR, 0.65f}, {SwRevOn, 1}, {SwRevMix, 0.4f}, {SwLevel, 22.913f}});
  preset("Airy Saws", {{SwUnison, 3}, {SwUniDetune, 0.4f}, {SwUniPan, 1}, {SwFltMode, SfHp}, {SwCutoff, 0.35f}, {SwNoise, 0.15f},
                       {SwAmpA, 0.45f}, {SwAmpR, 0.6f}, {SwDlyOn, 1}, {SwDlyMix, 0.3f}, {SwRevOn, 1}, {SwRevMix, 0.45f}, {SwLevel, 10.422f}});
  preset("Breathing Pad", {{SwUnison, 2}, {SwUniDetune, 0.3f}, {SwCutoff, 0.35f}, {SwLfoAmt, 0.25f}, {SwLfoSpeed, 0.15f},
                           {SwAmpA, 0.45f}, {SwAmpR, 0.6f}, {SwChoOn, 1}, {SwRevOn, 1}, {SwRevMix, 0.35f}, {SwLevel, 18.728f}});
  preset("Sub Pad", {{SwSubPhase, 1}, {SwUnison, 2}, {SwUniDetune, 0.2f}, {SwSubLevel, 0.6f}, {SwSubOct, 2}, {SwCutoff, 0.3f}, {SwAmpA, 0.4f},
                     {SwAmpR, 0.6f}, {SwRevOn, 1}, {SwRevMix, 0.3f}, {SwLevel, 20.87f}});
  // Keys
  preset("Saw Keys", {{SwCutoff, 0.3f}, {SwEgAmt, 0.4f}, {SwEgD, 0.5f}, {SwEgS, 0.15f}, {SwAmpD, 0.6f}, {SwAmpS, 0.3f}, {SwAmpR, 0.3f},
                      {SwVelTrk, 0.5f}, {SwChoOn, 1}, {SwLevel, 8.039f}});
  preset("Stab Chord", {{SwUnison, 2}, {SwUniDetune, 0.3f}, {SwCutoff, 0.4f}, {SwEgAmt, 0.25f}, {SwEgD, 0.3f}, {SwEgS, 0.1f},
                        {SwAmpD, 0.45f}, {SwAmpS, 0.45f}, {SwAmpR, 0.2f}, {SwRevOn, 1}, {SwRevMix, 0.25f}, {SwLevel, 9.986f}});
  preset("Muted Keys", {{SwCutoff, 0.22f}, {SwFltMode, SfLp12}, {SwAmpD, 0.5f}, {SwAmpS, 0.35f}, {SwAmpR, 0.2f}, {SwChoOn, 1},
                        {SwChoMix, 0.5f}, {SwLevel, 21.881f}});
  preset("Organ Swarm", {{SwSubLevel, 0.6f}, {SwSubOct, 6}, {SwSubSquare, 1}, {SwSubPhase, 0.5f}, {SwCutoff, 0.4f}, {SwAmpR, 0.1f}, {SwPhOn, 1},
                         {SwPhRate, 0.5f}, {SwLevel, 15.66f}});
  // Pluck
  preset("Saw Pluck", {{SwCutoff, 0.15f}, {SwEgAmt, 0.7f}, {SwEgD, 0.3f}, {SwEgS, 0}, {SwAmpD, 0.4f}, {SwAmpS, 0}, {SwAmpR, 0.25f}, {SwLevel, 14.178f}});
  preset("Wide Saw Pluck", {{SwUnison, 2}, {SwUniDetune, 0.25f}, {SwUniPan, 1}, {SwCutoff, 0.18f}, {SwEgAmt, 0.6f}, {SwEgD, 0.3f},
                            {SwEgS, 0}, {SwAmpD, 0.45f}, {SwAmpS, 0}, {SwAmpR, 0.3f}, {SwDlyOn, 1}, {SwDlyMix, 0.25f}, {SwLevel, 14.874f}});
  preset("Resonant Blip", {{SwCutoff, 0.15f}, {SwReso, 0.35f}, {SwEgAmt, 0.6f}, {SwEgD, 0.2f}, {SwEgS, 0.05f}, {SwAmpD, 0.35f}, {SwAmpS, 0.35f},
                           {SwAmpR, 0.2f}, {SwLevel, 16.321f}});
  preset("Soft Pluck", {{SwFltMode, SfLp12}, {SwCutoff, 0.2f}, {SwEgAmt, 0.4f}, {SwEgD, 0.4f}, {SwEgS, 0}, {SwAmpD, 0.5f},
                        {SwAmpS, 0.1f}, {SwAmpR, 0.35f}, {SwRevOn, 1}, {SwRevMix, 0.3f}, {SwLevel, 12.358f}});
  preset("Echo Saw", {{SwCutoff, 0.25f}, {SwEgAmt, 0.5f}, {SwEgD, 0.3f}, {SwEgS, 0}, {SwAmpD, 0.4f}, {SwAmpS, 0.1f}, {SwAmpR, 0.3f},
                      {SwDlyOn, 1}, {SwDlyMix, 0.4f}, {SwDlyFb, 0.5f}, {SwLevel, 13.979f}});
  preset("Phase Pluck", {{SwSubLevel, 0.5f}, {SwSubPhase, 0.5f}, {SwEgDest, SeSubPhase}, {SwEgAmt, 0.6f}, {SwEgD, 0.3f}, {SwEgS, 0},
                         {SwCutoff, 0.4f}, {SwAmpD, 0.4f}, {SwAmpS, 0.1f}, {SwAmpR, 0.25f}, {SwLevel, 19.652f}});
  // Bell
  preset("Sync Bell", {{SwSyncOn, 1}, {SwSyncFreq, 0.5f}, {SwCutoff, 0.7f}, {SwAmpD, 0.7f}, {SwAmpS, 0}, {SwAmpR, 0.6f}, {SwRevOn, 1},
                       {SwRevMix, 0.35f}, {SwLevel, 8.573f}});
  preset("Phase Bell", {{SwSubLevel, 0.8f}, {SwSubOct, 7}, {SwSubPhase, 0.4f}, {SwCutoff, 0.6f}, {SwAmpD, 0.7f}, {SwAmpS, 0},
                        {SwAmpR, 0.6f}, {SwChoOn, 1}, {SwDlyOn, 1}, {SwDlyMix, 0.25f}, {SwLevel, 6.947f}});
  // Brass & Strings
  preset("Ensemble Strings", {{SwUnison, 2}, {SwUniDetune, 0.35f}, {SwUniPan, 0.8f}, {SwCutoff, 0.4f}, {SwAmpA, 0.35f}, {SwAmpR, 0.45f},
                              {SwChoOn, 1}, {SwChoMix, 0.5f}, {SwRevOn, 1}, {SwRevMix, 0.3f}, {SwLevel, 14.179f}});
  preset("Brass Swarm", {{SwUnison, 1}, {SwUniDetune, 0.2f}, {SwCutoff, 0.22f}, {SwEgAmt, 0.5f}, {SwEgA, 0.3f}, {SwEgD, 0.45f},
                         {SwEgS, 0.5f}, {SwAmpA, 0.15f}, {SwAmpR, 0.3f}, {SwLevel, 5.634f}});
  preset("Low Strings", {{SwUnison, 2}, {SwUniDetune, 0.25f}, {SwCutoff, 0.3f}, {SwTranspose, -12}, {SwAmpA, 0.4f}, {SwAmpR, 0.5f},
                         {SwChoOn, 1}, {SwRevOn, 1}, {SwRevMix, 0.3f}, {SwLevel, 20.609f}});
  preset("Punchy Brass", {{SwSubPhase, 1}, {SwCutoff, 0.3f}, {SwEgAmt, 0.6f}, {SwEgA, 0.15f}, {SwEgD, 0.4f}, {SwEgS, 0.6f}, {SwAmpA, 0.08f},
                          {SwAmpR, 0.25f}, {SwSubLevel, 0.3f}, {SwSubOct, 2}, {SwLevel, 2.966f}});
  // Sequence
  preset("Up Swarm Arp", {{SwArpOn, 1}, {SwArpMode, SaUp}, {SwArpRange, 1}, {SwArpSync, 1}, {SwCutoff, 0.3f}, {SwEgAmt, 0.5f},
                          {SwEgD, 0.3f}, {SwEgS, 0}, {SwAmpD, 0.4f}, {SwAmpS, 0.2f}, {SwDlyOn, 1}, {SwDlyMix, 0.25f}, {SwLevel, 13.177f}});
  preset("Random Swarm Arp", {{SwArpOn, 1}, {SwArpMode, SaRandom}, {SwArpRange, 2}, {SwArpSync, 1}, {SwCutoff, 0.35f},
                              {SwReso, 0.25f}, {SwAmpD, 0.5f}, {SwAmpS, 0.4f}, {SwDlyOn, 1}, {SwDlyMix, 0.3f}, {SwLevel, 22.626f}});
  preset("Bouncing Arp", {{SwArpOn, 1}, {SwArpMode, SaUpDown}, {SwArpRange, 1}, {SwArpSync, 2}, {SwCutoff, 0.25f}, {SwReso, 0.3f},
                          {SwEgAmt, 0.5f}, {SwEgD, 0.3f}, {SwEgS, 0.1f}, {SwAmpS, 0.5f}, {SwLevel, 11.921f}});
  preset("Gated Swarm", {{SwUnison, 2}, {SwCutoff, 0.4f}, {SwLfoShape, SsSquare}, {SwLfoSync, 1}, {SwLfoSpeed, 0.6f},
                         {SwLfoDest, SlLevel}, {SwLfoAmt, 0.35f}, {SwLfoRetrig, 1}, {SwLevel, 11.45f}});
  // Texture
  preset("Noise Swarm", {{SwNoise, 0.6f}, {SwFltMode, SfBp}, {SwCutoff, 0.45f}, {SwReso, 0.35f}, {SwLfoAmt, 0.3f}, {SwLfoSpeed, 0.12f},
                         {SwAmpA, 0.5f}, {SwAmpR, 0.6f}, {SwRevOn, 1}, {SwRevMix, 0.5f}, {SwLevel, 17.279f}});
  preset("Panning Cloud", {{SwUnison, 3}, {SwUniDetune, 0.5f}, {SwCutoff, 0.55f}, {SwLfoDest, SlPan}, {SwLfoAmt, 0.7f},
                           {SwLfoSpeed, 0.2f}, {SwAmpA, 0.5f}, {SwAmpR, 0.65f}, {SwPhOn, 1}, {SwRevOn, 1}, {SwRevMix, 0.45f}, {SwLevel, 20.059f}});
  preset("Random Drift", {{SwUnison, 2}, {SwCutoff, 0.4f}, {SwReso, 0.25f}, {SwLfoShape, SsRandom}, {SwLfoDest, SlPan}, {SwLfoAmt, 0.5f},
                          {SwLfoSpeed, 0.35f}, {SwAmpA, 0.15f}, {SwAmpR, 0.6f}, {SwDlyOn, 1}, {SwDlyMix, 0.35f}, {SwLevel, 10.611f}});
  // FX
  preset("Rising Swarm", {{SwUnison, 3}, {SwUniDetune, 0.4f}, {SwEgDest, SeMasterFreq}, {SwEgAmt, 0.5f}, {SwEgA, 0.8f}, {SwEgS, 1},
                          {SwCutoff, 0.4f}, {SwNoise, 0.2f}, {SwAmpA, 0.4f}, {SwRevOn, 1}, {SwRevMix, 0.4f}, {SwLevel, 18.097f}});
  preset("Siren", {{SwLfoDest, SlMasterFreq}, {SwLfoAmt, 0.35f}, {SwLfoSpeed, 0.35f}, {SwLfoShape, SsTriangle}, {SwCutoff, 0.55f},
                   {SwDlyOn, 1}, {SwDlyMix, 0.3f}, {SwLevel, 9.158f}});
  p.legacyDefaults.push_back({SwSubPhase, 1.f});  // K-481: states saved before the default moved to 0.5
  p.editorWidth = 1040;
  // K-481 batch 3 (2026-12-12): each failing preset's level, fitted to -13 LUFS on its category phrase (true
  // peak at most -0.5 dBTP): replaces the preset's own value, or adds one.
  for (const auto& [name, level] : std::initializer_list<std::pair<const char*, float>>{
      {"Init", 6.3842f},
      {"Swarm Lead", 12.7905f},
      {"Twin Saw Bass", 9.8818f},
      {"Sync Sweep", 7.4245f},
      {"Wide Pad", 9.4051f}})
    for (auto& pr : p.presets)
      if (pr.name == name) {
        bool set = false;
        for (auto& kv : pr.values)
          if (kv.first == SwLevel) kv.second = level, set = true;
        if (!set) pr.values.push_back({SwLevel, level});
      }
  return p;
}

PluginInfo fingerBassInfo() {
  PluginInfo p{"gl.fingerbass", "Finger Bass", "Synth", PluginKind::Generator, {}, false, {}};
  p.params.resize(BbCount);
  // K-538: stored 0..1 (flat at 0.5), shown as the DSP's (v - 0.5) x 24 dB, as the editor's knobs read.
  auto tone = [](const char* n) {
    ParamDesc d = pct(n, 0.5);
    d.unit = "dB", d.dispScale = 24.0, d.dispOffset = -0.5;
    return d;
  };
  p.params[BbBass] = tone("Bass");
  p.params[BbMid] = tone("Mid");
  p.params[BbTreble] = tone("Treble");
  p.presets.push_back({"Flat", {}});
  p.presets.push_back({"Deep Round", {{BbBass, 0.8f}, {BbMid, 0.4f}, {BbTreble, 0.25f}}});
  p.presets.push_back({"Punchy Mid", {{BbBass, 0.55f}, {BbMid, 0.8f}, {BbTreble, 0.6f}}});
  p.presets.push_back({"Bright Slap", {{BbBass, 0.6f}, {BbMid, 0.3f}, {BbTreble, 0.95f}}});
  // K-481 bank (2026-12-15): target 8 (three tone knobs); "Flat" stays the defaults (no separate Init).
  p.presets.push_back({"Warm Thumb", {{BbBass, 0.7f}, {BbMid, 0.5f}, {BbTreble, 0.35f}}});
  p.presets.push_back({"Hollow Pick", {{BbBass, 0.45f}, {BbMid, 0.25f}, {BbTreble, 0.7f}}});
  p.presets.push_back({"Growl Mid", {{BbBass, 0.6f}, {BbMid, 0.9f}, {BbTreble, 0.5f}}});
  p.presets.push_back({"Dark Floor", {{BbBass, 0.95f}, {BbMid, 0.3f}, {BbTreble, 0.1f}}});
  // K-481 batch 21 (2026-12-16): sixteen more voicings of the three tone knobs (target 24).
  p.presets.push_back({"Soft Pluck", {{BbBass, 0.5f}, {BbMid, 0.4f}, {BbTreble, 0.4f}}});
  p.presets.push_back({"Upright Feel", {{BbBass, 0.75f}, {BbMid, 0.45f}, {BbTreble, 0.2f}}});
  p.presets.push_back({"Funk Pop", {{BbBass, 0.55f}, {BbMid, 0.7f}, {BbTreble, 0.85f}}});
  p.presets.push_back({"Bright Mid", {{BbBass, 0.5f}, {BbMid, 0.85f}, {BbTreble, 0.75f}}});
  p.presets.push_back({"Thin Pick", {{BbBass, 0.3f}, {BbMid, 0.5f}, {BbTreble, 0.8f}}});
  p.presets.push_back({"Round Sub", {{BbBass, 0.9f}, {BbMid, 0.5f}, {BbTreble, 0.2f}}});
  p.presets.push_back({"Nasal", {{BbBass, 0.4f}, {BbMid, 0.9f}, {BbTreble, 0.4f}}});
  p.presets.push_back({"Scooped", {{BbBass, 0.7f}, {BbMid, 0.2f}, {BbTreble, 0.7f}}});
  p.presets.push_back({"Muted Thumb", {{BbBass, 0.65f}, {BbMid, 0.35f}, {BbTreble, 0.15f}}});
  p.presets.push_back({"Clear Tone", {{BbBass, 0.5f}, {BbMid, 0.55f}, {BbTreble, 0.7f}}});
  p.presets.push_back({"Fat Mid", {{BbBass, 0.8f}, {BbMid, 0.75f}, {BbTreble, 0.4f}}});
  p.presets.push_back({"Air Top", {{BbBass, 0.5f}, {BbMid, 0.4f}, {BbTreble, 1.f}}});
  p.presets.push_back({"Low Growl", {{BbBass, 0.75f}, {BbMid, 0.8f}, {BbTreble, 0.3f}}});
  p.presets.push_back({"Gentle", {{BbBass, 0.55f}, {BbMid, 0.45f}, {BbTreble, 0.45f}}});
  p.presets.push_back({"Edge", {{BbBass, 0.45f}, {BbMid, 0.65f}, {BbTreble, 0.9f}}});
  p.presets.push_back({"Boom", {{BbBass, 0.92f}, {BbMid, 0.4f}, {BbTreble, 0.3f}}});
  p.editorWidth = 600;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  return p;
}

}  // namespace

void appendVaInfos(std::vector<PluginInfo>& v) {
  v.push_back(twinVaInfo());
  v.push_back(sawSwarmInfo());
  v.push_back(fingerBassInfo());
}

}  // namespace gl::packs::synths
