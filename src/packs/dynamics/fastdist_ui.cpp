// Gridline — "dynamics" pack: Clip Dist editor (gl.fastdist), 560 x 324 design.
//   title band (wordmark, tagline; the Reference engine switch on the right);
//   both types drawn side by side as transfer curves (input across, output up) through the current pre amp,
//   threshold, mix and post gain, from the engine's own curves; the type in use is bright, click a curve to use it;
//   one knob row: Pre amp, Threshold, Mix, Post (bound to the reference or the legacy parameters by the switch).
// Grid: cards 12 px from the edges and 8 px apart.
#include "app/PluginUI.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../spacefx/k401fx_ui.h"
#include "dynamics.h"
#include "hb2_parts.h"

namespace gl::packs::dynamics {

void editorFastDistK401(App& a, const PluginTarget& t, float width);

namespace {

using namespace k401fx;

constexpr float kW = 560.0f, kH = 324.0f;
constexpr const char* kType = "gl.fastdist";

double gk(double x) { return x == 1.0 ? 1.0 : 0.1 * (std::pow(11.0, x) - 1.0); }  // the reference gain law

// B2: the engine switch on the plugin header row.
pui::HeaderParts fastDistHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  p.switchesW = hb2::total({hb2::togW(i18n::N_("Reference"))});
  p.switches = [](App& a2, const PluginTarget& t2) {
    hb2::Row r;
    hb2::tog(a2, t2, r, FdClassic, i18n::N_("Reference"), i18n::N_("Reference engine: on, or the first engine (click to switch)"));
  };
  return p;
}
const pui::HeaderPartsReg kFastDistHeader(kType, fastDistHeader);

std::string dbOf(double g) {
  if (g <= 1e-6) return "-inf dB";
  char b[24];
  std::snprintf(b, sizeof b, "%+.1f dB", 20.0 * std::log10(g));
  return b;
}

// Output of the engine for a steady input x (-1..1) with type `type` (dist_dsp.cpp FastDistFx).
double transfer(const PluginState& st, bool ref, int type, double x) {
  if (ref) {
    const int drive = static_cast<int>(std::clamp<long>(std::lround(pv(st, FdDrive, 10)), 1, 10));
    const double pre = gk(pv(st, FdPreK, 1)), post = gk(pv(st, FdPostK, 1)), wet = gk(pv(st, FdMixK, 1)) * post, dry = (post - wet) * pre * post;
    const double y = fastDistRef(std::min(1.0, std::fabs(x * pre)), type, drive);
    return (x < 0 ? -y : y) * wet + x * dry;
  }
  const double pre = std::pow(10.0, pv(st, FdPreAmp) / 20.0), thr = std::clamp<double>(pv(st, FdThreshold, 1), 0.01, 1.0);
  const double mix = std::clamp<double>(pv(st, FdMix, 1), 0, 1), post = std::pow(10.0, pv(st, FdPost) / 20.0);
  return (x + (fastDistCurve(x * pre, thr, type) - x) * mix) * post;
}

}  // namespace

