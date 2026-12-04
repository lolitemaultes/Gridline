// Gridline — dynamics editors on the reference form geometry (κ2). Each editor
// places its controls at the measured positions of the reference layout
// (form pixels, scaled to the window) and uses its own palette roles.
#include "../core/I18n.h"
#include "../core/PluginBrand.h"
#include "PluginEditorsDynFl.h"
#include "DeviceViews.h"
#include <map>
#include "../engine/Dsp.h"
#include "../engine/GraphModels.h"
#include "../engine/LiveGraph.h"
#include "DuskGridUi.h"
#include "PluginEditorsB2.h"
#include "PluginEditorsCommon.h"
#include "../packs/synths/synths_dusk_ui.h"

namespace gl {

using namespace pp;
inline ImU32 hex(uint32_t rrggbb, float alpha = 1.0f) { return skin::lhex(rrggbb, alpha); }  // K-457: literals follow the theme

namespace dynfl {

LiveMeters liveMeters(App& a, const PluginTarget& t) {
  LiveMeters m;
  if (t.isChannel()) return m;
  if (auto rt = a.builder.effectRuntime(t.owner, t.slot)) {
    m.gr = rt->meter.load();
    m.in = rt->input.load();
    for (int k = 0; k < 4; ++k) m.b[k] = rt->bands[k].load();
  }
  return m;
}

ScrollHistory::ScrollHistory() {
  for (auto& l : v)
    for (float& x : l) x = -200.f;
}

void ScrollHistory::push(float speed, const float* lanes, int n) {
  if (frozen) return;
  // speed 0..1 → 0.25 .. 4 columns per frame (0.5 → 1)
  acc += std::pow(2.0f, (speed - 0.5f) * 4.0f);
  while (acc >= 1.0f) {
    acc -= 1.0f;
    head = (head + 1) % kCols;
    for (int k = 0; k < kLanes; ++k) v[k][head] = k < n ? lanes[k] : -200.f;
  }
}

ScrollHistory& history(uint64_t key) {
  static std::map<uint64_t, ScrollHistory> h;
  return h[key];
}

EditorUi& editorUi(uint64_t key) {
  static std::map<uint64_t, EditorUi> u;
  return u[key];
}

}  // namespace dynfl

namespace {

using namespace dynfl;
using ed::ival;
using ed::val;

// ======================================================================= Limiter
// Dusk Grid (round 21, Option A), 820 px design width: title band; the Display card (options menu, the
// four trace switches and the scroll speed on its left; the level history: input and output peaks, the
// gain envelope, the level markers and the compressor's own curve applied to what was just played); the
// Controls card under it in four sections on one grid: Loudness (Gain, Saturation), the Limit / Comp page
// (limit: Ceiling and the 0.2 dB safety; comp: Threshold, Shape, Ratio and Knee), Envelope (Attack,
// Release, Sustain with the curve steppers or the compressor's curve and sidechain under them) and Noise
// gate (Release, Gain, Threshold).
void editorLimiter(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  namespace lg = dusk::lg;
  constexpr float kW = 820, kH = 456;
  LiveMeters m = liveMeters(a, t);
  EditorUi& ui = editorUi(t.key());
  const bool comp = ival(st, LimView) == 1;
  ImGui::PushID("gl.limiter");
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  ImDrawList* dl = cv.dl;
  packs::synths::duskx::titleBand(a, cv, "gl.limiter", 6, 0, kW - 12, 0);
  const float M = lg::kM, G = lg::kGap, Pd = lg::kPad, C = lg::kCtl;
  // Colour roles: input, output, gain, the limiter page, the compressor page, the gate.
  const ImU32 cIn = theme::litRole(0xB978FF), cOut = theme::litRole(0xA4E85F), cGain = cv.c.textHi;
  const ImU32 cLim = theme::litRole(0x7AF400), cComp = theme::litRole(0x00CAF4), cGate = theme::litRole(0xE2BD62), cSat = theme::litRole(0xD22E2F);

  // ================================================================ Display card
  constexpr float dy0 = 46, dh = 230;
  lg::card(cv, "display", M, dy0, kW - 2 * M, dh);
  const float sx = M + Pd, sw = 32;
  {  // options menu, the trace switches and the scroll speed
    if (lg::button(cv, "##limopt", sx, dy0 + Pd, sw, C, "", false, "Options: 0.2 dB safety margin, spare state")) ImGui::OpenPopup("##limopt");
    {
      const ImVec2 c = cv.p(sx + sw * 0.5f, dy0 + Pd + C * 0.5f);
      for (int i = -1; i <= 1; ++i) dl->AddLine(ImVec2(c.x - cv.d(6.0f), c.y + cv.d(4.0f) * i), ImVec2(c.x + cv.d(6.0f), c.y + cv.d(4.0f) * i), cv.c.textDim, cv.d(1.4f));
    }
    if (ImGui::BeginPopup("##limopt")) {
      const bool safe = val(st, LimSafety) >= 0.5f;
      if (ImGui::MenuItem(i18n::tr("0.2 dB safety margin"), nullptr, safe)) pui::setParamValue(a, t, LimSafety, safe ? 0.0 : 1.0);
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Store in spare state"))) ui.spare = st.params;
      if (ImGui::MenuItem(i18n::tr("Flip with spare state (A/B compare)"), nullptr, false, !ui.spare.empty())) {
        PluginState ns = st;
        std::vector<float> keep = st.params;
        ns.params = ui.spare;
        ui.spare = keep;
        normalizePluginState(ns);
        setPluginState(a, t, ns, "flip with spare state");
      }
      ImGui::EndPopup();
    }
    static const char* const names[4] = {"In", "Out", "Gr", "Lv"};
    static const char* const hints[4] = {"Show input peaks", "Show output peaks", "Show the gain envelope", "Show the level markers (ceiling, threshold, gate)"};
    const ImU32 cols[4] = {cIn, cOut, cGain, cLim};
    for (int k = 0; k < 4; ++k) {
      ImGui::PushID(k);
      if (lg::button(cv, "##vis", sx, dy0 + Pd + 34 + 30.0f * k, sw, C, names[k], ui.vis[k], hints[k], cols[k])) ui.vis[k] = !ui.vis[k];
      ImGui::PopID();
    }
    // Scroll speed: a short vertical slider (a view setting, not a parameter).
    const float ty = dy0 + Pd + 34 + 30 * 4 + 4, th = dy0 + dh - Pd - ty;
    const ImVec2 t0 = cv.p(sx, ty), t1 = cv.p(sx + sw, ty + th);
    ImGui::SetCursorScreenPos(t0);
    ImGui::InvisibleButton("##speed", ImVec2(t1.x - t0.x, t1.y - t0.y));
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    const float len = t1.y - t0.y - cv.d(10.0f);
    if (act && ImGui::GetIO().MouseDelta.y != 0) ui.speed = std::clamp(ui.speed - ImGui::GetIO().MouseDelta.y / std::max(1.0f, len), 0.0f, 1.0f);
    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) ui.speed = 0.5f;
    if (hov) a.setHint("Scrolling speed   (drag \xC2\xB7 double-click: default)");
    const float cxs = (t0.x + t1.x) * 0.5f;
    dl->AddRectFilled(ImVec2(cxs - cv.d(2.0f), t0.y + cv.d(5.0f)), ImVec2(cxs + cv.d(2.0f), t1.y - cv.d(5.0f)), cv.c.fieldBg, cv.d(2.0f));
    dl->AddRect(ImVec2(cxs - cv.d(2.0f), t0.y + cv.d(5.0f)), ImVec2(cxs + cv.d(2.0f), t1.y - cv.d(5.0f)), cv.c.fieldBorder, cv.d(2.0f), 0, 1.0f);
    const float hy = t1.y - cv.d(5.0f) - ui.speed * len;
    dusk::vgradRect(dl, ImVec2(cxs - cv.d(9.0f), hy - cv.d(4.0f)), ImVec2(cxs + cv.d(9.0f), hy + cv.d(4.0f)),
                    hov || act ? theme::mix(cv.c.raisedTop, cv.c.text, 0.12f) : cv.c.raisedTop, cv.c.raisedBot, cv.d(2.0f));
    dl->AddRect(ImVec2(cxs - cv.d(9.0f), hy - cv.d(4.0f)), ImVec2(cxs + cv.d(9.0f), hy + cv.d(4.0f)), cv.c.raisedBorder, cv.d(2.0f), 0, 1.0f);
    lg::geo("knob", "speed", sx, ty, sw, th);
  }
  // The level history.
  const float vxD = sx + sw + G, vyD = dy0 + Pd, vwD = kW - M - Pd - vxD, vhD = dh - 2 * Pd;
  const auto vr = dusk::well(cv, vxD, vyD, vwD, vhD);
  lg::geo("display", "history", vxD, vyD, vwD, vhD);
  const ImVec2 v0 = vr.first, v1 = vr.second;
  ScrollHistory& h = history(t.key() ^ 0x4C494D3200000000ull);
  const float pre = val(st, LimGain);
  float lanes[5] = {m.in, m.b[3], m.b[0] + m.b[1], m.b[2], m.in + pre};
  h.push(ui.speed, lanes, 5);
  const float lo = -60, hi = 6;
  auto yOf = [&](float db) { return v1.y - (std::clamp(db, lo, hi) - lo) / (hi - lo) * (v1.y - v0.y); };
  dl->PushClipRect(v0, v1, true);
  ImGui::PushFont(app().fontMono, cv.font(lg::kFCap));
  for (int db = 0; db >= -54; db -= 12) {
    const float y = yOf(static_cast<float>(db));
    dl->AddLine(ImVec2(v0.x + 1, y), ImVec2(v1.x - 1, y), db == 0 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
    char b[8];
    std::snprintf(b, sizeof b, "%d", db);
    dl->AddText(ImVec2(v1.x - cv.d(6.0f) - ui::TextSizeExact(b).x, y + cv.d(2.0f)), cv.c.textDim, b);
  }
  ImGui::PopFont();
  const int cols = static_cast<int>(v1.x - v0.x);
  for (int x = 0; x < cols; ++x) {
    const int age = cols - 1 - x;
    if (age >= ScrollHistory::kCols) continue;
    const float px = v0.x + static_cast<float>(x);
    if (ui.vis[0]) {  // input peaks (after the input gain)
      const float in = h.at(4, age);
      if (in > lo) dl->AddLine(ImVec2(px, yOf(in)), ImVec2(px, v1.y), theme::withAlpha(cIn, 0.32f));
    }
    if (ui.vis[1]) {  // output peaks
      const float out = h.at(1, age);
      if (out > lo) dl->AddLine(ImVec2(px, yOf(out)), ImVec2(px, v1.y), theme::withAlpha(cOut, 0.5f));
    }
  }
  if (ui.vis[2]) {  // gain envelopes: reduction hanging from 0 dB
    std::vector<ImVec2> pts, gate;
    pts.reserve(static_cast<size_t>(cols));
    for (int x = 0; x < cols; ++x) {
      const int age = cols - 1 - x;
      if (age >= ScrollHistory::kCols) continue;
      const float g = h.at(2, age), gt = h.at(3, age);
      if (g < -199) continue;
      pts.push_back(ImVec2(v0.x + x, yOf(g)));
      gate.push_back(ImVec2(v0.x + x, yOf(std::max(lo, gt))));
    }
    if (pts.size() > 1) dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), cGain, 0, cv.d(1.3f));
    if (val(st, LimGateThresh, -80) > -79.9f && gate.size() > 1) dl->AddPolyline(gate.data(), static_cast<int>(gate.size()), theme::withAlpha(cGate, 0.8f), 0, 1.0f);
  }
  if (ui.vis[3]) {  // level markers
    auto marker = [&](float db, ImU32 col, const char* name) {
      const float y = yOf(db);
      for (float x = v0.x; x < v1.x - cv.d(30.0f); x += cv.d(8.0f)) dl->AddLine(ImVec2(x, y), ImVec2(x + cv.d(4.0f), y), col, 1.0f);
      lg::text(cv, app().fontBold, lg::kFCap, vxD + 6, (y - cv.o.y) / cv.s - 14, col, name);
    };
    marker(val(st, LimCeiling), theme::withAlpha(cLim, 0.85f), lg::upper(i18n::tr("Ceiling")).c_str());
    if (val(st, LimCompThresh) < -0.01f) marker(val(st, LimCompThresh), theme::withAlpha(cComp, 0.85f), lg::upper(i18n::tr("Threshold")).c_str());
    if (val(st, LimGateThresh, -80) > -79.9f) marker(val(st, LimGateThresh), theme::withAlpha(cGate, 0.85f), lg::upper(i18n::tr("Gate")).c_str());
  }
  // J-68: compressor overlay. With the compressor on, the newest columns' input levels run through the
  // compressor's own static curve (engine law, tabulated once per parameter change) and draw as strokes
  // fading with age: what the compressor does to the material just played.
  if (graphmodel::limiterCompOn(st)) {
    constexpr int kTab = 133;  // -60 .. +6 dB in 0.5 dB steps
    const uint64_t in = livegraph::Hasher().floats(st.params).value();
    const livegraph::Curve& tab = livegraph::memo<livegraph::Curve>(t.key(), 0x4C434F4D).get(in, [&](livegraph::Curve& o) {
      o.resize(kTab);
      for (int i = 0; i < kTab; ++i) o[static_cast<size_t>(i)] = static_cast<float>(graphmodel::limiterCompGainDb(st, -60.0 + 0.5 * i));
    });
    auto gainAt = [&](float db) {
      const float u = std::clamp((db + 60.0f) * 2.0f, 0.0f, kTab - 1.001f);
      const int i = static_cast<int>(u);
      return tab[static_cast<size_t>(i)] + (tab[static_cast<size_t>(i + 1)] - tab[static_cast<size_t>(i)]) * (u - i);
    };
    const int fade = std::min(cols, 120);
    for (int age = 0; age < fade && age < ScrollHistory::kCols; ++age) {
      const float inDb = h.at(4, age);
      if (inDb <= lo) continue;
      const float g = gainAt(inDb);
      if (std::fabs(g) < 0.05f) continue;
      const float px = v1.x - 1 - static_cast<float>(age);
      dl->AddLine(ImVec2(px, yOf(inDb)), ImVec2(px, yOf(inDb + g)), theme::withAlpha(cComp, 0.75f * (1.0f - static_cast<float>(age) / fade)), 1.0f);
    }
  }
  {  // gain-reduction indicator on the display's left edge, lit while reducing
    const bool reducing = m.gr < -0.05f;
    const ImVec2 c(v0.x + cv.d(7.0f), (v0.y + v1.y) * 0.5f);
    const float s = cv.d(5.0f);
    dl->AddTriangleFilled(ImVec2(c.x - s * 0.6f, c.y - s), ImVec2(c.x - s * 0.6f, c.y + s), ImVec2(c.x + s * 0.6f, c.y), reducing ? cGain : cv.c.textFaint);
  }
  {  // legend (bottom right)
    struct L { const char* name; ImU32 col; };
    const L items[3] = {{"Input", cIn}, {"Output", cOut}, {"Gain", cGain}};
    float x = vxD + vwD - 40;
    const float y = vyD + vhD - 22;
    for (int k = 2; k >= 0; --k) {
      const char* s = i18n::tr(items[k].name);
      const float w = lg::textW(cv, nullptr, lg::kFCap, s);
      x -= w;
      lg::text(cv, nullptr, lg::kFCap, x, y, cv.c.textDim, s);
      x -= 20;
      dl->AddLine(cv.p(x + 2, y + 7), cv.p(x + 14, y + 7), items[k].col, cv.d(2.0f));
      x -= 14;
    }
  }
  if (h.frozen) lg::text(cv, app().fontBold, lg::kFCap, vxD + 20, vyD + 8, cv.c.textHi, lg::upper(i18n::tr("Frozen")).c_str());
  dl->PopClipRect();
  ImGui::SetCursorScreenPos(v0);
  ImGui::InvisibleButton("##vis", ImVec2(v1.x - v0.x, v1.y - v0.y));
  if (ImGui::IsItemClicked()) h.frozen = !h.frozen;
  if (ImGui::IsItemHovered()) a.setHint("Input and output peaks, the gain envelope   (click: freeze or run)");

  // ================================================================ Controls card
  const float cy = dy0 + dh + G, ch = kH - M - cy;
  lg::card(cv, "controls", M, cy, kW - 2 * M, ch);
  constexpr float cell = 62, sg = 8;
  const float x0 = M + Pd, xLoud = x0, xMid = xLoud + 2 * cell + sg, xEnv = xMid + 4 * cell + sg, xGate = xEnv + 3 * cell + sg;
  const float capY = cy + Pd, ky = cy + 40, kd = 40, stY = ky + kd + 34 + 4;
  for (float xd : {xMid - sg * 0.5f, xEnv - sg * 0.5f, xGate - sg * 0.5f}) dl->AddLine(cv.p(xd, cy + Pd), cv.p(xd, cy + ch - Pd), cv.c.gridSub, 1.0f);
  auto section = [&](float x, float w, const char* s) {
    const std::string u = lg::upper(i18n::tr(s));
    lg::text(cv, app().fontBold, lg::kFCap, x + (w - lg::textW(cv, app().fontBold, lg::kFCap, u.c_str())) * 0.5f, capY + 6, cv.c.textDim, u.c_str());
  };
  section(xLoud, 2 * cell, "Loudness");
  section(xEnv, 3 * cell, "Envelope");
  section(xGate, 3 * cell, "Noise gate");
  auto kc = [&](float x, int k) { return x + cell * (static_cast<float>(k) + 0.5f); };
  // ---- loudness
  lg::knob(a, t, cv, LimGain, kc(xLoud, 0), ky, kd, "Gain", cell, theme::litRole(0x8515FF));
  lg::knob(a, t, cv, LimSaturation, kc(xLoud, 1), ky, kd, "Saturation", cell, cSat);
  // ---- limit / comp page
  {
    static const char* const tabNames[2] = {"Limit", "Comp"};
    const float tw = 2 * cell + 40;
    lg::seg(a, t, cv, LimView, xMid + (4 * cell - tw) * 0.5f, capY, tw, 24, tabNames, 2, false, comp ? cComp : cLim, false, "page", lg::kFLabel);
    if (!comp) {
      lg::knob(a, t, cv, LimCeiling, kc(xMid, 0), ky, kd, "Ceiling", cell, cLim);
      lg::toggle(a, t, cv, LimSafety, xMid + cell + 8, ky + kd * 0.5f - C * 0.5f, 3 * cell - 16, C, "0.2 dB safety", cLim, false, "safety");
    } else {
      lg::knob(a, t, cv, LimCompThresh, kc(xMid, 0), ky, kd, "Threshold", cell, cComp);
      lg::knob(a, t, cv, LimCompShape, kc(xMid, 1), ky, kd, "Shape", cell, cComp);
      lg::knob(a, t, cv, LimCompRatio, kc(xMid, 2), ky, kd, "Ratio", cell, cComp);
      lg::knob(a, t, cv, LimCompKnee, kc(xMid, 3), ky + 4, 32, "Knee", cell, cComp);
    }
  }
  // ---- envelope
  const ImU32 envTint = comp ? cComp : cv.c.textHi;
  const bool wideRel = val(st, LimRange) >= 0.5f;  // K-37
  lg::knob(a, t, cv, comp ? LimCompAttack : LimAttack, kc(xEnv, 0), ky, kd, "Attack", cell, envTint);
  lg::knob(a, t, cv, comp ? (wideRel ? LimCompReleaseW : LimCompRelease) : (wideRel ? LimReleaseW : LimRelease), kc(xEnv, 1), ky, kd, "Release", cell, envTint);
  lg::knob(a, t, cv, comp ? LimCompRms : LimHold, kc(xEnv, 2), ky, kd, comp ? "RMS" : "Sustain", cell, envTint);
  if (!comp) {
    lg::valueBar(a, t, cv, LimAtkCurve, xEnv + 4, stY, cell - 8, C, "Crv", envTint);
    lg::valueBar(a, t, cv, LimRelCurve, xEnv + cell + 4, stY, cell - 8, C, "Crv", envTint);
  } else {
    lg::valueBar(a, t, cv, LimCompCurve, xEnv + 4, stY, cell - 8, C, "Crv", envTint);
    lg::toggle(a, t, cv, LimSidechain, xEnv + cell + 4, stY, 2 * cell - 8, C, "Sidechain", cComp, false, "sidechain");
  }
  // ---- noise gate
  lg::knob(a, t, cv, wideRel ? LimGateReleaseW : LimGateRelease, kc(xGate, 0), ky, kd, "Release", cell, cGate);
  lg::knob(a, t, cv, LimGateFloor, kc(xGate, 1), ky, kd, "Gain", cell, cGate);
  lg::knob(a, t, cv, LimGateThresh, kc(xGate, 2), ky, kd, "Threshold", cell, cGate);
  dusk::end(cv);
  ImGui::PopID();
}

