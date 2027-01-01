// Gridline: the X11 pinch selection keeps every XInput 2 event the window already selected.
//
// SDL3 (also under the SDL2 compatibility library) selects its own XInput 2 button, motion, key and focus
// events on the program's window for all devices. XISelectEvents replaces a window's mask for a device, so a
// pinch selection that sends only the pinch bits for all devices leaves the window without clicks or keys.
// This creates a window on the X display (Xvfb in the test runs), selects what SDL3 selects, adds the pinch
// events and reads the selection back. Without an X display (or without XInput 2.4) it is not checked.
#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "Check.h"
#include "app/LinuxGestures.h"

namespace {

// XInput 2 numbers (XI2.h), loaded at runtime like the app does: no compile-time X headers.
constexpr int kAllDevices = 0, kAllMasterDevices = 1;
constexpr int kKeyPress = 2, kKeyRelease = 3, kButtonPress = 4, kButtonRelease = 5, kMotion = 6, kEnter = 7, kLeave = 8,
              kFocusIn = 9, kFocusOut = 10;
constexpr int kPinchBegin = 27, kPinchUpdate = 28, kPinchEnd = 29;

struct XiMask {
  int deviceid;
  int mask_len;
  unsigned char* mask;
};

struct X {
  void* x11 = nullptr;
  void* xi = nullptr;
  void* (*openDisplay)(const char*) = nullptr;
  int (*closeDisplay)(void*) = nullptr;
  unsigned long (*defaultRoot)(void*) = nullptr;
  unsigned long (*createSimpleWindow)(void*, unsigned long, int, int, unsigned, unsigned, unsigned, unsigned long, unsigned long) = nullptr;
  int (*destroyWindow)(void*, unsigned long) = nullptr;
  int (*sync)(void*, int) = nullptr;
  int (*xfree)(void*) = nullptr;
  int (*queryVersion)(void*, int*, int*) = nullptr;
  int (*selectEvents)(void*, unsigned long, XiMask*, int) = nullptr;
  XiMask* (*getSelectedEvents)(void*, unsigned long, int*) = nullptr;

  bool load() {
    x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
    xi = dlopen("libXi.so.6", RTLD_LAZY | RTLD_LOCAL);
    if (!x11 || !xi) return false;
    openDisplay = reinterpret_cast<decltype(openDisplay)>(dlsym(x11, "XOpenDisplay"));
    closeDisplay = reinterpret_cast<decltype(closeDisplay)>(dlsym(x11, "XCloseDisplay"));
    defaultRoot = reinterpret_cast<decltype(defaultRoot)>(dlsym(x11, "XDefaultRootWindow"));
    createSimpleWindow = reinterpret_cast<decltype(createSimpleWindow)>(dlsym(x11, "XCreateSimpleWindow"));
    destroyWindow = reinterpret_cast<decltype(destroyWindow)>(dlsym(x11, "XDestroyWindow"));
    sync = reinterpret_cast<decltype(sync)>(dlsym(x11, "XSync"));
    xfree = reinterpret_cast<decltype(xfree)>(dlsym(x11, "XFree"));
    queryVersion = reinterpret_cast<decltype(queryVersion)>(dlsym(xi, "XIQueryVersion"));
    selectEvents = reinterpret_cast<decltype(selectEvents)>(dlsym(xi, "XISelectEvents"));
    getSelectedEvents = reinterpret_cast<decltype(getSelectedEvents)>(dlsym(xi, "XIGetSelectedEvents"));
    return openDisplay && closeDisplay && defaultRoot && createSimpleWindow && destroyWindow && sync && xfree && queryVersion &&
           selectEvents && getSelectedEvents;
  }
};

X gX;

void select(void* dpy, unsigned long win, int device, std::initializer_list<int> bits) {
  unsigned char m[8] = {};
  for (int b : bits) m[b >> 3] |= static_cast<unsigned char>(1u << (b & 7));
  XiMask em{device, static_cast<int>(sizeof m), m};
  gX.selectEvents(dpy, win, &em, 1);
  gX.sync(dpy, 0);
}

// The bits the window selects for `device` (read back from the server).
std::vector<bool> selected(void* dpy, unsigned long win, int device) {
  std::vector<bool> out(64, false);
  int n = 0;
  XiMask* masks = gX.getSelectedEvents(dpy, win, &n);
  for (int i = 0; masks && i < n; ++i) {
    if (masks[i].deviceid != device) continue;
    for (int b = 0; b < 64 && (b >> 3) < masks[i].mask_len; ++b) out[static_cast<size_t>(b)] = (masks[i].mask[b >> 3] >> (b & 7)) & 1;
  }
  if (masks) gX.xfree(masks);
  return out;
}

bool all(const std::vector<bool>& s, std::initializer_list<int> bits) {
  for (int b : bits)
    if (!s[static_cast<size_t>(b)]) return false;
  return true;
}

bool none(const std::vector<bool>& s, std::initializer_list<int> bits) {
  for (int b : bits)
    if (s[static_cast<size_t>(b)]) return false;
  return true;
}

}  // namespace

