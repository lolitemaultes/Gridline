// Gridline - K-404: Studio inline Device chain panel. See DeviceChainUi.h.
#include "DeviceChainUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/DeviceChainLayout.h"
#include "../core/I18n.h"
#include "../core/Params.h"
#include "../core/PluginInfo.h"
#include "../core/Project.h"
#include "../host/HostedPlugins.h"
#include "App.h"
#include "BraidUi.h"
#include "BrowserUi.h"
#include "EditorZoomUi.h"
#include "HostedUi.h"
#include "HostedUiPages.h"
#include "LayoutPresets.h"
#include "LayerEditor.h"
#include "MacroUi.h"
#include "PluginFavsUi.h"
#include "PluginIcons.h"
#include "PluginUI.h"
#include "Theme.h"
#include "Widgets.h"
#include "Windows.h"
#include "../packs/modulation/modulation_ui.h"

namespace gl::devchainui {

using theme::pal;

namespace {

constexpr const char* kDragPayload = "GL_STUDIODEV";

struct DragItem {
  ObjectId owner = kNoId;
  int slot = -1;
};

struct Entry {
  PluginTarget target;
  const PluginInfo* info = nullptr;
  std::string type;
  std::string name;
  std::string sub;
  bool isInstrument = false;
  bool hosted = false;
  bool enabled = true;
  float designW = 600.0f;
  float designH = 0.0f;
  std::string zoomKey;
  hostedui::ChainEmbedInfo embed;
};

struct DrawnInfo {
  std::string name, type;
  int slot = -1;
  bool collapsed = false;
  bool visible = false;
  bool drawn = false;
  bool hosted = false;
  bool miscPage = false;
  devchain::HostedSlotMode hostedMode = devchain::HostedSlotMode::CompactCard;
  devchain::EmbedFallbackReason fallbackReason = devchain::EmbedFallbackReason::None;
  bool nativeAttached = false;
  bool nativeShown = false;
  int embedW = 0, embedH = 0;
  float scale = 1.0f;
  float x = 0.0f, w = 0.0f, h = 0.0f;
};

struct ChainStats {
  int frame = -1;
  int devices = 0;
  int drawnEditors = 0;
  int drawnHosted = 0;
  int drawnNativeEmbeds = 0;
  int drawnShownInWindow = 0;
  int skippedCollapsed = 0;
  int skippedOffscreen = 0;
  float panelH = 0.0f;
  float scrollX = 0.0f;
  bool scrollable = false;
  float maxScroll = 0.0f;
  float thumbX0 = 0.0f, thumbX1 = 0.0f;
  devchain::Orientation orientation = devchain::Orientation::Horizontal;
  std::vector<DrawnInfo> items;
};

struct State {
  uint64_t selected = 0;
  std::set<uint64_t> collapsed;
  std::set<uint64_t> configuring;
  std::set<uint64_t> miscPages;  // instruments showing the channel's Misc page inline
  bool miscBodyHovered = false;  // this frame the pointer is over a Misc page body (its wheel scrolls it)
  std::map<uint64_t, int> seenTouched;
  PluginState clipboard;
  // Track focus memory: switching channel shows that channel + its mixer track; switching to an
  // unrelated mixer track (bus / Master) shows that mixer track's inserts.
  ObjectId lastSelChannel = kNoId;
  ObjectId lastSelMixer = kNoId;
  ObjectId busFocus = kNoId;
  // Managed scroll state (horizontal row & portrait vertical stack) + scrollbar drag state.
  float scrollX = 0.0f;
  float scrollY = 0.0f;
  bool sbDragging = false;
  float sbGrabOffset = 0.0f;
  // One-shot horizontal scroll request (e.g. after adding a new effect or via dev command).
  uint64_t scrollToKey = 0;
  bool hasDevScroll = false;
  float devScrollX = 0.0f;
  float devSbDragFrac = -1.0f;  // >= 0: simulate scrollbar thumb drag to normalized fraction [0, 1]
  int devSbPageDir = 0;         // -1 left page click, +1 right page click
  // Pending dev actions applied on the next draw frame.
  int devCollapseMode = -2;  // -2 none, -1 all, -3 none(expand all), >= 0 index
  bool devCollapseTo = true;
  int devFloatIdx = -1;      // >= 0: open floating window for device index
  int devInlineIdx = -1;     // >= 0: bring floating window back inline for device index
  int devSandboxIdx = -1;    // >= 0: toggle sandbox for device index
  bool devSandboxOn = false;
  int devPageIdx = -1;          // >= 0: set device index's page (next frame)
  bool devPageMisc = false;
  bool devPrintStats = false;
  ImVec2 devResize{0, 0};
  ChainStats lastStats;
};

State& state() {
  static State s;
  return s;
}

// Keep collapsed / selected UI state attached to effects after a reorder.
void followMove(ObjectId owner, int from, int to) {
  State& st = state();
  auto remap = [&](uint64_t k) {
    for (int sl = 0; sl < kEffectSlots; ++sl)
      if (PluginTarget{owner, sl}.key() == k) return PluginTarget{owner, devchain::remapSlotOnMove(sl, from, to)}.key();
    return k;
  };
  for (std::set<uint64_t>* set : {&st.collapsed, &st.configuring, &st.miscPages}) {
    std::set<uint64_t> next;
    for (uint64_t k : *set) next.insert(remap(k));
    *set = std::move(next);
  }
  st.selected = remap(st.selected);
}

std::string fitText(ImFont* f, float fs, const std::string& text, float maxW) {
  if (!f || maxW <= 6.0f) return "";
  if (f->CalcTextSizeA(fs, 1e9f, 0, text.c_str()).x <= maxW) return text;
  std::string s = text;
  while (s.size() > 1 && f->CalcTextSizeA(fs, 1e9f, 0, (s + "\xE2\x80\xA6").c_str()).x > maxW) {
    s.pop_back();
    while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) s.pop_back();
  }
  while (!s.empty() && s.back() == ' ') s.pop_back();
  return s + "\xE2\x80\xA6";
}

// Upward-rotated vertical text for slim collapsed strips (drawn flat, then vertices rotated 90 deg CCW).
void upwardText(ImDrawList* dl, ImFont* f, float fs, ImVec2 origin, ImU32 col, const std::string& text) {
  if (!dl || !f || text.empty()) return;
  const int v0 = dl->VtxBuffer.Size;
  dl->PushClipRectFullScreen();
  dl->AddText(f, fs, origin, col, text.c_str());
  dl->PopClipRect();
  for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
    ImDrawVert& v = dl->VtxBuffer[i];
    const float dx = v.pos.x - origin.x, dy = v.pos.y - origin.y;
    v.pos = ImVec2(origin.x + dy, origin.y - dx);
  }
}

// Crisp Studio LED dot (green when on, subtle hollow ring when bypassed/muted).
void drawPowerLed(ImDrawList* dl, ImVec2 c, bool on, bool hovered) {
  const auto& P = pal();
  if (on) {
    dl->AddCircleFilled(c, 5.5f, theme::withAlpha(P.led, hovered ? 0.34f : 0.20f), 16);
    dl->AddCircleFilled(c, 3.6f, P.led, 16);
  } else {
    dl->AddCircleFilled(c, 3.6f, hovered ? P.surface600 : P.surface900, 16);
    dl->AddCircle(c, 3.6f, hovered ? P.textDim : P.textFaint, 16, 1.1f);
  }
}

// Compact square icon button for the 26 px device header.
bool headerIconBtn(ImDrawList* dl, const char* id, ui::Icon icon, ImVec2 p0, float w, float h, bool lit, const char* hint,
                   bool dangerHover = false) {
  const auto& P = pal();
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
  const bool hov = ImGui::IsItemHovered();
  const bool held = ImGui::IsItemActive();
  const ImVec2 p1(p0.x + w, p0.y + h);
  const ImVec2 c(std::round((p0.x + p1.x) * 0.5f), std::round((p0.y + p1.y) * 0.5f));
  if (lit || hov || held) {
    const ImU32 bg = held ? P.surface600 : lit ? theme::withAlpha(P.hot, 0.22f) : theme::withAlpha(P.surface600, 0.7f);
    dl->AddRectFilled(p0, p1, bg, theme::kRadiusSm);
  }
  const ImU32 col = lit ? P.hot : (hov && dangerHover) ? P.danger : hov ? P.text : P.textDim;
  ui::drawIcon(dl, icon, c, 11.0f, col);
  if (hint) ui::Hint(hint);
  return clicked;
}

bool floatingWindowOpen(App& a, const Entry& e) {
  if (e.hosted) return hostedui::standaloneWindowOpen(a, e.target);
  if (e.isInstrument) return a.settingsChannel == e.target.owner;
  return a.fxEditor.first == e.target.owner && a.fxEditor.second == e.target.slot;
}

void toggleFloatingWindow(App& a, const Entry& e) {
  if (e.hosted) {
    if (hostedui::standaloneWindowOpen(a, e.target)) {
      hostedui::closeStandaloneWindow(a, e.target);
    } else {
      hostedui::detachChainEmbed(e.target, "Show its window clicked");
      togglePluginWindow(a, e.target);
    }
    return;
  }
  const bool open = floatingWindowOpen(a, e);
  if (e.isInstrument) {
    a.settingsChannel = open ? kNoId : e.target.owner;
    if (!open) a.focusWindow = "###channelsettings";
  } else {
    a.fxEditor = open ? std::pair<ObjectId, int>{kNoId, -1} : std::pair<ObjectId, int>{e.target.owner, e.target.slot};
    if (!open) a.focusWindow = "###fxeditor";
  }
}

void toggleEnabled(App& a, const Entry& e) {
  if (e.isInstrument) {
    const ObjectId cid = e.target.owner;
    a.doc.editChannel(cid, e.enabled ? "mute channel" : "unmute channel", [](Channel& c) { c.muted = !c.muted; });
  } else {
    a.doc.setParam(slotEnableParam(e.target.owner, e.target.slot), e.enabled ? 0.0 : 1.0, false);
  }
}

int firstFreeSlot(const MixerTrack* mt) {
  if (!mt) return -1;
  for (int k = 0; k < kEffectSlots; ++k)
    if (mt->slots[static_cast<size_t>(k)].plugin.type.empty()) return k;
  return -1;
}

// Adds an effect into `(track, slot)` WITHOUT forcing a floating window open.
bool addEffectInline(App& a, ObjectId track, int slot, const std::string& type) {
  if (track == kNoId || slot < 0 || slot >= kEffectSlots || type.empty()) return false;
  if (!a.doc.setSlotPlugin(track, slot, type)) return false;
  const PluginTarget t{track, slot};
  pui::pluginReplaced(t);
  State& st = state();
  st.selected = t.key();
  st.collapsed.erase(t.key());
  st.scrollToKey = t.key();
  return true;
}

void copyEffect(App& a, const Entry& e) {
  if (e.isInstrument) return;
  if (const PluginState* ps = e.target.state(a.doc.song())) state().clipboard = *ps;
}

void pasteEffectAfter(App& a, const Entry& e) {
  State& st = state();
  if (st.clipboard.type.empty()) return;
  const Song& s = a.doc.song();
  ObjectId owner = e.target.owner;
  int after = e.target.slot;
  if (e.isInstrument) {
    const Channel* c = s.channel(e.target.owner);
    if (!c) return;
    owner = c->mixerTrack != kNoId ? c->mixerTrack : s.masterId();
    after = -1;
  }
  const MixerTrack* mt = s.mixerTrack(owner);
  const int freeSl = firstFreeSlot(mt);
  if (freeSl < 0) {
    a.notify(i18n::tr("No free effect slot on this mixer track"), true);
    return;
  }
  const int to = freeSl > after ? after + 1 : after;
  const PluginState copy = st.clipboard;
  a.doc.beginGroup("paste effect");
  if (a.doc.setSlotPlugin(owner, freeSl, copy.type)) {
    setPluginState(a, PluginTarget{owner, freeSl}, copy, "paste effect");
    if (to != freeSl && to >= 0) {
      a.doc.moveSlot(owner, freeSl, to);
      followMove(owner, freeSl, to);
    }
    st.scrollToKey = PluginTarget{owner, std::max(0, to)}.key();
  }
  a.doc.endGroup();
}

void acceptDropOnSlot(App& a, ObjectId track, int targetSlot, int browserFreeSlot) {
  if (!ImGui::BeginDragDropTarget()) return;
  if (browserFreeSlot >= 0) {
    browserui::DropPlace place;
    place.mixer = track;
    place.slot = browserFreeSlot;
    browserui::acceptPluginDrop(a, browse::DropTarget::MixerSlot, place);
    browserui::acceptFileDrop(a, browse::DropTarget::MixerSlot, place);
  }
  if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(kDragPayload)) {
    DragItem dd;
    std::memcpy(&dd, pl->Data, sizeof dd);
    const Song& s = a.doc.song();
    const MixerTrack* mt = s.mixerTrack(track);
    if (dd.owner == track && mt && dd.slot >= 0 && dd.slot < kEffectSlots && targetSlot >= 0 && targetSlot < kEffectSlots) {
      if (ImGui::GetIO().KeyAlt) {
        const int freeSl = firstFreeSlot(mt);
        if (freeSl >= 0) {
          const PluginState copy = mt->slots[static_cast<size_t>(dd.slot)].plugin;
          a.doc.beginGroup("copy effect");
          if (a.doc.setSlotPlugin(track, freeSl, copy.type)) {
            setPluginState(a, PluginTarget{track, freeSl}, copy, "copy effect");
            if (targetSlot != freeSl) {
              a.doc.moveSlot(track, freeSl, targetSlot);
              followMove(track, freeSl, targetSlot);
            }
          }
          a.doc.endGroup();
        } else {
          a.notify(i18n::tr("No free effect slot on this mixer track"), true);
        }
      } else if (dd.slot != targetSlot) {
        a.doc.moveSlot(track, dd.slot, targetSlot);
        followMove(track, dd.slot, targetSlot);
      }
    }
  }
  ImGui::EndDragDropTarget();
}

