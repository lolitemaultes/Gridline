// Gridline — Abacus (gl.pads) editor in Dusk Grid Visual-First Option A layout (K-401 Batch 5).
// 1040 x 666 theme-compliant Dusk Grid layout preserving 100% of all 1,731 real parameters
// across 32 pads (Banks A & B), up to 64 data layers, multi-point Volume/Pan envelopes + AHDSR,
// choke routing, click-height velocity audition, live keylight flashes, and GL_FILE drag-and-drop:
//   Top Global Strip (y=8, h=32): Base Note, Vel->Lvl, Master Vol, Bank A / Bank B, 32 PADS badge, L/R meters
//   Left Column (w=346):
//     - Glowing 4x4 Velocity Pad Matrix (Pad 1 bottom-left..Pad 16 top-right) with category accents,
//       inline level/activity bars, choke & mute/solo badges, layer dots, and drag-and-drop loading
//     - 16-Pad Live Mixer Meters & Choke Group Map
//   Right Column (w=660):
//     - Selected Pad Inspector Card (Level, Pan, Tune, Start knobs; Mute, Solo, Reverse, One Shot,
//       Vel Scale toggles; Note, Cut, Cut By, Layer Mode fields; prev/next pad steppers)
//     - Dual Visualisers: Selected Layer Waveform (trim curtains, drag handles, Load, Rev) +
//       Pad Envelope (Volume/Pan tabs, Multi-Pt Env toggle, live AHDSR or interactive spline, 5 AHDSR knobs)
//     - 4-Layer Velocity Matrix (Create/Delete/Up/Down/Spread Even/Lock, 0-127 Audition Strip,
//       scrollable 4-row matrix supporting L1-L4 param layers and L5-L64 data layers)
#include "GsfLive.h"
#include "DuskGridUi.h"
#include "LayoutAudit.h"
#include "KeyLight.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>
#include "../core/I18n.h"
#include "../core/Platform.h"
#include "../core/PluginParams.h"
#include "../engine/Slicing.h"
#include "HeaderPartsTable.h"
#include "PluginEditorsB2.h"
#include "PluginEditorsCommon.h"
#include "../core/PluginBrand.h"
#include "UrlImportUi.h"
#include "../core/ClampSafe.h"
#include "../core/KeyCaps.h"

namespace gl {

bool drawPadsEditorJ2(App& a, const PluginTarget& t, float width);

namespace {

using namespace pp;
namespace fs = std::filesystem;

constexpr float kFpcW = 1040.0f, kFpcH = 666.0f;

struct FpcUi {
  int pad = 0, layer = 0, envTab = 0, bank = 0, scroll = 0;
  int dragPoint = -1, dragRange = -1, dragTrim = 0;
  int testVel = 84;
  bool lockLayers = false;
};
std::map<uint64_t, FpcUi> fpcUi;

// ---- layer list of a pad (layers 1..4 in parameters, 5..64 in PluginState::data)
struct LayerInfo {
  std::string path;
  int lo = 0, hi = 127;
  float level = 1, pan = 0, tune = 0, start = 0, end = 1;
  bool reverse = false;
};

std::vector<LayerInfo> readLayers(const PluginState& st, int pad) {
  std::vector<LayerInfo> out;
  const int n = std::max(kPadLayers, padLayerCount(st.data, pad));
  int last = -1;
  std::vector<LayerInfo> all(static_cast<size_t>(n));
  for (int l = 0; l < n; ++l) {
    LayerInfo& L = all[static_cast<size_t>(l)];
    L.path = padSamplePath(st.data, pad, l);
    bool on = false;
    if (l < kPadLayers) {
      on = ed::bval(st, padL(pad, l, LayEnabled), l == 0);
      L.lo = ed::ival(st, padL(pad, l, LayVelLow));
      L.hi = ed::ival(st, padL(pad, l, LayVelHigh), 127);
      L.level = ed::val(st, padL(pad, l, LayLevel), 1.0f);
      L.pan = ed::val(st, padL(pad, l, LayPan));
      L.tune = ed::val(st, padL(pad, l, LayTune));
      L.reverse = ed::bval(st, padL(pad, l, LayReverse));
      L.start = ed::val(st, padL(pad, l, LayStart));
      L.end = ed::val(st, padL(pad, l, LayEnd), 1.0f);
    } else {
      PadLayerX x;
      on = parsePadLayer(padDataGet(st.data, "S" + std::to_string(pad + 1) + "." + std::to_string(l + 1)), x);
      L.lo = x.lo, L.hi = x.hi, L.level = x.level, L.pan = x.pan, L.tune = x.tune, L.reverse = x.reverse;
    }
    const bool hasSample = L.path != "none" && !(L.path.empty() && (l > 0 || pad >= kPads));
    if (on && hasSample) last = l;
    if (!on) L.path = "none";
  }
  for (int l = 0; l <= last; ++l) out.push_back(all[static_cast<size_t>(l)]);
  return out;
}

void writeLayers(PluginState& st, int pad, const std::vector<LayerInfo>& ls) {
  const int before = std::max(kPadLayers, padLayerCount(st.data, pad));
  const int n = std::max(before, static_cast<int>(ls.size()));
  for (int l = 0; l < n; ++l) {
    const bool have = l < static_cast<int>(ls.size());
    const LayerInfo L = have ? ls[static_cast<size_t>(l)] : LayerInfo{"none"};
    const std::string sKey = "S" + std::to_string(pad + 1) + "." + std::to_string(l + 1);
    if (l < kPadLayers) {
      auto setp = [&](int k, double v) {
        if (static_cast<size_t>(k) < st.params.size()) st.params[static_cast<size_t>(k)] = static_cast<float>(v);
      };
      setp(padL(pad, l, LayEnabled), have ? 1 : 0);
      setp(padL(pad, l, LayVelLow), L.lo);
      setp(padL(pad, l, LayVelHigh), L.hi);
      setp(padL(pad, l, LayLevel), L.level);
      setp(padL(pad, l, LayPan), L.pan);
      setp(padL(pad, l, LayTune), L.tune);
      setp(padL(pad, l, LayReverse), L.reverse ? 1 : 0);
      setp(padL(pad, l, LayStart), L.start);
      setp(padL(pad, l, LayEnd), L.end);
      st.data = setPadSamplePath(st.data, pad, l, have ? L.path : "none");
    } else if (have) {
      PadLayerX x;
      x.lo = L.lo, x.hi = L.hi, x.level = L.level, x.pan = L.pan, x.tune = L.tune, x.reverse = L.reverse;
      st.data = padDataSet(st.data, sKey, formatPadLayer(x));
      st.data = setPadSamplePath(st.data, pad, l, L.path);
    } else {
      st.data = padDataSet(st.data, sKey, "");
      st.data = padDataSet(st.data, "L" + std::to_string(pad + 1) + "." + std::to_string(l + 1), "");
    }
  }
}

std::string padName(const PluginState& st, int pad) {
  std::string n = padDataGet(st.data, "N" + std::to_string(pad + 1));
  if (!n.empty()) return n;
  std::string path = padSamplePath(st.data, pad, 0);
  if (path == "none") return std::string();
  if (path.empty()) {
    static const char* kPrettyBuiltin[8] = {"Kick", "Snare", "Clap", "Closed Hat", "Open Hat", "Low Tom", "High Tom", "Rim"};
    if (pad >= 0 && pad < 8 && static_cast<size_t>(pad) < builtinKit().size()) return kPrettyBuiltin[pad];
    return pad < kPads && static_cast<size_t>(pad) < builtinKit().size() ? builtinKit()[static_cast<size_t>(pad)] : std::string();
  }
  return fs::path(path).stem().string();
}

SamplePtr layerSample(const PluginState& st, int pad, int layer) {
  std::string path = padSamplePath(st.data, pad, layer);
  if (path == "none") return nullptr;
  if (path.empty()) {
    if (layer != 0 || pad >= kPads || static_cast<size_t>(pad) >= builtinKit().size()) return nullptr;
    path = "builtin:" + builtinKit()[static_cast<size_t>(pad)];
  }
  return sampleCache().get(path);
}

ImU32 padCategoryCol(const dusk::Palette& C, int pad) {
  const ImU32 purple = theme::litRole(theme::role::kLfo[0]);
  const ImU32 rose = theme::litRole(theme::role::kLfo[7]);
  switch (pad % kPads) {
    case 0:
    case 1: return C.hot;
    case 2:
    case 7:
    case 9: return rose;
    case 3:
    case 4:
    case 10:
    case 11: return C.mod;
    case 5:
    case 6: return C.accent;
    case 8:
    case 13:
    case 15: return purple;
    default: return C.led;
  }
}

ImU32 padColour(const PluginState& st, const dusk::Palette& C, int pad) {
  std::string c = padDataGet(st.data, "C" + std::to_string(pad + 1));
  if (c.size() == 6) {
    const uint32_t hex = static_cast<uint32_t>(std::strtoul(c.c_str(), nullptr, 16));
    return theme::litRole(hex);
  }
  return padCategoryCol(C, pad);
}

int padNoteOf(const PluginState& st, int k) {
  const int n = ed::ival(st, padE(k, PadNote), -1);
  return n >= 0 ? n : ed::ival(st, PadsBaseNote, 60) + k;
}

void openSample(App& a, const char* title, std::function<void(const std::string&)> ok) {
  a.fileDialog = {};
  a.fileDialog.open = true;
  a.fileDialog.title = title;
  const char* h = gl::platform::homeEnv();
  a.fileDialog.dir = h ? h : ".";
  a.fileDialog.exts = audioFileExtensions();
  a.fileDialog.onOk = std::move(ok);
}

std::string fmtMsSec(double sec) {
  char b[20];
  if (sec < 0.0005) std::snprintf(b, sizeof b, "0 ms");
  else if (sec < 1.0) std::snprintf(b, sizeof b, "%.0f ms", sec * 1000.0);
  else std::snprintf(b, sizeof b, "%.1f s", sec);
  return std::string(b);
}

std::string fmtPanStr(double v) {
  if (std::fabs(v) < 0.005) return "C";
  char b[16];
  std::snprintf(b, sizeof b, v < 0.0 ? "L %.0f%%" : "R %.0f%%", std::fabs(v) * 100.0);
  return std::string(b);
}

std::string fmtTuneStr(double v) {
  char b[16];
  if (std::fabs(v) < 0.05) return "0.0 st";
  std::snprintf(b, sizeof b, "%+.1f st", v);
  return std::string(b);
}

// Theme-compliant action pill button (non-parameter actions: Create, Delete, Load, Bank A/B, etc.)
bool padButton(const dusk::Canvas& cv, const char* id, float x, float y, float w, float h, const char* label,
               bool lit = false, ImU32 litCol = 0, float fontPt = 9.2f, bool withLed = false) {
  const auto& C = cv.c;
  const auto& P = theme::pal();
  const ImU32 ac = litCol ? litCol : C.hot;
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  if (a11ytree::collecting()) {  // K-475 A8f: named as it reads; an icon or arrow is named after the call
    a11ytree::node(a11y::Role::Button, label ? i18n::tr(label) : "");
    if (lit) a11ytree::states(a11y::state::Pressed);
  }
  // K-542: the one switch face (a lit button is the soft tint; no lit edge, no underline, no LED dot)
  const theme::FaceLook l = ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), lit, hov, held, false, ac, "pads::button");
  (void)P, (void)withLed;
  const float fsz = cv.font(std::max(9.0f, fontPt));
  if (label && *label) {
    ImGui::PushFont(lit ? app().fontBold : nullptr, fsz);
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, l.text, label);
    ImGui::PopFont();
  }
  return clicked;
}

// K-544: one segment of a row drawn inside its dusk::segTrack (Bank A | B, Volume Env | Pan Env), true when clicked.
bool padSegButton(const dusk::Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool lit, ImU32 litCol,
                  float fontPt, const char* group) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  if (a11ytree::collecting()) {  // K-475: one of a row, named as it reads, with the row's name and whether it is the one shown
    a11ytree::node(a11y::Role::Radio, i18n::tr(label), i18n::tr(group));
    a11ytree::states(lit ? a11y::state::Selected : 0);
  }
  const bool hov = ImGui::IsItemHovered();
  const theme::FaceLook l = dusk::segCell(cv, p0, p1, lit, hov, litCol ? litCol : cv.c.hot, "pads::seg");
  const float fsz = cv.font(std::max(9.0f, fontPt));
  ImGui::PushFont(lit ? app().fontBold : nullptr, fsz);
  const std::string shown = theme::fitTextAt(ImGui::GetFont(), fsz, label, std::max(4.0f, p1.x - p0.x - cv.d(6.0f)));
  theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, l.text, shown.c_str());
  ImGui::PopFont();
  return clicked;
}

