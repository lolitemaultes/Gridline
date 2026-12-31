// Gridline - K-404: pure geometry and visibility culling for the Studio Device chain.
//
// Each device card snaps to the Device chain panel's full inner height. Built-in plugin editors
// scale crisply to fill the available body height (Fill: up to kFillMax, within the view's width
// share; Natural: never above 100 %, the tallest device sets the row height); editors sit at the
// top of their card body. Collapsed devices become slim vertical strips (kCollapsedW) and
// off-screen devices are culled (visible = false) so neither runs editor drawing, scopes or meters.
// An installed plugin's own interface always embeds at a size it accepts: one taller than the
// panel sits at the top of its card and the card body scrolls (bodyScrolls, contentH).
//
// Pure header (no ImGui / SDL dependency), unit-tested in tests/test_k404_device_chain.cpp.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "ClampSafe.h"

namespace gl::devchain {

// K-405 forward compatibility: Row is shipped in 0.7.9; Braid (Graph view) joins in 0.8.0.
enum class ViewMode : int { Row = 0 };
enum class Orientation : int { Horizontal = 0, Vertical = 1 };

constexpr float kTopBarH = 34.0f;       // the bar above the cards: 22 px buttons with 6 px above and below
constexpr float kCanvasPad = 8.0f;      // from the window's edges to the cards
constexpr float kHeaderH = 30.0f;       // a card's header
constexpr float kCollapsedW = 32.0f;    // a folded card, side by side
constexpr float kHostedCardW = 320.0f;  // the card of an installed plugin that does not show its interface
constexpr float kCompactNaturalH = 296.0f;  // natural compact card height in tall horizontal docks
constexpr float kVerticalCompactBodyH = 196.0f;  // snug compact card body height in vertical stack mode
constexpr float kAddCardW = 132.0f;     // the "Add effect" place at the end of the chain, side by side
constexpr float kVerticalAddCardH = 44.0f;  // the same, stacked
constexpr float kGap = 8.0f;            // between two cards
constexpr float kSignalGap = 8.0f;      // after the instrument
constexpr float kPadX = 8.0f;           // inside a card, left and right of its body
constexpr float kPadY = 8.0f;           // inside a card, above and below its body
constexpr float kMinCardH = 88.0f;      // minimum card height even in a tiny panel
constexpr float kMinExpandedW = 212.0f; // minimum expanded card width so header buttons never collide
constexpr float kMinScale = 0.75f;      // below it a built-in shows its main knobs instead; asked for whole, it scrolls
constexpr float kSpare = 16.0f;         // room beyond that before a card goes back from its main knobs to the whole plugin
constexpr float kNarrowMinScale = 0.35f;  // the stack's own sums allow it; the window shows main knobs below kMinScale
constexpr float kMaxScale = 1.0f;       // Natural size and the vertical stack: built-in editors at most 100 %
constexpr float kFillMax = 1.25f;       // Fill: built-in editors grow up to 125 % so the next devices stay in view
constexpr float kBodyScrollW = 8.0f;    // slim vertical scrollbar inside a card whose interface is taller than the panel
constexpr float kPortraitMaxW = 460.0f; // a narrower window stacks the cards, from kStackMinH on
constexpr float kStackMinH = 240.0f;    // lower than this the cards stay side by side
constexpr float kScrollbarH = 11.0f;    // the scrollbar under the cards
constexpr float kScrollbarW = 11.0f;    // the scrollbar beside the stack
constexpr float kScrollbarMinThumb = 28.0f;  // minimum draggable thumb length (px)
constexpr int kMinNativeW = 64;         // smallest valid embedded native view width (window units)
constexpr int kMinNativeH = 48;         // smallest valid embedded native view height (window units)
constexpr int kNativeFitTolerance = 2;  // rounding tolerance when checking if native view fits panel
constexpr int kMaxNativeW = 2000;       // defensive cap on negotiated native view width

// How built-in editors use the Device chain's room (per layout, the top bar's "Natural size" option).
enum class SizeMode : int {
  Fill = 0,     // every card is the panel's height; editors scale to fill it (up to kFillMax, width share)
  Natural = 1,  // editors at most 100 %; the tallest device sets the row height; shorter ones centred
};

// Narrow windows (docked beside the Mixer, say) stack the cards top to bottom.
inline Orientation chooseOrientation(float viewW, float availH) {
  if (viewW > 0.0f && viewW < kPortraitMaxW && availH >= kStackMinH) return Orientation::Vertical;
  return Orientation::Horizontal;
}

// K-404 part 2: how an installed third-party plugin slot is presented inside Studio's Device chain.
enum class HostedSlotMode : int {
  CompactCard = 0,    // fallback compact card (Wayland, sandboxed, generic, no UI, refused)
  NativeEmbed = 1,    // real native interface embedded inline (VST3 / CLAP / AU / LV2)
  ShownInWindow = 2,  // single-editor guarantee: plugin's floating / standalone window is open
};

enum class EmbedFallbackReason : int {
  None = 0,
  FloatingWindowOpen,  // floating / standalone window is already open (never two editors)
  WaylandUnsupported,  // Wayland cannot host embedded X11/child plugin views
  SandboxedProcess,    // out-of-process sandboxed plugin falls back to compact card
  NoNativeInterface,   // plugin has no UI, is loading/crashed, or user chose Generic editor
  TooTallForPanel,     // kept for saved diagnostics; no longer produced (a tall interface embeds and scrolls)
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
  bool fits = false;     // the interface can embed at width x height (false only for an invalid size)
  bool scrolls = false;  // its height is more than availH: it sits at the top and the card body scrolls
};

// Queries a plugin editor's nearest supported size for `availH` (native window units).
// `constrainFn(int& w, int& h)` wraps VST3 IPlugView::checkSizeConstraint / CLAP gui->adjust_size.
// The panel is the only limit and size alone never refuses an interface: a fixed-size editor
// embeds at its own size (scrolls when taller than availH + kNativeFitTolerance); a resizable
// editor proposes an aspect-preserving size matching `availH` through `constrainFn`, falling back
// to smaller probes if a plugin snaps discrete sizes upward past `availH`, and when no size it
// accepts fits, the smallest one it accepts (which then scrolls).
template <typename ConstrainFn>
inline SizeProposal negotiateNativeSize(int natW, int natH, bool canResize, int availH, int maxW, ConstrainFn&& constrainFn) {
  SizeProposal out;
  const int limW = maxW > kMinNativeW ? std::min(maxW, kMaxNativeW) : kMaxNativeW;
  if (natW < kMinNativeW || natH < kMinNativeH) return out;
  availH = std::max(availH, kMinNativeH);
  if (!canResize) {
    out.width = natW;
    out.height = natH;
    out.fits = true;
    out.scrolls = natH > availH + kNativeFitTolerance;
    return out;
  }
  const double aspect = static_cast<double>(natW) / static_cast<double>(natH);
  int bestW = 0, bestH = 0;  // smallest accepted size seen (when nothing fits)
  auto tryProbe = [&](int targetH) -> bool {
    int pw = gl::clampSafe(static_cast<int>(std::lround(static_cast<double>(targetH) * aspect)), kMinNativeW, limW);
    int ph = std::max(kMinNativeH, targetH);
    constrainFn(pw, ph);
    if (pw < kMinNativeW || ph < kMinNativeH) return false;
    if (ph <= availH + kNativeFitTolerance && pw <= limW) {
      out.width = pw;
      out.height = ph;
      out.fits = true;
      out.scrolls = false;
      return true;
    }
    if (bestH == 0 || ph < bestH || (ph == bestH && pw < bestW)) bestW = pw, bestH = ph;
    return false;
  };
  if (tryProbe(availH)) return out;
  const int smaller = std::max(kMinNativeH, (availH * 3) / 4);
  if (smaller < availH && tryProbe(smaller)) return out;
  if (kMinNativeH < smaller && tryProbe(kMinNativeH)) return out;
  if (bestH > 0) {
    out.width = bestW;
    out.height = bestH;
    out.fits = true;
    out.scrolls = bestH > availH + kNativeFitTolerance;
  } else {
    // The plugin answered no usable size: keep its own size.
    out.width = natW;
    out.height = natH;
    out.fits = true;
    out.scrolls = natH > availH + kNativeFitTolerance;
  }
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
  bool fitsPanel = true;              // negotiated native size is valid (size alone never refuses an interface)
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
  bool knobs = false;          // the main-knobs arrangement: nativeW x nativeH is the card body it takes
  bool page = false;           // K-568: one of the channel's own pages (Misc, Envelope), not an editor: always at 100 %, scrolls when taller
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
  float offX = 0.0f;     // editor's left offset inside the body (centred when the card is wider)
  float offY = 0.0f;     // editor's top offset inside the body (0: top-aligned; Natural row centres)
  float contentH = 0.0f; // full height of the body's content (an embedded interface's own height)
  bool bodyScrolls = false;  // content taller than the body: the body scrolls (slim scrollbar of kBodyScrollW)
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
  SizeMode mode = SizeMode::Fill;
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
    if (sp.hosted) {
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

// Quantise a scale to 0.5 % steps (floor) so fractional heights never shimmer.
inline float quantScale(float sc) { return std::floor(sc * 200.0f + 0.001f) / 200.0f; }

// Card geometry of an installed plugin's slot (native embed or compact card) for a body `bodyH` high.
inline void hostedBox(const DeviceSpec& sp, float bodyH, DeviceBox& b) {
  b.scale = 1.0f;
  if (sp.nativeEmbedded && sp.nativeW > 0.0f && sp.nativeH > 0.0f) {
    const float nw = std::ceil(sp.nativeW);
    const float nh = std::ceil(sp.nativeH);
    b.contentH = nh;
    b.bodyScrolls = nh > bodyH + static_cast<float>(kNativeFitTolerance);
    const float sbW = b.bodyScrolls ? kBodyScrollW + 2.0f : 0.0f;
    b.w = std::max(kMinExpandedW, nw + 2.0f * kPadX + sbW);
    b.bodyW = std::max(40.0f, b.w - 2.0f * kPadX);
    b.scaledW = std::min(b.bodyW - sbW, nw);
    b.scaledH = std::min(bodyH, nh);
  } else {
    b.w = kHostedCardW;
    b.bodyW = std::max(40.0f, b.w - 2.0f * kPadX);
    b.scaledW = b.bodyW;
    b.scaledH = bodyH;
    b.contentH = bodyH;
  }
}

// Computes snapped edge-to-edge card geometry and horizontal viewport culling for the chain row.
// Fill (default): every card is the panel's height and each built-in editor's scale is
// min(body height / its design height, its width share: no wider than the visible view on its
// own, kFillMax), never below the 100 %-or-height fit; editors are top-aligned and the row
// scrolls sideways when the cards are wider than the view (as at 100 %). Natural: the pre-0.8.0 look (at most 100 %, the
// tallest device sets the row height, shorter editors centred). A built-in editor too tall for the
// body even at kMinScale scrolls in it (K-569), as an installed plugin's does.
inline RowLayout computeRow(const std::vector<DeviceSpec>& specs, float panelH, float scrollX, float viewW, bool hasAddCard = true,
                            SizeMode mode = SizeMode::Fill) {
  RowLayout out;
  out.orientation = Orientation::Horizontal;
  out.mode = mode;
  const bool fill = mode == SizeMode::Fill;
  out.cardH = fill ? std::max(kMinCardH, std::floor(panelH)) : naturalRowCardHeight(specs, panelH);
  const float bodyH = std::max(24.0f, out.cardH - kHeaderH - 2.0f * kPadY);
  const float view0 = scrollX;
  const float view1 = scrollX + std::max(0.0f, viewW);
  const float maxBodyW = std::max(kMinExpandedW - 2.0f * kPadX, viewW - 2.0f * kPadX - 10.0f);

  // Per built-in: design size, the scale it would have at most 100 % (height fit, one-card view
  // width) and, in Fill, the height fit up to kFillMax within the view's width.
  const size_t n = specs.size();
  std::vector<float> dws(n, 0.0f), dhs(n, 0.0f), baseSc(n, 1.0f), fillSc(n, 1.0f);
  for (size_t i = 0; i < n; ++i) {
    const DeviceSpec& sp = specs[i];
    if (sp.collapsed || sp.hosted || sp.knobs) continue;
    const float dw = std::max(160.0f, sp.designW);
    const float dh = sp.designH > 16.0f ? sp.designH : estimateDesignHeight(dw);
    dws[i] = dw;
    dhs[i] = dh;
    if (sp.page) continue;  // (100 %)
    float sc = fitScale(bodyH, dh);
    if (viewW > 0.0f && dw * sc > maxBodyW) sc = std::min(sc, quantScale(std::clamp(maxBodyW / dw, kMinScale, kMaxScale)));
    baseSc[i] = sc;
    fillSc[i] = sc;
    if (fill) {
      float up = std::clamp(bodyH / dh, kMinScale, kFillMax);
      if (viewW > 0.0f) up = std::min(up, std::max(kMinScale, maxBodyW / dw));
      fillSc[i] = std::max(sc, up);
    }
  }
  float x = 0.0f;
  out.boxes.reserve(n);
  for (size_t i = 0; i < n; ++i) {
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
    } else if (sp.knobs) {
      b.w = sp.nativeW + 2.0f * kPadX;
      b.bodyW = sp.nativeW;
      b.scaledW = b.bodyW;
      b.scaledH = b.contentH = bodyH;
    } else if (sp.hosted) {
      hostedBox(sp, bodyH, b);
      if (sp.nativeEmbedded && !fill && !b.bodyScrolls) {
        b.offX = std::max(0.0f, std::floor((b.bodyW - b.scaledW) * 0.5f));
        b.offY = std::max(0.0f, std::floor((b.bodyH - b.scaledH) * 0.5f));
      } else if (sp.nativeEmbedded) {
        const float sbW = b.bodyScrolls ? kBodyScrollW + 2.0f : 0.0f;
        b.offX = std::max(0.0f, std::floor((b.bodyW - sbW - b.scaledW) * 0.5f));
      }
    } else {
      b.scale = fillSc[i];
      b.scaledW = std::floor(dws[i] * b.scale + 0.01f);
      b.scaledH = std::ceil(dhs[i] * b.scale - 0.01f);
      b.contentH = b.scaledH;
      b.bodyScrolls = b.scaledH > bodyH + static_cast<float>(kNativeFitTolerance);
      const float sbW = b.bodyScrolls ? kBodyScrollW + 2.0f : 0.0f;
      b.w = std::max(kMinExpandedW, b.scaledW + sbW + 2.0f * kPadX);
      b.bodyW = std::max(40.0f, b.w - 2.0f * kPadX);
      b.offX = std::max(0.0f, std::floor((b.bodyW - sbW - b.scaledW) * 0.5f));
      b.offY = fill || sp.page ? 0.0f : std::max(0.0f, std::floor((b.bodyH - b.scaledH) * 0.5f));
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
// each card fills the column width cleanly with snug content height (zero empty vertical voids),
// editors at the top of their body, and culls off-screen cards along Y. An installed plugin's own
// interface keeps its height (the stack scrolls).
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
    } else if (sp.knobs) {
      b.bodyH = sp.nativeH;
      b.h = kHeaderH + 2.0f * kPadY + b.bodyH;
      b.scaledW = bodyW;
      b.scaledH = b.contentH = b.bodyH;
    } else if (sp.hosted) {
      if (sp.nativeEmbedded && sp.nativeW > 0.0f && sp.nativeH > 0.0f) {
        b.bodyH = std::ceil(sp.nativeH);
        b.h = kHeaderH + 2.0f * kPadY + b.bodyH;
        b.scale = 1.0f;
        b.scaledW = std::min(bodyW, std::ceil(sp.nativeW));
        b.scaledH = b.bodyH;
        b.contentH = b.bodyH;
        b.offX = std::max(0.0f, std::floor((bodyW - b.scaledW) * 0.5f));
      } else {
        b.bodyH = kVerticalCompactBodyH;
        b.h = kHeaderH + 2.0f * kPadY + b.bodyH;
        b.scale = 1.0f;
        b.scaledW = bodyW;
        b.scaledH = b.bodyH;
        b.contentH = b.bodyH;
      }
    } else {
      const float dw = std::max(160.0f, sp.designW);
      const float dh = sp.designH > 16.0f ? sp.designH : estimateDesignHeight(dw);
      const float rawSc = std::clamp(bodyW / dw, kNarrowMinScale, kMaxScale);
      b.scale = std::floor(rawSc * 200.0f + 0.001f) / 200.0f;
      b.scaledW = std::floor(dw * b.scale + 0.01f);
      b.scaledH = std::ceil(dh * b.scale - 0.01f);
      b.bodyH = std::max(48.0f, b.scaledH);
      b.h = kHeaderH + 2.0f * kPadY + b.bodyH;
      b.contentH = b.scaledH;
      b.offX = std::max(0.0f, std::floor((bodyW - b.scaledW) * 0.5f));
      b.offY = 0.0f;  // top-aligned (no centring band under a short editor)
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

// Body scroll of a card whose content is taller than its body: the clamped offset.
inline float clampBodyScroll(float scrollY, float contentH, float bodyH) {
  return gl::clampSafe(scrollY, 0.0f, std::max(0.0f, contentH - bodyH));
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
  g.clampedScroll = gl::clampSafe(scrollX, 0.0f, g.maxScroll);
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
