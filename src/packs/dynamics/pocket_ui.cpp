// Gridline — "dynamics" pack: Pocket FX editor (gl.pocketrack), 800 px wide, round 21 Option A.
//   title band (wordmark, tagline);
//   four slot cards top to bottom, the order the signal runs through them. Each card: the module picker (a new
//   module loads its own defaults, one undo step, as before), On, and the slot's Out, Dry / wet and Wet
//   balance; a used slot then shows its module's own controls as knobs, nine to a row (76 px cells). An empty
//   slot folds to its one row, so the used ones have the room. The height follows the modules loaded.
// All 140 parameters keep their ids, ranges and defaults; every knob has drag, double-click reset, the
// parameter menu and one undo step per gesture.
#include <algorithm>
#include <cmath>
#include <string>
#include "../models/b21_ui.h"
#include "hb2_parts.h"
#include "dynamics.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::dynamics {

void editorPocket(App& a, const PluginTarget& t, float width);

namespace {

using dusk::Canvas;
namespace lg = dusk::lg;

constexpr float kW = 800.0f, kM = 14.0f, kG = 10.0f, kIn = 12.0f, kCell = 76.0f, kKnob = 36.0f, kRowH = 78.0f;
constexpr float kTop = 48.0f, kHead = 38.0f + lg::kCtl + kIn;  // title line and the module row
constexpr float kFolded = 40.0f;  // an empty slot: its title line with the picker in it
constexpr int kPerRow = 9;
constexpr const char* kType = "gl.pocketrack";

int moduleOf(const PluginState& s, int slot) {
  const size_t k = static_cast<size_t>(pkParam(slot, PkType));
  return k < s.params.size() ? std::clamp(static_cast<int>(std::lround(s.params[k])), 0, kPkTypes - 1) : 0;
}

// The module's controls (index 1..30 with a name).
int controlCount(int type) {
  int n = 0;
  for (int i = 1; i < kPkParams; ++i)
    if (pocketParamName(type, i)) ++n;
  return n;
}

float slotHeight(int type) {
  if (type == 0) return kFolded;
  const int n = controlCount(type);
  const int rows = n == 0 ? 0 : (n + kPerRow - 1) / kPerRow;
  return kHead + (rows == 0 ? 30.0f : rows * kRowH) + 4.0f;
}

// The module picker: a field with the module's name; the list loads the chosen module's defaults.
void modulePicker(App& a, const PluginTarget& t, const Canvas& cv, const PluginState& s, int slot, float x, float y, float w, float h) {
  const int type = moduleOf(s, slot);
  const ParamId pid = t.pid(pkParam(slot, PkType));
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  if (ImGui::InvisibleButton("module##pk", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)))) ImGui::OpenPopup("##pkmods");
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  if (auto d = describeParam(a.doc.song(), pid)) pui::paramMenuItem(a, pid, *d);
  if (hov) a.setHint(keycaps::fill(i18n::N_("Module: %s   (click to pick: loads its defaults \xC2\xB7 right-click for menu)"), {pocketModuleName(type)}));
  const auto& C = cv.c;
  const float r = cv.d(4.0f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(C.fieldBg, C.raisedTop, 0.25f) : C.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? C.onBorder : C.fieldBorder, r, 0, 1.0f);
  const float chevX = p1.x - cv.d(11.0f);
  dusk::chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(3.4f), C.textDim);
  ImGui::PushFont(nullptr, cv.font(lg::kFBody));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(lg::kFBody), p0.y, p1.y - p0.y);
  cv.dl->PushClipRect(p0, ImVec2(chevX - cv.d(6.0f), p1.y), true);
  cv.dl->AddText(ImVec2(p0.x + cv.d(9.0f), ty), type == 0 ? C.textDim : C.textHi, i18n::tr(pocketModuleName(type)));
  cv.dl->PopClipRect();
  ImGui::PopFont();
  lg::geo("btn", "module", x, y, w, h);
  if (ImGui::BeginPopup("##pkmods")) {
    for (int ty2 = 0; ty2 < kPkTypes; ++ty2) {
      const char* n = pocketModuleName(ty2);
      if (!*n) continue;
      if (ImGui::Selectable(i18n::tr(n), ty2 == type) && ty2 != type) {
        PluginState ns = s;
        if (ns.params.size() < static_cast<size_t>(PkCount)) ns.params.resize(static_cast<size_t>(PkCount), 0.f);
        float d[kPkParams];
        pocketModuleDefaults(ty2, d);
        ns.params[static_cast<size_t>(pkParam(slot, PkType))] = static_cast<float>(ty2);
        for (int i = 0; i < kPkParams; ++i) ns.params[static_cast<size_t>(pkParam(slot, PkP0 + i))] = d[i];
        setPluginState(a, t, ns, "change module");
      }
    }
    ImGui::EndPopup();
  }
}

}  // namespace

