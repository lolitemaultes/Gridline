// Gridline - K-542 (user 2026-12-17): the one On/Off control. An on/off setting is an explicit [Off | On] pair on one
// track, never a button with an LED dot. Every caller draws it through ui::onOffPair: the Dusk Grid helpers
// (dusk::onOff / onOffDraw, so every pack's switch) and Plasma's own onOffPair, which only pass their sizes.
// The control:
//   - one track; the chosen side is the K-542 soft tint (On in the section's colour, Off in a neutral grey) with its
//     word in that colour; the other word is quiet, brighter on hover; disabled: faint words on a flat track;
//   - a click on a side picks it; one keyboard stop (the On side): Space / Enter switches it, and the accent focus
//     ring goes round the whole pair while the keyboard is on it;
//   - its spoken name "<what> on/off" is the focus item's label (and is noted in the toggle draw-log).
// The caller writes the value (one undo step: Document::setParam / setPluginState) and pushes its own ImGui ID.
#pragma once
#include "A11yTree.h"  // K-475 A8b
#include "ColourKeep.h"  // K-598
#include <algorithm>
#include <functional>
#include <string>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "ButtonFace.h"
#include "Theme.h"
#include "ToggleLog.h"
#include "icons/IconTexture.h"

namespace gl::ui {

struct OnOffStyle {
  float trackRound = 4.0f;  // px, as drawn
  float inset = 2.0f;       // the sides inside the track (and the gap between them), px
  float faceRound = 3.0f;
  float fontPx = 13.0f;
  ImFont* chosenFont = nullptr;  // the chosen side's word (a bold face), nullptr = the current font
  ImU32 accent = 0;              // the section's colour (0 = the theme's accent)
  bool dimmed = false;           // the setting does not apply now (drawn disabled, still switches)
  // the words' line top for (font, size, face top, face height): the caller's row rule, so "Off" / "On" sit on the
  // baseline the other texts of their row use (nullptr: theme::textTop, the words' own cap-centred line)
  float (*textTop)(ImFont*, float, float, float) = nullptr;
  // the box the words are centred in (screen px; height 0: each side's face): the caller's row box when its fields
  // centre their text in less than their height (a field whose bottom bar takes its last pixels)
  float textBoxTop = 0.0f, textBoxH = 0.0f;
  bool track = true;  // false: the caller has drawn the frame, one round a name and this pair
};

// "<what> on/off", the control's spoken name (translated).
inline std::string onOffName(const char* what) {
  return std::string(what && *what ? i18n::tr(what) : i18n::tr("Switch")) + " " + i18n::tr("on/off");
}

// The pair in [a, b] (screen px). Returns the side picked this frame (0 off, 1 on) or -1. `perSide(i)` runs after each
// side's item (hints, menus, GSF names). `who` names the caller in the toggle draw-log.
inline int onOffPair(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on, const std::string& spoken, const OnOffStyle& st,
                     const std::function<void(int)>& perSide, const char* who) {
  togglelog::noteName(who, spoken.c_str());
  togglelog::notePairHeight(who, b.y - a.y);
  const theme::Palette& P = theme::pal();
  if (st.track) face::track(dl, a, b, st.trackRound);
  int pick = -1;
  bool focus = false;
  for (int i = 0; i < 2; ++i) {
    ImVec2 c0, c1, f0, f1;
    face::segmentRect(a, b, 2, i, 0.0f, &c0, &c1);
    face::segmentRect(a, b, 2, i, st.inset, &f0, &f1, st.inset);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(c0);
    if (i == 0) ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);  // one keyboard stop: the On side, which switches
    const bool pressed = ImGui::InvisibleButton(i == 1 ? (spoken + "###side").c_str() : "###side",
                                                ImVec2(std::max(1.0f, c1.x - c0.x), std::max(1.0f, c1.y - c0.y)));
    if (i == 0) ImGui::PopItemFlag();
    if (a11ytree::collecting()) {  // K-475 A8b: the On side is the switch ("Reverb on/off", pressed when on); Off, its option
      if (i == 1) a11ytree::node(a11y::Role::Toggle, spoken), a11ytree::states(on ? a11y::state::Pressed : 0);
      else a11ytree::node(a11y::Role::Radio, i18n::tr("Off"), spoken), a11ytree::states(on ? 0 : a11y::state::Selected);
    }
    if (pressed) {
      if (i == 1 && GImGui->NavActivatePressedId == ImGui::GetItemID()) pick = on ? 0 : 1;  // Space / Enter: switches
      else if ((i == 1) != on) pick = i;                                                   // a click: that side
    }
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    if (i == 1) focus = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
    if (perSide) perSide(i);
    const bool chosen = (i == 1) == on;
    const theme::FaceLook l = face::segment(dl, f0, f1, st.faceRound, chosen, hov, held, st.dimmed, i == 1 ? st.accent : P.textDim, who);
    ImFont* font = chosen && st.chosenFont ? st.chosenFont : ImGui::GetFont();
    if (st.textTop || st.textBoxH > 0.0f) {  // centred as centreText centres, on the caller's row baseline
      const char* w = i18n::tr(i == 1 ? "On" : "Off");
      const std::string s = theme::fitTextAt(font, st.fontPx, w, f1.x - f0.x - 2.0f);
      float x0 = 0, x1 = 0;
      theme::inkX(font, st.fontPx, s.c_str(), &x0, &x1);
      if (!s.empty())
        dl->AddText(font, st.fontPx,
                    ImVec2(std::round((f0.x + f1.x) * 0.5f - (x0 + x1) * 0.5f),
                           (st.textTop ? st.textTop : &theme::textTop)(font, st.fontPx, st.textBoxH > 0.0f ? st.textBoxTop : f0.y,
                                                                       st.textBoxH > 0.0f ? st.textBoxH : f1.y - f0.y)),
                    l.text, s.c_str());
    } else {
      theme::centreText(dl, font, st.fontPx, f0, f1, l.text, i18n::tr(i == 1 ? "On" : "Off"));
    }
    ImGui::PopID();
  }
  if (focus) face::focusRing(dl, a, b, st.trackRound);
  return pick;
}

