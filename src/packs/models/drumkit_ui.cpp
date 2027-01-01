// Gridline — Drum Model editor (gl.drumkit), 1000 x 584 design:
//   title band: wordmark;
//   row 1: Pads (one bank of eight: level and pan knobs beside each pad tile; click a tile to play and edit
//     it, right-click to mute) and Master (level, velocity, base note; the bank shown, 1-8 / 9-16; key mode);
//   the selected pad's name, then row 2 on eleven equal cells: Strike and pitch (hardness, click, position;
//     tune, bend, bend time), Membrane (shape, tension, spread, decay, material), Noise (level, decay, tone,
//     wires), Output (level, pan, drive, choke, mute);
//   row 3: the selected pad's modes (frequency and level of each mode, brightness = how long it rings, the
//     bend's start marked; the noise band), worked out as the engine sets them (drumkit_dsp.cpp setModes /
//     onNoteOn), and the kit's Equalizer (low, mid, high, lo-fi) with its limiter.
// The selected pad and bank are per-person view state (never in the plugin state).
#include <cmath>
#include <map>
#include "../../app/GsfLive.h"
#include "../../app/KeyLight.h"
#include "b21_ui.h"
#include "models.h"
#include "../spacefx/hb2_row.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::models {

void drawDrumModel(App& a, const PluginTarget& t, float width);

