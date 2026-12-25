// Gridline: K-16: favourite plugins in the pickers. See PluginFavsUi.h.
#include "PluginFavsUi.h"
#include "A11yTree.h"
#include "PluginIcons.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/ClampSafe.h"
#include "../core/CommandPalette.h"
#include "../core/GsfHelp.h"
#include "../core/I18n.h"
#include "../core/InstrumentGuide.h"
#include "../core/PickerPlace.h"
#include "../host/HostedPlugins.h"
#include "../host/PluginGroups.h"
#include "../host/PluginPrefs.h"
#include "../host/PluginScan.h"
#include "App.h"
#include "BrowserUi.h"
#include "CollabUi.h"
#include "GsfLive.h"
#include "Theme.h"
#include "Widgets.h"
#include "imgui_hooks/ImGuiItemHook.h"

namespace gl::favui {

using theme::pal;

namespace {
bool byName(const PluginInfo* x, const PluginInfo* y) { return x->name < y->name; }

// K-630: the plugin rows of the list drawn last (the open list's height, and the dev check "pickrows").
struct ListRow {
  const PluginInfo* plugin = nullptr;
  ImRect icon, text;
  float bottom = 0;  // the row's lower edge from the list's top, unscrolled
  float off = 0;     // the icon's middle below the middle of the name's capitals (one-line rows)
};
struct ListState {
  int frame = -1;
  ImGuiID window = 0;
  ImRect clip, popup, button;
  std::vector<ListRow> rows;
} gList;
struct AddPopup {  // the open add popup (one at a time)
  ImGuiID id = 0;
  int frame = -10, drawn = 0;
  float fit = 0, full = 0, max = 0;
} gAdd;
bool gAdding = false;  // between beginAddPopup and endAddPopup

// K-639: the middle of the capitals of a line whose top is `top`: what an icon beside it is centred on (the line's own
// middle lies higher, since it leaves room for the accents above and less below).
float capsMiddle(float top) {
  ImFontBaked* b = ImGui::GetFontBaked();
  const ImFontGlyph* h = b ? b->FindGlyph('H') : nullptr;
  if (!h || b->Size <= 0) return top + ImGui::GetTextLineHeight() * 0.5f;
  return top + (h->Y0 + h->Y1) * 0.5f * ImGui::GetFontSize() / b->Size;
}

void noteRow(const PluginInfo& p, const ImRect& icon, const ImRect& text, float bottom, float off) {
  const ImGuiWindow* w = ImGui::GetCurrentWindow();
  if (gList.frame != ImGui::GetFrameCount() || gList.window != w->ID) {
    gList.frame = ImGui::GetFrameCount();
    gList.window = w->ID;
    gList.clip = w->InnerClipRect;
    gList.popup = w->RootWindow->Rect();
    gList.rows.clear();
  }
  gList.rows.push_back({&p, icon, text, bottom - w->Pos.y + w->Scroll.y, off});
}
}  // namespace

void drawRowStar(ImDrawList* dl, ImVec2 c, bool favourite, bool rowHovered, bool starHovered) {
  const auto& P = pal();
  if (!favourite && !rowHovered) return;
  if (starHovered) dl->AddCircleFilled(c, 8.0f, theme::withAlpha(P.surface950, 0.55f), 16);
  const ImU32 col = favourite ? P.hot : starHovered ? P.text : P.textFaint;
  browserui::drawStar(dl, c, 5.0f, col, favourite);
}

namespace {
// K-551: the picker rows of each window as last drawn: where each row ends, as the height of the window that ends there
// at rest (scroll 0), and what the window's clip cut of them.
struct RowList {
  ImGuiID win = 0;
  int frame = -1;
  ImGuiWindow* w = nullptr;
  ImVec4 clip{};
  std::vector<float> ends;
  int iconCut = 0, sliced = 0;
  float inset = 0.0f;  // the icons' distance from the left edge of the popup
  float icon = 0.0f, high = 0.0f;  // where the icons and the rows' highlights begin
};
std::vector<RowList> gRows;
struct { int frame = -1; ImVec2 r0{}; float text = 0.0f; } gEmpty;  // the "(empty)" row as last drawn
int gSearching = -1;                // the last frame a search field held text
std::vector<ImGuiID> gMenuOpen;     // the picker submenus being drawn

void noteRow(ImDrawList* dl, ImVec2 r0, ImVec2 r1, float iconX0) {
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  const int now = ImGui::GetFrameCount();
  auto it = std::find_if(gRows.begin(), gRows.end(), [&](const RowList& l) { return l.win == w->ID; });
  if (it == gRows.end()) it = gRows.insert(gRows.end(), RowList{});
  if (it->frame != now) it->win = w->ID, it->frame = now, it->ends.clear(), it->iconCut = it->sliced = 0;
  const ImVec2 c0 = dl->GetClipRectMin(), c1 = dl->GetClipRectMax();
  it->w = w, it->clip = ImVec4(c0.x, c0.y, c1.x, c1.y);
  it->inset = iconX0 - ((w->Flags & ImGuiWindowFlags_ChildWindow) && w->ParentWindow ? w->ParentWindow->Pos.x : w->Pos.x);
  it->icon = iconX0, it->high = r0.x;
  it->ends.push_back(r1.y + w->Scroll.y - w->Pos.y);
  if (r1.y <= c0.y || r0.y >= c1.y) return;  // scrolled out of view
  if (iconX0 < c0.x - 0.01f) ++it->iconCut;
  if (r0.y < c1.y - 1.0f && r1.y > c1.y + 1.0f) ++it->sliced;
}
}  // namespace

static std::string devLastListReport();

std::string devRowsReport() {
  std::string out;
  for (const RowList& l : gRows) {
    if (l.frame < ImGui::GetFrameCount() - 1) continue;
    char b[320];
    std::snprintf(b, sizeof b, "pickrows %s %.0f %.0f %.0f %.0f clip %.0f %.0f %.0f %.0f scroll %.0f of %.0f rows %zu iconcut %d sliced %d inset %.0f icon %.1f highlight %.1f\n", l.w->Name,
                  l.w->Pos.x, l.w->Pos.y, l.w->Pos.x + l.w->Size.x, l.w->Pos.y + l.w->Size.y, l.clip.x, l.clip.y, l.clip.z, l.clip.w, l.w->Scroll.y,
                  l.w->ScrollMax.y, l.ends.size(), l.iconCut, l.sliced, static_cast<double>(l.inset), static_cast<double>(l.icon), static_cast<double>(l.high));
    out += b;
  }
  if (gEmpty.frame >= ImGui::GetFrameCount() - 1) {
    char b[160];
    std::snprintf(b, sizeof b, "pickempty highlight %.1f top %.1f text %.1f\n", static_cast<double>(gEmpty.r0.x), static_cast<double>(gEmpty.r0.y),
                  static_cast<double>(gEmpty.text));
    out += b;
  }
  return out + devLastListReport() + "pickrows end\n";
}

// Where a list of the button b0..b1 opens from the current window, and how tall it may be there (pickplace::under).
static pickplace::Place placeUnder(ImVec2 b0, ImVec2 b1, float w, float h) {
  ImGuiWindow* host = ImGui::GetCurrentWindow();
  const ImRect room = ImGui::GetPopupAllowedExtentRect(host);
  // (`room` is the whole screen where windows may leave Gridline's own; the list does so only when it has no room inside)
  const ImVec2 safe = ImGui::GetStyle().DisplaySafeAreaPadding;
  ImRect win = host->Viewport->GetMainRect();
  win.Expand(ImVec2(-safe.x, -safe.y));
  return pickplace::under({b0.x, b0.y, b1.x, b1.y}, w, h, {win.Min.x, win.Min.y, win.Max.x, win.Max.y}, {room.Min.x, room.Min.y, room.Max.x, room.Max.y});
}

// K-631: the chain's add lists give the effect with branches a line of its own, by what it does.
static const char* junctionLine() { return i18n::tr("Junction (branches)"); }
static bool gAddList = false;  // inside addList
static const char* lineOf(const PluginInfo& p) { return gAddList && p.type == "gl.patcherfx" ? junctionLine() : nullptr; }

float rowListWidth(PluginKind kind) {
  App& a = app();
  const ImGuiStyle& st = ImGui::GetStyle();
  const float lineH = ImGui::GetTextLineHeight();
  const float starW = std::round(lineH + theme::kS2), iconW = std::min(14.0f, std::floor(lineH)) + theme::kS2;
  float w = 220.0f;  // the search field's own minimum
  auto row = [&](const PluginInfo& p, const char* detail) {
    float r = iconW + ImGui::CalcTextSize(p.name.c_str()).x + starW + theme::kS2;
    if (detail && *detail) r += a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, detail).x + theme::kS4;
    w = std::max(w, r);
  };
  auto heading = [&](const char* t) {
    w = std::max(w, a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, t).x);
    w = std::max(w, ImGui::CalcTextSize(ui::SectionHeading(t).c_str()).x);  // (Smooth's forms draw headings in sentence case)
  };
  heading(i18n::tr("Favourites"));
  for (const PluginInfo* p : favouritesOfKind(kind)) row(*p, nullptr);
  for (const CatalogGroup& g : catalogGroups(kind)) {
    heading(i18n::tr(g.category.c_str()));
    for (const PluginInfo* p : g.items) row(*p, nullptr);
  }
  if (kind == PluginKind::Effect) w = std::max(w, iconW + ImGui::CalcTextSize(junctionLine()).x + starW + theme::kS2);
  heading(i18n::tr("Installed"));
  for (const PluginInfo* p : installedOfKind(kind)) {
    std::string fmt, uid;
    const host::Format* f = host::splitType(p->type, fmt, uid) ? host::findFormat(fmt) : nullptr;
    row(*p, f ? f->label : nullptr);
  }
  return std::ceil(w + 2 * st.WindowPadding.x + st.ScrollbarSize + 2 * st.WindowBorderSize);
}

