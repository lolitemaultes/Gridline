// Gridline — "terrace" pack: the Terrace editor. Four (or three) band rows stacked under the
// crossover, each a full step lane with its Steps, Size, Swing, Depth and Curve and the lane tabs
// (Vol, Cut, Pan); the modulation, the route list and the sidechain in a column on the right; the
// patterns, the chain and the global settings along the bottom. Drawn at 1240 x 780 form units,
// scaled to the window.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "../../app/GsfLive.h"
#include "../../app/App.h"
#include "../../app/DrawSmoothUi.h"
#include "../../app/DuskGridUi.h"
#include "../../app/LayoutAudit.h"
#include "../../app/PluginSkin.h"
#include "../../app/PluginUI.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../core/KeyCaps.h"
#include "../../core/MenuOps.h"
#include "../../core/Params.h"
#include "../../core/Presets.h"
#include "../../engine/Program.h"
#include "../PacksUi.h"
#include "../samplers/sampler_dusk_ui.h"
#include "../tideline/tideline_source.h"
#include "terrace.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::terrace {

namespace {

using i18n::tr;
constexpr float kW = 1240;  // the design width (form units); the height is cols::kH
constexpr float kTextScale = 1.06f;  // the design's type sizes, as Gridline's fonts draw them
constexpr float kPi = 3.14159265f;

// ------------------------------------------------------------------ look

struct Look {
  bool dark = true;
  ImU32 top, win, panel, well, field, line, line2, btn, seg;
  ImU32 text, dim, faint, acc, accInk, led, knob, knobTrack, pointer;
  ImU32 band[kBands], lfo[kLfos], fol, sc;
};

ImU32 sourceColour(const Look& L, int src) {
  switch (src) {
    case SrcLfo1: return L.lfo[0];
    case SrcLfo2: return L.lfo[1];
    case SrcFollower: return L.fol;
    case SrcSidechain: return L.sc;
    default: return L.faint;
  }
}
const char* sourceName(int src) {
  static const char* const n[SrcCount] = {i18n::N_("Off"), i18n::N_("LFO 1"), i18n::N_("LFO 2"), i18n::N_("Follower"), i18n::N_("Sidechain")};
  return src >= 0 && src < SrcCount ? n[src] : "";
}

// ------------------------------------------------------------------ editor state

struct Ui {
  int lane[kBands] = {0, 0, 0, 0};  // the lane each band row shows
  int sel = 1;                      // the selected band
  int mode = 0;                     // what drawing edits: 0 level, 1 chance, 2 repeats
  int routeTop = 0;                 // the route list's scroll
  bool haveClip = false;
  float clipVal[kBands][kLanes][kSteps] = {};
  uint8_t clipChance[kBands][kLanes][kSteps] = {}, clipHits[kBands][kLanes][kSteps] = {};
  int lastPreset = -1;
  std::string presetName;
  // the step menu (right-click or right-drag over a lane): the steps it acts on
  bool rDrag = false;
  int mBand = -1, mLane = 0, mPat = 0, mK0 = 0, mK1 = 0;
  char saveName[64] = {};
};
std::map<uint64_t, Ui>& uis() {
  static std::map<uint64_t, Ui> m;
  return m;
}

struct BankCache {
  std::string data;
  std::unique_ptr<Bank> bank;
};
const Bank& bankOf(uint64_t key, const std::string& data) {
  static std::map<uint64_t, BankCache> m;
  BankCache& c = m[key];
  if (!c.bank || c.data != data) {
    if (!c.bank) c.bank = std::make_unique<Bank>();
    parse(data.c_str(), *c.bank);
    c.data = data;
  }
  return *c.bank;
}

struct Ctx {
  App& a;
  const PluginTarget& t;
  skin::Form F;
  ImDrawList* dl;
  const PluginState& st;
  Ui& u;
  const Look& L;
  const Bank& bank;
  Live live;
  bool hasLive = false;
  int bands = 4;
  int readouts = 0;  // lanes drawn with their ruler readout this frame (the dev report)
  ImVec2 p(float x, float y) const { return F.p(x, y); }
  float s(float v) const { return F.u(v); }
};

struct Dev {
  bool report = false;
  int preset = -1;  // "terrace preset <n>": load factory preset n on the next frame
  bool presetList = false;  // "terrace presets": open the preset list
} gDev;

const PluginInfo* info() { return findPlugin(kType); }

double val(const Ctx& c, int k) {
  const PluginInfo* in = info();
  if (!in || k < 0 || k >= TrCount) return 0;
  const double raw = static_cast<size_t>(k) < c.st.params.size() ? c.st.params[static_cast<size_t>(k)] : in->params[static_cast<size_t>(k)].def;
  return in->params[static_cast<size_t>(k)].clamp(raw);
}
int ival(const Ctx& c, int k) { return static_cast<int>(std::lround(val(c, k))); }
void setParam(Ctx& c, int k, double v, bool merge = false) { pui::setParamValue(c.a, c.t, k, v, merge); }

// One undo step with these parameters changed (route edits set several at once).
void setParams(Ctx& c, std::initializer_list<std::pair<int, double>> kv, const char* what) {
  PluginState ns = c.st;
  normalizePluginState(ns);
  for (auto [k, v] : kv)
    if (k >= 0 && static_cast<size_t>(k) < ns.params.size()) ns.params[static_cast<size_t>(k)] = static_cast<float>(v);
  if (ns.params != c.st.params) setPluginState(c.a, c.t, ns, what);
}

void commitBank(Ctx& c, const Bank& b, const char* what, uint64_t mergeKey = 0) {
  PluginState ns = c.st;
  ns.data = withBank(c.st.data, b);
  if (ns.data != c.st.data) setPluginState(c.a, c.t, ns, what, mergeKey);
}

// ------------------------------------------------------------------ text and shapes

ImFont* fReg() { return app().fontRegular ? app().fontRegular : ImGui::GetFont(); }
ImFont* fBold() { return app().fontBold ? app().fontBold : fReg(); }
ImFont* fMono() { return app().fontMono ? app().fontMono : fReg(); }
ImFont* fMonoBold() { return app().fontMonoBold ? app().fontMonoBold : fMono(); }

ImVec2 textSize(const Ctx& c, ImFont* f, float size, const char* s, float spacing = 0) {
  const ImVec2 t = f->CalcTextSizeA(c.s(size * kTextScale), 1e9f, 0, s);
  return ImVec2(t.x / c.F.s + spacing * static_cast<float>(std::max<size_t>(1, std::strlen(s)) - 1), t.y / c.F.s);
}
// Text with its top-left at (x, y) in form units; `spacing` adds letter spacing (caps captions).
void text(Ctx& c, ImFont* f, float size, float x, float y, ImU32 col, const char* s, float spacing = 0) {
  const float px = c.s(size * kTextScale);
  if (spacing <= 0) {
    const ImVec2 p = c.p(x, y);
    c.dl->AddText(f, px, ImVec2(std::round(p.x), std::round(p.y)), col, s);
    return;
  }
  float cx = x;
  for (const char* q = s; *q;) {
    const char* e = q + 1;
    while (*e && (static_cast<unsigned char>(*e) & 0xC0) == 0x80) ++e;  // one UTF-8 character
    const ImVec2 p = c.p(cx, y);
    c.dl->AddText(f, px, ImVec2(std::round(p.x), std::round(p.y)), col, q, e);
    cx += f->CalcTextSizeA(px, 1e9f, 0, q, e).x / c.F.s + spacing;
    q = e;
  }
}
void textC(Ctx& c, ImFont* f, float size, float cx, float y, ImU32 col, const char* s, float spacing = 0) {
  text(c, f, size, cx - textSize(c, f, size, s, spacing).x * 0.5f, y, col, s, spacing);
}
// The font's ascent at `size` in form units (whole pixels at the drawn size).
float ascent(const Ctx& c, ImFont* f, float size) { return f->GetFontBaked(c.s(size * kTextScale))->Ascent / c.F.s; }
// Text whose baseline sits at `base` (form units): texts of any font and size on one baseline line
// up to the pixel (the baseline is snapped, the top is the baseline less the font's own ascent).
void textB(Ctx& c, ImFont* f, float size, float x, float base, ImU32 col, const char* s, float spacing = 0) {
  const float bp = std::floor(c.p(0, base).y + 0.502f);  // ties (half pixels at x1.5) always round down the page
  text(c, f, size, x, (bp - c.F.o.y) / c.F.s - ascent(c, f, size), col, s, spacing);
}
// The baseline of a row of text centred in a box of height h at y: the one Inter Regular at
// `ref` would have, so every label, button, field and switch of a row shares it.
float rowBase(const Ctx& c, float y, float h, float ref = 11) { return y + (h - ref * kTextScale) * 0.5f + ascent(c, fReg(), ref); }
// Vertically centred in a box of height h at y, on the row's baseline.
void textV(Ctx& c, ImFont* f, float size, float x, float y, float h, ImU32 col, const char* s, float spacing = 0, float ref = 11) {
  textB(c, f, size, x, rowBase(c, y, h, ref), col, s, spacing);
}
// textV's rule in screen pixels, for a shared control's words (an On/Off pair's name, "Off", "On"): the line top of
// `font` at `px` in a box [top, top + h] so its baseline is the row's (Inter Regular at the same size centred in the
// box, snapped as textB snaps it).
float rowTopPx(ImFont* font, float px, float top, float h) {
  ImFontBaked* rb = fReg()->GetFontBaked(px);
  ImFontBaked* fb = (font ? font : fReg())->GetFontBaked(px);
  if (!rb || !fb) return theme::textTop(font, px, top, h);
  const float base = std::floor(top + (h - px) * 0.5f + rb->Ascent + 0.502f);
  return std::round(base - fb->Ascent);
}
void rect(Ctx& c, float x, float y, float w, float h, ImU32 col, float r = 0, ImDrawFlags fl = 0) {
  c.dl->AddRectFilled(c.p(x, y), c.p(x + w, y + h), col, c.s(r), fl);
}
void rectLine(Ctx& c, float x, float y, float w, float h, ImU32 col, float r = 0, float th = 1) {
  c.dl->AddRect(c.p(x, y), c.p(x + w, y + h), col, c.s(r), 0, std::max(1.0f, c.s(th)));
}

// ------------------------------------------------------------------ controls (form units)

bool hit(Ctx& c, const char* id, float x, float y, float w, float h, bool* hov = nullptr) {
  ImGui::SetCursorScreenPos(c.p(x, y));
  ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, c.s(w)), std::max(1.0f, c.s(h))));
  if (hov) *hov = ImGui::IsItemHovered();
  return ImGui::IsItemClicked(ImGuiMouseButton_Left);
}

