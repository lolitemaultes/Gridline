// Gridline — "dynamics" pack, J-19: Overdrive (gl.overdrive): its controls beside the transfer curve the
// engine shapes with (Dusk Grid). Pinch (gl.squeeze): pinch_ui.cpp. Loudness: loudness_ui.cpp.
#include "../flc_kit.h"
#include "../../app/DuskRowsUi.h"
#include "dyn_widgets.h"
#include "hb2_parts.h"

namespace gl::packs::dynamics {

using namespace ui;

// ===================================================================== gl.overdrive
// 600 x 404 design: the title band with the engine switch at its right; a column of the controls (pre amp,
// x100, pre band, colour, post filter, post gain, oversampling for the legacy engine) beside the transfer curve
// the engine shapes with, drawn from its own laws:
//   legacy: overdriveCurve(drive * x, colour) * post gain, drive = 10^(2 * pre amp) (x100 with the boost);
//   reference: (post gain)^2 * the quarter-sine table at pre gain * x, pre gain = 1 + 25 * pre amp^3 (2500 with
//   the boost); a steady low tone meets the pre gain times (1 - pre band), a tone at the colour filter's
//   centre the full pre gain, so both are drawn when they differ.
void editorOverdriveFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 600, kH = 404;
  constexpr const char* kType = "gl.overdrive";
  ImGui::PushID(kType);
  // B2: under the plugin header the engine switch is on its row (overdriveHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  const auto& C = cv.c;
  const ImU32 col = duskr::familyColour(kType);
  const bool ref = val(st, OdModel) >= 0.5f;  // J-26 reference engine
  const bool boost = val(st, OdBoost) >= 0.5f;

  if (!hdr) {
    duskr::titleBand(a, cv, kType, 0, 0, kW, 188);
    static const char* eng[2] = {"Legacy", "Reference"};
    dusk::segSwitch(a, t, cv, OdModel, kW - 12 - 180, 8, 180, 24, eng, 2);
  }

  // ---- controls (x 12..240)
  duskr::section(cv, 12, 44, 228, 348, "DRIVE", col);
  const duskr::Grid g{22, 208, 8, 2};
  dusk::tintKnob(a, t, cv, OdPreAmp, 126, 64, 64, "Pre amp", 200, col);
  dusk::togglePill(a, t, cv, OdBoost, 22, 166, 208, 24, "x100 boost", true, col);
  dusk::tintKnob(a, t, cv, OdPreBand, g.centre(0), 202, 34, "Pre band", g.colW(), col);
  dusk::tintKnob(a, t, cv, OdColor, g.centre(1), 202, 34, "Colour", g.colW(), col);
  dusk::tintKnob(a, t, cv, OdPostFilter, g.centre(0), 272, 34, "Post filter", g.colW(), col);
  dusk::tintKnob(a, t, cv, ref ? OdPostGainK : OdPostGain, g.centre(1), 272, 34, "Post gain", g.colW(), col);
  dusk::caption(cv, 22, 342, 208, "OVERSAMPLING");
  static const char* os[3] = {"Off", "2x", "4x"};
  if (ref) {
    // K-518 (user approved 2026-12-11): the stored setting and why it rests (the field said only "legacy engine only")
    const int cur = std::clamp(static_cast<int>(std::lround(val(st, OdOversample))), 0, 2);
    const std::string note = std::string(os[cur]) + "  \xC2\xB7  " + "legacy engine only";
    duskr::noteField(cv, 22, 358, 208, 24, "", note.c_str());
  } else {
    dusk::segSwitch(a, t, cv, OdOversample, 22, 358, 208, 24, os, 3);
  }

