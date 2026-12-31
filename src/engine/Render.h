// Gridline — offline rendering through the realtime engine (identical sound).
//
// renderSong: the plain song / pattern render used by tools and tests.
// renderAudio: the export engine (RN-01, RN-03, RN-04): render scope (song,
// pattern, song range), loop count, tail modes, render switches (insert /
// master effects, polyphony limits, sampler interpolation), progress and
// cancel. renderStems / renderPlaylistTracks split the mix (one buffer per
// mixer insert or playlist track) on top of it.
#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "../core/AudioBuffer.h"
#include "../core/Song.h"
#include "AudioEngine.h"

namespace gl {

// K-87: renders of frozen units a render plays (engine/Freeze.h exportView; the song is then that
// view): channel / mixer track id -> decoded file (ProgramBuilder::setFrozenAudio).
struct FrozenAudio {
  std::map<ObjectId, SamplePtr> channels, mixers;
  bool empty() const { return channels.empty() && mixers.empty(); }
};

struct RenderOptions {
  int sampleRate = 44100;
  int channels = 2;
  spatial::ListenOn listen = spatial::ListenOn::Speakers;  // K-480: Headphones / StereoFold: two ears or the fold-down, other planes silent
  bool measuredHead = false;                                // Headphones through the measured head (engine/MeasuredHead.h) where its file is
  Tick tail = 0;         // extra ticks after the song end for release tails
  // Chunk size the renderer asks the engine for. The engine renders its own fixed
  // blocks offline (AudioEngine::setFixedBlock), so the output is identical for any size.
  int blockSize = 512;
  bool patternMode = false;
  ObjectId pattern = kNoId;  // pattern to render in pattern mode (one loop)
  int threads = 1;           // mixer graph threads (output is identical for any count)
  bool pdc = true;           // plugin delay compensation (off: paths are not aligned, nothing is skipped)
  // J-61: progress (0..1, called from the rendering thread) and cancel flag
  // (a cancelled render returns what was rendered so far, zero-padded).
  std::function<void(double)> progress;
  const std::atomic<bool>* cancel = nullptr;
  FrozenAudio frozen;  // K-87
  const tap::Pass* tapPass = nullptr;  // K-322: the Track Receipt pass this render's reads go to (bound on its threads only)
  bool videoSound = false;         // K-94: with the video's own sound (a song, not a pattern)
  std::string* error = nullptr;    // K-94: where a render that asked for it and could not read it says so (its audio is empty then)
};

// The error of a render whose video's sound is not there or cannot be read.
inline constexpr const char* kNoVideoSound = "The video's sound could not be read";

// Renders the song (or one pattern) from the start, without looping.
AudioBuffer renderSong(const Song& song, const RenderOptions& opt);

// ---------------------------------------------------------------- export render

// What is rendered.
enum class RenderScope : int {
  Song = 0,  // the arrangement from its start to the end of its last clip
  Pattern,   // one pattern (RenderJob::pattern), from 0 to its length
  Range,     // song ticks [RenderJob::start, RenderJob::end): time selection / marker range
  Count
};
// What happens to sound still ringing when the scope ends.
enum class TailMode : int {
  Cut = 0,  // the file ends exactly at the scope end
  Leave,    // the file runs on until the tail has died away
  Wrap,     // the tail is mixed into the start of the file (seamless loops)
  Fixed,    // the file runs on for exactly RenderJob::fixedTailSeconds, loud or quiet
  Count
};
// Sampler interpolation used while rendering (0 = the realtime default).
enum class RenderInterp : int { Linear = 0, Hermite, Sinc16, Sinc32, Sinc64, Sinc128, Sinc256, Sinc512, Count };
const char* renderInterpName(RenderInterp q);

struct RenderJob {
  int sampleRate = 44100;
  RenderScope scope = RenderScope::Song;
  ObjectId pattern = kNoId;     // Pattern scope
  Tick start = 0, end = 0;      // Range scope (end > start)
  int loops = 1;                // the scope plays this many times (1..64)
  TailMode tail = TailMode::Cut;
  double maxTailSeconds = 30;   // Leave / Wrap: the tail never runs longer
  double fixedTailSeconds = 2;  // Fixed: the tail's exact length (0..60 s)
  double silenceDb = -100;      // Leave / Wrap: level under which the tail counts as silent
  // Render switches.
  bool insertEffects = true;    // effect slots of the insert tracks
  bool masterEffects = true;    // effect slots + strip EQ of the master track
  bool arrangementOnly = false;  // N48-10: the Clips layout renders its arrangement only (never the live area)
  bool polyphonyLimits = true;  // false: channels' maximum polyphony is ignored ("disable max polyphony")
  RenderInterp interp = RenderInterp::Linear;
  int oversample = 1;           // 1, 2 or 4: the engine runs at sampleRate × oversample, then decimates
  int blockSize = 512;
  int threads = 1;
  bool pdc = true;
  // K-480 S7: output planes. 2 (the default) is the stereo render, unchanged. More than 2 with a surround
  // layout and Listen on Speakers: the Master's bed in its channel order (engine/Spatial.h), planes past
  // the layout's channel count silent; with no layout, L and R and the rest silent.
  int channels = 2;
  // Headphones: the two ears; StereoFold: the ITU fold-down (the stereo render with a layout). Both two planes.
  spatial::ListenOn listen = spatial::ListenOn::Speakers;
  bool measuredHead = false;  // Headphones through the measured head
  // Progress (0..1, called from the rendering thread) and cancel flag.
  std::function<void(double)> progress;
  const std::atomic<bool>* cancel = nullptr;
  bool videoSound = false;  // K-94: with the video's own sound (whole mixes only; the parts of a split render never have it)
  FrozenAudio frozen;  // K-87: frozen units play their renders (the song is freeze::exportView's)
  // K-319: Leave / Wrap tails: when set, a block counts as "loud" when this returns true after it
  // (instead of when its output is over silenceDb). The Track Receipt's pass, which renders
  // only the sample voices, runs its tail while they still read their files.
  std::function<bool()> tailBusy;
  const tap::Pass* tapPass = nullptr;  // K-322: the Track Receipt pass this render's reads go to (bound on its threads only)
  // K-321 c: split renders (renderStems, renderPlaylistTrack*): called with each part's song just
  // before the part renders; the pass it returns is that part's tapPass (one provenance recorder
  // per part). Null: every part takes tapPass.
  std::function<const tap::Pass*(const Song& part)> partTap;
  // Hears every mixer track's output while the whole mix renders (renderAudio only), on the rendering thread.
  std::function<void(const TrackOut&)> trackOut;
};

struct RenderResult {
  AudioBuffer audio;          // job.channels planes (stereo by default)
  int64_t bodyFrames = 0;     // frames of the scope × loops (the rest is tail)
  int sampleRate = 44100;
  Tick start = 0, end = 0;    // scope in ticks (song ticks, or pattern ticks)
  bool cancelled = false;
  std::string error;          // non-empty: nothing rendered
  std::map<ObjectId, int> trackLatency;  // K-87: each mixer track's own effect latency (samples)
  // K-321: the tail stopped at maxTailSeconds while the job was still busy (tailBusy) or loud.
  bool tailCapped = false;
};

// The song as the render switches see it (effects disabled, limits lifted).
Song prepareRenderSong(const Song& song, const RenderJob& job);
// Scope of a job in ticks; false when empty (no song, no pattern, empty range).
bool renderScopeTicks(const Song& song, const RenderJob& job, Tick& start, Tick& end);
// Frames the engine plays for [start, end) at `sampleRate` (sample-exact: the
// engine's own wrap point).
int64_t scopeFrames(const Song& song, const RenderJob& job, Tick start, Tick end, int sampleRate);
RenderResult renderAudio(const Song& song, const RenderJob& job);

// ---- stems ("split mixer tracks") and playlist tracks ----

// The song reduced to one mixer insert's output: the insert (sent straight to
// the master at unity) and every track and channel feeding it play;
// everything else is muted. The master is neutral (unity, no effects, flat
// EQ) unless `masterFx`. `track` = the master's id → the full mix.
Song stemSong(const Song& song, ObjectId track, bool masterFx);
// Inserts that carry sound: channels or sends feed them (mixer order).
std::vector<ObjectId> usedInserts(const Song& song);
// The song with only playlist track `track` audible.
Song playlistTrackSong(const Song& song, int track);
// Playlist tracks that hold unmuted clips.
std::vector<int> usedPlaylistTracks(const Song& song);

struct SplitPart {
  ObjectId mixer = kNoId;  // stems: the insert (master id = full mix)
  int track = -1;          // playlist track parts
  int index = 0;           // insert number / track number (1-based for tracks)
  std::string name;
};
// Renders each part and hands it to `sink` (return false to stop). Progress
// covers all parts. Returns the number of parts rendered.
using PartSink = std::function<bool(const SplitPart&, RenderResult&&)>;
int renderStems(const Song& song, const RenderJob& job, const std::vector<ObjectId>& tracks, bool masterFx,
                const PartSink& sink);
int renderPlaylistTracks(const Song& song, const RenderJob& job, const std::vector<int>& tracks, const PartSink& sink);
// J-31: several playlist tracks per part (track groups). Each set renders
// with only its tracks audible; part.track = the set's first track.
struct TrackSet {
  std::string name;
  std::vector<int> tracks;
};
Song playlistTracksSong(const Song& song, const std::vector<int>& tracks);
// Top-level playlist track groups (a header track and the tracks it holds)
// that hold unmuted clips, named after the header track.
std::vector<TrackSet> playlistTrackGroups(const Song& song);
int renderPlaylistTrackSets(const Song& song, const RenderJob& job, const std::vector<TrackSet>& sets, const PartSink& sink);

}  // namespace gl
