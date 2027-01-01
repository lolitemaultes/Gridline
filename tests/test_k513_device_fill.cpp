// Gridline - Device chain: cards fill the panel (Fill, the default) or keep their own size
// (Natural size, 100 %), editors top-aligned, and an installed plugin's own interface that is
// taller than the panel still embeds (its card body scrolls) instead of a compact card.
//
// K513_BASE_API_ONLY builds only the checks the earlier layout API can express (used to show
// these checks failing on the code before the change).
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include "Check.h"
#include "core/DeviceChainLayout.h"

using namespace gl;
using namespace gl::devchain;

namespace {

// A Kick-like instrument (tall editor), two short effects, a collapsed effect, an installed
// plugin's compact card and an installed plugin's 320 x 200 interface.
std::vector<DeviceSpec> mixedChain() {
  std::vector<DeviceSpec> s;
  s.push_back(DeviceSpec{560.0f, 420.0f, false, false, true});
  s.push_back(DeviceSpec{600.0f, 250.0f, false, false, false});
  s.push_back(DeviceSpec{600.0f, 250.0f, false, false, false});
  s.push_back(DeviceSpec{600.0f, 300.0f, true, false, false});
  s.push_back(DeviceSpec{600.0f, 360.0f, false, true, false});
  s.push_back(DeviceSpec{600.0f, 360.0f, false, true, false, 320.0f, 200.0f, true});
  return s;
}

bool near(float a, float b, float tol = 0.51f) { return std::fabs(a - b) <= tol; }
std::string str(float v) { return std::to_string(static_cast<int>(std::lround(v))); }

// Fill grows built-in editors up to 125 % (kFillMax; user 2026-12-09: so the next devices stay in
// view in a tall panel, rather than one card as wide as the view).
constexpr float kFillLimit = 1.25f;
// Fill: what the scale of a built-in should be with no width limit.
float heightFill(float bodyH, float designH) { return std::min(kFillLimit, bodyH / designH); }

}  // namespace

