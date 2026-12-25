#include "A11yGraphUi.h"  // K-475
#include "A11yKeys.h"  // K-475
#include "A11yTree.h"  // K-475 A8
#include "ButtonFace.h"
#include "ColourKeep.h"  // K-598
#include "OnOffPair.h"
#include "ToggleLog.h"
#include <cstdlib>
#include "HelpCard.h"
#include "BraidUi.h"
#include "GsfLive.h"
#include "GsfControls.h"
#include "../core/GsfTypes.h"
#include "core/GsfRegistry.h"
#include "Look.h"
#include "../core/I18n.h"
#include "HostedUi.h"
#include "MidiUi.h"
#include "PluginUI.h"
#include "HeaderPartsTable.h"
#include "NextDefault.h"
#include "../packs/Packs.h"  // K-484: stand-ins through the registry
#include "GraphPoint.h"
#include "GraphDev.h"
#include "../core/ClampSafe.h"
#include "../core/ParamText.h"
#include "../core/PluginBrand.h"
#include "../core/PluginStandIn.h"
#include "../core/Presets.h"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <complex>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <utility>
#include <vector>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/Json.h"
#include "../core/KnobMagnet.h"
#include "../core/TimeKnob.h"
#include "../core/Project.h"
#include "../packs/modulation/junction.h"
#include "../packs/modulation/modulation_ui.h"
#include "App.h"
#include "LfoUi.h"
#include "AutomationEditor.h"
#include "BrowserUi.h"
#include "CollabUi.h"
#include "EditorZoomUi.h"
#include "LayoutAudit.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "LayoutStyleUi.h"
#include "PlotLine.h"
#include "PluginSkin.h"
#include "Theme.h"
#include "TypeInMenu.h"
#include "UrlImportUi.h"
#include "Widgets.h"
#include "icons/Wordmark.h"
#include "../core/ClampSafe.h"
#include "../core/KeyCaps.h"

namespace gl {

using theme::pal;
namespace fs = std::filesystem;

bool drawCustomEditor(App& a, const PluginTarget& t, float width);  // PluginEditors.cpp

namespace {
// K-688: a Junction's devices as last read from its data, one copy of the data for all of them.
struct JunctionRead {
  struct Node {
    bool ok = false;
    PluginState st;
  };
  std::string data;
  bool fresh = false;
  std::map<uint32_t, Node> nodes;  // (a device stays at its address while the Junction is read again)
  // The open song's Junction at the last look (state(Document)): the same revision and place hold the same data.
  const Document* doc = nullptr;
  uint64_t rev = 0;
  const char* at = nullptr;
  size_t size = 0;
  const PluginState* node(uint32_t id) const {
    const auto it = nodes.find(id);
    return it != nodes.end() && it->second.ok ? &it->second.st : nullptr;
  }
};
// The Junction the device is in: nullptr once another plugin is in its place (one that takes over its data included).
const PluginState* junctionOfDevice(const PluginTarget& t, const Song& s) {
  const PluginState* host = PluginTarget{t.owner, t.slot}.state(s);
  return host && (host->type == "gl.patcher" || host->type == "gl.patcherfx") ? host : nullptr;
}
JunctionRead& junctionRead(const PluginTarget& t) {
  static std::map<uint64_t, JunctionRead> cache;
  return cache[PluginTarget{t.owner, t.slot}.key()];
}
void readJunction(JunctionRead& j, const PluginState& host) {
  j.data = host.data, j.fresh = true, j.doc = nullptr;
  for (auto& [id, n] : j.nodes) n.ok = false;
  packs::modulation::JGraph g = packs::modulation::junctionOf(host);
  for (packs::modulation::JNode& n : g.nodes) {
    JunctionRead::Node& to = j.nodes[n.id];
    to.st = std::move(n.plugin), to.ok = true;
  }
  ++junctionReads().parsed;
}
}  // namespace

JunctionReads& junctionReads() {
  static JunctionReads r;
  return r;
}

const PluginState* PluginTarget::state(const Document& d) const {
  if (!node || noteFx >= 0) return state(d.song());
  const PluginState* host = junctionOfDevice(*this, d.song());
  if (!host) return nullptr;
  JunctionRead& j = junctionRead(*this);
  if (j.doc != &d || j.rev != d.revision() || j.at != host->data.data() || j.size != host->data.size()) {
    state(d.song());
    j.doc = &d, j.rev = d.revision(), j.at = host->data.data(), j.size = host->data.size();
  }
  return j.node(node);
}

const PluginState* PluginTarget::state(const Song& s) const {
  if (noteFx >= 0) {  // round 22: a note processor of a channel
    const Channel* c = s.channel(owner);
    return c && static_cast<size_t>(noteFx) < c->noteFx.size() ? &c->noteFx[static_cast<size_t>(noteFx)] : nullptr;
  }
  if (node) {  // K-7: a module in a Junction (read from the Junction's data while that changes)
    const PluginState* host = junctionOfDevice(*this, s);
    if (!host) return nullptr;
    JunctionRead& j = junctionRead(*this);
    if (!j.fresh || j.data != host->data) readJunction(j, *host);
    ++junctionReads().compared;
    return j.node(node);
  }
  if (isChannel()) {
    const Channel* c = s.channel(owner);
    return c ? &c->plugin : nullptr;
  }
  const MixerTrack* m = s.mixerTrack(owner);
  if (!m || slot >= static_cast<int>(m->slots.size())) return nullptr;
  const PluginState& st = m->slots[static_cast<size_t>(slot)].plugin;
  return st.empty() ? nullptr : &st;
}

const PluginInfo* PluginTarget::info(const Song& s) const {
  const PluginState* st = state(s);
  return st ? findPlugin(st->type) : nullptr;
}

const PluginInfo* PluginTarget::info(const Document& d) const {
  const PluginState* st = state(d);
  return st ? findPlugin(st->type) : nullptr;
}

const ScopeTap* PluginTarget::tap(App& a) const {
  if (isChannel()) {
    auto rt = a.builder.channelRuntime(owner);
    return rt ? &rt->tap : nullptr;
  }
  auto rt = a.builder.effectRuntime(owner, slot);
  return rt ? &rt->tap : nullptr;
}

const ScopeTap* PluginTarget::inputTap(App& a) const {
  if (isChannel()) return nullptr;
  auto rt = a.builder.effectRuntime(owner, slot);
  return rt ? &rt->inTap : nullptr;
}

void setPluginState(App& a, const PluginTarget& t, const PluginState& st0, const std::string& label, uint64_t mergeKey) {
  if (t.node) {  // K-7: into the Junction's data
    const PluginTarget host{t.owner, t.slot};
    const PluginState* cur = host.state(a.doc);
    if (!cur) return;
    PluginState ns = *cur;
    if (packs::modulation::junctionSetNodeState(ns, t.node, st0)) setPluginState(a, host, ns, label, mergeKey);
    return;
  }
  if (t.noteFx >= 0) {  // round 22: a note processor (its own undo step and collab edit)
    a.doc.setNoteFxState(t.owner, t.noteFx, st0, label, mergeKey);
    return;
  }
  PluginState st = st0;
  if (const PluginState* cur = t.state(a.doc); cur && st.original.empty() && !cur->original.empty() && cur->type == st.type)
    st.original = cur->original;  // a stand-in stays one (PluginStandIn.h)
  if (t.isChannel())
    a.doc.editChannel(t.owner, label, [&](Channel& c) { c.plugin = st; }, mergeKey);
  else
    a.doc.editMixerTrack(t.owner, label, [&](MixerTrack& m) {
      if (t.slot >= 0 && static_cast<size_t>(t.slot) < m.slots.size()) m.slots[static_cast<size_t>(t.slot)].plugin = st;  // K-525: lists shorten
    }, mergeKey);
}

void keepStandIn(App& a, const PluginTarget& t) {
  const PluginState* cur = t.state(a.doc);
  if (!cur || cur->original.empty()) return;
  const std::string label = std::string("Replace with ") + (findPlugin(cur->type) ? findPlugin(cur->type)->name : cur->type);
  if (t.isChannel())
    a.doc.editChannel(t.owner, label, [&](Channel& c) { c.plugin.original.clear(); });
  else
    a.doc.editMixerTrack(t.owner, label, [&](MixerTrack& m) {
      if (t.slot >= 0 && static_cast<size_t>(t.slot) < m.slots.size()) m.slots[static_cast<size_t>(t.slot)].plugin.original.clear();
    });
}

void drawStandInNote(App& a, const PluginTarget& t, float width) {
  const PluginState* cur = t.state(a.doc);
  if (!cur || cur->original.empty()) return;
  const auto& P = pal();
  const PluginState st = *cur;
  const std::string what = packs::standInDescribe(st);  // K-484: through the registry
  const PluginInfo* info = findPlugin(st.type);
  const std::string keep = std::string(i18n::tr("Replace with")) + " " + (info ? info->name : st.type);
  ImGui::PushID("standin");
  ImGui::AlignTextToFramePadding();
  ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textDim));
  ImGui::TextUnformatted(what.c_str());
  ImGui::PopStyleColor();
  if (ImGui::IsItemHovered()) {
    standin::Original o;
    packs::standInOriginal(st.original, o);
    std::string tip = i18n::tr("The plugin and its own settings are kept unchanged: the project opens with it again once it is installed.");
    // Plasma's note names no other product: older saves can hold the source's own wording
    const bool neutral = st.type == "gl.plasma";
    const auto words = [neutral](std::string t) {
      if (!neutral) return t;
      static const std::pair<const char*, const char*> kSwap[] = {
          {"Serum 1 preset (.fxp)", "Imported preset (.fxp)"}, {"Serum 2 preset", "Imported preset (newer format)"},
          {"Serum preset", "Imported preset"}, {"Serum 2 (", "Imported preset, newer format ("}, {"Serum (", "Imported preset, older format ("},
          {"Serum 1 ", "older-format "}, {"Serum 2 ", ""}, {"Serum", "the imported preset"}};
      for (const auto& [from, to] : kSwap)
        for (size_t at = t.find(from); at != std::string::npos; at = t.find(from, at + std::strlen(to))) t.replace(at, std::strlen(from), to);
      return t;
    };
    if (!o.format.empty()) tip += std::string("\n\n") + i18n::tr("Read from") + ": " + words(o.format);
    if (!o.notes.empty()) {
      tip += std::string("\n\n") + i18n::tr("Approximated") + ":";
      for (const auto& n : o.notes) tip += "\n  - " + words(n);
    }
    ImGui::SetTooltip("%s", tip.c_str());
  }
  const float bw = ImGui::CalcTextSize(keep.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
  ImGui::SameLine(std::max(ImGui::GetCursorPosX(), width - bw - 4));
  if (ImGui::SmallButton(keep.c_str())) keepStandIn(a, t);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("%s", i18n::tr("Keep the built-in plugin for good: the missing plugin and its saved settings are removed from the project"));
  ImGui::PopID();
}

// ------------------------------------------------------------------ presets

namespace {

// Presets on disk (core/Presets.h): "<config>/presets/<type>/<folders…>/<name>.json".
std::string presetsRoot(App& a) { return presetRoot(a.configDir()); }

// Listing is cached per type and refreshed whenever a preset menu opens.
const std::vector<PresetEntry>& cachedPresets(App& a, const std::string& type, bool refresh) {
  static std::map<std::string, std::vector<PresetEntry>> cache;
  auto it = cache.find(type);
  if (refresh || it == cache.end()) it = cache.insert_or_assign(type, listPresets(presetsRoot(a), type)).first;
  return it->second;
}

bool saveUserPreset(App& a, const PluginState& st, const std::string& name) {
  bool ok = savePreset(presetsRoot(a), st, name);
  cachedPresets(a, st.type, true);
  return ok;
}

// Folder tree of presets for nested menus.
struct PresetNode {
  std::map<std::string, PresetNode> kids;
  std::vector<int> items;  // indices into the combined list
};

struct HeaderState {
  std::string type;      // J-213: the plugin type the rest belongs to
  std::string presetName;
  int presetIndex = -1;  // index into factory + user list
  PluginState spare;     // A/B compare
  bool onB = false;
  int devPick = -1;      // dev: list entry to load on the next draw
  uint64_t sig = 0;      // the state it was last drawn with (stateSig)
};
std::map<uint64_t, HeaderState> headers;
// A replaced plugin's header, kept per target and plugin type: undoing the replace brings back the
// exact state it had, and with it the preset it showed.
std::map<std::pair<uint64_t, std::string>, HeaderState> parked;

// A fingerprint of a plugin state (its type, parameters and data).
uint64_t stateSig(const PluginState& st) {
  uint64_t h = 1469598103934665603ull;
  auto mix = [&h](const void* p, size_t n) {
    const auto* b = static_cast<const unsigned char*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  };
  mix(st.type.data(), st.type.size());
  if (!st.params.empty()) mix(st.params.data(), st.params.size() * sizeof(float));
  // (a large blob, as a hosted plugin's chunk: its size and both ends, so a frame stays cheap)
  auto mixText = [&mix](const std::string& x) {
    const size_t n = x.size();
    mix(&n, sizeof n);
    if (n <= 4096) mix(x.data(), n);
    else {
      mix(x.data(), 1024);
      mix(x.data() + n - 1024, 1024);
    }
  };
  mixText(st.data);
  mixText(st.ins);
  return h;
}

void park(uint64_t key, const HeaderState& h) {
  if (h.type.empty() || (h.presetName.empty() && !h.onB)) return;  // nothing worth bringing back
  parked[{key, h.type}] = h;
}

// J-213: the target's header state for plugin `type`; a replaced plugin (another
// type in the same channel or slot, by any path, undo included) starts over,
// unless the state is exactly the one a replaced header was showing (an undo).
HeaderState& headerFor(const PluginTarget& t, const std::string& type, const PluginState* st = nullptr) {
  HeaderState& h = headers[t.key()];
  if (h.type != type) {
    park(t.key(), h);
    const int pick = h.devPick;
    h = HeaderState{};
    h.type = type;
    h.devPick = pick;
  }
  if (st && h.presetName.empty() && !h.onB) {
    auto it = parked.find({t.key(), type});
    if (it != parked.end() && it->second.sig == stateSig(*st)) {
      const int pick = h.devPick;
      h = it->second;
      h.devPick = pick;
      parked.erase(it);
    }
  }
  return h;
}

}  // namespace

namespace pui {
void compareStore(App& a, const PluginTarget& t) {
  if (const PluginState* st = t.state(a.doc)) headerFor(t, st->type).spare = livePluginState(a, t);  // (K-562)
}
void compareFlip(App& a, const PluginTarget& t) {
  const PluginState* st = t.state(a.doc);
  if (!st) return;
  HeaderState& h = headerFor(t, st->type);
  if (h.spare.type != st->type) h.spare = *st;
  PluginState cur = livePluginState(a, t);
  setPluginState(a, t, h.spare, "compare A/B");
  h.spare = cur;
  h.onB = !h.onB;
}
void compareSetSpare(App& a, const PluginTarget& t, const PluginState& other) {
  const PluginState* st = t.state(a.doc);
  if (!st) return;
  HeaderState& h = headerFor(t, st->type);
  h.spare = other;
  h.onB = false;
}
bool compareOnB(const PluginTarget& t) {
  auto it = headers.find(t.key());
  return it != headers.end() && it->second.onB;
}
void presetLoaded(const PluginTarget& t, const std::string& type, const std::string& name, int index) {
  HeaderState& h = headerFor(t, type);
  h.presetName = name;
  h.presetIndex = index;
}
std::string devHeaderPreset(const PluginTarget& t, std::string* type, bool* onB, int* index) {
  auto it = headers.find(t.key());
  if (index) *index = it != headers.end() ? it->second.presetIndex : -1;
  if (type) *type = it != headers.end() ? it->second.type : std::string();
  if (onB) *onB = it != headers.end() && it->second.onB;
  return it == headers.end() || it->second.presetName.empty() ? std::string("Default") : it->second.presetName;
}
void pluginReplaced(const PluginTarget& t) {
  if (auto it = headers.find(t.key()); it != headers.end()) {
    park(t.key(), it->second);
    headers.erase(it);
  }
}
void devPickPreset(const PluginTarget& t, int index) { headers[t.key()].devPick = index; }
bool devSavePreset(App& a, const PluginTarget& t, const std::string& name) { return saveUserPreset(a, livePluginState(a, t), name); }
DevHeaderMix& devHeaderMix() {
  static DevHeaderMix m;
  return m;
}
}  // namespace pui

namespace pui {
uint32_t brandRole(BrandFamily f) {
  switch (f) {
    case BrandFamily::Synth: return theme::role::kStamp;
    case BrandFamily::Sample: return theme::role::kSlice;
    case BrandFamily::Space: return theme::role::kGraph;
    case BrandFamily::Dynamics: return theme::role::kMenu;
    case BrandFamily::Voice: return theme::role::kSnap;
    case BrandFamily::Structure: return theme::role::kPlay;
    case BrandFamily::None: break;
  }
  return 0;
}

}  // namespace pui

// ---- B2 header parts registry, pages, layout records --------------------------------------------------
namespace {
std::map<std::string, pui::HeaderPartsFn>& partsRegistry() {
  static auto* m = new std::map<std::string, pui::HeaderPartsFn>;  // (filled by static objects: never destroyed)
  return *m;
}
struct PartsCache {
  int frame = -1;
  bool has = false;
  pui::HeaderParts parts;
};
std::map<uint64_t, PartsCache> gPartsCache;
std::map<uint64_t, int> gPages;
std::map<uint64_t, pui::HeaderLayout> gLayouts;
std::map<uint64_t, float> gHeaderH;  // per target: the header's height this frame
int gHeaderHFrame = -1;
int gBodyDepth = 0;         // inside drawPluginBody
float gBandCrop = 0;        // design px the next editor canvas leaves out at its top
// Band editors: whether the band carries controls of its own at its right (learned from the band helpers).
std::map<std::string, float> gBandRight;

// The B2 metrics (logical px; the interface scale applies on top).
constexpr float kCtl = 22.0f;       // every control's height
constexpr float kRowH = 30.0f;      // the header row
constexpr float kStripH = 36.0f;    // the strip under it
constexpr float kSep = 17.0f;       // between groups: 8, a 1 px separator, 8
constexpr float kSepH = 16.0f;      // the separator's height
constexpr float kBoxMax = 170.0f, kBoxMin = 96.0f;
constexpr float kCompareW = 26 + 2 + 26 + 2 + 22;
constexpr float kMixW = 23;          // the mix knob (radius 11, plus its ring's edge)
constexpr float kMarkH = 24.0f;      // the wordmark's height

}  // namespace