float wholeRowsHeight(float room) {
  const ImGuiWindow* w = ImGui::GetCurrentWindow();
  const float content = ImGui::GetCursorScreenPos().y + w->Scroll.y - w->Pos.y - ImGui::GetStyle().ItemSpacing.y + w->WindowPadding.y;
  if (content <= room) return room;  // the whole list shows
  float h = room;
  for (const RowList& l : gRows)
    if (l.win == w->ID && l.frame == ImGui::GetFrameCount()) h = pickplace::wholeRows(l.ends, room);
  // (the frame's own line goes below the row, not on it)
  return std::min(room, std::ceil(h) + ImGui::GetStyle().WindowBorderSize);
}

namespace {
// The room a list has in the window, a small margin kept at its top and bottom.
float listRoom() { return ImGui::GetWindowViewport()->WorkSize.y - 2.0f * theme::kS1; }
struct Popup {
  ImGuiID id = 0;
  int frame = -1;
  float max = 0.0f;   // this frame's tallest height
  float room = 0.0f;  // what its place has for it
  float held = 0.0f;  // the height the list opened with, kept while a search shortens it
  bool searching = false;
} gPopup;
std::map<ImGuiID, float> gMenuH;  // by the submenu's window
}  // namespace

namespace {
bool rowPopup(const char* id, PluginKind kind, const ImVec2* b0, const ImVec2* b1) {
  if (!ImGui::IsPopupOpen(id)) return false;
  const ImGuiID pid = ImGui::GetID(id);
  const int now = ImGui::GetFrameCount();
  if (gPopup.id != pid || gPopup.frame < now - 1) gPopup = Popup{pid, now, 0.0f, 0.0f, 0.0f, false};
  gPopup.frame = now;
  const float w = std::min(rowListWidth(kind), ImGui::GetWindowViewport()->WorkSize.x - 2.0f * theme::kS1);
  gPopup.room = listRoom();
  if (b0) {
    gPopup.room = placeUnder(*b0, *b1, w, gPopup.room).h;
    const pickplace::At at = placeUnder(*b0, *b1, w, gPopup.held > 0.0f ? std::min(gPopup.held, gPopup.room) : gPopup.room).at;
    ImGui::SetNextWindowPos(ImVec2(std::round(at.x), std::round(at.y)));
    gList.button = ImRect(*b0, *b1);
  }
  const float top = gPopup.max > 0.0f ? std::min(gPopup.max, gPopup.room) : gPopup.room;
  ImGui::SetNextWindowSizeConstraints(ImVec2(w, gPopup.searching ? std::min(gPopup.held, top) : 0.0f), ImVec2(w, top));
  return ImGui::BeginPopup(id);
}
}  // namespace