namespace {

using namespace b21;

constexpr float kW = 1000.0f, kH = 584.0f;
constexpr const char* kType = "gl.drumkit";

std::map<uint64_t, int>& selection() {
  static std::map<uint64_t, int> m;
  return m;
}
std::map<uint64_t, int>& banks() {
  static std::map<uint64_t, int> m;
  return m;
}

float pf(const PluginState& st, int k, float def = 0) { return k401fx::pv(st, k, def); }
int pi(const PluginState& st, int k, int def = 0) { return static_cast<int>(std::lround(k401fx::pv(st, k, static_cast<float>(def)))); }

// A short description of what a pad currently sounds like (UI only).
std::string padLabel(const PluginState& st, int pad) {
  const int shape = pi(st, drumPad(pad, DpShape));
  const float f = pf(st, drumPad(pad, DpFreq), 100), dec = pf(st, drumPad(pad, DpDecay), 0.4f), nz = pf(st, drumPad(pad, DpNoise));
  switch (shape) {
    case DsMembrane:
      if (nz > 0.3f) return f < 400 ? "Snare" : "Clap";
      if (f < 85) return dec > 1.2f ? "Boom" : "Kick";
      return dec > 1.2f ? "Timpani" : "Drum";
    case DsTom:
      if (f < 110) return "Low tom";
      if (f < 160) return "Mid tom";
      if (f < 260) return "High tom";
      return f < 380 ? "Conga" : "Bongo";
    case DsBar: return f > 1500 ? "Clave" : (nz > 0.1f ? "Rim" : "Wood bar");
    case DsPlate:
      if (f > 2000) return dec < 0.2f ? "Closed hat" : (dec < 1.0f ? "Open hat" : "Cymbal");
      if (nz > 0.6f && dec < 0.1f) return "Clap";
      return "Plate";
    case DsBell: return f < 900 ? "Cowbell" : "Bell";
    case DsTabla: return "Tabla";
    default: return "Pad";
  }
}

// A pad tile at design rect: click plays the pad (and selects it), right-click mutes.
void padTile(App& a, const PluginTarget& t, const Canvas& cv, const PluginState& st, int pad, int& sel, float x, float y, float w, float h, ImU32 col) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::PushID(pad);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##pad", ImVec2(p1.x - p0.x, p1.y - p0.y), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  gsf::live::item(("pads/pad[#pad:" + std::to_string(pad + 1) + "]").c_str());  // K-482 H1
  if (a11ytree::collecting()) {  // K-475 A8c: a pad, named by its number; what it sounds like and its key as the value
    const bool padMuted = pf(st, drumPad(pad, DpMute)) >= 0.5f;
    std::string v = std::string(i18n::tr(padLabel(st, pad).c_str())) + ", " + noteName(pi(st, DmBaseNote, 60) + pad);
    if (padMuted) v += std::string(", ") + i18n::tr("muted");
    a11ytree::node(a11y::Role::Button, std::string(i18n::tr("Pad")) + " " + std::to_string(pad + 1), v);
    if (pad == sel) a11ytree::states(a11y::state::Selected);
  }
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
  const int base = pi(st, DmBaseNote, 60);
  const bool muted = pf(st, drumPad(pad, DpMute)) >= 0.5f;
  // K-535: in "Pad 1 pitched" mode every key plays pad 1 (transposed), so only pad 1's tile plays; the other
  // tiles select their pad for editing without a sound.
  const bool plays = pi(st, DmKeyMode, 0) != 1 || pad == 0;
  if (ImGui::IsItemActivated() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    sel = pad;
    if (plays) a.engine.noteOn(t.owner, base + pad, 0.9f);
  }
  if (plays && ImGui::IsItemDeactivated()) a.engine.noteOff(t.owner, base + pad);
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) a.doc.setParam(t.pid(drumPad(pad, DpMute)), muted ? 0 : 1, false);
  lg::face(cv, p0, p1, pad == sel || act, hov, col);
  if (t.isChannel())
    keylight::drawFlash(cv.dl, p0, p1, cv.c.hot, keylight::flash(a, t.owner, base + pad) * (cv.c.dark ? 1.0f : 0.45f), cv.d(4.0f));
  char num[16];
  std::snprintf(num, sizeof num, "%02d", pad + 1);
  const std::string nl = noteName(base + pad);
  lg::text(cv, app().fontMono, lg::kFValue, x + 8, y + 7, pad == sel ? col : cv.c.textDim, num);
  lg::textRight(cv, app().fontMono, lg::kFValue, x + w - 8, y + 7, cv.c.textDim, nl.c_str());
  const std::string name = padLabel(st, pad);
  cv.dl->PushClipRect(p0, ImVec2(p1.x - cv.d(4.0f), p1.y), true);
  ImGui::PushFont(app().fontBold, cv.font(13.0f));
  cv.dl->AddText(cv.p(x + 8, y + 26), muted ? cv.c.textDim : cv.c.textHi, name.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  if (muted) lg::textRight(cv, app().fontMono, lg::kFValue, x + w - 8, y + 28, theme::litRole(theme::role::kMute), "MUTE");
  const float lv = std::clamp(pf(st, drumPad(pad, DpLevel), 0.8f), 0.0f, 1.0f);
  const float by = y + h - 12;
  cv.dl->AddRectFilled(cv.p(x + 8, by), cv.p(x + w - 8, by + 4), cv.c.fieldBg, cv.d(2.0f));
  cv.dl->AddRectFilled(cv.p(x + 8, by), cv.p(x + 8 + (w - 16) * lv, by + 4), muted ? cv.c.textDim : col, cv.d(2.0f));
  if (hov && plays) a.setHint(keycaps::fill(i18n::N_("Pad %s (%s, %s)   click: play and edit \xC2\xB7 right-click: mute"), {std::to_string(pad + 1), nl, name}));
  else if (hov)
    a.setHint(keycaps::fill(i18n::N_("Pad %s (%s)   click: edit (keys play pad 1 in Pad 1 pitched mode) \xC2\xB7 right-click: mute"), {std::to_string(pad + 1), name}));
  lg::geo("btn", "pad", x, y, w, h);
  ImGui::PopID();
}