namespace pui {
HeaderPartsReg::HeaderPartsReg(const char* type, HeaderPartsFn fn) { partsRegistry()[type] = fn; }

const HeaderParts* headerParts(App& a, const PluginTarget& t) {
  const PluginState* st = t.state(a.doc);
  if (!st) return nullptr;
  const auto it = partsRegistry().find(st->type);
  const HeaderPartsFn fn = it != partsRegistry().end() ? it->second : packs::builtinHeaderParts(st->type);
  if (!fn) return nullptr;
  PartsCache& c = gPartsCache[t.key()];
  if (c.frame != ImGui::GetFrameCount()) {
    c.frame = ImGui::GetFrameCount();
    c.parts = fn(a, t);
    c.has = true;
  }
  return c.has ? &c.parts : nullptr;
}

int& editorPage(const PluginTarget& t) { return gPages[t.key()]; }

bool pageTabs(App& a, const char* id, const std::string& type, const std::vector<const char*>& labels, int& idx,
              const std::vector<const char*>& hints, const std::function<bool(int)>& dot, float maxW) {
  (void)a;
  const auto& P = pal();
  constexpr float h = 26.0f, fpt = 13.0f;
  float pad = 12.0f, gap = 8.0f;
  const ImU32 m = icons::wordmark::markColour(type);
  const ImU32 family = m ? theme::lit(m) : P.hot;
  bool changed = false;
  ImGui::PushID(id);
  ImGui::PushFont(nullptr, fpt);
  if (maxW > 0) {  // too wide: closer, then one list
    auto total = [&](float pd, float gp) {
      float w = 0;
      for (const char* l : labels) w += std::ceil(ui::TextSizeExact(i18n::tr(l)).x + pd * 2) + gp;
      return w - gp;
    };
    if (total(pad, gap) > maxW) pad = 6.0f, gap = 2.0f;
    if (total(pad, gap) > maxW && !labels.empty()) {
      const int n = static_cast<int>(labels.size());
      idx = gl::clampSafe(idx, 0, n - 1);
      ImGui::SetNextItemWidth(std::min(maxW, 180.0f));
      if (ui::FitBeginCombo("##pagelist", i18n::tr(labels[static_cast<size_t>(idx)]))) {
        for (int i = 0; i < n; ++i) {
          std::string item = i18n::tr(labels[static_cast<size_t>(i)]);
          if (dot && dot(i)) item += "  \xe2\x80\xa2";
          if (ImGui::Selectable((item + "##" + std::to_string(i)).c_str(), idx == i) && idx != i) idx = i, changed = true;
        }
        ImGui::EndCombo();
      }
      ImGui::PopFont();
      ImGui::PopID();
      return changed;
    }
  }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 at = ImGui::GetCursorScreenPos();
  const int nTabs = static_cast<int>(labels.size());
  // K-633: one track, the tabs touching in it, the chosen one the tinted face (no bar), as the editors' own page tabs.
  // The row stays as wide as it was with gaps: each joint is shared by its two tabs.
  auto lead = [&](int i) { return i == 0 ? 0.0f : gap * 0.5f; };
  auto tail = [&](int i) { return i + 1 == nTabs ? 0.0f : gap * 0.5f; };
  float trackW = 0;
  for (int i = 0; i < nTabs; ++i) trackW += std::ceil(ui::TextSizeExact(i18n::tr(labels[static_cast<size_t>(i)])).x + pad * 2) + lead(i) + tail(i);
  if (nTabs > 0) ui::face::track(dl, at, ImVec2(at.x + trackW, at.y + h), 4.0f);
  for (int i = 0; i < nTabs; ++i) {
    const char* lbl = i18n::tr(labels[static_cast<size_t>(i)]);
    const float tw = ui::TextSizeExact(lbl).x, bw = std::ceil(tw + pad * 2) + lead(i) + tail(i);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(at);
    if (ImGui::InvisibleButton(lbl, ImVec2(bw, h)) && idx != i) idx = i, changed = true;
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Tab, ""), a11ytree::states(idx == i ? a11y::state::Selected : 0);  // K-475 A8b
    gsf::live::autoItem(id, {}, "#option:" + std::to_string(i));  // K-482 H1: the header's page tabs page[#option:k] ("Op 1", "Effects + EQ" are no interface texts)
    const bool hov = ImGui::IsItemHovered(), on = idx == i;
    if (hov && static_cast<size_t>(i) < hints.size() && hints[static_cast<size_t>(i)]) ui::Hint(hints[static_cast<size_t>(i)]);
    const ImVec2 f0(at.x + (i == 0 ? 2.0f : 1.0f), at.y + 2.0f), f1(at.x + bw - (i + 1 == nTabs ? 2.0f : 1.0f), at.y + h - 2.0f);
    const theme::FaceLook look = ui::face::segment(dl, f0, f1, 3.0f, on, hov, ImGui::IsItemActive(), false, family, "pui::pageTabs");
    const float ty = theme::textTop(ImGui::GetFont(), fpt, at.y, h);
    dl->AddText(ImVec2(std::round(at.x + (bw - tw) * 0.5f), ty), look.text, lbl);
    if (dot && dot(i)) dl->AddCircleFilled(ImVec2(at.x + bw - 6, at.y + 7), 2.5f, family, 10);
    ImGui::PopID();
    at.x += bw;
  }
  ImGui::PopFont();
  ImGui::PopID();
  return changed;
}

float choiceSwitchWidth(const PluginInfo& info, int param, const char* caption) {
  if (param < 0 || param >= static_cast<int>(info.params.size())) return 0;
  const ParamDesc& d = info.params[static_cast<size_t>(param)];
  const float pad = ImGui::GetStyle().FramePadding.x;
  float seg = 0;
  for (const auto& c : d.choices) seg = std::max(seg, ImGui::CalcTextSize(i18n::tr(c.c_str())).x + pad * 2);
  const float cap = caption && *caption ? ImGui::CalcTextSize(i18n::tr(caption)).x + 8 : 0.0f;
  if (d.choices.size() > 3) return std::ceil(cap + std::min(180.0f, seg + 24));  // a list: one box
  return std::ceil(cap + seg * static_cast<float>(d.choices.size()) + 4);
}

void choiceSwitch(App& a, const PluginTarget& t, int param, const char* caption, const char* hint) {
  const PluginInfo* info = t.info(a.doc);
  if (!info || param < 0 || param >= static_cast<int>(info->params.size())) return;
  const ParamDesc& d = info->params[static_cast<size_t>(param)];
  const ImVec2 at = ImGui::GetCursorScreenPos();
  float x = at.x;
  if (caption && *caption) {
    const char* c = i18n::tr(caption);
    ImGui::GetWindowDrawList()->AddText(ImVec2(x, theme::textTop(ImGui::GetFont(), ImGui::GetFontSize(), at.y, kCtl)), pal().textDim, c);
    x += ImGui::CalcTextSize(c).x + 8;
  }
  std::vector<const char*> labels;
  for (const auto& c : d.choices) labels.push_back(c.c_str());
  const double v = paramValue(a, t, param);
  int idx = gl::clampSafe(static_cast<int>(std::lround(v)), 0, std::max(0, static_cast<int>(labels.size()) - 1));
  ImGui::PushID(param);
  if (labels.size() > 3) {  // a list: one box (as the preset box), centred on the row like it
    float seg = 0;
    for (const char* l : labels) seg = std::max(seg, ImGui::CalcTextSize(i18n::tr(l)).x + ImGui::GetStyle().FramePadding.x * 2);
    ImGui::SetCursorScreenPos(ImVec2(x, std::round(at.y + (kCtl - ImGui::GetFrameHeight()) * 0.5f)));
    if (ui::BeginCombo("##hsw", labels.empty() ? "" : i18n::tr(labels[static_cast<size_t>(idx)]), std::min(180.0f, seg + 24))) {
      for (int i = 0; i < static_cast<int>(labels.size()); ++i)
        if (ImGui::Selectable(i18n::tr(labels[static_cast<size_t>(i)]), i == idx) && i != idx) setParamValue(a, t, param, i);
      ImGui::EndCombo();
    }
  } else {
    ImGui::SetCursorScreenPos(ImVec2(x, at.y));
    nameNextSegmented(t.pid(param));  // GSF: …/params/x[#option:k], not hsw[#option:k]
    if (ui::SetNextSegmentedJoined(), ui::Segmented("##hsw", labels.data(), static_cast<int>(labels.size()), &idx, 0, kCtl)) setParamValue(a, t, param, idx);
  }
  ImGui::PopID();
  const ImVec2 r0(x, at.y), r1 = ImGui::GetItemRectMax();
  if (hint && ImGui::IsMouseHoveringRect(at, ImVec2(r1.x, at.y + kCtl))) ui::Hint(hint);
  paramContextMenu(a, t.pid(param), r0, ImVec2(r1.x, at.y + kCtl));
  // (dev points: a segmented switch is found at its first segment, as dusk::segSwitch's, so a test's click there
  // picks another value than the default; the context menu above still covers the whole switch)
  if (labels.size() > 1 && labels.size() <= 3)
    devItemHere(t.pid(param), r0, ImVec2(r0.x + (r1.x - r0.x) / static_cast<float>(labels.size()), at.y + kCtl));
}

float headerHeight(const PluginTarget& t) {
  if (gHeaderHFrame != ImGui::GetFrameCount()) return 0;
  const auto it = gHeaderH.find(t.key());
  return it == gHeaderH.end() ? 0.0f : it->second;
}

const HeaderLayout* headerLayout(const PluginTarget& t) {
  const auto it = gLayouts.find(t.key());
  return it == gLayouts.end() ? nullptr : &it->second;
}

const HeaderLayout* latestHeader() {
  const HeaderLayout* best = nullptr;
  for (const auto& [key, L] : gLayouts)
    if (!best || L.frame > best->frame) best = &L;
  return best;
}

void devPrintHeaderLayouts(int frame) {
  for (const auto& [key, L] : gLayouts) {
    if (L.frame < frame - 1) continue;
    std::printf("hdrlayout frame %d: key %llu type %s fold %d strip %d row %.1f-%.1f strip %.1f items", frame, static_cast<unsigned long long>(key),
                L.type.c_str(), L.fold, L.strip ? 1 : 0, static_cast<double>(L.rowY0), static_cast<double>(L.rowY1), static_cast<double>(L.stripY1));
    for (const auto& [name, r] : L.items)
      std::printf(" %s %.1f,%.1f-%.1f,%.1f", name.c_str(), static_cast<double>(r.x), static_cast<double>(r.y), static_cast<double>(r.z),
                  static_cast<double>(r.w));
    std::printf("\n");
  }
  std::fflush(stdout);
}

bool headerDrawn(const PluginTarget& t) {
  const auto it = gLayouts.find(t.key());
  return it != gLayouts.end() && it->second.frame == ImGui::GetFrameCount();
}

bool headerShowsSwitches(const PluginTarget& t) {
  const auto it = gLayouts.find(t.key());
  return it == gLayouts.end() || it->second.frame != ImGui::GetFrameCount() || it->second.switchesShown;
}

bool hostShowsName() { return gBodyDepth > 0; }

float takeBandCrop() { return std::exchange(gBandCrop, 0.0f); }

void noteBand(const char* type, float rightSlotW) {
  if (type) gBandRight[type] = rightSlotW;
}
}  // namespace pui

float pluginHeaderWidth(App& a, const PluginInfo& info) {
  // The B2 row at its narrowest before A / B / copy fold away: menu, wordmark, the preset group with its
  // box at 96 px, the compare group.
  float mark = pui::wordmarkSize(info.type, kMarkH).x;
  if (mark <= 0) {
    ImGui::PushFont(a.fontBold, 15.0f);
    mark = ImGui::CalcTextSize(info.name.c_str()).x;
    ImGui::PopFont();
  }
  return std::ceil(kCtl + 8 + mark + kSep + 22 + 2 + kBoxMin + 2 + 22 + 2 + 22 + kSep + kCompareW);
}

bool pluginHeaderTwoRows(App&) { return false; }

// The header's preset list: the factory presets (`factory` of them), then the preset library.
static std::vector<std::string> headerPresetNames(App& a, const PluginInfo& info, size_t& factory) {
  std::vector<std::string> names;
  for (const auto& p : info.presets) names.push_back(p.name);
  factory = names.size();
  for (const auto& e : cachedPresets(a, info.type, false)) names.push_back(e.folder.empty() ? e.name : e.folder + "/" + e.name);
  return names;
}

// Loads entry `idx` of that list, as the header's preset arrows and menu do (one undo step).
static bool applyHeaderPreset(App& a, const PluginTarget& t, HeaderState& h, int idx) {
  const Song& s = a.doc.song();
  const PluginState* st = t.state(s);
  const PluginInfo* info = t.info(s);
  if (!st || !info) return false;
  size_t factoryCount = 0;
  const std::vector<std::string> names = headerPresetNames(a, *info, factoryCount);
  const auto& lib = cachedPresets(a, info->type, false);
  if (idx < 0 || idx >= static_cast<int>(names.size())) return false;
  if (static_cast<size_t>(idx) < factoryCount && isHostedType(info->type)) {  // hosted: the plugin's own programs
    if (!selectHostedProgram(a, t, idx)) return false;
    h.presetIndex = idx;
    h.presetName = names[static_cast<size_t>(idx)];
    return true;
  }
  PluginState ns;
  if (static_cast<size_t>(idx) < factoryCount) {
    ns = presetStateKeepingData(*info, static_cast<size_t>(idx), st->data);  // factory presets keep the loaded sample
  } else {
    if (!loadPreset(lib[static_cast<size_t>(idx) - factoryCount].file, info->type, ns)) return false;
    ns.data = loadedPresetData(*info, ns.data, st->data);  // presets without their own data keep the current one
  }
  keepViewState(*info, *st, ns);  // K-535 A10: the editor's view stays as it is
  setPluginState(a, t, ns, "load preset");
  h.presetIndex = idx;
  h.presetName = static_cast<size_t>(idx) < factoryCount ? names[static_cast<size_t>(idx)] : lib[static_cast<size_t>(idx) - factoryCount].name;
  return true;
}

std::string stepPluginPreset(App& a, const PluginTarget& t, int by) {
  const Song& s = a.doc.song();
  const PluginState* st = t.state(s);
  const PluginInfo* info = t.info(s);
  if (!st || !info || by == 0) return {};
  HeaderState& h = headerFor(t, st->type, st);
  size_t factoryCount = 0;
  const int n = static_cast<int>(headerPresetNames(a, *info, factoryCount).size());
  if (n == 0) return {};
  // As the header's arrows: previous from the first (or none) wraps to the last, next wraps to the first.
  const int idx = by < 0 ? (h.presetIndex <= 0 ? n - 1 : h.presetIndex - 1) : (h.presetIndex + 1 >= n ? 0 : h.presetIndex + 1);
  if (!applyHeaderPreset(a, t, h, idx)) return {};
  return h.presetName.empty() ? std::string("Default") : h.presetName;
}

// The target whose header showed its name this frame (drawPluginHeader runs before the editor body).
namespace {
uint64_t gNamedKey = 0;
int gNamedFrame = -1;
void headerNamed(const PluginTarget& t) {
  gNamedKey = t.key();
  gNamedFrame = ImGui::GetFrameCount();
}
}  // namespace
bool headerShowedName(const PluginTarget& t) { return gNamedFrame == ImGui::GetFrameCount() && gNamedKey == t.key(); }

void drawPluginHeader(App& a, const PluginTarget& t, bool rule) {
  PluginHeaderOptions o;
  o.rule = rule;
  drawPluginHeader(a, t, o);
}

// B2 for a plugin this computer does not have (a missing third-party plugin, a built-in plugin this
// version does not offer): menu | its name and format ... window items. No presets or compare (its
// settings are kept untouched until it is there again).
static void drawPlaceholderHeader(App& a, const PluginTarget& t, const PluginState& st, const PluginHeaderOptions& o) {
  const auto& P = pal();
  std::string name, fmt;
#ifndef GRIDLINE_PLUGIN_SHELL  // K-484: a single-plugin file hosts no other plugins
  if (isHostedType(st.type)) hostedHeaderName(st, name, fmt);
  else
#endif
    name = st.type;
  ImGui::PushID(static_cast<int>(t.key()));
  const float rowTop = ImGui::GetCursorScreenPos().y, x0 = ImGui::GetCursorScreenPos().x;
  const float right = x0 + std::max(120.0f, o.width > 0 ? o.width : ImGui::GetContentRegionAvail().x);
  const float cy = std::round(rowTop + kRowH * 0.5f);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  pui::HeaderLayout& L = gLayouts[t.key()];
  L = pui::HeaderLayout{};
  L.type = st.type;
  L.frame = ImGui::GetFrameCount();
  L.rowY0 = rowTop, L.rowY1 = rowTop + kRowH;
  auto rec = [&](const char* nm) {
    L.items.emplace_back(nm, ImVec4(ImGui::GetItemRectMin().x, ImGui::GetItemRectMin().y, ImGui::GetItemRectMax().x, ImGui::GetItemRectMax().y));
  };
  float x = x0;
  if (o.menu) {
    ImGui::SetCursorScreenPos(ImVec2(x, cy - kCtl * 0.5f));
    if (ui::IconButton("##hdrmenu", ui::Icon::Menu, ImGui::IsPopupOpen("##hdrmenupop"), kCtl, o.menuHint, theme::rgb(theme::role::kMenu),
                       theme::rgb(theme::role::kMenu, 0.85f)))
      ImGui::OpenPopup("##hdrmenupop");
    rec("menu");
    // the menu drops from under its button (it opened at the pointer, over the header and its wordmark)
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 2), ImGuiCond_Appearing);
    if (ImGui::BeginPopup("##hdrmenupop")) {
      o.menu();
      if (o.pageCount > 0 && o.page) {
        ImGui::Separator();
        for (int i = 0; i < o.pageCount; ++i)
          if (ImGui::MenuItem(i18n::tr(o.pages[i]), nullptr, *o.page == i)) *o.page = i;
      }
      ImGui::EndPopup();
    }
    x += kCtl + 8;
  }
  float pagesW = 0, seg = 0;
  if (o.pageCount > 0) {
    const float pad = ImGui::GetStyle().FramePadding.x;
    for (int i = 0; i < o.pageCount; ++i) seg = std::max(seg, std::ceil(ImGui::CalcTextSize(i18n::tr(o.pages[i])).x + pad * 2 + 4));
    pagesW = seg * static_cast<float>(o.pageCount) + 4;
  }
  ImGui::PushFont(a.fontBold, 15.0f);
  const float nw = ImGui::CalcTextSize(name.c_str()).x;
  ImGui::PopFont();
  const float room = std::max(24.0f, right - pagesW - 12 - x);
  ImGui::SetCursorScreenPos(ImVec2(x, cy - kMarkH * 0.5f));
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton((name + "##wordmark").c_str(), ImVec2(std::min(room, std::ceil(nw + (fmt.empty() ? 0.0f : 40.0f))), kMarkH));
  ui::Hint(name);
  rec("wordmark");
  gsf::live::item("header/name");  // K-482 H1: the plugin's name in its window header
  dl->PushClipRect(p, ImVec2(p.x + room, p.y + kMarkH), true);
  ImGui::PushFont(a.fontBold, 15.0f);
  dl->AddText(ImVec2(p.x, theme::textTop(ImGui::GetFont(), 15.0f, p.y, kMarkH)), P.text, name.c_str());
  ImGui::PopFont();
  if (!fmt.empty()) {
    ImGui::PushFont(nullptr, theme::kFontCaption);
    dl->AddText(ImVec2(p.x + nw + 6, theme::textTop(ImGui::GetFont(), theme::kFontCaption, p.y, kMarkH)), P.textDim, fmt.c_str());
    ImGui::PopFont();
  }
  dl->PopClipRect();
  headerNamed(t);
  if (o.pageCount > 0 && o.page) {
    ImGui::SetCursorScreenPos(ImVec2(right - pagesW, cy - kCtl * 0.5f));
    int pg = gl::clampSafe(*o.page, 0, o.pageCount - 1);
    if (ui::SetNextSegmentedJoined(), ui::Segmented("##winpages", o.pages, o.pageCount, &pg, seg, kCtl, o.pageHints)) *o.page = pg;
    rec("pages");
  }
  ImGui::PopID();
  const float y = rowTop + kRowH;
  ImGui::SetCursorScreenPos(ImVec2(x0, y));
  if (o.rule) {
    dl->AddLine(ImVec2(x0, std::round(y) + 0.5f), ImVec2(right, std::round(y) + 0.5f), P.line);
    ImGui::Dummy(ImVec2(0, 6));
  }
  if (gHeaderHFrame != ImGui::GetFrameCount()) gHeaderH.clear(), gHeaderHFrame = ImGui::GetFrameCount();
  gHeaderH[t.key()] = ImGui::GetCursorScreenPos().y - rowTop;
}

