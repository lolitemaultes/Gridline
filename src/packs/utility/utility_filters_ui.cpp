// Gridline — "utility" pack: the small filter editors on the Dusk Grid (round 21): Biquad Filter
// (gl.freefilter), Quick Lowpass (gl.fastlp) and Bass Boost (gl.bassboost). 580 px design width.
//   title band (wordmark);
//   Response card: the filter's real magnitude response from the engine's own design (the legacy
//   design or the reference one, by the Engine switch) over the live output spectrum; the graph sets
//   parameters (dusk::graphPad in app/DuskGridUi.h: drag across and up, wheel, Shift fine, double-click reset, readout);
//   control cards under it on one grid (14 px margins, 10 px gaps, 26 px controls).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include "../../app/DuskGridUi.h"
#include "../../core/I18n.h"
#include "../../engine/FlFilterRef.h"
#include "../spacefx/k401fx_ui.h"
#include "../synths/synths_dusk_ui.h"
#include "utility_widgets.h"
#include "../dynamics/hb2_parts.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::utility {

void editorFreeFilterB21(App& a, const PluginTarget& t, float width);
void editorQuickLpB21(App& a, const PluginTarget& t, float width);
void editorBassBoostB21(App& a, const PluginTarget& t, float width);

namespace {

using dusk::Canvas;
namespace lg = dusk::lg;

constexpr float kW = 580;
constexpr double kPi = 3.14159265358979323846;
constexpr double kRange = 24.0;  // dB, top and bottom of the response graphs

// |H(f)| of the reference resonant low-pass kernel (a, b per sample).
double quickKernelMag(double qa, double qb, double f, double sr) {
  const double w = 2 * kPi * f / sr;
  const double cr = std::cos(w), ci = -std::sin(w), c2r = std::cos(2 * w), c2i = -std::sin(2 * w);
  // (1 - z^-1)(1 - b z^-1) + a z^-1 = 1 - (1 + b - a) z^-1 + b z^-2
  const double re = 1 - (1 + qb - qa) * cr + qb * c2r, im = -(1 + qb - qa) * ci + qb * c2i;
  return qa / std::max(1e-12, std::sqrt(re * re + im * im));
}
// |H(f)| of a direct-form biquad.
double biquadMag(const flref::FixedBiquad& q, double f, double sr) {
  const double w = 2 * kPi * f / sr;
  const double cr = std::cos(w), ci = -std::sin(w), c2r = std::cos(2 * w), c2i = -std::sin(2 * w);
  const double nr = q.b0 + q.b1 * cr + q.b2 * c2r, ni = q.b1 * ci + q.b2 * c2i;
  const double dr = 1 + q.a1 * cr + q.a2 * c2r, di = q.a1 * ci + q.a2 * c2i;
  return std::sqrt((nr * nr + ni * ni) / std::max(1e-24, dr * dr + di * di));
}

std::string hzText(double hz) {
  char b[24];
  if (hz >= 10000) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000);
  else if (hz >= 1000) std::snprintf(b, sizeof b, "%.2f kHz", hz / 1000);
  else std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return b;
}
std::string dbText(double db) {
  char b[24];
  std::snprintf(b, sizeof b, "%+.1f dB", db);
  return b;
}

