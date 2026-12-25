// Gridline - K-475: the points inside a graph from the keyboard and a screen reader (the model: core/A11yPoints.h).
//
// A graph calls run() after its ImGui item, with its points and what to do with changed ones. With control focus on
// (A11yKeys.h) Tab reaches the graph; Left and Right choose a point, Enter picks it up, the arrows move it (Shift:
// finer), Enter keeps the move, Esc puts it back; Insert and Delete add and remove. A move is one undo step, however many
// arrows it took, and one put back leaves none. The chosen point has a ring in the focus colour, the hint bar says its
// value and keys, and a screen reader hears the same (the graph is a grid whose cursor is the point).
//
// Off until its look is approved: on() is false unless the run has --a11y-graph-points. Off, run() costs one branch.
#pragma once
#include <functional>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/A11yPoints.h"

namespace gl {
class App;
}

namespace gl::a11ygraph {

bool on();
void setOn(bool v);

struct Graph {
  std::string name;  // shown text (translated)
  std::vector<a11y::GraphPoint> pts;
  a11y::GraphShape shape;
  std::function<std::string(int, const a11y::GraphPoint&)> words;  // a point's value in the graph's units, translated
  std::function<std::string(int)> called;                          // a point's own name ("Attack"); none: "Point 2 of 5"
  std::function<ImVec2(int, const a11y::GraphPoint&)> at;          // where it is drawn; none: no ring (a graph of one point)
};
struct Edit {
  int sel = 0;                         // the chosen point
  int inserted = -1, removed = -1;     // the index it has now, the index it had
  std::vector<a11y::GraphPoint> pts;   // all of them, after the edit
};
// `apply` gets each change as it is made (the edits of one move join into one undo step). True: it was called.
bool run(App& a, ImGuiID item, ImVec2 mn, ImVec2 mx, const Graph& g, const std::function<void(const Edit&)>& apply);
// The graph puts its cursor on another point (a band added under another number).
void choose(ImGuiID item, int sel);
// A point is picked up: its edits join until it is put down (Dialogs.cpp keeps the gesture open).
bool moving();

}  // namespace gl::a11ygraph
