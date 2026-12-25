// Gridline - K-475 A4: the keyboard model in the interface.
//
// At rest nothing changes: every single-key shortcut keeps its job. Ctrl+F6 / Ctrl+Shift+F6 (Cmd on macOS;
// commands a11y.nextPane / a11y.previousPane, rebindable) move between panes in the layout's order
// (core/A11yFocus.h paneRank) and switch control focus on: the pane gets a 2 px outline in the focus colour,
// Tab / Shift+Tab walk its controls in reading order (a11y::focusOrder), Space or Enter presses the focused
// control, arrows / Page Up / Page Down / Home / End / Delete adjust a focused knob or fader, Shift+F10 or the
// Menu key opens its menu. Esc or a mouse click ends control focus. While it is on, the keys it uses run no
// command (Stage's Tab, the piano roll's arrows, Space play) and ImGui's keyboard navigation is on; while it
// is off ImGui's keyboard navigation stays off as before. Nothing is saved or synced.
//
// K-637: in a dialog (modal, or a window Esc closes) Tab alone starts control focus. A dialog that opens while a control
// has the focus takes it; a modal one keeps it (Ctrl+F6 stays inside). Closed, it gives it back to where it was. Enter
// on a focused control there is that control's alone, never the default button's too.
#pragma once
#include "../../third_party/imgui/imgui.h"
#include <string>
#include "../core/A11yGrid.h"
#include "../core/A11yPoints.h"
#include "../core/Keymap.h"

namespace gl::theme {
struct KnobSeat;  // Theme.h
}

struct ImGuiWindow;

namespace gl {
class App;
}

