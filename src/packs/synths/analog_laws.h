// Gridline — "synths" pack: Analog Synth (gl.analog) laws shared by the runtime (analog_dsp.cpp) and the
// editor's displays (analog_ui.cpp), so what the editor draws is what the sound does (K-535).
#pragma once
#include <algorithm>
#include <cmath>

namespace gl::packs::synths::analog {

// The filter envelope's reach at full amount, in octaves above (or below) the cutoff.
inline constexpr double kFltEnvOctaves = 7.0;
// Unison detune at full amount: the outermost voices sit this many semitones either side of the note.
inline constexpr double kUniDetuneSemis = 0.6;

// The cutoff the filter envelope reaches at its peak (amount -1..1), as the editor's graph draws it.
inline double envPeakCutoffHz(double cutoffHz, double envAmount) {
  return std::clamp(cutoffHz * std::pow(2.0, envAmount * kFltEnvOctaves), 20.0, 20000.0);
}
// The outermost unison voices' offset in cents (detune 0..1).
inline double unisonSpreadCents(double detune) { return std::clamp(detune, 0.0, 1.0) * kUniDetuneSemis * 100.0; }

// A mod kind's display in the oscillator previews (the sound's Sync is a hard reset at the other
// oscillator's cycle: its depth plays no part).
inline double syncPreviewRatio(double syncRatio, double /*modAmt*/) { return std::clamp(syncRatio, 1.0, 4.0); }

// The amp envelope card's curve readout: dsp::Adsr rises in a straight line (decay and release fall
// exponentially, as the envelope's picture draws them).
inline constexpr const char* kAmpCurve = "Lin attack";

}  // namespace gl::packs::synths::analog
