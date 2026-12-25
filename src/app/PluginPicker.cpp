// Gridline — plugin picker (F8): a full-window grid of every instrument and
// effect (built-in and hosted), grouped by category with a category rail,
// search (same smart syntax as the browser), kind filter, favourites, and
// editor thumbnails (or in-house category glyphs). Click adds the plugin,
// drag drops it onto the channel rack, a mixer strip / slot or the playlist.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>
#include "PluginIcons.h"
#include "CollabUi.h"
#include "../core/EffectSlots.h"
#include "../core/I18n.h"
#include "../core/PluginBrand.h"
#include "../core/InstrumentGuide.h"
#include "Keys.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../host/HostedPlugins.h"
#include "../host/PluginGroups.h"
#include "../host/PluginPrefs.h"
#include "../host/PluginScan.h"
#include "App.h"
#include "BrowserUi.h"
#include "Theme.h"
#include "Widgets.h"
#include "Windows.h"
#include "../packs/modulation/modulation_ui.h"

namespace gl::browserui {

using theme::pal;
namespace role = theme::role;

namespace {

bool pickerOpen = false;
bool pickerFocusSearch = false;
// (dev "pickerhead") The header's parts as drawn last frame, the header's height and the window.
struct HeadPart {
  const char* name;
  ImVec2 a, b;
};
std::vector<HeadPart> gHeadParts;
ImVec2 gHeadWp, gHeadWs;
float gHeadH = 0;
int gHeadFrame = -1;
void noteHead(const char* name, ImVec2 a, ImVec2 b) { gHeadParts.push_back({name, a, b}); }
void noteHead(const char* name) { noteHead(name, ImGui::GetItemRectMin(), ImGui::GetItemRectMax()); }
bool hiddenForDrag = false;  // the picker steps aside while one of its tiles is dragged
std::string dragName;

struct PickerState {
  char search[96] = "";
  int filter = 0;  // 0 all, 1 instruments, 2 effects, 3 note effects, 4 favourites
  bool thumbs = true;
  std::string jumpTo;  // category section to scroll to
};
PickerState& st() {
  static PickerState s = [] {
    PickerState p;
    // Dev (screenshots): glyphs instead of thumbnails, a search, a kind filter.
    if (std::getenv("GRIDLINE_PICKER_GLYPHS")) p.thumbs = false;
    if (const char* q = std::getenv("GRIDLINE_PICKER_SEARCH")) std::snprintf(p.search, sizeof p.search, "%s", q);
    if (const char* f = std::getenv("GRIDLINE_PICKER_FILTER")) p.filter = std::clamp(std::atoi(f), 0, 4);
    return p;
  }();
  return s;
}

std::string lowerStr(std::string s) { return browse::lower(std::move(s)); }

bool has(const std::string& s, const char* k) { return s.find(k) != std::string::npos; }

enum class Glyph { Synth, Drums, Sampler, Controller, Midi, Delay, Dynamics, Filter, Eq, Distortion, Modulation, Spectral, Visual, Stereo, Pitch, Utility, Plug };

Glyph glyphOf(const std::string& category, int kind) {
  const std::string c = lowerStr(category);
  if (has(c, "drum") || has(c, "percuss")) return Glyph::Drums;
  if (has(c, "sampl") || has(c, "slic")) return Glyph::Sampler;
  if (has(c, "control")) return Glyph::Controller;
  if (has(c, "midi") || has(c, "note") || has(c, "arp") || has(c, "chord")) return Glyph::Midi;
  if (has(c, "synth") || has(c, "oscil")) return Glyph::Synth;
  if (has(c, "delay") || has(c, "reverb") || has(c, "space") || has(c, "echo")) return Glyph::Delay;
  if (has(c, "dynamic") || has(c, "compress") || has(c, "limit")) return Glyph::Dynamics;
  if (has(c, "eq")) return Glyph::Eq;
  if (has(c, "filter")) return Glyph::Filter;
  if (has(c, "distort") || has(c, "saturat") || has(c, "drive")) return Glyph::Distortion;
  if (has(c, "modul") || has(c, "chorus") || has(c, "flang") || has(c, "phas")) return Glyph::Modulation;
  if (has(c, "spectr") || has(c, "vocod")) return Glyph::Spectral;
  if (has(c, "visual") || has(c, "analy") || has(c, "meter")) return Glyph::Visual;
  if (has(c, "stereo") || has(c, "spatial") || has(c, "pan")) return Glyph::Stereo;
  if (has(c, "pitch") || has(c, "tun")) return Glyph::Pitch;
  if (has(c, "util") || has(c, "misc") || has(c, "gain") || has(c, "tool")) return Glyph::Utility;
  if (kind == static_cast<int>(PluginKind::Generator)) return Glyph::Synth;
  if (kind == static_cast<int>(PluginKind::NoteFx)) return Glyph::Midi;
  return Glyph::Plug;
}

}  // namespace

uint32_t categoryRole(const std::string& category, int kind) {
  switch (glyphOf(category, kind)) {
    case Glyph::Synth: return role::kDraw;
    case Glyph::Drums: return role::kDelete;
    case Glyph::Sampler: return role::kPaint;
    case Glyph::Controller: return role::kStamp;
    case Glyph::Midi: return role::kSnap;
    case Glyph::Delay: return role::kSlice;
    case Glyph::Dynamics: return role::kPlay;
    case Glyph::Filter: return role::kSelect;
    case Glyph::Eq: return role::kGraph;
    case Glyph::Distortion: return role::kSlip;
    case Glyph::Modulation: return role::kMute;
    case Glyph::Spectral: return role::kGhost;
    case Glyph::Visual: return role::kLoop;
    case Glyph::Stereo: return role::kZoom;
    case Glyph::Pitch: return role::kMenu;
    case Glyph::Utility: return role::kView;
    case Glyph::Plug: break;
  }
  return role::kView;
}

void drawStar(ImDrawList* dl, ImVec2 c, float r, ImU32 col, bool filled) {
  // SVG star / star-filled on the old glyph's grid: r to one unit, 1.2 px outline.
  ui::drawIconGlyph(dl, filled ? ui::Icon::StarFilled : ui::Icon::Star, c, r, filled ? 0.0f : 1.2f, col);
}

void drawCategoryGlyph(ImDrawList* dl, const std::string& category, int kind, ImVec2 c, float size, ImU32 col) {
  // SVG icons (assets/icons/ui/cat-*.svg) on the old glyphs' grid: one unit is
  // half of `size`, lines max(1.2, size / 17) px.
  const float h = size * 0.5f, th = std::max(1.2f, size / 17.0f);
  ui::Icon icon = ui::Icon::Plug;
  switch (glyphOf(category, kind)) {
    case Glyph::Synth: icon = ui::Icon::CatSynth; break;
    case Glyph::Drums: icon = ui::Icon::CatDrums; break;
    case Glyph::Sampler: icon = ui::Icon::CatSampler; break;
    case Glyph::Controller: icon = ui::Icon::CatController; break;
    case Glyph::Midi: icon = ui::Icon::CatMidi; break;
    case Glyph::Delay: icon = ui::Icon::CatDelay; break;
    case Glyph::Dynamics: icon = ui::Icon::CatDynamics; break;
    case Glyph::Filter: icon = ui::Icon::CatFilter; break;
    case Glyph::Eq: icon = ui::Icon::CatEq; break;
    case Glyph::Distortion: icon = ui::Icon::CatDistortion; break;
    case Glyph::Modulation: icon = ui::Icon::CatModulation; break;
    case Glyph::Spectral:
    case Glyph::Visual: icon = ui::Icon::CatSpectral; break;
    case Glyph::Stereo: icon = ui::Icon::CatStereo; break;
    case Glyph::Pitch: icon = ui::Icon::CatPitch; break;
    case Glyph::Utility: icon = ui::Icon::CatUtility; break;
    case Glyph::Plug:
      ui::drawIcon(dl, ui::Icon::Plug, c, size * 0.7f, col);
      return;
  }
  ui::drawIconGlyph(dl, icon, c, h, th, col);
}

void togglePluginPicker() {
  pickerOpen = !pickerOpen;
  pickerFocusSearch = pickerOpen;
  hiddenForDrag = false;
}

bool pluginPickerOpen() { return pickerOpen; }

namespace {

// Every plugin the picker lists, before its filters and search.
std::vector<const PluginInfo*> listedPlugins(App& a, const std::vector<const PluginInfo*>& dynamic) {
  std::vector<const PluginInfo*> all;
  for (const auto& p : pluginCatalog())
    if (!p.hidden) all.push_back(&p);  // K-23: kept for old projects only
  for (const PluginInfo* p : dynamic) {
    std::string fmt, uid;
    if (host::splitType(p->type, fmt, uid) && !host::formatEnabled(fmt)) continue;
    if (!host::listedInBrowser(p->type)) continue;  // J-147: one format per plugin, no Gridline Suite builds
    if (!collabui::pluginAllowed(a, p->type)) continue;  // J-111: not in a collaborative project
    all.push_back(p);
  }
  return all;
}

// Adds the plugin the usual way (new channel / free slot on the selected
// insert / note effect on the selected channel).
void addPlugin(App& a, const PluginInfo& p) {
  if (p.kind == PluginKind::Generator) {
    a.showNewInstrument(a.addInstrument(p.type));
    return;
  }
  if (p.kind == PluginKind::NoteFx) {
    ObjectId ch = a.settingsChannel != kNoId ? a.settingsChannel : a.selChannel;
    if (ch != kNoId && packs::modulation::addNoteFxTo(a, ch, p.type)) a.settingsChannel = ch, a.channelTab = 1;  // K-630: where it shows
    return;
  }
  const Song& s = a.doc.song();
  ObjectId mid = a.selMixer != kNoId ? a.selMixer : (s.mixer.size() > 1 ? s.mixer[1].id : kNoId);
  if (const MixerTrack* t = s.mixerTrack(mid)) {
    if (const int k = fxslots::firstFree(*t, true); k >= 0) {  // K-525: a full track grows (up to 50)
      a.doc.setSlotPlugin(t->id, k, p.type);
      a.fxEditor = {t->id, k};
      a.selMixer = t->id;
      return;
    }
    a.notify("No free effect slot on " + mixerTrackName(s, static_cast<size_t>(s.mixerIndex(t->id))), true);
  }
}

struct Group {
  std::string key;    // "<kind>:<category>"
  std::string title;  // category
  PluginKind kind;
  std::vector<const PluginInfo*> items;
};

// The plugins the picker lists (filter and search applied), by category, sorted.
void collectGroups(App& a, const host::PluginPrefs& prefs, const std::vector<const PluginInfo*>& dynamic, std::vector<Group>& groups, int& total) {
  const PickerState& S = st();
  const browse::Query q = browse::parseQuery(S.search);
  const std::vector<const PluginInfo*> all = listedPlugins(a, dynamic);
  groups.clear();
  total = 0;
  std::map<std::string, size_t> at;  // K-73: group key -> index (not a search of the groups per plugin)
  for (const PluginInfo* p : all) {
    const bool fav = prefs.favourites.count(p->type) > 0;
    if (S.filter == 1 && p->kind != PluginKind::Generator) continue;
    if (S.filter == 2 && p->kind != PluginKind::Effect) continue;
    if (S.filter == 3 && p->kind != PluginKind::NoteFx) continue;
    if (S.filter == 4 && !fav) continue;
    if (!q.empty() && !browse::matchesPlugin(*p, q, fav)) continue;
    std::string cat = p->category.empty() ? "Other" : p->category;
    if (auto it = prefs.categories.find(p->type); it != prefs.categories.end()) cat = it->second;
    const std::string key = std::to_string(static_cast<int>(p->kind)) + ":" + cat;
    auto [g, fresh] = at.emplace(key, groups.size());
    if (fresh) groups.push_back(Group{key, cat, p->kind, {}});
    groups[g->second].items.push_back(p);
    ++total;
  }
  std::sort(groups.begin(), groups.end(), [](const Group& x, const Group& y) {
    return x.kind != y.kind ? static_cast<int>(x.kind) < static_cast<int>(y.kind) : browse::lower(x.title) < browse::lower(y.title);
  });
  for (auto& g : groups) {
    // K-73: favourite first, then by lower-case name, worked out once per plugin.
    std::vector<std::pair<std::pair<bool, std::string>, const PluginInfo*>> keyed;
    keyed.reserve(g.items.size());
    for (const PluginInfo* p : g.items) keyed.push_back({{prefs.favourites.count(p->type) == 0, browse::lower(p->name)}, p});
    std::stable_sort(keyed.begin(), keyed.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    for (size_t i = 0; i < keyed.size(); ++i) g.items[i] = keyed[i].second;
  }
}

constexpr float kTileW = 172, kTileH = 136, kThumbH = 100, kGap = 10;

void tile(App& a, const PluginInfo& p, bool fav, ImVec2 pos) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(pos);
  ImGui::PushID(p.type.c_str());
  ImGui::SetNextItemAllowOverlap();
  const bool clicked = ImGui::InvisibleButton("##tile", ImVec2(kTileW, kTileH));
  const bool hov = ImGui::IsItemHovered();
  if (ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload("GL_PLUGIN", p.type.data(), p.type.size());
    ui::DragPreview(p.kind == PluginKind::Generator ? ui::Icon::Plug : ui::Icon::Mixer, p.name.c_str(),
                    theme::rgb(categoryRole(p.category, static_cast<int>(p.kind))), p.type.c_str());
    ImGui::EndDragDropSource();
    hiddenForDrag = true;
    dragName = p.name;
  }
  const ImVec2 b(pos.x + kTileW, pos.y + kTileH);
  const uint32_t rc = categoryRole(p.category, static_cast<int>(p.kind));
  dl->AddRectFilled(pos, b, hov ? P.surface700 : P.surface800, theme::radiusLg());
  // Image: editor thumbnail or the category glyph on a tinted panel.
  const ImVec2 i0(pos.x + 4, pos.y + 4), i1(b.x - 4, pos.y + kThumbH);
  ImVec2 tsz;
  ImTextureID tex = st().thumbs ? pluginThumb(a, p.type, &tsz) : ImTextureID_Invalid;
  if (tex != ImTextureID_Invalid && tsz.x > 0 && tsz.y > 0) {
    // Cover the box, top-aligned (editor heads are the recognisable part).
    const float bw = i1.x - i0.x, bh = i1.y - i0.y;
    float u1 = 1, v1 = 1;
    if (tsz.x / tsz.y > bw / bh) u1 = (bw / bh) / (tsz.x / tsz.y);
    else v1 = (tsz.x / tsz.y) / (bw / bh);
    dl->AddImageRounded(tex, i0, i1, ImVec2((1 - u1) * 0.5f, 0), ImVec2((1 + u1) * 0.5f, v1), IM_COL32_WHITE, theme::radius());
    if (!hov) dl->AddRectFilled(i0, i1, theme::withAlpha(P.surface950, 0.12f), theme::radius());
    // K-450: a built-in plugin's own icon at the thumbnail's top-left corner (installed plugins
    // carry their format badge there).
    if (ui::hasPluginIcon(p.type)) {
      const ImVec2 c(i0.x + 15, i0.y + 15);
      dl->AddRectFilled(ImVec2(c.x - 12, c.y - 12), ImVec2(c.x + 12, c.y + 12), theme::withAlpha(P.surface950, 0.55f), 6.0f);
      ui::drawPluginIcon(dl, p.type, c, 20, ui::PluginIconSurface::Picker);
    }
  } else {
    dl->AddRectFilledMultiColor(i0, i1, theme::mix(P.surface700, theme::rgb(rc), 0.10f), theme::mix(P.surface700, theme::rgb(rc), 0.10f),
                                P.surface900, P.surface900);
    // Faint grid (rack-panel feel).
    for (float x = i0.x + 12; x < i1.x; x += 12) dl->AddLine(ImVec2(x, i0.y), ImVec2(x, i1.y), theme::withAlpha(P.line, 0.35f));
    // K-450: a built-in plugin's own icon; an installed plugin its category's glyph.
    const ImVec2 ic((i0.x + i1.x) * 0.5f, (i0.y + i1.y) * 0.5f);
    if (!ui::drawPluginIcon(dl, p.type, ic, 48, ui::PluginIconSurface::Picker, hov ? 1.0f : 0.92f)) {
      ui::notePluginIconFallback(p.type, ui::PluginIconSurface::Picker);
      drawCategoryGlyph(dl, p.category, static_cast<int>(p.kind), ic, 62, theme::litRole(rc, hov ? 1.0f : 0.85f));
    }
  }
  dl->AddRect(i0, i1, theme::withAlpha(P.line, 0.8f), theme::radius());
  // Kind / format badge (top-left).
  {
    std::string badge;
    std::string fmtId, uid;
    if (host::splitType(p.type, fmtId, uid)) {
      const host::Format* f = host::findFormat(fmtId);
      badge = f ? f->label : fmtId;
    }
    if (!badge.empty()) {
      float bw = a.fontMono->CalcTextSizeA(10, 1e9f, 0, badge.c_str()).x + 8;
      dl->AddRectFilled(ImVec2(i0.x + 4, i0.y + 4), ImVec2(i0.x + 4 + bw, i0.y + 18), theme::withAlpha(P.surface950, 0.85f), 2);
      dl->AddText(a.fontMono, 10, ImVec2(i0.x + 8, i0.y + 6), P.textDim, badge.c_str());
    }
  }
  // Favourite star (top-right): its own button.
  {
    const ImVec2 sc(i1.x - 12, i0.y + 12);
    ImGui::SetCursorScreenPos(ImVec2(sc.x - 10, sc.y - 10));
    if (ImGui::InvisibleButton("##fav", ImVec2(20, 20))) {
      host::PluginPrefs prefs = host::pluginPrefs();
      if (fav) prefs.favourites.erase(p.type);
      else prefs.favourites.insert(p.type);
      host::setPluginPrefs(prefs);
    }
    const bool sh = ImGui::IsItemHovered();
    if (sh) ui::Hint(fav ? "Remove from favourites" : "Add to favourites");
    if (fav || hov) {
      dl->AddCircleFilled(sc, 9, theme::withAlpha(P.surface950, 0.75f));
      drawStar(dl, sc, 6, fav ? P.hot : sh ? P.text : P.textDim, fav);
    }
  }
  // Name + category.
  theme::textEllipsis(dl, a.fontBold, theme::kFontCaption + 1, ImVec2(pos.x + 8, pos.y + kThumbH + 6), kTileW - 16, P.text, p.name.c_str());
  dl->AddRectFilled(ImVec2(pos.x + 8, pos.y + kThumbH + 25), ImVec2(pos.x + 11, pos.y + kThumbH + 31), theme::rgb(rc));
  theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption - 1, ImVec2(pos.x + 15, pos.y + kThumbH + 21), kTileW - 24, P.textFaint,
                      i18n::tr(p.category.c_str()));
  if (hov) dl->AddRect(pos, b, P.hot, theme::radiusLg(), 0, 1.5f);
  // GitHub #73: an instrument shows its line from the instrument guide (its engine, what it is good for).
  const std::string guideLine = hov && p.kind == PluginKind::Generator ? guide::shortLine(p.type) : std::string();
  if (hov)
    ui::Hint(p.name + " \xC2\xB7 " +
             (!guideLine.empty() ? guideLine + " \xC2\xB7 " : pluginTagline(p.type).empty() ? std::string() : pluginTagline(p.type) + " \xC2\xB7 ") +
             std::string(i18n::tr(p.category.c_str())) + "   (click: " +
             (p.kind == PluginKind::Generator ? "new channel" : p.kind == PluginKind::Effect ? "insert on the selected mixer track" : "add to the selected channel") +
             " \xC2\xB7 drag onto the rack, a mixer strip / slot or the playlist \xC2\xB7 Shift+click keeps the picker open)");
  if (clicked) {
    addPlugin(a, p);
    if (!ImGui::GetIO().KeyShift) pickerOpen = false;
  }
  ImGui::PopID();
}

}  // namespace

