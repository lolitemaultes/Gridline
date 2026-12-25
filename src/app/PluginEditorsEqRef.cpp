// Gridline — Parametric EQ editor on the Dusk Grid (round 21, Option A), 900 px design width:
// title band; Response card (zone row, the graph) and Bands card (per band 1-7: type, order, gain fader,
// solo, frequency and width; the output fader) side by side; the bottom strip (settings, linear phase,
// high quality, listen, monitor, store and recall).
//
// Graph: log 20 Hz-20 kHz x +-18 dB; octave (C) and frequency labels inside the plot; histogram / heat map
// of the monitored signal; per-band response fills in the band colours (the engine's own band designs);
// numbered band tokens; a readout chip at the pointer.
//   drag token          frequency (x) + gain (y); Shift or Ctrl: fine (a sixth); with "band solo on
//                       Shift" on, Shift also lets the band be heard alone while held
//   middle drag         width (x) + gain (y)
//   wheel over token    width (Shift: gain); elsewhere: output level; Ctrl = 5x steps
//   drag empty graph    output level
//   Alt + click         reset the band's gain, frequency and width
//   double-click token  reset the band's gain, frequency and width; double-click empty graph: enable a
//                       free band there
//   right-click token   band menu (reset, type, order, key = snap to a note, enabled, listen, typed values)
#include <map>
#include "A11yGraphUi.h"  // K-475
#include "../core/I18n.h"
#include "../core/PluginBrand.h"
#include "../engine/Dsp.h"
#include "../engine/EqDesign.h"
#include "../engine/LiveGraph.h"
#include "DeviceViews.h"
#include "GraphPoint.h"
#include "PluginEditorsCommon.h"
#include "PluginSkin.h"
#include "../packs/synths/synths_dusk_ui.h"
#include "DuskGridUi.h"
#include "TypeInMenu.h"
#include "../core/ClampSafe.h"
#include "../core/KeyCaps.h"

namespace gl {

using theme::pal;
using namespace pp;

namespace {

using namespace ed;

// Band colours (reference wheel fills) and the panel palette.
const uint32_t kBandHex[kEqBands] = {0x8550C7, 0xC550A2, 0xC56451, 0xC3C751, 0x5CC651, 0x4FC6A9, 0x4F7FC7};

bool hasGain(int type) { return type == EqLowShelf || type == EqPeak || type == EqHighShelf; }
bool isCut(int type) { return type == EqLowCut || type == EqHighCut; }

const char* kTypeNames[8] = {"Off", "Low cut", "Band pass", "High cut", "Notch", "Low shelf", "Peak", "High shelf"};
const char* kOrderShort[7] = {"8\xC2\xB7", "6\xC2\xB7", "4\xC2\xB7", "2", "4", "6", "8"};  // steep marked with a dot
const char* kOrderNames[7] = {"Steep 8", "Steep 6", "Steep 4", i18n::N_("Normal (2)"), "Gentle 4", "Gentle 6", "Gentle 8"};

// Filter-shape glyph for a band type.
void typeGlyph(ImDrawList* dl, int type, ImVec2 c, float w, float h, ImU32 col, float th = 1.3f) {
  ImVec2 pts[12];
  int n = 0;
  float x0 = c.x - w / 2, y0 = c.y - h / 2;
  auto P = [&](float x, float y) { pts[n++] = ImVec2(x0 + x * w, y0 + y * h); };
  switch (type) {
    case EqLowCut: P(0.05f, 1); P(0.35f, 0.35f); P(0.5f, 0.3f); P(1, 0.3f); break;
    case EqHighCut: P(0, 0.3f); P(0.5f, 0.3f); P(0.65f, 0.35f); P(0.95f, 1); break;
    case EqBandPass: P(0.05f, 1); P(0.35f, 0.4f); P(0.5f, 0.05f); P(0.65f, 0.4f); P(0.95f, 1); break;
    case EqNotch: P(0, 0.2f); P(0.38f, 0.2f); P(0.5f, 1); P(0.62f, 0.2f); P(1, 0.2f); break;
    case EqLowShelf: P(0, 0.1f); P(0.3f, 0.1f); P(0.6f, 0.65f); P(1, 0.65f); break;
    case EqHighShelf: P(0, 0.65f); P(0.4f, 0.65f); P(0.7f, 0.1f); P(1, 0.1f); break;
    case EqPeak: P(0, 0.75f); P(0.3f, 0.7f); P(0.5f, 0.05f); P(0.7f, 0.7f); P(1, 0.75f); break;
    default:
      dl->AddLine(ImVec2(x0 + w * 0.25f, y0 + h * 0.5f), ImVec2(x0 + w * 0.75f, y0 + h * 0.5f), col, th);
      return;
  }
  dl->AddPolyline(pts, n, col, 0, th);
}

struct EqUi {
  int selected = -1;  // band whose readout / menu is current
  int hover = -1;
  int drag = -1;      // band being dragged
  graphpt::DragAnchor dragX, dragY;  // K-538: the token's x (px) and gain (dB) from the press: it stays under the pointer
  int dragMode = 0;   // 0 freq+level, 1 freq+width (solo), 2 width+level
  bool soloHeld = false;
  int listenBefore = 0;
  uint64_t gesture = 0;
  std::vector<float> hist, hold;           // smoothed histogram (dB) + peak hold
  std::vector<std::vector<float>> heat;    // heat-map rows (newest first), dB
  ImVec2 dragAcc{0, 0};
};
std::map<uint64_t, EqUi> eqUis;

constexpr float kW = 900, kH = 492;  // Dusk Grid design size (round 21)

// Resets a band's level / frequency / width to its defaults (keeps the type).
void resetBandValues(PluginState& ns, int b) {
  PluginState def = defaultPluginState(ns.type);
  for (int idx : {eqParam(b, EqGain), eqParam(b, EqFreq), eqFl(b, EqWidth)}) ns.params[static_cast<size_t>(idx)] = def.params[static_cast<size_t>(idx)];
}

// Changing a band's type resets its width to the type's natural default
// (cuts: Butterworth, band / notch / peak: 2 octaves, shelves: slope 1).
float defaultWidthFor(int type) {
  if (isCut(type)) return static_cast<float>(1.0 - std::cbrt(1.0 / 11.0));
  if (type == EqLowShelf || type == EqHighShelf) return 40124.0f / 65536.0f;
  return 25412.0f / 65536.0f;
}
void setBandType(App& a, const PluginTarget& t, const PluginState& st, int b, int type) {
  PluginState ns = st;
  ns.params[static_cast<size_t>(eqParam(b, EqType))] = static_cast<float>(type);
  ns.params[static_cast<size_t>(eqFl(b, EqWidth))] = defaultWidthFor(type);
  setPluginState(a, t, ns, "EQ band type");
}

void bandMenu(App& a, const PluginTarget& t, const PluginState& st, int b) {
  ImGui::TextDisabled(i18n::tr("Band %d (%s)"), b + 1, kTypeNames[std::clamp(ival(st, eqParam(b, EqType)), 0, 7)]);
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Reset"))) {
    PluginState ns = st, def = defaultPluginState(st.type);
    for (int idx : {eqParam(b, EqType), eqParam(b, EqGain), eqParam(b, EqFreq), eqFl(b, EqWidth), eqFl(b, EqFlOrder), eqExt(b, EqEnabled)})
      ns.params[static_cast<size_t>(idx)] = def.params[static_cast<size_t>(idx)];
    setPluginState(a, t, ns, "reset EQ band");
  }
  int cur = ival(st, eqParam(b, EqType));
  if (ImGui::BeginMenu(i18n::tr("Type"))) {
    static const int order[8] = {EqOff, EqHighCut, EqBandPass, EqLowCut, EqNotch, EqLowShelf, EqPeak, EqHighShelf};
    for (int i : order) {
      ImVec2 ip = ImGui::GetCursorScreenPos();
      if (ImGui::MenuItem((std::string("      ") + kTypeNames[i]).c_str(), nullptr, i == cur) && i != cur) setBandType(a, t, st, b, i);
      typeGlyph(ImGui::GetWindowDrawList(), i, ImVec2(ip.x + 12, ip.y + 8), 18, 9, pal().text);
    }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr(C_("filter order", "Order")))) {
    int o = ival(st, eqFl(b, EqFlOrder), EqOrd2);
    for (int k = 0; k < 7; ++k)
      if (ImGui::MenuItem(i18n::tr(kOrderNames[k]), nullptr, k == o)) a.doc.setParam(t.pid(eqFl(b, EqFlOrder)), k, false);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Key"))) {
    // Notes between 20 Hz and 20 kHz, grouped by note name (octaves inside).
    static const char* nm[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    double hz = val(st, eqParam(b, EqFreq));
    int curNote = static_cast<int>(std::lround(69 + 12 * std::log2(std::max(hz, 1.0) / 440.0)));
    for (int pc = 0; pc < 12; ++pc)
      if (ImGui::BeginMenu(nm[pc])) {
        for (int oct = -1; oct <= 9; ++oct) {
          int note = (oct + 1) * 12 + pc;
          double f = 440.0 * std::pow(2.0, (note - 69) / 12.0);
          if (f < 20.0 || f > 20000.0) continue;
          char buf[48];
          std::snprintf(buf, sizeof buf, "%s%d - %.1f Hz", nm[pc], oct, f);
          if (ImGui::MenuItem(buf, nullptr, note == curNote)) a.doc.setParam(t.pid(eqParam(b, EqFreq)), f, false);
        }
        ImGui::EndMenu();
      }
    ImGui::EndMenu();
  }
  ImGui::Separator();
  bool en = bval(st, eqExt(b, EqEnabled), true);
  if (ImGui::MenuItem(i18n::tr("Enabled"), nullptr, en)) a.doc.setParam(t.pid(eqExt(b, EqEnabled)), en ? 0 : 1, false);
  int lis = ival(st, EqListen);
  if (ImGui::MenuItem(i18n::tr("Solo (listen)"), nullptr, lis == b + 1)) a.doc.setParam(t.pid(EqListen), lis == b + 1 ? 0 : b + 1, false);
}

void choiceMenu(App& a, const PluginTarget& t, const PluginState& st, int param, const char* label) {
  auto d = describeParam(a.doc.song(), t.pid(param));
  if (!d) return;
  if (ImGui::BeginMenu(label)) {
    int cur = ival(st, param);
    for (size_t k = 0; k < d->choices.size(); ++k)
      if (ImGui::MenuItem(d->choices[k].c_str(), nullptr, static_cast<int>(k) == cur)) a.doc.setParam(t.pid(param), static_cast<double>(k), false);
    ImGui::EndMenu();
  }
}

void optionsMenu(App& a, const PluginTarget& t, const PluginState& st) {
  ImGui::TextDisabled("%s", i18n::tr("Options"));
  ImGui::Separator();
  choiceMenu(a, t, st, EqSoloShift, "Band solo on Shift");
  choiceMenu(a, t, st, EqHQ, "Quality");
  choiceMenu(a, t, st, EqLinear, "Linear phase");
  ImGui::Separator();
  ImGui::TextDisabled("%s", i18n::tr("Visualization"));
  choiceMenu(a, t, st, EqMonitor, "Monitor");
  bool tok = bval(st, EqTokens, true);
  if (ImGui::MenuItem(i18n::tr("Band tokens"), nullptr, tok)) a.doc.setParam(t.pid(EqTokens), tok ? 0 : 1, false);
  bool ph = bval(st, EqPhaseView);
  if (ImGui::MenuItem(i18n::tr("Phase rotation"), nullptr, ph)) a.doc.setParam(t.pid(EqPhaseView), ph ? 0 : 1, false);
  ImGui::Separator();
  ImGui::TextDisabled("%s", i18n::tr("Histogram"));
  choiceMenu(a, t, st, EqSpectrum, "Enabled");
  choiceMenu(a, t, st, EqHistRange, "Range");
  choiceMenu(a, t, st, EqPivot, "Pivot slope");
  choiceMenu(a, t, st, EqSmoothing, "Time smoothing");
  bool avg = bval(st, EqHistAvg);
  if (ImGui::MenuItem(i18n::tr("Average mode"), nullptr, avg)) a.doc.setParam(t.pid(EqHistAvg), avg ? 0 : 1, false);
  ImGui::Separator();
  ImGui::TextDisabled("%s", i18n::tr("Heat map"));
  choiceMenu(a, t, st, EqHeatmap, "Position");
}

using dusk::Canvas;
namespace lg = dusk::lg;

ImU32 bandCol(int b) { return theme::litRole(kBandHex[std::clamp(b, 0, kEqBands - 1)]); }

std::string hzText(double hz) {
  char b[24];
  if (hz >= 10000) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000);
  else if (hz >= 1000) std::snprintf(b, sizeof b, "%.2f kHz", hz / 1000);
  else std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return b;
}

