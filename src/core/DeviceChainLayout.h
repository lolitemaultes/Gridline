// Gridline - K-404: pure geometry and visibility culling for the Studio Device chain.
//
// Each device card snaps to the Device chain panel's full inner height. Built-in plugin editors
// scale crisply to fit the available body height (clamped to [kMinScale, kMaxScale]); collapsed
// devices become slim vertical strips (kCollapsedW) and off-screen devices are culled (visible =
// false) so neither runs editor drawing, scopes or meters.
//
// Pure header (no ImGui / SDL dependency), unit-tested in tests/test_k404_device_chain.cpp.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace gl::devchain {

// K-405 forward compatibility: Row is shipped in 0.7.9; Braid (Graph view) joins in 0.8.0.
enum class ViewMode : int { Row = 0 };
enum class Orientation : int { Horizontal = 0, Vertical = 1 };

constexpr float kTopBarH = 26.0f;       // sleek Device chain top context & action bar height
constexpr float kCanvasPad = 4.0f;      // clean breathing room around cards inside the scroll canvas
constexpr float kHeaderH = 26.0f;       // consistent sleek device header bar across every slot
constexpr float kCollapsedW = 30.0f;    // slim vertical strip when collapsed horizontally (zero scopes/editor)
constexpr float kHostedCardW = 296.0f;  // compact card width for installed third-party plugins (untruncated titles)
constexpr float kCompactNaturalH = 296.0f;  // natural compact card height in tall horizontal docks
constexpr float kVerticalCompactBodyH = 196.0f;  // snug compact card body height in vertical stack mode
constexpr float kAddCardW = 136.0f;     // "+ Add effect" end-of-chain card width (horizontal mode)
constexpr float kVerticalAddCardH = 74.0f;  // end-of-chain "+ Add effect" card height (vertical stack mode)
constexpr float kGap = 4.0f;            // crisp edge-to-edge seam between cards
constexpr float kSignalGap = 14.0f;     // slim signal-flow chevron gap after the instrument
constexpr float kPadX = 4.0f;           // inner horizontal padding around the scaled editor body
constexpr float kPadY = 4.0f;           // inner vertical padding around the scaled editor body
constexpr float kMinCardH = 88.0f;      // minimum card height even in a tiny panel
constexpr float kMinExpandedW = 212.0f; // minimum expanded card width so header buttons never collide
constexpr float kMinScale = 0.35f;      // smallest crisp vector fit scale (compact lower pane)
constexpr float kMaxScale = 1.0f;       // never upscale built-in editors above 100% native resolution
constexpr float kMaxChainNativeW = 820.0f;  // cap single resizable hosted plugin width inside Device chain
constexpr float kMaxChainNativeH = 520.0f;  // cap single resizable hosted plugin height inside Device chain
constexpr float kPortraitMaxW = 460.0f; // narrow sidebar width threshold for auto Vertical Stack mode
constexpr float kPortraitAspect = 1.25f;    // height > width * 1.25 triggers Vertical Stack mode
constexpr float kScrollbarH = 16.0f;    // dedicated Gridline horizontal scrollbar strip height
constexpr float kScrollbarW = 16.0f;    // dedicated Gridline vertical scrollbar strip width
constexpr float kScrollbarMinThumb = 28.0f;  // minimum draggable thumb length (px)
constexpr float kMiscPageW = 600.0f;  // channel Misc page content width (matches the channel window)
constexpr float kMiscPageCardW = kMiscPageW + kScrollbarW + 2.0f * kPadX;  // content + scroll rail + card padding
constexpr int kMinNativeW = 64;         // smallest valid embedded native view width (window units)
constexpr int kMinNativeH = 48;         // smallest valid embedded native view height (window units)
constexpr int kNativeFitTolerance = 2;  // rounding tolerance when checking if native view fits panel
constexpr int kMaxNativeW = 2000;       // defensive cap on negotiated native view width

