// Gridline — J-19 reference-family editors for the built-in effects: each
// editor sits on its reference panel's grid (form units scaled to the window
// width by skin::Form) with the reference palette roles, drawn with the
// PluginSkin kit.
#include <complex>
#include <map>
#include "../engine/Bitcrush.h"
#include "../engine/ClassicModFx.h"
#include "../engine/FlFilterRef.h"
#include "../engine/FreqShiftRef.h"
#include "../engine/Dsp.h"
#include "../engine/GraphModels.h"
#include "../engine/LiveGraph.h"
#include "../engine/Program.h"
#include "DeviceViews.h"
#include "DuskGridUi.h"
#include "PluginEditorsB2.h"
#include "PluginEditorsCommon.h"
#include "PluginSkin.h"

namespace gl {

using namespace pp;

namespace {

using namespace ed;

void modRule(const dusk::Canvas& cv, float x, float y, float w) {
  const ImVec2 a = cv.p(x, y), b = cv.p(x + w, y);
  cv.dl->AddLine(a, b, cv.c.cardBorder, 1.0f);
  cv.dl->AddLine(ImVec2(a.x, a.y + 1.0f), ImVec2(b.x, b.y + 1.0f), cv.c.cardSheen, 1.0f);
}

void modEngineSwitch(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, bool ref,
                     const char* refHint, const char* legHint) {
  const ParamId pid = t.pid(param);
  const float cw = w * 0.5f, r = cv.d(3.0f);
  const auto& P = theme::pal();
  const char* const lbls[2] = {"Reference", "Legacy"};
  const ImU32 cols[2] = {cv.c.hot, cv.c.mod};
  ImGui::PushID(param);
  for (int i = 0; i < 2; ++i) {
    const bool on = (i == 0) ? ref : !ref;
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i == 0 ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##mod_eng", ImVec2(p1.x - p0.x, p1.y - p0.y)) && !on)
      a.doc.setParam(pid, i == 0 ? 1.0 : 0.0, false);
    const bool hov = ImGui::IsItemHovered();
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
    const ImU32 tc = cols[i];
    if (on) {
      dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, tc, cv.c.dark ? 0.22f : 0.16f),
                      theme::mix(P.surface900, tc, cv.c.dark ? 0.14f : 0.10f), r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(tc, cv.c.dark ? 0.68f : 0.80f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), tc, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
    }
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(9.6f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.6f), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                      on ? tc : hov ? cv.c.text : cv.c.textDim, lbls[i]);
    ImGui::PopFont();
    if (hov) a.setHint(i == 0 ? refHint : legHint);
    ImGui::PopID();
  }
  ImGui::PopID();
}

void modSegTone(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h,
                const char* const* labels, int count, ImU32 toneCol, float fontPt = 9.4f, bool dimmed = false) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return;
  const int n = count > 0 ? std::min(count, static_cast<int>(desc->choices.size())) : static_cast<int>(desc->choices.size());
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  const float cw = w / static_cast<float>(n);
  const float r = cv.d(3.0f);
  const auto& P = theme::pal();
  const ImU32 activeCol = dimmed ? theme::mix(cv.c.textDim, toneCol, 0.42f) : toneCol;
  const ImU32 onTop = theme::mix(P.surface800, activeCol, cv.c.dark ? (dimmed ? 0.14f : 0.22f) : (dimmed ? 0.09f : 0.16f));
  const ImU32 onBot = theme::mix(P.surface900, activeCol, cv.c.dark ? (dimmed ? 0.08f : 0.14f) : (dimmed ? 0.05f : 0.10f));
  const ImU32 onBdr = theme::withAlpha(activeCol, cv.c.dark ? (dimmed ? 0.42f : 0.68f) : (dimmed ? 0.48f : 0.80f));
  ImGui::PushID(param);
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##mseg", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur)
      a.doc.setParam(pid, static_cast<double>(i), false);
    const bool hov = ImGui::IsItemHovered(), on = (i == cur);
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
    if (on) {
      dusk::vgradRect(cv.dl, p0, p1, onTop, onBot, r);
      cv.dl->AddRect(p0, p1, onBdr, r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), activeCol, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
    }
    const char* lbl = labels ? labels[i] : desc->choices[static_cast<size_t>(i)].c_str();
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(fontPt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fontPt), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                      on ? activeCol : hov ? cv.c.text : (dimmed ? cv.c.textFaint : cv.c.textDim), lbl);
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(i)]);
    ImGui::PopID();
  }
  ImGui::PopID();
}

void modToggleTone(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                   ImU32 toneCol, bool dimmed = false) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##mtog", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
  if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  const float r = cv.d(3.0f);
  const auto& P = theme::pal();
  const ImU32 ac = dimmed ? theme::mix(cv.c.textDim, toneCol, 0.42f) : toneCol;
  if (on) {
    dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, ac, cv.c.dark ? (dimmed ? 0.14f : 0.22f) : (dimmed ? 0.09f : 0.16f)),
                    theme::mix(P.surface900, ac, cv.c.dark ? (dimmed ? 0.08f : 0.14f) : (dimmed ? 0.05f : 0.10f)), r);
    cv.dl->AddRect(p0, p1, theme::withAlpha(ac, cv.c.dark ? (dimmed ? 0.42f : 0.68f) : (dimmed ? 0.48f : 0.80f)), r, 0, 1.0f);
    cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), ac, 1.0f);
  } else {
    dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
    cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
    cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
  }
  const ImVec2 lc(p0.x + cv.d(11.0f), (p0.y + p1.y) * 0.5f);
  const float lr = cv.d(3.0f);
  if (on) {
    if (cv.c.dark && !dimmed) cv.dl->AddCircleFilled(lc, lr * 2.0f, theme::withAlpha(ac, 0.25f), 14);
    cv.dl->AddCircleFilled(lc, lr, ac, 14);
  } else {
    cv.dl->AddCircleFilled(lc, lr, cv.c.fieldBg, 14);
    cv.dl->AddCircle(lc, lr, cv.c.textFaint, 14, 1.0f);
  }
  const float fsz = cv.font(9.6f);
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - (on ? cv.d(1.5f) : 0.0f));
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(18.0f), p0.y), ImVec2(p1.x - cv.d(5.0f), p1.y), true);
  cv.dl->AddText(ImVec2(p0.x + cv.d(19.0f), ty), on ? (dimmed ? cv.c.text : cv.c.textHi) : hov ? cv.c.text : (dimmed ? cv.c.textFaint : cv.c.textDim),
                 label);
  cv.dl->PopClipRect();
  ImGui::PopFont();
  if (hov) a.setHint(desc->name + ": " + (on ? "on" : "off") + "   (click to switch)");
  ImGui::PopID();
}

std::string modFmtHzSpaced(double hz) {
  char b[24];
  if (hz >= 10000.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
  else if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.2f kHz", hz / 1000.0);
  else std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return b;
}

std::string modFmtHzCompact(double hz) {
  char b[24];
  if (hz >= 10000.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
  else if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
  else std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return b;
}

// ---------------------------------------------------------------- Flanger (K-401 Batch 3 Option A: Dusk Grid)
// 800 x 566 Stereo Comb Spectrum & Tap-Sweep Lab preserving all 20 real parameters:
//   - Top mode & metering bar: Reference / Legacy engine switch, live polarity status, L/R meters
//   - Upper hero visualisers: exact closed-loop L/R stereo comb transfer function (with HF damping
//     roll-off envelope) beside a live L/R delay-tap sweep scope
//   - 3 signal-stage Dusk Grid cards: Sweep & Modulation (with Sine->Triangle LFO morph preview),
//     Feedback & Polarity (Feed, Damp, Invert Feedback, Invert Wet), Stereo Mix Matrix (Dry, Wet, Cross)
//   - Calm bottom Legacy engine standby dock (all 7 Legacy params editable; activates cleanly in Legacy mode)
double flgLfoMorphSample(double ph, double shape) {
  ph -= std::floor(ph);
  const double sn = std::sin(dsp::kTwoPi * ph);
  const double tr = ph < 0.25 ? ph * 4.0 : ph < 0.75 ? 2.0 - ph * 4.0 : ph * 4.0 - 4.0;
  return sn * (1.0 - shape) + tr * shape;
}

void editorFlangerFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 800.0f, kH = 566.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 40);
  const auto& C = cv.c;
  const ImU32 roseCol = theme::mix(theme::litRole(theme::role::kLfo[7]), C.danger, 0.28f);
  const double sr = a.engine.sampleRate() > 0.0 ? a.engine.sampleRate() : 44100.0;
  // The engine's LFO phase is not published to the UI, so the graphs show the sweep at a fixed reference phase
  // instead of a clock-driven animation that drifts from the sound and stutters when the UI idles.
  const double animT = 0.0;

  const bool ref = ival(st, FlgModel, 1) == 1;
  const float phaseDeg = std::clamp(val(st, FlgPhase, 118.0f), 0.0f, 360.0f);
  const float shape = std::clamp(val(st, FlgShape, 0.0f), 0.0f, 1.0f);
  const bool invWet = bval(st, FlgInvertWet, true);

  // Reference params
  const float delayN = std::clamp(val(st, FlgDelayN, 0.0f), 0.0f, 1.0f);
  const float depthN = std::clamp(val(st, FlgDepthN, 0.4f), 0.0f, 1.0f);
  const float rateN = std::clamp(val(st, FlgRateN, 0.4f), 0.0f, 1.0f);
  const float dampN = std::clamp(val(st, FlgDampN, 0.0f), 0.0f, 1.0f);
  const float feedN = std::clamp(val(st, FlgFeedN, 0.23f), 0.0f, 1.0f);
  const bool invFb = bval(st, FlgInvFb, true);
  const float dryN = std::clamp(val(st, FlgDryN, 0.7f), 0.0f, 1.0f);
  const float wetN = std::clamp(val(st, FlgWetN, 0.6f), 0.0f, 1.0f);
  const float crossN = std::clamp(val(st, FlgCrossN, 0.5f), 0.0f, 1.0f);

  // Legacy params
  const float legDelay = std::clamp(val(st, FlgDelay, 1.5f), 0.1f, 10.0f);
  const float legDepth = std::clamp(val(st, FlgDepth, 0.6f), 0.0f, 1.0f);
  const float legRate = std::clamp(val(st, FlgRate, 0.2f), 0.02f, 5.0f);
  const float legFb = std::clamp(val(st, FlgFeedback, 0.5f), -0.95f, 0.95f);
  const float legMix = std::clamp(val(st, FlgMix, 0.5f), 0.0f, 1.0f);
  const float legDampHz = std::clamp(val(st, FlgDamp, 20000.0f), 500.0f, 20000.0f);
  const float legCross = std::clamp(val(st, FlgCross, 0.0f), 0.0f, 1.0f);

  // Active engine DSP quantities for truthful live visualisers
  const double dMs = ref ? classic::flangerMs(delayN) : static_cast<double>(legDelay);
  const double dpMs = ref ? classic::flangerMs(depthN) : static_cast<double>(legDelay) * static_cast<double>(legDepth) * 2.0;
  const double rtHz = ref ? classic::flangerRateHz(rateN) : static_cast<double>(legRate);
  const double phNow = std::fmod(0.08 + animT * rtHz, 1.0);
  const double phOff = static_cast<double>(phaseDeg) / 360.0;
  const double lfoL = flgLfoMorphSample(phNow, shape);
  const double lfoR = flgLfoMorphSample(phNow + phOff, shape);
  const double tapLMs = dMs + dpMs * (0.5 + 0.5 * lfoL);
  const double tapRMs = dMs + dpMs * (0.5 + 0.5 * lfoR);
  const double tauL = tapLMs * 0.001;
  const double tauR = tapRMs * 0.001;

  const double fbEff = ref ? ((invFb ? -0.98 : 0.98) * static_cast<double>(feedN)) : static_cast<double>(legFb);
  const double lpK = ref ? std::clamp(1.0 - static_cast<double>(dampN), 0.02, 1.0)
                         : (legDampHz < 19900.0 ? std::clamp(1.0 - std::exp(-dsp::kTwoPi * static_cast<double>(legDampHz) / sr), 0.02, 1.0) : 1.0);
  const double dryGain = ref ? static_cast<double>(dryN) : (1.0 - 0.5 * static_cast<double>(legMix));
  const double wetGain = (invWet ? -1.0 : 1.0) * (ref ? static_cast<double>(wetN) : static_cast<double>(legMix));

  auto dimTone = [&](ImU32 col, bool standby) { return standby ? theme::mix(C.textFaint, col, 0.36f) : col; };

  // ---- Top Mode & Metering Bar (y=8, h=32)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) {
    dusk::card(cv, 12, 8, 776, 32);
    dusk::caption(cv, 22, 19, 340, "STEREO COMB");
  }
  if (b2ed::items(t)) {
  modEngineSwitch(a, t, cv, FlgModel, 404, 13, 176, 22, ref,
                  "Reference stereo flanger (nonlinear delay/rate curves, 1-pole damp, dry/wet/cross matrix)",
                  "Legacy flanger engine (linear ms delay, bipolar feedback, Hz damping)");
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 50);  // (the status and meter next to the switch on the header row)
  {
    char badge[44];
    const int fbPct = static_cast<int>(std::lround((ref ? (invFb ? -static_cast<double>(feedN) : static_cast<double>(feedN)) : static_cast<double>(legFb)) * 100.0));
    if (ref) std::snprintf(badge, sizeof badge, "%s \xC2\xB7 FB %+d%%", invWet ? "INV WET" : "STEREO COMB", fbPct);
    else std::snprintf(badge, sizeof badge, "LEGACY \xC2\xB7 FB %+d%%", fbPct);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.2f));
    const ImVec2 bs = ui::TextSizeExact(badge);
    const float by = theme::textTop(ImGui::GetFont(), cv.font(9.2f), cv.p(0, 8).y, cv.d(32.0f));
    cv.dl->AddText(ImVec2(cv.p(752, 0).x - bs.x, by), invWet ? roseCol : (ref ? C.hot : C.mod), badge);
    ImGui::PopFont();
  }
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(cv, 763, 14, 10, 20, outDb, false, 48.0f);  // one bar: the tap is mono
  }
  if (b2ed::inStrip()) return;

  // ---- Hero Visualiser Row (y=48..248, h=200)
  // Left Hero: Stereo Comb-Notch Spectrum (x=12, w=464)
  dusk::card(cv, 12, 48, 464, 200, true);
  {
    const auto sw = dusk::well(cv, 22, 58, 444, 180);
    const ImVec2 sp0 = sw.first, sp1 = sw.second;
    const float ww = sp1.x - sp0.x, hh = sp1.y - sp0.y;
    const float padL = cv.d(28.0f), padR = cv.d(8.0f), padT = cv.d(20.0f), padB = cv.d(17.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    constexpr double kFMin = 40.0, kFMax = 16000.0;
    const double logMin = std::log10(kFMin), logSpan = std::log10(kFMax) - logMin;
    auto fToX = [&](double f) { return sp0.x + padL + static_cast<float>((std::log10(std::clamp(f, kFMin, kFMax)) - logMin) / logSpan) * pw; };
    const float y0 = sp0.y + padT + ph * 0.44f;
    auto dbToY = [&](double db) {
      return std::clamp(y0 - static_cast<float>(db) * (ph * 0.46f / 18.0f), sp0.y + padT + cv.d(2.0f), sp0.y + padT + ph - cv.d(2.0f));
    };

    cv.dl->PushClipRect(ImVec2(sp0.x + 1.0f, sp0.y + 1.0f), ImVec2(sp1.x - 1.0f, sp1.y - 1.0f), true);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (double f : {100.0, 300.0, 1000.0, 3000.0, 10000.0}) {
      const float x = fToX(f);
      dusk::dashedLine(cv.dl, ImVec2(x, sp0.y + padT), ImVec2(x, sp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[12];
      if (f >= 1000.0) std::snprintf(lb, sizeof lb, "%.0fk", f / 1000.0);
      else std::snprintf(lb, sizeof lb, "%.0f", f);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(x - ls.x * 0.5f, sp1.y - cv.d(13.5f)), C.textFaint, lb);
    }
    for (int db : {12, 0, -12, -24}) {
      const float y = dbToY(static_cast<double>(db));
      dusk::dashedLine(cv.dl, ImVec2(sp0.x + padL, y), ImVec2(sp0.x + padL + pw, y), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[12];
      if (db > 0) std::snprintf(lb, sizeof lb, "+%d", db);
      else std::snprintf(lb, sizeof lb, "%d", db);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(sp0.x + padL - cv.d(4.0f) - ls.x, y - ls.y * 0.5f), C.textFaint, lb);
    }
    ImGui::PopFont();

    // Dashed 1-pole HF damping roll-off envelope
    constexpr int kDN = 64;
    ImVec2 dampPts[kDN + 1];
    for (int i = 0; i <= kDN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kDN);
      const double f = kFMin * std::pow(kFMax / kFMin, u);
      const double w = dsp::kTwoPi * f / sr;
      const double dr = 1.0 - (1.0 - lpK) * std::cos(w), di = (1.0 - lpK) * std::sin(w);
      const double mag = lpK / std::max(1e-6, std::hypot(dr, di));
      const double db = 10.0 + 20.0 * std::log10(std::max(0.05, mag));
      dampPts[i] = ImVec2(sp0.x + padL + static_cast<float>(u) * pw, dbToY(db));
    }
    const ImU32 dampCol = theme::withAlpha(roseCol, 0.58f);
    for (int i = 0; i < kDN; i += 2) cv.dl->AddLine(dampPts[i], dampPts[i + 1], dampCol, cv.d(1.1f));

    // Exact closed-loop comb transfer function for L and R
    constexpr int kN = 180;
    ImVec2 ptsL[kN + 1], ptsR[kN + 1];
    auto evalComb = [&](double tau, ImVec2* out) {
      for (int i = 0; i <= kN; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(kN);
        const double f = kFMin * std::pow(kFMax / kFMin, u);
        const double w = dsp::kTwoPi * f / sr;
        const double lpDr = 1.0 - (1.0 - lpK) * std::cos(w), lpDi = (1.0 - lpK) * std::sin(w);
        const double lpDen = std::max(1e-9, lpDr * lpDr + lpDi * lpDi);
        const double lpR = lpK * lpDr / lpDen, lpI = -lpK * lpDi / lpDen;
        const double ang = -dsp::kTwoPi * f * tau;
        const double dR = std::cos(ang), dI = std::sin(ang);
        const double pR = lpR * dR - lpI * dI, pI = lpR * dI + lpI * dR;
        const double denR = 1.0 - fbEff * pR, denI = -fbEff * pI;
        const double denM = std::max(1e-9, denR * denR + denI * denI);
        const double hR = (pR * denR + pI * denI) / denM;
        const double hI = (pI * denR - pR * denI) / denM;
        const double oR = dryGain + wetGain * hR;
        const double oI = wetGain * hI;
        const double mag = std::hypot(oR, oI);
        const double db = std::clamp(20.0 * std::log10(std::max(1e-3, mag)), -24.0, 14.0);
        out[i] = ImVec2(sp0.x + padL + static_cast<float>(u) * pw, dbToY(db));
      }
    };
    evalComb(tauR, ptsR);
    evalComb(tauL, ptsL);
    dusk::fillUnder(cv.dl, ptsL, kN + 1, sp0.y + padT + ph, C.hot, C.dark ? 0.22f : 0.14f, 0.0f, sp0.y + padT);
    cv.dl->AddPolyline(ptsR, kN + 1, theme::withAlpha(C.mod, C.dark ? 0.85f : 0.92f), 0, cv.d(1.35f));
    dusk::glowPoly(cv.dl, ptsL, kN + 1, C.hot, cv.d(1.65f), C.dark);

    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(sp0.x + padL + cv.d(3.0f), sp0.y + cv.d(4.0f)), C.textFaint, "STEREO COMB-NOTCH SPECTRUM");
    char spTag[36];
    const int fbDisp = static_cast<int>(std::lround((ref ? (invFb ? -static_cast<double>(feedN) : static_cast<double>(feedN)) : static_cast<double>(legFb)) * 100.0));
    std::snprintf(spTag, sizeof spTag, "%s \xC2\xB7 FB %+d%%", invWet ? "INV WET" : "NORM WET", fbDisp);
    const ImVec2 ts = ui::TextSizeExact(spTag);
    cv.dl->AddText(ImVec2(sp1.x - padR - ts.x, sp0.y + cv.d(4.0f)), C.hot, spTag);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(sp0);
    ImGui::InvisibleButton("##flg_comb_vis", ImVec2(ww, hh));
    if (ImGui::IsItemHovered())
      a.setHint("Closed-loop stereo comb transfer function (left and right channels; the dashed line is the high-frequency damping roll-off)");
  }

  // Right Hero: L/R Delay-Tap Sweep Scope (x=484, w=304)
  dusk::card(cv, 484, 48, 304, 200);
  {
    const auto tw = dusk::well(cv, 494, 58, 284, 180);
    const ImVec2 tp0 = tw.first, tp1 = tw.second;
    const float ww = tp1.x - tp0.x, hh = tp1.y - tp0.y;
    const float padL = cv.d(36.0f), padR = cv.d(8.0f), padT = cv.d(20.0f), padB = cv.d(17.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    const double peakMs = dMs + dpMs;
    const double stepMs = peakMs <= 4.0 ? 1.0 : peakMs <= 8.0 ? 2.0 : peakMs <= 20.0 ? 5.0 : 10.0;
    const double maxMs = std::max(4.5, std::ceil((peakMs * 1.12) / stepMs) * stepMs);
    auto msToY = [&](double ms) {
      return std::clamp(tp0.y + padT + static_cast<float>(1.0 - ms / maxMs) * ph, tp0.y + padT, tp0.y + padT + ph);
    };

    cv.dl->PushClipRect(ImVec2(tp0.x + 1.0f, tp0.y + 1.0f), ImVec2(tp1.x - 1.0f, tp1.y - 1.0f), true);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (double m = 0.0; m <= maxMs + 1e-6; m += stepMs) {
      const float y = msToY(m);
      dusk::dashedLine(cv.dl, ImVec2(tp0.x + padL, y), ImVec2(tp0.x + padL + pw, y), C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[16];
      std::snprintf(lb, sizeof lb, "%.0f ms", m);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(tp0.x + padL - cv.d(4.0f) - ls.x, y - ls.y * 0.5f), C.textFaint, lb);
    }
    ImGui::PopFont();

    // Shaded active delay sweep band [dMs .. dMs + dpMs]
    const float yBase = msToY(dMs), yTop = msToY(dMs + dpMs);
    cv.dl->AddRectFilled(ImVec2(tp0.x + padL, yTop), ImVec2(tp0.x + padL + pw, std::max(yTop + 2.0f, yBase)),
                         theme::withAlpha(C.hot, C.dark ? 0.07f : 0.09f));
    dusk::dashedLine(cv.dl, ImVec2(tp0.x + padL, yBase), ImVec2(tp0.x + padL + pw, yBase), theme::withAlpha(C.textDim, 0.45f), cv.d(2.0f),
                     cv.d(3.0f));

    constexpr int kTN = 90;
    ImVec2 ptsL[kTN + 1], ptsR[kTN + 1];
    for (int i = 0; i <= kTN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kTN);
      const double msL = dMs + dpMs * (0.5 + 0.5 * flgLfoMorphSample(u * 2.0, shape));
      const double msR = dMs + dpMs * (0.5 + 0.5 * flgLfoMorphSample(u * 2.0 + phOff, shape));
      const float x = tp0.x + padL + static_cast<float>(u) * pw;
      ptsL[i] = ImVec2(x, msToY(msL));
      ptsR[i] = ImVec2(x, msToY(msR));
    }
    for (int i = 0; i < kTN; i += 2) cv.dl->AddLine(ptsR[i], ptsR[i + 1], theme::withAlpha(C.mod, 0.90f), cv.d(1.45f));
    dusk::glowPoly(cv.dl, ptsL, kTN + 1, C.hot, cv.d(1.75f), C.dark);

    // Live playhead cursor synchronized with Comb Spectrum snapshot
    const float uNow = static_cast<float>(phNow * 0.5);
    const float xNow = tp0.x + padL + uNow * pw;
    cv.dl->AddLine(ImVec2(xNow, tp0.y + padT), ImVec2(xNow, tp0.y + padT + ph), theme::withAlpha(C.textDim, 0.35f), 1.0f);
    dusk::glowDot(cv.dl, ImVec2(xNow, msToY(tapRMs)), cv.d(2.8f), C.mod, C.dark);
    dusk::glowDot(cv.dl, ImVec2(xNow, msToY(tapLMs)), cv.d(3.2f), C.hot, C.dark);

    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(tp0.x + padL + cv.d(2.0f), tp0.y + cv.d(4.0f)), C.textFaint, "L/R DELAY TAP SWEEP");
    char rngTag[32];
    std::snprintf(rngTag, sizeof rngTag, "%.2f \xE2\x86\x92 %.2f ms", dMs, dMs + dpMs);
    const ImVec2 rs = ui::TextSizeExact(rngTag);
    cv.dl->AddText(ImVec2(tp1.x - padR - rs.x, tp0.y + cv.d(4.0f)), C.hot, rngTag);
    ImGui::PopFont();

    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const float fy = tp1.y - cv.d(13.5f);
    cv.dl->AddText(ImVec2(tp0.x + padL, fy), C.hot, "L SOLID");
    char rPh[24];
    std::snprintf(rPh, sizeof rPh, "R +%d deg", static_cast<int>(std::lround(phaseDeg)));
    const ImVec2 rps = ui::TextSizeExact(rPh);
    cv.dl->AddText(ImVec2(tp0.x + padL + pw * 0.50f - rps.x * 0.5f, fy), C.mod, rPh);
    char rtBuf[16];
    std::snprintf(rtBuf, sizeof rtBuf, "%.2f Hz", rtHz);
    const ImVec2 rts = ui::TextSizeExact(rtBuf);
    cv.dl->AddText(ImVec2(tp1.x - padR - rts.x, fy), C.textDim, rtBuf);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(tp0);
    ImGui::InvisibleButton("##flg_tap_vis", ImVec2(ww, hh));
    if (ImGui::IsItemHovered()) a.setHint("Live L/R modulated delay-line tap trajectories (0 to 20 ms sweep range)");
  }

  // ---- Middle Row: 3 Dusk Grid Signal-Stage Cards (y=256..446, h=190)
  auto fmtRefMs = [](double v) {
    const double ms = classic::flangerMs(v);
    char b[16];
    if (ms >= 9.95) std::snprintf(b, sizeof b, "%.1f ms", ms);
    else std::snprintf(b, sizeof b, "%.2f ms", ms);
    return std::string(b);
  };
  auto fmtRefHz = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.2f Hz", classic::flangerRateHz(v));
    return std::string(b);
  };
  auto fmtPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
    return std::string(b);
  };
  auto fmtDeg = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%d deg", static_cast<int>(std::lround(v)));
    return std::string(b);
  };

  // Card 1: SWEEP & MODULATION (x=12, w=304)
  dusk::card(cv, 12, 256, 304, 190);
  dusk::cardStripe(cv, 12, 256, 304, dimTone(C.hot, !ref));
  {
    char swRight[32];
    std::snprintf(swRight, sizeof swRight, "%.2f + %.2f ms", dMs, dpMs);
    dusk::caption(cv, 24, 266, 280, "SWEEP & MODULATION", swRight, ref ? C.hot : C.mod);
  }
  dusk::knob(a, t, cv, FlgDelayN, 62, 286, 34, "Delay", 76, dimTone(C.hot, !ref), ref, fmtRefMs);
  dusk::knob(a, t, cv, FlgDepthN, 163, 286, 34, "Depth", 76, dimTone(C.hot, !ref), ref, fmtRefMs);
  dusk::knob(a, t, cv, FlgRateN, 264, 286, 34, "Rate", 76, dimTone(C.mod, !ref), false, fmtRefHz);
  // Shared modulation knobs (active in BOTH Reference & Legacy)
  dusk::knob(a, t, cv, FlgPhase, 62, 364, 28, "Phase", 76, C.mod, false, fmtDeg);
  dusk::knob(a, t, cv, FlgShape, 142, 364, 28, "LFO Shape", 76, C.mod, false, fmtPct);
  // Inline LFO Morph preview well
  {
    const auto lwell = dusk::well(cv, 188, 364, 116, 66);
    const ImVec2 lp0 = lwell.first, lp1 = lwell.second;
    const float lw = lp1.x - lp0.x, lh = lp1.y - lp0.y;
    const float padX = cv.d(5.0f), padT = cv.d(19.0f), padB = cv.d(6.0f);
    const float cy = lp0.y + padT + (lh - padT - padB) * 0.5f;
    const float amp = (lh - padT - padB) * 0.42f;
    cv.dl->PushClipRect(ImVec2(lp0.x + 1.0f, lp0.y + 1.0f), ImVec2(lp1.x - 1.0f, lp1.y - 1.0f), true);
    dusk::dashedLine(cv.dl, ImVec2(lp0.x + padX, cy), ImVec2(lp1.x - padX, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
    constexpr int kLN = 56;
    ImVec2 pts[kLN + 1];
    for (int i = 0; i <= kLN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kLN);
      const double v = flgLfoMorphSample(u * 1.5, shape);
      pts[i] = ImVec2(lp0.x + padX + static_cast<float>(u) * (lw - padX * 2.0f), cy - static_cast<float>(v) * amp);
    }
    dusk::fillUnder(cv.dl, pts, kLN + 1, cy, C.mod, C.dark ? 0.22f : 0.14f, 0.0f, lp0.y + padT);
    dusk::glowPoly(cv.dl, pts, kLN + 1, C.mod, cv.d(1.5f), C.dark);
    char lfoCap[48];
    const int shPct = static_cast<int>(std::lround(shape * 100.0f));
    if (shPct == 0) std::snprintf(lfoCap, sizeof lfoCap, "LFO MORPH \xC2\xB7 SINE");
    else if (shPct >= 100) std::snprintf(lfoCap, sizeof lfoCap, "LFO MORPH \xC2\xB7 TRI");
    else std::snprintf(lfoCap, sizeof lfoCap, "LFO MORPH \xC2\xB7 %d%% TRI", shPct);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(lp0.x + cv.d(5.0f), lp0.y + cv.d(4.0f)), C.textFaint, lfoCap);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // Card 2: FEEDBACK & POLARITY (x=324, w=232)
  dusk::card(cv, 324, 256, 232, 190);
  dusk::cardStripe(cv, 324, 256, 232, roseCol);
  {
    const char* fbMode = !ref ? "LEGACY FB" : invFb ? "HOLLOW JET" : (feedN >= 0.5f ? "METALLIC" : "RESONANT");
    dusk::caption(cv, 336, 266, 208, "FEEDBACK & POLARITY", fbMode, ref ? roseCol : C.textDim);
  }
  auto fmtRefFeed = [invFb](double v) {
    const int p = static_cast<int>(std::lround(v * 100.0));
    char b[16];
    if (p == 0) std::snprintf(b, sizeof b, "0%%");
    else std::snprintf(b, sizeof b, "%c%d%%", invFb ? '-' : '+', p);
    return std::string(b);
  };
  dusk::knob(a, t, cv, FlgFeedN, 384, 286, 36, "Feed", 84, dimTone(roseCol, !ref), ref, fmtRefFeed);
  dusk::knob(a, t, cv, FlgDampN, 496, 286, 36, "Damp", 84, dimTone(C.mod, !ref), false, fmtPct);
  modToggleTone(a, t, cv, FlgInvFb, 336, 368, 208, 26, "Invert Feedback (Odd Comb)", roseCol, !ref);
  modToggleTone(a, t, cv, FlgInvertWet, 336, 402, 208, 26, "Invert Wet & Cross Output", roseCol, false);

  // Card 3: STEREO MIX MATRIX (x=564, w=224)
  dusk::card(cv, 564, 256, 224, 190);
  dusk::cardStripe(cv, 564, 256, 224, dimTone(C.led, !ref));
  dusk::caption(cv, 576, 266, 200, "STEREO MIX MATRIX", "L \xE2\x86\x94 R CROSS", ref ? C.led : C.textDim);
  dusk::knob(a, t, cv, FlgDryN, 608, 288, 34, "Dry", 66, dimTone(theme::pal().knobFill, !ref), false, fmtPct);
  dusk::knob(a, t, cv, FlgWetN, 676, 288, 34, "Wet", 66, dimTone(C.led, !ref), ref, fmtPct);
  dusk::knob(a, t, cv, FlgCrossN, 744, 288, 34, "Cross", 66, dimTone(C.mod, !ref), false, fmtPct);
  {
    char wetVal[32], crVal[20];
    const float activeWet = ref ? wetN : legMix;
    const float activeCross = ref ? crossN : legCross;
    std::snprintf(wetVal, sizeof wetVal, "%s \xC2\xB7 %d%%", invWet ? "Inverted" : "Normal", static_cast<int>(std::lround(activeWet * 100.0f)));
    std::snprintf(crVal, sizeof crVal, "%d%%", static_cast<int>(std::lround(activeCross * 100.0f)));
    dusk::readout(cv, 576, 368, 200, 26, "Wet Path", wetVal, activeWet, C.led, false, 0, false);
    dusk::readout(cv, 576, 402, 200, 26, "L \xE2\x86\x94 R Cross-Feed", crVal, activeCross, C.mod, false, 0, false);
  }

  // ---- Bottom Row: Legacy Engine Dock — all 7 Legacy params editable (y=454..554, h=100)
  if (ref) {
    dusk::subCard(cv, 12, 454, 776, 100);
    dusk::caption(cv, 24, 463, 752, "LEGACY ENGINE PARAMETERS", "STANDBY (REFERENCE ACTIVE)", C.textFaint);
  } else {
    dusk::card(cv, 12, 454, 776, 100, true);
    dusk::cardStripe(cv, 12, 454, 776, C.mod);
    dusk::caption(cv, 24, 463, 752, "LEGACY ENGINE PARAMETERS", "ACTIVE ENGINE", C.mod);
  }
  auto fmtLegMs = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.1f ms", v);
    return std::string(b);
  };
  auto fmtLegRate = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.2f Hz", v);
    return std::string(b);
  };
  auto fmtSignedPct = [](double v) {
    const int p = static_cast<int>(std::lround(v * 100.0));
    char b[16];
    if (p == 0) std::snprintf(b, sizeof b, "0%%");
    else std::snprintf(b, sizeof b, "%+d%%", p);
    return std::string(b);
  };
  dusk::knob(a, t, cv, FlgDelay, 74, 486, 26, "Delay", 92, dimTone(C.hot, ref), !ref, fmtLegMs);
  dusk::knob(a, t, cv, FlgDepth, 182, 486, 26, "Depth", 92, dimTone(C.hot, ref), false, fmtPct);
  dusk::knob(a, t, cv, FlgRate, 290, 486, 26, "Rate", 92, dimTone(C.mod, ref), false, fmtLegRate);
  dusk::knob(a, t, cv, FlgFeedback, 398, 486, 26, "Feedback", 92, dimTone(roseCol, ref), false, fmtSignedPct);
  dusk::knob(a, t, cv, FlgMix, 506, 486, 26, "Mix", 92, dimTone(C.led, ref), false, fmtPct);
  dusk::knob(a, t, cv, FlgDamp, 614, 486, 26, "Damp", 92, dimTone(C.mod, ref), false, modFmtHzCompact);
  dusk::knob(a, t, cv, FlgCross, 722, 486, 26, "Cross", 92, dimTone(C.led, ref), false, fmtPct);

  dusk::end(cv);
}

// ================================================================ shared helpers
// A reference panel placed at the cursor: scaled to the editor width but capped
// at `maxScale` (small reference panels would otherwise grow huge) and centred;
// the skin's panel fills the whole editor width behind it.
struct Frame {
  ImVec2 c;
  float w = 0, formW = 0, formH = 0;
  skin::Form F;
  Frame(float width, float fw, float fh, float maxScale, const skin::Skin& k) : c(ImGui::GetCursorScreenPos()), w(width), formW(fw), formH(fh) {
    float s = std::min(width / fw, maxScale);
    F = skin::Form{ImVec2(std::round(c.x + (width - fw * s) * 0.5f), c.y), s};
    skin::panel(ImGui::GetWindowDrawList(), c, ImVec2(c.x + w, c.y + fh * s), k, 4);
  }
  void end() const {
    ImGui::SetCursorScreenPos(c);
    ImGui::Dummy(ImVec2(w, formH * F.s));
  }
};

// Small-caps label centred on a form x.
[[maybe_unused]] void flabel(ImDrawList* dl, const skin::Form& F, float cx, float y, const skin::Skin& k, const char* text, float px = 8.0f) {
  skin::label(dl, F.p(cx, 0).x, F.p(0, y).y, text, k.textDim, F.font(px));
}

// ================================================================ Phaser (K-401 Batch 3 Option A: Dusk Grid)
// 800 x 616 Multi-Stage Notch Spectrum & LFO Phase Lab preserving all 23 real parameters:
//   - Top mode & metering bar: Reference / Legacy engine switch, stage/notch summary, L/R meters
//   - Upper hero visualisers: exact N-stage cascaded all-pass notch Bode response (L/R stereo-offset
//     notches sweeping across Min/Max corner band) beside L/R stereo LFO phase sweep scope
//   - 3 focused Reference synthesis bays: Sweep & Depth Range, All-Pass Cascade (with clickable
//     23-stage active LED ladder), Blend & Output (with live auto-compensated gain readout)
//   - Calm bottom Legacy engine standby dock (all 13 Legacy params editable; activates cleanly in Legacy mode)
double phsApCornerHz(double dCoeff, double sr) {
  const double d = std::clamp(dCoeff, 0.0, 0.998);
  return (sr / dsp::kPi) * std::atan((1.0 - d) / (1.0 + d));
}

double phsEvalRefDb(double f, double dCoeff, int stages, double fb, double dry, double gain, double sr) {
  const double w = dsp::kTwoPi * f / sr;
  const double c = -std::clamp(dCoeff, 0.0, 0.998);
  const double cw = std::cos(w), sw = std::sin(w);
  const double phi1 = std::atan2(-sw, c + cw) - std::atan2(-c * sw, 1.0 + c * cw);
  const double phiN = static_cast<double>(stages) * phi1;
  const double aR = std::cos(phiN), aI = std::sin(phiN);
  const double g = 0.99 * std::clamp(fb, 0.0, 1.0);
  const double denR = 1.0 - g * aR, denI = -g * aI;
  const double denM = std::max(1e-9, denR * denR + denI * denI);
  const double hR = (aR * denR + aI * denI) / denM;
  const double hI = (aI * denR - aR * denI) / denM;
  const double G = 2.0 * gain * std::sqrt(std::max(0.01, 1.0 - fb * fb));
  const double oR = (dry + (1.0 - dry) * hR) * G;
  const double oI = ((1.0 - dry) * hI) * G;
  return std::clamp(20.0 * std::log10(std::max(1e-4, std::hypot(oR, oI))), -28.0, 14.0);
}

double phsEvalLegacyDb(double f, double apFreqHz, int stages, double fb, double mix, double outGain, double sr) {
  const double w = dsp::kTwoPi * f / sr;
  const double fc = std::clamp(apFreqHz, 20.0, sr * 0.45);
  const double tn = std::tan(dsp::kPi * fc / sr);
  const double a = (tn - 1.0) / (tn + 1.0);
  const double cw = std::cos(w), sw = std::sin(w);
  const double phi1 = std::atan2(-sw, a + cw) - std::atan2(-a * sw, 1.0 + a * cw);
  const double phiN = static_cast<double>(stages) * phi1;
  const double aR = std::cos(phiN), aI = std::sin(phiN);
  const double denR = 1.0 - fb * aR, denI = -fb * aI;
  const double denM = std::max(1e-9, denR * denR + denI * denI);
  const double hR = (aR * denR + aI * denI) / denM;
  const double hI = (aI * denR - aR * denI) / denM;
  const double oR = ((1.0 - 0.5 * mix) + mix * hR) * outGain;
  const double oI = (mix * hI) * outGain;
  return std::clamp(20.0 * std::log10(std::max(1e-4, std::hypot(oR, oI))), -28.0, 14.0);
}

void editorPhaserFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 800.0f, kH = 616.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 40);
  const auto& C = cv.c;
  const ImU32 violetCol = theme::mix(theme::litRole(theme::role::kLfo[0]), theme::litRole(theme::role::kSlice), 0.35f);
  const ImU32 roseCol = theme::mix(theme::litRole(theme::role::kLfo[7]), C.danger, 0.28f);
  const double sr = a.engine.sampleRate() > 0.0 ? a.engine.sampleRate() : 44100.0;
  const double animT = 0.0;  // fixed reference phase: the engine's LFO phase is not published to the UI

  // Engine switch
  const bool ref = ival(st, PhsModel, 1) == 1;

  // Reference params (9)
  const float sweepN = std::clamp(val(st, PhsSweepN, 0.5f), 0.0f, 1.0f);
  const bool rangeLarge = ival(st, PhsRangeLarge, 0) == 1;
  const float depthMin = std::clamp(val(st, PhsDepthMin, 0.1f), 0.0f, 1.0f);
  const float depthMax = std::clamp(val(st, PhsDepthMax, 0.8f), 0.0f, 1.0f);
  const float stereoN = std::clamp(val(st, PhsStereoN, 0.5f), 0.0f, 1.0f);
  const int stagesN = std::clamp(ival(st, PhsStagesN, 8), 3, 23);
  const float fbN = std::clamp(val(st, PhsFeedbackN, 0.4f), 0.0f, 1.0f);
  const float dryN = std::clamp(val(st, PhsDryN, 0.5f), 0.0f, 1.0f);
  const float gainN = std::clamp(val(st, PhsGainN, 0.8f), 0.0f, 1.0f);

  // Legacy params (13)
  static const int kLegStageTable[9] = {2, 4, 6, 8, 10, 12, 16, 20, 24};
  const int legStages = kLegStageTable[std::clamp(ival(st, PhsStages, 2), 0, 8)];
  const float legRate = std::clamp(val(st, PhsRate, 0.4f), 0.02f, 8.0f);
  const float legDepth = std::clamp(val(st, PhsDepth, 0.7f), 0.0f, 1.0f);
  const float legCenter = std::clamp(val(st, PhsCenter, 800.0f), 100.0f, 5000.0f);
  const float legFb = std::clamp(val(st, PhsFeedback, 0.4f), -0.9f, 0.9f);
  const float legMix = std::clamp(val(st, PhsMix, 0.5f), 0.0f, 1.0f);
  const bool legMinMax = ival(st, PhsRangeMode, 0) == 1;
  const float legMinF = std::clamp(val(st, PhsMinFreq, 200.0f), 20.0f, 20000.0f);
  const float legMaxF = std::max(legMinF, std::clamp(val(st, PhsMaxFreq, 3000.0f), 20.0f, 20000.0f));
  const float legStereoDeg = std::clamp(val(st, PhsStereo, 90.0f), 0.0f, 180.0f);
  const float legOutDb = std::clamp(val(st, PhsOutGain, 0.0f), -24.0f, 6.0f);
  const bool legTri = ival(st, PhsShape, 0) == 1;
  const bool legManual = bval(st, PhsManual, false);

  // Active engine DSP quantities
  const double refRateHz = classic::phaserRateHz(sweepN, rangeLarge);
  const double activeRateHz = ref ? refRateHz : static_cast<double>(legRate);
  const double activeStereoDeg = ref ? static_cast<double>(stereoN) * 180.0 : static_cast<double>(legStereoDeg);
  const double phOff = activeStereoDeg / 360.0;
  const int activeStages = ref ? stagesN : legStages;
  const int activeNotches = activeStages / 2;
  const double autoCompGain = 2.0 * static_cast<double>(gainN) * std::sqrt(std::max(0.0, 1.0 - static_cast<double>(fbN) * static_cast<double>(fbN)));

  // Corner sweep band [fLo .. fHi]
  const double refFa = phsApCornerHz(depthMin, sr), refFb = phsApCornerHz(depthMax, sr);
  const double refFLo = std::min(refFa, refFb), refFHi = std::max(refFa, refFb);
  const double legFLo = std::clamp(legMinMax ? static_cast<double>(legMinF) : static_cast<double>(legCenter) * std::pow(2.0, -2.0 * legDepth), 20.0, sr * 0.45);
  const double legFHi = std::clamp(legMinMax ? static_cast<double>(legMaxF) : static_cast<double>(legCenter) * std::pow(2.0, 2.0 * legDepth), legFLo, sr * 0.45);
  const double bandLo = ref ? refFLo : legFLo;
  const double bandHi = ref ? refFHi : legFHi;

  // Instantaneous animated L/R LFO state
  const double phNow = std::fmod(0.06 + animT * activeRateHz, 1.0);
  auto lfoUni = [&](double ph) {
    ph -= std::floor(ph);
    if (!ref && legManual) return 0.0;
    if (!ref && legTri) {
      const double tr = ph < 0.25 ? ph * 4.0 : ph < 0.75 ? 2.0 - ph * 4.0 : ph * 4.0 - 4.0;
      return 0.5 + 0.5 * tr;
    }
    return 0.5 * (1.0 + std::sin(dsp::kTwoPi * ph));
  };
  const double uL = lfoUni(phNow);
  const double uR = lfoUni(phNow + phOff);
  const double dL = static_cast<double>(depthMin) + uL * (static_cast<double>(depthMax) - static_cast<double>(depthMin));
  const double dR = static_cast<double>(depthMin) + uR * (static_cast<double>(depthMax) - static_cast<double>(depthMin));
  const double fLegL = legFLo * std::pow(std::max(1.0, legFHi / std::max(1.0, legFLo)), uL);
  const double fLegR = legFLo * std::pow(std::max(1.0, legFHi / std::max(1.0, legFLo)), uR);
  const double legOutLin = dsp::dbToGain(legOutDb);

  auto dimTone = [&](ImU32 col, bool standby) { return standby ? theme::mix(C.textFaint, col, 0.36f) : col; };

  // ---- Top Mode & Metering Bar (y=8, h=32)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) {
    dusk::card(cv, 12, 8, 776, 32);
    dusk::caption(cv, 22, 19, 360, "MULTI-STAGE ALL-PASS");
  }
  if (b2ed::items(t)) {
  modEngineSwitch(a, t, cv, PhsModel, 404, 13, 176, 22, ref,
                  "Reference all-pass phaser (3-23 stages, auto-compensated feedback gain)",
                  "Legacy phaser engine (2-24 stages, Centre+Depth or Min/Max sweep, Sine/Triangle LFO)");
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 40);
  {
    char badge[44];
    std::snprintf(badge, sizeof badge, "%d-STAGE \xC2\xB7 %d %s", activeStages, activeNotches, activeNotches == 1 ? "NOTCH" : "NOTCHES");
    ImGui::PushFont(app().fontMonoBold, cv.font(9.2f));
    const ImVec2 bs = ui::TextSizeExact(badge);
    const float by = theme::textTop(ImGui::GetFont(), cv.font(9.2f), cv.p(0, 8).y, cv.d(32.0f));
    cv.dl->AddText(ImVec2(cv.p(752, 0).x - bs.x, by), ref ? C.hot : C.mod, badge);
    ImGui::PopFont();
  }
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(cv, 763, 14, 10, 20, outDb, false, 48.0f);  // one bar: the tap is mono
  }
  if (b2ed::inStrip()) return;

  // ---- Row 1: Hero Visualisers (y=48..248, h=200)
  // Left Hero: Multi-Stage All-Pass Notch Bode Plot (x=12, w=488)
  dusk::card(cv, 12, 48, 488, 200, true);
  {
    const auto bw = dusk::well(cv, 22, 58, 468, 180);
    const ImVec2 bp0 = bw.first, bp1 = bw.second;
    const float ww = bp1.x - bp0.x, hh = bp1.y - bp0.y;
    const float padL = cv.d(28.0f), padR = cv.d(8.0f), padT = cv.d(20.0f), padB = cv.d(17.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    constexpr double kFMin = 30.0, kFMax = 18000.0;
    const double logMin = std::log10(kFMin), logSpan = std::log10(kFMax) - logMin;
    auto fToX = [&](double f) { return bp0.x + padL + static_cast<float>((std::log10(std::clamp(f, kFMin, kFMax)) - logMin) / logSpan) * pw; };
    const float y0 = bp0.y + padT + ph * 0.36f;
    auto dbToY = [&](double db) {
      return std::clamp(y0 - static_cast<float>(db) * (ph * 0.56f / 24.0f), bp0.y + padT + cv.d(2.0f), bp0.y + padT + ph - cv.d(2.0f));
    };

    cv.dl->PushClipRect(ImVec2(bp0.x + 1.0f, bp0.y + 1.0f), ImVec2(bp1.x - 1.0f, bp1.y - 1.0f), true);
    // Shaded corner-frequency sweep zone [bandLo .. bandHi]
    const float xLo = fToX(bandLo), xHi = fToX(bandHi);
    cv.dl->AddRectFilled(ImVec2(xLo, bp0.y + padT), ImVec2(std::max(xLo + 2.0f, xHi), bp0.y + padT + ph),
                         theme::withAlpha(violetCol, C.dark ? 0.09f : 0.11f));
    dusk::dashedLine(cv.dl, ImVec2(xLo, bp0.y + padT), ImVec2(xLo, bp0.y + padT + ph), theme::withAlpha(violetCol, 0.55f), cv.d(2.5f), cv.d(2.5f));
    dusk::dashedLine(cv.dl, ImVec2(xHi, bp0.y + padT), ImVec2(xHi, bp0.y + padT + ph), theme::withAlpha(violetCol, 0.55f), cv.d(2.5f), cv.d(2.5f));

    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (double f : {60.0, 200.0, 1000.0, 4000.0, 12000.0}) {
      const float x = fToX(f);
      dusk::dashedLine(cv.dl, ImVec2(x, bp0.y + padT), ImVec2(x, bp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[12];
      if (f >= 1000.0) std::snprintf(lb, sizeof lb, "%.0fk", f / 1000.0);
      else std::snprintf(lb, sizeof lb, "%.0f", f);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(x - ls.x * 0.5f, bp1.y - cv.d(13.5f)), C.textFaint, lb);
    }
    for (int db : {12, 0, -12, -24}) {
      const float y = dbToY(static_cast<double>(db));
      dusk::dashedLine(cv.dl, ImVec2(bp0.x + padL, y), ImVec2(bp0.x + padL + pw, y), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[12];
      if (db > 0) std::snprintf(lb, sizeof lb, "+%d", db);
      else std::snprintf(lb, sizeof lb, "%d", db);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(bp0.x + padL - cv.d(4.0f) - ls.x, y - ls.y * 0.5f), C.textFaint, lb);
    }
    ImGui::PopFont();

    constexpr int kN = 200;
    ImVec2 ptsL[kN + 1], ptsR[kN + 1];
    double dbL[kN + 1];
    for (int i = 0; i <= kN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kN);
      const double f = kFMin * std::pow(kFMax / kFMin, u);
      const double mL = ref ? phsEvalRefDb(f, dL, stagesN, fbN, dryN, gainN, sr)
                            : phsEvalLegacyDb(f, fLegL, legStages, legFb, legMix, legOutLin, sr);
      const double mR = ref ? phsEvalRefDb(f, dR, stagesN, fbN, dryN, gainN, sr)
                            : phsEvalLegacyDb(f, fLegR, legStages, legFb, legMix, legOutLin, sr);
      dbL[i] = mL;
      const float x = bp0.x + padL + static_cast<float>(u) * pw;
      ptsL[i] = ImVec2(x, dbToY(mL));
      ptsR[i] = ImVec2(x, dbToY(mR));
    }
    dusk::fillUnder(cv.dl, ptsL, kN + 1, bp0.y + padT + ph, C.hot, C.dark ? 0.22f : 0.14f, 0.0f, bp0.y + padT);
    cv.dl->AddPolyline(ptsR, kN + 1, theme::withAlpha(C.mod, C.dark ? 0.85f : 0.92f), 0, cv.d(1.35f));
    dusk::glowPoly(cv.dl, ptsL, kN + 1, C.hot, cv.d(1.7f), C.dark);

    // Glowing notch pole markers snapped to exact local minima of L response
    int drawnNotches = 0;
    for (int i = 1; i < kN && drawnNotches < 12; ++i) {
      if (dbL[i] < dbL[i - 1] && dbL[i] < dbL[i + 1] && dbL[i] < -4.0) {
        dusk::glowDot(cv.dl, ptsL[i], cv.d(2.6f), C.hot, C.dark);
        ++drawnNotches;
      }
    }

    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    char hdL[48], hdR[36];
    std::snprintf(hdL, sizeof hdL, "%d-STAGE ALL-PASS NOTCH RESPONSE", activeStages);
    cv.dl->AddText(ImVec2(bp0.x + padL + cv.d(3.0f), bp0.y + cv.d(4.0f)), C.textFaint, hdL);
    const int fbDisp = static_cast<int>(std::lround((ref ? static_cast<double>(fbN) : static_cast<double>(legFb)) * 100.0));
    if (ref) std::snprintf(hdR, sizeof hdR, "%d %s \xC2\xB7 FB %d%%", activeNotches, activeNotches == 1 ? "NOTCH" : "NOTCHES", fbDisp);
    else std::snprintf(hdR, sizeof hdR, "%d %s \xC2\xB7 FB %+d%%", activeNotches, activeNotches == 1 ? "NOTCH" : "NOTCHES", fbDisp);
    const ImVec2 rs = ui::TextSizeExact(hdR);
    cv.dl->AddText(ImVec2(bp1.x - padR - rs.x, bp0.y + cv.d(4.0f)), C.hot, hdR);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(bp0);
    ImGui::InvisibleButton("##phs_bode_vis", ImVec2(ww, hh));
    if (ImGui::IsItemHovered())
      a.setHint("Cascaded 1st-order all-pass notch Bode response (left and right channels; the shaded band is the corner sweep range)");
  }

  // Right Hero: LFO Phase Sweep Scope (x=508, w=280)
  dusk::card(cv, 508, 48, 280, 200);
  {
    const auto lwell = dusk::well(cv, 518, 58, 260, 180);
    const ImVec2 lp0 = lwell.first, lp1 = lwell.second;
    const float ww = lp1.x - lp0.x, hh = lp1.y - lp0.y;
    const float padL = cv.d(32.0f), padR = cv.d(8.0f), padT = cv.d(20.0f), padB = cv.d(17.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    const double loD = ref ? std::min(static_cast<double>(depthMin), static_cast<double>(depthMax)) : (0.5 - 0.5 * legDepth);
    const double hiD = ref ? std::max(static_cast<double>(depthMin), static_cast<double>(depthMax)) : (0.5 + 0.5 * legDepth);
    auto dToY = [&](double v) { return lp0.y + padT + static_cast<float>(1.0 - std::clamp(v, 0.0, 1.0)) * ph; };

    cv.dl->PushClipRect(ImVec2(lp0.x + 1.0f, lp0.y + 1.0f), ImVec2(lp1.x - 1.0f, lp1.y - 1.0f), true);
    const float yMin = dToY(loD), yMax = dToY(hiD);
    cv.dl->AddRectFilled(ImVec2(lp0.x + padL, yMax), ImVec2(lp0.x + padL + pw, std::max(yMax + 2.0f, yMin)),
                         theme::withAlpha(violetCol, C.dark ? 0.09f : 0.11f));
    dusk::dashedLine(cv.dl, ImVec2(lp0.x + padL, yMax), ImVec2(lp0.x + padL + pw, yMax), theme::withAlpha(violetCol, 0.55f), cv.d(2.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(lp0.x + padL, yMin), ImVec2(lp0.x + padL + pw, yMin), theme::withAlpha(violetCol, 0.55f), cv.d(2.0f), cv.d(3.0f));

    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    char hiLbl[12], loLbl[12];
    std::snprintf(hiLbl, sizeof hiLbl, "%d%%", static_cast<int>(std::lround(hiD * 100.0)));
    std::snprintf(loLbl, sizeof loLbl, "%d%%", static_cast<int>(std::lround(loD * 100.0)));
    const ImVec2 hs = ui::TextSizeExact(hiLbl), ls = ui::TextSizeExact(loLbl);
    cv.dl->AddText(ImVec2(lp0.x + padL - cv.d(4.0f) - hs.x, std::max(lp0.y + padT, yMax - hs.y * 0.5f)), violetCol, hiLbl);
    if (std::fabs(yMin - yMax) > cv.d(12.0f))
      cv.dl->AddText(ImVec2(lp0.x + padL - cv.d(4.0f) - ls.x, std::min(lp0.y + padT + ph - ls.y, yMin - ls.y * 0.5f)), violetCol, loLbl);
    ImGui::PopFont();

    constexpr int kLN = 84;
    ImVec2 ptsL[kLN + 1], ptsR[kLN + 1];
    for (int i = 0; i <= kLN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kLN);
      const double vL = loD + lfoUni(u * 1.5) * (hiD - loD);
      const double vR = loD + lfoUni(u * 1.5 + phOff) * (hiD - loD);
      const float x = lp0.x + padL + static_cast<float>(u) * pw;
      ptsL[i] = ImVec2(x, dToY(vL));
      ptsR[i] = ImVec2(x, dToY(vR));
    }
    for (int i = 0; i < kLN; i += 2) cv.dl->AddLine(ptsR[i], ptsR[i + 1], theme::withAlpha(C.mod, 0.90f), cv.d(1.4f));
    dusk::glowPoly(cv.dl, ptsL, kLN + 1, C.hot, cv.d(1.7f), C.dark);

    const float xNow = lp0.x + padL + static_cast<float>(phNow / 1.5) * pw;
    const double curL = loD + uL * (hiD - loD), curR = loD + uR * (hiD - loD);
    cv.dl->AddLine(ImVec2(xNow, lp0.y + padT), ImVec2(xNow, lp0.y + padT + ph), theme::withAlpha(C.textDim, 0.32f), 1.0f);
    dusk::glowDot(cv.dl, ImVec2(xNow, dToY(curR)), cv.d(2.7f), C.mod, C.dark);
    dusk::glowDot(cv.dl, ImVec2(xNow, dToY(curL)), cv.d(3.1f), C.hot, C.dark);

    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(lp0.x + padL + cv.d(2.0f), lp0.y + cv.d(4.0f)), C.textFaint, "LFO PHASE SWEEP (L/R)");
    char rtTag[28];
    std::snprintf(rtTag, sizeof rtTag, "%.2f Hz \xC2\xB7 %d deg", activeRateHz, static_cast<int>(std::lround(activeStereoDeg)));
    const ImVec2 rts = ui::TextSizeExact(rtTag);
    cv.dl->AddText(ImVec2(lp1.x - padR - rts.x, lp0.y + cv.d(4.0f)), C.mod, rtTag);
    ImGui::PopFont();

    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const float fy = lp1.y - cv.d(13.5f);
    char dpFoot[28];
    if (ref) std::snprintf(dpFoot, sizeof dpFoot, "DEPTH %d%% \xE2\x86\x92 %d%%", static_cast<int>(std::lround(depthMin * 100.0f)),
                           static_cast<int>(std::lround(depthMax * 100.0f)));
    else std::snprintf(dpFoot, sizeof dpFoot, "DEPTH %d%%", static_cast<int>(std::lround(legDepth * 100.0f)));
    cv.dl->AddText(ImVec2(lp0.x + padL, fy), C.textDim, dpFoot);
    const char* rngFoot = ref ? (rangeLarge ? "LARGE RANGE" : "SMALL RANGE") : (legManual ? "MANUAL HOLD" : (legTri ? "TRIANGLE" : "SINE LFO"));
    const ImVec2 rfs = ui::TextSizeExact(rngFoot);
    cv.dl->AddText(ImVec2(lp1.x - padR - rfs.x, fy), violetCol, rngFoot);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(lp0);
    ImGui::InvisibleButton("##phs_lfo_vis", ImVec2(ww, hh));
    if (ImGui::IsItemHovered()) a.setHint("Stereo L/R LFO sweep trajectory and active depth band");
  }

  // ---- Row 2: 3 Focused Reference Synthesis Bays (y=256..436, h=180)
  auto fmtPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
    return std::string(b);
  };
  auto fmtPhsSweep = [rangeLarge](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.2f Hz", classic::phaserRateHz(v, rangeLarge));
    return std::string(b);
  };
  auto fmtPhsStereo = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%d deg", static_cast<int>(std::lround(v * 180.0)));
    return std::string(b);
  };
  auto fmtStagesInt = [](double v) { return std::to_string(std::clamp(static_cast<int>(std::lround(v)), 3, 23)); };
  auto fmtDryLbl = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%d%% Dry", static_cast<int>(std::lround(v * 100.0)));
    return std::string(b);
  };

  // Card 1: SWEEP & DEPTH RANGE (x=12, w=276)
  dusk::card(cv, 12, 256, 276, 180);
  dusk::cardStripe(cv, 12, 256, 276, dimTone(violetCol, !ref));
  {
    char capR[28];
    std::snprintf(capR, sizeof capR, "%.2f Hz \xC2\xB7 %s", refRateHz, rangeLarge ? "LARGE" : "SMALL");
    dusk::caption(cv, 24, 266, 252, "SWEEP & DEPTH RANGE", capR, dimTone(violetCol, !ref));
  }
  dusk::knob(a, t, cv, PhsSweepN, 62, 286, 34, "Sweep Freq", 82, dimTone(C.hot, !ref), ref, fmtPhsSweep);
  dusk::knob(a, t, cv, PhsDepthMin, 150, 286, 34, "Min Depth", 82, dimTone(violetCol, !ref), false, fmtPct);
  dusk::knob(a, t, cv, PhsDepthMax, 238, 286, 34, "Max Depth", 82, dimTone(violetCol, !ref), false, fmtPct);
  static const char* const kRngLbls[2] = {"Small (0\xE2\x80\x93" "2 Hz)", "Large (0\xE2\x80\x93" "10 Hz)"};
  modSegTone(a, t, cv, PhsRangeLarge, 24, 366, 252, 24, kRngLbls, 2, violetCol, 9.0f, !ref);
  {
    char bandStr[36];
    std::snprintf(bandStr, sizeof bandStr, "%s \xE2\x80\x93 %s", modFmtHzSpaced(bandLo).c_str(), modFmtHzSpaced(bandHi).c_str());
    const float spanFrac = std::clamp(std::fabs(depthMax - depthMin), 0.05f, 1.0f);
    dusk::readout(cv, 24, 398, 252, 26, "Corner Band", bandStr, ref ? spanFrac : legDepth, violetCol, false, 0, !ref);
  }

  // Card 2: ALL-PASS CASCADE (x=296, w=264)
  dusk::card(cv, 296, 256, 264, 180, ref);
  dusk::cardStripe(cv, 296, 256, 264, dimTone(C.hot, !ref));
  {
    char stCap[32];
    const int refNotches = stagesN / 2;
    std::snprintf(stCap, sizeof stCap, "%d STAGES \xC2\xB7 %d %s", stagesN, refNotches, refNotches == 1 ? "NOTCH" : "NOTCHES");
    dusk::caption(cv, 308, 266, 240, "ALL-PASS CASCADE", stCap, dimTone(C.hot, !ref));
  }
  dusk::knob(a, t, cv, PhsStagesN, 344, 286, 36, "Stages", 78, dimTone(C.hot, !ref), ref, fmtStagesInt);
  dusk::knob(a, t, cv, PhsFeedbackN, 428, 286, 36, "Feedback", 78, dimTone(roseCol, !ref), false, fmtPct);
  dusk::knob(a, t, cv, PhsStereoN, 512, 286, 36, "Stereo", 78, dimTone(C.mod, !ref), false, fmtPhsStereo);
  // Interactive 23-stage active LED ladder
  {
    const float lx = 308.0f, ly = 364.0f, lw = 240.0f, lh = 13.0f;
    const float cellW = lw / 23.0f;
    const ImU32 litCol = dimTone(C.hot, !ref);
    ImGui::PushID("phs_stage_ladder");
    for (int i = 0; i < 23; ++i) {
      const bool on = i < stagesN;
      const ImVec2 c0 = cv.p(lx + static_cast<float>(i) * cellW, ly);
      const ImVec2 c1 = cv.p(lx + static_cast<float>(i + 1) * cellW - 1.8f, ly + lh);
      cv.dl->AddRectFilled(c0, c1, on ? theme::withAlpha(litCol, C.dark ? 0.90f : 0.95f) : C.fieldBg, cv.d(2.0f));
      cv.dl->AddRect(c0, c1, on ? litCol : C.fieldBorder, cv.d(2.0f), 0, 1.0f);
    }
    ImGui::SetCursorScreenPos(cv.p(lx, ly));
    if (ImGui::InvisibleButton("##ladder", cv.sz(lw, lh))) {
      const float rel = std::clamp((ImGui::GetIO().MousePos.x - cv.p(lx, ly).x) / std::max(1.0f, cv.d(lw)), 0.0f, 0.999f);
      const int picked = std::clamp(static_cast<int>(rel * 23.0f) + 1, 3, 23);
      a.doc.setParam(t.pid(PhsStagesN), static_cast<double>(picked), false);
    }
    if (ImGui::IsItemHovered()) a.setHint("23-stage all-pass LED ladder · click any LED (3 to 23) to set stage count");
    ImGui::PopID();
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(cv.p(308, 381), C.textFaint, "3 STAGES");
    const ImVec2 rts = ui::TextSizeExact("23 STAGES");
    cv.dl->AddText(ImVec2(cv.p(548, 381).x - rts.x, cv.p(0, 381).y), C.textFaint, "23 STAGES");
    ImGui::PopFont();
    char notchVal[28];
    const int refNotches = stagesN / 2;
    std::snprintf(notchVal, sizeof notchVal, "%d Stereo %s", refNotches, refNotches == 1 ? "Pole" : "Poles");
    dusk::readout(cv, 308, 398, 240, 26, "Notch Count", notchVal, static_cast<float>(stagesN) / 23.0f, C.hot, false, 0, !ref);
  }

  // Card 3: BLEND & OUTPUT (x=568, w=220)
  dusk::card(cv, 568, 256, 220, 180);
  dusk::cardStripe(cv, 568, 256, 220, dimTone(C.led, !ref));
  dusk::caption(cv, 580, 266, 196, "BLEND & OUTPUT", ref ? "AUTO-COMP" : "STANDBY", dimTone(C.led, !ref));
  dusk::knob(a, t, cv, PhsDryN, 626, 286, 36, "Dry / Wet", 92, dimTone(C.mod, !ref), false, fmtDryLbl);
  dusk::knob(a, t, cv, PhsGainN, 730, 286, 36, "Out Gain", 92, dimTone(C.led, !ref), ref, fmtPct);
  {
    char wetStr[16], compStr[24];
    const float wetFrac = 1.0f - dryN;
    std::snprintf(wetStr, sizeof wetStr, "%d%%", static_cast<int>(std::lround(wetFrac * 100.0f)));
    std::snprintf(compStr, sizeof compStr, "%.2f x Auto", autoCompGain);
    dusk::readout(cv, 580, 366, 196, 24, "Wet All-Pass", wetStr, wetFrac, C.mod, false, 0, !ref);
    dusk::readout(cv, 580, 398, 196, 26, "FB Gain Comp", compStr, gainN, C.led, false, 0, !ref);
  }

  // ---- Row 3: Legacy Engine Dock — all 13 Legacy params editable (y=444..604, h=160)
  if (ref) {
    dusk::subCard(cv, 12, 444, 776, 160);
    dusk::caption(cv, 24, 453, 752, "LEGACY ENGINE PARAMETERS", "STANDBY (REFERENCE ACTIVE)", C.textFaint);
  } else {
    dusk::card(cv, 12, 444, 776, 160, true);
    dusk::cardStripe(cv, 12, 444, 776, C.mod);
    dusk::caption(cv, 24, 453, 752, "LEGACY ENGINE PARAMETERS", "ACTIVE ENGINE", C.mod);
  }
  auto fmtRateHz = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.2f Hz", v);
    return std::string(b);
  };
  auto fmtSignedPct = [](double v) {
    const int p = static_cast<int>(std::lround(v * 100.0));
    char b[16];
    if (p == 0) std::snprintf(b, sizeof b, "0%%");
    else std::snprintf(b, sizeof b, "%+d%%", p);
    return std::string(b);
  };
  auto fmtDegRaw = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%d deg", static_cast<int>(std::lround(v)));
    return std::string(b);
  };
  auto fmtDb1 = [](double v) {
    char b[16];
    if (std::fabs(v) < 0.05) std::snprintf(b, sizeof b, "0.0 dB");
    else std::snprintf(b, sizeof b, "%+.1f dB", v);
    return std::string(b);
  };
  const float kx0 = 56.0f, kdx = 76.4f;
  dusk::knob(a, t, cv, PhsStages, kx0 + 0.0f * kdx, 474, 24, "Stages", 72, dimTone(C.hot, ref), !ref);
  dusk::knob(a, t, cv, PhsRate, kx0 + 1.0f * kdx, 474, 24, "Rate", 72, dimTone(C.mod, ref), false, fmtRateHz);
  dusk::knob(a, t, cv, PhsDepth, kx0 + 2.0f * kdx, 474, 24, "Depth", 72, dimTone(violetCol, ref), false, fmtPct);
  dusk::knob(a, t, cv, PhsCenter, kx0 + 3.0f * kdx, 474, 24, "Centre", 72, dimTone(violetCol, ref), false, modFmtHzCompact);
  dusk::knob(a, t, cv, PhsFeedback, kx0 + 4.0f * kdx, 474, 24, "Feedback", 72, dimTone(roseCol, ref), false, fmtSignedPct);
  dusk::knob(a, t, cv, PhsMix, kx0 + 5.0f * kdx, 474, 24, "Mix", 72, dimTone(C.led, ref), false, fmtPct);
  dusk::knob(a, t, cv, PhsMinFreq, kx0 + 6.0f * kdx, 474, 24, "Min Freq", 72, dimTone(violetCol, ref), false, modFmtHzCompact);
  dusk::knob(a, t, cv, PhsMaxFreq, kx0 + 7.0f * kdx, 474, 24, "Max Freq", 72, dimTone(violetCol, ref), false, modFmtHzCompact);
  dusk::knob(a, t, cv, PhsStereo, kx0 + 8.0f * kdx, 474, 24, "Stereo", 72, dimTone(C.mod, ref), false, fmtDegRaw);
  dusk::knob(a, t, cv, PhsOutGain, kx0 + 9.0f * kdx, 474, 24, "Output", 72, dimTone(C.led, ref), false, fmtDb1);

  modRule(cv, 24, 542, 752);
  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  const float r2y = theme::textTop(ImGui::GetFont(), cv.font(9.0f), cv.p(0, 556).y, cv.d(24.0f));
  cv.dl->AddText(ImVec2(cv.p(24, 0).x, r2y), ref ? C.textFaint : C.textDim, "SWEEP RANGE");
  cv.dl->AddText(ImVec2(cv.p(328, 0).x, r2y), ref ? C.textFaint : C.textDim, "LFO SHAPE");
  ImGui::PopFont();
  static const char* const kLegRng[2] = {"Centre + Depth", "Min / Max"};
  static const char* const kLegShp[2] = {"Sine", "Triangle"};
  modSegTone(a, t, cv, PhsRangeMode, 110, 556, 198, 24, kLegRng, 2, C.hot, 9.0f, ref);
  modSegTone(a, t, cv, PhsShape, 400, 556, 146, 24, kLegShp, 2, C.mod, 9.0f, ref);
  modToggleTone(a, t, cv, PhsManual, 566, 556, 210, 24, "Manual (No LFO Sweep)", C.led, ref);

  dusk::end(cv);
}

// ================================================================ Filter (K-401 Option A)
// 800 x 496 Dusk Grid Visual-First layout preserving all 14 real parameters:
//   Top bar: Modern/Classic switch, 12/24 dB/oct slope switch, architecture readout, L/R meters
//   Hero Bode Stage: 20 Hz-20 kHz interactive TPT SVF & Classic response with draggable Cutoff x Reso peak node,
//                    12 vs 24 dB/oct dashed cyan reference, 100% Wet violet stopband shadow, live FFT backdrop,
//                    7-mode selector bar + Remove DC toggle
//   Lower 3 cards: Primary Filter (hero Cutoff & Resonance + Gain & Mix), Multi-Mode SVF Blend (LP/BP/HP + tap-sum preview),
//                  Engine & Standby (Modern/Classic, 12/24 dB/oct, Classic Cutoff % & Reso % with equiv Hz)
struct FltBodeCache {
  static constexpr int kN = 180;
  static constexpr int kTapN = 72;
  float mainDb[kN + 1] = {};
  float altDb[kN + 1] = {};
  float wetDb[kN + 1] = {};
  float tapLpDb[kTapN + 1] = {};
  float tapBpDb[kTapN + 1] = {};
  float tapHpDb[kTapN + 1] = {};
  float tapSumDb[kTapN + 1] = {};
  double nodeHz = 1000.0;
  double nodeDb = 0.0;
};

void editorFilterFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  const dusk::Canvas cv = b2ed::begin(t, width, 800.0f, 496.0f, 40);
  const auto& C = cv.c;
  const auto& P = theme::pal();
  const ImU32 violet = theme::litRole(theme::role::kStamp);
  const double sr = a.engine.sampleRate() > 0.0 ? a.engine.sampleRate() : 44100.0;

  const int mode = std::clamp(ival(st, FltMode), 0, 6);
  const bool classic = ival(st, FltModel) == 1;
  const bool steep = ival(st, FltSlope) == 1;
  const bool blend = bval(st, FltBlend);
  const bool tapActive = classic || blend;
  const double cutoffHz = std::clamp(static_cast<double>(val(st, FltCutoff, 20000.0f)), 20.0, 20000.0);
  const double reso = std::clamp(static_cast<double>(val(st, FltReso, 0.1f)), 0.0, 1.0);
  const double mix = std::clamp(static_cast<double>(val(st, FltMix, 1.0f)), 0.0, 1.0);
  const double lpLvl = std::clamp(static_cast<double>(val(st, FltLPLevel, 1.0f)), 0.0, 1.0);
  const double bpLvl = std::clamp(static_cast<double>(val(st, FltBPLevel, 0.0f)), 0.0, 1.0);
  const double hpLvl = std::clamp(static_cast<double>(val(st, FltHPLevel, 0.0f)), 0.0, 1.0);
  const double cutK = std::clamp(static_cast<double>(val(st, FltCutK, 1.0f)), 0.0, 1.0);
  const double resK = std::clamp(static_cast<double>(val(st, FltResK, 0.2f)), 0.0, 1.0);
  const double classicHz = std::clamp(flref::filterCutHz(cutK, sr), 20.0, 20000.0);
  const double activeFc = classic ? classicHz : cutoffHz;
  const double activeReso = classic ? resK * 0.8 : reso;

  auto fmtFreqUnit = [](double hz) {
    char b[24];
    if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.2f kHz", hz / 1000.0);
    else std::snprintf(b, sizeof b, "%.0f Hz", hz);
    return std::string(b);
  };
  auto fmtDbSigned = [](double db) {
    const double v = std::fabs(db) < 0.05 ? 0.0 : db;
    char b[24];
    std::snprintf(b, sizeof b, "%+.1f dB", v);
    return std::string(b);
  };

  // Theme-compliant Dusk Grid toned segmented switch and LED toggle pill.
  auto toneSeg = [&](const char* idTag, int param, float x, float y, float w, float h, const char* const* labels, int count, ImU32 toneCol, float fontPt) {
    const Song& song = a.doc.song();
    const ParamId pid = t.pid(param);
    auto desc = describeParam(song, pid);
    if (!desc || desc->choices.empty()) return;
    const int n = std::min(count, static_cast<int>(desc->choices.size()));
    const int cur = std::clamp(static_cast<int>(std::lround(getParam(song, pid).value_or(0.0))), 0, n - 1);
    ImGui::PushID(idTag);
    ImGui::PushID(param);
    const float cw = w / static_cast<float>(n);
    const float r = cv.d(3.0f);
    for (int i = 0; i < n; ++i) {
      const float sx = x + cw * static_cast<float>(i);
      const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.5f : 0.0f), y + h);
      ImGui::PushID(i);
      ImGui::SetCursorScreenPos(p0);
      if (ImGui::InvisibleButton("##fseg", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur)
        a.doc.setParam(pid, static_cast<double>(i), false);
      const bool hov = ImGui::IsItemHovered(), on = (i == cur);
      if (i == 0) pui::devItemHere(pid);
      pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
      if (on) {
        const ImU32 tTop = theme::mix(P.surface800, toneCol, C.dark ? 0.22f : 0.16f);
        const ImU32 tBot = theme::mix(P.surface900, toneCol, C.dark ? 0.14f : 0.10f);
        dusk::vgradRect(cv.dl, p0, p1, tTop, tBot, r);
        cv.dl->AddRect(p0, p1, theme::withAlpha(toneCol, C.dark ? 0.68f : 0.84f), r, 0, 1.0f);
        cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), toneCol, 1.0f);
      } else {
        dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
        cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
        cv.dl->AddRect(p0, p1, C.raisedBorder, r, 0, 1.0f);
      }
      ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(std::max(9.0f, fontPt)));
      const ImU32 txtCol = on ? (C.dark ? toneCol : C.textHi) : hov ? C.text : C.textDim;
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(std::max(9.0f, fontPt)), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)), txtCol, labels[i]);
      ImGui::PopFont();
      if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(i)]);
      ImGui::PopID();
    }
    ImGui::PopID();
    ImGui::PopID();
  };

  auto toneToggle = [&](const char* idTag, int param, float x, float y, float w, float h, const char* label, ImU32 toneCol) {
    const Song& song = a.doc.song();
    const ParamId pid = t.pid(param);
    auto desc = describeParam(song, pid);
    if (!desc) return;
    const bool on = getParam(song, pid).value_or(0.0) >= 0.5;
    ImGui::PushID(idTag);
    ImGui::PushID(param);
    const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
    ImGui::SetCursorScreenPos(p0);
    const bool clicked = ImGui::InvisibleButton("##ftog", cv.sz(w, h));
    const bool hov = ImGui::IsItemHovered();
    pui::devItemHere(pid);
    pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
    if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
    const float r = cv.d(3.0f);
    if (on) {
      const ImU32 tTop = theme::mix(P.surface800, toneCol, C.dark ? 0.22f : 0.16f);
      const ImU32 tBot = theme::mix(P.surface900, toneCol, C.dark ? 0.14f : 0.10f);
      dusk::vgradRect(cv.dl, p0, p1, tTop, tBot, r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(toneCol, C.dark ? 0.68f : 0.84f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), toneCol, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, C.raisedBorder, r, 0, 1.0f);
    }
    const ImVec2 lc(p0.x + cv.d(10.0f), (p0.y + p1.y) * 0.5f);
    const float lr = cv.d(3.0f);
    if (on) {
      if (C.dark) cv.dl->AddCircleFilled(lc, lr * 2.0f, theme::withAlpha(toneCol, 0.25f), 14);
      cv.dl->AddCircleFilled(lc, lr, toneCol, 14);
    } else {
      cv.dl->AddCircleFilled(lc, lr, C.fieldBg, 14);
      cv.dl->AddCircle(lc, lr, C.textFaint, 14, 1.0f);
    }
    const float fsz = cv.font(9.5f);
    ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
    const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - (on ? cv.d(1.5f) : 0.0f));
    cv.dl->PushClipRect(ImVec2(p0.x + cv.d(17.0f), p0.y), ImVec2(p1.x - cv.d(4.0f), p1.y), true);
    cv.dl->AddText(ImVec2(p0.x + cv.d(18.0f), ty), on ? C.textHi : hov ? C.text : C.textDim, label);
    cv.dl->PopClipRect();
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + (on ? "on" : "off") + "   (click to switch)");
    ImGui::PopID();
    ImGui::PopID();
  };

  // Memoized complex TPT SVF & Classic Bode curves + multi-tap sum preview.
  const uint64_t bodeKey = livegraph::Hasher().floats(st.params).d(sr).value();
  const FltBodeCache& bc = livegraph::memo<FltBodeCache>(t.key(), 0x464C5442ull).get(bodeKey, [&](FltBodeCache& o) {
    // Complex TPT SVF tap helper for Classic multi-tap and tap-sum preview.
    struct Taps {
      double lr, li, br, bi, hr, hi;
    };
    auto svfTaps = [&](double fc, double r01, double hz) -> Taps {
      const double fcc = std::clamp(fc, 10.0, sr * 0.49);
      const double k = 2.0 - 1.98 * std::clamp(r01, 0.0, 1.0);
      const double w = std::tan(dsp::kPi * std::min(hz, sr * 0.499) / sr) / std::tan(dsp::kPi * fcc / sr);
      const double dr = 1.0 - w * w, di = k * w;
      const double d2 = std::max(1e-18, dr * dr + di * di);
      return {dr / d2, -di / d2, (w * di) / d2, (w * dr) / d2, (-w * w * dr) / d2, (w * w * di) / d2};
    };
    auto classicRespDb = [&](double hz, bool x2) {
      const Taps a1 = svfTaps(classicHz, resK * 0.8, hz);
      const double gl = flref::filterLevel(lpLvl), gb = flref::filterLevel(bpLvl), gh = flref::filterLevel(hpLvl);
      const double re1 = a1.lr * gl + a1.br * gb + a1.hr * gh;
      const double im1 = a1.li * gl + a1.bi * gb + a1.hi * gh;
      double mag = std::hypot(re1, im1);
      if (x2) {
        const Taps a2 = svfTaps(classicHz, 0.5, hz);
        const double re2 = a2.lr * gl + a2.br * gb + a2.hr * gh;
        const double im2 = a2.li * gl + a2.bi * gb + a2.hi * gh;
        mag *= std::hypot(re2, im2);
      }
      return 20.0 * std::log10(std::max(1e-6, mag));
    };

    PluginState stAlt = st;
    if (static_cast<int>(stAlt.params.size()) > FltSlope) stAlt.params[FltSlope] = steep ? 0.0f : 1.0f;
    PluginState stWet = st;
    if (static_cast<int>(stWet.params.size()) > FltMix) stWet.params[FltMix] = 1.0f;

    for (int i = 0; i <= FltBodeCache::kN; ++i) {
      const double hz = 20.0 * std::pow(1000.0, static_cast<double>(i) / static_cast<double>(FltBodeCache::kN));
      if (classic) {
        o.mainDb[i] = static_cast<float>(classicRespDb(hz, steep));
        o.altDb[i] = static_cast<float>(classicRespDb(hz, !steep));
        o.wetDb[i] = o.mainDb[i];
      } else {
        o.mainDb[i] = static_cast<float>(graphmodel::filterResponseDb(st, sr, hz));
        o.altDb[i] = static_cast<float>(graphmodel::filterResponseDb(stAlt, sr, hz));
        o.wetDb[i] = static_cast<float>(graphmodel::filterResponseDb(stWet, sr, hz));
      }
    }

    // Node position: exact response at active cutoff (or true local resonant crest within +/-0.35 oct for resonant LP/HP).
    o.nodeHz = activeFc;
    o.nodeDb = classic ? classicRespDb(activeFc, steep) : graphmodel::filterResponseDb(st, sr, activeFc);
    if (!classic && !blend && (mode == 0 || mode == 2) && reso > 0.25) {
      double bestDb = o.nodeDb, bestHz = activeFc;
      for (int i = 0; i <= FltBodeCache::kN; ++i) {
        const double hz = 20.0 * std::pow(1000.0, static_cast<double>(i) / static_cast<double>(FltBodeCache::kN));
        if (hz >= activeFc * 0.78 && hz <= activeFc * 1.28 && o.mainDb[i] > bestDb) {
          bestDb = o.mainDb[i];
          bestHz = hz;
        }
      }
      o.nodeHz = bestHz;
      o.nodeDb = bestDb;
    }

    // Multi-mode tap preview (40 Hz..16 kHz)
    const double gl = classic ? flref::filterLevel(lpLvl) : lpLvl;
    const double gb = classic ? flref::filterLevel(bpLvl) : bpLvl;
    const double gh = classic ? flref::filterLevel(hpLvl) : hpLvl;
    const double tapRes = steep && !classic ? activeReso * 0.75 : activeReso;
    for (int i = 0; i <= FltBodeCache::kTapN; ++i) {
      const double hz = 40.0 * std::pow(400.0, static_cast<double>(i) / static_cast<double>(FltBodeCache::kTapN));
      const Taps tp = svfTaps(activeFc, tapRes, hz);
      o.tapLpDb[i] = static_cast<float>(20.0 * std::log10(std::max(1e-4, std::hypot(tp.lr, tp.li) * gl)));
      o.tapBpDb[i] = static_cast<float>(20.0 * std::log10(std::max(1e-4, std::hypot(tp.br, tp.bi) * gb)));
      o.tapHpDb[i] = static_cast<float>(20.0 * std::log10(std::max(1e-4, std::hypot(tp.hr, tp.hi) * gh)));
      const double srRe = tp.lr * gl + tp.br * gb + tp.hr * gh;
      const double srIm = tp.li * gl + tp.bi * gb + tp.hi * gh;
      o.tapSumDb[i] = static_cast<float>(20.0 * std::log10(std::max(1e-4, std::hypot(srRe, srIm))));
    }
  });

  // ---- Row 0: Top Telemetry & Architecture Bar (y=8, h=32)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) dusk::card(cv, 12, 8, 776, 32);
  if (b2ed::items(t)) {
    const char* archTxt = classic ? (steep ? "CLASSIC SVF \xC2\xB7 24 dB/OCT" : "CLASSIC SVF \xC2\xB7 12 dB/OCT")
                                  : (mode >= 4 && !blend) ? (steep ? "BIQUAD \xC2\xB7 24 dB/OCT" : "BIQUAD \xC2\xB7 12 dB/OCT")
                                                          : (steep ? "TPT SVF \xC2\xB7 24 dB/OCT" : "TPT SVF \xC2\xB7 12 dB/OCT");
    ImGui::PushFont(app().fontMono, cv.font(9.2f));
    const ImVec2 asz = ui::TextSizeExact(archTxt);
    const float ay = theme::textTop(ImGui::GetFont(), cv.font(9.2f), cv.p(0, 8).y, cv.d(32.0f));
    cv.dl->AddText(ImVec2(cv.p(752, 0).x - asz.x, ay), C.textDim, archTxt);
    ImGui::PopFont();

    const float outDb = dusk::tapPeakDb(t.tap(a));
    dusk::meterBar(cv, 761, 14, 10, 20, outDb, false, 48.0f);  // one bar: the tap is mono
  }
  if (b2ed::inStrip()) return;

  // ---- Row 1: Hero Interactive Multimode Bode Stage (y=48..286, h=238)
  dusk::card(cv, 12, 48, 776, 238);
  {
    static const char* kModeShort[7] = {"LP", "BP", "HP", "NOTCH", "LO SH", "PEAK", "HI SH"};
    char rightCap[48];
    if (classic) std::snprintf(rightCap, sizeof rightCap, "CLASSIC SVF \xC2\xB7 %s", steep ? "24 dB/OCT" : "12 dB/OCT");
    else if (blend) std::snprintf(rightCap, sizeof rightCap, "BLEND %s \xC2\xB7 MIX %.0f%%", steep ? "24 dB/OCT" : "12 dB/OCT", mix * 100.0);
    else std::snprintf(rightCap, sizeof rightCap, "%s %s \xC2\xB7 MIX %.0f%%", kModeShort[mode], steep ? "24 dB/OCT" : "12 dB/OCT", mix * 100.0);
    dusk::caption(cv, 22, 56, 756,
                  "FREQUENCY RESPONSE",
                  rightCap, C.hot);

    auto [bp0, bp1] = dusk::well(cv, 22, 73, 756, 174);
    const float bw = bp1.x - bp0.x, bh = bp1.y - bp0.y;
    const float padL = cv.d(28.0f), padR = cv.d(10.0f), padT = cv.d(18.0f), padB = cv.d(18.0f);
    const float pw = bw - padL - padR, ph = bh - padT - padB;
    const float x0 = bp0.x + padL, yTop = bp0.y + padT, yBot = yTop + ph;
    const float yZero = yTop + ph * 0.42f;
    auto fToX = [&](double hz) {
      const double u = std::log10(std::clamp(hz, 20.0, 20000.0) / 20.0) / 3.0;
      return x0 + static_cast<float>(u) * pw;
    };
    auto dbToY = [&](double db) {
      return std::clamp(yZero - static_cast<float>(db) * (ph * 0.56f / 24.0f), yTop + cv.d(2.0f), yBot - cv.d(1.0f));
    };

    // Interactive invisible button covering the Bode well
    ImGui::SetCursorScreenPos(bp0);
    dusk::graphDrag(a, t, "##flt_bode", bp0, bp1, classic ? FltCutK : FltCutoff, classic ? FltResK : FltReso,
                    "Drag: cutoff (left/right) and resonance (up/down)");
    const bool act = ImGui::IsItemActive(), hov = ImGui::IsItemHovered();

    cv.dl->PushClipRect(bp0, bp1, true);
    // Log-frequency grid & dB scale
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int f : {30, 60, 125, 250, 500, 1000, 2000, 4000, 8000, 16000}) {
      const float gx = fToX(static_cast<double>(f));
      dusk::dashedLine(cv.dl, ImVec2(gx, yTop), ImVec2(gx, yBot), f == 1000 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.5f));
      char fl[16];
      if (f >= 1000) std::snprintf(fl, sizeof fl, "%dk", f / 1000);
      else std::snprintf(fl, sizeof fl, "%d", f);
      const ImVec2 fsz = ui::TextSizeExact(fl);
      cv.dl->AddText(ImVec2(gx - fsz.x * 0.5f, yBot + cv.d(3.0f)), C.textFaint, fl);
    }
    for (int db : {12, 0, -12, -24}) {
      const float gy = dbToY(static_cast<double>(db));
      dusk::dashedLine(cv.dl, ImVec2(x0, gy), ImVec2(x0 + pw, gy), db == 0 ? C.gridLine : C.gridSub, cv.d(2.5f), cv.d(3.5f));
      char dlbl[16];
      if (db > 0) std::snprintf(dlbl, sizeof dlbl, "+%d", db);
      else std::snprintf(dlbl, sizeof dlbl, "%d", db);
      const ImVec2 dsz = ui::TextSizeExact(dlbl);
      cv.dl->AddText(ImVec2(x0 - cv.d(4.0f) - dsz.x, gy - dsz.y * 0.5f), db == 0 ? C.textDim : C.textFaint, dlbl);
    }

    // Live post-filter FFT spectrum backdrop behind curves (when audio is present)
    {
      constexpr int kSpecN = 64;
      float specDb[kSpecN];
      pui::spectrum(t.tap(a), t.key() ^ 0x464C5453ull, kSpecN, specDb, sr);
      const float sw = pw / static_cast<float>(kSpecN);
      const ImU32 barCol = theme::withAlpha(C.text, C.dark ? 0.10f : 0.12f);
      for (int i = 0; i < kSpecN; ++i) {
        const float frac = std::clamp((specDb[i] + 78.0f) / 78.0f, 0.0f, 1.0f);
        if (frac > 0.015f) {
          const float sh = frac * ph;
          cv.dl->AddRectFilled(ImVec2(x0 + static_cast<float>(i) * sw + cv.d(1.0f), yBot - sh),
                               ImVec2(x0 + static_cast<float>(i + 1) * sw - cv.d(1.0f), yBot), barCol, cv.d(0.8f));
        }
      }
    }

    // Cutoff vertical guide line
    const float cutX = fToX(activeFc);
    dusk::dashedLine(cv.dl, ImVec2(cutX, yTop), ImVec2(cutX, yBot), theme::withAlpha(C.hot, 0.38f), cv.d(2.5f), cv.d(3.5f), 1.0f);

    // Build screen polylines from memoized curves
    ImVec2 ptsMain[FltBodeCache::kN + 1], ptsAlt[FltBodeCache::kN + 1], ptsWet[FltBodeCache::kN + 1];
    for (int i = 0; i <= FltBodeCache::kN; ++i) {
      const float px = x0 + pw * static_cast<float>(i) / static_cast<float>(FltBodeCache::kN);
      ptsMain[i] = ImVec2(px, dbToY(bc.mainDb[i]));
      ptsAlt[i] = ImVec2(px, dbToY(bc.altDb[i]));
      ptsWet[i] = ImVec2(px, dbToY(bc.wetDb[i]));
    }

    // 100% Wet stopband shadow (violet dashed) when mix < 100%
    const bool showWet = !classic && mix < 0.995;
    if (showWet) {
      for (int i = 0; i < FltBodeCache::kN; i += 2)
        cv.dl->AddLine(ptsWet[i], ptsWet[i + 1], theme::withAlpha(violet, 0.76f), cv.d(1.15f));
    }
    // Alternate slope comparison reference (cyan dashed)
    for (int i = 0; i < FltBodeCache::kN; i += 2)
      cv.dl->AddLine(ptsAlt[i], ptsAlt[i + 1], theme::withAlpha(C.mod, 0.78f), cv.d(1.25f));

    // Active response fill + glow polyline
    dusk::fillUnder(cv.dl, ptsMain, FltBodeCache::kN + 1, yBot, C.hot, C.dark ? 0.22f : 0.16f, 0.0f, yTop);
    dusk::glowPoly(cv.dl, ptsMain, FltBodeCache::kN + 1, C.hot, cv.d(2.0f), C.dark);

    // Draggable Cutoff x Resonance XY node + live floating frequency/gain pill
    const ImVec2 node(std::clamp(fToX(bc.nodeHz), x0 + cv.d(5.0f), x0 + pw - cv.d(5.0f)),
                      std::clamp(dbToY(bc.nodeDb), yTop + cv.d(6.0f), yBot - cv.d(6.0f)));
    dusk::glowDot(cv.dl, node, cv.d(act || hov ? 4.8f : 4.2f), C.hot, C.dark);
    cv.dl->AddCircle(node, cv.d(act || hov ? 4.8f : 4.2f), C.textHi, 20, cv.d(1.2f));

    const std::string pillTxt = fmtFreqUnit(activeFc) + " \xC2\xB7 " + fmtDbSigned(bc.nodeDb);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    const ImVec2 tsz = ui::TextSizeExact(pillTxt.c_str());
    const float pillW = tsz.x + cv.d(12.0f), pillH = cv.d(15.5f);
    float tagX = node.x + cv.d(11.0f);
    if (tagX + pillW > x0 + pw - cv.d(3.0f)) tagX = node.x - cv.d(11.0f) - pillW;
    const float tagY = std::clamp(node.y - pillH * 0.5f - cv.d(2.0f), yTop + cv.d(14.0f), yBot - pillH - cv.d(4.0f));
    cv.dl->AddRectFilled(ImVec2(tagX, tagY), ImVec2(tagX + pillW, tagY + pillH), theme::withAlpha(C.fieldBg, 0.94f), cv.d(3.0f));
    cv.dl->AddRect(ImVec2(tagX, tagY), ImVec2(tagX + pillW, tagY + pillH), theme::withAlpha(C.hot, C.dark ? 0.62f : 0.85f), cv.d(3.0f), 0, 1.0f);
    const float pyTxt = theme::textTop(ImGui::GetFont(), cv.font(9.0f), tagY, pillH);
    cv.dl->AddText(ImVec2(tagX + cv.d(6.0f), pyTxt), C.dark ? C.hot : C.textHi, pillTxt.c_str());
    ImGui::PopFont();

    // Top-left legend inside the well: each curve's line sample and name.
    {
      char cur[48], alt[24];
      std::snprintf(cur, sizeof cur, "%s %s", steep ? "24 dB/OCT" : "12 dB/OCT", tapActive ? "TAP SUM" : kModeShort[mode]);
      std::snprintf(alt, sizeof alt, "%s", steep ? "12 dB/OCT" : "24 dB/OCT");
      float lx = x0 + cv.d(4.0f);
      const ImVec2 at(0.0f, bp0.y + cv.d(4.0f));
      lx = dusk::legendItem(cv, ImVec2(lx, at.y), C.hot, false, cur, C.textDim);
      lx = dusk::legendItem(cv, ImVec2(lx, at.y), C.mod, true, alt, C.textDim);
      if (showWet) dusk::legendItem(cv, ImVec2(lx, at.y), violet, true, "100% WET", C.textDim);
    }
    ImGui::PopFont();
    cv.dl->PopClipRect();


    // 7-Mode Selector Bar + Remove DC Toggle (y=255, h=23)
    static const char* kModes[7] = {"Low Pass", "Band Pass", "High Pass", "Notch", "Low Shelf", "Peak", "High Shelf"};
    toneSeg("flt_mode", FltMode, 22, 255, 634, 23, kModes, 7, tapActive ? C.textDim : C.hot, 9.2f);
    toneToggle("flt_dc", FltDcBlock, 664, 255, 114, 23, "Remove DC", C.led);
  }

  // ---- Row 2: Three Balanced Dusk Grid Cards (y=294..488, h=194)
  // Card 1: Primary Filter (x=12, w=294, h=194)
  dusk::card(cv, 12, 294, 294, 194, !classic);
  {
    char priRight[36];
    std::snprintf(priRight, sizeof priRight, "%s \xC2\xB7 Q %.0f%%", fmtFreqUnit(cutoffHz).c_str(), reso * 100.0);
    dusk::caption(cv, 22, 302, 274, "PRIMARY FILTER", priRight, classic ? C.textFaint : C.hot);

    dusk::knob(a, t, cv, FltCutoff, 84, 319, 46, "Cutoff", 98, classic ? C.textDim : C.hot, !classic, fmtFreqUnit);
    dusk::knob(a, t, cv, FltReso, 224, 319, 46, "Resonance", 98, classic ? C.textDim : C.mod, !classic);
    cv.dl->AddLine(cv.p(22, 405), cv.p(296, 405), C.cardBorder, 1.0f);
    const bool gainUsed = !classic && !blend && mode >= 4;
    dusk::knob(a, t, cv, FltGain, 84, 413, 32, "Gain (Sh/Pk)", 98, gainUsed ? violet : C.textDim, false, fmtDbSigned);
    dusk::knob(a, t, cv, FltMix, 224, 413, 32, "Mix", 88, classic ? C.textDim : C.led, false);
  }

  // Card 2: Multi-Mode SVF Blend (x=316, w=256, h=194)
  dusk::card(cv, 316, 294, 256, 194, tapActive);
  {
    dusk::caption(cv, 326, 302, 236, "MULTI-MODE SVF BLEND", tapActive ? "ACTIVE SUM" : "TAP SUM", C.mod);
    toneToggle("flt_blend", FltBlend, 326, 320, 236, 23, "Multi-Mode Blend (LP + BP + HP)", C.mod);

    dusk::knob(a, t, cv, FltLPLevel, 366, 350, 30, "LP Level", 76, tapActive ? C.hot : C.textDim, false);
    dusk::knob(a, t, cv, FltBPLevel, 444, 350, 30, "BP Level", 76, tapActive ? C.mod : C.textDim, false);
    dusk::knob(a, t, cv, FltHPLevel, 522, 350, 30, "HP Level", 76, tapActive ? C.led : C.textDim, false);

    // Live Composite Tap-Sum Mini Preview Well
    const auto twell = dusk::well(cv, 326, 423, 236, 56);
    const ImVec2 tp0 = twell.first, tp1 = twell.second;
    const float tPadX = cv.d(6.0f), tPadT = cv.d(13.0f), tPadB = cv.d(5.0f);
    const float tW = (tp1.x - tp0.x) - tPadX * 2.0f, tH = (tp1.y - tp0.y) - tPadT - tPadB;
    const float tY0 = tp0.y + tPadT + tH * 0.45f;
    auto tDbY = [&](float db) { return std::clamp(tY0 - db * (tH * 0.5f / 20.0f), tp0.y + tPadT, tp1.y - tPadB); };
    dusk::dashedLine(cv.dl, ImVec2(tp0.x + tPadX, tY0), ImVec2(tp1.x - tPadX, tY0), C.gridSub, cv.d(2.0f), cv.d(3.0f));

    ImVec2 lpP[FltBodeCache::kTapN + 1], bpP[FltBodeCache::kTapN + 1], hpP[FltBodeCache::kTapN + 1], sumP[FltBodeCache::kTapN + 1];
    for (int i = 0; i <= FltBodeCache::kTapN; ++i) {
      const float px = tp0.x + tPadX + tW * static_cast<float>(i) / static_cast<float>(FltBodeCache::kTapN);
      lpP[i] = ImVec2(px, tDbY(bc.tapLpDb[i]));
      bpP[i] = ImVec2(px, tDbY(bc.tapBpDb[i]));
      hpP[i] = ImVec2(px, tDbY(bc.tapHpDb[i]));
      sumP[i] = ImVec2(px, tDbY(bc.tapSumDb[i]));
    }
    cv.dl->PushClipRect(tp0, tp1, true);
    if (lpLvl > 0.005) cv.dl->AddPolyline(lpP, FltBodeCache::kTapN + 1, theme::withAlpha(C.hot, 0.58f), 0, cv.d(1.1f));
    if (bpLvl > 0.005) cv.dl->AddPolyline(bpP, FltBodeCache::kTapN + 1, theme::withAlpha(C.mod, 0.68f), 0, cv.d(1.1f));
    if (hpLvl > 0.005) cv.dl->AddPolyline(hpP, FltBodeCache::kTapN + 1, theme::withAlpha(violet, 0.65f), 0, cv.d(1.1f));
    for (int i = 0; i < FltBodeCache::kTapN; i += 2)
      cv.dl->AddLine(sumP[i], sumP[i + 1], C.led, cv.d(1.45f));
    char tapCap[48];
    std::snprintf(tapCap, sizeof tapCap, "LP %.0f%% \xC2\xB7 BP %.0f%% \xC2\xB7 HP %.0f%% SUM", lpLvl * 100.0, bpLvl * 100.0, hpLvl * 100.0);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(tp0.x + tPadX + cv.d(1.0f), tp0.y + cv.d(3.0f)), C.textDim, tapCap);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // Card 3: Engine & Standby (x=582, w=206, h=194)
  dusk::card(cv, 582, 294, 206, 194, classic);
  {
    dusk::caption(cv, 592, 302, 186, "MODEL & SLOPE", classic ? "CLASSIC" : "MODERN", classic ? C.hot : C.textFaint);
    static const char* kEngLabels[2] = {"Modern", "Classic"};
    static const char* kSlopeLabels[2] = {"12 dB/oct", "24 dB/oct"};
    toneSeg("flt_eng_m", FltModel, 592, 320, 186, 22, kEngLabels, 2, C.hot, 9.0f);
    toneSeg("flt_eng_s", FltSlope, 592, 348, 186, 22, kSlopeLabels, 2, C.mod, 9.0f);
    cv.dl->AddLine(cv.p(592, 377), cv.p(778, 377), C.cardBorder, 1.0f);
    dusk::caption(cv, 592, 385, 186, "CLASSIC MULTI-TAP", classic ? "ACTIVE" : "STANDBY", classic ? C.hot : C.textFaint);

    dusk::knob(a, t, cv, FltCutK, 638, 401, 30, "Cutoff %", 84, classic ? C.hot : C.textDim, classic);
    dusk::knob(a, t, cv, FltResK, 732, 401, 30, "Reso %", 84, classic ? C.mod : C.textDim, classic);

    char eqBuf[48];
    if (classicHz >= 900.0) std::snprintf(eqBuf, sizeof eqBuf, "~%.2f kHz \xC2\xB7 Uses LP/BP/HP", classicHz / 1000.0);
    else std::snprintf(eqBuf, sizeof eqBuf, "~%.0f Hz \xC2\xB7 Uses LP/BP/HP", classicHz);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(590, 466), cv.p(780, 482), C.textDim, eqBuf);
    ImGui::PopFont();
  }

  dusk::end(cv);
}

// ================================================================ Shared K-401 Batch 9 Dusk Grid Helpers
// Theme-compliant Dusk Grid controls shared by Freq Shifter (Option A) and Graphic EQ (Option A).
// Every colour derives strictly from theme::pal() and theme::litRole(theme::role::k*).
void gfSubCard(const dusk::Canvas& cv, float x, float y, float w, float h) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(5.0f);
  const ImU32 bg = cv.c.dark ? theme::mix(cv.c.stageBg, cv.c.cardBot, 0.55f) : theme::mix(cv.c.stageBg, cv.c.cardTop, 0.55f);
  cv.dl->AddRectFilled(p0, p1, bg, r);
  cv.dl->AddRect(p0, p1, cv.c.cardBorder, r, 0, 1.0f);
  audit::frame(p0, p1, "section");
}

void gfPillBadge(const dusk::Canvas& cv, float x, float y, float w, float h, const char* text, ImU32 accentCol, float fontPt = 8.8f) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(3.0f);
  const ImU32 bg = theme::mix(cv.c.fieldBg, accentCol, cv.c.dark ? 0.14f : 0.12f);
  const ImU32 bdr = theme::withAlpha(accentCol, cv.c.dark ? 0.52f : 0.65f);
  cv.dl->AddRectFilled(p0, p1, bg, r);
  cv.dl->AddRect(p0, p1, bdr, r, 0, 1.0f);
  ImGui::PushFont(app().fontMonoBold, cv.font(fontPt));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fontPt), p0, p1, accentCol, text);
  ImGui::PopFont();
}

void gfFillToZero(ImDrawList* dl, const ImVec2* pts, int n, float zeroY, ImU32 col, float aCurve, float aZero) {
  if (n < 2) return;
  const ImVec2 uv = dl->_Data->TexUvWhitePixel;
  const ImU32 cEdge = theme::withAlpha(col, aCurve);
  const ImU32 cZero = theme::withAlpha(col, aZero);
  dl->PrimReserve((n - 1) * 6, (n - 1) * 4);
  for (int i = 0; i < n - 1; ++i) {
    const ImVec2 a = pts[i], b = pts[i + 1];
    const ImDrawIdx idx = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    dl->PrimWriteVtx(a, uv, cEdge);
    dl->PrimWriteVtx(b, uv, cEdge);
    dl->PrimWriteVtx(ImVec2(b.x, zeroY), uv, cZero);
    dl->PrimWriteVtx(ImVec2(a.x, zeroY), uv, cZero);
    dl->PrimWriteIdx(idx);
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 1));
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 2));
    dl->PrimWriteIdx(idx);
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 2));
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 3));
  }
}

// Reference (value 1) left, Legacy (value 0) right engine toggle matching Option A layout.
void gfEngineSwitch(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, bool ref,
                    const char* refHint, const char* legHint, float fontPt = 9.2f) {
  const ParamId pid = t.pid(param);
  const float cw = w * 0.5f;
  const float r = cv.d(3.0f);
  static const char* lbls[2] = {"Reference", "Legacy"};
  const int targetVal[2] = {1, 0};
  const auto& P = theme::pal();
  ImGui::PushID(param);
  for (int i = 0; i < 2; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i == 0 ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool on = (i == 0 ? ref : !ref);
    if (ImGui::InvisibleButton("##gfeng", ImVec2(p1.x - p0.x, p1.y - p0.y)) && !on)
      a.doc.setParam(pid, static_cast<double>(targetVal[i]), false);
    const bool hov = ImGui::IsItemHovered();
    pui::paramMenuItem(a, pid);
    if (i == 0) pui::devItemHere(pid);
    const ImU32 tc = i == 0 ? cv.c.hot : cv.c.mod;
    if (on) {
      dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, tc, cv.c.dark ? 0.22f : 0.16f),
                      theme::mix(P.surface900, tc, cv.c.dark ? 0.14f : 0.10f), r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(tc, cv.c.dark ? 0.68f : 0.80f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), tc, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
    }
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(fontPt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fontPt), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                      on ? tc : hov ? cv.c.text : cv.c.textDim, lbls[i]);
    ImGui::PopFont();
    if (hov) a.setHint(i == 0 ? refHint : legHint);
    ImGui::PopID();
  }
  ImGui::PopID();
}

// Dusk Grid rotary knob supporting center-origin bipolar arcs on 0..1 reference params and dimmed standby look.
bool gfKnob(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float cx, float y, float diam, const char* txt, float cellW,
            ImU32 accentCol, bool selected, bool forceBipolar, bool dimmed, const std::function<std::string(double)>& fmt = {}) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double val = *cur;
  const double shown = pui::shownValue(a, pid, val);
  ImGui::PushID(param);
  const float r = cv.d(diam * 0.5f);
  const ImVec2 center = cv.p(cx, y + diam * 0.5f);
  const ImVec2 p0(center.x - r, center.y - r);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##gfk", ImVec2(r * 2.0f, r * 2.0f));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  audit::nextKind(align::kKnob);
  const pui::KnobTravel tv = pui::knobTravel(a, pid, *desc);
  const bool changed = pui::dragParamItem(a, pid, *desc, val, 150.0f, false);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(tv.pos(*desc, disp), 0.0, 1.0));
  const bool bipolar = forceBipolar || (desc->min < 0.0 && desc->max > 0.0);

  constexpr float kPi = 3.14159265f;
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f;
  const float an = a0 + norm * (a1 - a0);
  const float from = bipolar ? (a0 + a1) * 0.5f : a0;
  const float th = cv.d(diam >= 46.0f ? 3.4f : diam >= 36.0f ? 2.8f : 2.3f);
  const float rr = r - th * 0.5f;
  const ImU32 rawVc = accentCol ? accentCol : (selected || act || hov ? cv.c.hot : cv.c.accent);
  const ImU32 vc = (dimmed && !hov && !act) ? theme::mix(cv.c.textFaint, rawVc, 0.35f) : rawVc;

  cv.dl->PathArcTo(ImVec2(center.x, center.y + cv.d(0.7f)), rr, a0, a1, 32);
  cv.dl->PathStroke(cv.c.cardSheen, 0, th);
  cv.dl->PathArcTo(center, rr, a0, a1, 32);
  cv.dl->PathStroke(cv.c.knobRail, 0, th);
  if (!tv.magnets.empty()) pui::magnetTicks(cv.dl, center, rr, a0, a1, tv.magnets, vc, norm);
  if (std::fabs(an - from) > 0.015f) {
    cv.dl->PathArcTo(center, rr, std::min(from, an), std::max(from, an), 32);
    cv.dl->PathStroke(vc, 0, th * 0.92f);
  } else if (bipolar) {
    cv.dl->AddCircleFilled(ImVec2(center.x + std::cos(an) * rr, center.y + std::sin(an) * rr), th * 0.55f, vc, 12);
  }
  const float cr = r * 0.71f;
  cv.dl->AddCircleFilled(ImVec2(center.x, center.y + cv.d(1.5f)), cr + cv.d(0.5f), cv.c.knobShadow, 28);
  cv.dl->AddCircleFilled(center, cr, cv.c.knobCapBot, 28);
  cv.dl->AddCircleFilled(ImVec2(center.x, center.y - cr * 0.08f), cr * 0.92f, theme::mix(cv.c.knobCapBot, cv.c.knobCapTop, 0.65f), 28);
  cv.dl->PathArcTo(center, cr - cv.d(0.8f), kPi * 1.12f, kPi * 1.88f, 16);
  cv.dl->PathStroke(theme::withAlpha(theme::pal().paper, cv.c.dark ? 0.16f : 0.45f), 0, 1.0f);
  cv.dl->AddCircle(center, cr, (selected && !dimmed) || act || hov ? vc : cv.c.fieldBorder, 28, 1.0f);
  const ImVec2 pt0(center.x + std::cos(an) * cr * 0.24f, center.y + std::sin(an) * cr * 0.24f);
  const ImVec2 pt1(center.x + std::cos(an) * cr * 0.84f, center.y + std::sin(an) * cr * 0.84f);
  cv.dl->AddLine(pt0, pt1, (dimmed && !hov && !act) ? cv.c.textDim : ((selected || act) ? vc : cv.c.textHi),
                 cv.d(diam >= 46.0f ? 2.2f : 1.8f));
  if (pui::paramLinked(a, pid))
    cv.dl->AddCircleFilled(ImVec2(center.x + r * 0.78f, center.y - r * 0.78f), cv.d(2.4f), cv.c.hot, 12);

  const float cw = cv.d(cellW);
  const float lx0 = center.x - cw * 0.5f;
  const char* lbl = txt ? txt : desc->name.c_str();
  const ImVec2 lp = cv.p(cx - cellW * 0.5f, y + diam + 3.0f);
  ImGui::PushFont((selected && !dimmed) ? app().fontBold : nullptr, cv.font(9.8f));
  const ImVec2 lsz = ui::TextSizeExact(lbl);
  cv.dl->PushClipRect(ImVec2(lx0 - 1.0f, lp.y - 1.0f), ImVec2(lx0 + cw + 1.0f, lp.y + cv.d(28.0f)), true);
  const ImU32 lblCol = (dimmed && !hov && !act) ? cv.c.textFaint : ((selected || act) ? vc : cv.c.textDim);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - lsz.x) * 0.5f), lp.y), lblCol, lbl);
  ImGui::PopFont();

  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  ImGui::PushFont(app().fontMono, cv.font(9.5f));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  const float vy = lp.y + cv.d(12.5f);
  const ImU32 valCol = (dimmed && !hov && !act) ? cv.c.textDim : ((selected || act) ? cv.c.textHi : cv.c.text);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - vsz.x) * 0.5f), vy), valCol, vs.c_str());
  cv.dl->PopClipRect();
  ImGui::PopFont();
  ImGui::PopID();
  return changed;
}

// Dusk Grid value bar with optional dimmed standby look for inactive engine parameters.
bool gfValueBar(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, const char* txt,
                ImU32 accentCol, bool dimmed, const std::function<std::string(double)>& fmt = {}) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double val = *cur;
  const double shown = pui::shownValue(a, pid, val);
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##gfvb", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamTrack(a, pid, *desc, val, p0.x, p1.x - p0.x, true);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const float r = cv.d(3.0f);
  const ImU32 rawCol = accentCol ? accentCol : cv.c.hot;
  const ImU32 fillCol = (dimmed && !hov && !act) ? theme::mix(cv.c.textFaint, rawCol, 0.30f) : rawCol;

  cv.dl->AddRectFilled(p0, p1, hov || act ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.28f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, act ? theme::withAlpha(rawCol, 0.80f) : (hov ? cv.c.onBorder : cv.c.fieldBorder), r, 0, 1.0f);
  const bool bip = desc->min < 0.0 && desc->max > 0.0;
  const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f), bw = std::max(1.0f, bx1 - bx0);
  const float by0 = p1.y - cv.d(3.0f), by1 = p1.y - cv.d(1.0f);
  if (bip) {
    const float z = bx0 + bw * static_cast<float>(desc->toNormalized(0.0));
    const float vx = bx0 + bw * norm;
    cv.dl->AddRectFilled(ImVec2(std::min(z, vx), by0), ImVec2(std::max(z, vx) + 1.0f, by1),
                         theme::withAlpha(fillCol, dimmed && !hov && !act ? 0.50f : 0.85f), 1.0f);
  } else if (norm > 0.002f) {
    cv.dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + bw * norm, by1),
                         theme::withAlpha(fillCol, dimmed && !hov && !act ? 0.50f : 0.85f), 1.0f);
  }
  const char* lbl = txt ? txt : desc->name.c_str();
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  ImGui::PushFont(nullptr, cv.font(9.2f));
  const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.2f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(7.0f), ly), (dimmed && !hov && !act) ? cv.c.textFaint : cv.c.textDim, lbl);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(9.2f));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  const float vy = theme::textTop(ImGui::GetFont(), cv.font(9.2f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p1.x - cv.d(7.0f) - vsz.x, vy),
                 act ? cv.c.textHi : (dimmed && !hov ? cv.c.textDim : fillCol), vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

// Dusk Grid read-only telemetry bar (label left, mono readout right, optional progress/bipolar bar).
void gfReadoutBar(const dusk::Canvas& cv, float x, float y, float w, float h, const char* txt, const char* valStr, float fillFrac,
                  bool bipolar, ImU32 barCol, ImU32 valCol, bool drawBar = true) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, r, 0, 1.0f);
  if (drawBar) {
    const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f), bw = std::max(1.0f, bx1 - bx0);
    const float by0 = p1.y - cv.d(3.0f), by1 = p1.y - cv.d(1.0f);
    const float f = std::clamp(fillFrac, 0.0f, 1.0f);
    if (bipolar) {
      const float z = bx0 + bw * 0.5f;
      const float vx = bx0 + bw * f;
      cv.dl->AddRectFilled(ImVec2(std::min(z, vx), by0), ImVec2(std::max(z, vx) + 1.0f, by1), theme::withAlpha(barCol, 0.85f), 1.0f);
    } else if (f > 0.002f) {
      cv.dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + bw * f, by1), theme::withAlpha(barCol, 0.85f), 1.0f);
    }
  }
  const float innerH = p1.y - p0.y - (drawBar ? cv.d(2.0f) : 0.0f);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  ImGui::PushFont(nullptr, cv.font(9.2f));
  const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.2f), p0.y, innerH);
  cv.dl->AddText(ImVec2(p0.x + cv.d(7.0f), ly), cv.c.textDim, txt);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const ImVec2 vsz = ui::TextSizeExact(valStr);
  const float vy = theme::textTop(ImGui::GetFont(), cv.font(9.0f), p0.y, innerH);
  cv.dl->AddText(ImVec2(p1.x - cv.d(7.0f) - vsz.x, vy), valCol, valStr);
  ImGui::PopFont();
  cv.dl->PopClipRect();
}

// Precision Dusk Grid vertical graphic fader with bipolar center-fill, machined thumb, and band readout.
bool gfFader(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float cx, float topY, float trackH, float cellW,
             const char* freqTxt, ImU32 bandCol, ImU32 negCol) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double val = *cur;
  const double shown = pui::shownValue(a, pid, val);
  ImGui::PushID(param);

  const float hitW = cv.d(36.0f);
  const ImVec2 tp0 = cv.p(cx, topY);
  const float th = cv.d(trackH);
  ImGui::SetCursorScreenPos(ImVec2(tp0.x - hitW * 0.5f, tp0.y - cv.d(6.0f)));
  ImGui::InvisibleButton("##gffad", ImVec2(hitW, th + cv.d(12.0f)));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamTrack(a, pid, *desc, val, tp0.y, th, false);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const float zNorm = static_cast<float>(std::clamp(desc->toNormalized(0.0), 0.0, 1.0));

  const float slotW = cv.d(6.0f);
  const ImVec2 s0(tp0.x - slotW * 0.5f, tp0.y), s1(tp0.x + slotW * 0.5f, tp0.y + th);
  const float yZero = tp0.y + (1.0f - zNorm) * th;
  const float yCap = tp0.y + (1.0f - norm) * th;

  // Recessed vertical rail + 0 dB center notch ticks
  cv.dl->AddRectFilled(s0, s1, cv.c.fieldBg, cv.d(3.0f));
  cv.dl->AddRect(s0, s1, cv.c.fieldBorder, cv.d(3.0f), 0, 1.0f);
  cv.dl->AddLine(ImVec2(tp0.x - cv.d(14.0f), yZero), ImVec2(s0.x - cv.d(2.0f), yZero), cv.c.gridLine, 1.0f);
  cv.dl->AddLine(ImVec2(s1.x + cv.d(2.0f), yZero), ImVec2(tp0.x + cv.d(14.0f), yZero), cv.c.gridLine, 1.0f);

  // Bipolar fill from 0 dB to current cap
  if (std::fabs(yCap - yZero) > 1.0f) {
    cv.dl->AddRectFilled(ImVec2(s0.x + cv.d(1.2f), std::min(yZero, yCap)),
                         ImVec2(s1.x - cv.d(1.2f), std::max(yZero, yCap)),
                         theme::withAlpha(bandCol, cv.c.dark ? 0.85f : 0.90f), cv.d(1.5f));
  }

  // Machined fader thumb cap
  const float capW = cv.d(24.0f), capH = cv.d(11.0f);
  const ImVec2 c0(tp0.x - capW * 0.5f, yCap - capH * 0.5f), c1(tp0.x + capW * 0.5f, yCap + capH * 0.5f);
  if (cv.c.dark)
    cv.dl->AddRectFilled(ImVec2(c0.x, c0.y + cv.d(1.5f)), ImVec2(c1.x, c1.y + cv.d(2.0f)), cv.c.knobShadow, cv.d(2.5f));
  dusk::vgradRect(cv.dl, c0, c1, hov || act ? theme::mix(cv.c.raisedTop, cv.c.textHi, 0.14f) : cv.c.raisedTop, cv.c.knobCapBot, cv.d(2.5f));
  cv.dl->AddLine(ImVec2(c0.x + cv.d(2.0f), c0.y + 1.0f), ImVec2(c1.x - cv.d(2.0f), c0.y + 1.0f), cv.c.cardSheen, 1.0f);
  cv.dl->AddRect(c0, c1, act || hov ? bandCol : cv.c.fieldBorder, cv.d(2.5f), 0, 1.0f);
  cv.dl->AddLine(ImVec2(c0.x + cv.d(4.0f), yCap), ImVec2(c1.x - cv.d(4.0f), yCap), bandCol, cv.d(1.8f));
  if (pui::paramLinked(a, pid))
    cv.dl->AddCircleFilled(ImVec2(c1.x - cv.d(2.5f), c0.y + cv.d(2.5f)), cv.d(2.0f), cv.c.hot, 10);

  // Band frequency title + signed dB readout below
  const float cw = cv.d(cellW);
  const float lx0 = tp0.x - cw * 0.5f;
  const float ly = tp0.y + th + cv.d(10.0f);
  cv.dl->PushClipRect(ImVec2(lx0 - 1.0f, ly - 1.0f), ImVec2(lx0 + cw + 1.0f, ly + cv.d(30.0f)), true);
  ImGui::PushFont(app().fontBold, cv.font(9.4f));
  const ImVec2 fsz = ui::TextSizeExact(freqTxt);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - fsz.x) * 0.5f), ly), act || hov ? cv.c.textHi : cv.c.text, freqTxt);
  ImGui::PopFont();

  char dbBuf[20];
  if (std::fabs(disp) < 0.05) std::snprintf(dbBuf, sizeof dbBuf, "0.0 dB");
  else std::snprintf(dbBuf, sizeof dbBuf, "%+.1f dB", disp);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const ImVec2 vsz = ui::TextSizeExact(dbBuf);
  const ImU32 dbCol = std::fabs(disp) < 0.05 ? cv.c.textDim : (disp > 0.0 ? bandCol : negCol);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - vsz.x) * 0.5f), ly + cv.d(13.0f)), act ? cv.c.textHi : dbCol, dbBuf);
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

std::string gfFmtShiftHz(double hz) {
  char b[32];
  if (std::fabs(hz) >= 1000.0) std::snprintf(b, sizeof b, "%+.2f kHz", hz / 1000.0);
  else std::snprintf(b, sizeof b, "%+.2f Hz", hz);
  return b;
}

// Exact 16th-order Linkwitz-Riley HPF magnitude (matches FreqShiftRef.h Lr16).
double gfLr16HpMag(double hz, double cutHz, double sr, int law) {
  static constexpr double kQ[2][4] = {
      {0.5098, 0.6013, 0.9000, 2.5629},
      {0.5097956, 0.6013449, 0.8999762, 2.5629153},
  };
  const double fc = std::clamp(cutHz, 20.0, 20000.0);
  double m = 1.0;
  for (int k = 0; k < 4; ++k) {
    dsp::Biquad bq;
    bq.set(dsp::Biquad::HighPass, sr, fc, kQ[law >= 1 ? 1 : 0][k], 0.0);
    m *= bq.magnitude(hz, sr);
  }
  return m * m;  // 8th-order Butterworth applied twice = 16th-order LR
}

// ================================================================ Freq Shifter (K-401 Batch 9 Option A: Dusk Grid)
// 800 x 542 Linear-Hz SSB Spectrum & Quadrature Lab preserving all 19 real parameters:
//   - Top mode & metering bar: Reference / Legacy switch, live shift readout pill, type/law badge, L/R meters
//   - Upper hero visualisers: Linear-Hz SSB harmonic-shift spectrum (original overtones, Upper +df amber /
//     Lower -df cyan stereo sidebands, barber-pole feedback cascade, 16th-order LR anti-fold guard) beside
//     live L/R Quadrature Carrier scope with per-channel sideband split bars
//   - Lower 3 cards: Shift Core & Mode (Hero Frequency, Effective Shift LCD, Shift Law, Type, Range, Anti-Fold),
//     Sideband Shape, Phase & Mix (Shape L/R, Stereo Width, Start Phase, L/R Phase, Feedback, Dry/Wet, live
//     Sideband Balance & Feedback Saturation bars), and Legacy Engine 7-param standby column activating cleanly in Legacy mode.
void editorFreqShiftFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 800.0f, kH = 542.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 40);
  const auto& C = cv.c;
  const ImU32 violetCol = theme::mix(theme::litRole(theme::role::kStamp), theme::litRole(theme::role::kSlice), 0.36f);
  const ImU32 roseCol = theme::mix(theme::litRole(theme::role::kMute), C.danger, 0.32f);

  const bool ref = ival(st, FsModel, 1) == 1;
  const int type = std::clamp(ival(st, FsType, 1), 0, 2);
  const int range = std::clamp(ival(st, FsRange, 0), 0, 2);
  const int law = std::clamp(ival(st, FsLaw, 1), 0, 1);
  const double sr = std::max(8000.0, a.engine.sampleRate());
  const double tempo = std::max(1.0, a.doc.song().tempo);

  const double freqPos = val(st, FsFreqPos, 0.5f);
  const double mixRef = val(st, FsMixRef, 1.0f);
  const double lrPhase = val(st, FsLrPhase, 0.0f);
  const double fbRef = val(st, FsFeedbackRef, 0.5f);
  const double startRef = val(st, FsStartRef, 0.5f);
  const double shapeL = val(st, FsShapeL, 1.0f);
  const double shapeR = val(st, FsShapeR, 1.0f);
  const double widthVal = val(st, FsWidth, 1.0f);
  const double legShift = val(st, FsShift, 50.0f);
  const double legWide = val(st, FsShiftWide, 0.0f);
  const double legBeats = val(st, FsShiftBeats, 1.0f);
  const double legFb = val(st, FsFeedback, 0.0f);
  const double legStereo = val(st, FsStereo, 0.25f);
  const double legMix = val(st, FsMix, 0.5f);
  const double legStart = val(st, FsStartPhase, 0.0f);

  const double hz = ref ? fsref::shiftHz(freqPos, type, range, tempo, law)
                        : (range == 1 ? legWide : range == 2 ? legBeats * tempo / 60.0 : legShift);
  const std::string shiftStr = gfFmtShiftHz(hz);
  const double fbSigned = ref ? (2.0 * fbRef - 1.0) : legFb;
  const double kfb = ref ? std::tanh(1.005 * fbSigned) : std::clamp(fbSigned, -0.95, 0.95);
  const double wetVis = ref ? std::clamp(0.18 + 0.82 * std::min(1.0, 2.0 * mixRef), 0.18, 1.0)
                            : std::clamp(0.18 + 0.82 * legMix, 0.18, 1.0);
  const double startDeg = ref ? (startRef - 0.5) * 360.0 : legStart;
  const double lrDeg = ref ? lrPhase * 90.0 : legStereo * 180.0;

  // ---- Top Mode & Metering Bar (y=8, h=32)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) dusk::card(cv, 12, 8, 776, 32);
  if (b2ed::items(t)) {
  ImGui::PushID("top_eng");
  gfEngineSwitch(a, t, cv, FsModel, 322, 13, 152, 22, ref,
                 "Reference engine: steep filter against fold-over in HQ, soft-limited feedback",
                 "Legacy engine: shift in Hz or beats, oversampled HQ, feedback either way");
  ImGui::PopID();
  gfPillBadge(cv, 482, 14, 98, 20, shiftStr.c_str(), ref ? C.hot : C.mod, 9.0f);
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 40);
  {
    static const char* kTypeTag[3] = {"SHIFTER", "SHIFTER HQ", "RING MOD"};
    char badge[48];
    if (ref) std::snprintf(badge, sizeof badge, "%s \xC2\xB7 LAW %d", kTypeTag[type], law + 1);
    else std::snprintf(badge, sizeof badge, "LEGACY \xC2\xB7 %s", kTypeTag[type]);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.2f));
    const ImVec2 bs = ui::TextSizeExact(badge);
    const float by = theme::textTop(ImGui::GetFont(), cv.font(9.2f), cv.p(0, 8).y, cv.d(32.0f));
    cv.dl->AddText(ImVec2(cv.p(752, 0).x - bs.x, by), ref ? C.text : C.mod, badge);
    ImGui::PopFont();
  }
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(cv, 762, 14, 15, 20, outDb, false, 48.0f);  // output level (the tap is mono)
  }
  if (b2ed::inStrip()) return;

  // ---- Upper Hero Row (y=48, h=194)
  // 1. Linear-Hz SSB Harmonic-Shift Spectrum (x=12, w=526)
  dusk::card(cv, 12, 48, 526, 194);
  {
    char rCap[48];
    const char* rRng = range == 0 ? (ref ? "FINE \xC2\xB1""200 Hz" : "FINE \xC2\xB1""1 kHz")
                                  : (range == 1 ? "WIDE \xC2\xB1""20 kHz" : "TEMPO SYNC");
    const char* rMode = type == 1 ? (ref ? "HQ" : "2x HQ") : (type == 2 ? "RING MOD" : "SHIFT");
    std::snprintf(rCap, sizeof rCap, "%s \xC2\xB7 %s", rRng, rMode);
    dusk::caption(cv, 22, 57, 506, "HARMONICS BEFORE AND AFTER THE SHIFT", rCap, ref ? C.hot : C.mod);
  }
  {
    const auto sw = dusk::well(cv, 22, 73, 506, 159);
    const ImVec2 sp0 = sw.first, sp1 = sw.second;
    const float ww = sp1.x - sp0.x, hh = sp1.y - sp0.y;
    const float padL = cv.d(30.0f), padR = cv.d(12.0f), padT = cv.d(22.0f), padB = cv.d(18.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    const float baseY = sp0.y + padT + ph;

    // Adaptive linear-Hz span: 0..1500 Hz for Fine/Tempo/moderate shifts; expands cleanly in Wide mode.
    const double absHz = std::fabs(hz);
    const double fMax = absHz <= 260.0 ? 1500.0 : absHz <= 1200.0 ? 5000.0 : absHz <= 3500.0 ? 12000.0 : 20000.0;
    auto fToX = [&](double f) { return sp0.x + padL + static_cast<float>(std::clamp(f / fMax, 0.0, 1.0)) * pw; };
    auto ampToY = [&](double amp) { return baseY - static_cast<float>(std::clamp(amp, 0.0, 1.0)) * (ph - cv.d(8.0f)); };

    cv.dl->PushClipRect(ImVec2(sp0.x + 1.0f, sp0.y + 1.0f), ImVec2(sp1.x - 1.0f, sp1.y - 1.0f), true);

    // Linear frequency grid
    ImGui::PushFont(app().fontMono, cv.font(7.8f));
    const double stepHz = fMax <= 1600.0 ? 200.0 : fMax <= 5500.0 ? 1000.0 : fMax <= 12500.0 ? 2000.0 : 4000.0;
    for (double f = 0.0; f <= fMax - stepHz * 0.25; f += stepHz) {
      const float gx = fToX(f);
      cv.dl->AddLine(ImVec2(gx, sp0.y + padT), ImVec2(gx, baseY), C.gridSub, 1.0f);
      char tb[16];
      if (f < 1.0) std::snprintf(tb, sizeof tb, "0 Hz");
      else if (f >= 1000.0) std::snprintf(tb, sizeof tb, "%.1fk", f / 1000.0);
      else std::snprintf(tb, sizeof tb, "%.0f Hz", f);
      const ImVec2 ts = ui::TextSizeExact(tb);
      float tx = gx - ts.x * 0.5f;
      if (f < 1.0) tx = gx;
      else if (gx + ts.x * 0.5f > sp1.x - cv.d(4.0f)) tx = sp1.x - cv.d(4.0f) - ts.x;
      cv.dl->AddText(ImVec2(tx, sp1.y - cv.d(13.5f)), C.textFaint, tb);
    }
    for (int idx = 0; idx < 3; ++idx) {
      const int dbVal = -12 * idx;
      const float gy = sp0.y + padT + static_cast<float>(idx) * (ph * 0.42f) + cv.d(8.0f);
      dusk::dashedLine(cv.dl, ImVec2(sp0.x + padL, gy), ImVec2(sp0.x + padL + pw, gy), C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char dbLbl[8];
      std::snprintf(dbLbl, sizeof dbLbl, "%d", dbVal);
      const ImVec2 ts = ui::TextSizeExact(dbLbl);
      cv.dl->AddText(ImVec2(sp0.x + padL - cv.d(5.0f) - ts.x, gy - ts.y * 0.5f), C.textFaint, dbLbl);
    }
    ImGui::PopFont();

    // Subtle live audio spectrum backdrop (when live signal is present)
    {
      constexpr int kSpecN = 64;
      float sDb[kSpecN];
      pui::spectrum(t.tap(a), t.key() ^ 0x465301ull, kSpecN, sDb, sr);
      for (int i = 0; i < kSpecN; ++i) {
        if (sDb[i] <= -88.0f) continue;
        const double f0s = 20.0 * std::pow(1000.0, static_cast<double>(i) / kSpecN);
        const double f1s = 20.0 * std::pow(1000.0, static_cast<double>(i + 1) / kSpecN);
        if (f0s > fMax) break;
        const float x0s = fToX(f0s), x1s = std::max(x0s + cv.d(1.5f), fToX(std::min(f1s, fMax)));
        const float bH = std::clamp((sDb[i] + 84.0f) / 84.0f, 0.0f, 1.0f) * (ph - cv.d(8.0f));
        if (bH > 1.0f)
          cv.dl->AddRectFilled(ImVec2(x0s, baseY - bH), ImVec2(x1s, baseY), theme::withAlpha(C.text, C.dark ? 0.08f : 0.10f));
      }
    }

    // 16th-Order Linkwitz-Riley HQ Anti-Fold Guard Region (0..|hz|) when Reference Shifter HQ is active
    if (ref && type == 1 && absHz >= 1.0) {
      const float guardX = fToX(std::min(absHz, fMax * 0.45));
      cv.dl->AddRectFilled(ImVec2(sp0.x + padL, sp0.y + padT), ImVec2(std::max(sp0.x + padL + cv.d(5.0f), guardX), baseY),
                           theme::withAlpha(violetCol, C.dark ? 0.14f : 0.16f));
      constexpr int kLrPts = 64;
      ImVec2 lrPts[kLrPts];
      const double fCurveMax = std::min(fMax, std::max(240.0, absHz * 4.0));
      for (int i = 0; i < kLrPts; ++i) {
        const double f = 5.0 + (static_cast<double>(i) / (kLrPts - 1)) * (fCurveMax - 5.0);
        const double m = gfLr16HpMag(f, absHz, sr, law);
        lrPts[i] = ImVec2(fToX(f), ampToY(m * 0.94));
      }
      for (int i = 0; i + 1 < kLrPts; i += 2) {
        cv.dl->AddLine(lrPts[i], lrPts[i + 1], theme::withAlpha(violetCol, 0.88f), cv.d(1.15f));
      }
      ImGui::PushFont(app().fontMonoBold, cv.font(7.6f));
      cv.dl->AddText(ImVec2(guardX + cv.d(5.0f), sp0.y + padT + cv.d(3.0f)), violetCol, "FOLD-OVER GUARD");
      ImGui::PopFont();
    }

    // Harmonic overtone series f_k = k * f0 illustrating linear +df / -df inharmonic shift + feedback cascade
    const double f0 = fMax <= 1600.0 ? 220.0 : fMax <= 5500.0 ? 700.0 : fMax <= 12500.0 ? 1800.0 : 3000.0;
    const bool isRing = (type == 2);
    const double upWeight = (isRing ? 0.82 : (ref ? std::max(0.24, shapeL * 0.96) : 0.92)) * wetVis;
    const double dnWeight = (isRing ? 0.82 : (ref ? std::max(0.20, (1.0 - shapeR) * 0.92) : 0.18)) * wetVis;

    for (int k = 1; k <= 6; ++k) {
      const double fk = k * f0;
      if (fk > fMax - f0 * 0.15) break;
      const double amp = 0.92 / std::pow(static_cast<double>(k), 0.58);
      const float xOrig = fToX(fk);
      const float yOrig = ampToY(amp);

      // 1. Original dry harmonic stem (dashed slate)
      dusk::dashedLine(cv.dl, ImVec2(xOrig, baseY), ImVec2(xOrig, yOrig), theme::withAlpha(C.textDim, C.dark ? 0.48f : 0.55f),
                       cv.d(2.5f), cv.d(2.5f), cv.d(1.2f));
      cv.dl->AddCircleFilled(ImVec2(xOrig, yOrig), cv.d(2.0f), theme::withAlpha(C.textDim, 0.70f), 10);

      // 2. Upper Sideband (fk + hz) in Amber
      const double fUp = fk + hz;
      if (fUp > 10.0 && fUp < fMax - 12.0) {
        const double aUp = amp * upWeight;
        const float xUp = fToX(fUp), yUp = ampToY(aUp);
        if (C.dark) cv.dl->AddLine(ImVec2(xUp, baseY), ImVec2(xUp, yUp), theme::withAlpha(C.hot, 0.18f), cv.d(4.0f));
        cv.dl->AddLine(ImVec2(xUp, baseY), ImVec2(xUp, yUp), C.hot, cv.d(1.9f));
        dusk::glowDot(cv.dl, ImVec2(xUp, yUp), cv.d(2.3f), C.hot, C.dark);
      }

      // 3. Lower Sideband (fk - hz) in Cyan
      const double fDn = fk - hz;
      if (fDn > 10.0 && fDn < fMax - 12.0 && (ref || isRing || std::fabs(shapeR - 1.0) > 0.05)) {
        const double aDn = amp * dnWeight;
        const float xDn = fToX(fDn), yDn = ampToY(aDn);
        if (C.dark) cv.dl->AddLine(ImVec2(xDn, baseY), ImVec2(xDn, yDn), theme::withAlpha(C.mod, 0.16f), cv.d(4.0f));
        cv.dl->AddLine(ImVec2(xDn, baseY), ImVec2(xDn, yDn), C.mod, cv.d(1.8f));
        dusk::glowDot(cv.dl, ImVec2(xDn, yDn), cv.d(2.2f), C.mod, C.dark);
      }

      // 4. Barber-pole feedback cascades (fk + 2*hz, fk + 3*hz) in Coral Rose
      if (std::fabs(kfb) > 0.04 && absHz >= 1.0) {
        for (int step = 2; step <= 3; ++step) {
          const double fFb = fk + step * hz;
          if (fFb > 10.0 && fFb < fMax - 12.0) {
            const double aFb = amp * std::pow(std::fabs(kfb), static_cast<double>(step - 1)) * (step == 2 ? 0.68 : 0.45);
            if (aFb > 0.06) {
              const float xFb = fToX(fFb), yFb = ampToY(aFb);
              cv.dl->AddLine(ImVec2(xFb, baseY), ImVec2(xFb, yFb), theme::withAlpha(roseCol, step == 2 ? 0.85f : 0.56f), cv.d(1.4f));
              cv.dl->AddCircleFilled(ImVec2(xFb, yFb), cv.d(1.5f), theme::withAlpha(roseCol, 0.88f), 10);
            }
          }
        }
      }

      // 5. Crisp shift vector arrows in open sky on k=2 and k=3
      if ((k == 2 || k == 3) && absHz >= 3.0) {
        const float by = std::max(sp0.y + padT + cv.d(15.0f), yOrig - cv.d(13.0f));
        const float xU = fToX(std::clamp(fk + hz, 0.0, fMax));
        const float xD = fToX(std::clamp(fk - hz, 0.0, fMax));
        const float dirU = xU >= xOrig ? 1.0f : -1.0f;
        const float dirD = xD >= xOrig ? 1.0f : -1.0f;
        if (std::fabs(xU - xOrig) > cv.d(6.0f)) {
          cv.dl->AddLine(ImVec2(xOrig, by), ImVec2(xU, by), C.hot, cv.d(1.1f));
          cv.dl->AddTriangleFilled(ImVec2(xU, by), ImVec2(xU - dirU * cv.d(4.0f), by - cv.d(2.4f)),
                                   ImVec2(xU - dirU * cv.d(4.0f), by + cv.d(2.4f)), C.hot);
        }
        if (std::fabs(xD - xOrig) > cv.d(6.0f)) {
          cv.dl->AddLine(ImVec2(xOrig, by + cv.d(6.0f)), ImVec2(xD, by + cv.d(6.0f)), C.mod, cv.d(1.0f));
          cv.dl->AddTriangleFilled(ImVec2(xD, by + cv.d(6.0f)), ImVec2(xD - dirD * cv.d(4.0f), by + cv.d(3.6f)),
                                   ImVec2(xD - dirD * cv.d(4.0f), by + cv.d(8.4f)), C.mod);
        }
        if (k == 2) {
          char uLbl[20], dLbl[20];
          if (absHz >= 1000.0) {
            std::snprintf(uLbl, sizeof uLbl, "%+.1fk", hz / 1000.0);
            std::snprintf(dLbl, sizeof dLbl, "%+.1fk", -hz / 1000.0);
          } else {
            std::snprintf(uLbl, sizeof uLbl, "%+.0f Hz", hz);
            std::snprintf(dLbl, sizeof dLbl, "%+.0f Hz", -hz);
          }
          ImGui::PushFont(app().fontMonoBold, cv.font(7.6f));
          const ImVec2 usz = ui::TextSizeExact(uLbl);
          const ImVec2 dsz = ui::TextSizeExact(dLbl);
          cv.dl->AddText(ImVec2(dirU > 0 ? xU + cv.d(4.0f) : xU - cv.d(4.0f) - usz.x, by - cv.d(4.5f)), C.hot, uLbl);
          const float dLeftX = dirD < 0 ? xD - cv.d(4.0f) - dsz.x : xD + cv.d(4.0f);
          const float prevStemX = fToX(std::clamp(f0 + hz, 0.0, fMax));
          const bool collidesPrev = (dirD < 0) && (dLeftX < prevStemX + cv.d(7.0f));
          if (collidesPrev) {
            cv.dl->AddText(ImVec2(std::max(sp0.x + padL + cv.d(2.0f), (xD + xOrig - dsz.x) * 0.5f), by + cv.d(9.5f)), C.mod, dLbl);
          } else {
            cv.dl->AddText(ImVec2(dLeftX, by + cv.d(1.5f)), C.mod, dLbl);
          }
          ImGui::PopFont();
        }
      }
    }

    // Top micro-legend + live delta-f readout
    ImGui::PushFont(app().fontMonoBold, cv.font(7.6f));
    cv.dl->AddText(ImVec2(sp0.x + padL + cv.d(2.0f), sp0.y + cv.d(6.0f)), C.textFaint,
                   "ORIGINAL (DASHED) \xC2\xB7 LEFT (AMBER) \xC2\xB7 RIGHT (BLUE)");
    char dfBuf[36];
    std::snprintf(dfBuf, sizeof dfBuf, "\xCE\x94""f = %s", shiftStr.c_str());
    const ImVec2 dfSz = ui::TextSizeExact(dfBuf);
    cv.dl->AddText(ImVec2(sp1.x - padR - dfSz.x, sp0.y + cv.d(6.0f)), C.hot, dfBuf);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // 2. Carrier & Sidebands Quadrature Scope (x=548, w=240)
  dusk::card(cv, 548, 48, 240, 194);
  {
    char stCap[24];
    std::snprintf(stCap, sizeof stCap, "START %+.0f\xC2\xB0", startDeg);
    dusk::caption(cv, 558, 57, 220, "CARRIER & SIDEBANDS", stCap, C.mod);
  }
  {
    const auto cw = dusk::well(cv, 558, 73, 220, 159);
    const ImVec2 cp0 = cw.first, cp1 = cw.second;
    const float ww = cp1.x - cp0.x, hh = cp1.y - cp0.y;
    const float padL = cv.d(10.0f), padR = cv.d(10.0f), padT = cv.d(22.0f), padB = cv.d(36.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    const float cy = cp0.y + padT + ph * 0.5f;
    const float amp = ph * 0.39f;

    cv.dl->PushClipRect(ImVec2(cp0.x + 1.0f, cp0.y + 1.0f), ImVec2(cp1.x - 1.0f, cp1.y - 1.0f), true);
    dusk::dashedLine(cv.dl, ImVec2(cp0.x + padL, cy), ImVec2(cp0.x + padL + pw, cy), C.gridLine, cv.d(2.5f), cv.d(2.5f));
    for (float frac : {0.25f, 0.5f, 0.75f}) {
      const float gx = cp0.x + padL + pw * frac;
      cv.dl->AddLine(ImVec2(gx, cp0.y + padT), ImVec2(gx, cp0.y + padT + ph), C.gridSub, 1.0f);
    }

    // Start phase vertical trigger marker
    const double startFrac = std::fmod((ref ? (startRef - 0.5) : (legStart / 360.0)) + 1.0, 1.0);
    const float sx = cp0.x + padL + static_cast<float>(startFrac) * (pw * 0.33f);
    dusk::dashedLine(cv.dl, ImVec2(sx, cp0.y + padT), ImVec2(sx, cp0.y + padT + ph), theme::withAlpha(C.led, 0.80f), cv.d(2.0f), cv.d(2.0f));

    // Quadrature Carrier L (Amber) and R (Cyan) matching FreqShiftRef.h & Legacy warp
    constexpr int kPts = 110;
    ImVec2 ptsL[kPts], ptsR[kPts];
    const double ph0 = ref ? startRef : (legStart / 360.0);
    const double phOffR = ref ? 0.25 * lrPhase : 0.5 * legStereo;
    const double modL = ref ? (0.35 + 0.65 * std::fabs(2.0 * shapeL - 1.0)) : 1.0;
    const double modR = ref ? (0.35 + 0.65 * std::fabs(2.0 * shapeR - 1.0)) : 1.0;
    auto legWarp = [](double v, double shp) { return shp >= 0.999 ? v : (v < 0 ? -1.0 : 1.0) * std::pow(std::fabs(v), std::max(0.05, shp)); };
    for (int i = 0; i < kPts; ++i) {
      const double u = static_cast<double>(i) / (kPts - 1);
      const double thL = dsp::kTwoPi * (u * 2.5 + ph0);
      const double thR = dsp::kTwoPi * (u * 2.5 + ph0 + phOffR);
      const double cL = ref ? std::cos(thL) * modL : legWarp(std::cos(thL), shapeL);
      const double cR = ref ? std::cos(thR) * modR : legWarp(std::cos(thR), shapeR);
      ptsL[i] = ImVec2(cp0.x + padL + static_cast<float>(u) * pw, cy - static_cast<float>(cL) * amp);
      ptsR[i] = ImVec2(cp0.x + padL + static_cast<float>(u) * pw, cy - static_cast<float>(cR) * amp);
    }
    dusk::glowPoly(cv.dl, ptsR, kPts, C.mod, cv.d(1.45f), C.dark);
    dusk::glowPoly(cv.dl, ptsL, kPts, C.hot, cv.d(1.65f), C.dark);

    // Inline Shape L / Shape R sideband split bars
    const float by = cp0.y + padT + ph + cv.d(6.0f);
    const float bw = pw * 0.46f;
    char lLbl[20], rLbl[20];
    if (type == 2) {
      std::snprintf(lLbl, sizeof lLbl, "L: RING");
      std::snprintf(rLbl, sizeof rLbl, "R: RING");
    } else if (!ref) {
      std::snprintf(lLbl, sizeof lLbl, "L: WARP %.0f%%", shapeL * 100.0);
      std::snprintf(rLbl, sizeof rLbl, "R: WARP %.0f%%", shapeR * 100.0);
    } else {
      if (shapeL >= 0.5) std::snprintf(lLbl, sizeof lLbl, "L: %.0f%% UP", shapeL * 100.0);
      else std::snprintf(lLbl, sizeof lLbl, "L: %.0f%% DN", (1.0 - shapeL) * 100.0);
      if (shapeR >= 0.5) std::snprintf(rLbl, sizeof rLbl, "R: %.0f%% UP", shapeR * 100.0);
      else std::snprintf(rLbl, sizeof rLbl, "R: %.0f%% DN", (1.0 - shapeR) * 100.0);
    }
    ImGui::PushFont(app().fontMonoBold, cv.font(7.6f));
    cv.dl->AddText(ImVec2(cp0.x + padL, by), C.hot, lLbl);
    const float barY = by + cv.d(12.0f), barH = cv.d(5.0f);
    cv.dl->AddRectFilled(ImVec2(cp0.x + padL, barY), ImVec2(cp0.x + padL + bw, barY + barH), C.fieldBg, cv.d(2.0f));
    cv.dl->AddRectFilled(ImVec2(cp0.x + padL, barY), ImVec2(cp0.x + padL + bw * static_cast<float>(shapeL), barY + barH),
                         theme::withAlpha(C.hot, 0.88f), cv.d(2.0f));

    const float rx = cp0.x + padL + pw - bw;
    cv.dl->AddText(ImVec2(rx, by), C.mod, rLbl);
    cv.dl->AddRectFilled(ImVec2(rx, barY), ImVec2(rx + bw, barY + barH), C.fieldBg, cv.d(2.0f));
    const float rFillW = bw * static_cast<float>(shapeR >= 0.5 ? shapeR : (1.0 - shapeR));
    const float rFillX = shapeR >= 0.5 ? rx : (rx + bw - rFillW);
    cv.dl->AddRectFilled(ImVec2(rFillX, barY), ImVec2(rFillX + rFillW, barY + barH), theme::withAlpha(C.mod, 0.88f), cv.d(2.0f));

    cv.dl->AddText(ImVec2(cp0.x + padL, cp0.y + cv.d(6.0f)), C.textFaint, "QUADRATURE CARRIER");
    char lrCap[20];
    std::snprintf(lrCap, sizeof lrCap, "L/R %.0f\xC2\xB0", lrDeg);
    const ImVec2 lrSz = ui::TextSizeExact(lrCap);
    cv.dl->AddText(ImVec2(cp1.x - padR - lrSz.x, cp0.y + cv.d(6.0f)), C.mod, lrCap);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // ---- Lower Deck (y=252, h=278): 3 Balanced Dusk Grid Cards
  // Card 1: Shift Core & Mode (x=12, w=254, h=278)
  dusk::card(cv, 12, 252, 254, 278, ref);
  dusk::cardStripe(cv, 12, 252, 254, ref ? C.hot : theme::mix(C.textFaint, C.hot, 0.35f));
  dusk::caption(cv, 22, 263, 234, "SHIFT CORE & MODE", shiftStr.c_str(), ref ? C.hot : C.mod);
  gfKnob(a, t, cv, FsFreqPos, 78, 282, 54, "Frequency", 98, C.hot, ref, type != 2, !ref, [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.1f%%", v * 100.0);
    return std::string(b);
  });
  // Effective Shift LCD + Shift Law beside Hero Frequency knob
  {
    const ImVec2 b0 = cv.p(142, 284), b1 = cv.p(256, 322);
    cv.dl->AddRectFilled(b0, b1, C.fieldBg, cv.d(4.0f));
    cv.dl->AddRect(b0, b1, C.fieldBorder, cv.d(4.0f), 0, 1.0f);
    ImGui::PushFont(app().fontMonoBold, cv.font(7.6f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(7.6f), ImVec2(b0.x, b0.y + cv.d(2.0f)), ImVec2(b1.x, b0.y + cv.d(14.0f)),
                      C.textFaint, "EFFECTIVE SHIFT");
    ImGui::PopFont();
    ImGui::PushFont(app().fontMonoBold, cv.font(11.8f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(11.8f), ImVec2(b0.x + cv.d(3.0f), b0.y + cv.d(15.0f)),
                      ImVec2(b1.x - cv.d(3.0f), b1.y - cv.d(2.0f)), ref ? C.hot : C.mod, shiftStr.c_str());
    ImGui::PopFont();

    ImGui::PushFont(app().fontMonoBold, cv.font(7.8f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(7.8f), cv.p(142, 326), cv.p(256, 338), C.textFaint, "SHIFT LAW");
    ImGui::PopFont();
    static const char* kLaws[2] = {"Law 1", "Law 2"};
    dusk::tintSeg(a, t, cv, FsLaw, 142, 339, 114, 21, kLaws, 2, violetCol, 9.0f, dusk::TintOpts().dim(!ref));
  }
  dusk::rule(cv, 22, 376, 234);
  dusk::caption(cv, 22, 384, 234, "TYPE");
  {
    static const char* kTypes[3] = {"Shifter", "Shifter HQ", "Ring Mod"};
    dusk::tintSeg(a, t, cv, FsType, 22, 398, 234, 23, kTypes, 3, C.hot, 9.0f);
  }
  dusk::caption(cv, 22, 430, 234, ref ? "RANGE (REF: \xC2\xB1""200 Hz / \xC2\xB1""20 kHz / TEMPO)" : "RANGE (LEGACY: \xC2\xB1""1 kHz / \xC2\xB1""20 kHz / TEMPO)");
  {
    static const char* kRanges[3] = {"Fine", "Wide", "Tempo"};
    dusk::tintSeg(a, t, cv, FsRange, 22, 444, 234, 23, kRanges, 3, C.mod, 9.0f);
  }
  {
    const char* afVal = type == 1 ? (ref ? "Steep filter" : "2x Oversample") : (type == 2 ? "Ring Mod" : "Single shift");
    gfReadoutBar(cv, 22, 478, 234, 24, "HQ Anti-Fold", afVal, 0.0f, false, violetCol, type == 1 ? violetCol : C.textDim, false);
  }

  // Card 2: Sideband Shape, Phase & Mix (x=276, w=292, h=278)
  dusk::card(cv, 276, 252, 292, 278);
  dusk::cardStripe(cv, 276, 252, 292, C.mod);
  {
    char stBuf[24];
    std::snprintf(stBuf, sizeof stBuf, "STEREO %.0f%%", widthVal * 100.0);
    dusk::caption(cv, 286, 263, 272, "SIDEBAND SHAPE, PHASE & MIX", stBuf, C.mod);
  }
  auto fmtPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
    return std::string(b);
  };
  gfKnob(a, t, cv, FsShapeL, 328, 283, 40, "Shape L", 76, C.hot, true, false, false, fmtPct);
  gfKnob(a, t, cv, FsShapeR, 422, 283, 40, "Shape R", 76, C.mod, true, false, false, fmtPct);
  gfKnob(a, t, cv, FsWidth, 516, 283, 40, "Stereo Width", 84, violetCol, false, false, false, fmtPct);
  dusk::rule(cv, 286, 360, 272);
  gfKnob(a, t, cv, FsStartRef, 316, 372, 34, "Start Phase", 68, C.led, false, true, !ref, [](double v) {
    char b[16];
    const int d = static_cast<int>(std::lround((v - 0.5) * 360.0));
    if (d == 0) std::snprintf(b, sizeof b, "0\xC2\xB0");
    else std::snprintf(b, sizeof b, "%+d\xC2\xB0", d);
    return std::string(b);
  });
  gfKnob(a, t, cv, FsLrPhase, 386, 372, 34, "L/R Phase", 66, C.mod, false, false, !ref, [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f\xC2\xB0", v * 90.0);
    return std::string(b);
  });
  gfKnob(a, t, cv, FsFeedbackRef, 456, 372, 34, "Feedback", 66, roseCol, ref, true, !ref, [](double v) {
    char b[16];
    const int p = static_cast<int>(std::lround((2.0 * v - 1.0) * 100.0));
    if (p == 0) std::snprintf(b, sizeof b, "0%%");
    else std::snprintf(b, sizeof b, "%+d%%", p);
    return std::string(b);
  });
  gfKnob(a, t, cv, FsMixRef, 526, 372, 34, "Dry / Wet", 68, C.led, ref, false, !ref, fmtPct);
  {
    char sbBuf[40];
    if (type == 2) std::snprintf(sbBuf, sizeof sbBuf, "Ring Mod \xC2\xB7 DSB 50/50");
    else if (!ref) std::snprintf(sbBuf, sizeof sbBuf, "Warp L %.0f%% \xC2\xB7 R %.0f%%", shapeL * 100.0, shapeR * 100.0);
    else {
      const char* lDir = shapeL >= 0.5 ? "Up" : "Dn";
      const char* rDir = shapeR >= 0.5 ? "Up" : "Dn";
      const int lP = static_cast<int>(std::lround((shapeL >= 0.5 ? shapeL : 1.0 - shapeL) * 100.0));
      const int rP = static_cast<int>(std::lround((shapeR >= 0.5 ? shapeR : 1.0 - shapeR) * 100.0));
      std::snprintf(sbBuf, sizeof sbBuf, "L: %d%% %s \xC2\xB7 R: %d%% %s", lP, lDir, rP, rDir);
    }
    gfReadoutBar(cv, 286, 452, 272, 23, ref ? "Sideband Balance" : "Carrier Warp", sbBuf, static_cast<float>(shapeL), false, C.hot, C.text);

    char fbBuf[40];
    const int fbPct = static_cast<int>(std::lround(fbSigned * 100.0));
    if (ref) std::snprintf(fbBuf, sizeof fbBuf, "Soft %+d%%", fbPct);
    else std::snprintf(fbBuf, sizeof fbBuf, "%+d%%", fbPct);
    const float fbNorm = ref ? static_cast<float>(fbRef) : static_cast<float>(std::clamp((legFb / 0.95 + 1.0) * 0.5, 0.0, 1.0));
    gfReadoutBar(cv, 286, 481, 272, 23, "Feedback", fbBuf, fbNorm, true, roseCol, roseCol);
  }

  // Card 3: Legacy Engine 7-param standby column (x=578, w=210, h=278)
  if (!ref) {
    dusk::card(cv, 578, 252, 210, 278, true);
    dusk::cardStripe(cv, 578, 252, 210, C.mod);
  } else {
    gfSubCard(cv, 578, 252, 210, 278);
  }
  dusk::caption(cv, 588, 263, 190, "LEGACY ENGINE", ref ? "STANDBY" : "ACTIVE", ref ? C.textFaint : C.mod);
  ImGui::PushID("leg_eng");
  gfEngineSwitch(a, t, cv, FsModel, 588, 280, 190, 21, ref,
                 "Switch to Reference frequency shifter engine",
                 "Switch to Legacy frequency shifter engine (activates controls below)", 8.9f);
  ImGui::PopID();
  const bool legDim = ref;
  gfValueBar(a, t, cv, FsShift, 588, 310, 190, 23, "Shift (Fine)", (!legDim && range == 0) ? C.hot : C.mod, legDim || range != 0,
             [](double v) {
               char b[20];
               std::snprintf(b, sizeof b, "%+.1f Hz", v);
               return std::string(b);
             });
  gfValueBar(a, t, cv, FsShiftWide, 588, 339, 190, 23, "Shift (Wide)", (!legDim && range == 1) ? C.hot : C.mod, legDim || range != 1,
             [](double v) {
               char b[20];
               if (std::fabs(v) >= 1000.0) std::snprintf(b, sizeof b, "%+.2f kHz", v / 1000.0);
               else std::snprintf(b, sizeof b, "%+.1f Hz", v);
               return std::string(b);
             });
  gfValueBar(a, t, cv, FsShiftBeats, 588, 368, 190, 23, "Shift (Tempo)", (!legDim && range == 2) ? C.hot : C.mod, legDim || range != 2,
             [](double v) {
               char b[20];
               std::snprintf(b, sizeof b, "%+.2f bt", v);
               return std::string(b);
             });
  gfValueBar(a, t, cv, FsFeedback, 588, 397, 190, 23, "Feedback", roseCol, legDim, [](double v) {
    char b[16];
    const int p = static_cast<int>(std::lround(v * 100.0));
    if (p == 0) std::snprintf(b, sizeof b, "0%%");
    else std::snprintf(b, sizeof b, "%+d%%", p);
    return std::string(b);
  });
  gfValueBar(a, t, cv, FsStereo, 588, 426, 190, 23, "Stereo", C.mod, legDim, fmtPct);
  gfValueBar(a, t, cv, FsMix, 588, 455, 190, 23, "Mix", C.led, legDim, fmtPct);
  gfValueBar(a, t, cv, FsStartPhase, 588, 484, 190, 23, "Start Phase", violetCol, legDim, [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f\xC2\xB0", v);
    return std::string(b);
  });

  dusk::end(cv);
}

// ================================================================ Graphic EQ (K-401 Batch 9 Option A: Dusk Grid)
// 800 x 534 Spectrum-Synced 7-Band Graphic Deck preserving all 11 real parameters:
//   - Top bar: Wide / Classic layout switch, bipolar Mix status pill, live Q readout, L/R meters
//   - Upper hero visualiser: Full-width 20 Hz-20 kHz live pre/post FFT spectrum backdrop, exact RBJ
//     composite EQ response curve, unity 0 dB Out reference curve, individual per-band bell overlays,
//     and 7 glowing draggable band nodes synced to the fader rack
//   - Lower row: Precision 7-fader graphic rack (±18.0 dB colour-coded faders with LS/PK/HS badges &
//     signed dB readouts) beside Contour & Output bay (Wide/Classic, Bandwidth, bipolar Mix, Output,
//     and inline 7-band Bells / Inverted-Mix mini-scope).
void editorGeqFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 800.0f, kH = 534.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 40);
  const auto& C = cv.c;

  const ImU32 slipCol = theme::litRole(theme::role::kSlip);
  const ImU32 skyCol = theme::litRole(theme::role::kGraph);
  const ImU32 tealCol = theme::litRole(theme::role::kWarp);
  const ImU32 violetCol = theme::mix(theme::litRole(theme::role::kStamp), theme::litRole(theme::role::kSlice), 0.36f);
  const ImU32 roseCol = theme::mix(theme::litRole(theme::role::kMute), C.danger, 0.32f);
  const ImU32 bandCols[kGeqBands] = {C.hot, slipCol, C.mod, skyCol, tealCol, violetCol, roseCol};
  static const char* kBandTypes[kGeqBands] = {"LS", "PK", "PK", "PK", "PK", "PK", "HS"};
  static const char* kFreqLblWide[kGeqBands] = {"63 Hz", "160 Hz", "400 Hz", "1 kHz", "2.5 kHz", "6.3 kHz", "16 kHz"};
  static const char* kFreqLblClassic[kGeqBands] = {"63 Hz", "250 Hz", "500 Hz", "1.5 kHz", "3 kHz", "5 kHz", "8 kHz"};
  static const char* kLayoutLbl[2] = {"Wide", "Classic"};

  const bool classic = ival(st, GeqLayout) == 1;
  const double* freqs = classic ? kGeqFreqsClassic : kGeqFreqs;
  const char* const* freqLbls = classic ? kFreqLblClassic : kFreqLblWide;
  const double sr = std::max(8000.0, a.engine.sampleRate());
  const double oct = std::clamp(static_cast<double>(val(st, GeqBandwidth, 1.27f)), 0.3, 3.0);
  const double qPeak = std::sqrt(std::pow(2.0, oct)) / (std::pow(2.0, oct) - 1.0);
  const double mix = val(st, GeqMix, 1.0f);
  const double outDb = val(st, GeqOutput, 0.0f);

  // Exact RBJ biquad bank matching Effects2.cpp GeqFx::process
  dsp::Biquad bank[kGeqBands];
  for (int b = 0; b < kGeqBands; ++b) {
    const dsp::Biquad::Type bt = b == 0 ? dsp::Biquad::LowShelf : b == kGeqBands - 1 ? dsp::Biquad::HighShelf : dsp::Biquad::Peak;
    bank[b].set(bt, sr, freqs[b], (b == 0 || b == kGeqBands - 1) ? 0.707 : qPeak, val(st, b));
  }
  auto evalCompositeDb = [&](double hz, double mixV, double outV) {
    double m = 1.0;
    for (const auto& bq : bank) m *= bq.magnitude(hz, sr);
    return dsp::gainToDb(std::max(1e-5, std::fabs(1.0 + (m - 1.0) * mixV))) + outV;
  };
  auto evalBandDb = [&](double hz, int b) { return dsp::gainToDb(std::max(1e-5, bank[b].magnitude(hz, sr))); };

  // ---- Top Bar (y=8, h=32)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) dusk::card(cv, 12, 8, 776, 32);
  if (b2ed::items(t)) {
  ImGui::PushID("top_lay");
  dusk::tintSeg(a, t, cv, GeqLayout, 336, 13, 146, 22, kLayoutLbl, 2, C.hot, 9.2f);
  ImGui::PopID();
  {
    char mixPill[24];
    const int mp = static_cast<int>(std::lround(mix * 100.0));
    if (mp == 0) std::snprintf(mixPill, sizeof mixPill, "MIX 0%%");
    else std::snprintf(mixPill, sizeof mixPill, "MIX %+d%%", mp);
    const ImU32 mc = mp > 0 ? C.led : (mp < 0 ? roseCol : C.textDim);
    gfPillBadge(cv, 490, 14, 96, 20, mixPill, mc, 9.0f);
  }
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 40);
  {
    char qBuf[36];
    std::snprintf(qBuf, sizeof qBuf, "7-BAND EQ \xC2\xB7 Q %.2f", qPeak);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.2f));
    const ImVec2 qs = ui::TextSizeExact(qBuf);
    const float qy = theme::textTop(ImGui::GetFont(), cv.font(9.2f), cv.p(0, 8).y, cv.d(32.0f));
    cv.dl->AddText(ImVec2(cv.p(752, 0).x - qs.x, qy), C.text, qBuf);
    ImGui::PopFont();
  }
  const float outPeak = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(cv, 762, 14, 15, 20, outPeak, false, 48.0f);  // output level (the tap is mono)
  }
  if (b2ed::inStrip()) return;

  // ---- Upper Hero Live FFT + Composite Graphic EQ Curve (y=48, h=210)
  dusk::card(cv, 12, 48, 776, 210);
  {
    char rCap[56];
    std::snprintf(rCap, sizeof rCap, "%s \xC2\xB7 %.2f OCT \xC2\xB7 OUT %+.1f dB", classic ? "CLASSIC" : "WIDE", oct, outDb);
    dusk::caption(cv, 22, 57, 756, "SPECTRUM & EQ CURVE", rCap, C.hot);
  }
  {
    const auto sw = dusk::well(cv, 22, 74, 756, 174);
    const ImVec2 sp0 = sw.first, sp1 = sw.second;
    const float ww = sp1.x - sp0.x, hh = sp1.y - sp0.y;
    const float padL = cv.d(32.0f), padR = cv.d(12.0f), padT = cv.d(20.0f), padB = cv.d(18.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    constexpr double kFMin = 20.0, kFMax = 20000.0;
    const double logMin = std::log10(kFMin), logSpan = std::log10(kFMax) - logMin;
    auto fToX = [&](double f) { return sp0.x + padL + static_cast<float>((std::log10(std::clamp(f, kFMin, kFMax)) - logMin) / logSpan) * pw; };
    constexpr double kDbSpan = 18.0;
    auto dbToY = [&](double db) {
      const float norm = static_cast<float>((std::clamp(db, -kDbSpan, kDbSpan) + kDbSpan) / (2.0 * kDbSpan));
      return sp0.y + padT + (1.0f - norm) * ph;
    };
    const float y0 = dbToY(0.0);

    cv.dl->PushClipRect(ImVec2(sp0.x + 1.0f, sp0.y + 1.0f), ImVec2(sp1.x - 1.0f, sp1.y - 1.0f), true);

    // Frequency grid lines synced to active band layout (Wide or Classic)
    ImGui::PushFont(app().fontMono, cv.font(7.8f));
    {
      const double gridFreqsWide[8] = {30, 63, 160, 400, 1000, 2500, 6300, 16000};
      const double gridFreqsClassic[9] = {30, 63, 250, 500, 1500, 3000, 5000, 8000, 16000};
      const double* gf = classic ? gridFreqsClassic : gridFreqsWide;
      const int gCount = classic ? 9 : 8;
      for (int i = 0; i < gCount; ++i) {
        const double f = gf[i];
        bool isBand = false;
        for (int b = 0; b < kGeqBands; ++b)
          if (std::fabs(freqs[b] - f) < 1.0) isBand = true;
        const float gx = fToX(f);
        dusk::dashedLine(cv.dl, ImVec2(gx, sp0.y + padT), ImVec2(gx, sp0.y + padT + ph),
                         isBand ? theme::withAlpha(C.hot, C.dark ? 0.16f : 0.22f) : C.gridSub, cv.d(2.0f), cv.d(3.0f));
        char lb[16];
        if (f >= 1000.0) {
          if (std::fabs(std::fmod(f, 1000.0)) < 1.0) std::snprintf(lb, sizeof lb, "%.0fk", f / 1000.0);
          else std::snprintf(lb, sizeof lb, "%.1fk", f / 1000.0);
        } else {
          std::snprintf(lb, sizeof lb, "%.0f", f);
        }
        const ImVec2 ls = ui::TextSizeExact(lb);
        cv.dl->AddText(ImVec2(gx - ls.x * 0.5f, sp1.y - cv.d(13.5f)), isBand ? C.textDim : C.textFaint, lb);
      }
    }
    for (int db : {12, 6, 0, -6, -12}) {
      const float gy = dbToY(static_cast<double>(db));
      dusk::dashedLine(cv.dl, ImVec2(sp0.x + padL, gy), ImVec2(sp0.x + padL + pw, gy), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f),
                       cv.d(3.0f));
      char lb[16];
      if (db > 0) std::snprintf(lb, sizeof lb, "+%d", db);
      else std::snprintf(lb, sizeof lb, "%d", db);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(sp0.x + padL - cv.d(5.0f) - ls.x, gy - ls.y * 0.5f), db == 0 ? C.text : C.textFaint, lb);
    }
    ImGui::PopFont();

    // Live pre-EQ + post-EQ FFT spectrum backdrop (only draws when audio is present)
    {
      constexpr int kSpecN = 80;
      float preDb[kSpecN], postDb[kSpecN];
      pui::spectrum(t.inputTap(a), t.key() ^ 0x47455101ull, kSpecN, preDb, sr);
      pui::spectrum(t.tap(a), t.key() ^ 0x47455102ull, kSpecN, postDb, sr);
      const float bw = pw / static_cast<float>(kSpecN);
      const float botY = sp0.y + padT + ph;
      for (int i = 0; i < kSpecN; ++i) {
        const float x0s = sp0.x + padL + static_cast<float>(i) * bw + cv.d(0.8f);
        const float x1s = x0s + std::max(cv.d(1.6f), bw - cv.d(1.6f));
        if (preDb[i] > -90.0f) {
          const float hPre = std::clamp((preDb[i] + 84.0f) / 84.0f, 0.0f, 1.0f) * ph;
          if (hPre > 1.0f)
            cv.dl->AddRectFilled(ImVec2(x0s, botY - hPre), ImVec2(x1s, botY), theme::withAlpha(C.text, C.dark ? 0.07f : 0.09f), cv.d(0.7f));
        }
        if (postDb[i] > -90.0f) {
          const float hPost = std::clamp((postDb[i] + 84.0f) / 84.0f, 0.0f, 1.0f) * ph;
          if (hPost > 1.0f)
            cv.dl->AddRectFilled(ImVec2(x0s, botY - hPost), ImVec2(x1s, botY), theme::withAlpha(C.mod, C.dark ? 0.12f : 0.14f), cv.d(0.7f));
        }
      }
    }

    // Individual translucent per-band bell / shelf overlays
    {
      constexpr int kBellN = 96;
      ImVec2 bPts[kBellN];
      for (int b = 0; b < kGeqBands; ++b) {
        if (std::fabs(val(st, b)) < 0.05f || std::fabs(mix) < 0.01) continue;
        for (int i = 0; i < kBellN; ++i) {
          const double f = kFMin * std::pow(kFMax / kFMin, static_cast<double>(i) / (kBellN - 1));
          bPts[i] = ImVec2(fToX(f), dbToY(evalBandDb(f, b) * mix));
        }
        gfFillToZero(cv.dl, bPts, kBellN, y0, bandCols[b], C.dark ? 0.08f : 0.10f, 0.0f);
        cv.dl->AddPolyline(bPts, kBellN, theme::withAlpha(bandCols[b], C.dark ? 0.36f : 0.44f), 0, cv.d(0.95f));
      }
    }

    // Composite EQ curve (Mix + Output) + Unity 0 dB Output Reference curve (dashed cyan)
    {
      constexpr int kCurveN = 180;
      ImVec2 ptsMain[kCurveN], ptsUnity[kCurveN];
      for (int i = 0; i < kCurveN; ++i) {
        const double f = kFMin * std::pow(kFMax / kFMin, static_cast<double>(i) / (kCurveN - 1));
        const float px = fToX(f);
        ptsMain[i] = ImVec2(px, dbToY(evalCompositeDb(f, mix, outDb)));
        ptsUnity[i] = ImVec2(px, dbToY(evalCompositeDb(f, mix, 0.0)));
      }
      if (std::fabs(outDb) > 0.05) {
        for (int i = 0; i + 1 < kCurveN; i += 2)
          cv.dl->AddLine(ptsUnity[i], ptsUnity[i + 1], theme::withAlpha(C.mod, 0.72f), cv.d(1.15f));
      }
      gfFillToZero(cv.dl, ptsMain, kCurveN, y0, C.hot, C.dark ? 0.22f : 0.18f, 0.0f);
      dusk::glowPoly(cv.dl, ptsMain, kCurveN, C.hot, cv.d(2.0f), C.dark);
    }

    // Glowing draggable band nodes synced to all 7 bands
    ImGui::PushID("gnode");
    for (int b = 0; b < kGeqBands; ++b) {
      const float nx = fToX(freqs[b]);
      const float ny = dbToY(evalCompositeDb(freqs[b], mix, outDb));
      const ImU32 bc = bandCols[b];
      const ParamId pid = t.pid(b);
      auto desc = describeParam(a.doc.song(), pid);
      auto cur = getParam(a.doc.song(), pid);
      bool hov = false, act = false;
      if (desc && cur) {
        double bv = *cur;
        ImGui::PushID(b);
        const float hr = cv.d(9.0f);
        ImGui::SetCursorScreenPos(ImVec2(nx - hr, ny - hr));
        ImGui::InvisibleButton("##gn", ImVec2(hr * 2.0f, hr * 2.0f));
        hov = ImGui::IsItemHovered();
        act = ImGui::IsItemActive();
        pui::dragParamItem(a, pid, *desc, bv, ph, false);
        ImGui::PopID();
      }
      cv.dl->AddLine(ImVec2(nx, y0), ImVec2(nx, ny), theme::withAlpha(bc, hov || act ? 0.78f : 0.45f), cv.d(1.0f));
      dusk::glowDot(cv.dl, ImVec2(nx, ny), cv.d(hov || act ? 4.8f : 3.6f), bc, C.dark);
      cv.dl->AddCircleFilled(ImVec2(nx, ny), cv.d(1.8f), C.wellBg, 12);
      if (hov || act) cv.dl->AddCircle(ImVec2(nx, ny), cv.d(6.8f), theme::withAlpha(bc, 0.80f), 16, cv.d(1.2f));
    }
    ImGui::PopID();

    // Top-left micro-legend & top-right live Q/Mix telemetry
    ImGui::PushFont(app().fontMonoBold, cv.font(7.6f));
    cv.dl->AddText(ImVec2(sp0.x + padL + cv.d(3.0f), sp0.y + cv.d(5.5f)), C.textFaint,
                   "COMPOSITE EQ (AMBER) \xC2\xB7 PER-BAND BELLS \xC2\xB7 0 dB OUT REF (CYAN) \xC2\xB7 LIVE FFT");
    char qmBuf[36];
    const int mp = static_cast<int>(std::lround(mix * 100.0));
    std::snprintf(qmBuf, sizeof qmBuf, "Q %.2f \xC2\xB7 MIX %+d%%", qPeak, mp);
    const ImVec2 qmSz = ui::TextSizeExact(qmBuf);
    cv.dl->AddText(ImVec2(sp1.x - padR - qmSz.x, sp0.y + cv.d(5.5f)), C.hot, qmBuf);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // ---- Lower Left: 7-Band Graphic Faders (x=12, y=268, w=542, h=256)
  dusk::card(cv, 12, 268, 542, 256);
  dusk::cardStripe(cv, 12, 268, 542, C.hot);
  dusk::caption(cv, 22, 279, 522, "7-BAND GRAPHIC FADERS (\xC2\xB1""18.0 dB)", "LS \xC2\xB7 5\xC3\x97 PEAK \xC2\xB7 HS", C.textDim);
  // Left calibrated dB ruler aligned to fader travel (y=322..466, h=144)
  {
    const float rTop = 322.0f, rH = 144.0f;
    ImGui::PushFont(app().fontMono, cv.font(7.8f));
    for (int db : {18, 9, 0, -9, -18}) {
      const float norm = static_cast<float>(db + 18) / 36.0f;
      const float py = cv.p(0, rTop + (1.0f - norm) * rH).y;
      cv.dl->AddLine(ImVec2(cv.p(41, 0).x, py), ImVec2(cv.p(47, 0).x, py), db == 0 ? C.text : C.textFaint, db == 0 ? 1.2f : 0.9f);
      char tb[16];
      if (db > 0) std::snprintf(tb, sizeof tb, "+%d", db);
      else std::snprintf(tb, sizeof tb, "%d", db);
      const ImVec2 ts = ui::TextSizeExact(tb);
      cv.dl->AddText(ImVec2(cv.p(38, 0).x - ts.x, py - ts.y * 0.5f), db == 0 ? C.text : C.textFaint, tb);
    }
    ImGui::PopFont();
  }
  for (int b = 0; b < kGeqBands; ++b) {
    const float cx = 80.0f + static_cast<float>(b) * 72.0f;
    gfPillBadge(cv, cx - 14.0f, 298.0f, 28.0f, 16.0f, kBandTypes[b], bandCols[b], 8.2f);
    gfFader(a, t, cv, b, cx, 322.0f, 144.0f, 66.0f, freqLbls[b], bandCols[b], C.mod);
  }

  // ---- Lower Right: Contour & Output Bay (x=564, y=268, w=224, h=256)
  dusk::card(cv, 564, 268, 224, 256, true);
  dusk::cardStripe(cv, 564, 268, 224, C.mod);
  dusk::caption(cv, 574, 279, 204, "CONTOUR & OUTPUT", classic ? "CLASSIC" : "WIDE", C.mod);
  ImGui::PushID("card_lay");
  dusk::tintSeg(a, t, cv, GeqLayout, 574, 297, 204, 22, kLayoutLbl, 2, C.mod, 9.2f);
  ImGui::PopID();
  {
    const char* fList = classic ? "63 \xC2\xB7 250 \xC2\xB7 500 \xC2\xB7 1.5k \xC2\xB7 3k \xC2\xB7 5k \xC2\xB7 8k"
                                : "63 \xC2\xB7 160 \xC2\xB7 400 \xC2\xB7 1k \xC2\xB7 2.5k \xC2\xB7 6.3k \xC2\xB7 16k";
    ImGui::PushFont(app().fontMono, cv.font(7.8f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(7.8f), cv.p(574, 322), cv.p(778, 335), C.textDim, fList);
    ImGui::PopFont();
  }
  gfKnob(a, t, cv, GeqBandwidth, 622, 340, 38, "Bandwidth", 92, C.mod, true, false, false, [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.2f oct", v);
    return std::string(b);
  });
  gfKnob(a, t, cv, GeqMix, 728, 340, 38, "Mix", 92, mix < 0.0 ? roseCol : C.led, true, true, false, [](double v) {
    char b[16];
    const int p = static_cast<int>(std::lround(v * 100.0));
    if (p == 0) std::snprintf(b, sizeof b, "0%%");
    else std::snprintf(b, sizeof b, "%+d%%", p);
    return std::string(b);
  });
  dusk::rule(cv, 574, 415, 204);
  gfKnob(a, t, cv, GeqOutput, 620, 426, 40, "Output", 92, C.hot, true, true, false, [](double v) {
    char b[16];
    if (std::fabs(v) < 0.05) std::snprintf(b, sizeof b, "0.0 dB");
    else std::snprintf(b, sizeof b, "%+.1f dB", v);
    return std::string(b);
  });

  // Mini Per-Band Bells / Inverted-Mix Preview Well (x=672, y=423, w=106, h=91)
  {
    const auto mw = dusk::well(cv, 672, 423, 106, 91);
    const ImVec2 mp0 = mw.first, mp1 = mw.second;
    const float ww = mp1.x - mp0.x, hh = mp1.y - mp0.y;
    const float padL = cv.d(22.0f), padR = cv.d(6.0f), padT = cv.d(15.0f), padB = cv.d(14.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    constexpr double kFMin = 20.0, kFMax = 20000.0;
    const double logMin = std::log10(kFMin), logSpan = std::log10(kFMax) - logMin;
    auto fToX = [&](double f) { return mp0.x + padL + static_cast<float>((std::log10(std::clamp(f, kFMin, kFMax)) - logMin) / logSpan) * pw; };
    auto dbToY = [&](double db) {
      const float norm = static_cast<float>((std::clamp(db, -12.0, 12.0) + 12.0) / 24.0);
      return mp0.y + padT + (1.0f - norm) * ph;
    };
    const float y0 = dbToY(0.0);

    cv.dl->PushClipRect(ImVec2(mp0.x + 1.0f, mp0.y + 1.0f), ImVec2(mp1.x - 1.0f, mp1.y - 1.0f), true);
    dusk::dashedLine(cv.dl, ImVec2(mp0.x + padL, y0), ImVec2(mp0.x + padL + pw, y0), C.gridLine, cv.d(2.0f), cv.d(2.0f));
    ImGui::PushFont(app().fontMono, cv.font(6.8f));
    for (double f : {100.0, 1000.0, 10000.0}) {
      const float gx = fToX(f);
      cv.dl->AddLine(ImVec2(gx, mp0.y + padT), ImVec2(gx, mp0.y + padT + ph), C.gridSub, 1.0f);
      const char* fl = f >= 10000.0 ? "10k" : f >= 1000.0 ? "1k" : "100";
      const ImVec2 ls = ui::TextSizeExact(fl);
      cv.dl->AddText(ImVec2(gx - ls.x * 0.5f, mp1.y - cv.d(11.5f)), C.textFaint, fl);
    }
    for (int db : {6, 0, -6}) {
      const float gy = dbToY(static_cast<double>(db));
      char lb[16];
      if (db > 0) std::snprintf(lb, sizeof lb, "+%d", db);
      else std::snprintf(lb, sizeof lb, "%d", db);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(mp0.x + padL - cv.d(3.5f) - ls.x, gy - ls.y * 0.5f), C.textFaint, lb);
    }
    ImGui::PopFont();

    constexpr int kMiniN = 64;
    ImVec2 pts[kMiniN];
    for (int b = 0; b < kGeqBands; ++b) {
      for (int i = 0; i < kMiniN; ++i) {
        const double f = kFMin * std::pow(kFMax / kFMin, static_cast<double>(i) / (kMiniN - 1));
        pts[i] = ImVec2(fToX(f), dbToY(evalBandDb(f, b)));
      }
      cv.dl->AddPolyline(pts, kMiniN, theme::withAlpha(bandCols[b], 0.85f), 0, cv.d(1.15f));
    }
    // Dashed Coral Rose inverted-Mix preview (-mix)
    for (int i = 0; i < kMiniN; ++i) {
      const double f = kFMin * std::pow(kFMax / kFMin, static_cast<double>(i) / (kMiniN - 1));
      pts[i] = ImVec2(fToX(f), dbToY(evalCompositeDb(f, -mix, 0.0)));
    }
    for (int i = 0; i + 1 < kMiniN; i += 2)
      cv.dl->AddLine(pts[i], pts[i + 1], theme::withAlpha(roseCol, 0.78f), cv.d(1.0f));

    ImGui::PushFont(app().fontMonoBold, cv.font(7.0f));
    cv.dl->AddText(ImVec2(mp0.x + padL + cv.d(2.0f), mp0.y + cv.d(4.0f)), C.textDim, "BELLS / INV");
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  dusk::end(cv);
}

// ================================================================ Shared Batch 9 Dusk Grid Helpers
// Theme-compliant vector helpers for Analyzer (gl.analyzer) and Tuner (gl.tuner).
// Zero hardcoded colour literals: every colour derives from theme::pal() / theme::litRole().
void b9Badge(const dusk::Canvas& cv, float x, float y, float w, float h, const char* text, ImU32 col, bool withDot = false) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, theme::withAlpha(col, cv.c.dark ? 0.14f : 0.14f), r);
  cv.dl->AddRect(p0, p1, theme::withAlpha(col, cv.c.dark ? 0.54f : 0.72f), r, 0, 1.0f);
  const float fsz = cv.font(8.8f);
  ImGui::PushFont(app().fontMonoBold, fsz);
  const ImVec2 ts = ui::TextSizeExact(text);
  const float dotW = withDot ? cv.d(8.0f) : 0.0f;
  const float sx = p0.x + std::max(cv.d(4.0f), (p1.x - p0.x - (dotW + ts.x)) * 0.5f);
  const float cy = (p0.y + p1.y) * 0.5f;
  if (withDot) cv.dl->AddCircleFilled(ImVec2(sx + cv.d(2.5f), cy), cv.d(2.5f), col, 12);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(2.0f), p0.y), ImVec2(p1.x - cv.d(2.0f), p1.y), true);
  cv.dl->AddText(ImVec2(sx + dotW, theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y)), col, text);
  cv.dl->PopClipRect();
  ImGui::PopFont();
}

void b9ReadoutBar(const dusk::Canvas& cv, float x, float y, float w, float h, const char* label, const char* value,
                  float fillFrac, bool bipolar, ImU32 accentCol) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, r, 0, 1.0f);
  const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f), bw = std::max(1.0f, bx1 - bx0);
  const float by0 = p1.y - cv.d(3.0f), by1 = p1.y - cv.d(1.0f);
  if (bipolar) {
    const float z = bx0 + bw * 0.5f;
    const float vx = bx0 + bw * std::clamp(fillFrac, 0.0f, 1.0f);
    cv.dl->AddRectFilled(ImVec2(std::min(z, vx), by0), ImVec2(std::max(z, vx) + 1.0f, by1), theme::withAlpha(accentCol, 0.85f), 1.0f);
  } else if (fillFrac > 0.005f) {
    cv.dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + bw * std::clamp(fillFrac, 0.0f, 1.0f), by1), theme::withAlpha(accentCol, 0.85f), 1.0f);
  }
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(3.0f), p0.y), ImVec2(p1.x - cv.d(3.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(9.2f));
  const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.2f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), ly), cv.c.textDim, label);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(9.1f));
  const ImVec2 vs = ui::TextSizeExact(value);
  const float vy = theme::textTop(ImGui::GetFont(), cv.font(9.1f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - vs.x, vy), accentCol, value);
  ImGui::PopFont();
  cv.dl->PopClipRect();
}

void b9DrawArc(ImDrawList* dl, ImVec2 c, float r, float a0, float a1, ImU32 col, float thick, int segs = 24) {
  if (std::fabs(a1 - a0) < 1e-4f || r <= 0.5f) return;
  dl->PathArcTo(c, r, std::min(a0, a1), std::max(a0, a1), segs);
  dl->PathStroke(col, 0, thick);
}

void b9Fft(std::vector<std::complex<float>>& a) {
  const size_t n = a.size();
  for (size_t i = 1, j = 0; i < n; ++i) {
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(a[i], a[j]);
  }
  for (size_t len = 2; len <= n; len <<= 1) {
    const float ang = -2.0f * static_cast<float>(dsp::kPi) / static_cast<float>(len);
    const std::complex<float> wl(std::cos(ang), std::sin(ang));
    for (size_t i = 0; i < n; i += len) {
      std::complex<float> w(1.0f, 0.0f);
      for (size_t j = 0; j < len / 2; ++j) {
        const auto u = a[i + j], v = a[i + j + len / 2] * w;
        a[i + j] = u + v;
        a[i + j + len / 2] = u - v;
        w *= wl;
      }
    }
  }
}

void b9SpectrumFromSamples(const float* samples, size_t n, int points, float* outDb, double sr) {
  static std::vector<std::complex<float>> c;
  if (c.size() != n) c.resize(n);
  const float invNm1 = n > 1 ? 1.0f / static_cast<float>(n - 1) : 1.0f;
  for (size_t i = 0; i < n; ++i) {
    const float w = 0.5f - 0.5f * std::cos(2.0f * static_cast<float>(dsp::kPi) * static_cast<float>(i) * invNm1);
    c[i] = std::complex<float>(samples[i] * w, 0.0f);
  }
  b9Fft(c);
  const double safeSr = sr > 100.0 ? sr : 48000.0;
  for (int k = 0; k < points; ++k) {
    const double f0 = 20.0 * std::pow(1000.0, static_cast<double>(k) / static_cast<double>(points));
    const double f1 = 20.0 * std::pow(1000.0, static_cast<double>(k + 1) / static_cast<double>(points));
    const size_t b0 = static_cast<size_t>(f0 / safeSr * static_cast<double>(n));
    const size_t b1 = std::max(b0 + 1, static_cast<size_t>(f1 / safeSr * static_cast<double>(n)));
    float mag = 0.0f;
    for (size_t b = b0; b < b1 && b < n / 2; ++b) mag = std::max(mag, std::abs(c[b]));
    outDb[k] = 20.0f * std::log10(std::max(mag * 4.0f / static_cast<float>(n), 1e-7f));
  }
}

// ================================================================ Tuner (K-401 Batch 9 Option A: Dusk Grid)
// 800 x 536 Chromatic Needle Dial, Strobe Halo & Stability Lab preserving all 5 real parameters
// (Reference A4, Reactivity, Bass Mode, Display Needle/Strip/Ring, and restored Average Reading).
struct TunerState {
  static constexpr int kTraceLen = 160;  // 4.0 s @ 25 ms per sample
  static constexpr int kAcPts = 96;
  double shown = 0.0;
  double rawHz = 0.0;
  double cents = 0.0;
  double rawCents = 0.0;
  double lagMs = 0.0;
  double strobePhase = 0.0;
  double traceAccum = 0.0;
  size_t lastWritten = static_cast<size_t>(-1);
  bool lastBass = false;
  int traceHead = 0;
  float traceAvg[kTraceLen] = {};
  float traceRaw[kTraceLen] = {};
  bool traceValid[kTraceLen] = {};
  float acCurve[kAcPts] = {};
  float acMaxMs = 5.0f;
  bool acValid = false;
};

void editorTunerFl(App& a, const PluginTarget& t, float width) {
  static std::map<uint64_t, TunerState> uiMap;
  const PluginState st = *t.state(a.doc.song());
  TunerState stripUi;  // B2: the header row's strip pass works on a copy (the editor's pass updates the state)
  TunerState& ui = b2ed::inStrip() ? (stripUi = uiMap[t.key()]) : uiMap[t.key()];
  const double sr = a.engine.sampleRate() > 100.0 ? a.engine.sampleRate() : 48000.0;
  // Smoothing steps by the frame delta (the time since the last drawn frame).
  const double dt = std::clamp(static_cast<double>(ImGui::GetIO().DeltaTime), 1.0 / 240.0, 0.1);

  const double ref = std::clamp(static_cast<double>(val(st, TnReference, 440.0f)), 410.0, 470.0);
  const double react = std::clamp(static_cast<double>(val(st, TnReactivity, 0.5f)), 0.0, 1.0);
  const bool bass = bval(st, TnBassMode, false);
  const int disp = std::clamp(ival(st, TnDisplay, 0), 0, 2);
  const bool avgOn = bval(st, TnAverage, true);
  const size_t win = bass ? 8192 : 4096;
  const double kSmooth = 0.05 + 0.6 * react;

  // Live autocorrelation pitch detector (UI thread only; skips recompute when tap write counter hasn't advanced).
  static std::vector<float> buf(8192);
  static std::vector<double> acWork(4096);
  const ScopeTap* tap = t.tap(a);
  const size_t tapWritten = tap ? tap->written() : 0;
  if (tap && !b2ed::inStrip() && (tapWritten != ui.lastWritten || bass != ui.lastBass)) {
    ui.lastWritten = tapWritten;
    ui.lastBass = bass;
    double detHz = 0.0;
    ui.acValid = false;
    if (tap->read(buf.data(), win)) {
      double mean = 0.0;
      for (size_t i = 0; i < win; ++i) mean += static_cast<double>(buf[i]);
      mean /= static_cast<double>(win);
      double energy = 0.0;
      for (size_t i = 0; i < win; ++i) {
        const double d = static_cast<double>(buf[i]) - mean;
        buf[i] = static_cast<float>(d);
        energy += d * d;
      }
      if (energy > 1e-3) {
        const int minLag = std::max(2, static_cast<int>(sr / 2100.0));
        const int maxLag = std::min(static_cast<int>(win / 2) - 1, static_cast<int>(sr / (bass ? 20.0 : 50.0)));
        if (maxLag > minLag + 2) {
          if (static_cast<int>(acWork.size()) <= maxLag + 2) acWork.resize(static_cast<size_t>(maxLag + 4), 0.0);
          const int stride = bass ? 4 : 2;
          // McLeod Normalized Square Difference Function (NSDF): exact +1.0 at true period T regardless of cycle truncation.
          auto nsdf = [&](int lag) {
            double num = 0.0, e1 = 0.0, e2 = 0.0;
            for (size_t i = 0; i + static_cast<size_t>(lag) < win; i += static_cast<size_t>(stride)) {
              const double s0 = static_cast<double>(buf[i]);
              const double s1 = static_cast<double>(buf[i + static_cast<size_t>(lag)]);
              num += s0 * s1;
              e1 += s0 * s0;
              e2 += s1 * s1;
            }
            const double den = e1 + e2;
            return den > 1e-12 ? (2.0 * num) / den : 0.0;
          };
          // Leave the zero-lag main lobe (first negative crossing) before searching for the period peak.
          int firstNeg = 1;
          while (firstNeg < maxLag && nsdf(firstNeg) > 0.0) ++firstNeg;
          const int searchStart = std::max(minLag, firstNeg);
          double globalBest = -1e30;
          for (int lag = searchStart; lag <= maxLag; ++lag) {
            const double v = nsdf(lag);
            acWork[static_cast<size_t>(lag)] = v;
            if (v > globalBest) globalBest = v;
          }
          // McLeod key-maximum: pick the first strong local maximum (>= 85% of global peak) to avoid octave jumps.
          int bestLag = 0;
          if (globalBest > 0.30) {
            const double thresh = globalBest * 0.85;
            for (int lag = searchStart + 1; lag < maxLag; ++lag) {
              const double v = acWork[static_cast<size_t>(lag)];
              if (v >= thresh && v >= acWork[static_cast<size_t>(lag - 1)] && v >= acWork[static_cast<size_t>(lag + 1)]) {
                bestLag = lag;
                break;
              }
            }
          }
          if (bestLag > searchStart && bestLag < maxLag) {
            const double ym = acWork[static_cast<size_t>(bestLag - 1)];
            const double y0 = acWork[static_cast<size_t>(bestLag)];
            const double yp = acWork[static_cast<size_t>(bestLag + 1)];
            const double den = ym - 2.0 * y0 + yp;
            const double delta = std::fabs(den) > 1e-12 ? std::clamp(0.5 * (ym - yp) / den, -0.5, 0.5) : 0.0;
            const double exactLag = static_cast<double>(bestLag) + delta;
            if (exactLag > 1.0 && sr / exactLag <= 2050.0) {
              detHz = sr / exactLag;
              ui.lagMs = exactLag * 1000.0 / sr;
              // Sample NSDF curve across 0 .. 2.2 * exactLag for the autocorrelation detector monitor.
              const double maxShowLag = std::min(static_cast<double>(maxLag), std::max(exactLag * 2.2, sr * 0.004));
              ui.acMaxMs = static_cast<float>(maxShowLag * 1000.0 / sr);
              for (int p = 0; p < TunerState::kAcPts; ++p) {
                const int lg = static_cast<int>(std::lround(maxShowLag * static_cast<double>(p) / static_cast<double>(TunerState::kAcPts - 1)));
                const double cvVal = (lg >= searchStart && lg <= maxLag) ? acWork[static_cast<size_t>(lg)] : nsdf(lg);
                ui.acCurve[p] = static_cast<float>(std::clamp(cvVal, -1.0, 1.0));
              }
              ui.acValid = true;
            }
          }
        }
      }
    }
    ui.rawHz = detHz;
    if (detHz > 0.0) {
      const double alpha = avgOn ? (kSmooth * 0.45) : std::min(1.0, kSmooth * 1.35 + 0.25);
      ui.shown = ui.shown > 20.0 ? (ui.shown * (1.0 - alpha) + detHz * alpha) : detHz;
    } else {
      ui.shown *= 0.94;
      if (ui.shown < 18.0) ui.shown = 0.0;
    }
  } else if (!tap) {
    ui.rawHz = 0.0;
    ui.shown = 0.0;
    ui.acValid = false;
  }

  const bool hasPitch = ui.shown > 20.0;
  int midiNote = 69;
  double targetNoteHz = ref;
  double hzErr = 0.0;
  if (hasPitch) {
    const double noteF = 69.0 + 12.0 * std::log2(ui.shown / ref);
    midiNote = static_cast<int>(std::lround(noteF));
    targetNoteHz = ref * std::pow(2.0, static_cast<double>(midiNote - 69) / 12.0);
    const double instCents = (noteF - static_cast<double>(midiNote)) * 100.0;
    if (ui.rawHz > 20.0) {
      const double rawNoteF = 69.0 + 12.0 * std::log2(ui.rawHz / ref);
      ui.rawCents = std::clamp((rawNoteF - static_cast<double>(midiNote)) * 100.0, -50.0, 50.0);
    } else {
      ui.rawCents = std::clamp(instCents, -50.0, 50.0);
    }
    if (avgOn) {
      const double ck = std::clamp(kSmooth * 0.55, 0.04, 0.55);
      ui.cents = std::clamp(ui.cents * (1.0 - ck) + instCents * ck, -50.0, 50.0);
    } else {
      ui.cents = std::clamp(ui.rawCents, -50.0, 50.0);
    }
    hzErr = ui.shown - targetNoteHz;
  } else {
    ui.cents *= 0.85;
    ui.rawCents *= 0.85;
  }

  const bool inTune = hasPitch && std::fabs(ui.cents) < 5.0;
  const bool isFlat = hasPitch && ui.cents <= -5.0;
  if (hasPitch && !inTune) ui.strobePhase = std::fmod(ui.strobePhase + ui.cents * dt * 0.22 + 1000.0, 1000.0);

  // Push scrolling 4.0 s stability trace @ 40 Hz (25 ms buckets).
  ui.traceAccum += dt;
  int pushes = 0;
  while (ui.traceAccum >= 0.025 && pushes < 8) {
    ui.traceAccum -= 0.025;
    ++pushes;
    ui.traceAvg[ui.traceHead] = static_cast<float>(ui.cents);
    ui.traceRaw[ui.traceHead] = static_cast<float>(ui.rawCents);
    ui.traceValid[ui.traceHead] = hasPitch;
    ui.traceHead = (ui.traceHead + 1) % TunerState::kTraceLen;
  }

  constexpr float kW = 800.0f, kH = 536.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 40);
  const auto& C = cv.c;
  const ImU32 lockCol = !hasPitch ? C.textDim : inTune ? C.led : isFlat ? C.mod : C.hot;
  const ImU32 trackDim = theme::mix(C.wellBg, C.cardBorder, C.dark ? 0.52f : 0.45f);
  const ImU32 medalBg = theme::mix(C.fieldBg, C.wellBg, 0.55f);

  // ---- Top Mode & Status Bar (y=8, h=32)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) dusk::card(cv, 12, 8, 776, 32);
  static const char* kDispLabels[3] = {"Needle", "Strip", "Ring"};
  if (b2ed::items(t)) {
  dusk::tintSeg(a, t, cv, TnDisplay, 20, 13, 216, 22, kDispLabels, 3, C.led, 9.4f, dusk::TintOpts().tag("top_disp"));
  {
    char refBuf[32];
    std::snprintf(refBuf, sizeof refBuf, "A4 = %.1f Hz", ref);
    b9Badge(cv, 246, 13, 106, 22, refBuf, C.hot, false);
  }
  b9Badge(cv, 360, 13, 94, 22, !hasPitch ? "LISTENING" : inTune ? "IN TUNE" : isFlat ? "FLAT" : "SHARP", lockCol, hasPitch);
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 160);
  {
    const char* winTxt = bass ? "8192 SMP \xC2\xB7 20 Hz\xE2\x80\x93" "2 kHz" : "4096 SMP \xC2\xB7 50 Hz\xE2\x80\x93" "2 kHz";
    const float fsz = cv.font(9.0f);
    ImGui::PushFont(app().fontMono, fsz);
    const ImVec2 ws = ui::TextSizeExact(winTxt);
    const float wy = theme::textTop(ImGui::GetFont(), fsz, cv.p(0, 8).y, cv.d(32.0f));
    cv.dl->AddText(ImVec2(cv.p(752, 0).x - ws.x, wy), C.textDim, winTxt);
    ImGui::PopFont();
  }
  const float pkDb = dusk::tapPeakDb(tap);
  dusk::meterBar(cv, 762, 14, 15, 20, pkDb, false, 48.0f);  // output level (the tap is mono)
  }
  if (b2ed::inStrip()) return;

  // ---- Upper Left Hero Display Card (x=12, y=48, w=452, h=336)
  dusk::card(cv, 12, 48, 452, 336, true);
  dusk::cardStripe(cv, 12, 48, 452, hasPitch ? lockCol : C.led);
  {
    const char* heroCap = disp == 0 ? "NEEDLE"
                                    : disp == 1 ? "STRIP" : "RING";
    const char* heroTag = disp == 0 ? "NEEDLE \xC2\xB7 \xC2\xB1" "50 ct" : disp == 1 ? "STRIP \xC2\xB7 \xC2\xB1" "50 ct" : "RING \xC2\xB7 \xC2\xB1" "50 ct";
    dusk::caption(cv, 22, 59, 432, heroCap, heroTag, hasPitch ? lockCol : C.led);
  }
  {
    const auto hw = dusk::well(cv, 22, 76, 432, 298);
    const ImVec2 wp0 = hw.first, wp1 = hw.second;
    const float ww = wp1.x - wp0.x, hh = wp1.y - wp0.y;
    const float cx = (wp0.x + wp1.x) * 0.5f;
    const std::string curNoteStr = hasPitch ? noteName(midiNote) : "---";
    const std::string prevNoteStr = noteName(hasPitch ? midiNote - 1 : 68);
    const std::string nextNoteStr = noteName(hasPitch ? midiNote + 1 : 70);
    const double prevHz = ref * std::pow(2.0, static_cast<double>((hasPitch ? midiNote - 1 : 68) - 69) / 12.0);
    const double nextHz = ref * std::pow(2.0, static_cast<double>((hasPitch ? midiNote + 1 : 70) - 69) / 12.0);
    const char* stateTxt = !hasPitch ? "LISTENING" : inTune ? "IN TUNE" : isFlat ? "FLAT" : "SHARP";

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);

    if (disp == 0) {
      // Mode 0: Option A Chromatic Needle Dial & 25-Segment Strobe Halo
      const float pivotY = wp0.y + hh * 0.72f;
      const float rOuter = std::min(ww * 0.39f, hh * 0.53f);
      const float rStrobe = rOuter + cv.d(12.0f);
      constexpr float kMaxRad = 58.0f * static_cast<float>(dsp::kPi) / 180.0f;
      auto ctToRad = [&](double ct) {
        return -static_cast<float>(dsp::kPi) * 0.5f + static_cast<float>(std::clamp(ct, -50.0, 50.0) / 50.0) * kMaxRad;
      };
      const ImVec2 piv(cx, pivotY);

      // 25-segment outer chromatic strobe halo
      constexpr int kSegs = 25;
      for (int i = 0; i < kSegs; ++i) {
        const double ct0 = -50.0 + (static_cast<double>(i) / kSegs) * 100.0;
        const double ct1 = -50.0 + ((static_cast<double>(i) + 0.74) / kSegs) * 100.0;
        const double midCt = 0.5 * (ct0 + ct1);
        const bool isCenter = std::fabs(midCt) < 5.2;
        const double stWave = std::sin((static_cast<double>(i) - ui.strobePhase) * 1.05);
        const bool lit = hasPitch ? (isCenter ? inTune : (stWave > 0.25 && std::fabs(midCt - ui.cents) < 34.0)) : isCenter;
        const ImU32 segCol = isCenter ? C.led : (midCt < 0.0 ? C.mod : C.hot);
        const float op = !hasPitch ? (isCenter ? 0.35f : 0.60f) : isCenter ? (inTune ? 0.94f : 0.32f) : (lit ? 0.62f : 0.65f);
        b9DrawArc(cv.dl, piv, rStrobe, ctToRad(ct0), ctToRad(ct1), lit ? theme::withAlpha(segCol, op) : trackDim,
                  cv.d(isCenter ? 6.0f : 4.4f), 8);
      }

      // Main calibrated arc track & +/- 5 ct lock corridor
      b9DrawArc(cv.dl, piv, rOuter, ctToRad(-50.0), ctToRad(50.0), trackDim, cv.d(4.0f), 48);
      b9DrawArc(cv.dl, piv, rOuter, ctToRad(-5.0), ctToRad(5.0), theme::withAlpha(C.led, hasPitch && inTune ? 0.92f : 0.50f),
                cv.d(5.2f), 12);

      // Vernier ticks (-50..+50 ct every 5 ct); scale labels placed cleanly OUTSIDE strobe halo
      for (int ct = -50; ct <= 50; ct += 5) {
        const float an = ctToRad(static_cast<double>(ct));
        const bool major = (ct % 25 == 0);
        const bool med = (ct % 10 == 0);
        const float r0 = rOuter - cv.d(major ? 14.0f : med ? 9.0f : 5.0f);
        const float r1 = rOuter - cv.d(2.0f);
        cv.dl->AddLine(ImVec2(piv.x + std::cos(an) * r0, piv.y + std::sin(an) * r0),
                       ImVec2(piv.x + std::cos(an) * r1, piv.y + std::sin(an) * r1),
                       ct == 0 ? C.led : major ? C.text : C.textFaint, cv.d(ct == 0 ? 2.2f : major ? 1.4f : 0.9f));
        if (major) {
          const float rLbl = rStrobe + cv.d(14.0f);
          char lb[12];
          if (ct == 0) std::snprintf(lb, sizeof lb, "0 ct");
          else std::snprintf(lb, sizeof lb, "%+d", ct);
          const float fsz = cv.font(7.6f);
          ImGui::PushFont(ct == 0 ? app().fontMonoBold : app().fontMono, fsz);
          const ImVec2 ts = ui::TextSizeExact(lb);
          cv.dl->AddText(ImVec2(piv.x + std::cos(an) * rLbl - ts.x * 0.5f, piv.y + std::sin(an) * rLbl - ts.y * 0.5f),
                         ct == 0 ? C.led : C.textDim, lb);
          ImGui::PopFont();
        }
      }

      // Flat / Sharp corner indicators
      {
        const float fsz = cv.font(8.0f);
        ImGui::PushFont(app().fontMonoBold, fsz);
        cv.dl->AddText(ImVec2(wp0.x + cv.d(16.0f), wp0.y + cv.d(24.0f)), C.mod, "b FLAT");
        const char* sh = "SHARP #";
        const ImVec2 shs = ui::TextSizeExact(sh);
        cv.dl->AddText(ImVec2(wp1.x - cv.d(16.0f) - shs.x, wp0.y + cv.d(24.0f)), C.hot, sh);
        ImGui::PopFont();
      }

      // Ghost raw needle (when Average Reading is active) + glowing main needle
      if (hasPitch) {
        if (avgOn) {
          const float rawAn = ctToRad(ui.rawCents);
          const ImVec2 pRaw(piv.x + std::cos(rawAn) * (rOuter - cv.d(8.0f)), piv.y + std::sin(rawAn) * (rOuter - cv.d(8.0f)));
          dusk::dashedLine(cv.dl, piv, pRaw, theme::withAlpha(C.mod, 0.55f), cv.d(2.5f), cv.d(3.0f), cv.d(1.2f));
        }
        const float nAn = ctToRad(ui.cents);
        const ImVec2 pTip(piv.x + std::cos(nAn) * (rOuter + cv.d(2.0f)), piv.y + std::sin(nAn) * (rOuter + cv.d(2.0f)));
        if (C.dark) cv.dl->AddLine(piv, pTip, theme::withAlpha(lockCol, 0.24f), cv.d(6.0f));
        cv.dl->AddLine(piv, pTip, lockCol, cv.d(2.5f));
        dusk::glowDot(cv.dl, pTip, cv.d(3.2f), lockCol, C.dark);
      } else {
        const float nAn = ctToRad(0.0);
        const ImVec2 pTip(piv.x + std::cos(nAn) * (rOuter - cv.d(4.0f)), piv.y + std::sin(nAn) * (rOuter - cv.d(4.0f)));
        cv.dl->AddLine(piv, pTip, theme::withAlpha(C.textFaint, 0.45f), cv.d(1.8f));
      }

      // Central recessed note medallion
      const float rMed = cv.d(56.0f);
      cv.dl->AddCircleFilled(piv, rMed, medalBg, 48);
      cv.dl->AddCircle(piv, rMed, theme::withAlpha(hasPitch ? lockCol : C.cardBorder, hasPitch ? 0.55f : 0.90f), 48, cv.d(1.4f));
      cv.dl->AddCircle(piv, rMed - cv.d(4.0f), C.cardSheen, 48, 1.0f);
      {
        const float nfsz = cv.font(hasPitch ? 44.0f : 32.0f);
        ImGui::PushFont(a.fontLarge ? a.fontLarge : a.fontBold, nfsz);
        const ImVec2 ns = ui::TextSizeExact(curNoteStr.c_str());
        cv.dl->AddText(ImVec2(piv.x - ns.x * 0.5f, piv.y - ns.y * 0.58f), hasPitch ? C.textHi : C.textDim, curNoteStr.c_str());
        ImGui::PopFont();
        const float sfsz = cv.font(8.8f);
        ImGui::PushFont(app().fontMonoBold, sfsz);
        const ImVec2 ss = ui::TextSizeExact(stateTxt);
        cv.dl->AddText(ImVec2(piv.x - ss.x * 0.5f, piv.y + cv.d(23.0f)), lockCol, stateTxt);
        ImGui::PopFont();
      }

      // Flanking chromatic neighbors
      auto drawNeighbor = [&](float ox, const std::string& nm, double hz) {
        char hb[20];
        std::snprintf(hb, sizeof hb, "%.1f Hz", hz);
        const float nsz = cv.font(13.5f), hsz = cv.font(7.8f);
        ImGui::PushFont(a.fontBold, nsz);
        const ImVec2 ns = ui::TextSizeExact(nm.c_str());
        cv.dl->AddText(ImVec2(piv.x + ox - ns.x * 0.5f, piv.y - cv.d(8.0f)), hasPitch ? C.textDim : C.textFaint, nm.c_str());
        ImGui::PopFont();
        ImGui::PushFont(app().fontMono, hsz);
        const ImVec2 hs = ui::TextSizeExact(hb);
        cv.dl->AddText(ImVec2(piv.x + ox - hs.x * 0.5f, piv.y + cv.d(9.0f)), C.textFaint, hb);
        ImGui::PopFont();
      };
      drawNeighbor(-cv.d(106.0f), prevNoteStr, prevHz);
      drawNeighbor(cv.d(106.0f), nextNoteStr, nextHz);
    } else if (disp == 1) {
      // Mode 1: Chromatic Strobe & Vernier Strip inside the Hero Well
      const float padX = cv.d(22.0f);
      const float pw = std::max(1.0f, ww - padX * 2.0f);
      auto ctToX = [&](double ct) { return wp0.x + padX + static_cast<float>((std::clamp(ct, -50.0, 50.0) + 50.0) / 100.0) * pw; };

      // Framed central note box + flanking neighbors
      const ImVec2 nb0(cx - cv.d(56.0f), wp0.y + cv.d(18.0f)), nb1(cx + cv.d(56.0f), wp0.y + cv.d(114.0f));
      cv.dl->AddRectFilled(nb0, nb1, medalBg, cv.d(6.0f));
      cv.dl->AddRect(nb0, nb1, theme::withAlpha(hasPitch ? lockCol : C.cardBorder, 0.65f), cv.d(6.0f), 0, cv.d(1.4f));
      {
        const float nfsz = cv.font(hasPitch ? 46.0f : 32.0f);
        ImGui::PushFont(a.fontLarge ? a.fontLarge : a.fontBold, nfsz);
        const ImVec2 ns = ui::TextSizeExact(curNoteStr.c_str());
        cv.dl->AddText(ImVec2(cx - ns.x * 0.5f, nb0.y + cv.d(14.0f)), hasPitch ? C.textHi : C.textDim, curNoteStr.c_str());
        ImGui::PopFont();
        const float sfsz = cv.font(9.0f);
        ImGui::PushFont(app().fontMonoBold, sfsz);
        const ImVec2 ss = ui::TextSizeExact(stateTxt);
        cv.dl->AddText(ImVec2(cx - ss.x * 0.5f, nb1.y - cv.d(22.0f)), lockCol, stateTxt);
        ImGui::PopFont();
      }
      auto drawSide = [&](float sx, const std::string& nm, double hz, const char* tag) {
        char hb[24];
        std::snprintf(hb, sizeof hb, "%.1f Hz", hz);
        ImGui::PushFont(a.fontBold, cv.font(16.0f));
        const ImVec2 ns = ui::TextSizeExact(nm.c_str());
        cv.dl->AddText(ImVec2(sx - ns.x * 0.5f, wp0.y + cv.d(42.0f)), hasPitch ? C.textDim : C.textFaint, nm.c_str());
        ImGui::PopFont();
        ImGui::PushFont(app().fontMono, cv.font(8.0f));
        const ImVec2 hs = ui::TextSizeExact(hb);
        cv.dl->AddText(ImVec2(sx - hs.x * 0.5f, wp0.y + cv.d(64.0f)), C.textFaint, hb);
        const ImVec2 ts = ui::TextSizeExact(tag);
        cv.dl->AddText(ImVec2(sx - ts.x * 0.5f, wp0.y + cv.d(80.0f)), tag[0] == 'b' ? C.mod : C.hot, tag);
        ImGui::PopFont();
      };
      drawSide(wp0.x + cv.d(74.0f), prevNoteStr, prevHz, "b FLAT");
      drawSide(wp1.x - cv.d(74.0f), nextNoteStr, nextHz, "SHARP #");

      // Dual-row 28-block chromatic strobe bar
      constexpr int kBlocks = 28;
      const float bw = pw / static_cast<float>(kBlocks);
      const float sy0 = wp0.y + cv.d(134.0f), sy1 = sy0 + cv.d(11.0f);
      for (int i = 0; i < kBlocks; ++i) {
        const float bx = wp0.x + padX + static_cast<float>(i) * bw + cv.d(1.2f);
        const float bww = std::max(1.5f, bw - cv.d(2.4f));
        const double midCt = -50.0 + ((static_cast<double>(i) + 0.5) / kBlocks) * 100.0;
        const bool inLock = std::fabs(midCt) < 5.5;
        const ImU32 col = inLock ? C.led : (midCt < 0.0 ? C.mod : C.hot);
        const int phShift = static_cast<int>(std::floor(ui.strobePhase)) & 1;
        const float opA = !hasPitch ? (inLock ? 0.28f : 0.08f) : inLock ? (inTune ? 0.90f : 0.28f) : (((i + phShift) % 2 == 0) ? 0.42f : 0.10f);
        const float opB = !hasPitch ? (inLock ? 0.28f : 0.08f) : inLock ? (inTune ? 0.90f : 0.28f) : (((i + phShift) % 2 == 1) ? 0.42f : 0.10f);
        cv.dl->AddRectFilled(ImVec2(bx, sy0), ImVec2(bx + bww, sy0 + cv.d(8.0f)), theme::withAlpha(col, opA), cv.d(1.5f));
        cv.dl->AddRectFilled(ImVec2(bx, sy1), ImVec2(bx + bww, sy1 + cv.d(8.0f)), theme::withAlpha(col, opB), cv.d(1.5f));
      }

      // Vernier cent scale rail (-50..0..+50 ct)
      const float yRail = wp0.y + cv.d(194.0f);
      cv.dl->AddRectFilled(ImVec2(ctToX(-5.0), yRail - cv.d(18.0f)), ImVec2(ctToX(5.0), yRail + cv.d(18.0f)),
                           theme::withAlpha(C.led, 0.15f), cv.d(2.0f));
      cv.dl->AddLine(ImVec2(wp0.x + padX, yRail), ImVec2(wp1.x - padX, yRail), trackDim, cv.d(2.0f));
      for (int ct = -50; ct <= 50; ct += 5) {
        const float tx = ctToX(static_cast<double>(ct));
        const bool maj = (ct % 25 == 0);
        const bool med = (ct % 10 == 0);
        const float th = cv.d(ct == 0 ? 18.0f : maj ? 13.0f : med ? 9.0f : 5.0f);
        cv.dl->AddLine(ImVec2(tx, yRail - th), ImVec2(tx, yRail + th), ct == 0 ? C.led : maj ? C.textDim : C.textFaint,
                       cv.d(ct == 0 ? 2.2f : maj ? 1.3f : 0.9f));
        if (maj) {
          char lb[12];
          if (ct == 0) std::snprintf(lb, sizeof lb, "0 ct");
          else std::snprintf(lb, sizeof lb, "%+d", ct);
          ImGui::PushFont(ct == 0 ? app().fontMonoBold : app().fontMono, cv.font(8.2f));
          const ImVec2 ls = ui::TextSizeExact(lb);
          cv.dl->AddText(ImVec2(tx - ls.x * 0.5f, yRail + cv.d(24.0f)), ct == 0 ? C.led : C.textDim, lb);
          ImGui::PopFont();
        }
      }
      if (hasPitch) {
        if (avgOn) {
          const float rx = ctToX(ui.rawCents);
          dusk::dashedLine(cv.dl, ImVec2(rx, yRail - cv.d(18.0f)), ImVec2(rx, yRail + cv.d(18.0f)), theme::withAlpha(C.mod, 0.60f),
                           cv.d(2.5f), cv.d(2.5f), cv.d(1.4f));
        }
        const float curX = ctToX(ui.cents);
        if (C.dark)
          cv.dl->AddRectFilled(ImVec2(curX - cv.d(6.0f), yRail - cv.d(20.0f)), ImVec2(curX + cv.d(6.0f), yRail + cv.d(20.0f)),
                               theme::withAlpha(lockCol, 0.22f), cv.d(3.0f));
        cv.dl->AddRectFilled(ImVec2(curX - cv.d(2.5f), yRail - cv.d(20.0f)), ImVec2(curX + cv.d(2.5f), yRail + cv.d(20.0f)),
                             lockCol, cv.d(2.0f));
        cv.dl->AddTriangleFilled(ImVec2(curX, yRail - cv.d(22.0f)), ImVec2(curX - cv.d(4.5f), yRail - cv.d(29.0f)),
                                 ImVec2(curX + cv.d(4.5f), yRail - cv.d(29.0f)), lockCol);
      }
    } else {
      // Mode 2: 360-degree Chromatic Strobe Ring Gauge inside the Hero Well
      const ImVec2 rc(cx, wp0.y + hh * 0.45f);
      const float rMain = std::min(ww, hh) * 0.30f;
      const float rStrobe = rMain + cv.d(15.0f);
      constexpr float kTopRad = -static_cast<float>(dsp::kPi) * 0.5f;

      // Outer 36-segment 360-deg chromatic strobe halo
      constexpr int kSegs = 36;
      for (int i = 0; i < kSegs; ++i) {
        const float a0 = kTopRad + (static_cast<float>(i) / kSegs) * static_cast<float>(dsp::kTwoPi);
        const float a1 = kTopRad + ((static_cast<float>(i) + 0.68f) / kSegs) * static_cast<float>(dsp::kTwoPi);
        const int distTop = std::min(i, kSegs - i);
        const bool isTop = distTop <= 2;
        const ImU32 segCol = isTop ? C.led : (i < 18 ? C.hot : C.mod);
        const bool lit = isTop || (hasPitch && ((i + static_cast<int>(std::floor(ui.strobePhase))) % 2 == 0));
        const float op = isTop ? (hasPitch && inTune ? 0.92f : 0.40f) : 0.36f;
        b9DrawArc(cv.dl, rc, rStrobe, a0, a1, lit ? theme::withAlpha(segCol, op) : trackDim, cv.d(isTop ? 5.2f : 3.6f), 6);
      }

      // Base ring track + +/- 5 ct (18 deg) lock pocket at 12 o'clock
      cv.dl->AddCircle(rc, rMain, trackDim, 64, cv.d(8.5f));
      const float lockHalf = 18.0f * static_cast<float>(dsp::kPi) / 180.0f;
      b9DrawArc(cv.dl, rc, rMain, kTopRad - lockHalf, kTopRad + lockHalf, theme::withAlpha(C.led, 0.28f), cv.d(8.5f), 12);

      // Active deviation arc sweeping from 12 o'clock
      if (hasPitch) {
        const float devRad = static_cast<float>(std::clamp(ui.cents, -50.0, 50.0) / 50.0) * static_cast<float>(dsp::kPi);
        if (C.dark) b9DrawArc(cv.dl, rc, rMain, kTopRad, kTopRad + devRad, theme::withAlpha(lockCol, 0.24f), cv.d(12.5f), 32);
        b9DrawArc(cv.dl, rc, rMain, kTopRad, kTopRad + devRad, lockCol, cv.d(7.0f), 32);
        const ImVec2 pEnd(rc.x + std::cos(kTopRad + devRad) * rMain, rc.y + std::sin(kTopRad + devRad) * rMain);
        dusk::glowDot(cv.dl, pEnd, cv.d(3.8f), lockCol, C.dark);
      }

      // Radial cent ticks around ring + 12 o'clock beacon
      for (int ct = -40; ct <= 50; ct += 10) {
        const float an = kTopRad + (static_cast<float>(ct) / 50.0f) * static_cast<float>(dsp::kPi);
        const float r0 = rMain - cv.d(8.0f), r1 = rMain - cv.d(ct == 0 ? 16.0f : 12.0f);
        cv.dl->AddLine(ImVec2(rc.x + std::cos(an) * r0, rc.y + std::sin(an) * r0),
                       ImVec2(rc.x + std::cos(an) * r1, rc.y + std::sin(an) * r1),
                       ct == 0 ? C.led : C.textFaint, cv.d(ct == 0 ? 2.2f : 1.0f));
      }
      cv.dl->AddTriangleFilled(ImVec2(rc.x, rc.y - rMain - cv.d(4.0f)), ImVec2(rc.x - cv.d(4.5f), rc.y - rMain - cv.d(11.0f)),
                               ImVec2(rc.x + cv.d(4.5f), rc.y - rMain - cv.d(11.0f)), C.led);

      // Inner medallion
      const float rIn = rMain - cv.d(20.0f);
      cv.dl->AddCircleFilled(rc, rIn, medalBg, 48);
      cv.dl->AddCircle(rc, rIn, theme::withAlpha(hasPitch ? lockCol : C.cardBorder, 0.48f), 48, cv.d(1.2f));
      {
        const float sfsz = cv.font(8.4f);
        ImGui::PushFont(app().fontMonoBold, sfsz);
        const ImVec2 ss = ui::TextSizeExact(stateTxt);
        cv.dl->AddText(ImVec2(rc.x - ss.x * 0.5f, rc.y - cv.d(40.0f)), lockCol, stateTxt);
        ImGui::PopFont();
        const float nfsz = cv.font(hasPitch ? 46.0f : 32.0f);
        ImGui::PushFont(a.fontLarge ? a.fontLarge : a.fontBold, nfsz);
        const ImVec2 ns = ui::TextSizeExact(curNoteStr.c_str());
        cv.dl->AddText(ImVec2(rc.x - ns.x * 0.5f, rc.y - ns.y * 0.52f), hasPitch ? C.textHi : C.textDim, curNoteStr.c_str());
        ImGui::PopFont();
        char sub[32];
        if (hasPitch) std::snprintf(sub, sizeof sub, "%+.1f ct", ui.cents);
        else std::snprintf(sub, sizeof sub, "-- ct");
        ImGui::PushFont(app().fontMonoBold, cv.font(9.2f));
        const ImVec2 bs = ui::TextSizeExact(sub);
        cv.dl->AddText(ImVec2(rc.x - bs.x * 0.5f, rc.y + cv.d(25.0f)), lockCol, sub);
        ImGui::PopFont();
      }

      // Cardinal cent markers + corner tags
      ImGui::PushFont(app().fontMono, cv.font(7.8f));
      const ImVec2 p25s = ui::TextSizeExact("+25"), m25s = ui::TextSizeExact("-25"), pm50s = ui::TextSizeExact("\xC2\xB1" "50 ct");
      cv.dl->AddText(ImVec2(rc.x + rStrobe + cv.d(8.0f), rc.y - p25s.y * 0.5f), C.hot, "+25");
      cv.dl->AddText(ImVec2(rc.x - rStrobe - cv.d(8.0f) - m25s.x, rc.y - m25s.y * 0.5f), C.mod, "-25");
      cv.dl->AddText(ImVec2(rc.x - pm50s.x * 0.5f, rc.y + rStrobe + cv.d(5.0f)), C.textFaint, "\xC2\xB1" "50 ct");
      ImGui::PopFont();
      ImGui::PushFont(app().fontMonoBold, cv.font(7.8f));
      cv.dl->AddText(ImVec2(wp0.x + cv.d(14.0f), wp0.y + cv.d(14.0f)), C.mod, "b FLAT (-50 ct)");
      const char* srTxt = "SHARP (+50 ct) #";
      const ImVec2 srs = ui::TextSizeExact(srTxt);
      cv.dl->AddText(ImVec2(wp1.x - cv.d(14.0f) - srs.x, wp0.y + cv.d(14.0f)), C.hot, srTxt);
      ImGui::PopFont();
    }

    // Bottom crisp telemetry bar inside the Hero Well (all 3 display modes)
    {
      const ImVec2 tb0(wp0.x + cv.d(16.0f), wp1.y - cv.d(26.0f));
      const ImVec2 tb1(wp1.x - cv.d(16.0f), wp1.y - cv.d(6.0f));
      cv.dl->AddRectFilled(tb0, tb1, C.fieldBg, cv.d(3.0f));
      cv.dl->AddRect(tb0, tb1, C.fieldBorder, cv.d(3.0f), 0, 1.0f);
      char devB[28], frqB[28], refB[28];
      if (hasPitch) {
        std::snprintf(devB, sizeof devB, "DEV %+.1f ct", ui.cents);
        std::snprintf(frqB, sizeof frqB, "FREQ %.1f Hz", ui.shown);
      } else {
        std::snprintf(devB, sizeof devB, "DEV -- ct");
        std::snprintf(frqB, sizeof frqB, "FREQ -- Hz");
      }
      std::snprintf(refB, sizeof refB, "REF %.1f Hz", ref);
      const float fsz = cv.font(8.8f);
      ImGui::PushFont(app().fontMonoBold, fsz);
      const float ty = theme::textTop(ImGui::GetFont(), fsz, tb0.y, tb1.y - tb0.y);
      const ImVec2 fs = ui::TextSizeExact(frqB), rs = ui::TextSizeExact(refB);
      cv.dl->AddText(ImVec2(tb0.x + cv.d(10.0f), ty), lockCol, devB);
      cv.dl->AddText(ImVec2((tb0.x + tb1.x - fs.x) * 0.5f, ty), hasPitch ? C.textHi : C.textDim, frqB);
      cv.dl->AddText(ImVec2(tb1.x - cv.d(10.0f) - rs.x, ty), C.hot, refB);
      ImGui::PopFont();
    }

    cv.dl->PopClipRect();
  }

  // ---- Upper Right Card 1: Live Pitch Stability Trace (x=474, y=48, w=314, h=212)
  dusk::card(cv, 474, 48, 314, 212);
  dusk::caption(cv, 484, 57, 294, "LIVE PITCH STABILITY TRACE", avgOn ? "AVERAGE ON" : "AVERAGE OFF", avgOn ? C.hot : C.textDim);
  {
    const auto tw = dusk::well(cv, 484, 74, 294, 178);
    const ImVec2 tp0 = tw.first, tp1 = tw.second;
    const float padL = cv.d(30.0f), padR = cv.d(10.0f), padT = cv.d(20.0f), padB = cv.d(16.0f);
    const float pw = std::max(1.0f, tp1.x - tp0.x - padL - padR);
    const float ph = std::max(1.0f, tp1.y - tp0.y - padT - padB);
    auto ctToY = [&](double ct) {
      return tp0.y + padT + static_cast<float>(1.0 - (std::clamp(ct, -50.0, 50.0) + 50.0) / 100.0) * ph;
    };

    cv.dl->PushClipRect(ImVec2(tp0.x + 1.0f, tp0.y + 1.0f), ImVec2(tp1.x - 1.0f, tp1.y - 1.0f), true);

    // Translucent +/- 5 ct lime lock corridor
    const float yP5 = ctToY(5.0), yM5 = ctToY(-5.0);
    cv.dl->AddRectFilled(ImVec2(tp0.x + padL, yP5), ImVec2(tp0.x + padL + pw, yM5), theme::withAlpha(C.led, 0.14f));
    cv.dl->AddLine(ImVec2(tp0.x + padL, yP5), ImVec2(tp0.x + padL + pw, yP5), theme::withAlpha(C.led, 0.45f), 1.0f);
    cv.dl->AddLine(ImVec2(tp0.x + padL, yM5), ImVec2(tp0.x + padL + pw, yM5), theme::withAlpha(C.led, 0.45f), 1.0f);

    // Horizontal cent grid (+50, +25, 0, -25, -50)
    ImGui::PushFont(app().fontMono, cv.font(7.6f));
    for (int ct : {50, 25, 0, -25, -50}) {
      const float gy = ctToY(static_cast<double>(ct));
      dusk::dashedLine(cv.dl, ImVec2(tp0.x + padL, gy), ImVec2(tp0.x + padL + pw, gy),
                       ct == 0 ? theme::withAlpha(C.led, 0.36f) : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[8];
      if (ct == 0) std::snprintf(lb, sizeof lb, "0");
      else std::snprintf(lb, sizeof lb, "%+d", ct);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(tp0.x + padL - cv.d(4.0f) - ls.x, gy - ls.y * 0.5f), ct == 0 ? C.led : C.textFaint, lb);
    }

    // Time grid (-4 s, -2 s, NOW)
    for (int sec : {-4, -2, 0}) {
      const float gx = tp0.x + padL + static_cast<float>(sec + 4) / 4.0f * pw;
      cv.dl->AddLine(ImVec2(gx, tp0.y + padT), ImVec2(gx, tp0.y + padT + ph), C.gridSub, 1.0f);
      const char* lb = sec == 0 ? "NOW" : sec == -2 ? "-2 s" : "-4 s";
      const ImVec2 ls = ui::TextSizeExact(lb);
      const float tx = sec == -4 ? gx : sec == 0 ? (gx - ls.x) : (gx - ls.x * 0.5f);
      cv.dl->AddText(ImVec2(tx, tp1.y - cv.d(13.0f)), sec == 0 ? C.led : C.textFaint, lb);
    }
    ImGui::PopFont();

    // Draw scrolling live history trace
    auto xOfIdx = [&](int i) {
      return tp0.x + padL + (static_cast<float>(i) / static_cast<float>(TunerState::kTraceLen - 1)) * pw;
    };
    if (avgOn) {
      for (int i = 1; i < TunerState::kTraceLen; ++i) {
        const int i0 = (ui.traceHead + i - 1) % TunerState::kTraceLen;
        const int i1 = (ui.traceHead + i) % TunerState::kTraceLen;
        if (!ui.traceValid[i0] || !ui.traceValid[i1]) continue;
        cv.dl->AddLine(ImVec2(xOfIdx(i - 1), ctToY(ui.traceRaw[i0])), ImVec2(xOfIdx(i), ctToY(ui.traceRaw[i1])),
                       theme::withAlpha(C.mod, 0.36f), cv.d(1.0f));
      }
    }
    ImVec2 lastPt(0, 0);
    bool haveLast = false;
    for (int i = 1; i < TunerState::kTraceLen; ++i) {
      const int i0 = (ui.traceHead + i - 1) % TunerState::kTraceLen;
      const int i1 = (ui.traceHead + i) % TunerState::kTraceLen;
      if (!ui.traceValid[i0] || !ui.traceValid[i1]) continue;
      const float v0 = avgOn ? ui.traceAvg[i0] : ui.traceRaw[i0];
      const float v1 = avgOn ? ui.traceAvg[i1] : ui.traceRaw[i1];
      const ImVec2 aPt(xOfIdx(i - 1), ctToY(v0)), bPt(xOfIdx(i), ctToY(v1));
      const ImU32 segCol = std::fabs(v1) < 5.0f ? C.led : (v1 < 0.0f ? C.mod : C.hot);
      if (C.dark) cv.dl->AddLine(aPt, bPt, theme::withAlpha(segCol, 0.20f), cv.d(4.0f));
      cv.dl->AddLine(aPt, bPt, segCol, cv.d(1.8f));
      lastPt = bPt;
      haveLast = true;
    }
    if (haveLast && hasPitch) dusk::glowDot(cv.dl, lastPt, cv.d(3.0f), lockCol, C.dark);

    // Top-inside trace header
    {
      const float fsz = cv.font(7.6f);
      ImGui::PushFont(app().fontMonoBold, fsz);
      cv.dl->AddText(ImVec2(tp0.x + padL + cv.d(3.0f), tp0.y + cv.d(5.0f)), C.textFaint, "PITCH TRACE \xC2\xB7 \xC2\xB1" "5 ct LOCK");
      char cb[16];
      if (hasPitch) std::snprintf(cb, sizeof cb, "%+.1f ct", ui.cents);
      else std::snprintf(cb, sizeof cb, "-- ct");
      const ImVec2 cs = ui::TextSizeExact(cb);
      cv.dl->AddText(ImVec2(tp1.x - padR - cs.x, tp0.y + cv.d(5.0f)), lockCol, cb);
      ImGui::PopFont();
    }

    cv.dl->PopClipRect();
  }

  // ---- Upper Right Card 2: Autocorrelation Detector (x=474, y=270, w=314, h=114)
  dusk::card(cv, 474, 270, 314, 114);
  {
    char kBuf[20];
    std::snprintf(kBuf, sizeof kBuf, "SMOOTHING %.2f", kSmooth);
    dusk::caption(cv, 484, 279, 294, "PITCH DETECTOR", kBuf, C.mod);
  }
  {
    const auto aw = dusk::well(cv, 484, 296, 174, 78);
    const ImVec2 ap0 = aw.first, ap1 = aw.second;
    const float padL = cv.d(7.0f), padR = cv.d(7.0f), padT = cv.d(16.0f), padB = cv.d(13.0f);
    const float pw = std::max(1.0f, ap1.x - ap0.x - padL - padR);
    const float ph = std::max(1.0f, ap1.y - ap0.y - padT - padB);
    const float cy = ap0.y + padT + ph * 0.56f;
    const float amp = ph * 0.40f;

    cv.dl->PushClipRect(ImVec2(ap0.x + 1.0f, ap0.y + 1.0f), ImVec2(ap1.x - 1.0f, ap1.y - 1.0f), true);
    dusk::dashedLine(cv.dl, ImVec2(ap0.x + padL, cy), ImVec2(ap0.x + padL + pw, cy), C.gridSub, cv.d(2.0f), cv.d(3.0f));

    if (ui.acValid && hasPitch && ui.acMaxMs > 0.1f) {
      ImVec2 pts[TunerState::kAcPts];
      for (int i = 0; i < TunerState::kAcPts; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(TunerState::kAcPts - 1);
        pts[i] = ImVec2(ap0.x + padL + u * pw, cy - ui.acCurve[i] * amp);
      }
      dusk::glowPoly(cv.dl, pts, TunerState::kAcPts, C.mod, cv.d(1.35f), C.dark);
      const float uLag = std::clamp(static_cast<float>(ui.lagMs) / ui.acMaxMs, 0.0f, 1.0f);
      const float lx = ap0.x + padL + uLag * pw;
      const int lgIdx = std::clamp(static_cast<int>(std::lround(uLag * static_cast<float>(TunerState::kAcPts - 1))), 0, TunerState::kAcPts - 1);
      const float ly = cy - ui.acCurve[lgIdx] * amp;
      dusk::dashedLine(cv.dl, ImVec2(lx, ap0.y + padT), ImVec2(lx, ap0.y + padT + ph), theme::withAlpha(C.led, 0.48f), cv.d(2.0f), cv.d(2.5f));
      dusk::glowDot(cv.dl, ImVec2(lx, ly), cv.d(2.5f), C.led, C.dark);
    }

    ImGui::PushFont(app().fontMonoBold, cv.font(7.2f));
    cv.dl->AddText(ImVec2(ap0.x + padL, ap0.y + cv.d(4.0f)), C.textFaint, "LAG PEAK");
    char tauB[24];
    if (ui.acValid && hasPitch) std::snprintf(tauB, sizeof tauB, "T = %.2f ms", ui.lagMs);
    else std::snprintf(tauB, sizeof tauB, "IDLE");
    const ImVec2 ts = ui::TextSizeExact(tauB);
    cv.dl->AddText(ImVec2(ap1.x - padR - ts.x, ap0.y + cv.d(4.0f)), (ui.acValid && hasPitch) ? C.led : C.textFaint, tauB);
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(7.2f));
    char fBot[28];
    if (ui.acValid && hasPitch) std::snprintf(fBot, sizeof fBot, "%.1f Hz (1/T)", ui.shown);
    else std::snprintf(fBot, sizeof fBot, "Waiting for signal");
    cv.dl->AddText(ImVec2(ap0.x + padL, ap1.y - cv.d(11.5f)), C.textDim, fBot);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }
  {
    char errB[24];
    if (hasPitch) std::snprintf(errB, sizeof errB, "%+.2f Hz", hzErr);
    else std::snprintf(errB, sizeof errB, "--");
    b9ReadoutBar(cv, 666, 296, 112, 24, "Error", errB, hasPitch ? static_cast<float>(0.5 + ui.cents / 100.0) : 0.5f, true,
                 hasPitch ? lockCol : C.textDim);
    b9ReadoutBar(cv, 666, 323, 112, 24, "Window", bass ? "8192 smp" : "4096 smp", bass ? 1.0f : 0.5f, false, C.mod);
    b9ReadoutBar(cv, 666, 350, 112, 24, "Range", bass ? "20\xE2\x80\x93" "2 kHz" : "50\xE2\x80\x93" "2 kHz", 0.0f, false, C.textDim);
  }

  // ---- Bottom Calibration & Display Deck (x=12, y=394, w=776, h=132)
  dusk::card(cv, 12, 394, 776, 132);
  {
    char calBuf[48];
    std::snprintf(calBuf, sizeof calBuf, "A4 = %.1f Hz \xC2\xB7 REACTIVITY %.0f%%", ref, react * 100.0);
    dusk::caption(cv, 22, 404, 756, "CALIBRATION, TRACKING & DISPLAY", calBuf, C.hot);
  }
  pui::nextMagnets({440.0});
  dusk::knob(a, t, cv, TnReference, 82, 428, 46, "Reference A4", 104, C.hot, true, [](double v) {
    char b[20];
    std::snprintf(b, sizeof b, "%.1f Hz", v);
    return std::string(b);
  });
  dusk::knob(a, t, cv, TnReactivity, 206, 428, 46, "Reactivity", 92, C.mod, false, [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
    return std::string(b);
  });
  dusk::vrule(cv, 274, 428, 84);
  dusk::caption(cv, 292, 428, 214, "DISPLAY MODE");
  dusk::tintSeg(a, t, cv, TnDisplay, 292, 444, 214, 26, kDispLabels, 3, C.led, 9.5f, dusk::TintOpts().tag("deck_disp").dev(false));
  {
    const float fsz = cv.font(9.0f);
    ImGui::PushFont(nullptr, fsz);
    cv.dl->AddText(cv.p(292, 479), C.textDim, "Switch between Arc Needle, Linear Strip,");
    cv.dl->AddText(cv.p(292, 493), C.textDim, "or 360\xC2\xB0 Ring chromatic indicator.");
    ImGui::PopFont();
  }
  dusk::vrule(cv, 522, 428, 84);
  dusk::tintToggle(a, t, cv, TnBassMode, 540, 434, 238, 32, "Bass Mode (8192 smp \xC2\xB7 20 Hz Low Floor)", C.mod, 9.2f, dusk::TintOpts().tag(nullptr));
  dusk::tintToggle(a, t, cv, TnAverage, 540, 476, 238, 32, "Average Reading (Smoothed Cent Lock)", C.led, 9.2f, dusk::TintOpts().tag(nullptr));

  dusk::end(cv);
}

// ================================================================ Gate (K-401 Batch 4 Option A: Dusk Grid Visual-First)
// 800 x 558 Dusk Grid Live Envelope History, Hysteresis Loop & Key Lab preserving all 10 real parameters:
//   Top bar: Gate / Duck (Inv) mode switch, live state badge, Look-Ahead readout, mini IN/GR meters
//   Row 1: Scrolling Gate Envelope History (live or deterministic GateFx preview, open/hold/closed ribbon,
//          top-down attenuation curtain, pill-backed OPEN / CLOSE lines) + Hysteresis Transfer Loop + IN/GR meters
//   Row 2: 3 cards — Threshold & Hysteresis, Envelope & Look-Ahead (inline AHR + LA sketch), Sidechain Key Filter (12 dB/oct Bode)
struct GateLiveHist {
  static constexpr int kCols = 220;
  float inDb[kCols]{};
  float outDb[kCols]{};
  float grDb[kCols]{};
  int state[kCols]{};  // 0 = closed, 1 = hold, 2 = open
  int head = 0;
  int liveAge = 999;
  int holdFrames = 0;
  bool frozen = false;
  bool init = false;

  void reset() {
    for (int i = 0; i < kCols; ++i) {
      inDb[i] = -72.0f;
      outDb[i] = -72.0f;
      grDb[i] = 0.0f;
      state[i] = 0;
    }
    head = 0;
    liveAge = 999;
    holdFrames = 0;
    init = true;
  }

  void push(float inVal, float grVal, bool openNow, bool duck) {
    if (!init) reset();
    const bool activeSig = inVal > -76.0f;
    if (activeSig) {
      liveAge = 0;
    } else if (liveAge < 999) {
      ++liveAge;
    }
    if (frozen) return;
    head = (head + 1) % kCols;
    const float cIn = std::clamp(inVal, -72.0f, 0.0f);
    const float cGr = std::clamp(grVal, -72.0f, 0.0f);
    inDb[head] = cIn;
    grDb[head] = cGr;
    outDb[head] = std::clamp(cIn + cGr, -72.0f, 0.0f);
    if (openNow) {
      holdFrames = 6;
      state[head] = duck ? 1 : 2;
    } else if (holdFrames > 0) {
      --holdFrames;
      state[head] = 1;
    } else {
      state[head] = 0;
    }
  }
};

std::string gtFmtDb(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%.1f dB", v);
  return b;
}

std::string gtFmtSec(double sec) {
  char b[24];
  if (sec >= 1.0) std::snprintf(b, sizeof b, "%.2f s", sec);
  else if (sec >= 0.1) std::snprintf(b, sizeof b, "%.0f ms", sec * 1000.0);
  else std::snprintf(b, sizeof b, "%.1f ms", sec * 1000.0);
  return b;
}

std::string gtFmtMsShort(double sec) {
  char b[24];
  if (sec >= 1.0) std::snprintf(b, sizeof b, "%.1f s", sec);
  else if (sec >= 0.01) std::snprintf(b, sizeof b, "%.0f ms", sec * 1000.0);
  else std::snprintf(b, sizeof b, "%.1f ms", sec * 1000.0);
  return b;
}

std::string gtFmtLookMs(double ms) {
  char b[24];
  std::snprintf(b, sizeof b, "%.1f ms", ms);
  return b;
}

std::string gtFmtHz(double hz) {
  char b[24];
  if (hz >= 10000.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
  else if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.2f kHz", hz / 1000.0);
  else std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return b;
}

void gtStatusBadge(const dusk::Canvas& cv, float x, float y, float w, float h, const char* text, ImU32 col, bool withDot) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, theme::withAlpha(col, cv.c.dark ? 0.14f : 0.15f), r);
  cv.dl->AddRect(p0, p1, theme::withAlpha(col, cv.c.dark ? 0.52f : 0.68f), r, 0, 1.0f);
  const float fsz = cv.font(9.0f);
  ImGui::PushFont(app().fontMonoBold, fsz);
  const ImVec2 ts = ui::TextSizeExact(text);
  const float dotW = withDot ? cv.d(9.0f) : 0.0f;
  const float totW = dotW + ts.x;
  const float sx = p0.x + std::max(cv.d(4.0f), (p1.x - p0.x - totW) * 0.5f);
  const float cy = (p0.y + p1.y) * 0.5f;
  if (withDot) {
    const ImVec2 dc(sx + cv.d(3.0f), cy);
    if (cv.c.dark) cv.dl->AddCircleFilled(dc, cv.d(4.8f), theme::withAlpha(col, 0.24f), 12);
    cv.dl->AddCircleFilled(dc, cv.d(2.6f), col, 12);
  }
  const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(2.0f), p0.y), ImVec2(p1.x - cv.d(2.0f), p1.y), true);
  cv.dl->AddText(ImVec2(sx + dotW, ty), col, text);
  cv.dl->PopClipRect();
  ImGui::PopFont();
}

void gtModeSwitch(App& a, const PluginTarget& t, const dusk::Canvas& cv, float x, float y, float w, float h, bool duck, ImU32 roseCol) {
  const ParamId pid = t.pid(pp::GtFlip);
  const float cw = w * 0.5f, r = cv.d(3.0f);
  const auto& P = theme::pal();
  const char* const lbls[2] = {"Gate", "Duck (Inv)"};
  const ImU32 cols[2] = {cv.c.hot, roseCol};
  ImGui::PushID("gt_top_mode");
  for (int i = 0; i < 2; ++i) {
    const bool on = (i == 0) ? !duck : duck;
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i == 0 ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##gm", ImVec2(p1.x - p0.x, p1.y - p0.y)) && !on)
      pui::setParamValue(a, t, pp::GtFlip, i == 0 ? 0.0 : 1.0);
    const bool hov = ImGui::IsItemHovered();
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
    const ImU32 tc = cols[i];
    if (on) {
      dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, tc, cv.c.dark ? 0.22f : 0.16f),
                      theme::mix(P.surface900, tc, cv.c.dark ? 0.14f : 0.10f), r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(tc, cv.c.dark ? 0.68f : 0.80f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), tc, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
    }
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(9.4f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.4f), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                      on ? tc : hov ? cv.c.text : cv.c.textDim, lbls[i]);
    ImGui::PopFont();
    if (hov) a.setHint(i == 0 ? "Standard noise gate: attenuates signal below Threshold" : "Duck (inverse gate): attenuates signal above Threshold");
    ImGui::PopID();
  }
  ImGui::PopID();
}

void editorGateFl(App& a, const PluginTarget& t, float width) {
  static std::map<uint64_t, GateLiveHist> histMap;
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 800.0f, kH = 558.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 38);
  const auto& C = cv.c;
  const ImU32 colViolet = theme::litRole(theme::role::kLfo[0]);
  const ImU32 colRose = theme::mix(C.danger, theme::litRole(theme::role::kLfo[7]), 0.50f);

  // Read all 10 real Gate parameters.
  const double threshDb = std::clamp(static_cast<double>(val(st, GtThreshold, -40.0f)), -80.0, 0.0);
  const double hystDb = std::clamp(static_cast<double>(val(st, GtHysteresis, 0.0f)), 0.0, 12.0);
  const double closeDb = std::max(-80.0, threshDb - hystDb);
  const double rangeDb = std::clamp(static_cast<double>(val(st, GtRange, -80.0f)), -80.0, 0.0);
  const double attackS = std::clamp(static_cast<double>(val(st, GtAttack, 0.001f)), 0.0001, 0.1);
  const double holdS = std::clamp(static_cast<double>(val(st, GtHold, 0.02f)), 0.001, 1.0);
  const double releaseS = std::clamp(static_cast<double>(val(st, GtRelease, 0.1f)), 0.005, 2.0);
  const double lookMs = std::clamp(static_cast<double>(val(st, GtLookahead, 0.0f)), 0.0, 5.0);
  const double keyHp = std::clamp(static_cast<double>(val(st, GtKeyHpf, 20.0f)), 20.0, 2000.0);
  const double keyLp = std::clamp(static_cast<double>(val(st, GtKeyLpf, 20000.0f)), 200.0, 20000.0);
  const bool duck = bval(st, GtFlip, false);

  float liveGr = 0.0f, liveIn = -120.0f, liveOpen = 0.0f;
  if (!t.isChannel())
    if (auto rt = a.builder.effectRuntime(t.owner, t.slot)) {
      liveGr = rt->meter.load();
      liveIn = rt->input.load();
      liveOpen = rt->bands[0].load();
    }
  GateLiveHist& hist = histMap[t.key()];
  if (!b2ed::inStrip()) hist.push(liveIn, liveGr, liveOpen > 0.5f, duck);  // (once a frame: the editor's own pass)
  const bool useLive = hist.liveAge < 180;

  // Run exact GateFx state machine preview when idle (Effects3.cpp:80-102).
  constexpr int kSteps = GateLiveHist::kCols - 1;
  float simIn[GateLiveHist::kCols], simOut[GateLiveHist::kCols], simGr[GateLiveHist::kCols];
  int simSt[GateLiveHist::kCols];
  if (!useLive) {
    const double dt = 1.2 / static_cast<double>(kSteps);
    const double thOpen = dsp::dbToGain(threshDb);
    const double thClose = dsp::dbToGain(closeDb);
    const double floorG = dsp::dbToGain(rangeDb);
    const double attC = std::exp(-dt / std::max(0.0015, attackS));
    const double relC = std::exp(-dt / std::max(0.005, releaseS));
    const int holdSteps = std::max(1, static_cast<int>(std::lround(holdS / dt)));
    struct Hit {
      double t, pk, dec;
    };
    static const Hit kHits[4] = {{0.18, -10.0, 0.048}, {0.40, -30.5, 0.032}, {0.55, -8.0, 0.056}, {0.89, -11.0, 0.052}};
    bool open = false;
    int holdLeft = 0;
    double g = duck ? 1.0 : floorG;
    for (int i = 0; i <= kSteps; ++i) {
      const double tm = static_cast<double>(i) * dt;
      double amp = dsp::dbToGain(-56.0) * (0.85 + 0.30 * std::sin(static_cast<double>(i) * 1.9));
      for (const Hit& h : kHits) {
        if (tm >= h.t) {
          const double dtH = tm - h.t;
          const double env = dtH < 0.004 ? dtH / 0.004 : std::exp(-(dtH - 0.004) / h.dec);
          amp = std::max(amp, dsp::dbToGain(h.pk) * env);
        }
      }
      if (!open && amp >= thOpen) open = true;
      if (open && amp < thClose && holdLeft <= 0) open = false;
      if (amp >= thClose) holdLeft = holdSteps;
      else if (holdLeft > 0) --holdLeft;
      const bool on = open || holdLeft > 0;
      const double target = duck ? (on ? floorG : 1.0) : (on ? 1.0 : floorG);
      g = target > g ? target + (g - target) * attC : target + (g - target) * relC;
      const double iDb = std::clamp(dsp::gainToDb(std::max(1e-5, amp)), -72.0, 0.0);
      const double gDb = std::clamp(dsp::gainToDb(std::max(1e-5, g)), -72.0, 0.0);
      simIn[i] = static_cast<float>(iDb);
      simGr[i] = static_cast<float>(gDb);
      simOut[i] = static_cast<float>(std::clamp(iDb + gDb, -72.0, 0.0));
      simSt[i] = open ? 2 : (holdLeft > 0 ? 1 : 0);
    }
  }

  // Without audio the history shows test bursts through the current settings; the meters and the
  // status show the real (silent, closed) state, never the preview's.
  const bool gateIsOpen = useLive && liveOpen > 0.5f;
  const float dispInDb = useLive ? liveIn : -120.0f;
  const float dispGrDb = useLive ? liveGr : 0.0f;

  // ---- Top Mode & Status Bar (y=8..38, h=30)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) {
    dusk::card(cv, 12, 8, 776, 30);
    dusk::caption(cv, 22, 18, 330, "HYSTERESIS & KEY FILTER");
  }
  if (b2ed::items(t)) {
  gtModeSwitch(a, t, cv, 376, 12, 152, 22, duck, colRose);
  {
    const char* badgeTxt = duck ? (gateIsOpen ? "DUCK ACTIVE" : "DUCK READY") : (gateIsOpen ? "GATE OPEN" : "GATE CLOSED");
    const ImU32 badgeCol = duck ? colRose : (gateIsOpen ? C.led : C.textDim);
    gtStatusBadge(cv, 536, 13, 112, 20, badgeTxt, badgeCol, true);
  }
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 30);
  {
    char laBuf[32];
    std::snprintf(laBuf, sizeof laBuf, "%.1f ms LA", lookMs);
    ImGui::PushFont(app().fontMono, cv.font(9.2f));
    const ImVec2 ls = ui::TextSizeExact(laBuf);
    const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.2f), cv.p(0, 8).y, cv.d(30.0f));
    cv.dl->AddText(ImVec2(cv.p(754, 0).x - ls.x, ly), lookMs > 0.05 ? colViolet : C.textDim, laBuf);
    ImGui::PopFont();
  }
  dusk::meterBar(cv, 762, 13, 6, 20, useLive ? liveIn : -120.0f, false, 60.0f);
  dusk::meterBar(cv, 771, 13, 6, 20, useLive ? liveGr : 0.0f, true, 48.0f);
  }
  if (b2ed::inStrip()) return;

  // ---- Row 1: Scrolling Envelope History (w=504) + Hysteresis Transfer & Meters (w=264) -> y=46..274, h=228
  dusk::card(cv, 12, 46, 504, 228, true);
  {
    const auto hwell = dusk::well(cv, 22, 56, 484, 208);
    const ImVec2 hp0 = hwell.first, hp1 = hwell.second;
    const float hw = hp1.x - hp0.x, hh = hp1.y - hp0.y;
    const float padL = cv.d(30.0f), padR = cv.d(10.0f), padT = cv.d(24.0f), padB = cv.d(17.0f);
    const float pw = std::max(1.0f, hw - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    auto dbToY = [&](double db) {
      return hp0.y + padT + (1.0f - static_cast<float>(std::clamp((db + 72.0) / 72.0, 0.0, 1.0))) * ph;
    };
    auto xFor = [&](int i) { return hp0.x + padL + (static_cast<float>(i) / static_cast<float>(kSteps)) * pw; };

    cv.dl->PushClipRect(hp0, hp1, true);
    // dB grid lines & axis labels
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int db : {0, -18, -36, -54, -72}) {
      const float gy = dbToY(static_cast<double>(db));
      dusk::dashedLine(cv.dl, ImVec2(hp0.x + padL, gy), ImVec2(hp0.x + padL + pw, gy), C.gridSub, cv.d(2.0f), cv.d(3.5f));
      char dbBuf[12];
      std::snprintf(dbBuf, sizeof dbBuf, "%d", db);
      const ImVec2 ts = ui::TextSizeExact(dbBuf);
      cv.dl->AddText(ImVec2(hp0.x + padL - cv.d(4.0f) - ts.x, gy - ts.y * 0.5f), C.textFaint, dbBuf);
    }
    ImGui::PopFont();

    // Shaded Hysteresis Dead-Band between Open & Close
    const float yOpen = dbToY(threshDb), yClose = dbToY(closeDb);
    if (hystDb > 0.05) {
      cv.dl->AddRectFilled(ImVec2(hp0.x + padL, yOpen), ImVec2(hp0.x + padL + pw, std::max(yOpen + cv.d(2.0f), yClose)),
                           theme::withAlpha(C.mod, C.dark ? 0.14f : 0.16f));
    }

    // Build trace points (live ring buffer or deterministic preview)
    ImVec2 inPts[GateLiveHist::kCols], outPts[GateLiveHist::kCols], grPts[GateLiveHist::kCols];
    int stCol[GateLiveHist::kCols];
    for (int i = 0; i <= kSteps; ++i) {
      const int idx = useLive ? ((hist.head + 1 + i) % GateLiveHist::kCols) : i;
      const float iV = useLive ? hist.inDb[idx] : simIn[i];
      const float oV = useLive ? hist.outDb[idx] : simOut[i];
      const float gV = useLive ? hist.grDb[idx] : simGr[i];
      stCol[i] = useLive ? hist.state[idx] : simSt[i];
      const float px = xFor(i);
      inPts[i] = ImVec2(px, dbToY(iV));
      outPts[i] = ImVec2(px, dbToY(oV));
      const float gDrop = static_cast<float>(std::clamp(-gV / 72.0, 0.0, 1.0)) * ph;
      grPts[i] = ImVec2(px, hp0.y + padT + gDrop);
    }

    // Top-down Gain Attenuation Curtain (Rose)
    dusk::fillUnder(cv.dl, grPts, kSteps + 1, hp0.y + padT, colRose, C.dark ? 0.16f : 0.14f, 0.04f, hp0.y + padT + ph);
    cv.dl->AddPolyline(grPts, kSteps + 1, theme::withAlpha(colRose, 0.88f), 0, cv.d(1.35f));

    // Input envelope silhouette (dim slate)
    dusk::fillUnder(cv.dl, inPts, kSteps + 1, hp0.y + padT + ph, C.textDim, C.dark ? 0.15f : 0.12f, 0.02f, hp0.y + padT);
    cv.dl->AddPolyline(inPts, kSteps + 1, theme::withAlpha(C.textDim, 0.58f), 0, cv.d(1.0f));

    // Gated output envelope (luminous lime)
    dusk::fillUnder(cv.dl, outPts, kSteps + 1, hp0.y + padT + ph, C.led, C.dark ? 0.24f : 0.20f, 0.02f, hp0.y + padT);
    dusk::glowPoly(cv.dl, outPts, kSteps + 1, C.led, cv.d(1.55f), C.dark);

    // Threshold Open (amber) & Close (cyan dashed) lines
    cv.dl->AddLine(ImVec2(hp0.x + padL, yOpen), ImVec2(hp0.x + padL + pw, yOpen), C.hot, cv.d(1.4f));
    if (hystDb > 0.05) {
      dusk::dashedLine(cv.dl, ImVec2(hp0.x + padL, yClose), ImVec2(hp0.x + padL + pw, yClose), C.mod, cv.d(3.5f), cv.d(2.5f), cv.d(1.15f));
    }

    // Top state ribbon (OPEN = lime, HOLD = amber, CLOSED = recessed field)
    const float ribY0 = hp0.y + padT - cv.d(6.5f), ribY1 = hp0.y + padT - cv.d(3.0f);
    const float segW = pw / static_cast<float>(kSteps) + 0.6f;
    for (int i = 0; i < kSteps; ++i) {
      const ImU32 sc = stCol[i] == 2 ? theme::withAlpha(duck ? colRose : C.led, 0.90f)
                       : stCol[i] == 1 ? theme::withAlpha(C.hot, 0.90f)
                                       : theme::withAlpha(C.fieldBorder, 0.70f);
      cv.dl->AddRectFilled(ImVec2(xFor(i), ribY0), ImVec2(xFor(i) + segW, ribY1), sc);
    }

    // Pill-backed OPEN & CLOSE threshold badges on left open zone (dynamically sized, zero overlap)
    {
      const float pillFs = cv.font(9.0f);
      ImGui::PushFont(app().fontMonoBold, pillFs);
      char openBuf[24];
      std::snprintf(openBuf, sizeof openBuf, "OPEN %.1f", threshDb);
      const ImVec2 osz = ui::TextSizeExact(openBuf);
      const float pH = osz.y + cv.d(4.0f);
      const float oW = osz.x + cv.d(8.0f);
      float oy0 = std::clamp(yOpen - pH - cv.d(2.0f), hp0.y + padT + cv.d(2.0f), hp0.y + padT + ph - pH * 2.0f - cv.d(4.0f));
      const float px0 = hp0.x + padL + cv.d(4.0f);
      cv.dl->AddRectFilled(ImVec2(px0, oy0), ImVec2(px0 + oW, oy0 + pH), theme::withAlpha(C.wellBg, 0.90f), cv.d(2.0f));
      cv.dl->AddRect(ImVec2(px0, oy0), ImVec2(px0 + oW, oy0 + pH), theme::withAlpha(C.hot, 0.65f), cv.d(2.0f), 0, 1.0f);
      cv.dl->AddText(ImVec2(px0 + cv.d(4.0f), oy0 + cv.d(2.0f)), C.hot, openBuf);

      if (hystDb > 0.05) {
        char closeBuf[24];
        std::snprintf(closeBuf, sizeof closeBuf, "CLOSE %.1f", closeDb);
        const ImVec2 csz = ui::TextSizeExact(closeBuf);
        const float cW = csz.x + cv.d(8.0f);
        float cy0 = std::max(oy0 + pH + cv.d(2.5f), yClose + cv.d(2.5f));
        cy0 = std::min(cy0, hp0.y + padT + ph - pH - cv.d(2.0f));
        cv.dl->AddRectFilled(ImVec2(px0, cy0), ImVec2(px0 + cW, cy0 + pH), theme::withAlpha(C.wellBg, 0.90f), cv.d(2.0f));
        cv.dl->AddRect(ImVec2(px0, cy0), ImVec2(px0 + cW, cy0 + pH), theme::withAlpha(C.mod, 0.65f), cv.d(2.0f), 0, 1.0f);
        cv.dl->AddText(ImVec2(px0 + cv.d(4.0f), cy0 + cv.d(2.0f)), C.mod, closeBuf);
      }
      ImGui::PopFont();
    }

    // Header & footer captions inside well (auto-measured to prevent collision at 75% zoom)
    {
      const float hFs = cv.font(9.0f);
      char rightBuf[48];
      std::snprintf(rightBuf, sizeof rightBuf, "HYST %.1f dB \xC2\xB7 FLOOR %.0f dB", hystDb, rangeDb);
      ImGui::PushFont(app().fontMono, hFs);
      const ImVec2 rsz = ui::TextSizeExact(rightBuf);
      const float rx = hp0.x + padL + pw - rsz.x;
      cv.dl->AddText(ImVec2(rx, hp0.y + cv.d(4.0f)), C.mod, rightBuf);
      ImGui::PopFont();

      ImGui::PushFont(app().fontMonoBold, hFs);
      const char* leftLong = hist.frozen ? "GATE ENVELOPE \xC2\xB7 FROZEN" : !useLive ? "GATE PREVIEW \xC2\xB7 TEST BURSTS (NO AUDIO)" : "SCROLLING GATE ENVELOPE \xC2\xB7 OPEN / HOLD / CLOSED";
      const char* leftShort = hist.frozen ? "GATE ENVELOPE \xC2\xB7 FROZEN" : !useLive ? "GATE PREVIEW \xC2\xB7 TEST BURSTS" : "GATE ENVELOPE \xC2\xB7 OPEN / HOLD / CLOSED";
      const float availL = rx - (hp0.x + padL + cv.d(8.0f));
      const char* chosen = ui::TextSizeExact(leftLong).x <= availL ? leftLong : leftShort;
      theme::textEllipsis(cv.dl, ImGui::GetFont(), hFs, ImVec2(hp0.x + padL + cv.d(2.0f), hp0.y + cv.d(4.0f)),
                          std::max(cv.d(40.0f), availL), hist.frozen ? C.hot : C.textFaint, chosen);
      ImGui::PopFont();

      const float fFs = cv.font(9.0f);
      ImGui::PushFont(app().fontMono, fFs);
      const float fy = hp1.y - cv.d(13.0f);
      const char* rFoot = "GAIN REDUCTION";
      const ImVec2 rfs = ui::TextSizeExact(rFoot);
      cv.dl->AddText(ImVec2(hp0.x + padL + pw - rfs.x, fy), colRose, rFoot);
      const char* lFoot = useLive ? "LIVE INPUT \xC2\xB7 OUTPUT" : "INPUT \xC2\xB7 OUTPUT";
      theme::textEllipsis(cv.dl, ImGui::GetFont(), fFs, ImVec2(hp0.x + padL, fy),
                          std::max(cv.d(40.0f), hp0.x + padL + pw - rfs.x - hp0.x - padL - cv.d(8.0f)), C.textDim, lFoot);
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();

    // A relative vertical drag moves Threshold (no jump on click); a plain click freezes the live trace.
    dusk::graphDrag(a, t, "##gt_hist", hp0, ImVec2(hp0.x + hw, hp0.y + hh), -1, GtThreshold,
                    "Gate history: drag up or down to move the threshold, click to freeze the live trace");
    if (ImGui::IsItemDeactivated() && ImGui::GetIO().MouseDragMaxDistanceSqr[0] < 9.0f && useLive) hist.frozen = !hist.frozen;
  }

  // Right Card: Hysteresis Transfer Loop + Vertical IN/GR Meters
  dusk::card(cv, 524, 46, 264, 228);
  {
    const auto twell = dusk::well(cv, 534, 56, 208, 208);
    const ImVec2 tp0 = twell.first, tp1 = twell.second;
    const float tw = tp1.x - tp0.x, th = tp1.y - tp0.y;
    const float padL = cv.d(28.0f), padR = cv.d(10.0f), padT = cv.d(20.0f), padB = cv.d(17.0f);
    const float pw = std::max(1.0f, tw - padL - padR), ph = std::max(1.0f, th - padT - padB);
    auto xOf = [&](double db) { return tp0.x + padL + static_cast<float>(std::clamp((db + 80.0) / 80.0, 0.0, 1.0)) * pw; };
    auto yOf = [&](double db) { return tp0.y + padT + (1.0f - static_cast<float>(std::clamp((db + 80.0) / 80.0, 0.0, 1.0))) * ph; };

    cv.dl->PushClipRect(tp0, tp1, true);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int db : {-60, -40, -20, 0}) {
      const float gx = xOf(db), gy = yOf(db);
      dusk::dashedLine(cv.dl, ImVec2(gx, tp0.y + padT), ImVec2(gx, tp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.5f));
      dusk::dashedLine(cv.dl, ImVec2(tp0.x + padL, gy), ImVec2(tp0.x + padL + pw, gy), C.gridSub, cv.d(2.0f), cv.d(3.5f));
      char dbBuf[12];
      std::snprintf(dbBuf, sizeof dbBuf, "%d", db);
      const ImVec2 ts = ui::TextSizeExact(dbBuf);
      cv.dl->AddText(ImVec2(tp0.x + padL - cv.d(3.0f) - ts.x, gy - ts.y * 0.5f), C.textFaint, dbBuf);
      cv.dl->AddText(ImVec2(gx - ts.x * 0.5f, tp1.y - ts.y - cv.d(2.0f)), C.textFaint, dbBuf);
    }
    ImGui::PopFont();

    // 1:1 unity reference
    dusk::dashedLine(cv.dl, ImVec2(xOf(-80.0), yOf(-80.0)), ImVec2(xOf(0.0), yOf(0.0)), C.gridLine, cv.d(3.0f), cv.d(3.0f));

    const float xO = xOf(threshDb), xC = xOf(closeDb);
    const double yO_loDb = std::max(-80.0, threshDb + rangeDb);
    const double yC_loDb = std::max(-80.0, closeDb + rangeDb);
    const float yO_hi = yOf(threshDb), yO_lo = yOf(yO_loDb);
    const float yC_hi = yOf(closeDb), yC_lo = yOf(yC_loDb);
    const double floorKneeX = std::clamp(-80.0 - rangeDb, -80.0, 0.0);

    // Shaded hysteresis deadband polygon
    if (hystDb > 0.05) {
      ImVec2 poly[4] = {ImVec2(xC, yC_lo), ImVec2(xO, yO_lo), ImVec2(xO, yO_hi), ImVec2(xC, yC_hi)};
      cv.dl->AddConvexPolyFilled(poly, 4, theme::withAlpha(C.mod, C.dark ? 0.16f : 0.18f));
    }

    if (!duck) {
      // Normal Gate: rising OPEN path (amber)
      ImVec2 risePts[5];
      int rn = 0;
      risePts[rn++] = ImVec2(xOf(-80.0), yOf(-80.0));
      if (floorKneeX < threshDb && floorKneeX > -80.0) risePts[rn++] = ImVec2(xOf(floorKneeX), yOf(-80.0));
      risePts[rn++] = ImVec2(xO, yO_lo);
      risePts[rn++] = ImVec2(xO, yO_hi);
      risePts[rn++] = ImVec2(xOf(0.0), yOf(0.0));
      dusk::glowPoly(cv.dl, risePts, rn, C.hot, cv.d(1.65f), C.dark);

      // Falling CLOSE branch (cyan dashed)
      if (hystDb > 0.05) {
        dusk::dashedLine(cv.dl, ImVec2(xO, yO_hi), ImVec2(xC, yC_hi), C.mod, cv.d(3.5f), cv.d(2.0f), cv.d(1.5f));
        dusk::dashedLine(cv.dl, ImVec2(xC, yC_hi), ImVec2(xC, yC_lo), C.mod, cv.d(3.5f), cv.d(2.0f), cv.d(1.5f));
      }
    } else {
      // Duck (Inverse): 1:1 below threshold, drops by Range above threshold
      ImVec2 duckPts[4] = {ImVec2(xOf(-80.0), yOf(-80.0)), ImVec2(xO, yO_hi), ImVec2(xO, yO_lo), ImVec2(xOf(0.0), yOf(std::max(-80.0, rangeDb)))};
      dusk::glowPoly(cv.dl, duckPts, 4, colRose, cv.d(1.65f), C.dark);
      if (hystDb > 0.05) {
        dusk::dashedLine(cv.dl, ImVec2(xO, yO_lo), ImVec2(xC, yC_lo), C.mod, cv.d(3.5f), cv.d(2.0f), cv.d(1.5f));
        dusk::dashedLine(cv.dl, ImVec2(xC, yC_lo), ImVec2(xC, yC_hi), C.mod, cv.d(3.5f), cv.d(2.0f), cv.d(1.5f));
      }
    }

    // Operating point dot + corner nodes
    const double opInDb = useLive ? std::clamp(static_cast<double>(liveIn), -80.0, 0.0) : std::clamp(std::max(threshDb + 12.0, -16.0), -76.0, -4.0);
    const double opOutDb = duck ? (gateIsOpen ? std::max(-80.0, opInDb + rangeDb) : opInDb) : (gateIsOpen ? opInDb : std::max(-80.0, opInDb + rangeDb));
    dusk::glowDot(cv.dl, ImVec2(xOf(opInDb), yOf(opOutDb)), cv.d(3.2f), duck ? colRose : C.led, C.dark);
    dusk::glowDot(cv.dl, ImVec2(xO, yO_hi), cv.d(2.6f), duck ? colRose : C.hot, C.dark);
    if (hystDb > 0.05) dusk::glowDot(cv.dl, ImVec2(xC, yC_hi), cv.d(2.5f), C.mod, C.dark);

    // Directional labels (↑ OPEN / CLOSE ↓) placed cleanly inside plot bounds
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    const float midStepY = (yO_lo + yO_hi) * 0.5f;
    if (std::fabs(yO_lo - yO_hi) > cv.d(14.0f)) {
      const char* openDir = duck ? "\xE2\x86\x93 DUCK" : "\xE2\x86\x91 OPEN";
      const ImVec2 os = ui::TextSizeExact(openDir);
      const float ox = (xO + cv.d(4.0f) + os.x < tp0.x + padL + pw) ? (xO + cv.d(4.0f)) : (xO - cv.d(4.0f) - os.x);
      cv.dl->AddText(ImVec2(ox, midStepY - os.y * 0.5f), duck ? colRose : C.hot, openDir);
    }
    if (hystDb > 1.0 && std::fabs(yC_lo - yC_hi) > cv.d(14.0f)) {
      const char* closeDir = duck ? "REL \xE2\x86\x91" : "CLOSE \xE2\x86\x93";
      const ImVec2 cs = ui::TextSizeExact(closeDir);
      const float cxL = std::max(tp0.x + padL + cv.d(2.0f), xC - cv.d(4.0f) - cs.x);
      cv.dl->AddText(ImVec2(cxL, (yC_lo + yC_hi) * 0.5f - cs.y * 0.5f), C.mod, closeDir);
    }
    ImGui::PopFont();

    // Well top headers
    {
      const float hFs = cv.font(9.0f);
      const char* stLbl = duck ? "DUCK" : (gateIsOpen ? "OPEN" : "CLOSED");
      const ImU32 stCol = duck ? colRose : (gateIsOpen ? C.led : C.textDim);
      ImGui::PushFont(app().fontMonoBold, hFs);
      const ImVec2 rs = ui::TextSizeExact(stLbl);
      const float rx = tp1.x - padR - rs.x;
      cv.dl->AddText(ImVec2(rx, tp0.y + cv.d(4.0f)), stCol, stLbl);
      theme::textEllipsis(cv.dl, ImGui::GetFont(), hFs, ImVec2(tp0.x + padL + cv.d(2.0f), tp0.y + cv.d(4.0f)),
                          std::max(cv.d(40.0f), rx - tp0.x - padL - cv.d(6.0f)), C.textFaint, "HYSTERESIS TRANSFER");
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();

    dusk::graphDrag(a, t, "##gt_xfer", tp0, ImVec2(tp0.x + tw, tp0.y + th), GtThreshold, -1,
                    "Transfer curve: drag sideways to move the threshold");

    // Vertical IN & GR meters beside transfer plot
    dusk::meterBar(cv, 750, 56, 11, 186, dispInDb, false, 80.0f);
    // Amber threshold tick across IN meter
    {
      const float fracT = static_cast<float>(std::clamp((threshDb + 80.0) / 80.0, 0.0, 1.0));
      const float ty = cv.p(0, 56 + 186 * (1.0f - fracT)).y;
      cv.dl->AddLine(ImVec2(cv.p(748, 0).x, ty), ImVec2(cv.p(763, 0).x, ty), C.hot, cv.d(1.6f));
    }
    dusk::meterBar(cv, 766, 56, 11, 186, dispGrDb, true, 48.0f);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(745, 246), cv.p(766, 264), C.textDim, "IN");
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(761, 246), cv.p(782, 264), colRose, "GR");
    ImGui::PopFont();
  }

  // ---- Row 2: 3 Signal-Stage Dusk Grid Cards (y=282..550, h=268)
  // Card 1: THRESHOLD & HYSTERESIS (x=12, w=254)
  dusk::card(cv, 12, 282, 254, 268);
  dusk::cardStripe(cv, 12, 282, 254, C.hot);
  {
    char thrCap[24];
    std::snprintf(thrCap, sizeof thrCap, "%s %.1f", duck ? "DUCK" : "OPEN", threshDb);
    dusk::caption(cv, 22, 293, 234, "THRESHOLD & HYSTERESIS", thrCap, duck ? colRose : C.hot);
  }
  dusk::knob(a, t, cv, GtThreshold, 78, 316, 46, "Threshold", 98, C.hot, true, gtFmtDb);
  dusk::knob(a, t, cv, GtHysteresis, 196, 322, 36, "Hysteresis", 92, C.mod, false, gtFmtDb);
  dusk::knob(a, t, cv, GtRange, 78, 404, 36, "Range", 92, colRose, false, gtFmtDb);
  ImGui::PushID("gt_card_duck");
  {
    const Song& s = a.doc.song();
    const ParamId pid = t.pid(GtFlip);
    const auto desc = describeParam(s, pid);
    const ImVec2 p0 = cv.p(138, 414), p1 = cv.p(138 + 116, 414 + 26);
    const auto& P = theme::pal();
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##gt_duck", cv.sz(116, 26))) pui::setParamValue(a, t, GtFlip, duck ? 0.0 : 1.0);
    const bool hov = ImGui::IsItemHovered();
    pui::devItemHere(pid);
    pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
    const float r = cv.d(3.0f);
    if (duck) {
      dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, colRose, C.dark ? 0.22f : 0.16f),
                      theme::mix(P.surface900, colRose, C.dark ? 0.14f : 0.10f), r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(colRose, C.dark ? 0.70f : 0.82f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), colRose, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, C.raisedBorder, r, 0, 1.0f);
    }
    const ImVec2 lc(p0.x + cv.d(10.0f), (p0.y + p1.y) * 0.5f);
    const float lr = cv.d(3.0f);
    if (duck) {
      if (C.dark) cv.dl->AddCircleFilled(lc, lr * 2.0f, theme::withAlpha(colRose, 0.25f), 14);
      cv.dl->AddCircleFilled(lc, lr, colRose, 14);
    } else {
      cv.dl->AddCircleFilled(lc, lr, C.fieldBg, 14);
      cv.dl->AddCircle(lc, lr, C.textFaint, 14, 1.0f);
    }
    const float fsz = cv.font(9.8f);
    ImGui::PushFont(duck ? app().fontBold : nullptr, fsz);
    const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - (duck ? cv.d(1.5f) : 0.0f));
    cv.dl->PushClipRect(ImVec2(p0.x + cv.d(17.0f), p0.y), ImVec2(p1.x - cv.d(4.0f), p1.y), true);
    cv.dl->AddText(ImVec2(p0.x + cv.d(18.0f), ty), duck ? C.textHi : hov ? C.text : C.textDim, "Duck (Inverse)");
    cv.dl->PopClipRect();
    ImGui::PopFont();
    if (hov && desc) a.setHint(desc->name + ": " + (duck ? "on" : "off") + "   (click to switch)");
  }
  ImGui::PopID();
  {
    char ocBuf[32], flBuf[32];
    std::snprintf(ocBuf, sizeof ocBuf, "%.1f / %.1f dB", threshDb, closeDb);
    std::snprintf(flBuf, sizeof flBuf, "Atten %.1f dB", rangeDb);
    const float thrN = static_cast<float>((threshDb + 80.0) / 80.0);
    const float rngAttN = static_cast<float>(-rangeDb / 80.0);
    dusk::readoutSpan(cv, 22, 482, 234, 24, "Open / Close", ocBuf, 0.0f, thrN, C.hot, C.hot);
    dusk::readoutSpan(cv, 22, 512, 234, 24, "Gate Floor", flBuf, 0.0f, rngAttN, colRose, colRose);
  }

  // Card 2: ENVELOPE & LOOK-AHEAD (x=274, w=276)
  dusk::card(cv, 274, 282, 276, 268);
  dusk::cardStripe(cv, 274, 282, 276, colViolet);
  {
    char envCap[32];
    std::snprintf(envCap, sizeof envCap, "AHR + %.1f ms LA", lookMs);
    dusk::caption(cv, 284, 293, 256, "ENVELOPE & LOOK-AHEAD", envCap, colViolet);
  }
  {
    const auto awell = dusk::well(cv, 284, 310, 256, 78);
    const ImVec2 ap0 = awell.first, ap1 = awell.second;
    const float aw = ap1.x - ap0.x, ah = ap1.y - ap0.y;
    const float padL = cv.d(8.0f), padR = cv.d(8.0f), padT = cv.d(17.0f), padB = cv.d(14.0f);
    const float pw = std::max(1.0f, aw - padL - padR), ph = std::max(1.0f, ah - padT - padB);
    const float yb = ap0.y + padT + ph, yt = ap0.y + padT + cv.d(2.0f);

    const float laN = static_cast<float>(lookMs / 5.0);
    const float attN = static_cast<float>(std::log(attackS / 0.0001) / std::log(0.1 / 0.0001));
    const float holdN = static_cast<float>(std::log(holdS / 0.001) / std::log(1.0 / 0.001));
    const float relN = static_cast<float>(std::log(releaseS / 0.005) / std::log(2.0 / 0.005));

    const float wPre = pw * (0.04f + 0.11f * laN);
    const float wAtt = pw * (0.06f + 0.14f * attN);
    const float wHold = pw * (0.14f + 0.22f * holdN);
    const float wRel = pw * (0.16f + 0.24f * relN);
    const float xPre = ap0.x + padL + pw * 0.06f;
    const float xTrig = xPre + wPre;
    const float xAtt = xTrig + wAtt;
    const float xHold = std::min(ap0.x + padL + pw * 0.68f, xAtt + wHold);
    const float xRel = std::min(ap0.x + padL + pw * 0.96f, xHold + wRel);

    cv.dl->PushClipRect(ap0, ap1, true);
    if (lookMs > 0.05) {
      cv.dl->AddRectFilled(ImVec2(xPre, ap0.y + padT), ImVec2(xTrig, yb), theme::withAlpha(colViolet, C.dark ? 0.18f : 0.16f));
      dusk::dashedLine(cv.dl, ImVec2(xTrig, ap0.y + padT), ImVec2(xTrig, yb), colViolet, cv.d(2.0f), cv.d(2.0f), cv.d(1.0f));
    }
    ImVec2 envPts[8] = {
        ImVec2(ap0.x + padL, yb),
        ImVec2(lookMs > 0.05 ? xPre : xTrig, yb),
        ImVec2(xAtt, yt),
        ImVec2(xHold, yt),
        ImVec2(xHold + (xRel - xHold) * 0.35f, yt + (yb - yt) * 0.48f),
        ImVec2(xHold + (xRel - xHold) * 0.70f, yt + (yb - yt) * 0.82f),
        ImVec2(xRel, yb),
        ImVec2(ap0.x + padL + pw, yb),
    };
    dusk::fillUnder(cv.dl, envPts, 8, yb, C.hot, C.dark ? 0.25f : 0.18f, 0.0f, yt);
    dusk::glowPoly(cv.dl, envPts, 8, C.hot, cv.d(1.5f), C.dark);
    dusk::glowDot(cv.dl, ImVec2(xAtt, yt), cv.d(2.2f), C.hot, C.dark);
    dusk::glowDot(cv.dl, ImVec2(xHold, yt), cv.d(2.2f), C.led, C.dark);

    // Top captions
    {
      const float tFs = cv.font(9.0f);
      char arBuf[32];
      std::snprintf(arBuf, sizeof arBuf, "%.1f ms LA \xC2\xB7 %s H", lookMs, gtFmtMsShort(holdS).c_str());
      ImGui::PushFont(app().fontMono, tFs);
      const ImVec2 rs = ui::TextSizeExact(arBuf);
      const float rx = ap1.x - padR - rs.x;
      cv.dl->AddText(ImVec2(rx, ap0.y + cv.d(3.5f)), colViolet, arBuf);
      ImGui::PopFont();
      ImGui::PushFont(app().fontMonoBold, tFs);
      theme::textEllipsis(cv.dl, ImGui::GetFont(), tFs, ImVec2(ap0.x + padL, ap0.y + cv.d(3.5f)),
                          std::max(cv.d(40.0f), rx - ap0.x - padL - cv.d(6.0f)), C.textFaint, "LOOK-AHEAD \xC2\xB7 AHR");
      ImGui::PopFont();
    }
    // Bottom phase annotations (non-overlapping)
    {
      const float bFs = cv.font(9.0f);
      ImGui::PushFont(app().fontMono, bFs);
      const float by = ap1.y - cv.d(11.5f);
      float minX = ap0.x + padL;
      if (lookMs > 0.05) {
        const ImVec2 ls = ui::TextSizeExact("LA");
        const float lx = std::max(minX, (xPre + xTrig) * 0.5f - ls.x * 0.5f);
        cv.dl->AddText(ImVec2(lx, by), colViolet, "LA");
        minX = lx + ls.x + cv.d(6.0f);
      }
      char hBuf[24], rBuf[24];
      std::snprintf(hBuf, sizeof hBuf, "HOLD %s", gtFmtMsShort(holdS).c_str());
      std::snprintf(rBuf, sizeof rBuf, "REL %s", gtFmtMsShort(releaseS).c_str());
      const ImVec2 hs = ui::TextSizeExact(hBuf), rs = ui::TextSizeExact(rBuf);
      const float rx = std::min(ap1.x - padR - rs.x, std::max(minX + hs.x + cv.d(8.0f), (xHold + xRel) * 0.5f - rs.x * 0.5f));
      const float hx = std::clamp((xAtt + xHold) * 0.5f - hs.x * 0.5f, minX, std::max(minX, rx - hs.x - cv.d(6.0f)));
      if (hx + hs.x + cv.d(4.0f) <= rx) cv.dl->AddText(ImVec2(hx, by), C.led, hBuf);
      cv.dl->AddText(ImVec2(rx, by), C.hot, rBuf);
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();
  }
  dusk::knob(a, t, cv, GtAttack, 344, 400, 34, "Attack", 96, C.hot, true, gtFmtSec);
  dusk::knob(a, t, cv, GtHold, 480, 400, 34, "Hold", 96, C.led, false, gtFmtSec);
  dusk::knob(a, t, cv, GtRelease, 344, 474, 34, "Release", 96, C.hot, false, gtFmtSec);
  dusk::knob(a, t, cv, GtLookahead, 480, 474, 34, "Look-Ahead", 96, colViolet, false, gtFmtLookMs);

  // Card 3: SIDECHAIN KEY FILTER (x=558, w=230)
  dusk::card(cv, 558, 282, 230, 268);
  dusk::cardStripe(cv, 558, 282, 230, C.mod);
  dusk::caption(cv, 568, 293, 210, "SIDECHAIN KEY FILTER", "12 dB/OCT", C.mod);
  {
    const auto kwell = dusk::well(cv, 568, 310, 210, 108);
    const ImVec2 kp0 = kwell.first, kp1 = kwell.second;
    const float kw = kp1.x - kp0.x, kh = kp1.y - kp0.y;
    const float padL = cv.d(26.0f), padR = cv.d(8.0f), padT = cv.d(18.0f), padB = cv.d(15.0f);
    const float pw = std::max(1.0f, kw - padL - padR), ph = std::max(1.0f, kh - padT - padB);
    constexpr double kFMin = 20.0, kFMax = 20000.0;
    const double logSpan = std::log10(kFMax / kFMin);
    auto fToX = [&](double f) {
      return kp0.x + padL + static_cast<float>(std::clamp(std::log10(std::clamp(f, kFMin, kFMax) / kFMin) / logSpan, 0.0, 1.0)) * pw;
    };
    const float y0db = kp0.y + padT + ph * 0.16f;
    auto dbToY = [&](double db) {
      return std::clamp(y0db - static_cast<float>(db) * (ph * 0.80f / 24.0f), kp0.y + padT + 1.0f, kp0.y + padT + ph - 1.0f);
    };

    const bool useHp = keyHp > 20.5, useLp = keyLp < 19900.0;
    const float xHp = fToX(keyHp), xLp = fToX(keyLp);

    cv.dl->PushClipRect(kp0, kp1, true);
    if (useHp)
      cv.dl->AddRectFilled(ImVec2(kp0.x + padL, kp0.y + padT), ImVec2(xHp, kp0.y + padT + ph), theme::withAlpha(colRose, C.dark ? 0.09f : 0.11f));
    if (useLp)
      cv.dl->AddRectFilled(ImVec2(xLp, kp0.y + padT), ImVec2(kp0.x + padL + pw, kp0.y + padT + ph), theme::withAlpha(colRose, C.dark ? 0.09f : 0.11f));

    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const double fTicks[5] = {60.0, 200.0, 1000.0, 4000.0, 14000.0};
    const char* fLbls[5] = {"60", "200", "1k", "4k", "14k"};
    for (int k = 0; k < 5; ++k) {
      const float gx = fToX(fTicks[k]);
      dusk::dashedLine(cv.dl, ImVec2(gx, kp0.y + padT), ImVec2(gx, kp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.5f));
      const ImVec2 ts = ui::TextSizeExact(fLbls[k]);
      cv.dl->AddText(ImVec2(gx - ts.x * 0.5f, kp1.y - ts.y - cv.d(1.5f)), C.textFaint, fLbls[k]);
    }
    for (int db : {0, -12, -24}) {
      const float gy = dbToY(db);
      dusk::dashedLine(cv.dl, ImVec2(kp0.x + padL, gy), ImVec2(kp0.x + padL + pw, gy), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.5f));
      char dbBuf[12];
      std::snprintf(dbBuf, sizeof dbBuf, "%d", db);
      const ImVec2 ts = ui::TextSizeExact(dbBuf);
      cv.dl->AddText(ImVec2(kp0.x + padL - cv.d(3.0f) - ts.x, gy - ts.y * 0.5f), C.textFaint, dbBuf);
    }
    ImGui::PopFont();

    // Exact 2nd-order Butterworth HP * LP magnitude (Effects3.cpp:74-75 Q=0.7071)
    constexpr int kN = 84;
    ImVec2 pts[kN + 1];
    for (int i = 0; i <= kN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kN);
      const double f = kFMin * std::pow(kFMax / kFMin, u);
      const double rH = f / keyHp, rL = f / keyLp;
      const double mHp = useHp ? (rH * rH) / std::sqrt((1.0 - rH * rH) * (1.0 - rH * rH) + 2.0 * rH * rH) : 1.0;
      const double mLp = useLp ? 1.0 / std::sqrt((1.0 - rL * rL) * (1.0 - rL * rL) + 2.0 * rL * rL) : 1.0;
      const double db = std::max(-26.0, 20.0 * std::log10(std::max(1e-4, mHp * mLp)));
      pts[i] = ImVec2(kp0.x + padL + static_cast<float>(u) * pw, dbToY(db));
    }
    dusk::fillUnder(cv.dl, pts, kN + 1, kp0.y + padT + ph, C.mod, C.dark ? 0.25f : 0.20f, 0.0f, y0db);
    dusk::glowPoly(cv.dl, pts, kN + 1, C.mod, cv.d(1.55f), C.dark);
    if (useHp) dusk::glowDot(cv.dl, ImVec2(xHp, dbToY(-3.0)), cv.d(2.5f), C.mod, C.dark);
    if (useLp) dusk::glowDot(cv.dl, ImVec2(xLp, dbToY(-3.0)), cv.d(2.5f), C.mod, C.dark);

    // Top header inside Bode well
    {
      const float tFs = cv.font(9.0f);
      std::string bandStr = (!useHp && !useLp) ? "FULL BAND" : (gtFmtHz(keyHp) + " \xE2\x80\x93 " + gtFmtHz(keyLp));
      ImGui::PushFont(app().fontMono, tFs);
      const ImVec2 rs = ui::TextSizeExact(bandStr.c_str());
      const float rx = kp1.x - padR - rs.x;
      cv.dl->AddText(ImVec2(rx, kp0.y + cv.d(3.5f)), C.mod, bandStr.c_str());
      ImGui::PopFont();
      ImGui::PushFont(app().fontMonoBold, tFs);
      theme::textEllipsis(cv.dl, ImGui::GetFont(), tFs, ImVec2(kp0.x + padL + cv.d(1.0f), kp0.y + cv.d(3.5f)),
                          std::max(cv.d(36.0f), rx - kp0.x - padL - cv.d(5.0f)), C.textFaint, "KEY PASSBAND");
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();

    // Interactive drag sweeps closer corner (Key HPF or Key LPF)
    ImGui::SetCursorScreenPos(kp0);
    ImGui::InvisibleButton("##gt_keybode", ImVec2(kw, kh));
    static int keyDrag = -1;
    if (ImGui::IsItemActivated()) {
      const float mx = ImGui::GetIO().MousePos.x;
      keyDrag = (std::fabs(mx - xHp) <= std::fabs(mx - xLp)) ? 0 : 1;
    }
    if (ImGui::IsItemActive() && keyDrag >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.5f)) {
      const double u = std::clamp(static_cast<double>((ImGui::GetIO().MousePos.x - (kp0.x + padL)) / pw), 0.0, 1.0);
      const double hz = kFMin * std::pow(kFMax / kFMin, u);
      if (keyDrag == 0) a.doc.setParam(t.pid(GtKeyHpf), std::clamp(hz, 20.0, 2000.0), true);
      else a.doc.setParam(t.pid(GtKeyLpf), std::clamp(hz, 200.0, 20000.0), true);
    }
    if (ImGui::IsItemDeactivated()) {
      a.doc.endGesture();
      keyDrag = -1;
    }
    if (ImGui::IsItemHovered()) a.setHint("Sidechain key bandpass (12 dB/oct Butterworth) \xC2\xB7 drag near HPF or LPF corner to sweep");
  }
  dusk::knob(a, t, cv, GtKeyHpf, 622, 430, 36, "Key HPF", 94, C.mod, false, gtFmtHz);
  dusk::knob(a, t, cv, GtKeyLpf, 724, 430, 36, "Key LPF", 94, C.mod, false, gtFmtHz);
  {
    const std::string detTxt = (keyHp <= 20.5 && keyLp >= 19900.0) ? "Full Band" : (gtFmtHz(keyHp) + " \xE2\x80\x93 " + gtFmtHz(keyLp));
    const float uHp = static_cast<float>(std::log10(keyHp / 20.0) / 3.0);
    const float uLp = static_cast<float>(std::log10(keyLp / 20.0) / 3.0);
    dusk::readoutSpan(cv, 568, 512, 210, 24, "Key Detector", detTxt.c_str(), uHp, std::max(uHp + 0.02f, uLp), C.mod, C.mod);
  }

  dusk::end(cv);
}

// ================================================================ Distortion (K-401 Option B: Dusk Grid Visual-First)
// 700 x 422 Dusk Grid Shaper Lab preserving all 13 parameters:
//   Top bar: Oversampling pills (1x | 2x | 4x | 8x) + output meter
//   Mode bar: 8 illuminated Mode pills (Soft | Hard | Fold | Tube | Fast A | Fast B | Drive | Rect)
//   3-panel live visualiser: Shaper Curve | Harmonic Wave (IN vs OUT) | Pre-Emphasis & Tone EQ
//   Bottom 3 cards: PRE-EMPHASIS, DRIVE STAGE (hero Drive knob), TONE & OUTPUT
void editorDistFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  const dusk::Canvas cv = b2ed::begin(t, width, 700.0f, 422.0f, 34);
  const auto& C = cv.c;
  const double sr = a.engine.sampleRate();

  // ---- Top Oversampling Strip (y=8, h=28)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) dusk::card(cv, 10, 8, 680, 28);
  if (b2ed::items(t)) {
    dusk::caption(cv, 424, 17, 84, "OVERSAMPLING");
    static const char* kOs[4] = {"1x", "2x", "4x", "8x"};
    dusk::segSwitch(a, t, cv, DstOversample, 518, 11, 144, 22, kOs, 4, 10.0f);
    dusk::meterBar(cv, 670, 12, 10, 20, dusk::tapPeakDb(t.tap(a)), false, 48.0f);
  }
  if (b2ed::inStrip()) return;

  // ---- 8-Mode Illuminated Strip (y=42, h=24)
  static const char* kModes[8] = {"Soft", "Hard", "Fold", "Tube", "Fast A", "Fast B", "Drive", "Rect"};
  static const char* kModeCaps[8] = {"SOFT", "HARD", "FOLD", "TUBE", "FAST A", "FAST B", "DRIVE", "RECT"};
  dusk::segSwitch(a, t, cv, DstMode, 10, 42, 680, 24, kModes, 8, 10.0f);

  const int mode = std::clamp(ival(st, DstMode), 0, 7);
  const double thr = dsp::dbToGain(val(st, DstThreshold));
  const double mix = std::clamp(static_cast<double>(val(st, DstMix, 1.0f)), 0.0, 1.0);
  const bool softOut = bval(st, DstSoftOut);
  const double preHz = std::clamp(static_cast<double>(val(st, DstPreBand, 1000.0f)), 100.0, 8000.0);
  const double preAmt = val(st, DstPreAmount);
  const double toneHz = std::clamp(static_cast<double>(val(st, DstTone, 8000.0f)), 500.0, 20000.0);

  auto shaped = [&](double x) {
    double y = devview::distTransfer(st, x);
    if (softOut) y = std::tanh(y);
    return y;
  };

  // ---- 3-Panel Live Visualiser Row (y=74, h=162): Shaper Curve (186) | Harmonic Wave (214) | Pre-Emphasis & Tone (264)
  // Panel 1: SHAPER CURVE
  dusk::card(cv, 10, 74, 186, 162, true);
  dusk::caption(cv, 20, 83, 166, "SHAPER CURVE", kModeCaps[mode], C.hot);
  {
    auto [cp0, cp1] = dusk::well(cv, 20, 100, 166, 126);
    const float cw = cp1.x - cp0.x, ch = cp1.y - cp0.y;
    const float pad = cv.d(8.0f), midX = (cp0.x + cp1.x) * 0.5f, midY = (cp0.y + cp1.y) * 0.5f;
    const float halfW = (cw - pad * 2.0f) * 0.5f, halfH = (ch - pad * 2.0f) * 0.5f;
    dusk::dashedLine(cv.dl, ImVec2(midX, cp0.y + pad), ImVec2(midX, cp1.y - pad), C.gridSub, cv.d(2.0f), cv.d(3.5f));
    dusk::dashedLine(cv.dl, ImVec2(cp0.x + pad, midY), ImVec2(cp1.x - pad, midY), C.gridSub, cv.d(2.0f), cv.d(3.5f));
    dusk::dashedLine(cv.dl, ImVec2(cp0.x + pad, cp1.y - pad), ImVec2(cp1.x - pad, cp0.y + pad), C.gridLine, cv.d(3.0f), cv.d(3.0f));
    const float thrOff = static_cast<float>(std::clamp(thr / 1.15, 0.05, 1.0)) * halfH;
    dusk::dashedLine(cv.dl, ImVec2(cp0.x + pad, midY - thrOff), ImVec2(cp1.x - pad, midY - thrOff), theme::withAlpha(C.danger, 0.55f),
                     cv.d(2.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(cp0.x + pad, midY + thrOff), ImVec2(cp1.x - pad, midY + thrOff), theme::withAlpha(C.danger, 0.55f),
                     cv.d(2.0f), cv.d(3.0f));

    constexpr int N = 84;
    ImVec2 pts[N + 1];
    for (int i = 0; i <= N; ++i) {
      const double x = -1.0 + 2.0 * static_cast<double>(i) / static_cast<double>(N);
      const double y = std::clamp(shaped(x), -1.15, 1.15) / 1.15;
      pts[i] = ImVec2(midX + static_cast<float>(x) * halfW, midY - static_cast<float>(y) * halfH);
    }
    dusk::glowPoly(cv.dl, pts, N + 1, C.hot, cv.d(2.0f), C.dark);
  }

  // Panel 2: HARMONIC WAVE (IN vs OUT)
  dusk::card(cv, 204, 74, 214, 162);
  dusk::caption(cv, 214, 83, 194, "HARMONIC WAVE", "IN vs OUT");
  {
    auto [wp0, wp1] = dusk::well(cv, 214, 100, 194, 126);
    const float ww = wp1.x - wp0.x, wh = wp1.y - wp0.y;
    const float pad = cv.d(6.0f), midY = (wp0.y + wp1.y) * 0.5f, amp = wh * 0.39f;
    dusk::dashedLine(cv.dl, ImVec2(wp0.x + pad, midY), ImVec2(wp1.x - pad, midY), C.gridLine, cv.d(2.5f), cv.d(3.5f));
    constexpr int N = 84;
    ImVec2 rawPts[N + 1], wetPts[N + 1];
    for (int i = 0; i <= N; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(N);
      const double s = std::sin(u * 4.0 * dsp::kPi);
      const double w = s * (1.0 - mix) + std::clamp(shaped(s), -1.15, 1.15) / 1.15 * mix;
      const float px = wp0.x + pad + static_cast<float>(u) * (ww - pad * 2.0f);
      rawPts[i] = ImVec2(px, midY - static_cast<float>(s) * amp);
      wetPts[i] = ImVec2(px, midY - static_cast<float>(std::clamp(w, -1.05, 1.05)) * amp);
    }
    for (int i = 0; i < N; i += 2) cv.dl->AddLine(rawPts[i], rawPts[i + 1], theme::withAlpha(C.textDim, 0.55f), cv.d(1.1f));
    dusk::fillUnder(cv.dl, wetPts, N + 1, midY, C.hot, 0.25f, 0.0f, wp0.y + cv.d(6.0f));
    dusk::glowPoly(cv.dl, wetPts, N + 1, C.hot, cv.d(1.75f), C.dark);
  }

  // Panel 3: PRE-EMPHASIS & TONE EQ
  dusk::card(cv, 426, 74, 264, 162);
  {
    char eqBuf[32];
    auto fmtK = [](double hz, char* out, size_t n) {
      if (hz >= 1000.0) std::snprintf(out, n, "%.1fk", hz / 1000.0);
      else std::snprintf(out, n, "%.0f", hz);
    };
    char b0[12], b1[12];
    fmtK(preHz, b0, sizeof b0);
    fmtK(toneHz, b1, sizeof b1);
    std::snprintf(eqBuf, sizeof eqBuf, "%s / %s", b0, b1);
    dusk::caption(cv, 436, 83, 244, "PRE-EMPHASIS & TONE", eqBuf);
  }
  {
    const auto ewell = dusk::well(cv, 436, 100, 244, 126);
    const ImVec2 ep0 = ewell.first, ep1 = ewell.second;
    const float ew = ep1.x - ep0.x, eh = ep1.y - ep0.y;
    const float pad = cv.d(7.0f), y0db = ep0.y + eh * 0.54f;
    for (float u : {0.25f, 0.50f, 0.75f})
      dusk::dashedLine(cv.dl, ImVec2(ep0.x + ew * u, ep0.y + pad), ImVec2(ep0.x + ew * u, ep1.y - pad), C.gridSub, cv.d(2.0f), cv.d(3.5f));
    dusk::dashedLine(cv.dl, ImVec2(ep0.x + pad, y0db), ImVec2(ep1.x - pad, y0db), C.gridLine, cv.d(2.5f), cv.d(3.5f));

    dsp::Biquad preBq;
    preBq.set(dsp::Biquad::Peak, sr, preHz, 0.9, preAmt);
    const double lpA = std::exp(-2.0 * dsp::kPi * std::min(toneHz, sr * 0.48) / sr);
    auto dbToY = [&](double db) {
      return std::clamp(y0db - static_cast<float>(std::clamp(db, -22.0, 20.0)) * (eh * 0.42f / 18.0f), ep0.y + cv.d(5.0f), ep1.y - cv.d(5.0f));
    };
    constexpr int N = 84;
    ImVec2 prePts[N + 1], postPts[N + 1];
    for (int i = 0; i <= N; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(N);
      const double hz = 30.0 * std::pow(20000.0 / 30.0, u);
      const float px = ep0.x + pad + static_cast<float>(u) * (ew - pad * 2.0f);
      const double preDb = dsp::gainToDb(std::max(1e-4, preBq.magnitude(hz, sr)));
      prePts[i] = ImVec2(px, dbToY(preDb));
      const double w = 2.0 * dsp::kPi * hz / sr;
      const double re = 1.0 - lpA * std::cos(w), im = lpA * std::sin(w);
      const double lpMag = (1.0 - lpA) / std::max(1e-6, std::hypot(re, im));
      const double postDb = dsp::gainToDb(lpMag);  // the tone low-pass after the shaper (Color biases the shaper, it is no EQ)
      postPts[i] = ImVec2(px, dbToY(postDb));
    }
    dusk::fillUnder(cv.dl, postPts, N + 1, ep1.y - cv.d(3.0f), C.hot, 0.25f, 0.0f, ep0.y + cv.d(6.0f));
    dusk::glowPoly(cv.dl, prePts, N + 1, C.mod, cv.d(1.65f), C.dark);
    dusk::glowPoly(cv.dl, postPts, N + 1, C.hot, cv.d(1.70f), C.dark);

    const float preU = static_cast<float>(std::clamp(std::log(preHz / 30.0) / std::log(20000.0 / 30.0), 0.0, 1.0));
    const float toneU = static_cast<float>(std::clamp(std::log(toneHz / 30.0) / std::log(20000.0 / 30.0), 0.0, 1.0));
    const ImVec2 preDot(ep0.x + pad + preU * (ew - pad * 2.0f), dbToY(dsp::gainToDb(std::max(1e-4, preBq.magnitude(preHz, sr)))));
    const ImVec2 toneDot(ep0.x + pad + toneU * (ew - pad * 2.0f), dbToY(-3.0));
    cv.dl->AddCircleFilled(preDot, cv.d(3.4f), C.wellBg, 16);
    cv.dl->AddCircle(preDot, cv.d(3.4f), C.mod, 16, cv.d(1.6f));
    cv.dl->AddCircleFilled(toneDot, cv.d(3.4f), C.wellBg, 16);
    cv.dl->AddCircle(toneDot, cv.d(3.4f), C.hot, 16, cv.d(1.6f));
  }

  // ---- Bottom 3 Dusk Grid Cards (y=244, h=168): Pre-Emphasis (186) | Drive Stage (218) | Tone & Output (260)
  // Card 1: PRE-EMPHASIS
  dusk::card(cv, 10, 244, 186, 168);
  dusk::caption(cv, 20, 254, 166, "PRE-EMPHASIS");
  dusk::knob(a, t, cv, DstPreBand, 61, 278, 34, "Pre Band", 80, C.mod);
  dusk::knob(a, t, cv, DstPreAmount, 145, 278, 34, "Pre Amt", 80, C.mod);
  dusk::togglePill(a, t, cv, DstDcRemove, 20, 374, 166, 24, "Remove DC Offset", true, C.led);

  // Card 2: DRIVE STAGE
  dusk::card(cv, 204, 244, 218, 168);
  dusk::caption(cv, 214, 254, 198, "DRIVE STAGE");
  dusk::knob(a, t, cv, DstDrive, 268, 270, 44, "Drive", 98, C.hot, true);
  dusk::knob(a, t, cv, DstThreshold, 368, 278, 34, "Threshold", 86);
  dusk::togglePill(a, t, cv, DstExtreme, 214, 374, 198, 24, "x100 Extreme Drive", true, C.danger);

  // Card 3: TONE & OUTPUT
  dusk::card(cv, 430, 244, 260, 168);
  dusk::caption(cv, 440, 254, 240, "TONE & OUTPUT");
  dusk::knob(a, t, cv, DstTone, 469, 280, 28, "Tone", 58);
  dusk::knob(a, t, cv, DstColor, 529, 280, 28, "Color", 58);
  dusk::knob(a, t, cv, DstMix, 589, 280, 28, "Mix", 58, C.hot);
  dusk::knob(a, t, cv, DstOutput, 649, 280, 28, "Output", 58);
  dusk::togglePill(a, t, cv, DstSoftOut, 440, 374, 240, 24, "Soft Clip Output Stage", true, C.led);

  dusk::end(cv);
}

// ================================================================ Bitcrusher
// J-104: Rate (hold rate in Hz) is the hero control; Bits second. The display
// runs the engine's own core (engine/Bitcrush.h) on a test wave, so the staircase
// shows exactly what Rate, Bits, the converter filters and dither do. Dragging
// the display sideways sets Rate, up / down sets Bits.
void crushPreview(App& a, const PluginTarget& t, const PluginState& st, ImVec2 p0, ImVec2 sz, double sr, bool compact = false) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##crushview", sz);
  const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
  const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);
  pui::displayFrame(dl, p0, p1);
  const double rate = val(st, BcRate, 11025), bits = std::clamp(static_cast<double>(val(st, BcBits, 8)), 1.0, 24.0);
  const double aa = val(st, BcAntiAlias), smooth = val(st, BcSmooth), dith = val(st, BcDither), sq = val(st, BcSquarize);
  const double period = crush::periodFor(rate, sr, kBcRateOff), steps = std::exp2(bits - 1);
  constexpr double kWindow = 0.006;  // 6 ms on screen: the number of steps shows the rate
  const int n = std::clamp(static_cast<int>(kWindow * sr), 32, 1200);
  const double f0 = 2.0 / kWindow;  // two cycles of the test wave
  auto wave = [&](int i) {
    const double ph = 2 * 3.14159265358979 * f0 * i / sr;
    return 0.78 * std::sin(ph) + 0.17 * std::sin(3 * ph + 0.6) + 0.05 * std::sin(9 * ph);
  };
  static crush::Crusher core;  // UI thread only
  core.reset();
  core.setFilters(sr, period, aa, smooth);
  static std::vector<float> out;
  out.assign(static_cast<size_t>(n), 0.f);
  for (int pass = 0; pass < 3; ++pass)  // settle the filters on the periodic wave, keep the last pass
    for (int i = 0; i < n; ++i) {
      double l = wave(i), r = l;
      core.frame(l, r, period, steps, sq, dith);
      out[static_cast<size_t>(i)] = static_cast<float>(l);
    }
  const float pad = 10, x0 = p0.x + pad, w = sz.x - 2 * pad, yc = (p0.y + p1.y) * 0.5f, hh = sz.y * 0.5f - (compact ? 6 : 18);
  auto X = [&](double i) { return x0 + static_cast<float>(i / n) * w; };
  auto Y = [&](double v) { return yc - static_cast<float>(std::clamp(v, -1.2, 1.2)) * hh; };
  dl->PushClipRect(ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x - 1, p1.y - 1), true);
  // Quantiser levels while they are coarse enough to see.
  if (steps <= 40)
    for (int q = -static_cast<int>(steps); q <= static_cast<int>(steps); ++q) {
      const float y = std::round(Y(q / steps)) + 0.5f;
      dl->AddLine(ImVec2(p0.x + 1, y), ImVec2(p1.x - 1, y), q == 0 ? P.gridBar : theme::withAlpha(P.gridStep, 0.7f));
    }
  else
    dl->AddLine(ImVec2(p0.x + 1, yc), ImVec2(p1.x - 1, yc), P.gridBar);
  // Input wave (thin), then the crushed output as a filled staircase with a bright edge.
  std::vector<ImVec2> in(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) in[static_cast<size_t>(i)] = ImVec2(X(i), Y(wave(i)));
  dl->AddPolyline(in.data(), n, theme::withAlpha(P.text, 0.28f), 0, 1.2f);
  const bool stairs = period > 1.5 || steps <= 40;
  std::vector<ImVec2> edge;
  edge.reserve(static_cast<size_t>(n) * 2 + 2);
  for (int i = 0; i < n; ++i) {
    const float y = Y(out[static_cast<size_t>(i)]);
    if (stairs && smooth < 0.02) {
      edge.push_back(ImVec2(X(i), y));
      edge.push_back(ImVec2(X(i + 1), y));
    } else {
      edge.push_back(ImVec2(X(i + 0.5), y));
    }
  }
  {  // area under the output: unsmoothed fills so neighbouring columns leave no seams
    const ImDrawListFlags fl = dl->Flags;
    dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    for (size_t k = 0; k + 1 < edge.size(); ++k) {
      ImVec2 q[4] = {edge[k], edge[k + 1], ImVec2(edge[k + 1].x, yc), ImVec2(edge[k].x, yc)};
      if (std::fabs(q[0].x - q[1].x) > 0.01f) dl->AddConvexPolyFilled(q, 4, theme::withAlpha(P.accent, 0.18f));
    }
    dl->Flags = fl;
  }
  dl->AddPolyline(edge.data(), static_cast<int>(edge.size()), theme::withAlpha(P.accent, 0.35f), 0, 4.0f);
  dl->AddPolyline(edge.data(), static_cast<int>(edge.size()), P.text, 0, 1.6f);
  dl->PopClipRect();
  // Captions: holds in the window, levels, the time span (none in a device row's small view).
  if (!compact) {
    char b[64];
    const double holds = kWindow * sr / period;
    if (period <= 1.0) std::snprintf(b, sizeof b, "NO HOLD  \xC2\xB7  %.1f kHz HOST", sr / 1000.0);
    else std::snprintf(b, sizeof b, "%.1f HOLDS / 6 ms  \xC2\xB7  1 PER %.2f SAMPLES", holds, period);
    monoText(dl, ImVec2(p0.x + 10, p0.y + 7), P.textDim, b, 10.0f);
    if (bits < 16) std::snprintf(b, sizeof b, "%.0f LEVELS", std::min(2 * steps + 1, 1e9));
    else std::snprintf(b, sizeof b, "%.1f BITS", bits);
    ImGui::PushFont(app().fontMono, 10.0f);
    const float tw = ImGui::CalcTextSize(b).x;
    ImGui::PopFont();
    monoText(dl, ImVec2(p1.x - 10 - tw, p0.y + 7), P.textDim, b, 10.0f);
    monoText(dl, ImVec2(p0.x + 10, p1.y - 18), hot ? P.textDim : P.textFaint, hot ? "DRAG \xE2\x86\x94 RATE  \xE2\x86\x95 BITS" : "6 ms", 10.0f);
  }
  // Drag: sideways = Rate (log), vertical = Bits.
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1)) {
    const PluginInfo* info = findPlugin("gl.bitcrush");
    const ImVec2 d = ImGui::GetIO().MouseDelta;
    const double fine = ImGui::GetIO().KeyShift ? 0.125 : 1.0;
    if (info && d.x != 0) {
      const ParamDesc& pd = info->params[BcRate];
      a.doc.setParam(t.pid(BcRate), pd.fromNormalized(std::clamp(pd.toNormalized(rate) + d.x / (sz.x * 1.2) * fine, 0.0, 1.0)), true);
    }
    if (info && d.y != 0) {
      const ParamDesc& pd = info->params[BcBits];
      a.doc.setParam(t.pid(BcBits), pd.fromNormalized(std::clamp(pd.toNormalized(bits) - d.y / (sz.y * 1.5) * fine, 0.0, 1.0)), true);
    }
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  if (ImGui::IsItemHovered()) a.setHint("Drag sideways to set the rate, up or down to set the bits (Shift: finer)");
}

bool bcToneSeg(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, const char* const* labels,
               int count, ImU32 activeCol, float fontPt = 9.4f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = std::min(count, static_cast<int>(desc->choices.size()));
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  bool changed = false;
  const auto& P = theme::pal();
  ImGui::PushID(param);
  const float cw = w / static_cast<float>(n);
  const float r = cv.d(3.0f);
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##bcs", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = (i == cur);
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
    if (on) {
      dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, activeCol, cv.c.dark ? 0.22f : 0.16f),
                      theme::mix(P.surface900, activeCol, cv.c.dark ? 0.14f : 0.10f), r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(activeCol, cv.c.dark ? 0.68f : 0.80f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), activeCol, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
    }
    const char* txt = labels ? labels[i] : desc->choices[static_cast<size_t>(i)].c_str();
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(fontPt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fontPt), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                      on ? activeCol : hov ? cv.c.text : cv.c.textDim, txt);
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(i)]);
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

bool bcToneToggle(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, const char* txt,
                  ImU32 activeCol) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  const auto& P = theme::pal();
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##bct", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
  if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  const float r = cv.d(3.0f);
  if (on) {
    dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, activeCol, cv.c.dark ? 0.22f : 0.16f),
                    theme::mix(P.surface900, activeCol, cv.c.dark ? 0.14f : 0.10f), r);
    cv.dl->AddRect(p0, p1, theme::withAlpha(activeCol, cv.c.dark ? 0.68f : 0.80f), r, 0, 1.0f);
    cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), activeCol, 1.0f);
  } else {
    dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
    cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
    cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
  }
  const ImVec2 lc(p0.x + cv.d(10.0f), (p0.y + p1.y) * 0.5f);
  const float lr = cv.d(3.0f);
  if (on) {
    if (cv.c.dark) cv.dl->AddCircleFilled(lc, lr * 2.0f, theme::withAlpha(activeCol, 0.25f), 14);
    cv.dl->AddCircleFilled(lc, lr, activeCol, 14);
  } else {
    cv.dl->AddCircleFilled(lc, lr, cv.c.fieldBg, 14);
    cv.dl->AddCircle(lc, lr, cv.c.textFaint, 14, 1.0f);
  }
  const float fsz = cv.font(9.6f);
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - (on ? cv.d(1.5f) : 0.0f));
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(16.0f), p0.y), ImVec2(p1.x - cv.d(4.0f), p1.y), true);
  cv.dl->AddText(ImVec2(p0.x + cv.d(18.0f), ty), on ? cv.c.textHi : hov ? cv.c.text : cv.c.textDim, txt);
  cv.dl->PopClipRect();
  ImGui::PopFont();
  if (hov) a.setHint(desc->name + ": " + (on ? "on" : "off") + "   (click to switch)");
  ImGui::PopID();
  return clicked;
}

void editorBitcrush(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 800.0f, kH = 556.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 38);
  const auto& C = cv.c;
  const ImU32 colViolet = theme::litRole(theme::role::kLfo[0]);
  const ImU32 colRose = theme::mix(C.danger, theme::litRole(theme::role::kMute), 0.30f);

  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 44100.0;
  const double bits = std::clamp(static_cast<double>(val(st, BcBits, 8.0f)), 1.0, 24.0);
  const double rate = std::clamp(static_cast<double>(val(st, BcRate, 11025.0f)), kBcRateMin, kBcRateOff);
  const double mix = std::clamp(static_cast<double>(val(st, BcMix, 1.0f)), 0.0, 1.0);
  const bool filtOn = bval(st, BcFilterOn, false);
  const int fType = std::clamp(ival(st, BcFilterType, 0), 0, 3);
  const double fFreq = std::clamp(static_cast<double>(val(st, BcFilterFreq, 2000.0f)), 20.0, 20000.0);
  const double fReso = std::clamp(static_cast<double>(val(st, BcFilterReso, 0.3f)), 0.0, 1.0);
  const int fPos = std::clamp(ival(st, BcFilterPos, 1), 0, 1);
  const double punch = std::clamp(static_cast<double>(val(st, BcPunch, 0.0f)), 0.0, 1.0);
  const double preserve = std::clamp(static_cast<double>(val(st, BcPreserve, 0.001f)), 0.001, 1.0);
  const double impact = std::clamp(static_cast<double>(val(st, BcImpact, 0.01f)), 0.001, 1.0);
  const double sq = std::clamp(static_cast<double>(val(st, BcSquarize, 0.0f)), 0.0, 1.0);
  const double aa = std::clamp(static_cast<double>(val(st, BcAntiAlias, 0.0f)), 0.0, 1.0);
  const double smooth = std::clamp(static_cast<double>(val(st, BcSmooth, 0.0f)), 0.0, 1.0);
  const double dither = std::clamp(static_cast<double>(val(st, BcDither, 0.0f)), 0.0, 1.0);

  const double period = crush::periodFor(rate, sr, kBcRateOff);
  const double steps = std::exp2(bits - 1.0);
  const double levels = 2.0 * steps + 1.0;
  const bool aaActive = aa > 1e-3 && period > 1.0;
  const bool smActive = smooth > 1e-3 && period > 1.0;
  const double aaHz = crush::filterHz(aa, period, sr);
  const double smHz = crush::filterHz(smooth, period, sr);
  const double holdNyq = period > 1.0 ? (sr / period) * 0.5 : sr * 0.5;

  auto fmtHz = [](double hz) {
    char b[24];
    if (hz >= 9995.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
    else if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.2f kHz", hz / 1000.0);
    else std::snprintf(b, sizeof b, "%.0f Hz", hz);
    return std::string(b);
  };
  auto fmtRate = [&](double r) {
    if (r >= kBcRateOff - 0.5) return std::string("Off");
    return fmtHz(r);
  };
  auto fmtBits = [](double b) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%.1f bit", b);
    return std::string(buf);
  };
  auto fmtPct = [](double v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%d%%", static_cast<int>(std::lround(v * 100.0)));
    return std::string(buf);
  };
  auto fmtMs = [](double sec) {
    char buf[24];
    if (sec >= 0.9995) std::snprintf(buf, sizeof buf, "%.2f s", sec);
    else if (sec >= 0.1) std::snprintf(buf, sizeof buf, "%.0f ms", sec * 1000.0);
    else std::snprintf(buf, sizeof buf, "%.1f ms", sec * 1000.0);
    return std::string(buf);
  };
  auto fmtDb = [](double d) {
    char buf[24];
    if (std::fabs(d) < 0.05) std::snprintf(buf, sizeof buf, "0.0 dB");
    else std::snprintf(buf, sizeof buf, "%+.1f dB", d);
    return std::string(buf);
  };

  // ---- Top Signal Telemetry Bar (y=8, h=30)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) {
    dusk::card(cv, 12, 8, 776, 30);
    dusk::caption(cv, 22, 18, 340, "QUANTISER");
  }
  if (b2ed::items(t)) {
  {
    char topBadge[96];
    if (period > 1.0)
      std::snprintf(topBadge, sizeof topBadge, "%.1f BIT  \xC2\xB7  %s  \xC2\xB7  HOST / %.2f", bits, fmtRate(rate).c_str(), period);
    else
      std::snprintf(topBadge, sizeof topBadge, "%.1f BIT  \xC2\xB7  FULL RATE", bits);
    ImGui::PushFont(app().fontMono, cv.font(9.2f));
    const ImVec2 ts = ui::TextSizeExact(topBadge);
    cv.dl->AddText(ImVec2(cv.p(752.0f, 18.0f).x - ts.x, cv.p(0, 18.0f).y), C.textDim, topBadge);
    ImGui::PopFont();
  }
  const float inDb = dusk::tapPeakDb(t.inputTap(a));
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(cv, 760, 13, 6, 20, inDb, false, 48.0f);
  dusk::meterBar(cv, 769, 13, 6, 20, outDb, false, 48.0f);
  }
  if (b2ed::inStrip()) return;

  // ---- Row 1: 3 Synchronised DSP Scopes (y=46..240, h=194)
  // Scope 1: QUANTISER TRANSFER (x=12, w=214, h=194)
  dusk::card(cv, 12, 46, 214, 194);
  {
    const auto trWell = dusk::well(cv, 22, 56, 194, 174);
    const ImVec2 wp0 = trWell.first, wp1 = trWell.second;
    const float ww = wp1.x - wp0.x, wh = wp1.y - wp0.y;
    const float padL = cv.d(22.0f), padR = cv.d(8.0f), padT = cv.d(18.0f), padB = cv.d(16.0f);
    const float pw = ww - padL - padR, ph = wh - padT - padB;
    auto xOf = [&](double v) { return wp0.x + padL + static_cast<float>((v + 1.0) * 0.5) * pw; };
    auto yOf = [&](double v) { return wp0.y + padT + static_cast<float>(1.0 - (std::clamp(v, -1.0, 1.0) + 1.0) * 0.5) * ph; };

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);
    for (double gv : {-1.0, -0.5, 0.0, 0.5, 1.0}) {
      const ImU32 gc = gv == 0.0 ? C.gridLine : C.gridSub;
      dusk::dashedLine(cv.dl, ImVec2(xOf(gv), wp0.y + padT), ImVec2(xOf(gv), wp0.y + padT + ph), gc, cv.d(2.0f), cv.d(3.0f));
      dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, yOf(gv)), ImVec2(wp0.x + padL + pw, yOf(gv)), gc, cv.d(2.0f), cv.d(3.0f));
    }
    // Axis labels
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const char* yLbls[3] = {"+1", "0", "-1"};
    const double yVals[3] = {1.0, 0.0, -1.0};
    for (int k = 0; k < 3; ++k) {
      const ImVec2 ts = ui::TextSizeExact(yLbls[k]);
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(3.0f) - ts.x, yOf(yVals[k]) - ts.y * 0.5f), C.textFaint, yLbls[k]);
    }
    ImGui::PopFont();

    // Unity diagonal y = x
    dusk::dashedLine(cv.dl, ImVec2(xOf(-1.0), yOf(-1.0)), ImVec2(xOf(1.0), yOf(1.0)), theme::withAlpha(C.textDim, 0.35f), cv.d(3.0f), cv.d(3.0f));

    auto squarizeFn = [&](double v) {
      if (sq <= 1e-6) return v;
      return (v < 0.0 ? -1.0 : 1.0) * std::pow(std::fabs(v), 1.0 - 0.95 * sq);
    };

    // Pre-quantised Squarize guide (violet dashed)
    if (sq > 0.005) {
      constexpr int kSqN = 72;
      ImVec2 sqPts[kSqN + 1];
      for (int i = 0; i <= kSqN; ++i) {
        const double x = -1.0 + 2.0 * static_cast<double>(i) / static_cast<double>(kSqN);
        sqPts[i] = ImVec2(xOf(x), yOf(squarizeFn(x)));
      }
      for (int i = 0; i < kSqN; i += 2) cv.dl->AddLine(sqPts[i], sqPts[i + 1], theme::withAlpha(colViolet, 0.72f), cv.d(1.1f));
    }

    // Exact staircase + TPDF dither halo band
    constexpr int kM = 160;
    ImVec2 qPts[kM + 1];
    const double dErr = dither / std::max(1.0, steps);
    const ImU32 haloCol = theme::withAlpha(C.mod, C.dark ? 0.18f : 0.22f);
    for (int i = 0; i <= kM; ++i) {
      const double x = -1.0 + 2.0 * static_cast<double>(i) / static_cast<double>(kM);
      const double svv = squarizeFn(x);
      const double q = std::clamp(std::round(svv * steps) / steps, -1.0, 1.0);
      qPts[i] = ImVec2(xOf(x), yOf(q));
      if (dither > 0.005 && i > 0) {
        const double xPrev = -1.0 + 2.0 * static_cast<double>(i - 1) / static_cast<double>(kM);
        const double qPrev = std::clamp(std::round(squarizeFn(xPrev) * steps) / steps, -1.0, 1.0);
        const ImVec2 quad[4] = {ImVec2(xOf(xPrev), yOf(std::min(1.0, qPrev + dErr * 0.9))),
                                ImVec2(xOf(x), yOf(std::min(1.0, q + dErr * 0.9))),
                                ImVec2(xOf(x), yOf(std::max(-1.0, q - dErr * 0.9))),
                                ImVec2(xOf(xPrev), yOf(std::max(-1.0, qPrev - dErr * 0.9)))};
        cv.dl->AddConvexPolyFilled(quad, 4, haloCol);
      }
    }
    dusk::glowPoly(cv.dl, qPts, kM + 1, C.hot, cv.d(1.55f), C.dark);

    // Captions inside transfer well
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(wp0.x + cv.d(7.0f), wp0.y + cv.d(4.0f)), C.textFaint, "TRANSFER");
    ImGui::PopFont();
    {
      char rb[32];
      if (bits < 16.0) std::snprintf(rb, sizeof rb, "%.0f LVL \xC2\xB7 SQ %d%%", std::min(levels, 99999.0), static_cast<int>(std::lround(sq * 100.0)));
      else std::snprintf(rb, sizeof rb, "%.1f BIT \xC2\xB7 SQ %d%%", bits, static_cast<int>(std::lround(sq * 100.0)));
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const ImVec2 ts = ui::TextSizeExact(rb);
      cv.dl->AddText(ImVec2(wp1.x - cv.d(7.0f) - ts.x, wp0.y + cv.d(4.0f)), C.hot, rb);
      cv.dl->AddText(ImVec2(wp0.x + padL, wp1.y - cv.d(12.0f)), C.textFaint, "IN -1..+1");
      char dbuf[24];
      std::snprintf(dbuf, sizeof dbuf, "TPDF %d%%", static_cast<int>(std::lround(dither * 100.0)));
      const ImVec2 dts = ui::TextSizeExact(dbuf);
      cv.dl->AddText(ImVec2(wp1.x - cv.d(7.0f) - dts.x, wp1.y - cv.d(12.0f)), dither > 0.005 ? C.mod : C.textFaint, dbuf);
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();

    // Interactive drag: vertical = Bits, horizontal = Squarize
    ImGui::SetCursorScreenPos(wp0);
    ImGui::InvisibleButton("##bc_xfer", ImVec2(ww, wh));
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
      const PluginInfo* info = findPlugin("gl.bitcrush");
      const ImVec2 d = ImGui::GetIO().MouseDelta;
      const double fine = ImGui::GetIO().KeyShift ? 0.15 : 1.0;
      if (info && d.y != 0.0f) {
        const ParamDesc& pd = info->params[BcBits];
        a.doc.setParam(t.pid(BcBits), pd.fromNormalized(std::clamp(pd.toNormalized(bits) - d.y / (wh * 1.4) * fine, 0.0, 1.0)), true);
      }
      if (info && d.x != 0.0f) {
        const ParamDesc& pd = info->params[BcSquarize];
        a.doc.setParam(t.pid(BcSquarize), pd.fromNormalized(std::clamp(pd.toNormalized(sq) + d.x / (ww * 1.3) * fine, 0.0, 1.0)), true);
      }
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    if (ImGui::IsItemHovered()) a.setHint("Quantiser transfer curve · drag up/down for Bits, sideways for Squarize (Shift: finer)");
  }

  // Scope 2: DECIMATION WAVEFORM (6 ms) — Hero Selected Card (x=234, w=326, h=194)
  dusk::card(cv, 234, 46, 326, 194, true);
  {
    const auto wvWell = dusk::well(cv, 244, 56, 306, 174);
    const ImVec2 wp0 = wvWell.first, wp1 = wvWell.second;
    const float ww = wp1.x - wp0.x, wh = wp1.y - wp0.y;
    const float padL = cv.d(10.0f), padR = cv.d(10.0f), padT = cv.d(18.0f), padB = cv.d(16.0f);
    const float pw = ww - padL - padR, ph = wh - padT - padB;
    const float yc = wp0.y + padT + ph * 0.5f;
    const float amp = ph * 0.43f;

    constexpr double kWindow = 0.006;
    const int nSmp = std::clamp(static_cast<int>(kWindow * sr), 32, 800);
    const double f0 = 2.0 / kWindow;
    auto wave = [&](int i) {
      const double ph0 = 2.0 * dsp::kPi * f0 * i / sr;
      return 0.78 * std::sin(ph0) + 0.17 * std::sin(3.0 * ph0 + 0.6) + 0.05 * std::sin(9.0 * ph0);
    };

    // Run real Bitcrush.h engine on the 6 ms test wave (stepped + post-smoothed reconstruction)
    static crush::Crusher steppedCore, smoothCore;
    static std::vector<float> steppedOut, smoothOut;
    steppedCore.reset();
    steppedCore.setFilters(sr, period, aa, 0.0);
    steppedOut.assign(static_cast<size_t>(nSmp), 0.0f);
    for (int pass = 0; pass < 3; ++pass)
      for (int i = 0; i < nSmp; ++i) {
        double l = wave(i), r = l;
        steppedCore.frame(l, r, period, steps, sq, dither);
        steppedOut[static_cast<size_t>(i)] = static_cast<float>(l);
      }
    if (smActive) {
      smoothCore.reset();
      smoothCore.setFilters(sr, period, aa, smooth);
      smoothOut.assign(static_cast<size_t>(nSmp), 0.0f);
      for (int pass = 0; pass < 3; ++pass)
        for (int i = 0; i < nSmp; ++i) {
          double l = wave(i), r = l;
          smoothCore.frame(l, r, period, steps, sq, dither);
          smoothOut[static_cast<size_t>(i)] = static_cast<float>(l);
        }
    }

    auto xSmp = [&](double idx) { return wp0.x + padL + static_cast<float>(idx / static_cast<double>(nSmp)) * pw; };
    auto yAmp = [&](double v) { return yc - static_cast<float>(std::clamp(v, -1.15, 1.15)) * amp; };

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);
    // Horizontal quantiser level grid + 1 ms vertical ticks
    for (int q = -4; q <= 4; ++q) {
      const float gy = yc - (static_cast<float>(q) / 4.0f) * amp;
      cv.dl->AddLine(ImVec2(wp0.x + padL, gy), ImVec2(wp0.x + padL + pw, gy), q == 0 ? C.gridLine : C.gridSub, 1.0f);
    }
    for (int ms = 1; ms < 6; ++ms) {
      const float gx = wp0.x + padL + (static_cast<float>(ms) / 6.0f) * pw;
      dusk::dashedLine(cv.dl, ImVec2(gx, wp0.y + padT), ImVec2(gx, wp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    }

    // Dry input reference wave (dashed dim)
    static std::vector<ImVec2> rawPts, stairPts, smPts;
    rawPts.resize(static_cast<size_t>(nSmp));
    for (int i = 0; i < nSmp; ++i) rawPts[static_cast<size_t>(i)] = ImVec2(xSmp(i), yAmp(wave(i)));
    for (int i = 0; i + 1 < nSmp; i += 2)
      cv.dl->AddLine(rawPts[static_cast<size_t>(i)], rawPts[static_cast<size_t>(i + 1)], theme::withAlpha(C.textDim, 0.45f), cv.d(1.1f));

    // Stepped output staircase + warm amber fill to zero axis
    stairPts.clear();
    stairPts.reserve(static_cast<size_t>(nSmp) * 2);
    for (int i = 0; i < nSmp; ++i) {
      const float y = yAmp(steppedOut[static_cast<size_t>(i)]);
      stairPts.push_back(ImVec2(xSmp(i), y));
      stairPts.push_back(ImVec2(xSmp(i + 1), y));
    }
    dusk::fillUnder(cv.dl, stairPts.data(), static_cast<int>(stairPts.size()), yc, C.hot, C.dark ? 0.24f : 0.18f, 0.02f, wp0.y + padT);
    dusk::glowPoly(cv.dl, stairPts.data(), static_cast<int>(stairPts.size()), C.hot, cv.d(1.5f), C.dark);

    // Post-smoothing reconstruction trace (cyan) when smoothing is active
    if (smActive) {
      smPts.resize(static_cast<size_t>(nSmp));
      for (int i = 0; i < nSmp; ++i) smPts[static_cast<size_t>(i)] = ImVec2(xSmp(i + 0.5), yAmp(smoothOut[static_cast<size_t>(i)]));
      cv.dl->AddPolyline(smPts.data(), nSmp, theme::withAlpha(C.mod, 0.88f), 0, cv.d(1.3f));
    }

    // Scope 2 captions
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(wp0.x + cv.d(7.0f), wp0.y + cv.d(4.0f)), C.textFaint, "DECIMATION WAVEFORM (6 ms)");
    ImGui::PopFont();
    {
      char topR[48], midB[64];
      if (period > 1.0) std::snprintf(topR, sizeof topR, "%s \xC2\xB7 HOST / %.2f", fmtRate(rate).c_str(), period);
      else std::snprintf(topR, sizeof topR, "FULL RATE \xC2\xB7 %.1f kHz", sr / 1000.0);
      const double holds = kWindow * sr / period;
      if (period > 1.0 && smActive) std::snprintf(midB, sizeof midB, "%.1f HOLDS / 6 ms \xC2\xB7 SM %s", holds, fmtHz(smHz).c_str());
      else if (period > 1.0) std::snprintf(midB, sizeof midB, "%.1f HOLDS / 6 ms \xC2\xB7 1 / %.2f smp", holds, period);
      else std::snprintf(midB, sizeof midB, "NO SAMPLE HOLD");
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const ImVec2 ts = ui::TextSizeExact(topR);
      cv.dl->AddText(ImVec2(wp1.x - cv.d(7.0f) - ts.x, wp0.y + cv.d(4.0f)), C.hot, topR);
      cv.dl->AddText(ImVec2(wp0.x + cv.d(7.0f), wp1.y - cv.d(12.0f)), C.textFaint, "0 ms");
      const ImVec2 ms = ui::TextSizeExact(midB);
      cv.dl->AddText(ImVec2((wp0.x + wp1.x - ms.x) * 0.5f, wp1.y - cv.d(12.0f)), smActive ? C.mod : C.textDim, midB);
      const ImVec2 es = ui::TextSizeExact("6 ms");
      cv.dl->AddText(ImVec2(wp1.x - cv.d(7.0f) - es.x, wp1.y - cv.d(12.0f)), C.textFaint, "6 ms");
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();

    // Interactive drag: sideways = Rate (log), vertical = Bits (log)
    ImGui::SetCursorScreenPos(wp0);
    ImGui::InvisibleButton("##bc_wave", ImVec2(ww, wh));
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
      const PluginInfo* info = findPlugin("gl.bitcrush");
      const ImVec2 d = ImGui::GetIO().MouseDelta;
      const double fine = ImGui::GetIO().KeyShift ? 0.125 : 1.0;
      if (info && d.x != 0.0f) {
        const ParamDesc& pd = info->params[BcRate];
        a.doc.setParam(t.pid(BcRate), pd.fromNormalized(std::clamp(pd.toNormalized(rate) + d.x / (ww * 1.2) * fine, 0.0, 1.0)), true);
      }
      if (info && d.y != 0.0f) {
        const ParamDesc& pd = info->params[BcBits];
        a.doc.setParam(t.pid(BcBits), pd.fromNormalized(std::clamp(pd.toNormalized(bits) - d.y / (wh * 1.5) * fine, 0.0, 1.0)), true);
      }
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    if (ImGui::IsItemHovered()) a.setHint("Decimation waveform · drag sideways to set Rate, up/down to set Bits (Shift: finer)");
  }

  // Scope 3: FILTER & CONVERTER BODE (x=568, w=220, h=194)
  dusk::card(cv, 568, 46, 220, 194);
  {
    const auto bdWell = dusk::well(cv, 578, 56, 200, 174);
    const ImVec2 wp0 = bdWell.first, wp1 = bdWell.second;
    const float ww = wp1.x - wp0.x, wh = wp1.y - wp0.y;
    const float padL = cv.d(24.0f), padR = cv.d(8.0f), padT = cv.d(18.0f), padB = cv.d(15.0f);
    const float pw = ww - padL - padR, ph = wh - padT - padB;
    const double fMin = 20.0, fMax = 20000.0;
    const double logSpan = std::log10(fMax / fMin);
    auto fToX = [&](double f) { return wp0.x + padL + static_cast<float>(std::clamp(std::log10(std::max(f, fMin) / fMin) / logSpan, 0.0, 1.0)) * pw; };
    const float y0db = wp0.y + padT + ph * 0.30f;
    auto dbToY = [&](double db) {
      return std::clamp(y0db - static_cast<float>(db) * (ph * 0.68f / 24.0f), wp0.y + padT + 1.0f, wp0.y + padT + ph - 1.0f);
    };

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);
    // Freq & dB grid
    const double fTicks[5] = {60.0, 200.0, 1000.0, 4000.0, 14000.0};
    const char* fTickLbl[5] = {"60", "200", "1k", "4k", "14k"};
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int k = 0; k < 5; ++k) {
      const float x = fToX(fTicks[k]);
      dusk::dashedLine(cv.dl, ImVec2(x, wp0.y + padT), ImVec2(x, wp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
      const ImVec2 ts = ui::TextSizeExact(fTickLbl[k]);
      cv.dl->AddText(ImVec2(x - ts.x * 0.5f, wp1.y - cv.d(11.5f)), C.textFaint, fTickLbl[k]);
    }
    const double dTicks[4] = {6.0, 0.0, -12.0, -24.0};
    const char* dTickLbl[4] = {"+6", "0", "-12", "-24"};
    for (int k = 0; k < 4; ++k) {
      const float y = dbToY(dTicks[k]);
      dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, y), ImVec2(wp0.x + padL + pw, y), dTicks[k] == 0.0 ? C.gridLine : C.gridSub, cv.d(2.0f),
                       cv.d(3.0f));
      const ImVec2 ts = ui::TextSizeExact(dTickLbl[k]);
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(3.0f) - ts.x, y - ts.y * 0.5f), C.textFaint, dTickLbl[k]);
    }
    ImGui::PopFont();

    // Hold-Nyquist foldback zone (when rate reduction active)
    if (period > 1.0 && holdNyq < fMax) {
      const float xNyq = fToX(holdNyq);
      cv.dl->AddRectFilled(ImVec2(xNyq, wp0.y + padT), ImVec2(wp0.x + padL + pw, wp0.y + padT + ph), theme::withAlpha(colRose, 0.09f));
      dusk::dashedLine(cv.dl, ImVec2(xNyq, wp0.y + padT), ImVec2(xNyq, wp0.y + padT + ph), theme::withAlpha(colRose, 0.72f), cv.d(2.5f), cv.d(2.0f),
                       cv.d(1.1f));
    }

    // Exact Zavalishin TPT SVF response (Dsp.h::Svf) + 12-pole Butterworth converter filters
    const double fc = std::clamp(fFreq, 10.0, sr * 0.49);
    const double gSvf = std::tan(dsp::kPi * fc / sr);
    const double kSvf = 2.0 - 1.98 * fReso;
    auto svfDbAt = [&](double f) {
      const double w = std::tan(dsp::kPi * std::min(f, sr * 0.495) / sr);
      const double g2 = gSvf * gSvf, w2 = w * w;
      const double den = std::hypot(g2 - w2, kSvf * gSvf * w);
      double num = g2;
      if (fType == 1) num = w2;                       // HP
      else if (fType == 2) num = gSvf * w;            // BP
      else if (fType == 3) num = std::fabs(g2 - w2);  // Notch (low + high)
      return std::clamp(dsp::gainToDb(std::max(1e-4, num / std::max(1e-12, den))), -28.0, 12.0);
    };

    constexpr int kBodeN = 96;
    ImVec2 svfPts[kBodeN + 1], aaPts[kBodeN + 1], smPts[kBodeN + 1];
    for (int i = 0; i <= kBodeN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kBodeN);
      const double f = fMin * std::pow(fMax / fMin, u);
      const float px = wp0.x + padL + static_cast<float>(u) * pw;
      svfPts[i] = ImVec2(px, dbToY(svfDbAt(f)));
      if (aaActive) {
        const double r = f / std::max(10.0, aaHz);
        const double m = 1.0 / std::sqrt(1.0 + std::pow(r, 24.0));
        aaPts[i] = ImVec2(px, dbToY(std::max(-28.0, dsp::gainToDb(std::max(1e-4, m)))));
      }
      if (smActive) {
        const double r = f / std::max(10.0, smHz);
        const double m = 1.0 / std::sqrt(1.0 + std::pow(r, 24.0));
        smPts[i] = ImVec2(px, dbToY(std::max(-28.0, dsp::gainToDb(std::max(1e-4, m)))));
      }
    }
    if (aaActive)
      for (int i = 0; i < kBodeN; i += 2) cv.dl->AddLine(aaPts[i], aaPts[i + 1], theme::withAlpha(C.mod, 0.85f), cv.d(1.15f));
    if (smActive)
      for (int i = 0; i < kBodeN; i += 2) cv.dl->AddLine(smPts[i], smPts[i + 1], theme::withAlpha(colViolet, 0.85f), cv.d(1.15f));
    if (filtOn) {
      dusk::fillUnder(cv.dl, svfPts, kBodeN + 1, wp0.y + padT + ph, C.led, C.dark ? 0.22f : 0.16f, 0.0f, wp0.y + padT);
      dusk::glowPoly(cv.dl, svfPts, kBodeN + 1, C.led, cv.d(1.55f), C.dark);
      dusk::glowDot(cv.dl, ImVec2(fToX(fFreq), dbToY(svfDbAt(fFreq))), cv.d(2.8f), C.led, C.dark);
    } else {
      cv.dl->AddPolyline(svfPts, kBodeN + 1, theme::withAlpha(C.textDim, 0.45f), 0, cv.d(1.1f));
    }

    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(wp0.x + cv.d(7.0f), wp0.y + cv.d(4.0f)), C.textFaint, "FILTER & BODE");
    ImGui::PopFont();
    {
      char nyqBuf[32];
      if (period > 1.0) std::snprintf(nyqBuf, sizeof nyqBuf, "NYQ %s", fmtHz(holdNyq).c_str());
      else std::snprintf(nyqBuf, sizeof nyqBuf, "NO ALIAS");
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const ImVec2 ts = ui::TextSizeExact(nyqBuf);
      cv.dl->AddText(ImVec2(wp1.x - cv.d(7.0f) - ts.x, wp0.y + cv.d(4.0f)), period > 1.0 ? colRose : C.textFaint, nyqBuf);
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();

    // Interactive drag: horizontal = Filter Freq, vertical = Filter Reso
    ImGui::SetCursorScreenPos(wp0);
    ImGui::InvisibleButton("##bc_bode", ImVec2(ww, wh));
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
      const PluginInfo* info = findPlugin("gl.bitcrush");
      const ImVec2 d = ImGui::GetIO().MouseDelta;
      const double fine = ImGui::GetIO().KeyShift ? 0.15 : 1.0;
      if (info && d.x != 0.0f) {
        const ParamDesc& pd = info->params[BcFilterFreq];
        a.doc.setParam(t.pid(BcFilterFreq), pd.fromNormalized(std::clamp(pd.toNormalized(fFreq) + d.x / (pw * 1.1) * fine, 0.0, 1.0)), true);
      }
      if (info && d.y != 0.0f) {
        const ParamDesc& pd = info->params[BcFilterReso];
        a.doc.setParam(t.pid(BcFilterReso), pd.fromNormalized(std::clamp(pd.toNormalized(fReso) - d.y / (ph * 1.2) * fine, 0.0, 1.0)), true);
      }
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    if (ImGui::IsItemHovered()) a.setHint("Tone & converter Bode · drag sideways for Filter Freq, up/down for Resonance");
  }

  // ---- Row 2: QUANTISER & CONVERTER CLOCK (x=12, w=464, h=166) | TONE FILTER (x=484, w=304, h=166)
  dusk::card(cv, 12, 248, 464, 166);
  dusk::cardStripe(cv, 12, 248, 464, C.hot);
  {
    char qCap[64];
    if (bits < 16.0 && period > 1.0) std::snprintf(qCap, sizeof qCap, "%.0f LEVELS \xC2\xB7 HOST / %.2f", std::min(levels, 99999.0), period);
    else if (bits < 16.0) std::snprintf(qCap, sizeof qCap, "%.0f LEVELS \xC2\xB7 FULL RATE", std::min(levels, 99999.0));
    else if (period > 1.0) std::snprintf(qCap, sizeof qCap, "%.1f BIT \xC2\xB7 HOST / %.2f", bits, period);
    else std::snprintf(qCap, sizeof qCap, "%.1f BIT \xC2\xB7 FULL RATE", bits);
    dusk::caption(cv, 24, 258, 440, "QUANTISER & CONVERTER CLOCK", qCap, C.hot);
  }
  dusk::knob(a, t, cv, BcBits, 58, 281, 42, "Bits", 76, C.hot, true, fmtBits);
  dusk::knob(a, t, cv, BcRate, 138, 281, 42, "Rate", 78, C.hot, true, fmtRate);
  cv.dl->AddLine(cv.p(186, 280), cv.p(186, 402), C.cardBorder, 1.0f);
  cv.dl->AddLine(cv.p(187, 280), cv.p(187, 402), C.cardSheen, 1.0f);
  dusk::knob(a, t, cv, BcSquarize, 226, 286, 32, "Squarize", 66, colViolet, false, fmtPct);
  dusk::knob(a, t, cv, BcDither, 295, 286, 32, "Dither", 66, C.mod, false, fmtPct);
  dusk::knob(a, t, cv, BcAntiAlias, 364, 286, 32, "Anti-Alias", 68, C.mod, false, fmtPct);
  dusk::knob(a, t, cv, BcSmooth, 433, 286, 32, "Smoothing", 68, colViolet, false, fmtPct);
  {
    char hpBuf[24];
    if (period > 1.0) std::snprintf(hpBuf, sizeof hpBuf, "%.2f smp", period);
    else std::snprintf(hpBuf, sizeof hpBuf, "1.00 smp");
    const float hpNorm = period > 1.0 ? static_cast<float>(std::clamp(std::log2(period) / std::log2(sr / kBcRateMin), 0.0, 1.0)) : 0.0f;
    dusk::readout(cv, 24, 380, 152, 22, "Hold Period", hpBuf, hpNorm, C.hot, false, (period <= 1.0) ? cv.c.textDim : 0);
    dusk::readout(cv, 198, 380, 130, 22, "Pre-LP AA", aaActive ? fmtHz(aaHz).c_str() : "Off", aaActive ? static_cast<float>(aa) : 0.0f, C.mod, false, (!aaActive) ? cv.c.textDim : 0);
    dusk::readout(cv, 336, 380, 128, 22, "Post-LP SM", smActive ? fmtHz(smHz).c_str() : "Off", smActive ? static_cast<float>(smooth) : 0.0f, colViolet, false, (!smActive) ? cv.c.textDim : 0);
  }

  // Tone Filter Card (x=484, w=304, h=166)
  dusk::card(cv, 484, 248, 304, 166);
  dusk::cardStripe(cv, 484, 248, 304, C.led);
  dusk::caption(cv, 496, 258, 280, "TONE FILTER", !filtOn ? "BYPASSED \xC2\xB7 SVF" : (fPos == 0 ? "PRE-CRUSH \xC2\xB7 SVF" : "POST-CRUSH \xC2\xB7 SVF"),
                filtOn ? C.led : C.textFaint);
  static const char* const kFtLabels[4] = {"LP", "HP", "BP", "Notch"};
  static const char* const kPosLabels[2] = {"Before", "After"};
  bcToneSeg(a, t, cv, BcFilterType, 496, 276, 174, 22, kFtLabels, 4, C.led, 9.2f);
  bcToneSeg(a, t, cv, BcFilterPos, 678, 276, 98, 22, kPosLabels, 2, C.led, 9.0f);
  dusk::knob(a, t, cv, BcFilterFreq, 536, 308, 36, "Filter Freq", 78, C.led, false, fmtHz);
  dusk::knob(a, t, cv, BcFilterReso, 622, 308, 36, "Filter Reso", 78, C.led, false, fmtPct);
  bcToneToggle(a, t, cv, BcFilterOn, 678, 310, 98, 24, "Filter On", C.led);
  {
    const double qVal = 1.0 / std::max(0.02, 2.0 - 1.98 * fReso);
    char qBuf[20];
    std::snprintf(qBuf, sizeof qBuf, "Q %.2f", qVal);
    dusk::readout(cv, 678, 342, 98, 22, "Reso Q", qBuf, static_cast<float>(fReso), C.led, false, (!filtOn) ? cv.c.textDim : 0);
  }
  {
    static const char* const kFtShort[4] = {"LP", "HP", "BP", "Notch"};
    std::string chain;
    if (filtOn && fPos == 0) chain += std::string("Pre ") + kFtShort[fType] + " \xE2\x86\x92 ";
    if (aaActive) chain += "AA \xE2\x86\x92 ";
    chain += "Crush";
    if (smActive) chain += " \xE2\x86\x92 SM";
    if (filtOn && fPos == 1) chain += std::string(" \xE2\x86\x92 Post ") + kFtShort[fType];
    dusk::readout(cv, 496, 380, 280, 22, "Routing", chain.c_str(), 0.0f, C.textDim, false, (true) ? cv.c.textDim : 0);
  }

  // ---- Row 3: ONSET PUNCH & TRANSIENT PRESERVE (x=12, w=540, h=124) | OUTPUT STAGE (x=560, w=228, h=124)
  dusk::card(cv, 12, 422, 540, 124);
  dusk::cardStripe(cv, 12, 422, 540, C.mod);
  {
    char onCap[64];
    std::snprintf(onCap, sizeof onCap, "%s DRY \xC2\xB7 %s LIFT", fmtMs(preserve).c_str(), fmtMs(impact).c_str());
    dusk::caption(cv, 24, 432, 516, "ONSET PUNCH & TRANSIENT PRESERVE", onCap, C.mod);
  }
  dusk::knob(a, t, cv, BcPunch, 58, 454, 34, "Punch", 74, C.hot, punch > 0.005, fmtPct);
  dusk::knob(a, t, cv, BcPreserve, 140, 454, 34, "Preserve", 76, C.mod, false, fmtMs);
  dusk::knob(a, t, cv, BcImpact, 222, 454, 34, "Impact", 76, C.hot, false, fmtMs);
  {
    // Live Onset Preserve & Impact Lift Scope (exact Effects4.cpp:182-183 formula)
    const auto onWell = dusk::well(cv, 276, 450, 264, 86);
    const ImVec2 op0 = onWell.first, op1 = onWell.second;
    const float ow = op1.x - op0.x, oh = op1.y - op0.y;
    const float padL = cv.d(24.0f), padR = cv.d(8.0f), padT = cv.d(17.0f), padB = cv.d(13.0f);
    const float pw = ow - padL - padR, ph = oh - padT - padB;
    const double maxMs = std::max(60.0, std::max(preserve, impact) * 1000.0 * 1.25);
    const double peakDb = 20.0 * std::log10(1.0 + punch * 3.0);
    const double dbTop = std::max(7.5, peakDb * 1.12);
    auto xMs = [&](double ms) { return op0.x + padL + static_cast<float>(std::clamp(ms / maxMs, 0.0, 1.0)) * pw; };
    const float yBase = op0.y + padT + ph * 0.84f;
    const float yTop = op0.y + padT + ph * 0.12f;

    cv.dl->PushClipRect(ImVec2(op0.x + 1.0f, op0.y + 1.0f), ImVec2(op1.x - 1.0f, op1.y - 1.0f), true);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int k = 1; k <= 3; ++k) {
      const double tms = maxMs * (0.25 * k);
      const float gx = xMs(tms);
      dusk::dashedLine(cv.dl, ImVec2(gx, op0.y + padT), ImVec2(gx, op0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char tb[16];
      if (tms >= 1000.0) std::snprintf(tb, sizeof tb, "%.1f s", tms / 1000.0);
      else std::snprintf(tb, sizeof tb, "%.0f ms", tms);
      const ImVec2 ts = ui::TextSizeExact(tb);
      cv.dl->AddText(ImVec2(gx - ts.x * 0.5f, op1.y - cv.d(11.0f)), C.textFaint, tb);
    }
    dusk::dashedLine(cv.dl, ImVec2(op0.x + padL, yBase), ImVec2(op0.x + padL + pw, yBase), C.gridLine, cv.d(2.0f), cv.d(3.0f));
    {
      const ImVec2 zts = ui::TextSizeExact("0");
      cv.dl->AddText(ImVec2(op0.x + padL - cv.d(3.0f) - zts.x, yBase - zts.y * 0.5f), C.textFaint, "0");
      char ptb[12];
      std::snprintf(ptb, sizeof ptb, "+%.0f", dbTop);
      const ImVec2 pts = ui::TextSizeExact(ptb);
      cv.dl->AddText(ImVec2(op0.x + padL - cv.d(3.0f) - pts.x, yTop - pts.y * 0.5f), C.hot, ptb);
    }
    ImGui::PopFont();

    // Dry onset preserve ramp (0..preserve)
    const float pxEnd = xMs(preserve * 1000.0);
    const float pyTop = op0.y + padT + ph * 0.22f;
    if (preserve > 0.0011) {
      const ImVec2 tri[3] = {ImVec2(xMs(0.0), yBase), ImVec2(xMs(0.0), pyTop), ImVec2(pxEnd, yBase)};
      cv.dl->AddTriangleFilled(tri[0], tri[1], tri[2], theme::withAlpha(C.mod, 0.22f));
      cv.dl->AddLine(tri[1], tri[2], C.mod, cv.d(1.4f));
      dusk::glowDot(cv.dl, ImVec2(pxEnd, yBase), cv.d(2.3f), C.mod, C.dark);
    }

    // Impact punch lift curve (0..impact)
    constexpr int kOnN = 64;
    ImVec2 impPts[kOnN + 1];
    for (int i = 0; i <= kOnN; ++i) {
      const double ms = maxMs * static_cast<double>(i) / static_cast<double>(kOnN);
      const double sec = ms * 0.001;
      const double liftDb = sec < impact ? 20.0 * std::log10(1.0 + punch * 3.0 * (1.0 - sec / impact)) : 0.0;
      const float py = yBase - static_cast<float>(liftDb / dbTop) * (yBase - yTop);
      impPts[i] = ImVec2(xMs(ms), py);
    }
    if (punch > 0.005) dusk::fillUnder(cv.dl, impPts, kOnN + 1, yBase, C.hot, C.dark ? 0.26f : 0.18f, 0.0f, yTop);
    dusk::glowPoly(cv.dl, impPts, kOnN + 1, C.hot, cv.d(1.5f), C.dark);
    dusk::glowDot(cv.dl, ImVec2(xMs(impact * 1000.0), yBase), cv.d(2.3f), C.hot, C.dark);

    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(op0.x + cv.d(7.0f), op0.y + cv.d(3.5f)), C.textFaint, "ONSET PRESERVE & IMPACT LIFT");
    ImGui::PopFont();
    {
      char pkBuf[24];
      std::snprintf(pkBuf, sizeof pkBuf, "+%.1f dB PEAK", peakDb);
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const ImVec2 ts = ui::TextSizeExact(pkBuf);
      cv.dl->AddText(ImVec2(op1.x - cv.d(7.0f) - ts.x, op0.y + cv.d(3.5f)), punch > 0.005 ? C.hot : C.textFaint, pkBuf);
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();
  }

  // Output Stage Card (x=560, w=228, h=124)
  dusk::card(cv, 560, 422, 228, 124);
  dusk::cardStripe(cv, 560, 422, 228, C.textDim);
  {
    char wetCap[24];
    std::snprintf(wetCap, sizeof wetCap, "WET %d%%", static_cast<int>(std::lround(mix * 100.0)));
    dusk::caption(cv, 572, 432, 204, "OUTPUT STAGE", wetCap, C.text);
  }
  dusk::knob(a, t, cv, BcMix, 620, 448, 36, "Mix", 78, C.hot, true, fmtPct);
  dusk::knob(a, t, cv, BcOutput, 726, 448, 36, "Output", 78, C.led, false, fmtDb);
  {
    auto fmtBlend = [](double m) {
      const int w = static_cast<int>(std::lround(m * 100.0));
      char b[24];
      std::snprintf(b, sizeof b, "%d%% / %d%%", 100 - w, w);
      return std::string(b);
    };
    dusk::valueBar(a, t, cv, BcMix, 572, 518, 204, 20, "Dry / Wet", C.hot, fmtBlend);
  }

  dusk::end(cv);
}

// ================================================================ Sub Focus (K-401 Batch 8 Option A: Low-Band Spectrum & Chebyshev Exciter Lab)
// 880 x 572 Dusk Grid Visual-First layout preserving all 26 real parameters (7 shared + 9 Ref + 10 Legacy):
//   Top bar     Reference / Legacy switch, Enabled, Look-Ahead, LR4 latency readout, L/R meters
//   Upper row   Zoomed 16 Hz - 2.5 kHz Low-Band Spectrum & exact LR4 / GraphModels crossover plot
//               with 3-octave multiband zones, draggable Crossover & Low Cut lines, live FFT backdrop
//               beside Chebyshev Excitation (T2 + T3) bar scope & All-Pass Diffuser Waveform crest scope
//   Middle row  Band Split & Crossover | Chebyshev Harmonics | Diffuser & Mix
//   Bottom row  Full 10-param Legacy Engine Standby / Active console (2 x 5 interactive value bars)
// 100% theme::pal() / theme::litRole() compliant — zero hardcoded colour literals (Studio Dark + Light).
struct LowLiftScopeCache {
  static constexpr int kSpecN = 140;
  static constexpr int kWaveN = 120;
  float loDb[kSpecN + 1] = {};
  float hiDb[kSpecN + 1] = {};
  float totDb[kSpecN + 1] = {};
  float xoTotDb = 0.0f;
  float dryWave[kWaveN + 1] = {};
  float excWave[kWaveN + 1] = {};
  float diffWave[kWaveN + 1] = {};
  float h1Norm = 1.0f, h2Norm = 0.0f, h3Norm = 0.0f;
  float h2Db = -60.0f, h3Db = -60.0f;
  float crestDeltaDb = 0.0f;
};

void editorLowLiftFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 880.0f;
  constexpr float kH = 572.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 40);
  const dusk::Palette& C = cv.c;
  const theme::Palette& P = theme::pal();

  const ImU32 amber = C.hot;
  const ImU32 lime = theme::litRole(theme::role::kLoop);
  const ImU32 cyan = C.mod;
  const ImU32 violet = theme::mix(theme::litRole(theme::role::kStamp), C.accent, 0.35f);
  const ImU32 rose = theme::mix(C.danger, theme::litRole(theme::role::kMute), 0.45f);

  const bool ref = ival(st, LlModel, 1) == 1;
  const bool enabled = bval(st, LlOn, true);
  const bool lookahead = bval(st, LlLookahead, true);
  const bool multiband = bval(st, LlMultiband, false);
  const bool invertHarm = bval(st, LlInvertHarm, false);
  const double sr = std::max(8000.0, a.engine.sampleRate());
  const double activeXo = static_cast<double>(ref ? val(st, LlXoverHz, 99.5f) : val(st, LlCrossover, 120.0f));
  const double activeLc = static_cast<double>(ref ? val(st, LlLowCutHz, 20.0f) : val(st, LlLowCut, 25.0f));
  const double refSlopeDb = static_cast<double>(val(st, LlSlopeDb, -6.5f));
  const double refPreDb = static_cast<double>(val(st, LlPreDb, 9.0f));
  const double diffMix = static_cast<double>(val(st, LlDiffuse, 0.0f));
  const double diffCoef = static_cast<double>(ref ? val(st, LlDiffCoef, 0.0f) : (val(st, LlDiffuseAmt, 0.5f) * 1.98f - 0.99f));

  // Helpers (zero hardcoded colour literals).
  auto stripeCard = [&](float x, float y, float w, float h, ImU32 col, bool sel = false) {
    dusk::card(cv, x, y, w, h, sel);
    cv.dl->AddRectFilled(cv.p(x + 1.0f, y + 1.0f), cv.p(x + w - 1.0f, y + 3.0f), theme::withAlpha(col, C.dark ? 0.85f : 0.90f), cv.d(2.0f),
                         ImDrawFlags_RoundCornersTop);
  };

  auto toneSeg = [&](const char* idTag, int param, float x, float y, float w, float h, const char* const* labels, int count, int curIdx,
                     ImU32 toneCol, float fontPt, const std::function<void(int)>& onSelect) {
    const ParamId pid = t.pid(param);
    auto desc = describeParam(a.doc.song(), pid);
    ImGui::PushID(idTag);
    const float cw = w / static_cast<float>(count);
    const float r = cv.d(3.0f);
    for (int i = 0; i < count; ++i) {
      const float sx = x + cw * static_cast<float>(i);
      const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < count ? 1.5f : 0.0f), y + h);
      ImGui::PushID(i);
      ImGui::SetCursorScreenPos(p0);
      if (ImGui::InvisibleButton("##ls", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y))) && i != curIdx) onSelect(i);
      const bool hov = ImGui::IsItemHovered(), on = (i == curIdx);
      if (i == 0) pui::devItemHere(pid);
      pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
      if (on) {
        const ImU32 tTop = theme::mix(P.surface800, toneCol, C.dark ? 0.24f : 0.18f);
        const ImU32 tBot = theme::mix(P.surface900, toneCol, C.dark ? 0.14f : 0.10f);
        dusk::vgradRect(cv.dl, p0, p1, tTop, tBot, r);
        cv.dl->AddRect(p0, p1, theme::withAlpha(toneCol, C.dark ? 0.72f : 0.85f), r, 0, 1.0f);
        cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(2.8f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(0.8f)), toneCol, 1.0f);
      } else {
        dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
        cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
        cv.dl->AddRect(p0, p1, C.raisedBorder, r, 0, 1.0f);
      }
      ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(fontPt));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fontPt), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                        on ? (C.dark ? toneCol : C.textHi) : hov ? C.text : C.textDim, labels[i]);
      ImGui::PopFont();
      if (hov && desc) a.setHint(desc->name + ": " + labels[i]);
      ImGui::PopID();
    }
    ImGui::PopID();
  };

  auto toneToggle = [&](const char* idTag, int param, float x, float y, float w, float h, const char* label, ImU32 toneCol) {
    const Song& song = a.doc.song();
    const ParamId pid = t.pid(param);
    auto desc = describeParam(song, pid);
    if (!desc) return;
    const bool on = getParam(song, pid).value_or(0.0) >= 0.5;
    ImGui::PushID(idTag);
    const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
    ImGui::SetCursorScreenPos(p0);
    const bool clicked = ImGui::InvisibleButton("##lt", cv.sz(w, h));
    const bool hov = ImGui::IsItemHovered();
    pui::paramMenuItem(a, pid);
    pui::devItemHere(pid);
    if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
    const float r = cv.d(3.0f);
    if (on) {
      const ImU32 tTop = theme::mix(P.surface800, toneCol, C.dark ? 0.24f : 0.18f);
      const ImU32 tBot = theme::mix(P.surface900, toneCol, C.dark ? 0.14f : 0.10f);
      dusk::vgradRect(cv.dl, p0, p1, tTop, tBot, r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(toneCol, C.dark ? 0.72f : 0.85f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(2.8f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(0.8f)), toneCol, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, C.raisedBorder, r, 0, 1.0f);
    }
    const ImVec2 lc(p0.x + cv.d(10.0f), (p0.y + p1.y) * 0.5f);
    const float lr = cv.d(2.9f);
    if (on) {
      if (C.dark) cv.dl->AddCircleFilled(lc, lr * 2.0f, theme::withAlpha(toneCol, 0.25f), 14);
      cv.dl->AddCircleFilled(lc, lr, toneCol, 14);
    } else {
      cv.dl->AddCircleFilled(lc, lr, C.fieldBg, 14);
      cv.dl->AddCircle(lc, lr, C.textFaint, 14, 1.0f);
    }
    const float fsz = cv.font(9.2f);
    ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
    const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - (on ? cv.d(1.5f) : 0.0f));
    cv.dl->PushClipRect(ImVec2(p0.x + cv.d(16.0f), p0.y), ImVec2(p1.x - cv.d(3.0f), p1.y), true);
    cv.dl->AddText(ImVec2(p0.x + cv.d(17.5f), ty), on ? C.textHi : hov ? C.text : C.textDim, label);
    cv.dl->PopClipRect();
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + (on ? "on" : "off") + "   (click to switch)");
    ImGui::PopID();
  };

  auto fmtHz1 = [](double hz) {
    char b[24];
    std::snprintf(b, sizeof b, "%.1f Hz", hz);
    return std::string(b);
  };
  auto fmtHz0 = [](double hz) {
    char b[24];
    std::snprintf(b, sizeof b, "%.0f Hz", hz);
    return std::string(b);
  };
  auto fmtBandDb = [](double db) {
    if (db <= -119.5) return std::string("Off");
    char b[24];
    if (std::fabs(db) < 0.05) std::snprintf(b, sizeof b, "0.0 dB");
    else std::snprintf(b, sizeof b, "%+.1f dB", db);
    return std::string(b);
  };
  auto fmtSignedDb = [](double db) {
    char b[24];
    if (std::fabs(db) < 0.05) std::snprintf(b, sizeof b, "0.0 dB");
    else std::snprintf(b, sizeof b, "%+.1f dB", db);
    return std::string(b);
  };
  auto fmtPct0 = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
    return std::string(b);
  };
  auto fmtCoef = [](double v) {
    char b[16];
    if (std::fabs(v) < 0.005) std::snprintf(b, sizeof b, "0.00");
    else std::snprintf(b, sizeof b, "%+.2f", v);
    return std::string(b);
  };

  // Memoize exact GraphModels LR4 curves, Chebyshev harmonic ratios & 4-stage all-pass waveform.
  constexpr double kFMin = 16.0;
  constexpr double kFMax = 2500.0;
  const uint64_t hash = livegraph::Hasher().floats(st.params).d(sr).value();
  const LowLiftScopeCache& sc = livegraph::memo<LowLiftScopeCache>(t.key(), 0x4C4C4447ull).get(hash, [&](LowLiftScopeCache& o) {
    auto toDb = [](double g) { return static_cast<float>(20.0 * std::log10(std::max(1e-6, g))); };
    for (int i = 0; i <= LowLiftScopeCache::kSpecN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(LowLiftScopeCache::kSpecN);
      const double hz = kFMin * std::pow(kFMax / kFMin, u);
      const graphmodel::LowLiftResponse r = graphmodel::lowLiftResponse(st, sr, hz);
      o.loDb[i] = toDb(r.low);
      o.hiDb[i] = toDb(r.high);
      o.totDb[i] = toDb(r.total);
    }
    o.xoTotDb = toDb(graphmodel::lowLiftResponse(st, sr, activeXo).total);

    // Exact LowLifterRef.h Chebyshev shaper: y = (u + s*T2 + s^2*T3) / (1 + 2s)
    const double sLin = ref ? std::pow(10.0, refSlopeDb / 20.0) : std::clamp(static_cast<double>(val(st, LlHarmonics, 0.3f)), 0.0, 1.0) * 0.75;
    const double norm = 1.0 + 2.0 * sLin;
    const double h1 = 1.0 / norm;
    const double h2 = sLin / norm;
    const double h3 = (sLin * sLin) / norm;
    o.h1Norm = 1.0f;
    o.h2Norm = static_cast<float>(std::clamp(h2 / std::max(1e-6, h1), 0.0, 1.0));
    o.h3Norm = static_cast<float>(std::clamp(h3 / std::max(1e-6, h1), 0.0, 1.0));
    o.h2Db = static_cast<float>(20.0 * std::log10(std::max(1e-4, h2 / std::max(1e-6, h1))));
    o.h3Db = static_cast<float>(20.0 * std::log10(std::max(1e-4, h3 / std::max(1e-6, h1))));

    const double phi = diffCoef * 1.45;
    const double invSign = invertHarm ? -1.0 : 1.0;
    double pkExc = 1e-6, rmsExc = 0.0, pkOut = 1e-6, rmsOut = 0.0;
    for (int i = 0; i <= LowLiftScopeCache::kWaveN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(LowLiftScopeCache::kWaveN);
      const double th = u * 4.0 * dsp::kPi;
      const double dry = std::sin(th);
      const double t2 = 2.0 * dry * dry - 1.0;
      const double t3 = dry * (2.0 * t2 - 1.0);
      const double exc = (dry + invSign * (sLin * t2 + sLin * sLin * t3)) / norm;
      const double diff = (std::sin(th) + invSign * (sLin * std::cos(2.0 * th + phi) * 0.65 + sLin * sLin * std::sin(3.0 * th + 2.0 * phi) * 0.45)) /
                          (1.0 + 1.55 * sLin);
      const double out = exc * (1.0 - diffMix) + diff * diffMix;
      o.dryWave[i] = static_cast<float>(dry);
      o.excWave[i] = static_cast<float>(exc);
      o.diffWave[i] = static_cast<float>(out);
      pkExc = std::max(pkExc, std::fabs(exc));
      rmsExc += exc * exc;
      pkOut = std::max(pkOut, std::fabs(out));
      rmsOut += out * out;
    }
    const double cExc = pkExc / std::sqrt(std::max(1e-9, rmsExc / (LowLiftScopeCache::kWaveN + 1)));
    const double cOut = pkOut / std::sqrt(std::max(1e-9, rmsOut / (LowLiftScopeCache::kWaveN + 1)));
    o.crestDeltaDb = static_cast<float>(20.0 * std::log10(std::max(1e-4, cOut / std::max(1e-4, cExc))));
  });

  // ================================================================ TOP BAR (y = 8..40)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) dusk::card(cv, 12, 8, 856, 32);
  if (b2ed::items(t)) {
    static const char* engLabels[2] = {"Reference", "Legacy"};
    toneSeg("ll_eng", LlModel, 18, 13, 154, 22, engLabels, 2, ref ? 0 : 1, amber, 9.2f,
            [&](int idx) { a.doc.setParam(t.pid(LlModel), idx == 0 ? 1.0 : 0.0, false); });

    toneToggle("ll_top_on", LlOn, 180, 13, 92, 22, "Enabled", lime);
    toneToggle("ll_top_la", LlLookahead, 280, 13, 112, 22, "Look-Ahead", cyan);
    const dusk::Canvas& cvBar = cv;
    const dusk::Canvas cv = b2ed::pulled(cvBar, 300);  // (the readout and meter next to the switches on the header row)

    // Architecture & latency badge
    char archBuf[48];
    if (ref) std::snprintf(archBuf, sizeof archBuf, "LR4 \xC2\xB7 %s", lookahead ? "10.0 ms LA" : "0.0 ms ZERO-LA");
    else std::snprintf(archBuf, sizeof archBuf, "LEGACY \xC2\xB7 0.0 ms");
    ImGui::PushFont(app().fontMono, cv.font(9.2f));
    const ImVec2 asz = ui::TextSizeExact(archBuf);
    const float ay = theme::textTop(ImGui::GetFont(), cv.font(9.2f), cv.p(0, 12).y, cv.d(24.0f));
    cv.dl->AddText(ImVec2(cv.p(828, 0).x - asz.x, ay), ref ? C.textDim : amber, archBuf);
    ImGui::PopFont();

    const float peakDb = dusk::tapPeakDb(t.tap(a));
    dusk::meterBar(cv, 836, 12, 19, 24, peakDb, false, 54.0f);  // output level (the tap is mono)
  }
  if (b2ed::inStrip()) return;

  // ================================================================ UPPER-LEFT: ZOOMED 16 Hz - 2.5 kHz SPECTRUM & LR4 CROSSOVER
  dusk::card(cv, 12, 48, 534, 218);
  {
    char capR[48];
    if (ref) std::snprintf(capR, sizeof capR, "XOVER %.0f Hz \xC2\xB7 %s", activeXo, multiband ? "3-OCT MULTIBAND" : "LR4 SINGLE BAND");
    else std::snprintf(capR, sizeof capR, "LEGACY XOVER %.0f Hz", activeXo);
    dusk::caption(cv, 22, 56, 514, "LOW-BAND SPECTRUM & LR4 CROSSOVER (16 Hz \xE2\x80\x93 2.5 kHz)", capR, amber);

    auto [wp0, wp1] = dusk::well(cv, 22, 72, 514, 184);
    const float padL = cv.d(28.0f), padR = cv.d(10.0f), padT = cv.d(20.0f), padB = cv.d(18.0f);
    const float x0 = wp0.x + padL, yTop = wp0.y + padT;
    const float pw = std::max(10.0f, (wp1.x - wp0.x) - padL - padR);
    const float ph = std::max(10.0f, (wp1.y - wp0.y) - padT - padB);
    const float yBot = yTop + ph;

    auto fToX = [&](double hz) {
      const double f = std::clamp(hz, kFMin, kFMax);
      return x0 + static_cast<float>((std::log(f) - std::log(kFMin)) / (std::log(kFMax) - std::log(kFMin))) * pw;
    };
    auto xToF = [&](float sx) {
      const double u = std::clamp(static_cast<double>((sx - x0) / pw), 0.0, 1.0);
      return kFMin * std::pow(kFMax / kFMin, u);
    };
    auto dbToY = [&](float db) {
      const float clamped = std::clamp(db, -24.0f, 12.0f);
      return yTop + ((12.0f - clamped) / 36.0f) * ph;
    };

    // Interactive Crossover / Low Cut drag area
    ImGui::PushID("ll_spec_drag");
    ImGui::SetCursorScreenPos(wp0);
    ImGui::InvisibleButton("##llsp", ImVec2(wp1.x - wp0.x, wp1.y - wp0.y));
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    static bool dragLowCut = false;
    const float xLc = fToX(activeLc);
    const float xXo = fToX(activeXo);
    if (ImGui::IsItemActivated()) {
      const float mx = ImGui::GetIO().MousePos.x;
      dragLowCut = ImGui::GetIO().KeyShift || (std::fabs(mx - xLc) < cv.d(10.0f) && std::fabs(mx - xLc) < std::fabs(mx - xXo));
    }
    if (act && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.5f)) {
      const double hz = xToF(ImGui::GetIO().MousePos.x);
      if (dragLowCut) {
        const int pLc = ref ? LlLowCutHz : LlLowCut;
        a.doc.setParam(t.pid(pLc), std::clamp(hz, ref ? 20.0 : 10.0, ref ? 120.0 : 80.0), true);
      } else {
        const int pXo = ref ? LlXoverHz : LlCrossover;
        a.doc.setParam(t.pid(pXo), std::clamp(hz, ref ? 20.0 : 40.0, ref ? 120.0 : 400.0), true);
      }
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    if (hov) a.setHint("Drag to move Crossover (Shift+drag or drag LC line for Low Cut)");
    ImGui::PopID();

    cv.dl->PushClipRect(wp0, wp1, true);

    // Top legend inside well (accurate across Dark and Light themes)
    ImGui::PushFont(app().fontMonoBold, cv.font(7.2f));
    cv.dl->AddText(ImVec2(x0 + cv.d(2.0f), wp0.y + cv.d(5.0f)), C.textDim,
                   C.dark ? "LOW AMBER \xC2\xB7 HIGH LIME \xC2\xB7 TOTAL WHITE \xC2\xB7 HARM CYAN"
                          : "LOW AMBER \xC2\xB7 HIGH LIME \xC2\xB7 TOTAL INK \xC2\xB7 HARM CYAN");
    ImGui::PopFont();

    // Frequency grid lines
    for (int f : {20, 30, 50, 120, 250, 500, 1000, 2000}) {
      const float gx = fToX(static_cast<double>(f));
      cv.dl->AddLine(ImVec2(gx, yTop), ImVec2(gx, yBot), C.gridSub, 1.0f);
    }
    // dB grid lines + axis labels
    ImGui::PushFont(app().fontMono, cv.font(7.3f));
    for (int db : {12, 0, -12, -24}) {
      const float gy = dbToY(static_cast<float>(db));
      cv.dl->AddLine(ImVec2(x0, gy), ImVec2(x0 + pw, gy), db == 0 ? C.gridLine : C.gridSub, 1.0f);
      char dbLbl[16];
      if (db > 0) std::snprintf(dbLbl, sizeof dbLbl, "+%d", db);
      else std::snprintf(dbLbl, sizeof dbLbl, "%d", db);
      const ImVec2 dsz = ui::TextSizeExact(dbLbl);
      cv.dl->AddText(ImVec2(x0 - cv.d(4.0f) - dsz.x, gy - dsz.y * 0.5f), db == 0 ? C.textDim : C.textFaint, dbLbl);
    }
    ImGui::PopFont();

    // Shaded Low Cut rumble zone & 3-Octave Multiband sub-split zones
    if (xLc > x0 + 1.0f) cv.dl->AddRectFilled(ImVec2(x0, yTop), ImVec2(xLc, yBot), theme::withAlpha(P.ink, C.dark ? 0.45f : 0.14f));
    if (multiband) {
      const float xFc4 = fToX(activeXo * 0.25);
      const float xFc2 = fToX(activeXo * 0.5);
      const float z0 = std::max(x0, xLc);
      if (xFc2 > z0 + 1.0f) cv.dl->AddRectFilled(ImVec2(z0, yTop), ImVec2(xFc2, yBot), theme::withAlpha(amber, C.dark ? 0.08f : 0.10f));
      if (xXo > xFc2 + 1.0f) cv.dl->AddRectFilled(ImVec2(xFc2, yTop), ImVec2(xXo, yBot), theme::withAlpha(rose, C.dark ? 0.09f : 0.10f));
      if (activeXo * 0.25 >= kFMin) dusk::dashedLine(cv.dl, ImVec2(xFc4, yTop), ImVec2(xFc4, yBot), theme::withAlpha(amber, 0.36f), cv.d(2.0f), cv.d(3.0f));
      if (activeXo * 0.5 >= kFMin) dusk::dashedLine(cv.dl, ImVec2(xFc2, yTop), ImVec2(xFc2, yBot), theme::withAlpha(amber, 0.46f), cv.d(2.0f), cv.d(3.0f));
    }

    // Live Input & Output FFT Spectrum mapped cleanly onto zoomed 16 Hz - 2.5 kHz axis
    {
      constexpr int kFftN = 160;
      float outDb[kFftN], inDb[kFftN];
      pui::spectrum(t.tap(a), t.key() ^ 0x4C4C4F55ull, kFftN, outDb, sr);
      pui::spectrum(t.inputTap(a), t.key() ^ 0x4C4C494Eull, kFftN, inDb, sr);
      auto sampleSpec = [&](const float* arr, double hz) -> float {
        // pui::spectrum covers 20 Hz..20 kHz log-spaced over kFftN bins
        const double u = std::clamp(std::log(std::max(20.0, hz) / 20.0) / std::log(1000.0), 0.0, 1.0);
        const double idx = u * static_cast<double>(kFftN - 1);
        const int i0 = std::clamp(static_cast<int>(idx), 0, kFftN - 1);
        const int i1 = std::min(kFftN - 1, i0 + 1);
        const float f = static_cast<float>(idx - i0);
        return arr[i0] * (1.0f - f) + arr[i1] * f;
      };
      constexpr int kPlotBins = 96;
      ImVec2 outPts[kPlotBins + 1], inPts[kPlotBins + 1];
      bool hasSignal = false;
      for (int i = 0; i <= kPlotBins; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(kPlotBins);
        const double hz = kFMin * std::pow(kFMax / kFMin, u);
        const float px = x0 + static_cast<float>(u) * pw;
        const float dOut = sampleSpec(outDb, hz);
        const float dIn = sampleSpec(inDb, hz);
        if (dOut > -72.0f || dIn > -72.0f) hasSignal = true;
        const float yOut = yBot - std::clamp((dOut + 78.0f) / 78.0f, 0.0f, 1.0f) * ph;
        const float yIn = yBot - std::clamp((dIn + 78.0f) / 78.0f, 0.0f, 1.0f) * ph;
        outPts[i] = ImVec2(px, yOut);
        inPts[i] = ImVec2(px, yIn);
      }
      if (hasSignal) {
        dusk::fillUnder(cv.dl, outPts, kPlotBins + 1, yBot, cyan, C.dark ? 0.22f : 0.16f, 0.0f, yTop);
        dusk::fillUnder(cv.dl, inPts, kPlotBins + 1, yBot, C.text, C.dark ? 0.10f : 0.09f, 0.0f, yTop);
        cv.dl->AddPolyline(outPts, kPlotBins + 1, theme::withAlpha(cyan, 0.72f), 0, cv.d(1.1f));
      } else {
        // Subtle analytical sub-harmonic excitation preview when audio is idle (tracks Crossover & Chebyshev Slope)
        const double f0 = std::clamp(activeXo * 0.5, 22.0, 80.0);
        for (int i = 0; i <= kPlotBins; ++i) {
          const double u = static_cast<double>(i) / static_cast<double>(kPlotBins);
          const double hz = kFMin * std::pow(kFMax / kFMin, u);
          const double f1 = 20.0 * std::exp(-std::pow(std::log2(hz / f0) / 0.26, 2.0));
          const double f2 = 16.0 * sc.h2Norm * std::exp(-std::pow(std::log2(hz / (2.0 * f0)) / 0.22, 2.0));
          const double f3 = 14.0 * sc.h3Norm * std::exp(-std::pow(std::log2(hz / (3.0 * f0)) / 0.20, 2.0));
          const float px = x0 + static_cast<float>(u) * pw;
          outPts[i] = ImVec2(px, dbToY(static_cast<float>(-22.5 + f1 + f2 + f3)));
        }
        dusk::fillUnder(cv.dl, outPts, kPlotBins + 1, yBot, cyan, C.dark ? 0.14f : 0.12f, 0.0f, yTop);
        cv.dl->AddPolyline(outPts, kPlotBins + 1, theme::withAlpha(cyan, 0.48f), 0, cv.d(1.0f));
      }
    }

    // Exact LR4 Low, High, and Composite Total filter curves from GraphModels.cpp
    ImVec2 loPts[LowLiftScopeCache::kSpecN + 1];
    ImVec2 hiPts[LowLiftScopeCache::kSpecN + 1];
    ImVec2 totPts[LowLiftScopeCache::kSpecN + 1];
    for (int i = 0; i <= LowLiftScopeCache::kSpecN; ++i) {
      const float px = x0 + pw * static_cast<float>(i) / static_cast<float>(LowLiftScopeCache::kSpecN);
      loPts[i] = ImVec2(px, dbToY(sc.loDb[i]));
      hiPts[i] = ImVec2(px, dbToY(sc.hiDb[i]));
      totPts[i] = ImVec2(px, dbToY(sc.totDb[i]));
    }
    dusk::fillUnder(cv.dl, loPts, LowLiftScopeCache::kSpecN + 1, yBot, amber, C.dark ? 0.22f : 0.16f, 0.0f, yTop);
    dusk::glowPoly(cv.dl, loPts, LowLiftScopeCache::kSpecN + 1, amber, cv.d(1.7f), C.dark);
    cv.dl->AddPolyline(hiPts, LowLiftScopeCache::kSpecN + 1, theme::withAlpha(lime, 0.86f), 0, cv.d(1.45f));
    dusk::glowPoly(cv.dl, totPts, LowLiftScopeCache::kSpecN + 1, C.textHi, cv.d(1.85f), C.dark);

    // Low Cut & Crossover vertical markers + interactive glowing node
    dusk::dashedLine(cv.dl, ImVec2(xLc, yTop), ImVec2(xLc, yBot), rose, cv.d(3.0f), cv.d(2.5f), cv.d(1.2f));
    cv.dl->AddLine(ImVec2(xXo, yTop), ImVec2(xXo, yBot), amber, cv.d(1.6f));
    const ImVec2 xoNode(xXo, dbToY(sc.xoTotDb));
    dusk::glowDot(cv.dl, xoNode, cv.d(act || hov ? 4.2f : 3.6f), amber, C.dark);
    cv.dl->AddCircle(xoNode, cv.d(act || hov ? 4.2f : 3.6f), C.textHi, 16, cv.d(1.1f));

    // LC & +T2/T3 annotations (positioned in clear open space away from curves)
    ImGui::PushFont(app().fontMonoBold, cv.font(7.1f));
    char lcTag[20];
    std::snprintf(lcTag, sizeof lcTag, "LC %.0f", activeLc);
    cv.dl->AddText(ImVec2(xLc + cv.d(3.0f), yTop + cv.d(3.0f)), rose, lcTag);
    const float xHarm = std::min(x0 + pw - cv.d(66.0f), fToX(std::min(kFMax * 0.55, activeXo * 2.15)));
    cv.dl->AddText(ImVec2(xHarm, dbToY(-17.0f)), cyan, "+T2/T3 HARM");
    ImGui::PopFont();

    // Floating Crossover readout pill in upper-right open area
    {
      char pill[48];
      if (ref) std::snprintf(pill, sizeof pill, "XOVER %.0f Hz \xC2\xB7 LR4 \xC2\xB7 %s", activeXo, multiband ? "3-OCT SPLIT" : "24 dB");
      else std::snprintf(pill, sizeof pill, "XOVER %.0f Hz \xC2\xB7 LEGACY", activeXo);
      ImGui::PushFont(app().fontMonoBold, cv.font(7.6f));
      const ImVec2 psz = ui::TextSizeExact(pill);
      const float pwPill = psz.x + cv.d(14.0f), phPill = cv.d(16.0f);
      const ImVec2 b0(x0 + pw - pwPill - cv.d(4.0f), yTop + cv.d(4.0f));
      const ImVec2 b1(b0.x + pwPill, b0.y + phPill);
      cv.dl->AddRectFilled(b0, b1, theme::withAlpha(C.fieldBg, 0.92f), cv.d(3.0f));
      cv.dl->AddRect(b0, b1, theme::withAlpha(amber, 0.60f), cv.d(3.0f), 0, 1.0f);
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(7.6f), b0, b1, amber, pill);
      ImGui::PopFont();
    }

    // Bottom frequency tick labels (skip fixed ticks too close to live activeXo)
    ImGui::PushFont(app().fontMono, cv.font(7.3f));
    const float tickY = yBot + cv.d(3.5f);
    for (int f : {20, 30, 50, 250, 500, 1000, 2000}) {
      const float tx = fToX(static_cast<double>(f));
      if (std::fabs(tx - xXo) < cv.d(18.0f)) continue;
      char fl[16];
      if (f >= 1000) std::snprintf(fl, sizeof fl, "%dk", f / 1000);
      else std::snprintf(fl, sizeof fl, "%d", f);
      const ImVec2 fsz = ui::TextSizeExact(fl);
      cv.dl->AddText(ImVec2(tx - fsz.x * 0.5f, tickY), C.textFaint, fl);
    }
    ImGui::PopFont();
    ImGui::PushFont(app().fontMonoBold, cv.font(7.3f));
    {
      char xl[12];
      std::snprintf(xl, sizeof xl, "%.0f", activeXo);
      const ImVec2 xsz = ui::TextSizeExact(xl);
      cv.dl->AddText(ImVec2(std::clamp(xXo - xsz.x * 0.5f, x0, x0 + pw - xsz.x), tickY), amber, xl);
    }
    ImGui::PopFont();

    cv.dl->PopClipRect();
  }

  // ================================================================ UPPER-RIGHT: CHEBYSHEV & DIFFUSER SCOPES
  dusk::card(cv, 556, 48, 312, 218);
  {
    char cdRight[40];
    std::snprintf(cdRight, sizeof cdRight, "T2 %.1f dB \xC2\xB7 %d%%", sc.h2Db, static_cast<int>(std::lround(diffMix * 100.0)));
    dusk::caption(cv, 566, 56, 292, "CHEBYSHEV & DIFFUSER", cdRight, violet);

    // Top Scope: Chebyshev Excitation (T2 + T3) harmonic bars
    {
      auto [cp0, cp1] = dusk::well(cv, 566, 72, 292, 88);
      const float padL = cv.d(10.0f), padR = cv.d(10.0f);
      const float gw = (cp1.x - cp0.x) - padL - padR;

      ImGui::PushFont(app().fontMonoBold, cv.font(7.3f));
      cv.dl->AddText(ImVec2(cp0.x + padL, cp0.y + cv.d(4.5f)), cyan, "CHEBYSHEV EXCITATION (T2 + T3)");
      char preBuf[24];
      std::snprintf(preBuf, sizeof preBuf, "PRE %+.1f dB", ref ? refPreDb : static_cast<double>(val(st, LlDrive, 0.0f)));
      const ImVec2 presz = ui::TextSizeExact(preBuf);
      cv.dl->AddText(ImVec2(cp1.x - padR - presz.x, cp0.y + cv.d(4.5f)), amber, preBuf);
      ImGui::PopFont();

      const int f0 = std::clamp(static_cast<int>(std::lround(activeXo * 0.5)), 20, 120);
      struct BarSpec {
        char lbl[24];
        float norm;
        char db[16];
        ImU32 col;
      };
      BarSpec bars[3];
      std::snprintf(bars[0].lbl, sizeof bars[0].lbl, "1f \xC2\xB7 %d Hz", f0);
      bars[0].norm = sc.h1Norm;
      std::snprintf(bars[0].db, sizeof bars[0].db, "0.0 dB");
      bars[0].col = amber;

      std::snprintf(bars[1].lbl, sizeof bars[1].lbl, "2f \xC2\xB7 %d Hz (T2)", f0 * 2);
      bars[1].norm = sc.h2Norm;
      std::snprintf(bars[1].db, sizeof bars[1].db, "%.1f dB", sc.h2Db);
      bars[1].col = cyan;

      std::snprintf(bars[2].lbl, sizeof bars[2].lbl, "3f \xC2\xB7 %d Hz (T3)", f0 * 3);
      bars[2].norm = sc.h3Norm;
      std::snprintf(bars[2].db, sizeof bars[2].db, "%.1f dB", sc.h3Db);
      bars[2].col = violet;

      const float labelW = cv.d(88.0f), valW = cv.d(48.0f);
      const float barMaxW = std::max(cv.d(36.0f), gw - labelW - valW);
      const float rowStartY = cp0.y + cv.d(21.0f);
      const float rowH = cv.d(17.5f);
      for (int i = 0; i < 3; ++i) {
        const float by = rowStartY + static_cast<float>(i) * rowH;
        ImGui::PushFont(app().fontMono, cv.font(7.3f));
        cv.dl->AddText(ImVec2(cp0.x + padL, by + cv.d(1.0f)), C.text, bars[i].lbl);
        ImGui::PopFont();

        const ImVec2 b0(cp0.x + padL + labelW, by + cv.d(1.5f));
        const ImVec2 b1(b0.x + barMaxW, by + cv.d(10.0f));
        cv.dl->AddRectFilled(b0, b1, C.fieldBg, cv.d(2.0f));
        cv.dl->AddRect(b0, b1, C.fieldBorder, cv.d(2.0f), 0, 1.0f);
        const float fw = std::max(cv.d(3.0f), (barMaxW - cv.d(2.0f)) * std::clamp(bars[i].norm, 0.0f, 1.0f));
        cv.dl->AddRectFilled(ImVec2(b0.x + cv.d(1.0f), b0.y + cv.d(1.0f)), ImVec2(b0.x + cv.d(1.0f) + fw, b1.y - cv.d(1.0f)),
                             theme::withAlpha(bars[i].col, 0.88f), cv.d(1.5f));

        ImGui::PushFont(app().fontMonoBold, cv.font(7.3f));
        const ImVec2 dsz = ui::TextSizeExact(bars[i].db);
        cv.dl->AddText(ImVec2(cp1.x - padR - dsz.x, by + cv.d(1.0f)), bars[i].col, bars[i].db);
        ImGui::PopFont();
      }

      ImGui::PushFont(app().fontMono, cv.font(6.9f));
      const char* foot = ref ? (lookahead ? "ENV-NORMALIZED \xC2\xB7 10 ms LOOK-AHEAD" : "ENV-NORMALIZED \xC2\xB7 ZERO LATENCY")
                             : "LEGACY TANH HARMONIC EXCITER";
      cv.dl->AddText(ImVec2(cp0.x + padL, cp1.y - cv.d(12.0f)), C.textFaint, foot);
      ImGui::PopFont();
    }

    // Bottom Scope: All-Pass Diffuser Waveform & Crest Reduction
    {
      auto [dp0, dp1] = dusk::well(cv, 566, 168, 292, 88);
      const float padL = cv.d(10.0f), padR = cv.d(10.0f), padT = cv.d(19.0f), padB = cv.d(14.0f);
      const float gw = (dp1.x - dp0.x) - padL - padR;
      const float gh = (dp1.y - dp0.y) - padT - padB;
      const float cy = dp0.y + padT + gh * 0.5f;

      cv.dl->PushClipRect(dp0, dp1, true);
      dusk::dashedLine(cv.dl, ImVec2(dp0.x + padL, cy), ImVec2(dp0.x + padL + gw, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));

      ImVec2 dryPts[LowLiftScopeCache::kWaveN + 1];
      ImVec2 excPts[LowLiftScopeCache::kWaveN + 1];
      ImVec2 diffPts[LowLiftScopeCache::kWaveN + 1];
      for (int i = 0; i <= LowLiftScopeCache::kWaveN; ++i) {
        const float px = dp0.x + padL + gw * static_cast<float>(i) / static_cast<float>(LowLiftScopeCache::kWaveN);
        dryPts[i] = ImVec2(px, cy - sc.dryWave[i] * gh * 0.43f);
        excPts[i] = ImVec2(px, cy - sc.excWave[i] * gh * 0.41f);
        diffPts[i] = ImVec2(px, cy - sc.diffWave[i] * gh * 0.40f);
      }
      for (int i = 0; i < LowLiftScopeCache::kWaveN; i += 2)
        cv.dl->AddLine(dryPts[i], dryPts[i + 1], theme::withAlpha(C.textDim, 0.50f), cv.d(1.0f));
      cv.dl->AddPolyline(excPts, LowLiftScopeCache::kWaveN + 1, theme::withAlpha(amber, 0.52f), 0, cv.d(1.1f));
      dusk::glowPoly(cv.dl, diffPts, LowLiftScopeCache::kWaveN + 1, violet, cv.d(1.75f), C.dark);

      ImGui::PushFont(app().fontMonoBold, cv.font(7.3f));
      cv.dl->AddText(ImVec2(dp0.x + padL, dp0.y + cv.d(4.5f)), violet, "ALL-PASS DIFFUSER WAVEFORM");
      char crBuf[24];
      if (std::fabs(sc.crestDeltaDb) < 0.05f) std::snprintf(crBuf, sizeof crBuf, "CREST 0.0 dB");
      else std::snprintf(crBuf, sizeof crBuf, "CREST %+.1f dB", sc.crestDeltaDb);
      const ImVec2 crsz = ui::TextSizeExact(crBuf);
      cv.dl->AddText(ImVec2(dp1.x - padR - crsz.x, dp0.y + cv.d(4.5f)), sc.crestDeltaDb < -0.1f ? lime : C.textDim, crBuf);
      ImGui::PopFont();

      ImGui::PushFont(app().fontMono, cv.font(6.9f));
      cv.dl->AddText(ImVec2(dp0.x + padL, dp1.y - cv.d(12.0f)), C.textFaint, "DRY (DASH) \xC2\xB7 EXCITED (AMBER) \xC2\xB7 DIFFUSED (VIOLET)");
      ImGui::PopFont();
      cv.dl->PopClipRect();
    }
  }

  // ================================================================ MIDDLE ROW: 3 PRIMARY CONTROL CARDS (y = 276..456)
  // Card 1: BAND SPLIT & CROSSOVER
  stripeCard(12, 276, 326, 180, amber);
  dusk::caption(cv, 22, 285, 306, "BAND SPLIT & CROSSOVER", ref ? "LR4 24 dB/OCT" : "STANDBY (REF)", ref ? amber : C.textFaint);
  {
    dusk::knob(a, t, cv, LlXoverHz, 58, 309, 38, "Crossover", 74, ref ? amber : C.textDim, ref, fmtHz1);
    dusk::knob(a, t, cv, LlLowCutHz, 136, 309, 38, "Low Cut", 74, ref ? rose : C.textDim, false, fmtHz1);
    dusk::knob(a, t, cv, LlLowDb, 214, 309, 38, "Low Band", 74, ref ? amber : C.textDim, false, fmtBandDb);
    dusk::knob(a, t, cv, LlHighDb, 292, 309, 38, "High Band", 74, ref ? lime : C.textDim, false, fmtBandDb);

    toneToggle("ll_lowon", LlLowOn, 22, 414, 94, 24, "Low Band", amber);
    toneToggle("ll_highon", LlHighOn, 122, 414, 94, 24, "High Band", lime);
    toneToggle("ll_multi", LlMultiband, 222, 414, 106, 24, "Multiband", cyan);
  }

  // Card 2: CHEBYSHEV HARMONICS
  stripeCard(348, 276, 260, 180, cyan);
  dusk::caption(cv, 358, 285, 240, "CHEBYSHEV HARMONICS", ref ? "T2 + T3 EXCITER" : "STANDBY (REF)", ref ? cyan : C.textFaint);
  {
    dusk::knob(a, t, cv, LlPreDb, 416, 307, 44, "Pre-Shaping", 104, ref ? amber : C.textDim, false, fmtSignedDb);
    dusk::knob(a, t, cv, LlSlopeDb, 540, 307, 44, "Harm. Slope", 104, ref ? cyan : C.textDim, false, fmtSignedDb);

    toneToggle("ll_inv", LlInvertHarm, 358, 414, 122, 24, "Invert Harm.", rose);
    toneToggle("ll_card_la", LlLookahead, 486, 414, 112, 24, "Look-Ahead", cyan);
  }

  // Card 3: DIFFUSER & MIX
  stripeCard(618, 276, 250, 180, violet);
  dusk::caption(cv, 628, 285, 230, "DIFFUSER & MIX", "4-STAGE AP", violet);
  {
    dusk::knob(a, t, cv, LlDiffuse, 662, 309, 38, "Diffuser", 74, violet, false, fmtPct0);
    dusk::knob(a, t, cv, LlDiffCoef, 743, 309, 38, "Diff. Coef", 74, ref ? violet : C.textDim, false, fmtCoef);
    dusk::knob(a, t, cv, LlMix, 824, 309, 38, "Mix", 74, lime, false, fmtPct0);

    toneToggle("ll_card_on", LlOn, 628, 414, 92, 24, "Enabled", lime);
    // Phase-aligned dry path telemetry badge
    {
      const ImVec2 p0 = cv.p(726, 414), p1 = cv.p(858, 438);
      const float r = cv.d(3.0f);
      cv.dl->AddRectFilled(p0, p1, C.fieldBg, r);
      cv.dl->AddRect(p0, p1, C.fieldBorder, r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(2.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(2.0f), p1.y - cv.d(1.0f)),
                           theme::withAlpha(ref && enabled ? cyan : C.textFaint, 0.85f), 1.0f);
      ImGui::PushFont(nullptr, cv.font(8.8f));
      const float ty = theme::textTop(ImGui::GetFont(), cv.font(8.8f), p0.y, p1.y - p0.y - cv.d(2.0f));
      cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), ty), C.textDim, "Dry Path");
      ImGui::PopFont();
      const char* dp = ref ? (enabled ? "Phase-Aligned" : "Bypassed") : "Direct Dry";
      ImGui::PushFont(app().fontMono, cv.font(8.6f));
      const ImVec2 dsz = ui::TextSizeExact(dp);
      const float dy = theme::textTop(ImGui::GetFont(), cv.font(8.6f), p0.y, p1.y - p0.y - cv.d(2.0f));
      cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - dsz.x, dy), ref && enabled ? C.text : C.textDim, dp);
      ImGui::PopFont();
    }
  }

  // ================================================================ BOTTOM ROW: 10-PARAM LEGACY ENGINE STANDBY / ACTIVE
  if (!ref) stripeCard(12, 466, 856, 96, amber, true);
  else dusk::card(cv, 12, 466, 856, 96, false);
  dusk::caption(cv, 22, 474, 836,
                ref ? "LEGACY ENGINE STANDBY (10 PARAMS \xC2\xB7 ACTIVE WHEN ENGINE = LEGACY)" : "LEGACY ENGINE ACTIVE (10 PARAMS)",
                ref ? "ENGINE: REFERENCE ACTIVE" : "ENGINE: LEGACY ACTIVE", ref ? C.textFaint : amber);
  {
    const ImU32 legCol = ref ? C.textFaint : amber;
    const ImU32 legCol2 = ref ? C.textFaint : cyan;
    const ImU32 legCol3 = ref ? C.textFaint : lime;
    const float xBase = 22.0f, gapX = 6.0f, cw = (836.0f - 4.0f * gapX) / 5.0f;
    const float r1 = 494.0f, r2 = 524.0f, rh = 24.0f;

    dusk::valueBar(a, t, cv, LlCrossover, xBase + 0 * (cw + gapX), r1, cw, rh, "Crossover", legCol, fmtHz0);
    dusk::valueBar(a, t, cv, LlLowCut, xBase + 1 * (cw + gapX), r1, cw, rh, "Low Cut", legCol, fmtHz0);
    dusk::valueBar(a, t, cv, LlLowGain, xBase + 2 * (cw + gapX), r1, cw, rh, "Low Gain", legCol, fmtSignedDb);
    dusk::valueBar(a, t, cv, LlHighGain, xBase + 3 * (cw + gapX), r1, cw, rh, "High Gain", legCol3, fmtSignedDb);
    dusk::valueBar(a, t, cv, LlHarmonics, xBase + 4 * (cw + gapX), r1, cw, rh, "Harmonics", legCol2, fmtPct0);

    dusk::valueBar(a, t, cv, LlDrive, xBase + 0 * (cw + gapX), r2, cw, rh, "Pre Boost", legCol, fmtSignedDb);
    dusk::valueBar(a, t, cv, LlSlope, xBase + 1 * (cw + gapX), r2, cw, rh, "Harm. Slope", legCol2, fmtPct0);
    dusk::valueBar(a, t, cv, LlDiffuseAmt, xBase + 2 * (cw + gapX), r2, cw, rh, "Diff. Coef", ref ? C.textFaint : violet, fmtPct0);
    dusk::valueBar(a, t, cv, LlBoost, xBase + 3 * (cw + gapX), r2, cw, rh, "Bass Boost", legCol, fmtPct0);
    dusk::valueBar(a, t, cv, LlBoostFreq, xBase + 4 * (cw + gapX), r2, cw, rh, "Boost Freq", legCol, fmtHz0);
  }

  dusk::end(cv);
}

// ================================================================ Analyzer (K-401 Batch 9 Option A: Dusk Grid)
// 800 x 536 Dual-Scope Precision FFT & Telemetry Lab preserving all 8 real parameters
// (View Spectrum/Scope/Both/Sonogram/Meter/Stereo, Display Gain, Stereo L/R, Peak Hold,
// dB Range, Tilt, Smoothing Fast/Medium/Slow, Freeze) + live PassFx Peak/RMS/Correlation telemetry.
struct AnzState {
  static constexpr int kBins = 200;
  std::vector<float> sono, peaks, frozenL, frozenR, rawDbL, rawDbR;
  std::vector<float> scopeL, scopeR;
  size_t lastStereoW = static_cast<size_t>(-1);
  double lastSr = 0.0;
  int col = 0;
  float pkLHold = -120.0f, pkRHold = -120.0f, rmsHold = -120.0f;
  float lastPkL = -120.0f, lastPkR = -120.0f, lastRms = -120.0f, lastCorr = 1.0f;
  bool scopeValid = false;
  bool hasStereo = false;
};

void editorAnalyzerFl(App& a, const PluginTarget& t, float width) {
  static std::map<uint64_t, AnzState> uiMap;
  const PluginState st = *t.state(a.doc.song());
  AnzState& ui = uiMap[t.key()];
  const double sr = a.engine.sampleRate() > 100.0 ? a.engine.sampleRate() : 48000.0;

  const int mode = std::clamp(ival(st, AnzMode, 2), 0, 5);
  const float gain = std::clamp(val(st, AnzGain, 0.0f), -24.0f, 24.0f);
  const bool stereoOn = bval(st, AnzStereo, false);
  const bool peaksOn = bval(st, AnzPeaks, true);
  const float range = std::clamp(val(st, AnzRange, 96.0f), 48.0f, 144.0f);
  const float tilt = std::clamp(val(st, AnzSlope, 0.0f), 0.0f, 6.0f);
  const int smoothIdx = std::clamp(ival(st, AnzSmoothing, 1), 0, 2);
  const bool hold = bval(st, AnzHold, false);

  constexpr int N = AnzState::kBins;
  if (static_cast<int>(ui.frozenL.size()) != N) {
    ui.frozenL.assign(N, -120.0f);
    ui.frozenR.assign(N, -120.0f);
    ui.peaks.assign(N, -120.0f);
    ui.rawDbL.assign(N, -120.0f);
    ui.rawDbR.assign(N, -120.0f);
  }
  if (ui.scopeL.size() != 2048) {
    ui.scopeL.assign(2048, 0.0f);
    ui.scopeR.assign(2048, 0.0f);
  }

  // Pull live stereo ring from PassFx (zero audio-thread allocations); fall back cleanly to ScopeTap.
  static std::vector<float> ringL(4096), ringR(4096);
  std::shared_ptr<EffectRuntime> rt = !t.isChannel() ? a.builder.effectRuntime(t.owner, t.slot) : nullptr;
  size_t stW = 0;
  const bool gotStereo = !b2ed::inStrip() && rt && rt->fx && analyzerReadStereo(rt->fx.get(), ringL.data(), ringR.data(), 4096, &stW);
  if (!hold && !b2ed::inStrip()) {
    if (gotStereo) {
      ui.hasStereo = true;
      if (stW != ui.lastStereoW || ui.lastSr != sr) {
        ui.lastStereoW = stW;
        ui.lastSr = sr;
        if (stereoOn) {
          b9SpectrumFromSamples(ringL.data(), 4096, N, ui.rawDbL.data(), sr);
          b9SpectrumFromSamples(ringR.data(), 4096, N, ui.rawDbR.data(), sr);
        } else {
          static std::vector<float> mono(4096);
          for (size_t i = 0; i < 4096; ++i) mono[i] = 0.5f * (ringL[i] + ringR[i]);
          b9SpectrumFromSamples(mono.data(), 4096, N, ui.rawDbL.data(), sr);
          ui.rawDbR = ui.rawDbL;
        }
      }
      for (size_t i = 0; i < 2048; ++i) {
        ui.scopeL[i] = ringL[2048 + i];
        ui.scopeR[i] = ringR[2048 + i];
      }
      ui.scopeValid = true;
    } else {
      ui.hasStereo = false;
      pui::spectrum(t.tap(a), t.key(), N, ui.rawDbL.data(), sr);
      ui.rawDbR = ui.rawDbL;
      if (const ScopeTap* tap = t.tap(a); tap && tap->read(ui.scopeL.data(), 2048)) {
        ui.scopeR = ui.scopeL;
        ui.scopeValid = true;
      } else {
        ui.scopeValid = false;
      }
    }
  }

  static const float kSmoothCoef[3] = {0.0f, 0.50f, 0.85f};
  static const char* kSmoothNames[3] = {"Fast", "Medium", "Slow"};
  static const char* kSmoothCaps[3] = {"FAST SMOOTHING", "MEDIUM SMOOTHING", "SLOW SMOOTHING"};
  static const char* kViewLabels[6] = {"Spectrum", "Scope", "Both", "Sonogram", "Meter", "Stereo"};
  static const char* kViewCaps[6] = {"SPECTRUM", "SCOPE", "BOTH", "SONOGRAM", "METER", "STEREO"};
  const float sm = kSmoothCoef[smoothIdx];
  for (int k = 0; k < N; ++k) {
    const double hz = 20.0 * std::pow(1000.0, (static_cast<double>(k) + 0.5) / static_cast<double>(N));
    const float off = gain + tilt * static_cast<float>(std::log2(hz / 1000.0));
    const float vL = ui.rawDbL[static_cast<size_t>(k)] + off;
    const float vR = ui.rawDbR[static_cast<size_t>(k)] + off;
    const size_t kk = static_cast<size_t>(k);
    if (!hold && !b2ed::inStrip()) {
      ui.frozenL[kk] = ui.frozenL[kk] * sm + vL * (1.0f - sm);
      ui.frozenR[kk] = ui.frozenR[kk] * sm + vR * (1.0f - sm);
      const float env = stereoOn ? std::max(ui.frozenL[kk], ui.frozenR[kk]) : ui.frozenL[kk];
      ui.peaks[kk] = std::max(ui.peaks[kk] - 0.2f, env);
    }
  }

  // Live PassFx telemetry (Peak L, Peak R, Correlation, RMS)
  if (!hold && !b2ed::inStrip()) {
    if (rt) {
      ui.lastPkL = rt->bands[0].load();
      ui.lastPkR = rt->bands[1].load();
      ui.lastCorr = std::clamp(rt->bands[2].load(), -1.0f, 1.0f);
      ui.lastRms = rt->bands[3].load();
    } else {
      const float fallback = dusk::tapPeakDb(t.tap(a));
      ui.lastPkL = ui.lastPkR = fallback;
      ui.lastRms = fallback - 6.0f;
      ui.lastCorr = 1.0f;
    }
    ui.pkLHold = std::max(ui.pkLHold - 0.22f, ui.lastPkL);
    ui.pkRHold = std::max(ui.pkRHold - 0.22f, ui.lastPkR);
    ui.rmsHold = std::max(ui.rmsHold - 0.18f, ui.lastRms);
  }
  const float pkL = ui.lastPkL, pkR = ui.lastPkR, rmsDb = ui.lastRms, corr = ui.lastCorr;
  const bool hasAudio = std::max(pkL, pkR) > -95.0f;
  const float balDb = hasAudio ? (pkR - pkL) : 0.0f;
  const float crestDb = hasAudio ? std::max(0.0f, std::max(pkL, pkR) - rmsDb) : 0.0f;

  constexpr float kW = 800.0f, kH = 536.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 40);
  const auto& C = cv.c;
  const ImU32 roseCol = theme::mix(theme::litRole(theme::role::kLfo[7]), C.danger, 0.28f);
  const ImU32 purpleCol = theme::litRole(theme::role::kLfo[0]);
  const float topDb = 6.0f;
  const float botDb = topDb - range;

  // ---- Top Mode & Telemetry Bar (y=8, h=32)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) dusk::card(cv, 12, 8, 776, 32);
  if (b2ed::items(t)) {
  dusk::tintSeg(a, t, cv, AnzMode, 20, 13, 416, 22, kViewLabels, 6, C.hot, 9.1f, dusk::TintOpts().tag(nullptr));
  dusk::tintToggle(a, t, cv, AnzHold, 444, 13, 88, 22, "Freeze", roseCol, 9.1f, dusk::TintOpts().tag("top_freeze").dev(false));
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 100);
  if (hold) {
    b9Badge(cv, 650, 13, 98, 22, "FROZEN", roseCol, true);
  } else {
    const float fsz = cv.font(9.0f);
    ImGui::PushFont(app().fontMono, fsz);
    const char* pt = "PASS-THROUGH";
    const ImVec2 pts = ui::TextSizeExact(pt);
    const float py = theme::textTop(ImGui::GetFont(), fsz, cv.p(0, 8).y, cv.d(32.0f));
    cv.dl->AddText(ImVec2(cv.p(752, 0).x - pts.x, py), C.textDim, pt);
    ImGui::PopFont();
  }
  dusk::meterBar(cv, 762, 14, 6, 20, pkL, false, 60.0f);
  dusk::meterBar(cv, 771, 14, 6, 20, pkR, false, 60.0f);
  }
  if (b2ed::inStrip()) return;

  // ---- Reusable Visualiser Drawers
  auto drawFftWell = [&](float x, float y, float ww, float hh) {
    const auto fw = dusk::well(cv, x, y, ww, hh);
    const ImVec2 p0 = fw.first, p1 = fw.second;
    const float padL = cv.d(32.0f), padR = cv.d(10.0f), padT = cv.d(19.0f), padB = cv.d(17.0f);
    const float pw = std::max(1.0f, p1.x - p0.x - padL - padR);
    const float ph = std::max(1.0f, p1.y - p0.y - padT - padB);
    auto fToX = [&](double f) {
      return p0.x + padL + static_cast<float>(std::log10(std::clamp(f, 20.0, 20000.0) / 20.0) / 3.0) * pw;
    };
    auto dbToY = [&](float v) { return p0.y + padT + (1.0f - std::clamp((v - botDb) / range, 0.0f, 1.0f)) * ph; };

    cv.dl->PushClipRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), true);

    // Log-Hz vertical grid (30..16k, 1k highlighted in tilt pivot violet)
    ImGui::PushFont(app().fontMono, cv.font(7.6f));
    static const double kFTicks[] = {30, 60, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
    for (double f : kFTicks) {
      const float gx = fToX(f);
      const bool is1k = (f == 1000.0);
      dusk::dashedLine(cv.dl, ImVec2(gx, p0.y + padT), ImVec2(gx, p0.y + padT + ph),
                       is1k ? theme::withAlpha(purpleCol, 0.32f) : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[12];
      if (f >= 1000.0) std::snprintf(lb, sizeof lb, "%.0fk", f / 1000.0);
      else std::snprintf(lb, sizeof lb, "%.0f", f);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(gx - ls.x * 0.5f, p1.y - cv.d(13.5f)), is1k ? purpleCol : C.textFaint, lb);
    }

    // Calibrated dB horizontal grid
    const float dbStep = range <= 64.0f ? 12.0f : range <= 112.0f ? 18.0f : 24.0f;
    for (float d = 0.0f; d >= botDb - 0.5f; d -= dbStep) {
      if (d < botDb) break;
      const float gy = dbToY(d);
      const bool isZero = std::fabs(d) < 0.5f;
      dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, gy), ImVec2(p0.x + padL + pw, gy),
                       isZero ? theme::withAlpha(C.danger, 0.34f) : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[12];
      std::snprintf(lb, sizeof lb, "%.0f", d);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(p0.x + padL - cv.d(5.0f) - ls.x, gy - ls.y * 0.5f), isZero ? C.danger : C.textFaint, lb);
    }
    ImGui::PopFont();

    // Subtle 1/3-octave bar backdrop (30 bands)
    constexpr int kOct = 30;
    const float bw = pw / static_cast<float>(kOct);
    for (int b = 0; b < kOct; ++b) {
      const int idx = std::min(N - 1, static_cast<int>((static_cast<float>(b) + 0.5f) / kOct * N));
      const float v = stereoOn ? std::max(ui.frozenL[static_cast<size_t>(idx)], ui.frozenR[static_cast<size_t>(idx)])
                               : ui.frozenL[static_cast<size_t>(idx)];
      if (v <= botDb + 0.5f) continue;
      const float by = dbToY(v);
      cv.dl->AddRectFilled(ImVec2(p0.x + padL + static_cast<float>(b) * bw + cv.d(1.5f), by),
                           ImVec2(p0.x + padL + static_cast<float>(b + 1) * bw - cv.d(1.5f), p0.y + padT + ph),
                           theme::withAlpha(C.text, C.dark ? 0.055f : 0.06f), cv.d(1.0f));
    }

    // Tilt pivot reference guide through 1 kHz
    if (tilt > 0.05f) {
      const float refDb = topDb - range * 0.30f;
      const float yT0 = dbToY(refDb + tilt * static_cast<float>(std::log2(20.0 / 1000.0)) * 0.25f);
      const float yT1 = dbToY(refDb + tilt * static_cast<float>(std::log2(20000.0 / 1000.0)) * 0.25f);
      dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, yT0), ImVec2(p0.x + padL + pw, yT1), theme::withAlpha(purpleCol, 0.48f),
                       cv.d(3.0f), cv.d(3.0f), cv.d(1.0f));
    }

    // FFT Polylines (Left/Mono Amber, Stereo Right Cyan, Peak Hold Coral Rose)
    ImVec2 ptsL[N], ptsR[N], ptsPk[N];
    int pkIdx = 0;
    float pkVal = -200.0f;
    for (int k = 0; k < N; ++k) {
      const size_t kk = static_cast<size_t>(k);
      const float px = p0.x + padL + (static_cast<float>(k) + 0.5f) / static_cast<float>(N) * pw;
      ptsL[k] = ImVec2(px, dbToY(ui.frozenL[kk]));
      ptsR[k] = ImVec2(px, dbToY(ui.frozenR[kk]));
      ptsPk[k] = ImVec2(px, dbToY(ui.peaks[kk]));
      const float cand = peaksOn ? ui.peaks[kk] : (stereoOn ? std::max(ui.frozenL[kk], ui.frozenR[kk]) : ui.frozenL[kk]);
      if (cand > pkVal) {
        pkVal = cand;
        pkIdx = k;
      }
    }
    const float baseY = p0.y + padT + ph;
    if (stereoOn) {
      dusk::fillUnder(cv.dl, ptsR, N, baseY, C.mod, C.dark ? 0.14f : 0.10f, 0.0f, p0.y + padT);
      dusk::glowPoly(cv.dl, ptsR, N, C.mod, cv.d(1.35f), C.dark);
    }
    dusk::fillUnder(cv.dl, ptsL, N, baseY, C.hot, C.dark ? 0.24f : 0.16f, 0.0f, p0.y + padT);
    dusk::glowPoly(cv.dl, ptsL, N, C.hot, cv.d(1.65f), C.dark);
    if (peaksOn) cv.dl->AddPolyline(ptsPk, N, theme::withAlpha(roseCol, 0.88f), 0, cv.d(1.15f));

    // Peak crosshair & floating readout badge (follows mouse on hover, else tracks loudest peak)
    const ImVec2 mp = ImGui::GetIO().MousePos;
    const bool hovPlot = mp.x >= p0.x + padL && mp.x <= p0.x + padL + pw && mp.y >= p0.y + padT && mp.y <= p0.y + padT + ph;
    int showIdx = pkIdx;
    float showDb = pkVal;
    if (hovPlot) {
      const float u = std::clamp((mp.x - (p0.x + padL)) / pw, 0.0f, 1.0f);
      showIdx = std::clamp(static_cast<int>(u * static_cast<float>(N - 1)), 0, N - 1);
      showDb = peaksOn ? ui.peaks[static_cast<size_t>(showIdx)] : ui.frozenL[static_cast<size_t>(showIdx)];
    }
    if (showDb > botDb + 2.0f || hovPlot) {
      const double showHz = 20.0 * std::pow(1000.0, (static_cast<double>(showIdx) + 0.5) / static_cast<double>(N));
      const float cxPk = p0.x + padL + (static_cast<float>(showIdx) + 0.5f) / static_cast<float>(N) * pw;
      const float cyPk = dbToY(showDb);
      const ImU32 badgeCol = peaksOn ? roseCol : C.hot;
      dusk::dashedLine(cv.dl, ImVec2(cxPk, p0.y + padT), ImVec2(cxPk, baseY), theme::withAlpha(badgeCol, 0.38f), cv.d(2.0f), cv.d(3.0f));
      dusk::glowDot(cv.dl, ImVec2(cxPk, cyPk), cv.d(3.0f), badgeCol, C.dark);
      char pb[40];
      if (showHz >= 1000.0) std::snprintf(pb, sizeof pb, "%.2f kHz \xC2\xB7 %.1f dB", showHz / 1000.0, showDb);
      else std::snprintf(pb, sizeof pb, "%.0f Hz \xC2\xB7 %.1f dB", showHz, showDb);
      const float fsz = cv.font(7.8f);
      ImGui::PushFont(app().fontMonoBold, fsz);
      const ImVec2 pbs = ui::TextSizeExact(pb);
      const float bwB = pbs.x + cv.d(12.0f), bhB = cv.d(16.0f);
      const float bx = (cxPk + cv.d(10.0f) + bwB <= p0.x + padL + pw) ? (cxPk + cv.d(10.0f)) : (cxPk - cv.d(10.0f) - bwB);
      const float by = std::clamp(cyPk - bhB * 0.5f, p0.y + padT + cv.d(2.0f), baseY - bhB - cv.d(2.0f));
      cv.dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bwB, by + bhB), theme::withAlpha(C.fieldBg, 0.92f), cv.d(3.0f));
      cv.dl->AddRect(ImVec2(bx, by), ImVec2(bx + bwB, by + bhB), theme::withAlpha(badgeCol, 0.62f), cv.d(3.0f), 0, 1.0f);
      cv.dl->AddText(ImVec2(bx + cv.d(6.0f), theme::textTop(ImGui::GetFont(), fsz, by, bhB)), badgeCol, pb);
      ImGui::PopFont();
    }

    // Top-inside spectrum legend & scale telemetry
    {
      const float fsz = cv.font(7.4f);
      ImGui::PushFont(app().fontMonoBold, fsz);
      const char* leg = stereoOn ? (peaksOn ? "LEFT (AMBER) \xC2\xB7 RIGHT (CYAN) \xC2\xB7 PEAK HOLD (ROSE)"
                                            : "LEFT (AMBER) \xC2\xB7 RIGHT (CYAN) \xC2\xB7 1/3-OCT BARS")
                                 : (peaksOn ? "MONO (AMBER) \xC2\xB7 PEAK HOLD (ROSE) \xC2\xB7 1/3-OCT BARS"
                                            : "MONO (AMBER) \xC2\xB7 1/3-OCT BARS");
      cv.dl->AddText(ImVec2(p0.x + padL + cv.d(3.0f), p0.y + cv.d(5.0f)), C.textFaint, leg);
      char rtB[40];
      std::snprintf(rtB, sizeof rtB, "TILT +%.1f dB/OCT \xC2\xB7 %.0f dB", tilt, range);
      const ImVec2 rts = ui::TextSizeExact(rtB);
      cv.dl->AddText(ImVec2(p1.x - padR - rts.x, p0.y + cv.d(5.0f)), purpleCol, rtB);
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();
  };

  auto drawScopeWell = [&](float x, float y, float ww, float hh) {
    const auto sw = dusk::well(cv, x, y, ww, hh);
    const ImVec2 p0 = sw.first, p1 = sw.second;
    const float padL = cv.d(28.0f), padR = cv.d(10.0f), padT = cv.d(18.0f), padB = cv.d(14.0f);
    const float pw = std::max(1.0f, p1.x - p0.x - padL - padR);
    const float ph = std::max(1.0f, p1.y - p0.y - padT - padB);
    const float cy = p0.y + padT + ph * 0.5f;
    const float ampH = ph * 0.42f;
    const double winMs = 1024.0 * 1000.0 / sr;

    cv.dl->PushClipRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), true);
    dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, cy), ImVec2(p0.x + padL + pw, cy), C.gridLine, cv.d(2.5f), cv.d(3.0f));
    ImGui::PushFont(app().fontMono, cv.font(7.2f));
    for (int ms : {0, 5, 10, 15, 20}) {
      const float gx = p0.x + padL + static_cast<float>(std::clamp(static_cast<double>(ms) / winMs, 0.0, 1.0)) * pw;
      cv.dl->AddLine(ImVec2(gx, p0.y + padT), ImVec2(gx, p0.y + padT + ph), C.gridSub, 1.0f);
      char lb[12];
      std::snprintf(lb, sizeof lb, "%d ms", ms);
      const ImVec2 ls = ui::TextSizeExact(lb);
      const float tx = ms == 0 ? gx : ms >= 20 ? (gx - ls.x) : (gx - ls.x * 0.5f);
      cv.dl->AddText(ImVec2(tx, p1.y - cv.d(11.5f)), C.textFaint, lb);
    }
    const ImVec2 p1s = ui::TextSizeExact("+1"), z0s = ui::TextSizeExact("0"), m1s = ui::TextSizeExact("-1");
    cv.dl->AddText(ImVec2(p0.x + padL - cv.d(5.0f) - p1s.x, p0.y + padT), C.textFaint, "+1");
    cv.dl->AddText(ImVec2(p0.x + padL - cv.d(5.0f) - z0s.x, cy - z0s.y * 0.5f), C.textFaint, "0");
    cv.dl->AddText(ImVec2(p0.x + padL - cv.d(5.0f) - m1s.x, p0.y + padT + ph - m1s.y), C.textFaint, "-1");
    ImGui::PopFont();

    dusk::glowDot(cv.dl, ImVec2(p0.x + padL + cv.d(1.5f), cy), cv.d(2.2f), C.led, C.dark);

    if (ui.scopeValid) {
      size_t start = 0;
      for (size_t i = 1; i < 1024; ++i) {
        if (ui.scopeL[i - 1] < 0.0f && ui.scopeL[i] >= 0.0f) {
          start = i;
          break;
        }
      }
      constexpr int kPts = 256;
      ImVec2 ptsL[kPts], ptsR[kPts];
      const float g = static_cast<float>(dsp::dbToGain(gain));
      for (int i = 0; i < kPts; ++i) {
        const size_t sIdx = start + static_cast<size_t>(i * 4);
        const float px = p0.x + padL + (static_cast<float>(i) / static_cast<float>(kPts - 1)) * pw;
        ptsL[i] = ImVec2(px, cy - std::clamp(ui.scopeL[sIdx] * g, -1.0f, 1.0f) * ampH);
        ptsR[i] = ImVec2(px, cy - std::clamp(ui.scopeR[sIdx] * g, -1.0f, 1.0f) * ampH);
      }
      if (stereoOn) dusk::glowPoly(cv.dl, ptsR, kPts, C.mod, cv.d(1.25f), C.dark);
      dusk::glowPoly(cv.dl, ptsL, kPts, C.hot, cv.d(1.45f), C.dark);
    }

    ImGui::PushFont(app().fontMonoBold, cv.font(7.2f));
    char hdr[64], gTxt[24];
    std::snprintf(hdr, sizeof hdr, "%sOSCILLOSCOPE \xC2\xB7 %.1f ms", stereoOn ? "STEREO " : "", winMs);
    std::snprintf(gTxt, sizeof gTxt, "GAIN %+.1f dB", gain);
    cv.dl->AddText(ImVec2(p0.x + padL + cv.d(3.0f), p0.y + cv.d(4.0f)), C.textFaint, hdr);
    const ImVec2 gs = ui::TextSizeExact(gTxt);
    cv.dl->AddText(ImVec2(p1.x - padR - gs.x, p0.y + cv.d(4.0f)), C.led, gTxt);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  };

  auto drawCalibMeter = [&](float x, float y, float ww, float hh, float dbVal, float holdVal, const char* lbl, bool isRms) {
    const auto mw = dusk::well(cv, x, y, ww, hh);
    const ImVec2 p0 = mw.first, p1 = mw.second;
    const float mTop = 6.0f, mRange = 66.0f;  // +6 .. -60 dBFS
    auto normDb = [&](float db) { return std::clamp((db - (mTop - mRange)) / mRange, 0.0f, 1.0f); };
    const float pad = cv.d(2.0f);
    const float ix0 = p0.x + pad, ix1 = p1.x - pad, iy0 = p0.y + pad, iy1 = p1.y - pad;
    const float ih = std::max(1.0f, iy1 - iy0);
    const float frac = normDb(dbVal);
    if (frac > 0.005f) {
      const float bh = std::max(cv.d(2.0f), ih * frac);
      const float by0 = iy1 - bh;
      if (isRms) {
        cv.dl->AddRectFilled(ImVec2(ix0, by0), ImVec2(ix1, iy1), theme::withAlpha(C.mod, 0.85f), cv.d(1.5f));
      } else {
        cv.dl->AddRectFilled(ImVec2(ix0, by0), ImVec2(ix1, iy1), theme::withAlpha(C.led, 0.86f), cv.d(1.5f));
        const float yHot = iy1 - ih * normDb(-6.0f);
        if (by0 < yHot)
          cv.dl->AddRectFilled(ImVec2(ix0, by0), ImVec2(ix1, yHot), theme::withAlpha(C.hot, 0.92f), cv.d(1.0f));
        const float yRed = iy1 - ih * normDb(0.0f);
        if (by0 < yRed)
          cv.dl->AddRectFilled(ImVec2(ix0, by0), ImVec2(ix1, yRed), theme::withAlpha(C.danger, 0.95f), cv.d(1.0f));
      }
    }
    // Peak hold tick
    const float hFrac = normDb(holdVal);
    if (hFrac > 0.01f) {
      const float py = std::clamp(iy1 - ih * hFrac, iy0 + cv.d(1.0f), iy1 - cv.d(2.0f));
      cv.dl->AddRectFilled(ImVec2(ix0 - cv.d(0.5f), py), ImVec2(ix1 + cv.d(0.5f), py + cv.d(2.0f)), isRms ? C.mod : C.hot, cv.d(0.6f));
    }
    // 0 dBFS reference hairline
    const float y0db = iy1 - ih * normDb(0.0f);
    cv.dl->AddLine(ImVec2(p0.x, y0db), ImVec2(p1.x, y0db), theme::withAlpha(C.danger, 0.60f), 1.0f);

    // Label + numeric dBFS readout below meter
    const float cxm = (p0.x + p1.x) * 0.5f;
    ImGui::PushFont(app().fontMonoBold, cv.font(7.8f));
    const ImVec2 ls = ui::TextSizeExact(lbl);
    cv.dl->AddText(ImVec2(cxm - ls.x * 0.5f, p1.y + cv.d(4.0f)), C.textFaint, lbl);
    ImGui::PopFont();
    char vb[16];
    if (dbVal <= -99.0f) std::snprintf(vb, sizeof vb, "-inf");
    else std::snprintf(vb, sizeof vb, "%.1f", dbVal);
    ImGui::PushFont(app().fontMono, cv.font(8.4f));
    const ImVec2 vs = ui::TextSizeExact(vb);
    cv.dl->AddText(ImVec2(cxm - vs.x * 0.5f, p1.y + cv.d(15.0f)), isRms ? C.mod : C.textHi, vb);
    ImGui::PopFont();
  };

  auto drawCorrBar = [&](float x, float y, float ww, float hh, float valC) {
    const auto cw = dusk::well(cv, x, y, ww, hh);
    const ImVec2 p0 = cw.first, p1 = cw.second;
    const float mid = (p0.x + p1.x) * 0.5f;
    const float pad = cv.d(2.0f);
    cv.dl->AddRectFilled(ImVec2(p0.x + pad, p0.y + pad), ImVec2(mid, p1.y - pad), theme::withAlpha(C.danger, 0.12f), cv.d(1.5f));
    cv.dl->AddRectFilled(ImVec2(mid, p0.y + pad), ImVec2(p1.x - pad, p1.y - pad), theme::withAlpha(C.led, 0.11f), cv.d(1.5f));
    cv.dl->AddLine(ImVec2(mid, p0.y + 1.0f), ImVec2(mid, p1.y - 1.0f), C.textDim, 1.0f);
    const float cxv = std::clamp(mid + valC * ((p1.x - p0.x) * 0.45f), p0.x + cv.d(4.0f), p1.x - cv.d(4.0f));
    const ImU32 fc = valC < 0.0f ? C.danger : C.led;
    cv.dl->AddRectFilled(ImVec2(std::min(mid, cxv), p0.y + cv.d(3.0f)), ImVec2(std::max(mid, cxv), p1.y - cv.d(3.0f)),
                         theme::withAlpha(fc, 0.80f), cv.d(1.5f));
    cv.dl->AddRectFilled(ImVec2(cxv - cv.d(1.5f), p0.y + cv.d(1.5f)), ImVec2(cxv + cv.d(1.5f), p1.y - cv.d(1.5f)), C.textHi, cv.d(1.0f));
  };

  // ---- Main Left Column (x=12, y=48, w=638, h=376) switching cleanly across all 6 View modes
  char specTag[64];
  std::snprintf(specTag, sizeof specTag, "%s \xC2\xB7 %s%s", kViewCaps[mode], stereoOn ? "STEREO L/R" : "MONO",
                peaksOn ? " \xC2\xB7 PEAK HOLD" : "");

  if (mode == 0) {
    dusk::card(cv, 12, 48, 638, 376);
    dusk::caption(cv, 22, 57, 618, "SPECTRUM", specTag, C.hot);
    drawFftWell(22, 74, 618, 340);
  } else if (mode == 1) {
    dusk::card(cv, 12, 48, 638, 376);
    dusk::caption(cv, 22, 57, 618, stereoOn ? "TRIGGERED STEREO OSCILLOSCOPE" : "TRIGGERED OSCILLOSCOPE", kSmoothCaps[smoothIdx], C.mod);
    drawScopeWell(22, 74, 618, 340);
  } else if (mode == 2) {
    // Default Option A Flagship: Stacked Real-Time FFT + Triggered Stereo Oscilloscope
    dusk::card(cv, 12, 48, 638, 256);
    dusk::caption(cv, 22, 56, 618, "SPECTRUM", specTag, C.hot);
    drawFftWell(22, 72, 618, 222);

    dusk::card(cv, 12, 314, 638, 110);
    dusk::caption(cv, 22, 322, 618, stereoOn ? "TRIGGERED STEREO OSCILLOSCOPE" : "TRIGGERED OSCILLOSCOPE", kSmoothCaps[smoothIdx], C.mod);
    drawScopeWell(22, 338, 618, 76);
  } else if (mode == 3) {
    // Sonogram (scrolling log-Hz heatmap honoring Freeze, Gain, Range, Tilt, Smoothing)
    dusk::card(cv, 12, 48, 638, 376);
    dusk::caption(cv, 22, 57, 618, "SCROLLING LOG-HZ SONOGRAM (20 Hz\xE2\x80\x93" "20 kHz)", hold ? "FROZEN" : kSmoothCaps[smoothIdx],
                  hold ? roseCol : purpleCol);
    constexpr int kCols = 120, kRows = 64;
    if (static_cast<int>(ui.sono.size()) != kCols * kRows) ui.sono.assign(static_cast<size_t>(kCols * kRows), -120.0f);
    if (!hold) {
      ui.col = (ui.col + 1) % kCols;
      for (int r = 0; r < kRows; ++r) {
        const size_t bi = static_cast<size_t>(r * N / kRows);
        ui.sono[static_cast<size_t>(ui.col * kRows + r)] = stereoOn ? std::max(ui.frozenL[bi], ui.frozenR[bi]) : ui.frozenL[bi];
      }
    }
    const auto sw = dusk::well(cv, 22, 74, 618, 340);
    const ImVec2 p0 = sw.first, p1 = sw.second;
    const float padL = cv.d(36.0f), padR = cv.d(8.0f), padT = cv.d(10.0f), padB = cv.d(12.0f);
    const float pw = std::max(1.0f, p1.x - p0.x - padL - padR), ph = std::max(1.0f, p1.y - p0.y - padT - padB);
    const float cw = pw / static_cast<float>(kCols), rh = ph / static_cast<float>(kRows);
    cv.dl->PushClipRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), true);
    for (int c = 0; c < kCols; ++c) {
      const int src = (ui.col + 1 + c) % kCols;
      for (int r = 0; r < kRows; ++r) {
        const float v = std::clamp((ui.sono[static_cast<size_t>(src * kRows + r)] - botDb) / range, 0.0f, 1.0f);
        if (v < 0.04f) continue;
        ImU32 col = v < 0.45f ? theme::mix(C.wellBg, C.mod, v / 0.45f)
                              : v < 0.80f ? theme::mix(C.mod, C.hot, (v - 0.45f) / 0.35f)
                                          : theme::mix(C.hot, roseCol, (v - 0.80f) / 0.20f);
        const float px = p0.x + padL + static_cast<float>(c) * cw;
        const float py = p0.y + padT + ph - static_cast<float>(r + 1) * rh;
        cv.dl->AddRectFilled(ImVec2(px, py), ImVec2(px + cw + 0.6f, py + rh + 0.6f), col);
      }
    }
    ImGui::PushFont(app().fontMono, cv.font(7.6f));
    for (double f : {50.0, 200.0, 1000.0, 4000.0, 16000.0}) {
      const float u = static_cast<float>(std::log10(f / 20.0) / 3.0);
      const float gy = p0.y + padT + (1.0f - u) * ph;
      dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, gy), ImVec2(p0.x + padL + pw, gy), C.gridSub, cv.d(2.0f), cv.d(3.5f));
      char lb[12];
      if (f >= 1000.0) std::snprintf(lb, sizeof lb, "%.0fk", f / 1000.0);
      else std::snprintf(lb, sizeof lb, "%.0f", f);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(p0.x + padL - cv.d(5.0f) - ls.x, gy - ls.y * 0.5f), f == 1000.0 ? purpleCol : C.textFaint, lb);
    }
    ImGui::PopFont();
    cv.dl->PopClipRect();
  } else if (mode == 4) {
    // Broadcast Calibrated Metering Console
    dusk::card(cv, 12, 48, 638, 376);
    dusk::caption(cv, 22, 57, 618, "CALIBRATED LEVEL & DYNAMIC RANGE METERS", "PEAK L / R \xC2\xB7 RMS \xC2\xB7 CREST", C.led);
    const auto mw = dusk::well(cv, 22, 74, 618, 340);
    const ImVec2 p0 = mw.first, p1 = mw.second;
    const float padT = cv.d(18.0f), padB = cv.d(42.0f);
    const float mh = p1.y - p0.y - padT - padB;
    const float mTop = 6.0f, mRange = 66.0f;
    ImGui::PushFont(app().fontMono, cv.font(8.2f));
    for (int db : {0, -6, -12, -18, -24, -36, -48, -60}) {
      const float frac = std::clamp((static_cast<float>(db) - (mTop - mRange)) / mRange, 0.0f, 1.0f);
      const float gy = p0.y + padT + (1.0f - frac) * mh;
      dusk::dashedLine(cv.dl, ImVec2(p0.x + cv.d(46.0f), gy), ImVec2(p1.x - cv.d(16.0f), gy),
                       db == 0 ? theme::withAlpha(C.danger, 0.45f) : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[12];
      std::snprintf(lb, sizeof lb, "%d", db);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(p0.x + cv.d(40.0f) - ls.x, gy - ls.y * 0.5f), db == 0 ? C.danger : C.textFaint, lb);
    }
    ImGui::PopFont();
    drawCalibMeter(104, 92, 68, 268, pkL + gain, ui.pkLHold + gain, "PEAK L", false);
    drawCalibMeter(226, 92, 68, 268, pkR + gain, ui.pkRHold + gain, "PEAK R", false);
    drawCalibMeter(348, 92, 68, 268, rmsDb + gain, ui.rmsHold + gain, "RMS", true);
    // Right summary readouts inside Meter view
    char cB[24], bB[24], gB[24];
    std::snprintf(cB, sizeof cB, hasAudio ? "%.1f dB" : "-- dB", crestDb);
    if (!hasAudio || std::fabs(balDb) < 0.05f) std::snprintf(bB, sizeof bB, "0.0 dB C");
    else std::snprintf(bB, sizeof bB, "%.1f dB %c", std::fabs(balDb), balDb < 0.0f ? 'L' : 'R');
    std::snprintf(gB, sizeof gB, "%+.1f dB", gain);
    b9ReadoutBar(cv, 452, 112, 168, 28, "Crest Factor", cB, std::clamp(crestDb / 24.0f, 0.0f, 1.0f), false, C.hot);
    b9ReadoutBar(cv, 452, 150, 168, 28, "L/R Balance", bB, 0.5f + std::clamp(balDb / 12.0f, -0.5f, 0.5f), true, C.mod);
    b9ReadoutBar(cv, 452, 188, 168, 28, "Display Gain", gB, (gain + 24.0f) / 48.0f, true, purpleCol);
    char crB[16];
    std::snprintf(crB, sizeof crB, "%+.2f", corr);
    b9ReadoutBar(cv, 452, 226, 168, 28, "Correlation", crB, 0.5f + corr * 0.5f, true, corr < 0.0f ? C.danger : C.led);
  } else {
    // Stereo Imaging: Live Lissajous Stereo Vector Goniometer + Correlation & Balance
    dusk::card(cv, 12, 48, 638, 376);
    dusk::caption(cv, 22, 57, 618, "STEREO VECTOR GONIOMETER & PHASE INSPECTOR", "M/S \xC2\xB7 L/R \xC2\xB7 CORRELATION", C.mod);
    // Left Lissajous Goniometer well
    {
      const auto gw = dusk::well(cv, 22, 74, 336, 340);
      const ImVec2 p0 = gw.first, p1 = gw.second;
      const ImVec2 gc((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.52f);
      const float r = std::min(p1.x - p0.x, p1.y - p0.y) * 0.39f;
      const float d = r * 0.7071f;
      cv.dl->PushClipRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), true);
      cv.dl->AddCircle(gc, r, C.gridLine, 64, 1.0f);
      cv.dl->AddCircle(gc, r * 0.5f, C.gridSub, 48, 1.0f);
      cv.dl->AddLine(ImVec2(gc.x, gc.y - r), ImVec2(gc.x, gc.y + r), C.gridSub, 1.0f);
      cv.dl->AddLine(ImVec2(gc.x - r, gc.y), ImVec2(gc.x + r, gc.y), C.gridSub, 1.0f);
      cv.dl->AddLine(ImVec2(gc.x - d, gc.y - d), ImVec2(gc.x + d, gc.y + d), theme::withAlpha(C.hot, 0.25f), 1.0f);
      cv.dl->AddLine(ImVec2(gc.x + d, gc.y - d), ImVec2(gc.x - d, gc.y + d), theme::withAlpha(C.mod, 0.25f), 1.0f);

      if (ui.scopeValid) {
        constexpr int kPts = 256;
        ImVec2 pts[kPts];
        const float g = static_cast<float>(dsp::dbToGain(gain));
        for (int i = 0; i < kPts; ++i) {
          const size_t idx = 2048 - kPts * 2 + static_cast<size_t>(i * 2);
          const float lv = std::clamp(ui.scopeL[idx] * g, -1.2f, 1.2f);
          const float rv = std::clamp(ui.scopeR[idx] * g, -1.2f, 1.2f);
          const float mid = (lv + rv) * 0.7071f;
          const float side = (rv - lv) * 0.7071f;
          pts[i] = ImVec2(gc.x + side * r * 0.90f, gc.y - mid * r * 0.90f);
        }
        dusk::glowPoly(cv.dl, pts, kPts, C.mod, cv.d(1.25f), C.dark);
      }

      ImGui::PushFont(app().fontMonoBold, cv.font(8.2f));
      cv.dl->AddText(ImVec2(p0.x + cv.d(10.0f), p0.y + cv.d(8.0f)), C.textFaint, "STEREO VECTOR");
      cv.dl->AddText(ImVec2(gc.x - d - cv.d(12.0f), gc.y - d - cv.d(10.0f)), C.hot, "L");
      cv.dl->AddText(ImVec2(gc.x + d + cv.d(5.0f), gc.y - d - cv.d(10.0f)), C.mod, "R");
      cv.dl->AddText(ImVec2(gc.x - cv.d(3.5f), gc.y - r - cv.d(13.0f)), C.textFaint, "M");
      cv.dl->AddText(ImVec2(gc.x + r + cv.d(5.0f), gc.y - cv.d(5.0f)), C.textFaint, "S");
      ImGui::PopFont();
      cv.dl->PopClipRect();
    }
    // Right expanded Correlation + Balance inspector
    {
      dusk::caption(cv, 370, 82, 268, "PHASE CORRELATION", nullptr);
      char crB[16];
      std::snprintf(crB, sizeof crB, "%+.2f", corr);
      dusk::caption(cv, 370, 82, 268, "", crB, corr < 0.0f ? C.danger : C.led);
      drawCorrBar(370, 102, 268, 22, corr);
      ImGui::PushFont(app().fontMono, cv.font(8.0f));
      cv.dl->AddText(cv.p(370, 129), C.danger, "-1 OUT OF PHASE");
      const ImVec2 m1s = ui::TextSizeExact("MONO +1");
      cv.dl->AddText(ImVec2(cv.p(638, 129).x - m1s.x, cv.p(0, 129).y), C.led, "MONO +1");
      ImGui::PopFont();

      dusk::rule(cv, 370, 158, 268);
      char bB[24], plB[20], prB[20], rmsB[20];
      if (!hasAudio || std::fabs(balDb) < 0.05f) std::snprintf(bB, sizeof bB, "0.0 dB C");
      else std::snprintf(bB, sizeof bB, "%.1f dB %c", std::fabs(balDb), balDb < 0.0f ? 'L' : 'R');
      std::snprintf(plB, sizeof plB, pkL <= -99.0f ? "-inf dB" : "%.1f dB", pkL);
      std::snprintf(prB, sizeof prB, pkR <= -99.0f ? "-inf dB" : "%.1f dB", pkR);
      std::snprintf(rmsB, sizeof rmsB, rmsDb <= -99.0f ? "-inf dB" : "%.1f dB", rmsDb);
      b9ReadoutBar(cv, 370, 174, 268, 28, "L/R Balance", bB, 0.5f + std::clamp(balDb / 12.0f, -0.5f, 0.5f), true, C.mod);
      b9ReadoutBar(cv, 370, 212, 268, 28, "Peak Left", plB, std::clamp((pkL + 60.0f) / 66.0f, 0.0f, 1.0f), false, C.hot);
      b9ReadoutBar(cv, 370, 250, 268, 28, "Peak Right", prB, std::clamp((pkR + 60.0f) / 66.0f, 0.0f, 1.0f), false, C.mod);
      b9ReadoutBar(cv, 370, 288, 268, 28, "Stereo RMS", rmsB, std::clamp((rmsDb + 60.0f) / 66.0f, 0.0f, 1.0f), false, C.led);
    }
  }

  // ---- Right Column: Calibrated Meters & Phase Telemetry Tower (x=660, y=48, w=128, h=376)
  dusk::card(cv, 660, 48, 128, 376);
  dusk::cardStripe(cv, 660, 48, 128, C.led);
  dusk::caption(cv, 670, 59, 108, "METERS", "dB FS", C.led);
  drawCalibMeter(676, 82, 22, 166, pkL, ui.pkLHold, "PK L", false);
  drawCalibMeter(713, 82, 22, 166, pkR, ui.pkRHold, "PK R", false);
  drawCalibMeter(750, 82, 22, 166, rmsDb, ui.rmsHold, "RMS", true);

  dusk::rule(cv, 670, 282, 108);
  {
    char crB[16];
    std::snprintf(crB, sizeof crB, "%+.2f", corr);
    dusk::caption(cv, 670, 290, 108, "CORRELATION", crB, corr < 0.0f ? C.danger : C.led);
  }
  drawCorrBar(670, 305, 108, 14, corr);
  {
    ImGui::PushFont(app().fontMono, cv.font(7.6f));
    cv.dl->AddText(cv.p(670, 322), C.danger, "-1");
    const ImVec2 z0s = ui::TextSizeExact("0"), p1s = ui::TextSizeExact("+1");
    cv.dl->AddText(ImVec2(cv.p(724, 322).x - z0s.x * 0.5f, cv.p(0, 322).y), C.textFaint, "0");
    cv.dl->AddText(ImVec2(cv.p(778, 322).x - p1s.x, cv.p(0, 322).y), C.led, "+1");
    ImGui::PopFont();
  }

  dusk::rule(cv, 670, 338, 108);
  {
    char balB[20], crstB[20];
    if (!hasAudio || std::fabs(balDb) < 0.05f) std::snprintf(balB, sizeof balB, "0.0 dB C");
    else std::snprintf(balB, sizeof balB, "%.1f dB %c", std::fabs(balDb), balDb < 0.0f ? 'L' : 'R');
    if (hasAudio) std::snprintf(crstB, sizeof crstB, "%.1f dB", crestDb);
    else std::snprintf(crstB, sizeof crstB, "-- dB");
    b9ReadoutBar(cv, 670, 347, 108, 22, "Bal", balB, 0.5f + std::clamp(balDb / 12.0f, -0.5f, 0.5f), true, C.mod);
    b9ReadoutBar(cv, 670, 375, 108, 22, "Crest", crstB, std::clamp(crestDb / 24.0f, 0.0f, 1.0f), false, C.hot);
  }
  {
    ImGui::PushFont(app().fontMono, cv.font(7.6f));
    const char* ftr = "Peak \xC2\xB7 RMS \xC2\xB7 Phase";
    const ImVec2 fs = ui::TextSizeExact(ftr);
    cv.dl->AddText(ImVec2(cv.p(724, 0).x - fs.x * 0.5f, cv.p(0, 403).y), C.textDim, ftr);
    ImGui::PopFont();
  }

  // ---- Bottom Unified 8-Parameter Calibration Deck (x=12, y=434, w=776, h=92)
  dusk::card(cv, 12, 434, 776, 92, true);
  {
    char vwB[28];
    std::snprintf(vwB, sizeof vwB, "VIEW: %s", kViewCaps[mode]);
    dusk::caption(cv, 22, 443, 756, "SPECTRUM & DISPLAY CALIBRATION", vwB, C.hot);
  }
  dusk::knob(a, t, cv, AnzGain, 68, 459, 34, "Display Gain", 84, C.hot, false, [](double v) {
    char b[20];
    std::snprintf(b, sizeof b, "%+.1f dB", v);
    return std::string(b);
  });
  dusk::knob(a, t, cv, AnzRange, 159, 459, 34, "dB Range", 76, C.mod, false, [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f dB", v);
    return std::string(b);
  });
  dusk::knob(a, t, cv, AnzSlope, 250, 459, 34, "Tilt", 76, purpleCol, false, [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "+%.1f dB", v);
    return std::string(b);
  });
  dusk::vrule(cv, 304, 458, 56);
  dusk::caption(cv, 318, 460, 174, "SMOOTHING");
  dusk::tintSeg(a, t, cv, AnzSmoothing, 318, 474, 174, 24, kSmoothNames, 3, C.mod, 9.2f, dusk::TintOpts().tag(nullptr));
  {
    char decB[44];
    std::snprintf(decB, sizeof decB, "Decay Coefficient: %.2f (%s)", sm, kSmoothNames[smoothIdx]);
    ImGui::PushFont(app().fontMono, cv.font(8.0f));
    cv.dl->AddText(cv.p(318, 504), C.textDim, decB);
    ImGui::PopFont();
  }
  dusk::vrule(cv, 504, 458, 56);
  dusk::tintToggle(a, t, cv, AnzPeaks, 518, 463, 122, 23, "Peak Hold", roseCol, 9.1f, dusk::TintOpts().tag(nullptr));
  dusk::tintToggle(a, t, cv, AnzStereo, 518, 491, 122, 23, "Stereo L/R", C.mod, 9.1f, dusk::TintOpts().tag(nullptr));
  dusk::tintToggle(a, t, cv, AnzHold, 650, 463, 128, 51, "Freeze Display", roseCol, 9.4f, dusk::TintOpts().tag("deck_freeze"));

  dusk::end(cv);
}

}  // namespace

// The distortion's transfer curve as its editor draws it (K-112c: the Live device band draws it too).
double devview::distTransfer(const PluginState& st, double x) {
  using namespace pp;
  using namespace ed;
  const int mode = ival(st, DstMode);
  const double drive = dsp::dbToGain(val(st, DstDrive, 12) + (bval(st, DstExtreme) ? 40 : 0)), thr = dsp::dbToGain(val(st, DstThreshold));
  const double bias = val(st, DstColor) * 0.3;
  double v = x * std::min(drive, 40.0) + bias;
  switch (mode) {
    case 1: return std::clamp(v, -thr, thr);
    case 2: return thr * std::sin(v / thr);
    case 3: return v >= 0 ? 1 - std::exp(-v) : -(1 - std::exp(v * 1.4)) / 1.2;
    case 4: return thr * std::tanh(v / thr);
    case 5: {
      double av = std::fabs(v), f = std::fmod(av, 4 * thr), r = f < thr ? f : f < 3 * thr ? 2 * thr - f : f - 4 * thr;
      return v < 0 ? -r : r;
    }
    case 6: return v >= 0 ? std::tanh(v * 1.2) : std::tanh(v * 0.6) * 0.8;
    case 7: return std::fabs(v);
    default: return std::tanh(v);
  }
}

// B2: each editor's top bar on the plugin header row (b2ed strip pass): its design x range, centre line, pull.
const pui::HeaderPartsReg kHdrFlanger("gl.flanger", b2ed::stripParts<editorFlangerFl, 404, 774, 24, 50>);
const pui::HeaderPartsReg kHdrPhaser("gl.phaser", b2ed::stripParts<editorPhaserFl, 404, 774, 24, 40>);
const pui::HeaderPartsReg kHdrFilter("gl.filter", b2ed::stripParts<editorFilterFl, 600, 772, 24>);
const pui::HeaderPartsReg kHdrFreqShift("gl.freqshift", b2ed::stripParts<editorFreqShiftFl, 322, 778, 24, 40>);
const pui::HeaderPartsReg kHdrGeq("gl.geq", b2ed::stripParts<editorGeqFl, 336, 778, 24, 40>);
const pui::HeaderPartsReg kHdrTuner("gl.tuner", b2ed::stripParts<editorTunerFl, 20, 778, 24, 160>);
const pui::HeaderPartsReg kHdrGate("gl.gate", b2ed::stripParts<editorGateFl, 376, 778, 23, 30>);
const pui::HeaderPartsReg kHdrDist("gl.dist", b2ed::stripParts<editorDistFl, 424, 681, 22>);
const pui::HeaderPartsReg kHdrBitcrush("gl.bitcrush", b2ed::stripParts<editorBitcrush, 540, 776, 23>);
const pui::HeaderPartsReg kHdrLowLift("gl.lowlift", b2ed::stripParts<editorLowLiftFl, 18, 856, 24, 300>);
const pui::HeaderPartsReg kHdrAnalyzer("gl.analyzer", b2ed::stripParts<editorAnalyzerFl, 20, 778, 24, 100>);

// The bitcrusher's preview, small and without captions (K-112c: the Live device band).
void devview::crushView(App& a, const PluginTarget& t, ImVec2 p0, ImVec2 p1) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  crushPreview(a, t, *sp, p0, ImVec2(p1.x - p0.x, p1.y - p0.y), a.engine.sampleRate(), true);
}

// Entry point (called before the older built-in editors).
bool drawFlEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st) return false;
  const std::string& ty = st->type;
  if (ty == "gl.flanger") editorFlangerFl(a, t, width);
  else if (ty == "gl.phaser") editorPhaserFl(a, t, width);
  else if (ty == "gl.filter") editorFilterFl(a, t, width);
  else if (ty == "gl.freqshift") editorFreqShiftFl(a, t, width);
  else if (ty == "gl.geq") editorGeqFl(a, t, width);
  else if (ty == "gl.tuner") editorTunerFl(a, t, width);
  else if (ty == "gl.gate") editorGateFl(a, t, width);
  else if (ty == "gl.dist") editorDistFl(a, t, width);
  else if (ty == "gl.bitcrush") editorBitcrush(a, t, width);
  else if (ty == "gl.lowlift") editorLowLiftFl(a, t, width);
  else if (ty == "gl.analyzer") editorAnalyzerFl(a, t, width);
  else return false;
  return true;
}

}  // namespace gl
