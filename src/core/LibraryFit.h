// Gridline — K-478 L3: "Fits this song". How well a library sound fits the song where the playhead is:
// its notes against the song's key (the same fitsKey test K-477's harmony uses), against the chord
// there, and a loop's tempo against the song's tempo. Pure: no I/O, no UI, no audio; the browser scores
// its index entries with it from what the index already knows (core/BrowserIndex.h: fitSound).
#pragma once
#include <cstdint>
#include <string>
#include "Types.h"

namespace gl {
struct Song;
}

namespace gl::fit {

inline constexpr float kKeep = 0.7f;           // `fits:song` keeps sounds that score at least this
inline constexpr int kMaxTranspose = 6;        // a sound may be moved −6..+6 semitones to fit the key
inline constexpr float kPerSemitone = 0.04f;   // what each semitone of that move costs
inline constexpr float kOutOfKey = 0.5f;       // no move within ±6 fits: this, plus kPerClash per clashing note
inline constexpr float kPerClash = 0.1f;
inline constexpr float kChordWeight = 0.2f;    // the cost of covering none of the chord's notes
inline constexpr double kTempoFree = 0.04;     // a loop within ±4 % of the song's tempo costs nothing
inline constexpr double kTempoSlowEnd = 0.75;  // and costs everything at ×0.75 or ×4/3 (half and double free)
inline constexpr double kTempoFastEnd = 4.0 / 3.0;
inline constexpr float kHeardKey = 0.9f;       // a key only heard in the audio (not said by the name)
inline constexpr float kHeardTempo = 0.95f;    // a tempo only heard in the audio

// The song where the playhead is. 0 / empty: the song says nothing about it (that test passes).
struct SongContext {
  uint16_t keyMask = 0;    // the key's pitch classes
  uint16_t chordMask = 0;  // the chord's pitch classes
  double bpm = 0;
  bool any() const { return keyMask != 0 || chordMask != 0 || bpm > 0; }
  bool operator==(const SongContext& o) const { return keyMask == o.keyMask && chordMask == o.chordMask && bpm == o.bpm; }
};
// From the song's key track / key markers, its chords (K-477's harmony timeline) and its tempo map.
SongContext contextAt(const Song& s, Tick t);

// What the score reads from a library sound.
struct Sound {
  uint16_t pcMask = 0;  // the pitch classes it uses; 0: no key (drums, fx, unknown)
  bool loop = false;    // a loop: its tempo counts
  double bpm = 0;
  bool keyHeard = false, bpmHeard = false;  // only heard in the audio, not said by the name
};

struct Result {
  float score = 1;     // 0..1
  int transpose = 0;   // semitones that make it fit the key (−6..+6)
  bool inKey = true;   // fits the key as is or after `transpose`
  double tempoRatio = 1;  // the stretch that plays it at the song's tempo, after half / double time (1 = none)
  std::string why;     // "Fits as is · 124 BPM", "Fits after −3 st", …
};
// `withWhy` false leaves `why` empty (scoring a whole library: no strings).
Result fit(const Sound& s, const SongContext& ctx, bool withWhy = true);

// The parts, exposed for tests.
uint16_t transposeMask(uint16_t mask, int semis);  // pitch classes moved by `semis` (any sign)
int clashes(uint16_t keyMask, uint16_t pcMask);    // notes outside the key
// The smallest move (−6..+6; down first on a tie) that makes `pcMask` fit `keyMask`; false if none.
bool transposeToFit(uint16_t keyMask, uint16_t pcMask, int& semis);
// 0 within ±4 %, 1 at ×0.75 / ×4/3, half and double time free; `ratio` gets the stretch used.
float tempoCost(double soundBpm, double songBpm, double* ratio = nullptr);

}  // namespace gl::fit
