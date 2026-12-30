// Gridline — automation editing UI (J-5): the automation clip editor window
// (points, tension, curve modes, selection, clipboard, tools, LFO tool, shapes
// library, target picker), creating automation from any control, automation
// recording, and the pattern-automation lane of the piano roll.
#pragma once
#include <functional>
#include <string>
#include "../../third_party/imgui/imgui.h"
#include "../core/Params.h"
#include "AutomationLane.h"

namespace gl {

class App;

// ---- automation clip editor window --------------------------------------------
// Per frame from the main loop (draws nothing while closed).
void drawAutomationEditor(App& a);
// Opens the editor on an automation clip. `placement` (a playlist clip of it)
// puts the view in song time with the target's other clips as ghosts.
void openAutomationEditor(App& a, ObjectId automation, ObjectId placement = kNoId);
void closeAutomationEditor();  // K-112 (dev): the layout inventory closes it again
// J-173: opens the editor on the automation clip of `target` inside a pattern
// (does nothing when the pattern has none).
void openPatternAutomation(App& a, ObjectId pattern, ParamId target);
// What the editor shows (false while closed): a playlist automation clip
// (`automation`; pattern kNoId) or a pattern's clip (pattern, target).
bool automationEditorTarget(ObjectId* automation, ObjectId* pattern, ParamId* target);
// Dev check (--dev-input "autoedit"): the view as drawn last frame: scroll (px), zoom (px per
// tick), and the time scroller's thumb (x span) at height barY.
// K-202: also the value area's top and bottom (gridY0 / gridY1: values 1 and 0), the draw-curve
// chooser's rect and the curve the Draw tool writes (an AutoShape).
struct AutomationEditorView {
  float scrollX = 0, pxPerTick = 0, thumb0 = 0, thumb1 = 0, barY = 0, gridX0 = 0, gridX1 = 0;
  float gridY0 = 0, gridY1 = 0, chipX0 = 0, chipY0 = 0, chipX1 = 0, chipY1 = 0;
  int drawShape = 0;
};
// K-202: the points of the clip the editor shows ("pos:value:shape", "*" when selected).
std::string automationEditorPointsDump(App& a);
const AutomationEditorView& automationEditorView();
// Development (screenshots): 1 = the editor on a demo clip, 2 = with the LFO
// tool, 3 = a pattern-automation lane in the piano roll (--show autoedit /
// autolfo / autolane).
void devAutomationEditor(App& a, int mode);

// ---- creating automation --------------------------------------------------------
// New automation clip for a parameter: starts at the current value, is placed
// at the playback position (or over the playlist time selection) on a free
// track, and opens in the editor. Returns the AutomationClip id.
// K-112c: `newLane`: on a playlist track of its own below every used one (named after the control
// when it has no name), never beside the control's other clips.
ObjectId createAutomationClip(App& a, ParamId pid, bool newLane = false);
// J-173: new automation clip for a parameter inside a pattern (kNoId: the
// current one): over the pattern's length at the current value, opened in the
// editor. A pattern holds one clip per control: an existing one just opens.
// False when there is no such pattern or parameter.
bool createPatternAutomationClip(App& a, ParamId pid, ObjectId pattern = kNoId);
// Shows the parameter's pattern-automation lane of the current pattern in the
// piano roll (created at the current value when missing).
void editPatternEvents(App& a, ParamId pid);
// The same lane without opening the piano roll (the channel rack's graph editor
// shows it there): created at the current value when missing, and kept in the
// rack's automation rows. False when the current pattern or the parameter is
// missing.
bool ensurePatternEvents(App& a, ParamId pid);
// Knob / control context-menu section: create clip, edit clips, edit events,
// start the song from this value.
void automationMenuItems(App& a, ParamId pid);

// ---- recording -------------------------------------------------------------------
// The automation arm (checkpoint 59, N58-01: one switch: Options > Record automation, the record
// menu's "Automation" filter and Clips' control-bar arm). While a recording runs (the record button
// with the transport running; in Clips Arrangement record or Session record), moving a control writes
// automation (song mode: into the clip under the playhead, or a new clip; pattern mode: the current
// pattern's lane; Clips: the Arrangement, or the recording clip). Each gesture becomes one thinned
// undo step. bindAutomationArm: the arm is App::recOptions.automation (kept with the settings).
bool& automationRecording();
void bindAutomationArm(bool* arm);
// N58-01: in Clips, while recording with the arm on, the automation recorder takes every move (a linked
// controller's too: the MIDI recorder then leaves it alone). automationFromController: set around a
// linked controller's own setParam (its code records it with the event's time).
bool automationCapturing(const App& a);
bool& automationFromController();
// While true, parameter changes are not recorded as automation (an instrument records them
// its own way, J-159).
bool& automationRecordHold();
// R06-11: a take is writing this parameter now (its control shows the value written, not the curve).
bool automationTakeActive(ParamId pid);
// Checkpoint 60 (N59-03): Clips' Arrangement takes still waiting for the launches to be written.
bool automationTakesPending();
// Checkpoint 60 (N59-01): the hand override. A move of an automated control while the song plays and
// no take writes it holds the parameter at the control's value (the live engine only: renders follow
// the automation). Per-session UI state: never an edit, never saved or shared. Clips keeps it until
// reenableAutomation (its control-bar button, Options > Re-enable automation); Studio and Tracker end
// it on stop too; Smooth when the control is let go. See AutomationEditor.cpp.
bool automationOverridden(ParamId pid);
int automationOverrideCount();
void reenableAutomation(App& a);

// ---- piano roll: pattern automation lane: AutomationLane.h (K-171) ----

}  // namespace gl
