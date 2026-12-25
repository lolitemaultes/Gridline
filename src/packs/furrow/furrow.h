// Gridline - K-541 Furrow (gl.furrow): moving notches. Parameter indices, shared by the pack's files.
//
// The order, the ranges and the curves are part of every saved song and automation clip: nothing here is
// reordered, removed or rescaled; new parameters go at the end.
#pragma once

namespace gl::packs::furrow {

enum Param {
  // Motion
  FwMode = 0,   // 0 Glide, 1 Shift
  FwRate,       // Hz, cycles (one notch's distance) per second; < 0 down
  FwClock,      // 0 Hz, 1 Note
  FwNote,       // lfo::kRateNames
  FwFeel,       // 0 straight, 1 dotted, 2 triplet (as SongLfo::rateKind)
  FwDirection,  // Note clock: 0 down, 1 up
  FwRestart,    // RestartKind
  FwPhase,      // degrees
  FwStereo,     // 0..1: the right side runs up to half a cycle ahead
  // Notches
  FwCount,
  FwFocus,      // Hz
  FwPinch,      // -1..1
  FwSharp,      // Q
  FwSpacing,    // 0 log .. 1 linear
  FwSkew,       // Hz
  // Comb
  FwOffset,     // ms; > 0 the notch path later, < 0 the dry path later
  FwLayers,     // 0..3 = 1..4 layers
  FwSpread,
  // Feedback
  FwFbOn,
  FwFbAmount,
  FwFbTime,     // ms
  FwFbDamp,
  FwFbPolarity, // 0 normal, 1 inverted
  FwFbClip,
  FwFbCeiling,  // dB
  FwFbDc,
  // Kept bands
  FwLowOn,
  FwLowFreq,
  FwHighOn,
  FwHighFreq,
  FwScope,      // 0 the kept bands skip the notches, 1 the effects too
  FwSlope,      // 0: 12 dB/oct, 1: 24 dB/oct
  // Output
  FwWet,        // dB
  FwMix,
  FwAuto,
  FwOut,        // dB
  // Effects
  FwOrder,      // 0..23, the permutations of Filter, Drive, Span, EQ in lexicographic order
  FwFiOn,
  FwFiType,
  FwFiCutoff,
  FwFiReso,
  FwFiDrive,
  FwFiTrack,
  FwFiSpread,   // semitones between left and right
  FwFiMix,
  FwDrOn,
  FwDrType,
  FwDrDrive,
  FwDrTone,
  FwDrBias,
  FwDrHq,
  FwDrOut,
  FwDrMix,
  FwSpOn,
  FwSpLowX,
  FwSpHighX,
  FwSpDepth,
  FwSpLift,
  FwSpTame,
  FwSpSpeed,
  FwSpOut,
  FwSpMix,
  FwEqOn,
  FwEqLoFreq,
  FwEqLoGain,
  FwEqBellFreq,
  FwEqBellGain,
  FwEqBellQ,
  FwEqHiFreq,
  FwEqHiGain,
  FwEqOut,
  // Trigger
  FwTrSource,   // 0 the effect's own input, 1 its sidechain input, 2 MIDI
  FwTrSens,
  FwTrAttack,
  FwTrRelease,
  FwTrHold,
  FwTrFollow,   // the focus follows the notes
  // LFOs: kLfos blocks of FwLfoStride
  FwLfo0,
};
enum LfoField { LfOn = 0, LfClock, LfRate, LfNote, LfFeel, LfPhase, LfOffset, LfSmooth, LfRestart, LfPlay, FwLfoStride };
inline constexpr int kLfos = 4;
inline constexpr int FwParamCount = FwLfo0 + kLfos * FwLfoStride;
constexpr int lfoParam(int lfo, LfoField f) { return FwLfo0 + lfo * FwLfoStride + f; }

enum RestartKind { RestartFree = 0, RestartSong, RestartHits, RestartNotes };

}  // namespace gl::packs::furrow
