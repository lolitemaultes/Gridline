// Gridline — "models" pack: Membrane Kit editor (gl.membranekit), 1096 x 730 design:
//   title band: wordmark; the selected channel and the kit's name;
//   row 1: Channels (one bank of eight: volume and pan knobs, the pad tile (click to play and edit the
//     channel), mute and solo) and Master (level, swing; the bank shown, 1-8 / 9-16; the selected channel's key);
//   row 2: the selected channel's drum model on the same fourteen-column grid as Membrane Pad's
//     (membrane_ui.cpp; the kit plays the modal engine);
//   row 3: the sequencer: pattern 1-16, the pattern's start key and length, the page of 16 steps shown, and the
//     selected channel's steps (on / off; velocity drawn under each), with the step being played lit; edits
//     go to the pattern data as one undo step each;
//   row 4: Equalizer (on, eight bands) and Limiter (on, gain, release) on one row of twelve cells.
// The reserved parameters of the reference layout (one per channel, two of the kit) have no control. The
// selected channel, bank, pattern and page are per-person view state (never in the plugin state).
#include "../../app/LayoutAudit.h"
#include <cmath>
#include <map>
#include "../../app/GsfLive.h"
#include "../../core/KeyCaps.h"
#include "../../app/KeyLight.h"
#include "drums.h"
#include "../spacefx/hb2_row.h"
#include "membrane_ui.h"
#include "../../core/KeyCaps.h"
#include "stepper_ui.h"

namespace gl::packs::models {

void drawMembraneKitB21(App& a, const PluginTarget& t, float width);

namespace {
// K-544: a view picker (one of N, plugin view state, not a parameter) as one segmented control: one track, joined
// segments, the chosen one tinted. `path` (GSF item path prefix) gets the index + `base` and "]". `spoken` (K-475 A8f):
// the segment's name for screen readers, a whole format its label goes into ("Pattern %s").
void pickSeg(const dusk::Canvas& cv, const char* id, float x, float y, float w, int n, int* cur, ImU32 col, const char* hint,
             const char* path, int base, const char* const* labels = nullptr, const char* spoken = nullptr) {
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + dusk::lg::kCtl);
  dusk::segTrack(cv, ta, tb);
  for (int k = 0; k < n; ++k) {
    const std::string sid = std::string(id) + std::to_string(k), lb = labels ? std::string(labels[k]) : std::to_string(k + 1);
    ImVec2 c0, c1;
    ui::face::segmentRect(ta, tb, n, k, 0.0f, &c0, &c1);
    ImGui::SetCursorScreenPos(c0);
    const bool hit = ImGui::InvisibleButton(sid.c_str(), ImVec2(std::max(1.0f, c1.x - c0.x), std::max(1.0f, c1.y - c0.y)));
    if (path) gsf::live::item((std::string(path) + std::to_string(k + base) + "]").c_str());
    if (a11ytree::collecting()) {
      a11ytree::node(a11y::Role::Radio, spoken ? keycaps::fill(spoken, {lb}) : std::string(i18n::tr(lb.c_str())));
      if (*cur == k) a11ytree::states(a11y::state::Selected);
    }
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    if (hov && hint) app().setHint(i18n::tr(hint));
    dusk::segInTrack(cv, ta, tb, n, k, *cur == k, hov, held, false, col, i18n::tr(lb.c_str()), 10.0f, "membranekit::pickSeg");
    if (hit) *cur = k;
  }
}


using namespace dr;
using namespace b21;

constexpr float kW = 1096.0f, kH = 730.0f;
constexpr const char* kType = "gl.membranekit";

struct KitUi {
  int sel = 0, bank = 0, pattern = 0, page = 0;
};
std::map<uint64_t, KitUi>& kitUi() {
  static std::map<uint64_t, KitUi> m;
  return m;
}

std::string channelName(const KitData& d, int ch) {
  return d.padName[ch].empty() || d.padName[ch] == "..." ? "Channel " + std::to_string(ch + 1) : d.padName[ch];
}

// The band's read-out: the selected channel and the kit's name (right-aligned at the right margin, y 13).
std::string kitReadout(const KitData& d, const KitUi& u) {
  return "Channel " + std::to_string(u.sel + 1) + " \xC2\xB7 " + (d.padName[u.sel].empty() || d.padName[u.sel] == "..." ? std::string("unnamed") : d.padName[u.sel]) +
         "    kit: " + (d.kitName.empty() ? std::string("user kit") : d.kitName);
}
// B2: the read-out on the plugin header row.
pui::HeaderParts kitHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return p;
  KitData d;
  decodeKitData(sp->data, d);
  KitUi u = kitUi()[t.key()];
  u.sel = std::clamp(u.sel, 0, kKitPads - 1);
  const std::string ro = kitReadout(d, u);
  const float rw = lg::textW(hb2::rowCanvas(0, 0, kCtl), app().fontMono, lg::kFValue, ro.c_str());
  hb2::Row()
      .slot(kW - kPad - 2 - rw, kW - kPad - 2, 7, kCtl,
            [ro](App&, const PluginTarget&, const Canvas& cv) { lg::textRight(cv, app().fontMono, lg::kFValue, kW - kPad - 2, 13, cv.c.textDim, ro.c_str()); })
      .into(p);
  return p;
}
const pui::HeaderPartsReg kKitHeader(kType, kitHeader);

}  // namespace

