// Gridline — Shuttle (gl.timegate) K-401 Batch 8 Option A Dusk Grid makeover:
//   Dual-Lane Beat Timeline, 36x2 Slot Matrix & 16-Step Quick-Gate Console (1020 x 614).
//
// Preserves all 41 real C++ parameters and full 36 Time + 36 Volume GB2 slot banks:
//   Top bar       HOLD pad, live Time/Volume slot chips, Note Triggers toggle, Engine badge,
//                 host tempo/meter readout, and live L/R output meters
//   Left column   Time Slots (1-36) & Volume Slots (1-36) mini-envelope banks (3 pages x 12)
//                 above Sound, Sync & Engine Options (Trigger Sync, Declick, Run Stopped,
//                 Remove DC, Att Compensate, HQ Resampling, Legacy/Reference, Law 1/2, Ref Att/Rel/Scr)
//   Center hero   Time / Volume / Dual synchronized 4-beat timeline with dedicated shaded lane
//                 headers, interactive envui::edit envelopes, 2-pole smoothed Volume curve overlay,
//                 unified cyan playhead, Snap/Step/Slide/Freeze/Len/Edit toolbar, and per-slot
//                 playback footer (Link, Key-Held, One-Shot, Force Hold, Pos Sync, Slot Trig)
//   Right rail    6-dial Mix & Smoothing tower (Time Mix, Vol Mix, Vol Attack, Vol Release, Tension, Scratch)
//   Bottom right  Quick Time Effect (8 modes), Step Gate toggle, interactive 16-Step Rhythmic Gate
//                 pad strip, Gate Smoothing, Master Dry/Wet Mix, and live Active Steps bar;
//                 K-504: Follow Kerf row (link switch, Kerf picker, Gate Open, what it follows)
//
// 100% theme::pal() / theme::litRole() compliant — zero hardcoded colour literals, crisp in
// both Studio Dark and Studio Light.
#include "ButtonFace.h"
#include "ToggleLog.h"
#include "app/PluginUI.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include "GsfLive.h"
#include "GraphDev.h"
#include "../core/I18n.h"
#include "../engine/Program.h"
#include "../engine/ShuttleKerf.h"
#include "../engine/TimeGateSlots.h"
#include "DuskGridUi.h"
#include "EnvEditor.h"
#include "LayoutAudit.h"
#include "GraphDev.h"
#include "PluginEditorsCommon.h"
#include "PluginSkin.h"
#include "../core/ClampSafe.h"
#include "../core/KeyCaps.h"

namespace gl {

namespace {

using namespace ed;

struct GbUi {
  bool init = false;
  int viewMode = 2;       // 0 = Time only, 1 = Volume only, 2 = Dual synced lanes
  int activeLane = 0;     // 0 = Time, 1 = Volume (target of Len / Edit / Footer)
  int edit[2] = {0, 0};   // focused slot per lane (0-based, 0..35)
  int page[2] = {0, 0};   // bank page per lane (0: 1-12, 1: 13-24, 2: 25-36)
  int lastSel[2] = {-1, -1};  // tracks external preset/automation slot changes
  int snap = 1;           // 0 off, 1 1/16, 2 1/12, 3 1/8, 4 1/6, 5 1/4, 6 1/3 beat
  bool step = false, slide = false, freeze = false;
  envui::State envT, envV;
  char rename[32] = {};
  int renameBank = -1, renameSlot = -1;
  std::string clip;
  int gatePaintVal = -1;  // drag-painting across 16-step gate pads
};
std::map<uint64_t, GbUi> gbUi;

struct GbCache {
  std::string data;
  std::unique_ptr<tg::Bank> bank;
};
std::map<uint64_t, GbCache> gbCache;

tg::Bank& bankFor(uint64_t key, const std::string& data) {
  GbCache& c = gbCache[key];
  if (!c.bank || c.data != data) {
    if (!c.bank) c.bank = std::make_unique<tg::Bank>();
    tg::factory(*c.bank);
    tg::parse(data.c_str(), *c.bank);
    c.data = data;
  }
  return *c.bank;
}

const double kSnapDiv[7] = {0, 16, 12, 8, 6, 4, 3};

void commitSlot(App& a, const PluginTarget& t, const PluginState& st, bool vol, int k, const tg::Slot& s, const char* what) {
  PluginState ns = st;
  ns.data = tg::replaceSlot(st.data, vol ? 'V' : 'T', k, s);
  setPluginState(a, t, ns, what, 0x4742000000000000ull ^ t.key() ^ static_cast<uint64_t>(k + (vol ? 64 : 0)));
}

void drawStripeCard(const dusk::Canvas& cv, float x, float y, float w, float h, ImU32 stripeCol, bool selected = false) {
  dusk::card(cv, x, y, w, h, selected);
  const ImVec2 p0 = cv.p(x + 1.0f, y + 1.0f);
  const ImVec2 p1 = cv.p(x + w - 1.0f, y + 3.0f);
  cv.dl->AddRectFilled(p0, p1, theme::withAlpha(stripeCol, cv.c.dark ? 0.85f : 0.90f), cv.d(2.0f), ImDrawFlags_RoundCornersTop);
}

void drawMiniEnv(const dusk::Canvas& cv, const tg::Slot& sl, ImVec2 p0, ImVec2 p1, ImU32 col, float fillA, float lineA) {
  constexpr int N = 36;
  ImVec2 pts[N];
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  for (int i = 0; i < N; ++i) {
    const double x = static_cast<double>(sl.len) * i / (N - 1.0);
    const double y = std::clamp(sl.eval(x), 0.0, 1.0);
    pts[i] = ImVec2(p0.x + w * i / (N - 1.0f), p1.y - static_cast<float>(y) * h);
  }
  if (fillA > 0.0f) dusk::fillUnder(cv.dl, pts, N, p1.y, col, fillA, 0.02f, p0.y);
  cv.dl->AddPolyline(pts, N, theme::withAlpha(col, lineA), 0, std::max(1.0f, cv.d(1.1f)));
}

std::string fmtMsShort(double sec) {
  char b[32];
  const double ms = sec * 1000.0;
  if (ms >= 100.0) std::snprintf(b, sizeof b, "%.0f ms", ms);
  else if (ms >= 10.0) std::snprintf(b, sizeof b, "%.1f ms", ms);
  else std::snprintf(b, sizeof b, "%.2f ms", ms);
  return b;
}

std::string fmtBeatsShort(double bt) {
  char b[32];
  if (std::fabs(bt) < 0.05) std::snprintf(b, sizeof b, "0.0 bt");
  else std::snprintf(b, sizeof b, "%+.1f bt", bt);
  return b;
}

std::string fmtPctInt(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
  return b;
}

std::string fmtSignedPct(double v) {
  char b[24];
  const int p = static_cast<int>(std::lround(v * 100.0));
  if (p == 0) std::snprintf(b, sizeof b, "0%%");
  else std::snprintf(b, sizeof b, "%+d%%", p);
  return b;
}

std::string fmtIntVal(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%d", static_cast<int>(std::lround(v)));
  return b;
}

std::string fmtDec2(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%.2f", v);
  return b;
}

}  // namespace

void editorGrossBeat(App& a, const PluginTarget& t, float width) {
  using namespace pp;
  const PluginState st = *t.state(a.doc.song());
  GbUi& ui = gbUi[t.key()];
  tg::Bank& bank = bankFor(t.key(), st.data);
  const int selT = ival(st, TgTimeSlot);
  const int selV = ival(st, TgVolSlot);
  if (!ui.init) {
    ui.init = true;
    ui.edit[0] = selT > 0 ? std::clamp(selT - 1, 0, tg::kSlots - 1) : 0;
    ui.edit[1] = selV > 0 ? std::clamp(selV - 1, 0, tg::kSlots - 1) : 3;
    ui.page[0] = ui.edit[0] / 12;
    ui.page[1] = ui.edit[1] / 12;
    ui.lastSel[0] = selT;
    ui.lastSel[1] = selV;
    ui.activeLane = (selT <= 0 && selV > 0) ? 1 : 0;
  } else {
    if (selT != ui.lastSel[0]) {
      ui.lastSel[0] = selT;
      if (selT > 0) {
        ui.edit[0] = std::clamp(selT - 1, 0, tg::kSlots - 1);
        ui.page[0] = ui.edit[0] / 12;
      }
    }
    if (selV != ui.lastSel[1]) {
      ui.lastSel[1] = selV;
      if (selV > 0) {
        ui.edit[1] = std::clamp(selV - 1, 0, tg::kSlots - 1);
        ui.page[1] = ui.edit[1] / 12;
      }
    }
  }

  constexpr float kW = 1020.0f;
  constexpr float kH = 614.0f;
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const dusk::Palette& C = cv.c;
  const theme::Palette& P = theme::pal();

  const ImU32 lime = theme::litRole(theme::role::kLoop);
  const ImU32 amber = C.hot;
  const ImU32 cyan = C.mod;
  const ImU32 violet = theme::mix(theme::litRole(theme::role::kStamp), C.accent, 0.35f);
  const ImU32 laneCol[2] = {lime, amber};

  // Live runtime state from the audio engine.
  float tPos = -1.0f, vPos = -1.0f;
  int playT = 0, playV = 0;
  if (!t.isChannel()) {
    if (auto rt = a.builder.effectRuntime(t.owner, t.slot)) {
      tPos = rt->bands[0].load();
      playT = static_cast<int>(rt->bands[1].load());
      playV = static_cast<int>(rt->bands[2].load());
      vPos = rt->bands[3].load();
    }
  }
  const bool refEngine = bval(st, TgModel);
  const bool law2 = bval(st, TgLatencyLaw);

  // Reusable themed helpers (zero hardcoded colour literals).
  auto toneSeg = [&](const char* idTag, int param, float x, float y, float w, float h, const char* const* labels, int count, int curIdx,
                     ImU32 toneCol, float fontPt, const std::function<void(int)>& onSelect) {
    const ParamId pid = param >= 0 ? t.pid(param) : ParamId{};
    auto desc = param >= 0 ? describeParam(a.doc.song(), pid) : std::optional<ParamDesc>{};
    ImGui::PushID(idTag);
    const float cw = w / static_cast<float>(count);
    const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + h);
    dusk::segTrack(cv, ta, tb);  // K-633: one joined control, no lit border, no bar
    for (int i = 0; i < count; ++i) {
      const float sx = x + cw * static_cast<float>(i);
      const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw, y + h);
      ImGui::PushID(i);
      ImGui::SetCursorScreenPos(p0);
      const bool sgHit = ImGui::InvisibleButton("##sg", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
      if (param >= 0) pui::nameParamItem(pid, i);  // K-482 H1
      else {
        gsf::live::autoItem(idTag, {}, "#option:" + std::to_string(i));
        if (a11ytree::collecting()) {  // K-475 A8f: a view choice (no parameter): named as it reads
          a11ytree::node(a11y::Role::Radio, i18n::tr(labels[i]));
          if (i == curIdx) a11ytree::states(a11y::state::Selected);
        }
      }
      if (sgHit && i != curIdx) onSelect(i);
      const bool held = ImGui::IsItemActive(), hov = ImGui::IsItemHovered(), on = (i == curIdx);
      if (param >= 0 && i == 0) pui::devItemHere(pid);
      dusk::segInTrack(cv, ta, tb, count, i, on, hov, held, false, toneCol, labels[i], fontPt, "K3Gb::toneSeg");
      if (hov && desc) a.setHint(std::string(i18n::trParam(desc->name)) + ": " + i18n::tr(labels[i]));
      ImGui::PopID();
    }
    ImGui::PopID();
  };

