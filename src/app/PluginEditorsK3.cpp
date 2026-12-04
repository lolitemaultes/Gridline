// Gridline — κ3 editors: the stereo / creative effects drawn at the reference
// form geometry with the skin kit (SkinKit.h + SkinForms.h): Balance (gl.utility),
// Auto Pan (gl.autopan), Stereo Matrix (gl.stereomatrix), Stereo Shaper
// (gl.stereo), Waveshaper, Chorus, Shaper / Love Filter, Time Gate.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include "XyPadMath.h"
#include "../core/I18n.h"
#include "../core/PluginBrand.h"
#include "../engine/Dsp.h"
#include "../engine/Effects.h"
#include "../engine/LiveGraph.h"
#include "../engine/Program.h"
#include "../engine/WaveCurve.h"
#include <map>
#include "DuskGridUi.h"
#include "DuskRowsUi.h"
#include "EnvEditor.h"
#include "../packs/dynamics/dynamics.h"
#include "../packs/spacefx/spacefx.h"
#include "../packs/utility/utility.h"
#include "DuskGridUi.h"
#include "PluginEditorsB2.h"
#include "PluginEditorsCommon.h"
#include "SmoothScrollUi.h"
#include "PluginEditorsK3.h"
#include "DuskGridUi.h"
#include "SkinForms.h"
#include "PluginSkin.h"

namespace gl {

namespace {

using namespace ed;
namespace sk = skin;
namespace fm = skin::forms;

float effectBand(App& a, const PluginTarget& t, int k, float dflt = -120.f) {
  if (t.isChannel()) return dflt;
  if (auto rt = a.builder.effectRuntime(t.owner, t.slot)) return rt->bands[k].load();
  return dflt;
}

// ======================================================================= Utility (592 x 320 design)
// Three equal columns on one grid (x 12 / 204 / 396, 184 wide, 8 apart), two rows of cards that share those
// edges: Balance (pan), the output level meter (the engine's own output peaks), Volume (gain); then Stereo
// image (width, mono, swap), Polarity and mute (invert and mute, each with the side it acts on), Pan law and
// DC. Inside the lower row both control rows sit on the same two baselines in every card.
void editorBalance(App& a, const PluginTarget& t, float width) {
  using namespace pp;
  constexpr float kW = 592, kH = 320;
  constexpr const char* kType = "gl.utility";
  ImGui::PushID(kType);
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const auto& C = cv.c;
  const ImU32 colPan = theme::litRole(theme::role::kPaint), colGain = theme::litRole(theme::role::kGraph), colImg = C.led,
              colPol = C.danger, colLaw = theme::litRole(theme::role::kLfo[0]);
  const duskr::Grid g{12, 568, 8, 3};
  duskr::titleBand(a, cv, kType, 0, 0, kW);

  // ---- top row (y 44..196)
  duskr::section(cv, g.left(0), 44, g.colW(), 152, "BALANCE", colPan);
  dusk::tintKnob(a, t, cv, UtlPan, g.centre(0), 72, 56, "Pan", g.colW() - 20, colPan);
  duskr::section(cv, g.left(2), 44, g.colW(), 152, "VOLUME", colGain);
  dusk::tintKnob(a, t, cv, UtlGain, g.centre(2), 72, 56, "Gain", g.colW() - 20, colGain);
  {  // the output peaks the engine measures after every setting (-60 .. +6 dBFS)
    const float dbL = effectBand(a, t, 0), dbR = effectBand(a, t, 1);
    char pk[24];
    const float top = std::max(dbL, dbR);
    if (top <= -59.5f) std::snprintf(pk, sizeof pk, "-inf");
    else std::snprintf(pk, sizeof pk, "%.1f dB", top);
    duskr::section(cv, g.left(1), 44, g.colW(), 152, "OUTPUT LEVEL", colGain, pk, top > 0.0f ? C.danger : C.textDim);
    auto [w0, w1] = dusk::well(cv, g.left(1) + 10, 64, g.colW() - 20, 122);
    const float sx = w0.x + cv.d(34.0f), barW = cv.d(22.0f), gap = cv.d(12.0f);
    const float y0 = w0.y + cv.d(10.0f), y1 = w1.y - cv.d(20.0f);
    auto yOf = [&](float db) { return y1 - (y1 - y0) * std::clamp((db + 60.0f) / 66.0f, 0.0f, 1.0f); };
    static const float kTicks[5] = {6, 0, -12, -24, -48};
    static const char* kTickL[5] = {"", "0", "-12", "-24", "-48"};  // +6 keeps its tick only (too near 0 for a label)
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int i = 0; i < 5; ++i) {
      const float y = yOf(kTicks[i]);
      const ImVec2 ts = ui::TextSizeExact(kTickL[i]);
      if (*kTickL[i]) cv.dl->AddText(ImVec2(sx - cv.d(8.0f) - ts.x, y - ts.y * 0.5f), C.textDim, kTickL[i]);
      cv.dl->AddLine(ImVec2(sx - cv.d(4.0f), y), ImVec2(sx + barW * 2 + gap + cv.d(4.0f), y), i == 1 ? C.gridLine : C.gridSub, 1.0f);
    }
    const float db[2] = {dbL, dbR};
    static const char* kSide[2] = {"L", "R"};
    for (int c = 0; c < 2; ++c) {
      const float bx = sx + c * (barW + gap);
      const ImVec2 b0(bx, y0), b1(bx + barW, y1);
      cv.dl->AddRectFilled(b0, b1, C.fieldBg, cv.d(2.0f));
      cv.dl->AddRect(b0, b1, C.fieldBorder, cv.d(2.0f), 0, 1.0f);
      const float yt = yOf(db[c]);
      if (db[c] > -59.5f && yt < y1 - 1.0f) {
        const float y0dB = yOf(0.0f);
        cv.dl->AddRectFilled(ImVec2(b0.x + 1.5f, std::max(yt, y0dB)), ImVec2(b1.x - 1.5f, y1 - 1.5f), C.meterLow, cv.d(1.5f));
        if (yt < y0dB) cv.dl->AddRectFilled(ImVec2(b0.x + 1.5f, yt), ImVec2(b1.x - 1.5f, y0dB), C.danger, cv.d(1.5f));
      }
      const ImVec2 ts = ui::TextSizeExact(kSide[c]);
      cv.dl->AddText(ImVec2(bx + (barW - ts.x) * 0.5f, y1 + cv.d(4.0f)), C.textDim, kSide[c]);
    }
    ImGui::PopFont();
  }

  // ---- bottom row (y 204..308): two control rows at y 236 and 270 in every card
  constexpr float kR1 = 236, kR2 = 270, kRh = 26;
  const bool mono = pui::paramValue(a, t, UtlMono) >= 0.5;
  {
    const float x = g.left(0) + 10, w = g.colW() - 20, hw = (w - 8) * 0.5f;
    duskr::section(cv, g.left(0), 204, g.colW(), 104, "STEREO IMAGE", colImg, mono ? "mono" : nullptr);
    dusk::valueBar(a, t, cv, UtlWidth, x, kR1, w, kRh, "Width", colImg);
    dusk::togglePill(a, t, cv, UtlMono, x, kR2, hw, kRh, "Mono", true, colImg);
    dusk::togglePill(a, t, cv, UtlSwap, x + hw + 8, kR2, hw, kRh, "Swap L/R", true, colImg);
  }
  {
    const float x = g.left(1) + 10, w = g.colW() - 20, lw = 72, sw = w - lw - 8;
    static const char* which[3] = {"Both", "L", "R"};
    duskr::section(cv, g.left(1), 204, g.colW(), 104, "POLARITY AND MUTE", colPol);
    dusk::togglePill(a, t, cv, UtlInvert, x, kR1, lw, kRh, "Invert", true, colPol);
    dusk::segSwitch(a, t, cv, UtlInvertMode, x + lw + 8, kR1, sw, kRh, which, 3);
    dusk::togglePill(a, t, cv, UtlMute, x, kR2, lw, kRh, "Mute", true, colPol);
    dusk::segSwitch(a, t, cv, UtlMuteChannel, x + lw + 8, kR2, sw, kRh, which, 3);
  }
  {
    const float x = g.left(2) + 10, w = g.colW() - 20;
    static const char* law[3] = {"Balance", "Power", "Folded"};
    duskr::section(cv, g.left(2), 204, g.colW(), 104, "PAN LAW AND DC", colLaw);
    dusk::segSwitch(a, t, cv, UtlPanLaw, x, kR1, w, kRh, law, 3, 9.6f);
    dusk::togglePill(a, t, cv, UtlDcRemove, x, kR2, w, kRh, "Remove DC", true, colLaw);
  }
  dusk::end(cv);
  ImGui::PopID();
}

// ======================================================================= Auto Pan (K-401 Batch 7 Option A)
// 800 x 528 Dusk Grid LFO Sweep Scope, Stereo Arc & XY Pad Lab preserving all 14 real parameters
// (9 Morph Sync active + 5 Reference Engine standby / active):
//   Top bar: Morph Sync / Reference engine switch, Tempo Sync toggle, phase badge, live rate readout, L/R meters
//   Row 1:   Synchronised L<->R LFO Pan (amber) & Volume Tremolo (cyan) sweep scope beside 180 deg Stereo
//            Soundstage Arc (L/R balance strip + live sweep needle) and interactive Pan x Vol XY pad (J-91)
//   Row 2:   LFO Shape & Timing (5 shapes, 7 synced beat divisions, Sync toggle, Rate Free, Phase),
//            Modulation Depth (Pan Amt, Vol Amt, Live L/R Gain bars), Static Center (Static Pan, Static Vol,
//            Sweep Range & Tremolo Floor readouts)
//   Row 3:   Calm bottom Reference Engine standby strip activating crisply in violet when Reference is selected.
double apShapeEval(int shape, double ph) {
  ph -= std::floor(ph);
  switch (shape) {
    case 1: return ph < 0.5 ? 4.0 * ph - 1.0 : 3.0 - 4.0 * ph;
    case 2: return ph < 0.5 ? 1.0 : -1.0;
    case 3: return 2.0 * ph - 1.0;
    case 4: return 1.0 - 2.0 * ph;
    default: return std::sin(dsp::kTwoPi * ph);
  }
}

bool apRefValueBar(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                   ImU32 accentCol, bool dimmed, const std::function<std::string(double)>& fmt) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double valNow = *cur;
  const double shown = pui::shownValue(a, pid, valNow);
  ImGui::PushID(param + 600);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##aprf", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamTrack(a, pid, *desc, valNow, p0.x, p1.x - p0.x, true);
  const double disp = changed ? valNow : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const float r = cv.d(3.0f);
  const ImU32 barCol = dimmed ? theme::withAlpha(accentCol, 0.40f) : accentCol;
  cv.dl->AddRectFilled(p0, p1, hov || act ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, act ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  if (norm > 0.002f) {
    const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f);
    cv.dl->AddRectFilled(ImVec2(bx0, p1.y - cv.d(2.6f)), ImVec2(bx0 + std::max(1.0f, bx1 - bx0) * norm, p1.y - cv.d(1.0f)),
                         theme::withAlpha(barCol, 0.86f), 1.0f);
  }
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  const float fsz = cv.font(8.8f);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(3.0f), p0.y), ImVec2(p1.x - cv.d(3.0f), p1.y), true);
  ImGui::PushFont(nullptr, fsz);
  const float ly = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - cv.d(1.4f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), ly), dimmed ? cv.c.textFaint : cv.c.textDim, label);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, fsz);
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  const float vy = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - cv.d(1.4f));
  cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - vsz.x, vy), act ? cv.c.textHi : dimmed ? cv.c.textFaint : accentCol, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