// Plot of a response graph inside its card: the well, the live output spectrum, the grid with its
// labels inside the plot (dB at the left, frequency along the bottom). Returns the plot rect.
struct Plot {
  ImVec2 p0, p1;
  float x(double hz) const { return k401fx::hzX(hz, p0.x, p1.x); }
  float y(double db) const { return p0.y + (p1.y - p0.y) * static_cast<float>((kRange - std::clamp(db, -kRange * 1.1, kRange * 1.1)) / (2 * kRange)); }
};
Plot plot(App& a, const PluginTarget& t, const Canvas& cv, float x, float y, float w, float h) {
  const auto w0w1w = dusk::well(cv, x, y, w, h);
  // K-539: the scale in gutters beside the curve (dB at the left, Hz along the bottom): inside the plot a
  // shelf or a cut ran through the labels
  ImGui::PushFont(app().fontMono, cv.font(lg::kFCap));
  const float fh = ImGui::GetFontSize(), gutL = ImGui::CalcTextSize("+12").x + cv.d(10.0f), gutB = fh + cv.d(6.0f);
  ImGui::PopFont();
  const ImVec2 w0 = ImVec2(w0w1w.first.x + gutL, w0w1w.first.y), w1 = ImVec2(w0w1w.second.x, w0w1w.second.y - gutB);
  lg::geo("display", "response", x, y, w, h);
  Plot p{w0, w1};
  // Live output spectrum (real audio), faint under the curve.
  {
    constexpr int N = 120;
    float db[N];
    pui::spectrum(t.tap(a), t.key(), N, db, a.engine.sampleRate());
    const float pw = w1.x - w0.x, ph = w1.y - w0.y;
    for (int k = 0; k < N; ++k) {
      const float hh = std::clamp((db[k] + 90.0f) / 90.0f, 0.0f, 1.0f) * ph;
      if (hh > 0.5f) cv.dl->AddRectFilled(ImVec2(w0.x + pw * k / N, w1.y - hh), ImVec2(w0.x + pw * (k + 1) / N, w1.y), theme::withAlpha(cv.c.text, 0.05f));
    }
  }
  for (int dec = 1; dec <= 4; ++dec)
    for (int m = 1; m <= 9; ++m) {
      const double hz = std::pow(10.0, dec) * m;
      if (hz <= 20.0 || hz >= 20000.0) continue;
      cv.dl->AddLine(ImVec2(p.x(hz), w0.y + 1), ImVec2(p.x(hz), w1.y - 1), m == 1 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
    }
  for (double db : {12.0, 0.0, -12.0}) cv.dl->AddLine(ImVec2(w0.x + 1, p.y(db)), ImVec2(w1.x - 1, p.y(db)), db == 0 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
  ImGui::PushFont(app().fontMono, cv.font(lg::kFCap));
  for (double db : {12.0, 0.0, -12.0}) {
    const char* s = db > 0 ? "+12" : db < 0 ? "-12" : "0";
    cv.dl->AddText(ImVec2(w0.x - cv.d(5.0f) - ImGui::CalcTextSize(s).x, std::round(p.y(db) - fh * 0.5f)), cv.c.textDim, s);
  }
  for (double hz : {100.0, 1000.0, 10000.0}) {
    const char* s = hz < 1000 ? "100" : hz < 10000 ? "1k" : "10k";
    cv.dl->AddText(ImVec2(std::round(p.x(hz) - ImGui::CalcTextSize(s).x * 0.5f), w1.y + cv.d(2.0f)), cv.c.textDim, s);
  }
  ImGui::PopFont();
  return p;
}

// The response curve (dB per pixel column) with its fill down to 0 dB.
void response(const Canvas& cv, const Plot& p, const std::function<double(double)>& dbAt, ImU32 col) {
  const int n = std::max(2, static_cast<int>(p.p1.x - p.p0.x));
  std::vector<ImVec2> pts(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) {
    const float x = p.p0.x + static_cast<float>(i) * (p.p1.x - p.p0.x) / static_cast<float>(n - 1);
    pts[static_cast<size_t>(i)] = ImVec2(x, p.y(dbAt(k401fx::xHz(x, p.p0.x, p.p1.x))));
  }
  cv.dl->PushClipRect(p.p0, p.p1, true);
  dusk::fillUnder(cv.dl, pts.data(), n, p.y(0.0), col, cv.c.dark ? 0.24f : 0.18f, 0.03f);
  dusk::glowPoly(cv.dl, pts.data(), n, col, cv.d(1.8f), cv.c.dark);
  cv.dl->PopClipRect();
}

// The handle drawn where the graph's drag point sits.
void handle(const Canvas& cv, const Plot& p, ImVec2 at, ImU32 col, bool hot) {
  at.x = gl::clampSafe(at.x, p.p0.x, p.p1.x), at.y = gl::clampSafe(at.y, p.p0.y, p.p1.y);
  if (hot) cv.dl->AddCircleFilled(at, cv.d(11.0f), theme::withAlpha(col, 0.22f), 24);
  cv.dl->AddCircleFilled(at, cv.d(6.0f), col, 20);
  cv.dl->AddCircle(at, cv.d(6.0f), cv.c.textHi, 20, cv.d(1.4f));
}

// Caption of a control in a cell (bold caps, dim).
void capText(const Canvas& cv, float x, float y, const char* s) {
  const std::string u = lg::upper(i18n::tr(s));
  lg::text(cv, app().fontBold, lg::kFCap, x, y, cv.c.textDim, u.c_str());
}
void capCentred(const Canvas& cv, float cx, float y, const char* s) {
  const std::string u = lg::upper(i18n::tr(s));
  lg::text(cv, app().fontBold, lg::kFCap, cx - lg::textW(cv, app().fontBold, lg::kFCap, u.c_str()) * 0.5f, y, cv.c.textDim, u.c_str());
}

const char* const kEngine[2] = {"Legacy", "Ref"};

// A cell card: the parameter's knob at the left (no label), its caption and a value bar (or a drop-down)
// at the right, on the card's centre line.
void knobCell(App& a, const PluginTarget& t, const Canvas& cv, const char* name, float x, float y, float w, float h, int param, const char* cap,
              ImU32 tint, bool asCombo, bool dead, const std::function<std::string(double)>& fmt = {}) {
  lg::card(cv, name, x, y, w, h);
  const float kd = 40.0f, ky = y + (h - kd) * 0.5f;
  lg::knob(a, t, cv, param, x + lg::kPad + kd * 0.5f, ky, kd, "", kd + 4.0f, tint, [](double) { return std::string(); }, dead, name);
  const float cx = x + lg::kPad + kd + 14.0f, cw = x + w - lg::kPad - cx;
  capText(cv, cx, y + h * 0.5f - lg::kCtl * 0.5f - 18.0f, cap);
  if (asCombo) {
    if (dead) ImGui::BeginDisabled();
    lg::combo(a, t, cv, param, cx, y + h * 0.5f - lg::kCtl * 0.5f + 6.0f, cw, lg::kCtl, nullptr);
    if (dead) ImGui::EndDisabled();
  } else {
    // K-518 (user approved 2026-12-11): the knob is the one control; beside it its value, read only (it was a second, draggable
    // control for the same parameter: a value bar)
    const Song& s = a.doc.song();
    const ParamId pid = t.pid(param);
    const auto desc = describeParam(s, pid);
    const auto cur = getParam(s, pid);
    if (desc && cur) {
      const double shown = pui::shownValue(a, pid, *cur);
      const std::string vs = fmt ? fmt(shown) : desc->format(shown);
      const float fy = y + h * 0.5f - lg::kCtl * 0.5f + 6.0f;
      ImGui::PushID(param + 51871);
      lg::field(cv, "##value", cx, fy, cw, lg::kCtl, vs.c_str(), false, dead ? cv.c.textFaint : cv.c.text, nullptr, lg::kFValue);
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Label, desc->name, vs);  // K-475 A8c: the knob's value, read only
      ImGui::PopID();
    }
  }
  pui::nameParamChild(t.pid(param), asCombo ? "list" : "valueBar");  // GSF: the bar (or list) beside the cell's knob: params/x/valueBar
  // The knob is the cell's main control: it stays the parameter's control for the scripted tests.
  pui::devItemHere(t.pid(param), cv.p(x + lg::kPad, ky), cv.p(x + lg::kPad + kd, ky + kd));
}

// A switch card: centred caption over a segmented switch.
void switchCell(App& a, const PluginTarget& t, const Canvas& cv, const char* name, float x, float y, float w, float h, int param, const char* cap,
                const char* const* labels, ImU32 tint) {
  lg::card(cv, name, x, y, w, h);
  capCentred(cv, x + w * 0.5f, y + h * 0.5f - lg::kCtl * 0.5f - 18.0f, cap);
  lg::seg(a, t, cv, param, x + lg::kPad, y + h * 0.5f - lg::kCtl * 0.5f + 6.0f, w - 2 * lg::kPad, lg::kCtl, labels, 2, false, tint, false, name);
}

std::string pctText(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
  return b;
}

}  // namespace