// Auto-orientation: narrow portrait docks (e.g. docked right beside Mixer) stack cleanly top-to-bottom.
inline Orientation chooseOrientation(float viewW, float availH) {
  if (viewW > 0.0f && viewW < kPortraitMaxW && availH > viewW * kPortraitAspect) return Orientation::Vertical;
  return Orientation::Horizontal;
}

// K-404 part 2: how an installed third-party plugin slot is presented inside Studio's Device chain.
enum class HostedSlotMode : int {
  CompactCard = 0,    // fallback compact card (Wayland, sandboxed, generic, too tall, no UI, refused)
  NativeEmbed = 1,    // real native interface embedded inline (VST3 / CLAP / AU / LV2)
  ShownInWindow = 2,  // single-editor guarantee: plugin's floating / standalone window is open
};

enum class EmbedFallbackReason : int {
  None = 0,
  FloatingWindowOpen,  // floating / standalone window is already open (never two editors)
  WaylandUnsupported,  // Wayland cannot host embedded X11/child plugin views
  SandboxedProcess,    // out-of-process sandboxed plugin falls back to compact card
  NoNativeInterface,   // plugin has no UI, is loading/crashed, or user chose Generic editor
  TooTallForPanel,     // plugin's minimum / fixed height exceeds Device chain panel body height
  EmbedRefused,        // plugin returned external() or attach() failed
};

// K-142 / K-142e: lifecycle action for an inline Device chain native child view.
enum class EmbedAction : int {
  None = 0,          // not an embedded native view
  ShowAttached = 1,  // attach (if needed) and show at negotiated frame coordinates
  HideCovered = 2,   // keep attached but immediately hide via kHideCovered while overlay covers it
  Detach = 3,        // immediately hide & detach so plugin timers/views stop and IdlePace sleeps
};

struct SizeProposal {
  int width = 0;
  int height = 0;
  bool fits = false;
};

// Queries a plugin editor's nearest supported size to fit `availH` (native window units).
// `constrainFn(int& w, int& h)` wraps VST3 IPlugView::checkSizeConstraint / CLAP gui->adjust_size.
// Fixed-size editors fit iff their natural height <= availH + kNativeFitTolerance.
// Resizable editors propose an aspect-preserving size matching `availH` through `constrainFn`,
// falling back to smaller probes if a plugin snaps discrete sizes upward past `availH`.
template <typename ConstrainFn>
inline SizeProposal negotiateNativeSize(int natW, int natH, bool canResize, int availH, int maxW, ConstrainFn&& constrainFn) {
  SizeProposal out;
  const int limW = maxW > kMinNativeW ? std::min(maxW, kMaxNativeW) : kMaxNativeW;
  if (natW < kMinNativeW || natH < kMinNativeH || availH < kMinNativeH) return out;
  if (!canResize) {
    out.width = natW;
    out.height = natH;
    out.fits = natH <= availH + kNativeFitTolerance && natW <= limW;
    return out;
  }
  const double aspect = static_cast<double>(natW) / static_cast<double>(natH);
  auto tryProbe = [&](int targetH) -> bool {
    int pw = std::clamp(static_cast<int>(std::lround(static_cast<double>(targetH) * aspect)), kMinNativeW, limW);
    int ph = std::max(kMinNativeH, targetH);
    constrainFn(pw, ph);
    if (pw >= kMinNativeW && ph >= kMinNativeH && ph <= availH + kNativeFitTolerance && pw <= limW) {
      out.width = pw;
      out.height = ph;
      out.fits = true;
      return true;
    }
    if (out.width == 0) {
      out.width = pw;
      out.height = ph;
    }
    return false;
  };
  if (tryProbe(availH)) return out;
  const int smaller = std::max(kMinNativeH, (availH * 3) / 4);
  if (smaller < availH && tryProbe(smaller)) return out;
  if (kMinNativeH < smaller && tryProbe(kMinNativeH)) return out;
  return out;
}

