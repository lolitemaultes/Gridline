// Gridline — "dynamics" pack: the Pedal Rack editor (gl.amprack), Dusk Grid layout. The rack model switch in the
// title band picks one of three engines, each with only its own controls:
//   Guitar rack: the chain of six slots, the tone filters of the chain drawn from the engine's own filter designs
//     over the live output spectrum, the output stage curve with input / output, and the six pedals.
//   Module rack: four module panels (kind, processor, oversampling, its controls, input / mix / output), soft clip.
//   Pedal board: five boxes (type, power, knobs), input / output, cabinet and the eight-band EQ.
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include "../../core/I18n.h"
#include "../../core/KeyCaps.h"  // K-475 A8g
#include "../../engine/Dsp.h"
#include "dyn_dsp.h"
#include "dyn_dusk_ui.h"
#include "hb2_parts.h"
#include "modrack_ref.h"
#include "pedal_ref.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::dynamics {

using i18n::tr;

namespace {

constexpr float kW = 1048.0f, kH = 620.0f;
constexpr const char* kType = "gl.amprack";

struct Tones {
  ImU32 drive, tone, mod, time, dyn, io;
};
Tones tones(const dk::Canvas& cv) {
  return {cv.c.hot, cv.c.mod, theme::litRole(theme::role::kStamp), theme::litRole(theme::role::kMute), cv.c.led, cv.c.mod};
}
// The colour family of a guitar rack module.
ImU32 moduleTone(int type, const Tones& K) {
  switch (type) {
    case RmOverdrive:
    case RmFuzz:
    case RmAmp: return K.drive;
    case RmEq:
    case RmWah: return K.tone;
    case RmChorus:
    case RmPhaser:
    case RmTremolo: return K.mod;
    case RmDelay:
    case RmReverb: return K.time;
    default: return K.dyn;
  }
}

std::string pct(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
  return b;
}

// New state with slot `s` switched to module `type` (knobs at that module's defaults).
PluginState withModule(const PluginState& st, int s, int type) {
  PluginState n = st;
  normalizePluginState(n);
  auto put = [&](int k, double v) { n.params[static_cast<size_t>(rkParam(s, k))] = static_cast<float>(v); };
  put(RsType, type);
  put(RsOn, type != RmEmpty ? 1 : 0);
  for (int k = 0; k < kRackKnobs; ++k) put(RsK0 + k, rackKnobDefault(type, k));
  put(RsMix, type == RmReverb ? 0.35 : (type == RmDelay ? 0.5 : 1.0));
  return n;
}
PluginState swapped(const PluginState& st, int s1, int s2) {
  PluginState n = st;
  normalizePluginState(n);
  for (int k = 0; k < RsStride; ++k) std::swap(n.params[static_cast<size_t>(rkParam(s1, k))], n.params[static_cast<size_t>(rkParam(s2, k))]);
  return n;
}

// Gain in dB at `hz` of the linear filters of an amp or graphic EQ slot, from the same designs and knob laws as
// the engine (rack_dsp.cpp): the amp's tone stack (low shelf 120 Hz, peak 700 Hz, high shelf 3 kHz, +-12 dB) and,
// with a cabinet picked, its high-pass, low-pass, presence peak and notch; the EQ's six peaks (+-12 dB). The
// amp's shaper sits before these filters and is not part of the curve.
double rackToneDb(int type, const double* k, double hz, double sr) {
  dsp::Biquad f;
  double db = 0;
  auto add = [&](dsp::Biquad::Type ty, double fhz, double q, double g) {
    f.set(ty, sr, fhz, q, g);
    db += 20.0 * std::log10(std::max(1e-9, f.magnitude(hz, sr)));
  };
  if (type == RmAmp) {
    static const double cab[5][5] = {{20, 20000, 1000, 0, 0}, {90, 5200, 2200, 4, 4500}, {80, 4300, 1600, 5, 3600}, {70, 3800, 1200, 6, 2900}, {150, 4800, 2600, 7, 5200}};
    const int ci = std::clamp(static_cast<int>(k[4] * 5), 0, 4);
    add(dsp::Biquad::LowShelf, 120, 0.7, (k[1] - 0.5) * 24);
    add(dsp::Biquad::Peak, 700, 0.8, (k[2] - 0.5) * 24);
    add(dsp::Biquad::HighShelf, 3000, 0.7, (k[3] - 0.5) * 24);
    if (ci) {
      add(dsp::Biquad::HighPass, cab[ci][0], 0.7, 0);
      add(dsp::Biquad::LowPass, cab[ci][1], 0.9, 0);
      add(dsp::Biquad::Peak, cab[ci][2], 1.2, cab[ci][3]);
      add(dsp::Biquad::Notch, cab[ci][4], 3.0, 0);
    }
  } else if (type == RmEq) {
    static const double bands[6] = {100, 300, 800, 2000, 5000, 10000};
    for (int b = 0; b < 6; ++b) add(dsp::Biquad::Peak, bands[b], 1.1, (k[b] - 0.5) * 24);
  }
  return db;
}

// The module field of a guitar rack slot: a list of the modules; picking one resets that slot's knobs (one undo step).
void moduleField(App& a, const PluginTarget& t, const dk::Canvas& cv, const PluginState& st, int s, float x, float y, float w, float h, ImU32 tone) {
  const int param = rkParam(s, RsType);
  const ParamId pid = t.pid(param);
  auto desc = describeParam(a.doc.song(), pid);
  if (!desc) return;
  const int type = std::clamp(ui::ival(st, param), 0, RmCount - 1);
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  if (ImGui::InvisibleButton("##mod", cv.sz(w, h))) ImGui::OpenPopup("##modlist");
  const bool hov = ImGui::IsItemHovered();
  audit::bindControl(pid);
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (hov) a.setHint(keycaps::fill(i18n::N_("Module of slot %s: %s   (click to change)"), {std::to_string(s + 1), rackModuleName(type)}));
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const float chevX = p1.x - cv.d(10.0f);
  dusk::chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(3.2f), cv.c.textDim);
  const float fsz = cv.font(10.4f);
  ImGui::PushFont(app().fontBold, fsz);
  theme::textEllipsis(cv.dl, ImGui::GetFont(), fsz, ImVec2(p0.x + cv.d(7.0f), theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y)),
                      std::max(4.0f, chevX - cv.d(8.0f) - p0.x - cv.d(7.0f)), type == RmEmpty ? cv.c.textDim : cv.c.textHi, rackModuleName(type));
  ImGui::PopFont();
  if (ImGui::BeginPopup("##modlist")) {
    for (int k = 0; k < RmCount; ++k)
      if (ImGui::Selectable(rackModuleName(k), k == type) && k != type) setPluginState(a, t, withModule(st, s, k), "Change rack module");
    ImGui::EndPopup();
  }
  ImGui::PopID();
  (void)tone;
}

