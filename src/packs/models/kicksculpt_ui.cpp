// Gridline — "models" pack: Kick Sculptor editor (gl.kicksculpt), 800 x 576 design.
//   title band (wordmark, tagline);
//   pitch and level over the kick's duration for a C5 hit, from the engine's own laws (drums_dsp.cpp
//   KickSculptGen: base, peak and slide with the sampling ratio, the linear level ramp and the attack), with
//   the far end of the per-hit variation drawn dashed and a read-out under the pointer;
//   three rows of cards on one nine-column grid (every knob sits in a grid column): Kick, Pitch, Body; Vary per
//   hit, Click, Play; Noise (layer picker over two columns, then its seven knobs).
// Grid: cards 12 px from the edges and 8 px apart, card edges on the column lines.
#include <cmath>
#include "../../app/KeyLight.h"
#include "b21_ui.h"
#include "drums.h"
#include "../spacefx/hb2_row.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::models {

void drawKickSculptB21(App& a, const PluginTarget& t, float width);

namespace {

using namespace dr;
using namespace b21;

constexpr float kW = 800.0f, kH = 576.0f;
constexpr const char* kType = "gl.kicksculpt";
constexpr int kCols = 9;

double p(const PluginState& st, int k, double d) { return k401fx::pv(st, k, static_cast<float>(d)); }

struct Kick {
  double dur, base, peak, slideTau, rate, attackTau;  // s, Hz, Hz, s, x, s
  double pitch(double t) const { return (base + (peak - base) * std::exp(-t / slideTau)) * rate; }
  double level(double t) const {
    const double ramp = std::max(0.0, 1.0 - t / dur);
    const double att = attackTau > 0 ? 1.0 - std::exp(-t / attackTau) : 1.0;
    return ramp * att;
  }
};

// far = false: the variation knobs at their no-change end; true: the far end of every variation.
Kick kickOf(const PluginState& st, bool far) {
  Kick k{};
  auto vary = [&](int ctl, double range) { return far ? 1.0 + (2.0 * p(st, ctl, 0.5) - 1.0) * range : 1.0; };
  const double d = p(st, KsDuration, 0.65);
  k.dur = std::max(0.005, d * d * d);
  k.rate = std::exp2(4.0 * p(st, KsSampling, 0.47) - 2.0);
  k.base = std::exp2(4.0 * p(st, KsBase, 0.4) + 4.0) * vary(KsVarBase, 0.25);
  const double pk = p(st, KsPeak, 0.4);
  k.peak = k.base * std::exp2(std::max(0.0, 100.0 * pk * pk * pk * vary(KsVarPeak, 0.5)) / 12.0);
  const double s = p(st, KsSlide, 0.3);
  k.slideTau = std::max(1.0 / 44100.0, (20.0 * s * s * s + 0.001) * vary(KsVarSlide, 0.5) * 5000.0 / 44100.0);
  const double a = p(st, KsAttack, 0), a8 = std::pow(a, 8.0);
  k.attackTau = a8 > 1e-6 ? a8 * 100000.0 / 44100.0 : 0.0;
  return k;
}

void drawGraph(App& a, const Canvas& cv, const PluginState& st, float x, float y, float w, float h) {
  const auto& C = cv.c;
  const ImU32 pitchCol = theme::litRole(theme::role::kDraw), levelCol = theme::litRole(theme::role::kGraph);
  const Kick k = kickOf(st, false), kf = kickOf(st, true);
  auto [w0, w1] = dusk::well(cv, x, y, w, h);
  const std::string right = hzText(k.pitch(0)) + " \xE2\x86\x92 " + hzText(k.base * k.rate) + "  \xC2\xB7  " +
                            keycaps::fill(i18n::N_("%s slide"), {secText(k.slideTau)}) + "  \xC2\xB7  " + secText(k.dur);
  k401fx::heading(cv, x + 10, y + 8, w - 20, "PITCH AND LEVEL \xC2\xB7 C5", right.c_str(), pitchCol);
  const ImVec2 g0(w0.x + cv.d(52.0f), w0.y + cv.d(42.0f)), g1(w1.x - cv.d(12.0f), w1.y - cv.d(22.0f));
  const double span = niceCeil(k.dur);
  const double fLo = std::min(k.base, kf.base) * k.rate, fHi = std::max(k.pitch(0), kf.pitch(0));
  const double lo = std::max(5.0, fLo / 1.3), hi = std::max(lo * 2.0, fHi * 1.3);
  auto yHz = [&](double f) {
    const double u = std::log(gl::clampSafe(f, lo, hi) / lo) / std::log(hi / lo);
    return g1.y - static_cast<float>(u) * (g1.y - g0.y);
  };
  hzAxis(cv, g0.x, g1.x, yHz, lo, hi);
  cv.dl->AddLine(ImVec2(g0.x, g1.y), ImVec2(g1.x, g1.y), C.gridLine, 1.0f);
  timeAxis(cv, g0.x, g1.x, g1.y, g0.y, span);
  constexpr int kSteps = 360;
  std::vector<ImVec2> lv(kSteps + 1), pv(kSteps + 1), fv(kSteps + 1);
  for (int i = 0; i <= kSteps; ++i) {
    const double tm = span * i / kSteps;
    const float xx = g0.x + (g1.x - g0.x) * static_cast<float>(i) / kSteps;
    lv[static_cast<size_t>(i)] = ImVec2(xx, g1.y - static_cast<float>(std::clamp(k.level(tm), 0.0, 1.0)) * (g1.y - g0.y));
    pv[static_cast<size_t>(i)] = ImVec2(xx, yHz(k.pitch(tm)));
    fv[static_cast<size_t>(i)] = ImVec2(xx, yHz(kf.pitch(tm)));
  }
  k401fx::curve(cv, lv, g1.y, levelCol, 1.6f, true);
  for (int i = 0; i + 1 <= kSteps; i += 2)
    cv.dl->AddLine(fv[static_cast<size_t>(i)], fv[static_cast<size_t>(std::min(kSteps, i + 1))], theme::withAlpha(pitchCol, 0.55f), cv.d(1.2f));
  dusk::glowPoly(cv.dl, pv.data(), kSteps + 1, pitchCol, cv.d(1.9f), C.dark);
  {
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const float ly = g0.y - cv.d(14.0f);
    // K-545h: the legend in the interface language (the hint names "far variation" as the graph shows it)
    const char* const lPitch = i18n::tr("pitch");
    const char* const lFar = i18n::tr("far variation");
    const char* const lLevel = i18n::tr("level");
    const float need = ui::TextSizeExact(lPitch).x + ui::TextSizeExact(lFar).x + ui::TextSizeExact(lLevel).x + cv.d(96.0f);
    float lx = dusk::legendItem(cv, ImVec2(g1.x - need, ly), pitchCol, false, lPitch, C.textDim);
    lx = dusk::legendItem(cv, ImVec2(lx + cv.d(6.0f), ly), theme::withAlpha(pitchCol, 0.55f), true, lFar, C.textDim);
    dusk::legendItem(cv, ImVec2(lx + cv.d(6.0f), ly), levelCol, false, lLevel, C.textDim);
    ImGui::PopFont();
  }
  ImGui::SetCursorScreenPos(g0);
  ImGui::InvisibleButton("##kick", ImVec2(std::max(1.0f, g1.x - g0.x), std::max(1.0f, g1.y - g0.y)));
  if (ImGui::IsItemHovered()) {
    const float mx = ImGui::GetIO().MousePos.x;
    const double tm = span * std::clamp((mx - g0.x) / std::max(1.0f, g1.x - g0.x), 0.0f, 1.0f);
    cv.dl->AddLine(ImVec2(mx, g0.y), ImVec2(mx, g1.y), theme::withAlpha(C.text, 0.35f), 1.0f);
    dusk::glowDot(cv.dl, ImVec2(mx, yHz(k.pitch(tm))), cv.d(3.0f), pitchCol, C.dark);
    a.setHint(keycaps::fill(i18n::N_("At %s ms: pitch %s (far variation %s), level %s   (a C5 hit; the click and noise layers are not drawn)"),
                            {fmt("%.0f", tm * 1000.0), hzText(k.pitch(tm)), hzText(kf.pitch(tm)), pctText(k.level(tm))}));
  }
}

}  // namespace