bool beginRowPopup(const char* id, PluginKind kind) { return rowPopup(id, kind, nullptr, nullptr); }
bool beginRowPopup(const char* id, PluginKind kind, ImVec2 b0, ImVec2 b1) { return rowPopup(id, kind, &b0, &b1); }

void endRowPopup() {
  const bool searching = gSearching == ImGui::GetFrameCount();
  if (!searching) gPopup.held = ImGui::GetWindowSize().y;
  // (a search's rows end elsewhere: the held height comes down to the last whole one of them)
  gPopup.max = wholeRowsHeight(searching && gPopup.held > 0.0f ? gPopup.held : gPopup.room);
  gPopup.searching = searching;
  ImGui::EndPopup();
}

bool beginRowMenu(const char* label) {
  const ImGuiID id = ImGui::GetID(label);
  const auto it = gMenuH.find(id);
  // (at most the room ImGui's own menus keep from the window's edges)
  const float room = ImGui::GetWindowViewport()->WorkSize.y - 2.0f * ImGui::GetStyle().DisplaySafeAreaPadding.y;
  ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, it != gMenuH.end() ? std::min(it->second, room) : room));
  if (!ImGui::BeginMenu(label)) return false;
  gMenuOpen.push_back(id);
  return true;
}

void endRowMenu() {
  const ImGuiID id = gMenuOpen.back();
  gMenuOpen.pop_back();
  gMenuH[id] = wholeRowsHeight(ImGui::GetWindowViewport()->WorkSize.y - 2.0f * ImGui::GetStyle().DisplaySafeAreaPadding.y);
  ImGui::EndMenu();
}