// ======================================================================= Compressor
// Type: the four classic compressor types as one switch. A type is a setting of Knee and Character
// together (Fast release stays as it is); a knee or character set by hand shows no type lit.
const char* const kCompTypeNames[4] = {i18n::N_("Hard"), i18n::N_("Medium"), i18n::N_("Vintage"), i18n::N_("Soft")};
constexpr float kCompTypeKnee[4] = {0.0f, 6.0f, 7.0f, 15.0f};
int compType(const PluginState& st) {
  const float k = val(st, CmpKnee, 6);
  const bool vint = ival(st, CmpCharacter) == 1;
  for (int i = 0; i < 4; ++i)
    if (std::fabs(k - kCompTypeKnee[i]) < 0.01f && (i == 2) == vint) return i;
  return -1;
}
void compTypeSwitch(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, float x, float y, float w, float h) {
  const int cur = compType(st);
  const float cw = w / 4.0f;
  ImGui::PushID("comptype");
  for (int i = 0; i < 4; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i < 3 ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##ct", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur) {
      PluginState ns = st;  // Fast Release stays: with the Fast Release pill it gives the eight classic types
      ns.params[CmpKnee] = kCompTypeKnee[i];
      ns.params[CmpCharacter] = i == 2 ? 1.f : 0.f;
      setPluginState(a, t, ns, i18n::tr("compressor type"));
    }
    const bool hov = ImGui::IsItemHovered();
    if (hov)
      a.setHint(std::string(i18n::tr("Type")) + ": " + i18n::tr(kCompTypeNames[i]) +
                (val(st, CmpFastRelease) >= 0.5f ? std::string(", ") + i18n::tr("fast release") : std::string()) + "   (" +
                i18n::tr("sets Knee and Character together; Fast Release Mode stays as it is") + ")");
    dusk::segFace(cv, p0, p1, i == cur, hov, i18n::tr(kCompTypeNames[i]), 10.0f);
    ImGui::PopID();
  }
  ImGui::PopID();
}

// Dusk Grid layout (approved Option B).
// 700 x 422, every parameter reachable:
//   Top bar: Type (Hard / Medium / Vintage / Soft), Character (Clean / Vintage), Detector (Peak / RMS)
//   Top visual stage: Live scrolling Gain Reduction & Envelope History + interactive Transfer/Knee plot + IN/GR/OUT meters
//   Bottom 3 cards: DYNAMICS (Threshold, Ratio, Knee, Attack, Release),
//                   DETECTOR (Own Signal/Sidechain, Key HPF, Lookahead, Fast Release Mode),
//                   OUTPUT STAGE (Makeup, Mix, Out Gain, Output Limiter)
void editorComp(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  const dusk::Canvas cv = b2ed::begin(t, width, 700.0f, 422.0f, 38);
  const auto& C = cv.c;
  const LiveMeters m = liveMeters(a, t);
  const float outDb = dusk::tapPeakDb(t.tap(a));

  // ---- Top Header Control Strip (y=8, h=30)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) dusk::card(cv, 10, 8, 680, 30);
  if (b2ed::items(t)) {
    dusk::caption(cv, 22, 18, 34, "TYPE");
    compTypeSwitch(a, t, cv, st, 60, 12, 224, 22);
    dusk::caption(cv, 296, 18, 56, "CHARACTER");
    dusk::caption(cv, 494, 18, 56, "DETECTOR");
    static const char* kChars[2] = {"Clean", "Vintage"};
    static const char* kDets[2] = {"Peak", "RMS"};
    dusk::segSwitch(a, t, cv, CmpCharacter, 360, 12, 120, 22, kChars, 2, 10.0f);
    dusk::segSwitch(a, t, cv, CmpDetector, 584, 12, 96, 22, kDets, 2, 10.0f);
  }
  if (b2ed::inStrip()) return;

  const float thresh = val(st, CmpThreshold, -18.0f);
  const float ratio = val(st, CmpRatio, 4.0f);

  // ---- Top Visual Stage (y=46, h=172): History (384) | Transfer (180) | Levels (100)
  // Card 1: Gain Reduction & Envelope History
  dusk::card(cv, 10, 46, 384, 172, true);
  {
    char grBuf[32];
    std::snprintf(grBuf, sizeof grBuf, "GR %.1f dB", std::min(0.0f, m.gr));
    dusk::caption(cv, 20, 55, 364, "GAIN REDUCTION & ENVELOPE HISTORY", grBuf, m.gr < -0.1f ? C.hot : C.textDim);
  }
  {
    ScrollHistory& hist = history(t.key() ^ 0x434D504200000000ull);
    float lanes[3] = {m.in, outDb, m.gr};
    hist.push(0.55f, lanes, 3);
    const auto hwell = dusk::well(cv, 20, 73, 364, 135);
    const ImVec2 hp0 = hwell.first, hp1 = hwell.second;
    const float hw = hp1.x - hp0.x, hh = hp1.y - hp0.y;
    const float padX = cv.d(4.0f), padY = cv.d(6.0f);
    const float ih = hh - padY * 2.0f;
    auto yDb = [&](float db) {
      return hp1.y - padY - std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f) * ih;
    };
    auto yGr = [&](float grDb) {
      return hp0.y + padY + std::clamp(-grDb / 24.0f, 0.0f, 1.0f) * (ih * 0.68f);
    };
    for (float db : {-15.0f, -30.0f, -45.0f})
      dusk::dashedLine(cv.dl, ImVec2(hp0.x + padX, yDb(db)), ImVec2(hp1.x - padX, yDb(db)), C.gridSub, cv.d(2.0f), cv.d(4.0f));

    constexpr int kPts = 128;
    ImVec2 inPts[kPts], grPts[kPts];
    bool anySignal = false;
    for (int i = 0; i < kPts; ++i) {
      const int age = (kPts - 1 - i) * 2;
      const float inV = hist.at(0, age);
      const float grV = hist.at(2, age);
      if (inV > -100.0f || grV < -0.05f) anySignal = true;
      const float px = hp0.x + padX + (static_cast<float>(i) / static_cast<float>(kPts - 1)) * (hw - padX * 2.0f);
      inPts[i] = ImVec2(px, yDb(inV > -150.0f ? inV : -60.0f));
      grPts[i] = ImVec2(px, yGr(grV > -150.0f ? grV : 0.0f));
    }
    if (anySignal) {
      dusk::fillUnder(cv.dl, inPts, kPts, hp1.y - padY, C.textDim, 0.20f, 0.0f, hp0.y + padY);
      cv.dl->AddPolyline(inPts, kPts, C.textDim, 0, cv.d(1.2f));
      dusk::fillUnder(cv.dl, grPts, kPts, hp0.y + padY, C.hot, 0.30f, 0.05f, hp1.y - padY);
      dusk::glowPoly(cv.dl, grPts, kPts, C.hot, cv.d(1.7f), C.dark);
    } else {
      // Quiet rest guide: flat 0 dB GR line across top so the display reads clearly even at rest
      cv.dl->AddLine(ImVec2(hp0.x + padX, hp0.y + padY), ImVec2(hp1.x - padX, hp0.y + padY), theme::withAlpha(C.hot, 0.55f), cv.d(1.4f));
    }
    // Threshold dashed guide line
    const float thrY = yDb(thresh);
    dusk::dashedLine(cv.dl, ImVec2(hp0.x + padX, thrY), ImVec2(hp1.x - padX, thrY), C.mod, cv.d(4.0f), cv.d(3.0f), cv.d(1.2f));
    if (hist.frozen) {
      ImGui::PushFont(a.fontMonoBold, cv.font(9.0f));
      cv.dl->AddText(ImVec2(hp0.x + cv.d(8.0f), hp0.y + cv.d(8.0f)), C.hot, "FROZEN");
      ImGui::PopFont();
    }
    ImGui::SetCursorScreenPos(hp0);
    ImGui::InvisibleButton("##comp_hist", ImVec2(hw, hh));
    if (ImGui::IsItemClicked()) hist.frozen = !hist.frozen;
    if (ImGui::IsItemHovered()) a.setHint("Live input envelope & gain reduction history · click to freeze");
  }

  // Card 2: Transfer / Knee Curve
  dusk::card(cv, 402, 46, 180, 172);
  {
    char ratBuf[24];
    std::snprintf(ratBuf, sizeof ratBuf, "%.1f : 1", ratio);
    dusk::caption(cv, 412, 55, 160, "TRANSFER", ratBuf);
  }
  {
    const auto twell = dusk::well(cv, 412, 73, 160, 135);
    const ImVec2 tp0 = twell.first, tp1 = twell.second;
    const float tw = tp1.x - tp0.x, th = tp1.y - tp0.y;
    const float pad = cv.d(10.0f), iw = tw - pad * 2.0f, ih = th - pad * 2.0f;
    auto X = [&](double db) { return tp0.x + pad + static_cast<float>((std::clamp(db, -60.0, 0.0) + 60.0) / 60.0) * iw; };
    auto Y = [&](double db) { return tp1.y - pad - static_cast<float>((std::clamp(db, -60.0, 0.0) + 60.0) / 60.0) * ih; };
    for (double db : {-48.0, -36.0, -24.0, -12.0}) {
      dusk::dashedLine(cv.dl, ImVec2(X(db), tp0.y + pad), ImVec2(X(db), tp1.y - pad), C.gridSub, cv.d(2.0f), cv.d(3.5f));
      dusk::dashedLine(cv.dl, ImVec2(tp0.x + pad, Y(db)), ImVec2(tp1.x - pad, Y(db)), C.gridSub, cv.d(2.0f), cv.d(3.5f));
    }
    // 1:1 unity reference & threshold vertical guide
    dusk::dashedLine(cv.dl, ImVec2(X(-60.0), Y(-60.0)), ImVec2(X(0.0), Y(0.0)), C.gridLine, cv.d(3.0f), cv.d(3.0f));
    cv.dl->AddLine(ImVec2(X(thresh), tp0.y + pad), ImVec2(X(thresh), tp1.y - pad), theme::withAlpha(C.hot, 0.45f), cv.d(1.0f));

    // Real engine transfer curve via graphmodel::compGainDb
    constexpr int N = 80;
    ImVec2 pts[N + 1];
    for (int i = 0; i <= N; ++i) {
      const double inDb = -60.0 + 60.0 * static_cast<double>(i) / static_cast<double>(N);
      const double grDb = graphmodel::compGainDb(st, inDb);
      pts[i] = ImVec2(X(inDb), Y(inDb + grDb));
    }
    dusk::glowPoly(cv.dl, pts, N + 1, C.hot, cv.d(2.0f), C.dark);
    // Live input marker (or threshold knee point when silent)
    const double dotIn = m.in > -58.0f ? std::clamp(static_cast<double>(m.in), -60.0, 0.0) : static_cast<double>(thresh);
    const double dotOut = dotIn + graphmodel::compGainDb(st, dotIn);
    dusk::glowDot(cv.dl, ImVec2(X(dotIn), Y(dotOut)), cv.d(3.6f), C.hot, C.dark);

    dusk::graphDrag(a, t, "##comp_xfer", tp0, tp1, CmpThreshold, -1, "Transfer curve: drag sideways to move the threshold");
  }

  // Card 3: Levels (IN / GR / OUT vertical meters)
  dusk::card(cv, 590, 46, 100, 172);
  dusk::caption(cv, 600, 55, 80, "LEVELS");
  dusk::meterBar(cv, 602, 75, 14, 114, m.in, false, 60.0f);
  dusk::meterBar(cv, 632, 75, 16, 114, m.gr, true, 24.0f);
  dusk::meterBar(cv, 664, 75, 14, 114, outDb, false, 60.0f);
  ImGui::PushFont(a.fontMonoBold, cv.font(9.0f));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(596, 194), cv.p(622, 210), C.textFaint, "IN");
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(626, 194), cv.p(654, 210), C.hot, "GR");
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(657, 194), cv.p(685, 210), C.textFaint, "OUT");
  ImGui::PopFont();

  // ---- Bottom 3 Dusk Grid Cards (y=226, h=186): Dynamics (244) | Detector (220) | Output Stage (200)
  // Card 1: DYNAMICS
  dusk::card(cv, 10, 226, 244, 186);
  dusk::caption(cv, 20, 236, 224, "DYNAMICS");
  auto fmtRatio = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.1f : 1", v);
    return std::string(b);
  };
  dusk::knob(a, t, cv, CmpThreshold, 56, 258, 36, "Threshold", 74, C.hot, true);
  dusk::knob(a, t, cv, CmpRatio, 132, 258, 36, "Ratio", 72, C.hot, true, fmtRatio);
  dusk::knob(a, t, cv, CmpKnee, 208, 258, 36, "Knee", 68);
  dusk::valueBar(a, t, cv, CmpAttack, 20, 342, 224, 24, "Attack", C.hot);
  dusk::valueBar(a, t, cv, CmpRelease, 20, 374, 224, 24, "Release", C.hot);

  // Card 2: DETECTOR
  dusk::card(cv, 262, 226, 220, 186);
  dusk::caption(cv, 272, 236, 200, "DETECTOR");
  static const char* kSc[2] = {"Own Signal", "Sidechain"};
  dusk::segSwitch(a, t, cv, CmpSidechain, 272, 256, 200, 22, kSc, 2, 10.0f);
  dusk::knob(a, t, cv, CmpKeyHpf, 322, 290, 32, "Key HPF", 92, C.mod);
  dusk::knob(a, t, cv, CmpLookahead, 422, 290, 32, "Lookahead", 92, C.mod);
  dusk::togglePill(a, t, cv, CmpFastRelease, 272, 374, 200, 24, "Fast Release Mode", true, C.led);

  // Card 3: OUTPUT STAGE
  dusk::card(cv, 490, 226, 200, 186);
  dusk::caption(cv, 500, 236, 180, "OUTPUT STAGE");
  dusk::knob(a, t, cv, CmpMakeup, 544, 260, 34, "Makeup", 84, C.led);
  dusk::knob(a, t, cv, CmpMix, 636, 260, 34, "Mix", 84, C.hot);
  dusk::valueBar(a, t, cv, CmpOutput, 500, 342, 180, 24, "Out Gain", C.hot);
  dusk::togglePill(a, t, cv, CmpLimiter, 500, 374, 180, 24, "Output Limiter", true, C.led);

  dusk::end(cv);
}

// ======================================================================= Soft clipper
// K-401 Batch 7 Option A — Transfer Curve & Peak-Clipping Waveform Lab (800 x 530).
// Preserves all 6 real parameters (Input gain, Threshold, Ceiling, Oversampling,
// Mix, Post gain) with 100% theme::pal() / theme::litRole(theme::role::k*) colours.
double clipCurve(double x, double T, bool toFull) {
  double a = std::fabs(x), y;
  if (toFull) {
    if (a <= T) return x;
    double range = std::max(1.5e-5, 1.0 - T);
    y = T + range * (1.0 - std::exp(-(a - T) / range));
  } else {
    double k = T * 2.0 / 3.0, span = T - k;
    if (a <= k) return x;
    y = k + span * (1 - std::exp(-(a - k) / span));
  }
  return x < 0 ? -y : y;
}

void clpReadoutBar(const dusk::Canvas& cv, float x, float y, float w, float h, const char* label, const char* value, float fillFrac,
                   ImU32 accentCol) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, r, 0, 1.0f);
  const float clamped = std::clamp(fillFrac, 0.0f, 1.0f);
  if (clamped > 0.005f) {
    const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f);
    cv.dl->AddRectFilled(ImVec2(bx0, p1.y - cv.d(3.0f)), ImVec2(bx0 + std::max(1.0f, bx1 - bx0) * clamped, p1.y - cv.d(1.0f)),
                         theme::withAlpha(accentCol, 0.86f), 1.0f);
  }
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(3.0f), p0.y), ImVec2(p1.x - cv.d(3.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(9.6f));
  const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.6f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(7.0f), ly), cv.c.textDim, label);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(9.5f));
  const ImVec2 vs = ui::TextSizeExact(value);
  const float vy = theme::textTop(ImGui::GetFont(), cv.font(9.5f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p1.x - cv.d(7.0f) - vs.x, vy), accentCol, value);
  ImGui::PopFont();
  cv.dl->PopClipRect();
}

void clpCalibratedMeter(const dusk::Canvas& cv, float x, float y, float w, float h, float frac, bool reduction, ImU32 roseCol) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, cv.d(2.0f));
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, cv.d(2.0f), 0, 1.0f);
  const float pad = cv.d(1.2f);
  const float ix0 = p0.x + pad, ix1 = p1.x - pad, iy0 = p0.y + pad, iy1 = p1.y - pad;
  const float ih = std::max(1.0f, iy1 - iy0);
  const float cl = std::clamp(frac, 0.0f, 1.0f);
  if (cl <= 0.004f) return;
  const float fh = std::max(cv.d(2.0f), ih * cl);
  if (reduction) {
    cv.dl->AddRectFilledMultiColor(ImVec2(ix0, iy0), ImVec2(ix1, iy0 + fh), cv.c.danger, cv.c.danger, roseCol, roseCol);
  } else {
    const float fy0 = iy1 - fh;
    const ImU32 topCol = cl > 0.85f ? cv.c.danger : cl > 0.62f ? cv.c.hot : cv.c.meterLow;
    cv.dl->AddRectFilledMultiColor(ImVec2(ix0, fy0), ImVec2(ix1, iy1), topCol, topCol, cv.c.meterLow, cv.c.meterLow);
  }
}

