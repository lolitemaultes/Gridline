// Gridline — "plasma" pack: Stage, on the Dusk grid (mockup 11).
// Full 1280 x 800 Synth tab layout in Gridline's own theme roles:
//   Main view:
//     Band A (y 60..452)   Focused layer on the big stage (x 24..640), two compact sibling layer
//                          columns (x 652..852, 864..1064), Root (y 60..250) and Texture (y 262..452)
//     Bus    (y 464..500)  Slim routing summary + live Main FX chain chips
//   One layer opened ("All settings"):
//     Expanded stage (x 24..1064, y 60..500): 5 aligned columns exposing every parameter of all 5
//                          engines (Wavetable, Multisample, Sample, Grains, Spectral) + Root/Texture
//     Switcher rail  (x 1076..1256, y 60..500): 5 source tiles + Main chain summary card
//   Shared below both views:
//     Band B (y 512..640)  Filter 1, Filter 2, Amp (Envelope 1)
//     Band C (y 652..740)  LFO 1, LFO 2, Envelope 2, Macros 1-8, Velocity/Mod/Pressure, More popup
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include "../../app/GsfLive.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "plasma_dsp.h"
#include "plasma_filter_node.h"
#include "plasma_graph.h"
#include "plasma_ui.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::plasma::ui {

namespace {

bool playing(const Ctx& c) { return c.hasLive && c.live.voices > 0; }

// Fit a string into maxW form units using dots before drawing (prevents clipping at 60% zoom).
std::string fitStr(const Ctx& c, const std::string& s, float maxW, float px, bool bold = false, bool mono = false) {
  if (maxW <= 4.f) return "";
  auto wOf = [&](const std::string& t) {
    if (mono) {
      MonoText m;
      return textW(c, t.c_str(), px, bold);
    }
    return textW(c, t.c_str(), px, bold);
  };
  if (wOf(s) <= maxW) return s;
  std::string t = s;
  while (t.size() > 1) {
    i18n::dropLastChar(t);  // a whole UTF-8 character
    while (!t.empty() && t.back() == ' ') t.pop_back();
    const std::string sh = t + ".";
    if (!t.empty() && wOf(sh) <= maxW) return sh;
  }
  return "";
}

void dotsH(const Ctx& c, float x0, float x1, float y) {
  const ImU32 col = theme::withAlpha(c.P.text, c.P.dark ? 0.11f : 0.14f);
  const ImVec2 a = c.p(x0, y), b = c.p(x1, y);
  const float st = std::max(3.f, c.s(6.f)), dl = std::max(1.f, c.s(2.f));
  for (float x = a.x; x < b.x; x += st) c.dl->AddLine(ImVec2(x, a.y), ImVec2(std::min(b.x, x + dl), a.y), col, 1.0f);
}

void dotsV(const Ctx& c, float x, float y0, float y1) {
  const ImU32 col = theme::withAlpha(c.P.text, c.P.dark ? 0.11f : 0.14f);
  const ImVec2 a = c.p(x, y0), b = c.p(x, y1);
  const float st = std::max(3.f, c.s(6.f)), dl = std::max(1.f, c.s(2.f));
  for (float y = a.y; y < b.y; y += st) c.dl->AddLine(ImVec2(a.x, y), ImVec2(a.x, std::min(b.y, y + dl)), col, 1.0f);
}

void sgCaption(const Ctx& c, float x, float y, float w, const char* cap, const char* rightNote = nullptr) {
  const float px = sgPx(10.5f);
  float rw = 0;
  if (rightNote && *rightNote) {
    rw = textW(c, rightNote, sgPx(10.5f), false);
    if (rw < w * 0.6f) textR(c, x + w, y, rightNote, c.P.textDim, sgPx(10.5f), false);
    else rw = 0;
  }
  const float capAvail = w - (rw > 0 ? rw + 8.f : 0.f);
  std::string up = cap;
  for (char& ch : up) ch = static_cast<char>(ch >= 'a' && ch <= 'z' ? ch - 32 : ch);
  if (capsW(c, up.c_str(), px, 0.9f) <= capAvail) capsText(c, x, y, up.c_str(), c.P.textFaint, px, 0.9f);
  else {
    MonoText mono;
    const std::string sh = fitStr(c, up, capAvail, px, true, true);
    if (!sh.empty()) text(c, x, y, sh.c_str(), c.P.textFaint, px, true);
  }
}

void drawRootWave(const Ctx& c, int shape, float x, float y, float w, float h, ImU32 col, bool withFill, bool withMid) {
  if (withMid) dotsH(c, x, x + w, y + h * 0.5f);
  constexpr int N = 64;
  std::vector<ImVec2> pts(N + 1);
  for (int i = 0; i <= N; ++i) {
    const float t = i / static_cast<float>(N);
    pts[static_cast<size_t>(i)] = c.p(x + t * w, y + h * 0.5f - rootWaveAt(shape, t) * h * 0.42f);
  }
  if (withFill) fillUnder(c, pts, c.p(0, y + h * 0.5f).y, col, 0.18f, 0.0f, c.p(0, y).y);
  c.dl->AddPolyline(pts.data(), N + 1, col, 0, std::max(1.2f, c.s(1.45f)));
}

void drawNoiseBars(const Ctx& c, float x, float y, float w, float h, ImU32 col, float colourParam) {
  uint32_t sd = 7u + static_cast<uint32_t>(std::lround(colourParam * 100.f));
  auto rn = [&] {
    sd = (sd * 16807u + 13u) % 2147483647u;
    return static_cast<float>(sd) / 2147483647.f;
  };
  const float step = std::max(2.4f, w / 54.f);
  for (float dx = 2.f; dx <= w - 2.f; dx += step) {
    const float env = 0.35f + 0.65f * std::sin(3.1415926f * dx / std::max(1.f, w));
    const float a = (1.5f + rn() * (h * 0.5f - 2.5f)) * env;
    const float op = std::clamp(0.32f + a / std::max(1.f, h), 0.25f, 0.92f);
    c.dl->AddLine(c.p(x + dx, y + h * 0.5f - a), c.p(x + dx, y + h * 0.5f + a), theme::withAlpha(col, op), std::max(1.0f, c.s(1.2f)));
  }
}

void drawStackFan(const Ctx& c, int o, float x, float y, float w, float h) {
  sgWell(c, x, y, w, h, 3.0f);
  const float padX = 10.f, padY = 8.f, iw = w - padX * 2.f, ih = h - padY * 2.f;
  dotsH(c, x + padX, x + w - padX, y + padY + ih);
  dotsV(c, x + w * 0.5f, y + padY, y + padY + ih);
  const int n = std::max(1, vali(c, oscP(o, O_Unison)));
  const float det = std::clamp(0.18f + 0.82f * std::sqrt(std::clamp(valf(c, oscP(o, O_UniDetune)), 0.f, 1.f)), 0.f, 1.f);
  const float outer = std::clamp(valf(c, oscP(o, O_UniBlend)), 0.15f, 1.0f);
  const int mode = vali(c, oscP(o, O_DetuneMode));
  for (int i = 0; i < n; ++i) {
    float u = n == 1 ? 0.f : (static_cast<float>(i) / (n - 1)) * 2.f - 1.f;
    if (mode == 1) u = (u < 0 ? -1.f : 1.f) * std::pow(std::fabs(u), 1.6f);  // Super
    else if (mode == 2) u = (u < 0 ? -1.f : 1.f) * std::pow(std::fabs(u), 2.4f);  // Exp
    const float cx = x + w * 0.5f + u * iw * 0.48f * det;
    const bool center = std::fabs(u) < 0.02f;
    const float lv = center ? 1.0f : (0.3f + 0.7f * outer);
    c.dl->AddLine(c.p(cx, y + padY + ih), c.p(cx, y + padY + ih - (ih - 4.f) * lv), center ? c.P.hot : c.P.knob, std::max(1.5f, c.s(2.0f)));
  }
}

void drawKeyRangeBar(const Ctx& c, float x, float y, float w, int lo, int hi, ImU32 col) {
  sgFieldBox(c, x, y, w, 12.f, false, 3.0f);
  const ImU32 tk = theme::withAlpha(c.P.text, c.P.dark ? 0.12f : 0.15f);
  for (int oct = 0; oct <= 10; ++oct) {
    const float xx = x + 4.f + (w - 8.f) * (oct * 12.f) / 127.f;
    c.dl->AddLine(c.p(xx, y + 3.f), c.p(xx, y + 9.f), tk, 1.0f);
  }
  const float a = std::clamp(std::min(lo, hi) / 127.f, 0.f, 1.f);
  const float b = std::clamp(std::max(lo, hi) / 127.f, 0.f, 1.f);
  const float x0 = x + 4.f + (w - 8.f) * a, x1 = std::max(x0 + 3.f, x + 4.f + (w - 8.f) * b);
  c.dl->AddRectFilled(c.p(x0, y + 4.f), c.p(x1, y + 8.f), theme::withAlpha(col, 0.85f), c.s(2.0f));
}

// Compact routing display label ("Filter 1", "Filter 2", "Filters", "Out", "Direct", "Off").
std::string routeShortLabel(const Ctx& c, int r) {
  const int d = vali(c, routeP(r, R_Dest));
  if (d == RouteFilter) {
    const double bal = val(c, routeP(r, R_Balance));
    if (bal <= -0.95) return "Filter 1";
    if (bal >= 0.95) return "Filter 2";
    return "Filters";
  }
  if (d == RouteMain) return "Out";
  if (d == RouteDirect) return "Direct";
  return "Off";
}

// Quick routing popup (Filters / Filter 1 / Filter 2 / Out / Direct / Off).
void routeQuickMenu(Ctx& c, int r) {
  const int d = vali(c, routeP(r, R_Dest));
  const double bal = val(c, routeP(r, R_Balance));
  if (ImGui::MenuItem(i18n::tr("Filter 1"), nullptr, d == RouteFilter && bal <= -0.95))
    setv(c, routeP(r, R_Dest), RouteFilter), setv(c, routeP(r, R_Balance), -1.0);
  if (ImGui::MenuItem(i18n::tr("Filter 2"), nullptr, d == RouteFilter && bal >= 0.95))
    setv(c, routeP(r, R_Dest), RouteFilter), setv(c, routeP(r, R_Balance), 1.0);
  if (ImGui::MenuItem(i18n::tr("Filters (both)"), nullptr, d == RouteFilter && bal > -0.95 && bal < 0.95))
    setv(c, routeP(r, R_Dest), RouteFilter), setv(c, routeP(r, R_Balance), 0.0);
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Out (Main FX)"), nullptr, d == RouteMain)) setv(c, routeP(r, R_Dest), RouteMain);
  if (ImGui::MenuItem(i18n::tr("Direct (bypass FX)"), nullptr, d == RouteDirect)) setv(c, routeP(r, R_Dest), RouteDirect);
  if (ImGui::MenuItem(i18n::tr("Off"), nullptr, d == RouteNone)) setv(c, routeP(r, R_Dest), RouteNone);
}

std::string balanceLabel(const Ctx& c, int r) {
  const double b = val(c, routeP(r, R_Balance));
  if (b <= -0.98) return "All 1";
  if (b >= 0.98) return "All 2";
  if (std::fabs(b) < 0.03) return "50 / 50";
  char buf[24];
  const int p2 = static_cast<int>(std::lround((b + 1.0) * 50.0));
  std::snprintf(buf, sizeof buf, "%d / %d", 100 - p2, p2);
  return buf;
}

const char* filterCharName(int type) {
  static const char* const vl[][2] = {{"BODY", "Body"},     {"GAIN", "Gain"},     {"MORPH", "Blend"},   {"CUT", "Cut"},
                                      {"SPREAD", "Spread"}, {"SMOOTH", "Smooth"}, {"SIZE", "Size"},     {"TONE", "Tone"},
                                      {"BASS", "Bass"},     {"VOWEL", "Vowel"},   {"WIDTH", "Width"},   {"LOW/HIGH", "Lo/Hi"},
                                      {"SHAPE", "Shape"},   {"SLOPE", "Slope"}};
  const char* raw = filterVarLabel(type);
  for (const auto& p : vl)
    if (raw && std::strcmp(raw, p[0]) == 0) return p[1];
  return "Body";
}

int posParamOf(const Ctx& c, int o, const char*& labelOut) {
  const int type = vali(c, oscP(o, O_Type));
  if (type == OscGranular || type == OscSpectral) {
    labelOut = "Position";
    return oscP(o, O_Position);
  }
  if (type == OscMultisample) {
    labelOut = "Timbre";
    return oscP(o, O_MTimbre);
  }
  if (type == OscSample) {
    labelOut = "Speed";
    return oscP(o, O_ScanRate);
  }
  labelOut = "Position";
  return oscP(o, O_WtPos);
}

// Generic Stage Grid parameter field dispatcher (routes toggle/choice/continuous cleanly).
void sgParamRow(Ctx& c, int k, float x, float y, float w, float h, const char* label) {
  const ParamDesc* d = pdesc(k);
  if (!d) return;
  if (d->kind == ParamKind::Toggle) sgCField(c, k, x, y, w, h, label);
  else if (d->kind == ParamKind::Choice) sgChoiceField(c, k, x, y, w, h, label, false);
  else sgVField(c, k, x, y, w, h, label);
}

// Swap Morph 1 & Morph 2 slots on layer o as one undo step.
void swapMorphSlots(Ctx& c, int o) {
  editState(c.a, c.t, "Swap morph slots", [&](PluginState& st, Model&) {
    auto sw = [&](int a, int b) {
      if (a < static_cast<int>(st.params.size()) && b < static_cast<int>(st.params.size()))
        std::swap(st.params[static_cast<size_t>(a)], st.params[static_cast<size_t>(b)]);
    };
    sw(oscP(o, O_Warp1Mode), oscP(o, O_Warp2Mode));
    sw(oscP(o, O_Warp1), oscP(o, O_Warp2));
    sw(oscP(o, O_Warp1Var), oscP(o, O_Warp2Var));
    sw(oscP(o, O_UniWarp1), oscP(o, O_UniWarp2));
  });
}

// ================================================================== Band B: Filter 1, Filter 2, Amp
void drawFilterWell(Ctx& c, int f, float x, float y, float w, float h) {
  sgWell(c, x, y, w, h, 3.0f);
  const float pad = 6.f;
  auto lx = [&](double hz) {
    const double u = std::clamp((std::log10(std::max(20.0, hz)) - std::log10(20.0)) / 3.0, 0.0, 1.0);
    return x + pad + static_cast<float>(u) * (w - pad * 2.f);
  };
  const float top = y + 16.f;
  auto ly = [&](float db) { return gl::clampSafe(top - db * (h - 24.f) / 36.f, y + 3.f, y + h - 2.f); };
  dotsV(c, lx(100.0), y + 4.f, y + h - 4.f);
  dotsV(c, lx(1000.0), y + 4.f, y + h - 4.f);
  dotsV(c, lx(10000.0), y + 4.f, y + h - 4.f);
  dotsH(c, x + pad, x + w - pad, ly(0.f));

  const bool on = val(c, filtP(f, F_Enable)) >= 0.5;
  const double setCut = cutoffHz(val(c, filtP(f, F_Freq)));
  const double res = val(c, filtP(f, F_Res)), var = val(c, filtP(f, F_Var));
  const int ftype = vali(c, filtP(f, F_Type));

  constexpr int N = 96;
  float hz[N], mag[N];
  for (int i = 0; i < N; ++i) hz[i] = 20.f * std::pow(1000.f, static_cast<float>(i) / (N - 1));
  Filter::responseCurve(ftype, 48000, setCut, res, var, hz, mag, N);
  std::vector<ImVec2> pts(N);
  for (int i = 0; i < N; ++i) {
    const float db = mag[i] > 1e-6f ? 20.f * std::log10(mag[i]) : -60.f;
    pts[static_cast<size_t>(i)] = c.p(lx(hz[i]), ly(db));
  }
  c.dl->PushClipRect(c.p(x + 1, y + 1), c.p(x + w - 1, y + h - 1), true);
  const ImU32 curveCol = on ? c.P.knob : c.P.textFaint;
  fillUnder(c, pts, c.p(0, y + h - 1).y, curveCol, 0.16f, 0.0f, c.p(0, y + 4).y);

  // If cutoff is modulated or live cutoff differs, draw dashed blue modulated curve
  double modCut = -1.0;
  if (playing(c) && c.live.filterCut[f] > 0 && std::fabs(c.live.filterCut[f] - setCut) > 5.0) {
    modCut = c.live.filterCut[f];
  } else {
    auto slots = modSlotsFor(c, filtP(f, F_Freq));
    if (!slots.empty()) {
      const float amt = valf(c, modP(slots.front(), M_Amount));
      if (std::fabs(amt) > 0.01f) modCut = cutoffHz(std::clamp(val(c, filtP(f, F_Freq)) + amt, 0.0, 1.0));
    }
  }
  if (modCut > 0.0 && on) {
    float magM[N];
    Filter::responseCurve(ftype, 48000, modCut, res, var, hz, magM, N);
    std::vector<ImVec2> mpts(N);
    for (int i = 0; i < N; ++i) {
      const float db = magM[i] > 1e-6f ? 20.f * std::log10(magM[i]) : -60.f;
      mpts[static_cast<size_t>(i)] = c.p(lx(hz[i]), ly(db));
    }
    for (int i = 0; i + 1 < N; i += 2) c.dl->AddLine(mpts[static_cast<size_t>(i)], mpts[static_cast<size_t>(i + 1)], c.P.mod, std::max(1.2f, c.s(1.4f)));
    const graph::FilterNode mn = graph::filterNode(ftype, 48000, modCut, res, var);
    c.dl->AddCircleFilled(c.p(lx(mn.hz), ly(static_cast<float>(mn.db))), c.s(2.6f), c.P.mod, 12);
  }
  // the cutoff / resonance point: on the line at the cutoff (a vertex of it, so the line passes through it)
  const graph::FilterNode node = graph::filterNode(ftype, 48000, setCut, res, var);
  const ImVec2 np = c.p(lx(node.hz), ly(static_cast<float>(node.db)));
  if (np.x > pts.front().x && np.x < pts.back().x) {
    auto at = std::lower_bound(pts.begin(), pts.end(), np.x, [](const ImVec2& q, float vx) { return q.x < vx; });
    if (at->x == np.x) *at = np;
    else pts.insert(at, np);
  }
  c.dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), curveCol, 0, std::max(1.3f, c.s(1.6f)));
  c.dl->AddCircleFilled(np, c.s(3.4f), c.P.well, 12);
  c.dl->AddCircle(np, c.s(3.4f), on ? c.P.hot : c.P.textFaint, 12, std::max(1.3f, c.s(1.6f)));
  c.dl->PopClipRect();

  // Direct drag: cutoff (X) & resonance (Y); double-click opens Filters view
  ImGui::SetCursorScreenPos(c.p(x, y));
  ImGui::InvisibleButton("##fg", c.F.sz(w, h));
  gsf::live::item(("filters/filter[#filter:" + std::to_string(f + 1) + "]/graph").c_str());
  {
    // Left / right: the cutoff, the press keeping its offset from the point (the plot's log scale). Up / down:
    // the resonance whose point is at the pointer's height, so the point stays on the line under the pointer
    // (graph::filterResFor); a shape the resonance barely moves: relative.
    static float grabDx = 0, grabDy = 0, relY = 0;
    static double relRes = 0;
    static bool rel = false;
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemActivated()) {
      grabDx = np.x - io.MouseClickedPos[ImGuiMouseButton_Left].x;
      grabDy = np.y - io.MouseClickedPos[ImGuiMouseButton_Left].y;
      rel = false;
    }
    if (ImGui::IsItemActive() && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
      const ImVec2 m = io.MousePos, a = c.p(x + pad, y), b = c.p(x + w - pad, y + h);
      const double u = std::clamp((m.x + grabDx - a.x) / std::max(1.f, b.x - a.x), 0.f, 1.f);
      const double newV = std::clamp(cutoffNorm(20.0 * std::pow(1000.0, u)), 0.0, 1.0);
      setv(c, filtP(f, F_Freq), newV, true);
      const float yTop = c.p(0, y + 3.f).y, yBot = c.p(0, y + h - 2.f).y;
      const float sy = gl::clampSafe(m.y + grabDy, yTop, yBot);
      const float ty = y + (sy - a.y) / std::max(1.f, b.y - a.y) * h;  // design y
      const double want = static_cast<double>(top - ty) * 36.0 / static_cast<double>(h - 24.f);
      bool flat = false;
      const double r = graph::filterResFor(ftype, 48000, cutoffHz(newV), var, want, flat);
      if (flat) {
        if (!rel) rel = true, relRes = res, relY = m.y;
        setv(c, filtP(f, F_Res), std::clamp(relRes + (relY - m.y) / std::max(1.f, b.y - a.y), 0.0, 1.0), true);
      } else {
        rel = false;
        setv(c, filtP(f, F_Res), r, true);
      }
    }
    pui::DevPoints dp;  // dev / tests: "ptat plasma.ftile<f> 0", "dot plasma.ftileline<f>"
    const ImVec2 a = c.p(x, y), b = c.p(x + w, y + h);
    dp.x0 = a.x, dp.y0 = a.y, dp.x1 = b.x, dp.y1 = b.y;
    dp.pts.assign(1, {static_cast<double>((np.x - a.x) / std::max(1.f, b.x - a.x)), static_cast<double>((b.y - np.y) / std::max(1.f, b.y - a.y)), 0.0});
    dp.at.assign(1, np);
    dp.drag = ImGui::IsItemActive() ? 0 : -1;
    pui::devPointsSet("plasma.ftile" + std::to_string(f), dp);
    pui::devDotSet("plasma.ftileline" + std::to_string(f), np, pts.data(), static_cast<int>(pts.size()), true);
  }
  if (ImGui::IsItemDeactivated()) c.a.doc.endGesture();
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) c.u.large = true, openView(c.u, VFilters);
  if (ImGui::IsItemHovered()) c.a.setHint("Drag: cutoff & resonance \xC2\xB7 double-click: Filters page");
}