// Theme-compliant illuminated toggle pill with custom active tint (e.g. Mute rose, Solo green, Vel Scale cyan).
bool padTogglePill(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h,
                   const char* label, ImU32 activeCol, bool withLed = false) {
  if (withLed) {  // K-542 (user 2026-12-17): no LED-dot switch: an [Off | On] pair beside the name
    dusk::OnOffOpts o;
    o.accent = activeCol;
    return dusk::onOff(a, t, cv, param, x, y, w, h, label, o);
  }
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  ImGui::PushID(param);
  const auto& C = cv.c;
  const auto& P = theme::pal();
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##ptog", ImVec2(p1.x - p0.x, p1.y - p0.y));
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
  if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  // K-542: the one switch face (the tint in the section's colour when on; no lit edge, no underline)
  const theme::FaceLook l = ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), on, hov, held, false, activeCol ? activeCol : C.hot, "pads::togglePill");
  (void)P;
  const float fsz = cv.font(9.4f);
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, l.text, label);
  ImGui::PopFont();
  if (hov) a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click to switch)") : i18n::N_("%s: off   (click to switch)"), {i18n::trParam(desc->name)}));
  ImGui::PopID();
  return clicked;
}

// Compact draggable value field for table cells (centered mono value over its level).
bool padCellParam(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h,
                  ImU32 accentCol, bool activeRow, const std::function<std::string(double)>& fmt) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double val = *cur;
  const double shown = pui::shownValue(a, pid, val);
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##pcp", ImVec2(p1.x - p0.x, p1.y - p0.y));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamItem(a, pid, *desc, val, 130.0f, false);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const float r = cv.d(3.0f);
  const theme::BarLook look = dusk::barField(cv, p0, p1, r, *desc, norm, accentCol, hov, act, !activeRow, 0, accentCol != 0, &fmt);
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), p0, ImVec2(p1.x, p1.y),
                    look.value, vs.c_str());
  ImGui::PopFont();
  ImGui::PopID();
  return changed;
}

// Draws real audio sample waveform as a filled Dusk Grid stereo envelope inside [p0, p1].
void drawSampleWave(ImDrawList* dl, const Sample* smp, ImVec2 p0, ImVec2 p1, ImU32 col, ImU32 midCol, bool detailed) {
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float midY = (p0.y + p1.y) * 0.5f, half = h * 0.45f;
  if (midCol) dusk::dashedLine(dl, ImVec2(p0.x, midY), ImVec2(p1.x, midY), midCol, 2.5f, 3.0f);
  if (!smp || smp->frames() < 2 || w < 2.0f) return;
  const size_t n = smp->frames();
  const int cols = gl::clampSafe(static_cast<int>(w), 16, detailed ? 240 : 96);
  const float dx = w / static_cast<float>(cols);
  const ImU32 fillCol = theme::withAlpha(col, detailed ? 0.34f : 0.48f);
  std::vector<ImVec2> topPts(static_cast<size_t>(cols));
  std::vector<ImVec2> botPts(static_cast<size_t>(cols));
  for (int x = 0; x < cols; ++x) {
    const size_t a0 = static_cast<size_t>(x) * n / static_cast<size_t>(cols);
    const size_t a1 = std::max(a0 + 1, static_cast<size_t>(x + 1) * n / static_cast<size_t>(cols));
    const size_t step = std::max<size_t>(1, (a1 - a0) / 36);
    float lo = 0.0f, hi = 0.0f;
    for (size_t i = a0; i < a1 && i < n; i += step) {
      const float v = (smp->left[i] + smp->right[i]) * 0.5f;
      lo = std::min(lo, v);
      hi = std::max(hi, v);
    }
    const float px = p0.x + (static_cast<float>(x) + 0.5f) * dx;
    const float yTop = midY - hi * half;
    const float yBot = midY - lo * half;
    topPts[static_cast<size_t>(x)] = ImVec2(px, yTop);
    botPts[static_cast<size_t>(x)] = ImVec2(px, yBot);
    dl->AddLine(ImVec2(px, yTop), ImVec2(px, std::max(yBot, yTop + 1.0f)), fillCol, std::max(1.0f, dx * 0.95f));
  }
  dl->AddPolyline(topPts.data(), cols, col, 0, detailed ? 1.25f : 1.0f);
  if (detailed) dl->AddPolyline(botPts.data(), cols, theme::withAlpha(col, 0.85f), 0, 1.1f);
}

// ---- Selected Layer Waveform Card (x=368, y=172, w=326, h=216) ----------------
void drawSelectedWaveform(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st,
                          FpcUi& ui, int pad, const std::vector<LayerInfo>& ls) {
  const auto& C = cv.c;
  const ImU32 rose = theme::litRole(theme::role::kLfo[7]);
  const int selL = gl::clampSafe(ui.layer, 0, std::max(kPadLayers - 1, static_cast<int>(ls.size()) - 1));
  SamplePtr smp = layerSample(st, pad, selL);

  dusk::card(cv, 368, 172, 326, 216);
  char rightCap[36];
  if (smp && smp->frames() > 0 && smp->sampleRate > 0) {
    const double ms = static_cast<double>(smp->frames()) / smp->sampleRate * 1000.0;
    if (ms >= 1000.0) std::snprintf(rightCap, sizeof rightCap, "L%d \xC2\xB7 %.2f s", selL + 1, ms / 1000.0);
    else std::snprintf(rightCap, sizeof rightCap, "L%d \xC2\xB7 %.0f ms", selL + 1, ms);
  } else {
    std::snprintf(rightCap, sizeof rightCap, "L%d \xC2\xB7 EMPTY", selL + 1);
  }
  dusk::caption(cv, 378, 180, 306, "SELECTED LAYER WAVEFORM", rightCap, C.mod);

  const auto wRect = dusk::well(cv, 378, 196, 306, 146);
  const ImVec2 wp0 = wRect.first, wp1 = wRect.second;
  const float ww = wp1.x - wp0.x, wh = wp1.y - wp0.y;
  const float inL = cv.d(7.0f), inR = cv.d(7.0f), inT = cv.d(15.0f), inB = cv.d(15.0f);
  const float pw = std::max(10.0f, ww - inL - inR), ph = std::max(10.0f, wh - inT - inB);
  const ImVec2 ip0(wp0.x + inL, wp0.y + inT), ip1(wp0.x + inL + pw, wp0.y + inT + ph);
  for (float f : {0.25f, 0.50f, 0.75f})
    dusk::dashedLine(cv.dl, ImVec2(ip0.x + pw * f, ip0.y), ImVec2(ip0.x + pw * f, ip1.y), C.gridSub, cv.d(2.0f), cv.d(3.0f));
  drawSampleWave(cv.dl, smp.get(), ip0, ip1, C.mod, C.gridLine, true);

  double from = 0.0, to = 1.0;
  if (selL < kPadLayers) {
    from = std::clamp(static_cast<double>(ed::val(st, padL(pad, selL, LayStart), 0.0f)), 0.0, 0.99);
    to = gl::clampSafe(static_cast<double>(ed::val(st, padL(pad, selL, LayEnd), 1.0f)), from + 0.01, 1.0);
  }
  const float sx = ip0.x + static_cast<float>(from) * pw;
  const float ex = ip0.x + static_cast<float>(to) * pw;
  const ImU32 shade = theme::withAlpha(theme::pal().ink, C.dark ? 0.48f : 0.16f);
  if (sx > ip0.x + 1.0f) cv.dl->AddRectFilled(ip0, ImVec2(sx, ip1.y), shade);
  if (ex < ip1.x - 1.0f) cv.dl->AddRectFilled(ImVec2(ex, ip0.y), ip1, shade);
  cv.dl->AddLine(ImVec2(sx, ip0.y), ImVec2(sx, ip1.y), C.led, cv.d(1.6f));
  cv.dl->AddLine(ImVec2(ex, ip0.y), ImVec2(ex, ip1.y), rose, cv.d(1.6f));
  cv.dl->AddTriangleFilled(ImVec2(sx, ip0.y), ImVec2(sx + cv.d(6.0f), ip0.y), ImVec2(sx, ip0.y + cv.d(6.0f)), C.led);
  cv.dl->AddTriangleFilled(ImVec2(ex, ip0.y), ImVec2(ex - cv.d(6.0f), ip0.y), ImVec2(ex, ip0.y + cv.d(6.0f)), rose);

  // Sample path & trim captions inside well
  std::string rawPath = padSamplePath(st.data, pad, selL);
  std::string shortNm;
  if (rawPath == "none") shortNm = i18n::tr("(empty)");
  else if (rawPath.empty() && selL == 0 && pad < kPads && static_cast<size_t>(pad) < builtinKit().size())
    shortNm = padName(st, pad) + " (built-in)";
  else if (!rawPath.empty()) shortNm = fs::path(rawPath).filename().string();
  else shortNm = i18n::tr("(empty)");

  ImGui::PushFont(a.fontMono, cv.font(9.0f));
  char topInfo[88];
  if (smp && smp->sampleRate > 0) {
    std::snprintf(topInfo, sizeof topInfo, "L%d \xC2\xB7 %s \xC2\xB7 %.1f kHz", selL + 1, shortNm.c_str(), smp->sampleRate / 1000.0);
  } else {
    std::snprintf(topInfo, sizeof topInfo, "L%d \xC2\xB7 DROP AUDIO OR CLICK LOAD", selL + 1);
  }
  theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(9.0f), ImVec2(ip0.x + cv.d(2.0f), wp0.y + cv.d(3.5f)), pw - cv.d(4.0f), C.mod, topInfo);
  char stLbl[18], enLbl[18];
  std::snprintf(stLbl, sizeof stLbl, "START %.0f%%", from * 100.0);
  std::snprintf(enLbl, sizeof enLbl, "END %.0f%%", to * 100.0);
  cv.dl->AddText(ImVec2(ip0.x + cv.d(2.0f), wp1.y - cv.d(11.5f)), C.led, stLbl);
  const ImVec2 ets = ui::TextSizeExact(enLbl);
  cv.dl->AddText(ImVec2(ip1.x - ets.x - cv.d(2.0f), wp1.y - cv.d(11.5f)), rose, enLbl);
  ImGui::PopFont();

  // Interactive waveform: drag start/end markers, click to preview, drop GL_FILE to load
  ImGui::SetCursorScreenPos(wp0);
  ImGui::InvisibleButton("##ab_wave", ImVec2(ww, wh));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Waveform"), shortNm);  // K-475 A8f: the layer's sample (pointer edits)
  if (ImGui::IsItemActivated()) {
    const float mx = ImGui::GetIO().MousePos.x;
    if (selL < kPadLayers && std::fabs(mx - sx) < cv.d(10.0f)) ui.dragTrim = 1;
    else if (selL < kPadLayers && std::fabs(mx - ex) < cv.d(10.0f)) ui.dragTrim = 2;
    else {
      ui.dragTrim = 0;
      if (smp) a.previewSample(smp->path, "pads");
    }
  }
  if (ImGui::IsItemActive() && ui.dragTrim != 0 && selL < kPadLayers) {
    const double u = std::clamp(static_cast<double>((ImGui::GetIO().MousePos.x - ip0.x) / std::max(1.0f, pw)), 0.0, 1.0);
    if (ui.dragTrim == 1) a.doc.setParam(t.pid(padL(pad, selL, LayStart)), std::min(u, to - 0.01), true);
    else a.doc.setParam(t.pid(padL(pad, selL, LayEnd)), std::max(u, from + 0.01), true);
  }
  if (ImGui::IsItemDeactivated()) {
    if (ui.dragTrim != 0) a.doc.endGesture();
    ui.dragTrim = 0;
  }
  if (ImGui::IsItemHovered()) a.setHint("Click to preview the sample · drag the start and end lines · drop an audio file to load");
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_FILE")) {
      std::string path(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize));
      if (isAudioFile(path)) {
        PluginState ns = st;
        std::vector<LayerInfo> nl = readLayers(st, pad);
        while (static_cast<int>(nl.size()) <= selL) nl.push_back(LayerInfo{"none"});
        nl[static_cast<size_t>(selL)].path = path;
        writeLayers(ns, pad, nl);
        setPluginState(a, t, ns, "load layer sample");
      }
    }
    ImGui::EndDragDropTarget();
  }

  // Bottom bar: Load button, Import from URL, Sample name box, Layer Reverse toggle
  {
    const PluginTarget tt = t;
    const int pk = pad, lk = selL;
    auto loadInto = [tt, pk, lk](App& app, const std::string& p) {
      if (const PluginState* cur = tt.state(app.doc.song())) {
        PluginState ns = *cur;
        std::vector<LayerInfo> nl = readLayers(*cur, pk);
        while (static_cast<int>(nl.size()) <= lk) nl.push_back(LayerInfo{"none"});
        nl[static_cast<size_t>(lk)].path = p;
        writeLayers(ns, pk, nl);
        setPluginState(app, tt, ns, "load pad sample");
      }
    };
    if (padButton(cv, "##ab_load", 378, 352, 62, 24, "Load", false, 0, 9.2f))
      openSample(a, "Load pad sample", [&a, loadInto](const std::string& p) { loadInto(a, p); });
    if (ImGui::IsItemHovered()) a.setHint("Load a sample into this layer");
    // K-443: Import from URL into the selected pad and layer.
    if (padButton(cv, "##ab_url", 446, 352, 24, 24, "", false, 0, 9.2f)) {
      const std::string label = std::string(pluginDisplayName("gl.pads")) + " (" + i18n::tr("Pad") + " " + std::to_string(pk + 1) + ")";
      urlimportui::openFor(a, urlimportui::Target{label, [loadInto](App& app, const std::string& p, const std::string&) { loadInto(app, p); }, false});
    }
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Import from URL"));  // K-475 A8f (an icon)
    if (ImGui::IsItemHovered()) a.setHint("Import from URL: a web link's audio into this layer");
    ui::drawIconFitC(cv.dl, ui::Icon::Download, cv.p(458, 364), cv.sz(11, 11), C.textDim);
  }
  {
    const ImVec2 np0 = cv.p(476, 352), np1 = cv.p(614, 376);
    cv.dl->AddRectFilled(np0, np1, C.fieldBg, cv.d(3.0f));
    cv.dl->AddRect(np0, np1, C.fieldBorder, cv.d(3.0f), 0, 1.0f);
    ImGui::PushFont(nullptr, cv.font(9.2f));
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(9.2f), np0.y, np1.y - np0.y);
    theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(9.2f), ImVec2(np0.x + cv.d(7.0f), ty), (np1.x - np0.x) - cv.d(14.0f),
                        smp ? C.text : C.textFaint, shortNm.c_str());
    ImGui::PopFont();
  }
  char revLbl[24];
  std::snprintf(revLbl, sizeof revLbl, "L%d Rev", selL + 1);
  if (selL < kPadLayers) {
    padTogglePill(a, t, cv, padL(pad, selL, LayReverse), 620, 352, 64, 24, revLbl, C.hot, false);
    pui::nameParamChild(t.pid(padL(pad, selL, LayReverse)), "sampleBar");  // GSF: the sample bar's L Rev (the layer row's R stays params/padNLayerMReverse)
  } else if (selL < static_cast<int>(ls.size())) {
    const bool rOn = ls[static_cast<size_t>(selL)].reverse;
    if (padButton(cv, "##ab_lrevx", 620, 352, 64, 24, revLbl, rOn, C.hot, 9.0f)) {
      PluginState ns = st;
      std::vector<LayerInfo> nl = ls;
      nl[static_cast<size_t>(selL)].reverse = !rOn;
      writeLayers(ns, pad, nl);
      setPluginState(a, t, ns, "toggle layer reverse");
    }
  }
}

