// Gridline - state the Clips grid code shares between its files (K-534 D4c: what was file-local in
// LiveLook.cpp and is used by more than one of ClipGridView, SessionRecord, TransportShared,
// LiveLook).
// Internal to those files.
#pragma once
#include <set>
#include <vector>
#include "../core/Types.h"

namespace gl {
class App;
struct Song;
}

namespace gl::livelook {
// C47 (C44-23): the track the device band follows when the track has no channel of its own to select
// (an audio track: its mixer track's inserts; an empty MIDI track: nothing yet). Valid while the
// selected channel is still the one there was when the track was chosen.
struct TrackFocus {
  int t = -1;
  ObjectId ch = kNoId;
};
extern TrackFocus gFocus;
// Checkpoint 48: Session record, as the reference's. It records into a clip of the grid while the other
// tracks' clips go on playing (the engine stays in its clip-launch mode): into the clip the track is
// playing (overdub), else into a new clip in the slot, launched, which grows bar by bar while it
// records (up to a scene's length, then it loops on, overdubbing). Stopping keeps the clip playing.
struct SessionRec {
  bool on = false;
  ObjectId clip = kNoId;
  int track = -1;
  bool grow = false;     // a new clip: it grows while recording, and is cut to whole bars at the stop
  bool started = false;  // the clip played (the notes are placed from then on)
  int launchTries = 0;   // frames the new clip's launch is retried (until the engine has the clip)
  double waitUntil = 0;  // K-94: until when (App::now) the engine may take to have the clip
  double lastAt = 0;     // the content tick last frame (a smaller one: the clip looped)
  bool rolled = false;   // the transport played since the start (a stop then ends the recording, in the count-in too)
  int heard = -1;        // K-94: the track the engine plays the clip on (it takes a moved track over a moment after the song)
  std::vector<std::pair<int, ObjectId>> extras;  // N49-04: the other armed MIDI tracks' new clips (track, clip)
};
// N47-01 / N48-01 (checkpoint 49): the audio part of a Session record, beside the MIDI part: every armed
// audio track of the grid records its input; each take goes into its track's slot of scene `slot`.
struct AudioSessionRec {
  bool on = false;
  bool pending = false;  // stopped: the takes are still being written (audioTakesCommitted places them)
  int track = -1;        // the first armed audio track (its slot picks the scene)
  int slot = -1;
  double waitUntil = 0;  // N49-02: until when (App::now) the transport may take to start (the MIDI clip's launch starts it)
};
// K-112c (checkpoint 51): the clip grid's and the mixer band's columns. A folded group's members take
// none (they still play and launch with their scenes); `col` is each track's column (a hidden
// member's is its group's), `n` the columns shown.
struct ColMap {
  std::vector<int> col;
  std::vector<char> hidden, group;
  int n = 0;
};
extern SessionRec gRec;
extern AudioSessionRec gARec;
// N47-10: MIDI tracks armed with their arm buttons (SessionRecord.cpp).
extern std::set<int> gMidiArmed;
ColMap colMap(const Song& s, int nCols);
// C47: the clip grid's side of Session record and Capture (defined with the grid below).
void launch(App& a, ObjectId clip);
bool newMidiClipIn(App& a, int t, int k, ObjectId* made);
int gridColumns(const Song& s);
Tick sceneTicks(const Song& s);
std::vector<int> slotClips(const Song& s, int t, int k);
void ensureScene(App& a, int k);
int selectedScene();
void selectSlot(App& a, int t, int k);
struct GridSel {
  int t = -1, k = -1;
};
extern GridSel gSel;  // the selected slot (ClipGridView)
std::vector<ObjectId> playedChannels(const Song& s, int t);  // the channels track t's clips play
// K-94: tracks were inserted, deleted or moved (Document::tracksPlaced): the selected slots, the armed MIDI tracks and a
// recording in progress stay with their tracks.
void tracksPlaced(const std::vector<int>& to);
void recordTracksPlaced(const std::vector<int>& to);  // (its recording part, SessionRecord)
// Inserts an empty scene under scene k (every clip of a later scene moves down one row).
void insertScene(App& a, int k);
extern int gDetailFocusFrames;  // frames left for the shown view's window to take the keys

}  // namespace gl::livelook
