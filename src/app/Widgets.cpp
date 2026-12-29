#include "ButtonFace.h"
#include "ToggleLog.h"
#include "HelpCard.h"
#include "A11yKeys.h"  // K-475 A4
#include "A11yTree.h"  // K-475 A6
#include "../core/KeyCaps.h"  // K-475: keycaps::fill
#include "../core/Motion.h"  // K-475 A1
#include "../core/PickerPlace.h"
#include "CommandPaletteUi.h"
#include "Look.h"
#include "LookGeom.h"
#include "Widgets.h"
#include "imgui_hooks/ImGuiItemHook.h"
#include "KnobKinds.h"
#include "PixelGrid.h"
#include "PluginIcons.h"
#include "LayoutStyleUi.h"
#include "DialogLayout.h"
#include "LayoutPresets.h"
#include "../core/WindowPlacement.h"
#include "../core/GsfTypes.h"
#include <algorithm>
#include <cfloat>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <numeric>
#include <string>
#include <utility>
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
#include "AutomationEditor.h"
#include "GsfLive.h"
#include "../core/ClampSafe.h"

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
bool gShiftSideways = false;  // ... and whether Shift + wheel scrolls it sideways (K-848)
ImGuiID gDragBlocked = 0;     // pressed while the pane was scrolling: no drag until released
bool gWheelTaken = false;     // a control took this frame's wheel
double gPaneScrolledAt = -1e9;  // when a pane routing the wheel itself last scrolled
ParamId gNextKnobParam;       // SetNextKnobParam: owner kNoId = none
bool gKnobWasReset = false;   // the last Knob's change was a reset
}  // namespace

WheelPolicyScope::WheelPolicyScope(bool paneScrolls, bool shiftSideways) : prev_(gPaneScrolls), prevShift_(gShiftSideways) {
  gPaneScrolls = paneScrolls, gShiftSideways = shiftSideways;
}
WheelPolicyScope::~WheelPolicyScope() { gPaneScrolls = prev_, gShiftSideways = prevShift_; }
bool wheelShiftSideways() {
  const ImGuiIO& io = ImGui::GetIO();
  return gShiftSideways && io.KeyShift && !io.KeyCtrl && !io.KeySuper && !io.KeyAlt;
}
bool wheelPaneScrolls() { return gPaneScrolls; }
bool wheelScrolling() { return gWheel.scrolling(); }
bool wheelFocusActive() { return gWheel.focused() != 0; }
bool wheelModifierHeld() { return keys::modifierIncludes("mixer.wheelAdjust"); }
void wheelClaim() { gWheel.claim(), gWheelTaken = true; }  // (K-525: the panes that route the wheel leave it alone)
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

WheelGate wheelGate(bool takesWheel, bool shiftFine) {
  WheelGate g;
  const bool toPane = !shiftFine && wheelShiftSideways();  // K-848
  const bool hov = ImGui::IsItemHovered();
  const ImGuiIO& io = ImGui::GetIO();
  if (!gPaneScrolls) {  // adjusting pane (the normal mixer, every other view): as before
    // (a sideways scroll under way carries on over the strips sliding under the pointer)
    const double since = ImGui::GetTime() - gPaneScrolledAt;  // (below 0: another plugin window's clock, K-620)
    const bool scrolling = since >= 0 && since < wheelroute::kGestureGap;
    g.scale = hov && takesWheel && !toPane && !scrolling ? 1.0f : 0.0f;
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
  if (!toPane && gWheel.route(q) == wheelroute::Route::Adjust) {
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
namespace {
// K-482 H4: the item a ui::Hint described this frame. Its topic's summary is that status-line hint, so a tooltip on
// the same item keeps its own text.
ImGuiID gHintItem = 0;
int gHintFrame = -1;
void noteHintItem() { gHintItem = ImGui::GetItemID(), gHintFrame = ImGui::GetFrameCount(); }
}  // namespace

void Hint(const std::string& text) {
  noteHintItem();
  a11ytree::hint(text.c_str());  // K-475 A6: the item's name when nothing else names it
  gsf::live::hintLast(text.c_str());  // K-482 H2: the item's hint by path (only in frames naming runs)
  if (cmdpalette::noting()) cmdpalette::noteHint(text.c_str());  // K-93: a menu item's description
  if (HintHovered()) {
    const std::string* topic = gsf::live::topicHint(ImGui::GetItemID());  // K-482 H4: the help topic's summary first
    app().setHint(tr(topic ? topic->c_str() : text.c_str()));
  }
}
void Hint(const char* text) {
  noteHintItem();
  a11ytree::hint(text);  // K-475 A6
  gsf::live::hintLast(text);  // K-482 H2
  if (text && cmdpalette::noting()) cmdpalette::noteHint(text);
  if (text && HintHovered()) {
    const std::string* topic = gsf::live::topicHint(ImGui::GetItemID());  // K-482 H4
    app().setHint(tr(topic ? topic->c_str() : text));
  }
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
  // K-518 (user approved 2026-12-10): a section caption is read, not disabled: the dim ink (faint is a disabled control's, K-492).
  ImGui::TextColored(theme::vec(pal().textDim), "%s", tr(text));
  ImGui::PopFont();
}

void Tooltip(const char* text) {
  if (!text || !*text) return;
  gsf::live::hintLast(text);  // K-482 H2
  a11ytree::hint(text);       // K-475 A6
  const ImGuiID item = ImGui::GetItemID();  // (before BeginTooltip: inside it the last item is the tooltip's own)
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay) && !ImGui::IsItemActive() &&
      ImGui::BeginTooltip()) {
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
    const bool ownHint = gHintFrame == ImGui::GetFrameCount() && gHintItem == item;
    const std::string* topic = ownHint ? nullptr : gsf::live::topicHint(item);  // K-482 H4: the topic's summary
    ImGui::TextUnformatted(tr(topic ? topic->c_str() : text));
    gsf::live::noteTooltip(topic ? topic->c_str() : text);  // (dev: the `tooltip` command)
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
  dl->AddRect(p, p1, theme::withAlpha(P.accent, P.dark ? pixelgrid::hairline(0.50f, 0.38f) : pixelgrid::hairline(0.40f, 0.32f)), r, 0, 1.0f);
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
    ImGui::GetWindowDrawList()->AddRect(a, b, theme::withAlpha(pal().accent, pixelgrid::hairline(0.7f, 0.6f)),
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

// K-492: the colour a face just drawn into `dl` shows at `p` (its solid triangles added since vertex `vtx0` /
// index `idx0`, composited in order over `base`): a layout style draws its faces its own way (bevels, gradients,
// tints), so the label is cleared against what was actually drawn under it.
ImU32 drawnAtRaw(const ImDrawList* dl, int vtx0, int idx0, unsigned vcur0, ImVec2 p, ImU32 base) {
  ImVec4 acc = ImGui::ColorConvertU32ToFloat4(base);
  if (dl->_VtxCurrentIdx < vcur0) return base;  // the list started a new vertex block: nothing to map
  const ImVec2 white = dl->_Data->TexUvWhitePixel;  // (the white pixel the list drew with: the atlas may move it later in the frame)
  auto cross = [](ImVec2 a, ImVec2 b, ImVec2 q) { return (b.x - a.x) * (q.y - a.y) - (b.y - a.y) * (q.x - a.x); };
  for (int i = idx0; i + 2 < dl->IdxBuffer.Size; i += 3) {
    const ImDrawVert* v[3] = {nullptr, nullptr, nullptr};
    bool ok = true;
    for (int k = 0; k < 3; ++k) {
      const long at = static_cast<long>(vtx0) + static_cast<long>(dl->IdxBuffer[i + k]) - static_cast<long>(vcur0);
      if (at < vtx0 || at >= dl->VtxBuffer.Size) ok = false;
      else v[k] = &dl->VtxBuffer[static_cast<int>(at)];
    }
    if (!ok || std::fabs(v[0]->uv.x - white.x) > 1e-6f || std::fabs(v[0]->uv.y - white.y) > 1e-6f) continue;
    const float d = cross(v[0]->pos, v[1]->pos, v[2]->pos);
    if (std::fabs(d) < 1e-6f) continue;
    const float w0 = cross(v[1]->pos, v[2]->pos, p) / d, w1 = cross(v[2]->pos, v[0]->pos, p) / d, w2 = 1.0f - w0 - w1;
    if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;
    const ImVec4 c0 = ImGui::ColorConvertU32ToFloat4(v[0]->col), c1 = ImGui::ColorConvertU32ToFloat4(v[1]->col), c2 = ImGui::ColorConvertU32ToFloat4(v[2]->col);
    const ImVec4 c(c0.x * w0 + c1.x * w1 + c2.x * w2, c0.y * w0 + c1.y * w1 + c2.y * w2, c0.z * w0 + c1.z * w1 + c2.z * w2, c0.w * w0 + c1.w * w1 + c2.w * w2);
    const float a = std::clamp(c.w, 0.0f, 1.0f);
    acc = ImVec4(acc.x * (1 - a) + c.x * a, acc.y * (1 - a) + c.y * a, acc.z * (1 - a) + c.z * a, 1.0f);
  }
  return ImGui::ColorConvertFloat4ToU32(acc);
}

// J-129: under a control style, an ImGui::Button's frame is drawn by the style
// (same rect, ImGui's own frame made transparent); `id` is the button's id
// in the current ID stack, `text` what it shows.
struct StyledButtonFace {
  bool on = false;
  StyledButtonFace(ImGuiID id, const char* text, float width, bool lit, bool primary = false) {
    // (K-628: every control style, the classic one too: one flat face, its word read against it)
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
    ImDrawList* const fdl = ImGui::GetWindowDrawList();
    const int vtx0 = fdl->VtxBuffer.Size, idx0 = fdl->IdxBuffer.Size;
    const unsigned vcur0 = fdl->_VtxCurrentIdx;
    // K-112c: in Live a chosen option is filled in the lit colour with dark text, square cornered
    // (the layout's own rounding), as every ref draws a switch that is on.
    const bool live = false;  // K-452: Studio's buttons in Clips too (its flat frames, square fills and footer pills are gone)
    const bool filled = (primary && !dis) || (live && lit);  // (K-628: a greyed main action looks as every other greyed button)
    const float r = live ? st.FrameRounding : std::min(theme::radius(), st.FrameRounding);  // (the frame round it has the style's corners: square in the Tracker)
    if (live && InDialogFooter()) {  // a dialog's footer buttons are pills with a rim (each ref dialog's Cancel / OK row)
      const auto& P = pal();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 q(p.x + sz.x, p.y + sz.y);
      ImU32 fill = filled ? P.hot : P.surface700;
      if (held) fill = theme::mix(fill, IM_COL32(0, 0, 0, 255), 0.15f);
      else if (hov) fill = theme::mix(fill, P.paper, 0.08f);
      if (dis) fill = theme::withAlpha(fill, 0.5f);
      dl->AddRectFilled(p, q, fill, sz.y * 0.5f);
      dl->AddRect(p, q, theme::mix(fill, IM_COL32(0, 0, 0, 255), 0.45f), sz.y * 0.5f, 1.0f);
    } else if (filled)  // K-172: the main action: raised and filled
      look::hookPrimary(ImGui::GetWindowDrawList(), p, ImVec2(p.x + sz.x, p.y + sz.y), r, faceState(hov, held, false) | dis, pal().hot);
    else
      look::hookFace(ImGui::GetWindowDrawList(), p, ImVec2(p.x + sz.x, p.y + sz.y), r, faceState(hov, held, lit) | dis, pal().hot, true);
    ImU32 ink = filled ? look::primaryText(pal().hot, dis) : ImGui::GetColorU32(ImGuiCol_Text);
    if (!dis) {  // K-492: the label at AA on the face the style drew (its middle, upper and lower thirds)
      const ImU32 base = ImGui::GetColorU32(ImGuiCol_WindowBg) | IM_COL32_A_MASK;
      const float cx = p.x + sz.x * 0.5f;
      ink = theme::readableOnEach(ink | IM_COL32_A_MASK, {drawnAtRaw(fdl, vtx0, idx0, vcur0, ImVec2(cx, p.y + sz.y * 0.5f), base),
                                                         drawnAtRaw(fdl, vtx0, idx0, vcur0, ImVec2(cx, p.y + sz.y * 0.3f), base),
                                                         drawnAtRaw(fdl, vtx0, idx0, vcur0, ImVec2(cx, p.y + sz.y * 0.7f), base)});
    }
    pushedText = filled || !dis;
    if (pushedText) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ink));
    const ImVec4 clear(0, 0, 0, 0);
    ImGui::PushStyleColor(ImGuiCol_Button, clear);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, clear);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, clear);
    ownEdge = look::current() != look::Dir::Tracker;  // K-628: the face has its own hairline; the frame's would cover it
    if (ownEdge) ImGui::PushStyleColor(ImGuiCol_Border, clear);
  }
  ~StyledButtonFace() {
    if (on) ImGui::PopStyleColor(3 + (pushedText ? 1 : 0) + (ownEdge ? 1 : 0));
  }
  bool pushedText = false, ownEdge = false;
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
  gsf::live::autoItem(id);  // K-482 H1
  gsf::live::typeLast(gsf::types::kButtonIcon);  // H7
  if (active) a11ytree::states(a11y::state::Pressed);  // K-475 A6
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // Studio look (both themes): an active button keeps a quiet raised face and
  // lights its glyph in the tool's role colour (activeCol) or the lit-glyph orange.
  IconFace(dl, p, ImVec2(p.x + size, p.y + size), hov, held, active, activeCol);  // (J-129: the control style's face when styled)
  const ImU32 fg = IconInk(hov, active, activeCol, idleCol);  // K-177: white glyphs option
  const float gs = std::round(size * 0.56f);
  const ImVec2 mid(std::round(p.x + size * 0.5f), std::round(p.y + size * 0.5f));
  if (icon == Icon::Up || icon == Icon::Down)  // K-536: the caret's ink on the button's middle (in its own box the up one sits higher than the down one)
    drawIconFit(dl, icon, ImVec2(mid.x - gs * 0.39f, mid.y - gs * 0.234f), ImVec2(mid.x + gs * 0.39f, mid.y + gs * 0.234f), fg);
  else
    drawIcon(dl, icon, mid, gs, fg);
  if (hint) {
    Hint(hint);
    Tooltip(hint);
  }
  ImGui::PopID();
  return pressed;
}