// ---------------------------------------------------------------- guitar rack
void chainCard(App& a, const PluginTarget& t, const dk::Canvas& cv, const PluginState& st, const Tones& K, float x, float y, float w, float h, float in, float out) {
  dk::cardHead(cv, x, y, w, h, tr("Signal chain"), K.drive, tr("LEFT TO RIGHT"));
  const float cw = (w - 20 - 2 * 18) / 3.0f, ch = 50;
  for (int s = 0; s < kRackSlots; ++s) {
    const int type = std::clamp(ui::ival(st, rkParam(s, RsType)), 0, RmCount - 1);
    const bool on = ui::val(st, rkParam(s, RsOn)) >= 0.5f && type != RmEmpty;
    const float cx = x + 10 + static_cast<float>(s % 3) * (cw + 18), cy = y + 34 + static_cast<float>(s / 3) * (ch + 10);
    const ImU32 tone = moduleTone(type, K);
    ImGui::PushID(900 + s);
    const ImVec2 p0 = cv.p(cx, cy), p1 = cv.p(cx + cw, cy + ch);
    ImGui::SetCursorScreenPos(p0);
    const int pon = rkParam(s, RsOn);
    const bool click = ImGui::InvisibleButton("##chip", cv.sz(cw, ch));
    gsf::live::item(("slots/slot[#slot:" + std::to_string(s + 1) + "]").c_str());
    if (a11ytree::collecting()) {  // K-475 A8g: the click bypasses the module
      a11ytree::node(a11y::Role::Toggle, keycaps::fill(i18n::N_("Slot %s"), {std::to_string(s + 1)}) + ": " + rackModuleName(type));
      a11ytree::states(static_cast<uint16_t>((on ? a11y::state::Pressed : 0) | (type == RmEmpty ? a11y::state::Disabled : 0)));
    }
    const bool hov = ImGui::IsItemHovered();
    audit::bindControl(t.pid(pon));
    pui::paramMenuItem(a, t.pid(pon));
    if (click && type != RmEmpty) a.doc.setParam(t.pid(pon), on ? 0.0 : 1.0, false);
    if (hov) a.setHint(keycaps::fill(on ? i18n::N_("Slot %s: %s  (on, click to bypass)") : i18n::N_("Slot %s: %s  (off, click to switch on)"),
                              {std::to_string(s + 1), rackModuleName(type)}));
    if (on) dk::litFace(cv, p0, p1, tone);
    else dk::plainFace(cv, p0, p1, hov);
    char nm[48];
    std::snprintf(nm, sizeof nm, "%d  %s", s + 1, rackModuleName(type));
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(10.0f));
    theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(10.0f), cv.p(cx + 8, cy + 7), cv.d(cw - 16), on ? cv.c.textHi : cv.c.textDim, nm);
    ImGui::PopFont();
    const float mix = ui::val(st, rkParam(s, RsMix));
    if (type != RmEmpty) {
      cv.dl->AddRectFilled(cv.p(cx + 8, cy + 34), cv.p(cx + cw - 8, cy + 38), cv.c.fieldBg, cv.d(1.5f));
      cv.dl->AddRectFilled(cv.p(cx + 8, cy + 34), cv.p(cx + 8 + (cw - 16) * mix, cy + 38), on ? tone : cv.c.textFaint, cv.d(1.5f));
      dk::tag(cv, cx + cw - 8, cy + 21, on ? pct(mix).c_str() : tr("off"), on ? cv.c.text : cv.c.textDim, true);
    }
    ImGui::PopID();
    if (s % 3 < 2) {  // flow arrow to the next slot
      const ImVec2 m = cv.p(cx + cw + 9, cy + ch * 0.5f);
      const float r = cv.d(3.5f);
      cv.dl->AddTriangleFilled(ImVec2(m.x - r, m.y - r), ImVec2(m.x - r, m.y + r), ImVec2(m.x + r, m.y), cv.c.textDim);
    }
  }
  dk::levelField(cv, x + 10, y + h - 34, (w - 28) * 0.5f, 24, tr("In"), in, K.io);
  dk::levelField(cv, x + 18 + (w - 28) * 0.5f, y + h - 34, (w - 28) * 0.5f, 24, tr("Out"), out, K.dyn);
}

