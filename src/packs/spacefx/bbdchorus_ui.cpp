// Gridline — "spacefx" pack: Bucket Chorus editor (gl.bbdchorus), 780 x 420 design.
//   title band (wordmark, tagline; the chorus model switch on the right);
//   the delay curve: the left and right delay times over time as the engine's LFO sweeps them (mode table or
//   custom controls), beside the Mode card and the Output card;
//   the Custom card (times, speed or synced period, phases, sync, LFO shape) and the Tone card.
// Controls a mode does not read are veiled (the fixed modes set times, speed and shape; the reference model's
// fixed modes also set feedback, high pass, L/R phase, mix and invert).
// Grid: cards 12 px from the edges and 8 px apart; knob rows 26 px under a card's top, switch rows at +96.
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../../core/KnobMagnet.h"
#include "hb2_row.h"
#include "k401fx_ui.h"
#include "sfx_flcurves.h"
#include "spacefx.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::spacefx {

void editorBbdChorusK401(App& a, const PluginTarget& t, float width);

namespace {

using namespace k401fx;

constexpr float kW = 780.0f, kH = 420.0f;
constexpr const char* kType = "gl.bbdchorus";
constexpr double kTwoPiD = 6.283185307179586;

// B2: the chorus model on the plugin header row.
pui::HeaderParts bbdHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  hb2::Row().choice(a, t, BcModel, i18n::N_("Engine"), i18n::N_("Chorus model: the legacy engine or the reference")).into(p);
  return p;
}
const pui::HeaderPartsReg kBbdHeader(kType, bbdHeader);

}  // namespace