// ============================================================= Biquad Filter
// Response card (the filter drawn from its design, one drag point: frequency across, gain up for the
// shelf and peak types, else Q; wheel: Q), then Type | Frequency | Remove DC over Q | Gain | Engine.
void editorFreeFilterB21(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  constexpr float kH = 412;
  ImGui::PushID("gl.freefilter");
  const Canvas cv = dusk::begin(width, kW, kH, pui::headerDrawn(t) ? 40.0f : -1.0f);  // B2: the band carries only the name
  lg::traceCanvas(cv);
  const ImU32 tint = k401fx::familyColour("gl.freefilter");
  packs::synths::duskx::titleBand(a, cv, "gl.freefilter", 6, 0, kW - 12, 0);
  const double sr = a.engine.sampleRate();
  const int type = std::clamp(static_cast<int>(std::lround(val(st, FfType))), 0, FtCount - 1);
  const double hz = val(st, FfFreq, 1000), gain = val(st, FfGain);
  const bool ref = val(st, FfModel, 1) >= 0.5f;  // J-26 reference: fixed 44.1 kHz design
  const double qk = val(st, FfQK, 0.165f), qLegacy = val(st, FfQ, 0.707f);
  const bool hasGain = ffHasGain(type);
  const int qParam = ref ? FfQK : FfQ;
  // The Q the engine designs with (reference: by type, from the 0..1 knob), as shown.
  auto qText = [&](double v) {
    char b[24];
    if (!ref) std::snprintf(b, sizeof b, "%.2f", v);
    else if (type <= 3) std::snprintf(b, sizeof b, "%.2f", 0.1 + 18.9 * std::clamp(v, 0.0, 1.0));
    else if (type == 5) std::snprintf(b, sizeof b, "%.2f", 0.1 + 0.0999 * (std::pow(1001.0, std::clamp(v, 0.0, 1.0)) - 1));
    else std::snprintf(b, sizeof b, "S %.2f", 0.1 + 1.9 * std::clamp(v, 0.0, 1.0));
    return std::string(b);
  };
  const std::string note = hzText(hz) + " \xC2\xB7 " + (type >= 4 && type != 5 && ref ? "" : "Q ") + qText(ref ? qk : qLegacy);
  // Response card.
  constexpr float cy = 46, ch = 180;
  lg::card(cv, "response", lg::kM, cy, kW - 2 * lg::kM, ch, "Response", tint, note.c_str());
  const Plot p = plot(a, t, cv, lg::kM + lg::kPad, cy + lg::kTitleH, kW - 2 * lg::kM - 2 * lg::kPad, ch - lg::kTitleH - lg::kPad);
  const Coefs c = freeFilterCoefs(type, sr, hz, qLegacy, gain);
  flref::FixedBiquad fb;
  if (ref) fb.design(std::clamp(type, 0, 6), hz, qk, gain);
  response(cv, p, [&](double f) { return 20 * std::log10(std::max(1e-9, ref ? biquadMag(fb, f, sr) : c.magnitude(f, sr))); }, tint);
  {
    // The point: frequency across; gain up for the gain types, else the Q in its travel.
    const int qp = qParam;
    double qn = 0.5;
    if (auto d = describeParam(a.doc.song(), t.pid(qp))) qn = d->toNormalized(ref ? qk : qLegacy);
    const float ny = hasGain ? p.y(gain) : p.p1.y - static_cast<float>(qn) * (p.p1.y - p.p0.y);
    std::string rd = hzText(hz) + "  Q " + qText(ref ? qk : qLegacy);
    if (hasGain) rd += "  " + dbText(gain);
    dusk::graphPad(a, t, "##ffgraph", p.p0, p.p1, FfFreq, hasGain ? FfGain : qp, qp, false, [&] { return rd; }, "ff.graph", true);
    handle(cv, p, ImVec2(p.x(hz), ny), tint, ImGui::IsItemHovered() || ImGui::IsItemActive());
  }
  // Cards: two rows of three on one grid.
  constexpr float y1 = cy + ch + lg::kGap, rh = 76, y2 = y1 + rh + lg::kGap;
  constexpr float w3 = 132, w12 = (kW - 2 * lg::kM - 2 * lg::kGap - w3) / 2;
  const float x1 = lg::kM, x2 = x1 + w12 + lg::kGap, x3 = x2 + w12 + lg::kGap;
  knobCell(a, t, cv, "type", x1, y1, w12, rh, FfType, "Type", tint, true, false);
  knobCell(a, t, cv, "frequency", x2, y1, w12, rh, FfFreq, "Frequency", tint, false, false, [](double v) { return hzText(v); });
  {
    static const char* const dc[2] = {"Off", "On"};
    switchCell(a, t, cv, "dc", x3, y1, w3, rh, FfDc, "Remove DC", dc, tint);
  }
  knobCell(a, t, cv, "q", x1, y2, w12, rh, qParam, "Q", tint, false, false, qText);
  knobCell(a, t, cv, "gain", x2, y2, w12, rh, FfGain, hasGain ? "Gain" : "Gain (shelf, peak)", tint, false, !hasGain, [](double v) { return dbText(v); });
  switchCell(a, t, cv, "engine", x3, y2, w3, rh, FfModel, "Engine", kEngine, tint);
  hb2::traceCanvas(a, t, cv);
  dusk::end(cv);
  ImGui::PopID();
}