// The tone filters of the running chain (amp tone stack and cabinet, graphic EQ), each switched-on slot's response
// summed from the engine's own designs, over the live output spectrum.
void toneCard(App& a, const PluginTarget& t, const dk::Canvas& cv, const PluginState& st, const Tones& K, float x, float y, float w, float h) {
  dk::cardHead(cv, x, y, w, h, tr("Tone of the chain"), K.tone, tr("FILTERS OF THE ON SLOTS, OVER THE OUTPUT"));
  auto [p0, p1] = dusk::well(cv, x + 10, y + 32, w - 20, h - 42);
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;
  const float top = p0.y + cv.d(10.0f), bot = p1.y - cv.d(16.0f);
  const float lx0 = p0.x + cv.d(28.0f), lx1 = p1.x - cv.d(6.0f);
  auto Y = [&](double db) { return top + static_cast<float>((18.0 - std::clamp(db, -30.0, 18.0)) / 48.0) * (bot - top); };
  for (double g : {12.0, 0.0, -12.0, -24.0}) {
    cv.dl->AddLine(ImVec2(lx0, Y(g)), ImVec2(lx1, Y(g)), g == 0 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
    char b[8];
    std::snprintf(b, sizeof b, "%+.0f", g);
    dk::tag(cv, (lx0 - cv.o.x) / cv.s - 4, (Y(g) - cv.o.y) / cv.s - 6, g == 0 ? "0" : b, cv.c.textDim, true);
  }
  for (double hz : {50.0, 100.0, 300.0, 1000.0, 3000.0, 10000.0}) {
    const float gx = pui::freqToX(hz, lx0, lx1 - lx0);
    cv.dl->AddLine(ImVec2(gx, top), ImVec2(gx, bot), cv.c.gridSub, 1.0f);
    char b[8];
    if (hz >= 1000) std::snprintf(b, sizeof b, "%.0fk", hz / 1000.0);
    else std::snprintf(b, sizeof b, "%.0f", hz);
    dk::tag(cv, (gx - cv.o.x) / cv.s - dk::tagWidth(cv, b) * 0.5f, (bot - cv.o.y) / cv.s + 2, b, cv.c.textDim);
  }
  // Output spectrum (real audio) under the curve.
  constexpr int N = 120;
  float db[N];
  pui::spectrum(t.tap(a), t.key() ^ 0x5241ull, N, db, sr);
  ImVec2 sp[N];
  bool any = false;
  for (int i = 0; i < N; ++i) {
    const float v = std::clamp((db[i] + 90.0f) / 90.0f, 0.0f, 1.0f);
    any = any || v > 0.01f;
    sp[i] = ImVec2(lx0 + (lx1 - lx0) * (static_cast<float>(i) + 0.5f) / N, bot - v * (bot - top));
  }
  if (any) dusk::fillUnder(cv.dl, sp, N, bot, theme::withAlpha(cv.c.textDim, 1.0f), 0.18f, 0.0f, top);
  // Response of the switched-on slots' filters.
  constexpr int M = 160;
  ImVec2 pts[M];
  int active = 0;
  for (int s = 0; s < kRackSlots; ++s) {
    const int type = std::clamp(ui::ival(st, rkParam(s, RsType)), 0, RmCount - 1);
    if (ui::val(st, rkParam(s, RsOn)) >= 0.5f && (type == RmAmp || type == RmEq)) ++active;
  }
  for (int i = 0; i < M; ++i) {
    const float xx = lx0 + (lx1 - lx0) * static_cast<float>(i) / (M - 1);
    const double hz = pui::xToFreq(xx, lx0, lx1 - lx0);
    double sum = 0;
    for (int s = 0; s < kRackSlots; ++s) {
      const int type = std::clamp(ui::ival(st, rkParam(s, RsType)), 0, RmCount - 1);
      if (ui::val(st, rkParam(s, RsOn)) < 0.5f || (type != RmAmp && type != RmEq)) continue;
      double k[kRackKnobs];
      for (int j = 0; j < kRackKnobs; ++j) k[j] = std::clamp(static_cast<double>(ui::val(st, rkParam(s, RsK0 + j))), 0.0, 1.0);
      const double mix = std::clamp(static_cast<double>(ui::val(st, rkParam(s, RsMix))), 0.0, 1.0);
      // A slot's mix blends its output with its input: the magnitude of the blend is drawn as the filters' gain
      // at full mix, faded toward 0 dB by the mix (the phase of the blend is not drawn).
      const double g = std::pow(10.0, rackToneDb(type, k, hz, sr) / 20.0);
      sum += 20.0 * std::log10(std::max(1e-6, 1.0 - mix + mix * g));
    }
    pts[i] = ImVec2(xx, Y(sum));
  }
  if (active > 0) {
    dusk::fillUnder(cv.dl, pts, M, Y(0.0), K.tone, 0.18f, 0.02f, top);
    dusk::glowPoly(cv.dl, pts, M, K.tone, cv.d(1.8f), cv.c.dark);
  } else {
    dk::tag(cv, x + 46, y + 48, tr("No amp or graphic EQ slot is on: the chain's filters are flat"), cv.c.textDim);
    ImVec2 flat[2] = {ImVec2(lx0, Y(0.0)), ImVec2(lx1, Y(0.0))};
    cv.dl->AddPolyline(flat, 2, theme::withAlpha(K.tone, 0.6f), 0, cv.d(1.4f));
  }
}

// The output stage (output gain, then the soft clip or none): output against input amplitude.
void outputCard(App& a, const PluginTarget& t, const dk::Canvas& cv, const PluginState& st, const Tones& K, float x, float y, float w, float h) {
  const bool soft = ui::val(st, RkSoftClip) >= 0.5f;
  dk::cardHead(cv, x, y, w, h, tr("Output stage"), K.drive, soft ? tr("SOFT CLIP") : tr("NO CLIP"));
  auto [p0, p1] = dusk::well(cv, x + 10, y + 32, w - 20, 86);
  const float mid = (p0.y + p1.y) * 0.5f, hh = (p1.y - p0.y) * 0.5f - cv.d(6.0f);
  const float x0 = p0.x + cv.d(6.0f), x1 = p1.x - cv.d(6.0f);
  cv.dl->AddLine(ImVec2(x0, mid), ImVec2(x1, mid), cv.c.gridSub, 1.0f);
  cv.dl->AddLine(ImVec2((x0 + x1) * 0.5f, p0.y + cv.d(4.0f)), ImVec2((x0 + x1) * 0.5f, p1.y - cv.d(4.0f)), cv.c.gridSub, 1.0f);
  const double og = std::pow(10.0, ui::val(st, RkOutput) / 20.0);
  ImVec2 pts[97], unity[2];
  for (int i = 0; i <= 96; ++i) {
    const double xin = -1.5 + 3.0 * i / 96.0;
    double yv = xin * og;
    yv = soft ? softSat(yv, 0.7, 1.0) : std::clamp(yv, -16.0, 16.0);
    pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / 96.0f, mid - static_cast<float>(std::clamp(yv / 1.5, -1.0, 1.0)) * hh);
  }
  unity[0] = ImVec2(x0, mid + hh), unity[1] = ImVec2(x1, mid - hh);
  dusk::dashedLine(cv.dl, unity[0], unity[1], cv.c.gridLine, cv.d(3.0f), cv.d(3.0f));
  dusk::glowPoly(cv.dl, pts, 97, K.drive, cv.d(1.6f), cv.c.dark);
  dusk::tintKnob(a, t, cv, RkInput, x + w * 0.25f, y + 126, 36, tr("Input"), 90, K.io);
  dusk::tintKnob(a, t, cv, RkOutput, x + w * 0.75f, y + 126, 36, tr("Output"), 90, K.drive);
}

