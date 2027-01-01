// Gridline - K-404: Studio inline Device chain panel. See DeviceChainUi.h.
#include "host/CrossFormat.h"
#include "host/PluginIdentity.h"
#include "OnOffPair.h"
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
#include "../core/WheelRoute.h"
#include "../core/DeviceChainLayout.h"
#include "DeviceViews.h"
#include "../core/EffectSlots.h"
#include "../core/I18n.h"
#include "../core/LayoutPreset.h"
#include "../core/Params.h"
#include "../core/PluginInfo.h"
#include "../core/Project.h"
#include "../host/HostedPlugins.h"
#include "A11yKeys.h"
#include "A11yTree.h"
#include "App.h"
#include "BraidUi.h"
#include "BrowserUi.h"
#include "EditorZoomUi.h"
#include "HostedUi.h"
#include "imgui_hooks/ImGuiItemHook.h"
#include "HostedUiPages.h"
#include "LayerEditor.h"
#include "LayoutPresets.h"
#include "PluginFavsUi.h"
#include "PluginIcons.h"
#include "NameFit.h"
#include "PluginUI.h"
#include "Theme.h"
#include "Widgets.h"
#include "Windows.h"
#include "../core/ClampSafe.h"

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
  int page = 0;           // K-568: the channel's page shown (0 plugin, 1 misc, 2 envelope), an instrument's only
  bool enabled = true;
  bool knobs = false;  // shown as its main knobs
  bool tight = false;  // stacked, and the whole plugin would be too small to read: main knobs only, its window shows the rest
  bool frozen = false;
  float designW = 600.0f;
  float designH = 0.0f;
  std::string zoomKey;
  hostedui::ChainEmbedInfo embed;
  bool hostedBody() const { return hosted && page == 0; }  // the card shows the installed plugin itself (its interface or compact card)
};

// What a card's header leaves out for want of room, in this order: the preset arrows, the words Slot mix, the whole
// switch, the mix knob, the preset list, remove, the switch's button. `level`: how many of them.
constexpr int kHeadLevels = 7;
constexpr float kNameKept = 150.0f;  // a header's name gets at least this before its buttons go

// K-568: the page switch in an instrument's header as drawn: its form, where it is, and the name's width and room.
struct HeadInfo {
  int page = 0;
  const char* form = "-";
  ImVec2 at0{0, 0}, at1{0, 0};
  float nameW = 0.0f, nameRoom = 0.0f;
  bool presets = false, remove = false;  // the buttons it shows
  float nameWas = 0.0f;  // the room it would have in a header without the switch
  float needW = 0.0f;    // the header's width with the switch, the presets and the remove button (measuring only)
};

struct DrawnInfo {
  std::string name, type;
  int slot = -1;
  bool collapsed = false;
  bool visible = false;
  bool drawn = false;
  bool hosted = false;
  devchain::HostedSlotMode hostedMode = devchain::HostedSlotMode::CompactCard;
  devchain::EmbedFallbackReason fallbackReason = devchain::EmbedFallbackReason::None;
  bool nativeAttached = false;
  bool nativeShown = false;
  int embedW = 0, embedH = 0;
  float scale = 1.0f;
  float x = 0.0f, w = 0.0f, h = 0.0f;
  float offY = 0.0f;        // editor's top offset inside the card body
  float contentH = 0.0f;    // body content height (an embedded interface's own height)
  float bodyH = 0.0f;       // card body height
  HeadInfo head;
  float bodyScroll = -1.0f; // body scroll when the content is taller than the body (-1: does not scroll)
  float picW = 0.0f;  // its picture beside or above the main knobs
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
  float innerW = 0.0f, innerH = 0.0f;  // the panel's room for the cards (inside the canvas padding)
  bool natural = false;                // "Natural size (100 %)" is on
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
  ImGuiID keyFocus = 0;  // the control the keyboard focus was brought into view for
  uint64_t followBody = 0;  // the card whose scrolling body holds it, and where it stands (screen y)
  float followY0 = 0.0f, followY1 = 0.0f;
  bool hasDevScroll = false;
  float devScrollX = 0.0f;
  float devSbDragFrac = -1.0f;  // >= 0: simulate scrollbar thumb drag to normalized fraction [0, 1]
  int devSbPageDir = 0;         // -1 left page click, +1 right page click
  // Pending dev actions applied on the next draw frame.
  int devView = 0;  // scripts: every built-in card's arrangement (as `view`), 0 = leave them
  int devCollapseMode = -2;  // -2 none, -1 all, -3 none(expand all), >= 0 index
  bool devCollapseTo = true;
  int devFloatIdx = -1;      // >= 0: open floating window for device index
  int devInlineIdx = -1;     // >= 0: bring floating window back inline for device index
  int devSandboxIdx = -1;    // >= 0: toggle sandbox for device index
  bool devSandboxOn = false;
  bool devPrintStats = false;
  ImVec2 devResize{0, 0};
  int devBodyScrollIdx = -1;  // >= 0: set that device's card body scroll to devBodyScrollY
  float devBodyScrollY = 0.0f;
  // A card body taller than the panel (an installed plugin's fixed-size interface) scrolls.
  std::map<uint64_t, float> bodyScroll;
  HeadInfo head;                 // K-568: of the card drawn last
  int stackLevel = 0;      // in a stack every effect leaves out the same buttons of its header (drawHead)
  float stackPic = 0.0f;   // and every card's picture is as wide as the others' (0: each its own)
  bool bar = false;  // the scrollbar has room beside the cards (decided from the chain as it would be without it)
  std::set<uint64_t> byRoom;  // cards on their main knobs for want of room: they go back only with kSpare px to spare
  std::map<uint64_t, int> view;  // the card arrangement chosen by hand: 1 main knobs, 2 the whole plugin; absent: by the room
  std::map<uint64_t, int> page;  // K-568: the instruments showing a page of their channel (Misc, Envelope), by key
  uint64_t bodyWheelKey = 0;    // the built-in card the wheel is scrolling, and since when: until that gesture ends,
  double bodyWheelAt = -1e9;    // the controls sliding under the pointer leave the wheel alone
  uint64_t bodySbDrag = 0;  // the card whose body scrollbar thumb is being dragged
  float bodySbGrab = 0.0f;
  std::vector<PluginTarget> drawnTargets;  // dev ("chain atknob"): the devices of the last frame, in order
  ChainStats lastStats;
  // K-569: the last frame the Row view was drawn, and the installed instrument shown by hand whose interface has not
  // opened here yet (it may still be loading, or turn out to refuse: then its window opens).
  int rowFrame = -10;
  ObjectId pending = kNoId;
  int pendingFrame = 0;
  double pendingAt = 0;
};

constexpr double kPendingSeconds = 5.0;  // K-569: how long an installed instrument may take to open here

State& state() {
  static State s;
  return s;
}

// The "Natural size (100 %)" option, per layout (off: the cards fill the panel's height).
const char* naturalKey() {
  switch (layoutui::active()) {
    case layout::Preset::Tracker: return "ui.devchain.natural.tracker";
    default: return "ui.devchain.natural.studio";
  }
}
bool naturalSize(App& a) { return a.settings.getBool(naturalKey()); }
void setNaturalSize(App& a, bool on) { a.settings.set(naturalKey(), on); }

// Keep collapsed / selected UI state attached to effects after a reorder.
void followMove(ObjectId owner, int from, int to) {
  State& st = state();
  auto remap = [&](uint64_t k) {
    for (int sl = 0; sl < kMaxEffectSlots; ++sl)
      if (PluginTarget{owner, sl}.key() == k) return PluginTarget{owner, devchain::remapSlotOnMove(sl, from, to)}.key();
    return k;
  };
  for (std::set<uint64_t>* set : {&st.collapsed, &st.configuring}) {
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
    i18n::dropLastChar(s);  // a whole UTF-8 character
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

int firstFreeSlot(const MixerTrack* mt) { return mt ? fxslots::firstFree(*mt, true) : -1; }  // K-525: a full track grows (up to 50)

// Adds an effect into `(track, slot)` WITHOUT forcing a floating window open.
bool addEffectInline(App& a, ObjectId track, int slot, const std::string& type) {
  if (track == kNoId || !fxslots::validSlot(slot) || type.empty()) return false;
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
  if (const PluginState* ps = e.target.state(a.doc)) state().clipboard = *ps;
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
    if (dd.owner == track && mt && dd.slot >= 0 && dd.slot < static_cast<int>(mt->slots.size()) && fxslots::validSlot(targetSlot)) {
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
  const PluginState* ps = e.target.state(a.doc);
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
      keepViewState(*e.info, *ps, ns);  // K-535 A10: the editor's view stays as it is
      setPluginState(a, e.target, ns, "load preset");
      pui::presetLoaded(e.target, e.info->type, e.info->presets[i].name, static_cast<int>(i));
    }
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Save preset to file..."))) savePresetDialog(a, e.target.owner, e.target.slot);
}

// K-568: the channel's own pages on its instrument's card, as in its window. A page shows at 100 % and scrolls; its card is
// as wide as the page, whatever the plugin's editor takes, and an installed plugin's interface leaves the card meanwhile.
constexpr float kPageW = 760.0f;     // a page's width in a chain with room for it
constexpr float kPageMinW = 480.0f;  // the least its cards need; a narrower column draws it smaller

const Channel* pageChannel(App& a, const Entry& e) { return e.isInstrument ? a.doc.song().channel(e.target.owner) : nullptr; }

void setPage(const PluginTarget& t, int page) {
  State& st = state();
  const uint64_t key = t.key();
  const auto it = st.page.find(key);
  if ((it == st.page.end() ? 0 : it->second) == page) return;
  if (page == 0) st.page.erase(key);
  else st.page[key] = page;
  st.bodyScroll.erase(key);
  st.scrollX = st.scrollY = 0.0f;  // (the instrument is the first card)
}

bool canKnobs(const Entry& e) { return e.info && !e.hosted; }
void setView(const Entry& e, int v) {
  state().view[e.target.key()] = v;
  state().bodyScroll.erase(e.target.key());
}
void removeDevice(App& a, const Entry& e) {
  if (e.hosted) hostedui::detachChainEmbed(e.target, "effect removed");
  a.doc.setSlotPlugin(e.target.owner, e.target.slot, "");
}

void deviceContextMenu(App& a, const Entry& e) {
  State& st = state();
  const uint64_t key = e.target.key();
  const bool collapsed = st.collapsed.count(key) > 0;
  const bool fx = !e.isInstrument;
  if (ImGui::MenuItem(fx ? i18n::tr("On") : i18n::tr("Channel on"), "B", e.enabled)) toggleEnabled(a, e);
  if (ImGui::MenuItem(collapsed ? i18n::tr("Unfold") : i18n::tr("Fold"), "Space")) {
    if (collapsed) st.collapsed.erase(key);
    else st.collapsed.insert(key);
  }
  if (ImGui::MenuItem(i18n::tr("Open its window"), "Enter", floatingWindowOpen(a, e))) toggleFloatingWindow(a, e);
  ImGui::Separator();
  if (canKnobs(e)) {
    if (ImGui::MenuItem(i18n::tr("Main knobs"), nullptr, e.knobs && e.page == 0)) setPage(e.target, 0), setView(e, 1);
    if (ImGui::MenuItem(i18n::tr("Whole plugin"), nullptr, !e.knobs && e.page == 0, !e.tight)) setPage(e.target, 0), setView(e, 2);
    if (e.tight) ui::Hint("Too narrow to read here. Open its window shows the whole plugin.");
  }
  if (const Channel* c = pageChannel(a, e)) {
    const ChannelPages pages = channelPages(*c);
    for (int i = canKnobs(e) ? 1 : 0; i < pages.count; ++i) {  // (also the way there when the header has no room for the switch)
      if (ImGui::MenuItem(i18n::tr(pages.labels[i]), nullptr, e.page == 0 ? i == 0 : pages.at(e.page) == i)) setPage(e.target, pages.page(i));
      ui::Hint(pages.hints[i]);
    }
  }
  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("Presets"))) {
    if (ImGui::MenuItem(i18n::tr("Previous preset"))) stepDevicePreset(a, e, -1);
    if (ImGui::MenuItem(i18n::tr("Next preset"))) stepDevicePreset(a, e, 1);
    ImGui::Separator();
    presetPopupBody(a, e);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Compare"))) {
    if (ImGui::MenuItem(pui::compareOnB(e.target) ? i18n::tr("Switch to A") : i18n::tr("Switch to B"))) pui::compareFlip(a, e.target);
    if (ImGui::MenuItem(i18n::tr("Copy to the other side"))) pui::compareStore(a, e.target);
    ImGui::EndMenu();
  }
  if (fx && ImGui::BeginMenu(i18n::tr("Slot mix"))) {  // (a narrow or folded card has no room for the knob in its header)
    const pui::CardLook look;
    pui::knobPid(a, slotMixParam(e.target.owner, e.target.slot), i18n::tr("Slot mix"), ui::kKnobMinRadius, 88.0f);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Replace"))) {
    swapDeviceItems(a, e.target.owner, e.target.slot);
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (fx && ImGui::MenuItem(i18n::tr(C_("clipboard", "Cut")), "Ctrl+X")) {
    copyEffect(a, e);
    a.doc.setSlotPlugin(e.target.owner, e.target.slot, "");
  }
  if (fx && ImGui::MenuItem(i18n::tr("Copy"), "Ctrl+C")) copyEffect(a, e);
  if (ImGui::MenuItem(i18n::tr("Paste after"), "Ctrl+V", false, !st.clipboard.type.empty())) pasteEffectAfter(a, e);
  if (fx && ImGui::MenuItem(i18n::tr("Duplicate"), "Ctrl+D")) {
    const PluginState keep = st.clipboard;
    copyEffect(a, e);
    pasteEffectAfter(a, e);
    st.clipboard = keep;
  }
  if (fx && ImGui::MenuItem(i18n::tr("Remove"), "Del")) removeDevice(a, e);
  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("More"))) {
    pluginWindowMenu(a, e.target.owner, e.target.slot, true);
    ImGui::EndMenu();
  }
}

