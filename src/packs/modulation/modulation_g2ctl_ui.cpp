// Gridline: "modulation" pack: the controller editors of round 22 (G2, option B), on the family pieces of g2_ui.h:
//   Peak Follower (gl.peakctl, 642 x 472): the engine switch in the title band; Outputs (the three outputs live);
//     Link targets (the readouts, Smooth, Mute audio); Peak (the level -> output law over its knobs) and LFO (one
//     cycle of the LFO over its shape and knobs), both drawn from the engine's own laws for the state's engine.
//   X-Y Pad (gl.xyctl, 560 x 572): Pad; X axis and Y axis cards (each mapping drawn with the live point); Motion
//     (Smooth with the real glide, Invert Y); Outputs.
//   X-Y-Z Pad (gl.xyzctl, 620 x 594): the same build with the Z strip and three axis cards.
//   Formula Mod (gl.formulactl, 620 x 530): the code field coloured like its knobs; Knobs; Variables (live);
//     Preview (the output so far, then the formula over the next half bar at the current knobs); Outputs.
//   Control Deck (gl.surface, 680 x rows): one card per row of eight; click a control to select it; the inspector
//     sets its type and name, adds or removes rows of eight (16 to 64) and holds Smooth (no separate edit mode).
// Drawing only: the parameters, their ids, ranges and defaults are unchanged.
#include "../../app/A11yTree.h"  // K-475 A8g
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include "../../core/Expr.h"
#include "../../core/I18n.h"
#include "../../core/Meter.h"
#include "g2_ui.h"
#include "modulation.h"
#include "modulation_dsp.h"
#include "modulation_editors.h"
#include "../synths/hdr_parts.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::modulation {

using namespace g2ui;
namespace lg = dusk::lg;
namespace b21 = gl::packs::models::b21;

namespace {

const char* const kShapeNames[5] = {"Sine", "Triangle", "Square", "Saw", "Random"};

// One cycle of an LFO shape as drawn on the shape tile (0..1 up), the state's engine.
double shapeWave(bool ref, int shape, double u) {
  if (!ref) return lfoWave(shape, u, 3);
  switch (shape) {
    case 0: return 0.5 + 0.5 * std::sin(6.283185307179586 * u);
    case 1: return u < 0.25 ? 0.5 + 2 * u : u < 0.75 ? 1.0 - 2 * (u - 0.25) : 2 * (u - 0.75);
    case 2: return u < 0.5 ? 1.0 : 0.0;
    case 3: return u;
    default: {
      static const double steps[6] = {0.62, 0.18, 0.84, 0.40, 0.70, 0.28};
      return steps[std::clamp(static_cast<int>(u * 6), 0, 5)];
    }
  }
}

// A tick count as note lengths at `ppq`.
std::string ticksText(int ticks, int ppq) {
  if (ticks <= 0) return "-";
  const int bar = ppq * 4;
  if (ticks % bar == 0) return fmt(i18n::pluralForm(static_cast<long>(ticks / bar), "%.0f bar", "%.0f bars"), ticks / static_cast<double>(bar));
  if (ticks % ppq == 0) return fmt(i18n::pluralForm(static_cast<long>(ticks / ppq), "%.0f beat", "%.0f beats"), ticks / static_cast<double>(ppq));
  return fmt("%.2f beats", ticks / static_cast<double>(ppq));
}

// The engine's decay: the time the reference peak takes to fall from full scale to nothing.
std::string fallText(double d, double bpm) {
  const double perTickQ = (std::pow(10001.0, d / 128.0) - 1.0) * 0.0192;  // full scale per quarter note
  const double ms = 60000.0 / (std::max(1.0, bpm) * std::max(1e-9, perTickQ));
  return b21::secText(ms / 1000.0);
}

// B2: the Peak Follower's engine switch on the plugin header row; drawn alone (a device chain card) it stays in
// its title band.
const char* const kPeakEng[2] = {"Legacy", "Reference"};
const char* const kPeakEngHints[2] = {"the first follower: an attack and decay envelope, a free or synced LFO",
                                      "the reference controller: block peak with a linear fall per song tick, a tempo-locked LFO"};
pui::HeaderParts peakHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  p.switchesW = hdr::width(hdr::segW("Engine", kPeakEng, 2));
  p.switches = [](App& a2, const PluginTarget& t2) {
    static const std::string hint = std::string("Engine: Legacy, ") + kPeakEngHints[0] + "; Reference, " + kPeakEngHints[1] +
                                    " (takes effect from the next note)";
    hdr::seg(a2, t2, PkModel, "Engine", kPeakEng, 2, hint.c_str());
    hdr::end();
  };
  return p;
}
const pui::HeaderPartsReg kPeakHeader("gl.peakctl", peakHeader);

}  // namespace