void editorClipper(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 800.0f, kH = 530.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 40);
  const auto& C = cv.c;
  const ImU32 roseCol = theme::mix(theme::litRole(theme::role::kLfo[7]), C.danger, 0.28f);
  const ImU32 slipCol = theme::litRole(theme::role::kSlip);
  const LiveMeters m = liveMeters(a, t);

  const float threshDb = std::clamp(val(st, ClpThreshold, -2.144f), -42.2f, 0.0f);
  const float postDb = std::clamp(val(st, ClpPostGain, 0.0f), -60.0f, 12.0f);
  const bool toFull = ival(st, ClpCeilingMode, 1) == 1;
  const int osMode = std::clamp(ival(st, ClpOversample, 0), 0, 2);
  const float inputDb = std::clamp(val(st, ClpInput, 0.0f), 0.0f, 24.0f);
  const float mix = std::clamp(val(st, ClpMix, 1.0f), 0.0f, 1.0f);

  const double T = dsp::dbToGain(threshDb);
  const double inG = dsp::dbToGain(inputDb);
  const double postG = dsp::dbToGain(postDb);
  const int osLat = dsp::Oversampler::latency(osMode);
  const double kneeX = toFull ? T : (T * 2.0 / 3.0);
  const double kneeDb = dsp::gainToDb(std::max(1e-6, kneeX));
  const double outCeilDb = (toFull ? 0.0 : static_cast<double>(threshDb)) + static_cast<double>(postDb);
  static const char* const kOsTag[3] = {"1x", "2x", "4x"};
  static const char* const kOsShort[3] = {"Off", "2x", "4x"};

  // Deterministic drum-bus + synth transient probe run through exact ClipperFx math (stack-only).
  constexpr int kSimN = 240;
  float simPre[kSimN], simOut[kSimN];
  struct Hit {
    double t, a, d, f;
  };
  static constexpr Hit kHits[5] = {{0.11, 0.72, 0.055, 42.0},
                                   {0.30, 0.50, 0.045, 68.0},
                                   {0.48, 0.78, 0.062, 38.0},
                                   {0.67, 0.56, 0.048, 82.0},
                                   {0.84, 0.66, 0.058, 48.0}};
  for (int i = 0; i < kSimN; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(kSimN - 1);
    double s = 0.14 * std::sin(u * dsp::kTwoPi * 11.0) + 0.08 * std::sin(u * dsp::kTwoPi * 27.0 + 0.7);
    for (const auto& h : kHits) {
      if (u >= h.t) {
        const double dt = u - h.t;
        const double env = std::exp(-dt / h.d) * (1.0 - std::exp(-dt / 0.004));
        s += h.a * env * std::sin(dt * dsp::kTwoPi * h.f + 0.35);
      }
    }
    const double driven = s * inG;
    const double clipped = clipCurve(driven, T, toFull);
    const double blended = (s * (1.0 - static_cast<double>(mix)) + clipped * static_cast<double>(mix)) * postG;
    simPre[i] = static_cast<float>(driven);
    simOut[i] = static_cast<float>(blended);
  }

  // Reconcile live audio meters vs quiet preview state so all readouts & meters stay consistent.
  const float tapOutDb = dusk::tapPeakDb(t.tap(a));
  const bool liveAudio = m.in > -70.0f;
  // The meters and level read-outs show the audio passing through only; at rest they show silence
  // (the waveform panel then previews a test signal through the current settings).
  float dispInDb = -120.0f, dispOutDb = -120.0f, dispShaveDb = 0.0f;
  auto dbText = [](char* buf, size_t n, const char* fmt, float db) {  // silence reads "-inf"
    if (db <= -100.0f) std::snprintf(buf, n, "-inf");
    else std::snprintf(buf, n, fmt, static_cast<double>(db));
  };
  if (liveAudio) {
    dispInDb = m.in;
    const double liveDriven = dsp::dbToGain(m.in);
    const double liveClip = std::fabs(clipCurve(liveDriven, T, toFull));
    dispShaveDb = static_cast<float>(std::max(0.0, dsp::gainToDb(std::max(1e-6, liveDriven)) - dsp::gainToDb(std::max(1e-6, liveClip))));
    dispOutDb = m.b[0] > -110.0f ? m.b[0] : tapOutDb;
  }

  // Exact odd-harmonic DFT (H1, H3, H5, H7, H9) of a driven sine through clipCurve (stack-only).
  constexpr int kDftN = 128;
  float harmDb[5] = {0.0f, -60.0f, -60.0f, -60.0f, -60.0f};
  double thdPct = 0.0;
  {
    const double ampIn = 0.68 * inG;
    double fundMag = 1.0, hSq = 0.0;
    for (int idx = 0; idx < 5; ++idx) {
      const int k = 1 + idx * 2;
      double re = 0.0, im = 0.0;
      for (int j = 0; j < kDftN; ++j) {
        const double th = dsp::kTwoPi * static_cast<double>(j) / static_cast<double>(kDftN);
        const double x = ampIn * std::sin(th);
        const double y = x * (1.0 - static_cast<double>(mix)) + clipCurve(x, T, toFull) * static_cast<double>(mix);
        re += y * std::cos(static_cast<double>(k) * th);
        im += y * std::sin(static_cast<double>(k) * th);
      }
      const double mag = (2.0 / static_cast<double>(kDftN)) * std::hypot(re, im);
      if (idx == 0) fundMag = std::max(1e-6, mag);
      else hSq += mag * mag;
      harmDb[idx] = static_cast<float>(dsp::gainToDb(std::max(1e-6, mag / fundMag)));
    }
    thdPct = (std::sqrt(hSq) / fundMag) * 100.0;
  }

  // ---- Top Mode & Metering Bar (y=8, h=32)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) dusk::card(cv, 12, 8, 776, 32);
  if (b2ed::items(t)) {
  {
    static const char* const kCeilTop[2] = {"At Threshold", "At 0 dBFS"};
    ImGui::PushID("clp_top");
    dusk::tintSeg(a, t, cv, ClpCeilingMode, 330, 13, 164, 22, kCeilTop, 2, C.hot, 9.3f);
    dusk::tintSeg(a, t, cv, ClpOversample, 502, 13, 114, 22, kOsShort, 3, C.mod, 9.3f);
    ImGui::PopID();
  }
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 30);
  {
    char badge[36];
    std::snprintf(badge, sizeof badge, "%s OS \xC2\xB7 %d smp", kOsTag[osMode], osLat);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.2f));
    const ImVec2 bs = ui::TextSizeExact(badge);
    const float by = theme::textTop(ImGui::GetFont(), cv.font(9.2f), cv.p(0, 8).y, cv.d(32.0f));
    cv.dl->AddText(ImVec2(cv.p(752, 0).x - bs.x, by), osMode > 0 ? C.mod : C.textDim, badge);
    ImGui::PopFont();
  }
  dusk::meterBar(cv, 762, 14, 15, 20, liveAudio ? dispOutDb : tapOutDb, false, 48.0f);  // output level (the tap is mono)
  }
  if (b2ed::inStrip()) return;

  // ---- Upper Hero Visualiser Row (y=48, h=250)
  // Left Hero Card: Bipolar Exponential Soft-Knee Transfer Curve (x=12, w=276)
  dusk::card(cv, 12, 48, 276, 250, true);
  {
    const auto tw = dusk::well(cv, 20, 56, 260, 234);
    const ImVec2 p0 = tw.first, p1 = tw.second;
    const float ww = p1.x - p0.x, hh = p1.y - p0.y;
    const float padL = cv.d(28.0f), padR = cv.d(10.0f), padT = cv.d(22.0f), padB = cv.d(18.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    constexpr double kMaxX = 1.65, kMaxY = 1.30;
    auto xToPx = [&](double x) { return p0.x + padL + static_cast<float>((std::clamp(x, -kMaxX, kMaxX) + kMaxX) / (2.0 * kMaxX)) * pw; };
    auto yToPx = [&](double y) {
      return p0.y + padT + static_cast<float>(1.0 - (std::clamp(y, -kMaxY, kMaxY) + kMaxY) / (2.0 * kMaxY)) * ph;
    };
    const float cx = xToPx(0.0), cy = yToPx(0.0);

    cv.dl->PushClipRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), true);

    // Linear transparent zone shading (-kneeX .. +kneeX)
    cv.dl->AddRectFilled(ImVec2(xToPx(-kneeX), p0.y + padT), ImVec2(xToPx(kneeX), p0.y + padT + ph),
                         theme::withAlpha(C.hot, C.dark ? 0.06f : 0.09f));

    // Grid lines & axis ticks
    ImGui::PushFont(app().fontMono, cv.font(7.8f));
    for (double v : {-1.0, 0.0, 1.0}) {
      const float gx = xToPx(v), gy = yToPx(v);
      const ImU32 gc = v == 0.0 ? C.gridLine : C.gridSub;
      cv.dl->AddLine(ImVec2(gx, p0.y + padT), ImVec2(gx, p0.y + padT + ph), gc, 1.0f);
      cv.dl->AddLine(ImVec2(p0.x + padL, gy), ImVec2(p0.x + padL + pw, gy), gc, 1.0f);
    }
    auto drawYTick = [&](float y, const char* txt, ImU32 col) {
      const ImVec2 ts = ui::TextSizeExact(txt);
      cv.dl->AddText(ImVec2(p0.x + padL - cv.d(4.0f) - ts.x, y - ts.y * 0.5f), col, txt);
    };
    drawYTick(yToPx(1.0), "+0", roseCol);
    drawYTick(cy, "-\xE2\x88\x9E", C.textFaint);
    drawYTick(yToPx(-1.0), "-0", roseCol);
    auto drawXTick = [&](float x, const char* txt) {
      const ImVec2 ts = ui::TextSizeExact(txt);
      cv.dl->AddText(ImVec2(x - ts.x * 0.5f, p1.y - cv.d(13.5f)), C.textFaint, txt);
    };
    drawXTick(xToPx(-1.0), "-1.0");
    drawXTick(cx, "0");
    drawXTick(xToPx(1.0), "+1.0");
    ImGui::PopFont();

    // 0 dBFS ceiling rails & threshold vertical guides
    dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, yToPx(1.0)), ImVec2(p0.x + padL + pw, yToPx(1.0)), theme::withAlpha(roseCol, 0.72f),
                     cv.d(3.0f), cv.d(3.0f), 1.0f);
    dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, yToPx(-1.0)), ImVec2(p0.x + padL + pw, yToPx(-1.0)), theme::withAlpha(roseCol, 0.48f),
                     cv.d(3.0f), cv.d(3.0f), 1.0f);
    dusk::dashedLine(cv.dl, ImVec2(xToPx(kneeX), p0.y + padT), ImVec2(xToPx(kneeX), p0.y + padT + ph), theme::withAlpha(C.hot, 0.58f),
                     cv.d(2.0f), cv.d(3.0f), 1.0f);
    dusk::dashedLine(cv.dl, ImVec2(xToPx(-kneeX), p0.y + padT), ImVec2(xToPx(-kneeX), p0.y + padT + ph), theme::withAlpha(C.hot, 0.38f),
                     cv.d(2.0f), cv.d(3.0f), 1.0f);
    dusk::dashedLine(cv.dl, ImVec2(xToPx(-kMaxY), yToPx(-kMaxY)), ImVec2(xToPx(kMaxY), yToPx(kMaxY)), theme::withAlpha(C.textDim, 0.35f),
                     cv.d(2.5f), cv.d(2.5f), 1.0f);

    // Ghost alternate ceiling mode curve (dashed cyan) + Active curve (glowing amber)
    constexpr int kPts = 96;
    ImVec2 ghostPts[kPts + 1], mainPts[kPts + 1];
    for (int i = 0; i <= kPts; ++i) {
      const double x = -kMaxX + (2.0 * kMaxX * static_cast<double>(i)) / static_cast<double>(kPts);
      const double yAlt = (x * (1.0 - static_cast<double>(mix)) + clipCurve(x, T, !toFull) * static_cast<double>(mix)) * postG;
      const double yAct = (x * (1.0 - static_cast<double>(mix)) + clipCurve(x, T, toFull) * static_cast<double>(mix)) * postG;
      ghostPts[i] = ImVec2(xToPx(x), yToPx(yAlt));
      mainPts[i] = ImVec2(xToPx(x), yToPx(yAct));
    }
    for (int i = 0; i < kPts; i += 2)
      cv.dl->AddLine(ghostPts[i], ghostPts[i + 1], theme::withAlpha(C.mod, 0.62f), cv.d(1.2f));
    dusk::glowPoly(cv.dl, mainPts, kPts + 1, C.hot, cv.d(1.85f), C.dark);

    // Knee onset dot (amber) + live operating peak dot (coral rose)
    dusk::glowDot(cv.dl, ImVec2(xToPx(kneeX), yToPx(kneeX * postG)), cv.d(3.0f), C.hot, C.dark);
    const double liveInLin = std::min(kMaxX * 0.94, dsp::dbToGain(dispInDb));
    const double liveOutLin =
        (liveInLin * (1.0 - static_cast<double>(mix)) + clipCurve(liveInLin, T, toFull) * static_cast<double>(mix)) * postG;
    dusk::glowDot(cv.dl, ImVec2(xToPx(liveInLin), yToPx(liveOutLin)), cv.d(3.4f), roseCol, C.dark);

    // Header & lower-right ghost legend
    ImGui::PushFont(app().fontMonoBold, cv.font(8.2f));
    cv.dl->AddText(ImVec2(p0.x + cv.d(9.0f), p0.y + cv.d(6.0f)), C.textFaint, "TRANSFER CURVE");
    const char* modeHdr = toFull ? "SOFT KNEE \xC2\xB7 0 dBFS" : "SOFT KNEE \xC2\xB7 THRES";
    const ImVec2 ms = ui::TextSizeExact(modeHdr);
    cv.dl->AddText(ImVec2(p1.x - padR - ms.x, p0.y + cv.d(6.0f)), C.hot, modeHdr);
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(7.5f));
    const char* ghostLbl = toFull ? "DASH: AT THRES" : "DASH: AT 0 dBFS";
    const ImVec2 gls = ui::TextSizeExact(ghostLbl);
    cv.dl->AddText(ImVec2(p1.x - padR - gls.x, p0.y + padT + ph - cv.d(11.0f)), C.mod, ghostLbl);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    // Interactive horizontal drag in transfer plot to adjust Threshold
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##clp_xfer", ImVec2(ww, hh));
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
      const double xLin = std::clamp(std::fabs((ImGui::GetIO().MousePos.x - cx) / std::max(1.0f, pw * 0.5f)) * kMaxX, 1.0 / 128.0, 1.0);
      a.doc.setParam(t.pid(ClpThreshold), std::clamp(dsp::gainToDb(xLin), -42.2, 0.0), true);
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    if (ImGui::IsItemHovered()) a.setHint("Bipolar soft-clip transfer curve (Input -> Output) · drag to move Threshold");
  }

  // Right Hero Card: Peak-Clipping Waveform Scope + Calibrated IN / CLP / OUT Meters (x=296, w=492)
  dusk::card(cv, 296, 48, 492, 250);
  {
    const auto sw = dusk::well(cv, 304, 56, 408, 234);
    const ImVec2 sp0 = sw.first, sp1 = sw.second;
    const float ww = sp1.x - sp0.x, hh = sp1.y - sp0.y;
    const float padL = cv.d(34.0f), padR = cv.d(10.0f), padT = cv.d(22.0f), padB = cv.d(16.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    const float cy = sp0.y + padT + ph * 0.50f;
    constexpr double kMaxLin = 1.62;
    auto vToY = [&](double v) { return cy - static_cast<float>(std::clamp(v, -kMaxLin, kMaxLin) / kMaxLin) * (ph * 0.46f); };
    const float ceilYTop = vToY(1.0), ceilYBot = vToY(-1.0);
    const float thYTop = vToY(kneeX), thYBot = vToY(-kneeX);

    cv.dl->PushClipRect(ImVec2(sp0.x + 1.0f, sp0.y + 1.0f), ImVec2(sp1.x - 1.0f, sp1.y - 1.0f), true);

    // Time grid: the preview spans 240 ms; live audio shows the newest samples the scope tap holds.
    const double tapSr = std::max(8000.0, a.engine.sampleRate());
    const int liveN = static_cast<int>(std::min<double>(ScopeTap::kSize, tapSr * 0.24));
    const float spanMs = liveAudio ? static_cast<float>(liveN / tapSr * 1000.0) : 240.0f;
    ImGui::PushFont(app().fontMono, cv.font(7.8f));
    for (int k = 0; k <= 4; ++k) {
      const int ms = static_cast<int>(std::lround(spanMs * static_cast<float>(k) / 4.0f));
      const float gx = sp0.x + padL + (static_cast<float>(k) / 4.0f) * pw;
      cv.dl->AddLine(ImVec2(gx, sp0.y + padT), ImVec2(gx, sp0.y + padT + ph), C.gridSub, 1.0f);
      char lb[16];
      std::snprintf(lb, sizeof lb, "%d ms", ms);
      const ImVec2 ls = ui::TextSizeExact(lb);
      const float lx = k == 0 ? gx : k == 4 ? gx - ls.x : gx - ls.x * 0.5f;
      cv.dl->AddText(ImVec2(lx, sp1.y - cv.d(13.0f)), C.textFaint, lb);
    }
    dusk::dashedLine(cv.dl, ImVec2(sp0.x + padL, cy), ImVec2(sp0.x + padL + pw, cy), C.gridLine, cv.d(2.0f), cv.d(3.5f));

    // Shaded clipping regions between knee onset and 0 dBFS
    const ImU32 clipBand = theme::withAlpha(roseCol, C.dark ? 0.07f : 0.10f);
    cv.dl->AddRectFilled(ImVec2(sp0.x + padL, std::min(ceilYTop, thYTop)), ImVec2(sp0.x + padL + pw, std::max(ceilYTop, thYTop)), clipBand);
    cv.dl->AddRectFilled(ImVec2(sp0.x + padL, std::min(thYBot, ceilYBot)), ImVec2(sp0.x + padL + pw, std::max(thYBot, ceilYBot)), clipBand);

    // Ceiling & knee reference rails
    dusk::dashedLine(cv.dl, ImVec2(sp0.x + padL, ceilYTop), ImVec2(sp0.x + padL + pw, ceilYTop), theme::withAlpha(roseCol, 0.78f),
                     cv.d(3.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(sp0.x + padL, ceilYBot), ImVec2(sp0.x + padL + pw, ceilYBot), theme::withAlpha(roseCol, 0.52f),
                     cv.d(3.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(sp0.x + padL, thYTop), ImVec2(sp0.x + padL + pw, thYTop), theme::withAlpha(C.hot, 0.68f), cv.d(2.0f),
                     cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(sp0.x + padL, thYBot), ImVec2(sp0.x + padL + pw, thYBot), theme::withAlpha(C.hot, 0.45f), cv.d(2.0f),
                     cv.d(3.0f));

    // Left amplitude ticks
    auto drawScopeTick = [&](float y, const char* txt, ImU32 col) {
      const ImVec2 ts = ui::TextSizeExact(txt);
      cv.dl->AddText(ImVec2(sp0.x + padL - cv.d(4.0f) - ts.x, y - ts.y * 0.5f), col, txt);
    };
    drawScopeTick(ceilYTop, "0 dB", roseCol);
    char thTick[16];
    std::snprintf(thTick, sizeof thTick, "%.1f", threshDb);
    if (std::fabs(thYTop - ceilYTop) > cv.d(10.0f) && std::fabs(thYTop - cy) > cv.d(10.0f)) drawScopeTick(thYTop, thTick, C.hot);
    drawScopeTick(cy, "-\xE2\x88\x9E", C.textFaint);
    drawScopeTick(ceilYBot, "0 dB", roseCol);
    ImGui::PopFont();

    // Waveform traces: live ScopeTap + driven crest overlay when playing, exact DSP transient preview at rest
    if (liveAudio && t.tap(a)) {
      static float liveWave[ScopeTap::kSize];
      if (t.tap(a)->read(liveWave, static_cast<size_t>(liveN))) {
        ImVec2 outPts[kSimN];
        for (int i = 0; i < kSimN; ++i) {  // each point: the sample of largest size in its stretch, sign kept
          const int b0 = liveN * i / kSimN, b1 = std::max(b0 + 1, liveN * (i + 1) / kSimN);
          float pk = 0.0f;
          for (int j = b0; j < b1; ++j)
            if (std::fabs(liveWave[j]) > std::fabs(pk)) pk = liveWave[j];
          outPts[i] = ImVec2(sp0.x + padL + (static_cast<float>(i) / static_cast<float>(kSimN - 1)) * pw, vToY(pk));
        }
        dusk::glowPoly(cv.dl, outPts, kSimN, C.hot, cv.d(1.5f), C.dark);
      }
    } else {
      ImVec2 prePts[kSimN], outPts[kSimN];
      for (int i = 0; i < kSimN; ++i) {
        const float x = sp0.x + padL + (static_cast<float>(i) / static_cast<float>(kSimN - 1)) * pw;
        const float yp = vToY(simPre[i]);
        const float yo = vToY(simOut[i]);
        prePts[i] = ImVec2(x, yp);
        outPts[i] = ImVec2(x, yo);
        if (std::fabs(static_cast<double>(simPre[i])) > kneeX)
          cv.dl->AddLine(ImVec2(x, yp), ImVec2(x, yo), theme::withAlpha(roseCol, 0.58f), cv.d(1.6f));
      }
      cv.dl->AddPolyline(prePts, kSimN, theme::withAlpha(C.textDim, 0.45f), 0, cv.d(1.0f));
      dusk::glowPoly(cv.dl, outPts, kSimN, C.hot, cv.d(1.45f), C.dark);
    }

    // Header & live crest telemetry
    ImGui::PushFont(app().fontMonoBold, cv.font(8.2f));
    cv.dl->AddText(ImVec2(sp0.x + padL, sp0.y + cv.d(6.0f)), C.textFaint, liveAudio ? "OUTPUT WAVEFORM" : "PREVIEW \xC2\xB7 TEST SIGNAL THROUGH THE CLIPPER (ROSE: SHAVED)");
    char rh[48];
    char inTxt[16];
    dbText(inTxt, sizeof inTxt, "%+.1f", dispInDb);
    std::snprintf(rh, sizeof rh, "IN %s \xC2\xB7 CLIP %.1f dB", inTxt, static_cast<double>(dispShaveDb > 0.05f ? -dispShaveDb : 0.0f));
    const ImVec2 rhs = ui::TextSizeExact(rh);
    cv.dl->AddText(ImVec2(sp1.x - padR - rhs.x, sp0.y + cv.d(6.0f)), roseCol, rh);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // Calibrated Triple Vertical Meters: IN / CLP / OUT (x=722, pitch=21 px)
  {
    const float mx = 722.0f, my = 58.0f, mH = 200.0f;
    const float inFrac = std::clamp((dispInDb + 42.0f) / 48.0f, 0.0f, 1.0f);
    const float clpFrac = std::clamp(dispShaveDb / 18.0f, 0.0f, 1.0f);
    const float outFrac = std::clamp((dispOutDb + 42.0f) / 48.0f, 0.0f, 1.0f);
    clpCalibratedMeter(cv, mx, my + 14.0f, 10.0f, mH, inFrac, false, roseCol);
    clpCalibratedMeter(cv, mx + 21.0f, my + 14.0f, 10.0f, mH, clpFrac, true, roseCol);
    clpCalibratedMeter(cv, mx + 42.0f, my + 14.0f, 10.0f, mH, outFrac, false, roseCol);

    ImGui::PushFont(app().fontMonoBold, cv.font(8.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(8.0f), cv.p(mx - 4.0f, my), cv.p(mx + 14.0f, my + 12.0f), C.textFaint, "IN");
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(8.0f), cv.p(mx + 15.0f, my), cv.p(mx + 37.0f, my + 12.0f), roseCol, "CLP");
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(8.0f), cv.p(mx + 37.0f, my), cv.p(mx + 57.0f, my + 12.0f), C.led, "OUT");
    ImGui::PopFont();

    char sIn[16], sClp[16], sOut[16];
    dbText(sIn, sizeof sIn, "%+.1f", dispInDb);
    std::snprintf(sClp, sizeof sClp, "%.1f", static_cast<double>(dispShaveDb > 0.05f ? -dispShaveDb : 0.0f));
    dbText(sOut, sizeof sOut, "%.1f", dispOutDb);
    ImGui::PushFont(app().fontMono, cv.font(7.6f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(7.6f), cv.p(mx - 6.0f, my + 17.0f + mH), cv.p(mx + 16.0f, my + 29.0f + mH), C.hot, sIn);
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(7.6f), cv.p(mx + 15.0f, my + 17.0f + mH), cv.p(mx + 37.0f, my + 29.0f + mH), roseCol, sClp);
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(7.6f), cv.p(mx + 36.0f, my + 17.0f + mH), cv.p(mx + 58.0f, my + 29.0f + mH), C.led, sOut);
    ImGui::PopFont();
  }

  // ---- Lower 3 Dusk Grid Cards (y=306, h=214)
  auto fmtSignedDb = [](double v) {
    char b[20];
    std::snprintf(b, sizeof b, "%+.1f dB", v);
    return std::string(b);
  };
  auto fmtDb1 = [](double v) {
    char b[20];
    std::snprintf(b, sizeof b, "%.1f dB", v);
    return std::string(b);
  };

  // Card 1: DRIVE & KNEE STAGE (x=12, w=244)
  dusk::card(cv, 12, 306, 244, 214);
  dusk::cardStripe(cv, 12, 306, 244, C.hot);
  {
    char cap[32];
    std::snprintf(cap, sizeof cap, "%.1f dB KNEE", kneeDb);
    dusk::caption(cv, 24, 317, 220, "DRIVE & KNEE STAGE", cap, C.hot);
  }
  dusk::knob(a, t, cv, ClpInput, 74, 340, 48, "Input Gain", 96, slipCol, false, fmtSignedDb);
  dusk::knob(a, t, cv, ClpThreshold, 194, 340, 48, "Threshold", 96, C.hot, true, fmtDb1);
  dusk::rule(cv, 24, 424, 220);
  {
    char kStr[32], pStr[32];
    std::snprintf(kStr, sizeof kStr, "%.1f dB (%.2fx)", kneeDb, kneeX);
    dbText(pStr, sizeof pStr, "%+.1f dBFS", dispInDb);
    clpReadoutBar(cv, 24, 434, 220, 22, "Knee Onset", kStr, static_cast<float>((threshDb + 42.2f) / 42.2f), C.hot);
    clpReadoutBar(cv, 24, 464, 220, 22, "Driven Peak", pStr, std::clamp((dispInDb + 36.0f) / 48.0f, 0.0f, 1.0f), roseCol);
  }
  {
    const char* foot = toFull ? "Exponential approach to 0 dBFS" : "Soft knee from two thirds of the threshold";
    ImGui::PushFont(nullptr, cv.font(9.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(20, 494), cv.p(248, 510), C.textFaint, foot);
    ImGui::PopFont();
  }

  // Card 2: CEILING & OVERSAMPLING + ODD HARMONICS ANALYZER (x=264, w=272)
  dusk::card(cv, 264, 306, 272, 214);
  dusk::cardStripe(cv, 264, 306, 272, C.mod);
  {
    char cap[32];
    std::snprintf(cap, sizeof cap, "%s \xC2\xB7 %d smp", kOsTag[osMode], osLat);
    dusk::caption(cv, 276, 317, 248, "CEILING & OVERSAMPLING", cap, C.mod);
  }
  {
    ImGui::PushFont(nullptr, cv.font(9.4f));
    const float ly1 = theme::textTop(ImGui::GetFont(), cv.font(9.4f), cv.p(0, 333).y, cv.d(20.0f));
    const float ly2 = theme::textTop(ImGui::GetFont(), cv.font(9.4f), cv.p(0, 359).y, cv.d(20.0f));
    cv.dl->AddText(ImVec2(cv.p(276, 0).x, ly1), C.textDim, "Ceiling");
    cv.dl->AddText(ImVec2(cv.p(276, 0).x, ly2), C.textDim, "Oversample");
    ImGui::PopFont();
    static const char* const kCeilCard[2] = {"At Threshold", "At 0 dBFS"};
    static const char* const kOsCard[3] = {"Off (0)", "2x (15)", "4x (22)"};
    ImGui::PushID("clp_card2");
    dusk::tintSeg(a, t, cv, ClpCeilingMode, 342, 333, 182, 20, kCeilCard, 2, C.hot, 9.1f);
    dusk::tintSeg(a, t, cv, ClpOversample, 342, 359, 182, 20, kOsCard, 3, C.mod, 8.9f);
    ImGui::PopID();
  }
  // Odd-Harmonics Spectrum Well (H1..H9)
  {
    const auto hw = dusk::well(cv, 276, 387, 248, 121);
    const ImVec2 hp0 = hw.first, hp1 = hw.second;
    const float ww = hp1.x - hp0.x, hh = hp1.y - hp0.y;
    const float padL = cv.d(24.0f), padR = cv.d(10.0f), padT = cv.d(18.0f), padB = cv.d(15.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    auto dbToY = [&](float db) {
      return hp0.y + padT + (1.0f - (std::clamp(db, -60.0f, 4.0f) + 60.0f) / 64.0f) * ph;
    };
    cv.dl->PushClipRect(ImVec2(hp0.x + 1.0f, hp0.y + 1.0f), ImVec2(hp1.x - 1.0f, hp1.y - 1.0f), true);
    ImGui::PushFont(app().fontMono, cv.font(7.4f));
    for (int db : {-48, -24, 0}) {
      const float y = dbToY(static_cast<float>(db));
      dusk::dashedLine(cv.dl, ImVec2(hp0.x + padL, y), ImVec2(hp0.x + padL + pw, y), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f),
                       cv.d(3.5f));
      char lb[12];
      std::snprintf(lb, sizeof lb, "%d", db);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(hp0.x + padL - cv.d(4.0f) - ls.x, y - ls.y * 0.5f), C.textFaint, lb);
    }
    ImGui::PopFont();

    const float span = pw / 5.0f;
    const float bw = std::min(cv.d(26.0f), span * 0.48f);
    const float yBot = hp0.y + padT + ph;
    ImGui::PushFont(app().fontMonoBold, cv.font(7.8f));
    for (int idx = 0; idx < 5; ++idx) {
      const float cx = hp0.x + padL + (static_cast<float>(idx) + 0.5f) * span;
      const float yTop = dbToY(harmDb[idx]);
      const ImU32 col = idx == 0 ? C.mod : idx == 1 ? C.hot : roseCol;
      const float topClamped = std::min(yTop, yBot - cv.d(2.5f));
      cv.dl->AddRectFilled(ImVec2(cx - bw * 0.5f, topClamped), ImVec2(cx + bw * 0.5f, yBot), theme::withAlpha(col, 0.80f), cv.d(2.0f));
      cv.dl->AddRectFilled(ImVec2(cx - bw * 0.5f, topClamped), ImVec2(cx + bw * 0.5f, topClamped + cv.d(2.0f)),
                           theme::withAlpha(C.textHi, 0.72f));
      char hl[8];
      std::snprintf(hl, sizeof hl, "H%d", 1 + idx * 2);
      const ImVec2 hls = ui::TextSizeExact(hl);
      cv.dl->AddText(ImVec2(cx - hls.x * 0.5f, hp1.y - cv.d(12.5f)), idx == 0 ? C.mod : C.textDim, hl);
    }
    char hTitle[32], thdBuf[24];
    std::snprintf(hTitle, sizeof hTitle, "ODD HARMONICS \xC2\xB7 %s OS", kOsTag[osMode]);
    std::snprintf(thdBuf, sizeof thdBuf, "THD %.1f%%", thdPct);
    cv.dl->AddText(ImVec2(hp0.x + padL, hp0.y + cv.d(4.5f)), C.textFaint, hTitle);
    const ImVec2 ts = ui::TextSizeExact(thdBuf);
    cv.dl->AddText(ImVec2(hp1.x - padR - ts.x, hp0.y + cv.d(4.5f)), C.hot, thdBuf);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // Card 3: OUTPUT & BLEND (x=544, w=244)
  dusk::card(cv, 544, 306, 244, 214);
  dusk::cardStripe(cv, 544, 306, 244, C.led);
  {
    char cap[28];
    dbText(cap, sizeof cap, "%.1f dBFS", dispOutDb);
    dusk::caption(cv, 556, 317, 220, "OUTPUT & BLEND", cap, C.led);
  }
  dusk::knob(a, t, cv, ClpMix, 606, 340, 48, "Mix", 96, C.mod);
  dusk::knob(a, t, cv, ClpPostGain, 726, 340, 48, "Post Gain", 96, C.led, false, fmtSignedDb);
  dusk::rule(cv, 556, 424, 220);
  {
    char shStr[28], ceStr[28], foot[44];
    std::snprintf(shStr, sizeof shStr, "%.1f dB", static_cast<double>(dispShaveDb > 0.05f ? -dispShaveDb : 0.0f));
    std::snprintf(ceStr, sizeof ceStr, "%+.1f dBFS", outCeilDb);
    clpReadoutBar(cv, 556, 434, 220, 22, "Crest Shaved", shStr, std::clamp(dispShaveDb / 14.0f, 0.0f, 1.0f), roseCol);
    clpReadoutBar(cv, 556, 464, 220, 22, "Output Ceiling", ceStr,
                  std::clamp(static_cast<float>((outCeilDb + 36.0) / 48.0), 0.0f, 1.0f), C.led);
    if (osLat > 0) std::snprintf(foot, sizeof foot, "Dry path auto-aligned to %d smp OS", osLat);
    else std::snprintf(foot, sizeof foot, "No added latency");
    ImGui::PushFont(nullptr, cv.font(9.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(552, 494), cv.p(780, 510), C.textFaint, foot);
    ImGui::PopFont();
  }

  dusk::end(cv);
}

// ======================================================================= Multiband compressor (K-401 Batch 4 Option A)
// 980 x 626 Dusk Grid Interactive Crossover Spectrum & 3-Band Dynamics Deck preserving all 37 real parameters
// (29 active + 8 legacy compatibility standby):
//   Top bar: Butterworth / Linear FIR / LR4 Flat + Linked / Split + topology latency badge + IN/OUT meters
//   Row 1: Interactive 3-band crossover spectrum with live FFT, band curves, unity sum, draggable edges & GR pills
//          beside live scrolling 3-band GR history scope & 4 crossover edge value bars (Low, Mid Lo, Mid Hi, High)
//   Row 2: 3 colour-coded Band Cards (Low amber, Mid lime, High cyan — inline MbEnv knee curve, ON/BYP/MUTE + S solo
//          monitor macro, GR/Ratio/Gain telemetry, dual Level/GR meters, 6 dials) + Master Limiter & Output column
//   Row 3: Calm bottom Legacy Compatibility Parameters standby strip exposing all 8 legacy params with undo.
double mbStaticOutDb(double inDb, double threshDb, double ratio, double kneeHard, double gainDb) {
  const double T = dsp::dbToGain(threshDb);
  const double ratioN = ratio >= 999.0 ? 1.0 : 1.0 - 1.0 / std::max(1.0, ratio);
  const double kk = kneeHard * kneeHard * 0.995 + 0.005;
  const double x = dsp::dbToGain(inDb);
  const double lo = kk * T - 0.005, hi = 2.0 * T - lo;
  double over = 0.0;
  if (x >= hi) {
    over = x - T;
  } else if (x > lo) {
    const double c = 1.0 / ((lo - T) * 4.0), d = -2.0 * hi * c, e = c * hi * hi + T;
    over = x - (c * x * x + d * x + e);
  }
  const double g = T / std::max(1e-12, T + over * ratioN);
  return std::clamp(inDb + dsp::gainToDb(std::max(1e-6, g)) + gainDb, -60.0, 6.0);
}

bool mbToneSeg(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, const char* const* names,
               int count, ImU32 activeCol, float fontPt = 9.0f) {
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
    if (ImGui::InvisibleButton("##mbs", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = (i == cur);
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
    const ImU32 tc = (param >= MbLowState && param <= MbHighState && i == 2) ? cv.c.danger : activeCol;
    if (on) {
      dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, tc, cv.c.dark ? 0.24f : 0.16f),
                      theme::mix(P.surface900, tc, cv.c.dark ? 0.15f : 0.10f), r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(tc, cv.c.dark ? 0.68f : 0.80f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.0f), p1.y - cv.d(2.6f)), ImVec2(p1.x - cv.d(3.0f), p1.y - cv.d(1.0f)), tc, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
    }
    const char* txt = names ? names[i] : desc->choices[static_cast<size_t>(i)].c_str();
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(fontPt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fontPt), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.2f) : 0.0f)),
                      on ? tc : hov ? cv.c.text : cv.c.textDim, txt);
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(i)]);
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