// K-475 A8f: describes the item just drawn for screen readers (shown text, already translated), with state bits.
void a11yName(a11y::Role role, const std::string& name, const std::string& value = {}, uint16_t states = 0) {
  if (!a11ytree::collecting()) return;
  a11ytree::node(role, name, value);
  if (states) a11ytree::states(states);
}

// ---- values as the editor writes them

std::string fmtHz(double f, int digits = 3) {
  char b[24];
  if (f >= 1000) std::snprintf(b, sizeof b, "%.*g k", f >= 9950 ? 2 : digits, f / 1000.0);
  else std::snprintf(b, sizeof b, "%.0f", f);
  return b;
}

std::string display(const Ctx& c, int k, double v) {
  char b[48];
  const PluginInfo* in = info();
  if (k >= TrBand0 && k < TrLfo0) {
    const int bk = (k - TrBand0) % BpCount;
    if (bk == BpGain) return std::snprintf(b, sizeof b, "%+.1f dB", v), b;
    if (bk < kLanes * LpCount) {
      const int lp = bk % LpCount;
      if (lp == LpSwing || lp == LpDepth) return std::snprintf(b, sizeof b, "%.0f%%", v * 100), b;
      if (lp == LpCurve) return std::snprintf(b, sizeof b, "%.0f", v * 100), b;
    }
  }
  if (k >= TrLfo0 && k < TrLfo0 + kLfos * LfCount) {
    const int i = (k - TrLfo0) / LfCount, lk = (k - TrLfo0) % LfCount;
    if (lk == LfRate || lk == LfHz) {
      if (ival(c, lfoParam(i, LfSync)) != 0) {
        // (from half a bar on: words, the short ones, as the value stands under a knob)
        static const char* const bars[6] = {C_("short length", "1/2 bar"), C_("short length", "3/4 bar"), C_("short length", "1 bar"),
                                            C_("short length", "2 bars"),  C_("short length", "4 bars"),  C_("short length", "8 bars")};
        const int r = std::clamp(ival(c, lfoParam(i, LfRate)), 0, kLfoRates - 1);
        return r < kLfoRates - 6 ? kLfoRateNames[r] : tr(bars[r - (kLfoRates - 6)]);
      }
      return std::snprintf(b, sizeof b, val(c, lfoParam(i, LfHz)) < 10 ? "%.2f Hz" : "%.1f Hz", val(c, lfoParam(i, LfHz))), b;
    }
    if (lk == LfShape) {
      static const char* const sh[ShCount] = {i18n::N_("Sine"), C_("wave shape", "Tri"), i18n::N_("Saw"), i18n::N_("Ramp"), i18n::N_("Square"), i18n::N_("Steps"), i18n::N_("Drift")};
      return tr(sh[std::clamp(static_cast<int>(std::lround(v)), 0, ShCount - 1)]);
    }
    if (lk == LfPhase) return std::snprintf(b, sizeof b, "%.0f\xC2\xB0", v), b;
    if (lk == LfAmount) return std::snprintf(b, sizeof b, "%.0f%%", v * 100), b;
  }
  switch (k) {
    case TrFolAttack:
    case TrFolRelease:
    case TrScRelease: return std::snprintf(b, sizeof b, v < 10 ? "%.1f ms" : "%.0f ms", v), b;
    case TrFolGain: return std::snprintf(b, sizeof b, "%+.0f dB", v), b;
    case TrScThreshold: return std::snprintf(b, sizeof b, "%.0f dB", v), b;
    case TrFolAmount:
    case TrScAmount:
    case TrMix: return std::snprintf(b, sizeof b, "%.0f%%", v * 100), b;
    case TrSmooth: return std::snprintf(b, sizeof b, v < 10 ? "%.1f ms" : "%.0f ms", v), b;
    case TrOutput: return std::snprintf(b, sizeof b, "%.1f dB", v), b;
    default: break;
  }
  return in ? in->params[static_cast<size_t>(k)].format(v) : std::string();
}

