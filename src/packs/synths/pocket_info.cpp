// Gridline — "synths" pack, J-33 group "pocket": catalogue entry and factory
// presets of Pocket Synth (gl.pocketsynth). Every control keeps the
// reference's 0..1 position (switches included: the runtime quantises them the
// way the reference does); the editor shows the physical values.
#include <string>
#include <vector>
#include "../Packs.h"
#include "pocket.h"

namespace gl::packs::synths {

namespace {

using namespace pocket;

ParamDesc pct(const std::string& n, double d) { return ParamDesc{n, "%", 0, 1, d, ParamKind::Continuous, ParamScale::Linear, {}}; }

// The reference's built-in defaults.
constexpr float kDefaults[PkCount] = {0.375f, 0.5f, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 1, 0.5f, 0, 0, 0.25f, 0.5f, 0, 1, 1,
                                      0.07f, 0, 0, 0, 0, 0.7f, 0.5f, 1, 0.5f, 0, 0.25f, 0.5f, 0.5f, 0, 0.1122f, 0.4f, 0.1f, 1,
                                      0.5f, 1.f};

}  // namespace

PluginInfo pocketSynthInfo() {
  static const char* names[PkCount] = {"Voice mode", "Transpose", "Slide", "Wheel target", "Wheel amount", "Oscillator kind",
                                       "Oscillator mod", "Noise", "Cutoff", "Peak", "Key tracking", "Velocity to cutoff",
                                       "Filter attack", "Filter decay", "Filter sustain", "Filter release", "Filter env amount",
                                       "LFO shape", "LFO target", "LFO rate", "LFO amount", "Amp attack", "Amp decay",
                                       "Amp sustain", "Amp release", "Drive on", "Drive", "Decimate", "Delay on", "Delay time",
                                       "Delay feedback", "Delay tone", "Delay mix", "Chorus on", "Chorus rate", "Chorus depth",
                                       "Chorus mix", "Phaser on", "Phaser rate", "Phaser width", "Phaser feedback",
                                       "Phaser mix", "Phaser center", "Level"};
  std::vector<ParamDesc> q;
  for (int i = 0; i < PkCount; ++i) q.push_back(pct(names[i], kDefaults[i]));
  q[PkLevel].max = 2;  // K-481: the output level, 0..200 % (100 %: as before)
  auto P = [](std::initializer_list<std::pair<int, float>> v) { return std::vector<std::pair<int, float>>(v); };
  std::vector<PluginInfo::Preset> presets = {
      {"Init", {{PkLevel, 0.7732f}}},  // K-481: the defaults first (levelled)
      {"Fat Bass", P({{PkLevel, 2.f}, {PkVoiceMode, 0.5f}, {PkOscKind, 1.f / 9}, {PkOscMod, 0.52f}, {PkCutoff, 0.35f}, {PkPeak, 0.35f},
                      {PkFltAmount, 0.75f}, {PkFltD, 0.45f}, {PkFltS, 0.2f}, {PkAmpR, 0.2f}})},
      {"Super Lead", P({{PkLevel, 0.6356f}, {PkVoiceMode, 1.f}, {PkOscKind, 5.f / 9}, {PkOscMod, 0.6f}, {PkSlide, 0.4f}, {PkCutoff, 0.7f},
                        {PkDelay, 1.f}, {PkDelayMix, 0.4f}, {PkChorus, 1.f}})},
      {"Bell Keys", P({{PkLevel, 1.45f}, {PkOscKind, 6.f / 9}, {PkOscMod, 0.3f}, {PkAmpD, 0.75f}, {PkAmpS, 0.f}, {PkAmpR, 0.5f}, {PkPhaser, 1.f},
                       {PkPhaserMix, 0.5f}})},
      {"Spread Pad", P({{PkLevel, 0.3695f}, {PkOscKind, 8.f / 9}, {PkOscMod, 0.5f}, {PkAmpA, 0.35f}, {PkAmpR, 0.6f}, {PkCutoff, 0.6f},
                        {PkLfoAmount, 0.65f}, {PkLfoRate, 0.55f}, {PkChorus, 1.f}})},
      // K-481 bank (2026-12-14): new presets by category (switch positions at (k + 0.3) / n, off the quantiser steps).
      {"Acid Pocket", P({{PkVoiceMode, 0.5f}, {PkOscKind, 0.0333f}, {PkCutoff, 0.6f}, {PkPeak, 0.25f}, {PkFltAmount, 0.8f}, {PkFltD, 0.4f}, {PkFltS, 0.4f}, {PkSlide, 0.5f}, {PkAmpR, 0.15f}, {PkDist, 0.f}, {PkDrive, 0.f}, {PkLevel, 2.f}})},
      {"Twin Square Sub", P({{PkVoiceMode, 0.5f}, {PkOscKind, 0.4778f}, {PkOscMod, 0.f}, {PkCutoff, 0.4f}, {PkFltAmount, 0.5f}, {PkAmpR, 0.15f}, {PkLevel, 1.1451f}})},
      {"Detune Bass", P({{PkVoiceMode, 0.5f}, {PkOscKind, 0.1444f}, {PkOscMod, 0.55f}, {PkCutoff, 0.38f}, {PkPeak, 0.25f}, {PkFltAmount, 0.7f}, {PkFltD, 0.5f}, {PkFltS, 0.3f}, {PkAmpR, 0.15f}, {PkLevel, 1.6597f}})},
      {"Drive Bass", P({{PkVoiceMode, 0.5f}, {PkOscKind, 0.3667f}, {PkCutoff, 0.42f}, {PkPeak, 0.3f}, {PkFltAmount, 0.7f}, {PkFltD, 0.45f}, {PkFltS, 0.2f}, {PkDist, 1.f}, {PkDrive, 0.4f}, {PkAmpR, 0.15f}, {PkLevel, 0.8470f}})},
      {"Pluck Low", P({{PkVoiceMode, 0.5f}, {PkOscKind, 0.2556f}, {PkOscMod, 0.4f}, {PkCutoff, 0.3f}, {PkPeak, 0.4f}, {PkFltAmount, 0.85f}, {PkFltD, 0.35f}, {PkFltS, 0.f}, {PkAmpD, 0.5f}, {PkAmpS, 0.3f}, {PkAmpR, 0.12f}, {PkLevel, 2.0000f}})},
      {"Hyper Lead", P({{PkVoiceMode, 1.f}, {PkOscKind, 0.5889f}, {PkOscMod, 0.7f}, {PkCutoff, 0.75f}, {PkSlide, 0.3f}, {PkDelay, 1.f}, {PkDelayMix, 0.3f}, {PkLevel, 0.7231f}})},
      {"Square Whistle", P({{PkVoiceMode, 1.f}, {PkOscKind, 0.4778f}, {PkOscMod, 0.5f}, {PkCutoff, 0.65f}, {PkLfoDest, 0.6f}, {PkLfoAmount, 0.56f}, {PkLfoRate, 0.7f}, {PkLevel, 0.5934f}})},
      {"Fifth Lead Pocket", P({{PkVoiceMode, 1.f}, {PkOscKind, 1.0333f}, {PkOscMod, 0.5f}, {PkCutoff, 0.6f}, {PkPeak, 0.3f}, {PkDelay, 1.f}, {PkDelayMix, 0.25f}, {PkLevel, 1.1656f}})},
      {"Edge Scream", P({{PkVoiceMode, 1.f}, {PkOscKind, 0.3667f}, {PkOscMod, 0.8f}, {PkCutoff, 0.7f}, {PkPeak, 0.35f}, {PkDist, 1.f}, {PkDrive, 0.35f}, {PkSlide, 0.3f}, {PkLevel, 0.5351f}})},
      {"Supersaw Pad", P({{PkOscKind, 0.5889f}, {PkOscMod, 0.6f}, {PkCutoff, 0.55f}, {PkAmpA, 0.45f}, {PkAmpR, 0.6f}, {PkChorus, 1.f}, {PkLevel, 0.5280f}})},
      {"Hollow Air", P({{PkOscKind, 0.8111f}, {PkOscMod, 0.5f}, {PkCutoff, 0.5f}, {PkAmpA, 0.5f}, {PkAmpR, 0.65f}, {PkPhaser, 1.f}, {PkPhaserMix, 0.4f}, {PkLevel, 2.0000f}})},
      {"Octave Wash", P({{PkOscKind, 0.9222f}, {PkOscMod, 0.5f}, {PkCutoff, 0.45f}, {PkPeak, 0.2f}, {PkAmpA, 0.5f}, {PkAmpR, 0.65f}, {PkLfoAmount, 0.7f}, {PkLfoRate, 0.4f}, {PkChorus, 1.f}, {PkLevel, 0.9189f}})},
      {"Murk Drift", P({{PkOscKind, 0.1444f}, {PkOscMod, 0.6f}, {PkCutoff, 0.35f}, {PkPeak, 0.3f}, {PkAmpA, 0.5f}, {PkAmpR, 0.7f}, {PkLfoAmount, 0.75f}, {PkLfoRate, 0.3f}, {PkDelay, 1.f}, {PkDelayMix, 0.3f}, {PkLevel, 1.6017f}})},
      {"Pocket Keys", P({{PkOscKind, 0.3667f}, {PkCutoff, 0.45f}, {PkFltAmount, 0.65f}, {PkFltD, 0.6f}, {PkFltS, 0.3f}, {PkAmpD, 0.7f}, {PkAmpS, 0.4f}, {PkAmpR, 0.3f}, {PkChorus, 1.f}, {PkLevel, 0.2903f}})},
      {"Phase Organ", P({{PkOscKind, 0.9222f}, {PkOscMod, 0.3f}, {PkCutoff, 0.7f}, {PkAmpR, 0.15f}, {PkPhaser, 1.f}, {PkPhaserMix, 0.5f}, {PkLevel, 0.3700f}})},
      {"Glass EP", P({{PkOscKind, 0.7000f}, {PkOscMod, 0.2f}, {PkCutoff, 0.6f}, {PkAmpD, 0.7f}, {PkAmpS, 0.15f}, {PkAmpR, 0.35f}, {PkChorus, 1.f}, {PkLevel, 0.4868f}})},
      {"Snap Pluck", P({{PkOscKind, 0.0333f}, {PkCutoff, 0.35f}, {PkPeak, 0.3f}, {PkFltAmount, 0.85f}, {PkFltD, 0.35f}, {PkFltS, 0.f}, {PkAmpD, 0.5f}, {PkAmpS, 0.f}, {PkAmpR, 0.3f}, {PkLevel, 2.0000f}})},
      {"Wide Pluck Pocket", P({{PkOscKind, 0.5889f}, {PkOscMod, 0.5f}, {PkCutoff, 0.35f}, {PkFltAmount, 0.8f}, {PkFltD, 0.4f}, {PkFltS, 0.f}, {PkAmpD, 0.55f}, {PkAmpS, 0.f}, {PkAmpR, 0.35f}, {PkDelay, 1.f}, {PkDelayMix, 0.25f}, {PkLevel, 0.8069f}})},
      {"Square Pluck Pocket", P({{PkOscKind, 0.4778f}, {PkOscMod, 0.3f}, {PkCutoff, 0.4f}, {PkFltAmount, 0.75f}, {PkFltD, 0.35f}, {PkFltS, 0.f}, {PkAmpD, 0.5f}, {PkAmpS, 0.f}, {PkAmpR, 0.3f}, {PkLevel, 0.5696f}})},
      {"Chime Pocket", P({{PkOscKind, 0.7000f}, {PkOscMod, 0.5f}, {PkCutoff, 0.8f}, {PkAmpD, 0.8f}, {PkAmpS, 0.f}, {PkAmpR, 0.6f}, {PkDelay, 1.f}, {PkDelayMix, 0.25f}, {PkLevel, 1.1743f}})},
      {"Toy Box", P({{PkOscKind, 0.7000f}, {PkOscMod, 0.8f}, {PkTranspose, 1.f}, {PkCutoff, 0.8f}, {PkAmpD, 0.65f}, {PkAmpS, 0.f}, {PkAmpR, 0.45f}, {PkLevel, 1.8798f}})},
      {"Pocket Brass", P({{PkOscKind, 0.1444f}, {PkOscMod, 0.55f}, {PkCutoff, 0.4f}, {PkFltAmount, 0.7f}, {PkFltA, 0.4f}, {PkFltD, 0.6f}, {PkFltS, 0.5f}, {PkAmpA, 0.2f}, {PkAmpR, 0.3f}, {PkLevel, 0.3979f}})},
      {"Pocket Strings", P({{PkOscKind, 0.5889f}, {PkOscMod, 0.45f}, {PkCutoff, 0.6f}, {PkAmpA, 0.35f}, {PkAmpR, 0.5f}, {PkChorus, 1.f}, {PkLevel, 0.3929f}})},
      {"Hiss Breath", P({{PkOscKind, 0.8111f}, {PkNoise, 0.8f}, {PkCutoff, 0.5f}, {PkPeak, 0.5f}, {PkAmpA, 0.55f}, {PkAmpR, 0.7f}, {PkLfoAmount, 0.85f}, {PkLfoRate, 0.2f}, {PkPhaser, 1.f}, {PkLevel, 1.0325f}})},
      {"Bit Seq", P({{PkOscKind, 0.2556f}, {PkOscMod, 0.3f}, {PkCutoff, 0.5f}, {PkPeak, 0.3f}, {PkFltAmount, 0.75f}, {PkFltD, 0.3f}, {PkFltS, 0.f}, {PkAmpD, 0.45f}, {PkAmpS, 0.1f}, {PkAmpR, 0.15f}, {PkDist, 1.f}, {PkDecimate, 0.4f}, {PkLevel, 1.6733f}})},
      {"Echo Seq", P({{PkOscKind, 0.0333f}, {PkCutoff, 0.5f}, {PkPeak, 0.3f}, {PkFltAmount, 0.8f}, {PkFltD, 0.3f}, {PkFltS, 0.f}, {PkAmpD, 0.45f}, {PkAmpS, 0.25f}, {PkAmpR, 0.2f}, {PkDelay, 1.f}, {PkDelayMix, 0.35f}, {PkDelayFeedback, 0.5f}, {PkLevel, 2.0000f}})},
      {"Wobble Drop", P({{PkVoiceMode, 0.5f}, {PkOscKind, 0.3667f}, {PkCutoff, 0.4f}, {PkPeak, 0.5f}, {PkLfoAmount, 1.f}, {PkLfoRate, 0.5f}, {PkDist, 1.f}, {PkDrive, 0.3f}, {PkLevel, 0.9087f}})},
  };
  PluginInfo p{"gl.pocketsynth", "Pocket Synth", "Synth", PluginKind::Generator, std::move(q), false, std::move(presets)};
  p.editorWidth = 1080;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  return p;
}

}  // namespace gl::packs::synths
