// Gridline — "samplers" pack: catalogue entries.
#include "../Packs.h"
#include "patchplayer.h"
#include "samplers.h"

namespace gl::packs::samplers {

namespace {

ParamDesc lin(const char* n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc lg(const char* n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Log, {}};
}
ParamDesc tog(const char* n, double d) { return ParamDesc{n, "", 0, 1, d, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(const char* n, std::vector<std::string> c, double d) {
  double mx = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, mx, d, ParamKind::Choice, ParamScale::Linear, std::move(c)};
}

PluginInfo multisampler() {
  PluginInfo p;
  p.type = "gl.multisampler";
  p.name = "Multisampler";
  p.category = "Samplers";
  p.kind = PluginKind::Generator;
  p.usesSample = false;  // data holds a zone map, not a path
  p.editorWidth = 980;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark)
  p.params.resize(MsCount);
  p.params[MsVolume] = lin("Volume", "%", 0, 1, 0.8);
  p.params[MsTranspose] = lin("Transpose", "st", -24, 24, 0);
  p.params[MsFine] = lin("Fine tune", "ct", -100, 100, 0);
  p.params[MsPolyphony] = lin("Polyphony", "", 1, kMaxVoices, 32);
  p.params[MsPlayMode] = ch("Play mode", {"Poly", "Mono", "Legato"}, 0);
  p.params[MsGlide] = lin("Glide", "s", 0, 2, 0);
  p.params[MsRoundRobin] = ch("Round robin", {"Layer", "Cycle", "Random", "No repeat"}, 1);
  p.params[MsVelAmp] = lin("Velocity", "%", 0, 1, 0.7);
  p.params[MsInterp] = ch("Interpolation", {"Linear", "Cubic", "Sinc"}, 1);
  p.params[MsAttack] = lg("Attack", "s", 0.001, 10, 0.002);
  p.params[MsHold] = lin("Hold", "s", 0, 5, 0);
  p.params[MsDecay] = lg("Decay", "s", 0.01, 20, 1.0);
  p.params[MsSustain] = lin("Sustain", "%", 0, 1, 1.0);
  p.params[MsRelease] = lg("Release", "s", 0.005, 20, 0.3);
  p.params[MsFilterType] = ch("Filter", {"Off", "Low", "High", "Band", "Notch"}, 0);
  p.params[MsCutoff] = lg("Cutoff", "Hz", 20, 20000, 8000);
  p.params[MsResonance] = lin("Resonance", "%", 0, 1, 0.1);
  p.params[MsKeyTrack] = lin("Key track", "%", 0, 1, 0);
  p.params[MsVelCutoff] = lin("Vel > cutoff", "%", 0, 1, 0);
  p.params[MsEnvAmount] = lin("Env > cutoff", "oct", -8, 8, 0);
  p.params[MsModAttack] = lg("Mod attack", "s", 0.001, 10, 0.005);
  p.params[MsModDecay] = lg("Mod decay", "s", 0.01, 20, 0.6);
  p.params[MsModSustain] = lin("Mod sustain", "%", 0, 1, 0);
  p.params[MsModRelease] = lg("Mod release", "s", 0.005, 20, 0.3);
  p.params[MsModPitch] = lin("Env > pitch", "st", -24, 24, 0);
  p.params[MsLfoShape] = ch("LFO shape", {"Sine", "Triangle", "Square", "Saw", "Random"}, 0);
  p.params[MsLfoRate] = lg("LFO rate", "Hz", 0.05, 30, 5);
  p.params[MsLfoDelay] = lin("LFO delay", "s", 0, 5, 0.2);
  p.params[MsLfoPitch] = lin("LFO > pitch", "ct", 0, 1200, 0);
  p.params[MsLfoCutoff] = lin("LFO > cutoff", "oct", 0, 4, 0);
  p.params[MsLfoAmp] = lin("LFO > volume", "%", 0, 1, 0);
  p.params[MsLfoPan] = lin("LFO > pan", "%", 0, 1, 0);
  p.params[MsFactorySet] = ch("Factory set", factorySetNames(), 0);
  p.presets = {
      {"Tine Keys", {{MsFactorySet, 0.f}, {MsRelease, 0.45f}, {MsDecay, 2.5f}, {MsSustain, 0.6f}}},
      {"Glass Bells", {{MsFactorySet, 1.f}, {MsRelease, 2.5f}, {MsLfoPitch, 8.f}, {MsLfoRate, 4.5f}}},
      {"Slow Pad", {{MsFactorySet, 2.f}, {MsAttack, 0.9f}, {MsRelease, 2.2f}, {MsFilterType, 1.f}, {MsCutoff, 2400.f},
                    {MsLfoCutoff, 0.6f}, {MsLfoRate, 0.35f}, {MsLfoPan, 0.35f}}},
      {"Mono Bass", {{MsFactorySet, 3.f}, {MsPlayMode, 2.f}, {MsGlide, 0.07f}, {MsFilterType, 1.f}, {MsCutoff, 500.f},
                     {MsResonance, 0.35f}, {MsEnvAmount, 3.5f}, {MsModDecay, 0.35f}, {MsRelease, 0.08f}}},
      {"Soft Pluck", {{MsFactorySet, 4.f}, {MsSustain, 0.f}, {MsDecay, 0.9f}, {MsFilterType, 1.f}, {MsCutoff, 1200.f},
                      {MsEnvAmount, 3.f}, {MsModDecay, 0.25f}, {MsVelCutoff, 0.5f}}},

      // K-481 bank (2026-12-15): new presets on the factory sets, levelled below.
      {"Tremolo Tines", {{MsFactorySet, 0.f}, {MsDecay, 3.f}, {MsSustain, 0.5f}, {MsRelease, 0.5f}, {MsLfoAmp, 0.4f}, {MsLfoRate, 5.f}, {MsLfoDelay, 0.f}, {MsVolume, 0.4933f}}},
      {"Dark Tines", {{MsFactorySet, 0.f}, {MsFilterType, 1.f}, {MsCutoff, 1800.f}, {MsDecay, 2.f}, {MsSustain, 0.5f}, {MsRelease, 0.4f}, {MsVolume, 0.4663f}}},
      {"Music Box Bells", {{MsFactorySet, 1.f}, {MsTranspose, 12.f}, {MsDecay, 1.5f}, {MsSustain, 0.f}, {MsRelease, 1.f}, {MsVolume, 0.4840f}}},
      {"Soft Bell Pad", {{MsFactorySet, 1.f}, {MsAttack, 0.6f}, {MsRelease, 2.5f}, {MsLfoPan, 0.4f}, {MsLfoRate, 0.4f}, {MsVolume, 0.2608f}}},
      {"Wide Warm Pad", {{MsFactorySet, 2.f}, {MsAttack, 1.2f}, {MsRelease, 3.f}, {MsLfoPan, 0.6f}, {MsLfoRate, 0.25f}, {MsLfoPitch, 6.f}, {MsVolume, 0.6970f}}},
      {"Pad Strings", {{MsFactorySet, 2.f}, {MsAttack, 0.35f}, {MsRelease, 1.2f}, {MsFilterType, 1.f}, {MsCutoff, 4000.f}, {MsLfoPitch, 10.f}, {MsLfoRate, 5.f}, {MsVolume, 0.5402f}}},
      {"Plucked Low Zone", {{MsFactorySet, 3.f}, {MsPlayMode, 1.f}, {MsSustain, 0.f}, {MsDecay, 0.6f}, {MsFilterType, 1.f}, {MsCutoff, 400.f}, {MsEnvAmount, 4.f}, {MsModDecay, 0.2f}, {MsRelease, 0.06f}, {MsVolume, 1.0000f}}},
      {"Sub Glide", {{MsFactorySet, 3.f}, {MsPlayMode, 2.f}, {MsGlide, 0.12f}, {MsFilterType, 1.f}, {MsCutoff, 900.f}, {MsRelease, 0.1f}, {MsVolume, 0.5874f}}},
      {"Zone Snap", {{MsFactorySet, 4.f}, {MsSustain, 0.f}, {MsDecay, 0.6f}, {MsFilterType, 1.f}, {MsCutoff, 3000.f}, {MsEnvAmount, 2.f}, {MsModDecay, 0.15f}, {MsVolume, 0.8642f}}},
      {"Zone Pattern", {{MsFactorySet, 4.f}, {MsSustain, 0.f}, {MsDecay, 0.35f}, {MsRelease, 0.1f}, {MsFilterType, 1.f}, {MsCutoff, 1500.f}, {MsResonance, 0.4f}, {MsEnvAmount, 3.f}, {MsModDecay, 0.12f}, {MsVolume, 1.0000f}}},
      {"Pitch Drop Pluck", {{MsFactorySet, 4.f}, {MsModPitch, -12.f}, {MsModDecay, 0.4f}, {MsSustain, 0.f}, {MsDecay, 0.8f}, {MsVolume, 0.9850f}}},
  };
  // K-481 batch 2 (2026-12-12): each preset's level, fitted to -13 LUFS on its category phrase (true peak at
  // most -0.5 dBTP): replaces the preset's own value, or adds one.
  for (const auto& [name, level] : std::initializer_list<std::pair<const char*, float>>{
      {"Tine Keys", 0.4089f},
      {"Glass Bells", 0.2999f},
      {"Slow Pad", 0.6421f},
      {"Mono Bass", 0.5809f},
      {"Soft Pluck", 0.7862f}})
    for (auto& pr : p.presets)
      if (pr.name == name) {
        bool set = false;
        for (auto& kv : pr.values)
          if (kv.first == MsVolume) kv.second = level, set = true;
        if (!set) pr.values.push_back({MsVolume, level});
      }
  return p;
}

PluginInfo scratch() {
  PluginInfo p;
  p.type = "gl.scratch";
  p.name = "Scratch Sampler";
  p.category = "Samplers";
  p.kind = PluginKind::Generator;
  p.usesSample = true;  // first line of data is the sample path
  p.editorWidth = 900;
  p.params.resize(ScCount);
  p.params[ScVolume] = lin("Volume", "%", 0, 1, 0.8);
  p.params[ScStart] = lin("Start", "%", 0, 1, 0.0);
  p.params[ScEnd] = lin("End", "%", 0, 1, 0.5);
  p.params[ScLength] = lin("Length", "beats", 0.25, 16, 1);
  p.params[ScSync] = tog("Tempo sync", 1);
  p.params[ScKeyMode] = ch("Keys", {"Move per key", "Pitched"}, 0);
  p.params[ScRoot] = lin("Root note", "note", 0, 127, 60);
  p.params[ScPitchFollow] = lin("Pitch follow", "%", 0, 1, 1);
  p.params[ScSmoothing] = lin("Smoothing", "%", 0, 1, 0.3);
  p.params[ScAttack] = lg("Attack", "s", 0.001, 1, 0.003);
  p.params[ScRelease] = lg("Release", "s", 0.005, 5, 0.08);
  p.params[ScLoopMove] = tog("Loop move", 1);
  p.params[ScInterp] = ch("Interpolation", {"Linear", "Cubic"}, 1);
  p.params[ScSpeed] = lg("Speed", "", 0.25, 4, 1);
  p.params[ScMotion] = ch("Curve", {"Position", "Speed"}, 0);
  p.presets = {
      {"Baby Cuts", {}},
      {"Slow Chirps", {{ScLength, 2.f}, {ScSmoothing, 0.6f}, {ScRelease, 0.2f}}},
      {"Pitched Wobble", {{ScKeyMode, 1.f}, {ScLength, 0.5f}, {ScEnd, 0.2f}}},
      {"Tight Stabs", {{ScLength, 0.5f}, {ScSmoothing, 0.1f}, {ScLoopMove, 0.f}}},
      {"Platter Ride", {{ScMotion, 1.f}, {ScLength, 2.f}, {ScEnd, 1.f}, {ScSmoothing, 0.5f}}},

      // K-481 bank (2026-12-15): new presets (sample-shaping: unity gain against the source).
      {"Quarter Scrubs", {{ScLength, 0.25f}, {ScSmoothing, 0.2f}, {ScVolume, 0.5298f}}},
      {"Long Drag", {{ScLength, 4.f}, {ScSmoothing, 0.7f}, {ScEnd, 0.8f}, {ScRelease, 0.4f}, {ScVolume, 0.9207f}}},
      {"Free Time Scrub", {{ScSync, 0.f}, {ScSpeed, 0.6f}, {ScSmoothing, 0.5f}, {ScVolume, 0.7770f}}},
      {"Fast Flare", {{ScSpeed, 2.f}, {ScLength, 0.5f}, {ScSmoothing, 0.15f}, {ScVolume, 0.5305f}}},
      {"Pitched Keys", {{ScKeyMode, 1.f}, {ScLength, 1.f}, {ScEnd, 0.3f}, {ScRelease, 0.3f}, {ScVolume, 0.6464f}}},
      {"Half Pitch Follow", {{ScKeyMode, 1.f}, {ScPitchFollow, 0.5f}, {ScLength, 1.f}, {ScVolume, 0.6858f}}},
      {"Speed Curve Ride", {{ScMotion, 1.f}, {ScLength, 4.f}, {ScEnd, 1.f}, {ScSmoothing, 0.7f}, {ScVolume, 0.9767f}}},
      {"Short Window", {{ScStart, 0.1f}, {ScEnd, 0.2f}, {ScLength, 0.5f}, {ScVolume, 0.7316f}}},
      {"Late Section", {{ScStart, 0.5f}, {ScEnd, 0.9f}, {ScLength, 2.f}, {ScVolume, 1.0000f}}},
      {"Soft Edges", {{ScAttack, 0.05f}, {ScRelease, 0.6f}, {ScSmoothing, 0.8f}, {ScLength, 2.f}, {ScVolume, 0.7754f}}},
      {"Raw Linear", {{ScInterp, 0.f}, {ScSmoothing, 0.f}, {ScLength, 0.5f}, {ScVolume, 0.7487f}}},
  };
  return p;
}

}  // namespace

PluginInfo waveProgramInfo();  // dwave_info.cpp (J-33)

void appendInfos(std::vector<PluginInfo>& v) {
  v.push_back(multisampler());
  v.push_back(waveProgramInfo());
  v.push_back(scratch());
  v.push_back(patchPlayerInfo());
}

}  // namespace gl::packs::samplers
