// Gridline - K-541 Furrow: what the pages of its window share - sizes, the page itself, words, knobs, fields, lists.
#pragma once
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../../../third_party/imgui/imgui.h"
#include "../../../third_party/imgui/imgui_internal.h"
#include "../../app/App.h"
#include "../../app/AuditStill.h"
#include "../../app/A11yTree.h"
#include "../../app/ButtonFace.h"
#include "../../app/GsfCanvas.h"
#include "../../app/GsfControls.h"
#include "../../app/GsfLive.h"
#include "../../app/PixelGrid.h"
#include "../../app/PluginUI.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../app/icons/IconTexture.h"
#include "../../core/ClampSafe.h"
#include "../../core/GsfCommands.h"
#include "../../core/I18n.h"
#include "../../core/PluginInfo.h"
#include "furrow.h"
#include "furrow_random.h"
#include "furrow_view.h"

namespace gl::packs::furrow {

bool liveView(const Effect* fx, Live& out);

using i18n::tr;

namespace size {
constexpr float kText = 13, kTitle = 14;  // the approved drawing's 11 and 12 px (the app counts a font's whole height)
constexpr float kGap = 8;            // between cards, and between neighbours in one
constexpr float kPad = 12;           // from a card's edge to everything in it
constexpr float kTabs = 26;           // the row of page tabs
constexpr float kControl = 22;       // fields, choices, switches
constexpr float kTitleRow = 42;      // a card's title row: 10 above and below its controls
constexpr float kKnob = 30, kLabel = 25, kValue = 40, kCell = 48;  // label and value: from the knob's middle down
constexpr float kPicture = 180, kPictureLow = 140, kMap = 44, kScale = 16;  // the picture (wide, narrow), the map, its numbers
constexpr float kSide = 280, kMotion = 296, kComb = 192;  // Notches; Motion; Comb
constexpr float kWide = 860;               // from here on the wide layout
}  // namespace size

struct Box {
  float x = 0, y = 0, w = 0, h = 0;
  float r() const { return x + w; }
  float b() const { return y + h; }
};

struct View {  // what one open window remembers
  SpectrumRow row;
  NotchView notches;
  std::vector<uint8_t> levels;  // kRows lines of kColumns, a ring
  int head = 0;                 // the next line
  size_t heard = 0;             // how far the tap was read
  double input = 0;             // the picture shows 0 the output, 1 the input
  int grabbed = 0;              // 1 low edge, 2 high edge, 3 focus and pinch
  float grabX = 0, grabY = -1;  // the ring: its middle from the mouse as it was taken; where the drag began (-1: not yet), and Pinch then
  double grabPinch = 0;
  int carried = -1, over = -1;  // Effects: the card being dragged (an FxModule), and the place it is over
  int held = 0;                 // Effects: the handle being dragged (1 + 4 * module + handle)
  ImU32 ink = 0, ground = 0;    // the colours the picture was drawn in
  ImTextureData* picture = nullptr;
  int seen = 0;
  // The LFOs. `mod` is the plugin's data as read, `text` what it was read from.
  std::string text = "?";
  ModData mod;
  Live live;
  bool alive = false;
  int lfo = 0;                  // the one that is chosen
  bool editing = false;         // its shape is open in place of the page
  int flying = -1, over2 = -1;  // the LFO dragged by its tile, and the parameter whose knob it is over (-1 none)
  int point = -1;               // the chosen point of its shape
  int grip = 0;                 // what the shape's drag holds: 1 + point, or -1 - point: the line after it
  bool snap = true;
};
constexpr int kColumns = SpectrumRow::kColumns, kRows = 256;

struct Page {
  App& a;
  const PluginTarget& t;
  View& v;
  const PluginInfo& info;
  ImDrawList* dl;
  ImVec2 o;  // the window's origin
  ImU32 family;
  gsf::Binding bind(int p) const { return gsf::Binding::param(t.pid(p)); }
  double get(int p) const { return bind(p).get(a.doc.song()).value_or(0); }
  bool on(int p) const { return get(p) >= 0.5; }
  gsf::Rect rect(const Box& b) const { return gsf::Rect::at(o.x + b.x, o.y + b.y, b.w, b.h); }
};

inline float textW(const char* s, float px = size::kText, ImFont* f = nullptr) { return (f ? f : ImGui::GetFont())->CalcTextSizeA(px, 1e9f, 0, s).x; }

// Words on one baseline whatever their size: `cy` is the middle of the line. align: 0 left of x, 0.5 middle, 1 right.
inline void words(const Page& p, float x, float cy, const char* s, ImU32 col, float align = 0, float px = size::kText, ImFont* f = nullptr) {
  ImFont* font = f ? f : ImGui::GetFont();
  const float left = std::round(p.o.x + x - align * textW(s, px, font));
  p.dl->AddText(font, px, ImVec2(left, theme::textTop(font, px, p.o.y + cy - size::kControl * 0.5f, size::kControl)), col, s);
}

inline void card(const Page& p, const Box& b, const char* title) {
  const auto& P = theme::pal();
  const ImVec2 a(p.o.x + b.x, p.o.y + b.y), c(p.o.x + b.r(), p.o.y + b.b());
  p.dl->AddRectFilled(a, c, P.surface800, theme::radiusLg());
  p.dl->AddRect(a, c, P.line, theme::radiusLg());
  words(p, b.x + size::kPad, b.y + size::kTitleRow * 0.5f, title, P.text, 0, size::kTitle, p.a.fontBold);
}

// The lock after a section's title, which ends at `x`: Random leaves a locked section alone. Says where it ends.
void setLock(const Page& p, int section, bool on);
inline float lock(const Page& p, int section, const char* title, float x, float cy) {
  const auto& P = theme::pal();
  const float s = size::kControl, x0 = std::round(x + 4);
  const bool on = locked(p.v.mod, section);
  const std::string name = std::string(tr("Lock")) + " " + title;
  ImGui::PushID(kSectionIds[section]);
  ImGui::SetCursorScreenPos(ImVec2(p.o.x + x0, p.o.y + cy - s * 0.5f));
  const bool hit = ImGui::InvisibleButton("##lock", ImVec2(s, s), ImGuiButtonFlags_EnableNav);
  gsf::live::item((std::string("lock[#section:") + kSectionIds[section] + "]").c_str());
  a11ytree::node(a11y::Role::Toggle, name, tr(on ? "On" : "Off"));
  a11ytree::states(on ? a11y::state::Pressed : 0);
  const bool over = ImGui::IsItemHovered();
  if (over) p.a.setHint(name + ": " + tr("Random leaves this section as it is"));
  ui::FocusRing();
  icons::draw(p.dl, "lock", ImVec2(p.o.x + x0 + s * 0.5f, p.o.y + cy), 13, on ? P.hot : over ? P.text : P.textFaint);
  ImGui::PopID();
  if (hit) setLock(p, section, !on);
  return x0 + s;
}
inline float titleEnd(const Page& p, const Box& b, const char* title) { return b.x + size::kPad + std::ceil(textW(title, size::kTitle, p.a.fontBold)); }
// A card with a lock after its title.
inline float card(const Page& p, const Box& b, const char* title, int section) {
  card(p, b, title);
  return lock(p, section, title, titleEnd(p, b, title), b.y + size::kTitleRow * 0.5f);
}

inline std::string valueText(const Page& p, int k, double v) {
  char s[32];
  switch (k) {
    case FwPhase: case lfoParam(0, LfPhase): case lfoParam(1, LfPhase): case lfoParam(2, LfPhase): case lfoParam(3, LfPhase):
      std::snprintf(s, sizeof s, "%.0f\xC2\xB0", v);
      return s;
    case FwCount: std::snprintf(s, sizeof s, "%.2f", v); return s;
    case FwSharp: std::snprintf(s, sizeof s, "Q %.2f", v); return s;
    case FwPinch: std::snprintf(s, sizeof s, std::fabs(v) < 0.005 ? "0%%" : "%+.0f%%", 100 * v); return s;
    case FwSkew: std::snprintf(s, sizeof s, std::fabs(v) < 0.5 ? "0 Hz" : "%+.0f Hz", v); return s;
    case FwOffset:  // which of the two sounds comes later
      if (std::fabs(v) < 0.005) return "0.00 ms";
      std::snprintf(s, sizeof s, "%s +%.2f ms", tr(v > 0 ? "Wet" : "Dry"), std::fabs(v));
      return s;
    default: break;
  }
  std::string t = p.info.params[static_cast<size_t>(k)].format(v);  // (nothing is "+0.0 dB")
  if (t.size() > 1 && (t[0] == '+' || t[0] == '-') && t.find_first_of("123456789") == std::string::npos) t.erase(0, 1);
  return t;
}
inline std::string valueText(const Page& p, int k) { return valueText(p, k, p.get(k)); }

// An LFO's colour, everywhere in the window.
inline ImU32 lfoColour(int i) { return theme::litRole(theme::role::kLfo[i]); }

// Round a knob: how far each LFO swings it, with a dot where it is now; and the target of an LFO that is being dragged.
void links(const Page& p, int k, float x, float cy, float r, const char* name);

// A knob, its name and its value below it. (x, cy): the knob's middle.
inline void knob(const Page& p, const char* id, int k, const char* name, float x, float cy, bool bipolar = false, bool dim = false) {
  const auto& P = theme::pal();
  const float r = size::kKnob * 0.5f;
  gsf::knob(id, p.bind(k), p.rect({x - r, cy - r, 2 * r, 2 * r}), {bipolar, nullptr});
  if (dim) p.dl->AddCircleFilled(ImVec2(p.o.x + x, p.o.y + cy), r + 3, theme::withAlpha(P.surface800, 0.5f));  // (it still turns)
  links(p, k, x, cy, r, name);
  const float al = dim ? 0.5f : 1;
  words(p, x, cy + size::kLabel, name, theme::withAlpha(P.text, al), 0.5f);
  words(p, x, cy + size::kValue, valueText(p, k).c_str(), theme::withAlpha(P.textDim, al), 0.5f, size::kText, p.a.fontMono);
}

inline float segments(const Page& p, int k) { return std::ceil(gsf::choiceSize(p.bind(k)).x); }
inline float pairW() { return std::ceil(textW(tr("Off"))) + std::ceil(textW(tr("On"))) + 28; }

// The one frame round a name and the control behind it, "Layers x1 x2 x3 x4", on whole device pixels. The control
// inside is told so (inField) and draws no frame of its own. `id`: the box in the paths; name "": only the control.
inline void field(const Page& p, const Box& b, const char* id, const char* name, ImU32 col = theme::pal().textDim) {
  const float s = pixelgrid::frameScale();
  ui::face::track(p.dl, ImVec2(pixelgrid::edge(p.o.x + b.x, s), pixelgrid::edge(p.o.y + b.y, s)), ImVec2(pixelgrid::edge(p.o.x + b.r(), s), pixelgrid::edge(p.o.y + b.b(), s)), theme::radius() + 1);
  words(p, b.x + size::kGap, b.y + b.h * 0.5f, name, col);
  gsf::live::autoItemAt(id, 0, ImVec2(p.o.x + b.x, p.o.y + b.y), ImVec2(p.o.x + b.r(), p.o.y + b.b()));
}
inline gsf::ToggleSpec switchInField(const char* what = nullptr, bool dimmed = false) {
  gsf::ToggleSpec s;
  s.what = what, s.dimmed = dimmed, s.inField = true;
  return s;
}
inline gsf::ChoiceSpec choiceInField(bool fill = false, bool dimmed = false) {
  gsf::ChoiceSpec s;
  s.fill = fill, s.dimmed = dimmed, s.inField = true;
  return s;
}

// What lies under a line of `n` points, down to y = `floor` (screen px): strips without soft edges, so no seams show.
inline void under(ImDrawList* dl, const ImVec2* line, int n, float floor, ImU32 col) {
  const ImDrawListFlags was = dl->Flags;
  dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
  for (int i = 1; i < n; ++i) dl->AddQuadFilled(line[i - 1], line[i], ImVec2(line[i].x, floor), ImVec2(line[i - 1].x, floor), col);
  dl->Flags = was;
}

// A button with a word on it.
inline bool press(const Page& p, const char* id, const Box& b, const char* word, const char* hint, bool dim = false) {
  const ImVec2 a(p.o.x + b.x, p.o.y + b.y), c(p.o.x + b.r(), p.o.y + b.b());
  ImGui::SetCursorScreenPos(a);
  ImGui::PushID(id);
  ImGui::BeginDisabled(dim);
  const bool hit = ImGui::InvisibleButton("##press", ImVec2(b.w, b.h), ImGuiButtonFlags_EnableNav);
  gsf::live::item(id);
  if (*word) a11ytree::node(a11y::Role::Button, word);  // (a button without a word: its caller says the name)
  const auto look = ui::face::toggle(p.dl, a, c, theme::radius(), false, ImGui::IsItemHovered(), ImGui::IsItemActive(), dim, 0, "furrow");
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) p.a.setHint(tr(hint));
  ui::FocusRing();
  ImGui::EndDisabled();
  words(p, b.x + b.w * 0.5f, b.y + b.h * 0.5f, word, look.text, 0.5f);
  ImGui::PopID();
  return hit;
}