std::string devPickerHeader() {
  // The header's parts as drawn last frame: overlapping pairs, and parts outside the window or
  // below the header's line.
  int overlaps = 0, outside = 0;
  std::string parts;
  char buf[160];
  for (size_t i = 0; i < gHeadParts.size(); ++i) {
    const HeadPart& h = gHeadParts[i];
    std::snprintf(buf, sizeof buf, " %s %.0f %.0f %.0f %.0f", h.name, static_cast<double>(h.a.x - gHeadWp.x), static_cast<double>(h.a.y - gHeadWp.y),
                  static_cast<double>(h.b.x - gHeadWp.x), static_cast<double>(h.b.y - gHeadWp.y));
    parts += buf;
    if (h.a.x < gHeadWp.x - 0.5f || h.b.x > gHeadWp.x + gHeadWs.x + 0.5f || h.b.y > gHeadWp.y + gHeadH + 0.5f) ++outside;
    for (size_t j = i + 1; j < gHeadParts.size(); ++j) {
      const HeadPart& o = gHeadParts[j];
      const float w = std::min(h.b.x, o.b.x) - std::max(h.a.x, o.a.x), hh = std::min(h.b.y, o.b.y) - std::max(h.a.y, o.a.y);
      if (w > 0.5f && hh > 0.5f) ++overlaps;
    }
  }
  std::snprintf(buf, sizeof buf, "pickerhead frame %d: width %.0f head %.0f parts %zu overlaps %d outside %d |", gHeadFrame, static_cast<double>(gHeadWs.x),
                static_cast<double>(gHeadH), gHeadParts.size(), overlaps, outside);
  return buf + parts + "\n";
}