void drawFilterCard(Ctx& c, int f, float x) {
  const float y = 512.f, w = 422.f, h = 128.f;
  ImGui::PushID(f + 8600);
  sgCard(c, x, y, w, h, false);
  const bool on = val(c, filtP(f, F_Enable)) >= 0.5;
  sgPower(c, filtP(f, F_Enable), x + 12.f, y + 14.f, 16.f);
  text(c, x + 34.f, y + 15.f, f == 0 ? "Filter 1" : "Filter 2", on ? c.P.title : c.P.textDim, sgPx(12.f), true);
  const std::string fName = filterDisplayName(vali(c, filtP(f, F_Type)));
  sgChoiceField(c, filtP(f, F_Type), x + 100.f, y + 10.f, 150.f, 24.f, nullptr, false, fName.c_str(), [&] { filterPicker(c, filtP(f, F_Type)); });
  sgCField(c, filtP(f, F_KeyTrack), x + 258.f, y + 10.f, 120.f, 24.f, "Follows keys");
  // More ("...") button: reaches all secondary filter params & inputs/routing
  {
    const std::vector<int> fMore = {filtP(f, F_Stereo), filtP(f, F_Wet), filtP(f, F_Level), filtP(f, F_X), filtP(f, F_Y),
                                    tailP(f == 0 ? T_Pad1 : T_Pad2), tailP(T_KeyCentre), tailP(T_DriveMode),
                                    routeP(f == 0 ? RtF1 : RtF2, R_Dest),
                                    routeP(f == 0 ? RtF1 : RtF2, R_Bus1), routeP(f == 0 ? RtF1 : RtF2, R_Bus2),
                                    tailP(f == 0 ? T_RawF1 : T_RawF2)};
    for (int k : fMore) reach(k);
    const float bx = x + 386.f, by = y + 10.f;
    layoutBox(c, bx, by, 24.f, 24.f, "fmore");
    ImGui::SetCursorScreenPos(c.p(bx, by));
    bool openPop = ImGui::InvisibleButton("##fm", c.F.sz(24.f, 24.f));
    gsf::live::item(("filters/filter[#filter:" + std::to_string(f + 1) + "]/more").c_str());
    sgA11y(i18n::N_("More settings, filter"), std::to_string(f + 1));
    const bool hv = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    if (f == 0 && c.u.devMenu) {
      static int first = -1;
      if (first < 0) first = ImGui::GetFrameCount();
      if (ImGui::GetFrameCount() - first > 4) openPop = true, c.u.devMenu = false;
    }
    if (openPop) ImGui::OpenPopup("##fmorepop");
    sgRaised(c, bx, by, 24.f, 24.f, hv, act, 3.0f);
    for (int i = 0; i < 3; ++i) c.dl->AddCircleFilled(c.p(bx + 7.f + i * 5.f, by + 12.f), c.s(1.3f), hv ? c.P.title : c.P.text, 8);
    if (hv) c.a.setHint("Filter settings, inputs, routing & Filters page");
    if (ImGui::BeginPopup("##fmorepop")) {
      ImGui::TextDisabled("%s", f == 0 ? i18n::tr("Filter 1 settings") : i18n::tr("Filter 2 settings"));
      ImGui::Separator();
      paramRows(c, fMore);
      ImGui::Separator();
      const char* srcs[5] = {"Layer 1", "Layer 2", "Layer 3", C_("plasma part", "Root"), "Texture"};
      const int rs[5] = {RtA, RtB, RtC, RtSub, RtNoise};
      if (ImGui::BeginMenu(i18n::tr("Inputs"))) {
        for (int i = 0; i < 5; ++i)
          if (ImGui::MenuItem(i18n::tr(srcs[i]), nullptr, routeFeeds(c, rs[i], f))) routeToggleFeed(c, rs[i], f);
        ImGui::EndMenu();
      }
      if (f == 1) {
        const bool ser = routeFeeds(c, RtF1, 1);
        if (ImGui::MenuItem(i18n::tr("Serial: Filter 1 -> Filter 2"), nullptr, ser)) routeToggleFeed(c, RtF1, 1);
      }
      if (ImGui::MenuItem(i18n::tr("Open Filters page..."))) c.u.large = true, openView(c.u, VFilters);
      ImGui::EndPopup();
    }
  }
  drawFilterWell(c, f, x + 12.f, y + 42.f, 150.f, 74.f);
  const int ks[4] = {filtP(f, F_Freq), filtP(f, F_Res), filtP(f, F_Drive), filtP(f, F_Var)};
  const char* ls[4] = {"Cutoff", "Resonance", "Drive", filterCharName(vali(c, filtP(f, F_Type)))};
  for (int j = 0; j < 4; ++j) {
    const bool isDim = !on || (j == 2 && val(c, ks[j]) <= 0.001);
    sgKnob(c, ks[j], x + 174.f + 29.5f + 59.f * j, y + 46.f, 28.f, 59.f, ls[j], false, isDim, false, true);
  }
  ImGui::PopID();
}

void drawMiniEnv(const Ctx& c, int e, float x, float y, float w, float h, bool nodes, ImU32 col) {
  const float a = 0.04f + 0.85f * valf(c, envP(e, E_Attack));
  const float d = 0.06f + 1.15f * valf(c, envP(e, E_Decay));
  const float s = std::clamp(valf(c, envP(e, E_Sustain)), 0.f, 1.f);
  const float r = 0.06f + 1.15f * valf(c, envP(e, E_Release));
  const float hold = 0.45f, tot = a + d + hold + r;
  auto X = [&](float t) { return x + (t / tot) * w; };
  const float top = y, bot = y + h, sy = bot - (bot - top) * s;
  dotsH(c, x, x + w, bot);
  std::vector<ImVec2> pts;
  pts.push_back(c.p(X(0), bot));
  pts.push_back(c.p(X(a), top));
  for (int j = 1; j <= 16; ++j) {
    const float u = j / 16.f;
    pts.push_back(c.p(X(a + d * u), top + (sy - top) * (1.f - std::exp(-u * 4.f)) / (1.f - std::exp(-4.f))));
  }
  pts.push_back(c.p(X(a + d + hold), sy));
  for (int j = 1; j <= 16; ++j) {
    const float u = j / 16.f;
    pts.push_back(c.p(X(a + d + hold + r * u), sy + (bot - sy) * (1.f - std::exp(-u * 4.f)) / (1.f - std::exp(-4.f))));
  }
  fillUnder(c, pts, c.p(0, bot).y, col, 0.16f, 0.0f, c.p(0, top).y);
  c.dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), col, 0, std::max(1.3f, c.s(1.5f)));
  if (nodes) {
    const ImVec2 ns[3] = {c.p(X(a), top), c.p(X(a + d), sy), c.p(X(a + d + hold), sy)};
    for (const ImVec2& np : ns) {
      c.dl->AddCircleFilled(np, c.s(2.8f), c.P.well, 10);
      c.dl->AddCircle(np, c.s(2.8f), col, 10, std::max(1.2f, c.s(1.4f)));
    }
  }
  if (playing(c) && c.live.envStage[e] > 0) {  // K-538: on the drawn picture, at the engine's progress through the stage
    graph::MiniEnv m;
    m.a = a, m.d = d, m.hold = hold, m.r = r, m.s = s;
    const double scale = val(c, G_EnvScale);
    auto secs = [&](int k) { return envTime(val(c, envP(e, k))) * scale; };
    const graph::Dot dot = graph::miniEnvDot(m, c.live.envStage[e], c.live.envTime[e], c.live.env[e], secs(E_Attack), secs(E_Hold), secs(E_Decay), secs(E_Release));
    glowDot(c, c.p(X(dot.t), bot - (bot - top) * dot.level), 2.8f, c.P.hot);
  }
}

