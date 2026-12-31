// Gridline - K-499 (#93 item 6): the control bar's chord readout. The chord a person plays (the notes held
// on a keyboard, the typing keyboard or the on-screen keys), else the song's chord lane at the play
// position, else, while the song or a pattern plays, the chord the notes sounding there make; "-" when
// none. Pure data, no ImGui; tested alone (tests/test_k499_bar_parts.cpp).
#pragma once
#include <string>
#include <vector>
#include "Song.h"

namespace gl::barchord {

// The pitches of the pattern clips sounding at song tick `t` (each looping pass; muted clips and notes
// left out), lowest first, each once.
std::vector<int> songPitchesAt(const Song& s, Tick t);
// The pitches of a pattern sounding at its own tick `t` (wrapped into its length), lowest first.
std::vector<int> patternPitchesAt(const Song& s, ObjectId pattern, Tick t);
// The chord some pitches make ("Am7", "C/E"); "" when they make none (fewer than two pitch classes, or no
// chord the vocabulary knows).
std::string nameOf(const std::vector<int>& pitches);

struct Input {
  std::vector<int> held;      // the notes a person holds now
  Tick at = 0;                // the play position (song ticks, or the pattern's own in pattern mode)
  bool playing = false;       // the transport plays
  bool songTime = true;       // the song plays (else the pattern `pattern`)
  ObjectId pattern = kNoId;
};
// What the readout shows: the held chord, else the chord lane's (in song time), else the sounding notes'
// chord while playing; "-" when none.
std::string readout(const Song& s, const Input& in);

}  // namespace gl::barchord