  auto toneToggleParam = [&](const char* idTag, int param, float x, float y, float w, float h, const char* label, ImU32 toneCol, bool withLed = true,
                             float fontPt = 9.2f, bool kept = false) {
    if (withLed) {  // K-542 (user 2026-12-17): an [Off | On] pair beside the name, no LED dot
      dusk::OnOffOpts o;
      o.accent = kept ? C.textFaint : toneCol, o.fontPt = std::max(9.0f, fontPt);
      ImGui::PushID(idTag);
      dusk::onOff(a, t, cv, param, x, y, w, h, label, o);
      ImGui::PopID();
      return;
    }
    // kept: a control the engine does not read (kept for FL projects): it still switches and stores its
    // value, but draws in grey, so an "on" state never looks as if it changed the sound (K-535).
    const Song& song = a.doc.song();
    const ParamId pid = t.pid(param);
    auto desc = describeParam(song, pid);
    if (!desc) return;
    const bool on = getParam(song, pid).value_or(0.0) >= 0.5;
    if (kept) toneCol = C.textFaint;
    ImGui::PushID(idTag);
    const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
    ImGui::SetCursorScreenPos(p0);
    const bool clicked = ImGui::InvisibleButton("##tg", cv.sz(w, h));
    pui::nameParamItem(pid);  // K-482 H1
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    pui::paramMenuItem(a, pid);
    pui::devItemHere(pid);
    if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
    // K-542: the soft tint of its tone when on, a plain face when off; no lit border, no underline
    const theme::FaceLook look = ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), on, hov, held, false, toneCol, "K3Gb::toneToggleParam");
    const float fsz = cv.font(fontPt);
    ImGui::PushFont(on && !kept ? app().fontBold : nullptr, fsz);
    if (withLed) {
      const ImVec2 lc(p0.x + cv.d(9.5f), (p0.y + p1.y) * 0.5f);
      const float lr = cv.d(2.8f);
      if (on) {
        if (C.dark) cv.dl->AddCircleFilled(lc, lr * 2.0f, theme::withAlpha(toneCol, 0.25f), 14);
        cv.dl->AddCircleFilled(lc, lr, toneCol, 14);
      } else {
        cv.dl->AddCircleFilled(lc, lr, C.fieldBg, 14);
        cv.dl->AddCircle(lc, lr, C.textFaint, 14, 1.0f);
      }
      const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y);
      cv.dl->PushClipRect(ImVec2(p0.x + cv.d(16.0f), p0.y), ImVec2(p1.x - cv.d(3.0f), p1.y), true);
      cv.dl->AddText(ImVec2(p0.x + cv.d(17.0f), ty), look.text, label);
      cv.dl->PopClipRect();
    } else {
      theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, look.text, label);
    }
    ImGui::PopFont();
    if (hov) a.setHint(std::string(i18n::trParam(desc->name)) + ": " + (on ? i18n::tr("on") : i18n::tr("off")));
    ImGui::PopID();
  };

  auto toneToggleState = [&](const char* idTag, float x, float y, float w, float h, const char* label, bool on, ImU32 toneCol, bool withLed,
                             bool enabled, const char* hint) -> bool {
    if (withLed) {  // K-542 (user 2026-12-17): an [Off | On] pair beside the name, no LED dot (true: the caller flips the state)
      dusk::OnOffOpts o;
      o.accent = toneCol, o.dimmed = !enabled;
      ImGui::BeginDisabled(!enabled);
      const int pick = dusk::onOffDraw(cv, idTag, x, y, w, h, label, on, o, [&](int side) {
        if (side < 0) gsf::live::autoItem(idTag);
        if (ImGui::IsItemHovered() && hint) a.setHint(i18n::tr(hint));
      });
      ImGui::EndDisabled();
      return pick >= 0 && enabled;
    }
    ImGui::PushID(idTag);
    const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
    ImGui::SetCursorScreenPos(p0);
    ImGui::BeginDisabled(!enabled);
    const bool clicked = ImGui::InvisibleButton("##ts", cv.sz(w, h));
    gsf::live::autoItem(idTag);
    if (a11ytree::collecting()) {  // K-475 A8f: named as it reads, pressed while on
      a11ytree::node(a11y::Role::Button, label);
      a11ytree::states(static_cast<uint16_t>((on ? a11y::state::Pressed : 0) | (enabled ? 0 : a11y::state::Disabled)));
    }
    ImGui::EndDisabled();
    const bool hov = enabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    // K-633: the one button face (the soft tint of its tone when on), its label in the face's own ink
    const theme::FaceLook look = ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), on, hov, ImGui::IsItemActive(), !enabled, toneCol, "K3Gb::toneToggleState");
    const float fsz = cv.font(9.0f);
    ImGui::PushFont(on && enabled ? app().fontBold : nullptr, fsz);
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, look.text, label);
    ImGui::PopFont();
    if (hint && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) a.setHint(hint);
    ImGui::PopID();
    return clicked;
  };

  auto dropdownFace = [&](const char* idTag, float x, float y, float w, float h, const char* label, const char* value, ImU32 valCol,
                          const char* hint) -> bool {
    ImGui::PushID(idTag);
    const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
    ImGui::SetCursorScreenPos(p0);
    const bool clicked = ImGui::InvisibleButton("##df", cv.sz(w, h));
    gsf::live::autoItem(idTag);
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::ComboBox, label ? i18n::tr(label) : "", value);  // K-475 A8f: a list, its choice as the value
    const bool hov = ImGui::IsItemHovered();
    const float r = cv.d(3.0f);
    cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(C.fieldBg, C.raisedTop, 0.26f) : C.fieldBg, r);
    cv.dl->AddRect(p0, p1, hov ? C.onBorder : C.fieldBorder, r, 0, 1.0f);
    const float chevX = p1.x - cv.d(9.0f);
    dusk::chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(2.8f), C.textDim);
    cv.dl->PushClipRect(ImVec2(p0.x + cv.d(3.0f), p0.y), ImVec2(chevX - cv.d(4.0f), p1.y), true);
    ImGui::PushFont(nullptr, cv.font(9.2f));
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(9.2f), p0.y, p1.y - p0.y);
    if (label && *label) {
      cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), ty), C.textDim, label);
      const ImVec2 vsz = ui::TextSizeExact(value);
      cv.dl->AddText(ImVec2(chevX - cv.d(5.0f) - vsz.x, ty), valCol ? valCol : C.text, value);
    } else {
      cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), ty), valCol ? valCol : C.text, value);
    }
    ImGui::PopFont();
    cv.dl->PopClipRect();
    if (hint && hov) a.setHint(hint);
    ImGui::PopID();
    return clicked;
  };

  // ================================================================ TOP BAR (y = 8..40)
  dusk::card(cv, 12, 8, 996, 32);
  {
    // HOLD tactile bar-repeat pad
    {
      const bool holdOn = bval(st, TgHold);
      const ParamId pid = t.pid(TgHold);
      const ImVec2 p0 = cv.p(18, 12), p1 = cv.p(94, 36);
      ImGui::PushID("tg_hold");
      ImGui::SetCursorScreenPos(p0);
      if (ImGui::InvisibleButton("##h", ImVec2(p1.x - p0.x, p1.y - p0.y))) a.doc.setParam(pid, holdOn ? 0.0 : 1.0, false);
      const bool hov = ImGui::IsItemHovered();
      pui::paramMenuItem(a, pid);
      pui::devItemHere(pid);
      if (hov) a.setHint(i18n::tr("Hold: repeat the current bar while on (click to toggle)"));
      ImGui::PopID();
      dusk::segFace(cv, p0, p1, holdOn, hov, i18n::tr("HOLD"), 10.5f, lime);  // K-633: the one button face
    }

    // Live active Time & Volume slot chips (click to focus lane in timeline)
    for (int L = 0; L < 2; ++L) {
      const bool vol = (L == 1);
      const int sel = vol ? selV : selT;
      const int play = vol ? playV : playT;
      const float cx0 = vol ? 298.0f : 102.0f;
      const float cw = 188.0f;
      const ImVec2 p0 = cv.p(cx0, 12), p1 = cv.p(cx0 + cw, 36);
      ImGui::PushID(vol ? "chip_v" : "chip_t");
      ImGui::SetCursorScreenPos(p0);
      const bool chHit = ImGui::InvisibleButton("##ch", ImVec2(p1.x - p0.x, p1.y - p0.y)); gsf::live::item(vol ? "lane[#option:volume]" : "lane[#option:time]");
      if (a11ytree::collecting()) {  // K-475 A8f: which lane the editor shows; the slot that plays (its name) as the value
        const char* sn = sel > 0 && sel <= tg::kSlots ? (vol ? bank.vol[sel - 1] : bank.time[sel - 1]).name : "";
        a11ytree::node(a11y::Role::Radio, i18n::tr(vol ? i18n::N_("Volume slot") : i18n::N_("Time slot")),
                       sel > 0 ? std::to_string(sel) + (*sn ? std::string(", ") + sn : std::string()) : std::string(i18n::tr("Off")));
        if (ui.activeLane == L) a11ytree::states(a11y::state::Selected);
      }
      if (chHit) {
        ui.activeLane = L;
        if (sel > 0) {
          ui.edit[L] = std::clamp(sel - 1, 0, tg::kSlots - 1);
          ui.page[L] = ui.edit[L] / 12;
        }
      }
      const bool hov = ImGui::IsItemHovered();
      ImGui::PopID();
      const ImU32 ln = laneCol[L];
      const bool playing = sel > 0 && play == sel;
      const float r = cv.d(3.5f);
      cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(C.fieldBg, C.raisedTop, 0.25f) : C.fieldBg, r);
      cv.dl->AddRect(p0, p1, playing ? ln : (sel > 0 ? theme::withAlpha(ln, 0.55f) : C.fieldBorder), r, 0, playing ? 1.3f : 1.0f);
      const ImVec2 lc(p0.x + cv.d(9.5f), (p0.y + p1.y) * 0.5f);
      if (sel > 0) {
        if (C.dark) cv.dl->AddCircleFilled(lc, cv.d(5.0f), theme::withAlpha(ln, 0.24f), 12);
        cv.dl->AddCircleFilled(lc, cv.d(2.8f), ln, 12);
      } else {
        cv.dl->AddCircleFilled(lc, cv.d(2.6f), C.wellBg, 12);
        cv.dl->AddCircle(lc, cv.d(2.6f), C.textFaint, 12, 1.0f);
      }
      if (sel > 0) {
        const tg::Slot& sl = vol ? bank.vol[sel - 1] : bank.time[sel - 1];
        drawMiniEnv(cv, sl, ImVec2(p1.x - cv.d(44.0f), p0.y + cv.d(4.0f)), ImVec2(p1.x - cv.d(6.0f), p1.y - cv.d(4.0f)), ln, 0.16f, 0.80f);
      }
      char idBuf[16], nameBuf[40];
      if (sel > 0) {
        const tg::Slot& sl = vol ? bank.vol[sel - 1] : bank.time[sel - 1];
        std::snprintf(idBuf, sizeof idBuf, "%c%d", vol ? 'V' : 'T', sel);
        std::snprintf(nameBuf, sizeof nameBuf, "%s", sl.name[0] ? sl.name : i18n::tr("Unnamed slot"));
      } else {
        std::snprintf(idBuf, sizeof idBuf, "%s", vol ? "VOL" : "TIME");
        std::snprintf(nameBuf, sizeof nameBuf, "%s", i18n::tr("Off"));
      }
      ImGui::PushFont(app().fontMonoBold, cv.font(9.2f));
      const float idW = ui::TextSizeExact(idBuf).x;
      const float ty = theme::textTop(ImGui::GetFont(), cv.font(9.2f), p0.y, p1.y - p0.y);
      cv.dl->AddText(ImVec2(p0.x + cv.d(17.0f), ty), sel > 0 ? ln : C.textFaint, idBuf);
      ImGui::PopFont();
      ImGui::PushFont(nullptr, cv.font(9.4f));
      const float ny = theme::textTop(ImGui::GetFont(), cv.font(9.4f), p0.y, p1.y - p0.y);
      const float maxNw = (sel > 0 ? p1.x - cv.d(48.0f) : p1.x - cv.d(8.0f)) - (p0.x + cv.d(22.0f) + idW);
      theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(9.4f), ImVec2(p0.x + cv.d(22.0f) + idW, ny), std::max(10.0f, maxNw),
                          sel > 0 ? C.textHi : C.textDim, nameBuf);
      ImGui::PopFont();
      if (hov) a.setHint(vol ? i18n::tr("Volume slot playing now (click to edit it)") : i18n::tr("Time slot playing now (click to edit it)"));
    }

    // Note Triggers toggle pill
    // K-535: kept for FL projects (the engine sends no notes to mixer effects), so it draws in grey
    toneToggleParam("tg_midi", TgMidiTrigger, 496, 13, 114, 22, "Note Triggers", lime, true, 9.0f, true);
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Kept for FL projects: notes do not reach this effect yet, so this switch does not change the sound"));

    // Active engine & latency readout pill
    {
      const ImVec2 p0 = cv.p(620, 13), p1 = cv.p(824, 35);
      cv.dl->AddRectFilled(p0, p1, C.fieldBg, cv.d(3.0f));
      cv.dl->AddRect(p0, p1, C.fieldBorder, cv.d(3.0f), 0, 1.0f);
      const char* modeTxt = refEngine ? (law2 ? "REFERENCE \xC2\xB7 LAW 2 (15 SMP)" : "REFERENCE \xC2\xB7 LAW 1") : "LEGACY \xC2\xB7 36\xC3\x97" "2 SLOTS";
      ImGui::PushFont(app().fontMono, cv.font(8.6f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(8.6f), p0, p1, refEngine ? amber : C.textDim, modeTxt);
      ImGui::PopFont();
    }

    // Host tempo & time signature readout
    {
      const Song& song = a.doc.song();
      char tb[40];
      std::snprintf(tb, sizeof tb, "%.0f BPM \xC2\xB7 %d/%d", song.tempo, song.timeSigNum, song.timeSigDen);
      ImGui::PushFont(app().fontMono, cv.font(9.4f));
      const float ty = theme::textTop(ImGui::GetFont(), cv.font(9.4f), cv.p(0, 12).y, cv.d(24.0f));
      const ImVec2 tsz = ui::TextSizeExact(tb);
      cv.dl->AddText(ImVec2(cv.p(972, 0).x - tsz.x, ty), C.textDim, tb);
      ImGui::PopFont();
    }

    const float peakDb = dusk::tapPeakDb(t.tap(a));
    dusk::meterBar(cv, 980, 12, 19, 24, peakDb, false, 54.0f);  // output level (the tap is mono)
  }

  // ================================================================ LEFT COLUMN: TIME & VOLUME SLOT BANKS (36 x 2)
  auto drawSlotBankCard = [&](bool vol, float y0) {
    const int L = vol ? 1 : 0;
    const ImU32 ln = laneCol[L];
    const int sel = vol ? selV : selT;
    const int play = vol ? playV : playT;
    drawStripeCard(cv, 12, y0, 318, 180, ln);
    dusk::caption(cv, 22, y0 + 8, 168, vol ? "VOLUME SLOTS (1\xE2\x80\x93" "36)" : "TIME SLOTS (1\xE2\x80\x93" "36)", nullptr);

    static const char* pageLabels[3] = {"1\xE2\x80\x93" "12", "13\xE2\x80\x93" "24", "25\xE2\x80\x93" "36"};
    toneSeg(vol ? "vpage" : "tpage", -1, 200, y0 + 6, 120, 17, pageLabels, 3, ui.page[L], ln, 8.2f,
            [&](int idx) { ui.page[L] = std::clamp(idx, 0, 2); });

    const float gx0 = 22.0f, gy0 = y0 + 28.0f, gw = 298.0f, gh = 144.0f;
    const int cols = 3, rows = 4;
    const float gap = 3.5f;
    const float cw = (gw - (cols - 1) * gap) / cols;
    const float ch = (gh - (rows - 1) * gap) / rows;
    const int baseSlot = ui.page[L] * 12;

    ImGui::PushID(vol ? "vb" : "tb");
    for (int i = 0; i < 12; ++i) {
      const int s = baseSlot + i;
      if (s >= tg::kSlots) break;
      const float sx = gx0 + (i % cols) * (cw + gap);
      const float sy = gy0 + (i / cols) * (ch + gap);
      const ImVec2 a0 = cv.p(sx, sy), a1 = cv.p(sx + cw, sy + ch);
      const tg::Slot& sl = vol ? bank.vol[s] : bank.time[s];

      ImGui::PushID(s);
      ImGui::SetCursorScreenPos(a0);
      const bool clicked = ImGui::InvisibleButton("##sl", ImVec2(std::max(1.0f, a1.x - a0.x), std::max(1.0f, a1.y - a0.y)));
      const bool hov = ImGui::IsItemHovered();
      if (i == 0) pui::devItemHere(t.pid(vol ? TgVolSlot : TgTimeSlot));
      gsf::live::item((std::string(vol ? "volumeSlots" : "timeSlots") + "/slot[#slot:" + std::to_string(s + 1) + "]").c_str());  // K-482 H1
      if (a11ytree::collecting()) {  // K-475 A8f: a slot of the bank, its name as the value; selected while it is the one picked
        a11ytree::node(a11y::Role::Button, keycaps::fill(vol ? i18n::N_("Volume slot %s") : i18n::N_("Time slot %s"), {std::to_string(s + 1)}), sl.name);
        if (sel == s + 1) a11ytree::states(a11y::state::Selected);
      }
      if (clicked) {
        if (!ImGui::GetIO().KeyShift) a.doc.setParam(t.pid(vol ? TgVolSlot : TgTimeSlot), sel == s + 1 ? 0.0 : static_cast<double>(s + 1), false);
        ui.edit[L] = s;
        ui.activeLane = L;
      }
      if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        ui.edit[L] = s;
        ui.activeLane = L;
        ImGui::OpenPopup("##slm");
      }
      if (ImGui::BeginPopup("##slm")) {
        if (ImGui::MenuItem(i18n::tr("Reset"))) {
          PluginState ns = st;
          ns.data = tg::resetSlot(st.data, vol ? 'V' : 'T', s);
          setPluginState(a, t, ns, "reset slot");
        }
        if (ImGui::MenuItem(i18n::tr("Edit slot name..."))) {
          std::snprintf(ui.rename, sizeof ui.rename, "%s", sl.name);
          ui.renameBank = L;
          ui.renameSlot = s;
        }
        if (ImGui::MenuItem(i18n::tr("Copy slot"))) ui.clip = tg::serialize(vol ? 'V' : 'T', s, sl);
        if (ImGui::MenuItem(i18n::tr("Paste slot"), nullptr, false, !ui.clip.empty())) {
          auto tmp = std::make_unique<tg::Bank>();
          const size_t sp = ui.clip.find(' ');
          if (sp != std::string::npos) {
            std::string line = "GB2\n" + std::string(1, vol ? 'V' : 'T') + std::to_string(s + 1) + ui.clip.substr(sp);
            tg::factory(*tmp);
            tg::parse(line.c_str(), *tmp);
            commitSlot(a, t, st, vol, s, vol ? tmp->vol[s] : tmp->time[s], "paste slot");
          }
        }
        ImGui::Separator();
        auto moveSlot = [&](int to) {
          const tg::Slot& other = vol ? bank.vol[to] : bank.time[to];
          PluginState ns = st;
          ns.data = tg::replaceSlot(tg::replaceSlot(st.data, vol ? 'V' : 'T', to, sl), vol ? 'V' : 'T', s, other);
          setPluginState(a, t, ns, "move slot");
          ui.edit[L] = to;
          ui.page[L] = to / 12;
        };
        if (ImGui::MenuItem(i18n::tr("Move slot left"), nullptr, false, s > 0)) moveSlot(s - 1);
        if (ImGui::MenuItem(i18n::tr("Move slot right"), nullptr, false, s + 1 < tg::kSlots)) moveSlot(s + 1);
        ImGui::EndPopup();
      }

      const bool on = (sel == s + 1);
      const bool playing = on && (play == s + 1);
      const bool editing = (ui.edit[L] == s);
      const float r = cv.d(3.0f);
      // K-633: a slot is a card to pick from: the chosen one is the lane's soft tint (lifted while it plays), the others
      // stay fields. No lit edge; the dot marks the slot the curve editor shows while it is not the chosen one.
      theme::FaceLook look{};
      if (on) {
        look = ui::face::segment(cv.dl, a0, a1, r, true, hov || playing, false, false, ln, "K3Gb::slot");
      } else {
        cv.dl->AddRectFilled(a0, a1, hov ? theme::mix(C.fieldBg, C.raisedTop, 0.28f) : C.fieldBg, r);
      }
      cv.dl->AddRect(a0, a1, C.fieldBorder, r, 0, 1.0f);
      togglelog::noteBox("K3Gb::slot", (std::string(vol ? "V" : "T") + std::to_string(s + 1) + (on ? " on" : " off")).c_str(), a0, a1);

      // Mini-envelope curve in lower 50% of slot cell
      const float cellH = a1.y - a0.y;
      drawMiniEnv(cv, sl, ImVec2(a0.x + cv.d(4.0f), a0.y + cellH * 0.48f), ImVec2(a1.x - cv.d(4.0f), a1.y - cv.d(3.5f)),
                  on ? look.text : ln, on ? 0.22f : 0.10f, on ? 0.92f : 0.62f);

      // Slot number + name in top band
      char numBuf[16];
      std::snprintf(numBuf, sizeof numBuf, "%d", s + 1);
      ImGui::PushFont(app().fontMono, cv.font(8.2f));
      const float nw = ui::TextSizeExact(numBuf).x;
      const float ny = a0.y + cv.d(2.0f);
      cv.dl->AddText(ImVec2(a0.x + cv.d(4.5f), ny), on ? look.text : C.textFaint, numBuf);
      ImGui::PopFont();

      if (sl.name[0]) {
        ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(8.2f));
        const float maxW = std::max(4.0f, (a1.x - a0.x) - cv.d(12.0f) - nw);
        theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(8.2f), ImVec2(a0.x + cv.d(7.5f) + nw, ny), maxW, on ? look.text : C.text, sl.name);
        ImGui::PopFont();
      }
      if (editing && !on) {
        cv.dl->AddCircleFilled(ImVec2(a1.x - cv.d(5.0f), a0.y + cv.d(6.0f)), cv.d(2.0f), ln, 10);
      }
      if (hov) {
        a.setHint(std::string(vol ? i18n::tr("Volume slot") : i18n::tr("Time slot")) + " " + std::to_string(s + 1) +
                  (sl.name[0] ? std::string(": ") + sl.name : "") + "   (" + i18n::tr("click: play and edit · click again: off · right-click: menu") + ")");
      }
      ImGui::PopID();
    }
    ImGui::PopID();
  };

  drawSlotBankCard(false, 48.0f);
  drawSlotBankCard(true, 234.0f);

  // Rename slot modal popup
  if (ui.renameSlot >= 0) ImGui::OpenPopup("##gbrename");
  if (ImGui::BeginPopup("##gbrename")) {
    ImGui::TextDisabled("%s", i18n::tr("Slot name"));
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool renamed = ImGui::InputText("##nm", ui.rename, sizeof ui.rename, ImGuiInputTextFlags_EnterReturnsTrue);
    if (a11ytree::collecting()) a11ytree::nodeFor(ImGui::GetID("##nm"), a11y::Role::TextField, i18n::tr("Slot name"), ui.rename);  // K-475
    if (renamed) {
      const bool vb = (ui.renameBank == 1);
      tg::Slot sl = vb ? bank.vol[ui.renameSlot] : bank.time[ui.renameSlot];
      sl.setName(ui.rename);
      commitSlot(a, t, st, vb, ui.renameSlot, sl, "rename slot");
      ui.renameSlot = -1;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  } else {
    ui.renameSlot = -1;
  }

  // ================================================================ BOTTOM-LEFT: SOUND, SYNC & ENGINE OPTIONS
  drawStripeCard(cv, 12, 420, 318, 184, cyan);
  dusk::caption(cv, 22, 428, 298, "SOUND, SYNC & ENGINE OPTIONS", refEngine ? "REFERENCE" : "LEGACY / REF", refEngine ? amber : cyan);
  {
    dusk::comboField(a, t, cv, TgTrigSync, 22, 444, 146, 20, "Trig Sync", C.text);
    static const char* decLabels[3] = {"Off", "Low", "High"};
    const int curDec = std::clamp(ival(st, TgDeclick, 1), 0, 2);
    toneSeg("tg_dec", TgDeclick, 174, 444, 146, 20, decLabels, 3, curDec, cyan, 8.8f,
            [&](int idx) { a.doc.setParam(t.pid(TgDeclick), static_cast<double>(idx), false); });

    const dusk::OnOffBlock left(22, 146, {"Run Stopped", "Att Compensate"});  // K-545: one pair width down the column
    const dusk::OnOffBlock right(174, 146, {"Remove DC", "HQ Resampling"});
    toneToggleParam("tg_free", TgFreeRun, 22, 470, 146, 20, "Run Stopped", cyan, true, 8.8f);
    toneToggleParam("tg_dc", TgDcRemove, 174, 470, 146, 20, "Remove DC", cyan, true, 8.8f);
    toneToggleParam("tg_comp", TgCompensate, 22, 495, 146, 20, "Att Compensate", lime, true, 8.8f);
    toneToggleParam("tg_hq", TgHq, 174, 495, 146, 20, "HQ Resampling", lime, true, 8.8f);

    cv.dl->AddLine(cv.p(22, 521), cv.p(320, 521), C.cardBorder, 1.0f);

    static const char* engLabels[2] = {"Legacy", "Reference"};
    toneSeg("tg_eng", TgModel, 22, 527, 164, 20, engLabels, 2, refEngine ? 1 : 0, amber, 8.9f,
            [&](int idx) { a.doc.setParam(t.pid(TgModel), static_cast<double>(idx), false); });
    static const char* lawLabels[2] = {"Law 1", "Law 2"};
    toneSeg("tg_law", TgLatencyLaw, 192, 527, 128, 20, lawLabels, 2, law2 ? 1 : 0, cyan, 8.7f,
            [&](int idx) { a.doc.setParam(t.pid(TgLatencyLaw), static_cast<double>(idx), false); });

    const ImU32 refCol = refEngine ? amber : C.textDim;
    dusk::valueBar(a, t, cv, TgRAttack, 22, 553, 96, 20, "Ref Att", refCol, fmtIntVal, !refEngine);
    dusk::valueBar(a, t, cv, TgRRelease, 123, 553, 96, 20, "Ref Rel", refCol, fmtIntVal, !refEngine);
    dusk::valueBar(a, t, cv, TgRScratch, 224, 553, 96, 20, "Ref Scr", refEngine ? cyan : C.textDim, fmtDec2, !refEngine);

    ImGui::PushFont(app().fontMono, cv.font(8.2f));
    cv.dl->AddText(cv.p(22, 581), C.textFaint, "Law 2: 15 smp \xC2\xB7 MIDI C5\xE2\x80\x93" "B7 Time / C2\xE2\x80\x93" "B4 Vol");
    ImGui::PopFont();
  }

  // ================================================================ CENTER HERO: DUAL-LANE BEAT TIMELINE
  dusk::card(cv, 338, 48, 560, 366);
  {
    const int ksT = std::clamp(ui.edit[0], 0, tg::kSlots - 1);
    const int ksV = std::clamp(ui.edit[1], 0, tg::kSlots - 1);
    tg::Slot slotT = bank.time[ksT];
    tg::Slot slotV = bank.vol[ksV];
    bool changedT = false, changedV = false;

    const bool actVol = (ui.viewMode == 1) || (ui.viewMode == 2 && ui.activeLane == 1);
    tg::Slot& actSlot = actVol ? slotV : slotT;
    bool& actChanged = actVol ? changedV : changedT;
    const int actKs = actVol ? ksV : ksT;
    const ImU32 actCol = laneCol[actVol ? 1 : 0];

    // Row 1 Toolbar: Time/Volume/Dual, Snap, Step, Slide, Freeze, Len, Edit
    static const char* viewLabels[3] = {"Time", "Volume", "Dual"};
    toneSeg("tg_view", -1, 348, 56, 144, 22, viewLabels, 3, ui.viewMode, ui.viewMode == 1 ? amber : lime, 9.0f, [&](int idx) {
      ui.viewMode = idx;
      if (idx == 0) ui.activeLane = 0;
      else if (idx == 1) ui.activeLane = 1;
    });

    // Snap dropdown
    static const char* snapNames[7] = {i18n::N_("Off"), "1/16", "1/12", "1/8", "1/6", "1/4", "1/3"};
    if (dropdownFace("tg_snap", 497, 56, 86, 22, i18n::tr("Snap"), ui.snap == 0 ? i18n::tr("Off") : snapNames[ui.snap],
                     ui.snap > 0 ? theme::litRole(theme::role::kSnap) : C.textDim,
                     i18n::tr("Snap: points move on a grid of this many cells per beat"))) {
      ImGui::OpenPopup("##tg_snapp");
    }
    if (ImGui::BeginPopup("##tg_snapp")) {
      for (int i = 0; i < 7; ++i) {
        char it[32];
        if (i == 0) std::snprintf(it, sizeof it, "%s", i18n::tr("Off"));
        else std::snprintf(it, sizeof it, "%s %s", snapNames[i], i18n::tr("beat"));
        if (ImGui::MenuItem(it, nullptr, ui.snap == i)) ui.snap = i;
      }
      ImGui::EndPopup();
    }

    if (toneToggleState("tg_step", 588, 56, 46, 22, i18n::tr(C_("step shape", "Step")), ui.step, actCol, false, true,
                        i18n::tr("Step editing: drag across the graph to draw flat steps of the snap size")))
      ui.step = !ui.step;
    if (toneToggleState("tg_slide", 639, 56, 48, 22, i18n::tr("Slide"), ui.slide, actCol, false, true,
                        i18n::tr("Slide: moving a point moves every later point with it")))
      ui.slide = !ui.slide;
    if (toneToggleState("tg_freeze", 692, 56, 54, 22, i18n::tr("Freeze"), ui.freeze, actCol, false, true,
                        i18n::tr("Freeze: lock the envelope against edits")))
      ui.freeze = !ui.freeze;

    // Slot Length dropdown
    {
      static const float lens[5] = {1, 2, 4, 8, 16};
      static const char* lenNames[5] = {i18n::N_("1 beat"), i18n::N_("2 beats"), i18n::N_("1 bar"), i18n::N_("2 bars"), i18n::N_("4 bars")};
      int curLen = -1;
      for (int i = 0; i < 5; ++i)
        if (std::fabs(actSlot.len - lens[i]) < 1e-3f) curLen = i;
      if (dropdownFace("tg_len", 751, 56, 84, 22, "Len", curLen >= 0 ? i18n::tr(lenNames[curLen]) : "-", C.text,
                       i18n::tr("Slot length: the envelope is stretched to it"))) {
        ImGui::OpenPopup("##tg_lenp");
      }
      if (ImGui::BeginPopup("##tg_lenp")) {
        for (int i = 0; i < 5; ++i) {
          if (ImGui::MenuItem(i18n::tr(lenNames[i]), nullptr, i == curLen) && i != curLen) {
            const float sc = lens[i] / std::max(0.25f, actSlot.len);
            for (int j = 0; j < actSlot.env.n; ++j) actSlot.env.x[j] *= sc;
            actSlot.len = lens[i];
            actSlot.prepare();
            actChanged = true;
          }
        }
        ImGui::EndPopup();
      }
    }

    // Envelope Edit menu button
    if (toneToggleState("tg_editm", 840, 56, 48, 22, i18n::tr("Edit"), false, actCol, false, true,
                        i18n::tr("Envelope: copy, paste, clear, flip, reverse, factory content"))) {
      ImGui::OpenPopup("##tg_envmenu");
    }
    if (ImGui::BeginPopup("##tg_envmenu")) {
      if (ImGui::MenuItem(i18n::tr("Copy slot"))) ui.clip = tg::serialize(actVol ? 'V' : 'T', actKs, actSlot);
      if (ImGui::MenuItem(i18n::tr("Paste slot"), nullptr, false, !ui.clip.empty())) {
        auto tmp = std::make_unique<tg::Bank>();
        const size_t sp = ui.clip.find(' ');
        if (sp != std::string::npos) {
          std::string line = "GB2\n" + std::string(1, actVol ? 'V' : 'T') + std::to_string(actKs + 1) + ui.clip.substr(sp);
          tg::factory(*tmp);
          tg::parse(line.c_str(), *tmp);
          actSlot = actVol ? tmp->vol[actKs] : tmp->time[actKs];
          actChanged = true;
        }
      }
      if (ImGui::MenuItem(i18n::tr("Edit slot name..."))) {
        std::snprintf(ui.rename, sizeof ui.rename, "%s", actSlot.name);
        ui.renameBank = actVol ? 1 : 0;
        ui.renameSlot = actKs;
      }
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Clear"))) actSlot.flat(1.0f), actChanged = true;
      if (ImGui::MenuItem(i18n::tr("Flip vertically"))) {
        for (int i = 0; i < actSlot.env.n; ++i) actSlot.env.y[i] = 1.0f - actSlot.env.y[i], actSlot.env.t[i] = -actSlot.env.t[i];
        actSlot.prepare();
        actChanged = true;
      }
      if (ImGui::MenuItem(i18n::tr("Reverse"))) {
        tg::Slot r = actSlot;
        r.env.clear();
        for (int i = actSlot.env.n - 1; i >= 0; --i) {
          const uint8_t m = i + 1 < actSlot.env.n ? actSlot.env.mode[i + 1] : static_cast<uint8_t>(menv::SingleCurve);
          const float tt = i + 1 < actSlot.env.n ? -actSlot.env.t[i + 1] : 0.0f;
          r.env.add(actSlot.len - actSlot.env.x[i], actSlot.env.y[i], i == actSlot.env.n - 1 ? 0.0f : tt,
                    i == actSlot.env.n - 1 ? static_cast<uint8_t>(menv::SingleCurve) : m);
        }
        r.prepare();
        actSlot = r;
        actChanged = true;
      }
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Factory content"))) {
        PluginState ns = st;
        ns.data = tg::resetSlot(st.data, actVol ? 'V' : 'T', actKs);
        setPluginState(a, t, ns, "reset slot");
      }
      ImGui::EndPopup();
    }

    // ---- Dual-Lane / Single-Lane Beat Timeline Well (x = 348..888, y = 84..354)
    auto [wp0, wp1] = dusk::well(cv, 348, 84, 540, 270);
    {
      const float gx0 = 384.0f, gx1 = 880.0f;
      const float topStripY = 87.0f;
      const float plotTop = 102.0f, plotBot = 336.0f;
      const float beatRulerY = 339.0f;
      const double shownLen = static_cast<double>(std::max(0.25f, actSlot.len));
      // K-538: a lane's playhead is the engine's position in the slot that plays, shown only on that slot (the
      // engine's position is already inside it): the playing slot's position used to be drawn on the slot being
      // edited, wrapped to its length, and one line ran across both lanes.
      const double tHead = playT == ksT + 1 && tPos >= 0.0f ? static_cast<double>(tPos) : -1.0;
      const double vHead = playV == ksV + 1 && vPos >= 0.0f ? static_cast<double>(vPos) : -1.0;
      const double activeBeat = actVol ? vHead : tHead;

      // Top well info strip
      {
        char topL[64], topR[48];
        std::snprintf(topL, sizeof topL, "%g-BEAT TIMELINE \xC2\xB7 %s SNAP GRID", shownLen, ui.snap > 0 ? snapNames[ui.snap] : "FREE");
        if (activeBeat >= 0.0) std::snprintf(topR, sizeof topR, "PLAYHEAD BEAT %.2f", activeBeat + 1.0);
        else std::snprintf(topR, sizeof topR, "DRAG NODES TO EDIT");
        ImGui::PushFont(app().fontMonoBold, cv.font(7.6f));
        cv.dl->AddText(cv.p(gx0, topStripY), C.textDim, topL);
        const ImVec2 rsz = ui::TextSizeExact(topR);
        cv.dl->AddText(ImVec2(cv.p(gx1, 0).x - rsz.x, cv.p(0, topStripY).y), activeBeat >= 0.0 ? cyan : C.textFaint, topR);
        ImGui::PopFont();
      }

      auto makeEnvStyle = [&](ImU32 ln) {
        envui::Style es;
        es.bg = theme::mix(C.wellBg, ln, C.dark ? 0.045f : 0.03f);
        es.grid = C.gridSub;
        es.gridStrong = C.gridLine;
        es.line = ln;
        es.fill = theme::withAlpha(ln, C.dark ? 0.20f : 0.16f);
        es.point = P.paper;
        es.pointHot = ln;
        es.handle = theme::withAlpha(ln, 0.85f);
        es.text = C.text;
        return es;
      };

      auto runTimeLane = [&](float laneTop, float laneBot, bool compact) {
        const float hdrH = 14.0f;
        const ImVec2 h0 = cv.p(gx0, laneTop), h1 = cv.p(gx1, laneTop + hdrH - 1.0f);
        cv.dl->AddRectFilled(h0, h1, theme::withAlpha(lime, C.dark ? 0.08f : 0.12f));
        const double sampleBeat = tHead >= 0.0 ? tHead : static_cast<double>(slotT.len) * 0.5;
        const double dBt = tg::delayBeats(slotT.eval(sampleBeat));
        char hl[96], hr[40];
        std::snprintf(hl, sizeof hl, "TIME \xC2\xB7 T%d %s", ksT + 1, slotT.name[0] ? slotT.name : "Slot");
        if (dBt < 0.005) std::snprintf(hr, sizeof hr, "LIVE (0.00 beats)");
        else std::snprintf(hr, sizeof hr, "DELAY -%.2f beats", dBt);
        ImGui::PushFont(app().fontMonoBold, cv.font(7.5f));
        const float hty = theme::textTop(ImGui::GetFont(), cv.font(7.5f), h0.y, h1.y - h0.y);
        cv.dl->AddText(ImVec2(h0.x + cv.d(5.0f), hty), lime, hl);
        const ImVec2 hrsz = ui::TextSizeExact(hr);
        cv.dl->AddText(ImVec2(h1.x - cv.d(4.0f) - hrsz.x, hty), C.textHi, hr);
        ImGui::PopFont();

        const ImVec2 e0 = cv.p(gx0, laneTop + hdrH), e1 = cv.p(gx1, laneBot);
        envui::Opts eo;
        eo.xLabels = false;
        eo.xMax = slotT.len;
        eo.gridDiv = ui.snap > 0 ? static_cast<int>(kSnapDiv[ui.snap]) : 4;
        eo.gridEvery = eo.gridDiv;
        eo.snapDiv = ui.snap > 0 ? static_cast<int>(kSnapDiv[ui.snap]) : 0;
        eo.yLines = compact ? 2 : 4;
        eo.freeze = ui.freeze;
        eo.step = ui.step;
        eo.slide = ui.slide;
        eo.playX = -1.0;  // drawn as unified cyan playhead below
        eo.readout = [](double x, double y) {
          char b[64];
          const double d = tg::delayBeats(y);
          if (d < 0.005) std::snprintf(b, sizeof b, "%s %.2f \xC2\xB7 %s", i18n::tr("beat"), x + 1.0, i18n::tr("live"));
          else std::snprintf(b, sizeof b, "%s %.2f \xC2\xB7 -%.2f %s", i18n::tr("beat"), x + 1.0, d, i18n::tr("beats"));
          return std::string(b);
        };
        eo.extraMenu = [&](int i) {
          if (i <= 0) return false;
          ImGui::TextDisabled("%s", i18n::tr("Pitch"));
          int dir = 0;
          if (ImGui::MenuItem(i18n::tr("1 semitone up"))) dir = 1;
          if (ImGui::MenuItem(i18n::tr("1 semitone down"))) dir = -1;
          ImGui::Separator();
          if (!dir) return false;
          const double speed = std::pow(2.0, dir / 12.0);
          const double dx = slotT.env.x[i] - slotT.env.x[i - 1];
          const double d0 = tg::delayBeats(slotT.env.y[i - 1]);
          slotT.env.y[i] = static_cast<float>(tg::timeY(d0 + (1.0 - speed) * dx));
          slotT.env.mode[i] = menv::SingleCurve;
          slotT.env.t[i] = 0.0f;
          return true;
        };
        ImGui::PushFont(app().fontMono, cv.font(8.8f));
        if (a11ytree::collecting()) eo.spoken = i18n::tr("Time envelope"), eo.spokenValue = i18n::plural(slotT.env.n, "%d point", "%d points");  // K-475 A8f
        const int r = envui::edit("##gbenv_t", e0, e1, slotT.env, ui.envT, eo, makeEnvStyle(lime));
        ImGui::PopFont();
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsMouseHoveringRect(e0, e1)) ui.activeLane = 0;
        if (r & envui::Changed) changedT = true, ui.activeLane = 0;
        if (r & envui::Released) a.doc.endGesture();

        // Axis gutter labels
        const int ticks = compact ? 2 : 4;
        const float eh = e1.y - e0.y;
        ImGui::PushFont(app().fontMono, cv.font(7.4f));
        for (int i = 0; i <= ticks; ++i) {
          const float frac = static_cast<float>(i) / static_cast<float>(ticks);
          const float yy = e0.y + eh * frac;
          char lb[16];
          if (i == 0) std::snprintf(lb, sizeof lb, "%s", i18n::tr("live"));
          else std::snprintf(lb, sizeof lb, "-%d bt", static_cast<int>(std::lround(frac * 8.0f)));
          const ImVec2 lsz = ui::TextSizeExact(lb);
          const float ty = gl::clampSafe(yy - lsz.y * 0.5f, e0.y, e1.y - lsz.y);
          cv.dl->AddText(ImVec2(e0.x - cv.d(4.0f) - lsz.x, ty), i == 0 ? lime : C.textFaint, lb);
        }
        ImGui::PopFont();
      };

      auto runVolLane = [&](float laneTop, float laneBot, bool compact) {
        const float hdrH = 14.0f;
        const ImVec2 h0 = cv.p(gx0, laneTop), h1 = cv.p(gx1, laneTop + hdrH - 1.0f);
        cv.dl->AddRectFilled(h0, h1, theme::withAlpha(amber, C.dark ? 0.08f : 0.12f));
        const double vmix = static_cast<double>(val(st, TgVolMix, 1.0f));
        const double tens = static_cast<double>(val(st, TgTension, 0.0f));
        const double attS = static_cast<double>(val(st, TgVolAttack, 0.002f));
        const double relS = static_cast<double>(val(st, TgVolRelease, 0.00366f));
        char hl[96], hr[56];
        std::snprintf(hl, sizeof hl, "VOLUME \xC2\xB7 V%d %s (MIX %d%% \xC2\xB7 TENS %+d%%)", ksV + 1, slotV.name[0] ? slotV.name : "Slot",
                      static_cast<int>(std::lround(vmix * 100.0)), static_cast<int>(std::lround(tens * 100.0)));
        std::snprintf(hr, sizeof hr, "ATT %s \xC2\xB7 REL %s", fmtMsShort(attS).c_str(), fmtMsShort(relS).c_str());
        ImGui::PushFont(app().fontMonoBold, cv.font(7.5f));
        const float hty = theme::textTop(ImGui::GetFont(), cv.font(7.5f), h0.y, h1.y - h0.y);
        cv.dl->AddText(ImVec2(h0.x + cv.d(5.0f), hty), amber, hl);
        const ImVec2 hrsz = ui::TextSizeExact(hr);
        cv.dl->AddText(ImVec2(h1.x - cv.d(4.0f) - hrsz.x, hty), C.textDim, hr);
        ImGui::PopFont();

        const ImVec2 e0 = cv.p(gx0, laneTop + hdrH), e1 = cv.p(gx1, laneBot);
        envui::Opts eo;
        eo.xLabels = false;
        eo.xMax = slotV.len;
        eo.gridDiv = ui.snap > 0 ? static_cast<int>(kSnapDiv[ui.snap]) : 4;
        eo.gridEvery = eo.gridDiv;
        eo.snapDiv = ui.snap > 0 ? static_cast<int>(kSnapDiv[ui.snap]) : 0;
        eo.yLines = compact ? 2 : 4;
        eo.freeze = ui.freeze;
        eo.step = ui.step;
        eo.slide = ui.slide;
        eo.playX = -1.0;
        eo.readout = [](double x, double y) {
          char b[64];
          std::snprintf(b, sizeof b, "%s %.2f \xC2\xB7 %d%%", i18n::tr("beat"), x + 1.0, static_cast<int>(std::lround(y * 100.0)));
          return std::string(b);
        };
        envui::Style es = makeEnvStyle(amber);
        es.fill = theme::withAlpha(amber, C.dark ? 0.11f : 0.10f);
        es.line = theme::withAlpha(amber, 0.62f);
        ImGui::PushFont(app().fontMono, cv.font(8.8f));
        if (a11ytree::collecting()) eo.spoken = i18n::tr("Volume envelope"), eo.spokenValue = i18n::plural(slotV.env.n, "%d point", "%d points");  // K-475 A8f
        const int r = envui::edit("##gbenv_v", e0, e1, slotV.env, ui.envV, eo, es);
        ImGui::PopFont();
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsMouseHoveringRect(e0, e1)) ui.activeLane = 1;
        if (r & envui::Changed) changedV = true, ui.activeLane = 1;
        if (r & envui::Released) a.doc.endGesture();

        // Real 2-pole Attack/Release + Tension + VolMix smoothed envelope overlay (EffectsK3.cpp math)
        {
          constexpr int S = 144;
          ImVec2 smPts[S + 1];
          const double bpm = std::max(20.0, a.doc.song().tempo);
          const double dtSec = (static_cast<double>(slotV.len) * 60.0 / bpm) / static_cast<double>(S);
          const double ca = attS > 1e-6 ? std::exp(-dtSec / (attS * 0.70710678)) : 0.0;
          const double cr = relS > 1e-6 ? std::exp(-dtSec / (relS * 0.70710678)) : 0.0;
          const double tC = std::fabs(tens) * std::log(1001.0);
          const double tB = tC > 1e-9 ? 1.0 / (std::exp(tC) - 1.0) : 0.0;
          auto evalTarget = [&](double beat) {
            double v = std::clamp(slotV.eval(beat), 0.0, 1.0);
            if (tC > 1e-9) v = tens > 0.0 ? 1.0 - tB * (std::exp(tC * (1.0 - v)) - 1.0) : tB * (std::exp(tC * v) - 1.0);
            return 1.0 - vmix + vmix * v;
          };
          double v1 = evalTarget(0.0), v2 = v1;
          for (int i = 0; i <= S; ++i) {
            const double beat = static_cast<double>(slotV.len) * i / static_cast<double>(S);
            const double tgt = evalTarget(beat);
            v1 = tgt + (v1 - tgt) * (tgt > v1 ? ca : cr);
            v2 = v1 + (v2 - v1) * (v1 > v2 ? ca : cr);
            const float px = e0.x + (e1.x - e0.x) * i / static_cast<float>(S);
            const float py = e1.y - static_cast<float>(std::clamp(v2, 0.0, 1.0)) * (e1.y - e0.y);
            smPts[i] = ImVec2(px, py);
          }
          cv.dl->PushClipRect(e0, e1, true);
          dusk::fillUnder(cv.dl, smPts, S + 1, e1.y, amber, C.dark ? 0.18f : 0.14f, 0.0f, e0.y);
          dusk::glowPoly(cv.dl, smPts, S + 1, amber, cv.d(1.75f), C.dark);
          cv.dl->PopClipRect();
        }

        // Axis gutter labels
        const int ticks = compact ? 2 : 4;
        const float eh = e1.y - e0.y;
        ImGui::PushFont(app().fontMono, cv.font(7.4f));
        for (int i = 0; i <= ticks; ++i) {
          const float frac = static_cast<float>(i) / static_cast<float>(ticks);
          const float yy = e0.y + eh * frac;
          char lb[16];
          std::snprintf(lb, sizeof lb, "%d%%", static_cast<int>(std::lround((1.0f - frac) * 100.0f)));
          const ImVec2 lsz = ui::TextSizeExact(lb);
          const float ty = gl::clampSafe(yy - lsz.y * 0.5f, e0.y, e1.y - lsz.y);
          cv.dl->AddText(ImVec2(e0.x - cv.d(4.0f) - lsz.x, ty), i == 0 ? amber : C.textFaint, lb);
        }
        ImGui::PopFont();
      };

      if (ui.viewMode == 2) {
        const float midGap = 6.0f;
        const float halfH = (plotBot - plotTop - midGap) * 0.5f;
        runTimeLane(plotTop, plotTop + halfH, true);
        const float divY = cv.p(0, plotTop + halfH + midGap * 0.5f).y;
        cv.dl->AddLine(ImVec2(cv.p(gx0, 0).x, divY), ImVec2(cv.p(gx1, 0).x, divY), C.cardBorder, 1.0f);
        runVolLane(plotTop + halfH + midGap, plotBot, true);
      } else if (ui.viewMode == 0) {
        runTimeLane(plotTop, plotBot, false);
      } else {
        runVolLane(plotTop, plotBot, false);
      }

      // The cyan playhead of each lane shown (K-538: its own slot's position over its own length, within its lane)
      auto playhead = [&, wp0 = wp0, wp1 = wp1](const char* dev, double head, double len, float top, float bot) {
        const bool on = head >= 0.0 && len > 0.0;
        const float phX = on ? cv.p(gx0 + static_cast<float>(std::clamp(head / len, 0.0, 1.0)) * (gx1 - gx0), 0).x : 0.0f;
        const float py0 = cv.p(0, top + 14.0f).y, py1 = cv.p(0, bot).y;
        if (on) {
          cv.dl->PushClipRect(wp0, wp1, true);
          cv.dl->AddLine(ImVec2(phX, py0), ImVec2(phX, py1), cyan, cv.d(1.6f));
          cv.dl->AddTriangleFilled(ImVec2(phX - cv.d(4.0f), py0), ImVec2(phX + cv.d(4.0f), py0), ImVec2(phX, py0 + cv.d(5.5f)), cyan);
          cv.dl->PopClipRect();
        }
        // (--dev-input "dot tg.time | tg.vol": the line against the engine's position in the slot it plays, when the
        // lane shows that slot)
        const ImVec2 mid[2] = {ImVec2(cv.p(gx0, 0).x, (py0 + py1) * 0.5f), ImVec2(cv.p(gx1, 0).x, (py0 + py1) * 0.5f)};
        pui::devDotSet(dev, ImVec2(phX, (py0 + py1) * 0.5f), mid, 2, on);
        const bool vol = dev[3] == 'v';
        const int playing = vol ? playV : playT;
        const float pos = vol ? vPos : tPos;
        const tg::Slot& ps = vol ? bank.vol[std::clamp(playing - 1, 0, tg::kSlots - 1)] : bank.time[std::clamp(playing - 1, 0, tg::kSlots - 1)];
        if (on && playing > 0) pui::devDotWant(dev, cv.p(gx0 + static_cast<float>(std::clamp(pos / std::max(0.25f, ps.len), 0.0f, 1.0f)) * (gx1 - gx0), 0).x);
      };
      if (ui.viewMode == 2) {
        const float halfH = (plotBot - plotTop - 6.0f) * 0.5f;
        playhead("tg.time", tHead, slotT.len, plotTop, plotTop + halfH);
        playhead("tg.vol", vHead, slotV.len, plotTop + halfH + 6.0f, plotBot);
      } else if (ui.viewMode == 0) {
        playhead("tg.time", tHead, slotT.len, plotTop, plotBot);
      } else {
        playhead("tg.vol", vHead, slotV.len, plotTop, plotBot);
      }

      // Bottom beat ruler
      ImGui::PushFont(app().fontMono, cv.font(7.5f));
      const int nMarks = 4;
      for (int i = 0; i <= nMarks; ++i) {
        const float fx = cv.p(gx0 + (gx1 - gx0) * static_cast<float>(i) / static_cast<float>(nMarks), 0).x;
        char bl[32];
        if (i == nMarks) {
          if (std::fabs(shownLen - 4.0) < 0.01) std::snprintf(bl, sizeof bl, "Bar 2");
          else std::snprintf(bl, sizeof bl, "Beat %g", shownLen + 1.0);
        } else {
          std::snprintf(bl, sizeof bl, "Beat %g", 1.0 + shownLen * i / static_cast<double>(nMarks));
        }
        const ImVec2 bsz = ui::TextSizeExact(bl);
        const float tx = (i == 0) ? fx : (i == nMarks ? fx - bsz.x : fx - bsz.x * 0.5f);
        cv.dl->AddText(ImVec2(tx, cv.p(0, beatRulerY).y), C.textFaint, bl);
      }
      ImGui::PopFont();
    }

    // Per-slot playback behaviour footer (y = 360..382)
    {
      if (toneToggleState("sl_link", 348, 360, 62, 22, i18n::tr("Link"), actSlot.link && !actVol, lime, true, !actVol,
                          actVol ? i18n::tr("Link: set on time slots (a time slot can pick the volume slot with the same number)")
                                 : i18n::tr("Link: this time slot also picks the volume slot with the same number")))
        actSlot.link = !actSlot.link, actChanged = true;

      if (toneToggleState("sl_keyh", 416, 360, 78, 22, "Key-Held", actSlot.keyHeld, actCol, true, true,
                          i18n::tr("Key-held: back to the previous slot when the note is released")))
        actSlot.keyHeld = !actSlot.keyHeld, actChanged = true;

      if (toneToggleState("sl_1sh", 500, 360, 78, 22, "One-Shot", actSlot.oneShot, actCol, true, true,
                          i18n::tr("One-shot: back to the first slot once the envelope has played")))
        actSlot.oneShot = !actSlot.oneShot, actChanged = true;

      static const char* fhNames[3] = {i18n::N_("Off"), i18n::N_("Last bar"), i18n::N_("Next bar")};
      const int curFh = std::clamp(actSlot.force, 0, 2);
      if (dropdownFace("sl_force", 584, 360, 148, 22, "Force Hold", i18n::tr(fhNames[curFh]), curFh ? actCol : C.text,
                       i18n::tr("Force hold: start the bar repeat when this slot starts"))) {
        ImGui::OpenPopup("##tg_fhp");
      }
      if (ImGui::BeginPopup("##tg_fhp")) {
        for (int i = 0; i < 3; ++i)
          if (ImGui::MenuItem(i18n::tr(fhNames[i]), nullptr, i == curFh) && i != curFh) actSlot.force = i, actChanged = true;
        ImGui::EndPopup();
      }

      static const char* psNames[7] = {i18n::N_("Off"),     i18n::N_("1/4 beat"), i18n::N_("1/2 beat"),   i18n::N_("1 beat"),
                                       i18n::N_("2 beats"), i18n::N_("4 beats"),  i18n::N_("Slot length")};  // K-504: its own length
      const int curPs = std::clamp(actSlot.pos, 0, tg::PosSlot);
      if (dropdownFace("sl_pos", 738, 360, 150, 22, "Pos Sync", i18n::tr(psNames[curPs]), C.text,
                       i18n::tr("Position sync: where in its envelope a newly started slot begins"))) {
        ImGui::OpenPopup("##tg_psp");
      }
      if (ImGui::BeginPopup("##tg_psp")) {
        for (int i = 0; i <= tg::PosSlot; ++i)
          if (ImGui::MenuItem(i18n::tr(psNames[i]), nullptr, i == curPs) && i != curPs) actSlot.pos = i, actChanged = true;
        ImGui::EndPopup();
      }
    }

    // Bottom slot summary & per-slot Trigger Sync strip (y = 388..408)
    {
      char sumBuf[128];
      std::snprintf(sumBuf, sizeof sumBuf, "SLOT PLAYBACK \xC2\xB7 T%d %s + V%d %s", ksT + 1, slotT.name[0] ? slotT.name : "-",
                    ksV + 1, slotV.name[0] ? slotV.name : "-");
      const ImVec2 sp0 = cv.p(348, 388), sp1 = cv.p(730, 408);
      ImGui::PushID("slot_ren");
      ImGui::SetCursorScreenPos(sp0);
      const bool srHit = ImGui::InvisibleButton("##sr", ImVec2(sp1.x - sp0.x, sp1.y - sp0.y)); gsf::live::item("slotName");
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Edit slot name..."), actSlot.name);  // K-475 A8f
      if (srHit) {
        std::snprintf(ui.rename, sizeof ui.rename, "%s", actSlot.name);
        ui.renameBank = actVol ? 1 : 0;
        ui.renameSlot = actKs;
      }
      const bool hov = ImGui::IsItemHovered();
      if (hov) a.setHint(i18n::tr("Click to rename the slot"));
      ImGui::PopID();
      ImGui::PushFont(app().fontMonoBold, cv.font(8.2f));
      const float sty = theme::textTop(ImGui::GetFont(), cv.font(8.2f), sp0.y, sp1.y - sp0.y);
      theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(8.2f), ImVec2(sp0.x, sty), sp1.x - sp0.x, hov ? C.text : C.textFaint, sumBuf);
      ImGui::PopFont();

      static const char* trNames[7] = {i18n::N_("Default"), i18n::N_("Off"), i18n::N_("1/4 beat"), i18n::N_("1/2 beat"),
                                       i18n::N_("1 beat"), i18n::N_("2 beats"), i18n::N_("4 beats")};
      const int curTr = std::clamp(actSlot.trig + 1, 0, 6);
      if (dropdownFace("sl_trig", 738, 388, 150, 20, "Slot Trig", i18n::tr(trNames[curTr]), curTr > 0 ? actCol : C.textDim,
                       i18n::tr("Trigger sync: when a newly picked slot starts"))) {
        ImGui::OpenPopup("##tg_trp");
      }
      if (ImGui::BeginPopup("##tg_trp")) {
        for (int i = 0; i < 7; ++i)
          if (ImGui::MenuItem(i18n::tr(trNames[i]), nullptr, i == curTr) && i != curTr) actSlot.trig = i - 1, actChanged = true;
        ImGui::EndPopup();
      }
    }

    if (changedT) commitSlot(a, t, st, false, ksT, slotT, "edit shuttle time slot");
    if (changedV) commitSlot(a, t, st, true, ksV, slotV, "edit shuttle volume slot");
  }

  // ================================================================ RIGHT RAIL: MIX · SMOOTH (6 dials)
  drawStripeCard(cv, 906, 48, 102, 366, amber);
  dusk::caption(cv, 914, 56, 86, "MIX \xC2\xB7 SMOOTH", nullptr);
  {
    const float cx = 957.0f;
    dusk::knob(a, t, cv, TgTimeMix, cx, 74, 22, "Time Mix", 90, lime, false, fmtPctInt);
    dusk::knob(a, t, cv, TgVolMix, cx, 130, 22, "Vol Mix", 90, amber, false, fmtPctInt);
    dusk::knob(a, t, cv, TgVolAttack, cx, 186, 22, "Vol Attack", 90, amber, false, fmtMsShort);
    dusk::knob(a, t, cv, TgVolRelease, cx, 242, 22, "Vol Release", 90, amber, false, fmtMsShort);
    dusk::knob(a, t, cv, TgTension, cx, 298, 22, "Tension", 90, violet, false, fmtSignedPct);
    dusk::knob(a, t, cv, TgScratch, cx, 354, 22, "Scratch", 90, cyan, false, fmtBeatsShort);
  }

  // ================================================================ BOTTOM-RIGHT: QUICK TIME EFFECT & 16-STEP RHYTHMIC GATE
  drawStripeCard(cv, 338, 420, 670, 184, violet);
  dusk::caption(cv, 348, 428, 650, "QUICK TIME EFFECT & 16-STEP RHYTHMIC GATE", "FALLBACK WHEN SLOT = OFF \xC2\xB7 BEAT SYNCED", violet);
  {
    static const char* modeLabels[8] = {"Off", "1/4", "1/8", "1/16", "1/32", "Half", "Tape", "Rev"};
    const int curMode = std::clamp(ival(st, TgMode, 0), 0, 7);
    toneSeg("tg_qmode", TgMode, 348, 446, 524, 22, modeLabels, 8, curMode, violet, 9.0f,
            [&](int idx) { a.doc.setParam(t.pid(TgMode), static_cast<double>(idx), false); });

    toneToggleParam("tg_gateon", TgGateOn, 882, 446, 116, 22, "Step Gate", amber, true, 9.2f);

    // Interactive 16-step rhythmic gate pad strip (TgGate..TgGate+15)
    auto [gp0, gp1] = dusk::well(cv, 348, 474, 650, 58);
    int activeSteps = 0;
    // K-538: the step the engine gates on: it counts sixteenths of the song's bar while the transport runs and no
    // volume slot plays (it was counted from the time slot's position, -1 when none played).
    const double songBeat = a.engine.position() / std::max(1, a.doc.song().ppq);
    const int curPlayStep = a.engine.playing() && playV == 0 ? (static_cast<int>(std::floor(std::fmod(songBeat, 4.0) * 4.0)) % kGateSteps) : -1;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) ui.gatePaintVal = -1;
    {
      const float padX = 6.0f, padY = 5.0f, gap = 3.0f;
      const float sw = (650.0f - padX * 2.0f - 15.0f * gap) / 16.0f;
      const float sh = 58.0f - padY * 2.0f - 12.0f;
      const bool gateEnabled = bval(st, TgGateOn);
      ImGui::PushID("tg_gsteps");
      for (int i = 0; i < kGateSteps; ++i) {
        const ParamId pid = t.pid(TgGate + i);
        const bool on = bval(st, TgGate + i, true);
        if (on) ++activeSteps;
        const float sx = 348.0f + padX + i * (sw + gap);
        const float sy = 474.0f + padY;
        const ImVec2 s0 = cv.p(sx, sy), s1 = cv.p(sx + sw, sy + sh);

        ImGui::PushID(i);
        ImGui::SetCursorScreenPos(s0);
        ImGui::InvisibleButton("##gs", ImVec2(std::max(1.0f, s1.x - s0.x), std::max(1.0f, s1.y - s0.y)));
        const bool hov = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        pui::devItemHere(pid);
        if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
          ui.gatePaintVal = on ? 0 : 1;
          a.doc.setParam(pid, static_cast<double>(ui.gatePaintVal), false);
        } else if (hov && ui.gatePaintVal >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left) && (on ? 1 : 0) != ui.gatePaintVal) {
          a.doc.setParam(pid, static_cast<double>(ui.gatePaintVal), true);
        }
        if (hov) a.setHint(keycaps::fill(on ? i18n::N_("Gate step %s: on   (click or drag to paint)") : i18n::N_("Gate step %s: off   (click or drag to paint)"), {std::to_string(i + 1)}));

        const bool isPlay = (i == curPlayStep);
        if (i == 0 || isPlay) {  // K-538 (--dev-input "dot tg.gate"): the lit step against the step the engine gates on
          const ImVec2 mid[2] = {ImVec2(cv.p(348.0f, 0).x, (s0.y + s1.y) * 0.5f), ImVec2(cv.p(998.0f, 0).x, (s0.y + s1.y) * 0.5f)};
          pui::devDotSet("tg.gate", ImVec2((s0.x + s1.x) * 0.5f, (s0.y + s1.y) * 0.5f), mid, 2, isPlay);
        }
        const ImU32 grpCol = ((i / 4) % 2 == 0) ? amber : C.accent;
        // K-633: the steps are one joined row cut into cells: an off step is the dark well (a field in Light), a lit one
        // the clear tint of its beat (quieter while Step Gate is off). The playing step takes the playhead's colour, an
        // empty one is lifted while it plays.
        const ImU32 stepCol = isPlay ? cyan : gateEnabled ? grpCol : theme::mix(C.textFaint, grpCol, 0.8f);
        const auto& TP = theme::pal();
        cv.dl->AddRectFilled(s0, s1, theme::trackFill(TP), cv.d(2.5f));
        ui::face::segment(cv.dl, s0, s1, cv.d(2.5f), on, hov || isPlay, false, false, stepCol, "K3Gb::gateStep");
        if (const ImU32 e = theme::trackEdge(TP); e && !on) cv.dl->AddRect(s0, s1, e, cv.d(2.5f), 0, 1.0f);
        togglelog::noteBox("K3Gb::gateStep", (std::to_string(i + 1) + (on ? " on" : " off")).c_str(), s0, s1);

        char nb[8];
        std::snprintf(nb, sizeof nb, "%d", i + 1);
        ImGui::PushFont(isPlay ? app().fontMonoBold : app().fontMono, cv.font(7.4f));
        const ImVec2 nsz = ui::TextSizeExact(nb);
        cv.dl->AddText(ImVec2((s0.x + s1.x - nsz.x) * 0.5f, s1.y + cv.d(2.0f)), isPlay ? cyan : (i % 4 == 0 ? C.text : C.textFaint), nb);
        ImGui::PopFont();
        ImGui::PopID();
      }
      ImGui::PopID();
    }
    (void)gp0;
    (void)gp1;

    // Row 3: Gate Smoothing, Master Dry / Wet Mix, and Active Steps live readout bar
    dusk::valueBar(a, t, cv, TgSmooth, 348, 540, 212, 24, "Gate Smoothing", amber);
    dusk::valueBar(a, t, cv, TgMix, 570, 540, 212, 24, "Master Dry / Wet Mix", lime, fmtPctInt);
    {
      char ab[40];
      if (curPlayStep >= 0) std::snprintf(ab, sizeof ab, "%d / 16 \xC2\xB7 Beat %.2f", activeSteps, std::fmod(songBeat, 4.0) + 1.0);
      else std::snprintf(ab, sizeof ab, "%d / 16 \xC2\xB7 Ready", activeSteps);
      dusk::plainReadout(cv, 792, 540, 206, 24, "Active Steps", ab, cyan, 9.4f);
    }

    // K-504 (GitHub #49): Follow Kerf. The link writes volume slot 36 from a Kerf channel's regions
    // (engine/ShuttleKerf.h): switching it on selects that slot; off keeps the last pattern.
    {
      const Song& song = a.doc.song();
      const bool following = bval(st, TgFollowKerf);
      const ObjectId kerfId = shuttlekerf::kerfOf(st);
      const Channel* kc = song.channel(kerfId);
      if (kc && kc->plugin.type != "gl.slicer") kc = nullptr;
      std::vector<const Channel*> kerfs;
      for (const Channel& c : song.channels)
        if (c.plugin.type == "gl.slicer") kerfs.push_back(&c);
      // One undo step: the switch (or the Kerf picked) and the pattern it gives.
      auto commitFollow = [&](bool on, ObjectId kerf, const char* what) {
        PluginState ns = st;
        ns.params[static_cast<size_t>(TgFollowKerf)] = on ? 1.f : 0.f;
        ns.params[static_cast<size_t>(TgKerfChannel)] = static_cast<float>(kerf);
        const Channel* c = song.channel(kerf);
        if (on && c && c->plugin.type == "gl.slicer") {
          PluginState applied;
          shuttlekerf::applyFollow(ns, shuttlekerf::kerfLoop(c->plugin, song.tempo, song.ppq, false), c->name, applied, true);
          ns = applied;
        }
        setPluginState(a, t, ns, what);
      };
      cv.dl->AddLine(cv.p(348, 568), cv.p(998, 568), C.cardBorder, 1.0f);
      // The row's four cells sit on the gate pad grid above: pads 1-4, 5-8, 9-12, 13-16 (same inner edges, same
      // gaps); the outer two reach out to the row above (Gate Smoothing's left edge, Active Steps' right edge).
      const float pw = (650.0f - 6.0f * 2.0f - 15.0f * 3.0f) / 16.0f;
      const float cellW = 4.0f * pw + 3.0f * 3.0f;
      auto cellX = [&](int g) { return 348.0f + 6.0f + static_cast<float>(g) * 4.0f * (pw + 3.0f); };
      if (toneToggleState("tg_kerf", 348, 572, cellX(0) + cellW - 348.0f, 18, i18n::tr("Follow Kerf"), following, lime, true, true,
                          i18n::tr("Follow Kerf: the gate opens on every region start of the chosen Kerf channel (volume slot 36)"))) {
        ObjectId pick = kc ? kerfId : kNoId;
        if (!following && pick == kNoId && !kerfs.empty()) pick = kerfs.front()->id;
        commitFollow(!following, pick, following ? "stop following kerf" : "follow kerf");
      }
      std::string kname = kc ? kc->name : std::string(i18n::tr(kerfs.empty() ? "No Kerf channel" : "Choose"));
      if (dropdownFace("tg_kerfpick", cellX(1), 572, cellW, 18, i18n::tr("Channel"), kname.c_str(), kc ? C.text : C.textDim,
                       i18n::tr("The Kerf channel whose regions Shuttle follows"))) {
        ImGui::OpenPopup("##tg_kerfp");
      }
      ImGui::SetNextWindowPos(cv.p(cellX(1), 592));
      if (ImGui::BeginPopup("##tg_kerfp")) {
        if (kerfs.empty()) ImGui::TextDisabled("%s", i18n::tr("Add a Kerf channel first"));
        for (const Channel* c : kerfs) {
          ImGui::PushID(static_cast<int>(c->id));
          if (ImGui::MenuItem(c->name.c_str(), nullptr, c->id == kerfId) && c->id != kerfId) commitFollow(true, c->id, "follow kerf");
          ImGui::PopID();
        }
        ImGui::EndPopup();
      }
      dusk::valueBar(a, t, cv, TgKerfOpen, cellX(2), 572, cellW, 18, "", lime, fmtPctInt);
      {  // its label, on the value's baseline (the bar's own label sits half a pixel off the mono value at this height)
        const ImVec2 p0 = cv.p(cellX(2), 572), p1 = cv.p(cellX(2) + cellW, 590);
        const float sz = cv.font(10.2f), boxH = p1.y - p0.y - cv.d(2.0f);
        ImFontBaked* mono = app().fontMono ? app().fontMono->GetFontBaked(sz) : nullptr;
        const ImFontGlyph* mh = mono ? mono->FindGlyph('H') : nullptr;
        ImGui::PushFont(nullptr, sz);
        ImFontBaked* own = ImGui::GetFont()->GetFontBaked(sz);
        const ImFontGlyph* oh = own ? own->FindGlyph('H') : nullptr;
        const float base = mh ? theme::textTop(app().fontMono, sz, p0.y, boxH) + mh->Y1 : 0.0f;
        const float ly = (mh && oh) ? base - oh->Y1 : theme::textTop(ImGui::GetFont(), sz, p0.y, boxH);
        cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
        cv.dl->AddText(ImVec2(p0.x + cv.d(7.0f), ly), C.textDim, i18n::tr("Gate Open"));
        cv.dl->PopClipRect();
        ImGui::PopFont();
      }
      {  // what the link follows now
        const ImVec2 p0 = cv.p(cellX(3), 572), p1 = cv.p(998, 590);
        cv.dl->AddRectFilled(p0, p1, C.fieldBg, cv.d(3.0f));
        cv.dl->AddRect(p0, p1, C.fieldBorder, cv.d(3.0f), 0, 1.0f);
        char sb[64];
        ImU32 col = C.textDim;
        const shuttlekerf::KerfLoop kl = kc ? shuttlekerf::kerfLoop(kc->plugin, song.tempo, song.ppq, false) : shuttlekerf::KerfLoop{};
        if (!kc) std::snprintf(sb, sizeof sb, "%s", i18n::tr("Not linked"));
        else if (!kl.ok) std::snprintf(sb, sizeof sb, "%s", i18n::tr(kl.pending ? "Reading the loop" : "No regions yet"));
        else {
          std::snprintf(sb, sizeof sb, "%s \xC2\xB7 %s", i18n::plural(static_cast<long>(kl.starts.size()), "%d region", "%d regions").c_str(),
                        i18n::plural(kl.bars, "%d bar", "%d bars").c_str());
          col = following ? cyan : C.textDim;
        }
        ImGui::PushFont(nullptr, cv.font(9.2f));  // the picker's font and size: one baseline along the row
        theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.2f), p0, p1, col, sb);
        ImGui::PopFont();
        if (ImGui::IsMouseHoveringRect(p0, p1))
          a.setHint(following ? i18n::tr("Following: volume slot 36 opens on every region start; it keeps the last pattern when the link is off")
                              : i18n::tr("Not following: the last pattern stays in volume slot 36"));
      }
    }
  }

  dusk::end(cv);
}

}  // namespace gl