// The graph's readout of a band: "Band 5 · 3.20 kHz · +3.0 dB · 2.0 oct".
std::string bandChip(const PluginState& st, int b) {
  const int type = std::clamp(ival(st, eqParam(b, EqType)), 0, 7);
  std::string s = std::string(i18n::tr("Band")) + " " + std::to_string(b + 1) + " \xC2\xB7 " + kTypeNames[type] + " \xC2\xB7 " + hzText(val(st, eqParam(b, EqFreq)));
  char buf[48];
  if (hasGain(type)) {
    std::snprintf(buf, sizeof buf, " \xC2\xB7 %+.1f dB", val(st, eqParam(b, EqGain)));
    s += buf;
  }
  std::snprintf(buf, sizeof buf, " \xC2\xB7 %.0f%%", val(st, eqFl(b, EqWidth)) * 100.0);
  s += buf;
  if (!bval(st, eqExt(b, EqEnabled), true)) s += std::string(" \xC2\xB7 ") + i18n::tr("muted");
  return s;
}

// A small cell that opens a list (a band's type or order): the face, `draw` paints its content; click: the
// list, wheel: steps, right-click: the parameter menu. `pick` applies a choice.
template <class Draw, class Item, class Pick>
void listCell(App& a, const PluginTarget& t, const Canvas& cv, const char* id, int param, float x, float y, float w, float h, int cur, int n,
              const char* hint, Draw draw, Item item, Pick pick) {
  const ParamId pid = t.pid(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const std::string list = std::string(id) + "list";  // K-678: a list of its own (Type and Order are on one id level)
  if (ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y))) ImGui::OpenPopup(list.c_str());
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid);
  lg::face(cv, p0, p1, false, hov, 0);
  draw(p0, p1, hov);
  if (hov) {
    app().setHint(hint);
    if (ImGui::GetIO().MouseWheel != 0.0f) {
      const int next = gl::clampSafe(cur - static_cast<int>(ImGui::GetIO().MouseWheel), 0, n - 1);
      if (next != cur) pick(next);
    }
  }
  if (ImGui::BeginPopup(list.c_str())) {
    for (int i = 0; i < n; ++i) item(i, i == cur);
    ImGui::EndPopup();
  }
  lg::geo("btn", id, x, y, w, h);
}