void editorPanOMatic(App& a, const PluginTarget& t, float width) {
  using namespace pp;
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 800.0f, kH = 528.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 38);
  const auto& C = cv.c;
  const auto& P = theme::pal();
  const ImU32 colRose = theme::mix(C.danger, theme::litRole(theme::role::kMute), 0.30f);
  const ImU32 colViolet = theme::litRole(theme::role::kLfo[0]);

  const bool classic = ed::bval(st, ApClassic, true);
  const int shape = std::clamp(ed::ival(st, ApShape, 0), 0, 4);
  const bool sync = ed::bval(st, ApSync, true);
  const int rateIdx = std::clamp(ed::ival(st, ApRate, 3), 0, 6);
  const double rateHz = std::clamp(static_cast<double>(ed::val(st, ApRateHz, 1.0f)), 0.05, 20.0);
  const double panAmt = std::clamp(static_cast<double>(ed::val(st, ApPan, 0.7f)), 0.0, 1.0);
  const double volAmt = std::clamp(static_cast<double>(ed::val(st, ApVolume, 0.0f)), 0.0, 1.0);
  const double phase = std::clamp(static_cast<double>(ed::val(st, ApPhase, 0.0f)), 0.0, 1.0);
  const double sPan = std::clamp(static_cast<double>(ed::val(st, ApStaticPan, 0.0f)), -1.0, 1.0);
  const double sVol = std::clamp(static_cast<double>(ed::val(st, ApStaticVol, 1.0f)), 0.0, 1.25);
  const int target = std::clamp(ed::ival(st, ApTarget, 0), 0, 2);
  const double refAmt = std::clamp(static_cast<double>(ed::val(st, ApAmount, 0.5f)), 0.0, 1.0);
  const double refSpd = std::clamp(static_cast<double>(ed::val(st, ApSpeedK, 27500.0f / 65536.0f)), 0.0, 55000.0 / 65536.0);
  const int lfoLaw = std::clamp(ed::ival(st, ApLfoLaw, 1), 0, 1);

  static const double kBeats[7] = {16.0, 8.0, 4.0, 2.0, 1.0, 0.5, 0.25};
  static const char* const kRateLbls[7] = {"4b", "2b", "1b", "1/2", "1/4", "1/8", "1/16"};
  static const char* const kShapeLbls[5] = {"Sine", "Tri", "Sq", "Saw\xE2\x86\x91", "Saw\xE2\x86\x93"};
  static const char* const kShapeCaps[5] = {"SINE", "TRI", "SQ", "SAW+", "SAW-"};
  const double tempo = std::max(20.0, a.doc.song().tempo);
  const double syncedHz = (tempo / 60.0) / kBeats[rateIdx];

  // Exact DSP evaluation for both Morph Sync & Reference Engine modes
  struct ApPoint {
    double pan = 0.0, vol = 1.0, gL = 1.0, gR = 1.0;
  };
  auto evalAt = [&](double uCycles) {
    ApPoint r;
    if (!classic) {
      const double ph = uCycles + phase;
      const double v = apShapeEval(shape, ph);
      r.pan = std::clamp(sPan + v * panAmt, -1.0, 1.0);
      r.vol = std::clamp((1.0 - volAmt * (0.5 - 0.5 * v)) * sVol, 0.0, 1.25);
      double pl = 1.0, pr = 1.0;
      dsp::panGains(r.pan, pl, pr);
      r.gL = pl * r.vol;
      r.gR = pr * r.vol;
    } else {
      const int cSh = std::clamp(shape, 0, 2);
      const double ph = uCycles - std::floor(uCycles);
      const double lfo = cSh == 1 ? (ph < 0.25 ? 4.0 * ph : ph < 0.75 ? 2.0 - 4.0 * ph : 4.0 * ph - 4.0)
                         : cSh == 2 ? (ph < 0.5 ? 1.0 : -1.0)
                                    : std::sin(dsp::kTwoPi * ph);
      const double g0 = sVol == 1.0 ? 1.0 : 0.1 * (std::pow(11.0, sVol) - 1.0);
      double p = sPan, g = g0;
      if (target == 1) p = std::clamp(p + refAmt * lfo, -1.0, 1.0);
      else if (target == 2) g = std::max(0.0, g + refAmt * 0.5 * lfo);
      r.pan = p;
      r.vol = std::clamp(std::log(10.0 * g + 1.0) / std::log(11.0), 0.0, 1.25);
      double pl = 1.0, pr = 1.0;
      dsp::panGains(r.pan, pl, pr);
      r.gL = pl * std::min(1.25, g);
      r.gR = pr * std::min(1.25, g);
    }
    return r;
  };

  // Live meter values reported by AutoPanFx::meters (pan -1..1, vol on knob's 0..1.25 scale)
  float livePan = static_cast<float>(sPan), liveVol = static_cast<float>(sVol);
  bool hasRt = false;
  if (!t.isChannel()) {
    if (auto rt = a.builder.effectRuntime(t.owner, t.slot)) {
      livePan = std::clamp(rt->bands[0].load(), -1.0f, 1.0f);
      liveVol = std::clamp(rt->bands[1].load(), 0.0f, 1.25f);
      hasRt = true;
    }
  }
  const double activeHz = classic ? std::clamp(0.15 + refSpd * 8.0, 0.1, 12.0) : (sync ? syncedHz : rateHz);
  // The scope's playhead follows the song position while the transport runs (stopped: it rests).
  double playU = 0.34;
  if (a.engine.playing()) {
    const double beats = a.engine.position() / std::max(1, a.doc.song().ppq);
    const double cyc = beats * 60.0 / std::max(1.0, tempo) * activeHz * 0.5;  // 2 cycles across scope
    playU = cyc - std::floor(cyc);
  }
  const ApPoint simNow = evalAt(playU * 2.0);
  const bool lfoMoving = (!classic && (panAmt > 1e-4 || volAmt > 1e-4)) || (classic && target > 0 && refAmt > 1e-4);
  const bool rtDeviated = hasRt && (std::fabs(livePan - sPan) > 0.005 || std::fabs(liveVol - sVol) > 0.005);
  const double curPan = rtDeviated ? static_cast<double>(livePan) : (lfoMoving ? simNow.pan : sPan);
  const double curVol = rtDeviated ? static_cast<double>(liveVol) : (lfoMoving ? simNow.vol : sVol);
  double curPl = 1.0, curPr = 1.0;
  dsp::panGains(curPan, curPl, curPr);
  const double curGL = curPl * curVol, curGR = curPr * curVol;

  const double effPanDepth = classic ? (target == 1 ? refAmt : 0.0) : panAmt;
  const double panMin = std::clamp(sPan - effPanDepth, -1.0, 1.0);
  const double panMax = std::clamp(sPan + effPanDepth, -1.0, 1.0);

  auto fmtPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
    return std::string(b);
  };
  auto fmtHz = [](double hz) {
    char b[20];
    std::snprintf(b, sizeof b, "%.2f Hz", hz);
    return std::string(b);
  };
  auto fmtDeg = [](double ph) {
    char b[20];
    std::snprintf(b, sizeof b, "%d deg", static_cast<int>(std::lround(ph * 360.0)));
    return std::string(b);
  };
  auto fmtPan = [](double p) {
    const int pct = static_cast<int>(std::lround(p * 100.0));
    if (pct == 0) return std::string("C");
    char b[20];
    std::snprintf(b, sizeof b, pct < 0 ? "-%d%% L" : "+%d%% R", std::abs(pct));
    return std::string(b);
  };
  auto fmtRefSpd = [](double sp) {
    char b[20];
    std::snprintf(b, sizeof b, "%.1f%%", sp * 100.0);
    return std::string(b);
  };

  // ---- Top Control Strip (y=8, h=30)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) {
    dusk::card(cv, 12, 8, 776, 30);
    dusk::caption(cv, 22, 18, 190, "STEREO LFO");
  }
  if (b2ed::items(t)) {

  // Morph Sync | Reference engine switch (maps 0 -> ApClassic=0, 1 -> ApClassic=1)
  {
    const ParamId cpid = t.pid(ApClassic);
    static const char* const kEngLbl[2] = {"Morph Sync", "Reference"};
    const float sx0 = 214.0f, sy0 = 12.0f, sw = 164.0f, sh = 22.0f;
    const float cw = sw * 0.5f, r = cv.d(3.0f);
    ImGui::PushID(ApClassic + 1000);
    for (int i = 0; i < 2; ++i) {
      const ImVec2 p0 = cv.p(sx0 + cw * static_cast<float>(i), sy0);
      const ImVec2 p1 = cv.p(sx0 + cw * static_cast<float>(i + 1) - (i == 0 ? 1.0f : 0.0f), sy0 + sh);
      ImGui::PushID(i);
      ImGui::SetCursorScreenPos(p0);
      const bool wantClassic = (i == 1);
      if (ImGui::InvisibleButton("##apeng", ImVec2(p1.x - p0.x, p1.y - p0.y)) && wantClassic != classic) {
        a.doc.setParam(cpid, wantClassic ? 1.0 : 0.0, false);
      }
      if (i == 0) pui::devItemHere(cpid);
      pui::paramMenuItem(a, cpid);
      const bool hov = ImGui::IsItemHovered(), on = (wantClassic == classic);
      const ImU32 tc = wantClassic ? colViolet : C.hot;
      if (on) {
        dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, tc, C.dark ? 0.24f : 0.16f),
                        theme::mix(P.surface900, tc, C.dark ? 0.15f : 0.10f), r);
        cv.dl->AddRect(p0, p1, theme::withAlpha(tc, C.dark ? 0.68f : 0.80f), r, 0, 1.0f);
        cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.5f), p1.y - cv.d(2.4f)), ImVec2(p1.x - cv.d(3.5f), p1.y - cv.d(0.8f)), tc, 1.0f);
      } else {
        dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
        cv.dl->AddRect(p0, p1, C.raisedBorder, r, 0, 1.0f);
      }
      ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(9.0f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.0f) : 0.0f)),
                        on ? tc : hov ? C.text : C.textDim, kEngLbl[i]);
      ImGui::PopFont();
      if (hov) a.setHint(wantClassic ? "Reference engine: classic single-target Pan/Volume LFO" : "Morph Sync engine: simultaneous Pan + Tremolo with Tempo Sync & Phase");
      ImGui::PopID();
    }
    ImGui::PopID();
  }

  dusk::tintToggle(a, t, cv, ApSync, 388, 12, 102, 22, "Tempo Sync", C.mod, 9.0f, dusk::TintOpts().dim(classic).salt(1100));

  // Phase badge
  {
    const ImVec2 b0 = cv.p(498, 14), b1 = cv.p(572, 32);
    const ImU32 bc = classic ? C.textFaint : colRose;
    cv.dl->AddRectFilled(b0, b1, theme::withAlpha(bc, C.dark ? 0.14f : 0.12f), cv.d(3.0f));
    cv.dl->AddRect(b0, b1, theme::withAlpha(bc, 0.45f), cv.d(3.0f), 0, 1.0f);
    char pb[24];
    std::snprintf(pb, sizeof pb, "\xCF\x86 %d deg", static_cast<int>(std::lround(phase * 360.0)));
    ImGui::PushFont(app().fontMonoBold, cv.font(8.4f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(8.4f), b0, b1, bc, pb);
    ImGui::PopFont();
  }

  // Live rate telemetry + L/R meters
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 40);
  {
    char rtBuf[36];
    if (classic) {
      static const char* const kTgt[3] = {"OFF", "PAN", "VOL"};
      std::snprintf(rtBuf, sizeof rtBuf, "REF %s \xC2\xB7 %.0f%%", kTgt[target], refSpd * 100.0);
    } else if (sync) {
      std::snprintf(rtBuf, sizeof rtBuf, "%s \xC2\xB7 %.2f Hz", kRateLbls[rateIdx], syncedHz);
    } else {
      std::snprintf(rtBuf, sizeof rtBuf, "FREE \xC2\xB7 %.2f Hz", rateHz);
    }
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const ImVec2 ts = ui::TextSizeExact(rtBuf);
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(9.0f), cv.p(0, 12).y, cv.d(22.0f));
    cv.dl->AddText(ImVec2(cv.p(756, 0).x - ts.x, ty), classic ? colViolet : C.textDim, rtBuf);
    ImGui::PopFont();
  }
  const float tapDb = dusk::tapPeakDb(t.tap(a));
  const float dbL = tapDb > -110.0f ? static_cast<float>(tapDb + dsp::gainToDb(std::max(0.01, curPl))) : -120.0f;
  const float dbR = tapDb > -110.0f ? static_cast<float>(tapDb + dsp::gainToDb(std::max(0.01, curPr))) : -120.0f;
  dusk::meterBar(cv, 764, 13, 6, 20, dbL, false, 48.0f);
  dusk::meterBar(cv, 773, 13, 6, 20, dbR, false, 48.0f);
  }
  if (b2ed::inStrip()) return;

  // ---- Row 1: Upper Visualiser Deck (y=46, h=216 -> 46..262)
  // Left Card: LFO Pan Sweep & Volume Tremolo Scope (x=12, w=452)
  dusk::card(cv, 12, 46, 452, 216);
  {
    const auto sw = dusk::well(cv, 20, 54, 436, 200);
    const ImVec2 vp0 = sw.first, vp1 = sw.second;
    const float vw = vp1.x - vp0.x, vh = vp1.y - vp0.y;
    const float padL = cv.d(34.0f), padR = cv.d(12.0f), padT = cv.d(21.0f), padB = cv.d(16.0f);
    const float pw = vw - padL - padR, ph = vh - padT - padB;
    auto panToY = [&](double p) { return vp0.y + padT + static_cast<float>((std::clamp(p, -1.0, 1.0) + 1.0) * 0.5) * ph; };
    auto volToY = [&](double v) { return vp0.y + padT + ph * (1.0f - static_cast<float>(std::clamp(v, 0.0, 1.25) / 1.25)); };

    const float yC = panToY(0.0), yStat = panToY(sPan), yLo = panToY(panMin), yHi = panToY(panMax);
    cv.dl->PushClipRect(ImVec2(vp0.x + 1.0f, vp0.y + 1.0f), ImVec2(vp1.x - 1.0f, vp1.y - 1.0f), true);

    // Shaded sweep depth corridor
    if (yHi > yLo + 1.0f)
      cv.dl->AddRectFilled(ImVec2(vp0.x + padL, yLo), ImVec2(vp0.x + padL + pw, yHi), theme::withAlpha(C.hot, C.dark ? 0.065f : 0.08f));

    // Beat / cycle grid
    ImGui::PushFont(app().fontMono, cv.font(6.5f));
    static const char* const kSyncGrid[5] = {"0", "1/4", "1/2", "3/4", "1 bar"};
    static const char* const kFreeGrid[5] = {"0", "0.5", "1.0", "1.5", "2 cyc"};
    for (int k = 0; k < 5; ++k) {
      const float u = static_cast<float>(k) * 0.25f;
      const float gx = vp0.x + padL + u * pw;
      cv.dl->AddLine(ImVec2(gx, vp0.y + padT), ImVec2(gx, vp0.y + padT + ph), k == 2 ? C.gridLine : C.gridSub, 1.0f);
      const char* lbl = (!classic && sync) ? kSyncGrid[k] : kFreeGrid[k];
      const ImVec2 ts = ui::TextSizeExact(lbl);
      const float tx = k == 0 ? gx : (k == 4 ? gx - ts.x : gx - ts.x * 0.5f);
      cv.dl->AddText(ImVec2(tx, vp1.y - cv.d(12.0f)), k == 2 ? C.textDim : C.textFaint, lbl);
    }
    // Horizontal L / C / R rails + static center guide
    dusk::dashedLine(cv.dl, ImVec2(vp0.x + padL, vp0.y + padT), ImVec2(vp0.x + padL + pw, vp0.y + padT), theme::withAlpha(C.hot, 0.22f), cv.d(2.0f),
                     cv.d(3.5f));
    dusk::dashedLine(cv.dl, ImVec2(vp0.x + padL, yC), ImVec2(vp0.x + padL + pw, yC), C.gridLine, cv.d(2.0f), cv.d(3.5f));
    dusk::dashedLine(cv.dl, ImVec2(vp0.x + padL, vp0.y + padT + ph), ImVec2(vp0.x + padL + pw, vp0.y + padT + ph), theme::withAlpha(C.mod, 0.22f),
                     cv.d(2.0f), cv.d(3.5f));
    dusk::dashedLine(cv.dl, ImVec2(vp0.x + padL, yStat), ImVec2(vp0.x + padL + pw, yStat), theme::withAlpha(C.textDim, 0.45f), cv.d(2.5f),
                     cv.d(2.5f));

    const ImVec2 lTs = ui::TextSizeExact("100 L"), cTs = ui::TextSizeExact("C"), rTs = ui::TextSizeExact("100 R");
    cv.dl->AddText(ImVec2(vp0.x + padL - cv.d(4.5f) - lTs.x, vp0.y + padT - cv.d(1.0f)), C.hot, "100 L");
    cv.dl->AddText(ImVec2(vp0.x + padL - cv.d(4.5f) - cTs.x, yC - cTs.y * 0.5f), C.textDim, "C");
    cv.dl->AddText(ImVec2(vp0.x + padL - cv.d(4.5f) - rTs.x, vp0.y + padT + ph - rTs.y + cv.d(1.0f)), C.mod, "100 R");
    ImGui::PopFont();

    // 2-cycle pan trajectory (amber) & volume tremolo overlay (dashed cyan)
    constexpr int kN = 144;
    ImVec2 panPts[kN + 1], volPts[kN + 1];
    for (int i = 0; i <= kN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kN);
      const float gx = vp0.x + padL + static_cast<float>(u) * pw;
      const ApPoint pt = evalAt(u * 2.0);
      panPts[i] = ImVec2(gx, panToY(pt.pan));
      volPts[i] = ImVec2(gx, volToY(pt.vol));
    }
    for (int i = 0; i < kN; i += 2) cv.dl->AddLine(volPts[i], volPts[i + 1], theme::withAlpha(C.mod, 0.78f), cv.d(1.25f));
    dusk::glowPoly(cv.dl, panPts, kN + 1, C.hot, cv.d(1.8f), C.dark);

    // Phase start dot (t=0, rose) & live playhead + lime orb locked directly onto the sweep curve
    const ApPoint startPt = evalAt(0.0);
    dusk::glowDot(cv.dl, ImVec2(vp0.x + padL + cv.d(1.5f), panToY(startPt.pan)), cv.d(2.5f), colRose, C.dark);
    double dispU = playU;
    if (rtDeviated && lfoMoving) {
      double bestErr = 1e9;
      for (int i = 0; i <= kN; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(kN);
        const ApPoint pt = evalAt(u * 2.0);
        const double err = std::fabs(pt.pan - curPan) * 2.0 + std::fabs(pt.vol - curVol);
        if (err < bestErr) {
          bestErr = err;
          dispU = u;
        }
      }
    }
    const ApPoint dotPt = evalAt(dispU * 2.0);
    const float px = vp0.x + padL + static_cast<float>(dispU) * pw;
    dusk::dashedLine(cv.dl, ImVec2(px, vp0.y + padT), ImVec2(px, vp0.y + padT + ph), theme::withAlpha(C.led, 0.72f), cv.d(2.0f), cv.d(2.0f));
    dusk::glowDot(cv.dl, ImVec2(px, panToY(dotPt.pan)), cv.d(3.3f), C.led, C.dark);

    // Scope header
    ImGui::PushFont(app().fontMonoBold, cv.font(6.8f));
    cv.dl->AddText(ImVec2(vp0.x + padL + cv.d(2.0f), vp0.y + cv.d(4.5f)), C.textFaint, "LFO PAN SWEEP (AMBER) \xC2\xB7 VOL TREMOLO (CYAN)");
    char hdrR[48];
    if (classic) {
      static const char* const kTgt[3] = {"OFF", "PAN", "VOL"};
      std::snprintf(hdrR, sizeof hdrR, "REF %s \xC2\xB7 %s \xC2\xB7 LAW %d", kTgt[target], kShapeCaps[std::min(shape, 2)], lfoLaw + 1);
    } else if (sync) {
      std::snprintf(hdrR, sizeof hdrR, "%s \xC2\xB7 %s SYNC \xC2\xB7 +%d deg", kShapeCaps[shape], kRateLbls[rateIdx],
                    static_cast<int>(std::lround(phase * 360.0)));
    } else {
      std::snprintf(hdrR, sizeof hdrR, "%s \xC2\xB7 %.2f Hz \xC2\xB7 +%d deg", kShapeCaps[shape], rateHz,
                    static_cast<int>(std::lround(phase * 360.0)));
    }
    const ImVec2 rts = ui::TextSizeExact(hdrR);
    cv.dl->AddText(ImVec2(vp1.x - padR - rts.x, vp0.y + cv.d(4.5f)), classic ? colViolet : C.hot, hdrR);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // Right Card: 180 deg Stereo Soundstage Arc + Interactive Pan x Vol XY Pad (x=472, w=316)
  dusk::card(cv, 472, 46, 316, 216);

  // Stereo Arc Well (x=480, y=54, w=162, h=200)
  {
    const auto aw = dusk::well(cv, 480, 54, 162, 200);
    const ImVec2 vp0 = aw.first, vp1 = aw.second;
    const float vw = vp1.x - vp0.x, vh = vp1.y - vp0.y;
    const float cx = vp0.x + vw * 0.5f;
    const float R = std::min(vw * 0.41f, vh - cv.d(84.0f));
    const float cy = vp0.y + vh * 0.68f + R * 0.14f;

    cv.dl->PushClipRect(ImVec2(vp0.x + 1.0f, vp0.y + 1.0f), ImVec2(vp1.x - 1.0f, vp1.y - 1.0f), true);

    // Header: STEREO ARC + live pan readout
    ImGui::PushFont(app().fontMonoBold, cv.font(6.8f));
    cv.dl->AddText(ImVec2(vp0.x + cv.d(8.0f), vp0.y + cv.d(4.5f)), C.textFaint, "STEREO ARC");
    const std::string pStr = fmtPan(curPan);
    const ImVec2 pts = ui::TextSizeExact(pStr.c_str());
    cv.dl->AddText(ImVec2(vp1.x - cv.d(8.0f) - pts.x, vp0.y + cv.d(4.5f)), C.led, pStr.c_str());
    ImGui::PopFont();

    // Upper L / R live gain balance bar
    {
      const float bx0 = vp0.x + cv.d(10.0f), bw = vw - cv.d(20.0f), by = vp0.y + cv.d(31.0f), bh = cv.d(6.0f);
      cv.dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx0 + bw, by + bh), C.fieldBg, cv.d(2.0f));
      const float midX = bx0 + bw * 0.5f;
      const float lW = (bw * 0.5f) * static_cast<float>(std::clamp(curGL / 1.25, 0.0, 1.0));
      const float rW = (bw * 0.5f) * static_cast<float>(std::clamp(curGR / 1.25, 0.0, 1.0));
      if (lW > 1.0f) cv.dl->AddRectFilled(ImVec2(midX - lW, by + cv.d(1.0f)), ImVec2(midX, by + bh - cv.d(1.0f)), theme::withAlpha(C.hot, 0.88f), 1.0f);
      if (rW > 1.0f) cv.dl->AddRectFilled(ImVec2(midX, by + cv.d(1.0f)), ImVec2(midX + rW, by + bh - cv.d(1.0f)), theme::withAlpha(C.mod, 0.88f), 1.0f);
      char lTxt[16], rTxt[16];
      std::snprintf(lTxt, sizeof lTxt, "L %d%%", static_cast<int>(std::lround(curGL * 100.0)));
      std::snprintf(rTxt, sizeof rTxt, "R %d%%", static_cast<int>(std::lround(curGR * 100.0)));
      ImGui::PushFont(app().fontMonoBold, cv.font(6.4f));
      cv.dl->AddText(ImVec2(bx0, by - cv.d(10.0f)), C.hot, lTxt);
      const ImVec2 rts = ui::TextSizeExact(rTxt);
      cv.dl->AddText(ImVec2(bx0 + bw - rts.x, by - cv.d(10.0f)), C.mod, rTxt);
      ImGui::PopFont();
    }

    // Semicircular soundstage arc (-pi .. 0 in screen coords: -pi=Left, -pi/2=Center top, 0=Right)
    constexpr float kPi = 3.14159265f;
    auto panToRad = [](double p) { return -kPi * 0.5f + static_cast<float>(std::clamp(p, -1.0, 1.0)) * (kPi * 0.5f); };
    cv.dl->PathArcTo(ImVec2(cx, cy), R * 0.55f, -kPi, 0.0f, 28);
    cv.dl->PathStroke(C.gridSub, 0, 1.0f);
    cv.dl->PathArcTo(ImVec2(cx, cy), R, -kPi, 0.0f, 36);
    cv.dl->PathStroke(C.gridLine, 0, 1.0f);
    dusk::dashedLine(cv.dl, ImVec2(cx - R, cy), ImVec2(cx + R, cy), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(cx, cy), ImVec2(cx, cy - R), C.gridSub, cv.d(2.0f), cv.d(3.0f));

    // Shaded stereo sweep wedge + glowing perimeter arc
    const float aMin = panToRad(panMin), aMax = panToRad(panMax);
    if (aMax - aMin > 0.02f) {
      constexpr int kSegs = 24;
      ImVec2 fan[kSegs + 2];
      fan[0] = ImVec2(cx, cy);
      for (int i = 0; i <= kSegs; ++i) {
        const float ang = aMin + (aMax - aMin) * (static_cast<float>(i) / static_cast<float>(kSegs));
        fan[i + 1] = ImVec2(cx + std::cos(ang) * R, cy + std::sin(ang) * R);
      }
      cv.dl->AddConvexPolyFilled(fan, kSegs + 2, theme::withAlpha(C.hot, C.dark ? 0.13f : 0.15f));
      if (C.dark) {
        cv.dl->PathArcTo(ImVec2(cx, cy), R, aMin, aMax, 28);
        cv.dl->PathStroke(theme::withAlpha(C.hot, 0.22f), 0, cv.d(4.4f));
      }
      cv.dl->PathArcTo(ImVec2(cx, cy), R, aMin, aMax, 28);
      cv.dl->PathStroke(C.hot, 0, cv.d(2.2f));
    }

    // Static center dashed spoke + hollow ring
    const float aStat = panToRad(sPan);
    const ImVec2 pSt(cx + std::cos(aStat) * R, cy + std::sin(aStat) * R);
    dusk::dashedLine(cv.dl, ImVec2(cx, cy), pSt, theme::withAlpha(C.textDim, 0.65f), cv.d(2.0f), cv.d(2.0f));
    cv.dl->AddCircleFilled(pSt, cv.d(3.3f), C.wellBg, 14);
    cv.dl->AddCircle(pSt, cv.d(3.3f), C.textHi, 14, cv.d(1.3f));

    // Live vector & glowing lime orb
    const float aNow = panToRad(curPan);
    const float rNow = R * static_cast<float>(std::clamp(curVol / 1.08, 0.18, 1.0));
    const ImVec2 pNow(cx + std::cos(aNow) * rNow, cy + std::sin(aNow) * rNow);
    cv.dl->AddLine(ImVec2(cx, cy), pNow, theme::withAlpha(C.led, 0.88f), cv.d(1.8f));
    dusk::glowDot(cv.dl, pNow, cv.d(3.7f), C.led, C.dark);
    cv.dl->AddCircleFilled(ImVec2(cx, cy), cv.d(2.4f), C.textDim, 12);

    // Perimeter labels (C elevated clear of static ring)
    ImGui::PushFont(app().fontMonoBold, cv.font(6.8f));
    const ImVec2 lTs = ui::TextSizeExact("L"), cTs = ui::TextSizeExact("C"), rTs = ui::TextSizeExact("R");
    cv.dl->AddText(ImVec2(cx - R - lTs.x * 0.5f, cy + cv.d(4.0f)), C.hot, "L");
    cv.dl->AddText(ImVec2(cx - cTs.x * 0.5f, cy - R - cv.d(15.5f)), C.textDim, "C");
    cv.dl->AddText(ImVec2(cx + R - rTs.x * 0.5f, cy + cv.d(4.0f)), C.mod, "R");
    ImGui::PopFont();

    // Bottom sweep readout
    char swBuf[40];
    if (effPanDepth > 0.005)
      std::snprintf(swBuf, sizeof swBuf, "SWEEP %s \xE2\x86\x94 %s", fmtPan(panMin).c_str(), fmtPan(panMax).c_str());
    else
      std::snprintf(swBuf, sizeof swBuf, "STATIC %s", fmtPan(sPan).c_str());
    ImGui::PushFont(app().fontMono, cv.font(6.2f));
    const ImVec2 sts = ui::TextSizeExact(swBuf);
    cv.dl->AddText(ImVec2(cx - sts.x * 0.5f, vp1.y - cv.d(12.5f)), C.textDim, swBuf);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // Interactive Pan x Vol XY Pad Well (x=648, y=54, w=132, h=200) — preserves J-91 xypad::toScreen/fromScreen!
  {
    const auto xw = dusk::well(cv, 648, 54, 132, 200);
    const ImVec2 vp0 = xw.first, vp1 = xw.second;
    const float padL = cv.d(10.0f), padR = cv.d(10.0f), padT = cv.d(19.0f), padB = cv.d(14.0f);
    const xypad::Rect pr{vp0.x + padL, vp0.y + padT, vp1.x - padR, vp1.y - padB};
    const float pw = pr.x1 - pr.x0, ph = pr.y1 - pr.y0;
    const float ringR = cv.d(4.6f), inset = ringR + std::max(1.0f, cv.d(1.2f));
    constexpr float kVmax = 1.25f;
    auto toScr = [&](double pan, double vol) {
      ImVec2 q;
      xypad::toScreen(pr, static_cast<float>((pan + 1.0) * 0.5), static_cast<float>(vol / kVmax), inset, q.x, q.y);
      return q;
    };

    ImGui::SetCursorScreenPos(ImVec2(pr.x0, pr.y0));
    ImGui::PushID("ap_xypad");
    ImGui::InvisibleButton("##pad", ImVec2(pw, ph));
    if (ImGui::IsItemActive()) {
      const ImVec2 mp = ImGui::GetIO().MousePos;
      float nx = 0.0f, ny = 0.0f;
      xypad::fromScreen(pr, mp.x, mp.y, inset, nx, ny);
      a.doc.setParam(t.pid(ApStaticPan), static_cast<double>(nx) * 2.0 - 1.0, true);
      a.doc.setParam(t.pid(ApStaticVol), static_cast<double>(ny) * kVmax, true);
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    if (ImGui::IsItemHovered()) a.setHint("Drag: static panning (L/R) and volume (up/down). Ring: static center; dot: live LFO position");
    ImGui::PopID();

    const PluginState now = *t.state(a.doc.song());
    const double curStaticPan = ed::val(now, ApStaticPan, 0.0f);
    const double curStaticVol = ed::val(now, ApStaticVol, 1.0f);

    cv.dl->PushClipRect(ImVec2(vp0.x + 1.0f, vp0.y + 1.0f), ImVec2(vp1.x - 1.0f, vp1.y - 1.0f), true);
    for (int k = 1; k < 4; ++k) {
      const float gx = pr.x0 + pw * static_cast<float>(k) / 4.0f;
      const float gy = pr.y0 + ph * static_cast<float>(k) / 4.0f;
      const ImU32 gc = k == 2 ? C.gridLine : C.gridSub;
      cv.dl->AddLine(ImVec2(gx, pr.y0), ImVec2(gx, pr.y1), gc, 1.0f);
      cv.dl->AddLine(ImVec2(pr.x0, gy), ImVec2(pr.x1, gy), gc, 1.0f);
    }
    // 100% unity volume dashed reference line
    const float yUnity = toScr(0.0, 1.0).y;
    dusk::dashedLine(cv.dl, ImVec2(pr.x0, yUnity), ImVec2(pr.x1, yUnity), theme::withAlpha(C.mod, 0.32f), cv.d(2.0f), cv.d(3.0f));

    // Coupled Pan x Volume trajectory curve
    constexpr int kTrajN = 48;
    ImVec2 tPts[kTrajN + 1];
    for (int i = 0; i <= kTrajN; ++i) {
      const ApPoint pt = evalAt(static_cast<double>(i) / static_cast<double>(kTrajN));
      tPts[i] = toScr(pt.pan, pt.vol);
    }
    dusk::glowPoly(cv.dl, tPts, kTrajN + 1, C.mod, cv.d(1.65f), C.dark);

    // Static center hollow ring & live dot (guaranteed inside pad via xypad::toScreen)
    cv.dl->AddCircle(toScr(curStaticPan, curStaticVol), ringR, C.textHi, 16, cv.d(1.4f));
    dusk::glowDot(cv.dl, toScr(curPan, curVol), cv.d(3.2f), C.hot, C.dark);

    ImGui::PushFont(app().fontMonoBold, cv.font(6.7f));
    cv.dl->AddText(ImVec2(vp0.x + cv.d(8.0f), vp0.y + cv.d(4.5f)), C.textFaint, "PAN \xC3\x97 VOL XY");
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(6.3f));
    const ImVec2 cTs = ui::TextSizeExact("C"), rTs = ui::TextSizeExact("R");
    cv.dl->AddText(ImVec2(pr.x0, vp1.y - cv.d(11.5f)), C.hot, "L");
    cv.dl->AddText(ImVec2(pr.x0 + pw * 0.5f - cTs.x * 0.5f, vp1.y - cv.d(11.5f)), C.textDim, "C");
    cv.dl->AddText(ImVec2(pr.x1 - rTs.x, vp1.y - cv.d(11.5f)), C.mod, "R");
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // ---- Row 2: Three Signal-Stage Cards (y=270, h=202 -> 270..472)
  // Card 1: LFO SHAPE & TIMING (x=12, w=290)
  dusk::card(cv, 12, 270, 290, 202);
  dusk::cardStripe(cv, 12, 270, 290, classic ? colViolet : C.hot);
  {
    char stBuf[24];
    if (classic) std::snprintf(stBuf, sizeof stBuf, "REF ENGINE");
    else if (sync) std::snprintf(stBuf, sizeof stBuf, "SYNCED %s", kRateLbls[rateIdx]);
    else std::snprintf(stBuf, sizeof stBuf, "FREE %.2f Hz", rateHz);
    dusk::caption(cv, 24, 281, 266, "LFO SHAPE & TIMING", stBuf, classic ? colViolet : C.hot);
  }
  dusk::tintSeg(a, t, cv, ApShape, 24, 299, 266, 21, kShapeLbls, 5, classic ? colViolet : C.hot, 8.8f, dusk::TintOpts().salt(100));
  {
    ImGui::PushFont(app().fontMonoBold, cv.font(7.9f));
    cv.dl->AddText(cv.p(24, 328), C.textFaint, "SYNCED BEAT RATE");
    ImGui::PopFont();
  }
  dusk::tintSeg(a, t, cv, ApRate, 24, 342, 266, 20, kRateLbls, 7, C.mod, 8.4f, dusk::TintOpts().dim(!sync || classic).salt(200));
  dusk::tintToggle(a, t, cv, ApSync, 24, 374, 86, 22, "Sync", C.mod, 9.0f, dusk::TintOpts().dim(classic).salt(300));
  {
    ImGui::PushFont(nullptr, cv.font(8.3f));
    cv.dl->AddText(cv.p(24, 405), C.textFaint, classic ? "Morph Sync controls" : (sync ? "Free rate active" : "Tempo sync off"));
    cv.dl->AddText(cv.p(24, 417), C.textFaint, classic ? "standby in Ref mode" : (sync ? "when Sync Off" : "using free Hz"));
    ImGui::PopFont();
  }
  dusk::knob(a, t, cv, ApRateHz, 156, 378, 36, "Rate (Free)", 78, (sync || classic) ? C.textFaint : C.mod, false, fmtHz);
  dusk::knob(a, t, cv, ApPhase, 244, 378, 36, "Phase", 78, classic ? C.textFaint : colRose, false, fmtDeg);

  // Card 2: MODULATION DEPTH (x=310, w=234)
  dusk::card(cv, 310, 270, 234, 202);
  dusk::cardStripe(cv, 310, 270, 234, classic ? C.textFaint : C.mod);
  dusk::caption(cv, 322, 281, 210, "MODULATION DEPTH", classic ? "REF ACTIVE" : "DUAL TARGET", classic ? colViolet : C.mod);
  dusk::knob(a, t, cv, ApPan, 374, 306, 44, "Pan Amount", 88, classic ? C.textFaint : C.hot, !classic, fmtPct);
  dusk::knob(a, t, cv, ApVolume, 480, 306, 44, "Vol Amount", 88, classic ? C.textFaint : C.mod, false, fmtPct);
  cv.dl->AddLine(cv.p(322, 392), cv.p(532, 392), C.gridLine, 1.0f);
  {
    char glBuf[16], grBuf[16];
    std::snprintf(glBuf, sizeof glBuf, "%d%%", static_cast<int>(std::lround(curGL * 100.0)));
    std::snprintf(grBuf, sizeof grBuf, "%d%%", static_cast<int>(std::lround(curGR * 100.0)));
    dusk::infoBar(cv, 322, 404, 210, 22, "Live L Gain", glBuf, static_cast<float>(std::clamp(curGL / 1.25, 0.0, 1.0)), C.hot, C.hot);
    dusk::infoBar(cv, 322, 434, 210, 22, "Live R Gain", grBuf, static_cast<float>(std::clamp(curGR / 1.25, 0.0, 1.0)), C.mod, C.mod);
  }

  // Card 3: STATIC CENTER (x=552, w=236)
  dusk::card(cv, 552, 270, 236, 202);
  dusk::cardStripe(cv, 552, 270, 236, C.led);
  {
    char scNote[32];
    std::snprintf(scNote, sizeof scNote, "%s \xC2\xB7 %d%%", fmtPan(sPan).c_str(), static_cast<int>(std::lround(sVol * 100.0)));
    dusk::caption(cv, 564, 281, 212, "STATIC CENTER", scNote, C.led);
  }
  dusk::knob(a, t, cv, ApStaticPan, 616, 306, 44, "Static Pan", 88, C.hot, false, fmtPan);
  dusk::knob(a, t, cv, ApStaticVol, 724, 306, 44, "Static Vol", 88, C.led, false, fmtPct);
  cv.dl->AddLine(cv.p(564, 392), cv.p(776, 392), C.gridLine, 1.0f);
  {
    char swBuf[36];
    if (effPanDepth > 0.005) std::snprintf(swBuf, sizeof swBuf, "%s .. %s", fmtPan(panMin).c_str(), fmtPan(panMax).c_str());
    else std::snprintf(swBuf, sizeof swBuf, "Static (%s)", fmtPan(sPan).c_str());
    dusk::infoBar(cv, 564, 404, 212, 22, "Sweep Range", swBuf, static_cast<float>(effPanDepth), C.hot, C.hot, 8.6f);

    const double floorLin = classic ? (target == 2 ? std::max(0.0, 1.0 - refAmt * 0.5) : 1.0) : std::max(0.0, 1.0 - volAmt);
    const double floorDb = floorLin > 1e-4 ? dsp::gainToDb(floorLin) : -60.0;
    char trBuf[32];
    if (floorLin < 0.995) std::snprintf(trBuf, sizeof trBuf, "%d%% (%.1f dB)", static_cast<int>(std::lround(floorLin * 100.0)), floorDb);
    else std::snprintf(trBuf, sizeof trBuf, "100%% (0.0 dB)");
    dusk::infoBar(cv, 564, 434, 212, 22, "Tremolo Floor", trBuf, static_cast<float>(floorLin), C.mod, C.mod, 8.6f);
  }

  // ---- Row 3: Calm Reference Engine Standby Strip (activates cleanly when Reference is selected) (y=480, h=38)
  {
    const ImVec2 p0 = cv.p(12, 480), p1 = cv.p(788, 518);
    const float r = cv.d(5.0f);
    if (classic) {
      dusk::card(cv, 12, 480, 776, 38, false);
      dusk::cardStripe(cv, 12, 480, 776, colViolet);
      cv.dl->AddRect(p0, p1, theme::withAlpha(colViolet, C.dark ? 0.55f : 0.72f), r, 0, 1.0f);
    } else {
      cv.dl->AddRectFilled(p0, p1, theme::mix(C.wellBg, C.cardBot, 0.55f), r);
      cv.dl->AddRect(p0, p1, C.cardBorder, r, 0, 1.0f);
    }
    dusk::tintToggle(a, t, cv, ApClassic, 20, 489, 96, 20, "Ref Engine", colViolet, 8.8f, dusk::TintOpts().salt(700));
    {
      ImGui::PushFont(nullptr, cv.font(8.6f));
      const float ty = theme::textTop(ImGui::GetFont(), cv.font(8.6f), cv.p(0, 489).y, cv.d(20.0f));
      cv.dl->AddText(ImVec2(cv.p(122, 0).x, ty), classic ? C.textDim : C.textFaint, "Target");
      cv.dl->AddText(ImVec2(cv.p(582, 0).x, ty), classic ? C.textDim : C.textFaint, "LFO Law");
      ImGui::PopFont();
    }
    static const char* const kRefTgt[3] = {"Off", "Pan", "Vol"};
    static const char* const kRefLaw[2] = {"1", "2"};
    dusk::tintSeg(a, t, cv, ApTarget, 160, 489, 118, 20, kRefTgt, 3, colViolet, 8.6f, dusk::TintOpts().dim(!classic).salt(800));
    apRefValueBar(a, t, cv, ApAmount, 286, 489, 134, 20, "LFO Amt", colViolet, !classic, fmtPct);
    apRefValueBar(a, t, cv, ApSpeedK, 428, 489, 146, 20, "LFO Spd", colViolet, !classic, fmtRefSpd);
    dusk::tintSeg(a, t, cv, ApLfoLaw, 632, 489, 60, 20, kRefLaw, 2, colViolet, 8.6f, dusk::TintOpts().dim(!classic).salt(900));
    {
      const char* status = classic ? "ACTIVE" : "STANDBY";
      ImGui::PushFont(app().fontMonoBold, cv.font(8.2f));
      const ImVec2 ts = ui::TextSizeExact(status);
      const float ty = theme::textTop(ImGui::GetFont(), cv.font(8.2f), cv.p(0, 489).y, cv.d(20.0f));
      cv.dl->AddText(ImVec2(cv.p(778, 0).x - ts.x, ty), classic ? colViolet : C.textFaint, status);
      ImGui::PopFont();
    }
  }

  dusk::end(cv);
}