void drawAmpCard(Ctx& c) {
  const float x = 892.f, y = 512.f, w = 364.f, h = 128.f;
  ImGui::PushID("sgamp");
  sgCard(c, x, y, w, h, false);
  iconPower(c.dl, c.p(x + 20.f, y + 22.f), c.s(6.2f), c.P.good);
  text(c, x + 34.f, y + 15.f, "Amp", c.P.title, sgPx(12.f), true);
  text(c, x + 70.f, y + 16.f, "Envelope 1", c.P.textDim, sgPx(11.f), false);
  // Right header: draggable Depth % + Keys menu (reaches all secondary Env 1 params)
  {
    const std::vector<int> eMore = {envP(0, E_Hold), envP(0, E_Bpm), envP(0, E_CurveA), envP(0, E_CurveD), envP(0, E_CurveR),
                                    envP(0, E_Start), envP(0, E_End), envP(0, E_Steal), envP(0, E_LegatoInv)};
    for (int k : eMore) reach(k);
    // Depth inline draggable readout
    reach(G_Amp);
    const std::string ds = ptext(c, G_Amp);
    float dvw = 0;
    {
      MonoText mono;
      dvw = textW(c, ds.c_str(), sgPx(11.f), false);
    }
    const float dlw = textW(c, "Depth", sgPx(11.f), false);
    const float kw = textW(c, C_("key range", "Keys"), sgPx(11.f), false) + 16.f;
    const float kx = x + w - 12.f - kw;
    const float dx = kx - 12.f - dvw - 4.f - dlw;
    if (dx > x + 140.f) {
      ImGui::SetCursorScreenPos(c.p(dx, y + 10.f));
      ImGui::InvisibleButton("##ampdepth", c.F.sz(dlw + 4.f + dvw, 22.f));
      double av = val(c, G_Amp);
      paramItem(c, G_Amp, av, 120.f, true);
      text(c, dx, y + 16.f, "Depth", ImGui::IsItemHovered() ? c.P.text : c.P.textDim, sgPx(11.f), false);
      MonoText mono;
      text(c, dx + dlw + 4.f, y + 16.f, ds.c_str(), c.P.hotText, sgPx(11.f), false);
    }
    ImGui::SetCursorScreenPos(c.p(kx, y + 10.f));
    if (ImGui::InvisibleButton("##ampkeys", c.F.sz(kw, 22.f))) ImGui::OpenPopup("##ampmore");
    sgA11y(i18n::N_("Volume key settings"));
    const bool hv = ImGui::IsItemHovered();
    text(c, kx, y + 16.f, C_("key range", "Keys"), hv ? c.P.hotText : c.P.text, sgPx(11.f), false);
    iconArrow(c.dl, c.p(kx + kw - 5.f, y + 21.f), c.s(5.0f), 3, hv ? c.P.text : c.P.textDim);
    if (hv) c.a.setHint("Envelope 1 options, curves, hold & Envelope editor");
    if (ImGui::BeginPopup("##ampmore")) {
      paramRows(c, eMore);
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Open Envelope 1 editor..."))) c.u.envTab = 0, openView(c.u, VEnv);
      ImGui::EndPopup();
    }
  }
  sgWell(c, x + 12.f, y + 42.f, 104.f, 74.f, 3.0f);
  drawMiniEnv(c, 0, x + 20.f, y + 52.f, 88.f, 56.f, true, c.P.knob);
  ImGui::SetCursorScreenPos(c.p(x + 12.f, y + 42.f));
  ImGui::InvisibleButton("##ampenv", c.F.sz(104.f, 74.f));
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) c.u.envTab = 0, openView(c.u, VEnv);
  if (ImGui::IsItemHovered()) c.a.setHint("Amp (Envelope 1): double-click to edit curves and hold");
  const int ks[4] = {envP(0, E_Attack), envP(0, E_Decay), envP(0, E_Sustain), envP(0, E_Release)};
  const char* ls[4] = {"Attack", "Decay", "Sustain", "Release"};
  for (int j = 0; j < 4; ++j) sgKnob(c, ks[j], x + 128.f + 28.f + 56.f * j, y + 46.f, 28.f, 56.f, ls[j], false, false, false, true);
  ImGui::PopID();
}

// ================================================================== Band C: Movement Dock
void drawMiniLfo(const Ctx& c, int l, float x, float y, float w, float h, ImU32 col) {
  dotsH(c, x, x + w, y + h * 0.5f);
  const Curve cv = lfoShapePublic(c, l);
  const bool bankLaw = val(c, tailP(T_LfoLaw)) >= 0.5;  // K-538: the bend the engine plays
  auto yAt = [&](float u) { return y + h - 2.f - static_cast<float>(std::clamp(lfoCurveAt(cv, u, bankLaw), 0.0, 1.0)) * (h - 4.f); };
  constexpr int N = 48;
  std::vector<ImVec2> pts(N + 1);
  for (int i = 0; i <= N; ++i) {
    const float u = i / static_cast<float>(N);
    pts[static_cast<size_t>(i)] = c.p(x + u * w, yAt(u));
  }
  c.dl->AddPolyline(pts.data(), N + 1, col, 0, std::max(1.2f, c.s(1.4f)));
  // K-538: the dot where the engine reads the shape, on the curve (it snapped to the nearest of the line's
  // 49 points before, and ran on the raw phase in reverse, ping-pong or swing)
  const float ph = playing(c) ? std::clamp(c.live.lfoRead[l], 0.f, 1.f) : 0.62f;
  vline(c, x + ph * w, y, y + h, theme::withAlpha(c.P.text, c.P.dark ? 0.12f : 0.14f));
  glowDot(c, c.p(x + ph * w, yAt(ph)), 2.6f, c.P.hot);
}

void drawLfoTile(Ctx& c, int l, float x) {
  const float y = 652.f, w = 156.f, h = 88.f;
  const int src = SrcLfo1 + l;
  const bool sel = c.u.selMod == l || c.u.linkSrc == src;
  ImGui::PushID(l + 8700);
  sgCard(c, x, y, w, h, sel);
  sourceGrip(c, src, x + 18.f, y + 19.f, 7.0f);
  const std::string title = "LFO " + std::to_string(l + 1);
  ImGui::SetCursorScreenPos(c.p(x + 30.f, y + 6.f));
  const bool ltHit = ImGui::InvisibleButton("##lt", c.F.sz(64.f, 24.f)); gsf::live::item(("lfos/lfo[#lfo:" + std::to_string(l + 1) + "]/title").c_str()); sgA11y(i18n::N_("LFO"), std::to_string(l + 1)); if (ltHit) c.u.selMod = l;
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) c.u.lfoTab = l, openView(c.u, VLfo);
  if (ImGui::IsItemHovered()) c.a.setHint(keycaps::fill(i18n::N_("%s: click to select, double-click to edit shape & rate"), {trs(title)}));
  text(c, x + 32.f, y + 12.f, title.c_str(), sgCardInk(c, sel), sgPx(12.f), true);
  const int n = linksOf(c, src) + linksOf(c, SrcLfo1Y + l);
  if (n > 0) {
    char lb[24];
    std::snprintf(lb, sizeof lb, n == 1 ? "1 link" : "%d links", n);
    MonoText mono;
    textR(c, x + w - 12.f, y + 12.f, lb, c.P.modText, sgPx(10.5f), false);
  }
  drawMiniLfo(c, l, x + 12.f, y + 38.f, 72.f, 38.f, sel ? c.P.knob : c.P.textDim);
  ImGui::SetCursorScreenPos(c.p(x + 12.f, y + 38.f));
  const bool lgHit = ImGui::InvisibleButton("##lg", c.F.sz(72.f, 38.f)); gsf::live::item(("lfos/lfo[#lfo:" + std::to_string(l + 1) + "]/graph").c_str()); if (lgHit) c.u.selMod = l;
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) c.u.lfoTab = l, openView(c.u, VLfo);
  if (ImGui::IsItemHovered()) c.a.setHint(keycaps::fill(i18n::N_("%s: double-click to open LFO editor"), {trs(title)}));
  // Rate label + interactive mono readout
  text(c, x + 94.f, y + 40.f, "Rate", c.P.textDim, sgPx(10.5f), false);
  {
    const int kr = lfoP(l, L_Rate);
    reach(kr);
    ImGui::SetCursorScreenPos(c.p(x + 92.f, y + 54.f));
    ImGui::InvisibleButton("##rate", c.F.sz(58.f, 22.f));
    double rv = val(c, kr);
    paramItem(c, kr, rv, 110.f, false);
    MonoText mono;
    const std::string rs = fitStr(c, ptext(c, kr), 54.f, sgPx(10.8f), false, true);
    text(c, x + 94.f, y + 56.f, rs.c_str(), c.P.hotText, sgPx(10.8f), false);
  }
  ImGui::PopID();
}

void drawEnv2Tile(Ctx& c, float x) {
  const float y = 652.f, w = 240.f, h = 88.f;
  const int src = SrcEnv2;
  const bool sel = c.u.selMod == 2 || c.u.linkSrc == src;
  ImGui::PushID("sgenv2");
  sgCard(c, x, y, w, h, sel);
  sourceGrip(c, src, x + 18.f, y + 19.f, 7.0f);
  ImGui::SetCursorScreenPos(c.p(x + 30.f, y + 6.f));
  if (ImGui::InvisibleButton("##et", c.F.sz(110.f, 24.f))) c.u.selMod = 2;
  sgA11y(i18n::N_("Envelope 2"));
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) c.u.envTab = 1, openView(c.u, VEnv);
  if (ImGui::IsItemHovered()) c.a.setHint("Envelope 2: double-click to open envelope editor");
  text(c, x + 32.f, y + 12.f, "Envelope 2", sgCardInk(c, sel), sgPx(12.f), true);
  const int n = linksOf(c, src);
  if (n > 0) {
    char lb[24];
    std::snprintf(lb, sizeof lb, n == 1 ? "1 link" : "%d links", n);
    MonoText mono;
    textR(c, x + w - 12.f, y + 12.f, lb, c.P.modText, sgPx(10.5f), false);
  }
  drawMiniEnv(c, 1, x + 12.f, y + 40.f, 84.f, 34.f, false, sel ? c.P.knob : c.P.textDim);
  ImGui::SetCursorScreenPos(c.p(x + 12.f, y + 38.f));
  if (ImGui::InvisibleButton("##eg2", c.F.sz(84.f, 38.f))) c.u.selMod = 2;
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) c.u.envTab = 1, openView(c.u, VEnv);
  const int ks[4] = {envP(1, E_Attack), envP(1, E_Decay), envP(1, E_Sustain), envP(1, E_Release)};
  const char* tags[4] = {"A", "D", "S", "R"};
  for (int j = 0; j < 4; ++j) {
    const float px = x + 106.f + (j % 2) * 65.f, py = y + 39.f + (j / 2) * 19.f;
    ImGui::PushID(j);
    reach(ks[j]);
    ImGui::SetCursorScreenPos(c.p(px, py - 1.f));
    ImGui::InvisibleButton("##ep", c.F.sz(62.f, 17.f));
    double ev = val(c, ks[j]);
    paramItem(c, ks[j], ev, 110.f, false);
    text(c, px, py, tags[j], c.P.textDim, sgPx(10.5f), false);
    MonoText mono;
    const std::string vs = fitStr(c, ptext(c, ks[j]), 48.f, sgPx(10.5f), false, true);
    text(c, px + 13.f, py, vs.c_str(), ImGui::IsItemHovered() ? c.P.hotText : c.P.text, sgPx(10.5f), false);
    ImGui::PopID();
  }
  ImGui::PopID();
}

void drawMacrosTile(Ctx& c, float x, float w) {
  const float y = 652.f, h = 88.f;
  // 380 wide, or less where the played sources beside it need more (perfTile): then the margins give the room first, so
  // that the names keep theirs
  const float side = w < 380.f ? 6.f : 12.f, cell = (w - 2.f * side) / static_cast<float>(kMacros);
  ImGui::PushID("sgmacros");
  sgCard(c, x, y, w, h, false);
  text(c, x + 12.f, y + 12.f, "Macros", c.P.title, sgPx(12.f), true);
  int used = 0;
  for (int j = 0; j < kMacros; ++j)
    if (linksOf(c, SrcMacro1 + j) > 0 || val(c, macroP(j)) > 0.001 || !c.m.macroName[static_cast<size_t>(j)].empty()) ++used;
  char mb[24];
  std::snprintf(mb, sizeof mb, i18n::tr("%d of %d"), std::max(used, 1), kMacros);
  textR(c, x + w - 12.f, y + 12.f, mb, c.P.textDim, sgPx(10.5f), false);
  for (int j = 0; j < kMacros; ++j) {
    ImGui::PushID(j);
    const float cx = x + side + cell * (static_cast<float>(j) + 0.5f);
    // a macro still under its default name shows its short name (eight "Macro N" in 44-unit cells ran
    // together, 3 px apart); a name the sound gives it stays
    const std::string& given = c.m.macroName[static_cast<size_t>(j)];
    const bool plain = given.empty() || given == "Macro " + std::to_string(j + 1);
    const std::string nm = plain ? ("M" + std::to_string(j + 1)) : given;
    const bool isZero = val(c, macroP(j)) <= 0.001;
    sgKnob(c, macroP(j), cx, y + 35.f, 22.f, std::min(44.f, cell + 0.6f), nm.c_str(), false, isZero, false, false);
    // Label click arms/drags this Macro as a modulation source; right-click renames via knob menu
    ImGui::SetCursorScreenPos(c.p(cx - cell * 0.5f + 1.25f, y + 60.f));
    const bool mlnkHit = ImGui::InvisibleButton("##mlnk", c.F.sz(cell - 2.5f, 18.f));
    gsf::live::item(("macros/macro[#macro:" + std::to_string(j + 1) + "]/source").c_str());  // K-482 H1
    sgA11y(i18n::N_("Modulation source"), nm);
    if (mlnkHit) {
      const int src = SrcMacro1 + j;
      c.u.linkSrc = (c.u.linkSrc == src) ? -1 : src;
    }
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
      const int src = SrcMacro1 + j;
      ImGui::SetDragDropPayload("PLASMA_SRC", &src, sizeof(int));
      const ImVec2 m = ImGui::GetIO().MousePos;
      ImGui::GetForegroundDrawList()->AddLine(c.p(cx, y + 66.f), m, c.P.mod, std::max(1.5f, c.s(1.6f)));
      ImGui::GetForegroundDrawList()->AddCircleFilled(m, c.s(4.f), c.P.mod);
      ImGui::EndDragDropSource();
    }
    if (ImGui::IsItemHovered()) c.a.setHint(keycaps::fill(i18n::N_("%s: drag label onto any knob to link, click for Link mode, right-click knob to rename"), {trs(nm)}));
    macroRenamePopup(c, j);
    ImGui::PopID();
  }
  ImGui::PopID();
}

const char* const kPerfNames[3] = {"Velocity", "Mod wheel", "Pressure"};
// The tile of the played sources: 168 wide, unless a language's name is too long for the space beside its value (Japanese; how
// long depends on the computer's font). Then its margins get smaller and the tile as wide as the name needs; the macros
// beside it give the room.
struct PerfTile {
  float w = 168.f, dot = 20.f, right = 12.f;  // width, centre of the source dots, margin at the right
};
PerfTile perfTile(const Ctx& c) {
  float name = 0, value = 0;
  for (const char* n : kPerfNames) name = std::max(name, textW(c, n, sgPx(11.f), false));
  {
    MonoText mono;
    value = textW(c, "0.00", sgPx(10.8f), false);
  }
  PerfTile t;
  if (t.dot + 14.f + name + 5.f + value + t.right <= t.w) return t;
  t.dot = 14.5f, t.right = 8.f;
  t.w = gl::clampSafe(std::ceil(t.dot + 14.f + name + 4.5f + value + t.right), t.w, 224.f);
  return t;
}

void drawPerfTile(Ctx& c, float x, const PerfTile& tile) {
  const float y = 652.f, w = tile.w, h = 88.f;
  ImGui::PushID("sgperf");
  sgCard(c, x, y, w, h, false);
  const int srcs[3] = {SrcVelo, SrcModWheel, SrcAftertouch};
  for (int j = 0; j < 3; ++j) {
    const float ry = y + 12.f + j * 23.f;
    sourceGrip(c, srcs[j], x + tile.dot, ry + 8.f, 6.5f);
    text(c, x + tile.dot + 14.f, ry + 1.f, kPerfNames[j], c.P.text, sgPx(11.f), false);
    float v = 0.f;
    if (j == 1) v = valf(c, G_ModWheel);
    else if (c.hasLive && srcs[j] < SourceCount) v = c.live.source[srcs[j]];
    char vb[16];
    std::snprintf(vb, sizeof vb, "%.2f", static_cast<double>(std::clamp(v, 0.f, 1.f)));
    MonoText mono;
    textR(c, x + w - tile.right, ry + 1.f, vb, c.P.text, sgPx(10.8f), false);
  }
  ImGui::PopID();
}