void editorBbdChorusK401(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const bool ref = iv(st, BcModel, 1) == 1;
  const int mode = std::clamp(iv(st, BcMode), 0, 3);
  const bool custom = mode == 3, fixedAll = ref && !custom;
  ImGui::PushID(kType);
  // B2: under the plugin header the model switch is on its row (bbdHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, kType, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? kBand : 0.0f);
  const auto& C = cv.c;
  const ImU32 colL = theme::litRole(theme::role::kGraph), colR = theme::litRole(theme::role::kLfo[2]), colOut = theme::litRole(theme::role::kStamp),
              colTone = theme::litRole(theme::role::kPaint);

  titleBand(a, cv, kType, kW, hdr ? 0 : 200);
  if (!hdr) {
    static const char* kModels[2] = {"Legacy", "Reference"};
    dusk::segSwitch(a, t, cv, BcModel, kW - kPad - 184, 9, 184, kRowH, kModels, 2);
  }

  // ---- delay curve (x 12..468, y 44..270)
  constexpr float gx = kPad, gy = 44, gw = 456, gh = 226;
  {
    const BbdModeSettings m = bbdSettings(st, a.doc.song().tempo);
    const double lr = ref && !custom ? flc::bcFixedMode(mode).lr : pv(st, BcPhaseLR, 0.5f), start = pv(st, BcStartPhase);
    const double span = m.rateHz > 0.01 ? std::clamp(2.0 / m.rateHz, 0.4, 20.0) : 2.0;
    const double lo = std::min(m.minMs, m.maxMs), hi = std::max(m.minMs, m.maxMs);
    const double top = std::max(2.0, std::ceil(hi * 1.15));
    auto [w0, w1] = dusk::well(cv, gx, gy, gw, gh);
    char right[64];
    static const char* kModes[4] = {"I", "II", "I+II", "custom"};
    if (m.rateHz < 1e-9) std::snprintf(right, sizeof right, "mode %s \xC2\xB7 LFO stopped", kModes[mode]);
    else std::snprintf(right, sizeof right, "mode %s \xC2\xB7 %.2f Hz", kModes[mode], m.rateHz);
    heading(cv, gx + 10, gy + 8, gw - 20, "DELAY OVER TIME", right, colL);
    const ImVec2 g0(w0.x + cv.d(40.0f), w0.y + cv.d(26.0f)), g1(w1.x - cv.d(12.0f), w1.y - cv.d(20.0f));
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int i = 0; i <= 4; ++i) {
      const float y = g1.y - (g1.y - g0.y) * static_cast<float>(i) / 4.0f;
      cv.dl->AddLine(ImVec2(g0.x, y), ImVec2(g1.x, y), i == 0 ? C.gridLine : C.gridSub, 1.0f);
      char b[16];
      std::snprintf(b, sizeof b, "%.*f", top < 8 ? 1 : 0, top * i / 4.0);
      cv.dl->AddText(ImVec2(g0.x - cv.d(6.0f) - ui::TextSizeExact(b).x, y - cv.d(5.5f)), C.textDim, b);
    }
    cv.dl->AddText(ImVec2(g0.x + cv.d(4.0f), g0.y + cv.d(2.0f)), C.textDim, "ms");  // the unit, inside the plot under its top line
    for (int i = 0; i <= 4; ++i) {
      const float x = g0.x + (g1.x - g0.x) * static_cast<float>(i) / 4.0f;
      if (i > 0 && i < 4) cv.dl->AddLine(ImVec2(x, g0.y), ImVec2(x, g1.y), C.gridSub, 1.0f);
      char b[16];
      std::snprintf(b, sizeof b, "%.*f s", span < 2 ? 2 : 1, span * i / 4.0);
      const float tw = ui::TextSizeExact(b).x;
      cv.dl->AddText(ImVec2(gl::clampSafe(x - tw * 0.5f, g0.x, g1.x - tw), g1.y + cv.d(4.0f)), C.textDim, b);
    }
    ImGui::PopFont();
    for (int c = 0; c < 2; ++c) {
      std::vector<ImVec2> pts;
      for (int i = 0; i <= 240; ++i) {
        const double ph = start + span * m.rateHz * i / 240.0 + (c ? lr : 0.0);
        double l01;
        if (ref) {
          l01 = m.wave == 0 ? flc::refSine(ph) : flc::refTri(ph);
        } else {
          const double f = ph - std::floor(ph);
          l01 = 0.5 + 0.5 * (m.wave == 1 ? (f < 0.5 ? 4 * f - 1 : 3 - 4 * f) : std::sin(kTwoPiD * f));
        }
        const double d = m.minMs + (m.maxMs - m.minMs) * l01;
        pts.push_back(ImVec2(g0.x + (g1.x - g0.x) * static_cast<float>(i) / 240.0f, g1.y - static_cast<float>(d / top) * (g1.y - g0.y)));
      }
      dusk::glowPoly(cv.dl, pts.data(), static_cast<int>(pts.size()), c ? colR : colL, cv.d(1.8f), C.dark);
    }
    ImGui::PushFont(nullptr, cv.font(9.5f));
    ImVec2 lp(w0.x + cv.d(210.0f), w0.y + cv.d(8.0f));
    lp.x = dusk::legendItem(cv, lp, colL, false, "left", C.textDim);
    dusk::legendItem(cv, lp, colR, false, "right", C.textDim);
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(g0);
    ImGui::InvisibleButton("##curve", ImVec2(g1.x - g0.x, g1.y - g0.y));
    gsf::live::item("delayCurve");
    if (ImGui::IsItemHovered()) {
      char h[128];
      std::snprintf(h, sizeof h, "Delay sweeps %.2f to %.2f ms; the right channel runs %.0f%% of a cycle behind the left", lo, hi, lr * 100.0);
      a.setHint(h);
    }
  }

  // ---- right column: Mode (y 44..110), Output (y 118..270)
  constexpr float rx = gx + gw + kGap, rw = kW - kPad - rx;
  {
    section(cv, rx, 44, rw, 66, "MODE", colL);
    static const char* kModes[4] = {"I", "II", "I+II", "Custom"};
    dusk::segSwitch(a, t, cv, BcMode, rx + 12, 44 + 30, rw - 24, 26, kModes, 4, 11.0f);
  }
  {
    constexpr float oy = 118, oh = 152;
    section(cv, rx, oy, rw, oh, "OUTPUT", colOut);
    knob(a, t, cv, BcGain, cellX(rx + 8, rw - 16, 0, 3), oy + 26, "Gain", colOut, 76);
    knob(a, t, cv, BcHiss, cellX(rx + 8, rw - 16, 1, 3), oy + 26, ref ? "Noise" : "Hiss", colOut, 76);
    ImGui::BeginDisabled(fixedAll);
    knob(a, t, cv, BcMix, cellX(rx + 8, rw - 16, 2, 3), oy + 26, "Mix", colOut, 76);
    ImGui::EndDisabled();
    if (fixedAll) veil(cv, cellX(rx + 8, rw - 16, 2, 3) - 38, oy + 24, 76, 60, "");
    const float hw = (rw - 24 - kGap) * 0.5f;
    dusk::togglePill(a, t, cv, BcMonoIn, rx + 12, oy + 96, hw, kRowH, "Mono in");
    ImGui::BeginDisabled(fixedAll);
    dusk::togglePill(a, t, cv, BcInvertWet, rx + 12 + hw + kGap, oy + 96, hw, kRowH, "Invert wet");
    ImGui::EndDisabled();
    dusk::togglePill(a, t, cv, BcNoiseGate, rx + 12, oy + 124, rw - 24, kRowH, ref ? "Noise gate" : "Hiss gate");
    if (fixedAll) veil(cv, rx + 12 + hw + kGap, oy + 96, hw, kRowH, "");
  }

  // ---- Custom card (x 12..468, y 278..408)
  {
    constexpr float cy = 278, ch = 130;
    section(cv, gx, cy, gw, ch, "CUSTOM", colL, custom ? nullptr : "set by the mode");
    const bool sync = bv(st, BcSync);
    const float kx = gx + 8, kw = gw - 16;
    ImGui::BeginDisabled(!custom);
    knob(a, t, cv, BcTime1, cellX(kx, kw, 0, 5), cy + 26, "Time 1", colL, 84, [](double v) { return ms(v); });
    knob(a, t, cv, BcTime2, cellX(kx, kw, 1, 5), cy + 26, "Time 2", colL, 84, [](double v) { return ms(v); });
    if (!sync) {
      knob(a, t, cv, BcRate, cellX(kx, kw, 2, 5), cy + 26, "Speed", colL, 84,
           [](double v) { return v <= 0 ? std::string("stopped") : hz(v); });
    } else if (ref) {
      pui::nextMagnets(magnet::syncDivisions(1, 6144));
      knob(a, t, cv, BcSyncTicks, cellX(kx, kw, 2, 5), cy + 26, "Period", colL, 84, [](double v) {
        char b[24];
        const double beats = std::max(1.0, v) / 192.0;
        std::snprintf(b, sizeof b, beats >= 4 && std::fmod(beats, 4.0) == 0 ? "%.0f bar" : "%.3g beat", beats >= 4 && std::fmod(beats, 4.0) == 0 ? beats / 4 : beats);
        return std::string(b);
      });
    } else {
      comboCell(a, t, cv, BcSyncRate, cellX(kx, kw, 2, 5), cy + 26, 80, "Speed");
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(fixedAll);
    knob(a, t, cv, BcPhaseLR, cellX(kx, kw, 3, 5), cy + 26, "L/R phase", colL, 84,
         [](double v) { char b[16]; std::snprintf(b, sizeof b, "%.0f\xC2\xB0", v * 360.0); return std::string(b); });
    ImGui::EndDisabled();
    knob(a, t, cv, BcStartPhase, cellX(kx, kw, 4, 5), cy + 26, C_("start position", "Start"), colL, 84,
         [](double v) { char b[16]; std::snprintf(b, sizeof b, "%.0f\xC2\xB0", v * 360.0); return std::string(b); });
    // switches row
    const float sw = (gw - 24 - kGap) * 0.5f;
    ImGui::BeginDisabled(!custom);
    dusk::togglePill(a, t, cv, BcSync, gx + 12, cy + 96, sw, kRowH, "Tempo sync");
    static const char* kWaves[2] = {"Sine", "Triangle"};
    dusk::segSwitch(a, t, cv, BcWave, gx + 12 + sw + kGap, cy + 96, sw, kRowH, kWaves, 2);
    ImGui::EndDisabled();
    if (!custom) {
      veil(cv, kx, cy + 24, kw * 3.0f / 5.0f, 60, "");
      veil(cv, gx + 12, cy + 96, gw - 24, kRowH, "");
      if (fixedAll) veil(cv, cellX(kx, kw, 3, 5) - kw / 10.0f, cy + 24, kw / 5.0f, 60, "");
    }
  }

  // ---- Tone card (x 476..768, y 278..408)
  {
    constexpr float ty = 278, th = 130;
    section(cv, rx, ty, rw, th, "TONE", colTone, fixedAll ? "set by the mode" : nullptr);
    ImGui::BeginDisabled(fixedAll);
    knob(a, t, cv, BcFeedback, cellX(rx + 8, rw - 16, 0, 2), ty + 26, "Feedback", colTone, 96);
    knob(a, t, cv, BcHighPass, cellX(rx + 8, rw - 16, 1, 2), ty + 26, "High pass", colTone, 96);
    ImGui::EndDisabled();
    if (fixedAll) veil(cv, rx + 8, ty + 24, rw - 16, 60, "");
    char b[96];
    if (fixedAll) std::snprintf(b, sizeof b, "%s", "Mode sets: no feedback, 0.5 Hz high pass, 50% mix");
    else std::snprintf(b, sizeof b, "%s", ref ? "Custom mode: every control is live" : "Feedback and high pass act in every mode");
    tag(cv, rx + rw * 0.5f, ty + 102, b, C.textDim, 0);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::spacefx