void drawPluginHeader(App& a, const PluginTarget& t, const PluginHeaderOptions& o) {
  const Song& s = a.doc.song();
  const PluginState* st = t.state(s);
  const PluginInfo* info = t.info(s);
  if (!st || st->type.empty()) return;
  if (!info) {
    drawPlaceholderHeader(a, t, *st, o);
    return;
  }
  const auto& P = pal();
  HeaderState& h = headerFor(t, st->type, st);
  h.sig = stateSig(*st);
  const pui::HeaderParts* parts = pui::headerParts(a, t);
  ImGui::PushID(static_cast<int>(t.key()));

  // Combined preset list: factory, then the preset library (your presets at
  // the top level, then folders such as "FL Studio/<plugin>/...").
  size_t factoryCount = 0;
  const std::vector<std::string> names = headerPresetNames(a, *info, factoryCount);
  const auto& lib = cachedPresets(a, info->type, false);
  auto apply = [&](int idx) { applyHeaderPreset(a, t, h, idx); };
  if (h.devPick >= 0) apply(std::exchange(h.devPick, -1));

  const bool ownPresets = parts && parts->presetGroup;  // Plasma: its own sound picker in the preset slot
  int drewMark = 0, drewPicker = 0;  // K-164: what this header drew, for GL_HEADER_REPORT
  const MixerTrack* fxOwner = t.isChannel() || t.noteFx >= 0 ? nullptr : s.mixerTrack(t.owner);
  const bool fxItems = o.effectItems && fxOwner && t.node == 0 && t.slot >= 0 && static_cast<size_t>(t.slot) < fxOwner->slots.size();
  const bool hosted = isHostedType(info->type);

  // ---- widths (logical px) ----
  const float frameH = ImGui::GetFrameHeight();
  const float rowTop = ImGui::GetCursorScreenPos().y, x0 = ImGui::GetCursorScreenPos().x;
  float avail = std::max(120.0f, o.width > 0 ? o.width : ImGui::GetContentRegionAvail().x);
  float right = std::floor(x0 + avail);  // (whole px: the right-aligned items never cross the edge by rounding)
  const float menuW = o.menu ? kCtl : 0.0f;
  const bool hasMark = !hosted && pui::wordmarkSize(info->type, kMarkH).x > 0;
  float markFull = hasMark ? pui::wordmarkSize(info->type, kMarkH).x : 0.0f, markIcon = hasMark ? kMarkH : 0.0f;
  std::string hostedName, fmt;
#ifndef GRIDLINE_PLUGIN_SHELL
  if (hosted) hostedHeaderName(*st, hostedName, fmt);
#endif
  const std::string& shownName = hosted ? hostedName : info->name;
  float nameW = 0;
  if (!hasMark) {  // a hosted plugin: its name as plain text, then its format
    ImGui::PushFont(a.fontBold, 15.0f);
    nameW = ImGui::CalcTextSize(shownName.c_str()).x;
    ImGui::PopFont();
    markFull = nameW;
    if (!fmt.empty()) {
      ImGui::PushFont(nullptr, theme::kFontCaption);
      markFull += 6 + ImGui::CalcTextSize(fmt.c_str()).x;
      ImGui::PopFont();
    }
    markFull = std::ceil(markFull);
    markIcon = std::min(markFull, 96.0f);  // (the name cut short: a hosted plugin has no icon)
  }
  const float swW = parts && parts->switches ? std::ceil(parts->switchesW) : 0.0f;
  const bool hasPages = parts && !parts->pages.empty() && o.stripTabs;
  // K-543 (user 12-17): the editor's page tabs are on the row too (one segmented control, 22 px), or one page list
  // when they do not fit; there is no strip under the header.
  float tabsFull = 0;
  if (hasPages) {
    float seg = 0;  // (ui::Segmented: every segment the widest label's width)
    for (const char* l : parts->pages) seg = std::max(seg, ImGui::CalcTextSize(i18n::tr(l)).x + ImGui::GetStyle().FramePadding.x * 2);
    tabsFull = std::ceil(seg * static_cast<float>(parts->pages.size()) + 4);
  }
  const float tabsList = hasPages ? std::min(tabsFull, 150.0f) : 0.0f;
  const float onW = std::ceil(ImGui::CalcTextSize("Bypassed").x + ImGui::GetStyle().FramePadding.x * 2);  // (a width only: the word is not drawn)
  float pageSeg = 0;
  if (o.pageCount > 0) {
    const float pad = ImGui::GetStyle().FramePadding.x;
    for (int i = 0; i < o.pageCount; ++i) pageSeg = std::max(pageSeg, std::ceil(ImGui::CalcTextSize(i18n::tr(o.pages[i])).x + pad * 2 + 4));
  }
  const float pagesW = o.pageCount > 0 ? pageSeg * static_cast<float>(o.pageCount) + 4 : 0.0f;
  float winW = pagesW + (o.windowItems ? o.windowItemsW + (pagesW > 0 ? 6 : 0) : 0.0f);
  if (fxItems) winW += (winW > 0 ? 6 : 0) + onW + 6 + kMixW;
  auto presetGroupW = [&](float bx) { return ownPresets ? parts->presetW : 22 + 2 + bx + 2 + 22 + 2 + 22; };
  bool tabsRow = true;  // false: the page list in place of the tabs
  auto need = [&](float bx, bool swOn, bool abOn, bool full) {
    float w = (menuW > 0 ? menuW + 8 : 0) + (full ? markFull : markIcon) + kSep + presetGroupW(bx);
    if (abOn) w += kSep + kCompareW;
    if (hasPages) w += kSep + (tabsRow ? tabsFull : tabsList);
    w += 12 + 1;  // the least flexible space (+1: controls that round up by a pixel never reach the edge)
    if (swOn && swW > 0) w += swW;
    if (winW > 0) w += (swOn && swW > 0 ? kSep : 0) + winW;
    return w;
  };
  // ---- the fold steps (B2), one at a time until the row fits ----
  float box = kBoxMax;
  bool swRow = true, abRow = true, fullMark = true;
  int fold = 0;
  bool widened = false;  // (the row needs more than the window gives: it asks for 2 px of room more)
  auto boxFor = [&](bool swOn, bool abOn, bool full) { return std::clamp(std::floor(kBoxMax - (need(kBoxMax, swOn, abOn, full) - avail)), kBoxMin, kBoxMax); };
  // K-543: one row always. The fold order: the preset box narrows (1), A / B / copy go into the menu (3), the wordmark
  // shows its icon (4), the page tabs become one page list (5), and last the plugin's switches go into the menu (2);
  // nothing ever wraps onto a second line. (The numbers keep their old meaning for the tests.)
  if (need(kBoxMax, true, abRow, true) > avail) {
    fold = 1;
    box = boxFor(true, abRow, true);
    if (need(box, true, abRow, true) > avail && abRow) fold = 3, abRow = false, box = boxFor(true, false, true);
    if (need(box, true, abRow, true) > avail) fold = 4, fullMark = false, box = boxFor(true, abRow, false);
    if (need(box, true, abRow, fullMark) > avail && hasPages && tabsRow) fold = 5, tabsRow = false, box = boxFor(true, abRow, fullMark);
    if (need(box, true, abRow, fullMark) > avail && swW > 0) {
      // the switches leave the row (into the editor's body, or the menu): the row folds again without them, from the
      // start, so A / B, the wordmark and the tabs come back where there is room for them now
      swRow = false, abRow = true, fullMark = true, tabsRow = true, fold = 2;
      box = boxFor(false, true, true);
      if (need(box, false, abRow, true) > avail) abRow = false, box = boxFor(false, false, true);
      if (need(box, false, abRow, true) > avail) fullMark = false, box = boxFor(false, abRow, false);
      if (need(box, false, abRow, fullMark) > avail && hasPages) tabsRow = false, box = boxFor(false, abRow, fullMark);
    }
    // The menu, the preset group and the window items never fold: a window narrower than they need is
    // widened to them (the row takes that width; the window holds its rows' width from the next frame).
    if (const float least = std::ceil(need(box, swRow, abRow, false)); least > avail) avail = least, right = std::floor(x0 + avail), widened = true;
  }
  const bool strip = false;  // K-543: never a second row

  pui::HeaderLayout& L = gLayouts[t.key()];
  L = pui::HeaderLayout{};
  L.type = info->type;
  L.fold = fold;
  L.strip = strip;
  L.switchesShown = swRow || swW <= 0;
  L.frame = ImGui::GetFrameCount();
  L.rowY0 = rowTop;
  L.rowY1 = rowTop + kRowH;
  auto rec = [&](const char* name) {
    const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
    L.items.emplace_back(name, ImVec4(r0.x, r0.y, r1.x, r1.y));
  };
  const float cy = std::round(rowTop + kRowH * 0.5f);
  auto place = [&](float px, float itemH) { ImGui::SetCursorScreenPos(ImVec2(std::round(px), std::round(cy - itemH * 0.5f))); };
  ImDrawList* dl = ImGui::GetWindowDrawList();
  auto separator = [&](float px) {  // the 1 px line in the middle of a 17 px gap
    const float sx = std::round(px + 8) + 0.5f;
    dl->AddLine(ImVec2(sx, cy - kSepH * 0.5f), ImVec2(sx, cy + kSepH * 0.5f), P.surface600, 1.0f);
  };
  float x = x0;

  // ---- menu ----
  if (o.menu) {
    place(x, kCtl);
    const bool open = ImGui::IsPopupOpen("##hdrmenupop");
    if (ui::IconButton("##hdrmenu", ui::Icon::Menu, open, kCtl, o.menuHint, theme::rgb(theme::role::kMenu), theme::rgb(theme::role::kMenu, 0.85f)))
      ImGui::OpenPopup("##hdrmenupop");
    rec("menu");
    // the menu drops from under its button (it opened at the pointer, over the header and its wordmark)
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 2), ImGuiCond_Appearing);
    if (ImGui::BeginPopup("##hdrmenupop")) {
      o.menu();
      if (!abRow) {  // B2 fold step 3: compare lives here
        ImGui::Separator();
        if (ImGui::MenuItem(h.onB ? i18n::tr("Compare: switch to A") : i18n::tr("Compare: switch to B"))) pui::compareFlip(a, t);
        if (ImGui::MenuItem(i18n::tr("Compare: copy to the other side"))) h.spare = livePluginState(a, t);
      }
      if (o.pageCount > 0 && o.page) {  // the window's page switch, from the menu too
        ImGui::Separator();
        for (int i = 0; i < o.pageCount; ++i)
          if (ImGui::MenuItem(i18n::tr(o.pages[i]), nullptr, *o.page == i)) *o.page = i;
      }
      if (parts && parts->menuItems) parts->menuItems(a, t);
      if (swW > 0 && !swRow && !parts->bodyFallback) {  // K-543, last fold step: the plugin's own switches, here rather than on a second row
        ImGui::Separator();
        ImGui::PushID("##hdrswmenu");
        ImGui::BeginGroup();
        parts->switches(a, t);
        ImGui::EndGroup();
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
    x += menuW + 8;
  }

  // ---- wordmark (hosted: the name and its format) ----
  {
    ++drewMark;
    const float mw = fullMark ? markFull : markIcon;
    place(x, kMarkH);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const std::string name = hosted ? shownName : pluginDisplayName(info->type);
    ImGui::InvisibleButton((name + "##wordmark").c_str(), ImVec2(std::max(1.0f, mw), kMarkH));  // the name stays the item's label
    if (ImGui::IsItemHovered()) {
      const std::string tag = hosted ? std::string() : pluginTagline(info->type);
      ui::Hint(tag.empty() ? name : name + "  \xC2\xB7  " + tag);  // the one-line description, on hover
    }
    rec("wordmark");
    gsf::live::item("header/name");  // K-482 H1
    if (hasMark) {
      if (!fullMark) dl->PushClipRect(p, ImVec2(p.x + markIcon, p.y + kMarkH), true);
      pui::wordmarkAt(dl, info->type, p, kMarkH);
      if (!fullMark) dl->PopClipRect();
    } else {
      dl->PushClipRect(p, ImVec2(p.x + mw, p.y + kMarkH), true);
      ImGui::PushFont(a.fontBold, 15.0f);
      dl->AddText(ImVec2(p.x, theme::textTop(ImGui::GetFont(), 15.0f, p.y, kMarkH)), P.text, shownName.c_str());
      ImGui::PopFont();
      if (!fmt.empty()) {
        ImGui::PushFont(nullptr, theme::kFontCaption);
        dl->AddText(ImVec2(p.x + nameW + 6, theme::textTop(ImGui::GetFont(), theme::kFontCaption, p.y, kMarkH)), P.textDim, fmt.c_str());
        ImGui::PopFont();
      }
      dl->PopClipRect();
    }
    headerNamed(t);  // the header showed the plugin's name (headerShowedName)
    x += mw;
  }

  // ---- preset group ----
  separator(x);
  x += kSep;
  if (ownPresets) {
    place(x, kCtl);
    ImGui::BeginGroup();
    parts->presetGroup(a, t);
    ImGui::EndGroup();
    rec("presets");
    ++drewPicker;
    x += parts->presetW;
  } else {
    place(x, kCtl);
    if (ui::IconButton("prev", ui::Icon::Left, false, kCtl, "Previous preset") && !names.empty())
      apply(h.presetIndex <= 0 ? static_cast<int>(names.size()) - 1 : h.presetIndex - 1);
    rec("prev");
    x += kCtl + 2;
    std::string label = h.presetName.empty() ? "Default" : h.presetName;
    place(x, frameH);
    ++drewPicker;
    if (ui::BeginCombo("##preset", label.c_str(), box)) {
      static char search[96] = "";
      if (ImGui::IsWindowAppearing()) {
        cachedPresets(a, info->type, true);  // pick up presets saved or imported meanwhile
        search[0] = 0;
        ImGui::SetKeyboardFocusHere();
      }
      // As wide as the list, and the list at least as wide as the hint needs with the field's margin on both sides (a
      // narrow header's box cut it); ImGui opens a list that would pass the window's edge to the left.
      const char* hint = i18n::tr("Search presets");
      const float hintW = std::ceil(ImGui::CalcTextSize(hint).x + ImGui::GetStyle().FramePadding.x * 2), room = ImGui::GetContentRegionAvail().x - 1;
      ImGui::SetNextItemWidth(std::max(hintW, room));
      ImGui::InputTextWithHint("##psearch", hint, search, sizeof search);
      std::string q = search;
      for (char& ch : q) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
      auto selectable = [&](int i, const std::string& text) {
        if (ImGui::Selectable((text + "##p" + std::to_string(i)).c_str(), i == h.presetIndex)) apply(i);
      };
      if (!q.empty()) {  // flat, filtered
        int shown = 0;
        for (size_t i = 0; i < names.size() && shown < 400; ++i) {
          std::string l = names[i];
          for (char& ch : l) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
          if (l.find(q) == std::string::npos) continue;
          selectable(static_cast<int>(i), names[i]);
          ++shown;
        }
        if (!shown) ImGui::TextDisabled("%s", i18n::tr("No presets match"));
      } else {
        if (ImGui::Selectable(i18n::tr("Default"), h.presetName.empty())) {
          PluginState ns = defaultPluginState(info->type);
          ns.data = st->data;
          setPluginState(a, t, ns, "reset plugin");
          h.presetIndex = -1;
          h.presetName.clear();
        }
        if (factoryCount) ImGui::SeparatorText(i18n::tr("Factory"));
        for (size_t i = 0; i < factoryCount; ++i) selectable(static_cast<int>(i), names[i]);
        PresetNode root;
        for (size_t k = 0; k < lib.size(); ++k) {
          PresetNode* n = &root;
          std::string f = lib[k].folder;
          size_t st0 = 0;
          while (!f.empty() && st0 <= f.size()) {
            size_t e = f.find('/', st0);
            n = &n->kids[f.substr(st0, e == std::string::npos ? std::string::npos : e - st0)];
            if (e == std::string::npos) break;
            st0 = e + 1;
          }
          n->items.push_back(static_cast<int>(factoryCount + k));
        }
        if (!root.items.empty() || !root.kids.empty()) ImGui::SeparatorText(i18n::tr("Library"));
        std::function<void(const PresetNode&)> tree = [&](const PresetNode& n) {
          for (const auto& [nm, kid] : n.kids)
            if (ImGui::BeginMenu(nm.c_str())) {
              tree(kid);
              ImGui::EndMenu();
            }
          for (int i : n.items) selectable(i, lib[static_cast<size_t>(i) - factoryCount].name);
        };
        tree(root);
      }
      ImGui::EndCombo();
    }
    ui::Hint("Factory sounds, your saved presets and imported libraries (type to search)");
    rec("preset");
    x += box + 2;
    place(x, kCtl);
    if (ui::IconButton("next", ui::Icon::Right, false, kCtl, "Next preset") && !names.empty())
      apply(h.presetIndex + 1 >= static_cast<int>(names.size()) ? 0 : h.presetIndex + 1);
    rec("next");
    x += kCtl + 2;
    place(x, kCtl);
    if (ui::IconButton("save", ui::Icon::Save, false, kCtl, "Save as a user preset")) ImGui::OpenPopup("##savepreset");
    ui::hangFromItem("##savepreset");  // (it opened at the pointer, over the A | B row)
    rec("save");
    x += kCtl;
  }
  if (ImGui::BeginPopup("##savepreset")) {
    static char buf[96];
    if (ImGui::IsWindowAppearing()) {
      std::snprintf(buf, sizeof buf, "%s", h.presetName.empty() ? "My preset" : h.presetName.c_str());
      ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(200);
    if (ImGui::InputText("##pn", buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue) && buf[0]) {
      std::string n = buf;
      for (char& c : n)
        if (c == '/' || c == '\\' || c == ':') c = '-';
      if (saveUserPreset(a, livePluginState(a, t), n)) {
        h.presetName = n;
        a.notify("Saved preset " + n);
      } else {
        a.notify("Could not save preset", true);
      }
      ImGui::CloseCurrentPopup();
    }
    ImGui::TextDisabled("%s", i18n::tr("Enter to save"));
    ImGui::EndPopup();
  }
  if (static const bool rep = std::getenv("GL_HEADER_REPORT") != nullptr; rep) {  // K-164: tests check one header only
    static std::string last;
    if (last != info->type) last = info->type, std::fprintf(stderr, "PLUGIN_HEADER %s wordmark %d picker %d\n", info->type.c_str(), drewMark, drewPicker);
  }

  // ---- compare group ----
  if (h.spare.type != st->type) h.spare = *st;
  if (abRow) {
    separator(x);
    x += kSep;
    // K-542 (user 12-22): the two states are one joined switch: a dark track, the state in use softly tinted
    const ImVec2 t0(std::round(x), std::round(cy - kCtl * 0.5f)), t1(t0.x + 54, t0.y + kCtl);
    ui::face::track(dl, t0, t1, 4.0f);
    for (int i = 0; i < 2; ++i) {
      const char* const nm = i ? "B" : "A";
      const bool on = h.onB == (i == 1);
      ImVec2 c0, c1, f0, f1;
      ui::face::segmentRect(t0, t1, 2, i, 0.0f, &c0, &c1);
      ui::face::segmentRect(t0, t1, 2, i, 2.0f, &f0, &f1, 2.0f);
      ImGui::SetCursorScreenPos(c0);
      const bool hit = ImGui::InvisibleButton(nm, ImVec2(c1.x - c0.x, c1.y - c0.y));
      gsf::live::autoItem(nm);
      gsf::live::typeLast(gsf::types::kButtonPush);
      if (on) a11ytree::states(a11y::state::Pressed);
      const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive(), focus = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
      const char* const hint = i ? "Compare: state B" : "Compare: state A";
      ui::Hint(hint);
      ui::Tooltip(hint);
      rec(nm);
      const theme::FaceLook l = ui::face::segment(dl, f0, f1, 3.0f, on, hov, held, false, 0, "header compare");
      const ImVec2 ts = ImGui::CalcTextSize(nm);
      if (layoutui::styled()) theme::centreText(dl, ImGui::GetFont(), ImGui::GetFontSize(), f0, f1, l.text, nm);
      else dl->AddText(ImVec2(std::round((f0.x + f1.x - ts.x) * 0.5f), std::round((f0.y + f1.y - ts.y) * 0.5f)), l.text, nm);  // on the row's baseline, as ui::Segmented
      if (focus) ui::face::focusRing(dl, f0, f1, 3.0f);
      if (hit && !on) {
        PluginState cur = livePluginState(a, t);
        setPluginState(a, t, h.spare, "compare A/B");
        h.spare = cur;
        h.onB = i == 1;
        break;  // (st is the other state now)
      }
    }
    x += 56;
    place(x, kCtl);
    if (ui::IconButton("copyab", ui::Icon::Clone, false, kCtl, "Copy the current state to the other compare slot")) h.spare = livePluginState(a, t);
    rec("copy");
    x += kCtl;
  }
  if (hasPages) {  // K-543: the page tabs on the row (one segmented control), or the page list
    separator(x);
    x += kSep;
    int& pg = pui::editorPage(t);
    const int n = static_cast<int>(parts->pages.size());
    pg = gl::clampSafe(pg, 0, n - 1);
    if (tabsRow) {
      place(x, kCtl);
      std::vector<const char*> tl;
      for (const char* l : parts->pages) tl.push_back(i18n::tr(l));
      int cur = pg;
      if (ui::SetNextSegmentedJoined(), ui::Segmented("##hdrpages", tl.data(), n, &cur, 0.0f, kCtl, parts->pageHints.empty() ? nullptr : parts->pageHints.data()) && cur != pg) pg = cur;
      x += tabsFull;
    } else {
      place(x, frameH);
      ImGui::SetNextItemWidth(tabsList);
      if (ui::FitBeginCombo("##hdrpagelist", i18n::tr(parts->pages[static_cast<size_t>(pg)]))) {
        for (int i = 0; i < n; ++i) {
          std::string item = i18n::tr(parts->pages[static_cast<size_t>(i)]);
          if (parts->pageDot && parts->pageDot(a, t, i)) item += "  \xe2\x80\xa2";
          if (ImGui::Selectable((item + "##" + std::to_string(i)).c_str(), pg == i)) pg = i;
        }
        ImGui::EndCombo();
      }
      x += tabsList;
    }
    rec("tabs");
  }

  // ---- right end: the window items, then the plugin's own switches before them ----
  float rx = right;
  if (winW > 0) {
    float wx = right - winW;
    if (o.pageCount > 0 && o.page) {
      place(wx, kCtl);
      int pg = gl::clampSafe(*o.page, 0, o.pageCount - 1);
      if (ui::SetNextSegmentedJoined(), ui::Segmented("##winpages", o.pages, o.pageCount, &pg, pageSeg, kCtl, o.pageHints)) *o.page = pg;
      rec("pages");
      wx += pagesW + 6;
    }
    if (o.windowItems) {
      place(wx, kCtl);
      ImGui::BeginGroup();
      o.windowItems(kCtl);
      ImGui::EndGroup();
      rec("window");
      wx += o.windowItemsW + 6;
    }
    if (fxItems) {
      const bool en = fxOwner->slots[static_cast<size_t>(t.slot)].enabled;
      auto toggle = [&] {
        const int k = t.slot;
        a.doc.editMixerTrack(t.owner, en ? "bypass effect" : "enable effect",
                             [k](MixerTrack& mt) { mt.slots[static_cast<size_t>(k)].enabled = !mt.slots[static_cast<size_t>(k)].enabled; });
      };
      {  // K-542 (user 12-22): the shared [Off | On] pair in the old button's width
        const ImVec2 q0(std::round(wx), std::round(cy - kCtl * 0.5f)), q1(std::round(wx + onW), q0.y + kCtl);
        ui::OnOffStyle os;
        os.accent = P.led;
        os.fontPx = ImGui::GetFontSize();
        ImGui::PushID("hdron");
        ImGui::BeginGroup();
        const int pick = ui::onOffPair(dl, q0, q1, en, ui::onOffName("Effect"), os, [&](int i) {
          gsf::live::autoItem(i ? "On" : "Off");
          gsf::live::typeLast(gsf::types::kButtonToggle);
          ui::Hint("Turns this effect on or off (off bypasses it)");
          ui::Tooltip("Turns this effect on or off (off bypasses it)");
        }, "header on/off");
        ImGui::EndGroup();
        ImGui::PopID();
        if (pick >= 0 && (pick == 1) != en) toggle();
      }
      rec("on");
      // K-216: the mix knob on the row's centre line, flush with the window's right edge, never above the
      // row (where the window's top edge would cut its ring)
      place(right - kMixW, kCtl);
      ui::ParamKnob("mix", slotMixParam(t.owner, t.slot), 11.0f);
      rec("mix");
      pui::devHeaderMix() = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), right, ImGui::GetFrameCount()};
    }
    rx = right - winW;
  }
  if (swW > 0 && swRow) {
    if (winW > 0) {
      separator(rx - kSep);
      rx -= kSep;
    }
    place(rx - swW, kCtl);
    ImGui::PushID("##hdrsw");
    ImGui::BeginGroup();
    parts->switches(a, t);
    ImGui::EndGroup();
    ImGui::PopID();
    rec("switches");
  }
  browserui::pluginWindowDropTarget(a, t);  // presets / samples from the browser (J-16)
  float y = rowTop + kRowH;

  // ---- the strip: page tabs left, the switches that did not fit the row right ----
  if (strip) {
    const float sy = y;
    if (hasPages) {
      ImGui::SetCursorScreenPos(ImVec2(x0, std::round(sy + (kStripH - 26.0f) * 0.5f)));
      int& pg = pui::editorPage(t);
      pg = gl::clampSafe(pg, 0, static_cast<int>(parts->pages.size()) - 1);
      std::function<bool(int)> dot;
      if (parts->pageDot) dot = [&](int k) { return parts->pageDot(a, t, k); };
      const float tabsMax = avail - (swW > 0 && !swRow ? swW + kSep : 0.0f);  // (left of the strip's switches)
      ImGui::BeginGroup();  // (the record spans every tab)
      pui::pageTabs(a, "##hdrpages", info->type, parts->pages, pg, parts->pageHints, dot, tabsMax);
      ImGui::EndGroup();
      rec("tabs");
    }
    if (swW > 0 && !swRow) {
      ImGui::SetCursorScreenPos(ImVec2(std::round(right - swW), std::round(sy + (kStripH - kCtl) * 0.5f)));
      ImGui::PushID("##hdrsw");
      ImGui::BeginGroup();
      parts->switches(a, t);
      ImGui::EndGroup();
      ImGui::PopID();
      rec("switches");
    }
    y += kStripH;
    L.stripY1 = y;
  }
  ImGui::PopID();
  if (widened) {
    ImGui::SetCursorScreenPos(ImVec2(right, rowTop));
    ImGui::Dummy(ImVec2(2, 1));
  }
  ImGui::SetCursorScreenPos(ImVec2(x0, y));
  ImGui::Dummy(ImVec2(0, 0));
  ImGui::SetCursorScreenPos(ImVec2(x0, y));
  if (o.rule) {
    dl->AddLine(ImVec2(x0, std::round(y) + 0.5f), ImVec2(right, std::round(y) + 0.5f), P.line);
    ImGui::Dummy(ImVec2(0, 6));
  }
  if (gHeaderHFrame != ImGui::GetFrameCount()) gHeaderH.clear(), gHeaderHFrame = ImGui::GetFrameCount();
  gHeaderH[t.key()] = ImGui::GetCursorScreenPos().y - rowTop;
  if (static const bool chk = std::getenv("GL_HEADER_CHECK") != nullptr; chk) {  // tests: the B2 rules, once per type and width
    static std::map<std::string, int> seen;
    const int key = static_cast<int>(avail) * 8 + fold;
    if (auto it = seen.find(info->type); it == seen.end() || it->second != key) {
      seen[info->type] = key;
      const std::string err = pui::checkHeaderLayout(L, x0, right);
      std::fprintf(stderr, "B2CHECK %s width %d fold %d strip %d %s\n", info->type.c_str(), static_cast<int>(avail), fold, strip ? 1 : 0,
                   err.empty() ? "ok" : ("FAIL " + err).c_str());
    }
  }
}

