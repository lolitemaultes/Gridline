// Gridline - "spectral" pack: Turntable editor, round 22 option B: one editor for the effect (gl.turntablefx, in
// a mixer slot) and the 0.7.1 instrument (gl.turntable), 880 design px wide on the Dusk grid.
//   title band: wordmark and tagline, Mute, Volume and Pan;
//   Platter: the record turning with the play position (drag up / down to scratch, scroll to nudge, double-click:
//     back to the start; Shift or Ctrl: fine);
//   Deck: the sample's waveform with the play position (drag sideways to scratch; on the instrument the cue line,
//     Shift+click sets it), Load..., From URL... and the sample's name;
//   Motor: Reverse / Pause / Forward, the spin-up the Accel gives (the engine's motor law), Speed and Accel;
//   Hand: Hold, Turns and Sense;
//   Hand spring: Settle, Momentum, Stiffness and Carry (the four smoothing parameters) over the hand's response to a
//     one-turn drag (the engine's spring law);
//   Sample and timecode: the timecode input settings kept for FL projects, Empty deck and Large scope;
//   Notes (the instrument only): Off / Motor / Cue + motor, Key track and Cue.
// Scratching: the hand takes the record (Hold on, Turns 0, Position = where it plays now) and the pointer moves it
// by 0.25 % of the sample per design pixel at full Sense; passing the end adds a turn (up to 9 either way); letting
// go hands the record back to the motor. Dropping an audio file anywhere on the editor loads it onto the record.
// Every parameter has a control; ids, ranges and defaults are unchanged. Colours come from the theme.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>
#include "../../app/LayoutAudit.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../../app/App.h"
#include "../../app/BrowserUi.h"
#include "../../app/ExternalDragUi.h"
#include "../../app/PluginUI.h"
#include "../../app/Theme.h"
#include "../../app/UrlImportUi.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../core/KeyCaps.h"
#include "../../engine/Program.h"
#include "../models/b21_ui.h"
#include "../synths/synths_dusk_ui.h"
#include "../models/metal_widgets.h"
#include "../spacefx/hb2_row.h"
#include "turntable.h"

