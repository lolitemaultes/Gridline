// Gridline — K-477 H3: Fit to chords. A small popover (three modes on one segmented control, the
// reused-pattern question when it applies, Fit and Cancel) that moves the chosen notes onto the song's
// chord lane as one undo step (ops::fitPattern). Opened from the piano roll's Edit menu, the Tracker's
// block menu and the command palette (piano.fitToChords). Keyboard: Tab / Shift+Tab move between the
// controls, Left / Right change a choice, Enter fits, Esc cancels. Element paths: fitToChords/...
#pragma once
#include <map>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/Types.h"

namespace gl {
class App;

namespace fitui {

// The notes a fit acts on: a pattern, its channels (empty: every channel with notes) and per channel the
// selected notes (missing: all of that channel's notes).
struct Target {
  ObjectId pattern = kNoId;
  std::vector<ObjectId> channels;
  std::map<ObjectId, std::vector<bool>> sel;
  ObjectId fromClip = kNoId;
  bool shownList = false;  // FitRequest::shownList (the piano roll's list)
};

// Whether the song has chords (the menu rows are disabled without them).
bool available(const App& a);
// The hint of a disabled menu row: why it cannot be used.
const char* unavailableHint();
// The piano roll's target: the current pattern and channel, the selected notes (none: all).
Target pianoTarget(const App& a);
// Opens the popover for `t` (shown from the next frame on, wherever it was asked from).
void open(App& a, const Target& t);
// A menu row's hint: `english` when it can be used, else why not (shown on the disabled row too).
void rowHint(App& a, bool ok, const char* english);
// The piano roll's menu row ("Fit to chords...", disabled with its reason without chords).
void pianoMenuItem(App& a);
// Draws the popover (once a frame, from the frame's windows).
void draw(App& a);
// Dev: the Tracker block menu's window last drawn (for exact crops in the shots).
void devNoteMenuRect(ImVec2 pos, ImVec2 size);
// Dev: state ("fitchords" dev input): open, mode, focus, question shown, last result.
std::string devReport(const App& a);

}  // namespace fitui
}  // namespace gl