// ---- Pad Envelope Card: AHDSR + Multi-Point Volume / Pan (x=704, y=172, w=324, h=216)
void drawEnvelopeCard(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, FpcUi& ui, int pad) {
  const auto& C = cv.c;
  const char* key = ui.envTab == 0 ? ".v" : ".p";
  const std::string envKey = "E" + std::to_string(pad + 1) + key;
  PadEnvelope e;
  const bool has = parsePadEnvelope(padDataGet(st.data, envKey), e);
  const bool on = has && e.on;

  dusk::card(cv, 704, 172, 324, 216);
  const char* modeTag = ui.envTab == 0 ? (on ? "VOL SPLINE" : "AHDSR") : (on ? "PAN SPLINE" : "PAN OFF");
  dusk::caption(cv, 714, 180, 304, "PAD ENVELOPE (AHDSR \xC2\xB7 VOL / PAN)", modeTag, C.hot);

  // Tab switch: Volume Env | Pan Env
  dusk::segTrack(cv, cv.p(714, 195), cv.p(869, 215));  // K-544: one joined control
  if (padSegButton(cv, "##env_vol", 714, 195, 78, 20, i18n::N_("Volume Env"), ui.envTab == 0, C.hot, 8.9f, i18n::N_("Envelope"))) ui.envTab = 0;
  if (padSegButton(cv, "##env_pan", 793, 195, 76, 20, i18n::N_("Pan Env"), ui.envTab == 1, C.mod, 8.9f, i18n::N_("Envelope"))) ui.envTab = 1;
  // Multi-Pt Env On/Off toggle
  auto toggleEnv = [&](bool nextOn) {
    PluginState ns = st;
    PadEnvelope ne = e;
    if (!has) {
      ne = PadEnvelope{};
      ne.n = 2;
      ne.v[0] = ui.envTab == 0 ? 1.0f : 0.5f;
      ne.t[1] = 1.0f;
      ne.v[1] = ui.envTab == 0 ? 0.0f : 0.5f;
      ne.ten[1] = 0.2f;
    }
    ne.on = nextOn;
    ns.data = padDataSet(st.data, envKey, formatPadEnvelope(ne));
    setPluginState(a, t, ns, nextOn ? "pad envelope on" : "pad envelope off");
  };
  if (padButton(cv, "##env_mp", 876, 195, 142, 20, on ? "Multi-Pt Env: On" : "Multi-Pt Env: Off", on,
                ui.envTab == 0 ? C.hot : C.mod, 8.8f, true)) {
    toggleEnv(!on);
  }
  if (ImGui::IsItemHovered())
    a.setHint(ui.envTab == 0 ? "Multi-point volume envelope on/off (off uses the pad's AHDSR)" : "Multi-point pan envelope on/off");

  // Envelope visualiser / editor well (304 x 90)
  auto [ep0, ep1] = dusk::well(cv, 714, 220, 304, 90);
  const float ew = ep1.x - ep0.x, eh = ep1.y - ep0.y;
  const float padL = cv.d(8.0f), padR = cv.d(8.0f), padT = cv.d(14.0f), padB = cv.d(14.0f);
  const float pw = std::max(10.0f, ew - padL - padR), ph = std::max(10.0f, eh - padT - padB);
  const ImVec2 ip0(ep0.x + padL, ep0.y + padT), ip1(ep0.x + padL + pw, ep0.y + padT + ph);
  for (float f : {0.25f, 0.50f, 0.75f}) {
    dusk::dashedLine(cv.dl, ImVec2(ip0.x, ip0.y + ph * f), ImVec2(ip1.x, ip0.y + ph * f), f == 0.5f ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(ip0.x + pw * f, ip0.y), ImVec2(ip0.x + pw * f, ip1.y), C.gridSub, cv.d(2.0f), cv.d(3.0f));
  }

  const double at = ed::val(st, padE(pad, PadAttack));
  const double ho = ed::val(st, padE(pad, PadHold), 10.0f);
  const double de = ed::val(st, padE(pad, PadDecay), 10.0f);
  const double su = ed::val(st, padE(pad, PadSustain), 1.0f);
  const double re = ed::val(st, padE(pad, PadRelease), 0.05f);

  if (!on && ui.envTab == 0) {
    // Live AHDSR curve (perceptual log time axis so fast drum transients and long holds both read clearly)
    auto tNorm = [](double sec) { return static_cast<float>(std::log10(1.0 + std::max(0.0, sec) * 12.0) / std::log10(121.0)); };
    const float wA = 0.03f + tNorm(at) * 0.22f;
    const float wH = 0.04f + tNorm(std::min(ho, 10.0)) * 0.24f;
    const float wD = 0.05f + tNorm(std::min(de, 10.0)) * 0.30f;
    const float wS = 0.14f;
    const float wR = 0.04f + tNorm(re) * 0.22f;
    const float sum = wA + wH + wD + wS + wR;
    const float xA = ip0.x + pw * (wA / sum);
    const float xH = xA + pw * (wH / sum);
    const float xD = xH + pw * (wD / sum);
    const float xS = xD + pw * (wS / sum);
    const float xR = ip1.x;
    const float yTop = ip0.y + cv.d(2.0f), yBot = ip1.y;
    const float ySus = yBot - static_cast<float>(std::clamp(su, 0.0, 1.0)) * (yBot - yTop);
    ImVec2 pts[6] = {ImVec2(ip0.x, yBot), ImVec2(xA, yTop), ImVec2(xH, yTop), ImVec2(xD, ySus), ImVec2(xS, ySus), ImVec2(xR, yBot)};
    dusk::fillUnder(cv.dl, pts, 6, yBot, C.hot, 0.24f, 0.0f, yTop);
    dusk::glowPoly(cv.dl, pts, 6, C.hot, cv.d(1.75f), C.dark);
    dusk::glowDot(cv.dl, pts[2], cv.d(2.6f), C.hot, C.dark);
    dusk::glowDot(cv.dl, pts[3], cv.d(2.6f), C.mod, C.dark);

    ImGui::PushFont(a.fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(ip0.x, ep0.y + cv.d(3.0f)), C.hot, "AHDSR ACTIVE (MULTI-PT ENV OFF)");
    const std::string lft = "A " + fmtMsSec(at) + " \xC2\xB7 H " + fmtMsSec(ho);
    char rgt[48];
    std::snprintf(rgt, sizeof rgt, "D %s \xC2\xB7 S %.0f%% \xC2\xB7 R %s", fmtMsSec(de).c_str(), su * 100.0, fmtMsSec(re).c_str());
    cv.dl->AddText(ImVec2(ip0.x, ep1.y - cv.d(11.0f)), C.textDim, lft.c_str());
    const ImVec2 rts = ui::TextSizeExact(rgt);
    cv.dl->AddText(ImVec2(ip1.x - rts.x, ep1.y - cv.d(11.0f)), C.textDim, rgt);
    ImGui::PopFont();
  } else if (has) {
    // Full interactive multi-point envelope editor (drag points, double-click add, right-click sustain/delete)
    double total = 0.0;
    for (int i = 1; i < e.n; ++i) total += e.t[i];
    // K-538: fitted to the envelope, but frozen while a point is dragged (fitted every frame, the last point ran
    // away from the pointer as the axis stretched under it); it fits again on release.
    static std::map<ImGuiID, double> heldSpan;
    const ImGuiID areaId = ImGui::GetID("##ab_envarea");
    const auto held = heldSpan.find(areaId);
    const double span = held != heldSpan.end() ? held->second : std::max(0.25, total * 1.1);
    auto X = [&](double s) { return ip0.x + static_cast<float>(s / span) * pw; };
    auto Y = [&](double v) { return ip1.y - static_cast<float>(v) * ph; };
    ImVec2 pts[PadEnvelope::kMax];
    double acc = 0.0;
    for (int i = 0; i < e.n; ++i) {
      acc += i ? e.t[i] : 0.0;
      pts[i] = ImVec2(X(acc), Y(e.v[i]));
    }
    const ImU32 curveCol = ui.envTab == 0 ? C.hot : C.mod;
    const ImU32 drawCol = on ? curveCol : theme::withAlpha(curveCol, 0.42f);
    std::vector<ImVec2> sampled;
    if (e.n > 0) sampled.push_back(pts[0]);
    for (int i = 1; i < e.n; ++i) {
      for (int s = 1; s <= 12; ++s) {
        const double x = static_cast<double>(s) / 12.0;
        sampled.push_back(ImVec2(pts[i - 1].x + (pts[i].x - pts[i - 1].x) * static_cast<float>(x),
                                 Y(e.v[i - 1] + (e.v[i] - e.v[i - 1]) * padEnvCurve(e.ten[i], x))));
      }
    }
    if (sampled.size() >= 2) {
      const float baseY = ui.envTab == 0 ? ip1.y : (ip0.y + ip1.y) * 0.5f;
      dusk::fillUnder(cv.dl, sampled.data(), static_cast<int>(sampled.size()), baseY, drawCol, on ? 0.22f : 0.08f, 0.0f, ip0.y);
      dusk::glowPoly(cv.dl, sampled.data(), static_cast<int>(sampled.size()), drawCol, cv.d(1.65f), C.dark && on);
    }
    if (e.sustain >= 0 && e.sustain < e.n) {
      dusk::dashedLine(cv.dl, ImVec2(pts[e.sustain].x, ip0.y), ImVec2(pts[e.sustain].x, ip1.y), theme::withAlpha(C.led, 0.85f), cv.d(2.0f), cv.d(2.0f));
    }

    ImGui::SetCursorScreenPos(ip0);
    ImGui::InvisibleButton("##ab_envarea", ImVec2(pw, ph));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Envelope"), i18n::plural(e.n, "%d point", "%d points"));  // K-475 A8f: pointer edits
    const bool hovArea = ImGui::IsItemHovered();
    const ImVec2 m = ImGui::GetIO().MousePos;
    int hovPt = -1;
    for (int i = 0; i < e.n; ++i) {
      const float d2 = (m.x - pts[i].x) * (m.x - pts[i].x) + (m.y - pts[i].y) * (m.y - pts[i].y);
      if (d2 < 64.0f && hovArea) hovPt = i;
      const bool hi = (i == ui.dragPoint || i == hovPt);
      if (hi) dusk::glowDot(cv.dl, pts[i], cv.d(3.4f), C.hot, C.dark);
      else {
        cv.dl->AddCircleFilled(pts[i], cv.d(3.0f), C.wellBg, 14);
        cv.dl->AddCircle(pts[i], cv.d(3.0f), drawCol, 14, cv.d(1.6f));
      }
    }
    if (ImGui::IsItemActivated()) ui.dragPoint = hovPt, heldSpan[areaId] = span;
    if (!ImGui::IsItemActive()) heldSpan.erase(areaId);
    {  // K-538 (--dev-input "sdlpt / pts / ptat pads.env"): the points where they are drawn
      pui::DevPoints dp;
      dp.x0 = ip0.x, dp.y0 = ip1.y - ph, dp.x1 = ip0.x + pw, dp.y1 = ip1.y, dp.span = span, dp.drag = ui.dragPoint, dp.hot = hovPt;
      double tt = 0.0;
      for (int i = 0; i < e.n; ++i) {
        tt += i ? e.t[i] : 0.0;
        dp.pts.push_back({tt, static_cast<double>(e.v[i]), static_cast<double>(e.ten[i])});
        dp.at.push_back(pts[i]);
      }
      pui::devPointsSet("pads.env", dp);
    }
    if (ImGui::IsItemActive() && ui.dragPoint >= 0 && on) {
      PadEnvelope ne = e;
      const int i = ui.dragPoint;
      double before = 0.0;
      for (int j = 1; j < i; ++j) before += e.t[j];
      const double tm = std::max(0.0, static_cast<double>(m.x - ip0.x) / std::max(1.0f, pw) * span);
      if (i > 0) ne.t[i] = static_cast<float>(std::max(0.0, tm - before));
      ne.v[i] = static_cast<float>(std::clamp((ip1.y - m.y) / std::max(1.0f, ph), 0.0f, 1.0f));
      PluginState ns = st;
      ns.data = padDataSet(st.data, envKey, formatPadEnvelope(ne));
      setPluginState(a, t, ns, "edit pad envelope", t.key() * 31 + 7);
    }
    if (ImGui::IsItemDeactivated()) ui.dragPoint = -1;
    if (hovArea && hovPt < 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && on && e.n < PadEnvelope::kMax) {
      const double tm = static_cast<double>(m.x - ip0.x) / std::max(1.0f, pw) * span;
      double a0 = 0.0;
      int atIdx = e.n;
      for (int i = 1; i < e.n; ++i) {
        if (a0 + e.t[i] > tm) {
          atIdx = i;
          break;
        }
        a0 += e.t[i];
      }
      PadEnvelope ne = e;
      for (int i = e.n; i > atIdx; --i) ne.t[i] = ne.t[i - 1], ne.v[i] = ne.v[i - 1], ne.ten[i] = ne.ten[i - 1];
      ne.t[atIdx] = static_cast<float>(std::max(0.0, tm - a0));
      if (atIdx < e.n) ne.t[atIdx + 1] = std::max(0.0f, e.t[atIdx] - ne.t[atIdx]);
      ne.v[atIdx] = static_cast<float>(std::clamp((ip1.y - m.y) / std::max(1.0f, ph), 0.0f, 1.0f));
      ne.ten[atIdx] = 0.0f;
      ++ne.n;
      if (ne.sustain >= atIdx) ++ne.sustain;
      PluginState ns = st;
      ns.data = padDataSet(st.data, envKey, formatPadEnvelope(ne));
      setPluginState(a, t, ns, "add envelope point");
    }
    static int menuPt = -1;
    if (hovPt >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      menuPt = hovPt;
      ImGui::OpenPopup("##ab_envpt");
    }
    if (ImGui::BeginPopup("##ab_envpt")) {
      PadEnvelope ne = e;
      bool changed = false;
      if (ImGui::MenuItem(i18n::tr("Sustain at this point"), nullptr, e.sustain == menuPt)) {
        ne.sustain = (e.sustain == menuPt) ? -1 : menuPt;
        changed = true;
      }
      if (menuPt > 0 && ImGui::MenuItem(i18n::tr("Delete point"))) {
        for (int i = menuPt; i + 1 < e.n; ++i) ne.t[i] = ne.t[i + 1], ne.v[i] = ne.v[i + 1], ne.ten[i] = ne.ten[i + 1];
        if (menuPt + 1 < e.n) ne.t[menuPt] = e.t[menuPt] + e.t[menuPt + 1];
        --ne.n;
        if (ne.sustain == menuPt) ne.sustain = -1;
        else if (ne.sustain > menuPt) --ne.sustain;
        changed = true;
      }
      if (changed) {
        PluginState ns = st;
        ns.data = padDataSet(st.data, envKey, formatPadEnvelope(ne));
        setPluginState(a, t, ns, "edit pad envelope");
      }
      ImGui::EndPopup();
    }
    if (hovArea) a.setHint("Multi-point envelope: drag points · double-click to add · right-click a point for sustain / delete");
    ImGui::PushFont(a.fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(ip0.x, ep0.y + cv.d(3.0f)), drawCol, ui.envTab == 0 ? "MULTI-POINT VOLUME ENV" : "MULTI-POINT PAN ENV");
    char tBuf[24];
    std::snprintf(tBuf, sizeof tBuf, "%.2f s \xC2\xB7 %d PTS", total, e.n);
    const ImVec2 tts = ui::TextSizeExact(tBuf);
    cv.dl->AddText(ImVec2(ip1.x - tts.x, ep0.y + cv.d(3.0f)), C.textDim, tBuf);
    cv.dl->AddText(ImVec2(ip0.x, ep1.y - cv.d(11.0f)), C.textFaint, "DRAG PTS \xC2\xB7 DBL-CLICK ADD \xC2\xB7 R-CLICK MENU");
    ImGui::PopFont();
  } else {
    ImGui::PushFont(a.fontMono, cv.font(9.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), ip0, ip1, C.textFaint, "PAN ENVELOPE OFF");
    ImGui::PopFont();
  }

  // Bottom 5 AHDSR rotary knobs (always accessible!)
  auto fmtPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
    return std::string(b);
  };
  dusk::knob(a, t, cv, padE(pad, PadAttack), 744, 318, 28, "Attack", 58, C.hot, false, fmtMsSec);
  dusk::knob(a, t, cv, padE(pad, PadHold), 805, 318, 28, "Hold", 58, C.hot, false, fmtMsSec);
  dusk::knob(a, t, cv, padE(pad, PadDecay), 866, 318, 28, "Decay", 58, C.hot, false, fmtMsSec);
  dusk::knob(a, t, cv, padE(pad, PadSustain), 927, 318, 28, "Sustain", 58, C.mod, false, fmtPct);
  dusk::knob(a, t, cv, padE(pad, PadRelease), 988, 318, 28, "Release", 58, C.mod, false, fmtMsSec);
}

