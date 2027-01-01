// Gridline - K-481 preset check: every factory preset of a plugin rendered offline and measured.
//
// Each preset (PluginInfo::presets, applied as the app loads it: presetState) is rendered at 48 kHz for 3.5 s:
// instruments play a phrase (a low and a middle note, a three-note chord, a high note; sample-based ones given a
// reference sample when the preset brings none), effects process a source of synthesized drums, bass and pad at
// -18 LUFS. Then it is measured:
//   - finite output, sample peak and true peak (4x oversampled), DC offset;
//   - integrated loudness (ITU-R BS.1770: K-weighting, 400 ms blocks, absolute and relative gates), and for effects
//     the input's, so the change in level is known;
//   - how long the render took against the audio's length.
// The rules (K-481 decisions, user 2026-12-11):
//   every preset:  finite, not silent (peak at or above -60 dBFS), true peak at or under 0 dBTP, DC under 0.5 %;
//   a categorised preset (PluginInfo::Preset::category set) also: an instrument at -16 to -10 LUFS, an effect
//   within 2 LU of its input (a "Creative" or "Bus & Master" one up to 4 LU louder);
//   a drum instrument (plugin category "Drums", user rule (a) 2026-12-12), every preset, in place of the level
//   window: true peak -3 to -0.5 dBTP on a two-bar eighth-note pattern of its own pieces (5 s render); its
//   loudness is reported, not ruled;
//   a sample-shaping instrument (Sampler, Platter, Seltmann, Patch Player: its presets shape the sample or
//   SoundFont the user loads; coordinator/user 2026-12-12; batch 4 adds Scratch Sampler, Kerf, Turntable (old),
//   Grain Scanner, Granular, Scribe and Spline Scratch), a categorised preset, in place of the level window:
//   its gain against the source, one note at C4 (full velocity) held over the reference sample's 2 s, its
//   loudness minus the sample's own (in_lufs; delta_lu is the gain), within -6..+3 dB, true peak at most -0.5 dBTP.
// Render speed depends on the machine: reported, not a rule. A preset that is silent on purpose (expectedSilence)
// passes the silence rule; a plugin that needs content the check cannot give (needsContent) is reported as skipped.
// `gridline preset-check` runs it over the Gridline Suite plugins; the k481_presets_check test is its gate.
#pragma once
#include <functional>
#include <string>
#include <vector>
#include "../core/PluginInfo.h"

namespace gl::presetcheck {

struct Result {
  std::string type, plugin, preset, category, kind;  // kind: "instrument" / "effect"
  int index = 0;
  bool finite = true;
  double peakDb = -300, truePeakDb = -300, dcPct = 0;
  double lufs = -300, inLufs = -300, deltaLu = 0;  // effects: output - input; sample-shaping: output - sample
  double renderX = 0;                               // render time / audio length
  std::vector<std::string> fails;                   // the rules it breaks (empty: passes)
  std::string skipped;                              // why it could not be checked here (content it needs), else empty
};

// Why a preset that is silent is fine (nullptr: it is not): a preset whose purpose is silence (Mute's "Muted").
const char* expectedSilence(const std::string& type, const std::string& preset);
// What a plugin needs that the check cannot give it (nullptr: nothing): a SoundFont, a sound set.
const char* needsContent(const std::string& type);

// Loudness measures (exposed for the test).
double integratedLufs(const std::vector<float>& L, const std::vector<float>& R, double sampleRate);
double truePeakDb(const std::vector<float>& x);

// Every factory preset of one plugin (instruments and effects; other kinds give no results).
// `onRender` (optional) receives each preset's render (48 kHz stereo) with its result: listening pages.
std::vector<Result> checkPlugin(const PluginInfo& info,
                                const std::function<void(const Result&, const std::vector<float>&, const std::vector<float>&)>& onRender = {});
// K-481: the value of parameter `param` that brings each preset as near -13 LUFS (instruments) as its true peak
// allows (at most -0.5 dBTP), by bisection on that parameter (its output level), other values as the preset has
// them. One line per preset: the preset's value, the fitted one, and the loudness and true peak there. A drum
// instrument is fitted to its true peak alone: the largest value at or under -1 dBTP on its pattern; a
// sample-shaping one to unity gain against the reference sample (true peak at most -0.5 dBTP).
struct Fit {
  std::string preset;
  double from = 0, to = 0, lufs = -300, truePeakDb = -300;
  bool inWindow = false;  // -16..-10 LUFS and true peak <= 0 dBTP at the fitted value (drums: -3..-0.5 dBTP)
};
std::vector<Fit> fitLevel(const PluginInfo& info, int param, double targetLufs = -13.0, double maxTruePeakDb = -0.5);

// One TSV line per result, with a header.
std::string toTsv(const std::vector<Result>& r);

}  // namespace gl::presetcheck