// Searchable inline effect picker popup (never pops open a floating effect window).
void drawAddEffectPopup(App& a, ObjectId track, int slot) {
  auto pick = [&](const std::string& type) {
    addEffectInline(a, track, slot, type);
    ImGui::CloseCurrentPopup();
  };
  favui::addList(PluginKind::Effect, pick);
}
// The list under its button (or beside it), as in Braid.
void addPopup(App& a, const char* id, ObjectId track, int slot, ImVec2 b0, ImVec2 b1) {
  if (!favui::beginRowPopup(id, PluginKind::Effect, b0, b1)) return;
  drawAddEffectPopup(a, track, slot);
  favui::endRowPopup();
}

// What the song keeps of a plugin this computer does not have, read once per change of the song or the installed plugins.
struct Missing { std::string name, vendor; };
const Missing& missingOf(App& a, const PluginTarget& t, const PluginState& ps) {
  static std::map<uint64_t, Missing> known;
  static uint64_t rev = ~0ull, classes = 0;
  if (rev != a.doc.revision() || classes != host::hostedClassesGeneration()) known.clear(), rev = a.doc.revision(), classes = host::hostedClassesGeneration();
  const auto [it, fresh] = known.try_emplace(t.key());
  if (fresh) it->second = {host::xformat::storedName(ps), host::xformat::savedIdentity(ps).vendor};
  return it->second;
}
// A plugin of the project that this computer does not have: says so, and what can be done.
bool flatBtn(App& a, const char* id, const char* text, float w);
bool missingCard(App& a, const Entry& e, float w) {
  if (e.info || hostedInstanceFor(a, e.target) || hostedLoading(a, e.target)) return false;
  const auto& P = pal();
  ImGui::PushFont(a.fontRegular, theme::kFontCaption);
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - 4.0f);
  ImGui::PushFont(a.fontBold, theme::kFontCaption);
  ImGui::TextUnformatted(i18n::tr("Not on this computer"));
  ImGui::PopFont();
  // which plugin it is (the header has the channel's name): from the record the song keeps
  const Channel* ch = e.isInstrument ? a.doc.song().channel(e.target.owner) : nullptr;
  const MixerTrack* mt = ch ? nullptr : a.doc.song().mixerTrack(e.target.owner);
  const PluginState* ps = ch ? &ch->plugin : mt && e.target.slot >= 0 && static_cast<size_t>(e.target.slot) < mt->slots.size() ? &mt->slots[static_cast<size_t>(e.target.slot)].plugin : nullptr;
  const Missing id = ps ? missingOf(a, e.target, *ps) : Missing{};
  if (id.name.empty()) ImGui::TextUnformatted(i18n::tr("The song does not say which plugin it was."));
  else ImGui::TextUnformatted((id.vendor.empty() ? id.name : id.name + "  \xC2\xB7  " + id.vendor).c_str());
  ImGui::Dummy(ImVec2(1, 2));
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("The song keeps this plugin and its settings. Install it and it plays again, or put another one in its place."));
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(1, 6));
  if (flatBtn(a, "Replace...", i18n::tr("Replace..."), 0)) ImGui::OpenPopup("##repl");
  ImGui::PopFont();
  if (ImGui::BeginPopup("##repl")) {
    swapDeviceItems(a, e.target.owner, e.target.slot);
    ImGui::EndPopup();
  }
  return true;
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
    a.doc.editMixerTrack(t.owner, "device parameters", [&](MixerTrack& m) {
      if (t.slot >= 0 && static_cast<size_t>(t.slot) < m.slots.size()) m.slots[static_cast<size_t>(t.slot)].plugin.shown = v;
    });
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
  dl->AddRectFilled(p0, p1, theme::mix(P.surface950, P.surface900, 0.55f), theme::radiusSm());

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

// Why an installed plugin shows the compact card instead of its own interface, and what helps.
// Size alone never leads here: an interface taller than the panel embeds and its card scrolls.
const char* compactHint(devchain::EmbedFallbackReason reason) {
  switch (reason) {
    case devchain::EmbedFallbackReason::WaylandUnsupported:
      return i18n::tr("This display system cannot hold a plugin's interface inside the panel. Click Show its window to open it.");
    case devchain::EmbedFallbackReason::SandboxedProcess:
      return i18n::tr("This plugin runs in its own process, so its interface opens in a window of its own. Click Show its window.");
    case devchain::EmbedFallbackReason::NoNativeInterface:
      return i18n::tr("No interface of its own to show here (none, still loading, or set to the parameter list). Click Show its window or Configure.");
    case devchain::EmbedFallbackReason::EmbedRefused:
      return i18n::tr("This plugin opens its interface only in a window of its own. Click Show its window.");
    default:
      return i18n::tr("Click Show its window for the plugin's own interface, or Configure to pin key parameters here.");
  }
}

// Compact fallback card body for an installed plugin (Wayland, sandboxed, generic, no UI, or an
// interface it would not place inside Gridline). Provides prominent Show its window, Configure
// (learned/shown parameters), preset selector, and format/reason status.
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
  const float btnW = std::floor((w - 8.0f) * 0.5f);
  if (missingCard(a, e, w)) {
    ImGui::EndChild();
    return;
  }
  ImGui::PushFont(a.fontRegular, theme::kFontCaption);
  if (ui::TextButton(winOpen ? "Hide window" : "Open its window", false, btnW, "Show or hide this plugin's native window"))
    toggleFloatingWindow(a, e);
  ImGui::SameLine(0, 8);
  if (ui::TextButton(conf ? "Done" : "Configure", conf, btnW,
                     conf ? "Stop capturing touched controls" : "Touch controls in the plugin's window to pin them here")) {
    if (!st.configuring.erase(key)) {
      st.configuring.insert(key);
      st.seenTouched[key] = hostedLastTouched(e.target);
      if (!winOpen) toggleFloatingWindow(a, e);
    }
  }
  ImGui::PopFont();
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
  const PluginState* ps = e.target.state(a.doc);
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
    const char* hintMsg = conf ? i18n::tr("Move a control in the plugin's window to add it to this card.") : compactHint(reason);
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

// Where the pointer is on a card. Over a scaled editor ImGui's pointer is in that editor's own coordinates, so a
// screen rectangle only answers while no editor is under it.
enum class CardHover { None, Frame, Editor };
CardHover cardHover(const Entry& e, ImVec2 p0, ImVec2 p1) {
  if (!ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) return CardHover::None;
  const ImGuiWindow* here = ImGui::GetCurrentWindow();
  const ImGuiWindow* w = GImGui->HoveredWindow;
  if (w == here) return ImGui::IsMouseHoveringRect(p0, p1) ? CardHover::Frame : CardHover::None;
  const std::string child = "##edzoom_" + e.zoomKey + "_";
  for (; w && w != here; w = w->ParentWindow)
    if (std::strstr(w->Name, child.c_str())) return CardHover::Editor;
  return CardHover::None;
}