// K-542 option A (user 12-17): the power switch, for an on/off with no name beside it where an [Off | On] pair does
// not fit (a mixer strip's on/off beside S, an effect slot's switch beside its bar, a device or master slot). One
// painter everywhere, from the S button's family: its corner radius, face and 1 px edge, crisp, no glow.
//   on:  a lightly green-tinted face, the power glyph in green (K-647, user 12-22: no lit edge);
//   off: the plain face and edge, the glyph muted (brighter on hover).
// The glyph is the power SVG (assets/icons/ui/power.svg) from the icon atlas, as every other icon (user 12-17: drawn
// strokes looked wonky): its ink fitted into a square box centred on the face, on whole device pixels.
inline void powerFace(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on, bool hov, bool held, const char* who) {
  const theme::Palette& P = theme::pal();
  a = ImVec2(std::round(a.x), std::round(a.y)), b = ImVec2(std::round(b.x), std::round(b.y));
  colourlog::keep(a, b, "power");
  const float rad = theme::radiusSm();
  const ImU32 face = on ? theme::mix(P.surface900, P.led, held ? 0.26f : hov ? 0.22f : 0.16f) : held ? P.surface700 : hov ? P.surface600 : P.surface900;
  dl->AddRectFilled(a, b, face, rad);
  dl->AddRect(a, b, P.line, rad, 1.0f);  // (ImGui puts the line on the pixels itself: half a pixel more smeared it over two)
  const float h = b.y - a.y, w = b.x - a.x, s = std::min(w, h);
  float k = std::max(6.0f, std::round(s * 0.64f));  // the ink box: about the S letter's height in a strip
  if (static_cast<int>(k) % 2 != static_cast<int>(h) % 2) k += 1.0f;  // the face's parity: centred on whole pixels
  const ImVec2 i0(std::round(a.x + (w - k) * 0.5f), std::round(a.y + (h - k) * 0.5f));
  icons::drawFit(dl, "power", i0, ImVec2(i0.x + k, i0.y + k), on ? P.led : hov ? P.text : P.textDim);
  togglelog::noteName(who, "power svg");  // (the draw-log: the glyph came from the icon atlas)
}
// K-626: the face of a letter button (a strip's S) beside a power switch, in the same outer box. Its edge is the
// outermost pixel: the power switch shows its box there by its tint, but S's face is as pale as a selected strip in Light.
inline void letterFace(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on, ImU32 onCol, bool hov) {
  const theme::Palette& P = theme::pal();
  a = ImVec2(std::round(a.x), std::round(a.y)), b = ImVec2(std::round(b.x), std::round(b.y));
  const float rad = theme::radiusSm();
  dl->AddRectFilled(a, b, hov && !on ? P.surface600 : P.surface900, rad);
  if (on) dl->AddRectFilled(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), onCol, rad);
  dl->AddRect(a, b, on ? onCol : P.line, rad, ImDrawFlags_None, 1.0f);
}
// The power switch in [a, b] (screen px) as one item: a click (or Space / Enter) switches. Returns true when clicked.
// `spoken` is its name for the keyboard and a screen reader ("Track 3 on/off").
inline bool powerSwitch(ImDrawList* dl, const char* id, ImVec2 a, ImVec2 b, bool on, const std::string& spoken, const char* who) {
  ImGui::SetCursorScreenPos(a);
  const bool hit = ImGui::InvisibleButton((spoken + "###" + id).c_str(), ImVec2(std::max(1.0f, b.x - a.x), std::max(1.0f, b.y - a.y)));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Toggle, spoken), a11ytree::states(on ? a11y::state::Pressed : 0);
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  powerFace(dl, a, b, on, hov, held, who);
  if (ImGui::IsItemFocused() && GImGui->NavCursorVisible) face::focusRing(dl, a, b, theme::radiusSm());
  return hit;
}

}  // namespace gl::ui
