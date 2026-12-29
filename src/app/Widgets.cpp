#include "CommandPaletteUi.h"
#include "Look.h"
#include "LookGeom.h"
#include "Widgets.h"
#include "PluginIcons.h"
#include "LayoutStyleUi.h"
#include "DialogLayout.h"
#include "LayoutPresets.h"
#include "../core/WindowPlacement.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui_internal.h"
#include "LayoutAudit.h"
#include "AlignAudit.h"
#include "../packs/modulation/modulation_ui.h"
#include "App.h"
#include "CollabUi.h"
#include "CollabChatUi.h"
#include "PluginUI.h"
#include "Keys.h"
#include "Windows.h"
#include "Theme.h"
#include "LiveLook.h"
#include "LfoUi.h"
#include "icons/IconTexture.h"
#include "../core/I18n.h"
#include "../core/LayoutPreset.h"
#include "../core/LevelMeter.h"
#include "../core/ParamText.h"
#include "../core/TimeKnob.h"
#include "../core/WheelRoute.h"
#include "../engine/Dsp.h"
#include "../core/Automation.h"
#include "LogicPlugins.h"
#include "AutomationEditor.h"

namespace gl::ui {

using theme::pal;
using i18n::tr;

namespace {
constexpr float kPi = 3.14159265f;

void arc(ImDrawList* dl, ImVec2 c, float r, float a0, float a1, ImU32 col, float th) {
  dl->PathArcTo(c, r, a0, a1, 32);
  dl->PathStroke(col, th, 0);
}
}  // namespace

// ---- J-83: wheel routing ----
namespace {
wheelroute::Router gWheel;
bool gPaneScrolls = false;    // innermost WheelPolicyScope
bool gShiftSideways = false;  // the same scope's Shift+wheel
ImGuiID gDragBlocked = 0;     // pressed while the pane was scrolling: no drag until released
bool gWheelTaken = false;     // a control took this frame's wheel
double gPaneScrolledAt = -1e9;  // when a pane routing the wheel itself last scrolled
ParamId gNextKnobParam;       // SetNextKnobParam: owner kNoId = none
bool gKnobWasReset = false;   // the last Knob's change was a reset
}  // namespace

WheelPolicyScope::WheelPolicyScope(bool paneScrolls, bool shiftSideways) : prev_(gPaneScrolls), prevSideways_(gShiftSideways) {
  gPaneScrolls = paneScrolls;
  gShiftSideways = shiftSideways;
}
WheelPolicyScope::~WheelPolicyScope() {
  gPaneScrolls = prev_;
  gShiftSideways = prevSideways_;
}
bool wheelPaneScrolls() { return gPaneScrolls; }
bool wheelScrolling() { return gWheel.scrolling(); }
bool wheelFocusActive() { return gWheel.focused() != 0; }
bool wheelModifierHeld() { return keys::modifierIncludes("mixer.wheelAdjust"); }
void wheelClaim() { gWheel.claim(); }
bool wheelTaken() { return gWheelTaken; }
void wheelPaneScrolled() { gPaneScrolledAt = ImGui::GetTime(); }
namespace {
void devKnobsFrame();
}
void wheelFrameBegin() {
  gWheelTaken = false;
  gWheel.beginFrame(ImGui::GetTime(), ImGui::GetIO().MouseWheel);
  devKnobsFrame();  // K-148
}
void wheelFrameEnd() { gWheel.endFrame(); }
const char* wheelHintText() { return tr("Drag to change, Ctrl+wheel to fine-tune"); }

WheelGate wheelGate(bool takesWheel) {
  WheelGate g;
  const bool hov = ImGui::IsItemHovered();
  const ImGuiIO& io = ImGui::GetIO();
  if (gShiftSideways && io.KeyShift && !wheelModifierHeld()) takesWheel = false;
  if (!gPaneScrolls) {  // adjusting pane (the normal mixer, every other view): as before
    // (a sideways scroll under way carries on over the strips sliding under the pointer)
    const bool scrolling = ImGui::GetTime() - gPaneScrolledAt < wheelroute::kGestureGap;
    g.scale = hov && takesWheel && !scrolling ? 1.0f : 0.0f;
    gWheelTaken = gWheelTaken || (g.scale > 0 && io.MouseWheel != 0);
    return g;
  }
  const ImGuiID id = ImGui::GetItemID();
  const bool act = ImGui::IsItemActive();
  if (ImGui::IsItemActivated() && !gWheel.mayStartDrag(true)) gDragBlocked = id;
  const bool blocked = gDragBlocked == id;
  if (blocked && !act) gDragBlocked = 0;
  g.dragOk = !blocked;
  if (hov) gWheel.hovered(id);
  // A click (press and release without dragging) gives the control wheel focus.
  if (ImGui::IsItemDeactivated() && !blocked && io.MouseDragMaxDistanceSqr[0] < 16.0f) gWheel.focus(id);
  if (!hov || !takesWheel) return g;
  const wheelroute::Query q{true, wheelModifierHeld(), gWheel.hasFocus(id)};
  if (gWheel.route(q) == wheelroute::Route::Adjust) {
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);  // the pane stays put under the control
    if (io.MouseWheel != 0) gWheel.claim(), gWheelTaken = true;
    g.scale = wheelroute::Router::scale(q);
  } else {
    g.hint = true;
  }
  return g;
}

// J-55: hints, tooltips, labels, section captions, button and tab texts are
// translated here, so callers pass plain English.
void Hint(const std::string& text) {
  if (cmdpalette::noting()) cmdpalette::noteHint(text.c_str());  // K-93: a menu item's description
  if (HintHovered()) app().setHint(tr(text.c_str()));
}
void Hint(const char* text) {
  if (text && cmdpalette::noting()) cmdpalette::noteHint(text);
  if (text && HintHovered()) app().setHint(tr(text));
}
bool HintHovered() {
  // While files are dragged (browser / other applications) the status bar says what the drop does (J-75).
  if (const ImGuiPayload* p = ImGui::GetDragDropPayload();
      p && (p->IsDataType("GL_FILE") || p->IsDataType("GL_ITEM") || p->IsDataType("GL_FILES") || p->IsDataType("GL_PLUGIN")))  // J-97: plugins too
    return false;
  return ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
}

void Label(const char* text) {
  if (FormColumnIndent() > 0) {  // K-112b: the Logic layout's forms: a dim line in sentence case
    ImGui::TextColored(theme::vec(pal().textDim), "%s", SectionHeading(tr(text)).c_str());
    return;
  }
  ImGui::PushFont(app().fontMono, theme::kFontLabel);
  ImGui::TextColored(theme::vec(pal().textFaint), "%s", tr(text));
  ImGui::PopFont();
}

void Tooltip(const char* text) {
  if (!text || !*text) return;
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay) && !ImGui::IsItemActive() &&
      ImGui::BeginTooltip()) {
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
    ImGui::TextUnformatted(tr(text));
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
  }
}

namespace {
float betaFontSize(float h) { return std::max(9.0f, std::min(theme::kFontLabel, h - 5.0f)); }
}  // namespace

float BetaBadgeWidth(float h) {
  ImFont* f = app().fontRegular ? app().fontRegular : ImGui::GetFont();
  const float padX = std::round(std::max(5.0f, h * 0.4f));
  return std::round(f->CalcTextSizeA(betaFontSize(h), FLT_MAX, 0, tr(layout::betaTag())).x + 2 * padX);
}

float BetaBadge(ImDrawList* dl, ImVec2 p, float h) {
  const auto& P = pal();
  ImFont* f = app().fontRegular ? app().fontRegular : ImGui::GetFont();
  const float fs = betaFontSize(h), w = BetaBadgeWidth(h);
  p = ImVec2(std::round(p.x), std::round(p.y));
  const ImVec2 p1(p.x + w, p.y + h);
  const float r = std::floor(h * 0.5f);
  dl->AddRectFilled(p, p1, theme::withAlpha(P.accent, P.dark ? 0.16f : 0.10f), r);
  dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(p1.x - 0.5f, p1.y - 0.5f), theme::withAlpha(P.accent, P.dark ? 0.50f : 0.40f), r, 0, 1.0f);
  const char* tag = tr(layout::betaTag());
  const float tw = f->CalcTextSizeA(fs, FLT_MAX, 0, tag).x;
  dl->AddText(f, fs, ImVec2(std::round(p.x + (w - tw) * 0.5f), theme::textTop(f, fs, p.y, h)), theme::mix(P.accent, P.text, P.dark ? 0.40f : 0.50f), tag);
  // Pointing at it: the hint bar at once, the tooltip after the usual delay (no item, so it takes no click
  // from a card or a bar it sits on).
  static ImVec2 sAt(-1e9f, -1e9f);
  static double sSince = 0;
  static int sFrame = -1;
  const int frame = ImGui::GetFrameCount();
  if (ImGui::IsMouseHoveringRect(p, p1, false) &&
      ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
    if (sFrame < frame - 1 || sAt.x != p.x || sAt.y != p.y) sSince = ImGui::GetTime();
    sAt = p, sFrame = frame;
    app().setHint(tr(layout::betaHint()));
    if (ImGui::GetTime() - sSince >= static_cast<double>(ImGui::GetStyle().HoverDelayNormal) && ImGui::BeginTooltip()) {
      ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
      ImGui::TextUnformatted(tr(layout::betaHint()));
      ImGui::PopTextWrapPos();
      ImGui::EndTooltip();
    }
  }
  return w;
}

void FocusRing() {
  if (!ImGui::IsItemActive()) return;
  ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  // J-137: drawn over the field's own border (inside its rectangle), so a field against a pane
  // or section edge keeps its whole ring.
  // K-112b (checkpoint 22): in the Tracks layout's own windows (not plugin editors) a quiet ring, one
  // pixel inside the field at 70 % of the accent, so a focused field reads without shouting.
  if (GImGuiGridlineMenuRight) {
    ImGui::GetWindowDrawList()->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), theme::withAlpha(pal().accent, 0.7f),
                                        ImGui::GetStyle().FrameRounding, 0, 1.0f);
    return;
  }
  ImGui::GetWindowDrawList()->AddRect(ImVec2(a.x + 0.75f, a.y + 0.75f), ImVec2(b.x - 0.75f, b.y - 0.75f), pal().accent,
                                      ImGui::GetStyle().FrameRounding, 1.5f, 0);
}

namespace {
struct ToolFlash {
  int tool = -1;
  double until = 0;
  std::string text;
};
std::map<std::string, ToolFlash>& toolFlashes() {
  static std::map<std::string, ToolFlash> m;
  return m;
}

// Q-13: every icon is an SVG on the 24-unit grid (assets/icons/ui), drawn from
// the icon atlas. `s` is the glyph box of the old vector set: the SVG box is
// 1.2x that (the grid keeps a 2-unit margin), snapped to a standard size.
float svgBox(float s) { return icons::standardSize(s * 1.2f); }
}  // namespace

void drawIcon(ImDrawList* dl, Icon icon, ImVec2 c, float s, ImU32 col) {
  icons::draw(dl, iconSvgName(icon), c, svgBox(s), col);
}

void drawIconBox(ImDrawList* dl, Icon icon, ImVec2 c, float box, ImU32 col) {
  icons::draw(dl, iconSvgName(icon), c, icons::standardSize(box), col);
}

void drawIconFit(ImDrawList* dl, Icon icon, ImVec2 inkMin, ImVec2 inkMax, ImU32 col) {
  icons::drawFit(dl, iconSvgName(icon), inkMin, inkMax, col);
}

void drawIconGlyph(ImDrawList* dl, Icon icon, ImVec2 c, float unitPx, float oldStroke, ImU32 col) {
  icons::drawGlyph(dl, iconSvgName(icon), c, unitPx, oldStroke, col);
}

ImVec2 TextSizeExact(const char* s) {
  ImFont* f = ImGui::GetFont();
  if (!f || !s) return ImVec2(0, ImGui::GetFontSize());
  return f->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, 0.0f, s, ImGui::FindRenderedTextEnd(s));
}

const char* labelText(const char* s) {
  if (!s || s[0] != '\x1b') return s;
  const char* t = std::strchr(s, '\x1f');
  return t ? t + 1 : s + std::strlen(s);
}

void drawLabel(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* s) {
  if (!s) return;
  if (s[0] != '\x1b') {
    dl->AddText(font, size, pos, col, s);
    return;
  }
  const char* text = labelText(s);
  const std::string svg(s + 1, static_cast<size_t>(text - 1 - (s + 1)));
  // Ink bounds of the text the icon stands for, as AddText would draw it.
  if (!font) font = ImGui::GetFont();
  ImFontBaked* baked = font ? font->GetFontBaked(size) : nullptr;
  if (!baked) return;
  const float k = size / baked->Size;
  // AddText snaps the start to the nearest whole pixel (J-128), then advances by the glyphs' widths.
  pos = ImVec2(std::floor(pos.x + 0.5f), std::floor(pos.y + 0.5f));
  float x = pos.x, x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
  for (const char* c = text; *c;) {
    unsigned int ch = 0;
    c += ImTextCharFromUtf8(&ch, c, nullptr);
    const ImFontGlyph* g = baked->FindGlyph(static_cast<ImWchar>(ch));
    if (!g) continue;
    ImVec2 a, b;
    if (icons::glyphInk(font, size, static_cast<ImWchar>(ch), ImVec2(x, pos.y), &a, &b))
      x0 = std::min(x0, a.x), y0 = std::min(y0, a.y), x1 = std::max(x1, b.x), y1 = std::max(y1, b.y);
    x += g->AdvanceX * k;
  }
  // Text too small for its icon (a 2 px minus) stays text.
  if (x1 <= x0 || !icons::drawFit(dl, svg.c_str(), ImVec2(x0, y0), ImVec2(x1, y1), col, true)) dl->AddText(font, size, pos, col, text);
}

void drawLabel(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* s) { drawLabel(dl, ImGui::GetFont(), ImGui::GetFontSize(), pos, col, s); }

void installGlyphHook() { icons::atlas(); }

namespace {
// J-129: look:: face state of a button.
int faceState(bool hov, bool held, bool on) { return (hov ? look::Hover : 0) | (held ? look::Active : 0) | (on ? look::On : 0); }

// J-129: under a control style, an ImGui::Button's frame is drawn by the style
// (same rect, ImGui's own frame made transparent); `id` is the button's id
// in the current ID stack, `text` what it shows.
struct StyledButtonFace {
  bool on = false;
  StyledButtonFace(ImGuiID id, const char* text, float width, bool lit, bool primary = false) {
    if (!look::styled()) return;
    // K-112c (round 23): in Live an unlit text button outside a dialog footer is the plain flat
    // frame with its 1 px rim (as the clip column's - and +), the face every ref draws (038, 041,
    // 045, 112, 211); no raised control-style face.
    on = true;
    const ImGuiStyle& st = ImGui::GetStyle();
    const ImVec2 ts = ImGui::CalcTextSize(text, nullptr, true);
    const ImVec2 sz = ImGui::CalcItemSize(ImVec2(width, 0), ts.x + st.FramePadding.x * 2, ts.y + st.FramePadding.y * 2);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImGuiContext& g = *GImGui;
    const bool hov = g.HoveredIdPreviousFrame == id, held = g.ActiveId == id;
    const int dis = (g.CurrentItemFlags & ImGuiItemFlags_Disabled) ? look::Disabled : 0;
    // K-112c: in Live a chosen option is filled in the lit colour with dark text, square cornered
    // (the layout's own rounding), as every ref draws a switch that is on.
    const bool live = false;  // K-452: Studio's buttons in Clips too (its flat frames, square fills and footer pills are gone)
    const bool filled = primary || (live && lit);
    const float r = live ? ImGui::GetStyle().FrameRounding : theme::kRadius;
    if (live && InDialogFooter()) {  // a dialog's footer buttons are pills with a rim (each ref dialog's Cancel / OK row)
      const auto& P = pal();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 q(p.x + sz.x, p.y + sz.y);
      ImU32 fill = filled ? P.hot : P.surface700;
      if (held) fill = theme::mix(fill, IM_COL32(0, 0, 0, 255), 0.15f);
      else if (hov) fill = theme::mix(fill, P.paper, 0.08f);
      if (dis) fill = theme::withAlpha(fill, 0.5f);
      dl->AddRectFilled(p, q, fill, sz.y * 0.5f);
      dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(q.x - 0.5f, q.y - 0.5f), theme::mix(fill, IM_COL32(0, 0, 0, 255), 0.45f), sz.y * 0.5f, 1.0f);
    } else if (filled)  // K-172: the main action: raised and filled
      look::hookPrimary(ImGui::GetWindowDrawList(), p, ImVec2(p.x + sz.x, p.y + sz.y), r, faceState(hov, held, false) | dis, pal().hot);
    else
      look::hookFace(ImGui::GetWindowDrawList(), p, ImVec2(p.x + sz.x, p.y + sz.y), r, faceState(hov, held, lit) | dis, pal().hot, true);
    if (filled) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(look::primaryText(pal().hot, dis)));
    pushedText = filled;
    const ImVec4 clear(0, 0, 0, 0);
    ImGui::PushStyleColor(ImGuiCol_Button, clear);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, clear);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, clear);
  }
  ~StyledButtonFace() {
    if (on) ImGui::PopStyleColor(pushedText ? 4 : 3);
  }
  bool pushedText = false;
  StyledButtonFace(const StyledButtonFace&) = delete;
  StyledButtonFace& operator=(const StyledButtonFace&) = delete;
};
}  // namespace