void drawKickSculptB21(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID(kType);
  hb2::trace(t, kType, false);  // B2 dev check: no band controls of its own
  const Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  const ImU32 kickCol = theme::litRole(theme::role::kSelect), pitchCol = theme::litRole(theme::role::kDraw);
  const ImU32 bodyCol = theme::litRole(theme::role::kDelete), varyCol = theme::litRole(theme::role::kLfo[0]);
  const ImU32 clickCol = theme::litRole(theme::role::kGraph), noiseCol = theme::litRole(theme::role::kSnap);
  k401fx::titleBand(a, cv, kType, kW);

  drawGraph(a, cv, st, kPad, 44, kW - 2 * kPad, 160);

  // Nine grid columns across the canvas; a card spans whole columns (edges on the column lines, 8 px apart).
  const float colW = (kW - 2 * kPad + kGap) / kCols;
  auto colX = [&](int c) { return kPad + colW * c; };
  auto cardW = [&](int n) { return colW * n - kGap; };
  auto cx = [&](int c) { return colX(c) + (colW - kGap) * 0.5f; };
  const float cell = colW - kGap;
  constexpr float rh = 112;
  const float r1 = 212, r2 = r1 + rh + kGap, r3 = r2 + rh + kGap;
  auto ky = [](float r) { return r + kCapH + 4; };
  auto pct = [](double v) { return pctText(v); };

  // Row 1: Kick, Pitch, Body.
  card(cv, colX(0), r1, cardW(3), rh, "KICK", kickCol);
  knob(a, t, cv, KsDuration, cx(0), ky(r1), "Duration", cell, kickCol, [](double v) { return secText(std::max(0.005, v * v * v)); },
       "length of the hit; the level falls in a straight line to silence over it");
  knob(a, t, cv, KsLevel, cx(1), ky(r1), "Output", cell, kickCol, [](double v) { return fmt("%+.1f dB", 20.0 * std::log10(0.5 * std::pow(10.0, 2.0 * v - 1.0))); },
       "output level");
  knob(a, t, cv, KsSampling, cx(2), ky(r1), "Sampling", cell, kickCol, [](double v) { return fmt("x%.2f", std::exp2(4.0 * v - 2.0)); },
       "plays the whole kick faster or slower (pitch and slide together)");
  card(cv, colX(3), r1, cardW(3), rh, "PITCH", pitchCol);
  knob(a, t, cv, KsBase, cx(3), ky(r1), "Base", cell, pitchCol, [](double v) { return hzText(std::exp2(4.0 * v + 4.0)); },
       "the pitch the sweep ends on (before the sampling ratio)");
  knob(a, t, cv, KsPeak, cx(4), ky(r1), "Peak", cell, pitchCol, [](double v) { return fmt("%+.1f st", 100.0 * v * v * v); },
       "how far above the base the sweep starts");
  knob(a, t, cv, KsSlide, cx(5), ky(r1), C_("note glide", "Slide"), cell, pitchCol, [](double v) { return secText((20.0 * v * v * v + 0.001) * 5000.0 / 44100.0); },
       "time constant of the fall from the peak to the base");
  card(cv, colX(6), r1, cardW(3), rh, "BODY", bodyCol);
  knob(a, t, cv, KsDrive, cx(6), ky(r1), "Drive", cell, bodyCol, pct, "soft clipping of the whole kick");
  knob(a, t, cv, KsSub, cx(7), ky(r1), "Sub", cell, bodyCol, [](double v) { return fmt("%+.1f dB", 12.0 * v * v); }, "low shelf at 90 Hz");
  knob(a, t, cv, KsAttack, cx(8), ky(r1), "Attack", cell, bodyCol, [](double v) { return secText(std::pow(v, 8.0) * 100000.0 / 44100.0); },
       "fade-in time of the hit");

  // Row 2: Vary per hit, Click, Play.
  card(cv, colX(0), r2, cardW(4), rh, "VARY PER HIT", varyCol, "random each hit");
  knob(a, t, cv, KsVarBase, cx(0), ky(r2), "Base", cell, varyCol, [](double v) { return fmt("%+.0f%%", (2.0 * v - 1.0) * 25.0); },
       "each hit moves the base up to this far (50 % = no change)");
  knob(a, t, cv, KsVarPeak, cx(1), ky(r2), "Peak", cell, varyCol, [](double v) { return fmt("%+.0f%%", (2.0 * v - 1.0) * 50.0); },
       "each hit moves the peak up to this far (50 % = no change)");
  knob(a, t, cv, KsVarSlide, cx(2), ky(r2), C_("note glide", "Slide"), cell, varyCol, [](double v) { return fmt("%+.0f%%", (2.0 * v - 1.0) * 50.0); },
       "each hit stretches the slide up to this far (50 % = no change)");
  knob(a, t, cv, KsVarPhase, cx(3), ky(r2), "Phase", cell, varyCol, [](double v) { return fmt("%.0f\xC2\xB0", v * 180.0); },
       "each hit starts the sine up to this far into its cycle");
  card(cv, colX(4), r2, cardW(3), rh, "CLICK", clickCol);
  knob(a, t, cv, KsClickLevel, cx(4), ky(r2), "Level", cell, clickCol, pct, "level of the band-passed noise click");
  knob(a, t, cv, KsClickCut, cx(5), ky(r2), C_("click length", "Cut"), cell, clickCol, [](double v) { return secText(0.0004 * std::exp2((1.0 - v) * 4.0)); },
       "how fast the click dies away");
  knob(a, t, cv, KsClickFreq, cx(6), ky(r2), "Tone", cell, clickCol, [](double v) { return hzText(200.0 * std::exp2(v * 6.5)); },
       "centre of the click's band pass");
  card(cv, colX(7), r2, cardW(2), rh, "PLAY", kickCol);
  {
    const float bx = colX(7) + 10, by = ky(r2) + kKnob * 0.5f - 20, bw = cardW(2) - 20, bh = 40;
    const ImVec2 p0 = cv.p(bx, by), p1 = cv.p(bx + bw, by + bh);
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##playkick", ImVec2(p1.x - p0.x, p1.y - p0.y));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Play kick"));  // K-475 A8c: plays the kick while held
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    lg::face(cv, p0, p1, act, hov, kickCol);
    if (t.isChannel()) keylight::drawFlash(cv.dl, p0, p1, theme::pal().hot, keylight::flashAny(a, t.owner) * (cv.c.dark ? 1.0f : 0.45f), cv.d(4.0f));
    lg::faceLabel(cv, p0, p1, act, hov, kickCol, i18n::tr("Play kick"));
    if (ImGui::IsItemActivated()) a.engine.noteOn(t.owner, 60, 0.9f);
    if (ImGui::IsItemDeactivated()) a.engine.noteOff(t.owner, 60);
    if (hov) a.setHint(i18n::tr("Plays a C5 hit while held"));
    lg::geo("btn", "Play kick", bx, by, bw, bh);
  }

  // Row 3: Noise.
  card(cv, colX(0), r3, cardW(9), rh, "NOISE", noiseCol, "a sampled layer with its own envelope");
  k401fx::combo(a, t, cv, KsNoiseSample, colX(0) + 10, ky(r3) + kKnob * 0.5f - kCtl * 0.5f, colW * 2 - kGap - 20, kCtl);
  knob(a, t, cv, KsNoiseA, cx(2), ky(r3), "Attack", cell, noiseCol, [](double v) { return secText(std::pow(v, 6.0)); }, "rise time of the noise envelope");
  knob(a, t, cv, KsNoiseD, cx(3), ky(r3), "Decay", cell, noiseCol, [](double v) { return secText(std::pow(v, 6.0) + 0.001); },
       "fall time from the peak toward the sustain");
  knob(a, t, cv, KsNoiseS, cx(4), ky(r3), "Sustain", cell, noiseCol, pct, "level the noise settles at");
  knob(a, t, cv, KsNoiseStart, cx(5), ky(r3), C_("start position", "Start"), cell, noiseCol, [](double v) { return pctText(v * 0.5); },
       "where in the noise sample playback starts");
  knob(a, t, cv, KsNoisePitch, cx(6), ky(r3), "Pitch", cell, noiseCol, [](double v) { return fmt("%+.0f st", (4.0 * v - 2.0) * 12.0); },
       "playback rate of the noise sample");
  knob(a, t, cv, KsNoiseFilter, cx(7), ky(r3), "Filter", cell, noiseCol, [](double v) { return hzText(100.0 * std::pow(200.0, v * v)); },
       "low pass on the noise");
  knob(a, t, cv, KsNoiseMix, cx(8), ky(r3), "Mix", cell, noiseCol, [](double v) { return pctText(2.0 * v * v); }, "level of the noise layer");
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::models