bool mbToneToggle(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, const char* txt,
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
  const bool clicked = ImGui::InvisibleButton("##mbt", cv.sz(w, h));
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
  const float fsz = cv.font(9.2f);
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

bool mbEdgeField(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, const char* title,
                 ImU32 accentCol, bool dimmed, double shownOverride, bool useOverride, const std::function<std::string(double)>& fmt) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double valNow = *cur;
  const double shown = useOverride ? shownOverride : pui::shownValue(a, pid, valNow);
  ImGui::PushID(param + 200);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##mbe", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamTrack(a, pid, *desc, valNow, p0.x, p1.x - p0.x, true);
  const double disp = changed ? valNow : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const float r = cv.d(3.0f);
  const ImU32 barCol = dimmed ? theme::withAlpha(cv.c.textFaint, 0.55f) : accentCol;
  cv.dl->AddRectFilled(p0, p1, hov || act ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, act ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  if (norm > 0.002f) {
    const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f);
    cv.dl->AddRectFilled(ImVec2(bx0, p1.y - cv.d(2.6f)), ImVec2(bx0 + std::max(1.0f, bx1 - bx0) * norm, p1.y - cv.d(1.0f)),
                         theme::withAlpha(barCol, 0.85f), 1.0f);
  }
  const std::string vs = fmt(disp);
  const float fsz = cv.font(9.0f);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(2.5f), p0.y), ImVec2(p1.x - cv.d(2.5f), p1.y), true);
  ImGui::PushFont(nullptr, fsz);
  const float ly = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - cv.d(1.5f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(5.0f), ly), dimmed ? cv.c.textFaint : cv.c.textDim, title);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, fsz);
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  const float vy = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - cv.d(1.5f));
  cv.dl->AddText(ImVec2(p1.x - cv.d(5.0f) - vsz.x, vy), act ? cv.c.textHi : dimmed ? cv.c.textFaint : accentCol, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

bool mbLegacyField(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, const char* title,
                   const std::function<std::string(double)>& fmt) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double valNow = *cur;
  const double shown = pui::shownValue(a, pid, valNow);
  ImGui::PushID(param + 400);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##mbl", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamTrack(a, pid, *desc, valNow, p0.x, p1.x - p0.x, true);
  const double disp = changed ? valNow : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, hov || act ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.24f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, act ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  if (norm > 0.002f) {
    const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f);
    cv.dl->AddRectFilled(ImVec2(bx0, p1.y - cv.d(2.6f)), ImVec2(bx0 + std::max(1.0f, bx1 - bx0) * norm, p1.y - cv.d(1.0f)),
                         theme::withAlpha(act ? cv.c.hot : cv.c.textFaint, 0.65f), 1.0f);
  }
  const std::string vs = fmt(disp);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(3.0f), p0.y), ImVec2(p1.x - cv.d(3.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(9.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), p0.y + cv.d(3.5f)), hov || act ? cv.c.textDim : cv.c.textFaint, title);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), p0.y + cv.d(16.5f)), act ? cv.c.textHi : hov ? cv.c.text : cv.c.textDim, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

void mbBandMeter(const dusk::Canvas& cv, float x, float y, float w, float h, float db, ImU32 col, bool reduction, float rangeDb) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, cv.d(2.0f));
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, cv.d(2.0f), 0, 1.0f);
  const float pad = cv.d(1.2f);
  const float ix0 = p0.x + pad, ix1 = p1.x - pad, iy0 = p0.y + pad, iy1 = p1.y - pad;
  const float ih = std::max(1.0f, iy1 - iy0);
  if (reduction) {
    const float frac = std::clamp(-db / rangeDb, 0.0f, 1.0f);
    if (frac > 0.004f) {
      const float fh = std::max(cv.d(2.0f), ih * frac);
      cv.dl->AddRectFilledMultiColor(ImVec2(ix0, iy0), ImVec2(ix1, iy0 + fh), col, col, theme::withAlpha(col, 0.72f), theme::withAlpha(col, 0.72f));
    }
  } else {
    const float frac = std::clamp((db + rangeDb) / rangeDb, 0.0f, 1.0f);
    if (frac > 0.004f) {
      const float fh = std::max(cv.d(2.0f), ih * frac);
      const float fy0 = iy1 - fh;
      const ImU32 topCol = db > -1.0f ? cv.c.danger : db > -10.0f ? cv.c.hot : cv.c.meterLow;
      cv.dl->AddRectFilledMultiColor(ImVec2(ix0, fy0), ImVec2(ix1, iy1), topCol, topCol, cv.c.meterLow, cv.c.meterLow);
    }
  }
}

