// Gridline — "modulation" pack, K-630: a channel's note effects as one element (places and moves: core/NoteFxChain.h).
//   wide    a card: the chain as a row in playing order, the chosen effect's editor under it;
//   narrow  the same card with one effect per line;
//   small   the list alone, in the Device chain's card in front of the instrument.
// All three share the chosen effect, the commands (add, switch, move, copy, remove, presets), their undo steps and
// their names. Notes for each arrangement:
//   left out in narrow: the two ends' names (the order is top to bottom); in small: the editor (a click opens it);
//   where an editor would be drawn under its own size: the editor, a button opens it in a window instead.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "../../../third_party/imgui/imgui_internal.h"
#include "../../app/A11yKeys.h"
#include "../../app/A11yTree.h"
#include "../../app/App.h"
#include "../../app/ButtonFace.h"
#include "../../app/CardFlow.h"
#include "../../app/GsfLive.h"
#include "../../core/ClampSafe.h"
#include "../../core/GsfTypes.h"
#include "../../app/OnOffPair.h"
#include "../../app/PluginFavsUi.h"
#include "../../app/PluginIcons.h"
#include "../../app/PluginSkin.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../core/NoteFxChain.h"
#include "../../core/PluginInfo.h"
#include "../../core/PluginParams.h"
#include "modulation_ui.h"
#include "notefx_ui.h"