// The route target of a parameter control (TgNone when it has none).
int targetOf(int k, int laneShown) {
  if (k >= TrBand0 && k < TrLfo0) {
    const int b = (k - TrBand0) / BpCount, bk = (k - TrBand0) % BpCount;
    if (bk == BpGain) return bandTarget(b, TbGain);
    if (bk < kLanes * LpCount) {
      const int lp = bk % LpCount;
      if (lp == LpSwing) return bandTarget(b, TbSwing);
      if (lp == LpDepth) return bandTarget(b, TbVolDepth + laneShown);
      if (lp == LpSize) return bandTarget(b, TbSize);
    }
  }
  if (k == TrSplit1) return TgSplit1;
  if (k == TrSplit2) return TgSplit2;
  if (k == TrSplit3) return TgSplit3;
  if (k == TrMix) return TgMix;
  if (k == TrOutput) return TgOutput;
  return TgNone;
}

// The first route onto `target` (-1: none).
int routeOnto(const Ctx& c, int target) {
  if (target == TgNone) return -1;
  for (int r = 0; r < kRoutes; ++r)
    if (ival(c, routeParam(r, RtSource)) != SrcOff && ival(c, routeParam(r, RtTarget)) == target) return r;
  return -1;
}
int freeRoute(const Ctx& c) {
  for (int r = 0; r < kRoutes; ++r)
    if (ival(c, routeParam(r, RtSource)) == SrcOff) return r;
  return -1;
}
void addRoute(Ctx& c, int src, int target, double amount) {
  const int r = freeRoute(c);
  if (r < 0 || target == TgNone) return;
  setParams(c, {{routeParam(r, RtSource), src}, {routeParam(r, RtTarget), target}, {routeParam(r, RtAmount), amount}}, tr("Add route"));
}