void drawMoreModTile(Ctx& c, float x) {
  const float y = 652.f, w = 72.f, h = 88.f;
  ImGui::PushID("sgmoremod");
  layoutBox(c, x, y, w, h, "More");
  ImGui::SetCursorScreenPos(c.p(x, y));
  const bool click = ImGui::InvisibleButton("##mm", c.F.sz(w, h));
  sgA11y(i18n::N_("More modulators"));
  const bool hv = ImGui::IsItemHovered();
  sgCard(c, x, y, w, h, false, 0.f, hv);
  // Crisp 2x2 grid icon
  const ImU32 ic = hv ? c.P.hot : c.P.textDim;
  const float gx = x + 26.f, gy = y + 20.f;
  for (int i = 0; i < 4; ++i) {
    const float rx = gx + (i % 2) * 11.f, ry = gy + (i / 2) * 11.f;
    c.dl->AddRect(c.p(rx, ry), c.p(rx + 8.f, ry + 8.f), ic, c.s(1.5f), 0, std::max(1.3f, c.s(1.6f)));
  }
  textC(c, x + w * 0.5f, y + 50.f, "More", hv ? c.P.hotText : c.P.text, sgPx(11.f), false);
  if (hv) c.a.setHint("More modulators: LFO 3-10 (Path, Chaos, S&H), Envelope 3-4, Key & Touch, Chance");
  if (click) ImGui::OpenPopup("##moremodpop");
  if (ImGui::BeginPopup("##moremodpop")) {
    ImGui::TextDisabled("%s", i18n::tr("LFO 3 to 10 (Normal, Path, Chaos, S&H)"));
    for (int l = 2; l < kLfos; ++l) {
      char lb[48];
      const int nl = linksOf(c, SrcLfo1 + l) + linksOf(c, SrcLfo1Y + l);
      if (nl > 0) std::snprintf(lb, sizeof lb, "LFO %d (%d)", l + 1, nl);
      else std::snprintf(lb, sizeof lb, "LFO %d", l + 1);
      if (ImGui::MenuItem(lb)) c.u.lfoTab = l, openView(c.u, VLfo);
    }
    ImGui::Separator();
    ImGui::TextDisabled("%s", i18n::tr("Envelopes 3 & 4"));
    for (int e = 2; e < kEnvs; ++e) {
      if (ImGui::MenuItem(keycaps::fill(i18n::N_("Envelope %s"), {std::to_string(e + 1)}).c_str())) c.u.envTab = e, openView(c.u, VEnv);
    }
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Key & touch (response curves, MPE)..."))) openView(c.u, VKeys);
    if (ImGui::MenuItem(i18n::tr("Modulation Links matrix..."))) openView(c.u, VLinks);
    if (ImGui::MenuItem(i18n::tr("Routing & sends..."))) openView(c.u, VRouting);
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

void drawBandsBAndC(Ctx& c) {
  drawFilterCard(c, 0, 24.f);
  drawFilterCard(c, 1, 458.f);
  drawAmpCard(c);
  drawLfoTile(c, 0, 24.f);
  drawLfoTile(c, 1, 192.f);
  drawEnv2Tile(c, 360.f);
  const PerfTile perf = perfTile(c);
  const float perfX = 1172.f - perf.w;
  drawMacrosTile(c, 612.f, perfX - 12.f - 612.f);
  drawPerfTile(c, perfX, perf);
  drawMoreModTile(c, 1184.f);
}

// ================================================================== Slim Routing & Live FX Bus (y 464..500)
void drawRoutingBus(Ctx& c) {
  const float y = 464.f, cy = y + 6.f, h = 36.f;
  ImGui::PushID("sgbus");
  sgCard(c, 24.f, y, 1232.f, h, false);
  float x = 36.f;
  const float maxX = 1244.f;
  auto drawFlatChip = [&](const char* label, const std::function<void()>& onClick) {
    const float cw = std::max(44.f, textW(c, label, sgPx(10.8f), false) + 16.f);
    if (x + cw > maxX - 180.f) return;
    ImGui::PushID(label);
    ImGui::SetCursorScreenPos(c.p(x, cy));
    const bool hit = ImGui::InvisibleButton("##bc", c.F.sz(cw, 24.f));
    gsf::live::item(("busChips/chip[~chip:" + gsf::live::idKey(ImGui::GetItemID()) + "]").c_str());
    sgA11y(label);
    const bool hv = ImGui::IsItemHovered();
    sgFieldBox(c, x, cy, cw, 24.f, hv, 3.0f);
    textMid(c, x, x + cw, cy + 12.f, label, hv ? c.P.hotText : c.P.text, sgPx(10.8f), false);
    if (hit && onClick) onClick();
    ImGui::PopID();
    x += cw + 6.f;
  };
  auto drawGroup = [&](const char* cap, const std::vector<std::pair<std::string, std::function<void()>>>& items) {
    if (items.empty() || x > maxX - 240.f) return;
    const float capW = capsW(c, cap, sgPx(10.0f), 0.8f);
    if (x + capW + 50.f > maxX - 180.f) return;
    capsText(c, x, cy + 6.f, cap, c.P.textFaint, sgPx(10.0f), 0.8f);
    x += capW + 8.f;
    for (const auto& [nm, fn] : items) drawFlatChip(nm.c_str(), fn);
    x += 4.f;
    sgGrooveV(c, x, cy + 2.f, 20.f);
    x += 12.f;
  };

  const char* srcNames[5] = {"Layer 1", "Layer 2", "Layer 3", C_("plasma part", "Root"), "Texture"};
  const int srcEn[5] = {oscP(0, O_Enable), oscP(1, O_Enable), oscP(2, O_Enable), subP(S_Enable), noiseP(N_Enable)};
  const int srcRt[5] = {RtA, RtB, RtC, RtSub, RtNoise};
  std::vector<std::pair<std::string, std::function<void()>>> f1, f2, outG, dirG;
  for (int i = 0; i < 5; ++i) {
    if (val(c, srcEn[i]) < 0.5) continue;
    auto focusFn = [&c, i] {
      if (i < 3) c.u.layer = c.u.stageSrc = c.u.lastStageLayer = i;
      else c.u.stageSrc = i, setFullView(c, true);
    };
    const int d = vali(c, routeP(srcRt[i], R_Dest));
    if (d == RouteFilter) {
      if (routeFeeds(c, srcRt[i], 0)) f1.push_back({srcNames[i], focusFn});
      if (routeFeeds(c, srcRt[i], 1)) f2.push_back({srcNames[i], focusFn});
    } else if (d == RouteMain) {
      outG.push_back({srcNames[i], focusFn});
    } else if (d == RouteDirect) {
      dirG.push_back({srcNames[i], focusFn});
    }
  }
  for (int f = 0; f < 2; ++f) {
    if (val(c, filtP(f, F_Enable)) < 0.5) continue;
    const int d = vali(c, routeP(f == 0 ? RtF1 : RtF2, R_Dest));
    auto fn = [&c] { c.u.large = true, openView(c.u, VFilters); };
    if (d == RouteMain) outG.push_back({f == 0 ? "Filter 1" : "Filter 2", fn});
    else if (d == RouteDirect) dirG.push_back({f == 0 ? "Filter 1" : "Filter 2", fn});
  }
  drawGroup("FILTER 1", f1);
  drawGroup("FILTER 2", f2);
  drawGroup("OUT", outG);
  drawGroup("DIRECT", dirG);

  // MAIN FX chain chips (live bypass toggle on click, right-click or Out chip opens Effects)
  const float mainCapW = capsW(c, "MAIN", sgPx(10.0f), 0.8f);
  if (x + mainCapW + 50.f < maxX) {
    capsText(c, x, cy + 6.f, "MAIN", c.P.textFaint, sgPx(10.0f), 0.8f);
    x += mainCapW + 8.f;
    const auto nodes = resolvedFx(c.m, c.st.params);
    int shown = 0;
    for (const auto& nd : nodes) {
      if (nd.rack != 0 || shown >= 5) continue;
      const int ft = vali(c, fxP(nd.slot, X_Type));
      if (ft == FxNone) continue;
      const bool on = val(c, fxP(nd.slot, X_On)) >= 0.5;
      const char* nm = fxDisplayName(ft);
      const float fw = std::max(54.f, textW(c, nm, sgPx(10.8f), false) + 26.f);
      if (x + fw + 62.f > maxX) break;
      ImGui::PushID(nd.slot + 4400);
      ImGui::SetCursorScreenPos(c.p(x, cy));
      const bool hit = ImGui::InvisibleButton("##fxch", c.F.sz(fw, 24.f));
      sgA11y(i18n::N_("Effect"), std::to_string(nd.slot + 1), i18n::tr(nm));
      const bool hv = ImGui::IsItemHovered();
      sgRaised(c, x, cy, fw, 24.f, hv, false, 3.0f);
      const ImVec2 dc = c.p(x + 11.f, cy + 12.f);
      if (on) glowDot(c, dc, 2.8f, c.P.good);
      else c.dl->AddCircleFilled(dc, c.s(2.8f), c.P.textFaint, 10);
      labelBeside(c, x + 19.f, cy, 24.f, nm, on ? c.P.text : c.P.textDim, sgPx(10.8f), false);
      if (hit) setv(c, fxP(nd.slot, X_On), on ? 0 : 1);
      if (hv && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) openView(c.u, VEffects);
      if (hv) c.a.setHint(keycaps::fill(on ? i18n::N_("%s: on (click: bypass, right-click: Effects)") : i18n::N_("%s: bypassed (click: enable, right-click: Effects)"), {trs(nm)}));
      ImGui::PopID();
      x += fw + 4.f;
      iconArrow(c.dl, c.p(x + 4.f, cy + 12.f), c.s(5.0f), 1, c.P.textFaint);
      x += 12.f;
      ++shown;
    }
    const float ow = 44.f;
    if (x + ow <= maxX) {
      ImGui::SetCursorScreenPos(c.p(x, cy));
      const bool hit = ImGui::InvisibleButton("##busout", c.F.sz(ow, 24.f));
      sgA11y(i18n::N_("Effects output"));
      sgOnBox(c, x, cy, ow, 24.f, 3.0f);
      textMid(c, x, x + ow, cy + 12.f, "Out", c.P.hotText, sgPx(10.8f), true);
      if (hit) openView(c.u, VEffects);
      if (ImGui::IsItemHovered()) c.a.setHint("Open Effects & main output chain");
    }
  }
  ImGui::PopID();
}

// ================================================================== MAIN VIEW: Band A
void drawFocusedStage(Ctx& c, int o) {
  const float x = 24.f, y = 60.f, w = 616.f, h = 392.f;
  ImGui::PushID(o + 8800);
  sgCard(c, x, y, w, h, true, 40.f);
  const bool on = val(c, oscP(o, O_Enable)) >= 0.5;
  const int type = vali(c, oscP(o, O_Type));
  const bool usesTbl = layerUsesTable(c, o);

  // Header row (y + 10)
  sgPower(c, oscP(o, O_Enable), x + 12.f, y + 14.f, 16.f);
  const std::string lTitle = "Layer " + std::to_string(o + 1);
  text(c, x + 34.f, y + 15.f, lTitle.c_str(), on ? sgCardInk(c, true) : c.P.textDim, sgPx(12.f), true);
  sgChoiceField(c, oscP(o, O_Type), x + 100.f, y + 10.f, 124.f, 24.f, nullptr, false);
  {
    const std::string srcNm = layerSourceName(c, o);
    reach(oscP(o, O_Table));
    sgChoiceField(c, -1, x + 232.f, y + 10.f, 150.f, 24.f, nullptr, false, srcNm.c_str(), [&] { tableMenuPublic(c, o); });
    gsf::live::item(("layers/layer[#layer:" + std::to_string(o + 1) + "]/source").c_str());  // GSF: the layer's table / sample source field (sgChoiceField with no parameter)
    sgA11y(i18n::N_("Source, layer"), std::to_string(o + 1), srcNm);
  }
  if (const int hit = sgSeg(c, "maindet", x + 454.f, y + 10.f, 150.f, 24.f, {C_("main controls", "Main"), "All settings"}, 0, 11.0f); hit == 1) {
    c.u.stageSrc = o, setFullView(c, true);
  }

  // Big Stage Viewport (x + 12, y + 44, 384 x 112)
  {
    const float vx = x + 12.f, vy = y + 44.f, vw = 384.f, vh = 112.f;
    sgWell(c, vx, vy, vw, vh, 3.0f);
    c.dl->PushClipRect(c.p(vx + 1, vy + 1), c.p(vx + vw - 1, vy + vh - 1), true);
    if (usesTbl) {
      const bool mode3d = !c.u.wt2d[o];
      if (mode3d && tableFramesCount(c, o) > 1) {
        drawLayerTable3D(c, o, vx, vy, vw, vh, false);
      } else {
        dotsH(c, vx + 8.f, vx + vw - 8.f, vy + vh * 0.5f);
        drawLayerCycle(c, o, vx + 12.f, vy + 14.f, vw - 24.f, vh - 28.f, on ? c.P.hot : c.P.textFaint, true, true);
      }
      const int totalF = std::max(1, tableFramesCount(c, o));
      const int setF = 1 + static_cast<int>(std::lround(valf(c, oscP(o, O_WtPos)) * (totalF - 1)));
      const float lp = layerLivePos(c, o);
      char fb1[24], fb2[24];
      std::snprintf(fb1, sizeof fb1, "%d", setF);
      std::snprintf(fb2, sizeof fb2, " / %d", totalF);
      const float fx0 = vx + 10.f;
      text(c, fx0, vy + 6.f, "Frame", c.P.textDim, sgPx(10.5f), false);
      const float fw0 = textW(c, "Frame", sgPx(10.5f), false) + textW(c, " ", sgPx(10.5f), false);  // the label as shown, then a space
      {
        MonoText mono;
        text(c, fx0 + fw0, vy + 6.f, fb1, c.P.hotText, sgPx(10.5f), false);
        text(c, fx0 + fw0 + textW(c, fb1, sgPx(10.5f), false), vy + 6.f, fb2, c.P.textDim, sgPx(10.5f), false);
      }
      if (lp >= 0.f) {
        const int playF = 1 + static_cast<int>(std::lround(lp * (totalF - 1)));
        char pb[24];
        std::snprintf(pb, sizeof pb, "%d", playF);
        text(c, fx0, vy + 21.f, "playing", c.P.textDim, sgPx(10.5f), false);
        MonoText mono;
        text(c, fx0 + textW(c, "playing ", sgPx(10.5f), false), vy + 21.f, pb, c.P.modText, sgPx(10.5f), false);
      }
    } else {
      drawLayerSample(c, o, vx, vy, vw, vh, true);
    }
    c.dl->PopClipRect();
    ImGui::SetCursorScreenPos(c.p(vx, vy));
    ImGui::InvisibleButton("##stagevp", c.F.sz(vw, vh));
    if (usesTbl && ImGui::IsItemActive() && ImGui::IsMouseDragging(0, 1.f)) {
      const float u = (ImGui::GetIO().MousePos.x - c.p(vx + 10, 0).x) / c.s(vw - 20.f);
      setv(c, oscP(o, O_WtPos), std::clamp(static_cast<double>(u), 0.0, 1.0), true);
    }
    if (ImGui::IsItemDeactivated()) c.a.doc.endGesture();
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0) && usesTbl) c.u.wtOsc = o, openView(c.u, VTable);
    if (ImGui::IsItemHovered()) c.a.setHint(usesTbl ? "Drag across to scrub wavetable position \xC2\xB7 double-click: Table editor" : "Source waveform / zones");
  }

  // Frame map + Edit table + 2D/3D (y + 164, h = 20)
  drawLayerFrameMap(c, o, x + 12.f, y + 164.f, 236.f, 20.f);
  {
    const float ex = x + 256.f, ey = y + 164.f, ew = 80.f, eh = 20.f;
    layoutBox(c, ex, ey, ew, eh, "Edit table");
    ImGui::SetCursorScreenPos(c.p(ex, ey));
    const bool hit = ImGui::InvisibleButton("##edtbl", c.F.sz(ew, eh));
    sgA11y(i18n::N_("Edit table"));
    const bool hv = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    sgRaised(c, ex, ey, ew, eh, hv, act, 3.0f);
    iconPencil(c.dl, c.p(ex + 12.f, ey + eh * 0.5f), c.s(10.f), hv ? c.P.text : c.P.textDim);
    const std::string lbl = fitStr(c, usesTbl ? "Edit table" : "Load...", ew - 24.f, sgPx(10.5f), false, false);
    if (!lbl.empty()) labelBeside(c, ex + 21.f, ey, eh, lbl.c_str(), hv ? c.P.title : c.P.text, sgPx(10.5f), false);
    if (hit) {
      if (usesTbl) c.u.wtOsc = o, openView(c.u, VTable);
      else ImGui::OpenPopup("##loadsrc");
    }
    if (ImGui::BeginPopup("##loadsrc")) {
      tableMenuPublic(c, o);
      ImGui::EndPopup();
    }
  }
  if (const int hit = sgSeg(c, "dim23", x + 344.f, y + 164.f, 52.f, 20.f, {"2D", "3D"}, c.u.wt2d[o] ? 0 : 1, 10.5f); hit >= 0)
    c.u.wt2d[o] = (hit == 0);

  // Right of Viewport (x + 408, w = 196): Playing cycle well + Goes to + Filter 1/2 + Send A
  {
    const float rx = x + 408.f, rw = 196.f;
    sgWell(c, rx, y + 44.f, rw, 44.f, 3.0f);
    dotsH(c, rx + 8.f, rx + rw - 8.f, y + 66.f);
    drawLayerCycle(c, o, rx + 8.f, y + 48.f, rw - 16.f, 36.f, on ? c.P.hot : c.P.textFaint, true, false);
    const std::string rLab = routeShortLabel(c, o);
    sgChoiceField(c, routeP(o, R_Dest), rx, y + 96.f, rw, 24.f, "Goes to", true, rLab.c_str(), [&] { routeQuickMenu(c, o); });
    const bool toF = vali(c, routeP(o, R_Dest)) == RouteFilter;
    const std::string bLab = balanceLabel(c, o);
    sgVField(c, routeP(o, R_Balance), rx, y + 128.f, rw, 24.f, "Filter 1 / 2", !toF, false, bLab.c_str());
    sgVField(c, routeP(o, R_Bus1), rx, y + 160.f, rw, 24.f, "Send A", val(c, routeP(o, R_Bus1)) <= 0.001, true);
  }

  // Upper control group row (y + 198): CORE | MORPH 1 | PITCH
  {
    const float gy = y + 198.f, ky = gy + 18.f;
    const char* posLbl = "Position";
    const int kPos = posParamOf(c, o, posLbl);
    sgCaption(c, x + 12.f, gy, 168.f, "CORE");
    sgKnob(c, kPos, x + 12.f + 28.f, ky, 32.f, 56.f, posLbl, type == OscMultisample || type == OscSample, !on, true, true);
    sgKnob(c, oscP(o, O_Level), x + 12.f + 84.f, ky, 32.f, 56.f, "Level", false, !on, false, true);
    sgKnob(c, oscP(o, O_Pan), x + 12.f + 140.f, ky, 32.f, 56.f, "Pan", true, !on, false, true);

    sgGrooveV(c, x + 185.f, gy, 86.f);
    sgCaption(c, x + 192.f, gy, 232.f, "MORPH 1");
    {
      const int m1 = vali(c, oscP(o, O_Warp1Mode));
      const std::string m1Nm = morphDisplayName(m1);
      sgChoiceField(c, oscP(o, O_Warp1Mode), x + 196.f, ky + 4.f, 112.f, 24.f, nullptr, false, m1Nm.c_str(), [&] { morphPicker(c, o, 0); });
      textC(c, x + 252.f, ky + 36.5f, "Mode", c.P.textDim, sgPx(10.8f), false);
      sgKnob(c, oscP(o, O_Warp1), x + 312.f + 28.f, ky, 32.f, 56.f, "Amount", false, !on || m1 == 0, false, true);
      sgKnob(c, oscP(o, O_Warp1Var), x + 368.f + 28.f, ky, 32.f, 56.f, "Variation", false, !on || m1 == 0, false, true);
    }

    sgGrooveV(c, x + 429.f, gy, 86.f);
    sgCaption(c, x + 436.f, gy, 168.f, "PITCH");
    sgKnob(c, oscP(o, O_Octave), x + 436.f + 28.f, ky, 32.f, 56.f, "Octave", true, !on, false, true);
    sgKnob(c, oscP(o, O_Semi), x + 436.f + 84.f, ky, 32.f, 56.f, "Semitone", true, !on, false, true);
    sgKnob(c, oscP(o, O_Fine), x + 436.f + 140.f, ky, 32.f, 56.f, "Fine", true, !on, false, true);
  }

  // Lower control group row (y + 296): STACK | MORPH 2
  {
    const float gy = y + 296.f, ky = gy + 18.f;
    const int nv = std::max(1, vali(c, oscP(o, O_Unison)));
    char vNote[24];
    std::snprintf(vNote, sizeof vNote, nv == 1 ? "1 voice" : "%d voices", nv);
    sgCaption(c, x + 12.f, gy, 364.f, "STACK", vNote);
    sgKnob(c, oscP(o, O_Unison), x + 12.f + 33.f, ky, 32.f, 66.f, "Voices", false, !on, false, true);
    sgKnob(c, oscP(o, O_UniDetune), x + 12.f + 99.f, ky, 32.f, 66.f, "Detune", false, !on || nv <= 1, false, true);
    sgKnob(c, oscP(o, O_UniWidth), x + 12.f + 165.f, ky, 32.f, 66.f, "Width", true, !on || nv <= 1, false, true);
    sgKnob(c, oscP(o, O_UniBlend), x + 12.f + 231.f, ky, 32.f, 66.f, "Outer level", false, !on || nv <= 1, false, true);
    sgChoiceField(c, oscP(o, O_DetuneMode), x + 12.f + 270.f, ky + 4.f, 90.f, 24.f, nullptr, false);
    textC(c, x + 12.f + 315.f, ky + 36.5f, "Spread", c.P.textDim, sgPx(10.8f), false);

    sgGrooveV(c, x + 381.f, gy, 86.f);
    sgCaption(c, x + 388.f, gy, 216.f, "MORPH 2");
    {
      const int m2 = vali(c, oscP(o, O_Warp2Mode));
      const std::string m2Nm = morphDisplayName(m2);
      sgChoiceField(c, oscP(o, O_Warp2Mode), x + 392.f, ky + 4.f, 112.f, 24.f, nullptr, false, m2Nm.c_str(), [&] { morphPicker(c, o, 1); });
      textC(c, x + 448.f, ky + 36.5f, "Mode", c.P.textDim, sgPx(10.8f), false);
      sgKnob(c, oscP(o, O_Warp2), x + 556.f, ky, 32.f, 92.f, "Amount", false, !on || m2 == 0, false, true);
    }
  }
  ImGui::PopID();
}

