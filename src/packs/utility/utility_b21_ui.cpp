// Gridline — "utility" pack: the round 21 editors of Mute (gl.mute, Option A) and Stereo Matrix
// (gl.stereomatrix, Option C).
//
// Mute, 580 x 250: title band; the status display (click mutes or opens; the side it acts on and the fade
// under the word); Mute, Side and Fade cells (a dial beside its button, menu or value bar) on one row.
//
// Stereo Matrix, 600 x 404: title band; Matrix card with the four gain faders (R > L, L > L, R > R, L > R; the
// value is the gain the state's engine plays: the reference engine's law sign(x) (3^|x| - 1) / 2, the legacy
// engine's straight gain); Image card: a test figure (left = sin t, right = sin 2t / 2) drawn through those four
// gains as a mid / side picture (mid up), the input figure faint under it; Effects card: Pre / Post, the
// difference route, Delay and Dephase (bound to the engine's own controls) and the Engine switch.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../../app/EngineSwitch.h"
#include "../models/b21_ui.h"
#include "../dynamics/hb2_parts.h"
#include "utility.h"

namespace gl::packs::utility {

void editorMuteB21(App& a, const PluginTarget& t, float width);
void editorStereoMatrixB21(App& a, const PluginTarget& t, float width);

namespace {

using dusk::Canvas;
namespace lg = dusk::lg;
namespace b21 = models::b21;

float pv(const PluginState& st, int k, float d) { return k401fx::pv(st, k, d); }

}  // namespace

// ===================================================================== Mute
void editorMuteB21(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  constexpr float kW = 580, kH = 250, kM = 14, kG = 10;
  constexpr const char* kType = "gl.mute";
  ImGui::PushID(kType);
  const Canvas cv = dusk::begin(width, kW, kH, pui::headerDrawn(t) ? 40.0f : -1.0f);  // B2: the band carries only the name
  lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 fam = k401fx::familyColour(kType);
  const ImU32 sideCol = theme::litRole(theme::role::kSlice), fadeCol = theme::litRole(theme::role::kGraph);
  k401fx::titleBand(a, cv, kType, kW);
  const bool muted = pv(st, MuMute, 0) >= 0.5f;
  const int side = std::clamp(static_cast<int>(std::lround(pv(st, MuSide, 0))), 0, 2);
  const double fade = std::max(0.0005, static_cast<double>(pv(st, MuFade, 0.005f)));

  // ---- status display (click: mute / open)
  {
    lg::card(cv, "status", kM, 48, kW - 2 * kM, 104);
    const float x0 = kM + 12, y0 = 60, w = kW - 2 * kM - 24, h = 80;
    auto [w0, w1] = dusk::well(cv, x0, y0, w, h);
    ImGui::SetCursorScreenPos(w0);
    const ParamId pid = t.pid(MuMute);
    if (ImGui::InvisibleButton("status##mute", ImVec2(std::max(1.0f, w1.x - w0.x), std::max(1.0f, w1.y - w0.y)))) a.doc.setParam(pid, muted ? 0.0 : 1.0, false);
    const bool hov = ImGui::IsItemHovered();
    pui::paramContextMenu(a, pid, w0, w1);
    pui::nameParamChild(pid, "status");  // GSF: the status display (a click mutes or opens): params/mute/status
    if (muted) cv.dl->AddRectFilled(w0, w1, theme::withAlpha(C.danger, C.dark ? 0.14f : 0.10f), cv.d(4.0f));
    if (hov || muted) cv.dl->AddRect(w0, w1, muted ? C.danger : C.onBorder, cv.d(4.0f), 0, muted ? 1.5f : 1.0f);
    const float cy = (w0.y + w1.y) * 0.5f;
    ui::drawIcon(cv.dl, ui::Icon::Mute, ImVec2(w0.x + cv.d(44.0f), cy), cv.d(26.0f), muted ? C.danger : C.textDim);
    static const char* sides[3] = {"Both sides", "Left side", "Right side"};
    const char* word = muted ? i18n::tr("Muted") : i18n::tr("Open");
    ImGui::PushFont(app().fontBold, cv.font(22.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(22.0f), ImVec2(w0.x, cy - cv.d(26.0f)), ImVec2(w1.x, cy + cv.d(4.0f)), muted ? C.danger : C.textHi, word);
    ImGui::PopFont();
    const std::string sub = std::string(i18n::tr(sides[side])) + "  \xC2\xB7  " + b21::secText(fade) + " " + i18n::tr("fade");
    ImGui::PushFont(app().fontMono, cv.font(10.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(10.0f), ImVec2(w0.x, cy + cv.d(8.0f)), ImVec2(w1.x, cy + cv.d(24.0f)), C.textDim, sub.c_str());
    ImGui::PopFont();
    if (hov) a.setHint(std::string(i18n::tr(muted ? "Muted" : "Open")) + ": " + i18n::tr("click to switch (fades without a click)"));
  }

  // ---- three cells
  const float cw = (kW - 2 * kM - 2 * kG) / 3.0f, cy = 162, ch = 74;
  struct Cell {
    const char* title;
    ImU32 col;
  } cells[3] = {{"Mute", fam}, {"Side", sideCol}, {"Fade", fadeCol}};
  for (int i = 0; i < 3; ++i) {
    const float x = kM + (cw + kG) * static_cast<float>(i);
    lg::card(cv, cells[i].title, x, cy, cw, ch);
    const float kx = x + 12 + b21::kKnob * 0.5f, ky = cy + (ch - b21::kKnob) * 0.5f;
    const int prm = i == 0 ? MuMute : i == 1 ? MuSide : MuFade;
    const float fx = x + 12 + b21::kKnob + 12, fw = x + cw - 12 - fx;
    ImGui::PushFont(app().fontBold, cv.font(lg::kFCap));
    cv.dl->AddText(cv.p(i == 0 ? x + 12 : fx, cy + 12), C.textDim, lg::upper(i18n::tr(cells[i].title)).c_str());  // (K-518: Mute has no dial)
    ImGui::PopFont();
    const float ry = cy + ch - 12 - lg::kCtl;
    // The dial and its button, menu or bar (the scripted tests point at the last one drawn of a parameter: Mute's
    // button, Side's and Fade's dials).
    auto dial = [&] { lg::knob(a, t, cv, prm, kx, ky, b21::kKnob, "", b21::kKnob, cells[i].col, [](double) { return std::string(); }); pui::nameParamChild(t.pid(prm), "dial"); };  // GSF: the dial beside the cell's button, list or bar
    // K-518 (user approved 2026-12-11): one control a parameter. Mute is an on/off: its button alone, across the cell (no dial for a
    // switch); Fade's dial with its value read only beside it (the bar was a second control for it).
    if (i == 0) lg::toggle(a, t, cv, MuMute, x + 12, ry, cw - 24, lg::kCtl, muted ? "Muted" : "Open", C.danger);
    else if (i == 1) lg::combo(a, t, cv, MuSide, fx, ry, fw, lg::kCtl, nullptr), dial();
    else {
      const std::string fv = b21::secText(fade);
      lg::field(cv, "##fadevalue", fx, ry, fw, lg::kCtl, fv.c_str(), false, C.text, nullptr, lg::kFValue);
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Label, i18n::tr("Fade"), fv);  // K-475 A8c: the fade's value, read only
      pui::nameParamChild(t.pid(prm), "value");  // K-482 H1: params/fade/value (read only)
      dial();
    }
  }
  hb2::traceCanvas(a, t, cv);
  dusk::end(cv);
  ImGui::PopID();
}

// ===================================================================== Stereo Matrix
void editorStereoMatrixB21(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  constexpr float kW = 600, kH = 404, kM = 14, kG = 10;
  constexpr const char* kType = "gl.stereomatrix";
  ImGui::PushID(kType);
  const Canvas cv = dusk::begin(width, kW, kH, pui::headerDrawn(t) ? 40.0f : -1.0f);  // B2: the band carries only the name
  lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 fam = k401fx::familyColour(kType);
  const ImU32 leftCol = theme::litRole(theme::role::kGraph), rightCol = theme::litRole(theme::role::kDraw);
  const ImU32 fxCol = theme::litRole(theme::role::kSlice);
  k401fx::titleBand(a, cv, kType, kW);
  const bool ref = pv(st, SmClassic, 1) >= 0.5f;
  auto gainOf = [ref](double x) { return ref ? (x < 0 ? -1.0 : 1.0) * (std::pow(3.0, std::fabs(x)) - 1.0) * 0.5 : x; };
  auto gainText = [gainOf](double x) {
    const double g = gainOf(x);
    if (std::fabs(g) < 1e-4) return std::string("off");
    return b21::fmt("%+.1f dB", 20.0 * std::log10(std::fabs(g))) + (g < 0 ? " inv" : "");
  };

  // ---- Matrix: four faders
  const float mx = kM, my = 48, mw = 268, mh = kH - kM - my;
  lg::card(cv, "matrix", mx, my, mw, mh, "Matrix", fam);
  struct F {
    int param;
    const char* label;
    ImU32 col;
  } const fs[4] = {{SmRL, "R > L", rightCol}, {SmLL, "L > L", leftCol}, {SmRR, "R > R", rightCol}, {SmLR, "L > R", leftCol}};
  const float fw = (mw - 24) / 4.0f;
  for (int i = 0; i < 4; ++i)
    lg::levelFader(a, t, cv, fs[i].param, mx + 12 + fw * static_cast<float>(i), my + lg::kTitleH + 4, fw, mh - lg::kTitleH - 16, fs[i].label, fs[i].col, gainText);

  // ---- Image
  const float ix = mx + mw + kG, iy = 48, iw = kW - kM - ix, ih = 196;
  lg::card(cv, "image", ix, iy, iw, ih, "Image", fam, "test figure");
  {
    auto [w0, w1] = dusk::well(cv, ix + 12, iy + lg::kTitleH, iw - 24, ih - lg::kTitleH - 12);
    const ImVec2 c((w0.x + w1.x) * 0.5f, (w0.y + w1.y) * 0.5f);
    const float r = std::min(w1.x - w0.x, w1.y - w0.y) * 0.5f - cv.d(10.0f);
    cv.dl->AddCircle(c, r, C.gridLine, 48, 1.0f);
    cv.dl->AddLine(ImVec2(c.x - r * 0.7071f, c.y - r * 0.7071f), ImVec2(c.x + r * 0.7071f, c.y + r * 0.7071f), C.gridSub, 1.0f);
    cv.dl->AddLine(ImVec2(c.x + r * 0.7071f, c.y - r * 0.7071f), ImVec2(c.x - r * 0.7071f, c.y + r * 0.7071f), C.gridSub, 1.0f);
    cv.dl->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r), C.gridSub, 1.0f);
    b21::axisText(cv, ImVec2(c.x - r * 0.7071f - cv.d(10.0f), c.y - r * 0.7071f - cv.d(12.0f)), "L", 0);
    b21::axisText(cv, ImVec2(c.x + r * 0.7071f + cv.d(10.0f), c.y - r * 0.7071f - cv.d(12.0f)), "R", 0);
    const double g[4] = {gainOf(pv(st, SmLL, 1)), gainOf(pv(st, SmRL, 0)), gainOf(pv(st, SmLR, 0)), gainOf(pv(st, SmRR, 1))};
    constexpr int N = 240;
    constexpr double kTau = 6.283185307179586;
    // Scale: the input figure fills 60 % of the circle; outputs louder than that are scaled down with it.
    double peak = 1e-9;
    std::vector<ImVec2> in(N + 1), out(N + 1);
    std::vector<double> sx(N + 1), sy(N + 1);
    for (int i = 0; i <= N; ++i) {
      const double tt = kTau * i / N, l = std::sin(tt), rr = 0.5 * std::sin(2.0 * tt);
      const double ol = g[0] * l + g[1] * rr, orr = g[2] * l + g[3] * rr;
      sx[static_cast<size_t>(i)] = (orr - ol) * 0.7071, sy[static_cast<size_t>(i)] = (ol + orr) * 0.7071;
      peak = std::max({peak, std::fabs(sx[static_cast<size_t>(i)]), std::fabs(sy[static_cast<size_t>(i)])});
      in[static_cast<size_t>(i)] = ImVec2(static_cast<float>((rr - l) * 0.7071), static_cast<float>((l + rr) * 0.7071));
    }
    const double scale = static_cast<double>(r) * 0.6 / std::max(1.0, peak);
    for (int i = 0; i <= N; ++i) {
      const size_t k = static_cast<size_t>(i);
      in[k] = ImVec2(c.x + in[k].x * static_cast<float>(scale), c.y - in[k].y * static_cast<float>(scale));
      out[k] = ImVec2(c.x + static_cast<float>(sx[k] * scale), c.y - static_cast<float>(sy[k] * scale));
    }
    cv.dl->AddPolyline(in.data(), N + 1, theme::withAlpha(C.textDim, 0.35f), 0, cv.d(1.0f));
    dusk::glowPoly(cv.dl, out.data(), N + 1, fam, cv.d(1.9f), C.dark);
    if (peak > 1.0) {
      const std::string sc = b21::fmt("x%.2f", 1.0 / peak);
      b21::axisText(cv, ImVec2(w1.x - cv.d(8.0f), w1.y - cv.d(16.0f)), sc.c_str(), 1);
    }
    b21::hintOver(a, cv, ix + 12, iy + lg::kTitleH, iw - 24, ih - lg::kTitleH - 12,
                  "A test figure (left = sine, right = half a sine at twice the rate) through the four gains: mid up, side across; faint: the input");
  }

