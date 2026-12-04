// Gridline - audio dropped on the channel rack becomes a Sampler channel.
//
// An arrangement audio clip carried onto the rack keeps the sound it plays: the new Sampler holds
// its source channel's sampler settings with the part of the file the clip plays as its start and
// end, the clip's reverse, its pitch added to the pitch shift, its stretch and tempo sync as the
// sampler's time stretch. A clip dropped on an existing sample channel only brings its part of the
// file (that channel keeps its own sound settings).
//
// Pure logic (no interface): unit tested in tests/test_rack_audio_drop.cpp.
#pragma once
#include <string>
#include "../core/PluginInfo.h"
#include "../core/Song.h"

namespace gl::cliptosampler {

// The part of the file (seconds, file direction) a clip plays, and whether backwards. False when
// the clip has no audio to play (not audio, no source channel, no sample).
struct Window {
  double start = 0, end = 0, seconds = 0;  // seconds: the file's length
  bool reversed = false;
};
bool clipWindowOf(const Song& song, const Clip& c, Window& w);
// The same from known numbers (tests): the clip's window [a, b) in its own direction, the file's
// length and the clip's direction.
Window fileWindow(double a, double b, double seconds, bool reversed);

// The new Sampler's state for clip `c` (its source channel `src`, the window `w`).
PluginState samplerFor(const Clip& c, const Channel& src, const Window& w);
// A whole clip source (the playlist picker's audio source): the source channel's sampler as it is.
PluginState samplerForSource(const Channel& src);
// The clip's part of the file onto a sample channel's state (start, end, reverse only).
void applyWindow(PluginState& st, const Window& w);
// The name a channel made from the clip gets: the clip's own name, else its source channel's.
std::string channelName(const Song& song, const Clip& c);

}  // namespace gl::cliptosampler