void editorFastDistK401(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const bool ref = bv(st, FdClassic, true);
  const int type = std::clamp(iv(st, FdType), 0, 1);
  ImGui::PushID(kType);
  // B2: under the plugin header the engine switch is on its row (fastDistHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  const auto& C = cv.c;
  const ImU32 colA = theme::litRole(theme::role::kPaint), colB = theme::litRole(theme::role::kStamp);

  if (!hdr) {
    titleBand(a, cv, kType, kW, 140);
    dusk::togglePill(a, t, cv, FdClassic, kW - kPad - 132, 9, 132, kRowH, "Reference");
  }

  // ---- the two curves (y 44..234)
  constexpr float gy = 44, gh = 190, gw = (kW - 2 * kPad - kGap) * 0.5f;
  for (int k = 0; k < 2; ++k) {
    const float gx = kPad + (gw + kGap) * static_cast<float>(k);
    const bool on = k == type;
    const ImU32 col = k == 0 ? colA : colB;
    auto [w0, w1] = dusk::well(cv, gx, gy, gw, gh);
    // K-544 (batch 4): the two cards are one choice; the chosen one is the shared segment face (the soft tint of its
    // colour, inset 2 px in its well) and a hovered one lifts, instead of a lit ring round the chosen card
    ImGui::PushID(k);
    ImGui::SetCursorScreenPos(w0);
    const bool typeHit = ImGui::InvisibleButton("##type", ImVec2(w1.x - w0.x, w1.y - w0.y)); pui::nameParamItem(t.pid(FdType), k); if (typeHit && !on) a.doc.setParam(t.pid(FdType), k, false);
    const bool hov = ImGui::IsItemHovered();
    if (hov) a.setHint(on ? "This type is in use (input across, output up)" : "Click to use this type (input across, output up)");
    if (k == 0) pui::devItemHere(t.pid(FdType));
    pui::paramMenuItem(a, t.pid(FdType));
    ImGui::PopID();
    gl::ui::face::segment(cv.dl, ImVec2(w0.x + cv.d(2.0f), w0.y + cv.d(2.0f)), ImVec2(w1.x - cv.d(2.0f), w1.y - cv.d(2.0f)), cv.d(5.0f), on, hov,
                          ImGui::IsItemActive(), false, col, "fastdist::type");
    static const char* kRef[2] = {"TYPE A", "TYPE B"};
    static const char* kOld[2] = {"TYPE A \xC2\xB7 CLIP", "TYPE B \xC2\xB7 FOLD"};
    heading(cv, gx + 10, gy + 8, gw - 20, ref ? kRef[k] : kOld[k], on ? "in use" : "click to use", on ? col : C.textDim);
    const float side = std::min(gw - 40.0f, gh - 40.0f);
    const ImVec2 c = cv.p(gx + gw * 0.5f, gy + 22 + (gh - 22) * 0.5f);
    const float hs = cv.d(side * 0.5f);
    const ImVec2 g0(c.x - hs, c.y - hs), g1(c.x + hs, c.y + hs);
    for (int i = 0; i <= 4; ++i) {
      const float f = static_cast<float>(i) / 4.0f;
      const ImU32 gc = i == 2 ? C.gridLine : C.gridSub;
      cv.dl->AddLine(ImVec2(g0.x + (g1.x - g0.x) * f, g0.y), ImVec2(g0.x + (g1.x - g0.x) * f, g1.y), gc, 1.0f);
      cv.dl->AddLine(ImVec2(g0.x, g0.y + (g1.y - g0.y) * f), ImVec2(g1.x, g0.y + (g1.y - g0.y) * f), gc, 1.0f);
    }
    dusk::dashedLine(cv.dl, ImVec2(g0.x, g1.y), ImVec2(g1.x, g0.y), theme::withAlpha(C.textDim, 0.6f), cv.d(3.0f), cv.d(3.0f), 1.0f);
    std::vector<ImVec2> pts;
    constexpr int kN = 200;
    for (int i = 0; i <= kN; ++i) {
      const double x = -1.0 + 2.0 * i / kN;
      const double y = std::clamp(transfer(st, ref, k, x), -1.0, 1.0);
      pts.push_back(ImVec2(c.x + static_cast<float>(x) * hs, c.y - static_cast<float>(y) * hs));
    }
    if (on) dusk::glowPoly(cv.dl, pts.data(), kN + 1, col, cv.d(1.8f), C.dark);
    else cv.dl->AddPolyline(pts.data(), kN + 1, theme::withAlpha(col, 0.55f), 0, cv.d(1.3f));
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    // K-539: "in" inside the grid's lower right corner (the curve never goes there; under the grid it sat on
    // the card's selection ring)
    cv.dl->AddText(ImVec2(g1.x - ui::TextSizeExact("in").x - cv.d(3.0f), g1.y - ImGui::GetFontSize() - cv.d(2.0f)), C.textDim, "in");
    cv.dl->AddText(ImVec2(g0.x - ui::TextSizeExact("out").x - cv.d(4.0f), g0.y - cv.d(2.0f)), C.textDim, "out");
    ImGui::PopFont();
  }

  // ---- knob row (y 242..312)
  {
    constexpr float by = 242, bh = 70;
    dusk::card(cv, kPad, by, kW - 2 * kPad, bh);
    std::vector<KnobDef> ks;
    if (ref) {
      ks = {{FdPreK, "Pre amp", [](double v) { return dbOf(gk(v)); }},
            {FdDrive, "Threshold", [](double v) { char b[16]; std::snprintf(b, sizeof b, "%ld", std::clamp<long>(std::lround(v), 1, 10)); return std::string(b); }},
            {FdMixK, "Mix", [](double v) { return pct(gk(v)); }},
            {FdPostK, "Post", [](double v) { return dbOf(gk(v)); }}};
    } else {
      ks = {{FdPreAmp, "Pre amp", {}}, {FdThreshold, "Threshold", pct}, {FdMix, "Mix", pct}, {FdPost, "Post", {}}};
    }
    const float x0 = kPad + 8, w = kW - 2 * kPad - 16;
    for (int i = 0; i < 4; ++i)
      knob(a, t, cv, ks[static_cast<size_t>(i)].param, cellX(x0, w, i, 4), by + 8, ks[static_cast<size_t>(i)].label, i < 2 ? colA : colB, 96,
           ks[static_cast<size_t>(i)].fmt);
  }
  hb2::trace(t, kType, cv.p(0, hdr ? 40.0f : 0.0f).y, cv.p(0, kH).y);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::dynamics