void editorMultiband(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 980.0f, kH = 602.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 36);
  const auto& C = cv.c;
  const LiveMeters m = liveMeters(a, t);
  const ImU32 colRose = theme::mix(C.danger, theme::litRole(theme::role::kMute), 0.30f);
  const ImU32 bandCol[3] = {C.hot, C.led, C.mod};

  static constexpr int kBandState[3] = {MbLowState, MbMidState, MbHighState};
  static constexpr int kBandThresh[3] = {MbLowThresh, MbMidThresh, MbHighThresh};
  static constexpr int kBandRatio[3] = {MbLowRatio, MbMidRatio, MbHighRatio};
  static constexpr int kBandHard[3] = {MbLowHard, MbMidHard, MbHighHard};
  static constexpr int kBandAtk[3] = {MbLowAtk, MbMidAtk, MbHighAtk};
  static constexpr int kBandRel[3] = {MbLowRel, MbMidRel, MbHighRel};
  static constexpr int kBandGain[3] = {MbLowGain, MbMidGain, MbHighGain};

  const double mbSr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 44100.0;
  const int ft = std::clamp(ival(st, MbFilterType, 0), 0, 2);
  const bool indep = ival(st, MbEdgeMode, 0) == 1;
  const bool limOn = val(st, MbLimiter, 0.0f) >= 0.5f;
  const double eL = std::clamp(static_cast<double>(val(st, MbLowXover, 300.3f)), 20.0, 20000.0);
  const double eH = std::clamp(static_cast<double>(val(st, MbHighXover, 9236.7f)), 20.0, 20000.0);
  const double eML = indep ? std::clamp(static_cast<double>(val(st, MbMidLowEdge, 300.3f)), 20.0, 20000.0) : eL;
  const double eMH = indep ? std::clamp(static_cast<double>(val(st, MbMidHighEdge, 9236.7f)), 20.0, 20000.0) : eH;
  const int latencySmp = (ft == 1) ? 52 : 0;

  auto fmtHz = [](double hz) {
    char b[24];
    if (hz >= 9995.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
    else if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.2f kHz", hz / 1000.0);
    else std::snprintf(b, sizeof b, "%.0f Hz", hz);
    return std::string(b);
  };
  auto fmtHzShort = [](double hz) {
    char b[20];
    if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
    else std::snprintf(b, sizeof b, "%.0f Hz", hz);
    return std::string(b);
  };
  auto fmtRatio = [](double r) {
    char b[20];
    if (r >= 999.0) std::snprintf(b, sizeof b, "inf:1");
    else if (r >= 100.0) std::snprintf(b, sizeof b, "%.0f:1", r);
    else std::snprintf(b, sizeof b, "%.1f:1", r);
    return std::string(b);
  };
  auto fmtPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
    return std::string(b);
  };
  auto fmtMs = [](double sec) {
    char b[24];
    if (sec >= 0.9995) std::snprintf(b, sizeof b, "%.2f s", sec);
    else if (sec >= 0.1) std::snprintf(b, sizeof b, "%.0f ms", sec * 1000.0);
    else std::snprintf(b, sizeof b, "%.1f ms", sec * 1000.0);
    return std::string(b);
  };
  auto fmtSignedDb = [](double d) {
    char b[24];
    if (std::fabs(d) < 0.05) std::snprintf(b, sizeof b, "0.0 dB");
    else std::snprintf(b, sizeof b, "%+.1f dB", d);
    return std::string(b);
  };
  auto fmtThreshDb = [](double d) {
    char b[24];
    std::snprintf(b, sizeof b, "%.1f dB", d);
    return std::string(b);
  };
  auto fmtSpeed = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.2fx", v);
    return std::string(b);
  };
  auto fmtKneeDb = [](double d) {
    char b[16];
    std::snprintf(b, sizeof b, "%.1f dB", d);
    return std::string(b);
  };

  // Live spectrum shared by crossover display and per-band level meters
  constexpr int kSpecN = 96;
  float spec[kSpecN];
  if (!b2ed::inStrip()) pui::spectrum(t.tap(a), t.key(), kSpecN, spec, mbSr);  // (the editor's own pass: once a frame)
  else std::fill(spec, spec + kSpecN, -120.0f);
  const float inPeakDb = std::max(m.in, dusk::tapPeakDb(t.inputTap(a)));
  const float outPeakDb = std::max(m.b[3], dusk::tapPeakDb(t.tap(a)));

  // ---- Top Topology & Edge Control Strip (y=8, h=30)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) {
    dusk::card(cv, 12, 8, 956, 30);
    dusk::caption(cv, 22, 18, 330, "3-BAND DYNAMICS");
  }
  static const char* const kFtNames[3] = {"Butterworth", "Linear FIR", "LR4 Flat"};
  static const char* const kEmNames[2] = {"Linked", "Split"};
  if (b2ed::items(t)) {
  mbToneSeg(a, t, cv, MbFilterType, 360, 12, 246, 22, kFtNames, 3, C.hot, 9.0f);
  mbToneSeg(a, t, cv, MbEdgeMode, 616, 12, 108, 22, kEmNames, 2, C.led, 9.0f);
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 40);
  {
    static const char* const kTopShort[3] = {"IIR", "FIR", "LR4"};
    char topBadge[64];
    std::snprintf(topBadge, sizeof topBadge, "%s \xC2\xB7 %d smp \xC2\xB7 %s", kTopShort[ft], latencySmp, limOn ? "LIM ON" : "LIM OFF");
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const ImVec2 ts = ui::TextSizeExact(topBadge);
    cv.dl->AddText(ImVec2(cv.p(936.0f, 18.0f).x - ts.x, cv.p(0, 18.0f).y), limOn ? colRose : C.textDim, topBadge);
    ImGui::PopFont();
  }
  dusk::meterBar(cv, 944, 13, 6, 20, inPeakDb, false, 48.0f);
  dusk::meterBar(cv, 953, 13, 6, 20, outPeakDb, false, 48.0f);
  }
  if (b2ed::inStrip()) return;

  // ---- Row 1: Crossover Spectrum (x=12, w=666, h=182) + 3-Band GR History & Edges (x=686, w=282, h=182)
  dusk::card(cv, 12, 44, 666, 182, true);
  {
    const auto spWell = dusk::well(cv, 22, 54, 646, 162);
    const ImVec2 vp0 = spWell.first, vp1 = spWell.second;
    const float vw = vp1.x - vp0.x, vh = vp1.y - vp0.y;
    const float padL = cv.d(28.0f), padR = cv.d(10.0f), padT = cv.d(18.0f), padB = cv.d(16.0f);
    const float pw = vw - padL - padR, ph = vh - padT - padB;
    const double fMin = 20.0, fMax = 20000.0;
    const double logSpan = std::log10(fMax / fMin);
    auto fToX = [&](double hz) {
      return vp0.x + padL + static_cast<float>(std::clamp(std::log10(std::max(hz, fMin) / fMin) / logSpan, 0.0, 1.0)) * pw;
    };
    const float y0db = vp0.y + padT + ph * 0.34f;
    auto dbToY = [&](double db) {
      return std::clamp(y0db - static_cast<float>(db) * (ph * 0.64f / 24.0f), vp0.y + padT + 1.0f, vp0.y + padT + ph - 1.0f);
    };

    const float xL = fToX(eL), xH = fToX(eH);
    const float xLoClamped = std::min(xL, xH), xHiClamped = std::max(xL, xH);

    cv.dl->PushClipRect(ImVec2(vp0.x + 1.0f, vp0.y + 1.0f), ImVec2(vp1.x - 1.0f, vp1.y - 1.0f), true);
    // Subtle shaded band regions
    const float zAlpha = C.dark ? 0.055f : 0.07f;
    cv.dl->AddRectFilled(ImVec2(vp0.x + padL, vp0.y + padT), ImVec2(xLoClamped, vp0.y + padT + ph), theme::withAlpha(bandCol[0], zAlpha));
    cv.dl->AddRectFilled(ImVec2(xLoClamped, vp0.y + padT), ImVec2(xHiClamped, vp0.y + padT + ph), theme::withAlpha(bandCol[1], zAlpha));
    cv.dl->AddRectFilled(ImVec2(xHiClamped, vp0.y + padT), ImVec2(vp0.x + padL + pw, vp0.y + padT + ph), theme::withAlpha(bandCol[2], zAlpha));

    // Frequency & dB grid
    const double gFreqs[6] = {50.0, 100.0, 250.0, 1000.0, 4000.0, 10000.0};
    const char* gFreqLbl[6] = {"50", "100", "250", "1k", "4k", "10k"};
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int k = 0; k < 6; ++k) {
      const float gx = fToX(gFreqs[k]);
      dusk::dashedLine(cv.dl, ImVec2(gx, vp0.y + padT), ImVec2(gx, vp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
      const ImVec2 ts = ui::TextSizeExact(gFreqLbl[k]);
      cv.dl->AddText(ImVec2(gx - ts.x * 0.5f, vp1.y - cv.d(12.0f)), C.textFaint, gFreqLbl[k]);
    }
    const double gDbs[4] = {12.0, 0.0, -12.0, -24.0};
    const char* gDbLbl[4] = {"+12", "0", "-12", "-24"};
    for (int k = 0; k < 4; ++k) {
      const float gy = dbToY(gDbs[k]);
      dusk::dashedLine(cv.dl, ImVec2(vp0.x + padL, gy), ImVec2(vp0.x + padL + pw, gy), gDbs[k] == 0.0 ? C.gridLine : C.gridSub, cv.d(2.0f),
                       cv.d(3.0f));
      const ImVec2 ts = ui::TextSizeExact(gDbLbl[k]);
      cv.dl->AddText(ImVec2(vp0.x + padL - cv.d(4.0f) - ts.x, gy - ts.y * 0.5f), C.textFaint, gDbLbl[k]);
    }
    ImGui::PopFont();

    // Live FFT spectrum silhouette
    {
      ImVec2 specPts[kSpecN];
      bool anySpec = false;
      for (int k = 0; k < kSpecN; ++k) {
        const float px = vp0.x + padL + (static_cast<float>(k) / static_cast<float>(kSpecN - 1)) * pw;
        const float norm = std::clamp((spec[k] + 84.0f) / 84.0f, 0.0f, 1.0f);
        if (norm > 0.02f) anySpec = true;
        specPts[k] = ImVec2(px, vp0.y + padT + ph - norm * ph * 0.92f);
      }
      if (anySpec) {
        dusk::fillUnder(cv.dl, specPts, kSpecN, vp0.y + padT + ph, C.textDim, 0.16f, 0.02f, vp0.y + padT);
        cv.dl->AddPolyline(specPts, kSpecN, theme::withAlpha(C.textDim, 0.34f), 0, cv.d(1.0f));
      }
    }

    // Engine-exact band responses cached via livegraph::memo
    constexpr int kRespN = 96;
    struct BandResp {
      double hz[kRespN], g[3][kRespN];
    };
    const BandResp& br = livegraph::memo<BandResp>(t.key(), 0x4D424E45).get(livegraph::Hasher().floats(st.params).d(mbSr).value(), [&](BandResp& o) {
      for (int i = 0; i < kRespN; ++i) o.hz[i] = fMin * std::pow(fMax / fMin, static_cast<double>(i) / static_cast<double>(kRespN - 1));
      graphmodel::multibandBandResponses(st, mbSr, o.hz, kRespN, o.g[0], o.g[1], o.g[2]);
    });

    ImVec2 bPts[3][kRespN], sumPts[kRespN];
    for (int i = 0; i < kRespN; ++i) {
      const float px = fToX(br.hz[i]);
      double sumLin = 0.0;
      for (int b = 0; b < 3; ++b) {
        const int stv = std::clamp(ival(st, kBandState[b], 0), 0, 2);
        const double bGain = val(st, kBandGain[b], 0.0f);
        const double bGr = (stv == 0) ? static_cast<double>(m.b[b]) : 0.0;
        const double netDb = bGain + bGr;
        const double mag = br.g[b][i];
        if (stv != 2) sumLin += mag * dsp::dbToGain(netDb);
        const double plotDb = stv == 2 ? -28.0 : std::clamp(dsp::gainToDb(std::max(1e-4, mag)) + netDb, -28.0, 12.0);
        bPts[b][i] = ImVec2(px, dbToY(plotDb));
      }
      sumPts[i] = ImVec2(px, dbToY(std::clamp(dsp::gainToDb(std::max(1e-4, sumLin)), -28.0, 12.0)));
    }
    for (int b = 0; b < 3; ++b) {
      const bool muted = ival(st, kBandState[b], 0) == 2;
      if (!muted) {
        dusk::fillUnder(cv.dl, bPts[b], kRespN, vp0.y + padT + ph, bandCol[b], C.dark ? 0.16f : 0.12f, 0.0f, vp0.y + padT);
        dusk::glowPoly(cv.dl, bPts[b], kRespN, bandCol[b], cv.d(1.55f), C.dark);
      } else {
        cv.dl->AddPolyline(bPts[b], kRespN, theme::withAlpha(bandCol[b], 0.25f), 0, cv.d(1.0f));
      }
    }
    // Dashed summed response trace
    for (int i = 0; i + 1 < kRespN; i += 2) cv.dl->AddLine(sumPts[i], sumPts[i + 1], theme::withAlpha(C.textHi, 0.72f), cv.d(1.15f));

    // Draggable crossover vertical handles + frequency pill flags
    auto drawHandle = [&](double hz, ImU32 col, bool dashed, bool showFlag) {
      const float hx = fToX(hz);
      if (dashed)
        dusk::dashedLine(cv.dl, ImVec2(hx, vp0.y + padT), ImVec2(hx, vp0.y + padT + ph), theme::withAlpha(col, 0.65f), cv.d(3.0f), cv.d(2.5f),
                         cv.d(1.1f));
      else
        cv.dl->AddLine(ImVec2(hx, vp0.y + padT), ImVec2(hx, vp0.y + padT + ph), theme::withAlpha(C.textHi, 0.42f), cv.d(1.1f));
      dusk::glowDot(cv.dl, ImVec2(hx, y0db), cv.d(dashed ? 2.8f : 3.6f), col, C.dark);
      if (showFlag) {
        const std::string flbl = fmtHzShort(hz);
        ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
        const ImVec2 ts = ui::TextSizeExact(flbl.c_str());
        const float fw = std::max(cv.d(42.0f), ts.x + cv.d(10.0f)), fh = cv.d(14.0f);
        const float fx = std::clamp(hx - fw * 0.5f, vp0.x + padL + cv.d(2.0f), vp0.x + padL + pw - fw - cv.d(2.0f));
        const float fy = vp0.y + padT + ph - fh - cv.d(4.0f);
        cv.dl->AddRectFilled(ImVec2(fx, fy), ImVec2(fx + fw, fy + fh), theme::withAlpha(C.fieldBg, 0.92f), cv.d(3.0f));
        cv.dl->AddRect(ImVec2(fx, fy), ImVec2(fx + fw, fy + fh), theme::withAlpha(col, C.dark ? 0.72f : 0.85f), cv.d(3.0f), 0, 1.0f);
        theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), ImVec2(fx, fy), ImVec2(fx + fw, fy + fh), col, flbl.c_str());
        ImGui::PopFont();
      }
    };
    if (indep) {
      drawHandle(eML, bandCol[1], true, false);
      drawHandle(eMH, bandCol[1], true, false);
    }
    drawHandle(eL, bandCol[0], false, true);
    drawHandle(eH, bandCol[2], false, true);

    // Non-overlapping band GR pills near top of each spectral zone
    {
      static const char* const kBShort[3] = {"LOW", "MID", "HIGH"};
      const float pillW = cv.d(84.0f), pillH = cv.d(15.0f), pillY = vp0.y + padT + cv.d(4.0f);
      float cx[3] = {(vp0.x + padL + xLoClamped) * 0.5f, (xLoClamped + xHiClamped) * 0.5f, (xHiClamped + vp0.x + padL + pw) * 0.5f};
      const float minGap = pillW + cv.d(6.0f);
      cx[0] = std::clamp(cx[0], vp0.x + padL + pillW * 0.5f + cv.d(2.0f), vp0.x + padL + pw - minGap * 2.0f - pillW * 0.5f);
      cx[2] = std::clamp(cx[2], vp0.x + padL + minGap * 2.0f + pillW * 0.5f, vp0.x + padL + pw - pillW * 0.5f - cv.d(2.0f));
      cx[1] = std::clamp(cx[1], cx[0] + minGap, cx[2] - minGap);
      ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
      for (int b = 0; b < 3; ++b) {
        const int stv = std::clamp(ival(st, kBandState[b], 0), 0, 2);
        char pbuf[28];
        if (stv == 2) std::snprintf(pbuf, sizeof pbuf, "%s MUTE", kBShort[b]);
        else if (stv == 1) std::snprintf(pbuf, sizeof pbuf, "%s BYP", kBShort[b]);
        else std::snprintf(pbuf, sizeof pbuf, "%s %.1f dB", kBShort[b], std::min(0.0f, m.b[b]));
        const ImVec2 p0(cx[b] - pillW * 0.5f, pillY), p1(cx[b] + pillW * 0.5f, pillY + pillH);
        const ImU32 pc = stv == 2 ? C.textFaint : bandCol[b];
        cv.dl->AddRectFilled(p0, p1, theme::withAlpha(C.fieldBg, C.dark ? 0.86f : 0.92f), cv.d(3.0f));
        cv.dl->AddRect(p0, p1, theme::withAlpha(pc, C.dark ? 0.55f : 0.78f), cv.d(3.0f), 0, 1.0f);
        theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), p0, p1, pc, pbuf);
      }
      ImGui::PopFont();
    }

    // Spectrum header caption
    static const char* const kSpecTitles[3] = {"BUTTERWORTH 24 dB/OCT CROSSOVER SPECTRUM",
                                               "LINEAR-PHASE 105-TAP FIR CROSSOVER SPECTRUM",
                                               "LINKWITZ-RILEY 24 dB/OCT CROSSOVER SPECTRUM \xC2\xB7 FLAT SUM"};
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(vp0.x + cv.d(7.0f), vp0.y + cv.d(4.0f)), C.textFaint, kSpecTitles[ft]);
    ImGui::PopFont();
    {
      char sRight[48];
      std::snprintf(sRight, sizeof sRight, "EDGES %s \xC2\xB7 %d smp", indep ? "SPLIT" : "LINKED", latencySmp);
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const ImVec2 ts = ui::TextSizeExact(sRight);
      cv.dl->AddText(ImVec2(vp1.x - cv.d(7.0f) - ts.x, vp0.y + cv.d(4.0f)), indep ? C.hot : C.led, sRight);
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();

    // Interactive crossover handle drag
    ImGui::SetCursorScreenPos(vp0);
    ImGui::InvisibleButton("##mb_spec", ImVec2(vw, vh));
    {
      static int dragEdge = -1;
      const ImGuiIO& io = ImGui::GetIO();
      const int edgeParams[4] = {MbLowXover, MbMidLowEdge, MbMidHighEdge, MbHighXover};
      const double edges[4] = {eL, eML, eMH, eH};
      if (ImGui::IsItemActivated()) {
        dragEdge = 0;
        for (int k = 1; k < 4; ++k)
          if (std::fabs(io.MousePos.x - fToX(edges[k])) < std::fabs(io.MousePos.x - fToX(edges[dragEdge]))) dragEdge = k;
        if (!indep) dragEdge = dragEdge <= 1 ? 0 : 3;
      }
      if (ImGui::IsItemActive() && dragEdge >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
        const float u = std::clamp((io.MousePos.x - (vp0.x + padL)) / std::max(1.0f, pw), 0.0f, 1.0f);
        const double hz = fMin * std::pow(fMax / fMin, static_cast<double>(u));
        a.doc.setParam(t.pid(edgeParams[dragEdge]), hz, true);
      }
      if (ImGui::IsItemDeactivated()) a.doc.endGesture(), dragEdge = -1;
      if (ImGui::IsItemHovered()) a.setHint("3-band crossover spectrum · drag near a split handle to move its crossover frequency");
    }
  }

  // Right Upper Card: 3-BAND GR HISTORY + 4 Crossover Edge Fields (x=686, w=282, h=182)
  dusk::card(cv, 686, 44, 282, 182);
  {
    ScrollHistory& hist = history(t.key() ^ 0x4D42475200000000ull);
    float lanes[3] = {std::min(0.0f, m.b[0]), std::min(0.0f, m.b[1]), std::min(0.0f, m.b[2])};
    hist.push(0.55f, lanes, 3);

    const auto grWell = dusk::well(cv, 696, 54, 262, 108);
    const ImVec2 hp0 = grWell.first, hp1 = grWell.second;
    const float hw = hp1.x - hp0.x, hh = hp1.y - hp0.y;
    const float padL = cv.d(24.0f), padR = cv.d(8.0f), padT = cv.d(17.0f), padB = cv.d(14.0f);
    const float pw = hw - padL - padR, ph = hh - padT - padB;
    auto yGr = [&](float db) { return hp0.y + padT + std::clamp(-db / 12.0f, 0.0f, 1.0f) * ph; };

    cv.dl->PushClipRect(ImVec2(hp0.x + 1.0f, hp0.y + 1.0f), ImVec2(hp1.x - 1.0f, hp1.y - 1.0f), true);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int db : {0, -4, -8, -12}) {
      const float gy = yGr(static_cast<float>(db));
      dusk::dashedLine(cv.dl, ImVec2(hp0.x + padL, gy), ImVec2(hp0.x + padL + pw, gy), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char b[8];
      std::snprintf(b, sizeof b, "%d", db);
      const ImVec2 ts = ui::TextSizeExact(b);
      cv.dl->AddText(ImVec2(hp0.x + padL - cv.d(4.0f) - ts.x, gy - ts.y * 0.5f), C.textFaint, b);
    }
    ImGui::PopFont();

    constexpr int kPts = 88;
    ImVec2 traces[3][kPts];
    bool anyGr = false;
    for (int i = 0; i < kPts; ++i) {
      const int age = (kPts - 1 - i) * 2;
      const float px = hp0.x + padL + (static_cast<float>(i) / static_cast<float>(kPts - 1)) * pw;
      for (int b = 0; b < 3; ++b) {
        const float v = hist.at(b, age);
        const float grVal = (v > -150.0f) ? std::min(0.0f, v) : 0.0f;
        if (grVal < -0.05f) anyGr = true;
        traces[b][i] = ImVec2(px, yGr(grVal));
      }
    }
    for (int b = 0; b < 3; ++b) {
      if (anyGr)
        cv.dl->AddPolyline(traces[b], kPts, theme::withAlpha(bandCol[b], 0.92f), 0, cv.d(1.45f));
      else
        cv.dl->AddLine(ImVec2(hp0.x + padL, yGr(0.0f) + cv.d(static_cast<float>(b) * 0.6f)),
                       ImVec2(hp0.x + padL + pw, yGr(0.0f) + cv.d(static_cast<float>(b) * 0.6f)), theme::withAlpha(bandCol[b], 0.55f), cv.d(1.2f));
    }

    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(hp0.x + cv.d(7.0f), hp0.y + cv.d(4.0f)), C.textFaint, hist.frozen ? "3-BAND GR (FROZEN)" : "3-BAND GR HISTORY (dB)");
    ImGui::PopFont();
    {
      char bL[20], bM[20], bH[20];
      std::snprintf(bL, sizeof bL, "LOW %.1f", std::min(0.0f, m.b[0]));
      std::snprintf(bM, sizeof bM, "MID %.1f", std::min(0.0f, m.b[1]));
      std::snprintf(bH, sizeof bH, "HIGH %.1f", std::min(0.0f, m.b[2]));
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const ImVec2 limTs = ui::TextSizeExact(limOn ? "LIM ON" : "LIM OFF");
      cv.dl->AddText(ImVec2(hp1.x - cv.d(7.0f) - limTs.x, hp0.y + cv.d(4.0f)), limOn ? colRose : C.textFaint, limOn ? "LIM ON" : "LIM OFF");
      cv.dl->AddText(ImVec2(hp0.x + padL, hp1.y - cv.d(11.5f)), bandCol[0], bL);
      const ImVec2 ms = ui::TextSizeExact(bM);
      cv.dl->AddText(ImVec2(hp0.x + padL + (pw - ms.x) * 0.5f, hp1.y - cv.d(11.5f)), bandCol[1], bM);
      const ImVec2 hs = ui::TextSizeExact(bH);
      cv.dl->AddText(ImVec2(hp1.x - cv.d(7.0f) - hs.x, hp1.y - cv.d(11.5f)), bandCol[2], bH);
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(hp0);
    ImGui::InvisibleButton("##mb_grhist", ImVec2(hw, hh));
    if (ImGui::IsItemClicked()) hist.frozen = !hist.frozen;
    if (ImGui::IsItemHovered()) a.setHint("Live 3-band gain reduction history · click to freeze");

    // All 4 real crossover edge fields (Low Edge, Mid Lo, Mid Hi, High Edge)
    mbEdgeField(a, t, cv, MbLowXover, 696, 170, 128, 20, "Low Edge", bandCol[0], false, eL, false, fmtHz);
    if (mbEdgeField(a, t, cv, MbMidLowEdge, 830, 170, 128, 20, "Mid Lo", bandCol[1], !indep, eL, !indep, fmtHz) && !indep)
      a.doc.setParam(t.pid(MbEdgeMode), 1.0, false);
    if (mbEdgeField(a, t, cv, MbMidHighEdge, 696, 196, 128, 20, "Mid Hi", bandCol[1], !indep, eH, !indep, fmtHz) && !indep)
      a.doc.setParam(t.pid(MbEdgeMode), 1.0, false);
    mbEdgeField(a, t, cv, MbHighXover, 830, 196, 128, 20, "High Edge", bandCol[2], false, eH, false, fmtHz);
  }

  // ---- Row 2: 3 Colour-Coded Band Cards (w=266 each) + Master Column (x=834, w=134) -> y=234..520, h=286
  static const char* const kBandNames[3] = {"LOW BAND", "MID BAND", "HIGH BAND"};
  static const char* const kStateLbls[3] = {"ON", "BYP", "MUTE"};
  static std::map<uint64_t, std::array<int, 3>> soloSaved;
  const float bx[3] = {12.0f, 286.0f, 560.0f};
  const int curStates[3] = {std::clamp(ival(st, MbLowState, 0), 0, 2), std::clamp(ival(st, MbMidState, 0), 0, 2),
                            std::clamp(ival(st, MbHighState, 0), 0, 2)};

  for (int b = 0; b < 3; ++b) {
    const float x = bx[b];
    const ImU32 bc = bandCol[b];
    const int stv = curStates[b];
    const bool muted = (stv == 2);
    const bool soloed = (curStates[b] != 2 && curStates[(b + 1) % 3] == 2 && curStates[(b + 2) % 3] == 2);
    const ImU32 dialCol = muted ? theme::mix(C.textFaint, bc, 0.35f) : bc;

    dusk::card(cv, x, 234, 266, 286);
    dusk::cardStripe(cv, x, 234, 266, dialCol);

    // Header: Band title + frequency range + ON/BYP/MUTE + Solo S macro
    ImGui::PushFont(app().fontBold, cv.font(10.8f));
    cv.dl->AddText(cv.p(x + 12.0f, 243.0f), dialCol, kBandNames[b]);
    ImGui::PopFont();
    {
      char rng[40];
      if (b == 0) std::snprintf(rng, sizeof rng, "20 - %s", fmtHzShort(eL).c_str());
      else if (b == 1) std::snprintf(rng, sizeof rng, "%s - %s", fmtHzShort(eML).c_str(), fmtHzShort(eMH).c_str());
      else std::snprintf(rng, sizeof rng, "%s - 20 kHz", fmtHzShort(eH).c_str());
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      cv.dl->AddText(cv.p(x + 12.0f, 259.0f), C.textFaint, rng);
      ImGui::PopFont();
    }
    mbToneSeg(a, t, cv, kBandState[b], x + 118.0f, 242.0f, 110.0f, 19.0f, kStateLbls, 3, bc, 8.2f);
    {
      // Pure UI Solo monitor button operating strictly on MbLowState / MbMidState / MbHighState via setPluginState
      const ImVec2 sp0 = cv.p(x + 232.0f, 242.0f), sp1 = cv.p(x + 254.0f, 261.0f);
      ImGui::PushID(800 + b);
      ImGui::SetCursorScreenPos(sp0);
      const bool sClick = ImGui::InvisibleButton("##mbsolo", ImVec2(sp1.x - sp0.x, sp1.y - sp0.y));
      const bool sHov = ImGui::IsItemHovered();
      if (sClick) {
        PluginState ns = st;
        if (soloed) {
          auto it = soloSaved.find(t.key());
          for (int k = 0; k < 3; ++k) ns.params[static_cast<size_t>(kBandState[k])] = static_cast<float>(it != soloSaved.end() ? it->second[static_cast<size_t>(k)] : 0);
          soloSaved.erase(t.key());
        } else {
          if (soloSaved.find(t.key()) == soloSaved.end()) soloSaved[t.key()] = {curStates[0], curStates[1], curStates[2]};
          for (int k = 0; k < 3; ++k) ns.params[static_cast<size_t>(kBandState[k])] = (k == b) ? static_cast<float>(curStates[b] == 1 ? 1 : 0) : 2.0f;
        }
        setPluginState(a, t, ns, soloed ? "unsolo multiband" : "solo multiband");
      }
      const auto& P = theme::pal();
      const float r = cv.d(3.0f);
      if (soloed) {
        dusk::vgradRect(cv.dl, sp0, sp1, theme::mix(P.surface800, bc, cv.c.dark ? 0.28f : 0.20f),
                        theme::mix(P.surface900, bc, cv.c.dark ? 0.16f : 0.12f), r);
        cv.dl->AddRect(sp0, sp1, theme::withAlpha(bc, 0.85f), r, 0, 1.0f);
      } else {
        dusk::vgradRect(cv.dl, sp0, sp1, sHov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
        cv.dl->AddRect(sp0, sp1, C.raisedBorder, r, 0, 1.0f);
      }
      ImGui::PushFont(soloed ? app().fontBold : nullptr, cv.font(9.0f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), sp0, sp1, soloed ? bc : sHov ? C.text : C.textDim, "S");
      ImGui::PopFont();
      if (sHov) a.setHint("Solo this band (mutes the other two bands; click again to restore)");
      ImGui::PopID();
    }

    const double bThresh = val(st, kBandThresh[b], b == 1 ? -15.25f : -18.0f);
    const double bRatio = val(st, kBandRatio[b], 2.0f);
    const double bHard = std::clamp(static_cast<double>(val(st, kBandHard[b], 0.8f)), 0.0, 1.0);
    const double bGain = val(st, kBandGain[b], 0.0f);
    const float bGr = (stv == 0) ? std::min(0.0f, m.b[b]) : 0.0f;

    // Inline Static Knee Transfer Well (x+12, y=274, w=116, h=68)
    {
      const auto knWell = dusk::well(cv, x + 12.0f, 274.0f, 116.0f, 68.0f);
      const ImVec2 kp0 = knWell.first, kp1 = knWell.second;
      const float kw = kp1.x - kp0.x, kh = kp1.y - kp0.y;
      const float padL = cv.d(7.0f), padR = cv.d(6.0f), padT = cv.d(12.0f), padB = cv.d(6.0f);
      const float pw = kw - padL - padR, ph = kh - padT - padB;
      auto xDb = [&](double db) { return kp0.x + padL + static_cast<float>((std::clamp(db, -60.0, 0.0) + 60.0) / 60.0) * pw; };
      auto yDb = [&](double db) { return kp0.y + padT + static_cast<float>(1.0 - (std::clamp(db, -60.0, 6.0) + 60.0) / 66.0) * ph; };

      cv.dl->PushClipRect(ImVec2(kp0.x + 1.0f, kp0.y + 1.0f), ImVec2(kp1.x - 1.0f, kp1.y - 1.0f), true);
      for (double gd : {-40.0, -20.0, 0.0}) {
        cv.dl->AddLine(ImVec2(xDb(gd), kp0.y + padT), ImVec2(xDb(gd), kp0.y + padT + ph), C.gridSub, 1.0f);
        cv.dl->AddLine(ImVec2(kp0.x + padL, yDb(gd)), ImVec2(kp0.x + padL + pw, yDb(gd)), C.gridSub, 1.0f);
      }
      dusk::dashedLine(cv.dl, ImVec2(xDb(-60.0), yDb(-60.0)), ImVec2(xDb(0.0), yDb(0.0)), theme::withAlpha(C.textDim, 0.35f), cv.d(2.5f), cv.d(2.5f));
      constexpr int kKnN = 48;
      ImVec2 kPts[kKnN + 1];
      for (int i = 0; i <= kKnN; ++i) {
        const double inDb = -60.0 + 60.0 * static_cast<double>(i) / static_cast<double>(kKnN);
        const double outDb = (stv == 1) ? std::clamp(inDb + bGain, -60.0, 6.0) : mbStaticOutDb(inDb, bThresh, bRatio, bHard, bGain);
        kPts[i] = ImVec2(xDb(inDb), yDb(outDb));
      }
      dusk::glowPoly(cv.dl, kPts, kKnN + 1, dialCol, cv.d(1.5f), C.dark);
      const double dotOut = (stv == 1) ? std::clamp(bThresh + bGain, -60.0, 6.0) : mbStaticOutDb(bThresh, bThresh, bRatio, bHard, bGain);
      dusk::glowDot(cv.dl, ImVec2(xDb(bThresh), yDb(dotOut)), cv.d(2.4f), dialCol, C.dark);

      char knCap[24];
      std::snprintf(knCap, sizeof knCap, "KNEE %d%%", static_cast<int>(std::lround(bHard * 100.0)));
      ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
      cv.dl->AddText(ImVec2(kp0.x + cv.d(5.0f), kp0.y + cv.d(2.5f)), dialCol, knCap);
      ImGui::PopFont();
      cv.dl->PopClipRect();

      ImGui::PushID(900 + b);
      dusk::graphDrag(a, t, "##mbknee", kp0, ImVec2(kp0.x + kw, kp0.y + kh), kBandThresh[b], -1,
                      "Band transfer curve: drag sideways to move the threshold");
      ImGui::PopID();
    }

    // Middle telemetry stack (x+134, w=88): GR, Ratio, Gain
    {
      char grBuf[20];
      std::snprintf(grBuf, sizeof grBuf, "%.1f dB", bGr);
      dusk::readout(cv, x + 134.0f, 274.0f, 88.0f, 21.0f, "GR", grBuf, std::clamp(-bGr / 18.0f, 0.0f, 1.0f), dialCol, false, dialCol);
      dusk::readout(cv, x + 134.0f, 298.0f, 88.0f, 20.0f, "Ratio", fmtRatio(bRatio).c_str(), 0.0f, dialCol, false, C.text);
      dusk::readout(cv, x + 134.0f, 322.0f, 88.0f, 20.0f, "Gain", fmtSignedDb(bGain).c_str(), 0.0f, dialCol, false, C.textHi);
    }

    // Dual vertical meters: Band Level + Band GR (x+230 & x+244, y=274, h=68)
    {
      const double loHz = b == 0 ? 20.0 : b == 1 ? eML : eH;
      const double hiHz = b == 0 ? eL : b == 1 ? eMH : 20000.0;
      double energy = 0.0;
      for (int k = 0; k < kSpecN; ++k) {
        const double hz = 20.0 * std::pow(1000.0, (k + 0.5) / static_cast<double>(kSpecN));
        if (hz >= loHz && hz < hiHz) energy += std::pow(10.0, static_cast<double>(spec[k]) / 10.0);
      }
      const float bandDb = energy > 0.0 ? static_cast<float>(10.0 * std::log10(energy)) + 6.0f : -120.0f;
      mbBandMeter(cv, x + 230.0f, 274.0f, 9.0f, 68.0f, muted ? -120.0f : bandDb, C.meterLow, false, 60.0f);
      mbBandMeter(cv, x + 244.0f, 274.0f, 9.0f, 68.0f, bGr, dialCol, true, 18.0f);
    }

    // 2x3 Rotary Dial Grid (6 per-band params)
    const float kx[3] = {x + 48.0f, x + 133.0f, x + 218.0f};
    dusk::knob(a, t, cv, kBandThresh[b], kx[0], 358.0f, 34.0f, "Threshold", 78.0f, dialCol, false, fmtThreshDb);
    dusk::knob(a, t, cv, kBandRatio[b], kx[1], 358.0f, 34.0f, "Ratio", 76.0f, dialCol, false, fmtRatio);
    dusk::knob(a, t, cv, kBandHard[b], kx[2], 358.0f, 34.0f, "Knee", 76.0f, C.textDim, false, fmtPct);
    dusk::knob(a, t, cv, kBandAtk[b], kx[0], 440.0f, 34.0f, "Attack", 78.0f, C.textDim, false, fmtMs);
    dusk::knob(a, t, cv, kBandRel[b], kx[1], 440.0f, 34.0f, "Release", 76.0f, C.textDim, false, fmtMs);
    dusk::knob(a, t, cv, kBandGain[b], kx[2], 440.0f, 34.0f, "Gain", 78.0f, dialCol, false, fmtSignedDb);
  }

  // ---- Master Output & Limiter Column (x=834, y=234, w=134, h=286)
  dusk::card(cv, 834, 234, 134, 286);
  dusk::cardStripe(cv, 834, 234, 134, colRose);
  dusk::caption(cv, 844, 244, 114, "MASTER", limOn ? "LIMIT ON" : "LIMIT OFF", limOn ? colRose : C.textFaint);
  mbToneToggle(a, t, cv, MbLimiter, 844, 263, 114, 24, "Out Limiter", colRose);
  {
    char pkBuf[20];
    if (outPeakDb > -99.0f) std::snprintf(pkBuf, sizeof pkBuf, "%.1f dB", outPeakDb);
    else std::snprintf(pkBuf, sizeof pkBuf, "-inf dB");
    const float pkFrac = std::clamp((outPeakDb + 48.0f) / 48.0f, 0.0f, 1.0f);
    dusk::readout(cv, 844, 293, 114, 20, "Out Peak", pkBuf, pkFrac, limOn ? colRose : C.hot, false, limOn ? colRose : C.text);
  }
  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(846, 320), cv.p(876, 332), C.textFaint, "IN");
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(922, 320), cv.p(956, 332), C.textFaint, "OUT");
  ImGui::PopFont();
  // One bar each: the input and output taps are mono.
  dusk::meterBar(cv, 852, 334, 14, 88, inPeakDb, false, 60.0f);
  dusk::meterBar(cv, 932, 334, 14, 88, outPeakDb, false, 60.0f);
  {
    char dbNum[16];
    if (outPeakDb > -99.0f) std::snprintf(dbNum, sizeof dbNum, "%.1f", outPeakDb);
    else std::snprintf(dbNum, sizeof dbNum, "-inf");
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(872, 366), cv.p(926, 380), C.textHi, dbNum);
    ImGui::PopFont();
    ImGui::PushFont(nullptr, cv.font(9.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(872, 381), cv.p(926, 394), C.textFaint, "dBFS");
    ImGui::PopFont();
  }
  dusk::knob(a, t, cv, MbOutput, 901, 438, 42, "Output", 100, C.hot, true, fmtSignedDb);

  // ---- Row 3: Calm Legacy Compatibility Parameters Standby Strip (all 8 legacy params wired!) (y=528..594, h=66)
  dusk::card(cv, 12, 528, 956, 66);
  dusk::caption(cv, 24, 535, 932, "LEGACY COMPATIBILITY PARAMETERS", "STANDBY (PER-BAND REFERENCE ENGINE ACTIVE)", C.textFaint);
  mbLegacyField(a, t, cv, MbAttack, 24.0f + 0 * 117.0f, 552.0f, 111.0f, 34.0f, "Atk (Leg)", fmtMs);
  mbLegacyField(a, t, cv, MbRelease, 24.0f + 1 * 117.0f, 552.0f, 111.0f, 34.0f, "Rel (Leg)", fmtMs);
  mbLegacyField(a, t, cv, MbLowTime, 24.0f + 2 * 117.0f, 552.0f, 111.0f, 34.0f, "Low Spd", fmtSpeed);
  mbLegacyField(a, t, cv, MbMidTime, 24.0f + 3 * 117.0f, 552.0f, 111.0f, 34.0f, "Mid Spd", fmtSpeed);
  mbLegacyField(a, t, cv, MbHighTime, 24.0f + 4 * 117.0f, 552.0f, 111.0f, 34.0f, "High Spd", fmtSpeed);
  mbLegacyField(a, t, cv, MbLowKnee, 24.0f + 5 * 117.0f, 552.0f, 111.0f, 34.0f, "Low Knee", fmtKneeDb);
  mbLegacyField(a, t, cv, MbMidKnee, 24.0f + 6 * 117.0f, 552.0f, 111.0f, 34.0f, "Mid Knee", fmtKneeDb);
  mbLegacyField(a, t, cv, MbHighKnee, 24.0f + 7 * 117.0f, 552.0f, 111.0f, 34.0f, "High Knee", fmtKneeDb);

  dusk::end(cv);
}