namespace gl::packs::spectral {

void editorTurntable(App& a, const PluginTarget& t, float width);
// The hand spring's response to a one-turn drag (the engine's law in turntable_dsp.cpp, Hold on, 44.1 kHz): the
// platter position every `every` samples for `n` points. Shared with the tests.
void turntableSpringResponse(const float smooth[4], int n, int every, float* out);
// The motor's speed from rest (Forward at `onAt` s, Pause at `offAt` s) toward `target` with Accel `accel`: `n`
// points over `span` seconds at 44.1 kHz (the engine's motor law). Shared with the tests.
void turntableSpinUp(double accel, double target, double span, double onAt, double offAt, int n, float* out);

namespace {

using dusk::Canvas;
namespace lg = dusk::lg;
namespace b21 = models::b21;
using models::metal::ui::openSampleDialog;
using models::metal::ui::waveform;

constexpr float kTau = 6.2831853f;
constexpr float kW = 880.0f, kM = 14.0f, kG = 10.0f, kIn = 14.0f;
constexpr float kZoomGrow = 60.0f;  // Large scope: the deck row grows this much
// Pointer travel per design px at full sensitivity (share of the sample).
constexpr double kPerPx = 0.0025;

// The parameter layout of the state's type (the effect or the 0.7.1 instrument).
const TurntableLayout& layoutOf(const PluginState& s) {
  const TurntableLayout* L = turntableLayout(s.type);
  return L ? *L : kTtFxLayout;
}

float prm(const PluginState& s, int k) {
  if (k < 0) return 0.f;  // a setting this type does not have
  if (static_cast<size_t>(k) < s.params.size()) return s.params[static_cast<size_t>(k)];
  const PluginInfo* info = findPlugin(layoutOf(s).type);
  return info && static_cast<size_t>(k) < info->params.size() ? static_cast<float>(info->params[static_cast<size_t>(k)].def) : 0.f;
}
void setP(App& a, const PluginTarget& t, int k, double v, bool merge) { a.doc.setParam(t.pid(k), v, merge); }

// Loads a file onto the record (the load button, a drop): the file plays, the
// "empty deck" mark of an FL import without a sample goes.
void loadSample(App& a, const PluginTarget& t, const std::string& p) {
  const PluginState* now = t.state(a.doc.song());
  if (!now || p.empty()) return;
  PluginState ns = *now;
  ns.data = p;
  const TurntableLayout& L = layoutOf(ns);
  if (ns.params.size() < static_cast<size_t>(L.count)) normalizePluginState(ns);
  if (ns.params.size() > static_cast<size_t>(L.empty)) ns.params[static_cast<size_t>(L.empty)] = 0.f;
  setPluginState(a, t, ns, "load sample");
}

// One hand gesture on the platter or the scope (one at a time).
struct Hand {
  int where = 0;  // 0 none, 1 platter, 2 scope
  double pos = 0;
  int turns = 0;
  double wheelAt = -1;  // the last wheel nudge (a run of nudges is one undo step)
};
Hand& hand() {
  static Hand h;
  return h;
}

void grab(App& a, const PluginTarget& t, int where, double livePos) {
  Hand& h = hand();
  h.where = where;
  h.pos = std::isfinite(livePos) ? std::clamp(livePos, 0.0, 1.0) : 0.0;
  h.turns = 0;
  setP(a, t, TtPosition, h.pos, true);
  setP(a, t, TtTurns, 0, true);
  setP(a, t, TtHold, 1, true);
}
// Moves the hand by `px` design pixels of pointer travel (positive = forward). Ctrl or Shift: a quarter.
void move(App& a, const PluginTarget& t, const PluginState& st, double px) {
  Hand& h = hand();
  if (px == 0 || !std::isfinite(px)) return;
  const ImGuiIO& io = ImGui::GetIO();
  const double fine = io.KeyCtrl || io.KeyShift ? 0.25 : 1.0;
  const double sens = std::clamp(static_cast<double>(prm(st, TtSense)), 0.0, 1.0);
  h.pos += px * kPerPx * sens * fine;
  while (h.pos > 1.0 && h.turns < 9) h.pos -= 1.0, ++h.turns;
  while (h.pos < 0.0 && h.turns > -9) h.pos += 1.0, --h.turns;
  h.pos = std::clamp(h.pos, 0.0, 1.0);
  setP(a, t, TtPosition, h.pos, true);
  setP(a, t, TtTurns, h.turns, true);
}
void release(App& a, const PluginTarget& t) {
  setP(a, t, TtHold, 0, true);
  hand().where = 0;
  a.doc.endGesture();
}
// The wheel over the platter or the scope nudges Position (a run of nudges is one undo step).
void wheelNudge(App& a, const PluginTarget& t, const PluginState& st, bool hov) {
  Hand& h = hand();
  const ImGuiIO& io = ImGui::GetIO();
  if (hov && !ImGui::IsItemActive() && io.MouseWheel != 0.0f) {
    const double step = io.KeyShift || io.KeyCtrl ? 0.002 : 0.01;
    setP(a, t, TtPosition, std::clamp(static_cast<double>(prm(st, TtPosition)) + io.MouseWheel * step, 0.0, 1.0), true);
    h.wheelAt = a.now;
  } else if (h.wheelAt >= 0 && a.now - h.wheelAt > 0.4) {
    a.doc.endGesture();
    h.wheelAt = -1;
  }
}

// What the name field shows.
std::string sampleName(const PluginState& st, bool missing) {
  if (st.data.empty()) return prm(st, layoutOf(st).empty) >= 0.5f ? i18n::tr("Empty deck: load or drop a sample") : i18n::tr("Built-in sound");
  std::string n = std::filesystem::u8path(st.data).filename().u8string();
  if (missing) n = std::string(i18n::tr("Missing: ")) + n;
  return n;
}

// Text clipped from the right to fit `w` screen px (an ellipsis marks the cut).
std::string fitText(const std::string& s, float w, float size) {
  ImGui::PushFont(nullptr, size);
  std::string out = s;
  if (ImGui::CalcTextSize(out.c_str()).x > w) {
    while (!out.empty() && ImGui::CalcTextSize((out + "...").c_str()).x > w) out.pop_back();
    out += "...";
  }
  ImGui::PopFont();
  return out;
}

std::string pctText(double v) { return b21::fmt("%.0f%%", v * 100.0); }
std::string panText(double v) {
  if (std::fabs(v) < 0.005) return "C";
  return b21::fmt(v < 0 ? "L %.0f" : "R %.0f", std::fabs(v) * 100.0);
}

// The record: a disc turning with the play position (one turn = the whole sample, the start at the top).
void drawPlatter(const Canvas& cv, ImVec2 c, float R, float pos, bool held, bool playing, ImU32 fam) {
  const auto& C = cv.c;
  ImDrawList* dl = cv.dl;
  dl->AddCircleFilled(ImVec2(c.x, c.y + cv.d(2)), R + cv.d(2), C.knobShadow, 96);
  dl->AddCircleFilled(c, R, C.dark ? C.wellBg : theme::mix(C.wellBg, C.text, 0.45f), 96);
  for (float r = R * 0.42f; r < R - cv.d(5); r += cv.d(5)) dl->AddCircle(c, r, theme::withAlpha(C.dark ? C.text : C.wellBg, 0.07f), 96, 1.0f);
  const float rl = R * 0.33f;
  dl->AddCircleFilled(c, rl, playing ? fam : theme::mix(fam, C.wellBg, 0.45f), 64);
  dl->AddCircle(c, rl, theme::withAlpha(fam, 0.7f), 64, cv.d(1.2f));
  const float ang = pos * kTau - kTau * 0.25f;
  const ImU32 ink = C.dark ? C.textHi : C.wellBg;
  dl->AddLine(ImVec2(c.x + std::cos(ang) * rl * 1.08f, c.y + std::sin(ang) * rl * 1.08f), ImVec2(c.x + std::cos(ang) * (R - cv.d(3)), c.y + std::sin(ang) * (R - cv.d(3))), ink,
              cv.d(2.2f));
  dl->AddCircleFilled(c, cv.d(3), ink, 16);
  if (held) dl->AddCircle(c, R + cv.d(3), fam, 96, cv.d(1.6f));
}

// The whole editor takes dragged audio files (it is smaller than the plugin
// window's own drop zone, so it wins over it).
void dropTarget(App& a, const PluginTarget& t, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const ImGuiPayload* pl = ImGui::GetDragDropPayload();
  if (!pl) return;
  std::string why;
  const std::string path = browserui::draggedAudioFile(a, pl, &why);
  if (path.empty() && why.empty()) return;
  if (!ImGui::BeginDragDropTargetCustom(ImRect(p0, p1), ImGui::GetID("##ttdrop"))) return;
  if (path.empty()) {
    ImGui::SetTooltip("%s", why.c_str());
    a.setHint(why);
    ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
  } else if (const ImGuiPayload* x =
                 ImGui::AcceptDragDropPayload(pl->DataType, ImGuiDragDropFlags_AcceptNoDrawDefaultRect | ImGuiDragDropFlags_AcceptBeforeDelivery)) {
    if (x->Delivery) {
      xdragui::markConsumed();
      loadSample(a, t, path);
    } else {
      ImDrawList* fg = ImGui::GetForegroundDrawList();
      fg->AddRectFilled(p0, p1, theme::withAlpha(col, 0.10f), 4);
      fg->AddRect(p0, p1, col, 4, 0, 2.5f);
      char tip[512];
      std::snprintf(tip, sizeof tip, i18n::tr("Load %s onto the record"), std::filesystem::u8path(path).filename().u8string().c_str());
      ImGui::SetTooltip("%s", tip);
      a.setHint(tip);
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
  }
  ImGui::EndDragDropTarget();
}

}  // namespace

void turntableSpringResponse(const float smooth[4], int n, int every, float* out) {
  const float s1 = std::clamp(smooth[0], 0.f, 1.f), s2 = std::clamp(smooth[1], 0.f, 1.f), s3 = std::clamp(smooth[2], 0.f, 1.f),
              s4 = std::clamp(smooth[3], 0.f, 1.f);
  const int ns = static_cast<int>(std::lround(s1 * 2500.0f)) + 250;
  const float a2 = static_cast<float>(static_cast<double>(s2) * 0.0099 + 0.99);
  const float a3 = static_cast<float>(static_cast<double>(s3) * 0.00999 + 0.99);
  const float k = (1.0f - a2) / static_cast<float>(ns);
  const float c = (1.0f - a3) * (1.0f - s4);
  float pos = 0, vel = 0;
  for (int i = 0; i < n; ++i) {
    out[i] = pos;
    for (int j = 0; j < every; ++j) {
      const float err = 1.0f - pos;
      vel = k * err + a2 * vel;
      pos = pos + err * c + s4 * vel;
    }
  }
}

void turntableSpinUp(double accel, double target, double span, double onAt, double offAt, int n, float* out) {
  const double a = 0.99999 - std::clamp(accel, 0.0, 1.0) * 0.0005;
  const double sr = 44100.0;
  // Closed form of v = (v - vt) * a + vt over k samples: vt + (v0 - vt) * a^k.
  const double vOff = target + (0.0 - target) * std::pow(a, std::max(0.0, (offAt - onAt) * sr));
  for (int i = 0; i < n; ++i) {
    const double tt = span * i / std::max(1, n - 1);
    double v = 0;
    if (tt >= onAt && tt < offAt) v = target + (0.0 - target) * std::pow(a, (tt - onAt) * sr);
    else if (tt >= offAt) v = vOff * std::pow(a, (tt - offAt) * sr);
    out[i] = static_cast<float>(v);
  }
}

namespace {
// The band's right slot: Mute, Volume, Pan (design y 8, 24 tall, ending at the right margin). Under the B2 header
// they are on its row (turntableHeader); drawn alone (a device chain card) the editor keeps them in its band.
constexpr float kTtPw = 110, kTtVw = 130, kTtMw = 74, kTtSlotW = kTtPw + kTtVw + kTtMw + 2 * kG;
void turntableSlot(App& a, const PluginTarget& t, const Canvas& cv, const char* type) {
  const ImU32 fam = k401fx::familyColour(type);
  const float r = kW - kM;
  lg::valueBar(a, t, cv, TtPan, r - kTtPw, 8, kTtPw, 24, "Pan", fam, [](double v) { return panText(v); });
  lg::valueBar(a, t, cv, TtVolume, r - kTtPw - kG - kTtVw, 8, kTtVw, 24, "Volume", fam, [](double v) { return pctText(v); });
  {  // K-542: a worded face; K-543 (b15 gate): its word at the row's body size, as Volume and Pan beside it (the shared
     // pill's 10 pt word sat off the row's baseline)
    const float mx = r - kTtPw - kTtVw - 2 * kG - kTtMw;
    const ParamId pid = t.pid(TtMute);
    if (auto desc = describeParam(a.doc.song(), pid)) {
      const bool on = getParam(a.doc.song(), pid).value_or(0.0) >= 0.5;
      ImGui::PushID(TtMute);
      const ImVec2 p0 = cv.p(mx, 8), p1 = cv.p(mx + kTtMw, 32);
      ImGui::SetCursorScreenPos(p0);
      const bool clicked = ImGui::InvisibleButton("##dtog", cv.sz(kTtMw, 24));
      const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
      pui::devItemHere(pid);
      pui::paramMenuItem(a, pid, *desc);
      if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
      const theme::FaceLook look = ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), on, hov, held, false, cv.c.led, "turntable::mute");
      ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(lg::kFBody));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(lg::kFBody), p0, p1, look.text, i18n::tr("Mute"));
      ImGui::PopFont();
      if (hov) a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click to switch)") : i18n::N_("%s: off   (click to switch)"), {i18n::trParam(desc->name)}));
      ImGui::PopID();
    }
  }
}
pui::HeaderParts turntableHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return p;
  const char* type = layoutOf(*sp).type;
  hb2::Row().slot(kW - kM - kTtSlotW, kW - kM, 8, 24, [type](App& a2, const PluginTarget& t2, const Canvas& cv) { turntableSlot(a2, t2, cv, type); }).into(p);
  return p;
}
const pui::HeaderPartsReg kTurntableHeader(kTurntableInst, turntableHeader);
const pui::HeaderPartsReg kTurntableFxHeader(kTurntableFx, turntableHeader);
}  // namespace

