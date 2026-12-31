// Gridline — Mix check: the few things worth checking in a mix, where they are and their likely cause.
//
// It measures and points; it never changes the song. The checks:
//   Peaks       the Master goes over full scale
//   Between     it stays under, but the curve between its samples does not (a file made smaller may distort)
//   Squashed    the peaks hardly stand out: too much limiting
//   NoPath      a track that plays but has no way to the Master at all
//   ReverbOnly  a track whose every way to the Master leads into a reverb that lets no dry sound through
//   Doubled     tracks that reach the Master through their group and once more on their own
//   Buried      a track that plays and is covered by the others almost all the time
//   TrackMono   one track that mostly cancels itself out when the two sides are added together
//   MonoLoss    the level the mix loses when its two sides are added together (one speaker)
//   Side        the whole song leans to one side
//   Dull        a part that is as loud as the rest but has lost its highs
//   Drop        bars that are suddenly much quieter than the bars before, and then come back
//   WideBass    the lows differ between the two sides, and go when they are added together
//   LowBoosts   several effects in a row on one track that each raise its low end
//   Rumble      much of the level is below what can be heard
//   TwoReverbs  tracks with a reverb of their own that are also sent to a shared one
//   StartSilence, EndSilence  seconds of silence before the first sound and after the last
// and, against a finished song the person chose (Profile, against()):
//   RefTone     a range that is much weaker or stronger than there, both played equally loud
//   RefLoudness the whole song is quieter or louder
//   RefRange    its quiet and loud parts are closer together, or further apart
// Given what every track adds to the mix (MixTracks.h), the ones that are about the sound name their tracks.
#pragma once
#include <array>
#include <set>
#include <string>
#include <vector>
#include "../core/AudioBuffer.h"
#include "../core/Song.h"
#include "MixTracks.h"
#include "Render.h"