// The selected pad's modes on a log-frequency axis (height = level, brightness = ring time), as the engine
// sets them: ratio 1 + (r - 1) spread, gain g / (1 + (1 - position) k 0.6), ring decay / (1 + material (ratio - 1) 2).
void modeView(const Canvas& cv, const PluginState& st, int pad, float x, float y, float w, float h, ImU32 col) {
  auto [w0, w1] = dusk::well(cv, x, y, w, h);
  const int shape = std::clamp(pi(st, drumPad(pad, DpShape)), 0, DsCount - 1);
  const double f0 = pf(st, drumPad(pad, DpFreq), 100) * std::pow(2.0, pf(st, drumPad(pad, DpTune)) / 12.0);
  const float bend = pf(st, drumPad(pad, DpBend));
  {
    static const char* shapes[DsCount] = {"membrane", "tom", "bar", "plate", "bell", "tabla"};
    const std::string right = padLabel(st, pad) + " \xC2\xB7 " + shapes[shape] + " \xC2\xB7 " + hzText(f0);
    k401fx::heading(cv, x + 10, y + 8, w - 20, "MODES", right.c_str(), col);
  }
  const double lo = 20, hi = 20000;
  const ImVec2 g0(w0.x + cv.d(10.0f), w0.y + cv.d(28.0f)), g1(w1.x - cv.d(10.0f), w1.y - cv.d(20.0f));
  auto xOf = [&](double hz) { return g0.x + static_cast<float>(std::log(hz / lo) / std::log(hi / lo)) * (g1.x - g0.x); };
  for (double m : {50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0}) {
    const float gx = xOf(m);
    cv.dl->AddLine(ImVec2(gx, g0.y), ImVec2(gx, g1.y), cv.c.gridSub, 1.0f);
    axisText(cv, ImVec2(gx, g1.y + cv.d(4.0f)), m >= 1000 ? fmt("%.0fk", m / 1000).c_str() : fmt("%.0f", m).c_str(), 0);
  }
  cv.dl->AddLine(ImVec2(g0.x, g1.y), ImVec2(g1.x, g1.y), cv.c.gridLine, 1.0f);
  const float* r = drumRatios(shape);
  const float* g = drumGains(shape);
  const float spread = pf(st, drumPad(pad, DpSpread), 1), material = pf(st, drumPad(pad, DpMaterial), 0.4f);
  const float decay = pf(st, drumPad(pad, DpDecay), 0.4f), pos = pf(st, drumPad(pad, DpPosition), 0.3f);
  const float nz = pf(st, drumPad(pad, DpNoise));
  if (nz > 0) {  // the noise band around its tone
    const double tone = pf(st, drumPad(pad, DpNoiseTone), 4000);
    const float x0 = xOf(std::max(lo, tone / 2.2)), x1 = xOf(std::min(hi, tone * 2.2));
    cv.dl->AddRectFilled(ImVec2(x0, g1.y - nz * 0.5f * (g1.y - g0.y)), ImVec2(x1, g1.y), theme::withAlpha(col, 0.18f), cv.d(3.0f));
  }
  float gmax = 0;
  for (int k = 0; k < kDrumModes; ++k) gmax = std::max(gmax, g[k] / (1.0f + (1.0f - pos) * k * 0.6f));
  for (int k = 0; k < kDrumModes; ++k) {
    const double ratio = 1.0 + (r[k] - 1.0) * spread, hz = f0 * ratio;
    if (hz >= hi || hz <= lo || ratio <= 0) continue;
    const float gain = g[k] / (1.0f + (1.0f - pos) * k * 0.6f) / std::max(1e-6f, gmax);
    const double t60 = decay / (1.0 + material * (ratio - 1.0) * 2.0);
    const float ring = static_cast<float>(std::clamp(std::log(t60 / 0.01) / std::log(4.0 / 0.01), 0.15, 1.0));
    const float bx = xOf(hz);
    cv.dl->AddLine(ImVec2(bx, g1.y), ImVec2(bx, g1.y - gain * (g1.y - g0.y)), theme::withAlpha(col, ring), cv.d(2.5f));
    if (bend != 0 && k == 0) {
      const float xb = xOf(gl::clampSafe(hz * std::pow(2.0, bend / 12.0), lo, hi));
      for (float xx = std::min(bx, xb); xx < std::max(bx, xb); xx += cv.d(6.0f)) cv.dl->AddLine(ImVec2(xx, g0.y + 2), ImVec2(xx + cv.d(3.0f), g0.y + 2), col, 1.5f);
      cv.dl->AddCircleFilled(ImVec2(xb, g0.y + 2), cv.d(3.0f), col);
    }
  }
}

}  // namespace

