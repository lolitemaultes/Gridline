// Gridline - "modulation" pack: Keyboard Mod editor (gl.keyctl), 780 x 458 design, round 22 option B.
//   title band (wordmark, tagline; the Out and Vel outputs read out at the right);
//   Key values: one bar per key C1 .. B7 standing right over its key on the piano strip below (drag across the
//     bars to draw, Alt: raw; the key playing now lit), the strip plays the channel while held, and the auto
//     map row (Ramp, White keys, Smooth, Invert, Clear);
//   Smoothing: the response of the output to a key press and release, drawn with the engine's own smoothing
//     (KeyboardController::render: value += (target - value) * coef, Attack while rising, Release while
//     falling), with the Attack and Release knobs;
//   Note off: the Note-off value switch and its level (sent when every key is up).
// All 4 parameters and the 128 key values have a control; ids, ranges and defaults are unchanged.
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "../../app/DrawSmoothUi.h"
#include "../../app/DuskPianoUi.h"
#include "../../core/I18n.h"
#include "../../core/PluginParams.h"
#include "../models/b21_ui.h"
#include "../synths/hdr_parts.h"
#include "../../app/ModRing.h"
#include "modulation.h"
#include "modulation_dsp.h"
#include "modulation_editors.h"

namespace gl::packs::modulation {

void keyEditorB(App& a, const PluginTarget& t, float width);

namespace {

using dusk::Canvas;
namespace lg = dusk::lg;
namespace b21 = models::b21;
namespace pn = dusk::piano;

constexpr float kW = 780.0f, kH = 458.0f;
constexpr const char* kType = "gl.keyctl";
constexpr float kM = 14.0f, kG = 10.0f, kIn = 14.0f;
constexpr int kLo = 24, kHi = 107;  // C1 .. B7

std::string msText(double s) { return s < 0.1 ? b21::fmt("%.1f ms", s * 1000.0) : s < 1.0 ? b21::fmt("%.0f ms", s * 1000.0) : b21::fmt("%.2f s", s); }

// The key the strip is playing now, per editor.
std::map<uint64_t, int>& stripKey() {
  static std::map<uint64_t, int> m;
  return m;
}

// B2: the controller's live outputs (the key's value and the velocity) on the plugin header row; drawn alone
// (a device chain card) they stay in its title band.
constexpr const char* kOutHint = "The controller's outputs now: the key's value and the velocity (drag onto a control to modulate it)";
pui::HeaderParts keyHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  // K-518 (user approved 2026-12-11): the two live outputs as framed readouts on the header row (bare text floated there)
  const float w = hdr::readoutW(i18n::tr("Out"), "100.0%");
  const float wv = hdr::readoutW(i18n::tr("Vel"), "100.0%");
  p.switchesW = hdr::width(w + hdr::kGap + wv);
  p.switches = [w, wv](App& a2, const PluginTarget& t2) {
    const EditTarget e = targetFor(a2, t2, 0);
    const float outV = e.output(0), velV = e.output(1);
    // K-476 M1: each readout is its output's drag source (drag onto a control to modulate it).
    const ImVec2 r0 = ImGui::GetCursorScreenPos();
    hdr::readout(i18n::tr("Out"), b21::fmt("%.1f%%", outV * 100.0), w, 0, kOutHint);
    if (e.owner != kNoId) modring::sourceItem(mod::controllerSource(e.owner, e.slot, 0), "Key value", r0, ImVec2(r0.x + w, r0.y + hdr::kCtl));
    const ImVec2 r1 = ImGui::GetCursorScreenPos();
    hdr::readout(i18n::tr("Vel"), b21::fmt("%.1f%%", velV * 100.0), wv, 0, kOutHint);
    if (e.owner != kNoId) modring::sourceItem(mod::controllerSource(e.owner, e.slot, 1), "Velocity", r1, ImVec2(r1.x + wv, r1.y + hdr::kCtl));
    hdr::end();
  };
  return p;
}
const pui::HeaderPartsReg kKeyHeader(kType, keyHeader);

}  // namespace

