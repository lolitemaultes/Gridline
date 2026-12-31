// Gridline — "spacefx" pack: Swirl editor (gl.swirl), 640 x 348 design.
//   title band (wordmark, tagline; the engine switch on the right);
//   the voice picture: every voice's delay over time, worked out from the engine's own sweep laws (the reference
//   engine's per-voice ratios, bent triangle contour and start phases; the legacy engine's sine sweeps), the
//   first (left) set bright and the mirrored set faint;
//   one card: the voice count as a 1..9 row, then Depth, Speed, Delay, Spread, Cross, Dry, Wet as knobs.
// Grid: cards 12 px from the edges and 8 px apart; one knob row across the card.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "hb2_row.h"
#include "k401fx_ui.h"
#include "spacefx.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::spacefx {

void editorSwirlK401(App& a, const PluginTarget& t, float width);

namespace {

using namespace k401fx;

constexpr float kW = 640.0f, kH = 348.0f;
constexpr const char* kType = "gl.swirl";
constexpr double kTwoPiD = 6.283185307179586;

double lvl(double x) {  // the reference level law: signed 0.1 (11^|x| - 1)
  const double a = std::fabs(x), g = a >= 1.0 ? 1.0 : 0.1 * (std::pow(11.0, a) - 1.0);
  return x < 0 ? -g : g;
}

struct Voice {
  double baseMs, ampMs, hz, phase0;  // reference: delay = base + amp * contour(phase)
  bool mirror;
};

// The reference engine's voices (sfx_mod.h SwirlFx::reference) at 44.1 kHz, in ms and Hz.
int refVoices(const PluginState& st, Voice* out) {
  static const double kRatio[20] = {0.967, 1.039, 1.021, 0.1013, 0.977, 1.033, 0.997, 0.971, 1.061, 0.947,
                                    1.031, 0.1009, 1.063, 0.953, 0.991, 1.049, 0.983, 1.051, 1.019, 1.069};
  const int N = std::clamp(iv(st, SwOrder, 4), 1, 9);
  const double d = std::clamp<double>(pv(st, SwDepthK, 0.5f), 0, 1), sp = std::clamp<double>(pv(st, SwSpeedK, 0.75f), 0, 1);
  const double tt = std::clamp<double>(pv(st, SwDelayK, 0.0625f), 0, 1), spr = std::clamp<double>(pv(st, SwSpreadK, 1), 0, 1);
  const double D = 109.25 * (std::pow(11.0, d) - 1.0), T = 441.0 * (std::pow(11.0, tt) - 1.0);
  const double S = (std::pow(1001.0, spr) - 1.0) / 1000.0, P = 50000.0 + 75000.0 * (std::pow(101.0, 1.0 - sp) - 1.0);
  const double K = 2147483648.0 / P * 500.0;
  auto lerp = [](double x, double y, double w) { return (1 - w) * y + w * x; };
  for (int i = 0; i < 2 * N; ++i) {
    const bool mirror = i >= N;
    const int j = mirror ? 2 * N - 1 - i : i;
    const double u = 1.0 - static_cast<double>(j) / N;
    const double r = kRatio[i % 20], rr = lerp(r * r, 1.0, S);
    const double A = D * u + 10.0;
    const double inc = std::round(lerp(rr * K / A, K / (D + 10.0), S));
    const double base = std::max(lerp(T * u * rr, T, S), 8.0) + A;
    const double ph0 = (mirror ? 0.5 : 0.0) + std::round(u * S * 2147483648.0 / 256.0) * 256.0 / 4294967296.0;
    out[i] = {base / 44.1, A / 44.1, inc * 44100.0 / 4294967296.0, ph0 - std::floor(ph0), mirror};
  }
  return 2 * N;
}

double refDelayMs(const Voice& v, double t) {
  double f = v.phase0 + v.hz * t;
  f -= std::floor(f);
  const double tau = 2.0 * (f < 0.5 ? 2 * f : 2 - 2 * f) - 1.0;
  return v.baseMs + v.ampMs * (tau * (2.0 - std::fabs(tau)));
}

// B2: the engine (a toggle: the legacy swirl or the reference engine) on the plugin header row.
pui::HeaderParts swirlHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  hb2::Row().values(SwModel, i18n::N_("Engine"), {i18n::N_("Legacy"), i18n::N_("Reference")}, {0.0, 1.0}, i18n::N_("Engine: the legacy swirl or the reference engine")).into(p);
  return p;
}
const pui::HeaderPartsReg kSwirlHeader(kType, swirlHeader);

}  // namespace