// The slim vertical scrollbar of a card body whose content is taller than the body.
void drawBodyScrollbar(ImDrawList* dl, uint64_t key, ImVec2 r0, ImVec2 r1, float contentH, float bodyH, bool hosted) {
  const auto& P = pal();
  State& st = state();
  float& sy = st.bodyScroll[key];
  ImGui::SetCursorScreenPos(r0);
  ImGui::InvisibleButton("##bodyvscroll", ImVec2(std::max(1.0f, r1.x - r0.x), std::max(1.0f, r1.y - r0.y)));
  const bool hov = ImGui::IsItemHovered();
  const float my = ImGui::GetIO().MousePos.y;
  devchain::ScrollbarGeom g = devchain::computeScrollbar(r0.y + 2.0f, r1.y - 2.0f, bodyH, contentH, sy);
  if (ImGui::IsItemActivated() && g.scrollable) {
    if (my >= g.thumbX0 && my <= g.thumbX1) {
      st.bodySbDrag = key;
      st.bodySbGrab = my - g.thumbX0;
    } else {
      sy = devchain::scrollFromRailClick(g, bodyH, my);
    }
  }
  if (st.bodySbDrag == key) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) sy = devchain::scrollFromThumbDrag(g, my, st.bodySbGrab);
    else st.bodySbDrag = 0;
  }
  ui::Hint(hosted ? "Scroll this plugin's interface (or the mouse wheel over the card's edge)"
                  : "Scroll this plugin's controls (or the mouse wheel over the card, away from a control)");
  g = devchain::computeScrollbar(r0.y + 2.0f, r1.y - 2.0f, bodyH, contentH, sy);
  sy = g.clampedScroll;
  const float x0 = r0.x + 1.0f, x1 = r1.x - 1.0f;
  dl->AddRectFilled(ImVec2(x0, r0.y), ImVec2(x1, r1.y), P.dark ? P.well : P.surface950, 3.0f);
  const bool hot = st.bodySbDrag == key;
  const bool hovThumb = hov && my >= g.thumbX0 && my <= g.thumbX1;
  const ImU32 fillCol = hot ? P.hot
                            : hovThumb ? (P.dark ? theme::mix(P.surface600, P.text, 0.44f) : theme::mix(P.surface600, P.text, 0.28f))
                                       : (P.dark ? theme::mix(P.surface600, P.text, 0.24f) : theme::mix(P.surface700, P.textDim, 0.36f));
  dl->AddRectFilled(ImVec2(x0, g.thumbX0), ImVec2(x1, g.thumbX1), fillCol, 3.0f);
  dl->AddRect(ImVec2(x0, g.thumbX0), ImVec2(x1, g.thumbX1), hot ? P.hot : P.lineStrong, 3.0f, 0, 1.0f);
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
    // An interface taller than the panel sits at the top and the body scrolls (slim scrollbar on
    // the right; the wheel over the card's header, edges or scrollbar).
    const bool scrolls = box.bodyScrolls;
    const float sbW = scrolls ? devchain::kBodyScrollW + 2.0f : 0.0f;
    float scrollY = 0.0f;
    if (scrolls) {
      float& sy = st.bodyScroll[key];
      sy = devchain::clampBodyScroll(sy, box.contentH, box.bodyH);
      scrollY = sy;
    } else {
      st.bodyScroll.erase(key);
    }
    ImGui::SetCursorScreenPos(b0);
    if (hostedui::drawChainInterface(a, e.target, box.bodyW - sbW, box.bodyH, maxEmbedBodyW, bodyInView, scrollY,
                                     box.offY <= 0.0f)) {
      if (scrolls) drawBodyScrollbar(dl, key, ImVec2(b1.x - devchain::kBodyScrollW, b0.y), b1, box.contentH, box.bodyH, true);
      dl->AddRect(b0, b1, theme::withAlpha(P.line, 0.7f), theme::radiusSm());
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


constexpr float kBtn = 22.0f;  // every button of a card's header and of the bar

// `of`: the device the button belongs to, named before what the button does (every card has the same buttons).
bool headBtn(const char* id, ui::Icon icon, float x, float cy, const char* hint, bool on = false, const Entry* of = nullptr) {
  ImGui::SetCursorScreenPos(ImVec2(x, std::round(cy - kBtn * 0.5f)));
  const bool hit = ui::IconButton(id, icon, on, kBtn, hint);
  if (of && a11ytree::collecting()) a11ytree::node(a11y::Role::Button, of->name + ": " + i18n::tr(hint));
  imhook::noteDevLabel(hint, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
  return hit;
}
theme::FaceLook flat(bool on, bool hov, bool act) {
  theme::FaceLook l = theme::switchLook(pal(), on, hov, act);
  if (!on) l.edge = pal().dark ? l.edge : theme::readableOnEach(pal().lineStrong, {pal().surface900, pal().surface800}, 3.0f);
  return l;
}
bool flatBtn(App& a, const char* id, const char* text, float w = 0) {
  const float fl = theme::kFontLabel, tw = a.fontRegular->CalcTextSizeA(fl, 1e9f, 0, text).x;
  if (w <= 0) w = std::ceil(tw) + 20.0f;
  const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + w, p.y + kBtn);
  const bool hit = ImGui::InvisibleButton(id, ImVec2(w, kBtn));
  const theme::FaceLook lk = flat(false, ImGui::IsItemHovered(), ImGui::IsItemActive());
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, q, lk.face, theme::radiusSm());
  dl->AddRect(p, q, lk.edge, theme::radiusSm());
  dl->AddText(a.fontRegular, fl, ImVec2(std::round(p.x + (w - tw) * 0.5f), theme::textTop(a.fontRegular, fl, p.y, kBtn)), lk.text, text);
  return hit;
}
void headPower(App& a, ImDrawList* dl, const Entry& e, float x, float cy) {
  ImGui::SetCursorScreenPos(ImVec2(x, std::round(cy - kBtn * 0.5f)));
  if (ImGui::InvisibleButton("##led", ImVec2(kBtn, kBtn))) toggleEnabled(a, e);
  ui::Hint(e.isInstrument ? "Mute or unmute this channel" : "Turn this effect on or off");
  if (a11ytree::collecting()) {
    a11ytree::node(a11y::Role::Toggle, e.name + ": " + i18n::tr(e.isInstrument ? "Mute or unmute this channel" : "Turn this effect on or off"));
    if (e.enabled) a11ytree::states(a11y::state::Pressed);
  }
  const ImVec2 q(x + 2.0f, std::round(cy - 9.0f));
  ui::powerFace(dl, q, ImVec2(q.x + 18.0f, q.y + 18.0f), e.enabled, ImGui::IsItemHovered(), false, "devicechain::power");
}
// Dragging a device: its name follows the pointer, the whole card under it takes the drop, and a line shows where it lands.
void dragSource(App& a, const Entry& e) {
  if (e.isInstrument || !ImGui::BeginDragDropSource()) return;
  const DragItem dd{e.target.owner, e.target.slot};
  ImGui::SetDragDropPayload(kDragPayload, &dd, sizeof dd);
  if (e.info) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ui::drawPluginIcon(ImGui::GetWindowDrawList(), e.info->type, ImVec2(p.x + 8.0f, p.y + 8.0f), 16, ui::PluginIconSurface::DeviceBand);
    ImGui::SetCursorScreenPos(ImVec2(p.x + 24.0f, p.y));
  }
  ImGui::PushFont(a.fontBold, theme::kFontCaption);
  ImGui::TextUnformatted(e.name.c_str());
  ImGui::PopFont();
  ImGui::EndDragDropSource();
}
void dropMark(App& a, const Entry& e, ImVec2 p0, ImVec2 p1) {
  const ImGuiPayload* pl = ImGui::GetDragDropPayload();
  if (!pl || !pl->IsDataType(kDragPayload)) return;
  DragItem dd;
  std::memcpy(&dd, pl->Data, sizeof dd);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (dd.owner == e.target.owner && dd.slot == e.target.slot) {
    dl->AddRectFilled(p0, p1, theme::withAlpha(pal().surface900, 0.6f), theme::radius());
    return;
  }
  if (e.isInstrument || dd.owner != e.target.owner || !ImGui::IsMouseHoveringRect(p0, p1)) return;
  const bool after = dd.slot < e.target.slot;
  if (p1.x - p0.x > 0.0f && state().lastStats.orientation == devchain::Orientation::Vertical) {
    const float y = after ? p1.y + 3.0f : p0.y - 5.0f;
    dl->PushClipRectFullScreen();
    dl->AddRectFilled(ImVec2(p0.x, y), ImVec2(p1.x, y + 2.0f), pal().hot, 1.0f);
    dl->PopClipRect();
  } else {
    const float x = after ? p1.x + 3.0f : p0.x - 5.0f;
    dl->PushClipRectFullScreen();
    dl->AddRectFilled(ImVec2(x, p0.y), ImVec2(x + 2.0f, p1.y), pal().hot, 1.0f);
    dl->PopClipRect();
  }
  ImGuiWindow* win = ImGui::GetCurrentWindow();
  if (ImGui::BeginDragDropTargetCustom(ImRect(p0, p1), win->GetID("##carddrop"))) {
    if (const ImGuiPayload* got = ImGui::AcceptDragDropPayload(kDragPayload, ImGuiDragDropFlags_AcceptNoDrawDefaultRect); got && got->IsDelivery()) {
      a.doc.moveSlot(dd.owner, dd.slot, e.target.slot);
      followMove(dd.owner, dd.slot, e.target.slot);
    }
    ImGui::EndDragDropTarget();
  }
}
void cardFrame(ImDrawList* dl, ImVec2 p0, ImVec2 p1, bool selected) {
  const auto& P = pal();
  dl->AddRect(p0, p1, selected ? P.hot : P.line, theme::radius(), 0, selected ? 1.5f : 1.0f);
}

// ---- the main knobs: the device's picture and up to eight knobs, always at 100 %
// (-1: the slot's own mix, last on an effect's card)
std::vector<int> knobsOf(App& a, const Entry& e, std::map<int, std::string>* names = nullptr) {
  std::vector<int> out;
  std::vector<std::string> used;  // the names on the card: a second "Depth" would say nothing
  const auto plain = [](const std::string& n) { return n.substr(0, n.find(" (")); };
  for (const devview::Main& m : devview::mainParams(a, e.target))
    if (std::find(out.begin(), out.end(), m.param) == out.end() && m.param >= 0 && m.param < static_cast<int>(e.info->params.size()) &&
        e.info->params[static_cast<size_t>(m.param)].name.find("legacy") == std::string::npos) {
      out.push_back(m.param);
      used.push_back(plain(m.label.empty() ? e.info->params[static_cast<size_t>(m.param)].name : m.label));
      if (names && !m.label.empty()) (*names)[m.param] = m.label;
    }
  for (size_t k = 0; e.info && k < e.info->params.size() && out.size() < 8; ++k) {
    const ParamDesc& d = e.info->params[k];
    if (!d.listed() || d.kind != ParamKind::Continuous || d.name.empty() || d.name.find("(ref.)") != std::string::npos || d.name.find("legacy") != std::string::npos || d.name.find("Version") != std::string::npos ||
        d.name.find("Reserved") != std::string::npos)
      continue;
    if (std::find(out.begin(), out.end(), static_cast<int>(k)) == out.end() && std::find(used.begin(), used.end(), plain(d.name)) == used.end()) out.push_back(static_cast<int>(k)), used.push_back(plain(d.name));
  }
  const size_t most = e.isInstrument ? 8 : 7;
  if (out.size() > most) out.resize(most);
  if (!e.isInstrument) out.push_back(-1);
  return out;
}
constexpr float kKnobCell = 89.0f, kKnobRow = 62.0f;
std::string knobLabel(const Entry& e, int k, const std::map<int, std::string>& names) {
  if (k < 0) return i18n::tr("Slot mix");
  const auto nm = names.find(k);
  std::string label = i18n::tr((nm != names.end() ? nm->second : e.info->params[static_cast<size_t>(k)].name).c_str());
  if (const size_t par = label.find(" ("); par != std::string::npos && par > 0) {
    int same = 0;  // two of one name (a flanger's two depths) keep what tells them apart
    for (const ParamDesc& o : e.info->params) {
      const std::string other = i18n::tr(o.name.c_str());
      same += other.substr(0, other.find(" (")) == label.substr(0, par);
    }
    if (same < 2) label.resize(par);
  }
  return label;
}
float knobNeed(App& a, const Entry& e, size_t most) {
  std::map<int, std::string> names;
  const std::vector<int> ks = knobsOf(a, e, &names);
  float w = 0;
  for (size_t i = 0; i < ks.size() && i < most; ++i) w = std::max(w, a.fontRegular->CalcTextSizeA(theme::kFontCaption, 1e9f, 0, knobLabel(e, ks[i], names).c_str()).x);
  return std::min(std::ceil(w) + 8.0f, 118.0f);
}
struct KnobsPlan {
  bool above = false;      // the picture above the knobs (else left of them)
  float w = 0, h = 0;      // the body it takes
  float picW = 0, picH = 0;
  int cols = 4, rows = 2;
};
constexpr float kPicMin = 56.0f;  // a picture narrower than this is left out
float headNeed(App& a, const Entry& e);
KnobsPlan planKnobs(App& a, const Entry& e, bool vertical, float viewW, float bodyH) {
  KnobsPlan p;
  const int n = std::max(1, static_cast<int>(knobsOf(a, e).size()));
  bool pic = devview::width(a, e.target) > 0.0f;
  const float cellW = std::max(kKnobCell, knobNeed(a, e, 8));
  if (vertical) {
    const float need = std::max(64.0f, std::min(96.0f, knobNeed(a, e, 6)));
    const float most = std::min(std::floor(viewW * 0.32f), std::floor(viewW - 8.0f - 2.0f * need));
    if (most < kPicMin) pic = false;
    p.w = viewW;
    p.h = 2.0f * kKnobRow;
    p.picW = pic ? std::min(p.h, most) : 0.0f;
    if (pic && state().stackPic >= kPicMin) p.picW = std::min(p.picW, state().stackPic);
    p.cols = std::max(1, static_cast<int>((viewW - p.picW - (pic ? 8.0f : 0.0f)) / need));
    p.picH = p.h;
    if (n <= p.cols) p.rows = 1, p.h = pic ? 84.0f : kKnobRow, p.picH = p.h;
    return p;
  }
  p.h = bodyH;
  p.above = pic && bodyH >= 2.0f * kKnobRow + 80.0f;
  if (p.above) {
    p.cols = 4;
    p.rows = (n + 3) / 4;
    p.w = 4.0f * cellW;
    p.w = std::max(p.w, headNeed(a, e) - 2.0f * devchain::kPadX);
    p.picW = p.w;
    p.picH = std::min(bodyH - static_cast<float>(p.rows) * kKnobRow - 4.0f, 260.0f);
  } else {
    p.rows = std::max(1, std::min(pic ? 2 : 4, static_cast<int>(bodyH / kKnobRow)));
    if (!pic && p.rows > 2 && n > 4) p.rows = 2;  // as wide as the other cards
    p.cols = !pic && n <= 4 ? n : std::max((n + p.rows - 1) / p.rows, 3);  // (up to four: one row, evenly over the card)
    p.picH = std::min(bodyH, 180.0f);
    p.picW = pic ? std::max(100.0f, std::min(p.picH, 176.0f)) : 0.0f;
    p.w = p.picW + (pic ? 8.0f : 0.0f) + static_cast<float>(p.cols) * cellW;
    // One smallest width for all cards, with room for the switch, the presets and the remove button; the knobs spread over it.
    p.w = std::max({p.w, 4.0f * kKnobCell, headNeed(a, e) - 2.0f * devchain::kPadX});
  }
  return p;
}
void drawKnobsBody(App& a, const Entry& e, ImVec2 b0, ImVec2 b1) {
  const bool vertical = state().lastStats.orientation == devchain::Orientation::Vertical;
  const KnobsPlan p = planKnobs(a, e, vertical, b1.x - b0.x, b1.y - b0.y);
  ImVec2 k0 = b0;
  if (p.picW > 0.0f) {
    ImGui::PushClipRect(b0, ImVec2(b0.x + p.picW, b0.y + p.picH), true);
    devview::draw(a, e.target, b0, ImVec2(b0.x + p.picW, b0.y + p.picH));
    ImGui::PopClipRect();
    if (p.above) k0.y += p.picH + 12.0f;
    else k0.x += p.picW + 8.0f;
  }
  std::map<int, std::string> names;
  std::vector<int> ks = knobsOf(a, e, &names);
  if (const size_t fit = static_cast<size_t>(p.cols * p.rows); !e.isInstrument && ks.size() > fit) ks.resize(fit), ks.back() = -1;
  const float cell = std::floor((b1.x - k0.x) / static_cast<float>(p.cols));
  const pui::CardLook look;
  for (size_t i = 0; i < ks.size(); ++i) {
    const int c = static_cast<int>(i) % p.cols, r = static_cast<int>(i) / p.cols;
    if (r >= p.rows) break;
    const ImVec2 at(k0.x + static_cast<float>(c) * cell, k0.y + static_cast<float>(r) * kKnobRow + 2.0f);
    if (ks[i] < 0) {
      ImGui::SetCursorScreenPos(at);
      pui::knobPid(a, slotMixParam(e.target.owner, e.target.slot), i18n::tr("Slot mix"), ui::kKnobMinRadius, cell);
      continue;
    }
    std::string label = knobLabel(e, ks[i], names);
    label = fitText(a.fontRegular, theme::kFontCaption, label, cell - 6.0f);
    pui::knobAt(a, e.target, ks[i], at, label.c_str(), pui::KnobSmall, cell);
  }
  if (e.type == "gl.patcherfx" || e.type == "gl.patcher") {  // K-405: its branches are edited in Braid
    const float y = k0.y + static_cast<float>(p.rows) * kKnobRow + 6.0f;
    if (y + 24.0f <= b1.y) {
      ImGui::SetCursorScreenPos(ImVec2(k0.x, y));
      ImGui::PushFont(a.fontRegular, theme::kFontCaption);
      if (flatBtn(a, "Edit its branches", i18n::tr("Edit its branches"))) {
        const Channel* owner = e.isInstrument ? a.doc.song().channel(e.target.owner) : nullptr;
        braidui::editGraph(a, owner ? owner->mixerTrack : e.target.owner, e.isInstrument ? -1 : e.target.slot);
      }
      ImGui::PopFont();
    }
  }
}