namespace {
// A row's highlight and click area: from the column its list's search field and headings begin on to the right edge
// (a plain Selectable begins half an item gap further left).
bool rowArea(const char* id, bool current, float minW, float h = 0.0f) {
  const ImGuiStyle& st = ImGui::GetStyle();
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, st.ItemSpacing.y));
  const bool clicked = ImGui::Selectable(id, current, ImGuiSelectableFlags_SpanAvailWidth, ImVec2(minW, h));
  ImGui::PopStyleVar();
  return clicked;
}
// The plugin icon's column in front of a row's name.
float iconSize() { return std::min(14.0f, std::floor(ImGui::GetTextLineHeight())); }
}  // namespace

bool emptyRow(bool current) {
  const char* t = i18n::tr("(empty)");
  const float in = iconSize() + theme::kS2;
  const bool clicked = rowArea("##empty", current, in + ImGui::CalcTextSize(t).x);
  if (a11ytree::collecting()) {  // K-475: the row is drawn by hand; its text
    a11ytree::node(a11y::Role::MenuItem, t);
    if (current) a11ytree::states(a11y::state::Selected);
  }
  const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
  gEmpty.frame = ImGui::GetFrameCount(), gEmpty.r0 = r0, gEmpty.text = r0.x + in;
  ImGui::GetWindowDrawList()->AddText(ImVec2(gEmpty.text, std::round((r0.y + r1.y - ImGui::GetTextLineHeight()) * 0.5f)), pal().text, t);
  return clicked;
}

std::string aboutLine(const PluginInfo& p) {
  if (isHostedType(p.type)) return {};
  const std::string id = "plugin[" + p.type + "]";
  const gsf::help::Topic* t = gsf::live::topics().find(id);
  return t ? i18n::trHelp(id, t->summary) : std::string();
}

bool pickerRow(const PluginInfo& p, bool current, const char* detail, const char* about, const char* label) {
  const char* name = label ? label : p.name.c_str();
  const auto& P = pal();
  App& a = app();
  ImGui::PushID(p.type.c_str());
  const float lineH = ImGui::GetTextLineHeight();
  const float starW = std::round(lineH + theme::kS2);
  const bool hasDetail = detail && *detail;
  const float detailFs = theme::kFontLabel;
  const float detW = hasDetail ? a.fontMono->CalcTextSizeA(detailFs, 1e9f, 0, detail).x : 0.0f;
  const float nameW = ImGui::CalcTextSize(name).x;
  // K-450: the plugin's icon in front of its name (a column kept for every row, so names line up).
  const float iconSz = about && *about ? 20.0f : iconSize();
  const float iconW = iconSz + theme::kS2;
  const float x0 = ImGui::GetCursorScreenPos().x;  // the icons start where the headings and the search field do
  const float minW = iconW + nameW + (hasDetail ? detW + theme::kS4 : 0.0f) + starW + theme::kS2;
  const bool two = about && *about;
  ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
  const bool clicked = rowArea("##pick", current, two ? 0.0f : minW, two ? lineH + 2 + theme::kFontLabel + 4 : 0.0f);
  ImGui::PopItemFlag();
  if (!isHostedType(p.type)) gsf::live::autoItem("pick", {}, "#type:" + p.type);
  const bool hov = ImGui::IsItemHovered();
  if (a11ytree::collecting()) {  // K-475: the row is drawn by hand; its shown name and line or detail
    std::string value = two ? about : detail ? detail : "";
    if (host::isFavourite(p.type)) value += std::string(value.empty() ? "" : ", ") + i18n::tr("Favourite");  // its star
    a11ytree::node(a11y::Role::MenuItem, name, value);
    if (current) a11ytree::states(a11y::state::Selected);
  }
  const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
  if (label) imhook::noteDevLabel(label, r0, r1);
  const bool fav = host::isFavourite(p.type);
  const bool starHov = hov && ImGui::GetIO().MousePos.x >= r1.x - starW;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  noteRow(dl, r0, r1, r0.x);
  const float ty = std::round((r0.y + r1.y - lineH - (two ? 2 + theme::kFontLabel : 0.0f)) * 0.5f);
  const float cy = std::round(two ? (r0.y + r1.y) * 0.5f : capsMiddle(ty));
  noteRow(p, ImRect(x0, cy - iconSz * 0.5f, x0 + iconSz, cy + iconSz * 0.5f), ImRect(x0 + iconW, ty, x0 + iconW + nameW, ty + lineH), r1.y, two ? 0.0f : cy - capsMiddle(ty));
  if (!ui::drawPluginIcon(dl, p.type, ImVec2(x0 + iconSz * 0.5f, cy), iconSz, ui::PluginIconSurface::Menu))
    ui::notePluginIconFallback(p.type, ui::PluginIconSurface::Menu);
  dl->AddText(ImVec2(x0 + iconW, ty), current ? P.hot : P.text, name);
  bool cut = false;
  if (two) {
    const float room = r1.x - starW - 4 - (x0 + iconW);
    cut = a.fontRegular->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, about).x > room;
    theme::textEllipsis(dl, a.fontRegular, theme::kFontLabel, ImVec2(x0 + iconW, ty + lineH + 1), room, P.textDim, about);
  }
  if (hasDetail) {
    const float dx = std::round(r1.x - starW - detW - theme::kS1);
    if (dx > x0 + iconW + nameW + theme::kS2)
      dl->AddText(a.fontMono, detailFs, ImVec2(dx, std::round((r0.y + r1.y - detailFs) * 0.5f)), P.textFaint, detail);
  }
  drawRowStar(dl, ImVec2(std::round(r1.x - starW * 0.5f), cy), fav, hov, starHov);
  if (starHov) {
    ui::Hint(fav ? "Remove from favourites" : "Add to favourites (starred plugins are listed first, in every picker and the browser)");
    ui::Tooltip(fav ? "Remove from favourites" : "Add to favourites");
  } else if (hov) {
    if (cut) ImGui::SetItemTooltip("%s", about);
    // GitHub #73: an instrument's line from the instrument guide (its kind of engine, what it is good for).
    const std::string line = p.kind == PluginKind::Generator ? guide::shortLine(p.type) : std::string();
    ui::Hint(p.name + " \xC2\xB7 " + (line.empty() ? p.category : line) + "   (click the star to keep it at the top of the pickers)");
  }
  bool picked = false;
  if (clicked) {
    if (starHov) {
      host::setFavourite(p.type, !fav);
    } else {
      picked = true;
      ImGui::ClosePopupsExceptModals();
    }
  }
  ImGui::PopID();
  return picked;
}

