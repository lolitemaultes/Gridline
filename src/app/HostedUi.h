// Gridline — hosted (VST3) plugins in the app: per-frame sync with the song,
// native editor windows, and the generic parameter editor.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "../host/PluginPrefs.h"
#include "../core/DeviceChainLayout.h"
#include "PluginUI.h"

union SDL_Event;
struct SDL_Window;

namespace gl {

class App;
namespace host {
class HostedInstance;
}

// K-47: a graphics driver reset: the plugin windows' bars let go of the lost context, then come back
// on the new one (defined with the windows).
void pluginWindowsGraphicsLost();
void pluginWindowsGraphicsBack(SDL_Window* mainWindow, void* mainGl);
// K-133: then every open plugin interface is closed and opened again, so a plugin that draws with
// OpenGL of its own builds it anew. Returns how many opened again.
int reopenHostedEditorsAfterGraphicsReset(App& a);

// Running hosted plugin behind a channel instrument / mixer slot (nullptr when
// not hosted, not instantiated or missing).
host::HostedInstance* hostedInstanceFor(App& a, const PluginTarget& t);
// 0.7.8: the target holds an installed plugin whose instance is on its way (put there by an edit the
// engine takes after this frame): shown as loading, never as "could not be loaded".
bool hostedLoading(App& a, const PluginTarget& t);
// Dev (tests): while on, what each drawn hosted plugin panel showed ("<frame> loading|failed|crashed|ready")
// is kept; devTakeHostedDraws returns it and starts again.
void devRecordHostedDraws(bool on);
std::vector<std::string> devTakeHostedDraws();

// Once per frame: edits made in plugin editors become song edits, plugin
// state changes are captured into the song (throttled), editor windows that
// lost their plugin close, the Linux plugin run loop runs.
void pumpHostedPlugins(App& a);
// K-546: between frames: the X11 run loop (VST3 interfaces' timers and file descriptors) and
// hostedui::tickEditorTimers. UI thread.
void pumpPluginTimers(App& a);
// Called around the Linux plugin run loop (true before, false after), whose timers let interfaces draw:
// the application releases its own OpenGL context there when it draws through another API than the
// interfaces (Wayland, app/ForeignGl.h). Unset: nothing is done.
void setRunLoopGlBracket(void (*bracket)(bool enter));
// Writes every hosted plugin's current state into the song (before saving).
void captureHostedStates(App& a);
// K-562: the plugin's state as it is right now, for a preset or a comparison. An installed plugin may change its
// state without telling (a sample loaded or a page switched in its own window): it is asked, and the song takes
// the answer too, else its older state would be loaded over the plugin's with the next edit.
PluginState livePluginState(App& a, const PluginTarget& t);

// The plugin's own programs (factory presets): selecting one reads the
// parameters back into the song and captures the new state.
bool selectHostedProgram(App& a, const PluginTarget& t, int index);
// B2: the name and format label (VST3, CLAP, VST2, AU, LV2) a plugin window's header shows for a
// third-party plugin, installed or missing (its saved identity), from the state alone.
void hostedHeaderName(const PluginState& st, std::string& name, std::string& format);
// Replaces the instance by a fresh one (after a crash; keeps the song's state).
void reloadHostedPlugin(App& a, const PluginTarget& t);
// "Run in sandbox" for every instance of a hosted type (plugin manager,
// plugin window); running instances are replaced.
void setHostedSandbox(App& a, const std::string& type, bool on);
// K-473: runs `change` (a moved-after-a-crash or turned-off setting of the type) and replaces the
// running instances accordingly, from their current state; their windows open again.
void changeHostedPlacement(App& a, const std::string& type, const std::function<void()>& change);
// K-473 S6: "Turn it off for now" after repeat crashes in its own process: Gridline stops loading it (its
// placeholder keeps its place and settings in every project); Plugin Manager turns it back on.
void turnOffForNow(App& a, const std::string& type);
// K-437: "Block internet access" for every instance of these hosted types (one plugin's formats, or
// several plugins at once); running instances are replaced and their windows open again.
void setHostedNetAccess(App& a, const std::vector<std::string>& types, host::NetAccess access);
// How a running instance of these types is kept off the internet (NetBlock.h; 0: none runs blocked).
int hostedNetworkGuard(App& a, const std::vector<std::string>& types);
// Every format of the plugin `type` belongs to (the Plugin Manager's group), `type` itself at least.
std::vector<std::string> pluginFormatsOf(const std::string& type);
// Why "Block internet access" cannot be offered here (untranslated, for i18n::tr), nullptr when it can.
const char* netBlockUnavailableReason();
// How a blocked plugin's process is kept off the internet, for people (untranslated).
const char* netGuardText(int guard);

// Plugin windows of installed plugins (PluginWindow.cpp). An installed
// plugin opens as itself: its own interface at the top of a Gridline window,
// a compact control bar under it (presets, bypass, sandbox, generic, CPU /
// latency, settings) and the settings pages unfolding under the bar. Only
// plugins without an interface (or with the generic editor chosen) use
// Gridline's parameter panel.
bool openHostedEditor(App& a, const PluginTarget& t);  // false (with a toast) when it cannot open
// K-112 (any layout; Studio never calls them): a plugin window set aside without closing it. It
// leaves the screen, its interface and instance keep running, and it comes back where it was when
// its last reason is cleared. Reasons are bits, so the person's "hide all" and a layout's own rule
// (only the selected track's windows) do not undo each other. Sandboxed interfaces (shown in the
// sandbox's own window) are never set aside. False: no such window, or a sandboxed one.
// 0.7.8: kHideCovered: a Gridline dialog (or, where overlays cannot get windows of their own, a menu,
// popup, tooltip or notice) is open over the window: it steps aside until that closes (PluginWindow.cpp).
// 0.8.0 (K-404): kHideChain: inline Device chain slot collapsed, scrolled off-screen, panel closed or minimized.
enum HostedEditorHide : unsigned { kHideAll = 1u, kHideTrack = 2u, kHideCovered = 4u, kHideChain = 8u, kHideAny = ~0u };
bool setHostedEditorHidden(const PluginTarget& t, bool hidden, unsigned reasons = kHideAny);
bool hostedEditorHidden(const PluginTarget& t);
std::vector<PluginTarget> openHostedEditorTargets();  // every open plugin window, shown or set aside
// "Hide or show plugin windows": sets every shown window aside, or (none shown) brings back the
// ones set aside by it. Returns true when it hid them.
bool toggleHostedEditorsHidden();
// K-112: how a layout runs installed plugins' windows. A layout that wants it calls
// setPluginWindowPolicy every frame (managed = true); when no layout has called it since the last
// frame, nothing below applies and every window it set aside comes back (Studio: as before).
struct PluginWindowPolicy {
  bool managed = false;
  bool openOnLoad = true;    // a plugin put on a track here (Document::onPluginPlaced: not undo, redo or a collaborator) opens its window
  bool several = true;       // off: opening a plugin window closes the others
  bool selectedOnly = true;  // when the selected track changes, only its plugins' windows show (others set aside)
  ObjectId channel = kNoId;  // the selected track: its channel ...
  ObjectId mixer = kNoId;    // ... and the mixer track its chain runs through
};
bool pluginWindowPolicyManaged();  // a layout called setPluginWindowPolicy last frame
bool hostedEditorOpen(const PluginTarget& t);
// K-472 V3: the hosted plugins whose stored state is older than their last change (a change reported and not
// read yet; a slow plugin read only on Save), oldest first: their names and since when (UTC seconds). Versions and
// the live copy's sidecar name them, so a recovery can tell which plugins come back with an older state.
struct StaleState {
  std::string name;
  int64_t since = 0;
};
std::vector<StaleState> staleHostedStates(App& a);
// The longest time the interface stood still since the last call while an installed plugin opened or
// closed its interface (its own code runs on the interface's thread then), in ms; name and what
// ("opening", "closing") say whose. 0 when none.
uint32_t takeHostedUiWait(std::string& name, std::string& what);
// GitHub #66: the plugin's own window is open and may be played or changed right now: the
// pointer is over it, it has the keyboard, or Gridline cannot tell (a sandbox's own window, a
// window of its own on Wayland). Set aside, or open behind other windows untouched: false.
bool hostedEditorEngaged(const PluginTarget& t);
// J-111g: the plugin window the mouse pointer is over (collaborators' cursors):
// its plugin and the pointer's fraction of the window. False when none.
bool hostedEditorUnderMouse(PluginTarget& t, float& fx, float& fy);
void closeHostedEditor(App& a, const PluginTarget& t, const char* why = nullptr);  // why: for the debug log
// K-9 dev: every open plugin window with its native window ids and the plugin's rectangle, to stdout.
void devPrintPluginWindows(int frame);
// Stress tests: the longest plugin window idle and frame gap since the last call, and each window's
// size, resize requests taken and whether its plugin answers, to stdout ("plugwin frame N: stalls ...").
void devPrintPluginStalls(App& a, int frame);
// Dev (GitHub issue 7): a drag inside the first open plugin window's interface (container point x, y,
// up and down for `seconds`), as the mouse does it (macOS). False when there is none or no support.
bool devDragHostedEditor(int x, int y, double seconds);
// 0.7.8 (tests): the first plugin window moved to (x, y) of the main window's client area, OS units.
bool devMoveHostedEditor(int x, int y);
void closeAllHostedEditors(App& a);
// K-37: at quit, before the system windows go: interfaces still closing are given a last, bounded
// wait and their windows are destroyed now (later, the plugin instance going away would do that
// with SDL and the display already shut down).
void settleClosingHostedEditors();
// K-37: a bridged interface never came back: the helper thread is still inside the bridge, and the
// bridge's own threads end the process when its statics go. The process leaves without static teardown.
bool hostedEditorAbandoned();
// Window events for plugin windows (input to their control bar, close,
// resize). Returns true when the event belonged to one.
bool hostedEditorEvent(App& a, const SDL_Event& ev);
// After the main window is presented: draws the control bars of open plugin
// windows (each in its own GL / ImGui context; the main one is restored).
void renderHostedEditors(App& a);
// Each frame before windows are drawn: a request to show an installed
// plugin (App::settingsChannel / App::fxEditor) opens its own interface
// instead of Gridline's panel, unless the plugin has none, the generic
// editor is chosen, or the panel was asked for explicitly.
void routePluginWindows(App& a);
// The plugin window of a target is showing (native window or Gridline panel).
bool pluginWindowShown(App& a, const PluginTarget& t);
// K-297 (round 9): the plugin windows open now as {owner, slot} (slot -1: a channel's instrument), in
// the order they opened (the instrument and effect windows last), for the project (Song::pluginWindows).
std::vector<std::pair<ObjectId, int>> openPluginWindowList(App& a);
// A project just opened: its saved plugin windows open again (the last instrument and effect ones as
// the instrument and effect windows; installed plugins' other windows once their plugins run).
void reopenPluginWindowList(App& a, const std::vector<std::pair<ObjectId, int>>& list);
// K-314 (A-01): each frame; the instrument window open outside the Tracker is kept while the Tracker's
// lower band uses App::settingsChannel, saved from there, and open again once the Tracker is left.
void trackerChannelFrame(App& a);
// Channel button / mixer slot: shows or hides the target's plugin window.
void togglePluginWindow(App& a, const PluginTarget& t);
// Gridline's own panel for an installed plugin (generic parameters,
// processing, settings), asked for explicitly.
void showHostedPanel(App& a, const PluginTarget& t);
// Screen capture of an open plugin window, our own window only (dev checks).
bool screenshotHostedEditor(const PluginTarget& t, const std::string& pngPath);
// Dev checks: logs requested / resulting sizes of plugin windows to stderr;
// the settings panel of new plugin windows starts unfolded on `page` (-1: folded).
void setPluginWindowLog(bool on);
void setPluginWindowUiScale(float scale);  // K-35: the main window's interface scale (each frame)
void setPluginWindowPanel(int page);
// Dev checks: plugin windows are resized to w x h (as by the user) shortly after opening.
void setPluginWindowDevResize(int w, int h);
// Dev checks: a control bar button ("generic", "sandbox", "settings") pressed shortly after opening.
void setPluginWindowDevAction(const std::string& action);
// Dev measurement (--frame-stats): plugin interfaces' drawing is counted.
void setPluginWindowDrawStats(bool on);
// Dev check (J-66): Space typed into the first plugin window's interface.
void setPluginWindowDevKeys(bool on);

// 0.7.8: installed plugins' interfaces inside Gridline. By default (Settings > Interface, "Open
// installed plugins": Inside Gridline) an installed plugin's own interface sits in its plugin window
// inside the main window, under Gridline's header, like a built-in editor: it moves, scrolls,
// clips, closes, pops out and docks back with that window. A plugin can be put in a window of its
// own instead (its window menu), and back inside (its own window's bar); the choice is kept per
// plugin (HostOptions::window). Sandboxed interfaces on macOS (shown by the sandbox process) and
// Gridline on Wayland keep windows of their own.
namespace hostedui {
// K-476 M3 (touch to link): the installed plugin whose window is at main-window point (mx, my): its own
// window (title bar included) or its interface shown inside Gridline. False when none.
bool pluginWindowAtMainPoint(float mx, float my, PluginTarget& t);
// Which of Gridline's windows has the keyboard: 1 the main window, 2 an installed plugin's own window,
// 0 another (a detached panel, another program, or it cannot be told).
int keyboardWindow();
// The main window's top-left corner on the screen (dev reports; 0, 0 when unknown).
void mainWindowOrigin(int& x, int& y);
// K-437: the "Block internet access" controls for one plugin (all of `types`, its formats): the
// choice, what it means now, "allow until Gridline closes", and what it does not cover. `guard`:
// how its running instance is kept off the internet (NetBlock.h), 0 when none runs blocked.
void internetAccess(App& a, const std::vector<std::string>& types, const std::string& name, int guard, float width);
// Where the target's interface opens now: inside Gridline (true) or in a window of its own.
bool opensInside(App& a, const PluginTarget& t);
// The target's pane shows its own interface inside Gridline now (not Gridline's panel).
bool showsInterfaceInside(App& a, const PluginTarget& t);
// Shows the target's pane (its channel window or effect window; the Tracker's plugin window), with
// the interface in it.
void showInside(App& a, const PluginTarget& t);
// The person put this plugin inside Gridline (or in a window of its own): kept for the plugin, and
// its open interface moves there now.
void putInterfaceInside(App& a, const PluginTarget& t, bool inside);
// Inside the pane's body: the interface at its own size (opened on the first call, placed each frame).
void drawDockedInterface(App& a, const PluginTarget& t, float width);
// The width the pane's body needs for the target's interface (ImGui units), at least `fallback`.
float dockedWidth(App& a, const PluginTarget& t, float fallback);
// After ImGui::Render(): every docked interface is moved, clipped and holed for this frame (hidden
// when its pane did not draw it).
void placeDockedInterfaces();
// K-559: a file is dragged over an installed plugin's interface inside Gridline, nothing of Gridline's own between (app only).
bool fileOverDocked();
// A key, text or mouse event of one of Gridline's windows that holds a docked interface: true when
// the interface has the keyboard and the event is its own (the main loop drops it: keys the
// interface does not use come back to Gridline as before). A click on Gridline's part of the window
// takes the keyboard back for Gridline (false: the click goes on).
bool dockedKeyEvent(const SDL_Event& ev);
// Something of the main window that is typed into opened (the command palette) while the keyboard is in a
// plugin's interface, from a shortcut the interface passed on: the main window comes forward and takes
// the keyboard, so the next keys reach it and not the interface (whose copies would only move it).
void keyboardToMainWindow();
// The interfaces inside Gridline's own windows let go of the keyboard, as after a click beside them.
void dockedKeyboardBack();
// Dev (tests): in the first interface inside Gridline, a view like a plugin's takes the keyboard
// (native::devTestKeyView kinds: 0 passes keys on, 1 uses every key, 2 a text field, 3 a text field
// that takes the keyboard without a click); with `space`
// Space is then typed into it as the window system delivers it. False when there is none.
bool devDockedKey(int kind, bool space);
// Dev (screenshots, macOS): the main window as the window server shows it (interfaces inside it
// included), when it is on screen (GRIDLINE_DEV_SHOW_MAIN shows it in a hidden run).
bool devCaptureMainWindow(const std::string& pngPath);
// Dev (tests): a tooltip over the middle of the interfaces inside Gridline for that many frames.
void devCoverDocked(int frames);
// k078-collabplug: in a collaborative project, a plugin's state is written to the project only from
// the computer where it was touched (an edit in its interface, a preset, the pointer in it). A
// collaborator connected: the states touched here are written now, so they arrive with the project.
void collabFlushStates(App& a);
// K-472 V2: the plugin states waiting for their capture (0.4 s after a change) are read now, before a
// version is taken; slow plugins and collaborators' plugins are left alone.
void flushDueStates(App& a);
// Something here changed the plugin (a preset loaded through Gridline): its new state is written.
void collabTouch(App& a, const PluginTarget& t);

// K-404 part 2 (0.8.0): native view embedding inside Studio's Device chain.
struct ChainEmbedInfo {
  devchain::HostedSlotMode mode = devchain::HostedSlotMode::CompactCard;
  devchain::EmbedFallbackReason reason = devchain::EmbedFallbackReason::None;
  int nativeW = 0;         // negotiated native view width (window units)
  int nativeH = 0;         // negotiated native view height (window units)
  float logicalW = 0.0f;   // negotiated width in ImGui logical units
  float logicalH = 0.0f;   // negotiated height in ImGui logical units
  bool attached = false;   // real native child view is currently attached
  bool shown = false;      // native child view is currently visible (not covered/hidden)
  bool canResize = false;  // plugin supports dynamic resizing to fit panel height
};
// True when the plugin's floating window or standalone pane (###channelsettings / ###fxeditor) is
// open — false when only embedded inline inside Studio's Device chain (single-editor guarantee).
bool standaloneWindowOpen(App& a, const PluginTarget& t);
// Brings an open floating window / standalone pane to the front (unhiding if set aside).
void focusStandaloneWindow(App& a, const PluginTarget& t);
// Closes an open floating window / standalone pane so the Device chain can embed it inline.
void closeStandaloneWindow(App& a, const PluginTarget& t);
// True when the target's native interface is currently embedded inside Studio's Device chain.
bool isChainEmbedded(const PluginTarget& t);
// Immediately hides and detaches an inline Device chain native view.
void detachChainEmbed(const PluginTarget& t, const char* why = nullptr);
void detachAllChainEmbeds(const char* why = nullptr);
// Why the chain cannot open the plugin's interface inside it (None: it can, or may once tried); `loading`: only
// because the plugin is not there yet.
devchain::EmbedFallbackReason chainRefusal(App& a, const PluginTarget& t, bool* loading = nullptr);
// Evaluates embed eligibility & negotiated size for `availBodyH` (ImGui logical px) before laying
// out the Device chain row. Never creates or leaves an unshown editor attached.
ChainEmbedInfo probeChainEmbed(App& a, const PluginTarget& t, float availBodyH, float maxBodyW);
// Draws the Device chain inline native view slot at the current cursor, attaching or smoothly
// resizing the real native child view. The view is clipped to the bodyW x bodyH body; one taller
// than the body sits `scrollY` up (the card body scrolls). `topAlign`: at the body's top (else
// centred in it). Returns true if embedded (or opening); returns false if fallback to the compact
// card should be drawn this frame.
bool drawChainInterface(App& a, const PluginTarget& t, float bodyW, float bodyH, float maxBodyW, bool unclippedInViewport,
                        float scrollY = 0.0f, bool topAlign = true);
// K-404: in-process offscreen compositing of visible docked native child views into a top-down RGB
// screenshot buffer (pure AppKit view caching on macOS; zero screen-recording APIs; no-op elsewhere).
void compositeDockedViewsForScreenshot(SDL_Window* win, unsigned char* topDownRgb, int fbW, int fbH);
// K-142: tracks whether Gridline's main window is visible & unminimized/unoccluded. Becoming false
// immediately hides & detaches every inline Device chain native view so IdlePace returns to sleep.
void setMainWindowVisible(bool visible);
bool mainWindowVisible();
// K-142: true when any hosted editor is currently visible on screen (or an external sandbox window
// is actively in use). False lets IdlePace enter deep sleep cleanly.
bool hasVisibleHostedEditor();
// K-546: the timers and idle of plugin interfaces in this process (backend idle: CLAP timers and
// main-thread callbacks; the editor's idle: VST2 effEditIdle and the like), without drawing anything.
// The main loop calls it between its own frames, so an interface in use keeps its own rate while
// Gridline's window draws at its idle pace. UI thread.
void tickEditorTimers(App& a);
// K-142: true when a separate OS floating / external plugin window is open & shown (may remain
// visible even when Gridline's main window is hidden/occluded).
bool hasFloatingOrExternalEditor();
// Dev (tests): simulates Wayland (no native embedding) to test compact-card fallback on any OS.
void devSimulateWayland(bool on);
}  // namespace hostedui

// Plugin window body for hosted types: editor button, plugin info and the
// generic, searchable parameter list.
void drawHostedEditor(App& a, const PluginTarget& t, float width);
// K-112c: one generic parameter row of an installed plugin (name, value bar with the plugin's own
// value text; the Live layout's device band), and the parameter last changed in the plugin's own
// interface or such a row (-1 when none yet this session).
void hostedParamRow(App& a, const PluginTarget& t, int k, float width);
int hostedLastTouched(const PluginTarget& t);
// Page a plugin window opens on (0 parameters, 1 processing, 2 settings; dev checks).
void setHostedWrapperPage(int page);

}  // namespace gl