// ============================================================ Quick Lowpass
// Response card with the Engine switch in its corner (one drag point: cutoff across, resonance up),
// then Cutoff and Resonance cells (knob and value bar).
void editorQuickLpB21(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  constexpr float kH = 342;
  ImGui::PushID("gl.fastlp");
  const Canvas cv = dusk::begin(width, kW, kH, pui::headerDrawn(t) ? 40.0f : -1.0f);  // B2: the band carries only the name
  lg::traceCanvas(cv);
  const ImU32 tint = k401fx::familyColour("gl.fastlp");
  packs::synths::duskx::titleBand(a, cv, "gl.fastlp", 6, 0, kW - 12, 0);
  const double sr = a.engine.sampleRate();
  const bool ref = val(st, QlModel, 1) >= 0.5f;  // J-26 reference kernel
  double hz = val(st, QlCutoff, 20000), reso = val(st, QlReso);
  const double qa = flref::quickLpCoef(val(st, QlCutK, 1)), qb = flref::quickLpRes(val(st, QlResK));
  if (ref) {
    hz = qa >= 1 ? 20000.0 : std::clamp(-sr * std::log(1 - std::min(0.999, qa)) / (2 * kPi), 20.0, 20000.0);
    reso = val(st, QlResK);
  }
  const bool open = ref ? qa >= 1 && qb == 0 : hz >= 19900 && reso < 1e-3;
  const double k = 2.0 - 1.98 * std::clamp(reso * 0.97, 0.0, 1.0);
  const Coefs c = freeFilterCoefs(FtLowPass, sr, std::min(hz, sr * 0.49), 1.0 / k, 0);
  const int cutP = ref ? QlCutK : QlCutoff, resP = ref ? QlResK : QlReso;
  const std::string note = (open ? std::string(i18n::tr("open")) : hzText(hz)) + " \xC2\xB7 " + i18n::tr("resonance") + " " + pctText(reso);
  constexpr float cy = 46, ch = 196;
  lg::card(cv, "response", lg::kM, cy, kW - 2 * lg::kM, ch, "Response", tint, note.c_str());
  const Plot p = plot(a, t, cv, lg::kM + lg::kPad, cy + lg::kTitleH, kW - 2 * lg::kM - 2 * lg::kPad, ch - lg::kTitleH - lg::kPad);
  response(cv, p, [&](double f) {
    if (open) return 0.0;
    return 20 * std::log10(std::max(1e-9, ref ? quickKernelMag(qa, qb, f, sr) : c.magnitude(f, sr)));
  }, tint);
  // The Engine switch in the graph's top right corner (submitted before the graph pad, so it takes the clicks over it).
  {
    const float sw = 124, sx = kW - lg::kM - lg::kPad - 8 - sw, sy = cy + lg::kTitleH + 8;
    lg::seg(a, t, cv, QlModel, sx, sy, sw, lg::kCtl, kEngine, 2, false, tint, false, "engine");
  }
  {
    const std::string rd = (open ? std::string(i18n::tr("open")) : hzText(hz)) + "  " + i18n::tr("resonance") + " " + pctText(reso);
    dusk::graphPad(a, t, "##qlgraph", p.p0, p.p1, cutP, resP, resP, false, [&] { return rd; }, "ql.graph", true);
    const bool padHot = ImGui::IsItemHovered() || ImGui::IsItemActive();
    const float ny = p.p1.y - cv.d(12.0f) - static_cast<float>(std::clamp(reso, 0.0, 1.0)) * (p.p1.y - p.p0.y - cv.d(24.0f));
    handle(cv, p, ImVec2(p.x(hz), ny), tint, padHot);
  }
  constexpr float y1 = cy + ch + lg::kGap, rh = 76;
  const float cw = (kW - 2 * lg::kM - lg::kGap) / 2;
  knobCell(a, t, cv, "cutoff", lg::kM, y1, cw, rh, cutP, "Cutoff", tint, false, false);
  knobCell(a, t, cv, "resonance", lg::kM + cw + lg::kGap, y1, cw, rh, resP, "Resonance", tint, false, false);
  hb2::traceCanvas(a, t, cv);
  dusk::end(cv);
  ImGui::PopID();
}

