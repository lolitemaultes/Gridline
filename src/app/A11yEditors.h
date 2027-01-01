// Gridline - K-475 A8b: every built-in plugin editor's unnamed controls (the accessibility tree's per-editor ratchet).
//
// --a11y-editors <file>: the run opens every plugin type of the catalogue in turn (instruments on a channel of their
// own, effects in a mixer slot, note processors on a synth channel), draws its editor alone in one window for a few
// frames, counts that window's controls and unnamed controls in the accessibility tree, and writes
// "type<TAB>controls<TAB>unnamed<TAB>unnamed ids" per type; then it quits. GRIDLINE_A11Y_EDITORS_ONLY=a,b narrows it.
//
// --a11y-editor-pages <file>: the same editors with their other pages, tabs, modes and lists. Every button, option,
// tab and list row the tree shows is pressed once (a control a press hid is reached again the way it was found; the
// editor is opened afresh when that way is gone), and each distinct unnamed control seen in any state is counted once:
// "type<TAB>controls<TAB>unnamed<TAB>pressed<TAB>unreached or missed<TAB>over the limit<TAB>unnamed ids (what was pressed to show it)".
#pragma once
#include <string>

namespace gl {
class App;
}

namespace gl::a11yeditors {

void start(App& a, const std::string& tsvPath, bool pages = false);
bool active();
bool pages();  // the page walk is on: input() feeds the pointer (the caller drops the backend's)
// The page walk's pointer and presses: just before ImGui::NewFrame, after the backend's own (which reports the real
// pointer while the window has the focus).
void input();
// During the frame (before a11ytree::endFrame): draws the current editor. True once the walk has finished and
// its file is written (the caller quits).
bool frame(App& a);

}  // namespace gl::a11yeditors
