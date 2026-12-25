// Gridline — "modulation" pack: Velocity Scale editor (gl.velscale), round 22 option B "Curve first", 600 x 464.
//   Curve: what comes out (up) for what goes in (across) across the width, the humanize band around it, the
//          centre line and six example notes drawn in and out; the target in the card's header. The curve is
//          a pad: drag sideways for Tension, up and down for Offset, the wheel steps Multiply.
//   Shape: Centre, Multiply, Offset, Tension, Humanize, Min, Max in one row of knobs, the humanize mode beside
//          a line saying what the curve does, Reset in the header.
// The engine is not shown: a project made with the reference engine (an import) shows its six targets and
// has no Min / Max, which that engine does not have; the legacy engine shows Velocity and Fine pitch. The
// curves are the engines' own (LevelScaler: c + (tension(x) - c) m + o, clamped to min..max; vsRefCurve).
#include <algorithm>
#include <cmath>
#include "modulation_dsp.h"
#include "modulation_ui.h"
#include "notefx_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::modulation {

namespace {

constexpr float kH = 464.0f;
constexpr const char* kType = "gl.velscale";

}  // namespace

void velEditorB(EditTarget& e) {
  if (!e.st) return;
  App& a = *e.a;
  const PluginTarget t = nfx::target(e);
  const bool ref = e.ip(VsModel) == 1;
  ImVec2 padA, padB;  // the curve pad (the Tension parameter's anchor for the dev pointer, over its knob's)
  const int tg = std::clamp(e.ip(VsEdit), 0, kVsTargets - 1);
  const int pC = ref ? vsRef(tg, VfCenter) : VsCenter, pM = ref ? vsRef(tg, VfMultiply) : VsMultiply, pO = ref ? vsRef(tg, VfOffset) : VsOffset,
            pT = ref ? vsRef(tg, VfTension) : VsTension, pH = ref ? vsRef(tg, VfHumanize) : VsHumanize, pHm = ref ? vsRef(tg, VfMode) : VsHumanMode;
  const double centre = e.p(pC), mul = e.p(pM, 1), ofs = e.p(pO), ten = e.p(pT), hum = e.p(pH);
  const int hm = std::clamp(e.ip(pHm, 1), 0, 2);
  double lo = ref ? 0.0 : e.p(VsMin), hi = ref ? 1.0 : e.p(VsMax, 1);
  if (lo > hi) std::swap(lo, hi);
  auto curve = [&](double x) {
    const double y = ref ? vsRefCurve(x, centre, mul, ofs, ten) : centre + (tensionCurve(x, ten) - centre) * mul + ofs;
    return gl::clampSafe(y, lo, hi);
  };
  ImGui::PushID(kType);
  dusk::Canvas cv = nfx::begin(e, kH);
  const ImU32 hot = cv.c.hot;
  nfx::titleBand(a, cv, kType, "reshapes how hard each note plays");
  const float x0 = nfx::kM, W = nfx::kIW, in = nfx::kPadIn;
  float y = nfx::kTop;

  // ---- Curve
  {
    nfx::card(cv, "curve", x0, y, W, 214, "Curve");
    if (ref) {
      static const char* const kRefT[kVsTargets] = {"Velocity", "Release", "Pitch", "Pan", "Mod X", "Mod Y"};
      lg::seg(a, t, cv, VsEdit, x0 + W - in - 390, y + 6, 390, 22, kRefT, kVsTargets, false, hot, false, "target", lg::kFValue);
    } else {
      static const char* const kTgt[2] = {"Velocity", "Fine pitch"};
      lg::seg(a, t, cv, VsTarget, x0 + W - in - 210, y + 6, 210, 22, kTgt, 2, false, hot, false, "target", lg::kFValue);
    }
    const float gx = x0 + in, gy = y + 34, gw = W - 2 * in, gh = 214 - 46;
    const std::pair<ImVec2, ImVec2> wr_ = dusk::well(cv, gx, gy, gw, gh);
  const ImVec2 w0 = wr_.first, w1 = wr_.second;
    const float pad = cv.d(10.0f);
    const float X0 = w0.x + pad, Y0 = w0.y + pad, X1 = w1.x - pad, Y1 = w1.y - cv.d(20.0f);
    for (int g = 1; g < 4; ++g) {
      const float xx = X0 + (X1 - X0) * g / 4.0f, yy = Y0 + (Y1 - Y0) * g / 4.0f;
      cv.dl->AddLine(ImVec2(xx, Y0), ImVec2(xx, Y1), cv.c.gridSub, 1.0f);
      cv.dl->AddLine(ImVec2(X0, yy), ImVec2(X1, yy), cv.c.gridSub, 1.0f);
    }
    for (int k = 0; k < 24; k += 2) {  // the unity diagonal, dashed
      const float u0 = k / 24.0f, u1 = (k + 1) / 24.0f;
      cv.dl->AddLine(ImVec2(X0 + (X1 - X0) * u0, Y1 - (Y1 - Y0) * u0), ImVec2(X0 + (X1 - X0) * u1, Y1 - (Y1 - Y0) * u1), theme::withAlpha(cv.c.text, 0.22f), 1.0f);
    }
    auto PX = [&](double v) { return X0 + (X1 - X0) * static_cast<float>(v); };
    auto PY = [&](double v) { return Y1 - (Y1 - Y0) * static_cast<float>(std::clamp(v, 0.0, 1.0)); };
    constexpr int kN = 61;
    ImVec2 mid[kN], top[kN], bot[kN];
    for (int i = 0; i < kN; ++i) {
      const double x = i / static_cast<double>(kN - 1), yv = curve(x);
      double y0 = hm == 2 ? yv : yv - hum, y1 = hm == 0 ? yv : yv + hum;
      if (ref) y0 = hm == 2 ? yv : yv - hum * yv, y1 = hm == 0 ? yv : yv + hum * (1 - yv);
      mid[i] = ImVec2(PX(x), PY(yv));
      top[i] = ImVec2(PX(x), PY(gl::clampSafe(y1, lo, hi)));
      bot[i] = ImVec2(PX(x), PY(gl::clampSafe(y0, lo, hi)));
    }
    if (hum > 0)
      for (int i = 0; i + 1 < kN; ++i) cv.dl->AddQuadFilled(top[i], top[i + 1], bot[i + 1], bot[i], theme::withAlpha(hot, 0.12f));
    cv.dl->AddLine(ImVec2(X0, PY(centre)), ImVec2(X1, PY(centre)), theme::withAlpha(cv.c.text, 0.3f), 1.0f);
    cv.dl->AddPolyline(mid, kN, hot, 0, cv.d(2.0f));
    static const double kIn[6] = {0.18, 0.35, 0.52, 0.66, 0.81, 0.97};  // example notes
    for (double v : kIn) {
      const ImVec2 b(PX(v), Y1 - 1.0f), c(PX(v), PY(curve(v)));
      cv.dl->AddLine(b, c, theme::withAlpha(cv.c.textDim, 0.35f), 1.0f);
      cv.dl->AddCircleFilled(b, cv.d(3.0f), cv.c.textDim, 12);
      cv.dl->AddCircleFilled(c, cv.d(3.4f), hot, 12);
      cv.dl->AddCircle(c, cv.d(3.4f), cv.c.wellBg, 12, 1.0f);
    }
    lg::text(cv, app().fontMono, 9.5f, gx + 10, gy + gh - 16, cv.c.textFaint, i18n::tr("in 0"));
    lg::textRight(cv, app().fontMono, 9.5f, gx + gw - 10, gy + gh - 16, cv.c.textFaint, i18n::tr("in 100%"));
    lg::geo("graph", "curve", gx, gy, gw, gh);
    auto readout = [&]() {
      const ImGuiIO& io = ImGui::GetIO();
      const double x = std::clamp((io.MousePos.x - X0) / std::max(1.0f, X1 - X0), 0.0f, 1.0f);
      return nfx::fmt(i18n::tr("in %.0f%%"), x * 100.0) + nfx::fmt(i18n::tr(" \xE2\x86\x92 out %.0f%%"), curve(x) * 100.0) + nfx::fmt("  \xC2\xB7  Tension %.2f", e.p(pT)) +
             nfx::fmt("  \xC2\xB7  Offset %+.2f", e.p(pO)) + nfx::fmt("  \xC2\xB7  Multiply %.2fx", e.p(pM, 1));
    };
    dusk::graphPad(a, t, "##curve", w0, w1, pT, pO, pM, false, readout, "vel.curve", true);
    padA = w0, padB = w1;
  }

  // ---- Shape
  y += 214 + nfx::kG;
  {
    nfx::card(cv, "shape", x0, y, W, 172, "Shape");
    const bool resetHit = lg::button(cv, "##reset", x0 + W - in - 100, y + 6, 100, 22, i18n::tr("Reset"), false, "Put the curve back to straight (the target stays)", hot);
    nfx::a11yName(a11y::Role::Button, i18n::tr("Reset curve"));  // K-475 A8c
    if (resetHit) {
      PluginState st = defaultPluginState(e.st->type);
      st.params[VsTarget] = e.p(VsTarget);
      st.params[VsModel] = e.p(VsModel);
      st.params[VsEdit] = e.p(VsEdit);
      st.data = e.st->data;
      e.set(st, "reset velocity scale", 0);
    }
    const float cw = (W - 2 * in) / 7.0f;
    auto pct = [](double v) { return nfx::fmt("%.0f%%", v * 100.0); };
    const int kp[7] = {pC, pM, pO, pT, pH, VsMin, VsMax};
    const char* kl[7] = {"Centre", "Multiply", "Offset", "Tension", "Humanize", "Min", "Max"};
    const std::function<std::string(double)> kf[7] = {pct,
                                                       [](double v) { return nfx::fmt("%.2fx", v); },
                                                       [](double v) { return nfx::fmt("%+.2f", v); },
                                                       [](double v) { return nfx::fmt("%.2f", v); },
                                                       pct,
                                                       pct,
                                                       pct};
    for (int i = 0; i < (ref ? 5 : 7); ++i) lg::knob(a, t, cv, kp[i], x0 + in + cw * (i + 0.5f), y + 36, 40, kl[i], cw - 2, hot, kf[i]);
    nfx::caption(cv, x0 + in + cw * 4 + 4, y + 122, "Humanize");
    static const char* const kHm[3] = {"Subtract", "Spread", "Add"};
    lg::seg(a, t, cv, pHm, x0 + in + cw * 4 + 4, y + 138, cw * 3 - 4, 24, kHm, 3, false, hot, false, "humanize", lg::kFValue);
    std::string what;
    if (std::fabs(mul - 1.0) < 1e-3 && std::fabs(ofs) < 1e-3 && std::fabs(ten) < 1e-3) what = i18n::tr("Straight: notes come out as they go in");
    else if (std::fabs(mul) < 1e-3) what = nfx::fmt(i18n::tr("Multiply 0: every note plays at %.0f%%"), gl::clampSafe(centre + ofs, lo, hi) * 100.0);
    else if (mul < 0) what = nfx::fmt(i18n::tr("Multiply %.2fx: soft and hard swap places"), mul);
    else if (mul < 1) what = nfx::fmt(i18n::tr("Multiply %.2fx: "), mul) + nfx::fmt(i18n::tr("notes pull toward %.0f%%"), centre * 100.0);
    else if (mul > 1) what = nfx::fmt(i18n::tr("Multiply %.2fx: "), mul) + nfx::fmt(i18n::tr("notes push away from %.0f%%"), centre * 100.0);
    else what = nfx::fmt(i18n::tr("Tension %.2f, offset "), ten) + nfx::fmt("%+.2f", ofs);
    cv.dl->PushClipRect(cv.p(x0 + in - 2, y + 138), cv.p(x0 + in + cw * 4 - 4, y + 162), true);
    nfx::rowText(cv, ImGui::GetFont(), 10.5f, x0 + in, y + 138, 24, cv.c.textDim, what.c_str());
    cv.dl->PopClipRect();
  }
  pui::devItemHere(t.pid(pT), padA, padB);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