// ---- 4-Layer Velocity Matrix Card (x=368, y=398, w=660, h=258) ----------------
void drawLayerMatrixCard(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st,
                         FpcUi& ui, int pad, const std::vector<LayerInfo>& ls) {
  const auto& C = cv.c;
  const ImU32 purple = theme::litRole(theme::role::kLfo[0]);
  const ImU32 rose = theme::litRole(theme::role::kLfo[7]);
  const ImU32 layerCols[5] = {C.mod, C.hot, purple, C.led, rose};

  static const char* kModeTag[5] = {"STACK MODE", "CYCLE MODE", "CYCLE BACK", "RANDOM MODE", "RND NO-RPT"};
  const int lmode = std::clamp(ed::ival(st, padE(pad, PadLayerMode)), 0, 4);
  int activeCount = 0;
  for (int l = 0; l < kPadLayers; ++l) {
    const bool on = ed::bval(st, padL(pad, l, LayEnabled), l == 0);
    const std::string p = padSamplePath(st.data, pad, l);
    if (on && p != "none" && !(p.empty() && (l > 0 || pad >= kPads))) ++activeCount;
  }
  if (static_cast<int>(ls.size()) > kPadLayers) activeCount += static_cast<int>(ls.size()) - kPadLayers;

  dusk::card(cv, 368, 398, 660, 258);
  char matCap[48];
  std::snprintf(matCap, sizeof matCap, "%d ACTIVE \xC2\xB7 %s", activeCount, kModeTag[lmode]);
  dusk::caption(cv, 378, 406, 640, "VELOCITY LAYERS (4 PARAM LAYERS \xC2\xB7 UP TO 64 DATA LAYERS)", matCap, C.hot);

  const int totalRows = std::max(kPadLayers, static_cast<int>(ls.size()));
  ui.layer = gl::clampSafe(ui.layer, 0, totalRows - 1);
  auto commit = [&](const std::vector<LayerInfo>& nl, const char* label) {
    PluginState ns = st;
    writeLayers(ns, pad, nl);
    setPluginState(a, t, ns, label);
  };

  // Toolbar row (y=422, h=20)
  const float tx = 378.0f, ty = 422.0f;
  if (padButton(cv, "##lcreate", tx, ty, 52, 20, "Create", false, 0, 8.9f)) {
    std::vector<LayerInfo> nl = ls;
    LayerInfo L;
    L.path = (!ls.empty() && ui.layer < static_cast<int>(ls.size())) ? ls[static_cast<size_t>(ui.layer)].path : std::string("none");
    if (static_cast<int>(nl.size()) < kPadMaxLayers) {
      nl.push_back(L);
      ui.layer = static_cast<int>(nl.size()) - 1;
    }
    commit(nl, "create layer");
  }
  if (padButton(cv, "##ldelete", tx + 56, ty, 50, 20, "Delete", false, 0, 8.9f) && !ls.empty()) {
    std::vector<LayerInfo> nl = ls;
    const int delIdx = gl::clampSafe(ui.layer, 0, static_cast<int>(nl.size()) - 1);
    nl.erase(nl.begin() + delIdx);
    ui.layer = std::max(0, delIdx - 1);
    commit(nl, "delete layer");
  }
  if (padButton(cv, "##lup", tx + 110, ty, 20, 20, "", false, 0, 8.5f) && ui.layer > 0 && ui.layer < static_cast<int>(ls.size())) {
    std::vector<LayerInfo> nl = ls;
    std::swap(nl[static_cast<size_t>(ui.layer)], nl[static_cast<size_t>(ui.layer - 1)]);
    --ui.layer;
    commit(nl, "move layer up");
  }
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Move layer up"));  // K-475 A8f (a triangle)
  {
    const ImVec2 c = cv.p(tx + 120, ty + 10);
    const float r = cv.d(3.2f);
    cv.dl->AddTriangleFilled(ImVec2(c.x, c.y - r), ImVec2(c.x - r, c.y + r * 0.7f), ImVec2(c.x + r, c.y + r * 0.7f), C.textDim);
  }
  if (padButton(cv, "##ldown", tx + 132, ty, 20, 20, "", false, 0, 8.5f) && ui.layer + 1 < static_cast<int>(ls.size())) {
    std::vector<LayerInfo> nl = ls;
    std::swap(nl[static_cast<size_t>(ui.layer)], nl[static_cast<size_t>(ui.layer + 1)]);
    ++ui.layer;
    commit(nl, "move layer down");
  }
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Move layer down"));  // K-475 A8f (a triangle)
  {
    const ImVec2 c = cv.p(tx + 142, ty + 10);
    const float r = cv.d(3.2f);
    cv.dl->AddTriangleFilled(ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y - r * 0.7f), ImVec2(c.x + r, c.y - r * 0.7f), C.textDim);
  }
  if (padButton(cv, "##lspread", tx + 156, ty, 78, 20, "Spread Even", false, 0, 8.7f) && !ls.empty()) {
    std::vector<LayerInfo> nl = ls;
    const int n = static_cast<int>(nl.size());
    for (int i = 0; i < n; ++i) {
      nl[static_cast<size_t>(i)].lo = i * 128 / n;
      nl[static_cast<size_t>(i)].hi = (i + 1) * 128 / n - 1;
    }
    commit(nl, "spread layers");
  }
  if (padButton(cv, "##llock", tx + 238, ty, 44, 20, "Lock", ui.lockLayers, C.hot, 8.7f)) ui.lockLayers = !ui.lockLayers;
  if (ImGui::IsItemHovered()) a.setHint("Lock layers: adjacent velocity ranges move together");

  // 0-127 Velocity Audition Test Strip (x=666, w=352, h=20)
  {
    auto [sp0, sp1] = dusk::well(cv, tx + 288, ty, 352, 20);
    const float sw = sp1.x - sp0.x;
    for (size_t i = 0; i < ls.size(); ++i) {
      const float x0 = sp0.x + cv.d(2.0f) + static_cast<float>(ls[i].lo) / 127.0f * (sw - cv.d(4.0f));
      const float x1 = sp0.x + cv.d(2.0f) + static_cast<float>(ls[i].hi + 1) / 128.0f * (sw - cv.d(4.0f));
      const float by = sp0.y + cv.d(2.5f + static_cast<float>(i % 4) * 2.8f);
      cv.dl->AddRectFilled(ImVec2(x0, by), ImVec2(std::max(x0 + cv.d(3.0f), x1 - 1.0f), by + cv.d(2.1f)),
                           theme::withAlpha(layerCols[i % 5], static_cast<int>(i) == ui.layer ? 0.96f : 0.55f), cv.d(1.0f));
    }
    const float vx = sp0.x + cv.d(2.0f) + static_cast<float>(ui.testVel) / 127.0f * (sw - cv.d(4.0f));
    cv.dl->AddLine(ImVec2(vx, sp0.y + 1.0f), ImVec2(vx, sp0.y + cv.d(10.5f)), C.textHi, cv.d(1.4f));
    cv.dl->AddTriangleFilled(ImVec2(vx - cv.d(2.5f), sp0.y + 1.0f), ImVec2(vx + cv.d(2.5f), sp0.y + 1.0f),
                             ImVec2(vx, sp0.y + cv.d(4.0f)), C.hot);
    ImGui::PushFont(a.fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(sp0.x + cv.d(4.0f), sp1.y - cv.d(9.5f)), C.textFaint, "0");
    char avBuf[24];
    std::snprintf(avBuf, sizeof avBuf, "AUDITION VEL %d", ui.testVel);
    const ImVec2 avts = ui::TextSizeExact(avBuf);
    cv.dl->AddText(ImVec2((sp0.x + sp1.x - avts.x) * 0.5f, sp1.y - cv.d(9.5f)), C.textHi, avBuf);
    const ImVec2 ts127 = ui::TextSizeExact("127");
    cv.dl->AddText(ImVec2(sp1.x - cv.d(4.0f) - ts127.x, sp1.y - cv.d(9.5f)), C.textFaint, "127");
    ImGui::PopFont();

    ImGui::SetCursorScreenPos(sp0);
    ImGui::InvisibleButton("##ab_vtest", ImVec2(sw, sp1.y - sp0.y));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Audition velocity"), std::to_string(ui.testVel));  // K-475 A8f: plays the pad while held
    static int testNote = -1;
    if (ImGui::IsItemActivated() && t.isChannel()) {
      const float v = std::clamp((ImGui::GetIO().MousePos.x - (sp0.x + cv.d(2.0f))) / std::max(1.0f, sw - cv.d(4.0f)), 0.01f, 1.0f);
      ui.testVel = std::clamp(static_cast<int>(std::lround(v * 127.0f)), 1, 127);
      testNote = padNoteOf(st, pad);
      a.engine.noteOn(t.owner, testNote, v);
    }
    if (ImGui::IsItemDeactivated() && testNote >= 0 && t.isChannel()) {
      a.engine.noteOff(t.owner, testNote);
      testNote = -1;
    }
    if (ImGui::IsItemHovered()) a.setHint("Audition velocity strip: click anywhere (0 = soft, 127 = hard)");
  }

  // Column captions (y=447)
  const float hy = 447.0f;
  const int maxScroll = std::max(0, totalRows - kPadLayers);
  ui.scroll = gl::clampSafe(ui.scroll, 0, maxScroll);
  const float rowW = maxScroll > 0 ? 628.0f : 640.0f;
  {
    ImGui::PushFont(a.fontMonoBold, cv.font(9.0f));
    auto colCap = [&](float cx, float cw, const char* txt, bool center) {
      const ImVec2 p0 = cv.p(tx + cx, hy);
      if (center) {
        const ImVec2 ts = ui::TextSizeExact(txt);
        cv.dl->AddText(ImVec2(p0.x + (cv.d(cw) - ts.x) * 0.5f, p0.y), C.textFaint, txt);
      } else {
        cv.dl->AddText(p0, C.textFaint, txt);
      }
    };
    colCap(4, 42, "LAYER", false);
    colCap(50, 118, "SAMPLE / WAVE", false);
    colCap(174, 42, "LVL", true);
    colCap(220, 38, "PAN", true);
    colCap(262, 46, "TUNE", true);
    colCap(312, 68, "START\xE2\x80\x93" "END", true);
    colCap(384, 30, "REV", true);
    colCap(422, rowW - 424, "VELOCITY RANGE (0\xE2\x80\x93" "127)", false);
    ImGui::PopFont();
  }

  // Mouse wheel scrolling over layer table when > 4 layers
  if (maxScroll > 0) {
    ImGui::SetCursorScreenPos(cv.p(tx, 460));
    ImGui::InvisibleButton("##ab_lscroll", cv.sz(rowW, 186), ImGuiButtonFlags_AllowOverlap);
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::List, i18n::tr("Layers"));  // K-475 A8f: the wheel scrolls it; the rows lie on it
    ImGui::SetNextItemAllowOverlap();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem) && ImGui::GetIO().MouseWheel != 0.0f) {
      ui.scroll = gl::clampSafe(ui.scroll - static_cast<int>(ImGui::GetIO().MouseWheel), 0, maxScroll);
    }
  }

  auto fmtPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
    return std::string(b);
  };

  // 4 visible layer rows (y=461, rowH=42, gap=4 -> bottom=641)
  for (int r = 0; r < kPadLayers; ++r) {
    const int l = ui.scroll + r;
    if (l >= totalRows) break;
    const float ry = 461.0f + static_cast<float>(r) * 46.0f;
    const float rowH = 42.0f;
    const bool isParamLayer = l < kPadLayers;
    const bool isSel = (l == ui.layer);
    const ImU32 lCol = layerCols[l % 5];

    LayerInfo L;
    bool lOn = false;
    if (isParamLayer) {
      lOn = ed::bval(st, padL(pad, l, LayEnabled), l == 0);
      L.path = padSamplePath(st.data, pad, l);
      L.lo = ed::ival(st, padL(pad, l, LayVelLow));
      L.hi = ed::ival(st, padL(pad, l, LayVelHigh), 127);
      L.level = ed::val(st, padL(pad, l, LayLevel), 1.0f);
      L.pan = ed::val(st, padL(pad, l, LayPan));
      L.tune = ed::val(st, padL(pad, l, LayTune));
      L.reverse = ed::bval(st, padL(pad, l, LayReverse));
      L.start = ed::val(st, padL(pad, l, LayStart));
      L.end = ed::val(st, padL(pad, l, LayEnd), 1.0f);
    } else if (l < static_cast<int>(ls.size())) {
      L = ls[static_cast<size_t>(l)];
      lOn = true;
    }
    const bool hasSample = L.path != "none" && !(L.path.empty() && (l > 0 || pad >= kPads));
    const bool rowActive = lOn && hasSample;

    ImGui::PushID(l + 400);
    // Row frame
    {
      const ImVec2 rp0 = cv.p(tx, ry), rp1 = cv.p(tx + rowW, ry + rowH);
      const ImU32 bg = isSel ? theme::mix(C.cardTop, C.hot, C.dark ? 0.10f : 0.08f)
                             : theme::mix(C.stageBg, C.cardBot, rowActive ? 0.55f : 0.25f);
      cv.dl->AddRectFilled(rp0, rp1, bg, cv.d(4.0f));
      cv.dl->AddRect(rp0, rp1, isSel ? C.cardSelBorder : C.cardBorder, cv.d(4.0f), 0, isSel ? 1.2f : 1.0f);
    }

    // K-542: the layer's switch is a power icon toggle (tinted in the layer's colour when on, as Plasma's layer switches;
    // it was an LED dot inside the select button), then the L<n> select button
    {
      if (isParamLayer) {
        const ImVec2 ep0 = cv.p(tx + 3, ry + 8), ep1 = cv.p(tx + 21, ry + rowH - 8);
        ImGui::SetCursorScreenPos(ep0);
        ImGui::PushID("lon");
        audit::nextJoined();  // K-544: the L<n> select beside it is the switch's own clickable name
        if (ImGui::InvisibleButton("##lon", ImVec2(ep1.x - ep0.x, ep1.y - ep0.y))) a.doc.setParam(t.pid(padL(pad, l, LayEnabled)), lOn ? 0.0 : 1.0, false);
        pui::nameParamItem(t.pid(padL(pad, l, LayEnabled)));  // K-482 H1: the layer's own Enabled path (one per layer)
        const bool ehov = ImGui::IsItemHovered(), eheld = ImGui::IsItemActive();
        pui::paramMenuItem(a, t.pid(padL(pad, l, LayEnabled)));
        if (ehov) a.setHint(keycaps::fill(lOn ? i18n::N_("Layer %s: on (click to switch off)") : i18n::N_("Layer %s: off (click to switch on)"), {std::to_string(l + 1)}));
        const ImU32 g = ui::face::iconToggle(cv.dl, ep0, ep1, cv.d(3.0f), lOn, ehov, eheld, lCol, C.textFaint, "pads::layerOn");
        ui::drawIcon(cv.dl, ui::Icon::Power, ImVec2((ep0.x + ep1.x) * 0.5f, (ep0.y + ep1.y) * 0.5f), cv.d(11.0f), g);
        ImGui::PopID();
      }
      const ImVec2 lp0 = cv.p(tx + 22, ry + 4), lp1 = cv.p(tx + 46, ry + rowH - 4);
      ImGui::SetCursorScreenPos(lp0);
      const bool lselHit = ImGui::InvisibleButton("##lsel", ImVec2(lp1.x - lp0.x, lp1.y - lp0.y));
      gsf::live::item(("layers/layer[#layer:" + std::to_string(l + 1) + "]/select").c_str());  // K-482 H1
      if (a11ytree::collecting()) {  // K-475 A8f: picks the layer that the editor shows (it reads L1, L2 ...)
        a11ytree::node(a11y::Role::Radio, keycaps::fill(i18n::N_("Layer %s"), {std::to_string(l + 1)}));
        if (isSel) a11ytree::states(a11y::state::Selected);
      }
      if (lselHit) ui.layer = l;
      if (ImGui::IsItemHovered()) a.setHint(isParamLayer ? "Select this layer (the power switch beside it turns it on or off)" : "Select data layer");
      char ln[16];
      std::snprintf(ln, sizeof ln, "L%d", l + 1);
      ImGui::PushFont(a.fontMonoBold, cv.font(9.2f));
      const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.2f), lp0.y, lp1.y - lp0.y);
      cv.dl->AddText(ImVec2(cv.p(tx + 24, 0).x, ly), isSel ? C.hot : lOn ? C.textHi : C.textFaint, ln);
      ImGui::PopFont();
    }

    // Sample name + mini waveform sparkline (clickable + drop target)
    {
      SamplePtr smp = rowActive ? layerSample(st, pad, l) : nullptr;
      std::string nm;
      if (!rowActive || L.path == "none") nm = i18n::tr("(empty)");
      else if (L.path.empty()) nm = padName(st, pad) + " (built-in)";
      else nm = fs::path(L.path).filename().string();

      ImGui::PushFont(isSel ? app().fontBold : nullptr, cv.font(9.0f));
      theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(9.0f), cv.p(tx + 50, ry + 4), cv.d(118.0f),
                          rowActive ? C.text : C.textFaint, nm.c_str());
      ImGui::PopFont();
      auto [mp0, mp1] = dusk::well(cv, tx + 50, ry + 20, 116, 16);
      if (smp) drawSampleWave(cv.dl, smp.get(), ImVec2(mp0.x + 2, mp0.y + 1), ImVec2(mp1.x - 2, mp1.y - 1), lCol, 0, false);
      ImGui::SetCursorScreenPos(cv.p(tx + 50, ry + 3));
      ImGui::InvisibleButton("##lwave", cv.sz(116, 34));
      gsf::live::item(("layers/layer[#layer:" + std::to_string(l + 1) + "]/wave").c_str());  // K-482 H1
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Waveform"), nm);  // K-475 A8f: the layer's sample
      if (ImGui::IsItemClicked()) ui.layer = l;
      if (ImGui::IsItemHovered()) a.setHint(keycaps::fill(i18n::N_("%s   (click to select · drop an audio file to replace)"), {nm}));
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_FILE")) {
          std::string path(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize));
          if (isAudioFile(path)) {
            std::vector<LayerInfo> nl = readLayers(st, pad);
            while (static_cast<int>(nl.size()) <= l) nl.push_back(LayerInfo{"none"});
            nl[static_cast<size_t>(l)].path = path;
            commit(nl, "load layer sample");
            ui.layer = l;
          }
        }
        ImGui::EndDragDropTarget();
      }
    }

    // LVL, PAN, TUNE, START-END, REV columns
    if (isParamLayer) {
      padCellParam(a, t, cv, padL(pad, l, LayLevel), tx + 174, ry + 11, 42, 20, lCol, rowActive, fmtPct);
      padCellParam(a, t, cv, padL(pad, l, LayPan), tx + 220, ry + 11, 38, 20, C.mod, rowActive, fmtPanStr);
      padCellParam(a, t, cv, padL(pad, l, LayTune), tx + 262, ry + 11, 46, 20, purple, rowActive, fmtTuneStr);
      // Split Start-End interactive cell (left half = LayStart, right half = LayEnd)
      {
        const ImVec2 sp0 = cv.p(tx + 312, ry + 11), sp1 = cv.p(tx + 380, ry + 31);
        const float sw = sp1.x - sp0.x, sh = sp1.y - sp0.y;
        const ParamId pidS = t.pid(padL(pad, l, LayStart));
        const ParamId pidE = t.pid(padL(pad, l, LayEnd));
        auto dS = describeParam(a.doc.song(), pidS);
        auto dE = describeParam(a.doc.song(), pidE);
        double vS = getParam(a.doc.song(), pidS).value_or(0.0);
        double vE = getParam(a.doc.song(), pidE).value_or(1.0);
        audit::track(sp0, sp1);  // K-544: one field (start-end) with two drag halves, not two butted buttons
        ImGui::SetCursorScreenPos(sp0);
        ImGui::InvisibleButton("##lse_s", ImVec2(sw * 0.5f, sh));
        const bool hovS = ImGui::IsItemHovered(), actS = ImGui::IsItemActive();
        if (dS) pui::dragParamItem(a, pidS, *dS, vS, 120.0f, false);
        ImGui::SetCursorScreenPos(ImVec2(sp0.x + sw * 0.5f, sp0.y));
        ImGui::InvisibleButton("##lse_e", ImVec2(sw * 0.5f, sh));
        const bool hovE = ImGui::IsItemHovered(), actE = ImGui::IsItemActive();
        if (dE) pui::dragParamItem(a, pidE, *dE, vE, 120.0f, false);
        cv.dl->AddRectFilled(sp0, sp1, (hovS || hovE || actS || actE) ? theme::mix(C.fieldBg, C.raisedTop, 0.28f) : C.fieldBg, cv.d(3.0f));
        cv.dl->AddRect(sp0, sp1, (actS || actE) ? C.onBorder : C.fieldBorder, cv.d(3.0f), 0, 1.0f);
        char seBuf[20];
        std::snprintf(seBuf, sizeof seBuf, "%.0f\xE2\x80\x93%.0f%%", vS * 100.0, vE * 100.0);
        ImGui::PushFont(a.fontMono, cv.font(9.0f));
        theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), sp0, sp1, (actS || actE) ? C.textHi : rowActive ? C.textDim : C.textFaint, seBuf);
        ImGui::PopFont();
      }
      padTogglePill(a, t, cv, padL(pad, l, LayReverse), tx + 384, ry + 11, 30, 20, "R", C.hot, false);
    } else {
      // Data layers 5..64: draggable cells backed by PluginState::data
      auto dragData = [&](const char* id, float cx, float cw, float val, float lo, float hi, int field, const std::string& txt) {
        const ImVec2 dp0 = cv.p(tx + cx, ry + 11), dp1 = cv.p(tx + cx + cw, ry + 31);
        ImGui::SetCursorScreenPos(dp0);
        ImGui::InvisibleButton(id, ImVec2(dp1.x - dp0.x, dp1.y - dp0.y));
        const bool act = ImGui::IsItemActive();
        if (a11ytree::collecting())  // K-475 A8f: a value of a layer kept in the data (no parameter)
          a11ytree::node(a11y::Role::Slider, i18n::tr(field == 0 ? i18n::N_("Level") : field == 1 ? i18n::N_("Pan") : i18n::N_("Tune")), txt);
        cv.dl->AddRectFilled(dp0, dp1, C.fieldBg, cv.d(3.0f));
        cv.dl->AddRect(dp0, dp1, act ? C.onBorder : C.fieldBorder, cv.d(3.0f), 0, 1.0f);
        ImGui::PushFont(a.fontMono, cv.font(9.0f));
        theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), dp0, dp1, act ? C.textHi : C.text, txt.c_str());
        ImGui::PopFont();
        if (act && ImGui::GetIO().MouseDelta.y != 0.0f && l < static_cast<int>(ls.size())) {
          std::vector<LayerInfo> nl = ls;
          LayerInfo& M = nl[static_cast<size_t>(l)];
          float* f = field == 0 ? &M.level : field == 1 ? &M.pan : &M.tune;
          *f = gl::clampSafe(val - ImGui::GetIO().MouseDelta.y * (hi - lo) / 180.0f, lo, hi);
          PluginState ns = st;
          writeLayers(ns, pad, nl);
          setPluginState(a, t, ns, "edit layer", t.key() * 131 + static_cast<uint64_t>(l * 3 + field));
        }
      };
      dragData("##dlv", 174, 42, L.level, 0.0f, 1.0f, 0, fmtPct(L.level));
      dragData("##dlp", 220, 38, L.pan, -1.0f, 1.0f, 1, fmtPanStr(L.pan));
      dragData("##dlt", 262, 46, L.tune, -24.0f, 24.0f, 2, fmtTuneStr(L.tune));
      {
        const ImVec2 dp0 = cv.p(tx + 312, ry + 11), dp1 = cv.p(tx + 380, ry + 31);
        cv.dl->AddRectFilled(dp0, dp1, C.fieldBg, cv.d(3.0f));
        cv.dl->AddRect(dp0, dp1, C.fieldBorder, cv.d(3.0f), 0, 1.0f);
        ImGui::PushFont(a.fontMono, cv.font(9.0f));
        theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), dp0, dp1, C.textFaint, "0\xE2\x80\x93" "100%");
        ImGui::PopFont();
      }
      if (padButton(cv, "##drev", tx + 384, ry + 11, 30, 20, "R", L.reverse, C.hot, 8.6f) && l < static_cast<int>(ls.size())) {
        std::vector<LayerInfo> nl = ls;
        nl[static_cast<size_t>(l)].reverse = !L.reverse;
        commit(nl, "layer reverse");
      }
    }

    // Velocity Range (0-127) track: label cleanly above the handle band (never collides!)
    {
      const float rx = tx + 420.0f, rw = rowW - 426.0f;
      auto [vp0, vp1] = dusk::well(cv, rx, ry + 6, rw, 30);
      const float vw = vp1.x - vp0.x;
      const float padX = cv.d(4.0f), trackW = std::max(8.0f, vw - padX * 2.0f);
      const float bx0 = vp0.x + padX + static_cast<float>(L.lo) / 127.0f * trackW;
      const float bx1 = vp0.x + padX + static_cast<float>(L.hi) / 127.0f * trackW;
      char rb[20];
      std::snprintf(rb, sizeof rb, "%d\xE2\x80\x93%d", L.lo, L.hi);
      ImGui::PushFont(a.fontMono, cv.font(9.0f));
      const ImVec2 rts = ui::TextSizeExact(rb);
      cv.dl->AddText(ImVec2(vp1.x - cv.d(4.0f) - rts.x, vp0.y + cv.d(1.8f)), isSel ? C.hot : C.textDim, rb);
      ImGui::PopFont();
      const float barY0 = vp0.y + cv.d(16.0f), barY1 = vp0.y + cv.d(22.5f);
      cv.dl->AddRectFilled(ImVec2(bx0, barY0), ImVec2(std::max(bx0 + cv.d(3.0f), bx1), barY1),
                           theme::withAlpha(lCol, rowActive ? 0.88f : 0.28f), cv.d(2.0f));
      const ImU32 hCol = rowActive ? C.textHi : C.textDim;
      cv.dl->AddRectFilled(ImVec2(bx0 - cv.d(1.5f), vp0.y + cv.d(13.0f)), ImVec2(bx0 + cv.d(1.5f), vp0.y + cv.d(25.5f)), hCol, cv.d(1.0f));
      cv.dl->AddRectFilled(ImVec2(bx1 - cv.d(1.5f), vp0.y + cv.d(13.0f)), ImVec2(bx1 + cv.d(1.5f), vp0.y + cv.d(25.5f)), hCol, cv.d(1.0f));

      ImGui::SetCursorScreenPos(vp0);
      ImGui::InvisibleButton("##lrange", ImVec2(vw, vp1.y - vp0.y));
      gsf::live::item(("layers/layer[#layer:" + std::to_string(l + 1) + "]/range").c_str());  // K-482 H1
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Slider, i18n::tr("Velocity range"), rb);  // K-475 A8f: both ends, shown as text
      if (ImGui::IsItemActivated()) {
        const float mx = ImGui::GetIO().MousePos.x;
        ui.dragRange = l * 2 + (std::fabs(mx - bx1) < std::fabs(mx - bx0) ? 1 : 0);
        ui.layer = l;
      }
      if (ImGui::IsItemActive() && ui.dragRange / 2 == l) {
        const int v = std::clamp(static_cast<int>(std::lround((ImGui::GetIO().MousePos.x - (vp0.x + padX)) / trackW * 127.0f)), 0, 127);
        if (isParamLayer && !ui.lockLayers) {
          if (ui.dragRange % 2 == 0) a.doc.setParam(t.pid(padL(pad, l, LayVelLow)), std::min(v, L.hi), true);
          else a.doc.setParam(t.pid(padL(pad, l, LayVelHigh)), std::max(v, L.lo), true);
        } else {
          std::vector<LayerInfo> nl = readLayers(st, pad);
          while (static_cast<int>(nl.size()) <= l) nl.push_back(LayerInfo{"none"});
          LayerInfo& M = nl[static_cast<size_t>(l)];
          if (ui.dragRange % 2 == 0) {
            const int d = std::min(v, M.hi) - M.lo;
            M.lo = std::min(v, M.hi);
            if (ui.lockLayers && l > 0) nl[static_cast<size_t>(l - 1)].hi = std::clamp(nl[static_cast<size_t>(l - 1)].hi + d, 0, 127);
          } else {
            const int d = std::max(v, M.lo) - M.hi;
            M.hi = std::max(v, M.lo);
            if (ui.lockLayers && l + 1 < static_cast<int>(nl.size()))
              nl[static_cast<size_t>(l + 1)].lo = std::clamp(nl[static_cast<size_t>(l + 1)].lo + d, 0, 127);
          }
          PluginState ns = st;
          writeLayers(ns, pad, nl);
          setPluginState(a, t, ns, "layer velocity range", t.key() * 17 + static_cast<uint64_t>(l));
        }
      }
      if (ImGui::IsItemDeactivated()) {
        if (isParamLayer && !ui.lockLayers && ui.dragRange >= 0) a.doc.endGesture();
        ui.dragRange = -1;
      }
      if (ImGui::IsItemHovered()) a.setHint("Layer velocity range (0-127): drag left or right handle");
    }
    ImGui::PopID();
  }

  // Scrollbar when > 4 data layers exist
  if (maxScroll > 0) {
    const ImVec2 sb0 = cv.p(tx + 632, 461), sb1 = cv.p(tx + 640, 641);
    cv.dl->AddRectFilled(sb0, sb1, C.fieldBg, cv.d(2.5f));
    const float sh = (sb1.y - sb0.y) * static_cast<float>(kPadLayers) / static_cast<float>(totalRows);
    const float sy = sb0.y + ((sb1.y - sb0.y) - sh) * static_cast<float>(ui.scroll) / static_cast<float>(maxScroll);
    cv.dl->AddRectFilled(ImVec2(sb0.x + 1.0f, sy), ImVec2(sb1.x - 1.0f, sy + sh), C.textDim, cv.d(2.0f));
  }
}