// An icon button's colour while it is on. High contrast: the view colour is the one accent (K-628); colours that mean
// something (record, mute, snap) stay.
static ImU32 litGlyph(ImU32 activeCol) {
  const bool plain = !activeCol || (pal().high && activeCol == theme::rgb(theme::role::kView));
  return plain ? pal().hot : theme::lit(activeCol);
}
void IconFace(ImDrawList* dl, ImVec2 p0, ImVec2 p1, bool hov, bool held, bool on, ImU32 activeCol) {
  const auto& P = pal();
  const ImU32 glyph = litGlyph(activeCol);
  if (look::styled()) {
    look::hookFace(dl, p0, p1, theme::radius(), faceState(hov, held, on), on ? glyph : 0, false);
    return;
  }
  // K-542: on is the soft tint of the glyph's colour (no underline, no lit edge)
  const ImU32 bg = held ? P.surface600 : on ? theme::onTint(P, glyph, hov ? P.surface700 : P.surface800) : hov ? P.surface700 : 0;
  if (bg) dl->AddRectFilled(p0, p1, bg, theme::radius());
}

ImU32 IconInk(bool hov, bool on, ImU32 activeCol, ImU32 idleCol) {
  const auto& P = pal();
  const ImU32 glyph = litGlyph(activeCol);
  return on ? glyph : hov ? P.text : idleCol ? theme::tint(idleCol) : P.whiteGlyphs ? P.text : P.textDim;
}

bool ToggleIcon(const char* id, Icon icon, bool on, float size, const char* hint, float mirror) {
  ImGui::PushID(id);
  ImVec2 p = ImGui::GetCursorScreenPos();
  bool pressed = ImGui::InvisibleButton("##ti", ImVec2(size, size));
  gsf::live::autoItem(id);  // K-482 H1
  gsf::live::typeLast(gsf::types::kButtonToggle);  // H7
  if (on) a11ytree::states(a11y::state::Pressed);  // K-475 A6
  bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const auto& P = pal();
  // On: lit glyph (window / option toggles light up in the view role colour) on the K-542 tint of that colour.
  // (High contrast: the one accent every other lit control has, K-628.)
  const ImU32 lit = litGlyph(theme::rgb(theme::role::kView));
  const ImU32 idle = P.whiteGlyphs ? P.textDim : P.textFaint;  // K-177: white glyphs option
  ImU32 fg = 0;
  if (look::styled()) {
    look::hookFace(dl, p, ImVec2(p.x + size, p.y + size), theme::radius(), faceState(hov, held, on), lit, false);  // J-129 control style
    fg = on ? lit : hov ? P.text : idle;
    togglelog::note("ui::ToggleIcon", on, false, false, true);
  } else {
    fg = face::iconToggle(dl, p, ImVec2(p.x + size, p.y + size), theme::radius(), on, hov, held, lit, idle, "ui::ToggleIcon");
  }
  const ImVec2 ic(std::round(p.x + size * 0.5f), std::round(p.y + size * 0.5f));
  const int v0 = dl->VtxBuffer.Size;
  drawIcon(dl, icon, ic, std::round(size * 0.52f), fg);
  if (mirror != 1.0f)  // J-91: the glyph's quad(s) scaled about the centre (mirrored at -1)
    for (int i = v0; i < dl->VtxBuffer.Size; ++i) dl->VtxBuffer[i].pos.x = ic.x + (dl->VtxBuffer[i].pos.x - ic.x) * mirror;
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
  gsf::live::autoItem(id);  // K-482 H1
  gsf::live::typeLast(gsf::types::kButtonIcon);  // H7
  if (a11ytree::collecting()) {  // K-475 A6: the tool's name; the chosen tool is pressed
    a11ytree::node(a11y::Role::Toggle, name ? tr(name) : "");
    if (active) a11ytree::states(a11y::state::Pressed);
  }
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const auto& P = pal();
  const ImU32 lit = roleCol ? theme::lit(roleCol) : P.hot;
  const ImVec2 q1(p.x + size, p.y + size);
  // Faces: pressed (deepest), active (K-542: the soft tint of the tool's role colour, no underline), hover.
  ImU32 fg = 0;
  if (look::styled()) {
    look::hookFace(dl, p, q1, theme::radius(), faceState(hov, held, active), lit, false);  // J-129 control style
    fg = active ? lit : held || hov ? P.text : P.textDim;
    togglelog::note("ui::ToolButton", active, false, false, true);
  } else {
    fg = face::iconToggle(dl, p, q1, theme::radius(), active, hov, held, lit, P.textDim, "ui::ToolButton");
    if (held && !active) fg = P.text;
  }
  // Every tool's ink fits the same square (12 px in a 24 px control), centred: the SVGs fill their
  // 24-unit grid differently (the pencil reaches the corners, the brush is narrow), so drawing them in
  // one SVG box made them different sizes (and put some on the old underline).
  const float ink = std::round(icons::toolIconBox(size) * 0.75f);
  const ImVec2 ic(p.x + size * 0.5f, p.y + size * 0.5f);
  drawIconFit(dl, icon, ImVec2(ic.x - ink * 0.5f, ic.y - ink * 0.5f), ImVec2(ic.x + ink * 0.5f, ic.y + ink * 0.5f), fg);
  if (hov) {
    const std::string tip = toolTip(name, desc, keyId);
    Hint(tip);  // K-482: through the help topics, as every other control's line (built only while hovered)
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

FaceMark markFace(ImDrawList* dl) { return FaceMark{dl, dl->VtxBuffer.Size, dl->IdxBuffer.Size, dl->_VtxCurrentIdx}; }
ImU32 drawnAt(const FaceMark& m, ImVec2 p, ImU32 base) { return m.dl ? drawnAtRaw(m.dl, m.vtx, m.idx, m.cur, p, base) : base; }
ImU32 inkOnDrawn(const FaceMark& m, ImVec2 p0, ImVec2 p1, ImU32 ink, ImU32 base, float ratio) {
  const float cx = (p0.x + p1.x) * 0.5f, h = p1.y - p0.y;
  return theme::readableOnEach(ink, {drawnAt(m, ImVec2(cx, p0.y + h * 0.5f), base), drawnAt(m, ImVec2(cx, p0.y + h * 0.3f), base),
                                     drawnAt(m, ImVec2(cx, p0.y + h * 0.7f), base)},
                               ratio);
}

namespace {
// Where a button's label starts, for every kind of button: a layout style centres it by the capitals' height, as
// theme::centreText does; elsewhere by its line, as ImGui does.
float labelTop(ImVec2 a, ImVec2 b, float line) {
  if (layoutui::styled()) return theme::textTop(ImGui::GetFont(), ImGui::GetFontSize(), a.y, b.y - a.y);
  return a.y + std::max(0.0f, (b.y - a.y - line) * ImGui::GetStyle().ButtonTextAlign.y);
}
// The last button's label under a layout style, centred in its box.
void centredLabel(const std::string& shown, ImU32 col) {
  const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (shown.find('\n') != std::string::npos) {  // K-534: a label on several lines (a long name): each line centred
    const float lh = ImGui::GetTextLineHeight();
    float y = std::round(mn.y + (mx.y - mn.y - lh * static_cast<float>(1 + std::count(shown.begin(), shown.end(), '\n'))) * 0.5f);
    for (size_t i = 0; i <= shown.size();) {
      const size_t j = std::min(shown.find('\n', i), shown.size());
      theme::centreText(dl, ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(mn.x, y), ImVec2(mx.x, y + lh), col, shown.substr(i, j - i).c_str());
      y += lh;
      i = j + 1;
    }
    return;
  }
  // K-450: leading spaces keep room at the start (a plugin's icon there): the text centres in the rest.
  const size_t lead = shown.find_first_not_of(' ');
  const float leadW = lead != std::string::npos && lead > 0 ? ImGui::CalcTextSize(shown.substr(0, lead).c_str()).x : 0.0f;
  theme::centreText(dl, ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(mn.x + leadW, mn.y), mx, col, shown.c_str() + (leadW > 0 ? lead : 0));
}
}  // namespace

// K-673: ImGui's button; a label on several lines has each line centred, not the block.
static bool buttonLines(const char* t, float width) {
  const std::string shown(t, ImGui::FindRenderedTextEnd(t));
  if (shown.find('\n') == std::string::npos) return ImGui::Button(t, ImVec2(width, 0));
  const ImU32 textCol = ImGui::GetColorU32(ImGuiCol_Text);
  ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 0));
  const bool r = ImGui::Button(t, ImVec2(width, 0));
  ImGui::PopStyleColor();
  centredLabel(shown, textCol);
  return r;
}

void AlignTextToButton() {
  ImGui::AlignTextToFramePadding();
  if (layoutui::styled())
    ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset = std::max(0.0f, theme::textTop(ImGui::GetFont(), ImGui::GetFontSize(), 0, ImGui::GetFrameHeight()));
}