struct EmbedStateInput {
  bool panelVisible = false;          // Studio Device chain panel is open & drawing this frame
  bool mainWindowVisible = true;      // main OS window is visible, unminimized and unoccluded
  bool expanded = true;               // device card is expanded (not collapsed 30 px strip)
  bool unclippedInViewport = true;    // device native body intersects scroll viewport (non-empty)
  bool coveredByOverlay = false;      // modal dialog or non-cuttable overlay covers the view
  bool floatingWindowOpen = false;    // single-editor guarantee: floating/standalone window is open
  bool platformSupportsEmbed = true;  // macOS / Windows / X11 (false on Wayland)
  bool sandboxed = false;             // out-of-process sandboxed plugin -> compact card
  bool hasNativeInterface = true;     // plugin reports editorAvailable() && !genericEditor
  bool fitsPanel = true;              // negotiated native size fits Device chain panel height
  bool embedRefused = false;          // plugin returned external() or attach() failed
};

struct EmbedDecision {
  HostedSlotMode mode = HostedSlotMode::CompactCard;
  EmbedFallbackReason reason = EmbedFallbackReason::None;
  EmbedAction action = EmbedAction::Detach;
  bool allowsDeepIdle = true;  // true when IdlePace may enter deep sleep for this slot
};

// Pure attach / hide / detach state machine enforcing K-404 single-editor and K-142 CPU/idle rules.
inline EmbedDecision decideChainEmbed(const EmbedStateInput& in) {
  EmbedDecision d;
  if (in.floatingWindowOpen) {
    d.mode = HostedSlotMode::ShownInWindow;
    d.reason = EmbedFallbackReason::FloatingWindowOpen;
    d.action = EmbedAction::Detach;
    d.allowsDeepIdle = true;
    return d;
  }
  if (!in.platformSupportsEmbed) {
    d.mode = HostedSlotMode::CompactCard;
    d.reason = EmbedFallbackReason::WaylandUnsupported;
    d.action = EmbedAction::Detach;
    d.allowsDeepIdle = true;
    return d;
  }
  if (in.sandboxed) {
    d.mode = HostedSlotMode::CompactCard;
    d.reason = EmbedFallbackReason::SandboxedProcess;
    d.action = EmbedAction::Detach;
    d.allowsDeepIdle = true;
    return d;
  }
  if (!in.hasNativeInterface) {
    d.mode = HostedSlotMode::CompactCard;
    d.reason = EmbedFallbackReason::NoNativeInterface;
    d.action = EmbedAction::Detach;
    d.allowsDeepIdle = true;
    return d;
  }
  if (in.embedRefused) {
    d.mode = HostedSlotMode::CompactCard;
    d.reason = EmbedFallbackReason::EmbedRefused;
    d.action = EmbedAction::Detach;
    d.allowsDeepIdle = true;
    return d;
  }
  if (!in.fitsPanel) {
    d.mode = HostedSlotMode::CompactCard;
    d.reason = EmbedFallbackReason::TooTallForPanel;
    d.action = EmbedAction::Detach;
    d.allowsDeepIdle = true;
    return d;
  }
  d.mode = HostedSlotMode::NativeEmbed;
  d.reason = EmbedFallbackReason::None;
  if (!in.panelVisible || !in.mainWindowVisible || !in.expanded || !in.unclippedInViewport) {
    d.action = EmbedAction::Detach;
    d.allowsDeepIdle = true;
    return d;
  }
  if (in.coveredByOverlay) {
    d.action = EmbedAction::HideCovered;
    d.allowsDeepIdle = true;
    return d;
  }
  d.action = EmbedAction::ShowAttached;
  d.allowsDeepIdle = false;
  return d;
}

