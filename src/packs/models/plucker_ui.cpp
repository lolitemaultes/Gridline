// Gridline — Pluck Model editor (gl.plucker), 520 x 352 design.
//   title band (wordmark, tagline);
//   the ring time of each harmonic of an A3 note (bars) and of an A5 note (outlines), worked out from the
//   engine's own string loop (plucker_dsp.cpp tune(): the ring time law, the colour's two-point loop filter
//   and the loop gain) at the engine's sample rate, with a read-out under the pointer;
//   Pluck (Decay, Colour) and Voice (Even decay, Gate, Widen) cards on one five-cell grid.
#include "app/GsfLive.h"
#include <cmath>
#include "b21_ui.h"
#include "strings.h"
#include "strings_laws.h"
#include "../spacefx/hb2_row.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::models {

void drawPlucker(App& a, const PluginTarget& t, float width);

namespace {

using namespace strs;
using namespace b21;

constexpr float kW = 520.0f, kH = 352.0f;
constexpr const char* kType = "gl.plucker";
constexpr int kHarm = 24;

// Ring times (T60, s) of the first kHarm harmonics of a note at f Hz, as the engine's loop sets them.
void ringTimes(double f, double sr, double decay, double colour01, bool even, double* out) {
  double t60 = law::pkT60(decay);
  if (!even && f > 440.0) t60 *= 440.0 / f;
  const double w = 2.0 * 3.14159265358979 * f / sr;
  auto mag = [](double ww, double bb) { return std::sqrt(std::max(0.0, 1.0 - 2.0 * bb * (1.0 - bb) * (1.0 - std::cos(ww)))); };
  const double gper = std::pow(10.0, -3.0 / (t60 * f));
  double b = 0.5 * (1.0 - 0.8 * colour01);
  if (mag(w, b) < gper) {
    const double k = (1.0 - gper * gper) / (2.0 * (1.0 - std::cos(w)));
    b = 4 * k < 1 ? 0.5 * (1.0 - std::sqrt(1.0 - 4.0 * k)) : 0.5;
  }
  const double g = std::min(0.99999, gper / std::max(1e-6, mag(w, b)));
  for (int h = 1; h <= kHarm; ++h) {
    const double wk = w * h;
    if (wk >= 3.14159265358979) {
      out[h - 1] = 0;
      continue;
    }
    const double G = g * mag(wk, b);
    out[h - 1] = G < 1.0 && G > 0.0 ? 3.0 / (f * -std::log10(G)) : 120.0;
  }
}

}  // namespace

