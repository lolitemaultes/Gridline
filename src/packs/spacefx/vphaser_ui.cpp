// Gridline — "spacefx" pack: Retro Phaser editor (gl.vphaser), 820 x 360 design, three pages.
//   title band (wordmark, tagline; the engine (reference model) and the phaser model on the right);
//   page tabs: Phaser, LFO, Colour & echo; every page has one graph well on top and one row of cards under it:
//     Phaser: the response at five points of the sweep (or at the manual position); Sweep, Feedback, Output.
//     LFO: the sweep frequency over time for both channels; LFO (and the reference model's speed range).
//     Colour & echo: the colour shelf and the echo tone; Colour, Echo.
// Every curve comes from the engine's own laws (sfx_mod.h, sfx_vintage.h); nothing moves with the clock.
// Grid: cards 12 px from the edges and 8 px apart; knob rows 26 px under a card's top, switch rows at +86.
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "../../core/KnobMagnet.h"
#include "../../core/TimeKnob.h"
#include "../../engine/Dsp.h"
#include "hb2_row.h"
#include "k401fx_ui.h"
#include "sfx_flcurves.h"
#include "spacefx.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::spacefx {

void editorPhaserK401(App& a, const PluginTarget& t, float width);

namespace {

using namespace k401fx;

constexpr float kW = 820.0f, kH = 360.0f;
constexpr const char* kType = "gl.vphaser";
constexpr double kPiD = 3.14159265358979323846;
constexpr float kGy = 78, kGh = 150, kCy = 236, kCh = 112;

// Sweep frequency of channel c at time tm seconds after the LFO's start (the engines' laws).
double freqAt(const PluginState& st, double tm, double tempo, int c) {
  if (bv(st, VpManual)) return pv(st, VpManualFreq, 700);
  const bool ref = iv(st, VpModel, 1) == 1;
  const double fa = pv(st, VpFreqMin, 180), fb = pv(st, VpFreqMax, 2800);
  const double lo = std::max(0.5, std::min(fa, fb)), hi = std::max(0.5, std::max(fa, fb));
  const double ph0 = pv(st, VpStartPhase) + (c ? pv(st, VpPhaseLR, 0.25f) : 0.0);
  if (!ref) {
    double rate = pv(st, VpRate, 0.35f);
    if (bv(st, VpSync)) rate = tempo / 60.0 / kLfoSyncBeats[std::clamp(iv(st, VpSyncRate, 6), 0, 8)];
    const double v = phaserLfo(iv(st, VpWave), tm * rate + ph0, pv(st, VpTension, 0.5f));
    return pv(st, VpFreqMin, 180) * std::pow(std::max(1.0, static_cast<double>(pv(st, VpFreqMax, 2800)) / std::max(1.0f, pv(st, VpFreqMin, 180))), v);
  }
  const double ra = pv(st, VpRateLo, 0.025f), rb = pv(st, VpRateHi, 150);
  const double rlo = std::max(1e-4, std::min(ra, rb)), rhi = std::max(1e-4, std::max(ra, rb));
  double rate = gl::clampSafe<double>(pv(st, VpRate, 0.35f), rlo, rhi);
  const double spd = rhi > rlo * 1.000001 ? std::clamp(std::log(rate / rlo) / std::log(rhi / rlo), 0.0, 1.0) : 0.0;
  if (bv(st, VpSync)) rate = tempo / 60.0 / (std::max(1.0f, pv(st, VpSyncTicks, 192)) / 192.0);
  const double ph = tm * rate + ph0;
  const int wave = iv(st, VpWave);
  const double v = wave == 0 ? flc::refSine(ph) : wave == 1 ? flc::refTri(ph) : phaserLfo(wave, ph, 0.5);
  const double y = flc::vpBend(v, flc::vpTensionK(pv(st, VpTension, 0.5f)));
  return lo * std::pow(2.0, std::log2(hi / lo) * flc::vpSweepPos(y, spd, pv(st, VpDepthScale, 1), pv(st, VpDepthPull)));
}

double lfoRate(const PluginState& st, double tempo) {
  const bool ref = iv(st, VpModel, 1) == 1;
  if (bv(st, VpSync))
    return ref ? tempo / 60.0 / (std::max(1.0f, pv(st, VpSyncTicks, 192)) / 192.0) : tempo / 60.0 / kLfoSyncBeats[std::clamp(iv(st, VpSyncRate, 6), 0, 8)];
  double rate = pv(st, VpRate, 0.35f);
  if (ref) {
    const double ra = pv(st, VpRateLo, 0.025f), rb = pv(st, VpRateHi, 150);
    rate = gl::clampSafe(rate, std::max(1e-4, std::min(ra, rb)), std::max(1e-4, std::max(ra, rb)));
  }
  return rate;
}

// Response of the phaser (dB) at frequency hz with the sweep at f (the old editor's model of the chain).
double responseDb(const PluginState& st, double f, double hz, dsp::Biquad& color) {
  const bool ref = iv(st, VpModel, 1) == 1;
  const double sr = 48000;
  const int stages = ref ? 4 : kPhaserStages[std::clamp(iv(st, VpStages), 0, 4)];
  const double fb = pv(st, VpFeedback, 0.35f) * (bv(st, VpInvertFb) ? -1 : 1), mix = pv(st, VpMix, 0.5f);
  const double tn = std::tan(kPiD * gl::clampSafe(f, 10.0, sr * 0.45) / sr), ac = (tn - 1) / (tn + 1);
  const double w = 2 * kPiD * hz / sr;
  const std::complex<double> z1 = std::polar(1.0, -w);
  const std::complex<double> A = std::pow((ac + z1) / (1.0 + ac * z1), stages);
  const std::complex<double> H = A / (1.0 - fb * A * z1);
  const double mag = ref ? std::abs((1.0 - mix) + mix * H) * color.magnitude(hz, sr) : std::abs((1.0 - mix) + mix * H * color.magnitude(hz, sr));
  return dsp::gainToDb(mag);
}

std::string ticksText(double v) {
  char b[24];
  const double beats = std::max(1.0, v) / 192.0;
  if (beats >= 4 && std::fmod(beats, 4.0) == 0) std::snprintf(b, sizeof b, "%.0f bar", beats / 4);
  else std::snprintf(b, sizeof b, "%.3g beat", beats);
  return b;
}

// B2: the engine (reference model) and the phaser model on the plugin header row, the pages in its strip.
const char* const kPageNames[3] = {"Phaser", "LFO", "Colour & echo"};
pui::HeaderParts phaserHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  const PluginState* sp = t.state(a.doc.song());
  hb2::Row r;
  if (sp && iv(*sp, VpModel, 1) == 1) r.choice(a, t, VpEngine, i18n::N_("Engine"), i18n::N_("Engine: classic or analog stages"));
  r.choice(a, t, VpModel, i18n::N_("Model"), i18n::N_("Phaser model: the legacy engine or the reference")).into(p);
  p.pages.assign(kPageNames, kPageNames + 3);
  return p;
}
const pui::HeaderPartsReg kPhaserHeader(kType, phaserHeader);

}  // namespace

