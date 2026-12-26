// Gridline — K-581: a locked playlist track in the interface: the warning when an edit of its clips is
// refused, and the menu rows and controls that stay off while the clip's track is locked.
#pragma once
#include "../core/ClipLock.h"
#include "imgui.h"

namespace gl {
class App;
namespace cliplockui {

void install(App& a);
// Recording: tells which locked tracks takes were for and where they went (`from`: per clip, the locked track or -1).
// False: none did, nothing said.
// `launched`: audio recorded over a pad: its layers' take stays on the playlist, which the notice says.
bool placedElsewhere(App& a, const std::vector<ObjectId>& clips, const std::vector<int>& from, bool launched = false);  // the document's refusals reach the person

// Rows or controls that change the clip, for as long as this lives (one window, no early End in between):
// disabled when its track is locked, with the reason in the status line. A submenu takes `!locked()` as well: BeginMenu opens a
// row that is only inside BeginDisabled, half transparent.
class Rows {
 public:
  Rows(App& a, ObjectId clip);
  Rows(App& a, ObjectId clip, ImVec2 from, ImVec2 to);  // controls placed freely inside a rectangle
  ~Rows();
  Rows(const Rows&) = delete;
  Rows& operator=(const Rows&) = delete;
  bool locked() const { return locked_; }

 private:
  App& a_;
  bool locked_;
  bool box_ = false;
  ImVec2 from_, to_;
  int vtx_ = 0;  // where its drawing starts in the window's draw list
};

}  // namespace cliplockui
}  // namespace gl