void drawPlucker(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID(kType);
  hb2::trace(t, kType, false);  // B2 dev check: no band controls of its own
  const Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 col = theme::litRole(theme::role::kLfo[0]), col2 = theme::litRole(theme::role::kLfo[1]);
  k401fx::titleBand(a, cv, kType, kW);

  const double decay = k401fx::pv(st, PkDecay, 128), colour = std::clamp(k401fx::pv(st, PkColor, 64) / 128.0f, 0.0f, 1.0f);
  const bool even = k401fx::bv(st, PkNormalize, true);
  const double sr = a.engine.sampleRate() > 0.0 ? a.engine.sampleRate() : 48000.0;
  double rA3[kHarm], rA5[kHarm];
  ringTimes(220.0, sr, decay, colour, even, rA3);
  ringTimes(880.0, sr, decay, colour, even, rA5);

  // ---- ring time per harmonic (y 44..224)
  {
    constexpr float gy = 44, gh = 180;
    auto [w0, w1] = dusk::well(cv, kPad, gy, kW - 2 * kPad, gh);
    const std::string right = "A3 fundamental " + secText(rA3[0]);
    k401fx::heading(cv, kPad + 10, gy + 8, kW - 2 * kPad - 20, "RING TIME PER HARMONIC", right.c_str(), col);
    const ImVec2 g0(w0.x + cv.d(44.0f), w0.y + cv.d(42.0f)), g1(w1.x - cv.d(12.0f), w1.y - cv.d(22.0f));
    double top = 0.1;
    for (int h = 0; h < kHarm; ++h) top = std::max({top, rA3[h], rA5[h]});
    top = std::min(top, 120.0);
    const double step = top <= 0.5 ? 0.1 : top <= 2 ? 0.5 : top <= 5 ? 1 : top <= 20 ? 5 : top <= 50 ? 10 : 30;
    top = std::ceil(top / step) * step;
    for (double v = 0; v <= top + 1e-9; v += step) {
      const float y = g1.y - static_cast<float>(v / top) * (g1.y - g0.y);
      cv.dl->AddLine(ImVec2(g0.x, y), ImVec2(g1.x, y), v == 0 ? C.gridLine : C.gridSub, 1.0f);
      axisText(cv, ImVec2(g0.x - cv.d(6.0f), y - cv.d(5.5f)), step < 1 ? fmt("%.1f s", v).c_str() : fmt("%.0f s", v).c_str(), 1);
    }
    const float bw = (g1.x - g0.x) / kHarm;
    int hot = -1;
    const ImVec2 m = ImGui::GetIO().MousePos;
    ImGui::SetCursorScreenPos(g0);
    ImGui::InvisibleButton("##ring", ImVec2(std::max(1.0f, g1.x - g0.x), std::max(1.0f, g1.y - g0.y)));
    gsf::live::item("harmonics");
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Harmonics"));  // K-475 A8c: the harmonics' bars (pointer edits)
    if (ImGui::IsItemHovered()) hot = std::clamp(static_cast<int>((m.x - g0.x) / bw), 0, kHarm - 1);
    for (int h = 0; h < kHarm; ++h) {
      const float x0 = g0.x + bw * h + cv.d(2.0f), x1 = g0.x + bw * (h + 1) - cv.d(2.0f);
      const float y3 = g1.y - static_cast<float>(std::clamp(rA3[h] / top, 0.0, 1.0)) * (g1.y - g0.y);
      const float y5 = g1.y - static_cast<float>(std::clamp(rA5[h] / top, 0.0, 1.0)) * (g1.y - g0.y);
      dusk::vgradRect(cv.dl, ImVec2(x0, y3), ImVec2(x1, g1.y), theme::withAlpha(col, h == hot ? 1.0f : 0.85f), theme::withAlpha(col, C.dark ? 0.35f : 0.45f),
                      cv.d(1.5f));
      if (rA5[h] > 0) cv.dl->AddLine(ImVec2(x0 - cv.d(1.0f), y5), ImVec2(x1 + cv.d(1.0f), y5), col2, cv.d(2.0f));
      if (h == 0 || (h + 1) % 8 == 0)
        axisText(cv, ImVec2((x0 + x1) * 0.5f, g1.y + cv.d(4.0f)), std::to_string(h + 1).c_str(), 0);
    }
    {  // legend
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const float lw = ui::TextSizeExact("A3 bars").x + ui::TextSizeExact("A5 lines").x + cv.d(60.0f);
      const float lx = dusk::legendItem(cv, ImVec2(g1.x - lw, g0.y - cv.d(14.0f)), col, false, "A3 bars", C.textDim);
      dusk::legendItem(cv, ImVec2(lx + cv.d(6.0f), g0.y - cv.d(14.0f)), col2, false, "A5 lines", C.textDim);
      ImGui::PopFont();
    }
    if (hot >= 0)
      a.setHint(keycaps::fill(rA5[hot] > 0 ? (even ? i18n::N_("Harmonic %s: rings %s on A3 (%s), %s on A5")
                                                    : i18n::N_("Harmonic %s: rings %s on A3 (%s), %s on A5   (Even decay is off: notes above A4 ring shorter)"))
                                           : (even ? i18n::N_("Harmonic %s: rings %s on A3 (%s), above the A5 note's top")
                                                   : i18n::N_("Harmonic %s: rings %s on A3 (%s), above the A5 note's top   (Even decay is off: notes above A4 ring shorter)")),
                              {std::to_string(hot + 1), secText(rA3[hot]), hzText(220.0 * (hot + 1)), rA5[hot] > 0 ? secText(rA5[hot]) : std::string()}));
  }

  // ---- Pluck and Voice cards (y 232..340): five equal cells; the Pluck card's two hold its three knobs
  // (K-481: Level is the third)
  {
    constexpr float cy = 232, ch = 108, pad = 10;
    const float cell = (kW - 2 * kPad - kGap - 4 * pad) / 5.0f, kc = cell * 2.0f / 3.0f;
    const float xP = kPad, wP = 2 * cell + 2 * pad, xV = xP + wP + kGap, wV = 3 * cell + 2 * pad;
    const float ky = cy + kCapH + 4;
    card(cv, xP, cy, wP, ch, "PLUCK", col);
    card(cv, xV, cy, wV, ch, "VOICE", col2);
    knob(
        a, t, cv, PkDecay, xP + pad + kc * 0.5f, ky, "Decay", kc, col, [](double v) { return secText(law::pkT60(v)); },
        "ring time of the fundamental at A4");
    knob(
        a, t, cv, PkColor, xP + pad + kc * 1.5f, ky, "Colour", kc, col, [](double v) { return pctText(v / 128.0); },
        "brightness: the burst's low pass and the loop filter");
    knob(
        a, t, cv, PkLevel, xP + pad + kc * 2.5f, ky, "Level", kc, col, [](double v) { return pctText(v); },
        "output level (100 %: as the reference plays)");
    const char* lbl[3] = {"Even decay", "Gate", "Widen"};
    const int prm[3] = {PkNormalize, PkGate, PkWiden};
    const char* hint[3] = {"on: every note rings as long; off: notes above A4 ring shorter, as on a real string",
                           "on: the note stops shortly after the key is released",
                           "on: two strings, one per side, detuned 7 cents either way"};
    for (int i = 0; i < 3; ++i) {
      const float cx = xV + pad + cell * (i + 0.5f), bw = cell - 8.0f, by = ky + kKnob * 0.5f - kCtl * 0.5f;
      // K-542: short independent switches as worded switch faces (their names were cut beside pairs in a knob cell)
      dusk::togglePill(a, t, cv, prm[i], cx - bw * 0.5f, by, bw, kCtl, lbl[i], false, col2);
      hintOver(a, cv, cx - bw * 0.5f, by, bw, kCtl, std::string(i18n::tr(lbl[i])) + ": " + i18n::tr(hint[i]) + "   (click to switch · right-click for menu)");
    }
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::models