std::vector<const PluginInfo*> installedOfKind(PluginKind kind) {
  App& a = app();
  std::vector<const PluginInfo*> out;
  for (const PluginInfo* p : dynamicPlugins()) {
    if (p->kind != kind) continue;
    std::string fmt, uid;
    if (host::splitType(p->type, fmt, uid) && !host::formatEnabled(fmt)) continue;
    if (!host::listedInBrowser(p->type)) continue;  // J-147: one format per plugin
    if (!collabui::pluginAllowed(a, p->type)) continue;  // J-111
    out.push_back(p);
  }
  std::sort(out.begin(), out.end(), byName);
  return out;
}

std::vector<const PluginInfo*> favouritesOfKind(PluginKind kind) {
  const host::PluginPrefs prefs = host::pluginPrefs();
  std::vector<const PluginInfo*> out;
  for (const auto& p : pluginCatalog())
    if (p.kind == kind && !p.hidden && prefs.favourites.count(p.type)) out.push_back(&p);
  for (const PluginInfo* p : installedOfKind(kind))
    if (prefs.favourites.count(p->type)) out.push_back(p);
  std::sort(out.begin(), out.end(), byName);
  return out;
}

bool beginAddPopup(const char* id, ImVec2 b0, ImVec2 b1, ImVec2 list) {
  ImGuiWindow* host = ImGui::GetCurrentWindow();
  const ImGuiID pid = host->GetID(id);
  if (!ImGui::IsPopupOpen(pid, ImGuiPopupFlags_None)) return ImGui::BeginPopup(id);  // (closed: false)
  const ImVec2 pad = ImGui::GetStyle().WindowPadding;
  const ImVec2 size(list.x + 2 * pad.x, list.y + 2 * pad.y);
  list.y = placeUnder(b0, b1, size.x, size.y).h - 2 * pad.y;
  // `fit`: the height that ended under a whole row last frame. The popup keeps the height it opened with (its second
  // frame's) while a search changes the rows, and the list inside ends at a whole one.
  AddPopup& A = gAdd;
  const int now = ImGui::GetFrameCount();
  if (A.id != pid || now - A.frame > 1) A = {pid, now, 0, list.y, list.y, list.y};
  if (now != A.frame) ++A.drawn;
  A.frame = now;
  if (A.drawn <= 2) A.full = std::min(A.fit, list.y);
  const float full = A.full, h = std::min(A.fit, full);
  const pickplace::At at = placeUnder(b0, b1, size.x, full + 2 * pad.y).at;
  ImGui::SetNextWindowPos(ImVec2(std::round(at.x), std::round(at.y)));
  if (!ImGui::BeginPopup(id)) return false;
  gList.button = ImRect(b0, b1);
  // (a margin of half an item gap around the rows, the headings and the search field)
  const float side = std::ceil(ImGui::GetStyle().ItemSpacing.x * 0.5f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(side, 0));
  ImGui::BeginChild("##list", ImVec2(list.x, h), ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);  // (the keys reach the rows: K-630)
  ImGui::PopStyleVar();
  gAdding = true;
  return true;
}