namespace gl::packs::modulation {

using theme::pal;

namespace {

constexpr const char* kDrag = "GL_NOTEFX";
constexpr float kCtl = 22;      // a block's switch and menu button
constexpr float kPad = 8;       // a block's inner side margin
constexpr float kIcon = 16;
constexpr float kEditorW = 600;  // the editors' own width (their controls at their own size)
constexpr float kWellPad = 8;

struct DragItem {
  ObjectId channel = kNoId;
  int index = -1;
};
constexpr int kFocusAdd = -2;
struct View {
  int sel = 0;  // the chosen effect (-1: its editor closed)
  nfchain::Arrange arrange = nfchain::Arrange::None;
  float editorH = 0;
  std::string editorOf;  // whose height that is
  int show = 0;          // frames left to scroll the chosen effect into view
  int mark = -1;         // the place a dragged effect would land at (last frame)
  int focus = -1;        // the block the keyboard focus goes to (it followed a move); kFocusAdd: the add button
};
View& viewOf(ObjectId channel) {
  static std::map<ObjectId, View> m;
  return m[channel];
}
struct Drawn {  // (dev: what the last frame showed)
  ObjectId channel = kNoId;
  const char* arrange = "none";
  float width = 0, room = 0;
  bool editorSeen = false;
  int cut = 0;
  float high = 0;  // the editor's height, 0: none drawn
} gDrawn;
float gDevRows = 0;  // (dev "notefx rows <width>")
int countOf(App& a, ObjectId channel) {
  const Channel* c = a.doc.song().channel(channel);
  return c ? static_cast<int>(c->noteFx.size()) : 0;
}
std::string nameOf(const PluginState& st) {
  const PluginInfo* info = findPlugin(st.type);
  return info ? info->name : st.type;
}
float textW(ImFont* f, float fs, const char* t) { return f->CalcTextSizeA(fs, 1e9f, 0, t).x; }
float blockW(float name) { return kPad + kIcon + 6 + std::ceil(name) + 8 + kCtl + kCtl + 3; }
// The widest block there is: the arrangement does not depend on which effects a chain holds.
float widestBlock(App& a) {
  float w = 0;
  for (const auto& p : pluginCatalog())
    if (p.kind == PluginKind::NoteFx) w = std::max(w, textW(a.fontRegular, theme::kFontCaption, p.name.c_str()));
  return blockW(w);
}

void chosenAfterMove(View& v, int from, int to) {
  if (v.sel < 0) return;
  if (v.sel == from) v.sel = to;
  else if (from < v.sel && v.sel <= to) --v.sel;
  else if (to <= v.sel && v.sel < from) ++v.sel;
}
void moveIt(App& a, ObjectId channel, int from, int to, bool keepFocus) {
  if (from == to || !a.doc.moveNoteFx(channel, from, to)) return;
  noteFxMoved(channel, from, to);
  View& v = viewOf(channel);
  chosenAfterMove(v, from, to);
  if (keepFocus) v.focus = to;
}
void inserted(App& a, ObjectId channel, int at) {
  noteFxInserted(channel, at);
  View& v = viewOf(channel);
  v.sel = at;
  v.show = 4;
  if (a11ykeys::controlFocus()) v.focus = at;
  a.setHint(nameOf(a.doc.song().channel(channel)->noteFx[static_cast<size_t>(at)]) + ": " + i18n::tr("added to the note effects"));
}
void removeIt(App& a, ObjectId channel, int k) {
  if (!a.doc.removeNoteFx(channel, k)) return;
  noteFxRemoved(channel, k);
  View& v = viewOf(channel);
  const int n = countOf(a, channel);
  if (v.sel > k || v.sel >= n) --v.sel;
  if (n > 0 && v.sel < 0) v.sel = 0;
  v.focus = n > 0 ? std::min(k, n - 1) : a11ykeys::controlFocus() ? kFocusAdd : -1;
}
void copyIt(App& a, ObjectId channel, int from, int at) {
  if (countOf(a, channel) >= kMaxNoteFx) return a.notify(noteFxFullText(), true);
  if (a.doc.copyNoteFx(channel, from, at)) inserted(a, channel, at < 0 ? from + 1 : at);
}

void presetItems(App& a, ObjectId channel, int k) {
  const PluginTarget t{channel, -1, 0, k};
  const PluginState* ps = t.state(a.doc.song());
  const PluginInfo* info = ps ? findPlugin(ps->type) : nullptr;
  if (!info) return;
  const PluginState was = *ps;
  if (ImGui::MenuItem(i18n::tr("Default"))) {
    PluginState st = defaultPluginState(was.type);
    st.data = was.data;
    a.doc.setNoteFxState(channel, k, st, "reset plugin");
  }
  if (!info->presets.empty()) ImGui::Separator();
  for (size_t i = 0; i < info->presets.size(); ++i)
    if (ImGui::MenuItem(info->presets[i].name.c_str())) {
      PluginState st = presetStateKeepingData(*info, i, was.data);
      keepViewState(*info, was, st);
      a.doc.setNoteFxState(channel, k, st, "load preset");
    }
}

// Everything one effect can do (its menu button and a right-click, in every arrangement).
void effectMenu(App& a, ObjectId channel, int k) {
  const Channel* c = a.doc.song().channel(channel);
  if (!c || k >= static_cast<int>(c->noteFx.size())) return;
  const bool on = c->noteFxOn(static_cast<size_t>(k));
  const int n = static_cast<int>(c->noteFx.size());
  if (ImGui::MenuItem(on ? i18n::tr("Switch off") : i18n::tr("Switch on"))) a.doc.setNoteFxOn(channel, k, !on);
  if (ImGui::BeginMenu(i18n::tr("Presets"))) {
    presetItems(a, channel, k);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Open in its own window"), nullptr, noteFxWindowOpen(channel, k))) toggleNoteFxWindow(a, channel, k);
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Move earlier"), "Alt+Left", false, k > 0)) a.later([&a, channel, k] { moveIt(a, channel, k, k - 1, false); });
  if (ImGui::MenuItem(i18n::tr("Move later"), "Alt+Right", false, k + 1 < n)) a.later([&a, channel, k] { moveIt(a, channel, k, k + 1, false); });
  if (ImGui::MenuItem(i18n::tr("Duplicate"), nullptr, false, n < kMaxNoteFx)) a.later([&a, channel, k] { copyIt(a, channel, k, -1); });
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Remove"), "Del")) a.later([&a, channel, k] { removeIt(a, channel, k); });
}

// Keys on the focused block: Alt+arrows move it, Delete removes it, the menu key opens its menu.
void blockKeys(App& a, ObjectId channel, int k, int n) {
  if (!ImGui::IsItemFocused() || ImGui::GetIO().WantTextInput) return;
  const ImGuiID me = ImGui::GetItemID();
  const bool alt = ImGui::GetIO().KeyAlt;
  if (alt)
    for (ImGuiKey key : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow}) ImGui::SetKeyOwner(key, me);
  ImGui::SetKeyOwner(ImGuiKey_Delete, me);
  ImGui::SetKeyOwner(ImGuiKey_Backspace, me);
  const auto hit = [me](ImGuiKey key) { return ImGui::IsKeyPressed(key, ImGuiInputFlags_None, me); };
  int dir = 0;
  if (alt) dir = hit(ImGuiKey_LeftArrow) || hit(ImGuiKey_UpArrow) ? -1 : hit(ImGuiKey_RightArrow) || hit(ImGuiKey_DownArrow) ? 1 : 0;
  // (after the frame: the next block would take the same press again)
  if (dir) a.later([&a, channel, k, dir, n] { moveIt(a, channel, k, nfchain::stepTo(k, dir, n), true); });
  else if (hit(ImGuiKey_Delete) || hit(ImGuiKey_Backspace)) a.later([&a, channel, k] { removeIt(a, channel, k); });
  else if (ImGui::IsKeyPressed(ImGuiKey_Menu, false) || (ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_F10, false))) ImGui::OpenPopup("##fxmenu");
}

void focusBlock(ImRect r) {  // (after its item) the keyboard focus on it, shown
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  ImGui::SetNavID(ImGui::GetItemID(), w->DC.NavLayerCurrent, GImGui->CurrentFocusScopeId, ImGui::WindowRectAbsToRel(w, r));
  ImGui::SetNavCursorVisible(true);
}

// The note effect carried by the current drag: from a chain (`from`) or from the Browser or the plugin picker (`type`).
struct Carried {
  bool any = false;
  DragItem from;
  std::string type;
};
Carried carried() {
  Carried r;
  const ImGuiPayload* p = ImGui::GetDragDropPayload();
  if (!p) return r;
  if (p->IsDataType(kDrag) && p->DataSize == static_cast<int>(sizeof r.from)) {
    std::memcpy(&r.from, p->Data, sizeof r.from);
    r.any = r.from.index >= 0;
  } else if (p->IsDataType("GL_PLUGIN") && p->Data) {
    r.type.assign(static_cast<const char*>(p->Data), static_cast<size_t>(p->DataSize));
    const PluginInfo* info = findPlugin(r.type);
    r.any = info && info->kind == PluginKind::NoteFx;
  }
  return r;
}

// The whole element takes note effects; `at` the place under the pointer. Returns the place while one hovers (-1: none).
int dropArea(App& a, ObjectId channel, ImRect area, int at) {
  const Carried what = carried();
  if (!what.any || !ImGui::BeginDragDropTargetCustom(area, ImGui::GetID("##drop"))) return -1;
  int mark = -1;
  const int n = countOf(a, channel);
  const bool own = what.from.index >= 0 && what.from.channel == channel;
  const bool copy = what.from.index >= 0 && (!own || ImGui::GetIO().KeyAlt);
  if (n >= kMaxNoteFx && !(own && !copy)) {
    ImGui::SetTooltip("%s", noteFxFullText().c_str());
    a.setHint(noteFxFullText());
    ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
  } else if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload(what.from.index >= 0 ? kDrag : "GL_PLUGIN",
                                                                 ImGuiDragDropFlags_AcceptNoDrawDefaultRect | ImGuiDragDropFlags_AcceptBeforeDelivery)) {
    mark = at;
    if (p->Delivery) {
      if (!what.type.empty()) {
        addNoteFxTo(a, channel, what.type, at);
      } else if (own && !copy) {
        moveIt(a, channel, what.from.index, nfchain::moveTo(what.from.index, at), false);
      } else if (own) {
        copyIt(a, channel, what.from.index, at);
      } else if (const Channel* o = a.doc.song().channel(what.from.channel); o && what.from.index < static_cast<int>(o->noteFx.size())) {
        const PluginState st = o->noteFx[static_cast<size_t>(what.from.index)];  // (from another channel's chain: a copy)
        a.doc.beginGroup("copy note effect");
        const bool ok = a.doc.addNoteFx(channel, st.type, at) && a.doc.setNoteFxState(channel, at, st, "copy note effect");
        a.doc.endGroup();
        if (ok) inserted(a, channel, at);
      }
    } else if (!what.type.empty()) {
      ImGui::SetTooltip("%s", i18n::tr("Drop to add this note effect here"));
    }
  }
  ImGui::EndDragDropTarget();
  return mark;
}

