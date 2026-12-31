// Gridline — "spacefx" pack: Ensemble editor (gl.ensemble), 760 x 324 design.
//   title band (wordmark, tagline; the engine switch on the right);
//   three pad cards (Delay and feedback, Modulation amount and rate, Movement amount and rate): each pad drags its
//   two parameters, its two knobs sit under it;
//   the voice display: every delay line placed by its pan (across) and its delay (up), with the span the
//   modulation sweeps its delay through and the span movement swings its pan through, from the engine's own laws;
//   one row under them: lines, filters, phase, spread (legacy engine only) and mix.
// Grid: cards 12 px from the edges and 8 px apart; pads 12 px inside their cards; knob rows on one line.
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "hyperchorus_ref.h"
#include "hb2_row.h"
#include "k401fx_ui.h"
#include "spacefx.h"

namespace gl::packs::spacefx {

void editorEnsembleK401(App& a, const PluginTarget& t, float width);

namespace {

using namespace k401fx;

constexpr float kW = 760.0f, kH = 324.0f;
constexpr const char* kType = "gl.ensemble";

struct VoiceSpan {
  double pan, panLo, panHi;  // 0 = left, 1 = right
  double ms, msLo, msHi;     // delay and the span its modulation sweeps
};

// The engine's voices at the current settings (sfx_mod.h EnsembleFx and hyperchorus_ref.h).
int voices(const PluginState& st, bool ref, VoiceSpan* out) {
  if (ref) {
    const int nv = pv(st, EnK6) >= 0.5f ? 8 : 4;
    const double d = (20 + 60 * pv(st, EnK3, 0.5f)) * 0.01, depth = d * d * 0.5, mv = 0.499 * pv(st, EnK4, 0.5f);
    for (int v = 0; v < nv; ++v) {
      const hcref::Row& r = hcref::kRows[v];
      const double D = r.d0 + (r.d1 - r.d0) * pv(st, EnK0, 0.5f);
      out[v] = {0.5, 0.5 - mv, 0.5 + mv, D, D * (1 - depth), D * (1 + depth)};
    }
    return nv;
  }
  const int nv = iv(st, EnLines) == 1 ? 8 : 4;
  const double delay = pv(st, EnDelay, 14), amt = pv(st, EnModAmount, 0.4f), depth = amt * amt * 0.6, move = pv(st, EnMoveAmount, 0.3f);
  const double spread = pv(st, EnSpread, 1);
  for (int v = 0; v < nv; ++v) {
    const double u = static_cast<double>(v) / (nv - 1);
    const double base = delay * (0.55 + 0.9 * u), pan = 0.5 + (u - 0.5) * spread * 0.5, sw = move * 0.499;
    const double span = depth + 0.12 * move;
    out[v] = {pan, std::max(0.0, pan - sw), std::min(1.0, pan + sw), base, base * (1 - span), base * (1 + span)};
  }
  return nv;
}

std::string fmtMs(double v) {
  char b[24];
  std::snprintf(b, sizeof b, v < 10 ? "%.1f ms" : "%.0f ms", v);
  return b;
}
std::string fmtHz(double v) {
  char b[24];
  std::snprintf(b, sizeof b, v < 1 ? "%.2f Hz" : "%.1f Hz", v);
  return b;
}

void padCard(App& a, const PluginTarget& t, const Canvas& cv, float x, float y, float w, float h, const char* title, int px, int py,
             const KnobDef& kx, const KnobDef& ky, ImU32 col) {
  section(cv, x, y, w, h, title, col);
  const float pw = w - 24, ph = 94;
  auto [p0, p1] = dusk::well(cv, x + 12, y + 26, pw, ph);
  const Song& s = a.doc.song();
  auto norm = [&](int param) {
    const auto d = describeParam(s, t.pid(param));
    const auto v = getParam(s, t.pid(param));
    return d && v ? static_cast<float>(std::clamp(d->toNormalized(*v), 0.0, 1.0)) : 0.5f;
  };
  for (int i = 1; i < 4; ++i) {
    const float gx = p0.x + (p1.x - p0.x) * static_cast<float>(i) / 4.0f, gy = p0.y + (p1.y - p0.y) * static_cast<float>(i) / 4.0f;
    cv.dl->AddLine(ImVec2(gx, p0.y), ImVec2(gx, p1.y), cv.c.gridSub, 1.0f);
    cv.dl->AddLine(ImVec2(p0.x, gy), ImVec2(p1.x, gy), cv.c.gridSub, 1.0f);
  }
  const float nx = norm(px), ny = norm(py);
  const ImVec2 dot(p0.x + nx * (p1.x - p0.x), p1.y - ny * (p1.y - p0.y));
  cv.dl->AddLine(ImVec2(dot.x, p0.y), ImVec2(dot.x, p1.y), theme::withAlpha(col, 0.55f), 1.0f);
  cv.dl->AddLine(ImVec2(p0.x, dot.y), ImVec2(p1.x, dot.y), theme::withAlpha(col, 0.55f), 1.0f);
  ImGui::PushID(px);
  const std::string hint = std::string(i18n::tr("Drag")) + ": " + kx.label + " " + i18n::tr("across") + ", " + ky.label + " " + i18n::tr("up");
  dusk::graphDrag(a, t, "##pad", p0, p1, px, py, hint);
  gsf::live::item(("pads/pad[#pad:" + std::to_string(px) + "]").c_str());
  ImGui::PopID();
  dusk::glowDot(cv.dl, dot, cv.d(ImGui::IsItemActive() || ImGui::IsItemHovered() ? 6.0f : 5.0f), col, cv.c.dark);
  knobRow(a, t, cv, {kx, ky}, x + 8, y + 128, w - 16, col);
}

// B2: the engine on the plugin header row.
pui::HeaderParts ensembleHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  hb2::Row().choice(a, t, EnModel, i18n::N_("Engine"), i18n::N_("Engine: the legacy ensemble or the reference")).into(p);
  return p;
}
const pui::HeaderPartsReg kEnsembleHeader(kType, ensembleHeader);

}  // namespace

