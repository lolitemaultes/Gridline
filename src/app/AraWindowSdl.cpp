// Gridline — K-91: the ARA plug-ins' own windows as SDL windows (the program only: the plugin
// builds link the interface without SDL, so AraUi.cpp reaches these through WindowHooks).
#include <SDL.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#if defined(__APPLE__)
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <unistd.h>
#include <objc/message.h>
#include <objc/runtime.h>
#endif
#include "../host/ui/NativeView.h"
#include "AraUi.h"
#include "SysWm.h"  // (last: X11's None, Bool, ... macros would replace Gridline's own names)

namespace gl::araui {

namespace {

host::native::Window nativeOf(SDL_Window* w) {
  host::native::Window n;
  SDL_SysWMinfo info;
  SDL_VERSION(&info.version);
  if (!w || !SDL_GetWindowWMInfo(w, &info)) return n;
#if defined(__APPLE__)
  if (info.subsystem == SDL_SYSWM_COCOA) n.handle = static_cast<void*>(info.info.cocoa.window);
#elif defined(_WIN32)
  if (info.subsystem == SDL_SYSWM_WINDOWS) n.handle = static_cast<void*>(info.info.win.window);
#elif defined(SDL_VIDEO_DRIVER_X11)
  if (info.subsystem == SDL_SYSWM_X11) {
    n.display = static_cast<void*>(info.info.x11.display);
    n.handle = reinterpret_cast<void*>(static_cast<uintptr_t>(info.info.x11.window));
  }
#endif
  return n;
}

void* create(const std::string& title, int w, int h, bool resizable, host::native::Window* out, std::string* err) {
  SDL_Window* main = SDL_GL_GetCurrentWindow();
  const bool hidden = main && (SDL_GetWindowFlags(main) & SDL_WINDOW_HIDDEN) != 0;  // --hidden runs: never on screen
  SDL_Window* win = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h,
                                     (hidden ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN) | (resizable ? SDL_WINDOW_RESIZABLE : 0));
  if (!win) {
    if (err) *err = SDL_GetError();
    return nullptr;
  }
  if (out) *out = nativeOf(win);
  return win;
}

void destroy(void* win) { SDL_DestroyWindow(static_cast<SDL_Window*>(win)); }
void raise(void* win) { SDL_RaiseWindow(static_cast<SDL_Window*>(win)); }
int shown(void* win) { return (SDL_GetWindowFlags(static_cast<SDL_Window*>(win)) & SDL_WINDOW_SHOWN) != 0 ? 1 : 0; }
long systemId(void* win) {
#if defined(__APPLE__)
  const host::native::Window n = nativeOf(static_cast<SDL_Window*>(win));  // an NSWindow: its windowNumber
  if (!n.handle) return -1;
  using Fn = long (*)(void*, SEL);
  return reinterpret_cast<Fn>(objc_msgSend)(n.handle, sel_registerName("windowNumber"));
#else
  return static_cast<long>(reinterpret_cast<uintptr_t>(nativeOf(static_cast<SDL_Window*>(win)).handle));
#endif
}

// K-465 (dev checks): the window as the window server composites it, into a binary PPM. Only Gridline's own
// window (a process may always read its own windows' pixels; no screen recording). macOS only.
bool shot(void* win, const std::string& path) {
#if defined(__APPLE__)
  const long id = systemId(win);
  using CreateFn = CGImageRef (*)(CGRect, CGWindowListOption, CGWindowID, CGWindowImageOption);
  auto create = reinterpret_cast<CreateFn>(dlsym(RTLD_DEFAULT, "CGWindowListCreateImage"));  // obsolete in the newest SDK, present at run time
  if (id <= 0 || !create) return false;
  CGImageRef img = create(CGRectNull, kCGWindowListOptionIncludingWindow, static_cast<CGWindowID>(id), kCGWindowImageBoundsIgnoreFraming);
  if (!img) return false;
  const size_t w = CGImageGetWidth(img), h = CGImageGetHeight(img);
  std::string px(w * h * 4, '\0');
  CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
  CGContextRef cx = CGBitmapContextCreate(&px[0], w, h, 8, w * 4, cs, static_cast<CGBitmapInfo>(kCGImageAlphaNoneSkipLast));
  if (cx) CGContextDrawImage(cx, CGRectMake(0, 0, static_cast<CGFloat>(w), static_cast<CGFloat>(h)), img);
  if (cx) CGContextRelease(cx);
  CGColorSpaceRelease(cs);
  CGImageRelease(img);
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if (!f || !w || !h) {
    if (f) std::fclose(f);
    return false;
  }
  std::fprintf(f, "P6\n%zu %zu\n255\n", w, h);
  for (size_t i = 0; i < w * h; ++i) std::fwrite(&px[i * 4], 1, 3, f);
  std::fclose(f);
  return true;
#else
  (void)win, (void)path;
  return false;
#endif
}

bool mouse(void* win, int kind, double x, double y) {
#if defined(__APPLE__)
  const host::native::Window n = nativeOf(static_cast<SDL_Window*>(win));
  if (!n.handle) return false;
  id w = static_cast<id>(n.handle);
  using FrameFn = CGRect (*)(id, SEL);
  using DoubleFn = double (*)(id, SEL);
  using LongFn = long (*)(id, SEL);
#if defined(__x86_64__)
  const CGRect fr = reinterpret_cast<FrameFn>(objc_msgSend_stret)(w, sel_registerName("frame"));
#else
  const CGRect fr = reinterpret_cast<FrameFn>(objc_msgSend)(w, sel_registerName("frame"));
#endif
  const double scale = reinterpret_cast<DoubleFn>(objc_msgSend)(w, sel_registerName("backingScaleFactor"));
  const double sc = scale > 0 ? scale : 1.0;
  const CGPoint at = CGPointMake(x / sc, fr.size.height - y / sc);  // window base coordinates (bottom left)
  const long type = kind == 0 ? 1 : kind == 1 ? 6 : 2;  // NSEventTypeLeftMouseDown / LeftMouseDragged / LeftMouseUp
  id info = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSProcessInfo")), sel_registerName("processInfo"));
  const double t = reinterpret_cast<DoubleFn>(objc_msgSend)(info, sel_registerName("systemUptime"));
  using MakeFn = id (*)(id, SEL, long, CGPoint, unsigned long, double, long, id, long, long, float);
  id ev = reinterpret_cast<MakeFn>(objc_msgSend)(
      reinterpret_cast<id>(objc_getClass("NSEvent")),
      sel_registerName("mouseEventWithType:location:modifierFlags:timestamp:windowNumber:context:eventNumber:clickCount:pressure:"), type, at, 0ul, t,
      reinterpret_cast<LongFn>(objc_msgSend)(w, sel_registerName("windowNumber")), nullptr, 0l, 1l, kind == 2 ? 0.f : 1.f);
  if (!ev) return false;
  // Queued, not sent: a plug-in that tracks the mouse in a loop of its own after the press reads the rest of
  // the gesture from the queue (sending the press directly waited there for a release that never came).
  id app = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSApplication")), sel_registerName("sharedApplication"));
  reinterpret_cast<void (*)(id, SEL, id, signed char)>(objc_msgSend)(app, sel_registerName("postEvent:atStart:"), ev, 0);
  return true;
#else
  (void)win, (void)kind, (void)x, (void)y;
  return false;
#endif
}

// Dev checks: any input event (see WindowHooks::Input), in process only. Mouse events are queued (a plug-in
// tracking the mouse in its own loop reads the rest of the gesture from the queue); keys and the wheel go to
// the window itself (keys: made key first).
std::atomic<long> gPressWindow{0};  // a press left open by "ara press" (dev checks)

bool input(void* win, const WindowHooks::Input& e) {
#if defined(__APPLE__)
  const host::native::Window n = nativeOf(static_cast<SDL_Window*>(win));
  if (!n.handle) return false;
  id w = static_cast<id>(n.handle);
  using FrameFn = CGRect (*)(id, SEL);
  using DoubleFn = double (*)(id, SEL);
  using LongFn = long (*)(id, SEL);
#if defined(__x86_64__)
  const CGRect fr = reinterpret_cast<FrameFn>(objc_msgSend_stret)(w, sel_registerName("frame"));
#else
  const CGRect fr = reinterpret_cast<FrameFn>(objc_msgSend)(w, sel_registerName("frame"));
#endif
  const double scale = reinterpret_cast<DoubleFn>(objc_msgSend)(w, sel_registerName("backingScaleFactor"));
  const double sc = scale > 0 ? scale : 1.0;
  const CGPoint at = CGPointMake(e.x / sc, fr.size.height - e.y / sc);
  unsigned long flags = 0;
  if (e.mods & 1) flags |= 1ul << 17;
  if (e.mods & 2) flags |= 1ul << 18;
  if (e.mods & 4) flags |= 1ul << 19;
  if (e.mods & 8) flags |= 1ul << 20;
  id info = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSProcessInfo")), sel_registerName("processInfo"));
  const double t = reinterpret_cast<DoubleFn>(objc_msgSend)(info, sel_registerName("systemUptime"));
  const long wn = reinterpret_cast<LongFn>(objc_msgSend)(w, sel_registerName("windowNumber"));
  if (e.kind == 8) gPressWindow = wn;
  id app = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSApplication")), sel_registerName("sharedApplication"));
  if (e.kind == 6) {  // a key: down and up, sent to the window
    reinterpret_cast<void (*)(id, SEL)>(objc_msgSend)(w, sel_registerName("makeKeyWindow"));
    id str = reinterpret_cast<id (*)(id, SEL, const char*)>(objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSString")),
                                                                         sel_registerName("stringWithUTF8String:"), e.chars.c_str());
    using KeyFn = id (*)(id, SEL, long, CGPoint, unsigned long, double, long, id, id, id, signed char, unsigned short);
    bool ok = true;
    for (long type : {10l, 11l}) {
      id ev = reinterpret_cast<KeyFn>(objc_msgSend)(
          reinterpret_cast<id>(objc_getClass("NSEvent")),
          sel_registerName("keyEventWithType:location:modifierFlags:timestamp:windowNumber:context:characters:charactersIgnoringModifiers:isARepeat:keyCode:"),
          type, CGPointMake(0, 0), flags, t, wn, nullptr, str, str, 0, static_cast<unsigned short>(e.keyCode));
      if (!ev) ok = false;
      else reinterpret_cast<void (*)(id, SEL, id)>(objc_msgSend)(w, sel_registerName("sendEvent:"), ev);
    }
    return ok;
  }
  if (e.kind == 7) {  // the wheel: a scroll event at the window's point, given to the window
    CGEventRef cg = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitLine, 1, static_cast<int32_t>(std::lround(e.wheel)));
    if (!cg) return false;
    const CGRect mainB = CGDisplayBounds(CGMainDisplayID());
    CGEventSetLocation(cg, CGPointMake(fr.origin.x + at.x, mainB.size.height - (fr.origin.y + at.y)));
    CGEventSetFlags(cg, static_cast<CGEventFlags>(flags));
    id ev = reinterpret_cast<id (*)(id, SEL, CGEventRef)>(objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSEvent")), sel_registerName("eventWithCGEvent:"), cg);
    CFRelease(cg);
    if (!ev) return false;
    reinterpret_cast<void (*)(id, SEL, id)>(objc_msgSend)(w, sel_registerName("sendEvent:"), ev);
    return true;
  }
  const long type = e.kind == 0 || e.kind == 8 ? 1 : e.kind == 1 ? 6 : e.kind == 2 ? 2 : e.kind == 3 ? 3 : e.kind == 4 ? 4 : 5;
  const bool up = e.kind == 2 || e.kind == 4 || e.kind == 5;
  using MakeFn = id (*)(id, SEL, long, CGPoint, unsigned long, double, long, id, long, long, float);
  id ev = reinterpret_cast<MakeFn>(objc_msgSend)(
      reinterpret_cast<id>(objc_getClass("NSEvent")),
      sel_registerName("mouseEventWithType:location:modifierFlags:timestamp:windowNumber:context:eventNumber:clickCount:pressure:"), type, at, flags, t, wn,
      nullptr, 0l, e.kind == 5 ? 0l : static_cast<long>(e.clicks), up ? 0.f : 1.f);
  if (!ev) return false;
  reinterpret_cast<void (*)(id, SEL, id, signed char)>(objc_msgSend)(app, sel_registerName("postEvent:atStart:"), ev, 0);
  return true;
#else
  (void)win, (void)e;
  return false;
#endif
}

#if defined(__APPLE__)
std::string gMenuDump;  // where the menus a plug-in pops up are written (dev checks), empty: off
int gMenuCount = 0;

std::string nsText(id s) {
  if (!s) return {};
  const char* c = reinterpret_cast<const char* (*)(id, SEL)>(objc_msgSend)(s, sel_registerName("UTF8String"));
  return c ? c : "";
}

void dumpMenu(std::FILE* f, id menu, int depth) {
  using LongFn = long (*)(id, SEL);
  const long n = reinterpret_cast<LongFn>(objc_msgSend)(menu, sel_registerName("numberOfItems"));
  for (long i = 0; i < n; ++i) {
    id it = reinterpret_cast<id (*)(id, SEL, long)>(objc_msgSend)(menu, sel_registerName("itemAtIndex:"), i);
    if (!it) continue;
    const bool sep = reinterpret_cast<signed char (*)(id, SEL)>(objc_msgSend)(it, sel_registerName("isSeparatorItem"));
    const bool en = reinterpret_cast<signed char (*)(id, SEL)>(objc_msgSend)(it, sel_registerName("isEnabled"));
    const long st = reinterpret_cast<LongFn>(objc_msgSend)(it, sel_registerName("state"));
    const std::string key = nsText(reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(it, sel_registerName("keyEquivalent")));
    const unsigned long km = static_cast<unsigned long>(reinterpret_cast<LongFn>(objc_msgSend)(it, sel_registerName("keyEquivalentModifierMask")));
    std::fprintf(f, "%*s%s%s%s", depth * 2, "", sep ? "----" : nsText(reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(it, sel_registerName("title"))).c_str(),
                 en || sep ? "" : " (disabled)", st == 1 ? " [on]" : "");
    if (!key.empty())
      std::fprintf(f, "   key %s%s%s%s%s", (km & (1ul << 20)) ? "cmd+" : "", (km & (1ul << 19)) ? "alt+" : "", (km & (1ul << 18)) ? "ctrl+" : "",
                   (km & (1ul << 17)) ? "shift+" : "", key.c_str());
    std::fprintf(f, "\n");
    if (id sub = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(it, sel_registerName("submenu"))) dumpMenu(f, sub, depth + 1);
  }
}

// The menu's own window (our process, a menu layer) as a PPM next to the dump.
void shotMenuWindows(const std::string& base, int minLayer = 20) {
  CFArrayRef list = CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly, kCGNullWindowID);
  if (!list) return;
  using CreateFn = CGImageRef (*)(CGRect, CGWindowListOption, CGWindowID, CGWindowImageOption);
  auto create = reinterpret_cast<CreateFn>(dlsym(RTLD_DEFAULT, "CGWindowListCreateImage"));
  const int pid = getpid();
  int k = 0;
  for (CFIndex i = 0; i < CFArrayGetCount(list) && create; ++i) {
    auto d = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(list, i));
    int owner = 0, layer = 0;
    long num = 0;
    CFNumberGetValue(static_cast<CFNumberRef>(CFDictionaryGetValue(d, kCGWindowOwnerPID)), kCFNumberIntType, &owner);
    CFNumberGetValue(static_cast<CFNumberRef>(CFDictionaryGetValue(d, kCGWindowLayer)), kCFNumberIntType, &layer);
    CFNumberGetValue(static_cast<CFNumberRef>(CFDictionaryGetValue(d, kCGWindowNumber)), kCFNumberLongType, &num);
    if (owner != pid || layer < minLayer) continue;
    CGImageRef img = create(CGRectNull, kCGWindowListOptionIncludingWindow, static_cast<CGWindowID>(num), kCGWindowImageBoundsIgnoreFraming);
    if (!img) continue;
    const size_t w = CGImageGetWidth(img), h = CGImageGetHeight(img);
    std::string px(w * h * 4, '\0');
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef cx = CGBitmapContextCreate(&px[0], w, h, 8, w * 4, cs, static_cast<CGBitmapInfo>(kCGImageAlphaNoneSkipLast));
    if (cx) CGContextDrawImage(cx, CGRectMake(0, 0, static_cast<CGFloat>(w), static_cast<CGFloat>(h)), img), CGContextRelease(cx);
    CGColorSpaceRelease(cs);
    CGImageRelease(img);
    if (std::FILE* f = std::fopen((base + "-" + std::to_string(k++) + "-layer" + std::to_string(layer) + ".ppm").c_str(), "wb")) {
      std::fprintf(f, "P6\n%zu %zu\n255\n", w, h);
      for (size_t q = 0; q < w * h; ++q) std::fwrite(&px[q * 4], 1, 3, f);
      std::fclose(f);
    }
  }
  CFRelease(list);
}