int main() {
  const std::vector<DeviceSpec> chain = mixedChain();

  // 1. Fill: every card is the panel's height at three panel heights; each built-in scales to fill
  //    its body (up to kFillMax) when the view is wide enough.
  for (float panelH : {260.0f, 480.0f, 700.0f}) {
    const RowLayout r = computeRow(chain, panelH, 0.0f, 6000.0f, true);
    const std::string at = " (panel " + str(panelH) + ")";
    expect(near(r.cardH, panelH), ("fill: the row is the panel's height" + at + ", got " + str(r.cardH)).c_str());
    const float bodyH = panelH - kHeaderH - 2.0f * kPadY;
    for (size_t i = 0; i < r.boxes.size(); ++i) {
      const DeviceBox& b = r.boxes[i];
      expect(near(b.h, panelH), ("fill: card " + std::to_string(i) + " is the panel's height" + at).c_str());
      if (chain[i].collapsed || chain[i].hosted) continue;
      const float want = std::max(kMinScale, heightFill(bodyH, chain[i].designH));
      expect(std::fabs(b.scale - want) <= 0.006f,
             ("fill: card " + std::to_string(i) + " scale fills its body" + at + ": want " + std::to_string(want) + ", got " +
              std::to_string(b.scale))
                 .c_str());
      // (K-631: never below kMinScale; an editor still taller than its body then scrolls inside it)
      expect(b.bodyScrolls == (b.scaledH > bodyH + 0.5f), ("fill: card " + std::to_string(i) + " editor stays inside its body, or scrolls in it" + at).c_str());
    }
  }
  {
    // The 700 px panel: every built-in stops at 125 %, the tall instrument too (its body fit is 666 / 420).
    const RowLayout r = computeRow(chain, 700.0f, 0.0f, 6000.0f, true);
    for (size_t i : {size_t(0), size_t(1), size_t(2)})
      expect(near(r.boxes[i].scale, kFillLimit, 0.006f), ("fill: card " + std::to_string(i) + " stops at kFillMax (125 %)").c_str());
    expect(r.boxes[1].scaledH < r.boxes[1].bodyH, "fill: a 125 % short effect still fits its body");
    // A Studio-wide view (1288 px): the second device starts inside the view, never pushed out by the first.
    const RowLayout studio = computeRow(chain, 700.0f, 0.0f, 1288.0f, true);
    expect(studio.boxes[1].x < 1288.0f * 0.75f, ("fill: in a 1288 px view the second device starts in view (x " + str(studio.boxes[1].x) + ")").c_str());
  }

  // 2. Width share: a card grows to its height fit but never wider than the visible view on its
  //    own (the row scrolls sideways, as at 100 %); never below its 100 % fit.
  {
    const float viewW = 900.0f;
    const RowLayout r = computeRow(chain, 700.0f, 0.0f, viewW, true);
    for (size_t i : {size_t(0), size_t(1), size_t(2)}) {
      const DeviceBox& b = r.boxes[i];
      expect(b.w <= viewW + 0.5f, ("fill: card " + std::to_string(i) + " is no wider than the view (" + str(b.w) + ")").c_str());
      expect(b.scale >= 1.0f, "fill: the width share never shrinks a card below 100 %");
      expect(b.scale > 1.01f, "fill: a card narrower than the view still grows toward its height fit");
      expect(b.scale <= heightFill(b.bodyH, chain[i].designH) + 0.006f, "fill: never above the height fit");
    }
    expect(near(r.boxes[1].scale, kFillLimit, 0.006f), ("fill: a short effect grows to kFillMax in a 900 px view (" + std::to_string(r.boxes[1].scale) + ")").c_str());
    expect(r.totalW > viewW, "fill: the row scrolls sideways when the grown cards are wider than the view");
    // A view narrower than a card at 100 %: exactly the earlier fit (never grows).
    const RowLayout tight = computeRow(chain, 700.0f, 0.0f, 500.0f, true);
    for (size_t i : {size_t(0), size_t(1), size_t(2)})
      expect(tight.boxes[i].scale <= 1.0f + 0.001f, "fill: a view narrower than the card keeps at most 100 %");
    expect(near(tight.cardH, 700.0f), "fill: a narrow view still gives cards the panel's height");
  }

  // 3. Installed plugin interfaces: size alone never refuses one.
  {
    auto noop = [](int&, int&) {};
    const SizeProposal tall = negotiateNativeSize(360, 700, false, 566, 1200, noop);
    expect(tall.fits && tall.width == 360 && tall.height == 700, "negotiate: a fixed 360x700 interface in a 566 px body embeds at its size");
    const SizeProposal wide = negotiateNativeSize(1400, 220, false, 300, 1000, noop);
    expect(wide.fits && wide.width == 1400, "negotiate: a fixed interface wider than the view embeds (the row scrolls)");
    auto clampConstrain = [](int& w, int& h) {
      w = std::clamp(w, 240, 1200);
      h = std::clamp(h, 160, 800);
    };
    const SizeProposal minTall = negotiateNativeSize(600, 400, true, 120, 1200, clampConstrain);
    expect(minTall.fits && minTall.height == 160, "negotiate: a resizable interface whose minimum is taller than the body takes its minimum");
    const SizeProposal big = negotiateNativeSize(600, 400, true, 760, 2000, clampConstrain);
    expect(big.fits && big.height == 760, "negotiate: no 520 px cap: a resizable interface takes a 760 px body");
    auto discreteUp = [](int& w, int& h) {
      h = h <= 200 ? 200 : h <= 320 ? 320 : 480;
      w = (h * 3) / 2;
    };
    const SizeProposal step = negotiateNativeSize(480, 320, true, 150, 1200, discreteUp);
    expect(step.fits && step.height == 200 && step.width == 300, "negotiate: a stepped interface takes its smallest step");
    // The row: a fixed 700 px interface in a 600 px panel is laid out at its own size, top-aligned.
    std::vector<DeviceSpec> s;
    s.push_back(DeviceSpec{560.0f, 300.0f, false, false, true});
    s.push_back(DeviceSpec{600.0f, 360.0f, false, true, false, 360.0f, 700.0f, true});
    const RowLayout r = computeRow(s, 600.0f, 0.0f, 1400.0f, true);
    expect(near(r.cardH, 600.0f), "a 600 px panel keeps 600 px cards next to a taller interface");
    expect(r.boxes[1].scaledH <= r.boxes[1].bodyH + 0.5f, "the tall interface is shown inside its card body");
    expect(r.boxes[1].w >= 360.0f + 2.0f * kPadX, "the tall interface's card is at least its width");
  }

#ifndef K513_BASE_API_ONLY
  {  // K-569: a built-in too tall for the body even at the smallest scale: its card scrolls
    std::vector<DeviceSpec> s;
    s.push_back(DeviceSpec{880.0f, 576.0f, false, false, true});
    s.push_back(DeviceSpec{600.0f, 200.0f, false, false, false});
    const RowLayout now = computeRow(s, 210.0f, 0.0f, 1188.0f, true);
    expect(now.boxes[0].bodyScrolls && near(now.boxes[0].scale, kMinScale) && now.boxes[0].contentH > now.boxes[0].bodyH, "low panel: the tall built-in's body scrolls");
    expect(near(now.boxes[0].w, now.boxes[0].scaledW + 2.0f * kPadX + kBodyScrollW + 2.0f) && near(now.boxes[0].offY, 0.0f), "its card adds the slim scrollbar, its editor starts at the top");
    expect(!now.boxes[1].bodyScrolls && near(now.boxes[1].w, std::max(kMinExpandedW, now.boxes[1].scaledW + 2.0f * kPadX)), "a built-in that fits does not scroll");
    const RowLayout nat = computeRow(s, 210.0f, 0.0f, 1188.0f, true, SizeMode::Natural);
    expect(nat.boxes[0].bodyScrolls && near(nat.boxes[0].offY, 0.0f), "Natural size: the same");
    const RowLayout tall = computeRow(s, 600.0f, 0.0f, 1188.0f, true);
    expect(!tall.boxes[0].bodyScrolls && !tall.boxes[1].bodyScrolls, "a panel with room: nothing scrolls");
    expect(near(tall.boxes[0].w, tall.boxes[0].scaledW + 2.0f * kPadX), "and the card keeps no room for a scrollbar");
  }
  {  // K-568: one of the channel's own pages on the instrument's card: always at 100 %, scrolling when taller
    std::vector<DeviceSpec> s;
    s.push_back(DeviceSpec{760.0f, 1240.0f, false, false, true});
    s[0].page = true;
    s.push_back(DeviceSpec{600.0f, 200.0f, false, false, false});
    for (SizeMode m : {SizeMode::Fill, SizeMode::Natural})
      for (float panelH : {131.0f, 400.0f, 700.0f}) {
        const RowLayout r = computeRow(s, panelH, 0.0f, 1188.0f, true, m);
        expect(near(r.boxes[0].scale, 1.0f) && r.boxes[0].bodyScrolls && near(r.boxes[0].offY, 0.0f), "a page: 100 % at every panel height, scrolling from its top");
        expect(near(r.boxes[0].w, 760.0f + 2.0f * kPadX + kBodyScrollW + 2.0f), "its card is as wide as the page and the slim scrollbar");
      }
    s[0].designH = 300.0f;
    for (SizeMode m : {SizeMode::Fill, SizeMode::Natural}) {
      const RowLayout r = computeRow(s, 600.0f, 0.0f, 1188.0f, true, m);
      expect(near(r.boxes[0].scale, 1.0f) && !r.boxes[0].bodyScrolls && near(r.boxes[0].offY, 0.0f), "a short page with room: 100 %, at the top, no scrollbar");
    }
  }

  // 4. Natural size (100 %): fixed numbers (cardH, totalW, every
  //    box), at three panel heights and three view widths. (K-631: worked out by hand for the new look:
  //    header 30, 8 px inside a card and between cards, never below 75 %, the end place 132 px.)
  {
    struct Box {
      float x, w, scale, sw, sh;
    };
    struct Want {
      float panelH, viewW, cardH, totalW;
      std::vector<Box> boxes;
    };
    const std::vector<Want> today = {
        {260, 800, 260, 2372, {{0, 446, 0.75f, 420, 315}, {454, 529, 0.855f, 513, 214}, {991, 529, 0.855f, 513, 214}, {1528, 32, 1, 0, 0}, {1568, 320, 1, 304, 214}, {1896, 336, 1, 320, 200}}},
        {260, 4000, 260, 2372, {{0, 446, 0.75f, 420, 315}, {454, 529, 0.855f, 513, 214}, {991, 529, 0.855f, 513, 214}, {1528, 32, 1, 0, 0}, {1568, 320, 1, 304, 214}, {1896, 336, 1, 320, 200}}},
        {480, 1600, 466, 2676, {{0, 576, 1, 560, 420}, {584, 616, 1, 600, 250}, {1208, 616, 1, 600, 250}, {1832, 32, 1, 0, 0}, {1872, 320, 1, 304, 420}, {2200, 336, 1, 320, 200}}},
        {700, 800, 466, 2676, {{0, 576, 1, 560, 420}, {584, 616, 1, 600, 250}, {1208, 616, 1, 600, 250}, {1832, 32, 1, 0, 0}, {1872, 320, 1, 304, 420}, {2200, 336, 1, 320, 200}}},
        {700, 4000, 466, 2676, {{0, 576, 1, 560, 420}, {584, 616, 1, 600, 250}, {1208, 616, 1, 600, 250}, {1832, 32, 1, 0, 0}, {1872, 320, 1, 304, 420}, {2200, 336, 1, 320, 200}}},
    };
    for (const Want& w : today) {
      const RowLayout r = computeRow(chain, w.panelH, 0.0f, w.viewW, true, SizeMode::Natural);
      const std::string at = " (panel " + str(w.panelH) + ", view " + str(w.viewW) + ")";
      expect(near(r.cardH, w.cardH, 0.01f) && near(r.totalW, w.totalW, 0.01f), ("natural: row height and width" + at).c_str());
      bool same = r.boxes.size() == w.boxes.size();
      for (size_t i = 0; same && i < w.boxes.size(); ++i) {
        const DeviceBox& b = r.boxes[i];
        same = near(b.x, w.boxes[i].x, 0.01f) && near(b.w, w.boxes[i].w, 0.01f) && std::fabs(b.scale - w.boxes[i].scale) < 0.001f &&
               near(b.scaledW, w.boxes[i].sw, 0.01f) && near(b.scaledH, w.boxes[i].sh, 0.01f);
      }
      expect(same, ("natural: every card at its place and size" + at).c_str());
      expect(r.mode == SizeMode::Natural, "natural: the layout reports its mode");
    }
    // Natural centres a shorter editor in the taller row (today's look); Fill puts it at the top.
    const RowLayout nat = computeRow(chain, 700.0f, 0.0f, 4000.0f, true, SizeMode::Natural);
    expect(nat.boxes[1].offY > 80.0f, ("natural: a short effect is centred in the row (offY " + str(nat.boxes[1].offY) + ")").c_str());
    expect(near(nat.boxes[0].offY, 0.0f), "natural: the tallest editor sets the row (no band)");
  }

  // 5. Top alignment in Fill: no centring band above any editor, at any panel height or width.
  for (float panelH : {260.0f, 480.0f, 700.0f})
    for (float viewW : {500.0f, 900.0f, 6000.0f}) {
      const RowLayout r = computeRow(chain, panelH, 0.0f, viewW, true);
      for (size_t i = 0; i < r.boxes.size(); ++i)
        if (!chain[i].collapsed)
          expect(near(r.boxes[i].offY, 0.0f), ("fill: card " + std::to_string(i) + " editor is top-aligned (panel " + str(panelH) + ")").c_str());
      expect(r.mode == SizeMode::Fill, "fill is the default mode");
    }

  // 6. A fixed interface taller than the panel: body scrolls, content is its height, a slim
  //    scrollbar is added to the card width; one that fits does not scroll.
  {
    std::vector<DeviceSpec> s;
    s.push_back(DeviceSpec{600.0f, 360.0f, false, true, false, 360.0f, 700.0f, true});
    s.push_back(DeviceSpec{600.0f, 360.0f, false, true, false, 320.0f, 200.0f, true});
    for (SizeMode m : {SizeMode::Fill, SizeMode::Natural}) {
      const RowLayout r = computeRow(s, 600.0f, 0.0f, 1400.0f, true, m);
      const char* tag = m == SizeMode::Fill ? " (fill)" : " (natural)";
      expect(r.boxes[0].bodyScrolls, (std::string("a 700 px interface in a 600 px panel scrolls its body") + tag).c_str());
      expect(near(r.boxes[0].contentH, 700.0f), (std::string("its content is the interface's 700 px") + tag).c_str());
      expect(near(r.boxes[0].w, 360.0f + 2.0f * kPadX + kBodyScrollW + 2.0f), (std::string("its card adds the slim scrollbar") + tag).c_str());
      expect(near(r.boxes[0].offY, 0.0f), (std::string("a scrolling interface sits at the top") + tag).c_str());
      expect(!r.boxes[1].bodyScrolls && near(r.boxes[1].w, 320.0f + 2.0f * kPadX), (std::string("a 200 px interface does not scroll") + tag).c_str());
    }
    const RowLayout f = computeRow(s, 600.0f, 0.0f, 1400.0f, true);
    expect(near(f.boxes[1].offY, 0.0f), "fill: a short interface sits at the top of its card");
    const RowLayout n = computeRow(s, 600.0f, 0.0f, 1400.0f, true, SizeMode::Natural);
    expect(n.boxes[1].offY > 100.0f, "natural: a short interface is centred as before");
    expect(near(clampBodyScroll(500.0f, 700.0f, 566.0f), 134.0f) && near(clampBodyScroll(-20.0f, 700.0f, 566.0f), 0.0f),
           "body scroll clamps to [0, content - body]");
    expect(near(clampBodyScroll(30.0f, 200.0f, 566.0f), 0.0f), "a body that fits never scrolls");
    auto noop = [](int&, int&) {};
    const SizeProposal tall = negotiateNativeSize(360, 700, false, 566, 1200, noop);
    expect(tall.scrolls, "negotiate: the 700 px interface is marked as scrolling");
    const SizeProposal fits = negotiateNativeSize(360, 220, false, 300, 1200, noop);
    expect(fits.fits && !fits.scrolls, "negotiate: one that fits does not scroll");
  }

  // 7. Vertical stack: unchanged scale; top-aligned; an interface keeps its full height (no 520 cap).
  {
    std::vector<DeviceSpec> s;
    s.push_back(DeviceSpec{200.0f, 80.0f, false, false, true});
    s.push_back(DeviceSpec{600.0f, 360.0f, false, true, false, 300.0f, 700.0f, true});
    const RowLayout v = computeVerticalStack(s, 335.0f, 0.0f, 800.0f, true);
    expect(near(v.boxes[0].offY, 0.0f), "vertical: a short editor is top-aligned");
    expect(near(v.boxes[0].scale, 1.0f, 0.006f), "vertical: built-ins still at most 100 %");
    expect(near(v.boxes[1].bodyH, 700.0f), ("vertical: a 700 px interface keeps its height (" + str(v.boxes[1].bodyH) + ")").c_str());
  }
#endif

  return finish();
}
