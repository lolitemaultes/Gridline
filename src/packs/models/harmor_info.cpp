// Gridline — Resynth (gl.harmor): catalogue entry and factory presets.
#include <string>
#include <vector>
#include "../Packs.h"
#include "harmor.h"
#include "models.h"

namespace gl::packs::models {

namespace {

using namespace hm;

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

PluginInfo harmorInfo() {
  PluginInfo p{"gl.harmor", "Halftone", "Synth", PluginKind::Generator, {}, false, {}};
  auto& q = p.params;
  q.resize(HmParamCount);
  const std::vector<std::string> fltTypes = {"Low pass", "Band pass", "Band stop", "High pass", "Soft LP",  "Soft BP",   "Soft BS",
                                             "Soft HP",  "Hill LP",   "Slope LP",  "Blend LP",  "Ripple LP", "Edge LP",   "Leak LP",
                                             "Comb",     "Band comb", "Flat BP",   "Off",       "Curve 1",   "Curve 2"};
  const std::vector<std::string> resTypes = {"Peak", "Spring", "Plateau", "Hat", "Bump", "Twin", "Dip", "Ramp", "Shelf", "Noise", "Curve 1", "Curve 2"};
  for (int pt = 0; pt < kParts; ++pt) {
    const std::string P = pt == 0 ? "A " : "B ";
    auto at = [&](int f) -> ParamDesc& { return q[static_cast<size_t>(pf(pt, f))]; };
    at(PfEnabled) = tog(P + "on", pt == 0);
    at(PfPhase) = lin(P + "start phase", "cyc", 0, 1, 0.5);
    at(PfPhaseRand) = lin(P + "phase random", "", -1, 1, 0);
    at(PfTimbreMix) = lin(P + "timbre mix", "%", 0, 1, 0);
    at(PfBlend) = ch(P + "blend", {"Fade", "Subtract", "Multiply", "Maximum", "Minimum", "Pluck"}, 0);
    at(PfSub1) = lin(P + "sub 1", "", 0, 2, 0);
    at(PfSub3) = lin(P + "sub 3", "", 0, 2, 0);
    at(PfSub4) = lin(P + "sub 4", "", 0, 2, 0);
    at(PfSubMode) = ch(P + "sub mode", {"Around", "Below"}, 0);
    at(PfProtect) = lin(P + "protection", "", 0, 1, 0);
    at(PfClip) = lin(P + "clip", "", 0, 1, 1);
    at(PfClipMode) = ch(P + "clip mode", {"High", "Soft low", "Sharp low", "Hard low", "Subtract"}, 0);
    at(PfFxMix) = lin(P + "FX / dry", "", -1, 1, 0);
    at(PfVolume) = lin(P + "volume", "", -2, 2, 1);
    at(PfEnvVolume) = lin(P + "env volume", "", 0, 4, 1);
    at(PfAutoGain) = lin(P + "auto-gain", "%", 0, 1, 0);
    at(PfVelAttTime) = tog(P + "vel > attack", false);
    at(PfVelAttLen) = tog(P + "vel > attack scale", false);
    at(PfVelRelLen) = tog(P + "vel > release", false);
    at(PfTremolo) = lin(P + "tremolo", "%", 0, 1, 0);
    at(PfTremHz) = lg(P + "tremolo speed", "Hz", 0.0156, 64, 4);
    at(PfTremGap) = lin(P + "tremolo gap", "", 0, 1, 0.5);
    at(PfBlurMix) = lin(P + "blur mix", "%", 0, 1, 1);
    at(PfTBlurAtt) = lin(P + "time blur att", "s", 0, 10, 0);
    at(PfTBlurDec) = lin(P + "time blur dec", "s", 0, 10, 0);
    at(PfHBlur) = lg(P + "harmonic blur", "", 1, 256, 1);
    at(PfHBlurLo) = lin(P + "blur low", "", 0, 1, 0.5);
    at(PfHBlurHi) = lin(P + "blur high", "", 0, 1, 0.5);
    at(PfPrism) = lin(P + "prism", "", -1, 1, 0);
    at(PfPrismMul) = tog(P + "prism multiply", false);
    at(PfHzMix) = lin(P + "harmonizer", "%", 0, 1, 0);
    at(PfHzWidth) = lin(P + "harm width", "%", 0, 1, 0.5);
    at(PfHzStrength) = lin(P + "harm strength", "%", 0, 1, 0);
    at(PfHzShift) = lin(P + "harm shift", "", -2, 7, -1);
    at(PfHzShiftStep) = lin(P + "harm shift step", "", -7, 8, -1);
    at(PfHzGap) = lin(P + "harm gap", "", -1, 8, 0);
    at(PfHzGapStep) = lin(P + "harm gap step", "", -7, 8, -1);
    at(PfUniOrder) = lin(P + "unison", "", 1, 9, 1);
    at(PfUniType) = ch(P + "unison type", {"Spread", "Smeared", "Even", "Random", "Hz"}, 0);
    at(PfUniAlt) = tog(P + "unison alternate", false);
    at(PfUniPan) = lin(P + "unison pan", "", 0, 4, 1);
    at(PfUniPitch) = lin(P + "unison pitch", "ct", 0, 75, 11);
    at(PfUniPhase) = lin(P + "unison phase", "", -1, 1, 0.5);
    at(PfFreqMul) = lin(P + "freq x", "", 1, 16, 1);
    at(PfFreqDiv) = lin(P + "freq /", "", 1, 9, 1);
    at(PfDetMul) = lin(P + "detune x", "", 1, 16, 1);
    at(PfDetDiv) = lin(P + "detune /", "", 1, 9, 1);
    at(PfPitchArt) = lin(P + "pitch env range", "ct", -6000, 6000, 1200);
    at(PfVibrato) = lin(P + "vibrato", "ct", 0, 100, 0);
    at(PfVibHz) = lg(P + "vibrato speed", "Hz", 0.125, 8, 5.66);
    at(PfPortaTime) = lin(P + "glide", "s", 0, 1.5, 0.08);
    at(PfPortaLimit) = lin(P + "glide limit", "ct", 0, 1200, 1200);
    at(PfPortaLog) = tog(P + "glide curve", true);
    at(PfPortaVar) = tog(P + "glide variable", false);
    for (int k = 0; k < 2; ++k) {
      const std::string F = P + "F" + std::to_string(k + 1) + " ";
      auto fl = [&](int f) -> ParamDesc& { return q[static_cast<size_t>(flt(pt, k, f))]; };
      fl(PfF1Type) = ch(F + "shape", fltTypes, k == 0 ? 4 : 17);
      fl(PfF1ResType) = ch(F + "reso shape", resTypes, 0);
      fl(PfF1Cut) = lin(F + "freq", "", 0, 1, 1);
      fl(PfF1Width) = lin(F + "width", "", 0, 1, 0.5);
      fl(PfF1Key) = lin(F + "key", "", -2, 2, 0);
      fl(PfF1Env) = lin(F + "env", "", -1, 1, 1);
      fl(PfF1Res) = lin(F + "reso", "%", 0, 1, 0);
      fl(PfF1ResWidth) = lin(F + "reso width", "", 0, 1, 0.5);
      fl(PfF1ResOfs) = lin(F + "reso offset", "ct", -2400, 2400, 0);
      fl(PfF1Osc) = lin(F + "self-osc", "%", 0, 1, 0);
      fl(PfF1Adapt) = tog(F + "adaptive env", false);
      fl(PfF1ResAdapt) = tog(F + "adaptive reso", false);
    }
    at(PfFMix) = lin(P + "filter mix", "", -1, 1, 1);
    at(PfPluck) = lin(P + "pluck decay", "", 0, 1, 1);
    at(PfPhType) = ch(P + "phaser shape", {"Notch", "Triangle", "Round", "Deep", "Deeper", "Needle", "Twin", "Cascade", "Block", "Linear", "Curve"}, 0);
    at(PfPhMix) = lin(P + "phaser", "%", 0, 1, 0);
    at(PfPhWidth) = lin(P + "phaser width", "", 0, 1, 0.5);
    at(PfPhOfs) = lin(P + "phaser offset", "", 0, 1, 0.5);
    at(PfPhMotion) = lin(P + "phaser motion", "", -8, 8, 3);
    at(PfPhKey) = lin(P + "phaser key", "", -2, 2, 0);
    at(PfPhScale) = ch(P + "phaser scale", {"Octaves", "Hz", "Wide"}, 0);
    at(PfImgGainMix) = lin(P + "image mix", "%", 0, 1, 1);
    at(PfImgGainScale) = lin(P + "image gain", "", 0, 1, 0.5);
    at(PfImgTime) = lin(P + "image start", "%", 0, 1, 0);
    at(PfImgTimeSmooth) = lin(P + "image smoothing", "s", 0, 2, 0.5);
    at(PfImgSpeed) = lin(P + "image speed", "", -2, 2, 1);
    at(PfImgSpeedOct) = lin(P + "image speed oct", "oct", -6, 6, 0);
    at(PfImgSharp) = lin(P + "image sharpen", "", -1, 1, 0.75);
    at(PfImgFreqMode) = ch(P + "image freq mode", {"Octaves", "Hz", "Wide Hz", "Unison"}, 0);
    at(PfImgFreqScale) = lin(P + "image freq scale", "", -2, 2, 1);
    at(PfImgFormant) = lin(P + "formant", "st", -6, 6, 0);
    at(PfImgFormantMix) = lin(P + "formant mix", "%", 0, 1, 1);
    at(PfImgLoop) = ch(P + "image loop", {"One-shot", "Loop", "Ping-pong"}, 1);
    at(PfPredelay) = lin(P + "predelay", "s", 0, 1, 0);
    at(PfRelMul) = lin(P + "poly release", "", 0, 1, 1);
  }
  q[GmModX] = lin("Mod X", "", 0, 1, 0.5);
  q[GmModY] = lin("Mod Y", "", 0, 1, 0.5);
  q[GmModZ] = lin("Mod Z", "", 0, 1, 0.5);
  q[GmLegato] = tog("Legato", false);
  q[GmPorta] = tog("Glide", false);
  q[GmVelPorta] = tog("Vel > glide", false);
  q[GmLegatoLimit] = lin("Legato limit", "ct", 0, 2400, 0);
  q[GmStrumMode] = ch("Strum mode", {"Up", "Down", "Alternate", "Random"}, 0);
  q[GmStrumTime] = lin("Strum time", "%", 0, 1, 0);
  q[GmStrumTension] = lin("Strum tension", "", -1, 1, 0);
  q[GmPartMix] = lin("Part mix", "", 0, 1, 0.5);
  q[GmVolume] = lin("Volume", "", 0, 4, 1);
  q[GmPostVolume] = lin("Post volume", "", 0, 4, 1);
  q[GmVelVol] = tog("Vel > volume", true);
  q[GmPitch] = lin("Pitch", "ct", -2400, 2400, 0);
  q[GmLfoAmt] = lin("LFO amount", "", -1, 1, 1);
  q[GmMono] = ch("Mono", {"Off", "Cut same", "Cut all", "Release all"}, 0);
  q[GmVoices] = lin("Voices", "", 1, 16, 12);
  q[FxDistType] = ch("Drive type", {"Off", "Soft", "Hill", "Flat", "Cube", "Log", "Saturate", "Rubber", "Ribbon", "Sine fold", "Crush", "Jam"}, 0);
  q[FxDistDrive] = lin("Drive", "%", 0, 1, 0.5);
  q[FxDistAsym] = lin("Drive asym", "", -0.5, 0.5, 0);
  q[FxDistOut] = lin("Drive out", "", 0, 2, 1);
  q[FxDistMix] = lin("Drive mix", "", -1, 1, 0);
  q[FxDistTone] = lg("Drive tone", "Hz", 500, 20000, 12000);
  q[FxChOrder] = lin("Chorus voices", "", 0, 9, 0);
  q[FxChDepth] = lin("Chorus depth", "%", 0, 1, 0.5);
  q[FxChSpeed] = lin("Chorus speed", "%", 0, 1, 0.75);
  q[FxChDelay] = lin("Chorus delay", "%", 0, 1, 0.0625);
  q[FxChSpread] = lin("Chorus spread", "%", 0, 1, 1);
  q[FxChCross] = lin("Chorus cross", "", -1, 1, -0.25);
  q[FxChMix] = lin("Chorus mix", "", -1, 1, 0.5);
  q[FxDlOn] = tog("Delay", false);
  q[FxDlMode] = ch("Delay mode", {"Straight", "Ping-pong", "Wide"}, 1);
  q[FxDlFeedback] = lin("Delay feedback", "%", 0, 1, 0.3);
  q[FxDlTime] = lin("Delay time", "beats", 0.01, 4, 1.5);
  q[FxDlOffset] = lin("Delay offset", "", -1, 1, 0);
  q[FxDlVol] = lin("Delay level", "", -1, 1, 0.5);
  q[FxDlPan] = lin("Delay pan", "", -1, 1, 0);
  q[FxDlLowCut] = lg("Delay low cut", "Hz", 16, 20000, 16);
  q[FxDlHighCut] = lg("Delay high cut", "Hz", 300, 20000, 20000);
  q[FxDlDamp] = tog("Delay damping", false);
  q[FxRvOn] = tog("Reverb", false);
  q[FxRvLowCut] = lg("Reverb low cut", "Hz", 16, 20000, 60);
  q[FxRvHighCut] = lg("Reverb high cut", "Hz", 300, 20000, 6000);
  q[FxRvPredelay] = lin("Reverb predelay", "s", 0, 0.5, 0);
  q[FxRvRoom] = lin("Reverb room", "%", 0, 1, 0.4);
  q[FxRvDiffusion] = lin("Reverb diffusion", "%", 0, 1, 1);
  q[FxRvDecay] = lin("Reverb decay", "s", 0.1, 9, 3.9);
  q[FxRvDamp] = lg("Reverb damping", "Hz", 300, 20000, 6000);
  q[FxRvColor] = lin("Reverb colour", "", 0, 4, 2);
  q[FxRvMix] = lin("Reverb mix", "", -1, 1, 0.5);
  q[FxCompType] = ch("Comp type", {"Off", "Limit", "Warm", "Hot", "Burn"}, 0);
  q[FxCompAmount] = lin("Comp amount", "%", 0, 1, 0.5);
  q[FxCompLow] = lin("Comp low", "", 0, 2, 1);
  q[FxCompMid] = lin("Comp mid", "", 0, 2, 1);
  q[FxCompHigh] = lin("Comp high", "", 0, 2, 1);
  q[FxEqMix] = lin("EQ curve mix", "%", 0, 1, 1);
  using Ov = std::vector<std::pair<int, float>>;
  p.presets = {
      {"Init saw", {}},
      {"Phased pad", Ov{{pf(0, PfPhMix), 0.8f}, {pf(0, PfPhMotion), 1.5f}, {pf(0, PfUniOrder), 5}, {pf(0, PfUniPitch), 18}, {pf(0, PfHBlur), 3},
                        {pf(0, PfTBlurAtt), 0.6f}, {pf(0, PfTBlurDec), 1.2f}, {flt(0, 0, PfF1Cut), 0.75f}, {FxRvOn, 1}, {FxChOrder, 3}}},
      {"Prism keys", Ov{{pf(0, PfPrism), 0.35f}, {pf(0, PfPluck), 0.45f}, {flt(0, 0, PfF1Cut), 0.85f}, {flt(0, 0, PfF1Key), 1},
                        {pf(0, PfTremolo), 0.15f}, {FxDlOn, 1}, {FxDlFeedback, 0.25f}}},
      {"Two-part stack", Ov{{pf(1, PfEnabled), 1}, {pf(1, PfFreqMul), 2}, {pf(1, PfTimbreMix), 1}, {pf(1, PfHzMix), 0.6f},
                            {flt(1, 0, PfF1Cut), 0.6f}, {flt(1, 0, PfF1Res), 0.5f}, {GmPartMix, 0.45f}, {FxDistType, 1}, {FxDistDrive, 0.3f}}},
      {"Swept band", Ov{{flt(0, 0, PfF1Type), 1}, {flt(0, 0, PfF1Cut), 0.55f}, {flt(0, 0, PfF1Res), 0.6f}, {flt(0, 0, PfF1Width), 0.3f},
                        {pf(0, PfVibrato), 15}, {pf(0, PfUniOrder), 3}, {FxRvOn, 1}, {FxRvMix, 0.3f}}},
  };
  {  // K-481 bank (2026-12-14): the rest of the 48. Volume is fitted to -13 LUFS on the category phrase.
    auto A = [&](const char* name, Ov v) { p.presets.push_back({name, std::move(v)}); };
    auto cut = [](float v) { return std::make_pair(flt(0, 0, PfF1Cut), v); };
    auto res = [](float v) { return std::make_pair(flt(0, 0, PfF1Res), v); };
    auto a0 = [](int f, float v) { return std::make_pair(pf(0, f), v); };
    auto b1 = [](int f, float v) { return std::make_pair(pf(1, f), v); };
    // Bass
    A("Sub Saw Bass", Ov{cut(0.35f), a0(PfSub1, 0.8f), {GmPitch, -1200}, {GmMono, 2}, {GmPorta, 1}, {GmVolume, 1.598f}});
    A("Plucked Low", Ov{cut(0.45f), a0(PfPluck, 0.3f), a0(PfBlend, 5), {GmPitch, -1200}, {GmMono, 2}, {GmVolume, 1.793f}});
    A("Resonant Low", Ov{cut(0.3f), res(0.6f), {GmPitch, -1200}, {GmMono, 2}, {GmPorta, 1}, {GmVolume, 1.624f}});
    A("Driven Bass", Ov{cut(0.4f), a0(PfSub1, 0.5f), {FxDistType, 6}, {FxDistDrive, 0.6f}, {GmPitch, -1200}, {GmMono, 2}, {GmVolume, 0.261f}});
    A("Hollow Low", Ov{cut(0.5f), a0(PfPrism, -0.3f), {GmPitch, -1200}, {GmMono, 2}, {GmVolume, 1.632f}});
    A("Unison Bass", Ov{cut(0.38f), a0(PfUniOrder, 3), a0(PfUniPitch, 9), {GmPitch, -1200}, {GmMono, 2}, {GmVolume, 1.606f}});
    A("Octave Bass", Ov{cut(0.4f), b1(PfEnabled, 1), b1(PfFreqMul, 2), {GmPartMix, 0.5f}, {GmPitch, -1200}, {GmMono, 2}, {GmVolume, 0.798f}});
    A("Rubber Glide", Ov{cut(0.32f), res(0.45f), a0(PfPortaTime, 0.15f), {GmPorta, 1}, {GmLegato, 1}, {GmPitch, -1200}, {GmMono, 2}, {GmVolume, 1.697f}});
    // Lead
    A("Prism Lead", Ov{cut(0.8f), a0(PfPrism, 0.25f), a0(PfVibrato, 12), {GmMono, 2}, {GmPorta, 1}, {FxDlOn, 1}, {FxDlVol, 0.3f}, {GmVolume, 0.95f}});
    A("Harmonized Lead", Ov{cut(0.75f), a0(PfHzMix, 0.6f), a0(PfHzStrength, 0.5f), {GmMono, 2}, {GmPorta, 1}, {GmVolume, 1.067f}});
    A("Unison Lead", Ov{cut(0.8f), a0(PfUniOrder, 5), a0(PfUniPitch, 15), {GmMono, 2}, {FxDlOn, 1}, {FxDlVol, 0.25f}, {GmVolume, 1.196f}});
    A("Driven Lead", Ov{cut(0.7f), res(0.3f), {FxDistType, 2}, {FxDistDrive, 0.5f}, {GmMono, 2}, {GmPorta, 1}, {GmVolume, 0.418f}});
    // Pad
    A("Blur Pad", Ov{cut(0.65f), a0(PfHBlur, 6), a0(PfTBlurAtt, 1.f), a0(PfTBlurDec, 2.f), a0(PfUniOrder, 3), {FxRvOn, 1}, {FxChOrder, 3}, {GmVolume, 2.012f}});
    A("Formant Pad", Ov{cut(0.7f), a0(PfImgFormant, 3), a0(PfUniOrder, 4), a0(PfUniPitch, 14), a0(PfTBlurAtt, 0.8f), {FxRvOn, 1}, {GmVolume, 1.236f}});
    A("Tremolo Pad", Ov{cut(0.6f), a0(PfTremolo, 0.5f), a0(PfTremHz, 3), a0(PfUniOrder, 3), a0(PfTBlurAtt, 0.6f), {FxRvOn, 1}, {GmVolume, 1.436f}});
    A("Wide Stack Pad", Ov{cut(0.7f), b1(PfEnabled, 1), b1(PfFreqMul, 2), b1(PfUniOrder, 5), a0(PfUniOrder, 5), {GmPartMix, 0.4f},
                           a0(PfTBlurAtt, 0.8f), {FxRvOn, 1}, {FxChOrder, 4}, {GmVolume, 0.563f}});
    A("Dark Phase Pad", Ov{cut(0.45f), a0(PfPhMix, 0.7f), a0(PfPhMotion, 0.8f), a0(PfTBlurAtt, 1.f), {FxRvOn, 1}, {FxRvMix, 0.6f}, {GmVolume, 1.347f}});
    A("Harmonic Choir", Ov{cut(0.75f), a0(PfHzMix, 0.8f), a0(PfHzStrength, 0.7f), a0(PfUniOrder, 4), a0(PfTBlurAtt, 0.8f), {FxRvOn, 1}, {FxChOrder, 3}, {GmVolume, 1.546f}});
    // Keys
    A("Soft Keys", Ov{cut(0.6f), a0(PfPluck, 0.6f), a0(PfBlend, 5), {FxChOrder, 2}, {GmVolume, 0.809f}});
    A("Prism Piano", Ov{cut(0.75f), a0(PfPrism, 0.15f), a0(PfPluck, 0.55f), a0(PfBlend, 5), {FxRvOn, 1}, {FxRvMix, 0.25f}, {GmVolume, 0.706f}});
    A("Organ Tone", Ov{cut(0.65f), a0(PfSub1, 0.6f), a0(PfSub3, 0.4f), a0(PfTremolo, 0.15f), {FxChOrder, 3}, {GmVolume, 0.762f}});
    // Pluck
    A("Short Pluck", Ov{cut(0.7f), a0(PfPluck, 0.25f), a0(PfBlend, 5), {GmVolume, 1.208f}});
    A("Harp Pick", Ov{cut(0.8f), a0(PfPluck, 0.4f), a0(PfBlend, 5), {FxRvOn, 1}, {FxRvMix, 0.3f}, {GmVolume, 1.022f}});
    A("Echo Pick", Ov{cut(0.7f), a0(PfPluck, 0.3f), a0(PfBlend, 5), {FxDlOn, 1}, {FxDlVol, 0.45f}, {GmVolume, 1.05f}});
    A("Resonant Pick", Ov{cut(0.5f), res(0.5f), a0(PfPluck, 0.3f), a0(PfBlend, 5), {GmVolume, 1.191f}});
    A("Wide Pick", Ov{cut(0.75f), a0(PfUniOrder, 3), a0(PfUniPitch, 10), a0(PfPluck, 0.3f), a0(PfBlend, 5), {FxChOrder, 3}, {GmVolume, 1.298f}});
    A("Prism Pick", Ov{cut(0.8f), a0(PfPrism, 0.4f), a0(PfPluck, 0.3f), a0(PfBlend, 5), {GmVolume, 1.117f}});
    A("Muted Pick", Ov{cut(0.4f), a0(PfPluck, 0.2f), a0(PfBlend, 5), {GmVolume, 1.675f}});
    // Bell
    A("Prism Bell", Ov{cut(0.9f), a0(PfPrism, 0.7f), a0(PfPluck, 0.7f), a0(PfBlend, 5), {FxRvOn, 1}, {GmVolume, 0.914f}});
    A("Bright Chime", Ov{cut(0.95f), a0(PfPrism, 0.5f), a0(PfFreqMul, 2), a0(PfPluck, 0.6f), a0(PfBlend, 5), {FxDlOn, 1}, {FxDlVol, 0.3f}, {GmVolume, 0.835f}});
    A("Low Bell", Ov{cut(0.7f), a0(PfPrism, -0.5f), a0(PfPluck, 0.75f), a0(PfBlend, 5), {FxRvOn, 1}, {FxRvMix, 0.4f}, {GmVolume, 0.949f}});
    A("Glass Tines", Ov{cut(0.9f), a0(PfPrism, 0.3f), a0(PfHzMix, 0.5f), a0(PfPluck, 0.6f), a0(PfBlend, 5), {FxChOrder, 3}, {GmVolume, 1.062f}});
    // Brass & Strings
    A("Brass Swell", Ov{cut(0.45f), res(0.2f), a0(PfTBlurAtt, 0.3f), a0(PfUniOrder, 2), {FxRvOn, 1}, {FxRvMix, 0.25f}, {GmVolume, 1.165f}});
    A("Section Strings", Ov{cut(0.65f), a0(PfUniOrder, 5), a0(PfUniPitch, 16), a0(PfTBlurAtt, 0.4f), a0(PfVibrato, 8), {FxChOrder, 3}, {FxRvOn, 1}, {GmVolume, 1.122f}});
    A("Solo Bow", Ov{cut(0.6f), a0(PfVibrato, 18), a0(PfVibHz, 5), a0(PfTBlurAtt, 0.2f), {GmMono, 2}, {FxRvOn, 1}, {FxRvMix, 0.3f}, {GmVolume, 1.533f}});
    // Sequence
    A("Seq Pluck", Ov{cut(0.6f), a0(PfPluck, 0.2f), a0(PfBlend, 5), {FxDlOn, 1}, {FxDlVol, 0.3f}, {GmVolume, 1.288f}});
    A("Seq Resonant", Ov{cut(0.45f), res(0.6f), a0(PfPluck, 0.25f), a0(PfBlend, 5), {GmVolume, 1.184f}});
    A("Seq Gate", Ov{cut(0.65f), a0(PfTremolo, 1.f), a0(PfTremHz, 8), a0(PfTremGap, 0.6f), {GmVolume, 1.675f}});
    // Texture
    A("Smeared Air", Ov{cut(0.8f), a0(PfHBlur, 16), a0(PfTBlurAtt, 2.f), a0(PfTBlurDec, 3.f), a0(PfPhaseRand, 1), {FxRvOn, 1}, {FxRvMix, 0.6f}, {GmVolume, 2.691f}});
    A("Moving Comb", Ov{{flt(0, 0, PfF1Type), 14}, cut(0.5f), a0(PfPhMix, 0.6f), a0(PfPhMotion, 2), {FxDlOn, 1}, {FxRvOn, 1}, {GmVolume, 1.106f}});
    A("Harmonic Drift", Ov{cut(0.7f), a0(PfHzMix, 0.7f), a0(PfHzShift, 2), a0(PfUniOrder, 4), a0(PfTBlurAtt, 1.f), {FxChOrder, 4}, {FxRvOn, 1}, {GmVolume, 1.842f}});
    // FX
    A("Pitch Fall", Ov{cut(0.7f), a0(PfPitchArt, -2400), {FxDlOn, 1}, {FxDlVol, 0.4f}, {GmVolume, 0.963f}});
    A("Crushed Sweep", Ov{cut(0.6f), res(0.5f), {FxDistType, 10}, {FxDistDrive, 0.6f}, a0(PfPhMix, 0.6f), a0(PfPhMotion, 4), {GmVolume, 0.158f}});
  }
  p.editorWidth = 1020;
  // K-481 batch 3 (2026-12-12): each failing preset's level, fitted to -13 LUFS on its category phrase (true
  // peak at most -0.5 dBTP): replaces the preset's own value, or adds one.
  for (const auto& [name, level] : std::initializer_list<std::pair<const char*, float>>{
      {"Two-part stack", 0.3632f},
      {"Swept band", 2.7773f}})
    for (auto& pr : p.presets)
      if (pr.name == name) {
        bool set = false;
        for (auto& kv : pr.values)
          if (kv.first == GmVolume) kv.second = level, set = true;
        if (!set) pr.values.push_back({GmVolume, level});
      }
  return p;
}

}  // namespace gl::packs::models