// ======================================================================= Stereo Width (K-401 Batch 7 Option A: Dusk Grid)
// 840 x 550 Goniometer, Correlation & M/S Matrix Lab preserving all 18 real parameters:
//   - Top bar: Extended M/S / Reference mode switch, Pre/Post delay position, None/L/R/Both
//     polarity invert, live phase correlation badge, and L/R meters
//   - Upper hero stage: Lissajous Goniometer vectorscope (with mono-bass core & spread arc)
//     beside -1..+1 Phase Correlation meter + Mid/Side LR4 Bass-Mono & All-Pass Dephase Bode
//   - Lower 3 Dusk Grid cards: Mid/Side & Width, Haas Delay & Dephase (with Haas shift scope),
//     2x2 Matrix & Output, plus a calm Reference Engine standby strip that activates when
//     Reference mode is selected. 100% theme::pal() / theme::litRole(theme::role::k*) compliant.
void stSubCard(const dusk::Canvas& cv, float x, float y, float w, float h, bool active, ImU32 activeCol) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(5.0f);
  const ImU32 bg = cv.c.dark ? theme::mix(cv.c.stageBg, cv.c.cardBot, active ? 0.82f : 0.55f)
                             : theme::mix(cv.c.stageBg, cv.c.cardTop, active ? 0.85f : 0.55f);
  cv.dl->AddRectFilled(p0, p1, bg, r);
  if (active) dusk::cardStripe(cv, x, y, w, activeCol);
  cv.dl->AddRect(p0, p1, active ? theme::withAlpha(activeCol, cv.c.dark ? 0.62f : 0.78f) : cv.c.cardBorder, r, 0, 1.0f);
  audit::frame(p0, p1, "section");
}

void stReadoutPill(const dusk::Canvas& cv, float x, float y, float w, float h, const char* label, const char* value, float fillFrac,
                   ImU32 accentCol, bool dimmed) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(3.0f);
  const ImU32 fc = dimmed ? theme::mix(cv.c.textFaint, accentCol, 0.36f) : accentCol;
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, r, 0, 1.0f);
  const float cl = std::clamp(fillFrac, 0.0f, 1.0f);
  if (cl > 0.005f) {
    const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f);
    cv.dl->AddRectFilled(ImVec2(bx0, p1.y - cv.d(3.0f)), ImVec2(bx0 + std::max(1.0f, bx1 - bx0) * cl, p1.y - cv.d(1.0f)),
                         theme::withAlpha(fc, dimmed ? 0.42f : 0.86f), 1.0f);
  }
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(3.0f), p0.y), ImVec2(p1.x - cv.d(3.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(9.2f));
  const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.2f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), ly), dimmed ? cv.c.textFaint : cv.c.textDim, label);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(9.1f));
  const ImVec2 vs = ui::TextSizeExact(value);
  const float vy = theme::textTop(ImGui::GetFont(), cv.font(9.1f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - vs.x, vy), dimmed ? cv.c.textDim : fc, value);
  ImGui::PopFont();
  cv.dl->PopClipRect();
}

void stModeSwitch(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, bool classic,
                  ImU32 extCol, ImU32 refCol) {
  const ParamId pid = t.pid(param);
  const float cw = w * 0.5f, r = cv.d(3.0f);
  const auto& P = theme::pal();
  const char* const lbls[2] = {"Extended M/S", "Reference"};
  const ImU32 cols[2] = {extCol, refCol};
  ImGui::PushID(param);
  for (int i = 0; i < 2; ++i) {
    const bool on = (i == 0) ? !classic : classic;
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i == 0 ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##st_mode", ImVec2(p1.x - p0.x, p1.y - p0.y)) && !on)
      a.doc.setParam(pid, i == 0 ? 0.0 : 1.0, false);
    const bool hov = ImGui::IsItemHovered();
    pui::paramMenuItem(a, pid);
    if (i == 0) pui::devItemHere(pid);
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
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(9.2f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.2f), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                      on ? tc : hov ? cv.c.text : cv.c.textDim, lbls[i]);
    ImGui::PopFont();
    if (hov) {
      a.setHint(i == 0 ? "Extended M/S engine (2x2 matrix, Mid/Side, LR4 Bass-Mono, Haas delay, 2-stage AP dephase)"
                       : "Reference engine (classic stereo separation matrix, 0-500 ms phase delay, volume knob)");
    }
    ImGui::PopID();
  }
  ImGui::PopID();
}

void stValueBarTone(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                    ImU32 accentCol, bool dimmed, const std::function<std::string(double)>& fmt = {}) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return;
  double val = *cur;
  const double shown = pui::shownValue(a, pid, val);
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##svb", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamTrack(a, pid, *desc, val, p0.x, p1.x - p0.x, true);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const float r = cv.d(3.0f);
  const ImU32 fillCol = dimmed && !hov && !act ? theme::mix(cv.c.textFaint, accentCol, 0.36f) : accentCol;

  cv.dl->AddRectFilled(p0, p1, hov || act ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.28f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, act ? theme::withAlpha(accentCol, 0.80f) : cv.c.fieldBorder, r, 0, 1.0f);
  const bool bip = desc->min < 0.0 && desc->max > 0.0;
  const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f), bw = std::max(1.0f, bx1 - bx0);
  const float by0 = p1.y - cv.d(3.0f), by1 = p1.y - cv.d(1.0f);
  const float barAlpha = dimmed && !hov && !act ? 0.40f : 0.86f;
  if (bip) {
    const float z = bx0 + bw * static_cast<float>(desc->toNormalized(0.0));
    const float vx = bx0 + bw * norm;
    cv.dl->AddRectFilled(ImVec2(std::min(z, vx), by0), ImVec2(std::max(z, vx) + 1.0f, by1), theme::withAlpha(fillCol, barAlpha), 1.0f);
  } else if (norm > 0.002f) {
    cv.dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + bw * norm, by1), theme::withAlpha(fillCol, barAlpha), 1.0f);
  }

  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(2.0f), p0.y), ImVec2(p1.x - cv.d(2.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(9.2f));
  const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.2f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), ly), dimmed && !hov && !act ? cv.c.textFaint : cv.c.textDim, label);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(9.1f));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  const float vy = theme::textTop(ImGui::GetFont(), cv.font(9.1f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - vsz.x, vy), act ? cv.c.textHi : (dimmed && !hov ? cv.c.textDim : fillCol), vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
}

double stBqHpMag(double f, double fc) {
  constexpr double kQ = 0.7071067811865475;
  const double r = f / std::max(1.0, fc);
  const double r2 = r * r;
  return r2 / std::hypot(1.0 - r2, r / kQ);
}

double stAllpass2PhaseDeg(double f, double fc, double sr) {
  const double w = dsp::kPi * std::min(f, sr * 0.49) / sr;
  const double wc = dsp::kPi * std::min(fc, sr * 0.49) / sr;
  const double tw = std::tan(wc);
  const double a = (tw - 1.0) / (tw + 1.0);
  const double cw = std::cos(2.0 * w), sw = std::sin(2.0 * w);
  const double nr = a + cw, ni = -sw;
  const double dr = 1.0 + a * cw, di = -a * sw;
  const double ang = std::atan2(ni, nr) - std::atan2(di, dr);
  double deg = (2.0 * ang * 180.0) / dsp::kPi;
  while (deg > 0.0) deg -= 360.0;
  return deg;
}