// True when a card's native body `[bodyX, bodyX + bodyW]` has non-empty visibility inside the
// horizontal scroll viewport `[scrollX, scrollX + viewW]`. When `requireFullyUnclipped` is true,
// the entire body must sit inside the viewport (used when clipping is not desired).
inline bool nativeBodyInViewport(float bodyX, float bodyW, float scrollX, float viewW, bool requireFullyUnclipped = false) {
  if (bodyW <= 0.0f) return false;
  if (viewW <= 0.0f) return true;
  const float v0 = std::max(bodyX, scrollX);
  const float v1 = std::min(bodyX + bodyW, scrollX + viewW);
  const float visW = v1 - v0;
  if (requireFullyUnclipped) return visW >= bodyW - 2.0f;
  return visW > 1.0f;
}

struct DeviceSpec {
  float designW = 600.0f;      // editor design width at 100 % (logical px)
  float designH = 360.0f;      // measured or estimated design height at 100 % (logical px)
  bool collapsed = false;      // true: renders as a slim kCollapsedW vertical strip
  bool hosted = false;         // true: installed third-party plugin slot
  bool isInstrument = false;   // true: signal-flow chevron sits after this card when effects follow
  float nativeW = 0.0f;        // K-404 part 2: negotiated native view width (logical ImGui px)
  float nativeH = 0.0f;        // K-404 part 2: negotiated native view height (logical ImGui px)
  bool nativeEmbedded = false; // K-404 part 2: true when real native view embeds inline
  bool miscPage = false;       // instrument showing the channel's Misc page in its inline card
};

struct DeviceBox {
  float x = 0.0f;        // card left offset inside the chain canvas (from 0)
  float y = 0.0f;        // card top offset inside the chain canvas (0 in horizontal mode)
  float w = 0.0f;        // snapped card width
  float h = 0.0f;        // snapped card height
  float bodyW = 0.0f;    // inner body width (w - 2 * kPadX)
  float bodyH = 0.0f;    // inner body height (h - kHeaderH - 2 * kPadY)
  float scale = 1.0f;    // vector scale for built-in editor (1.0 for hosted / collapsed)
  float scaledW = 0.0f;  // floor(designW * scale)
  float scaledH = 0.0f;  // ceil(designH * scale)
  bool visible = true;   // intersects active scroll viewport
};

struct RowLayout {
  Orientation orientation = Orientation::Horizontal;
  std::vector<DeviceBox> boxes;
  float addX = 0.0f;    // left offset of the "+ Add effect" card
  float addY = 0.0f;    // top offset of the "+ Add effect" card (vertical mode)
  float totalW = 0.0f;  // total scrollable row width
  float totalH = 0.0f;  // total scrollable stack height
  float cardH = 0.0f;   // snapped height of every card in horizontal row mode
};

// Vector scale that fits an editor of `designH` design pixels into `bodyH` logical pixels.
inline float fitScale(float bodyH, float designH) {
  if (!(bodyH > 0.0f) || !(designH > 0.0f)) return 1.0f;
  const float raw = bodyH / designH;
  const float clamped = std::clamp(raw, kMinScale, kMaxScale);
  // Quantise to 0.5 % steps to avoid sub-pixel shimmer on fractional heights.
  return std::floor(clamped * 200.0f + 0.001f) / 200.0f;
}

// Fallback design height before an editor has been measured once.
inline float estimateDesignHeight(float designW) {
  return std::clamp(std::round(designW * 0.60f), 200.0f, 520.0f);
}