namespace gl::a11ykeys {

// Once per frame right after ImGui::NewFrame (pane keys, Tab, Esc, clicks) and at the end of the frame
// (the outlines; the controls drawn this frame become next frame's focus order).
void beginFrame(App& a);
void claimPress();  // K-475: right after it: the Enter that presses the focused control is used up
void endFrame();

bool controlFocus();  // control focus is on
// K-475 A9: right before the status bar draws: with a11y.keyHints, the hint bar names the focused control's keys.
void hintBar(App& a);
// K-637: this frame's hint is that one (it loses whole parts when the bar is too narrow, never the end of a word); in
// `modal`, the window it is for when that is a modal dialog, over whose dimming the hint stays bright (null: none).
bool hintIsKeys(const ImGuiWindow** modal = nullptr);
// K-475: the window being drawn, a plain one, is a place of its own while it shows, like a dialog: the focus goes into it when it
// opens and back when it closes. `locks`: nothing else can be reached (it covers everything, as a modal dialog); else it is one
// stop of Ctrl+F6, just before `leads`, the window it points at. Every frame, after its Begin().
void overlay(bool locks, const ImGuiWindow* leads = nullptr);
// The control just drawn is where the focus starts in that window, also when the one that had it is gone from the page.
void firstStop();
// The next control drawn is where the focus starts when this dialog opens by keyboard (else its first one is): the button
// that keeps things, in a question that can lose them.
void startHere();
void holdOverlay();  // it brings up a window now, which is not to take the keys from it
bool hintDev();  // (--dev-input "a11y hintline": the bar prints what it shows of it and its room, once)
// The keys control focus uses itself: no command runs on them while it is on (Keys.cpp).
bool takes(const keys::Chord& c);

// A knob, fader or slider `item` (its ImGui id) asks for its keys: true when one moved it; `norm` is its
// normalised value now and receives the new one. `fine` is one step in normalised terms (<= 0: 1/100),
// `defNorm` its default. `commit` is set when the gesture ends (the key released: one undo step).
bool stepKeys(ImGuiID item, double norm, double fine, double defNorm, double* out, bool* commit);

// K-475 A5: a grid editor's canvas (the piano roll's notes, the playlist's arrangement) asks for its keys while it
// has keyboard focus: arrows move its cursor, Shift+Left/Right shorten / lengthen, Ctrl/Cmd+arrows move (with
// Shift and Up/Down: an octave), Enter places or selects, Delete / Backspace removes. `spacePlays`: Space stays
// play and stop here. The canvas becomes a focus stop (Tab reaches it) even though it fills its pane.
struct GridInput {
  bool focused = false;  // the canvas has keyboard focus (draw its cursor)
  bool has = false;      // a key for it this frame
  a11y::GridKey key = a11y::GridKey::Left;
};
GridInput gridKeys(ImGuiID item, ImVec2 mn, ImVec2 mx, bool spacePlays);
// K-475: a graph's points (app/A11yGraphUi.h). As gridKeys, with Insert, Home and End, and Esc while a point is `moving`.
struct GraphInput {
  bool focused = false, has = false, fine = false;
  bool held = false;  // an arrow is down
  a11y::PointKey key = a11y::PointKey::Left;
};
GraphInput graphKeys(ImGuiID item, ImVec2 mn, ImVec2 mx, bool moving);
// The focused graph's chosen point: its words for the hint bar and, with `ring`, where endFrame rings it.
void showPoint(const std::string& words, ImVec2 at, bool ring, bool moving, int points, bool resizes);  // resizes: points can be added and removed
void keepPoint(bool moving);  // as it was shown last, for a frame in which the points change
// K-637: the control just drawn is a row of a list that moves its choice with Up and Down itself (the file dialog's): the
// arrows are the list's, which brings the focus along (focusRemote). True while the row has keyboard focus.
bool noteRow(ImGuiID item);
// What the focused grid's cursor is on (a11y::describeNote / describeClip), for the dev checks and the
// accessibility tree (A6); "" when no grid has focus.
void setGridSummary(const std::string& s);
const std::string& gridSummary();

// The control just drawn (`item`) is a knob, fader or slider (the keys adjust it): for the dev checks and,
// later, the accessibility tree's roles.
void noteKnob(ImGuiID item);
void noteFace(ImVec2 centre, float radius);  // the round knob face just drawn: how far its value ring reaches (the focus ring keeps clear of it)
void afterRows(ImGuiID item);  // the item just drawn is pinned over its panel's rows: Tab comes to it after them
// The item just drawn is asked for its menu: a right click on it, or Shift+F10 or the Menu key while it has the focus. For
// controls that open their menu themselves (ImGui's own BeginPopupContextItem knows the keys already).
bool menuAsked();
void drop(ImGuiID item);  // the item just drawn is no stop (a11ytree::mouseOnly)
// The knob just drawn has a flat face (KnobKinds.h): where a small one has no room for a focus ring, its cap shows the focus.
void noteFlatKnob(ImGuiID item, ImVec2 c, float radius, float norm, const char* icon, const theme::KnobSeat& seat);

// K-475 A7b: a screen reader's requests, from host/a11y at frame start (the interface thread).
// focusRemote: control focus on `item` (drawn in `window`, under the top-level `root`, at mn..mx), as Tab would reach it.
void focusRemote(ImGuiID item, ImGuiID window, ImGuiID root, ImVec2 mn, ImVec2 mx);
// A step or a value for a knob or fader: the control takes it when it is next drawn (takeRemote), through the same
// path as its keys (one undo step each). Requests no control takes within a few frames are dropped.
enum class Remote : uint8_t { None, Increment, Decrement, SetValue, Press };  // Press (K-475 sweep): a grid's Enter at its cursor
void queueRemote(ImGuiID item, Remote kind, double value);
struct RemoteRequest {
  Remote kind = Remote::None;
  double value = 0;  // SetValue: in the control's own units (as the tree's range and value)
};
RemoteRequest takeRemote(ImGuiID item);

// Dev and tests: the focused pane's stable window name and the focused item ("" / 0 when off).
const char* paneName();
ImGuiID focusedItem();
// K-631: the controls drawn from here on belong to part `n` (1..) of their page, a card of a row: the parts are read one
// after the other, each whole, after what is in none (0: back to that). `reach`: they are stops also while the page has
// moved them out of view; the page brings a focused one in itself (focusedRect).
void part(int n, bool reach = false);
int partLayer();  // as a11y::FocusItem::layer
// K-631: where it was drawn last, and in which window; false when nothing has the focus or it was not drawn. A page that
// moves its content itself brings a newly focused control into view with it.
bool focusedRect(ImVec2* mn, ImVec2* mx, ImGuiID* window, int* partOf = nullptr);
ImGuiID focusedPane();  // K-475 A7b: the focused pane's top-level window (0 when off)
// Dev-input "a11y": next | prev | tab | backtab | esc | tabknob | tabgrid | focushover | log | windows | items | grid | state
// (prints A11Y_STATE on=<0|1> pane=<name> item=<id>; log prints A11Y_STEP lines for key steps).
bool devCommand(App& a, const char* arg, int n = 0);

}  // namespace gl::a11ykeys
