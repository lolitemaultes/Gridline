// Gridline - GSF G5 (K-530): parts, the editor layout and the header switches of GSF editors (opt-in: an editor that
// does not use them is drawn as before).
//   gsf::LayoutView lv("furrow", availW, parts);           // wide >= 880 px, narrow 600..879 (core/GsfLayout.h)
//   { gsf::Part p("notches", "Notches", lv.rect(1)); ...  } // a named card: title row, body, its items under it
//   pui::HeaderPartsReg reg("gl.furrow", [](App& a, const PluginTarget& t) { return gsf::headerParts(a, t, switches); });
// A part's switches go in its title row (K-543: no strip under a header, a switch that does not fit the header row
// goes into its section's title row); the header row's own switches are the editor's HeaderParts as for every editor.
#pragma once
#include <memory>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/GsfLayout.h"
#include "GsfControls.h"
#include "PluginUI.h"

namespace gl::gsf {
namespace live {
class Scope;
}

// The editor's layout for this frame: which size (with the 16 px band, kept per id) and each part's screen rectangle.
class LayoutView {
 public:
  LayoutView(const char* id, ImVec2 origin, float availW, const std::vector<layout::PartSpec>& parts, float gap = 8.0f);
  layout::Size size() const { return size_; }
  int count() const { return static_cast<int>(boxes_.size()); }
  Rect rect(int i) const;
  float height() const { return height_; }

 private:
  ImVec2 origin_;
  layout::Size size_ = layout::Size::Narrow;
  std::vector<layout::Box> boxes_;
  float height_ = 0;
};

// A part: a card with its title row, named `id` on the GSF path (its items are named under it), drawn in `r`.
class Part {
 public:
  static constexpr float kTitleH = 26.0f, kPad = 8.0f;
  Part(const char* id, const char* title, Rect r);
  ~Part();
  Part(const Part&) = delete;
  Part& operator=(const Part&) = delete;
  // The title row's free space right of the title (for the part's switches, right-aligned), and the body.
  Rect titleRow() const { return titleRow_; }
  Rect body() const { return body_; }
  // A switch's rectangle at the right end of the title row, `w` px wide and 22 px tall; each call moves left.
  Rect titleSlot(float w);

 private:
  Rect r_, titleRow_, body_;
  float slotX_ = 0;
  std::unique_ptr<live::Scope> scope_;
};

// The editor's header switches as GSF controls (the header draws them on its one row, as any editor's switches).
struct HeaderSwitch {
  enum Kind { Choice, OnOff } kind = Choice;
  const char* id = "";
  ParamId pid{};
  float w = 0;  // its width (0: the choice's natural width / 96 px for a pair)
};
pui::HeaderParts headerParts(App& a, const PluginTarget& t, const std::vector<HeaderSwitch>& switches);

}  // namespace gl::gsf

namespace gl::gsf {
// dev (GSF G5): "gsfdemo layout <px>" shows a "GSF layout" window laid out for that width (0: hidden); "gsfdemo
// layout" prints its size, the parts' and controls' rectangles.
void devLayoutCommand(App& a, const std::string& arg, int frame);
void devLayoutDraw(App& a);
}  // namespace gl::gsf