void editorStereoEnhancer(App& a, const PluginTarget& t, float width) {
  using namespace pp;
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 840.0f, kH = 550.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 40);
  const auto& C = cv.c;
  const ImU32 roseCol = theme::mix(theme::litRole(theme::role::kLfo[7]), C.danger, 0.28f);
  const ImU32 violetCol = theme::mix(theme::litRole(theme::role::kLfo[0]), theme::litRole(theme::role::kSlice), 0.35f);
  const double sr = a.engine.sampleRate() > 0.0 ? a.engine.sampleRate() : 48000.0;

  // Read all 18 real parameters
  const float widthP = std::clamp(val(st, StWidth, 1.0f), 0.0f, 2.0f);
  const float midDb = std::clamp(val(st, StMid, 0.0f), -24.0f, 12.0f);
  const float sideDb = std::clamp(val(st, StSide, 0.0f), -24.0f, 12.0f);
  const float haasMs = std::clamp(val(st, StHaas, 0.0f), -30.0f, 30.0f);
  const float panP = std::clamp(val(st, StPan, 0.0f), -1.0f, 1.0f);
  const float llP = std::clamp(val(st, StLL, 1.0f), -2.0f, 2.0f);
  const float rrP = std::clamp(val(st, StRR, 1.0f), -2.0f, 2.0f);
  const float rlP = std::clamp(val(st, StRL, 0.0f), -2.0f, 2.0f);
  const float lrP = std::clamp(val(st, StLR, 0.0f), -2.0f, 2.0f);
  const int invMode = std::clamp(ival(st, StInvert, 0), 0, 3);
  const float dephP = std::clamp(val(st, StDephase, 0.0f), -1.0f, 1.0f);
  const bool fxAfter = ival(st, StFxPos, 1) == 1;
  const float monoHz = std::clamp(val(st, StMonoBelow, 10.0f), 10.0f, 1000.0f);
  const float volDb = std::clamp(val(st, StVolume, 0.0f), -24.0f, 6.0f);
  const float sepP = std::clamp(val(st, StSep, 0.0f), -1.0f, 1.0f);
  const float volKP = std::clamp(val(st, StVolK, 1.0f), 0.0f, 1.25f);
  const float phaseKP = std::clamp(val(st, StPhaseK, 0.0f), -1.0f, 1.0f);
  const bool classic = bval(st, StClassic, true);

  const double effWidth = classic ? std::max(0.0, 1.0 - 0.75 * static_cast<double>(sepP))
                                  : static_cast<double>(widthP) * (1.0 - static_cast<double>(sepP));
  const double dephHz = 20.0 * std::pow(1000.0, std::fabs(static_cast<double>(dephP)));
  const double refDelayMs = (std::pow(1001.0, std::fabs(static_cast<double>(phaseKP))) - 1.0) * 0.5;
  const double activeDelayMs = classic ? (phaseKP < 0.0f ? -refDelayMs : refDelayMs) : static_cast<double>(haasMs);
  const bool monoOn = !classic && monoHz > 10.5f;
  auto dimTone = [&](ImU32 col, bool standby) { return standby ? theme::mix(C.textFaint, col, 0.36f) : col; };

  // Deterministic stereo pad + mono sub-bass probe through exact StereoFx DSP (stack-only).
  constexpr int kSimN = 280;
  constexpr double kSimSr = 24000.0;
  float preL[kSimN], preR[kSimN], postL[kSimN], postR[kSimN];
  double corr = 1.0, midRmsDb = -12.0, sideRmsDb = -24.0;
  {
    const double midG = dsp::dbToGain(midDb);
    const double sideG = dsp::dbToGain(sideDb);
    const double volG = dsp::dbToGain(volDb);
    double pl = 1.0, pr = 1.0;
    dsp::panGains(panP, pl, pr);
    const double sL = (invMode == 1 || invMode == 3) ? -1.0 : 1.0;
    const double sR = (invMode == 2 || invMode == 3) ? -1.0 : 1.0;
    const double refSep = 0.75 * static_cast<double>(sepP);
    const double refG = std::fabs(static_cast<double>(volKP) - 1.0) < 1e-6 ? 1.0 : 0.1 * (std::pow(11.0, static_cast<double>(volKP)) - 1.0);
    double refLL = (1.0 - refSep * 0.5) * refG, refRR = refLL, refRL = refLL * refSep, refLR = refRL;
    if (panP < 0.0f) {
      refRR *= 1.0 + static_cast<double>(panP);
      refLR *= 1.0 + static_cast<double>(panP);
    } else {
      refLL *= 1.0 - static_cast<double>(panP);
      refRL *= 1.0 - static_cast<double>(panP);
    }
    refLL *= sL;
    refRL *= sL;
    refRR *= sR;
    refLR *= sR;

    const double delaySec = std::clamp(std::fabs(activeDelayMs), 0.0, 25.0) * 0.001;
    const double monoWeight = monoOn ? std::clamp((std::log10(static_cast<double>(monoHz)) - 1.0) / 1.5, 0.15, 1.0) : 0.0;
    double sumLR = 0.0, sumLL = 0.0, sumRR = 0.0, sumM2 = 0.0, sumS2 = 0.0;
    for (int i = 0; i < kSimN; ++i) {
      const double tm = static_cast<double>(i) / kSimSr;
      auto samplePair = [&](double tSec, double& outBass, double& outHiL, double& outHiR) {
        outBass = 0.56 * std::sin(dsp::kTwoPi * 64.0 * tSec) + 0.18 * std::sin(dsp::kTwoPi * 128.0 * tSec + 0.2);
        const double lead = 0.22 * std::sin(dsp::kTwoPi * 330.0 * tSec + 0.15);
        outHiL = lead + 0.24 * std::sin(dsp::kTwoPi * 240.0 * tSec) + 0.16 * std::sin(dsp::kTwoPi * 362.0 * tSec + 0.4) +
                 0.11 * std::sin(dsp::kTwoPi * 715.0 * tSec + 1.1);
        outHiR = lead + 0.24 * std::sin(dsp::kTwoPi * 240.0 * tSec + 0.35) + 0.16 * std::sin(dsp::kTwoPi * 359.0 * tSec - 0.28) +
                 0.11 * std::sin(dsp::kTwoPi * 719.0 * tSec - 0.55);
      };
      double b0 = 0.0, hL = 0.0, hR = 0.0;
      samplePair(tm, b0, hL, hR);
      const double l0 = b0 + hL, r0 = b0 + hR;
      preL[i] = static_cast<float>(l0);
      preR[i] = static_cast<float>(r0);

      double bD = 0.0, hLD = 0.0, hRD = 0.0;
      samplePair(tm - delaySec, bD, hLD, hRD);
      double l = l0, r = r0;
      double ol = 0.0, orr = 0.0;
      if (classic) {
        if (!fxAfter && delaySec > 1e-5) {
          if (activeDelayMs < 0.0) l = bD + hLD;
          else r = bD + hRD;
        }
        ol = refLL * l + refRL * r;
        orr = refRR * r + refLR * l;
        if (fxAfter && delaySec > 1e-5) {
          const double dL = refLL * (bD + hLD) + refRL * (bD + hRD);
          const double dR = refRR * (bD + hRD) + refLR * (bD + hLD);
          if (activeDelayMs < 0.0) ol = dL;
          else orr = dR;
        }
      } else {
        if (!fxAfter && delaySec > 1e-5) {
          if (activeDelayMs < 0.0) l = b0 + (1.0 - 0.35) * hL + 0.35 * hLD;
          else r = b0 + (1.0 - 0.35) * hR + 0.35 * hRD;
        }
        const double ml = (static_cast<double>(llP) * l + static_cast<double>(rlP) * r) * sL;
        const double mr = (static_cast<double>(rrP) * r + static_cast<double>(lrP) * l) * sR;
        const double m = (ml + mr) * 0.5 * midG;
        const double sdFull = (ml - mr) * 0.5 * sideG * effWidth;
        // LR4 mono-below keeps sub-bass locked to Mid while widening upper stereo shimmer
        const double sdBass = (sL * (llP + rlP) - sR * (rrP + lrP)) * 0.5 * b0 * sideG * effWidth;
        const double sd = sdFull - monoWeight * sdBass;
        ol = (m + sd) * pl * volG;
        orr = (m - sd) * pr * volG;
        if (fxAfter && delaySec > 1e-5) {
          const double sh = 0.16 * (activeDelayMs < 0.0 ? (hLD - hL) : (hRD - hR)) * volG;
          if (activeDelayMs < 0.0) ol += sh * pl;
          else orr += sh * pr;
        }
      }
      postL[i] = static_cast<float>(ol);
      postR[i] = static_cast<float>(orr);
      sumLR += ol * orr;
      sumLL += ol * ol;
      sumRR += orr * orr;
      const double mm = 0.5 * (ol + orr), ss = 0.5 * (ol - orr);
      sumM2 += mm * mm;
      sumS2 += ss * ss;
    }
    corr = std::clamp(sumLR / std::max(1e-9, std::sqrt(sumLL * sumRR)), -1.0, 1.0);
    midRmsDb = dsp::gainToDb(std::max(1e-6, std::sqrt(sumM2 / static_cast<double>(kSimN))));
    sideRmsDb = dsp::gainToDb(std::max(1e-6, std::sqrt(sumS2 / static_cast<double>(kSimN))));
  }
  const ImU32 corrCol = corr >= 0.25 ? C.led : corr >= 0.0 ? C.hot : roseCol;

  // ---- Top Mode & Metering Bar (y=8, h=32)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) dusk::card(cv, 12, 8, 816, 32);
  if (b2ed::items(t)) {
  {
    static const char* const kPosTop[2] = {"Pre", "Post"};
    static const char* const kInvTop[4] = {"None", "L", "R", "Both"};
    ImGui::PushID("st_top");
    stModeSwitch(a, t, cv, StClassic, 276, 13, 162, 22, classic, C.hot, violetCol);
    dusk::tintSeg(a, t, cv, StFxPos, 446, 13, 84, 22, kPosTop, 2, C.mod, 9.2f);
    dusk::tintSeg(a, t, cv, StInvert, 538, 13, 152, 22, kInvTop, 4, roseCol, 9.1f);
    ImGui::PopID();
  }
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 100);  // (the meter next to the switches on the header row)
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(cv, 802, 14, 15, 20, outDb, false, 48.0f);  // output level (the tap is mono)
  }
  if (b2ed::inStrip()) return;

  // ---- Upper Hero Visualiser Stage (y=48, h=222)
  // Left Hero Card: Lissajous Stereo Goniometer Vectorscope (x=12, w=256)
  dusk::card(cv, 12, 48, 256, 222, true);
  {
    const auto gw = dusk::well(cv, 20, 56, 240, 206);
    const ImVec2 p0 = gw.first, p1 = gw.second;
    const float ww = p1.x - p0.x, hh = p1.y - p0.y;
    const float padT = cv.d(22.0f), padB = cv.d(14.0f), padX = cv.d(14.0f);
    const float cx = p0.x + ww * 0.50f;
    const float cy = p0.y + padT + (hh - padT - padB) * 0.53f;
    const float R = std::min((ww - padX * 2.0f) * 0.415f, (hh - padT - padB) * 0.415f);
    const float d45 = R * 0.70710678f;

    cv.dl->PushClipRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), true);

    // Concentric rings & stereo diamond
    cv.dl->AddCircle(ImVec2(cx, cy), R * 0.5f, C.gridSub, 36, 1.0f);
    cv.dl->AddCircle(ImVec2(cx, cy), R, C.gridLine, 48, 1.0f);
    ImVec2 diam[4] = {ImVec2(cx, cy - R), ImVec2(cx + R, cy), ImVec2(cx, cy + R), ImVec2(cx - R, cy)};
    cv.dl->AddConvexPolyFilled(diam, 4, theme::withAlpha(C.mod, C.dark ? 0.04f : 0.06f));
    cv.dl->AddPolyline(diam, 4, C.gridLine, ImDrawFlags_Closed, 1.0f);

    // M/S & L/R axes
    dusk::dashedLine(cv.dl, ImVec2(cx, cy - R), ImVec2(cx, cy + R), theme::withAlpha(C.hot, 0.28f), cv.d(2.0f), cv.d(3.5f));
    dusk::dashedLine(cv.dl, ImVec2(cx - R, cy), ImVec2(cx + R, cy), theme::withAlpha(C.mod, 0.28f), cv.d(2.0f), cv.d(3.5f));
    cv.dl->AddLine(ImVec2(cx - d45, cy - d45), ImVec2(cx + d45, cy + d45), C.gridSub, 1.0f);
    cv.dl->AddLine(ImVec2(cx + d45, cy - d45), ImVec2(cx - d45, cy + d45), C.gridSub, 1.0f);

    // Perimeter effective-width spread arc along top of circle
    const float halfRad = static_cast<float>(std::min(72.0, 24.0 * effWidth) * dsp::kPi / 180.0);
    if (halfRad > 0.02f) {
      cv.dl->PathArcTo(ImVec2(cx, cy), R + cv.d(3.5f), -static_cast<float>(dsp::kPi * 0.5) - halfRad,
                       -static_cast<float>(dsp::kPi * 0.5) + halfRad, 28);
      cv.dl->PathStroke(theme::withAlpha(C.mod, 0.88f), 0, cv.d(2.2f));
    }

    // Axis labels
    ImGui::PushFont(app().fontMonoBold, cv.font(7.6f));
    auto drawAt = [&](float x, float y, const char* s, ImU32 col, float ax) {
      const ImVec2 ts = ui::TextSizeExact(s);
      cv.dl->AddText(ImVec2(x - ts.x * ax, y - ts.y * 0.5f), col, s);
    };
    drawAt(cx, cy - R - cv.d(11.0f), "M", C.hot, 0.5f);
    drawAt(cx - R - cv.d(5.0f), cy, "+S", C.mod, 1.0f);
    drawAt(cx + R + cv.d(5.0f), cy, "-S", C.mod, 0.0f);
    drawAt(cx - d45 - cv.d(5.0f), cy - d45 - cv.d(3.0f), "L", C.textDim, 1.0f);
    drawAt(cx + d45 + cv.d(5.0f), cy - d45 - cv.d(3.0f), "R", C.textDim, 0.0f);
    ImGui::PopFont();

    // Lissajous traces (dim pre-cloud + glowing cyan post-cloud)
    ImVec2 prePath[kSimN], postPath[kSimN];
    auto mapLR = [&](float l, float r) {
      const float sv = (r - l) * 0.5f;
      const float mv = (l + r) * 0.5f;
      return ImVec2(cx + std::clamp(sv * 1.15f, -1.04f, 1.04f) * R, cy - std::clamp(mv * 0.90f, -1.04f, 1.04f) * R);
    };
    for (int i = 0; i < kSimN; ++i) {
      prePath[i] = mapLR(preL[i], preR[i]);
      postPath[i] = mapLR(postL[i], postR[i]);
    }
    cv.dl->AddPolyline(prePath, kSimN, theme::withAlpha(C.textDim, 0.22f), 0, cv.d(0.9f));
    if (C.dark) cv.dl->AddPolyline(postPath, kSimN, theme::withAlpha(C.mod, 0.16f), 0, cv.d(2.8f));
    cv.dl->AddPolyline(postPath, kSimN, theme::withAlpha(C.mod, 0.84f), 0, cv.d(1.15f));

    // Glowing amber mono-bass core spine when Mono Below is active
    if (monoOn) {
      const float spineH = R * 0.56f;
      if (C.dark)
        cv.dl->AddLine(ImVec2(cx, cy - spineH), ImVec2(cx, cy + spineH), theme::withAlpha(C.hot, 0.26f), cv.d(4.0f));
      cv.dl->AddLine(ImVec2(cx, cy - spineH), ImVec2(cx, cy + spineH), C.hot, cv.d(1.7f));
    }

    // Header & footer captions inside Goniometer well
    ImGui::PushFont(app().fontMonoBold, cv.font(7.9f));
    cv.dl->AddText(ImVec2(p0.x + cv.d(9.0f), p0.y + cv.d(5.5f)), C.textFaint, "GONIOMETER \xC2\xB7 TEST SIGNAL");
    char effStr[20];
    std::snprintf(effStr, sizeof effStr, "%d%% EFF", static_cast<int>(std::lround(effWidth * 100.0)));
    const ImVec2 es = ui::TextSizeExact(effStr);
    cv.dl->AddText(ImVec2(p1.x - cv.d(9.0f) - es.x, p0.y + cv.d(5.5f)), C.mod, effStr);
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(7.4f));
    char foot[32];
    if (classic) std::snprintf(foot, sizeof foot, "REF ENGINE");
    else if (monoOn) std::snprintf(foot, sizeof foot, "MONO < %.0f Hz", monoHz);
    else std::snprintf(foot, sizeof foot, "FULL-BAND SIDE");
    cv.dl->AddText(ImVec2(p0.x + cv.d(9.0f), p1.y - cv.d(12.5f)), classic ? violetCol : C.hot, foot);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // Right Hero Card: Phase Correlation Bar + Bass-Mono LR4 & Dephase Bode (x=276, w=552)
  dusk::card(cv, 276, 48, 552, 222);

  // Upper Well: Horizontal Phase Correlation Meter (-1..+1) + M/S Energy
  {
    const auto cw = dusk::well(cv, 284, 56, 536, 46);
    const ImVec2 p0 = cw.first, p1 = cw.second;
    const float ww = p1.x - p0.x;
    const float padL = cv.d(12.0f), padR = cv.d(12.0f);
    const float barY = p0.y + cv.d(20.0f), barH = cv.d(10.0f), barW = std::max(1.0f, ww - padL - padR);
    auto cToX = [&](double v) { return p0.x + padL + static_cast<float>((std::clamp(v, -1.0, 1.0) + 1.0) * 0.5) * barW; };

    cv.dl->PushClipRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), true);
    cv.dl->AddRectFilled(ImVec2(p0.x + padL, barY), ImVec2(p0.x + padL + barW * 0.5f, barY + barH),
                         theme::withAlpha(roseCol, C.dark ? 0.18f : 0.22f), cv.d(2.0f));
    cv.dl->AddRectFilled(ImVec2(p0.x + padL + barW * 0.5f, barY), ImVec2(p0.x + padL + barW, barY + barH),
                         theme::withAlpha(C.led, C.dark ? 0.18f : 0.22f), cv.d(2.0f));
    cv.dl->AddRect(ImVec2(p0.x + padL, barY), ImVec2(p0.x + padL + barW, barY + barH), C.fieldBorder, cv.d(2.0f), 0, 1.0f);

    // Active fill from 0 to corr + glowing dot
    const float x0 = cToX(0.0), xC = cToX(corr);
    cv.dl->AddRectFilled(ImVec2(std::min(x0, xC), barY + cv.d(1.5f)),
                         ImVec2(std::max(x0, xC) + cv.d(1.0f), barY + barH - cv.d(1.5f)), theme::withAlpha(corrCol, 0.88f), cv.d(1.5f));
    dusk::glowDot(cv.dl, ImVec2(xC, barY + barH * 0.5f), cv.d(3.2f), corrCol, C.dark);

    // Scale ticks (-1, -0.5, 0, +0.5, +1)
    ImGui::PushFont(app().fontMono, cv.font(7.4f));
    static constexpr double kTicks[5] = {-1.0, -0.5, 0.0, 0.5, 1.0};
    static const char* const kTickLbl[5] = {"-1", "-0.5", "0", "+0.5", "+1"};
    for (int i = 0; i < 5; ++i) {
      const float tx = cToX(kTicks[i]);
      cv.dl->AddLine(ImVec2(tx, barY - cv.d(2.0f)), ImVec2(tx, barY + barH + cv.d(2.0f)),
                     i == 2 ? C.textHi : C.textFaint, i == 2 ? 1.2f : 0.9f);
      const ImVec2 ts = ui::TextSizeExact(kTickLbl[i]);
      const float lx = i == 0 ? tx : i == 4 ? tx - ts.x : tx - ts.x * 0.5f;
      const ImU32 tc = i < 2 ? roseCol : i > 2 ? C.led : C.textDim;
      cv.dl->AddText(ImVec2(lx, barY + barH + cv.d(2.0f)), tc, kTickLbl[i]);
    }
    ImGui::PopFont();

    // Header
    ImGui::PushFont(app().fontMonoBold, cv.font(7.9f));
    cv.dl->AddText(ImVec2(p0.x + padL, p0.y + cv.d(5.0f)), C.textFaint, "CORRELATION \xC2\xB7 TEST SIGNAL");
    char rHdr[72];
    const char* statusTag = corr >= 0.25 ? "MONO-SAFE" : corr >= 0.0 ? "WIDE" : "PHASE RISK";
    std::snprintf(rHdr, sizeof rHdr, "%+.2f %s \xC2\xB7 M %.1f / S %.1f dB", corr, statusTag, midRmsDb, sideRmsDb);
    const ImVec2 rs = ui::TextSizeExact(rHdr);
    cv.dl->AddText(ImVec2(p1.x - padR - rs.x, p0.y + cv.d(5.0f)), corrCol, rHdr);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // Lower Well: Mid / Side LR4 Bass-Mono & All-Pass Dephase Bode (x=284, y=108, w=536, h=154)
  {
    const auto bw = dusk::well(cv, 284, 108, 536, 154);
    const ImVec2 p0 = bw.first, p1 = bw.second;
    const float ww = p1.x - p0.x, hh = p1.y - p0.y;
    const float padL = cv.d(30.0f), padR = cv.d(12.0f), padT = cv.d(20.0f), padB = cv.d(16.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    constexpr double kFMin = 20.0, kFMax = 20000.0;
    const double logMin = std::log10(kFMin), logSpan = std::log10(kFMax) - logMin;
    auto fToX = [&](double f) {
      return p0.x + padL + static_cast<float>((std::log10(std::clamp(f, kFMin, kFMax)) - logMin) / logSpan) * pw;
    };
    auto dbToY = [&](double db) {
      return p0.y + padT + static_cast<float>(1.0 - (std::clamp(db, -24.0, 9.0) + 24.0) / 33.0) * ph;
    };

    cv.dl->PushClipRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), true);

    // Shaded Bass-Mono region when active
    const float xMono = fToX(monoHz);
    if (monoOn) {
      cv.dl->AddRectFilled(ImVec2(p0.x + padL, p0.y + padT), ImVec2(xMono, p0.y + padT + ph),
                           theme::withAlpha(C.hot, C.dark ? 0.08f : 0.11f));
      dusk::dashedLine(cv.dl, ImVec2(xMono, p0.y + padT), ImVec2(xMono, p0.y + padT + ph), theme::withAlpha(C.hot, 0.82f), cv.d(3.0f),
                       cv.d(2.5f), 1.1f);
    }

    // Frequency & dB grid
    ImGui::PushFont(app().fontMono, cv.font(7.5f));
    const double gridFreqs[5] = {50.0, monoOn ? static_cast<double>(monoHz) : 140.0, 500.0, 2000.0, 8000.0};
    for (int i = 0; i < 5; ++i) {
      const double f = gridFreqs[i];
      const float x = fToX(f);
      cv.dl->AddLine(ImVec2(x, p0.y + padT), ImVec2(x, p0.y + padT + ph), C.gridSub, 1.0f);
      char lb[16];
      if (f >= 1000.0) std::snprintf(lb, sizeof lb, "%.0fk", f / 1000.0);
      else std::snprintf(lb, sizeof lb, "%.0f", f);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(x - ls.x * 0.5f, p0.y + padT + ph + cv.d(2.5f)), (monoOn && i == 1) ? C.hot : C.textFaint, lb);
    }
    for (int db : {6, 0, -12, -24}) {
      const float y = dbToY(static_cast<double>(db));
      dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, y), ImVec2(p0.x + padL + pw, y), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f),
                       cv.d(3.5f));
      char lb[12];
      std::snprintf(lb, sizeof lb, db > 0 ? "+%d" : "%d", db);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(p0.x + padL - cv.d(4.0f) - ls.x, y - ls.y * 0.5f), C.textFaint, lb);
    }
    ImGui::PopFont();

    // Curves: Mid (amber), Side LR4 HPF (cyan + fill), and Dephase AP phase (dashed violet)
    constexpr int kN = 96;
    ImVec2 midPts[kN + 1], sidePts[kN + 1], phasePts[kN + 1];
    double midDispDb = static_cast<double>(midDb);
    double sideTotalDb = static_cast<double>(sideDb) + dsp::gainToDb(std::max(1e-4, effWidth));
    if (classic) {
      const double refSep = 0.75 * static_cast<double>(sepP);
      const double refG = std::fabs(static_cast<double>(volKP) - 1.0) < 1e-6 ? 1.0 : 0.1 * (std::pow(11.0, static_cast<double>(volKP)) - 1.0);
      const double mG = std::max(1e-4, std::fabs((1.0 + 0.5 * refSep) * refG));
      const double sG = std::max(1e-4, std::fabs((1.0 - 1.5 * refSep) * refG));
      midDispDb = dsp::gainToDb(mG);
      sideTotalDb = dsp::gainToDb(sG);
    }
    const bool dephActive = !classic && std::fabs(dephP) > 0.002f;
    for (int i = 0; i <= kN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kN);
      const double f = kFMin * std::pow(kFMax / kFMin, u);
      const float x = fToX(f);
      double sDb = sideTotalDb;
      if (monoOn) {
        const double hp2 = stBqHpMag(f, static_cast<double>(monoHz));
        sDb += dsp::gainToDb(std::max(1e-5, hp2 * hp2));
      }
      double phaseFrac = 0.0;
      if (dephActive) phaseFrac = std::fabs(stAllpass2PhaseDeg(f, dephHz, sr)) / 360.0;
      else if (classic && refDelayMs > 0.05) {
        const double cyc = f * refDelayMs * 0.001;
        phaseFrac = cyc / (cyc + 1.0);  // smooth monotonic unwrapped delay-phase response (zero aliasing wraps)
      }
      midPts[i] = ImVec2(x, dbToY(midDispDb));
      sidePts[i] = ImVec2(x, dbToY(sDb));
      phasePts[i] = ImVec2(x, p0.y + padT + ph * static_cast<float>(0.12 + 0.76 * phaseFrac));
    }
    if (dephActive || (classic && refDelayMs > 0.05)) {
      for (int i = 0; i < kN; i += 2)
        cv.dl->AddLine(phasePts[i], phasePts[i + 1], theme::withAlpha(violetCol, 0.76f), cv.d(1.2f));
    }
    dusk::fillUnder(cv.dl, sidePts, kN + 1, p0.y + padT + ph, C.mod, C.dark ? 0.24f : 0.18f, 0.01f, p0.y + padT);
    dusk::glowPoly(cv.dl, midPts, kN + 1, C.hot, cv.d(1.45f), C.dark);
    dusk::glowPoly(cv.dl, sidePts, kN + 1, C.mod, cv.d(1.85f), C.dark);
    if (monoOn) dusk::glowDot(cv.dl, ImVec2(xMono, dbToY(sideTotalDb - 6.0)), cv.d(3.0f), C.hot, C.dark);

    // Inline annotations & header
    ImGui::PushFont(app().fontMonoBold, cv.font(7.6f));
    if (monoOn) cv.dl->AddText(ImVec2(p0.x + padL + cv.d(6.0f), p0.y + padT + ph - cv.d(12.0f)), C.hot, "BASS MONO");
    char sideTag[28];
    std::snprintf(sideTag, sizeof sideTag, "SIDE %+.1f dB", sideTotalDb);
    const ImVec2 sts = ui::TextSizeExact(sideTag);
    const float syTag = std::clamp(dbToY(sideTotalDb) + cv.d(5.0f), p0.y + padT + cv.d(4.0f), p0.y + padT + ph - cv.d(13.0f));
    cv.dl->AddText(ImVec2(p1.x - padR - cv.d(4.0f) - sts.x, syTag), C.mod, sideTag);

    cv.dl->AddText(ImVec2(p0.x + padL, p0.y + cv.d(5.0f)), C.textFaint,
                   classic ? "REFERENCE SEPARATION & PHASE RESPONSE" : "MID / SIDE LR4 BASS-MONO & DEPHASE PHASE");
    char bRight[56];
    if (classic) std::snprintf(bRight, sizeof bRight, "SEP %+d%% \xC2\xB7 DELAY %.1f ms", static_cast<int>(std::lround(sepP * 100.0f)), refDelayMs);
    else std::snprintf(bRight, sizeof bRight, "HPF %.0f Hz \xC2\xB7 AP %.0f Hz", monoHz, dephHz);
    const ImVec2 brs = ui::TextSizeExact(bRight);
    cv.dl->AddText(ImVec2(p1.x - padR - brs.x, p0.y + cv.d(5.0f)), violetCol, bRight);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // ---- Middle 3 Dusk Grid Cards (y=278, h=218)
  auto fmtSignedPct = [](double v) {
    char b[20];
    std::snprintf(b, sizeof b, "%+.0f%%", v * 100.0);
    return std::string(b);
  };
  auto fmtUnsignedPct = [](double v) {
    char b[20];
    std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
    return std::string(b);
  };
  auto fmtSignedDb = [](double v) {
    char b[20];
    std::snprintf(b, sizeof b, "%+.1f dB", v);
    return std::string(b);
  };
  auto fmtSignedMs = [](double v) {
    char b[20];
    std::snprintf(b, sizeof b, "%+.1f ms", v);
    return std::string(b);
  };
  auto fmtHz = [](double v) {
    char b[20];
    if (v >= 1000.0) std::snprintf(b, sizeof b, "%.2f kHz", v / 1000.0);
    else std::snprintf(b, sizeof b, "%.0f Hz", v);
    return std::string(b);
  };

  // Card 1: MID / SIDE & WIDTH (x=12, w=276)
  dusk::card(cv, 12, 278, 276, 218);
  dusk::cardStripe(cv, 12, 278, 276, dimTone(C.hot, classic));
  {
    char cap[24];
    std::snprintf(cap, sizeof cap, "%d%% EFF", static_cast<int>(std::lround(effWidth * 100.0)));
    dusk::caption(cv, 24, 289, 252, "MID / SIDE & WIDTH", cap, dimTone(C.hot, classic));
  }
  dusk::knob(a, t, cv, StWidth, 60, 310, 36, "Width", 80, dimTone(C.hot, classic), !classic, fmtUnsignedPct);
  dusk::knob(a, t, cv, StSep, 150, 310, 36, "Separation", 80, C.mod, false, fmtSignedPct);
  dusk::knob(a, t, cv, StMonoBelow, 240, 310, 36, "Mono Below", 80, dimTone(C.hot, classic), false, fmtHz);
  dusk::rule(cv, 24, 386, 252);
  dusk::knob(a, t, cv, StMid, 64, 398, 34, "Mid Level", 76, dimTone(C.hot, classic), false, fmtSignedDb);
  dusk::knob(a, t, cv, StSide, 146, 398, 34, "Side Level", 76, dimTone(C.mod, classic), false, fmtSignedDb);
  {
    char effTxt[16];
    std::snprintf(effTxt, sizeof effTxt, "%d%%", static_cast<int>(std::lround(effWidth * 100.0)));
    stReadoutPill(cv, 196, 400, 80, 24, "Eff", effTxt, static_cast<float>(std::clamp(effWidth * 0.5, 0.0, 1.0)), C.mod, false);
    stReadoutPill(cv, 196, 432, 80, 24, "LPF", monoOn ? "LR4" : "OFF", monoOn ? 1.0f : 0.0f, C.hot, !monoOn);
  }

  // Card 2: HAAS DELAY & DEPHASE (x=296, w=252)
  dusk::card(cv, 296, 278, 252, 218);
  dusk::cardStripe(cv, 296, 278, 252, C.mod);
  dusk::caption(cv, 308, 289, 228, "HAAS DELAY & DEPHASE", fxAfter ? "POST MATRIX" : "PRE MATRIX", C.mod);
  dusk::knob(a, t, cv, StHaas, 362, 310, 38, "Haas Delay", 96, dimTone(C.mod, classic), false, fmtSignedMs);
  dusk::knob(a, t, cv, StDephase, 482, 310, 38, "Dephase", 96, dimTone(violetCol, classic), false, fmtSignedPct);
  {
    ImGui::PushFont(nullptr, cv.font(9.2f));
    const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.2f), cv.p(0, 385).y, cv.d(20.0f));
    cv.dl->AddText(ImVec2(cv.p(308, 0).x, ly), C.textDim, "Delay Pos");
    ImGui::PopFont();
    static const char* const kPosCard[2] = {"Before", "After"};
    ImGui::PushID("st_card2");
    dusk::tintSeg(a, t, cv, StFxPos, 374, 385, 162, 20, kPosCard, 2, C.mod, 9.1f);
    ImGui::PopID();
  }
  // Compact Haas / Phase Shift Wavelet Scope Well (x=308, y=413, w=228, h=74)
  {
    const auto hw = dusk::well(cv, 308, 413, 228, 74);
    const ImVec2 hp0 = hw.first, hp1 = hw.second;
    const float ww = hp1.x - hp0.x, hh = hp1.y - hp0.y;
    const float cy = hp0.y + hh * 0.57f;
    const float padL = cv.d(14.0f), padR = cv.d(10.0f), pw = std::max(1.0f, ww - padL - padR);

    cv.dl->PushClipRect(ImVec2(hp0.x + 1.0f, hp0.y + 1.0f), ImVec2(hp1.x - 1.0f, hp1.y - 1.0f), true);
    dusk::dashedLine(cv.dl, ImVec2(hp0.x + padL, cy), ImVec2(hp0.x + padL + pw, cy), C.gridSub, cv.d(2.0f), cv.d(3.5f));

    // Twin Gaussian wavelets (L amber, R cyan) shifted proportionally to activeDelayMs
    const double shiftNorm = std::clamp(activeDelayMs / (classic ? 80.0 : 24.0), -1.0, 1.0) * 0.18;
    const double cL = 0.44 - std::min(0.0, shiftNorm);
    const double cR = 0.44 + std::max(0.0, shiftNorm);
    constexpr int kWN = 72;
    ImVec2 ptsL[kWN + 1], ptsR[kWN + 1];
    for (int i = 0; i <= kWN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kWN);
      const float x = hp0.x + padL + static_cast<float>(u) * pw;
      const double dL = (u - cL) / 0.11, dR = (u - cR) / 0.11;
      const double wL = std::exp(-dL * dL) * std::sin((u - cL) * 34.0);
      const double wR = std::exp(-dR * dR) * std::sin((u - cR) * 34.0);
      ptsL[i] = ImVec2(x, cy - static_cast<float>(wL) * (hh * 0.32f));
      ptsR[i] = ImVec2(x, cy - static_cast<float>(wR) * (hh * 0.32f));
    }
    dusk::glowPoly(cv.dl, ptsL, kWN + 1, C.hot, cv.d(1.35f), C.dark);
    dusk::glowPoly(cv.dl, ptsR, kWN + 1, C.mod, cv.d(1.35f), C.dark);

    ImGui::PushFont(app().fontMonoBold, cv.font(7.5f));
    cv.dl->AddText(ImVec2(hp0.x + cv.d(7.0f), hp0.y + cv.d(4.5f)), C.textFaint, classic ? "PHASE SHIFT" : "HAAS SHIFT");
    char hs[36];
    if (std::fabs(activeDelayMs) < 0.05) std::snprintf(hs, sizeof hs, "0.0 ms \xC2\xB7 %s", fxAfter ? "POST" : "PRE");
    else std::snprintf(hs, sizeof hs, "%s %+.1f ms \xC2\xB7 %s", activeDelayMs < 0.0 ? "L" : "R", activeDelayMs, fxAfter ? "POST" : "PRE");
    const ImVec2 hss = ui::TextSizeExact(hs);
    cv.dl->AddText(ImVec2(hp1.x - cv.d(7.0f) - hss.x, hp0.y + cv.d(4.5f)), classic ? violetCol : C.mod, hs);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // Card 3: 2x2 MATRIX & OUTPUT (x=556, w=272)
  dusk::card(cv, 556, 278, 272, 218);
  dusk::cardStripe(cv, 556, 278, 272, C.led);
  {
    char cap[28];
    if (classic) std::snprintf(cap, sizeof cap, "%.0f%% REF", volKP * 100.0f);
    else std::snprintf(cap, sizeof cap, "%+.1f dB", volDb);
    dusk::caption(cv, 568, 289, 248, "2\xC3\x97" "2 MATRIX & OUTPUT", cap, C.led);
  }
  dusk::knob(a, t, cv, StLL, 598, 308, 30, "L \xE2\x86\x92 L", 60, dimTone(C.hot, classic), false, fmtSignedPct);
  dusk::knob(a, t, cv, StRL, 664, 308, 30, "R \xE2\x86\x92 L", 60, dimTone(C.mod, classic), false, fmtSignedPct);
  dusk::knob(a, t, cv, StLR, 598, 378, 30, "L \xE2\x86\x92 R", 60, dimTone(C.mod, classic), false, fmtSignedPct);
  dusk::knob(a, t, cv, StRR, 664, 378, 30, "R \xE2\x86\x92 R", 60, dimTone(C.hot, classic), false, fmtSignedPct);
  dusk::vrule(cv, 706, 308, 134);
  dusk::knob(a, t, cv, StPan, 766, 307, 32, "Pan", 88, C.textDim);
  dusk::knob(a, t, cv, StVolume, 766, 377, 32, "Volume", 88, dimTone(C.led, classic), false, fmtSignedDb);
  {
    ImGui::PushFont(nullptr, cv.font(9.2f));
    const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.2f), cv.p(0, 462).y, cv.d(20.0f));
    cv.dl->AddText(ImVec2(cv.p(568, 0).x, ly), C.textDim, "Invert");
    ImGui::PopFont();
    static const char* const kInvCard[4] = {"None", "Left", "Right", "Both"};
    ImGui::PushID("st_card3");
    dusk::tintSeg(a, t, cv, StInvert, 612, 462, 204, 20, kInvCard, 4, roseCol, 9.0f);
    ImGui::PopID();
  }

  // ---- Bottom Calm Reference Engine Standby / Active Strip (y=504, h=36)
  stSubCard(cv, 12, 504, 816, 36, classic, violetCol);
  {
    ImGui::PushFont(app().fontMonoBold, cv.font(8.8f));
    const float cyT = theme::textTop(ImGui::GetFont(), cv.font(8.8f), cv.p(0, 504).y, cv.d(36.0f));
    cv.dl->AddText(ImVec2(cv.p(24, 0).x, cyT), violetCol, "REFERENCE ENGINE");
    ImGui::PopFont();

    ImGui::PushID("st_ref");
    dusk::tintToggle(a, t, cv, StClassic, 144, 512, 100, 20, "Ref Engine", violetCol, 9.2f);
    stValueBarTone(a, t, cv, StVolK, 252, 512, 162, 20, "Volume (Ref)", violetCol, !classic, fmtUnsignedPct);
    auto fmtRefPhase = [](double pk) {
      const double ms = (std::pow(1001.0, std::fabs(pk)) - 1.0) * 0.5;
      char b[32];
      std::snprintf(b, sizeof b, "%+.0f%% \xC2\xB7 %.1f ms", pk * 100.0, ms);
      return std::string(b);
    };
    stValueBarTone(a, t, cv, StPhaseK, 422, 512, 206, 20, "Phase Offset (Ref)", violetCol, !classic, fmtRefPhase);
    ImGui::PopID();

    const char* refStatus = classic ? "REF ENGINE ACTIVE \xC2\xB7 0-500 ms" : "EXTENDED ACTIVE \xC2\xB7 REF STANDBY";
    ImGui::PushFont(app().fontMono, cv.font(8.5f));
    const ImVec2 rss = ui::TextSizeExact(refStatus);
    const float ry = theme::textTop(ImGui::GetFont(), cv.font(8.5f), cv.p(0, 504).y, cv.d(36.0f));
    cv.dl->AddText(ImVec2(cv.p(816, 0).x - rss.x, ry), classic ? violetCol : C.textFaint, refStatus);
    ImGui::PopFont();
  }

  dusk::end(cv);
}