void stepDevicePreset(App& a, const Entry& e, int dir) {
  if (e.hosted) {
    if (host::HostedInstance* hi = hostedInstanceFor(a, e.target)) {
      const int np = hostedui::presetCount(hi);
      if (np > 0) {
        int& cur = hostedui::presetIndex(e.target, hi);
        const int next = dir < 0 ? (cur <= 0 ? np - 1 : cur - 1) : (cur < 0 ? 0 : (cur + 1) % np);
        hostedui::selectPreset(a, e.target, hi, next);
      }
    }
    return;
  }
  stepPluginPreset(a, e.target, dir);
}

void presetPopupBody(App& a, const Entry& e) {
  if (e.hosted) {
    host::HostedInstance* hi = hostedInstanceFor(a, e.target);
    const int np = hi ? hostedui::presetCount(hi) : 0;
    if (!hi || np <= 0) {
      ImGui::TextDisabled("%s", i18n::tr("No plugin presets"));
    } else {
      int& cur = hostedui::presetIndex(e.target, hi);
      if (hi->programCount() > 0) ImGui::TextDisabled("%s", i18n::tr("Programs"));
      for (int k = 0; k < hi->programCount(); ++k)
        if (ImGui::Selectable((hi->programName(k) + "##hp" + std::to_string(k)).c_str(), k == cur))
          hostedui::selectPreset(a, e.target, hi, k);
      std::string cat = "\x01";
      const auto& lib = hi->libraryPresets();
      for (size_t k = 0; k < lib.size(); ++k) {
        if (lib[k].category != cat) {
          cat = lib[k].category;
          ImGui::TextDisabled("%s", cat.empty() ? i18n::tr("Library") : cat.c_str());
        }
        const int idx = hi->programCount() + static_cast<int>(k);
        if (ImGui::Selectable((lib[k].name + "##hl" + std::to_string(k)).c_str(), idx == cur))
          hostedui::selectPreset(a, e.target, hi, idx);
      }
    }
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Save preset to file..."))) savePresetDialog(a, e.target.owner, e.target.slot);
    return;
  }
  const PluginState* ps = e.target.state(a.doc.song());
  if (!ps || !e.info) {
    ImGui::TextDisabled("%s", i18n::tr("No presets"));
    return;
  }
  if (ImGui::MenuItem(i18n::tr("Default"))) {
    PluginState ns = defaultPluginState(e.info->type);
    ns.data = ps->data;
    ns.shown = ps->shown;
    setPluginState(a, e.target, ns, "reset plugin");
    pui::presetLoaded(e.target, e.info->type, "");
  }
  if (!e.info->presets.empty()) ImGui::Separator();
  for (size_t i = 0; i < e.info->presets.size(); ++i) {
    if (ImGui::MenuItem(e.info->presets[i].name.c_str())) {
      PluginState ns = presetStateKeepingData(*e.info, i, ps->data);
      ns.shown = ps->shown;
      setPluginState(a, e.target, ns, "load preset");
      pui::presetLoaded(e.target, e.info->type, e.info->presets[i].name, static_cast<int>(i));
    }
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Save preset to file..."))) savePresetDialog(a, e.target.owner, e.target.slot);
}

void deviceContextMenu(App& a, const Entry& e) {
  State& st = state();
  const uint64_t key = e.target.key();
  const bool collapsed = st.collapsed.count(key) > 0;
  const bool fx = !e.isInstrument;
  if (ImGui::MenuItem(e.enabled ? (fx ? i18n::tr("Bypass") : i18n::tr("Mute channel")) : (fx ? i18n::tr("Enable") : i18n::tr("Unmute channel"))))
    toggleEnabled(a, e);
  if (ImGui::MenuItem(collapsed ? i18n::tr("Expand") : i18n::tr("Collapse"))) {
    if (collapsed) st.collapsed.erase(key);
    else st.collapsed.insert(key);
  }
  if (e.isInstrument) {
    const bool miscOn = st.miscPages.count(key) > 0;
    if (ImGui::MenuItem(i18n::tr("Plugin"), nullptr, !miscOn) && miscOn) st.miscPages.erase(key);
    if (ImGui::MenuItem(i18n::tr("Misc"), nullptr, miscOn) && !miscOn) {
      st.miscPages.insert(key);
      if (e.hosted) hostedui::detachChainEmbed(e.target, "Device chain showing the Misc page");
    }
  }
  if (ImGui::MenuItem(i18n::tr("Show its window"), nullptr, floatingWindowOpen(a, e))) toggleFloatingWindow(a, e);
  ImGui::Separator();
  if (fx && ImGui::MenuItem(i18n::tr("Cut"))) {
    copyEffect(a, e);
    a.doc.setSlotPlugin(e.target.owner, e.target.slot, "");
  }
  if (fx && ImGui::MenuItem(i18n::tr("Copy"))) copyEffect(a, e);
  if (ImGui::MenuItem(i18n::tr("Paste effect after"), nullptr, false, !st.clipboard.type.empty())) pasteEffectAfter(a, e);
  if (fx && ImGui::MenuItem(i18n::tr("Duplicate"))) {
    const PluginState keep = st.clipboard;
    copyEffect(a, e);
    pasteEffectAfter(a, e);
    st.clipboard = keep;
  }
  if (ImGui::BeginMenu(i18n::tr("Replace"))) {
    swapDeviceItems(a, e.target.owner, e.target.slot);
    ImGui::EndMenu();
  }
  if (fx) {
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Remove effect"))) a.doc.setSlotPlugin(e.target.owner, e.target.slot, "");
  }
  ImGui::Separator();
  if (ImGui::MenuItem(pui::compareOnB(e.target) ? i18n::tr("Compare: switch to A") : i18n::tr("Compare: switch to B")))
    pui::compareFlip(a, e.target);
  if (ImGui::MenuItem(i18n::tr("Compare: copy to the other side"))) pui::compareStore(a, e.target);
  ImGui::Separator();
  pluginWindowMenu(a, e.target.owner, e.target.slot, true);
}

// Searchable inline effect picker popup (never pops open a floating effect window).
void drawAddEffectPopup(App& a, ObjectId track, int slot) {
  auto pick = [&](const std::string& type) {
    addEffectInline(a, track, slot, type);
    ImGui::CloseCurrentPopup();
  };
  if (favui::searchField(PluginKind::Effect, pick, "")) return;
  const auto favs = favui::favouritesOfKind(PluginKind::Effect);
  if (!favs.empty()) {
    ui::Label(i18n::tr("Favourites"));
    ImGui::PushID("favs");
    for (const PluginInfo* p : favs)
      if (favui::pickerRow(*p, false)) pick(p->type);
    ImGui::PopID();
    ImGui::Spacing();
  }
  for (const CatalogGroup& g : catalogGroups(PluginKind::Effect)) {
    ui::Label(g.category.c_str());
    for (const PluginInfo* p : g.items)
      if (favui::pickerRow(*p, false)) pick(p->type);
    ImGui::Spacing();
  }
  const auto inst = favui::installedOfKind(PluginKind::Effect);
  if (!inst.empty()) {
    ui::Label(i18n::tr("Installed"));
    for (const PluginInfo* p : inst) {
      std::string fmt, uid;
      const host::Format* f = host::splitType(p->type, fmt, uid) ? host::findFormat(fmt) : nullptr;
      if (favui::pickerRow(*p, false, f ? f->label : nullptr)) pick(p->type);
    }
  }
}

std::vector<int> hostedShownParams(const PluginState* ps, const PluginInfo* info) {
  std::vector<int> out;
  const int n = info ? static_cast<int>(info->params.size()) : 0;
  // Only what the person pinned: an installed plugin keeps its own interface (Show its window),
  // so the card never lists its parameters on its own.
  if (ps)
    for (int k : ps->shown)
      if (k >= 0 && k < n) out.push_back(k);
  return out;
}

void setHostedShown(App& a, const PluginTarget& t, const std::vector<int>& v) {
  if (t.isChannel())
    a.doc.editChannel(t.owner, "device parameters", [&](Channel& c) { c.plugin.shown = v; });
  else
    a.doc.editMixerTrack(t.owner, "device parameters", [&](MixerTrack& m) { m.slots[static_cast<size_t>(t.slot)].plugin.shown = v; });
}

const char* fallbackReasonBadge(devchain::EmbedFallbackReason r) {
  switch (r) {
    case devchain::EmbedFallbackReason::WaylandUnsupported: return i18n::tr("Wayland");
    case devchain::EmbedFallbackReason::SandboxedProcess: return i18n::tr("Sandboxed");
    case devchain::EmbedFallbackReason::TooTallForPanel: return i18n::tr("Panel too short");
    case devchain::EmbedFallbackReason::NoNativeInterface: return i18n::tr("Parameters");
    case devchain::EmbedFallbackReason::EmbedRefused: return i18n::tr("Own window");
    case devchain::EmbedFallbackReason::FloatingWindowOpen: return i18n::tr("Shown in window");
    case devchain::EmbedFallbackReason::None: return "";
  }
  return "";
}

const char* modeTag(devchain::HostedSlotMode m) {
  switch (m) {
    case devchain::HostedSlotMode::NativeEmbed: return "native";
    case devchain::HostedSlotMode::ShownInWindow: return "window";
    case devchain::HostedSlotMode::CompactCard: return "compact";
  }
  return "compact";
}

const char* reasonTag(devchain::EmbedFallbackReason r) {
  switch (r) {
    case devchain::EmbedFallbackReason::None: return "none";
    case devchain::EmbedFallbackReason::FloatingWindowOpen: return "floating";
    case devchain::EmbedFallbackReason::WaylandUnsupported: return "wayland";
    case devchain::EmbedFallbackReason::SandboxedProcess: return "sandboxed";
    case devchain::EmbedFallbackReason::NoNativeInterface: return "noui";
    case devchain::EmbedFallbackReason::TooTallForPanel: return "tootall";
    case devchain::EmbedFallbackReason::EmbedRefused: return "refused";
  }
  return "none";
}

// K-404 part 2: clean "Shown in window" card (single-editor guarantee whenever the plugin's
// floating/standalone window is open). Offers Focus window and Show inline / Close window.
void drawShownInWindowCard(App& a, const Entry& e, ImVec2 b0, ImVec2 b1) {
  const auto& P = pal();
  const float w = std::max(40.0f, b1.x - b0.x);
  const float h = std::max(40.0f, b1.y - b0.y);
  ImGui::SetCursorScreenPos(b0);
  ImGui::BeginChild("##showninwin", ImVec2(w, h), ImGuiChildFlags_None);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = ImGui::GetWindowPos();
  const ImVec2 p1(p0.x + w, p0.y + h);
  dl->AddRectFilled(p0, p1, theme::mix(P.surface950, P.surface900, 0.55f), theme::kRadiusSm);

  host::HostedInstance* hi = hostedInstanceFor(a, e.target);
  const bool canInline = hi && !hi->crashed() && !hi->sandboxed() && hi->backend()->editorAvailable() &&
                         !host::hostOptions(hi->hostedClass().type).genericEditor;
  const float pad = 10.0f;
  const float btnW = std::max(40.0f, w - 2.0f * pad);
  const float btnH = ImGui::GetFrameHeight();
  const char* note = canInline ? i18n::tr("This plugin is open in its own window. Bring it back inline or focus it.")
                               : i18n::tr("This plugin's interface is open in its own window.");
  const float noteFs = theme::kFontLabel;
  const float noteH = a.fontRegular->CalcTextSizeA(noteFs, 1e9f, btnW, note).y;
  const float blockH = 22.0f + 18.0f + noteH + 10.0f + btnH * 2.0f + 5.0f;
  float y = std::round(p0.y + std::max(6.0f, (h - blockH) * 0.5f));

  ui::drawIcon(dl, ui::Icon::WindowPopout, ImVec2(std::round(p0.x + w * 0.5f), y + 9.0f), 16.0f, P.hot);
  y += 22.0f;

  const char* title = i18n::tr("Shown in window");
  const float tfs = theme::kFontCaption + 1.5f;
  const float tw = a.fontBold->CalcTextSizeA(tfs, 1e9f, 0, title).x;
  dl->AddText(a.fontBold, tfs, ImVec2(std::round(p0.x + (w - tw) * 0.5f), y), P.text, title);
  y += 18.0f;

  dl->AddText(a.fontRegular, noteFs, ImVec2(p0.x + pad, y), P.textDim, note, nullptr, btnW);
  y += noteH + 10.0f;

  ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, y));
  if (ui::TextButton("Focus window", false, btnW, "Bring this plugin's window to the front"))
    hostedui::focusStandaloneWindow(a, e.target);
  y += btnH + 5.0f;

  ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, y));
  if (canInline) {
    // The card's main action (K-172): a primary button, never the toggle-on look.
    if (ui::PrimaryButton("Show inline", btnW, "Close the floating window and embed this plugin back in the Device chain"))
      hostedui::closeStandaloneWindow(a, e.target);
  } else {
    if (ui::TextButton("Close window", false, btnW, "Close this plugin's floating window"))
      hostedui::closeStandaloneWindow(a, e.target);
  }
  ImGui::EndChild();
}

