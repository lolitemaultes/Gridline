// Gridline - GSF G4 (K-530): see GsfCanvas.h.
#include "GsfCanvas.h"
#include <map>
#include <utility>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/Document.h"
#include "GsfLive.h"
#include "Widgets.h"

namespace gl::gsf {

namespace {
// Open gestures by window and canvas item (K-621: a host can show the same canvas in several plugin windows, each an
// ImGui context of its own): the frame the canvas was last drawn (canvasFrameEnd closes the stale ones).
struct Gesture {
  int lastFrame = -1;
  const Document* doc = nullptr;  // the song it edits
};
using Key = std::pair<const ImGuiContext*, ImGuiID>;
std::map<Key, Gesture>& gestures() {
  static std::map<Key, Gesture> g;
  return g;
}
}  // namespace

Canvas::Canvas(const char* id, Rect r, const char* why) : r_(r) {
  (void)why;  // (read by the GSF lint in the source; kept on the call for the reader)
  dl_ = ImGui::GetWindowDrawList();
  ImGui::PushID(id);
  ImGui::SetCursorScreenPos(r_.p0);
  ImGui::InvisibleButton("##canvas", ImVec2(std::max(1.0f, r_.w()), std::max(1.0f, r_.h())),
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  id_ = ImGui::GetItemID();
  live::item(id);
  hovered_ = ImGui::IsItemHovered();
  active_ = ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
  activated_ = ImGui::IsItemActivated() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
  released_ = ImGui::IsItemDeactivated();
  if (auto it = gestures().find({ImGui::GetCurrentContext(), id_}); it != gestures().end()) it->second.lastFrame = ImGui::GetFrameCount();
  scope_ = std::make_unique<live::Scope>(id);
  dl_->PushClipRect(r_.p0, r_.p1, true);
}

Canvas::~Canvas() {
  dl_->PopClipRect();
  scope_.reset();
  if (r_.advance) {
    ImGui::SetCursorScreenPos(r_.p0);
    ImGui::Dummy(ImVec2(r_.w(), r_.h()));
  } else {
    ImGui::SetCursorScreenPos(r_.p0);
  }
  ImGui::PopID();
}

ImVec2 Canvas::mouse() const { return toLocal(ImGui::GetIO().MousePos); }
bool Canvas::pressed(int button) const { return hovered_ && ImGui::IsMouseClicked(button); }
bool Canvas::doubleClicked() const { return hovered_ && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left); }
bool Canvas::dragging() const { return active_ && ImGui::IsMouseDragging(ImGuiMouseButton_Left); }
ImVec2 Canvas::dragDelta() const { return active_ ? ImGui::GetIO().MouseDelta : ImVec2(0, 0); }

float Canvas::wheel() {
  if (!hovered_) return 0.0f;
  const ui::WheelGate g = ui::wheelGate(true);
  if (g.scale <= 0.0f) return 0.0f;
  const float w = ImGui::GetIO().MouseWheel * g.scale;
  if (w != 0.0f) ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, id_);
  return w;
}

bool Canvas::beginMenu() {
  if (hovered_ && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) ImGui::OpenPopup("##canvasmenu");
  menuOpen_ = ImGui::BeginPopup("##canvasmenu");
  if (menuOpen_) live::namePopup("menu");
  return menuOpen_;
}
void Canvas::endMenu() {
  if (menuOpen_) ImGui::EndPopup();
  menuOpen_ = false;
}

bool Canvas::hit(const char* id, ImVec2 p0, ImVec2 p1) {
  const ImVec2 a = toScreen(p0), b = toScreen(p1);
  live::autoItemAt(id, ImGui::GetID(id), a, b);
  return ImGui::IsMouseHoveringRect(a, b) && (hovered_ || active_);
}

void Canvas::gesture(Document& doc, const char* label) {
  auto& g = gestures();
  const Key key{ImGui::GetCurrentContext(), id_};
  const bool open = g.count(key) > 0;
  if (activated_ && !open) {
    doc.beginGroup(label);
    g[key] = {ImGui::GetFrameCount(), &doc};
  } else if (open && !active_) {
    g.erase(key);
    doc.endGroup();
  }
}

void canvasFrameEnd(Document& doc) {
  auto& g = gestures();
  const int now = ImGui::GetFrameCount();
  for (auto it = g.begin(); it != g.end();) {
    if (it->second.doc == &doc && (it->first.first != ImGui::GetCurrentContext() || it->second.lastFrame < now)) {
      it = g.erase(it);
      doc.endGroup();
    } else {
      ++it;
    }
  }
}

}  // namespace gl::gsf