bool IconButton(const char* id, Icon icon, bool active, float size, const char* hint, ImU32 activeCol, ImU32 idleCol, bool onPress) {
  ImGui::PushID(id);
  ImVec2 p = ImGui::GetCursorScreenPos();
  // J-128: after a taller item on the same line (combo, text button), centre on
  // the row instead of hanging from its top; the next item keeps the row's top.
  ImGuiWindow* win = ImGui::GetCurrentWindow();
  const float lineH = win->DC.IsSameLine ? win->DC.CurrLineSize.y : 0.0f;
  const float dy = lineH > size + 1.0f && lineH < size * 2.0f ? std::floor((lineH - size) * 0.5f) : 0.0f;
  if (dy > 0) p.y += dy, ImGui::SetCursorScreenPos(p);
  bool pressed = ImGui::InvisibleButton("##ib", ImVec2(size, size), onPress ? static_cast<ImGuiButtonFlags>(ImGuiButtonFlags_PressedOnClick) : static_cast<ImGuiButtonFlags>(ImGuiButtonFlags_None));  bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // Studio look (both themes): an active button keeps a quiet raised face and
  // lights its glyph in the tool's role colour (activeCol) or the lit-glyph orange.
  IconFace(dl, p, ImVec2(p.x + size, p.y + size), hov, held, active, activeCol);  // (J-129: the control style's face when styled)
  const ImU32 fg = IconInk(hov, active, activeCol, idleCol);  // K-177: white glyphs option
  drawIcon(dl, icon, ImVec2(std::round(p.x + size * 0.5f), std::round(p.y + size * 0.5f)), std::round(size * 0.56f), fg);
  if (hint) {
    Hint(hint);
    Tooltip(hint);
  }
  ImGui::PopID();
  return pressed;
}

void IconFace(ImDrawList* dl, ImVec2 p0, ImVec2 p1, bool hov, bool held, bool on, ImU32 activeCol) {
  const auto& P = pal();
  const ImU32 glyph = activeCol ? theme::lit(activeCol) : P.hot;
  if (look::styled()) {
    look::hookFace(dl, p0, p1, theme::kRadius, faceState(hov, held, on), on ? glyph : 0, false);
    return;
  }
  const ImU32 bg = held ? P.surface600 : on ? theme::mix(hov ? P.surface700 : P.surface800, glyph, P.dark ? 0.10f : 0.14f) : hov ? P.surface700 : 0;
  if (bg) dl->AddRectFilled(p0, p1, bg, theme::kRadius);
}

ImU32 IconInk(bool hov, bool on, ImU32 activeCol, ImU32 idleCol) {
  const auto& P = pal();
  const ImU32 glyph = activeCol ? theme::lit(activeCol) : P.hot;
  return on ? glyph : hov ? P.text : idleCol ? theme::tint(idleCol) : P.whiteGlyphs ? P.text : P.textDim;
}

void SegmentWell(ImDrawList* dl, ImVec2 p0, ImVec2 p1) {
  const auto& P = pal();
  if (look::styled()) {
    look::hookInset(dl, p0, p1, theme::kRadius, P.field);
    return;
  }
  dl->AddRectFilled(p0, p1, P.field, theme::kRadius);
  if (!P.dark) dl->AddRect(p0, p1, P.line, theme::kRadius);
}

void SegmentFace(ImDrawList* dl, ImVec2 p0, ImVec2 p1, bool on, bool hov) {
  const auto& P = pal();
  const float r = std::max(1.0f, theme::kRadius - 1);
  if (look::styled()) {
    if (on || hov) look::hookFace(dl, p0, p1, r, on ? look::On : look::Hover, P.hot, false);
  } else if (on) {
    dl->AddRectFilled(p0, p1, theme::mix(P.dark ? P.surface700 : P.surface800, P.hot, 0.14f), r);
  } else if (hov) {
    dl->AddRectFilled(p0, p1, P.surface700, r);
  }
}

ImU32 SegmentInk(bool on, bool hov) {
  const auto& P = pal();
  return on ? P.hot : hov ? P.text : P.textDim;
}

bool ToggleIcon(const char* id, Icon icon, bool on, float size, const char* hint, float mirror) {
  ImGui::PushID(id);
  ImVec2 p = ImGui::GetCursorScreenPos();
  bool pressed = ImGui::InvisibleButton("##ti", ImVec2(size, size));
  bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const auto& P = pal();
  ImU32 bg = held ? P.surface600 : hov ? P.surface700 : on ? P.surface800 : 0;
  // On: lit glyph (window / option toggles light up in the view role colour).
  const ImU32 lit = theme::litRole(theme::role::kView);
  if (look::styled()) look::hookFace(dl, p, ImVec2(p.x + size, p.y + size), theme::kRadius, faceState(hov, held, on), lit, false);  // J-129 control style
  else if (bg) dl->AddRectFilled(p, ImVec2(p.x + size, p.y + size), bg, theme::kRadius);
  ImU32 fg = on ? lit : hov ? P.text : P.whiteGlyphs ? P.textDim : P.textFaint;  // K-177: white glyphs option
  const ImVec2 ic(std::round(p.x + size * 0.5f), std::round(p.y + size * 0.5f - (on ? 1 : 0)));
  const int v0 = dl->VtxBuffer.Size;
  drawIcon(dl, icon, ic, std::round(size * 0.52f), fg);
  if (mirror != 1.0f)  // J-91: the glyph's quad(s) scaled about the centre (mirrored at -1)
    for (int i = v0; i < dl->VtxBuffer.Size; ++i) dl->VtxBuffer[i].pos.x = ic.x + (dl->VtxBuffer[i].pos.x - ic.x) * mirror;
  if (on) {
    float w = std::round(size * 0.36f);
    float x = std::round(p.x + (size - w) * 0.5f);
    dl->AddRectFilled(ImVec2(x, p.y + size - 4), ImVec2(x + w, p.y + size - 2), lit, 1.0f);
  }
  if (hint) {
    Hint(hint);
    Tooltip(hint);
  }
  ImGui::PopID();
  return pressed;
}

bool EyeToggle(const char* id, bool shown, float size) {
  return IconButton(id, eyeIcon(shown), shown, size, eyeHint(shown));
}

std::string toolTip(const char* name, const char* desc, const char* keyId) {
  std::string s = tr(name);
  if (const char* k = keyId ? keys::label(keyId) : nullptr) s += std::string(" (") + k + ")";
  s += std::string(": ") + tr(desc);
  return s;
}

bool ToolButton(const char* id, Icon icon, bool active, float size, const char* name, const char* desc, const char* keyId, ImU32 roleCol) {
  ImGui::PushID(id);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const bool pressed = ImGui::InvisibleButton("##tool", ImVec2(size, size));
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const auto& P = pal();
  const ImU32 lit = roleCol ? theme::lit(roleCol) : P.hot;
  const ImVec2 q1(p.x + size, p.y + size);
  // Faces: pressed (deepest), active (tinted by the tool's role colour), hover.
  if (look::styled()) look::hookFace(dl, p, q1, theme::kRadius, faceState(hov, held, active), lit, false);  // J-129 control style
  else if (held) dl->AddRectFilled(p, q1, P.surface600, theme::kRadius);
  else if (active) dl->AddRectFilled(p, q1, theme::mix(hov ? P.surface700 : P.surface800, lit, P.dark ? 0.14f : 0.16f), theme::kRadius);
  else if (hov) dl->AddRectFilled(p, q1, P.surface700, theme::kRadius);
  if (active) {
    // lit underline, as the top bar's window toggles draw it (ToggleIcon): 2 px, 36 % of the cell
    const float uw = std::round(size * 0.36f), ux = std::round(p.x + (size - uw) * 0.5f);
    dl->AddRectFilled(ImVec2(ux, q1.y - 4), ImVec2(ux + uw, q1.y - 2), lit, 1.0f);
  }
  const ImU32 fg = active ? lit : held || hov ? P.text : P.textDim;
  // Every tool's ink fits the same square (12 px in a 24 px control), centred: the SVGs fill their
  // 24-unit grid differently (the pencil reaches the corners, the brush is narrow), so drawing them in
  // one SVG box made them different sizes and put some on the underline.
  const float ink = std::round(icons::toolIconBox(size) * 0.75f);
  const ImVec2 ic(p.x + size * 0.5f, p.y + size * 0.5f - (active ? 1.0f : 0.0f));
  drawIconFit(dl, icon, ImVec2(ic.x - ink * 0.5f, ic.y - ink * 0.5f), ImVec2(ic.x + ink * 0.5f, ic.y + ink * 0.5f), fg);
  if (hov) {
    const std::string tip = toolTip(name, desc, keyId);
    app().setHint(tip);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay) && !held && ImGui::BeginTooltip()) {
      ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
      ImGui::TextUnformatted(tip.c_str());
      ImGui::PopTextWrapPos();
      ImGui::EndTooltip();
    }
  }
  ImGui::PopID();
  return pressed;
}

void noteActiveTool(const char* strip, int tool, const char* name, const char* keyId) {
  ToolFlash& f = toolFlashes()[strip];
  const double now = ImGui::GetTime();
  if (f.tool != tool) {
    if (f.tool >= 0) {
      std::string k = keyId && keys::label(keyId) ? std::string(" (") + keys::label(keyId) + ")" : std::string();
      f.text = std::string(tr("Tool")) + ": " + tr(name) + k;
      f.until = now + 1.6;
    }
    f.tool = tool;
  }
  if (now < f.until && app().hint.empty()) app().setHint(f.text);
}

bool TextButton(const char* label, bool active, float width, const char* hint) {
  const auto& P = pal();
  if (active) {  // lit: raised face tinted by the lit-glyph colour, orange text (both themes)
    const float t = P.dark ? 0.16f : 0.14f;
    ImGui::PushStyleColor(ImGuiCol_Button, theme::vec(theme::mix(P.surface800, P.hot, t)));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::vec(theme::mix(P.surface700, P.hot, t + 0.02f)));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::vec(theme::mix(P.surface600, P.hot, t + 0.04f)));
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.hot));
  }
  bool r = false;
  if (label && label[0] == '\x1b') {  // icon label: the SVG where the text would be
    const char* text = labelText(label);
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGui::PushID(label);
    ImU32 labelCol = 0;
    {
      const float bw = width > 0 ? width : ts.x + st.FramePadding.x * 2;
      const StyledButtonFace face(ImGui::GetID("##icon"), "", bw, active);  // J-129 control style
      r = ImGui::Button("##icon", ImVec2(bw, 0));
      labelCol = ImGui::GetColorU32(ImGuiCol_Text);  // K-112c: the face's own text colour (Live fills a lit face)
    }
    ImGui::PopID();
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const ImVec2 pos(a.x + std::max(0.0f, (b.x - a.x - ts.x) * st.ButtonTextAlign.x), a.y + std::max(0.0f, (b.y - a.y - ts.y) * st.ButtonTextAlign.y));
    drawLabel(ImGui::GetWindowDrawList(), pos, labelCol, label);
  } else if (layoutui::styled()) {
    // K-112: a layout style draws the label itself, centred by the font's ink and capital height
    // (the button keeps its label, id and size; ImGui's own text is drawn clear).
    const char* t = tr(label);
    const StyledButtonFace face(ImGui::GetID(t), t, width, active);  // J-129 control style
    const ImU32 textCol = ImGui::GetColorU32(ImGuiCol_Text);
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 0));
    r = ImGui::Button(t, ImVec2(width, 0));
    ImGui::PopStyleColor();
    const std::string shown(t, ImGui::FindRenderedTextEnd(t));
    // K-450: leading spaces keep room at the start (a plugin's icon there): the text centres in the rest.
    const size_t lead = shown.find_first_not_of(' ');
    const float leadW = lead != std::string::npos && lead > 0 ? ImGui::CalcTextSize(shown.substr(0, lead).c_str()).x : 0.0f;
    theme::centreText(ImGui::GetWindowDrawList(), ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(ImGui::GetItemRectMin().x + leadW, ImGui::GetItemRectMin().y),
                      ImGui::GetItemRectMax(), textCol, shown.c_str() + (leadW > 0 ? lead : 0));
  } else {
    const StyledButtonFace face(ImGui::GetID(tr(label)), tr(label), width, active);  // J-129 control style
    r = ImGui::Button(tr(label), ImVec2(width, 0));
  }
  if (active) ImGui::PopStyleColor(4);
  if (hint) {
    Hint(hint);
    Tooltip(hint);
  }
  return r;
}

bool PrimaryButton(const char* label, float width, const char* hint, bool enabled) {
  // K-172: the window's main action. Classic: an ImGui frame filled with the
  // lit colour (a raised top line drawn over it); a control style draws its own
  // primary face. Pressed darkens it for the click only; never the toggle look.
  const auto& P = pal();
  if (!enabled) ImGui::BeginDisabled();
  const bool styled = look::styled();
  if (!styled) {
    ImGui::PushStyleColor(ImGuiCol_Button, theme::vec(P.hot));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::vec(theme::mix(P.hot, P.paper, 0.12f)));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::vec(theme::mix(P.hot, P.ink, 0.18f)));
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(theme::contrastText(P.hot)));
    ImGui::PushStyleColor(ImGuiCol_Border, theme::vec(theme::mix(P.hot, P.ink, 0.3f)));
  }
  bool r = false;
  const ImGuiStyle& st = ImGui::GetStyle();
  if (label && label[0] == '\x1b') {  // icon label
    const char* text = labelText(label);
    const ImVec2 ts = ImGui::CalcTextSize(text);
    ImGui::PushID(label);
    {
      const float bw = width > 0 ? width : ts.x + st.FramePadding.x * 2;
      const StyledButtonFace face(ImGui::GetID("##icon"), "", bw, false, true);
      r = ImGui::Button("##icon", ImVec2(bw, 0));
    }
    ImGui::PopID();
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const ImVec2 pos(a.x + std::max(0.0f, (b.x - a.x - ts.x) * st.ButtonTextAlign.x), a.y + std::max(0.0f, (b.y - a.y - ts.y) * st.ButtonTextAlign.y));
    drawLabel(ImGui::GetWindowDrawList(), pos, styled ? look::primaryText(P.hot, enabled ? 0 : look::Disabled) : ImGui::GetColorU32(ImGuiCol_Text), label);
  } else {
    const StyledButtonFace face(ImGui::GetID(tr(label)), tr(label), width, false, true);
    r = ImGui::Button(tr(label), ImVec2(width, 0));
  }
  if (!styled) {
    ImGui::PopStyleColor(5);
    if (!ImGui::IsItemActive() && enabled) {  // raised: a light top edge (Classic)
      const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
      ImGui::GetWindowDrawList()->AddLine(ImVec2(a.x + theme::kRadius, a.y + 1.5f), ImVec2(b.x - theme::kRadius, a.y + 1.5f), theme::withAlpha(P.paper, 0.35f), 1.0f);
    }
  }
  if (!enabled) ImGui::EndDisabled();
  if (hint) {
    Hint(hint);
    Tooltip(hint);
  }
  return r && enabled;
}

