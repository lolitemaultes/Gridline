// Gridline — "dynamics" pack: Transient Split (gl.transplit) on the Dusk Grid (round 21, Option A), 740 px:
// title band; the Display card (input, transient and sustain levels over the last seconds); the Detector
// card (Sensitivity, Hold, Release, Detect) beside the Transient and Sustain cards (each: on, the level
// fader, the effect, its Mix / Tilt / A / B and Echo sync); the bottom strip (Gridline's Split, Balance,
// Drive, Mix and Gain, Stereo link, Look-ahead). With the reference engine (projects imported with it)
// every control binds that engine's stored control, as before, and Gridline's own strip controls rest.
// Overdrive / Squeeze: dist_fl_ui.cpp; Clip Dist (gl.fastdist): app/PluginEditorsK3.cpp.
#include "../../app/DuskGridUi.h"
#include "../../core/I18n.h"
#include "../flc_kit.h"
#include "../spacefx/k401fx_ui.h"
#include "../synths/synths_dusk_ui.h"
#include "dyn_widgets.h"
#include "hb2_parts.h"

namespace gl::packs::dynamics {

using namespace ui;

namespace {

namespace lg = dusk::lg;

// Captions of an effect slot's A / B controls by effect kind.
void fxLabels(int kind, const char*& a, const char*& b) {
  static const char* A[TsFxCount] = {"Drive", "Spacing", "Depth", "Depth", "Feedback", "A"};
  static const char* B[TsFxCount] = {"Tone", "Decay", "Size", "Length", C_("duration", "Time"), "B"};
  kind = std::clamp(kind, 0, TsFxCount - 1);
  a = A[kind], b = B[kind];
}

// J-45 reference engine: the slot's stored controls for an effect kind (mix, A, B; -1 = none) — saturation
// drive / warmth, bounce time / amp curve, diffusion depth / delay, delay feedback / time (synced or free).
void refSlot(const PluginState& st, int side, int kind, int& mix, int& a, int& b) {
  mix = a = b = -1;
  switch (kind) {
    case TsFxSaturate: mix = 13 + 3 * side, a = 14 + 3 * side, b = 15 + 3 * side; break;
    case TsFxBounce: mix = 19 + 3 * side, a = 21 + 3 * side, b = 20 + 3 * side; break;
    case TsFxDiffuse: mix = 7 + 3 * side, a = 8 + 3 * side, b = 9 + 3 * side; break;
    case TsFxEcho: {
      const int base = 25 + 4 * side;
      mix = base, a = base + 3, b = val(st, tsRaw(40 + side)) >= 0.5f ? base + 2 : base + 1;
      break;
    }
    default: return;
  }
  mix = tsRaw(mix), a = tsRaw(a), b = tsRaw(b);
}

// The side's level in dB (reference law: -120 + 132 n^(1/4) over n = stored / 12800), or -inf when off.
double levelDb(const PluginState& st, bool ref, int lvlP, bool on) {
  const double g = ref ? std::pow(10.0, (-120.0 + 132.0 * std::pow(std::clamp(val(st, lvlP) / 12800.0, 0.0, 1.0), 0.25)) / 20.0) : tsLevelGain(val(st, lvlP));
  return on && g > 1e-6 ? 20.0 * std::log10(g) : -1e9;
}
std::string dbText(double db) {
  if (db < -900) return i18n::tr("off");
  char b[16];
  std::snprintf(b, sizeof b, "%+.1f dB", db);
  return b;
}

// A vertical level fader: slot, the value from the bottom in `col`, a handle.
void vfader(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float cx, float y, float h, ImU32 col, bool dim) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto d = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!d || !cur) return;
  double v = *cur;
  constexpr float hw = 10, hh = 10;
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
  auto yAt = [&](float nn) { return top + len * (1.0f - nn); };
  const float sx = cv.p(cx, 0).x;
  cv.dl->AddRectFilled(ImVec2(sx - cv.d(2.0f), top), ImVec2(sx + cv.d(2.0f), top + len), cv.c.fieldBg, cv.d(2.0f));
  cv.dl->AddRect(ImVec2(sx - cv.d(2.0f), top), ImVec2(sx + cv.d(2.0f), top + len), cv.c.fieldBorder, cv.d(2.0f), 0, 1.0f);
  const ImU32 fc = dim ? theme::withAlpha(col, 0.35f) : col;
  if (n > 0.002f) cv.dl->AddRectFilled(ImVec2(sx - cv.d(1.5f), yAt(n)), ImVec2(sx + cv.d(1.5f), yAt(0)), fc);
  const ImVec2 h0(sx - cv.d(hw - 1.0f), yAt(n) - cv.d(hh * 0.5f)), h1(sx + cv.d(hw - 1.0f), yAt(n) + cv.d(hh * 0.5f));
  dusk::vgradRect(cv.dl, h0, h1, hov || act ? theme::mix(cv.c.raisedTop, cv.c.text, 0.12f) : cv.c.raisedTop, cv.c.raisedBot, cv.d(2.5f));
  cv.dl->AddRect(h0, h1, act ? col : cv.c.raisedBorder, cv.d(2.5f), 0, 1.0f);
  cv.dl->AddLine(ImVec2(h0.x + cv.d(3.0f), (h0.y + h1.y) * 0.5f), ImVec2(h1.x - cv.d(3.0f), (h0.y + h1.y) * 0.5f), fc, cv.d(2.0f));
  ImGui::PopID();
  lg::geo("knob", "level", cx - hw, y, 2 * hw, h);
}