void pedalCard(App& a, const PluginTarget& t, const dk::Canvas& cv, const PluginState& st, const Tones& K, int s, float x, float y, float w, float h) {
  const int type = std::clamp(ui::ival(st, rkParam(s, RsType)), 0, RmCount - 1);
  const bool on = ui::val(st, rkParam(s, RsOn)) >= 0.5f && type != RmEmpty;
  const ImU32 tone = moduleTone(type, K);
  ImGui::PushID(s);
  dusk::card(cv, x, y, w, h, on);
  dusk::cardStripe(cv, x, y, w, on ? tone : cv.c.textFaint);
  char num[12];  // (any int)
  std::snprintf(num, sizeof num, "%d", s + 1);
  dk::badge(cv, x + 8, y + 10, 20, 22, num, tone, on);
  moduleField(a, t, cv, st, s, x + 32, y + 10, w - 74, 22, tone);  // K-544 (batch 4): 8 px before the power switch
  if (type != RmEmpty) dk::toggleTone(a, t, cv, rkParam(s, RsOn), x + w - 34, y + 10, 26, 22, "", true, tone);
  if (type == RmEmpty) {
    dk::note(cv, x + 10, y + 44, w - 20, h - 130, tr("Empty slot"), tr("pick a module above"));
  } else {
    const float cw = (w - 16) / 2.0f;
    for (int k = 0; k < kRackKnobs; ++k) {
      const char* lbl = rackKnobLabel(type, k);
      if (!lbl) continue;
      const float cx = x + 8 + cw * (static_cast<float>(k % 2) + 0.5f), ky = y + 44 + static_cast<float>(k / 2) * 74;
      const int param = rkParam(s, RsK0 + k);
      dusk::tintKnob(a, t, cv, param, cx, ky, 34, tr(std::strcmp(lbl, "Time") == 0 ? C_("duration", "Time") : lbl), cw - 4, on ? tone : cv.c.textDim, false, [type, k](double v) {
        char b[32];
        rackKnobText(type, k, v, b, sizeof b);
        return std::string(b);
      });
    }
  }
  const float fy = y + h - 76;
  dk::rule(cv, x + 8, fy, w - 16);
  if (type != RmEmpty) dusk::valueBar(a, t, cv, rkParam(s, RsMix), x + 8, fy + 8, w - 16, 26, tr("Slot mix"), on ? tone : cv.c.textDim, pct, !on);
  const bool leftHit = dk::button(a, cv, "##left", x + 8, fy + 42, 64, 24, tr("< Move"), s > 0, false, 0, "Move this module one slot to the left"); gsf::live::item(("slots/slot[#slot:" + std::to_string(s + 1) + "]/moveLeft").c_str()); if (leftHit)
    setPluginState(a, t, swapped(st, s, s - 1), "Move rack module");
  const bool rightHit = dk::button(a, cv, "##right", x + w - 72, fy + 42, 64, 24, tr("Move >"), s + 1 < kRackSlots, false, 0, "Move this module one slot to the right"); gsf::live::item(("slots/slot[#slot:" + std::to_string(s + 1) + "]/moveRight").c_str()); if (rightHit)
    setPluginState(a, t, swapped(st, s, s + 1), "Move rack module");
  ImGui::PopID();
}