bool TextButton(const char* label, bool active, float width, const char* hint) {
  const auto& P = pal();
  if (width > 0) width = std::max(width, std::ceil(TextButtonWidth(label)));  // K-628: never narrower than its word
  togglelog::note("ui::TextButton", active, false, false, true);
  if (width > 0 && label && label[0] != '\x1b') combofit::button(tr(label), width);
  if (active) {  // K-542: on is the soft accent tint, the label in the accent (no lit edge, no underline)
    const theme::FaceLook rest = theme::switchLook(P, true, false, false), hov = theme::switchLook(P, true, true, false),
                          held = theme::switchLook(P, true, false, true);
    ImGui::PushStyleColor(ImGuiCol_Button, theme::vec(rest.face));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::vec(hov.face));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::vec(held.face));
    // K-492: the lit word at AA on every lit face (rest, hover, held), and on the plain faces a layout style may draw lit instead
    // (K-628: the flat face is always the tint, so its word keeps the joined switch's colour)
    const ImU32 ink = look::current() != look::Dir::Tracker ? rest.text
                                                            : theme::readableOnEach(rest.text, {rest.face, hov.face, held.face, P.surface800, P.surface700, P.surface600});
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(ink));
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
      gsf::live::autoItem(label);  // K-482 H1
      gsf::live::typeLast(gsf::types::kButtonPush);  // H7
      labelCol = ImGui::GetColorU32(ImGuiCol_Text);  // K-112c: the face's own text colour (Live fills a lit face)
    }
    ImGui::PopID();
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const ImVec2 pos(a.x + std::max(0.0f, (b.x - a.x - ts.x) * st.ButtonTextAlign.x), labelTop(a, b, ts.y));
    drawLabel(ImGui::GetWindowDrawList(), pos, labelCol, label);
  } else if (layoutui::styled()) {
    // K-112: a layout style draws the label itself, centred by the font's ink and capital height
    // (the button keeps its label, id and size; ImGui's own text is drawn clear).
    const char* t = tr(label);
    const StyledButtonFace face(ImGui::GetID(t), t, width, active);  // J-129 control style
    const ImU32 textCol = ImGui::GetColorU32(ImGuiCol_Text);
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 0));
    r = ImGui::Button(t, ImVec2(width, 0));
    gsf::live::autoItem(label);  // K-482 H1
    gsf::live::typeLast(gsf::types::kButtonPush);  // H7
    ImGui::PopStyleColor();
    const std::string shown(t, ImGui::FindRenderedTextEnd(t));
    centredLabel(shown, textCol);
  } else {
    const StyledButtonFace face(ImGui::GetID(tr(label)), tr(label), width, active);  // J-129 control style
    r = buttonLines(tr(label), width);
    gsf::live::autoItem(label);  // K-482 H1
    gsf::live::typeLast(gsf::types::kButtonPush);  // H7
  }
  if (active) ImGui::PopStyleColor(4);
  if (hint) {
    Hint(hint);
    Tooltip(hint);
  }
  return r;
}

bool PrimaryButton(const char* label, float width, const char* hint, bool enabled) {
  if (width > 0 && label && label[0] != '\x1b') combofit::button(tr(label), width);
  // K-172: the window's main action: the control style's primary face (K-628: flat, filled with the lit colour). Hovered and pressed move it away from its label (theme::primaryFace); never the toggle look.
  const auto& P = pal();
  if (!enabled) ImGui::BeginDisabled();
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
      gsf::live::autoItem(label);  // K-482 H1
      gsf::live::typeLast(gsf::types::kButtonPush);  // H7
    }
    ImGui::PopID();
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const ImVec2 pos(a.x + std::max(0.0f, (b.x - a.x - ts.x) * st.ButtonTextAlign.x), labelTop(a, b, ts.y));
    drawLabel(ImGui::GetWindowDrawList(), pos, look::primaryText(P.hot, enabled ? 0 : look::Disabled), label);
  } else if (layoutui::styled()) {  // the label as TextButton's, so both stand on one line
    const char* t = tr(label);
    const StyledButtonFace face(ImGui::GetID(t), t, width, false, true);
    const ImU32 textCol = ImGui::GetColorU32(ImGuiCol_Text);
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 0));
    r = ImGui::Button(t, ImVec2(width, 0));
    gsf::live::autoItem(label);  // K-482 H1
    gsf::live::typeLast(gsf::types::kButtonPush);  // H7
    ImGui::PopStyleColor();
    centredLabel(std::string(t, ImGui::FindRenderedTextEnd(t)), textCol);
  } else {
    const StyledButtonFace face(ImGui::GetID(tr(label)), tr(label), width, false, true);
    r = buttonLines(tr(label), width);
    gsf::live::autoItem(label);  // K-482 H1
    gsf::live::typeLast(gsf::types::kButtonPush);  // H7
  }
  if (!enabled) ImGui::EndDisabled();
  if (hint) {
    Hint(hint);
    Tooltip(hint);
  }
  return r && enabled;
}

bool DangerButton(const char* label, bool armed, float width, const char* hint) {
  if (width > 0 && label && label[0] != '\x1b') combofit::button(tr(label), width);
  const auto& P = pal();
  if (armed) {
    ImGui::PushStyleColor(ImGuiCol_Button, theme::vec(P.danger));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::vec(theme::mix(P.danger, P.paper, 0.12f)));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::vec(theme::mix(P.danger, P.ink, 0.15f)));
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(theme::contrastText(P.danger)));
  } else {
    const float k = P.dark ? 0.10f : 0.08f;
    ImGui::PushStyleColor(ImGuiCol_Button, theme::vec(theme::mix(P.surface800, P.danger, k)));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::vec(theme::mix(P.surface700, P.danger, k + 0.06f)));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::vec(theme::mix(P.surface600, P.danger, k + 0.10f)));
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(theme::lit(P.danger)));
  }
  const bool tintedEdge = !P.high;  // K-628: the hairline leans to the danger colour
  if (tintedEdge) ImGui::PushStyleColor(ImGuiCol_Border, theme::vec(theme::mix(P.dark ? P.line : P.lineStrong, P.danger, 0.55f)));
  const bool own = layoutui::styled();  // the label as TextButton's
  const char* t = tr(label);
  const ImU32 textCol = ImGui::GetColorU32(ImGuiCol_Text);
  if (own) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 0));
  const bool r = ImGui::Button(t, ImVec2(width, 0));
  gsf::live::autoItem(label);  // K-482 H1
  gsf::live::typeLast(gsf::types::kButtonPush);  // H7
  ImGui::PopStyleColor((own ? 5 : 4) + (tintedEdge ? 1 : 0));
  if (own) centredLabel(std::string(t, ImGui::FindRenderedTextEnd(t)), textCol);
  if (hint) {
    Hint(hint);
    Tooltip(hint);
  }
  return r;
}

void DevButtonRow(bool print) {
  const char* const names[3] = {"plain", "main", "red"};
  for (int icon = 0; icon < 2; ++icon)
    for (int k = 0; k < (icon ? 2 : 3); ++k) {  // (a red button takes no icon label)
      ImGui::PushID(icon * 3 + k);
      if (k) ImGui::SameLine();
      const char* const l = icon ? GL_ICON_LABEL("plus", "+") : "H";
      if (k == 0) TextButton(l, false, 60);
      else if (k == 1) PrimaryButton(l, 60);
      else DangerButton(l, false, 60);
      const ImVector<ImDrawVert>& v = ImGui::GetWindowDrawList()->VtxBuffer;
      float y0 = 1e9f, y1 = -1e9f;
      for (int i = std::max(0, v.Size - 4); i < v.Size; ++i) y0 = std::min(y0, v[i].pos.y), y1 = std::max(y1, v[i].pos.y);
      const float top = ImGui::GetItemRectMin().y;
      if (print)
        std::printf("buttonrow %s %s %.2f %.2f of %.2f\n", names[k], icon ? "icon" : "word", static_cast<double>(y0 - top), static_cast<double>(y1 - top),
                    static_cast<double>(ImGui::GetItemRectSize().y));
      ImGui::PopID();
    }
  // and a joined switch whose segments have a width each
  static int seg = 1;
  const char* const words[3] = {"Aa", "Middle", "Bb"};
  const float widths[3] = {40.0f, 90.0f, 60.0f};
  SetNextSegmentedWidths(widths, 3);
  Segmented("##widths", words, 3, &seg);
}