// Compact fallback card body for an installed plugin (Wayland, sandboxed, generic, no UI, or
// panel too short for the plugin's minimum native size). Provides prominent Show its window,
// Configure (learned/shown parameters), preset selector, and format/reason status.
void drawHostedCardBody(App& a, const Entry& e, ImVec2 b0, ImVec2 b1, devchain::EmbedFallbackReason reason) {
  const auto& P = pal();
  State& st = state();
  const uint64_t key = e.target.key();
  const float w = std::max(40.0f, b1.x - b0.x);
  const float h = std::max(40.0f, b1.y - b0.y);
  ImGui::SetCursorScreenPos(b0);
  ImGui::BeginChild("##hostedbody", ImVec2(w, h), ImGuiChildFlags_None);
  std::string fmt, uid;
  const host::Format* f = host::splitType(e.type, fmt, uid) ? host::findFormat(fmt) : nullptr;
  host::HostedInstance* hi = hostedInstanceFor(a, e.target);
  const bool loading = hostedLoading(a, e.target);
  const bool winOpen = hostedui::standaloneWindowOpen(a, e.target);
  const bool conf = st.configuring.count(key) > 0;
  const float btnW = std::floor((w - 6.0f) * 0.5f);
  if (ui::TextButton(winOpen ? "Hide window" : "Show its window", !winOpen, btnW, "Show or hide this plugin's native window"))
    toggleFloatingWindow(a, e);
  ImGui::SameLine(0, 4);
  if (ui::TextButton(conf ? "Done" : "Configure", conf, btnW,
                     conf ? "Stop capturing touched controls" : "Touch controls in the plugin's window to pin them here")) {
    if (!st.configuring.erase(key)) {
      st.configuring.insert(key);
      st.seenTouched[key] = hostedLastTouched(e.target);
      if (!winOpen) toggleFloatingWindow(a, e);
    }
  }
  ImGui::Spacing();
  ImGui::PushFont(a.fontMono, theme::kFontLabel);
  if (loading) {
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Loading plugin..."));
  } else {
    const char* badge = f && f->label ? f->label : i18n::tr("Plugin");
    const char* why = fallbackReasonBadge(reason);
    if (why && *why)
      ImGui::TextColored(theme::vec(P.textFaint), "%s  \xC2\xB7  %s", badge, why);
    else
      ImGui::TextColored(theme::vec(P.textFaint), "%s  \xC2\xB7  %s", badge, e.sub.c_str());
  }
  ImGui::PopFont();
  // Inline preset selector when the plugin exposes programs or library presets.
  if (hi) {
    const int np = hostedui::presetCount(hi);
    if (np > 0) {
      int& cur = hostedui::presetIndex(e.target, hi);
      const std::string curName = cur >= 0 && cur < np ? hostedui::presetName(hi, cur) : std::string(i18n::tr("Plugin presets"));
      if (ui::BeginCombo("##hpreset", curName.c_str(), std::max(60.0f, w - 4.0f))) {
        presetPopupBody(a, e);
        ImGui::EndCombo();
      }
      ImGui::Spacing();
    }
  }
  const PluginState* ps = e.target.state(a.doc.song());
  std::vector<int> rows = hostedShownParams(ps, e.info);
  const int touched = hostedLastTouched(e.target);
  if (conf && touched >= 0 && touched != st.seenTouched[key]) {
    st.seenTouched[key] = touched;
    if (std::find(rows.begin(), rows.end(), touched) == rows.end()) {
      rows.push_back(touched);
      setHostedShown(a, e.target, rows);
    }
  }
  const bool showTemp = !conf && touched >= 0 && std::find(rows.begin(), rows.end(), touched) == rows.end() && e.info &&
                        touched < static_cast<int>(e.info->params.size());
  if (rows.empty() && !showTemp) {
    ImGui::Spacing();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(40.0f, w - 8.0f));
    const char* hintMsg = conf ? i18n::tr("Move a control in the plugin's window to add it to this card.")
                               : reason == devchain::EmbedFallbackReason::TooTallForPanel
                                     ? i18n::tr("Resize the Device chain panel taller to embed natively, or click Show its window.")
                                     : i18n::tr("Click Show its window for the native interface, or Configure to pin key parameters here.");
    ImGui::TextColored(theme::vec(P.textDim), "%s", hintMsg);
    ImGui::PopTextWrapPos();
  } else {
    const float remH = std::max(24.0f, ImGui::GetContentRegionAvail().y);
    ImGui::BeginChild("##hparams", ImVec2(0, remH), ImGuiChildFlags_None);
    const float rw = std::max(40.0f, ImGui::GetContentRegionAvail().x - 2.0f);
    for (size_t i = 0; i < rows.size(); ++i) {
      ImGui::PushID(static_cast<int>(i));
      hostedParamRow(a, e.target, rows[i], rw);
      ImGui::PopID();
    }
    if (showTemp) {
      ImGui::PushID("temp");
      hostedParamRow(a, e.target, touched, rw);
      ImGui::PopID();
    }
    ImGui::EndChild();
  }
  ImGui::EndChild();
}

// K-404 part 2: dispatches a hosted device body between ShownInWindow, live NativeEmbed, and
// CompactCard fallback. Returns the actual HostedSlotMode rendered this frame.
devchain::HostedSlotMode drawHostedBody(App& a, ImDrawList* dl, const Entry& e, const devchain::DeviceBox& box,
                                        ImVec2 b0, ImVec2 b1, ImRect scrollClip, float maxEmbedBodyW) {
  const auto& P = pal();
  State& st = state();
  const uint64_t key = e.target.key();
  if (e.embed.mode == devchain::HostedSlotMode::ShownInWindow) {
    if (st.configuring.count(key) > 0) {
      drawHostedCardBody(a, e, b0, b1, devchain::EmbedFallbackReason::FloatingWindowOpen);
      return devchain::HostedSlotMode::CompactCard;
    }
    drawShownInWindowCard(a, e, b0, b1);
    return devchain::HostedSlotMode::ShownInWindow;
  }
  if (e.embed.mode == devchain::HostedSlotMode::NativeEmbed) {
    const ImRect bodyRect(b0, b1);
    const float visW = std::min(b1.x, scrollClip.Max.x) - std::max(b0.x, scrollClip.Min.x);
    const float visH = std::min(b1.y, scrollClip.Max.y) - std::max(b0.y, scrollClip.Min.y);
    const bool bodyInView = bodyRect.Overlaps(scrollClip) && visW > 1.0f && visH > 1.0f;
    ImGui::SetCursorScreenPos(b0);
    if (hostedui::drawChainInterface(a, e.target, box.bodyW, box.bodyH, maxEmbedBodyW, bodyInView)) {
      dl->AddRect(b0, b1, theme::withAlpha(P.line, 0.7f), theme::kRadiusSm);
      return devchain::HostedSlotMode::NativeEmbed;
    }
    // Fell back on this frame (e.g., TooTallForPanel discovered on probe, or attach refused):
    // immediately render compact card so the user never sees a blank slot.
    const auto fresh = hostedui::probeChainEmbed(a, e.target, box.bodyH, maxEmbedBodyW);
    drawHostedCardBody(a, e, b0, b1, fresh.reason);
    return devchain::HostedSlotMode::CompactCard;
  }
  drawHostedCardBody(a, e, b0, b1, e.embed.reason);
  return devchain::HostedSlotMode::CompactCard;
}

ImU32 accentFor(const Entry& e) {
  const auto& P = pal();
  if (!e.enabled) return P.textFaint;
  if (e.info) {
    if (const PluginBrand* b = pluginBrand(e.info->type)) {
      const uint32_t role = pui::brandRole(b->family);
      if (role != 0) return theme::litRole(role);
    }
  }
  return e.isInstrument ? theme::litRole(theme::role::kStamp) : P.accent;
}

void drawCollapsedCard(App& a, ImDrawList* dl, const Entry& e, ImVec2 p0, float w, float h) {
  const auto& P = pal();
  State& st = state();
  const uint64_t key = e.target.key();
  const bool selected = st.selected == key;
  const ImVec2 p1(p0.x + w, p0.y + h);
  dl->AddRectFilled(p0, p1, selected ? theme::mix(P.surface800, P.surface700, 0.55f) : P.surface800, theme::kRadius);
  // Subtle top brand accent bar
  dl->AddRectFilled(ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x - 1, p0.y + 3), accentFor(e), theme::kRadiusSm, ImDrawFlags_RoundCornersTop);
  // Power LED
  ImGui::SetCursorScreenPos(ImVec2(p0.x + 3, p0.y + 5));
  if (ImGui::InvisibleButton("##led", ImVec2(w - 6, 16))) toggleEnabled(a, e);
  const bool ledHov = ImGui::IsItemHovered();
  ui::Hint(e.isInstrument ? "Mute or unmute this channel" : "Turn this effect on or off");
  drawPowerLed(dl, ImVec2(std::round(p0.x + w * 0.5f), p0.y + 13), e.enabled, ledHov);
  // Expand chevron
  if (headerIconBtn(dl, "##expand", ui::Icon::Right, ImVec2(p0.x + 5, p0.y + 23), w - 10, 18, false, "Expand this device editor"))
    st.collapsed.erase(key);
  // Clickable/draggable vertical strip body
  ImGui::SetCursorScreenPos(ImVec2(p0.x + 1, p0.y + 43));
  ImGui::InvisibleButton("##strip", ImVec2(w - 2, std::max(12.0f, h - 44)));
  if (ImGui::IsItemClicked()) st.selected = key;
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) st.collapsed.erase(key);
  ui::Hint(e.isInstrument ? "Double-click to expand" : "Double-click to expand; drag to reorder (Alt: copy)");
  if (!e.isInstrument && ImGui::BeginDragDropSource()) {
    const DragItem dd{e.target.owner, e.target.slot};
    ImGui::SetDragDropPayload(kDragPayload, &dd, sizeof dd);
    ImGui::TextUnformatted(e.name.c_str());
    ImGui::EndDragDropSource();
  }
  if (!e.isInstrument) acceptDropOnSlot(a, e.target.owner, e.target.slot, -1);
  if (ImGui::BeginPopupContextItem("##devmenu")) {
    deviceContextMenu(a, e);
    ImGui::EndPopup();
  }
  const float fs = theme::kFontCaption + 0.5f;
  // K-450: a built-in device's own icon under the strip's top buttons, the name reading up below it.
  float iconRoom = 0.0f;
  if (e.info && h > 90.0f &&
      ui::drawPluginIcon(dl, e.info->type, ImVec2(p0.x + w * 0.5f, p0.y + 56.0f), 14, ui::PluginIconSurface::DeviceBand, e.enabled ? 1.0f : 0.45f))
    iconRoom = 26.0f;  // (icon 49..63, 8 px under the chevron; the name 9 px below it)
  else if (e.info)
    ui::notePluginIconFallback(e.info->type, ui::PluginIconSurface::DeviceBand);
  const std::string label = fitText(a.fontBold, fs, e.name, std::max(12.0f, h - 54.0f - iconRoom));
  upwardText(dl, a.fontBold, fs, ImVec2(std::round(p0.x + (w - fs) * 0.5f), p1.y - 8.0f), e.enabled ? P.text : P.textDim, label);
  dl->AddRect(p0, p1, selected ? P.hot : P.line, theme::kRadius, 0, selected ? 1.5f : 1.0f);
}

// Sleek full-width horizontal collapsed title bar used in Vertical Stack mode (narrow portrait docks).
void drawCollapsedBarHorizontal(App& a, ImDrawList* dl, const Entry& e, ImVec2 p0, float w, float h) {
  const auto& P = pal();
  State& st = state();
  const uint64_t key = e.target.key();
  const bool selected = st.selected == key;
  const ImVec2 p1(p0.x + w, p0.y + h);
  dl->AddRectFilled(p0, p1, selected ? theme::mix(P.surface700, P.surface600, 0.35f) : theme::mix(P.surface800, P.surface700, 0.45f), theme::kRadius);
  dl->AddRectFilled(ImVec2(p0.x + 2, p0.y + 1), ImVec2(p1.x - 2, p0.y + 3), accentFor(e));
  const float by = p0.y + 4.0f, bh = h - 6.0f;
  float lx = p0.x + 4.0f;
  ImGui::SetCursorScreenPos(ImVec2(lx, by));
  if (ImGui::InvisibleButton("##led", ImVec2(16, bh))) toggleEnabled(a, e);
  drawPowerLed(dl, ImVec2(lx + 8.0f, p0.y + h * 0.5f + 0.5f), e.enabled, ImGui::IsItemHovered());
  ui::Hint(e.isInstrument ? "Mute or unmute this channel" : "Turn this effect on or off");
  lx += 17.0f;
  if (headerIconBtn(dl, "##expand", ui::Icon::Right, ImVec2(lx, by), 18, bh, false, "Expand this device editor"))
    st.collapsed.erase(key);
  lx += 19.0f;
  if (!e.isInstrument) {
    ImGui::SetCursorScreenPos(ImVec2(lx, by));
    ImGui::InvisibleButton("##grip", ImVec2(12, bh));
    ui::drawIcon(dl, ui::Icon::GripDots, ImVec2(lx + 6.0f, p0.y + h * 0.5f + 0.5f), 10.0f, ImGui::IsItemHovered() ? P.text : P.textFaint);
    ui::Hint("Drag to reorder this effect (hold Alt to copy)");
    if (ImGui::BeginDragDropSource()) {
      const DragItem dd{e.target.owner, e.target.slot};
      ImGui::SetDragDropPayload(kDragPayload, &dd, sizeof dd);
      ImGui::TextUnformatted(e.name.c_str());
      ImGui::EndDragDropSource();
    }
    lx += 13.0f;
  }
  float rx = p1.x - 4.0f;
  if (!e.isInstrument) {
    rx -= 18.0f;
    if (headerIconBtn(dl, "##remove", ui::Icon::Close, ImVec2(rx, by), 18, bh, false, "Remove this effect", true)) {
      if (e.hosted) hostedui::detachChainEmbed(e.target, "effect removed");
      a.doc.setSlotPlugin(e.target.owner, e.target.slot, "");
      dl->AddRect(p0, p1, selected ? P.hot : P.line, theme::kRadius, 0, selected ? 1.5f : 1.0f);
      return;
    }
    rx -= 2.0f;
  }
  rx -= 18.0f;
  const bool winOpen = floatingWindowOpen(a, e);
  if (headerIconBtn(dl, "##popout", ui::Icon::WindowPopout, ImVec2(rx, by), 18, bh, winOpen,
                    winOpen ? "Close floating window" : "Show its window"))
    toggleFloatingWindow(a, e);
  rx -= 3.0f;
  if (!e.isInstrument) {
    rx -= 20.0f;
    ImGui::SetCursorScreenPos(ImVec2(rx + 1.0f, p0.y + std::floor((h - 18.0f) * 0.5f) + 1.0f));
    ui::ParamKnob("##mix", slotMixParam(e.target.owner, e.target.slot), 8.5f);
    rx -= 3.0f;
  }
  const float nameW = std::max(10.0f, rx - lx);
  ImGui::SetCursorScreenPos(ImVec2(lx, p0.y + 2.0f));
  ImGui::InvisibleButton("##title", ImVec2(nameW, h - 3.0f));
  if (ImGui::IsItemClicked()) st.selected = key;
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) st.collapsed.erase(key);
  ui::Hint("Double-click to expand");
  if (!e.isInstrument) acceptDropOnSlot(a, e.target.owner, e.target.slot, -1);
  if (ImGui::BeginPopupContextItem("##devmenu")) {
    deviceContextMenu(a, e);
    ImGui::EndPopup();
  }
  const float fs = theme::kFontCaption + 1.0f;
  const float ty = theme::textTop(a.fontBold, fs, p0.y + 1.0f, h - 1.0f);
  const std::string label = fitText(a.fontBold, fs, e.name, nameW - 4.0f);
  dl->PushClipRect(ImVec2(lx, p0.y + 1.0f), ImVec2(lx + nameW, p0.y + h), true);
  dl->AddText(a.fontBold, fs, ImVec2(lx + 1.0f, ty), e.enabled ? P.text : P.textDim, label.c_str());
  dl->PopClipRect();
  dl->AddRect(p0, p1, selected ? P.hot : P.line, theme::kRadius, 0, selected ? 1.5f : 1.0f);
}