// The hint of a card's name; with the whole name first where the card shows it shortened or is folded.
void nameHint(const Entry& e, bool named, const char* text) {
  ui::Hint(named ? e.name + ": " + text : std::string(text));
}

void drawCollapsedCard(App& a, ImDrawList* dl, const Entry& e, ImVec2 p0, float w, float h) {
  const auto& P = pal();
  State& st = state();
  const uint64_t key = e.target.key();
  const bool selected = st.selected == key;
  const ImVec2 p1(p0.x + w, p0.y + h);
  dl->AddRectFilled(p0, p1, selected ? theme::mix(P.surface700, P.surface600, 0.35f) : theme::mix(P.surface800, P.surface700, 0.5f), theme::radius());
  const float x = p0.x + std::floor((w - kBtn) * 0.5f);
  if (headBtn("##expand", ui::Icon::Chevron, x, p0.y + 15.0f, "Unfold this device", false, &e)) st.collapsed.erase(key);
  headPower(a, dl, e, x, p0.y + 39.0f);
  ImGui::SetCursorScreenPos(ImVec2(p0.x + 1, p0.y + 52));
  ImGui::InvisibleButton("##strip", ImVec2(w - 2, std::max(12.0f, h - 53)));
  if (ImGui::IsItemClicked()) st.selected = key;
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) st.collapsed.erase(key);
  nameHint(e, true, i18n::tr(e.isInstrument ? "Double-click to unfold" : "Double-click to unfold; drag to reorder (Alt: copy)"));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, e.name);
  dragSource(a, e);
  if (ImGui::BeginPopupContextItem("##devmenu")) {
    deviceContextMenu(a, e);
    ImGui::EndPopup();
  }
  float y = p0.y + 56.0f;
  if (e.info && h > 90.0f && ui::drawPluginIcon(dl, e.info->type, ImVec2(p0.x + w * 0.5f, y + 8.0f), 16, ui::PluginIconSurface::DeviceBand, e.enabled ? 1.0f : 0.45f)) y += 24.0f;
  const float fs = theme::kFontCaption;
  const std::string label = fitText(a.fontBold, fs, e.name, std::max(12.0f, p1.y - 10.0f - y));
  const float tw = a.fontBold->CalcTextSizeA(fs, 1e9f, 0, label.c_str()).x;
  upwardText(dl, a.fontBold, fs, ImVec2(std::round(p0.x + (w - fs) * 0.5f) - 1.0f, y + tw), e.enabled ? P.text : P.textDim, label);
  dropMark(a, e, p0, p1);
  cardFrame(dl, p0, p1, selected);
}

int drawHead(App& a, ImDrawList* dl, const Entry& e, ImVec2 p0, ImVec2 p1, bool folded, int least = 0, bool measure = false);
void drawCollapsedBarHorizontal(App& a, ImDrawList* dl, const Entry& e, ImVec2 p0, float w, float h) {
  const auto& P = pal();
  const bool selected = state().selected == e.target.key();
  const ImVec2 p1(p0.x + w, p0.y + h);
  dl->AddRectFilled(p0, p1, selected ? theme::mix(P.surface700, P.surface600, 0.35f) : theme::mix(P.surface800, P.surface700, 0.5f), theme::radius());
  drawHead(a, dl, e, p0, p1, true, e.isInstrument ? 0 : state().stackLevel);
  dropMark(a, e, p0, p1);
  cardFrame(dl, p0, p1, selected);
}

// What the inline region measures the card by: a page's height is its own, not its plugin's editor's.
std::string pageType(const Entry& e) { return e.page == 0 ? e.type : e.type + "#page" + std::to_string(e.page); }

// How wide the header has to be to show all but the preset arrows.
float headNeed(App& a, const Entry& e) {
  HeadInfo& head = state().head;
  const HeadInfo was = head;
  drawHead(a, nullptr, e, ImVec2(0, 0), ImVec2(9999, devchain::kHeaderH), false, 0, true);
  const float w = head.needW;
  head = was;
  return w;
}

// The one header of a card (open, or folded in a narrow panel): fold, power, icon and name, the views of the card, then
// presets, mix, window, menu, remove. What has no room goes in this order: the preset arrows, the switch becomes one
// button with a list, the mix knob, the preset list, remove. All of it is in the menu.
// `least`: leave out at least that many. `measure`: draw nothing, only say how many this card has to.
int drawHead(App& a, ImDrawList* dl, const Entry& e, ImVec2 p0, ImVec2 p1, bool folded, int least, bool measure) {
  const auto& P = pal();
  State& st = state();
  const uint64_t key = e.target.key();
  const float cy = p0.y + devchain::kHeaderH * 0.5f;
  st.head = HeadInfo{};
  st.head.page = e.page;
  // the views
  const char* labels[5];
  int ids[5], n = 0, at = 0;
  const Channel* pc = pageChannel(a, e);
  if (canKnobs(e)) labels[n] = "Knobs", ids[n++] = -1;
  if (pc) {
    const ChannelPages pages = channelPages(*pc);
    for (int i = e.tight ? 1 : 0; i < pages.count; ++i) labels[n] = pages.labels[i], ids[n++] = pages.page(i);
  } else if (canKnobs(e) && !e.tight)
    labels[n] = "Plugin", ids[n++] = 0;
  for (int i = 0; i < n; ++i)
    if (ids[i] == (e.knobs && e.page == 0 ? -1 : e.page)) at = i;
  if (folded || n < 2) n = 0;
  const float fs = theme::kFontCaption;
  st.head.nameW = a.fontBold->CalcTextSizeA(fs, 1e9f, 0, e.name.c_str()).x;
  float seg = 0.0f;
  for (int i = 0; i < n; ++i) seg = std::max(seg, std::ceil(a.fontRegular->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, i18n::tr(labels[i])).x) + 14.0f);
  const float segW = seg * static_cast<float>(n) + 4.0f;
  const float listW = n ? std::ceil(a.fontRegular->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, i18n::tr(labels[at])).x) + 40.0f : 0.0f;
  const bool fx = !e.isInstrument;
  host::HostedInstance* hi = e.hosted ? hostedInstanceFor(a, e.target) : nullptr;
  bool presets = !folded && (e.hosted ? hi && hostedui::presetCount(hi) > 0 : e.info != nullptr), arrows = presets, mix = fx && !folded && !e.knobs, mixName = mix, remove = fx;
  int form = n ? 2 : 0;  // the switch: 2 whole, 1 one button
  const char* mixText = i18n::tr("Slot mix");
  const float mixTextW = std::ceil(a.fontRegular->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, mixText).x) + 6.0f;
  const float left = 4.0f + 2.0f * kBtn + 4.0f + 22.0f + (e.frozen ? 20.0f : 0.0f);
  const float room = p1.x - p0.x;
  auto need = [&](float nameW) {
    return left + nameW + 12.0f + (form == 2 ? segW + 12.0f : form == 1 ? listW + 12.0f : 0.0f) + (presets ? kBtn : 0.0f) + (arrows ? 2.0f * kBtn : 0.0f) + (mix ? kBtn + 8.0f + (mixName ? mixTextW : 0.0f) : 0.0f) +
           2.0f * kBtn + (remove ? kBtn : 0.0f) + 4.0f;
  };
  auto leaveOut = [&](int step) {
    if (step == 0) arrows = false;
    else if (step == 1) mixName = false;
    else if (step == 2) form = std::min(form, 1);
    else if (step == 3) mix = false;
    else if (step == 4) presets = false;
    else if (step == 5) remove = false;
    else form = 0;
  };
  // A long name is shortened (whole in the hint) before the switch, the presets or the remove button go.
  auto named = [&](int step) { return step < 2 ? st.head.nameW : std::min(st.head.nameW, kNameKept); };
  if (measure) {
    const bool arrowsWere = std::exchange(arrows, false), mixWas = std::exchange(mix, false);
    st.head.needW = std::ceil(need(std::min(st.head.nameW, kNameKept)));
    arrows = arrowsWere, mix = mixWas;
  }
  int level = 0;
  if (measure) {  // (one very long name, which is shortened anyway, does not empty the others' headers)
    while (level < kHeadLevels && need(std::min(st.head.nameW, room * 0.5f)) > room) leaveOut(level++);
    return level;
  }
  for (; level < kHeadLevels && (level < least || need(named(level)) > room); ++level) leaveOut(level);
  st.head.presets = presets, st.head.remove = remove;
  st.head.form = form == 2 ? "switch" : form == 1 ? "button" : "";
  // left
  float lx = p0.x + 4.0f;
  if (headBtn("##collapse", folded ? ui::Icon::Chevron : ui::Icon::ChevronDown, lx, cy, folded ? "Unfold this device" : "Fold this device", false, &e)) {
    if (folded) st.collapsed.erase(key);
    else st.collapsed.insert(key);
  }
  lx += kBtn;
  headPower(a, dl, e, lx, cy);
  lx += kBtn + 4.0f;
  // right
  float rx = p1.x - 4.0f;
  if (remove) {
    rx -= kBtn;
    if (headBtn("##remove", ui::Icon::Close, rx, cy, "Remove this effect", false, &e)) removeDevice(a, e);
  }
  rx -= kBtn;
  if (headBtn("##menubtn", ui::Icon::More, rx, cy, "Device menu", false, &e)) ImGui::OpenPopup("##devmenu");
  rx -= kBtn;
  const bool winOpen = floatingWindowOpen(a, e);
  if (headBtn("##popout", ui::Icon::WindowPopout, rx, cy, winOpen ? "Close its window" : "Open its window", winOpen, &e)) toggleFloatingWindow(a, e);
  if (mix) {
    rx -= 4.0f + kBtn;
    ImGui::SetCursorScreenPos(ImVec2(rx, std::round(cy - ui::KnobMinSize() * 0.5f)));
    ui::ParamKnob("##mix", slotMixParam(e.target.owner, e.target.slot), ui::kKnobMinRadius);
    if (mixName) {
      rx -= mixTextW;
      dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(rx, theme::textTop(a.fontRegular, theme::kFontLabel, p0.y, devchain::kHeaderH)), P.textDim, mixText);
    }
    rx -= 4.0f;
  }
  if (presets) {
    if (arrows) {
      rx -= kBtn;
      if (headBtn("##pnext", ui::Icon::Right, rx, cy, "Next preset", false, &e)) stepDevicePreset(a, e, 1);
    }
    rx -= kBtn;
    if (headBtn("##plist", ui::Icon::ListRows, rx, cy, "Presets", false, &e)) ImGui::OpenPopup("##presets");
    if (arrows) {
      rx -= kBtn;
      if (headBtn("##pprev", ui::Icon::Left, rx, cy, "Previous preset", false, &e)) stepDevicePreset(a, e, -1);
    }
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 8));
  if (ImGui::BeginPopup("##presets")) {
    presetPopupBody(a, e);
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar();
  // name and switch
  const float iconW = 22.0f, nameX = lx + iconW;
  const float swW = form == 2 ? segW : form == 1 ? listW : 0.0f;
  const float nameRoom = std::max(10.0f, rx - nameX - 8.0f - (swW > 0.0f ? swW + 12.0f : 0.0f) - (e.frozen ? 20.0f : 0.0f));
  ImGui::SetCursorScreenPos(ImVec2(lx, p0.y + 1.0f));
  ImGui::SetNextItemAllowOverlap();
  ImGui::InvisibleButton("##title", ImVec2(std::max(10.0f, rx - lx - 2.0f), devchain::kHeaderH - 2.0f));
  if (ImGui::IsItemClicked()) st.selected = key;
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    if (folded) st.collapsed.erase(key);
    else st.collapsed.insert(key);
  }
  nameHint(e, folded || st.head.nameW > nameRoom, i18n::tr(e.isInstrument ? "Click to select, double-click to fold" : "Click to select, double-click to fold; drag to reorder (Alt: copy)"));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, e.name);
  dragSource(a, e);
  if (ImGui::BeginPopupContextItem("##devmenu")) {
    deviceContextMenu(a, e);
    ImGui::EndPopup();
  }
  if (e.info) ui::drawPluginIcon(dl, e.info->type, ImVec2(lx + 8.0f, cy), 16, ui::PluginIconSurface::DeviceBand, e.enabled ? 1.0f : 0.45f);
  else ui::drawIcon(dl, ui::Icon::Plug, ImVec2(lx + 8.0f, cy), 14.0f, P.textDim);
  st.head.nameRoom = nameRoom;
  namefit::draw(dl, a.fontBold, fs, ImVec2(nameX, theme::textTop(a.fontBold, fs, p0.y, devchain::kHeaderH)), nameRoom, e.enabled ? P.text : P.textDim, e.name.c_str());
  float sx = std::round(nameX + std::min(st.head.nameW, nameRoom) + 8.0f);
  if (e.frozen) {
    ui::drawIcon(dl, ui::Icon::Snowflake, ImVec2(sx + 7.0f, cy), 13.0f, theme::litRole(theme::role::kSlice));
    sx += 20.0f;
  }
  sx += 4.0f;
  auto choose = [&](int i) {
    if (ids[i] <= 0) setPage(e.target, 0), setView(e, ids[i] < 0 ? 1 : 2);
    else setPage(e.target, ids[i]);
  };
  ImGui::PushFont(a.fontRegular, theme::kFontLabel);
  if (form == 2) {
    ImGui::SetCursorScreenPos(ImVec2(sx, std::round(cy - 10.0f)));
    int now = at;
    if (ui::Segmented("##dcpages", labels, n, &now, seg, 20.0f)) choose(now);
  } else if (form == 1) {
    ImGui::SetCursorScreenPos(ImVec2(sx, std::round(cy - 10.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, 4));
    if (ui::BeginCombo("##dcview", i18n::tr(labels[at]), listW)) {
      for (int i = 0; i < n; ++i)
        if (ImGui::Selectable(i18n::tr(labels[i]), i == at)) choose(i);
      ImGui::EndCombo();
    }
    ImGui::PopStyleVar();
  }
  ImGui::PopFont();
  st.head.at0 = ImVec2(sx, cy - 10.0f);
  st.head.at1 = ImVec2(sx + swW, cy + 10.0f);
  return level;
}

