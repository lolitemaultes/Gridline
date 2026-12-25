// Gridline - "scribe" pack, interface side: the clip link's menu rows and window, the service tick.
#pragma once
#include <string>
#include <vector>
#include "../../core/Types.h"

namespace gl {
class App;
struct PluginTarget;
}

namespace gl::packs::scribe {

// The audio clip menu's Scribe rows (every layout): "Edit notes" and the "Note edits" submenu (bypass,
// bounce, remove, MIDI export, send to Scribe). True when an edit replaced the song (the caller's
// pointers into it are stale).
bool clipMenuItems(App& a, ObjectId clip);
// Opens the Scribe window of a clip (making its link first when it has none). True when it made one.
bool editClipNotes(App& a, ObjectId clip);
// "Bounce edits": the clip plays its take as a new channel's file; the link goes. One undo step.
bool bounceClipEdits(App& a, ObjectId clip);
// "Send to Scribe": a new Scribe instrument with the clip's audio and notes, in time with the clip
// (which is muted). One undo step.
bool sendClipToScribe(App& a, ObjectId clip);
// 0.8.0 (phase C): a playlist audio clip dragged onto a Scribe: its audio with the clip's trims, fades, gain, start
// beat and notes (a clip that is stretched, pitched, reversed, looped or warped is consolidated to a file first),
// into Scribe channel `scribe` (kNoId: a new Scribe at channel index `insertAt`, < 0 at the end). The clip is
// muted, as Send to Scribe does. One undo step (or part of the caller's group). The Scribe's id, kNoId if none.
ObjectId clipIntoScribe(App& a, ObjectId clip, ObjectId scribe, int insertAt);
// The Scribe instrument whose editor is under screen point (x, y) (drawn last frame, nothing in front), or kNoId.
ObjectId windowAt(const App& a, float x, float y);
// Every frame: the service's tick (analysis results written back, takes swapped in) and the windows.
void drawWindows(App& a);
bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);  // "scribe state"
bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path);
// 0.8.0, audio dropped on a Scribe (its window or its channel row). A drop replaces its audio (one undo step;
// its notes are found afresh). On a Scribe with note edits the drop also offers a new Scribe instead, while
// hovering: dropOffersNew says whether channel `channel` is such a Scribe; newScribeBelow makes a Scribe
// channel right below it playing `path` (its notes found), part of the caller's undo step.
bool dropOffersNew(const App& a, ObjectId channel);
ObjectId newScribeBelow(App& a, ObjectId channel, const std::string& path);
// Phase B: a new Scribe playing `path` beside Scribe `beside` (its mixer track and display group) at channel index
// `insertAt` (< 0: right below it); `open` selects it and opens its window. Part of the caller's undo step.
ObjectId newScribeAt(App& a, ObjectId beside, const std::string& path, int insertAt, bool open);
// The hover text of such a drop ("Drop to ..."): `file` the first file, `more` the files after it (each a new
// Scribe below), `makeNew` the hover's "New Scribe" side. refusedLabel: why a file or a folder is refused.
std::string dropLabel(const App& a, ObjectId channel, const std::string& file, bool makeNew, int more = 0);
std::string refusedLabel(const std::string& file, bool folder);
// The drop zones' labels: `files` dropped, `edits` the Scribe has note edits (two sides: replace | new).
std::string dropZoneText(bool makeNew, int files = 1, bool edits = true);

// 0.8.0, recording into Scribe (phase D). The Playback card's Record: arms the mixer track the Scribe plays on
// (a free one when it plays on the master; one undo step); when recording stops the newest take on that track
// loads into it (the take clips stay on the playlist, muted). The record filter's "Audio, then edit notes": each
// recorded take gets its notes (the clip link) and the last one opens. afterRecord: called by the recorder with
// the committed clips, folded into the recording's undo step.
bool recordArmed(const App& a, ObjectId channel);
bool setRecord(App& a, ObjectId channel, bool on);
void recordFilterItem(App& a);
bool recordThenEditNotes();
void setRecordThenEditNotes(bool on);
void afterRecord(App& a, const std::vector<ObjectId>& clips);
// 0.8.0, what the take becomes (phase E): each one undo step with a notice (scribe_take.h does the work).
bool exportTakeAudio(App& a, ObjectId channel);  // opens the file dialog
bool renderTakeInPlace(App& a, ObjectId channel);
bool placeTakeOnPlaylist(App& a, ObjectId channel);
bool notesToPattern(App& a, ObjectId channel);
void takeMenuItems(App& a, ObjectId channel);  // the four as menu rows
std::string dragTakeFile(App& a, ObjectId channel);  // the take written to Rendered, for a drag out ("": none)

}  // namespace gl::packs::scribe