bool DangerButton(const char* label, bool armed, float width, const char* hint) {
  const auto& P = pal();
  if (armed) {
    ImGui::PushStyleColor(ImGuiCol_Button, theme::vec(P.danger));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::vec(theme::mix(P.danger, P.paper, 0.12f)));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::vec(theme::mix(P.danger, P.ink, 0.15f)));
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(theme::contrastText(P.danger)));
  } else {
    const float t = P.dark ? 0.10f : 0.08f;
    ImGui::PushStyleColor(ImGuiCol_Button, theme::vec(theme::mix(P.surface800, P.danger, t)));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::vec(theme::mix(P.surface700, P.danger, t + 0.06f)));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::vec(theme::mix(P.surface600, P.danger, t + 0.10f)));
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(theme::lit(P.danger)));
  }
  const bool r = ImGui::Button(tr(label), ImVec2(width, 0));
  ImGui::PopStyleColor(4);
  if (hint) {
    Hint(hint);
    Tooltip(hint);
  }
  return r;
}

float TextButtonWidth(const char* label) {
  const char* t = label && label[0] == '\x1b' ? labelText(label) : tr(label);
  return ImGui::CalcTextSize(t, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2;
}

void MenuGroup(const char* id, const char* const* names, const char* const* hints, int count, const std::function<void(int)>& body) {
  ImGui::PushID(id);
  ImGuiStorage* store = ImGui::GetStateStorage();
  const ImGuiID openKey = ImGui::GetID("##openpart");
  const int openPart = store->GetInt(openKey, 0);
  const auto& P = pal();
  const float fh = ImGui::GetFrameHeight(), padX = 9, chevS = 7, chevGap = 4;
  std::vector<float> segW(static_cast<size_t>(std::max(0, count)));
  float groupW = 0;
  for (int i = 0; i < count; ++i) groupW += segW[static_cast<size_t>(i)] = std::round(ImGui::CalcTextSize(tr(names[i])).x + padX * 2 + chevGap + chevS);
  ImDrawList* gdl = ImGui::GetWindowDrawList();
  const ImVec2 g0 = ImGui::GetCursorScreenPos();
  const float gr = ImGui::GetStyle().FrameRounding;
  const ImU32 groupBg = ImGui::GetColorU32(ImGuiCol_FrameBg);
  gdl->AddRectFilled(g0, ImVec2(g0.x + groupW, g0.y + fh), groupBg, gr);
  bool anyOpen = false;
  for (int k = 1; k <= count; ++k) {
    ImGui::PushID(k);
    const ImGuiID pid = ImGui::GetID("##pop");
    const bool isOpen = ImGui::IsPopupOpen(pid, 0);
    const ImVec2 bp = ImGui::GetCursorScreenPos();
    const float sw = segW[static_cast<size_t>(k - 1)];
    const bool clicked = ImGui::InvisibleButton("##m", ImVec2(sw, fh));
    const bool hov = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup);
    if (hov && hints && hints[k - 1]) Hint(hints[k - 1]);
    if (isOpen || hov)  // the quiet hover: 8 % toward the text, 14 % while open
      gdl->AddRectFilled(bp, ImVec2(bp.x + sw, bp.y + fh), theme::mix(groupBg, P.text, isOpen ? 0.14f : 0.08f), gr,
                         count == 1 ? ImDrawFlags_RoundCornersAll : k == 1 ? ImDrawFlags_RoundCornersLeft : k == count ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersNone);
    if (k > 1)  // the hairline between two menus, inset from the group's top and bottom
      gdl->AddRectFilled(ImVec2(bp.x, std::round(bp.y + fh * 0.25f)), ImVec2(bp.x + 1, std::round(bp.y + fh * 0.75f)), theme::mix(groupBg, P.text, 0.18f));
    const char* nm = tr(names[k - 1]);
    const ImVec2 ts = ImGui::CalcTextSize(nm);
    gdl->AddText(ImVec2(bp.x + padX, std::round(bp.y + (fh - ts.y) * 0.5f)), P.text, nm);
    drawIcon(gdl, Icon::ChevronDown, ImVec2(std::round(bp.x + padX + ts.x + chevGap + chevS * 0.5f), std::round(bp.y + fh * 0.5f)), chevS, P.textDim);
    if ((clicked && !isOpen) || (openPart && openPart != k && hov && !isOpen)) ImGui::OpenPopupEx(pid);
    ImGui::SetNextWindowPos(ImVec2(bp.x, bp.y + fh + 2));
    if (ImGui::BeginPopupEx(pid, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings)) {
      anyOpen = true;
      store->SetInt(openKey, k);
      body(k);
      ImGui::EndPopup();
    }
    ImGui::PopID();
    ImGui::SameLine(0, 0);
  }
  if (!anyOpen) store->SetInt(openKey, 0);
  ImGui::PopID();
}

void StatusDot(ImU32 col, bool pulse) {
  const float h = ImGui::GetTextLineHeight(), r = 3.5f;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float baseOff = ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset;
  ImGui::Dummy(ImVec2(r * 2 + 2, h));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // on the text's line: a frame-aligned line (AlignTextToFramePadding) starts its text lower
  const ImVec2 c(p.x + r + 1, p.y + baseOff + h * 0.5f);
  if (pulse) {
    const float k = 0.5f + 0.5f * static_cast<float>(std::sin(ImGui::GetTime() * 4.0));
    dl->AddCircleFilled(c, r + 2.5f * k, theme::withAlpha(col, 0.25f * (1 - k)), 16);
  }
  dl->AddCircleFilled(c, r, col, 16);
  ImGui::SameLine(0, theme::kS1 + 2);
}

namespace {
bool gNextSegTabs = false;
}
void SetNextSegmentedTabs() { gNextSegTabs = true; }

bool Segmented(const char* id, const char* const* labels, int count, int* index, float segWidth, float height,
               const char* const* hints) {
  const auto& P = pal();
  const bool tabs = gNextSegTabs;
  gNextSegTabs = false;
  ImGui::PushID(id);
  if (height <= 0) height = ImGui::GetFrameHeight();
  std::vector<const char*> trLabels(static_cast<size_t>(std::max(0, count)));
  for (int i = 0; i < count; ++i) trLabels[static_cast<size_t>(i)] = tr(labels[i]);
  labels = trLabels.data();
  float pad = ImGui::GetStyle().FramePadding.x;
  float w = segWidth;
  if (w <= 0)
    for (int i = 0; i < count; ++i) w = std::max(w, ImGui::CalcTextSize(labels[i]).x + pad * 2);
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // K-112b checkpoint 29: under flat faces (the Tracks layout) a segmented control is one dark capsule with
  // the chosen segment filled in the selection colour, as 087, 128, 174 and 173 draw every one of them.
  const bool flat = look::flatFaces() && !tabs;
  if (tabs) {
    dl->AddRectFilled(p, ImVec2(p.x + w * count + 4, p.y + height), P.field, 0.0f);
    dl->AddRect(p, ImVec2(p.x + w * count + 4, p.y + height), ImGui::GetColorU32(ImGuiCol_Border), 0.0f);
  } else if (flat) dl->AddRectFilled(p, ImVec2(p.x + w * count + 4, p.y + height), theme::mix(P.surface900, P.ink, 0.25f), theme::kRadius + 1);  // checkpoint 30: a step below any pane, so it reads on the mixer too
  else if (look::styled()) look::hookInset(dl, p, ImVec2(p.x + w * count + 4, p.y + height), theme::kRadius, P.field);  // J-129 control style
  else {
    dl->AddRectFilled(p, ImVec2(p.x + w * count + 4, p.y + height), P.field, theme::kRadius);
    if (!P.dark) dl->AddRect(p, ImVec2(p.x + w * count + 4, p.y + height), P.line, theme::kRadius);
  }
  bool changed = false;
  for (int i = 0; i < count; ++i) {
    ImGui::PushID(i);
    ImVec2 q(p.x + 2 + w * i, p.y + 2);
    ImGui::SetCursorScreenPos(q);
    if (ImGui::InvisibleButton("##seg", ImVec2(w, height - 4)) && *index != i) {
      *index = i;
      changed = true;
    }
    bool hov = ImGui::IsItemHovered();
    bool on = *index == i;
    const ImU32 onBg = theme::mix(P.dark ? P.surface700 : P.surface800, P.hot, 0.14f);
    if (tabs) {
      // Each tab fills its share edge to edge inside the strip's outline; a line between tabs.
      const float l = p.x + 1 + (i == 0 ? 0.0f : 2.0f + w * i), r = i == count - 1 ? p.x + w * count + 3 : p.x + 2 + w * (i + 1);
      if (on) dl->AddRectFilled(ImVec2(l, p.y + 1), ImVec2(r, p.y + height - 1), P.surface700, 0.0f);
      else if (hov) dl->AddRectFilled(ImVec2(l, p.y + 1), ImVec2(r, p.y + height - 1), theme::mix(P.field, P.surface700, 0.5f), 0.0f);
      if (i > 0) dl->AddLine(ImVec2(l - 0.5f, p.y + 1), ImVec2(l - 0.5f, p.y + height - 1), ImGui::GetColorU32(ImGuiCol_Border));
    } else if (flat) {
      if (on) dl->AddRectFilled(q, ImVec2(q.x + w, q.y + height - 4), theme::rgb(0x2F7EDB), std::max(1.0f, theme::kRadius - 1));
      else if (hov) dl->AddRectFilled(q, ImVec2(q.x + w, q.y + height - 4), theme::withAlpha(P.surface600, 0.6f), std::max(1.0f, theme::kRadius - 1));
    } else if (look::styled()) {
      if (on || hov) look::hookFace(dl, q, ImVec2(q.x + w, q.y + height - 4), std::max(1.0f, theme::kRadius - 1), on ? look::On : look::Hover, P.hot, false);
    } else if (on)
      dl->AddRectFilled(q, ImVec2(q.x + w, q.y + height - 4), onBg, std::max(1.0f, theme::kRadius - 1));
    else if (hov)
      dl->AddRectFilled(q, ImVec2(q.x + w, q.y + height - 4), P.surface700, std::max(1.0f, theme::kRadius - 1));
    ImVec2 ts = ImGui::CalcTextSize(labels[i], nullptr, true);
    const ImU32 onFg = tabs ? P.text : flat ? theme::contrastText(theme::rgb(0x2F7EDB)) : P.hot;  // light text on the layout's selection blue (its strips and power buttons)
    if (ts.x > w - 6) {  // J-55: a longer translation is fitted to its segment (full text on hover)
      const std::string shown(labels[i], ImGui::FindRenderedTextEnd(labels[i]));
      theme::textEllipsis(dl, ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(std::round(q.x + 3), std::round(q.y + (height - 4 - ts.y) * 0.5f)),
                          w - 6, on ? onFg : hov ? P.text : P.textDim, shown.c_str());
      if (!(hints && hints[i])) Tooltip(shown.c_str());
    } else if (layoutui::styled()) {  // K-112: a layout style centres by the font's ink and capital height
      const std::string shown(labels[i], ImGui::FindRenderedTextEnd(labels[i]));
      theme::centreText(dl, ImGui::GetFont(), ImGui::GetFontSize(), q, ImVec2(q.x + w, q.y + height - 4), on ? onFg : hov ? P.text : P.textDim, shown.c_str());
    } else {
      dl->AddText(ImVec2(std::round(q.x + (w - ts.x) * 0.5f), std::round(q.y + (height - 4 - ts.y) * 0.5f)),
                  on ? onFg : hov ? P.text : P.textDim, labels[i], ImGui::FindRenderedTextEnd(labels[i]));
    }
    if (hints && hints[i]) {
      Hint(hints[i]);
      Tooltip(hints[i]);
    }
    ImGui::PopID();
  }
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(w * count + 4, height));
  ImGui::PopID();
  return changed;
}

// ---- J-136: reset and type-in shared by every parameter control ----

double ValueAtPress(double current) {
  // The value at the first press of a double-click on the last item: the
  // second press lands on the same item and reads the value from before the
  // first one, so a press that nudged the value still counts as "default".
  static ImGuiID lastId = 0;
  static double first = 0, latest = 0;
  const ImGuiID id = ImGui::GetItemID();
  if (ImGui::IsItemActivated()) {
    first = id == lastId && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) ? latest : current;
    latest = current;
    lastId = id;
  }
  return id == lastId ? first : current;
}

bool DoubleClicked(const ParamDesc& d, double pressed, ParamDoubleClick* action) {
  if (!ImGui::IsItemHovered() || !ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) return false;
  if (action) *action = paramDoubleClick(d, pressed);
  return true;
}

bool ResetMenuItem(const ParamDesc& d, double value, bool selection) {
  const std::string label = std::string(selection ? i18n::tr("Reset selected tracks to default") : i18n::tr("Reset to default")) + "  (" + d.format(d.def) + ")";
  return ImGui::MenuItem(label.c_str(), nullptr, false, selection || !d.isDefault(value));
}

void SetNextKnobParam(ParamId pid) { gNextKnobParam = pid; }
bool LastKnobWasReset() { return gKnobWasReset; }

static bool gAltClickResets = false;  // R09-04 (setAltClickResets)

bool ParamDoubleClickReset(ParamId pid, const ParamDesc& d, double& val, double pressed) {
  ParamDoubleClick act = ParamDoubleClick::Type;
  if (!DoubleClicked(d, pressed, &act)) return false;
  App& a = app();
  if (act == ParamDoubleClick::Type && !mixerResetPending(a, pid)) {
    ImGui::OpenPopup("##type");
    return false;
  }
  a.doc.endGesture();  // the first press is a gesture of its own
  val = d.def;
  if (!mixerResetSelected(a, pid)) a.doc.setParam(pid, val, false);
  a.doc.endGesture();
  return true;
}

bool ParamResetMenuItem(ParamId pid, const ParamDesc& d, double& val) {
  App& a = app();
  if (!ResetMenuItem(d, val, mixerResetPending(a, pid))) return false;
  val = d.def;
  if (!mixerResetSelected(a, pid)) a.doc.setParam(pid, val, false);
  a.doc.endGesture();
  return true;
}