void drawSiblingLayerCard(Ctx& c, int o, float x) {
  const float y = 60.f, w = 200.f, h = 392.f;
  ImGui::PushID(o + 8840);
  sgCard(c, x, y, w, h, false);
  const bool on = val(c, oscP(o, O_Enable)) >= 0.5;
  sgPower(c, oscP(o, O_Enable), x + 12.f, y + 14.f, 16.f);
  const std::string lTitle = "Layer " + std::to_string(o + 1);
  ImGui::SetCursorScreenPos(c.p(x + 32.f, y + 8.f));
  const bool focusHit = ImGui::InvisibleButton("##focus", c.F.sz(76.f, 26.f)); gsf::live::item(("layers/layer[#layer:" + std::to_string(o + 1) + "]/title").c_str()); sgA11y(i18n::N_("Layer"), std::to_string(o + 1)); if (focusHit) c.u.layer = c.u.stageSrc = c.u.lastStageLayer = o;
  const bool thv = ImGui::IsItemHovered();
  if (thv) c.a.setHint(keycaps::fill(i18n::N_("%s: click to bring onto the big stage"), {lTitle}));
  text(c, x + 34.f, y + 15.f, lTitle.c_str(), thv ? c.P.hotText : (on ? c.P.title : c.P.textDim), sgPx(12.f), true);

  // Engine inline picker at top-right
  {
    const std::string engNm = ptext(c, oscP(o, O_Type));
    const float ew = std::min(82.f, textW(c, engNm.c_str(), sgPx(10.8f), false) + 14.f);
    const float ex = x + w - 10.f - ew;
    ImGui::SetCursorScreenPos(c.p(ex, y + 10.f));
    const bool engHit = ImGui::InvisibleButton("##eng", c.F.sz(ew, 22.f)); gsf::live::item(("layers/layer[#layer:" + std::to_string(o + 1) + "]/engine").c_str()); sgA11y(i18n::N_("Engine, layer"), std::to_string(o + 1), engNm); if (engHit) ImGui::OpenPopup("##engpop");
    const bool hv = ImGui::IsItemHovered();
    const std::string sh = fitStr(c, engNm, ew - 12.f, sgPx(10.8f), false, false);
    if (!sh.empty()) textR(c, x + w - 22.f, y + 15.f, sh.c_str(), hv ? c.P.text : c.P.textDim, sgPx(10.8f), false);
    iconArrow(c.dl, c.p(x + w - 15.f, y + 21.f), c.s(4.8f), 3, hv ? c.P.text : c.P.textDim);
    if (ImGui::BeginPopup("##engpop")) {
      static const char* const eNames[OscTypeCount] = {"Wavetable", "Multisample", "Sample", "Grains", "Spectral"};
      for (int i = 0; i < OscTypeCount; ++i)
        if (ImGui::MenuItem(i18n::tr(eNames[i]), nullptr, vali(c, oscP(o, O_Type)) == i)) setv(c, oscP(o, O_Type), i);
      ImGui::EndPopup();
    }
  }

  // Mini waveform well (x + 12, y + 40, w - 24, h = 56) with source selector at top
  {
    const float wx = x + 12.f, wy = y + 40.f, ww = w - 24.f, wh = 56.f;
    sgWell(c, wx, wy, ww, wh, 3.0f);
    dotsH(c, wx + 8.f, wx + ww - 8.f, wy + 38.f);
    drawLayerCycle(c, o, wx + 8.f, wy + 24.f, ww - 16.f, 28.f, on ? c.P.knob : c.P.textFaint, false, true);
    // Source selector click area at top of well
    const std::string srcNm = layerSourceName(c, o);
    ImGui::SetCursorScreenPos(c.p(wx + 4.f, wy + 2.f));
    const bool tblHit = ImGui::InvisibleButton("##tbl", c.F.sz(ww - 8.f, 18.f)); gsf::live::item(("layers/layer[#layer:" + std::to_string(o + 1) + "]/source").c_str()); sgA11y(i18n::N_("Source, layer"), std::to_string(o + 1), srcNm); if (tblHit) ImGui::OpenPopup("##tblpop");
    const bool shv = ImGui::IsItemHovered();
    const std::string sn = fitStr(c, srcNm, ww - 26.f, sgPx(10.8f), false, false);
    if (!sn.empty()) {
      text(c, wx + 8.f, wy + 4.f, sn.c_str(), shv ? c.P.hotText : c.P.text, sgPx(10.8f), false);
      iconArrow(c.dl, c.p(wx + 8.f + textW(c, sn.c_str(), sgPx(10.8f), false) + 7.f, wy + 10.f), c.s(4.6f), 3, shv ? c.P.text : c.P.textDim);
    }
    if (ImGui::BeginPopup("##tblpop")) {
      tableMenuPublic(c, o);
      ImGui::EndPopup();
    }
    // Lower half of well focuses layer onto big stage
    ImGui::SetCursorScreenPos(c.p(wx, wy + 20.f));
    const bool wfocHit = ImGui::InvisibleButton("##wfoc", c.F.sz(ww, wh - 20.f)); gsf::live::item(("layers/layer[#layer:" + std::to_string(o + 1) + "]/well").c_str()); sgA11y(i18n::N_("Show on the stage, layer"), std::to_string(o + 1)); if (wfocHit) c.u.layer = c.u.stageSrc = c.u.lastStageLayer = o;
    if (ImGui::IsItemHovered()) c.a.setHint(keycaps::fill(i18n::N_("%s: click to bring onto the big stage"), {lTitle}));
  }

  // Morph 1 choice
  {
    const int m1 = vali(c, oscP(o, O_Warp1Mode));
    const std::string m1Nm = morphDisplayName(m1);
    sgChoiceField(c, oscP(o, O_Warp1Mode), x + 12.f, y + 104.f, w - 24.f, 24.f, "Morph 1", false, m1Nm.c_str(), [&] { morphPicker(c, o, 0); });
  }
  // Knob Row 1: Position, Morph, Level
  const float p = (w - 24.f) / 3.f;
  const char* posLbl = "Position";
  const int kPos = posParamOf(c, o, posLbl);
  const int m1 = vali(c, oscP(o, O_Warp1Mode));
  sgKnob(c, kPos, x + 12.f + p * 0.5f, y + 138.f, 28.f, p, posLbl, false, !on, false, true);
  sgKnob(c, oscP(o, O_Warp1), x + 12.f + p * 1.5f, y + 138.f, 28.f, p, "Morph", false, !on || m1 == 0, false, true);
  sgKnob(c, oscP(o, O_Level), x + 12.f + p * 2.5f, y + 138.f, 28.f, p, "Level", false, !on, false, true);

  // Knob Row 2: Voices, Detune, Pan
  const int nv = std::max(1, vali(c, oscP(o, O_Unison)));
  sgKnob(c, oscP(o, O_Unison), x + 12.f + p * 0.5f, y + 214.f, 28.f, p, "Voices", false, !on, false, true);
  sgKnob(c, oscP(o, O_UniDetune), x + 12.f + p * 1.5f, y + 214.f, 28.f, p, "Detune", false, !on || nv <= 1, false, true);
  sgKnob(c, oscP(o, O_Pan), x + 12.f + p * 2.5f, y + 214.f, 28.f, p, "Pan", true, !on, false, true);

  // Octave / Semitone vfields
  sgVField(c, oscP(o, O_Octave), x + 12.f, y + 290.f, 82.f, 24.f, "Octave", !on);
  sgVField(c, oscP(o, O_Semi), x + 100.f, y + 290.f, 88.f, 24.f, "Semitone", !on);
  sgChoiceField(c, oscP(o, O_DetuneMode), x + 12.f, y + 320.f, w - 24.f, 24.f, "Spread", false);
  const std::string rLab = routeShortLabel(c, o);
  sgChoiceField(c, routeP(o, R_Dest), x + 12.f, y + 350.f, w - 24.f, 24.f, "Goes to", true, rLab.c_str(), [&] { routeQuickMenu(c, o); });
  ImGui::PopID();
}