// ======================================================================= Transient shaper (K-401 Batch 4 Option A: Dusk Grid Visual-First)
// 800 x 558 Dusk Grid Live Transient Overlay, Band-Split & Dual-Shaper Deck preserving all 10 real parameters:
//   Top bar: Effect On toggle, live ATK/REL summary pill, Split Freq readout, compact IN/OUT meters
//   Row 1: Live Transient Overlay (live or exact TransientK2 preview: dry lime, shaped amber, dynamic gain rose)
//          + Interactive 1st-Order Band Split Bode (Dry Lows cyan vs Shaped Highs amber)
//   Row 2: 3 cards — Attack & Release Shaper (hero bipolar dials, Sharp/Med/Slow selectors, dual detector curves),
//          Band Split & Balance (Split Freq, Split Balance, Low/High band weight bars),
//          Drive & Output (inline rational soft-clipper curve, Drive/Gain/Mix dials, Effect Active toggle, Dry/Wet bar)
struct TrLiveHist {
  static constexpr int kCols = 200;
  float dry[kCols]{};
  float wet[kCols]{};
  float gDb[kCols]{};
  int head = 0;
  int liveAge = 999;
  bool frozen = false;
  bool init = false;

  void reset() {
    for (int i = 0; i < kCols; ++i) {
      dry[i] = 0.0f;
      wet[i] = 0.0f;
      gDb[i] = 0.0f;
    }
    head = 0;
    liveAge = 999;
    init = true;
  }

