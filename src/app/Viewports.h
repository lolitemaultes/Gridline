// Gridline — J-113 / J-114 detachable windows: panels, Gridline's plugin editors
// and dialogs can live in OS windows of their own (Dear ImGui multi-viewports
// over the SDL2 + OpenGL3 backends). See docs/detachable-windows.md.
//
// J-116 model: only the title-bar pop-out button detaches a panel (into an
// OS-decorated window of its own). Dragging a window by its title bar or tab is
// exactly as without detaching (docking, dock targets, Shift to float, clipped to
// the main window), wherever it is released. A detached window is moved and
// resized by the OS only and never docks by being dragged; it comes back with
// the dock-back button, its OS close button, "Bring all windows back", Reset
// layout or the setting turned off.
//
// ImGui's coordinate space is OS coordinates relative to the main window's
// top-left, divided by the interface scale: the main viewport stays at (0, 0)
// with the size it always had, so everything inside the main window (layout,
// dev-input coordinates, screenshots) is unchanged. This module converts the
// backend's platform callbacks, monitors and mouse positions to that space,
// keeps detached windows in place when the main window moves, saves and
// re-anchors them in layout.ini, and decides when the whole application lost
// the keyboard focus (J-109).
#pragma once
#include <SDL.h>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"

namespace gl {
class App;
}

namespace gl::viewports {

struct Options {
  bool hidden = false;  // --hidden: platform windows are created but never shown or focused
};

// After the ImGui SDL2 / OpenGL3 backends are initialised (main context current).
void install(SDL_Window* mainWindow, SDL_GLContext gl, const Options& o);
// K-47: the window backend started again with a new context (a driver reset): the windows' hooks go
// back on it. The detached windows themselves come back on the next frame.
void backendRestarted(SDL_GLContext gl);
// K-475 A7d: told when a detached window's OS window is made (before it is first shown) and before it goes, for its
// screen-reader adapter (host/a11y/ScreenReader). Popups, tooltips and menus in their own OS windows are not told.
void setScreenReaderHooks(void (*made)(ImGuiViewport*, SDL_Window*), void (*gone)(ImGuiViewport*));
// Off-screen runs (--screenshot / --profile-frames with --size): two virtual monitors,
// the main window and one of the same size to its right, so runs are the same everywhere.
void setVirtualMonitors(bool on);

// The platform can create windows outside the main one (not Wayland, backend support).
bool available();
// Why not (empty when available), for Settings.
std::string unavailableReason();
// Detaching is on this frame (available and allowed).
bool enabled();

// 0.7.8 (user report: plugin windows covered Gridline's menus and notices). The app's other OS
// windows above the main window this frame (the plugin windows), OS units: a menu, popup, combo
// list, tooltip, modal dialog or notification card over one of them (or over a detached Gridline
// window it does not belong to) is drawn in a top-most OS window of its own while it is there.
void setCovers(const std::vector<SDL_Rect>& osRects);
// An overlay of the last frame over one of them, OS units; `lifted`: in its own top-most window.
// One that could not be lifted (windows outside the main one switched off, Wayland) is covered:
// the plugin windows under it step aside while it is open.
struct OverlayRect {
  int x = 0, y = 0, w = 0, h = 0;
  std::string name;
  bool lifted = false;
};
const std::vector<OverlayRect>& overlaysOverCovers();
// Before Begin() of a window that is an overlay without being a popup (the notification cards):
// it is lifted like one. windowLifted(): inside Begin / End, the window is in an OS window of its
// own now (it draws into its own draw list, not the main window's foreground).
void nextWindowIsOverlay();
// The rectangle (ImGui coordinates of the main window) is over one of them, and windows can be lifted.
bool overCovers(ImVec2 p0, ImVec2 p1);
bool windowLifted();
// Per frame, before ImGui_ImplSDL2_NewFrame(): the "Allow windows outside the main window"
// setting. Turning it off brings every window back first (exactly as before J-113 after that).
void setAllowed(bool allowed);

// Per frame, right after ImGui_ImplSDL2_NewFrame(), before any other mouse input is queued:
// interface scale and the main window's logical size for this frame.
void beginFrame(float uiScale, ImVec2 mainLogicalSize);
// Moves the pointer to a place in the main window (logical pixels) from inside a frame (Thumbs.cpp's crawl): beginFrame()
// leaves the position alone, as it is no screen position. ImGui drops a position equal to the last one, so it must not be
// queued as one either: the last click's place could be this one's on the screen.
void queuePointer(ImVec2 logical);
// Right after ImGui::NewFrame(), before any window is begun.
void afterNewFrame();
// Around ImGui::DockSpace() of the main window (its id): its tab bars get the pop-out button.
void beginDockSpace(ImGuiID dockspace);
void endDockSpace();
// After every window of the frame, before ImGui::Render(): the pop-out / dock-back buttons
// in the title bars of floating windows (docked ones have theirs in the tab bar).
void drawTitleButtons();
// After the main window is rendered, before it swaps: the detached windows are
// updated, rendered and swapped (the main GL context is current again afterwards).
void renderWindows();

// Every SDL event (focus tracking, the main window minimised / restored).
void onEvent(const SDL_Event& e);
// True once when the whole application lost the keyboard focus (no Gridline window
// gained it): J-109 releases the live keys then, never when the focus only moves
// between the main window and a detached one.
bool takeAppFocusLost();
// The SDL window id of the OS window showing the window called `name` (the main window's for
// "main" or a window inside it), 0 when there is no such window.
Uint32 sdlWindowOf(const std::string& name);
// J-116: `sdlId` is the OS window of a detached Gridline window (not the main one).
bool ownsWindow(Uint32 sdlId);
// J-116: the SDL ids of every detached window's OS window.
std::vector<Uint32> windowIds();

// Plugin windows (a channel's window, an insert's editor): call right before their
// ImGui::Begin(name). A plugin window is outside the main window only while it stays
// open after its pop-out button: one that is about to open (it was not drawn last
// frame) opens inside the main window, whatever layout.ini saved (a restart, another
// project) or where it was when it was closed. Open, it is left where it is.
void openAttached(const char* name);

// GitHub issue #50: the main window's size and state as they were saved (layout.ini [Main], read
// before the window became the main one), so a save before the first frame keeps them. `virtualMax`:
// it was left maximised but this run does not maximise it (a hidden run): it still counts as
// maximised. Later the main window itself is followed every frame.
void mainWindowRestored(int w, int h, bool maximized, bool fullscreen, bool virtualMax);

// View > Bring all windows back into Gridline.
void gatherAll();
// Detached windows (own OS windows) right now.
int detachedCount();

// J-113 / J-114 / J-116 dev-input commands (see main.cpp); true when `cmd` was one of them.
bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args, int frame);

}  // namespace gl::viewports