void drawMembraneKitB21(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  KitData d;
  decodeKitData(st.data, d);
  ImGui::PushID(kType);
  // B2: under the plugin header the read-out is on its row (kitHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, kType, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  lg::traceCanvas(cv);
  KitUi& u = kitUi()[t.key()];
  u.sel = std::clamp(u.sel, 0, kKitPads - 1);
  u.bank = std::clamp(u.bank, 0, 1);
  u.pattern = std::clamp(u.pattern, 0, kKitPatterns - 1);
  u.page = std::clamp(u.page, 0, 3);
  const ImU32 chCol = theme::litRole(theme::role::kSelect), masCol = theme::litRole(theme::role::kSnap), seqCol = theme::litRole(theme::role::kDraw);
  const ImU32 eqCol = theme::litRole(theme::role::kLfo[2]), limCol = theme::litRole(theme::role::kLfo[1]);
  auto pct = [](double v) { return pctText(v); };

  // ---- title band: selected channel, kit name
  {
    const std::string ro = kitReadout(d, u);
    const float rw = lg::textW(cv, app().fontMono, lg::kFValue, ro.c_str());
    k401fx::titleBand(a, cv, kType, kW, hdr ? 0 : rw + 24);
    if (!hdr) lg::textRight(cv, app().fontMono, lg::kFValue, kW - kPad - 2, 13, cv.c.textDim, ro.c_str());
  }

  // The model row's grid (fourteen cells, membrane_ui.cpp) sets row 1's master column.
  constexpr float pad = 10;
  const float c14 = (kW - 2 * kPad - 7 * kGap - 16 * pad) / 14.0f;
  const float wMaster = 3 * c14 + 2 * pad, xMaster = kW - kPad - wMaster;

  // ---- row 1: channels | master
  {
    constexpr float y = 44, h = 158;
    const float wCh = xMaster - kGap - kPad;
    card(cv, kPad, y, wCh, h, u.bank ? "CHANNELS 9-16" : "CHANNELS 1-8", chCol, "volume \xC2\xB7 pan \xC2\xB7 pad \xC2\xB7 mute \xC2\xB7 solo");
    const float colW = (wCh - 2 * pad) / 4.0f;
    for (int i = 0; i < 8; ++i) {
      const int ch = u.bank * 8 + i;
      const float px = kPad + pad + colW * (i % 4), py = y + kCapH + (i / 4) * 64;
      ImGui::PushID(ch);
      lg::knob(a, t, cv, kitPad(ch, KpVolume), px + 18, py, 28, "", 36, chCol, [](double) { return std::string(); });
      if (ImGui::IsItemHovered()) a.setHint(keycaps::fill(i18n::N_("Channel %s volume   (drag \xC2\xB7 double-click to reset \xC2\xB7 right-click for menu)"), {std::to_string(ch + 1)}));
      lg::knob(a, t, cv, kitPad(ch, KpPan), px + 18, py + 32, 22, "", 36, chCol, [](double) { return std::string(); });
      if (ImGui::IsItemHovered()) a.setHint(keycaps::fill(i18n::N_("Channel %s pan   (drag \xC2\xB7 double-click to reset \xC2\xB7 right-click for menu)"), {std::to_string(ch + 1)}));
      // Pad tile: click plays the channel's key and selects it.
      const float tx = px + 40, tw = colW - 40 - 8 - 40 - 6, th = 56;
      const int key = static_cast<int>(std::lround(k401fx::pv(st, kitPad(ch, KpKey), static_cast<float>(60 + ch))));
      {
        const ImVec2 p0 = cv.p(tx, py), p1 = cv.p(tx + tw, py + th);
        ImGui::SetCursorScreenPos(p0);
        ImGui::InvisibleButton("##play", ImVec2(p1.x - p0.x, p1.y - p0.y));
        gsf::live::item(("channels/channel[#pad:" + std::to_string(ch + 1) + "]/play").c_str());  // K-482 H1: the pad tile
        const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
        lg::face(cv, p0, p1, u.sel == ch || act, hov, chCol);
        if (t.isChannel()) keylight::drawFlash(cv.dl, p0, p1, cv.c.hot, keylight::flash(a, t.owner, key) * (cv.c.dark ? 1.0f : 0.45f), cv.d(4.0f));
        if (ImGui::IsItemActivated()) {
          u.sel = ch;
          a.engine.noteOn(t.owner, key, 0.9f);
        }
        if (ImGui::IsItemDeactivated()) a.engine.noteOff(t.owner, key);
        const std::string num = std::to_string(ch + 1), kn = noteName(key), nm = channelName(d, ch);
        const bool muted = k401fx::bv(st, kitPad(ch, KpMute), false);
        if (a11ytree::collecting()) {  // K-475 A8f: plays the channel while held and shows it; its name and key as the value
          a11ytree::node(a11y::Role::Button, keycaps::fill(i18n::N_("Channel %s"), {num}), nm + ", " + kn + (muted ? std::string(", ") + i18n::tr("muted") : std::string()));
          if (u.sel == ch) a11ytree::states(a11y::state::Selected);
        }
        lg::text(cv, app().fontMono, lg::kFValue, tx + 8, py + 7, u.sel == ch ? chCol : cv.c.textDim, num.c_str());
        lg::textRight(cv, app().fontMono, lg::kFValue, tx + tw - 8, py + 7, cv.c.textDim, kn.c_str());
        cv.dl->PushClipRect(p0, ImVec2(p1.x - cv.d(4.0f), p1.y), true);
        ImGui::PushFont(app().fontBold, cv.font(13.0f));
        cv.dl->AddText(cv.p(tx + 8, py + th - 26), muted ? cv.c.textDim : cv.c.textHi, nm.c_str());
        ImGui::PopFont();
        cv.dl->PopClipRect();
        if (hov) a.setHint(keycaps::fill(i18n::N_("Channel %s (%s, %s)   click: play and edit"), {num, kn, nm}));
        lg::geo("btn", "pad", tx, py, tw, th);
      }
      const float mx = tx + tw + 6;
      lg::toggle(a, t, cv, kitPad(ch, KpMute), mx, py + 2, 40, 24, "M", chCol);
      hintOver(a, cv, mx, py + 2, 40, 24, fmt("Channel %.0f mute", ch + 1) + "   (click to switch \xC2\xB7 right-click for menu)");
      lg::toggle(a, t, cv, kitPad(ch, KpSolo), mx, py + th - 2 - 24, 40, 24, "S", chCol);
      hintOver(a, cv, mx, py + th - 2 - 24, 40, 24, fmt("Channel %.0f solo", ch + 1) + "   (click to switch \xC2\xB7 right-click for menu)");
      ImGui::PopID();
    }
    card(cv, xMaster, y, wMaster, h, "MASTER", masCol);
    const float ky = y + kCapH + 2;
    auto X = [&](int i) { return xMaster + pad + c14 * (i + 0.5f); };
    knob(a, t, cv, KmLevel, X(0), ky, "Level", c14, masCol, [](double v) { return fmt("%+.1f dB", 32.0 * v - 18.06); }, "the kit's output level");
    knob(a, t, cv, KmSwing, X(1), ky, "Swing", c14, masCol, pct, "delays every second step of the sequencer");
    knob(a, t, cv, kitPad(u.sel, KpKey), X(2), ky, "Key", c14, masCol, [](double v) { return noteName(static_cast<int>(std::lround(v))); },
         "the key that plays the selected channel");
    const float sx = xMaster + pad, sw = wMaster - 2 * pad, bw = (sw - 4) * 0.5f;
    (void)bw;
    static const char* kBank[2] = {"1-8", "9-16"};
    pickSeg(cv, "##bank", sx, y + 112, sw, 2, &u.bank, masCol, "Shows this bank of channels (view only)", nullptr, 0, kBank, i18n::N_("Channels %s"));  // K-544: one of two
  }

  // ---- row 2: the selected channel's model
  {
    constexpr float y = 210;
    ImGui::PushID(2000 + u.sel);
    drawMembraneModel(a, t, cv, st, kitPad(u.sel, KpModel), kPad, y, kW - 2 * kPad, false);
    ImGui::PopID();
  }

  // ---- row 3: sequencer
  {
    constexpr float y = 486, h = 120;
    KitPattern& P = d.pattern[u.pattern];
    {
      char right[96];
      std::snprintf(right, sizeof right, "channel %d \xC2\xB7 pattern %d \xC2\xB7 %d steps", u.sel + 1, u.pattern + 1, P.length);
      card(cv, kPad, y, kW - 2 * kPad, h, "SEQUENCER", seqCol, right);
    }
    bool changed = false;
    const float cy = y + kCapH, x0 = kPad + pad;
    float x = x0;
    lg::text(cv, nullptr, lg::kFLabel, x, cy + 6, cv.c.textDim, i18n::tr("Pattern"));
    x += lg::textW(cv, nullptr, lg::kFLabel, i18n::tr("Pattern")) + 8;
    pickSeg(cv, "##pat", x, cy, 28.0f * kKitPatterns - 4.0f, kKitPatterns, &u.pattern, seqCol, "Shows and edits this pattern (view only)",
            "patterns/pattern[#pattern:", 1, nullptr, i18n::N_("Pattern %s"));
    x += 28 * kKitPatterns + 12;
    lg::text(cv, nullptr, lg::kFLabel, x, cy + 6, cv.c.textDim, i18n::tr("Key"));
    x += lg::textW(cv, nullptr, lg::kFLabel, i18n::tr("Key")) + 8;
    {  // K-544 (coordinator review): < key > is one stepper control, drawn as one
      const std::string kn = P.key < 0 ? "--" : noteName(P.key);
      const int st = stepper(cv, "##key", x, cy, 24, 48, kCtl, kn.c_str(), "The pattern's start key a semitone down (below the lowest: none)",
                             "The pattern's start key a semitone up", "The key that starts this pattern (-- = none)");
      gsf::live::item("startKey");
      if (st < 0) P.key = P.key <= 0 ? -1 : P.key - 1, changed = true;
      if (st > 0) P.key = std::min(127, P.key < 0 ? 60 : P.key + 1), changed = true;
    }
    x += 96 + 12;
    lg::text(cv, nullptr, lg::kFLabel, x, cy + 6, cv.c.textDim, i18n::tr("Length"));
    x += lg::textW(cv, nullptr, lg::kFLabel, i18n::tr("Length")) + 8;
    {  // K-544: < length > is one stepper control, drawn as one
      const std::string ln = std::to_string(P.length);
      const int st = stepper(cv, "##len", x, cy, 24, 40, kCtl, ln.c_str(), "One step fewer", "One step more", "Steps the pattern plays (0 = unused)");
      gsf::live::item("length");
      if (st < 0) P.length = std::max(0, P.length - 1), changed = true;
      if (st > 0) P.length = std::min(kKitSteps, P.length + 1), changed = true;
    }
    {  // pages of 16 steps, right-aligned
      const float px = kW - kPad - pad - 4 * 28 + 4;
      pickSeg(cv, "##pg", px, cy, 4 * 28.0f - 4.0f, 4, &u.page, seqCol, "Shows steps of this page (view only)", "pages/page[#option:", 0, nullptr, i18n::N_("Page %s"));  // K-544
      lg::textRight(cv, nullptr, lg::kFLabel, px - 8, cy + 6, cv.c.textDim, i18n::tr("Page"));
    }
    // Steps: 16 columns across the card.
    const float gy = cy + kCtl + 10, colW = (kW - 2 * kPad - 2 * pad) / 16.0f, cw = colW - 6;
    int playing = -1;
    if (t.isChannel())
      if (auto rt = a.builder.channelRuntime(t.owner); rt && rt->gen) playing = rt->gen->displayStep();
    for (int s = 0; s < 16; ++s) {
      const int step = u.page * 16 + s;
      uint8_t& cell = P.cell[u.sel][step];
      const bool on = (cell & 0x80) != 0;
      const float sx = x0 + colW * s;
      const std::string id = "##st" + std::to_string(s), lb = std::to_string(step + 1);
      audit::nextGridCell();  // K-544: the step row is a cell grid, not a button row
      const bool stHit = lg::button(cv, id.c_str(), sx, gy, cw, 32, lb.c_str(), on, "Step on / off for the selected channel", seqCol); gsf::live::item(("steps/step[#step:" + std::to_string(step + 1) + "]").c_str());
      if (a11ytree::collecting()) {  // K-475 A8f: a cell of the step grid (it reads its number)
        a11ytree::node(a11y::Role::Toggle, keycaps::fill(i18n::N_("Step %s"), {lb}));
        if (on) a11ytree::states(a11y::state::Pressed);
      }
      if (stHit) {
        cell = static_cast<uint8_t>(on ? (cell & 0x7F) : (cell | 0x80));
        changed = true;
      }
      if (step == playing) cv.dl->AddRect(cv.p(sx - 2, gy - 2), cv.p(sx + cw + 2, gy + 34), theme::withAlpha(seqCol, 0.9f), cv.d(4.0f), 0, 1.5f);
      // Velocity under the step (dim past the pattern's length).
      const float vy = gy + 38, vw = cw * static_cast<float>(cell & 0x7F) / 127.0f;
      cv.dl->AddRectFilled(cv.p(sx, vy), cv.p(sx + cw, vy + 6), cv.c.fieldBg, cv.d(2.0f));
      if (vw > 0) cv.dl->AddRectFilled(cv.p(sx, vy), cv.p(sx + vw, vy + 6), step < P.length ? seqCol : theme::withAlpha(cv.c.textDim, 0.4f), cv.d(2.0f));
    }
    if (changed) {
      PluginState ns = st;
      ns.data = encodeKitData(d);
      setPluginState(a, t, ns, "edit drum pattern");
    }
  }

  // ---- row 4: equalizer 9 | limiter 3
  {
    constexpr float y = 614, h = kCapH + 70 + 4;
    const float c = (kW - 2 * kPad - kGap - 4 * pad) / 12.0f, ky = y + kCapH + 4;
    const float wEq = 9 * c + 2 * pad, xLim = kPad + wEq + kGap;
    card(cv, kPad, y, wEq, h, "EQUALIZER", eqCol);
    auto X = [&](float cardX, int i) { return cardX + pad + c * (i + 0.5f); };
    toggleCell(a, t, cv, KmEqOn, X(kPad, 0), ky, c, "EQ", eqCol, "On");
    hintOver(a, cv, X(kPad, 0) - c * 0.5f, ky, c, kKnob, "Equalizer on   (click to switch \xC2\xB7 right-click for menu)");
    static const char* bands[8] = {"60", "150", "400", "1k", "2.4k", "5k", "9k", "14k"};
    for (int k = 0; k < 8; ++k)
      knob(a, t, cv, KmEq1 + k, X(kPad, k + 1), ky, bands[k], c, eqCol, [](double v) { return fmt("%+.1f dB", (v - 0.5) * 24.0); },
           "a peak band of the kit's equalizer (Hz)");
    card(cv, xLim, y, 3 * c + 2 * pad, h, "LIMITER", limCol);
    toggleCell(a, t, cv, KmLimiter, X(xLim, 0), ky, c, "Limit", limCol, "On");
    hintOver(a, cv, X(xLim, 0) - c * 0.5f, ky, c, kKnob, "Limiter on   (click to switch \xC2\xB7 right-click for menu)");
    knob(a, t, cv, KmLimGain, X(xLim, 1), ky, "Gain", c, limCol, [](double v) { return fmt("%+.1f dB", 30.0 * v); }, "gain into the limiter");
    knob(a, t, cv, KmLimRelease, X(xLim, 2), ky, "Release", c, limCol, [](double v) { return secText(0.01 * std::pow(100.0, v)); }, "how fast the limiter lets go");
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::models
