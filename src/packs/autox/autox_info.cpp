// Gridline - "autox" pack: the catalogue entry of Autox (gl.autox) and its factory presets.
#include <string>
#include <utility>
#include <vector>
#include "../Packs.h"
#include "autox.h"

namespace gl::packs::autox {

namespace {

using V = std::vector<std::pair<int, float>>;

ParamDesc lin(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc lg(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Log, {}};
}
ParamDesc tog(const std::string& n, double d) { return ParamDesc{n, "", 0, 1, d, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(const std::string& n, std::vector<std::string> c, double d) {
  const double mx = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, mx, d, ParamKind::Choice, ParamScale::Linear, std::move(c)};
}

}  // namespace

void appendInfos(std::vector<PluginInfo>& v) {
  PluginInfo p{kType, "Autox", "Pitch", PluginKind::Effect, {}, false, {}};
  p.midiInput = true;  // held MIDI notes as target notes
  p.params.resize(AxCount);
  p.params[AxKey] = ch("Key", {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"}, 0);
  p.params[AxScale] = ch("Scale", {"Chromatic", "Major", "Minor", "Harmonic minor", "Melodic minor", "Dorian", "Mixolydian", "Pentatonic major",
                                    "Pentatonic minor", "Blues", "Lydian", "Phrygian", "Locrian", "Whole tone", "Diminished", "Hungarian minor",
                                    "Double harmonic", "In (Japanese)"},
                         0);
  static const char* const names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  for (int k = 0; k < 12; ++k)
    p.params[static_cast<size_t>(AxNote0 + k)] = ch(std::string("Note ") + names[k], {"Scale", "Pass through", "Off", "Tune"}, NsScale);
  p.params[AxVoice] = ch("Voice", {"Soprano", "Alto / tenor", "Low male", "Bass", "Instrument"}, VcAltoTenor);
  p.params[AxEngine] = ch("Engine", {"Live", "Studio", "Live HQ"}, EnLive);
  p.params[AxSpeed] = lg("Retune speed", "ms", 1, 400, 25);
  p.params[AxHumanize] = lin("Humanize", "%", 0, 1, 0);
  p.params[AxFlex] = lin("Flex", "ct", 0, 100, 0);
  p.params[AxNatVib] = lin("Natural vibrato", "%", -1, 1, 0);
  p.params[AxVibDepth] = lin("Add vibrato", "ct", 0, 100, 0);
  p.params[AxVibRate] = lin("Vibrato rate", "Hz", 2, 9, 5.5);
  p.params[AxVibDelay] = lin("Vibrato delay", "ms", 0, 1000, 250);
  p.params[AxThroat] = lin("Throat", "st", -12, 12, 0);
  p.params[AxTranspose] = lin("Transpose", "st", -12, 12, 0);
  p.params[AxFine] = lin("Fine", "ct", -100, 100, 0);
  p.params[AxKeepFormants] = tog("Keep formants", 1);
  p.params[AxTracking] = lin("Tracking", "%", 0, 1, 0.5);
  p.params[AxReference] = lin("Reference A4", "Hz", 415, 466, 440);
  p.params[AxMidiTargets] = tog("MIDI targets", 0);
  p.params[AxMidiOctave] = tog("Keep MIDI octave", 0);
  p.params[AxMidiPort] = lin("MIDI port", "", -1, 255, -1);
  p.params[AxHold] = tog("Hold note", 0);
  p.params[AxMix] = lin("Mix", "%", 0, 1, 1);
  p.params[AxOutput] = lin("Output", "dB", -24, 12, 0);
  // K-400b (appended; defaults sound as before)
  p.params[AxOn] = tog("On", 1);
  p.params[AxListen] = ch("Listen", {"Tuned voice", "Correction only"}, LsTuned);
  p.params[AxFlexShape] = ch("Flex shape", {"Dead zone", "Smooth"}, FsDeadZone);
  for (int k = 0; k < 12; ++k) p.params[static_cast<size_t>(AxDetune0 + k)] = lin(std::string("Detune ") + names[k], "ct", -50, 50, 0);
  p.params[AxVibShape] = ch("Vibrato shape", {"Sine", "Triangle", "Soft square"}, VsSine);
  p.params[AxVibOnset] = lin("Vibrato onset", "ms", 0, 1000, 150);
  p.params[AxVibVariation] = lin("Vibrato variation", "%", 0, 1, 0);
  p.params[AxVibLevel] = lin("Vibrato level", "%", 0, 1, 0);
  p.params[AxVibFormant] = lin("Vibrato formant", "%", 0, 1, 0);
  p.params[AxHarmMode] = ch("Harmony", {"Off", "Scale harmony", "MIDI chord", "Double"}, HmOff);
  static const std::vector<std::string> iv = {"3rd up", "4th up", "5th up", "6th up", "Octave up", "3rd down", "4th down", "5th down", "6th down",
                                              "Octave down"};
  p.params[AxHarm1] = ch("Harmony 1", iv, HiThirdUp);
  std::vector<std::string> iv2 = iv;
  iv2.push_back("None");
  p.params[AxHarm2] = ch("Harmony 2", iv2, HiNone);
  p.params[AxHarmLevel] = lin("Harmony level", "dB", -24, 6, -6);
  p.params[AxHarmSpread] = lin("Harmony spread", "%", 0, 1, 0.5);
  p.params[AxHarmHumanize] = lin("Harmony humanize", "%", 0, 1, 0.3);
  // 0.7.9 (appended): the editor's view, saved with the instance; older states open in Graph. The editor sets it
  // from its header switch only (no automation menu there); the sound never reads it.
  p.params[AxView] = ch("View", {"Graph", "Needle"}, AvGraph);
  p.params[AxKeyFrom] = ch("Key from", {"Own", "Song key", "Song chords"}, KfOwn);  // K-477 H5
  p.keyFromParam = AxKeyFrom;  // a new instance in a song with a key: Song key
  p.params[AxView].viewState = true;  // K-535 A10: presets keep it; generic lists leave it out
  // K-400b: ten presets (the set grew from six at the user's request; the old six are folded in:
  // Gentle live and Octave below keep their names and values).
  p.presets = {
      {"Clean polish", V{{AxSpeed, 30.f}, {AxHumanize, 0.5f}, {AxFlex, 12.f}, {AxFlexShape, static_cast<float>(FsSmooth)}}},
      {"Hard step", V{{AxSpeed, 1.f}, {AxNatVib, -1.f}}},
      {"Pop tight", V{{AxSpeed, 8.f}, {AxHumanize, 0.2f}}},
      {"Gentle live", V{{AxSpeed, 90.f}, {AxHumanize, 0.6f}, {AxFlex, 15.f}}},
      {"Machine voice", V{{AxEngine, static_cast<float>(EnStudio)}, {AxSpeed, 1.f}, {AxNatVib, -1.f}, {AxThroat, -1.5f}}},
      {"Third above", V{{AxEngine, static_cast<float>(EnStudio)}, {AxSpeed, 20.f}, {AxHarmMode, static_cast<float>(HmScale)},
                        {AxHarm1, static_cast<float>(HiThirdUp)}, {AxHarmLevel, -6.f}, {AxHarmSpread, 0.4f}, {AxOutput, -2.5f}}},
      {"Wide double", V{{AxEngine, static_cast<float>(EnStudio)}, {AxSpeed, 25.f}, {AxHumanize, 0.3f}, {AxHarmMode, static_cast<float>(HmDouble)},
                        {AxHarm2, static_cast<float>(HiThirdUp)}, {AxHarmLevel, -7.f}, {AxHarmSpread, 0.85f}, {AxHarmHumanize, 0.5f}}},
      {"Octave below", V{{AxEngine, static_cast<float>(EnStudio)}, {AxTranspose, -12.f}, {AxSpeed, 30.f}, {AxMix, 0.5f}}},
      {"Throaty low", V{{AxEngine, static_cast<float>(EnStudio)}, {AxSpeed, 25.f}, {AxHumanize, 0.3f}, {AxThroat, -3.f}}},
      {"Instrument lead", V{{AxVoice, static_cast<float>(VcInstrument)}, {AxSpeed, 5.f}, {AxNatVib, 0.3f}}},
      // K-481 batch 17 (2026-12-16): six more by task (target 16).
      {"Slow natural", V{{AxSpeed, 150.f}, {AxHumanize, 0.7f}}},
      {"Minor key", V{{AxScale, 2.f}, {AxKey, 9.f}, {AxSpeed, 20.f}}},
      {"Fifth above", V{{AxEngine, static_cast<float>(EnStudio)}, {AxSpeed, 20.f}, {AxHarmMode, static_cast<float>(HmScale)}, {AxHarm1, static_cast<float>(HiFifthUp)}, {AxHarmLevel, -6.f}, {AxHarmSpread, 0.4f}, {AxOutput, -2.5f}}},
      {"Vibrato lead", V{{AxSpeed, 15.f}, {AxVibDepth, 40.f}, {AxVibRate, 5.5f}}},
      {"Octave up double", V{{AxEngine, static_cast<float>(EnStudio)}, {AxSpeed, 25.f}, {AxHarmMode, static_cast<float>(HmDouble)}, {AxHarm2, static_cast<float>(HiOctaveUp)}, {AxHarmLevel, -8.f}, {AxHarmSpread, 0.6f}}},
      {"Low male tune", V{{AxVoice, static_cast<float>(VcLowMale)}, {AxSpeed, 20.f}}},
  };

  p.ownTitleBand = true;  // K-400b: the editor draws the title band (wordmark and tagline)
  p.editorWidth = 1000;
  p.editorFullSize = true;  // opens at 100 % (its type sizes are set for it), smaller only on a small screen
  v.push_back(std::move(p));
}

}  // namespace gl::packs::autox
