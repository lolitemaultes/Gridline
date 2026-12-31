// Gridline - the arrangement's origin, the clip grid's place in the song and the loop brace (K-534:
// moved out of app/LiveLook.cpp unchanged; Studio, the Tracker and Pads use them in every layout).
#pragma once
#include <functional>
#include "../core/Timeline.h"
#include "../core/Types.h"

namespace gl {
class App;
struct Song;
struct Clip;
}

namespace gl::arrangement {

// K-112c (C44-20, the user's "Hide it"): the live area stays where every layout stores it (the start
// of the playlist), but in Clips it is the clip grid's storage only: the arrangement view, its song
// length, its ruler numbers and song playback all begin where the live area ends, so the grid and the
// arrangement behave as two separate sets of clips. K-489: the same wherever the grid is hidden (gridHidden);
// 0 elsewhere (Studio's own live area, shown in its Playlist) or with no live area.
Tick arrangementOrigin(const App& a);
// K-489: the live area is the clip grid's storage only, not part of the song as this layout shows it: in Clips,
// Smooth and the Tracker always (their only grid is the clip grid: Pads); in Studio when the song marks it a grid
// only (LiveSettings::gridOnly: made by Pads' "Make a clip grid", Clips), else it is Studio's own live area.
bool gridHidden(const App& a);
// K-489: where the transport's position is read from (time displays pass it to positionText / formatSongTime,
// which count bars and seconds across the song's meter and tempo changes): the arrangement's start in Song mode,
// 0 in Pattern mode.
Tick songOrigin(const App& a);
// A stored song tick counted from the arrangement's start (where the grid is hidden; a tick inside it unchanged).
Tick songTickOf(const App& a, Tick t);

// Checkpoint 54 (N53-01): whether an arrangement edit (Select all, Delete) may reach this clip: in
// Clips the clip grid's clips (the live area) are never part of the Arrangement's selection.
bool arrangementClip(const App& a, const Clip& c);
// Checkpoint 54 (N53-02): runs an arrangement edit of `s` (time ranges, recording) with the clip grid's
// clips set aside: a grid clip longer than its scene reaches past the grid's storage end, and a cut
// there would shorten it and leave its tail in the arrangement. They go back where they stood.
void withoutGridClips(const App& a, Song& s, const std::function<void(Song&)>& fn);  // (outside Clips: fn(s) as it is)

// N55-04: Clips' loop brace (the song's cycleStart / cycleEnd, on while cycleOn). Transport state as
// Smooth's cycle: never an undo step; saved with the Set. Loop on or off (a new brace of four bars from
// the play position when there is none); set from the time selection (Cmd+L).
bool loopOn(const App& a);
// The range recording loops and punches at: Clips' loop brace (whether Loop is on or not: punch uses it
// too, as the reference's), else the time selection. False when there is none.
bool recordRange(const App& a, Tick& from, Tick& to);
void toggleLoop(App& a);
void loopFromSelection(App& a);
void setLoopBrace(App& a, Tick from, Tick to, bool on);

}  // namespace gl::arrangement

namespace gl::livelook {

// K-112c: the control bar's Capture: the notes kept by App::capture into the current pattern (how
// many, with a notification).
int captureNow(App& a);
// N48-11: the Arrangement record switch (F9, the record button, the menu row): Record arms or disarms.
// While the Pads view shows, its record set writes what the grid plays into the arrangement (captureFrame).
void toggleArrangementRecord(App& a);
// Checkpoint 56, every frame in every layout: the engine's loop range (the playlist's time selection,
// else the song's saved loop), the Arrangement's start and its stop at the end with Loop off (N55-02),
// and the Pads view's record set and its clip grid over the arrangement (K-100).
void transportFrame(App& a);
// N55-09: Consolidate (Cmd+J, Edit > Consolidate) in the Arrangement, as the reference's: the selected clips
// of each track become one clip there: MIDI clips one MIDI clip, anything with audio one rendered audio
// clip. One undo step. A message says why when nothing can be done.
void consolidate(App& a);

}  // namespace gl::livelook
