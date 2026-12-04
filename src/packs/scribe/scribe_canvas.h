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
  std::function<void(bool on)> setBypass;
  std::function<void(bool bends)> exportMidi;  // bends: with the sung line as pitch bend
  std::function<void()> bounce;  // the clip plays the edited take as a file (clips only; empty: no button)
  // Source seconds <-> song ticks (the ruler, the playhead, the chord track).
  std::function<double(double sec)> tickOfSec;
  std::function<double(double tick)> secOfTick;
};

// Draws the whole editor in `size` at the cursor.
void drawCanvas(App& a, CanvasHost& h, ImVec2 size);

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

}  // namespace gl::packs::scribe