// ------------------------------------------------------------------ Peak Follower
void peakEditorB(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const EditTarget e = targetFor(a, t, width);
  for (int k = 0; k < 3; ++k) w::pushHistory(e.key, k, e.output(k));
  const Song& song = a.doc.song();
  const bool ref = k401fx::pv(st, PkModel) >= 0.5f;
  constexpr float kW = 642, kH = 472;
  ImGui::PushID("g2peak");
  // B2: under the plugin header the title band is left out (the engine switch is on the header row).
  const bool hdr = pui::headerDrawn(t);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  lg::traceCanvas(cv);
  const ImU32 cSum = colSum(), cPk = colHot(), cLf = colPaint();
  if (!hdr) {
    hdr::noteOwnBand("gl.peakctl");
    k401fx::titleBand(a, cv, "gl.peakctl", kW, 190);
    b21::engineSwitch(a, t, cv, PkModel, kW - kM - 176, 7, 176, kPeakEng, kPeakEngHints);
  }
  const float cw = kW - 2 * kM;
  // Outputs: the three outputs live.
  {
    const float y = kTop, h = 152;
    card(cv, "outputs-monitor", kM, y, cw, h, "Outputs", "live, newest at the right", colOut());
    ImGui::PushFont(nullptr, cv.font(lg::kFLabel));
    float lx = cv.p(kM + 108, 0).x;
    const float ly = cv.p(0, y + 7).y;
    lx = dusk::legendItem(cv, ImVec2(lx, ly), cSum, false, i18n::tr("Peak + LFO"), cv.c.textDim);
    lx = dusk::legendItem(cv, ImVec2(lx, ly), cPk, false, i18n::tr("Peak"), cv.c.textDim);
    dusk::legendItem(cv, ImVec2(lx, ly), cLf, false, i18n::tr("LFO"), cv.c.textDim);
    ImGui::PopFont();
    monitor(cv, kM + kIn, y + 28, cw - 2 * kIn, 112, e.key, {{2, cLf, 1.4f}, {1, cPk, 1.6f}, {0, cSum, 1.4f}});
    b21::hintOver(a, cv, kM + kIn, y + 28, cw - 2 * kIn, 112,
                  fmt("Peak + LFO %.0f%%", e.output(0) * 100.0) + fmt("  \xC2\xB7  Peak %.0f%%", e.output(1) * 100.0) +
                      fmt("  \xC2\xB7  LFO %.0f%%", e.output(2) * 100.0) + "   (the outputs while the song plays)");
  }
  // Link targets: the readouts, Smooth and Mute audio.
  {
    const float y = kTop + 162;
    // K-544 (batch 5): the two switches as wide as their names beside the whole Off | On pair, 8 px apart; the readouts
    // take the rest ("S…" and "Muteau…" were cut in the 200 px the strip kept for them)
    float sw[2];
    {
      // the names as drawn when on (bold), or the pair gives way and Off and On stand too close (K-545)
      const char* const nm[2] = {C_("smoothing", "Smooth"), i18n::N_("Mute audio")};
      for (int i = 0; i < 2; ++i) sw[i] = std::ceil(dusk::onOffNameW(cv, nm[i], lg::kFBody) + dusk::onOffPairW(cv, lg::kFBody));
    }
    const float ex = outputsStrip(a, cv, kM, y, cw, {{"Peak + LFO", e.output(0), cSum}, {"Peak", e.output(1), cPk}, {"LFO", e.output(2), cLf}},
                                  sw[0] + 8 + sw[1], "Link targets", "right-click a knob \xE2\x80\xBA Modulate", e.owner, e.slot);
    lg::toggle(a, t, cv, PkRamp, ex, y + 28, sw[0], kCtl, C_("smoothing", "Smooth"), 0, false, "smooth");
    lg::toggle(a, t, cv, PkMute, ex + sw[0] + 8, y + 28, sw[1], kCtl, "Mute audio", 0, false, "mute");
  }
  // Peak and LFO cards: reference 4 + 6 cells of 56 px; legacy 5 + 6 cells on the same width.
  const float y2 = kTop + 236, ch = 176;
  const int nPk = ref ? 4 : 5, nLf = 6;
  const float pitch = ref ? kP : (cw - kG - 4 * kIn) / static_cast<float>(nPk + nLf);
  const float wp = nPk * pitch + 2 * kIn, wl = cw - kG - wp, xl = kM + wp + kG;
  const double bpm = song.tempo;
  {
    card(cv, "peak", kM, y2, wp, ch, "Peak", "level \xE2\x86\x92 output", cPk, cPk);
    const auto pw = dusk::well(cv, kM + kIn, y2 + 28, wp - 2 * kIn, 56);
    const ImVec2 q0(pw.first.x + cv.d(3), pw.first.y + cv.d(3)), q1(pw.second.x - cv.d(3), pw.second.y - cv.d(3));
    wellGrid(cv, pw.first, pw.second, 4, 2);
    curveIn(cv, q0, q1, [&](double u) { return peakLevelLaw(st, u); }, cPk, 48);
    {  // the Peak output now, on the curve's scale
      const float yo = q1.y - std::clamp(e.output(1), 0.0f, 1.0f) * (q1.y - q0.y);
      dusk::dashedLine(cv.dl, ImVec2(q0.x, yo), ImVec2(q1.x, yo), theme::withAlpha(cv.c.textHi, 0.45f), cv.d(3), cv.d(3), 1.0f);
    }
    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(pw.first, pw.second)) {
      const double u = std::clamp((ImGui::GetIO().MousePos.x - q0.x) / std::max(1.0f, q1.x - q0.x), 0.0f, 1.0f);
      const std::string r = fmt("input %.0f%%", u * 100.0) + fmt("  \xE2\x86\x92  Peak %.0f%%", peakLevelLaw(st, u) * 100.0);
      dusk::graphReadout(r, pw.first, pw.second);
      a.setHint(keycaps::fill(i18n::N_("%s   (the engine's level law at these knobs; dashed: the Peak output now)"), {r}));
    }
    const float ky = y2 + 94;
    auto cx = [&](int i) { return kM + kIn + pitch * (static_cast<float>(i) + 0.5f); };
    if (ref) {
      knob(a, t, cv, PkRBase, cx(0), ky, "Base", cPk, [](double v) { return pct(v / 65536.0); }, pitch);
      knob(a, t, cv, PkRAmount, cx(1), ky, "Amount", cPk, [](double v) { return fmt("%+.0f%%", peakAmountLaw(v, 0.4) * 100.0); }, pitch);
      knob(a, t, cv, PkRTension, cx(2), ky, "Tension", cPk, [](double v) { return fmt("%.0f", v); }, pitch);
      knob(a, t, cv, PkRDecay, cx(3), ky, "Decay", cPk, [bpm](double v) { return fallText(v, bpm); }, pitch);
    } else {
      knob(a, t, cv, PkBase, cx(0), ky, "Base", cPk, [](double v) { return pct(v); }, pitch);
      knob(a, t, cv, PkAmount, cx(1), ky, "Amount", cPk, [](double v) { return fmt("%+.0f%%", v * 100.0); }, pitch);
      knob(a, t, cv, PkTension, cx(2), ky, "Tension", cPk, [](double v) { return fmt("%+.2f", v); }, pitch);
      knob(a, t, cv, PkAttack, cx(3), ky, "Attack", cPk, [](double v) { return b21::secText(v); }, pitch);
      knob(a, t, cv, PkDecay, cx(4), ky, "Decay", cPk, [](double v) { return b21::secText(v); }, pitch);
    }
  }
  {
    const int ppq = std::max(1, song.ppq);
    const int shape = std::clamp(k401fx::iv(st, LfShape), 0, 4);
    const bool sync = k401fx::bv(st, LfSync, true);
    const int period = peakLfoPeriodTicks(st, ppq);
    std::string note;
    if (ref) note = shape == 4 ? "a new value every " + ticksText(period, ppq) : "one cycle = " + ticksText(period, ppq);
    else if (sync) note = std::string("one cycle = ") + kRateNames[std::clamp(k401fx::iv(st, LfSyncRate, 2), 0, kRateCount - 1)];
    else note = "one cycle = " + b21::hzText(k401fx::pv(st, LfRate, 1));
    if (!ref) {  // the legacy LFO's sync switch sits in the caption row
      card(cv, "lfo", xl, y2, wl, ch, "LFO", nullptr, cLf);
      lg::toggle(a, t, cv, LfSync, xl + wl - kIn - 72, y2 + 5, 72, 20, "Sync", cLf, false, "sync");
      ImGui::PushFont(app().fontMono, cv.font(9.5f));
      const float nw = ui::TextSizeExact(note.c_str()).x / cv.s;
      cv.dl->AddText(cv.p(xl + wl - kIn - 72 - 10 - nw, y2 + 10), cLf, note.c_str());
      ImGui::PopFont();
    } else {
      card(cv, "lfo", xl, y2, wl, ch, "LFO", note.c_str(), cLf, cLf);
    }
    const auto pw = dusk::well(cv, xl + kIn, y2 + 28, wl - 2 * kIn, 56);
    const ImVec2 q0(pw.first.x + cv.d(3), pw.first.y + cv.d(3)), q1(pw.second.x - cv.d(3), pw.second.y - cv.d(3));
    wellGrid(cv, pw.first, pw.second, 4, 2);
    if (ref && shape == 4)  // the random table, one step per base period: the first sixteen steps
      curveIn(cv, q0, q1, [&](double u) { return peakLfoValue(st, std::min(15.0, std::floor(u * 16.0)) / 16384.0); }, cLf, 16, true, true);
    else
      curveIn(cv, q0, q1, [&](double u) { return peakLfoValue(st, u); }, cLf, 96);
    {
      const float yo = q1.y - std::clamp(e.output(2), 0.0f, 1.0f) * (q1.y - q0.y);
      dusk::dashedLine(cv.dl, ImVec2(q0.x, yo), ImVec2(q1.x, yo), theme::withAlpha(cv.c.textHi, 0.45f), cv.d(3), cv.d(3), 1.0f);
    }
    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(pw.first, pw.second)) {
      const double u = std::clamp((ImGui::GetIO().MousePos.x - q0.x) / std::max(1.0f, q1.x - q0.x), 0.0f, 1.0f);
      const double v = ref && shape == 4 ? peakLfoValue(st, std::min(15.0, std::floor(u * 16.0)) / 16384.0) : peakLfoValue(st, u);
      const std::string r = fmt("%.0f%% of the cycle", u * 100.0) + fmt("  \xE2\x86\x92  LFO %.0f%%", v * 100.0);
      dusk::graphReadout(r, pw.first, pw.second);
      a.setHint(keycaps::fill(i18n::N_("%s   (the engine's LFO at these knobs; dashed: the LFO output now)"), {r}));
    }
    const float ky = y2 + 94;
    auto cx = [&](int i) { return xl + kIn + pitch * (static_cast<float>(i) + 0.5f); };
    if (tile(a, t, cv, LfShape, cx(0), ky, "Shape", i18n::tr(kShapeNames[shape]), false,
             [&](ImVec2 p0, ImVec2 p1, ImU32 col) {
               ImVec2 pts[33];
               for (int i = 0; i <= 32; ++i) {
                 const double u = i / 32.0;
                 pts[i] = ImVec2(p0.x + static_cast<float>(u) * (p1.x - p0.x), p1.y - static_cast<float>(shapeWave(ref, shape, u)) * (p1.y - p0.y));
               }
               cv.dl->AddPolyline(pts, 33, col, 0, cv.d(1.6f));
             },
             "click for the shapes, scroll to step", cLf, pitch))
      ImGui::OpenPopup("##shapes");
    if (ImGui::BeginPopup("##shapes")) {
      for (int i = 0; i < 5; ++i)
        if (ImGui::Selectable(i18n::tr(kShapeNames[i]), i == shape) && i != shape) a.doc.setParam(t.pid(LfShape), i, false);
      ImGui::EndPopup();
    }
    if (ref) {
      knob(a, t, cv, LfRBase, cx(1), ky, "Base", cLf, [](double v) { return pct(v / 65536.0); }, pitch);
      knob(a, t, cv, LfRAmount, cx(2), ky, "Amount", cLf, [](double v) { return fmt("%+.0f%%", peakAmountLaw(v, 0.2) * 100.0); }, pitch);
      knob(a, t, cv, LfRTension, cx(3), ky, "Tension", cLf, [](double v) { return fmt("%.0f", v); }, pitch);
      knob(a, t, cv, LfRSpeed, cx(4), ky, "Speed", cLf,
           [&st, ppq](double v) {
             PluginState s2 = st;
             s2.params[LfRSpeed] = static_cast<float>(v);
             s2.params[LfShape] = 0;
             return ticksText(peakLfoPeriodTicks(s2, ppq), ppq);
           },
           pitch);
      knob(a, t, cv, LfRPhase, cx(5), ky, "Phase", cLf, [](double v) { return fmt("%.0f\xC2\xB0", v / 65536.0 * 360.0); }, pitch);
    } else {
      knob(a, t, cv, LfBase, cx(1), ky, "Base", cLf, [](double v) { return pct(v); }, pitch);
      knob(a, t, cv, LfAmount, cx(2), ky, "Amount", cLf, [](double v) { return fmt("%+.0f%%", v * 100.0); }, pitch);
      knob(a, t, cv, LfTension, cx(3), ky, "Tension", cLf, [](double v) { return fmt("%+.2f", v); }, pitch);
      if (sync) b21::comboCell(a, t, cv, LfSyncRate, cx(4), ky, pitch, "Length", kKnob);
      else knob(a, t, cv, LfRate, cx(4), ky, "Speed", cLf, [](double v) { return b21::hzText(v); }, pitch);
      knob(a, t, cv, LfPhase, cx(5), ky, "Phase", cLf, [](double v) { return fmt("%.0f\xC2\xB0", v * 360.0); }, pitch);
    }
  }
  dusk::end(cv);
  ImGui::PopID();
}