// A vertical fader in the band block: a slot, the value from zero (or the bottom) in `col`, a handle.
void vfader(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, float h, ImU32 col, bool dim, const char* gname) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto d = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!d || !cur) return;
  double v = *cur;
  constexpr float hw = 10, hh = 10;  // handle half width, height
  ImGui::PushID(param + 104723);
  const ImVec2 p0 = cv.p(cx - hw, y), p1 = cv.p(cx + hw, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##vf", ImVec2(p1.x - p0.x, p1.y - p0.y));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  audit::nextKind(align::kKnob);
  const float top = cv.p(0, y + hh * 0.5f).y, len = cv.d(h - hh);
  const bool changed = pui::dragParamTrack(a, pid, *d, v, top, len, false);
  const double disp = changed ? v : pui::shownValue(a, pid, v);
  const float n = static_cast<float>(std::clamp(d->toNormalized(disp), 0.0, 1.0));
  const float z = static_cast<float>(d->min < 0 && d->max > 0 ? d->toNormalized(0.0) : 0.0);
  auto yAt = [&](float nn) { return top + len * (1.0f - nn); };
  const float sx = cv.p(cx, 0).x;
  cv.dl->AddRectFilled(ImVec2(sx - cv.d(2.0f), top), ImVec2(sx + cv.d(2.0f), top + len), cv.c.fieldBg, cv.d(2.0f));
  cv.dl->AddRect(ImVec2(sx - cv.d(2.0f), top), ImVec2(sx + cv.d(2.0f), top + len), cv.c.fieldBorder, cv.d(2.0f), 0, 1.0f);
  const ImU32 fc = dim ? theme::withAlpha(col, 0.35f) : col;
  if (std::fabs(n - z) > 0.002f) cv.dl->AddRectFilled(ImVec2(sx - cv.d(1.5f), std::min(yAt(n), yAt(z))), ImVec2(sx + cv.d(1.5f), std::max(yAt(n), yAt(z))), fc);
  cv.dl->AddLine(ImVec2(sx - cv.d(5.0f), yAt(z)), ImVec2(sx + cv.d(5.0f), yAt(z)), cv.c.textFaint, 1.0f);
  const ImVec2 h0(sx - cv.d(hw - 1.0f), yAt(n) - cv.d(hh * 0.5f)), h1(sx + cv.d(hw - 1.0f), yAt(n) + cv.d(hh * 0.5f));
  dusk::vgradRect(cv.dl, h0, h1, hov || act ? theme::mix(cv.c.raisedTop, cv.c.text, 0.12f) : cv.c.raisedTop, cv.c.raisedBot, cv.d(2.5f));
  cv.dl->AddRect(h0, h1, act ? col : cv.c.raisedBorder, cv.d(2.5f), 0, 1.0f);
  cv.dl->AddLine(ImVec2(h0.x + cv.d(3.0f), (h0.y + h1.y) * 0.5f), ImVec2(h1.x - cv.d(3.0f), (h0.y + h1.y) * 0.5f), fc, cv.d(2.0f));
  ImGui::PopID();
  lg::geo("knob", gname, cx - hw, y, 2 * hw, h);
}
}  // namespace

// The band the EQ's editor has selected, shared with the device row's compact view (K-112c).
int devview::eqSelectedBand(const PluginTarget& t) {
  const auto it = eqUis.find(t.key());
  return it == eqUis.end() ? -1 : it->second.selected;
}
void devview::eqSelectBand(const PluginTarget& t, int band) { eqUis[t.key()].selected = band; }