namespace {
// Body of the type-in popups (K-311): the parameter's name, the value with its unit in a text
// field; Enter applies it (parsed by core/ParamText: "2.5k", "-6 dB", "1/4", "50%"; clamped to the
// range), Escape cancels. True with `out` on Enter. `time`: a delay time knob's spec (note values).
bool typeField(const ParamDesc& d, double current, double& out, const timeknob::Spec* time = nullptr, double tempo = 120.0) {
  static char buf[64];
  static bool bad = false;
  if (ImGui::IsWindowAppearing()) {
    std::snprintf(buf, sizeof buf, "%s", paramtext::initial(d, current, time, tempo).c_str());
    ImGui::SetKeyboardFocusHere();
    bad = false;
  }
  ImGui::TextDisabled("%s", d.name.c_str());
  ImGui::SetNextItemWidth(150);
  bool done = false;
  if (ImGui::InputText("##v", buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
    double v;
    if (paramtext::parse(d, buf, v, time, tempo)) {
      out = d.clamp(v), done = true;
      ImGui::CloseCurrentPopup();
    } else {
      bad = true;  // the box stays open with its text: not a value of this parameter
      ImGui::SetKeyboardFocusHere(-1);
    }
  }
  if (ImGui::IsItemEdited()) bad = false;
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
  if (bad) ImGui::TextColored(theme::vec(pal().danger), "%s", i18n::tr("Not a value for this control"));
  ImGui::TextDisabled("%s", i18n::tr("Enter to apply \xC2\xB7 Esc to cancel"));
  return done;
}
}  // namespace

void ParamTypePopup(ParamId pid, const ParamDesc& d) {
  if (!ImGui::BeginPopup("##type")) return;
  App& a = app();
  const auto cur = getParam(a.doc.song(), pid);
  const std::optional<timeknob::Spec> tk = timeknob::forParam(a.doc.song(), pid);
  double v = 0;
  if (typeField(d, cur ? *cur : d.def, v, tk ? &*tk : nullptr, a.doc.song().tempo)) {
    a.doc.endGesture();  // one undo step of its own
    a.doc.setParam(pid, v, false);
    a.doc.endGesture();
  }
  ImGui::EndPopup();
}

bool ValueTypePopup(const ParamDesc& d, double* value) {
  if (!ImGui::BeginPopup("##type")) return false;
  double v = 0;
  const bool done = typeField(d, *value, v);
  if (done) *value = v;
  ImGui::EndPopup();
  return done;
}

const char* ParamControlHint() {
  return i18n::tr("drag \xC2\xB7 Shift fine \xC2\xB7 Ctrl+click reset \xC2\xB7 double-click reset, at default type \xC2\xB7 right-click menu");
}

// J-137: the drawing of Knob alone (the Theme page previews draw the real control).
void DrawKnob(ImDrawList* dl, ImVec2 c, float radius, float norm, bool bipolar, bool hov, bool act) {
  const auto& P = pal();
  float a0 = kPi * 0.75f, a1 = kPi * 2.25f;
  float an = a0 + norm * (a1 - a0);
  const float th = radius >= 14.0f ? 2.5f : 2.0f;
  if (look::styled()) {  // J-129 control style
    look::Knob lk;
    lk.norm = norm, lk.bipolar = bipolar, lk.state = (hov ? look::Hover : 0) | (act ? look::Active : 0);
    lk.size = radius >= 20 ? 2 : radius >= 13 ? 1 : 0;
    look::knob(dl, c, radius, lk);
  } else {
  // Wheel: dark cap with a lighter top edge, rail ring, value ring (light at
  // rest, lit orange while touched), indicator line.
  const ImU32 cap = act ? P.surface600 : hov ? P.surface700 : P.surface800;
  dl->AddCircleFilled(c, radius - th - 1.0f, cap, 32);
  if (P.dark) dl->AddCircle(c, radius - th - 1.5f, theme::withAlpha(P.paper, 0.10f), 32, 1.0f);
  arc(dl, c, radius - th * 0.5f, a0, a1, P.dark ? P.field : P.line, th);
  float from = bipolar ? (a0 + a1) * 0.5f : a0;
  const ImU32 ringRest = P.knobFill;
  if (std::fabs(an - from) > 0.01f)
    arc(dl, c, radius - th * 0.5f, std::min(from, an), std::max(from, an), act || hov ? P.hot : ringRest, th);
  ImVec2 dir(std::cos(an), std::sin(an));
  dl->PathLineTo(ImVec2(c.x + dir.x * radius * 0.15f, c.y + dir.y * radius * 0.15f));  // a path: AddLine is half a pixel off centre
  dl->PathLineTo(ImVec2(c.x + dir.x * (radius - th - 3.0f), c.y + dir.y * (radius - th - 3.0f)));
  dl->PathStroke(hov || act ? P.paper : P.text, 2.0f, 0);
  }
}

// ---- K-148: knob dev report ----
namespace {
struct DevKnob {
  std::string kind, win, id, name;
  ImGuiID item = 0;
  double value = 0, norm = 0, defNorm = 0, stepNorm = 0;
  ImVec2 mn, mx;
  ParamId pid;  // K-446
};
bool gDevKnobs = false;
std::vector<DevKnob> gDevKnobsNow, gDevKnobsLast;  // this frame's controls, the last finished frame's
}  // namespace

void devKnobsEnable(bool on) { gDevKnobs = on; }
bool devKnobsEnabled() { return gDevKnobs; }
std::string devKnobReport() {
  std::string out;
  int i = 0;
  for (const DevKnob& k : gDevKnobsLast) {
    char line[640];
    std::snprintf(line, sizeof line, "  knob %d %s item %08x win \"%s\" id \"%s\" name \"%s\" value %.6g norm %.6f def %.6f step %.6f at %.1f %.1f size %.0f %.0f pid %u %u\n", i++,
                  k.kind.c_str(), static_cast<unsigned>(k.item), k.win.c_str(), k.id.c_str(), k.name.c_str(), k.value, k.norm, k.defNorm, k.stepNorm,
                  static_cast<double>((k.mn.x + k.mx.x) * 0.5f), static_cast<double>((k.mn.y + k.mx.y) * 0.5f), static_cast<double>(k.mx.x - k.mn.x),
                  static_cast<double>(k.mx.y - k.mn.y), static_cast<unsigned>(k.pid.owner), static_cast<unsigned>(k.pid.index));
    out += line;
  }
  return out;
}
bool devKnobCentre(unsigned item, ImVec2& out, std::string* window) {
  for (const DevKnob& k : gDevKnobsLast)
    if (k.item == item) {
      out = ImVec2((k.mn.x + k.mx.x) * 0.5f, (k.mn.y + k.mx.y) * 0.5f);
      if (window) *window = k.win;
      return true;
    }
  return false;
}
void devKnobRecord(const char* kind, const std::string& id, const ParamDesc& d, double value, ImVec2 mn, ImVec2 mx, double stepNorm, ParamId pid) {
  if (!gDevKnobs) return;
  const ImGuiWindow* w = ImGui::GetCurrentWindowRead();
  DevKnob k;
  k.kind = kind, k.win = w ? stableWindowName(w->RootWindow ? w->RootWindow->Name : w->Name) : "-", k.id = id, k.name = d.name;
  k.item = ImGui::GetItemID(), k.value = value, k.norm = d.toNormalized(value), k.defNorm = d.toNormalized(d.def), k.stepNorm = stepNorm, k.mn = mn, k.mx = mx, k.pid = pid;
  gDevKnobsNow.push_back(std::move(k));
}
namespace {
void devKnobsFrame() {
  if (!gDevKnobs) return;
  gDevKnobsLast.swap(gDevKnobsNow);
  gDevKnobsNow.clear();
}
}  // namespace

// ---- K-148: the shared drag and wheel of the knobs ----
// A knob used to move from the value its caller handed in each frame. Callers that keep
// a whole number (or round, or store a float) handed back the rounded value, so a drag
// slower than one step a frame, and every fine drag, rounded back to where it was and
// the knob stuck. The drag now runs on its own position, from the grab to the release.
namespace {
struct KnobMotion {
  ImGuiID id = 0;  // the item being dragged
  double n = 0;    // where the drag has got to, normalized
} gKnobDrag;
struct KnobWheel {
  ImGuiID id = 0;    // the item the wheel last moved (while it stays hovered)
  double n = 0;      // its unrounded position (continuous knobs)
  double steps = 0;  // notches not yet a whole step (stepped knobs, trackpads)
} gKnobWheel;
double gNextKnobStep = 0;

// Continuous knobs: the wheel moves on from where the last notch left it, unless the value
// has been moved elsewhere since (by more than a rounding caller could explain).
double knobWheelPos(ImGuiID id, double norm, double delta) {
  if (gKnobWheel.id != id || std::fabs(gKnobWheel.n - norm) > 0.1) gKnobWheel = {id, norm, 0};
  gKnobWheel.n = std::clamp(gKnobWheel.n + delta, 0.0, 1.0);
  return gKnobWheel.n;
}
// Stepped knobs: whole steps of the notches so far (a trackpad's small ones add up).
double knobWheelSteps(ImGuiID id, double notches) {
  if (gKnobWheel.id != id) gKnobWheel = {id, 0, 0};
  gKnobWheel.steps += notches;
  const double k = std::trunc(gKnobWheel.steps + (gKnobWheel.steps > 0 ? 1e-6 : -1e-6));
  gKnobWheel.steps -= k;
  return k;
}
}  // namespace

void SetNextKnobStep(double step) { gNextKnobStep = step > 0 ? step : 0; }
namespace {
KnobFaceFn gNextKnobFace = nullptr;  // K-112D
}
void SetNextKnobFace(KnobFaceFn fn) { gNextKnobFace = fn; }

double KnobDragPos(double norm) {
  const ImGuiID id = ImGui::GetItemID();
  if (!ImGui::IsItemActive()) {
    if (gKnobDrag.id == id) gKnobDrag.id = 0;
    return norm;
  }
  if (gKnobDrag.id != id || ImGui::IsItemActivated()) gKnobDrag = {id, std::clamp(norm, 0.0, 1.0)};
  return gKnobDrag.n;
}
double KnobDragMove(double delta) {
  gKnobDrag.n = std::clamp(gKnobDrag.n + delta, 0.0, 1.0);
  return gKnobDrag.n;
}
void KnobDragSet(double norm) {
  if (gKnobDrag.id == ImGui::GetItemID()) gKnobDrag.n = std::clamp(norm, 0.0, 1.0);
}

bool Knob(const char* id, double* value, const ParamDesc& d, float radius, const char* label, bool bipolar,
          bool* released, const std::function<void()>& extraMenu) {
  const double explicitStep = d.kind == ParamKind::Choice ? 0.0 : gNextKnobStep;
  gNextKnobStep = 0;
  const bool autoSemi = explicitStep <= 0.0 && isSemitonePitchParam(d);  // K-411: coarse semitone pitch snaps by default
  const KnobFaceFn face = gNextKnobFace;  // K-112D
  gNextKnobFace = nullptr;
  const ImGuiIO& stepIo = ImGui::GetIO();
  const bool semiFine = autoSemi && (stepIo.KeyShift || stepIo.KeyCtrl || stepIo.KeyAlt);
  const double step = explicitStep > 0.0 ? explicitStep : (autoSemi && !semiFine ? 1.0 : 0.0);
  // On the step (whole numbers when 1), inside the range.
  auto onStep = [&](double v) { return step > 0 ? d.clamp(d.min + std::round((v - d.min) / step) * step) : v; };
  const ParamId knobParam = gNextKnobParam;
  gNextKnobParam = ParamId{};
  gKnobWasReset = false;
  // Asked only on a double-click or with the menu open (a mixer draws hundreds of knobs).
  auto selectionReset = [&knobParam] { return knobParam.owner != kNoId && mixerResetPending(app(), knobParam); };
  ImGui::PushID(id);
  {  // K-446: a parameter's knob shows the value automation, a link or an LFO moves while it plays
    double live = 0;
    if (knobParam.owner != kNoId && LiveParamValue(ImGui::GetID("##knob"), knobParam, live)) *value = d.clamp(live);
  }
  const auto& P = pal();
  const float labelFs = std::min(theme::kFontCaption, ImGui::GetFontSize());
  float w = std::max(radius * 2.0f, label ? ImGui::GetFont()->CalcTextSizeA(labelFs, 1e9f, 0, label).x : 0.0f);
  ImVec2 p = ImGui::GetCursorScreenPos();
  float labelH = label ? labelFs + 2.0f : 0.0f;
  // J-128: without a label the item is exactly the face, so the item's centre is the
  // knob's centre (rows of bare knobs line up with the controls beside them).
  alignaudit::nextKind(align::kKnob);  // J-128 panel audit: a dial, not a button
  ImGui::InvisibleButton("##knob", ImVec2(w, radius * 2.0f + (label ? labelH + 2 : 0.0f)));
  bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const double pressed = ValueAtPress(*value);
  const WheelGate wg = wheelGate();  // J-83
  bool changed = false;
  const ImGuiID item = ImGui::GetItemID();
  const double n = d.toNormalized(*value);
  KnobDragPos(n);  // K-148: the drag runs on its own position (see above)
  if (!hov || act) {
    if (gKnobWheel.id == item) gKnobWheel.id = 0;
  }
  ImGuiIO& io = ImGui::GetIO();
  if (act && wg.dragOk && io.MouseDelta.y != 0 && !io.KeyAlt) {
    const double speed = d.kind == ParamKind::Choice ? 0.01 : io.KeyShift ? 0.0008 : 0.005;
    const double v = onStep(d.fromNormalized(KnobDragMove(-io.MouseDelta.y * speed)));
    if (v != *value) {
      *value = v;
      changed = true;
      NoteHeldEdit(item);  // K-446: from here the knob shows the user's value, not the automation's
    }
  }
  if (wg.scale > 0 && io.MouseWheel != 0 && !act) {
    double v = *value;
    if (d.kind == ParamKind::Choice || step > 0)  // one step (choice) a notch
      v = d.clamp(onStep(*value + knobWheelSteps(item, io.MouseWheel) * (step > 0 ? step : 1.0)));
    else
      v = d.fromNormalized(knobWheelPos(item, n, io.MouseWheel * (io.KeyShift ? 0.005 : 0.03) * wg.scale));
    if (v != *value) {
      *value = v;
      changed = true;
    }
    if (released) *released = true;
  }
  ParamDoubleClick dbl = ParamDoubleClick::Type;
  if (DoubleClicked(d, pressed, &dbl)) {  // J-136: reset, or type when already the default
    if (dbl == ParamDoubleClick::Reset || selectionReset()) {
      *value = d.def;
      KnobDragSet(d.toNormalized(d.def));  // a drag that goes on starts from the default
      changed = true;
      gKnobWasReset = true;
      if (released) *released = true;
    } else {
      ImGui::OpenPopup("##type");
    }
  }
  if (released && ImGui::IsItemDeactivated()) *released = true;

  // Draw: track arc 270°, value arc, pointer dot.
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 c(p.x + w * 0.5f, p.y + radius);
  if (face) {
    face(dl, c, radius, static_cast<float>(d.toNormalized(*value)), bipolar, hov, act);
  } else {
    DrawKnob(dl, c, radius, static_cast<float>(d.toNormalized(*value)), bipolar, hov, act);
  }
  if (knobParam.owner != kNoId) {
    if (ImU32 fc = 0; const float fl = collabui::hasFlash(app()) ? collabui::flash(app(), collabchat::paramFlashKey(knobParam), &fc) : 0.0f) {
      dl->AddCircleFilled(c, radius + 3.0f, theme::withAlpha(fc, 0.22f * fl), 24);
      dl->AddCircle(c, radius + 3.5f, theme::withAlpha(fc, 0.95f * fl), 24, 2.2f);
    }
  }
  // K-247: an LFO's swing and live dot, its handle's drop, Alt-drag for its amount (on the knob's item).
  const bool lfoAlt = knobParam.owner != kNoId && lfoui::altOwned(app(), knobParam);
  if (knobParam.owner != kNoId) lfoui::knobOverlay(app(), knobParam, c, radius, act);
  if (label) {
    ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(labelFs, 1e9f, 0, label);
    dl->AddText(ImGui::GetFont(), labelFs, ImVec2(std::round(c.x - ts.x * 0.5f), p.y + radius * 2.0f + 2.0f), P.textDim, label);
  }
  std::string txt = d.name + ": " + d.format(*value);
  if (hov || act) app().setHint(txt + "   (" + ParamControlHint() + ")" + (wg.hint ? std::string("   ") + wheelHintText() : ""));
  if (act) ImGui::SetTooltip("%s", d.format(*value).c_str());
  if (wg.hint) Tooltip("Drag to change, Ctrl+wheel to fine-tune");  // J-83: the wheel scrolls the pane here

  // J-136: right-click menu with the reset first, then type, then the
  // caller's items; Alt+click types directly.
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##kmenu");
  // K-247: on a knob an LFO moves, Alt-drag sets the LFO's amount; an Alt-click (no drag) still types.
  const bool altClick = lfoAlt ? (ImGui::IsItemDeactivated() && io.KeyAlt && io.MouseDragMaxDistanceSqr[0] < 9.0f)
                               : (ImGui::IsItemClicked(ImGuiMouseButton_Left) && io.KeyAlt);
  if (altClick) {
    if (gAltClickResets) {  // R09-04: Option-click resets (Smooth's strips), as the reference's
      *value = d.def;
      KnobDragSet(d.toNormalized(d.def));
      changed = true;
      gKnobWasReset = true;
      if (released) *released = true;
    } else {
      ImGui::OpenPopup("##type");
    }
  }
  bool wantType = false;
  if (ImGui::BeginPopup("##kmenu")) {
    ImGui::TextDisabled("%s", d.name.c_str());
    ImGui::Separator();
    if (ResetMenuItem(d, *value, selectionReset())) {
      *value = d.def;
      changed = true;
      gKnobWasReset = true;
      if (released) *released = true;
    }
    if (ImGui::MenuItem(i18n::tr("Type a value..."))) wantType = true;
    if (extraMenu) {
      ImGui::Separator();
      extraMenu();
    }
    ImGui::EndPopup();
  }
  if (wantType) ImGui::OpenPopup("##type");
  if (ValueTypePopup(d, value)) {
    *value = onStep(*value);
    changed = true;
    if (released) *released = true;
  }
  ImGui::PopID();
  if (knobParam.owner != kNoId && automationOverridden(knobParam)) OverrideMark(ImGui::GetWindowDrawList(), ImVec2(p.x + 4.0f, p.y + 4.0f));  // N59-01
  if (gDevKnobs) {  // K-148
    const double count = d.choices.empty() ? d.max : static_cast<double>(d.choices.size() - 1);
    const double stepNorm = d.kind == ParamKind::Choice ? 1.0 / std::max(1.0, count) : step > 0 && d.max > d.min ? step / (d.max - d.min) : 0.0;
    devKnobRecord(d.kind == ParamKind::Choice ? "choice" : step > 0 ? "step" : "knob", id, d, *value, p, ImVec2(p.x + w, p.y + 2.0f * radius), stepNorm, knobParam);
  }
  return changed;
}

// A mixer track's own control (fader, pan, separation, depth, EQ, sends) while automation or a
// link plays it: the live value, so the strips and the Stage agree during playback. Edits
// still write the stored value.
// K-152 (0.7.8): the song's swing and groove accent knobs follow their automation while the song plays.
static bool liveSwingValue(App& a, ParamId pid, double& v) {
  if (pid.owner != kSongId || (pid.index != static_cast<uint32_t>(SongParam::Swing) && pid.index != static_cast<uint32_t>(SongParam::GrooveAccent)))
    return false;
  if (!a.engine.playing() || a.engine.mode() != PlayMode::Song) return false;
  const Song& s = a.doc.song();
  static const Song* song = nullptr;
  static uint64_t rev = ~0ull;
  static std::vector<AutomationLane> lanes;
  if (song != &s || rev != a.doc.revision()) {
    song = &s, rev = a.doc.revision();
    lanes.clear();
    for (const auto& am : s.automations)
      if (am.owner == kSongId && am.index != static_cast<uint32_t>(SongParam::Tempo)) {
        lanes = automationLanes(s);
        break;
      }
  }
  for (const AutomationLane& l : lanes)
    if (l.targets(pid.owner, pid.index)) {
      v = std::clamp(l.valueAt(a.engine.position()), 0.0, 1.0);  // both run 0..1
      return true;
    }
  return false;
}

// K-446: the control the pointer holds and has moved since it took it (its own value shows, the
// user's grab wins over automation); 0: none. A held control the pointer has not moved yet still
// shows the moving value, so the drag starts where the control was drawn.
static ImGuiID gHeldEdited = 0;

static bool liveMixerValue(App& a, ParamId pid, double& v) {
  const Song& s = a.doc.song();
  // 0.7.9: song settings driven live by an internal controller / LFO follow their live value even stopped.
  if (pid.owner == kSongId && isModulated(s, pid) && a.builder.modulatedValue(pid, v)) return true;
  if (liveSwingValue(a, pid, v)) return true;
  const bool tracks = logicplug::active(a);
  // R06-04 / K-446: every automated control follows its curve while playing (a plugin's, a
  // channel's, a mixer track's, an effect slot's, a macro's: in every layout), and a control an
  // internal controller or the LFO board moves follows it while stopped too (core showsLiveValue,
  // the rule plugin editors use).
  const bool playing = a.engine.playing();
  if (playing || !s.modLinks.empty()) {
    double live = 0;
    if (a.builder.modulatedValue(pid, live) && showsLiveValue(s, pid, true, playing, false)) {
      v = live;
      return true;
    }
    if (playing) return false;
  }
  // R06-12: stopped, a Read track's control shows its curve at the playhead (song mode).
  if (!tracks || a.engine.mode() != PlayMode::Song) return false;
  // K-112D (D5, CPU): the lanes and each track's strip, worked out again only when the song changes
  // (they were made again every frame, and every track's strip looked up per automated control).
  static const Song* song = nullptr;
  static uint64_t rev = ~0ull;
  static int frame = -1000;
  static std::vector<AutomationLane> lanes;
  static std::vector<ObjectId> stripOf;
  const int fr = ImGui::GetFrameCount();
  if (song != &s || rev != a.doc.revision() || fr < frame || fr - frame >= 30) {  // (the bus fold can change without an edit)
    song = &s, rev = a.doc.revision(), frame = fr;
    lanes = automationLanes(s);
    stripOf.assign(s.tracks.size(), kNoId);
    for (int tr = 0; tr < static_cast<int>(s.tracks.size()); ++tr)
      if (const MixerTrack* st = logicplug::trackStrip(s, tr)) stripOf[static_cast<size_t>(tr)] = st->id;
  }
  const AutomationLane* lane = nullptr;
  for (const AutomationLane& l : lanes)
    if (l.targets(pid.owner, pid.index)) lane = &l;
  if (!lane) return false;
  bool read = false;
  for (int tr = 0; tr < static_cast<int>(s.tracks.size()) && !read; ++tr) {
    const PlaylistTrack& pt = s.tracks[static_cast<size_t>(tr)];
    if (pt.autoMode != 1) continue;
    if (pt.laneSet) read = pt.laneOwner == pid.owner && pt.laneIndex == pid.index;
    if (!read && static_cast<size_t>(tr) < stripOf.size()) read = stripOf[static_cast<size_t>(tr)] == pid.owner;
  }
  if (!read) return false;
  const auto d = describeParam(s, pid);
  if (!d) return false;
  v = d->fromNormalized(std::clamp(lane->valueAt(a.engine.position()), 0.0, 1.0));
  return true;
}

// Checkpoint 60 (N59-01): an overridden automated control's mark (its automation paused by hand):
// a lit ring crossed out, centred on `c`.
void OverrideMark(ImDrawList* dl, ImVec2 c, float r) {
  const auto& P = pal();
  dl->AddCircleFilled(c, r + 1.0f, theme::withAlpha(P.surface950, 0.8f));
  dl->AddCircle(c, r, P.hot, 0, 1.5f);
  const float k = r * 0.7071f;
  dl->AddLine(ImVec2(c.x - k, c.y + k), ImVec2(c.x + k, c.y - k), P.hot, 1.5f);
}

bool shownParamValue(ParamId pid, double& v) { return liveMixerValue(app(), pid, v); }

bool ShowsLiveValue(ImGuiID item) {
  const ImGuiID active = ImGui::GetActiveID();
  if (gHeldEdited != 0 && gHeldEdited != active) gHeldEdited = 0;  // let go
  return active != item || gHeldEdited != item;
}
void NoteHeldEdit(ImGuiID item) {
  if (item != 0 && ImGui::GetActiveID() == item) gHeldEdited = item;
}
bool LiveParamValue(ImGuiID item, ParamId pid, double& v) {
  if (pid.owner == kNoId || !ShowsLiveValue(item)) return false;
  return liveMixerValue(app(), pid, v);
}

bool ParamKnob(const char* id, ParamId pid, float radius, const char* label, bool bipolar) {
  App& a = app();
  auto d = describeParam(a.doc.song(), pid);
  auto v = getParam(a.doc.song(), pid);
  if (!d || !v) {
    ImGui::Dummy(ImVec2(radius * 2, radius * 2));
    gNextKnobFace = nullptr;  // K-112D: never carried to another knob
    return false;
  }
  audit::bindControl(pid);  // J-92 binding audit
  double val = *v;
  bool released = false;
  bool linked = false;
  for (const auto& l : a.doc.song().links) linked = linked || (l.owner == pid.owner && l.index == pid.index);
  bool modulated = isModulated(a.doc.song(), pid);  // internal controller link
  // (the value automation, a link or an LFO moves: Knob shows it, SetNextKnobParam below)
  auto menu = [&a, pid]() {
    knobContextMenu(a, pid);  // values, automation, Modulate (LFO board, macros, controllers), MIDI
  };
  ImVec2 kp = ImGui::GetCursorScreenPos();
  SetNextKnobParam(pid);
  bool ch = Knob(id, &val, *d, radius, label, bipolar, &released, menu);
  if (modulated) packs::modulation::drawModulationMarker(a, pid, ImVec2(kp.x + radius, kp.y + radius), radius);
  if (linked || modulated || (a.midiLearning && a.midiLearnTarget == pid)) {  // small dot marks linked / learning knobs
    ImU32 c = a.midiLearning && a.midiLearnTarget == pid ? pal().danger : pal().accent;
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(kp.x + radius * 2 - 2, kp.y + 2), 2.5f, c);
  }
  if (ch && !(gKnobWasReset && mixerResetSelected(a, pid))) a.doc.setParam(pid, val, true);
  if (released) a.doc.endGesture();
  return ch;
}

