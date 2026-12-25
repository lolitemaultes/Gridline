// Gridline — "utility" pack: Curve EQ (gl.drawneq) editor on the Dusk Grid (round 21, Option A), 860 px.
//   title band (wordmark);
//   Curve card: tool row (curve menu, Draw / Line / Points, latency), the graph (the snapshot being drawn,
//   its 23 points, the other snapshots faint, the response the engine plays after morph, depth, shift and
//   output, over the live output spectrum), the snapshot row (A-D) and the phase switch;
//   Shape card (Shift, Depth, Glide, Output) and Morph card (the X / Y pad over the four snapshots).
// The graph: Draw paints (right-drag flattens), Line draws a ramp, Points moves the nearest point; in every
// tool Shift + drag moves the nearest point finely, the wheel nudges it (Shift: finer), a double-click sets
// it back to 0 dB, and the readout shows the point under the pointer. Each stroke, ramp, drag or wheel run
// is one undo step. The snapshot and tool shown are this person's view (not parameters).
#include "../../app/A11yGraphUi.h"  // K-475
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "../../core/KeyCaps.h"  // K-475 A8g
#include "../../app/DrawSmoothUi.h"
#include "../../app/DuskGridUi.h"
#include "../../core/I18n.h"
#include "../spacefx/k401fx_ui.h"
#include "../synths/synths_dusk_ui.h"
#include "utility_widgets.h"
#include "../dynamics/hb2_parts.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::utility {

void editorCurveEqB21(App& a, const PluginTarget& t, float width);

namespace {

using dusk::Canvas;
namespace lg = dusk::lg;

constexpr float kW = 860, kH = 460;
enum DrawMode { DmFree, DmLine, DmPoints };

struct CeView {
  int snap = 0;
  int mode = DmFree;
  ImVec2 last{0, 0}, lineStart{0, 0};
  int point = -1;
  bool erasing = false, fine = false;
  // The history position before the last press (a double-click's first click draws a step of its own;
  // the reset folds it in, so the double-click is one undo step).
  size_t pressPos = 0;
  uint64_t gesture = 0;
  std::vector<float> respDb, respParams;
  double respSr = 0;
  float respW = 0;
  CeBank bank;
};
std::map<uint64_t, CeView> views;

uint64_t gestureKey(const PluginTarget& t, uint64_t tag) { return tag ^ (t.key() << 4) ^ static_cast<uint64_t>(ImGui::GetFrameCount()); }

// The response the engine plays (morphed snapshots, depth, shift, output; the bank's solved gains in
// minimum phase, the target curve in linear phase), one value per pixel column.
void respond(CeView& v, const PluginState& st, double sr, float gw, float gx) {
  if (v.respParams == st.params && v.respSr == sr && v.respW == gw) return;
  v.respParams = st.params, v.respSr = sr, v.respW = gw;
  if (v.bank.sr != sr) v.bank.prepare(sr);
  float morphed[kCeBands];
  ceMorph(st, val(st, CeMorphX), val(st, CeMorphY), morphed);
  const double depth = val(st, CeDepth, 1), shift = val(st, CeShift), out = val(st, CeOutput);
  const int W = std::max(2, static_cast<int>(gw));
  v.respDb.assign(static_cast<size_t>(W), 0.f);
  auto hzAt = [&](int x) { return k401fx::xHz(gx + static_cast<float>(x) * gw / static_cast<float>(W - 1), gx, gx + gw); };
  if (val(st, CePhase) >= 0.5f) {
    for (int x = 0; x < W; ++x) v.respDb[static_cast<size_t>(x)] = static_cast<float>(ceTargetDb(morphed, depth, shift, hzAt(x)) + out);
    return;
  }
  double target[kCeBands], gains[kCeBands];
  for (int b = 0; b < kCeBands; ++b) target[b] = ceTargetDb(morphed, depth, shift, ceBandHz(b));
  v.bank.solve(target, gains);
  Coefs c[kCeBands];
  for (int b = 0; b < kCeBands; ++b) c[b] = ceBandCoefs(sr, b, gains[b]);
  for (int x = 0; x < W; ++x) {
    const double hz = hzAt(x);
    double m = 1;
    for (int b = 0; b < kCeBands; ++b)
      if (std::fabs(gains[b]) > 1e-3) m *= c[b].magnitude(hz, sr);
    v.respDb[static_cast<size_t>(x)] = static_cast<float>(20 * std::log10(std::max(1e-9, m)) + out);
  }
}

std::string hzText(double hz) {
  char b[24];
  if (hz >= 1000) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000);
  else std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return b;
}

