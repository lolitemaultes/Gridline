// Gridline - the track model's pure questions (K-534: moved out of app/LogicPlugins.cpp, unchanged):
// which sound a playlist track plays, which mixer track is its channel strip, and whether an
// automation clip is the track's own lane. Studio and the Tracker ask them in every layout.
#pragma once
#include "Song.h"

namespace gl::trackmodel {

// R01-10: the sound a track plays: its linked channel, else the sound of `clip` (when it lies on the
// track), else of the track's first region (an audio region's channel, a pattern region's first
// channel with notes or steps), else the sound it kept. nullptr: none.
const Channel* trackSound(const Song& s, int track, const Clip* clip);
// R05-13: the track's channel strip: its own mixer track, else the mixer track its sounds play into;
// a kit whose sounds play into several mixer tracks gets the one they all send into (its bus). Never
// the master (nullptr then). `busHint`: a bus whose automation the track holds, shown when the track
// has no sound (kNoId: none).
const MixerTrack* trackStrip(const Song& s, int track, ObjectId busHint = kNoId);
// R04-01: an automation clip on a track that has an automation lane is the track's own automation.
bool laneSetClip(const Song& s, const Clip& c);

}  // namespace gl::trackmodel