void editorEqRef(App& a, const PluginTarget& t, float width) {
  const Song& song = a.doc.song();
  const PluginState* sp = t.state(song);
  if (!sp) return;
  const PluginState st = *sp;
  EqUi& ui = eqUis[t.key()];
  ImGuiIO& io = ImGui::GetIO();
  const double sr = a.engine.sampleRate();
  ImGui::PushID("gl.eq");
  const Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  ImDrawList* dl = cv.dl;
  packs::synths::duskx::titleBand(a, cv, "gl.eq", 6, 0, kW - 12, 0);
  const float M = lg::kM, G = lg::kGap, Pd = lg::kPad, C = lg::kCtl;
  const ImU32 accent = theme::litRole(theme::role::kGraph);
  const int listen = ival(st, EqListen);
  const bool classicMain = val(st, EqModel, 1) >= 1.5f;  // J-26 classic model: linear output gain
  const int mainParam = classicMain ? EqMainLin : EqMain;

  // ================================================================ Response card
  constexpr float cy = 46, ch = 372, cw = 560;
  const int monitor = ival(st, EqMonitor, 2), histMode = ival(st, EqSpectrum, 1), heatPos = ival(st, EqHeatmap);
  {
    std::string note;
    if (monitor == 0) note = i18n::tr("monitor off");
    else note = std::string(histMode > 0 ? i18n::tr("histogram") : heatPos > 0 ? i18n::tr("heat map") : i18n::tr("no display")) + " \xC2\xB7 " +
                (monitor == 1 ? i18n::tr("input") : i18n::tr("output"));
    lg::card(cv, "response", M, cy, cw, ch, "Response", accent, note.c_str());
  }
  const float gx = M + Pd, gwD = cw - 2 * Pd, zy0 = cy + lg::kTitleH, zh = 18;
  const float wy = zy0 + zh + 4, whD = cy + ch - Pd - wy;
  const auto wellRect = dusk::well(cv, gx, wy, gwD, whD);
  lg::geo("display", "graph", gx, wy, gwD, whD);
  const ImVec2 g0 = wellRect.first, g1 = wellRect.second;
  const float gw = g1.x - g0.x, gh = g1.y - g0.y;
  auto fx = [&](double hz) { return g0.x + gw * static_cast<float>(std::log(std::max(hz, 1.0) / 20.0) / std::log(1000.0)); };
  auto xf = [&](float x) { return 20.0 * std::pow(1000.0, std::clamp((x - g0.x) / gw, 0.0f, 1.0f)); };
  auto dy = [&](double db) { return g0.y + gh * (0.5f - static_cast<float>(db / 36.0)); };
  // Zone row over the graph.
  {
    static const struct { double lo, hi; const char* name; } zones[] = {
        {20, 60, "Sub"}, {60, 250, "Bass"}, {250, 1500, "Low mid"}, {1500, 6000, "High mid"}, {6000, 20000, "Treble"}};
    const float r0 = cv.p(0, zy0).y, r1 = cv.p(0, zy0 + zh).y;
    ImGui::PushFont(app().fontBold, cv.font(lg::kFCap));
    for (const auto& z : zones) {
      const float x0 = fx(z.lo), x1 = fx(z.hi);
      if (z.lo > 20) dl->AddLine(ImVec2(x0, r0 + cv.d(3.0f)), ImVec2(x0, r1 - cv.d(3.0f)), cv.c.gridLine, 1.0f);
      const std::string u = lg::upper(i18n::tr(z.name));
      theme::centreText(dl, ImGui::GetFont(), cv.font(lg::kFCap), ImVec2(x0, r0), ImVec2(x1, r1), cv.c.textDim, u.c_str());
    }
    ImGui::PopFont();
  }
  ImGui::SetCursorScreenPos(g0);
  ImGui::InvisibleButton("##eqgraph", ImVec2(gw, gh), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Frequency response"));
  const ImGuiID graphItem = ImGui::GetItemID();
  const bool gHov = ImGui::IsItemHovered(), gAct = ImGui::IsItemActive();
  // The wheel over the graph steps a band's width or the output level (below): the window must not also
  // scroll under it (a tall editor in a scrolling window moved another control under the pointer).
  if (gHov) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
  dl->PushClipRect(g0, g1, true);

  // Histogram / heat map of the monitored signal.
  if (monitor > 0 && (histMode > 0 || heatPos > 0)) {
    const int N = 160;
    float db[N];
    pui::spectrum(monitor == 1 && t.inputTap(a) ? t.inputTap(a) : t.tap(a), t.key() ^ (monitor == 1 ? 0x1D00ull : 0), N, db, sr);
    static const float kSmooth[5] = {1.0f, 0.6f, 0.35f, 0.18f, 0.08f};
    float k = kSmooth[std::clamp(ival(st, EqSmoothing, 2), 0, 4)];
    if (bval(st, EqHistAvg)) k *= 0.05f;  // average mode: long-term mean
    static const float kPivot[5] = {0, 1.5f, 3, 4.5f, 6};
    const float pivot = kPivot[std::clamp(ival(st, EqPivot, 2), 0, 4)];
    if (static_cast<int>(ui.hist.size()) != N) ui.hist.assign(N, -140.f), ui.hold.assign(N, -140.f);
    for (int i = 0; i < N; ++i) {
      const double hz = 20.0 * std::pow(1000.0, (i + 0.5) / N);
      const float v = db[i] + pivot * static_cast<float>(std::log2(hz / 1000.0));
      ui.hist[static_cast<size_t>(i)] += (v - ui.hist[static_cast<size_t>(i)]) * k;
      ui.hold[static_cast<size_t>(i)] = std::max(ui.hold[static_cast<size_t>(i)] - 0.2f, ui.hist[static_cast<size_t>(i)]);
    }
    const int range = ival(st, EqHistRange, 1);
    float top = 0, floorDb = range == 0 ? -60.f : range == 1 ? -90.f : range == 2 ? -120.f : -90.f;
    if (range == 3) {  // matched: follow the loudest bin
      float mx = -140;
      for (float v : ui.hist) mx = std::max(mx, v);
      top = std::max(-60.f, mx + 3), floorDb = top - 60;
    }
    auto ly = [&](float v) { return g1.y - std::clamp((v - floorDb) / (top - floorDb), 0.0f, 1.0f) * gh; };
    if (heatPos > 0) {
      ui.heat.insert(ui.heat.begin(), ui.hist);
      if (ui.heat.size() > 48) ui.heat.pop_back();
      const float hy0 = heatPos == 2 ? g0.y + gh * 0.6f : g0.y, hy1 = heatPos == 1 ? g0.y + gh * 0.4f : g1.y;
      const float rowH = (hy1 - hy0) / 48.0f;
      for (size_t r = 0; r < ui.heat.size(); ++r)
        for (int i = 0; i < N; ++i) {
          const float v = std::clamp((ui.heat[r][static_cast<size_t>(i)] - floorDb) / (top - floorDb), 0.0f, 1.0f);
          if (v < 0.05f) continue;
          const float x0 = g0.x + gw * i / N, x1 = g0.x + gw * (i + 1) / N;
          const float y = heatPos == 2 ? hy1 - (r + 1) * rowH : hy0 + r * rowH;
          dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + rowH + 0.5f), theme::withAlpha(cv.c.text, v * 0.22f));
        }
    }
    if (histMode > 0) {
      ImVec2 poly[N];
      for (int i = 0; i < N; ++i) {
        const float x0 = g0.x + gw * i / N, x1 = g0.x + gw * (i + 1) / N, y = ly(ui.hist[static_cast<size_t>(i)]);
        dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, g1.y), theme::withAlpha(cv.c.text, cv.c.dark ? 0.07f : 0.09f));
        poly[i] = ImVec2((x0 + x1) * 0.5f, y);
      }
      dl->AddPolyline(poly, N, theme::withAlpha(cv.c.text, 0.22f), 0, 1.0f);
      if (histMode == 2) {
        for (int i = 0; i < N; ++i) poly[i].y = ly(ui.hold[static_cast<size_t>(i)]);
        dl->AddPolyline(poly, N, theme::withAlpha(cv.c.textDim, 0.6f), 0, 1.0f);
      }
    }
  }
  // Grid: decades strong, the rest faint; 6 dB lines; octave (C) and frequency labels inside the plot.
  for (int dec = 1; dec <= 4; ++dec)
    for (int m = 1; m <= 9; ++m) {
      const double hz = std::pow(10.0, dec) * m;
      if (hz <= 20.0 || hz >= 20000.0) continue;
      dl->AddLine(ImVec2(fx(hz), g0.y + 1), ImVec2(fx(hz), g1.y - 1), m == 1 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
    }
  for (int db = -12; db <= 12; db += 6) dl->AddLine(ImVec2(g0.x + 1, dy(db)), ImVec2(g1.x - 1, dy(db)), db == 0 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
  {
    ImGui::PushFont(app().fontMono, cv.font(lg::kFCap));
    const float fh = ImGui::GetFontSize();
    for (int db = 12; db >= -12; db -= 6) {
      char buf[8];
      std::snprintf(buf, sizeof buf, db == 0 ? "0" : "%+d", db);
      // K-539: a band token at the low edge lies where the label is: the token shows, the label steps aside
      const ImVec2 at(g0.x + cv.d(6.0f), dy(db) - fh - cv.d(1.0f));
      const ImVec2 sz = ImGui::CalcTextSize(buf);
      bool underToken = false;
      if (bval(st, EqTokens, true))
        for (int b = 0; b < kEqBands && !underToken; ++b) {
          const int type = ival(st, eqParam(b, EqType));
          if (type == EqOff) continue;
          const float r = cv.d(7.5f) * 1.7f, tx = std::max(fx(val(st, eqParam(b, EqFreq))), g0.x + cv.d(7.5f)),
                      ty = hasGain(type) ? dy(val(st, eqParam(b, EqGain))) : dy(0);
          underToken = tx - r < at.x + sz.x && tx + r > at.x && ty - r < at.y + sz.y && ty + r > at.y;
        }
      if (!underToken) dl->AddText(at, cv.c.textDim, buf);
    }
    const double c1 = 440.0 * std::pow(2.0, (24 - 69) / 12.0);  // C1
    for (int o = 1; o <= 9; ++o) {
      char buf[8];
      std::snprintf(buf, sizeof buf, "C%d", o);
      const float x = fx(c1 * std::pow(2.0, o - 1));
      dl->AddLine(ImVec2(x, g0.y + 1), ImVec2(x, g0.y + cv.d(5.0f)), cv.c.textFaint, 1.0f);
      dl->AddText(ImVec2(x + cv.d(3.0f), g0.y + cv.d(4.0f)), cv.c.textDim, buf);  // over the band shading: the dB labels' ink (k457)
    }
    for (double hz : {100.0, 1000.0, 10000.0}) {
      const char* s = hz < 1000 ? "100" : hz < 10000 ? "1k" : "10k";
      dl->AddText(ImVec2(fx(hz) + cv.d(4.0f), g1.y - fh - cv.d(4.0f)), cv.c.textDim, s);
    }
    ImGui::PopFont();
  }

  // Band responses.
  // J-68: the band responses come from the biquads the engine designs
  // (designEqBand / eqBandMagnitude) and are recomputed only when a parameter,
  // the sample rate or the graph width changes.
  EqBandFilters f[kEqBands];
  for (int b = 0; b < kEqBands; ++b) designEqBand(st, b, sr, f[b]);
  const int W = std::max(2, static_cast<int>(gw / 2));
  struct EqCurves {
    std::vector<double> band[kEqBands], total;
  };
  const uint64_t eqIn = livegraph::Hasher().floats(st.params).d(sr).i(W).value();
  const EqCurves& ec = livegraph::memo<EqCurves>(t.key(), 0x45514331).get(eqIn, [&](EqCurves& o) {
    o.total.assign(static_cast<size_t>(W), 0.0);
    for (int b = 0; b < kEqBands; ++b) {
      o.band[b].clear();
      if (f[b].count == 0) continue;
      o.band[b].resize(static_cast<size_t>(W));
      for (int i = 0; i < W; ++i) {
        const double v = dsp::gainToDb(eqBandMagnitude(f[b], xf(g0.x + gw * i / (W - 1)), sr));
        o.band[b][static_cast<size_t>(i)] = v;
        o.total[static_cast<size_t>(i)] += v;
      }
    }
  });
  const std::vector<double>& total = ec.total;
  std::vector<ImVec2> pts(static_cast<size_t>(W));
  const float zy = dy(0);
  for (int b = 0; b < kEqBands; ++b) {
    if (ec.band[b].empty()) continue;
    const ImU32 bc = bandCol(b);
    for (int i = 0; i < W; ++i) pts[static_cast<size_t>(i)] = ImVec2(g0.x + gw * i / (W - 1), dy(std::clamp(ec.band[b][static_cast<size_t>(i)], -40.0, 40.0)));
    const bool sel = b == ui.selected || b == ui.hover || b == ui.drag;
    dusk::fillUnder(dl, pts.data(), W, zy, bc, sel ? 0.30f : 0.14f, sel ? 0.30f : 0.14f);
    dl->AddPolyline(pts.data(), W, theme::withAlpha(bc, sel ? 1.0f : 0.55f), 0, cv.d(sel ? 1.5f : 1.0f));
  }
  if (listen > 0) {
    dsp::Biquad lb;
    designEqListen(st, listen - 1, sr, lb, ival(st, EqSoloShift, 1));
    for (int i = 0; i < W; ++i) {
      const float x = g0.x + gw * i / (W - 1);
      pts[static_cast<size_t>(i)] = ImVec2(x, dy(std::clamp(dsp::gainToDb(lb.magnitude(xf(x), sr)), -40.0, 40.0)));
    }
    dusk::glowPoly(dl, pts.data(), W, bandCol(listen - 1), cv.d(2.0f), cv.c.dark);
  } else {
    const double mainDb = classicMain ? dsp::gainToDb(std::max(1e-6, static_cast<double>(val(st, EqMainLin, 1)))) : val(st, EqMain);
    for (int i = 0; i < W; ++i) pts[static_cast<size_t>(i)] = ImVec2(g0.x + gw * i / (W - 1), dy(std::clamp(total[static_cast<size_t>(i)] + mainDb, -40.0, 40.0)));
    dusk::glowPoly(dl, pts.data(), W, accent, cv.d(1.8f), cv.c.dark);
  }
  // Phase rotation: the minimum-phase response's phase (+-180 degrees over the graph height), dashed.
  if (bval(st, EqPhaseView) && ival(st, EqLinear) == 0) {
    for (int i = 0; i < W; ++i) {
      const double hz = xf(g0.x + gw * i / (W - 1)), w = dsp::kTwoPi * hz / sr;
      double phase = 0;
      const double c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2 * w), s2 = std::sin(2 * w);
      for (int b = 0; b < kEqBands; ++b)
        for (int k = 0; k < f[b].count; ++k) {
          const dsp::Biquad& q = f[b].stage[k];
          phase += std::atan2(-(q.b1 * s1 + q.b2 * s2), q.b0 + q.b1 * c1 + q.b2 * c2) - std::atan2(-(q.a1 * s1 + q.a2 * s2), 1 + q.a1 * c1 + q.a2 * c2);
        }
      phase = std::remainder(phase, dsp::kTwoPi);
      pts[static_cast<size_t>(i)] = ImVec2(g0.x + gw * i / (W - 1), g0.y + gh * (0.5f - static_cast<float>(phase / dsp::kTwoPi)));
    }
    const ImU32 pc = theme::litRole(theme::role::kView, 0.8f);
    for (int i = 0; i + 1 < W; ++i)
      if (std::fabs(pts[static_cast<size_t>(i + 1)].y - pts[static_cast<size_t>(i)].y) < gh * 0.5f && (i / 3) % 2 == 0)
        dl->AddLine(pts[static_cast<size_t>(i)], pts[static_cast<size_t>(i + 1)], pc, cv.d(1.2f));
  }
  // Tokens: frequency on x, level on y (gain types) or 0 dB.
  ImVec2 tok[kEqBands];
  for (int b = 0; b < kEqBands; ++b) {
    const int type = ival(st, eqParam(b, EqType));
    tok[b] = ImVec2(fx(val(st, eqParam(b, EqFreq))), hasGain(type) ? dy(val(st, eqParam(b, EqGain))) : zy);
  }
  {
    pui::DevPoints dp;
    dp.x0 = g0.x, dp.y0 = g0.y, dp.x1 = g1.x, dp.y1 = g1.y;
    dp.drag = gAct ? ui.drag : -1;
    dp.hot = ui.hover;
    for (int b = 0; b < kEqBands; ++b) dp.pts.push_back({(tok[b].x - g0.x) / gw, (g1.y - tok[b].y) / gh, 0.0}), dp.at.push_back(tok[b]);
    pui::devPointsSet("eq.graph", dp);
  }
  const bool showTokens = bval(st, EqTokens, true);
  const float tr = cv.d(7.5f);
  if (!gAct) {
    ui.hover = -1;
    float best = tr * 1.6f;
    for (int b = 0; b < kEqBands; ++b) {
      if (ival(st, eqParam(b, EqType)) == EqOff) continue;
      const float d = std::hypot(io.MousePos.x - tok[b].x, io.MousePos.y - tok[b].y);
      if (gHov && d < best) best = d, ui.hover = b;
    }
  }
  if (showTokens)
    for (int b = kEqBands - 1; b >= 0; --b) {
      const int type = ival(st, eqParam(b, EqType));
      if (type == EqOff) continue;
      const bool off = !bval(st, eqExt(b, EqEnabled), true);
      const bool hot = b == ui.hover || b == ui.drag || b == ui.selected;
      const ImU32 bc = bandCol(b);
      // K-539: drawn whole inside the graph (a band at the lowest or highest frequency, or at the ends of the gain, was cut in half by its edge)
      const ImVec2 tp(gl::clampSafe(tok[b].x, g0.x + tr, std::max(g0.x + tr, g1.x - tr)), gl::clampSafe(tok[b].y, g0.y + tr, std::max(g0.y + tr, g1.y - tr)));
      if (hot) dl->AddCircleFilled(tp, tr * 1.7f, theme::withAlpha(bc, 0.22f), 24);
      dl->AddCircleFilled(ImVec2(tp.x, tp.y + cv.d(1.0f)), tr + 1, cv.c.knobShadow, 24);
      dl->AddCircleFilled(tp, tr, off ? theme::withAlpha(bc, 0.25f) : bc, 24);
      dl->AddCircle(tp, tr, hot ? cv.c.textHi : skin::darken(bc, 0.4f), 24, hot ? cv.d(1.4f) : 1.0f);
      char num[4];
      std::snprintf(num, sizeof num, "%d", b + 1);
      ImGui::PushFont(app().fontMonoBold, cv.font(10.0f));
      theme::centreText(dl, ImGui::GetFont(), cv.font(10.0f), ImVec2(tp.x - tr, tp.y - tr), ImVec2(tp.x + tr, tp.y + tr),
                        off ? skin::darken(bc, 0.3f) : skin::darken(bc, 0.72f), num);
      ImGui::PopFont();
    }
  if (listen > 0) {
    const std::string s = lg::upper(i18n::tr("Listening to band")) + " " + std::to_string(listen);
    lg::text(cv, app().fontMonoBold, lg::kFCap, gx + 40, wy + 22, bandCol(listen - 1), s.c_str());
  }
  dl->PopClipRect();
  // Readout chip and hint.
  if (gHov || gAct) {
    const int b = ui.drag >= 0 ? ui.drag : ui.hover;
    std::string txt;
    if (b >= 0) {
      txt = bandChip(st, b);
    } else {
      const double hz = xf(io.MousePos.x);
      const int note = static_cast<int>(std::lround(69 + 12 * std::log2(hz / 440.0)));
      char buf[80];
      std::snprintf(buf, sizeof buf, "%s \xC2\xB7 %s \xC2\xB7 %+.1f dB", hzText(hz).c_str(), noteName(note).c_str(), (0.5 - (io.MousePos.y - g0.y) / gh) * 36.0);
      txt = buf;
    }
    dusk::graphReadout(txt, g0, g1);
    a.setHint(keycaps::fill(b >= 0 ? (ival(st, EqSoloShift, 1) > 0 ? i18n::N_("%s   (drag: frequency, gain \xC2\xB7 Shift: fine, band heard alone \xC2\xB7 middle drag: width, gain \xC2\xB7 wheel: width (Shift: gain) \xC2\xB7 double-click: reset \xC2\xB7 right-click: band menu)")
                                                                  : i18n::N_("%s   (drag: frequency, gain \xC2\xB7 Shift: fine \xC2\xB7 middle drag: width, gain \xC2\xB7 wheel: width (Shift: gain) \xC2\xB7 double-click: reset \xC2\xB7 right-click: band menu)"))
                                   : i18n::N_("%s   (drag: output level \xC2\xB7 wheel: output level \xC2\xB7 double-click: add a band here)"),
                            {txt}));
  }

  // ---- graph interaction
  const int soloMode = ival(st, EqSoloShift, 1);
  const bool dbl = gHov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
  if (ImGui::IsItemActivated() && ui.hover < 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !dbl) {
    ui.drag = -2;  // empty graph: the output level follows vertical drags
    ui.gesture = 0x4551F00000000000ull ^ (t.key() << 4) ^ static_cast<uint64_t>(ImGui::GetFrameCount());
  }
  if (gAct && ui.drag == -2 && io.MouseDelta.y != 0) {
    PluginState ns = *t.state(a.doc.song());
    const float dDb = -io.MouseDelta.y * (io.KeyCtrl || io.KeyShift ? 1.0f / 6.0f : 1.0f) * 36.0f / gh;
    if (classicMain) {
      float& g = ns.params[static_cast<size_t>(EqMainLin)];
      g = std::clamp(g * std::pow(10.0f, dDb / 20.0f), 0.0f, 12.0f);
    } else {
      float& g = ns.params[static_cast<size_t>(EqMain)];
      g = std::clamp(g + dDb, -18.0f, 18.0f);
    }
    setPluginState(a, t, ns, "EQ main level", ui.gesture);
  }
  if (ImGui::IsItemActivated()) ui.dragX.end(), ui.dragY.end();
  if (ImGui::IsItemActivated() && ui.hover >= 0 && !dbl) {
    const int b = ui.hover;
    ui.selected = b;
    ui.gesture = 0x4551E00000000000ull ^ (t.key() << 4) ^ static_cast<uint64_t>(ImGui::GetFrameCount());
    if (io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      PluginState ns = st;
      resetBandValues(ns, b);
      setPluginState(a, t, ns, "reset EQ band");
    } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      ImGui::OpenPopup("##eqbandmenu");
    } else {
      ui.drag = b;
      ui.dragMode = ImGui::IsMouseClicked(ImGuiMouseButton_Middle) ? 2 : 0;
      if (ui.dragMode == 0 && io.KeyShift && soloMode > 0) {  // Shift: heard alone while held (in the drag's undo step)
        ui.soloHeld = true;
        ui.listenBefore = listen;
        PluginState ns = st;
        ns.params[static_cast<size_t>(EqListen)] = static_cast<float>(b + 1);
        setPluginState(a, t, ns, "move EQ band", ui.gesture);
      }
    }
  }
  if (gAct && ui.drag >= 0 && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
    const int b = ui.drag;
    PluginState ns = *t.state(a.doc.song());
    const float fine = io.KeyCtrl || io.KeyShift ? 1.0f / 6.0f : 1.0f;
    auto& P = ns.params;
    // K-538: measured from the press (frame deltas added to the stored value left the token behind once it had
    // stopped at 20 Hz / 20 kHz / ±18 dB, and it no longer sat under the pointer on the way back).
    const ImVec2 press = io.MouseClickedPos[ui.dragMode == 2 ? ImGuiMouseButton_Middle : ImGuiMouseButton_Left];  // where the drag began
    auto freqMove = [&] {
      float& f = P[static_cast<size_t>(eqParam(b, EqFreq))];
      if (!ui.dragX.on) ui.dragX.begin(fx(f), press.x, fine);
      const double x = ui.dragX.at(io.MousePos.x, fine, fx(20.0f), fx(20000.0f));
      f = static_cast<float>(std::clamp(xf(static_cast<float>(x)), 20.0, 20000.0));
    };
    auto levelMove = [&] {
      if (!hasGain(ival(ns, eqParam(b, EqType)))) return;
      float& g = P[static_cast<size_t>(eqParam(b, EqGain))];
      const double per = -static_cast<double>(fine) * 36.0 / gh;
      if (!ui.dragY.on) ui.dragY.begin(g, press.y, per);
      g = static_cast<float>(ui.dragY.at(io.MousePos.y, per, -18.0, 18.0));
    };
    auto widthMove = [&](float d) {
      float& w = P[static_cast<size_t>(eqFl(b, EqWidth))];
      w = std::clamp(w + d * fine / std::max(80.0f, gh), 0.0f, 1.0f);
    };
    if (ui.dragMode == 0) freqMove(), levelMove();
    else widthMove(io.MouseDelta.x), levelMove();
    setPluginState(a, t, ns, "move EQ band", ui.gesture);
  }
  if (ImGui::IsItemDeactivated()) {
    if (ui.soloHeld) {
      PluginState ns = *t.state(a.doc.song());
      ns.params[static_cast<size_t>(EqListen)] = static_cast<float>(ui.listenBefore);
      setPluginState(a, t, ns, "move EQ band", ui.gesture);
    }
    a.doc.endGesture();
    ui.soloHeld = false;
    ui.drag = -1;
    ui.dragX.end(), ui.dragY.end();
  }
  // Wheel: over a token the width (Shift: gain), elsewhere the output level; Ctrl = 5x steps. A run is one step.
  if (gHov && io.MouseWheel != 0 && !gAct) {
    const float step = (io.KeyCtrl ? 5.0f : 1.0f) * io.MouseWheel;
    if (ui.hover >= 0) {
      const int b = ui.hover;
      if (io.KeyShift) {
        if (hasGain(ival(st, eqParam(b, EqType))))
          a.doc.setParam(t.pid(eqParam(b, EqGain)), std::clamp(val(st, eqParam(b, EqGain)) + step * 0.36, -18.0, 18.0), true);
      } else {
        a.doc.setParam(t.pid(eqFl(b, EqWidth)), std::clamp(val(st, eqFl(b, EqWidth)) + step / 54.6, 0.0, 1.0), true);
      }
    } else if (classicMain) {
      a.doc.setParam(t.pid(EqMainLin), std::clamp(val(st, EqMainLin, 1) * std::pow(10.0, step * 0.018), 0.0, 12.0), true);
    } else {
      a.doc.setParam(t.pid(EqMain), std::clamp(val(st, EqMain) + step * 0.36, -18.0, 18.0), true);
    }
  }
  if (dbl && !io.KeyAlt) {
    a.doc.endGesture();
    if (ui.hover >= 0) {  // the band's frequency, gain and width back to their defaults
      PluginState ns = st;
      resetBandValues(ns, ui.hover);
      setPluginState(a, t, ns, "reset EQ band");
      ui.selected = ui.hover;
    } else {
      for (int b = 0; b < kEqBands; ++b)
        if (ival(st, eqParam(b, EqType)) == EqOff || !bval(st, eqExt(b, EqEnabled), true)) {
          PluginState ns = st;
          if (ival(st, eqParam(b, EqType)) == EqOff) {
            ns.params[static_cast<size_t>(eqParam(b, EqType))] = EqPeak;
            ns.params[static_cast<size_t>(eqFl(b, EqWidth))] = defaultWidthFor(EqPeak);
          }
          ns.params[static_cast<size_t>(eqExt(b, EqEnabled))] = 1;
          ns.params[static_cast<size_t>(eqParam(b, EqFreq))] = static_cast<float>(xf(io.MousePos.x));
          ns.params[static_cast<size_t>(eqParam(b, EqGain))] = std::clamp(static_cast<float>((0.5 - (io.MousePos.y - g0.y) / gh) * 36.0), -18.f, 18.f);
          setPluginState(a, t, ns, "add EQ band");
          ui.selected = b;
          break;
        }
    }
    a.doc.endGesture();
  }
  if (a11ygraph::on()) {  // K-475: the bands from the keyboard
    std::vector<int> bandOf;
    a11ygraph::Graph g;
    g.name = i18n::tr("Equalizer curve");
    auto normHz = [&](double hz) { return (fx(static_cast<float>(hz)) - fx(20.0f)) / (fx(20000.0f) - fx(20.0f)); };
    for (int b = 0; b < kEqBands; ++b) {
      const int type = ival(st, eqParam(b, EqType));
      if (type == EqOff) continue;
      a11y::GraphPoint p;
      p.x = normHz(val(st, eqParam(b, EqFreq))), p.moveY = hasGain(type);
      p.y = p.moveY ? val(st, eqParam(b, EqGain)) / 36.0 + 0.5 : 0.5;
      g.pts.push_back(p), bandOf.push_back(b);
    }
    g.shape.ordered = false;
    g.shape.stepY = 0.5 / 36.0;  // half a decibel
    g.shape.minPoints = 0, g.shape.maxPoints = kEqBands;
    g.called = [&](int i) { return i18n::tr("Band") + (" " + std::to_string(bandOf[static_cast<size_t>(i)] + 1)); };
    g.words = [&](int i, const a11y::GraphPoint&) {
      const int b = bandOf[static_cast<size_t>(i)];
      std::string s;
      for (const int k : {eqParam(b, EqFreq), hasGain(ival(st, eqParam(b, EqType))) ? eqParam(b, EqGain) : -1})
        if (k >= 0)
          if (const auto d = describeParam(a.doc.song(), t.pid(k))) s += (s.empty() ? "" : ", ") + d->format(val(st, k));
      return s;
    };
    g.at = [&](int i, const a11y::GraphPoint&) { return tok[bandOf[static_cast<size_t>(i)]]; };
    a11ygraph::run(a, graphItem, g0, g1, g, [&](const a11ygraph::Edit& e) {
      PluginState ns = *t.state(a.doc.song());
      auto place = [&](int b, const a11y::GraphPoint& p) {
        ns.params[static_cast<size_t>(eqParam(b, EqFreq))] = static_cast<float>(std::clamp(xf(static_cast<float>(fx(20.0f) + p.x * (fx(20000.0f) - fx(20.0f)))), 20.0, 20000.0));
        if (p.moveY) ns.params[static_cast<size_t>(eqParam(b, EqGain))] = static_cast<float>((p.y - 0.5) * 36.0);
      };
      if (e.inserted >= 0) {  // the first band that is off
        int b = 0, at = 0;
        while (b < kEqBands && ival(st, eqParam(b, EqType)) != EqOff) ++b, ++at;
        if (b >= kEqBands) return;
        ns.params[static_cast<size_t>(eqParam(b, EqType))] = EqPeak;
        ns.params[static_cast<size_t>(eqFl(b, EqWidth))] = defaultWidthFor(EqPeak);
        ns.params[static_cast<size_t>(eqExt(b, EqEnabled))] = 1;
        place(b, e.pts[static_cast<size_t>(e.inserted)]);
        a11ygraph::choose(graphItem, at);
        ui.selected = b;
        setPluginState(a, t, ns, "add EQ band");
      } else if (e.removed >= 0) {
        ns.params[static_cast<size_t>(eqParam(bandOf[static_cast<size_t>(e.removed)], EqType))] = EqOff;
        setPluginState(a, t, ns, "remove EQ band");
      } else {
        const int b = bandOf[static_cast<size_t>(e.sel)];
        place(b, e.pts[static_cast<size_t>(e.sel)]);
        ui.selected = b;
        setPluginState(a, t, ns, "move EQ band", 0x4551D00000000000ull ^ (t.key() << 4));
      }
    });
  }
  if (ImGui::BeginPopup("##eqbandmenu")) {
    if (ui.selected >= 0) {
      bandMenu(a, t, st, ui.selected);
      ImGui::Separator();  // K-311: the node's values typed in
      const int b = ui.selected;
      typein::menuItems(a, {t.pid(eqParam(b, EqFreq)), t.pid(eqParam(b, EqGain)), t.pid(eqFl(b, EqWidth))});
    }
    ImGui::EndPopup();
  }

  // ================================================================ Bands card
  const float bx = M + cw + G, bw = kW - M - bx;
  {
    char note[32];
    std::snprintf(note, sizeof note, "7 + %s", i18n::tr("output"));
    lg::card(cv, "bands", bx, cy, bw, ch, "Bands", accent, note);
  }
  constexpr float capW = 46, colW = 29;
  const float c0 = bx + Pd + capW;  // first column's left edge
  auto colX = [&](int c) { return c0 + colW * static_cast<float>(c) + colW * 0.5f; };
  const float rType = cy + lg::kTitleH, rOrder = rType + 28, rGain = rOrder + 30, gainH = 168;
  const float rSolo = rGain + gainH + 8, rFreq = rSolo + 30, rWidth = rFreq + 34;
  auto caption = [&](float y, float h, const char* s) {
    const std::string u = lg::upper(i18n::tr(s));
    ImGui::PushFont(app().fontBold, cv.font(lg::kFCap));
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(lg::kFCap), cv.p(0, y).y, cv.d(h));
    dl->AddText(ImVec2(cv.p(bx + Pd, 0).x, ty), cv.c.textDim, u.c_str());
    ImGui::PopFont();
  };
  caption(rType, 22, "Type");
  caption(rOrder, 22, C_("filter order", "Order"));
  caption(rGain, 16, "Gain");
  caption(rSolo, 22, "Solo");
  caption(rFreq, 24, "Freq");
  caption(rWidth, 24, "Width");
  {  // the output column's caption and value
    const float ox = colX(kEqBands);
    ImGui::PushFont(app().fontBold, cv.font(lg::kFCap));
    theme::centreText(dl, ImGui::GetFont(), cv.font(lg::kFCap), cv.p(ox - colW * 0.5f, rType), cv.p(ox + colW * 0.5f, rType + 22), cv.c.textDim,
                      lg::upper(i18n::tr("Out")).c_str());
    ImGui::PopFont();
    char ov[16];
    if (classicMain) std::snprintf(ov, sizeof ov, "%.2fx", val(st, EqMainLin, 1));
    else std::snprintf(ov, sizeof ov, "%+.1f", val(st, EqMain));
    ImGui::PushFont(app().fontMono, cv.font(lg::kFCap));
    theme::centreText(dl, ImGui::GetFont(), cv.font(lg::kFCap), cv.p(ox - colW * 0.5f - 4, rSolo), cv.p(ox + colW * 0.5f + 4, rSolo + 22), cv.c.text, ov);
    if (!classicMain)
      theme::centreText(dl, ImGui::GetFont(), cv.font(lg::kFCap), cv.p(ox - colW * 0.5f, rFreq), cv.p(ox + colW * 0.5f, rFreq + 24), cv.c.textDim, "dB");
    ImGui::PopFont();
    vfader(a, t, cv, mainParam, ox, rGain, gainH, cv.c.textHi, false, "output");
    // A rule between the bands and the output column.
    const float rx = c0 + colW * kEqBands;
    dl->AddLine(cv.p(rx, rType), cv.p(rx, rWidth + 24), cv.c.gridSub, 1.0f);
  }
  for (int b = 0; b < kEqBands; ++b) {
    const ImU32 bc = bandCol(b);
    const int type = std::clamp(ival(st, eqParam(b, EqType)), 0, 7);
    const bool en = bval(st, eqExt(b, EqEnabled), true);
    const float x = colX(b), cx0 = x - 12.5f;
    ImGui::PushID(b);
    // Type: the shape glyph; click: list, wheel: step.
    listCell(a, t, cv, "##type", eqParam(b, EqType), cx0, rType, 25, 22, type, 8,
             (std::string("Band ") + std::to_string(b + 1) + " type: " + kTypeNames[type] + "   (click: list \xC2\xB7 wheel: step)").c_str(),
             [&](ImVec2 p0, ImVec2 p1, bool) {
               typeGlyph(dl, type, ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f), (p1.x - p0.x) * 0.62f, (p1.y - p0.y) * 0.5f,
                         type == EqOff ? cv.c.textFaint : en ? bc : theme::withAlpha(bc, 0.45f), cv.d(1.4f));
             },
             [&](int i, bool on) {
               static const int order[8] = {EqOff, EqHighCut, EqBandPass, EqLowCut, EqNotch, EqLowShelf, EqPeak, EqHighShelf};
               const int ty = order[i];
               const ImVec2 ip = ImGui::GetCursorScreenPos();
               if (ImGui::Selectable((std::string("      ") + kTypeNames[ty]).c_str(), ty == type) && ty != type) setBandType(a, t, st, b, ty);
               typeGlyph(ImGui::GetWindowDrawList(), ty, ImVec2(ip.x + 12, ip.y + 8), 18, 9, pal().text);
               (void)on;
             },
             [&](int next) { setBandType(a, t, st, b, next); });
    // Order: the digit (steep marked with a dot).
    {
      const int o = std::clamp(ival(st, eqFl(b, EqFlOrder), EqOrd2), 0, 6);
      listCell(a, t, cv, "##order", eqFl(b, EqFlOrder), cx0, rOrder, 25, 22, o, 7,
               (std::string("Band ") + std::to_string(b + 1) + " order: " + kOrderNames[o] + "   (click: list \xC2\xB7 wheel: step)").c_str(),
               [&](ImVec2 p0, ImVec2 p1, bool) {
                 ImGui::PushFont(app().fontMonoBold, cv.font(lg::kFValue));
                 theme::centreText(dl, ImGui::GetFont(), cv.font(lg::kFValue), p0, p1, isCut(type) ? cv.c.text : cv.c.textFaint, kOrderShort[o]);
                 ImGui::PopFont();
               },
               [&](int i, bool on) {
                 if (ImGui::Selectable(i18n::tr(kOrderNames[i]), on)) a.doc.setParam(t.pid(eqFl(b, EqFlOrder)), i, false);
               },
               [&](int next) { a.doc.setParam(t.pid(eqFl(b, EqFlOrder)), next, false); });
    }
    // Gain fader (dim for types without gain).
    vfader(a, t, cv, eqParam(b, EqGain), x, rGain, gainH, bc, !hasGain(type) || !en, "gain");
    if (ImGui::IsItemActivated()) ui.selected = b;
    // Solo: click hears this band only (again: all on); Ctrl+click mutes or unmutes it.
    {
      bool solo = en;
      for (int o = 0; o < kEqBands; ++o)
        if (o != b && bval(st, eqExt(o, EqEnabled), true)) solo = false;
      const ImVec2 p0 = cv.p(cx0, rSolo), p1 = cv.p(cx0 + 25, rSolo + 22);
      ImGui::SetCursorScreenPos(p0);
      const bool clicked = ImGui::InvisibleButton("##solo", ImVec2(p1.x - p0.x, p1.y - p0.y));
      const bool hov = ImGui::IsItemHovered();
      pui::devItemHere(t.pid(eqExt(b, EqEnabled)));
      pui::paramMenuItem(a, t.pid(eqExt(b, EqEnabled)));
      if (clicked) {
        PluginState ns = st;
        const bool mute = io.KeyCtrl;
        for (int o = 0; o < kEqBands; ++o) {
          float& e = ns.params[static_cast<size_t>(eqExt(o, EqEnabled))];
          if (mute) {
            if (o == b) e = en ? 0.f : 1.f;
          } else {
            e = solo ? 1.f : (o == b ? 1.f : 0.f);
          }
        }
        setPluginState(a, t, ns, mute ? "mute EQ band" : "solo EQ band");
      }
      lg::face(cv, p0, p1, solo, hov, bc);
      lg::faceLabel(cv, p0, p1, solo, hov, bc, en ? "S" : "M", lg::kFValue);
      if (!en) dl->AddLine(ImVec2(p0.x + cv.d(5.0f), p1.y - cv.d(5.0f)), ImVec2(p1.x - cv.d(5.0f), p0.y + cv.d(5.0f)), theme::withAlpha(cv.c.danger, 0.8f), 1.0f);
      if (hov)
        a.setHint(keycaps::fill(en ? i18n::N_("Band %s: click: hear this band only (again: all bands) \xC2\xB7 Ctrl+click: mute or unmute \xC2\xB7 right-click: parameter menu")
                     : i18n::N_("Band %s (muted): click: hear this band only (again: all bands) \xC2\xB7 Ctrl+click: mute or unmute \xC2\xB7 right-click: parameter menu"),
                  {std::to_string(b + 1)}));
      lg::geo("btn", "solo", cx0, rSolo, 25, 22);
    }
    // Frequency and width knobs.
    const ImU32 kc = en ? bc : theme::withAlpha(bc, 0.45f);
    auto none = [](double) { return std::string(); };
    lg::knob(a, t, cv, eqParam(b, EqFreq), x, rFreq, 24, "", colW, kc, none, false, "freq");
    if (ImGui::IsItemActivated()) ui.selected = b;
    lg::knob(a, t, cv, eqFl(b, EqWidth), x, rWidth, 24, "", colW, kc, none, false, "width");
    if (ImGui::IsItemActivated()) ui.selected = b;
    ImGui::PopID();
  }

  // ================================================================ bottom strip
  {
    const float sy = cy + ch + G, sh = kH - M - sy, ry = sy + (sh - C) * 0.5f;
    lg::card(cv, "strip", M, sy, kW - 2 * M, sh);
    float x = M + Pd;
    const bool optHit = lg::button(cv, "##eqopt", x, ry, 84, C, "Settings", false, "Settings: band solo on Shift, tokens, phase rotation, histogram, heat map");
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Settings"));  // K-475 A8c: opens the settings menu
    if (optHit) ImGui::OpenPopup("##eqoptions");
    if (ImGui::BeginPopup("##eqoptions")) {
      optionsMenu(a, t, st);
      ImGui::EndPopup();
    }
    x += 84 + 8;
    lg::combo(a, t, cv, EqLinear, x, ry, 168, C, "Linear phase");
    if (ImGui::IsItemHovered()) {
      const int lin = ival(st, EqLinear), taps = eqLinearTaps(lin > 0 ? lin : 3);
      char buf[160];
      std::snprintf(buf, sizeof buf, "Linear phase: %s (%d taps, latency %.0f ms)   (click or scroll to change)", lin > 0 ? "on" : "off", taps,
                    1.5 * taps / std::max(1.0, sr) * 1000.0);
      a.setHint(buf);
    }
    x += 168 + 8;
    lg::toggle(a, t, cv, EqHQ, x, ry, 118, C, "High quality", accent);
    x += 118 + 8;
    lg::combo(a, t, cv, EqListen, x, ry, 128, C, "Listen");
    x += 128 + 16;
    lg::text(cv, app().fontBold, lg::kFCap, x, ry + 7, cv.c.textDim, lg::upper(i18n::tr("Monitor")).c_str());
    x += lg::textW(cv, app().fontBold, lg::kFCap, lg::upper(i18n::tr("Monitor")).c_str()) + 8;
    static const char* const mon[3] = {"Off", "In", "Out"};
    lg::seg(a, t, cv, EqMonitor, x, ry, 126, C, mon, 3, false, accent, false, "monitor");
    const float rw = 64, rx = kW - M - Pd - rw, sx = rx - 8 - rw;
    const bool storeHit = lg::button(cv, "##cstore", sx, ry, rw, C, "Store", false, "Store this state as the spare (A/B compare)");
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Store this state as the spare (A/B compare)"));  // K-475 A8c
    if (storeHit) {
      pui::compareStore(a, t);
      a.notify("Stored in the spare state");
    }
    const bool onB = pui::compareOnB(t);
    const bool flipHit = lg::button(cv, "##cflip", rx, ry, rw, C, "Recall", onB, "Flip with the spare state (A/B compare)", accent);
    if (a11ytree::collecting()) {  // K-475 A8c: pressed while the spare state plays
      a11ytree::node(a11y::Role::Toggle, i18n::tr("Flip with the spare state (A/B compare)"));
      if (onB) a11ytree::states(a11y::state::Pressed);
    }
    if (flipHit) pui::compareFlip(a, t);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl
