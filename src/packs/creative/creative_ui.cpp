// Gridline — "creative" pack: Octa Filter editor (gl.octafilter), 1000 x 712 design.
//   title band (wordmark, tagline; engine switch and the options menu on the right);
//   left column: the unit strip (select a unit; an off unit says so, its On switch is on its page), the filter response of the units drawn
//   from the engine's own stage designs (the selected unit bright, the other units that are on faint), then the
//   selected unit's In / Filter / Shaper / Out cards;
//   right column: Master (pattern, levels, X / Y, options) and Follower (level, attack, release and its level now);
//   full width below: Modulation (target x source tabs, the envelope editor and the target's LFO knobs).
// Grid: cards 12 px from the edges and 8 px apart; in every unit card the first knob row sits 30 px and the second
// 96 px below the card top, so the four cards read as two rows. The right column ends level with the unit cards.
#include <algorithm>
#include <cmath>
#include <cctype>
#include <complex>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "../../app/A11yTree.h"
#include "../../app/GsfLive.h"
#include "../../app/App.h"
#include "../../app/EnvEditor.h"
#include "../../engine/Program.h"
#include "../PacksUi.h"
#include "../dynamics/hb2_parts.h"
#include "../spacefx/k401fx_ui.h"
#include "creative.h"
#include "octafilter_dsp.h"
#include "octafilter_ref.h"

namespace gl::packs::creative {

namespace {

using namespace k401fx;
using cplx = std::complex<double>;

constexpr float kW = 1000.0f, kH = 712.0f;
constexpr const char* kType = "gl.octafilter";
constexpr float kLeftW = 700.0f, kRightX = kPad + kLeftW + kGap, kRightW = kW - kPad - kRightX;
constexpr float kStripY = kBand + 4.0f, kStripH = 28.0f;
constexpr float kRespY = kStripY + kStripH + kGap, kRespH = 150.0f;
constexpr float kUnitY = kRespY + kRespH + kGap, kUnitH = 162.0f;
constexpr float kRow1 = 30.0f, kRow2 = 96.0f;  // knob rows inside a unit card
constexpr float kModY = kUnitY + kUnitH + kGap, kModH = kH - kPad - kModY;

struct OfUi {
  int unit = 0;
  int target = 2;  // 0..7 targets (7 = shaper mix), 8 = shaper curve
  int part = 0;    // 0 pattern, 1 LFO, 2 X map, 3 Y map, 4 follower map
  bool snap = true, step = false, slide = false, freeze = false, notes = false;
  envui::State env;
  std::string clip;
  char info[1024] = {};
  size_t infoHash = 0;
};
std::map<uint64_t, OfUi> ofUi;

struct OfCache {
  std::string data;
  std::unique_ptr<OctaBank> bank;
};
std::map<uint64_t, OfCache> ofCache;
const OctaBank& bankFor(uint64_t key, const std::string& data) {
  OfCache& c = ofCache[key];
  if (!c.bank || c.data != data) {
    if (!c.bank) c.bank = std::make_unique<OctaBank>();
    parse(data.c_str(), *c.bank);
    c.data = data;
  }
  return *c.bank;
}

void setState(App& a, const PluginTarget& t, const PluginState& st, const std::string& data, const char* what, uint64_t merge = 0) {
  PluginState ns = st;
  ns.data = data;
  setPluginState(a, t, ns, what, merge);
}

ImU32 unitColour(int u) { return theme::litRole(theme::role::kLfo[u & 7]); }

// ---------------------------------------------------------------- filter response
// Magnitude (linear) of one unit's filter stages at `hz`, at its knob values (no articulation), worked out from
// the engine's own stage designs: the legacy stages (octafilter_dsp.h octaStage / runStage) at 44.1 kHz, the
// reference stages (octafilter_ref.h design / runStage) at 44.1 kHz times the oversampling factor. The
// recursions are linear for small signals (the saturating ladders have unit slope at rest), so each stage's
// transfer function follows from its update equations with z^-1 = e^-jw.
double unitMag(const PluginState& st, int u, bool ref, double hz) {
  const int order = std::clamp(iv(st, unitParam(u, UOrder), 1), 0, 5);
  const int type = std::clamp(iv(st, unitParam(u, UType)), 0, FilterTypeCount - 1);
  const double c = pv(st, unitParam(u, UCut), 0.5f), r = pv(st, unitParam(u, URes), 0.5f);
  const bool alt = bv(st, unitParam(u, UAlt));
  const double low = pv(st, unitParam(u, ULow), 1.0f), band = pv(st, unitParam(u, UBand)), high = pv(st, unitParam(u, UHigh));
  cplx H(1.0, 0.0);
  if (!ref) {
    const int stages = order == 0 ? 0 : order <= 3 ? order : order - 2;
    const double w = 2.0 * 3.14159265358979323846 * hz / 44100.0;
    const cplx z1 = std::polar(1.0, -w), a = 1.0 - z1;
    const double lowT = type == FtSvf ? volCurve(low) : std::clamp(low, 0.0, 1.0);
    double fcn = octaFcn(type, c);
    for (int k = 0; k < stages; ++k) {
      const StageCoef s = octaStage(type, fcn, r, alt, lowT, volCurve(band), volCurve(high), stages, 44100.0);
      if (s.kind == 0) {
        const cplx h = 1.0 / (1.0 + z1 * s.f * s.f / (a * a) + s.q * z1 * s.f / a), b = s.f * h / a, l = s.f * b / a;
        H *= s.gl * l + s.gb * b + s.gh * h;
      } else if (s.kind == 1) {
        H *= (s.b0 + s.b1 * z1 + s.b2 * z1 * z1) / (1.0 + s.a1 * z1 + s.a2 * z1 * z1);
      } else if (s.kind == 2) {
        const cplx p = s.g / (1.0 - (1.0 - s.g) * z1), p4 = p * p * p * p;
        H *= p4 / (1.0 + s.k * s.comp * z1 * p4);
      }
      if (order == 4) fcn = std::sqrt(fcn);
      else if (order == 5) fcn = std::pow(fcn, 0.75);
    }
    return std::abs(H);
  }
  const int fac = 1 << std::clamp(iv(st, OfOversample), 0, 4);
  ref::DesignIn di;
  di.type = type, di.mode = order, di.alt = alt, di.c = c, di.r = r;
  di.lowRaw = low * 128.0;
  di.gLow = volCurve(low), di.gBand = volCurve(band), di.gHigh = volCurve(high);
  di.K = 1.0 / fac;
  const ref::Design d = ref::design(di);
  const double w = 2.0 * 3.14159265358979323846 * hz / (44100.0 * fac);
  const cplx z1 = std::polar(1.0, -w), a = 1.0 - z1;
  const double q0 = d.n > 0 ? d.st[0].v[1] : 1.0;
  for (int k = 0; k < d.n; ++k) {
    const ref::StageP& p = d.st[k];
    switch (d.kind) {
      case ref::KSvf: {
        const double f = std::max(p.v[0], 1e-9);
        double q = p.v[1];
        if (alt) q = std::min((k == 0 ? q0 : 1.0) * di.K / f, std::max(0.0, 1.98 - f));  // the engine's ALT damping
        const cplx s1 = 1.0 / (a / f + f * z1 / a + q * z1), s0 = f * z1 * s1 / a, hp = s1 * a / f;
        H *= p.v[2] * s0 + p.v[3] * s1 + p.v[4] * hp;
        break;
      }
      case ref::KLime: {
        const cplx P = p.v[0] / (a * (1.0 - p.v[1] * z1) + p.v[0] * z1);
        H *= d.type == FtLp2 ? P : 1.0 - P;
        break;
      }
      case ref::KBiquad: H *= (p.b0 + p.b1 * z1 + p.b2 * z1 * z1) / (1.0 + p.a1 * z1 + p.a2 * z1 * z1); break;
      case ref::KMango: {
        const double g = p.v[0], fb = p.v[1], G = p.v[2];
        const cplx pp = g / (1.0 - (1.0 - g) * z1), p4 = pp * pp * pp * pp;
        H *= G * (1.0 + z1) * p4 / (1.0 - fb * z1 * (1.0 + z1) * p4);
        break;
      }
      default: break;
    }
  }
  return std::abs(H);
}

const char* kTypeShort[FilterTypeCount] = {"Multimode", "LP 12", "HP 12", "LP", "BP", "Band stop", "HP", "All pass", "Low shelf", "Peak", "High shelf", "LP 24 drive"};

// K-544: one labelled cell of a row drawn inside the row's dusk::segTrack (the target and source rows), so the row
// reads as one joined control; the label is cut with "..." inside the face, never up to its edge.
void segLabelled(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool on, bool hov, const char* lbl) {
  const theme::FaceLook l = dusk::segCell(cv, p0, p1, on, hov, 0, "octafilter.tab");
  ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(10.0f));
  const std::string shown = theme::fitTextAt(ImGui::GetFont(), cv.font(10.0f), lbl, std::max(4.0f, p1.x - p0.x - cv.d(8.0f)));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(10.0f), p0, p1, l.text, shown.c_str());
  ImGui::PopFont();
}