bool miscPageOn(const State& st, const Entry& e) {
  return e.isInstrument && st.miscPages.count(e.target.key()) > 0;
}

// A small header page tab ("Plugin" / "Misc") in the card's 26 px row, matching the channel
// window's own page switch without taking a second strip from the editor's height.
bool headerPageTab(App& a, ImDrawList* dl, const char* id, const char* label, ImVec2 p0, float w, float h, bool active, const char* hint) {
  const auto& P = pal();
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
  const bool hov = ImGui::IsItemHovered();
  const bool held = ImGui::IsItemActive();
  const ImVec2 p1(p0.x + w, p0.y + h);
  const ImU32 bg = active ? theme::withAlpha(P.hot, held ? 0.38f : 0.22f)
                          : held ? P.surface600
                                 : hov ? theme::withAlpha(P.surface600, 0.7f) : theme::withAlpha(P.surface700, 0.45f);
  dl->AddRectFilled(p0, p1, bg, theme::kRadiusSm);
  if (active) dl->AddRect(p0, p1, theme::withAlpha(P.hot, 0.55f), theme::kRadiusSm);
  const float fs = theme::kFontLabel;
  const char* tr = i18n::tr(label);
  const ImVec2 ts = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, tr);
  dl->AddText(a.fontRegular, fs, ImVec2(std::round(p0.x + (w - ts.x) * 0.5f), std::round(p0.y + (h - ts.y) * 0.5f)),
              active ? P.text : hov ? P.text : P.textDim, tr);
  if (hint) ui::Hint(hint);
  return clicked;
}

// The channel's Misc page (tuning, expression, cut groups, echo, layer/MIDI, macros and note
// processors) drawn inline in an instrument's Device chain card, the same content its channel
// window shows under the Misc tab. Content keeps the channel window's 600 px width and scrolls
// inside the card when the panel is shorter or narrower.
void drawInstrumentMiscBody(App& a, const Entry& e, ImVec2 b0, ImVec2 b1) {
  State& st = state();
  const float w = std::max(40.0f, b1.x - b0.x);
  const float h = std::max(40.0f, b1.y - b0.y);
  const ObjectId id = e.target.owner;
  ImGui::SetCursorScreenPos(b0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild("##hostedmisc", ImVec2(w, h), ImGuiChildFlags_None,
                    ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_AlwaysVerticalScrollbar);
  ImGui::PopStyleVar();
  if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) st.miscBodyHovered = true;
  const float contentW = devchain::kMiscPageW;
  // Establish the content width so a narrow card (portrait stack) gets a horizontal scrollbar.
  if (ImGui::GetContentRegionAvail().x < contentW) ImGui::Dummy(ImVec2(contentW, 0.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(theme::kS2, theme::kS2));
  drawNoteSettingsPart(a, id, -1);
  ImGui::Dummy(ImVec2(0.0f, theme::kS2));
  macroui::drawPanel(a, id, contentW);
  const Song& s = a.doc.song();
  const Channel* c = s.channel(id);
  if (!e.info || e.info->noteFxPanel || (c && !c->noteFx.empty())) {
    ImGui::Dummy(ImVec2(0.0f, theme::kS1));
    packs::modulation::drawChannelNoteFx(a, id, contentW);
  }
  ImGui::PopStyleVar();
  ImGui::EndChild();
}

devchain::HostedSlotMode drawExpandedCard(App& a, ImDrawList* dl, const Entry& e, const devchain::DeviceBox& box, ImVec2 p0, ImRect scrollClip,
                                          float maxEmbedBodyW) {
  const auto& P = pal();
  State& st = state();
  const uint64_t key = e.target.key();
  const bool selected = st.selected == key;
  bool miscPage = miscPageOn(st, e);
  const float w = box.w, h = box.h;
  const ImVec2 p1(p0.x + w, p0.y + h);
  const float hdrH = devchain::kHeaderH;

  // Card frame & header background
  dl->AddRectFilled(p0, p1, theme::mix(P.surface900, P.surface800, 0.5f), theme::kRadius);
  const ImU32 hdrBg = selected ? theme::mix(P.surface700, P.surface600, 0.35f) : theme::mix(P.surface800, P.surface700, 0.5f);
  dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + hdrH), hdrBg, theme::kRadius, ImDrawFlags_RoundCornersTop);
  dl->AddRectFilled(ImVec2(p0.x + 2, p0.y + 1), ImVec2(p1.x - 2, p0.y + 3), accentFor(e));
  dl->AddLine(ImVec2(p0.x + 1, p0.y + hdrH), ImVec2(p1.x - 1, p0.y + hdrH), P.line);

  // ---- Header bar: left controls (LED, collapse, drag handle) ----
  const float by = p0.y + 4.0f, bh = hdrH - 6.0f;
  float lx = p0.x + 4.0f;
  ImGui::SetCursorScreenPos(ImVec2(lx, by));
  if (ImGui::InvisibleButton("##led", ImVec2(16, bh))) toggleEnabled(a, e);
  const bool ledHov = ImGui::IsItemHovered();
  ui::Hint(e.isInstrument ? "Mute or unmute this channel" : "Turn this effect on or off");
  drawPowerLed(dl, ImVec2(lx + 8.0f, p0.y + hdrH * 0.5f + 0.5f), e.enabled, ledHov);
  lx += 17.0f;

  if (headerIconBtn(dl, "##collapse", ui::Icon::ChevronDown, ImVec2(lx, by), 18, bh, false, "Collapse to a slim strip"))
    st.collapsed.insert(key);
  lx += 19.0f;

  if (!e.isInstrument) {
    const ImVec2 g0(lx, by);
    ImGui::SetCursorScreenPos(g0);
    ImGui::InvisibleButton("##grip", ImVec2(12, bh));
    const bool gHov = ImGui::IsItemHovered();
    ui::drawIcon(dl, ui::Icon::GripDots, ImVec2(g0.x + 6.0f, p0.y + hdrH * 0.5f + 0.5f), 10.0f, gHov ? P.text : P.textFaint);
    ui::Hint("Drag to reorder this effect (hold Alt to copy)");
    if (ImGui::BeginDragDropSource()) {
      const DragItem dd{e.target.owner, e.target.slot};
      ImGui::SetDragDropPayload(kDragPayload, &dd, sizeof dd);
      ImGui::TextUnformatted(e.name.c_str());
      ImGui::EndDragDropSource();
    }
    lx += 13.0f;
  }

  // ---- Header bar: right controls (laid out right-to-left so zero overlap is guaranteed) ----
  float rx = p1.x - 4.0f;
  if (!e.isInstrument) {
    rx -= 18.0f;
    if (headerIconBtn(dl, "##remove", ui::Icon::Close, ImVec2(rx, by), 18, bh, false, "Remove this effect", true)) {
      if (e.hosted) hostedui::detachChainEmbed(e.target, "effect removed");
      a.doc.setSlotPlugin(e.target.owner, e.target.slot, "");
      dl->AddRect(p0, p1, selected ? P.hot : P.line, theme::kRadius, 0, selected ? 1.5f : 1.0f);
      return devchain::HostedSlotMode::CompactCard;
    }
    rx -= 2.0f;
  }
  rx -= 18.0f;
  if (headerIconBtn(dl, "##menubtn", ui::Icon::More, ImVec2(rx, by), 18, bh, false, "Device menu")) ImGui::OpenPopup("##devmenu");
  rx -= 2.0f;

  rx -= 18.0f;
  const bool winOpen = floatingWindowOpen(a, e);
  if (headerIconBtn(dl, "##popout", ui::Icon::WindowPopout, ImVec2(rx, by), 18, bh, winOpen,
                    winOpen ? "Close floating window" : "Show its window"))
    toggleFloatingWindow(a, e);
  rx -= 3.0f;

  // K-405: a Junction (a branched part of the chain) opens in Braid, the graph view.
  if ((e.type == "gl.patcherfx" || e.type == "gl.patcher") && rx - lx > 150.0f) {
    const char* glabel = i18n::tr("Edit graph");
    const float fs = theme::kFontLabel;
    const float gw = std::round(a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, glabel).x + 14.0f);
    rx -= gw;
    ImGui::SetCursorScreenPos(ImVec2(rx, by));
    if (ImGui::InvisibleButton("Edit graph##dcgraph", ImVec2(gw, bh))) {
      const Channel* owner = e.isInstrument ? a.doc.song().channel(e.target.owner) : nullptr;
      braidui::editGraph(a, owner ? owner->mixerTrack : e.target.owner, e.isInstrument ? -1 : e.target.slot);
    }
    const bool gh = ImGui::IsItemHovered();
    dl->AddRectFilled(ImVec2(rx, by), ImVec2(rx + gw, by + bh), gh ? theme::mix(P.surface700, P.surface600, 0.6f) : P.surface700, theme::kRadiusSm);
    dl->AddRect(ImVec2(rx, by), ImVec2(rx + gw, by + bh), gh ? P.lineStrong : P.line, theme::kRadiusSm);
    dl->AddText(a.fontRegular, fs, ImVec2(rx + 7.0f, theme::textTop(a.fontRegular, fs, by, bh)), gh ? P.text : P.textDim, glabel);
    ui::Hint("Open this Junction's devices and cables in Braid, the graph view of the chain");
    rx -= 3.0f;
  }

  // Effects: compact wet/dry mix dial right in the header
  if (!e.isInstrument) {
    rx -= 20.0f;
    ImGui::SetCursorScreenPos(ImVec2(rx + 1.0f, p0.y + std::floor((hdrH - 18.0f) * 0.5f) + 1.0f));
    ui::ParamKnob("##mix", slotMixParam(e.target.owner, e.target.slot), 8.5f);
    rx -= 3.0f;
  }

  // Preset controls (<, menu, >): only show for hosted plugins that actually expose presets (never
  // reserve 54 px on 0-preset plugins or duplicate compact-card body dropdowns) and preserve
  // generous title room so plugin names remain legible.
  host::HostedInstance* hi = e.hosted ? hostedInstanceFor(a, e.target) : nullptr;
  const bool compactHasBodyPresets = e.hosted && e.embed.mode == devchain::HostedSlotMode::CompactCard;
  const bool hasPresets = e.hosted ? (hi && hostedui::presetCount(hi) > 0 && !compactHasBodyPresets) : (e.info != nullptr);
  const bool pageSwitch = e.isInstrument;
  float pageTabsW = 0.0f;
  if (pageSwitch) {
    const float pfs = theme::kFontLabel;
    pageTabsW = std::round(a.fontRegular->CalcTextSizeA(pfs, 1e9f, 0, i18n::tr("Plugin")).x + 12.0f) +
                std::round(a.fontRegular->CalcTextSizeA(pfs, 1e9f, 0, i18n::tr("Misc")).x + 12.0f) + 2.0f + 4.0f;
  }
  const float minTitleRoom = e.hosted ? 96.0f : 52.0f;
  if (hasPresets && rx - 52.0f - pageTabsW - lx >= minTitleRoom) {
    rx -= 16.0f;
    if (headerIconBtn(dl, "##pnext", ui::Icon::Right, ImVec2(rx, by), 16, bh, false, "Next preset")) stepDevicePreset(a, e, 1);
    rx -= 17.0f;
    if (headerIconBtn(dl, "##plist", ui::Icon::ListBullets, ImVec2(rx, by), 16, bh, false, "Presets")) ImGui::OpenPopup("##presets");
    rx -= 17.0f;
    if (headerIconBtn(dl, "##pprev", ui::Icon::Left, ImVec2(rx, by), 16, bh, false, "Previous preset")) stepDevicePreset(a, e, -1);
    rx -= 4.0f;
  }
  if (ImGui::BeginPopup("##presets")) {
    presetPopupBody(a, e);
    ImGui::EndPopup();
  }
  if (pageSwitch) {
    const float pfs = theme::kFontLabel;
    const float pw = std::round(a.fontRegular->CalcTextSizeA(pfs, 1e9f, 0, i18n::tr("Plugin")).x + 12.0f);
    const float mw = std::round(a.fontRegular->CalcTextSizeA(pfs, 1e9f, 0, i18n::tr("Misc")).x + 12.0f);
    rx -= pw + mw + 2.0f;
    if (headerPageTab(a, dl, "Plugin##pageplugin", "Plugin", ImVec2(rx, by), pw, bh, !miscPage,
                      "The plugin's own interface")) {
      if (miscPage) {
        st.miscPages.erase(key);
        miscPage = false;
      }
    }
    if (headerPageTab(a, dl, "Misc##pagemisc", "Misc", ImVec2(rx + pw + 2.0f, by), mw, bh, miscPage,
                      "This channel's Misc page: tuning, polyphony, cut groups, echo, layering, MIDI, macros and note processors")) {
      if (!miscPage) {
        st.miscPages.insert(key);
        miscPage = true;
        if (e.hosted) hostedui::detachChainEmbed(e.target, "Device chain showing the Misc page");
      }
    }
    rx -= 4.0f;
  }

  // ---- Header title (fills remaining [lx, rx]) ----
  const float nameW = std::max(10.0f, rx - lx);
  ImGui::SetCursorScreenPos(ImVec2(lx, p0.y + 2.0f));
  ImGui::InvisibleButton("##title", ImVec2(nameW, hdrH - 3.0f));
  if (ImGui::IsItemClicked()) st.selected = key;
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) st.collapsed.insert(key);
  ui::Hint(e.isInstrument ? "Click to select, double-click to collapse"
                          : "Click to select, double-click to collapse; drag to reorder (Alt: copy)");
  if (!e.isInstrument && ImGui::BeginDragDropSource()) {
    const DragItem dd{e.target.owner, e.target.slot};
    ImGui::SetDragDropPayload(kDragPayload, &dd, sizeof dd);
    ImGui::TextUnformatted(e.name.c_str());
    ImGui::EndDragDropSource();
  }
  if (!e.isInstrument) acceptDropOnSlot(a, e.target.owner, e.target.slot, -1);
  if (ImGui::BeginPopupContextItem("##devmenu")) {
    deviceContextMenu(a, e);
    ImGui::EndPopup();
  }
  miscPage = miscPageOn(st, e);
  const float fs = theme::kFontCaption + 1.0f;
  const float ty = theme::textTop(a.fontBold, fs, p0.y + 1.0f, hdrH - 1.0f);
  dl->PushClipRect(ImVec2(lx, p0.y + 1.0f), ImVec2(lx + nameW, p0.y + hdrH), true);
  // K-450: a built-in device's own icon before its name, as on the Clips band's cards.
  float iconW = 0.0f;
  if (e.info && nameW > 40.0f &&
      ui::drawPluginIcon(dl, e.info->type, ImVec2(lx + 8.0f, p0.y + 1.0f + (hdrH - 1.0f) * 0.5f), 14, ui::PluginIconSurface::DeviceBand,
                         e.enabled ? 1.0f : 0.45f))
    iconW = 22.0f;
  else if (e.info)
    ui::notePluginIconFallback(e.info->type, ui::PluginIconSurface::DeviceBand);
  const std::string titleStr = fitText(a.fontBold, fs, e.name, nameW - 4.0f - iconW);
  dl->AddText(a.fontBold, fs, ImVec2(lx + 1.0f + iconW, ty), e.enabled ? P.text : P.textDim, titleStr.c_str());
  dl->PopClipRect();

  // ---- Card body ----
  const ImVec2 b0(p0.x + devchain::kPadX, p0.y + hdrH + devchain::kPadY);
  const ImVec2 b1(p1.x - devchain::kPadX, p1.y - devchain::kPadY);
  devchain::HostedSlotMode renderedMode = devchain::HostedSlotMode::CompactCard;
  if (miscPage) {
    drawInstrumentMiscBody(a, e, b0, b1);
    renderedMode = devchain::HostedSlotMode::CompactCard;
  } else if (e.hosted) {
    renderedMode = drawHostedBody(a, dl, e, box, b0, b1, scrollClip, maxEmbedBodyW);
  } else {
    // Centre horizontally & vertically inside the snapped wrapper body.
    const float offX = std::max(0.0f, std::floor((box.bodyW - box.scaledW) * 0.5f));
    const float offY = std::max(0.0f, std::floor((box.bodyH - box.scaledH) * 0.5f));
    ImRect clip(b0, b1);
    clip.ClipWithFull(scrollClip);
    ImGui::SetCursorScreenPos(ImVec2(b0.x + offX, b0.y + offY));
    edzoomui::beginInline(e.zoomKey, e.type, e.designW, box.scale, clip.Min, clip.Max);
    if (e.info) {
      drawPluginBody(a, e.target, e.designW);
    } else if (e.isInstrument) {
      // a plugin this computer or version does not have (missing, held): its placeholder, never the Layer editor
      const Channel* ich = a.doc.song().channel(e.target.owner);
      if (ich && !ich->plugin.type.empty() && !ich->isLayer())
        drawPluginBody(a, e.target, e.designW);
      else
        layerui::drawEditor(a, e.target.owner, e.designW);
    }
    edzoomui::endInline(e.zoomKey);
    if (!e.enabled) {
      // Subtle visual bypass veil over the body (drawn on the parent list behind/with crisp border).
      dl->AddRectFilled(b0, b1, theme::withAlpha(P.surface950, 0.30f), theme::kRadiusSm);
    }
  }
  // Drop presets / samples from browser onto the card
  ImGui::SetCursorScreenPos(p0);
  browserui::pluginWindowDropTarget(a, e.target);

  // Outer crisp border
  dl->AddRect(p0, p1, selected ? P.hot : P.line, theme::kRadius, 0, selected ? 1.5f : 1.0f);
  return renderedMode;
}

