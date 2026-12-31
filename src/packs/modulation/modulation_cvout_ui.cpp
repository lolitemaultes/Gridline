// Gridline - "modulation" pack: Voltage Out editor (gl.cvctl), round 22 option B.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include "../../app/ModRing.h"
#include "../../core/I18n.h"
#include "../../core/PluginParams.h"
#include "../models/b21_ui.h"
#include "../synths/hdr_parts.h"
#include "modulation.h"
#include "modulation_editors.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::modulation {

using dusk::Canvas;
namespace lg = dusk::lg;
namespace b21 = models::b21;

// 860 x 524 design: the title band (wordmark, tagline, "DC-coupled interface only", On); Notes to volts (pitch
// scale, range, clock rate, pulse, glide); a card per output (source, polarity, Offset, Scale, Trim, Fine, and the
// Value the source can follow); Interface (output mode, output pair, full scale, calibration); Now (the pitch,
// gate and velocity voltages from the controller's outputs). All 24 parameters have a control.
namespace {

std::string voltsText(double v) { return b21::fmt("%+.2f V", v); }

// The side's voltage now, from the controller's outputs and the state (the engine's law in render(); pulse sources
// read "pulse").
std::string sideNow(const PluginState& s, int side, double pitch, bool gate, double vel, bool playing) {
  auto p = [&](int k, float d) { return static_cast<size_t>(k) < s.params.size() ? s.params[static_cast<size_t>(k)] : d; };
  const int range = static_cast<int>(p(CvRange, 0) + 0.5f);
  const double vMax = range == 0 ? 5.0 : 10.0, vMin = range == 2 ? 0.0 : -vMax;
  const double ps = p(CvPitchScale, 0) >= 0.5f ? 1.2 : 1.0;
  const int src = static_cast<int>(p(side ? CvRightSrc : CvLeftSrc, 0) + 0.5f);
  double v = 0;
  switch (src) {
    case CvsPitch: v = (pitch - 60.0) / 12.0 * ps; break;
    case CvsGate: v = gate ? vMax : 0.0; break;
    case CvsVelocity: v = gate ? vel * vMax : 0.0; break;
    case CvsValue: v = vMin + std::clamp(static_cast<double>(p(side ? CvRightValue : CvLeftValue, 0.5f)), 0.0, 1.0) * (vMax - vMin); break;
    case CvsRun: v = playing ? vMax : 0.0; break;
    case CvsClock:
    case CvsTrigger:
    case CvsReset: return i18n::tr("pulses");
    default: return i18n::tr("off");
  }
  const double ofs = p(side ? CvRightOfs : CvLeftOfs, 0);
  const bool bip = p(side ? CvRightBipolar : CvLeftBipolar, 0) >= 0.5f;
  const double offV = bip ? ofs * vMax : (ofs * 0.5 + 0.5) * vMax * (ofs != 0 ? 1.0 : 0.0);
  return voltsText(gl::clampSafe(v * p(side ? CvRightScale : CvLeftScale, 1) + offV, vMin, vMax));
}

// B2: On and its status on the plugin header row; drawn alone (a device chain card) they stay in its title band.
const char* cvOutStatus(bool on) { return on ? i18n::tr("DC-coupled interface only") : i18n::tr("Output off"); }
pui::HeaderParts cvOutHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  const float sw = std::max(hdr::textW(cvOutStatus(true)), hdr::textW(cvOutStatus(false)));
  p.switchesW = hdr::width(sw + hdr::kGap + hdr::toggleW("On"));
  p.switches = [sw](App& a2, const PluginTarget& t2) {
    const bool on = pui::paramValue(a2, t2, CvEnable) >= 0.5;
    hdr::text(cvOutStatus(on), sw, on);
    hdr::toggle(a2, t2, CvEnable, "On", "Output enabled");
    hdr::end();
  };
  return p;
}
const pui::HeaderPartsReg kCvOutHeader("gl.cvctl", cvOutHeader);

}  // namespace

