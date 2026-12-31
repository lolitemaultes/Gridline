// Gridline - Scribe polyphonic analysis ("Chords and parts", k470-scribe-engine/PLAN.md 3.3): chords, doubled parts and
// simple instrument parts (keys, plucked strings, pads, a few sung parts) read as separate notes that may overlap.
//
// Steps (offline, worker threads; the frames run on the Scribe pool, the result is the same for any thread count):
//   1. The mono mix, low-passed and decimated to about 24 kHz; a 2048-point Hann STFT every 256 samples (about
//      11 ms), zero-padded to 4096 points.
//   2. Whitening: band gains on third-octave triangular bands (60 Hz..10 kHz) flatten the spectral envelope part way
//      (each band's level to the power 0.6), so a quiet high part still counts beside a loud bass.
//   3. Salience on a 10-cent grid from E1 to C7: the weighted sum of the largest magnitude near each of the first 12
//      partials (f_h = h f sqrt(1 + B h^2): plain harmonics, or stretched like a piano string, whichever reads more),
//      partial weights (f + 27) / (h f + 320).
//   4. Pick and subtract, per frame: the most salient pitch is taken, its partials (smoothed across neighbouring
//      partials, so a partial it shares with another note keeps the other note's share) are taken out of the
//      spectrum, and the next is looked for, up to 8 notes, while each is clear of the noise and of the first.
//   5. Notes: per semitone, an on/off track through the frames (Viterbi with a switching cost), its edges carried
//      through frames where the pitch was still there weakly, a new note where the semitone's own partial level dips
//      6 dB and rises again (a re-strike, a chord change), pieces under 50 ms dropped; a weaker note on a partial of a
//      louder one sounding with it (octave, twelfth, ...) is dropped as that note's leftover. Per note: the median of its frames'
//      pitch, level, confidence (how clearly it stood out), its voice (notes overlapping by half the shorter or more
//      are a group, numbered by pitch from 0), and `doubled` for a part doubled an octave below in parallel (one note
//      to edit; the lower is dropped). K-470 K6: also when the lower part did not read as a note itself, only its third
//      partial did (a fifth above the melody, starting and ending with it: dropped), or nothing did: the sound shows
//      the lower part (its fundamental, and its fifth or seventh partial, which belong to neither note and no other
//      note sounding there explains, stand out of the spectrum around them). Measured: 77 % of an octave-doubled
//      melody's notes marked, 3.2 % of chord and solo notes (test seeds). A unison double is not told apart yet.
// Deterministic for a given binary and input. Never call it from the audio thread (it allocates).
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include "MelodicAnalysis.h"

namespace gl::pitch {

// The polyphonic analyser's own version (the analysis file carries it as its analyser version, with mode 1).
inline constexpr uint32_t kPolyAnalyserVersion = 1;

struct PolySettings {
  double loMidi = 28;        // E1
  double hiMidi = 96;        // C7
  int maxVoices = 8;
  double sensitivity = 0.5;  // 0..1: higher keeps quieter notes
  double a4 = 440;
};

// Fills `out` (mode 1: notes may overlap and carry voice / doubled; f0 and centre stay 0, marks empty; level per
// frame as in the melodic analysis, on its 2.5 ms grid). False when cancelled or the input is unusable.
bool analysePolyphonic(const float* mono, int64_t n, double sampleRate, const PolySettings& s, MelodicAnalysis& out,
                       const std::function<void(float)>& progress = {}, const std::atomic<bool>* cancel = nullptr);

// K-470 K6, the chords hint (PLAN.md 3.3: "This sounds like chords"): of a polyphonic analysis of the sound, the share
// of 10 ms frames with a note sounding in which two strong pitches sound together. Only notes of 150 ms or more count
// (short ghosts do not); a frame counts when a note sounds within two octaves above the lowest one at an interval that
// is not a unison, octave, twelfth or double octave (within half a semitone), because a solo voice's own partials read
// at those intervals, and its formant region reads as notes far above it. Measured on generated material (dev seeds):
// every solo line (low, high, fast, breathy, vibrato) at most 0.07, keys, plucked chords, pads and three sung parts at
// least 0.80; a melody doubled an octave below reads 0.35 to 0.70 (also a case for chords and parts).
inline constexpr double kChordHintShare = 0.20;  // above it the hint shows (PLAN.md 3.3)
double chordShare(const MelodicAnalysis& poly);

}  // namespace gl::pitch