void drawAddCard(App& a, ImDrawList* dl, const MixerTrack* mt, int freeSl, bool onMaster, ImVec2 p0, float w, float h) {
  const auto& P = pal();
  const ImVec2 p1(p0.x + w, p0.y + h);
  const bool dragging = ImGui::GetDragDropPayload() != nullptr;
  dl->AddRectFilled(p0, p1, theme::withAlpha(P.surface800, 0.55f), theme::kRadius);
  dl->AddRect(p0, p1, dragging ? P.hot : theme::withAlpha(P.lineStrong, 0.7f), theme::kRadius, 0, dragging ? 1.5f : 1.0f);

  // Whole card acts as drop target (browser plugin/file or reorder-to-end).
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##adddrop", ImVec2(w, h));
  if (mt && freeSl >= 0) {
    int lastUsed = -1;
    for (int k = 0; k < kEffectSlots; ++k)
      if (!mt->slots[static_cast<size_t>(k)].plugin.type.empty()) lastUsed = k;
    acceptDropOnSlot(a, mt->id, std::max(0, lastUsed), freeSl);
  }

  const float pad = 10.0f;
  const float btnW = std::max(40.0f, w - 2.0f * pad);
  const float btnH = ImGui::GetFrameHeight();
  const bool showMasterBtn = onMaster && h >= 136.0f;
  const float blockH = (freeSl >= 0 ? (btnH * 2.0f + 8.0f) : btnH) + (showMasterBtn ? btnH + 8.0f : 0.0f) + 18.0f;
  float y = std::round(p0.y + std::max(8.0f, (h - blockH) * 0.5f));

  // Track caption
  if (mt) {
    const Song& s = a.doc.song();
    const int idx = s.mixerIndex(mt->id);
    const std::string trk = idx == 0 ? std::string(i18n::tr("Master")) : mixerTrackName(s, static_cast<size_t>(idx));
    const std::string fit = fitText(a.fontMono, theme::kFontLabel, trk, btnW);
    const float tw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, fit.c_str()).x;
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(std::round(p0.x + (w - tw) * 0.5f), y), P.textDim, fit.c_str());
    y += 18.0f;
  }

  if (mt && freeSl >= 0) {
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, y));
    if (ui::TextButton("+ Add effect", false, btnW, "Add an effect to this mixer track inline")) ImGui::OpenPopup("##addfx");
    if (ImGui::BeginPopup("##addfx")) {
      ImGui::BeginChild("##addfxlist", ImVec2(240, 340), ImGuiChildFlags_None);
      drawAddEffectPopup(a, mt->id, freeSl);
      ImGui::EndChild();
      ImGui::EndPopup();
    }
    y += btnH + 6.0f;
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, y));
    if (ui::TextButton("+ Junction", false, btnW, "Insert a modular Junction FX patch into this device chain"))
      addEffectInline(a, mt->id, freeSl, "gl.patcherfx");
    y += btnH + 6.0f;
  } else {
    const std::string full = fitText(a.fontRegular, theme::kFontLabel, i18n::tr("All slots full"), btnW);
    const float tw = a.fontRegular->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, full.c_str()).x;
    dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(std::round(p0.x + (w - tw) * 0.5f), y + 4.0f), P.textDim, full.c_str());
    y += btnH + 6.0f;
  }

  if (showMasterBtn) {
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, y));
    if (ui::TextButton("Master chain", a.showMaster, btnW, "Open the Master chain window")) {
      a.showMaster = true;
      a.focusWindow = "Master chain";
    }
  }
}

// Compact horizontal end-of-stack add card for portrait Vertical Stack mode.
void drawVerticalAddCard(App& a, ImDrawList* dl, const MixerTrack* mt, int freeSl, ImVec2 p0, float w, float h) {
  const auto& P = pal();
  const ImVec2 p1(p0.x + w, p0.y + h);
  const bool dragging = ImGui::GetDragDropPayload() != nullptr;
  dl->AddRectFilled(p0, p1, theme::withAlpha(P.surface800, 0.55f), theme::kRadius);
  dl->AddRect(p0, p1, dragging ? P.hot : theme::withAlpha(P.lineStrong, 0.7f), theme::kRadius, 0, dragging ? 1.5f : 1.0f);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##vadddrop", ImVec2(w, h));
  if (mt && freeSl >= 0) {
    int lastUsed = -1;
    for (int k = 0; k < kEffectSlots; ++k)
      if (!mt->slots[static_cast<size_t>(k)].plugin.type.empty()) lastUsed = k;
    acceptDropOnSlot(a, mt->id, std::max(0, lastUsed), freeSl);
  }
  const float pad = 8.0f;
  const float btnH = ImGui::GetFrameHeight();
  const float yCaption = p0.y + 8.0f;
  if (mt) {
    const Song& s = a.doc.song();
    const int idx = s.mixerIndex(mt->id);
    const std::string trk = idx == 0 ? std::string(i18n::tr("Master")) : mixerTrackName(s, static_cast<size_t>(idx));
    const std::string fit = fitText(a.fontMono, theme::kFontLabel, trk, w - 2.0f * pad);
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(p0.x + pad, yCaption), P.textDim, fit.c_str());
  }
  const float yBtn = p0.y + std::max(26.0f, h - btnH - 10.0f);
  if (mt && freeSl >= 0) {
    const float halfW = std::max(40.0f, std::floor((w - 2.0f * pad - 6.0f) * 0.5f));
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, yBtn));
    if (ui::TextButton("+ Add effect", false, halfW, "Add an effect to this mixer track inline")) ImGui::OpenPopup("##vaddfx");
    if (ImGui::BeginPopup("##vaddfx")) {
      ImGui::BeginChild("##vaddfxlist", ImVec2(240, 340), ImGuiChildFlags_None);
      drawAddEffectPopup(a, mt->id, freeSl);
      ImGui::EndChild();
      ImGui::EndPopup();
    }
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad + halfW + 6.0f, yBtn));
    if (ui::TextButton("+ Junction", false, halfW, "Insert a modular Junction FX patch into this device chain"))
      addEffectInline(a, mt->id, freeSl, "gl.patcherfx");
  } else {
    const std::string full = fitText(a.fontRegular, theme::kFontLabel, i18n::tr("All slots full"), w - 2.0f * pad);
    dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(p0.x + pad, yBtn + 4.0f), P.textDim, full.c_str());
  }
}

