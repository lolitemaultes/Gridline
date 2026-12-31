// Gridline — Shaper editor (gl.shaper), 860 × 574 design (Dusk Grid):
//   title band;
//   the signal strip: Input (band, input, split) · Filter (type, slope, min, max, resonance, gain, envelope
//     amount) · Drive (mix, drive) · Output (mix, output); every card's switch row and knob row share one
//     baseline;
//   the step lanes (volume, cutoff, pan; level, chance, repeats; length, steps, step size, swing, curve,
//     smoothing) over the lane drawn as it plays, and the patterns (eight, copy / paste / clear, the chain of
//     sixteen slots) on a grid of sixteen slot columns;
//   the modulation column (follower, LFO to cutoff, the notes that pick the pattern), its bottom edge level
//   with the patterns card.
#include "app/PluginUI.h"
#include <map>
#include <memory>
#include "GsfLive.h"
#include "../core/I18n.h"
#include "../core/KeyCaps.h"
#include "../engine/ShaperSteps.h"
#include "DrawSmoothUi.h"
#include "DuskRowsUi.h"
#include "GraphDev.h"
#include "PluginEditorsCommon.h"
#include "../core/ClampSafe.h"

namespace gl {

using namespace pp;

namespace {

using namespace ed;

// ======================================================================= Shaper (drawn envelopes + filter)
// K-257 phase 2: lanes of up to 64 steps with their own step size and swing, per-step chance and
// repeats, 8 patterns and a chain (engine/ShaperSteps.h holds the step bank in the state text).
struct ShaperUi {
  int lane = 0;  // 0 volume, 1 cutoff, 2 pan
  int mode = 0;  // what the lane edits: 0 level, 1 chance, 2 repeats
  bool haveClip = false;
  float clipVal[shsteps::kLanes][shsteps::kSteps] = {};
  uint8_t clipChance[shsteps::kLanes][shsteps::kSteps] = {}, clipHits[shsteps::kLanes][shsteps::kSteps] = {};
};
std::map<uint64_t, ShaperUi> shaperUi;

// The parsed step bank of one plugin, refreshed when its text changes.
struct ShaperCache {
  std::string data;
  std::unique_ptr<shsteps::Bank> bank;
};
std::map<uint64_t, ShaperCache> shaperCache;
const shsteps::Bank& shaperBank(uint64_t key, const std::string& data) {
  ShaperCache& c = shaperCache[key];
  if (!c.bank || c.data != data) {
    if (!c.bank) c.bank = std::make_unique<shsteps::Bank>();
    shsteps::parse(data.c_str(), *c.bank);
    c.data = data;
  }
  return *c.bank;
}

// One undo step (drags fold by mergeKey): pattern 1's first 16 levels go to the parameters, the rest to the text.
void commitShaper(App& a, const PluginTarget& t, const PluginState& st, const shsteps::Bank& b, const char* what, uint64_t mergeKey = 0) {
  PluginState ns = st;
  for (int l = 0; l < shsteps::kLanes; ++l)
    for (int k = 0; k < kShaperPoints; ++k) {
      const size_t i = static_cast<size_t>(shsteps::laneBase(l) + k);
      if (i < ns.params.size()) ns.params[i] = b.val[0][l][k];
    }
  ns.data = shsteps::write(b);
  if (ns.params != st.params || ns.data != st.data) setPluginState(a, t, ns, what, mergeKey);
}

// A working copy of the bank with pattern 1's first 16 levels taken from the parameters.
std::unique_ptr<shsteps::Bank> shaperEdit(const PluginState& st, const shsteps::Bank& b) {
  auto e = std::make_unique<shsteps::Bank>(b);
  for (int l = 0; l < shsteps::kLanes; ++l)
    for (int k = 0; k < kShaperPoints; ++k) e->val[0][l][k] = shsteps::level(st, b, 0, l, k);
  return e;
}

// The view shows 16 steps, or the lane's length rounded up to whole groups of 16 (at most 64).
int shaperCols(int steps) { return std::clamp((steps + kShaperPoints - 1) / kShaperPoints * kShaperPoints, kShaperPoints, shsteps::kSteps); }

// The lane inside the well p .. p + sz (screen): its steps in the lane's colour, the curve as played, the
// play position; drawing across it sets the steps (one undo step per stroke).
void stepLane(App& a, const PluginTarget& t, const PluginState& st, const shsteps::Bank& bank, const ShaperUi& ui, int pat, ImVec2 p, ImVec2 sz,
              float playPh, int steps, const dusk::Canvas& cv, ImU32 col, float enginePh = -1) {
  const auto& C = cv.c;
  const int li = ui.lane;
  const bool bipolar = li == 2 && ui.mode == 0;
  ImDrawList* dl = cv.dl;
  ImGui::PushID(shsteps::laneBase(li) + 200 * ui.mode);
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton("##steps", sz);
  gsf::live::item("steps");
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Steps"), i18n::plural(steps, "%d step", "%d steps"));  // K-475 A8f: the lane's bars (pointer edits)
  const int cols = shaperCols(steps);
  const float cw = sz.x / static_cast<float>(cols);
  const float mid = bipolar ? p.y + sz.y / 2 : p.y + sz.y;
  const double tension = val(st, ShTension);
  auto lvl = [&](int k) { return pat == 0 && k < kShaperPoints ? val(st, shsteps::laneBase(li) + k, shsteps::laneDefault(li)) : bank.val[pat][li][k]; };
  auto shown = [&](int k) -> float {  // the value the mode edits, 0..1 (pan levels -1..1)
    if (ui.mode == 1) return bank.chance[pat][li][k] / 100.f;
    if (ui.mode == 2) return (bank.hits[pat][li][k] - 1) / 3.f;
    return lvl(k);
  };
  if (bipolar) dl->AddLine(ImVec2(p.x, mid), ImVec2(p.x + sz.x, mid), C.gridLine, 1.0f);
  for (int k = 0; k < cols; ++k) {
    const float v = shown(k);
    const float x0 = p.x + k * cw;
    float y = bipolar ? p.y + sz.y / 2 - v * (sz.y / 2 - 3) : p.y + sz.y - v * (sz.y - 4);
    const float pad = cw > 8 ? cv.d(1.5f) : 0.75f;
    const int chance = bank.chance[pat][li][k], hits = bank.hits[pat][li][k];
    float alpha = 0.45f + 0.45f * std::fabs(v);
    if (ui.mode == 0 && chance < 100) alpha *= 0.45f + 0.55f * chance / 100.f;  // chance: a fainter step
    if (ui.mode == 2) y = std::min(y, p.y + sz.y - 4);                         // one hit still shows a sliver
    if (k % 4 == 0) dl->AddLine(ImVec2(x0, p.y), ImVec2(x0, p.y + sz.y), k % kShaperPoints == 0 ? C.gridLine : C.gridSub);
    dl->AddRectFilled(ImVec2(x0 + pad, std::min(y, mid)), ImVec2(x0 + cw - pad, std::max(y, mid)), theme::withAlpha(col, alpha), cv.d(2.0f));
    if (ui.mode == 0 && hits > 1)  // repeats: the step split into its hits
      for (int h = 1; h < hits; ++h) {
        const float xh = x0 + cw * h / hits;
        dl->AddLine(ImVec2(xh, std::min(y, mid)), ImVec2(xh, std::max(y, mid)), C.wellBg, cv.d(1.5f));
      }
    if (ui.mode == 0 && chance < 100)  // chance: a dot over the step
      dl->AddCircleFilled(ImVec2(x0 + cw / 2, p.y + cv.d(5)), std::min(cv.d(2.2f), cw * 0.25f), C.textDim);
    if (ui.mode != 0 && cw >= cv.d(14) && (ui.mode == 1 ? chance < 100 : hits > 1)) {
      char b[8];
      std::snprintf(b, sizeof b, "%d", ui.mode == 1 ? chance : hits);
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const ImVec2 ts = ui::TextSizeExact(b);
      if (ts.x < cw - 2) dl->AddText(ImVec2(x0 + (cw - ts.x) / 2, std::max(p.y + 2, y - ts.y - 2)), C.text, b);
      ImGui::PopFont();
    }
  }
  if (steps < cols) {  // K-257: steps past the lane's own length are not played
    const float xe = p.x + steps * cw;
    dl->AddRectFilled(ImVec2(xe, p.y + 1), ImVec2(p.x + sz.x - 1, p.y + sz.y - 1), theme::withAlpha(C.wellBg, 0.8f), cv.d(2));
    dl->AddLine(ImVec2(xe, p.y), ImVec2(xe, p.y + sz.y), col, cv.d(1.5f));
  }
  if (ui.mode == 0) {  // the curve as played (tension interpolates between steps; repeats pulse)
    constexpr int np = 320;
    ImVec2 pts[np + 1];
    for (int i = 0; i <= np; ++i) {
      double f = static_cast<double>(i) / np * cols;
      if (f >= steps) f = std::fmod(f, static_cast<double>(steps));  // K-257: the lane repeats its own steps
      int k = std::min(steps - 1, static_cast<int>(f));
      double a0 = lvl(k), v = a0, fr = f - k;
      const int hits = bank.hits[pat][li][k];
      if (hits > 1) {
        const double sub = fr * hits;
        v = sub - std::floor(sub) < 0.5 ? a0 : shsteps::laneRest(li);
      } else if (std::fabs(tension) > 1e-4) {
        double b = lvl((k + 1) % steps);
        v = a0 + (b - a0) * std::pow(fr, std::pow(2.0, -tension * 3.0));
      }
      float y = bipolar ? p.y + sz.y / 2 - static_cast<float>(v) * (sz.y / 2 - 3) : p.y + sz.y - static_cast<float>(v) * (sz.y - 4);
      pts[i] = ImVec2(p.x + sz.x * i / np, y);
    }
    dl->AddPolyline(pts, np + 1, C.textHi, 0, cv.d(1.6f));
  }
  if (playPh >= 0) {
    dl->AddLine(ImVec2(p.x + playPh * sz.x, p.y), ImVec2(p.x + playPh * sz.x, p.y + sz.y), C.hot, cv.d(1.5f));
    // K-538 (--dev-input "dot shaper.play"): the playhead against where the engine reads the lane
    const float my = p.y + sz.y * 0.5f;
    const ImVec2 mid[2] = {ImVec2(p.x, my), ImVec2(p.x + sz.x, my)};
    pui::devDotSet("shaper.play", ImVec2(p.x + playPh * sz.x, my), mid, 2, enginePh >= 0);
    if (enginePh >= 0) pui::devDotWant("shaper.play", p.x + enginePh * sz.x);
  }
  {  // J-99: fast strokes fill every step between samples; steps stay raw (each is a deliberate level).
    ImGui::SetCursorScreenPos(p);
    const ImVec2 m = ImGui::GetIO().MousePos;
    const float v = bipolar ? std::clamp(1 - (m.y - p.y) / sz.y * 2, -1.0f, 1.0f) : std::clamp(1 - (m.y - p.y) / sz.y, 0.0f, 1.0f);
    float cur[shsteps::kSteps];
    for (int k = 0; k < cols; ++k) cur[k] = shown(k);
    drawui::Spec spec;
    spec.surface = "steps";
    spec.raw = true;
    spec.lo = bipolar ? -1.0f : 0.0f;
    if (const std::vector<float>* res = drawui::stroke(a, ImGui::GetItemID(), ImGui::IsItemActive(), (m.x - p.x) / sz.x, v, cur, cols, spec)) {
      auto e = shaperEdit(st, bank);
      for (int k = 0; k < cols; ++k) {
        const float r = (*res)[static_cast<size_t>(k)];
        if (ui.mode == 1) e->chance[pat][li][k] = static_cast<uint8_t>(std::clamp(std::lround(r * 100.0), 0L, 100L));
        else if (ui.mode == 2) e->hits[pat][li][k] = static_cast<uint8_t>(std::clamp(1L + std::lround(r * 3.0), 1L, 4L));
        else e->val[pat][li][k] = r;
      }
      static const char* what[3] = {"draw envelope", "draw step chance", "draw step repeats"};
      commitShaper(a, t, st, *e, what[ui.mode],
                   0x5348000000000000ull ^ t.key() ^ static_cast<uint64_t>(shsteps::laneBase(li) + 97 * ui.mode + 1000 * pat));
    }
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  if (ImGui::IsItemHovered())
    a.setHint(ui.mode == 1   ? i18n::tr("Draw each step's chance to play: drag across the steps")
              : ui.mode == 2 ? i18n::tr("Draw each step's repeats (1 to 4 hits): drag across the steps")
                             : i18n::tr("Draw: drag across the steps"));
  ImGui::PopID();
}

// The patterns card's rows on the slot grid (x0: the first slot column's left, s: slot width, gap 4): the
// eight patterns (the one shown, and played without the chain or notes) under slots 1-8, copy / paste / clear
// under slots 9-16; the chain switch in the label column and its sixteen slots.
void shaperPatterns(App& a, const PluginTarget& t, const PluginState& st, const shsteps::Bank& bank, ShaperUi& ui, int pat, int chainAt,
                    const dusk::Canvas& cv, float labelX, float labelW, float x0, float s, float y1, float y2, float h, ImU32 col) {
  const auto& C = cv.c;
  auto slotX = [&](int k) { return x0 + (s + 4.0f) * static_cast<float>(k); };
  {
    ImGui::PushFont(nullptr, cv.font(10.0f));
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(10.0f), cv.p(0, y1).y, cv.d(h));
    cv.dl->AddText(ImVec2(cv.p(labelX, 0).x, ty), C.textDim, i18n::tr("Pattern"));
    ImGui::PopFont();
  }
  for (int k = 0; k < shsteps::kPatterns; ++k) {
    ImGui::PushID(k);
    char b[4];
    std::snprintf(b, sizeof b, "%d", k + 1);
    const bool patHit = duskr::button(a, cv, "##pat", slotX(k), y1, s, h, b, pat == k, true, "Show this pattern (it plays when the chain and the notes are off)"); pui::nameParamItem(t.pid(ShPattern), k); if (patHit)
      pui::setParamValue(a, t, ShPattern, k);
    ImGui::PopID();
  }
  const float aw = (slotX(15) + s - slotX(8) - 8.0f) / 3.0f;
  const bool copyHit = duskr::button(a, cv, "##copy", slotX(8), y1, aw, h, i18n::tr("Copy"), false, true, i18n::tr("Copy this pattern's steps (every lane)")); gsf::live::item("copyPattern"); if (copyHit) {
    auto e = shaperEdit(st, bank);
    for (int l = 0; l < shsteps::kLanes; ++l)
      for (int k = 0; k < shsteps::kSteps; ++k)
        ui.clipVal[l][k] = e->val[pat][l][k], ui.clipChance[l][k] = e->chance[pat][l][k], ui.clipHits[l][k] = e->hits[pat][l][k];
    ui.haveClip = true;
  }
  if (duskr::button(a, cv, "##paste", slotX(8) + aw + 4.0f, y1, aw, h, i18n::tr("Paste"), false, ui.haveClip,
                    i18n::tr("Paste the copied steps into this pattern"))) {
    auto e = shaperEdit(st, bank);
    for (int l = 0; l < shsteps::kLanes; ++l)
      for (int k = 0; k < shsteps::kSteps; ++k)
        e->val[pat][l][k] = ui.clipVal[l][k], e->chance[pat][l][k] = ui.clipChance[l][k], e->hits[pat][l][k] = ui.clipHits[l][k];
    commitShaper(a, t, st, *e, "paste pattern");
  }
  const bool clearHit = duskr::button(a, cv, "##clear", slotX(8) + (aw + 4.0f) * 2.0f, y1, aw, h, i18n::tr("Clear"), false, true,  i18n::tr("Reset this pattern's steps (every lane)")); gsf::live::item("clearPattern"); if (clearHit) {
    auto e = shaperEdit(st, bank);
    for (int l = 0; l < shsteps::kLanes; ++l)
      for (int k = 0; k < shsteps::kSteps; ++k) e->val[pat][l][k] = shsteps::laneDefault(l), e->chance[pat][l][k] = 100, e->hits[pat][l][k] = 1;
    commitShaper(a, t, st, *e, "clear pattern");
  }
  // The chain: up to 16 slots, each playing for one Length; click a slot to pick its pattern.
  dusk::togglePill(a, t, cv, ShChain, labelX, y2, labelW, h, i18n::tr("Chain"), true, col);
  const bool chainOn = bval(st, ShChain);
  for (int k = 0; k < shsteps::kChain; ++k) {
    ImGui::PushID(100 + k);
    const ImVec2 p0 = cv.p(slotX(k), y2), p1 = cv.p(slotX(k) + s, y2 + h);
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##slot", ImVec2(p1.x - p0.x, p1.y - p0.y));
    gsf::live::item(("chain/slot[#slot:" + std::to_string(k + 1) + "]").c_str());  // K-482 H1
    const bool hov = ImGui::IsItemHovered();
    const int c = bank.chain[k];
    if (a11ytree::collecting())  // K-475 A8f: a list that picks the slot's pattern (it reads the number, or "-")
      a11ytree::node(a11y::Role::ComboBox, keycaps::fill(i18n::N_("Chain slot %s"), {std::to_string(k + 1)}),
                     c >= 0 ? keycaps::fill(i18n::N_("Pattern %s"), {std::to_string(c + 1)}) : std::string(i18n::tr("Empty")));
    const bool playing = chainOn && k == chainAt;
    cv.dl->AddRectFilled(p0, p1, playing ? theme::withAlpha(col, 0.35f) : hov ? theme::mix(C.fieldBg, C.raisedTop, 0.35f) : C.fieldBg, cv.d(3));
    cv.dl->AddRect(p0, p1, c >= 0 ? theme::withAlpha(col, chainOn ? 0.9f : 0.5f) : C.fieldBorder, cv.d(3), 0, 1.0f);
    char b[4];
    if (c >= 0) std::snprintf(b, sizeof b, "%d", c + 1);
    else std::snprintf(b, sizeof b, "-");
    ImGui::PushFont(app().fontMono, cv.font(10.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(10.0f), p0, p1, c >= 0 ? C.text : C.textDim, b);
    ImGui::PopFont();
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##chainslot");
    if (hov) {
      a.setHint(i18n::tr("Chain slot: the pattern it plays for one Length (click to pick, wheel to step)"));
      const float wh = ImGui::GetIO().MouseWheel;
      if (wh != 0) {
        auto e = shaperEdit(st, bank);
        e->chain[k] = static_cast<int8_t>(std::clamp(c + (wh > 0 ? 1 : -1), -1, shsteps::kPatterns - 1));
        commitShaper(a, t, st, *e, "chain slot", 0x5343000000000000ull ^ t.key() ^ static_cast<uint64_t>(k));
      }
    }
    if (ImGui::BeginPopup("##chainslot")) {
      auto pick = [&](int v) {
        auto e = shaperEdit(st, bank);
        e->chain[k] = static_cast<int8_t>(v);
        commitShaper(a, t, st, *e, "chain slot");
      };
      if (ImGui::MenuItem(i18n::tr("Empty"), nullptr, c < 0)) pick(-1);
      for (int q = 0; q < shsteps::kPatterns; ++q) {
        const std::string l = std::string(i18n::tr("Pattern")) + " " + std::to_string(q + 1);
        if (ImGui::MenuItem(l.c_str(), nullptr, c == q)) pick(q);
      }
      ImGui::EndPopup();
    }
    ImGui::PopID();
  }
}

void editorShaper(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  ShaperUi& ui = shaperUi[t.key()];
  const shsteps::Bank& bank = shaperBank(t.key(), st.data);
  const int pat = std::clamp(ival(st, ShPattern), 0, shsteps::kPatterns - 1);
  constexpr float kW = 860, kH = 574;
  constexpr const char* kType = "gl.shaper";
  ImGui::PushID(kType);
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const auto& C = cv.c;
  const ImU32 colIn = theme::litRole(theme::role::kGraph), colFlt = theme::litRole(theme::role::kLfo[0]), colDrv = C.danger, colOut = C.led,
              colMod = theme::litRole(theme::role::kPaint);
  const ImU32 laneCol[3] = {C.hot, colFlt, C.led};
  duskr::titleBand(a, cv, kType, 0, 0, kW);

  // ---- signal strip (y 44..174): switch row at y 74, knob row at y 106 in every card
  constexpr float kRowA = 74, kRowB = 106, kKnob = 30;
  duskr::section(cv, 12, 44, 140, 130, "INPUT", colIn);
  {
    static const char* bands[3] = {"Full", "Lows", "Highs"};
    dusk::segSwitch(a, t, cv, ShBand, 22, kRowA, 120, 22, bands, 3, 9.6f);
    const duskr::Grid g{22, 120, 8, 2};
    dusk::tintKnob(a, t, cv, ShInput, g.centre(0), kRowB, kKnob, "Input", g.colW() + 8, colIn);
    dusk::tintKnob(a, t, cv, ShBandFreq, g.centre(1), kRowB, kKnob, C_("crossover frequency", "Split"), g.colW() + 8, colIn);
  }
  duskr::section(cv, 160, 44, 340, 130, "FILTER", colFlt);
  {
    static const char* ft[9] = {"Off", "LP", "BP", "HP", "Nch", "LSh", "Pk", "HSh", "AP"};
    dusk::segSwitch(a, t, cv, ShFilter, 170, kRowA, 232, 22, ft, 9, 9.4f);
    dusk::comboField(a, t, cv, ShSlope, 410, kRowA, 80, 22);
    const duskr::Grid g{170, 320, 8, 5};
    static const int kp[5] = {ShCutMin, ShCutMax, ShReso, ShShelfGain, ShCutDepth};
    static const char* kn[5] = {"Min", "Max", "Res / BW", "Gain", "Env amt"};
    for (int i = 0; i < 5; ++i) dusk::tintKnob(a, t, cv, kp[i], g.centre(i), kRowB, kKnob, kn[i], g.colW() + 8, colFlt);
  }
  duskr::section(cv, 508, 44, 132, 130, "DRIVE", colDrv);
  dusk::valueBar(a, t, cv, ShDriveMix, 518, kRowA, 112, 22, "Mix", colDrv);
  dusk::tintKnob(a, t, cv, ShDrive, 574, kRowB, kKnob, "Drive", 112, colDrv);
  duskr::section(cv, 648, 44, 200, 130, "OUTPUT", colOut);
  dusk::valueBar(a, t, cv, ShMix, 658, kRowA, 180, 22, "Mix", colOut);
  dusk::tintKnob(a, t, cv, ShOutput, 748, kRowB, kKnob, "Output", 180, colOut);

  // ---- step lanes (x 12..640, y 182..456): two rows on a six-column grid, then the lane
  const int stepsP = ui.lane == 0 ? ShVolSteps : ui.lane == 1 ? ShCutSteps : ShPanSteps;
  const int rateP = ui.lane == 0 ? ShVolRate : ui.lane == 1 ? ShCutRate : ShPanRate;
  const int swingP = ui.lane == 0 ? ShVolSwing : ui.lane == 1 ? ShCutSwing : ShPanSwing;
  const int steps = std::clamp(ival(st, stepsP, kShaperPoints - 1) + 1, 1, kShaperMaxSteps);
  static const double beats[] = {1, 2, 4, 8, 16};
  const double lenB = beats[std::clamp(ival(st, ShLength, 2), 0, 4)];
  const int rate = std::clamp(ival(st, rateP), 0, kShaperRates - 1);
  const double stepB = rate == 0 ? lenB / kShaperPoints : kShaperRateBeats[rate];
  const int cols = shaperCols(steps);
  float playPh = -1, enginePh = -1;  // (K-538: the engine's own lane position, for the dev check)
  int chainAt = -1, playStep = -1;
  if (a.engine.playing()) {
    const double beat = a.engine.position() / std::max(1, a.doc.song().ppq);
    // K-538: where the lane reads: the engine's own position on a mixer insert, else the lane's clock with its Swing
    // (shsteps::laneStep, as the engine plays it). The plain beat / step size ran ahead of a swung step and behind
    // the next one.
    int k = 0;
    double fr = 0;
    shsteps::laneStep(beat, stepB, std::clamp(static_cast<double>(val(st, swingP)), 0.0, 1.0), steps, k, fr);
    double at = k + fr;
    if (!t.isChannel())
      if (auto rt = a.builder.effectRuntime(t.owner, t.slot)) {
        const float e = rt->bands[std::clamp(ui.lane, 0, 2)].load(std::memory_order_relaxed);
        if (e >= 0) at = gl::clampSafe(static_cast<double>(e), 0.0, static_cast<double>(steps)), enginePh = e / static_cast<float>(cols);
      }
    playPh = static_cast<float>(at / cols);
    playStep = static_cast<int>(at);
    if (bank.chainLen > 0) chainAt = static_cast<int>(static_cast<int64_t>(std::floor(beat / lenB)) % bank.chainLen);
  }
  static const char* laneNames[3] = {"Volume", "Cutoff", "Pan"};
  static const char* modeNames[3] = {"Level", "Chance", "Repeats"};
  {
    char rd[48];
    std::snprintf(rd, sizeof rd, "pattern %d", pat + 1);
    duskr::section(cv, 12, 182, 628, 274, "STEP LANES", laneCol[ui.lane], rd, laneCol[ui.lane]);
  }
  const duskr::Grid g6{22, 608, 8, 6};
  {
    const float tw = (g6.spanW(0, 1) - 8.0f) / 3.0f;
    for (int k = 0; k < 3; ++k) {
      ImGui::PushID(k);
      const bool laneHit = duskr::button(a, cv, "##lane", g6.left(0) + (tw + 4.0f) * k, 212, tw, 24, laneNames[k], ui.lane == k, true, "The lane shown and drawn"); gsf::live::item(("lane[#option:" + std::to_string(k) + "]").c_str()); if (laneHit)
        ui.lane = k;
      ImGui::PopID();
    }
    static const char* modeHints[3] = {"Draw each step's level", "Draw each step's chance to play (an export repeats exactly)",
                                       "Draw each step's repeats: 1 to 4 hits in the step"};
    const float mw = (g6.spanW(2, 3) - 8.0f) / 3.0f;
    for (int k = 0; k < 3; ++k) {
      ImGui::PushID(10 + k);
      const bool modeHit = duskr::button(a, cv, "##mode", g6.left(2) + (mw + 4.0f) * k, 212, mw, 24, modeNames[k], ui.mode == k, true, modeHints[k]); gsf::live::item(("mode[#option:" + std::to_string(k) + "]").c_str()); if (modeHit) ui.mode = k;
      ImGui::PopID();
    }
    // K-545: the bars in short words where the strip has no room for whole ones (the hint has the whole word)
    static const char* const len[5] = {"1/4", "1/2", C_("short length", "1 bar"), C_("short length", "2 bars"), C_("short length", "4 bars")};
    dusk::segSwitch(a, t, cv, ShLength, g6.left(4), 212, g6.spanW(4, 5), 24, len, 5, 9.4f);
  }
  duskr::numField(a, t, cv, stepsP, g6.left(0), 244, g6.colW(), 24, "Steps", 300.0f,
                  [](double v) { return std::to_string(static_cast<int>(std::lround(v)) + 1); });
  dusk::comboField(a, t, cv, rateP, g6.left(1), 244, g6.colW(), 24, C_("grid step", "Step"));
  dusk::valueBar(a, t, cv, swingP, g6.left(2), 244, g6.colW(), 24, "Swing", laneCol[ui.lane]);
  dusk::valueBar(a, t, cv, ShTension, g6.left(3), 244, g6.colW(), 24, "Curve", laneCol[ui.lane]);
  dusk::valueBar(a, t, cv, ShSmooth, g6.left(4), 244, g6.colW(), 24, C_("smoothing", "Smooth"), laneCol[ui.lane]);
  {
    char b[32];
    const double loopB = steps * stepB;
    if (std::fabs(loopB - std::round(loopB)) < 1e-6) std::snprintf(b, sizeof b, "%d beats", static_cast<int>(std::lround(loopB)));
    else std::snprintf(b, sizeof b, "%.2f beats", loopB);
    dusk::readout(cv, g6.left(5), 244, g6.colW(), 24, "Loop", b, 0.0f, 0);
  }
  {
    char cap[64], right[24] = "";
    std::snprintf(cap, sizeof cap, "%s  \xC2\xB7  %s  \xC2\xB7  %d STEPS", laneNames[ui.lane], modeNames[ui.mode], steps);
    for (char* c = cap; *c; ++c) *c = static_cast<char>(std::toupper(static_cast<unsigned char>(*c)));
    if (playStep >= 0) std::snprintf(right, sizeof right, "step %d", playStep + 1);
    dusk::caption(cv, 22, 278, 608, cap, right, laneCol[ui.lane]);
    auto [w0, w1] = dusk::well(cv, 22, 294, 608, 150);
    const float in = cv.d(4.0f);
    stepLane(a, t, st, bank, ui, pat, ImVec2(w0.x + in, w0.y + in), ImVec2(w1.x - w0.x - in * 2, w1.y - w0.y - in * 2), playPh, steps, cv,
             laneCol[ui.lane], enginePh);
  }

  // ---- patterns (x 12..640, y 464..562): a label column and sixteen slot columns
  duskr::section(cv, 12, 464, 628, 98, "PATTERNS", C.hot);
  shaperPatterns(a, t, st, bank, ui, pat, chainAt, cv, 22, 92, 122, 28, 494, 526, 24, C.hot);

  // ---- modulation column (x 648..848, y 182..562)
  {
    const duskr::Grid g3{658, 180, 8, 3};
    duskr::section(cv, 648, 182, 200, 102, "FOLLOWER", colMod);
    dusk::tintKnob(a, t, cv, ShFollow, g3.centre(0), 212, kKnob, "Amount", g3.colW() + 6, colMod);
    dusk::tintKnob(a, t, cv, ShFollowAtt, g3.centre(1), 212, kKnob, "Attack", g3.colW() + 6, colMod);
    dusk::tintKnob(a, t, cv, ShFollowRel, g3.centre(2), 212, kKnob, "Release", g3.colW() + 6, colMod);
  }
  {
    const duskr::Grid g2{658, 180, 8, 2};
    duskr::section(cv, 648, 292, 200, 132, "LFO TO CUTOFF", colFlt);
    dusk::tintKnob(a, t, cv, ShLfoAmt, g2.centre(0), 322, kKnob, "Amount", g2.colW(), colFlt);
    dusk::tintKnob(a, t, cv, ShLfoRate, g2.centre(1), 322, kKnob, "Rate", g2.colW(), colFlt);
    static const char* lsh[4] = {"Sine", "Tri", "Saw", "Square"};
    dusk::segSwitch(a, t, cv, ShLfoShape, 658, 390, 180, 22, lsh, 4, 9.6f);
  }
  {
    // Notes that pick the pattern (the first note picks pattern 1, the seven above it the others).
    duskr::section(cv, 648, 432, 200, 130, "PATTERN NOTES", C.hot);
    dusk::comboField(a, t, cv, ShNoteSrc, 658, 462, 180, 24, "Source");
    duskr::numField(a, t, cv, ShNoteBase, 658, 494, 180, 24, "From", 600.0f, [](double v) {
      static const char* n[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
      const int k = static_cast<int>(std::lround(v));
      return std::string(n[((k % 12) + 12) % 12]) + std::to_string(k / 12 - 1);
    });
    if (ival(st, ShNoteSrc) == 1)
      duskr::numField(a, t, cv, ShNotePort, 658, 526, 180, 24, "Port", 600.0f,
                      [](double v) { return v < -0.5 ? std::string("any") : std::to_string(static_cast<int>(std::lround(v))); });
    else
      duskr::noteField(cv, 658, 526, 180, 24, "Port", "with MIDI Out ports");
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace

bool drawMiscEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st) return false;
  if (st->type != "gl.shaper") return false;
  editorShaper(a, t, width);
  return true;
}

}  // namespace gl