// Dev checks: every menu a plug-in window pops up is written to `path` (titles, states, key equivalents, the
// menu's own window as a picture) and closed again a moment later, so a scripted run never waits in it.
void menuDump(const std::string& path) {
  static bool installed = false;
  gMenuDump = path;
  if (installed || path.empty()) return;
  installed = true;
  id nc = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSNotificationCenter")), sel_registerName("defaultCenter"));
  id name = reinterpret_cast<id (*)(id, SEL, const char*)>(objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSString")), sel_registerName("stringWithUTF8String:"),
                                                                        "NSMenuDidBeginTrackingNotification");
  void (^block)(id) = ^(id note) {
    id menu = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(note, sel_registerName("object"));
    if (!menu || gMenuDump.empty()) return;
    const int k = ++gMenuCount;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 300 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
      if (std::FILE* f = std::fopen(gMenuDump.c_str(), "a")) {
        std::fprintf(f, "==== menu %d\n", k);
        dumpMenu(f, menu, 0);
        std::fclose(f);
      }
      shotMenuWindows(gMenuDump + ".menu" + std::to_string(k));
      reinterpret_cast<void (*)(id, SEL)>(objc_msgSend)(menu, sel_registerName("cancelTrackingWithoutAnimation"));
    });
  };
  using AddFn = id (*)(id, SEL, id, id, id, void (^)(id));
  (void)reinterpret_cast<AddFn>(objc_msgSend)(nc, sel_registerName("addObserverForName:object:queue:usingBlock:"), name, nullptr, nullptr, block);
}