float addListWidth(PluginKind kind, float least, float most) {
  App& a = app();
  float w = 0;
  for (const CatalogGroup& g : catalogGroups(kind))
    for (const PluginInfo* p : g.items) w = std::max(w, a.fontRegular->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, aboutLine(*p).c_str()).x);
  // (icon, its gap, the star's place, the paddings: as pickerRow sets them)
  return clampSafe(std::ceil(w + 20 + theme::kS2 + ImGui::GetTextLineHeight() + theme::kS2 + 4 + 2 * ImGui::GetStyle().ItemSpacing.x), least, most);
}

void endAddPopup() {
  const ImGuiWindow* w = ImGui::GetCurrentWindow();
  if (gAdding && gList.window == w->ID && gList.frame == ImGui::GetFrameCount() && w->Scroll.y <= 0) {
    std::vector<float> bottoms;
    bottoms.reserve(gList.rows.size());
    for (const ListRow& r : gList.rows) bottoms.push_back(r.bottom);
    gAdd.fit = pickplace::wholeRows(bottoms, gAdd.drawn < 2 ? gAdd.max : gAdd.full);
  }
  gAdding = false;
  ImGui::EndChild();
  if (const float rest = gAdd.full - ImGui::GetItemRectSize().y; rest > 0) {  // (a shorter list: the popup stays as high)
    ImGui::SameLine(0, 0);
    ImGui::Dummy(ImVec2(0, gAdd.full));
  }
  ImGui::EndPopup();
}

namespace {
struct DevSearch {
  int frame = -1;
  ImVec2 min{}, max{};
  bool active = false;
  float rows = 0;
} gDevSearch;
}  // namespace

std::string devSearchReport() {
  char line[200];
  std::snprintf(line, sizeof line, "plugsearch frame %d x0 %.0f y0 %.0f x1 %.0f y1 %.0f active %d rows %.0f\n", gDevSearch.frame,
                gDevSearch.min.x, gDevSearch.min.y, gDevSearch.max.x, gDevSearch.max.y, gDevSearch.active ? 1 : 0, gDevSearch.rows);
  return line;
}

static std::string devLastListReport() {
  char line[320];
  const auto n = [](float v) { return static_cast<double>(v); };
  const ListState& L = gList;
  std::snprintf(line, sizeof line, "pickrows frame %d list %.1f %.1f %.1f %.1f popup %.1f %.1f %.1f %.1f button %.1f %.1f %.1f %.1f\n", L.frame,
                n(L.clip.Min.x), n(L.clip.Min.y), n(L.clip.Max.x), n(L.clip.Max.y), n(L.popup.Min.x), n(L.popup.Min.y), n(L.popup.Max.x), n(L.popup.Max.y),
                n(L.button.Min.x), n(L.button.Min.y), n(L.button.Max.x), n(L.button.Max.y));
  std::string out = line;
  int shown = 0, cutIcons = 0, cutNames = 0;
  float high = 0, low = 0;  // the icons' middles above and below their names' (px)
  for (const ListRow& r : L.rows) {
    if (!r.text.Overlaps(L.clip)) continue;
    ++shown;
    high = std::max(high, -r.off), low = std::max(low, r.off);
    if (r.icon.Min.x < L.clip.Min.x || r.icon.Max.x > L.clip.Max.x) ++cutIcons;
    if (r.text.Min.y < L.clip.Min.y || r.text.Max.y > L.clip.Max.y || r.text.Max.x > L.clip.Max.x) ++cutNames;
  }
  std::snprintf(line, sizeof line, "pickrows shown %d of %d cut icons %d cut names %d covers button %d icons high %.2f low %.2f\n", shown, static_cast<int>(L.rows.size()), cutIcons,
                cutNames, L.popup.Overlaps(L.button) ? 1 : 0, n(high), n(low));
  return out + line;
}