namespace pui {
std::string checkHeaderLayout(const HeaderLayout& L, float left, float right) {
  auto rank = [](const std::string& n) {
    if (n == "menu") return 0;
    if (n == "wordmark") return 1;
    if (n == "prev" || n == "preset" || n == "next" || n == "save" || n == "presets" || n == "fold") return 2;
    if (n == "A" || n == "B" || n == "copy") return 3;
    if (n == "tabs") return 3;  // K-543: the page tabs on the row, after the compare group
    if (n == "switches") return 4;
    return 5;  // the window items: pages, window, on, mix
  };
  using Item = std::pair<std::string, ImVec4>;
  int marks = 0;
  const float cy = (L.rowY0 + L.rowY1) * 0.5f;
  std::vector<const Item*> row, strip;
  for (const Item& it : L.items) {
    if (it.first == "wordmark") ++marks;
    const ImVec4& r = it.second;
    if (r.x < left - 0.5f || r.z > right + 0.5f) return it.first + " clipped";
    if (r.y >= L.rowY1 - 0.5f) {
      strip.push_back(&it);
      continue;
    }
    if (std::fabs((r.y + r.w) * 0.5f - cy) > 1.5f) return it.first + " off the centre line";
    row.push_back(&it);
  }
  if (marks != 1) return "wordmark drawn " + std::to_string(marks) + " times";
  std::sort(row.begin(), row.end(), [](const Item* p, const Item* q) { return p->second.x < q->second.x; });
  for (size_t i = 1; i < row.size(); ++i) {
    if (row[i]->second.x < row[i - 1]->second.z - 0.5f) return row[i - 1]->first + " overlaps " + row[i]->first;
    if (rank(row[i]->first) < rank(row[i - 1]->first)) return row[i]->first + " after " + row[i - 1]->first;
  }
  for (size_t i = 0; i < strip.size(); ++i)
    for (size_t j = i + 1; j < strip.size(); ++j) {
      const ImVec4 &p = strip[i]->second, &q = strip[j]->second;
      if (p.x < q.z - 0.5f && q.x < p.z - 0.5f && p.y < q.w - 0.5f && q.y < p.w - 0.5f) return strip[i]->first + " overlaps " + strip[j]->first;
    }
  return {};
}
}  // namespace pui

// --------------------------------------------------------------- building blocks

namespace pui {

namespace {
// K-475 A8c: the open sections (UI thread): each one's title and child window, named at endSection
std::vector<std::pair<std::string, ImGuiID>> gSections;
}

void beginSection(const char* title, float width, float height) {
  const auto& P = pal();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.surface800));
  ImGui::PushStyleColor(ImGuiCol_Border, theme::vec(theme::mix(P.surface800, P.text, 0.07f)));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 7);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 8));
  ImGui::BeginChild(title, ImVec2(width, height),
                    ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders | (height <= 0 ? ImGuiChildFlags_AutoResizeY : 0),
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  gSections.emplace_back(title, ImGui::GetCurrentWindow()->ID);
  audit::frame(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowSize().x, ImGui::GetWindowPos().y + ImGui::GetWindowSize().y), "section");
  if (const skin::Skin* k = skin::active()) {  // plugin skin: section well + caption pill
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    skin::well(dl, wp, ImVec2(wp.x + ws.x, wp.y + ws.y), *k, 4);
    std::string tt = title;
    if (size_t h = tt.find("##"); h != std::string::npos) tt.resize(h);
    ImGui::PushFont(app().fontMonoBold, 10.5f);
    float tw = ImGui::CalcTextSize(tt.c_str()).x;
    ImGui::PopFont();
    ImVec2 c = ImGui::GetCursorScreenPos();
    skin::pill(dl, ImVec2(c.x - 4, c.y - 2), ImVec2(c.x + std::min(ws.x - 16, tw + 16), c.y + 14), *k, tt.c_str(), 10.5f);
    ImGui::Dummy(ImVec2(0, 14));
    return;
  }
  ImGui::PushFont(app().fontMono, 10.5f);
  ImGui::TextColored(theme::vec(P.textFaint), "%s", title);
  ImGui::PopFont();
}

void endSection() {
  ImGui::EndChild();
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
  // K-475 A8c: the section's child window registers itself as an item (ImGui's test-engine hook in Begin), which the
  // tree read as an unnamed control: it is a group, named by its title (without an ##id).
  if (gSections.empty()) return;
  auto [title, win] = std::move(gSections.back());
  gSections.pop_back();
  if (!a11ytree::collecting()) return;
  if (const size_t h = title.find("##"); h != std::string::npos) title.resize(h);
  a11ytree::nodeFor(win, a11y::Role::Group, title);
}

bool knobImpl(App& a, const PluginTarget& t, int param, const char* label, float radius, float cell, bool text);

void knobCell(App& a, const PluginTarget& t, int param, const char* label, float cell, float radius) {
  knobImpl(a, t, param, label, radius, cell, true);
}

void choiceButtons(App& a, const PluginTarget& t, int param, float width) {
  const Song& s = a.doc.song();
  ParamId pid = t.pid(param);
  auto d = describeParam(s, pid);
  if (!d) return;
  int cur = static_cast<int>(getParam(s, pid).value_or(0) + 0.5);
  ImGui::PushID(param);
  const size_t n = d->choices.size();
  float w = width > 0 ? (width - (n - 1) * 2.0f) / static_cast<float>(n) : 0;
  if (look::styled() || layoutui::styled() || n == 0) {  // a control style draws its own faces (no underline there either)
    for (size_t i = 0; i < n; ++i) {
      if (i) ImGui::SameLine(0, 2);
      if (ui::TextButton(d->choices[i].c_str(), static_cast<int>(i) == cur, w)) a.doc.setParam(pid, static_cast<double>(i), false);
    }
    ImGui::PopID();
    return;
  }
  // K-542: one track holding the choices (the same footprint as the row of buttons it replaces: the same widths and
  // 2 px gaps), drawn by GSF's param-bound choice (G1), its segments named by their labels as before.
  gsf::ChoiceSpec cs;
  cs.segW = w;
  cs.byLabel = true;
  cs.who = "pui::choiceButtons";
  const gsf::Binding b = gsf::Binding::param(pid);
  gsf::choice("##choices", b, gsf::Rect::cursor(gsf::choiceSize(b, cs)), cs);
  ImGui::PopID();
}

void toggleButton(App& a, const PluginTarget& t, int param, const char* label) {
  const Song& s = a.doc.song();
  ParamId pid = t.pid(param);
  auto d = describeParam(s, pid);
  if (!d) return;
  bool on = getParam(s, pid).value_or(0) >= 0.5;
  ImGui::PushID(param);
  if (ui::TextButton(label ? label : d->name.c_str(), on)) a.doc.setParam(pid, on ? 0 : 1, false);
  ImGui::PopID();
}