void dragSource(App& a, ObjectId channel, int k) {
  if (!ImGui::BeginDragDropSource()) return;
  const DragItem d{channel, k};
  ImGui::SetDragDropPayload(kDrag, &d, sizeof d);
  const Channel* c = a.doc.song().channel(channel);
  if (c && k < static_cast<int>(c->noteFx.size())) {
    const PluginState& st = c->noteFx[static_cast<size_t>(k)];
    ImGui::PushFont(a.fontRegular, theme::kFontCaption);  // the size of the names in the tiles
    ui::DragPreview(ui::Icon::Plug, nameOf(st).c_str(), 0, st.type.c_str());
    ImGui::PopFont();
  }
  ImGui::EndDragDropSource();
}

void pickerPopup(App& a, ObjectId channel, ImVec2 b0, ImVec2 b1) {
  if (!ImGui::IsPopupOpen("##addnotefx")) return;
  if (!favui::beginAddPopup("##addnotefx", b0, b1, ImVec2(favui::addListWidth(PluginKind::NoteFx, 300, 520), 440))) return;
  favui::addList(PluginKind::NoteFx, [&](const std::string& type) {
    a.later([&a, channel, type] { addNoteFxTo(a, channel, type); });
    ImGui::CloseCurrentPopup();
  });
  favui::endAddPopup();
}

