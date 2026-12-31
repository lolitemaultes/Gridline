// Gridline - K-19: plugin editor windows have their own size (75 % to 200 %, K-136: one
// global size from Settings > Interface unless a plugin has its own) on top of the
// interface scale (core/EditorZoom.h for the rules).
//
// An editor is laid out at its design size in logical pixels, as always, inside a child
// region of its window; at any other zoom the window reserves the zoomed size and, once
// the frame is drawn, the region's draw lists (its child windows and the popups it opened
// too) are magnified or reduced about the region's top-left corner. Under 100 % the region
// is laid out past the window's edges (the clip is widened for it, the window's content
// size is put back), and while the pointer is off the picture its windows take no mouse
// input. Text is rasterised at the
// magnified density and anti-aliasing fringes are kept one device pixel wide, so the
// result is as sharp as a natively larger editor. The pointer over the magnified picture
// is mapped back to design coordinates before ImGui sees it (a drag that started inside
// keeps that mapping until the buttons are released), so every control works unchanged.
// At 100 % nothing of this runs: the editor draws exactly as before.
//
// Only Gridline's built-in editors are zoomed; an installed plugin's own interface keeps
// its native size (its window is not drawn through here).
#pragma once
#include <string>
#include "../../third_party/imgui/imgui.h"

namespace gl {
class App;
}

namespace gl::edzoomui {

// Before Begin() of the editor window `key` ("fxeditor", "channelsettings") showing
// plugin `type`, whose content is `contentW` logical px wide at 100 %: the zoom it draws
// at this frame (the remembered or automatic one, capped to the work area; 1 when
// `zoomable` is false, e.g. an installed plugin's generic page).
// K-210b: only the editor's body is zoomed (begin() right before it); the window's own rows
// around it keep the interface size and need `chromeW` logical px of width at least.
float prepare(App& a, const char* key, const std::string& type, float contentW, bool zoomable = true, float chromeW = 0);
// K-147: right after prepare(), before Begin(): the window's width, exactly the editor's
// (contentW at this zoom) plus the padding (and a scrollbar only when the editor is taller
// than the work area even at the smallest fit size); its height follows the editor. Returns
// window flags to add.
int nextWindowSize(const char* key);
// Right after Begin() (and only when it returned true): the editor's content follows,
// drawn at its design size. Pair with end().
void begin(App& a, const char* key);
void end(App& a, const char* key);
// K-147: the zoom of the editor being drawn between begin() and end() (1 elsewhere):
// screen pixels per design pixel, for controls that measure drags on screen.
float currentZoom();
// cleanup-079: the zoom window `key` draws its editor at this frame (1 when it is not drawn).
float zoomOf(const char* key);
// cleanup-079: for an editor with a surface that stretches (Scribe's note canvas), drawn in a plugin window's
// editor region: the height (design px) it can still take below the cursor so the window fills the room it may
// have (the work area left by the window's own rows, or a docked window's height). 0 elsewhere.
float roomBelow();
// ... and how much of the height it drew this frame was that stretch, beyond its smallest size (the editor's zoom is
// fitted to it at its smallest, so the stretch never shrinks the zoom).
void stretched(float h);
// cleanup-079 round 2: true while a zoomed plugin window's editor is being drawn (roomBelow() may then be 0 in a
// cramped dock, where the surface keeps its smallest size and the window scrolls).
bool inEditorWindow();
// K-164: a point of the editor being drawn (design coordinates) where it shows on screen (dev /
// test hooks that post pointer positions; the point itself elsewhere).
ImVec2 toScreenHere(ImVec2 p);
// K-147 (fit report): the plugin's own editor, `width` design px wide, starts here.
void markBody(float width);
// ... and ends here.
void markBodyEnd();
// K-216 (fit report): the window's own rows above the editor (the plugin header) start here,
// right after the window's Begin(); begin() ends them.
void markRows(const char* key);

// Menu items "Editor size": Automatic, 100 % ... 200 % for `type` (in the plugin window menu).
void sizeMenu(App& a, const std::string& type, const char* key);

// Main loop, after every mouse event of the frame is queued and before ImGui::NewFrame():
// pointer positions over a magnified editor are mapped to its design coordinates.
void mapPointer();
// Main loop, right after ImGui::NewFrame(): over a magnified editor the pointer keeps its exact design position (ImGui
// rounds it to whole pixels, which there are design pixels: a dragged point could not follow to a screen pixel).
void restorePointer();
// Main loop, right after ImGui::Render(): the magnified regions' draw lists are scaled.
void afterRender();
// K-615: the current Dear ImGui context is about to go (a plugin window closes): nothing of it is kept.
void windowGone();

// K-404: inline scaled editor regions (multiple editors side by side inside a container such as
// Studio's Device chain). The caller supplies the height-fitted scale `z` and screen clip rect
// [clipMin, clipMax]; each region uses a unique `key` (e.g. target key).
ImVec2 inlineDesignSize(const std::string& key, const std::string& type, float defaultW);
void beginInline(const std::string& key, const std::string& type, float designW, float z, ImVec2 clipMin, ImVec2 clipMax);
void endInline(const std::string& key);
// LayoutAudit helper: when `w` is a child window inside an active scaled region this frame (before
// afterRender() scales its draw list), returns true and fills its origin, scale and screen clip.
bool pendingWindowTransform(const void* imguiWindow, ImVec2& origin, float& z, ImVec2& clipMin, ImVec2& clipMax);
// Where the picture of a magnified or reduced editor shows, for one of its windows (its child windows and the popups it
// opened alike): K-475, the accessibility tree and the keyboard's focus ring stand where the control does.
struct Shown {
  const void* region = nullptr;  // the editor's own window (all in it is in design coordinates)
  void* host = nullptr;          // the window that holds the picture
  ImVec2 origin{0, 0};
  float z = 1;
  bool clipped = false;          // shows only inside clipMin..clipMax (screen); a popup shows whole
  ImVec2 clipMin{0, 0}, clipMax{0, 0};
};
// False where nothing is scaled. `lastFrame`: as last drawn, for the start of a frame, before its windows begin.
bool shownAt(const void* imguiWindow, Shown& out, bool lastFrame = false);
ImVec2 toScreen(const Shown& at, ImVec2 p);  // design coordinates to the screen
// Dev (the item hooks, while the frame is drawn): `p` of `imguiWindow` becomes where it shows on screen; false (and `p`
// unchanged) where nothing is scaled.
bool devToScreen(const void* imguiWindow, ImVec2& p);

// Dev checks (--dev-input "edzoom"): the zoom drawn last frame for `key` (0 = not drawn),
// the design size and the window's size and position, to stdout.
void devDump(const char* key);
// Dev (fitall): the window's size this frame, or (0, 0) when it was not drawn.
ImVec2 devWindowSize(const char* key);
// Development / tests: a point in design coordinates of editor `key` to where it shows.
ImVec2 toScreen(const char* key, ImVec2 p);

}  // namespace gl::edzoomui