float TextButtonWidth(const char* label) {
  const char* t = label && label[0] == '\x1b' ? labelText(label) : tr(label);
  return ImGui::CalcTextSize(t, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2;
}

void StatusDot(ImU32 col, bool pulse) {
  const float h = ImGui::GetTextLineHeight(), r = 3.5f;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float baseOff = ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset;
  ImGui::Dummy(ImVec2(r * 2 + 2, h));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // on the text's line: a frame-aligned line (AlignTextToFramePadding) starts its text lower
  const ImVec2 c(p.x + r + 1, p.y + baseOff + h * 0.5f);
  if (pulse && motion::animationsOn()) {  // K-475 A1: a still dot under reduced motion
    const float k = motion::pulse(ImGui::GetTime(), 4.0);
    dl->AddCircleFilled(c, r + 2.5f * k, theme::withAlpha(col, 0.25f * (1 - k)), 16);
  }
  dl->AddCircleFilled(c, r, col, 16);
  ImGui::SameLine(0, theme::kS1 + 2);
}

namespace {
bool gNextSegTabs = false;
bool gNextSegJoined = false;  // K-542: the next Segmented is drawn as the plugin header's joined switches
float gNextSegTotal = 0;
std::vector<float> gNextSegWidths;
bool gNextSegOwnNames = false;
std::string gNextSegNames; ParamId gNextSegPid;  // GSF: SetNextSegmentedNames (the next Segmented only)
}
void SetNextSegmentedJoined() { gNextSegJoined = true; }
void SetNextSegmentedNames(const std::string& base, ParamId pid) { gNextSegNames = base; gNextSegPid = pid; }
void SetNextSegmentedOwnNames() { gNextSegOwnNames = true; }

static bool gNextSegFit = false;
void FitNextSegmented() { gNextSegFit = true; }
void SetNextSegmentedWidth(float total) { gNextSegTotal = total; }
void SetNextSegmentedWidths(const float* widths, int count) { gNextSegWidths.assign(widths, widths + std::max(0, count)); }

bool Segmented(const char* id, const char* const* labels, int count, int* index, float segWidth, float height,
               const char* const* hints) {
  const auto& P = pal();
  const bool tabs = gNextSegTabs;
  const std::string segNames = gNextSegNames; const ParamId segPid = gNextSegPid; gNextSegNames.clear(); gNextSegPid = ParamId{};  // GSF: consumed by this call
  gNextSegTabs = false;
  const bool fitWords = gNextSegFit;
  gNextSegFit = false;
  const bool joined = gNextSegJoined && !tabs;
  gNextSegJoined = false;
  const float total = gNextSegTotal;
  gNextSegTotal = 0;
  std::vector<float> own;
  own.swap(gNextSegWidths);
  if (static_cast<int>(own.size()) != count) own.clear();
  ImGui::PushID(id);
  if (height <= 0) height = ImGui::GetFrameHeight();
  std::vector<const char*> trLabels(static_cast<size_t>(std::max(0, count)));
  for (int i = 0; i < count; ++i) trLabels[static_cast<size_t>(i)] = tr(labels[i]);
  const char* const* english = labels;
  const bool ownNames = std::exchange(gNextSegOwnNames, false);
  labels = trLabels.data();
  float pad = ImGui::GetStyle().FramePadding.x;
  float w = segWidth;
  if (w <= 0)
    for (int i = 0; i < count; ++i) w = std::max(w, ImGui::CalcTextSize(labels[i]).x + pad * 2);
  // Equal parts wider than the room: each part as wide as its own words (a long one no longer widens the others).
  if (fitWords && own.empty() && total <= 0 && segWidth <= 0 && w * static_cast<float>(count) + 4 > ImGui::GetContentRegionAvail().x)
    for (int i = 0; i < count; ++i) own.push_back(std::ceil(ImGui::CalcTextSize(labels[i]).x + pad * 2));
  if (total > 4 && count > 0) w = (total - 4) / static_cast<float>(count);
  const float segPx = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);
  // where segment i starts, from the first one's left edge (i == count: their whole width)
  auto segX = [&](int i) {
    if (!own.empty()) return std::accumulate(own.begin(), own.begin() + i, 0.0f);
    return total > 0 ? std::round(w * static_cast<float>(i) * segPx) / segPx : w * i;
  };
  const float all = segX(count);
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const int segVtx0 = dl->VtxBuffer.Size, segIdx0 = dl->IdxBuffer.Size;  // K-492: what the strip and its faces draw, for the labels
  const unsigned segVcur0 = dl->_VtxCurrentIdx;
  // K-112b checkpoint 29: under flat faces (the Tracks layout) a segmented control is one dark capsule with
  // the chosen segment filled in the selection colour, as 087, 128, 174 and 173 draw every one of them.
  const bool flat = look::flatFaces() && !tabs;
  // K-628: the strip and its lit cell have the layout's own corners: square where its buttons are (the Tracker layout's windows, its own views).
  const bool squareCorners = look::current() == look::Dir::Tracker || std::min(theme::radius(), ImGui::GetStyle().FrameRounding) <= 0.0f;
  const float stripR = squareCorners ? 0.0f : theme::radius(), cellR = squareCorners ? 0.0f : std::max(1.0f, theme::radius() - 1);
  if (tabs) {
    dl->AddRectFilled(p, ImVec2(p.x + all + 4, p.y + height), P.field, 0.0f);
    dl->AddRect(p, ImVec2(p.x + all + 4, p.y + height), ImGui::GetColorU32(ImGuiCol_Border), 0.0f);
  } else if (joined) face::track(dl, p, ImVec2(p.x + all + 4, p.y + height), 4.0f);
  else if (flat) dl->AddRectFilled(p, ImVec2(p.x + all + 4, p.y + height), theme::mix(P.surface900, P.ink, 0.25f), squareCorners ? 0.0f : theme::radius() + 1);  // checkpoint 30: a step below any pane, so it reads on the mixer too
  else if (look::current() != look::Dir::Tracker) {  // K-628: the flat track of the plugins' joined switches
    face::hairBox(dl, p, ImVec2(p.x + all + 4, p.y + height), theme::trackFill(P), theme::trackEdge(P), stripR);
  }
  else if (look::styled()) {
    look::hookInset(dl, p, ImVec2(p.x + all + 4, p.y + height), stripR, P.field);  // J-129 control style
    // K-479 P5c: on a light page the inset's shadow marks only its top; a hairline all round, as the classic strip
    // (below) and K-457's light faces have, so the strip's bottom edge shows.
    if (P.high || (!P.dark && controlStyle() != ControlStyle::Tracker)) dl->AddRect(p, ImVec2(p.x + all + 4, p.y + height), P.line, stripR);
  }
  else {
    dl->AddRectFilled(p, ImVec2(p.x + all + 4, p.y + height), P.field, stripR);
    if (!P.dark || P.high) dl->AddRect(p, ImVec2(p.x + all + 4, p.y + height), P.line, stripR);
  }
  // K-544 batch 4: every branch above paints the strip as one track; note it, so its segments read as one control
  gl::audit::track(p, ImVec2(p.x + all + 4, p.y + height));
  // The faces stand 2 px inside the strip, and less where that would cut the letters (low strips, as the Tracker
  // layout's): the letters' line stays inside the face and their ink inside its 1 px edge. The strip keeps its height; the letters move,
  // by 1 px at most, only where even a face of the strip's full height would cut them. Where 2 px hold them, nothing changes.
  float inset = 2.0f, textDy = 0, drawIn = 2.0f;
  if (!tabs) {
    ImFontBaked* baked = ImGui::GetFontBaked();
    float ink0 = 1e9f, ink1 = -1e9f;
    for (int i = 0; i < count; ++i)
      for (const char *c = labels[i], *end = ImGui::FindRenderedTextEnd(c); c < end;) {
        unsigned int ch = 0;
        c += ImTextCharFromUtf8(&ch, c, end);
        if (const ImFontGlyph* g = ch ? baked->FindGlyph(static_cast<ImWchar>(ch)) : nullptr; g && g->Visible) ink0 = std::min(ink0, g->Y0), ink1 = std::max(ink1, g->Y1);
      }
    const float line = ImGui::GetTextLineHeight();
    const float top = (layoutui::styled() ? theme::textTop(ImGui::GetFont(), ImGui::GetFontSize(), p.y, height) : std::round(p.y + (height - line) * 0.5f)) - p.y;
    auto holds = [&](float in, float dy) {
      return top + dy >= in && top + dy + line <= height - in && top + dy + ink0 >= in + 0.5f && top + dy + ink1 <= height - in - 0.5f;
    };
    if (ink1 > ink0 && !holds(inset, 0)) {
      inset = 0.0f;
      if (holds(1, 0)) inset = 1.0f;
      else if (holds(0, 0)) inset = 0.0f;  // the face as high as the strip: the letters stay on the line of the texts beside it
      else if (holds(1, -1)) inset = 1.0f, textDy = -1;
      else if (holds(1, 1)) inset = 1.0f, textDy = 1;
    }
    // K-628: a lit cell keeps one distance to the strip on all four sides, in a low strip too: 1 px where the letters' ink
    // stays inside it (the strip's own edge is seen all round), else none. (What is clicked is the cell with `inset`.)
    drawIn = inset >= 1.0f || (ink1 > ink0 && top + textDy + ink0 >= 1.0f && top + textDy + ink1 <= height - 1.0f) ? std::max(1.0f, inset) : inset;
  }
  const float faceH = height - inset * 2;
  bool changed = false;
  for (int i = 0; i < count; ++i) {
    ImGui::PushID(i);
    ImVec2 q(p.x + 2 + segX(i), p.y + inset);
    const float segW = !own.empty() ? own[static_cast<size_t>(i)] : total > 0 ? segX(i + 1) - segX(i) : w;
    ImGui::SetCursorScreenPos(q);
    const bool segHit = ImGui::InvisibleButton("##seg", ImVec2(segW, faceH));
    if (ownNames) gsf::live::autoItem(english[i]);
    else if (segNames.empty()) gsf::live::autoItem(id, {}, "#option:" + std::to_string(i));  /* K-482 H1: layout[#option:1] */ else gsf::live::item(((segNames.back() == ']' ? segNames + "/option" : segNames) + "[#option:" + std::to_string(i) + "]").c_str(), segPid);  // GSF: params/x[#option:k] when the caller named the parameter
    gsf::live::typeLast(gsf::types::kChoiceSegmented);  // H7
    if (a11ytree::collecting()) {  // K-475 A6: the option's text; the chosen one is selected
      a11ytree::node(a11y::Role::Radio, a11y::labelText(labels[i]));
      if (*index == i) a11ytree::states(a11y::state::Selected);
    }
    if (segHit && *index != i) {
      *index = i;
      changed = true;
    }
    bool hov = ImGui::IsItemHovered();
    bool on = *index == i;
    const ImVec2 f0(i == 0 ? p.x + drawIn : q.x, p.y + drawIn), f1(i == count - 1 ? p.x + all + 4 - drawIn : q.x + segW, p.y + height - drawIn);  // the drawn cell
    const ImU32 onBg = theme::mix(P.dark ? P.surface700 : P.surface800, P.hot, 0.14f);
    ImU32 joinedInk = 0;
    if (tabs) {
      // Each tab fills its share edge to edge inside the strip's outline; a line between tabs.
      const float l = p.x + 1 + (i == 0 ? 0.0f : 2.0f + segX(i)), r = i == count - 1 ? p.x + all + 3 : p.x + 2 + segX(i + 1);
      if (on) dl->AddRectFilled(ImVec2(l, p.y + 1), ImVec2(r, p.y + height - 1), P.surface700, 0.0f);
      else if (hov) dl->AddRectFilled(ImVec2(l, p.y + 1), ImVec2(r, p.y + height - 1), theme::mix(P.field, P.surface700, 0.5f), 0.0f);
      if (i > 0) dl->AddLine(ImVec2(l - 0.5f, p.y + 1), ImVec2(l - 0.5f, p.y + height - 1), ImGui::GetColorU32(ImGuiCol_Border));
    } else if (joined) {  // K-542 (user 12-22): the shared segment face, 2 px between neighbours
      joinedInk = face::segment(dl, ImVec2(q.x + (i > 0 ? 1.0f : 0.0f), q.y), ImVec2(q.x + segW - (i + 1 < count ? 1.0f : 0.0f), q.y + faceH), 3.0f, on, hov,
                                ImGui::IsItemActive(), false, 0, "ui::Segmented joined").text;
    } else if (flat) {
      if (on) dl->AddRectFilled(f0, f1, theme::rgb(0x2F7EDB), cellR);
      else if (hov) dl->AddRectFilled(f0, f1, theme::withAlpha(P.surface600, 0.6f), cellR);
    } else if (look::current() != look::Dir::Tracker) {  // K-628: the shared segment face
      const theme::FaceLook f = theme::segmentLook(P, on, hov, ImGui::IsItemActive());
      face::segmentFace(dl, f0, f1, f, cellR);
    } else if (look::styled()) {
      if (on || hov) look::hookFace(dl, f0, f1, cellR, on ? look::On : look::Hover, P.hot, false);
    } else if (on)
      dl->AddRectFilled(f0, f1, onBg, cellR);
    else if (hov)
      dl->AddRectFilled(f0, f1, P.surface700, cellR);
    ImVec2 ts = ImGui::CalcTextSize(labels[i], nullptr, true);
    // K-491: the chosen segment's lit label reads at AA on its face whatever lit colour the theme has (a dark red one stayed dark).
    // K-492: and on the strip under it (a layout style draws its own lit face over it)
    const ImU32 onFg = tabs ? P.text : flat ? theme::contrastText(theme::rgb(0x2F7EDB)) : theme::readableOnEach(P.hot, {onBg, P.field, P.surface700, P.surface600, theme::mix(P.surface600, P.hot, 0.2f)});  // light text on the layout's selection blue (its strips and power buttons)
    ImU32 segFg = joinedInk ? joinedInk : on ? onFg : hov ? P.text : P.textDim;
    if (look::current() != look::Dir::Tracker && !joined && !tabs && !flat) {  // K-628: the family's own words
      segFg = theme::segmentLook(P, on, hov, ImGui::IsItemActive()).text;
    }
    if (!joinedInk) {  // K-492: at AA on what was drawn under it (a layout style's own inset and faces)
      const ImU32 base = ImGui::GetColorU32(ImGuiCol_WindowBg) | IM_COL32_A_MASK;
      const float cx = q.x + segW * 0.5f, hh = faceH;
      segFg = theme::readableOnEach(segFg, {drawnAtRaw(dl, segVtx0, segIdx0, segVcur0, ImVec2(cx, q.y + hh * 0.5f), base),
                                            drawnAtRaw(dl, segVtx0, segIdx0, segVcur0, ImVec2(cx, q.y + hh * 0.3f), base),
                                            drawnAtRaw(dl, segVtx0, segIdx0, segVcur0, ImVec2(cx, q.y + hh * 0.7f), base)});
    }
    if (ts.x > segW - 6) {  // J-55: a longer translation is fitted to its segment (full text on hover)
      const std::string shown(labels[i], ImGui::FindRenderedTextEnd(labels[i]));
      theme::textEllipsis(dl, ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(std::round(q.x + 3), std::round(q.y + (faceH - ts.y) * 0.5f) + textDy),
                          segW - 6, segFg, shown.c_str());
      if (!(hints && hints[i])) Tooltip(shown.c_str());
    } else if (layoutui::styled()) {  // K-112: a layout style centres by the font's ink and capital height
      const std::string shown(labels[i], ImGui::FindRenderedTextEnd(labels[i]));
      theme::centreText(dl, ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(q.x, q.y + textDy), ImVec2(q.x + segW, q.y + faceH + textDy), segFg, shown.c_str());
    } else {
      dl->AddText(ImVec2(std::round(q.x + (segW - ts.x) * 0.5f), std::round(q.y + (faceH - ts.y) * 0.5f) + textDy),
                  segFg, labels[i], ImGui::FindRenderedTextEnd(labels[i]));
    }
    if (hints && hints[i]) {
      Hint(hints[i]);
      Tooltip(hints[i]);
    }
    ImGui::PopID();
  }
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(all + 4, height));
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
  a11ykeys::noteFace(c, radius);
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
namespace {
KnobKind gNextKnobKind = KnobKind::Style;  // K-626
const char* gNextKnobIcon = nullptr;
theme::KnobSeat gNextKnobSeat;
bool gDevFlatKnobs = false;
KnobWords gNextKnobWords;
}
void SetNextKnobKind(KnobKind kind, const char* icon, const theme::KnobSeat& seat) { gNextKnobKind = kind, gNextKnobIcon = icon, gNextKnobSeat = seat; }
void devFlatKnobs(bool on) { gDevFlatKnobs = on; }
void SetNextKnobWords(const KnobWords& words) { gNextKnobWords = words; }
std::string knobWordsText(const KnobWords& words, const std::string& name, const std::string& value) {
  return name + ": " + value + (words.line ? std::string("\n") + tr(words.line) : std::string());
}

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
  radius = KnobRadius(radius);  // GitHub #91: never under the app's minimum
  const double explicitStep = d.kind == ParamKind::Choice ? 0.0 : gNextKnobStep;
  gNextKnobStep = 0;
  const bool autoSemi = explicitStep <= 0.0 && isSemitonePitchParam(d);  // K-411: coarse semitone pitch snaps by default
  const KnobFaceFn face = gNextKnobFace;  // K-112D
  gNextKnobFace = nullptr;
  KnobKind kind = std::exchange(gNextKnobKind, KnobKind::Style);  // K-626
  if (gDevFlatKnobs && kind == KnobKind::Style) kind = KnobKind::Flat;
  const char* const icon = std::exchange(gNextKnobIcon, nullptr);
  const theme::KnobSeat seat = std::exchange(gNextKnobSeat, theme::KnobSeat{});
  const KnobWords words = std::exchange(gNextKnobWords, KnobWords{});
  const std::string shownName = words.name ? std::string(tr(words.name)) : d.name;
  auto shownText = [&](double v) { return words.value ? words.value(v) : d.format(v); };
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
  gsf::live::autoItem(id);  // K-482 H1
  gsf::live::typeLast(step > 0 || d.kind == ParamKind::Choice ? gsf::types::kKnobStepped : bipolar ? gsf::types::kKnobBipolar : gsf::types::kKnobUnipolar);  // H7
  bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const double pressed = ValueAtPress(*value);
  const WheelGate wg = wheelGate(true, true);  // J-83 (Shift: the fine step)
  bool changed = false;
  const ImGuiID item = ImGui::GetItemID();
  const double n = d.toNormalized(*value);
  KnobDragPos(n);  // K-148: the drag runs on its own position (see above)
  a11ykeys::noteKnob(item);  // K-475 A4
  if (a11ytree::collecting()) {  // K-475 A6: the parameter's name, its value as shown and its range
    a11ytree::node(a11y::Role::Slider, label && *label ? std::string(label) : std::string(i18n::trParam(d.name)), d.format(*value));
    // (the step a screen reader takes: its own, else what the arrow keys move, 1/100 of the range)
    a11ytree::range(d.min, d.max, step > 0 ? step : (d.max - d.min) / 100.0, *value);
    a11ytree::adjustable();  // K-475 A7b: a screen reader's steps and values (below)
  }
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
  {  // K-475 A4: by keys while control focus is on this knob (fine, Shift coarse, Page, Home/End, Delete resets)
    const double range = d.max > d.min ? d.max - d.min : 1.0;
    const double fine = d.kind == ParamKind::Choice ? 1.0 / range : step > 0 ? step / range : 0.01;
    double nn = n;
    bool commit = false;
    if (a11ykeys::stepKeys(item, d.toNormalized(*value), fine, d.toNormalized(d.def), &nn, &commit)) {
      double v = onStep(d.fromNormalized(nn));
      if (d.kind == ParamKind::Choice) v = d.clamp(std::round(v));
      if (v != *value) {
        *value = v;
        changed = true;
        KnobDragSet(d.toNormalized(v));
        NoteHeldEdit(item);
      }
    }
    if (commit && released) *released = true;  // the keys are up: one undo step
    if (a11ykeys::controlFocus() && GImGui->NavId == item && ImGui::IsKeyPressed(ImGuiKey_Enter, ImGuiInputFlags_None, item)) ImGui::OpenPopup("##type");
  }
  if (const a11ykeys::RemoteRequest rq = a11ykeys::takeRemote(item); rq.kind != a11ykeys::Remote::None) {
    // K-475 A7b: a screen reader's step or value, as a key step (one undo step each)
    const double range = d.max > d.min ? d.max - d.min : 1.0;
    const double fine = d.kind == ParamKind::Choice ? 1.0 / range : step > 0 ? step / range : 0.01;
    const double nn = rq.kind == a11ykeys::Remote::SetValue
                          ? d.toNormalized(d.clamp(rq.value))
                          : a11y::stepValue(n, rq.kind == a11ykeys::Remote::Increment ? a11y::StepKey::Up : a11y::StepKey::Down, fine, false,
                                            d.toNormalized(d.def));
    double v = rq.kind == a11ykeys::Remote::SetValue ? d.clamp(rq.value) : onStep(d.fromNormalized(nn));
    if (d.kind == ParamKind::Choice) v = d.clamp(std::round(v));
    if (v != *value) {
      *value = v;
      changed = true;
      KnobDragSet(d.toNormalized(v));
      NoteHeldEdit(item);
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
  // K-535: Ctrl+click (Cmd+click on macOS) puts it back on its default, as the plugin controls and the hint say:
  // a press and release that did not drag. A Ctrl+drag still drags (a semitone knob's free tuning).
  if (ImGui::IsItemDeactivated() && (io.KeyCtrl || io.KeySuper) && !io.KeyAlt && io.MouseDragMaxDistanceSqr[0] < 9.0f) {
    *value = d.def;
    KnobDragSet(d.toNormalized(d.def));
    changed = true;
    gKnobWasReset = true;
    if (released) *released = true;
  }
  if (released && ImGui::IsItemDeactivated()) *released = true;

  // Draw: track arc 270°, value arc, pointer dot.
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 c(p.x + w * 0.5f, p.y + radius);
  if (face) {
    face(dl, c, radius, static_cast<float>(d.toNormalized(*value)), bipolar, hov, act);
  } else if (kind != KnobKind::Style) {
    DrawKnobKind(dl, c, radius, static_cast<float>(d.toNormalized(*value)), kind, bipolar, hov, act, icon, seat);
    a11ykeys::noteFlatKnob(item, c, radius, static_cast<float>(d.toNormalized(*value)), icon, seat);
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
  if (knobParam.owner != kNoId) lfoui::knobOverlay(app(), knobParam, c, radius, act, face || kind == KnobKind::Style ? 0.0f : knobface::geo(radius * 2).ring);
  if (label) {
    ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(labelFs, 1e9f, 0, label);
    dl->AddText(ImGui::GetFont(), labelFs, ImVec2(std::round(c.x - ts.x * 0.5f), p.y + radius * 2.0f + 2.0f), P.textDim, label);
  }
  std::string txt = shownName + ": " + shownText(*value);
  if (hov || act) app().setHint(txt + "   (" + ParamControlHint() + ")" + (wg.hint ? std::string("   ") + wheelHintText() : ""));
  if (act) {
    const std::string tip = words.name ? knobWordsText(words, shownName, shownText(*value)) : d.format(*value);
    ImGui::SetTooltip("%s", tip.c_str());
    gsf::live::noteTooltip(tip.c_str());  // (dev: the `tooltip` command)
  }
  if (wg.hint) Tooltip("Drag to change, Ctrl+wheel to fine-tune");  // J-83: the wheel scrolls the pane here

  // J-136: right-click menu with the reset first, then type, then the
  // caller's items; Alt+click types directly.
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##kmenu"), helpcard::noteMenuOwner(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());  // K-482 H5
  // K-247: on a knob an LFO moves, Alt-drag sets the LFO's amount; an Alt-click (no drag) still types.
  const bool altClick = lfoAlt ? (ImGui::IsItemDeactivated() && io.KeyAlt && io.MouseDragMaxDistanceSqr[0] < 9.0f)
                               : (ImGui::IsItemClicked(ImGuiMouseButton_Left) && io.KeyAlt);
  if (altClick) ImGui::OpenPopup("##type");
  bool wantType = false;
  if (ImGui::BeginPopup("##kmenu")) {
    ImGui::TextDisabled("%s", shownName.c_str());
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
    helpcard::menuRow(d.name.c_str());  // K-482 H5: last, "Help: <name>   F1"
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
  }
  return false;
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
  radius = KnobRadius(radius);  // GitHub #91 (the markers below use the drawn size)
  App& a = app();
  auto d = describeParam(a.doc.song(), pid);
  auto v = getParam(a.doc.song(), pid);
  if (!d || !v) {
    ImGui::Dummy(ImVec2(radius * 2, radius * 2));
    gNextKnobFace = nullptr;  // K-112D: never carried to another knob
    SetNextKnobKind(KnobKind::Style), SetNextKnobWords({});  // K-626: nor these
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
  gsf::live::autoItem(id, pid);  // K-482 H1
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
namespace {
const float* gFaderTicks = nullptr;
int gFaderTickCount = 0;
}  // namespace
static FaderFace gNextHFader = nullptr;  // c080: the next fader lies horizontally, drawn by this
void SetNextFaderHorizontal(FaderFace face) { gNextHFader = face; }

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
  gsf::live::autoItem(id, pid);  // K-482 H1: the window may name it (GsfLive.h)
  gsf::live::typeLast(hface ? gsf::types::kSlider : gsf::types::kFaderVolume);  // H7: a horizontal one is a slider
  bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const ImGuiID fid = ImGui::GetItemID();
  a11ykeys::noteKnob(fid);  // K-475 A4
  if (a11ytree::collecting()) {  // K-475 A6
    a11ytree::node(a11y::Role::Slider, i18n::trParam(d->name), d->format(*v));
    a11ytree::range(d->min, d->max, (d->max - d->min) / 100.0, *v);  // (the arrow keys' step: 1/100 of the range)
    a11ytree::adjustable();  // K-475 A7b
  }
  lfoui::controlOverlay(a, pid, p, ImVec2(p.x + size.x, p.y + size.y), act);  // K-476: the modulation ring and drop target
  // K-446: the value it shows (automation playing, a link, an LFO): a grab starts from there.
  double shownNow = *v;
  if (double live = 0; ShowsLiveValue(fid) && liveMixerValue(a, pid, live)) shownNow = d->clamp(live);
  devKnobRecord("fader", id, *d, shownNow, p, ImVec2(p.x + size.x, p.y + size.y), 0, pid);  // K-148 / K-446: the value drawn
  const double pressed = ValueAtPress(shownNow);
  const WheelGate wg = wheelGate();  // J-83: the thin mixer scrolls under the pointer
  ImGuiIO& io = ImGui::GetIO();
  double n = d->toNormalized(shownNow);
  bool changed = false;
  float capH = 18.0f, travel = hface ? std::max(1.0f, size.x - 12.0f) : size.y - capH;
  const float dragDelta = hface ? io.MouseDelta.x : -io.MouseDelta.y;
  KnobDragPos(n);  // K-148: the shared drag path
  if (act && wg.dragOk && dragDelta != 0) {
    const double nn = KnobDragMove(dragDelta / travel * (io.KeyShift ? 0.15 : 1.0));
    a.doc.setParam(pid, d->fromNormalized(nn), true);
    changed = true;
    NoteHeldEdit(fid);
  }
  if (wg.scale > 0 && io.MouseWheel != 0 && !act) {
    a.doc.setParam(pid, d->fromNormalized(std::clamp(n + io.MouseWheel * 0.02 * wg.scale, 0.0, 1.0)), true);
    a.doc.endGesture();
  }
  {  // K-475 A4: by keys while control focus is on this fader (held keys merge into one undo step)
    double nn = n;
    bool commit = false;
    if (a11ykeys::stepKeys(fid, n, 0.01, d->toNormalized(d->def), &nn, &commit)) {
      a.doc.setParam(pid, d->fromNormalized(nn), true);
      KnobDragSet(nn);
      changed = true;
    }
    if (commit) a.doc.endGesture();
  }
  if (const a11ykeys::RemoteRequest rq = a11ykeys::takeRemote(fid); rq.kind != a11ykeys::Remote::None) {
    // K-475 A7b: a screen reader's step or value, as a key step (one undo step each)
    const double nn = rq.kind == a11ykeys::Remote::SetValue
                          ? d->toNormalized(d->clamp(rq.value))
                          : a11y::stepValue(n, rq.kind == a11ykeys::Remote::Increment ? a11y::StepKey::Up : a11y::StepKey::Down, 0.01, false,
                                            d->toNormalized(d->def));
    a.doc.setParam(pid, rq.kind == a11ykeys::Remote::SetValue ? d->clamp(rq.value) : d->fromNormalized(nn), true);
    KnobDragSet(nn);
    changed = true;
    a.doc.endGesture();
  }
  // K-535: Ctrl+click (Cmd+click on macOS) without a drag resets it (the selected tracks too, as a double-click does).
  if (ImGui::IsItemDeactivated() && (io.KeyCtrl || io.KeySuper) && !io.KeyAlt && io.MouseDragMaxDistanceSqr[0] < 9.0f) {
    a.doc.endGesture();
    if (!mixerResetSelected(a, pid)) a.doc.setParam(pid, d->def, false);
    a.doc.endGesture();
    KnobDragSet(d->toNormalized(d->def));
    changed = true;
  }
  {  // J-136: double-click resets, or types when already the default
    double cv = *v;
    if (ParamDoubleClickReset(pid, *d, cv, pressed)) changed = true, KnobDragSet(d->toNormalized(cv));
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  bool wantType = false;
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) helpcard::noteMenuOwner(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());  // K-482 H5
  if (ImGui::BeginPopupContextItem("##fadermenu")) {  // reset, type, values, controller links
    ImGui::TextDisabled("%s", d->name.c_str());
    ImGui::Separator();
    double cv = getParam(a.doc.song(), pid).value_or(d->def);
    if (ParamResetMenuItem(pid, *d, cv)) changed = true;
    if (ImGui::MenuItem(i18n::tr("Type a value..."))) wantType = true;
    ImGui::Separator();
    knobContextMenu(a, pid);
    helpcard::menuRow(d->name.c_str());  // K-482 H5
    ImGui::EndPopup();
  }
  if (wantType) ImGui::OpenPopup("##type");
  ParamTypePopup(pid, *d);
  double shown = *getParam(a.doc.song(), pid);
  if (double live = 0; ShowsLiveValue(fid) && liveMixerValue(a, pid, live)) shown = live;  // automation playing
  if (hface) hface(ImGui::GetWindowDrawList(), p, size, static_cast<float>(d->toNormalized(shown)), static_cast<float>(d->toNormalized(d->def)), hov, act);
  else DrawFader(ImGui::GetWindowDrawList(), p, size, static_cast<float>(d->toNormalized(shown)), static_cast<float>(d->toNormalized(d->def)), hov, act);
  if (ImU32 fc = 0; const float fl = collabui::hasFlash(a) ? collabui::flash(a, collabchat::paramFlashKey(pid), &fc) : 0.0f) {
    ImDrawList* fdl = ImGui::GetWindowDrawList();
    fdl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), theme::withAlpha(fc, 0.20f * fl), theme::radiusSm());
    fdl->AddRect(ImVec2(p.x - 1.5f, p.y - 1.5f), ImVec2(p.x + size.x + 1.5f, p.y + size.y + 1.5f), theme::withAlpha(fc, 0.95f * fl), theme::radiusSm(), 0, 2.2f);
  }
  if (automationOverridden(pid)) OverrideMark(ImGui::GetWindowDrawList(), ImVec2(p.x + 4.0f, p.y + 4.0f));  // N59-01
  if (hov || act) {
    auto valueText = [&](double v) { return d->format(v); };
    std::string txt = d->name + ": " + valueText(*getParam(a.doc.song(), pid)) + "   (" + ParamControlHint() + ")";
    if (wg.hint) txt += std::string("   ") + wheelHintText();
    if (gShiftSideways && !gPaneScrolls) txt += std::string("   ") + i18n::tr("Shift+wheel: scroll sideways (over a knob: the fine step)");  // K-848
    app().setHint(txt);
    if (act) ImGui::SetTooltip("%s", valueText(*getParam(a.doc.song(), pid)).c_str());  // R06-11: none on a refused drag
  }
  if (wg.hint) Tooltip("Drag to change, Ctrl+wheel to fine-tune");  // J-83 (delayed, after the hover settles)
  ImGui::PopID();
  return changed;
}

std::string meterName(const std::string& track) { return keycaps::fill(i18n::N_("Level of %s"), {track}); }

void Meter(ImGuiID key, float peakL, float peakR, ImVec2 size, bool vertical, const std::string& spoken) {
  // J-143: the shared ballistics (instant attack, dB release by elapsed time, per-channel hold).
  static std::map<ImGuiID, LevelMeter> states;
  LevelMeter& s = states[key];
  s.update(peakL, peakR, ImGui::GetIO().DeltaTime);
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::Dummy(size);
  DrawMeter(ImGui::GetWindowDrawList(), p, size, s.level(0), s.level(1), s.hold(0), s.hold(1), vertical);
  if (!spoken.empty() && a11ytree::collecting())  // K-475: the mixer's strip meters say theirs in stripMeter
    a11ytree::nodeAt(key, p, ImVec2(p.x + size.x, p.y + size.y), a11y::Role::Progress, spoken, s.hold(0) > 1.0f || s.hold(1) > 1.0f ? i18n::tr("over 0 dB") : "");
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
  // K-475 A2: an over is a shape too (the hold line alone turned red): the clip mark every style draws.
  if (holdL > 1.0f || holdR > 1.0f) look::clipMark(dl, p, ImVec2(p.x + size.x, p.y + size.y), vertical, P.danger);
}

bool OptionsAsMenus() { return look::flatFaces(); }

bool OptionRow(const char* id, const char* const* labels, int count, int* index, float menuW, const char* const* hints) {
  bool changed = false;
  ImGui::PushID(id);
  if (OptionsAsMenus()) {
    gNextSegOwnNames = false;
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
  } else {  // K-628: one choice, one joined switch, each part as wide as its word
    std::vector<float> widths;
    for (int i = 0; i < count; ++i) widths.push_back(std::max(36.0f, std::ceil(ImGui::CalcTextSize(tr(labels[i])).x) + 2 * ImGui::GetStyle().FramePadding.x + 4));
    SetNextSegmentedWidths(widths.data(), count);
    int now = *index;
    if (Segmented(id, labels, count, &now, 0, 0, hints) && now != *index) *index = now, changed = true;
  }
  ImGui::PopID();
  return changed;
}

namespace {
bool gComboButtonBaseline = false;  // K-544: the next BeginCombo's value on a button label's baseline
}
void SetNextComboButtonBaseline() { gComboButtonBaseline = true; }
namespace combofit {
namespace {
struct Seen {
  float width = 0, need = 0;  // the tightest fit seen (need - width largest)
  std::string text;
};
std::map<std::string, Seen>& seen() {
  static std::map<std::string, Seen> m;
  return m;
}
}  // namespace
void note(const char* id, float width, float need, const char* text) {
  const ImGuiWindow* w = ImGui::GetCurrentWindowRead();
  // (a window's hidden first frames lay out before it has its size: nothing is drawn there)
  if (!w || w->Hidden || w->HiddenFramesCanSkipItems > 0 || w->HiddenFramesCannotSkipItems > 0 || w->SkipItems) return;
  std::string key = std::string(stableWindowName(w->RootWindow ? w->RootWindow->Name : w->Name)) + " | " + (id ? id : "");
  auto it = seen().find(key);
  if (it == seen().end()) seen()[key] = Seen{width, need, text ? text : ""};
  else if (need - width > it->second.need - it->second.width) it->second = Seen{width, need, text ? text : ""};
}
bool misses(const Seen& m) { return m.need > m.width + 0.5f; }
std::string report(bool all) {
  std::string out;
  char b[64];
  for (const auto& [k, m] : seen()) {
    if (!all && !misses(m)) continue;
    std::snprintf(b, sizeof b, " | %.0f %.0f | ", static_cast<double>(m.width), static_cast<double>(m.need));
    out += k + b + m.text + (misses(m) ? " | MISS\n" : " | ok\n");
  }
  return out;
}
void clear() { seen().clear(); }
bool gButtons = false;
void watchButtons() {
  gButtons = true;
  theme::watchCutTexts([](const char* text, float width, float need) { note((std::string("cut ") + text).c_str(), width, need, text); });
}
void button(const char* text, float width) {
  if (!gButtons || width <= 0 || !text || text[0] == '\x1b') return;
  const std::string shown(text, ImGui::FindRenderedTextEnd(text));
  note(("button " + shown).c_str(), width, std::ceil(ImGui::CalcTextSize(shown.c_str()).x) + 6, shown.c_str());
}
}  // namespace combofit

namespace {
float comboNeed(const char* text, bool arrow) {
  return ImGui::CalcTextSize(text ? text : "").x + 2.0f * ImGui::GetStyle().FramePadding.x + (arrow ? ImGui::GetFrameHeight() : 0.0f);
}
}  // namespace

bool FitCombo(const char* label, int* current, const char* const* items, int count, int popupMaxItems) {
  const float w = ImGui::CalcItemWidth();  // (the width the combo is drawn at: SetNextItemWidth or the item width)
  float need = 0;
  const char* widest = "";
  for (int i = 0; i < count; ++i)
    if (items[i] && comboNeed(items[i], true) > need) need = comboNeed(items[i], true), widest = items[i];
  combofit::note(label, w, need, widest);
  return ImGui::Combo(label, current, items, count, popupMaxItems);
}

bool FitBeginCombo(const char* label, const char* preview, int flags) {
  combofit::note(label, ImGui::CalcItemWidth(), comboNeed(preview, (flags & ImGuiComboFlags_NoArrowButton) == 0), preview);
  return ImGui::BeginCombo(label, preview, flags);
}

bool BeginCombo(const char* id, const char* preview, float width) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetCursorScreenPos();
  float h = ImGui::GetFrameHeight();
  ImGui::SetNextItemWidth(width);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(theme::kS2, ImGui::GetStyle().FramePadding.y));
  combofit::note(id, width > 0 ? width : ImGui::CalcItemWidth(), ImGui::CalcTextSize(preview ? preview : "").x + theme::kS2 * 2 + 14, preview);  // K-547 (the ellipsis would cut it)
  std::string pv = theme::fitText(preview, width - theme::kS2 * 2 - 14);
  const ImGuiID comboId = ImGui::GetID(id);
  // K-544: a list asked to (SetNextComboButtonBaseline: lists in a row of buttons) draws its value on a button
  // label's baseline in a layout style (TextButton: theme::centreText); ImGui puts it at the frame padding, 1 px off
  // a button beside it at some sizes (Tracker 200 %: Porta / Pressure)
  const bool ownText = gComboButtonBaseline && layoutui::styled();
  gComboButtonBaseline = false;
  const ImU32 textCol = ImGui::GetColorU32(ImGuiCol_Text);
  if (ownText) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 0));
  bool open = ImGui::BeginCombo(id, pv.c_str(), ImGuiComboFlags_NoArrowButton);
  if (ownText) {
    ImGui::PopStyleColor();
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + theme::kS2, theme::textTop(ImGui::GetFont(), ImGui::GetFontSize(), p.y, h)), textCol, pv.c_str());
  }
  gsf::live::autoItemAt(id, comboId, p, ImVec2(p.x + width, p.y + h));  // K-482 H1 (an open combo began its popup)
  gsf::live::typeLast(gsf::types::kChoiceDropdown, comboId);  // H7
  if (a11ytree::collecting()) a11ytree::nodeFor(comboId, a11y::Role::ComboBox, "", preview ? std::string(preview) : std::string());  // K-475 A6: its value
  ImGui::PopStyleVar();
  drawIcon(dl, Icon::ChevronDown, ImVec2(std::round(p.x + width - 12), std::round(p.y + h * 0.5f)), 10, pal().textDim);
  return open;
}