void drawPluginPicker(App& a) {
  if (keys::pressed("view.pluginPicker")) togglePluginPicker();
  if (!pickerOpen) return;
  // While a tile is dragged the picker steps aside so the targets show.
  if (hiddenForDrag) {
    const ImGuiPayload* pl = ImGui::GetDragDropPayload();
    if (pl && pl->IsDataType("GL_PLUGIN")) {
      ImGui::SetTooltip("%s", dragName.c_str());
      return;
    }
    hiddenForDrag = false;
    pickerOpen = false;  // dropped (or cancelled): done
    return;
  }
  const auto& P = pal();
  PickerState& S = st();
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->WorkPos);
  ImGui::SetNextWindowSize(vp->WorkSize);
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::SetNextWindowFocus();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::vec(theme::withAlpha(P.surface950, 0.98f)));
  ImGui::Begin("Plugin picker##overlay", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
  if (::gl::keys::escapePressed(false)) pickerOpen = false;

  // ---- header ----
  // The parts flow from the title on: the search, the kind filter, the thumbnail buttons, each on
  // the row it fits (a narrow window or a large interface scale wraps them to more rows, the
  // search narrowing first); the guide and the close button keep the first row's right end.
  // Widths are the parts' own (the filter's and the buttons' as drawn last frame).
  gHeadParts.clear();
  gHeadFrame = ImGui::GetFrameCount();
  const float rowH = std::round(ImGui::GetFrameHeight());
  const float padX = 16, padY = 14, gap = 12;
  const float titleW = std::ceil(a.fontBold->CalcTextSizeA(theme::kFontTitle, 1e9f, 0, i18n::tr("Plugin picker")).x);
  const float guideW = std::ceil(a.fontRegular->CalcTextSizeA(ImGui::GetFontSize(), 1e9f, 0, i18n::tr("Instrument guide")).x) + 24;
  const float closeW = 24;
  static float filterW = 0, thumbsW = 0, renderW = 0;  // as drawn last frame
  auto textBtnW = [&](const char* label) { return std::ceil(ImGui::CalcTextSize(i18n::tr(label)).x + ImGui::GetStyle().FramePadding.x * 2); };
  if (filterW <= 0) filterW = 420;
  if (thumbsW <= 0) thumbsW = textBtnW("Thumbnails");
  if (renderW <= 0) renderW = textBtnW("Render thumbnails");
  const float x0 = wp.x + padX, x1 = wp.x + ws.x - padX;
  const float rightW = guideW + 8 + closeW;  // the first row's right end
  // The title block (the bar, the title, the count of plugins) is 236 wide when there is room.
  const float titleBlockW = std::max(titleW + 12 + 90, std::min(220.0f, ws.x * 0.25f));
  struct Slot {
    float w;
    ImVec2 at;
  };
  // Place the parts: on the first row between the title block and the right end, then on new rows.
  const float searchFull = 300, searchMin = 160;
  float x = x0 + titleBlockW + gap, y = wp.y + padY;
  float rowEnd = x1 - rightW - gap;
  int rows = 1;
  auto place = [&](float w, float minW = 0) {
    if (x + w > rowEnd && x > x0 + (rows == 1 ? titleBlockW + gap : 0) + 0.5f) {  // wrap
      ++rows;
      x = x0;
      y += rowH + 8;
      rowEnd = x1;
    }
    if (minW > 0) w = std::max(minW, std::min(w, rowEnd - x));
    Slot sl{w, ImVec2(std::round(x), std::round(y))};
    x += w + gap;
    return sl;
  };
  // The search shrinks to its smallest before it moves to the next row.
  const float firstRoom = rowEnd - x;
  const Slot searchSlot = place(firstRoom >= searchMin ? std::min(searchFull, firstRoom) : searchFull, searchMin);
  const Slot filterSlot = place(filterW);
  const Slot thumbsSlot = place(thumbsW);
  x -= gap - 6;
  const Slot renderSlot = place(renderW);
  const float headH = std::round(padY + rows * rowH + (rows - 1) * 8 + padY);
  gHeadWp = wp, gHeadWs = ws, gHeadH = headH;
  dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + headH), P.surface900);
  dl->AddLine(ImVec2(wp.x, wp.y + headH), ImVec2(wp.x + ws.x, wp.y + headH), P.line);
  const float firstMid = wp.y + padY + rowH * 0.5f;
  dl->AddRectFilled(ImVec2(x0, std::round(firstMid - 10)), ImVec2(x0 + 3, std::round(firstMid + 10)), P.hot);
  const ImVec2 titleAt(x0 + 12, std::round(firstMid - theme::kFontTitle * 0.5f - 1));
  dl->AddText(a.fontBold, theme::kFontTitle, titleAt, P.text, i18n::tr("Plugin picker"));
  noteHead("title", titleAt, ImVec2(titleAt.x + titleW, titleAt.y + theme::kFontTitle));
  // Collect.
  const host::PluginPrefs prefs = host::pluginPrefs();
  // K-73: the groups of the last frame while the plugins, their grouping, the settings, the filter
  // and the search are the same (sorting a few thousand plugins every frame held each frame up).
  static std::vector<Group> groups;
  static int total = 0;
  {
    static size_t lastCount = ~size_t(0);
    static const void* lastGroups = nullptr;
    static std::shared_ptr<const host::GroupSnapshot> keep;
    static uint64_t lastPrefs = ~uint64_t(0);
    static int lastFilter = -1;
    static std::string lastSearch;
    const std::vector<const PluginInfo*> dyn = dynamicPlugins();
    std::shared_ptr<const host::GroupSnapshot> snap = host::pluginGroups();
    const uint64_t pg = host::pluginPrefsGeneration();
    if (collabui::active(a) || dyn.size() != lastCount || snap.get() != lastGroups || pg != lastPrefs || S.filter != lastFilter || lastSearch != S.search) {
      collectGroups(a, prefs, dyn, groups, total);
      lastCount = dyn.size();
      lastGroups = snap.get();
      keep = std::move(snap);
      lastPrefs = pg;
      lastFilter = S.filter;
      lastSearch = S.search;
    }
  }
  {
    char b[48];
    std::snprintf(b, sizeof b, "%d plugins", total);
    const float cw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, b).x;
    const ImVec2 at(x0 + 12 + titleW + 12, std::round(firstMid - theme::kFontLabel * 0.5f));
    if (at.x + cw <= searchSlot.at.x - 8 || searchSlot.at.y > wp.y + padY + 1) {  // only where it fits
      dl->AddText(a.fontMono, theme::kFontLabel, at, P.textFaint, b);
      noteHead("count", at, ImVec2(at.x + cw, at.y + theme::kFontLabel));
    }
  }
  // Search.
  ImGui::SetCursorScreenPos(searchSlot.at);
  {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(28, ImGui::GetStyle().FramePadding.y));
    ImGui::SetNextItemWidth(searchSlot.w);
    if (pickerFocusSearch) {
      ImGui::SetKeyboardFocusHere();
      pickerFocusSearch = false;
    }
    ImGui::InputTextWithHint("##psearch", i18n::tr("Search plugins  (type:effect  tag:delay  tag:fav)"), S.search, sizeof S.search);
    ImGui::PopStyleVar();
    noteHead("search");
    ui::FocusRing();
    ui::drawIcon(dl, ui::Icon::Search, ImVec2(p.x + 14, p.y + ImGui::GetFrameHeight() * 0.5f), 12, P.textFaint);
  }
  ImGui::SetCursorScreenPos(filterSlot.at);
  {
    static const char* labels[] = {"All", "Instruments", "Effects", "Note effects", "Favourites"};
    ImGui::BeginGroup();
    ui::Segmented("##pfilter", labels, 5, &S.filter, 0, 0);
    ImGui::EndGroup();
    filterW = std::ceil(ImGui::GetItemRectSize().x);
    noteHead("filter");
  }
  ImGui::SetCursorScreenPos(thumbsSlot.at);
  if (ui::TextButton("Thumbnails", S.thumbs, 0, "Show editor thumbnails (off: category glyphs)")) S.thumbs = !S.thumbs;
  thumbsW = std::ceil(ImGui::GetItemRectSize().x);
  noteHead("thumbs");
  ImGui::SetCursorScreenPos(renderSlot.at);
  if (thumbnailRunActive()) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("Rendering thumbnails\xE2\x80\xA6"));
  } else if (ui::TextButton("Render thumbnails", false, 0, "Render every built-in editor once (in the background) and cache the images")) {
    startThumbnailRun(a);
  }
  renderW = std::ceil(ImGui::GetItemRectSize().x);
  noteHead("render");
  // GitHub #73: the guide to the instruments (which one is which), left of the close button.
  {
    ImGui::SetCursorScreenPos(ImVec2(std::round(x1 - closeW - 8 - guideW), wp.y + padY));
    if (ui::TextButton("Instrument guide", false, guideW, "Opens the guide to the built-in instruments: what kind of sound engine each one is and what it is good for"))
      collabui::openUrl(guide::pageUrl());
    devNoteRect("pickerguide");
    noteHead("guide");
  }
  ImGui::SetCursorScreenPos(ImVec2(std::round(x1 - closeW), wp.y + padY));
  if (ui::IconButton("closepicker", ui::Icon::Close, false, 24, "Close (Esc / F8)")) pickerOpen = false;
  noteHead("close");

  // ---- category rail ----
  const float railW = 196;
  const ImVec2 r0(wp.x, wp.y + headH + 1), r1(wp.x + railW, wp.y + ws.y);
  dl->AddRectFilled(r0, r1, P.surface900);
  dl->AddLine(ImVec2(r1.x, r0.y), ImVec2(r1.x, r1.y), P.line);
  ImGui::SetCursorScreenPos(ImVec2(r0.x, r0.y + 8));
  ImGui::BeginChild("##rail", ImVec2(railW - 1, r1.y - r0.y - 8), 0);
  {
    int lastKind = -1;
    for (const auto& g : groups) {
      if (static_cast<int>(g.kind) != lastKind) {
        lastKind = static_cast<int>(g.kind);
        ImGui::Dummy(ImVec2(0, 6));
        ImGui::SetCursorPosX(16);
        ui::Label(g.kind == PluginKind::Generator ? i18n::tr("INSTRUMENTS") : g.kind == PluginKind::Effect ? i18n::tr("EFFECTS") : i18n::tr("NOTE EFFECTS"));
        ImGui::Dummy(ImVec2(0, 2));
      }
      ImVec2 q = ImGui::GetCursorScreenPos();
      ImGui::PushID(g.key.c_str());
      if (ImGui::InvisibleButton("##cat", ImVec2(railW - 9, 24))) S.jumpTo = g.key;
      const bool hov = ImGui::IsItemHovered();
      ImGui::PopID();
      ImDrawList* rl = ImGui::GetWindowDrawList();
      if (hov) rl->AddRectFilled(q, ImVec2(q.x + railW - 9, q.y + 24), P.surface800, theme::radiusSm());
      const ImU32 rc = theme::litRole(categoryRole(g.title, static_cast<int>(g.kind)));
      drawCategoryGlyph(rl, g.title, static_cast<int>(g.kind), ImVec2(q.x + 24, q.y + 12), 14, rc);
      theme::textEllipsis(rl, a.fontRegular, theme::kFontCaption + 1, ImVec2(q.x + 40, q.y + 5), railW - 80, hov ? P.text : P.textDim, i18n::tr(g.title.c_str()));
      std::string n = std::to_string(g.items.size());
      float nw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, n.c_str()).x;
      rl->AddText(a.fontMono, theme::kFontLabel, ImVec2(q.x + railW - 18 - nw, q.y + 6), P.textFaint, n.c_str());
    }
  }
  ImGui::EndChild();

  // ---- grid ----
  ImGui::SetCursorScreenPos(ImVec2(r1.x + 1, r0.y));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20, 14));
  ImGui::BeginChild("##grid", ImVec2(ws.x - railW - 1, r1.y - r0.y), ImGuiChildFlags_AlwaysUseWindowPadding);
  {
    ImDrawList* gl = ImGui::GetWindowDrawList();
    const float avail = ImGui::GetContentRegionAvail().x;
    const int cols = std::max(1, static_cast<int>((avail + kGap) / (kTileW + kGap)));
    for (const auto& g : groups) {
      ImVec2 h = ImGui::GetCursorScreenPos();
      if (S.jumpTo == g.key) {
        ImGui::SetScrollHereY(0.0f);
        S.jumpTo.clear();
      }
      const ImU32 rc = theme::litRole(categoryRole(g.title, static_cast<int>(g.kind)));
      gl->AddRectFilled(ImVec2(h.x, h.y + 4), ImVec2(h.x + 3, h.y + 18), rc);
      std::string title = i18n::tr(g.title.c_str());
      title = i18n::upper(title);
      const std::string kindTxt = std::string("  \xC2\xB7  ") + (g.kind == PluginKind::Generator ? i18n::tr("INSTRUMENTS") : g.kind == PluginKind::Effect ? i18n::tr("EFFECTS") : i18n::tr("NOTE EFFECTS"));
      gl->AddText(a.fontMonoBold ? a.fontMonoBold : a.fontMono, theme::kFontLabel + 1, ImVec2(h.x + 10, h.y + 4), P.text, title.c_str());
      float tw = (a.fontMonoBold ? a.fontMonoBold : a.fontMono)->CalcTextSizeA(theme::kFontLabel + 1, 1e9f, 0, title.c_str()).x;
      gl->AddText(a.fontMono, theme::kFontLabel, ImVec2(h.x + 10 + tw, h.y + 5), P.textFaint, kindTxt.c_str());
      gl->AddLine(ImVec2(h.x, h.y + 24), ImVec2(h.x + avail, h.y + 24), P.line);
      ImGui::Dummy(ImVec2(avail, 32));
      ImVec2 start = ImGui::GetCursorScreenPos();
      const int n = static_cast<int>(g.items.size());
      const int rows = (n + cols - 1) / cols;
      for (int i = 0; i < n; ++i) {
        const ImVec2 pos(start.x + static_cast<float>(i % cols) * (kTileW + kGap), start.y + static_cast<float>(i / cols) * (kTileH + kGap));
        // Only tiles in view are drawn (hundreds of hosted plugins stay cheap).
        if (ImGui::IsRectVisible(pos, ImVec2(pos.x + kTileW, pos.y + kTileH)))
          tile(a, *g.items[static_cast<size_t>(i)], prefs.favourites.count(g.items[static_cast<size_t>(i)]->type) > 0, pos);
      }
      ImGui::SetCursorScreenPos(start);
      ImGui::Dummy(ImVec2(avail, static_cast<float>(rows) * (kTileH + kGap) + 10));
    }
    if (groups.empty()) {
      ImVec2 mn = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
      ui::EmptyState(gl, mn, ImVec2(mn.x + sz.x, mn.y + sz.y * 0.8f), "No plugins match", "Try another word or filter");
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
  // K-297 (round 7): Enter with a search typed adds the first plugin shown, as a click on it does
  // (Esc closes the picker). It did nothing: only a click picked.
  if (S.search[0] && !groups.empty() && !groups.front().items.empty() && ::gl::keys::defaultPressed()) {
    addPlugin(a, *groups.front().items.front());
    pickerOpen = false;
  }
  ImGui::End();
}

bool pickerAdd(App& a, const std::string& type) {
  const PluginInfo* p = findPlugin(type);
  if (!p) return false;
  addPlugin(a, *p);
  return true;
}

std::vector<const PluginInfo*> pickerPlugins(App& a) { return listedPlugins(a, dynamicPlugins()); }

}  // namespace gl::browserui
