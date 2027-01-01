// Gridline — K-478: what the sample library knows about each sound, beyond K-218's tempo, key and
// kind (SoundAnalysis.h): a finer type with a confidence, one-shot / loop / long, the root note of a
// pitched one-shot, the pitch classes it uses, the first beat of a loop, brightness, loudness, the
// shape of its attack and decay, and a 24-value "likeness" vector for "more like this".
//
// Pure: no I/O, no UI, no globals. The browser index calls it on its worker thread with the audio it
// has just decoded (one decode per file), and caches the result (core/BrowserIndex.h). Everything is
// measured with Gridline's own code from published, textbook methods (spectral centroid, McLeod's
// normalised square difference for pitch, BS.1770 K-weighting through engine/Loudness.h); the type
// rules are readable code with named thresholds, tuned on the synthetic corpus of
// tests/packs/k478_corpus.h, never on anyone's library.
#pragma once
#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>
#include "SoundAnalysis.h"

namespace gl::sound {

// Bumped when the facts below change meaning; an index entry with an older value is re-analysed in the
// background (BrowserIndex stage B). 0 = never analysed for facts (an index written before K-478).
inline constexpr int kFactsVersion = 2;  // 2: short sounds K-218 cannot read get an unsure kind
inline constexpr int kLikeDims = 24;
using LikeVector = std::array<int8_t, kLikeDims>;

enum class Shot : int { Unknown = 0, OneShot = 1, Loop = 2, Long = 3 };
const char* shotName(Shot s);              // "oneshot", "loop", "long", ""
bool shotFromName(const std::string& s, Shot& out);  // also "one-shot", "one", "loops"

// The kinds the index can carry: K-218's ten plus K-478's (clap, tom, 808, pad, lead, riser).
const std::vector<std::string>& knownKinds();

struct Facts {
  std::string kind;        // see knownKinds(); "" = silence
  float kindConf = 0;      // 0..1; under kUnsure the browser shows the kind with a "?"
  Shot shot = Shot::Unknown;
  int root = -1;           // pitched one-shots: the MIDI note it sounds (C4 = 60); -1 none
  uint16_t pcMask = 0;     // tonal material: the pitch classes it uses (bit k = pitch class k)
  float beat0 = -1;        // loops: seconds from the file's start to its first beat; -1 none
  float tone = -1;         // brightness 0 (dark) .. 1 (bright): log spectral centroid, 30 Hz..12 kHz
  float toneHz = 0;        // the centroid itself
  float lufs = -144;       // files of 3 s or more: integrated loudness; shorter: the loudest 400 ms (a mono
                           // file counts as dual mono, as engine/Loudness meters it)
  float peakDb = -144;     // sample peak, dBFS
  float attackMs = -1;     // 10 % to 90 % of the first peak's level
  float decayMs = -1;      // the first peak down by 20 dB
  float width = 0;         // stereo: side energy share 0 (mono) .. 1
  float salience = 0;      // how clearly pitched (median NSDF clarity of the loud frames) 0..1
  bool hasLike = false;
  LikeVector like{};
};
inline constexpr float kUnsure = 0.5f;

struct FactsInput {
  const float* left = nullptr;   // the decoded file (right == left or nullptr for mono)
  const float* right = nullptr;
  size_t frames = 0;
  double rate = 0;
  Analysis k218;                 // sound::analyse's result for the mono mix (its kind is the base)
  double bpm = 0;                // the tempo the index settled on (name, loop file, audio); 0 none
  bool nameSaysLoop = false;     // its name or folders say "loop" (browse::autoTags)
  bool fileSaysOneShot = false;  // the loop file's own tags say it is not a loop
};

Facts describe(const FactsInput& in);

// The parts, exposed for tests.
// Brightness 0..1 of a centroid in Hz.
float toneOf(double centroidHz);
// MIDI note of a frequency (rounded), -1 for <= 0.
int midiOf(double hz);
// Pitch-class mask of a key (major or natural minor scale).
uint16_t scaleMask(int pitchClass, bool minor);
// Likeness: weighted distance between two vectors (smaller = more alike); `percussive` picks the
// weights (shape and bands for drums, tone and pitch for tonal sounds).
double likeDistance(const LikeVector& a, const LikeVector& b, bool percussive);
// The same, squared, with the weights fetched once (likeWeights): for ranking many sounds.
const std::array<float, kLikeDims>& likeWeights(bool percussive);
// It only grows on the way (no weight is below 0): past `enough` it stops, with what it has.
inline float likeDistanceSq(const LikeVector& a, const LikeVector& b, const std::array<float, kLikeDims>& w,
                            float enough = std::numeric_limits<float>::infinity()) {
  float d = 0;
  for (int i = 0; i < kLikeDims; ++i) {
    if (i % 8 == 0 && d > enough) break;
    const float x = static_cast<float>(a[static_cast<size_t>(i)] - b[static_cast<size_t>(i)]);
    d += w[static_cast<size_t>(i)] * x * x;
  }
  return d;
}

}  // namespace gl::sound