namespace {
bool gFaderPointer = false;  // K-112c: see setFaderPointer
}  // namespace
void setFaderPointer(bool on) { gFaderPointer = on; }
namespace {
const float* gFaderTicks = nullptr;
int gFaderTickCount = 0;
}  // namespace
static bool gFaderLocked = false;  // R05-04
void setFaderLocked(bool on) { gFaderLocked = on; }
static FaderFace gNextHFader = nullptr;  // c080: the next fader lies horizontally, drawn by this
void SetNextFaderHorizontal(FaderFace face) { gNextHFader = face; }
static double gFaderDbUnity = -1;  // R05-15: > 0: the fader's value reads in dB (its unity position)
void setFaderDb(double unity) { gFaderDbUnity = unity; }

float FaderCapY(ImVec2 p, ImVec2 size, float norm) {
  const look::geom::FaderSpec* spec = nullptr;
  if (!gFaderPointer && look::styled()) switch (look::current()) {
      case ControlStyle::Graphite: spec = &look::geom::kGraphiteFader; break;
      case ControlStyle::Hairline: spec = &look::geom::kHairlineFader; break;
      case ControlStyle::Lumen: spec = &look::geom::kLumenFader; break;
      default: spec = &look::geom::kSlateFader; break;
    }
  return look::geom::faderCapY(p.x, p.y, size.x, size.y, norm, spec);
}

float FaderNormForDb(const ParamDesc& d, double db, double unity) {
  return static_cast<float>(d.toNormalized(d.clamp(dsp::faderValueForDb(db, unity))));
}

void setAltClickResets(bool on) { gAltClickResets = on; }

void setFaderTicks(const float* norms, int count) { gFaderTicks = count > 0 ? norms : nullptr, gFaderTickCount = gFaderTicks ? count : 0; }

// J-137: the drawing of ParamFader alone (norm / defNorm 0..1: the value and the default mark).
void DrawFader(ImDrawList* dl, ImVec2 p, ImVec2 size, float norm, float defNorm, bool hov, bool act) {
  const auto& P = pal();
  if (gFaderPointer) {
    // K-112c (Live): a thin line with a triangle pointing at the meter beside it, at the value.
    const float capH = 18.0f;
    const look::geom::ClassicFader g = look::geom::classicFader(p.x, p.y, size.x, size.y, norm, capH);
    const float cx = g.cx, yc = g.yc;
    dl->AddLine(ImVec2(cx + 0.5f, g.t0), ImVec2(cx + 0.5f, g.t1), P.line, 1.0f);
    const float uy = g.tickY(defNorm);
    dl->AddLine(ImVec2(cx - 2, uy), ImVec2(cx + 3, uy), P.textFaint, 1.0f);
    const ImU32 col = act ? P.hot : hov ? P.paper : P.text;
    dl->AddTriangleFilled(ImVec2(g.left + 2, yc - 5), ImVec2(g.right - 1, yc), ImVec2(g.left + 2, yc + 5), col);
    return;
  }
  if (look::styled()) {  // J-129 control style (the painter's rect: the control plus 8 / 4 px, LookGeom.h)
    look::Fader lf;
    lf.norm = norm, lf.state = (hov ? look::Hover : 0) | (act ? look::Active : 0);
    lf.marks = gFaderTicks, lf.markCount = gFaderTickCount;
    look::fader(dl, ImVec2(p.x - 8, p.y - 4), ImVec2(p.x + size.x + 8, p.y + size.y + 4), lf);
    return;
  }
  // J-139: every part on one centre line cx (the cap used the unrounded centre, half a pixel off the
  // slot on odd widths), and the cap's centre rounded like the ticks (LookGeom.h).
  const float capH = 18.0f;
  const look::geom::ClassicFader g = look::geom::classicFader(p.x, p.y, size.x, size.y, norm, capH);
  const float cx = g.cx, L = g.left, R = g.right, yc = g.yc;
  // Track (sunken slot) with a value fill below the cap: neutral at rest, accent while touched.
  dl->AddRectFilled(ImVec2(cx - 2, g.t0), ImVec2(cx + 2, g.t1), P.surface950, 2);
  dl->AddRectFilled(ImVec2(cx - 1, yc), ImVec2(cx + 1, g.t1), act || hov ? theme::withAlpha(P.hot, 0.9f) : P.lineStrong, 1);
  // Scale ticks every eighth of the travel + the default (unity) mark.
  for (int i = 0; i <= (gFaderTicks ? gFaderTickCount - 1 : 8); ++i) {
    float ty = g.tickY(gFaderTicks ? gFaderTicks[i] : static_cast<float>(i) / 8.0f);
    dl->AddLine(ImVec2(L + 1, ty), ImVec2(L + 4, ty), P.line, 1);
    dl->AddLine(ImVec2(R - 4, ty), ImVec2(R - 1, ty), P.line, 1);
  }
  float uy = g.tickY(defNorm);
  dl->AddLine(ImVec2(L, uy), ImVec2(L + 6, uy), P.textFaint, 1);
  dl->AddLine(ImVec2(R - 6, uy), ImVec2(R, uy), P.textFaint, 1);
  // Cap: raised block with a centre grip line.
  ImU32 capCol = act ? theme::mix(P.knobFill, P.hot, 0.35f) : hov ? P.knobFill : theme::mix(P.textDim, P.surface600, 0.35f);
  if (!P.dark) capCol = act ? theme::mix(P.surface800, P.hot, 0.3f) : hov ? P.paper : P.surface800;
  dl->AddRectFilled(ImVec2(L + 3, g.capY0 + 1), ImVec2(R - 3, g.capY1 + 1), theme::withAlpha(P.ink, 0.35f), 3);
  dl->AddRectFilled(ImVec2(L + 3, g.capY0), ImVec2(R - 3, g.capY1), capCol, 3);
  dl->AddLine(ImVec2(L + 6, yc), ImVec2(R - 6, yc), P.surface900, 2);
}

