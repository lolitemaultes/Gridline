// Gridline — K-479 P4: the tempo of a phrase played while the transport stood still (no click to play to), guessed
// from when its notes started. Pure.
//
// Onsets: note starts within 30 ms are one (a chord), weighted by their summed velocity. Each tempo from 60 to 200
// BPM (0.25 steps) is tried at 32 phases: how well the onsets sit on its beats or their halves, thirds or quarters
// (a Gaussian of the distance, sigma 25 ms; beats count most), times how strong and even its beats are (their mean
// less their spread: a reading whose beats fall on weak notes, or on nothing, scores less; accents tell 72 from 144).
// The best reading is
// folded into 80-160 BPM unless the other octave scores more than 15 % better; the song's own tempo is kept when it
// scores within 5 % of the best. Confidence: the best score over the best that is no octave of it. No guess with
// fewer than 8 onsets, under 3 seconds, or a confidence under kMinConfidence (rubato).
#pragma once
#include <vector>
#include "PlayedLog.h"

namespace gl::played {

struct Onset {
  double t = 0;  // seconds
  double w = 1;  // weight (summed velocity)
};
// The phrase's onsets, oldest first (notes within 30 ms grouped).
std::vector<Onset> onsetsOf(const std::vector<PlayedNote>& notes);

struct TempoGuess {
  bool ok = false;           // a tempo was found
  double bpm = 0;
  double beat = 0;           // the time of a beat (seconds; the phase)
  double downbeat = 0;       // bar 1, beat 1: the first onset on a beat
  double confidence = 0;     // best / best non-octave rival (>= 1)
  double score = 0;          // the best reading's score (0..1)
  bool songTempo = false;    // the song's tempo fitted as well (within 5 %): kept
  int onsets = 0;
};
inline constexpr double kMinConfidence = 1.04;
TempoGuess guessTempo(const std::vector<Onset>& onsets, double songBpm = 0);

}  // namespace gl::played