// ------------------------------------------------------------ layout ----

std::string windowTitle(const char* english) {
  // ImHashStr restarts at "###", so "Mixer" and "Mischpult###Mixer" share one id.
  if (std::strstr(english, "###")) return i18n::tr(english);  // a shown name of its own: "Pads###Live pads"
  // K-545b: a window named with a word of two senses shows its sense's text; the id stays the name.
  const char* shown = std::strcmp(english, "Notes") == 0 ? C_("text notes", "Notes") : english;
  return std::string(i18n::tr(shown)) + "###" + english;
}

const char* stableWindowName(const char* name) {
  if (!name) return "";
  const char* p = std::strstr(name, "###");
  return p ? p + 3 : name;
}

bool BeginDockWindow(const char* name, bool* open, ImVec2 firstSize) {
  ImGui::SetNextWindowSize(firstSize, ImGuiCond_FirstUseEver);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  // K-537: no panel folds to its title bar (Gridline offers no fold; a double-click on the title did it, kept in layout.ini)
  bool r = ImGui::Begin(windowTitle(name).c_str(), open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse);
  ImGui::PopStyleVar();
  gsf::live::pushWindow(name);  // K-482 H1: the window's path scope (EndDockWindow pops it)
  return r;
}

void EndDockWindow() {
  gsf::live::popWindow();
  ImGui::End();
}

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
  // Smooth audit (L8), K-534: a title or body wider than the room wraps at word breaks instead of one line cut
  // short; a narrow pane gives up some of its margin so that its widest word still fits (nothing is cut off
  // unless a single word is wider than the whole box).
  auto widthOf = [&](ImFont* f, float fs, const std::string& t) { return f->CalcTextSizeA(fs, 1e9f, 0, t.c_str()).x; };
  auto widestWord = [&](ImFont* f, float fs, const char* t) {
    float m = 0;
    const std::string s = t;
    size_t i = 0;
    while (i < s.size()) {
      const size_t j = std::min(s.find(' ', i), s.size());
      if (j > i) m = std::max(m, widthOf(f, fs, s.substr(i, j - i)));
      i = j + 1;
    }
    return m;
  };
  // (measured first in the order the one-line layout always measured them, whole body then whole title: the font
  // atlas bakes glyphs in first-use order, so a wide empty state draws pixel for pixel as before)
  if (body) widthOf(a.fontRegular, theme::kFontCaption, body);
  if (title) widthOf(a.fontBold, theme::kFontBody, title);
  if (title) maxW = std::max(maxW, std::min(widestWord(a.fontBold, theme::kFontBody, title), w - theme::kS3 * 2));
  if (body) maxW = std::max(maxW, std::min(widestWord(a.fontRegular, theme::kFontCaption, body), w - theme::kS3 * 2));
  auto wrap = [&](ImFont* f, float fs, const char* t) {
    std::vector<std::string> out;
    const std::string b = t;
    if (widthOf(f, fs, b) <= maxW) {
      out.push_back(b);
      return out;
    }
    std::string cur;
    size_t i = 0;
    while (i < b.size()) {
      size_t j = b.find(' ', i);
      if (j == std::string::npos) j = b.size();
      const std::string word = b.substr(i, j - i);
      const std::string next = cur.empty() ? word : cur + " " + word;
      if (!cur.empty() && widthOf(f, fs, next) > maxW) {
        out.push_back(cur);
        cur = word;
      } else {
        cur = next;
      }
      i = j + 1;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
  };
  std::vector<std::string> titleLines, bodyLines;
  if (title) titleLines = wrap(a.fontBold, theme::kFontBody, title);
  if (body) bodyLines = wrap(a.fontRegular, theme::kFontCaption, body);
  float titleH = static_cast<float>(titleLines.size()) * (theme::kFontBody + 2), bodyH = static_cast<float>(bodyLines.size()) * (theme::kFontCaption + 2);
  float total = (showMark ? mark + theme::kS4 : 0) + titleH + (body ? theme::kS1 + bodyH : 0);
  float y = std::round(mn.y + (h - total) * 0.5f);
  float cx = mn.x + w * 0.5f;
  if (showMark) {
    theme::drawMark(dl, ImVec2(std::round(cx - mark * 0.5f), y), mark, P.logo, P.surface900, 0.5f);
    y += mark + theme::kS4;
  }
  {  // text plate: keeps the message readable over editor grids (studio hint-panel look)
    float tw = 0;
    for (const std::string& l : titleLines) tw = std::max(tw, widthOf(a.fontBold, theme::kFontBody, l));
    for (const std::string& l : bodyLines) tw = std::max(tw, widthOf(a.fontRegular, theme::kFontCaption, l));
    tw = std::min(tw, maxW);
    const float th = titleH + (body ? theme::kS1 + bodyH : 0);
    if (tw > 0) {
      const ImVec2 q0(std::round(cx - tw * 0.5f - theme::kS3), y - theme::kS2), q1(std::round(cx + tw * 0.5f + theme::kS3), y + th + theme::kS2);
      dl->AddRectFilled(q0, q1, theme::withAlpha(theme::popupBg(P), 0.88f), theme::radiusLg());
      dl->AddRect(q0, q1, P.dark ? theme::withAlpha(P.ink, 0.35f) : P.line, theme::radiusLg());
    }
  }
  auto line = [&](ImFont* f, float fs, ImU32 col, const char* t) {
    ImVec2 ts = f->CalcTextSizeA(fs, 1e9f, 0, t);
    float tw = std::min(ts.x, maxW);
    theme::textEllipsis(dl, f, fs, ImVec2(std::round(cx - tw * 0.5f), y), maxW, col, t);
    y += fs + 2;
  };
  for (const std::string& l : titleLines) line(a.fontBold, theme::kFontBody, P.textDim, l.c_str());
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

bool BeginRowTable(const char* id, int columns, ImGuiTableFlags flags, ImVec2 size, float innerWidth) {
  return ImGui::BeginTable(id, columns, flags | ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX, size, innerWidth);
}

void EndSection() {
  if (gSections.empty()) return;
  std::unique_ptr<SectionFrame> f = std::move(gSections.back());
  gSections.pop_back();
  ImGuiWindow* w = ImGui::GetCurrentWindow();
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
  } else if (look::styled()) {
    look::hookSection(dl, f->start, mx, face);  // J-129 control style
    // K-544 (coordinator 12-18): the styled section (an inset well) drew its top and sides but no bottom line, so every
    // Settings box looked cut off; its bottom edge in the border's colour
    // K-538: from side line to side line (the inset well's sides run straight down to the bottom, so a line between
    // the rounded corners left a gap at each bottom corner)
    // (a filled row on whole screen pixels: AddLine adds half a pixel, so the line lay across two rows and stood out at the right)
    const float dpp = pixelgrid::frameScale(), yb = pixelgrid::edge(mx.y, dpp);
    dl->AddRectFilled(ImVec2(pixelgrid::edge(f->start.x, dpp), yb - pixelgrid::whole(1.0f, dpp)), ImVec2(pixelgrid::edge(mx.x, dpp), yb),
                      theme::withAlpha(IM_COL32_BLACK, P.dark ? 0.37f : 0.21f));  // (one row, as dark as the sides)
  } else {
    dl->AddRectFilled(f->start, mx, face, theme::radiusLg());
    dl->AddRect(f->start, mx, P.dark ? theme::withAlpha(P.ink, 0.45f) : P.line, theme::radiusLg());
    if (P.dark)  // lower lip catches the light: the box reads as recessed into the slate
      dl->AddLine(ImVec2(f->start.x + 3, mx.y), ImVec2(mx.x - 3, mx.y), theme::withAlpha(P.paper, 0.06f));
  }
  if (!f->heading && std::getenv("GRIDLINE_SECTION_GEO"))  // dev / tests: each boxed section's rect, in screen px
    std::fprintf(stderr, "sectiongeo %.1f %.1f %.1f %.1f clip %.1f %s\n", f->start.x, f->start.y, mx.x, mx.y, w->InnerClipRect.Max.y,
                 f->caption.c_str());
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

namespace {
int& lastTabStripRows() {
  static int rows = 1;
  return rows;
}
}  // namespace

bool TabStrip(const char* id, const char* const* labels, int count, int* index, const char* const* hints, bool underline) {
  const auto& P = pal();
  ImGui::PushID(id);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 q0 = ImGui::GetCursorScreenPos();
  // K-544 (K-358 follow-up): the tabs are one one-of-n control, so they touch (gap 0) and each row is noted as one track
  // (the strip's line under it frames them); 2 px apart read as separate buttons crowded together.
  const float tabH = 28.0f, full = std::max(1.0f, ImGui::GetContentRegionAvail().x), gap = 0.0f;
  // J-55: translated labels. When the tabs do not fit on one row (more pages, longer languages) the
  // side padding shrinks first; when they still do not fit, the tabs wrap onto more rows, each row
  // spread across the full width, so every name is shown whole (K-472: before, every tab was cut
  // short with an ellipsis). Only a single name wider than the whole strip is still cut.
  std::vector<const char*> tl(static_cast<size_t>(std::max(0, count)));
  std::vector<float> textW(tl.size());
  float textSum = 0;
  for (int i = 0; i < count; ++i) {
    tl[static_cast<size_t>(i)] = tr(labels[i]);
    textW[static_cast<size_t>(i)] = std::ceil(ImGui::CalcTextSize(tl[static_cast<size_t>(i)]).x);
    textSum += textW[static_cast<size_t>(i)];
  }
  const float gaps = gap * std::max(0, count - 1), padMin = theme::kS2;
  float padX = theme::kS4;
  if (count > 0 && textSum + gaps + 2 * padX * count > full) padX = std::max(padMin, std::floor((full - gaps - textSum) / (2.0f * count)));
  // Rows: as many tabs as fit at padX each (one row when they all do).
  std::vector<int> rowStart{0};
  {
    float w = 0;
    for (int i = 0; i < count; ++i) {
      const float tw = textW[static_cast<size_t>(i)] + 2 * padX;
      if (i > rowStart.back() && w + gap + tw > full) {
        rowStart.push_back(i);
        w = tw;
      } else {
        w += (i > rowStart.back() ? gap : 0.0f) + tw;
      }
    }
  }
  // Balanced rows (14 pages on two rows: 7 and 7, not 12 and 2), when each balanced row still fits.
  if (rowStart.size() > 1) {
    const int n = static_cast<int>(rowStart.size()), per = (count + n - 1) / n;
    std::vector<int> even;
    bool fits = true;
    for (int b = 0; b < count && fits; b += per) {
      even.push_back(b);
      float w = 0;
      for (int i = b; i < std::min(count, b + per); ++i) w += textW[static_cast<size_t>(i)] + 2 * padX + (i > b ? gap : 0.0f);
      fits = w <= full;
    }
    if (fits) rowStart = even;
  }
  const int rows = static_cast<int>(rowStart.size());
  rowStart.push_back(count);
  bool changed = false;
  float widest = 0;
  float y = q0.y;
  for (int r = 0; r < rows; ++r) {
    const int b = rowStart[static_cast<size_t>(r)], e = rowStart[static_cast<size_t>(r) + 1];
    float rowText = 0;
    for (int i = b; i < e; ++i) rowText += textW[static_cast<size_t>(i)];
    // A wrapped row fills the width (the extra shared out as padding); a single row keeps its size.
    float rowPad = padX;
    if (rows > 1 && e > b) rowPad = std::max(padX, std::floor((full - gap * (e - b - 1) - rowText) / (2.0f * (e - b))));
    // K-534: a tab alone on its row and wider than the strip gives up its padding (down to 2 px), then puts its
    // name on two lines (a taller row), so no name is cut.
    std::string twoLine[2];
    float rowH = tabH;
    if (e == b + 1 && textW[static_cast<size_t>(b)] + 2 * rowPad > full) {
      rowPad = std::max(2.0f, std::floor((full - textW[static_cast<size_t>(b)]) * 0.5f));
      if (textW[static_cast<size_t>(b)] + 2 * rowPad > full) {
        const std::string t = tl[static_cast<size_t>(b)];
        size_t best = std::string::npos;
        float bestW = FLT_MAX;
        for (size_t k = t.find(' '); k != std::string::npos; k = t.find(' ', k + 1)) {
          const float m = std::max(ImGui::CalcTextSize(t.substr(0, k).c_str()).x, ImGui::CalcTextSize(t.substr(k + 1).c_str()).x);
          if (m < bestW) bestW = m, best = k;
        }
        if (best != std::string::npos) {
          twoLine[0] = t.substr(0, best), twoLine[1] = t.substr(best + 1);
          rowH = tabH + ImGui::GetTextLineHeight();
        }
      }
    }
    float x = q0.x;
    for (int i = b; i < e; ++i) {
      const char* text = tl[static_cast<size_t>(i)];
      const float tw = std::min(full, std::round(textW[static_cast<size_t>(i)] + 2 * rowPad));
      const float shownW = twoLine[0].empty() ? tw - 2 * rowPad : full - 4;
      ImGui::SetCursorScreenPos(ImVec2(x, y));
      ImGui::PushID(i);
      const bool tabHit = ImGui::InvisibleButton("##tab", ImVec2(twoLine[0].empty() ? tw : full, rowH));
      gsf::live::autoItem("tab", {}, "#option:" + std::to_string(i));  // K-482 H1: …/tab[#option:k]
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Tab, a11y::labelText(text)), a11ytree::states(*index == i ? a11y::state::Selected : 0);  // K-475 A8b
      if (tabHit && *index != i) {
        *index = i;
        changed = true;
      }
      const bool hov = ImGui::IsItemHovered(), on = *index == i;
      if (hints && hints[i]) {
        Hint(hints[i]);
        Tooltip(hints[i]);
      } else if (shownW < textW[static_cast<size_t>(i)]) {
        Tooltip(labels[i]);
      }
      ImGui::PopID();
      const float faceW = twoLine[0].empty() ? tw : full;
      if (on || hov)
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + faceW, y + rowH), on ? theme::shownTab(P) : theme::mix(P.surface900, P.surface800, 0.5f), theme::radius(),
                          ImDrawFlags_RoundCornersTop);
      if (on && P.high) dl->AddRectFilled(ImVec2(x + 1, y), ImVec2(x + faceW - 1, y + 2), P.hot, 1.0f);
      const ImU32 col = on ? theme::shownTabInk(P) : hov ? P.text : P.textDim;
      if (twoLine[0].empty()) {
        theme::textEllipsis(dl, ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(std::round(x + rowPad), std::round(y + (tabH - ImGui::GetFontSize()) * 0.5f)),
                            shownW + 1, col, text);
      } else {  // two lines, each centred
        const float lh = ImGui::GetTextLineHeight();
        for (int l = 0; l < 2; ++l) {
          const float lw = ImGui::CalcTextSize(twoLine[l].c_str()).x;
          theme::textEllipsis(dl, ImGui::GetFont(), ImGui::GetFontSize(),
                              ImVec2(std::round(x + std::max(2.0f, (full - lw) * 0.5f)), std::round(y + (rowH - 2 * lh) * 0.5f + lh * static_cast<float>(l))),
                              full - 4 + 1, col, twoLine[l].c_str());
        }
      }
      x += faceW + gap;
    }
    widest = std::max(widest, x - gap - q0.x);
    if (e > b + 1) gl::audit::track(ImVec2(q0.x, y), ImVec2(x - gap, y + rowH));
    y += rowH;
    if (r + 1 < rows)  // a faint line between wrapped rows; the strip's own line is under the last
      dl->AddLine(ImVec2(q0.x, y), ImVec2(q0.x + full, y), P.dark ? theme::withAlpha(P.ink, 0.25f) : theme::withAlpha(P.lineStrong, 0.4f));
  }
  const float bottom = rows > 0 ? y : q0.y + tabH;
  if (underline) dl->AddLine(ImVec2(q0.x, bottom), ImVec2(q0.x + full, bottom), P.dark ? theme::withAlpha(P.ink, 0.5f) : P.lineStrong);
  ImGui::SetCursorScreenPos(ImVec2(q0.x, bottom));
  ImGui::Dummy(ImVec2(std::max(0.0f, std::min(full, widest)), theme::kS2));
  lastTabStripRows() = rows;
  ImGui::PopID();
  return changed;
}