namespace gl::mixcheck {

enum class Kind : int { Peaks = 0, Between, NoPath, ReverbOnly, Buried, TrackMono, Doubled, MonoLoss, WideBass, Side, Dull, Drop, Squashed, LowBoosts, Rumble, TwoReverbs, StartSilence, EndSilence, RefTone, RefLoudness, RefRange, Count };

// The limits, in one place: they are first guesses and need more songs.
struct Limits {
  double monoSongDb = 2.5;    // MonoLoss: the whole song loses at least this ...
  double monoBarDb = 4.0;     // ... or `monoBars` bars in a row lose at least this
  int monoBars = 4;
  double dropDb = 6.0;        // Drop: this much under the two bars before
  double dropBackDb = 3.5;    // it is over once a bar is closer than this to them again
  int dropBars = 8;           // a longer quiet part is a section, not a drop
  double dullDb = 10.0;       // Dull: the highs are this much weaker than in the rest of the song ...
  double dullLoudDb = 3.0;    // ... while the part is at most this much quieter
  double dullQuietDb = 12.0;  // bars this far below the song are left out (a pause, a reverb dying away)
  int dullBars = 8;           // the shortest part (and the least before it)
  int boosts = 3;             // LowBoosts: this many effects, each raising the lows by ...
  double boostDb = 2.0;       // ... this much against the middle
  double peakDb = 0.1;        // Peaks: this much over full scale
  double betweenDb = 0.0;     // Between: this much over full scale
  double squashedDb = 6.0;    // Squashed: the highest peak is less than this over the loudness ...
  double squashedLoud = -12.0;  // ... of a song at least this loud (LUFS; a soft steady sound has no peaks either)
  double coverDb = -10.0;     // Buried: a step is covered when the track is this far under the rest ...
  double coveredPart = 0.9;   // ... in at least this part of the time it plays ...
  double buriedSeconds = 4.0; // ... which is at least this long
  double trackMonoDb = 6.0;   // TrackMono: a track loses at least this (a wide one loses about 3) ...
  double trackMonoUnderDb = -30.0;  // ... and is at most this far under the whole mix
  double wideBassDb = 3.0;    // WideBass: the lows lose at least this in mono ...
  double wideBassUnderDb = -20.0;  // ... and are at most this far under the whole mix
  double sideDb = 3.0;        // Side: one side is this much louder over the whole song
  double rumbleDb = -10.0;    // Rumble: what is below kRumbleHz, against everything
  double endSeconds = 3.0;    // StartSilence, EndSilence: at least this long ...
  double endDb = -60.0;       // ... under this peak
  double quietDb = 20.0;      // bars this far under the song's loudness are not judged
  double refToneDb = 6.0;     // RefTone: a range differs by at least this at the same loudness
  double refLoudDb = 3.0;     // RefLoudness: LU
  double refRangeDb = 5.0;    // RefRange: LU, of songs that are both ...
  double refSeconds = 30.0;   // ... at least this long
};

struct Bar {
  Tick start = 0, end = 0;
  double level = -144;    // K-weighted loudness of the bar, ungated (LUFS)
  double highs = -144;    // level above kHighsHz (dB)
  double monoLoss = 0;    // dB lost when both sides play from one speaker (0..kMaxMonoLoss)
};
inline constexpr double kMaxMonoLoss = 30, kHighsHz = 5000, kRumbleHz = 20;

// Where a cause sits: an effect slot of a mixer track, or its separation knob (slot -1).
struct Place {
  ObjectId track = kNoId;
  int slot = -1;
  uint64_t uid = 0;  // the effect in it (EffectSlot::uid), which may have moved since
  bool operator==(const Place& o) const { return track == o.track && slot == o.slot; }
};

struct Finding {
  Kind kind = Kind::ReverbOnly;
  ObjectId track = kNoId;       // ReverbOnly: the track
  ObjectId reverb = kNoId;      // ReverbOnly: the (first) reverb track it is sent to
  bool wholeSong = true;
  int firstBar = 0, lastBar = 0;  // 0-based, inclusive (when not the whole song)
  double amount = 0;            // dB (MonoLoss, TrackMono: lost, Drop: quieter than before, Dull: weaker highs, Peaks: over, Side: the left side louder, or the right (negative),
                                // Between: over, Squashed: the peak over the loudness, WideBass: lost, Rumble: under the whole), StartSilence, EndSilence: seconds,
                                // Buried: the part of the time it is covered (0..1), RefTone, RefLoudness, RefRange: this song less the reference
  double worst = 0;             // MonoLoss: the worst bar
  int worstBar = -1;
  int tone = -1;                // RefTone: which of kTones
  uint32_t reference = 0;       // RefTone, RefLoudness, RefRange: against which song (Profile::id)
  std::vector<Place> causes;    // likely ones, the nearest to the Master first (LowBoosts: in slot order); empty: none found
  std::vector<ObjectId> tracks;  // TwoReverbs, Doubled: all of them (Doubled: `reverb` is their group). Buried: what covers it.
                                 // The ones about the sound: the tracks that matter most to it (at most 3), if it was measured
  bool operator==(const Finding& o) const {
    return kind == o.kind && track == o.track && reverb == o.reverb && wholeSong == o.wholeSong && firstBar == o.firstBar && lastBar == o.lastBar &&
           amount == o.amount && worst == o.worst && worstBar == o.worstBar && tone == o.tone && causes == o.causes && tracks == o.tracks;
  }
};

// What two songs are compared by.
inline constexpr int kTones = 4;
inline constexpr double kToneHz[kTones + 1] = {40, 150, 600, 4000, 16000};  // bass, low middle, middle, highs
struct Profile {
  double seconds = 0;
  double loudness = -144;               // integrated (LUFS)
  double range = 0;                     // loudness range as in EBU Tech 3342 (LU)
  std::array<double, kTones> tones{};   // the level of each range against the loudness (dB)
  uint32_t id = 2166136261u;            // made of the above: tells one song from another
};

struct Report {
  std::vector<Bar> bars;
  std::vector<Finding> findings;  // in the order of Kind
  double loudness = -144;         // integrated (LUFS)
  double monoLoss = 0;            // the whole song's
  Profile profile;
  std::array<std::vector<ObjectId>, kTones> toneTracks;  // the tracks with the most in each range
  bool cancelled = false;
  std::string error;              // non-empty: nothing measured
};

// What a finding is known by from one measurement to the next (Song::mixIntended): its kind and its track, or the
// song position it starts at.
std::string keyOf(const Finding& f, const std::vector<Bar>& bars);
// A mixer track whose effects are a reverb that lets no dry sound through.
bool isReverbReturn(const MixerTrack& m);
// Tracks whose sound (also) leaves through an effect: a Mixer Send, a bus or a band splitter.
std::set<ObjectId> effectSends(const Song& song);
// Read from the mixer alone.
std::vector<Finding> reverbOnlyTracks(const Song& song);
std::vector<Finding> twoReverbs(const Song& song);
std::vector<Finding> noPath(const Song& song);
std::vector<Finding> doubled(const Song& song);
// How much more an effect raises the lows (40..150 Hz) than the middle (300..3000 Hz), in dB, tried on noise; 0 when
// it does not raise them, or is no built-in tone or dynamics effect.
double lowBoost(const EffectSlot& slot);
std::vector<Finding> lowBoosts(const Song& song, const Limits& limits = {});
// Effects (and separation knobs) that widen the sound and cost level in mono: the Master's first.
std::vector<Place> wideners(const Song& song);
// The bars of a render of `song` that starts at `start` (a last bar cut to less than half is left out).
std::vector<Bar> measureBars(const Song& song, const AudioBuffer& audio, int sampleRate, Tick start = 0);
std::vector<Finding> drops(const std::vector<Bar>& bars, double songLoudness, const Limits& limits = {});
std::vector<Finding> dullParts(const std::vector<Bar>& bars, double songLoudness, const Limits& limits = {});
std::vector<Finding> peaks(const Song& song, const AudioBuffer& audio, int sampleRate, Tick start = 0, const Limits& limits = {});
std::vector<Finding> oneSided(const AudioBuffer& audio, int sampleRate, const Limits& limits = {});
std::vector<Finding> rumble(const AudioBuffer& audio, int sampleRate, const Limits& limits = {});
std::vector<Finding> endSilence(const Song& song, const AudioBuffer& audio, int sampleRate, Tick start = 0, const Limits& limits = {});
std::vector<Finding> between(const Song& song, const AudioBuffer& audio, int sampleRate, Tick start = 0, const Limits& limits = {});
std::vector<Finding> squashed(const AudioBuffer& audio, double songLoudness, const Limits& limits = {});
std::vector<Finding> wideBass(const AudioBuffer& audio, int sampleRate, const Limits& limits = {});
std::vector<Finding> startSilence(const Song& song, const AudioBuffer& audio, int sampleRate, Tick start = 0, const Limits& limits = {});
std::vector<Finding> buried(const std::vector<Share>& all, double seconds, const Limits& limits = {});
std::vector<Finding> trackMono(const std::vector<Share>& all, const Limits& limits = {});
// Names the tracks behind a finding about the sound (Finding::tracks).
void nameTracks(Finding& f, const Song& song, const std::vector<Bar>& bars, const std::vector<Share>& all, double seconds, Tick start = 0);
std::vector<Finding> monoLosses(const Song& song, const std::vector<Bar>& bars, double songLoudness, const Limits& limits = {});

Profile profileOf(const AudioBuffer& audio, int sampleRate);
// Where `song` differs from a reference; nothing when either is silent.
std::vector<Finding> against(const Report& song, const Profile& reference, const Limits& limits = {});

// `routes`: the song as it was rendered, when that is another (frozen tracks play their renders).
Report check(const Song& song, const RenderResult& mix, const Limits& limits = {}, const TrackLevels& levels = {}, const Song* routes = nullptr);
// Renders the song (job's scope, effects and tail are set here) and checks it.
Report run(const Song& song, RenderJob job = {}, const Limits& limits = {});

}  // namespace gl::mixcheck