// The response the Smoothing graph draws: `n` values over `span` seconds, from `rest` toward `press` at
// `onAt` and toward `release` (or holding, when `release` < 0) at `offAt`, with the engine's coefficients.
void keyResponse(double attack, double releaseTime, double rest, double press, double release, double span, double onAt, double offAt, int n,
                 float* out) {
  const double sr = n / span;
  auto coef = [&](double s) { return s <= 0 ? 1.0 : 1.0 - std::exp(-1.0 / (s * sr)); };
  const double ca = coef(attack), cr = coef(releaseTime);
  double v = rest;
  for (int i = 0; i < n; ++i) {
    const double tt = i / sr;
    const double tg = tt < onAt ? rest : tt < offAt ? press : (release < 0 ? press : release);
    v += (tg - v) * (tg > v ? ca : cr);
    out[i] = static_cast<float>(v);
  }
}

void keyEditorB(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  EditTarget e = targetFor(a, t, width);
  std::vector<float> vals = parseKeyValues(sp->data);
  ImGui::PushID(kType);
  // B2: under the plugin header the title band is left out (its live outputs are on the header row).
  const bool hdr = pui::headerDrawn(t);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 fam = k401fx::familyColour(kType);
  const ImU32 smCol = theme::litRole(theme::role::kPlay), offCol = theme::litRole(theme::role::kSnap);
  const float outV = e.output(0), velV = e.output(1);
  const int playing = e.output(2) > 0.5f ? static_cast<int>(std::lround(e.output(3) * 127.0f)) : -1;
  if (!hdr) {
    hdr::noteOwnBand(kType);
    k401fx::titleBand(a, cv, kType, kW, 240);
    const float rw = 110, ry = 8, rh = 24;
    dusk::readout(cv, kW - kM - rw, ry, rw, rh, i18n::tr("Vel"), b21::fmt("%.1f%%", velV * 100.0).c_str(), velV, smCol, false, C.text);
    dusk::readout(cv, kW - kM - 2 * rw - 10, ry, rw, rh, i18n::tr("Out"), b21::fmt("%.1f%%", outV * 100.0).c_str(), outV, fam, false, fam);
    b21::hintOver(a, cv, kW - kM - 2 * rw - 10, ry, 2 * rw + 10, rh, kOutHint);
  }

  // ---- Key values over the piano strip
  const float y0 = 54, ch = 230;
  lg::card(cv, "keys", kM, y0, kW - 2 * kM, ch, "Key values", fam, i18n::tr("drag to draw, Alt: raw"));
  const float kx = kM + kIn, kw = kW - 2 * kM - 2 * kIn, by = y0 + 34, bh = 82, py = by + bh + 6, ph = 62;
  const pn::Keys keys = pn::layout(kx, py, kw, ph, kLo, kHi);
  int& held = stripKey()[t.key()];
  {
    const auto pw = dusk::well(cv, kx, by, kw, bh);
    const ImVec2 p0 = pw.first, p1 = pw.second;
    for (int k = 1; k < 4; ++k) {
      const float y = p0.y + (p1.y - p0.y) * static_cast<float>(k) / 4.0f;
      cv.dl->AddLine(ImVec2(p0.x + 1, y), ImVec2(p1.x - 1, y), C.gridSub, 1.0f);
    }
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##vals", ImVec2(p1.x - p0.x, p1.y - p0.y));
    a11ytree::node(a11y::Role::Image, i18n::tr("Key values"));  // K-475 A8g: pointer edits
    const bool act = ImGui::IsItemActive(), hov = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();
    const float top = p0.y + cv.d(4), bot = p1.y - cv.d(2);
    // Each key's cell along the axis: its bar's centre (bars stand over their keys, so the axis is not even).
    drawsmooth::Axis axis;
    axis.reserve(static_cast<size_t>(kHi - kLo + 1));
    for (int k = kLo; k <= kHi; ++k) axis.push_back((keys.centre(k) - kx) / kw);
    drawui::Spec spec;
    spec.surface = "keyctl";
    spec.p0 = p0;
    spec.p1 = p1;
    spec.axis = axis;
    if (const std::vector<float>* res =
            drawui::stroke(a, ImGui::GetItemID(), act, (io.MousePos.x - p0.x) / (p1.x - p0.x), std::clamp((bot - io.MousePos.y) / (bot - top), 0.0f, 1.0f),
                           &vals[static_cast<size_t>(kLo)], kHi - kLo + 1, spec)) {
      for (int k = kLo; k <= kHi; ++k) vals[static_cast<size_t>(k)] = (*res)[static_cast<size_t>(k - kLo)];
      PluginState st = *sp;
      st.data = formatKeyValues(vals);
      if (!(st == *sp)) e.set(st, "draw key values", e.key ^ 0x4B455956ull);
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    int hk = -1;
    if (hov) {
      float best = 1e9f;
      const float mx = kx + (io.MousePos.x - p0.x) / cv.s;
      for (int k = kLo; k <= kHi; ++k)
        if (std::fabs(keys.centre(k) - mx) < best) best = std::fabs(keys.centre(k) - mx), hk = k;
    }
    for (int k = kLo; k <= kHi; ++k) {
      const float v = std::clamp(vals[static_cast<size_t>(k)], 0.0f, 1.0f);
      const float w = keys.keyW(k) * (pn::black(k) ? 0.62f : 0.5f);
      const float cxk = keys.centre(k);
      const bool lit = k == playing || k == held || k == hk;
      const ImU32 col = lit ? fam : theme::withAlpha(fam, pn::black(k) ? 0.55f : 0.85f);
      const float yt = bot - v * (bot - top);
      cv.dl->AddRectFilled(ImVec2(cv.p(cxk - w * 0.5f, 0).x, yt), ImVec2(cv.p(cxk + w * 0.5f, 0).x, bot), col, cv.d(1));
    }
    if (hk >= 0) {
      const std::string r = pn::noteName(hk) + "  " + b21::fmt("%.0f%%", vals[static_cast<size_t>(hk)] * 100.0);
      b21::axisText(cv, ImVec2(p0.x + cv.d(8), p0.y + cv.d(5)), r.c_str(), -1);
      a.setHint(r + "   (" + i18n::tr("drag to draw values, Alt: raw") + ")");
    }
    drawui::chip(a, "keyctl", p0, p1);
  }
  {
    bool down = false;
    const int over = pn::draw(cv, keys, "##keyctl keys", [&](int k) { return k == playing || k == held ? fam : 0; }, {}, true, &down);
    pn::play(a, t, over, down, &held);
    if (over >= 0) a.setHint(pn::noteName(over) + ": " + b21::fmt("%.0f%%", vals[static_cast<size_t>(over)] * 100.0) + "   (" + i18n::tr("hold to play") + ")");
  }
  {  // Auto map
    const float ry = y0 + ch - kIn - lg::kCtl;
    lg::text(cv, app().fontBold, lg::kFCap, kx, ry + 7, C.textDim, lg::upper(i18n::tr("Auto map")).c_str());
    const float bx = kx + 84, bw = (kx + kw - bx - 4 * 8) / 5.0f;  // K-544 (batch 5): actions 8 px apart (6)
    static const bool black[12] = {false, true, false, true, false, false, true, false, true, false, true, false};
    struct Map {
      const char* id;
      const char* label;
      const char* hint;
    };
    static const Map maps[5] = {{"##ramp", "Ramp", "Values rise evenly from C1 to B7"},
                                {"##white", "White keys", "White keys rise evenly; each black key takes the key below it"},
                                {"##smooth", C_("smoothing", "Smooth"), "Softens the steps between neighbouring keys"},
                                {"##invert", C_("flip", "Invert"), "Turns every value upside down"},
                                {"##clear", "Clear", "Sets every key to 0"}};
    static const char* const kMapSeg[5] = {"ramp", "whiteKeys", "smooth", "invert", "clear"};
    for (int i = 0; i < 5; ++i) {
      const bool mapHit = lg::button(cv, maps[i].id, bx + static_cast<float>(i) * (bw + 8), ry, bw, lg::kCtl, maps[i].label, false, maps[i].hint); gsf::live::item((std::string("maps/") + kMapSeg[i]).c_str()); if (!mapHit) continue;
      std::vector<float> v = vals;
      if (i == 0)
        for (int k = 0; k < 128; ++k) v[static_cast<size_t>(k)] = std::clamp((k - kLo) / static_cast<float>(kHi - kLo), 0.0f, 1.0f);
      if (i == 1) {
        int whites = 0, idx = 0;
        for (int k = kLo; k <= kHi; ++k) whites += black[k % 12] ? 0 : 1;
        for (int k = kLo; k <= kHi; ++k) {
          if (!black[k % 12]) v[static_cast<size_t>(k)] = static_cast<float>(idx++) / static_cast<float>(std::max(1, whites - 1));
          else v[static_cast<size_t>(k)] = v[static_cast<size_t>(k - 1)];
        }
      }
      if (i == 2) {
        std::vector<float> o = v;
        for (int k = 1; k < 127; ++k) o[static_cast<size_t>(k)] = (v[static_cast<size_t>(k - 1)] + 2 * v[static_cast<size_t>(k)] + v[static_cast<size_t>(k + 1)]) / 4;
        v = o;
      }
      if (i == 3)
        for (auto& x : v) x = 1.0f - x;
      if (i == 4) std::fill(v.begin(), v.end(), 0.0f);
      PluginState st = *sp;
      st.data = formatKeyValues(v);
      e.set(st, std::string("key values: ") + maps[i].label, 0);
    }
  }

  // ---- Smoothing (the response drawn) and Note off
  const float y1 = y0 + ch + kG, h = kH - kM - y1, w3 = 220, w2 = kW - 2 * kM - w3 - kG;
  {
    lg::card(cv, "smoothing", kM, y1, w2, h, "Smoothing", smCol);
    const float kc = 170, wx = kM + kIn, wy = y1 + 34, ww = w2 - 2 * kIn - kc, wh = h - 48;
    const auto pw = dusk::well(cv, wx, wy, ww, wh);
    const ImVec2 p0 = pw.first, p1 = pw.second;
    const double atk = getParam(a.doc.song(), t.pid(KcAttack)).value_or(0.01), rel = getParam(a.doc.song(), t.pid(KcRelease)).value_or(0.05);
    const bool noteOff = getParam(a.doc.song(), t.pid(KcNoteOff)).value_or(0) >= 0.5;
    const double offLv = getParam(a.doc.song(), t.pid(KcNoteOffValue)).value_or(0);
    const int key = playing >= 0 ? playing : 64;
    const double press = vals[static_cast<size_t>(key)], rest = noteOff ? offLv : 0.0;
    const double A = 5.0 * atk, R = 5.0 * rel;
    const double span = b21::niceCeil((A + R) * 1.25 + 0.004);
    const double onAt = span * 0.04, offAt = onAt + A + span * 0.04;
    constexpr int kN = 400;
    float v[kN];
    keyResponse(atk, rel, rest, press, noteOff ? offLv : -1.0, span, onAt, offAt, kN, v);
    const float ix0 = p0.x + cv.d(3), ix1 = p1.x - cv.d(3), iy0 = p0.y + cv.d(18), iy1 = p1.y - cv.d(16);
    auto X = [&](double tt) { return ix0 + static_cast<float>(tt / span) * (ix1 - ix0); };
    auto Y = [&](double val) { return iy1 - static_cast<float>(std::clamp(val, 0.0, 1.0)) * (iy1 - iy0); };
    b21::timeAxis(cv, ix0, ix1, p1.y - cv.d(14), p0.y + cv.d(2), span, 4);
    ImVec2 tg[6] = {ImVec2(ix0, Y(rest)), ImVec2(X(onAt), Y(rest)), ImVec2(X(onAt), Y(press)), ImVec2(X(offAt), Y(press)),
                    ImVec2(X(offAt), Y(noteOff ? offLv : press)), ImVec2(ix1, Y(noteOff ? offLv : press))};
    cv.dl->AddPolyline(tg, 6, theme::withAlpha(C.textDim, 0.6f), 0, 1.0f);
    ImVec2 pts[kN];
    for (int i = 0; i < kN; ++i) pts[i] = ImVec2(ix0 + (ix1 - ix0) * static_cast<float>(i) / static_cast<float>(kN - 1), Y(v[i]));
    dusk::fillUnder(cv.dl, pts, kN, iy1, smCol, 0.16f, 0.02f, iy0);
    dusk::glowPoly(cv.dl, pts, kN, smCol, cv.d(1.7f), C.dark);
    // K-539: the labels never run into each other: "note off" starts after the key's label when the two
    // markers are close (a short attack), and the right-hand note is left out when there is no room for it.
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    float labelEnd = p0.x;
    for (int m = 0; m < 2; ++m) {
      const float x = X(m ? offAt : onAt);
      dusk::dashedLine(cv.dl, ImVec2(x, p0.y + cv.d(16)), ImVec2(x, iy1), C.gridLine, cv.d(3), cv.d(3), 1.0f);
      const std::string s = m ? std::string(i18n::tr("note off")) : std::string(i18n::tr("key")) + " " + pn::noteName(key);
      const float lx = std::max(x + cv.d(4), labelEnd + cv.d(8));
      b21::axisText(cv, ImVec2(lx, p0.y + cv.d(3)), s.c_str(), -1);
      labelEnd = lx + ui::TextSizeExact(s.c_str()).x;
    }
    const char* holds = i18n::tr("holds after note off");
    if (!noteOff && p1.x - cv.d(6) - ui::TextSizeExact(holds).x >= labelEnd + cv.d(10))
      b21::axisText(cv, ImVec2(p1.x - cv.d(6), p0.y + cv.d(3)), holds, 1);
    ImGui::PopFont();
    b21::hintOver(a, cv, wx, wy, ww, wh,
                  "How the output follows a press of " + pn::noteName(key) + " and its release: Attack " + msText(atk) + ", Release " + msText(rel));
    const float cell = kc / 2.0f, kxk = wx + ww;
    lg::knob(a, t, cv, KcAttack, kxk + cell * 0.5f, y1 + 44, 40, "Attack", cell, smCol, [](double s) { return msText(s); });
    lg::knob(a, t, cv, KcRelease, kxk + cell * 1.5f, y1 + 44, 40, "Release", cell, smCol, [](double s) { return msText(s); });
  }
  {
    const float x = kM + w2 + kG, ix = x + kIn, iw = w3 - 2 * kIn;
    lg::card(cv, "noteoff", x, y1, w3, h, "Note off", offCol);
    lg::toggle(a, t, cv, KcNoteOff, ix, y1 + 38, iw, lg::kCtl, "Note-off value", offCol, false, "note off");
    const bool on = getParam(a.doc.song(), t.pid(KcNoteOff)).value_or(0) >= 0.5;
    lg::valueBar(a, t, cv, KcNoteOffValue, ix, y1 + 38 + lg::kCtl + 8, iw, lg::kCtl, "Level", offCol, {}, false);
    lg::text(cv, nullptr, lg::kFCap + 0.5f, ix, y1 + 38 + 2 * (lg::kCtl + 8) + 6, C.textFaint,
             on ? i18n::tr("Sent when every key is up") : i18n::tr("Off: the last value holds"));
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
