// Gridline — a small code pane for scripts (Note Script): monospace text with colours from the caller's own
// tokenizer, a gutter with line numbers and error dots, squiggles under error ranges (message on hover),
// completion and signature help from the caller's symbol table, snippets, auto-indent and a context menu.
// Like the Notes page editor (NoteEdit.h) it takes characters from ImGui's input queue (IME commits, dead
// keys) and asks for text input while it has the keyboard, so the app's shortcuts yield; every edit is a
// change to the source text, so undo, the project file and collab merges only ever see text.
//
//   codeedit::State st;                        // one per pane (keep it across frames)
//   codeedit::setSource(st, text);             // the owner keeps it in sync
//   if (codeedit::pane("##code", st, p0, size, style, host)) ... st.src changed this frame
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "../../third_party/imgui/imgui.h"

namespace gl::codeedit {

// A coloured run of one line (byte offsets in the line).
struct Span {
  int start = 0, len = 0;
  ImU32 col = 0;
};
// An error or warning: line 1-based, col 1-based (bytes), len bytes.
struct Mark {
  int line = 1, col = 1, len = 1;
  std::string msg;
  bool warning = false;
};
// A completion row: `insert` replaces the word before the caret; a '$' in it marks where the caret goes.
struct Completion {
  std::string label, insert, detail;
};

struct Host {
  std::function<void(const std::string& line, std::vector<Span>& out)> colour;
  // Rows for the word being typed (`word`: letters, digits, '_' and '.' before the caret).
  std::function<std::vector<Completion>(const std::string& word)> complete;
  // Tab after a word: a template for it ("" when none); '$' marks the caret.
  std::function<std::string(const std::string& word)> snippet;
  // The signature of the call the caret is inside ("" when none): `name` is the function's name.
  std::function<std::string(const std::string& name, int argIndex)> signature;
  // True when a line opens a block (Enter indents the next line one step more).
  std::function<bool(const std::string& line)> opensBlock;
  std::function<void(bool redo)> undo;
  std::function<void(const std::string& hint)> hint;
};

struct Style {
  float k = 1.0f;           // logical px -> screen px
  ImFont* mono = nullptr;
  float size = 12.0f;       // text size (logical px)
  float lineH = 18.0f;      // line height (logical px)
  int indent = 2;           // spaces per indent step
  bool readOnly = false;
  const char* placeholder = nullptr;
};

struct State {
  std::string src;
  int caret = 0, anchor = 0;   // byte offsets; anchor == caret: no selection
  float wantX = -1;            // remembered column x for Up / Down
  float scroll = 0, scrollX = 0;
  bool focused = false, focusRequest = false, dragging = false, scrollToCaret = false;
  int clickCount = 0;
  double lastClickT = -1;
  std::vector<Mark> marks;     // set by the owner (after compiling)
  // completion
  bool compOpen = false;
  int compSel = 0, compFrom = 0;
  std::vector<Completion> comps;
  // output of the last frame
  bool changed = false;
  bool submit = false;         // Ctrl+Enter
  std::string editLabel;
  uint64_t burst = 0;          // edits with the same id merge into one undo step
  double lastEditT = -1;
  int lastEditKind = 0;
  int hoverMark = -1;
  ImVec2 paneMin{0, 0}, paneMax{0, 0};
};

// Replaces the text from outside (an undo, a collaborator's edit, an example); keeps the caret where it can.
void setSource(State& st, const std::string& src);
// Draws and edits the pane in [p0, p0 + size). True when st.src changed this frame.
bool pane(const char* id, State& st, ImVec2 p0, ImVec2 size, const Style& s, const Host& h);
// Inserts text at the caret (replacing the selection), one undo step.
void insert(State& st, const std::string& text, const char* label);
// Types text as keys would (completion opens, Enter indents); for tests and the dev console.
void typeText(State& st, const std::string& text, const Host& h);
// Accepts the selected completion row (as Tab does).
bool acceptCompletion(State& st);
// Tab with no selection: accepts the completion for the word before the caret, else expands its template, else indents.
void pressTab(State& st, const Host& h, const Style& s);
void focus(State& st);
// Caret line / column (1-based; column in characters).
int caretLine(const State& st);
int caretCol(const State& st);
void setCaret(State& st, int line, int col);

}  // namespace gl::codeedit
