// Gridline — K-91: audio clips another renderer plays (an ARA 2 plug-in, host/ara/AraSession.h).
//
// A channel's arrangement audio clips are normally played by the engine itself (engine/AudioClips.h).
// Clips edited in an ARA plug-in are played by that plug-in instead: it renders them from the clip's
// source audio with its own edits. The engine leaves those clips out of the channel's clip list and adds
// the channel's ExternalClipRenderer output at the same place (before the channel's gain and strip).
//
// The provider is process-wide and optional (nothing set: every clip plays as before). Builds call it on
// the builder's thread; render() runs on the audio thread (or a render's worker) and must not allocate,
// lock or do I/O.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>
#include "../core/Song.h"

namespace gl {

class ExternalClipRenderer {
 public:
  virtual ~ExternalClipRenderer() = default;
  // Adds n frames of the clips at song time `songSeconds` (tempo-map seconds) into L / R.
  // `tempo`, `quarters`: the song's tempo and position there (for plug-ins that also read them).
  // `skipTrack` (may be null): playlist tracks whose arrangement clips are silent now (the Clips grid
  // plays over them, AudioEngine's arrOff_).
  virtual void render(int n, double songSeconds, double tempo, double quarters, int tsNum, int tsDen, bool playing, bool offline,
                      const uint8_t* skipTrack, float* L, float* R) = 0;
};

class ExternalClipProvider {
 public:
  virtual ~ExternalClipProvider() = default;
  // A build of `song` starts (only for songs with ARA documents); `offline`: a render's own build.
  virtual void beginBuild(const Song& song, bool offline) = 0;
  // True when `clip` (an audio clip of `song`) is played by an external renderer: the engine leaves it out.
  virtual bool rendersClip(const Song& song, ObjectId clip) = 0;
  // The renderer of `clips` (channel `channel`'s external clips that play, rendersClip true) for a build of
  // `song` at `sampleRate` / `maxBlock`; `offline`: a render's own build (it gets its own plug-in
  // instances). nullptr: none (those clips are silent).
  virtual std::shared_ptr<ExternalClipRenderer> rendererFor(const Song& song, ObjectId channel, const std::vector<ObjectId>& clips,
                                                            double sampleRate, int maxBlock, bool offline) = 0;
};

// The provider builds use (nullptr: none). Set and cleared on the UI thread while no build runs.
void setExternalClipProvider(ExternalClipProvider* p);
ExternalClipProvider* externalClipProvider();

}  // namespace gl