// Dev checks: for a click that opens a plug-in's own popup (which may run a loop of its own, so no frame
// comes until it closes): after `ms`, every window of this process as a picture (`base`-<n>-layer<l>.ppm),
// then Escape queued (and a second one later) so the popup closes and the run goes on.
void popupWatch(const std::string& base, int ms) {
  std::thread([base, ms] {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    shotMenuWindows(base, -1000);
    id app = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSApplication")), sel_registerName("sharedApplication"));
    id esc = reinterpret_cast<id (*)(id, SEL, const char*)>(objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSString")), sel_registerName("stringWithUTF8String:"),
                                                                         "\x1b");
    using KeyFn = id (*)(id, SEL, long, CGPoint, unsigned long, double, long, id, id, id, signed char, unsigned short);
    for (int rep = 0; rep < 2; ++rep) {
      for (long type : {10l, 11l}) {
        id ev = reinterpret_cast<KeyFn>(objc_msgSend)(
            reinterpret_cast<id>(objc_getClass("NSEvent")),
            sel_registerName("keyEventWithType:location:modifierFlags:timestamp:windowNumber:context:characters:charactersIgnoringModifiers:isARepeat:keyCode:"),
            type, CGPointMake(0, 0), 0ul, 0.0, 0l, nullptr, esc, esc, 0, static_cast<unsigned short>(53));
        if (ev) reinterpret_cast<void (*)(id, SEL, id, signed char)>(objc_msgSend)(app, sel_registerName("postEvent:atStart:"), ev, 0);
      }
      // and a left button release (a press held open by "ara press" ends here)
      using MakeFn = id (*)(id, SEL, long, CGPoint, unsigned long, double, long, id, long, long, float);
      id up = reinterpret_cast<MakeFn>(objc_msgSend)(
          reinterpret_cast<id>(objc_getClass("NSEvent")),
          sel_registerName("mouseEventWithType:location:modifierFlags:timestamp:windowNumber:context:eventNumber:clickCount:pressure:"), 2l,
          CGPointMake(0, 0), 0ul, 0.0, gPressWindow, nullptr, 0l, 1l, 0.f);
      if (up && rep == 0 && gPressWindow) reinterpret_cast<void (*)(id, SEL, id, signed char)>(objc_msgSend)(app, sel_registerName("postEvent:atStart:"), up, 0);
      gPressWindow = 0;
      std::this_thread::sleep_for(std::chrono::milliseconds(400));
    }
  }).detach();
}
#endif

}  // namespace

void installSdlWindows() {
  WindowHooks h;
  h.create = &create;
  h.destroy = &destroy;
  h.raise = &raise;
  h.shown = &shown;
  h.systemId = &systemId;
  h.shot = &shot;
  h.mouse = &mouse;
  h.input = &input;
#if defined(__APPLE__)
  h.menuDump = &menuDump;
  h.popupWatch = &popupWatch;
#endif
  setWindowHooks(h);
}

bool windowEvent(App& a, const SDL_Event& ev) {
  (void)a;
  if (ev.type != SDL_WINDOWEVENT) return false;
  SDL_Window* win = SDL_GetWindowFromID(ev.window.windowID);
  if (!win || !ownsWindow(win)) return false;
  if (ev.window.event == SDL_WINDOWEVENT_CLOSE) closeWindowOf(win);
  return true;
}

}  // namespace gl::araui