// ------------------------------------------------------------------ pads (shared)
namespace {

// The pad: grid, the hand (ring) at the X / Y parameters, the output (dot) where the mapped, smoothed outputs
// are, a line between them. Drag (a press puts the hand there; Shift: fine; Alt snaps to eighths), double-click
// resets, right-click: the X parameter's menu.
void padWell(App& a, const PluginTarget& t, const Canvas& cv, float x, float y, float w, float h, int px, int py, float outX, float outY) {
  const auto pw = dusk::well(cv, x, y, w, h);
  const ImVec2 p0 = pw.first, p1 = pw.second;
  for (int g = 1; g < 8; ++g) {
    const ImU32 c = g == 4 ? cv.c.gridLine : cv.c.gridSub;
    cv.dl->AddLine(ImVec2(p0.x + (p1.x - p0.x) * g / 8, p0.y + 1), ImVec2(p0.x + (p1.x - p0.x) * g / 8, p1.y - 1), c);
    cv.dl->AddLine(ImVec2(p0.x + 1, p0.y + (p1.y - p0.y) * g / 8), ImVec2(p1.x - 1, p0.y + (p1.y - p0.y) * g / 8), c);
  }
  const Song& s = a.doc.song();
  const float hx = static_cast<float>(getParam(s, t.pid(px)).value_or(0.5)), hy = static_cast<float>(getParam(s, t.pid(py)).value_or(0.5));
  const ImVec2 hc(p0.x + hx * (p1.x - p0.x), p1.y - hy * (p1.y - p0.y));
  const ImVec2 oc(p0.x + std::clamp(outX, 0.0f, 1.0f) * (p1.x - p0.x), p1.y - std::clamp(outY, 0.0f, 1.0f) * (p1.y - p0.y));
  cv.dl->AddLine(ImVec2(hc.x, p0.y + 1), ImVec2(hc.x, p1.y - 1), theme::withAlpha(cv.c.text, 0.30f));
  cv.dl->AddLine(ImVec2(p0.x + 1, hc.y), ImVec2(p1.x - 1, hc.y), theme::withAlpha(cv.c.text, 0.30f));
  cv.dl->AddLine(hc, oc, theme::withAlpha(colHot(), 0.55f), cv.d(1.4f));
  dusk::glowDot(cv.dl, oc, cv.d(4.5f), colHot(), cv.c.dark);
  cv.dl->AddCircle(hc, cv.d(9.0f), cv.c.textHi, 24, cv.d(1.6f));
  const bool ch = dusk::graphPad(a, t, "##pad", p0, p1, px, py, py, true,
                                 [&]() { return fmt("X %.0f%%", hx * 100.0) + fmt("  \xC2\xB7  Y %.0f%%", hy * 100.0) + fmt("  \xE2\x86\x92  out %.0f%%", outX * 100.0) + fmt(" / %.0f%%", outY * 100.0); },
                                 "pad", true, false, px);
  if (ImGui::IsItemActive() && ImGui::GetIO().KeyAlt && (ch || ImGui::GetIO().MouseDelta.x != 0 || ImGui::GetIO().MouseDelta.y != 0)) {
    for (int p : {px, py}) {
      const double v = getParam(a.doc.song(), t.pid(p)).value_or(0.5), q = std::round(v * 8.0) / 8.0;
      if (q != v) a.doc.setParam(t.pid(p), q, true);
    }
  }
  {  // K-538 (--dev-input "ptat pad 0"): the hand where it is drawn (at the values the frame began with)
    pui::DevPoints dp;
    dp.x0 = p0.x, dp.y0 = p0.y, dp.x1 = p1.x, dp.y1 = p1.y, dp.pts.assign(1, {hx, hy, 0.0}), dp.at.assign(1, hc);
    dp.drag = ImGui::IsItemActive() ? 0 : -1;
    pui::devPointsSet("pad", dp);
  }
  lg::geo("pad", "pad", x, y, w, h);
}

// An axis mapping: min and max dashed, the curve hand -> output, the live point.
void axisMap(App& a, const Canvas& cv, float x, float y, float w, float h, double lo, double hi, double ten, double v, ImU32 col) {
  const auto pw = dusk::well(cv, x, y, w, h);
  wellGrid(cv, pw.first, pw.second, 4, 2);
  const ImVec2 q0(pw.first.x + cv.d(4), pw.first.y + cv.d(4)), q1(pw.second.x - cv.d(4), pw.second.y - cv.d(4));
  for (double b : {lo, hi}) {
    const float yy = q1.y - static_cast<float>(b) * (q1.y - q0.y);
    dusk::dashedLine(cv.dl, ImVec2(q0.x, yy), ImVec2(q1.x, yy), theme::withAlpha(col, 0.6f), cv.d(3), cv.d(3), 1.0f);
  }
  curveIn(cv, q0, q1, [&](double u) { return g2::padOut(u, lo, hi, ten); }, col, 40);
  const double o = g2::padOut(v, lo, hi, ten);
  dusk::glowDot(cv.dl, ImVec2(q0.x + static_cast<float>(v) * (q1.x - q0.x), q1.y - static_cast<float>(o) * (q1.y - q0.y)), cv.d(3.5f), cv.c.textHi, cv.c.dark);
  if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(pw.first, pw.second)) {
    const double u = std::clamp((ImGui::GetIO().MousePos.x - q0.x) / std::max(1.0f, q1.x - q0.x), 0.0f, 1.0f);
    const std::string r = fmt(i18n::tr("hand %.0f%%"), u * 100.0) + fmt(i18n::tr("  \xE2\x86\x92  output %.0f%%"), g2::padOut(u, lo, hi, ten) * 100.0);
    dusk::graphReadout(r, pw.first, pw.second);
    a.setHint(keycaps::fill(i18n::N_("%s   (min and max dashed, bent by the tension; dot: the hand now)"), {r}));
  }
}

// The smoothing glide: the one-pole step response over 0..5 time constants (faint), and each output's glide from
// where it is to where the hand puts it.
void glideWell(App& a, const Canvas& cv, float x, float y, float w, float h, double tau, const std::vector<std::pair<std::pair<double, double>, ImU32>>& lanes) {
  const auto pw = dusk::well(cv, x, y, w, h);
  wellGrid(cv, pw.first, pw.second, 5, 2);
  const ImVec2 q0(pw.first.x + cv.d(4), pw.first.y + cv.d(5)), q1(pw.second.x - cv.d(4), pw.second.y - cv.d(14));
  {
    std::vector<ImVec2> pts;
    for (int i = 0; i <= 50; ++i) {
      const double u = i / 50.0;
      pts.push_back(ImVec2(q0.x + static_cast<float>(u) * (q1.x - q0.x), q1.y - static_cast<float>(1.0 - std::exp(-5.0 * u)) * (q1.y - q0.y)));
    }
    cv.dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), theme::withAlpha(cv.c.textDim, 0.55f), 0, cv.d(1.0f));
  }
  for (const auto& [ab, col] : lanes)
    curveIn(cv, q0, q1, [&, ab = ab](double u) { return ab.first + (ab.second - ab.first) * (1.0 - std::exp(-5.0 * u)); }, col, 40, false);
  const float xt = q0.x + (q1.x - q0.x) / 5.0f;
  dusk::dashedLine(cv.dl, ImVec2(xt, pw.first.y + 3), ImVec2(xt, pw.second.y - 3), theme::withAlpha(cv.c.textHi, 0.45f), cv.d(3), cv.d(3), 1.0f);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const std::string l1 = std::string("\xCF\x84 ") + b21::secText(tau), l2 = "5\xCF\x84 " + b21::secText(5 * tau);
  cv.dl->AddText(ImVec2(xt + cv.d(4), pw.second.y - cv.d(13)), cv.c.textDim, l1.c_str());
  cv.dl->AddText(ImVec2(pw.second.x - cv.d(5) - ui::TextSizeExact(l2.c_str()).x, pw.second.y - cv.d(13)), cv.c.textDim, l2.c_str());
  ImGui::PopFont();
  if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(pw.first, pw.second)) {
    const double u = std::clamp((ImGui::GetIO().MousePos.x - q0.x) / std::max(1.0f, q1.x - q0.x), 0.0f, 1.0f);
    const std::string r = b21::secText(u * 5 * tau) + fmt(" after a jump: %.0f%% of the way", (1.0 - std::exp(-5.0 * u)) * 100.0);
    dusk::graphReadout(r, pw.first, pw.second);
    a.setHint(keycaps::fill(i18n::N_("%s   (the smoothing glide; lines: each output's glide to the hand now)"), {r}));
  }
}

// Invert Y as an icon tile (a toggle).
void invertTile(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y) {
  const bool on = getParam(a.doc.song(), t.pid(param)).value_or(0.0) >= 0.5;
  if (tile(a, t, cv, param, cx, y, "Invert Y", on ? "On" : "Off", on,
           [&](ImVec2 p0, ImVec2 p1, ImU32 col) {
             const float mx = (p0.x + p1.x) * 0.5f, d = cv.d(5.0f), ah = cv.d(4.0f);
             cv.dl->AddLine(ImVec2(mx - d, p0.y + ah), ImVec2(mx - d, p1.y), col, cv.d(1.5f));
             cv.dl->AddTriangleFilled(ImVec2(mx - d, p0.y), ImVec2(mx - d - ah, p0.y + ah + 1), ImVec2(mx - d + ah, p0.y + ah + 1), col);
             cv.dl->AddLine(ImVec2(mx + d, p0.y), ImVec2(mx + d, p1.y - ah), col, cv.d(1.5f));
             cv.dl->AddTriangleFilled(ImVec2(mx + d, p1.y), ImVec2(mx + d - ah, p1.y - ah - 1), ImVec2(mx + d + ah, p1.y - ah - 1), col);
           },
           "turns the pad's Y over (up gives less)", colHot()))
    a.doc.setParam(t.pid(param), on ? 0.0 : 1.0, false);
}

}  // namespace

