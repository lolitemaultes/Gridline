// Gridline - K-404 part 2 (0.8.0) + 0.7.9 E3 follow-up tests:
//   1. Complete attach / hide / detach state machine (`decideChainEmbed`) for Studio's Device chain
//      native view embedding (visibility, scroll-clipping, collapse, panel closed, minimized,
//      overlay cover kHideCovered, single-editor floating-window conflict, Wayland/sandboxed
//      fallback, no-UI / refused / too-tall fallback, and K-142 IdlePace deep-sleep guarantee).
//   2. Native size negotiation (`negotiateNativeSize`) covering fixed-size, continuous resizable,
//      discrete step-size plugins (including snap-up retry), minimum-height rejection, and panel
//      resize refitting.
//   3. Edge-to-edge snapped row geometry (`computeRow`, `nativeBodyInViewport`) with mixed built-in,
//      native-embedded hosted, compact fallback, collapsed, and Shown-in-window cards.
//   4. 0.7.9 E3 sandboxed shared-memory in-use rest flag (`idlepace::editorInUseExternal` plus live
//      out-of-process sandbox child test verifying lock-free SHM `externalInUse()` on macOS).
//   5. Real in-tree VST3 (`IPlugView`) & CLAP (`CLAP_EXT_GUI`) native editor lifecycle (size,
//      canResize, constrain, attach to offscreen NSView parent, resize, detach).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <chrono>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "app/IdlePace.h"
#include "core/DeviceChainLayout.h"
#include "host/Backend.h"
#include "host/Dylib.h"
#include "host/HostedPlugins.h"
#include "host/PluginScan.h"
#include "host/sandbox/Sandbox.h"
#include "host/vst3/Vst3Scan.h"
#include "clap/Probe.h"
#include "vst3/Probe.h"

using namespace gl;
using namespace gl::devchain;