void editorTurntable(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const TurntableLayout& L = layoutOf(st);
  const bool inst = L.notes >= 0;
  const char* type = L.type;
  const bool zoom = prm(st, L.zoom) >= 0.5f;
  const float grow = zoom ? kZoomGrow : 0.0f;
  const float kH = 588.0f + grow;
  ImGui::PushID(type);
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, type, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 fam = k401fx::familyColour(type);
  const ImU32 handCol = theme::litRole(theme::role::kPlay), springCol = theme::litRole(theme::role::kSnap), noteCol = theme::litRole(theme::role::kDraw);

  // Live platter (this slot's or channel's runtime; the parameters when none runs).
  const TurntableTelemetry* tel = nullptr;
  std::shared_ptr<ChannelRuntime> rt;
  std::shared_ptr<EffectRuntime> ert;
  if (t.isChannel()) {
    rt = a.builder.channelRuntime(t.owner);
    if (rt && rt->gen) tel = turntableTelemetry(rt->gen.get());
  } else {
    ert = a.builder.effectRuntime(t.owner, t.slot);
    if (ert && ert->fx) tel = turntableTelemetry(ert->fx.get());
  }
  const SamplePtr smp = turntableSample(st);
  const bool missing = !st.data.empty() && !smp;
  float pos = tel ? tel->pos.load(std::memory_order_relaxed) : prm(st, TtPosition);
  if (!std::isfinite(pos)) pos = 0.0f;
  const bool held = tel ? tel->held.load(std::memory_order_relaxed) : prm(st, TtHold) >= 0.5f;
  const float speed = tel ? tel->speed.load(std::memory_order_relaxed) : 0.0f;

  // ---- title band: Mute, Volume, Pan
  k401fx::titleBand(a, cv, type, kW, hdr ? 0 : kTtSlotW);
  if (!hdr) turntableSlot(a, t, cv, type);
  const float W = kW - 2 * kM;
  auto caption = [&](float x, float y, const char* s) { lg::text(cv, app().fontBold, lg::kFCap, x, y, C.textDim, lg::upper(i18n::tr(s)).c_str()); };

  // ---- Platter
  float y = 54;
  const float h1 = 230 + grow, pw = 230;
  {
    lg::card(cv, "platter", kM, y, pw, h1, "Platter", 0, i18n::tr("drag to scratch"));
    const float cx = kM + pw / 2, cy = y + 34 + (h1 - 48) / 2, R = 88;
    drawPlatter(cv, cv.p(cx, cy), cv.d(R), pos, held, smp != nullptr && std::fabs(speed) > 1e-4f, fam);
    const ImVec2 b0 = cv.p(cx - R, cy - R), b1 = cv.p(cx + R, cy + R);
    ImGui::SetCursorScreenPos(b0);
    ImGui::InvisibleButton("##platter", ImVec2(b1.x - b0.x, b1.y - b0.y));
    pui::devItemHere(t.pid(TtPosition), b0, b1);
    const ImVec2 c = cv.p(cx, cy), m = ImGui::GetIO().MousePos;
    const float dx = m.x - c.x, dy = m.y - c.y;
    const bool inside = dx * dx + dy * dy <= cv.d(R) * cv.d(R);
    Hand& h = hand();
    if (ImGui::IsItemActivated() && inside) grab(a, t, 1, pos);
    if (ImGui::IsItemActive() && h.where == 1) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_None);
      move(a, t, st, static_cast<double>(ImGui::GetIO().MouseDelta.y / cv.s));
    }
    if (ImGui::IsItemDeactivated() && h.where == 1) release(a, t);
    const bool hov = ImGui::IsItemHovered() && inside;
    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      setP(a, t, TtPosition, 0, true);
      setP(a, t, TtTurns, 0, true);
      a.doc.endGesture();
    }
    wheelNudge(a, t, st, hov);
    if (hov || ImGui::IsItemActive()) {
      const std::string r = b21::fmt("position %.1f%%", prm(*t.state(a.doc.song()), TtPosition) * 100.0) +
                            b21::fmt("  turn %+.0f", std::lround(prm(*t.state(a.doc.song()), TtTurns))) + b21::fmt("  speed %+.0f%%", speed * 100.0);
      dusk::graphReadout(r, b0, b1);
      a.setHint(r + "   (" +
                (ImGui::IsItemActive() ? std::string(i18n::tr("down plays forward, up pulls the record back; Shift or Ctrl: fine"))
                                       : std::string(i18n::tr("drag up or down to scratch, scroll to nudge, double-click: back to the start"))) +
                ")");
    }
  }

  // ---- Deck: scope, cue, sample row
  {
    const float dx = kM + pw + kG, dw = W - pw - kG, ix = dx + kIn, iw = dw - 2 * kIn;
    const std::string name = sampleName(st, missing);
    lg::card(cv, "deck", dx, y, dw, h1, "Deck", 0, (name + "  \xC2\xB7  " + i18n::tr("one turn = the whole sample")).c_str());
    const float sh = h1 - 34 - kIn - lg::kCtl - kG;
    const auto pw2 = dusk::well(cv, ix, y + 34, iw, sh);
    const ImVec2 w0 = pw2.first, w1 = pw2.second;
    const ImVec2 q0(w0.x + cv.d(4), w0.y + cv.d(6)), q1(w1.x - cv.d(4), w1.y - cv.d(6));
    for (int i = 1; i < 8; ++i) {
      const float x = q0.x + (q1.x - q0.x) * static_cast<float>(i) / 8.0f;
      cv.dl->AddLine(ImVec2(x, w0.y + 1), ImVec2(x, w1.y - 1), C.gridSub, 1.0f);
    }
    cv.dl->AddLine(ImVec2(w0.x + 1, (q0.y + q1.y) * 0.5f), ImVec2(w1.x - 1, (q0.y + q1.y) * 0.5f), C.gridSub, 1.0f);
    if (smp && smp->frames() >= 2) {
      waveform(cv.dl, smp.get(), q0, q1, theme::withAlpha(theme::mix(C.textDim, C.text, 0.3f), 0.85f));
    } else {
      const std::string msg = missing ? std::string(i18n::tr("Sample not found: load it again")) : name;
      ImGui::PushFont(nullptr, cv.font(lg::kFBody));
      const ImVec2 ts = ui::TextSizeExact(msg.c_str());
      cv.dl->AddText(ImVec2(std::round((w0.x + w1.x - ts.x) * 0.5f), std::round((w0.y + w1.y - ts.y) * 0.5f)), C.textDim, msg.c_str());
      ImGui::PopFont();
    }
    const bool cueOn = inst && std::lround(prm(st, L.notes)) == TnCue;
    if (inst) {
      const float x = q0.x + (q1.x - q0.x) * std::clamp(prm(st, L.cue), 0.0f, 1.0f);
      const ImU32 cc = cueOn ? noteCol : theme::withAlpha(noteCol, 0.45f);
      dusk::dashedLine(cv.dl, ImVec2(x, w0.y + cv.d(16)), ImVec2(x, w1.y - cv.d(2)), cc, cv.d(3), cv.d(3), cv.d(1.2f));
      ImGui::PushFont(app().fontMono, cv.font(9.5f));
      cv.dl->AddText(ImVec2(x + cv.d(4), w0.y + cv.d(3)), cc, i18n::tr("cue"));
      ImGui::PopFont();
    }
    {
      const float x = std::round(q0.x + (q1.x - q0.x) * std::clamp(pos, 0.0f, 1.0f));
      cv.dl->AddLine(ImVec2(x, w0.y + cv.d(2)), ImVec2(x, w1.y - cv.d(2)), fam, cv.d(1.6f));
    }
    ImGui::SetCursorScreenPos(w0);
    ImGui::InvisibleButton("##ttscope", ImVec2(w1.x - w0.x, w1.y - w0.y));
    Hand& h = hand();
    if (ImGui::IsItemActivated()) {
      if (ImGui::GetIO().KeyShift && inst) {
        setP(a, t, L.cue, std::clamp((ImGui::GetIO().MousePos.x - q0.x) / std::max(1.0f, q1.x - q0.x), 0.0f, 1.0f), false);
      } else if (smp) {
        grab(a, t, 2, pos);
      }
    }
    if (ImGui::IsItemActive() && h.where == 2) move(a, t, st, static_cast<double>(ImGui::GetIO().MouseDelta.x / cv.s));
    if (ImGui::IsItemDeactivated() && h.where == 2) release(a, t);
    const bool shov = ImGui::IsItemHovered();
    wheelNudge(a, t, st, shov);
    if (shov || ImGui::IsItemActive()) {
      const float fx = std::clamp((ImGui::GetIO().MousePos.x - q0.x) / std::max(1.0f, q1.x - q0.x), 0.0f, 1.0f);
      dusk::graphReadout(b21::fmt("at %.1f%%", fx * 100.0) + b21::fmt("  playing %.1f%%", pos * 100.0), w0, w1);
      a.setHint(ImGui::IsItemActive() ? i18n::tr("Scratching: drag right plays forward, left pulls back (Shift or Ctrl: fine)")
                : inst                ? i18n::tr("Drag sideways to scratch, scroll to nudge; Shift+click sets the cue point")
                                      : i18n::tr("Drag sideways to scratch, scroll to nudge"));
    }
    // sample row
    const float ry = y + h1 - kIn - lg::kCtl;
    if (lg::button(cv, "##ttload", ix, ry, 70, lg::kCtl, "Load...", false, "Load a sample (or drop one on the deck)")) {
      const PluginTarget tt = t;
      openSampleDialog(a, i18n::tr("Load sample"), [&a, tt](const std::string& p) { loadSample(a, tt, p); });
    }
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Load sample"));  // K-475 A8c
    // K-544: Load..., From URL... and the name field sit a group gap (8 px) apart
    if (lg::button(cv, "##tturl", ix + 78, ry, 86, lg::kCtl, "From URL...", false, "Import from URL: a web link's audio onto the deck"))
      urlimportui::openForPlugin(a, t, 0);
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("From URL..."));  // K-475 A8c
    {
      const float fx = ix + 172, fw = iw - 172;
      const ImVec2 p0 = cv.p(fx, ry), p1 = cv.p(fx + fw, ry + lg::kCtl);
      cv.dl->AddRectFilled(p0, p1, C.fieldBg, cv.d(4));
      cv.dl->AddRect(p0, p1, C.fieldBorder, cv.d(4), 0, 1.0f);
      const float fs = cv.font(lg::kFBody);
      const std::string shown = fitText(name, p1.x - p0.x - cv.d(20), fs);
      ImGui::PushFont(nullptr, fs);
      const float ty = theme::textTop(ImGui::GetFont(), fs, p0.y, p1.y - p0.y);
      cv.dl->AddText(ImVec2(p0.x + cv.d(10), ty), missing ? theme::litRole(theme::role::kPaint) : C.text, shown.c_str());
      ImGui::PopFont();
      ImGui::SetCursorScreenPos(p0);
      ImGui::InvisibleButton("##ttname", ImVec2(p1.x - p0.x, p1.y - p0.y));
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Label, i18n::tr("Sample"), name);  // K-475 A8c: the deck's sample name
      if (ImGui::IsItemHovered()) a.setHint(st.data.empty() ? name : st.data);
      lg::geo("field", "sample", fx, ry, fw, lg::kCtl);
    }
  }
  y += h1 + kG;

  // ---- Motor, Hand, Hand spring
  const float h2 = 178, mw = 300, hw = 200, sw = W - mw - hw - 2 * kG;
  {
    const float ix = kM + kIn, iw = mw - 2 * kIn;
    lg::card(cv, "motor", kM, y, mw, h2, "Motor", fam);
    static const char* tr3[3] = {"Reverse", "Pause", "Forward"};
    lg::seg(a, t, cv, TtTransport, ix, y + 34, iw, lg::kCtl, tr3, 3, false, fam, false, "motor");
    const float gy = y + 34 + lg::kCtl + kG, gw = 120, gh = h2 - (34 + lg::kCtl + kG) - kIn;
    const auto pw2 = dusk::well(cv, ix, gy, gw, gh);
    const ImVec2 p0 = pw2.first, p1 = pw2.second;
    const double accel = std::clamp(static_cast<double>(prm(st, TtAccel)), 0.0, 1.0), sp = std::clamp(static_cast<double>(prm(st, TtSpeed)), 0.0, 2.0);
    const double tau = 1.0 / ((1.0 - (0.99999 - accel * 0.0005)) * 44100.0);
    const double span = b21::niceCeil(std::max(0.2, tau * 10.0));
    constexpr int kN = 120;
    float v[kN];
    turntableSpinUp(accel, sp, span, span * 0.04, span * 0.54, kN, v);
    const double top = std::max(1.0, sp) * 1.1;
    const float ix0 = p0.x + cv.d(3), ix1 = p1.x - cv.d(3), iy0 = p0.y + cv.d(16), iy1 = p1.y - cv.d(4);
    for (int k = 1; k < 4; ++k) {
      const float xx = p0.x + (p1.x - p0.x) * static_cast<float>(k) / 4.0f;
      cv.dl->AddLine(ImVec2(xx, p0.y + 1), ImVec2(xx, p1.y - 1), C.gridSub, 1.0f);
    }
    cv.dl->AddLine(ImVec2(p0.x + 1, (p0.y + p1.y) * 0.5f), ImVec2(p1.x - 1, (p0.y + p1.y) * 0.5f), C.gridSub, 1.0f);
    ImVec2 pts[kN];
    for (int i = 0; i < kN; ++i)
      pts[i] = ImVec2(ix0 + (ix1 - ix0) * static_cast<float>(i) / static_cast<float>(kN - 1), iy1 - static_cast<float>(v[i] / top) * (iy1 - iy0));
    dusk::fillUnder(cv.dl, pts, kN, iy1, fam, 0.16f, 0.02f, iy0);
    dusk::glowPoly(cv.dl, pts, kN, fam, cv.d(1.6f), C.dark);
    b21::axisText(cv, ImVec2(p0.x + cv.d(5), p0.y + cv.d(3)), i18n::tr("spin-up"), -1);
    b21::axisText(cv, ImVec2(p1.x - cv.d(5), p0.y + cv.d(3)), b21::fmt(span < 1 ? "%.1f s" : "%.0f s", span).c_str(), 1);
    b21::hintOver(a, cv, ix, gy, gw, gh,
                  "The platter from rest to the motor's speed and back to rest after Pause, with this Accel (" + b21::fmt("%.2f s", span) + " across)");
    const float kx = ix + gw + 8, cell = (iw - gw - 8) / 2.0f, ky = gy + 4;
    lg::knob(a, t, cv, TtSpeed, kx + cell * 0.5f, ky, 36, "Speed", cell, fam, [](double s) { return pctText(s); });
    lg::knob(a, t, cv, TtAccel, kx + cell * 1.5f, ky, 36, "Accel", cell, fam, [](double s) { return pctText(s); });
  }
  {
    const float x = kM + mw + kG, ix = x + kIn, iw = hw - 2 * kIn;
    lg::card(cv, "hand", x, y, hw, h2, "Hand", handCol);
    // K-544 (batch 3 review): the name on TURNS' column (the switch draws its name 2 px in)
    lg::toggle(a, t, cv, TtHold, ix - 2, y + 34, iw + 2, lg::kCtl, "Hold", handCol, false, "hold");
    caption(ix, y + 34 + lg::kCtl + 12, "Turns");
    const float ty = y + 34 + lg::kCtl + 30;
    const int turns = static_cast<int>(std::lround(std::clamp(prm(st, TtTurns), -9.0f, 9.0f)));
    {  // K-544 (coordinator, batch 1 review): - turns + is one control: one track, the step buttons fused to the value
      dusk::segTrack(cv, cv.p(ix, ty), cv.p(ix + iw, ty + lg::kCtl));
      auto step = [&](const char* id, float x, const char* glyph, const char* hint) {
        const ImVec2 p0 = cv.p(x, ty), p1 = cv.p(x + lg::kCtl, ty + lg::kCtl);
        ImGui::SetCursorScreenPos(p0);
        audit::nextJoined();
        const bool hit = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
        if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr(hint));  // K-475 A8c: by what it does (it reads - / +)
        const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
        const ImVec2 f0(p0.x + cv.d(2.0f), p0.y + cv.d(2.0f)), f1(p1.x - cv.d(2.0f), p1.y - cv.d(2.0f));
        const theme::FaceLook l = ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), false, hov, held, false, handCol, "turntable::turns");
        ImGui::PushFont(app().fontBold, cv.font(11.0f));
        theme::centreText(cv.dl, ImGui::GetFont(), cv.font(11.0f), f0, f1, l.text, glyph);
        ImGui::PopFont();
        if (hov) a.setHint(i18n::tr(hint));
        return hit;
      };
      // (a true minus sign, U+2212: the hyphen read lighter and smaller than the plus)
      if (step("##tless", ix, "\xE2\x88\x92", "One turn fewer") && turns > -9) setP(a, t, TtTurns, turns - 1, false);
      audit::nextJoined();
      lg::valueBar(a, t, cv, TtTurns, ix + lg::kCtl, ty, iw - 2 * lg::kCtl, lg::kCtl, "", handCol, [](double v) { return b21::fmt("%+.0f", v); });
      if (step("##tmore", ix + iw - lg::kCtl, "+", "One turn more") && turns < 9) setP(a, t, TtTurns, turns + 1, false);
    }
    lg::valueBar(a, t, cv, TtSense, ix, y + h2 - kIn - lg::kCtl, iw, lg::kCtl, "Sense", handCol, [](double v) { return pctText(v); });
  }
  {
    const float x = kM + mw + hw + 2 * kG, ix = x + kIn, iw = sw - 2 * kIn;
    lg::card(cv, "spring", x, y, sw, h2, "Hand spring", springCol, i18n::tr("a one-turn drag"));
    const float cell = iw / 4.0f;
    static const char* nm[4] = {"Settle", "Momentum", "Stiffness", "Carry"};
    for (int k = 0; k < 4; ++k)
      lg::knob(a, t, cv, TtSmooth1 + k, ix + cell * (static_cast<float>(k) + 0.5f), y + 34, 32, nm[k], cell, springCol, [](double v) { return pctText(v); });
    const float gy = y + 34 + 66 + 6, gh = h2 - (34 + 66 + 6) - kIn;
    const auto pw2 = dusk::well(cv, ix, gy, iw, gh);
    const ImVec2 p0 = pw2.first, p1 = pw2.second;
    float sm[4];
    for (int k = 0; k < 4; ++k) sm[k] = prm(st, TtSmooth1 + k);
    constexpr int kN = 400, kEvery = 220;  // 2 s at 44.1 kHz
    float r[kN];
    turntableSpringResponse(sm, kN, kEvery, r);
    int settle = kN - 1;
    while (settle > 0 && std::fabs(1.0f - r[settle - 1]) < 0.01f) --settle;
    const int n = std::clamp(static_cast<int>(std::ceil(settle * 1.35)) + 2, 8, kN);
    float top = 1.15f;
    for (int i = 0; i < n; ++i) top = std::max(top, r[i] * 1.05f);
    const float ix0 = p0.x + cv.d(3), ix1 = p1.x - cv.d(3), iy0 = p0.y + cv.d(4), iy1 = p1.y - cv.d(4);
    auto Y = [&](float v) { return iy1 - std::clamp(v / top, -0.1f, 1.0f) * (iy1 - iy0); };
    for (int k = 1; k < 6; ++k) {
      const float xx = p0.x + (p1.x - p0.x) * static_cast<float>(k) / 6.0f;
      cv.dl->AddLine(ImVec2(xx, p0.y + 1), ImVec2(xx, p1.y - 1), C.gridSub, 1.0f);
    }
    dusk::dashedLine(cv.dl, ImVec2(ix0, Y(1.0f)), ImVec2(ix1, Y(1.0f)), C.gridLine, cv.d(3), cv.d(3), 1.0f);
    std::vector<ImVec2> pts(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) pts[static_cast<size_t>(i)] = ImVec2(ix0 + (ix1 - ix0) * static_cast<float>(i) / static_cast<float>(n - 1), Y(r[i]));
    dusk::glowPoly(cv.dl, pts.data(), n, springCol, cv.d(1.6f), C.dark);
    const double secs = static_cast<double>(n - 1) * kEvery / 44100.0;
    b21::axisText(cv, ImVec2(p1.x - cv.d(5), p1.y - cv.d(16)), b21::fmt(secs < 1 ? "%.0f ms" : "%.2f s", secs < 1 ? secs * 1000.0 : secs).c_str(), 1);
    b21::hintOver(a, cv, ix, gy, iw, gh, "How the hand's platter follows a one-turn drag with this spring (" + b21::fmt("%.0f ms", secs * 1000.0) + " across)");
  }
  y += h2 + kG;

  // ---- Sample and timecode; Notes (the instrument)
  {
    const float h3 = kH - kM - y, nw = inst ? 330.0f : 0.0f, tw = inst ? W - nw - kG : W, ix = kM + kIn;
    lg::card(cv, "timecode", kM, y, tw, h3, "Sample and timecode", 0, i18n::tr("timecode is kept for FL projects"));
    const float q = (tw - 2 * kIn - 3 * kG) / 4.0f, ry = y + 52;
    caption(ix, y + 34, "Timecode");
    // K-542 (batch 3 review): the pack's dropdown, its value in the UI sans as every other dropdown (lg::combo drew it mono)
    synths::duskx::comboFieldCompact(a, t, cv, L.timecode, ix, ry, q, lg::kCtl, nullptr, handCol, 10.0f);
    dusk::togglePill(a, t, cv, L.riaa, ix + q + kG, ry, q, lg::kCtl, "Phono preamp", false, C.led);  // K-542: worded faces
    dusk::togglePill(a, t, cv, L.empty, ix + 2 * (q + kG), ry, q, lg::kCtl, "Empty deck", false, C.led);
    dusk::togglePill(a, t, cv, L.zoom, ix + 3 * (q + kG), ry, q, lg::kCtl, "Large scope", false, C.led);
    b21::hintOver(a, cv, ix, ry, q, lg::kCtl, "Timecode record format (kept with the project; the deck plays its own sample)");
    b21::hintOver(a, cv, ix + q + kG, ry, q, lg::kCtl, "Phono preamp for a timecode input (kept with the project; no input reaches it)");  // K-535
    if (inst) {
      const float nx = kM + tw + kG, nix = nx + kIn, cueW = 70, sw2 = nw - 2 * kIn - cueW - kG;
      lg::card(cv, "notes", nx, y, nw, h3, C_("musical notes", "Notes"), noteCol, i18n::tr("this instrument only"));
      static const char* nm3[3] = {"Off", "Motor", "Cue + motor"};
      lg::seg(a, t, cv, L.notes, nix, y + 34, sw2, lg::kCtl, nm3, 3, false, noteCol, false, "notes", 10.5f);
      lg::toggle(a, t, cv, L.keyTrack, nix, y + 34 + lg::kCtl + 6, sw2, 22, "Key track (C5 = Speed)", noteCol, false, "key track");
      lg::knob(a, t, cv, L.cue, nx + nw - kIn - cueW * 0.5f, y + 26.5f, 26, "Cue", cueW, noteCol, [](double v) { return pctText(v); });
    }
  }
  dropTarget(a, t, cv.p(0, 0), cv.p(kW, kH), fam);
  dusk::end(cv);
  ImGui::PopID();
}

bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path) {
  const PluginInfo* info = t.info(a.doc.song());
  if (!info || (info->type != kTurntableFx && info->type != kTurntableInst)) return false;
  loadSample(a, t, path);
  return true;
}

}  // namespace gl::packs::spectral