// Natural 100% card height cap for horizontal row mode so tall docks (e.g. Center tab) never
// stretch cards into giant empty vertical grey voids past the tallest expanded device's natural size.
inline float naturalRowCardHeight(const std::vector<DeviceSpec>& specs, float panelH) {
  const float avail = std::max(kMinCardH, std::floor(panelH));
  float maxNatH = 0.0f;
  for (const DeviceSpec& sp : specs) {
    if (sp.collapsed) continue;
    if (sp.miscPage) {
      maxNatH = avail;  // the instrument's Misc page fills the panel and scrolls inside
    } else if (sp.hosted) {
      if (sp.nativeEmbedded && sp.nativeH > 0.0f)
        maxNatH = std::max(maxNatH, kHeaderH + 2.0f * kPadY + std::ceil(sp.nativeH));
      else
        maxNatH = std::max(maxNatH, kCompactNaturalH);
    } else {
      const float dw = std::max(160.0f, sp.designW);
      const float dh = sp.designH > 16.0f ? sp.designH : estimateDesignHeight(dw);
      maxNatH = std::max(maxNatH, kHeaderH + 2.0f * kPadY + std::ceil(dh));
    }
  }
  if (maxNatH <= 0.0f) maxNatH = std::min(avail, 260.0f);
  return std::max(kMinCardH, std::min(avail, std::floor(maxNatH)));
}

// Computes snapped edge-to-edge card geometry and horizontal viewport culling for the chain row.
inline RowLayout computeRow(const std::vector<DeviceSpec>& specs, float panelH, float scrollX, float viewW, bool hasAddCard = true) {
  RowLayout out;
  out.orientation = Orientation::Horizontal;
  out.cardH = naturalRowCardHeight(specs, panelH);
  const float bodyH = std::max(24.0f, out.cardH - kHeaderH - 2.0f * kPadY);
  const float view0 = scrollX;
  const float view1 = scrollX + std::max(0.0f, viewW);
  float x = 0.0f;
  out.boxes.reserve(specs.size());
  for (size_t i = 0; i < specs.size(); ++i) {
    const DeviceSpec& sp = specs[i];
    if (i > 0) {
      x += specs[i - 1].isInstrument ? kSignalGap : kGap;
    }
    DeviceBox b;
    b.x = x;
    b.y = 0.0f;
    b.h = out.cardH;
    b.bodyH = bodyH;
    if (sp.collapsed) {
      b.w = kCollapsedW;
      b.bodyW = 0.0f;
      b.scale = 1.0f;
      b.scaledW = 0.0f;
      b.scaledH = 0.0f;
    } else if (sp.miscPage) {
      b.w = std::max(kMinExpandedW, kMiscPageCardW);
      b.bodyW = std::max(40.0f, b.w - 2.0f * kPadX);
      b.scale = 1.0f;
      b.scaledW = std::min(b.bodyW, kMiscPageW);
      b.scaledH = bodyH;
    } else if (sp.hosted) {
      if (sp.nativeEmbedded && sp.nativeW > 0.0f && sp.nativeH > 0.0f) {
        const float nw = std::ceil(sp.nativeW);
        const float nh = std::ceil(sp.nativeH);
        b.w = std::max(kMinExpandedW, nw + 2.0f * kPadX);
        b.bodyW = std::max(40.0f, b.w - 2.0f * kPadX);
        b.scale = 1.0f;
        b.scaledW = std::min(b.bodyW, nw);
        b.scaledH = std::min(bodyH, nh);
      } else {
        b.w = kHostedCardW;
        b.bodyW = std::max(40.0f, b.w - 2.0f * kPadX);
        b.scale = 1.0f;
        b.scaledW = b.bodyW;
        b.scaledH = bodyH;
      }
    } else {
      const float dw = std::max(160.0f, sp.designW);
      const float dh = sp.designH > 16.0f ? sp.designH : estimateDesignHeight(dw);
      float sc = fitScale(bodyH, dh);
      if (viewW > 0.0f) {
        const float maxBodyW = std::max(kMinExpandedW - 2.0f * kPadX, viewW - 2.0f * kPadX - 10.0f);
        if (dw * sc > maxBodyW) {
          const float wScale = std::clamp(maxBodyW / dw, kMinScale, kMaxScale);
          sc = std::min(sc, std::floor(wScale * 200.0f + 0.001f) / 200.0f);
        }
      }
      b.scale = sc;
      b.scaledW = std::floor(dw * b.scale + 0.01f);
      b.scaledH = std::ceil(dh * b.scale - 0.01f);
      b.w = std::max(kMinExpandedW, b.scaledW + 2.0f * kPadX);
      b.bodyW = std::max(40.0f, b.w - 2.0f * kPadX);
    }
    // Viewport culling: a card is visible iff it overlaps [view0, view1] by > 1 px.
    b.visible = (viewW <= 0.0f) ? true : (b.x + b.w > view0 + 1.0f && b.x < view1 - 1.0f);
    x += b.w;
    out.boxes.push_back(b);
  }
  if (hasAddCard) {
    if (!specs.empty()) x += specs.back().isInstrument ? kSignalGap : kGap;
    out.addX = x;
    x += kAddCardW;
  } else {
    out.addX = x;
  }
  out.totalW = x;
  out.totalH = out.cardH;
  return out;
}

