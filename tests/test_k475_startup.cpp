// Gridline tests: K-475 A7c, the startup window and the screen-reader bridge (host/a11y/ScreenReader.h).
// The startup window waits, hidden, for the bridge only in a build with the bridge on Windows or macOS (the adapter
// subclasses the window before it is first shown); every other build starts exactly as before: the splash created
// as the run asks (shown, or hidden for --hidden) and nothing shown after the bridge. Built twice: without the bridge
// (k475_startup) and with it (k475_startup_bridge; on Linux the bridge never makes the window wait either).
#include "Check.h"
#include "host/a11y/ScreenReader.h"

using namespace gl;

int main() {
  namespace S = screenreader;
  expect(!S::splashWaitsForBridge(false, false), "A7c: no bridge, Linux: as before");
  expect(!S::splashWaitsForBridge(false, true), "A7c: no bridge, Windows or macOS: as before (the default build there)");
  expect(!S::splashWaitsForBridge(true, false), "A7c: the bridge on Linux: as before (the window is the main window, never a splash)");
  expect(S::splashWaitsForBridge(true, true), "A7c: the bridge on Windows or macOS: the splash waits, hidden, for it");
#if defined(GRIDLINE_A11Y_BRIDGE)
  expect(S::kBridgeBuilt, "A7c: this build has the bridge");
#else
  expect(!S::kBridgeBuilt, "A7c: this build has no bridge");
  expect(!S::kSplashWaitsForBridge, "A7c: so the startup window follows the old path");
#endif
#if !defined(_WIN32) && !defined(__APPLE__)
  expect(!S::kSplashWaitsForBridge, "A7c: on this system the startup window follows the old path with or without the bridge");
#endif
  return finish();
}