// The width a list needs to show its name and its longest choice whole.
template <class Choices>
float listNeed(const char* name, const Choices& choices, int n) {
  float w = 0;
  for (int i = 0; i < n; ++i) w = std::max(w, std::ceil(textW(tr(choices[i]))));
  return size::kGap + std::ceil(textW(name)) + 6 + w + 24;
}

// A list in one line: its name left, the choice right, a click opens the list.
template <class Items>
void list(const Page& p, const char* id, const Box& b, const char* name, const char* value, const char* hint, Items&& items) {
  const auto& P = theme::pal();
  const ImVec2 a(p.o.x + b.x, p.o.y + b.y), c(p.o.x + b.r(), p.o.y + b.b());
  ImGui::SetCursorScreenPos(a);
  ImGui::PushID(id);
  const bool hit = ImGui::InvisibleButton("##list", ImVec2(b.w, b.h), ImGuiButtonFlags_EnableNav);
  gsf::live::item(id);
  const bool over = ImGui::IsItemHovered();
  if (over) p.a.setHint(tr(hint));
  const float px = pixelgrid::frameScale();
  ui::face::track(p.dl, ImVec2(pixelgrid::edge(a.x, px), pixelgrid::edge(a.y, px)), ImVec2(pixelgrid::edge(c.x, px), pixelgrid::edge(c.y, px)), theme::radius() + 1);
  if (over) p.dl->AddRectFilled(ImVec2(a.x + 2, a.y + 2), ImVec2(c.x - 2, c.y - 2), theme::withAlpha(P.text, 0.06f), theme::radius());
  ui::FocusRing();
  // No room for both: the choice stays, the name is in the hint and for the screen reader.
  const bool named = size::kGap + textW(name) + 6 + textW(value) + 24 <= b.w;
  if (named) words(p, b.x + size::kGap, b.y + b.h * 0.5f, name, P.textDim);
  togglelog::noteFit("furrow", name, named);
  a11ytree::node(a11y::Role::ComboBox, name, value);
  icons::draw(p.dl, "chevron-down", ImVec2(c.x - 14, (a.y + c.y) * 0.5f), 12, P.textDim);
  words(p, b.r() - 24, b.y + b.h * 0.5f, value, P.text, 1);
  // The choices open under the list (above it where there is no room), as wide as the list, never over its own value.
  const ImGuiID popup = ImGui::GetID("##items");
  if (hit) ImGui::OpenPopupEx(popup);
  if (ImGui::BeginComboPopup(popup, ImRect(a, c), ImGuiComboFlags_HeightLargest)) {
    items();
    ImGui::EndCombo();
  }
  ImGui::PopID();
}