bool ParamFader(const char* id, ParamId pid, ImVec2 size) {
  App& a = app();
  auto d = describeParam(a.doc.song(), pid);
  auto v = getParam(a.doc.song(), pid);
  const FaderFace hface = gNextHFader;  // c080: this call only
  gNextHFader = nullptr;
  if (!d || !v) return false;
  audit::bindControl(pid);  // J-92 binding audit
  ImGui::PushID(id);
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##fader", size);
  bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const ImGuiID fid = ImGui::GetItemID();
  // K-446: the value it shows (automation playing, a link, an LFO): a grab starts from there.
  double shownNow = *v;
  if (double live = 0; (gFaderLocked || ShowsLiveValue(fid)) && liveMixerValue(a, pid, live)) shownNow = d->clamp(live);
  devKnobRecord("fader", id, *d, shownNow, p, ImVec2(p.x + size.x, p.y + size.y), 0, pid);  // K-148 / K-446: the value drawn
  const double pressed = ValueAtPress(shownNow);
  const WheelGate wg = wheelGate();  // J-83: the thin mixer scrolls under the pointer
  ImGuiIO& io = ImGui::GetIO();
  double n = d->toNormalized(shownNow);
  bool changed = false;
  float capH = 18.0f, travel = hface ? std::max(1.0f, size.x - 12.0f) : size.y - capH;
  const float dragDelta = hface ? io.MouseDelta.x : -io.MouseDelta.y;
  KnobDragPos(n);  // K-148: the shared drag path
  if (act && wg.dragOk && dragDelta != 0 && !gFaderLocked) {
    const double nn = KnobDragMove(dragDelta / travel * (io.KeyShift ? 0.15 : 1.0));
    a.doc.setParam(pid, d->fromNormalized(nn), true);
    changed = true;
    NoteHeldEdit(fid);
  }
  if (wg.scale > 0 && io.MouseWheel != 0 && !act && !gFaderLocked) {
    a.doc.setParam(pid, d->fromNormalized(std::clamp(n + io.MouseWheel * 0.02 * wg.scale, 0.0, 1.0)), true);
    a.doc.endGesture();
  }
  {  // J-136: double-click resets, or types when already the default
    double cv = *v;
    if (!gFaderLocked && ParamDoubleClickReset(pid, *d, cv, pressed)) changed = true, KnobDragSet(d->toNormalized(cv));
  }
  if (gAltClickResets && !gFaderLocked && ImGui::IsItemClicked(ImGuiMouseButton_Left) && io.KeyAlt) {  // R09-04: Option-click resets
    a.doc.endGesture();
    if (!mixerResetSelected(a, pid)) a.doc.setParam(pid, d->def, false);
    a.doc.endGesture();
    KnobDragSet(d->toNormalized(d->def));
    changed = true;
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  bool wantType = false;
  if (ImGui::BeginPopupContextItem("##fadermenu")) {  // reset, type, values, controller links
    ImGui::TextDisabled("%s", d->name.c_str());
    ImGui::Separator();
    double cv = getParam(a.doc.song(), pid).value_or(d->def);
    if (ParamResetMenuItem(pid, *d, cv)) changed = true;
    if (ImGui::MenuItem(i18n::tr("Type a value..."))) wantType = true;
    ImGui::Separator();
    knobContextMenu(a, pid);
    ImGui::EndPopup();
  }
  if (wantType) ImGui::OpenPopup("##type");
  ParamTypePopup(pid, *d);
  double shown = *getParam(a.doc.song(), pid);
  if (double live = 0; (gFaderLocked || ShowsLiveValue(fid)) && liveMixerValue(a, pid, live)) shown = live;  // automation playing
  if (hface) hface(ImGui::GetWindowDrawList(), p, size, static_cast<float>(d->toNormalized(shown)), static_cast<float>(d->toNormalized(d->def)), hov, act);
  else DrawFader(ImGui::GetWindowDrawList(), p, size, static_cast<float>(d->toNormalized(shown)), static_cast<float>(d->toNormalized(d->def)), hov, act);
  if (ImU32 fc = 0; const float fl = collabui::hasFlash(a) ? collabui::flash(a, collabchat::paramFlashKey(pid), &fc) : 0.0f) {
    ImDrawList* fdl = ImGui::GetWindowDrawList();
    fdl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), theme::withAlpha(fc, 0.20f * fl), theme::kRadiusSm);
    fdl->AddRect(ImVec2(p.x - 1.5f, p.y - 1.5f), ImVec2(p.x + size.x + 1.5f, p.y + size.y + 1.5f), theme::withAlpha(fc, 0.95f * fl), theme::kRadiusSm, 0, 2.2f);
  }
  if (automationOverridden(pid)) OverrideMark(ImGui::GetWindowDrawList(), ImVec2(p.x + 4.0f, p.y + 4.0f));  // N59-01
  if (hov || act) {
    auto valueText = [&](double v) {
      if (gFaderDbUnity <= 0) return d->format(v);
      const double g = dsp::faderGain(v, gFaderDbUnity);
      if (g < 1e-5) return std::string("-inf dB");
      double db = dsp::gainToDb(g);
      if (std::fabs(db) < 0.05) db = 0.0;
      char b[24];
      std::snprintf(b, sizeof b, "%.1f dB", db);
      return std::string(b);
    };
    std::string txt = d->name + ": " + valueText(*getParam(a.doc.song(), pid)) + "   (" + ParamControlHint() + ")";
    if (wg.hint) txt += std::string("   ") + wheelHintText();
    app().setHint(txt);
    if (act && !gFaderLocked) ImGui::SetTooltip("%s", valueText(*getParam(a.doc.song(), pid)).c_str());  // R06-11: none on a refused drag
  }
  if (wg.hint) Tooltip("Drag to change, Ctrl+wheel to fine-tune");  // J-83 (delayed, after the hover settles)
  ImGui::PopID();
  return changed;
}

void Meter(ImGuiID key, float peakL, float peakR, ImVec2 size, bool vertical) {
  // J-143: the shared ballistics (instant attack, dB release by elapsed time, per-channel hold).
  static std::map<ImGuiID, LevelMeter> states;
  LevelMeter& s = states[key];
  s.update(peakL, peakR, ImGui::GetIO().DeltaTime);
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::Dummy(size);
  DrawMeter(ImGui::GetWindowDrawList(), p, size, s.level(0), s.level(1), s.hold(0), s.hold(1), vertical);
}

// J-137: the drawing of Meter alone (gains: 1 = 0 dBFS).
void DrawMeter(ImDrawList* dl, ImVec2 p, ImVec2 size, float gainL, float gainR, float holdL, float holdR, bool vertical) {
  const auto& P = pal();
  auto toPos = [](float g) {  // dB scale -60..+6
    float db = g > 1e-6f ? 20.0f * std::log10(g) : -100.0f;
    return std::clamp((db + 60.0f) / 66.0f, 0.0f, 1.0f);
  };
  const float zero = toPos(1.0f), warn = toPos(0.5f);  // 0 dBFS and -6 dBFS
  if (look::styled()) {  // J-129 control style
    look::Meter m;
    m.vertical = vertical, m.l = toPos(gainL), m.r = toPos(gainR);
    // J-143: no hold marker at rest (it used to sit lit at the floor in silence); red only on overs.
    m.peakL = holdL > 1e-3f ? toPos(holdL) : -1.0f, m.peakR = holdR > 1e-3f ? toPos(holdR) : -1.0f;
    m.clip = holdL > 1.0f || holdR > 1.0f;
    look::meter(dl, p, ImVec2(p.x + size.x, p.y + size.y), m);
    return;
  }
  for (int ch = 0; ch < 2; ++ch) {
    float v = toPos(ch == 0 ? gainL : gainR), hold = toPos(ch == 0 ? holdL : holdR);
    if (vertical) {
      float w = std::floor((size.x - 1) * 0.5f);
      ImVec2 a(p.x + ch * (w + 1), p.y), b(a.x + w, p.y + size.y);
      dl->AddRectFilled(a, b, P.surface950, 1);
      auto yAt = [&](float f) { return b.y - f * size.y; };
      float top = yAt(v);
      dl->AddRectFilled(ImVec2(a.x, std::max(top, yAt(warn))), b, P.meterLow);
      if (v > warn) dl->AddRectFilled(ImVec2(a.x, std::max(top, yAt(zero))), ImVec2(b.x, yAt(warn)), P.meterMid);
      if (v > zero) dl->AddRectFilled(ImVec2(a.x, top), ImVec2(b.x, yAt(zero)), P.meterHigh);
      if (hold > 0.01f) {
        float hy = std::round(yAt(hold));
        dl->AddLine(ImVec2(a.x, hy), ImVec2(b.x, hy), hold > zero ? P.danger : P.text, 1);
      }
    } else {
      float h = std::floor((size.y - 1) * 0.5f);
      ImVec2 a(p.x, p.y + ch * (h + 1)), b(p.x + size.x, a.y + h);
      dl->AddRectFilled(a, b, P.surface950, 1);
      auto xAt = [&](float f) { return a.x + f * size.x; };
      float right = xAt(v);
      dl->AddRectFilled(a, ImVec2(std::min(right, xAt(warn)), b.y), P.meterLow);
      if (v > warn) dl->AddRectFilled(ImVec2(xAt(warn), a.y), ImVec2(std::min(right, xAt(zero)), b.y), P.meterMid);
      if (v > zero) dl->AddRectFilled(ImVec2(xAt(zero), a.y), ImVec2(right, b.y), P.meterHigh);
    }
  }
  // 0 dB reference mark.
  if (vertical)
    dl->AddLine(ImVec2(p.x - 2, std::round(p.y + size.y - zero * size.y)), ImVec2(p.x, std::round(p.y + size.y - zero * size.y)), P.textFaint);
}

bool OptionsAsMenus() { return look::flatFaces(); }

bool OptionRow(const char* id, const char* const* labels, int count, int* index, float menuW, const char* const* hints) {
  bool changed = false;
  ImGui::PushID(id);
  if (OptionsAsMenus()) {
    const int cur = *index >= 0 && *index < count ? *index : -1;
    if (BeginCombo("##opt", cur >= 0 ? labels[cur] : "", menuW)) {
      for (int i = 0; i < count; ++i) {
        ImGui::PushID(i);
        if (ImGui::Selectable(labels[i], i == cur) && i != cur) *index = i, changed = true;
        if (hints && hints[i]) Tooltip(hints[i]);
        if (i == cur && ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
  } else {
    for (int i = 0; i < count; ++i) {
      if (i > 0) ImGui::SameLine(0, theme::kS1);
      ImGui::PushID(i);
      if (TextButton(labels[i], *index == i, 0.0f, hints ? hints[i] : nullptr) && *index != i) *index = i, changed = true;
      ImGui::PopID();
    }
  }
  ImGui::PopID();
  return changed;
}

bool BeginCombo(const char* id, const char* preview, float width) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetCursorScreenPos();
  float h = ImGui::GetFrameHeight();
  ImGui::SetNextItemWidth(width);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(theme::kS2, ImGui::GetStyle().FramePadding.y));
  std::string pv = theme::fitText(preview, width - theme::kS2 * 2 - 14);
  bool open = ImGui::BeginCombo(id, pv.c_str(), ImGuiComboFlags_NoArrowButton);
  ImGui::PopStyleVar();
  drawIcon(dl, Icon::ChevronDown, ImVec2(std::round(p.x + width - 12), std::round(p.y + h * 0.5f)), 10, pal().textDim);
  return open;
}

// ------------------------------------------------------------ layout ----

std::string windowTitle(const char* english) {
  // ImHashStr restarts at "###", so "Mixer" and "Mischpult###Mixer" share one id.
  if (std::strstr(english, "###")) return i18n::tr(english);  // a shown name of its own: "Pads###Live pads"
  // clips-audit (F7): Clips' clip band shows the piano roll as its notes editor
  if (std::strcmp(english, "Piano roll") == 0 && layoutui::active() == layout::Preset::Live) return std::string(i18n::tr("Notes editor")) + "###Piano roll";
  return std::string(i18n::tr(english)) + "###" + english;
}

const char* stableWindowName(const char* name) {
  if (!name) return "";
  const char* p = std::strstr(name, "###");
  return p ? p + 3 : name;
}

bool BeginDockWindow(const char* name, bool* open, ImVec2 firstSize) {
  ImGui::SetNextWindowSize(firstSize, ImGuiCond_FirstUseEver);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  bool r = ImGui::Begin(windowTitle(name).c_str(), open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  return r;
}

void EndDockWindow() { ImGui::End(); }

void BeginToolbar(const char* id) { BeginToolbar(id, theme::kToolbarH); }

void BeginToolbar(const char* id, float height) {
  const auto& P = pal();
  const float padY = std::max(0.0f, std::floor((height - ImGui::GetFrameHeight()) * 0.5f));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS2, padY));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(theme::kS1, theme::kS1));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.surface900));
  ImGui::BeginChild(id, ImVec2(0, height), ImGuiChildFlags_AlwaysUseWindowPadding,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleColor();
}

void EndToolbar() {
  ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
  ImGui::GetWindowDrawList()->AddLine(ImVec2(wp.x, wp.y + ws.y - 1), ImVec2(wp.x + ws.x, wp.y + ws.y - 1), pal().line);
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
}

void ToolbarDivider() {
  ImGui::SameLine(0, theme::kS2);
  ImVec2 p = ImGui::GetCursorScreenPos();
  float h = ImGui::GetFrameHeight();
  ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y + 4), ImVec2(p.x, p.y + h - 4), pal().line);
  ImGui::Dummy(ImVec2(1, h));
  ImGui::SameLine(0, theme::kS2);
}

void EmptyState(ImDrawList* dl, ImVec2 mn, ImVec2 mx, const char* title, const char* body) {
  const auto& P = pal();
  App& a = app();
  float w = mx.x - mn.x, h = mx.y - mn.y;
  if (w < 40 || h < 30) return;
  if (title) title = tr(title);
  if (body) body = tr(body);
  float mark = 80.0f;
  bool showMark = h >= 190 && w >= 160;
  float maxW = w - theme::kS6 * 2;
  // Smooth audit (L8): a body wider than the room wraps at word breaks (up to three lines, the last cut
  // with an ellipsis) instead of one line cut short (a narrow pane's hint lost its meaning).
  std::vector<std::string> bodyLines;
  if (body) {
    const std::string b = body;
    auto widthOf = [&](const std::string& s) { return a.fontRegular->CalcTextSizeA(theme::kFontCaption, 1e9f, 0, s.c_str()).x; };
    if (widthOf(b) <= maxW) {
      bodyLines.push_back(b);
    } else {
      std::string cur;
      size_t i = 0;
      while (i < b.size()) {
        size_t j = b.find(' ', i);
        if (j == std::string::npos) j = b.size();
        const std::string word = b.substr(i, j - i);
        const std::string next = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && widthOf(next) > maxW && bodyLines.size() < 2) {
          bodyLines.push_back(cur);
          cur = word;
        } else {
          cur = next;
        }
        i = j + 1;
      }
      if (!cur.empty()) bodyLines.push_back(cur);
    }
  }
  float titleH = title ? theme::kFontBody + 2 : 0, bodyH = static_cast<float>(bodyLines.size()) * (theme::kFontCaption + 2);
  float total = (showMark ? mark + theme::kS4 : 0) + titleH + (body ? theme::kS1 + bodyH : 0);
  float y = std::round(mn.y + (h - total) * 0.5f);
  float cx = mn.x + w * 0.5f;
  if (showMark) {
    theme::drawMark(dl, ImVec2(std::round(cx - mark * 0.5f), y), mark, P.logo, P.surface900, 0.5f);
    y += mark + theme::kS4;
  }
  {  // text plate: keeps the message readable over editor grids (studio hint-panel look)
    float tw = 0;
    if (title) tw = std::max(tw, a.fontBold->CalcTextSizeA(theme::kFontBody, 1e9f, 0, title).x);
    for (const std::string& l : bodyLines) tw = std::max(tw, a.fontRegular->CalcTextSizeA(theme::kFontCaption, 1e9f, 0, l.c_str()).x);
    tw = std::min(tw, maxW);
    const float th = titleH + (body ? theme::kS1 + bodyH : 0);
    if (tw > 0) {
      const ImVec2 q0(std::round(cx - tw * 0.5f - theme::kS3), y - theme::kS2), q1(std::round(cx + tw * 0.5f + theme::kS3), y + th + theme::kS2);
      dl->AddRectFilled(q0, q1, theme::withAlpha(theme::popupBg(P), 0.88f), theme::kRadiusLg);
      dl->AddRect(q0, q1, P.dark ? theme::withAlpha(P.ink, 0.35f) : P.line, theme::kRadiusLg);
    }
  }
  auto line = [&](ImFont* f, float fs, ImU32 col, const char* t) {
    ImVec2 ts = f->CalcTextSizeA(fs, 1e9f, 0, t);
    float tw = std::min(ts.x, maxW);
    theme::textEllipsis(dl, f, fs, ImVec2(std::round(cx - tw * 0.5f), y), maxW, col, t);
    y += fs + 2;
  };
  if (title) line(a.fontBold, theme::kFontBody, P.textDim, title);
  if (body) {
    y += theme::kS1;
    for (const std::string& l : bodyLines) line(a.fontRegular, theme::kFontCaption, P.textFaint, l.c_str());
  }
}