// ======================================================================= Chorus
// K-401 Batch 2 Option C: Polar Phase Goniometer & Mastering Deck (780 x 576 Dusk Grid).
// Preserves all 18 real parameters (Reference 3V & Morph Engine).
double choRefWave(int waveIdx, double ph) {
  const double x = (ph - std::floor(ph)) * 2.0;  // [0, 2)
  const double sn = x < 1.0 ? 4.0 * x * (1.0 - x) : -4.0 * (2.0 - x) * (x - 1.0);
  const double ms = 0.78361 * (std::sin(dsp::kPi * x) + (std::sin(2.0 * dsp::kPi * x) + std::sin(3.0 * dsp::kPi * x)) / 3.0);
  double v = sn;
  if (waveIdx == 1) v = sn * sn * sn;
  else if (waveIdx == 2) v = ms;
  else if (waveIdx == 3) v = ms * ms * ms;
  return (std::clamp(v, -1.0, 1.0) + 1.0) * 0.5;
}

double choMorphWave(double ph, double shape) {
  ph -= std::floor(ph);
  const double sn = std::sin(dsp::kTwoPi * ph);
  const double tri = ph < 0.25 ? ph * 4.0 : ph < 0.75 ? 2.0 - ph * 4.0 : ph * 4.0 - 4.0;
  return sn * (1.0 - shape) + tri * shape;  // [-1, 1]
}

void choSegTone(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h,
                const char* const* labels, int count, ImU32 toneCol, float fontPt = 9.5f, bool dimmed = false) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return;
  const int n = count > 0 ? std::min(count, static_cast<int>(desc->choices.size())) : static_cast<int>(desc->choices.size());
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  ImGui::PushID(param);
  const float cw = w / static_cast<float>(n);
  const float r = cv.d(3.0f);
  const auto& P = theme::pal();
  const ImU32 activeCol = dimmed ? theme::mix(cv.c.textDim, toneCol, 0.45f) : toneCol;
  const ImU32 onTop = theme::mix(P.surface800, activeCol, cv.c.dark ? (dimmed ? 0.14f : 0.22f) : (dimmed ? 0.10f : 0.16f));
  const ImU32 onBot = theme::mix(P.surface900, activeCol, cv.c.dark ? (dimmed ? 0.08f : 0.14f) : (dimmed ? 0.06f : 0.10f));
  const ImU32 onBdr = theme::withAlpha(activeCol, cv.c.dark ? (dimmed ? 0.42f : 0.68f) : (dimmed ? 0.50f : 0.80f));
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##cseg", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur)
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
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(std::max(9.0f, fontPt)));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(std::max(9.0f, fontPt)), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                      on ? activeCol : hov ? cv.c.text : (dimmed ? cv.c.textFaint : cv.c.textDim), lbl);
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(i)]);
    ImGui::PopID();
  }
  ImGui::PopID();
}

void choEngineModeSwitch(App& a, const PluginTarget& t, const dusk::Canvas& cv, float x, float y, float w, float h, bool classic) {
  const ParamId pid = t.pid(pp::ChoClassic);
  const float cw = w * 0.5f, r = cv.d(3.0f);
  const auto& P = theme::pal();
  const char* const lbls[2] = {"Reference 3V", "Morph Engine"};
  const ImU32 cols[2] = {cv.c.led, cv.c.mod};
  ImGui::PushID("cho_top_eng");
  for (int i = 0; i < 2; ++i) {
    const bool on = (i == 0) ? classic : !classic;
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i == 0 ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##eng", ImVec2(p1.x - p0.x, p1.y - p0.y)) && !on)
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
    if (hov)
      a.setHint(i == 0 ? "Reference 3-voice unipolar chorus engine (independent waves & rates)"
                       : "Morph chorus engine (selectable voices, mix, feedback & sine-to-triangle LFO)");
    ImGui::PopID();
  }
  ImGui::PopID();
}