const char* const kNotesHint =
    i18n::N_("Note effects change this channel's notes before its instrument plays them, in this order");

// A plain action on the flat draft face the Device chain uses too (no lit edge, no shadow; in Light a hairline of
// 3:1). ui::TextButton takes its place once that one is flat (K-628).
float flatButtonW(const char* label) { return std::ceil(textW(app().fontRegular, theme::kFontCaption, i18n::tr(label))) + 20; }
bool flatButton(const char* label, const char* hint) {
  App& a = app();
  const auto& P = pal();
  const char* text = i18n::tr(label);
  const ImVec2 size(flatButtonW(label), kCtl), p = ImGui::GetCursorScreenPos(), q(p.x + size.x, p.y + size.y);
  const bool hit = ImGui::InvisibleButton(label, size);
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  gsf::live::typeLast(gsf::types::kButtonPush);
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, text);
  if (hint) ui::Hint(hint);
  theme::FaceLook f = theme::switchLook(P, false, hov, held);
  if (!P.dark) f.edge = theme::readableOnEach(P.lineStrong, {P.surface900, P.surface800}, 3.0f);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, q, f.face, theme::radiusSm());
  dl->AddRect(p, q, f.edge, theme::radiusSm());
  if (ImGui::IsItemFocused() && GImGui->NavCursorVisible) ui::face::focusRing(dl, p, q, theme::radiusSm());
  dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(std::round(p.x + (size.x - textW(a.fontRegular, theme::kFontCaption, text)) * 0.5f), theme::textTop(a.fontRegular, theme::kFontCaption, p.y, size.y)), f.text, text);
  return hit;
}

void openEditor(App& a, ObjectId channel, int k) {  // the channel window's page with this effect's editor
  a.settingsChannel = channel;
  a.channelTab = 1;
  showNoteFx(channel, k);
}