void curveMenu(App& a, const PluginTarget& t, const PluginState& st, CeView& v) {
  static const char* const names[kCeSnaps] = {"A", "B", "C", "D"};
  PluginState ns = st;
  auto pt = [&](int b) -> float& { return ns.params[static_cast<size_t>(cePoint(v.snap, b))]; };
  bool apply = false;
  const char* label = "edit curve";
  ImGui::TextDisabled(i18n::tr("Snapshot %s"), names[v.snap]);
  if (ImGui::MenuItem(i18n::tr("Flat"))) {
    for (int b = 0; b < kCeBands; ++b) pt(b) = 0;
    apply = true, label = "flatten curve";
  }
  if (ImGui::MenuItem(i18n::tr(C_("flip", "Invert")))) {
    for (int b = 0; b < kCeBands; ++b) pt(b) = -pt(b);
    apply = true, label = "invert curve";
  }
  if (ImGui::MenuItem(i18n::tr(C_("smoothing", "Smooth")))) {
    float tmp[kCeBands];
    for (int b = 0; b < kCeBands; ++b) tmp[b] = 0.25f * pt(std::max(0, b - 1)) + 0.5f * pt(b) + 0.25f * pt(std::min(kCeBands - 1, b + 1));
    for (int b = 0; b < kCeBands; ++b) pt(b) = tmp[b];
    apply = true, label = "smooth curve";
  }
  if (ImGui::MenuItem(i18n::tr("Random (gentle)"))) {
    std::mt19937 rng(static_cast<uint32_t>(ImGui::GetFrameCount()) * 2654435761u);
    std::uniform_real_distribution<float> d(-1.f, 1.f);
    float x = 0;
    for (int b = 0; b < kCeBands; ++b) {
      x = std::clamp(x * 0.8f + d(rng) * 2.5f, -9.f, 9.f);
      pt(b) = x;
    }
    apply = true, label = "random curve";
  }
  ImGui::Separator();
  for (int k = 0; k < kCeSnaps; ++k) {
    if (k == v.snap) continue;
    char item[48];
    std::snprintf(item, sizeof item, i18n::tr("Copy from %s"), names[k]);
    if (ImGui::MenuItem(item)) {
      for (int b = 0; b < kCeBands; ++b) pt(b) = st.params[static_cast<size_t>(cePoint(k, b))];
      apply = true, label = "copy snapshot";
    }
  }
  if (ImGui::MenuItem(i18n::tr("Copy to all snapshots"))) {
    for (int k = 0; k < kCeSnaps; ++k)
      for (int b = 0; b < kCeBands; ++b) ns.params[static_cast<size_t>(cePoint(k, b))] = st.params[static_cast<size_t>(cePoint(v.snap, b))];
    apply = true, label = "copy to all snapshots";
  }
  if (apply) setPluginState(a, t, ns, label);
}

// Three short bars (a menu glyph) centred in a button.
void menuGlyph(const Canvas& cv, float x, float y, float w, float h) {
  const ImVec2 c = cv.p(x + w * 0.5f, y + h * 0.5f);
  for (int i = -1; i <= 1; ++i)
    cv.dl->AddLine(ImVec2(c.x - cv.d(6.0f), c.y + cv.d(4.0f) * i), ImVec2(c.x + cv.d(6.0f), c.y + cv.d(4.0f) * i), cv.c.textDim, cv.d(1.4f));
}

}  // namespace