// =============================================================== Bass Boost
// Response card (one drag point: frequency across, amount up), then the two large knobs and the
// Engine switch in one card.
void editorBassBoostB21(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  constexpr float kH = 376;
  ImGui::PushID("gl.bassboost");
  const Canvas cv = dusk::begin(width, kW, kH, pui::headerDrawn(t) ? 40.0f : -1.0f);  // B2: the band carries only the name
  lg::traceCanvas(cv);
  const ImU32 tint = k401fx::familyColour("gl.bassboost");
  packs::synths::duskx::titleBand(a, cv, "gl.bassboost", 6, 0, kW - 12, 0);
  const double sr = a.engine.sampleRate();
  const double hz = val(st, BbFreq, 80), amt = val(st, BbAmount, 0.4f);
  const bool ref = val(st, BbModel, 1) >= 0.5f;  // J-26 reference: dry + G x two-pole low-pass
  const Coefs c = bassBoostCoefs(sr, hz, amt);
  const double g = flref::bassBoostGain(amt), cs = std::cos(2 * kPi * std::nearbyint(hz) / sr), m1 = cs - 1;
  const double k1 = 2 - 2 * cs, k2 = (m1 / 2 + std::sqrt(2.0) * std::sqrt(std::max(0.0, -m1 * m1 * m1))) / (m1 / 2);
  auto mag = [&](double f) -> double {
    if (!ref) return c.magnitude(f, sr);
    const double w = 2 * kPi * f / sr, cr = std::cos(w), ci = -std::sin(w), c2r = std::cos(2 * w), c2i = -std::sin(2 * w);
    const double dr = 1 - (1 + k2 - k1) * cr + k2 * c2r, di = -(1 + k2 - k1) * ci + k2 * c2i, d2 = std::max(1e-24, dr * dr + di * di);
    const double lr = k1 * dr / d2, li = -k1 * di / d2;
    return std::sqrt((1 + g * lr) * (1 + g * lr) + (g * li) * (g * li));
  };
  const double peakDb = ref ? 20 * std::log10(1 + g) : bassBoostDb(amt);
  char note[64];
  std::snprintf(note, sizeof note, "%+.1f dB %s, %s", peakDb, i18n::tr("boost"), hzText(hz).c_str());
  constexpr float cy = 46, ch = 196;
  lg::card(cv, "response", lg::kM, cy, kW - 2 * lg::kM, ch, "Response", tint, note);
  const Plot p = plot(a, t, cv, lg::kM + lg::kPad, cy + lg::kTitleH, kW - 2 * lg::kM - 2 * lg::kPad, ch - lg::kTitleH - lg::kPad);
  response(cv, p, [&](double f) { return 20 * std::log10(std::max(1e-9, mag(f))); }, tint);
  {
    dusk::graphPad(a, t, "##bbgraph", p.p0, p.p1, BbFreq, BbAmount, BbAmount, false, [&] { return std::string(note); }, "bb.graph", true);
    handle(cv, p, ImVec2(p.x(hz), p.y(20 * std::log10(std::max(1e-9, mag(hz))))), tint, ImGui::IsItemHovered() || ImGui::IsItemActive());
  }
  constexpr float y1 = cy + ch + lg::kGap, rh = 110;
  lg::card(cv, "controls", lg::kM, y1, kW - 2 * lg::kM, rh);
  // Three columns: Frequency, Amount (large knobs), Engine (caption over the switch).
  const float colW = (kW - 2 * lg::kM - 2 * lg::kPad) / 3, x0 = lg::kM + lg::kPad, kd = 56;
  const float ky = y1 + (rh - (kd + 34)) * 0.5f;
  lg::knob(a, t, cv, BbFreq, x0 + colW * 0.5f, ky, kd, "Frequency", colW, tint, [](double v) { return hzText(v); }, false, "frequency");
  lg::knob(a, t, cv, BbAmount, x0 + colW * 1.5f, ky, kd, "Amount", colW, tint, {}, false, "amount");
  {
    const float sx = x0 + colW * 2 + 8, sw = colW - 16, sy = ky + kd * 0.5f - lg::kCtl * 0.5f;
    capCentred(cv, sx + sw * 0.5f, sy - 18.0f, "Engine");
    lg::seg(a, t, cv, BbModel, sx, sy, sw, lg::kCtl, kEngine, 2, false, tint, false, "engine");
  }
  hb2::traceCanvas(a, t, cv);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::utility