void editorChorus(App& a, const PluginTarget& t, float width) {
  using namespace pp;
  const PluginState st = *t.state(a.doc.song());
  constexpr float kChoW = 780.0f, kChoH = 576.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kChoW, kChoH, 40);
  const auto& C = cv.c;
  const ImU32 opViolet = theme::litRole(theme::role::kLfo[0]);
  const ImU32 vCol[3] = {C.hot, C.mod, C.led};

  const bool classic = ed::bval(st, ChoClassic, true);
  const bool wetOnly = ed::bval(st, ChoWetOnly, false);
  const float delayMs = ed::val(st, ChoDelay, 15.03f);
  const float depthMs = ed::val(st, ChoDepthMs, 2.25f);
  const float stereoNorm = std::clamp(ed::val(st, ChoStereo, 1.0f / 3.0f), 0.0f, 1.0f);
  const float stereoDeg = stereoNorm * 180.0f;
  const float rates[3] = {ed::val(st, ChoRate, 0.45f), ed::val(st, ChoRate2, 1.25f), ed::val(st, ChoRate3, 2.45f)};
  const int waves[3] = {std::clamp(ed::ival(st, ChoWave1), 0, 3), std::clamp(ed::ival(st, ChoWave2), 0, 3),
                        std::clamp(ed::ival(st, ChoWave3), 0, 3)};
  const int crossMode = std::clamp(ed::ival(st, ChoCrossMode, 1), 0, 2);
  const float crossHz = std::clamp(ed::val(st, ChoCrossFreq, 320.2f), 8.0f, 20000.0f);
  const float morphDepth = ed::val(st, ChoDepth, 0.5f);
  const float morphMix = ed::val(st, ChoMix, 0.5f);
  const float morphFb = ed::val(st, ChoFeedback, 0.0f);
  const float morphShape = ed::val(st, ChoShape, 0.0f);
  const int morphVoices = std::clamp(ed::ival(st, ChoVoices) + 1, 1, 3);
  const int activeVoices = classic ? 3 : morphVoices;
  const double animT = 0.0;  // the voices' LFO phases are not published: drawn at a fixed phase, not a clock-driven animation

  // ---- Top Mode & Metering Bar (y=8, h=32)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) {
    dusk::card(cv, 12, 8, 756, 32);
    dusk::caption(cv, 22, 19, 360, "3-VOICE STEREO MODULATION");
  }
  if (b2ed::items(t)) {
  choEngineModeSwitch(a, t, cv, 434, 13, 196, 22, classic);
  ImGui::PushID("cho_top_wet");
  dusk::togglePill(a, t, cv, ChoWetOnly, 638, 13, 92, 22, "Wet Only", true, C.led);
  ImGui::PopID();
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(cv, 741, 14, 10, 20, outDb, false, 48.0f);  // one bar: the tap is mono
  }
  if (b2ed::inStrip()) return;

  // ---- Upper Visualiser Row (y=48..276, h=228)
  // Left Hero: Circular Polar Stereo Phase Goniometer (x=12, w=256, h=228)
  dusk::card(cv, 12, 48, 256, 228, true);
  {
    auto [gp0, gp1] = dusk::well(cv, 22, 58, 236, 208);
    const float gw = gp1.x - gp0.x, gh = gp1.y - gp0.y;
    const float cx = gp0.x + gw * 0.5f, cy = gp0.y + gh * 0.52f;
    const float r = std::min(gw, gh) * 0.37f;
    for (float k : {0.35f, 0.68f, 1.0f}) cv.dl->AddCircle(ImVec2(cx, cy), r * k, C.gridSub, 48, 1.0f);
    cv.dl->AddLine(ImVec2(cx - r, cy), ImVec2(cx + r, cy), C.gridSub, 1.0f);
    cv.dl->AddLine(ImVec2(cx, cy - r), ImVec2(cx, cy + r), C.gridSub, 1.0f);
    const float diag = r * 0.7071f;
    dusk::dashedLine(cv.dl, ImVec2(cx - diag, cy + diag), ImVec2(cx + diag, cy - diag), C.gridLine, cv.d(2.0f), cv.d(3.5f));
    dusk::dashedLine(cv.dl, ImVec2(cx - diag, cy - diag), ImVec2(cx + diag, cy + diag), C.gridLine, cv.d(2.0f), cv.d(3.5f));

    // 3-voice Lissajous phase orbits driven live by Stereo, Delay, Sweep, and LFO waves
    const float phi = stereoDeg * static_cast<float>(dsp::kPi) / 180.0f;
    const float depthFactor = classic ? (0.45f + 0.55f * std::clamp(depthMs / 5.0f, 0.0f, 1.0f))
                                      : (0.45f + 0.55f * std::clamp(morphDepth, 0.0f, 1.0f));
    const float delayFactor = 0.85f + 0.15f * std::clamp(delayMs / 30.0f, 0.0f, 1.0f);
    constexpr int kON = 72;
    ImVec2 pts[kON];
    for (int v = 0; v < 3; ++v) {
      const bool vActive = v < activeVoices;
      const float rv = r * (0.50f + static_cast<float>(v) * 0.21f) * delayFactor;
      const float waveMod = classic ? static_cast<float>(choRefWave(waves[v], animT * rates[v] * 0.25 + v * 0.33))
                                    : static_cast<float>(0.5 + 0.5 * choMorphWave(animT * rates[v] * 0.25 + v * 0.33, morphShape));
      const float phaseOff = phi * (0.68f + static_cast<float>(v) * 0.18f) * (0.78f + 0.22f * depthFactor * (0.5f + waveMod));
      const float rot = static_cast<float>(v) * 0.42f + static_cast<float>(animT * rates[v] * 0.15);
      for (int i = 0; i < kON; ++i) {
        const float th = (static_cast<float>(i) / static_cast<float>(kON)) * static_cast<float>(dsp::kTwoPi);
        const float lSig = std::sin(th + rot);
        const float rSig = std::sin(th + rot + phaseOff);
        const float sx = (rSig - lSig) * 0.62f * rv;
        const float sy = -(rSig + lSig) * 0.62f * rv;
        pts[i] = ImVec2(cx + sx, cy + sy);
      }
      const ImU32 vc = vCol[v];
      cv.dl->AddConvexPolyFilled(pts, kON, theme::withAlpha(vc, vActive ? 0.06f : 0.02f));
      cv.dl->AddPolyline(pts, kON, theme::withAlpha(vc, vActive ? 0.88f : 0.25f), ImDrawFlags_Closed, cv.d(vActive ? 1.55f : 1.0f));
    }

    // Golden stereo-angle crown arc
    {
      constexpr float kHalfPi = 1.57079633f;
      const float span = std::max(0.03f, phi * 0.5f);
      const float a0 = -kHalfPi - span, a1 = -kHalfPi + span;
      cv.dl->PathArcTo(ImVec2(cx, cy), r + cv.d(9.0f), a0, a1, 32);
      cv.dl->PathStroke(C.hot, 0, cv.d(2.4f));
    }

    // Labels
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(gp0.x + cv.d(7.0f), gp0.y + cv.d(4.0f)), C.textFaint, "STEREO PHASE, TEST TONE");
    {
      char degBuf[16];
      std::snprintf(degBuf, sizeof degBuf, "%d\xC2\xB0", static_cast<int>(std::lround(stereoDeg)));
      const ImVec2 ds = ui::TextSizeExact(degBuf);
      cv.dl->AddText(ImVec2(gp1.x - cv.d(7.0f) - ds.x, gp0.y + cv.d(4.0f)), C.hot, degBuf);
    }
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const ImVec2 ls = ui::TextSizeExact("L");
    cv.dl->AddText(ImVec2(cx - diag - cv.d(4.0f) - ls.x, cy - diag - cv.d(8.0f)), C.textDim, "L");
    cv.dl->AddText(ImVec2(cx + diag + cv.d(4.0f), cy - diag - cv.d(8.0f)), C.textDim, "R");
    const char* footer = "MONO  \xE2\x86\x90  SIDE  \xE2\x86\x92  WIDE";
    const ImVec2 fs = ui::TextSizeExact(footer);
    cv.dl->AddText(ImVec2(cx - fs.x * 0.5f, gp1.y - fs.y - cv.d(3.0f)), C.textFaint, footer);
    ImGui::PopFont();

    // Interactive horizontal drag to sweep Stereo phase angle
    dusk::graphDrag(a, t, "##cho_gonio", gp0, gp1, ChoStereo, -1, "Drag sideways to change the stereo phase");
  }

  // Right Upper Card: Stacked 3-Voice Delay Sweep + Comb Spectrum & Band Split (x=276, w=492, h=228)
  dusk::card(cv, 276, 48, 492, 228);
  // 1. 3-Voice Delay Sweep Well (286, 58, 472, 102)
  {
    const auto dwell = dusk::well(cv, 286, 58, 472, 102);
    const ImVec2 dp0 = dwell.first, dp1 = dwell.second;
    const float dw = dp1.x - dp0.x, dh = dp1.y - dp0.y;
    const float padL = cv.d(38.0f), padR = cv.d(8.0f), padT = cv.d(16.0f), padB = cv.d(14.0f);
    const float pw = dw - padL - padR, ph = dh - padT - padB;
    const float loMs = classic ? delayMs : std::max(0.05f, delayMs * (1.0f - morphDepth * 0.5f));
    const float hiMs = classic ? (delayMs + depthMs) : (delayMs * (1.0f + morphDepth * 0.5f));
    const float span = std::max(2.0f, (hiMs - loMs) * 1.55f);
    const float midMs = (loMs + hiMs) * 0.5f;
    const float minMs = std::max(0.0f, midMs - span * 0.5f);
    const float maxMs = minMs + span;
    auto yOfMs = [&](float ms) {
      const float u = std::clamp((ms - minMs) / std::max(0.1f, maxMs - minMs), 0.0f, 1.0f);
      return dp0.y + padT + (1.0f - u) * ph;
    };
    const bool showDec = (maxMs - minMs) < 6.0f;
    for (int k = 0; k < 4; ++k) {
      const float frac = 0.15f + static_cast<float>(k) * 0.233f;
      const float ms = minMs + frac * (maxMs - minMs);
      const float y = yOfMs(ms);
      dusk::dashedLine(cv.dl, ImVec2(dp0.x + padL, y), ImVec2(dp1.x - padR, y), C.gridSub, cv.d(2.0f), cv.d(3.5f));
      char lb[16];
      std::snprintf(lb, sizeof lb, (showDec || ms < 10.0f) ? "%.1fms" : "%.0fms", ms);
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const ImVec2 ts = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(dp0.x + padL - cv.d(4.0f) - ts.x, y - ts.y * 0.5f), C.textFaint, lb);
      ImGui::PopFont();
    }
    const float yBase = yOfMs(delayMs);
    dusk::dashedLine(cv.dl, ImVec2(dp0.x + padL, yBase), ImVec2(dp1.x - padR, yBase), theme::withAlpha(C.text, 0.35f), cv.d(3.0f), cv.d(3.0f));

    constexpr int kSN = 84;
    ImVec2 ptsL[kSN + 1], ptsR[kSN + 1];
    const double tScroll = animT * 0.25;
    for (int v = 0; v < 3; ++v) {
      const bool vActive = v < activeVoices;
      for (int i = 0; i <= kSN; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(kSN);
        const double tSec = static_cast<double>(u) * 1.6 + tScroll;
        double msL, msR;
        if (classic) {
          msL = delayMs + depthMs * choRefWave(waves[v], tSec * rates[v]);
          msR = delayMs + depthMs * choRefWave(waves[v], tSec * rates[v] + stereoNorm * 0.5);
        } else {
          msL = delayMs * (1.0 + morphDepth * 0.5 * choMorphWave(tSec * rates[v], morphShape));
          msR = delayMs * (1.0 + morphDepth * 0.5 * choMorphWave(tSec * rates[v] + stereoNorm * 0.5, morphShape));
        }
        const float x = dp0.x + padL + u * pw;
        ptsL[i] = ImVec2(x, std::clamp(yOfMs(static_cast<float>(msL)), dp0.y + padT + 1.0f, dp0.y + padT + ph - 1.0f));
        ptsR[i] = ImVec2(x, std::clamp(yOfMs(static_cast<float>(msR)), dp0.y + padT + 1.0f, dp0.y + padT + ph - 1.0f));
      }
      const ImU32 vc = vCol[v];
      for (int i = 0; i < kSN; i += 2)
        cv.dl->AddLine(ptsR[i], ptsR[i + 1], theme::withAlpha(vc, vActive ? 0.58f : 0.16f), cv.d(1.15f));
      if (vActive) dusk::glowPoly(cv.dl, ptsL, kSN + 1, vc, cv.d(1.55f), C.dark);
      else cv.dl->AddPolyline(ptsL, kSN + 1, theme::withAlpha(vc, 0.22f), 0, cv.d(1.0f));
    }
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(dp0.x + padL + cv.d(2.0f), dp0.y + cv.d(3.0f)), C.textFaint, "3-VOICE DELAY SWEEP (L SOLID \xC2\xB7 R DASHED)");
    {
      char rngBuf[32];
      std::snprintf(rngBuf, sizeof rngBuf, "%.1f \xE2\x86\x92 %.1f ms", loMs, hiMs);
      const ImVec2 rs = ui::TextSizeExact(rngBuf);
      cv.dl->AddText(ImVec2(dp1.x - padR - rs.x, dp0.y + cv.d(3.0f)), C.hot, rngBuf);
    }
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const float ty = dp1.y - cv.d(11.0f);
    cv.dl->AddText(ImVec2(dp0.x + padL, ty), C.textFaint, "0.0 s");
    const ImVec2 m08 = ui::TextSizeExact("0.8 s");
    cv.dl->AddText(ImVec2(dp0.x + padL + pw * 0.5f - m08.x * 0.5f, ty), C.textFaint, "0.8 s");
    const ImVec2 m16 = ui::TextSizeExact("1.6 s");
    cv.dl->AddText(ImVec2(dp1.x - padR - m16.x, ty), C.textFaint, "1.6 s");
    ImGui::PopFont();
  }

  // 2. Comb Spectrum & Band Split Well (286, 166, 472, 100)
  {
    auto [cp0, cp1] = dusk::well(cv, 286, 166, 472, 100);
    const float cw = cp1.x - cp0.x, ch = cp1.y - cp0.y;
    const float padL = cv.d(8.0f), padR = cv.d(8.0f), padT = cv.d(16.0f), padB = cv.d(15.0f);
    const float pw = cw - padL - padR, ph = ch - padT - padB;
    const float y0 = cp0.y + padT + ph * 0.45f;
    auto freqToU = [](double f) {
      return static_cast<float>(std::clamp((std::log10(std::clamp(f, 20.0, 20000.0)) - std::log10(20.0)) / 3.0, 0.0, 1.0));
    };
    const float xCross = cp0.x + padL + freqToU(crossHz) * pw;

    // Band-split shading
    const ImU32 dryShade = theme::withAlpha(C.cardTop, C.dark ? 0.50f : 0.40f);
    const ImU32 wetTint = theme::withAlpha(C.mod, C.dark ? 0.09f : 0.11f);
    if (crossMode == 1) {
      cv.dl->AddRectFilled(ImVec2(cp0.x + padL, cp0.y + padT), ImVec2(xCross, cp0.y + padT + ph), dryShade);
      cv.dl->AddRectFilled(ImVec2(xCross, cp0.y + padT), ImVec2(cp0.x + padL + pw, cp0.y + padT + ph), wetTint);
    } else if (crossMode == 2) {
      cv.dl->AddRectFilled(ImVec2(cp0.x + padL, cp0.y + padT), ImVec2(xCross, cp0.y + padT + ph), wetTint);
      cv.dl->AddRectFilled(ImVec2(xCross, cp0.y + padT), ImVec2(cp0.x + padL + pw, cp0.y + padT + ph), dryShade);
    } else {
      cv.dl->AddRectFilled(ImVec2(cp0.x + padL, cp0.y + padT), ImVec2(cp0.x + padL + pw, cp0.y + padT + ph), wetTint);
    }

    // Frequency ticks
    const double ticks[5] = {50.0, 200.0, 1000.0, 5000.0, 16000.0};
    const char* const tickLbl[5] = {"50", "200", "1k", "5k", "16k"};
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int k = 0; k < 5; ++k) {
      const float tx = cp0.x + padL + freqToU(ticks[k]) * pw;
      dusk::dashedLine(cv.dl, ImVec2(tx, cp0.y + padT), ImVec2(tx, cp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.5f));
      const ImVec2 ts = ui::TextSizeExact(tickLbl[k]);
      cv.dl->AddText(ImVec2(tx - ts.x * 0.5f, cp1.y - ts.y - cv.d(2.0f)), C.textFaint, tickLbl[k]);
    }
    ImGui::PopFont();
    dusk::dashedLine(cv.dl, ImVec2(cp0.x + padL, y0), ImVec2(cp0.x + padL + pw, y0), C.gridLine, cv.d(2.0f), cv.d(3.5f));

    // Instantaneous 3-tap comb response weighted by crossover filter
    double taps[3];
    for (int v = 0; v < 3; ++v) {
      if (classic) taps[v] = (delayMs + depthMs * choRefWave(waves[v], animT * rates[v] * 0.25 + v * 0.33)) * 0.001;
      else taps[v] = delayMs * (1.0 + morphDepth * 0.5 * choMorphWave(animT * rates[v] * 0.25 + v * 0.33, morphShape)) * 0.001;
    }
    constexpr int kCN = 124;
    ImVec2 cPts[kCN + 1];
    const double dryBase = wetOnly ? 0.0 : (classic ? 0.7 : 1.0 - morphMix * 0.5);
    const double wetGain = classic ? (0.6 / 3.0) : ((wetOnly ? 1.0 : morphMix) / static_cast<double>(activeVoices));
    for (int i = 0; i <= kCN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kCN);
      const double f = 20.0 * std::pow(1000.0, u);
      const double rF = f / std::max(8.0, static_cast<double>(crossHz));
      const double bandW = crossMode == 0 ? 1.0 : crossMode == 1 ? (rF / std::sqrt(1.0 + rF * rF)) : (1.0 / std::sqrt(1.0 + rF * rF));
      double re = dryBase, im = 0.0;
      if (crossMode != 0) re += (1.0 - bandW) * (classic ? 0.7 : 1.0) * (wetOnly ? 0.0 : 0.35);
      for (int v = 0; v < activeVoices; ++v) {
        const double ang = -dsp::kTwoPi * f * taps[v];
        const double wRe = std::cos(ang), wIm = std::sin(ang);
        if (!classic && std::fabs(morphFb) > 0.01f) {
          const double dRe = 1.0 - morphFb * wRe, dIm = -morphFb * wIm;
          const double den = std::max(0.05, dRe * dRe + dIm * dIm);
          re += wetGain * bandW * (wRe * dRe + wIm * dIm) / den;
          im += wetGain * bandW * (wIm * dRe - wRe * dIm) / den;
        } else {
          re += wetGain * bandW * wRe;
          im += wetGain * bandW * wIm;
        }
      }
      const double refNorm = std::max(0.25, dryBase > 0.01 ? dryBase : 0.6);
      const double mag = std::hypot(re, im) / refNorm;
      const double db = std::clamp(20.0 * std::log10(std::max(0.1, mag)), -14.0, 9.0);
      const float y = y0 - static_cast<float>(db) * (ph * 0.45f / 12.0f);
      cPts[i] = ImVec2(cp0.x + padL + static_cast<float>(u) * pw, std::clamp(y, cp0.y + padT + cv.d(2.0f), cp0.y + padT + ph - cv.d(2.0f)));
    }
    dusk::fillUnder(cv.dl, cPts, kCN + 1, cp0.y + padT + ph, C.mod, 0.24f, 0.0f, cp0.y + padT);
    dusk::glowPoly(cv.dl, cPts, kCN + 1, C.mod, cv.d(1.55f), C.dark);

    // Crossover vertical line + handle dot
    if (crossMode != 0) {
      dusk::dashedLine(cv.dl, ImVec2(xCross, cp0.y + padT), ImVec2(xCross, cp0.y + padT + ph), C.hot, cv.d(3.0f), cv.d(2.0f), cv.d(1.4f));
      cv.dl->AddCircleFilled(ImVec2(xCross, y0), cv.d(3.4f), C.wellBg, 14);
      cv.dl->AddCircle(ImVec2(xCross, y0), cv.d(3.4f), C.hot, 14, cv.d(1.7f));
    }

    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(cp0.x + padL + cv.d(2.0f), cp0.y + cv.d(3.0f)), C.textFaint, "COMB SPECTRUM & BAND SPLIT");
    {
      char cb[32];
      if (crossMode == 0) std::snprintf(cb, sizeof cb, "FULL BAND");
      else if (crossHz >= 1000.0f) std::snprintf(cb, sizeof cb, "%s %.2f kHz", crossMode == 1 ? "HIGHS >" : "LOWS <", crossHz / 1000.0f);
      else std::snprintf(cb, sizeof cb, "%s %.0f Hz", crossMode == 1 ? "HIGHS >" : "LOWS <", crossHz);
      const ImVec2 cs = ui::TextSizeExact(cb);
      cv.dl->AddText(ImVec2(cp1.x - padR - cs.x, cp0.y + cv.d(3.0f)), C.hot, cb);
    }
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const float lblY = cp0.y + padT + cv.d(4.0f);
    if (crossMode == 1) {
      if (xCross - (cp0.x + padL) > cv.d(56.0f)) cv.dl->AddText(ImVec2(cp0.x + padL + cv.d(5.0f), lblY), C.textFaint, "DRY LOWS");
      if ((cp0.x + padL + pw) - xCross > cv.d(84.0f)) cv.dl->AddText(ImVec2(xCross + cv.d(6.0f), lblY), C.mod, "CHORUSED BAND");
    } else if (crossMode == 2) {
      if (xCross - (cp0.x + padL) > cv.d(84.0f)) cv.dl->AddText(ImVec2(cp0.x + padL + cv.d(5.0f), lblY), C.mod, "CHORUSED BAND");
      if ((cp0.x + padL + pw) - xCross > cv.d(60.0f)) cv.dl->AddText(ImVec2(xCross + cv.d(6.0f), lblY), C.textFaint, "DRY HIGHS");
    }
    ImGui::PopFont();

    // Interactive horizontal drag moves Crossover Cutoff
    dusk::graphDrag(a, t, "##cho_comb", cp0, cp1, ChoCrossFreq, -1, "Drag sideways to move the crossover");
  }

  // ---- Middle Row (y=284..436, h=152)
  // Left Card: Core Timing & Stereo (x=12, w=256)
  dusk::card(cv, 12, 284, 256, 152);
  dusk::caption(cv, 22, 293, 236, "CORE TIMING & STEREO");
  auto fmtMs1 = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.1f ms", v);
    return std::string(b);
  };
  auto fmtMs2 = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.2f ms", v);
    return std::string(b);
  };
  auto fmtDeg = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%d deg", static_cast<int>(std::lround(v * 180.0)));
    return std::string(b);
  };
  dusk::knob(a, t, cv, ChoDelay, 56, 318, 36, "Delay", 74, C.hot, true, fmtMs1);
  dusk::knob(a, t, cv, ChoDepthMs, 140, 318, 36, "Sweep", 74, C.mod, false, fmtMs2);
  dusk::knob(a, t, cv, ChoStereo, 224, 318, 36, "Stereo", 74, C.led, false, fmtDeg);
  // Wet Signal Mode Readout Bar
  {
    const ImVec2 fp0 = cv.p(22, 402), fp1 = cv.p(258, 424);
    const float r = cv.d(3.0f);
    cv.dl->AddRectFilled(fp0, fp1, C.fieldBg, r);
    cv.dl->AddRect(fp0, fp1, C.fieldBorder, r, 0, 1.0f);
    const float fillFrac = wetOnly ? 1.0f : (classic ? 0.60f : std::clamp(morphMix, 0.05f, 1.0f));
    cv.dl->AddRectFilled(ImVec2(fp0.x + cv.d(2.0f), fp1.y - cv.d(3.0f)),
                         ImVec2(fp0.x + cv.d(2.0f) + (fp1.x - fp0.x - cv.d(4.0f)) * fillFrac, fp1.y - cv.d(1.0f)),
                         theme::withAlpha(C.led, 0.85f), 1.0f);
    char modeBuf[36];
    if (classic) std::snprintf(modeBuf, sizeof modeBuf, wetOnly ? "Wet Only (0.6)" : "Dry + Wet (0.7 / 0.6)");
    else if (wetOnly) std::snprintf(modeBuf, sizeof modeBuf, "Morph Wet Only");
    else std::snprintf(modeBuf, sizeof modeBuf, "Morph Mix (%d%%)", static_cast<int>(std::lround(morphMix * 100.0f)));
    ImGui::PushFont(nullptr, cv.font(9.5f));
    const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.5f), fp0.y, fp1.y - fp0.y - cv.d(2.0f));
    cv.dl->AddText(ImVec2(fp0.x + cv.d(6.0f), ly), C.textDim, "Wet Signal Mode");
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(9.2f));
    const ImVec2 ms = ui::TextSizeExact(modeBuf);
    const float my = theme::textTop(ImGui::GetFont(), cv.font(9.2f), fp0.y, fp1.y - fp0.y - cv.d(2.0f));
    cv.dl->AddText(ImVec2(fp1.x - cv.d(6.0f) - ms.x, my), C.text, modeBuf);
    ImGui::PopFont();
  }

  // Right Card: 3-Voice LFO Bank (x=276, w=492)
  dusk::card(cv, 276, 284, 492, 152);
  dusk::caption(cv, 286, 293, 472, "3-VOICE LFO BANK", "INDEPENDENT RATES & WAVES");
  const int rateP[3] = {ChoRate, ChoRate2, ChoRate3};
  const int waveP[3] = {ChoWave1, ChoWave2, ChoWave3};
  static const char* const kWaveShort[4] = {"Sine", "Sin\u00B3", "Multi", "M\u00B7Sin\u00B3"};
  auto fmtRate = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.2f Hz", v);
    return std::string(b);
  };
  for (int v = 0; v < 3; ++v) {
    ImGui::PushID(5100 + v);
    const float lx = 286.0f + static_cast<float>(v) * 159.0f;
    const ImU32 vc = vCol[v];
    const bool vActive = v < activeVoices;
    dusk::subCard(cv, lx, 312, 152, 114);
    char lfoName[12];
    std::snprintf(lfoName, sizeof lfoName, "LFO %d", v + 1);
    dusk::cardTitle(cv, lx + 8, 318, lfoName, vActive, true, vc);
    {
      auto [wp0, wp1] = dusk::well(cv, lx + 8, 338, 80, 42);
      const float ww = wp1.x - wp0.x, wh = wp1.y - wp0.y;
      const float padX = cv.d(4.0f), midY = (wp0.y + wp1.y) * 0.5f, amp = wh * 0.36f;
      dusk::dashedLine(cv.dl, ImVec2(wp0.x + padX, midY), ImVec2(wp1.x - padX, midY), C.gridLine, cv.d(2.0f), cv.d(3.0f));
      constexpr int kWN = 52;
      ImVec2 pts[kWN + 1];
      for (int i = 0; i <= kWN; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(kWN);
        const double wv = classic ? (choRefWave(waves[v], u * 1.5) * 2.0 - 1.0) : choMorphWave(u * 1.5, morphShape);
        pts[i] = ImVec2(wp0.x + padX + static_cast<float>(u) * (ww - padX * 2.0f), midY - static_cast<float>(wv) * amp);
      }
      dusk::fillUnder(cv.dl, pts, kWN + 1, midY, vc, vActive ? 0.24f : 0.08f, 0.0f, wp0.y + cv.d(3.0f));
      dusk::glowPoly(cv.dl, pts, kWN + 1, theme::withAlpha(vc, vActive ? 1.0f : 0.35f), cv.d(1.5f), C.dark);
    }
    dusk::knob(a, t, cv, rateP[v], lx + 120, 334, 26, "Rate", 58, vc, false, fmtRate);
    dusk::comboField(a, t, cv, waveP[v], lx + 8, 394, 136, 22, "Wave", vActive ? vc : C.textFaint, kWaveShort);
    ImGui::PopID();
  }

  // ---- Bottom Row (y=444..566, h=122)
  // Left Card: Crossover Band Split (x=12, w=256)
  dusk::card(cv, 12, 444, 256, 122);
  dusk::caption(cv, 22, 453, 236, "CROSSOVER BAND SPLIT");
  static const char* const kCrossShort[3] = {"Off", "Proc Highs", "Proc Lows"};
  dusk::segSwitch(a, t, cv, ChoCrossMode, 22, 472, 236, 22, kCrossShort, 3, 9.5f);
  auto fmtHz = [](double v) {
    char b[16];
    if (v >= 1000.0) std::snprintf(b, sizeof b, "%.1f kHz", v / 1000.0);
    else std::snprintf(b, sizeof b, "%.0f Hz", v);
    return std::string(b);
  };
  dusk::knob(a, t, cv, ChoCrossFreq, 64, 500, 30, "Cutoff", 76, crossMode == 0 ? theme::withAlpha(C.hot, 0.45f) : C.hot, false, fmtHz);
  // Active band-split routing readout (replaces redundant Wet Only toggle; Wet Only lives once in top bar)
  {
    const ImVec2 bp0 = cv.p(116, 504), bp1 = cv.p(258, 554);
    const float r = cv.d(3.5f);
    cv.dl->AddRectFilled(bp0, bp1, C.fieldBg, r);
    cv.dl->AddRect(bp0, bp1, C.fieldBorder, r, 0, 1.0f);
    const float frac = static_cast<float>(std::clamp((std::log10(std::clamp(static_cast<double>(crossHz), 20.0, 20000.0)) - std::log10(20.0)) / 3.0, 0.0, 1.0));
    const float bx0 = bp0.x + cv.d(3.0f), bx1 = bp1.x - cv.d(3.0f), bw = std::max(1.0f, bx1 - bx0);
    const float by0 = bp1.y - cv.d(4.0f), by1 = bp1.y - cv.d(2.0f);
    if (crossMode == 1) {
      cv.dl->AddRectFilled(ImVec2(bx0 + bw * frac, by0), ImVec2(bx1, by1), theme::withAlpha(C.mod, 0.85f), 1.0f);
      cv.dl->AddRectFilled(ImVec2(bx0 + bw * frac - cv.d(1.0f), by0 - cv.d(1.0f)), ImVec2(bx0 + bw * frac + cv.d(1.5f), by1 + cv.d(0.5f)), C.hot, 1.0f);
    } else if (crossMode == 2) {
      cv.dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + bw * frac, by1), theme::withAlpha(C.mod, 0.85f), 1.0f);
      cv.dl->AddRectFilled(ImVec2(bx0 + bw * frac - cv.d(1.0f), by0 - cv.d(1.0f)), ImVec2(bx0 + bw * frac + cv.d(1.5f), by1 + cv.d(0.5f)), C.hot, 1.0f);
    } else {
      cv.dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, by1), theme::withAlpha(C.mod, 0.45f), 1.0f);
    }
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(bp0.x + cv.d(7.0f), bp0.y + cv.d(7.0f)), C.textFaint, "ACTIVE BAND");
    const std::string hzStr = crossMode == 0 ? "FULL" : fmtHz(crossHz);
    const ImVec2 hs = ui::TextSizeExact(hzStr.c_str());
    cv.dl->AddText(ImVec2(bp1.x - cv.d(7.0f) - hs.x, bp0.y + cv.d(7.0f)), crossMode == 0 ? C.textDim : C.hot, hzStr.c_str());
    ImGui::PopFont();
    const char* descLine = crossMode == 0 ? "Full-range chorus" : crossMode == 1 ? "Dry lows \xC2\xB7 Wet highs" : "Wet lows \xC2\xB7 Dry highs";
    ImGui::PushFont(nullptr, cv.font(9.8f));
    cv.dl->AddText(ImVec2(bp0.x + cv.d(7.0f), bp0.y + cv.d(24.0f)), crossMode == 0 ? C.textDim : C.text, descLine);
    ImGui::PopFont();
  }

  // Right Card: Morph Parameters (x=276, w=492) — Engine Mode lives once in top bar; dimmed cleanly in Reference 3V standby
  dusk::card(cv, 276, 444, 492, 122);
  dusk::caption(cv, 286, 453, 472, "MORPH PARAMETERS", classic ? "STANDBY \xC2\xB7 REF 3V" : "STEREO MORPH ENGINE",
                classic ? C.textFaint : C.mod);
  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(286, 476), cv.p(412, 492), C.textFaint, "VOICE COUNT");
  ImGui::PopFont();
  static const char* const kVoiceLbl[3] = {"1V", "2V", "3V"};
  choSegTone(a, t, cv, ChoVoices, 286, 496, 126, 24, kVoiceLbl, 3, C.mod, 9.8f, classic);
  {
    char vNote[32];
    if (classic) std::snprintf(vNote, sizeof vNote, "Active in Morph mode");
    else if (morphVoices == 1) std::snprintf(vNote, sizeof vNote, "1 morph voice");
    else std::snprintf(vNote, sizeof vNote, "%d morph voices", morphVoices);
    ImGui::PushFont(nullptr, cv.font(9.2f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.2f), cv.p(286, 526), cv.p(412, 544), C.textFaint, vNote);
    ImGui::PopFont();
  }
  // Vertical groove divider
  cv.dl->AddLine(cv.p(422, 474), cv.p(422, 552), C.cardBorder, 1.0f);
  cv.dl->AddLine(cv.p(423, 474), cv.p(423, 552), C.cardSheen, 1.0f);

  auto fmtPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
    return std::string(b);
  };
  auto fmtSignedPct = [](double v) {
    const int p = static_cast<int>(std::lround(v * 100.0));
    char b[16];
    if (p == 0) std::snprintf(b, sizeof b, "0%%");
    else std::snprintf(b, sizeof b, "%+d%%", p);
    return std::string(b);
  };
  auto morphTone = [&](ImU32 col) { return classic ? theme::mix(C.textFaint, col, 0.42f) : col; };
  dusk::knob(a, t, cv, ChoDepth, 468, 478, 32, "Depth %", 76, morphTone(C.mod), false, fmtPct);
  dusk::knob(a, t, cv, ChoMix, 550, 478, 32, "Mix", 76, morphTone(C.hot), false, fmtPct);
  dusk::knob(a, t, cv, ChoFeedback, 632, 478, 32, "Feedback", 76, morphTone(opViolet), false, fmtSignedPct);
  dusk::knob(a, t, cv, ChoShape, 714, 478, 32, "LFO Shape", 76, morphTone(C.led), false, fmtPct);

  dusk::end(cv);
}

