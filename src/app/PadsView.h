// Gridline - K-100: the Pads window as a live performance view (design A, "grid and rail").
//
// The clip grid of the live area is Clips' own clip grid (livelook::drawClipGrid, c080-pads-dock: one grid
// widget, its look, launching, follow actions, selection and slot edits), with the Pads additions: each
// track's crossfader side under its stop button, the controller ring box, the hover card, and the rail
// beside it: what plays and what waits, the crossfader, the song's eight performance macros and the
// selected clip's loop layers (core/Perform.h).
//   Studio: a tab beside the Playlist and the Piano roll (its default place; it can float or dock anywhere),
//           the rail on the right.
//   Smooth: the rail ("Performance") on the left.
//   Studio and Smooth, too narrow for both: the rail folds into a Grid / Performance switch.
//   Clips: its own clip grid stays; the Perform rail shows beside it (the status bar's Perform switch).
//   Tracker: the Pads page in the Tracker's own look (hex scene rows, the performer box).
// While the Pads window shows (Studio, Smooth, Tracker) launched clips play over the song, as Clips'.
// The controller ring (8 x 8 by default) is the part of the grid a controller's pad actions reach; it
// is drawn only while the pointer is over the grid. Its place is the person's own (never saved).
#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "../core/Song.h"

namespace gl {
class App;
}

namespace gl::padsview {

// The Pads window is on screen outside Clips (its launches play over the arrangement).
bool sessionShown(const App& a);

// The Pads window's body: Studio and Smooth (A design), Tracker (its own page).
void draw(App& a);

// The Tracker page's parts (TrackerPages.cpp draws its grid in its own look with these).
void pressSlot(App& a, int t, int k);  // a pad pressed: launch (an empty slot: stop its track)
void releaseHeld(App& a);              // a Gate pad lets go when the button is up
void launchSceneRow(App& a, int k);
// K-489: the Pads menus' "Remove the clip grid" item (perform::removeClipGrid: the grid goes, the song is as it
// was before it; one undo step), with its hint. Off without a grid.
void removeGridMenuItem(App& a);
void cycleSide(App& a, int t);         // none -> A -> B -> none (one undo step)
void slotMenu(App& a, int t, int k);   // the body of a pad's right-click menu
void drawPerformer(App& a, float x0, float y0, float x1, float y1);  // the performer box: next, crossfader, macros (bars), layers
bool ringOver(int t, int k);           // the slot is in the controller ring
void setRingShown(bool on);            // the pointer is over the Tracker grid this frame

// Per frame (every layout): loop layer passes.
void frame(App& a);

// Loop layers. A layer record over the selected (or given) playing grid clip: every pass the clip
// plays while it runs becomes a layer (MIDI: the notes played on the clip's track; audio: the armed
// input), one undo step per pass, up to kMaxClipLayers.
bool layerRecording();
ObjectId layerRecordClip();
void toggleLayerRecord(App& a, ObjectId clip);
// The clip the rail's layer list follows (the selected grid clip, else the playing one of the selected track).
ObjectId layerClip(const App& a);
// MIDI input while a MIDI layer records: true when the note is the pass's (not recorded elsewhere).
bool noteOn(App& a, ObjectId channel, int pitch, int velocity, double stamp);
bool noteOff(App& a, ObjectId channel, int pitch, double stamp);
// Audio layers: the Session audio record runs for an audio layer record; its committed take clips
// become the clip's layers (true: taken, the caller leaves them out of its own report).
bool audioLayerRecording(const App& a);
bool audioTakesCommitted(App& a, const std::vector<ObjectId>& clips);
int lockedLayerTrack(const App& a);  // K-581: the locked track of the clip a layer take is for (-1: none); its takes stay on the playlist
bool audioLayerTakePending(const App& a);  // a take for an audio layer is being recorded or committed
// The punch range (song ticks) of an audio layer take: from the next pass of the clip on.
bool audioLayerPunch(const App& a, double& from, double& to);
// Merge layers into one: MIDI into the clip's pattern, audio into one new recording. One undo step.
bool mergeLayers(App& a, ObjectId clip);

// The controller ring: its first track column and scene row, and its size.
int ringTrack();
int ringScene();
int ringSize();

// The Pads actions a controller link (or a script) runs (RemoteAction::LaunchRingSlot ...).
void runAction(App& a, RemoteAction act, uint32_t arg);

// Dev ("pads" command): print the view's controls (as "sdlat" targets: pads.slot.<t>.<k>, pads.scene.<k>,
// pads.stop.<t>, pads.side.<t>.<A|B>, pads.xfade, pads.macro.<k>, pads.rec, pads.merge, pads.make, ...)
// and its state.
void devCommand(App& a, const std::vector<std::string>& args, int frame);
// A control drawn last frame by its dev name (main.cpp's "sdlat" falls back to it).
bool devRect(const std::string& name, float& x0, float& y0, float& x1, float& y1);
void devTarget(const std::string& name, float x0, float y0, float x1, float y1);  // (the Tracker page's controls)

}  // namespace gl::padsview
