// Gridline - K-475 A7: screen readers. Hands the accessibility tree (app/A11yTree, flattened by
// core/A11yPlatform) to the platform through the bridge (rust/a11y_bridge, AccessKit) while a screen reader
// listens. The Gridline app only: never built into gridline_core, gridline_ui or a plugin (cmake/GridlineA11y.cmake
// checks every target, tests/k475_a7_plugins.py every plugin file). Built without the bridge (GRIDLINE_A11Y=OFF,
// or no cargo) every call does nothing. Interface thread only; nothing here runs on the audio thread.
#pragma once

struct SDL_Window;

namespace gl::screenreader {

// K-475 A7c: whether the startup window waits, hidden, for the bridge before it is first shown. Only a build with the
// bridge on Windows or macOS (where the adapter subclasses the window); every other build starts exactly as before.
constexpr bool splashWaitsForBridge(bool bridgeBuilt, bool windowsOrMac) { return bridgeBuilt && windowsOrMac; }
#if defined(GRIDLINE_A11Y_BRIDGE)
constexpr bool kBridgeBuilt = true;
#else
constexpr bool kBridgeBuilt = false;
#endif
#if defined(_WIN32) || defined(__APPLE__)
constexpr bool kSplashWaitsForBridge = splashWaitsForBridge(kBridgeBuilt, true);
#else
constexpr bool kSplashWaitsForBridge = splashWaitsForBridge(kBridgeBuilt, false);
#endif

bool available();                   // built with the bridge and an adapter for this system
const char* platform();             // "accesskit_unix", ..., "none"
// After the window exists (GRIDLINE_NO_SCREEN_READER=1: not started). `hiddenRun`: the window is never shown (tests),
// so it never has the system's focus; it counts as the window in front (a reader reports focus only in that one).
void start(SDL_Window* mainWindow, bool hiddenRun);
// K-475 A7b: once a frame right after ImGui::NewFrame (before any window is drawn): the screen reader's requests
// (focus, click, steps, values, scroll) go to their controls through the same paths as keys and clicks.
void beginFrame();
void frame();                       // once a frame, after a11ytree::endFrame
void stop();                        // before the window goes
bool listening();                   // a screen reader is listening now
// dev input `a11y reader`: SCREEN_READER platform=<p> listening=<0|1> sent=<updates> full=<full updates> nodes=<n> actions=<n> windows=<n>
void printState();

}  // namespace gl::screenreader