  // ---- Effects
  const float ey = iy + ih + kG, eh = kH - kM - ey;
  lg::card(cv, "effects", ix, ey, iw, eh, "Effects", fxCol);
  {
    const float x0 = ix + 12, w = iw - 24, half = (w - 8) * 0.5f;
    const float r1 = ey + lg::kTitleH, r2 = r1 + lg::kCtl + 8, r3 = r2 + lg::kCtl + 8;
    static const char* pos[2] = {"Pre", "Post"};
    lg::seg(a, t, cv, SmFxPos, x0, r1, half, lg::kCtl, pos, 2, false, fxCol, false, "fxpos");
    lg::routeField(a, t, cv, SmDiffTo, x0 + half + 8, r1, half, lg::kCtl, "Diff", [](int v) { return v <= 0 ? std::string("off") : b21::fmt("route %.0f", v); },
                 0, 17, "the difference (input minus output) to this route of the track");
    auto delayFmt = [ref](double v) {
      if (ref) {
        const double ms = (std::pow(1001.0, std::fabs(v)) - 1.0) * 0.5;
        return std::fabs(v) < 1e-6 ? std::string("0 ms") : b21::fmt("%.1f ms ", ms) + (v < 0 ? "L" : "R");
      }
      return std::fabs(v) < 1e-6 ? std::string("0 ms") : b21::fmt("%.1f ms ", std::fabs(v)) + (v < 0 ? "L" : "R");
    };
    auto dephFmt = [ref](double v) {
      if (std::fabs(v) < 1e-4) return std::string("off");
      const double hz = ref ? (std::pow(5001.0, 1.0 - std::fabs(v)) - 1.0) * 4.398 + 10.0 : 20000.0 * std::pow(0.002, std::fabs(v));
      return b21::hzText(hz) + (v < 0 ? " L" : " R");
    };
    lg::valueBar(a, t, cv, ref ? SmDelayK : SmDelay, x0, r2, half, lg::kCtl, "Delay", fxCol, delayFmt);
    lg::valueBar(a, t, cv, ref ? SmDephaseK : SmDephase, x0 + half + 8, r2, half, lg::kCtl, "Dephase", fxCol, dephFmt);
    // K-518 (user approved 2026-12-10): the one engine switch look (the caption inside the card, the pair after it)
    gl::modEngineSwitch(a, t, cv, SmClassic, x0 + 60, r3, w - 60, lg::kCtl, ref, "Reference engine", "Legacy engine");
  }
  hb2::traceCanvas(a, t, cv);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::utility
