// Gridline — K-410 Part 2 tests: Linux native pinch-to-zoom gesture math,
// synthetic Wayland zwp_pointer_gestures_v1 & X11 XInput 2.4 sequences,
// anchor-point invariance (< 0.05 px drift across Playlist/Piano Roll/Automation),
// extreme scale clamping, canceled gesture recovery, and disabled-setting suppression.
#include <cmath>
#include <limits>
#include <vector>
#include "Check.h"
#include "app/LinuxGestures.h"
#include "core/Song.h"

using namespace gl;
using namespace gl::linuxgestures;

namespace {

void testWaylandMultiStepPinchAndSecondGesture() {
  LinuxPinchTracker tr;
  PinchEvent ev;
  double totalMag = 0.0;

  expect(tr.handleWaylandBegin(2, 320.0f, 200.0f, 1.00, true), "Wayland 2-finger pinch begin succeeds");
  expect(tr.active(), "tracker active after Wayland begin");

  // Smooth multi-step scale ramp: 1.0 -> 1.1 -> 1.25 -> 1.5 -> 2.0
  const double scales[] = {1.1, 1.25, 1.5, 2.0};
  double t = 1.016;
  for (double sc : scales) {
    expect(tr.handleWaylandUpdate(sc, 320.0f, 200.0f, t, true, ev), "Wayland update emits incremental delta");
    expect(ev.fromWayland, "Wayland event tagged fromWayland");
    totalMag += ev.magnification;
    t += 0.016;
  }
  const double combinedMul = pinchMultiplier(totalMag);
  expect(std::fabs(combinedMul - 2.0) < 1e-6, "incremental Wayland log deltas compose exactly to 2.0x scale");

  tr.handleWaylandEnd(false, t + 0.016);
  expect(!tr.active(), "tracker inactive after Wayland end");

  // Second gesture starts fresh at scale 1.0 and zooms out to 0.5x without residual jump.
  expect(tr.handleWaylandBegin(2, 410.0f, 240.0f, 2.00, true), "second Wayland gesture begins cleanly");
  double totalOut = 0.0;
  const double outScales[] = {0.85, 0.70, 0.50};
  t = 2.016;
  for (double sc : outScales) {
    expect(tr.handleWaylandUpdate(sc, 410.0f, 240.0f, t, true, ev), "second gesture zoom-out emits delta");
    totalOut += ev.magnification;
    t += 0.016;
  }
  expect(std::fabs(pinchMultiplier(totalOut) - 0.5) < 1e-6, "second Wayland gesture composes cleanly to 0.5x");
  tr.handleWaylandEnd(false, t + 0.016);
}

void testX11PinchAndCanceledRecovery() {
  LinuxPinchTracker tr;
  PinchEvent ev;

  expect(tr.handleX11Begin(500.0f, 300.0f, 5.00, true), "X11 XI 2.4 pinch begin succeeds");
  double totalMag = 0.0;
  const double ramp[] = {1.15, 1.35, 1.60};
  double t = 5.016;
  for (double sc : ramp) {
    expect(tr.handleX11Update(sc, 500.0f, 300.0f, t, true, ev), "X11 update emits incremental delta");
    expect(!ev.fromWayland, "X11 event tagged !fromWayland");
    totalMag += ev.magnification;
    t += 0.016;
  }
  expect(std::fabs(pinchMultiplier(totalMag) - 1.60) < 1e-6, "X11 XI 2.4 ramp composes cleanly to 1.60x");

  // Canceled gesture ends cleanly and recovers on next gesture.
  tr.handleX11End(true, t + 0.016);
  expect(!tr.active(), "canceled X11 gesture resets active state");

  expect(tr.handleX11Begin(520.0f, 310.0f, 5.50, true), "new X11 gesture begins cleanly after cancel");
  expect(tr.handleX11Update(1.20, 520.0f, 310.0f, 5.52, true, ev), "new X11 gesture after cancel emits exact delta");
  expect(std::fabs(pinchMultiplier(ev.magnification) - 1.20) < 1e-6,
         "post-cancel X11 gesture has zero residual scale from canceled gesture");
  tr.handleX11End(false, 5.54);
}

void testAnchorPointInvarianceAcrossEditors() {
  Song s = makeEmptySong();

  // Verify anchor-point drift < 0.05 px across Playlist, Piano Roll, and Automation Editor scales.
  struct EditorCase {
    const char* name;
    float pxPerTick;
    float scrollX;
    float anchorPx;
  };
  const EditorCase cases[] = {
      {"Playlist", 0.17f, 420.0f, 315.5f},
      {"Piano Roll", 0.25f, 640.0f, 220.25f},
      {"Automation Editor", 0.30f, 280.0f, 480.75f},
  };

  for (const EditorCase& ec : cases) {
    float px = ec.pxPerTick;
    float sc = ec.scrollX;
    const double origTick = (static_cast<double>(sc) + static_cast<double>(ec.anchorPx)) / static_cast<double>(px);

    // Multi-step zoom in followed by multi-step zoom out via FramePinchDispatcher.
    LinuxPinchTracker tr;
    tr.begin(ec.anchorPx, 100.0f, 10.0);
    const double steps[] = {1.12, 1.28, 1.48, 1.75, 1.40, 1.15, 0.90, 0.72};
    double maxDriftPx = 0.0;
    double t = 10.016;
    for (double scale : steps) {
      PinchEvent ev;
      if (tr.handleWaylandUpdate(scale, ec.anchorPx, 100.0f, t, true, ev)) {
        FramePinchDispatcher disp;
        disp.beginFrame(true, 1.0f, {ev});
        double mag = 0.0;
        float ox = 0.0f, oy = 0.0f;
        expect(disp.consumePinch(true, 0.0f, 0.0f, 1200.0f, 800.0f, mag, ox, oy), "dispatcher consumes pinch in bounds");
        applyAnchoredTimelinePinch(s, px, sc, mag, ox, 0.0f);
        const double drawnAnchorPx = origTick * static_cast<double>(px) - static_cast<double>(sc);
        maxDriftPx = std::max(maxDriftPx, std::fabs(drawnAnchorPx - static_cast<double>(ec.anchorPx)));
      }
      t += 0.016;
    }
    expect(maxDriftPx < 0.05, (std::string(ec.name) + ": anchor drift < 0.05 px across pinch zoom sequence").c_str());
  }
}

void testExtremeScaleClampingAndStaleReset() {
  LinuxPinchTracker tr;
  tr.begin(200.0f, 200.0f, 1.0);

  // Non-finite and non-positive scales produce 0 delta safely.
  expect(tr.update(0.0, 200.0f, 200.0f, 1.02, true) == 0.0, "zero scale ignored");
  expect(tr.update(-3.0, 200.0f, 200.0f, 1.03, true) == 0.0, "negative scale ignored");
  expect(tr.update(std::numeric_limits<double>::quiet_NaN(), 200.0f, 200.0f, 1.04, true) == 0.0, "NaN scale ignored");
  expect(tr.update(std::numeric_limits<double>::infinity(), 200.0f, 200.0f, 1.05, true) == 0.0, "Inf scale ignored");

  // Huge spike is clamped to [-kMaxStepLog, +kMaxStepLog].
  const double hugeIn = tr.update(999.0, 200.0f, 200.0f, 1.06, true);
  expect(std::isfinite(hugeIn) && hugeIn > 0.0 && hugeIn <= LinuxPinchTracker::kMaxStepLog + 1e-9,
         "extreme zoom-in spike clamped to kMaxStepLog");
  const double hugeOut = tr.update(0.0001, 200.0f, 200.0f, 1.08, true);
  expect(std::isfinite(hugeOut) && hugeOut < 0.0 && hugeOut >= -LinuxPinchTracker::kMaxStepLog - 1e-9,
         "extreme zoom-out spike clamped to -kMaxStepLog");

  // Stale-session timeout resets cleanly without jumping.
  const double staleDelta = tr.update(1.5, 200.0f, 200.0f, 5.0, true);
  expect(staleDelta == 0.0, "stale session timeout (> 1.5 s gap) resets baseline without jump");
  const double afterStale = tr.update(1.8, 200.0f, 200.0f, 5.02, true);
  expect(std::fabs(pinchMultiplier(afterStale) - (1.8 / 1.5)) < 1e-6,
         "updates after stale reset track cleanly from new baseline");
}

void testDisabledSettingSuppressionAndUiScaling() {
  LinuxPinchTracker tr;
  PinchEvent ev;
  expect(!tr.handleWaylandBegin(2, 100.0f, 100.0f, 1.0, false), "Wayland begin suppressed when disabled");
  expect(!tr.handleWaylandUpdate(1.5, 100.0f, 100.0f, 1.02, false, ev), "Wayland update suppressed when disabled");
  expect(!tr.handleX11Begin(100.0f, 100.0f, 1.0, false), "X11 begin suppressed when disabled");
  expect(!tr.handleX11Update(1.5, 100.0f, 100.0f, 1.02, false, ev), "X11 update suppressed when disabled");

  // Global bus suppression when disabled.
  clearPinches();
  setEnabled(false);
  PinchEvent p;
  p.magnification = 0.25;
  p.x = 300.0f;
  p.y = 200.0f;
  postPinch(p);
  expect(!hasPendingPinches(), "event bus suppresses posted pinches when setting is disabled");

  // Dispatcher suppression and HiDPI UI scale conversion.
  setEnabled(true);
  postPinch(p);
  expect(hasPendingPinches(), "event bus queues pinch when enabled");
  const auto drained = takePinches();
  expect(drained.size() == 1, "takePinches drains queued event");

  FramePinchDispatcher disp;
  disp.beginFrame(false, 2.0f, drained);
  expect(disp.empty(), "dispatcher suppresses events when gesturesEnabled is false");

  disp.beginFrame(true, 2.0f, drained);
  double mag = 0.0;
  float lx = 0.0f, ly = 0.0f;
  expect(disp.consumePinch(true, 100.0f, 50.0f, 200.0f, 150.0f, mag, lx, ly),
         "dispatcher scales window coords (300,200) by uiScale=2.0 to logical (150,100)");
  expect(std::fabs(lx - 150.0f) < 1e-4f && std::fabs(ly - 100.0f) < 1e-4f, "logical anchor coords exact");
  expect(std::fabs(mag - 0.25) < 1e-6, "magnification delta preserved");

  // Already consumed -> cannot be double-consumed by another view in the same frame.
  expect(!disp.consumePinch(true, 100.0f, 50.0f, 200.0f, 150.0f, mag, lx, ly),
         "pinch event is consumed at most once per frame");
}

// GitHub #97: the pinch events join what SDL selected on the window (XI_ButtonPress 4, XI_ButtonRelease 5,
// XI_Motion 6, XI_PropertyEvent 12) instead of replacing it.
void testXiMaskKeepsSelectedEvents() {
  const unsigned char sdl[] = {0x70, 0x10, 0x00, 0x00, 0x00};
  const auto both = withXiEvents(sdl, 5, {27, 28, 29});
  expect(both.size() == 5 && both[0] == 0x70 && both[1] == 0x10, "the events selected before stay selected");
  expect(both[3] == 0x38, "the pinch events are added");
  const auto grown = withXiEvents(sdl, 2, {27, 28, 29});
  expect(grown.size() == 4 && grown[0] == 0x70 && grown[1] == 0x10 && grown[2] == 0 && grown[3] == 0x38, "a shorter mask grows");
  const auto alone = withXiEvents(nullptr, 0, {27, 28, 29});
  expect(alone.size() == 4 && alone[0] == 0 && alone[3] == 0x38, "nothing selected before: the pinch events alone");
}

}  // namespace

int main() {
  testWaylandMultiStepPinchAndSecondGesture();
  testX11PinchAndCanceledRecovery();
  testAnchorPointInvarianceAcrossEditors();
  testExtremeScaleClampingAndStaleReset();
  testDisabledSettingSuppressionAndUiScaling();
  testXiMaskKeepsSelectedEvents();
  return finish();
}