// `opens`: a click opens the effect's settings in the channel window (the Device chain), else shows them under the row.
// `closes`: a click on the chosen one hides them again (not where only a button for them stands under the row).
void drawBlock(App& a, ObjectId channel, int k, ImRect r, bool chosen, bool opens, bool closes) {
  const auto& P = pal();
  const Channel* c = a.doc.song().channel(channel);
  if (!c || k >= static_cast<int>(c->noteFx.size())) return;
  const PluginState& st = c->noteFx[static_cast<size_t>(k)];
  const std::string type = st.type, name = nameOf(st);
  const bool on = c->noteFxOn(static_cast<size_t>(k));
  const int n = static_cast<int>(c->noteFx.size());
  View& v = viewOf(channel);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::PushID(k);
  gsf::live::Scope scope("effect", "#n:" + std::to_string(k + 1));
  const float cy = std::round(r.GetCenter().y);
  const float mx = r.Max.x - 3 - kCtl, px = mx - kCtl;  // (name, switch and menu touch: no dead strip in the block)
  audit::track(r.Min, r.Max);                             // K-544: they are one box (crowd::joined)
  ImGui::SetCursorScreenPos(r.Min);
  ImGui::SetNextItemAllowOverlap();
  const bool hit = ImGui::InvisibleButton((name + "##block").c_str(), ImVec2(px - r.Min.x, r.GetHeight()));
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive(), focus = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
  gsf::live::item("block");
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, std::to_string(k + 1) + ". " + name, on ? std::string() : std::string(i18n::tr("Off")));
  if (v.focus == k) focusBlock(r), v.focus = -1;
  if (hit && opens) {
    openEditor(a, channel, k);
  } else if (hit) {
    v.sel = v.sel == k && closes ? -1 : k;
    if (v.sel == k) v.show = 4;
  }
  ui::Hint(opens    ? i18n::N_("Click to open its settings in the channel window; drag to change the order (Alt: copy); right-click: more")
           : closes ? i18n::N_("Click to show or hide its settings; drag to change the order (Alt: copy); right-click: more")
                    : i18n::N_("Click to choose it, then Open settings; drag to change the order (Alt: copy); right-click: more"));
  dragSource(a, channel, k);
  if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) ImGui::OpenPopup("##fxmenu");
  blockKeys(a, channel, k, n);
  // The face: the quiet chosen look of every switch; a plain raised one else.
  const theme::FaceLook look = theme::switchLook(P, chosen, hov, held);
  dl->AddRectFilled(r.Min, r.Max, look.face, theme::radius());
  dl->AddRect(r.Min, r.Max, look.edge, theme::radius());
  if (focus) ui::face::focusRing(dl, r.Min, r.Max, theme::radius());
  if (!ui::drawPluginIcon(dl, type, ImVec2(r.Min.x + kPad + kIcon * 0.5f, cy), kIcon, ui::PluginIconSurface::DeviceBand, on ? 1.0f : 0.45f))
    ui::notePluginIconFallback(type, ui::PluginIconSurface::DeviceBand);
  const float tx = r.Min.x + kPad + kIcon + 6;
  if (textW(a.fontRegular, theme::kFontCaption, name.c_str()) > px - 6 - tx + 0.5f) ++gDrawn.cut;
  const ImU32 ink = on ? look.text : theme::mix(look.text, look.face, 0.35f);
  theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption, ImVec2(tx, theme::textTop(a.fontRegular, theme::kFontCaption, r.Min.y, r.GetHeight())),
                      px - 6 - tx, ink, name.c_str());
  // The switch and the menu.
  const float y = std::round(cy - kCtl * 0.5f);
  if (ui::powerSwitch(dl, "power", ImVec2(px, y), ImVec2(px + kCtl, y + kCtl), on, ui::onOffName(name.c_str()), "notefx.power")) a.doc.setNoteFxOn(channel, k, !on);
  gsf::live::item("power");
  ui::Hint(on ? "On: click to switch this note effect off (its settings stay)" : "Off: the notes pass it by. Click to switch it on");
  ImGui::SetCursorScreenPos(ImVec2(mx, y));
  if (ui::IconButton("menu", ui::Icon::More, false, kCtl, "Presets, order, copy, remove")) ImGui::OpenPopup("##fxmenu");
  gsf::live::item("menu");
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, name + ": " + i18n::tr("Presets, order, copy, remove"));
  if (ImGui::BeginPopup("##fxmenu")) {
    effectMenu(a, channel, k);
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

// Scrolls the window (or the child it stands in) so that [y0, y1] shows; the top first when it is taller.
void bringIntoView(float y0, float y1) {
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  while (w && w->ScrollMax.y <= 0 && w->ParentWindow && (w->Flags & ImGuiWindowFlags_ChildWindow)) w = w->ParentWindow;
  if (!w || w->ScrollMax.y <= 0) return;
  const float v0 = w->InnerRect.Min.y, v1 = w->InnerRect.Max.y;
  if (y0 >= v0 + 8 && y1 <= v1 - 8) return;
  const float by = y1 - y0 + 16 > v1 - v0 || y0 < v0 + 8 ? y0 - v0 - 8 : y1 - v1 + 8;
  ImGui::SetScrollY(w, clampSafe(w->Scroll.y + by, 0.0f, w->ScrollMax.y));
}

}  // namespace

std::string noteFxFullText() {
  return i18n::plural(kMaxNoteFx, "A channel holds at most %d note effect: remove it first", "A channel holds at most %d note effects: remove one first");
}

bool addNoteFxTo(App& a, ObjectId channel, const std::string& type, int index) {
  const Channel* c = a.doc.song().channel(channel);
  if (!c) return false;
  const int n = static_cast<int>(c->noteFx.size());
  if (n >= kMaxNoteFx) {
    a.notify(noteFxFullText(), true);
    return false;
  }
  if (index < 0 || index > n) index = n;
  if (!a.doc.addNoteFx(channel, type, index)) return false;
  inserted(a, channel, index);
  return true;
}

void showNoteFx(ObjectId channel, int index) {
  View& v = viewOf(channel);
  v.sel = index;
  v.show = 4;
}

