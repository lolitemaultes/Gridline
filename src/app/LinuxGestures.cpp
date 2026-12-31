// Gridline — K-410 Part 2: Linux native trackpad pinch-to-zoom gesture bridge.
// See LinuxGestures.h.
#include "LinuxGestures.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include "../core/Song.h"
#include "../core/Timeline.h"
#include "../core/TrackpadGesture.h"

#if defined(__linux__)
#include <dlfcn.h>
#endif
#if defined(__linux__) && !defined(GRIDLINE_LINUX_GESTURES_NO_SDL)
#include <SDL.h>
#include <time.h>
#include "SysWm.h"
#endif

namespace gl::linuxgestures {

// ============================================================================
// Pure cross-platform math, tracker, and event bus
// ============================================================================

namespace {

std::atomic<bool> gEnabled{true};
std::mutex gQueueMu;
std::vector<PinchEvent> gQueue;
FramePinchDispatcher gFrame;

double clampScale(double scale) {
  if (!std::isfinite(scale) || scale <= 0.0) return 1.0;
  return std::clamp(scale, LinuxPinchTracker::kMinScale, LinuxPinchTracker::kMaxScale);
}

}  // namespace

void LinuxPinchTracker::begin(float x, float y, double timeSec) {
  active_ = true;
  prevScale_ = 1.0;
  lastTime_ = timeSec;
  anchorX_ = x;
  anchorY_ = y;
}

double LinuxPinchTracker::update(double scale, float x, float y, double timeSec, bool gesturesEnabled) {
  if (!gesturesEnabled) {
    reset();
    return 0.0;
  }
  if (!std::isfinite(scale) || scale <= 0.0) return 0.0;
  const double clamped = clampScale(scale);
  anchorX_ = x;
  anchorY_ = y;

  // Guard against stale sessions (e.g. a dropped End event after focus loss / suspend).
  if (!active_ || (lastTime_ >= 0.0 && timeSec - lastTime_ > kStaleTimeoutSec)) {
    active_ = true;
    prevScale_ = clamped;
    lastTime_ = timeSec;
    return 0.0;
  }

  const double ratio = clamped / std::max(kMinScale, prevScale_);
  double delta = std::log(ratio);
  if (!std::isfinite(delta)) delta = 0.0;
  delta = std::clamp(delta, -kMaxStepLog, kMaxStepLog);
  prevScale_ = clamped;
  lastTime_ = timeSec;
  return delta;
}

void LinuxPinchTracker::end(bool /*cancelled*/, double /*timeSec*/) {
  reset();
}

void LinuxPinchTracker::reset() {
  active_ = false;
  prevScale_ = 1.0;
  lastTime_ = -1.0;
}

bool LinuxPinchTracker::handleWaylandBegin(uint32_t fingers, float x, float y, double timeSec, bool gesturesEnabled) {
  if (!gesturesEnabled || fingers < 2) {
    reset();
    return false;
  }
  begin(x, y, timeSec);
  return true;
}

bool LinuxPinchTracker::handleWaylandUpdate(double scale, float x, float y, double timeSec, bool gesturesEnabled,
                                            PinchEvent& out) {
  const double mag = update(scale, x, y, timeSec, gesturesEnabled);
  if (std::fabs(mag) <= 1e-9) return false;
  out = PinchEvent{};
  out.magnification = mag;
  out.x = x;
  out.y = y;
  out.phase = PinchPhase::Changed;
  out.fromWayland = true;
  return true;
}

void LinuxPinchTracker::handleWaylandEnd(bool cancelled, double timeSec) {
  end(cancelled, timeSec);
}

bool LinuxPinchTracker::handleX11Begin(float x, float y, double timeSec, bool gesturesEnabled) {
  if (!gesturesEnabled) {
    reset();
    return false;
  }
  begin(x, y, timeSec);
  return true;
}

bool LinuxPinchTracker::handleX11Update(double scale, float x, float y, double timeSec, bool gesturesEnabled,
                                        PinchEvent& out) {
  const double mag = update(scale, x, y, timeSec, gesturesEnabled);
  if (std::fabs(mag) <= 1e-9) return false;
  out = PinchEvent{};
  out.magnification = mag;
  out.x = x;
  out.y = y;
  out.phase = PinchPhase::Changed;
  out.fromWayland = false;
  return true;
}

void LinuxPinchTracker::handleX11End(bool cancelled, double timeSec) {
  end(cancelled, timeSec);
}

void FramePinchDispatcher::beginFrame(bool gesturesEnabled, float uiScale, const std::vector<PinchEvent>& events) {
  items_.clear();
  if (!gesturesEnabled || events.empty()) return;
  const float inv = (std::isfinite(uiScale) && uiScale > 0.05f) ? (1.0f / uiScale) : 1.0f;
  items_.reserve(events.size());
  for (PinchEvent ev : events) {
    if (!ev.logical) {
      ev.x *= inv;
      ev.y *= inv;
      ev.logical = true;
    }
    if (!std::isfinite(ev.magnification) || std::fabs(ev.magnification) <= 1e-9) continue;
    items_.push_back({ev, false});
  }
}

void FramePinchDispatcher::endFrame() {
  items_.clear();
}

bool FramePinchDispatcher::consumePinch(bool hovered, float x0, float y0, float x1, float y1,
                                        double& magnificationOut, float& outX, float& outY, bool ignoreBounds) {
  magnificationOut = 0.0;
  bool any = false;
  for (Item& it : items_) {
    if (it.consumed) continue;
    const bool inBounds = ignoreBounds || (it.ev.x >= x0 && it.ev.x <= x1 && it.ev.y >= y0 && it.ev.y <= y1);
    if (!hovered && !inBounds) continue;
    if (!inBounds && !hovered) continue;
    if (hovered || inBounds) {
      if (!inBounds && !ignoreBounds) continue;
      it.consumed = true;
      magnificationOut += it.ev.magnification;
      outX = it.ev.x;
      outY = it.ev.y;
      any = true;
    }
  }
  return any;
}

double pinchMultiplier(double magnification) {
  if (!std::isfinite(magnification)) return 1.0;
  return std::exp(std::clamp(magnification, -4.0, 4.0));
}

void applyAnchoredTimelinePinch(const Song& s, float& pxPerTick, float& scrollX, double magnification,
                                float anchorPx, float minScrollX) {
  if (!std::isfinite(magnification) || std::fabs(magnification) <= 1e-9) return;
  const double z0 = std::max(1e-9, static_cast<double>(pxPerTick));
  const double anchorTick = (static_cast<double>(scrollX) + static_cast<double>(anchorPx)) / z0;
  const double z1 = timeline::clampZoom(s, z0 * pinchMultiplier(magnification));
  pxPerTick = static_cast<float>(z1);
  scrollX = static_cast<float>(std::max(static_cast<double>(minScrollX), anchorTick * z1 - static_cast<double>(anchorPx)));
}

bool enabled() { return gEnabled.load(std::memory_order_relaxed); }
void setEnabled(bool on) { gEnabled.store(on, std::memory_order_relaxed); }

void postPinch(const PinchEvent& ev) {
  if (!enabled()) return;
  std::lock_guard<std::mutex> lk(gQueueMu);
  if (gQueue.size() < 256) gQueue.push_back(ev);
}

bool hasPendingPinches() {
  std::lock_guard<std::mutex> lk(gQueueMu);
  return !gQueue.empty();
}

std::vector<PinchEvent> takePinches() {
  std::lock_guard<std::mutex> lk(gQueueMu);
  std::vector<PinchEvent> out;
  out.swap(gQueue);
  return out;
}

void clearPinches() {
  std::lock_guard<std::mutex> lk(gQueueMu);
  gQueue.clear();
}

void beginFrame(bool gesturesEnabled, float uiScale) {
  setEnabled(gesturesEnabled);
  gFrame.beginFrame(gesturesEnabled, uiScale, takePinches());
}

void endFrame() { gFrame.endFrame(); }

bool consumePinch(bool hovered, float x0, float y0, float x1, float y1, double& magnificationOut,
                  float& outX, float& outY) {
  return gFrame.consumePinch(hovered, x0, y0, x1, y1, magnificationOut, outX, outY, false);
}


// ============================================================================
// Native Linux runtime-loaded bridge (Wayland zwp_pointer_gestures_v1 + X11 XI 2.4)
// ============================================================================

#if defined(__linux__)

namespace {

// Minimal XInput 2.4 ABI (stable in libXi.so.6 / libX11.so.6) — zero compile-time header dependency.
constexpr int kXiAllDevices = 0;
constexpr int kXiGesturePinchBegin = 27;
constexpr int kXiGesturePinchUpdate = 28;
constexpr int kXiGesturePinchEnd = 29;

struct GlXiEventMask {
  int deviceid;
  int mask_len;
  unsigned char* mask;
};

using XiSelectEventsFn = int (*)(void* dpy, unsigned long win, GlXiEventMask* masks, int numMasks);
using XiGetSelectedEventsFn = GlXiEventMask* (*)(void* dpy, unsigned long win, int* numMasks);
using XFreeFn = int (*)(void* data);

}  // namespace

bool addX11PinchSelection(void* dpy, unsigned long xwin) {
  if (!dpy || !xwin) return false;
  void* xi = dlopen("libXi.so.6", RTLD_LAZY | RTLD_LOCAL);
  void* x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
  auto close = [&] {
    if (xi) dlclose(xi);
    if (x11) dlclose(x11);
  };
  auto xiSelectEvents = xi ? reinterpret_cast<XiSelectEventsFn>(dlsym(xi, "XISelectEvents")) : nullptr;
  auto xiGetSelectedEvents = xi ? reinterpret_cast<XiGetSelectedEventsFn>(dlsym(xi, "XIGetSelectedEvents")) : nullptr;
  auto xFree = x11 ? reinterpret_cast<XFreeFn>(dlsym(x11, "XFree")) : nullptr;
  if (!xiSelectEvents || !xiGetSelectedEvents || !xFree) {
    close();
    return false;
  }
  // XISelectEvents replaces the window's whole mask for a device: start from what is selected for all
  // devices now (SDL3, also under the SDL2 compatibility library, selects its own button, motion, key and
  // focus events there) and only add the pinch events, so no event the window had is lost.
  unsigned char maskBuf[16] = {};
  int count = 0;
  if (GlXiEventMask* masks = xiGetSelectedEvents(dpy, xwin, &count)) {
    for (int i = 0; i < count; ++i)
      if (masks[i].deviceid == kXiAllDevices && masks[i].mask)
        for (int k = 0; k < std::min(masks[i].mask_len, static_cast<int>(sizeof maskBuf)); ++k) maskBuf[k] |= masks[i].mask[k];
    xFree(masks);
  }
  auto setBit = [&](int bit) { maskBuf[bit >> 3] |= static_cast<unsigned char>(1u << (bit & 7)); };
  setBit(kXiGesturePinchBegin);
  setBit(kXiGesturePinchUpdate);
  setBit(kXiGesturePinchEnd);

  GlXiEventMask em{};
  em.deviceid = kXiAllDevices;
  em.mask_len = sizeof(maskBuf);
  em.mask = maskBuf;
  xiSelectEvents(dpy, xwin, &em, 1);
  close();
  return true;
}

#else

bool addX11PinchSelection(void* /*xDisplay*/, unsigned long /*xWindow*/) { return false; }

#endif

#if defined(__linux__) && !defined(GRIDLINE_LINUX_GESTURES_NO_SDL)

namespace {

// K-410 part 2: a Linux pinch step goes to the shared gesture bus, so the Playlist, Piano roll,
// Automation and every other canvas take it as they take macOS and Windows pinches.
void forwardPinch(const PinchEvent& ev) {
  gesture::TrackpadGesture g;
  g.kind = gesture::Kind::PinchZoom;
  g.phase = gesture::Phase::Changed;
  g.x = ev.x, g.y = ev.y;
  g.magnification = static_cast<float>(ev.magnification);
  g.logical = ev.logical;
  g.windowId = ev.windowId;
  gesture::post(g);
}


double monotonicNow() {
  struct timespec ts {};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

// Minimal Wayland client ABI (stable since Wayland 1.0) — zero compile-time header dependency.
struct GlWlProxy;
struct GlWlDisplay;
struct GlWlMessage {
  const char* name;
  const char* signature;
  const struct GlWlInterface** types;
};
struct GlWlInterface {
  const char* name;
  int version;
  int method_count;
  const GlWlMessage* methods;
  int event_count;
  const GlWlMessage* events;
};

using WlProxyAddListenerFn = int (*)(GlWlProxy*, void (**)(void), void*);
using WlProxyDestroyFn = void (*)(GlWlProxy*);
using WlProxyMarshalConstructorFn = GlWlProxy* (*)(GlWlProxy*, uint32_t, const GlWlInterface*, ...);
using WlProxyMarshalConstructorVersionedFn = GlWlProxy* (*)(GlWlProxy*, uint32_t, const GlWlInterface*, uint32_t, ...);
using WlDisplayRoundtripFn = int (*)(GlWlDisplay*);

constexpr int kXiGesturePinchCancelled = (1 << 0);

struct GlXiGesturePinchEvent {
  int type;
  unsigned long serial;
  int send_event;
  void* display;
  int extension;
  int evtype;
  unsigned long time;
  int deviceid;
  int sourceid;
  int detail;
  unsigned long root;
  unsigned long event;
  unsigned long child;
  double root_x;
  double root_y;
  double event_x;
  double event_y;
  double delta_x;
  double delta_y;
  double delta_unaccel_x;
  double delta_unaccel_y;
  double scale;
  double delta_angle;
  int flags;
};

using XiQueryVersionFn = int (*)(void* dpy, int* major, int* minor);
using XQueryExtensionFn = int (*)(void* dpy, const char* name, int* majorOpcode, int* firstEvent, int* firstError);
using XGetEventDataFn = int (*)(void* dpy, void* cookie);
using XFreeEventDataFn = void (*)(void* dpy, void* cookie);

struct NativeState {
  enum class Backend { None, Wayland, X11 } backend = Backend::None;
  SDL_Window* window = nullptr;
  uint32_t windowId = 0;
  void (*wakeFn)() = nullptr;
  LinuxPinchTracker tracker;
  float lastPointerX = 0.0f;
  float lastPointerY = 0.0f;

  // Wayland dlopen state.
  void* wlLib = nullptr;
  GlWlDisplay* wlDisplay = nullptr;
  GlWlProxy* wlRegistry = nullptr;
  GlWlProxy* wlSeat = nullptr;
  GlWlProxy* wlPointer = nullptr;
  GlWlProxy* wlGestures = nullptr;
  GlWlProxy* wlPinch = nullptr;
  WlProxyDestroyFn wlProxyDestroy = nullptr;
  WlProxyAddListenerFn wlProxyAddListener = nullptr;
  WlProxyMarshalConstructorFn wlProxyMarshalConstructor = nullptr;
  WlProxyMarshalConstructorVersionedFn wlProxyMarshalConstructorVersioned = nullptr;
  WlDisplayRoundtripFn wlDisplayRoundtrip = nullptr;

  // X11 / XI 2.4 dlopen state.
  void* x11Lib = nullptr;
  void* xiLib = nullptr;
  int xiOpcode = -1;
  XGetEventDataFn xGetEventData = nullptr;
  XFreeEventDataFn xFreeEventData = nullptr;
};

NativeState gNative;

// Wayland protocol interface descriptors (only the opcodes & events we use).
const GlWlInterface* kNullTypes[8] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

// (each signature must match the protocol exactly: libwayland reads an event's arguments by it, and a
// mismatch ends the connection ("message too short, object (55), message enter(uoiff)" on KWin), so the
// main window never shows)
const GlWlMessage kPinchEvents[3] = {
    {"begin", "uuou", kNullTypes},  // serial, time, surface, fingers
    {"update", "uffff", kNullTypes},
    {"end", "uui", kNullTypes},
};
const GlWlMessage kPinchRequests[1] = {{"destroy", "", kNullTypes}};
const GlWlInterface kPinchInterface = {"zwp_pointer_gesture_pinch_v1", 1, 1, kPinchRequests, 3, kPinchEvents};

const GlWlInterface* kGetPinchTypes[2] = {&kPinchInterface, nullptr};
const GlWlMessage kGesturesRequests[3] = {
    {"get_swipe_gesture", "no", kNullTypes},
    {"get_pinch_gesture", "no", kGetPinchTypes},
    {"release", "", kNullTypes},
};
const GlWlInterface kGesturesInterface = {"zwp_pointer_gestures_v1", 1, 3, kGesturesRequests, 0, nullptr};

const GlWlMessage kPointerEvents[5] = {
    {"enter", "uoff", kNullTypes},  // serial, surface, x, y
    {"leave", "uo", kNullTypes},
    {"motion", "uff", kNullTypes},
    {"button", "uuuu", kNullTypes},
    {"axis", "uuf", kNullTypes},
};
const GlWlInterface kPointerInterface = {"wl_pointer", 1, 0, nullptr, 5, kPointerEvents};

const GlWlInterface* kGetPointerTypes[1] = {&kPointerInterface};
const GlWlMessage kSeatRequests[1] = {{"get_pointer", "n", kGetPointerTypes}};
// (its events must be declared: the compositor sends "capabilities" (event 0, in version 1) as soon as the
// seat is bound, and an event the interface does not list is a protocol error that ends the connection:
// "interface 'wl_seat' has no event 0", and no window on mutter or KWin)
const GlWlMessage kSeatEvents[1] = {{"capabilities", "u", kNullTypes}};
const GlWlInterface kSeatInterface = {"wl_seat", 1, 1, kSeatRequests, 1, kSeatEvents};

const GlWlMessage kRegistryRequests[1] = {{"bind", "usun", kNullTypes}};
const GlWlMessage kRegistryEvents[2] = {
    {"global", "usu", kNullTypes},
    {"global_remove", "u", kNullTypes},
};
const GlWlInterface kRegistryInterface = {"wl_registry", 1, 1, kRegistryRequests, 2, kRegistryEvents};

void wlPinchBeginCb(void* /*data*/, GlWlProxy* /*pinch*/, uint32_t /*serial*/, uint32_t /*time*/,
                    void* /*surface*/, uint32_t fingers) {
  int mx = 0, my = 0;
  SDL_GetMouseState(&mx, &my);
  gNative.lastPointerX = static_cast<float>(mx);
  gNative.lastPointerY = static_cast<float>(my);
  gNative.tracker.handleWaylandBegin(fingers, gNative.lastPointerX, gNative.lastPointerY, monotonicNow(), gesture::enabled());
}

void wlPinchUpdateCb(void* /*data*/, GlWlProxy* /*pinch*/, uint32_t /*time*/, int32_t /*dxFixed*/, int32_t /*dyFixed*/,
                     int32_t scaleFixed, int32_t /*rotFixed*/) {
  const double scale = static_cast<double>(scaleFixed) / 256.0;  // wl_fixed_to_double
  int mx = 0, my = 0;
  SDL_GetMouseState(&mx, &my);
  gNative.lastPointerX = static_cast<float>(mx);
  gNative.lastPointerY = static_cast<float>(my);
  PinchEvent ev;
  if (gNative.tracker.handleWaylandUpdate(scale, gNative.lastPointerX, gNative.lastPointerY, monotonicNow(), gesture::enabled(), ev)) {
    ev.windowId = gNative.windowId;
    forwardPinch(ev);
    if (gNative.wakeFn) gNative.wakeFn();
  }
}

void wlPinchEndCb(void* /*data*/, GlWlProxy* /*pinch*/, uint32_t /*serial*/, uint32_t /*time*/, int32_t cancelled) {
  gNative.tracker.handleWaylandEnd(cancelled != 0, monotonicNow());
}

void wlRegistryGlobalCb(void* /*data*/, GlWlProxy* registry, uint32_t name, const char* iface, uint32_t version) {
  if (!iface || !gNative.wlProxyMarshalConstructorVersioned) return;
  if (std::strcmp(iface, "zwp_pointer_gestures_v1") == 0 && !gNative.wlGestures) {
    gNative.wlGestures =
        gNative.wlProxyMarshalConstructorVersioned(registry, 0, &kGesturesInterface, std::min<uint32_t>(version, 1u), name, iface, std::min<uint32_t>(version, 1u), nullptr);
  } else if (std::strcmp(iface, "wl_seat") == 0 && !gNative.wlSeat) {
    gNative.wlSeat =
        gNative.wlProxyMarshalConstructorVersioned(registry, 0, &kSeatInterface, std::min<uint32_t>(version, 1u), name, iface, std::min<uint32_t>(version, 1u), nullptr);
  }
}

void wlRegistryGlobalRemoveCb(void* /*data*/, GlWlProxy* /*registry*/, uint32_t /*name*/) {}

struct WlRegistryListener {
  void (*global)(void*, GlWlProxy*, uint32_t, const char*, uint32_t);
  void (*global_remove)(void*, GlWlProxy*, uint32_t);
};
struct WlPinchListener {
  void (*begin)(void*, GlWlProxy*, uint32_t, uint32_t, void*, uint32_t);
  void (*update)(void*, GlWlProxy*, uint32_t, int32_t, int32_t, int32_t, int32_t);
  void (*end)(void*, GlWlProxy*, uint32_t, uint32_t, int32_t);
};

const WlRegistryListener kRegListener = {wlRegistryGlobalCb, wlRegistryGlobalRemoveCb};
const WlPinchListener kPinchListener = {wlPinchBeginCb, wlPinchUpdateCb, wlPinchEndCb};

bool installWayland(SDL_Window* window, const SDL_SysWMinfo& wm) {
#if defined(SDL_VIDEO_DRIVER_WAYLAND)
  gNative.wlLib = dlopen("libwayland-client.so.0", RTLD_LAZY | RTLD_LOCAL);
  if (!gNative.wlLib) return false;
  gNative.wlProxyDestroy = reinterpret_cast<WlProxyDestroyFn>(dlsym(gNative.wlLib, "wl_proxy_destroy"));
  gNative.wlProxyAddListener = reinterpret_cast<WlProxyAddListenerFn>(dlsym(gNative.wlLib, "wl_proxy_add_listener"));
  gNative.wlProxyMarshalConstructor =
      reinterpret_cast<WlProxyMarshalConstructorFn>(dlsym(gNative.wlLib, "wl_proxy_marshal_constructor"));
  gNative.wlProxyMarshalConstructorVersioned =
      reinterpret_cast<WlProxyMarshalConstructorVersionedFn>(dlsym(gNative.wlLib, "wl_proxy_marshal_constructor_versioned"));
  gNative.wlDisplayRoundtrip = reinterpret_cast<WlDisplayRoundtripFn>(dlsym(gNative.wlLib, "wl_display_roundtrip"));
  if (!gNative.wlProxyDestroy || !gNative.wlProxyAddListener || !gNative.wlProxyMarshalConstructor ||
      !gNative.wlProxyMarshalConstructorVersioned || !gNative.wlDisplayRoundtrip) {
    uninstallNative();
    return false;
  }
  gNative.wlDisplay = reinterpret_cast<GlWlDisplay*>(wm.info.wl.display);
  if (!gNative.wlDisplay) {
    uninstallNative();
    return false;
  }
  // wl_display opcode 1 = get_registry(new_id wl_registry)
  gNative.wlRegistry = gNative.wlProxyMarshalConstructor(reinterpret_cast<GlWlProxy*>(gNative.wlDisplay), 1, &kRegistryInterface, nullptr);
  if (!gNative.wlRegistry) {
    uninstallNative();
    return false;
  }
  gNative.wlProxyAddListener(gNative.wlRegistry, reinterpret_cast<void (**)(void)>(const_cast<WlRegistryListener*>(&kRegListener)), nullptr);
  gNative.wlDisplayRoundtrip(gNative.wlDisplay);
  if (!gNative.wlGestures || !gNative.wlSeat) {
    uninstallNative();
    return false;
  }
  // wl_seat opcode 0 = get_pointer
  gNative.wlPointer = gNative.wlProxyMarshalConstructor(gNative.wlSeat, 0, &kPointerInterface, nullptr);
  if (!gNative.wlPointer) {
    uninstallNative();
    return false;
  }
  // zwp_pointer_gestures_v1 opcode 1 = get_pinch_gesture(new_id, wl_pointer)
  gNative.wlPinch = gNative.wlProxyMarshalConstructor(gNative.wlGestures, 1, &kPinchInterface, nullptr, gNative.wlPointer);
  if (!gNative.wlPinch) {
    uninstallNative();
    return false;
  }
  gNative.wlProxyAddListener(gNative.wlPinch, reinterpret_cast<void (**)(void)>(const_cast<WlPinchListener*>(&kPinchListener)), nullptr);
  gNative.wlDisplayRoundtrip(gNative.wlDisplay);
  gNative.window = window;
  gNative.windowId = SDL_GetWindowID(window);
  gNative.backend = NativeState::Backend::Wayland;
  return true;
#else
  (void)window;
  (void)wm;
  return false;
#endif
}

bool installX11(SDL_Window* window, const SDL_SysWMinfo& wm) {
#if defined(SDL_VIDEO_DRIVER_X11)
  void* dpy = static_cast<void*>(wm.info.x11.display);
  const unsigned long xwin = static_cast<unsigned long>(wm.info.x11.window);
  if (!dpy || !xwin) return false;

  gNative.x11Lib = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
  gNative.xiLib = dlopen("libXi.so.6", RTLD_LAZY | RTLD_LOCAL);
  if (!gNative.x11Lib || !gNative.xiLib) {
    uninstallNative();
    return false;
  }
  auto xQueryExt = reinterpret_cast<XQueryExtensionFn>(dlsym(gNative.x11Lib, "XQueryExtension"));
  gNative.xGetEventData = reinterpret_cast<XGetEventDataFn>(dlsym(gNative.x11Lib, "XGetEventData"));
  gNative.xFreeEventData = reinterpret_cast<XFreeEventDataFn>(dlsym(gNative.x11Lib, "XFreeEventData"));
  auto xiQueryVersion = reinterpret_cast<XiQueryVersionFn>(dlsym(gNative.xiLib, "XIQueryVersion"));
  if (!xQueryExt || !gNative.xGetEventData || !gNative.xFreeEventData || !xiQueryVersion) {
    uninstallNative();
    return false;
  }

  int opcode = -1, firstEv = 0, firstErr = 0;
  if (!xQueryExt(dpy, "XInputExtension", &opcode, &firstEv, &firstErr)) {
    uninstallNative();
    return false;
  }
  int major = 2, minor = 4;
  if (xiQueryVersion(dpy, &major, &minor) != 0 || major < 2 || (major == 2 && minor < 4)) {
    uninstallNative();
    return false;
  }

  if (!addX11PinchSelection(dpy, xwin)) {
    uninstallNative();
    return false;
  }

  SDL_EventState(SDL_SYSWMEVENT, SDL_ENABLE);
  gNative.xiOpcode = opcode;
  gNative.window = window;
  gNative.windowId = SDL_GetWindowID(window);
  gNative.backend = NativeState::Backend::X11;
  return true;
#else
  (void)window;
  (void)wm;
  return false;
#endif
}

}  // namespace

bool installNative(void* sdlWindow, void (*wakeFn)()) {
  uninstallNative();
  if (!sdlWindow) return false;
  gNative.wakeFn = wakeFn;
  auto* win = static_cast<SDL_Window*>(sdlWindow);
  SDL_SysWMinfo wm{};
  SDL_VERSION(&wm.version);
  if (!SDL_GetWindowWMInfo(win, &wm)) return false;
#if defined(SDL_VIDEO_DRIVER_WAYLAND)
  if (wm.subsystem == SDL_SYSWM_WAYLAND) return installWayland(win, wm);
#endif
#if defined(SDL_VIDEO_DRIVER_X11)
  if (wm.subsystem == SDL_SYSWM_X11) return installX11(win, wm);
#endif
  return false;
}

void processNativeSdlEvent(const void* sdlEvent) {
  if (!sdlEvent || gNative.backend != NativeState::Backend::X11) return;
  const auto* ev = static_cast<const SDL_Event*>(sdlEvent);
  if (ev->type != SDL_SYSWMEVENT || !ev->syswm.msg) return;
#if defined(SDL_VIDEO_DRIVER_X11)
  if (ev->syswm.msg->subsystem != SDL_SYSWM_X11) return;
  XEvent xev = ev->syswm.msg->msg.x11.event;
  if (xev.type != GenericEvent || xev.xcookie.extension != gNative.xiOpcode) return;
  if (!gNative.xGetEventData || !gNative.xFreeEventData) return;
  if (!gNative.xGetEventData(xev.xcookie.display, &xev.xcookie)) return;
  if (xev.xcookie.data) {
    const auto* pe = static_cast<const GlXiGesturePinchEvent*>(xev.xcookie.data);
    const float px = static_cast<float>(pe->event_x);
    const float py = static_cast<float>(pe->event_y);
    const double now = monotonicNow();
    if (pe->evtype == kXiGesturePinchBegin) {
      gNative.tracker.handleX11Begin(px, py, now, gesture::enabled());
    } else if (pe->evtype == kXiGesturePinchUpdate) {
      PinchEvent out;
      if (gNative.tracker.handleX11Update(pe->scale, px, py, now, gesture::enabled(), out)) {
        out.windowId = gNative.windowId;
        forwardPinch(out);
        if (gNative.wakeFn) gNative.wakeFn();
      }
    } else if (pe->evtype == kXiGesturePinchEnd) {
      gNative.tracker.handleX11End((pe->flags & kXiGesturePinchCancelled) != 0, now);
    }
  }
  gNative.xFreeEventData(xev.xcookie.display, &xev.xcookie);
#endif
}

void uninstallNative() {
  if (gNative.wlProxyDestroy) {
    if (gNative.wlPinch) gNative.wlProxyDestroy(gNative.wlPinch);
    if (gNative.wlPointer) gNative.wlProxyDestroy(gNative.wlPointer);
    if (gNative.wlGestures) gNative.wlProxyDestroy(gNative.wlGestures);
    if (gNative.wlSeat) gNative.wlProxyDestroy(gNative.wlSeat);
    if (gNative.wlRegistry) gNative.wlProxyDestroy(gNative.wlRegistry);
  }
  if (gNative.wlLib) dlclose(gNative.wlLib);
  if (gNative.xiLib) dlclose(gNative.xiLib);
  if (gNative.x11Lib) dlclose(gNative.x11Lib);
  gNative = NativeState{};
}

const char* activeBackendName() {
  switch (gNative.backend) {
    case NativeState::Backend::Wayland: return "wayland";
    case NativeState::Backend::X11: return "x11-xi2.4";
    default: return "none";
  }
}

#else

bool installNative(void* /*sdlWindow*/, void (*/*wakeFn*/)()) { return false; }
void processNativeSdlEvent(const void* /*sdlEvent*/) {}
void uninstallNative() {}
const char* activeBackendName() { return "none"; }

#endif

}  // namespace gl::linuxgestures
