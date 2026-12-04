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
//                 pad strip, Gate Smoothing, Master Dry/Wet Mix, and live Active Steps bar
//
// 100% theme::pal() / theme::litRole() compliant — zero hardcoded colour literals, crisp in
// both Studio Dark and Studio Light.
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include "../core/I18n.h"
#include "../engine/Program.h"
#include "../engine/TimeGateSlots.h"
#include "DuskGridUi.h"
#include "EnvEditor.h"
#include "LayoutAudit.h"
#include "PluginEditorsCommon.h"
#include "PluginSkin.h"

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
    const float r = cv.d(3.0f);
    for (int i = 0; i < count; ++i) {
      const float sx = x + cw * static_cast<float>(i);
      const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < count ? 1.5f : 0.0f), y + h);
      ImGui::PushID(i);
      ImGui::SetCursorScreenPos(p0);
      if (ImGui::InvisibleButton("##sg", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y))) && i != curIdx) onSelect(i);
      const bool hov = ImGui::IsItemHovered(), on = (i == curIdx);
      if (param >= 0 && i == 0) pui::devItemHere(pid);
      if (on) {
        const ImU32 tTop = theme::mix(P.surface800, toneCol, C.dark ? 0.24f : 0.18f);
        const ImU32 tBot = theme::mix(P.surface900, toneCol, C.dark ? 0.14f : 0.10f);
        dusk::vgradRect(cv.dl, p0, p1, tTop, tBot, r);
        cv.dl->AddRect(p0, p1, theme::withAlpha(toneCol, C.dark ? 0.72f : 0.85f), r, 0, 1.0f);
        cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.5f), p1.y - cv.d(2.8f)), ImVec2(p1.x - cv.d(3.5f), p1.y - cv.d(0.8f)), toneCol, 1.0f);
      } else {
        dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
        cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
        cv.dl->AddRect(p0, p1, C.raisedBorder, r, 0, 1.0f);
      }
      ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(fontPt));
      const ImU32 txtCol = on ? (C.dark ? toneCol : C.textHi) : hov ? C.text : C.textDim;
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fontPt), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)), txtCol, labels[i]);
      ImGui::PopFont();
      if (hov && desc) a.setHint(desc->name + ": " + labels[i]);
      ImGui::PopID();
    }
    ImGui::PopID();
  };

  auto toneToggleParam = [&](const char* idTag, int param, float x, float y, float w, float h, const char* label, ImU32 toneCol, bool withLed = true,
                             float fontPt = 9.2f) {
    const Song& song = a.doc.song();
    const ParamId pid = t.pid(param);
    auto desc = describeParam(song, pid);
    if (!desc) return;
    const bool on = getParam(song, pid).value_or(0.0) >= 0.5;
    ImGui::PushID(idTag);
    const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
    ImGui::SetCursorScreenPos(p0);
    const bool clicked = ImGui::InvisibleButton("##tg", cv.sz(w, h));
    const bool hov = ImGui::IsItemHovered();
    pui::paramMenuItem(a, pid);
    pui::devItemHere(pid);
    if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
    const float r = cv.d(3.0f);
    if (on) {
      const ImU32 tTop = theme::mix(P.surface800, toneCol, C.dark ? 0.24f : 0.18f);
      const ImU32 tBot = theme::mix(P.surface900, toneCol, C.dark ? 0.14f : 0.10f);
      dusk::vgradRect(cv.dl, p0, p1, tTop, tBot, r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(toneCol, C.dark ? 0.72f : 0.85f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.5f), p1.y - cv.d(2.8f)), ImVec2(p1.x - cv.d(3.5f), p1.y - cv.d(0.8f)), toneCol, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, C.raisedBorder, r, 0, 1.0f);
    }
    const float fsz = cv.font(fontPt);
    ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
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
      const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - (on ? cv.d(1.5f) : 0.0f));
      cv.dl->PushClipRect(ImVec2(p0.x + cv.d(16.0f), p0.y), ImVec2(p1.x - cv.d(3.0f), p1.y), true);
      cv.dl->AddText(ImVec2(p0.x + cv.d(17.0f), ty), on ? C.textHi : hov ? C.text : C.textDim, label);
      cv.dl->PopClipRect();
    } else {
      theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                        on ? (C.dark ? toneCol : C.textHi) : hov ? C.text : C.textDim, label);
    }
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + (on ? i18n::tr("on") : i18n::tr("off")));
    ImGui::PopID();
  };

  auto toneToggleState = [&](const char* idTag, float x, float y, float w, float h, const char* label, bool on, ImU32 toneCol, bool withLed,
                             bool enabled, const char* hint) -> bool {
    ImGui::PushID(idTag);
    const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
    ImGui::SetCursorScreenPos(p0);
    ImGui::BeginDisabled(!enabled);
    const bool clicked = ImGui::InvisibleButton("##ts", cv.sz(w, h));
    ImGui::EndDisabled();
    const bool hov = enabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    const float r = cv.d(3.0f);
    const bool lit = on && enabled;
    if (lit) {
      const ImU32 tTop = theme::mix(P.surface800, toneCol, C.dark ? 0.24f : 0.18f);
      const ImU32 tBot = theme::mix(P.surface900, toneCol, C.dark ? 0.14f : 0.10f);
      dusk::vgradRect(cv.dl, p0, p1, tTop, tBot, r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(toneCol, C.dark ? 0.72f : 0.85f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.5f), p1.y - cv.d(2.8f)), ImVec2(p1.x - cv.d(3.5f), p1.y - cv.d(0.8f)), toneCol, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, C.raisedBorder, r, 0, 1.0f);
    }
    const float fsz = cv.font(9.0f);
    ImGui::PushFont(lit ? app().fontBold : nullptr, fsz);
    const ImU32 fg = !enabled ? C.textFaint : lit ? C.textHi : hov ? C.text : C.textDim;
    if (withLed) {
      const ImVec2 lc(p0.x + cv.d(9.5f), (p0.y + p1.y) * 0.5f);
      const float lr = cv.d(2.6f);
      if (lit) {
        if (C.dark) cv.dl->AddCircleFilled(lc, lr * 2.0f, theme::withAlpha(toneCol, 0.25f), 14);
        cv.dl->AddCircleFilled(lc, lr, toneCol, 14);
      } else {
        cv.dl->AddCircleFilled(lc, lr, C.fieldBg, 14);
        cv.dl->AddCircle(lc, lr, C.textFaint, 14, 1.0f);
      }
      const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - (lit ? cv.d(1.5f) : 0.0f));
      cv.dl->PushClipRect(ImVec2(p0.x + cv.d(16.0f), p0.y), ImVec2(p1.x - cv.d(3.0f), p1.y), true);
      cv.dl->AddText(ImVec2(p0.x + cv.d(17.0f), ty), fg, label);
      cv.dl->PopClipRect();
    } else {
      theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, ImVec2(p1.x, p1.y - (lit ? cv.d(1.5f) : 0.0f)), fg, label);
    }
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
      const float r = cv.d(4.0f);
      if (holdOn) {
        if (C.dark) cv.dl->AddRectFilled(ImVec2(p0.x - cv.d(2), p0.y - cv.d(2)), ImVec2(p1.x + cv.d(2), p1.y + cv.d(2)), theme::withAlpha(lime, 0.22f), r + cv.d(2));
        dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, lime, C.dark ? 0.42f : 0.28f), theme::mix(P.surface900, lime, C.dark ? 0.26f : 0.16f), r);
        cv.dl->AddRect(p0, p1, lime, r, 0, 1.2f);
        cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4), p1.y - cv.d(3)), ImVec2(p1.x - cv.d(4), p1.y - cv.d(1)), lime, 1.0f);
      } else {
        dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, lime, 0.12f) : C.raisedTop, C.raisedBot, r);
        cv.dl->AddRect(p0, p1, theme::withAlpha(lime, hov ? 0.78f : 0.42f), r, 0, 1.0f);
      }
      ImGui::PushFont(app().fontBold, cv.font(10.5f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(10.5f), p0, p1, holdOn ? C.textHi : (C.dark ? lime : C.text), i18n::tr("HOLD"));
      ImGui::PopFont();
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
      if (ImGui::InvisibleButton("##ch", ImVec2(p1.x - p0.x, p1.y - p0.y))) {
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
    toneToggleParam("tg_midi", TgMidiTrigger, 496, 13, 114, 22, "Note Triggers", lime, true, 9.0f);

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
      if (on) {
        const ImU32 top = theme::mix(P.surface800, ln, C.dark ? 0.24f : 0.20f);
        const ImU32 bot = theme::mix(P.surface900, ln, C.dark ? 0.14f : 0.12f);
        dusk::vgradRect(cv.dl, a0, a1, hov ? theme::mix(top, C.text, 0.06f) : top, bot, r);
        cv.dl->AddRect(a0, a1, playing ? ln : theme::withAlpha(ln, C.dark ? 0.78f : 0.88f), r, 0, playing ? 1.4f : 1.0f);
      } else {
        cv.dl->AddRectFilled(a0, a1, hov ? theme::mix(C.fieldBg, C.raisedTop, 0.28f) : C.fieldBg, r);
        cv.dl->AddRect(a0, a1, editing ? theme::withAlpha(ln, 0.50f) : C.fieldBorder, r, 0, 1.0f);
      }

      // Mini-envelope curve in lower 50% of slot cell
      const float cellH = a1.y - a0.y;
      drawMiniEnv(cv, sl, ImVec2(a0.x + cv.d(4.0f), a0.y + cellH * 0.48f), ImVec2(a1.x - cv.d(4.0f), a1.y - cv.d(3.5f)),
                  on ? (C.dark ? C.textHi : ln) : ln, on ? 0.22f : 0.10f, on ? 0.92f : 0.62f);

      // Slot number + name in top band
      char numBuf[16];
      std::snprintf(numBuf, sizeof numBuf, "%d", s + 1);
      ImGui::PushFont(app().fontMono, cv.font(8.2f));
      const float nw = ui::TextSizeExact(numBuf).x;
      const float ny = a0.y + cv.d(2.0f);
      cv.dl->AddText(ImVec2(a0.x + cv.d(4.5f), ny), on ? ln : C.textFaint, numBuf);
      ImGui::PopFont();

      if (sl.name[0]) {
        ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(8.2f));
        const float maxW = std::max(4.0f, (a1.x - a0.x) - cv.d(12.0f) - nw);
        theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(8.2f), ImVec2(a0.x + cv.d(7.5f) + nw, ny), maxW, on ? C.textHi : C.text, sl.name);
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
    if (ImGui::InputText("##nm", ui.rename, sizeof ui.rename, ImGuiInputTextFlags_EnterReturnsTrue)) {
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
    dusk::valueBar(a, t, cv, TgRAttack, 22, 553, 96, 20, "Ref Att", refCol, fmtIntVal);
    dusk::valueBar(a, t, cv, TgRRelease, 123, 553, 96, 20, "Ref Rel", refCol, fmtIntVal);
    dusk::valueBar(a, t, cv, TgRScratch, 224, 553, 96, 20, "Ref Scr", refEngine ? cyan : C.textDim, fmtDec2);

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

    if (toneToggleState("tg_step", 588, 56, 46, 22, i18n::tr("Step"), ui.step, actCol, false, true,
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
      const double activeBeat = (playT > 0 && tPos >= 0.0f) ? std::fmod(static_cast<double>(tPos), shownLen)
                                : (playV > 0 && vPos >= 0.0f) ? std::fmod(static_cast<double>(vPos), shownLen)
                                                              : -1.0;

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
        const double sampleBeat = activeBeat >= 0.0 ? std::fmod(activeBeat, static_cast<double>(slotT.len)) : static_cast<double>(slotT.len) * 0.5;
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
          const float ty = std::clamp(yy - lsz.y * 0.5f, e0.y, e1.y - lsz.y);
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
          const float ty = std::clamp(yy - lsz.y * 0.5f, e0.y, e1.y - lsz.y);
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

      // Unified synced cyan playhead across both lanes
      if (activeBeat >= 0.0 && shownLen > 0.0) {
        const float phFrac = static_cast<float>(std::clamp(activeBeat / shownLen, 0.0, 1.0));
        const float phX = cv.p(gx0 + phFrac * (gx1 - gx0), 0).x;
        const float py0 = cv.p(0, plotTop + 14.0f).y;
        const float py1 = cv.p(0, plotBot).y;
        cv.dl->PushClipRect(wp0, wp1, true);
        cv.dl->AddLine(ImVec2(phX, py0), ImVec2(phX, py1), cyan, cv.d(1.6f));
        cv.dl->AddTriangleFilled(ImVec2(phX - cv.d(4.0f), py0), ImVec2(phX + cv.d(4.0f), py0), ImVec2(phX, py0 + cv.d(5.5f)), cyan);
        cv.dl->PopClipRect();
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

      static const char* psNames[6] = {i18n::N_("Off"), i18n::N_("1/4 beat"), i18n::N_("1/2 beat"),
                                       i18n::N_("1 beat"), i18n::N_("2 beats"), i18n::N_("4 beats")};
      const int curPs = std::clamp(actSlot.pos, 0, 5);
      if (dropdownFace("sl_pos", 738, 360, 150, 22, "Pos Sync", i18n::tr(psNames[curPs]), C.text,
                       i18n::tr("Position sync: where in its envelope a newly started slot begins"))) {
        ImGui::OpenPopup("##tg_psp");
      }
      if (ImGui::BeginPopup("##tg_psp")) {
        for (int i = 0; i < 6; ++i)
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
      if (ImGui::InvisibleButton("##sr", ImVec2(sp1.x - sp0.x, sp1.y - sp0.y))) {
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
    const int curPlayStep = (tPos >= 0.0f) ? (static_cast<int>(std::floor(std::fmod(tPos, 4.0f) * 4.0f)) % kGateSteps) : -1;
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
        if (hov) a.setHint("Gate step " + std::to_string(i + 1) + ": " + (on ? "on" : "off") + "   (click or drag to paint)");

        const bool isPlay = (i == curPlayStep);
        const ImU32 grpCol = ((i / 4) % 2 == 0) ? amber : C.accent;
        const float r = cv.d(2.5f);
        if (on) {
          const ImU32 fillBg = theme::mix(C.fieldBg, isPlay ? cyan : grpCol, C.dark ? (gateEnabled ? 0.34f : 0.22f) : (gateEnabled ? 0.26f : 0.16f));
          cv.dl->AddRectFilled(s0, s1, hov ? theme::mix(fillBg, C.text, 0.08f) : fillBg, r);
          cv.dl->AddRect(s0, s1, isPlay ? cyan : theme::withAlpha(grpCol, gateEnabled ? 0.85f : 0.55f), r, 0, isPlay ? 1.5f : 1.0f);
          cv.dl->AddRectFilled(ImVec2(s0.x + cv.d(2.0f), s1.y - cv.d(3.8f)), ImVec2(s1.x - cv.d(2.0f), s1.y - cv.d(1.4f)),
                               isPlay ? cyan : theme::withAlpha(grpCol, gateEnabled ? 0.95f : 0.60f), cv.d(1.0f));
        } else {
          cv.dl->AddRectFilled(s0, s1, hov ? theme::mix(C.fieldBg, C.raisedTop, 0.25f) : C.fieldBg, r);
          cv.dl->AddRect(s0, s1, isPlay ? cyan : C.fieldBorder, r, 0, isPlay ? 1.4f : 1.0f);
        }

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
      const ImVec2 p0 = cv.p(792, 540), p1 = cv.p(998, 564);
      const float r = cv.d(3.0f);
      cv.dl->AddRectFilled(p0, p1, C.fieldBg, r);
      cv.dl->AddRect(p0, p1, C.fieldBorder, r, 0, 1.0f);
      const float frac = static_cast<float>(activeSteps) / static_cast<float>(kGateSteps);
      if (frac > 0.01f) {
        const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f);
        cv.dl->AddRectFilled(ImVec2(bx0, p1.y - cv.d(3.0f)), ImVec2(bx0 + (bx1 - bx0) * frac, p1.y - cv.d(1.0f)),
                             theme::withAlpha(cyan, 0.85f), 1.0f);
      }
      ImGui::PushFont(nullptr, cv.font(9.8f));
      const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.8f), p0.y, p1.y - p0.y - cv.d(2.0f));
      cv.dl->AddText(ImVec2(p0.x + cv.d(7.0f), ly), C.textDim, "Active Steps");
      ImGui::PopFont();
      char ab[40];
      if (tPos >= 0.0f) std::snprintf(ab, sizeof ab, "%d / 16 \xC2\xB7 Beat %.2f", activeSteps, std::fmod(tPos, 4.0f) + 1.0f);
      else std::snprintf(ab, sizeof ab, "%d / 16 \xC2\xB7 Ready", activeSteps);
      ImGui::PushFont(app().fontMono, cv.font(9.4f));
      const ImVec2 asz = ui::TextSizeExact(ab);
      const float ay = theme::textTop(ImGui::GetFont(), cv.font(9.4f), p0.y, p1.y - p0.y - cv.d(2.0f));
      cv.dl->AddText(ImVec2(p1.x - cv.d(7.0f) - asz.x, ay), cyan, ab);
      ImGui::PopFont();
    }

    ImGui::PushFont(nullptr, cv.font(9.1f));
    cv.dl->AddText(cv.p(348, 574), C.textDim,
                   "Quick Time Effect & 16-Step Gate process audio immediately when Time/Volume Slot is set to Off.");
    ImGui::PopFont();
  }

  dusk::end(cv);
}

}  // namespace gl