void cvOutEditorB(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  constexpr float kW = 860.0f, kH = 524.0f, kM = 14.0f, kG = 10.0f, kIn = 14.0f;
  constexpr const char* kType = "gl.cvctl";
  ImGui::PushID(kType);
  // B2: under the plugin header the title band is left out (On and its status are on the header row).
  const bool hdr = pui::headerDrawn(t);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 fam = k401fx::familyColour(kType);
  const ImU32 leftCol = theme::litRole(theme::role::kPlay), rightCol = theme::litRole(theme::role::kSnap), ifCol = theme::litRole(theme::role::kDraw);
  const bool on = sp->params.size() > CvEnable && sp->params[CvEnable] >= 0.5f;
  if (!hdr) {
    hdr::noteOwnBand(kType);
    k401fx::titleBand(a, cv, kType, kW, 260);
    const float tw = 70;
    lg::toggle(a, t, cv, CvEnable, kW - kM - tw, 8, tw, 24, "On", C.led, false, "enabled");
    lg::textRight(cv, nullptr, 10.5f, kW - kM - tw - 10, 13, on ? C.textDim : C.textFaint, cvOutStatus(on));
  }
  const float W = kW - 2 * kM;
  auto caption = [&](float x, float y, const char* s) { lg::text(cv, app().fontBold, lg::kFCap, x, y, C.textDim, lg::upper(i18n::tr(s)).c_str()); };
  // ---- Notes to volts
  float y = 54;
  {
    lg::card(cv, "notes", kM, y, W, 98, "Notes to volts", fam);
    const float cw = (W - 2 * kIn - 4 * kG) / 5.0f, cy = y + 36, ry = cy + 18;
    float xs[5];
    for (int i = 0; i < 5; ++i) xs[i] = kM + kIn + static_cast<float>(i) * (cw + kG);
    static const char* ps[2] = {"1 V/oct", "1.2 V/oct"};
    static const char* rg[3] = {"\xC2\xB1" "5", "\xC2\xB1" "10", "0-10"};
    caption(xs[0], cy, "Pitch scale");
    lg::seg(a, t, cv, CvPitchScale, xs[0], ry, cw, lg::kCtl, ps, 2, false, fam, false, "pitch scale");
    caption(xs[1], cy, "Range");
    lg::seg(a, t, cv, CvRange, xs[1], ry, cw, lg::kCtl, rg, 3, false, fam, false, "range");
    caption(xs[2], cy, "Clock");
    lg::combo(a, t, cv, CvClockPpq, xs[2], ry, cw, lg::kCtl, "");
    caption(xs[3], cy, "Pulse");
    lg::valueBar(a, t, cv, CvPulse, xs[3], ry, cw, lg::kCtl, "", fam, [](double s) { return b21::fmt("%.1f ms", s * 1000.0); });
    caption(xs[4], cy, "Glide");
    lg::valueBar(a, t, cv, CvGlide, xs[4], ry, cw, lg::kCtl, "", fam, [](double s) { return b21::fmt("%.0f ms", s * 1000.0); });
    y += 98 + kG;
  }
  // ---- Output cards
  const double outPitch = a.builder.controllerOutput(t.owner, t.slot, 0) * 127.0;
  const bool outGate = a.builder.controllerOutput(t.owner, t.slot, 1) > 0.5f;
  const double outVel = a.builder.controllerOutput(t.owner, t.slot, 2);
  const bool playing = a.engine.playing();
  {
    const float hw = (W - kG) / 2.0f, h = 206;
    for (int side = 0; side < 2; ++side) {
      ImGui::PushID(side);
      const float x = kM + static_cast<float>(side) * (hw + kG), ix = x + kIn, iw = hw - 2 * kIn;
      const ImU32 col = side ? rightCol : leftCol;
      const std::string now = sideNow(*sp, side, outPitch, outGate, outVel, playing);
      lg::card(cv, side ? "right" : "left", x, y, hw, h, side ? "Right output" : "Left output", col, now.c_str());
      const float half = (iw - kG) / 2.0f, cy = y + 36, ry = cy + 18;
      caption(ix, cy, "Source");
      lg::combo(a, t, cv, side ? CvRightSrc : CvLeftSrc, ix, ry, half, lg::kCtl, "");
      caption(ix + half + kG, cy, "Polarity");
      static const char* pol[2] = {"Unipolar +", "Bipolar \xC2\xB1"};
      lg::seg(a, t, cv, side ? CvRightBipolar : CvLeftBipolar, ix + half + kG, ry, half, lg::kCtl, pol, 2, false, col, false, "polarity");
      const float cell = iw / 4.0f, kr = ry + lg::kCtl + 12;
      auto cx = [&](int i) { return ix + cell * (static_cast<float>(i) + 0.5f); };
      lg::knob(a, t, cv, side ? CvRightOfs : CvLeftOfs, cx(0), kr, 36, "Offset", cell, col, [](double v) { return b21::fmt("%+.2f", v); });
      lg::knob(a, t, cv, side ? CvRightScale : CvLeftScale, cx(1), kr, 36, "Scale", cell, col, [](double v) { return b21::fmt("%.0f%%", v * 100.0); });
      lg::knob(a, t, cv, side ? CvRightTrim : CvLeftTrim, cx(2), kr, 36, C_("input gain", "Trim"), cell, col, [](double v) { return b21::fmt("%+.1f mV", v); });
      lg::knob(a, t, cv, side ? CvRightFine : CvLeftFine, cx(3), kr, 36, "Fine", cell, col, [](double v) { return b21::fmt("%+.1f%%", v); });
      const bool isValue = static_cast<int>(sp->params[static_cast<size_t>(side ? CvRightSrc : CvLeftSrc)] + 0.5f) == CvsValue;
      lg::valueBar(a, t, cv, side ? CvRightValue : CvLeftValue, ix, y + h - kIn - lg::kCtl, iw, lg::kCtl,
                   isValue ? "Value" : "Value (source: Value)", col, [](double v) { return b21::fmt("%.0f%%", v * 100.0); }, !isValue);
      ImGui::PopID();
    }
    y += h + kG;
  }
  // ---- Interface and Now
  {
    const float mw = 200, iwc = W - mw - kG, h = kH - kM - y, ix = kM + kIn, iw = iwc - 2 * kIn;
    lg::card(cv, "interface", kM, y, iwc, h, "Interface", ifCol, i18n::tr("keep the channel and mixer at unity"));
    const bool direct = sp->params.size() > CvOutMode && sp->params[CvOutMode] >= 0.5f;
    const bool pairsOpen = a.asio.active || a.audioOutputPairs > 0;
    static const char* md[2] = {"Through the mixer", "Direct to outputs"};
    const float sw = 300;
    lg::seg(a, t, cv, CvOutMode, ix, y + 38, sw, lg::kCtl, md, 2, false, ifCol, false, "output mode");
    lg::combo(a, t, cv, CvOutPair, ix + sw + kG, y + 38, iw - sw - kG, lg::kCtl, "Pair");
    if (!direct || !pairsOpen) {
      lg::dimCover(cv, ix + sw + kG, y + 38, iw - sw - kG, lg::kCtl);
      b21::hintOver(a, cv, ix + sw + kG, y + 38, iw - sw - kG, lg::kCtl,
                    direct ? "No extra outputs are open: the voltages go through the mixer here" : "The device output pair used in Direct to outputs mode");
    }
    const float r2 = y + 38 + lg::kCtl + 10, q = (iw - 2 * kG) / 3.0f;
    caption(ix, r2, "Full scale");
    lg::valueBar(a, t, cv, CvFullScale, ix, r2 + 18, q, lg::kCtl, "", ifCol, [](double v) { return b21::fmt("%.2f V", v); });
    lg::toggle(a, t, cv, CvUseCal, ix + q + kG, r2 + 18, q, lg::kCtl, "Use calibration", C.led, false, "use cal");
    if (lg::button(cv, "##cal", ix + 2 * (q + kG), r2 + 18, q, lg::kCtl, "Calibrate...", false,
                   "Open the voltage calibration window (coupling check, round trip, tuner)"))
      openCalibration(a, t.owner, false);
    const float nx = kM + iwc + kG, nix = nx + kIn, niw = mw - 2 * kIn;
    lg::card(cv, "now", nx, y, mw, h, "Now", fam);
    const int range = static_cast<int>(sp->params[CvRange] + 0.5f);
    const double vMax = range == 0 ? 5.0 : 10.0, ps = sp->params[CvPitchScale] >= 0.5f ? 1.2 : 1.0;
    const double pv = (outPitch - 60.0) / 12.0 * ps, gv = outGate ? vMax : 0.0, vv = outGate ? outVel * vMax : 0.0;
    dusk::readout(cv, nix, y + 36, niw, lg::kCtl, i18n::tr("Pitch"), voltsText(pv).c_str(), 0, 0, false, fam);
    dusk::readout(cv, nix, y + 36 + 30, niw, lg::kCtl, i18n::tr("Gate"), voltsText(gv).c_str(), 0, 0, false, C.text);
    dusk::readout(cv, nix, y + 36 + 60, niw, lg::kCtl, i18n::tr("Vel"), voltsText(vv).c_str(), 0, 0, false, C.text);
    b21::hintOver(a, cv, nix, y + 36, niw, 86, "The pitch, gate and velocity voltages of the notes playing now (before offset and scale; drag one onto a control to modulate it)");
    {  // K-476 M1: each readout is its output's drag source
      const int slot = t.isChannel() ? -1 : t.slot;
      const char* const names[3] = {"Pitch", "Gate", "Velocity"};
      for (int k = 0; k < 3; ++k)
        modring::sourceItem(mod::controllerSource(t.owner, slot, k), names[k], cv.p(nix, y + 36 + 30.0f * k), cv.p(nix + niw, y + 36 + 30.0f * k + lg::kCtl));
    }
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