// ======================================================================= Waveshaper (K-401 Batch 5 Option A: Dusk Grid Transfer Graph Lab)
// 820 x 524 Dusk Grid Visual-First layout preserving all 29 real parameters + WS1 spline editing:
//   Top bar: Reference/dB Mode switch, Unipolar/Bipolar switch, live OS & LUT badges, L/R meters
//   Upper Left: Interactive -1..+1 / 0..+1 WS1 spline transfer graph + Linear/Smooth/Steps + Snap/Step/Freeze/Reset/Flip
//   Upper Right: Live Pre/Post Folded Waveform (DC Removed badge) + 1f-11f Odd/Even Harmonic Spectrum (exact DFT THD %)
//   Middle 3 cards: Gain Staging (Ref or dB), Symmetry & Conditioning, Oversampling & Precision
//   Footer: Standby Gain Mode (dB or Ref) + interactive 17-Point Bipolar Transfer Array (P1-P17)
struct WsUi {
  envui::State env;
  bool freeze = false, step = false, snap = false;
};
std::map<uint64_t, WsUi> wsUi;

struct WsTelemetry {
  static constexpr int kWaveN = 160;
  static constexpr int kHarmN = 11;
  float preWave[kWaveN + 1] = {};
  float postWave[kWaveN + 1] = {};
  float harmDb[kHarmN] = {};
  float pts17[pp::kShapePoints] = {};
  float thdPct = 0.0f;
};