namespace {
bool onCard = false;  // (CardLook)
}
CardLook::CardLook() : was(onCard) { onCard = true; }
CardLook::~CardLook() { onCard = was; }
void adsrGraph(App& a, const PluginTarget& t, int att, int dec, int sus, int rel, ImVec2 size) {
  const Song& s = a.doc.song();
  const auto& P = pal();
  auto dA = describeParam(s, t.pid(att)), dD = describeParam(s, t.pid(dec)), dS = describeParam(s, t.pid(sus)), dR = describeParam(s, t.pid(rel));
  if (!dA || !dD || !dS || !dR) return;
  double vA = *getParam(s, t.pid(att)), vD = *getParam(s, t.pid(dec)), vS = *getParam(s, t.pid(sus)), vR = *getParam(s, t.pid(rel));
  ImGui::PushID(att);
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##adsr", size);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (onCard) {
    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), P.dark ? P.field : P.surface950, theme::radiusSm());
    const ImU32 gr = theme::withAlpha(P.textFaint, 0.18f);
    for (int i = 1; i < 4; ++i) {
      const float gx = std::round(p.x + size.x * static_cast<float>(i) / 4) + 0.5f, gy = std::round(p.y + size.y * static_cast<float>(i) / 4) + 0.5f;
      dl->AddLine(ImVec2(gx, p.y + 1), ImVec2(gx, p.y + size.y - 1), gr);
      dl->AddLine(ImVec2(p.x + 1, gy), ImVec2(p.x + size.x - 1, gy), gr);
    }
  } else dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), P.surface950, 6);
  const float pad = 8, seg = (size.x - pad * 2) / 4.0f, top = p.y + pad, bot = p.y + size.y - pad;
  float xA = p.x + pad + static_cast<float>(dA->toNormalized(vA)) * seg;
  float xD = xA + static_cast<float>(dD->toNormalized(vD)) * seg;
  // K-538: the sustain level on its own normalised travel, as the other three (raw 0..1 drew a hosted plugin's
  // 0..100 or dB sustain off the graph, and the drag wrote raw 0..1 into it)
  float yS = bot - static_cast<float>(dS->toNormalized(vS)) * (bot - top);
  float xS = xD + seg * 0.8f;
  float xR = xS + static_cast<float>(dR->toNormalized(vR)) * seg;
  ImVec2 pts[5] = {ImVec2(p.x + pad, bot), ImVec2(xA, top), ImVec2(xD, yS), ImVec2(xS, yS), ImVec2(xR, bot)};
  for (int i = 0; i < 4; ++i) {
    ImVec2 q[4] = {pts[i], pts[i + 1], ImVec2(pts[i + 1].x, bot), ImVec2(pts[i].x, bot)};
    dl->AddConvexPolyFilled(q, 4, onCard ? theme::withAlpha(P.hot, 0.16f) : theme::withAlpha(P.text, 0.08f));
  }
  ui::plotLine(dl, pts, 5, onCard ? P.hot : P.text, onCard ? 1.5f : 2.0f);
  // Handles: 0 attack, 1 decay/sustain, 2 release.
  ImVec2 handles[3] = {pts[1], pts[2], pts[4]};
  static int dragging = -1;
  static ImGuiID dragId = 0;
  ImGuiIO& io = ImGui::GetIO();
  ImGuiID me = ImGui::GetItemID();
  int hover = -1;
  for (int i = 0; i < 3; ++i)
    if (std::hypot(io.MousePos.x - handles[i].x, io.MousePos.y - handles[i].y) < 9) hover = i;
  if (ImGui::IsItemActivated()) {
    dragging = hover;
    dragId = me;
  }
  for (int i = 0; i < 3; ++i)
    dl->AddCircleFilled(handles[i], (i == hover || (dragging == i && dragId == me)) ? 6.0f : onCard ? 3.0f : 4.5f, i == hover ? P.paper : P.text);
  if (ImGui::IsItemActive() && dragId == me && dragging >= 0) {
    uint64_t key = 0x4144535200000000ull ^ t.key() ^ static_cast<uint64_t>(att);
    PluginState st = *t.state(s);
    auto setN = [&](int k, const ParamDesc& d, double n) { st.params[static_cast<size_t>(k)] = static_cast<float>(d.fromNormalized(std::clamp(n, 0.0, 1.0))); };
    if (dragging == 0) setN(att, *dA, (io.MousePos.x - (p.x + pad)) / seg);
    if (dragging == 1) {
      setN(dec, *dD, (io.MousePos.x - xA) / seg);
      setN(sus, *dS, (bot - io.MousePos.y) / (bot - top));
    }
    if (dragging == 2) setN(rel, *dR, (io.MousePos.x - xS) / seg);
    setPluginState(a, t, st, "edit envelope", key);
  }
  if (ImGui::IsItemDeactivated()) {
    dragging = -1;
    a.doc.endGesture();
  }
  if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
    char buf[160];
    std::snprintf(buf, sizeof buf, "A %s · D %s · S %s · R %s   (drag the points)", dA->format(vA).c_str(), dD->format(vD).c_str(),
                  dS->format(vS).c_str(), dR->format(vR).c_str());
    a.setHint(buf);
  }
  if (a11ygraph::on()) {  // K-475: attack, decay / sustain and release from the keyboard
    a11ygraph::Graph g;
    g.name = i18n::tr("Envelope");
    a11y::GraphPoint pa, pd, pr;
    pa.x = dA->toNormalized(vA), pa.y = 1, pa.moveY = false;
    pd.x = dD->toNormalized(vD), pd.y = dS->toNormalized(vS);
    pr.x = dR->toNormalized(vR), pr.moveY = false;
    g.pts = {pa, pd, pr};
    g.shape.ordered = false;
    g.shape.minPoints = g.shape.maxPoints = 3;
    auto say = [](const ParamDesc& d, double v) { return std::string(i18n::tr(d.name.c_str())) + " " + d.format(v); };
    g.called = [](int) { return std::string(); };
    g.words = [&](int i, const a11y::GraphPoint&) { return i == 0 ? say(*dA, vA) : i == 1 ? say(*dD, vD) + ", " + say(*dS, vS) : say(*dR, vR); };
    g.at = [&](int i, const a11y::GraphPoint&) { return handles[i]; };
    a11ygraph::run(a, me, p, ImVec2(p.x + size.x, p.y + size.y), g, [&](const a11ygraph::Edit& e) {
      PluginState st = *t.state(s);
      auto setN = [&](int k, const ParamDesc& d, double n) { st.params[static_cast<size_t>(k)] = static_cast<float>(d.fromNormalized(std::clamp(n, 0.0, 1.0))); };
      if (e.sel == 0) setN(att, *dA, e.pts[0].x);
      if (e.sel == 1) setN(dec, *dD, e.pts[1].x), setN(sus, *dS, e.pts[1].y);
      if (e.sel == 2) setN(rel, *dR, e.pts[2].x);
      setPluginState(a, t, st, "edit envelope", 0x4144535200000000ull ^ t.key() ^ static_cast<uint64_t>(att));
    });
  }
  ImGui::PopID();
}

float freqToX(double hz, float x0, float w) {
  return x0 + w * static_cast<float>(std::log(std::clamp(hz, 20.0, 20000.0) / 20.0) / std::log(1000.0));
}
double xToFreq(float x, float x0, float w) { return 20.0 * std::pow(1000.0, std::clamp((x - x0) / w, 0.0f, 1.0f)); }

void drawFreqGrid(ImDrawList* dl, ImVec2 p0, ImVec2 p1, double dbRange, bool labels) {
  const auto& P = pal();
  float w = p1.x - p0.x, h = p1.y - p0.y;
  for (double dec : {10.0, 100.0, 1000.0, 10000.0})
    for (int m = 1; m <= 9; ++m) {
      double f = dec * m;
      if (f < 20 || f > 20000) continue;
      float x = freqToX(f, p0.x, w);
      dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), m == 1 ? P.gridBar : P.gridStep);
      if (labels && (m == 1 || m == 2 || m == 5) && x > p0.x + 30 && x < p1.x - 28) {  // J-93: never past the right edge
        char buf[16];
        if (f >= 1000)
          std::snprintf(buf, sizeof buf, "%gk", f / 1000);
        else
          std::snprintf(buf, sizeof buf, "%g", f);
        ImGui::PushFont(app().fontMono, 10.0f);
        dl->AddText(ImVec2(x + 3, p1.y - 14), P.textFaint, buf);
        ImGui::PopFont();
      }
    }
  for (double db = -dbRange; db <= dbRange + 0.01; db += dbRange / 3) {
    float y = p0.y + h * 0.5f - static_cast<float>(db / dbRange) * h * 0.5f;
    dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), std::fabs(db) < 0.01 ? P.lineStrong : P.gridStep);
    // J-128: a short grid labels only the inner lines (its lines are closer than a label is tall)
    const bool roomy = h / 6 >= 13 || std::fabs(db) < dbRange * 0.5;
    if (labels && roomy && std::fabs(db) > 0.01 && std::fabs(db) < dbRange - 0.01) {  // J-93: edge values would sit outside the well
      char buf[16];
      std::snprintf(buf, sizeof buf, "%+.0f", db);
      ImGui::PushFont(app().fontMono, 10.0f);
      dl->AddText(ImVec2(p0.x + 4, std::max(p0.y + 2, y - 12)), P.textFaint, buf);
      ImGui::PopFont();
    }
  }
}

// Iterative radix-2 FFT (n power of two).
static void fft(std::vector<std::complex<float>>& a) {
  size_t n = a.size();
  for (size_t i = 1, j = 0; i < n; ++i) {
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(a[i], a[j]);
  }
  for (size_t len = 2; len <= n; len <<= 1) {
    float ang = -2.0f * 3.14159265f / static_cast<float>(len);
    std::complex<float> wl(std::cos(ang), std::sin(ang));
    for (size_t i = 0; i < n; i += len) {
      std::complex<float> w(1, 0);
      for (size_t j = 0; j < len / 2; ++j) {
        auto u = a[i + j], v = a[i + j + len / 2] * w;
        a[i + j] = u + v;
        a[i + j + len / 2] = u - v;
        w *= wl;
      }
    }
  }
}

void spectrum(const ScopeTap* tap, uint64_t key, int points, float* outDb, double sampleRate) {
  static std::map<uint64_t, std::vector<float>> smooth;
  // J-68: the FFT runs only when the tap holds new audio (the write counter
  // moved) or the layout changed; otherwise the last analysis is reused.
  struct Raw {
    size_t written = static_cast<size_t>(-1);
    double sr = 0;
    std::vector<float> db;
  };
  static std::map<uint64_t, Raw> raws;
  auto& sm = smooth[key];
  if (static_cast<int>(sm.size()) != points) sm.assign(static_cast<size_t>(points), -120.f);
  Raw& raw = raws[key];
  const size_t written = tap ? tap->written() : 0;
  if (raw.written != written || raw.sr != sampleRate || static_cast<int>(raw.db.size()) != points) {
    raw.written = written, raw.sr = sampleRate;
    raw.db.assign(static_cast<size_t>(points), -120.f);
    const size_t N = 4096;
    static std::vector<float> buf(N);
    static std::vector<std::complex<float>> c(N);
    if (tap && tap->read(buf.data(), N)) {
      for (size_t i = 0; i < N; ++i) {
        float w = 0.5f - 0.5f * std::cos(2.0f * 3.14159265f * static_cast<float>(i) / static_cast<float>(N - 1));  // Hann
        c[i] = std::complex<float>(buf[i] * w, 0);
      }
      fft(c);
      for (int k = 0; k < points; ++k) {
        double f0 = 20.0 * std::pow(1000.0, static_cast<double>(k) / points), f1 = 20.0 * std::pow(1000.0, static_cast<double>(k + 1) / points);
        size_t b0 = static_cast<size_t>(f0 / sampleRate * N), b1 = std::max(b0 + 1, static_cast<size_t>(f1 / sampleRate * N));
        float mag = 0;
        for (size_t b = b0; b < b1 && b < N / 2; ++b) mag = std::max(mag, std::abs(c[b]));
        raw.db[static_cast<size_t>(k)] = 20.0f * std::log10(std::max(mag * 4.0f / static_cast<float>(N), 1e-7f));
      }
    }
  }
  for (int k = 0; k < points; ++k) {
    const float db = raw.db[static_cast<size_t>(k)];
    float& s = sm[static_cast<size_t>(k)];
    s = db > s ? s + (db - s) * 0.6f : s + (db - s) * 0.12f;  // fast rise, slow fall
    outDb[k] = s;
  }
}

// ============================================================ rack-panel kit

namespace {

constexpr float kKnobPi = 3.14159265f;
const float kKnobRadius[3] = {11.0f, 16.0f, 23.0f};
const float kKnobCell[3] = {54.0f, 68.0f, 86.0f};


bool isLinked(App& a, ParamId pid) {
  for (const auto& l : a.doc.song().links)
    if (l.owner == pid.owner && l.index == pid.index) return true;
  return false;
}

// Shared right-click menu for parameter controls: J-136 reset to default
// first (greyed at the default), type, automation, links.
void paramMenu(App& a, ParamId pid, const ParamDesc& d, bool* wantType) {
  ImGui::TextDisabled("%s", d.name.c_str());
  ImGui::Separator();
  double cur = getParam(a.doc.song(), pid).value_or(d.def);
  ui::ParamResetMenuItem(pid, d, cur);
  if (ImGui::MenuItem(i18n::tr("Type a value..."))) *wantType = true;
  if (a.singlePlugin) {  // a plugin of its own in a host: the host automates and links it (App::singlePlugin)
    helpcard::menuRow(d.name.c_str());
    return;
  }
  ImGui::Separator();
  automationMenuItems(a, pid);  // J-5: create / edit automation, edit events, record
  ImGui::Separator();
  if (braidui::frontPanelMenuItem(a, pid)) ImGui::Separator();  // K-405: the chain's Front panel
  // GitHub #60: internal controllers, as on every other knob (0.7.8: the Modulate submenu, every source)
  if (packs::modulation::drawLinkMenu(a, pid)) ImGui::Separator();
  remoteLinkMenuItems(a, pid);  // MIDI remote control (MidiUi.cpp)
  helpcard::menuRow(d.name.c_str());  // K-482 H5: last, "Help: <name>   F1"
}

// J-98: a slider's drawn track: the drag maps the pointer along it (see dragParamTrack).
struct Track {
  float start = 0, len = 0;
};
std::map<uint64_t, pui::DevItem>& devItems() {
  static std::map<uint64_t, pui::DevItem> m;
  return m;
}
// Whether the current window is (inside) the open plugin's editor window.
bool inPluginEditorWindow() {
  const ImGuiWindow* w = ImGui::GetCurrentWindow();
  const ImGuiWindow* root = w ? w->RootWindow : nullptr;
  if (!root) return false;
  for (const char* name : {"###channelsettings", "###fxeditor"})
    if (root == ImGui::FindWindowByName(name)) return true;
  return false;
}
// Records pid's control for "atparam": a copy drawn outside the editor window does not replace
// the editor window's own control drawn this frame or the last one.
void putDevItem(uint64_t key, ImVec2 r0, ImVec2 r1) {
  const int frame = ImGui::GetFrameCount();
  const bool editor = inPluginEditorWindow();
  pui::DevItem& di = devItems()[key];
  if (!editor && di.editor && di.frame >= frame - 1) return;
  const ImGuiWindow* w = ImGui::GetCurrentWindow();
  di = {r0.x, r0.y, r1.x, r1.y, frame, editor, w ? static_cast<unsigned>(w->ID) : 0u};
}
std::map<uint32_t, pui::DevTrack>& devTracks() {
  static std::map<uint32_t, pui::DevTrack> m;
  return m;
}

// Interaction shared by knobs and sliders: drag (vertical or horizontal), wheel,
// Ctrl+click reset, double-click reset (type when already the default, J-136),
// right-click menu. Item must be the last item.
std::vector<double>& magnetsNext() {  // K-147: normalised magnets of the next knob (pendingMagnets)
  static std::vector<double> m;
  return m;
}
std::vector<double>& magnetsRaw() {  // K-147: values in parameter units, set by nextMagnets
  static std::vector<double> m;
  return m;
}
void normaliseMagnets(const ParamDesc& d) {
  if (magnetsRaw().empty()) return;
  std::vector<double>& out = magnetsNext();
  out.clear();
  for (double v : magnetsRaw())
    if (v >= std::min(d.min, d.max) && v <= std::max(d.min, d.max)) out.push_back(d.toNormalized(v));
  magnetsRaw().clear();
}

// K-678: the id level of one control's menu and type-in field: the parameter's (pui::ParamIds), and for a
// second control of the same parameter in the frame (a knob and its slider) one more.
struct MenuLevel {
  explicit MenuLevel(ParamId pid) : ids(pid) {
    static std::map<ImGuiID, int> used;
    static int frame = -1;
    if (frame != ImGui::GetFrameCount()) frame = ImGui::GetFrameCount(), used.clear();
    const int before = used[ImGui::GetID("##pmenu")]++;
    again = before > 0;
    if (again) ImGui::PushID(before);
  }
  ~MenuLevel() {
    if (again) ImGui::PopID();
  }
  MenuLevel(const MenuLevel&) = delete;
  MenuLevel& operator=(const MenuLevel&) = delete;
  pui::ParamIds ids;
  bool again = false;
};

bool dragParam(App& a, ParamId pid, const ParamDesc& d, double& val, float pixels, bool horizontal, const Track* track = nullptr) {
  audit::lastItem("param");
  audit::bindControl(pid);  // J-92 binding audit
  const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
  ImGuiIO& io = ImGui::GetIO();
  bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const ImGuiID item = ImGui::GetItemID();
  a11ykeys::noteKnob(item);  // K-475: turned by the keys and by a screen reader (below)
  describeParamItem(pid);
  if (a11ytree::collecting()) a11ytree::adjustable();
  lfoui::controlOverlay(a, pid, r0, r1, act);  // K-247: LFO swing, drop, Alt-drag
  // GitHub #60 / K-446: automation and internal controllers move it (and its readout); held, it
  // shows the moving value until the pointer moves it (the drag starts where it was drawn), then
  // the user's value.
  if (double live = 0; ui::LiveParamValue(item, pid, live)) val = gl::clampSafe(live, std::min(d.min, d.max), std::max(d.min, d.max));
  {
    putDevItem(pid.packed(), r0, r1);
    char key[32];
    std::snprintf(key, sizeof key, "p%u.%u", static_cast<unsigned>(pid.owner), static_cast<unsigned>(pid.index));
    ui::devKnobRecord("param", key, d, val, r0, r1, 0, pid);  // K-148 (the value as the frame starts: K-446, as drawn)
  }
  const double pressed = ui::ValueAtPress(val);
  bool changed = false;
  // K-230: a delay time knob (core/TimeKnob.h) brings its own magnets and an even travel, unless
  // the editor set magnets of its own for this knob.
  std::optional<timeknob::Spec> tk;
  if (magnetsRaw().empty() && magnetsNext().empty()) tk = timeknob::forParam(a.doc.song(), pid);
  const bool semiSnap = isSemitonePitchParam(d);  // K-411: coarse pitch controls step in semitones by default
  auto posOf = [&](double v) { return tk ? timeknob::toPos(*tk, d, v) : d.toNormalized(v); };
  auto valOf = [&](double p, bool coarse) {
    const double raw = tk ? timeknob::toValue(*tk, d, p, coarse) : d.fromNormalized(p);
    return semiSnap ? snapSemitonePitch(d, raw, !coarse) : raw;
  };
  double n = posOf(val);
  const ImGuiID id = item;
  a11ykeys::noteKnob(item);  // K-536: control focus gives it the arrow keys, as a ui::Knob
  if (a11ytree::collecting()) a11ytree::adjustable();  // (and a screen reader's steps: both below)
  static std::map<ImGuiID, double> accum;  // choice params step through accumulated motion
  // Track sliders: the pointer position and the normalized value at the grab (re-anchored when Shift changes).
  struct Anchor {
    float pos = 0;
    double n = 0;
    bool fine = false;
  };
  static Anchor anchor;
  const float along = horizontal ? io.MousePos.x : io.MousePos.y;
  // K-147: soft magnets for this knob (pui::nextMagnets), shaped in drag pixels on screen.
  std::vector<double> mags;
  if (tk) {
    for (double m : tk->magnets)
      if (m >= std::min(d.min, d.max) && m <= std::max(d.min, d.max)) mags.push_back(timeknob::toPos(*tk, d, m));
  } else {
    normaliseMagnets(d);
    mags.swap(magnetsNext());
  }
  const double zone = static_cast<double>(magnet::kZonePx) / (static_cast<double>(std::max(40.0f, pixels)) * std::max(0.1f, edzoomui::currentZoom()));
  static bool fineDrag = false;
  const bool altFine = io.KeyAlt && !lfoui::altOwned(a, pid);
  const bool fineMod = io.KeyShift || altFine;
  if (ImGui::IsItemActivated()) {
    fineDrag = fineMod;
    accum[id] = mags.empty() || fineDrag ? n : magnet::unshape(n, mags, zone);
    anchor = {along, mags.empty() || fineMod ? n : magnet::unshape(n, mags, zone), fineMod};
    if (io.KeyCtrl || io.KeySuper) {
      val = d.def;
      a.doc.setParam(pid, val, false);
      return true;
    }
  }
  if (track && track->len > 1 && act && !(io.KeyCtrl || io.KeySuper)) {
    if (fineMod != anchor.fine) anchor = {along, mags.empty() || fineMod ? n : magnet::unshape(n, mags, zone), fineMod};
    if (along != anchor.pos) {
      const double dir = horizontal ? 1.0 : -1.0;  // vertical: up raises the value
      const double nn = std::clamp(anchor.n + dir * (along - anchor.pos) / track->len * (anchor.fine ? 0.125 : 1.0), 0.0, 1.0);
      const double v = valOf(mags.empty() || anchor.fine ? nn : magnet::shape(nn, mags, zone), !anchor.fine);  // K-147
      if (v != val) {
        val = v;
        a.doc.setParam(pid, val, true);
        changed = true;
        ui::NoteHeldEdit(id);  // K-446
      }
    }
  } else if (act && !(io.KeyCtrl || io.KeySuper) && !(io.KeyAlt && lfoui::altOwned(a, pid))) {  // K-247: Alt-drag is the LFO amount
    float delta = horizontal ? io.MouseDelta.x : -io.MouseDelta.y;
    double& acc = accum[id];
    if (fineMod != fineDrag) {  // K-147 / K-411: fine modifier toggled mid-drag: carry on from the shown value, no jump
      fineDrag = fineMod;
      acc = mags.empty() || fineDrag ? n : magnet::unshape(n, mags, zone);
    }
    if (delta != 0) {
      double speed = (fineMod ? 0.12 : 1.0) / std::max(40.0f, pixels);
      acc = std::clamp(acc + delta * speed, 0.0, 1.0);
      double v = valOf(mags.empty() || fineDrag ? acc : magnet::shape(acc, mags, zone), !fineDrag);
      if (v != val) {
        val = v;
        a.doc.setParam(pid, val, true);
        changed = true;
        ui::NoteHeldEdit(id);  // K-446
      }
    }
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  if (hov && !act && io.MouseWheel != 0) {
    double v = val;
    if (semiSnap && !fineMod) {
      v = d.clamp(std::round(val) + (io.MouseWheel > 0 ? 1.0 : -1.0));
    } else {
      double step = d.kind == ParamKind::Choice ? 1.0 / std::max<size_t>(1, d.choices.empty() ? 1 : d.choices.size() - 1)
                                                : (fineMod ? 0.005 : 0.025);
      v = valOf(std::clamp(n + io.MouseWheel * step, 0.0, 1.0), false);
      if (!mags.empty() && !fineMod) v = valOf(magnet::step(n, mags, io.MouseWheel > 0 ? 1 : -1), true);  // K-147: magnet to magnet
    }
    if (v != val) {
      val = v;
      a.doc.setParam(pid, val, false);
      changed = true;
    }
  }
  const MenuLevel level(pid);  // K-678: until the type-in field below
  {  // K-475: by keys while control focus is on it, and a screen reader's step or value (ui::Knob's rules): one undo step
    const size_t stops = d.kind == ParamKind::Toggle ? 1 : d.kind == ParamKind::Choice && d.choices.size() > 1 ? d.choices.size() - 1 : static_cast<size_t>(std::max(0, d.steps));
    const double fine = stops ? 1.0 / static_cast<double>(stops) : semiSnap && d.max > d.min ? 1.0 / (d.max - d.min) : 0.01;
    double nn = n, v = val;
    bool commit = false;
    if (a11ykeys::stepKeys(item, n, fine, posOf(d.def), &nn, &commit)) v = valOf(nn, false);
    if (a11ykeys::controlFocus() && GImGui->NavId == item && ImGui::IsKeyPressed(ImGuiKey_Enter, ImGuiInputFlags_None, item)) ImGui::OpenPopup("##type");
    using R = a11ykeys::Remote;
    const a11ykeys::RemoteRequest rq = a11ykeys::takeRemote(item);
    if (rq.kind == R::SetValue) v = d.clamp(rq.value), commit = true;
    if (rq.kind == R::Increment || rq.kind == R::Decrement)
      v = valOf(a11y::stepValue(n, rq.kind == R::Increment ? a11y::StepKey::Up : a11y::StepKey::Down, fine, false, posOf(d.def)), false), commit = true;
    if (v != val && rq.kind != R::SetValue && (semiSnap || d.kind == ParamKind::Choice || d.kind == ParamKind::Toggle)) v = d.clamp(std::round(v));
    if (v != val) {
      val = v;
      a.doc.setParam(pid, val, true);
      changed = true;
      accum[id] = posOf(val);
      ui::NoteHeldEdit(id);
    }
    if (commit) a.doc.endGesture();
  }
  if (ui::ParamDoubleClickReset(pid, d, val, pressed)) {  // J-136: or opens "##type" at the default
    changed = true;
    accum[id] = posOf(val);  // a drag that follows starts from the default
    anchor = {along, accum[id], io.KeyShift};
  }
  bool wantType = false;
  if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##pmenu"), helpcard::noteMenuOwner(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());  // K-482 H5
  if (ImGui::BeginPopup("##pmenu")) {
    paramMenu(a, pid, d, &wantType);
    ImGui::EndPopup();
  }
  if (wantType) ImGui::OpenPopup("##type");
  ui::ParamTypePopup(pid, d);
  if (hov || act) {
    const std::string shown = tk ? timeknob::readout(*tk, val, a.doc.song().tempo, false) : d.format(val);  // K-230
    a.setHint(std::string(i18n::trParam(d.name)) + ": " + shown + "   (" + ui::ParamControlHint() + ")");
    if (act || ImGui::GetCurrentContext()->HoveredIdTimer > 0.5f) {
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(7, 4));
      ImGui::BeginTooltip();
      ImGui::PushFont(a.fontMono, 11.0f);
      ImGui::TextUnformatted(shown.c_str());
      ImGui::PopFont();
      ImGui::EndTooltip();
      ImGui::PopStyleVar();
    }
  }
  return changed;
}

void drawDial(ImDrawList* dl, ImVec2 c, float r, double norm, bool bipolar, bool hov, bool act, bool linked, bool learning) {
  const auto& P = pal();
  // J-93: one knob face for every editor (skin roles inside plugin skins,
  // theme roles elsewhere).
  skin::KnobPaint kp;
  kp.a0 = kKnobPi * 0.75f, kp.a1 = kKnobPi * 2.25f;
  kp.an = kp.a0 + static_cast<float>(std::clamp(norm, 0.0, 1.0)) * (kp.a1 - kp.a0);
  kp.from = bipolar ? (kp.a0 + kp.a1) * 0.5f : kp.a0;
  kp.hot = hov, kp.active = act;
  kp.railTh = std::max(2.0f, r * 0.16f);
  ImU32 mark = P.accent;
  if (const skin::Skin* k = skin::active()) {
    kp.rail = k->rail, kp.fill = act ? k->fillPressed : k->fill, kp.cap = k->cap;
    kp.pointer = k->pointer ? k->pointer : skin::lighten(k->text, 0.25f);
    mark = k->fill;
  } else {
    kp.rail = P.dark ? P.surface900 : theme::mix(P.textFaint, P.surface600, 0.12f), kp.fill = hov || act ? P.accent : (P.dark ? P.paper : P.knobFill), kp.cap = P.surface700, kp.pointer = P.text;
  }
  skin::knobFace(dl, c, r, kp);
  if (linked || learning) dl->AddCircleFilled(ImVec2(c.x + r * 0.8f, c.y - r * 0.8f), 2.5f, learning ? P.danger : mark);
}

}  // namespace