  void push(float inDb, float outDb, float gainMagDb, bool enabled) {
    if (!init) reset();
    const bool activeSig = inDb > -74.0f || outDb > -74.0f;
    if (activeSig) {
      liveAge = 0;
    } else if (liveAge < 999) {
      ++liveAge;
    }
    if (frozen) return;
    head = (head + 1) % kCols;
    const float dLin = std::clamp(static_cast<float>(dsp::dbToGain(std::clamp(static_cast<double>(inDb), -72.0, 0.0))), 0.0f, 1.0f);
    const float wLin = std::clamp(static_cast<float>(dsp::dbToGain(std::clamp(static_cast<double>(outDb), -72.0, 0.0))), 0.0f, 1.0f);
    const float diff = outDb - inDb;
    const float signedG = enabled ? std::clamp(diff >= 0.0f ? gainMagDb : -gainMagDb, -12.0f, 12.0f) : 0.0f;
    dry[head] = dLin;
    wet[head] = wLin;
    gDb[head] = signedG;
  }
};

std::string trFmtPctSigned(double v) {
  const int pct = static_cast<int>(std::lround(v * 100.0));
  char b[16];
  if (pct > 0) std::snprintf(b, sizeof b, "+%d%%", pct);
  else std::snprintf(b, sizeof b, "%d%%", pct);
  return b;
}

std::string trFmtPct(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
  return b;
}

std::string trFmtDbSigned(double v) {
  char b[24];
  if (std::fabs(v) < 0.05) std::snprintf(b, sizeof b, "0.0 dB");
  else std::snprintf(b, sizeof b, "%+.1f dB", v);
  return b;
}

std::string trFmtHz(double hz) {
  char b[24];
  if (hz >= 10000.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
  else if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.2f kHz", hz / 1000.0);
  else std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return b;
}

void trSegTinted(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h,
                 const char* const* labels, int count, ImU32 activeCol) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return;
  const int n = std::min(count, static_cast<int>(desc->choices.size()));
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  const auto& P = theme::pal();
  const float cw = w / static_cast<float>(n);
  const float r = cv.d(3.0f);
  ImGui::PushID(param);
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##trseg", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur)
      pui::setParamValue(a, t, param, static_cast<double>(i));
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
    const char* lbl = labels[i];
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(9.2f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.2f), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                      on ? activeCol : hov ? cv.c.text : cv.c.textDim, lbl);
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(i)]);
    ImGui::PopID();
  }
  ImGui::PopID();
}

void trToggleTinted(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h,
                    const char* labelText, ImU32 activeCol) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  const auto desc = describeParam(s, pid);
  if (!desc) return;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  const auto& P = theme::pal();
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  if (ImGui::InvisibleButton("##trtog", cv.sz(w, h))) pui::setParamValue(a, t, param, on ? 0.0 : 1.0);
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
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
  const float fsz = cv.font(9.8f);
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - (on ? cv.d(1.5f) : 0.0f));
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(17.0f), p0.y), ImVec2(p1.x - cv.d(4.0f), p1.y), true);
  cv.dl->AddText(ImVec2(p0.x + cv.d(18.0f), ty), on ? cv.c.textHi : hov ? cv.c.text : cv.c.textDim, labelText);
  cv.dl->PopClipRect();
  ImGui::PopFont();
  if (hov) a.setHint(desc->name + ": " + (on ? "on" : "off") + "   (click to switch)");
}