// Vertical stack layout for narrow/portrait docked panes (e.g. docked right beside Mixer):
// each card fills the column width cleanly with snug content height (zero empty vertical voids)
// and culls off-screen cards along Y.
inline RowLayout computeVerticalStack(const std::vector<DeviceSpec>& specs, float viewW, float scrollY, float viewH,
                                      bool hasAddCard = true) {
  RowLayout out;
  out.orientation = Orientation::Vertical;
  const float cardW = std::max(kMinExpandedW, std::floor(viewW));
  const float bodyW = std::max(40.0f, cardW - 2.0f * kPadX);
  const float view0 = scrollY;
  const float view1 = scrollY + std::max(0.0f, viewH);
  float y = 0.0f;
  out.boxes.reserve(specs.size());
  for (size_t i = 0; i < specs.size(); ++i) {
    const DeviceSpec& sp = specs[i];
    if (i > 0) {
      y += specs[i - 1].isInstrument ? kSignalGap : kGap;
    }
    DeviceBox b;
    b.x = 0.0f;
    b.y = y;
    b.w = cardW;
    b.bodyW = bodyW;
    if (sp.collapsed) {
      b.h = kHeaderH;
      b.bodyH = 0.0f;
      b.scale = 1.0f;
      b.scaledW = 0.0f;
      b.scaledH = 0.0f;
    } else if (sp.miscPage) {
      const float fitH = viewH > 0.0f ? viewH - kHeaderH - 2.0f * kPadY : 420.0f;
      b.bodyH = std::clamp(fitH, 220.0f, kMaxChainNativeH);
      b.h = kHeaderH + 2.0f * kPadY + b.bodyH;
      b.scale = 1.0f;
      b.scaledW = std::min(bodyW, kMiscPageW);
      b.scaledH = b.bodyH;
    } else if (sp.hosted) {
      if (sp.nativeEmbedded && sp.nativeW > 0.0f && sp.nativeH > 0.0f && sp.nativeW <= bodyW + kNativeFitTolerance) {
        b.bodyH = std::min(kMaxChainNativeH, std::ceil(sp.nativeH));
        b.h = kHeaderH + 2.0f * kPadY + b.bodyH;
        b.scale = 1.0f;
        b.scaledW = std::min(bodyW, std::ceil(sp.nativeW));
        b.scaledH = b.bodyH;
      } else {
        b.bodyH = kVerticalCompactBodyH;
        b.h = kHeaderH + 2.0f * kPadY + b.bodyH;
        b.scale = 1.0f;
        b.scaledW = bodyW;
        b.scaledH = b.bodyH;
      }
    } else {
      const float dw = std::max(160.0f, sp.designW);
      const float dh = sp.designH > 16.0f ? sp.designH : estimateDesignHeight(dw);
      const float rawSc = std::clamp(bodyW / dw, kMinScale, kMaxScale);
      b.scale = std::floor(rawSc * 200.0f + 0.001f) / 200.0f;
      b.scaledW = std::floor(dw * b.scale + 0.01f);
      b.scaledH = std::ceil(dh * b.scale - 0.01f);
      b.bodyH = std::max(48.0f, b.scaledH);
      b.h = kHeaderH + 2.0f * kPadY + b.bodyH;
    }
    b.visible = (viewH <= 0.0f) ? true : (b.y + b.h > view0 + 1.0f && b.y < view1 - 1.0f);
    y += b.h;
    out.boxes.push_back(b);
  }
  if (hasAddCard) {
    if (!specs.empty()) y += specs.back().isInstrument ? kSignalGap : kGap;
    out.addX = 0.0f;
    out.addY = y;
    y += kVerticalAddCardH;
  } else {
    out.addX = 0.0f;
    out.addY = y;
  }
  out.totalW = cardW;
  out.totalH = y;
  out.cardH = !out.boxes.empty() ? out.boxes[0].h : kMinCardH;
  return out;
}