// ------------------------------------------------------------------ X-Y Pad
void xyEditorB(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const EditTarget e = targetFor(a, t, width);
  constexpr float kW = 560, kH = 572;
  ImGui::PushID("g2xy");
  const Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  k401fx::titleBand(a, cv, "gl.xyctl", kW);
  const ImU32 cx_ = colHot(), cy_ = colPaint();
  const float ox = e.output(0), oy = e.output(1);
  const bool inv = k401fx::bv(st, XyInvertY);
  constexpr float pw = 300, ph = 316;
  card(cv, "pad", kM, kTop, pw, ph, "Pad", "drag \xC2\xB7 Shift: fine \xC2\xB7 Alt: eighths", colHot());
  padWell(a, t, cv, kM + kIn, kTop + 28, pw - 2 * kIn, ph - 28 - kIn, XyX, XyY, ox, inv ? 1.0f - oy : oy);
  const float rx = kM + pw + kG, rw = kW - kM - rx, p3 = (rw - 2 * kIn) / 3.0f;
  for (int i = 0; i < 2; ++i) {
    const float y = kTop + static_cast<float>(i) * 163;
    const int hand = i ? XyY : XyX, mn = i ? XyYMin : XyXMin, mx = i ? XyYMax : XyXMax, ten = i ? XyYTension : XyXTension;
    const ImU32 col = i ? cy_ : cx_;
    double v = k401fx::pv(st, hand, 0.5f);
    if (i && inv) v = 1.0 - v;
    const std::string note = pct(v) + " \xE2\x86\x92 " + pct(i ? oy : ox);
    card(cv, i ? "y axis" : "x axis", rx, y, rw, 153, i ? "Y axis" : "X axis", note.c_str(), col, col);
    axisMap(a, cv, rx + kIn, y + 28, rw - 2 * kIn, 40, k401fx::pv(st, mn), k401fx::pv(st, mx, 1), k401fx::pv(st, ten), v, col);
    knob(a, t, cv, mn, rx + kIn + p3 * 0.5f, y + 76, "Min", col, [](double q) { return pct(q); }, p3);
    knob(a, t, cv, mx, rx + kIn + p3 * 1.5f, y + 76, "Max", col, [](double q) { return pct(q); }, p3);
    knob(a, t, cv, ten, rx + kIn + p3 * 2.5f, y + 76, "Tension", col, [](double q) { return std::fabs(q) < 0.005 ? std::string("0.00") : fmt("%+.2f", q); }, p3);
  }
  const float y2 = kTop + 326;
  card(cv, "motion", kM, y2, kW - 2 * kM, 112, "Motion", "the smoothing glide after a jump", cv.c.textDim);
  knob(a, t, cv, XySmooth, kM + kIn + kP * 0.5f, y2 + kKy, C_("smoothing", "Smooth"), cv.c.textDim, [](double q) { return b21::secText(q); });
  invertTile(a, t, cv, XyInvertY, kM + kIn + kP * 1.5f, y2 + kKy);
  {
    const auto target = [&](int i) {
      double v = k401fx::pv(st, i ? XyY : XyX, 0.5f);
      if (i && inv) v = 1.0 - v;
      return g2::padOut(v, k401fx::pv(st, i ? XyYMin : XyXMin), k401fx::pv(st, i ? XyYMax : XyXMax, 1), k401fx::pv(st, i ? XyYTension : XyXTension));
    };
    const float gx = kM + kIn + 2 * kP + 8;
    glideWell(a, cv, gx, y2 + kKy, kW - kM - kIn - gx, 68, k401fx::pv(st, XySmooth, 0.05f), {{{ox, target(0)}, cx_}, {{oy, target(1)}, cy_}});
  }
  outputsStrip(a, cv, kM, y2 + 122, kW - 2 * kM, {{"X", ox, cx_}, {"Y", oy, cy_}}, 0, "Outputs", "link: right-click a knob \xE2\x80\xBA Modulate", e.owner, e.slot);
  dusk::end(cv);
  ImGui::PopID();
}

// ------------------------------------------------------------------ X-Y-Z Pad
void xyzEditorB(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const EditTarget e = targetFor(a, t, width);
  constexpr float kW = 620, kH = 594;
  ImGui::PushID("g2xyz");
  const Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  k401fx::titleBand(a, cv, "gl.xyzctl", kW);
  const ImU32 cols[3] = {colHot(), colPaint(), colZ()};
  const float out[3] = {e.output(0), e.output(1), e.output(2)};
  constexpr float pw = 362, ph = 338;
  card(cv, "pad", kM, kTop, pw, ph, "Pad", "drag \xC2\xB7 Shift: fine \xC2\xB7 Alt: eighths", colHot());
  padWell(a, t, cv, kM + kIn, kTop + 28, 298, 298, XzX, XzY, out[0], out[1]);
  {  // Z strip: the range band, the hand (line) and the output (dot); drag up and down or scroll
    const float zx = kM + kIn + 298 + 10, zy = kTop + 28, zw = pw - 2 * kIn - 298 - 10, zh = 298;
    const auto zp = dusk::well(cv, zx, zy, zw, zh);
    const ImVec2 p0 = zp.first, p1 = zp.second;
    const float lo = k401fx::pv(st, XzZMin), hi = k401fx::pv(st, XzZMax, 1), z = k401fx::pv(st, XzZ, 0.5f);
    auto Y = [&](float v) { return p1.y - std::clamp(v, 0.0f, 1.0f) * (p1.y - p0.y); };
    cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4), Y(std::max(lo, hi))), ImVec2(p1.x - cv.d(4), Y(std::min(lo, hi))), theme::withAlpha(cols[2], 0.28f), cv.d(2));
    cv.dl->AddLine(ImVec2(p0.x + cv.d(2), Y(z)), ImVec2(p1.x - cv.d(2), Y(z)), cols[2], cv.d(2.0f));
    dusk::glowDot(cv.dl, ImVec2((p0.x + p1.x) * 0.5f, Y(out[2])), cv.d(3.5f), colHot(), cv.c.dark);
    dusk::graphPad(a, t, "##zstrip", p0, p1, -1, XzZ, XzZ, true,
                   [&]() { return fmt("Z %.0f%%", z * 100.0) + fmt("  \xE2\x86\x92  out %.0f%%", out[2] * 100.0); }, "z strip", true);
    pui::devItemHere(t.pid(XzZ), p0, p1);
    lg::geo("pad", "z", zx, zy, zw, zh);
  }
  const float rx = kM + pw + kG, rw = kW - kM - rx;
  static const char* names[3] = {"X axis", "Y axis", "Z axis"};
  for (int i = 0; i < 3; ++i) {
    const float y = kTop + static_cast<float>(i) * 116;
    const int mn = XzXMin + 2 * i, mx = XzXMax + 2 * i;
    const float lo = k401fx::pv(st, mn), hi = k401fx::pv(st, mx, 1);
    const std::string note = pct(k401fx::pv(st, XzX + i, 0.5f)) + " \xE2\x86\x92 " + pct(out[i]);
    card(cv, names[i], rx, y, rw, 106, names[i], note.c_str(), cols[i], cols[i]);
    knob(a, t, cv, mn, rx + kIn + kP * 0.5f, y + 30, "Min", cols[i], [](double q) { return pct(q); });
    knob(a, t, cv, mx, rx + kIn + kP * 1.5f, y + 30, "Max", cols[i], [](double q) { return pct(q); });
    const float bx = rx + kIn + 2 * kP + 10, bw = rw - 2 * kIn - 2 * kP - 10;
    const ImVec2 b0 = cv.p(bx, y + 44), b1 = cv.p(bx + bw, y + 56);
    cv.dl->AddRectFilled(b0, b1, cv.c.fieldBg, cv.d(3));
    cv.dl->AddRect(b0, b1, cv.c.fieldBorder, cv.d(3), 0, 1.0f);
    cv.dl->AddRectFilled(cv.p(bx + 2 + std::min(lo, hi) * (bw - 4), y + 46), cv.p(bx + 2 + std::max(lo, hi) * (bw - 4), y + 54), theme::withAlpha(cols[i], 0.55f), cv.d(2));
    const float mxp = bx + 2 + std::clamp(out[i], 0.0f, 1.0f) * (bw - 4);
    cv.dl->AddTriangleFilled(cv.p(mxp - 4, y + 64), cv.p(mxp + 4, y + 64), cv.p(mxp, y + 57), cv.c.textHi);
    k401fx::tag(cv, bx, y + 68, "0", cv.c.textFaint);
    k401fx::tag(cv, bx + bw, y + 68, "100", cv.c.textFaint, 1);
    b21::hintOver(a, cv, bx, y + 40, bw, 40, std::string(i18n::tr(names[i])) + ": " + pct(lo) + " .. " + pct(hi) + ", output now " + pct(out[i]));
  }
  const float y2 = kTop + 348;
  card(cv, "motion", kM, y2, kW - 2 * kM, 112, "Motion", "the smoothing glide after a jump", cv.c.textDim);
  knob(a, t, cv, XzSmooth, kM + kIn + kP * 0.5f, y2 + kKy, C_("smoothing", "Smooth"), cv.c.textDim, [](double q) { return b21::secText(q); });
  {
    std::vector<std::pair<std::pair<double, double>, ImU32>> lanes;
    for (int i = 0; i < 3; ++i)
      lanes.push_back({{out[i], g2::padOut(k401fx::pv(st, XzX + i, 0.5f), k401fx::pv(st, XzXMin + 2 * i), k401fx::pv(st, XzXMax + 2 * i, 1), 0.0)}, cols[i]});
    const float gx = kM + kIn + kP + 8;
    glideWell(a, cv, gx, y2 + kKy, kW - kM - kIn - gx, 68, k401fx::pv(st, XzSmooth, 0.08f), lanes);
  }
  outputsStrip(a, cv, kM, y2 + 122, kW - 2 * kM, {{"X", out[0], cols[0]}, {"Y", out[1], cols[1]}, {"Z", out[2], cols[2]}}, 0, "Outputs",
               "link: right-click a knob \xE2\x80\xBA Modulate", e.owner, e.slot);
  dusk::end(cv);
  ImGui::PopID();
}