namespace {
struct SectionFrame {
  ImDrawListSplitter split;
  ImVec2 start;
  float right = 0, workMaxX = 0, contentMaxX = 0;
  float width = 0;  // the width it takes in the layout (its border is drawn 1 px inside)
  float column = 0;  // K-112b: the extra indent to the form column (FormColumnIndent)
  bool heading = false;  // K-112b: the caption as a bold heading (the Logic layout's forms)
  std::string caption;
  bool live = false;  // K-112: the Live way, a heading and a rule (no panel)
  float toggleW = 0;  // the check box field width before this group (restored at its end)
};
std::vector<SectionMark> gSectionMarks;
std::vector<std::unique_ptr<SectionFrame>> gSections;
constexpr float kSectionPad = theme::kS2;
bool gBoldCaptions = false;

// K-112: a caption written in capitals ("FILE NAME AND LOCATION") as a sentence ("File name and
// location"), keeping the names and abbreviations that are always written so.

std::string sentenceCase(const std::string& in) {
  bool caps = false;
  for (char c : in) {
    if ((c >= 'a' && c <= 'z') || (static_cast<unsigned char>(c) & 0x80)) return in;  // mixed case, or a translation
    caps = caps || (c >= 'A' && c <= 'Z');
  }
  if (!caps) return in;
  static const char* const keep[] = {"MIDI", "MCP", "AI", "FL", "ASIO", "OSC", "VST", "VST3", "CLAP", "LV2", "AU", "MP3",
                                     "WAV", "FLAC", "URL", "CPU", "UI", "PPQ", "BPM", "MPE", "LFO", "EQ", "ID"};
  static const char* const proper[][2] = {{"STUDIO", "Studio"}, {"GRIDLINE", "Gridline"}, {"OPEN", "Open"}, {"SOUND", "Sound"}, {"CONTROL", "Control"}};
  std::string out;
  size_t i = 0;
  bool first = true;
  while (i < in.size()) {
    size_t j = i;
    while (j < in.size() && ((in[j] >= 'A' && in[j] <= 'Z') || (in[j] >= '0' && in[j] <= '9'))) ++j;
    if (j == i) {
      out += in[i++];
      continue;
    }
    std::string w = in.substr(i, j - i), o;
    for (const char* k : keep)
      if (w == k) o = w;
    for (const auto& pr : proper)
      if (o.empty() && w == pr[0]) o = pr[1];
    if (o.empty()) {
      o = w;
      for (size_t k = first ? 1 : 0; k < o.size(); ++k)
        if (o[k] >= 'A' && o[k] <= 'Z') o[k] = static_cast<char>(o[k] - 'A' + 'a');
    }
    out += o;
    first = false;
    i = j;
  }
  return out;
}
}  // namespace

void drawToggleField(ImDrawList* dl, ImVec2 a, ImVec2 b, int state, bool hovered, bool held) {
  const auto& P = pal();
  const bool on = state != 0;
  const ImU32 face = on ? (held ? theme::mix(P.accent, P.ink, 0.15f) : hovered ? theme::mix(P.accent, P.paper, 0.12f) : P.accent)
                        : (held ? P.surface600 : hovered ? P.surface700 : P.field);
  // GetColorU32 applies the style's alpha (a disabled row dims as every other control does).
  dl->AddRectFilled(a, b, ImGui::GetColorU32(face), 2.0f);
  if (!on) dl->AddRect(a, b, ImGui::GetColorU32(P.dark ? P.lineStrong : P.line), 2.0f);
  const char* t = state == 2 ? "-" : on ? tr("On") : tr("Off");
  theme::centreText(dl, ImGui::GetFont(), ImGui::GetFontSize(), a, b, ImGui::GetColorU32(on ? theme::contrastText(P.accent) : P.textDim), t);
}

bool toggleFields() { return GImGuiGridlineToggleW > 0 && !layoutui::inBaseStyle(); }

bool ToggleRow(const char* label, bool* v) {
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  if (!toggleFields() || w->DC.IsSameLine) return ImGui::Checkbox(label, v);
  const float x0 = ImGui::GetCursorScreenPos().x, right = w->WorkRect.Max.x;
  const float fieldX = std::round(right - kToggleFieldW);
  if (fieldX - x0 < 60.0f) return ImGui::Checkbox(label, v);  // no room for a label column
  ImGui::PushID(label);
  const char* end = ImGui::FindRenderedTextEnd(label);
  const std::string text(label, end);
  TextFit(text.c_str(), fieldX - x0 - theme::kS3, ImGui::GetColorU32(ImGuiCol_Text), true);
  const bool labelClicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);  // never while disabled (not hovered then)
  ImGui::SameLine(0, 0);
  ImGui::SetCursorScreenPos(ImVec2(fieldX, ImGui::GetCursorScreenPos().y));
  bool changed = ImGui::Checkbox("##on", v);
  if (labelClicked && !changed) *v = !*v, changed = true;  // the label toggles too, as a check box's does
  ImGui::PopID();
  return changed;
}

void BeginSection(const char* caption, float width) {
  if (cmdpalette::noting()) cmdpalette::noteSection(caption);  // K-93: settings groups
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  auto f = std::make_unique<SectionFrame>();
  f->start = ImGui::GetCursorScreenPos();
  const float avail = ImGui::GetContentRegionAvail().x;
  f->width = width > 0 ? std::min(width, avail) : avail;
  f->right = f->start.x + f->width - 1;  // border stays inside the clip rect
  f->caption = caption ? tr(caption) : "";
  f->workMaxX = w->WorkRect.Max.x;
  f->contentMaxX = w->ContentRegionRect.Max.x;
  if (livelook::active(app()) && !layoutui::inBaseStyle()) {
    // K-112: as the Live refs draw a group of settings: its name, then a rule to the right edge;
    // the rows under it on the window's own face, flush with the name.
    // K-452: with Studio's check boxes (Clips' On / Off fields are gone).
    f->live = true;
    f->toggleW = GImGuiGridlineToggleW;
    GImGuiGridlineToggleW = 0.0f;
    w->WorkRect.Max.x = w->ContentRegionRect.Max.x = f->right;
    ImGui::BeginGroup();
    if (!f->caption.empty()) {
      App& a = app();
      const auto& P = pal();
      const std::string head = sentenceCase(f->caption);
      const float fs = theme::kFontBody, hh = std::round(fs + 10);
      const ImVec2 p = f->start;
      const float ty = theme::textTop(a.fontBold, fs, p.y, hh);
      const float tw = std::min(a.fontBold->CalcTextSizeA(fs, 1e9f, 0, head.c_str()).x, f->width - 40);
      theme::textEllipsis(w->DrawList, a.fontBold, fs, ImVec2(p.x, ty), tw + 1, P.text, head.c_str());
      // The rule through the capitals' middle (from the pen, so it never drifts a pixel from them).
      const ImFontBaked* fb = a.fontBold->GetFontBaked(fs);
      const ImFontGlyph* capH = fb ? const_cast<ImFontBaked*>(fb)->FindGlyph('H') : nullptr;
      const float ry = capH ? std::floor(ty + (capH->Y0 + capH->Y1) * 0.5f) + 0.5f : std::floor(p.y + hh * 0.5f) + 0.5f;
      if (p.x + tw + theme::kS3 < f->right)
        w->DrawList->AddLine(ImVec2(p.x + tw + theme::kS3, ry), ImVec2(f->right, ry), P.dark ? theme::withAlpha(P.textFaint, 0.75f) : P.line);
      ImGui::Dummy(ImVec2(0, hh - ImGui::GetStyle().ItemSpacing.y));
    }
    gSections.push_back(std::move(f));
    return;
  }
  f->split.Split(w->DrawList, 2);
  f->split.SetCurrentChannel(w->DrawList, 1);
  f->heading = FormColumnIndent() > 0 && !f->caption.empty();
  // Children use GetContentRegionAvail(): end the work rect at the panel's inner edge. K-112b: an
  // unboxed group (heading) has no inner edge, so its controls run to the hairline's end.
  w->WorkRect.Max.x = w->ContentRegionRect.Max.x = f->right - (f->heading ? 0.0f : kSectionPad);
  ImGui::BeginGroup();
  if (f->heading) {
    f->caption = SectionHeading(f->caption.c_str());
    gSectionMarks.push_back({f->caption, f->start.y - w->Pos.y + w->Scroll.y});
  }
  if (gBoldCaptions && !f->heading && !f->caption.empty()) f->caption = sentenceCase(f->caption);
  ImGui::Dummy(ImVec2(0, f->caption.empty() ? kSectionPad - ImGui::GetStyle().ItemSpacing.y
                         : f->heading || gBoldCaptions ? theme::kFontBody + 12
                                                       : theme::kFontLabel + 4));
  ImGui::Indent(kSectionPad);
  // K-112b: the Logic layout's forms start every row at the control column.
  if (const float c = FormRowsIndented() ? FormColumnIndent() : 0.0f; c > kSectionPad) f->column = c - kSectionPad, ImGui::Indent(f->column);
  gSections.push_back(std::move(f));
}

void SetSectionBoldCaptions(bool on) { gBoldCaptions = on; }

std::string SectionHeading(const char* caption) {
  // Words kept in capitals: abbreviations the captions use.
  static const char* const kKeep[] = {"MIDI", "FL", "MCP", "AI", "PPQ", "ASIO", "VST", "VST2", "VST3", "CLAP", "LV2", "AU", "OSC",
                                      "URL", "UI", "CPU", "WAV", "MP3", "BPM", "ID", "OS", "AAC", "DJ", "MPE", "I/O", "LFO"};
  std::string out = caption ? caption : "";
  bool first = true;
  for (size_t i = 0; i < out.size();) {
    size_t j = i;
    while (j < out.size() && out[j] != ' ') ++j;
    const std::string word = out.substr(i, j - i);
    bool keep = false;
    for (const char* k : kKeep) keep = keep || word == k;
    for (size_t c = i; c < j; ++c) {
      unsigned char ch = static_cast<unsigned char>(out[c]);
      if (ch >= 0x80 || keep) continue;  // ASCII only; other scripts are left as translated
      if (std::isalpha(ch)) {
        out[c] = static_cast<char>(first ? std::toupper(ch) : std::tolower(ch));
        first = false;
      }
    }
    if (keep) first = false;
    i = j + 1;
  }
  return out;
}

void SectionMarksReset() { gSectionMarks.clear(); }
const std::vector<SectionMark>& SectionMarks() { return gSectionMarks; }

void SectionFullWidth() {
  if (gSections.empty() || gSections.back()->column <= 0) return;
  ImGui::Unindent(gSections.back()->column);
  gSections.back()->column = 0;
}

void EndSection() {
  if (gSections.empty()) return;
  std::unique_ptr<SectionFrame> f = std::move(gSections.back());
  gSections.pop_back();
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  if (f->live) {  // K-112: no panel; a gap before the next group's name
    GImGuiGridlineToggleW = f->toggleW;
    ImGui::EndGroup();
    w->WorkRect.Max.x = f->workMaxX;
    w->ContentRegionRect.Max.x = f->contentMaxX;
    ImGui::SetCursorScreenPos(ImVec2(f->start.x, ImGui::GetItemRectMax().y));
    ImGui::Dummy(ImVec2(f->width, theme::kS3));
    return;
  }
  if (f->column > 0) ImGui::Unindent(f->column);
  ImGui::Unindent(kSectionPad);
  ImGui::Dummy(ImVec2(0, std::max(0.0f, kSectionPad - ImGui::GetStyle().ItemSpacing.y)));
  ImGui::EndGroup();
  w->WorkRect.Max.x = f->workMaxX;
  w->ContentRegionRect.Max.x = f->contentMaxX;
  const ImVec2 mx(f->right, ImGui::GetItemRectMax().y);
  // Reserve the full panel width (fill panels keep auto-resizing windows stable). J-111h: the whole
  // width it was given, not the border's: one pixel less made an auto-resizing window (AlwaysAutoResize,
  // sizes its width to its content) one pixel narrower every frame, down to its minimum width.
  ImGui::SetCursorScreenPos(ImVec2(f->start.x, mx.y));
  ImGui::Dummy(ImVec2(f->width, 0));
  f->split.SetCurrentChannel(w->DrawList, 0);
  const auto& P = pal();
  ImDrawList* dl = w->DrawList;
  const ImU32 face = P.dark ? theme::mix(P.surface900, P.field, 0.38f) : theme::mix(P.surface900, P.surface800, 0.55f);
  if (f->heading) {
    // K-112b (second pass): the Logic layout's forms are not boxed. 098, 099 and 031 all set their
    // groups straight on the window, a bold heading over each, with one hairline between a group and
    // the one above it in the same column (none over the first).
    struct Ended {
      ImGuiID window;
      int frame;
      float x0, x1, y1;
    };
    static std::vector<Ended> ended;
    const int frame = ImGui::GetFrameCount();
    ended.erase(std::remove_if(ended.begin(), ended.end(), [&](const Ended& e) { return e.frame != frame; }), ended.end());
    float above = -1;
    for (const Ended& e : ended)
      if (e.window == w->ID && e.x0 < mx.x && e.x1 > f->start.x && e.y1 <= f->start.y + 1) above = std::max(above, e.y1);
    if (above >= 0) {
      const float y = std::round((above + f->start.y) * 0.5f);  // AddLine adds the half pixel
      dl->AddLine(ImVec2(f->start.x, y), ImVec2(mx.x, y), P.dark ? theme::withAlpha(P.paper, 0.10f) : P.line, 1.0f);
    }
    ended.push_back({w->ID, frame, f->start.x, mx.x, mx.y});
  } else if (look::styled()) look::hookSection(dl, f->start, mx, face);  // J-129 control style
  else {
    dl->AddRectFilled(f->start, mx, face, theme::kRadiusLg);
    dl->AddRect(f->start, mx, P.dark ? theme::withAlpha(P.ink, 0.45f) : P.line, theme::kRadiusLg);
    if (P.dark)  // lower lip catches the light: the box reads as recessed into the slate
      dl->AddLine(ImVec2(f->start.x + 3, mx.y), ImVec2(mx.x - 3, mx.y), theme::withAlpha(P.paper, 0.06f));
  }
  if (!f->caption.empty() && f->heading) {  // K-112b: a bold heading
    App& a = app();
    theme::textEllipsis(dl, a.fontBold, theme::kFontBody, ImVec2(f->start.x, f->start.y + 8),
                        mx.x - f->start.x - kSectionPad * 2, P.text, f->caption.c_str());
  } else if (!f->caption.empty() && gBoldCaptions) {
    App& a = app();
    theme::textEllipsis(dl, a.fontBold, theme::kFontBody, ImVec2(f->start.x + kSectionPad, f->start.y + 8),
                        mx.x - f->start.x - kSectionPad * 2, P.text, f->caption.c_str());
  } else if (!f->caption.empty()) {
    App& a = app();
    theme::textEllipsis(dl, a.fontMono, theme::kFontLabel, ImVec2(f->start.x + kSectionPad, f->start.y + 5),
                        mx.x - f->start.x - kSectionPad * 2, P.textFaint, f->caption.c_str());
  }
  f->split.Merge(dl);
  ImGui::Dummy(ImVec2(0, 2));
}