int TabStripRows() { return lastTabStripRows(); }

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
  const float t = static_cast<float>(motion::clock(ImGui::GetTime())) * 6.0f, th = std::max(1.25f, r * 0.3f);
  const ImU32 ring = (col & ~IM_COL32_A_MASK) | (static_cast<ImU32>(((col >> IM_COL32_A_SHIFT) & 0xFF) * 0.28f) << IM_COL32_A_SHIFT);
  dl->AddCircle(c, r, ring, 16, th);
  dl->PathArcTo(c, r, t, t + 1.9f, 10);
  dl->PathStroke(col, ImDrawFlags_None, th);
}

ImU32 UnlitLampFill(ImU32 hue) {
  const auto& P = pal();
  return theme::mix(P.dark ? P.field : P.surface700, hue, 0.12f);
}
ImU32 LampRim() {
  const auto& P = pal();
  return P.dark ? theme::withAlpha(P.ink, 0.5f) : theme::withAlpha(P.lineStrong, 0.9f);
}

void Led(ImDrawList* dl, ImVec2 c, float r, bool on, float level) {
  if (look::styled()) return look::led(dl, c, r, on, on ? level : 0.0f);  // J-129 control style (an unlit lamp has no brightness)
  const auto& P = pal();
  // Studio LED (both themes): green lamp, brighter with activity; off = dark
  // (light theme: pale) lens with a thin rim.
  if (!on) {
    dl->AddCircleFilled(c, r, UnlitLampFill(P.led), 16);
    dl->AddCircle(c, r, LampRim(), 16, 1.0f);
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
              std::min(theme::radius(), (b.x - a.x) * 0.25f), kTh, 0);
}

