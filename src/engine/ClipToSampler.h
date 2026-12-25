// Gridline - audio dropped on the channel rack becomes a Sampler channel.
//
// An arrangement audio clip carried onto the rack keeps the sound it plays: the new Sampler holds
// its source channel's sampler settings with the part of the file the clip plays as its start and
// end, the clip's reverse, its pitch added to the pitch shift, its stretch and tempo sync as the
// sampler's time stretch, its gain, pan and fades. A clip dropped on an existing sample channel only brings its part of the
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
// K-563: the levels the clip plays with onto the new channel `ch` (its plugin already samplerFor()'s): the clip's gain
// and pan on its source channel's volume and pan (`gain`, `pan`), its fades as the sampler's (parts of what it plays, at most half each,
// straight lines). A clip without fades keeps the ones its source channel's sampler has.
void applyLevels(Channel& ch, float gain, float pan, const Song& song, const Clip& c, const Window& w);
// K-563: the new channel plays through its source channel's mixer track (`track`; none, or one the song does not
// have: `ch` keeps its own, the Master).
void applyOutput(Channel& ch, const Song& song, ObjectId track);
// The name a channel made from the clip gets: the clip's own name, else its source channel's.
std::string channelName(const Song& song, const Clip& c);

}  // namespace gl::cliptosampler