// Pure horizontal scrollbar geometry & interaction math for Studio's Device chain.
struct ScrollbarGeom {
  bool scrollable = false;   // totalW > viewW + 0.5f
  float maxScroll = 0.0f;
  float clampedScroll = 0.0f;
  float railX0 = 0.0f, railX1 = 0.0f;
  float thumbX0 = 0.0f, thumbX1 = 0.0f;  // inside [railX0, railX1]
};

inline ScrollbarGeom computeScrollbar(float railX0, float railX1, float viewW, float totalW, float scrollX) {
  ScrollbarGeom g;
  g.railX0 = railX0;
  g.railX1 = std::max(railX0 + 1.0f, railX1);
  const float railLen = g.railX1 - g.railX0;
  const float vw = std::max(1.0f, viewW);
  const float tw = std::max(vw, totalW);
  g.maxScroll = std::max(0.0f, tw - vw);
  g.scrollable = g.maxScroll > 0.5f;
  g.clampedScroll = std::clamp(scrollX, 0.0f, g.maxScroll);
  if (!g.scrollable) {
    g.thumbX0 = g.railX0;
    g.thumbX1 = g.railX1;
    return g;
  }
  const float ratio = std::clamp(vw / tw, 0.0f, 1.0f);
  const float thumbLen = std::min(railLen, std::max(kScrollbarMinThumb, std::floor(railLen * ratio)));
  const float travel = std::max(0.0f, railLen - thumbLen);
  const float frac = g.maxScroll > 0.0f ? (g.clampedScroll / g.maxScroll) : 0.0f;
  g.thumbX0 = std::round(g.railX0 + travel * frac);
  g.thumbX1 = g.thumbX0 + thumbLen;
  return g;
}

inline float scrollFromThumbDrag(const ScrollbarGeom& g, float mouseX, float grabOffset) {
  if (!g.scrollable) return 0.0f;
  const float thumbLen = g.thumbX1 - g.thumbX0;
  const float travel = std::max(1.0f, (g.railX1 - g.railX0) - thumbLen);
  const float frac = std::clamp((mouseX - grabOffset - g.railX0) / travel, 0.0f, 1.0f);
  return frac * g.maxScroll;
}

inline float scrollFromRailClick(const ScrollbarGeom& g, float viewW, float clickX) {
  if (!g.scrollable) return 0.0f;
  const float page = std::max(40.0f, viewW * 0.85f);
  if (clickX < g.thumbX0) return std::max(0.0f, g.clampedScroll - page);
  if (clickX > g.thumbX1) return std::min(g.maxScroll, g.clampedScroll + page);
  return g.clampedScroll;
}

// Remaps an effect slot index `slot` after `moveSlot(owner, from, to)` so UI state (collapsed,
// selected) follows the moved device.
inline int remapSlotOnMove(int slot, int from, int to) {
  if (slot == from) return to;
  if (from < to && slot > from && slot <= to) return slot - 1;
  if (from > to && slot >= to && slot < from) return slot + 1;
  return slot;
}

}  // namespace gl::devchain