void drawRootSmallCard(Ctx& c) {
  const float x = 1076.f, y = 60.f, w = 180.f, h = 190.f;
  ImGui::PushID("sgroot");
  sgCard(c, x, y, w, h, false);
  const bool on = val(c, subP(S_Enable)) >= 0.5;
  sgPower(c, subP(S_Enable), x + 12.f, y + 14.f, 16.f);
  ImGui::SetCursorScreenPos(c.p(x + 32.f, y + 8.f));
  const bool rtHit = ImGui::InvisibleButton("##rt", c.F.sz(62.f, 24.f)); gsf::live::item("subTitle"); sgA11y(i18n::N_("Root")); if (rtHit) c.u.stageSrc = 3, setFullView(c, true);
  const bool thv = ImGui::IsItemHovered();
  if (thv) c.a.setHint("Root: click to open all Root settings");
  text(c, x + 34.f, y + 15.f, C_("plasma part", "Root"), thv ? c.P.hotText : (on ? c.P.title : c.P.textDim), sgPx(12.f), true);

  static const char* const sNames[SubShapeCount] = {"Sine", "Round", "Triangle", "Saw", "Square", "Pulse"};
  const int curS = std::clamp(vali(c, subP(S_Shape)), 0, SubShapeCount - 1);
  reach(subP(S_Shape));
  {
    const float sw = 72.f, sx = x + w - 10.f - sw;
    ImGui::SetCursorScreenPos(c.p(sx, y + 10.f));
    const bool shHit = ImGui::InvisibleButton("##sh", c.F.sz(sw, 22.f)); gsf::live::item("subShape"); sgA11y(i18n::N_("Root shape"), {}, sNames[curS]); if (shHit) ImGui::OpenPopup("##shpop");
    const bool hv = ImGui::IsItemHovered();
    textR(c, x + w - 22.f, y + 15.f, i18n::tr(sNames[curS]), hv ? c.P.hotText : c.P.text, sgPx(11.f), false);
    iconArrow(c.dl, c.p(x + w - 15.f, y + 21.f), c.s(4.8f), 3, hv ? c.P.text : c.P.textDim);
    if (ImGui::BeginPopup("##shpop")) {
      for (int i = 0; i < SubShapeCount; ++i)
        if (ImGui::MenuItem(i18n::tr(sNames[i]), nullptr, curS == i)) setv(c, subP(S_Shape), i);
      ImGui::EndPopup();
    }
  }
  sgWell(c, x + 12.f, y + 40.f, w - 24.f, 32.f, 3.0f);
  drawRootWave(c, curS, x + 20.f, y + 44.f, w - 40.f, 24.f, on ? c.P.knob : c.P.textFaint, true, true);
  const float p = (w - 24.f) / 3.f;
  sgKnob(c, subP(S_Octave), x + 12.f + p * 0.5f, y + 82.f, 28.f, p, "Octave", true, !on, false, true);
  sgKnob(c, subP(S_Level), x + 12.f + p * 1.5f, y + 82.f, 28.f, p, "Level", false, !on, false, true);
  sgKnob(c, subP(S_Pan), x + 12.f + p * 2.5f, y + 82.f, 28.f, p, "Pan", true, !on, false, true);
  const std::string rLab = routeShortLabel(c, RtSub);
  sgChoiceField(c, routeP(RtSub, R_Dest), x + 12.f, y + 154.f, w - 24.f, 24.f, "Goes to", true, rLab.c_str(), [&] { routeQuickMenu(c, RtSub); });
  ImGui::PopID();
}

void drawTextureSmallCard(Ctx& c) {
  const float x = 1076.f, y = 262.f, w = 180.f, h = 190.f;
  ImGui::PushID("sgtex");
  sgCard(c, x, y, w, h, false);
  const bool on = val(c, noiseP(N_Enable)) >= 0.5;
  sgPower(c, noiseP(N_Enable), x + 12.f, y + 14.f, 16.f);
  ImGui::SetCursorScreenPos(c.p(x + 32.f, y + 8.f));
  // K-539: the title's hit area ends where the type picker starts (x + 96)
  const bool ttHit = ImGui::InvisibleButton("##tt", c.F.sz(64.f, 24.f)); gsf::live::item("noiseTitle"); sgA11y(i18n::N_("Texture")); if (ttHit) c.u.stageSrc = 4, setFullView(c, true);
  const bool thv = ImGui::IsItemHovered();
  if (thv) c.a.setHint("Texture: click to open all Texture settings");
  text(c, x + 34.f, y + 15.f, "Texture", thv ? c.P.hotText : (on ? c.P.title : c.P.textDim), sgPx(12.f), true);

  const int nt = vali(c, noiseP(N_Type));
  reach(noiseP(N_Type));
  const auto& nNames = noiseNames();
  std::string nm = nt == 0 ? (c.m.noiseFile.empty() ? "File..." : refStem(c.m, c.m.noiseFile))
                           : (nt >= 0 && nt < static_cast<int>(nNames.size()) ? nNames[static_cast<size_t>(nt)] : "Noise");
  {
    const float sw = 74.f, sx = x + w - 10.f - sw;
    ImGui::SetCursorScreenPos(c.p(sx, y + 10.f));
    if (ImGui::InvisibleButton("##ns", c.F.sz(sw, 22.f))) ImGui::OpenPopup("##nspop");
    sgA11y(i18n::N_("Texture type"), {}, nm);
    const bool hv = ImGui::IsItemHovered();
    const std::string sh = fitStr(c, nm, sw - 14.f, sgPx(10.8f), false, false);
    if (!sh.empty()) textR(c, x + w - 22.f, y + 15.f, sh.c_str(), hv ? c.P.hotText : c.P.text, sgPx(10.8f), false);
    iconArrow(c.dl, c.p(x + w - 15.f, y + 21.f), c.s(4.8f), 3, hv ? c.P.text : c.P.textDim);
    if (ImGui::BeginPopup("##nspop")) {
      for (int i = 1; i < static_cast<int>(nNames.size()); ++i)
        if (ImGui::MenuItem(nNames[static_cast<size_t>(i)].c_str(), nullptr, i == nt)) setv(c, noiseP(N_Type), i);
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Load audio file...")))
        openFile(c, i18n::tr("Load texture sample"), {".wav", ".flac", ".aif", ".aiff", ".mp3", ".ogg"},
                 [](App& a, const PluginTarget& tg, const std::string& p) {
                   editState(a, tg, "Load texture", [&](PluginState& st, Model& m) {
                     m.noiseFile = p;
                     st.params[static_cast<size_t>(noiseP(N_Type))] = 0;
                   });
                 });
      ImGui::EndPopup();
    }
  }
  sgWell(c, x + 12.f, y + 40.f, w - 24.f, 32.f, 3.0f);
  drawNoiseBars(c, x + 20.f, y + 44.f, w - 40.f, 24.f, on ? c.P.knob : c.P.textFaint, valf(c, noiseP(N_Color)));
  const float p = (w - 24.f) / 3.f;
  sgKnob(c, noiseP(N_Color), x + 12.f + p * 0.5f, y + 82.f, 28.f, p, "Colour", true, !on, false, true);
  sgKnob(c, noiseP(N_Level), x + 12.f + p * 1.5f, y + 82.f, 28.f, p, "Level", false, !on, false, true);
  sgKnob(c, tailP(T_NoiseTone), x + 12.f + p * 2.5f, y + 82.f, 28.f, p, "Tone", true, !on, false, true);
  const std::string rLab = routeShortLabel(c, RtNoise);
  sgChoiceField(c, routeP(RtNoise, R_Dest), x + 12.f, y + 154.f, w - 24.f, 24.f, "Goes to", true, rLab.c_str(), [&] { routeQuickMenu(c, RtNoise); });
  ImGui::PopID();
}

