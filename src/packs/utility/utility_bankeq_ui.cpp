// Gridline — "utility" pack: Morph EQ (gl.bankeq) editor on the Dusk Grid (round 21, Option A), 860 px.
//   title band (wordmark);
//   Bands card: the edited curve's caption, curve options, the draw tool (Free / Line / Curve) and Analyse;
//   the 31 band-mode keys (click: on / off, right-click: lock against morph, shift and mix); the 31 bars of
//   the edited bank and curve with the played result (morph, shift, mix and master) as a line, over a grid;
//   the bank row (M for the master curve, 1 to 8, the morph position marked) and the curve (Level / Pan / Send);
//   Motion card (Shift, Mix, Morph, Smooth, Output) and Setup card (Send only, Add mode, Oversample, the send
//   target, Bandwidth).
// The bars: the tool draws (right-drag sets bands back to unity); in every tool Shift + drag moves the band
// under the pointer finely, the wheel nudges it (Shift: finer), a double-click sets it back to unity, and the
// readout shows the band. Each stroke, ramp, drag or wheel run is one undo step.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include "../../app/A11yGraphUi.h"  // K-475
#include "../../app/A11yTree.h"  // K-475 A8g
#include "../../app/DrawSmoothUi.h"
#include "../../app/DuskGridUi.h"
#include "../../core/I18n.h"
#include "../../core/Params.h"
#include "../spacefx/k401fx_ui.h"
#include "../synths/synths_dusk_ui.h"
#include "utility_widgets.h"
#include "../dynamics/hb2_parts.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::utility {

namespace {

using dusk::Canvas;
namespace lg = dusk::lg;

struct BankUi {
  ImVec2 last{0, 0}, lineStart{0, 0};
  bool erasing = false, analysing = false, fine = false;
  // The history position before the last press (a double-click's first click draws a step of its own;
  // the reset folds it in, so the double-click is one undo step).
  size_t pressPos = 0;
  int band = -1;
  uint64_t gesture = 0;
};
std::map<uint64_t, BankUi> bankUis;

uint64_t gestureKey(const PluginTarget& t, uint64_t tag) {
  return tag ^ (t.key() << 4) ^ static_cast<uint64_t>(ImGui::GetFrameCount());
}

int ival(const PluginState& s, int k, int def = 0) { return static_cast<int>(std::lround(val(s, k, static_cast<float>(def)))); }

// Bank index the canvas edits (master = 8).
int editBank(const PluginState& s) { return val(s, BqEditMaster) >= 0.5f ? kBqMaster : std::clamp(ival(s, BqEditBank), 0, kBqBanks - 1); }

float& bandVal(PluginState& s, int bank, int target, int band) { return s.params[static_cast<size_t>(bqValue(bank, target, band))]; }

std::string hzText(double hz) {
  char b[24];
  if (hz >= 1000) std::snprintf(b, sizeof b, "%.2f kHz", hz / 1000);
  else std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return b;
}

void optionsMenu(App& a, const PluginTarget& t, const PluginState& st, int bank, int target) {
  PluginState ns = st;
  const char* label = nullptr;
  if (ImGui::MenuItem(i18n::tr("Random curve"))) {
    std::mt19937 rng(static_cast<uint32_t>(ImGui::GetFrameCount()) * 2654435761u);
    std::uniform_real_distribution<float> d(-1.f, 1.f);
    float v = 0;
    for (int b = 0; b < kBqBands; ++b) {
      v = std::clamp(v * 0.75f + d(rng) * 0.3f, -0.8f, 0.8f);
      bandVal(ns, bank, target, b) = 1.0f + v;
    }
    label = "random curve";
  }
  if (ImGui::MenuItem(i18n::tr("Flat curve"))) {
    for (int b = 0; b < kBqBands; ++b) bandVal(ns, bank, target, b) = 1.0f;
    label = "flatten curve";
  }
  if (ImGui::MenuItem(i18n::tr("Invert curve"))) {
    for (int b = 0; b < kBqBands; ++b) bandVal(ns, bank, target, b) = 2.0f - bandVal(ns, bank, target, b);
    label = "invert curve";
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Interpolate banks 1 to 8"))) {
    for (int k = 1; k < kBqBanks - 1; ++k)
      for (int tt = 0; tt < kBqTargets; ++tt)
        for (int b = 0; b < kBqBands; ++b) {
          float x = static_cast<float>(k) / (kBqBanks - 1);
          bandVal(ns, k, tt, b) = bandVal(ns, 0, tt, b) * (1 - x) + bandVal(ns, kBqBanks - 1, tt, b) * x;
        }
    label = "interpolate banks";
  }
  if (bank != kBqMaster && ImGui::MenuItem(i18n::tr("Copy this bank to all banks"))) {
    for (int k = 0; k < kBqBanks; ++k)
      for (int tt = 0; tt < kBqTargets; ++tt)
        for (int b = 0; b < kBqBands; ++b) bandVal(ns, k, tt, b) = bandVal(ns, bank, tt, b);
    label = "copy bank";
  }
  if (ImGui::MenuItem(i18n::tr("All bands on"))) {
    for (int tt = 0; tt < kBqTargets; ++tt)
      for (int b = 0; b < kBqBands; ++b) ns.params[static_cast<size_t>(bqMode(tt, b))] = BmOn;
    label = "bands on";
  }
  if (label) setPluginState(a, t, ns, label);
}

}  // namespace

