// Gridline — "models" pack, J-22 group "metal": catalogue entries (Alloy,
// Spectra Morph, Grain Scanner, Spline Scratcher) and their factory presets.
// Parameters of the engines keep the reference controls' stored units.
#include <string>
#include <vector>
#include "../Packs.h"
#include "metal.h"

namespace gl::packs::models {

namespace {

using namespace metal;

ParamDesc lin(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc tog(const std::string& n, bool d) { return ParamDesc{n, "", 0, 1, d ? 1.0 : 0.0, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(const std::string& n, std::vector<std::string> c, int d) {
  const double hi = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, hi, static_cast<double>(d), ParamKind::Choice, ParamScale::Linear, std::move(c)};
}
using V = std::vector<std::pair<int, float>>;

// ------------------------------------------------------------------ Alloy
PluginInfo alloyInfo() {
  PluginInfo p{"gl.alloy", "Alloy", "Synth", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(AlParamCount);
  q[AlVolume] = lin("Volume", "", 0, 256, 128);
  q[AlCoarse] = lin("Coarse", "st", -24, 24, 0);
  q[AlFine] = lin("Fine", "ct", -50, 50, 0);
  q[AlModX] = lin("Mod X", "", 0, 512, 256);
  q[AlModY] = lin("Mod Y", "", 0, 512, 256);
  q[AlPreDecay] = lin("Pre-decay", "", 0, 1000, 100);
  q[AlDecay] = lin("Decay", "", 0, 10000, 4000);
  q[AlRelease] = lin("Release", "", 0, 10000, 2000);
  q[AlFullness] = lin("Fullness", "", -1000, 1000, 0);
  q[AlMorph] = lin("Morph", "", 0, 1000, 300);
  q[AlSeed1] = lin("Seed 1", "", 0, 9999, 1);
  q[AlSeed2] = lin("Seed 2", "", 0, 9999, 0);
  q[AlUniOrder] = lin("Unison order", "", 1, 9, 1);
  q[AlUniPan] = lin("Unison pan", "", 0, 128, 128);
  q[AlUniVol] = lin("Unison volume", "", 16, 128, 128);
  q[AlUniPitch] = lin("Unison pitch", "", 0, 256, 128);
  q[AlUniPhase] = lin("Unison phase", "", 0, 128, 64);
  q[AlCutoff] = lin("Cutoff", "", 0, 256, 128);
  q[AlReso] = lin("Resonance", "", 0, 256, 128);
  q[AlChOrder] = lin("Chorus order", "", 0, 9, 4);
  q[AlChDepth] = lin("Chorus depth", "", 0, 1024, 512);
  q[AlChSpeed] = lin("Chorus speed", "", 0, 1024, 768);
  q[AlChDelay] = lin("Chorus delay", "", 0, 128, 8);
  q[AlChSpread] = lin("Chorus spread", "", 0, 128, 128);
  q[AlChCross] = lin("Chorus cross", "", -128, 128, -32);
  q[AlChMix] = lin("Chorus mix", "", -128, 128, 64);
  q[AlDlFeedback] = lin("Delay feedback", "", 0, 127, 64);
  q[AlDlTime] = lin("Delay time", "", 0, 384, 144);
  q[AlDlOffset] = lin("Delay offset", "", -512, 512, 0);
  q[AlDlVol] = lin("Delay volume", "", -128, 128, 64);
  q[AlDlMode] = ch("Delay mode", {"Normal", "Ping-pong", "Inverted", "Inverted ping-pong"}, 0);
  q[AlRvLowCut] = lin("Reverb low cut", "Hz", 19, 3000, 75);
  q[AlRvHighCut] = lin("Reverb high cut", "", 5, 221, 40);
  q[AlRvPredelay] = lin("Reverb predelay", "", 0, 384, 0);
  q[AlRvRoom] = lin("Reverb room", "", 1, 100, 40);
  q[AlRvDiffusion] = lin("Reverb diffusion", "", 0, 100, 100);
  q[AlRvDecay] = lin("Reverb decay", "", 1, 200, 15);
  q[AlRvDamp] = lin("Reverb damping", "", 5, 221, 40);
  q[AlRvColor] = lin("Reverb colour", "", 0, 4, 2);
  q[AlRvWet] = lin("Reverb wet", "", -128, 128, 25);
  for (int k = 0; k < 3; ++k) {
    const std::string b = "EQ " + std::to_string(k + 1) + " ";
    q[static_cast<size_t>(AlEqLevel1 + k)] = lin(b + "level", "", -1800, 1800, 0);
    q[static_cast<size_t>(AlEqFreq1 + k)] = lin(b + "freq", "", 0, 65536, k == 0 ? 8950 : k == 1 ? 33145 : 49305);
    q[static_cast<size_t>(AlEqWidth1 + k)] = lin(b + "width", "", 0, 65536, 17500);
    q[static_cast<size_t>(AlEqType1 + k)] = ch(b + "type", {"Low shelf", "Peaking", "High shelf"}, k);
  }
  q[AlDust] = lin("Magic dust", "", 0, 1000, 430);
  q[AlRichness] = lin("Richness", "", 1, 11, 9);
  q[AlComb] = ch("Harmonic comb", {"Off", "Remove every 2", "Remove every 3", "Remove every 4", "Remove every 5", "Keep every 3",
                                    "Keep every 4", "Keep every 5"}, 0);
  q[AlFltType] = ch("Filter type", {"Low pass", "Band pass", "Band stop", "High pass"}, 0);
  q[AlFltMode] = ch("Filter slope", {"Off", "1x", "2x", "3x", "4x"}, 1);
  q[AlFltFlat] = tog("Flat", false);
  q[AlDeclick] = tog("Declick", true);
  q[AlAltDecay] = tog("Alt decay", false);
  q[AlRvOn] = tog("Reverb on", false);
  q[AlRvTempo] = tog("Reverb tempo", false);
  q[AlDlOn] = tog("Delay on", false);
  q[AlDlTempo] = tog("Delay tempo", true);
  q[AlModSmooth] = tog("Mod smooth", false);
  q[AlPorta] = tog("Portamento", false);
  q[AlPortaVar] = tog("Porta variable", true);
  q[AlPortaLimit] = ch("Porta limit", {"None", "Octave wrap", "4 st", "3 st", "2 st", "1 st"}, 0);
  q[AlKeyPitch] = tog("Key to pitch", true);
  q[AlKeySeed] = tog("Key to seed", false);
  q[AlOneVoicePerKey] = tog("One voice per key", false);
  q[AlVelVol] = tog("Velocity to volume", true);
  q[AlVelAttTime] = tog("Velocity to attack time", false);
  q[AlVelAttLen] = tog("Velocity to attack length", false);
  q[AlQuality] = ch("Quality", {"Draft", "Average", "High", "Pristine", "Maximum"}, 2);
  q[AlRelLink] = tog("Release follows volume", false);
  q[AlNatScale] = tog("Natural EQ scale", false);
  q[AlNatWeight] = tog("Natural EQ weighting", false);
  q[AlAutoLoud] = tog("Auto loudness", false);
  q[AlRvClassic] = tog("Reverb classic", false);
  p.legacyDefaults.push_back({AlRvClassic, 1.f});  // K-464: states saved before keep the classic reverb
  static const char* const artShort[kAlloyEnvArts] = {"Vol", "Cut", "Res", "Pitch", "Uni pitch"};
  for (int a = 0; a < kAlloyEnvArts; ++a) {
    const std::string b = std::string(artShort[a]) + " ";
    q[static_cast<size_t>(alKnob(a, AkAttack))] = lin(b + "env attack", "", 0, 512, 128);
    q[static_cast<size_t>(alKnob(a, AkDecay))] = lin(b + "env decay", "", 0, 512, 128);
    q[static_cast<size_t>(alKnob(a, AkSustain))] = lin(b + "env sustain", "", -128, 128, 0);
    q[static_cast<size_t>(alKnob(a, AkRelease))] = lin(b + "env release", "", 0, 512, 128);
    q[static_cast<size_t>(alKnob(a, AkLfoSpeed))] = lin(b + "LFO speed", "", 0, 65536, 40000);
    q[static_cast<size_t>(alKnob(a, AkLfoTension))] = lin(b + "LFO tension", "", -128, 128, 0);
    q[static_cast<size_t>(alKnob(a, AkLfoSkew))] = lin(b + "LFO skew", "", -128, 128, 0);
    q[static_cast<size_t>(alKnob(a, AkLfoWidth))] = lin(b + "LFO width", "", -128, 128, 0);
  }
  p.presets = {
      {"Temple Bell", V{{AlVolume, 70}, {AlPreDecay, 60}, {AlDecay, 6200}, {AlRelease, 4200}, {AlFullness, -260}, {AlMorph, 120}, {AlSeed1, 4120},
                        {AlSeed2, 77}, {AlCutoff, 200}, {AlRvOn, 1}, {AlRvWet, 50}, {AlRvDecay, 40}, {AlRvLowCut, 19}, {AlRvHighCut, 221}}},
      {"Glass Pad", V{{AlVolume, 29}, {AlPreDecay, 0}, {AlDecay, 10000}, {AlRelease, 5600}, {AlFullness, 320}, {AlMorph, 520}, {AlSeed1, 812},
                      {AlUniOrder, 5}, {AlUniPitch, 150}, {AlChOrder, 4}, {AlRvOn, 1}, {AlRvWet, 70}, {AlRvRoom, 70}, {AlRvLowCut, 19}, {AlRvHighCut, 221}}},
      {"Steel Pluck", V{{AlVolume, 256}, {AlPreDecay, 420}, {AlDecay, 1400}, {AlRelease, 700}, {AlFullness, -520}, {AlMorph, 40}, {AlSeed1, 3303},
                        {AlCutoff, 150}, {AlReso, 90}}},
      {"Gong Swell", V{{AlVolume, 36}, {AlPreDecay, 0}, {AlDecay, 9000}, {AlRelease, 7000}, {AlFullness, 700}, {AlMorph, 800}, {AlSeed1, 57},
                       {AlSeed2, 9001}, {AlRichness, 11}, {AlDlOn, 1}, {AlDlVol, 30}, {AlRvOn, 1}, {AlRvWet, 80}, {AlRvLowCut, 19}, {AlRvHighCut, 221}}},
      {"Hollow Keys", V{{AlPreDecay, 200}, {AlDecay, 3000}, {AlRelease, 900}, {AlFullness, -100}, {AlComb, 1}, {AlSeed1, 1234},
                        {AlRichness, 7}}},
  };
  {  // K-481 bank (2026-12-14): Init first, then the rest of the 48. Volume is fitted to -13 LUFS on the category phrase.
    p.presets.insert(p.presets.begin(), {"Init", {{AlVolume, 82.344f}}});
    auto A = [&](const char* name, V v) { p.presets.push_back({name, std::move(v)}); };
    const int va = alKnob(0, AkAttack), vs = alKnob(0, AkSustain);  // volume envelope attack / sustain
    const std::pair<int, float> rvOn{AlRvOn, 1}, rvLo{AlRvLowCut, 19}, rvHi{AlRvHighCut, 221};
    // Bell
    A("Church Bell", V{{AlPreDecay, 40}, {AlDecay, 8000}, {AlRelease, 5000}, {AlFullness, -400}, {AlMorph, 200}, {AlSeed1, 2201}, rvOn, {AlRvWet, 60}, rvLo, rvHi, {AlVolume, 54.442f}});
    A("Small Bell", V{{AlPreDecay, 80}, {AlDecay, 3000}, {AlRelease, 2000}, {AlFullness, -200}, {AlSeed1, 77}, {AlCoarse, 12}, rvOn, {AlRvWet, 40}, {AlVolume, 74.87f}});
    A("Wind Chime", V{{AlPreDecay, 30}, {AlDecay, 5000}, {AlRelease, 4000}, {AlFullness, -700}, {AlSeed1, 9004}, {AlCoarse, 24}, {AlUniOrder, 3}, rvOn, {AlRvWet, 70}, rvLo, rvHi, {AlVolume, 99.741f}});
    A("Bronze Bowl", V{{AlPreDecay, 20}, {AlDecay, 9000}, {AlRelease, 7000}, {AlFullness, 200}, {AlMorph, 600}, {AlSeed1, 640}, {AlChOrder, 3}, rvOn, {AlRvWet, 50}, {AlVolume, 28.92f}});
    A("Hand Bell", V{{AlPreDecay, 100}, {AlDecay, 2500}, {AlRelease, 1500}, {AlFullness, -300}, {AlSeed1, 315}, {AlComb, 2}, {AlVolume, 95.732f}});
    A("Glass Bowl", V{{AlPreDecay, 20}, {AlDecay, 7000}, {AlRelease, 5000}, {AlFullness, 500}, {AlMorph, 900}, {AlSeed1, 1888}, {AlRichness, 5}, rvOn, {AlRvWet, 60}, rvLo, rvHi, {AlVolume, 59.513f}});
    A("Tuned Plate", V{{AlPreDecay, 60}, {AlDecay, 4000}, {AlRelease, 3000}, {AlFullness, 0}, {AlComb, 5}, {AlSeed1, 42}, rvOn, {AlRvWet, 40}, {AlVolume, 71.018f}});
    A("Deep Gong", V{{AlPreDecay, 10}, {AlDecay, 10000}, {AlRelease, 8000}, {AlFullness, 800}, {AlMorph, 700}, {AlSeed1, 5150}, {AlCoarse, -12}, rvOn, {AlRvWet, 60}, {AlVolume, 34.289f}});
    A("Bright Bell", V{{AlPreDecay, 120}, {AlDecay, 3500}, {AlRelease, 2500}, {AlFullness, -800}, {AlSeed1, 2020}, {AlCutoff, 230}, {AlDlOn, 1}, {AlDlVol, 40}, {AlVolume, 86.983f}});
    // Pluck
    A("Wire Pluck", V{{AlPreDecay, 500}, {AlDecay, 1200}, {AlRelease, 600}, {AlFullness, -600}, {AlSeed1, 707}, {AlCutoff, 170}, {AlVolume, 256}});
    A("Kalimba Tine", V{{AlPreDecay, 300}, {AlDecay, 1600}, {AlRelease, 800}, {AlFullness, -300}, {AlComb, 1}, {AlSeed1, 88}, rvOn, {AlRvWet, 30}, {AlVolume, 147.309f}});
    A("Muted Metal", V{{AlPreDecay, 600}, {AlDecay, 1200}, {AlRelease, 300}, {AlFullness, -200}, {AlSeed1, 1414}, {AlCutoff, 150}, {AlVolume, 256}});
    A("Harp Wire", V{{AlPreDecay, 400}, {AlDecay, 2200}, {AlRelease, 1200}, {AlFullness, -500}, {AlSeed1, 333}, {AlComb, 6}, rvOn, {AlRvWet, 35}, {AlVolume, 138.923f}});
    A("Echo Tine", V{{AlPreDecay, 400}, {AlDecay, 1400}, {AlRelease, 700}, {AlFullness, -400}, {AlSeed1, 4411}, {AlDlOn, 1}, {AlDlVol, 60}, {AlDlFeedback, 80}, {AlVolume, 175.252f}});
    A("Resonant Pluck", V{{AlPreDecay, 450}, {AlDecay, 1300}, {AlRelease, 600}, {AlFullness, -350}, {AlSeed1, 2626}, {AlCutoff, 130}, {AlReso, 180}, {AlVolume, 122.682f}});
    // Keys
    A("Metal Piano", V{{AlPreDecay, 250}, {AlDecay, 3500}, {AlRelease, 1000}, {AlFullness, -150}, {AlSeed1, 1500}, {AlRichness, 6}, {AlChOrder, 2}, {AlVolume, 80.769f}});
    A("Celesta", V{{AlPreDecay, 150}, {AlDecay, 2500}, {AlRelease, 1000}, {AlFullness, -600}, {AlSeed1, 999}, {AlCoarse, 12}, {AlComb, 1}, {AlVolume, 100.712f}});
    A("Vibe Keys", V{{AlPreDecay, 200}, {AlDecay, 4000}, {AlRelease, 1500}, {AlFullness, -250}, {AlSeed1, 606}, {AlComb, 1}, {AlChOrder, 4}, {AlChMix, 90}, {AlVolume, 81.181f}});
    A("Toy Piano", V{{AlPreDecay, 350}, {AlDecay, 1800}, {AlRelease, 700}, {AlFullness, -700}, {AlSeed1, 1212}, {AlComb, 2}, {AlCoarse, 12}, {AlVolume, 142.558f}});
    // Pad
    A("Metal Haze", V{{AlPreDecay, 0}, {AlDecay, 10000}, {AlRelease, 6000}, {AlFullness, 400}, {AlMorph, 600}, {AlSeed1, 3131}, {AlUniOrder, 4}, {AlUniPitch, 170}, {va, 380}, rvOn, {AlRvWet, 70}, rvLo, rvHi, {AlVolume, 27.093f}});
    A("Shimmer Bed", V{{AlPreDecay, 0}, {AlDecay, 10000}, {AlRelease, 6000}, {AlFullness, 200}, {AlSeed1, 4242}, {AlCoarse, 12}, {AlUniOrder, 3}, {AlChOrder, 5}, {va, 350}, rvOn, {AlRvWet, 80}, {AlVolume, 23}});
    A("Bowed Glass", V{{AlPreDecay, 0}, {AlDecay, 10000}, {AlRelease, 5000}, {AlFullness, 600}, {AlMorph, 800}, {AlSeed1, 818}, {va, 420}, {vs, 100}, rvOn, {AlRvWet, 60}, {AlVolume, 13.776f}});
    A("Warm Metal Pad", V{{AlPreDecay, 0}, {AlDecay, 10000}, {AlRelease, 6000}, {AlFullness, 300}, {AlSeed1, 271}, {AlCutoff, 120}, {AlUniOrder, 5}, {va, 380}, rvOn, {AlRvWet, 60}, {AlVolume, 26.427f}});
    A("Choir Metal", V{{AlPreDecay, 0}, {AlDecay, 10000}, {AlRelease, 6000}, {AlFullness, 500}, {AlComb, 5}, {AlSeed1, 1601}, {AlUniOrder, 5}, {AlUniPitch, 180}, {va, 400}, rvOn, {AlRvWet, 70}, {AlVolume, 30.394f}});
    // Texture
    A("Rust Drone", V{{AlPreDecay, 0}, {AlDecay, 10000}, {AlRelease, 8000}, {AlFullness, 900}, {AlMorph, 900}, {AlSeed1, 7070}, {AlSeed2, 33}, {AlDust, 900}, {va, 400}, rvOn, {AlRvWet, 70}, {AlVolume, 25.588f}});
    A("Wind Metal", V{{AlPreDecay, 0}, {AlDecay, 9000}, {AlRelease, 7000}, {AlFullness, 700}, {AlSeed1, 2525}, {AlFltType, 1}, {AlCutoff, 160}, {AlReso, 160}, {va, 450}, rvOn, {AlRvWet, 80}, {AlVolume, 62.913f}});
    A("Dust Cloud", V{{AlPreDecay, 0}, {AlDecay, 10000}, {AlRelease, 8000}, {AlFullness, 600}, {AlDust, 1000}, {AlSeed1, 6060}, {AlUniOrder, 5}, {AlDlOn, 1}, {AlDlVol, 50}, rvOn, {AlRvWet, 80}, {AlVolume, 17.488f}});
    A("Moving Metal", V{{AlPreDecay, 0}, {AlDecay, 10000}, {AlRelease, 7000}, {AlFullness, 400}, {AlMorph, 1000}, {AlSeed1, 909}, {AlModX, 400}, {va, 300}, {AlChOrder, 5}, rvOn, {AlRvWet, 60}, {AlVolume, 24.426f}});
    // Bass
    A("Metal Bass", V{{va, 170}, {AlPreDecay, 200}, {AlDecay, 2500}, {AlRelease, 400}, {AlFullness, -200}, {AlSeed1, 101}, {AlCutoff, 90}, {AlRichness, 4}, {AlOneVoicePerKey, 1}, {AlVolume, 105.5f}});
    A("Struck Low", V{{AlPreDecay, 300}, {AlDecay, 2000}, {AlRelease, 300}, {AlFullness, 100}, {AlSeed1, 202}, {AlComb, 1}, {AlCutoff, 100}, {AlVolume, 123.269f}});
    A("Iron Sub", V{{va, 170}, {AlPreDecay, 200}, {AlDecay, 3000}, {AlRelease, 400}, {AlFullness, -900}, {AlSeed1, 11}, {AlRichness, 2}, {AlCutoff, 80}, {AlVolume, 93.383f}});
    A("Plate Bass", V{{AlPreDecay, 350}, {AlDecay, 1800}, {AlRelease, 300}, {AlFullness, -400}, {AlComb, 5}, {AlSeed1, 303}, {AlCutoff, 110}, {AlReso, 120}, {AlVolume, 145.84f}});
    // Lead
    A("Singing Metal", V{{AlPreDecay, 0}, {AlDecay, 9000}, {AlRelease, 1500}, {AlFullness, 300}, {AlComb, 1}, {AlSeed1, 1700}, {AlPorta, 1}, {va, 200}, {AlDlOn, 1}, {AlDlVol, 30}, {AlVolume, 43.764f}});
    A("Bright Wire Lead", V{{AlPreDecay, 0}, {AlDecay, 8000}, {AlRelease, 1200}, {AlFullness, -500}, {AlSeed1, 4004}, {AlCutoff, 210}, {AlPorta, 1}, {AlUniOrder, 3}, {AlVolume, 49.4f}});
    A("Glass Lead", V{{AlPreDecay, 0}, {AlDecay, 8000}, {AlRelease, 1200}, {AlFullness, 200}, {AlMorph, 700}, {AlSeed1, 2828}, {AlPorta, 1}, rvOn, {AlRvWet, 30}, {AlVolume, 45.804f}});
    // Sequence
    A("Seq Tine", V{{AlPreDecay, 500}, {AlDecay, 800}, {AlRelease, 300}, {AlFullness, -400}, {AlSeed1, 555}, {AlDlOn, 1}, {AlDlVol, 40}, {AlVolume, 256}});
    A("Seq Comb", V{{AlPreDecay, 450}, {AlDecay, 900}, {AlRelease, 300}, {AlFullness, -300}, {AlComb, 3}, {AlSeed1, 1357}, {AlVolume, 256}});
    A("Seq Bright", V{{AlPreDecay, 450}, {AlDecay, 1200}, {AlRelease, 250}, {AlFullness, -700}, {AlSeed1, 2468}, {AlCutoff, 220}, {AlVolume, 256}});
    // Brass & Strings
    A("Bowed Metal", V{{AlPreDecay, 0}, {AlDecay, 10000}, {AlRelease, 2500}, {AlFullness, 300}, {AlComb, 1}, {AlSeed1, 12}, {va, 300}, {vs, 128}, {AlChOrder, 4}, rvOn, {AlRvWet, 40}, {AlVolume, 13.948f}});
    A("Metal Horn", V{{AlPreDecay, 0}, {AlDecay, 10000}, {AlRelease, 1500}, {AlFullness, -100}, {AlComb, 1}, {AlSeed1, 77}, {AlCutoff, 140}, {va, 220}, {vs, 128}, {AlVolume, 15.917f}});
    // FX
    A("Falling Metal", V{{AlPreDecay, 100}, {AlDecay, 6000}, {AlRelease, 4000}, {AlFullness, 500}, {AlSeed1, 8888}, {alKnob(3, AkDecay), 400}, {alKnob(3, AkSustain), -128}, rvOn, {AlRvWet, 60}, {AlVolume, 60.282f}});
    A("Scrape", V{{AlPreDecay, 0}, {AlDecay, 5000}, {AlRelease, 3000}, {AlFullness, 900}, {AlDust, 400}, {AlSeed1, 6666}, {AlFltType, 3}, {AlCutoff, 100}, {AlDlOn, 1}, {AlDlVol, 50}, {AlVolume, 47.892f}});
  }
  p.editorWidth = 1020;
  return p;
}

// ----------------------------------------------------------- Spectra Morph
PluginInfo spectraMorphInfo() {
  PluginInfo p{"gl.spectramorph", "Spectra Morph", "Synth", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(SmCount);
  q[SmVolume] = lin("Volume", "", 0, 1, 0.8);
  q[SmTranspose] = lin("Transpose", "st", -48, 48, 0);
  q[SmFine] = lin("Fine", "ct", -100, 100, 0);
  q[SmGlide] = lin("Glide", "s", 0, 2, 0);
  q[SmVelSens] = lin("Velocity", "", 0, 1, 0.7);
  q[SmMorphX] = lin("Morph X", "", 0, 1, 0);
  q[SmMorphY] = lin("Morph Y", "", 0, 1, 0);
  q[SmMorphRate] = lin("Morph rate", "Hz", 0, 10, 0);
  q[SmMorphMode] = ch("Morph motion", {"Static", "Circle", "Line X", "Line Y", "Figure eight"}, 0);
  q[SmSpeed] = lin("Speed", "", 0, 4, 1);
  q[SmLoop] = ch("Loop", {"One-shot", "Sustain loop", "Ping-pong loop", "Hold last"}, 1);
  q[SmAttack] = lin("Attack", "s", 0, 10, 0.002);
  q[SmDecay] = lin("Decay", "s", 0, 10, 0.5);
  q[SmSustain] = lin("Sustain", "", 0, 1, 1);
  q[SmRelease] = lin("Release", "s", 0, 10, 0.3);
  q[SmNoise] = lin("Noise", "", 0, 1, 0);
  q[SmNoiseColor] = lin("Noise colour", "", 0, 1, 0.5);
  q[SmChorusOn] = tog("Chorus", false);
  q[SmChorusDepth] = lin("Chorus depth", "", 0, 1, 0.5);
  q[SmChorusRate] = lin("Chorus rate", "Hz", 0.05, 5, 0.5);
  q[SmDelayOn] = tog("Delay", false);
  q[SmDelayTime] = lin("Delay time", "s", 0.01, 1.5, 0.3);
  q[SmDelayFb] = lin("Delay feedback", "", 0, 0.95, 0.4);
  q[SmReverbOn] = tog("Reverb", false);
  q[SmReverbDecay] = lin("Reverb decay", "", 0, 1, 0.5);
  q[SmReverbMix] = lin("Reverb mix", "", 0, 1, 0.3);
  q[SmDrive] = lin("Drive", "", 0, 1, 0);
  q[SmVoices] = lin("Voices", "", 1, 16, 12);
  p.presets = {
      {"Init", V{{SmDrive, 0.2f}, {SmVolume, 0.9683f}}},  // K-481: the defaults first, a little drive to lift its quiet output
      {"Breathing Organ", V{{SmMorphRate, 0.2f}, {SmMorphMode, 1}, {SmChorusOn, 1}, {SmVolume, 1.0f}}},
      {"Slow Sweep", V{{SmMorphRate, 0.05f}, {SmMorphMode, 2}, {SmReverbOn, 1}, {SmAttack, 0.4f}, {SmRelease, 1.5f}}},
      {"Vowel Drift", V{{SmMorphX, 0.5f}, {SmMorphY, 0.5f}, {SmMorphRate, 0.6f}, {SmMorphMode, 4}}},

      // K-481 bank (2026-12-15): new presets by category, levelled below.
      {"Glass Morph Pad", V{{SmMorphX, 1}, {SmMorphY, 0.2f}, {SmMorphRate, 0.1f}, {SmMorphMode, 3}, {SmAttack, 0.8f}, {SmRelease, 2.f}, {SmReverbOn, 1}, {SmReverbMix, 0.4f}, {SmVolume, 1.0000f}}},
      {"Circle Pad", V{{SmMorphRate, 0.15f}, {SmMorphMode, 1}, {SmAttack, 0.6f}, {SmRelease, 1.8f}, {SmChorusOn, 1}, {SmReverbOn, 1}, {SmDrive, 0.35f}, {SmVolume, 0.9033f}}},
      {"Dark Spectrum", V{{SmMorphX, 0.2f}, {SmMorphY, 0.8f}, {SmMorphRate, 0.08f}, {SmMorphMode, 2}, {SmTranspose, -12}, {SmAttack, 1.f}, {SmRelease, 2.f}, {SmReverbOn, 1}, {SmDrive, 0.35f}, {SmVolume, 0.9256f}}},
      {"Figure Pad", V{{SmMorphRate, 0.25f}, {SmMorphMode, 4}, {SmAttack, 0.5f}, {SmRelease, 1.5f}, {SmChorusOn, 1}, {SmChorusDepth, 0.7f}, {SmVolume, 1.0000f}}},
      {"Air Choir", V{{SmMorphX, 0.5f}, {SmMorphY, 1}, {SmMorphRate, 0.12f}, {SmMorphMode, 2}, {SmNoise, 0.15f}, {SmNoiseColor, 0.7f}, {SmAttack, 0.7f}, {SmRelease, 2.f}, {SmReverbOn, 1}, {SmReverbMix, 0.45f}, {SmVolume, 1.0000f}}},
      {"Morph Organ", V{{SmMorphX, 0.3f}, {SmMorphY, 0.3f}, {SmSustain, 1}, {SmRelease, 0.1f}, {SmChorusOn, 1}, {SmVolume, 1.0000f}}},
      {"Spectral EP", V{{SmMorphX, 0.7f}, {SmMorphY, 0.1f}, {SmDecay, 1.5f}, {SmSustain, 0.2f}, {SmRelease, 0.4f}, {SmChorusOn, 1}, {SmDrive, 0.35f}, {SmVolume, 1.0000f}}},
      {"Moving Keys", V{{SmMorphRate, 1.5f}, {SmMorphMode, 2}, {SmDecay, 1.2f}, {SmSustain, 0.4f}, {SmRelease, 0.3f}, {SmDrive, 0.35f}, {SmVolume, 0.8463f}}},
      {"Morph Lead", V{{SmVoices, 1}, {SmGlide, 0.05f}, {SmMorphRate, 0.8f}, {SmMorphMode, 3}, {SmRelease, 0.2f}, {SmDelayOn, 1}, {SmDelayFb, 0.3f}, {SmDrive, 0.35f}, {SmVolume, 0.9262f}}},
      {"Throat Lead", V{{SmVoices, 1}, {SmMorphX, 0.5f}, {SmMorphY, 0.5f}, {SmMorphRate, 2.f}, {SmMorphMode, 4}, {SmDrive, 0.3f}, {SmRelease, 0.2f}, {SmVolume, 0.9989f}}},
      {"Bright Edge", V{{SmVoices, 1}, {SmMorphX, 1}, {SmMorphY, 1}, {SmDrive, 0.4f}, {SmRelease, 0.15f}, {SmDelayOn, 1}, {SmVolume, 0.8208f}}},
      {"Spectral Bass", V{{SmVoices, 1}, {SmTranspose, 0}, {SmMorphX, 0.2f}, {SmMorphY, 0.2f}, {SmRelease, 0.1f}, {SmDrive, 0.5f}, {SmVolume, 1.0000f}}},
      {"Wobble Spectrum", V{{SmVoices, 1}, {SmTranspose, 0}, {SmMorphRate, 4.f}, {SmMorphMode, 2}, {SmRelease, 0.1f}, {SmDrive, 0.5f}, {SmVolume, 1.0000f}}},
      {"Spectral Rain", V{{SmMorphRate, 3.f}, {SmMorphMode, 1}, {SmSpeed, 2.f}, {SmNoise, 0.3f}, {SmAttack, 0.5f}, {SmRelease, 2.5f}, {SmDelayOn, 1}, {SmDelayFb, 0.6f}, {SmReverbOn, 1}, {SmVolume, 1.0000f}}},
      {"Frozen Wash", V{{SmLoop, 3}, {SmSpeed, 0.3f}, {SmAttack, 1.5f}, {SmRelease, 3.f}, {SmReverbOn, 1}, {SmReverbDecay, 0.85f}, {SmReverbMix, 0.6f}, {SmDrive, 0.35f}, {SmVolume, 0.9033f}}},
      {"Ping Pong Spectra", V{{SmLoop, 2}, {SmSpeed, 0.6f}, {SmMorphRate, 0.3f}, {SmMorphMode, 1}, {SmAttack, 0.8f}, {SmRelease, 2.f}, {SmChorusOn, 1}, {SmDrive, 0.35f}, {SmVolume, 0.9122f}}},
      {"Spectra Bell", V{{SmMorphX, 1}, {SmMorphY, 0.4f}, {SmDecay, 3.f}, {SmSustain, 0}, {SmRelease, 2.f}, {SmReverbOn, 1}, {SmTranspose, 12}, {SmVolume, 1.0000f}}},
      {"Spectral Strings", V{{SmMorphX, 0.4f}, {SmMorphY, 0.6f}, {SmMorphRate, 0.2f}, {SmMorphMode, 1}, {SmAttack, 0.35f}, {SmRelease, 1.f}, {SmChorusOn, 1}, {SmChorusDepth, 0.7f}, {SmVolume, 1.0000f}}},
      {"Morph Brass", V{{SmMorphX, 0.8f}, {SmMorphY, 0.3f}, {SmAttack, 0.08f}, {SmDecay, 0.6f}, {SmSustain, 0.8f}, {SmRelease, 0.3f}, {SmDrive, 0.2f}, {SmVolume, 0.8687f}}},
      {"Spectral Sweep FX", V{{SmMorphRate, 6.f}, {SmMorphMode, 4}, {SmSpeed, 3.f}, {SmNoise, 0.4f}, {SmDelayOn, 1}, {SmDelayFb, 0.7f}, {SmRelease, 1.f}, {SmDrive, 0.35f}, {SmVolume, 0.9183f}}},
  };
  p.editorWidth = 840;
  p.ownTitleBand = true;  // the editor draws the title band (name and icon)
  return p;
}

// ----------------------------------------------------------- Grain Scanner
PluginInfo grainScanInfo() {
  PluginInfo p{"gl.grainscan", "Grain Scanner", "Sampler", PluginKind::Generator, {}, true, {}};
  auto& q = p.params;
  q.resize(GsCount);
  q[GsAttack] = lin("Grain attack", "", 50, 500, 204);
  q[GsHold] = lin("Grain hold", "", 0, 500, 50);
  q[GsGrainSpace] = lin("Grain spacing", "", 125, 1000, 611);
  q[GsWaveSpace] = lin("Wave spacing", "", -1000, 1000, 611);
  q[GsFxDepth] = lin("Effect depth", "", 0, 384, 0);
  q[GsFxSpeed] = lin("Effect speed", "", 4, 200, 180);
  q[GsRandom] = lin("Randomness", "", 0, 256, 0);
  q[GsStereo] = lin("Stereo", "", 0, 64, 0);
  q[GsLoop] = tog("Loop", false);
  q[GsHoldOn] = tog("Hold", false);
  q[GsStart] = lin("Start", "", 0, 4096, 0);
  q[GsTransHold] = lin("Transient hold", "", 0, 500, 228);
  q[GsTrigger] = ch("Key to", {"Pitch", "Percent", "Step", "Transient"}, 0);
  q[GsTransSource] = ch("Transient source", {"Auto", "Slices", "Markers"}, 0);
  q[GsTempoLock] = tog("Tempo locked", false);
  q[GsEnvOn] = tog("Envelope", false);
  q[GsEnvAttack] = lin("Env attack", "s", 0, 10, 0);
  q[GsEnvHold] = lin("Env hold", "s", 0, 10, 0);
  q[GsEnvDecay] = lin("Env decay", "s", 0, 10, 0.5);
  q[GsEnvSustain] = lin("Env sustain", "", 0, 1, 1);
  q[GsEnvRelease] = lin("Env release", "s", 0, 10, 0.05);
  q[GsVolume] = lin("Volume", "", 0, 1, 0.8);
  q[GsRoot] = lin("Root note", "note", 0, 127, 60);
  p.presets = {
      {"Half Speed", V{{GsWaveSpace, 411}, {GsVolume, 0.5023f}}},
      {"Reverse Cloud", V{{GsWaveSpace, -611}, {GsRandom, 90}, {GsStereo, 40}}},
      {"Stutter Steps", V{{GsGrainSpace, 400}, {GsWaveSpace, 107}, {GsHold, 120}, {GsLoop, 1}, {GsVolume, 0.2249f}}},
      {"Shimmer Freeze", V{{GsWaveSpace, 0}, {GsFxDepth, 200}, {GsFxSpeed, 60}, {GsStereo, 64}, {GsHoldOn, 1}, {GsVolume, 0.5503f}}},

      // K-481 bank (2026-12-15): new presets (sample-shaping: unity gain against the source).
      {"Natural Scan", V{{GsWaveSpace, 611}, {GsRandom, 20}, {GsVolume, 0.6011f}}},
      {"Quarter Crawl", V{{GsWaveSpace, 153}, {GsGrainSpace, 500}, {GsStereo, 32}, {GsVolume, 0.5708f}}},
      {"Double Rush", V{{GsWaveSpace, 1000}, {GsGrainSpace, 700}, {GsVolume, 0.8419f}}},
      {"Back Crawl", V{{GsWaveSpace, -300}, {GsRandom, 60}, {GsStereo, 48}, {GsVolume, 1.0000f}}},
      {"Dense Grains", V{{GsGrainSpace, 200}, {GsAttack, 120}, {GsHold, 20}, {GsVolume, 0.3509f}}},
      {"Sparse Grains", V{{GsGrainSpace, 900}, {GsAttack, 300}, {GsHold, 150}, {GsStereo, 40}, {GsVolume, 1.0000f}}},
      {"Wide Random", V{{GsRandom, 200}, {GsStereo, 64}, {GsAttack, 400}, {GsEnvOn, 1}, {GsEnvAttack, 0.6f}, {GsEnvRelease, 1.5f}, {GsVolume, 1.0000f}}},
      {"Wobble Scan", V{{GsFxDepth, 300}, {GsFxSpeed, 120}, {GsVolume, 0.6734f}}},
      {"Frozen Start", V{{GsWaveSpace, 0}, {GsHoldOn, 1}, {GsStart, 1024}, {GsStereo, 50}, {GsEnvOn, 1}, {GsEnvAttack, 0.5f}, {GsEnvRelease, 1.2f}, {GsVolume, 0.8415f}}},
      {"Percent Keys", V{{GsTrigger, 1}, {GsEnvOn, 1}, {GsEnvDecay, 0.8f}, {GsEnvSustain, 0.5f}, {GsEnvRelease, 0.3f}, {GsVolume, 1.0000f}}},
      {"Step Keys", V{{GsTrigger, 2}, {GsLoop, 1}, {GsGrainSpace, 450}, {GsVolume, 0.6833f}}},
      {"Transient Hits", V{{GsTrigger, 3}, {GsTransHold, 150}, {GsVolume, 0.6263f}}},
  };
  p.editorWidth = 840;
  p.ownTitleBand = true;  // the editor draws the title band (name and icon)
  return p;
}

// ------------------------------------------------------- Spline Scratcher
PluginInfo splineScratchInfo() {
  PluginInfo p{"gl.splinescratch", "Spline Scratch", "Sampler", PluginKind::Generator, {}, true, {}};
  auto& q = p.params;
  q.resize(SsCount);
  q[SsSpeed] = lin("Speed", "", 0, 1024, 512);
  q[SsAttack] = lin("Attack", "ms", 0, 100, 25);  // K-538: units (were empty)
  q[SsRelease] = lin("Release", "ms", 0, 5000, 2500);
  q[SsStartWave] = lin("Start", "", 0, 10000, 0);
  q[SsEndWave] = lin("End", "", 0, 10000, 10000);
  q[SsSplineMode] = ch("Spline type", {"Position", "Speed"}, 0);
  q[SsVolume] = lin("Volume", "%", 0, 1, 0.8);
  q[SsContinuous] = tog("Continuous output", false);
  p.presets = {
      {"Default", V{}},
      {"Fast Cuts", V{{SsSpeed, 768}, {SsAttack, 5}, {SsRelease, 600}}},
      {"Slow Drag", V{{SsSpeed, 256}, {SsAttack, 60}}},
      // K-481 batch 10 (2026-12-15).
      {"Middle Run", V{{SsStartWave, 1000}, {SsEndWave, 6000}, {SsAttack, 40}, {SsRelease, 300}}},
      {"Second Half", V{{SsStartWave, 5000}, {SsSpeed, 640}, {SsVolume, 1.f}}},
      {"Narrow Window", V{{SsStartWave, 2000}, {SsEndWave, 4000}, {SsAttack, 10}, {SsRelease, 1200}}},
      {"Endless Run", V{{SsContinuous, 1}, {SsSpeed, 448}}},
      {"Soft Fade", V{{SsAttack, 100}, {SsRelease, 5000}, {SsSpeed, 384}}},
      // K-481 (2026-12-16): eight more (target 16).
      {"Quarter Speed", V{{SsSpeed, 128}}},
      {"Full Speed", V{{SsSpeed, 1024}}},
      {"Early Window", V{{SsStartWave, 500}, {SsEndWave, 3000}}},
      {"Wide Window", V{{SsStartWave, 1000}, {SsEndWave, 9000}}},
      {"Soft Cuts", V{{SsSpeed, 768}, {SsAttack, 40}, {SsRelease, 800}}},
      {"Snappy", V{{SsAttack, 0}, {SsRelease, 200}}},
      {"Long Tail", V{{SsAttack, 30}, {SsRelease, 4000}}},
      {"Endless Slow", V{{SsContinuous, 1}, {SsSpeed, 200}}},
  };
  p.editorWidth = 840;
  p.ownTitleBand = true;  // the editor draws the title band (name and icon)
  return p;
}

}  // namespace

void appendMetalInfos(std::vector<PluginInfo>& v) {
  v.push_back(alloyInfo());
  v.push_back(spectraMorphInfo());
  v.push_back(grainScanInfo());
  v.push_back(splineScratchInfo());
}

}  // namespace gl::packs::models