// ------------------------------------------------------------------ Formula Mod
namespace {

struct FormulaUi {
  char buf[512] = {};
  std::string loadedFrom;
  bool init = false;
};
std::map<uint64_t, FormulaUi>& formulaUi() {
  static std::map<uint64_t, FormulaUi> m;
  return m;
}

const char* const kExamples[][2] = {
    {"Knob a", "a"},
    {"a times b", "a * b"},
    {"Steps of a (count from c)", "quant(a, 1 + round(c * 15))"},
    {"Beat ramp", "saw(beat) * a"},
    {"Bar triangle", "tri(bar) * a + b * (1 - a)"},
    {"Sine wave, speed b", "0.5 + 0.5 * sin(t * 2 * pi * (b * 8)) * a"},
    {"Gate from input level", "in > a ? 1 : 0"},
    {"Random each beat", "rand(floor(beat)) * a"},
    {"Smooth crossfade", "smoothstep(0, 1, a)"},
};

ImU32 colA() { return colHot(); }
ImU32 colB() { return colPaint(); }
ImU32 colC() { return theme::litRole(theme::role::kStamp); }
ImU32 colVar() { return theme::litRole(theme::role::kSnap); }
ImU32 colNum() { return theme::litRole(theme::role::kDraw); }

bool isVar(const std::string& w) {
  return w == "t" || w == "beat" || w == "bar" || w == "tempo" || w == "in" || w == "playing";
}

// The expression's tokens in their colours from `at` (one line, monospace): a b c in their knobs' colours, the
// live variables in the Variables card's colour, numbers, functions and constants, operators dim.
void drawTokens(ImDrawList* dl, ImVec2 at, const char* s, const dusk::Palette& c) {
  float x = at.x;
  const char* p = s;
  while (*p) {
    const char* q = p;
    ImU32 col = c.textDim;
    if (std::isalpha(static_cast<unsigned char>(*p)) || *p == '_') {
      while (std::isalnum(static_cast<unsigned char>(*q)) || *q == '_') ++q;
      const std::string w(p, q);
      col = w == "a" ? colA() : w == "b" ? colB() : w == "c" ? colC() : isVar(w) ? colVar() : c.textHi;
    } else if (std::isdigit(static_cast<unsigned char>(*p)) || (*p == '.' && std::isdigit(static_cast<unsigned char>(p[1])))) {
      while (std::isdigit(static_cast<unsigned char>(*q)) || *q == '.') ++q;
      col = colNum();
    } else {
      ++q;
      while ((*q & 0xC0) == 0x80) ++q;  // a whole UTF-8 character
    }
    dl->AddText(ImVec2(x, at.y), col, p, q);
    x += ImGui::CalcTextSize(p, q).x;
    p = q;
  }
}

}  // namespace

