// Gridline — c080 notes: the rich page editor of the Notes plugin and the Logic layout's project /
// track notes. It edits note text (core/NoteText.h) in place: marks are hidden, the page shows
// headings, lists, checkboxes, highlights, links and reference chips, and every edit is a small
// change to the source text, so storage, undo and collab only ever see text.
//
//   noteedit::State st;                       // one per page view (keep it across frames)
//   st.src = text;                            // the owner keeps it in sync (setSource)
//   if (noteedit::page("##p", st, p0, size, style, host)) commit(st.src, st.editLabel, st.burst);
//
// Keyboard: while the page has the keyboard it asks for text input (io.WantTextInput), so the
// app's shortcuts yield; characters come from ImGui's input queue (IME commits, dead keys).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "../../third_party/imgui/imgui.h"
#include "../core/NoteText.h"

namespace gl::noteedit {

namespace nt = gl::notetext;

// How a reference chip looks now (the host resolves it against the song each frame).
struct ChipView {
  std::string label;    // live name ("" keeps the stored label)
  ImU32 colour = 0;     // the item's colour (0: the kind's theme role)
  bool gone = false;    // the target was deleted (struck, last name)
  std::string tip;      // hover text
};

// What a drag over the page would drop (Host::drop).
struct DropInfo {
  bool show = false;            // something droppable is over the page: show the drop caret
  bool deliver = false;         // released: insert `refs` at the drop caret
  std::vector<nt::Ref> refs;    // the references to insert (deliver), or the one shown (show)
  std::string text;             // plain text to insert instead (names that are no reference)
};

struct Host {
  std::function<ChipView(const nt::Ref&)> chip;                 // optional
  std::function<void(const nt::Ref&, int clicks)> open;        // chip / link / time stamp clicked
  std::function<void(bool redo)> undo;                          // Cmd+Z / Cmd+Shift+Z while typing
  std::function<void(const std::string& hint)> hint;            // status bar text
  std::function<nt::Ref()> timeNow;                              // a time stamp at the song position (Time kind)
  // The references a mention picker offers for a filter (tracks / channels, patterns, markers ...).
  std::function<std::vector<nt::Ref>(const std::string& filter)> mentions;
  // A reference about to be inserted (mention, drop): items that get their id on first use get it here.
  std::function<nt::Ref(const nt::Ref&)> materialize;
  // Drags over the page (p0..p1 on screen); `target`: the page is the ImGui drop target this frame.
  std::function<DropInfo(ImVec2 p0, ImVec2 p1, bool target)> drop;
};

struct Style {
  float k = 1.0f;  // logical px -> screen px
  ImFont* regular = nullptr;
  ImFont* bold = nullptr;
  ImFont* mono = nullptr;
  ImFont* italic = nullptr;  // null: italic is drawn sheared
  float body = 13.0f;        // body text size (logical px)
  bool readOnly = false;
  float padX = 16.0f, padY = 12.0f;  // text inset inside the page (logical px)
  const char* placeholder = nullptr;  // drawn on an empty page
};

struct LCell {
  float x = 0, w = 0;
  int row = 0;
};
struct LRow {
  float y = 0, h = 0, base = 0;
  int c0 = 0, c1 = 0;  // cells [c0, c1)
};
struct LLine {
  float y = 0, h = 0;
  float x0 = 0;  // where the text starts (after the list marker column)
  std::vector<LCell> cells;
  std::vector<LRow> rows;
};
struct Layout {
  std::vector<LLine> lines;
  float height = 0;
  uint64_t key = 0;
};

struct State {
  std::string src;          // the page text (owner keeps it in sync)
  nt::Doc doc;              // parse of src (kept by the widget)
  std::string docSrc;       // what `doc` was parsed from
  nt::Pos caret, anchor;    // anchor == caret: no selection
  float wantX = -1;         // remembered x for Up / Down
  bool focused = false;
  bool dragging = false;    // selecting with the mouse
  float scroll = 0;         // px, top of the view in the layout
  bool scrollToCaret = false;
  int autoLine = -1;        // the line just auto-formatted ("- " became a bullet): Backspace gives the literal back
  int clickCount = 0;
  double lastClickT = -1;
  ImVec2 lastClickPos{0, 0};
  int pressRef = -1;        // a chip pressed (opens on release without a drag)
  bool keepFocus = false;   // the host's toolbar / menus are in use: a click outside keeps the keyboard
  bool focusRequest = false;
  // output of the last frame
  bool changed = false;
  std::string editLabel;    // "Type in notes", "Delete in notes", ...
  uint64_t burst = 0;       // undo burst id: edits with the same id merge into one undo step
  double lastEditT = -1;
  int lastEditKind = 0;
  Layout layout;
  float viewH = 0;
  ImVec2 caretScreen{0, 0};
  float caretH = 0;
  // tools (c)
  nt::Hl lastHl = nt::Hl::Amber;   // the highlight button's colour
  int menu = 0;                    // 0 none, 1 insert menu, 2 mention picker, 3 link editor
  bool menuFromTyping = false;     // opened by a typed "/" or "@" (the typed text is removed on choose)
  nt::Pos menuAt;                  // where the typed "/" / "@" is
  int menuSel = 0;
  char linkUrl[1024] = {}, linkLabel[256] = {};
  bool linkFocus = false;
  ImVec2 pageMin{0, 0}, pageMax{0, 0};
  // link popover (d): the link under the pointer or the caret, its cells and where to show the card
  int linkPop = -1, linkPopLine = 0, linkPopC0 = 0, linkPopC1 = 0;
  double linkPopT = -1.0;  // when it was last pointed at (the card stays a moment so the pointer can reach it)
  bool linkPopByCaret = false;
  bool linkEditing = false;  // the link editor edits an existing link (its button says Save)
  ImVec2 linkPopAt{0, 0};
  // drag and drop (e): the drop caret while something droppable is over the page
  bool dropShow = false;
  nt::Pos dropAt;
};

// A task box at q0 (top-left), 14 px square at scale k: filled with a tick when done, `lit` outlines it hot.
void drawCheckbox(ImDrawList* dl, ImVec2 q0, float k, bool checked, bool lit);

// One command table for the toolbar, menus and keys (keymap ids "notes.<name>").
enum class Cmd { Bold, Italic, Strike, Code, Highlight, Link, Mention, Time, Text, Heading, Subheading, Bullets, Numbered, Checklist,
                 Divider, CodeBlock, Tick, Clear, Insert };
bool run(State& st, Cmd c, const Host& h);
bool isOn(const State& st, Cmd c);        // the caret / selection already has it (toolbar readout)
const char* cmdKeyId(Cmd c);              // "notes.bold" ...
// The 26 px toolbar row over the page: Text ▾ · B I S · lists · highlight ▾ · link, mention, time · Insert.
void toolbar(State& st, ImVec2 p0, ImVec2 p1, const Style& s, const Host& h);
// Menus and the floating format bar; call after page() each frame.
void overlays(State& st, const Style& s, const Host& h);

// Replaces the page text from outside (a page switch, an undo, a collaborator's edit). Keeps the
// caret where it can.
void setSource(State& st, const std::string& src);
// Draws and edits the page in [p0, p0 + size). True when st.src changed this frame.
bool page(const char* id, State& st, ImVec2 p0, ImVec2 size, const Style& s, const Host& h);
// Applies an edit made by the host (toolbar, menus): new source and caret, one undo step.
void apply(State& st, const nt::Edit& e, const char* label);
void applySrc(State& st, const std::string& src, const char* label);
// Selection in order (a <= b).
void selection(const State& st, nt::Pos& a, nt::Pos& b);
bool hasSelection(const State& st);
// Inserts text / a reference at the caret (replacing the selection).
void insert(State& st, const std::string& text, const char* label);
void insertRef(State& st, const nt::Ref& r, const char* label);
// The page-local hit test for a drop: the position under a screen point (for the drop caret).
nt::Pos posAt(const State& st, ImVec2 screen, ImVec2 p0, const Style& s);
// The screen rect of a caret position (x, y top, height), for drawing a drop caret.
ImVec4 caretRect(const State& st, nt::Pos p, ImVec2 p0, const Style& s);
void focus(State& st);

}  // namespace gl::noteedit