// ================================================================== ONE LAYER OPENED ("All settings")
void drawLayerDetailStage(Ctx& c, int o) {
  const float x = 24.f, y = 60.f, w = 1040.f, h = 440.f;
  ImGui::PushID(o + 8900);
  sgCard(c, x, y, w, h, false);
  const bool on = val(c, oscP(o, O_Enable)) >= 0.5;
  const int type = vali(c, oscP(o, O_Type));
  const bool usesTbl = layerUsesTable(c, o);

  // Header row (y + 10)
  sgPower(c, oscP(o, O_Enable), x + 12.f, y + 14.f, 16.f);
  const std::string lTitle = "Layer " + std::to_string(o + 1);
  text(c, x + 34.f, y + 15.f, lTitle.c_str(), on ? c.P.title : c.P.textDim, sgPx(12.f), true);
  {
    reach(oscP(o, O_Type));
    const int hit = sgSeg(c, "eng5", x + 100.f, y + 10.f, 400.f, 24.f, {"Wavetable", "Multisample", "Sample", "Grains", "Spectral"}, type, 11.0f);
    if (hit >= 0 && hit != type) setv(c, oscP(o, O_Type), hit);
  }
  {
    const std::string srcNm = layerSourceName(c, o);
    reach(oscP(o, O_Table));
    sgChoiceField(c, -1, x + 512.f, y + 10.f, 168.f, 24.f, nullptr, false, srcNm.c_str(), [&] { tableMenuPublic(c, o); });
    gsf::live::item(("layers/layer[#layer:" + std::to_string(o + 1) + "]/source").c_str());  // GSF: the layer's table / sample source field
    sgA11y(i18n::N_("Source, layer"), std::to_string(o + 1), srcNm);
  }
  if (const int hit = sgSeg(c, "maindet2", x + w - 12.f - 150.f, y + 10.f, 150.f, 24.f, {C_("main controls", "Main"), "All settings"}, 1, 11.0f); hit == 0) {
    setFullView(c, false);
  }

  // Five aligned rectangular columns (CW = 188, stride = 207)
  constexpr float CW = 188.f;
  const float C[5] = {x + 12.f, x + 12.f + 207.f, x + 12.f + 414.f, x + 12.f + 621.f, x + 12.f + 828.f};
  const float Y0 = y + 48.f;
  for (int j = 1; j < 5; ++j) sgGrooveV(c, C[j] - 10.f, Y0, 376.f);

  // ---- Column 1: CORE + Wavetable / Engine bottom controls
  sgCaption(c, C[0], Y0, CW, "CORE");
  {
    const float vx = C[0], vy = Y0 + 18.f, vw = CW, vh = 112.f;
    sgWell(c, vx, vy, vw, vh, 3.0f);
    c.dl->PushClipRect(c.p(vx + 1, vy + 1), c.p(vx + vw - 1, vy + vh - 1), true);
    if (usesTbl) {
      if (!c.u.wt2d[o] && tableFramesCount(c, o) > 1) drawLayerTable3D(c, o, vx, vy, vw, vh, true);
      else {
        dotsH(c, vx + 6.f, vx + vw - 6.f, vy + vh * 0.5f);
        drawLayerCycle(c, o, vx + 8.f, vy + 16.f, vw - 16.f, vh - 32.f, on ? c.P.hot : c.P.textFaint, true, true);
      }
      const int totalF = std::max(1, tableFramesCount(c, o));
      const int setF = 1 + static_cast<int>(std::lround(valf(c, oscP(o, O_WtPos)) * (totalF - 1)));
      char fb1[16], fb2[16];
      std::snprintf(fb1, sizeof fb1, "%d", setF);
      std::snprintf(fb2, sizeof fb2, " / %d", totalF);
      MonoText mono;
      text(c, vx + 8.f, vy + 4.f, fb1, c.P.hotText, sgPx(10.5f), false);
      text(c, vx + 8.f + textW(c, fb1, sgPx(10.5f), false), vy + 4.f, fb2, c.P.textDim, sgPx(10.5f), false);
    } else {
      drawLayerSample(c, o, vx, vy, vw, vh, true);
    }
    c.dl->PopClipRect();
    ImGui::SetCursorScreenPos(c.p(vx, vy));
    ImGui::InvisibleButton("##dvp", c.F.sz(vw, vh));
    if (usesTbl && ImGui::IsItemActive() && ImGui::IsMouseDragging(0, 1.f)) {
      const float u = (ImGui::GetIO().MousePos.x - c.p(vx + 6, 0).x) / c.s(vw - 12.f);
      setv(c, oscP(o, O_WtPos), std::clamp(static_cast<double>(u), 0.0, 1.0), true);
    }
    if (ImGui::IsItemDeactivated()) c.a.doc.endGesture();
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0) && usesTbl) c.u.wtOsc = o, openView(c.u, VTable);
  }
  {
    const char* posLbl = "Position";
    const int kPos = posParamOf(c, o, posLbl);
    const float dx = CW / 3.f;
    sgKnob(c, kPos, C[0] + dx * 0.5f, Y0 + 140.f, 32.f, dx, posLbl, type == OscMultisample || type == OscSample, !on, true, true);
    sgKnob(c, oscP(o, O_Level), C[0] + dx * 1.5f, Y0 + 140.f, 32.f, dx, "Level", false, !on, false, true);
    sgKnob(c, oscP(o, O_Pan), C[0] + dx * 2.5f, Y0 + 140.f, 32.f, dx, "Pan", true, !on, false, true);
  }

  // ---- Column 2 top: PITCH (always identical across all 5 engines)
  sgCaption(c, C[1], Y0, CW, "PITCH");
  {
    const float dx = CW / 3.f;
    sgKnob(c, oscP(o, O_Octave), C[1] + dx * 0.5f, Y0 + 18.f, 32.f, dx, "Octave", true, !on, false, true);
    sgKnob(c, oscP(o, O_Semi), C[1] + dx * 1.5f, Y0 + 18.f, 32.f, dx, "Semitone", true, !on, false, true);
    sgKnob(c, oscP(o, O_Fine), C[1] + dx * 2.5f, Y0 + 18.f, 32.f, dx, "Fine", true, !on, false, true);
  }
  sgVField(c, oscP(o, O_Coarse), C[1], Y0 + 92.f, CW, 24.f, "Offset", !on);
  sgVField(c, oscP(o, O_Ratio), C[1], Y0 + 120.f, CW, 24.f, "Ratio", !on);
  sgVField(c, oscP(o, O_HzOffset), C[1], Y0 + 148.f, CW, 24.f, "Shift in Hz", !on);
  sgChoiceField(c, oscP(o, O_PitchMode), C[1], Y0 + 176.f, CW, 24.f, "Pitch steps", false);
  sgCField(c, oscP(o, O_PitchTrack), C[1], Y0 + 204.f, CW, 24.f, "Follows keys");

  // ---- Engine-specific bottom of Column 1 (Y0 + 214..376) & Column 2 (Y0 + 240..376)
  if (type == OscWavetable) {
    sgCField(c, oscP(o, O_Smooth), C[0], Y0 + 214.f, CW, 24.f, "Frame glide");
    char fnNote[24];
    std::snprintf(fnNote, sizeof fnNote, "%d frames", std::max(1, tableFramesCount(c, o)));
    sgCaption(c, C[0], Y0 + 254.f, CW, "WAVETABLE", fnNote);
    drawLayerFrameMap(c, o, C[0], Y0 + 272.f, CW, 16.f);
    {  // Edit table + Library buttons
      const float by = Y0 + 296.f, bw = 90.f, bh = 24.f;
      layoutBox(c, C[0], by, bw, bh, "Edit table");
      ImGui::SetCursorScreenPos(c.p(C[0], by));
      const bool hit1 = ImGui::InvisibleButton("##edt2", c.F.sz(bw, bh));
      const bool hv1 = ImGui::IsItemHovered(), act1 = ImGui::IsItemActive();
      sgRaised(c, C[0], by, bw, bh, hv1, act1, 3.0f);
      iconPencil(c.dl, c.p(C[0] + 13.f, by + bh * 0.5f), c.s(11.f), hv1 ? c.P.text : c.P.textDim);
      const std::string l1 = fitStr(c, "Edit table", bw - 26.f, sgPx(10.8f));
      if (!l1.empty()) labelBeside(c, C[0] + 24.f, by, bh, l1.c_str(), hv1 ? c.P.title : c.P.text, sgPx(10.8f), false);
      if (hit1) c.u.wtOsc = o, openView(c.u, VTable);

      const float lx = C[0] + 98.f;
      layoutBox(c, lx, by, bw, bh, "Library");
      ImGui::SetCursorScreenPos(c.p(lx, by));
      const bool hit2 = ImGui::InvisibleButton("##lib2", c.F.sz(bw, bh));
      const bool hv2 = ImGui::IsItemHovered(), act2 = ImGui::IsItemActive();
      sgRaised(c, lx, by, bw, bh, hv2, act2, 3.0f);
      ::gl::ui::drawIconFit(c.dl, ::gl::ui::Icon::Folder, c.p(lx + 8.f, by + 5.f), c.p(lx + 21.f, by + 18.f), hv2 ? c.P.text : c.P.textDim);
      const std::string l2 = fitStr(c, "Library", bw - 28.f, sgPx(10.8f));
      if (!l2.empty()) labelBeside(c, lx + 25.f, by, bh, l2.c_str(), hv2 ? c.P.title : c.P.text, sgPx(10.8f), false);
      if (hit2) c.u.sbLib = 0, c.u.libInto = o, openView(c.u, VLibrary);
    }
    if (const int hit = sgSeg(c, "v23d", C[0], Y0 + 328.f, CW, 24.f, {"2D view", "3D view"}, c.u.wt2d[o] ? 0 : 1, 11.0f); hit >= 0)
      c.u.wt2d[o] = (hit == 0);
    // Col 2 bottom: PHASE
    sgCaption(c, C[1], Y0 + 246.f, CW, "PHASE");
    sgVField(c, oscP(o, O_Phase), C[1], Y0 + 264.f, CW, 24.f, "Start phase", !on);
    sgVField(c, oscP(o, O_RandPhase), C[1], Y0 + 292.f, CW, 24.f, "Phase scatter", !on);
    sgChoiceField(c, oscP(o, O_PhaseMemory), C[1], Y0 + 320.f, CW, 24.f, "Phase memory", false);
  } else if (type == OscMultisample) {
    sgCaption(c, C[0], Y0 + 214.f, CW, "MULTISAMPLE");
    const FieldItem leftMs[5] = {{oscP(o, O_MVelTrack), "Velocity"}, {oscP(o, O_RandPhase), "Scatter"}, {oscP(o, O_MEnvOn), "Own envelope"},
                                 {oscP(o, O_MDelay), "Wait"},       {oscP(o, O_MAttack), "Attack"}};
    for (int i = 0; i < 5; ++i) sgParamRow(c, leftMs[i].k, C[0], Y0 + 234.f + i * 26.f, CW, 22.f, leftMs[i].label);
    sgCaption(c, C[1], Y0 + 240.f, CW, "ENVELOPE");
    const FieldItem rightMs[4] = {{oscP(o, O_MHold), "Hold"}, {oscP(o, O_MDecay), "Decay"}, {oscP(o, O_MSustain), "Sustain"}, {oscP(o, O_MRelease), "Release"}};
    for (int i = 0; i < 4; ++i) sgParamRow(c, rightMs[i].k, C[1], Y0 + 260.f + i * 26.f, CW, 22.f, rightMs[i].label);
  } else {
    const std::vector<FieldItem> region = {
        {oscP(o, O_Start), "Start"},           {oscP(o, O_End), "End"},             {oscP(o, O_Reverse), "Reverse"},
        {oscP(o, O_Slice), "Slice"},           {oscP(o, O_SliceMode), "Slice plays"}, {oscP(o, O_ScanRate), "Speed"},
        {oscP(o, O_ScanSync), "Tempo sync"},   {oscP(o, O_ScanBpm), "Division"},    {oscP(o, O_ScanKey), "Follows keys"}};
    const std::vector<FieldItem> loop = {{oscP(o, O_LoopMode), "Loop"}, {oscP(o, O_LoopStart), "Loop start"}, {oscP(o, O_LoopEnd), "Loop end"},
                                         {oscP(o, O_LoopXfade), "Crossfade"}, {oscP(o, O_RelLoop), "Follows start"}};
    std::vector<const char*> tabNames;
    if (type == OscSample) tabNames = {"Region", "Loop"};
    else if (type == OscGranular) tabNames = {"Grains", "Scatter", "Region", "Loop"};
    else tabNames = {"Bands", "Region", "Loop"};
    int& tab = c.u.layerCard;
    tab = gl::clampSafe(tab, 0, static_cast<int>(tabNames.size()) - 1);
    if (const int hit = sgSeg(c, "engsub", C[0], Y0 + 214.f, CW, 22.f, tabNames, tab, 10.0f); hit >= 0) tab = hit;
    std::vector<FieldItem> items;
    if (type == OscSample) {
      items = (tab == 0) ? region : loop;
    } else if (type == OscGranular) {
      if (tab == 0)
        items = {{oscP(o, O_GDensity), "Density"},     {oscP(o, O_GDensMode), "Density by"}, {oscP(o, O_GLength), "Length"},
                 {oscP(o, O_GLenMode), "Length by"},   {oscP(o, O_GMaxGrains), "Most grains"}, {oscP(o, O_GReverse), "Reverse"},
                 {oscP(o, O_GWinShape), "Window"},     {oscP(o, O_GWinSkew), "Tilt"},         {oscP(o, O_GWinParam), "Edge"},
                 {oscP(o, O_GTrig), "Stack start"}};
      else if (tab == 1)
        items = {{oscP(o, O_GRndOffset), "Start"},    {oscP(o, O_GRndDir), "Direction"}, {oscP(o, O_GRndPitch), "Pitch"},
                 {oscP(o, O_GRndLength), "Length"},   {oscP(o, O_GRndPan), "Pan"},       {oscP(o, O_GRndGain), "Level"},
                 {oscP(o, O_GRndWin), "Window"},      {oscP(o, O_GRndSkew), "Tilt"},     {oscP(o, O_GRndWarp), "Morph 1"},
                 {oscP(o, O_GRndWarp2), "Morph 2"}};
      else items = (tab == 2) ? region : loop;
    } else {
      if (tab == 0)
        items = {{oscP(o, O_SCut), "Shift"}, {oscP(o, O_SMix), "Mix"}, {oscP(o, O_SLo), "Low"},
                 {oscP(o, O_SHi), C_("frequency band", "High")},   {oscP(o, O_SPhaseLock), "Phase lock"}, {oscP(o, O_STransients), "Transients"}};
      else items = (tab == 1) ? region : loop;
    }
    for (size_t i = 0; i < items.size() && i < 10; ++i) {
      const float colX = i < 5 ? C[0] : C[1];
      const float rowY = Y0 + 242.f + static_cast<float>(i % 5) * 26.f;
      sgParamRow(c, items[i].k, colX, rowY, CW, 22.f, items[i].label);
    }
  }

  // ---- Column 3: STACK (all 13 unison parameters)
  {
    const int nv = std::max(1, vali(c, oscP(o, O_Unison)));
    char vNote[24];
    std::snprintf(vNote, sizeof vNote, nv == 1 ? "1 voice" : "%d voices", nv);
    sgCaption(c, C[2], Y0, CW, "STACK", vNote);
    const float dx = CW / 3.f;
    sgKnob(c, oscP(o, O_Unison), C[2] + dx * 0.5f, Y0 + 18.f, 32.f, dx, "Voices", false, !on, false, true);
    sgKnob(c, oscP(o, O_UniDetune), C[2] + dx * 1.5f, Y0 + 18.f, 32.f, dx, "Detune", false, !on || nv <= 1, false, true);
    sgKnob(c, oscP(o, O_UniWidth), C[2] + dx * 2.5f, Y0 + 18.f, 32.f, dx, "Width", true, !on || nv <= 1, false, true);
    sgChoiceField(c, oscP(o, O_DetuneMode), C[2], Y0 + 92.f, CW, 24.f, "Spread", false);
    sgVField(c, oscP(o, O_UniBlend), C[2], Y0 + 120.f, CW, 24.f, "Outer level", !on || nv <= 1);
    sgVField(c, oscP(o, O_UniSpan), C[2], Y0 + 148.f, CW, 24.f, "Tilt", !on || nv <= 1);
    sgVField(c, oscP(o, O_UniRange), C[2], Y0 + 176.f, CW, 24.f, "Range", !on || nv <= 1);
    sgChoiceField(c, oscP(o, O_UniStack), C[2], Y0 + 204.f, CW, 24.f, "Order", false);
    sgVField(c, oscP(o, O_UniRotate), C[2], Y0 + 232.f, CW, 24.f, "Order turn", !on || nv <= 1);
    sgVField(c, oscP(o, O_UniRandStart), C[2], Y0 + 260.f, CW, 24.f, "Start scatter", !on || nv <= 1);
    sgVField(c, oscP(o, O_UniWtPos), C[2], Y0 + 288.f, CW, 24.f, "Position spread", !on || nv <= 1);
    sgVField(c, oscP(o, O_UniWarp1), C[2], Y0 + 316.f, CW, 24.f, "Morph 1 spread", !on || nv <= 1);
    sgVField(c, oscP(o, O_UniWarp2), C[2], Y0 + 344.f, CW, 24.f, "Morph 2 spread", !on || nv <= 1);
  }

  // ---- Column 4: MORPH 1, MORPH 2 (+ Swap slots), ALL LAYERS, STACK PICTURE
  {
    const int m1 = vali(c, oscP(o, O_Warp1Mode)), m2 = vali(c, oscP(o, O_Warp2Mode));
    sgCaption(c, C[3], Y0, CW, "MORPH 1");
    const std::string m1Nm = morphDisplayName(m1);
    sgChoiceField(c, oscP(o, O_Warp1Mode), C[3], Y0 + 18.f, CW, 24.f, "Mode", false, m1Nm.c_str(), [&] { morphPicker(c, o, 0); });
    sgVField(c, oscP(o, O_Warp1), C[3], Y0 + 46.f, CW, 24.f, "Amount", !on || m1 == 0, true);
    sgVField(c, oscP(o, O_Warp1Var), C[3], Y0 + 74.f, CW, 24.f, "Variation", !on || m1 == 0);

    sgCaption(c, C[3], Y0 + 116.f, CW, "MORPH 2");
    {
      const float sw = textW(c, "Swap slots", sgPx(10.5f), false);
      const float sx = C[3] + CW - sw;
      ImGui::SetCursorScreenPos(c.p(sx - 2.f, Y0 + 113.f));
      if (ImGui::InvisibleButton("##swapm", c.F.sz(sw + 4.f, 18.f))) swapMorphSlots(c, o);
      const bool hv = ImGui::IsItemHovered();
      text(c, sx, Y0 + 116.f, "Swap slots", hv ? c.P.hotText : c.P.text, sgPx(10.5f), false);
      if (hv) c.a.setHint("Swap Morph 1 and Morph 2 slots");
    }
    const std::string m2Nm = morphDisplayName(m2);
    sgChoiceField(c, oscP(o, O_Warp2Mode), C[3], Y0 + 134.f, CW, 24.f, "Mode", false, m2Nm.c_str(), [&] { morphPicker(c, o, 1); });
    sgVField(c, oscP(o, O_Warp2), C[3], Y0 + 162.f, CW, 24.f, "Amount", !on || m2 == 0, true);
    sgVField(c, oscP(o, O_Warp2Var), C[3], Y0 + 190.f, CW, 24.f, "Variation", !on || m2 == 0);

    sgCaption(c, C[3], Y0 + 232.f, CW, "ALL LAYERS");
    sgChoiceField(c, tailP(T_UniMix), C[3], Y0 + 250.f, CW, 24.f, "Voice pan", false);

    sgCaption(c, C[3], Y0 + 292.f, CW, "STACK PICTURE");
    drawStackFan(c, o, C[3], Y0 + 310.f, CW, 62.f);
  }

  // ---- Column 5: ROUTING + ZONES
  {
    sgCaption(c, C[4], Y0, CW, "ROUTING");
    const std::string rLab = routeShortLabel(c, o);
    sgChoiceField(c, routeP(o, R_Dest), C[4], Y0 + 18.f, CW, 24.f, "Goes to", true, rLab.c_str(), [&] { routeQuickMenu(c, o); });
    const bool toF = vali(c, routeP(o, R_Dest)) == RouteFilter;
    const std::string bLab = balanceLabel(c, o);
    sgVField(c, routeP(o, R_Balance), C[4], Y0 + 46.f, CW, 24.f, "Filter 1 / 2", !toF, false, bLab.c_str());
    sgVField(c, routeP(o, R_Bus1), C[4], Y0 + 74.f, CW, 24.f, "Send A", val(c, routeP(o, R_Bus1)) <= 0.001, true);
    sgVField(c, routeP(o, R_Bus2), C[4], Y0 + 102.f, CW, 24.f, "Send B", val(c, routeP(o, R_Bus2)) <= 0.001, true);
    sgCField(c, tailP(T_RawA + o), C[4], Y0 + 130.f, CW, 24.f, "Skips Envelope 1");

    sgCaption(c, C[4], Y0 + 172.f, CW, "ZONES");
    text(c, C[4], Y0 + 190.f, C_("key range", "Keys"), c.P.textDim, sgPx(10.8f), false);
    drawKeyRangeBar(c, C[4] + 56.f, Y0 + 191.f, CW - 56.f, vali(c, oscP(o, O_KeyMin)), vali(c, oscP(o, O_KeyMax)), c.P.hot);
    text(c, C[4], Y0 + 210.f, "Velocity", c.P.textDim, sgPx(10.8f), false);
    drawKeyRangeBar(c, C[4] + 56.f, Y0 + 211.f, CW - 56.f, vali(c, oscP(o, O_VelMin)), vali(c, oscP(o, O_VelMax)), c.P.dark ? c.P.knob : c.P.textFaint);  // Light: no dark slab
    const float hw = (CW - 8.f) * 0.5f;
    sgVField(c, oscP(o, O_KeyMin), C[4], Y0 + 232.f, hw, 24.f, "Key min", false);
    sgVField(c, oscP(o, O_KeyMax), C[4] + hw + 8.f, Y0 + 232.f, hw, 24.f, "Key max", false);
    sgVField(c, oscP(o, O_VelMin), C[4], Y0 + 260.f, hw, 24.f, "Vel min", vali(c, oscP(o, O_VelMin)) == 0);
    sgVField(c, oscP(o, O_VelMax), C[4] + hw + 8.f, Y0 + 260.f, hw, 24.f, "Vel max", vali(c, oscP(o, O_VelMax)) == 127);
    sgCField(c, oscP(o, O_MapFold), C[4], Y0 + 288.f, CW, 24.f, "Fold keys in");
    sgCField(c, oscP(o, O_MapWarp), C[4], Y0 + 316.f, CW, 24.f, "Keep feeding");
  }
  ImGui::PopID();
}