void editorWaveShaper(App& a, const PluginTarget& t, float width) {
  using namespace pp;
  const PluginState st = *t.state(a.doc.song());
  WsUi& ui = wsUi[t.key()];
  const dusk::Canvas cv = b2ed::begin(t, width, 820.0f, 524.0f, 40);
  const auto& C = cv.c;
  const auto& P = theme::pal();
  const ImU32 violet = theme::litRole(theme::role::kStamp);

  const bool classic = ed::bval(st, WsClassic, true);
  const bool unipolar = ed::bval(st, WsBipolar, true);
  const bool center = ed::bval(st, WsCenter, false);
  const int osIdx = std::clamp(ed::ival(st, WsOversample, 0), 0, 4);
  const int interpIdx = std::clamp(ed::ival(st, WsInterp, 0), 0, 2);
  const bool hq = ed::bval(st, WsHq, false);
  const bool hasWs1 = wscurve::has(st.data.c_str());

  // Exact gain staging math matching Effects2.cpp.
  const double preAmp = std::clamp(static_cast<double>(ed::val(st, WsPreAmp, 1.0f)), 0.5, 1.5);
  const double postK = std::clamp(static_cast<double>(ed::val(st, WsPost, 1.0f)), 0.0, 1.0);
  const double mix = std::clamp(static_cast<double>(ed::val(st, WsMix, 1.0f)), 0.0, 1.0);
  const double preGainDb = static_cast<double>(ed::val(st, WsPreGain, 6.0f));
  const double postGainDb = static_cast<double>(ed::val(st, WsPostGain, -3.0f));

  double gPre = 1.0, gPost = 1.0, gWet = 1.0, gDry = 0.0;
  if (classic) {
    gPre = (std::pow(4.0, preAmp) - 1.0) / 3.0;
    gPost = (std::fabs(postK - 1.0) < 1e-6) ? 1.0 : 0.1 * (std::pow(11.0, postK) - 1.0);
    gWet = mix * gPost;
    gDry = (gPost - gWet) * gPre * gPost;
  } else {
    gPre = dsp::dbToGain(preGainDb);
    gPost = dsp::dbToGain(postGainDb);
    gWet = mix * gPost;
    gDry = 1.0 - mix;
  }
  const double preLawDb = dsp::gainToDb(std::max(1e-5, gPre));
  const double postLawDb = dsp::gainToDb(std::max(1e-5, gPost));

  // Parse active curve (WS1 free-point spline, or seeded from the 17 legacy points).
  wscurve::Curve curve;
  if (!wscurve::parse(st.data.c_str(), curve)) {
    float pts[kShapePoints];
    for (int k = 0; k < kShapePoints; ++k) pts[k] = ed::val(st, k);
    wscurve::fromPoints(pts, kShapePoints, unipolar, curve);
    if (interpIdx == 1 || interpIdx == 2) {
      const uint8_t m = interpIdx == 1 ? static_cast<uint8_t>(menv::Smooth) : static_cast<uint8_t>(menv::Hold);
      for (int i = 1; i < curve.n; ++i) curve.mode[i] = m;
      curve.prepare();
    }
  }

  auto syncPointsFromCurve = [](PluginState& ns, const wscurve::Curve& c, bool uni) {
    if (static_cast<int>(ns.params.size()) < kShapePoints) return;
    for (int k = 0; k < kShapePoints; ++k) {
      const double u = -1.0 + 2.0 * static_cast<double>(k) / static_cast<double>(kShapePoints - 1);
      double y = 0.0;
      if (uni) {
        const double a = c.eval(std::fabs(u));
        y = u < 0.0 ? -a : a;
      } else {
        y = 2.0 * c.eval((u + 1.0) * 0.5) - 1.0;
      }
      ns.params[static_cast<size_t>(k)] = static_cast<float>(std::clamp(y, -1.0, 1.0));
    }
  };

  auto applyPolarity = [&](bool nextUni) {
    if (nextUni == unipolar) return;
    PluginState ns = st;
    ns.params[static_cast<size_t>(WsBipolar)] = nextUni ? 1.0f : 0.0f;
    if (hasWs1) {
      wscurve::Curve cc = curve;
      if (nextUni) wscurve::toUnipolar(cc);
      else wscurve::toBipolar(cc);
      ns.data = wscurve::serialize(cc);
      syncPointsFromCurve(ns, cc, nextUni);
    }
    setPluginState(a, t, ns, "waveshaper polarity");
  };

  // Theme-compliant Dusk Grid toned segmented switch, LED toggle pill, tool button, and readout bar.
  auto tonePills = [&](const char* idTag, int param, float x, float y, float w, float h, const char* const* labels, int count, int curIdx, ImU32 toneCol,
                       float fontPt, const std::function<void(int)>& onSelect) {
    const ParamId pid = t.pid(param);
    auto desc = describeParam(a.doc.song(), pid);
    ImGui::PushID(idTag);
    ImGui::PushID(param);
    const float cw = w / static_cast<float>(count);
    const float r = cv.d(3.0f);
    for (int i = 0; i < count; ++i) {
      const float sx = x + cw * static_cast<float>(i);
      const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < count ? 1.5f : 0.0f), y + h);
      ImGui::PushID(i);
      ImGui::SetCursorScreenPos(p0);
      if (ImGui::InvisibleButton("##wseg", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != curIdx) onSelect(i);
      const bool hov = ImGui::IsItemHovered(), on = (i == curIdx);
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
      if (hov && desc) a.setHint(desc->name + ": " + labels[i]);
      ImGui::PopID();
    }
    ImGui::PopID();
    ImGui::PopID();
  };

  auto toneToggle = [&](const char* idTag, int param, float x, float y, float w, float h, const char* label, ImU32 toneCol,
                        const std::function<void(bool)>& onFlip = {}, const char* customHint = nullptr) {
    const Song& song = a.doc.song();
    const ParamId pid = t.pid(param);
    auto desc = describeParam(song, pid);
    if (!desc) return;
    const bool on = getParam(song, pid).value_or(0.0) >= 0.5;
    ImGui::PushID(idTag);
    ImGui::PushID(param);
    const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
    ImGui::SetCursorScreenPos(p0);
    const bool clicked = ImGui::InvisibleButton("##wtog", cv.sz(w, h));
    const bool hov = ImGui::IsItemHovered();
    pui::devItemHere(pid);
    pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
    if (clicked) {
      if (onFlip) onFlip(!on);
      else a.doc.setParam(pid, on ? 0.0 : 1.0, false);
    }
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
    const float fsz = cv.font(9.6f);
    ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
    const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - (on ? cv.d(1.5f) : 0.0f));
    cv.dl->PushClipRect(ImVec2(p0.x + cv.d(17.0f), p0.y), ImVec2(p1.x - cv.d(4.0f), p1.y), true);
    cv.dl->AddText(ImVec2(p0.x + cv.d(18.0f), ty), on ? C.textHi : hov ? C.text : C.textDim, label);
    cv.dl->PopClipRect();
    ImGui::PopFont();
    if (hov) a.setHint(customHint ? std::string(customHint) : (desc->name + ": " + (on ? "on" : "off") + "   (click to switch)"));
    ImGui::PopID();
    ImGui::PopID();
  };

  auto toolBtn = [&](const char* id, float x, float y, float w, float h, const char* label, bool on, ImU32 toneCol, const char* hint) {
    ImGui::PushID(id);
    const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
    ImGui::SetCursorScreenPos(p0);
    const bool clicked = ImGui::InvisibleButton("##wtool", cv.sz(w, h));
    const bool hov = ImGui::IsItemHovered();
    const float r = cv.d(3.0f);
    if (on) {
      const ImU32 tTop = theme::mix(P.surface800, toneCol, C.dark ? 0.22f : 0.16f);
      const ImU32 tBot = theme::mix(P.surface900, toneCol, C.dark ? 0.14f : 0.10f);
      dusk::vgradRect(cv.dl, p0, p1, tTop, tBot, r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(toneCol, C.dark ? 0.72f : 0.85f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), toneCol, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, C.raisedBorder, r, 0, 1.0f);
    }
    const float fsz = cv.font(9.2f);
    ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
    const ImU32 txtCol = on ? (C.dark ? toneCol : C.textHi) : hov ? C.text : C.textDim;
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)), txtCol, label);
    ImGui::PopFont();
    if (hov && hint && *hint) a.setHint(hint);
    ImGui::PopID();
    return clicked;
  };

  // Memoized waveform + real 256-sample 1f-11f harmonic DFT telemetry.
  const uint64_t telKey = livegraph::Hasher().floats(st.params).bytes(st.data.data(), st.data.size()).value();
  const WsTelemetry& tel = livegraph::memo<WsTelemetry>(t.key(), 0x57535445ull).get(telKey, [&](WsTelemetry& o) {
    constexpr int kN = 256;
    double sig[kN];
    double mean = 0.0;
    for (int i = 0; i < kN; ++i) {
      const double x = 0.74 * std::sin(2.0 * dsp::kPi * static_cast<double>(i) / static_cast<double>(kN));
      const double y = gWet * waveshaperCurve(st, x * gPre) + gDry * x;
      sig[i] = y;
      mean += y;
    }
    mean /= static_cast<double>(kN);
    if (center) {
      for (int i = 0; i < kN; ++i) sig[i] -= mean;
    }
    double mags[WsTelemetry::kHarmN] = {};
    for (int h = 1; h <= WsTelemetry::kHarmN; ++h) {
      double re = 0.0, im = 0.0;
      for (int i = 0; i < kN; ++i) {
        const double ang = 2.0 * dsp::kPi * static_cast<double>(h * i) / static_cast<double>(kN);
        re += sig[i] * std::cos(ang);
        im -= sig[i] * std::sin(ang);
      }
      mags[h - 1] = (2.0 / static_cast<double>(kN)) * std::hypot(re, im);
    }
    const double f1 = std::max(1e-6, mags[0]);
    double sumSq = 0.0;
    for (int h = 1; h < WsTelemetry::kHarmN; ++h) sumSq += mags[h] * mags[h];
    o.thdPct = static_cast<float>(std::clamp(std::sqrt(sumSq) / f1 * 100.0, 0.0, 999.9));
    for (int h = 0; h < WsTelemetry::kHarmN; ++h)
      o.harmDb[h] = static_cast<float>(std::max(-54.0, 20.0 * std::log10(std::max(1e-5, mags[h] / f1))));
    const double dcSub = center ? mean : 0.0;
    for (int i = 0; i <= WsTelemetry::kWaveN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(WsTelemetry::kWaveN);
      const double xin = 0.74 * std::sin(4.0 * dsp::kPi * u);
      const double yout = gWet * waveshaperCurve(st, xin * gPre) + gDry * xin - dcSub;
      o.preWave[i] = static_cast<float>(xin);
      o.postWave[i] = static_cast<float>(std::clamp(yout, -1.0, 1.0));
    }
    for (int k = 0; k < kShapePoints; ++k) {
      const double u = -1.0 + 2.0 * static_cast<double>(k) / static_cast<double>(kShapePoints - 1);
      o.pts17[k] = static_cast<float>(std::clamp(waveshaperCurve(st, u), -1.0, 1.0));
    }
  });

  // ---- Row 0: Top Telemetry & Quick-Mode Bar (y=8, h=32)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) dusk::card(cv, 12, 8, 796, 32);
  if (b2ed::items(t)) {
    static const char* kStageModes[2] = {"Reference", "dB Mode"};
    tonePills("ws_top_cls", WsClassic, 304, 13, 146, 22, kStageModes, 2, classic ? 0 : 1, C.hot, 9.4f,
              [&](int idx) { a.doc.setParam(t.pid(WsClassic), idx == 0 ? 1.0 : 0.0, false); });
    static const char* kPolModes[2] = {"Unipolar", "Bipolar"};
    tonePills("ws_top_pol", WsBipolar, 458, 13, 128, 22, kPolModes, 2, unipolar ? 0 : 1, C.mod, 9.4f,
              [&](int idx) { applyPolarity(idx == 0); });

    // Oversampling status badge
    static const char* kOsBadge[5] = {"1x OS", "2x OS", "4x OS", "8x OS", "16x OS"};
    const ImVec2 bp0 = cv.p(594, 14), bp1 = cv.p(648, 34);
    const ImU32 osCol = osIdx > 0 ? C.led : C.textDim;
    cv.dl->AddRectFilled(bp0, bp1, theme::withAlpha(osCol, C.dark ? 0.14f : 0.12f), cv.d(3.0f));
    cv.dl->AddRect(bp0, bp1, theme::withAlpha(osCol, C.dark ? 0.55f : 0.70f), cv.d(3.0f), 0, 1.0f);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.2f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.2f), bp0, bp1, osIdx > 0 ? (C.dark ? C.led : C.textHi) : C.textDim, kOsBadge[osIdx]);
    ImGui::PopFont();

    // Precision / LUT status readout
    const dusk::Canvas& cvBar = cv;
    const dusk::Canvas cv = b2ed::pulled(cvBar, 40);
    char lutBuf[32];
    std::snprintf(lutBuf, sizeof lutBuf, "%s \xC2\xB7 %s", hq ? "HQ" : "STD", unipolar ? "16K LUT" : "32K LUT");
    ImGui::PushFont(app().fontMono, cv.font(9.2f));
    const ImVec2 lsz = ui::TextSizeExact(lutBuf);
    const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.2f), cv.p(0, 8).y, cv.d(32.0f));
    cv.dl->AddText(ImVec2(cv.p(772, 0).x - lsz.x, ly), C.textDim, lutBuf);
    ImGui::PopFont();

    const float outDb = dusk::tapPeakDb(t.tap(a));
    dusk::meterBar(cv, 781, 14, 10, 20, outDb, false, 48.0f);  // one bar: the tap is mono
  }
  if (b2ed::inStrip()) return;

  // ---- Row 1: Upper Visualiser Stage (y=48..314, h=266)
  // Upper Left: Hero Interactive Transfer Curve Lab (x=12, w=452, h=266)
  dusk::card(cv, 12, 48, 452, 266);
  {
    static const char* kInterpCaps[3] = {"LINEAR", "SMOOTH", "STEPS"};
    char rightCap[48];
    if (hasWs1) std::snprintf(rightCap, sizeof rightCap, "%s \xC2\xB7 WS1 \xC2\xB7 %d PTS", unipolar ? "UNIPOLAR" : "BIPOLAR", curve.n);
    else std::snprintf(rightCap, sizeof rightCap, "%s \xC2\xB7 %s \xC2\xB7 17 PTS", unipolar ? "UNIPOLAR" : "BIPOLAR", kInterpCaps[interpIdx]);
    dusk::caption(cv, 22, 56, 432,
                  unipolar ? "SPLINE TRANSFER CURVE (0..+1 |IN| \xE2\x86\x92 |OUT|)" : "SPLINE TRANSFER CURVE (-1..+1 IN \xE2\x86\x92 OUT)",
                  rightCap, C.hot);

    auto [wp0, wp1] = dusk::well(cv, 22, 73, 432, 200);
    const float padL = cv.d(26.0f), padR = cv.d(12.0f), padT = cv.d(13.0f), padB = cv.d(18.0f);
    const ImVec2 ep0(wp0.x + padL, wp0.y + padT), ep1(wp1.x - padR, wp1.y - padB);
    const float pw = ep1.x - ep0.x, ph = ep1.y - ep0.y;

    // Axis ticks in well margins (-1 / 0 / +1 for bipolar; 0 / 0.5 / +1 for unipolar)
    const char* xLbl[3] = {unipolar ? "0" : "-1", unipolar ? "0.5" : "0", "+1"};
    const char* yLbl[3] = {"+1", unipolar ? "0.5" : "0", unipolar ? "0" : "-1"};
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int i = 0; i < 3; ++i) {
      const float frac = static_cast<float>(i) * 0.5f;
      const ImVec2 xsz = ui::TextSizeExact(xLbl[i]);
      const float tx = ep0.x + frac * pw - xsz.x * 0.5f;
      cv.dl->AddText(ImVec2(std::clamp(tx, wp0.x + cv.d(2.0f), wp1.x - xsz.x - cv.d(2.0f)), ep1.y + cv.d(3.5f)),
                     i == 1 ? C.textDim : C.textFaint, xLbl[i]);
      const ImVec2 ysz = ui::TextSizeExact(yLbl[i]);
      const float ty = ep0.y + frac * ph - ysz.y * 0.5f;
      cv.dl->AddText(ImVec2(ep0.x - cv.d(5.0f) - ysz.x, ty), i == 1 ? C.textDim : C.textFaint, yLbl[i]);
    }
    ImGui::PopFont();

    // Interactive WS1 spline editor (all theme-derived colours, zero hardcoded literals)
    envui::Style es;
    es.bg = C.wellBg;
    es.grid = C.gridSub;
    es.gridStrong = C.gridLine;
    es.line = C.hot;
    es.fill = theme::withAlpha(C.hot, C.dark ? 0.14f : 0.11f);
    es.point = C.textHi;
    es.pointHot = C.mod;
    es.handle = violet;
    es.text = C.textHi;

    envui::Opts o;
    o.xMax = 1.0;
    o.gridDiv = 4;
    o.gridEvery = unipolar ? 4 : 2;
    o.yLines = 4;
    o.snapDiv = ui.snap ? 16 : 0;
    o.freeze = ui.freeze;
    o.step = ui.step;
    o.lockEnds = true;
    o.centreLine = !unipolar;
    o.readout = [unipolar](double rx, double ry) {
      const double inV = unipolar ? rx : rx * 2.0 - 1.0;
      const double outV = unipolar ? ry : ry * 2.0 - 1.0;
      char b[48];
      std::snprintf(b, sizeof b, "in %+.2f \xE2\x86\x92 out %+.2f", inV, outV);
      return std::string(b);
    };

    const int res = envui::edit("##wsenv", ep0, ep1, curve, ui.env, o, es);
    if (res & envui::Changed) {
      PluginState ns = st;
      ns.data = wscurve::serialize(curve);
      syncPointsFromCurve(ns, curve, unipolar);
      setPluginState(a, t, ns, "edit waveshaper curve", 0x5753000000000000ull ^ t.key());
    }
    if (res & envui::Released) a.doc.endGesture();

    // Overlay unity diagonal y = x and live post-pre-amp input peak cursor inside plot
    cv.dl->PushClipRect(ep0, ep1, true);
    dusk::dashedLine(cv.dl, ImVec2(ep0.x, ep1.y), ImVec2(ep1.x, ep0.y), theme::withAlpha(C.textDim, 0.28f), cv.d(3.0f), cv.d(4.0f), 1.0f);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(ep0.x + cv.d(5.0f), ep0.y + cv.d(3.0f)), C.textFaint, "UNITY (y = x)");
    ImGui::PopFont();

    if (!t.isChannel()) {
      if (auto rt = a.builder.effectRuntime(t.owner, t.slot)) {
        const float pkRaw = rt->bands[0].load();
        const float pk = std::min(1.0f, pkRaw);
        if (pk > 1e-4f) {
          const float xm = unipolar ? pk : pk * 0.5f + 0.5f;
          const float xLo = unipolar ? 0.0f : (0.5f - pk * 0.5f);
          const float px = ep0.x + xm * pw;
          const float pxLo = ep0.x + xLo * pw;
          cv.dl->AddRectFilled(ImVec2(pxLo, ep0.y), ImVec2(px, ep1.y), theme::withAlpha(C.mod, C.dark ? 0.06f : 0.08f));
          dusk::dashedLine(cv.dl, ImVec2(px, ep0.y), ImVec2(px, ep1.y), theme::withAlpha(C.mod, 0.78f), cv.d(2.5f), cv.d(2.5f), 1.1f);
          const float py = ep1.y - static_cast<float>(std::clamp(curve.eval(xm), 0.0, 1.0)) * ph;
          dusk::glowDot(cv.dl, ImVec2(px, py), cv.d(3.5f), C.mod, C.dark);
          char pkBuf[24];
          std::snprintf(pkBuf, sizeof pkBuf, "IN %.1f dB", dsp::gainToDb(static_cast<double>(pkRaw)));
          ImGui::PushFont(app().fontMono, cv.font(9.0f));
          const ImVec2 psz = ui::TextSizeExact(pkBuf);
          const float lx = (px - cv.d(5.0f) - psz.x > ep0.x + cv.d(4.0f)) ? (px - cv.d(5.0f) - psz.x) : (px + cv.d(5.0f));
          cv.dl->AddText(ImVec2(lx, ep1.y - psz.y - cv.d(3.0f)), C.mod, pkBuf);
          ImGui::PopFont();
        }
      }
    }
    cv.dl->PopClipRect();

    // Curve interpolation selector + editor tool strip (y=282, h=22)
    static const char* kInterpLabels[3] = {"Linear", "Smooth", "Steps"};
    tonePills("ws_interp", WsInterp, 22, 282, 150, 22, kInterpLabels, 3, interpIdx, violet, 9.2f, [&](int idx) {
      PluginState ns = st;
      ns.params[static_cast<size_t>(WsInterp)] = static_cast<float>(idx);
      if (hasWs1) {
        wscurve::Curve cc = curve;
        const uint8_t m = idx == 1 ? static_cast<uint8_t>(menv::Smooth) : idx == 2 ? static_cast<uint8_t>(menv::Hold) : static_cast<uint8_t>(menv::SingleCurve);
        for (int i = 1; i < cc.n; ++i) {
          cc.mode[i] = m;
          if (idx == 0) cc.t[i] = 0.0f;
        }
        cc.prepare();
        ns.data = wscurve::serialize(cc);
        syncPointsFromCurve(ns, cc, unipolar);
      }
      setPluginState(a, t, ns, "waveshaper curve mode");
    });

    if (toolBtn("ws_snap", 180, 282, 46, 22, "Snap", ui.snap, C.mod, "Snap points to 1/16 grid")) ui.snap = !ui.snap;
    if (toolBtn("ws_step", 230, 282, 44, 22, "Step", ui.step, C.mod, "Step-draw flat segments across grid")) ui.step = !ui.step;
    if (toolBtn("ws_frz", 278, 282, 52, 22, "Freeze", ui.freeze, C.danger, "Lock curve against accidental edits")) ui.freeze = !ui.freeze;
    if (toolBtn("ws_rst", 340, 282, 54, 22, "Reset", false, C.hot, i18n::tr("Reset (straight line)"))) {
      PluginState ns = st;
      ns.data.clear();
      for (int k = 0; k < kShapePoints; ++k)
        ns.params[static_cast<size_t>(k)] = -1.0f + 2.0f * static_cast<float>(k) / static_cast<float>(kShapePoints - 1);
      setPluginState(a, t, ns, "reset curve");
    }
    if (toolBtn("ws_flip", 400, 282, 54, 22, "Flip", false, C.hot, i18n::tr("Flip vertically"))) {
      PluginState ns = st;
      wscurve::Curve nc = curve;
      for (int i = 0; i < nc.n; ++i) {
        nc.y[i] = 1.0f - nc.y[i];
        nc.t[i] = -nc.t[i];
      }
      nc.prepare();
      ns.data = wscurve::serialize(nc);
      syncPointsFromCurve(ns, nc, unipolar);
      setPluginState(a, t, ns, "flip curve");
    }
  }

  // Upper Right: Pre/Post Folded Waveform + 1f-11f Harmonic Spectrum (x=474, w=334, h=266)
  dusk::card(cv, 474, 48, 334, 266);
  {
    char drvBuf[40];
    std::snprintf(drvBuf, sizeof drvBuf, "DRIVE %.2fx (%+.1f dB)", gPre, preLawDb);
    dusk::caption(cv, 484, 56, 314, "PRE / POST FOLDED WAVEFORM", drvBuf, C.mod);

    auto [fp0, fp1] = dusk::well(cv, 484, 73, 314, 108);
    const float fw = fp1.x - fp0.x, fh = fp1.y - fp0.y;
    const float fPadX = cv.d(10.0f), fPadT = cv.d(16.0f), fPadB = cv.d(14.0f);
    const float fPlotW = fw - fPadX * 2.0f, fPlotH = fh - fPadT - fPadB;
    const float fMidY = fp0.y + fPadT + fPlotH * 0.5f;

    dusk::dashedLine(cv.dl, ImVec2(fp0.x + fPadX, fMidY), ImVec2(fp1.x - fPadX, fMidY), C.gridLine, cv.d(2.5f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(fp0.x + fPadX, fp0.y + fPadT + fPlotH * 0.14f), ImVec2(fp1.x - fPadX, fp0.y + fPadT + fPlotH * 0.14f), C.gridSub,
                     cv.d(2.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(fp0.x + fPadX, fp0.y + fPadT + fPlotH * 0.86f), ImVec2(fp1.x - fPadX, fp0.y + fPadT + fPlotH * 0.86f), C.gridSub,
                     cv.d(2.0f), cv.d(3.0f));

    ImVec2 prePts[WsTelemetry::kWaveN + 1], postPts[WsTelemetry::kWaveN + 1];
    for (int i = 0; i <= WsTelemetry::kWaveN; ++i) {
      const float px = fp0.x + fPadX + fPlotW * static_cast<float>(i) / static_cast<float>(WsTelemetry::kWaveN);
      prePts[i] = ImVec2(px, fMidY - tel.preWave[i] * fPlotH * 0.44f);
      postPts[i] = ImVec2(px, fMidY - tel.postWave[i] * fPlotH * 0.44f);
    }
    cv.dl->PushClipRect(fp0, fp1, true);
    for (int i = 0; i < WsTelemetry::kWaveN; i += 2)
      cv.dl->AddLine(prePts[i], prePts[i + 1], theme::withAlpha(C.mod, 0.82f), cv.d(1.15f));
    dusk::fillUnder(cv.dl, postPts, WsTelemetry::kWaveN + 1, fMidY, C.hot, C.dark ? 0.22f : 0.16f, 0.0f, fp0.y + fPadT);
    dusk::glowPoly(cv.dl, postPts, WsTelemetry::kWaveN + 1, C.hot, cv.d(1.75f), C.dark);
    cv.dl->PopClipRect();

    static const char* kOsWave[5] = {"2 CYCLES \xC2\xB7 1x OS", "2 CYCLES \xC2\xB7 2x OS", "2 CYCLES \xC2\xB7 4x OS", "2 CYCLES \xC2\xB7 8x OS",
                                     "2 CYCLES \xC2\xB7 16x OS"};
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(fp0.x + fPadX, fp0.y + cv.d(3.5f)), C.mod, "PRE SINE (DASH)");
    const char* postLbl = "POST FOLDED OUT";
    cv.dl->AddText(ImVec2(fp1.x - fPadX - ui::TextSizeExact(postLbl).x, fp0.y + cv.d(3.5f)), C.hot, postLbl);
    cv.dl->AddText(ImVec2(fp0.x + fPadX, fp1.y - cv.d(11.5f)), C.textFaint, kOsWave[osIdx]);
    const char* dcLbl = center ? "DC REMOVED" : "DC PASS";
    cv.dl->AddText(ImVec2(fp1.x - fPadX - ui::TextSizeExact(dcLbl).x, fp1.y - cv.d(11.5f)), center ? C.led : C.textFaint, dcLbl);
    ImGui::PopFont();

    // Bottom Right Scope: 1f-11f Harmonic Spectrum (real DFT)
    char thdBuf[28];
    std::snprintf(thdBuf, sizeof thdBuf, "THD %.1f%%", tel.thdPct);
    dusk::caption(cv, 484, 190, 314, "HARMONIC SPECTRUM (1f\xE2\x80\x93" "11f)", thdBuf, C.hot);

    auto [hp0, hp1] = dusk::well(cv, 484, 207, 314, 97);
    const float hw = hp1.x - hp0.x, hh = hp1.y - hp0.y;
    const float hPadL = cv.d(26.0f), hPadR = cv.d(8.0f), hPadT = cv.d(15.0f), hPadB = cv.d(15.0f);
    const float hPlotW = hw - hPadL - hPadR, hPlotH = hh - hPadT - hPadB;

    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int db : {0, -24, -48}) {
      const float gy = hp0.y + hPadT + (static_cast<float>(-db) / 54.0f) * hPlotH;
      dusk::dashedLine(cv.dl, ImVec2(hp0.x + hPadL, gy), ImVec2(hp1.x - hPadR, gy), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char dbLbl[8];
      std::snprintf(dbLbl, sizeof dbLbl, "%d", db);
      const ImVec2 dsz = ui::TextSizeExact(dbLbl);
      cv.dl->AddText(ImVec2(hp0.x + hPadL - cv.d(4.0f) - dsz.x, gy - dsz.y * 0.5f), C.textFaint, dbLbl);
    }
    {
      const float lx = dusk::legendItem(cv, ImVec2(hp0.x + hPadL + cv.d(2.0f), hp0.y + cv.d(3.0f)), C.hot, false, "ODD", C.textDim);
      dusk::legendItem(cv, ImVec2(lx, hp0.y + cv.d(3.0f)), C.mod, false, "EVEN", C.textDim);
    }

    const float slot = hPlotW / static_cast<float>(WsTelemetry::kHarmN);
    const float bw = std::clamp(slot - cv.d(5.0f), cv.d(6.0f), cv.d(16.0f));
    for (int i = 0; i < WsTelemetry::kHarmN; ++i) {
      const float norm = std::clamp((tel.harmDb[i] + 54.0f) / 54.0f, 0.03f, 1.0f);
      const float bh = norm * hPlotH;
      const float bx = hp0.x + hPadL + static_cast<float>(i) * slot + (slot - bw) * 0.5f;
      const float by = hp0.y + hPadT + hPlotH - bh;
      const bool isOdd = ((i + 1) % 2) == 1;
      const ImU32 barCol = i == 0 ? C.text : (isOdd ? C.hot : C.mod);
      cv.dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, hp0.y + hPadT + hPlotH), theme::withAlpha(barCol, i == 0 ? 0.65f : 0.86f), cv.d(1.5f));
      cv.dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, std::min(hp0.y + hPadT + hPlotH, by + cv.d(2.0f))), theme::withAlpha(C.textHi, 0.35f), cv.d(1.0f));
      if (i % 2 == 0 || i == 1) {
        char hl[8];
        std::snprintf(hl, sizeof hl, "%df", i + 1);
        const ImVec2 hsz = ui::TextSizeExact(hl);
        cv.dl->AddText(ImVec2(bx + (bw - hsz.x) * 0.5f, hp1.y - hsz.y - cv.d(2.5f)), i == 0 ? C.text : C.textFaint, hl);
      }
    }
    ImGui::PopFont();
  }

  // ---- Row 2: Three Balanced Dusk Grid Cards (y=322..452, h=130)
  // Card 1: Gain Staging (x=12, w=276, h=130)
  dusk::card(cv, 12, 322, 276, 130, true);
  {
    char gsRight[36];
    if (classic) std::snprintf(gsRight, sizeof gsRight, "WET %.0f%% \xC2\xB7 DRY %.0f%%", gWet * 100.0, gDry * 100.0);
    else std::snprintf(gsRight, sizeof gsRight, "MIX %.0f%%", mix * 100.0);
    dusk::caption(cv, 22, 331, 256, classic ? "GAIN STAGING (REFERENCE)" : "GAIN STAGING (dB MODE)", gsRight, classic ? C.hot : C.mod);

    ImGui::PushID("ws_stage_main");
    if (classic) {
      dusk::knob(a, t, cv, WsPreAmp, 64, 350, 38, "Pre Amp", 78, C.hot, true);
      dusk::knob(a, t, cv, WsMix, 150, 350, 38, "Mix", 78, C.mod, false);
      dusk::knob(a, t, cv, WsPost, 236, 350, 38, "Post Gain", 78, C.led, false);
    } else {
      dusk::knob(a, t, cv, WsPreGain, 64, 350, 38, "Pre Gain", 78, C.hot, true);
      dusk::knob(a, t, cv, WsMix, 150, 350, 38, "Mix", 78, C.mod, false);
      dusk::knob(a, t, cv, WsPostGain, 236, 350, 38, "Post Gain", 78, C.led, false);
    }
    ImGui::PopID();

    // Gain-law summary bar
    const ImVec2 rp0 = cv.p(22, 424), rp1 = cv.p(278, 444);
    cv.dl->AddRectFilled(rp0, rp1, C.fieldBg, cv.d(3.0f));
    cv.dl->AddRect(rp0, rp1, C.fieldBorder, cv.d(3.0f), 0, 1.0f);
    const float fillN = static_cast<float>(std::clamp(classic ? (preAmp - 0.5) : (preGainDb + 12.0) / 48.0, 0.05, 1.0));
    cv.dl->AddRectFilled(ImVec2(rp0.x + cv.d(2.0f), rp1.y - cv.d(2.5f)),
                         ImVec2(rp0.x + cv.d(2.0f) + (rp1.x - rp0.x - cv.d(4.0f)) * fillN, rp1.y - cv.d(1.0f)),
                         theme::withAlpha(C.hot, 0.85f), 1.0f);
    char lawBuf[48];
    std::snprintf(lawBuf, sizeof lawBuf, "%+.1f dB pre \xC2\xB7 %+.1f dB post", preLawDb, postLawDb);
    ImGui::PushFont(nullptr, cv.font(9.2f));
    const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.2f), rp0.y, rp1.y - rp0.y - cv.d(2.0f));
    cv.dl->AddText(ImVec2(rp0.x + cv.d(7.0f), ly), C.textDim, classic ? "Ref Gain Law" : "dB Gain Law");
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(9.2f));
    const ImVec2 lsz = ui::TextSizeExact(lawBuf);
    const float vy = theme::textTop(ImGui::GetFont(), cv.font(9.2f), rp0.y, rp1.y - rp0.y - cv.d(2.0f));
    cv.dl->AddText(ImVec2(rp1.x - cv.d(7.0f) - lsz.x, vy), C.textHi, lawBuf);
    ImGui::PopFont();
  }

  // Card 2: Symmetry & Conditioning (x=298, w=234, h=130)
  dusk::card(cv, 298, 322, 234, 130);
  {
    const char* symRight = unipolar ? (center ? "SYM + DC" : "SYMMETRIC") : (center ? "ASYM + DC" : "ASYMMETRIC");
    dusk::caption(cv, 308, 331, 214, "SYMMETRY & CONDITIONING", symRight, C.mod);
    toneToggle("ws_sym", WsBipolar, 308, 351, 214, 24, "Mirror Negative Half (Unipolar)", C.mod, [&](bool nextUni) { applyPolarity(nextUni); });
    toneToggle("ws_dc", WsCenter, 308, 381, 214, 24, "Remove DC Offset (Center)", C.led);
    toneToggle("ws_ref", WsClassic, 308, 411, 214, 24, "Reference Gain Staging", C.hot, {}, i18n::tr("Reference gain staging"));
  }

  // Card 3: Oversampling & Precision (x=542, w=266, h=130)
  dusk::card(cv, 542, 322, 266, 130);
  {
    // The reference engine (Reference staging + a drawn curve) oversamples with IIR half-bands up to 16x;
    // the standard engine uses FIR half-bands and stops at 8x.
    const bool refEngine = classic && hasWs1;
    dusk::caption(cv, 552, 331, 246, "OVERSAMPLING & PRECISION", refEngine ? "IIR HALF-BANDS" : "FIR HALF-BANDS, 8x MAX", C.led);
    static const char* kOsLabels[5] = {"Off", "2x", "4x", "8x", "16x"};
    tonePills("ws_os", WsOversample, 552, 351, 246, 24, kOsLabels, 5, osIdx, C.led, 9.5f,
              [&](int idx) { a.doc.setParam(t.pid(WsOversample), static_cast<double>(idx), false); });
    toneToggle("ws_hq", WsHq, 552, 381, 246, 24, "HQ (Interpolated Curve Table)", C.mod);
    toneToggle("ws_sm", WsSmooth, 552, 411, 246, 24, "Smooth Modulation (5 ms Ramp)", C.hot);
  }

  // ---- Row 3: Standby Gain Mode + Interactive 17-Point Transfer Array Footer (y=460..516, h=56)
  dusk::card(cv, 12, 460, 796, 56);
  {
    dusk::caption(cv, 22, 467, 304, classic ? "dB GAIN MODE (STANDBY)" : "REF GAIN MODE (STANDBY)",
                  classic ? "REF ACTIVE" : "dB ACTIVE", C.textFaint);
    ImGui::PushID("ws_standby");
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.78f);
    if (classic) {
      dusk::valueBar(a, t, cv, WsPreGain, 22, 485, 148, 22, "Pre Gain", C.textDim);
      dusk::valueBar(a, t, cv, WsPostGain, 178, 485, 148, 22, "Post Gain", C.textDim);
    } else {
      dusk::valueBar(a, t, cv, WsPreAmp, 22, 485, 148, 22, "Pre Amp", C.textDim);
      dusk::valueBar(a, t, cv, WsPost, 178, 485, 148, 22, "Post Gain", C.textDim);
    }
    ImGui::PopStyleVar();
    ImGui::PopID();

    cv.dl->AddLine(cv.p(338, 468), cv.p(338, 508), C.cardBorder, 1.0f);

    auto fmtPt = [](float v) {
      char b[16];
      if (std::fabs(v) < 0.005f) std::snprintf(b, sizeof b, "0.00");
      else std::snprintf(b, sizeof b, "%+.2f", v);
      return std::string(b);
    };
    char ptSum[64];
    std::snprintf(ptSum, sizeof ptSum, "P1 %s \xC2\xB7 P9 %s \xC2\xB7 P17 %s",
                  fmtPt(tel.pts17[0]).c_str(), fmtPt(tel.pts17[8]).c_str(), fmtPt(tel.pts17[16]).c_str());
    dusk::caption(cv, 350, 467, 448, "17-POINT TRANSFER ARRAY (P1\xE2\x80\x93" "P17)", ptSum, C.textDim);

    auto [bp0, bp1] = dusk::well(cv, 350, 483, 448, 26);
    const float bPadX = cv.d(8.0f), bPadY = cv.d(4.0f);
    const float bPlotW = (bp1.x - bp0.x) - bPadX * 2.0f;
    const float bPlotH = (bp1.y - bp0.y) - bPadY * 2.0f;
    const float bMidY = (bp0.y + bp1.y) * 0.5f;
    dusk::dashedLine(cv.dl, ImVec2(bp0.x + bPadX, bMidY), ImVec2(bp1.x - bPadX, bMidY), C.gridLine, cv.d(2.0f), cv.d(3.0f));

    const float slotW = bPlotW / static_cast<float>(kShapePoints);
    const float barW = std::max(cv.d(6.0f), slotW - cv.d(4.0f));
    const Song& song = a.doc.song();
    ImGui::PushID("ws_pts17");
    for (int k = 0; k < kShapePoints; ++k) {
      const ParamId pid = t.pid(k);
      auto desc = describeParam(song, pid);
      const float sx0 = bp0.x + bPadX + static_cast<float>(k) * slotW;
      const float bx = sx0 + (slotW - barW) * 0.5f;
      ImGui::PushID(k);
      ImGui::SetCursorScreenPos(ImVec2(sx0, bp0.y + bPadY));  // the plot's padding inside the well (inset rule)
      ImGui::InvisibleButton("##pt", ImVec2(slotW, bPlotH));
      const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
      double val = static_cast<double>(tel.pts17[k]);
      bool changed = false;
      if (desc) changed = pui::dragParamItem(a, pid, *desc, val, 110.0f, false);
      if (changed && hasWs1) {
        PluginState ns = st;
        ns.data.clear();
        for (int j = 0; j < kShapePoints; ++j) ns.params[static_cast<size_t>(j)] = tel.pts17[j];
        ns.params[static_cast<size_t>(k)] = static_cast<float>(std::clamp(val, -1.0, 1.0));
        setPluginState(a, t, ns, "edit transfer point", 0x5753500000000000ull ^ t.key());
      }
      const float v = changed ? static_cast<float>(val) : tel.pts17[k];
      const float barH = std::max(cv.d(2.0f), std::fabs(v) * bPlotH * 0.48f);
      const float by0 = v >= 0.0f ? (bMidY - barH) : bMidY;
      const float by1 = v >= 0.0f ? bMidY : (bMidY + barH);
      const ImU32 col = (act || hov) ? C.hot : (v >= 0.0f ? C.hot : C.mod);
      cv.dl->AddRectFilled(ImVec2(bx, by0), ImVec2(bx + barW, by1), theme::withAlpha(col, (act || hov) ? 0.98f : 0.78f), cv.d(1.5f));
      ImGui::PopID();
    }
    ImGui::PopID();
  }

  dusk::end(cv);
}

// B2: each editor's top bar on the plugin header row (b2ed strip pass): design x range, centre line, pull.
const pui::HeaderPartsReg kHdrAutoPan("gl.autopan", b2ed::stripParts<editorPanOMatic, 214, 780, 23, 40>);
const pui::HeaderPartsReg kHdrStereo("gl.stereo", b2ed::stripParts<editorStereoEnhancer, 276, 818, 24, 100>);
const pui::HeaderPartsReg kHdrChorus("gl.chorus", b2ed::stripParts<editorChorus, 434, 752, 24>);
const pui::HeaderPartsReg kHdrWaveShaper("gl.waveshaper", b2ed::stripParts<editorWaveShaper, 304, 792, 24, 40>);

}  // namespace

void editorGrossBeat(App& a, const PluginTarget& t, float width);  // PluginEditorsK3Gb.cpp

bool drawK3Editor(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st) return false;
  const std::string& ty = st->type;
  if (ty == "gl.utility") editorBalance(a, t, width);
  else if (ty == "gl.timegate") editorGrossBeat(a, t, width);
  else if (ty == "gl.autopan") editorPanOMatic(a, t, width);
  else if (ty == "gl.stereo") editorStereoEnhancer(a, t, width);
  else if (ty == "gl.chorus") editorChorus(a, t, width);
  else if (ty == "gl.waveshaper") editorWaveShaper(a, t, width);
  else return false;
  return true;
}

}  // namespace gl