void nextMagnets(const std::vector<double>& values) {
  magnetsRaw() = values;
  magnetsNext().clear();
}

namespace {
NextDefault gNextDefault;
}
void nextDefault(ParamId pid, double value) { gNextDefault.set(pid, value); }

const std::vector<double>& pendingMagnets(const ParamDesc& d) {
  normaliseMagnets(d);
  return magnetsNext();
}

KnobTravel knobTravel(App& a, ParamId pid, const ParamDesc& d) {
  KnobTravel tv;
  normaliseMagnets(d);
  if (!magnetsNext().empty()) {
    tv.magnets = magnetsNext();
    return tv;
  }
  if (auto tk = timeknob::forParam(a.doc.song(), pid)) {
    for (double m : tk->magnets)
      if (m >= std::min(d.min, d.max) && m <= std::max(d.min, d.max)) tv.magnets.push_back(timeknob::toPos(*tk, d, m));
    tv.offset = tk->offset;
  }
  return tv;
}

double KnobTravel::pos(const ParamDesc& d, double v) const {
  timeknob::Spec s;
  s.offset = offset;
  return timeknob::toPos(s, d, v);
}

void magnetTicks(ImDrawList* dl, ImVec2 c, float r, float a0, float a1, const std::vector<double>& at, ImU32 col, double current) {
  audit::knobTicks(c, r);  // K-536: the look lint reads which dials have ticks
  for (double m : at) {
    const float an = a0 + static_cast<float>(std::clamp(m, 0.0, 1.0)) * (a1 - a0);
    const ImVec2 u(std::cos(an), std::sin(an));
    const bool on = std::fabs(m - current) < 1e-6;
    const float r0 = r + 1.5f, r1 = r + (on ? 5.0f : 3.5f);
    dl->AddLine(ImVec2(c.x + u.x * r0, c.y + u.y * r0), ImVec2(c.x + u.x * r1, c.y + u.y * r1), on ? col : theme::withAlpha(col, 0.55f), on ? 1.6f : 1.1f);
  }
}

void magnetTicksTrack(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float half, const std::vector<double>& at, ImU32 col, double current) {
  const float dx = hi.x - lo.x, dy = hi.y - lo.y, len = std::sqrt(dx * dx + dy * dy);
  if (len < 1) return;
  const ImVec2 n(-dy / len, dx / len);  // across the track
  for (double m : at) {
    const float u = static_cast<float>(std::clamp(m, 0.0, 1.0));
    const ImVec2 p(std::round(lo.x + dx * u) + 0.5f, std::round(lo.y + dy * u) + 0.5f);
    const bool on = std::fabs(m - current) < 1e-6;
    dl->AddLine(ImVec2(p.x - n.x * half, p.y - n.y * half), ImVec2(p.x + n.x * half, p.y + n.y * half), on ? col : theme::withAlpha(col, 0.55f),
                on ? 1.6f : 1.0f);
  }
}

bool dragParamItem(App& a, ParamId pid, const ParamDesc& d, double& val, float pixels, bool horizontal) {
  nameParamItem(pid);  // K-482 H1: the item it drags is the parameter's control (packs draw their own)
  if (const std::optional<double> def = gNextDefault.take(pid)) {
    ParamDesc own = d;
    own.def = own.clamp(*def);
    return dragParam(a, pid, own, val, pixels, horizontal);
  }
  return dragParam(a, pid, d, val, pixels, horizontal);
}
ParamIds::ParamIds(ParamId pid) {
  ImGui::PushID("##param");
  ImGui::PushID(static_cast<int>(pid.owner));
  ImGui::PushID(static_cast<int>(pid.index));
}
ParamIds::~ParamIds() {
  for (int i = 0; i < 3; ++i) ImGui::PopID();
}
void paramMenuItem(App& a, ParamId pid, const ParamDesc& d) {
  const MenuLevel level(pid);  // K-678
  bool wantType = false;
  if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##pmenu"), helpcard::noteMenuOwner(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());  // K-482 H5
  if (ImGui::BeginPopup("##pmenu")) {
    paramMenu(a, pid, d, &wantType);
    ImGui::EndPopup();
  }
  if (wantType) ImGui::OpenPopup("##type");
  ui::ParamTypePopup(pid, d);
}
void paramMenuItem(App& a, ParamId pid) {
  if (auto d = describeParam(a.doc.song(), pid)) paramMenuItem(a, pid, *d);
}
bool dragParamTrack(App& a, ParamId pid, const ParamDesc& d, double& val, float trackStart, float trackLen, bool horizontal) {
  nameParamItem(pid);  // K-482 H1
  const Track tr{trackStart, trackLen};
  audit::nextKind(align::kSlider);  // J-128
  const bool changed = dragParam(a, pid, d, val, trackLen, horizontal, &tr);
  DevTrack& dv = devTracks()[pid.index];
  const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
  dv.start = trackStart, dv.len = trackLen, dv.horizontal = horizontal;
  dv.cross = horizontal ? (r0.y + r1.y) * 0.5f : (r0.x + r1.x) * 0.5f;
  dv.norm = knobTravel(a, pid, d).pos(d, val), dv.value = val, dv.frame = ImGui::GetFrameCount();
  return changed;
}
bool devTrack(uint32_t paramIndex, DevTrack& out) {
  // Exact ParamId index, else a plugin parameter index inside a mixer slot (stride 1000): the latest drawn.
  bool found = false;
  for (const auto& [k, v] : devTracks())
    if ((k == paramIndex || (k >= 1000 && k % 1000 == paramIndex)) && (!found || v.frame > out.frame)) out = v, found = true;
  return found;
}
std::map<std::string, DevPoints>& devPointMap() {
  static std::map<std::string, DevPoints> m;
  return m;
}
void devPointsSet(const std::string& name, const DevPoints& p) {
  DevPoints& d = devPointMap()[name];
  d = p;
  {  // K-164: where the plot shows on screen when its editor is zoomed (sdlpt posts screen positions)
    const ImVec2 a0 = edzoomui::toScreenHere(ImVec2(p.x0, p.y0)), a1 = edzoomui::toScreenHere(ImVec2(p.x1, p.y1));
    d.x0 = a0.x, d.y0 = a0.y, d.x1 = a1.x, d.y1 = a1.y;
  }
  for (ImVec2& q : d.at) q = edzoomui::toScreenHere(q);  // K-538
  d.frame = ImGui::GetFrameCount();
}
bool devPoints(const std::string& name, DevPoints& out) {
  auto it = devPointMap().find(name);
  if (it == devPointMap().end()) return false;
  out = it->second;
  return true;
}
std::map<std::string, DevDot>& devDotMap() {
  static std::map<std::string, DevDot> m;
  return m;
}
void devDotSet(const std::string& name, ImVec2 dot, const ImVec2* line, int n, bool run) {
  DevDot& d = devDotMap()[name];
  const float ly = graphpt::polylineYAt(line, n, dot.x, dot.y);
  const ImVec2 s = edzoomui::toScreenHere(dot), l = edzoomui::toScreenHere(ImVec2(dot.x, ly));
  d.x = s.x, d.y = s.y, d.lineY = l.y, d.run = run;
  static std::vector<ImVec2> scr;  // the line where it shows on screen
  scr.resize(static_cast<size_t>(std::max(0, n)));
  for (int i = 0; i < n; ++i) scr[static_cast<size_t>(i)] = edzoomui::toScreenHere(line[i]);
  d.dist = n > 0 ? graphpt::polylineDist(scr.data(), n, s.x, s.y) : std::fabs(s.y - l.y);
  d.frame = ImGui::GetFrameCount();
}
static std::map<std::string, float>& devDotWantMap() {
  static std::map<std::string, float> m;
  return m;
}
void devDotWant(const std::string& name, float x) { devDotWantMap()[name] = edzoomui::toScreenHere(ImVec2(x, 0)).x; }
bool devDotWanted(const std::string& name, float& x) {
  auto it = devDotWantMap().find(name);
  if (it == devDotWantMap().end()) return false;
  x = it->second;
  return true;
}
static std::map<std::string, std::pair<double, double>>& devViewMap() {
  static std::map<std::string, std::pair<double, double>> m;
  return m;
}
void devViewRequest(const std::string& name, double a, double b) { devViewMap()[name] = {a, b}; }
bool devViewTake(const std::string& name, double& a, double& b) {
  auto it = devViewMap().find(name);
  if (it == devViewMap().end()) return false;
  a = it->second.first, b = it->second.second;
  devViewMap().erase(it);
  return true;
}
bool devDot(const std::string& name, DevDot& out) {
  auto it = devDotMap().find(name);
  if (it == devDotMap().end()) return false;
  out = it->second;
  return true;
}
// K-482 H1: a plugin control's path segment from the parameter it edits: "params/filter1Freq" (the static
// registry's path for that plugin type and index, so the control, its automation lane and its help topic
// share one name); "" when the parameter is not a plugin's.
// The plugin a parameter belongs to (a channel's instrument or a mixer slot's effect) and its index there.
static std::string pluginOfParam(ParamId pid, int& k) {
  const Song& s = app().doc.song();
  std::string type;
  k = -1;
  if (const Channel* c = s.channel(pid.owner)) {
    if (pid.index >= kChannelPluginBase && pid.index < kNoteFxBase) type = c->plugin.type, k = static_cast<int>(pid.index - kChannelPluginBase);
  } else if (const MixerTrack* t = s.mixerTrack(pid.owner)) {
    if (pid.index >= kSlotBase) {
      const uint32_t rel = pid.index - kSlotBase, slot = rel / kSlotStride, kk = rel % kSlotStride;
      if (kk < kSlotEnable && slot < t->slots.size()) type = t->slots[slot].plugin.type, k = static_cast<int>(kk);
    }
  }
  return k < 0 ? std::string() : type;
}
std::string pluginTypeOfParam(ParamId pid) {
  int k = -1;
  return pluginOfParam(pid, k);
}
static std::string pluginParamSegment(ParamId pid) {
  int k = -1;
  const std::string type = pluginOfParam(pid, k);
  if (type.empty() || k < 0) return "";
  const std::string path = gsf::paramPath(type, k);  // plugin[gl.x]/params/<name>
  const size_t at = path.find("]/");
  return at == std::string::npos ? "" : path.substr(at + 2);
}

// K-475 A8: the accessibility tree's description of the control just drawn, from the parameter it edits (what the
// editor's own widget did not say): a knob or slider with its value and range, a switch pressed or not, a choice's
// option (`option` >= 0: selected when it is the value) or the choice as a whole.
static void a11yParamItem(ParamId pid, int option) {
  if (!a11ytree::collecting()) return;
  const Song& s = app().doc.song();
  const auto d = describeParam(s, pid);
  const auto v = getParam(s, pid);
  if (!d || !v) return;
  const std::string name = i18n::trParam(d->name);
  using R = a11y::Role;
  if (option >= 0) {
    const std::string opt = option < static_cast<int>(d->choices.size()) ? std::string(i18n::tr(d->choices[static_cast<size_t>(option)].c_str()))
                                                                          : d->format(option);
    a11ytree::fallback(R::Radio, opt, name, std::lround(*v) == option ? a11y::state::Selected : 0, false, 0, 0);
  } else if (d->kind == ParamKind::Toggle) {
    a11ytree::fallback(R::Toggle, name, "", *v >= 0.5 ? a11y::state::Pressed : 0, false, 0, 0);
  } else if (d->kind == ParamKind::Choice) {
    a11ytree::fallback(R::ComboBox, name, d->format(*v), 0, false, 0, 0);
  } else {
    a11ytree::fallback(R::Slider, name, d->format(*v), 0, true, d->min, d->max, *v);
  }
}