devchain::HostedSlotMode drawExpandedCard(App& a, ImDrawList* dl, const Entry& e, const devchain::DeviceBox& box, ImVec2 p0, ImRect scrollClip,
                                          float maxEmbedBodyW) {
  const auto& P = pal();
  State& st = state();
  const uint64_t key = e.target.key();
  const bool selected = st.selected == key;
  const float w = box.w, h = box.h;
  const ImVec2 p1(p0.x + w, p0.y + h);
  const float hdrH = devchain::kHeaderH;

  // Card frame & header background
  dl->AddRectFilled(p0, p1, theme::mix(P.surface900, P.surface800, 0.5f), theme::radius());
  dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + hdrH), selected ? theme::mix(P.surface700, P.surface600, 0.35f) : theme::mix(P.surface800, P.surface700, 0.5f), theme::radius(), ImDrawFlags_RoundCornersTop);
  dl->AddLine(ImVec2(p0.x + 1, p0.y + hdrH), ImVec2(p1.x - 1, p0.y + hdrH), P.line);
  drawHead(a, dl, e, p0, p1, false, e.isInstrument ? 0 : st.stackLevel);

  // ---- Card body ----
  a11ykeys::part(1 - a11ykeys::partLayer(), true);
  const ImVec2 b0(p0.x + devchain::kPadX, p0.y + hdrH + devchain::kPadY);
  const ImVec2 b1(p1.x - devchain::kPadX, p1.y - devchain::kPadY);
  devchain::HostedSlotMode renderedMode = devchain::HostedSlotMode::CompactCard;
  if (e.knobs) {
    drawKnobsBody(a, e, b0, b1);
    if (!e.enabled) dl->AddRectFilled(ImVec2(p0.x + 1, p0.y + hdrH + 1), ImVec2(p1.x - 1, p1.y - 1), theme::withAlpha(theme::mix(P.surface900, P.surface800, 0.5f), 0.55f), theme::radius(), ImDrawFlags_RoundCornersBottom);
  } else if (e.hostedBody()) {
    renderedMode = drawHostedBody(a, dl, e, box, b0, b1, scrollClip, maxEmbedBodyW);
  } else {
    // The layout places the editor: top-aligned when filling (centred in Natural size's taller row).
    const float offX = box.offX;
    const float offY = box.offY;
    // K-569: an editor too tall for the panel at the smallest scale scrolls under a slim scrollbar.
    const bool scrolls = box.bodyScrolls;
    float scrollY = 0.0f;
    if (scrolls) {
      float& sy = st.bodyScroll[key];
      if (st.followBody == key) {  // the keyboard focus came to a control in it
        const float h = st.followY1 - st.followY0, air = std::clamp((b1.y - b0.y - h) * 0.5f, 0.0f, 16.0f);
        if (st.followY1 + air > b1.y && h <= b1.y - b0.y) sy += st.followY1 + air - b1.y;
        else if (st.followY0 - air < b0.y && h <= b1.y - b0.y) sy += st.followY0 - air - b0.y;
      }
      sy = std::round(devchain::clampBodyScroll(sy, box.contentH, box.bodyH));
      scrollY = sy;
    } else {
      st.bodyScroll.erase(key);
    }
    if (st.followBody == key) st.followBody = 0;
    ImGuiContext& g = *GImGui;
    const float wheel = g.IO.MouseWheel;
    const bool gesture = scrolls && st.bodyWheelKey == key && ImGui::GetTime() - st.bodyWheelAt < wheelroute::kGestureGap;
    if (gesture) g.IO.MouseWheel = 0.0f;
    const ImGuiID hoveredBefore = g.HoveredId;
    ImRect clip(b0, scrolls ? ImVec2(b1.x - devchain::kBodyScrollW - 2.0f, b1.y) : b1);
    clip.ClipWithFull(scrollClip);
    ImGui::SetCursorScreenPos(ImVec2(b0.x + offX, b0.y + offY - scrollY));
    edzoomui::beginInline(e.zoomKey, pageType(e), e.designW, box.scale, clip.Min, clip.Max);
    if (e.page != 0) {
      // (a child of the page's own width: the page's lists and rows end at its edge, not at the chain's; the inline
      // region is only one itself while it is scaled)
      ImGui::BeginChild(("##edzoom_" + e.zoomKey + "_page").c_str(), ImVec2(e.designW + 4.0f, 0), ImGuiChildFlags_AutoResizeY,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
      drawChannelPage(a, e.target.owner, e.page, e.designW);
      ImGui::EndChild();
    } else if (e.info) {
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
    g.IO.MouseWheel = wheel;
    if (scrolls) {
      // The wheel over the card's free space scrolls it; over a control (or a list that scrolls by itself) it is theirs.
      const CardHover over = wheel != 0.0f && !g.IO.KeyShift && !g.IO.KeyCtrl && !g.IO.KeySuper ? cardHover(e, p0, p1) : CardHover::None;
      if (over != CardHover::None) {
        bool taken = over == CardHover::Editor && ((g.HoveredId != 0 && g.HoveredId != hoveredBefore) || ui::wheelTaken());
        for (const ImGuiWindow* w = g.HoveredWindow; w && w != ImGui::GetCurrentWindow() && !taken; w = w->ParentWindow)
          taken = w->ScrollMax.y > 0.0f && !(w->Flags & ImGuiWindowFlags_NoScrollWithMouse);
        if (gesture || !taken) {
          float& sy = st.bodyScroll[key];
          sy = devchain::clampBodyScroll(sy - wheel * 48.0f, box.contentH, box.bodyH);
          st.bodyWheelKey = key;
          st.bodyWheelAt = ImGui::GetTime();
        }
      }
      drawBodyScrollbar(dl, key, ImVec2(b1.x - devchain::kBodyScrollW, b0.y), b1, box.contentH, box.bodyH, false);
    }
    if (!e.enabled) {
      // Subtle visual bypass veil over the body (drawn on the parent list behind/with crisp border).
      dl->AddRectFilled(ImVec2(p0.x + 1, p0.y + hdrH + 1), ImVec2(p1.x - 1, p1.y - 1), theme::withAlpha(theme::mix(P.surface900, P.surface800, 0.5f), 0.55f), theme::radius(), ImDrawFlags_RoundCornersBottom);
    }
  }
  // Wheel over the card (its header, edges, scrollbar: the interface itself takes its own wheel)
  // scrolls a body taller than the panel.
  if (e.hostedBody() && box.bodyScrolls && renderedMode == devchain::HostedSlotMode::NativeEmbed &&
      cardHover(e, p0, p1) != CardHover::None) {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.MouseWheel != 0.0f && !io.KeyShift) {
      float& sy = st.bodyScroll[key];
      sy = devchain::clampBodyScroll(sy - io.MouseWheel * 48.0f, box.contentH, box.bodyH);
    }
  }
  // Drop presets / samples from browser onto the card
  ImGui::SetCursorScreenPos(p0);
  browserui::pluginWindowDropTarget(a, e.target);
  dropMark(a, e, p0, p1);

  // Outer crisp border
  dl->AddRect(p0, p1, selected ? P.hot : P.line, theme::radius(), 0, selected ? 1.5f : 1.0f);
  return renderedMode;
}

// The chain's end: says what it is for and takes the free room, so an empty panel explains itself.
void drawAddTile(App& a, ImDrawList* dl, const MixerTrack* mt, int freeSl, ImVec2 p0, ImVec2 p1, const char* id) {
  const auto& P = pal();
  const bool dragging = ImGui::GetDragDropPayload() != nullptr;
  ImGui::PushID(id);
  ImGui::SetCursorScreenPos(p0);
  const bool can = mt && freeSl >= 0;
  const bool hit = ImGui::InvisibleButton("+ Add effect##plus", ImVec2(p1.x - p0.x, p1.y - p0.y)) && can;
  const bool hov = (ImGui::IsItemHovered() || dragging) && can;
  dl->AddRectFilled(p0, p1, theme::withAlpha(P.surface800, hov ? 0.6f : 0.35f), theme::radius());
  dl->AddRect(p0, p1, dragging ? P.hot : theme::withAlpha(P.lineStrong, 0.5f), theme::radius(), 0, dragging ? 1.5f : 1.0f);
  if (can) {
    int lastUsed = -1;
    for (int k = 0; k < static_cast<int>(mt->slots.size()); ++k)
      if (!mt->slots[static_cast<size_t>(k)].plugin.type.empty()) lastUsed = k;
    acceptDropOnSlot(a, mt->id, std::max(0, lastUsed), freeSl);
  }
  const ImVec2 c(std::round((p0.x + p1.x) * 0.5f), std::round((p0.y + p1.y) * 0.5f));
  const float fs = theme::kFontCaption, fl = theme::kFontLabel;
  const char* t1 = can ? i18n::tr("Add effect") : i18n::tr("The track is full");
  const char* t2 = can ? i18n::tr("or drop one here") : i18n::tr("50 effects at most");
  const float w1 = a.fontBold->CalcTextSizeA(fs, 1e9f, 0, t1).x, w2 = a.fontRegular->CalcTextSizeA(fl, 1e9f, 0, t2).x;
  const float full = w1 + (can ? 20.0f : 0.0f);
  const bool two = p1.y - p0.y >= 60.0f;
  const float y = two ? c.y - 17.0f : c.y - 8.0f;
  float x = std::round(c.x - full * 0.5f);
  if (can) ui::drawIcon(dl, ui::Icon::Plus, ImVec2(x + 6.0f, y + 8.0f), 12.0f, hov ? P.text : P.textDim), x += 20.0f;
  dl->AddText(a.fontBold, fs, ImVec2(x, theme::textTop(a.fontBold, fs, y, 16.0f)), hov ? P.text : P.textDim, t1);
  if (two) dl->AddText(a.fontRegular, fl, ImVec2(std::round(c.x - w2 * 0.5f), theme::textTop(a.fontRegular, fl, y + 18.0f, 16.0f)), P.textFaint, t2);
  if (hit) ImGui::OpenPopup("##addfx");
  if (can) addPopup(a, "##addfx", mt->id, freeSl, p0, p1);
  ImGui::PopID();
}
void drawAddCard(App& a, ImDrawList* dl, const MixerTrack* mt, int freeSl, ImVec2 p0, float w, float h) {
  drawAddTile(a, dl, mt, freeSl, p0, ImVec2(p0.x + w, p0.y + h), "##addcard");
}
void drawVerticalAddCard(App& a, ImDrawList* dl, const MixerTrack* mt, int freeSl, ImVec2 p0, float w, float h) {
  drawAddTile(a, dl, mt, freeSl, p0, ImVec2(p0.x + w, p0.y + h), "##vaddcard");
}