void editorPhaserK401(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const bool ref = iv(st, VpModel, 1) == 1, manual = bv(st, VpManual);
  const double tempo = std::max(1.0, a.doc.song().tempo);
  int& page = pui::editorPage(t);  // per person view state, shared with the header's page tabs
  ImGui::PushID(kType);
  // B2: under the plugin header the switches are on its row and the pages in its strip (phaserHeader): the band
  // and the page row are left out. Drawn alone (a device chain card) the editor keeps both.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, kType, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? kGy - 4 : 0.0f);
  const auto& C = cv.c;
  const ImU32 col = theme::litRole(theme::role::kGraph), colLfo = theme::litRole(theme::role::kLfo[1]), colOut = theme::litRole(theme::role::kStamp),
              colTone = theme::litRole(theme::role::kPaint), colEcho = theme::litRole(theme::role::kLfo[3]);

  // ---- title band: engine (reference model) and phaser model
  titleBand(a, cv, kType, kW, hdr ? 0 : ref ? 420 : 200);
  if (!hdr) {
    static const char* kModels[2] = {"Legacy", "Reference"};
    dusk::segSwitch(a, t, cv, VpModel, kW - kPad - 184, 9, 184, kRowH, kModels, 2);
    if (ref) {
      static const char* kEngines[2] = {"Classic", "Analog"};
      dusk::segSwitch(a, t, cv, VpEngine, kW - kPad - 184 - kGap - 160, 9, 160, kRowH, kEngines, 2);
      tag(cv, kW - kPad - 184 - kGap - 160 - 8, 15, "ENGINE", C.textDim, 1, true);
    }
  }
  page = std::clamp(page, 0, 2);
  if (!hdr) pageTabs(a, cv, "pages", kPageNames, 3, page, kPad, 44, col);

  auto [w0, w1] = dusk::well(cv, kPad, kGy, kW - 2 * kPad, kGh);
  const ImVec2 g0(w0.x + cv.d(36.0f), w0.y + cv.d(24.0f)), g1(w1.x - cv.d(12.0f), w1.y - cv.d(18.0f));
  auto freqAxis = [&]() {
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (double hzv : {50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0}) {
      const float x = hzX(hzv, g0.x, g1.x);
      const bool major = hzv == 100.0 || hzv == 1000.0 || hzv == 10000.0;
      cv.dl->AddLine(ImVec2(x, g0.y), ImVec2(x, g1.y), major ? C.gridLine : C.gridSub, 1.0f);
      if (major) {
        const char* s = hzv < 1000 ? "100" : hzv < 10000 ? "1k" : "10k";
        cv.dl->AddText(ImVec2(x - ui::TextSizeExact(s).x * 0.5f, g1.y + cv.d(3.0f)), C.textDim, s);
      }
    }
    ImGui::PopFont();
  };
  auto dbAxis = [&](double range) {
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int i = -1; i <= 1; ++i) {
      const float y = (g0.y + g1.y) * 0.5f - static_cast<float>(i) * (g1.y - g0.y) * 0.5f;
      cv.dl->AddLine(ImVec2(g0.x, y), ImVec2(g1.x, y), i == 0 ? C.gridLine : C.gridSub, 1.0f);
      char b[16];
      std::snprintf(b, sizeof b, "%+.0f", range * i);
      if (i == 0) std::snprintf(b, sizeof b, "0");
      cv.dl->AddText(ImVec2(g0.x - cv.d(6.0f) - ui::TextSizeExact(b).x, y - cv.d(5.5f)), C.textDim, b);
    }
    ImGui::PopFont();
  };
  auto dbY = [&](double db, double range) {
    return (g0.y + g1.y) * 0.5f - static_cast<float>(std::clamp(db / range, -1.0, 1.0)) * (g1.y - g0.y) * 0.5f;
  };
  ImGui::SetCursorScreenPos(g0);
  ImGui::InvisibleButton("##graph", ImVec2(g1.x - g0.x, g1.y - g0.y));
  gsf::live::item("responseGraph");
  const bool graphHov = ImGui::IsItemHovered();

  if (page == 0) {
    // ---- response: five points of the sweep (or the manual position)
    char right[64];
    std::snprintf(right, sizeof right, "%d stages \xC2\xB7 fb %.0f%%", ref ? 4 : kPhaserStages[std::clamp(iv(st, VpStages), 0, 4)],
                  pv(st, VpFeedback, 0.35f) * 100.0 * (bv(st, VpInvertFb) ? -1 : 1));
    heading(cv, kPad + 10, kGy + 8, kW - 2 * kPad - 20, manual ? "RESPONSE \xC2\xB7 AT THE MANUAL POSITION" : "RESPONSE \xC2\xB7 ACROSS THE SWEEP, LOW TO HIGH",
            right, col);
    freqAxis();
    dbAxis(24);
    dsp::Biquad color;
    color.set(dsp::Biquad::LowShelf, 48000, pv(st, VpColorFreq, 200), ref ? 0.5 : 0.7, pv(st, VpColorGain));
    const double fa = pv(st, VpFreqMin, 180), fb = pv(st, VpFreqMax, 2800);
    const double lo = std::max(0.5, std::min(fa, fb)), hi = std::max(0.5, std::max(fa, fb));
    if (!manual) cv.dl->AddRectFilled(ImVec2(hzX(lo, g0.x, g1.x), g0.y), ImVec2(hzX(hi, g0.x, g1.x), g1.y), theme::withAlpha(col, 0.07f));
    const int nPos = manual ? 1 : 5;
    for (int k = 0; k < nPos; ++k) {
      const double f = manual ? pv(st, VpManualFreq, 700) : lo * std::pow(hi / lo, nPos > 1 ? k / static_cast<double>(nPos - 1) : 0.0);
      std::vector<ImVec2> pts;
      for (int i = 0; i <= 220; ++i) {
        const float x = g0.x + (g1.x - g0.x) * static_cast<float>(i) / 220.0f;
        pts.push_back(ImVec2(x, dbY(responseDb(st, f, xHz(x, g0.x, g1.x), color), 24)));
      }
      const bool edge = manual || k == 0 || k == nPos - 1;
      if (edge) {
        dusk::fillUnder(cv.dl, pts.data(), static_cast<int>(pts.size()), g1.y, col, 0.14f, 0.0f);
        dusk::glowPoly(cv.dl, pts.data(), static_cast<int>(pts.size()), col, cv.d(1.6f), C.dark);
      } else {
        cv.dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), theme::withAlpha(col, 0.4f), 0, cv.d(1.0f));
      }
    }
    if (graphHov) a.setHint(manual ? "Response with the notches held at the manual frequency" : "Response at five points of the sweep: the shaded span is where the notches travel");

    // ---- Sweep card
    constexpr float sx = kPad, sw = 384;
    section(cv, sx, kCy, sw, kCh, "SWEEP", col);
    {
      // Legacy: the Stages switch at the card's usual inset, the three knobs evenly in the room beside it
      constexpr float stagesW = 120;
      const float kx = ref ? sx + 8 : sx + 12 + stagesW + 8, kw = sx + sw - 8 - kx, cw = std::min(84.0f, kw / 3);
      if (!ref) {
        static const char* kSt[5] = {"4", "6", "8", "10", "12"};
        segCell(a, t, cv, VpStages, sx + 12 + stagesW * 0.5f, kCy + 26, stagesW, "Stages", kSt, 5);
      }
      ImGui::BeginDisabled(manual);
      knob(a, t, cv, VpFreqMin, cellX(kx, kw, 0, 3), kCy + 26, "Min", col, cw, hz);
      knob(a, t, cv, VpFreqMax, cellX(kx, kw, 1, 3), kCy + 26, "Max", col, cw, hz);
      ImGui::EndDisabled();
      if (manual) veil(cv, kx, kCy + 24, kw / 3 * 2, 60, "");
      ImGui::BeginDisabled(!manual);
      knob(a, t, cv, VpManualFreq, cellX(kx, kw, 2, 3), kCy + 26, "Manual", col, cw, hz);
      ImGui::EndDisabled();
      if (!manual) veil(cv, kx + kw / 3 * 2, kCy + 24, kw / 3, 60, "");
      const float pw = (sw - 24 - kGap) * 0.5f;
      dusk::togglePill(a, t, cv, VpManual, sx + 12, kCy + 86, pw, kRowH, "Manual position");
      if (ref) dusk::togglePill(a, t, cv, VpHq, sx + 12 + pw + kGap, kCy + 86, pw, kRowH, "High quality");
    }
    // ---- Feedback card
    constexpr float fx = sx + sw + kGap, fw = 272;
    section(cv, fx, kCy, fw, kCh, "FEEDBACK", colTone);
    knobRow(a, t, cv, {{VpFeedback, "Amount", pct}, {VpInputHp, "Input HP", hz}, {VpFbHp, "Fb HP", hz}}, fx + 8, kCy + 26, fw - 16, colTone);
    dusk::togglePill(a, t, cv, VpInvertFb, fx + 12, kCy + 86, fw - 24, kRowH, C_("flip", "Invert"));
    // ---- Output card
    constexpr float ox = fx + fw + kGap, ow = kW - kPad - ox;
    section(cv, ox, kCy, ow, kCh, "OUTPUT", colOut);
    knob(a, t, cv, VpMix, ox + ow * 0.5f, kCy + 26, "Mix", colOut, ow - 16, pct);
  } else if (page == 1) {
    // ---- LFO: the sweep frequency over time
    const double rate = lfoRate(st, tempo);
    const double span = std::clamp(2.0 / std::max(1e-3, rate), 0.02, 120.0);
    char right[64];
    std::snprintf(right, sizeof right, manual ? "held by Manual position" : "%.3g Hz \xC2\xB7 two cycles", rate);
    heading(cv, kPad + 10, kGy + 8, kW - 2 * kPad - 20, "LFO \xC2\xB7 SWEEP FREQUENCY OVER TIME", right, colLfo);
    auto fy = [&](double f) {
      const double u = std::clamp(std::log(f / 20.0) / std::log(1000.0), 0.0, 1.0);
      return g1.y - static_cast<float>(u) * (g1.y - g0.y);
    };
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (double f : {100.0, 1000.0, 10000.0}) {
      cv.dl->AddLine(ImVec2(g0.x, fy(f)), ImVec2(g1.x, fy(f)), C.gridLine, 1.0f);
      const char* s = f < 1000 ? "100" : f < 10000 ? "1k" : "10k";
      cv.dl->AddText(ImVec2(g0.x - cv.d(6.0f) - ui::TextSizeExact(s).x, fy(f) - cv.d(5.5f)), C.textDim, s);
    }
    for (int i = 1; i < 4; ++i) {
      const float x = g0.x + (g1.x - g0.x) * static_cast<float>(i) / 4.0f;
      cv.dl->AddLine(ImVec2(x, g0.y), ImVec2(x, g1.y), C.gridSub, 1.0f);
    }
    for (int i = 0; i <= 4; ++i) {
      char b[16];
      std::snprintf(b, sizeof b, span < 2 ? "%.2f s" : "%.1f s", span * i / 4.0);
      const float x = g0.x + (g1.x - g0.x) * static_cast<float>(i) / 4.0f, tw = ui::TextSizeExact(b).x;
      cv.dl->AddText(ImVec2(gl::clampSafe(x - tw * 0.5f, g0.x, g1.x - tw), g1.y + cv.d(3.0f)), C.textDim, b);
    }
    ImGui::PopFont();
    for (int c = 1; c >= 0; --c) {
      std::vector<ImVec2> pts;
      for (int i = 0; i <= 300; ++i) {
        const double tm = span * i / 300.0;
        pts.push_back(ImVec2(g0.x + (g1.x - g0.x) * static_cast<float>(i) / 300.0f, fy(freqAt(st, tm, tempo, c))));
      }
      if (c == 0) dusk::glowPoly(cv.dl, pts.data(), static_cast<int>(pts.size()), colLfo, cv.d(1.7f), C.dark);
      else cv.dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), theme::withAlpha(col, 0.7f), 0, cv.d(1.3f));
    }
    {
      ImGui::PushFont(nullptr, cv.font(9.5f));
      ImVec2 lp(w1.x - cv.d(300.0f), w0.y + cv.d(8.0f));
      lp.x = dusk::legendItem(cv, lp, colLfo, false, "left", C.textDim);
      dusk::legendItem(cv, lp, theme::withAlpha(col, 0.7f), false, "right", C.textDim);
      ImGui::PopFont();
    }
    if (graphHov) a.setHint("Where the notches sit over time: left and right channels (L/R phase apart)");

    // ---- LFO card
    const float lw = ref ? 520.0f : kW - 2 * kPad;
    section(cv, kPad, kCy, lw, kCh, "LFO", colLfo, manual ? "off while Manual position is on" : nullptr);
    {
      const float kx = kPad + 8, kw = lw - 16;
      const bool sync = bv(st, VpSync);
      ImGui::BeginDisabled(manual);
      comboCell(a, t, cv, VpWave, cellX(kx, kw, 0, 5), kCy + 26, 92, "Shape", ref ? 2 : 0);
      if (!sync) knob(a, t, cv, VpRate, cellX(kx, kw, 1, 5), kCy + 26, "Speed", colLfo, kw / 5, hz);
      else if (ref) {
        pui::nextMagnets(magnet::syncDivisions(1, 6144));
        knob(a, t, cv, VpSyncTicks, cellX(kx, kw, 1, 5), kCy + 26, "Period", colLfo, kw / 5, ticksText);
      } else comboCell(a, t, cv, VpSyncRate, cellX(kx, kw, 1, 5), kCy + 26, 80, "Speed");
      knob(a, t, cv, VpTension, cellX(kx, kw, 2, 5), kCy + 26, "Tension", colLfo, kw / 5, pct);
      knob(a, t, cv, VpPhaseLR, cellX(kx, kw, 3, 5), kCy + 26, "L/R phase", colLfo, kw / 5,
           [](double v) { char b[16]; std::snprintf(b, sizeof b, "%.0f\xC2\xB0", v * 360.0); return std::string(b); });
      knob(a, t, cv, VpStartPhase, cellX(kx, kw, 4, 5), kCy + 26, C_("start position", "Start"), colLfo, kw / 5,
           [](double v) { char b[16]; std::snprintf(b, sizeof b, "%.0f\xC2\xB0", v * 360.0); return std::string(b); });
      dusk::togglePill(a, t, cv, VpSync, kPad + 12, kCy + 86, 160, kRowH, "Tempo sync");
      ImGui::EndDisabled();
      if (manual) veil(cv, kPad + 6, kCy + 24, lw - 12, kCh - 30, "");
    }
    if (ref) {
      const float rx = kPad + lw + kGap, rw = kW - kPad - rx;
      section(cv, rx, kCy, rw, kCh, "SPEED RANGE \xC2\xB7 DEPTH", colLfo);
      ImGui::BeginDisabled(manual);
      knobRow(a, t, cv, {{VpRateLo, "Low", hz}, {VpRateHi, "High", hz}, {VpDepthScale, "Depth", pct}, {VpDepthPull, "Pull", pct}}, rx + 8, kCy + 26,
              rw - 16, colLfo);
      ImGui::EndDisabled();
      tag(cv, rx + rw * 0.5f, kCy + 92, "depth eases off toward the high speed", C.textDim, 0);
      if (manual) veil(cv, rx + 6, kCy + 24, rw - 12, kCh - 30, "");
    }
  } else {
    // ---- Colour & echo tone
    heading(cv, kPad + 10, kGy + 8, kW - 2 * kPad - 20, "COLOUR SHELF AND ECHO TONE", bv(st, VpDelayOn) ? "echo on" : "echo off", colEcho);
    freqAxis();
    dbAxis(18);
    const double sr = 48000;
    dsp::Biquad color;
    color.set(dsp::Biquad::LowShelf, sr, ref ? gl::clampSafe<double>(pv(st, VpColorFreq, 200), 10, sr * 0.45) : pv(st, VpColorFreq, 200), ref ? 0.5 : 0.7,
              pv(st, VpColorGain));
    dsp::Biquad lp, hp;
    lp.set(dsp::Biquad::LowPass, sr, pv(st, VpDelayLp, 7000), 0.707, 0);
    hp.set(dsp::Biquad::HighPass, sr, pv(st, VpDelayHp, 100), 0.707, 0);
    auto onePole = [&](double hzv, double fc, bool high) {  // the reference model's first-order echo filters
      const double k = std::tan(kPiD * gl::clampSafe(fc, 0.01, sr * 0.49) / sr);
      const std::complex<double> z1 = std::polar(1.0, -2 * kPiD * hzv / sr);
      const double b0 = high ? 1.0 / (1.0 + k) : k / (1.0 + k), b1 = high ? -b0 : b0, a1 = (k - 1.0) / (k + 1.0);
      return std::abs((b0 + b1 * z1) / (1.0 + a1 * z1));
    };
    std::vector<ImVec2> pc, pe;
    for (int i = 0; i <= 220; ++i) {
      const float x = g0.x + (g1.x - g0.x) * static_cast<float>(i) / 220.0f;
      const double hzv = xHz(x, g0.x, g1.x);
      pc.push_back(ImVec2(x, dbY(dsp::gainToDb(color.magnitude(hzv, sr)), 18)));
      const double e = ref ? onePole(hzv, pv(st, VpDelayLp, 7000), false) * onePole(hzv, pv(st, VpDelayHp, 100), true)
                           : lp.magnitude(hzv, sr) * hp.magnitude(hzv, sr);
      pe.push_back(ImVec2(x, dbY(dsp::gainToDb(e), 18)));
    }
    dusk::fillUnder(cv.dl, pc.data(), static_cast<int>(pc.size()), (g0.y + g1.y) * 0.5f, colTone, 0.16f, 0.02f);
    dusk::glowPoly(cv.dl, pc.data(), static_cast<int>(pc.size()), colTone, cv.d(1.6f), C.dark);
    if (bv(st, VpDelayOn)) dusk::glowPoly(cv.dl, pe.data(), static_cast<int>(pe.size()), colEcho, cv.d(1.6f), C.dark);
    else for (size_t i = 0; i + 1 < pe.size(); i += 2) cv.dl->AddLine(pe[i], pe[i + 1], theme::withAlpha(colEcho, 0.5f), cv.d(1.2f));
    {
      ImGui::PushFont(nullptr, cv.font(9.5f));
      ImVec2 lp2(w1.x - cv.d(300.0f), w0.y + cv.d(8.0f));
      lp2.x = dusk::legendItem(cv, lp2, colTone, false, "colour", C.textDim);
      dusk::legendItem(cv, lp2, colEcho, !bv(st, VpDelayOn), "echo", C.textDim);
      ImGui::PopFont();
    }
    if (graphHov) a.setHint("The colour low shelf on the wet signal, and the tone of the echo repeats (low pass and high pass)");

    // ---- Colour card
    const bool driveLive = !ref || iv(st, VpEngine, 1) == 1;
    constexpr float cw = 292;
    section(cv, kPad, kCy, cw, kCh, "COLOUR", colTone);
    {
      const float kx = kPad + 8, kw = cw - 16;
      knob(a, t, cv, VpColorGain, cellX(kx, kw, 0, 4), kCy + 26, "Gain", colTone, kw / 4);
      knob(a, t, cv, VpColorFreq, cellX(kx, kw, 1, 4), kCy + 26, "Freq", colTone, kw / 4, hz);
      ImGui::BeginDisabled(!driveLive);
      knob(a, t, cv, VpDrive, cellX(kx, kw, 2, 4), kCy + 26, "Drive", colTone, kw / 4);
      ImGui::EndDisabled();
      if (!driveLive) veil(cv, cellX(kx, kw, 2, 4) - kw / 8, kCy + 24, kw / 4, 60, "");
      knob(a, t, cv, VpNoise, cellX(kx, kw, 3, 4), kCy + 26, "Noise", colTone, kw / 4, pct);
      const float pw = (cw - 24 - kGap) * 0.5f;
      dusk::togglePill(a, t, cv, VpNoiseGate, kPad + 12, kCy + 86, pw, kRowH, "Noise gate");
      dusk::togglePill(a, t, cv, VpMonoIn, kPad + 12 + pw + kGap, kCy + 86, pw, kRowH, "Mono in");
      if (!driveLive && ImGui::IsMouseHoveringRect(cv.p(cellX(kx, kw, 2, 4) - kw / 8, kCy + 24), cv.p(cellX(kx, kw, 2, 4) + kw / 8, kCy + 84)))
        a.setHint("Drive acts in the Analog engine only");
    }
    // ---- Echo card
    const float ex = kPad + cw + kGap, ew = kW - kPad - ex;
    section(cv, ex, kCy, ew, kCh, "ECHO", colEcho);
    {
      const float kx = ex + 8, kw = ew - 16;
      const bool sync = bv(st, VpDelaySync);
      if (!sync) knob(a, t, cv, VpDelayTime, cellX(kx, kw, 0, 6), kCy + 26, C_("duration", "Time"), colEcho, kw / 6, [](double v) { return ms(v); });
      else if (ref) {
        const auto spec = timeknob::forParam(kType, VpDelayTicks, tempo);
        knob(a, t, cv, VpDelayTicks, cellX(kx, kw, 0, 6), kCy + 26, C_("duration", "Time"), colEcho, kw / 6,
             [spec, tempo](double v) { return spec ? timeknob::readout(*spec, v, tempo, true) : ticksText(v); });
      } else comboCell(a, t, cv, VpDelaySyncTime, cellX(kx, kw, 0, 6), kCy + 26, 72, C_("duration", "Time"));
      knob(a, t, cv, VpDelayFb, cellX(kx, kw, 1, 6), kCy + 26, "Feedback", colEcho, kw / 6, pct);
      knob(a, t, cv, VpDelayMix, cellX(kx, kw, 2, 6), kCy + 26, "Mix", colEcho, kw / 6, pct);
      knob(a, t, cv, VpDelayStereo, cellX(kx, kw, 3, 6), kCy + 26, "Stereo", colEcho, kw / 6, pct);
      knob(a, t, cv, VpDelayLp, cellX(kx, kw, 4, 6), kCy + 26, "Low pass", colEcho, kw / 6, hz);
      knob(a, t, cv, VpDelayHp, cellX(kx, kw, 5, 6), kCy + 26, "High pass", colEcho, kw / 6, hz);
      const int nP = ref ? 3 : 2;
      const float pw = (ew - 24 - kGap * static_cast<float>(nP - 1)) / static_cast<float>(nP);
      dusk::togglePill(a, t, cv, VpDelayOn, ex + 12, kCy + 86, pw, kRowH, "Echo on");
      dusk::togglePill(a, t, cv, VpDelaySync, ex + 12 + (pw + kGap), kCy + 86, pw, kRowH, "Tempo sync");
      if (ref) dusk::togglePill(a, t, cv, VpDelayKeep, ex + 12 + 2 * (pw + kGap), kCy + 86, pw, kRowH, "Keep pitch");
    }
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::spacefx