// Sleek 26 px Device chain top context & action bar (always visible at every dock position).
void drawTopBar(App& a, ImDrawList* dl, const Channel* ch, const MixerTrack* mt, int freeSl, const std::vector<Entry>& entries,
                ImVec2 p0, float w) {
  const auto& P = pal();
  State& st = state();
  const Song& s = a.doc.song();
  const float h = devchain::kTopBarH;
  const ImVec2 p1(p0.x + w, p0.y + h);

  dl->AddRectFilled(p0, p1, theme::mix(P.surface800, P.surface900, 0.45f));
  dl->AddLine(ImVec2(p0.x, p1.y - 1.0f), ImVec2(p1.x, p1.y - 1.0f), P.line, 1.0f);

  // Right-side actions (laid out right-to-left so zero overlap is guaranteed even at 335 px width).
  float rx = p1.x - 6.0f;
  const float btnH = 20.0f;
  const float by = std::round(p0.y + (h - btnH) * 0.5f);

  // Collapse all / Expand all toggle
  bool anyExpanded = false;
  for (const Entry& e : entries)
    if (st.collapsed.count(e.target.key()) == 0) anyExpanded = true;
  rx -= 22.0f;
  if (headerIconBtn(dl, "##dc_collall", anyExpanded ? ui::Icon::ChevronUp : ui::Icon::ChevronDown, ImVec2(rx, by), 22.0f, btnH, false,
                    anyExpanded ? "Collapse all devices" : "Expand all devices")) {
    if (anyExpanded) {
      for (const Entry& e : entries) st.collapsed.insert(e.target.key());
    } else {
      for (const Entry& e : entries) st.collapsed.erase(e.target.key());
    }
  }
  rx -= 4.0f;

  auto topActionBtn = [&](const char* id, const char* label, float bw, const char* hint) -> bool {
    rx -= bw;
    ImGui::SetCursorScreenPos(ImVec2(rx, by));
    const bool hit = ImGui::InvisibleButton(id, ImVec2(bw, btnH));
    const bool hov = ImGui::IsItemHovered();
    const bool act = ImGui::IsItemActive();
    const ImVec2 q0(rx, by), q1(rx + bw, by + btnH);
    const ImU32 fill = act ? P.surface600 : hov ? theme::mix(P.surface700, P.surface600, 0.6f) : P.surface700;
    dl->AddRectFilled(q0, q1, fill, theme::kRadiusSm);
    dl->AddRect(q0, q1, hov ? P.lineStrong : P.line, theme::kRadiusSm);
    const float fs = theme::kFontLabel;
    const char* tr = i18n::tr(label);
    const ImVec2 ts = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, tr);
    dl->AddText(a.fontRegular, fs, ImVec2(std::round(q0.x + (bw - ts.x) * 0.5f), std::round(q0.y + (btnH - ts.y) * 0.5f)),
                hov ? P.text : P.textDim, tr);
    ui::Hint(hint);
    rx -= 4.0f;
    return hit;
  };

  if (mt && freeSl >= 0) {
    if (w >= 290.0f) {
      if (topActionBtn("##tb_junc", "+ Junction", 70.0f, "Insert a modular Junction FX patch into this device chain"))
        addEffectInline(a, mt->id, freeSl, "gl.patcherfx");
    }
    if (topActionBtn("##tb_addfx", "+ Effect", 62.0f, "Add an effect to this mixer track inline"))
      ImGui::OpenPopup("##topbar_addfx");
    if (ImGui::BeginPopup("##topbar_addfx")) {
      ImGui::BeginChild("##topbar_addfxlist", ImVec2(240, 340), ImGuiChildFlags_None);
      drawAddEffectPopup(a, mt->id, freeSl);
      ImGui::EndChild();
      ImGui::EndPopup();
    }
  }

  // Left-side context: the Row | Braid switch (K-405), then track/channel color indicator + bold
  // name + muted device count / track caption.
  float lx = p0.x + 6.0f;
  if (rx - lx > braidui::switchWidth() + 80.0f) lx += braidui::drawSwitch(a, dl, ImVec2(lx, by), btnH) + 10.0f;
  const ImU32 barCol = ch ? theme::litRole(theme::role::kStamp) : P.accent;
  dl->AddRectFilled(ImVec2(lx, p0.y + 6.0f), ImVec2(lx + 3.0f, p1.y - 6.0f), barCol, 1.5f);
  lx += 9.0f;

  std::string mainName;
  std::string routeSub;
  if (ch) {
    mainName = ch->name.empty() ? std::string(i18n::tr("Channel")) : ch->name;
    if (mt) {
      const int idx = s.mixerIndex(mt->id);
      const std::string trk = idx == 0 ? std::string(i18n::tr("Master")) : mixerTrackName(s, static_cast<size_t>(idx));
      if (!trk.empty() && trk != mainName) routeSub = trk;
    }
  } else if (mt) {
    const int idx = s.mixerIndex(mt->id);
    mainName = idx == 0 ? std::string(i18n::tr("Master")) : mixerTrackName(s, static_cast<size_t>(idx));
  }
  const float availNameW = std::max(24.0f, rx - lx - 4.0f);
  const float nameFs = theme::kFontCaption + 1.0f;
  const std::string fitName = fitText(a.fontBold, nameFs, mainName, availNameW);
  const float nameW = a.fontBold->CalcTextSizeA(nameFs, 1e9f, 0, fitName.c_str()).x;
  dl->AddText(a.fontBold, nameFs, ImVec2(lx, theme::textTop(a.fontBold, nameFs, p0.y, h - 1.0f)), P.text, fitName.c_str());
  lx += nameW + 8.0f;

  // Muted count / routing caption when enough horizontal room remains (zero crowding at 335 px).
  const float remSubW = rx - lx - 10.0f;
  if (remSubW >= 54.0f) {
    char countBuf[48];
    const size_t n = entries.size();
    std::snprintf(countBuf, sizeof countBuf, "%zu %s", n, n == 1 ? i18n::tr("device") : i18n::tr("devices"));
    std::string subStr = routeSub.empty() ? std::string(countBuf) : (std::string(countBuf) + "  \xC2\xB7  " + routeSub);
    const float subFs = theme::kFontLabel;
    if (w < 380.0f || a.fontMono->CalcTextSizeA(subFs, 1e9f, 0, subStr.c_str()).x + 6.0f > remSubW) subStr = countBuf;
    const std::string fitSub = fitText(a.fontMono, subFs, subStr, remSubW);
    dl->AddText(a.fontMono, subFs, ImVec2(lx, theme::textTop(a.fontMono, subFs, p0.y, h - 1.0f)), P.textDim, fitSub.c_str());
  }
}

void resolveTargets(App& a, const Channel*& outCh, const MixerTrack*& outMt) {
  const Song& s = a.doc.song();
  State& st = state();
  const ObjectId curCh = a.selChannel;
  const ObjectId curMt = a.selMixer;

  if (curCh != st.lastSelChannel) {
    st.lastSelChannel = curCh;
    st.busFocus = kNoId;
  }
  if (curMt != st.lastSelMixer) {
    st.lastSelMixer = curMt;
    const Channel* ch = s.channel(curCh);
    const ObjectId chMt = ch ? (ch->mixerTrack != kNoId ? ch->mixerTrack : s.masterId()) : kNoId;
    if (curMt != kNoId && curMt != chMt) st.busFocus = curMt;
    else st.busFocus = kNoId;
  }

  if (st.busFocus != kNoId) {
    if (const MixerTrack* mt = s.mixerTrack(st.busFocus)) {
      outCh = nullptr;
      outMt = mt;
      return;
    }
    st.busFocus = kNoId;
  }

  const Channel* ch = s.channel(curCh);
  if (!ch && !s.channels.empty()) ch = &s.channels.front();
  outCh = ch;
  if (ch) {
    outMt = s.mixerTrack(ch->mixerTrack);
    if (!outMt && !s.mixer.empty()) outMt = &s.mixer[0];
  } else {
    outMt = s.mixerTrack(curMt);
    if (!outMt && !s.mixer.empty()) outMt = &s.mixer[0];
  }
}

}  // namespace