// One side's card (0 transient, 1 sustain) at x, w wide.
void sideCard(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, int side, float x, float y, float w, float h, ImU32 tint) {
  const bool ref = val(st, TsModel) >= 0.5f;
  const int o = side * kTsSlotStride;
  const int onP = ref ? tsRaw(36 + side) : side ? TsSusOn : TsTransOn, lvlP = ref ? tsRaw(3 + side) : side ? TsRelease : TsAttack,
            tiltP = ref ? tsRaw(5 + side) : side ? TsSusTilt : TsTransTilt;
  const int syncP = ref ? tsRaw(40 + side) : side ? TsSusSync : TsTransSync;
  const bool on = val(st, onP) >= 0.5f;
  const char* name = side ? "sustain" : "transient";
  lg::card(cv, name, x, y, w, h, side ? "Sustain" : "Transient", tint, nullptr, on);
  ImGui::PushID(side);
  lg::toggle(a, t, cv, onP, x + w - lg::kPad - 60, y + 6, 60, 22, "On", tint, false, side ? "sustain on" : "transient on");
  const float P = lg::kPad, C = lg::kCtl, top = y + lg::kTitleH;
  // Level fader with its value under it.
  const float fx = x + P + 14, fh = h - lg::kTitleH - P - 34;
  vfader(a, t, cv, lvlP, fx, top, fh, tint, !on);
  {
    const std::string cap = i18n::tr("Level"), v = dbText(levelDb(st, ref, lvlP, on));
    lg::text(cv, nullptr, lg::kFLabel, fx - lg::textW(cv, nullptr, lg::kFLabel, cap.c_str()) * 0.5f, top + fh + 4, cv.c.textDim, cap.c_str());
    lg::text(cv, app().fontMono, lg::kFValue, fx - lg::textW(cv, app().fontMono, lg::kFValue, v.c_str()) * 0.5f, top + fh + 19, cv.c.text, v.c_str());
  }
  // Effect, its four controls, Echo sync.
  const int fxP = ref ? tsRaw(38 + side) : TsTransFx + o;
  const int kind = static_cast<int>(std::lround(val(st, fxP)));
  const float rx = x + P + 40, rw = x + w - P - rx;
  lg::combo(a, t, cv, fxP, rx, top, rw, C, "Effect");
  const char *la, *lb;
  fxLabels(kind, la, lb);
  int mixP = TsTransFxMix + o, aP = TsTransFxA + o, bP = TsTransFxB + o;
  if (ref) refSlot(st, side, kind, mixP, aP, bP);
  const bool none = kind == TsFxOff;
  const float cell = rw / 4, ky = top + C + 10;
  auto knob = [&](int p, int col, const char* lbl, bool dead) {
    if (p >= 0) lg::knob(a, t, cv, p, rx + cell * (col + 0.5f), ky, 30, lbl, cell, tint, {}, dead || !on);
  };
  knob(mixP, 0, "Mix", none);
  knob(tiltP, 1, "Tilt", false);
  knob(aP, 2, la, none);
  knob(bP, 3, lb, none);
  lg::toggle(a, t, cv, syncP, rx, ky + 30 + 34 + 8, rw, C, "Echo sync", tint, kind != TsFxEcho, side ? "sustain sync" : "transient sync");
  ImGui::PopID();
}