void editorEnsembleK401(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const bool ref = iv(st, EnModel, 1) == 1;
  ImGui::PushID(kType);
  // B2: under the plugin header the engine switch is on its row (ensembleHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, kType, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? kBand : 0.0f);
  const auto& C = cv.c;
  const ImU32 colD = theme::litRole(theme::role::kGraph), colM = theme::litRole(theme::role::kLfo[1]), colV = theme::litRole(theme::role::kLfo[3]);

  titleBand(a, cv, kType, kW, hdr ? 0 : 200);
  if (!hdr) {
    static const char* kEngines[2] = {"Legacy", "Reference"};
    dusk::segSwitch(a, t, cv, EnModel, kW - kPad - 184, 9, 184, kRowH, kEngines, 2);
  }

  // Readouts from the engine's laws (reference knobs are positions; the legacy engine's values are real units).
  const auto& r0 = hcref::kRows[0];
  auto refRange = [](double lo0, double lo1, double hi0, double hi1, double k, const char* unit) {
    char b[40];
    std::snprintf(b, sizeof b, "%.1f-%.1f%s", lo0 + (lo1 - lo0) * k, hi0 + (hi1 - hi0) * k, unit);
    return std::string(b);
  };
  const int nvRef = pv(st, EnK6) >= 0.5f ? 8 : 4;
  const auto& rN = hcref::kRows[nvRef - 1];
  KnobDef kDelay = ref ? KnobDef{EnK0, "Delay", [&](double k) { return refRange(r0.d0, r0.d1, rN.d0, rN.d1, k, " ms"); }} : KnobDef{EnDelay, "Delay", fmtMs};
  KnobDef kFb = ref ? KnobDef{EnK1, "Feedback", [](double k) { return pct(0.7 * k); }} : KnobDef{EnFeedback, "Feedback", [](double v) { return pct(0.8 * v); }};
  KnobDef kAmt = ref ? KnobDef{EnK3, "Amount", [](double k) { const double d = (20 + 60 * k) * 0.01; return pct(d * d * 0.5); }}
                     : KnobDef{EnModAmount, "Amount", [](double v) { return pct(v * v * 0.6); }};
  KnobDef kRate = ref ? KnobDef{EnK2, "Rate", [&](double k) { return refRange(r0.r0, r0.r1, rN.r0, rN.r1, k, " Hz"); }} : KnobDef{EnModRate, "Rate", fmtHz};
  KnobDef kMove = ref ? KnobDef{EnK4, "Amount", pct} : KnobDef{EnMoveAmount, "Amount", pct};
  KnobDef kMoveR = ref ? KnobDef{EnK5, "Rate", [&](double k) { return refRange(r0.m0, r0.m1, rN.m0, rN.m1, k, " Hz"); }} : KnobDef{EnMoveRate, "Rate", fmtHz};

  // ---- pads (y 44..234)
  constexpr float py = 44, ph = 190, pw = 148;
  padCard(a, t, cv, kPad, py, pw, ph, "DELAY \xC2\xB7 FEEDBACK", kDelay.param, kFb.param, kDelay, kFb, colD);
  padCard(a, t, cv, kPad + pw + kGap, py, pw, ph, "MODULATION", kAmt.param, kRate.param, kAmt, kRate, colM);
  padCard(a, t, cv, kPad + 2 * (pw + kGap), py, pw, ph, "MOVEMENT", kMove.param, kMoveR.param, kMove, kMoveR, colV);

  // ---- voice display
  {
    const float vx = kPad + 3 * (pw + kGap), vw = kW - kPad - vx;
    VoiceSpan vs[8];
    const int nv = voices(st, ref, vs);
    double top = 0;
    for (int v = 0; v < nv; ++v) top = std::max(top, vs[v].msHi);
    top = std::max(5.0, std::ceil(top / 5.0) * 5.0);
    auto [w0, w1] = dusk::well(cv, vx, py, vw, ph);
    char right[24];
    std::snprintf(right, sizeof right, "%d lines", nv);
    heading(cv, vx + 10, py + 8, vw - 20, "VOICES \xC2\xB7 PAN AGAINST DELAY", right, colD);
    const ImVec2 g0(w0.x + cv.d(34.0f), w0.y + cv.d(26.0f)), g1(w1.x - cv.d(12.0f), w1.y - cv.d(18.0f));
    for (int i = 0; i <= 4; ++i) {
      const float y = g1.y - (g1.y - g0.y) * static_cast<float>(i) / 4.0f;
      cv.dl->AddLine(ImVec2(g0.x, y), ImVec2(g1.x, y), i == 0 ? C.gridLine : C.gridSub, 1.0f);
    }
    cv.dl->AddLine(ImVec2((g0.x + g1.x) * 0.5f, g0.y), ImVec2((g0.x + g1.x) * 0.5f, g1.y), C.gridLine, 1.0f);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    char lab[16];
    std::snprintf(lab, sizeof lab, "%.0f", top);
    cv.dl->AddText(ImVec2(g0.x - cv.d(6.0f) - ui::TextSizeExact(lab).x, g0.y - cv.d(5.5f)), C.textDim, lab);
    cv.dl->AddText(ImVec2(g0.x - cv.d(6.0f) - ui::TextSizeExact("ms").x, g1.y - cv.d(5.5f)), C.textDim, "ms");
    cv.dl->AddText(ImVec2(g0.x, g1.y + cv.d(3.0f)), C.textDim, "L");
    cv.dl->AddText(ImVec2(g1.x - ui::TextSizeExact("R").x, g1.y + cv.d(3.0f)), C.textDim, "R");
    ImGui::PopFont();
    auto X = [&](double pan) { return g0.x + static_cast<float>(pan) * (g1.x - g0.x); };
    auto Y = [&](double ms) { return g1.y - static_cast<float>(std::clamp(ms / top, 0.0, 1.0)) * (g1.y - g0.y); };
    for (int v = 0; v < nv; ++v) {
      const VoiceSpan& s = vs[v];
      const ImU32 c = v < 4 ? colD : colM;
      cv.dl->AddLine(ImVec2(X(s.panLo), Y(s.ms)), ImVec2(X(s.panHi), Y(s.ms)), theme::withAlpha(colV, 0.75f), cv.d(2.0f));
      cv.dl->AddLine(ImVec2(X(s.pan), Y(s.msLo)), ImVec2(X(s.pan), Y(s.msHi)), theme::withAlpha(c, 0.55f), cv.d(4.0f));
      dusk::glowDot(cv.dl, ImVec2(X(s.pan), Y(s.ms)), cv.d(4.0f), c, C.dark);
    }
    ImGui::SetCursorScreenPos(g0);
    ImGui::InvisibleButton("##voices", ImVec2(g1.x - g0.x, g1.y - g0.y));
    if (ImGui::IsItemHovered()) {
      const ImVec2 m = ImGui::GetIO().MousePos;
      int best = -1;
      float bd = 1e9f;
      for (int v = 0; v < nv; ++v) {
        const float d = std::hypot(X(vs[v].pan) - m.x, Y(vs[v].ms) - m.y);
        if (d < bd) bd = d, best = v;
      }
      if (best >= 0) {
        char h[128];
        std::snprintf(h, sizeof h, "Line %d: %.1f ms (%.1f to %.1f ms as it is modulated), pan %.0f%% to %.0f%% as it moves", best + 1, vs[best].ms,
                      vs[best].msLo, vs[best].msHi, vs[best].panLo * 100, vs[best].panHi * 100);
        a.setHint(h);
      }
    }
  }

  // ---- bottom row (y 242..312)
  {
    constexpr float by = 242, bh = 70;
    dusk::card(cv, kPad, by, kW - 2 * kPad, bh);
    const float x0 = kPad + 8, w = kW - 2 * kPad - 16;
    std::vector<KnobDef> ks;
    if (ref) {
      ks = {{EnK8, "High pass", [](double k) { const double f = hcref::highPassHz(k); return f <= 0 ? std::string("off") : hz(f); }},
            {EnK7, "Low pass", [](double k) { return hz(hcref::lowPassHz(k)); }},
            {EnK10, "Phase", [](double k) { char b[16]; std::snprintf(b, sizeof b, "%.0f\xC2\xB0", 90.0 * k * k * k); return std::string(b); }},
            {EnK9, "Mix", [](double k) { return pct(hcref::wetShare(k)); }}};
    } else {
      ks = {{EnHighPass, "High pass", hz},
            {EnLowPass, "Low pass", hz},
            {EnPhase, "Phase", [](double p) { char b[16]; std::snprintf(b, sizeof b, "%.0f\xC2\xB0", 360.0 * p); return std::string(b); }},
            {EnSpread, "Spread", pct},
            {EnMix, "Mix", pct}};
    }
    const int n = static_cast<int>(ks.size()) + 1;
    static const char* kLines[2] = {"4", "8"};
    segCell(a, t, cv, ref ? EnK6 : EnLines, cellX(x0, w, 0, n), by + 8, 64, "Lines", kLines, 2);
    const float cw = w / static_cast<float>(n);
    for (int i = 1; i < n; ++i)
      knob(a, t, cv, ks[static_cast<size_t>(i - 1)].param, cellX(x0, w, i, n), by + 8, ks[static_cast<size_t>(i - 1)].label, colD, std::min(96.0f, cw),
           ks[static_cast<size_t>(i - 1)].fmt);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::spacefx