void draw(App& a) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  State& st = state();

  if (st.devResize.x > 0.0f && st.devResize.y > 0.0f) {
    if (ImGuiWindow* root = ImGui::GetCurrentWindow() ? ImGui::GetCurrentWindow()->RootWindow : nullptr)
      ImGui::SetWindowSize(root, st.devResize, ImGuiCond_Always);
    st.devResize = ImVec2(0, 0);
  }

  const Channel* ch = nullptr;
  const MixerTrack* mt = nullptr;
  resolveTargets(a, ch, mt);

  if (!ch && !mt) {
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    ui::EmptyState(ImGui::GetWindowDrawList(), p0, ImVec2(p0.x + av.x, p0.y + std::max(av.y, 60.0f)), "No device",
                   "Select a channel or mixer track: its instrument and effects show here");
    ImGui::Dummy(ImVec2(av.x, std::max(av.y, 60.0f)));
    return;
  }

  // K-405: Braid, the graph view of the same chain, when chosen for this layout.
  if (braidui::enabled(a)) {
    braidui::draw(a, ch ? ch->id : kNoId, mt ? mt->id : kNoId);
    return;
  }

  // Build signal-order entries: instrument first, then mixer track's occupied effect slots.
  std::vector<Entry> entries;
  if (ch) {
    Entry e;
    e.target = PluginTarget{ch->id, -1};
    e.info = findPlugin(ch->plugin.type);
    e.type = e.info ? e.info->type : std::string("(layer)");
    e.name = e.info ? e.info->name : ch->name;
    e.sub = i18n::tr("Instrument");
    e.isInstrument = true;
    e.hosted = isHostedType(ch->plugin.type);
    e.enabled = !ch->muted;
    e.designW = e.info && e.info->editorWidth > 0 ? e.info->editorWidth : (!e.info ? layerui::editorWidth() : 600.0f);
    e.zoomKey = "dc_" + std::to_string(e.target.key());
    e.designH = edzoomui::inlineDesignSize(e.zoomKey, e.type, e.designW).y;
    entries.push_back(std::move(e));
  }
  const int freeSl = firstFreeSlot(mt);
  if (mt) {
    for (int k = 0; k < kEffectSlots; ++k) {
      const EffectSlot& sl = mt->slots[static_cast<size_t>(k)];
      if (sl.plugin.type.empty()) continue;
      const PluginInfo* fx = findPlugin(sl.plugin.type);
      const bool hosted = isHostedType(sl.plugin.type);
      if (!fx && !hosted) continue;
      Entry e;
      e.target = PluginTarget{mt->id, k};
      e.info = fx;
      e.type = sl.plugin.type;
      e.name = fx ? fx->name : sl.plugin.type;
      e.sub = std::string(i18n::tr("Slot")) + " " + std::to_string(k + 1);
      e.isInstrument = false;
      e.hosted = hosted;
      e.enabled = sl.enabled;
      e.designW = fx && fx->editorWidth > 0 ? fx->editorWidth : (sl.plugin.type == "gl.eq" ? 780.0f : 600.0f);
      e.zoomKey = "dc_" + std::to_string(e.target.key());
      e.designH = edzoomui::inlineDesignSize(e.zoomKey, e.type, e.designW).y;
      entries.push_back(std::move(e));
    }
  }

  // Apply pending dev commands before laying out this frame.
  if (st.devCollapseMode != -2) {
    const int mode = std::exchange(st.devCollapseMode, -2);
    if (mode == -1) {
      for (const Entry& e : entries) st.collapsed.insert(e.target.key());
    } else if (mode == -3) {
      for (const Entry& e : entries) st.collapsed.erase(e.target.key());
    } else if (mode >= 0 && mode < static_cast<int>(entries.size())) {
      const uint64_t k = entries[static_cast<size_t>(mode)].target.key();
      if (st.devCollapseTo) st.collapsed.insert(k);
      else st.collapsed.erase(k);
    }
  }
  if (st.devPageIdx >= 0) {
    const int idx = std::exchange(st.devPageIdx, -1);
    if (idx >= 0 && idx < static_cast<int>(entries.size())) {
      const Entry& e = entries[static_cast<size_t>(idx)];
      if (e.isInstrument) {
        if (st.devPageMisc) st.miscPages.insert(e.target.key());
        else st.miscPages.erase(e.target.key());
      }
    }
  }
  if (st.devFloatIdx >= 0) {
    const int idx = std::exchange(st.devFloatIdx, -1);
    if (idx < static_cast<int>(entries.size()) && !floatingWindowOpen(a, entries[static_cast<size_t>(idx)]))
      toggleFloatingWindow(a, entries[static_cast<size_t>(idx)]);
  }
  if (st.devInlineIdx >= 0) {
    const int idx = std::exchange(st.devInlineIdx, -1);
    if (idx < static_cast<int>(entries.size())) {
      const Entry& e = entries[static_cast<size_t>(idx)];
      if (e.hosted) hostedui::closeStandaloneWindow(a, e.target);
      else if (floatingWindowOpen(a, e)) toggleFloatingWindow(a, e);
    }
  }
  if (st.devSandboxIdx >= 0) {
    const int idx = std::exchange(st.devSandboxIdx, -1);
    if (idx < static_cast<int>(entries.size()) && entries[static_cast<size_t>(idx)].hosted)
      setHostedSandbox(a, entries[static_cast<size_t>(idx)].type, st.devSandboxOn);
  }

  // ---- Sleek 26 px top context & action bar (channel/track badge + quick +Effect / +Junction / Collapse all) ----
  const ImVec2 panelP0 = ImGui::GetCursorScreenPos();
  const ImVec2 panelAvail = ImGui::GetContentRegionAvail();
  const float panelW = std::max(1.0f, panelAvail.x);
  drawTopBar(a, ImGui::GetWindowDrawList(), ch, mt, freeSl, entries, panelP0, panelW);

  // ---- Orientation: auto Vertical Stack in narrow/portrait docks (e.g. docked right beside Mixer) ----
  const ImVec2 bodyP0(panelP0.x, panelP0.y + devchain::kTopBarH);
  const float bodyAvailW = panelW;
  const float bodyAvailH = std::max(devchain::kMinCardH, panelAvail.y - devchain::kTopBarH);
  const bool vertical = devchain::chooseOrientation(bodyAvailW, bodyAvailH) == devchain::Orientation::Vertical;

  const float sbTotal = (vertical ? devchain::kScrollbarW : devchain::kScrollbarH) + 1.0f;  // 1 px hairline + 16 px rail
  const float childW = vertical ? std::max(devchain::kMinExpandedW, std::floor(bodyAvailW - sbTotal)) : bodyAvailW;
  const float childH = vertical ? std::max(devchain::kMinCardH, std::floor(bodyAvailH))
                                : std::max(devchain::kMinCardH, std::floor(bodyAvailH - sbTotal));

  ImGui::SetCursorScreenPos(bodyP0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild("##studio_devchain", ImVec2(childW, childH), ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();

  ImGuiWindow* win = ImGui::GetCurrentWindow();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float pad = devchain::kCanvasPad;
  const float innerW = std::max(40.0f, win->InnerRect.GetWidth() - 2.0f * pad);
  const float innerH = std::max(devchain::kMinCardH, win->InnerRect.GetHeight() - 2.0f * pad);
  const float maxEmbedBodyW = vertical
                                  ? std::max(40.0f, innerW - 2.0f * devchain::kPadX)
                                  : std::max(devchain::kMinExpandedW - 2.0f * devchain::kPadX,
                                             std::min(innerW - 2.0f * devchain::kPadX - 16.0f, devchain::kMaxChainNativeW));
  const float probeBodyH = vertical
                               ? std::min(240.0f, std::max(160.0f, std::floor(maxEmbedBodyW * 0.80f)))
                               : std::min(std::max(24.0f, innerH - devchain::kHeaderH - 2.0f * devchain::kPadY),
                                          devchain::kMaxChainNativeH);
  const bool hasAddCard = mt != nullptr;
  const bool onMaster = mt && !s.mixer.empty() && mt->id == s.mixer[0].id;

  // Build pure layout specs (querying hosted plugins' negotiated native sizes against capped viewport bounds).
  std::vector<devchain::DeviceSpec> specs;
  specs.reserve(entries.size());
  for (Entry& e : entries) {
    devchain::DeviceSpec sp;
    sp.designW = e.designW;
    sp.designH = e.designH;
    sp.collapsed = st.collapsed.count(e.target.key()) > 0;
    sp.hosted = e.hosted;
    sp.isInstrument = e.isInstrument;
    sp.miscPage = !sp.collapsed && miscPageOn(st, e);
    if (sp.miscPage) {
      // The card shows the channel's Misc page, never the native interface: detach any live embed.
      if (e.hosted) {
        hostedui::detachChainEmbed(e.target, "Device chain showing the Misc page");
        e.embed = hostedui::ChainEmbedInfo{};
      }
    } else if (e.hosted && !sp.collapsed) {
      e.embed = hostedui::probeChainEmbed(a, e.target, probeBodyH, maxEmbedBodyW);
      if (e.embed.mode == devchain::HostedSlotMode::NativeEmbed && e.embed.logicalW > 0.0f && e.embed.logicalH > 0.0f) {
        if (!vertical || e.embed.logicalW <= maxEmbedBodyW + devchain::kNativeFitTolerance) {
          sp.nativeEmbedded = true;
          sp.nativeW = e.embed.logicalW;
          sp.nativeH = e.embed.logicalH;
        }
      }
    }
    specs.push_back(sp);
  }

  float& activeScroll = vertical ? st.scrollY : st.scrollX;
  const float viewExtent = vertical ? innerH : innerW;
  auto computeLayout = [&](float sc) -> devchain::RowLayout {
    return vertical ? devchain::computeVerticalStack(specs, innerW, sc, innerH, hasAddCard)
                    : devchain::computeRow(specs, innerH, sc, innerW, hasAddCard);
  };

  devchain::RowLayout row = computeLayout(activeScroll);
  const float totalExtent = vertical ? row.totalH : row.totalW;
  const float maxScroll = std::max(0.0f, totalExtent - viewExtent);

  // Apply pending scroll commands / auto-reveal before drawing so culling & native view detach
  // happen on the exact same frame with zero lag.
  const float prevScroll = activeScroll;
  if (st.hasDevScroll) {
    activeScroll = std::clamp(st.devScrollX, 0.0f, maxScroll);
    st.hasDevScroll = false;
  }
  if (st.devSbDragFrac >= 0.0f) {
    const float frac = std::clamp(std::exchange(st.devSbDragFrac, -1.0f), 0.0f, 1.0f);
    const devchain::ScrollbarGeom tmpSb = devchain::computeScrollbar(0.0f, std::max(40.0f, viewExtent - 4.0f), viewExtent, totalExtent, activeScroll);
    const float thumbLen = tmpSb.thumbX1 - tmpSb.thumbX0;
    const float travel = std::max(0.0f, (tmpSb.railX1 - tmpSb.railX0) - thumbLen);
    activeScroll = devchain::scrollFromThumbDrag(tmpSb, tmpSb.railX0 + travel * frac, 0.0f);
  }
  if (st.devSbPageDir != 0) {
    const int dir = std::exchange(st.devSbPageDir, 0);
    const devchain::ScrollbarGeom tmpSb = devchain::computeScrollbar(0.0f, std::max(40.0f, viewExtent - 4.0f), viewExtent, totalExtent, activeScroll);
    const float clickPos = dir < 0 ? (tmpSb.railX0 - 1.0f) : (tmpSb.railX1 + 1.0f);
    activeScroll = devchain::scrollFromRailClick(tmpSb, viewExtent, clickPos);
  }
  if (st.scrollToKey != 0) {
    for (size_t i = 0; i < entries.size(); ++i) {
      if (entries[i].target.key() == st.scrollToKey) {
        const auto& b = row.boxes[i];
        const float bStart = vertical ? b.y : b.x;
        const float bSize = vertical ? b.h : b.w;
        if (bStart + bSize > activeScroll + viewExtent) activeScroll = std::max(0.0f, bStart + bSize - viewExtent + 8.0f);
        else if (bStart < activeScroll) activeScroll = std::max(0.0f, bStart);
        break;
      }
    }
    st.scrollToKey = 0;
  }
  activeScroll = std::clamp(activeScroll, 0.0f, maxScroll);
  const float scrollPos = activeScroll;
  if (std::fabs(scrollPos - prevScroll) > 0.01f) {
    row = computeLayout(scrollPos);
  }

  ChainStats stats;
  stats.frame = ImGui::GetFrameCount();
  stats.devices = static_cast<int>(entries.size());
  stats.panelH = row.cardH;
  stats.scrollX = scrollPos;
  stats.orientation = row.orientation;
  stats.items.reserve(entries.size());

  const ImRect scrollClip = win->InnerClipRect;
  st.miscBodyHovered = false;

  for (size_t i = 0; i < entries.size(); ++i) {
    const Entry& e = entries[i];
    const devchain::DeviceBox& box = row.boxes[i];
    const bool collapsed = specs[i].collapsed;
    const ImVec2 p0(origin.x + pad + box.x - (vertical ? 0.0f : scrollPos),
                    origin.y + pad + box.y - (vertical ? scrollPos : 0.0f));

    // Subtle signal-flow chevron between instrument and first effect (rightward in row, downward in vertical stack).
    if (i > 0 && entries[i - 1].isInstrument) {
      if (vertical) {
        const float cx = origin.x + pad + box.w * 0.5f;
        const float cy = p0.y - devchain::kSignalGap * 0.5f;
        if (cy >= origin.y - 12.0f && cy <= origin.y + childH + 12.0f)
          ui::drawIcon(dl, ui::Icon::ChevronDown, ImVec2(cx, cy), 10.0f, P.textFaint);
      } else {
        const float cx = p0.x - devchain::kSignalGap * 0.5f;
        const float cy = origin.y + pad + row.cardH * 0.5f;
        if (cx >= origin.x - 12.0f && cx <= origin.x + childW + 12.0f)
          ui::drawIcon(dl, ui::Icon::Chevron, ImVec2(cx, cy), 10.0f, P.textFaint);
      }
    }

    DrawnInfo di;
    di.name = e.name;
    di.type = e.type;
    di.slot = e.target.slot;
    di.collapsed = collapsed;
    di.visible = box.visible;
    di.hosted = e.hosted;
    di.hostedMode = e.embed.mode;
    di.fallbackReason = e.embed.reason;
    di.embedW = e.embed.nativeW;
    di.embedH = e.embed.nativeH;
    di.scale = box.scale;
    di.x = vertical ? box.y : box.x;
    di.w = box.w;
    di.h = box.h;

    if (collapsed) {
      // K-404 / K-142 CPU rule: collapsed devices immediately detach any native child view and
      // draw ONLY the slim strip/bar (zero editor/scope work).
      if (e.hosted && hostedui::isChainEmbedded(e.target)) hostedui::detachChainEmbed(e.target, "device collapsed");
      ++stats.skippedCollapsed;
      if (box.visible) {
        ImGui::PushID(static_cast<int>(i));
        if (vertical) drawCollapsedBarHorizontal(a, dl, e, p0, box.w, box.h);
        else drawCollapsedCard(a, dl, e, p0, box.w, box.h);
        ImGui::PopID();
      }
    } else if (!box.visible) {
      // K-404 / K-142 CPU rule: off-screen devices immediately detach any native child view and
      // skip editor draw calls and scope taps completely.
      if (e.hosted && hostedui::isChainEmbedded(e.target)) hostedui::detachChainEmbed(e.target, "device scrolled off-screen");
      ++stats.skippedOffscreen;
    } else {
      di.drawn = true;
      di.miscPage = miscPageOn(st, e);
      ImGui::PushID(static_cast<int>(i));
      const devchain::HostedSlotMode rendered = drawExpandedCard(a, dl, e, box, p0, scrollClip, maxEmbedBodyW);
      ImGui::PopID();
      if (e.hosted) {
        ++stats.drawnHosted;
        di.hostedMode = rendered;
        if (di.miscPage) {
          di.fallbackReason = devchain::EmbedFallbackReason::None;
          di.nativeAttached = false;
          di.nativeShown = false;
        } else {
          const auto post = hostedui::probeChainEmbed(a, e.target, box.bodyH, maxEmbedBodyW);
          di.fallbackReason = post.reason;
          di.nativeAttached = post.attached;
          di.nativeShown = post.shown;
          if (post.nativeW > 0 && post.nativeH > 0) di.embedW = post.nativeW, di.embedH = post.nativeH;
        }
        if (rendered == devchain::HostedSlotMode::NativeEmbed) ++stats.drawnNativeEmbeds;
        else if (rendered == devchain::HostedSlotMode::ShownInWindow) ++stats.drawnShownInWindow;
      } else {
        ++stats.drawnEditors;
      }
    }
    stats.items.push_back(std::move(di));
  }

  // Signal-flow chevron into "+ Add effect" when only the instrument is present.
  if (hasAddCard && !entries.empty() && entries.back().isInstrument) {
    if (vertical) {
      const float cx = origin.x + pad + row.totalW * 0.5f;
      const float cy = origin.y + pad + row.addY - scrollPos - devchain::kSignalGap * 0.5f;
      if (cy >= origin.y - 12.0f && cy <= origin.y + childH + 12.0f)
        ui::drawIcon(dl, ui::Icon::ChevronDown, ImVec2(cx, cy), 10.0f, P.textFaint);
    } else {
      const float cx = origin.x + pad + row.addX - scrollPos - devchain::kSignalGap * 0.5f;
      const float cy = origin.y + pad + row.cardH * 0.5f;
      if (cx >= origin.x - 12.0f && cx <= origin.x + childW + 12.0f)
        ui::drawIcon(dl, ui::Icon::Chevron, ImVec2(cx, cy), 10.0f, P.textFaint);
    }
  }
  if (hasAddCard) {
    if (vertical) {
      const bool addVis = row.addY + devchain::kVerticalAddCardH > scrollPos + 1.0f && row.addY < scrollPos + innerH - 1.0f;
      if (addVis) {
        ImGui::PushID("vaddcard");
        drawVerticalAddCard(a, dl, mt, freeSl, ImVec2(origin.x + pad, origin.y + pad + row.addY - scrollPos), row.totalW,
                            devchain::kVerticalAddCardH);
        ImGui::PopID();
      }
    } else {
      const bool addVis = (innerW <= 0.0f) || (row.addX + devchain::kAddCardW > scrollPos + 1.0f && row.addX < scrollPos + innerW - 1.0f);
      if (addVis) {
        ImGui::PushID("addcard");
        drawAddCard(a, dl, mt, freeSl, onMaster, ImVec2(origin.x + pad + row.addX - scrollPos, origin.y + pad), devchain::kAddCardW, row.cardH);
        ImGui::PopID();
      }
    }
  }

  // Keep child viewport extent cleanly bounded (scroll is owned by st.scrollX / st.scrollY).
  ImGui::SetCursorScreenPos(origin);
  ImGui::Dummy(ImVec2(childW, childH));

  // Mouse wheel scrolling: direct vertical wheel in Vertical Stack mode; horizontal / Shift+wheel in Horizontal Row mode.
  if (!st.miscBodyHovered && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
    const ImGuiIO& io = ImGui::GetIO();
    if (vertical) {
      if (io.MouseWheel != 0.0f) activeScroll = std::clamp(activeScroll - io.MouseWheel * 56.0f, 0.0f, maxScroll);
    } else {
      if (io.MouseWheelH != 0.0f) activeScroll = std::clamp(activeScroll - io.MouseWheelH * 48.0f, 0.0f, maxScroll);
      else if (io.KeyShift && io.MouseWheel != 0.0f) activeScroll = std::clamp(activeScroll - io.MouseWheel * 64.0f, 0.0f, maxScroll);
    }
  }

  ImGui::EndChild();

  // ---- Dedicated Gridline-styled 16 px scrollbar (bottom edge horizontal / right edge vertical) ----
  const ImVec2 bar0 = vertical ? ImVec2(bodyP0.x + childW, bodyP0.y) : ImVec2(bodyP0.x, bodyP0.y + childH);
  const ImVec2 bar1 = vertical ? ImVec2(bar0.x + sbTotal, bodyP0.y + childH) : ImVec2(bar0.x + childW, bar0.y + sbTotal);
  ImGui::SetCursorScreenPos(bar0);
  ImGui::InvisibleButton(vertical ? "##devchain_vscroll" : "##devchain_hscroll", ImVec2(bar1.x - bar0.x, bar1.y - bar0.y));
  const bool hovBar = ImGui::IsItemHovered();
  const ImVec2 mpos = ImGui::GetIO().MousePos;
  const float mouseAxis = vertical ? mpos.y : mpos.x;
  const float rail0 = (vertical ? bar0.y : bar0.x) + 3.0f;
  const float rail1 = std::max(rail0 + 1.0f, (vertical ? bar1.y : bar1.x) - 3.0f);

  devchain::ScrollbarGeom sb = devchain::computeScrollbar(rail0, rail1, viewExtent, totalExtent, activeScroll);
  if (ImGui::IsItemActivated() && sb.scrollable) {
    if (mouseAxis >= sb.thumbX0 && mouseAxis <= sb.thumbX1) {
      st.sbDragging = true;
      st.sbGrabOffset = mouseAxis - sb.thumbX0;
    } else {
      activeScroll = devchain::scrollFromRailClick(sb, viewExtent, mouseAxis);
      st.sbDragging = false;
    }
  }
  if (st.sbDragging) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && sb.scrollable) {
      activeScroll = devchain::scrollFromThumbDrag(sb, mouseAxis, st.sbGrabOffset);
    } else {
      st.sbDragging = false;
    }
  }
  if (hovBar && sb.scrollable) {
    const ImGuiIO& io = ImGui::GetIO();
    const float wheel = vertical ? io.MouseWheel : (io.MouseWheelH != 0.0f ? io.MouseWheelH : io.MouseWheel);
    if (wheel != 0.0f) activeScroll = std::clamp(activeScroll - wheel * 64.0f, 0.0f, sb.maxScroll);
  }
  sb = devchain::computeScrollbar(rail0, rail1, viewExtent, totalExtent, activeScroll);
  activeScroll = sb.clampedScroll;
  ui::Hint(sb.scrollable ? (vertical ? i18n::tr("Drag to scroll the Device chain vertically (or mouse wheel)")
                                     : i18n::tr("Drag to scroll the Device chain horizontally (or Shift+wheel)"))
                         : i18n::tr("All devices fit in view"));

  ImDrawList* pdl = ImGui::GetWindowDrawList();
  const ImU32 railBg = P.dark ? P.well : P.surface950;
  if (vertical) {
    pdl->AddLine(ImVec2(bar0.x, bar0.y), ImVec2(bar0.x, bar1.y), P.line, 1.0f);
    pdl->AddRectFilled(ImVec2(bar0.x + 1.0f, bar0.y), bar1, railBg);
  } else {
    pdl->AddLine(ImVec2(bar0.x, bar0.y), ImVec2(bar1.x, bar0.y), P.line, 1.0f);
    pdl->AddRectFilled(ImVec2(bar0.x, bar0.y + 1.0f), bar1, railBg);
  }

  // Dedicated non-overlapping 3 px rounded device overview pills along the inner track edge.
  if (sb.scrollable && totalExtent > 1.0f) {
    const float k = (sb.railX1 - sb.railX0) / totalExtent;
    for (size_t i = 0; i < entries.size(); ++i) {
      const auto& b = row.boxes[i];
      const float bPos = vertical ? b.y : b.x;
      const float bLen = vertical ? b.h : b.w;
      const float o0 = std::floor(sb.railX0 + bPos * k) + 1.0f;
      const float o1 = std::max(o0 + 3.0f, std::floor(sb.railX0 + (bPos + bLen) * k) - 1.0f);
      const ImU32 pipCol = theme::withAlpha(accentFor(entries[i]), specs[i].collapsed ? 0.35f : 0.78f);
      if (vertical) pdl->AddRectFilled(ImVec2(bar0.x + 2.0f, o0), ImVec2(bar0.x + 5.0f, o1), pipCol, 1.5f);
      else pdl->AddRectFilled(ImVec2(o0, bar0.y + 2.0f), ImVec2(o1, bar0.y + 5.0f), pipCol, 1.5f);
    }
  }

  // High-contrast 9 px rounded draggable thumb (clearly legible in both Studio Dark & Studio Light).
  const float tMinor0 = (vertical ? bar0.x : bar0.y) + 6.0f;
  const float tMinor1 = (vertical ? bar1.x : bar1.y) - 2.0f;
  if (sb.scrollable) {
    const bool hovThumb = hovBar && mouseAxis >= sb.thumbX0 && mouseAxis <= sb.thumbX1;
    const ImU32 thumbFill = st.sbDragging
                                ? P.hot
                                : hovThumb
                                      ? (P.dark ? theme::mix(P.surface600, P.text, 0.44f) : theme::mix(P.surface600, P.text, 0.28f))
                                      : (P.dark ? theme::mix(P.surface600, P.text, 0.24f) : theme::mix(P.surface700, P.textDim, 0.36f));
    const ImU32 thumbEdge = st.sbDragging ? P.hot : hovThumb ? P.text : P.lineStrong;
    const ImVec2 tp0 = vertical ? ImVec2(tMinor0, sb.thumbX0) : ImVec2(sb.thumbX0, tMinor0);
    const ImVec2 tp1 = vertical ? ImVec2(tMinor1, sb.thumbX1) : ImVec2(sb.thumbX1, tMinor1);
    pdl->AddRectFilled(tp0, tp1, thumbFill, 4.5f);
    pdl->AddRect(tp0, tp1, thumbEdge, 4.5f, 0, 1.0f);
    if (sb.thumbX1 - sb.thumbX0 >= 28.0f) {
      const float c = std::round((sb.thumbX0 + sb.thumbX1) * 0.5f);
      const ImU32 gripCol = theme::withAlpha(P.dark ? P.surface950 : P.paper, st.sbDragging ? 0.70f : 0.55f);
      for (float d : {-3.0f, 0.0f, 3.0f}) {
        if (vertical) pdl->AddLine(ImVec2(tMinor0 + 2.0f, c + d), ImVec2(tMinor1 - 2.0f, c + d), gripCol, 1.0f);
        else pdl->AddLine(ImVec2(c + d, tMinor0 + 2.0f), ImVec2(c + d, tMinor1 - 2.0f), gripCol, 1.0f);
      }
    }
  } else {
    const ImVec2 rp0 = vertical ? ImVec2(tMinor0, sb.railX0) : ImVec2(sb.railX0, tMinor0);
    const ImVec2 rp1 = vertical ? ImVec2(tMinor1, sb.railX1) : ImVec2(sb.railX1, tMinor1);
    pdl->AddRectFilled(rp0, rp1, theme::withAlpha(P.surface700, 0.50f), 4.5f);
    pdl->AddRect(rp0, rp1, theme::withAlpha(P.line, 0.60f), 4.5f, 0, 1.0f);
  }

  stats.scrollable = sb.scrollable;
  stats.maxScroll = sb.maxScroll;
  stats.thumbX0 = sb.thumbX0 - sb.railX0;
  stats.thumbX1 = sb.thumbX1 - sb.railX0;

  st.lastStats = std::move(stats);
  if (st.devPrintStats) {
    st.devPrintStats = false;
    const ChainStats& cs = st.lastStats;
    std::printf(
        "devchain frame %d: devices %d drawn %d hosted %d collapsed %d offscreen %d panelH %.0f scrollX %.0f native %d showninwin %d deepIdle %d sb %d maxScroll %.0f thumb %.0f..%.0f orient %c\n",
        cs.frame, cs.devices, cs.drawnEditors, cs.drawnHosted, cs.skippedCollapsed, cs.skippedOffscreen,
        static_cast<double>(cs.panelH), static_cast<double>(cs.scrollX), cs.drawnNativeEmbeds, cs.drawnShownInWindow,
        !hostedui::hasVisibleHostedEditor() ? 1 : 0, cs.scrollable ? 1 : 0, static_cast<double>(cs.maxScroll),
        static_cast<double>(cs.thumbX0), static_cast<double>(cs.thumbX1),
        cs.orientation == devchain::Orientation::Vertical ? 'V' : 'H');
    for (size_t i = 0; i < cs.items.size(); ++i) {
      const DrawnInfo& di = cs.items[i];
      if (di.hosted) {
        std::printf("  dev %zu \"%s\" type %s slot %d collapsed %d visible %d drawn %d scale %.3f rect %.0f %.0f %.0f mode %s reason %s attached %d embed %dx%d page %s\n",
                    i, di.name.c_str(), di.type.c_str(), di.slot, di.collapsed ? 1 : 0, di.visible ? 1 : 0, di.drawn ? 1 : 0,
                    static_cast<double>(di.scale), static_cast<double>(di.x), static_cast<double>(di.w), static_cast<double>(di.h),
                    modeTag(di.hostedMode), reasonTag(di.fallbackReason), di.nativeAttached ? 1 : 0, di.embedW, di.embedH,
                    di.miscPage ? "misc" : "plugin");
      } else {
        if (di.miscPage)
          std::printf("  dev %zu \"%s\" type %s slot %d collapsed %d visible %d drawn %d scale %.3f rect %.0f %.0f %.0f page misc\n",
                      i, di.name.c_str(), di.type.c_str(), di.slot, di.collapsed ? 1 : 0, di.visible ? 1 : 0, di.drawn ? 1 : 0,
                      static_cast<double>(di.scale), static_cast<double>(di.x), static_cast<double>(di.w), static_cast<double>(di.h));
        else
          std::printf("  dev %zu \"%s\" type %s slot %d collapsed %d visible %d drawn %d scale %.3f rect %.0f %.0f %.0f\n",
                      i, di.name.c_str(), di.type.c_str(), di.slot, di.collapsed ? 1 : 0, di.visible ? 1 : 0, di.drawn ? 1 : 0,
                      static_cast<double>(di.scale), static_cast<double>(di.x), static_cast<double>(di.w), static_cast<double>(di.h));
      }
    }
    std::fflush(stdout);
  }
}

