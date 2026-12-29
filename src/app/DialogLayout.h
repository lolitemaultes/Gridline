// Gridline — J-54 dialog layout helpers: footers that never push a needless
// scrollbar onto their window, form label columns sized to their labels, and
// text that is fitted with an ellipsis (full text in a tooltip) instead of
// running into the next column. Depends only on Dear ImGui and Theme, so the
// layout tests (tests/test_dialog_layout.cpp) run it headless.
#pragma once
#include <cstdint>
#include <string>
#include "../../third_party/imgui/imgui.h"

struct ImGuiWindow;

namespace gl::ui {

// Height of what follows a scrolling child at the bottom of a dialog: two kS1
// spacers and `rows` rows of frame height (fields / buttons), with the item
// spacing between all of them (including the gap under the child). Reserve it
// with BeginChild(id, ImVec2(0, -DialogFooterHeight(rows))): the window then
// fits its content exactly and shows no scrollbar.
float DialogFooterHeight(int rows = 1);
// Dialog footer: kS1, hairline, kS1, then the cursor right-aligned for
// `buttonsWidth` px of buttons (one row; DialogFooterHeight(1) reserves it).
void DialogFooter(float buttonsWidth);
// K-112c: true for an item placed in the current window below its DialogFooter this frame (Live
// draws the footer's buttons as pills, as its dialogs do).
bool InDialogFooter();
// 0.7.8: `w` (its root) is a dialog drawn lately: one with a DialogFooter or a dialog body
// (plugin windows step aside from over it, PluginWindow.cpp).
bool IsDialogWindow(const ImGuiWindow* w);
// Width of `count` buttons of `width` px each, kS2 apart (for DialogFooter).
float ButtonRowWidth(int count, float width);

// Tallest a dialog may be: the work area between the top bar and the status bar.
float DialogMaxHeight();
// Room a dialog may take on screen (work area between the top bar and the
// status bar, less a kS2 margin all round).
ImVec2 DialogArea();
// `want` clamped to DialogArea() (0 components stay 0 = auto).
ImVec2 FitDialogSize(ImVec2 want);
// Before Begin(): centre the next dialog in the work area with size `want`
// clamped to the screen (`cond` for both), and cap its size at DialogArea()
// (pass the dialog's own minimum; it is clamped to the area too).
// K-849: a window the user can resize (`want` has both sizes, `cond` is Appearing) opens at the size the
// user last gave it instead of `want`, cut to the screen it opens on. A SetNextWindowSize(Always) after this wins.
void PlaceNextDialog(ImVec2 want, ImGuiCond cond = ImGuiCond_Appearing, ImVec2 minSize = ImVec2(0, 0));
// K-849: the sizes the user gave those windows, one "name=WxH" per line (kept in the settings, for every
// layout). Only a resize by the user is noted, never a size cut to a small screen.
const std::string& DialogSizes();
// The part of PlaceNextDialog that keeps the size, for a window that places itself: pass it to
// SetNextWindowSizeConstraints (with the room on screen as the largest size).
void KeepUserSize(ImGuiSizeCallbackData* data);
void SetDialogSizes(const std::string& text);
// Once a frame, between those sizes and the ones a window stores in its settings. `seen` belongs to that window: what
// it last read or stored (a host can hold several Gridlines, all with these sizes). A setting changed since then
// is taken over; true: the user gave a window a new size (and let go of it): store `seen`.
bool SyncDialogSizes(const std::string& stored, std::string& seen);
// Body of an auto-sizing dialog (ImGuiWindowFlags_AlwaysAutoResize): as large
// as its content, but never taller than leaves room for the footer
// (DialogFooterHeight(footerRows)) inside DialogMaxHeight(); beyond that the
// body scrolls and the footer buttons stay on screen. Always pair with
// EndDialogBody().
// The largest size ImGui will auto-fit a dialog window to (its screen's work size, less the safe
// area padding). DialogArea() and DialogMaxHeight() never exceed it.
ImVec2 DialogFitSize();
void BeginDialogBody(const char* id, int footerRows = 1);
// K-325: right after Begin of a dialog whose height follows its rows (no dialog body): keeps it
// centred, as PlaceNextDialog placed it, while its first frames find its height.
void SettleDialogCentred();
void EndDialogBody();
// K-677: keeps an auto-sizing window (or dialog body) at least `width` px of content wide. A section as wide as the
// room it finds ends at the widest row's own end otherwise, its frame on that row.
void HoldContentWidth(float width);
// K-442: the height a fixed scrolling list (a bordered child) of an auto-sizing dialog may take where
// it is about to be placed: `want`, or less so the dialog (the list, `after` px of rows below it,
// the footer of `footerRows`) still fits DialogArea(); never under `minH`. For a dialog with one
// long list, instead of a dialog body around it (a list scrolling inside a scrolling body).
float DialogListHeight(float want, float after = 0.0f, int footerRows = 1, float minH = 120.0f);

// J-91: floating windows (channel and plugin windows, dialogs) stay inside the
// work area between the top bar and the status bar. The clamp must move a
// window before it is laid out: moving it after Begin() (0.6.0) left its
// title bar where the drag put it and pushed only its content down, an empty
// band under the title bar while a window was dragged against the top
// (GitHub issue #1).
// The position of a window of `size` kept in [areaMin, areaMax]: fully
// inside, or while the user drags it only its title bar (80 x 32 px).
ImVec2 ClampWindowPos(ImVec2 pos, ImVec2 size, ImVec2 areaMin, ImVec2 areaMax, bool dragging);
// The work area of the main viewport (between the top bar and the status bar).
void WorkArea(ImVec2& areaMin, ImVec2& areaMax);
// Right after Begin(): the current window is clamped from now on, before each
// frame's layout (and at once on the frame it appears).
void TrackWindowInViewport();
// Right after ImGui::NewFrame(), before any Begin(): keeps the tracked windows and
// every floating panel or editor (the channel rack, the mixer or piano roll undocked,
// plugin editors, floating dock nodes) in the work area (J-114: not the detached ones,
// the OS moves those). J-117: an elastic boundary (core/WindowRubber.h): a window
// dragged past an edge follows with growing resistance and springs back inside once
// it is let go or the work area shrinks; one that just opened is placed at once.
// Popups, menus, tooltips and docked windows are never touched.
void ClampTrackedWindows();
// J-117: the boundary stretches and springs (Settings > Interface "Elastic edges",
// off under reduced motion) or is a hard edge. On by default.
void SetWindowRubber(bool elastic);
// J-114: right after Begin() of a window that never docks (a plugin or effect editor): it still
// gets the pop-out / dock-back title-bar button.
void MarkDetachable();
bool IsMarkedDetachable(const ImGuiWindow* w);

// Two-column form: the x (from the window's content start) where controls
// begin, so the widest label fits with `gap` to spare, never less than `minX`
// and never more than `maxX`. Labels wider than that are fitted by FormLabelFit.
float FormColumn(const char* const* labels, int count, float minX, float maxX, float gap = 12.0f);
// Dim form label fitted to end `gap` before column `x` (ellipsis + full-text
// tooltip when cut), then SameLine(x) so the control starts on the column.
void FormLabelFit(const char* label, float x, ImU32 col, float gap = 12.0f);
// K-475 A8b: called with each form label FormLabelFit draws (the accessibility tree's labelled field), nullptr = none.
void setFormLabelHook(void (*fn)(const char* label));
// K-112b: the Logic layout's forms. While set, FormLabelFit ends each label at the column
// (right-aligned), and every row of a section (BeginSection) starts at `column`, so a row without
// a label (a checkbox, a note) lines up with the controls. 0 turns it off.
void SetFormColumn(float column, bool indentRows = true);  // indentRows false: labels only
bool FormRowsIndented();
// K-112c (round 28): while set (Live's settings pages), a form label asked for the settings column
// (168) ends at `x` instead, so the values start about halfway across the page as the refs' settings
// do (427, 073, 428). 0 turns it off.
void SetSettingsColumn(float x);
float SettingsColumn(float x);  // `x`, or the Live settings column when `x` asks for the usual 168
float FormColumnIndent();  // the column while set, else 0
// Text fitted to `maxW` with an ellipsis; when cut, hovering shows the full
// text. Uses the frame-padding baseline when `framed`. Returns true when cut.
bool TextFit(const char* text, float maxW, ImU32 col, bool framed = false);
// TextFit for paths: the ellipsis goes in the middle, so the root and the last
// folders stay readable; when cut, hovering shows the whole path.
bool PathFit(const char* text, float maxW, ImU32 col, bool framed = false);
// K-677: the text PathFit shows. A path loses whole folders in the middle ("/home/you/…/Kick"); a name is cut only when
// the last one alone does not fit. A web address keeps its site; a text that is no path is cut in the middle.
std::string FitPath(const std::string& text, float maxW);

}  // namespace gl::ui