void guitarRack(App& a, const PluginTarget& t, const dk::Canvas& cv, const PluginState& st, const Tones& K, float in, float out) {
  chainCard(a, t, cv, st, K, 12, 44, 330, 196, in, out);
  toneCard(a, t, cv, st, K, 350, 44, 458, 196);
  outputCard(a, t, cv, st, K, 816, 44, 220, 196);
  const float pw = (kW - 24 - 5 * 8) / kRackSlots;
  for (int s = 0; s < kRackSlots; ++s) pedalCard(a, t, cv, st, K, s, 12 + static_cast<float>(s) * (pw + 8), 248, pw, 360);
}

// ---------------------------------------------------------------- module rack
const char* const kKinds[4] = {"Distortion", "Filter", "Chorus", "Cabinet"};
const char* const kAlgos[18] = {"Tube drive", "Hard clip", "Soft clip", "Tanh",       "Exp curve", "Flat top", "Cubic",     "Log",      "Soft sat",
                                "Elastic",    "Band",      "Sine crush", "Bit crush", "Bit jam",   "Folder",   "Aperture",  "Abrasive", "Crusher"};
const char* const kFilters[22] = {"LP 6",    "HP 6",    "LP 12",   "HP 12",   "BP 12",  "LP 24",   "HP 24",   "Notch",   "LP 12 B", "BP 12 B",   "HP 12 B",
                                  "LP 24 B", "Peak",    "Comb +",  "Comb -",  "Vowel",  "Phase 1", "Phase 2", "Phase 3", "Low shelf", "High shelf", "All pass"};
struct KnobSpec {
  int p;
  const char* label;
};
// Controls of a distortion algorithm (raw parameter, label).
int algoKnobs(int algo, KnobSpec* out) {
  static const KnobSpec od[6] = {{0, "Band"}, {1, "Colour"}, {2, "Drive"}, {3, "Level"}, {4, "Tone"}, {5, "Boost"}};
  static const KnobSpec fd[5] = {{16, "Pre"}, {17, "Thres"}, {18, "Post"}, {19, "Mix"}, {20, "Type"}};
  static const KnobSpec sc[2] = {{21, "Thres"}, {22, "Post"}};
  static const KnobSpec sh[5] = {{23, "Drive"}, {24, "Asym"}, {25, "Wet"}, {26, "Dry"}, {27, "Filter"}};
  static const KnobSpec wf[4] = {{6, "Drive"}, {7, C_("crossover frequency", "Split")}, {8, "Asym"}, {9, "Thres"}};
  static const KnobSpec ap[6] = {{10, "Drive"}, {11, C_("crossover frequency", "Split")}, {12, "Asym"}, {13, "Thres"}, {14, "Warp"}, {15, "Mode"}};
  static const KnobSpec ab[6] = {{28, "Drive"}, {29, "Gate"}, {30, "Mix"}, {31, "Level"}, {32, "Noise"}, {33, "Filter"}};
  static const KnobSpec cr[2] = {{34, "Rate"}, {35, "Bits"}};
  const KnobSpec* src = sh;
  int n = 5;
  if (algo == 0) src = od, n = 6;
  else if (algo == 1) src = fd, n = 5;
  else if (algo == 2) src = sc, n = 2;
  else if (algo == 14) src = wf, n = 4;
  else if (algo == 15) src = ap, n = 6;
  else if (algo == 16) src = ab, n = 6;
  else if (algo == 17) src = cr, n = 2;
  for (int i = 0; i < n; ++i) out[i] = src[i];
  return n;
}

// Knob text of a stored value: its place in the range for wide ranges, the value itself otherwise.
std::function<std::string(double)> rangeFmt(App& a, const PluginTarget& t, int param) {
  auto d = describeParam(a.doc.song(), t.pid(param));
  const double lo = d ? d->min : 0.0, hi = d ? d->max : 1.0;
  return [lo, hi](double v) {
    char b[24];
    if (hi - lo >= 100.0) std::snprintf(b, sizeof b, "%.0f%%", 100.0 * (v - lo) / (hi - lo));
    else if (hi - lo <= 1.0) std::snprintf(b, sizeof b, "%.0f%%", 100.0 * (v - lo) / (hi - lo));
    else std::snprintf(b, sizeof b, "%.0f", v);
    return std::string(b);
  };
}

void knobGrid(App& a, const PluginTarget& t, const dk::Canvas& cv, const KnobSpec* ks, int n, int base, float x, float y, float w, ImU32 tone) {
  const float cw = w / 3.0f;
  for (int i = 0; i < n; ++i) {
    const float cx = x + cw * (static_cast<float>(i % 3) + 0.5f), ky = y + static_cast<float>(i / 3) * 66;
    dusk::tintKnob(a, t, cv, base + ks[i].p, cx, ky, 32, tr(ks[i].label), cw - 4, tone, false, rangeFmt(a, t, base + ks[i].p));
  }
}

void modulePanel(App& a, const PluginTarget& t, const dk::Canvas& cv, const PluginState& st, const Tones& K, int m, float x, float y, float w, float h) {
  const int count = std::clamp(ui::ival(st, DrCount), 0, kDrModules);
  ImGui::PushID(m);
  char title[24];
  std::snprintf(title, sizeof title, "%s %d", tr("Module"), m + 1);
  if (m >= count) {
    dusk::card(cv, x, y, w, h);
    dusk::cardTitle(cv, x + 10, y + 9, title, false, false);
    dk::note(cv, x + 10, y + 40, w - 20, h - 50, m == count ? tr("Empty: add a module") : tr("Empty"), m == count ? nullptr : tr("add the ones before first"));
    if (m == count && dk::button(a, cv, "##add", x + w * 0.5f - 50, y + h * 0.5f + 28, 100, 26, tr("Add module")))
      a.doc.setParam(t.pid(DrCount), count + 1, false);
    ImGui::PopID();
    return;
  }
  const int kind = std::clamp(ui::ival(st, drParam(m, DmKind)), 0, 3);
  const bool off = ui::ival(st, drParam(m, DmDisabled)) != 0;
  const ImU32 tone = kind == 0 ? K.drive : kind == 1 ? K.tone : kind == 2 ? K.mod : K.time;
  dusk::card(cv, x, y, w, h, !off);
  dusk::cardStripe(cv, x, y, w, off ? cv.c.textFaint : tone);
  dusk::cardTitle(cv, x + 10, y + 9, title, !off, false);
  dk::toggleTone(a, t, cv, drParam(m, DmDisabled), x + w - 70, y + 6, 60, 22, off ? tr("Off") : tr("On"), true, tone, false, true);
  dk::listField(a, t, cv, drParam(m, DmKind), x + 10, y + 36, w - 20, 24, kKinds, 4, tone, tr("Kind"));
  const int base = drParam(m, DmP0);
  const float ky = y + 128;
  if (kind == drack::KDist) {
    dk::listField(a, t, cv, drParam(m, DmAlgo), x + 10, y + 66, w - 20, 24, kAlgos, 18, 0, tr("Shape"));
    static const char* os[5] = {"1x", "2x", "4x", "8x", "16x"};
    dk::listField(a, t, cv, drParam(m, DmOs), x + 10, y + 96, (w - 28) * 0.5f, 24, os, 5, 0, tr("Rate"));
    dk::toggleTone(a, t, cv, drParam(m, DmRemoveDc), x + 18 + (w - 28) * 0.5f, y + 96, (w - 28) * 0.5f, 24, tr("Remove DC"), true, tone);
    KnobSpec ks[6];
    const int n = algoKnobs(std::clamp(ui::ival(st, drParam(m, DmAlgo)), 0, 17), ks);
    knobGrid(a, t, cv, ks, n, base, x + 6, ky, w - 12, tone);
  } else if (kind == drack::KFilter) {
    dk::listField(a, t, cv, drParam(m, DmFilterType), x + 10, y + 66, w - 20, 24, kFilters, 22, 0, tr("Type"));
    static const char* os[3] = {"1x", "2x", "4x"};
    dk::listField(a, t, cv, drParam(m, DmOs), x + 10, y + 96, (w - 28) * 0.5f, 24, os, 3, 0, tr("Rate"));
    dk::toggleTone(a, t, cv, drParam(m, DmFilterOpt), x + 18 + (w - 28) * 0.5f, y + 96, (w - 28) * 0.5f, 24, tr(C_("smoothing", "Smooth")), true, tone);
    static const KnobSpec ks[2] = {{39, "Cutoff"}, {40, "Resonance"}};
    knobGrid(a, t, cv, ks, 2, base, x + 6, ky, w - 12, tone);
  } else if (kind == drack::KChorus) {
    static const char* modes[3] = {"Stereo", "Wide", "Cross"};
    dk::segTone(a, t, cv, drParam(m, DmChorusMode), x + 10, y + 66, w - 20, 24, modes, 3, tone);
    static const KnobSpec ks[6] = {{43, "Delay"}, {44, "Feedback"}, {45, "Speed"}, {46, "Depth"}, {47, "Blur"}, {48, "Colour"}};
    knobGrid(a, t, cv, ks, 6, base, x + 6, ky - 30, w - 12, tone);
  } else {
    static std::vector<std::string> names;
    static std::vector<const char*> ptr;
    if (names.empty()) {
      for (int i = 0; i <= 58; ++i) names.push_back("Cabinet " + std::to_string(i));
      for (auto& s : names) ptr.push_back(s.c_str());
    }
    dk::listField(a, t, cv, drParam(m, DmImpulse), x + 10, y + 66, w - 20, 24, ptr.data(), 59, 0, tr("Model"));
    static const KnobSpec ks[2] = {{41, "Sep in"}, {42, "Sep out"}};
    knobGrid(a, t, cv, ks, 2, base, x + 6, ky - 30, w - 12, tone);
    dk::tag(cv, x + 12, ky + 44, tr("CABINET MODELLED, APPROXIMATE"), cv.c.textDim);
  }
  const float fy = y + h - 78;
  dk::rule(cv, x + 8, fy, w - 16);
  static const KnobSpec io[3] = {{36, "In"}, {37, "Mix"}, {38, "Out"}};
  knobGrid(a, t, cv, io, 3, base, x + 6, fy + 8, w - 12, K.io);
  ImGui::PopID();
}