int main() {
  using gl::linuxgestures::addX11PinchSelection;
  expect(!addX11PinchSelection(nullptr, 0), "no display: nothing is selected");
  if (!std::getenv("DISPLAY") || !gX.load()) {
    std::printf("# not checked: no X display or no libX11/libXi here\n");
    return finish();
  }
  void* dpy = gX.openDisplay(nullptr);
  if (!dpy) {
    std::printf("# not checked: the X display does not open\n");
    return finish();
  }
  int major = 2, minor = 4;
  if (gX.queryVersion(dpy, &major, &minor) != 0 || major < 2 || (major == 2 && minor < 4)) {
    std::printf("# not checked: the X server has XInput %d.%d (pinch needs 2.4)\n", major, minor);
    gX.closeDisplay(dpy);
    return finish();
  }
  const std::initializer_list<int> sdl3 = {kKeyPress, kKeyRelease, kButtonPress, kButtonRelease, kMotion, kEnter, kLeave, kFocusIn, kFocusOut};
  const std::initializer_list<int> pinch = {kPinchBegin, kPinchUpdate, kPinchEnd};
  const unsigned long root = gX.defaultRoot(dpy);

  {  // 1. What SDL3 selects for all devices stays selected; the pinch events join it.
    const unsigned long w = gX.createSimpleWindow(dpy, root, 0, 0, 64, 64, 0, 0, 0);
    select(dpy, w, kAllDevices, sdl3);
    expect(all(selected(dpy, w, kAllDevices), sdl3), "setup: the window selects SDL3's events for all devices");
    expect(addX11PinchSelection(dpy, w), "the pinch selection is made");
    gX.sync(dpy, 0);
    const auto s = selected(dpy, w, kAllDevices);
    expect(all(s, {kButtonPress, kButtonRelease, kMotion}), "clicks and pointer motion stay selected");
    expect(all(s, {kKeyPress, kKeyRelease, kFocusIn, kFocusOut, kEnter, kLeave}), "keys, focus, enter and leave stay selected");
    expect(all(s, pinch), "the pinch events are selected too");
    expect(addX11PinchSelection(dpy, w), "a second pinch selection is made");
    gX.sync(dpy, 0);
    const auto s2 = selected(dpy, w, kAllDevices);
    expect(all(s2, sdl3) && all(s2, pinch), "a second selection changes nothing");
    gX.destroyWindow(dpy, w);
  }
  {  // 2. A selection for the master devices is left as it is.
    const unsigned long w = gX.createSimpleWindow(dpy, root, 0, 0, 64, 64, 0, 0, 0);
    select(dpy, w, kAllMasterDevices, {kButtonPress, kButtonRelease, kMotion});
    expect(addX11PinchSelection(dpy, w), "the pinch selection is made (master devices selected)");
    gX.sync(dpy, 0);
    expect(all(selected(dpy, w, kAllMasterDevices), {kButtonPress, kButtonRelease, kMotion}), "the master devices' selection stays");
    expect(all(selected(dpy, w, kAllDevices), pinch), "the pinch events are selected for all devices");
    gX.destroyWindow(dpy, w);
  }
  {  // 3. A window with nothing selected (SDL2 on its own): the pinch events only.
    const unsigned long w = gX.createSimpleWindow(dpy, root, 0, 0, 64, 64, 0, 0, 0);
    expect(addX11PinchSelection(dpy, w), "the pinch selection is made (nothing selected before)");
    gX.sync(dpy, 0);
    const auto s = selected(dpy, w, kAllDevices);
    expect(all(s, pinch) && none(s, sdl3), "only the pinch events are selected");
    gX.destroyWindow(dpy, w);
  }
  gX.closeDisplay(dpy);
  return finish();
}