namespace {
enum class Form : unsigned char {
  Card,    // the Misc page: frame, title, chain, the chosen effect's editor
  Module,  // the same inside a module that has the frame and the title
  Rows,    // the Device chain's card: the effects alone, one per line; its header has the add button
};

void drawChain(App& a, ObjectId channel, float width, Form form) {
  const bool framed = form == Form::Card, rows = form == Form::Rows;
  const auto& P = pal();
  const Channel* c = a.doc.song().channel(channel);
  if (!c) return;
  View& v = viewOf(channel);
  const int n = static_cast<int>(c->noteFx.size());
  if (v.sel >= n) v.sel = n - 1;
  ImGui::PushID("notefx");
  gsf::live::Scope scope("noteEffects");
  const cards::Metrics m = cards::metrics(a);
  const float inner = std::floor(width) - (framed ? 2 * cards::kPadX : 0);
  // Its parts' widths, and the arrangement they fit in.
  nfchain::Parts parts;
  for (const PluginState& st : c->noteFx) parts.blocks.push_back(blockW(textW(a.fontRegular, theme::kFontCaption, nameOf(st).c_str())));
  const bool dragging = carried().any;
  // (the Rows form leaves the arrangement of the page as it is: both can show at once)
  if (!rows) v.arrange = nfchain::pick(inner, widestBlock(a), v.arrange, dragging);
  const nfchain::Arrange arr = rows ? nfchain::Arrange::List : v.arrange;
  gDrawn = {channel, rows ? "rows" : arr == nfchain::Arrange::Row ? "row" : "list", std::floor(width), std::floor(ImGui::GetContentRegionAvail().x), false, 0, 0};
  const PluginInfo* inst = findPlugin(c->plugin.type);
  const std::string tail = inst ? inst->name : c->name;
  const char* lead = i18n::tr("Notes in");
  const bool full = n >= kMaxNoteFx;
  const float addW = n == 0 ? flatButtonW("Add note effect") : kCtl + 4;
  const float line = kCtl;  // a button's line
  if (n > 0) {
    parts.lead = std::ceil(textW(a.fontRegular, theme::kFontLabel, lead));
    parts.tail = std::min(160.0f, std::ceil(textW(a.fontRegular, theme::kFontLabel, tail.c_str())));
    parts.add = rows ? 0 : addW;
  }
  const nfchain::Layout L = nfchain::layout(arr, parts, inner);
  // The empty line: what note effects are, beside the button in one line (so the page is as tall in every language):
  // whole, or a short form where that does not fit; over the button where the window is too narrow for either.
  const char* empty = i18n::tr("No note effects yet. They change the notes before the instrument plays them: arpeggios, chords, other keys.");
  const char* brief = i18n::tr("For example arpeggios, chords or other keys.");
  const float besideW = inner - addW - 12;
  const auto fits = [&](const char* t) { return textW(a.fontRegular, theme::kFontCaption, t) <= besideW; };
  const char* besideText = fits(empty) ? empty : fits(brief) ? brief : nullptr;
  const bool beside = besideText != nullptr;
  const float emptyH = std::ceil(a.fontRegular->CalcTextSizeA(theme::kFontCaption, 1e9f, inner, empty).y);
  const float chainH = n == 0 ? (beside ? line : emptyH + 8 + line) : L.height;
  // The chosen effect's editor: at its own width, in a well under the row.
  // Where it would be drawn smaller than that (letters under 11 px), a button opens it in a window of its own instead.
  const bool inWindow = !rows && inner - 2 * kWellPad < kEditorW;
  const float edW = kEditorW;
  const std::string edType = v.sel >= 0 && v.sel < n ? c->noteFx[static_cast<size_t>(v.sel)].type : std::string();
  if (v.editorOf != edType + "/" + std::to_string(static_cast<int>(edW))) v.editorOf = edType + "/" + std::to_string(static_cast<int>(edW)), v.editorH = std::round(480 * edW / kEditorW);
  const float wellH = edType.empty() || rows ? 0 : inWindow ? line : v.editorH + 2 * kWellPad;

  std::vector<cards::Card> card(1);
  card[0].title = i18n::N_("NOTE EFFECTS");
  card[0].minW = inner;
  card[0].ownRow = true;
  card[0].contentH = [&](float) { return chainH + (wellH > 0 ? 8 + wellH : 0); };
  const ImVec2 o = ImGui::GetCursorScreenPos();
  float bottom;
  if (framed) {
    bottom = cards::layout(card, o, std::floor(width), m);
    cards::draw(card);
  } else {
    card[0].at = card[0].c0 = o, card[0].w = inner, card[0].h = card[0].contentH(inner);
    bottom = o.y + card[0].h;
  }
  ImGui::SetCursorScreenPos(ImVec2(card[0].at.x + cards::kPadX, card[0].at.y + cards::kPadTop));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 c0 = card[0].c0;
  const ImRect whole(card[0].at, ImVec2(card[0].at.x + card[0].w, c0.y + chainH + 8));
  const auto at = [c0](const nfchain::Box& b) { return ImRect(c0.x + b.x, c0.y + b.y, c0.x + b.right(), c0.y + b.y + b.h); };
  ImVec2 b0, b1;  // the add button

  if (n == 0 && rows) {
    dl->AddText(a.fontRegular, theme::kFontCaption, c0, P.textDim, empty, nullptr, inner);
  } else if (n == 0) {
    const float by = beside ? c0.y : c0.y + emptyH + 8;
    ImGui::SetCursorScreenPos(ImVec2(c0.x, by));
    if (flatButton(i18n::N_("Add note effect"), kNotesHint)) ImGui::OpenPopup("##addnotefx");
    gsf::live::item("add");
    if (v.focus == kFocusAdd) focusBlock(ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax())), v.focus = -1;
    b0 = ImGui::GetItemRectMin(), b1 = ImGui::GetItemRectMax();
    if (beside) dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(c0.x + addW + 12, theme::textTop(a.fontRegular, theme::kFontCaption, b0.y, b1.y - b0.y)), P.textDim, besideText);
    else dl->AddText(a.fontRegular, theme::kFontCaption, c0, P.textDim, empty, nullptr, inner);
  } else {
    const auto label = [&](const nfchain::Box& b, const char* t) {
      const ImRect r = at(b);
      theme::textEllipsis(dl, a.fontRegular, theme::kFontLabel, ImVec2(r.Min.x, theme::textTop(a.fontRegular, theme::kFontLabel, r.Min.y, r.GetHeight())), b.w + 1, P.textDim, t);
    };
    if (L.lead.w > 0) label(L.lead, lead);
    if (L.tail.w > 0) label(L.tail, tail.c_str());
    // (the arrow under the drop line gives way to it)
    const nfchain::Box mark = v.mark >= 0 && v.mark <= n ? nfchain::dropMark(L, v.mark) : nfchain::Box{-9, -9, 0, 0};
    for (const nfchain::Box& b : L.arrows)
      if (!nfchain::covers(b, mark)) ui::drawIcon(dl, ui::Icon::Chevron, ImVec2(c0.x + std::round(b.cx()), c0.y + std::round(b.cy())), 10, P.textDim);
    for (int k = 0; k < n && k < countOf(a, channel); ++k) drawBlock(a, channel, k, at(L.blocks[static_cast<size_t>(k)]), !rows && k == v.sel, rows, !inWindow);
    if (!rows) {
    const ImRect ar = at(L.add);
    ImGui::SetCursorScreenPos(ImVec2(ar.Min.x, std::round(ar.GetCenter().y - addW * 0.5f)));
    ImGui::BeginDisabled(full);
    if (ui::IconButton("add", ui::Icon::Plus, false, addW, full ? nullptr : "Add a note effect (or drop one here)", 0, full ? theme::withAlpha(P.textDim, 0.4f) : 0)) ImGui::OpenPopup("##addnotefx");
    ImGui::EndDisabled();
    gsf::live::item("add");
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Add note effect"));
    b0 = ImGui::GetItemRectMin(), b1 = ImGui::GetItemRectMax();
    if (full && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", noteFxFullText().c_str()), a.setHint(noteFxFullText());
    }
  }
  if (!rows) pickerPopup(a, channel, b0, b1);

  // Drops: a line shows the place under the pointer.
  v.mark = -1;
  if (dragging) {
    const ImVec2 mp = ImGui::GetIO().MousePos;
    v.mark = dropArea(a, channel, whole, nfchain::insertAt(L, mp.x - c0.x, mp.y - c0.y));
    if (v.mark >= 0) {
      const ImRect r = n > 0 ? at(nfchain::dropMark(L, v.mark)) : ImRect(c0.x - 6, c0.y, c0.x - 4, c0.y + chainH);
      dl->AddRectFilled(r.Min, r.Max, P.hot);
    }
  }

  c = a.doc.song().channel(channel);
  if (c && wellH > 0 && inWindow && v.sel >= 0) {
    ImGui::SetCursorScreenPos(ImVec2(c0.x, c0.y + chainH + 8));
    if (flatButton(i18n::N_("Open settings"), i18n::N_("The chosen effect's settings, in a window of their own"))) openNoteFxWindow(a, channel, v.sel);
    gsf::live::item("open");
    gDrawn.editorSeen = ImGui::IsItemVisible();
  } else if (c && wellH > 0 && v.sel >= 0 && v.sel < static_cast<int>(c->noteFx.size())) {
    const ImVec2 w0(c0.x, c0.y + chainH + 8), w1(c0.x + edW + 2 * kWellPad, w0.y + wellH);
    dl->AddRectFilled(w0, w1, theme::trackFill(P), theme::radius());
    dl->AddRect(w0, w1, theme::mix(P.surface800, P.text, 0.07f), theme::radius());
    ImGui::SetCursorScreenPos(ImVec2(w0.x + kWellPad, w0.y + kWellPad));
    const int from = skin::light::inkPassBegin();  // K-457: the editors take the Light text pass like every other editor
    ImGui::BeginGroup();
    drawNoteFxEditor(a, channel, v.sel, edW);
    ImGui::EndGroup();
    skin::light::inkPassEnd(from);
    v.editorH = gDrawn.high = std::ceil(ImGui::GetItemRectSize().y);
    const ImRect view = ImGui::GetCurrentWindow()->ClipRect;
    gDrawn.editorSeen = std::min(view.Max.y, w1.y) - std::max(view.Min.y, w0.y) >= std::min(200.0f, wellH * 0.5f);
  }
  if (v.show > 0 && !rows) {
    --v.show;
    bringIntoView(o.y, bottom);
  }
  ImGui::SetCursorScreenPos(o);
  ImGui::Dummy(ImVec2(std::floor(width), bottom - o.y));
  ImGui::PopID();
}
}  // namespace

