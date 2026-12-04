// Gridline - Scribe melodic analysis (K-84 phase 1): one line of pitched audio (a voice, a solo
// instrument) turned into a frame-wise pitch track, pitch marks, onsets, consonant spans, notes
// with their centre pitch, drift and vibrato, and a key guess.
//
// Steps (all offline, on a worker thread; nothing here may run on the audio thread):
//   1. Pitch: frame-wise YIN (difference function by FFT, cumulative-mean normalisation) every
//      2.5 ms, window = one period of the lowest pitch looked for. Every dip of the normalised
//      difference is a candidate; each gets a probability from a spread of thresholds (the
//      probabilistic-YIN idea: a dip earns the share of thresholds under which it is the first
//      one), the rest is the chance the frame is unvoiced. A Viterbi pass over the candidates and
//      an unvoiced state picks the smoothest likely path, which removes octave and sub-harmonic
//      slips. Each pick is refined by a parabola on the raw difference and moved to the time its
//      window is centred on.
//   2. Pitch marks: one per period on voiced stretches, phase-locked by cross-correlation with the
//      previous period, the first one on the largest low-passed peak.
//   3. Onsets: level rises (vocal attacks, 20 ms scale) merged with the stretch engine's
//      percussive onsets.
//   4. Consonants: unvoiced, non-silent spans, classed as sibilant (bright), plosive (a short burst
//      with a sharp attack) or breath (the rest).
//   5. Notes: voiced runs split at unvoiced gaps over 30 ms, at sustained moves of the vibrato-free
//      centre line (a running median one vibrato cycle long) of more than ~0.6 semitone, and at
//      level dips followed by an onset (the same note sung twice); fragments under 60 ms join the
//      nearer neighbour. Quick steps of one fast run (three or more, each under 200 ms, no new attack between them,
//      one direction, within a fifth) are one note; without a new attack, touching pieces at the same
//      pitch join, and pieces under 150 ms join a neighbour (unless the sensitivity is 0.75 or more). Per note: energy-weighted median centre pitch, drift (the centre line
//      around it), vibrato (rate, depth, depth at the start and end, onset) by sinusoid fit, level.
//   6. Key: note pitch classes weighted by length and level (phrase starts and ends count more)
//      against major / minor key profiles (Krumhansl-Kessler probe-tone ratings, published data),
//      plus how much of the weight sits on the key's scale; best and second guess kept.
// Deterministic for a given binary and input. Plain C++ apart from the onset helper.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gl::pitch {

// The analyser's own version: bump it whenever results change, so cached analysis files are redone.
inline constexpr uint32_t kMelodicAnalyserVersion = 2;  // 2: fast runs grouped

struct MelodicSettings {
  double fminHz = 65;     // lowest pitch looked for (C2)
  double fmaxHz = 1100;   // highest (about C#6)
  double sensitivity = 0.5;  // 0..1: higher splits notes more readily (0.75+: every step of a fast run) and counts breathier sound as pitched
  double hopSeconds = 0.0025;
  double a4 = 440;
};

enum class SpanKind : uint8_t { Sibilant = 0, Plosive = 1, Breath = 2 };

struct ConsonantSpan {
  int64_t start = 0, end = 0;  // samples
  SpanKind kind = SpanKind::Breath;
  float levelDb = -120;
};

struct Note {
  int64_t start = 0, end = 0;  // samples, [start, end)
  float pitch = 0;             // centre, MIDI note number (fractional)
  float levelDb = -120;        // mean level
  float drift = 0;             // RMS of the centre line around the pitch, semitones
  float vibRate = 0;           // Hz, 0 = no vibrato found
  float vibDepth = 0;          // semitones, amplitude (half the peak-to-peak swing)
  float vibStart = 0, vibEnd = 0;  // depth over the first and last third, semitones
  float vibOnset = 0;          // seconds from the note start until the vibrato reaches half its depth
  float confidence = 0;        // 0..1, mean voicing probability
};

struct KeyGuess {
  int root = 0;       // pitch class 0 = C
  bool minor = false;
  float score = 0;    // profile correlation (-1..1) less 1.5 x the share of weight off the key's scale
};

struct MelodicAnalysis {
  double sampleRate = 0;
  int64_t frames = 0;  // source length in samples
  int hop = 0;         // samples between pitch frames; frame i is centred at i * hop
  MelodicSettings settings;
  std::vector<float> f0;       // per frame: MIDI note number, 0 = unvoiced
  std::vector<float> centre;   // per frame: the vibrato-free centre line (MIDI), 0 = unvoiced
  std::vector<float> voicing;  // per frame: probability the frame is pitched, 0..1
  std::vector<float> levelDb;  // per frame: level (dB) over 10 ms, or 1.5 periods of the lowest pitch when longer
  std::vector<int64_t> marks;  // pitch marks (samples), voiced stretches only, ascending
  std::vector<int64_t> onsets; // samples, ascending
  std::vector<ConsonantSpan> consonants;
  std::vector<Note> notes;
  KeyGuess key, key2;
  float meanDeviation = 0;     // mean |note pitch - nearest semitone|, semitones
  float tuning = 0;            // the singer's own tuning against the A4 reference, semitones (-0.5..0.5):
                               // the length-weighted circular mean of the notes' offsets from the grid

  double frameSeconds(int64_t i) const { return sampleRate > 0 ? static_cast<double>(i) * hop / sampleRate : 0.0; }
  // The pitch (MIDI) at a sample position by linear interpolation; 0 when unvoiced there.
  double pitchAt(int64_t sample) const;
};

// progress(fraction 0..1); cancel may be null. Returns false when cancelled or the input is unusable
// (then `out` is cleared). `mono` is read only.
bool analyseMelodic(const float* mono, int64_t n, double sampleRate, const MelodicSettings& s, MelodicAnalysis& out,
                    const std::function<void(float)>& progress = {}, const std::atomic<bool>* cancel = nullptr);

// Key from notes alone (also used for MIDI): best and second guess. tuning (semitones) is taken off
// every pitch before it is rounded to a pitch class.
void detectKeyFromNotes(const std::vector<Note>& notes, double sampleRate, KeyGuess& best, KeyGuess& second, double tuning = 0);
// The notes' common offset from the semitone grid (see MelodicAnalysis::tuning).
double estimateTuning(const std::vector<Note>& notes);

}  // namespace gl::pitch