// A modulation source dropped on a control: a route from it onto the control's target.
void dropTarget(Ctx& c, int target) {
  if (target == TgNone || !ImGui::BeginDragDropTarget()) return;
  if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_TERRACE_SRC")) {
    const int src = *static_cast<const int*>(pl->Data);
    if (src > SrcOff && src < SrcCount) addRoute(c, src, target, 0.5);
  }
  ImGui::EndDragDropTarget();
}
void dragSource(Ctx& c, int src, const char* label) {
  if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
    ImGui::SetDragDropPayload("GL_TERRACE_SRC", &src, sizeof src);
    ImGui::TextUnformatted(label);
    ImGui::EndDragDropSource();
  }
  (void)c;
}

// ------------------------------------------------------------------ the top bar

void loadFactory(Ctx& c, int index) {
  const PluginInfo* in = info();
  if (!in || index < 0 || static_cast<size_t>(index) >= in->presets.size()) return;
  PluginState s = presetStateKeepingData(*in, static_cast<size_t>(index), c.st.data);
  s.data = withNoteChannel(s.data, noteChannel(c.st.data));  // the note source channel belongs to the project
  s.original = c.st.original;
  setPluginState(c.a, c.t, s, std::string(tr("Load preset")) + " " + in->presets[static_cast<size_t>(index)].name);
  c.u.lastPreset = index;
  c.u.presetName = in->presets[static_cast<size_t>(index)].name;
  pui::presetLoaded(c.t, kType, c.u.presetName, index);
}

// ------------------------------------------------------------------ the crossover

float freqX(double f, float x0, float w) { return x0 + w * static_cast<float>((std::log10(std::clamp(f, 20.0, 20000.0)) - std::log10(20.0)) / 3.0); }
double xFreq(float x, float x0, float w) { return 20.0 * std::pow(10.0, 3.0 * std::clamp((x - x0) / w, 0.0f, 1.0f)); }

// ------------------------------------------------------------------ the band rows

int viewCols(int steps) { return std::clamp((steps + 15) / 16 * 16, 16, kSteps); }

// Beats in one step of band b's lane li (Auto: 16 steps to the pattern Length).
double laneStepBeats(const Ctx& c, int b, int li) {
  const int size = std::clamp(ival(c, laneParam(b, li, LpSize)), 0, pp::kShaperRates - 1);
  const double len = kLengthBeats[std::clamp(ival(c, TrLength), 0, 3)];
  return size == 0 ? len / pp::kShaperPoints : pp::kShaperRateBeats[size];
}