void editorFpc(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  FpcUi& ui = fpcUi[t.key()];
  ui.pad = std::clamp(ui.pad, 0, kPadsAll - 1);
  const int pad = ui.pad;
  const int bank = pad < kPads ? 0 : 1;
  ui.bank = bank;

  const dusk::Canvas cv = b2ed::begin(t, width, kFpcW, kFpcH, 40);
  const auto& C = cv.c;
  const auto& P = theme::pal();
  const ImU32 purple = theme::litRole(theme::role::kLfo[0]);
  const ImU32 rose = theme::litRole(theme::role::kLfo[7]);

  // ---- Top Global Strip (y=8, h=32): 3 Global real params + Bank A/B + L/R meters
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) {
    dusk::card(cv, 12, 8, 1016, 32);
    dusk::caption(cv, 22, 19, 194, "32-PAD SAMPLER");
  }
  if (b2ed::items(t)) {
  dusk::valueBar(a, t, cv, PadsBaseNote, 226, 13, 98, 22, "Base", C.hot,
                 [](double v) { return ed::noteName(static_cast<int>(std::lround(v))); });
  dusk::valueBar(a, t, cv, PadsVelocity, 330, 13, 126, 22, "Vel \xE2\x86\x92 Lvl", C.mod);
  dusk::valueBar(a, t, cv, PadsVolume, 462, 13, 114, 22, "Master", C.led);
  // Bank A / Bank B segmented switcher
  dusk::segTrack(cv, cv.p(590, 13), cv.p(735, 35));  // K-544: one joined control
  if (padSegButton(cv, "##bankA", 590, 13, 72, 22, i18n::N_("Bank A"), bank == 0, C.hot, 9.4f, i18n::N_("Pad bank"))) ui.pad = pad % kPads;
  if (padSegButton(cv, "##bankB", 663, 13, 72, 22, i18n::N_("Bank B"), bank == 1, C.hot, 9.4f, i18n::N_("Pad bank"))) ui.pad = kPads + pad % kPads;
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 140);  // (the summary and meter next to the banks on the header row)
  dusk::caption(cv, 760, 19, 232, "", "32 PADS \xC2\xB7 4 LAYERS", C.textDim);
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(cv, 1003, 14, 10, 20, outDb, false, 48.0f);  // one bar: the tap is mono
  }
  if (b2ed::inStrip()) return;

  // ---- Left Column Top: Glowing 4x4 Velocity Pad Stage (x=12, y=48, w=346, h=434)
  dusk::card(cv, 12, 48, 346, 434);
  {
    const std::string selNm = padName(st, pad);
    char hdrL[48], hdrR[48];
    std::snprintf(hdrL, sizeof hdrL, "BANK %s \xC2\xB7 16 VELOCITY PADS (P%d\xE2\x80\x93P%d)",
                  bank == 0 ? "A" : "B", bank * kPads + 1, (bank + 1) * kPads);
    std::snprintf(hdrR, sizeof hdrR, "PAD %d \xC2\xB7 %s", pad + 1, selNm.empty() ? "EMPTY" : selNm.c_str());
    dusk::caption(cv, 22, 56, 326, hdrL, hdrR, C.hot);
  }

  // 4x4 pads: Pad 1 bottom-left, Pad 16 top-right (matching reference hardware & original layout)
  const float gridX = 22.0f, gridY = 74.0f, gridW = 326.0f, gridH = 368.0f, padGap = 6.0f;
  const float pw = (gridW - padGap * 3.0f) * 0.25f;
  const float ph = (gridH - padGap * 3.0f) * 0.25f;
  float padFlash[kPads] = {};
  int mutedPadIdx = -1;
  std::map<int, std::vector<int>> chokeGroups;
  for (int i = 0; i < kPads; ++i) {
    const int pk = bank * kPads + i;
    const int note = padNoteOf(st, pk);
    const float flash = t.isChannel() ? keylight::flash(a, t.owner, note) : 0.0f;
    padFlash[i] = flash;
    const bool muted = ed::bval(st, padE(pk, PadMute));
    const bool soloed = ed::bval(st, padE(pk, PadSolo));
    if (muted && mutedPadIdx < 0) mutedPadIdx = pk;
    const int cutGrp = ed::ival(st, padP(pk, PadCut));
    if (cutGrp > 0) chokeGroups[cutGrp].push_back(pk);

    const int colIdx = i % 4;
    const int rowIdx = 3 - (i / 4);
    const float px = gridX + static_cast<float>(colIdx) * (pw + padGap);
    const float py = gridY + static_cast<float>(rowIdx) * (ph + padGap);
    const ImVec2 p0 = cv.p(px, py), p1 = cv.p(px + pw, py + ph);
    const bool sel = (pk == pad);
    const ImU32 pCol = padColour(st, C, pk);
    const std::string nm = padName(st, pk);
    const float pLvl = std::clamp(ed::val(st, padP(pk, PadLevel), 0.8f), 0.0f, 1.0f);
    const int nLay = static_cast<int>(readLayers(st, pk).size());

    ImGui::PushID(pk);
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##ab_pad", ImVec2(p1.x - p0.x, p1.y - p0.y));
    gsf::live::item(("pads/pad[#pad:" + std::to_string(i + 1) + "]").c_str());  // K-482 H1
    if (a11ytree::collecting()) {  // K-475 A8f: plays the pad while held and shows it; its sound and its note as the value
      a11ytree::node(a11y::Role::Button, keycaps::fill(i18n::N_("Pad %s"), {std::to_string(pk + 1)}), (nm.empty() ? std::string(i18n::tr("Empty")) : nm) + ", " + ed::noteName(note));
      if (sel) a11ytree::states(a11y::state::Selected);
    }
    const bool hov = ImGui::IsItemHovered();
    static int playingNote = -1;
    if (ImGui::IsItemActivated()) {
      const float rel = (ImGui::GetIO().MousePos.y - p0.y) / std::max(1.0f, p1.y - p0.y);
      const float vel = std::clamp(1.0f - rel * 0.85f, 0.1f, 1.0f);
      ui.pad = pk;
      ui.testVel = static_cast<int>(std::lround(vel * 127.0f));
      if (t.isChannel()) {
        a.engine.noteOn(t.owner, note, vel);
        playingNote = note;
      }
    }
    if (ImGui::IsItemDeactivated() && playingNote >= 0 && t.isChannel()) {
      a.engine.noteOff(t.owner, playingNote);
      playingNote = -1;
    }

    // Pad surface (selection glow, hover lift, mute dim, hit flash)
    const float rd = cv.d(4.0f);
    if (sel) {
      if (C.dark) cv.dl->AddRectFilled(ImVec2(p0.x - 1.5f, p0.y - 1.5f), ImVec2(p1.x + 1.5f, p1.y + 1.5f), theme::withAlpha(C.hot, 0.16f), rd + 1.5f);
      dusk::vgradRect(cv.dl, p0, p1, theme::mix(C.raisedTop, C.hot, C.dark ? 0.24f : 0.16f),
                      theme::mix(C.cardBot, C.hot, C.dark ? 0.14f : 0.09f), rd);
      cv.dl->AddRect(p0, p1, C.hot, rd, 0, 1.5f);
    } else if (muted) {
      dusk::vgradRect(cv.dl, p0, p1, theme::mix(C.stageBg, C.cardBot, 0.55f), C.stageBg, rd);
      cv.dl->AddRect(p0, p1, C.cardBorder, rd, 0, 1.0f);
    } else {
      const ImU32 top = hov ? theme::mix(C.raisedTop, pCol, 0.14f) : nm.empty() ? C.cardBot : C.raisedTop;
      const ImU32 bot = nm.empty() ? C.stageBg : C.cardBot;
      dusk::vgradRect(cv.dl, p0, p1, top, bot, rd);
      cv.dl->AddLine(ImVec2(p0.x + rd, p0.y + 1.0f), ImVec2(p1.x - rd, p0.y + 1.0f), C.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, hov ? C.onBorder : C.cardBorder, rd, 0, 1.0f);
    }
    // In Light the hit lights the pad in a pale tint of its colour, so a hit never leaves a grey or dark slab on the light card.
    if (flash > 0.01f)
      keylight::drawFlash(cv.dl, ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), C.dark ? pCol : theme::mix(pCol, IM_COL32_WHITE, 0.5f),
                          C.dark ? flash : flash * 0.7f, rd);

    // Top color accent bar
    cv.dl->AddRectFilled(cv.p(px + 3, py + 2.5f), cv.p(px + pw - 3, py + 5.0f),
                         theme::withAlpha(pCol, sel ? 0.96f : muted ? 0.24f : nm.empty() ? 0.30f : 0.78f), cv.d(1.2f));

    // Pad number (top-left) and mapped note (top-right)
    char numBuf[16];
    std::snprintf(numBuf, sizeof numBuf, "%d", pk + 1);
    ImGui::PushFont(a.fontMono, cv.font(9.0f));
    cv.dl->AddText(cv.p(px + 5, py + 8), sel ? C.hot : C.textFaint, numBuf);
    const std::string ntStr = ed::noteName(note);
    const ImVec2 nts = ui::TextSizeExact(ntStr.c_str());
    cv.dl->AddText(ImVec2(cv.p(px + pw - 9, 0).x - nts.x, cv.p(0, py + 8).y), sel ? C.textHi : C.textDim, ntStr.c_str());
    ImGui::PopFont();

    // Pad name centered vertically
    ImGui::PushFont(sel ? app().fontBold : nullptr, cv.font(9.6f));
    const std::string dispNm = nm.empty() ? std::string("\xE2\x80\x94") : nm;
    theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(9.6f), cv.p(px + 5, py + ph * 0.40f), cv.d(pw - 15.0f),
                        sel ? C.textHi : muted ? C.textFaint : nm.empty() ? C.textFaint : C.text, dispNm.c_str());
    ImGui::PopFont();

    // Bottom badges: choke (C1..C8), Mute (M), Solo (S)
    float badgeX = px + 5.0f;
    auto drawBadge = [&](const char* txt, float bw, ImU32 bCol) {
      const ImVec2 bp0 = cv.p(badgeX, py + ph - 15.0f), bp1 = cv.p(badgeX + bw, py + ph - 4.0f);
      ui::face::plate(cv.dl, bp0, bp1, cv.d(2.0f));
      ImGui::PushFont(a.fontMonoBold, cv.font(9.0f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), bp0, bp1, dusk::plateInk(cv, bCol), txt);
      ImGui::PopFont();
      badgeX += bw + 3.0f;
    };
    if (cutGrp > 0) {
      char cBuf[16];
      std::snprintf(cBuf, sizeof cBuf, "C%d", cutGrp);
      drawBadge(cBuf, 19.0f, C.mod);
    }
    if (muted) {
      colourlog::keep(cv.p(badgeX, py + ph - 15.0f), cv.p(badgeX + 14.0f, py + ph - 4.0f), "mute");
      drawBadge("M", 14.0f, C.danger);
    }
    if (soloed) drawBadge("S", 14.0f, C.led);

    // Layer dots bottom-right (left of inline level bar)
    for (int l = 0; l < std::min(nLay, 5); ++l) {
      cv.dl->AddCircleFilled(cv.p(px + pw - 13.0f - static_cast<float>(l) * 5.5f, py + ph - 8.5f), cv.d(1.8f),
                             sel ? C.hot : theme::withAlpha(C.textDim, 0.72f), 8);
    }

    // Inline vertical level / hit-activity bar on right edge of pad
    {
      const float mh = ph - 14.0f;
      const ImVec2 m0 = cv.p(px + pw - 6.0f, py + 8.0f), m1 = cv.p(px + pw - 2.5f, py + 8.0f + mh);
      cv.dl->AddRectFilled(m0, m1, C.fieldBg, cv.d(1.2f));
      const float meterAmt = muted ? 0.04f : std::clamp(pLvl * (nm.empty() ? 0.12f : 0.72f) + flash * 0.28f, 0.04f, 1.0f);
      const float fh = std::max(cv.d(2.0f), (m1.y - m0.y - 2.0f) * meterAmt);
      cv.dl->AddRectFilled(ImVec2(m0.x + 0.5f, m1.y - 1.0f - fh), ImVec2(m1.x - 0.5f, m1.y - 1.0f),
                           theme::withAlpha(sel ? C.hot : pCol, sel ? 0.96f : 0.78f), cv.d(1.0f));
    }

    // Drag-and-drop audio file onto any pad
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_FILE")) {
        std::string path(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize));
        if (isAudioFile(path)) {
          PluginState ns = st;
          std::vector<LayerInfo> lsPad = readLayers(st, pk);
          if (lsPad.empty()) lsPad.push_back(LayerInfo{});
          lsPad[0].path = path;
          writeLayers(ns, pk, lsPad);
          ns.data = padDataSet(ns.data, "N" + std::to_string(pk + 1), "");
          setPluginState(a, t, ns, "load pad sample");
          ui.pad = pk;
        }
      }
      ImGui::EndDragDropTarget();
    }
    if (hov) a.setHint(keycaps::fill(i18n::N_("Pad %s (%s)   click: play (top = loud) · drop a sample"), {std::to_string(pk + 1), ntStr}));
    ImGui::PopID();
  }

  // Category legend + velocity/drop hint below 4x4 pads
  {
    const float ly = 451.0f;
    struct Leg { ImU32 col; const char* txt; };
    const Leg legs[5] = {{C.hot, "Kick/Snare"}, {C.mod, "Hats/Cym"}, {rose, "Clap/Rim"}, {purple, "808/FX"}, {C.led, "Perc"}};
    float lx = 22.0f;
    ImGui::PushFont(nullptr, cv.font(9.0f));
    for (const auto& lg : legs) {
      cv.dl->AddCircleFilled(cv.p(lx + 3.0f, ly + 5.5f), cv.d(2.6f), lg.col, 10);
      cv.dl->AddText(cv.p(lx + 8.5f, ly), C.textDim, lg.txt);
      lx += ui::TextSizeExact(lg.txt).x / std::max(0.25f, cv.s) + 15.5f;
    }
    ImGui::PopFont();
    ImGui::PushFont(nullptr, cv.font(9.0f));
    cv.dl->AddText(cv.p(22, 466), C.textFaint, "Click height = velocity \xC2\xB7 Drop any audio file onto a pad to load");
    ImGui::PopFont();
  }

  // ---- Left Column Bottom: 16-Pad Live Mixer Meters & Choke Groups (x=12, y=492, w=346, h=164)
  dusk::card(cv, 12, 492, 346, 164);
  {
    char mCap[24];
    if (mutedPadIdx >= 0) std::snprintf(mCap, sizeof mCap, "P%d MUTED", mutedPadIdx + 1);
    else std::snprintf(mCap, sizeof mCap, "BANK %s", bank == 0 ? "A" : "B");
    dusk::caption(cv, 22, 500, 326, "16-PAD LEVELS (FLASH ON HIT) & CHOKE GROUPS", mCap, mutedPadIdx >= 0 ? C.danger : C.textDim);
    if (mutedPadIdx >= 0) {
      ImGui::PushFont(a.fontMono, cv.font(9.5f));
      const ImVec2 cs = ui::TextSizeExact(mCap);
      ImGui::PopFont();
      const ImVec2 c1 = cv.p(348, 500);
      colourlog::keep(ImVec2(c1.x - cs.x, c1.y), ImVec2(c1.x, c1.y + cs.y), "mute");
    }

    auto [mp0, mp1] = dusk::well(cv, 22, 518, 326, 86);
    const float mw = mp1.x - mp0.x, mh = mp1.y - mp0.y;
    const float padX = cv.d(6.0f), topP = cv.d(8.0f), botP = cv.d(17.0f);
    const float barH = std::max(8.0f, mh - topP - botP);
    const float slot = (mw - padX * 2.0f) / 16.0f;
    const float bw = std::max(cv.d(6.0f), slot - cv.d(4.0f));
    ImGui::PushFont(a.fontMono, cv.font(9.0f));
    for (int i = 0; i < kPads; ++i) {
      const int pk = bank * kPads + i;
      const bool sel = (pk == pad);
      const bool muted = ed::bval(st, padE(pk, PadMute));
      const bool empty = padName(st, pk).empty();
      const float lvl = std::clamp(ed::val(st, padP(pk, PadLevel), 0.8f), 0.0f, 1.0f);
      const ImU32 pCol = padColour(st, C, pk);
      const float bx = mp0.x + padX + static_cast<float>(i) * slot + (slot - bw) * 0.5f;
      const ImVec2 b0(bx, mp0.y + topP), b1(bx + bw, mp0.y + topP + barH);
      cv.dl->AddRectFilled(b0, b1, C.fieldBg, cv.d(1.5f));
      const float fillAmt = muted ? 0.04f : std::clamp(lvl * (empty ? 0.10f : 0.72f) + padFlash[i] * 0.28f, 0.04f, 1.0f);
      const float fh = std::max(cv.d(2.0f), barH * fillAmt);
      cv.dl->AddRectFilled(ImVec2(b0.x + 0.5f, b1.y - fh), ImVec2(b1.x - 0.5f, b1.y),
                           theme::withAlpha(sel ? C.hot : pCol, muted ? 0.24f : 0.88f), cv.d(1.0f));
      if (sel) cv.dl->AddRect(ImVec2(b0.x - 1.0f, b0.y - 1.0f), ImVec2(b1.x + 1.0f, b1.y + 1.0f), C.hot, cv.d(2.0f), 0, 1.1f);
      char nBuf[6];
      std::snprintf(nBuf, sizeof nBuf, "%d", pk + 1);
      const ImVec2 nts = ui::TextSizeExact(nBuf);
      if (muted && !sel) {
        const ImVec2 n0(bx + (bw - nts.x) * 0.5f, mp1.y - cv.d(13.0f));
        colourlog::keep(n0, ImVec2(n0.x + nts.x, n0.y + nts.y), "mute");
      }
      cv.dl->AddText(ImVec2(bx + (bw - nts.x) * 0.5f, mp1.y - cv.d(13.0f)), sel ? C.hot : muted ? C.danger : C.textFaint, nBuf);
      // Clicking any meter strip selects that pad
      ImGui::PushID(pk + 800);
      ImGui::SetCursorScreenPos(ImVec2(bx - 1.0f, mp0.y));
      const bool mtrHit = ImGui::InvisibleButton("##pmtr", ImVec2(bw + 2.0f, mh));
      gsf::live::item(("meters/pad[#pad:" + std::to_string(pk + 1) + "]").c_str());  // K-482 H1
      if (a11ytree::collecting()) {  // K-475 A8f: a pad's level strip; a click shows that pad
        a11ytree::node(a11y::Role::Button, keycaps::fill(i18n::N_("Pad %s meter"), {std::to_string(pk + 1)}));
        if (sel) a11ytree::states(a11y::state::Selected);
      }
      if (mtrHit) ui.pad = pk;
      ImGui::PopID();
    }
    ImGui::PopFont();

    // Dynamic Choke Group summary pills (2 slots below meters)
    auto formatGroup = [&](int grpNum) -> std::string {
      auto it = chokeGroups.find(grpNum);
      if (it == chokeGroups.end() || it->second.empty()) return "Unassigned";
      std::string out;
      for (size_t k = 0; k < it->second.size() && k < 3; ++k) {
        if (k > 0) out += " \xE2\x86\x94 ";
        out += "P" + std::to_string(it->second[k] + 1);
      }
      if (it->second.size() == 1) {
        const std::string nm = padName(st, it->second[0]);
        if (!nm.empty()) out += " " + nm;
      }
      return out;
    };
    auto drawChokeBox = [&](float cx, const char* lbl, const std::string& val, ImU32 vCol) {
      const ImVec2 p0 = cv.p(cx, 614), p1 = cv.p(cx + 160, 638);
      cv.dl->AddRectFilled(p0, p1, C.fieldBg, cv.d(3.0f));
      cv.dl->AddRect(p0, p1, C.fieldBorder, cv.d(3.0f), 0, 1.0f);
      ImGui::PushFont(nullptr, cv.font(9.0f));
      const float ty = theme::textTop(ImGui::GetFont(), cv.font(9.0f), p0.y, p1.y - p0.y);
      cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), ty), C.textDim, lbl);
      ImGui::PopFont();
      ImGui::PushFont(a.fontMono, cv.font(9.0f));
      const float vy = theme::textTop(ImGui::GetFont(), cv.font(9.0f), p0.y, p1.y - p0.y);
      const ImVec2 vsz = ui::TextSizeExact(val.c_str());
      cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - vsz.x, vy), val == "Unassigned" ? C.textFaint : vCol, val.c_str());
      ImGui::PopFont();
    };
    drawChokeBox(22, "Cut Group 1", formatGroup(1), C.mod);
    drawChokeBox(188, "Cut Group 2", formatGroup(2), purple);
  }

  // ---- Right Column Top: Selected Pad Header Inspector (x=368, y=48, w=660, h=114)
  std::vector<LayerInfo> ls = readLayers(st, pad);
  dusk::card(cv, 368, 48, 660, 114, true);
  {
    const std::string pNm = padName(st, pad);
    const std::string pNt = ed::noteName(padNoteOf(st, pad));
    char hdrL[96], hdrR[48];
    std::snprintf(hdrL, sizeof hdrL, "SELECTED PAD \xC2\xB7 PAD %d / %d \xC2\xB7 %s (%s)",
                  pad % kPads + 1, kPads, pNm.empty() ? "EMPTY" : pNm.c_str(), pNt.c_str());
    std::snprintf(hdrR, sizeof hdrR, "BANK %s \xC2\xB7 %d %s", bank == 0 ? "A" : "B",
                  static_cast<int>(ls.size()), ls.size() == 1 ? "ACTIVE LAYER" : "ACTIVE LAYERS");
    // Compact prev/next pad arrows + caption
    const bool pprevHit = padButton(cv, "##pprev", 378, 53, 16, 15, "<", false, 0, 8.6f); gsf::live::item("previousPad"); if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Previous pad")); if (pprevHit) ui.pad = (pad + kPadsAll - 1) % kPadsAll;
    const bool pnextHit = padButton(cv, "##pnext", 396, 53, 16, 15, ">", false, 0, 8.6f); gsf::live::item("nextPad"); if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Next pad")); if (pnextHit) ui.pad = (pad + 1) % kPadsAll;
    dusk::caption(cv, 418, 56, 600, hdrL, hdrR, C.hot);
  }
  auto fmtPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
    return std::string(b);
  };
  dusk::knob(a, t, cv, padP(pad, PadLevel), 404, 75, 34, "Level", 56, C.hot, true, fmtPct);
  dusk::knob(a, t, cv, padP(pad, PadPan), 462, 75, 34, "Pan", 56, C.mod, false, fmtPanStr);
  dusk::knob(a, t, cv, padP(pad, PadTune), 520, 75, 34, "Tune", 58, purple, false, fmtTuneStr);
  dusk::knob(a, t, cv, padE(pad, PadStart), 578, 75, 34, C_("start position", "Start"), 54, C.led, false, fmtPct);

  // Row 1 toggles + Note selector (y=77, h=22)
  if (ed::bval(st, padE(pad, PadMute))) colourlog::keep(cv.p(620, 77), cv.p(674, 99), "mute");
  padTogglePill(a, t, cv, padE(pad, PadMute), 620, 77, 54, 22, "Mute", C.danger, false);
  padTogglePill(a, t, cv, padE(pad, PadSolo), 678, 77, 52, 22, "Solo", C.led, false);
  padTogglePill(a, t, cv, padP(pad, PadReverse), 734, 77, 64, 22, "Reverse", C.hot, false);
  padTogglePill(a, t, cv, padE(pad, PadOneShot), 802, 77, 74, 22, "One Shot", C.hot, false);  // K-542: switch faces in one row (a pair did not fit)
  padTogglePill(a, t, cv, padE(pad, PadVelScale), 880, 77, 76, 22, "Vel Scale", C.mod, false);
  // Pad MIDI Note draggable selector field (Auto shows "<Note>*")
  {
    const ParamId pid = t.pid(padE(pad, PadNote));
    auto desc = describeParam(a.doc.song(), pid);
    auto cur = getParam(a.doc.song(), pid);
    if (desc && cur) {
      double val = *cur;
      const ImVec2 np0 = cv.p(960, 77), np1 = cv.p(1018, 99);
      ImGui::PushID(padE(pad, PadNote));
      ImGui::SetCursorScreenPos(np0);
      ImGui::InvisibleButton("##pnote", ImVec2(np1.x - np0.x, np1.y - np0.y));
      const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
      pui::dragParamItem(a, pid, *desc, val, 140.0f, false);
      const int n = static_cast<int>(std::lround(val));
      const std::string nStr = n < 0 ? ed::noteName(padNoteOf(st, pad)) + "*" : ed::noteName(n);
      cv.dl->AddRectFilled(np0, np1, hov || act ? theme::mix(C.fieldBg, C.raisedTop, 0.28f) : C.fieldBg, cv.d(3.0f));
      cv.dl->AddRect(np0, np1, act || hov ? C.onBorder : C.fieldBorder, cv.d(3.0f), 0, 1.0f);
      ImGui::PushFont(a.fontMonoBold, cv.font(9.2f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.2f), np0, np1, C.hot, nStr.c_str());
      ImGui::PopFont();
      ImGui::PopID();
    }
  }

  // Row 2 routing & trigger mode combos (y=107, h=22)
  dusk::comboField(a, t, cv, padP(pad, PadCut), 620, 107, 98, 22, C_("choke group", "Cut"));
  dusk::comboField(a, t, cv, padE(pad, PadCutBy), 724, 107, 108, 22, "Cut By");
  dusk::comboField(a, t, cv, padE(pad, PadLayerMode), 838, 107, 180, 22, "Layer Mode", C.hot);
  ImGui::PushFont(nullptr, cv.font(9.0f));
  cv.dl->AddText(cv.p(620, 137), C.textFaint,
                 "Layer modes: Stack \xC2\xB7 Cycle \xC2\xB7 Cycle Back \xC2\xB7 Random \xC2\xB7 Random No Repeat");
  ImGui::PopFont();

  // ---- Right Column Middle: Dual Visualisers (Selected Layer Waveform + Pad Envelope)
  drawSelectedWaveform(a, t, cv, st, ui, pad, ls);
  drawEnvelopeCard(a, t, cv, st, ui, pad);

  // ---- Right Column Bottom: 4-Layer Velocity Matrix (up to 64 data layers)
  drawLayerMatrixCard(a, t, cv, st, ui, pad, ls);

  (void)P;
  dusk::end(cv);
}