void editorCurveEqB21(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || sp->params.size() < static_cast<size_t>(CeCount)) return;
  const PluginState st = *sp;
  CeView& v = views[t.key()];
  ImGuiIO& io = ImGui::GetIO();
  const double sr = a.engine.sampleRate(), range = kCeRange;
  static const char* const snapNames[kCeSnaps] = {"A", "B", "C", "D"};
  ImGui::PushID("gl.drawneq");
  const Canvas cv = dusk::begin(width, kW, kH, pui::headerDrawn(t) ? 40.0f : -1.0f);  // B2: the band carries only the name
  lg::traceCanvas(cv);
  const ImU32 tint = k401fx::familyColour("gl.drawneq"), morphTint = theme::litRole(theme::role::kGraph);
  packs::synths::duskx::titleBand(a, cv, "gl.drawneq", 6, 0, kW - 12, 0);
  const float M = lg::kM, G = lg::kGap, P = lg::kPad, C = lg::kCtl;

  // ================================================================ Curve card
  constexpr float cy = 46, chh = 400, cw = 588;
  lg::card(cv, "curve", M, cy, cw, chh);
  {  // tool row
    const float ty = cy + P;
    if (lg::button(cv, "##cetools", M + P, ty, 32, C, "", false, "Curve tools: flat, invert, smooth, random, copy between snapshots"))
      ImGui::OpenPopup("##cetools");
    menuGlyph(cv, M + P, ty, 32, C);
    if (ImGui::BeginPopup("##cetools")) {
      curveMenu(a, t, st, v);
      ImGui::EndPopup();
    }
    static const char* const modes[3] = {"Draw", "Line", "Points"};
    static const char* const hints[3] = {"Draw: drag to paint the curve, right-drag to flatten", "Line: drag a straight ramp across the points",
                                         "Points: drag the nearest point up or down"};
    {  // K-544 (batch 4): the three tools are one choice, so one track, 8 px after the menu button
      const ImVec2 ta = cv.p(M + P + 40, ty), tb = cv.p(M + P + 40 + 264, ty + C);
      dusk::segTrack(cv, ta, tb);
      const float cw3 = (tb.x - ta.x) / 3.0f;
      for (int m = 0; m < 3; ++m) {
        ImGui::PushID(100 + m);
        ImGui::SetCursorScreenPos(ImVec2(ta.x + cw3 * static_cast<float>(m), ta.y));
        const bool modeHit = ImGui::InvisibleButton("##mode", ImVec2(cw3, tb.y - ta.y));
        gsf::live::item(("mode[#option:" + std::to_string(m) + "]").c_str());
        a11ytree::node(a11y::Role::Radio, i18n::tr(modes[m]));  // K-475
        a11ytree::states(v.mode == m ? a11y::state::Selected : 0);
        const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
        if (hov) a.setHint(i18n::tr(hints[m]));
        dusk::segInTrack(cv, ta, tb, 3, m, v.mode == m, hov, held, false, tint, i18n::tr(modes[m]), lg::kFBody, "curveeq::tool");
        if (modeHit) v.mode = m;
        ImGui::PopID();
      }
    }
    char lat[64];
    if (val(st, CePhase) >= 0.5f) std::snprintf(lat, sizeof lat, i18n::tr("latency %.0f ms"), kCeLinearLatency * 1000.0 / sr);
    else std::snprintf(lat, sizeof lat, "%s", i18n::tr("zero latency"));
    const std::string u = lg::upper(lat);
    lg::textRight(cv, app().fontBold, lg::kFCap, M + cw - P, ty + 7, cv.c.textDim, u.c_str());
  }
  // The graph.
  const float gx = M + P, gy = cy + P + C + 12, gw = cw - 2 * P, gh = chh - 2 * (P + C + 12);
  const auto g0g1w = dusk::well(cv, gx, gy, gw, gh);
  // K-539 (user 12-16): the frequency and dB axes sit a point's width inside the well, so the 20 Hz and 20 kHz
  // points show whole (they sat on its edges, cut in half by the clip) and a point at +-18 dB clears the well's
  // border; the well (w0..w1) stays the clip and the hit area.
  const ImVec2 w0 = g0g1w.first, w1 = g0g1w.second;
  const float inset = cv.d(7.0f);
  const ImVec2 g0(w0.x + inset, w0.y + inset), g1(w1.x - inset, w1.y - inset);
  lg::geo("display", "curve", gx, gy, gw, gh);
  const float pw = g1.x - g0.x, ph = g1.y - g0.y;
  auto bandX = [&](int b) { return g0.x + pw * static_cast<float>(b) / (kCeBands - 1); };
  auto dbY = [&](double db) { return g0.y + ph * 0.5f - static_cast<float>(gl::clampSafe(db, -range * 1.1, range * 1.1) / range) * ph * 0.5f; };
  auto yDb = [&](float y) { return gl::clampSafe((g0.y + ph * 0.5f - y) / (ph * 0.5f) * range, -range, range); };
  {  // live output spectrum, grid and labels inside the plot
    constexpr int N = 140;
    float db[N];
    pui::spectrum(t.tap(a), t.key(), N, db, sr);
    for (int k = 0; k < N; ++k) {
      const float hh = std::clamp((db[k] + 90.0f) / 90.0f, 0.0f, 1.0f) * (w1.y - w0.y);
      if (hh > 0.5f) cv.dl->AddRectFilled(ImVec2(k == 0 ? w0.x : g0.x + pw * k / N, w1.y - hh), ImVec2(k == N - 1 ? w1.x : g0.x + pw * (k + 1) / N, w1.y), theme::withAlpha(cv.c.text, 0.05f));
    }
    for (int dec = 1; dec <= 4; ++dec)
      for (int m = 1; m <= 9; ++m) {
        const double hz = std::pow(10.0, dec) * m;
        if (hz <= 20.0 || hz >= 20000.0) continue;
        const float x = k401fx::hzX(hz, g0.x, g1.x);
        cv.dl->AddLine(ImVec2(x, w0.y + 1), ImVec2(x, w1.y - 1), m == 1 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
      }
    for (int db : {12, 6, 0, -6, -12})
      cv.dl->AddLine(ImVec2(w0.x + 1, dbY(db)), ImVec2(w1.x - 1, dbY(db)), db == 0 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
  }
  // K-539: the scale's labels and the snapshot letter go over the curve, its fill and its points (drawn last below),
  // each on a plate of the plot's own background: a curve raised past +12 dB at the low end ran through "+12" and "+6".
  auto plate = [&](ImVec2 at, ImVec2 size) {
    const float px = cv.d(2.0f), py = cv.d(1.0f);  // (none below: a plate stops short of its own grid line and a curve on it)
    cv.dl->AddRectFilled(ImVec2(at.x - px, at.y - py), ImVec2(at.x + size.x + px, at.y + size.y), cv.c.wellBg, cv.d(2.0f));  // opaque: the ground the words sit on
  };
  auto axisLabels = [&] {
    ImGui::PushFont(app().fontMono, cv.font(lg::kFCap));
    const float fh = ImGui::GetFontSize();
    auto label = [&](ImVec2 at, const char* s) {
      plate(at, ImGui::CalcTextSize(s));
      cv.dl->AddText(at, cv.c.textDim, s);
    };
    for (int db : {12, 6, 0, -6, -12}) {
      char b[8];
      std::snprintf(b, sizeof b, db > 0 ? "+%d" : "%d", db);
      label(ImVec2(g0.x + cv.d(6.0f), dbY(db) - fh - cv.d(4.0f)), b);  // clear of a curve's glow on the line (2.4 px)
    }
    for (double hz : {100.0, 1000.0, 10000.0}) {
      const char* s = hz < 1000 ? "100" : hz < 10000 ? "1k" : "10k";
      label(ImVec2(k401fx::hzX(hz, g0.x, g1.x) + cv.d(4.0f), w1.y - fh - cv.d(4.0f)), s);
    }
    ImGui::PopFont();
    const float sw = lg::textW(cv, app().fontBold, lg::kFTitle, snapNames[v.snap]);
    plate(cv.p(gx + gw - 10 - sw, gy + 8), ImVec2(cv.d(sw), cv.font(lg::kFTitle)));
    lg::text(cv, app().fontBold, lg::kFTitle, gx + gw - 10 - sw, gy + 8, cv.c.textHi, snapNames[v.snap]);
  };
  ImGui::SetCursorScreenPos(w0);
  ImGui::InvisibleButton("##cegraph", ImVec2(w1.x - w0.x, w1.y - w0.y), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const ImGuiID graphItem = ImGui::GetItemID();
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  {
    pui::DevPoints dp;
    dp.x0 = g0.x, dp.y0 = g0.y, dp.x1 = g1.x, dp.y1 = g1.y;
    dp.drag = act ? 0 : -1;
    for (int b = 0; b < kCeBands; ++b)
      dp.pts.push_back({static_cast<double>(b) / (kCeBands - 1), 0.5 + 0.5 * st.params[static_cast<size_t>(cePoint(v.snap, b))] / range, 0.0});
    pui::devPointsSet("ce.graph", dp);
  }
  cv.dl->PushClipRect(w0, w1, true);
  for (int k = 0; k < kCeSnaps; ++k) {
    if (k == v.snap) continue;
    const float* pts = &st.params[static_cast<size_t>(cePoint(k, 0))];
    std::vector<ImVec2> line(static_cast<size_t>(std::max(2.0f, pw / 2)));
    for (size_t i = 0; i < line.size(); ++i) {
      const float x = g0.x + pw * static_cast<float>(i) / static_cast<float>(line.size() - 1);
      line[i] = ImVec2(x, dbY(ceCurveAt(pts, k401fx::xHz(x, g0.x, g1.x))));
    }
    cv.dl->AddPolyline(line.data(), static_cast<int>(line.size()), theme::withAlpha(cv.c.text, 0.16f), 0, 1.0f);
  }
  const float* cur = &st.params[static_cast<size_t>(cePoint(v.snap, 0))];
  respond(v, st, sr, pw, g0.x);
  {
    std::vector<ImVec2> r(v.respDb.size());
    for (size_t x = 0; x < v.respDb.size(); ++x) r[x] = ImVec2(g0.x + static_cast<float>(x) * pw / static_cast<float>(std::max<size_t>(1, r.size() - 1)), dbY(v.respDb[x]));
    if (r.size() > 1) {
      dusk::fillUnder(cv.dl, r.data(), static_cast<int>(r.size()), dbY(0.0), tint, cv.c.dark ? 0.22f : 0.16f, 0.03f);
      dusk::glowPoly(cv.dl, r.data(), static_cast<int>(r.size()), tint, cv.d(1.8f), cv.c.dark);
    }
  }
  int nearest = std::clamp(static_cast<int>(std::lround((io.MousePos.x - g0.x) / pw * (kCeBands - 1))), 0, kCeBands - 1);
  const int hot = act && v.point >= 0 ? v.point : hov ? nearest : -1;
  {
    std::vector<ImVec2> line(kCeBands);
    for (int b = 0; b < kCeBands; ++b) line[static_cast<size_t>(b)] = ImVec2(bandX(b), dbY(cur[b]));
    cv.dl->AddPolyline(line.data(), kCeBands, theme::withAlpha(cv.c.text, 0.55f), 0, cv.d(1.0f));
    for (int b = 0; b < kCeBands; ++b) {
      const bool h = b == hot;
      cv.dl->AddCircleFilled(line[static_cast<size_t>(b)], cv.d(h ? 5.5f : 3.2f), h ? tint : cv.c.cardBot, 14);
      cv.dl->AddCircle(line[static_cast<size_t>(b)], cv.d(h ? 5.5f : 3.2f), h ? cv.c.textHi : tint, 14, cv.d(1.2f));
    }
  }
  auto setPoints = [&](PluginState& ns, float x0, float db0, float x1, float db1) {
    if (x1 < x0) std::swap(x0, x1), std::swap(db0, db1);
    for (int b = 0; b < kCeBands; ++b) {
      const float bx = bandX(b), half = pw / (kCeBands - 1) * 0.5f;
      if (bx < x0 - half || bx > x1 + half) continue;
      const float tt = x1 - x0 > 1e-3f ? std::clamp((bx - x0) / (x1 - x0), 0.f, 1.f) : 0.f;
      ns.params[static_cast<size_t>(cePoint(v.snap, b))] = gl::clampSafe(db0 + (db1 - db0) * tt, -static_cast<float>(range), static_cast<float>(range));
    }
  };
  if (ImGui::IsItemActivated() && !(hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))) v.pressPos = a.doc.history().position();
  {  // J-99: free drawing through the shared smooth stroke (log-frequency points; Alt: raw)
    const bool pencil = v.mode == DmFree && act && !v.fine && !ImGui::IsMouseDown(ImGuiMouseButton_Right);
    drawui::Spec spec;
    spec.surface = "curveeq";
    spec.lo = -static_cast<float>(range);
    spec.hi = static_cast<float>(range);
    spec.p0 = g0;
    spec.p1 = g1;
    spec.chipCorner = 1;
    spec.axis.resize(kCeBands);
    for (int b = 0; b < kCeBands; ++b) spec.axis[static_cast<size_t>(b)] = static_cast<double>(b) / (kCeBands - 1);
    if (const std::vector<float>* res = drawui::stroke(a, ImGui::GetItemID(), pencil, std::clamp((io.MousePos.x - g0.x) / pw, 0.0f, 1.0f), yDb(io.MousePos.y), cur, kCeBands, spec)) {
      PluginState ns = st;
      for (int b = 0; b < kCeBands; ++b) ns.params[static_cast<size_t>(cePoint(v.snap, b))] = (*res)[static_cast<size_t>(b)];
      if (ns.params != st.params) setPluginState(a, t, ns, "draw EQ curve", 0x4345514400000000ull ^ (t.key() << 4));
    }
  }
  const bool dbl = hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
  if (ImGui::IsItemActivated() && !dbl) {
    v.gesture = gestureKey(t, 0x4345510000000000ull);
    v.erasing = ImGui::IsMouseDown(ImGuiMouseButton_Right);
    v.fine = io.KeyShift && !v.erasing;
    v.last = v.lineStart = io.MousePos;
    v.point = nearest;
    if (v.mode == DmFree && v.erasing) {
      PluginState ns = st;
      setPoints(ns, io.MousePos.x, 0.f, io.MousePos.x, 0.f);
      setPluginState(a, t, ns, "draw EQ curve", v.gesture);
    }
  }
  if (act && !dbl) {
    PluginState ns = st;
    bool edit = false;
    if (v.fine && v.point >= 0 && io.MouseDelta.y != 0) {  // Shift: the point moves a sixth of the pointer's travel
      float& p = ns.params[static_cast<size_t>(cePoint(v.snap, v.point))];
      p = gl::clampSafe(p - io.MouseDelta.y * static_cast<float>(2 * range / ph) / 6.0f, -static_cast<float>(range), static_cast<float>(range));
      edit = true;
    } else if (!v.fine && v.mode == DmFree && v.erasing && (io.MousePos.x != v.last.x || io.MousePos.y != v.last.y)) {
      setPoints(ns, v.last.x, 0.f, io.MousePos.x, 0.f);
      v.last = io.MousePos;
      edit = true;
    } else if (!v.fine && v.mode == DmPoints && v.point >= 0 && io.MouseDelta.y != 0) {
      ns.params[static_cast<size_t>(cePoint(v.snap, v.point))] = static_cast<float>(yDb(io.MousePos.y));
      edit = true;
    } else if (!v.fine && v.mode == DmLine) {
      cv.dl->AddLine(v.lineStart, io.MousePos, tint, cv.d(1.5f));
    }
    if (edit) setPluginState(a, t, ns, "draw EQ curve", v.gesture);
  }
  if (ImGui::IsItemDeactivated()) {
    if (v.mode == DmLine && !v.fine && !dbl) {
      PluginState ns = st;
      setPoints(ns, v.lineStart.x, v.erasing ? 0.f : static_cast<float>(yDb(v.lineStart.y)), io.MousePos.x,
                v.erasing ? 0.f : static_cast<float>(yDb(io.MousePos.y)));
      if (ns.params != st.params) setPluginState(a, t, ns, "draw EQ line", v.gesture);
    }
    v.fine = false;
    a.doc.endGesture();
  }
  if (dbl) {  // the nearest point back to 0 dB, one undo step
    a.doc.endGesture();
    PluginState ns = st;
    ns.params[static_cast<size_t>(cePoint(v.snap, nearest))] = 0;
    setPluginState(a, t, ns, "reset EQ point");
    a.doc.endGesture();
    // The double-click's first click drew a step of its own at the same place: one step for the gesture.
    const size_t n = a.doc.history().position() - std::min(v.pressPos, a.doc.history().position());
    if (n >= 2 && n <= 3) a.doc.squashSteps(n, "reset EQ point");
  }
  if (hov && !act && io.MouseWheel != 0) {
    PluginState ns = st;
    float& p = ns.params[static_cast<size_t>(cePoint(v.snap, nearest))];
    p = gl::clampSafe(p + io.MouseWheel * (io.KeyShift ? 0.1f : 0.5f), -static_cast<float>(range), static_cast<float>(range));
    setPluginState(a, t, ns, "nudge EQ point", 0x4345575700000000ull ^ (t.key() << 4) ^ static_cast<uint64_t>(nearest));
  }
  if (a11ygraph::on()) {  // K-475: the points from the keyboard
    a11ygraph::Graph g;
    g.name = i18n::tr("Equalizer curve");
    for (int b = 0; b < kCeBands; ++b) {
      a11y::GraphPoint p;
      p.x = static_cast<double>(b) / (kCeBands - 1), p.y = static_cast<double>(cur[b]) / (2 * range) + 0.5, p.moveX = false;
      g.pts.push_back(p);
    }
    g.shape.stepY = 0.5 / (2 * range);  // half a decibel
    g.shape.minPoints = g.shape.maxPoints = kCeBands;
    g.words = [&](int b, const a11y::GraphPoint&) {
      char s[64];
      std::snprintf(s, sizeof s, "%s, %+.1f dB", hzText(ceBandHz(b)).c_str(), static_cast<double>(cur[b]));
      return std::string(s);
    };
    g.at = [&](int b, const a11y::GraphPoint&) { return ImVec2(bandX(b), dbY(cur[b])); };
    a11ygraph::run(a, graphItem, w0, w1, g, [&](const a11ygraph::Edit& e) {
      PluginState ns = st;
      ns.params[static_cast<size_t>(cePoint(v.snap, e.sel))] = static_cast<float>((e.pts[static_cast<size_t>(e.sel)].y - 0.5) * 2 * range);
      setPluginState(a, t, ns, "draw EQ curve", 0x4345512000000000ull ^ (t.key() << 4));
    });
  }
  cv.dl->PopClipRect();
  axisLabels();
  if (hov || act) {
    const int b = hot >= 0 ? hot : nearest;
    char rd[96];
    std::snprintf(rd, sizeof rd, "%s %s  %+.1f dB", snapNames[v.snap], hzText(ceBandHz(b)).c_str(), cur[b]);
    dusk::graphReadout(rd, w0, w1);
    static const char* const toolHint[3] = {
        i18n::N_("%s   (drag: paint \xC2\xB7 right-drag: flatten \xC2\xB7 Shift+drag: fine \xC2\xB7 wheel: nudge \xC2\xB7 double-click: 0 dB)"),
        i18n::N_("%s   (drag: a ramp \xC2\xB7 Shift+drag: fine \xC2\xB7 wheel: nudge \xC2\xB7 double-click: 0 dB)"),
        i18n::N_("%s   (drag: the nearest point \xC2\xB7 Shift+drag: fine \xC2\xB7 wheel: nudge \xC2\xB7 double-click: 0 dB)")};
    a.setHint(keycaps::fill(toolHint[v.mode], {std::string(rd)}));
  }
  if (v.mode == DmFree) drawui::chip(a, "curveeq", w0, w1, 1);
  {  // snapshot row and phase
    const float by = cy + chh - P - C;
    lg::text(cv, app().fontBold, lg::kFCap, M + P, by + 7, cv.c.textDim, lg::upper(i18n::tr("Bank")).c_str());
    // K-544 (batch 4): the snapshots are one choice, so one track (they were loose boxes 4 px apart)
    const ImVec2 sa = cv.p(M + P + 44, by), sb = cv.p(M + P + 44 + 66.0f * kCeSnaps - 4, by + C);
    dusk::segTrack(cv, sa, sb);
    const float scw = (sb.x - sa.x) / static_cast<float>(kCeSnaps);
    for (int k = 0; k < kCeSnaps; ++k) {
      ImGui::PushID(k);
      ImGui::SetCursorScreenPos(ImVec2(sa.x + scw * static_cast<float>(k), sa.y));
      const bool snapHit = ImGui::InvisibleButton("##snap", ImVec2(scw, sb.y - sa.y));
      gsf::live::item(("snapshots/snapshot[#snapshot:" + std::to_string(k + 1) + "]").c_str());
      a11ytree::node(a11y::Role::Button, keycaps::fill(i18n::N_("Snapshot %s"), {snapNames[k]}));
      const bool shov = ImGui::IsItemHovered(), sheld = ImGui::IsItemActive();
      if (shov) a.setHint(i18n::tr("Snapshot to draw (Shift+click: move the morph here)"));
      dusk::segInTrack(cv, sa, sb, kCeSnaps, k, v.snap == k, shov, sheld, false, tint, snapNames[k], lg::kFBody, "curveeq::snapshot");
      if (snapHit) {
        v.snap = k;
        if (io.KeyShift) {
          PluginState ns = st;
          ns.params[CeMorphX] = (k & 1) ? 1.f : 0.f;
          ns.params[CeMorphY] = (k & 2) ? 1.f : 0.f;
          setPluginState(a, t, ns, "morph to snapshot");
        }
      }
      ImGui::PopID();
    }
    static const char* const ph[2] = {"Min phase", "Linear"};
    const float sx = M + P + 44 + 66.0f * kCeSnaps + 16;
    lg::seg(a, t, cv, CePhase, sx, by, M + cw - P - sx, C, ph, 2, false, morphTint, false, "phase");
  }

  // ================================================================ right column
  const float rx = M + cw + G, rw = kW - M - rx;
  constexpr float shH = 210;
  lg::card(cv, "shape", rx, cy, rw, shH, "Shape", tint);
  {
    const float cell = (rw - 2 * P) / 3, ky = cy + lg::kTitleH;
    lg::knob(a, t, cv, CeShift, rx + P + cell * 0.5f, ky, 40, "Shift", cell, tint, [](double x) {
      char b[16];
      std::snprintf(b, sizeof b, "%+.2f oct", x);
      return std::string(b);
    });
    lg::knob(a, t, cv, CeDepth, rx + P + cell * 1.5f, ky, 40, "Depth", cell, tint, [](double x) { return k401fx::pct(x); });
    lg::knob(a, t, cv, CeSmooth, rx + P + cell * 2.5f, ky, 40, "Glide", cell, tint, [](double x) { return k401fx::ms(x * 1000.0); });
    const float ky2 = ky + 84;
    lg::knob(a, t, cv, CeOutput, rx + P + cell * 0.5f, ky2, 40, "Output", cell, tint);
    char ob[24];
    std::snprintf(ob, sizeof ob, "%+.1f dB", val(st, CeOutput));
    lg::field(cv, "##ceout", rx + P + cell + 8, ky2 + 7, rw - 2 * P - cell - 8, C, ob, false, 0, "The output level after the curve", lg::kFValue);
  }
  const float my = cy + shH + G, mh = chh - shH - G;
  char mnote[32];
  std::snprintf(mnote, sizeof mnote, "X %.0f \xC2\xB7 Y %.0f", val(st, CeMorphX) * 100, val(st, CeMorphY) * 100);
  lg::card(cv, "morph", rx, my, rw, mh, "Morph", morphTint, mnote);
  {
    const float px = rx + P, py = my + lg::kTitleH, pwd = rw - 2 * P, phd = mh - lg::kTitleH - P;
    const auto p0p1w = dusk::well(cv, px, py, pwd, phd);
  const ImVec2 p0 = p0p1w.first, p1 = p0p1w.second;
    lg::geo("display", "morph", px, py, pwd, phd);
    // K-539: the point's travel stays clear of the corner letters (at a corner it covered its A / B / C / D):
    // the letters reach 4 + their size in, the point is 6 in radius
    ImGui::PushFont(app().fontBold, cv.font(lg::kFLabel));
    const float in = std::max(cv.d(14.0f), ImGui::GetFontSize() + cv.d(4.0f + 6.0f + 3.0f));
    ImGui::PopFont();
    const ImVec2 q0(p0.x + in, p0.y + in), q1(p1.x - in, p1.y - in);
    cv.dl->AddLine(ImVec2((q0.x + q1.x) * 0.5f, q0.y), ImVec2((q0.x + q1.x) * 0.5f, q1.y), cv.c.gridSub, 1.0f);
    cv.dl->AddLine(ImVec2(q0.x, (q0.y + q1.y) * 0.5f), ImVec2(q1.x, (q0.y + q1.y) * 0.5f), cv.c.gridSub, 1.0f);
    for (int k = 0; k < kCeSnaps; ++k) {  // each snapshot's curve in its quarter
      const float qx0 = (k & 1) ? (q0.x + q1.x) * 0.5f + cv.d(4.0f) : q0.x + cv.d(4.0f), qy0 = (k & 2) ? (q0.y + q1.y) * 0.5f + cv.d(4.0f) : q0.y + cv.d(4.0f);
      const float qw = (q1.x - q0.x) * 0.5f - cv.d(8.0f), qh = (q1.y - q0.y) * 0.5f - cv.d(8.0f);
      const float* pts = &st.params[static_cast<size_t>(cePoint(k, 0))];
      ImVec2 line[kCeBands];
      for (int b = 0; b < kCeBands; ++b) line[b] = ImVec2(qx0 + qw * b / (kCeBands - 1), qy0 + qh * 0.5f - static_cast<float>(pts[b] / range) * qh * 0.5f);
      cv.dl->AddPolyline(line, kCeBands, theme::withAlpha(cv.c.text, k == v.snap ? 0.55f : 0.22f), 0, 1.0f);
    }
    ImGui::PushFont(app().fontBold, cv.font(lg::kFLabel));
    const float fh = ImGui::GetFontSize();
    cv.dl->AddText(ImVec2(p0.x + cv.d(4.0f), p0.y + cv.d(2.0f)), cv.c.textDim, "A");
    cv.dl->AddText(ImVec2(p1.x - cv.d(4.0f) - ui::TextSizeExact("B").x, p0.y + cv.d(2.0f)), cv.c.textDim, "B");
    cv.dl->AddText(ImVec2(p0.x + cv.d(4.0f), p1.y - fh - cv.d(2.0f)), cv.c.textDim, "C");
    cv.dl->AddText(ImVec2(p1.x - cv.d(4.0f) - ui::TextSizeExact("D").x, p1.y - fh - cv.d(2.0f)), cv.c.textDim, "D");
    ImGui::PopFont();
    const float mx = val(st, CeMorphX), mY = val(st, CeMorphY);
    const ImVec2 dot(q0.x + mx * (q1.x - q0.x), q0.y + mY * (q1.y - q0.y));
    const std::string rd = "X " + std::to_string(static_cast<int>(std::lround(mx * 100))) + "%  Y " +
                           std::to_string(static_cast<int>(std::lround(mY * 100))) + "%";
    dusk::graphPad(a, t, "##cemorph", p0, p1, CeMorphX, CeMorphY, CeMorphX, false, [&] { return rd; }, "ce.morph", true, true);
    const bool padHot = ImGui::IsItemHovered() || ImGui::IsItemActive();
    cv.dl->AddLine(ImVec2(dot.x, q0.y), ImVec2(dot.x, q1.y), theme::withAlpha(morphTint, 0.45f), 1.0f);
    cv.dl->AddLine(ImVec2(q0.x, dot.y), ImVec2(q1.x, dot.y), theme::withAlpha(morphTint, 0.45f), 1.0f);
    if (padHot) cv.dl->AddCircleFilled(dot, cv.d(11.0f), theme::withAlpha(morphTint, 0.22f), 24);
    cv.dl->AddCircleFilled(dot, cv.d(6.0f), morphTint, 20);
    cv.dl->AddCircle(dot, cv.d(6.0f), cv.c.textHi, 20, cv.d(1.4f));
  }
  hb2::traceCanvas(a, t, cv);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::utility