  // ---- transfer curve (x 248..588)
  double gain = 1, outer = 1, post = 1;
  const double color = val(st, OdColor);
  if (ref) {
    const double pa = std::clamp(static_cast<double>(val(st, OdPreAmp)), 0.0, 1.0);
    gain = 1.0 + (boost ? 2500.0 : 25.0) * pa * pa * pa;
    outer = gain * (1.0 - std::clamp(static_cast<double>(val(st, OdPreBand)), 0.0, 1.0));
    const double pg = std::clamp(static_cast<double>(val(st, OdPostGainK)), 0.0, 1.0);
    post = pg * pg;
  } else {
    gain = outer = std::pow(10.0, std::clamp(static_cast<double>(val(st, OdPreAmp)), 0.0, 1.0) * 2.0) * (boost ? 100.0 : 1.0);
    post = std::pow(10.0, val(st, OdPostGain) / 20.0);
  }
  char rd[32];
  std::snprintf(rd, sizeof rd, gain >= 100 ? "gain x%.0f" : "gain x%.1f", gain);
  duskr::section(cv, 248, 44, 340, 348, "TRANSFER  IN TO OUT", col, rd, col);
  {
    auto [w0, w1] = dusk::well(cv, 258, 64, 320, 318);
    const bool two = ref && std::fabs(outer - gain) > 1e-9;
    const float legendH = two ? 22.0f : 0.0f;
    const float pad = 14.0f;
    const float gx0 = w0.x + cv.d(pad), gx1 = w1.x - cv.d(pad), gy0 = w0.y + cv.d(pad), gy1 = w1.y - cv.d(pad + legendH);
    const float cx = (gx0 + gx1) * 0.5f, cy = (gy0 + gy1) * 0.5f, hx = (gx1 - gx0) * 0.5f, hy = (gy1 - gy0) * 0.5f;
    constexpr double kSpan = 1.2;  // the plot shows -1.2 .. 1.2 on both axes; 1 is full scale
    for (int i = -2; i <= 2; ++i) {
      const float fxv = cx + hx * static_cast<float>(i * 0.5 / kSpan), fyv = cy - hy * static_cast<float>(i * 0.5 / kSpan);
      cv.dl->AddLine(ImVec2(fxv, gy0), ImVec2(fxv, gy1), i == 0 ? C.gridLine : C.gridSub, 1.0f);
      cv.dl->AddLine(ImVec2(gx0, fyv), ImVec2(gx1, fyv), i == 0 ? C.gridLine : C.gridSub, 1.0f);
    }
    auto shapeRef = [](double u) {  // the reference engine's quarter-sine table, index trunc(32767 u)
      const double tr = std::clamp(std::trunc(32767.0 * u), -32768.0, 32767.0);
      return tr >= 0 ? std::sin(3.14159265358979 * tr / 65536.0) : -std::sin(3.14159265358979 * (-tr - 1.0) / 65536.0);
    };
    auto out = [&](double x, double g0) {
      if (ref) return std::clamp(post * shapeRef(g0 * x), -0.99995, 0.99995);
      return overdriveCurve(x * g0, color) * post;
    };
    constexpr int N = 240;
    ImVec2 pts[N + 1];
    auto curve = [&](double g0) {
      for (int i = 0; i <= N; ++i) {
        const double x = -kSpan + 2.0 * kSpan * i / N;
        const double y = std::clamp(out(x, g0), -kSpan, kSpan);
        pts[i] = ImVec2(cx + hx * static_cast<float>(x / kSpan), cy - hy * static_cast<float>(y / kSpan));
      }
    };
    cv.dl->PushClipRect(w0, w1, true);
    if (two) {
      curve(outer);
      for (int i = 0; i + 1 <= N; i += 2) cv.dl->AddLine(pts[i], pts[i + 1], theme::withAlpha(col, 0.75f), cv.d(1.4f));
    }
    curve(gain);
    dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.9f), C.dark);
    cv.dl->PopClipRect();
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(gx1 - gl::ui::TextSizeExact("in").x, cy + cv.d(3.0f)), C.textDim, "in");
    cv.dl->AddText(ImVec2(cx + cv.d(4.0f), gy0), C.textDim, "out");
    ImGui::PopFont();
    if (two) {
      ImGui::PushFont(nullptr, cv.font(9.5f));
      const ImVec2 at(w0.x + cv.d(pad), w1.y - cv.d(pad + 12.0f));
      const float nx = dusk::legendItem(cv, at, col, false, "at the colour band", C.textDim);
      dusk::legendItem(cv, ImVec2(nx, at.y), col, true, "low tones", C.textDim);
      ImGui::PopFont();
    }
  }
  hb2::trace(t, kType, cv.p(0, hdr ? 40.0f : 0.0f).y, cv.p(0, kH).y);
  dusk::end(cv);
  ImGui::PopID();
}

namespace {
// B2: the engine switch on the plugin header row.
pui::HeaderParts overdriveHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  if (const PluginInfo* info = t.info(a.doc.song())) p.switchesW = pui::choiceSwitchWidth(*info, OdModel, "Engine");
  p.switches = [](App& a2, const PluginTarget& t2) { pui::choiceSwitch(a2, t2, OdModel, "Engine"); };
  return p;
}
const pui::HeaderPartsReg kOverdriveHeader("gl.overdrive", overdriveHeader);
}  // namespace

}  // namespace gl::packs::dynamics