// B2: the top strip (base note, velocity, master, banks, meter) on the plugin header row (b2ed strip pass).
constexpr pui::HeaderPartsEntry kHeaderParts[] = {
    {"gl.pads", b2ed::stripParts<editorFpc, 226, 1014, 24, 140>},
};

}  // namespace

pui::HeaderPartsFn padsHeaderParts(const std::string& type) { return pui::findParts(kHeaderParts, type); }

bool padsLoadSample(App& a, const PluginTarget& t, const std::string& path, int pad, int layer) {
  const PluginState* cur = t.state(a.doc.song());
  if (!cur || cur->type != "gl.pads") return false;
  const FpcUi& ui = fpcUi[t.key()];
  const int pk = std::clamp(pad >= 0 ? pad : ui.pad, 0, kPadsAll - 1);
  PluginState ns = *cur;
  std::vector<LayerInfo> nl = readLayers(*cur, pk);
  if (nl.empty()) nl.push_back(LayerInfo{});
  const int lk = layer >= 0 ? layer : ui.layer;
  nl[static_cast<size_t>(gl::clampSafe(lk, 0, static_cast<int>(nl.size()) - 1))].path = path;
  writeLayers(ns, pk, nl);
  setPluginState(a, t, ns, "load pad sample");
  return true;
}

bool drawPadsEditorJ2(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st || st->type != "gl.pads") return false;
  editorFpc(a, t, width);
  return true;
}

}  // namespace gl