namespace {
void stepPadFace(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on, bool alt, bool hovered, ImU32 tint, float vel);
}

void StepPad(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on, bool alt, bool hovered, ImU32 tint, float vel) {
  stepPadFace(dl, a, b, on, alt, hovered, tint, vel);
  if (pal().high) {  // K-475 A3: high contrast outlines every step (3:1 on its face), the lit ones strongest
    const float r = std::min(theme::radius(), (b.x - a.x) * 0.25f);
    dl->AddRect(a, b, on ? pal().lineStrong : pal().line, r, 0, 1.0f);
  }
}

namespace {
void stepPadFace(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on, bool alt, bool hovered, ImU32 tint, float vel) {
  if (look::styled()) return look::stepPad(dl, a, b, on, alt, vel, false, hovered ? look::Hover : 0, look::hookTint(tint));  // J-129 control style
  const auto& P = pal();
  const float r = std::min(theme::radius(), (b.x - a.x) * 0.25f);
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
}  // namespace

void Lcd(ImDrawList* dl, ImVec2 p, ImVec2 size, const char* text, bool hovered, bool active) {
  const auto& P = pal();
  App& a = app();
  const ImU32 lcdBg = P.dark ? P.field : P.surface950;
  if (look::styled()) return look::field(dl, p, ImVec2(p.x + size.x, p.y + size.y), text, (hovered ? look::Hover : 0) | (active ? look::Active : 0), -1, true);  // J-129
  dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), active ? P.surface700 : hovered ? theme::mix(lcdBg, P.surface800, 0.5f) : lcdBg,
                    theme::radius());
  dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), active ? P.accent : P.line, theme::radius());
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
  return std::round(p.x + (size.x - ts.x) * 0.5f) + cw * static_cast<float>(gl::clampSafe(index, 0, n));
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
  gsf::live::autoItem(id);  // K-482 H1: a colour swatch, named by its id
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
  // clips-audit: the bars as this layout draws them.
  ImVec2 a0, a1;
  WorkArea(a0, a1);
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


