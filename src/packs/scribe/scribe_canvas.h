// Gridline - "scribe" pack: the note canvas (K-84 phase 6), the one editor every Scribe owner shows:
// the clip window ("Edit notes" on an audio clip, every layout) and the gl.scribe plugin editor.
//
// Direction A of the plan (analysis/reports/k084-scribe/PLAN.md): a full-bleed pitch canvas with a
// vertical tool strip, one header row (title, Edited / Original, undo, MIDI) and one row for the scale,
// the snap and "Correct to scale"; a card beside the selected note holds its controls. Calm at rest
// (quiet grey notes, faint curves), detail on point and select. Every edit goes through the model ops
// (engine/pitch/ScribeOps.h) as one undo step; drags fold into one. Tracker styling in the Tracker
// layout only. All sizes are logical pixels (the interface scale is applied by the frame).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "../../../third_party/imgui/imgui.h"
#include "../../core/Types.h"
#include "../../engine/Sample.h"
#include "../../engine/pitch/ScribeLink.h"
#include "../../engine/pitch/ScribeOps.h"

namespace gl {
class App;
}

namespace gl::packs::scribe {

// What the canvas edits and how (built by the clip window and the plugin editor each frame).
struct CanvasHost {
  std::string key;     // the view's state key ("clip:70", "chan:12"): zoom, scroll, tool, selection
  std::string owner;   // the service owner (link::clipOwner / pluginOwner)
  ObjectId object = kNoId;  // the clip or the channel (collaborators' selection)
  bool isClip = true;
  std::string title;        // the clip's or channel's name
  SamplePtr source;         // the decoded audio (null while it loads)
  pitch::scribe::Model model;
  bool parsed = false;
  bool bypass = false;
  pitch::link::Status status;
  // One undo step: `fn` changes the model (false: nothing to change). A non-zero mergeKey folds a drag.
  std::function<bool(const char* label, const std::function<bool(pitch::scribe::Model&)>& fn, uint64_t mergeKey)> edit;
  // The model as the last `edit` of this frame left it: the canvas draws it this frame (swapped in once the
  // pointer's edits are made, before the notes are drawn), so an edit never shows a frame late.
  pitch::scribe::Model made;
  bool hasMade = false;
  std::function<void(bool on)> setBypass;
  std::function<void(bool bends)> exportMidi;  // bends: with the sung line as pitch bend
  std::function<void()> bounce;  // the clip plays the edited take as a file (clips only; empty: no button)
  // 0.8.0: the edited take as a file for a drag out of the header (to the playlist, a sampler, a file manager);
  // "" when there is none. Empty: the header drags nothing.
  std::function<std::string()> dragFile;
  // Source seconds <-> song ticks (the ruler, the playhead, the chord track).
  std::function<double(double sec)> tickOfSec;
  std::function<double(double tick)> secOfTick;
};

// Draws the whole editor in `size` at the cursor.
void drawCanvas(App& a, CanvasHost& h, ImVec2 size);

// 0.8.0: the editor top's controls (the source strip of the plugin editor uses them too): one row height (kRow,
// 24 px), the canvas's own widgets, theme roles. Captions are English (translated inside).
namespace tb {
constexpr float kRow = 24;
float textW(const char* s);
float buttonW(const char* label, int dot = 0);
// dot: 0 none, 1 an LED (off), 2 an LED (on), 3 the record dot
bool button(App& a, const char* id, const char* label, ImVec2 p, float w, bool on = false, const char* hint = nullptr, bool enabled = true, int dot = 0);
bool icon(App& a, const char* id, const char* svg, ImVec2 p, bool on, const char* hint, bool enabled = true, const char* label = nullptr);
// A field (a sunken box with its text; a chevron when it opens a menu). `lead` leaves room left of the text.
bool field(App& a, const char* id, const char* text, ImVec2 p, float w, const char* hint, bool chevron, bool mono = false, bool enabled = true,
           float lead = 0, const char* atName = nullptr);  // atName: the name the dev "atitem" finds it by (default: its text)
void label(ImVec2 p, const char* text);
void divider(ImVec2 p);
// The next menu (BeginPopup) opens under the last item (its right edge on the item's with alignRight).
void menuUnder(bool alignRight = false);
}  // namespace tb

// ---- dev and tests (--dev-input "scribe ...") ----
// Lines about the open views (tool, snap, selection, notes as drawn). Returns true when `args` was a
// canvas command: "aim <note> <semitones>" (a labelled point "scribe aim" at that note's centre moved
// by that many semitones, for "atitem"), "tool <name>", "snap <off|scale|semitone|chord>",
// "select <note>...", "view deleted on|off", "notes" (the model's notes), "canvas" (geometry).
bool canvasDevCommand(App& a, const std::vector<std::string>& args);
// The site the ids of notes made here are minted with (the collab site, else this run's own).
uint64_t localSite(App& a);
// Selection of a view (note ids) and of its peers (collab presence).
std::vector<std::string> selection(const std::string& viewKey);
// The views drawn in the last frames (keys).
std::vector<std::string> openViews();
// (dev) how many times a clip's notes were read from their saved text (the per-frame cost while editing)
int devParseCount();

}  // namespace gl::packs::scribe