void editorSwirlK401(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const bool ref = pv(st, SwModel, 1) >= 0.5f;
  ImGui::PushID(kType);
  // B2: under the plugin header the engine switch is on its row (swirlHeader) and the band is left out; drawn
  // alone (a device chain card) the editor keeps its band with the switch.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, kType, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? kBand : 0.0f);
  const auto& C = cv.c;
  const ImU32 col = theme::litRole(theme::role::kLfo[1]), colB = theme::litRole(theme::role::kGraph);

  titleBand(a, cv, kType, kW, hdr ? 0 : 176);
  if (!hdr) dusk::togglePill(a, t, cv, SwModel, kW - kPad - 160, 9, 160, kRowH, "Reference engine");

  // ---- voice picture (y 44..224)
  constexpr float gy = 44, gh = 180;
  {
    const int N = std::clamp(iv(st, SwOrder, 4), 1, 9);
    Voice rv[18];
    int nRef = 0;
    double minHz = 1e9, top = 1;
    if (ref) {
      nRef = refVoices(st, rv);
      for (int i = 0; i < nRef; ++i) top = std::max(top, rv[i].baseMs + rv[i].ampMs);
      minHz = rv[0].hz;  // two cycles of the first voice (one voice in ten runs ten times slower)
    } else {
      const double base = pv(st, SwDelay, 3), depth = pv(st, SwDepth, 0.5f);
      minHz = pv(st, SwSpeed, 0.4f);
      top = std::max(1.0, (1.5 / 44.1) + base * (1.0 + depth * 1.6));
    }
    const double span = std::clamp(2.0 / std::max(1e-3, minHz), 0.5, 60.0);
    top = top <= 2 ? std::ceil(top * 4) / 4 : top <= 10 ? std::ceil(top) : std::ceil(top / 5) * 5;
    auto [w0, w1] = dusk::well(cv, kPad, gy, kW - 2 * kPad, gh);
    char right[64];
    std::snprintf(right, sizeof right, ref ? "%d + %d voices" : "%d voices", N, N);
    heading(cv, kPad + 10, gy + 8, kW - 2 * kPad - 20, "VOICES \xC2\xB7 DELAY OVER TIME", right, col);
    const ImVec2 g0(w0.x + cv.d(40.0f), w0.y + cv.d(26.0f)), g1(w1.x - cv.d(12.0f), w1.y - cv.d(20.0f));
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int i = 0; i <= 4; ++i) {
      const float y = g1.y - (g1.y - g0.y) * static_cast<float>(i) / 4.0f;
      cv.dl->AddLine(ImVec2(g0.x, y), ImVec2(g1.x, y), i == 0 ? C.gridLine : C.gridSub, 1.0f);
      char b[16];
      std::snprintf(b, sizeof b, top < 4 ? "%.2f" : "%.0f", top * i / 4.0);
      cv.dl->AddText(ImVec2(g0.x - cv.d(6.0f) - ui::TextSizeExact(b).x, y - cv.d(5.5f)), C.textDim, b);
    }
    cv.dl->AddText(ImVec2(g0.x + cv.d(4.0f), g0.y + cv.d(2.0f)), C.textDim, "ms");  // the unit, inside the plot under its top line
    for (int i = 0; i <= 4; ++i) {
      const float x = g0.x + (g1.x - g0.x) * static_cast<float>(i) / 4.0f;
      if (i > 0 && i < 4) cv.dl->AddLine(ImVec2(x, g0.y), ImVec2(x, g1.y), C.gridSub, 1.0f);
      char b[16];
      std::snprintf(b, sizeof b, span < 4 ? "%.2f s" : "%.1f s", span * i / 4.0);
      const float tw = ui::TextSizeExact(b).x;
      cv.dl->AddText(ImVec2(gl::clampSafe(x - tw * 0.5f, g0.x, g1.x - tw), g1.y + cv.d(4.0f)), C.textDim, b);
    }
    ImGui::PopFont();
    constexpr int kSteps = 320;
    auto Y = [&](double msv) { return g1.y - static_cast<float>(std::clamp(msv / top, 0.0, 1.0)) * (g1.y - g0.y); };
    std::vector<ImVec2> pts(kSteps + 1);
    const int nLines = ref ? nRef : N;
    for (int pass = 0; pass < 2; ++pass)  // mirrored set first (behind)
      for (int v = 0; v < nLines; ++v) {
        const bool mirror = ref && rv[v].mirror;
        if ((pass == 0) != mirror) continue;
        for (int i = 0; i <= kSteps; ++i) {
          const double tm = span * i / kSteps;
          double msv;
          if (ref) {
            msv = refDelayMs(rv[v], tm);
          } else {  // legacy (sfx_mod.h): the left line's sweep
            const double ph = minHz * tm * (1.0 + 0.045 * v) + static_cast<double>(v) / N;
            const double lfo = 0.5 + 0.5 * std::sin(kTwoPiD * ph);
            msv = 1.5 / 44.1 + pv(st, SwDelay, 3) * (1.0 + pv(st, SwDepth, 0.5f) * 1.6 * lfo);
          }
          pts[static_cast<size_t>(i)] = ImVec2(g0.x + (g1.x - g0.x) * static_cast<float>(i) / kSteps, Y(msv));
        }
        const float k = nLines > 1 ? static_cast<float>(v % std::max(1, N)) / std::max(1, N - 1) : 0.0f;
        const ImU32 c = theme::mix(col, colB, k);
        if (mirror) cv.dl->AddPolyline(pts.data(), kSteps + 1, theme::withAlpha(c, 0.35f), 0, cv.d(1.2f));
        else dusk::glowPoly(cv.dl, pts.data(), kSteps + 1, c, cv.d(1.6f), C.dark);
      }
    ImGui::SetCursorScreenPos(g0);
    ImGui::InvisibleButton("##voices", ImVec2(g1.x - g0.x, g1.y - g0.y));
    if (ImGui::IsItemHovered())
      a.setHint(ref ? "Each voice's delay over time; the second set (faint) is mirrored half a cycle later and feeds the right side"
                    : "Each voice's delay over time (left channel; the right runs a quarter cycle times the spread later)");
  }

  // ---- controls card (y 232..336)
  {
    constexpr float cy = 232, ch = 104;
    dusk::card(cv, kPad, cy, kW - 2 * kPad, ch);
    tag(cv, kPad + 12, cy + 12, "VOICES", C.textDim, -1, true);
    intSeg(a, t, cv, SwOrder, kPad + 70, cy + 7, 288, kRowH, 1, 9);
    if (ref) tag(cv, kW - kPad - 12, cy + 12, "two sets: left, and mirrored right", C.textDim, 1);
    const float kx = kPad + 8, kw = kW - 2 * kPad - 16;
    auto signedPct = [](double v) { char b[16]; std::snprintf(b, sizeof b, "%+.0f%%", v * 100); return std::string(b); };
    std::vector<KnobDef> ks;
    if (ref) {
      ks = {{SwDepthK, "Depth", [](double d) { return ms((109.25 * (std::pow(11.0, d) - 1.0) + 10.0) / 44.1); }},
            {SwSpeedK, "Speed", pct},
            {SwDelayK, "Delay", [](double x) { return ms(std::max(8.0, 441.0 * (std::pow(11.0, x) - 1.0)) / 44.1); }},
            {SwSpreadK, "Spread", pct},
            {SwCrossK, "Cross", signedPct},
            {SwDryK, "Dry", [](double x) { return pct(lvl(x)); }},
            {SwWetK, "Wet", [](double x) { return pct(lvl(x)); }}};
    } else {
      ks = {{SwDepth, "Depth", pct}, {SwSpeed, "Speed", hz}, {SwDelay, "Delay", [](double v) { return ms(v); }}, {SwSpread, "Spread", pct},
            {SwCross, "Cross", signedPct}, {SwDry, "Dry", signedPct}, {SwWet, "Wet", signedPct}};
    }
    knobRow(a, t, cv, ks, kx, cy + 40, kw, col);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::spacefx
