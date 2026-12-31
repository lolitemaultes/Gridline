// Gridline — K-91: ARA 2 in the interface: the clip menu's "Edit in <plug-in>" (Studio, Smooth and
// Tracker through the audio clip menu, Clips through its own), the plug-in's own window, honest
// status, archives into the song as undo steps (host/ara/AraSession.h).
#pragma once
#include <string>
#include <vector>
#include "../core/Types.h"

union SDL_Event;

namespace gl {
class App;
}
namespace gl::host::native {
struct Window;
}

namespace gl::araui {

// Once per frame (main loop): the session's documents in step with the song, captured archives
// written as edits, a rebuild when what plays through ARA changed, the plug-in windows pumped.
void frame(App& a, double now);
// The plug-ins' edits into the song now (saves, exports, renders: captureHostedStates).
void captureArchives(App& a);
// K-465: at quit, after the audio devices stop and before the windowing goes: the ARA editors and
// documents close (an editor left to static teardown crashed inside the plug-in's view code).
void shutdown();
// The clip menu rows for audio clip `clip`; true when an item changed the song (return at once).
bool clipMenuItems(App& a, ObjectId clip);
// Opens the plug-in's window for the clip's document (its editor shows the clip selected).
bool openEditor(App& a, ObjectId clip);
// SDL events of the plug-in windows; true when one was theirs.
// (windowEvent and installSdlWindows live in AraWindowSdl.cpp, the program only: plugin builds
// have no SDL, so there the plug-in's window cannot be opened and the menu says so.)
bool windowEvent(App& a, const SDL_Event& ev);
// Once, after SDL_Init: the plug-in windows become SDL windows (setWindowHooks).
void installSdlWindows();

// The top-level windows the plug-ins' views sit in, from the program's side. `create` makes a
// w x h window (`win` is opaque here) and gives its native handle; null and *err when it cannot.
struct WindowHooks {
  void* (*create)(const std::string& title, int w, int h, bool resizable, host::native::Window* out, std::string* err) = nullptr;
  void (*destroy)(void* win) = nullptr;
  void (*raise)(void* win) = nullptr;
  // K-465 (dev checks): the window shown on screen (0 / 1) and its system window number (macOS), -1 unknown.
  int (*shown)(void* win) = nullptr;
  long (*systemId)(void* win) = nullptr;
  bool (*shot)(void* win, const std::string& ppmPath) = nullptr;  // the window's own pixels (no screen capture)
  // K-465 (dev checks): a left mouse event (0 down, 1 drag, 2 up) given to the window itself, at (x, y) pixels
  // of its shot (top left, title bar included). In process only: no system input, no permission.
  bool (*mouse)(void* win, int kind, double x, double y) = nullptr;
  // Dev checks: any input event for the window, queued like `mouse`. kind: 0 left down, 1 left drag, 2 left up,
  // 3 right down, 4 right up, 5 move (hover), 6 key down + up (keyCode: the system key code, chars: its text),
  // 7 wheel (wheel: lines, positive = up). mods: 1 shift, 2 control, 4 option (alt), 8 command. clicks: the
  // click count of a press (2 = the second press of a double-click).
  struct Input {
    int kind = 0;
    double x = 0, y = 0;
    unsigned mods = 0;
    int clicks = 1;
    int keyCode = 0;
    std::string chars;
    double wheel = 0;
  };
  bool (*input)(void* win, const Input& e) = nullptr;
  // Dev checks: menus the plug-ins pop up are written to `path` (and closed a moment later); empty: off.
  void (*menuDump)(const std::string& path) = nullptr;
  // Dev checks: after `ms`, every window of the process as pictures named after `base`, then Escape queued.
  void (*popupWatch)(const std::string& base, int ms) = nullptr;
  // Dev checks (interaction study): a timed script of input events and pictures of the window, played by a
  // worker thread at real time (so pictures land inside a gesture the plug-in tracks in a loop of its own).
  // Lines: "wait ms", "down|drag|up|rdown|rup x y [mods] [clicks]", "move x y", "wheel x y lines [mods]",
  // "key name [mods]", "shot tag", "burst tag n ms", "cursor tag". A log of times goes to <base>.log.
  bool (*sequence)(void* win, const std::string& script, const std::string& base) = nullptr;
  bool (*sequenceBusy)() = nullptr;
};
// K-465: --dev-input "ara <state [tag] | open <clip> | close | link <clip> [type] | remove <clip> | print <clip> | capture |
// click <x> <y> [mods] [clicks] | drag <x0> <y0> <x1> <y1> [mods] | rclick <x> <y> [mods] | move <x> <y> |
// key <name> [mods] | wheel <x> <y> <lines> [mods] | shot <file.ppm>>" (mods: "-" or e.g. "alt+cmd+shift+ctrl"):
// the documents, links, archives (hash), windows and renderers to stdout ("ara state <tag>" ... "ara end"), or
// the clip menu's actions without pointing at them. Signals ara-ready:<clip> and ara-window:<clip>.
bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);
void setWindowHooks(const WindowHooks& h);
// From the program's side: `win` is one of the plug-in windows.
bool ownsWindow(void* win);
// From the program's side: the user closed `win`; its editor and window go. True when it was one.
bool closeWindowOf(void* win);

}  // namespace gl::araui