void editorBankEq(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || sp->params.size() < static_cast<size_t>(kBqCount)) return;
  const PluginState st = *sp;
  constexpr float kW = 860, kH = 460;
  BankUi& ui = bankUis[t.key()];
  ImGuiIO& io = ImGui::GetIO();
  const int target = std::clamp(ival(st, BqEditTarget), 0, kBqTargets - 1);
  const int bank = editBank(st);
  const int tool = std::clamp(ival(st, BqDrawMode, 2), 0, 2);
  static const char* const targetNames[kBqTargets] = {"Level", "Pan", "Send"};
  ImGui::PushID("gl.bankeq");
  const Canvas cv = dusk::begin(width, kW, kH, pui::headerDrawn(t) ? 40.0f : -1.0f);  // B2: the band carries only the name
  lg::traceCanvas(cv);
  const ImU32 tint = k401fx::familyColour("gl.bankeq"), lineTint = theme::litRole(theme::role::kGraph);
  packs::synths::duskx::titleBand(a, cv, "gl.bankeq", 6, 0, kW - 12, 0);
  const float M = lg::kM, G = lg::kGap, P = lg::kPad, C = lg::kCtl;

  // ================================================================ Bands card
  constexpr float cy = 46, chh = 400, cw = 588;
  lg::card(cv, "bands", M, cy, cw, chh);
  const float ty = cy + P;
  {
    char cap[48];
    if (bank == kBqMaster) std::snprintf(cap, sizeof cap, "%s \xC2\xB7 %s", i18n::tr("Master"), i18n::tr(targetNames[target]));
    else std::snprintf(cap, sizeof cap, "%s %d \xC2\xB7 %s", i18n::tr("Bank"), bank + 1, i18n::tr(targetNames[target]));
    const std::string u = lg::upper(cap);
    lg::text(cv, app().fontBold, lg::kFCap, M + P, ty + 7, cv.c.textDim, u.c_str());
  }
  const float anaW = 92, toolW = 186, optW = 44;
  const float anaX = M + cw - P - anaW, toolX = anaX - 10 - toolW, optX = toolX - 10 - optW;
  if (lg::button(cv, "##bqopt", optX, ty, optW, C, "...", false, "Curve options: random, flat, invert, interpolate banks 1 to 8, copy"))
    ImGui::OpenPopup("##bqopt");
  if (ImGui::BeginPopup("##bqopt")) {
    optionsMenu(a, t, st, bank, target);
    ImGui::EndPopup();
  }
  {
    static const char* const tools[3] = {"Free", C_("snap", "Line"), "Curve"};
    lg::seg(a, t, cv, BqDrawMode, toolX, ty, toolW, C, tools, 3, false, tint, false, "tool");
  }
  // Analyse (hold): accumulate the input per band, then flatten on release.
  {
    UtilityFx* fx = liveFx(a, t);
    BandTelemetry* tel = fx ? fx->bandTelemetry() : nullptr;
    lg::button(cv, "##bqana", anaX, ty, anaW, C, "Analyse", ui.analysing, "Hold while audio plays: on release the curve flattens the measured spectrum", tint);
    if (ImGui::IsItemActivated() && tel) {
      tel->reset.store(true);
      tel->capture.store(true);
      ui.analysing = true;
    }
    if (ImGui::IsItemDeactivated() && ui.analysing) {
      ui.analysing = false;
      if (tel) {
        tel->capture.store(false);
        if (tel->frames.load() > 0 && target != BtPan) {
          double rms[kBqBands], avg = 0;
          int cnt = 0;
          for (int b = 0; b < kBqBands; ++b) rms[b] = std::sqrt(std::max(0.0f, tel->energy[b].load()) / static_cast<double>(tel->frames.load()));
          for (int b = 4; b < kBqBands; ++b)
            if (bqBandHz(b) < a.engine.sampleRate() * 0.5) avg += rms[b], ++cnt;
          avg /= std::max(1, cnt);
          if (avg > 1e-7) {
            PluginState ns = st;
            for (int b = 0; b < kBqBands; ++b) {
              double g = b < 4 || rms[b] <= 0 ? 1.0 : std::min(4.0, avg / rms[b]);
              bandVal(ns, bank, target, b) = static_cast<float>(bqValueOfGain(g));
            }
            setPluginState(a, t, ns, "analyse curve");
          }
        }
      }
    }
  }

  // The bars' column grid (shared by the mode keys and the bars).
  const float gx = M + P, gw = cw - 2 * P;
  // ---- per-band mode keys ----
  {
    const float ky = ty + C + 10, kh = 14;
    const ImVec2 m0 = cv.p(gx, ky), m1 = cv.p(gx + gw, ky + kh);
    const float cellW = (m1.x - m0.x) / kBqBands;
    ImGui::SetCursorScreenPos(m0);
    ImGui::InvisibleButton("##bqmodes", ImVec2(m1.x - m0.x, m1.y - m0.y), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    a11ytree::node(a11y::Role::Image, i18n::tr("Band modes"));  // K-475 A8g: pointer edits
    lg::geo("btn", "modes", gx, ky, gw, kh);
    const bool hov = ImGui::IsItemHovered();
    const int hb = hov ? std::clamp(static_cast<int>((io.MousePos.x - m0.x) / cellW), 0, kBqBands - 1) : -1;
    for (int b = 0; b < kBqBands; ++b) {
      const int mode = std::clamp(ival(st, bqMode(target, b)), 0, 2);
      const ImVec2 c0(m0.x + b * cellW + cv.d(1.5f), m0.y), c1(m0.x + (b + 1) * cellW - cv.d(1.5f), m1.y);
      const ImU32 col = mode == BmOff ? cv.c.fieldBg : mode == BmLocked ? lineTint : tint;
      cv.dl->AddRectFilled(c0, c1, col, cv.d(2.5f));
      cv.dl->AddRect(c0, c1, mode == BmOff ? cv.c.fieldBorder : theme::withAlpha(cv.c.textHi, b == hb ? 0.9f : 0.0f), cv.d(2.5f), 0, 1.0f);
    }
    if (hb >= 0 && (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right))) {
      const int mode = std::clamp(ival(st, bqMode(target, hb)), 0, 2);
      const int next = ImGui::IsItemClicked(ImGuiMouseButton_Right) ? (mode == BmLocked ? BmOn : BmLocked) : (mode == BmOff ? BmOn : BmOff);
      a.doc.setParam(t.pid(bqMode(target, hb)), static_cast<float>(next), false);
    }
    if (hb >= 0) {
      static const char* const mn[3] = {i18n::N_("on"), i18n::N_("off"), i18n::N_("locked")};
      a.setHint(keycaps::fill(i18n::N_("Band %s (%s) mode: %s   (click: on / off \xC2\xB7 right-click: lock against morph, shift and mix)"),
                              {std::to_string(hb + 1), hzText(bqBandHz(hb)), i18n::tr(mn[std::clamp(ival(st, bqMode(target, hb)), 0, 2)])}));
    }
  }

  // ---- bars ----
  const float by = cy + chh - P - C;  // bank row
  const float wy = ty + C + 10 + 14 + 8, wh = by - 10 - wy;
  const auto g0g1w = dusk::well(cv, gx, wy, gw, wh);
  const ImVec2 g0 = g0g1w.first, g1 = g0g1w.second;
  lg::geo("display", "bars", gx, wy, gw, wh);
  const float pw = g1.x - g0.x, ph = g1.y - g0.y, cellW = pw / kBqBands;
  ImGui::SetCursorScreenPos(g0);
  ImGui::InvisibleButton("##bqcanvas", ImVec2(pw, ph), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  a11ytree::node(a11y::Role::Image, i18n::tr("Band levels"));
  const ImGuiID graphItem = ImGui::GetItemID();
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const float inset = cv.d(6.0f);
  auto vY = [&](double v) { return g1.y - inset - static_cast<float>(std::clamp(v, 0.0, 2.0) / 2.0) * (ph - 2 * inset); };
  auto yV = [&](float y) { return std::clamp(static_cast<double>(g1.y - inset - y) / (ph - 2 * inset) * 2.0, 0.0, 2.0); };
  auto bandAt = [&](float x) { return std::clamp(static_cast<int>((x - g0.x) / cellW), 0, kBqBands - 1); };
  {
    pui::DevPoints dp;
    dp.x0 = g0.x, dp.y0 = g0.y, dp.x1 = g1.x, dp.y1 = g1.y;
    dp.drag = act ? 0 : -1;
    pui::devPointsSet("bq.bars", dp);
  }
  // Grid: unity, the +-6 dB gains of the level law (or the pan halves), every third band.
  cv.dl->AddLine(ImVec2(g0.x + 1, vY(1.0)), ImVec2(g1.x - 1, vY(1.0)), cv.c.gridLine, 1.0f);
  const double gridVals[2] = {target == BtPan ? 0.5 : bqValueOfGain(0.5), target == BtPan ? 1.5 : bqValueOfGain(2.0)};
  for (double v : gridVals)
    cv.dl->AddLine(ImVec2(g0.x + 1, vY(v)), ImVec2(g1.x - 1, vY(v)), cv.c.gridSub, 1.0f);
  // Bars of the edited bank.
  const int hot = act && ui.band >= 0 ? ui.band : hov ? bandAt(io.MousePos.x) : -1;
  for (int b = 0; b < kBqBands; ++b) {
    const double v = val(st, bqValue(bank, target, b), 1);
    const float x0 = g0.x + b * cellW + cv.d(2.0f), x1 = g0.x + (b + 1) * cellW - cv.d(2.0f);
    const float y = vY(v), yb = target == BtPan ? vY(1.0) : g1.y - inset;
    const bool off = ival(st, bqMode(target, b)) == BmOff;
    const ImU32 col = off ? theme::withAlpha(cv.c.text, 0.15f) : theme::withAlpha(tint, b == hot ? 1.0f : 0.82f);
    cv.dl->AddRectFilled(ImVec2(x0, std::min(y, yb)), ImVec2(x1, std::max(y, yb) + (std::fabs(y - yb) < 1 ? 2.0f : 0.0f)), col, cv.d(2.0f));
  }
  // The played result (morph / shift / mix / master) as a line.
  {
    BankFrame fr;
    bankEffective(st.params.data(), val(st, BqShift), val(st, BqMix, 1), val(st, BqMorph), fr);
    ImVec2 pts[kBqBands];
    for (int b = 0; b < kBqBands; ++b) {
      const double v = target == BtPan ? 1.0 + fr.pan[b] : bqValueOfGain(fr.gain[target][b]);
      pts[b] = ImVec2(g0.x + (b + 0.5f) * cellW, vY(v));
    }
    cv.dl->PushClipRect(g0, g1, true);
    dusk::glowPoly(cv.dl, pts, kBqBands, lineTint, cv.d(1.8f), cv.c.dark);
    cv.dl->PopClipRect();
  }
  if (a11ygraph::on()) {  // K-475: the bars from the keyboard
    a11ygraph::Graph g;
    g.name = i18n::tr("Band levels");
    auto level = [&](int b) { return static_cast<double>(std::clamp(val(st, bqValue(bank, target, b), 1), 0.0f, 2.0f)); };
    for (int b = 0; b < kBqBands; ++b) {
      a11y::GraphPoint p;
      p.x = (b + 0.5) / kBqBands, p.y = level(b) / 2.0, p.moveX = false;
      g.pts.push_back(p);
    }
    g.shape.minPoints = g.shape.maxPoints = kBqBands;
    g.words = [&](int b, const a11y::GraphPoint&) {
      const auto d = describeParam(a.doc.song(), t.pid(bqValue(bank, target, b)));
      return hzText(bqBandHz(b)) + ", " + (d ? d->format(level(b)) : std::string());
    };
    g.at = [&](int b, const a11y::GraphPoint&) { return ImVec2(g0.x + (static_cast<float>(b) + 0.5f) * cellW, vY(level(b))); };
    a11ygraph::run(a, graphItem, g0, g1, g, [&](const a11ygraph::Edit& e) {
      PluginState ns = st;
      bandVal(ns, bank, target, e.sel) = static_cast<float>(e.pts[static_cast<size_t>(e.sel)].y * 2.0);
      setPluginState(a, t, ns, "adjust EQ band", (0x42514551ull << 32) ^ (t.key() << 4));
    });
  }
  // Drawing.
  auto paint = [&](PluginState& ns, float xa, double va, float xb, double vb) {
    if (xb < xa) std::swap(xa, xb), std::swap(va, vb);
    const int b0 = bandAt(xa), b1 = bandAt(xb);
    for (int b = b0; b <= b1; ++b) {
      const float cx = g0.x + (b + 0.5f) * cellW;
      const double tt = xb - xa > 1e-3f ? std::clamp((cx - xa) / (xb - xa), 0.0f, 1.0f) : 0.0;
      bandVal(ns, bank, target, b) = static_cast<float>(std::clamp(va + (vb - va) * tt, 0.0, 2.0));
    }
  };
  auto brush = [&](PluginState& ns, float x, double v) {  // the Curve tool: a bell-shaped brush
    const double centre = (x - g0.x) / cellW - 0.5;
    for (int b = 0; b < kBqBands; ++b) {
      const double d = (b - centre) / 1.6, w = std::exp(-d * d);
      if (w < 0.02) continue;
      float& cur = bandVal(ns, bank, target, b);
      cur = static_cast<float>(std::clamp(cur + (v - cur) * w, 0.0, 2.0));
    }
  };
  const bool dbl = hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
  // J-99: the Free tool goes through the shared smooth stroke (Alt: raw); one undo step per stroke.
  const bool pencil = tool == 0 && act && !ui.fine && !dbl && !ImGui::IsMouseDown(ImGuiMouseButton_Right);
  if (ImGui::IsItemActivated() && !dbl) ui.pressPos = a.doc.history().position();
  {
    float cur[kBqBands];
    for (int b = 0; b < kBqBands; ++b) cur[b] = static_cast<float>(std::clamp(val(st, bqValue(bank, target, b), 1), 0.0f, 2.0f));
    drawui::Spec spec;
    spec.surface = "bankeq";
    spec.lo = 0.0f;
    spec.hi = 2.0f;
    spec.p0 = g0;
    spec.p1 = g1;
    const double mx = (io.MousePos.x - g0.x) / pw;
    if (const std::vector<float>* res = drawui::stroke(a, ImGui::GetItemID(), pencil, mx, yV(io.MousePos.y), cur, kBqBands, spec)) {
      PluginState ns = st;
      for (int b = 0; b < kBqBands; ++b) bandVal(ns, bank, target, b) = (*res)[static_cast<size_t>(b)];
      if (ns.params != st.params) setPluginState(a, t, ns, "draw EQ bands", (0x42514550ull << 32) ^ (t.key() << 4));
    }
  }
  if (ImGui::IsItemActivated() && !dbl) {
    ui.gesture = gestureKey(t, 0x42514555ull << 32);
    ui.erasing = ImGui::IsMouseDown(ImGuiMouseButton_Right);
    ui.fine = io.KeyShift && !ui.erasing;
    ui.band = bandAt(io.MousePos.x);
    ui.last = ui.lineStart = io.MousePos;
    if (!ui.fine && (tool == 2 || ui.erasing)) {
      PluginState ns = st;
      const double v = ui.erasing ? 1.0 : yV(io.MousePos.y);
      if (ui.erasing) paint(ns, io.MousePos.x, v, io.MousePos.x, v);
      else brush(ns, io.MousePos.x, v);
      setPluginState(a, t, ns, "draw EQ bands", ui.gesture);
    }
  }
  if (act && !dbl) {
    if (ui.fine) {  // Shift: the band moves a sixth of the pointer's travel
      if (io.MouseDelta.y != 0 && ui.band >= 0) {
        PluginState ns = st;
        float& v = bandVal(ns, bank, target, ui.band);
        v = static_cast<float>(std::clamp(v - io.MouseDelta.y / (ph - 2 * inset) * 2.0 / 6.0, 0.0, 2.0));
        setPluginState(a, t, ns, "adjust EQ band", ui.gesture);
      }
    } else if (tool == 2 || ui.erasing) {
      if (io.MousePos.x != ui.last.x || io.MousePos.y != ui.last.y) {
        PluginState ns = st;
        const double va = ui.erasing ? 1.0 : yV(ui.last.y), vb = ui.erasing ? 1.0 : yV(io.MousePos.y);
        if (ui.erasing) {
          paint(ns, ui.last.x, va, io.MousePos.x, vb);
        } else {  // stamp every half band along the path
          const int steps = std::max(1, static_cast<int>(std::ceil(std::fabs(io.MousePos.x - ui.last.x) / (cellW * 0.5f))));
          for (int k = 1; k <= steps; ++k) {
            const float f = static_cast<float>(k) / steps;
            brush(ns, ui.last.x + (io.MousePos.x - ui.last.x) * f, va + (vb - va) * f);
          }
        }
        ui.last = io.MousePos;
        setPluginState(a, t, ns, "draw EQ bands", ui.gesture);
      }
    } else if (tool == 1) {
      cv.dl->AddLine(ui.lineStart, io.MousePos, lineTint, cv.d(1.5f));
    }
  }
  if (ImGui::IsItemDeactivated()) {
    if (tool == 1 && !ui.erasing && !ui.fine && !dbl) {
      PluginState ns = st;
      paint(ns, ui.lineStart.x, yV(ui.lineStart.y), io.MousePos.x, yV(io.MousePos.y));
      if (ns.params != st.params) setPluginState(a, t, ns, "draw EQ line", ui.gesture);
    }
    ui.fine = false;
    ui.band = -1;
    a.doc.endGesture();
  }
  if (hov && !act && io.MouseWheel != 0) {
    const int b = bandAt(io.MousePos.x);
    PluginState ns = st;
    float& v = bandVal(ns, bank, target, b);
    v = std::clamp(v + io.MouseWheel * (io.KeyShift ? 0.005f : 0.02f), 0.f, 2.f);
    setPluginState(a, t, ns, "nudge EQ band", 0x42515757ull ^ (t.key() << 4) ^ static_cast<uint64_t>(b));
  }
  if (dbl) {
    a.doc.endGesture();
    PluginState ns = st;
    bandVal(ns, bank, target, bandAt(io.MousePos.x)) = 1.0f;
    setPluginState(a, t, ns, "reset EQ band");
    a.doc.endGesture();
    const size_t n = a.doc.history().position() - std::min(ui.pressPos, a.doc.history().position());
    if (n >= 2 && n <= 3) a.doc.squashSteps(n, "reset EQ band");
  }
  if (hov || act) {
    const int b = hot >= 0 ? hot : bandAt(io.MousePos.x);
    const double v = val(st, bqValue(bank, target, b), 1);
    char rd[96];
    if (target == BtPan)
      std::snprintf(rd, sizeof rd, "%d  %s  %+.0f%%", b + 1, hzText(bqBandHz(b)).c_str(), (v - 1) * 100);
    else
      std::snprintf(rd, sizeof rd, "%d  %s  %s", b + 1, hzText(bqBandHz(b)).c_str(), fmtDb(static_cast<float>(20 * std::log10(std::max(1e-9, bqGain(v)))), " dB").c_str());
    dusk::graphReadout(rd, g0, g1);
    static const char* const toolHint[3] = {
        i18n::N_("Band %s   (drag: paint \xC2\xB7 right-drag: unity \xC2\xB7 Shift+drag: fine \xC2\xB7 wheel: nudge \xC2\xB7 double-click: unity)"),
        i18n::N_("Band %s   (drag: a ramp \xC2\xB7 right-drag: unity \xC2\xB7 Shift+drag: fine \xC2\xB7 wheel: nudge \xC2\xB7 double-click: unity)"),
        i18n::N_("Band %s   (drag: the curve brush \xC2\xB7 right-drag: unity \xC2\xB7 Shift+drag: fine \xC2\xB7 wheel: nudge \xC2\xB7 double-click: unity)")};
    a.setHint(keycaps::fill(toolHint[tool], {std::string(rd)}));
  }
  if (tool == 0) drawui::chip(a, "bankeq", g0, g1);

  // ---- bank row ----
  {
    lg::text(cv, app().fontBold, lg::kFCap, M + P, by + 7, cv.c.textDim, lg::upper(i18n::tr("Bank")).c_str());
    const float mX = M + P + 44;
    lg::button(cv, "##bqmaster", mX, by, 30, C, "M", bank == kBqMaster, "Draw the master curve (applied on top of the morphed banks)", tint);
    pui::devItemHere(t.pid(BqEditMaster));
    if (ImGui::IsItemClicked()) a.doc.setParam(t.pid(BqEditMaster), bank == kBqMaster ? 0.0 : 1.0, false);
    static const char* const banks[kBqBanks] = {"1", "2", "3", "4", "5", "6", "7", "8"};
    const float bX = mX + 38, bW = 8 * 30 + 7 * 4;  // K-544 (batch 4): 8 px after M
    if (lg::seg(a, t, cv, BqEditBank, bX, by, bW, C, banks, kBqBanks, false, bank == kBqMaster ? 0 : tint, false, "bank") && bank == kBqMaster)
      a.doc.setParam(t.pid(BqEditMaster), 0.0, false);
    // The morph position over the bank keys.
    const float mx = bX + 15 + static_cast<float>(std::clamp(val(st, BqMorph), 0.0f, 7.0f)) * 34;
    const ImVec2 tip = cv.p(mx, by - 2);
    cv.dl->AddTriangleFilled(ImVec2(tip.x - cv.d(4.0f), tip.y - cv.d(5.0f)), ImVec2(tip.x + cv.d(4.0f), tip.y - cv.d(5.0f)), tip, lineTint);
    const float tX = bX + bW + 16;
    lg::seg(a, t, cv, BqEditTarget, tX, by, M + cw - P - tX, C, targetNames, kBqTargets, false, lineTint, false, "curve");
  }

  // ================================================================ right column
  const float rx = M + cw + G, rw = kW - M - rx;
  constexpr float moH = 214;
  lg::card(cv, "motion", rx, cy, rw, moH, "Motion", tint);
  {
    const float cell = (rw - 2 * P) / 3, ky = cy + lg::kTitleH;
    lg::knob(a, t, cv, BqShift, rx + P + cell * 0.5f, ky, 40, "Shift", cell, tint, [](double x) {
      char b[16];
      std::snprintf(b, sizeof b, "%.1f oct", x);
      return std::string(b);
    });
    lg::knob(a, t, cv, BqMix, rx + P + cell * 1.5f, ky, 40, "Mix", cell, tint, [](double x) { return k401fx::pct(x); });
    lg::knob(a, t, cv, BqMorph, rx + P + cell * 2.5f, ky, 40, "Morph", cell, tint, [](double x) {
      char b[16];
      std::snprintf(b, sizeof b, "%.2f", x + 1);
      return std::string(b);
    });
    const float ky2 = ky + 84;
    lg::knob(a, t, cv, BqSmooth, rx + P + cell * 1.0f, ky2, 40, C_("smoothing", "Smooth"), cell, tint, [](double x) { return k401fx::pct(x); });
    lg::knob(a, t, cv, BqOutput, rx + P + cell * 2.0f, ky2, 40, "Output", cell, tint);
  }
  const float sy = cy + moH + G, sh = chh - moH - G;
  lg::card(cv, "setup", rx, sy, rw, sh, "Setup", lineTint);
  {
    // K-544 (batch 4): the name column fits the widest name beside the whole pair, so every pair is the same width and
    // the column's edges line up (the pair shrank in the row whose name did not fit; "Oversample" was cut)
    static const char* const tn[3] = {"Send only", "Add mode", C_("short label", "Oversample")};
    float nameW = 0;  // as drawn when on (bold), or the pair gives way (K-545)
    for (const char* n : tn) nameW = std::max(nameW, dusk::onOffNameW(cv, n, lg::kFBody));
    const float tw = std::max(112.0f, std::ceil(nameW + dusk::onOffPairW(cv, lg::kFBody))), x0 = rx + P, y0 = sy + lg::kTitleH;
    const float row = C + 6;  // K-545: the send target has a row of its own (its name stood on its value beside the switches)
    lg::toggle(a, t, cv, BqSendOnly, x0, y0, tw, C, "Send only", tint);
    lg::toggle(a, t, cv, BqAddMode, x0, y0 + 2 * row, tw, C, "Add mode", tint);
    lg::toggle(a, t, cv, BqOversample, x0, y0 + 3 * row, tw, C, C_("short label", "Oversample"), tint);
    const float x1 = x0 + tw + 10, w1 = rx + rw - P - x1;
    lg::valueBar(a, t, cv, BqSendTo, x0, y0 + row, tw, C, "Send", lineTint, [](double v) {
      if (v < -0.5) return std::string("--");
      char b[8];
      std::snprintf(b, sizeof b, "%.0f", v);
      return std::string(b);
    });
    lg::knob(a, t, cv, BqBandwidth, x1 + w1 * 0.5f, y0 + row, 32, C_("short label", "Bandwidth"), w1, tint, [](double x) {
      char b[16];
      std::snprintf(b, sizeof b, "%.2f oct", x);
      return std::string(b);
    });
  }
  hb2::traceCanvas(a, t, cv);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::utility