void editorPocket(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState s = *sp;
  float kH = kTop;
  for (int slot = 0; slot < kPkSlots; ++slot) kH += slotHeight(moduleOf(s, slot)) + kG;
  kH += kM - kG;
  ImGui::PushID(kType);
  const Canvas cv = dusk::begin(width, kW, kH, pui::headerDrawn(t) ? 40.0f : -1.0f);  // B2: the band carries only the name
  lg::traceCanvas(cv);
  const ImU32 fam = k401fx::familyColour(kType);
  const ImU32 slotCol[4] = {fam, theme::litRole(theme::role::kSlice), theme::litRole(theme::role::kDraw), theme::litRole(theme::role::kSnap)};
  const ImU32 wrapCol = theme::litRole(theme::role::kPlay);
  k401fx::titleBand(a, cv, kType, kW);
  float y = kTop;
  const float cw = kW - 2 * kM;
  for (int slot = 0; slot < kPkSlots; ++slot) {
    ImGui::PushID(slot);
    const int type = moduleOf(s, slot);
    const float h = slotHeight(type);
    const std::string title = std::string(i18n::tr("Slot")) + " " + std::to_string(slot + 1);
    const std::string name = "slot" + std::to_string(slot + 1);
    lg::card(cv, name.c_str(), kM, y, cw, h, title.c_str(), slotCol[slot], type == 0 ? "empty" : nullptr, type != 0);
    // the module row: picker, On, Out, Dry / wet, Wet balance
    const float ry = type == 0 ? y + 7.0f : y + 38.0f;
    float x = type == 0 ? kM + kIn + kCell : kM + kIn;
    modulePicker(a, t, cv, s, slot, x, ry, 2 * kCell - 8, lg::kCtl);  // K-544 (batch 4): 8 px before the On pair
    x += 2 * kCell;
    if (type != 0) {
      lg::toggle(a, t, cv, pkParam(slot, PkP0), x, ry, kCell - 4, lg::kCtl, "On", slotCol[slot]);
      x += kCell + 8;
      const float bw = (kM + cw - kIn - x - 16) / 3.0f;
      lg::valueBar(a, t, cv, pkParam(slot, PkPost), x, ry, bw, lg::kCtl, "Out", wrapCol);
      lg::valueBar(a, t, cv, pkParam(slot, PkMix), x + bw + 8, ry, bw, lg::kCtl, "Dry / wet", wrapCol);
      lg::valueBar(a, t, cv, pkParam(slot, PkPan), x + 2 * (bw + 8), ry, bw, lg::kCtl, "Wet balance", wrapCol);
      // the module's own controls
      int col = 0, row = 0;
      for (int i = 1; i < kPkParams; ++i) {
        const char* n = pocketParamName(type, i);
        if (!n) continue;
        const std::string label = n;  // the name buffer is reused by the next call
        const float cx = kM + kIn + kCell * (static_cast<float>(col) + 0.5f), ky = y + kHead + kRowH * static_cast<float>(row);
        lg::knob(a, t, cv, pkParam(slot, PkP0 + i), cx, ky, kKnob, label.c_str(), kCell, slotCol[slot]);
        if (++col == kPerRow) col = 0, ++row;
      }
      if (controlCount(type) == 0)
        lg::text(cv, nullptr, lg::kFLabel, kM + kIn, y + kHead + 4, cv.c.textDim, i18n::tr("This module has no controls of its own."));
    }
    y += h + kG;
    ImGui::PopID();
  }
  hb2::trace(t, kType, cv.p(0, pui::headerDrawn(t) ? 40.0f : 0.0f).y, cv.p(0, kH).y);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::dynamics