void moduleRack(App& a, const PluginTarget& t, const dk::Canvas& cv, const PluginState& st, const Tones& K, float in, float out) {
  const float pw = (kW - 24 - 3 * 8) / 4.0f;
  for (int m = 0; m < kDrModules; ++m) modulePanel(a, t, cv, st, K, m, 12 + static_cast<float>(m) * (pw + 8), 44, pw, 360);
  dusk::card(cv, 12, 412, kW - 24, 56);
  const int count = std::clamp(ui::ival(st, DrCount), 0, kDrModules);
  dk::toggleTone(a, t, cv, DrSoftClip, 24, 427, 150, 26, tr("Soft clip output"), true, K.drive);
  if (dk::button(a, cv, "##remove", 184, 427, 150, 26, tr("Remove last module"), count > 0)) a.doc.setParam(t.pid(DrCount), count - 1, false);
  char b[32];
  std::snprintf(b, sizeof b, "%d / %d %s", count, kDrModules, tr("modules in use"));  // count-ok (of the fixed number of modules)
  dk::tag(cv, 346, 435, b, cv.c.textDim);
  dk::levelField(cv, kW - 412, 427, 190, 26, tr("In"), in, K.io);
  dk::levelField(cv, kW - 214, 427, 190, 26, tr("Out"), out, K.dyn);
}

// ---------------------------------------------------------------- pedal board
const char* const kPedals[pedal::TCount] = {"Empty", "Drive", "Chorus", "Flanger", "Phaser", "Reverb", "Echo", "Gate", "EQ", "Comp", "Wobble", "Tube"};
int pedalKnobs(int type, const char** out) {
  static const char* L[pedal::TCount][4] = {{nullptr, nullptr, nullptr, nullptr},  {"Drive", "Comb", "Bass", "Bite"}, {"Width", "Speed", "Depth", nullptr},
                                            {"Width", "Speed", "Depth", nullptr},  {"Speed", "Tune", "Width", "Depth"}, {"Decay", "Damp", "Mix", nullptr},
                                            {C_("duration", "Time"), "Repeats", "Mix", nullptr},   {"Attack", "Release", "Thres", nullptr}, {"Low", "Mid", "Treble", "High"},
                                            {"Thres", "Ratio", "Attack", "Release"}, {"Pitch", "Amp", "Pan", "Rate"},      {"Low", "High", "Gain", nullptr}};
  int n = 0;
  const int ty = std::clamp(type, 0, pedal::TCount - 1);
  for (int k = 0; k < 4; ++k)
    if (L[ty][k]) out[n++] = L[ty][k];
  return n;
}

void pedalBoard(App& a, const PluginTarget& t, const dk::Canvas& cv, const PluginState& st, const Tones& K, float in, float out) {
  const float bw = (kW - 24 - 4 * 8) / 5.0f;
  for (int b = 0; b < pedal::kBoxes; ++b) {
    const float x = 12 + static_cast<float>(b) * (bw + 8), y = 44, h = 300;
    ImGui::PushID(b);
    const int type = std::clamp(pedal::boxType(ui::val(st, PbValue0 + 45 + b)), 0, pedal::TCount - 1);
    const bool on = ui::val(st, PbValue0 + 39 + b) != 0 && type > 0;
    const ImU32 tone = type == 1 || type == 11 ? K.drive : type == 8 ? K.tone : type == 5 || type == 6 ? K.time : type == 7 || type == 9 ? K.dyn : K.mod;
    char title[16];
    std::snprintf(title, sizeof title, "%s %d", tr("Box"), b + 1);
    dusk::card(cv, x, y, bw, h, on);
    dusk::cardStripe(cv, x, y, bw, on ? tone : cv.c.textFaint);
    dusk::cardTitle(cv, x + 10, y + 9, title, on, false);
    if (type > 0) dk::toggleTone(a, t, cv, PbValue0 + 39 + b, x + bw - 70, y + 6, 60, 22, on ? tr("On") : tr("Off"), true, tone);
    dk::listField(a, t, cv, PbValue0 + 45 + b, x + 10, y + 36, bw - 20, 24, kPedals, pedal::TCount, type > 0 ? tone : 0, tr("Type"));
    const char* labels[4];
    const int n = pedalKnobs(type, labels);
    for (int k = 0; k < n; ++k) {
      const float cx = x + bw * (static_cast<float>(k % 2) * 0.5f + 0.25f), ky = y + 80 + static_cast<float>(k / 2) * 100;
      dusk::tintKnob(a, t, cv, PbValue0 + 13 + 5 * b + k, cx, ky, 42, tr(labels[k]), bw * 0.5f - 6, on ? tone : cv.c.textDim, false, pct);
    }
    if (n == 0) dk::note(cv, x + 10, y + 74, bw - 20, h - 90, tr("Empty box"), tr("pick a type above"));
    ImGui::PopID();
  }
  // Board strip: input / output, cabinet, EQ.
  dk::cardHead(cv, 12, 352, kW - 24, 256, tr("Board"), K.io, nullptr);
  dusk::tintKnob(a, t, cv, PbValue0 + 0, 62, 384, 44, tr("Input"), 90, K.io, false, pct);
  dusk::tintKnob(a, t, cv, PbValue0 + 1, 152, 384, 44, tr("Output"), 90, K.drive, false, pct);
  {
    static std::vector<std::string> names;
    static std::vector<const char*> ptr;
    if (names.empty()) {
      names.push_back("No cabinet");
      for (int i = 1; i <= 20; ++i) names.push_back("Cabinet " + std::to_string(i));
      for (auto& s : names) ptr.push_back(s.c_str());
    }
    dk::tag(cv, 24, 466, tr("CABINET, MODELLED"), cv.c.textDim);
    dk::listField(a, t, cv, PbValue0 + 11, 24, 482, 176, 26, ptr.data(), 21, K.time);
  }
  dk::levelField(cv, 24, 528, 176, 24, tr("In"), in, K.io);
  dk::levelField(cv, 24, 560, 176, 24, tr("Out"), out, K.dyn);
  dk::toggleTone(a, t, cv, PbValue0 + 2, 230, 384, 90, 26, tr("EQ on"), true, K.tone);
  const bool eqOn = ui::val(st, PbValue0 + 2) != 0;
  static const char* bands[8] = {"125", "250", "500", "1k", "2k", "4k", "8k", "16k"};
  auto eqDb = [](double v) {
    const double g = 2.0 * v - 1, db = 18 * g * std::fabs(g);
    char b[16];
    std::snprintf(b, sizeof b, "%+.1f", db);
    return std::string(b);
  };
  const float fx0 = 360, fw = (kW - 24 - fx0 - 20) / 8.0f;
  for (int k = 0; k < 8; ++k)
    dk::vFader(a, t, cv, PbValue0 + 3 + k, fx0 + fw * (static_cast<float>(k) + 0.5f), 388, 150, bands[k], fw - 4, eqOn ? K.tone : cv.c.textDim, eqDb);
  dk::tag(cv, 230, 422, eqOn ? tr("EIGHT BANDS, dB") : tr("EQ IS OFF"), cv.c.textDim);
}