void drawNoteFxCard(App& a, ObjectId channel, float width, bool framed) { drawChain(a, channel, width, framed ? Form::Card : Form::Module); }

// ---------------------------------------------------------------- the Device chain's card: the list alone

float drawNoteFxRows(App& a, ObjectId channel, float width) {
  const float y = ImGui::GetCursorScreenPos().y;
  drawChain(a, channel, width, Form::Rows);
  return ImGui::GetItemRectSize().y > 0 ? ImGui::GetItemRectMax().y - y : 0.0f;
}

void noteFxAddPopup(App& a, ObjectId channel, ImVec2 b0, ImVec2 b1) { pickerPopup(a, channel, b0, b1); }

void drawNoteFxDevRows(App& a) {  // (dev: "notefx rows <width>")
  if (gDevRows <= 0) return;
  ImGui::SetNextWindowPos(ImVec2(ImGui::GetMainViewport()->Pos.x + 300, ImGui::GetMainViewport()->Pos.y + 200));
  if (ImGui::Begin("Note effect rows", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoDecoration))
    drawNoteFxRows(a, a.selChannel, gDevRows);
  ImGui::End();
}

// Dev: "notefx state <tag>": the card drawn last (arrangement, width, chain with '-' on a switched-off effect, the chosen
// one, whether its editor shows, the undo position, names cut short); "notefx add <type>": as the picker adds it to the
// channel window's channel.
bool noteFxChainDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) {
  if (cmd != "notefx" || args.empty()) return false;
  const ObjectId ch = gDrawn.channel;
  if (args[0] == "add" && args.size() > 1) {
    addNoteFxTo(a, a.settingsChannel != kNoId ? a.settingsChannel : a.selChannel, args[1]);
    return true;
  }
  if (args[0] == "rows") {  // rows <width>: the Device chain's list in a window of its own (0: none)
    gDevRows = args.size() > 1 ? static_cast<float>(std::atof(args[1].c_str())) : 0;
    return true;
  }
  if (args[0] == "select" && args.size() > 1) {  // select <channel index>: the channel the Device chain follows
    const auto& chs = a.doc.song().channels;
    if (const size_t i = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str()))); i < chs.size()) a.selChannel = chs[i].id;
    return true;
  }
  if (args[0] != "state") return false;
  std::string chain;
  if (const Channel* c = a.doc.song().channel(ch))
    for (size_t k = 0; k < c->noteFx.size(); ++k) chain += (k ? " " : "") + c->noteFx[k].type.substr(3) + (c->noteFxOn(k) ? "" : "-");
  std::printf("notefx %s: %s card %.0f of %.0f chain \"%s\" sel %d editor %d undo %zu cut %d high %.0f\n", args.size() > 1 ? args[1].c_str() : "-", gDrawn.arrange, static_cast<double>(gDrawn.width), static_cast<double>(gDrawn.room),
              chain.c_str(), viewOf(ch).sel, gDrawn.editorSeen ? 1 : 0, static_cast<size_t>(a.doc.history().position()), gDrawn.cut, static_cast<double>(gDrawn.high));
  std::fflush(stdout);
  return true;
}

}  // namespace gl::packs::modulation