// The columns a lane shows: rows of 16 for 16 steps or more; a shorter lane shows one bar of its
// step size, so 3 steps of 1/2T fill the lane and 4 steps of 1/16 take a quarter of it.
int laneCols(const Ctx& c, int b, int li, int steps) {
  if (steps >= 16) return viewCols(steps);
  const int perBar = static_cast<int>(std::lround(4.0 / laneStepBeats(c, b, li)));
  return gl::clampSafe(perBar, steps, 16);
}

// How long a lane of `steps` steps of `stepBeats` beats lasts before it loops: "1 bar", "3 beats", "5/16".
std::string loopLength(int steps, double stepBeats) {
  const double beats = steps * stepBeats;
  char t[48];
  auto whole = [](double v) { return std::fabs(v - std::round(v)) < 1e-6; };
  if (whole(beats / 4)) {
    const int n = static_cast<int>(std::lround(beats / 4));
    return i18n::plural(n, i18n::N_("%d bar"), i18n::N_("%d bars"));
  }
  if (whole(beats)) return i18n::plural(static_cast<long>(std::lround(beats)), i18n::N_("%d beat"), i18n::N_("%d beats"));
  if (whole(beats * 4)) std::snprintf(t, sizeof t, "%ld/16", std::lround(beats * 4));
  else if (whole(beats * 8)) std::snprintf(t, sizeof t, "%ld/32", std::lround(beats * 8));
  else if (whole(beats * 3)) std::snprintf(t, sizeof t, "%s", i18n::plural(std::lround(beats * 3), "%d triplet eighth", "%d triplet eighths").c_str());
  else if (whole(beats * 6)) std::snprintf(t, sizeof t, "%s", i18n::plural(std::lround(beats * 6), "%d triplet sixteenth", "%d triplet sixteenths").c_str());
  else std::snprintf(t, sizeof t, tr("%.2f beats"), beats);
  return t;
}

// "3 steps = 1 bar": the lane's length in time.
std::string laneReadout(const Ctx& c, int b, int li) {
  const int steps = std::clamp(ival(c, laneParam(b, li, LpSteps)) + 1, 1, kSteps);
  char t[96];
  std::snprintf(t, sizeof t, "%s", i18n::plural(steps, "%d step = %s", "%d steps = %s", loopLength(steps, laneStepBeats(c, b, li))).c_str());
  return t;
}

// Steps per bar of a step size ("3 per bar" for 1/2T), "" for Auto.
std::string perBarText(int size) {
  if (size <= 0 || size >= pp::kShaperRates) return {};
  char t[48];
  std::snprintf(t, sizeof t, tr("%ld per bar"), std::lround(4.0 / pp::kShaperRateBeats[size]));
  return t;
}

// The quick lane grids of the step menu (each fills one bar).
struct QuickGrid {
  const char* name;
  int steps, size;
};
const QuickGrid kQuickGrids[] = {
    {i18n::N_("Straight sixteenths"), 16, 3}, {i18n::N_("Straight eighths"), 8, 5},   {i18n::N_("Quarter notes"), 4, 7},
    {i18n::N_("Triplet sixteenths"), 24, 4},  {i18n::N_("Triplet eighths"), 12, 6},   {i18n::N_("Triplet quarters"), 6, 8},
    {i18n::N_("Three across the bar"), 3, 10},
};

std::string rangeText(double lo, double hi) {
  if (hi < 1000) return fmtHz(lo) + " - " + fmtHz(hi) + " Hz";
  if (lo < 1000) return fmtHz(lo) + " Hz - " + fmtHz(hi);
  return fmtHz(lo) + " - " + fmtHz(hi);
}
// The same in little room: "900-5k"; with two digits "6.3k-8k" for "6.32k-7.97k".
std::string rangeShort(double lo, double hi, int digits) {
  std::string t = fmtHz(lo, digits) + "-" + fmtHz(hi, digits);
  for (size_t at; (at = t.find(' ')) != std::string::npos;) t.erase(at, 1);
  return t;
}