// The bar both views share: the view switch, whose chain it is, "Add", the menu.
void drawTopBar(App& a, ImDrawList* dl, const Channel* ch, const MixerTrack* mt, int freeSl, const std::vector<Entry>& entries, ImVec2 p0, float w) {
  const auto& P = pal();
  State& st = state();
  const Song& s = a.doc.song();
  const float h = devchain::kTopBarH, cy = p0.y + h * 0.5f, by = std::round(cy - kBtn * 0.5f);
  const ImVec2 p1(p0.x + w, p0.y + h);
  dl->AddRectFilled(p0, p1, theme::mix(P.surface800, P.surface900, 0.45f));
  dl->AddLine(ImVec2(p0.x, p1.y - 1.0f), ImVec2(p1.x, p1.y - 1.0f), P.line, 1.0f);
  float rx = p1.x - 8.0f - kBtn;
  if (headBtn("##tb_menu", ui::Icon::More, rx, cy, "Device chain menu")) ImGui::OpenPopup("##tbmenu");
  ImGui::SetNextWindowPos(ImVec2(rx + kBtn, by + kBtn + 4.0f), ImGuiCond_Appearing, ImVec2(1, 0));
  if (ImGui::BeginPopup("##tbmenu")) {
    if (ImGui::MenuItem(i18n::tr("Fold all"))) for (const Entry& e : entries) st.collapsed.insert(e.target.key());
    if (ImGui::MenuItem(i18n::tr("Unfold all"))) for (const Entry& e : entries) st.collapsed.erase(e.target.key());
    ImGui::Separator();
    int knobs = 0, whole = 0, able = 0;
    for (const Entry& e : entries)
      if (canKnobs(e)) {
        const auto it = st.view.find(e.target.key());
        ++able, knobs += it != st.view.end() && it->second == 1, whole += it != st.view.end() && it->second == 2;
      }
    if (ImGui::MenuItem(i18n::tr("Automatic, by free space"), nullptr, able && !knobs && !whole)) st.view.clear();
    if (ImGui::MenuItem(i18n::tr("Main knobs on every card"), nullptr, able && knobs == able)) for (const Entry& e : entries) if (canKnobs(e)) setView(e, 1);
    if (ImGui::MenuItem(i18n::tr("Whole plugins"), nullptr, able && whole == able)) for (const Entry& e : entries) if (canKnobs(e)) setView(e, 2);
    ImGui::Separator();
    const bool on = naturalSize(a);
    if (ImGui::MenuItem(i18n::tr("Plugins at 100 %"), nullptr, on)) setNaturalSize(a, !on);
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Add a Junction (branches)"), nullptr, false, mt && freeSl >= 0)) addEffectInline(a, mt->id, freeSl, "gl.patcherfx");
    if (ImGui::MenuItem(i18n::tr("Open the Master chain window"))) a.showMaster = true, a.focusWindow = "Master chain";
    ImGui::EndPopup();
  }
  const float fl = theme::kFontLabel, fs = theme::kFontCaption;
  if (mt && freeSl >= 0) {
    const bool words = w >= 400.0f;
    const char* t = i18n::tr("Add effect");
    const float bw = words ? std::ceil(a.fontRegular->CalcTextSizeA(fl, 1e9f, 0, t).x) + 34.0f : kBtn;
    rx -= bw + 4.0f;
    ImGui::SetCursorScreenPos(ImVec2(rx, by));
    const bool hit = ImGui::InvisibleButton("Add effect##tb", ImVec2(bw, kBtn));
    const theme::FaceLook lk = flat(false, ImGui::IsItemHovered(), ImGui::IsItemActive());
    dl->AddRectFilled(ImVec2(rx, by), ImVec2(rx + bw, by + kBtn), lk.face, theme::radiusSm());
    dl->AddRect(ImVec2(rx, by), ImVec2(rx + bw, by + kBtn), lk.edge, theme::radiusSm());
    ui::drawIcon(dl, ui::Icon::Plus, ImVec2(rx + (words ? 14.0f : kBtn * 0.5f), cy), 11.0f, lk.text);
    if (words) dl->AddText(a.fontRegular, fl, ImVec2(rx + 25.0f, theme::textTop(a.fontRegular, fl, by, kBtn)), lk.text, t);
    ui::Hint("Add an effect at the end of the chain");
    if (hit) ImGui::OpenPopup("##tbadd");
    addPopup(a, "##tbadd", mt->id, freeSl, ImVec2(rx, by), ImVec2(rx + bw, by + kBtn));
  }
  float lx = p0.x + 8.0f;
  if (rx - lx > braidui::switchWidth() + 50.0f) lx += braidui::drawSwitch(a, dl, ImVec2(lx, by), kBtn) + 12.0f;
  dl->AddRectFilled(ImVec2(lx, cy - 7.0f), ImVec2(lx + 3.0f, cy + 7.0f), ch ? theme::rgb(ch->color) : P.textDim, 1.5f);
  lx += 9.0f;
  std::string name, sub;
  if (mt) {
    const int idx = s.mixerIndex(mt->id);
    name = idx == 0 ? std::string(i18n::tr("Master")) : mixerTrackName(s, static_cast<size_t>(idx));
  }
  if (ch) {
    const std::string own = ch->name.empty() ? std::string(i18n::tr("Channel")) : ch->name;
    if (!name.empty() && name != own) sub = std::string(i18n::tr("to")) + " " + name + "  \xC2\xB7  ";
    name = own;
  }
  const float nameW = a.fontBold->CalcTextSizeA(fs, 1e9f, 0, name.c_str()).x, room = std::max(16.0f, rx - lx - 8.0f);
  namefit::draw(dl, a.fontBold, fs, ImVec2(lx, theme::textTop(a.fontBold, fs, p0.y, h)), std::min(nameW + 1.0f, room), P.text, name.c_str());
  lx += nameW + 10.0f;
  long fxn = 0;
  for (const Entry& e : entries) fxn += e.isInstrument ? 0 : 1;
  sub += fxn == 0 ? std::string(i18n::tr("no effects")) : i18n::plural(fxn, "%d effect", "%d effects");
  if (a.fontRegular->CalcTextSizeA(fl, 1e9f, 0, sub.c_str()).x <= rx - lx - 10.0f)
    dl->AddText(a.fontRegular, fl, ImVec2(lx, theme::textTop(a.fontRegular, fl, p0.y, h)), P.textDim, sub.c_str());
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

// K-569: the instrument waiting to open here. Its card draws it; this watches what came of it.
void watchPending(App& a, const Channel* shown) {
  State& st = state();
  if (st.pending == kNoId) return;
  const PluginTarget t{st.pending, -1};
  const int frame = ImGui::GetFrameCount();
  const double waited = ImGui::GetTime() - st.pendingAt;
  const bool dropped = frame - st.pendingFrame > 1 || !shown || shown->id != st.pending || hostedui::standaloneWindowOpen(a, t);
  st.pendingFrame = frame;
  if (dropped || hostedui::isChainEmbedded(t)) {
    st.pending = kNoId;
    return;
  }
  bool loading = false;
  const bool refused = hostedui::chainRefusal(a, t, &loading) != devchain::EmbedFallbackReason::None;
  // Tests: a plugin that never finishes loading, and how many seconds to give it.
  static const char* const heldFor = std::getenv("GRIDLINE_TEST_CHAIN_LOADING_SECONDS");
  if (heldFor) loading = true;
  if ((!refused || loading) && waited <= (heldFor ? std::atof(heldFor) : kPendingSeconds)) return;
  st.pending = kNoId;
  if (refused) a.openChannelWindow(t.owner);
}

}  // namespace

bool takesChannel(App& a, ObjectId channel) {
  if (!a.settings.getBool("ui.pluginsInDeviceChain")) return false;
  const Channel* c = a.doc.song().channel(channel);
  if (!c || layoutui::active() != layout::Preset::Studio || braidui::enabled(a) || ImGui::GetFrameCount() - state().rowFrame > 1) return false;
  if (!isHostedType(c->plugin.type)) return true;
  bool loading = false;
  return hostedui::chainRefusal(a, PluginTarget{channel, -1}, &loading) == devchain::EmbedFallbackReason::None || loading;
}

bool showChannel(App& a, ObjectId channel) {
  if (!takesChannel(a, channel)) return false;
  State& st = state();
  a.selectChannel(channel);
  st.busFocus = kNoId;
  const PluginTarget t{channel, -1};
  st.collapsed.erase(t.key());
  setPage(t, 0);  // (the click shows the plugin)
  st.selected = t.key();
  st.scrollX = st.scrollY = 0.0f;  // (the instrument is the first card)
  if (a.settingsChannel != kNoId && a.settingsChannel != channel) hostedui::closeStandaloneWindow(a, PluginTarget{a.settingsChannel, -1});
  hostedui::closeStandaloneWindow(a, t);
  if (isHostedType(a.doc.song().channel(channel)->plugin.type)) st.pending = channel, st.pendingFrame = ImGui::GetFrameCount(), st.pendingAt = ImGui::GetTime();
  a.focusWindow = "Device chain";
  return true;
}

