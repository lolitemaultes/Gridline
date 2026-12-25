// Gridline - the track model's answers for the open song, worked out once per document revision
// (K-534: moved out of app/LogicPlugins.cpp, unchanged). The headers and the lanes ask for a
// track's sound and strip several times a row, each a walk over every region.
#pragma once
#include "../core/Types.h"

namespace gl {
class App;
struct Channel;
struct MixerTrack;
}

namespace gl::trackmemo {

// trackmodel::trackSound / trackStrip (core/TrackModel.h) for the open song's track, memoised.
const Channel* sound(const App& a, int track);
const MixerTrack* strip(const App& a, int track);
// The track the editors are about: the first selected region's, else the first selected track, else
// the track that plays the selected channel, else the first track (-1: no tracks).
int focusTrack(const App& a);

}  // namespace gl::trackmemo