// The step menu: split the steps into repeats, their chance and level, reset them, the lane's grid.
// Each choice is one undo step.
void stepMenu(Ctx& c, int b, int li, int pat, int lo, int hi) {
  const Bank& bank = c.bank;
  char head[64];
  if (lo == hi) std::snprintf(head, sizeof head, tr("Step %d"), lo + 1);
  else std::snprintf(head, sizeof head, tr("Steps %d to %d"), lo + 1, hi + 1);
  ImGui::TextDisabled("%s", head);
  const char* const rowNames[3] = {tr("Split into"), tr("Chance"), tr("Level")};
  float labelW = 0;
  for (const char* r : rowNames) labelW = std::max(labelW, ImGui::CalcTextSize(r).x);
  labelW += ImGui::GetStyle().ItemSpacing.x * 2;
  const float bw = ImGui::GetFrameHeight() * 1.7f;
  auto edit = [&](const char* what, const std::function<void(Bank&, int)>& f) {
    auto e = std::make_unique<Bank>(bank);
    for (int k = lo; k <= hi; ++k) f(*e, k);
    finish(*e);
    commitBank(c, *e, what);
    ImGui::CloseCurrentPopup();
  };
  auto rowLabel = [&](const char* label) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(labelW);
  };
  auto allAre = [&](const std::function<bool(int)>& f) {
    for (int k = lo; k <= hi; ++k)
      if (!f(k)) return false;
    return true;
  };
  // repeats
  rowLabel(rowNames[0]);
  for (int n = 1; n <= 4; ++n) {
    char t[16];
    std::snprintf(t, sizeof t, "%d", n);
    ImGui::PushID(n);
    if (n > 1) ImGui::SameLine(0, 3);
    const bool on = allAre([&](int k) { return bank.hits[pat][b][li][k] == n; });
    if (ui::TextButton(t, on, bw, n == 1 ? i18n::N_("Play the step once") : i18n::N_("Play the step as quick repeated hits")))
      edit(tr("Split steps"), [&](Bank& e, int k) { e.hits[pat][b][li][k] = static_cast<uint8_t>(n); });
    {
      pui::DevPoints d;
      const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
      d.x0 = r0.x, d.y0 = r0.y, d.x1 = r1.x, d.y1 = r1.y;
      char nm[32];
      std::snprintf(nm, sizeof nm, "terrace.split.%d", n);
      pui::devPointsSet(nm, d);
    }
    ImGui::PopID();
  }
  ImGui::SameLine();
  ImGui::TextDisabled("%s", tr("hits"));
  // chance
  rowLabel(rowNames[1]);
  static const int kChances[4] = {100, 75, 50, 25};
  for (int i = 0; i < 4; ++i) {
    char t[8];
    std::snprintf(t, sizeof t, "%d%%", kChances[i]);
    ImGui::PushID(10 + i);
    if (i) ImGui::SameLine(0, 3);
    const bool on = allAre([&](int k) { return bank.chance[pat][b][li][k] == kChances[i]; });
    if (ui::TextButton(t, on, bw)) edit(tr("Step chance"), [&](Bank& e, int k) { e.chance[pat][b][li][k] = static_cast<uint8_t>(kChances[i]); });
    ImGui::PopID();
  }
  // level
  rowLabel(rowNames[2]);
  static const char* const kLevelNames[kLanes][3] = {{i18n::N_("Full"), i18n::N_("Half"), i18n::N_("Off")},
                                                     {i18n::N_("Open"), i18n::N_("Half"), i18n::N_("Closed")},
                                                     {i18n::N_("Left"), i18n::N_("Centre"), i18n::N_("Right")}};
  static const float kLevels[kLanes][3] = {{1, .5f, 0}, {1, .5f, 0}, {-1, 0, 1}};
  for (int i = 0; i < 3; ++i) {
    ImGui::PushID(20 + i);
    if (i) ImGui::SameLine(0, 3);
    const float v = kLevels[li][i];
    const bool on = allAre([&](int k) { return std::fabs(bank.val[pat][b][li][k] - v) < 1e-4f; });
    if (ui::TextButton(kLevelNames[li][i], on, bw * 4.0f / 3.0f + 1)) edit(tr("Step level"), [&](Bank& e, int k) { e.val[pat][b][li][k] = v; });
    ImGui::PopID();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(lo == hi ? tr("Reset step") : tr("Reset steps")))
    edit(tr("Reset steps"), [&](Bank& e, int k) { e.val[pat][b][li][k] = laneDefault(li), e.chance[pat][b][li][k] = 100, e.hits[pat][b][li][k] = 1; });
  ImGui::Separator();
  const bool gridOpen = ImGui::BeginMenu(tr("Lane grid"));
    {
      pui::DevPoints d;
      const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
      d.x0 = r0.x, d.y0 = r0.y, d.x1 = r1.x, d.y1 = r1.y;
      pui::devPointsSet("terrace.gridmenu", d);
    }
  if (gridOpen) {
    const int curSteps = ival(c, laneParam(b, li, LpSteps)) + 1, curSize = ival(c, laneParam(b, li, LpSize));
    for (const QuickGrid& g : kQuickGrids) {
      const int gi = static_cast<int>(&g - kQuickGrids);
      char detail[32];
      std::snprintf(detail, sizeof detail, "%d x %s", g.steps, info()->params[static_cast<size_t>(laneParam(b, li, LpSize))].choices[static_cast<size_t>(g.size)].c_str());
      const bool picked = ImGui::MenuItem(tr(g.name), detail, curSteps == g.steps && curSize == g.size);
      {
        pui::DevPoints d;
        const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
        d.x0 = r0.x, d.y0 = r0.y, d.x1 = r1.x, d.y1 = r1.y;
        char nm[32];
        std::snprintf(nm, sizeof nm, "terrace.grid.%d", gi);
        pui::devPointsSet(nm, d);
      }
      if (picked) {
        setParams(c, {{laneParam(b, li, LpSteps), g.steps - 1}, {laneParam(b, li, LpSize), g.size}}, tr("Lane grid"));
        ImGui::CloseCurrentPopup();
      }
    }
    ImGui::EndMenu();
  }
}