// A small view-state button (segment face), true when clicked.
bool viewButton(const Canvas& cv, const char* id, float x, float y, float w, float h, bool on, const char* label, App& a, const char* hint) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  if (a11ytree::collecting()) {  // K-475 A8c: a view switch reads as its label and state; "..." as what it opens
    const bool more = std::string(label) == "...";
    a11ytree::node(more ? a11y::Role::Button : a11y::Role::Toggle, i18n::tr(more && hint ? hint : label));
    if (on && !more) a11ytree::states(a11y::state::Pressed);
  }
  const bool hov = ImGui::IsItemHovered();
  dusk::segFace(cv, p0, p1, on, hov, i18n::tr(label), 10.0f);
  if (hov && hint) a.setHint(i18n::tr(hint));
  return clicked;
}

// The options: copy / paste the unit shown, the notes saved with the plugin (the band's "..." menu, or the
// plugin header's menu).
void optionsItems(App& a, const PluginTarget& t, const PluginState& st, OfUi& ui, int u) {
  if (ImGui::MenuItem(i18n::tr("Copy unit"))) {
    ui.clip.clear();
    for (int f = 0; f < UFields; ++f) ui.clip += std::to_string(pv(st, unitParam(u, f))) + " ";
  }
  if (ImGui::MenuItem(i18n::tr("Paste unit"), nullptr, false, !ui.clip.empty() && ui.clip.find('|') == std::string::npos)) {
    PluginState ns = st;
    const char* p = ui.clip.c_str();
    char* end = nullptr;
    for (int f = 0; f < UFields; ++f) {
      const double x = std::strtod(p, &end);
      if (end == p) break;
      if (static_cast<size_t>(unitParam(u, f)) < ns.params.size()) ns.params[static_cast<size_t>(unitParam(u, f))] = static_cast<float>(x);
      p = end;
    }
    setPluginState(a, t, ns, "paste unit");
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Notes..."))) ui.notes = true;
}

// B2: the engine switch on the plugin header row, the options in its menu.
pui::HeaderParts octaHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  if (const PluginInfo* info = t.info(a.doc.song())) p.switchesW = pui::choiceSwitchWidth(*info, OfModel, "Engine");
  p.switches = [](App& a2, const PluginTarget& t2) { pui::choiceSwitch(a2, t2, OfModel, "Engine"); };
  p.menuItems = [](App& a2, const PluginTarget& t2) {
    const PluginState* sp = t2.state(a2.doc.song());
    if (!sp || sp->type != kType) return;
    OfUi& ui = ofUi[t2.key()];
    ImGui::Separator();
    optionsItems(a2, t2, *sp, ui, std::clamp(ui.unit, 0, kUnits - 1));
  };
  return p;
}
const pui::HeaderPartsReg kOctaHeader(kType, octaHeader);

}  // namespace

bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || sp->type != kType) return false;
  const PluginState st = *sp;
  OfUi& ui = ofUi[t.key()];
  const OctaBank& bank = bankFor(t.key(), st.data);
  const int u = std::clamp(ui.unit, 0, kUnits - 1);
  const bool ref = iv(st, OfModel, 1) == 1;
  ImGui::PushID(kType);
  // B2: under the plugin header the engine switch is on its row and the options in its menu (octaHeader), and the
  // band is left out; drawn alone (a device chain card) the band keeps them.
  const bool hdr = pui::headerDrawn(t);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  const auto& C = cv.c;
  const ImU32 fam = familyColour(kType), uc = unitColour(u);

  // ---- title band: engine switch, options menu
  if (!hdr) {
    titleBand(a, cv, kType, kW, 184 + 8 + 30);
    dusk::segSwitch(a, t, cv, OfModel, kW - kPad - 30 - 8 - 184, 9, 184, kRowH);
    if (viewButton(cv, "##ofopts", kW - kPad - 30, 9, 30, kRowH, false, "...", a, "Options: copy / paste the unit, notes")) ImGui::OpenPopup("##ofoptsm");
    if (ImGui::BeginPopup("##ofoptsm")) {
      optionsItems(a, t, st, ui, u);
      ImGui::EndPopup();
    }
  }
  if (ui.notes) ImGui::OpenPopup("##ofnotes"), ui.notes = false;
  if (ImGui::BeginPopup("##ofnotes")) {
    const size_t hh = std::hash<std::string>{}(st.data);
    if (hh != ui.infoHash && !ImGui::IsAnyItemActive()) {
      std::snprintf(ui.info, sizeof ui.info, "%s", infoText(st.data).c_str());
      ui.infoHash = hh;
    }
    ImGui::TextDisabled("%s", i18n::tr("Notes saved with the plugin"));
    if (ImGui::InputTextMultiline("##ofinfo", ui.info, sizeof ui.info, ImVec2(cv.d(360.0f), cv.d(140.0f)), ImGuiInputTextFlags_WordWrap))
      setState(a, t, st, withInfo(st.data, ui.info), "edit info", 0x4F49000000000000ull ^ t.key());
    if (ImGui::IsItemDeactivatedAfterEdit()) a.doc.endGesture();
    ImGui::EndPopup();
  }

  // ---- unit strip
  {
    const float tw = (kLeftW - 7 * 6.0f) / 8.0f;
    const int solo = iv(st, OfSolo);
    dusk::segTrack(cv, cv.p(kPad, kStripY), cv.p(kPad + kLeftW, kStripY + kStripH));  // K-633: one of eight is one joined control
    for (int k = 0; k < kUnits; ++k) {
      const float x = kPad + k * (tw + 6.0f);
      const ImVec2 p0 = cv.p(x, kStripY), p1 = cv.p(x + tw, kStripY + kStripH);
      ImGui::PushID(800 + k);
      ImGui::SetCursorScreenPos(p0);
      const bool unitHit = ImGui::InvisibleButton("##ut", cv.sz(tw, kStripH));
      gsf::live::item(("units/unit[#unit:" + std::to_string(k + 1) + "]").c_str());  // K-482 H1
      if (unitHit) ui.unit = k;
      const bool hov = ImGui::IsItemHovered(), sel = k == u, on = bv(st, unitParam(k, UEnabled), k == 0);
      if (a11ytree::collecting()) {  // K-475 A8c: a unit tab, selected when its page is shown; an off unit says so
        a11ytree::node(a11y::Role::Tab, i18n::tr("Unit") + std::string(" ") + std::to_string(k + 1), on ? "" : i18n::tr("off"));
        if (sel) a11ytree::states(a11y::state::Selected);
      }
      if (hov) a.setHint(i18n::tr("Unit") + std::string(" ") + std::to_string(k + 1) + ": " + (on ? i18n::tr("on, click to edit it") : i18n::tr("off, click to edit it (its On switch is on its page)")));
      char b[24];
      if (on) std::snprintf(b, sizeof b, "%s %d", i18n::tr("Unit"), k + 1);
      else std::snprintf(b, sizeof b, "%s %d \xC2\xB7 %s", i18n::tr("Unit"), k + 1, i18n::tr("off"));  // K-542: no lamp; an off unit says so
      const theme::FaceLook look = dusk::segCell(cv, p0, p1, sel, hov, unitColour(k), "creative::unit");  // the shown unit: its colour's soft tint
      ImGui::PushFont(sel ? app().fontBold : nullptr, cv.font(11.0f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(11.0f), p0, p1, sel ? look.text : on ? C.text : C.textDim, b);
      ImGui::PopFont();
      if (solo == k + 1) tag(cv, x + 5.0f, kStripY + 2.0f, "S", C.hot, -1, true);
      ImGui::PopID();
      // K-542: the tab's lamp switch is gone (a dot switch): a unit is switched by the On / Off pair on its page
      if (k + 1 < kUnits && std::fabs(pv(st, unitParam(k, UNext))) > 1e-4) {  // routed to the next unit
        const ImVec2 c = cv.p(x + tw + 3.0f, kStripY + kStripH * 0.5f);
        cv.dl->AddTriangleFilled(ImVec2(c.x + cv.d(2.5f), c.y), ImVec2(c.x - cv.d(2.0f), c.y - cv.d(3.5f)), ImVec2(c.x - cv.d(2.0f), c.y + cv.d(3.5f)), C.text);
      }
    }
  }

  // ---- response
  {
    auto [w0, w1] = dusk::well(cv, kPad, kRespY, kLeftW, kRespH);
    char right[96];
    const int order = std::clamp(iv(st, unitParam(u, UOrder), 1), 0, 5);
    static const char* kOrders[6] = {"off", "single", "dual", "triple", "staggered dual", "staggered triple"};
    std::snprintf(right, sizeof right, "%s %d \xC2\xB7 %s \xC2\xB7 %s", i18n::tr("unit"), u + 1, kTypeShort[std::clamp(iv(st, unitParam(u, UType)), 0, FilterTypeCount - 1)],
                  kOrders[order]);
    heading(cv, kPad + 10, kRespY + 8, kLeftW - 20, "RESPONSE \xC2\xB7 SELECTED UNIT BRIGHT, OTHER UNITS ON FAINT", right, uc);
    const ImVec2 g0(w0.x + cv.d(34.0f), w0.y + cv.d(26.0f)), g1(w1.x - cv.d(10.0f), w1.y - cv.d(16.0f));
    constexpr double dbTop = 18, dbBot = -36;
    freqGrid(cv, g0, g1, dbTop, dbBot, 18);
    auto Y = [&](double mag) {
      const double db = 20.0 * std::log10(std::max(mag, 1e-9));
      return g0.y + (g1.y - g0.y) * static_cast<float>(std::clamp((dbTop - db) / (dbTop - dbBot), 0.0, 1.0));
    };
    constexpr int kN = 240;
    std::vector<ImVec2> pts(kN + 1);
    cv.dl->PushClipRect(g0, g1, true);
    for (int pass = 0; pass < 2; ++pass)
      for (int k = 0; k < kUnits; ++k) {
        const bool sel = k == u, on = bv(st, unitParam(k, UEnabled), k == 0);
        if ((pass == 1) != sel || (!sel && !on)) continue;
        for (int i = 0; i <= kN; ++i) {
          const float x = g0.x + (g1.x - g0.x) * static_cast<float>(i) / kN;
          pts[static_cast<size_t>(i)] = ImVec2(x, Y(unitMag(st, k, ref, xHz(x, g0.x, g1.x))));
        }
        if (sel) curve(cv, pts, g1.y, on ? uc : theme::withAlpha(uc, 0.55f), 1.8f, on);
        else cv.dl->AddPolyline(pts.data(), kN + 1, theme::withAlpha(unitColour(k), 0.55f), 0, cv.d(1.2f));
      }
    cv.dl->PopClipRect();
    if (!bv(st, unitParam(u, UEnabled), u == 0)) {  // K-539: top right of the plot, clear of the 10k axis label, on its own backing so no curve runs through it
      const char* off = "this unit is off";
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const float ow = ui::TextSizeExact(off).x / std::max(1e-3f, cv.d(1.0f));
      ImGui::PopFont();
      const float ox1 = kPad + kLeftW - 14, oy = kRespY + 30;
      cv.dl->AddRectFilled(cv.p(ox1 - ow - 5, oy - 3), cv.p(ox1 + 5, oy + 13), C.wellBg, cv.d(2.0f));
      tag(cv, ox1, oy, off, C.textDim, 1);
    }
    ImGui::SetCursorScreenPos(g0);
    ImGui::InvisibleButton("##resp", ImVec2(g1.x - g0.x, g1.y - g0.y));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Filter response"));  // K-475 A8c
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Filter response of the units at their knob values (modulation not included)"));
  }

  // ---- unit cards
  const int type = std::clamp(iv(st, unitParam(u, UType)), 0, FilterTypeCount - 1);
  const bool filterOff = iv(st, unitParam(u, UOrder), 1) == 0;
  {
    const float y = kUnitY;
    constexpr float wIn = 88, wF = 300, wS = 144, wO = 144;
    const float xIn = kPad, xF = xIn + wIn + kGap, xS = xF + wF + kGap, xO = xS + wS + kGap;
    // In
    section(cv, xIn, y, wIn, kUnitH, "IN", uc);
    knobRow(a, t, cv, {{unitParam(u, UIn), "Input"}, {unitParam(u, UEnv), "Env"}}, xIn + 8, y + kRow1, wIn - 16, uc);
    cellToggle(a, t, cv, unitParam(u, UEnabled), xIn + wIn * 0.5f, y + kRow2, wIn - 20, "On");
    // Filter
    // K-535 (user 12-15): what the type leaves unused reads in the card's heading (as the Shaper's "off"); a note
    // centred on the veil covered the Band / High knobs and their labels
    const bool gainTypeF = filterUsesGain(type), svfF = type == FtSvf;
    section(cv, xF, y, wF, kUnitH, "FILTER", uc,
            filterOff ? "off" : gainTypeF ? "Band, High unused" : !svfF ? "Low, Band, High unused" : nullptr);
    {
      const float fx = xF + 8, fw = wF - 16;
      // K-539: the Type cell takes room from Alt res so "Low pass 24 drive" shows whole
      const float wMode = fw / 3, wType = fw * 0.40f, wAlt = fw - wMode - wType;
      comboCell(a, t, cv, unitParam(u, UOrder), fx + wMode * 0.5f, y + kRow1, wMode - 8, "Mode");
      ImGui::BeginDisabled(filterOff);
      {  // K-535 (user decision 2026-12-15): a unit switched to a peak or shelf while Low is at its default (1, +36 dB
         // there) takes Low 0.5 (0 dB), switched to the Reference ladder the moderate drive 0.6, in the same undo step;
         // a Low the user has moved is left alone (saved state and imports keep their meaning)
        a.doc.beginGroup("Filter type");
        if (comboCell(a, t, cv, unitParam(u, UType), fx + wMode + wType * 0.5f, y + kRow1, wType - 8, "Type")) {
          const PluginState* now = t.state(a.doc.song());
          const int nt = now ? std::clamp(iv(*now, unitParam(u, UType)), 0, FilterTypeCount - 1) : type;
          const bool ref = iv(st, OfModel, 1) == 1;
          const float lowNow = static_cast<float>(st.params[static_cast<size_t>(unitParam(u, ULow))]);
          if (lowNow == 1.0f) {
            if (nt == FtPeak || nt == FtLowShelf || nt == FtHighShelf) a.doc.setParam(t.pid(unitParam(u, ULow)), 0.5, true);
            else if (nt == FtLadder && ref) a.doc.setParam(t.pid(unitParam(u, ULow)), 0.6, true);
          }
        }
        a.doc.endGroup();
      }
      cellToggle(a, t, cv, unitParam(u, UAlt), fx + wMode + wType + wAlt * 0.5f, y + kRow1, wAlt - 8, "Alt res");
      const bool gainType = filterUsesGain(type), svf = type == FtSvf;
      const char* lowLbl = type == FtLadder ? "Drive" : gainType ? "Gain" : C_("filter level", "Low");
      knobRow(a, t, cv, {{unitParam(u, UCut), "Cutoff"}, {unitParam(u, URes), type == FtBp || type == FtNotch ? "Width" : "Res"}, {unitParam(u, ULow), lowLbl},
                         {unitParam(u, UBand), C_("filter level", "Band")}, {unitParam(u, UHigh), C_("filter level", "High")}},
              fx, y + kRow2, fw, uc);
      ImGui::EndDisabled();
      const float cw = fw / 5;
      // a plain veil over what this type does not read; the reason is the heading's tag and the hover hint
      float vx = 0, vy = 0, vw = 0, vh = 0;
      const char* why = nullptr;
      if (filterOff) {
        vx = xF + 4, vy = y + kRow1 - 4, vw = wF - 8, vh = kUnitH - kRow1, why = "Mode is Off: this unit's filter is bypassed";
      } else if (gainType) {
        vx = fx + 3 * cw, vy = y + kRow2 - 4, vw = 2 * cw, vh = kKnobCell + 6, why = "Band and High are the multimode filter's band and high outputs: this type does not use them";
      } else if (!svf) {
        vx = fx + 2 * cw, vy = y + kRow2 - 4, vw = 3 * cw, vh = kKnobCell + 6,
        why = "Low, Band and High are used by the multimode filter (Low also sets the shelf / peak gain and the ladder drive): this type does not use them";
      }
      if (why) {
        veil(cv, vx, vy, vw, vh, "");
        if (ImGui::IsMouseHoveringRect(cv.p(vx, vy), cv.p(vx + vw, vy + vh)) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) a.setHint(i18n::tr(why));
      }
    }
    // Shaper
    {
      const bool wsOn = bv(st, unitParam(u, UWsOn));
      // cleanup-079: "off" in the card's heading (as the other cards' state tags), not a note over the controls
      section(cv, xS, y, wS, kUnitH, "SHAPER", uc, wsOn ? nullptr : "off");
      const float sx = xS + 8, sw = wS - 16;
      cellToggle(a, t, cv, unitParam(u, UWsOn), cellX(sx, sw, 0, 2), y + kRow1, sw / 2 - 6, "On");
      ImGui::BeginDisabled(!wsOn);
      cellToggle(a, t, cv, unitParam(u, UWsBipolar), cellX(sx, sw, 1, 2), y + kRow1, sw / 2 - 6, "Bipolar");
      knobRow(a, t, cv, {{unitParam(u, UWsPre), "Pre amp"}, {unitParam(u, UWsMix), "Mix"}}, sx, y + kRow2, sw, uc);
      ImGui::EndDisabled();
      // Off: a plain veil over Bipolar and the two knobs; the state reads in the heading (a note on the switch row
      // hid Bipolar's label, centred over the knobs it covered the Mix label).
      if (!wsOn) {
        const float bx = cellX(sx, sw, 1, 2) - (sw / 2 - 6) * 0.5f, by = y + kRow1 + kKnob * 0.5f - kRowH * 0.5f;
        veil(cv, bx - 2, by - 2, sw / 2 - 2, kRowH + 4, "");
        veil(cv, xS + 4, y + kRow2 - 4, wS - 8, kKnobCell + 6, "");
      }
    }
    // Out
    section(cv, xO, y, wO, kUnitH, "OUT", uc);
    {
      const float ox = xO + 8, ow = wO - 16;
      const bool last = u == kUnits - 1;
      // K-539: "R 100%" as on the pads: "100% right" was cut in this cell (every language)
      const auto panText = [](double v) {
        char b[16];
        std::snprintf(b, sizeof b, v < 0 ? "L %.0f%%" : "R %.0f%%", std::fabs(v) * 100.0);
        return std::string(std::fabs(v) < 0.005 ? i18n::tr("Centred") : b);
      };
      knobRow(a, t, cv, {{unitParam(u, UPan), "Pan", panText}, {unitParam(u, UOut), "Volume"}}, ox, y + kRow1, ow * 2 / 3, uc);
      ImGui::BeginDisabled(last);
      knob(a, t, cv, unitParam(u, UNext), cellX(ox, ow, 2, 3), y + kRow1, "To next", uc, ow / 3);
      ImGui::EndDisabled();
      if (last) veil(cv, ox + ow * 2 / 3, y + kRow1 - 4, ow / 3 + 4, kKnobCell + 6, "");
      // Solo (one unit at a time: the Solo unit choice)
      const Song& s = a.doc.song();
      const ParamId pid = t.pid(OfSolo);
      if (auto desc = describeParam(s, pid)) {
        const int solo = iv(st, OfSolo);
        const bool on = solo == u + 1;
        const float bw = ow - 12, bx = xO + (wO - bw) * 0.5f, by = y + kRow2 + kKnob * 0.5f - kRowH * 0.5f;
        const ImVec2 p0 = cv.p(bx, by), p1 = cv.p(bx + bw, by + kRowH);
        ImGui::SetCursorScreenPos(p0);
        if (ImGui::InvisibleButton("##solo", ImVec2(p1.x - p0.x, p1.y - p0.y))) a.doc.setParam(pid, on ? 0.0 : static_cast<double>(u + 1), false);
        const bool hov = ImGui::IsItemHovered();
        pui::devItemHere(pid);
        pui::paramMenuItem(a, pid, *desc);
        char b[32];
        if (solo > 0 && !on) std::snprintf(b, sizeof b, "%s %d %s", i18n::tr("Unit"), solo, i18n::tr("solo"));
        else std::snprintf(b, sizeof b, "%s", i18n::tr("Solo"));
        dusk::segFace(cv, p0, p1, on, hov, b, 10.0f);
        if (hov) a.setHint(i18n::tr("Solo this unit (hear only it); click again for all units"));
      }
    }
  }

  // ---- right column: Master, Follower (natural heights; the column ends level with the unit cards)
  {
    constexpr float folH = 124.0f, mY = kStripY, mH = kUnitY + kUnitH - kStripY - kGap - folH, fY = mY + mH + kGap;
    const float x = kRightX + 10, w = kRightW - 20, half = (w - 8) * 0.5f;
    section(cv, kRightX, mY, kRightW, mH, "MASTER", fam);
    combo(a, t, cv, OfPattern, x, mY + 26, half, kRowH, 0, i18n::tr("Pattern"));
    ImGui::BeginDisabled(ref);
    dusk::togglePill(a, t, cv, OfSyncPatterns, x + half + 8, mY + 26, half, kRowH, i18n::tr("Sync changes"));
    ImGui::EndDisabled();
    if (ref) veil(cv, x + half + 6, mY + 24, half + 4, kRowH + 4, "");
    knobRow(a, t, cv, {{OfMaster, "Level"}, {OfMasterLfo, "LFO level"}, {OfModX, "X"}, {OfModY, "Y"}}, kRightX + 8, mY + 64, kRightW - 16, fam);
    const float ty = mY + 64 + kKnobCell + 10;
    struct Tg {
      int p;
      const char* l;
    };
    const Tg tg[5] = {{OfSmooth, "Smooth X / Y"}, {OfCenter, "Remove DC"}, {OfHqEnvelopes, "HQ envelopes"}, {OfHqShaper, "HQ shaper"}, {OfIefUse1, "Follow unit 1"}};
    dusk::OnOffBlock left(x, half), right(x + half + 8, half);  // K-545: one pair width down each column
    for (int i = 0; i < 5; ++i) (i % 2 ? right : left).add(tg[i].l);
    for (int i = 0; i < 5; ++i)
      dusk::togglePill(a, t, cv, tg[i].p, x + (i % 2) * (half + 8), ty + (i / 2) * (kRowH + 8), half, kRowH, i18n::tr(tg[i].l));
    {
      const float ox = x + half + 8, oy = ty + 2 * (kRowH + 8);
      ImGui::BeginDisabled(!ref);
      combo(a, t, cv, OfOversample, ox, oy, half, kRowH, 0, i18n::tr("Oversample"));
      ImGui::EndDisabled();
      if (!ref) veil(cv, ox - 2, oy - 2, half + 4, kRowH + 4, "");
    }
    // Follower
    section(cv, kRightX, fY, kRightW, folH, "FOLLOWER", fam, "drives the follower maps");
    knobRow(a, t, cv, {{OfIefLevel, "Level"}, {OfIefAttack, "Attack"}, {OfIefRelease, "Release"}}, kRightX + 8, fY + kRow1, kRightW - 16, fam);
    {
      float f = 0.0f;
      if (!t.isChannel())
        if (auto rt = a.builder.effectRuntime(t.owner, t.slot)) f = std::clamp(rt->bands[0].load(), 0.0f, 1.0f);
      const float by = fY + kRow1 + kKnobCell + 14;
      tag(cv, x, by - 1, "NOW", C.textDim, -1, true);
      const ImVec2 b0 = cv.p(x + 32, by), b1 = cv.p(x + w, by + 8);
      cv.dl->AddRectFilled(b0, b1, C.fieldBg, cv.d(2.0f));
      cv.dl->AddRect(b0, b1, C.fieldBorder, cv.d(2.0f));
      if (f > 0) cv.dl->AddRectFilled(b0, ImVec2(b0.x + (b1.x - b0.x) * f, b1.y), fam, cv.d(2.0f));
      ImGui::SetCursorScreenPos(b0);
      ImGui::InvisibleButton("##folnow", ImVec2(b1.x - b0.x, b1.y - b0.y));
      if (a11ytree::collecting())  // K-475 A8c: a meter, its level in percent
        a11ytree::node(a11y::Role::Progress, i18n::tr("Follower level"), std::to_string(static_cast<int>(std::lround(f * 100.0f))) + "%");
      if (ImGui::IsItemHovered()) a.setHint(i18n::tr("The follower's level now (the input level that the follower maps read)"));
    }
  }

  // ---- modulation (full width)
  {
    static const char* kTargetsUi[9] = {"Pan", "Volume", "Cutoff", "Res", C_("filter level", "Low"), C_("filter level", "Band"), C_("filter level", "High"), "Shaper mix", "Shaper curve"};
    static const char* kParts[5] = {"Pattern", "LFO", "X map", "Y map", "Follower map"};
    const int tsel = std::clamp(ui.target, 0, 8);
    const bool wsPage = tsel == 8;
    const int tgt = std::min(tsel, 7);  // Target enum order matches tabs 0..7 (7 = shaper mix)
    const int kind = wsPage ? -1 : ui.part == 0 ? KPattern0 + std::clamp(iv(st, OfPattern), 0, kPatterns - 1) : ui.part == 1 ? KLfo : KMapX + (ui.part - 2);
    const auto english = [](const char* s) { return *s == '\x04' ? std::strchr(s + 1, '\x04') + 1 : s; };  // (the word without its sense)
    char title[96];
    std::snprintf(title, sizeof title, "MODULATION \xC2\xB7 UNIT %d \xC2\xB7 %s", u + 1, english(kTargetsUi[tsel]));
    for (char* c = title; *c; ++c) *c = static_cast<char>(std::toupper(static_cast<unsigned char>(*c)));
    section(cv, kPad, kModY, kW - 2 * kPad, kModH, title, uc);
    // toolbar (view state) on the caption line
    {
      float bx = kW - kPad - 10;
      auto tb = [&](const char* id, float bw, bool on, const char* l, const char* hint) {
        bw = std::max(bw, std::ceil(dusk::textWAt(app().fontBold, cv.font(10.0f), i18n::tr(l)) / std::max(0.01f, cv.d(1.0f))) + 12.0f);  // K-545: a longer word
        bx -= bw;
        const bool r = viewButton(cv, id, bx, kModY + 5, bw, 20, on, l, a, hint);
        bx -= 6;
        return r;
      };
      if (tb("##ofslide", 52, ui.slide, "Slide", "Moving a point moves the points after it")) ui.slide = !ui.slide;
      if (tb("##ofsnap", 52, ui.snap, C_("short label", "Snap"), "Snap points to the grid")) ui.snap = !ui.snap;
      if (!wsPage && tb("##ofstep", 52, ui.step, "Step", "Step editing")) ui.step = !ui.step;
      if (tb("##offreeze", 60, ui.freeze, "Freeze", "Freeze editing")) ui.freeze = !ui.freeze;
      if (tb("##ofenvm", 30, false, "...", "Envelope: copy, paste, reset, length")) ImGui::OpenPopup("##ofenvmenu");
    }
    // target tabs and source tabs
    const float tabY = kModY + 30, tabsW = 600, srcX = kPad + 10 + tabsW + 16, srcW = kW - kPad - 10 - srcX;
    {
      const auto cells = dusk::cellsByName(cv, kTargetsUi, kPad + 10, tabsW / 9, app().fontBold, 10.0f, 9.0f);  // K-545
      dusk::segTrack(cv, cv.p(kPad + 10, tabY), cv.p(kPad + 10 + tabsW - 1, tabY + kRowH));
      for (int k = 0; k < 9; ++k) {
        const ImVec2 p0 = cv.p(cells[static_cast<size_t>(k)].x, tabY), p1 = cv.p(cells[static_cast<size_t>(k)].x + cells[static_cast<size_t>(k)].w - 1, tabY + kRowH);
        ImGui::PushID(820 + k);
        ImGui::SetCursorScreenPos(p0);
        const bool tgHit = ImGui::InvisibleButton("##tg", ImVec2(p1.x - p0.x, p1.y - p0.y)); gsf::live::item(("target[#option:" + std::to_string(k) + "]").c_str()); if (tgHit) ui.target = k;
        if (a11ytree::collecting()) {  // K-475 A8c: the target tabs
          a11ytree::node(a11y::Role::Tab, i18n::tr(kTargetsUi[k]));
          if (tsel == k) a11ytree::states(a11y::state::Selected);
        }
        const bool hov = ImGui::IsItemHovered();
        segLabelled(cv, p0, p1, tsel == k, hov, i18n::tr(kTargetsUi[k]));
        bool used = false;
        if (k == 8) used = bank.wsCurve(u) != nullptr;
        else
          for (int e = 0; e < EnvKinds && !used; ++e) used = bank.env(u, k, e) != nullptr;
        if (used) cv.dl->AddCircleFilled(ImVec2(p1.x - cv.d(5.0f), p0.y + cv.d(5.0f)), cv.d(2.0f), uc, 10);
        if (hov) a.setHint(std::string(i18n::tr(kTargetsUi[k])) + (used ? i18n::tr(": has drawn curves") : i18n::tr(": no curves drawn yet")));
        ImGui::PopID();
      }
      if (!wsPage) {
        const float sw = srcW / 5;
        dusk::segTrack(cv, cv.p(srcX, tabY), cv.p(srcX + srcW - 1, tabY + kRowH));
        for (int k = 0; k < 5; ++k) {
          const ImVec2 p0 = cv.p(srcX + k * sw, tabY), p1 = cv.p(srcX + (k + 1) * sw - 1, tabY + kRowH);
          ImGui::PushID(840 + k);
          ImGui::SetCursorScreenPos(p0);
          const bool srcHit = ImGui::InvisibleButton("##src", ImVec2(p1.x - p0.x, p1.y - p0.y)); gsf::live::item(("source[#option:" + std::to_string(k) + "]").c_str()); if (srcHit) ui.part = k;
          if (a11ytree::collecting()) {  // K-475 A8c: the source tabs
            a11ytree::node(a11y::Role::Tab, i18n::tr(kParts[k]));
            if (ui.part == k) a11ytree::states(a11y::state::Selected);
          }
          const bool hov = ImGui::IsItemHovered();
          segLabelled(cv, p0, p1, ui.part == k, hov, i18n::tr(kParts[k]));
          const int kk = k == 0 ? KPattern0 + std::clamp(iv(st, OfPattern), 0, kPatterns - 1) : k == 1 ? KLfo : KMapX + (k - 2);
          if (bank.env(u, tgt, kk)) cv.dl->AddCircleFilled(ImVec2(p1.x - cv.d(5.0f), p0.y + cv.d(5.0f)), cv.d(2.0f), uc, 10);
          ImGui::PopID();
        }
      } else {
        tag(cv, srcX, tabY + 6, "the shaper's curve: input across, output up", C.textDim);
      }
    }
    // the edited envelope (a copy; committed on change)
    const bool add = additiveTarget(tgt);
    OEnv e;
    int ls = -1, le = -1;
    bool exists = false;
    if (wsPage) {
      if (const OEnv* w = bank.wsCurve(u)) e = *w, exists = true;
      else defaultWs(e);
    } else if (const OEnv* src = bank.env(u, tgt, kind)) {
      e = *src, exists = true;
      if (kind < kPatterns) ls = bank.loopS[u][tgt][kind], le = bank.loopE[u][tgt][kind];
    } else {
      double neutral = add || kind >= KMapX ? 0.5 : 1.0;
      if (kind == KLfo) neutral = 0.5;
      if (!add && kind >= KMapX) neutral = 1.0;
      const double len = kind < kPatterns ? 4.0 : 1.0;
      e.add(0, neutral), e.add(len, neutral, 0, menv::SingleCurve);
      e.prepare();
      if (kind < kPatterns) ls = 0, le = 1;
    }
    const bool beats = !wsPage && kind < kPatterns;
    const double xMax = beats ? std::max(4.0, std::ceil(e.length() / 4.0 - 1e-9) * 4.0) : 1.0;
    envui::Style es;
    es.bg = C.wellBg;
    es.grid = C.gridSub;
    es.gridStrong = C.gridLine;
    es.line = uc;
    es.fill = theme::withAlpha(uc, C.dark ? 0.16f : 0.14f);
    es.point = C.text;
    es.pointHot = C.hot;
    es.handle = theme::withAlpha(C.text, 0.65f);
    es.text = C.text;
    envui::Opts o;
    o.xMax = xMax;
    o.gridDiv = beats ? 4 : 8;
    o.gridEvery = 4;
    o.snapDiv = ui.snap ? (beats ? 4 : 16) : 0;
    o.yLines = 4;
    o.centreLine = add || wsPage;
    o.freeze = ui.freeze, o.step = ui.step && beats, o.slide = ui.slide;
    o.lockEnds = !beats;
    if (a11ygraph::on()) {  // K-475: how a point is read out
      o.spoken = std::string(i18n::tr("Curve")) + " " + i18n::tr(kTargetsUi[tsel]);
      if (beats)
        o.words = [](double x, double y) {
          char b[64];
          std::snprintf(b, sizeof b, "%s %.2f, %.0f %%", i18n::tr("beat"), x + 1.0, y * 100.0);
          return std::string(b);
        };
    }
    if (beats)
      o.extraMenu = [&](int i) {
        ImGui::TextDisabled("%s", i18n::tr("Loop"));
        bool ch = false;
        if (ImGui::MenuItem(i18n::tr("Set loop start here"), nullptr, ls == i)) ls = i, ch = true;
        if (ImGui::MenuItem(i18n::tr("Set loop end here"), nullptr, le == i)) le = i, ch = true;
        if (ImGui::MenuItem(i18n::tr("No loop"), nullptr, ls < 0)) ls = le = -1, ch = true;
        ImGui::Separator();
        return ch;
      };
    constexpr float envY = 60, envH = 150;
    const ImVec2 e0 = cv.p(kPad + 10, kModY + envY), e1 = cv.p(kW - kPad - 10, kModY + envY + envH);
    cv.dl->AddRect(ImVec2(e0.x - 1, e0.y - 1), ImVec2(e1.x + 1, e1.y + 1), C.wellBorder, cv.d(3.0f));
    const int r = envui::edit("##ofenv", e0, e1, e, ui.env, o, es);
    if (a11ytree::collecting() && !a11ygraph::on()) {  // K-475 A8c: the curve editor (envui::edit draws it as ##env under its id)
      ImGui::PushID("##ofenv");
      const ImGuiID envItem = ImGui::GetID("##env");
      ImGui::PopID();
      a11ytree::nodeFor(envItem, a11y::Role::Image, std::string(i18n::tr("Curve")) + " " + i18n::tr(kTargetsUi[tsel]));
    }
    if (beats && ls >= 0 && le > ls && le < e.n) {  // loop span
      const float xs = e0.x + static_cast<float>(e.x[ls] / xMax) * (e1.x - e0.x), xe = e0.x + static_cast<float>(e.x[le] / xMax) * (e1.x - e0.x);
      cv.dl->AddRectFilled(ImVec2(xs, e0.y), ImVec2(xe, e0.y + cv.d(3.0f)), theme::withAlpha(uc, 0.6f));
    }
    {
      char lb[96];
      const char* span = beats ? nullptr : wsPage ? "input across, output up" : kind == KLfo ? "one cycle" : "source 0 .. 1 across";
      if (beats) std::snprintf(lb, sizeof lb, "%s %d \xC2\xB7 %g %s%s", i18n::tr("Pattern"), iv(st, OfPattern) + 1, xMax, i18n::tr("beats"), exists ? "" : i18n::tr(" \xC2\xB7 not drawn yet: edit to use it"));
      else std::snprintf(lb, sizeof lb, "%s%s", i18n::tr(span), exists ? "" : i18n::tr(" \xC2\xB7 not drawn yet: edit to use it"));
      tag(cv, kPad + 16, kModY + envY + 4, lb, C.textDim);
    }
    if (r & envui::Changed) {
      ls = std::min(ls, e.n - 1), le = std::min(le, e.n - 1);
      const std::string data = wsPage ? replaceLine(st.data, wsKey(u), wsLine(u, e)) : replaceLine(st.data, envKey(u, tgt, kind), envLine(u, tgt, kind, e, ls, le));
      setState(a, t, st, data, "edit envelope", 0x4F46000000000000ull ^ t.key() ^ static_cast<uint64_t>(u * 1000 + tgt * 20 + (kind + 1)));
    }
    if (r & envui::Released) a.doc.endGesture();
    if (ImGui::BeginPopup("##ofenvmenu")) {
      const std::string key = wsPage ? wsKey(u) : envKey(u, tgt, kind);
      if (ImGui::MenuItem(i18n::tr("Copy"))) ui.clip = pointsText(e);
      if (ImGui::MenuItem(i18n::tr("Paste"), nullptr, false, !ui.clip.empty())) {
        const std::string line = (wsPage ? wsKey(u) + "|" : envKey(u, tgt, kind) + " 0 -1|") + ui.clip;
        setState(a, t, st, replaceLine(st.data, key, line), "paste envelope");
      }
      if (ImGui::MenuItem(i18n::tr("Reset (not drawn)"), nullptr, false, exists)) setState(a, t, st, replaceLine(st.data, key, ""), "reset envelope");
      if (beats && ImGui::BeginMenu(i18n::tr("Length"))) {
        for (double len : {1.0, 2.0, 4.0, 8.0, 16.0}) {
          char b[48];
          std::snprintf(b, sizeof b, "%g %s", len, i18n::tr("beats"));
          if (ImGui::MenuItem(b)) {
            const double sc = len / std::max(1e-6, e.length());
            for (int i = 0; i < e.n; ++i) e.x[i] *= sc;
            setState(a, t, st, replaceLine(st.data, key, envLine(u, tgt, kind, e, ls, le)), "envelope length");
          }
        }
        ImGui::EndMenu();
      }
      ImGui::EndPopup();
    }
    // the target's LFO (its curve is drawn on the LFO tab)
    const float ly = kModY + envY + envH + 10;
    if (!wsPage) {
      char lt[48];
      std::snprintf(lt, sizeof lt, "LFO \xC2\xB7 %s", i18n::tr(kTargetsUi[tsel]));
      tag(cv, kPad + 16, ly + kKnob * 0.5f - 6, lt, C.textDim, -1, true);
      knobRow(a, t, cv,
              {{lfoParam(u, tgt, LSpeed), "Speed"}, {lfoParam(u, tgt, LTension), "Tension"}, {lfoParam(u, tgt, LSkew), "Skew"},
               {lfoParam(u, tgt, LPulse), "Pulse w"}, {lfoParam(u, tgt, LPhase), "Phase"}},
              kPad + 160, ly, kW - 2 * kPad - 320, uc);
      if (!bank.env(u, tgt, KLfo)) tag(cv, kW - kPad - 16, ly + kKnob * 0.5f - 6, "runs once its curve is drawn", C.textDim, 1);
    } else {
      tag(cv, kPad + 16, ly + kKnob * 0.5f - 6, "The curve applies when the unit's shaper is on.", C.textDim);
    }
  }

  hb2::trace(t, kType, cv.p(0, hdr ? 40.0f : 0.0f).y, cv.p(0, kH).y);
  dusk::end(cv);
  ImGui::PopID();
  return true;
}

}  // namespace gl::packs::creative