void drawDrumModel(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID(kType);
  hb2::trace(t, "gl.drumkit", false);  // B2 dev check: no band controls of its own
  const Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  const ImU32 padCol = theme::litRole(theme::role::kSelect), masCol = theme::litRole(theme::role::kSnap);
  const ImU32 strCol = theme::litRole(theme::role::kLfo[0]), memCol = theme::litRole(theme::role::kDraw);
  const ImU32 nzCol = theme::litRole(theme::role::kLfo[1]), outCol = theme::litRole(theme::role::kGraph), eqCol = theme::litRole(theme::role::kLfo[2]);
  int& sel = selection()[t.key()];
  sel = std::clamp(sel, 0, kDrumPads - 1);
  int& bank = banks()[t.key()];
  bank = std::clamp(bank, 0, 1);
  k401fx::titleBand(a, cv, kType, kW);

  // Row 2's grid (eleven cells) sets the columns of rows 1 and 3 too.
  constexpr float pad = 10, rowK = 70;
  const float c = (kW - 2 * kPad - 3 * kGap - 8 * pad) / 11.0f;
  const float wStrike = 3 * c + 2 * pad, wMem = 3 * c + 2 * pad, wNoise = 2 * c + 2 * pad, wOut = 3 * c + 2 * pad;
  const float xStrike = kPad, xMem = xStrike + wStrike + kGap, xNoise = xMem + wMem + kGap, xOut = xNoise + wNoise + kGap;
  auto X = [&](float cardX, int i) { return cardX + pad + c * (i + 0.5f); };

  // ---- row 1: pads | master
  {
    constexpr float y = 44, h = 204;
    const float wPads = xOut - kGap - kPad;
    card(cv, kPad, y, wPads, h, bank ? "PADS 9-16" : "PADS 1-8", padCol, "level \xC2\xB7 pan \xC2\xB7 pad");
    const float colW = (wPads - 2 * pad) / 4.0f;
    for (int i = 0; i < 8; ++i) {
      const int p = bank * 8 + i;
      const float px = kPad + pad + colW * (i % 4), py = y + kCapH + (i / 4) * 86;
      ImGui::PushID(p);
      lg::knob(a, t, cv, drumPad(p, DpLevel), px + 18, py + 2, 28, "", 36, padCol, [](double) { return std::string(); });
      gsf::live::item(("pads/pad[#pad:" + std::to_string(p + 1) + "]/level").c_str());  // GSF: the pad grid's level (the selected pad's knob is params/padNLevel)
      if (ImGui::IsItemHovered()) a.setHint(keycaps::fill(i18n::N_("Pad %s level   (drag \xC2\xB7 double-click to reset \xC2\xB7 right-click for menu)"), {std::to_string(p + 1)}));
      lg::knob(a, t, cv, drumPad(p, DpPan), px + 18, py + 46, 24, "", 36, padCol, [](double) { return std::string(); });
      gsf::live::item(("pads/pad[#pad:" + std::to_string(p + 1) + "]/pan").c_str());  // GSF: the pad grid's pan (the selected pad's knob is params/padNPan)
      if (ImGui::IsItemHovered()) a.setHint(keycaps::fill(i18n::N_("Pad %s pan   (drag \xC2\xB7 double-click to reset \xC2\xB7 right-click for menu)"), {std::to_string(p + 1)}));
      ImGui::PopID();
      padTile(a, t, cv, st, p, sel, px + 40, py, colW - 48, 78, padCol);
    }
    card(cv, xOut, y, wOut, h, "MASTER", masCol);
    const float ky = y + kCapH + 2;
    knob(a, t, cv, DmVolume, X(xOut, 0), ky, "Level", c, masCol, {}, "the kit's output level");
    knob(a, t, cv, DmVelocity, X(xOut, 1), ky, "Velocity", c, masCol, {}, "how much the note velocity changes level and hardness");
    knob(a, t, cv, DmBaseNote, X(xOut, 2), ky, "Base note", c, masCol, [](double v) { return noteName(static_cast<int>(std::lround(v))); },
         "the key that plays pad 1");
    const float sx = xOut + pad, sw = wOut - 2 * pad;
    for (int b = 0; b < 2; ++b) {
      const float bw = (sw - 4) * 0.5f;
      const bool bankHit = lg::button(cv, b ? "##bank2" : "##bank1", sx + (bw + 4) * b, y + 118, bw, kCtl, b ? "9-16" : "1-8", bank == b, "Shows this bank of pads (view only)", masCol);
      if (a11ytree::collecting()) {  // K-475 A8c: which pads the grid shows
        a11ytree::node(a11y::Role::Radio, std::string(i18n::tr("Pads")) + " " + (b ? "9-16" : "1-8"));
        if (bank == b) a11ytree::states(a11y::state::Selected);
      }
      if (bankHit) bank = b;
    }
    k401fx::combo(a, t, cv, DmKeyMode, sx, y + 160, sw, kCtl);
    hintOver(a, cv, sx, y + 160, sw, kCtl, "Keys: one pad per key from the base note, or every key plays pad 1 transposed   (click for the list \xC2\xB7 right-click for menu)");
  }

  // ---- the selected pad
  {
    const std::string ttl = "PAD " + std::to_string(sel + 1) + "  \xC2\xB7  " + lg::upper(padLabel(st, sel).c_str());
    lg::text(cv, app().fontMonoBold, lg::kFCap, kPad + 2, 256, padCol, ttl.c_str());
  }
  {
    constexpr float y = 274, h = kCapH + 2 * rowK + 6;
    const float k0 = y + kCapH + 2, k1 = k0 + rowK;
    auto P = [&](int k) { return drumPad(sel, k); };
    ImGui::PushID(1000 + sel);
    card(cv, xStrike, y, wStrike, h, "STRIKE \xC2\xB7 PITCH", strCol);
    knob(a, t, cv, P(DpMallet), X(xStrike, 0), k0, "Hardness", c, strCol, {}, "a harder mallet is a shorter, brighter strike");
    knob(a, t, cv, P(DpClick), X(xStrike, 1), k0, "Click", c, strCol, {}, "level of the strike's click");
    knob(a, t, cv, P(DpPosition), X(xStrike, 2), k0, "Position", c, strCol, {}, "where the drum is struck: the edge brings out the upper modes");
    knob(a, t, cv, P(DpTune), X(xStrike, 0), k1, "Tune", c, strCol, {}, "transposes the pad");
    knob(a, t, cv, P(DpBend), X(xStrike, 1), k1, "Bend", c, strCol, {}, "the pitch starts this far away and falls back");
    knob(a, t, cv, P(DpBendTime), X(xStrike, 2), k1, "Bend time", c, strCol, {}, "how long the pitch takes to fall back");
    card(cv, xMem, y, wMem, h, "MEMBRANE", memCol);
    {  // Shape: a field over the first two cells
      const float fx = X(xMem, 0) - c * 0.5f + 2, fw = 2 * c - 4;
      k401fx::combo(a, t, cv, P(DpShape), fx, k0 + kKnob * 0.5f - kCtl * 0.5f, fw, kCtl);
      hintOver(a, cv, fx, k0, fw, kKnob, "Shape: the set of mode ratios the pad rings with   (click for the list \xC2\xB7 right-click for menu)");
      cellLabel(cv, X(xMem, 0) + c * 0.5f, k0, 2 * c, "Shape");
    }
    knob(a, t, cv, P(DpFreq), X(xMem, 2), k0, "Tension", c, memCol, {}, "the pad's fundamental");
    knob(a, t, cv, P(DpSpread), X(xMem, 0), k1, "Spread", c, memCol, {}, "spreads the upper modes away from the fundamental");
    knob(a, t, cv, P(DpDecay), X(xMem, 1), k1, "Decay", c, memCol, {}, "ring time of the fundamental");
    knob(a, t, cv, P(DpMaterial), X(xMem, 2), k1, "Material", c, memCol, {}, "how much faster the upper modes die");
    card(cv, xNoise, y, wNoise, h, "NOISE \xC2\xB7 WIRES", nzCol);
    knob(a, t, cv, P(DpNoise), X(xNoise, 0), k0, "Level", c, nzCol, {}, "level of the noise burst");
    knob(a, t, cv, P(DpNoiseDecay), X(xNoise, 1), k0, "Decay", c, nzCol, {}, "ring time of the noise");
    knob(a, t, cv, P(DpNoiseTone), X(xNoise, 0), k1, "Tone", c, nzCol, {}, "centre of the noise band");
    knob(a, t, cv, P(DpWires), X(xNoise, 1), k1, "Wires", c, nzCol, {}, "snare wires: noise that follows the drum's level");
    card(cv, xOut, y, wOut, h, "OUTPUT", outCol);
    knob(a, t, cv, P(DpLevel), X(xOut, 0), k0, "Level", c, outCol, {}, "the pad's level");
    knob(a, t, cv, P(DpPan), X(xOut, 1), k0, "Pan", c, outCol, {}, "the pad's place in the stereo field");
    knob(a, t, cv, P(DpDrive), X(xOut, 2), k0, "Drive", c, outCol, {}, "saturation of the pad");
    knob(a, t, cv, P(DpChoke), X(xOut, 0), k1, "Choke", c, outCol, {}, "pads in the same group (1 and up) cut each other off; 0 = none");
    {  // Mute: a switch over the last two cells
      const float mx = X(xOut, 1) - c * 0.5f + 4, mw = 2 * c - 8;
      lg::toggle(a, t, cv, P(DpMute), mx, k1 + kKnob * 0.5f - kCtl * 0.5f, mw, kCtl, "Mute", outCol);
      hintOver(a, cv, mx, k1, mw, kKnob, "Mute: the pad does not play (a right-click on its tile does the same)   (click to switch \xC2\xB7 right-click for menu)");
      cellLabel(cv, X(xOut, 1) + c * 0.5f, k1, 2 * c, "Pad");
    }
    ImGui::PopID();
  }

  // ---- row 3: modes | kit equalizer
  {
    constexpr float y = 458, h = kCapH + rowK + 12;
    modeView(cv, st, sel, xStrike, y, xNoise - kGap - xStrike, h, memCol);
    const float wEq = xOut + wOut - xNoise;
    card(cv, xNoise, y, wEq, h, "KIT EQUALIZER", eqCol);
    const float cE = (wEq - 2 * pad) / 5.0f, ky = y + kCapH + 4;
    auto XE = [&](int i) { return xNoise + pad + cE * (i + 0.5f); };
    knob(a, t, cv, DmLow, XE(0), ky, "Low", cE, eqCol, {}, "low shelf of the kit");
    knob(a, t, cv, DmMid, XE(1), ky, "Mid", cE, eqCol, {}, "middle band of the kit");
    knob(a, t, cv, DmHigh, XE(2), ky, "High", cE, eqCol, {}, "high shelf of the kit");
    knob(a, t, cv, DmLofi, XE(3), ky, "Lo-fi", cE, eqCol, {}, "coarser samples for the whole kit");
    toggleCell(a, t, cv, DmLimiter, XE(4), ky, cE, "Limiter", eqCol, "Kit");
    hintOver(a, cv, XE(4) - cE * 0.5f, ky, cE, kKnob, "Limiter: keeps the whole kit's peaks under full scale   (click to switch \xC2\xB7 right-click for menu)");
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::models
