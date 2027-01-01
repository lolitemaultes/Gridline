// Gridline - GSF G4 (K-530): the canvas part. A rectangle a part draws itself (a spectrogram, a notch strip, a shape
// editor) and reads the pointer in: one item, named on its GSF path, with the pointer in local px, clicks, drags, the
// wheel (through the wheel gate) and a right-click menu. Handles inside it are named regions (hit()), so help, MCP
// and the audits see them. A drag that edits can be one undo step whatever it edits, over as many frames as it lasts
// (gesture()). Everything drawn inside is clipped to the rectangle, and items made inside are named under it.
//   gsf::Canvas c("notches", gsf::Rect::cursor({w, h}), "the notch map: drag a notch, wheel for its width");
//   c.gesture(a.doc, "Move a notch");             // press .. release = one undo step
//   if (c.dragging()) moveNotch(c.mouse());
//   if (c.hit("notch[#n:3]", box)) ...            // a named handle
//   if (c.beginMenu()) { ...; c.endMenu(); }      // right-click
#pragma once
#include <memory>
#include <string>
#include "../../third_party/imgui/imgui.h"
#include "GsfControls.h"

namespace gl {
class Document;
namespace gsf {
namespace live {
class Scope;
}

class Canvas {
 public:
  // `why` says what the canvas is for (the GSF lint lists it; the dev report prints it).
  Canvas(const char* id, Rect r, const char* why);
  ~Canvas();
  Canvas(const Canvas&) = delete;
  Canvas& operator=(const Canvas&) = delete;

  ImDrawList* drawList() const { return dl_; }
  const Rect& rect() const { return r_; }
  ImVec2 size() const { return ImVec2(r_.w(), r_.h()); }
  ImVec2 toScreen(ImVec2 local) const { return ImVec2(r_.p0.x + local.x, r_.p0.y + local.y); }
  ImVec2 toLocal(ImVec2 screen) const { return ImVec2(screen.x - r_.p0.x, screen.y - r_.p0.y); }

  // The pointer in local px (it may be outside the rectangle while dragging).
  ImVec2 mouse() const;
  bool hovered() const { return hovered_; }
  bool active() const { return active_; }                // the left button was pressed here and is held
  bool pressed(int button = 0) const;                    // this frame, over the canvas
  bool released() const { return released_; }            // the left button let go this frame after a press here
  bool doubleClicked() const;
  bool dragging() const;                                 // held and moved past the drag threshold
  ImVec2 dragDelta() const;                              // this frame's pointer move while held (local px)
  // The wheel over the canvas this frame (0 when the wheel gate gives it to a scrolling pane). Reading it claims it.
  float wheel();
  // Right-click opens the canvas's menu: true while it is open (end it with endMenu()).
  bool beginMenu();
  void endMenu();
  // A named region (local px) inside the canvas: <canvas>/<id> on the GSF path. True while the pointer is over it.
  bool hit(const char* id, ImVec2 p0, ImVec2 p1);
  // Edits made from the press here to the release are one undo step labelled `label` (Document groups, kept open
  // across frames; closed at the release, or at the frame's end when the canvas is no longer drawn).
  void gesture(Document& doc, const char* label);

 private:
  Rect r_;
  ImDrawList* dl_ = nullptr;
  ImGuiID id_ = 0;
  bool hovered_ = false, active_ = false, activated_ = false, released_ = false, menuOpen_ = false;
  std::unique_ptr<live::Scope> scope_;  // the GSF name scope of the items made inside
};

// The frame's end (main loop, after every window): a gesture whose canvas was not drawn this frame is closed, so a
// window shut mid-drag never leaves an undo group open.
void canvasFrameEnd(Document& doc);

}  // namespace gsf
}  // namespace gl