void formulaEditorB(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const EditTarget e = targetFor(a, t, width);
  w::pushHistory(e.key, 0, e.output(0));
  FormulaUi& u = formulaUi()[e.key];
  const std::string current = st.data;
  if (!u.init || (current != u.loadedFrom && !ImGui::IsAnyItemActive())) {
    std::snprintf(u.buf, sizeof u.buf, "%s", current.empty() ? kDefaultFormula : current.c_str());
    u.loadedFrom = current;
    u.init = true;
  }
  constexpr float kW = 620, kH = 530;
  ImGui::PushID("g2formula");
  const Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  k401fx::titleBand(a, cv, "gl.formulactl", kW);
  const float cw = kW - 2 * kM;
  Expr ex;
  std::string err;
  const bool ok = compileFormula(u.buf, ex, &err);
  // Live variables from the engine (t, beat, in, tempo of its last evaluation), the transport's play state.
  double vT = 0, vBeat = 0, vIn = 0, vTempo = a.doc.song().tempo;
  bool live = false;
  if (auto rt = a.builder.effectRuntime(t.owner, t.slot)) {
    vT = rt->bands[0].load(), vBeat = rt->bands[1].load(), vIn = rt->bands[2].load();
    if (rt->bands[3].load() > 0) vTempo = rt->bands[3].load();
    live = true;
  }
  const bool playing = a.engine.playing();
  const double ka = k401fx::pv(st, FmA, 0.5f), kb = k401fx::pv(st, FmB, 0.5f), kc = k401fx::pv(st, FmC, 0.5f);
  // The next half bar (two beats) at the current knobs.
  constexpr int kAhead = 96;
  double ahead[kAhead + 1];
  double lo = 1, hi = 0;
  {
    uint32_t rng = 0x1234567u;
    for (int i = 0; i <= kAhead; ++i) {
      const double db = 2.0 * i / kAhead, beat = vBeat + db;
      const double vars[9] = {ka, kb, kc, vT + db * 60.0 / std::max(1.0, vTempo), beat, beat / 4.0, vTempo, vIn, playing ? 1.0 : 0.0};
      ahead[i] = ok ? std::clamp(ex.eval(vars, &rng), 0.0, 1.0) : 0.0;
      lo = std::min(lo, ahead[i]), hi = std::max(hi, ahead[i]);
    }
  }
  // Formula card: the code field (gutter, coloured tokens), status, Examples, ?, Apply.
  bool enter = false, apply = false;
  {
    const float y = kTop, h = 114;
    card(cv, "formula", kM, y, cw, h, "Formula", "one expression \xC2\xB7 the result is the output", colPaint());
    const ImVec2 f0 = cv.p(kM + kIn, y + 28), f1 = cv.p(kM + cw - kIn, y + 68);
    cv.dl->AddRectFilled(f0, f1, cv.c.fieldBg, cv.d(4));
    cv.dl->AddRect(f0, f1, cv.c.fieldBorder, cv.d(4), 0, 1.0f);
    cv.dl->AddRectFilled(f0, ImVec2(f0.x + cv.d(28), f1.y), theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.35f), cv.d(4), ImDrawFlags_RoundCornersLeft);
    ImGui::PushFont(app().fontMono, cv.font(13.0f));
    const float fs = ImGui::GetFontSize();
    cv.dl->AddText(ImVec2(f0.x + cv.d(10), (f0.y + f1.y - fs) * 0.5f), cv.c.textFaint, "1");
    const float padY = std::max(1.0f, (f1.y - f0.y - fs) * 0.5f - 1.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_InputTextCursor, theme::vec(cv.c.textHi));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(cv.d(8), padY));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    const ImVec2 i0(f0.x + cv.d(30), f0.y + 1);
    ImGui::SetCursorScreenPos(i0);
    ImGui::SetNextItemWidth(f1.x - i0.x - 1);
    enter = ImGui::InputText("##formula", u.buf, sizeof u.buf, ImGuiInputTextFlags_EnterReturnsTrue);
    gsf::live::item("formula");
    a11ytree::node(a11y::Role::TextField, i18n::tr("Formula"));  // K-475 A8g
    const ImGuiID iid = ImGui::GetItemID();
    const bool hov = ImGui::IsItemHovered();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(5);
    float scroll = 0;
    if (ImGuiInputTextState* is = ImGui::GetInputTextState(iid); is && ImGui::GetActiveID() == iid) scroll = is->Scroll.x;
    cv.dl->PushClipRect(ImVec2(i0.x + 1, f0.y), ImVec2(f1.x - cv.d(4), f1.y), true);
    drawTokens(cv.dl, ImVec2(i0.x + cv.d(8) - scroll, f0.y + 1 + padY), u.buf, cv.c);
    cv.dl->PopClipRect();
    ImGui::PopFont();
    if (hov) a.setHint("The formula: a b c are the knobs; t beat bar tempo in playing are live (press Enter or Apply to use it)");
    lg::geo("field", "code", kM + kIn, y + 28, cw - 2 * kIn, 40);
    // status row
    const float sy = y + 76, bwEx = 112, bwQ = 28, bwAp = 72, sw = cw - 2 * kIn - bwEx - bwQ - bwAp - 24;
    const bool same = std::string(u.buf) == u.loadedFrom || (u.loadedFrom.empty() && std::string(u.buf) == kDefaultFormula);
    const std::string msg = !ok ? err : same ? fmt("Compiled \xC2\xB7 %.2f", lo) + fmt(" to %.2f over the next half bar", hi) : std::string("Valid \xC2\xB7 press Enter or Apply");
    {
      const ImVec2 s0 = cv.p(kM + kIn, sy), s1 = cv.p(kM + kIn + sw, sy + kCtl);
      cv.dl->AddRectFilled(s0, s1, cv.c.fieldBg, cv.d(4));
      cv.dl->AddRect(s0, s1, cv.c.fieldBorder, cv.d(4), 0, 1.0f);
      const ImU32 dc = !ok ? cv.c.danger : same ? cv.c.led : colHot();
      cv.dl->AddCircleFilled(ImVec2(s0.x + cv.d(12), (s0.y + s1.y) * 0.5f), cv.d(3.5f), dc, 12);
      ImGui::PushFont(nullptr, cv.font(lg::kFBody));
      const float ty = theme::textTop(ImGui::GetFont(), cv.font(lg::kFBody), s0.y, s1.y - s0.y);
      theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(lg::kFBody), ImVec2(s0.x + cv.d(24), ty), s1.x - s0.x - cv.d(32), ok ? cv.c.text : cv.c.danger, msg.c_str());
      ImGui::PopFont();
      lg::geo("field", "status", kM + kIn, sy, sw, kCtl);
    }
    float bx = kM + kIn + sw + 8;
    if (lg::field(cv, "Examples", bx, sy, bwEx, kCtl, i18n::tr("Examples"), true, cv.c.text, "Formula examples: pick one, then Apply", lg::kFBody))
      ImGui::OpenPopup("##examples");
    if (ImGui::BeginPopup("##examples")) {
      for (const auto& xm : kExamples)
        if (ImGui::MenuItem(i18n::tr(xm[0]), xm[1])) {
          std::snprintf(u.buf, sizeof u.buf, "%s", xm[1]);
          enter = true;
        }
      ImGui::EndPopup();
    }
    bx += bwEx + 8;
    if (lg::button(cv, "##fhelpbtn", bx, sy, bwQ, kCtl, "?", false, "What a formula can use")) ImGui::OpenPopup("##fhelp");
    if (ImGui::BeginPopup("##fhelp")) {
      ImGui::PushFont(app().fontMono, 11.5f);
      ImGui::TextUnformatted(i18n::tr("Variables: a b c (knobs, 0..1)  t (seconds)  beat  bar  tempo"));
      ImGui::TextUnformatted(i18n::tr("           in (input level 0..1)  playing (0/1)"));
      ImGui::TextUnformatted(i18n::tr("Operators: + - * / % ^  < <= > >= == !=  && ||  !  c ? x : y"));
      ImGui::TextUnformatted(i18n::tr("Functions: sin cos tan asin acos atan atan2 sinh cosh tanh sqrt abs sign"));
      ImGui::TextUnformatted(i18n::tr("           exp log log2 log10 pow min max floor ceil round trunc frac"));
      ImGui::TextUnformatted(i18n::tr("           mod clamp lerp step smoothstep if saw tri sqr pulse wrap fold"));
      ImGui::TextUnformatted(i18n::tr("           quant rand() rand(seed) deg rad    constants: pi e"));
      ImGui::TextUnformatted(i18n::tr("Waves take a phase in cycles (saw(beat) ramps once per beat)."));
      ImGui::TextUnformatted(i18n::tr("The result is clamped to 0..1."));
      ImGui::PopFont();
      ImGui::EndPopup();
    }
    bx += bwQ + 8;
    apply = lg::button(cv, "##apply", bx, sy, bwAp, kCtl, "Apply", !same && ok, "Use the formula (Enter does the same)", colPaint());
    gsf::live::item("apply");
  }
  if ((enter || apply) && ok) {
    PluginState ns = st;
    ns.data = u.buf;
    if (ns.data != st.data) setPluginState(a, t, ns, "edit formula", 0);
    u.loadedFrom = ns.data;
  }
  // Knobs and Variables.
  const float y2 = kTop + 124, kw = 4 * kP + 2 * kIn;
  card(cv, "knobs", kM, y2, kw, 112, "Knobs", "0..1 each", colHot());
  auto three = [](double v) { return fmt("%.3f", v); };
  knob(a, t, cv, FmA, kM + kIn + kP * 0.5f, y2 + kKy, "a", colA(), three);
  knob(a, t, cv, FmB, kM + kIn + kP * 1.5f, y2 + kKy, "b", colB(), three);
  knob(a, t, cv, FmC, kM + kIn + kP * 2.5f, y2 + kKy, "c", colC(), three);
  knob(a, t, cv, FmSmooth, kM + kIn + kP * 3.5f, y2 + kKy, C_("smoothing", "Smooth"), cv.c.textDim, [](double v) { return b21::secText(v); });
  {
    const float vx = kM + kw + kG, vw = kW - kM - vx;
    card(cv, "variables", vx, y2, vw, 112, "Variables", live ? "live values" : "values when it runs", colVar());
    const std::string vals[6] = {fmt("%.2f s", vT), fmt("%.2f", vBeat), fmt("%.2f", MeterMap(a.doc.song()).barsAt(static_cast<Tick>(std::llround(vBeat * a.doc.song().ppq)))), fmt("%.0f", vTempo), fmt("%.2f", vIn), playing ? "1" : "0"};
    static const char* names[6] = {"t", "beat", "bar", "tempo", "in", "playing"};
    const float fw = (vw - 2 * kIn - 16) / 3.0f;
    for (int i = 0; i < 6; ++i) {
      const float fx = vx + kIn + static_cast<float>(i % 3) * (fw + 8), fy = y2 + 32 + static_cast<float>(i / 3) * 36;
      const ImVec2 p0 = cv.p(fx, fy), p1 = cv.p(fx + fw, fy + 28);
      cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, cv.d(4));
      cv.dl->AddRect(p0, p1, cv.c.fieldBorder, cv.d(4), 0, 1.0f);
      ImGui::PushFont(app().fontMono, cv.font(lg::kFValue));
      const float ty = theme::textTop(ImGui::GetFont(), cv.font(lg::kFValue), p0.y, p1.y - p0.y);
      cv.dl->AddText(ImVec2(p0.x + cv.d(9), ty), colVar(), names[i]);
      cv.dl->AddText(ImVec2(p1.x - cv.d(9) - ui::TextSizeExact(vals[i].c_str()).x, ty), cv.c.textHi, vals[i].c_str());
      ImGui::PopFont();
      lg::geo("field", names[i], fx, fy, fw, 28);
    }
    b21::hintOver(a, cv, vx, y2, vw, 112, "The variables a formula reads, as the engine saw them at its last evaluation");
  }
  // Preview: the output so far (left), now, the formula over the next half bar (dashed, right).
  {
    const float y3 = y2 + 122;
    card(cv, "preview", kM, y3, cw, 150, "Preview", "the output so far, then the formula at these knobs", colOut());
    const auto pw = dusk::well(cv, kM + kIn, y3 + 28, cw - 2 * kIn, 110);
    wellGrid(cv, pw.first, pw.second, 10, 4);
    const ImVec2 q0(pw.first.x + cv.d(4), pw.first.y + cv.d(6)), q1(pw.second.x - cv.d(4), pw.second.y - cv.d(16));
    const float xNow = q0.x + (q1.x - q0.x) * 0.62f;
    cv.dl->PushClipRect(pw.first, pw.second, true);
    w::drawHistory(cv.dl, q0, ImVec2(xNow - q0.x, q1.y - q0.y), e.key, 0, colOut(), cv.d(1.8f));
    std::vector<ImVec2> pts;
    for (int i = 0; i <= kAhead; ++i)
      pts.push_back(ImVec2(xNow + (q1.x - xNow) * static_cast<float>(i) / kAhead, q1.y - static_cast<float>(ahead[i]) * (q1.y - q0.y)));
    for (size_t i = 0; i + 1 < pts.size(); i += 2) cv.dl->AddLine(pts[i], pts[i + 1], colOut(), cv.d(1.6f));
    cv.dl->AddLine(ImVec2(xNow, pw.first.y + 2), ImVec2(xNow, pw.second.y - 2), theme::withAlpha(cv.c.textHi, 0.6f), 1.0f);
    dusk::glowDot(cv.dl, ImVec2(xNow, q1.y - std::clamp(e.output(0), 0.0f, 1.0f) * (q1.y - q0.y)), cv.d(3.5f), cv.c.textHi, cv.c.dark);
    cv.dl->PopClipRect();
    k401fx::tag(cv, (xNow - cv.o.x) / cv.s + 4, y3 + 28 + 96, "now", cv.c.textDim);
    k401fx::tag(cv, kM + cw - kIn - 6, y3 + 28 + 96, "+2 beats", cv.c.textDim, 1);
    k401fx::tag(cv, kM + kIn + 6, y3 + 28 + 96, "so far", cv.c.textDim);
    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(ImVec2(xNow, pw.first.y), pw.second)) {
      const double f = std::clamp((ImGui::GetIO().MousePos.x - xNow) / std::max(1.0f, q1.x - xNow), 0.0f, 1.0f);
      const std::string r = fmt("beat +%.2f", 2.0 * f) + fmt("  \xE2\x86\x92  %.0f%%", ahead[static_cast<int>(std::lround(f * kAhead))] * 100.0);
      dusk::graphReadout(r, pw.first, pw.second);
      a.setHint(keycaps::fill(i18n::N_("%s   (the formula at the current knobs over the next half bar)"), {r}));
    }
  }
  {
    const float y4 = y2 + 282;
    const float ex = outputsStrip(a, cv, kM, y4, cw, {{"Output", e.output(0), colOut()}}, 300, "Outputs", "link: right-click a knob \xE2\x80\xBA Modulate", e.owner, e.slot);
    lg::text(cv, nullptr, lg::kFLabel, ex, y4 + 34, cv.c.textDim, i18n::tr("Clamped to 0..1, evaluated every 16 samples"));
  }
  dusk::end(cv);
  ImGui::PopID();
}