bool TabStrip(const char* id, const char* const* labels, int count, int* index, const char* const* hints) {
  const auto& P = pal();
  ImGui::PushID(id);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 q0 = ImGui::GetCursorScreenPos();
  const float tabH = 28.0f, full = ImGui::GetContentRegionAvail().x;
  // J-55: translated labels; when the tabs do not fit (more pages, longer
  // languages) the side padding shrinks, then every tab is cut to fit with an
  // ellipsis (full text in the tooltip).
  std::vector<const char*> tl(static_cast<size_t>(std::max(0, count)));
  float textSum = 0;
  for (int i = 0; i < count; ++i) {
    tl[static_cast<size_t>(i)] = tr(labels[i]);
    textSum += ImGui::CalcTextSize(tl[static_cast<size_t>(i)]).x;
  }
  const float gaps = 2.0f * std::max(0, count - 1);
  float padX = theme::kS4, squeeze = 1.0f;
  if (count > 0 && textSum + gaps + 2 * padX * count > full) {
    padX = std::max(theme::kS1 + 2, std::floor((full - gaps - textSum) / (2.0f * count)));
    if (textSum + gaps + 2 * padX * count > full) squeeze = std::max(0.2f, (full - gaps - 2 * padX * count) / std::max(1.0f, textSum));
  }
  float x = q0.x;
  bool changed = false;
  for (int i = 0; i < count; ++i) {
    const char* text = tl[static_cast<size_t>(i)];
    const float textW = std::floor(ImGui::CalcTextSize(text).x * squeeze);
    const float tw = std::round(textW + 2 * padX);
    ImGui::SetCursorScreenPos(ImVec2(x, q0.y));
    ImGui::PushID(i);
    if (ImGui::InvisibleButton("##tab", ImVec2(tw, tabH)) && *index != i) {
      *index = i;
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = *index == i;
    if (hints && hints[i]) {
      Hint(hints[i]);
      Tooltip(hints[i]);
    } else if (squeeze < 1.0f) {
      Tooltip(labels[i]);
    }
    ImGui::PopID();
    if (on || hov)
      dl->AddRectFilled(ImVec2(x, q0.y), ImVec2(x + tw, q0.y + tabH), on ? P.surface800 : theme::mix(P.surface900, P.surface800, 0.5f),
                        theme::kRadius, ImDrawFlags_RoundCornersTop);
    if (on) dl->AddRectFilled(ImVec2(x + 1, q0.y), ImVec2(x + tw - 1, q0.y + 2), P.hot, 1.0f);
    theme::textEllipsis(dl, ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(std::round(x + padX), std::round(q0.y + (tabH - ImGui::GetFontSize()) * 0.5f)),
                        textW + 1, on ? P.hot : hov ? P.text : P.textDim, text);
    x += tw + 2;
  }
  dl->AddLine(ImVec2(q0.x, q0.y + tabH), ImVec2(q0.x + full, q0.y + tabH), P.dark ? theme::withAlpha(P.ink, 0.5f) : P.lineStrong);
  ImGui::SetCursorScreenPos(ImVec2(q0.x, q0.y + tabH));
  ImGui::Dummy(ImVec2(std::max(0.0f, std::min(full, x - q0.x)), theme::kS2));
  ImGui::PopID();
  return changed;
}

void DragPreview(Icon icon, const char* text, ImU32 tint, const char* pluginType) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = 22.0f, tw = std::min(ImGui::CalcTextSize(text).x, 260.0f);
  const ImU32 bar = tint ? tint : P.hot;
  dl->AddRectFilled(p, ImVec2(p.x + 4, p.y + h), bar, 2.0f);
  if (!pluginType || !drawPluginIcon(dl, pluginType, ImVec2(std::round(p.x + 16), std::round(p.y + h * 0.5f)), 14, PluginIconSurface::Drag)) {
    if (pluginType) notePluginIconFallback(pluginType, PluginIconSurface::Drag);
    drawIcon(dl, icon, ImVec2(std::round(p.x + 17), std::round(p.y + h * 0.5f)), 12, theme::lit(bar));
  }
  theme::textEllipsis(dl, nullptr, 0, ImVec2(p.x + 30, std::round(p.y + (h - ImGui::GetFontSize()) * 0.5f)), tw + 1, P.text, text);
  ImGui::Dummy(ImVec2(tw + 36, h));
}

void Spinner(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
  // A faint ring with a short arc turning on it (still, it reads as a spinner, not a letter).
  const float t = static_cast<float>(ImGui::GetTime()) * 6.0f, th = std::max(1.25f, r * 0.3f);
  const ImU32 ring = (col & ~IM_COL32_A_MASK) | (static_cast<ImU32>(((col >> IM_COL32_A_SHIFT) & 0xFF) * 0.28f) << IM_COL32_A_SHIFT);
  dl->AddCircle(c, r, ring, 16, th);
  dl->PathArcTo(c, r, t, t + 1.9f, 10);
  dl->PathStroke(col, ImDrawFlags_None, th);
}

void Led(ImDrawList* dl, ImVec2 c, float r, bool on, float level) {
  if (look::styled()) return look::led(dl, c, r, on, level);  // J-129 control style
  const auto& P = pal();
  // Studio LED (both themes): green lamp, brighter with activity; off = dark
  // (light theme: pale) lens with a thin rim.
  const ImU32 rim = P.dark ? theme::withAlpha(P.ink, 0.5f) : theme::withAlpha(P.lineStrong, 0.9f);
  if (!on) {
    dl->AddCircleFilled(c, r, theme::mix(P.dark ? P.field : P.surface700, P.led, 0.12f), 16);
    dl->AddCircle(c, r, rim, 16, 1.0f);
    return;
  }
  const float lv = std::clamp(level, 0.0f, 1.0f);
  if (lv > 0.05f) dl->AddCircleFilled(c, r + 2.5f, theme::withAlpha(P.led, 0.22f * std::min(1.0f, lv * 2)), 16);
  dl->AddCircleFilled(c, r, theme::mix(theme::mix(P.led, P.field, P.dark ? 0.25f : 0.05f), theme::mix(P.led, P.paper, 0.35f), lv), 16);
  dl->AddCircle(c, r, P.dark ? theme::withAlpha(P.ink, 0.45f) : theme::mix(P.led, P.ink, 0.35f), 16, 1.0f);
  dl->AddCircleFilled(ImVec2(c.x - r * 0.3f, c.y - r * 0.3f), r * 0.32f, theme::withAlpha(P.paper, 0.35f), 8);
}

void StepPlayOutline(ImDrawList* dl, ImVec2 a, ImVec2 b) {
  constexpr float kTh = 1.5f;  // the stroke straddles its path: inset by half of it
  dl->AddRect(ImVec2(a.x + kTh * 0.5f, a.y + kTh * 0.5f), ImVec2(b.x - kTh * 0.5f, b.y - kTh * 0.5f), pal().playhead,
              std::min(theme::kRadius, (b.x - a.x) * 0.25f), kTh, 0);
}

void StepPad(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on, bool alt, bool hovered, ImU32 tint, float vel) {
  if (look::styled()) return look::stepPad(dl, a, b, on, alt, vel, false, hovered ? look::Hover : 0, look::hookTint(tint));  // J-129 control style
  const auto& P = pal();
  const float r = std::min(theme::kRadius, (b.x - a.x) * 0.25f);
  if (!on) {
    ImU32 body = alt ? P.stepOffAlt : P.stepOff;
    if (hovered) body = theme::mix(body, P.text, 0.14f);
    dl->AddRectFilled(a, b, theme::mix(body, P.ink, 0.28f), r);  // shadow edge
    dl->AddRectFilled(a, ImVec2(b.x, b.y - 1), body, r);
    dl->AddLine(ImVec2(a.x + r, a.y + 0.5f), ImVec2(b.x - r, a.y + 0.5f), theme::withAlpha(P.paper, P.dark ? 0.10f : 0.5f));
    return;
  }
  // Lit pad: light face, slightly tinted by the channel colour; brightness follows velocity.
  ImU32 face = theme::mix(P.stepOn, tint, P.dark ? 0.22f : 0.5f);
  face = theme::mix(theme::mix(face, alt ? P.stepOffAlt : P.stepOff, 0.35f), face, 0.45f + 0.55f * std::clamp(vel, 0.0f, 1.0f));
  if (hovered) face = theme::mix(face, P.paper, 0.15f);
  dl->AddRectFilled(a, b, theme::mix(face, P.ink, 0.35f), r);
  dl->AddRectFilled(a, ImVec2(b.x, b.y - 1), face, r);
  dl->AddRectFilled(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, a.y + std::max(2.0f, (b.y - a.y) * 0.35f)), theme::withAlpha(P.paper, 0.22f), r);
}

void Lcd(ImDrawList* dl, ImVec2 p, ImVec2 size, const char* text, bool hovered, bool active) {
  const auto& P = pal();
  App& a = app();
  const ImU32 lcdBg = P.dark ? P.field : P.surface950;
  if (look::styled()) return look::field(dl, p, ImVec2(p.x + size.x, p.y + size.y), text, (hovered ? look::Hover : 0) | (active ? look::Active : 0), -1, true);  // J-129
  dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), active ? P.surface700 : hovered ? theme::mix(lcdBg, P.surface800, 0.5f) : lcdBg,
                    theme::kRadius);
  dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), active ? P.accent : P.line, theme::kRadius);
  float fs = std::min(theme::kFontLcd, size.y - 8);
  ImVec2 ts = a.fontMonoBold->CalcTextSizeA(fs, 1e9f, 0, text);
  // Shrink to fit narrow (compact) displays instead of spilling over the frame.
  const float room = size.x - 12.0f;
  if (ts.x > room && ts.x > 0) {
    fs = std::max(9.0f, std::floor(fs * room / ts.x));
    ts = a.fontMonoBold->CalcTextSizeA(fs, 1e9f, 0, text);
  }
  dl->AddText(a.fontMonoBold, fs, ImVec2(std::round(p.x + (size.x - ts.x) * 0.5f), std::round(p.y + (size.y - ts.y) * 0.5f)),
              P.text, text);
}

ImU32 LcdWell() {
  const auto& P = pal();
  return look::styled() ? look::lcdWell() : P.dark ? P.field : P.surface950;
}
ImU32 LcdInk() { return look::styled() ? look::lcdInk() : pal().text; }

float LcdCharX(ImVec2 p, ImVec2 size, const char* text, int index) {
  App& a = app();
  float fs = std::min(theme::kFontLcd, size.y - 8);
  ImVec2 ts = a.fontMonoBold->CalcTextSizeA(fs, 1e9f, 0, text);
  const float room = size.x - 12.0f;
  if (ts.x > room && ts.x > 0) {
    fs = std::max(9.0f, std::floor(fs * room / ts.x));
    ts = a.fontMonoBold->CalcTextSizeA(fs, 1e9f, 0, text);
  }
  const int n = static_cast<int>(std::strlen(text));
  const float cw = n > 0 ? ts.x / static_cast<float>(n) : 0.0f;
  return std::round(p.x + (size.x - ts.x) * 0.5f) + cw * static_cast<float>(std::clamp(index, 0, n));
}

const uint32_t* contentPalette(int* count) {
  static const uint32_t pal[] = {0x5A8FD8, 0x4FB8B0, 0x6EBF6A, 0xA9C24B, 0xC9A43C, 0xD8775A, 0xE5484D, 0xD85A8F,
                                 0xA56CD8, 0x7A6FE0, 0x8FA0B5, 0x9A9A9A, 0x6B6B6B, 0x50565E, 0xBDBDBD, 0xEDEDED};
  *count = static_cast<int>(sizeof pal / sizeof pal[0]);
  return pal;
}

bool ColorSwatch(const char* id, uint32_t* rgb, ImVec2 size) {
  ImGui::PushID(id);
  ImVec2 p = ImGui::GetCursorScreenPos();
  bool clicked = ImGui::InvisibleButton("##sw", size);
  ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), theme::rgb(*rgb), 3);
  if (ImGui::IsItemHovered())
    ImGui::GetWindowDrawList()->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), pal().text, 3);
  if (clicked) ImGui::OpenPopup("##pal");
  bool changed = false;
  if (ImGui::BeginPopup("##pal")) {
    int n = 0;
    const uint32_t* cols = contentPalette(&n);
    for (int i = 0; i < n; ++i) {
      if (i % 8) ImGui::SameLine(0, 4);
      ImGui::PushID(i);
      ImVec2 q = ImGui::GetCursorScreenPos();
      if (ImGui::InvisibleButton("c", ImVec2(22, 22))) {
        *rgb = cols[i];
        changed = true;
        ImGui::CloseCurrentPopup();
      }
      ImGui::GetWindowDrawList()->AddRectFilled(q, ImVec2(q.x + 22, q.y + 22), theme::rgb(cols[i]), 4);
      if (cols[i] == *rgb) ImGui::GetWindowDrawList()->AddRect(q, ImVec2(q.x + 22, q.y + 22), pal().text, 4, 2.0f);
      ImGui::PopID();
    }
    float f[3] = {((*rgb >> 16) & 0xFF) / 255.f, ((*rgb >> 8) & 0xFF) / 255.f, (*rgb & 0xFF) / 255.f};
    ImGui::SetNextItemWidth(8 * 26.0f);
    if (ImGui::ColorEdit3("##custom", f, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
      *rgb = (static_cast<uint32_t>(f[0] * 255 + 0.5f) << 16) | (static_cast<uint32_t>(f[1] * 255 + 0.5f) << 8) |
             static_cast<uint32_t>(f[2] * 255 + 0.5f);
      changed = true;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", i18n::tr("Custom"));
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return changed;
}

ImVec2 EditorArea() {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  // clips-audit: the bars as this layout draws them (Clips' menu row and control bar are 21 px taller than
  // Studio's top bar: an editor sized by Studio's bar reached under the status line there).
  ImVec2 a0, a1;
  EditorRoom(a0, a1);  // (above Clips' clip and device band)
  return ImVec2(std::max(240.0f, vp->WorkSize.x - 2 * theme::kS2), std::max(200.0f, a1.y - a0.y - 2 * theme::kS2));
}

int NextFloatingWindowSize(float width) {
  const ImVec2 area = EditorArea();
  // Room for a vertical scrollbar so a scrolling editor never clips sideways.
  const place::EditorFit f = place::fitEditor(width, 0, ImGui::GetStyle().ScrollbarSize, area.x, area.y);
  ImGui::SetNextWindowSizeConstraints(ImVec2(f.window, 0), ImVec2(f.window, f.maxH));
  return f.scrollX ? ImGuiWindowFlags_HorizontalScrollbar : 0;
}

void KeepWindowInViewport() { TrackWindowInViewport(); }  // J-91: clamped before layout (DialogLayout.h)

// K-186: the headphones button at the far left of a channel row (and, K-270, on each Stage room row). A small rounded socket with
// hover and pressed states and subtle tints from the theme's roles: on, a soft green glyph on a
// faintly green socket; muted, a grey glyph on a plain socket; solo, an amber glyph on an amber
// socket. A soft glow while the channel plays.
void PhonesFace(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float level, bool muted, bool soloed, bool hovered, bool pressed) {
  const auto& P = pal();
  const ImU32 base = P.dark ? theme::mix(P.field, P.ink, 0.35f) : theme::mix(P.surface700, P.ink, 0.12f);
  const ImU32 deep = P.dark ? P.paper : P.ink;  // toward more contrast against the panels
  const float r = 3.5f;
  const float l = muted ? 0.0f : std::clamp(level, 0.0f, 1.0f);
  ImU32 face = base, border = theme::withAlpha(P.ink, P.dark ? 0.55f : 0.28f), glyph;
  if (soloed) {
    face = theme::mix(base, P.solo, P.dark ? 0.22f : 0.18f);
    border = theme::withAlpha(P.solo, 0.75f);
    glyph = theme::mix(P.solo, deep, P.dark ? 0.12f : 0.15f);
  } else if (muted) {
    glyph = theme::mix(base, P.textFaint, 0.55f);
  } else {
    face = theme::mix(base, P.led, P.dark ? 0.14f : 0.16f);
    border = theme::withAlpha(P.led, P.dark ? 0.35f : 0.45f);
    glyph = theme::mix(P.led, deep, P.dark ? 0.12f : 0.1f);
  }
  if (hovered && !pressed) face = theme::mix(face, P.dark ? P.paper : P.ink, P.dark ? 0.08f : 0.06f);
  if (pressed) face = theme::mix(face, P.ink, 0.25f);
  if (l > 0.003f) {  // activity: a soft glow around the socket, the glyph brighter on dark faces
    dl->AddRectFilled(ImVec2(p0.x - 2, p0.y - 2), ImVec2(p1.x + 2, p1.y + 2), theme::withAlpha(soloed ? P.solo : P.led, 0.20f * l), r + 2);
    if (P.dark) glyph = theme::mix(glyph, P.paper, 0.35f * l);
  }
  dl->AddRectFilled(p0, p1, face, r);
  if (!pressed)  // a faint top edge: the socket's face catches the light
    dl->AddLine(ImVec2(p0.x + r, p0.y + 0.5f), ImVec2(p1.x - r, p0.y + 0.5f), theme::withAlpha(P.paper, P.dark ? 0.07f : 0.35f));
  dl->AddRect(p0, p1, border, r);
  const ImVec2 c(std::round((p0.x + p1.x) * 0.5f), std::round((p0.y + p1.y) * 0.5f));
  // The glyph is drawn as vectors for this small size (the icon set's headphones have tiny cups at
  // 12 px): a bold headband arc over two full ear cups, about 14 x 12 logical px, crisp at any scale.
  dl->PathArcTo(ImVec2(c.x, c.y + 1.0f), 5.4f, IM_PI * 1.0f, IM_PI * 2.0f, 16);
  dl->PathStroke(glyph, 1.9f, 0);
  dl->AddRectFilled(ImVec2(c.x - 7.0f, c.y + 0.5f), ImVec2(c.x - 3.0f, c.y + 6.0f), glyph, 1.3f);
  dl->AddRectFilled(ImVec2(c.x + 3.0f, c.y + 0.5f), ImVec2(c.x + 7.0f, c.y + 6.0f), glyph, 1.3f);
}


}  // namespace gl::ui