// K-482 H6: a shortcut's keycaps (moved here from the command palette; the palette and the Help window share it).
float Keycaps(ImDrawList* dl, const std::string& shortcut, float right, float cy, bool dim) {
  App& a = app();
  if (shortcut.empty()) return right;
  const auto& P = theme::pal();
  std::vector<std::string> parts;
  const keys::Chord c = keys::parse(shortcut);
  if (c.valid()) {
    if (c.mods & keys::kCtrl) parts.push_back("Ctrl");
    if (c.mods & keys::kCmd) parts.push_back("Cmd");
    if (c.mods & keys::kAlt) parts.push_back("Alt");
    if (c.mods & keys::kShift) parts.push_back("Shift");
    parts.push_back(keys::keyName(c.key));
  } else {
    // GitHub #79: a shortcut named as the keys say ("Ctrl+Ö", "Ctrl+/ (no key)"): its modifiers, then the rest.
    std::string rest = shortcut;
    for (bool more = true; more;) {
      more = false;
      for (const char* m : {"Ctrl+", "Cmd+", "Alt+", "Shift+"})
        if (rest.size() > std::strlen(m) && rest.compare(0, std::strlen(m), m) == 0) {
          parts.emplace_back(m, std::strlen(m) - 1);
          rest.erase(0, std::strlen(m));
          more = true;
        }
    }
    parts.push_back(rest);
  }
  const float fs = theme::kFontLabel, h = 18.0f, padX = 5.0f, gap = 3.0f;
  float x = right;
  for (size_t i = parts.size(); i-- > 0;) {
    const ImVec2 ts = a.fontMono->CalcTextSizeA(fs, 1e9f, 0.0f, parts[i].c_str());
    const float w = std::max(h, std::ceil(ts.x) + 2 * padX);
    const ImVec2 p0(std::round(x - w), std::round(cy - h * 0.5f)), p1(std::round(x), std::round(cy + h * 0.5f));
    if (dl) {
      dl->AddRectFilled(p0, p1, P.field, theme::radius());
      dl->AddRect(p0, p1, P.line, theme::radius());
      dl->AddText(a.fontMono, fs, ImVec2(std::round(p0.x + (w - ts.x) * 0.5f), std::round(cy - ts.y * 0.5f)), dim ? P.textFaint : P.textDim, parts[i].c_str());
    }
    x = p0.x - gap;
  }
  return x + gap;
}

float KeycapsWidth(const std::string& shortcut) {
  return 1000.0f - Keycaps(nullptr, shortcut, 1000.0f, 0.0f, false);  // (no draw list: measured only)
}

namespace {
// The open menu's rows: their lower edges from its first row's top. Only one menu button's menu is open at a time.
struct MenuRows {
  ImGuiID menu = 0;  // the popup's window
  int frame = -1;
  std::vector<float> bottoms;
  float margin = 0;  // over the first row; as much stays free under the last one that shows
  bool scrolls = false;
} menuRows;
void seeMenuRow(ImGuiID id, ImVec2 min, ImVec2 max) {
  const ImGuiWindow* w = ImGui::GetCurrentWindowRead();
  if (!w || w->ID != menuRows.menu || id == w->ID || min.x >= w->WorkRect.Max.x) return;  // (nor the menu itself, nor its scroll bar)
  if (menuRows.frame != ImGui::GetFrameCount()) {
    menuRows.frame = ImGui::GetFrameCount(), menuRows.bottoms.clear();
    menuRows.margin = std::max(0.0f, w->WindowPadding.y + min.y - w->DC.CursorStartPos.y);
    if (menuRows.scrolls) {  // the rows end over the lower margin: none shows in it, none can be clicked there
      ImGuiWindow* const m = ImGui::GetCurrentWindow();
      const float end = m->Pos.y + m->Size.y - menuRows.margin;
      ImVec4& clip = m->DrawList->_ClipRectStack.back();
      clip.w = std::min(clip.w, end), m->ClipRect.Max.y = std::min(m->ClipRect.Max.y, end);
      m->DrawList->_CmdHeader.ClipRect = clip;
      m->DrawList->_OnChangedClipRect();
    }
  }
  menuRows.bottoms.push_back(max.y - w->DC.CursorStartPos.y);
}
}  // namespace

void hangFromItem(const char* id) {
  if (!ImGui::IsPopupOpen(id)) {
    if (menuRows.menu && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) menuRows = {}, imhook::setMenuRowHook(nullptr);
    return;
  }
  char name[32];
  std::snprintf(name, sizeof name, "##Popup_%08x", ImGui::GetID(id));  // (as BeginPopup names it)
  ImGuiWindow* w = ImGui::FindWindowByName(name);
  const ImVec2 b0 = ImGui::GetItemRectMin(), b1 = ImGui::GetItemRectMax();
  ImVec2 pos(b0.x, b1.y + 4);
  if (w && w->WasActive) {  // (its size is known from its first, hidden frame on)
    const ImRect room = ImGui::GetPopupAllowedExtentRect(w);
    const float bar = ImGui::GetStyle().ScrollbarSize, whole = w->ContentSizeIdeal.y + 2.0f * w->WindowPadding.y;
    ImVec2 size = ImGui::CalcWindowNextAutoFitSize(w);
    if (whole > size.y) size = ImVec2(size.x - bar, whole);  // (higher than the screen: the bar is counted in already)
    pickplace::Hung at = pickplace::hang({b0.x, b0.y, b1.x, b1.y}, size.x, size.y, {room.Min.x, room.Min.y, room.Max.x, room.Max.y}, bar);
    menuRows.scrolls = at.bar && menuRows.menu == w->ID && !menuRows.bottoms.empty();
    if (menuRows.scrolls) {
      const float around = w->WindowPadding.y + menuRows.margin, h = std::ceil(around + pickplace::wholeRows(menuRows.bottoms, at.h - around));
      if (at.y < b0.y) at.y += at.h - h;  // (above its button: it stays as close to it)
      at.h = h;
    }
    pos = ImVec2(at.x, at.y);
    if (at.bar) ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, at.h));
  } else {
    ImGui::SetNextWindowScroll(ImVec2(0, 0));  // each time from its first row
    menuRows = {}, menuRows.menu = ImHashStr(name);
    imhook::setMenuRowHook(&seeMenuRow);
  }
  ImGui::SetNextWindowPos(pos);
}

}  // namespace gl::ui