// ------------------------------------------------------------------ Control Deck
namespace {

std::map<uint64_t, int>& deckSel() {
  static std::map<uint64_t, int> m;
  return m;
}
struct NameEdit {
  char buf[64] = {};
  int forK = -1;
  std::string forData;
};
std::map<uint64_t, NameEdit>& deckNames() {
  static std::map<uint64_t, NameEdit> m;
  return m;
}
const char* const kKindNames[6] = {i18n::N_("Knob"), i18n::N_("Slider"), i18n::N_("Button"), i18n::N_("Toggle"), i18n::N_("Pad X"), i18n::N_("Pad Y")};

constexpr float kRowH = 122.0f, kDeckKnob = 44.0f;

// The label and value under a deck control (the knob's lines).
void deckCaption(const Canvas& cv, float cx, float y, float cellW, const std::string& label, const std::string& value, bool sel) {
  const float lw = std::min(cellW - 4, lg::textW(cv, nullptr, lg::kFLabel, label.c_str()));
  cv.dl->PushClipRect(cv.p(cx - cellW * 0.5f + 2, y), cv.p(cx + cellW * 0.5f - 2, y + 32), true);
  lg::text(cv, nullptr, lg::kFLabel, cx - lw * 0.5f, y, sel ? colHot() : cv.c.textDim, label.c_str());
  lg::text(cv, app().fontMono, lg::kFValue, cx - lg::textW(cv, app().fontMono, lg::kFValue, value.c_str()) * 0.5f, y + 15, cv.c.text, value.c_str());
  cv.dl->PopClipRect();
}

}  // namespace