bool isInView() {
  const int cur = ImGui::GetFrameCount();
  const int last = state().lastStats.frame;
  return layoutui::active() == layout::Preset::Studio && last >= 0 && cur - last <= 1;
}

void openChannelInChain(App& a, unsigned long long channel) {
  const ObjectId id = static_cast<ObjectId>(channel);
  const Channel* c = a.doc.song().channel(id);
  if (!c) return;
  a.selectChannel(id);
  State& st = state();
  st.busFocus = kNoId;
  const PluginTarget t{id, -1};
  const uint64_t key = t.key();
  st.collapsed.erase(key);
  st.miscPages.erase(key);
  st.selected = key;
  st.scrollToKey = key;
  if (a.settingsChannel == id) a.settingsChannel = kNoId;
  if (isHostedType(c->plugin.type) && hostedui::standaloneWindowOpen(a, t)) hostedui::closeStandaloneWindow(a, t);
}

bool devCommand(App& a, const std::vector<std::string>& args) {
  if (args.size() < 2 || args[0] != "chain") return false;
  const std::string& op = args[1];
  State& st = state();
  if (op == "stats") {
    st.devPrintStats = true;
    return true;
  }
  if (op == "collapse" && args.size() > 2) {
    st.devCollapseTo = true;
    if (args[2] == "all") st.devCollapseMode = -1;
    else if (args[2] == "none") st.devCollapseMode = -3;
    else st.devCollapseMode = std::atoi(args[2].c_str());
    return true;
  }
  if (op == "expand" && args.size() > 2) {
    st.devCollapseTo = false;
    st.devCollapseMode = args[2] == "all" ? -3 : std::atoi(args[2].c_str());
    return true;
  }
  if (op == "scroll" && args.size() > 2) {
    st.hasDevScroll = true;
    st.devScrollX = static_cast<float>(std::atof(args[2].c_str()));
    return true;
  }
  if (op == "sbdrag" && args.size() > 2) {
    st.devSbDragFrac = static_cast<float>(std::atof(args[2].c_str()));
    return true;
  }
  if (op == "sbpage" && args.size() > 2) {
    st.devSbPageDir = (args[2] == "left" || args[2] == "-1") ? -1 : 1;
    return true;
  }
  if (op == "resize" && args.size() > 3) {
    st.devResize = ImVec2(static_cast<float>(std::atof(args[2].c_str())), static_cast<float>(std::atof(args[3].c_str())));
    return true;
  }
  if (op == "float" && args.size() > 2) {
    st.devFloatIdx = std::atoi(args[2].c_str());
    return true;
  }
  if (op == "inline" && args.size() > 2) {
    st.devInlineIdx = std::atoi(args[2].c_str());
    return true;
  }
  if (op == "wayland" && args.size() > 2) {
    hostedui::devSimulateWayland(args[2] == "on" || args[2] == "1");
    return true;
  }
  if (op == "mainvis" && args.size() > 2) {
    hostedui::setMainWindowVisible(args[2] == "on" || args[2] == "1");
    return true;
  }
  if (op == "covered" && args.size() > 2) {
    const bool hide = args[2] == "on" || args[2] == "1";
    for (const PluginTarget& t : openHostedEditorTargets())
      if (hostedui::isChainEmbedded(t)) setHostedEditorHidden(t, hide, kHideCovered);
    return true;
  }
  if (op == "sandbox" && args.size() > 3) {
    st.devSandboxIdx = std::atoi(args[2].c_str());
    st.devSandboxOn = args[3] == "on" || args[3] == "1";
    return true;
  }
  if (op == "page" && args.size() > 3) {
    st.devPageIdx = std::atoi(args[2].c_str());
    st.devPageMisc = args[3] == "misc";
    return true;
  }
  const Channel* ch = nullptr;
  const MixerTrack* mt = nullptr;
  resolveTargets(a, ch, mt);
  if (op == "inst" && args.size() > 2 && ch) {
    const ObjectId cid = ch->id;
    if (a.doc.setChannelPlugin(cid, args[2])) pui::pluginReplaced(PluginTarget{cid, -1});
    return true;
  }
  if (op == "add" && args.size() > 2 && mt) {
    const int sl = firstFreeSlot(mt);
    if (sl >= 0) addEffectInline(a, mt->id, sl, args[2]);
    return true;
  }
  if (op == "remove" && args.size() > 2 && mt) {
    const int sl = std::atoi(args[2].c_str());
    if (sl >= 0 && sl < kEffectSlots) a.doc.setSlotPlugin(mt->id, sl, "");
    return true;
  }
  if (op == "move" && args.size() > 3 && mt) {
    const int from = std::atoi(args[2].c_str()), to = std::atoi(args[3].c_str());
    if (from >= 0 && from < kEffectSlots && to >= 0 && to < kEffectSlots && from != to) {
      a.doc.moveSlot(mt->id, from, to);
      followMove(mt->id, from, to);
    }
    return true;
  }
  if (op == "bypass" && args.size() > 2 && mt) {
    const int sl = std::atoi(args[2].c_str());
    if (sl >= 0 && sl < kEffectSlots) {
      const bool en = mt->slots[static_cast<size_t>(sl)].enabled;
      a.doc.setParam(slotEnableParam(mt->id, sl), en ? 0.0 : 1.0, false);
    }
    return true;
  }
  return false;
}

}  // namespace gl::devchainui
