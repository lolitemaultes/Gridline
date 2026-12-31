// Gridline — Mix check: every mixer track measured while the whole mix renders once (RenderJob::trackOut), and what
// each of them adds to what the Master gets, in bands about as wide as the ear's (Bark).
#pragma once
#include <array>
#include <functional>
#include <memory>
#include <set>
#include <vector>
#include "../core/Song.h"
#include "AudioEngine.h"

namespace gl::mixcheck {

inline constexpr int kBands = 27;
// The bands' lower edges (Hz); the last one is open.
inline constexpr std::array<double, kBands> kBandFrom = {0,    20,   60,   120,  200,  300,  400,  510,  630,  770,  920,  1080,  1270, 1480,
                                                         1720, 2000, 2320, 2700, 3150, 3700, 4400, 5300, 6400, 7700, 9500, 12000, 15500};
inline constexpr int kLowBands = 3;
inline constexpr double kLowHz = 120;  // (kBandFrom[kLowBands])
int bandOf(double hz);

using Spectrum = std::array<float, kBands>;  // energy (mean square) in each band, both sides added up

struct Step {
  Spectrum bands{};
  float left = 0, right = 0, mono = 0;  // K-weighted energy of each side, and of both played from one speaker
  float lowMono = 0;                    // the same for the bands below kLowHz, not weighted
};

// A song in steps of `seconds`; a track's silent steps are all zero.
struct TrackLevels {
  double seconds = 0;
  std::vector<ObjectId> ids;              // in the mixer's order
  std::vector<std::vector<Step>> tracks;  // [track][step]
  std::set<ObjectId> frozen;              // tracks that played their frozen render: sound of their own
  std::vector<std::vector<Step>> in, pre;  // the same for what entered it and for its sound before the fader; empty where not measured
  int steps() const;
};

class TrackMeter {
 public:
  explicit TrackMeter(int sampleRate);
  ~TrackMeter();
  void hear(const TrackOut& out);
  TrackLevels take();

 private:
  struct State;
  std::unique_ptr<State> s_;
};

// What reaches the Master's input.
struct Share {
  ObjectId track = kNoId;
  bool reverb = false;        // a reverb's return: heard, but no track to look for
  bool partly = false;        // some of its sound goes another way than a send, or it is not a track's own: heard, never judged
  std::vector<Step> steps;
};
// Each track with sound of its own (channels play into it), followed through its groups by what those really do to
// each band, and each reverb return. A group with nothing of its own is no share. What enters the Master beside them
// is a share too: the Master's when channels play straight into it, else without a track.
// `song` as it was rendered; `original` (when that is another: with frozen tracks) tells the reverbs.
std::vector<Share> shares(const Song& song, const TrackLevels& levels, const Song* original = nullptr);

// How well one share can be told from the rest. A step counts when the track plays in it (within `kPlaysDb` of its
// own loud steps); it is covered when even the track's clearest band lies `coverDb` under what the rest puts there
// and spills into it from the bands around.
struct Heard {
  double plays = 0;     // seconds
  double covered = 0;   // 0..1 of them
  std::vector<ObjectId> by;  // what covers it, the most first (at most 3, reverbs left out)
};
inline constexpr double kPlaysDb = 25;
// All shares added up (each step's bands).
std::vector<Spectrum> together(const std::vector<Share>& all);
Heard heard(const std::vector<Share>& all, const std::vector<Spectrum>& sum, size_t which, double seconds, double coverDb);
// The tracks (no reverbs, nothing without a track) with the largest part of what `of` counts, the most first: at most 3, each with a fifth
// of it or more.
std::vector<ObjectId> leading(const std::vector<Share>& all, const std::function<double(const Share&)>& of);

}  // namespace gl::mixcheck