void editorTransient(App& a, const PluginTarget& t, float width) {
  static std::map<uint64_t, TrLiveHist> trHistMap;
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 800.0f, kH = 558.0f;
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 38);
  const auto& C = cv.c;
  const ImU32 colRose = theme::mix(C.danger, theme::litRole(theme::role::kLfo[7]), 0.50f);
  const LiveMeters m = liveMeters(a, t);

  // Read all 10 real Transient Shaper parameters.
  const double attackVal = std::clamp(static_cast<double>(val(st, TrAttack, 0.0f)), -1.0, 1.0);
  const double releaseVal = std::clamp(static_cast<double>(val(st, TrSustain, 0.0f)), -1.0, 1.0);
  const double gainDb = std::clamp(static_cast<double>(val(st, TrOutput, 0.0f)), -18.0, 18.0);
  const int atkShape = std::clamp(ival(st, TrAttackSpeed, 1), 0, 2);
  const int relShape = std::clamp(ival(st, TrReleaseSpeed, 1), 0, 2);
  const double splitHz = std::clamp(static_cast<double>(val(st, TrSplit, 253.75f)), 5.0, 20000.0);
  const double balanceVal = std::clamp(static_cast<double>(val(st, TrBalance, 0.0f)), -1.0, 1.0);
  const double driveVal = std::clamp(static_cast<double>(val(st, TrDrive, 0.0f)), 0.0, 1.0);
  const double mixVal = std::clamp(static_cast<double>(val(st, TrMix, 1.0f)), 0.0, 1.0);
  const bool enabled = val(st, TrEnabled, 1.0f) >= 0.5f;

  const double wLow = std::min(1.0, 1.0 - balanceVal);
  const double wHigh = std::min(1.0, 1.0 + balanceVal);
  const double driveGain = driveVal < 0.1 ? driveVal * 9.0 + 0.1 : std::pow(15.0, (driveVal - 0.1) * 1.1111111);

  TrLiveHist& hist = trHistMap[t.key()];
  if (!b2ed::inStrip()) hist.push(m.in, m.b[0], m.gr, enabled);  // (once a frame: the editor's own pass)
  const bool useLive = hist.liveAge < 180;

  // Run exact TransientK2 dual-detector preview when idle (EffectsDynK2.cpp:896-965).
  constexpr int kCols = TrLiveHist::kCols;
  float simDry[kCols], simWet[kCols], simG[kCols];
  double maxBoostDb = 0.0, maxCutDb = 0.0;
  if (!useLive) {
    constexpr double kSr = 2000.0;
    constexpr int kTotalSmp = 1600;
    constexpr int kStride = kTotalSmp / kCols;
    auto coef10 = [&](double sec) { return std::pow(0.1, 1.0 / std::max(1e-9, sec * kSr)); };
    static const double shapeMul[3] = {0.5, 1.0, 2.0};
    const double sA = shapeMul[atkShape], sR = shapeMul[relShape];
    const double c200 = coef10(0.2), aA = 1.0 - coef10(0.01 * sA), aR = 1.0 - coef10(0.01 * sR);
    const double dR = coef10(0.1 * sR), c4s = coef10(4.0);
    const double av = attackVal * std::fabs(attackVal);
    const double rv = releaseVal * std::fabs(releaseVal);
    const double amtA = av >= 0.0 ? av * 0.4 : av * 0.6;
    const double amtR = rv > 0.0 ? rv * 0.6 : rv;
    const double outGainScale = std::clamp(dsp::dbToGain(gainDb * 0.35), 0.35, 1.45);
    const double clipDrv = std::max(0.15, driveGain * 0.55);

    struct Hit {
      double t, amp, dec;
    };
    static const Hit kHits[4] = {{0.06, 0.56, 0.095}, {0.25, 0.44, 0.070}, {0.43, 0.64, 0.110}, {0.64, 0.50, 0.080}};
    double e1 = 0.018, e2 = 0.018, e3 = 0.018, e4 = 0.018, e5 = 0.018;
    double bDry = 0.0, bWet = 0.0, bG = 0.0;
    int colIdx = 0;
    for (int i = 0; i < kTotalSmp; ++i) {
      const double tm = static_cast<double>(i) / kSr;
      double env = 0.018;
      for (const Hit& h : kHits) {
        if (tm >= h.t) {
          const double dt = tm - h.t;
          const double e = dt < 0.0015 ? dt / 0.0015 : std::exp(-(dt - 0.0015) / h.dec);
          env = std::max(env, h.amp * e);
        }
      }
      const double lvl = env;
      e1 = lvl > e1 ? lvl : e1 * c200;
      e2 = lvl > e2 ? e2 + (lvl - e2) * aA : e2 * c200;
      double gA = 1.0;
      if (e2 > 1e-6) {
        const double r = e1 / e2;
        if (r >= 1.0) gA = amtA < 0.0 ? r : (r > 10.0 ? 6.6 : r * 0.96 - 0.003 * r * r * r);
      }
      e3 = lvl >= e3 ? lvl : e3 * c4s;
      e4 = lvl >= e4 ? lvl : e4 * dR;
      double k = amtR < 0.0 ? 3.0 : (e4 > 0.0 ? 3.0 * (e4 + 1e-4 - e5) / (e4 + 1e-4) : 3.0);
      k = std::clamp(k, 0.0, 1.0);
      e5 += (e4 - e5) * (aR + (1.0 - aR) * k);
      double gR = 1.0;
      if (e5 > 1e-5) {
        const double r2 = e3 / e5;
        if (r2 >= 1.0) gR = amtR < 0.0 ? r2 : (r2 > 20.0 ? 12.0 : r2 * 0.84 - 0.0006 * r2 * r2 * r2);
      }
      const double sum = enabled ? (amtA * (gA - 1.0) + amtR * (gR - 1.0)) : 0.0;
      const double g = sum >= 0.0 ? 1.0 + sum : 1.0 / (1.0 - sum);
      const double db = std::clamp(20.0 * std::log10(std::max(0.05, g)), -13.0, 13.0);
      if (db > maxBoostDb) maxBoostDb = db;
      if (db < maxCutDb) maxCutDb = db;

      double y = env * g * clipDrv;
      y = y > 3.0 ? 1.0 : y * (y * y + 27.0) / (9.0 * y * y + 27.0);
      y /= clipDrv;
      const double shapedEnv = (env * 0.25 * wLow + y * 0.75 * wHigh) * outGainScale;
      const double wetVal = enabled ? std::min(0.95, env * (1.0 - mixVal) + shapedEnv * mixVal) : env;

      if (env > bDry) bDry = env;
      if (wetVal > bWet) bWet = wetVal;
      if (std::fabs(db) > std::fabs(bG)) bG = db;
      if ((i + 1) % kStride == 0 && colIdx < kCols) {
        simDry[colIdx] = static_cast<float>(bDry);
        simWet[colIdx] = static_cast<float>(bWet);
        simG[colIdx] = static_cast<float>(bG);
        ++colIdx;
        bDry = 0.0;
        bWet = 0.0;
        bG = 0.0;
      }
    }
  } else {
    for (int i = 0; i < kCols; ++i) {
      if (hist.gDb[i] > maxBoostDb) maxBoostDb = hist.gDb[i];
      if (hist.gDb[i] < maxCutDb) maxCutDb = hist.gDb[i];
    }
  }

  // ---- Top Mode & Status Bar (y=8..38, h=30)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) {
    dusk::card(cv, 12, 8, 776, 30);
    dusk::caption(cv, 22, 18, 360, "DUAL DETECTOR");
  }
  if (b2ed::items(t)) {
  ImGui::PushID("tr_top_fx");
  trToggleTinted(a, t, cv, TrEnabled, 404, 12, 92, 22, enabled ? "Effect On" : "Bypassed", C.led);
  ImGui::PopID();
  {
    char sumBuf[40];
    std::snprintf(sumBuf, sizeof sumBuf, "ATK %s \xC2\xB7 REL %s", trFmtPctSigned(attackVal).c_str(), trFmtPctSigned(releaseVal).c_str());
    const ImVec2 p0 = cv.p(504, 13), p1 = cv.p(652, 33);
    const ImU32 bc = enabled ? C.hot : C.textDim;
    cv.dl->AddRectFilled(p0, p1, theme::withAlpha(bc, C.dark ? 0.13f : 0.14f), cv.d(3.0f));
    cv.dl->AddRect(p0, p1, theme::withAlpha(bc, C.dark ? 0.50f : 0.65f), cv.d(3.0f), 0, 1.0f);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), p0, p1, bc, sumBuf);
    ImGui::PopFont();
  }
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 20);
  {
    std::string spTxt = "SPLIT " + trFmtHz(splitHz);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const ImVec2 ss = ui::TextSizeExact(spTxt.c_str());
    const float sy = theme::textTop(ImGui::GetFont(), cv.font(9.0f), cv.p(0, 8).y, cv.d(30.0f));
    cv.dl->AddText(ImVec2(cv.p(754, 0).x - ss.x, sy), C.textDim, spTxt.c_str());
    ImGui::PopFont();
  }
  dusk::meterBar(cv, 762, 13, 6, 20, useLive ? m.in : -120.0f, false, 60.0f);
  dusk::meterBar(cv, 771, 13, 6, 20, useLive ? m.b[0] : -120.0f, false, 60.0f);
  }
  if (b2ed::inStrip()) return;

  static const char* kAtkNames[3] = {"SHARP 5 ms", "MED 10 ms", "SLOW 20 ms"};
  static const char* kRelNames[3] = {"SHARP 50 ms", "MED 100 ms", "SLOW 200 ms"};
  static const char* kAtkCap[3] = {"ATK: SHARP (5 ms)", "ATK: MED (10 ms)", "ATK: SLOW (20 ms)"};
  static const char* kRelCap[3] = {"REL: SHARP (50 ms)", "REL: MED (100 ms)", "REL: SLOW (200 ms)"};

  // ---- Row 1: Transient Waveform Overlay (w=516) + 1st-Order Band Split Bode (w=252) -> y=46..274, h=228
  dusk::card(cv, 12, 46, 516, 228, true);
  {
    const auto sw = dusk::well(cv, 22, 56, 496, 208);
    const ImVec2 sp0 = sw.first, sp1 = sw.second;
    const float ww = sp1.x - sp0.x, hh = sp1.y - sp0.y;
    const float padL = cv.d(30.0f), padR = cv.d(10.0f), padT = cv.d(21.0f), padB = cv.d(17.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    const float yc = sp0.y + padT + ph * 0.50f;
    const float ampH = ph * 0.44f;
    const float gScale = ph * 0.42f / 12.0f;

    cv.dl->PushClipRect(sp0, sp1, true);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    for (int db : {12, 6, 0, -6, -12}) {
      const float gy = yc - static_cast<float>(db) * gScale;
      dusk::dashedLine(cv.dl, ImVec2(sp0.x + padL, gy), ImVec2(sp0.x + padL + pw, gy), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.5f));
      char dbBuf[12];
      if (db > 0) std::snprintf(dbBuf, sizeof dbBuf, "+%d", db);
      else std::snprintf(dbBuf, sizeof dbBuf, "%d", db);
      const ImVec2 ts = ui::TextSizeExact(dbBuf);
      cv.dl->AddText(ImVec2(sp0.x + padL - cv.d(4.0f) - ts.x, gy - ts.y * 0.5f), db == 0 ? C.textDim : C.textFaint, dbBuf);
    }
    ImGui::PopFont();
    for (int k = 1; k < 4; ++k) {
      const float gx = sp0.x + padL + pw * (static_cast<float>(k) / 4.0f);
      dusk::dashedLine(cv.dl, ImVec2(gx, sp0.y + padT), ImVec2(gx, sp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.5f));
    }

    ImVec2 dryTop[kCols], dryBot[kCols], wetTop[kCols], wetBot[kCols], gPts[kCols];
    int iPk = 0, iDip = 0;
    float bestPk = -100.0f, bestDip = 100.0f;
    for (int i = 0; i < kCols; ++i) {
      const int idx = useLive ? ((hist.head + 1 + i) % kCols) : i;
      const float dV = useLive ? hist.dry[idx] : simDry[i];
      const float wV = useLive ? hist.wet[idx] : simWet[i];
      const float gV = useLive ? hist.gDb[idx] : simG[i];
      const float px = sp0.x + padL + (static_cast<float>(i) / static_cast<float>(kCols - 1)) * pw;
      dryTop[i] = ImVec2(px, yc - dV * ampH);
      dryBot[i] = ImVec2(px, yc + dV * ampH);
      wetTop[i] = ImVec2(px, yc - wV * ampH);
      wetBot[i] = ImVec2(px, yc + wV * ampH);
      gPts[i] = ImVec2(px, std::clamp(yc - gV * gScale, sp0.y + padT + cv.d(2.0f), sp0.y + padT + ph - cv.d(2.0f)));
      if (gV > bestPk) {
        bestPk = gV;
        iPk = i;
      }
      if (i > 35 && i < kCols - 40 && gV < bestDip) {
        bestDip = gV;
        iDip = i;
      }
    }

    // Mirrored Dry waveform body (translucent lime)
    dusk::fillUnder(cv.dl, dryTop, kCols, yc, C.led, C.dark ? 0.14f : 0.12f, 0.04f, sp0.y + padT);
    dusk::fillUnder(cv.dl, dryBot, kCols, yc, C.led, C.dark ? 0.14f : 0.12f, 0.04f, sp0.y + padT + ph);
    cv.dl->AddPolyline(dryTop, kCols, theme::withAlpha(C.led, 0.48f), 0, cv.d(0.95f));
    cv.dl->AddPolyline(dryBot, kCols, theme::withAlpha(C.led, 0.48f), 0, cv.d(0.95f));

    // Mirrored Shaped output waveform body (amber fill + crisp outline)
    dusk::fillUnder(cv.dl, wetTop, kCols, yc, C.hot, C.dark ? 0.24f : 0.19f, 0.06f, sp0.y + padT);
    dusk::fillUnder(cv.dl, wetBot, kCols, yc, C.hot, C.dark ? 0.24f : 0.19f, 0.06f, sp0.y + padT + ph);
    cv.dl->AddPolyline(wetTop, kCols, theme::withAlpha(C.hot, 0.90f), 0, cv.d(1.25f));
    cv.dl->AddPolyline(wetBot, kCols, theme::withAlpha(C.hot, 0.90f), 0, cv.d(1.25f));

    // Dynamic Transient Gain Curve (glowing rose) + peak highlight markers
    dusk::glowPoly(cv.dl, gPts, kCols, colRose, cv.d(1.55f), C.dark);
    if (bestPk > 0.2f) dusk::glowDot(cv.dl, gPts[iPk], cv.d(2.8f), C.hot, C.dark);
    if (bestDip < -0.2f) dusk::glowDot(cv.dl, gPts[iDip], cv.d(2.6f), C.mod, C.dark);

    // Top headers (auto-fitted for 75% and 100% zoom)
    {
      const float hFs = cv.font(9.0f);
      char gCap[48];
      std::snprintf(gCap, sizeof gCap, "ATK +%.1f dB \xC2\xB7 REL %.1f dB", std::max(0.0, maxBoostDb), std::min(0.0, maxCutDb));
      ImGui::PushFont(app().fontMono, hFs);
      const ImVec2 rs = ui::TextSizeExact(gCap);
      const float rx = sp0.x + padL + pw - rs.x;
      cv.dl->AddText(ImVec2(rx, sp0.y + cv.d(4.0f)), enabled ? C.hot : C.textDim, gCap);
      ImGui::PopFont();

      ImGui::PushFont(app().fontMonoBold, hFs);
      const char* lLong = hist.frozen ? "TRANSIENT OVERLAY \xC2\xB7 FROZEN" : !useLive ? "PREVIEW \xC2\xB7 TEST HITS (NO AUDIO)" : "LIVE TRANSIENT OVERLAY \xC2\xB7 DRY \xC2\xB7 SHAPED \xC2\xB7 GAIN";
      const char* lShort = hist.frozen ? "TRANSIENT OVERLAY \xC2\xB7 FROZEN" : !useLive ? "PREVIEW \xC2\xB7 TEST HITS" : "TRANSIENT OVERLAY \xC2\xB7 DRY \xC2\xB7 SHAPED \xC2\xB7 GAIN";
      const float availL = rx - (sp0.x + padL + cv.d(8.0f));
      const char* chosen = ui::TextSizeExact(lLong).x <= availL ? lLong : lShort;
      theme::textEllipsis(cv.dl, ImGui::GetFont(), hFs, ImVec2(sp0.x + padL + cv.d(2.0f), sp0.y + cv.d(4.0f)),
                          std::max(cv.d(40.0f), availL), hist.frozen ? C.hot : C.textFaint, chosen);
      ImGui::PopFont();
    }
    // Bottom footer captions
    {
      const float fFs = cv.font(9.0f);
      ImGui::PushFont(app().fontMono, fFs);
      const float fy = sp1.y - cv.d(13.0f);
      const std::string lFoot = std::string(kAtkNames[atkShape]) + " ATTACK";
      const std::string rFoot = std::string(kRelNames[relShape]) + " RELEASE";
      const std::string cFoot = enabled ? ("SPLIT > " + trFmtHz(splitHz) + " PROCESSED") : "EFFECT BYPASSED";
      const ImVec2 ls = ui::TextSizeExact(lFoot.c_str());
      const ImVec2 rs = ui::TextSizeExact(rFoot.c_str());
      const ImVec2 cs = ui::TextSizeExact(cFoot.c_str());
      const float lx = sp0.x + padL;
      const float rx = sp0.x + padL + pw - rs.x;
      cv.dl->AddText(ImVec2(lx, fy), C.hot, lFoot.c_str());
      cv.dl->AddText(ImVec2(rx, fy), C.mod, rFoot.c_str());
      const float cx = sp0.x + padL + (pw - cs.x) * 0.5f;
      if (cx > lx + ls.x + cv.d(6.0f) && cx + cs.x + cv.d(6.0f) < rx)
        cv.dl->AddText(ImVec2(cx, fy), C.textDim, cFoot.c_str());
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(sp0);
    ImGui::InvisibleButton("##tr_scope", ImVec2(ww, hh));
    if (ImGui::IsItemClicked() && useLive) hist.frozen = !hist.frozen;
    if (ImGui::IsItemHovered()) a.setHint("Transient overlay: dry signal, shaped signal and dynamic gain. Click to freeze the live trace");
  }

  // Right Card: Interactive 1st-Order Band Split Crossover Bode (x=536, w=252)
  dusk::card(cv, 536, 46, 252, 228);
  {
    const auto bw = dusk::well(cv, 546, 56, 232, 208);
    const ImVec2 bp0 = bw.first, bp1 = bw.second;
    const float ww = bp1.x - bp0.x, hh = bp1.y - bp0.y;
    const float padL = cv.d(26.0f), padR = cv.d(8.0f), padT = cv.d(20.0f), padB = cv.d(17.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    constexpr double kFMin = 20.0, kFMax = 20000.0;
    const double logSpan = std::log10(kFMax / kFMin);
    auto fToX = [&](double f) {
      return bp0.x + padL + static_cast<float>(std::clamp(std::log10(std::clamp(f, kFMin, kFMax) / kFMin) / logSpan, 0.0, 1.0)) * pw;
    };
    const float y0db = bp0.y + padT + ph * 0.16f;
    auto dbToY = [&](double db) {
      return std::clamp(y0db - static_cast<float>(db) * (ph * 0.80f / 24.0f), bp0.y + padT + 1.0f, bp0.y + padT + ph - 1.0f);
    };

    const float xSp = fToX(splitHz);
    cv.dl->PushClipRect(bp0, bp1, true);
    // Shaded active high-band shaping zone
    cv.dl->AddRectFilled(ImVec2(xSp, bp0.y + padT), ImVec2(bp0.x + padL + pw, bp0.y + padT + ph),
                         theme::withAlpha(C.hot, C.dark ? 0.06f : 0.08f));

    // Frequency grid + highlighted split line
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const double fTicks[4] = {60.0, 1000.0, 4000.0, 14000.0};
    const char* fLbls[4] = {"60", "1k", "4k", "14k"};
    for (int k = 0; k < 4; ++k) {
      const float gx = fToX(fTicks[k]);
      dusk::dashedLine(cv.dl, ImVec2(gx, bp0.y + padT), ImVec2(gx, bp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.5f));
      if (std::fabs(gx - xSp) > cv.d(24.0f)) {
        const ImVec2 ts = ui::TextSizeExact(fLbls[k]);
        cv.dl->AddText(ImVec2(gx - ts.x * 0.5f, bp1.y - ts.y - cv.d(2.0f)), C.textFaint, fLbls[k]);
      }
    }
    dusk::dashedLine(cv.dl, ImVec2(xSp, bp0.y + padT), ImVec2(xSp, bp0.y + padT + ph), theme::withAlpha(C.hot, 0.45f), cv.d(2.5f), cv.d(3.0f));
    {
      char spTick[16];
      if (splitHz >= 1000.0) std::snprintf(spTick, sizeof spTick, "%.1fk", splitHz / 1000.0);
      else std::snprintf(spTick, sizeof spTick, "%.0f", splitHz);
      ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
      const ImVec2 stSz = ui::TextSizeExact(spTick);
      const float sxL = std::clamp(xSp - stSz.x * 0.5f, bp0.x + padL, bp0.x + padL + pw - stSz.x);
      cv.dl->AddText(ImVec2(sxL, bp1.y - stSz.y - cv.d(2.0f)), C.hot, spTick);
      ImGui::PopFont();
    }
    for (int db : {0, -12, -24}) {
      const float gy = dbToY(db);
      dusk::dashedLine(cv.dl, ImVec2(bp0.x + padL, gy), ImVec2(bp0.x + padL + pw, gy), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.5f));
      char dbBuf[12];
      std::snprintf(dbBuf, sizeof dbBuf, "%d", db);
      const ImVec2 ts = ui::TextSizeExact(dbBuf);
      cv.dl->AddText(ImVec2(bp0.x + padL - cv.d(3.0f) - ts.x, gy - ts.y * 0.5f), C.textFaint, dbBuf);
    }
    ImGui::PopFont();

    // Exact 1st-order LP (Dry Lows * wLow) & HP (Shaped Highs * wHigh)
    constexpr int kN = 84;
    ImVec2 lpPts[kN + 1], hpPts[kN + 1];
    for (int i = 0; i <= kN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kN);
      const double f = kFMin * std::pow(kFMax / kFMin, u);
      const double r = f / splitHz;
      const double mLp = wLow / std::sqrt(1.0 + r * r);
      const double mHp = (wHigh * r) / std::sqrt(1.0 + r * r);
      const float px = bp0.x + padL + static_cast<float>(u) * pw;
      lpPts[i] = ImVec2(px, dbToY(std::max(-26.0, 20.0 * std::log10(std::max(1e-4, mLp)))));
      hpPts[i] = ImVec2(px, dbToY(std::max(-26.0, 20.0 * std::log10(std::max(1e-4, mHp)))));
    }
    dusk::fillUnder(cv.dl, lpPts, kN + 1, bp0.y + padT + ph, C.mod, C.dark ? 0.22f : 0.18f, 0.0f, y0db);
    dusk::glowPoly(cv.dl, lpPts, kN + 1, C.mod, cv.d(1.45f), C.dark);
    dusk::fillUnder(cv.dl, hpPts, kN + 1, bp0.y + padT + ph, C.hot, C.dark ? 0.24f : 0.18f, 0.0f, y0db);
    dusk::glowPoly(cv.dl, hpPts, kN + 1, C.hot, cv.d(1.60f), C.dark);
    const double crossDb = 20.0 * std::log10(std::max(1e-4, 0.7071 * std::max(wLow, wHigh)));
    dusk::glowDot(cv.dl, ImVec2(xSp, dbToY(crossDb)), cv.d(2.8f), C.hot, C.dark);

    // Passband plateau annotations placed cleanly below their plateaus
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    {
      char loBuf[24], hiBuf[24];
      std::snprintf(loBuf, sizeof loBuf, "DRY LOWS %d%%", static_cast<int>(std::lround(wLow * 100.0)));
      std::snprintf(hiBuf, sizeof hiBuf, "SHAPED HIGHS %d%%", static_cast<int>(std::lround(wHigh * 100.0)));
      const float yLo = std::clamp(dbToY(20.0 * std::log10(std::max(0.06, wLow))) + cv.d(10.0f), bp0.y + padT + cv.d(8.0f),
                                   bp0.y + padT + ph - cv.d(14.0f));
      const float yHi = std::clamp(dbToY(20.0 * std::log10(std::max(0.06, wHigh))) + cv.d(10.0f), bp0.y + padT + cv.d(8.0f),
                                   bp0.y + padT + ph - cv.d(14.0f));
      const ImVec2 hs = ui::TextSizeExact(hiBuf);
      cv.dl->AddText(ImVec2(bp0.x + padL + cv.d(4.0f), yLo), C.mod, loBuf);
      cv.dl->AddText(ImVec2(bp0.x + padL + pw - cv.d(4.0f) - hs.x, yHi), C.hot, hiBuf);
    }
    ImGui::PopFont();

    // Well top headers
    {
      const float hFs = cv.font(9.0f);
      const std::string spStr = trFmtHz(splitHz);
      ImGui::PushFont(app().fontMonoBold, hFs);
      const ImVec2 rs = ui::TextSizeExact(spStr.c_str());
      const float rx = bp1.x - padR - rs.x;
      cv.dl->AddText(ImVec2(rx, bp0.y + cv.d(4.0f)), C.hot, spStr.c_str());
      theme::textEllipsis(cv.dl, ImGui::GetFont(), hFs, ImVec2(bp0.x + padL + cv.d(1.0f), bp0.y + cv.d(4.0f)),
                          std::max(cv.d(40.0f), rx - bp0.x - padL - cv.d(6.0f)), C.textFaint, "1ST-ORDER BAND SPLIT");
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();

    // Interactive horizontal drag moves Split Frequency
    dusk::graphDrag(a, t, "##tr_splitbode", bp0, ImVec2(bp0.x + ww, bp0.y + hh), TrSplit, -1,
                    "Band split: drag sideways to move the split frequency");
  }

  // ---- Row 2: 3 Purpose-Built Dusk Grid Cards (y=282..550, h=268)
  // Card 1: ATTACK & RELEASE SHAPER (x=12, w=322)
  dusk::card(cv, 12, 282, 322, 268);
  dusk::cardStripe(cv, 12, 282, 322, C.hot);
  dusk::caption(cv, 22, 293, 302, "ATTACK & RELEASE SHAPER", "DUAL DETECTOR", C.hot);
  dusk::knob(a, t, cv, TrAttack, 96, 314, 50, "Attack", 112, C.hot, true, trFmtPctSigned);
  dusk::knob(a, t, cv, TrSustain, 250, 314, 50, "Release", 112, C.mod, false, trFmtPctSigned);
  static const char* kShapeLbls[3] = {"Sharp", "Med", "Slow"};
  trSegTinted(a, t, cv, TrAttackSpeed, 24, 404, 144, 22, kShapeLbls, 3, C.hot);
  trSegTinted(a, t, cv, TrReleaseSpeed, 178, 404, 144, 22, kShapeLbls, 3, C.mod);
  {
    // Dual Attack & Release Detector Shape Curves
    const auto cw = dusk::well(cv, 24, 438, 298, 98);
    const ImVec2 cp0 = cw.first, cp1 = cw.second;
    const float cww = cp1.x - cp0.x, chh = cp1.y - cp0.y;
    const float padL = cv.d(8.0f), padR = cv.d(8.0f), padT = cv.d(21.0f), padB = cv.d(10.0f);
    const float pw = std::max(1.0f, cww - padL - padR), ph = std::max(1.0f, chh - padT - padB);
    const float yb = cp0.y + padT + ph;
    const float halfW = (pw - cv.d(14.0f)) * 0.5f;

    cv.dl->PushClipRect(cp0, cp1, true);
    auto drawShapeSet = [&](float x0, float w0, bool isAtk, int activeIdx, ImU32 col) {
      static const float ks[3] = {6.0f, 2.5f, 1.0f};
      constexpr int kSeg = 32;
      ImVec2 pts[kSeg + 1];
      for (int pass = 0; pass < 2; ++pass) {
        for (int idx = 0; idx < 3; ++idx) {
          if ((pass == 0) == (idx == activeIdx)) continue;
          for (int i = 0; i <= kSeg; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(kSeg);
            const float yv = isAtk ? (1.0f - std::exp(-ks[idx] * u * 3.0f) * (1.0f - u))
                                   : (std::exp(-ks[idx] * u * 3.0f) * (1.0f - u * 0.2f));
            pts[i] = ImVec2(x0 + u * w0, yb - std::clamp(yv, 0.0f, 1.0f) * ph);
          }
          if (idx == activeIdx) {
            dusk::fillUnder(cv.dl, pts, kSeg + 1, yb, col, C.dark ? 0.24f : 0.18f, 0.0f, cp0.y + padT);
            dusk::glowPoly(cv.dl, pts, kSeg + 1, col, cv.d(1.6f), C.dark);
          } else {
            for (int i = 0; i < kSeg; i += 2)
              cv.dl->AddLine(pts[i], pts[i + 1], theme::withAlpha(C.textFaint, 0.55f), cv.d(0.95f));
          }
        }
      }
    };
    drawShapeSet(cp0.x + padL, halfW, true, atkShape, C.hot);
    drawShapeSet(cp0.x + padL + halfW + cv.d(14.0f), halfW, false, relShape, C.mod);

    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(cp0.x + padL, cp0.y + cv.d(4.0f)), C.hot, kAtkCap[atkShape]);
    const ImVec2 rs = ui::TextSizeExact(kRelCap[relShape]);
    cv.dl->AddText(ImVec2(cp1.x - padR - rs.x, cp0.y + cv.d(4.0f)), C.mod, kRelCap[relShape]);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // Card 2: BAND SPLIT & BALANCE (x=342, w=214)
  dusk::card(cv, 342, 282, 214, 268);
  dusk::cardStripe(cv, 342, 282, 214, C.mod);
  dusk::caption(cv, 352, 293, 194, "BAND SPLIT & BALANCE", "1ST-ORDER", C.mod);
  dusk::knob(a, t, cv, TrSplit, 449, 316, 42, "Split Frequency", 132, C.hot, true, trFmtHz);
  dusk::knob(a, t, cv, TrBalance, 449, 400, 38, "Split Balance", 124, C.mod, false, trFmtPctSigned);
  {
    auto fmtBand = [](double w) {
      char b[32];
      const int pct = static_cast<int>(std::lround(w * 100.0));
      if (w < 0.005) std::snprintf(b, sizeof b, "0%% (-\xE2\x88\x9E)");
      else std::snprintf(b, sizeof b, "%d%% (%.1f dB)", pct, 20.0 * std::log10(w));
      return std::string(b);
    };
    const std::string loStr = fmtBand(wLow), hiStr = fmtBand(wHigh);
    dusk::readout(cv, 352, 480, 194, 24, "Low Band (Dry)", loStr.c_str(), static_cast<float>(wLow), C.mod, false, C.mod);
    dusk::readout(cv, 352, 511, 194, 24, "High Band (Shaped)", hiStr.c_str(), static_cast<float>(wHigh), C.hot, false, C.hot);
  }

  // Card 3: DRIVE & OUTPUT (x=564, w=224)
  dusk::card(cv, 564, 282, 224, 268);
  dusk::cardStripe(cv, 564, 282, 224, colRose);
  {
    char mixCap[24];
    std::snprintf(mixCap, sizeof mixCap, "MIX %d%%", static_cast<int>(std::lround(mixVal * 100.0)));
    dusk::caption(cv, 574, 293, 204, "DRIVE & OUTPUT", mixCap, colRose);
  }
  {
    // Exact Rational Soft-Clipper Transfer Curve (EffectsDynK2.cpp:956)
    const auto dw = dusk::well(cv, 574, 310, 204, 72);
    const ImVec2 dp0 = dw.first, dp1 = dw.second;
    const float dww = dp1.x - dp0.x, dhh = dp1.y - dp0.y;
    const float padL = cv.d(8.0f), padR = cv.d(8.0f), padT = cv.d(16.0f), padB = cv.d(6.0f);
    const float pw = std::max(1.0f, dww - padL - padR), ph = std::max(1.0f, dhh - padT - padB);
    auto xOf = [&](double v) { return dp0.x + padL + static_cast<float>((v + 1.0) * 0.5) * pw; };
    auto yOf = [&](double v) { return dp0.y + padT + static_cast<float>(1.0 - (v + 1.0) * 0.5) * ph; };

    cv.dl->PushClipRect(dp0, dp1, true);
    dusk::dashedLine(cv.dl, ImVec2(dp0.x + padL, yOf(0.0)), ImVec2(dp0.x + padL + pw, yOf(0.0)), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(xOf(0.0), dp0.y + padT), ImVec2(xOf(0.0), dp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(xOf(-1.0), yOf(-1.0)), ImVec2(xOf(1.0), yOf(1.0)), C.gridLine, cv.d(2.5f), cv.d(2.5f));

    constexpr int kN = 60;
    ImVec2 pts[kN + 1];
    const double normDiv = std::min(1.0, driveGain);
    for (int i = 0; i <= kN; ++i) {
      const double x = -1.0 + 2.0 * static_cast<double>(i) / static_cast<double>(kN);
      double y = x * driveGain;
      y = y < -3.0 ? -1.0 : y > 3.0 ? 1.0 : y * (y * y + 27.0) / (9.0 * y * y + 27.0);
      y = std::clamp(y / normDiv, -1.0, 1.0);
      pts[i] = ImVec2(xOf(x), yOf(y));
    }
    dusk::glowPoly(cv.dl, pts, kN + 1, colRose, cv.d(1.55f), C.dark);

    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    char drvBuf[32];
    std::snprintf(drvBuf, sizeof drvBuf, "%d%% \xC2\xB7 %.2f\xC3\x97", static_cast<int>(std::lround(driveVal * 100.0)), driveGain);
    const ImVec2 rs = ui::TextSizeExact(drvBuf);
    cv.dl->AddText(ImVec2(dp1.x - padR - rs.x, dp0.y + cv.d(3.5f)), colRose, drvBuf);
    theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(9.0f), ImVec2(dp0.x + padL, dp0.y + cv.d(3.5f)),
                        std::max(cv.d(36.0f), dp1.x - padR - rs.x - dp0.x - padL - cv.d(5.0f)), C.textFaint, "SOFT CLIP DRIVE");
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }
  dusk::knob(a, t, cv, TrDrive, 610, 396, 34, "Drive", 66, colRose, false, trFmtPct);
  dusk::knob(a, t, cv, TrOutput, 676, 396, 34, "Gain", 68, C.led, false, trFmtDbSigned);
  dusk::knob(a, t, cv, TrMix, 742, 396, 34, "Mix", 64, C.hot, false, trFmtPct);
  ImGui::PushID("tr_card_fx");
  trToggleTinted(a, t, cv, TrEnabled, 574, 476, 204, 26, enabled ? "Effect Active (Process Highs)" : "Effect Bypassed", C.led);
  ImGui::PopID();
  {
    const int wetPct = static_cast<int>(std::lround(mixVal * 100.0));
    const int dryPct = 100 - wetPct;
    char dwBuf[40];
    std::snprintf(dwBuf, sizeof dwBuf, "%d%% / %d%% \xC2\xB7 %s", dryPct, wetPct, trFmtDbSigned(gainDb).c_str());
    dusk::readout(cv, 574, 511, 204, 24, "Dry / Wet", dwBuf, static_cast<float>(mixVal), C.hot, false, C.hot);
  }

  dusk::end(cv);
}

// B2: each editor's top strip on the plugin header row (b2ed strip pass): design x range, centre line, pull.
const pui::HeaderPartsReg kHdrComp("gl.comp", b2ed::stripParts<editorComp, 22, 681, 23>);
const pui::HeaderPartsReg kHdrClipper("gl.clipper", b2ed::stripParts<editorClipper, 330, 778, 24, 30>);
const pui::HeaderPartsReg kHdrMultiband("gl.multiband", b2ed::stripParts<editorMultiband, 360, 960, 23, 40>);
const pui::HeaderPartsReg kHdrTransient("gl.transient", b2ed::stripParts<editorTransient, 404, 778, 23, 20>);

}  // namespace

// The soft clipper's transfer (linear in to out) as its editor draws it (K-112c: the Live device band too).
double devview::clipperTransfer(const PluginState& st, double x) {
  using namespace pp;
  const double T = dsp::dbToGain(ed::val(st, ClpThreshold, -2.144f));
  const bool full = ed::ival(st, ClpCeilingMode, 1) == 1;
  const double inG = dsp::dbToGain(ed::val(st, ClpInput)), post = dsp::dbToGain(ed::val(st, ClpPostGain));
  return clipCurve(x * inG, T, full) * post;
}

bool drawDynamicsFlEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st) return false;
  const std::string& ty = st->type;
  ImGui::PushID("dynfl");
  bool done = true;
  if (ty == "gl.limiter") editorLimiter(a, t, width);
  else if (ty == "gl.comp") editorComp(a, t, width);
  else if (ty == "gl.clipper") editorClipper(a, t, width);
  else if (ty == "gl.multiband") editorMultiband(a, t, width);
  else if (ty == "gl.transient") editorTransient(a, t, width);
  else done = false;
  ImGui::PopID();
  return done;
}

}  // namespace gl