void describeParamItem(ParamId pid, int option) { a11yParamItem(pid, option); }
void devItemHere(ParamId pid) { devItemHere(pid, ImGui::GetItemRectMin(), ImGui::GetItemRectMax()); }
// K-576 (draw-log): a switch's or choice's control (a choice by its first segment).
static void noteSwitch(ParamId pid, ImVec2 p0, ImVec2 p1) {
  if (!togglelog::wantsSwitches()) return;
  const auto d = describeParam(app().doc.song(), pid);
  if (d && (d->kind == ParamKind::Toggle || d->kind == ParamKind::Choice)) togglelog::noteSwitch(pid.packed(), d->name.c_str(), p0, p1);
}
void nameParamItem(ParamId pid) {
  noteSwitch(pid, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
  a11yParamItem(pid, -1);  // K-475 A8
  if (const std::string seg = pluginParamSegment(pid); !seg.empty()) gsf::live::item(seg.c_str(), pid);
}
void nameParamItem(ParamId pid, int option) {
  if (option == 0) noteSwitch(pid, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
  a11yParamItem(pid, option);  // K-475 A8
  if (const std::string seg = pluginParamSegment(pid); !seg.empty()) {
    // A segment holds one key: a parameter already keyed by its index (name clash) takes the
    // option as a child segment instead.
    const std::string key = "[#option:" + std::to_string(option) + "]";
    gsf::live::item((seg.back() == ']' ? seg + "/option" + key : seg + key).c_str(), pid);
  }
}
void nameParamOption(ParamId pid, int option, const char* label, const char* group, bool selected, bool devItem) {
  if (a11ytree::collecting()) a11ytree::fallback(a11y::Role::Radio, label, group, selected ? a11y::state::Selected : 0, false, 0, 0);
  const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
  if (option == 0) noteSwitch(pid, r0, r1);
  if (devItem) {
    putDevItem(pid.packed(), r0, r1);
    lfoui::controlOverlay(app(), pid, r0, r1, ImGui::IsItemActive());  // K-476 M1: the drop target and ring
  }
  if (const std::string seg = pluginParamSegment(pid); !seg.empty()) {
    if (option == 0) {
      gsf::live::item(seg.c_str(), pid);
    } else {
      const std::string key = "[#option:" + std::to_string(option) + "]";
      gsf::live::item((seg.back() == ']' ? seg + "/option" + key : seg + key).c_str(), pid);
    }
  }
}
void nameParamChild(ParamId pid, const char* child) { if (const std::string seg = pluginParamSegment(pid); !seg.empty()) gsf::live::item((seg + "/" + child).c_str(), pid); }  void nameNextSegmented(ParamId pid) { const ImVec2 at = ImGui::GetCursorScreenPos(); noteSwitch(pid, at, ImVec2(at.x + 24.0f, at.y + ImGui::GetFrameHeight())); ui::SetNextSegmentedNames(pluginParamSegment(pid), pid); }  // GSF
void devItemHere(ParamId pid, ImVec2 r0, ImVec2 r1) {
  putDevItem(pid.packed(), r0, r1);
  // the control just drawn (its rectangle is the last item's): named by its parameter
  const ImGuiLastItemData& last = ImGui::GetCurrentContext()->LastItemData;
  if (last.ID && last.Rect.Min.x == r0.x && last.Rect.Min.y == r0.y && last.Rect.Max.x == r1.x && last.Rect.Max.y == r1.y) {
    a11yParamItem(pid, -1);  // K-475 A8
    if (const std::string seg = pluginParamSegment(pid); !seg.empty()) gsf::live::item(seg.c_str(), pid);
    // K-476 M1: the editors' own controls (skins, switches, choices) take a dragged source and show the
    // ring like every knob (drawn once per item: a control that already has its overlay is skipped).
    lfoui::controlOverlay(app(), pid, r0, r1, ImGui::IsItemActive());
  }
}

void paramContextMenu(App& a, ParamId pid, ImVec2 r0, ImVec2 r1) {
  const auto d = describeParam(a.doc.song(), pid);
  if (!d) return;
  devItemHere(pid, r0, r1);
  const ImGuiLastItemData last = ImGui::GetCurrentContext()->LastItemData;  // (the caller's item stays the last one)
  ImGui::PushID("##pctx");
  ImGui::PushID(static_cast<int>(pid.owner));
  ImGui::PushID(static_cast<int>(pid.index));
  // (by its rectangle: a segmented row is several items, and the window's own hover keeps a popup
  // or a drag elsewhere from opening it)
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(r0, r1)) ImGui::OpenPopup("##pmenu"), helpcard::noteMenuOwner(r0, r1);  // K-482 H5
  bool wantType = false;
  if (ImGui::BeginPopup("##pmenu")) {
    paramMenu(a, pid, *d, &wantType);
    ImGui::EndPopup();
  }
  if (wantType) ImGui::OpenPopup("##type");
  ui::ParamTypePopup(pid, *d);
  ImGui::PopID();
  ImGui::PopID();
  ImGui::PopID();
  ImGui::GetCurrentContext()->LastItemData = last;
}
void paramContextMenu(App& a, ParamId pid) { paramContextMenu(a, pid, ImGui::GetItemRectMin(), ImGui::GetItemRectMax()); }
bool devReveal(const DevItem& it, ImVec2 screen) {
  ImGuiWindow* w = it.window ? ImGui::FindWindowByID(static_cast<ImGuiID>(it.window)) : nullptr;
  // Inside a zoomed editor's region (the "##edzoom" child and the windows in it) rectangles are in the
  // editor's own layout coordinates; outside it, on the screen.
  ImVec2 at((it.x0 + it.x1) * 0.5f, (it.y0 + it.y1) * 0.5f);
  bool layout = false;
  for (const ImGuiWindow* c = w; c; c = c->ParentWindow)
    if (std::strstr(c->Name, "##edzoom")) layout = true;
  for (; w; w = (w->Flags & ImGuiWindowFlags_ChildWindow) ? w->ParentWindow : nullptr) {
    if (!layout) at = screen;
    const ImRect clip = w->InnerClipRect;
    bool scrolled = false;
    if (w->ScrollMax.y > 0 && (at.y < clip.Min.y || at.y > clip.Max.y)) {
      ImGui::SetScrollY(w, gl::clampSafe(w->Scroll.y + at.y - (clip.Min.y + clip.Max.y) * 0.5f, 0.0f, w->ScrollMax.y));
      scrolled = true;
    }
    if (w->ScrollMax.x > 0 && (at.x < clip.Min.x || at.x > clip.Max.x)) {
      ImGui::SetScrollX(w, gl::clampSafe(w->Scroll.x + at.x - (clip.Min.x + clip.Max.x) * 0.5f, 0.0f, w->ScrollMax.x));
      scrolled = true;
    }
    if (scrolled) return true;
    if (std::strstr(w->Name, "##edzoom")) layout = false;  // its parent is on the screen
  }
  return false;
}
bool devItem(ParamId pid, DevItem& out) {
  auto it = devItems().find(pid.packed());
  if (it == devItems().end()) return false;
  out = it->second;
  return true;
}
bool paramLinked(App& a, ParamId pid) { return isLinked(a, pid) || isModulated(a.doc.song(), pid); }

double shownValue(App& /*a*/, ParamId pid, double stored) {
  double live = 0;  // K-446: the one rule every control follows (ui::shownParamValue)
  return ui::shownParamValue(pid, live) ? live : stored;
}

float knobCellWidth(int style) { return kKnobCell[std::clamp(style, 0, 2)]; }
float knobCellHeight(int style) { return kKnobRadius[std::clamp(style, 0, 2)] * 2 + 32; }

namespace {
bool knobOf(App& a, ParamId pid, const char* label, float radius, float cell, bool text) {
  radius = ui::KnobRadius(radius);  // GitHub #91: the app's smallest knob
  const Song& s = a.doc.song();
  auto d = describeParam(s, pid);
  auto v = getParam(s, pid);
  if (!d || !v) return false;
  double val = *v;
  ImGui::BeginGroup();
  ImVec2 p = ImGui::GetCursorScreenPos();
  if (cell <= 0) cell = radius * 2 + 8;
  ImGui::SetCursorScreenPos(ImVec2(p.x + (cell - radius * 2) * 0.5f, p.y));
  ImGui::InvisibleButton("##k", ImVec2(radius * 2, radius * 2));
  bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  audit::nextKind(align::kKnob);  // J-128
  const KnobTravel tv = knobTravel(a, pid, *d);  // K-230: a delay time knob's even travel
  bool changed = dragParam(a, pid, *d, val, 160.0f, false);
  bool bip = d->min < 0 && d->max > 0;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  drawDial(dl, ImVec2(p.x + cell * 0.5f, p.y + radius), radius, tv.pos(*d, val), bip, hov, act, isLinked(a, pid),
           a.midiLearning && a.midiLearnTarget == pid);
  if (text) {
    std::string vs = d->format(val);
    ImGui::PushFont(a.fontMono, onCard ? theme::kFontLabel : 10.5f);
    ImVec2 ts = ui::TextSizeExact(vs.c_str());
    float y = p.y + radius * 2 + 3;
    dl->AddText(ImVec2(p.x + (cell - ts.x) * 0.5f, y + (onCard ? 16.0f : 0.0f)), act ? (pal().dark ? pal().paper : pal().ink) : pal().text, vs.c_str());
    ImGui::PopFont();
    const char* lbl = label ? label : d->name.c_str();
    ImGui::PushFont(nullptr, 12.0f);
    ts = ui::TextSizeExact(lbl);
    float lx = p.x + std::max(0.0f, (cell - ts.x) * 0.5f);
    dl->PushClipRect(ImVec2(p.x - 2, y), ImVec2(p.x + cell + 2, y + 40), true);
    dl->AddText(ImVec2(lx, y + (onCard ? -1.0f : 14.0f)), pal().textDim, lbl);
    dl->PopClipRect();
    ImGui::PopFont();
  }
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(cell, radius * 2 + (text ? 32.0f : 0.0f)));
  ImGui::EndGroup();
  return changed;
}
}  // namespace
bool knobImpl(App& a, const PluginTarget& t, int param, const char* label, float radius, float cell, bool text) {
  ImGui::PushID(param);
  const bool changed = knobOf(a, t.pid(param), label, radius, cell, text);
  ImGui::PopID();
  return changed;
}
bool knobPid(App& a, ParamId pid, const char* label, float radius, float cell) {
  ImGui::PushID("pid");
  const bool changed = knobOf(a, pid, label, radius, cell, true);
  ImGui::PopID();
  return changed;
}

bool knob(App& a, const PluginTarget& t, int param, const char* label, int style, float cell) {
  style = std::clamp(style, 0, 2);
  return knobImpl(a, t, param, label, kKnobRadius[style], cell > 0 ? cell : kKnobCell[style], true);
}

bool knobAt(App& a, const PluginTarget& t, int param, ImVec2 pos, const char* label, int style, float cell) {
  ImVec2 keep = ImGui::GetCursorScreenPos();
  ImGui::SetCursorScreenPos(pos);
  bool r = knob(a, t, param, label, style, cell);
  ImGui::SetCursorScreenPos(keep);
  return r;
}

void beginPanel(const char* title, float width, float height, const char* cap) {
  const auto& P = pal();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.surface800));
  ImGui::PushStyleColor(ImGuiCol_Border, theme::vec(theme::mix(P.surface800, P.text, 0.08f)));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 7);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 6));
  ImGui::BeginChild(title, ImVec2(width, height),
                    ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders | (height <= 0 ? ImGuiChildFlags_AutoResizeY : 0),
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 wp = ImGui::GetWindowPos();
  float w = ImGui::GetWindowSize().x;
  audit::frame(wp, ImVec2(wp.x + w, wp.y + ImGui::GetWindowSize().y), "section");
  if (const skin::Skin* k = skin::active()) {  // plugin skin: section well + caption pill
    ImVec2 ws = ImGui::GetWindowSize();
    skin::well(dl, wp, ImVec2(wp.x + ws.x, wp.y + ws.y), *k, 4);
    std::string tt = title;
    if (size_t h = tt.find("##"); h != std::string::npos) tt.resize(h);
    ImGui::PushFont(app().fontMonoBold, 10.5f);
    float tw = ImGui::CalcTextSize(tt.c_str()).x;
    ImGui::PopFont();
    skin::pill(dl, ImVec2(wp.x + 4, wp.y + 4), ImVec2(wp.x + std::min(w - 4, tw + 24), wp.y + 20), *k, tt.c_str(), 10.5f);
    if (cap && *cap) {
      ImGui::PushFont(app().fontMonoBold, 10.5f);
      ImVec2 cs = ImGui::CalcTextSize(cap);
      dl->AddText(ImVec2(wp.x + w - 10 - cs.x, wp.y + 5), k->textDim, cap);
      ImGui::PopFont();
    }
    ImGui::SetCursorPosY(28);
    return;
  }
  // Title strip (J-93: soft shade, accent tick, title, hairline).
  skin::gradientRect(dl, ImVec2(wp.x + 1, wp.y + 1), ImVec2(wp.x + w - 1, wp.y + 22), theme::mix(P.surface800, P.surface700, 0.75f),
                     theme::mix(P.surface800, P.surface700, 0.35f), 6, ImDrawFlags_RoundCornersTop);
  dl->AddLine(ImVec2(wp.x + 1, wp.y + 22), ImVec2(wp.x + w - 1, wp.y + 22), theme::mix(P.surface800, P.text, 0.06f));
  dl->AddRectFilled(ImVec2(wp.x + 9, wp.y + 7), ImVec2(wp.x + 11, wp.y + 16), P.accent, 1);
  // Title text: strip the "##id" suffix.
  std::string tt = title;
  if (size_t h = tt.find("##"); h != std::string::npos) tt.resize(h);
  ImGui::PushFont(app().fontMonoBold, 10.5f);
  dl->AddText(ImVec2(wp.x + 16, wp.y + 5), P.text, tt.c_str());
  if (cap && *cap) {
    ImVec2 cs = ImGui::CalcTextSize(cap);
    dl->AddText(ImVec2(wp.x + w - 10 - cs.x, wp.y + 5), P.textFaint, cap);
  }
  ImGui::PopFont();
  ImGui::SetCursorPosY(28);
}

void endPanel() {
  ImGui::Dummy(ImVec2(0, 2));
  ImGui::EndChild();
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
}

bool hslider(App& a, const PluginTarget& t, int param, const char* label, float width) {
  const Song& s = a.doc.song();
  const auto& P = pal();
  ParamId pid = t.pid(param);
  auto d = describeParam(s, pid);
  auto v = getParam(s, pid);
  if (!d || !v) return false;
  double val = *v;
  ImGui::PushID(param);
  ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = 22;
  ImGui::InvisibleButton("##hs", ImVec2(width, h));
  bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  bool changed = dragParamTrack(a, pid, *d, val, p.x, width, true);  // J-98: the handle line is drawn at p.x + width * n
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (look::styled()) look::hookInset(dl, p, ImVec2(p.x + width, p.y + h), 4, hov || act ? P.surface700 : theme::mix(P.surface800, P.surface700, 0.5f));  // J-129
  else dl->AddRectFilled(p, ImVec2(p.x + width, p.y + h), hov || act ? P.surface700 : theme::mix(P.surface800, P.surface700, 0.5f), 4);
  float n = static_cast<float>(d->toNormalized(val));
  bool bip = d->min < 0 && d->max > 0;
  float x0 = bip ? p.x + width * static_cast<float>(d->toNormalized(0)) : p.x;
  float xv = p.x + width * n;
  dl->AddRectFilled(ImVec2(std::min(x0, xv), p.y + h - 3), ImVec2(std::max(x0, xv) + 1, p.y + h - 1), P.accent, 1);
  dl->AddRectFilled(ImVec2(p.x, p.y), ImVec2(std::max(p.x + 4, xv), p.y + h - 3), theme::withAlpha(P.text, act ? 0.10f : 0.06f), 4,
                    ImDrawFlags_RoundCornersLeft);
  dl->AddLine(ImVec2(xv, p.y + 3), ImVec2(xv, p.y + h - 1), P.dark ? P.paper : P.text, 2);
  ImGui::PushFont(nullptr, 12.0f);
  dl->AddText(ImVec2(p.x + 7, p.y + 4), P.textDim, label ? label : d->name.c_str());
  ImGui::PopFont();
  std::string vs = d->format(val);
  ImGui::PushFont(a.fontMono, 10.5f);
  ImVec2 ts = ui::TextSizeExact(vs.c_str());
  dl->AddText(ImVec2(p.x + width - ts.x - 7, p.y + 5), P.text, vs.c_str());
  ImGui::PopFont();
  ImGui::PopID();
  return changed;
}

bool vslider(App& a, const PluginTarget& t, int param, const char* label, ImVec2 size) {
  const Song& s = a.doc.song();
  const auto& P = pal();
  ParamId pid = t.pid(param);
  auto d = describeParam(s, pid);
  auto v = getParam(s, pid);
  if (!d || !v) return false;
  double val = *v;
  ImGui::PushID(param);
  ImGui::BeginGroup();
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##vs", size);
  bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  float cx = p.x + size.x * 0.5f, capH = std::min(14.0f, size.x * 0.7f), travel = size.y - capH;
  bool changed = dragParamTrack(a, pid, *d, val, p.y + capH * 0.5f, travel, false);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  float n = static_cast<float>(d->toNormalized(val));
  bool bip = d->min < 0 && d->max > 0;
  if (look::styled()) {  // J-129 control style
    look::Slider ls;
    ls.norm = n, ls.bipolar = bip, ls.vertical = true, ls.state = (hov ? look::Hover : 0) | (act ? look::Active : 0);
    look::slider(dl, p, ImVec2(p.x + size.x, p.y + size.y), ls);
  } else {
  dl->AddRectFilled(ImVec2(cx - 2, p.y + capH * 0.5f), ImVec2(cx + 2, p.y + size.y - capH * 0.5f), P.surface950, 2);
  float y0 = p.y + capH * 0.5f + (1.0f - (bip ? static_cast<float>(d->toNormalized(0)) : 0.0f)) * travel;
  float yv = p.y + capH * 0.5f + (1.0f - n) * travel;
  dl->AddRectFilled(ImVec2(cx - 2, std::min(y0, yv)), ImVec2(cx + 2, std::max(y0, yv)), P.accent, 2);
  if (bip) dl->AddLine(ImVec2(p.x + 2, y0), ImVec2(p.x + size.x - 2, y0), P.lineStrong);
  float yc = p.y + (1.0f - n) * travel;
  dl->AddRectFilled(ImVec2(p.x + 1, yc), ImVec2(p.x + size.x - 1, yc + capH), act ? (P.dark ? P.paper : P.ink) : hov ? P.text : P.textDim, 3);
  dl->AddLine(ImVec2(p.x + 4, yc + capH * 0.5f), ImVec2(p.x + size.x - 4, yc + capH * 0.5f), P.surface900, 2);
  }
  if (label) {
    std::string vs = d->format(val);
    ImGui::PushFont(a.fontMono, 10.0f);
    ImVec2 ts = ui::TextSizeExact(vs.c_str());
    dl->AddText(ImVec2(cx - ts.x * 0.5f, p.y + size.y + 3), P.text, vs.c_str());
    ImGui::PopFont();
    ImGui::PushFont(nullptr, 11.5f);
    ts = ui::TextSizeExact(label);
    dl->AddText(ImVec2(cx - ts.x * 0.5f, p.y + size.y + 16), P.textDim, label);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(size.x, 30));
  }
  ImGui::EndGroup();
  ImGui::PopID();
  return changed;
}

bool led(App& a, const PluginTarget& t, int param, const char* label) {
  const Song& s = a.doc.song();
  const auto& P = pal();
  ParamId pid = t.pid(param);
  auto d = describeParam(s, pid);
  if (!d) return false;
  bool on = getParam(s, pid).value_or(0) >= 0.5;
  const char* lbl = label ? label : d->name.c_str();
  // K-542 (user 2026-12-17): no LED-dot switch: the name, then an [Off | On] pair in one track (the chosen side tinted)
  ImGui::PushID(param);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const ImVec2 ts = ui::TextSizeExact(lbl);
  const float h = 22, segW = std::max(ui::TextSizeExact(i18n::tr("Off")).x, ui::TextSizeExact(i18n::tr("On")).x) + 18;
  const float nameW = ts.x + 10, pairW = segW * 2 + 6;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  bool pressed = ImGui::InvisibleButton("##name", ImVec2(nameW, h));
  pui::nameParamItem(pid);
  bool hov = ImGui::IsItemHovered();
  dl->AddText(ImVec2(p.x, p.y + (h - ts.y) * 0.5f), hov || on ? P.text : P.textDim, lbl);
  const ImVec2 ta(p.x + nameW, p.y), tb(p.x + nameW + pairW, p.y + h);
  ui::face::track(dl, ta, tb, 5);
  for (int i = 0; i < 2; ++i) {
    ImVec2 c0, c1, f0, f1;
    ui::face::segmentRect(ta, tb, 2, i, 0, &c0, &c1);
    ui::face::segmentRect(ta, tb, 2, i, 2, &f0, &f1, 2);
    ImGui::SetCursorScreenPos(c0);
    ImGui::PushID(i);
    if (ImGui::InvisibleButton("##side", ImVec2(c1.x - c0.x, c1.y - c0.y)) && (i == 1) != on) pressed = true;
    pui::nameParamItem(pid, i);
    const bool sh = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    hov = hov || sh;
    const theme::FaceLook l = ui::face::segment(dl, f0, f1, 4, (i == 1) == on, sh, held, false, i == 1 ? P.accent : P.textDim, "pui::led");
    theme::centreText(dl, ImGui::GetFont(), ImGui::GetFontSize(), f0, f1, l.text, i18n::tr(i == 1 ? "On" : "Off"));
    ImGui::PopID();
  }
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(nameW + pairW, h));
  if (pressed) a.doc.setParam(pid, on ? 0 : 1, false);
  if (hov) a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click Off or On)") : i18n::N_("%s: off   (click Off or On)"), {i18n::trParam(d->name)}));
  ImGui::PopID();
  return pressed;
}

