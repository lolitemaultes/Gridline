// Gridline — K-102: reading chords from notes (MIDI clips, a pattern's notes) and from audio, for the
// song's chord lane (core/Harmony.h).
//
// Both readers end in the same matcher: a 12-bin pitch-class profile (how much of each pitch class
// sounds in a window) and the lowest pitch class (the bass) are scored against every root and every
// chord shape of a fixed vocabulary (triads, sixths, sevenths, ninths, suspensions): chord tones that
// sound score, chord tones that are missing and sounding tones outside the chord cost, a bass on the
// root helps, a bass on another chord tone makes a slash chord. Original rules and weights.
//
// Notes: per window (one beat, or the length asked for) the notes sounding in it, weighted by how long
// they sound in the window and by velocity. Equal neighbours merge; windows shorter than `minLength`
// join a neighbour.
// Audio: a chroma reader (short-time Fourier transform, every bin folded onto its pitch class with
// the recording's own tuning taken off, a separate low band for the bass), averaged over the same
// windows on the song's time line. Readings from audio are marked as guesses.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <vector>
#include "ChordSymbol.h"
#include "Types.h"

namespace gl::harmony {

struct ReadNote {
  Tick start = 0, length = 0;
  int pitch = 60;
  int velocity = 100;
};

struct ChordReading {
  Tick start = 0, length = 0;
  ChordSpell spell;
  std::vector<ChordSpell> alternatives;  // the next best readings (at most three)
  float score = 0;                       // the match (higher is better; about 0..2 for a clear chord)
  bool guess = false;                    // read from audio (or a thin profile): check it
};

struct ReadOptions {
  Tick window = 0;       // ticks per window (0: one beat of `ppq`)
  int ppq = 96;
  Tick minLength = 0;    // readings shorter than this join a neighbour (0: one beat)
  int keyRoot = -1;      // the song's key (-1: none): spells sharps or flats, breaks ties toward the key
  int keyScale = 1;
  bool slashBass = true; // a bass on another chord tone makes a slash chord
};

using Profile = std::array<double, 12>;

// The best chord for a profile (weights per pitch class, any scale) with the bass pitch class (-1 =
// none); false when the profile is empty. `alts` receives the next readings (best first).
bool matchProfile(const Profile& p, int bassPc, const ReadOptions& o, ChordSpell& out, float* score = nullptr,
                  std::vector<ChordSpell>* alts = nullptr);

// Chords of notes in [from, to): one reading per window, equal neighbours merged, windows with no
// notes left out (the chord before them does not run on).
std::vector<ChordReading> readNotes(const std::vector<ReadNote>& notes, Tick from, Tick to, const ReadOptions& o);

// ---- audio ----
struct Chroma {
  double sampleRate = 0;
  int hop = 0;                              // samples between frames; frame i is centred at i * hop
  double tuning = 0;                        // the recording's offset from A440 tuning, semitones (-0.5..0.5)
  std::vector<std::array<float, 12>> frames;  // per frame: the pitch-class energy (all registers)
  std::vector<std::array<float, 12>> bass;    // per frame: the pitch-class energy of the low band (below about 260 Hz)
};

// The chroma of a mono signal (n samples). `cancel` may be null.
Chroma chromaOf(const float* mono, int64_t n, double sampleRate, const std::function<void(float)>& progress = {});

// Chords of audio: `tickOfSample` maps a sample of the signal to a song tick (the clip's place and the
// tempo map); windows as for notes over [from, to).
std::vector<ChordReading> readChroma(const Chroma& c, const std::function<double(double sample)>& tickOfSample, Tick from, Tick to,
                                     const ReadOptions& o);

}  // namespace gl::harmony