// History display: input level (dim), transient part and sustain part over the last few seconds, dB scale.
void display(App& a, const PluginTarget& t, const dusk::Canvas& cv, float x, float y, float w, float h, ImU32 cT, ImU32 cS) {
  float in = -120, tr = -120, su = -120;
  if (auto rt = runtime(a, t)) {
    in = rt->input.load();
    tr = rt->bands[0].load();
    su = rt->bands[1].load();
  }
  History& hist = history(t.key() ^ 0x54534c54ull);
  if (hist.due(60)) {
    float v[3] = {in, tr, su};
    hist.push(v, 3);
  }
  const auto wr = dusk::well(cv, x, y, w, h);
  lg::geo("display", "history", x, y, w, h);
  // K-660: the levels stand in their own strip on the right (the curves used to run through them)
  const ImVec2 p0 = wr.first, p1(wr.second.x - cv.d(30.0f), wr.second.y);
  cv.dl->PushClipRect(p0, wr.second, true);
  auto Y = [&](float db) { return p1.y - (std::clamp(db, -60.0f, 0.0f) + 60.0f) / 60.0f * (p1.y - p0.y - cv.d(8.0f)); };
  ImGui::PushFont(app().fontMono, cv.font(lg::kFCap));
  for (int db = 0; db > -60; db -= 12) {
    const float yy = Y(static_cast<float>(db));
    cv.dl->AddLine(ImVec2(p0.x + 1, yy), ImVec2(p1.x, yy), db == 0 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
    char lab[8];
    std::snprintf(lab, sizeof lab, "%d", db);
    const ImVec2 ts = gl::ui::TextSizeExact(lab);
    cv.dl->AddText(ImVec2(wr.second.x - cv.d(6.0f) - ts.x, yy - ts.y * 0.5f), cv.c.textDim, lab);
  }
  ImGui::PopFont();
  cv.dl->PushClipRect(p0, p1, true);
  const float pw = p1.x - p0.x;
  const int cols = std::min(History::N, static_cast<int>(pw / cv.d(1.5f)));
  const float dx = pw / static_cast<float>(std::max(1, cols));
  for (int i = 0; i < cols; ++i) {
    const float xx = p1.x - static_cast<float>(i + 1) * dx;
    cv.dl->AddRectFilled(ImVec2(xx, Y(hist.at(0, i))), ImVec2(xx + dx + 0.5f, p1.y), theme::withAlpha(cv.c.text, 0.14f));
  }
  for (int k = 1; k <= 2; ++k) {
    ImVec2 prev;
    for (int i = 0; i < cols; ++i) {
      const ImVec2 q(p1.x - static_cast<float>(i) * dx, Y(hist.at(k, i)));
      if (i) cv.dl->AddLine(prev, q, k == 1 ? cT : cS, cv.d(1.5f));
      prev = q;
    }
  }
  cv.dl->PopClipRect();
  cv.dl->PopClipRect();
}

// B2: the engine switch on the plugin header row (its hints as in the band).
const char* const kTsEng[2] = {i18n::N_("Gridline"), i18n::N_("Reference")};
const char* const kTsEngHint[2] = {i18n::N_("Gridline: the first split engine, older projects and the factory presets"),
                                   i18n::N_("Reference: the reference split engine, imported files, with its own set of values")};
pui::HeaderParts transplitHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  p.switchesW = hb2::total({hb2::segW(i18n::N_("Engine"), kTsEng, 2)});
  p.switches = [](App& a2, const PluginTarget& t2) {
    hb2::Row r;
    hb2::seg(a2, t2, r, TsModel, i18n::N_("Engine"), kTsEng, 2, nullptr, kTsEngHint);
  };
  return p;
}
const pui::HeaderPartsReg kTransplitHeader("gl.transplit", transplitHeader);

}  // namespace

