// Gridline - K-559: Gridline's files dragged out: into an installed plugin's own interface (docked or in a window of its
// own) or another program.
//
// Gridline's own drag stays what it is. Once a frame pump() looks where the pointer is: over a window that is not
// Gridline's and takes files, the system's file drag goes on there in its place (Gridline's targets see no pointer), and
// back over Gridline it is the same drag as before, with all it carries (tempo, slice, preset). Nothing is armed: with no
// drag of Gridline's own under way, nothing is offered. Files are only ever copied: a target that wants to move or link
// them is refused.
#pragma once
#include <atomic>
#include <memory>
#include <string>
#include <vector>
#include "../core/Types.h"

namespace gl {
class App;
}

namespace gl::dragout {

// Files still being written: 0 not yet, 1 there, -1 there will be none. Null: they are there.
using Ready = std::shared_ptr<std::atomic<int>>;
using Write = Ready (*)();  // starts the writing (called again: the same)

// The window system's side of a drag. UI thread; no call waits for the target.
class Source {
 public:
  enum class Over { Gridline, Nothing, Target };  // Target: a window that takes file drags (maybe not these)
  virtual ~Source() = default;
  // Where the pointer is now, and whether the left button is still down. `files`: what the drag carries; the target
  // under the pointer is told of it. `write` (null: the files are there): called when they are
  // let go there, or before where the system's drag needs them earlier.
  virtual Over hover(const std::vector<std::string>& files, bool& buttonDown, Write write = nullptr) = 0;
  virtual bool accepted() const = 0;  // the target under the pointer takes the files (its last answer)
  // Let go over the target: the files go to it if it takes them (in the background, once they are ready).
  virtual void drop() = 0;
  virtual void cancel() = 0;          // Escape, or back over Gridline: the target is told that the drag left
  virtual bool escaped() const { return false; }      // the last hover() found the drag ended by Escape (the system's own drag had the keys)
  virtual bool ownsPointer() const { return false; }  // the system's own drag has the pointer: Gridline's window hears no moves
  // Where the system's own drag had the pointer, SDL may never hear the button's release: it still counts the button as
  // held then, and ignores the next press.
  virtual bool tookPointer() { return false; }   // once: such a drag has begun since the last call
  virtual bool held() const { return false; }    // the system says that the left button is down
  virtual void place(int&, int&) const {}        // the pointer on the screen, where SDL's answer is not up to date
  virtual void letGo() {}                        // SDL's window is sent the release it never got
};
// X11 (Linux, the BSDs), also over plugin windows under Wayland's X server. isOurs: a window of Gridline's own (X id).
std::unique_ptr<Source> makeX11Source(bool (*isOurs)(unsigned long));
// For tests on X11: the same, and as on Windows (`mac` false) or macOS the pointer is taken from SDL while a drag is over a
// target. display, window: SDL's own (Display*, X id).
std::unique_ptr<Source> makeStandInSource(bool (*isOurs)(unsigned long), void* display, unsigned long window, bool mac);
// Windows and macOS (host/ui/DragOutWin.cpp; DragOutMac.mm, only with the CMake option GRIDLINE_MAC_DRAG_OUT). isOurs: a window of Gridline's own (HWND, NSWindow*).
std::unique_ptr<Source> makeWinSource(bool (*isOurs)(void*));
std::unique_ptr<Source> makeMacSource(bool (*isOurs)(void*));

// The text/uri-list of files (absolute paths). X11 only.
std::string uriList(const std::vector<std::string>& files);

// Main loop, after the platform's new frame and before ImGui::NewFrame.
void pump(App& a);
// The drag is over another program's or a plugin's window now (DragOutClips.cpp: in every build).
bool outside();
// A drag is under way that a window outside Gridline, or a docked interface, could take.
bool offering();
void setOutside(bool on);
bool accepted();  // ... which takes the files
// Right after ImGui::NewFrame: while outside, no place of Gridline's is under the pointer,
// and the status line says when the files are not taken there.
void frame(App& a);
// Before ImGui::Render: while outside, the drag's label is not drawn (the other window would cover all but its edge).
void hideLabel();
void shutdown();  // before the window system goes

// ---- audio clips moved out of the playlist (DragOutClips.cpp) ----
// Every frame of the move: these clips can go into another window. The move itself goes on meanwhile. Nothing happens
// where pump() is not called (Gridline as a plugin).
void offerClips(App& a, const std::vector<ObjectId>& clips);
bool clipsLetGo();  // once: they were let go over another window, or Escape there (the move is off, the clips stay where they were)
// For pump(): the files of the clips offered now, their writing started, their fate, each frame, the end.
const std::vector<std::string>& clipFiles();
Ready writeClips();
void dropClips(bool taken, bool letGo = false);  // taken: the files stay
void clipsFrame(App& a);
size_t clipsOffered();  // how many clips' sound is kept ready now (0 where nobody calls pump(): Gridline as a plugin)
void clipsShutdown();

}  // namespace gl::dragout