void drawRootDetailStage(Ctx& c) {
  const float x = 24.f, y = 60.f, w = 1040.f, h = 440.f;
  ImGui::PushID("sgrootdet");
  sgCard(c, x, y, w, h, false);
  const bool on = val(c, subP(S_Enable)) >= 0.5;
  sgPower(c, subP(S_Enable), x + 12.f, y + 14.f, 16.f);
  text(c, x + 34.f, y + 15.f, C_("plasma part", "Root"), on ? c.P.title : c.P.textDim, sgPx(12.f), true);
  text(c, x + 80.f, y + 16.f, "Sub oscillator", c.P.textDim, sgPx(11.f), false);
  if (const int hit = sgSeg(c, "rmaindet", x + w - 12.f - 150.f, y + 10.f, 150.f, 24.f, {C_("main controls", "Main"), "All settings"}, 1, 11.0f); hit == 0) {
    setFullView(c, false);
  }
  const float Y0 = y + 52.f;
  // Left column: Shape tiles (3x2)
  sgCaption(c, x + 16.f, Y0, 320.f, "SHAPE");
  const int cur = std::clamp(vali(c, subP(S_Shape)), 0, SubShapeCount - 1);
  reach(subP(S_Shape));
  static const char* const sNames[SubShapeCount] = {"Sine", "Round", "Triangle", "Saw", "Square", "Pulse"};
  const float tw = 100.f, th = 78.f, gap = 10.f;
  for (int i = 0; i < SubShapeCount; ++i) {
    const float bx = x + 16.f + (i % 3) * (tw + gap), by = Y0 + 22.f + (i / 3) * (th + gap);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(c.p(bx, by));
    if (ImGui::InvisibleButton("##rsh", c.F.sz(tw, th))) setv(c, subP(S_Shape), i);
    const bool sel = i == cur, hv = ImGui::IsItemHovered();
    if (sel) sgOnBox(c, bx, by, tw, th, 4.0f);
    else sgWell(c, bx, by, tw, th, 4.0f);
    drawRootWave(c, i, bx + 10.f, by + 10.f, tw - 20.f, th - 32.f, sel ? c.P.hot : (hv ? c.P.text : c.P.knob), sel, true);
    textC(c, bx + tw * 0.5f, by + th - 19.f, sNames[i], sel ? c.P.hotText : c.P.textDim, sgPx(11.f), sel);
    ImGui::PopID();
  }
  sgGrooveV(c, x + 356.f, Y0, 360.f);
  // Middle column: PITCH & PHASE + LEVEL/PAN
  const float mx = x + 376.f, mw = 300.f;
  sgCaption(c, mx, Y0, mw, "PITCH & OUTPUT");
  sgKnob(c, subP(S_Level), mx + 50.f, Y0 + 24.f, 36.f, 80.f, "Level", false, !on, false, true);
  sgKnob(c, subP(S_Pan), mx + 150.f, Y0 + 24.f, 36.f, 80.f, "Pan", true, !on, false, true);
  sgKnob(c, subP(S_Octave), mx + 250.f, Y0 + 24.f, 36.f, 80.f, "Octave", true, !on, false, true);
  sgVField(c, subP(S_Coarse), mx, Y0 + 114.f, mw, 24.f, "Offset", !on);
  sgCField(c, subP(S_PitchTrack), mx, Y0 + 146.f, mw, 24.f, "Follows keys");
  sgCaption(c, mx, Y0 + 190.f, mw, "PHASE");
  sgVField(c, subP(S_Phase), mx, Y0 + 210.f, mw, 24.f, "Start phase", !on);
  sgCField(c, subP(S_ContPhase), mx, Y0 + 242.f, mw, 24.f, "Free running");

  sgGrooveV(c, x + 696.f, Y0, 360.f);
  // Right column: ROUTING
  const float rx = x + 716.f, rw = 300.f;
  sgCaption(c, rx, Y0, rw, "ROUTING");
  const std::string rLab = routeShortLabel(c, RtSub);
  sgChoiceField(c, routeP(RtSub, R_Dest), rx, Y0 + 22.f, rw, 24.f, "Goes to", true, rLab.c_str(), [&] { routeQuickMenu(c, RtSub); });
  const bool toF = vali(c, routeP(RtSub, R_Dest)) == RouteFilter;
  const std::string bLab = balanceLabel(c, RtSub);
  sgVField(c, routeP(RtSub, R_Balance), rx, Y0 + 54.f, rw, 24.f, "Filter 1 / 2", !toF, false, bLab.c_str());
  sgVField(c, routeP(RtSub, R_Bus1), rx, Y0 + 86.f, rw, 24.f, "Send A", val(c, routeP(RtSub, R_Bus1)) <= 0.001, true);
  sgVField(c, routeP(RtSub, R_Bus2), rx, Y0 + 118.f, rw, 24.f, "Send B", val(c, routeP(RtSub, R_Bus2)) <= 0.001, true);
  sgCField(c, tailP(T_RawS), rx, Y0 + 150.f, rw, 24.f, "Skips Envelope 1");
  ImGui::PopID();
}

void drawTextureDetailStage(Ctx& c) {
  const float x = 24.f, y = 60.f, w = 1040.f, h = 440.f;
  ImGui::PushID("sgtexdet");
  sgCard(c, x, y, w, h, false);
  const bool on = val(c, noiseP(N_Enable)) >= 0.5;
  sgPower(c, noiseP(N_Enable), x + 12.f, y + 14.f, 16.f);
  text(c, x + 34.f, y + 15.f, "Texture", on ? c.P.title : c.P.textDim, sgPx(12.f), true);
  const int nt = vali(c, noiseP(N_Type));
  reach(noiseP(N_Type));
  const auto& nNames = noiseNames();
  std::string nm = nt == 0 ? (c.m.noiseFile.empty() ? "Your file..." : refStem(c.m, c.m.noiseFile))
                           : (nt >= 0 && nt < static_cast<int>(nNames.size()) ? nNames[static_cast<size_t>(nt)] : "Noise");
  sgChoiceField(c, -1, x + 110.f, y + 10.f, 220.f, 24.f, nullptr, false, nm.c_str(), [&] {
    for (int i = 1; i < static_cast<int>(nNames.size()); ++i)
      if (ImGui::MenuItem(nNames[static_cast<size_t>(i)].c_str(), nullptr, i == nt)) setv(c, noiseP(N_Type), i);
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Load audio file...")))
      openFile(c, i18n::tr("Load texture sample"), {".wav", ".flac", ".aif", ".aiff", ".mp3", ".ogg"},
               [](App& a, const PluginTarget& tg, const std::string& p) {
                 editState(a, tg, "Load texture", [&](PluginState& st, Model& m) {
                   m.noiseFile = p;
                   st.params[static_cast<size_t>(noiseP(N_Type))] = 0;
                 });
               });
  });
  gsf::live::item("texture/source");  // GSF: the texture's source list (a field with no parameter of its own)
  if (const int hit = sgSeg(c, "tmaindet", x + w - 12.f - 150.f, y + 10.f, 150.f, 24.f, {C_("main controls", "Main"), "All settings"}, 1, 11.0f); hit == 0) {
    setFullView(c, false);
  }
  const float Y0 = y + 52.f;
  // Left column: Preview + 4 knobs
  sgCaption(c, x + 16.f, Y0, 320.f, "SOURCE");
  sgWell(c, x + 16.f, Y0 + 20.f, 320.f, 112.f, 3.0f);
  drawNoiseBars(c, x + 24.f, Y0 + 28.f, 304.f, 96.f, on ? c.P.knob : c.P.textFaint, valf(c, noiseP(N_Color)));
  sgKnob(c, noiseP(N_Level), x + 56.f, Y0 + 150.f, 32.f, 76.f, "Level", false, !on, false, true);
  sgKnob(c, noiseP(N_Pan), x + 136.f, Y0 + 150.f, 32.f, 76.f, "Pan", true, !on, false, true);
  sgKnob(c, noiseP(N_Color), x + 216.f, Y0 + 150.f, 32.f, 76.f, "Colour", true, !on, false, true);
  sgKnob(c, tailP(T_NoiseTone), x + 296.f, Y0 + 150.f, 32.f, 76.f, "Tone", true, !on, false, true);

  sgGrooveV(c, x + 356.f, Y0, 360.f);
  // Middle column: PLAYBACK & PITCH
  const float mx = x + 376.f, mw = 300.f;
  sgCaption(c, mx, Y0, mw, "PLAYBACK & PITCH");
  sgVField(c, noiseP(N_Pitch), mx, Y0 + 20.f, mw, 24.f, "Pitch", !on);
  sgVField(c, noiseP(N_Fine), mx, Y0 + 50.f, mw, 24.f, "Cents", !on);
  sgCField(c, noiseP(N_OneShot), mx, Y0 + 80.f, mw, 24.f, "Play once");
  sgCField(c, noiseP(N_PitchTrack), mx, Y0 + 110.f, mw, 24.f, "Follows keys");
  sgVField(c, noiseP(N_Phase), mx, Y0 + 140.f, mw, 24.f, "Start", !on);
  sgVField(c, noiseP(N_RandPhase), mx, Y0 + 170.f, mw, 24.f, "Start scatter", !on);
  sgParamRow(c, tailP(T_NoiseLaw), mx, Y0 + 200.f, mw, 24.f, "Pitch law");
  sgCaption(c, mx, Y0 + 240.f, mw, "KEY RANGE");
  const float hw = (mw - 8.f) * 0.5f;
  sgVField(c, tailP(T_NKeyMin), mx, Y0 + 260.f, hw, 24.f, "Key min", !on);
  sgVField(c, tailP(T_NKeyMax), mx + hw + 8.f, Y0 + 260.f, hw, 24.f, "Key max", !on);
  sgCField(c, tailP(T_NKeyFold), mx, Y0 + 290.f, mw, 24.f, "Fold keys in");

  sgGrooveV(c, x + 696.f, Y0, 360.f);
  // Right column: ROUTING
  const float rx = x + 716.f, rw = 300.f;
  sgCaption(c, rx, Y0, rw, "ROUTING");
  const std::string rLab = routeShortLabel(c, RtNoise);
  sgChoiceField(c, routeP(RtNoise, R_Dest), rx, Y0 + 20.f, rw, 24.f, "Goes to", true, rLab.c_str(), [&] { routeQuickMenu(c, RtNoise); });
  const bool toF = vali(c, routeP(RtNoise, R_Dest)) == RouteFilter;
  const std::string bLab = balanceLabel(c, RtNoise);
  sgVField(c, routeP(RtNoise, R_Balance), rx, Y0 + 50.f, rw, 24.f, "Filter 1 / 2", !toF, false, bLab.c_str());
  sgVField(c, routeP(RtNoise, R_Bus1), rx, Y0 + 80.f, rw, 24.f, "Send A", val(c, routeP(RtNoise, R_Bus1)) <= 0.001, true);
  sgVField(c, routeP(RtNoise, R_Bus2), rx, Y0 + 110.f, rw, 24.f, "Send B", val(c, routeP(RtNoise, R_Bus2)) <= 0.001, true);
  sgCField(c, tailP(T_RawN), rx, Y0 + 140.f, rw, 24.f, "Skips Envelope 1");
  ImGui::PopID();
}

void drawSwitcherRail(Ctx& c) {
  const float x = 1076.f, w = 180.f;
  ImGui::PushID("sgrail");
  const char* names[5] = {"Layer 1", "Layer 2", "Layer 3", C_("plasma part", "Root"), "Texture"};
  const int ens[5] = {oscP(0, O_Enable), oscP(1, O_Enable), oscP(2, O_Enable), subP(S_Enable), noiseP(N_Enable)};
  static const char* const rNames[SubShapeCount] = {"Sine", "Round", "Triangle", "Saw", "Square", "Pulse"};
  const auto& nNames = noiseNames();
  for (int j = 0; j < 5; ++j) {
    const float y = 60.f + j * 72.f, h = 60.f;
    const bool sel = c.u.stageSrc == j;
    const bool on = val(c, ens[j]) >= 0.5;
    ImGui::PushID(j);
    if (sel) sgOnBox(c, x, y, w, h, 5.0f);
    else sgCard(c, x, y, w, h, false);
    sgPower(c, ens[j], x + 12.f, y + 12.f, 16.f);
    ImGui::SetCursorScreenPos(c.p(x + 32.f, y));
    if (ImGui::InvisibleButton("##sw", c.F.sz(w - 32.f, h))) {
      c.u.stageSrc = j;
      if (j < 3) c.u.layer = c.u.lastStageLayer = j;
    }
    const bool hv = ImGui::IsItemHovered();
    text(c, x + 34.f, y + 12.f, names[j], sel ? c.P.hotText : (hv || on ? c.P.title : c.P.textDim), sgPx(12.f), true);
    std::string sub;
    if (j < 3) sub = layerSourceName(c, j);
    else if (j == 3) sub = std::string(rNames[std::clamp(vali(c, subP(S_Shape)), 0, SubShapeCount - 1)]) + ", " + ptext(c, subP(S_Octave));
    else {
      const int nt = vali(c, noiseP(N_Type));
      sub = nt == 0 ? (c.m.noiseFile.empty() ? "File" : refStem(c.m, c.m.noiseFile))
                    : (nt >= 0 && nt < static_cast<int>(nNames.size()) ? nNames[static_cast<size_t>(nt)] : "Noise");
    }
    const std::string ss = fitStr(c, sub, w - 68.f, sgPx(10.5f));
    if (!ss.empty()) text(c, x + 12.f, y + 34.f, ss.c_str(), c.P.textDim, sgPx(10.5f), false);
    const ImU32 wc = sel ? c.P.hot : (on ? c.P.textDim : c.P.textFaint);
    if (j < 3) drawLayerCycle(c, j, x + w - 52.f, y + 18.f, 40.f, 24.f, wc, false, false);
    else if (j == 3) drawRootWave(c, std::clamp(vali(c, subP(S_Shape)), 0, SubShapeCount - 1), x + w - 52.f, y + 18.f, 40.f, 24.f, wc, false, false);
    else drawNoiseBars(c, x + w - 52.f, y + 18.f, 40.f, 24.f, wc, valf(c, noiseP(N_Color)));
    if (hv) c.a.setHint(keycaps::fill(i18n::N_("%s: click to inspect all settings"), {trs(names[j])}));
    ImGui::PopID();
  }
  // Main chain mini card (y = 420, h = 80)
  {
    const float y = 420.f, h = 80.f;
    sgCard(c, x, y, w, h, false);
    text(c, x + 12.f, y + 10.f, "Main chain", c.P.title, sgPx(12.f), true);
    ImGui::SetCursorScreenPos(c.p(x + w - 48.f, y + 6.f));
    if (ImGui::InvisibleButton("##editfx", c.F.sz(40.f, 20.f))) openView(c.u, VEffects);
    const bool ehv = ImGui::IsItemHovered();
    textR(c, x + w - 20.f, y + 11.f, "Edit", ehv ? c.P.hotText : c.P.text, sgPx(10.8f), false);
    iconArrow(c.dl, c.p(x + w - 13.f, y + 17.f), c.s(4.8f), 1, ehv ? c.P.hot : c.P.text);
    const auto nodes = resolvedFx(c.m, c.st.params);
    int idx = 0;
    for (const auto& nd : nodes) {
      if (nd.rack != 0 || idx >= 4) continue;
      const int ft = vali(c, fxP(nd.slot, X_Type));
      if (ft == FxNone) continue;
      const bool on = val(c, fxP(nd.slot, X_On)) >= 0.5;
      const float xx = x + 12.f + (idx % 2) * 82.f, yy = y + 36.f + (idx / 2) * 20.f;
      ImGui::PushID(nd.slot + 4500);
      ImGui::SetCursorScreenPos(c.p(xx, yy - 1.f));
      if (ImGui::InvisibleButton("##mfx", c.F.sz(78.f, 18.f))) setv(c, fxP(nd.slot, X_On), on ? 0 : 1);
      const bool hv = ImGui::IsItemHovered();
      c.dl->AddCircleFilled(c.p(xx + 3.f, yy + 7.f), c.s(2.8f), on ? c.P.good : c.P.textFaint, 10);
      char lb[40];
      std::snprintf(lb, sizeof lb, "%d %s", idx + 1, fxDisplayName(ft));
      const std::string sh = fitStr(c, lb, 68.f, sgPx(10.5f));
      if (!sh.empty()) text(c, xx + 11.f, yy, sh.c_str(), hv ? c.P.hotText : (on ? c.P.text : c.P.textDim), sgPx(10.5f), false);
      ImGui::PopID();
      ++idx;
    }
    if (idx == 0) text(c, x + 12.f, y + 40.f, "No effects in Main", c.P.textFaint, sgPx(10.5f), false);
  }
  ImGui::PopID();
}

}  // namespace

void drawStageGrid(Ctx& c) {
  Ui& u = c.u;
  // Sync external u.layer changes (reach driver, [ / ] shortcuts, devView)
  if (u.layer != u.lastStageLayer) {
    u.layer = std::clamp(u.layer, 0, kOscs - 1);
    u.stageSrc = u.layer;
    u.lastStageLayer = u.layer;
  }
  const int focus = std::clamp(u.layer, 0, kOscs - 1);
  if (!u.full) {
    drawFocusedStage(c, focus);
    const int sib0 = (focus + 1) % kOscs, sib1 = (focus + 2) % kOscs;
    const int lo = std::min(sib0, sib1), hi = std::max(sib0, sib1);
    drawSiblingLayerCard(c, lo, 652.f);
    drawSiblingLayerCard(c, hi, 864.f);
    drawRootSmallCard(c);
    drawTextureSmallCard(c);
    drawRoutingBus(c);
  } else {
    const int src = std::clamp(u.stageSrc, 0, 4);
    if (src < 3) drawLayerDetailStage(c, src);
    else if (src == 3) drawRootDetailStage(c);
    else drawTextureDetailStage(c);
    drawSwitcherRail(c);
  }
  drawBandsBAndC(c);
}


}  // namespace gl::packs::plasma::ui