namespace {

const std::string kVst3Bundle = GRIDLINE_TESTPLUG_BUNDLE;
const std::string kClapBundle = GRIDLINE_CLAP_TESTPLUG;
const std::string kCliExe = GRIDLINE_CLI_EXE;
const std::string kVst3SynthUid = "47524944" "4C494E45" "54535931" "00000001";

void testStateMachine() {
  EmbedStateInput base;
  base.panelVisible = true;
  base.mainWindowVisible = true;
  base.expanded = true;
  base.unclippedInViewport = true;
  base.coveredByOverlay = false;
  base.floatingWindowOpen = false;
  base.platformSupportsEmbed = true;
  base.sandboxed = false;
  base.hasNativeInterface = true;
  base.fitsPanel = true;
  base.embedRefused = false;

  // 1. Happy path: all guards satisfied -> ShowAttached, active native embed
  {
    const EmbedDecision d = decideChainEmbed(base);
    expect(d.mode == HostedSlotMode::NativeEmbed, "happy path: NativeEmbed mode");
    expect(d.reason == EmbedFallbackReason::None, "happy path: no fallback reason");
    expect(d.action == EmbedAction::ShowAttached, "happy path: ShowAttached action");
    expect(!d.allowsDeepIdle, "happy path: active visible native view holds idle pace");
  }

  // 2. Panel closed -> immediate Detach + IdlePace deep sleep allowed
  {
    EmbedStateInput in = base;
    in.panelVisible = false;
    const EmbedDecision d = decideChainEmbed(in);
    expect(d.action == EmbedAction::Detach, "panel closed: immediately detaches");
    expect(d.allowsDeepIdle, "panel closed: allows IdlePace deep sleep");
  }

  // 3. Main window minimized / hidden / occluded -> immediate Detach + deep sleep
  {
    EmbedStateInput in = base;
    in.mainWindowVisible = false;
    const EmbedDecision d = decideChainEmbed(in);
    expect(d.action == EmbedAction::Detach, "main window minimized/hidden: immediately detaches");
    expect(d.allowsDeepIdle, "main window minimized/hidden: allows IdlePace deep sleep");
  }

  // 4. Device collapsed -> immediate Detach + deep sleep
  {
    EmbedStateInput in = base;
    in.expanded = false;
    const EmbedDecision d = decideChainEmbed(in);
    expect(d.action == EmbedAction::Detach, "collapsed device: immediately detaches");
    expect(d.allowsDeepIdle, "collapsed device: allows IdlePace deep sleep");
  }

  // 5. Device scrolled off-screen / clipped out -> immediate Detach + deep sleep
  {
    EmbedStateInput in = base;
    in.unclippedInViewport = false;
    const EmbedDecision d = decideChainEmbed(in);
    expect(d.action == EmbedAction::Detach, "scrolled off-screen: immediately detaches");
    expect(d.allowsDeepIdle, "scrolled off-screen: allows IdlePace deep sleep");
  }

  // 6. Covered by modal dialog / non-cuttable overlay -> HideCovered + deep sleep
  {
    EmbedStateInput in = base;
    in.coveredByOverlay = true;
    const EmbedDecision d = decideChainEmbed(in);
    expect(d.mode == HostedSlotMode::NativeEmbed, "overlay cover: mode stays NativeEmbed");
    expect(d.action == EmbedAction::HideCovered, "overlay cover: immediately hides via kHideCovered");
    expect(d.allowsDeepIdle, "overlay cover: allows IdlePace deep sleep while hidden");
  }

  // 7. Single-editor guarantee: floating window open -> ShownInWindow + Detach (overrides panelVisible)
  {
    EmbedStateInput in = base;
    in.floatingWindowOpen = true;
    const EmbedDecision d = decideChainEmbed(in);
    expect(d.mode == HostedSlotMode::ShownInWindow, "floating window open: ShownInWindow card");
    expect(d.reason == EmbedFallbackReason::FloatingWindowOpen, "floating window open: FloatingWindowOpen reason");
    expect(d.action == EmbedAction::Detach, "floating window open: guarantees inline native view is detached");
    expect(d.allowsDeepIdle, "floating window open: inline slot does not hold idle pace");
  }

  // 8. Wayland fallback -> CompactCard + Detach + deep sleep
  {
    EmbedStateInput in = base;
    in.platformSupportsEmbed = false;
    const EmbedDecision d = decideChainEmbed(in);
    expect(d.mode == HostedSlotMode::CompactCard, "Wayland: falls back cleanly to CompactCard");
    expect(d.reason == EmbedFallbackReason::WaylandUnsupported, "Wayland: WaylandUnsupported reason");
    expect(d.action == EmbedAction::Detach, "Wayland: never attaches native child");
    expect(d.allowsDeepIdle, "Wayland compact card: allows IdlePace deep sleep");
  }

  // 9. Sandboxed (out-of-process) fallback -> CompactCard + Detach + deep sleep
  {
    EmbedStateInput in = base;
    in.sandboxed = true;
    const EmbedDecision d = decideChainEmbed(in);
    expect(d.mode == HostedSlotMode::CompactCard, "sandboxed plugin: falls back cleanly to CompactCard");
    expect(d.reason == EmbedFallbackReason::SandboxedProcess, "sandboxed plugin: SandboxedProcess reason");
    expect(d.action == EmbedAction::Detach, "sandboxed plugin: never embeds inline");
    expect(d.allowsDeepIdle, "sandboxed compact card: allows IdlePace deep sleep");
  }

  // 10. No native UI / Generic editor -> CompactCard + Detach
  {
    EmbedStateInput in = base;
    in.hasNativeInterface = false;
    const EmbedDecision d = decideChainEmbed(in);
    expect(d.mode == HostedSlotMode::CompactCard && d.reason == EmbedFallbackReason::NoNativeInterface && d.action == EmbedAction::Detach,
           "no native interface: CompactCard + Detach");
  }

  // 11. Embed refused -> CompactCard + Detach
  {
    EmbedStateInput in = base;
    in.embedRefused = true;
    const EmbedDecision d = decideChainEmbed(in);
    expect(d.mode == HostedSlotMode::CompactCard && d.reason == EmbedFallbackReason::EmbedRefused && d.action == EmbedAction::Detach,
           "embed refused: CompactCard + Detach");
  }

  // 12. Too tall for panel -> CompactCard + Detach
  {
    EmbedStateInput in = base;
    in.fitsPanel = false;
    const EmbedDecision d = decideChainEmbed(in);
    expect(d.mode == HostedSlotMode::CompactCard && d.reason == EmbedFallbackReason::TooTallForPanel && d.action == EmbedAction::Detach,
           "too tall for panel: CompactCard + Detach");
  }
}

void testSizeNegotiation() {
  auto noop = [](int&, int&) {};

  // Fixed-size plugin (360 x 220)
  {
    const SizeProposal ok = negotiateNativeSize(360, 220, false, 300, 1200, noop);
    expect(ok.fits && ok.width == 360 && ok.height == 220, "fixed-size 360x220 fits in 300px panel");

    const SizeProposal exact = negotiateNativeSize(360, 220, false, 220, 1200, noop);
    expect(exact.fits && exact.width == 360 && exact.height == 220, "fixed-size fits at exact height boundary");

    const SizeProposal tol = negotiateNativeSize(360, 220, false, 218, 1200, noop);
    expect(tol.fits, "fixed-size honours kNativeFitTolerance rounding slack");

    // Size alone never refuses an interface: a taller one embeds at its own size and its card scrolls.
    const SizeProposal tall = negotiateNativeSize(360, 220, false, 180, 1200, noop);
    expect(tall.fits && tall.scrolls && tall.width == 360 && tall.height == 220, "fixed-size taller than panel embeds at its size and scrolls");

    const SizeProposal wide = negotiateNativeSize(1400, 220, false, 300, 1000, noop);
    expect(wide.fits && wide.width == 1400, "fixed-size wider than maxW embeds (the row scrolls)");
  }

  // Continuous resizable plugin (600 x 400, min 240 x 160, max 1200 x 800)
  {
    auto clampConstrain = [](int& w, int& h) {
      w = std::clamp(w, 240, 1200);
      h = std::clamp(h, 160, 800);
    };
    const SizeProposal small = negotiateNativeSize(600, 400, true, 240, 1200, clampConstrain);
    expect(small.fits && small.height == 240 && small.width == 360, "resizable aspect-fits 240px panel -> 360x240");

    const SizeProposal tall = negotiateNativeSize(600, 400, true, 420, 1200, clampConstrain);
    expect(tall.fits && tall.height == 420 && tall.width == 630, "panel resized taller -> smoothly grows to 630x420");

    const SizeProposal tooSmall = negotiateNativeSize(600, 400, true, 120, 1200, clampConstrain);
    expect(tooSmall.fits && tooSmall.scrolls && tooSmall.height == 160, "panel shorter than resizable minimum (160) -> its minimum, scrolling");
  }

  // Discrete-step plugin that snaps upward when asked for intermediate height (heights 200, 320, 480)
  {
    auto discreteUp = [](int& w, int& h) {
      if (h <= 200) h = 200;
      else if (h <= 320) h = 320;
      else h = 480;
      w = (h * 3) / 2;
    };
    // Panel body is 260px: first probe (260) snaps UP to 320 (> 260), retry probe finds 200 (<= 260)!
    const SizeProposal p = negotiateNativeSize(480, 320, true, 260, 1200, discreteUp);
    expect(p.fits && p.height == 200 && p.width == 300, "discrete snap-up plugin: smaller-probe retry finds nearest fitting size 300x200");

    // Panel body is 150px: even minimum supported height (200) exceeds 150 -> its smallest step, scrolling
    const SizeProposal fail = negotiateNativeSize(480, 320, true, 150, 1200, discreteUp);
    expect(fail.fits && fail.scrolls && fail.height == 200 && fail.width == 300, "discrete plugin taller than the body -> smallest step, scrolling");
  }
}

void testRowLayoutWithNativeEmbeds() {
  std::vector<DeviceSpec> specs;
  specs.push_back(DeviceSpec{558.0f, 400.0f, false, false, true});                    // 0: Built-in synth
  specs.push_back(DeviceSpec{600.0f, 360.0f, false, true, false, 320.0f, 200.0f, true});  // 1: Native CLAP embed
  specs.push_back(DeviceSpec{600.0f, 360.0f, false, true, false, 450.0f, 300.0f, true});  // 2: Native resizable VST3
  specs.push_back(DeviceSpec{600.0f, 360.0f, false, true, false, 0.0f, 0.0f, false});     // 3: Compact sandbox/Wayland card
  specs.push_back(DeviceSpec{600.0f, 360.0f, true, true, false, 320.0f, 200.0f, true});   // 4: Collapsed hosted device

  const RowLayout row = computeRow(specs, 360.0f, 0.0f, 1200.0f, true);
  expect(row.boxes.size() == 5, "row layout builds all 5 boxes");
  expect(std::fabs(row.boxes[1].w - (320.0f + 2.0f * kPadX)) < 0.01f, "native-embedded CLAP card snaps edge-to-edge around 320px view");
  expect(std::fabs(row.boxes[2].w - (450.0f + 2.0f * kPadX)) < 0.01f, "native-embedded VST3 card snaps edge-to-edge around 450px view");
  expect(std::fabs(row.boxes[3].w - kHostedCardW) < 0.01f, "fallback compact card uses kHostedCardW");
  expect(std::fabs(row.boxes[4].w - kCollapsedW) < 0.01f, "collapsed hosted device uses slim kCollapsedW strip");
  expect(std::fabs((row.boxes[1].x + row.boxes[1].w + kGap) - row.boxes[2].x) < 0.01f, "native-embedded cards sit edge-to-edge with kGap");
  expect(std::fabs(row.boxes[1].h - row.cardH) < 0.01f && std::fabs(row.boxes[2].h - row.cardH) < 0.01f, "all cards match panel height");

  // Viewport visibility helper
  expect(nativeBodyInViewport(100.0f, 320.0f, 0.0f, 800.0f, true), "fully inside viewport: unclipped");
  expect(nativeBodyInViewport(700.0f, 320.0f, 0.0f, 800.0f, false), "partially inside viewport: visible for native clip view");
  expect(!nativeBodyInViewport(700.0f, 320.0f, 0.0f, 800.0f, true), "partially outside viewport: requireFullyUnclipped is false");
  expect(!nativeBodyInViewport(900.0f, 320.0f, 0.0f, 800.0f, false), "scrolled past right edge: clipped out");
  expect(!nativeBodyInViewport(0.0f, 320.0f, 400.0f, 800.0f, false), "scrolled past left edge: clipped out");

  // Horizontal scrollbar geometry, thumb dragging, rail paging & clamping
  const ScrollbarGeom fit = computeScrollbar(10.0f, 1010.0f, 1000.0f, 800.0f, 120.0f);
  expect(!fit.scrollable, "scrollbar not scrollable when totalW <= viewW");
  expect(fit.maxScroll == 0.0f && fit.clampedScroll == 0.0f, "scrollbar clamps stale scrollX to 0 when all devices fit");
  expect(fit.thumbX0 == 10.0f && fit.thumbX1 == 1010.0f, "resting thumb fills full rail when no overflow");

  const ScrollbarGeom ov = computeScrollbar(10.0f, 1010.0f, 1000.0f, 2500.0f, 0.0f);
  expect(ov.scrollable && std::fabs(ov.maxScroll - 1500.0f) < 0.5f, "overflowing chain exposes scrollable rail (maxScroll=1500)");
  expect(ov.thumbX0 == 10.0f && std::fabs((ov.thumbX1 - ov.thumbX0) - 400.0f) < 1.5f, "thumb scales proportionally to viewW/totalW (400px)");

  const ScrollbarGeom narrow = computeScrollbar(10.0f, 310.0f, 300.0f, 9000.0f, 0.0f);
  expect(narrow.scrollable && (narrow.thumbX1 - narrow.thumbX0) >= kScrollbarMinThumb - 0.5f,
         "narrow docked pane enforces minimum draggable thumb width");

  const float dragMid = scrollFromThumbDrag(ov, 10.0f + 300.0f, 0.0f);
  expect(std::fabs(dragMid - 750.0f) < 2.0f, "thumb drag to midpoint scrolls 1:1 to 50% (750px)");
  const float dragEnd = scrollFromThumbDrag(ov, 2000.0f, 0.0f);
  expect(std::fabs(dragEnd - 1500.0f) < 0.5f, "thumb drag past right edge clamps to maxScroll");
  const float dragStart = scrollFromThumbDrag(ov, -500.0f, 0.0f);
  expect(dragStart == 0.0f, "thumb drag past left edge clamps to 0");

  const float pageR = scrollFromRailClick(ov, 1000.0f, 800.0f);
  expect(std::fabs(pageR - 850.0f) < 1.0f, "rail click right of thumb pages forward by 85% viewport");
  const ScrollbarGeom ovMid = computeScrollbar(10.0f, 1010.0f, 1000.0f, 2500.0f, 1000.0f);
  const float pageL = scrollFromRailClick(ovMid, 1000.0f, 20.0f);
  expect(std::fabs(pageL - 150.0f) < 1.0f, "rail click left of thumb pages backward by 85% viewport");

  // Narrow tall docked column (e.g. docked right with Mixer, 335x773): built-in cards cap width cleanly
  // (K-631: such a column stacks its cards; the cap is the stack's)
  const RowLayout narrowDock = computeVerticalStack(specs, 335.0f, 0.0f, 773.0f, true);
  expect(narrowDock.boxes[0].w <= 335.0f, "narrow tall docked pane caps built-in card width to fit viewport cleanly");

  // Natural size: built-in editors never upscale past 1.0x and a tall Center dock caps cardH at natural height
  expect(std::fabs(kMaxScale - 1.0f) < 0.001f, "kMaxScale (natural size, vertical stack) capped at 1.0x");
  expect(fitScale(780.0f, 400.0f) <= 1.001f, "fitScale (natural size) never scales built-ins above 1.0x");
  // Natural size (100 %): the tall Center dock caps cardH at the tallest device's natural height.
  const RowLayout centerDock = computeRow(specs, 780.0f, 0.0f, 876.0f, true, SizeMode::Natural);
  expect(centerDock.cardH < 500.0f && centerDock.cardH >= 400.0f,
         "natural size: tall Center dock caps cardH at natural 100% height");
  expect(centerDock.boxes[0].scale <= 1.001f, "natural size: Center dock built-in stays <= 1.0x native scale");
  // Fill (default): the cards take the panel's height instead of leaving it empty below.
  const RowLayout centerFill = computeRow(specs, 780.0f, 0.0f, 876.0f, true);
  expect(std::fabs(centerFill.cardH - 780.0f) < 0.5f, "fill: tall Center dock cards take the panel's full height");

  // Fix #2: Auto Vertical Stack orientation for narrow/portrait docks (e.g. 335x818 beside Mixer)
  expect(chooseOrientation(876.0f, 320.0f) == Orientation::Horizontal, "wide bottom dock chooses Horizontal row");
  expect(chooseOrientation(876.0f, 800.0f) == Orientation::Horizontal, "wide Center dock chooses Horizontal row");
  expect(chooseOrientation(335.0f, 780.0f) == Orientation::Vertical, "narrow portrait sidebar (335x780) chooses Vertical stack");
  expect(chooseOrientation(335.0f, 230.0f) == Orientation::Horizontal, "short narrow dock stays Horizontal");
  expect(chooseOrientation(335.0f, 240.0f) == Orientation::Vertical, "a narrow dock stacks from 240 px on (K-631)");

  const RowLayout vstack = computeVerticalStack(specs, 315.0f, 0.0f, 700.0f, true);
  expect(vstack.orientation == Orientation::Vertical, "vertical stack sets Vertical orientation");
  expect(vstack.boxes.size() == 5, "vertical stack lays out all 5 devices");
  expect(std::fabs(vstack.boxes[0].w - 315.0f) < 0.5f, "vertical stack cards fill column width cleanly");
  expect(vstack.boxes[0].h < 320.0f && vstack.boxes[0].h > 180.0f, "vertical built-in card uses snug content height (no dead vertical void)");
  expect(std::fabs(vstack.boxes[4].h - kHeaderH) < 0.5f, "vertical collapsed card becomes sleek horizontal title bar (kHeaderH)");
  expect(vstack.boxes[1].y > vstack.boxes[0].y + vstack.boxes[0].h, "vertical stack separates instrument and effect with signal gap");
  expect(vstack.totalH > 700.0f, "vertical stack accumulates total scrollable height");
  const RowLayout vScrolled = computeVerticalStack(specs, 315.0f, 600.0f, 300.0f, true);
  expect(!vScrolled.boxes[0].visible, "vertical stack culls scrolled-above devices off-screen");
}

void testSandboxShmInUseFlag() {
  using idlepace::editorInUseExternal;
  // Pure E3 logic verification
  expect(editorInUseExternal(-1, false, false, false), "E3 SHM unknown (-1): conservative true (Wayland/unsupported)");
  expect(!editorInUseExternal(0, true, false, false), "E3 SHM idle (0) + pointer away + no keys: host & plugin MAY REST");
  expect(editorInUseExternal(0, true, true, false), "E3 SHM idle (0) + parent sees pointer over frame: ZERO wake delay");
  expect(editorInUseExternal(0, true, false, true), "E3 SHM idle (0) + bar has keyboard: active");
  expect(editorInUseExternal(1, true, false, false), "E3 SHM active (1) from sandbox child: immediate active (zero delay)");
  expect(!editorInUseExternal(0, false, true, true), "E3 SHM idle (0) + hidden/closed: not engaged");

  // Live out-of-process sandbox child SHM flag verification (macOS opens real Cocoa window in quiet mode)
  if (!kCliExe.empty()) {
    std::string err;
    auto sb = host::createSandboxBackend(kCliExe, "clap", kClapBundle, "org.gridline.test.synth", &err, "K404 Sandbox Test");
    expect(sb != nullptr, ("sandbox child started cleanly: " + err).c_str());
    if (sb) {
      expect(sb->prepare(48000.0, 256), "sandbox plugin prepared");
#if defined(__APPLE__)
      if (sb->hasEditor()) {
        auto ed = sb->createEditor();
        expect(ed != nullptr && ed->external(), "macOS sandbox editor is external");
        if (ed) {
          expect(ed->externalInUse() == -1, "before attach: SHM in-use is unknown (-1)");
          const bool ok = ed->attach(nullptr);
          expect(ok, "macOS sandbox editor attached in quiet mode");
          if (ok) {
            // The helper publishes the flag once its editor is up; a slow machine needs a moment.
            sb->idle();
            int st = ed->externalInUse();
            for (int k = 0; k < 300 && st == -1; ++k) {
              std::this_thread::sleep_for(std::chrono::milliseconds(10));
              sb->idle();
              st = ed->externalInUse();
            }
            expect(st == 0 || st == 1, "open macOS sandbox editor publishes concrete SHM in-use flag (0=idle or 1=active, never unknown)");
            std::printf("sandbox SHM externalInUse while open (quiet mode) = %d\n", st);
          }
          ed.reset();
          sb->idle();
          // After closing, child resets flag to Unknown (0) -> -1
          expect(sb->hasEditor(), "sandbox backend remains healthy after closing editor");
        }
      }
#endif
    }
  }
}

void testRealPluginEditorLifecycles() {
#if defined(__APPLE__)
  // 1. Real VST3 IPlugView lifecycle (360 x 220 fixed-size Cocoa view)
  {
    const host::ScanResult sr = vst3::scanBundleInProcess(kVst3Bundle);
    expect(sr.ok, "VST3 test bundle scanned");
    const host::Format* fmt = host::findFormat("vst3");
    expect(fmt != nullptr, "VST3 format available");
    std::string err;
    auto backend = fmt ? fmt->create(kVst3Bundle, kVst3SynthUid, &err) : nullptr;
    expect(backend != nullptr, ("VST3 test synth created: " + err).c_str());
    if (backend) {
      expect(backend->prepare(48000.0, 256), "VST3 test synth prepared");
      expect(backend->hasEditor(), "VST3 test synth reports IPlugView editor");
      auto ed = backend->createEditor();
      expect(ed != nullptr, "VST3 IPlugView created");
      if (ed) {
        int w = 0, h = 0;
        expect(ed->size(w, h) && w == 360 && h == 220, "VST3 IPlugView reports 360x220");
        expect(!ed->canResize(), "VST3 test view reports canResize == false");
        const SizeProposal fits = negotiateNativeSize(w, h, ed->canResize(), 300, 1200, [&](int& cw, int& ch) { ed->constrain(cw, ch); });
        const SizeProposal nofit = negotiateNativeSize(w, h, ed->canResize(), 160, 1200, [&](int& cw, int& ch) { ed->constrain(cw, ch); });
        expect(fits.fits && fits.width == 360 && fits.height == 220, "VST3 negotiates 360x220 for 300px panel");
        expect(nofit.fits && nofit.scrolls && nofit.height == 220, "VST3 in a 160px panel embeds at 360x220 and scrolls");
        void* parent = host::offscreenEditorParent(w, h);
        expect(parent != nullptr, "offscreen Cocoa parent created");
        expect(ed->attach(parent), "VST3 IPlugView::attached(NSView) succeeded");
        host::pumpOffscreenEvents(0.02);
        ed.reset();
        host::closeOffscreenEditorParent();
      }
    }
  }

  // 2. Real CLAP GUI lifecycle with GRIDLINE_TEST_GAIN_GUI=1 + GRIDLINE_TEST_RESIZABLE_GUI=1
  {
    ::setenv("GRIDLINE_TEST_GAIN_GUI", "1", 1);
    ::setenv("GRIDLINE_TEST_RESIZABLE_GUI", "1", 1);
    const host::Format* fmt = host::findFormat("clap");
    expect(fmt != nullptr, "CLAP format available");
    std::string err;
    auto backend = fmt ? fmt->create(kClapBundle, "org.gridline.test.gain", &err) : nullptr;
    expect(backend != nullptr, ("CLAP test gain created: " + err).c_str());
    if (backend) {
      expect(backend->prepare(48000.0, 256), "CLAP test gain prepared");
      expect(backend->hasEditor(), "CLAP test gain reports CLAP_EXT_GUI");
      auto ed = backend->createEditor();
      expect(ed != nullptr, "CLAP GUI created");
      if (ed) {
        int w = 0, h = 0;
        expect(ed->size(w, h) && w == 320 && h == 200, "CLAP GUI starts at 320x200");
        expect(ed->canResize(), "CLAP resizable test GUI reports canResize == true");
        const SizeProposal pTall = negotiateNativeSize(w, h, ed->canResize(), 360, 1200, [&](int& cw, int& ch) { ed->constrain(cw, ch); });
        expect(pTall.fits && pTall.height == 360 && pTall.width >= 240, "CLAP adjust_size negotiates 360px height cleanly");
        const SizeProposal pSmall = negotiateNativeSize(w, h, ed->canResize(), 120, 1200, [&](int& cw, int& ch) { ed->constrain(cw, ch); });
        expect(pSmall.fits && pSmall.scrolls && pSmall.height == 160, "CLAP adjust_size: 120px body -> its 160px minimum, scrolling");
        void* parent = host::offscreenEditorParent(pTall.width, pTall.height);
        expect(ed->attach(parent), "CLAP GUI set_parent(COCOA) + show() succeeded");
        ed->setSize(pTall.width, pTall.height);
        int w2 = 0, h2 = 0;
        expect(ed->size(w2, h2) && w2 == pTall.width && h2 == pTall.height, "CLAP GUI set_size persisted resized frame");
        host::pumpOffscreenEvents(0.02);
        ed.reset();
        host::closeOffscreenEditorParent();
      }
    }
  }
#endif
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k404_native_embed");
  testStateMachine();
  testSizeNegotiation();
  testRowLayoutWithNativeEmbeds();
  testSandboxShmInUseFlag();
  testRealPluginEditorLifecycles();
  return finish();
}