bool segmented(App& a, const PluginTarget& t, int param, float width, const char* const* labels, int columns) {
  const Song& s = a.doc.song();
  const auto& P = pal();
  ParamId pid = t.pid(param);
  auto d = describeParam(s, pid);
  if (!d || d->choices.empty()) return false;
  int n = static_cast<int>(d->choices.size());
  int cols = columns > 0 ? std::min(columns, n) : n;
  int cur = static_cast<int>(getParam(s, pid).value_or(0) + 0.5);
  if (width <= 0) {
    float w = 0;
    for (int i = 0; i < n; ++i) w = std::max(w, ImGui::CalcTextSize(labels ? labels[i] : d->choices[static_cast<size_t>(i)].c_str()).x + 16);
    width = w * cols;
  }
  float cw = std::floor(width / cols);
  const float h = 22;
  bool changed = false;
  ImGui::PushID(param);
  ImVec2 p0 = ImGui::GetCursorScreenPos();
  int rows = (n + cols - 1) / cols;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const bool styled = look::styled();  // J-129 control style
  if (styled) look::hookInset(dl, p0, ImVec2(p0.x + cw * cols, p0.y + h * rows), 5, P.surface950);
  else ui::face::track(dl, p0, ImVec2(p0.x + cw * cols, p0.y + h * rows), 5);  // K-542: the one track
  for (int i = 0; i < n; ++i) {
    int r = i / cols, c = i % cols;
    ImVec2 q(p0.x + c * cw, p0.y + r * h);
    ImGui::SetCursorScreenPos(q);
    ImGui::PushID(i);
    const bool pressed = ImGui::InvisibleButton("##seg", ImVec2(cw, h));
    a11yParamItem(pid, i);  // K-475
    if (pressed && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    bool hov = ImGui::IsItemHovered();
    bool on = i == cur;
    const skin::Skin* sk = skin::active();
    ImU32 textCol = 0;
    if (styled) {
      if (on || hov)
        look::hookFace(dl, ImVec2(q.x + 2, q.y + 2), ImVec2(q.x + cw - 2, q.y + h - 2), 4, (on ? look::On : 0) | (hov ? look::Hover : 0), sk ? sk->select : P.hot, false);
      textCol = on ? P.hot : hov ? P.text : P.textDim;
      togglelog::note("pui::segmented", on, false, false, true);
    } else {
      // K-542: the chosen segment is the soft tint of the accent (a plugin skin's select colour), its label in the accent
      const theme::FaceLook l = ui::face::segment(dl, ImVec2(q.x + 2, q.y + 2), ImVec2(q.x + cw - 2, q.y + h - 2), 4, on, hov, false, false,
                                                  sk ? sk->select : 0, "pui::segmented");
      textCol = l.text;
    }
    const char* lbl = labels ? labels[i] : d->choices[static_cast<size_t>(i)].c_str();
    ImVec2 ts = ui::TextSizeExact(lbl);
    dl->PushClipRect(q, ImVec2(q.x + cw, q.y + h), true);
    dl->AddText(ImVec2(q.x + std::max(3.0f, (cw - ts.x) * 0.5f), q.y + (h - ts.y) * 0.5f), textCol, lbl);
    dl->PopClipRect();
    if (hov) a.setHint(std::string(i18n::trParam(d->name)) + ": " + i18n::tr(d->choices[static_cast<size_t>(i)].c_str()));
    ImGui::PopID();
  }
  ImGui::SetCursorScreenPos(p0);
  ImGui::Dummy(ImVec2(cw * cols, h * rows));
  ImGui::PopID();
  return changed;
}

bool combo(App& a, const PluginTarget& t, int param, float width, const char* label) {
  const Song& s = a.doc.song();
  ParamId pid = t.pid(param);
  auto d = describeParam(s, pid);
  if (!d || d->choices.empty()) return false;
  int cur = static_cast<int>(getParam(s, pid).value_or(0) + 0.5);
  bool changed = false;
  ImGui::PushID(param);
  if (label) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(pal().textDim), "%s", label);
    ImGui::SameLine(0, 6);
  }
  if (ui::BeginCombo("##c", d->choices[static_cast<size_t>(gl::clampSafe(cur, 0, static_cast<int>(d->choices.size()) - 1))].c_str(), width)) {
    for (size_t i = 0; i < d->choices.size(); ++i)
      if (ImGui::Selectable(d->choices[i].c_str(), static_cast<int>(i) == cur)) {
        a.doc.setParam(pid, static_cast<double>(i), false);
        changed = true;
      }
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered()) a.setHint(std::string(i18n::trParam(d->name)) + ": " + d->format(cur));
  ImGui::PopID();
  return changed;
}

bool stepper(App& a, const PluginTarget& t, int param, float width, const char* label) {
  const Song& s = a.doc.song();
  const auto& P = pal();
  ParamId pid = t.pid(param);
  auto d = describeParam(s, pid);
  auto v = getParam(s, pid);
  if (!d || !v) return false;
  double val = *v;
  bool changed = false;
  ImGui::PushID(param);
  if (label) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "%s", label);
    ImGui::SameLine(0, 6);
  }
  ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = 22;
  ImGui::InvisibleButton("##st", ImVec2(width, h));
  a11yParamItem(pid, -1);  // K-475
  bool hov = ImGui::IsItemHovered();
  ImGuiIO& io = ImGui::GetIO();
  double step = d->kind == ParamKind::Choice || d->max - d->min >= 4 ? 1.0 : (d->max - d->min) / 20.0;
  if (ImGui::IsItemClicked()) {
    double nv = d->clamp(val + (io.MousePos.x < p.x + width * 0.5f ? -step : step));
    if (nv != val) a.doc.setParam(pid, nv, false), changed = true;
  }
  if (hov && io.MouseWheel != 0) {
    double nv = d->clamp(val + (io.MouseWheel > 0 ? step : -step));
    if (nv != val) a.doc.setParam(pid, nv, false), changed = true;
  }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, ImVec2(p.x + width, p.y + h), hov ? P.surface700 : P.surface950, 4);
  ui::drawIcon(dl, ui::Icon::Left, ImVec2(p.x + 9, p.y + h * 0.5f), 9, P.textDim);
  ui::drawIcon(dl, ui::Icon::Right, ImVec2(p.x + width - 9, p.y + h * 0.5f), 9, P.textDim);
  std::string vs = d->format(val);
  ImGui::PushFont(a.fontMono, 11.0f);
  ImVec2 ts = ui::TextSizeExact(vs.c_str());
  dl->AddText(ImVec2(p.x + (width - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f), P.text, vs.c_str());
  ImGui::PopFont();
  if (hov) a.setHint(keycaps::fill(i18n::N_("%s: %s   (click left/right or wheel)"), {i18n::trParam(d->name), vs}));
  ImGui::PopID();
  return changed;
}

void displayFrame(ImDrawList* dl, ImVec2 p0, ImVec2 p1) {
  audit::frame(p0, p1, "display");
  if (look::styled()) return look::hookWell(dl, p0, p1, 0);  // J-129 control style
  const auto& P = pal();
  skin::gradientRect(dl, p0, p1, theme::mix(P.surface950, P.surface900, 0.15f), P.surface950, 6);
  dl->AddLine(ImVec2(p0.x + 6, p0.y + 1), ImVec2(p1.x - 6, p0.y + 1), IM_COL32(0, 0, 0, 50), 1.0f);
  dl->AddRect(p0, p1, theme::mix(P.surface950, P.text, 0.10f), 6, 0, 1.0f);
}

void drawGrid(ImDrawList* dl, ImVec2 p0, ImVec2 p1, int cols, int rows, bool centreLines) {
  const auto& P = pal();
  for (int c = 1; c < cols; ++c) {
    float x = p0.x + (p1.x - p0.x) * c / cols;
    bool mid = centreLines && c * 2 == cols;
    dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), mid ? P.gridBar : P.gridStep);
  }
  for (int r = 1; r < rows; ++r) {
    float y = p0.y + (p1.y - p0.y) * r / rows;
    bool mid = centreLines && r * 2 == rows;
    dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), mid ? P.gridBar : P.gridStep);
  }
}

void levelMeter(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float db, bool reduction, float rangeDb) {
  colourlog::keep(p0, p1, "meter");
  if (look::styled()) {  // J-129 control style
    look::Meter m;
    m.reduction = reduction, m.l = reduction ? std::clamp(-db / rangeDb, 0.0f, 1.0f) : look::dbNorm(db, rangeDb);
    look::meter(dl, p0, p1, m);
    return;
  }
  const auto& P = pal();
  dl->AddRectFilled(p0, p1, P.surface950, 3);
  float h = p1.y - p0.y - 2;
  if (reduction) {
    float f = std::clamp(-db / rangeDb, 0.0f, 1.0f);
    if (f > 0) dl->AddRectFilled(ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x - 1, p0.y + 1 + f * h), P.danger, 2);
  } else {
    float f = std::clamp((db + rangeDb) / rangeDb, 0.0f, 1.0f);
    ImU32 c = db > -0.5f ? P.danger : db > -9 ? P.meterHigh : P.meterLow;
    if (f > 0) dl->AddRectFilled(ImVec2(p0.x + 1, p1.y - 1 - f * h), ImVec2(p1.x - 1, p1.y - 1), c, 2);
  }
}

void caption(const char* text) {
  ImGui::PushFont(app().fontMono, 10.5f);
  ImGui::TextColored(theme::vec(pal().textFaint), "%s", text);
  ImGui::PopFont();
}

bool parseValue(const ParamDesc& d, const std::string& text, double& out) {
  return paramtext::parse(d, text, out);  // K-311: one reading of typed values everywhere
}

bool knobInline(App& a, const PluginTarget& t, int param, const char* label, float width, float radius) {
  const Song& s = a.doc.song();
  auto d = describeParam(s, t.pid(param));
  auto v = getParam(s, t.pid(param));
  if (!d || !v) return false;
  ImGui::PushID(param + 50000);
  ImGui::BeginGroup();
  ImVec2 p = ImGui::GetCursorScreenPos();
  radius = ui::KnobRadius(radius);  // GitHub #91 (the text starts after the drawn knob)
  bool ch = knobImpl(a, t, param, nullptr, radius, radius * 2, false);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  float tx = p.x + radius * 2 + 8;
  dl->PushClipRect(ImVec2(tx, p.y - 2), ImVec2(p.x + width, p.y + radius * 2 + 4), true);
  ImGui::PushFont(nullptr, 12.0f);
  dl->AddText(ImVec2(tx, p.y + radius - 15), pal().textDim, label ? label : d->name.c_str());
  ImGui::PopFont();
  std::string vs = d->format(*getParam(s, t.pid(param)));
  ImGui::PushFont(a.fontMono, 11.0f);
  dl->AddText(ImVec2(tx, p.y + radius + 1), pal().text, vs.c_str());
  ImGui::PopFont();
  dl->PopClipRect();
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(width, radius * 2 + 2));
  ImGui::EndGroup();
  ImGui::PopID();
  return ch;
}

namespace {
struct HistoryBuf {
  static constexpr int kLen = 300;
  float v[4][kLen];
  int head = 0, lastFrame = -1;
  bool used[4] = {false, false, false, false};
  HistoryBuf() {
    for (auto& lane : v)
      for (float& x : lane) x = -120.f;
  }
};
std::map<uint64_t, HistoryBuf> histories;
}  // namespace

void historyPush(uint64_t key, int lane, float value) {
  HistoryBuf& h = histories[key];
  int frame = ImGui::GetFrameCount();
  if (frame != h.lastFrame) {
    h.lastFrame = frame;
    h.head = (h.head + 1) % HistoryBuf::kLen;
    for (auto& l : h.v) l[h.head] = -120.f;
  }
  lane = std::clamp(lane, 0, 3);
  h.used[lane] = true;
  h.v[lane][h.head] = value;
}

void historyDraw(ImDrawList* dl, ImVec2 p0, ImVec2 p1, uint64_t key, float lo, float hi) {
  const auto& P = pal();
  auto it = histories.find(key);
  if (it == histories.end()) return;
  const HistoryBuf& h = it->second;
  const int L = HistoryBuf::kLen;
  float w = p1.x - p0.x, ht = p1.y - p0.y;
  ImU32 cols[4] = {P.dark ? P.paper : P.text, theme::withAlpha(P.text, 0.45f), P.danger, P.accent};
  ImVec2 pts[HistoryBuf::kLen];
  for (int lane = 0; lane < 4; ++lane) {
    if (!h.used[lane]) continue;
    for (int i = 0; i < L; ++i) {
      int idx = (h.head + 1 + i) % L;
      float v = h.v[lane][idx];
      if (lane == 2 && v <= -119.f) v = 0;  // no data yet: no reduction
      float y;
      if (lane == 2)  // reduction: grows down from the top
        y = p0.y + std::clamp(-v / (hi - lo), 0.0f, 1.0f) * ht;
      else
        y = p1.y - std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f) * ht;
      pts[i] = ImVec2(p0.x + w * i / (L - 1), y);
    }
    if (lane == 0 || lane == 1) {
      for (int i = 0; i + 1 < L; ++i) {
        ImVec2 q[4] = {pts[i], pts[i + 1], ImVec2(pts[i + 1].x, p1.y), ImVec2(pts[i].x, p1.y)};
        dl->AddConvexPolyFilled(q, 4, theme::withAlpha(cols[lane], lane == 0 ? 0.10f : 0.06f));
      }
    }
    dl->AddPolyline(pts, L, cols[lane], 0, lane == 2 ? 1.5f : 1.2f);
  }
}

void setParamValue(App& a, const PluginTarget& t, int param, double value, bool merge) { a.doc.setParam(t.pid(param), value, merge); }

double paramValue(App& a, const PluginTarget& t, int param) { return getParam(a.doc.song(), t.pid(param)).value_or(0.0); }


}  // namespace pui

// -------------------------------------------------------------------- body

static void drawPluginBodyIn(App& a, const PluginTarget& t, float width);

void drawPluginBody(App& a, const PluginTarget& t, float width) {
  const layoutui::BaseStyleScope own;  // K-112: every editor keeps its own look in every layout
  edzoomui::markBody(width);  // K-147: the fit report measures the editor from here ...
  const PluginInfo* info = t.info(a.doc);
  if (info && urlimportui::pluginLoadsAudio(info->type) && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
    urlimportui::noteFocusedPlugin(t);
  const bool native = info && !isHostedType(info->type);  // K-311: Gridline's own editors
  if (native) typein::begin(a);
  const int inkFrom = native ? skin::light::inkPassBegin() : -1;  // K-457: Light text pass over the editor
  // B2: the host's header (or the device card) names the plugin, so a title band draws no name; a band
  // that carries nothing else is left out of the editor's canvas (the first one it begins).
  ++gBodyDepth;
  gBandCrop = 0;
  if (native) {
    const auto it = gBandRight.find(info->type);
    if (it != gBandRight.end() && it->second <= 0) gBandCrop = 40.0f;
  }
  drawPluginBodyIn(a, t, width);
  gBandCrop = 0;
  --gBodyDepth;
  if (native) typein::end(a);  // the type-in menu of every control that has none of its own
  if (inkFrom >= 0) skin::light::inkPassEnd(inkFrom);
  edzoomui::markBodyEnd();  // ... to here
}

static void drawPluginBodyIn(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc);
  const PluginInfo* info = t.info(a.doc);
  if (!info) {
    // Q-14: missing or unscanned hosted plugins render their placeholder card instead of nothing.
#ifndef GRIDLINE_PLUGIN_SHELL  // K-484: a single-plugin file hosts no other plugins
    if (st && isHostedType(st->type)) {
      skin::resetFrames();  // Q-7: panels of this editor only
      drawHostedEditor(a, t, width);
    } else
#endif
    if (st && !st->type.empty()) {
      // A built-in plugin this version does not offer (a newer or a development build saved it): a
      // placeholder, its saved settings kept untouched so a version that has it opens it again.
      ImGui::TextColored(theme::vec(pal().textDim), "%s", st->type.c_str());
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(120.0f, width - 16.0f));
      ImGui::TextWrapped("%s", i18n::tr("This plugin is not available in this version of Gridline. Its settings are kept in the project."));
      ImGui::PopTextWrapPos();
    }
    return;
  }
  skin::resetFrames();  // Q-7: panels of this editor only
#ifndef GRIDLINE_PLUGIN_SHELL
  if (isHostedType(info->type)) {  // third-party plugin: editor button + parameter list
    if (hostedui::showsInterfaceInside(a, t)) {  // 0.7.8: its own interface, inside Gridline
      collabui::pluginStrip(a, t, width);  // k078-collabplug: who lacks it, who is in it
      hostedui::drawDockedInterface(a, t, width);
      return;
    }
    drawHostedEditor(a, t, width);
    return;
  }
#endif
  if (drawCustomEditor(a, t, width)) return;
  // Generic: choices first, then a knob grid inside one section.
  pui::beginSection("PARAMETERS", width);
  float x0 = ImGui::GetCursorPosX();
  float used = 0;
  for (size_t k = 0; k < info->params.size(); ++k) {
    const ParamDesc& d = info->params[k];
    if (!d.listed()) continue;  // K-535: no control (A10: nor the editor's own view)
    if (d.kind == ParamKind::Choice) {
      ImGui::TextDisabled("%s", d.name.c_str());
      pui::choiceButtons(a, t, static_cast<int>(k));
    }
  }
  for (size_t k = 0; k < info->params.size(); ++k) {
    const ParamDesc& d = info->params[k];
    if (d.kind == ParamKind::Choice || !d.listed()) continue;  // K-535: hidden slots are no controls (A10: nor views)
    if (used > 0 && used + 70 > width - 20) {
      used = 0;
    } else if (used > 0) {
      ImGui::SameLine(0, 0);
    }
    if (d.kind == ParamKind::Toggle) {
      ImGui::BeginGroup();
      ImGui::Dummy(ImVec2(0, 8));
      pui::toggleButton(a, t, static_cast<int>(k));
      ImGui::EndGroup();
      used += ImGui::GetItemRectSize().x + 6;
      continue;
    }
    pui::knobCell(a, t, static_cast<int>(k), nullptr, 70);
    used += 70;
  }
  (void)x0;
  pui::endSection();
}

}  // namespace gl