// B2: the rack model and (guitar rack) the soft clip and oversampling on the plugin header row.
const char* const kModels[3] = {i18n::N_("Guitar rack"), i18n::N_("Module rack"), i18n::N_("Pedal board")};
const char* const kOsLabels[3] = {i18n::N_("Off"), i18n::N_("2x"), i18n::N_("4x")};
pui::HeaderParts ampRackHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  const PluginState* sp = t.state(a.doc.song());
  const bool guitar = sp && std::clamp(ui::ival(*sp, RkModel), 0, 2) == 0;
  p.switchesW = hb2::total({hb2::segW(nullptr, kModels, 3), guitar ? hb2::togW(i18n::N_("Soft clip")) : 0.0f, guitar ? hb2::segW(i18n::N_("Oversample"), kOsLabels, 3) : 0.0f});
  p.switches = [](App& a2, const PluginTarget& t2) {
    const PluginState* s2 = t2.state(a2.doc.song());
    if (!s2) return;
    hb2::Row r;
    hb2::seg(a2, t2, r, RkModel, nullptr, kModels, 3, i18n::N_("Rack model: guitar rack, module rack or pedal board"));
    if (std::clamp(ui::ival(*s2, RkModel), 0, 2) != 0) return;
    hb2::tog(a2, t2, r, RkSoftClip, i18n::N_("Soft clip"), i18n::N_("Soft clip output"));
    hb2::seg(a2, t2, r, RkOversample, i18n::N_("Oversample"), kOsLabels, 3);
  };
  return p;
}
const pui::HeaderPartsReg kAmpRackHeader(kType, ampRackHeader);

}  // namespace

void editorAmpRack(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const int model = std::clamp(ui::ival(st, RkModel), 0, 2);
  ImGui::PushID(kType);
  // B2: under the plugin header the band's switches are on its row (ampRackHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  const float edH = model == 1 ? 480.0f : kH;
  const dk::Canvas cv = dusk::begin(width, kW, edH, hdr ? 40.0f : 0.0f);
  const Tones K = tones(cv);
  float in = -120.0f, out = -120.0f;
  if (auto rt = ui::runtime(a, t)) in = rt->input.load(), out = rt->meter.load();
  if (!hdr) {
    dk::titleBand(a, cv, kType, 0, 0, kW, 720);
    static const char* models[3] = {"Guitar rack", "Module rack", "Pedal board"};
    dk::tag(cv, 324, 15, tr("MODEL"), cv.c.textDim, true);
    dk::segTone(a, t, cv, RkModel, 332, 8, 360, 24, models, 3, cv.c.hot);
    if (model == 0) {
      dk::toggleTone(a, t, cv, RkSoftClip, 704, 8, 120, 24, tr("Soft clip"), true, K.dyn);
      dk::tag(cv, 920, 15, tr("OVERSAMPLE"), cv.c.textDim, true);
      static const char* os[3] = {"Off", "2x", "4x"};
      dk::segTone(a, t, cv, RkOversample, 926, 8, 110, 24, os, 3, K.tone);
    }
  }
  if (model == 0) guitarRack(a, t, cv, st, K, in, out);
  else if (model == 1) moduleRack(a, t, cv, st, K, in, out);
  else pedalBoard(a, t, cv, st, K, in, out);
  hb2::trace(t, kType, cv.p(0, hdr ? 40.0f : 0.0f).y, cv.p(0, edH).y);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::dynamics
