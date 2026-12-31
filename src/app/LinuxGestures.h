// Gridline — K-410 Part 2: Linux native trackpad pinch-to-zoom gesture bridge
// (Wayland zwp_pointer_gestures_v1 + X11 XInput 2.4 XI_GesturePinch*), loaded
// optionally at runtime via dlopen (zero compile-time protocol header dependency).
//
// The shared math, state machine (LinuxPinchTracker), frame dispatcher, and
// anchored timeline zoom helpers are pure C++17 and tested across all platforms.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace gl {
struct Song;
}

namespace gl::linuxgestures {

enum class PinchPhase : uint8_t {
  Began = 0,
  Changed,
  Ended,
  Cancelled,
};

struct PinchEvent {
  double magnification = 0.0;  // incremental log-space zoom delta (multiplier = exp(magnification))
  float x = 0.0f;              // pointer x (window points if !logical, ImGui logical px if logical)
  float y = 0.0f;              // pointer y (top-left origin)
  PinchPhase phase = PinchPhase::Changed;
  bool logical = false;
  bool fromWayland = false;
  uint32_t windowId = 0;
};

// Pure pinch session state machine shared by Wayland zwp_pointer_gesture_pinch_v1
// and X11 XInput 2.4 XI_GesturePinch* (as well as cross-platform unit tests).
class LinuxPinchTracker {
 public:
  static constexpr double kMinScale = 0.05;
  static constexpr double kMaxScale = 20.0;
  static constexpr double kMaxStepLog = 0.75;
  static constexpr double kStaleTimeoutSec = 1.5;

  void begin(float x, float y, double timeSec);
  // Translates an absolute cumulative `scale` (Wayland / XInput 2.4 convention, starting at 1.0)
  // into a clamped incremental log-ratio `log(scale / prevScale)`.
  // Returns 0.0 when disabled, non-finite, or after a stale-session auto-reset.
  double update(double scale, float x, float y, double timeSec, bool gesturesEnabled = true);
  void end(bool cancelled, double timeSec);
  void reset();

  bool active() const { return active_; }
  double lastScale() const { return prevScale_; }
  float anchorX() const { return anchorX_; }
  float anchorY() const { return anchorY_; }

  // Protocol-specific convenience wrappers producing PinchEvent records.
  bool handleWaylandBegin(uint32_t fingers, float x, float y, double timeSec, bool gesturesEnabled);
  bool handleWaylandUpdate(double scale, float x, float y, double timeSec, bool gesturesEnabled, PinchEvent& out);
  void handleWaylandEnd(bool cancelled, double timeSec);

  bool handleX11Begin(float x, float y, double timeSec, bool gesturesEnabled);
  bool handleX11Update(double scale, float x, float y, double timeSec, bool gesturesEnabled, PinchEvent& out);
  void handleX11End(bool cancelled, double timeSec);

 private:
  bool active_ = false;
  double prevScale_ = 1.0;
  double lastTime_ = -1.0;
  float anchorX_ = 0.0f;
  float anchorY_ = 0.0f;
};

// Per-frame dispatcher matching ImGui canvas rects (scales window points to logical px).
class FramePinchDispatcher {
 public:
  void beginFrame(bool gesturesEnabled, float uiScale, const std::vector<PinchEvent>& events);
  void endFrame();

  bool empty() const { return items_.empty(); }
  size_t count() const { return items_.size(); }

  // Consumes all matching unconsumed pinch events for canvas [x0, y0]..[x1, y1].
  // Sums log-space magnification deltas and reports the latest pointer anchor (outX, outY).
  bool consumePinch(bool hovered, float x0, float y0, float x1, float y1, double& magnificationOut,
                    float& outX, float& outY, bool ignoreBounds = false);

 private:
  struct Item {
    PinchEvent ev;
    bool consumed = false;
  };
  std::vector<Item> items_;
};

// Symmetric log-space magnification multiplier: pinchMultiplier(+m) * pinchMultiplier(-m) == 1.0.
double pinchMultiplier(double magnification);

// Applies an incremental log-space pinch magnification anchored at `anchorPx` from the view's left edge.
// Preserves the tick under `anchorPx` to < 0.05 px across Playlist, Piano Roll, and Automation Editor.
void applyAnchoredTimelinePinch(const Song& s, float& pxPerTick, float& scrollX, double magnification,
                                float anchorPx, float minScrollX = 0.0f);

// Thread-safe event bus.
bool enabled();
void setEnabled(bool on);
void postPinch(const PinchEvent& ev);
bool hasPendingPinches();
std::vector<PinchEvent> takePinches();
void clearPinches();

// Application per-frame global helpers (called from main.cpp and editors).
void beginFrame(bool gesturesEnabled, float uiScale);
void endFrame();
bool consumePinch(bool hovered, float x0, float y0, float x1, float y1, double& magnificationOut,
                  float& outX, float& outY);

// Native Linux lifecycle hooks (Wayland zwp_pointer_gestures_v1 + X11 XInput 2.4 via dlopen).
// Safe zero-warning no-ops on macOS, Windows, and BSD.
bool installNative(void* sdlWindow, void (*wakeFn)() = nullptr);
void processNativeSdlEvent(const void* sdlEvent);
void uninstallNative();
const char* activeBackendName();

// X11: adds the XInput 2.4 pinch events to `xWindow`'s selection (an X Display* and Window) for all devices,
// keeping every event already selected there (SDL3 under the SDL2 compatibility library selects its clicks,
// motion and keys on the same window and device; a replaced mask left the window without them).
// Linux only (libXi loaded at runtime); false elsewhere.
bool addX11PinchSelection(void* xDisplay, unsigned long xWindow);

}  // namespace gl::linuxgestures