void surfaceEditorB(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const std::vector<g2::DeckItem> items = g2::deckItems(st.data);
  const int count = static_cast<int>(items.size()), rows = count / 8;
  int& sel = deckSel()[t.key()];
  sel = gl::clampSafe(sel, 0, count - 1);
  constexpr float kW = 680;
  const float kH = kTop + static_cast<float>(rows) * (kRowH + kG) + 106 + kM;
  ImGui::PushID("g2deck");
  const Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  k401fx::titleBand(a, cv, "gl.surface", kW);
  const float cw = kW - 2 * kM, pitch = (cw - 2 * kIn) / 8.0f;
  const Song& s = a.doc.song();
  auto pv = [&](int k) { return getParam(s, t.pid(surfaceParam(k))).value_or(0.0); };
  for (int r = 0; r < rows; ++r) {
    const float y = kTop + static_cast<float>(r) * (kRowH + kG);
    const std::string title = fmt("Controls %.0f", r * 8 + 1.0) + fmt("-%.0f", r * 8 + 8.0);
    const bool selRow = sel / 8 == r;
    const std::string note = selRow ? items[static_cast<size_t>(sel)].label + " " + i18n::tr("selected") : std::string();
    card(cv, title.c_str(), kM, y, cw, kRowH, title.c_str(), note.c_str(), colHot(), colHot());
    for (int c = 0; c < 8; ++c) {
      const int k = r * 8 + c;
      const g2::DeckItem& it = items[static_cast<size_t>(k)];
      const float cx = kM + kIn + pitch * (static_cast<float>(c) + 0.5f), ly = y + 32 + kDeckKnob + 4;
      const int pk = surfaceParam(k);
      const bool pairedY = it.kind == SkPadY && c > 0 && items[static_cast<size_t>(k - 1)].kind == SkPadX;
      if (pairedY) continue;  // drawn with its X
      const bool pairX = it.kind == SkPadX && c < 7 && items[static_cast<size_t>(k + 1)].kind == SkPadY;
      const float cellW = pairX ? 2 * pitch : pitch, ccx = pairX ? cx + pitch * 0.5f : cx;
      // selection: a click anywhere in the cell selects it (view state, never undone or shared)
      const ImVec2 c0 = cv.p(ccx - cellW * 0.5f + 3, y + 28), c1 = cv.p(ccx + cellW * 0.5f - 3, y + kRowH - 6);
      if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(c0, c1) &&
          (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)))
        sel = k;
      const bool isSel = sel == k || (pairX && sel == k + 1);
      if (isSel) cv.dl->AddRect(c0, c1, theme::withAlpha(colHot(), 0.8f), cv.d(5), 0, 1.0f);
      ImGui::PushID(k);
      switch (it.kind) {
        case SkSlider: {
          auto desc = describeParam(s, t.pid(pk));
          if (!desc) break;
          double v = pv(k);
          const float t0 = y + 36, t1 = y + 32 + kDeckKnob - 4;
          const ImVec2 h0 = cv.p(cx - 14, t0 - 5), h1 = cv.p(cx + 14, t1 + 5);
          ImGui::SetCursorScreenPos(h0);
          ImGui::InvisibleButton("##fader", ImVec2(h1.x - h0.x, h1.y - h0.y));
          const bool act = ImGui::IsItemActive(), hov = ImGui::IsItemHovered();
          pui::dragParamTrack(a, t.pid(pk), *desc, v, cv.p(0, t0).y, cv.p(0, t1).y - cv.p(0, t0).y, false);
          const float yv = t1 - (t1 - t0) * static_cast<float>(std::clamp(v, 0.0, 1.0));
          cv.dl->AddRectFilled(cv.p(cx - 3, t0 - 5), cv.p(cx + 3, t1 + 5), cv.c.fieldBg, cv.d(3));
          cv.dl->AddRect(cv.p(cx - 3, t0 - 5), cv.p(cx + 3, t1 + 5), cv.c.fieldBorder, cv.d(3), 0, 1.0f);
          cv.dl->AddRectFilled(cv.p(cx - 2, yv), cv.p(cx + 2, t1 + 4), colHot(), cv.d(2));
          dusk::vgradRect(cv.dl, cv.p(cx - 11, yv - 4.5f), cv.p(cx + 11, yv + 4.5f), hov || act ? theme::mix(cv.c.raisedTop, cv.c.text, 0.1f) : cv.c.raisedTop, cv.c.raisedBot, cv.d(2.5f));
          cv.dl->AddRect(cv.p(cx - 11, yv - 4.5f), cv.p(cx + 11, yv + 4.5f), act || hov ? colHot() : cv.c.raisedBorder, cv.d(2.5f), 0, 1.0f);
          cv.dl->AddLine(cv.p(cx - 6, yv), cv.p(cx + 6, yv), act ? colHot() : cv.c.textHi, cv.d(1.5f));
          deckCaption(cv, cx, ly, pitch, it.label, pct(v), isSel);
          lg::geo("fader", it.label.c_str(), cx - 14, t0 - 5, 28, t1 - t0 + 10);
          break;
        }
        case SkButton: {
          lg::momentaryButton(a, t, cv, pk, cx - 26, y + 40, 52, 30, "Press", colHot(), "a button: 1 while held", it.label.c_str());
          deckCaption(cv, cx, ly, pitch, it.label, pv(k) >= 0.5 ? "On" : "Off", isSel);
          break;
        }
        case SkToggle: {
          const bool on = pv(k) >= 0.5;
          const ImVec2 b0 = cv.p(cx - 26, y + 40), b1 = cv.p(cx + 26, y + 70);
          ImGui::SetCursorScreenPos(b0);
          const bool clicked = ImGui::InvisibleButton("##tg", ImVec2(b1.x - b0.x, b1.y - b0.y));
          if (a11ytree::collecting()) a11ytree::node(a11y::Role::Toggle, it.label), a11ytree::states(on ? a11y::state::Pressed : 0);  // K-475
          const bool hov = ImGui::IsItemHovered();
          pui::devItemHere(t.pid(pk));
          pui::paramMenuItem(a, t.pid(pk));
          if (clicked) a.doc.setParam(t.pid(pk), on ? 0.0 : 1.0, false);
          lg::face(cv, b0, b1, on, hov, colHot());
          lg::faceLabel(cv, b0, b1, on, hov, colHot(), on ? i18n::tr("On") : i18n::tr("Off"));
          if (hov) a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click to switch, right-click for the menu)") : i18n::N_("%s: off   (click to switch, right-click for the menu)"),
                                          {it.label}));
          deckCaption(cv, cx, ly, pitch, it.label, on ? "On" : "Off", isSel);
          lg::geo("btn", it.label.c_str(), cx - 26, y + 40, 52, 30);
          break;
        }
        case SkPadX:
        case SkPadY: {
          const int pxp = it.kind == SkPadX ? pk : -1;
          const int pyp = it.kind == SkPadY ? pk : (pairX ? surfaceParam(k + 1) : -1);
          const float x0 = ccx - cellW * 0.5f + 8, x1 = ccx + cellW * 0.5f - 8;
          const auto wl = dusk::well(cv, x0, y + 32, x1 - x0, kDeckKnob);
          wellGrid(cv, wl.first, wl.second, pairX ? 4 : 2, 2);
          const double vx = pxp >= 0 ? getParam(s, t.pid(pxp)).value_or(0.0) : 0.5, vy = pyp >= 0 ? getParam(s, t.pid(pyp)).value_or(0.0) : 0.5;
          const float in = cv.d(6.0f);  // the dot stays inside the well at the edges
          const ImVec2 dot(wl.first.x + in + static_cast<float>(vx) * (wl.second.x - wl.first.x - 2 * in),
                           wl.second.y - in - static_cast<float>(vy) * (wl.second.y - wl.first.y - 2 * in));
          dusk::glowDot(cv.dl, dot, cv.d(4.5f), colHot(), cv.c.dark);
          {  // K-538 (--dev-input "ptat surface.pad<k> 0"): the dot where it is drawn (at the values the frame began with)
            pui::DevPoints dp;
            dp.x0 = wl.first.x + in, dp.y0 = wl.first.y + in, dp.x1 = wl.second.x - in, dp.y1 = wl.second.y - in;
            dp.pts.assign(1, {vx, vy, 0.0}), dp.at.assign(1, dot);
            pui::devPointsSet("surface.pad" + std::to_string(k), dp);
          }
          // the wheel: Y (a lone X pad: X), Shift + wheel: X on a pad with both
          // K-538: the pad's travel is the dot's span (inset), so a press puts the dot under the pointer and a drag keeps it there
          dusk::graphPad(a, t, "##dpad", ImVec2(wl.first.x + in, wl.first.y + in), ImVec2(wl.second.x - in, wl.second.y - in), pxp, pyp, pyp >= 0 ? pyp : pxp, true,
                         [&]() { return (pxp >= 0 ? fmt("X %.0f%%", vx * 100.0) : std::string()) + (pxp >= 0 && pyp >= 0 ? "  \xC2\xB7  " : "") + (pyp >= 0 ? fmt("Y %.0f%%", vy * 100.0) : std::string()); },
                         nullptr, true, false, pxp >= 0 && pyp >= 0 ? pxp : -1);
          if (a11ytree::collecting()) a11ytree::nodeFor(ImGui::GetID("##dpad"), a11y::Role::Image, it.label.empty() ? i18n::tr("X/Y pad") : it.label);  // K-475: pointer edits
          if (pxp < 0 && pyp >= 0) pui::devItemHere(t.pid(pyp), wl.first, wl.second);
          std::string label = it.label;
          if (pairX) label += fmt(" (Control %.0f", k + 1.0) + fmt(", %.0f)", k + 2.0);
          const std::string value = pairX ? fmt("X %.0f%%", vx * 100.0) + fmt(" \xC2\xB7 Y %.0f%%", vy * 100.0) : pct(pxp >= 0 ? vx : vy);
          deckCaption(cv, ccx, ly, cellW, label, value, isSel);
          lg::geo("pad", label.c_str(), x0, y + 32, x1 - x0, kDeckKnob);
          break;
        }
        default:
          lg::knob(a, t, cv, pk, cx, y + 32, kDeckKnob, it.label.c_str(), pitch, colHot(), [](double v) { return pct(v); }, false, it.label.c_str());
          break;
      }
      ImGui::PopID();
    }
  }
  // Inspector: the selected control's type and name, rows, smoothing.
  {
    const float y = kTop + static_cast<float>(rows) * (kRowH + kG), x = kM;
    const g2::DeckItem& it = items[static_cast<size_t>(sel)];
    const std::string note = fmt("output %.0f", sel + 1.0) + " \xC2\xB7 " + i18n::tr("right-click a knob \xE2\x80\xBA Modulate to link it");
    card(cv, "inspector", x, y, cw, 106, "Selected control", note.c_str(), colPaint());
    rowLabel(cv, x + kIn, y + 32, kCtl, i18n::tr("Type"), cv.c.textDim);
    {
      // K-544 (batch 5): the type is one of six, so one track (six buttons 6 px apart before)
      const float sx = x + 60, sw = cw - 60 - kIn;
      const ImVec2 ta = cv.p(sx, y + 32), tb = cv.p(sx + sw, y + 32 + kCtl);
      dusk::segTrack(cv, ta, tb);
      const float gw = (tb.x - ta.x) / 6.0f;
      for (int i = 0; i < 6; ++i) {
        ImGui::PushID(i + 900);
        ImGui::SetCursorScreenPos(ImVec2(ta.x + gw * static_cast<float>(i), ta.y));
        const bool kindHit = ImGui::InvisibleButton(kKindNames[i], ImVec2(gw, tb.y - ta.y));  // named: scripts click it by name
        a11ytree::node(a11y::Role::Radio, i18n::tr(kKindNames[i]));  // K-475
        a11ytree::states(it.kind == i ? a11y::state::Selected : 0);
        const bool khov = ImGui::IsItemHovered();
        if (khov) a.setHint(i18n::tr("The selected control's type"));
        dusk::segInTrack(cv, ta, tb, 6, i, it.kind == i, khov, ImGui::IsItemActive(), false, colPaint(), i18n::tr(kKindNames[i]), lg::kFBody,
                         "surface::kind");
        if (kindHit && it.kind != i) {
          PluginState ns = st;
          ns.data = g2::deckSetKind(st.data, sel, i);
          setPluginState(a, t, ns, "change control type", 0);
        }
        lg::geo("btn", kKindNames[i], sx + sw / 6.0f * static_cast<float>(i), y + 32, sw / 6.0f, kCtl);
        gsf::live::item(("controlType[#option:" + std::to_string(i) + "]").c_str());  // K-482 H1: the selected control's type cells
        ImGui::PopID();
      }
    }
    const float ry = y + 68;
    rowLabel(cv, x + kIn, ry, kCtl, i18n::tr("Name"), cv.c.textDim);
    {
      NameEdit& ne = deckNames()[t.key()];
      if ((ne.forK != sel || ne.forData != st.data) && !ImGui::IsItemActive()) {
        std::snprintf(ne.buf, sizeof ne.buf, "%s", it.label.c_str());
        ne.forK = sel, ne.forData = st.data;
      }
      const ImVec2 n0 = cv.p(x + 60, ry), n1 = cv.p(x + 230, ry + kCtl);
      cv.dl->AddRectFilled(n0, n1, cv.c.fieldBg, cv.d(4));
      cv.dl->AddRect(n0, n1, cv.c.fieldBorder, cv.d(4), 0, 1.0f);
      ImGui::PushFont(nullptr, cv.font(lg::kFBody));
      ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(cv.c.textHi));
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(cv.d(8), std::max(1.0f, (n1.y - n0.y - ImGui::GetFontSize()) * 0.5f)));
      ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
      ImGui::SetCursorScreenPos(n0);
      ImGui::SetNextItemWidth(n1.x - n0.x);
      const bool done = ImGui::InputText("##ctlname", ne.buf, sizeof ne.buf, ImGuiInputTextFlags_EnterReturnsTrue);
      a11ytree::node(a11y::Role::TextField, i18n::tr("Control name"));  // K-475 A8g
      if ((done || ImGui::IsItemDeactivatedAfterEdit()) && std::string(ne.buf) != it.label) {
        PluginState ns = st;
        ns.data = g2::deckSetLabel(st.data, sel, ne.buf);
        setPluginState(a, t, ns, "rename control", 0);
      }
      if (ImGui::IsItemHovered()) a.setHint("The selected control's name (Enter to keep it)");
      ImGui::PopStyleVar(2);
      ImGui::PopStyleColor(4);
      ImGui::PopFont();
      lg::geo("field", "name", x + 60, ry, 170, kCtl);
    }
    // K-544 (batch 5): the stepper's two buttons and Add / Remove 8 px apart (4 and 6)
    const bool prevHit = lg::button(cv, "##prev", x + 238, ry, 26, kCtl, "\xE2\x80\xB9", false, "Select the previous control"); gsf::live::item("previousControl"); if (prevHit) sel = (sel + count - 1) % count;
    const bool nextHit = lg::button(cv, "##next", x + 272, ry, 26, kCtl, "\xE2\x80\xBA", false, "Select the next control"); gsf::live::item("nextControl"); if (nextHit) sel = (sel + 1) % count;
    {
      const std::string n = fmt("%.0f of 64", static_cast<double>(count));
      lg::text(cv, app().fontMono, lg::kFValue, x + 306, ry + 6, cv.c.textDim, n.c_str());
    }
    if (lg::button(cv, "Add 8", x + 370, ry, 76, kCtl, "Add 8", false, count + 8 <= kSurfaceMax ? "Add a row of eight knobs (up to 64 controls)" : "64 controls is the most") &&
        count + 8 <= kSurfaceMax) {
      PluginState ns = st;
      ns.data = g2::deckAddRow(st.data);
      setPluginState(a, t, ns, "add controls", 0);
    }
    gsf::live::item("addRow");  // K-482 H1
    if (lg::button(cv, "Remove 8", x + 454, ry, 84, kCtl, "Remove 8", false, count > kSurfaceControls ? "Remove the last row of eight" : "16 controls is the fewest") &&
        count > kSurfaceControls) {
      PluginState ns = st;
      ns.data = g2::deckRemoveRow(st.data);
      setPluginState(a, t, ns, "remove controls", 0);
      sel = std::min(sel, count - 9);
    }
    gsf::live::item("removeRow");  // K-482 H1
    lg::valueBar(a, t, cv, SfSmooth, x + 546, ry, cw - 546 - kIn, kCtl, C_("smoothing", "Smooth"), colPaint(), [](double v) { return v <= 0.0011 ? std::string("off") : b21::secText(v); });
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