void draw(App& a) {
  const auto& P = pal();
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
  st.rowFrame = ImGui::GetFrameCount();
  watchPending(a, ch);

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
    e.frozen = ch->freeze.frozen();
    e.designW = e.info && e.info->editorWidth > 0 ? e.info->editorWidth : (!e.info ? layerui::editorWidth() : 600.0f);
    e.zoomKey = "dc_" + std::to_string(e.target.key());
    if (const auto it = st.page.find(e.target.key()); it != st.page.end()) {
      const ChannelPages pages = channelPages(*ch);
      e.page = pages.page(pages.at(it->second));  // (a page the new instrument does not have: the plugin)
      if (e.page != 0) e.zoomKey += "_page" + std::to_string(e.page);
      else st.page.erase(it);
    }
    if (e.page == 0) e.designH = edzoomui::inlineDesignSize(e.zoomKey, e.type, e.designW).y;
    entries.push_back(std::move(e));
  }
  const int freeSl = firstFreeSlot(mt);
  if (mt) {
    for (int k = 0; k < static_cast<int>(mt->slots.size()); ++k) {
      const EffectSlot& sl = mt->slots[static_cast<size_t>(k)];
      if (sl.plugin.type.empty()) continue;
      const PluginInfo* fx = findPlugin(sl.plugin.type);
      const bool hosted = isHostedType(sl.plugin.type);
      if (!fx && !hosted) continue;
      Entry e;
      e.target = PluginTarget{mt->id, k};
      e.info = fx;
      e.type = sl.plugin.type;
      e.name = fx ? fx->name : missingOf(a, e.target, sl.plugin).name;
      if (e.name.empty()) e.name = i18n::tr("Unknown plugin");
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
  if (st.devView != 0)
    for (const Entry& e : entries)
      if (canKnobs(e)) st.view[e.target.key()] = st.devView;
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

  // ---- the bar above the cards ----
  const ImVec2 panelP0 = ImGui::GetCursorScreenPos();
  const ImVec2 panelAvail = ImGui::GetContentRegionAvail();
  const float panelW = std::max(1.0f, panelAvail.x);
  drawTopBar(a, ImGui::GetWindowDrawList(), ch, mt, freeSl, entries, panelP0, panelW);

  // ---- Orientation: auto Vertical Stack in narrow/portrait docks (e.g. docked right beside Mixer) ----
  const ImVec2 bodyP0(panelP0.x, panelP0.y + devchain::kTopBarH);
  const float bodyAvailW = panelW;
  const float bodyAvailH = std::max(devchain::kMinCardH, panelAvail.y - devchain::kTopBarH);
  const bool vertical = devchain::chooseOrientation(bodyAvailW, bodyAvailH) == devchain::Orientation::Vertical;

  const float sbTotal = (vertical ? devchain::kScrollbarW : devchain::kScrollbarH) + 1.0f;  // a hairline and the rail
  const bool bar = st.bar;
  const float childW = vertical ? std::max(devchain::kMinExpandedW, std::floor(bodyAvailW - (bar ? sbTotal : 0.0f))) : bodyAvailW;
  const float childH = vertical ? std::max(devchain::kMinCardH, std::floor(bodyAvailH))
                                : std::max(devchain::kMinCardH, std::floor(bodyAvailH - (bar ? sbTotal : 0.0f)));

  ImGui::SetCursorScreenPos(bodyP0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild("##studio_devchain", ImVec2(childW, childH), ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();

  ImGuiWindow* win = ImGui::GetCurrentWindow();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 origin = ImGui::GetCursorScreenPos();
  const float pad = devchain::kCanvasPad;
  const float innerW = std::max(40.0f, win->InnerRect.GetWidth() - 2.0f * pad);
  const float innerH = std::max(devchain::kMinCardH, win->InnerRect.GetHeight() - 2.0f * pad);
  // The panel is the only limit for an installed plugin's own interface (no fixed cap): a resizable
  // one is asked for the panel's body height, a fixed one taller than that embeds and scrolls.
  const float maxEmbedBodyW = vertical ? std::max(40.0f, innerW - 2.0f * devchain::kPadX)
                                       : std::max(devchain::kMinExpandedW - 2.0f * devchain::kPadX, innerW - 2.0f * devchain::kPadX - 16.0f);
  const float probeBodyH = vertical ? std::min(240.0f, std::max(160.0f, std::floor(maxEmbedBodyW * 0.80f)))
                                    : std::max(24.0f, innerH - devchain::kHeaderH - 2.0f * devchain::kPadY);
  const bool natural = naturalSize(a);
  const devchain::SizeMode sizeMode = natural ? devchain::SizeMode::Natural : devchain::SizeMode::Fill;
  const bool hasAddCard = mt != nullptr;

  // Build pure layout specs (querying hosted plugins' negotiated native sizes against capped viewport bounds).
  // A built-in with too little room (or by choice) shows its main knobs; `w` x `h`: the room for a card.
  auto arrange = [&](const Entry& e, devchain::DeviceSpec& sp, float w, float h) -> bool {  // whether it is too tight for the whole plugin
    sp.knobs = false;
    if (!canKnobs(e)) return false;
    const auto it = st.view.find(e.target.key());
    const int want = it == st.view.end() ? 0 : it->second;
    const float bodyW = w - 2.0f * devchain::kPadX, bodyH = h - devchain::kHeaderH - 2.0f * devchain::kPadY;
    const float dw = std::max(160.0f, e.designW), dh = e.designH > 16.0f ? e.designH : devchain::estimateDesignHeight(dw);
    const float spare = st.byRoom.count(e.target.key()) > 0 ? devchain::kSpare : 0.0f;
    const float fit = vertical ? (bodyW - spare) / dw : (bodyH - spare) / dh;
    const bool tight = vertical && fit < devchain::kMinScale;
    if (want != 1 && !tight && (want != 0 || natural || fit >= devchain::kMinScale)) return tight;
    if (e.page != 0 || st.collapsed.count(e.target.key()) > 0) return tight;
    const KnobsPlan kp = planKnobs(a, e, vertical, vertical ? bodyW : 0.0f, bodyH);
    sp.knobs = true;
    sp.nativeW = kp.w;
    sp.nativeH = kp.h;
    return tight;
  };
  st.stackPic = 0.0f, st.stackLevel = 0;
  if (vertical) {
    float pic = 0.0f;
    for (const Entry& e : entries) {
      if (!canKnobs(e)) continue;
      const float w = planKnobs(a, e, true, innerW - 2.0f * devchain::kPadX, 0.0f).picW;
      if (w > 0.0f) pic = pic > 0.0f ? std::min(pic, w) : w;
    }
    st.stackPic = pic;
  }
  std::vector<devchain::DeviceSpec> specs;
  specs.reserve(entries.size());
  for (Entry& e : entries) {
    devchain::DeviceSpec sp;
    if (e.page != 0) {
      const float room = innerW - 2.0f * devchain::kPadX - (vertical ? 0.0f : devchain::kBodyScrollW + 2.0f);
      e.designW = std::floor(std::clamp(room, kPageMinW, kPageW));
      e.designH = edzoomui::inlineDesignSize(e.zoomKey, pageType(e), e.designW).y;
      sp.page = true;
      if (e.hosted && hostedui::isChainEmbedded(e.target)) hostedui::detachChainEmbed(e.target, "a page of the channel shown");
    }
    e.tight = arrange(e, sp, innerW, innerH);
    e.knobs = sp.knobs;
    if (e.page == 0 && st.collapsed.count(e.target.key()) == 0) {
      const auto it = st.view.find(e.target.key());
      if (e.knobs && (it == st.view.end() || it->second != 1)) st.byRoom.insert(e.target.key());
      else st.byRoom.erase(e.target.key());
    }
    sp.designW = e.designW;
    sp.designH = e.designH;
    sp.collapsed = st.collapsed.count(e.target.key()) > 0;
    sp.hosted = e.hostedBody();
    sp.isInstrument = e.isInstrument;
    if (e.hostedBody() && !sp.collapsed) {
      e.embed = hostedui::probeChainEmbed(a, e.target, probeBodyH, maxEmbedBodyW);
      if (e.embed.mode == devchain::HostedSlotMode::NativeEmbed && e.embed.logicalW > 0.0f && e.embed.logicalH > 0.0f) {
        sp.nativeEmbedded = true;
        sp.nativeW = e.embed.logicalW;
        sp.nativeH = e.embed.logicalH;
      }
    }
    specs.push_back(sp);
  }

  float& activeScroll = vertical ? st.scrollY : st.scrollX;
  const float viewExtent = vertical ? innerH : innerW;
  auto computeLayout = [&](float sc) -> devchain::RowLayout {
    return vertical ? devchain::computeVerticalStack(specs, innerW, sc, innerH, hasAddCard)
                    : devchain::computeRow(specs, innerH, sc, innerW, hasAddCard, sizeMode);
  };

  devchain::RowLayout row = computeLayout(activeScroll);
  const float totalExtent = vertical ? row.totalH : row.totalW;
  const float maxScroll = std::max(0.0f, totalExtent - viewExtent);
  {  // Next frame's bar: does the chain fit where there is none? (Measured with the bar's own room, or it would come and go.)
    // An installed plugin's interface sets its own size by the room it gets, so beside one the bar's room stays free.
    const float w = innerW + (bar && vertical ? sbTotal : 0.0f), h = innerH + (bar && !vertical ? sbTotal : 0.0f);
    float total = totalExtent;
    bool native = false;
    if (bar) {
      std::vector<devchain::DeviceSpec> free = specs;
      for (size_t i = 0; i < free.size(); ++i) arrange(entries[i], free[i], w, h);
      const devchain::RowLayout r = vertical ? devchain::computeVerticalStack(free, w, 0.0f, h, hasAddCard) : devchain::computeRow(free, h, 0.0f, w, hasAddCard, sizeMode);
      total = vertical ? r.totalH : r.totalW;
    }
    for (const devchain::DeviceSpec& sp : specs) native |= sp.nativeEmbedded;
    st.bar = native || total - (vertical ? h : w) > 0.5f;
  }

  // Apply pending scroll commands / auto-reveal before drawing so culling & native view detach
  // happen on the exact same frame with zero lag.
  const float prevScroll = activeScroll;
  if (st.hasDevScroll) {
    activeScroll = gl::clampSafe(st.devScrollX, 0.0f, maxScroll);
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
  // The keyboard focus came to a control: all of it into view, with the next card's edge, so Tab goes on to that card.
  if (const ImGuiID focused = a11ykeys::focusedItem(); focused != st.keyFocus) {
    ImVec2 mn, mx;
    ImGuiID in = 0;
    int part = 0;
    if (!focused) st.keyFocus = 0;
    else if (a11ykeys::focusedRect(&mn, &mx, &in, &part)) {
      st.keyFocus = focused;
      ImGuiWindow* fw = ImGui::FindWindowByID(in);
      if (fw && (fw == win || ImGui::IsWindowChildOf(fw, win, false, false))) {
        const float view0 = (vertical ? origin.y : origin.x) + pad;
        const float f0 = (vertical ? mn.y : mn.x) - view0, f1 = (vertical ? mx.y : mx.x) - view0;
        const float air = std::clamp((viewExtent - (f1 - f0)) * 0.5f, 0.0f, 48.0f);
        if (f1 + air > viewExtent && f1 - f0 <= viewExtent) activeScroll += f1 + air - viewExtent;
        else if (f0 - air < 0.0f) activeScroll += f0 - air;
        if (const size_t card = static_cast<size_t>(part - 1) / 2; part > 0 && part % 2 == 0 && card < entries.size()) {
          const float by = vertical ? prevScroll - gl::clampSafe(activeScroll, 0.0f, maxScroll) : 0.0f;
          st.followBody = entries[card].target.key(), st.followY0 = mn.y + by, st.followY1 = mx.y + by;
        }
      }
    }
  }
  activeScroll = gl::clampSafe(activeScroll, 0.0f, maxScroll);
  const float scrollPos = activeScroll;
  if (std::fabs(scrollPos - prevScroll) > 0.01f) {
    row = computeLayout(scrollPos);
  }

  st.drawnTargets.clear();
  for (const Entry& e : entries) st.drawnTargets.push_back(e.target);

  ChainStats stats;
  stats.frame = ImGui::GetFrameCount();
  stats.devices = static_cast<int>(entries.size());
  stats.panelH = row.cardH;
  stats.innerW = innerW;
  stats.innerH = innerH;
  stats.natural = natural;
  if (st.devBodyScrollIdx >= 0) {
    const int idx = std::exchange(st.devBodyScrollIdx, -1);
    if (idx < static_cast<int>(entries.size())) st.bodyScroll[entries[static_cast<size_t>(idx)].target.key()] = st.devBodyScrollY;
  }
  stats.scrollX = scrollPos;
  stats.orientation = row.orientation;
  stats.items.reserve(entries.size());

  const ImRect scrollClip = win->InnerClipRect;
  const bool byKeys = a11ykeys::controlFocus() && a11ykeys::focusedPane() == win->RootWindow->ID;

  if (vertical)
    for (size_t i = 0; i < entries.size(); ++i)
      if (!entries[i].isInstrument)
        st.stackLevel = std::max(st.stackLevel, drawHead(a, dl, entries[i], ImVec2(0, 0), ImVec2(row.boxes[i].w, devchain::kHeaderH), specs[i].collapsed, 0, true));
  for (size_t i = 0; i < entries.size(); ++i) {
    const Entry& e = entries[i];
    const devchain::DeviceBox& box = row.boxes[i];
    const bool collapsed = specs[i].collapsed;
    const ImVec2 p0(origin.x + pad + box.x - (vertical ? 0.0f : scrollPos),
                    origin.y + pad + box.y - (vertical ? scrollPos : 0.0f));

    DrawnInfo di;
    di.name = e.name;
    di.type = e.type;
    di.slot = e.target.slot;
    di.collapsed = collapsed;
    di.visible = box.visible;
    di.hosted = e.hostedBody();
    di.hostedMode = e.embed.mode;
    di.fallbackReason = e.embed.reason;
    di.embedW = e.embed.nativeW;
    di.embedH = e.embed.nativeH;
    di.scale = box.scale;
    di.x = vertical ? box.y : box.x;
    di.w = box.w;
    di.h = box.h;
    di.offY = box.offY;
    di.contentH = box.contentH;
    di.bodyH = box.bodyH;

    a11ykeys::part(static_cast<int>(i) * 2 + 1, true);  // (its body is the next part)
    if (collapsed) {
      // K-404 / K-142 CPU rule: collapsed devices immediately detach any native child view and
      // draw ONLY the slim strip/bar (zero editor/scope work).
      if (e.hosted && hostedui::isChainEmbedded(e.target)) hostedui::detachChainEmbed(e.target, "device collapsed");
      ++stats.skippedCollapsed;
      if (box.visible || byKeys) {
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
      if (byKeys) {  // its header's buttons are Tab stops all the same: the focus brings the card in
        ImGui::PushID(static_cast<int>(i));
        drawHead(a, dl, e, p0, ImVec2(p0.x + box.w, p0.y + box.h), false, e.isInstrument ? 0 : st.stackLevel);
        ImGui::PopID();
      }
    } else {
      di.drawn = true;
      ImGui::PushID(static_cast<int>(i));
      const devchain::HostedSlotMode rendered = drawExpandedCard(a, dl, e, box, p0, scrollClip, maxEmbedBodyW);
      ImGui::PopID();
      di.head = st.head;
      if (e.knobs) di.picW = planKnobs(a, e, vertical, box.w - 2.0f * devchain::kPadX, box.bodyH).picW;
      if (box.bodyScrolls && (!e.hostedBody() || rendered == devchain::HostedSlotMode::NativeEmbed)) {
        const auto it = st.bodyScroll.find(e.target.key());
        di.bodyScroll = it != st.bodyScroll.end() ? it->second : 0.0f;
      }
      if (e.hostedBody()) {
        ++stats.drawnHosted;
        di.hostedMode = rendered;
        const auto post = hostedui::probeChainEmbed(a, e.target, box.bodyH, maxEmbedBodyW);
        di.fallbackReason = post.reason;
        di.nativeAttached = post.attached;
        di.nativeShown = post.shown;
        if (post.nativeW > 0 && post.nativeH > 0) di.embedW = post.nativeW, di.embedH = post.nativeH;
        if (rendered == devchain::HostedSlotMode::NativeEmbed) ++stats.drawnNativeEmbeds;
        else if (rendered == devchain::HostedSlotMode::ShownInWindow) ++stats.drawnShownInWindow;
      } else {
        ++stats.drawnEditors;
      }
    }
    stats.items.push_back(std::move(di));
  }

  a11ykeys::part(static_cast<int>(entries.size()) * 2 + 1, true);
  if (hasAddCard) {
    if (vertical) {
      const bool addVis = byKeys || (row.addY + devchain::kVerticalAddCardH > scrollPos + 1.0f && row.addY < scrollPos + innerH - 1.0f);
      if (addVis) {
        ImGui::PushID("vaddcard");
        drawVerticalAddCard(a, dl, mt, freeSl, ImVec2(origin.x + pad, origin.y + pad + row.addY - scrollPos), row.totalW,
                            devchain::kVerticalAddCardH);
        ImGui::PopID();
      }
    } else {
      const bool addVis = byKeys || (innerW <= 0.0f) || (row.addX + devchain::kAddCardW > scrollPos + 1.0f && row.addX < scrollPos + innerW - 1.0f);
      if (addVis) {
        ImGui::PushID("addcard");
        drawAddCard(a, dl, mt, freeSl, ImVec2(origin.x + pad + row.addX - scrollPos, origin.y + pad), std::max(devchain::kAddCardW, innerW - row.addX), row.cardH);
        ImGui::PopID();
      }
    }
  }

  a11ykeys::part(0);

  // Keep child viewport extent cleanly bounded (scroll is owned by st.scrollX / st.scrollY).
  ImGui::SetCursorScreenPos(origin);
  ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y));
  ImGui::Dummy(ImVec2(childW, childH));

  // Mouse wheel scrolling: direct vertical wheel in Vertical Stack mode; horizontal / Shift+wheel in Horizontal Row mode.
  if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
    const ImGuiIO& io = ImGui::GetIO();
    if (vertical) {
      if (io.MouseWheel != 0.0f) activeScroll = gl::clampSafe(activeScroll - io.MouseWheel * 56.0f, 0.0f, maxScroll);
    } else {
      if (io.MouseWheelH != 0.0f) activeScroll = gl::clampSafe(activeScroll - io.MouseWheelH * 48.0f, 0.0f, maxScroll);
      else if (io.KeyShift && io.MouseWheel != 0.0f) activeScroll = gl::clampSafe(activeScroll - io.MouseWheel * 64.0f, 0.0f, maxScroll);
    }
  }

  ImGui::EndChild();

  // ---- Dedicated Gridline-styled 16 px scrollbar (bottom edge horizontal / right edge vertical) ----
  const ImVec2 bar0 = vertical ? ImVec2(bodyP0.x + childW, bodyP0.y) : ImVec2(bodyP0.x, bodyP0.y + childH);
  const ImVec2 bar1 = vertical ? ImVec2(bar0.x + sbTotal, bodyP0.y + childH) : ImVec2(bar0.x + childW, bar0.y + sbTotal);
  ImGui::SetCursorScreenPos(bar0);
  if (!bar) ImGui::SetCursorScreenPos(ImVec2(bodyP0.x, bodyP0.y));
  ImGui::InvisibleButton(vertical ? "##devchain_vscroll" : "##devchain_hscroll", bar ? ImVec2(bar1.x - bar0.x, bar1.y - bar0.y) : ImVec2(1, 1));
  const bool hovBar = ImGui::IsItemHovered();
  const ImVec2 mpos = ImGui::GetIO().MousePos;
  const float mouseAxis = vertical ? mpos.y : mpos.x;
  const float rail0 = (vertical ? bar0.y : bar0.x) + 8.0f;
  const float rail1 = std::max(rail0 + 1.0f, (vertical ? bar1.y : bar1.x) - 8.0f);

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
    if (wheel != 0.0f) activeScroll = gl::clampSafe(activeScroll - wheel * 64.0f, 0.0f, sb.maxScroll);
  }
  sb = devchain::computeScrollbar(rail0, rail1, viewExtent, totalExtent, activeScroll);
  activeScroll = sb.clampedScroll;
  ui::Hint(sb.scrollable ? (vertical ? i18n::tr("Drag to scroll the Device chain vertically (or mouse wheel)")
                                     : i18n::tr("Drag to scroll the Device chain horizontally (or Shift+wheel)"))
                         : i18n::tr("All devices fit in view"));

  ImDrawList* pdl = ImGui::GetWindowDrawList();
  if (sb.scrollable) {
    const float q0 = (vertical ? bar0.x : bar0.y) + 1.0f, q1 = q0 + 6.0f;
    const ImVec2 tp0 = vertical ? ImVec2(q0, sb.thumbX0) : ImVec2(sb.thumbX0, q0);
    const ImVec2 tp1 = vertical ? ImVec2(q1, sb.thumbX1) : ImVec2(sb.thumbX1, q1);
    pdl->AddRectFilled(tp0, tp1, st.sbDragging ? P.hot : hovBar ? P.textDim : theme::mix(P.surface600, P.textDim, 0.35f), 3.0f);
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
        "devchain frame %d: devices %d drawn %d hosted %d collapsed %d offscreen %d panelH %.0f scrollX %.0f native %d showninwin %d deepIdle %d sb %d maxScroll %.0f thumb %.0f..%.0f orient %c inner %.0fx%.0f size %s\n",
        cs.frame, cs.devices, cs.drawnEditors, cs.drawnHosted, cs.skippedCollapsed, cs.skippedOffscreen,
        static_cast<double>(cs.panelH), static_cast<double>(cs.scrollX), cs.drawnNativeEmbeds, cs.drawnShownInWindow,
        !hostedui::hasVisibleHostedEditor() ? 1 : 0, cs.scrollable ? 1 : 0, static_cast<double>(cs.maxScroll),
        static_cast<double>(cs.thumbX0), static_cast<double>(cs.thumbX1),
        cs.orientation == devchain::Orientation::Vertical ? 'V' : 'H', static_cast<double>(cs.innerW), static_cast<double>(cs.innerH),
        cs.natural ? "natural" : "fill");
    for (size_t i = 0; i < cs.items.size(); ++i) {
      const DrawnInfo& di = cs.items[i];
      if (di.hosted) {
        std::printf("  dev %zu \"%s\" type %s slot %d collapsed %d visible %d drawn %d scale %.3f rect %.0f %.0f %.0f mode %s reason %s attached %d embed %dx%d body %.0f offY %.0f content %.0f bodyScroll %.0f\n",
                    i, di.name.c_str(), di.type.c_str(), di.slot, di.collapsed ? 1 : 0, di.visible ? 1 : 0, di.drawn ? 1 : 0,
                    static_cast<double>(di.scale), static_cast<double>(di.x), static_cast<double>(di.w), static_cast<double>(di.h),
                    modeTag(di.hostedMode), reasonTag(di.fallbackReason), di.nativeAttached ? 1 : 0, di.embedW, di.embedH,
                    static_cast<double>(di.bodyH), static_cast<double>(di.offY), static_cast<double>(di.contentH), static_cast<double>(di.bodyScroll));
      } else {
        std::printf("  dev %zu \"%s\" type %s slot %d collapsed %d visible %d drawn %d scale %.3f rect %.0f %.0f %.0f body %.0f offY %.0f content %.0f bodyScroll %.0f\n",
                    i, di.name.c_str(), di.type.c_str(), di.slot, di.collapsed ? 1 : 0, di.visible ? 1 : 0, di.drawn ? 1 : 0,
                    static_cast<double>(di.scale), static_cast<double>(di.x), static_cast<double>(di.w), static_cast<double>(di.h),
                    static_cast<double>(di.bodyH), static_cast<double>(di.offY), static_cast<double>(di.contentH), static_cast<double>(di.bodyScroll));
      }
    }
    for (size_t i = 0; i < cs.items.size(); ++i)
      if (const DrawnInfo& di = cs.items[i]; di.drawn)
        std::printf("  card %zu slot %d presets %d remove %d picture %.0f\n", i, di.slot, di.head.presets ? 1 : 0, di.head.remove ? 1 : 0, static_cast<double>(di.picW));
    for (size_t i = 0; i < cs.items.size(); ++i) {
      const DrawnInfo& di = cs.items[i];
      if (!di.drawn || di.slot >= 0) continue;
      const HeadInfo& h = di.head;
      std::printf("  head %zu page %d form %s name %.1f room %.1f was %.1f switch %.0f %.0f %.0f %.0f\n", i, h.page, h.form, static_cast<double>(h.nameW),
                  static_cast<double>(h.nameRoom), static_cast<double>(h.nameWas), static_cast<double>(h.at0.x), static_cast<double>(h.at0.y), static_cast<double>(h.at1.x),
                  static_cast<double>(h.at1.y));
    }
    std::fflush(stdout);
  }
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
  if (op == "view" && args.size() > 2) {  // every built-in card: knobs | whole | auto (by the room)
    st.devView = args[2] == "knobs" ? 1 : args[2] == "whole" ? 2 : 0;
    if (st.devView == 0) st.view.clear();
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
  if (op == "natural" && args.size() > 2) {  // the "Natural size (100 %)" option of the active layout
    setNaturalSize(a, args[2] == "on" || args[2] == "1");
    return true;
  }
  if (op == "bodyscroll" && args.size() > 3) {  // scroll device <index>'s card body to <y>
    st.devBodyScrollIdx = std::atoi(args[2].c_str());
    st.devBodyScrollY = static_cast<float>(std::atof(args[3].c_str()));
    return true;
  }
  if (op == "page" && args.size() > 2) {  // K-568: the instrument's card to page <0 plugin | 1 misc | 2 envelope>
    if (!st.drawnTargets.empty() && st.drawnTargets[0].isChannel()) setPage(st.drawnTargets[0], std::clamp(std::atoi(args[2].c_str()), 0, 2));
    return true;
  }
  if (op == "atknob" && args.size() > 3) {
    // "chain atknob <device> <param> [dx dy]": the pointer to the centre of that device's control of
    // parameter <param> where it shows (its card's scale), plus logical px; prints the value.
    const int di = std::atoi(args[2].c_str()), k = std::atoi(args[3].c_str());
    if (di < 0 || di >= static_cast<int>(st.drawnTargets.size())) return true;
    const PluginTarget& t = st.drawnTargets[static_cast<size_t>(di)];
    const ParamId pid = t.isChannel() ? channelPluginParam(t.owner, k) : slotParam(t.owner, t.slot, k);
    const double v = getParam(a.doc.song(), pid).value_or(-1.0);
    pui::DevItem it;
    if (!pui::devItem(pid, it) || it.frame < ImGui::GetFrameCount() - 1) {  // (drawn this frame or the last)
      std::printf("chain atknob frame %d: device %d param %d not shown value %.6f\n", ImGui::GetFrameCount(), di, k, v);
    } else {
      const float dx = args.size() > 4 ? static_cast<float>(std::atof(args[4].c_str())) : 0.0f;
      const float dy = args.size() > 5 ? static_cast<float>(std::atof(args[5].c_str())) : 0.0f;
      const std::string zk = "dc_" + std::to_string(t.key());
      const ImVec2 c = edzoomui::toScreen(zk.c_str(), ImVec2((it.x0 + it.x1) * 0.5f, (it.y0 + it.y1) * 0.5f));
      const ImVec2 p = edzoomui::toScreen(zk.c_str(), ImVec2((it.x0 + it.x1) * 0.5f + dx, (it.y0 + it.y1) * 0.5f + dy));
      ImGui::GetIO().AddMousePosEvent(p.x, p.y);
      std::printf("chain atknob frame %d: device %d param %d at %.1f %.1f centre %.1f %.1f value %.6f\n", ImGui::GetFrameCount(), di, k,
                  static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(c.x), static_cast<double>(c.y), v);
    }
    std::fflush(stdout);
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
    if (sl >= 0 && sl < static_cast<int>(mt->slots.size())) a.doc.setSlotPlugin(mt->id, sl, "");
    return true;
  }
  if (op == "move" && args.size() > 3 && mt) {
    const int from = std::atoi(args[2].c_str()), to = std::atoi(args[3].c_str());
    if (from >= 0 && from < static_cast<int>(mt->slots.size()) && fxslots::validSlot(to) && from != to) {
      a.doc.moveSlot(mt->id, from, to);
      followMove(mt->id, from, to);
    }
    return true;
  }
  if (op == "bypass" && args.size() > 2 && mt) {
    const int sl = std::atoi(args[2].c_str());
    if (sl >= 0 && sl < static_cast<int>(mt->slots.size())) {
      const bool en = mt->slots[static_cast<size_t>(sl)].enabled;
      a.doc.setParam(slotEnableParam(mt->id, sl), en ? 0.0 : 1.0, false);
    }
    return true;
  }
  return false;
}

}  // namespace gl::devchainui