// ===================================================================== gl.transplit
void editorTransplit(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  constexpr float kW = 740, kH = 520;
  ImGui::PushID("gl.transplit");
  // B2: under the plugin header the engine switch is on its row (transplitHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  lg::traceCanvas(cv);
  constexpr float kEngW = 200;
  const float M = lg::kM, G = lg::kGap, P = lg::kPad, C = lg::kCtl;
  const ImU32 cT = k401fx::familyColour("gl.transplit"), cS = theme::litRole(theme::role::kGraph), cDet = cv.c.textHi;
  if (!hdr) {
    packs::synths::duskx::titleBand(a, cv, "gl.transplit", 6, 0, kW - 12, kEngW);
    // The engine switch on the title band's right (the stored value is kept: older projects stay on
    // Gridline, imported files on Reference). Each engine keeps its own set of values.
    static const char* const kEng[2] = {"Gridline", "Reference"};
    static const char* const kEngHint[2] = {"the first split engine: older projects and the factory presets",
                                            "the reference split engine: imported files, with its own set of values"};
    const float ex = kW - M - kEngW, ey = 7;
    lg::seg(a, t, cv, TsModel, ex, ey, kEngW, C, kEng, 2, false, 0, false, "engine");
    const float cw = (kEngW - 4.0f) * 0.5f;
    for (int i = 0; i < 2; ++i)
      if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
          ImGui::IsMouseHoveringRect(cv.p(ex + (cw + 4.0f) * static_cast<float>(i), ey), cv.p(ex + (cw + 4.0f) * static_cast<float>(i) + cw, ey + C)))
        a.setHint(std::string(i18n::tr("Engine")) + ": " + i18n::tr(kEng[i]) + "  \xC2\xB7  " + i18n::tr(kEngHint[i]) +
                  "   (" + i18n::tr("right-click for menu") + ")");
  }
  const bool ref = val(st, TsModel) >= 0.5f;

  // ---- display
  constexpr float dy0 = 46, dh = 186;
  lg::card(cv, "display", M, dy0, kW - 2 * M, dh, "Display", cDet);
  {  // legend in the title row
    struct L { const char* n; ImU32 c; };
    const L items[3] = {{"Transient", cT}, {"Sustain", cS}, {"Input", cv.c.textDim}};
    float xx = kW - M - P;
    for (int k = 2; k >= 0; --k) {
      const char* s = i18n::tr(items[k].n);
      xx -= lg::textW(cv, nullptr, lg::kFCap, s);
      lg::text(cv, nullptr, lg::kFCap, xx, dy0 + 11, cv.c.textDim, s);
      xx -= 20;
      cv.dl->AddLine(cv.p(xx + 2, dy0 + 18), cv.p(xx + 14, dy0 + 18), items[k].c, cv.d(2.0f));
      xx -= 16;
    }
  }
  display(a, t, cv, M + P, dy0 + lg::kTitleH, kW - 2 * M - 2 * P, dh - lg::kTitleH - P, cT, cS);

  // ---- detector and the two sides
  const float ry = dy0 + dh + G, rh = 204, dw = 170, sw = (kW - 2 * M - dw - 2 * G) / 2;
  lg::card(cv, "detector", M, ry, dw, rh, "Detector", cDet);
  {
    const float cell = (dw - 2 * P) / 2, x0 = M + P, k1 = ry + lg::kTitleH, k2 = k1 + 82;
    const int sensP = ref ? tsRaw(0) : TsSensitivity;
    lg::knob(a, t, cv, sensP, x0 + cell * 0.5f, k1, 40, "Sensitivity", cell, cT, [ref](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%.0f%%", v * (ref ? 0.01 : 100.0));
      return std::string(b);
    });
    lg::knob(a, t, cv, ref ? tsRaw(1) : TsHold, x0 + cell * 1.5f, k1, 40, "Hold", cell, cT);
    lg::knob(a, t, cv, ref ? tsRaw(2) : TsReleaseShape, x0 + cell * 0.5f, k2, 40, "Release", cell, cT);
    const std::string cap = lg::upper(i18n::tr("Detect"));
    lg::text(cv, app().fontBold, lg::kFCap, x0 + cell * 1.5f - lg::textW(cv, app().fontBold, lg::kFCap, cap.c_str()) * 0.5f, k2 + 2, cv.c.textDim, cap.c_str());
    lg::combo(a, t, cv, ref ? tsRaw(35) : TsAttackShape, x0 + cell + 4, k2 + 18, cell - 4, C, nullptr);
  }
  sideCard(a, t, cv, st, 0, M + dw + G, ry, sw, rh, cT);
  sideCard(a, t, cv, st, 1, M + dw + G + sw + G, ry, sw, rh, cS);

  // ---- bottom strip
  {
    const float by = ry + rh + G, bh = kH - M - by, cy = by + (bh - C) * 0.5f;
    lg::card(cv, "strip", M, by, kW - 2 * M, bh);
    struct Small { int param; const char* cap; const char* widest; float w; };
    // K-544 (batch 4): 8 px apart, so the two switches keep their names whole ("Ster…" and "Loo…" were cut). K-536: each
    // bar takes what its own name in this language and its longest value need, and the rest of the row is shared, so
    // no name touches its value ("Mezcla", "Mixage", "Scinder" and "Ganancia" did)
    Small smalls[5] = {{TsSplitFreq, C_("crossover frequency, short", "Split"), "999.9 Hz", 0}, {TsBalance, "Bal", "-100%", 0}, {TsDrive, "Drive", "100%", 0},
                       {TsMix, "Mix", "100%", 0}, {TsGain, "Gain", "+18.0 dB", 0}};
    constexpr float kBars = 402;  // the five together, without the gaps
    float need = 0;
    for (auto& s : smalls) {
      s.w = std::ceil(lg::textW(cv, nullptr, lg::kFBody, i18n::tr(s.cap)) + lg::textW(cv, app().fontMono, lg::kFValue, s.widest)) + 2 * dusk::kBarPad + 6;
      need += s.w;
    }
    const float share = std::floor((kBars - need) / 5);
    for (auto& s : smalls) s.w += share;
    smalls[4].w += kBars - need - 5 * share;
    const auto hz = [](double v) {  // one decimal from 10 kHz up, as wide as the values below
      char b[24];
      std::snprintf(b, sizeof b, v >= 9995.0 ? "%.1f kHz" : v >= 1000.0 ? "%.2f kHz" : "%.1f Hz", v >= 1000.0 ? v / 1000.0 : v);
      return std::string(b);
    };
    float x = M + P;
    for (const auto& s : smalls) {  // Gridline's own controls (the reference engine has none of them)
      lg::valueBar(a, t, cv, s.param, x, cy, s.w, C, s.cap, cT, s.param == TsSplitFreq ? std::function<std::string(double)>(hz) : std::function<std::string(double)>{}, ref);
      x += s.w + 8;
    }
    const float tw = (kW - M - P - x - 8) / 2;
    lg::toggle(a, t, cv, ref ? tsRaw(34) : TsStereoLink, x, cy, tw, C, "Stereo link", cv.c.led, false, "stereo link");
    lg::toggle(a, t, cv, ref ? tsRaw(33) : TsLookahead, x + tw + 8, cy, tw, C, "Look-ahead", cv.c.led, false, "look-ahead");
  }
  hb2::trace(t, "gl.transplit", cv.p(0, hdr ? 40.0f : 0.0f).y, cv.p(0, kH).y);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::dynamics