inline bool pickItem(const Page& p, const char* label, int k, int value) {
  if (!ImGui::MenuItem(tr(label), nullptr, static_cast<int>(p.get(k)) == value)) return false;
  p.a.doc.setParam(p.t.pid(k), value, false);
  return true;
}

// Knobs spread evenly over a card: the middle of cell k of n.
inline float cell(const Box& b, int k, int n) { return std::round(b.x + size::kPad + (b.w - 2 * size::kPad) * (static_cast<float>(k) + 0.5f) / static_cast<float>(n)); }

// What the running effect shows of itself; false while it has not run (and in the audit's still pictures).
inline bool look(const Page& p, Live& live) {
  if (audit::stillPictures) return false;
  const auto rt = p.a.builder.effectRuntime(p.t.owner, p.t.slot);
  return rt && rt->fx && liveView(rt->fx.get(), live);
}

// The pages; each draws from y down to `end` (where the page Notches ends), `w` wide, and says where it ends.
float effectsPage(const Page& p, float w, float y, float end);
float triggerPage(const Page& p, float w, float y, float end);
// The row of LFOs under every page, and what it opens in the page's place: the chosen LFO's shape and what it moves.
constexpr float kStrip = 84;
void readLinks(const Page& p);  // once a frame, before the page
void lfoStrip(const Page& p, float w, float y);
void lfoPage(const Page& p, float w, float y, float end);

}  // namespace gl::packs::furrow
