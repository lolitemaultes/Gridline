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
// Every frame: the service's tick (analysis results written back, takes swapped in) and the windows.
void drawWindows(App& a);
bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);  // "scribe state"
bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path);

}  // namespace gl::packs::scribe