void stepsPopup(Ctx& c, int k) {
  if (!ImGui::BeginPopup("##stepsp")) return;
  const int cur = ival(c, k) + 1;
  for (int i = 1; i <= kSteps; ++i) {
    if ((i - 1) % 8) ImGui::SameLine(0, 2);
    char b[8];
    std::snprintf(b, sizeof b, "%d", i);
    ImGui::PushID(i);
    if (ui::TextButton(b, i == cur, 28)) setParam(c, k, i - 1), ImGui::CloseCurrentPopup();
    ImGui::PopID();
  }
  ImGui::EndPopup();
}

void sizePopup(Ctx& c, int k) {
  if (!ImGui::BeginPopup("##sizep")) return;
  const ParamDesc& d = info()->params[static_cast<size_t>(k)];
  for (size_t i = 0; i < d.choices.size(); ++i) {  // each size with how many of its steps fill a bar
    const std::string per = i == 0 ? std::string(tr("16 steps to the Length")) : perBarText(static_cast<int>(i));
    if (ImGui::MenuItem(d.choices[i].c_str(), per.c_str(), static_cast<int>(i) == ival(c, k))) setParam(c, k, static_cast<double>(i));
  }
  ImGui::EndPopup();
}

// ------------------------------------------------------------------ the sidechain

std::string trackName(const Song& s, ObjectId id) {
  const int i = s.mixerIndex(id);
  return i >= 0 ? mixerTrackName(s, static_cast<size_t>(i)) : std::string(tr("(missing track)"));
}

// ------------------------------------------------------------------ patterns and global

void copyPattern(Ctx& c, int pat) {
  for (int b = 0; b < kBands; ++b)
    for (int l = 0; l < kLanes; ++l)
      for (int k = 0; k < kSteps; ++k)
        c.u.clipVal[b][l][k] = c.bank.val[pat][b][l][k], c.u.clipChance[b][l][k] = c.bank.chance[pat][b][l][k], c.u.clipHits[b][l][k] = c.bank.hits[pat][b][l][k];
  c.u.haveClip = true;
}
void pastePattern(Ctx& c, int pat, bool clearIt) {
  auto e = std::make_unique<Bank>(c.bank);
  for (int b = 0; b < kBands; ++b)
    for (int l = 0; l < kLanes; ++l)
      for (int k = 0; k < kSteps; ++k) {
        e->val[pat][b][l][k] = clearIt ? laneDefault(l) : c.u.clipVal[b][l][k];
        e->chance[pat][b][l][k] = clearIt ? 100 : c.u.clipChance[b][l][k];
        e->hits[pat][b][l][k] = clearIt ? 1 : c.u.clipHits[b][l][k];
      }
  finish(*e);
  commitBank(c, *e, clearIt ? tr("Clear pattern") : tr("Paste pattern"));
}

#include "terrace_columns.inc"

void devReport(Ctx& c) {
  if (!gDev.report) return;
  gDev.report = false;
  std::printf("terrace frame %d: bands %d pattern %d undo %zu solo", ImGui::GetFrameCount(), c.bands, ival(c, TrPattern), c.a.doc.history().position());
  for (int b = 0; b < kBands; ++b) std::printf(" %d", ival(c, bandParam(b, BpSolo)));
  std::printf(" lanes");
  for (int b = 0; b < kBands; ++b) std::printf(" %d", c.u.lane[b]);
  int drawn = 0;
  for (int b = 0; b < kBands; ++b)
    for (int k = 0; k < kSteps; ++k) drawn += std::fabs(c.bank.val[ival(c, TrPattern)][b][LnVol][k] - 1.0f) > 1e-4f;
  std::printf(" drawn %d hits", drawn);
  for (int b = 0; b < kBands; ++b) {  // repeats over one hit on each band's volume lane, then its steps and size
    int extra = 0;
    for (int k = 0; k < kSteps; ++k) extra += c.bank.hits[ival(c, TrPattern)][b][LnVol][k] - 1;
    std::printf(" %d", extra);
  }
  std::printf(" grid");
  for (int b = 0; b < kBands; ++b) std::printf(" %d/%d", ival(c, laneParam(b, LnVol, LpSteps)) + 1, ival(c, laneParam(b, LnVol, LpSize)));
  std::printf(" readouts %d", c.readouts);  // (user 2026-11-21: every lane shows its readout)
  std::printf("\n");
  {  // the editor's rectangle on screen (shots crop to it)
    const ImVec2 a = c.p(0, 0), b = c.p(kW, cols::kH);
    std::printf("terrace editor %.0f %.0f %.0f %.0f\n", static_cast<double>(a.x), static_cast<double>(a.y), static_cast<double>(b.x - a.x), static_cast<double>(b.y - a.y));
  }
  std::fflush(stdout);
}

}  // namespace

bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) {
  (void)a;
  if (cmd != "terrace") return false;
  if (!args.empty() && args[0] == "presets") {
    gDev.presetList = true;
    return true;
  }
  if (args.size() >= 2 && args[0] == "preset") {
    gDev.preset = std::atoi(args[1].c_str());
    return true;
  }
  gDev.report = true;
  return true;
}

namespace {
// B2: Terrace's preset box and its own switches on the plugin header row: the bar's parts on a form scaled
// to the row (the bar's 28 px controls at 24 px).
constexpr float kHdrScale = 24.f / 28.f;
template <class Fn>
void withHeaderCtx(App& a, const PluginTarget& t, float w, Fn&& fn) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || sp->type != kType) return;
  const PluginState st = *sp;
  const ImVec2 at = ImGui::GetCursorScreenPos();
  skin::Form F;
  F.s = kHdrScale;
  F.o = ImVec2(at.x, std::round(at.y + (22.f - 28.f * F.s) * 0.5f) - 12.f * F.s);
  Ui& u = uis()[t.key()];
  const Look L = cols::look();
  const Bank& bank = bankOf(t.key(), st.data);
  Ctx c{a, t, F, ImGui::GetWindowDrawList(), st, u, L, bank, {}, false, 4};
  c.bands = ival(c, TrBands) == 0 ? 3 : 4;
  fn(c);
  if (w <= 0) return;  // (a measure)
  ImGui::SetCursorScreenPos(at);
  ImGui::Dummy(ImVec2(w, 22.f));
}
pui::HeaderParts terraceHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  p.presetW = std::ceil(cols::kPresetW * kHdrScale);
  const float pw = p.presetW;
  p.presetGroup = [pw](App& a2, const PluginTarget& t2) { withHeaderCtx(a2, t2, pw, [](Ctx& c) { cols::presetBox(c, 0.f); }); };
  float sw = 0;
  withHeaderCtx(a, t, 0.f, [&sw](Ctx& c) { sw = cols::switchesW(c); });  // (measures only: draws nothing)
  p.switchesW = std::ceil(sw * kHdrScale);
  const float w = p.switchesW;
  p.switches = [w](App& a2, const PluginTarget& t2) { withHeaderCtx(a2, t2, w, [](Ctx& c) { cols::ownSwitches(c, 0.f); }); };
  return p;
}
const pui::HeaderPartsReg kTerraceHeader(kType, terraceHeader);
}  // namespace

bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || sp->type != kType) return false;
  const PluginState st = *sp;
  Ui& u = uis()[t.key()];
  const Look L = cols::look();
  const Bank& bank = bankOf(t.key(), st.data);
  skin::Form F = skin::Form::fit(width, kW);
  // B2: under the plugin header the bar is the header's: the form moves up by the bar (its 52 px clipped away)
  const bool hdr = pui::headerDrawn(t);
  constexpr float kCrop = 52.f;
  if (hdr) F.o.y -= kCrop * F.s;
  Ctx c{a, t, F, ImGui::GetWindowDrawList(), st, u, L, bank, {}, false, 4};
  if (!t.isChannel())
    if (auto rt = a.builder.effectRuntime(t.owner, t.slot); rt && rt->fx) c.hasLive = liveView(rt->fx.get(), c.live);
  c.bands = ival(c, TrBands) == 0 ? 3 : 4;
  u.sel = gl::clampSafe(u.sel, 0, c.bands - 1);
  {  // the preset name: follow what the header knows (a browser drop names it there)
    std::string type;
    bool onB = false;
    int index = -1;
    const std::string shown = pui::devHeaderPreset(t, &type, &onB, &index);
    if (!shown.empty() && type == kType && shown != u.presetName) u.presetName = shown, u.lastPreset = index;
  }
  if (gDev.preset >= 0) loadFactory(c, gDev.preset), gDev.preset = -1;
  ImGui::PushID("gl.terrace");
  if (hdr) ImGui::PushClipRect(c.p(0, kCrop), c.p(kW, cols::kH), true);
  cols::draw(c, std::clamp(ival(c, TrPattern), 0, kPatterns - 1), !hdr);
  if (hdr) ImGui::PopClipRect();
  devReport(c);
  F.end(kW, cols::kH);
  ImGui::PopID();
  return true;
}

}  // namespace gl::packs::terrace