// The search field at the top of a picker: while it holds text, the menu lists the matching plugins
// (built-in and installed, best first) instead of its folders. Enter picks the first one.
bool searchField(PluginKind kind, const std::function<void(const std::string&)>& pick, const std::string& current, bool inMenu) {
  // K-475: a menu read unseen (for a screen reader, the command search, the macOS menu bar) lists its folders; its window is new
  // each time, which emptied the text typed in the picker that is open meanwhile.
  if (imhook::menuWalker()) return false;
  static char buf[2][96] = {};
  char* q = buf[kind == PluginKind::Effect ? 1 : 0];
  if (ImGui::IsWindowAppearing()) {
    q[0] = 0;
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::SetNextItemWidth(std::max(220.0f, ImGui::GetContentRegionAvail().x));
  // (its grey text is drawn here, 2 px right of ImGui's place for it: the text cursor stood on its first letter)
  const bool enter = ImGui::InputTextWithHint("##plugsearch", "", q, sizeof buf[0], ImGuiInputTextFlags_EnterReturnsTrue);
  if (a11ytree::collecting())  // (ImGui's own grey text named it for a screen reader)
    a11ytree::node(a11y::Role::TextField, kind == PluginKind::Effect ? i18n::tr("Search effects") : i18n::tr("Search instruments"), q);
  if (!q[0]) {
    const ImVec2 f0 = ImGui::GetItemRectMin(), pad = ImGui::GetStyle().FramePadding;
    ImGui::GetWindowDrawList()->AddText(ImVec2(f0.x + pad.x + 2, f0.y + pad.y), ImGui::GetColorU32(ImGuiCol_TextDisabled),
                                        kind == PluginKind::Effect ? i18n::tr("Search effects") : i18n::tr("Search instruments"));
  }
  if (ImGui::IsItemHovered()) ui::Hint("Type to find a plugin by name, category or format \xC2\xB7 Enter picks the first match");
  // Escape in the field (which holds the keyboard while the picker is open) closes the picker, so it
  // is not a first press that only empties the field.
  if (ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
  gDevSearch.frame = ImGui::GetFrameCount();
  gDevSearch.min = ImGui::GetItemRectMin();
  gDevSearch.max = ImGui::GetItemRectMax();
  gDevSearch.active = ImGui::IsItemActive();
  gDevSearch.rows = ImGui::GetCursorScreenPos().y;
  if (!q[0]) return false;
  gSearching = ImGui::GetFrameCount();
  std::vector<const PluginInfo*> all;
  for (const auto& p : pluginCatalog())
    if (p.kind == kind && !p.hidden) all.push_back(&p);
  for (const PluginInfo* p : installedOfKind(kind)) all.push_back(p);
  std::vector<cmdpal::Entry> rows;
  rows.reserve(all.size());
  for (const PluginInfo* p : all) {
    cmdpal::Entry e;
    e.kind = cmdpal::Kind::Plugin;
    e.label = p->name;
    e.path = p->category;
    if (const char* line = lineOf(*p)) e.label = line, e.alias = p->name;
    std::string fmt, uid;
    if (const host::Format* f = host::splitType(p->type, fmt, uid) ? host::findFormat(fmt) : nullptr) e.alias = f->label;
    e.order = static_cast<int>(rows.size());
    rows.push_back(std::move(e));
  }
  const std::vector<cmdpal::Ranked> found = cmdpal::rank(rows, q, {});
  ImGui::Separator();
  if (found.empty()) ImGui::TextDisabled("%s", i18n::tr("No plugin matches"));
  int shown = 0;
  // K-551: in a menu the matches scroll in a list of their own, as many whole rows as the window has room for (the
  // menu itself would be cut at the window's edge)
  const float rowH = ImGui::GetTextLineHeightWithSpacing(), gap = ImGui::GetStyle().ItemSpacing.x;
  const ImGuiViewport* vp = ImGui::GetWindowViewport();
  ImGuiWindow* win = ImGui::GetCurrentWindow();
  static struct {
    ImGuiID win = 0;
    int frame = -1;
    float end = 0.0f;  // where the list ended in the window's content
  } last;
  // (what the menu lists under the matches: measured last frame, a few rows on the first)
  const float under = last.win == win->ID && last.frame == ImGui::GetFrameCount() - 1 ? std::max(0.0f, win->ContentSize.y - last.end) : 6.0f * rowH;
  const float bottom = vp->WorkPos.y + vp->WorkSize.y - theme::kS1;
  const float room = bottom - ImGui::GetCursorScreenPos().y - under - ImGui::GetStyle().WindowPadding.y;
  const int n = std::min(60, static_cast<int>(found.size())), least = std::min(n, 8);
  int fit = static_cast<int>(room / rowH);
  if (inMenu && fit < least) {  // opened low in the window: the menu moves up for a few rows
    ImGui::SetWindowPos(ImVec2(win->Pos.x, std::max(vp->WorkPos.y + theme::kS1, win->Pos.y - static_cast<float>(least - fit) * rowH)));
    fit = least;
  }
  const bool boxed = inMenu && n > fit;
  if (boxed) {
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() - gap);  // (the list's clip is wider than its rows)
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(gap, std::floor(ImGui::GetStyle().ItemSpacing.y * 0.5f)));
    ImGui::BeginChild("##found", ImVec2(rowListWidth(kind), static_cast<float>(fit) * rowH), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
  }
  for (const cmdpal::Ranked& r : found) {
    if (++shown > 60) break;
    const PluginInfo* p = all[static_cast<size_t>(r.index)];
    std::string fmt, uid;
    const host::Format* f = host::splitType(p->type, fmt, uid) ? host::findFormat(fmt) : nullptr;
    if (pickerRow(*p, p->type == current, f ? f->label : i18n::tr(p->category.c_str()), nullptr, lineOf(*p))) pick(p->type);
  }
  if (boxed) ImGui::EndChild();
  last.win = win->ID, last.frame = ImGui::GetFrameCount();
  last.end = ImGui::GetCursorScreenPos().y - win->Pos.y + win->Scroll.y - win->WindowPadding.y;
  if (enter && !found.empty()) {
    pick(all[static_cast<size_t>(found.front().index)]->type);
    ImGui::ClosePopupsExceptModals();
  }
  return true;
}

bool addList(PluginKind kind, const std::function<void(const std::string&)>& pick) {
  // (a short list needs no search and no headings)
  const auto groups = catalogGroups(kind);
  size_t count = installedOfKind(kind).size();
  for (const CatalogGroup& g : groups) count += g.items.size();
  const bool isLong = count > 12;
  gAddList = true;
  const bool searching = isLong && searchField(kind, pick, "");
  gAddList = false;
  if (searching) return false;
  const PluginInfo* junction = kind == PluginKind::Effect ? findPlugin("gl.patcherfx") : nullptr;
  if (junction && pickerRow(*junction, false, nullptr, nullptr, junctionLine())) pick(junction->type);
  if (junction) ImGui::Spacing();
  const auto group = [&](const char* title, const char* id, const std::vector<const PluginInfo*>& items) {
    if (items.empty()) return;
    if (title) ui::Label(title);
    ImGui::PushID(id);
    for (const PluginInfo* p : items) {
      if (p == junction) continue;
      std::string fmt, uid;
      const host::Format* f = host::splitType(p->type, fmt, uid) ? host::findFormat(fmt) : nullptr;
      // (a note effect says under its name what it does)
      if (pickerRow(*p, false, f ? f->label : nullptr, kind == PluginKind::NoteFx ? aboutLine(*p).c_str() : nullptr)) pick(p->type);
    }
    ImGui::PopID();
    if (title) ImGui::Spacing();
  };
  if (isLong) group(i18n::tr("Favourites"), "favs", favouritesOfKind(kind));
  for (const CatalogGroup& g : groups) group(isLong ? i18n::tr(g.category.c_str()) : nullptr, g.category.c_str(), g.items);
  group(i18n::tr("Installed"), "inst", installedOfKind(kind));
  return true;
}

void pluginMenu(PluginKind kind, const std::function<void(const std::string&)>& pick, const std::string& current) {
  if (searchField(kind, pick, current, true)) return;
  const auto favs = favouritesOfKind(kind);
  if (!favs.empty()) {
    ui::Label(i18n::tr("Favourites"));
    for (const PluginInfo* p : favs)
      if (pickerRow(*p, p->type == current, isHostedType(p->type) ? nullptr : i18n::tr(p->category.c_str()))) pick(p->type);
    ImGui::Separator();
  }
  for (const CatalogGroup& g : catalogGroups(kind)) {
    if (beginRowMenu(i18n::tr(g.category.c_str()))) {
      for (const PluginInfo* p : g.items)
        if (pickerRow(*p, p->type == current)) pick(p->type);
      endRowMenu();
    }
  }
  const auto inst = installedOfKind(kind);
  if (!inst.empty() && beginRowMenu(i18n::tr("Installed plugins"))) {
    for (const PluginInfo* p : inst) {
      std::string fmt, uid;
      const host::Format* f = host::splitType(p->type, fmt, uid) ? host::findFormat(fmt) : nullptr;
      if (pickerRow(*p, p->type == current, f ? f->label : nullptr)) pick(p->type);
    }
    endRowMenu();
  }
  if (kind == PluginKind::Generator) {  // GitHub #73: which instrument is which, with a picture of each
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Guide to the instruments..."))) collabui::openUrl(guide::pageUrl());
    ui::Hint("Opens the guide to the built-in instruments: what kind of sound engine each one is and what it is good for");
  }
}

}  // namespace gl::favui
