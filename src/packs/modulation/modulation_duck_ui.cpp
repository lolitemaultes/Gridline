// Gridline - "modulation" pack: Sidechain Ducker editor (gl.scduck), 760 x 418 design, round 22 option B.
//   title band (wordmark, tagline);
//   Ducking over time: the key's level and the gain it causes over two kick hits in one second, simulated with
//     the engine's own detector, curve and attack / release (duck_graph.h); a pad: left / right sets Release,
//     up / down the Threshold (the dashed line), the wheel Attack;
//   Curve: the static curve with the live key level on it and the gain reduction meter; a pad: left / right
//     sets the Threshold, up / down the Ratio, the wheel the Range;
//   Level (Threshold, Ratio, Range), Timing (Attack, Release), Key (Sidechain input / Own signal, Listen, the
//     tracks keying it and Add sidechain from...).
// All 7 parameters have a control; ids, ranges and defaults are unchanged. Grid: 14 px margin, 10 px between
// cards, one knob line shared by the Level and Timing cards.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include "../../core/I18n.h"
#include "../../core/PluginParams.h"
#include "../../core/Project.h"
#include "../models/b21_ui.h"
#include "duck_graph.h"
#include "modulation.h"

namespace gl::packs::modulation {

void duckEditorB(App& a, const PluginTarget& t, float width);

namespace {

using dusk::Canvas;
namespace lg = dusk::lg;
namespace b21 = models::b21;
namespace dg = duckgraph;

constexpr float kW = 760.0f, kH = 418.0f;
constexpr const char* kType = "gl.scduck";
constexpr float kM = 14.0f, kG = 10.0f, kIn = 14.0f, kKnob = 40.0f;

dg::Law lawOf(const PluginState& s) {
  auto p = [&](int k, float d) { return static_cast<size_t>(k) < s.params.size() ? s.params[static_cast<size_t>(k)] : d; };
  dg::Law l;
  l.threshold = p(SdThreshold, -24), l.ratio = std::max(1.0f, p(SdRatio, 4)), l.range = p(SdDepth, 60);
  l.attack = p(SdAttack, 0.003f), l.release = p(SdRelease, 0.15f);
  return l;
}

std::string msText(double s) { return s < 0.1 ? b21::fmt("%.1f ms", s * 1000.0) : b21::fmt("%.0f ms", s * 1000.0); }

void addSidechainMenu(App& a, ObjectId owner) {
  if (!ImGui::BeginPopup("##addkeys")) return;
  const Song& s = a.doc.song();
  for (size_t i = 1; i < s.mixer.size(); ++i) {
    if (s.mixer[i].id == owner) continue;
    if (ImGui::MenuItem(mixerTrackName(s, i).c_str())) {
      a.doc.beginGroup("sidechain route");
      bool exists = false;
      for (const auto& sd : s.mixer[i].sends) exists = exists || sd.to == owner;
      if (exists || a.doc.setSend(s.mixer[i].id, owner, 1.0f)) a.doc.setSendSidechain(s.mixer[i].id, owner, true);
      a.doc.endGroup();
    }
  }
  ImGui::EndPopup();
}

}  // namespace

void duckEditorB(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const Song& s = a.doc.song();
  ImGui::PushID(kType);
  const Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 fam = k401fx::familyColour(kType);
  const ImU32 keyCol = theme::litRole(theme::role::kSnap), timeCol = theme::litRole(theme::role::kPlay);
  k401fx::titleBand(a, cv, kType, kW);
  const dg::Law law = lawOf(*sp);
  float liveGr = 0.0f, liveIn = -120.0f;
  if (auto rt = t.isChannel() ? nullptr : a.builder.effectRuntime(t.owner, t.slot)) liveGr = rt->meter.load(), liveIn = rt->input.load();

  const float y0 = 54, gh = 200, cw = 230, gw = kW - 2 * kM - cw - kG;
  // ---- Ducking over time: two kick hits in one second at 4 kHz (the engine's laws at that rate)
  {
    lg::card(cv, "time", kM, y0, gw, gh, "Ducking over time", 0, i18n::tr("two kick hits, 1 s"));
    const float wx = kM + kIn, wy = y0 + 36, ww = gw - 2 * kIn, wh = gh - 50;
    const auto pw = dusk::well(cv, wx, wy, ww, wh);
    const ImVec2 p0 = pw.first, p1 = pw.second;
    constexpr int kN = 4000;
    constexpr double kSr = 4000.0;
    static double key[kN], gr[kN];
    for (int i = 0; i < kN; ++i) key[i] = dg::kickKey(i / kSr);
    dg::reduction(law, key, kN, kSr, gr);
    double peak = 0;
    for (double g : gr) peak = std::max(peak, g);
    const double scale = std::clamp(b21::niceCeil(std::max(6.0, peak)), 6.0, 60.0);
    // (the first line of the graph is the words' alone: the gain comes back to 0 dB at the right end and ran through the legend)
    const float ix0 = p0.x + cv.d(2), ix1 = p1.x - cv.d(2), iy0 = p0.y + cv.d(22), iy1 = p1.y - cv.d(3);
    auto X = [&](int i) { return ix0 + (ix1 - ix0) * static_cast<float>(i) / static_cast<float>(kN - 1); };
    auto YK = [&](double db) { return iy1 - static_cast<float>((std::clamp(db, -60.0, 0.0) + 60.0) / 60.0) * (iy1 - iy0); };
    auto YG = [&](double g) { return iy0 + static_cast<float>(std::clamp(g / scale, 0.0, 1.0)) * (iy1 - iy0); };
    cv.dl->PushClipRect(p0, p1, true);
    for (int k = 1; k < 8; ++k) {
      const float x = p0.x + (p1.x - p0.x) * static_cast<float>(k) / 8.0f;
      cv.dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), C.gridSub, 1.0f);
    }
    for (int k = 1; k < 4; ++k) {
      const float y = p0.y + (p1.y - p0.y) * static_cast<float>(k) / 4.0f;
      cv.dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), C.gridSub, 1.0f);
    }
    constexpr int kStep = 8;
    ImVec2 kp[kN / kStep + 1], gp[kN / kStep + 1];
    int m = 0;
    for (int i = 0; i < kN; i += kStep, ++m) kp[m] = ImVec2(X(i), YK(dg::kickLevelDb(i / kSr))), gp[m] = ImVec2(X(i), YG(gr[i]));
    dusk::fillUnder(cv.dl, kp, m, iy1, keyCol, 0.22f, 0.10f, iy0);
    cv.dl->AddPolyline(kp, m, theme::withAlpha(keyCol, 0.85f), 0, cv.d(1.2f));
    dusk::dashedLine(cv.dl, ImVec2(ix0, YK(law.threshold)), ImVec2(ix1, YK(law.threshold)), theme::withAlpha(fam, 0.75f), cv.d(3), cv.d(3), 1.0f);
    dusk::glowPoly(cv.dl, gp, m, fam, cv.d(1.7f), C.dark);
    cv.dl->PopClipRect();
    // The words' line: the threshold's value (left) and the legend (right).
    {
      const std::string gl = b21::fmt("gain (0 to -%.0f dB)", scale);
      ImGui::PushFont(nullptr, cv.font(lg::kFCap));
      const float w1 = ui::TextSizeExact(i18n::tr("key level")).x, w2 = ui::TextSizeExact(gl.c_str()).x;
      float lx = p1.x - cv.d(10) - (cv.d(18) + w1 + cv.d(10) + cv.d(18) + w2);
      lx = dusk::legendItem(cv, ImVec2(lx, p0.y + cv.d(6)), keyCol, false, i18n::tr("key level"), C.textDim);
      dusk::legendItem(cv, ImVec2(lx, p0.y + cv.d(6)), fam, false, gl.c_str(), C.textDim);
      const float ty = p0.y + cv.d(6) + std::round((ImGui::GetFontSize() - cv.font(9.0f)) * 0.5f);
      ImGui::PopFont();
      b21::axisText(cv, ImVec2(p0.x + cv.d(8), ty), b21::fmt("threshold %.0f dB", law.threshold).c_str(), -1);
    }
    dusk::graphPad(a, t, "##duck time", p0, p1, SdRelease, SdThreshold, SdAttack, false,
                   [&]() {
                     return b21::fmt("Threshold %.1f dB", law.threshold) + "   " + i18n::tr("Release") + " " + msText(law.release) + "   " +
                            i18n::tr("Attack") + " " + msText(law.attack) + "   " + b21::fmt("peak reduction %.1f dB", peak);
                   },
                   "duck time", true);
    b21::hintOver(a, cv, wx, wy, ww, wh,
                  b21::fmt("Threshold %.1f dB", law.threshold) + "   (drag left / right: Release, up / down: Threshold, scroll: Attack)");
  }
  // ---- Curve with the live key level and the gain reduction meter
  {
    const float cx = kM + gw + kG;
    lg::card(cv, "curve", cx, y0, cw, gh, "Curve");
    const float mw = 22, wx = cx + kIn, wy = y0 + 36, wh = gh - 50, ww = cw - 2 * kIn - mw - 8;
    const auto pw = dusk::well(cv, wx, wy, ww, wh);
    const ImVec2 p0 = pw.first, p1 = pw.second;
    auto FX = [&](double db) { return p0.x + static_cast<float>((db + 60.0) / 60.0) * (p1.x - p0.x); };
    auto FY = [&](double db) { return p1.y - static_cast<float>((std::clamp(db, -60.0, 0.0) + 60.0) / 60.0) * (p1.y - p0.y); };
    cv.dl->PushClipRect(p0, p1, true);
    for (int k = 1; k < 6; ++k) {
      const float x = p0.x + (p1.x - p0.x) * static_cast<float>(k) / 6.0f, y = p0.y + (p1.y - p0.y) * static_cast<float>(k) / 6.0f;
      cv.dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), C.gridSub, 1.0f);
      cv.dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), C.gridSub, 1.0f);
    }
    dusk::dashedLine(cv.dl, ImVec2(FX(-60), FY(-60)), ImVec2(FX(0), FY(0)), C.gridLine, cv.d(3), cv.d(3), 1.0f);
    ImVec2 pts[81];
    for (int i = 0; i <= 80; ++i) {
      const double x = -60.0 + 60.0 * i / 80.0;
      pts[i] = ImVec2(FX(x), FY(dg::transfer(law, x)));
    }
    dusk::fillUnder(cv.dl, pts, 81, p1.y, fam, 0.14f, 0.02f, p0.y);
    cv.dl->AddLine(ImVec2(FX(law.threshold), p0.y + 2), ImVec2(FX(law.threshold), p1.y - 2), theme::withAlpha(fam, 0.5f), 1.0f);
    dusk::glowPoly(cv.dl, pts, 81, fam, cv.d(1.7f), C.dark);
    if (liveIn > -60.0f) dusk::glowDot(cv.dl, ImVec2(FX(liveIn), FY(dg::transfer(law, liveIn))), cv.d(3.6f), C.textHi, C.dark);
    cv.dl->PopClipRect();
    b21::axisText(cv, ImVec2(p0.x + cv.d(6), p0.y + cv.d(4)), i18n::tr("out"), -1);
    b21::axisText(cv, ImVec2(p1.x - cv.d(6), p1.y - cv.d(17)), i18n::tr("key level in"), 1);
    dusk::graphPad(a, t, "##duck curve", p0, p1, SdThreshold, SdRatio, SdDepth, false,
                   [&]() {
                     return b21::fmt("Threshold %.1f dB", law.threshold) + "   " + b21::fmt("Ratio %.1f : 1", law.ratio) + "   " +
                            b21::fmt("Range %.0f dB", law.range);
                   },
                   "duck curve", true, true);
    dusk::meterBar(cv, wx + ww + 8, wy, mw, wh, liveGr, true, 24.0f);
    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(cv.p(wx + ww + 8, wy), cv.p(wx + ww + 8 + mw, wy + wh)))
      a.setHint(b21::fmt("Gain reduction now: %.1f dB (the meter spans 24 dB)", -liveGr));
  }

  // ---- Level, Timing, Key
  const float y1 = y0 + gh + kG, h = kH - kM - y1, w1 = 250, w2 = 170, w3 = kW - 2 * kM - w1 - w2 - 2 * kG;
  const float kr = y1 + 40;
  {
    lg::card(cv, "level", kM, y1, w1, h, "Level", fam);
    const float cell = (w1 - 2 * kIn) / 3.0f;
    auto cxi = [&](int i) { return kM + kIn + cell * (static_cast<float>(i) + 0.5f); };
    lg::knob(a, t, cv, SdThreshold, cxi(0), kr, kKnob, "Threshold", cell, fam, [](double v) { return b21::fmt("%.1f dB", v); });
    lg::knob(a, t, cv, SdRatio, cxi(1), kr, kKnob, "Ratio", cell, fam, [](double v) { return b21::fmt("%.1f : 1", v); });
    lg::knob(a, t, cv, SdDepth, cxi(2), kr, kKnob, "Range", cell, fam, [](double v) { return b21::fmt("%.0f dB", v); });
  }
  {
    const float x = kM + w1 + kG;
    lg::card(cv, "timing", x, y1, w2, h, "Timing", timeCol);
    const float cell = (w2 - 2 * kIn) / 2.0f;
    lg::knob(a, t, cv, SdAttack, x + kIn + cell * 0.5f, kr, kKnob, "Attack", cell, timeCol, [](double v) { return msText(v); });
    lg::knob(a, t, cv, SdRelease, x + kIn + cell * 1.5f, kr, kKnob, "Release", cell, timeCol, [](double v) { return msText(v); });
  }
  {
    const float x = kM + w1 + w2 + 2 * kG, ix = x + kIn, iw = w3 - 2 * kIn;
    lg::card(cv, "key", x, y1, w3, h, "Key", keyCol);
    static const char* src[2] = {"Sidechain input", "Own signal"};
    lg::seg(a, t, cv, SdSource, ix, y1 + 38, iw, lg::kCtl, src, 2, false, keyCol, false, "key source");
    const float r2 = y1 + 38 + lg::kCtl + 8, lw = 100;
    lg::toggle(a, t, cv, SdListen, ix, r2, lw, lg::kCtl, "Listen", keyCol, false, "listen");
    const ObjectId owner = t.owner;
    const bool fx = !t.isChannel();
    const bool addKeyHit = lg::button(cv, "##addkey", ix + lw + 8, r2, iw - lw - 8, lg::kCtl, "Add sidechain from...", false,
                                      "Routes a track to this one as a sidechain-only send (it is not mixed in)");
    if (a11ytree::collecting()) {  // K-475 A8c: opens the list of tracks (disabled on a channel, where it cannot)
      a11ytree::node(a11y::Role::Button, i18n::tr("Add sidechain from..."));
      if (!fx) a11ytree::states(a11y::state::Disabled);
    }
    if (addKeyHit && fx)
      ImGui::OpenPopup("##addkeys");
    if (fx) addSidechainMenu(a, owner);
    std::string keys;
    if (fx)
      for (size_t i = 0; i < s.mixer.size(); ++i)
        for (const auto& sd : s.mixer[i].sends)
          if (sd.to == owner && sd.sidechain) keys += (keys.empty() ? "" : ", ") + mixerTrackName(s, i);
    const std::string line = keys.empty() ? std::string(i18n::tr("No sidechain route into this track yet.")) : std::string(i18n::tr("Keyed by:")) + " " + keys;
    const ImVec2 q0 = cv.p(ix, r2 + lg::kCtl + 10), q1 = cv.p(ix + iw, r2 + lg::kCtl + 28);
    cv.dl->PushClipRect(q0, q1, true);
    lg::text(cv, nullptr, lg::kFCap + 0.5f, ix, r2 + lg::kCtl + 12, keys.empty() ? C.textFaint : C.textDim, line.c_str());
    cv.dl->PopClipRect();
    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(q0, q1)) a.setHint(line);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
