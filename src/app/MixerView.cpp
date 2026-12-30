// Gridline — mixer: toolbar (layout, rows, meters, views), strips (master,
// docked and wrapped inserts, groups, extended slot lists, waveforms,
// routing arrows with send knobs), selected-track inspector with effect
// slots, sends and strip switches, routing overview and the effect editor.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include "PluginIcons.h"
#include "MacroUi.h"
#include "LayoutStyleUi.h"
#include "EditorZoomUi.h"
#include "../packs/PacksUi.h"
#include "CollabUi.h"
#include "CollabChatUi.h"
#include "CursorAnchor.h"
#include "../core/I18n.h"
#include "../core/Platform.h"
#include "ExportUi.h"
#include "GamepadUi.h"
#include "Keys.h"
#include "MixerMeters.h"
#include "StageView.h"
#include "../core/StageRoomOps.h"
#include "../core/GroupBus.h"
#include "Look.h"
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "FreezeUi.h"
#include "App.h"
#include "AudioRecordUi.h"
#include "Theme.h"
#include "TrackerPages.h"
#include "Widgets.h"
#include "PluginUI.h"
#include "Windows.h"
#include "ContextMenus.h"
#include "PluginFavsUi.h"
#include "../host/CrossFormat.h"
#include "../host/HostedPlugins.h"
#include "../host/PluginScan.h"
#include "HostedUi.h"
#include "TrackIcons.h"
#include "../core/MixerLayout.h"
#include "../core/XmCompat.h"
#include "LayoutParts.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "LiveLook.h"
#include "LogicPlugins.h"
#include "../core/LevelMeter.h"
#include "../core/MixerOps.h"
#include "../core/MixerHide.h"
#include "MixerHideUi.h"
#include "../core/TrackOrder.h"
#include "../core/WindowPlacement.h"
#include "../core/PluginStandIn.h"
#include "../core/WheelRoute.h"
#include "../core/WavWriter.h"
#include "../engine/Render.h"
#include "BrowserUi.h"
#include "../engine/StripEq.h"
#include "../core/SmoothSnap.h"
#include "SmoothScrollUi.h"
#include "Viewports.h"
#include "HostedBodies.h"
#include "NoteRefs.h"

namespace gl {

using theme::pal;

namespace {
float gMixerStripsScroll = 0;     // J-83 dev check: the strips pane's scroll as drawn last
float gMixerStripsScrollX = 0;
bool gMixerWheelScrolls = false;  // J-83: the plain wheel scrolls the mixer (thin layout / setting)
struct MixerDevRect {
  ImVec2 a, b;
  int frame = -1;
};
std::map<std::string, MixerDevRect> gMixerDevRects;  // strip headers and menu rows as drawn last ("mixer" dev dump)
// GitHub #46: strips dragged by their name plate to a new place. The press is seen while the strip
// draws; once the pointer moves the selected strips go along, an insertion line shows where they
// land (after the strips are drawn, from their rectangles), Esc or a right-click cancels and the
// release moves them (one undo step, core/TrackOrder.h).
struct StripRect {
  size_t i;
  ImVec2 a, b;
};
std::vector<StripRect> gStripRects;  // the strips drawn this frame (mixer index, screen rectangle)
struct StripDrag {
  ObjectId pressed = kNoId;  // the strip whose plate was pressed
  ImVec2 at;                 // where
  bool active = false, cancelled = false;
  std::vector<ObjectId> ids;  // what moves (mixer order)
  int before = -1;            // drop point: before mixer index (-1: none)
  int dock = trackorder::kKeepDock;
};
StripDrag gStripDrag;
}  // namespace
std::string mixerDragDev() {
  const StripDrag& d = gStripDrag;
  char b[96];
  std::snprintf(b, sizeof b, "stripdrag active %d cancelled %d before %d dock %d moving %zu", d.active ? 1 : 0, d.cancelled ? 1 : 0, d.before,
                d.dock == trackorder::kKeepDock ? 9 : d.dock, d.ids.size());
  std::string out = b;
  out += "\n  strips";  // K-224: the strips drawn last frame (mixer indexes), so a test sees the room filter
  for (size_t k = 0; k < gStripRects.size(); ++k) out += (k ? "," : " ") + std::to_string(gStripRects[k].i);
  for (const StripRect& r : gStripRects) {
    std::snprintf(b, sizeof b, "\n  srect %zu %.0f %.0f %.0f %.0f", r.i, static_cast<double>(r.a.x), static_cast<double>(r.a.y), static_cast<double>(r.b.x),
                  static_cast<double>(r.b.y));
    out += b;
  }
  return out;
}
float mixerStripsScrollY() { return gMixerStripsScroll; }
float mixerStripsScrollX() { return gMixerStripsScrollX; }
bool mixerWheelScrolls() { return gMixerWheelScrolls; }
void devMenuItem(const std::string& name) {
  gMixerDevRects[name] = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetFrameCount()};
}
void devMenuRects() {
  for (const auto& [name, r] : gMixerDevRects)
    if (r.frame >= ImGui::GetFrameCount() - 2)
      std::printf("  rect %s %.1f %.1f %.1f %.1f\n", name.c_str(), static_cast<double>(r.a.x), static_cast<double>(r.a.y),
                  static_cast<double>(r.b.x), static_cast<double>(r.b.y));
}

// Generic parameter panel used by effects and instruments: knobs for
// continuous values, segmented buttons for choices, toggles for switches.
void pluginParamGrid(App& a, const PluginInfo& info, const std::function<ParamId(int)>& pidOf, float width) {
  const Song& s = a.doc.song();
  const float cell = 74.0f;
  int perRow = std::max(1, static_cast<int>(width / cell));
  int col = 0;
  for (size_t k = 0; k < info.params.size(); ++k) {
    const ParamDesc& d = info.params[k];
    ParamId pid = pidOf(static_cast<int>(k));
    ImGui::PushID(static_cast<int>(k));
    if (d.kind == ParamKind::Choice) {
      if (col) ImGui::NewLine();
      col = 0;
      ui::Label(d.name.c_str());
      int cur = static_cast<int>(getParam(s, pid).value_or(0) + 0.5);
      if (d.choices.size() <= 6) {
        for (size_t i = 0; i < d.choices.size(); ++i) {
          if (i) ImGui::SameLine(0, 2);
          if (ui::TextButton(d.choices[i].c_str(), static_cast<int>(i) == cur)) a.doc.setParam(pid, static_cast<double>(i), false);
        }
      } else {
        if (ui::BeginCombo("##c", d.format(cur).c_str(), 160)) {
          for (size_t i = 0; i < d.choices.size(); ++i)
            if (ImGui::Selectable(d.choices[i].c_str(), static_cast<int>(i) == cur)) a.doc.setParam(pid, static_cast<double>(i), false);
          ImGui::EndCombo();
        }
      }
      ImGui::PopID();
      continue;
    }
    if (col > 0) ImGui::SameLine(0, 0);
    ImGui::BeginGroup();
    float x = ImGui::GetCursorPosX();
    if (d.kind == ParamKind::Toggle) {
      bool on = getParam(s, pid).value_or(0) >= 0.5;
      ImGui::SetCursorPosX(x + 4);
      ImGui::Dummy(ImVec2(0, 4));
      ImGui::SetCursorPosX(x + 4);
      if (ui::TextButton(on ? "On" : "Off", on, cell - 12)) a.doc.setParam(pid, on ? 0 : 1, false);
      ImGui::SetCursorPosX(x + 2);
      ImGui::PushFont(nullptr, ImGui::GetFontSize() * 0.85f);
      ImGui::TextColored(theme::vec(pal().textDim), "%s", d.name.c_str());
      ImGui::PopFont();
    } else {
      ImGui::SetCursorPosX(x + (cell - 36) * 0.5f);
      bool bip = d.min < 0 && d.max > 0;
      ui::ParamKnob("k", pid, 18.0f, nullptr, bip);
      std::string v = getParam(s, pid) ? d.format(pui::shownValue(a, pid, *getParam(s, pid))) : "";  // K-446: as the knob shows it
      ImGui::PushFont(a.fontMono, 10.5f);
      ImVec2 ts = ImGui::CalcTextSize(v.c_str());
      ImGui::SetCursorPosX(x + (cell - ts.x) * 0.5f);
      ImGui::TextColored(theme::vec(pal().text), "%s", v.c_str());
      ImGui::PopFont();
      ImGui::PushFont(nullptr, ImGui::GetFontSize() * 0.85f);
      ts = ImGui::CalcTextSize(d.name.c_str());
      ImGui::SetCursorPosX(x + std::max(0.0f, (cell - ts.x) * 0.5f));
      ImGui::TextColored(theme::vec(pal().textDim), "%s", d.name.c_str());
      ImGui::PopFont();
    }
    ImGui::SetCursorPosX(x);
    ImGui::Dummy(ImVec2(cell, 0));
    ImGui::EndGroup();
    col = (col + 1) % perRow;
    ImGui::PopID();
  }
}


namespace {

// Small square toggle used for mute / solo on the strips.
bool stripToggle(const char* id, const char* label, bool on, ImU32 onCol, ImVec2 size, const char* hint) {
  const auto& P = pal();
  ImVec2 p = ImGui::GetCursorScreenPos();
  bool r = ImGui::InvisibleButton(id, size);
  bool hov = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImU32 bg = on ? onCol : hov ? P.surface600 : P.surface900;
  dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), bg, theme::kRadiusSm);
  if (!on) dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), P.line, theme::kRadiusSm);
  App& a = app();
  ImVec2 ts = a.fontBold->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, label);
  dl->AddText(a.fontBold, theme::kFontLabel, ImVec2(std::round(p.x + (size.x - ts.x) * 0.5f), std::round(p.y + (size.y - ts.y) * 0.5f)),
              on ? theme::contrastText(onCol) : hov ? P.text : P.textDim, label);
  ui::Hint(hint);
  ui::Tooltip(hint);
  return r;
}

// Effect picker list (categories as small labels). K-16: the favourites (built-in and
// installed) in their own group at the top, then the categories, then the installed
// effects; every row has a star (hover shows it, favourites keep it lit).
void effectList(App& a, ObjectId track, int slot, const std::string& current) {
  auto pick = [&a, track, slot](const std::string& type) {
    std::string xmWhy;
    if (!type.empty() && !xm::canAddMixerEffect(a.doc.song(), &xmWhy)) {
      a.notify(xmWhy, true);
      return;
    }
    if (a.doc.setSlotPlugin(track, slot, type)) pui::pluginReplaced(PluginTarget{track, slot});  // J-213
    a.fxEditor = {track, slot};
  };
  if (favui::searchField(PluginKind::Effect, pick, current)) return;  // typing lists the matching effects
  if (ImGui::Selectable(i18n::tr("(empty)"), current.empty())) a.doc.setSlotPlugin(track, slot, "");
  const auto favs = favui::favouritesOfKind(PluginKind::Effect);
  if (!favs.empty()) {
    ImGui::Spacing();
    ui::Label(i18n::tr("Favourites"));
    ImGui::PushID("favs");  // a favourite is also listed under its category
    for (const PluginInfo* p : favs)
      if (favui::pickerRow(*p, p->type == current)) pick(p->type);
    ImGui::PopID();
  }
  // Each category once (catalogGroups): walking the catalogue and starting a heading whenever the
  // category changed showed a second heading for the pack effects that come after the core ones.
  for (const CatalogGroup& g : catalogGroups(PluginKind::Effect)) {
    ImGui::Spacing();
    ui::Label(g.category.c_str());
    for (const PluginInfo* p : g.items)
      if (favui::pickerRow(*p, p->type == current)) pick(p->type);
  }
  const auto inst = favui::installedOfKind(PluginKind::Effect);
  if (!inst.empty()) {
    ImGui::Spacing();
    ui::Label(i18n::tr("Installed"));
    for (const PluginInfo* p : inst) {
      std::string fmt, uid;
      const host::Format* f = host::splitType(p->type, fmt, uid) ? host::findFormat(fmt) : nullptr;
      if (favui::pickerRow(*p, p->type == current, f ? f->label : nullptr)) pick(p->type);
    }
  }
}

// The width the effect list needs so nothing in it is cut off: the longest row (name, format
// label, star), the group headings and the search field, plus the window padding and room for its
// scrollbar. Measured with the current font (the popup's).
float effectListWidth(App& a) {
  const ImGuiStyle& st = ImGui::GetStyle();
  const float starW = std::round(ImGui::GetTextLineHeight() + theme::kS2);
  float w = 220.0f;  // the search field's own minimum (favui::searchField)
  auto row = [&](const PluginInfo& p, const char* detail) {
    float r = ImGui::CalcTextSize(p.name.c_str()).x + starW + theme::kS2;
    if (detail && *detail) r += a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, detail).x + theme::kS4;
    w = std::max(w, r);
  };
  auto heading = [&](const char* t) {
    w = std::max(w, a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, t).x);
    w = std::max(w, ImGui::CalcTextSize(ui::SectionHeading(t).c_str()).x);  // (Smooth's forms draw headings in sentence case)
  };
  heading(i18n::tr("Favourites"));
  for (const PluginInfo* p : favui::favouritesOfKind(PluginKind::Effect)) row(*p, nullptr);
  for (const CatalogGroup& g : catalogGroups(PluginKind::Effect)) {
    heading(g.category.c_str());
    for (const PluginInfo* p : g.items) row(*p, nullptr);
  }
  heading(i18n::tr("Installed"));
  for (const PluginInfo* p : favui::installedOfKind(PluginKind::Effect)) {
    std::string fmt, uid;
    const host::Format* f = host::splitType(p->type, fmt, uid) ? host::findFormat(fmt) : nullptr;
    row(*p, f ? f->label : nullptr);
  }
  return std::ceil(w + 2 * st.WindowPadding.x + st.ScrollbarSize + 2 * st.WindowBorderSize);
}

namespace {
// Dev ("slotpick"): the effect picker popup drawn last.
struct SlotPickDev {
  int frame = -1;
  ImVec2 anchor0{}, anchor1{}, pos{}, size{}, bound0{}, bound1{}, bar0{}, bar1{};
  float need = 0, scrollY = 0, scrollMax = 0;
  bool bar = false, up = false, left = false;
} gSlotPickDev;
}  // namespace

// A slot's effect picker (user 0.7.8: on a narrow strip or a thin mixer the list took the slot's
// width, so its right side and scrollbar were cut off). The popup has its own width (the list's
// widest row, never the slot's), opens below the slot (above it when there is more room there),
// right-aligned to the slot when it would run past the window's right edge, and never leaves the
// window: taller lists scroll inside it with a whole scrollbar.
void pickerPopup(App& a, const char* id, ImVec2 a0, ImVec2 a1, ObjectId track, int slot, const std::string& current) {
  if (!ImGui::IsPopupOpen(id)) return;
  ImGuiViewport* vp = ImGui::GetWindowViewport();
  const float m = theme::kS1;
  const ImVec2 b0(vp->WorkPos.x + m, vp->WorkPos.y + m), b1(vp->WorkPos.x + vp->WorkSize.x - m, vp->WorkPos.y + vp->WorkSize.y - m);
  const float need = effectListWidth(a);
  const float w = std::max(1.0f, std::min(std::max(need, a1.x - a0.x), b1.x - b0.x));  // never narrower than a wide slot
  // Its height when last laid out (the list's whole height while it fits), for the side it opens on.
  float h = 460.0f;
  const ImGuiID pid = ImGui::GetID(id);
  for (const ImGuiPopupData& pd : GImGui->OpenPopupStack)
    if (pd.PopupId == pid && pd.Window && pd.Window->WasActive) h = std::min(h, pd.Window->ContentSizeIdeal.y + 2 * ImGui::GetStyle().WindowPadding.y);
  const float below = b1.y - a1.y, above = a0.y - b0.y;
  // The side is chosen when it opens and kept while it stays open (typing a search shortens the list:
  // it must not jump to the other side of the slot).
  static struct {
    ImGuiID id = 0;
    int frame = -1;
    bool up = false;
  } side;
  const int now = ImGui::GetFrameCount();
  if (side.id != pid || side.frame < now - 1) side.up = below < h && above > below;
  side.id = pid, side.frame = now;
  const bool up = side.up;
  const float maxH = std::max(80.0f, std::min(460.0f, up ? above : below));
  float x = a0.x;
  const bool left = x + w > b1.x;
  if (left) x = a1.x - w;  // flipped: its right edge on the slot's
  x = std::clamp(x, b0.x, std::max(b0.x, b1.x - w));
  ImGui::SetNextWindowPos(ImVec2(std::round(x), std::round(up ? a0.y : a1.y)), ImGuiCond_Always, ImVec2(0.0f, up ? 1.0f : 0.0f));
  ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0), ImVec2(w, maxH));
  if (!ImGui::BeginPopup(id)) return;
  effectList(a, track, slot, current);
  ImGuiWindow* win = ImGui::GetCurrentWindow();
  SlotPickDev& d = gSlotPickDev;
  d.frame = ImGui::GetFrameCount();
  d.anchor0 = a0, d.anchor1 = a1, d.pos = win->Pos, d.size = win->Size, d.bound0 = b0, d.bound1 = b1;
  d.need = need, d.up = up, d.left = left;
  d.bar = win->ScrollbarY;
  const ImRect sb = d.bar ? ImGui::GetWindowScrollbarRect(win, ImGuiAxis_Y) : ImRect();
  d.bar0 = sb.Min, d.bar1 = sb.Max;
  d.scrollY = win->Scroll.y, d.scrollMax = win->ScrollMax.y;
  ImGui::EndPopup();
}

std::string slotPickReport() {
  const SlotPickDev& d = gSlotPickDev;
  int effects = 0;  // effects in every slot of the song (a pick adds one)
  for (const MixerTrack& t : app().doc.song().mixer)
    for (const EffectSlot& e : t.slots) effects += e.plugin.type.empty() ? 0 : 1;
  char b[480];
  std::snprintf(b, sizeof b,
                "slotpick frame %d anchor %.0f %.0f %.0f %.0f popup %.0f %.0f %.0f %.0f need %.0f bounds %.0f %.0f %.0f %.0f bar %d %.0f %.0f %.0f %.0f "
                "scroll %.0f of %.0f up %d left %d open %d effects %d\n",
                d.frame, d.anchor0.x, d.anchor0.y, d.anchor1.x, d.anchor1.y, d.pos.x, d.pos.y, d.pos.x + d.size.x, d.pos.y + d.size.y, d.need, d.bound0.x,
                d.bound0.y, d.bound1.x, d.bound1.y, d.bar ? 1 : 0, d.bar0.x, d.bar0.y, d.bar1.x, d.bar1.y, d.scrollY, d.scrollMax, d.up ? 1 : 0,
                d.left ? 1 : 0, d.frame >= ImGui::GetFrameCount() - 1 ? 1 : 0, effects);
  return b;
}

// Compiled mixer track (latencies) of the running program, or nullptr.
const ProgMixer* progMixer(App& a, ObjectId id) {
  const auto& prog = a.engine.program();
  if (!prog) return nullptr;
  for (const auto& m : prog->mixer)
    if (m.id == id) return &m;
  return nullptr;
}

// "2.9ms" / "12ms" for a latency in samples.
std::string latencyLabel(int samples, double sr) {
  char b[24];
  const double ms = 1000.0 * samples / std::max(1.0, sr);
  std::snprintf(b, sizeof b, ms < 9.95 ? "%.1fms" : "%.0fms", ms);
  return b;
}

// Drag payload of an effect slot (inspector rows and extended strips).
struct SlotDrag {
  ObjectId track;
  int slot;
};

// Q-8: wheel reorder state. `slotWheel`: the effect the last notch moved and
// where the pointer was (it stays the target while the pointer rests);
// `slotGlide`: the last move, for drawing the rows gliding into place.
struct SlotWheel {
  ObjectId track = kNoId;
  int slot = -1;
  ImVec2 at;
  double time = 0;
  float acc = 0;  // trackpad deltas: one move per whole notch
};
SlotWheel slotWheel;
struct SlotGlide {
  ObjectId track = kNoId;
  int from = 0, to = 0;
  double t0 = -1;
};
SlotGlide slotGlide;

void wheelSlot(App& a, ObjectId track, int slot, const ImGuiIO& io) {
  if (slotWheel.track != track || slotWheel.slot != slot) slotWheel.acc = 0;
  slotWheel.acc += io.MouseWheel;
  const int notches = static_cast<int>(slotWheel.acc);
  if (notches == 0) {
    slotWheel.track = track, slotWheel.slot = slot, slotWheel.at = io.MousePos, slotWheel.time = ImGui::GetTime();
    return;
  }
  slotWheel.acc -= static_cast<float>(notches);
  const int to = mixops::stepSlot(a.doc, track, slot, -notches);  // wheel up = up the chain
  if (to != slot) {
    if (a.fxEditor == std::make_pair(track, slot)) a.fxEditor.second = to;
    slotGlide = SlotGlide{track, slot, to, ImGui::GetTime()};
    a.setHint(i18n::tr("Effect moved (wheel over a slot moves its effect)"));
  }
  slotWheel = SlotWheel{track, to, io.MousePos, ImGui::GetTime(), slotWheel.acc};
}

// Drawn offset (in rows) of slot `k` while the last move glides into place.
float slotGlideOffset(ObjectId track, int k) {
  if (slotGlide.track != track || slotGlide.t0 < 0 || !scrollui::smoothSnap()) return 0;
  const double dt = ImGui::GetTime() - slotGlide.t0;
  if (dt > smooth::settleTime() * 2) return 0;
  const int f = slotGlide.from, t = slotGlide.to;
  int prev = k;  // where slot k's content was drawn before the move
  if (k == t) prev = f;
  else if (t < f && k > t && k <= f) prev = k - 1;
  else if (t > f && k >= f && k < t) prev = k + 1;
  if (prev == k) return 0;
  return static_cast<float>(smooth::approach(static_cast<double>(prev), static_cast<double>(k), dt) - k);
}

// Moves / copies an effect dropped on (track, slot); Ctrl copies.
void dropSlot(App& a, const SlotDrag& from, ObjectId track, int slot) {
  const bool copy = ImGui::GetIO().KeyCtrl;
  if (from.track == track && from.slot == slot) return;
  // Next frame (App::later): a move to another track is a whole-song edit that replaces the mixer,
  // and the strips and the inspector drawing now hold references to its tracks and slots.
  a.later([&a, from, track, slot, copy] {
    if (!mixops::moveSlotTo(a.doc, from.track, from.slot, track, slot, copy))
      a.notify("No room: every effect slot below that one is taken", true);
    else
      a.selMixer = track;
  });
}

// First free slot of a track (-1 = full).
int freeSlot(const MixerTrack& t) {
  for (int k = 0; k < kEffectSlots; ++k)
    if (t.slots[static_cast<size_t>(k)].plugin.empty()) return k;
  return -1;
}

// Strip geometry per mixer layout.
struct StripDims {
  float w, knobR, meterW, faderW;
};
StripDims stripDims(int layout) {
  switch (layout) {
    case MixerViewState::Compact: return {54.0f, 7.5f, 9.0f, 18.0f};
    case MixerViewState::ExtraLarge: return {96.0f, 11.0f, 14.0f, 26.0f};
    default: return {66.0f, 9.0f, 11.0f, 22.0f};
  }
}
constexpr float kExtSlotRowH = 13.0f;
constexpr float kWaveH = 24.0f;

// Meter with peak / RMS / both modes, optional peak hold and a dB scale.
void stripMeter(ImGuiID key, float pl, float pr, float rl, float rr, ImVec2 size, const MixerViewState& v, bool scale) {
  // J-143: the shared ballistics (the top bar OUT meter runs the same on the master bus).
  struct Pair {
    LevelMeter peak, rms;
  };
  static std::map<ImGuiID, Pair> pairs;
  Pair& mp = pairs[key];
  const float dt = ImGui::GetIO().DeltaTime;
  mp.peak.update(pl, pr, dt);
  mp.rms.update(rl, rr, dt);
  struct {
    float l, r, rl, rr, holdL, holdR;
  } s{mp.peak.level(0), mp.peak.level(1), mp.rms.level(0), mp.rms.level(1), mp.peak.hold(0), mp.peak.hold(1)};
  const auto& P = pal();
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::Dummy(size);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  auto toPos = [](float g) {
    float db = g > 1e-6f ? 20.0f * std::log10(g) : -100.0f;
    return std::clamp((db + 60.0f) / 66.0f, 0.0f, 1.0f);
  };
  const float zero = toPos(1.0f), warn = toPos(0.5f);
  const float w = std::floor((size.x - 1) * 0.5f);
  if (look::styled()) {  // J-137: the strip meters follow the control style like every other meter
    look::Meter m;
    const bool rms = v.meterMode == MixerViewState::Rms;
    m.l = toPos(rms ? s.rl : s.l), m.r = toPos(rms ? s.rr : s.r);
    if (v.meterMode == MixerViewState::PeakRms) m.rmsL = toPos(s.rl), m.rmsR = toPos(s.rr);
    if (v.peakHold) m.peakL = s.holdL > 0 ? toPos(s.holdL) : -1.0f, m.peakR = s.holdR > 0 ? toPos(s.holdR) : -1.0f;
    m.clip = mp.peak.clipping();
    look::meter(dl, p, ImVec2(p.x + size.x, p.y + size.y), m);
  }
  for (int ch = 0; ch < 2 && !look::styled(); ++ch) {
    const float pk = toPos(ch == 0 ? s.l : s.r), rm = toPos(ch == 0 ? s.rl : s.rr), hold = toPos(ch == 0 ? s.holdL : s.holdR);
    const float v0 = v.meterMode == MixerViewState::Rms ? rm : pk;
    ImVec2 a0(p.x + static_cast<float>(ch) * (w + 1), p.y), b0(a0.x + w, p.y + size.y);
    dl->AddRectFilled(a0, b0, P.surface950, 1);
    auto yAt = [&](float f) { return b0.y - f * size.y; };
    auto bar = [&](float val, float alpha, float x0, float x1) {
      const float top = yAt(val);
      dl->AddRectFilled(ImVec2(x0, std::max(top, yAt(warn))), ImVec2(x1, b0.y), theme::withAlpha(P.meterLow, alpha));
      if (val > warn) dl->AddRectFilled(ImVec2(x0, std::max(top, yAt(zero))), ImVec2(x1, yAt(warn)), theme::withAlpha(P.meterMid, alpha));
      if (val > zero) dl->AddRectFilled(ImVec2(x0, top), ImVec2(x1, yAt(zero)), theme::withAlpha(P.meterHigh, alpha));
    };
    if (v.meterMode == MixerViewState::PeakRms) {
      bar(pk, 0.45f, a0.x, b0.x);  // peak as a dim body, RMS solid in front
      bar(rm, 1.0f, a0.x, b0.x);
    } else {
      bar(v0, 1.0f, a0.x, b0.x);
    }
    if (v.peakHold && hold > 0.01f) {
      const float hy = std::round(yAt(hold));
      dl->AddLine(ImVec2(a0.x, hy), ImVec2(b0.x, hy), hold > zero ? P.danger : P.text, 1);
    }
  }
  const float zy = std::round(p.y + size.y - zero * size.y);
  dl->AddLine(ImVec2(p.x - 2, zy), ImVec2(p.x, zy), P.textFaint);
  if (scale) {  // master: dB ticks on the right
    App& a = app();
    static const float dense[] = {6, 0, -6, -12, -18, -24, -36, -48}, sparse[] = {0, -12, -24, -48};
    const bool roomy = size.y >= 200;
    float lastY = -1e9f;
    for (float db : roomy ? std::vector<float>(dense, dense + 8) : std::vector<float>(sparse, sparse + 4)) {
      const float f = std::clamp((db + 60.0f) / 66.0f, 0.0f, 1.0f);
      const float y = std::round(p.y + size.y - f * size.y);
      if (y - lastY < 11.0f) continue;  // J-38: labels never overlap on short meters
      lastY = y;
      dl->AddLine(ImVec2(p.x + size.x + 1, y), ImVec2(p.x + size.x + 4, y), P.textFaint);
      char b[8];
      std::snprintf(b, sizeof b, "%d", static_cast<int>(db));
      dl->AddText(a.fontMono, 9.0f, ImVec2(p.x + size.x + 5, y - 5), db == 0.0f ? P.textDim : P.textFaint, b);
    }
  }
}

// Post-fader waveform (scope tap) in a small sunken box.
void stripWave(App& a, ObjectId id, ImVec2 p, ImVec2 size) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), P.field, theme::kRadiusSm);
  auto rt = a.builder.mixerRuntime(id);
  if (!rt) return;
  static float buf[2048];
  const size_t n = 2048;
  if (!rt->tap.read(buf, n)) return;
  const int cols = std::max(1, static_cast<int>(size.x) - 2);
  const float mid = p.y + size.y * 0.5f, hh = size.y * 0.5f - 2;
  for (int c = 0; c < cols; ++c) {
    size_t i0 = static_cast<size_t>(c) * n / static_cast<size_t>(cols), i1 = static_cast<size_t>(c + 1) * n / static_cast<size_t>(cols);
    float lo = 0, hi = 0;
    for (size_t i = i0; i < i1; ++i) lo = std::min(lo, buf[i]), hi = std::max(hi, buf[i]);
    const float x = p.x + 1 + static_cast<float>(c);
    dl->AddLine(ImVec2(x, mid - std::min(1.0f, hi) * hh), ImVec2(x, mid - std::max(-1.0f, lo) * hh + 1), theme::withAlpha(P.meterLow, 0.85f));
  }
}

// Effect slot list on a strip (extended view): LED, name, mini mix knob.
void stripSlots(App& a, const MixerTrack& t, ImVec2 p, float w) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const bool knobs = w >= 60;
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + kExtSlotRowH * kEffectSlots + 2), P.field, theme::kRadiusSm);
  for (int k = 0; k < kEffectSlots; ++k) {
    const EffectSlot& es = t.slots[static_cast<size_t>(k)];
    const PluginInfo* info = findPlugin(es.plugin.type);
    ImGui::PushID(1000 + k);
    const float y = p.y + 1 + kExtSlotRowH * static_cast<float>(k);
    const float nameW = w - (knobs ? 16.0f : 4.0f);
    ImGui::SetCursorScreenPos(ImVec2(p.x, y));
    ImGui::InvisibleButton("xs", ImVec2(nameW, kExtSlotRowH));
    const bool hov = ImGui::IsItemHovered();
    // Q-8: wheel moves the effect. J-83: in a scrolling mixer only after a
    // click on the slot or with the wheel-adjust modifier (the plain wheel scrolls).
    const ui::WheelGate wg = ui::wheelGate(info && (ui::wheelPaneScrolls() || keys::modifierExact("mixer.slotWheelMove")));  // an empty slot leaves the wheel to the pane
    if (wg.scale > 0) {
      if (!ui::wheelPaneScrolls()) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
      if (info && ImGui::GetIO().MouseWheel != 0) wheelSlot(a, t.id, k, ImGui::GetIO());
    }
    if (hov) dl->AddRectFilled(ImVec2(p.x + 1, y), ImVec2(p.x + nameW, y + kExtSlotRowH), P.surface700, 1);
    if (ImGui::IsItemClicked()) {
      a.selMixer = t.id;
      if (info) a.fxEditor = {t.id, k};
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##xslot");
    if (ImGui::BeginPopup("##xslot")) {
      mixerSlotMenu(a, t.id, k);
      ImGui::EndPopup();
    }
    if (info) {
      ui::Hint(info->name + "   (click: open \xC2\xB7 wheel: move up / down \xC2\xB7 drag: move, Ctrl copies \xC2\xB7 right-click: slot menu)");
      if (ImGui::BeginDragDropSource()) {
        SlotDrag sd{t.id, k};
        ImGui::SetDragDropPayload("GL_SLOT", &sd, sizeof sd);
        ui::DragPreview(ui::Icon::Mixer, ("Move " + info->name).c_str(), 0, info->type.c_str());
        ImGui::EndDragDropSource();
      }
    }
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_SLOT")) dropSlot(a, *static_cast<const SlotDrag*>(pl->Data), t.id, k);
      browserui::DropPlace place;  // J-97: effects only (instruments are refused with a reason), browser files too
      place.mixer = t.id;
      place.slot = k;
      browserui::acceptPluginDrop(a, browse::DropTarget::MixerSlot, place);
      browserui::acceptFileDrop(a, browse::DropTarget::MixerSlot, place);
      ImGui::EndDragDropTarget();
    }
    // K-450: a built-in effect shows its own icon where the LED was (faded when bypassed); an
    // installed plugin keeps the LED.
    float nameX = p.x + 10;
    if (info && ui::drawPluginIcon(dl, info->type, ImVec2(p.x + 7, y + kExtSlotRowH * 0.5f), 11, ui::PluginIconSurface::MixerSlot,
                                   es.enabled ? 1.0f : 0.4f)) {
      nameX = p.x + 15;
    } else {
      if (info) ui::notePluginIconFallback(info->type, ui::PluginIconSurface::MixerSlot);
      dl->AddCircleFilled(ImVec2(p.x + 5, y + kExtSlotRowH * 0.5f), 2.0f, info ? (es.enabled ? P.led : P.surface600) : P.surface800, 6);
    }
    if (info) {  // 0.7.8: an installed plugin on its way: dimmed, with a small spinner
      const bool loading = isHostedType(info->type) && hostedLoading(a, PluginTarget{t.id, k});
      if (loading) ui::Spinner(dl, ImVec2(p.x + nameW - 5, y + kExtSlotRowH * 0.5f), 3.0f, P.textFaint);
      theme::textEllipsis(dl, a.fontRegular, 10.0f, ImVec2(nameX, y + 1), nameW - (nameX - p.x) - 1 - (loading ? 10 : 0),
                          es.enabled && !loading ? P.text : P.textFaint, info->name.c_str());
    }
    if (info && knobs) {
      ImGui::SetCursorScreenPos(ImVec2(p.x + w - 14, y));
      ui::ParamKnob("xm", slotMixParam(t.id, k), 5.5f);
    }
    ImGui::PopID();
  }
}

// Shared look of the strips (selection flags, view options) for one frame.
struct StripCtx {
  const MixerTrack* focus = nullptr;  // focused track (routing arrows point from it)
  StripDims dims;
  float extraTop = 0;  // extended slot list + waveform height
  bool masterScale = true;  // J-38: the master's dB scale (dropped first in a very thin mixer)
};

// K-224: the strips the mixer shows, in display order: all of them, or with the
// room filter on the master plus the Stage's shown room's tracks and its space track.
std::vector<size_t> visibleOrder(App& a) {
  const Song& s = a.doc.song();
  std::vector<size_t> order = mixops::displayOrder(s);
  if (roomops::roomCount(s) > 1 && a.settings.getNumber("ui.mix.roomFilter") >= 0.5) {
    const int r = stageui::currentRoom(a);
    order.erase(std::remove_if(order.begin(), order.end(), [&](size_t i) { return i != 0 && roomops::trackRoom(s, s.mixer[i]) != r; }), order.end());
  }
  return order;
}

void selectTrack(App& a, ObjectId id) {
  MixerViewState& v = a.mixerView;
  const ImGuiIO& io = ImGui::GetIO();
  if (io.KeyCtrl || io.KeySuper) {
    if (v.sel.empty() && a.selMixer != kNoId) v.sel.insert(a.selMixer);
    if (!v.sel.erase(id)) v.sel.insert(id);
  } else if (io.KeyShift && a.selMixer != kNoId) {
    const Song& s = a.doc.song();
    std::vector<size_t> order = visibleOrder(a);  // K-224: never range over tracks the room filter hides
    int i0 = -1, i1 = -1;
    for (size_t k = 0; k < order.size(); ++k) {
      if (s.mixer[order[k]].id == a.selMixer) i0 = static_cast<int>(k);
      if (s.mixer[order[k]].id == id) i1 = static_cast<int>(k);
    }
    if (i0 >= 0 && i1 >= 0)
      for (int k = std::min(i0, i1); k <= std::max(i0, i1); ++k) v.sel.insert(s.mixer[order[static_cast<size_t>(k)]].id);
  } else {
    v.sel = {id};
  }
  a.selMixer = id;
  a.editFocus = App::EditFocus::Mixer;
}

void drawStrip(App& a, size_t i, ImVec2 p, float stripW, float stripH, const StripCtx& cx0) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const MixerTrack& t = s.mixer[i];
  const MixerViewState& v = a.mixerView;
  const StripDims& D = cx0.dims;
  const MixerTrack* sel = cx0.focus;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::PushID(static_cast<int>(t.id));
  canchor::publishRect(canchor::MixerStrip, t.id, 0, p, ImVec2(p.x + stripW, p.y + stripH));  // J-111d: collaborators' pointers
  const bool isSel = t.id == a.selMixer;
  const bool inSel = isSel || v.sel.count(t.id);
  const float cx = p.x + stripW * 0.5f;
  const ImU32 tc = theme::content(t.color);
  // Insert strip: slate body (lighter when selected) with a darker rim, a
  // colour-tinted name plate on top and a sunken meter / fader well.
  const ImU32 bodyC = inSel ? theme::mix(P.surface700, P.paper, 0.04f) : P.surface800;
  dl->AddRectFilled(p, ImVec2(p.x + stripW, p.y + stripH), theme::mix(bodyC, P.ink, 0.35f), theme::kRadius);
  dl->AddRectFilled(p, ImVec2(p.x + stripW, p.y + stripH - 1), bodyC, theme::kRadius);
  // J-137: outlines lie inside the strip (the first strip touches the pane's clip edge, which cut half of them).
  if (isSel)
    dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(p.x + stripW - 0.5f, p.y + stripH - 0.5f), theme::withAlpha(P.hot, 0.55f), theme::kRadius);
  else if (inSel)
    dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(p.x + stripW - 0.5f, p.y + stripH - 0.5f), theme::withAlpha(P.hot, 0.3f), theme::kRadius);
  if (ImU32 fc = 0; const float fl = collabui::flash(a, "mixer/#" + std::to_string(t.id), &fc))  // J-111: a collaborator's change
    dl->AddRect(ImVec2(p.x + 1, p.y + 1), ImVec2(p.x + stripW - 1, p.y + stripH - 1), theme::withAlpha(fc, fl), theme::kRadius, 0, 2.0f);
  // The channel rack's mixer track box dragged: outline the track it would route to (red), gone on release.
  if (t.id == v.routePreview && v.routePreviewFrame >= ImGui::GetFrameCount() - 1)
    dl->AddRect(ImVec2(p.x + 1, p.y + 1), ImVec2(p.x + stripW - 1, p.y + stripH - 1), P.danger, theme::kRadius, 0, 2.0f);
  const float plateH = 36.0f;
  dl->AddRectFilled(ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + stripW - 2, p.y + plateH), theme::mix(P.field, tc, 0.22f), theme::kRadiusSm);
  dl->AddRectFilled(ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + stripW - 2, p.y + 4), tc, theme::kRadiusSm, ImDrawFlags_RoundCornersTop);

  // A group bus can expand to show the member mixer tracks nested underneath it.
  const bool isBus = i > 0 && groupBus::isBus(s, t.id);
  const bool nested = v.nestedTracks.count(i) > 0;
  if (nested)  // nested layer marker on the strip's left edge
    dl->AddRectFilled(ImVec2(p.x + 1, p.y + 2), ImVec2(p.x + 3, p.y + stripH - 2), theme::withAlpha(P.accent, 0.75f), 1.0f);
  if (isBus) {
    ImGui::SetCursorScreenPos(ImVec2(p.x + stripW - 18, p.y + 17));
    const std::string foldLabel = "busfold " + std::to_string(i) + "##busfold";
    ImGui::InvisibleButton(foldLabel.c_str(), ImVec2(14, 14));
    devMenuItem("busfold " + std::to_string(i));
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
      if (a.mixerView.expandedBuses.count(t.id)) a.mixerView.expandedBuses.erase(t.id);
      else a.mixerView.expandedBuses.insert(t.id);
    }
    if (ImGui::IsItemHovered()) ui::Hint(v.expandedBuses.count(t.id) ? i18n::tr("Hide the group's mixer tracks") : i18n::tr("Show the group's mixer tracks nested under this bus"));
  }
  // Header (click: select, Ctrl/Shift: multi-select, right-click: menu, drop target for effects).
  ImGui::SetCursorScreenPos(p);
  gStripRects.push_back({i, p, ImVec2(p.x + stripW, p.y + stripH)});
  // (a release that ends a drag is not a click: the selection that moved stays selected)
  if (ImGui::InvisibleButton("hdr", ImVec2(stripW, plateH)) && !gStripDrag.active) selectTrack(a, t.id);
  if (ImGui::IsItemActivated() && i > 0 && gStripDrag.pressed == kNoId) {  // GitHub #46: maybe a drag
    gStripDrag = StripDrag{};
    gStripDrag.pressed = t.id;
    gStripDrag.at = ImGui::GetIO().MouseClickedPos[0];
  }
  devMenuItem("strip " + std::to_string(i));
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && i > 0) {
    ObjectId id = t.id;
    menus::openPrompt("Rename mixer track", mixerTrackName(s, i), [&a, id](const std::string& n) {
      a.doc.editMixerTrack(id, "rename mixer track", [&](MixerTrack& m) { m.name = n; });
    });
  }
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
    if (!v.sel.count(t.id)) a.mixerView.sel = {t.id};
    a.selMixer = t.id;
    ImGui::OpenPopup("##stripmenu");
  }
  const ProgMixer* pm = progMixer(a, t.id);
  const int latOwn = pm ? pm->latOwn : 0;
  const float cpu = a.perf.insertTotal(t.id);
  {
    std::string h = mixerTrackName(s, i);
    char b[96];
    if (latOwn > 0) {
      std::snprintf(b, sizeof b, "   latency %d smp (%s)", latOwn, latencyLabel(latOwn, a.engine.sampleRate()).c_str());
      h += b;
    }
    if (cpu > 0) {
      std::snprintf(b, sizeof b, "   CPU %.1f%%", cpu * 100.0f);
      h += b;
    }
    if (t.disabled) h += "   (disabled: input passes through)";
    if (!t.group.empty()) h += "   group " + t.group;
    ui::Hint(h + "   (click: select \xC2\xB7 Ctrl/Shift: add to selection \xC2\xB7 double-click: rename \xC2\xB7 drag: move \xC2\xB7 right-click: track menu \xC2\xB7 drop an effect here)");
  }
  if (ImGui::BeginDragDropTarget()) {
    {  // J-97: effects into the first free slot (instruments refused with a reason)
      browserui::DropPlace place;
      place.mixer = t.id;
      browserui::acceptPluginDrop(a, browse::DropTarget::MixerTrack, place);
    }
    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_SLOT")) {
      int k = freeSlot(t);
      if (k >= 0) dropSlot(a, *static_cast<const SlotDrag*>(pl->Data), t.id, k);
      else a.notify("All effect slots are in use", true);
    }
    {  // browser files (J-16): impulse responses, effect chains, effect presets
      browserui::DropPlace place;
      place.mixer = t.id;
      browserui::acceptFileDrop(a, browse::DropTarget::MixerTrack, place);
    }
    ImGui::EndDragDropTarget();
  }
  if (ImGui::BeginPopup("##stripmenu")) {
    mixerTrackMenu(a, i);
    ImGui::EndPopup();
  }
  std::string num = i == 0 ? "M" : std::to_string(i);
  dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(p.x + 6, p.y + 6), isSel ? P.hot : P.textFaint, num.c_str());
  float numW = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, num.c_str()).x;
  // J-211: the icon sits in the plate's top right corner in a box of its own
  // (never on the number, the name or the strip edge, whatever the width).
  float rightX = p.x + stripW - 6;
  if (t.icon > 0) {
    const float box = 14.0f;
    trackicons::draw(dl, t.icon, ImVec2(std::round(p.x + stripW - 5 - box * 0.5f), std::round(p.y + 4 + box * 0.5f)), box, isSel ? P.hot : P.textDim);
    rightX = p.x + stripW - 5 - box - 3;
  }
  if (const freeze::Unit fu = freeze::mixerUnit(t.id); i > 0 && freezeui::hasMarker(a, fu)) {  // K-87: frozen / hibernating
    const float box = 12.0f;
    freezeui::drawMarker(a, dl, fu, ImVec2(std::round(rightX - box * 0.5f), std::round(p.y + 4 + 7)), box);
    rightX -= box + 3;
    if (ImGui::IsMouseHoveringRect(ImVec2(rightX + 3, p.y + 4), ImVec2(rightX + 3 + box, p.y + 4 + box))) ui::Tooltip(freezeui::statusText(a, fu).c_str());
  }
  if (i > 0) freezeui::drawShade(a, dl, freeze::mixerUnit(t.id), ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + stripW - 2, p.y + plateH));  // K-87: covered
  int fxCount = 0;
  for (const auto& sl : t.slots) fxCount += !sl.plugin.empty();
  // Right of the number: the track's own latency when it has some, else its effect count (when it fits).
  if (latOwn > 0 || fxCount) {
    std::string fx = latOwn > 0 ? latencyLabel(latOwn, a.engine.sampleRate()) : std::to_string(fxCount) + "fx";
    float fw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, fx.c_str()).x;
    if (rightX - fw >= p.x + 6 + numW + 4) {
      dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(rightX - fw, p.y + 6), latOwn > 0 ? P.accent : P.textDim, fx.c_str());
      rightX -= fw + 4;
    }
  }
  if (i > 0 && t.input >= 0) {  // J-8: the track's audio input, after the number (when it fits)
    std::string in = "in" + (t.inputStereo ? std::to_string(t.input + 1) + "-" + std::to_string(t.input + 2) : std::to_string(t.input + 1));
    const float x0 = p.x + 6 + numW + 5;
    const float w = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, in.c_str()).x;
    if (x0 + w <= rightX) dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(x0, p.y + 6), t.armed ? P.danger : P.textDim, in.c_str());
  }
  if (isBus) {  // fold arrow on the bus name plate
    const bool expanded = v.expandedBuses.count(t.id) > 0;
    const float ax = p.x + stripW - 14.0f, ay = p.y + 24.0f;
    if (expanded) dl->AddTriangleFilled(ImVec2(ax - 1.0f, ay - 3.0f), ImVec2(ax + 6.0f, ay - 3.0f), ImVec2(ax + 2.5f, ay + 3.0f), P.text);
    else dl->AddTriangleFilled(ImVec2(ax, ay - 4.0f), ImVec2(ax, ay + 4.0f), ImVec2(ax + 6.0f, ay), P.text);
  }
  theme::textEllipsis(dl, a.fontBold, theme::kFontCaption, ImVec2(p.x + 6, p.y + 19), stripW - (isBus ? 22.0f : 10.0f),
                      isSel && P.dark ? P.paper : P.text, mixerTrackName(s, i).c_str());
  // CPU bar under the name (insert + its effects). Square-root scale, full at
  // 10% of a core, so small loads still show.
  if (a.engine.profiling()) {
    const float x0 = p.x + 6, x1 = p.x + stripW - 6, y = p.y + plateH - 4;
    dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + 2), P.surface950, 1);
    if (cpu > 0)
      dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + std::max(1.0f, (x1 - x0) * std::sqrt(std::min(1.0f, cpu / 0.10f))), y + 2),
                        cpu >= 0.10f ? P.danger : P.textDim, 1);
  }

  // Mute lamp (green = on), disable switch (master too) and solo.
  const float lampY = p.y + plateH + 10;
  {
    ImGui::SetCursorScreenPos(ImVec2(p.x + 4, lampY - 8));
    if (ImGui::InvisibleButton("m", ImVec2(18, 16))) a.doc.setParam(mixerParam(t.id, MixerParam::Mute), t.muted ? 0 : 1, false);
    ui::Hint(t.muted ? "Track is muted: click to unmute" : "Track is on: click to mute");
    ui::Tooltip(t.muted ? "Unmute" : "Mute");
    const float lvl = mixmeters::get(a, t.id).peak();  // read once per frame (the Stage shares it)
    ui::Led(dl, ImVec2(p.x + 12, lampY), 4.5f, !t.muted, std::min(1.0f, lvl * 2));
  }
  if (i > 0) {
    const ImVec2 bs(stripW >= 60 ? 20.0f : 16.0f, 14);
    ImGui::SetCursorScreenPos(ImVec2(p.x + stripW - bs.x - 4, lampY - bs.y * 0.5f));
    if (stripToggle("s", "S", t.solo, P.hot, bs, "Solo (keeps tracks routed to and from it)"))
      mixops::toggleSolo(a.doc, t.id);  // K-238: a linked group solos together
  }
  // Pan & stereo separation.
  const float kr = D.knobR;
  const float knobY = lampY + 10;
  ImGui::SetCursorScreenPos(ImVec2(std::round(cx - kr * 2 - 2), knobY));
  ui::ParamKnob("pan", mixerParam(t.id, MixerParam::Pan), kr, nullptr, true);
  ImGui::SetCursorScreenPos(ImVec2(std::round(cx + 2), knobY));
  ui::ParamKnob("sep", mixerParam(t.id, MixerParam::StereoSep), kr, nullptr, true);
  float y = knobY + kr * 2 + 8;
  // Extended view: effect slot list; waveform view.
  if (v.extended) {
    stripSlots(a, t, ImVec2(p.x + 3, y), stripW - 6);
    y += kExtSlotRowH * kEffectSlots + 6;
  }
  if (v.waveforms) {
    stripWave(a, t.id, ImVec2(p.x + 3, y), ImVec2(stripW - 6, kWaveH));
    y += kWaveH + 4;
  }

  // Meter pair + fader in a sunken well.
  const bool scale = i == 0 && v.masterScale && cx0.masterScale;
  const float fy = y + 2, bottomH = 44;
  const float fh = std::max(40.0f, p.y + stripH - fy - bottomH);
  const mixmeters::Reading mr = mixmeters::get(a, t.id);
  const float pl = mr.peakL, pr = mr.peakR, rl = mr.rmsL, rr = mr.rmsR;
  const float meterW = D.meterW, faderW = D.faderW, groupW = meterW + 5 + faderW;
  const float gx = std::round(cx - groupW * 0.5f - (scale ? 8.0f : 0.0f));
  dl->AddRectFilled(ImVec2(gx - 3, fy - 4), ImVec2(gx + groupW + 3, fy + fh + 4), P.dark ? P.field : theme::mix(P.surface600, P.lineStrong, 0.4f), theme::kRadiusSm);
  if (scale) {  // master: fader left, meter right with its scale
    ImGui::SetCursorScreenPos(ImVec2(gx, fy));
    ui::ParamFader("fader", mixerParam(t.id, MixerParam::Volume), ImVec2(faderW, fh));
    ImGui::SetCursorScreenPos(ImVec2(gx + faderW + 5, fy));
    stripMeter(ImGui::GetID("meter"), pl, pr, rl, rr, ImVec2(meterW, fh), v, true);
  } else {
    ImGui::SetCursorScreenPos(ImVec2(gx, fy));
    stripMeter(ImGui::GetID("meter"), pl, pr, rl, rr, ImVec2(meterW, fh), v, false);
    ImGui::SetCursorScreenPos(ImVec2(gx + meterW + 5, fy));
    ui::ParamFader("fader", mixerParam(t.id, MixerParam::Volume), ImVec2(faderW, fh));
  }
  {
    double g = std::pow(t.volume / 0.8, 2.0);
    char buf[16];
    if (g < 1e-4)
      std::snprintf(buf, sizeof buf, "-inf");
    else
      std::snprintf(buf, sizeof buf, "%+.1f", 20 * std::log10(g));
    ImVec2 ts = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, buf);
    const bool armRow = i > 0 && (t.armed || t.recordSafe || t.input >= 0 || ImGui::IsMouseHoveringRect(p, ImVec2(p.x + stripW, p.y + stripH)));
    // With the record arm shown, the level moves right of the input name.
    const float vx = armRow ? std::round(p.x + stripW - ts.x - 5) : std::round(cx - ts.x * 0.5f);
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(vx, fy + fh + 7), P.textDim, buf);
    if (armRow) stripArmButton(a, t, ImVec2(p.x + 3, fy + fh + 6));  // J-8: disk record
  }
  // Disabled: hatch over the well, "OFF" on the plate.
  if (t.disabled) {
    dl->AddRectFilled(ImVec2(p.x + 2, fy - 4), ImVec2(p.x + stripW - 2, fy + fh + 4), theme::withAlpha(P.ink, 0.45f));
    dl->PushClipRect(ImVec2(p.x + 2, fy - 4), ImVec2(p.x + stripW - 2, fy + fh + 4), true);
    for (float hx = p.x - fh; hx < p.x + stripW; hx += 7)
      dl->AddLine(ImVec2(hx, fy + fh + 4), ImVec2(hx + fh + 8, fy - 4), theme::withAlpha(P.textFaint, 0.25f));
    dl->PopClipRect();
    const char* off = "OFF";
    ImVec2 ts = a.fontBold->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, off);
    dl->AddRectFilled(ImVec2(cx - ts.x * 0.5f - 4, fy + fh * 0.5f - 8), ImVec2(cx + ts.x * 0.5f + 4, fy + fh * 0.5f + 8), P.surface900, 2);
    dl->AddText(a.fontBold, theme::kFontLabel, ImVec2(std::round(cx - ts.x * 0.5f), std::round(fy + fh * 0.5f - ts.y * 0.5f)), P.danger, off);
  }
  // Route from the focused track to this one: arrow switch (lit when routed)
  // plus a send-level knob once routed; right-click for the send menu.
  if (sel && sel->id != t.id) {
    const Send* send = nullptr;
    auto findSend = [&] {
      send = nullptr;
      for (const auto& sd : sel->sends)
        if (sd.to == t.id) send = &sd;
    };
    findSend();
    bool routed = send != nullptr;
    const std::string why = routed ? std::string() : mixops::routeProblem(s, sel->id, t.id);
    const bool possible = routed || why.empty();
    const float ry = p.y + stripH - 20;
    ImVec2 q(p.x + 4, ry);
    const float arrowW = routed ? stripW * 0.5f - 4 : stripW - 8;
    ImGui::SetCursorScreenPos(q);
    if (ImGui::InvisibleButton("route", ImVec2(arrowW, 16))) {
      if (possible) a.doc.setSend(sel->id, t.id, routed ? 0.0f : 1.0f);
      else a.notify(why, true);
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##sendmenu");
    if (ImGui::BeginPopup("##sendmenu")) {
      mixerSendMenu(a, sel->id, t.id);
      ImGui::EndPopup();
    }
    findSend();  // the click or the menu may have rewritten the sends (and their buffer)
    routed = send != nullptr;
    bool hov = ImGui::IsItemHovered();
    bool stripHov = ImGui::IsMouseHoveringRect(p, ImVec2(p.x + stripW, p.y + stripH));
    const bool sc = routed && send->sidechain;
    ImU32 c = routed ? (sc ? P.accent : P.hot) : possible ? (hov ? P.text : P.textFaint) : P.surface600;
    if (routed || stripHov) ui::drawIcon(dl, ui::Icon::Up, ImVec2(std::round(q.x + arrowW * 0.5f), q.y + 8), 11, c);
    if (routed && (sc || send->preFader)) {
      const char* tag = sc ? "SC" : "PRE";
      dl->AddText(a.fontMono, 9.0f, ImVec2(q.x, q.y - 10), sc ? P.accent : P.textDim, tag);
    }
    std::string from = mixerTrackName(s, static_cast<size_t>(s.mixerIndex(sel->id)));
    ui::Hint(possible ? (routed ? (sc ? "Sidechain from " : "Send from ") + from + " to this track: click to remove \xC2\xB7 right-click: send options"
                                : "Send " + from + " to this track (right-click: route only / sidechain / pre-fader)")
                      : why);
    if (routed) {
      ParamDesc d;
      d.name = "Send level";
      d.min = 0.0, d.max = 1.25, d.def = 1.0;
      double val = send->level;
      bool released = false;
      ImGui::SetCursorScreenPos(ImVec2(std::round(p.x + stripW * 0.75f - 8), ry - 1));
      if (const int di = s.mixerIndex(t.id); di >= 0) ui::SetNextKnobParam(sendParam(sel->id, di));  // K-446: moves with its automation
      if (ui::Knob("sendlvl", &val, d, 8.0f, nullptr, false, &released)) a.doc.setSend(sel->id, t.id, std::max(0.0001f, static_cast<float>(val)));
      if (released) a.doc.endGesture();
    }
  }
  ImGui::PopID();
}

// GitHub #58: a slim strip, for a narrow track (its name, meter, mute and solo) or a folded group
// (the group's name and how many tracks it holds, their loudest level, mute and solo for all of
// them, and the arrow that expands it). Drawn in the strips' own look.
void drawSlimStrip(App& a, const mixhide::Entry& e, ImVec2 p, float stripW, float stripH) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const MixerTrack& t = s.mixer[e.index];
  const MixerViewState& v = a.mixerView;
  const bool group = e.show == mixhide::Show::Group;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::PushID(group ? static_cast<int>(ImGui::GetID(e.group.c_str())) : static_cast<int>(t.id));
  ImGui::PushID(group ? "grp" : "slim");
  if (!group) canchor::publishRect(canchor::MixerStrip, t.id, 0, p, ImVec2(p.x + stripW, p.y + stripH));
  bool inSel = false, isSel = false;
  if (group) {
    for (const MixerTrack& m : s.mixer)
      if (m.group == e.group) inSel = inSel || v.sel.count(m.id) || m.id == a.selMixer, isSel = isSel || m.id == a.selMixer;
  } else {
    isSel = t.id == a.selMixer;
    inSel = isSel || v.sel.count(t.id);
  }
  const ImU32 tc = theme::content(t.color);
  const ImU32 bodyC = inSel ? theme::mix(P.surface700, P.paper, 0.04f) : P.surface800;
  if (group) {  // a folded group: a second edge behind it, as a stack of strips
    dl->AddRectFilled(ImVec2(p.x + 3, p.y + 3), ImVec2(p.x + stripW, p.y + stripH), theme::mix(bodyC, P.ink, 0.5f), theme::kRadius);
    dl->AddRectFilled(p, ImVec2(p.x + stripW - 3, p.y + stripH - 3), theme::mix(bodyC, P.ink, 0.35f), theme::kRadius);
    dl->AddRectFilled(p, ImVec2(p.x + stripW - 3, p.y + stripH - 4), bodyC, theme::kRadius);
  } else {
    dl->AddRectFilled(p, ImVec2(p.x + stripW, p.y + stripH), theme::mix(bodyC, P.ink, 0.35f), theme::kRadius);
    dl->AddRectFilled(p, ImVec2(p.x + stripW, p.y + stripH - 1), bodyC, theme::kRadius);
  }
  const float bw = group ? stripW - 3 : stripW;  // the face's width
  if (isSel || inSel)
    dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(p.x + bw - 0.5f, p.y + stripH - (group ? 3.5f : 0.5f)), theme::withAlpha(P.hot, isSel ? 0.55f : 0.3f),
                theme::kRadius);
  if (ImU32 fc = 0; !group)
    if (const float fl = collabui::flash(a, "mixer/#" + std::to_string(t.id), &fc))
      dl->AddRect(ImVec2(p.x + 1, p.y + 1), ImVec2(p.x + bw - 1, p.y + stripH - 1), theme::withAlpha(fc, fl), theme::kRadius, 0, 2.0f);
  // The channel rack's mixer track box dragged: the narrow track it would route to is outlined too.
  if (!group && t.id == v.routePreview && v.routePreviewFrame >= ImGui::GetFrameCount() - 1)
    dl->AddRect(ImVec2(p.x + 1, p.y + 1), ImVec2(p.x + bw - 1, p.y + stripH - 1), P.danger, theme::kRadius, 0, 2.0f);
  // The plate: the colour along its top, the number (a group: its arrow, which expands it).
  const float plateH = 22.0f;
  dl->AddRectFilled(ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + bw - 2, p.y + plateH), theme::mix(P.field, tc, 0.22f), theme::kRadiusSm);
  dl->AddRectFilled(ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + bw - 2, p.y + 4), tc, theme::kRadiusSm, ImDrawFlags_RoundCornersTop);
  ImGui::SetCursorScreenPos(p);
  gStripRects.push_back({e.index, p, ImVec2(p.x + stripW, p.y + stripH)});
  const bool plateClick = ImGui::InvisibleButton("hdr", ImVec2(bw, plateH));
  const bool plateHov = ImGui::IsItemHovered();
  devMenuItem((group ? "group " + e.group : "strip " + std::to_string(e.index)));
  const float bcx = std::round(p.x + bw * 0.5f);
  if (group) {
    ui::drawIcon(dl, ui::Icon::Chevron, ImVec2(bcx, std::round(p.y + 2 + (plateH - 2) * 0.5f)), 10, plateHov ? P.text : P.hot);
    if (plateClick || (plateHov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))) mixhide::setGroupFolded(a.doc, e.group, false);
    if (plateHov) a.setHint(std::string(i18n::tr("Collapsed group")) + " " + e.group + ": " + std::to_string(e.members) + " " + i18n::tr("tracks") + "   (" +
                            i18n::tr("click: expand \xC2\xB7 right-click: group menu") + ")");
  } else {
    if (plateClick && !gStripDrag.active) selectTrack(a, t.id);
    if (ImGui::IsItemActivated() && gStripDrag.pressed == kNoId) {  // a drag moves it, as a full strip
      gStripDrag = StripDrag{};
      gStripDrag.pressed = t.id;
      gStripDrag.at = ImGui::GetIO().MouseClickedPos[0];
    }
    if (plateHov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) mixhide::setNarrow(a.doc, {t.id}, false);
    const std::string num = std::to_string(e.index);
    const ImVec2 ns = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, num.c_str());
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(std::round(bcx - ns.x * 0.5f), p.y + 7), isSel ? P.hot : P.textFaint, num.c_str());
    if (plateHov)
      a.setHint(mixerTrackName(s, e.index) + "   (" + i18n::tr("narrow strip: click to select \xC2\xB7 double-click: full strip \xC2\xB7 drag: move \xC2\xB7 right-click: track menu") + ")");
  }
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
    if (!group) {
      if (!v.sel.count(t.id)) a.mixerView.sel = {t.id};
      a.selMixer = t.id;
    }
    ImGui::OpenPopup("##slimmenu");
  }
  // Mute lamp, then S.
  const bool muted = group ? mixhide::groupMuted(s, e.group) : t.muted;
  const bool soloed = group ? mixhide::groupSoloed(s, e.group) : t.solo;
  float pl = 0, pr = 0;
  if (group) {
    for (const MixerTrack& m : s.mixer)
      if (m.group == e.group) {
        const mixmeters::Reading r = mixmeters::get(a, m.id);
        pl = std::max(pl, r.peakL), pr = std::max(pr, r.peakR);
      }
  } else {
    const mixmeters::Reading r = mixmeters::get(a, t.id);
    pl = r.peakL, pr = r.peakR;
  }
  const float lampY = p.y + plateH + 11;
  ImGui::SetCursorScreenPos(ImVec2(bcx - 9, lampY - 8));
  if (ImGui::InvisibleButton("m", ImVec2(18, 16))) {
    if (group) mixhide::setGroupMute(a.doc, e.group, !muted);
    else a.doc.setParam(mixerParam(t.id, MixerParam::Mute), t.muted ? 0 : 1, false);
  }
  if (group) ui::Hint(muted ? "Every track in the group is muted: click to unmute them" : "Click to mute every track in the group");
  else ui::Hint(muted ? "Track is muted: click to unmute" : "Track is on: click to mute");
  ui::Led(dl, ImVec2(bcx, lampY), 4.5f, !muted, std::min(1.0f, std::max(pl, pr) * 2));
  const ImVec2 bs(std::min(20.0f, bw - 8), 14);
  ImGui::SetCursorScreenPos(ImVec2(std::round(bcx - bs.x * 0.5f), lampY + 9));
  if (stripToggle("s", "S", soloed, P.hot, bs, group ? i18n::N_("Solo every track in the group") : i18n::N_("Solo (keeps tracks routed to and from it)"))) {
    if (group) mixhide::setGroupSolo(a.doc, e.group, !soloed);
    else mixops::toggleSolo(a.doc, t.id);
  }
  // The meter along the foot, the name reading upwards above it.
  const float meterH = std::round(std::clamp(stripH * 0.36f, 40.0f, 150.0f));
  const float my1 = p.y + stripH - (group ? 12.0f : 9.0f), my0 = my1 - meterH;
  dl->AddRectFilled(ImVec2(bcx - 7, my0 - 3), ImVec2(bcx + 7, my1 + 3), P.dark ? P.field : theme::mix(P.surface600, P.lineStrong, 0.4f), theme::kRadiusSm);
  ImGui::SetCursorScreenPos(ImVec2(bcx - 5, my0));
  ui::Meter(ImGui::GetID("meter"), pl, pr, ImVec2(10, meterH));
  const float nameTop = lampY + 9 + bs.y + 8, nameBottom = my0 - 9;
  if (nameBottom - nameTop > 16) {
    const float fs = theme::kFontCaption;
    std::string name = group ? e.group : mixerTrackName(s, e.index);
    if (group) name += "  \xC2\xB7  " + std::to_string(e.members);
    mixhideui::upwardText(dl, group ? a.fontBold : a.fontRegular, fs, ImVec2(std::round(bcx - fs * 0.5f - 1), nameBottom), isSel && P.dark ? P.paper : P.text,
                          name, nameBottom - nameTop);
    ImGui::SetCursorScreenPos(ImVec2(p.x, nameTop));
    ImGui::InvisibleButton("name", ImVec2(bw, nameBottom - nameTop));
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
      if (!group) {
        if (!v.sel.count(t.id)) a.mixerView.sel = {t.id};
        a.selMixer = t.id;
      }
      ImGui::OpenPopup("##slimmenu");
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !group) selectTrack(a, t.id);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      if (group) mixhide::setGroupFolded(a.doc, e.group, false);
      else mixhide::setNarrow(a.doc, {t.id}, false);
    }
    ui::Hint(group ? std::string(i18n::tr("Collapsed group")) + " " + e.group + "   (" + i18n::tr("double-click: expand \xC2\xB7 right-click: group menu") + ")"
                   : mixerTrackName(s, e.index) + "   (" + i18n::tr("double-click: full strip \xC2\xB7 right-click: track menu") + ")");
  }
  if (ImGui::BeginPopup("##slimmenu")) {
    if (group) mixhideui::groupMenu(a, e.group);
    else mixerTrackMenu(a, e.index);
    ImGui::EndPopup();
  }
  ImGui::PopID();
  ImGui::PopID();
}

// Minimum strip height for the current view options.
float minStripHeight(const MixerViewState& v) {
  return 176.0f + (v.extended ? kExtSlotRowH * kEffectSlots + 6 : 0.0f) + (v.waveforms ? kWaveH + 4 : 0.0f);
}

// Routing overview: every track as a node, columns by route depth (master on
// the right), curves for sends (dashed: sidechain, dot: pre-fader).
void drawRoutingOverview(App& a) {
  MixerViewState& v = a.mixerView;
  if (!v.showRouting) return;
  const auto& P = pal();
  const Song& s = a.doc.song();
  ImGui::SetNextWindowSize(ImVec2(760, 420), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin(i18n::tr("Mixer routing###mixrouting"), &v.showRouting, ImGuiWindowFlags_NoDocking)) {
    ImGui::End();
    return;
  }
  ui::KeepWindowInViewport();
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Click a track to select it. Only tracks with routes or channels are shown."));
  mixops::RouteLayout L = mixops::routeLayout(s);
  // Tracks worth showing: master, tracks with channels, effects or routes other than the default.
  std::vector<bool> shown(s.mixer.size(), false);
  if (!shown.empty()) shown[0] = true;
  for (const auto& c : s.channels) {
    int k = s.mixerIndex(c.mixerTrack);
    if (k >= 0) shown[static_cast<size_t>(k)] = true;
  }
  for (const auto& e : L.edges)
    if (e.to != 0 || e.sidechain || e.preFader || e.level != 1.0f) shown[static_cast<size_t>(e.from)] = shown[static_cast<size_t>(e.to)] = true;
  for (size_t i = 1; i < s.mixer.size(); ++i)
    if (freeSlot(s.mixer[i]) != 0 || s.mixer[i].id == a.selMixer) shown[i] = true;
  // Compact the columns that hold shown tracks.
  std::vector<int> colMap(static_cast<size_t>(L.columns), -1);
  int cols = 0;
  for (int c = 0; c < L.columns; ++c)
    for (size_t i = 0; i < s.mixer.size(); ++i)
      if (shown[i] && L.column[i] == c) {
        colMap[static_cast<size_t>(c)] = cols++;
        break;
      }
  const float nodeW = 128, nodeH = 24, colGap = 70, rowGap = 8;
  std::vector<int> rowOf(s.mixer.size(), 0), perCol(static_cast<size_t>(std::max(1, cols)), 0);
  for (size_t i = 1; i < s.mixer.size(); ++i)
    if (shown[i]) rowOf[i] = perCol[static_cast<size_t>(colMap[static_cast<size_t>(L.column[i])])]++;
  int maxRows = 1;
  for (int n : perCol) maxRows = std::max(maxRows, n);
  ImGui::BeginChild("##routes", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 o = ImGui::GetCursorScreenPos();
  auto nodePos = [&](size_t i) {
    const int c = colMap[static_cast<size_t>(L.column[i])];
    const float yy = i == 0 ? (static_cast<float>(maxRows) * (nodeH + rowGap) - nodeH) * 0.5f : static_cast<float>(rowOf[i]) * (nodeH + rowGap);
    return ImVec2(o.x + 8 + static_cast<float>(c) * (nodeW + colGap), o.y + 8 + yy);
  };
  // Edges under the nodes.
  for (const auto& e : L.edges) {
    const size_t f = static_cast<size_t>(e.from), t = static_cast<size_t>(e.to);
    if (!shown[f] || !shown[t]) continue;
    ImVec2 a0 = nodePos(f), b0 = nodePos(t);
    ImVec2 p0(a0.x + nodeW, a0.y + nodeH * 0.5f), p3(b0.x, b0.y + nodeH * 0.5f);
    const float dx = std::max(30.0f, (p3.x - p0.x) * 0.5f);
    const bool hot = s.mixer[f].id == a.selMixer || s.mixer[t].id == a.selMixer;
    const ImU32 col = e.sidechain ? P.accent : hot ? P.hot : theme::withAlpha(P.textDim, 0.8f);
    const float th = 1.0f + std::min(1.25f, e.level) * 1.2f;
    if (e.sidechain) {  // dashed
      ImVec2 prev = p0;
      for (int k = 1; k <= 24; ++k) {
        const float u = static_cast<float>(k) / 24.0f, w = 1 - u;
        ImVec2 q(w * w * w * p0.x + 3 * w * w * u * (p0.x + dx) + 3 * w * u * u * (p3.x - dx) + u * u * u * p3.x,
                 w * w * w * p0.y + 3 * w * w * u * p0.y + 3 * w * u * u * p3.y + u * u * u * p3.y);
        if (k % 2) dl->AddLine(prev, q, col, th);
        prev = q;
      }
    } else {
      dl->AddBezierCubic(p0, ImVec2(p0.x + dx, p0.y), ImVec2(p3.x - dx, p3.y), p3, col, th);
    }
    dl->AddTriangleFilled(ImVec2(p3.x, p3.y), ImVec2(p3.x - 6, p3.y - 4), ImVec2(p3.x - 6, p3.y + 4), col);
    if (e.preFader) dl->AddCircleFilled(ImVec2(p0.x + 5, p0.y), 3.0f, P.text, 8);
  }
  for (size_t i = 0; i < s.mixer.size(); ++i) {
    if (!shown[i]) continue;
    const MixerTrack& t = s.mixer[i];
    ImVec2 q = nodePos(i);
    ImGui::SetCursorScreenPos(q);
    ImGui::PushID(static_cast<int>(t.id));
    if (ImGui::InvisibleButton("n", ImVec2(nodeW, nodeH))) selectTrack(a, t.id);
    const bool hov = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
      a.selMixer = t.id;
      ImGui::OpenPopup("##nodemenu");
    }
    if (ImGui::BeginPopup("##nodemenu")) {
      mixerTrackMenu(a, i);
      ImGui::EndPopup();
    }
    const bool selT = t.id == a.selMixer || v.sel.count(t.id);
    dl->AddRectFilled(q, ImVec2(q.x + nodeW, q.y + nodeH), selT ? P.surface600 : hov ? P.surface700 : P.surface800, theme::kRadius);
    dl->AddRectFilled(q, ImVec2(q.x + 4, q.y + nodeH), theme::rgb(t.color), theme::kRadius, ImDrawFlags_RoundCornersLeft);
    if (t.icon) trackicons::draw(dl, t.icon, ImVec2(q.x + 16, q.y + nodeH * 0.5f), 14, P.textDim);  // J-211: a 14 px box clear of the colour bar
    std::string label = (i == 0 ? std::string("M  ") : std::to_string(i) + "  ") + mixerTrackName(s, i);
    const float lx = q.x + (t.icon ? 27.0f : 10.0f);
    theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption, ImVec2(lx, q.y + 5), q.x + nodeW - (t.disabled ? 26.0f : 6.0f) - lx,
                        t.muted || t.disabled ? P.textFaint : P.text, label.c_str());
    if (t.disabled) dl->AddText(a.fontMono, 9.0f, ImVec2(q.x + nodeW - 22, q.y + 7), P.danger, "OFF");
    ImGui::PopID();
  }
  ImGui::SetCursorScreenPos(o);
  ImGui::Dummy(ImVec2(static_cast<float>(cols) * (nodeW + colGap) + 16, static_cast<float>(maxRows) * (nodeH + rowGap) + 16));
  ImGui::EndChild();
  ImGui::End();
}

}  // namespace

// Tracks armed for disk recording (MixerTrack::armed, J-8), in mixer order.
static std::vector<ObjectId> armedTracks(const Song& s) {
  std::vector<ObjectId> out;
  for (const auto& m : s.mixer)
    if (m.armed) out.push_back(m.id);
  return out;
}

void mixerSelectAll(App& a) {
  const Song& s = a.doc.song();
  std::set<ObjectId> all = mixops::allInserts(s);
  for (size_t i = 1; i < s.mixer.size(); ++i)  // GitHub #58: never tracks the mixer hides
    if (mixhide::trackHidden(s, i)) all.erase(s.mixer[i].id);
  if (all.empty()) return;
  if (!all.count(a.selMixer)) a.selMixer = mixops::inMixerOrder(s, all).front();
  a.mixerView.sel = std::move(all);
  a.editFocus = App::EditFocus::Mixer;
}

void mixerDeselect(App& a) {
  a.mixerView.sel.clear();
  if (a.selMixer != kNoId) a.mixerView.sel.insert(a.selMixer);
}

void mixerSelectRoutedChannels(App& a, ObjectId track) {
  if (track == kNoId) return;
  a.selChannels.clear();
  for (const auto& c : a.doc.song().channels)
    if (c.mixerTrack == track) a.selChannels.insert(c.id);
  if (!a.selChannels.empty()) a.selChannel = *a.selChannels.begin();
  a.showRack = true;
}

void mixerSelectRoutedTo(App& a, ObjectId track) {
  if (track == kNoId) return;
  auto v = mixops::routedTo(a.doc.song(), track);
  a.mixerView.sel = std::set<ObjectId>(v.begin(), v.end());
}

// The tracks a reset of `pid` covers: empty unless it is a per-track control
// of one of several selected tracks.
static std::vector<ObjectId> resetScope(App& a, ParamId pid) {
  if (pid.index >= static_cast<uint32_t>(MixerParam::Count) || pid.index == static_cast<uint32_t>(MixerParam::Mute)) return {};
  if (!a.doc.song().mixerTrack(pid.owner)) return {};
  std::vector<ObjectId> ids = mixerSelection(a);
  if (ids.size() < 2 || std::find(ids.begin(), ids.end(), pid.owner) == ids.end()) return {};
  return ids;
}

bool mixerResetPending(App& a, ParamId pid) {
  const Song& s = a.doc.song();
  for (ObjectId id : resetScope(a, pid)) {
    const ParamId p{id, pid.index};
    const auto d = describeParam(s, p);
    const auto v = getParam(s, p);
    if (d && v && !d->isDefault(*v)) return true;
  }
  return false;
}

bool mixerResetSelected(App& a, ParamId pid) {
  const std::vector<ObjectId> ids = resetScope(a, pid);
  if (ids.empty()) return false;
  mixops::resetParams(a.doc, ids, {static_cast<MixerParam>(pid.index)});
  return true;
}

void mixerResetItems(App& a, const std::vector<ObjectId>& tracks) {
  using P = MixerParam;
  if (ImGui::MenuItem(i18n::tr("Volume, pan and stereo separation"))) mixops::resetParams(a.doc, tracks, {P::Volume, P::Pan, P::StereoSep});
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Volume"))) mixops::resetParams(a.doc, tracks, {P::Volume});
  if (ImGui::MenuItem(i18n::tr("Pan"))) mixops::resetParams(a.doc, tracks, {P::Pan});
  if (ImGui::MenuItem(i18n::tr("Stereo separation"))) mixops::resetParams(a.doc, tracks, {P::StereoSep});
  if (ImGui::MenuItem(i18n::tr("Stage distance and focus"))) mixops::resetParams(a.doc, tracks, {P::Depth, P::Focus});
  if (ImGui::MenuItem(i18n::tr("Strip EQ")))
    mixops::resetParams(a.doc, tracks, {P::EqLowGain, P::EqMidGain, P::EqHighGain, P::EqLowFreq, P::EqMidFreq, P::EqHighFreq, P::EqLowQ, P::EqMidQ, P::EqHighQ});
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Everything but name, effects and routing"))) mixops::resetTracks(a.doc, tracks);
}

std::vector<ObjectId> mixerSelection(App& a) {
  const Song& s = a.doc.song();
  std::set<ObjectId> sel = a.mixerView.sel;
  if (a.selMixer != kNoId && !sel.count(a.selMixer)) sel = {a.selMixer};
  std::vector<ObjectId> out = mixops::inMixerOrder(s, sel);
  if (out.empty() && s.mixerTrack(a.selMixer)) out.push_back(a.selMixer);
  return out;
}

void renderMixerStems(App& a, const std::vector<ObjectId>& tracks) {
  if (tracks.empty()) {
    a.notify("No tracks to render: select or arm mixer tracks first", true);
    return;
  }
  std::vector<ObjectId> ids = tracks;
  std::string base = a.doc.song().info.title.empty() ? std::string("Stems") : a.doc.song().info.title;
  menus::fileDialog(a, "Render tracks to wave files (pick a folder and a base name)", true, {".wav"}, base,
                    [&a, ids](const std::string& path) {
                      captureHostedStates(a);
                      namespace fs = std::filesystem;
                      fs::path pth(path);
                      const std::string dir = pth.parent_path().string(), stem = pth.stem().string();
                      const Song song = a.doc.song();
                      const int sr = static_cast<int>(a.engine.sampleRate());
                      // K-47: off the interface thread, as every render.
                      exportui::startFileJob(a, i18n::N_("Rendering tracks to wave files"), song, [song, ids, dir, stem, sr](const ExportControl& control) -> exportui::FileJobDone {
                        std::error_code ec;
                        fs::create_directories(dir, ec);
                        const auto jobs = mixops::stemJobs(song, ids, dir, stem);
                        std::vector<std::string> written;
                        bool failed = false;
                        std::string failedFile;
                        for (size_t k = 0; k < jobs.size() && !control.cancelled() && !failed; ++k) {
                          const auto& job = jobs[k];
                          RenderOptions o;
                          o.sampleRate = sr;
                          o.tail = song.barTicks();
                          o.cancel = control.cancel;
                          const double part = 1.0 / static_cast<double>(jobs.size());
                          o.progress = [&control, k, part](double p) { control.progress((static_cast<double>(k) + p) * part, i18n::N_("Rendering tracks to wave files")); };
                          AudioBuffer buf = renderSong(mixops::stemSong(song, job.track), o);
                          if (control.cancelled() || buf.frames == 0) continue;
                          const std::string tmp = job.file + ".part.wav";  // whole or not at all under the real name
                          if (writeWav(tmp, buf, sr, 24) && platform::replaceFile(tmp, job.file)) {
                            written.push_back(job.file);
                          } else {
                            fs::remove(fs::u8path(tmp), ec);
                            failed = true;
                            failedFile = job.file;
                          }
                        }
                        const bool cancelled = control.cancelled();
                        if (cancelled || failed)
                          for (const auto& f : written) fs::remove(fs::u8path(f), ec);
                        return [cancelled, failed, failedFile, files = written.size(), dir](App& app) {
                          if (cancelled) app.notify("Render cancelled");
                          else if (failed) app.notify("Could not write " + failedFile, true);
                          else app.notify(files ? "Rendered " + std::to_string(files) + " track(s) to " + dir : std::string("Nothing rendered: the song is empty"), files == 0);
                        };
                      });
                    });
}

void mixerSendMenu(App& a, ObjectId from, ObjectId to) {
  const Song& s = a.doc.song();
  const MixerTrack* src = s.mixerTrack(from);
  if (!src || !s.mixerTrack(to)) return;
  const Send* sd = nullptr;
  for (const auto& x : src->sends)
    if (x.to == to) sd = &x;
  ImGui::TextDisabled("%s \xE2\x86\x92 %s", mixerTrackName(s, static_cast<size_t>(s.mixerIndex(from))).c_str(),
                      mixerTrackName(s, static_cast<size_t>(s.mixerIndex(to))).c_str());
  std::string err;
  auto go = [&](mixops::RouteMode m) {
    if (!mixops::route(a.doc, {from}, {to}, m, &err)) a.notify(err.empty() ? "Already routed that way" : err, !err.empty());
  };
  if (ImGui::MenuItem(i18n::tr("Route to this track"), nullptr, sd && !sd->sidechain)) go(mixops::RouteMode::Send);
  if (ImGui::MenuItem(i18n::tr("Route to this track only"))) go(mixops::RouteMode::Only);
  if (ImGui::MenuItem(i18n::tr("Sidechain to this track"), nullptr, sd && sd->sidechain)) go(mixops::RouteMode::Sidechain);
  if (ImGui::MenuItem(i18n::tr("Sidechain to this track only"))) go(mixops::RouteMode::SidechainOnly);
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Pre-fader send"), nullptr, sd && sd->preFader, sd != nullptr)) mixops::setSendPreFader(a.doc, from, to, !sd->preFader);
  if (ImGui::MenuItem(i18n::tr("Stage room send (keeps its level with distance)"), nullptr, sd && sd->stageRoom, sd != nullptr && !sd->sidechain))
    mixops::setSendRoom(a.doc, from, to, !sd->stageRoom);
  if (ImGui::MenuItem(i18n::tr("Remove route"), nullptr, false, sd != nullptr)) a.doc.setSend(from, to, 0.0f);
}

void mixerOptionsMenu(App& a) {
  MixerViewState& v = a.mixerView;
  if (ImGui::BeginMenu(i18n::tr("Disk recording"))) {
    if (ImGui::MenuItem(i18n::tr("Render armed tracks to wave files..."), keys::label("mixer.renderArmed"), false, !armedTracks(a.doc.song()).empty()))
      renderMixerStems(a, armedTracks(a.doc.song()));
    if (ImGui::MenuItem(i18n::tr("Render selected tracks to wave files..."), keys::label("mixer.renderSelected"))) renderMixerStems(a, mixerSelection(a));
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Arm selected tracks")))
      for (ObjectId id : mixerSelection(a))
        if (const MixerTrack* t = a.doc.song().mixerTrack(id); t && !t->armed) toggleArm(a, id);
    if (ImGui::MenuItem(i18n::tr("Disarm all tracks"), nullptr, false, !armedTracks(a.doc.song()).empty()))
      for (ObjectId id : armedTracks(a.doc.song())) toggleArm(a, id);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Plugin delay compensation"))) {
    bool pdc = a.builder.pdc();
    if (ImGui::MenuItem(i18n::tr("Automatic"), nullptr, pdc)) {
      a.builder.setPdc(!pdc);
      a.syncEngine();
    }
    if (ImGui::MenuItem(i18n::tr("Reset manual latency on all tracks"))) {
      int n = mixops::resetManualLatency(a.doc);
      a.notify(n ? "Reset manual latency on " + std::to_string(n) + " track(s)" : std::string("No track has a manual latency"));
    }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("View"))) {
    ImGui::MenuItem(i18n::tr("Waveforms"), keys::label("mixer.waveforms"), &v.waveforms);
    ImGui::MenuItem(i18n::tr("Routing overview"), nullptr, &v.showRouting);
    ImGui::MenuItem(i18n::tr("Effect slots on strips (extended)"), nullptr, &v.extended);
    ImGui::Separator();
    static const char* layouts[] = {i18n::N_("Compact strips"), i18n::N_("Normal strips"), i18n::N_("Wide strips")};
    for (int k = 0; k < 3; ++k)
      if (ImGui::MenuItem(i18n::tr(layouts[k]), nullptr, v.layout == k)) a.settings.set("ui.mixerLayout", k);
    if (ImGui::BeginMenu(i18n::tr("Rows of tracks"))) {
      for (int r = 1; r <= 4; ++r)
        if (ImGui::MenuItem((std::to_string(r) + " " + (r == 1 ? i18n::tr("row") : i18n::tr("rows"))).c_str(), nullptr, v.rows == r)) v.rows = r;
      ImGui::EndMenu();
    }
    ImGui::Separator();
    static const char* meters[] = {i18n::N_("Peak meters"), i18n::N_("RMS meters"), i18n::N_("Peak + RMS meters")};
    for (int k = 0; k < 3; ++k)
      if (ImGui::MenuItem(i18n::tr(meters[k]), nullptr, v.meterMode == k)) v.meterMode = k;
    ImGui::MenuItem(i18n::tr("Peak hold"), nullptr, &v.peakHold);
    ImGui::MenuItem(i18n::tr("Master meter scale"), nullptr, &v.masterScale);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Add tracks"))) {
    if (ImGui::MenuItem(i18n::tr("Add one")))  // next frame (App::later): the mixer still holds its selected track
      a.later([&a] {
        ObjectId id = a.doc.addMixerTrack();
        if (id) a.selMixer = id;
      });
    if (ImGui::MenuItem(i18n::tr("Add multiple...")))
      menus::openPrompt("Add mixer tracks (how many?)", "4", [&a](const std::string& n) {
        int k = std::atoi(n.c_str());
        if (k > 0) mixops::insertTracks(a.doc, static_cast<int>(a.doc.song().mixer.size()), k);
      });
    if (ImGui::MenuItem(i18n::tr("Increase number of tracks to...")))
      menus::openPrompt("Number of insert tracks", std::to_string(a.doc.song().mixer.size() + 7), [&a](const std::string& n) {
        int added = mixops::growTo(a.doc, std::atoi(n.c_str()));
        a.notify(added ? "Added " + std::to_string(added) + " track(s)" : std::string("The mixer already has that many tracks"));
      });
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Reset selected tracks"))) {
    mixerResetItems(a, mixerSelection(a));
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Trim unused tracks")))
    a.later([&a] {
      int n = ops::trimUnusedMixerTracks(a.doc);
      a.notify(n ? "Removed " + std::to_string(n) + " unused track(s)" : std::string("No unused tracks at the end"));
    });
}

// Strip EQ at the bottom of the inspector, laid out after the reference
// mixer's EQ block: a band view (response curve + band handles) beside three
// vertical gain sliders, with frequency and bandwidth wheels under them.
static void stripEqPanel(App& a, const MixerTrack& t, float iw) {
  const theme::Palette& P = pal();
  ImGui::Dummy(ImVec2(0, theme::kS2));
  ui::Label("EQUALIZER");
  ImDrawList* dl = ImGui::GetWindowDrawList();
  static const char* bandNames[3] = {"Low", "Mid", "High"};
  static const uint32_t bandCol[3] = {0xFFBE5D, 0x7AE4A3, 0x80ACFF};
  auto desc = [](const char* name, const char* unit, double lo, double hi, double def, bool log) {
    ParamDesc d;
    d.name = name, d.unit = unit, d.min = lo, d.max = hi, d.def = def;
    d.scale = log ? ParamScale::Log : ParamScale::Linear;
    return d;
  };
  const ParamDesc gainD = desc("Gain", "dB", -18, 18, 0, false);
  const ParamDesc freqD = desc("Freq", "Hz", 20, 20000, 1000, true);
  const ParamDesc qD = desc("Q", "", 0.1, 10, kStripEqDefQ, true);
  auto edit = [&](size_t bi, int field, float nv) {
    const uint64_t key = (static_cast<uint64_t>(t.id) << 8) | static_cast<uint64_t>(0xE0 + bi);
    a.doc.editMixerTrack(t.id, "change strip EQ", [bi, field, nv](MixerTrack& m) {
      (field == 0 ? m.eqGain : field == 1 ? m.eqFreq : m.eqQ)[bi] = nv;
    }, key + static_cast<uint64_t>(field) * 3);
  };
  const float colW = 26.0f, slidersW = colW * 3, h = 88.0f;
  const float gw = std::max(80.0f, iw - slidersW - theme::kS2);
  ImVec2 p = ImGui::GetCursorScreenPos();
  // Band view.
  {
    ImVec2 q(p.x + gw, p.y + h);
    dl->AddRectFilled(p, q, P.field, theme::kRadiusSm);
    const float mid = p.y + h * 0.5f;
    for (double f : {100.0, 1000.0, 10000.0}) {
      float x = p.x + static_cast<float>(std::log(f / 20.0) / std::log(1000.0)) * gw;
      dl->AddLine(ImVec2(x, p.y + 1), ImVec2(x, q.y - 1), theme::withAlpha(P.lineStrong, 0.35f));
    }
    for (float db : {-12.0f, 12.0f}) {
      float y = std::round(mid - db / 18.0f * (h * 0.5f - 4));
      dl->AddLine(ImVec2(p.x + 1, y), ImVec2(q.x - 1, y), theme::withAlpha(P.lineStrong, 0.25f));
    }
    dl->AddLine(ImVec2(p.x + 1, mid), ImVec2(q.x - 1, mid), theme::withAlpha(P.lineStrong, 0.6f));
    StripEqSettings st;
    st.gain = t.eqGain;
    st.freq = t.eqFreq;
    st.q = t.eqQ;
    const int pts = std::max(16, static_cast<int>(gw / 3));
    std::vector<ImVec2> line;
    line.reserve(static_cast<size_t>(pts) + 1);
    for (int i = 0; i <= pts; ++i) {
      double f = 20.0 * std::pow(1000.0, static_cast<double>(i) / pts);
      double db = st.active() ? 20.0 * std::log10(std::max(1e-6, stripEqMagnitude(st, f, 48000.0))) : 0.0;
      float y = mid - static_cast<float>(std::clamp(db, -18.0, 18.0) / 18.0) * (h * 0.5f - 4);
      line.push_back(ImVec2(p.x + gw * static_cast<float>(i) / pts, y));
    }
    dl->PushClipRect(p, q, true);
    for (size_t i = 0; i + 1 < line.size(); ++i)  // soft fill between the curve and 0 dB
      dl->AddQuadFilled(line[i], line[i + 1], ImVec2(line[i + 1].x, mid), ImVec2(line[i].x, mid), theme::withAlpha(P.knobFill, 0.10f));
    dl->AddPolyline(line.data(), static_cast<int>(line.size()), st.active() ? P.knobFill : P.textFaint, 0, 1.5f);
    for (int b = 0; b < 3; ++b) {  // band handles
      const size_t bi = static_cast<size_t>(b);
      float x = p.x + static_cast<float>(std::log(std::max(20.0f, t.eqFreq[bi]) / 20.0) / std::log(1000.0)) * gw;
      float y = mid - std::clamp(t.eqGain[bi], -18.0f, 18.0f) / 18.0f * (h * 0.5f - 4);
      dl->AddCircleFilled(ImVec2(x, y), 3.5f, theme::rgb(bandCol[b]), 12);
      dl->AddCircle(ImVec2(x, y), 3.5f, theme::withAlpha(P.ink, 0.6f), 12);
    }
    dl->PopClipRect();
    dl->AddRect(p, q, theme::withAlpha(P.ink, 0.4f), theme::kRadiusSm);
  }
  // Gain sliders (centre-zero rails, band-coloured fill), one per band.
  for (int b = 0; b < 3; ++b) {
    const size_t bi = static_cast<size_t>(b);
    ImGui::PushID(b);
    const float sx = p.x + gw + theme::kS2 + colW * static_cast<float>(b) + (colW - 10) * 0.5f;
    ImVec2 r0(sx, p.y), r1(sx + 10, p.y + h);
    ImGui::SetCursorScreenPos(ImVec2(sx - 6, p.y));
    ImGui::InvisibleButton("gain", ImVec2(22, h));
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    const ui::WheelGate wg = ui::wheelGate();  // J-83: a scrolling mixer scrolls over the slider
    const float travel = h - 8;
    float g = t.eqGain[bi];
    if (act && wg.dragOk && ImGui::GetIO().MouseDelta.y != 0)
      edit(bi, 0, std::clamp(g - ImGui::GetIO().MouseDelta.y / travel * 36.0f * (ImGui::GetIO().KeyShift ? 0.2f : 1.0f), -18.0f, 18.0f));
    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !mixerResetSelected(a, mixerParam(t.id, static_cast<MixerParam>(static_cast<uint32_t>(MixerParam::EqLowGain) + static_cast<uint32_t>(b)))))
      edit(bi, 0, 0.0f);
    if (wg.scale > 0 && ImGui::GetIO().MouseWheel != 0) edit(bi, 0, std::clamp(g + ImGui::GetIO().MouseWheel * 0.5f * wg.scale, -18.0f, 18.0f));
    if (wg.hint) ui::Tooltip("Drag to change, Ctrl+wheel to fine-tune");
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    const float cxs = (r0.x + r1.x) * 0.5f, mid = p.y + h * 0.5f;
    const float y = mid - std::clamp(g, -18.0f, 18.0f) / 18.0f * (travel * 0.5f);
    dl->AddRectFilled(ImVec2(cxs - 2, p.y + 4), ImVec2(cxs + 2, p.y + h - 4), P.field, 2);
    const ImU32 fc = act ? theme::rgb(0xFB7962) : theme::rgb(bandCol[b]);
    dl->AddRectFilled(ImVec2(cxs - 2, std::min(mid, y)), ImVec2(cxs + 2, std::max(mid, y)), fc, 2);
    dl->AddLine(ImVec2(cxs - 6, mid), ImVec2(cxs + 6, mid), theme::withAlpha(P.textFaint, 0.6f));
    dl->AddRectFilled(ImVec2(cxs - 6, y - 3), ImVec2(cxs + 6, y + 3), hov || act ? P.knobFill : theme::mix(P.textDim, P.surface600, 0.3f), 2);
    char buf[48];
    std::snprintf(buf, sizeof buf, "%s gain: %+.1f dB", bandNames[b], static_cast<double>(g));
    if (hov || act) a.setHint(std::string(buf) + "   (drag \xC2\xB7 Shift fine \xC2\xB7 double-click reset)");
    if (act) ImGui::SetTooltip(i18n::tr("%+.1f dB"), static_cast<double>(g));
    ImGui::PopID();
  }
  // Frequency and bandwidth wheels under the sliders; values under the band view.
  const float wy = p.y + h + 6;
  for (int b = 0; b < 3; ++b) {
    const size_t bi = static_cast<size_t>(b);
    ImGui::PushID(b);
    const float kx = p.x + gw + theme::kS2 + colW * static_cast<float>(b) + (colW - 18) * 0.5f;
    auto knob = [&](const char* id, const ParamDesc& d, float cur, float y, int field) {
      ImGui::SetCursorScreenPos(ImVec2(kx, y));
      double v = cur;
      bool released = false;
      const MixerParam base = field == 1 ? MixerParam::EqLowFreq : MixerParam::EqLowQ;
      const ParamId pid = mixerParam(t.id, static_cast<MixerParam>(static_cast<uint32_t>(base) + static_cast<uint32_t>(bi)));
      ui::SetNextKnobParam(pid);
      if (ui::Knob(id, &v, d, 9.0f, nullptr, false, &released) && !(ui::LastKnobWasReset() && mixerResetSelected(a, pid)))
        edit(bi, field, static_cast<float>(d.clamp(v)));
      if (released) a.doc.endGesture();
    };
    ParamDesc fd = freqD;
    fd.def = kStripEqDefFreq[bi];
    fd.name = std::string(bandNames[b]) + " frequency";
    ParamDesc bd = qD;
    bd.name = std::string(bandNames[b]) + " bandwidth (Q)";
    knob("f", fd, t.eqFreq[bi], wy, 1);
    knob("q", bd, t.eqQ[bi], wy + 22, 2);
    ImGui::PopID();
  }
  dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(p.x + gw - 34, wy + 4), P.textFaint, "FREQ");
  dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(p.x + gw - 34, wy + 26), P.textFaint, "BW");
  for (int b = 0; b < 3; ++b) {
    const size_t bi = static_cast<size_t>(b);
    char buf[40];
    float fz = t.eqFreq[bi];
    if (fz >= 1000.0f)
      std::snprintf(buf, sizeof buf, "%+.1f  %.1fk", static_cast<double>(t.eqGain[bi]), static_cast<double>(fz) / 1000.0);
    else
      std::snprintf(buf, sizeof buf, "%+.1f  %.0f", static_cast<double>(t.eqGain[bi]), static_cast<double>(fz));
    const float ly = wy + static_cast<float>(b) * 14.0f;
    dl->AddCircleFilled(ImVec2(p.x + 4, ly + 6), 2.5f, theme::rgb(bandCol[b]), 8);
    theme::textEllipsis(dl, a.fontMono, theme::kFontLabel, ImVec2(p.x + 11, ly), gw - 50, P.textDim, buf);
  }
  ImGui::SetCursorScreenPos(ImVec2(p.x, wy + 46));
  ImGui::Dummy(ImVec2(iw, 0));
}

// Mixer toolbar: options menu, layout, rows, extended view, waveforms,
// meter mode, peak hold, routing overview, selection summary.
static void mixerToolbar(App& a) {
  MixerViewState& v = a.mixerView;
  const auto& P = pal();
  ui::BeginToolbar("##mixtb");
  menuButton("mixmenu", "Mixer menu: disk recording, delay compensation, view, tracks", [&a]() { mixerOptionsMenu(a); });
  ImGui::SameLine(0, 6);
  stageui::viewSwitch(a);  // Mix | Stage
  ImGui::SameLine(0, 6);
  if (roomops::roomCount(a.doc.song()) > 1) {  // K-224: only the Stage's shown room
    const bool on = a.settings.getNumber("ui.mix.roomFilter") >= 0.5;
    const std::string label = on ? roomops::roomName(a.doc.song(), stageui::currentRoom(a)) : std::string(i18n::tr("All rooms"));
    if (ui::TextButton(label.c_str(), on, 0, "Show every room's tracks, or only the room the Stage shows (pick it on the Stage)"))
      a.settings.set("ui.mix.roomFilter", on ? 0 : 1);
    ImGui::SameLine(0, 6);
  }
  // J-28: as a thin column the strips are compact and wrap by themselves;
  // strip width and rows stay in the mixer menu.
  const bool column = ImGui::GetWindowWidth() < mixlayout::kColumnBelow;
  // J-38: in a thin column the toolbar drops what doesn't fit (meters / hold
  // stay in the mixer menu) instead of clipping it at the edge.
  auto room = [] { return ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetCursorScreenPos().x - ImGui::GetStyle().WindowPadding.x; };
  if (!column) {
    static const char* layouts[] = {i18n::N_("Compact"), i18n::N_("Normal"), i18n::N_("Wide")};
    static const char* layoutHints[] = {"Compact strips", "Normal strips", "Wide strips"};
    if (ui::Segmented("##layout", layouts, 3, &v.layout, 0, 0, layoutHints)) a.settings.set("ui.mixerLayout", v.layout);
    ui::Hint("Strip width: compact, wide or extra large");
    ImGui::SameLine(0, 6);
    static const char* rows[] = {"1", "2", "3", "4"};
    int r = v.rows - 1;
    if (ui::Segmented("##rows", rows, 4, &r, 22)) v.rows = r + 1;
    ui::Hint("Rows of tracks: inserts wrap into this many rows");
    ImGui::SameLine(0, 6);
    ui::ToolbarDivider();
    ImGui::SameLine(0, 6);
  }
  if (ui::TextButton("Slots", v.extended, 0, "Show every effect slot (name and mix) on the strips")) v.extended = !v.extended;
  ImGui::SameLine(0, 4);
  if (ui::ToggleIcon("wave", ui::Icon::Wave, v.waveforms, ImGui::GetFrameHeight(), keys::withKeys(i18n::N_("Waveforms on the strips (%s)"), {keys::cmdKey("mixer.waveforms", "Alt+W")}))) v.waveforms = !v.waveforms;
  static const char* meters[] = {i18n::N_("Peak"), i18n::N_("RMS"), i18n::N_("Both")};
  const ImGuiStyle& sty = ImGui::GetStyle();
  float meterSegW = 0;
  float meterMax = 0;  // Segmented makes every segment as wide as the widest (translated) label
  for (const char* m : meters) meterMax = std::max(meterMax, ImGui::CalcTextSize(i18n::tr(m)).x + sty.FramePadding.x * 2);
  meterSegW = meterMax * 3 + 4;
  const float holdW = ImGui::CalcTextSize(i18n::tr("Hold")).x + sty.FramePadding.x * 2 + 2,
              routeW = ImGui::CalcTextSize(i18n::tr("Routing")).x + sty.FramePadding.x * 2 + 18;
  ImGui::SameLine(0, 6);
  // J-46: decided once from the room at the first optional group (the routing
  // check used to run after "Hold" had ended the line, where the cursor is
  // back at the left edge, so "Routing" was always drawn and clipped).
  mixlayout::ToolbarFit fit{true, true, true};
  if (column) fit = mixlayout::toolbarFit(room(), meterSegW, 4 + holdW, 12 + routeW);
  if (fit.meters) {
    ui::Segmented("##meter", meters, 3, &v.meterMode, 0, 0, nullptr);
    ui::Hint("Meters: peak, RMS (average level) or both");
    ImGui::SameLine(0, 4);
    if (fit.hold && ui::TextButton("Hold", v.peakHold, 0, "Meters hold their peaks for a moment")) v.peakHold = !v.peakHold;
  }
  if (fit.routing) {
    ImGui::SameLine(0, 6);
    ui::ToolbarDivider();
    ImGui::SameLine(0, 6);
    if (ui::TextButton("Routing", v.showRouting, 0, "Routing overview: every route between the tracks")) v.showRouting = !v.showRouting;
  }
  // GitHub #58: how many tracks have no strip of their own; the button lists them (a click shows one)
  // with Show all at the end.
  if (const std::string hl = mixhideui::hiddenLabel(a.doc.song()); !hl.empty()) {
    ImGui::SameLine(0, 6);
    if (!column || room() >= ImGui::CalcTextSize(hl.c_str()).x + 16) {
      if (ui::TextButton(hl.c_str(), false, 0, "Tracks hidden from the mixer (they still play): click to show them")) ImGui::OpenPopup("##mixhidden");
      devMenuItem("mixer hidden"), devNoteRect("mixhidden");
    } else {  // a thin column: the eye alone (its hint has the count)
      const std::string hint = hl + ": " + i18n::tr("Tracks hidden from the mixer (they still play): click to show them");
      if (ui::IconButton("##mixhiddenicon", ui::Icon::EyeOff, false, 22.0f, hint.c_str())) ImGui::OpenPopup("##mixhidden");
      devMenuItem("mixer hidden"), devNoteRect("mixhidden");
    }
    if (ImGui::BeginPopup("##mixhidden")) {
      mixhideui::hiddenMenu(a);
      ImGui::EndPopup();
    }
  }
  const auto selIds = mixerSelection(a);
  // Status texts after the buttons: dropped in a thin column when they would clip.

  auto status = [&](ImU32 col, const std::string& t) {
    ImGui::SameLine(0, 10);
    if (column && room() < ImGui::CalcTextSize(t.c_str()).x) return;
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(col), "%s", t.c_str());
  };
  if (selIds.size() > 1) status(P.textDim, std::to_string(selIds.size()) + " tracks selected");
  if (const size_t armed = armedTracks(a.doc.song()).size()) status(P.danger, std::to_string(armed) + " armed");
  ui::EndToolbar();
}

// The wide mixer's strips, after they are drawn (a fader or knob under the
// pointer has had its turn): the wheel scrolls them sideways, at the
// playlist's speed; when they are taller than the pane, the vertical wheel
// scrolls up and down and Shift goes sideways.
static void wheelScrollStrips() {
  constexpr float kSidewaysNotch = 80.0f;
  const ImGuiIO& io = ImGui::GetIO();
  if (io.KeyCtrl) return;
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  const float vertical = ui::wheelTaken() ? 0.0f : io.MouseWheel;
  const bool sidewaysWheel = std::fabs(io.MouseWheelH) >= std::fabs(vertical);
  const float wheel = sidewaysWheel ? io.MouseWheelH : vertical;
  if (wheel == 0) return;
  const bool notch = smoothscroll::isNotch(wheel);
  if (!sidewaysWheel && !io.KeyShift && w->ScrollMax.y > 0) {
    scrollui::scrollWindow(w, 1, -wheel * std::trunc(std::min(5.0f * w->FontRefSize, w->InnerRect.GetHeight() * 0.67f)), notch);
    ui::wheelPaneScrolled();
  } else if (w->ScrollMax.x > 0) {
    scrollui::scrollWindow(w, 0, -wheel * kSidewaysNotch, notch);
    ui::wheelPaneScrolled();
  }
}

// GitHub #46: the strip drag after the strips are drawn (see StripDrag): the drop point from the
// strips' rectangles, the insertion line, Esc, the edges scrolling the pane, the move on release.
static void updateStripDrag(App& a, bool column) {
  StripDrag& d = gStripDrag;
  if (d.pressed == kNoId) return;
  const Song& s = a.doc.song();
  const ImGuiIO& io = ImGui::GetIO();
  const bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
  if (!s.mixerTrack(d.pressed)) {
    d = StripDrag{};
    return;
  }
  if (down && !d.active && !d.cancelled && !ImGui::GetDragDropPayload() &&
      std::hypot(io.MousePos.x - d.at.x, io.MousePos.y - d.at.y) > 5.0f) {
    d.active = true;
    const std::set<ObjectId>& sel = a.mixerView.sel;
    std::set<ObjectId> moving = sel.count(d.pressed) ? sel : std::set<ObjectId>{d.pressed};
    moving.erase(s.masterId());
    d.ids = mixops::inMixerOrder(s, moving);
  }
  if (down && d.active && !d.cancelled && (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
    d.cancelled = true;
    a.setHint(i18n::tr("Move cancelled"));
  }
  if (d.active && !d.cancelled && noteref::overPage(io.MousePos)) {  // c080: onto a notes page: a reference, no move
    if (down) {
      noteref::hoverCarry(noteref::mixerRef(a, d.pressed));
    } else {
      noteref::carry(noteref::mixerRef(a, d.pressed));
      d.cancelled = true;
    }
  }
  if (down && d.active && !d.cancelled && !gStripRects.empty()) {
    const auto& P = pal();
    const ImVec2 m = io.MousePos;
    const float gap = 2.0f;
    // The strip the drop is next to: one in the pointer's row whose span (with the gaps) holds it,
    // else the nearest one in that row, else the nearest one.
    const StripRect* best = nullptr;
    float bestD = 1e30f;
    bool inRow = false;
    for (const StripRect& r : gStripRects) {
      const bool row = m.y >= r.a.y && m.y < r.b.y;
      const float dx = m.x < r.a.x - gap ? r.a.x - gap - m.x : m.x > r.b.x + gap ? m.x - r.b.x - gap : 0.0f;
      const float dy = row ? 0.0f : std::min(std::fabs(m.y - r.a.y), std::fabs(m.y - r.b.y));
      const float dist = row ? dx : 1e6f + dx + dy;
      if ((row && !inRow) || dist < bestD) best = &r, bestD = dist, inRow = inRow || row;
    }
    const bool after = best->i == 0 || m.x >= (best->a.x + best->b.x) * 0.5f;
    d.before = best->i == 0 ? 1 : static_cast<int>(best->i) + (after ? 1 : 0);
    d.dock = best->i == 0 ? trackorder::kKeepDock : std::clamp(s.mixer[best->i].dock, -1, 1);
    if (column && d.dock > 0) d.dock = trackorder::kKeepDock;  // the thin mixer shows no right dock
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (const StripRect& r : gStripRects)  // the strips that move, lit
      if (std::find(d.ids.begin(), d.ids.end(), s.mixer[r.i].id) != d.ids.end())
        dl->AddRectFilled(r.a, r.b, theme::withAlpha(P.hot, 0.14f), theme::kRadius);
    const float x = std::round(after ? best->b.x + gap * 0.5f : best->a.x - gap * 0.5f);
    dl->AddRectFilled(ImVec2(x - 1.5f, best->a.y), ImVec2(x + 1.5f, best->b.y), P.hot, 1.0f);
    dl->AddTriangleFilled(ImVec2(x - 5, best->a.y), ImVec2(x + 5, best->a.y), ImVec2(x, best->a.y + 6), P.hot);
    dl->AddTriangleFilled(ImVec2(x - 5, best->b.y), ImVec2(x + 5, best->b.y), ImVec2(x, best->b.y - 6), P.hot);
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    a.setHint(d.ids.size() > 1 ? i18n::tr("Drop to move the tracks here \xC2\xB7 Esc: cancel") : i18n::tr("Drop to move the track here \xC2\xB7 Esc: cancel"));
    // Near an edge of the pane the strips scroll along.
    const ImVec2 w0 = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    if (!column) {
      if (m.x < w0.x + 24) ImGui::SetScrollX(std::max(0.0f, ImGui::GetScrollX() - 10.0f));
      else if (m.x > w0.x + ws.x - 24) ImGui::SetScrollX(std::min(ImGui::GetScrollMaxX(), ImGui::GetScrollX() + 10.0f));
    } else {
      if (m.y < w0.y + 24) ImGui::SetScrollY(std::max(0.0f, ImGui::GetScrollY() - 10.0f));
      else if (m.y > w0.y + ws.y - 24) ImGui::SetScrollY(std::min(ImGui::GetScrollMaxY(), ImGui::GetScrollY() + 10.0f));
    }
  }
  if (!down) {
    if (d.active && !d.cancelled && d.before >= 1 && !d.ids.empty()) {
      const std::vector<ObjectId> ids = d.ids;
      if (trackorder::moveMixerTracks(a.doc, ids, d.before, d.dock)) {
        a.mixerView.sel = std::set<ObjectId>(ids.begin(), ids.end());
        a.selMixer = d.pressed;
      }
    }
    d = StripDrag{};
  }
}

// K-224: a thin line in the colour of the strip's Stage room along its foot (projects with rooms).
static void roomLine(App& a, size_t i, ImVec2 p, float w, float h) {
  const Song& s = a.doc.song();
  const int r = roomops::trackRoom(s, s.mixer[i]);
  ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x + 2, p.y + h - 3), ImVec2(p.x + w - 2, p.y + h - 1), theme::content(roomops::roomColor(s, r)), 1.0f);
  if (ImGui::IsMouseHoveringRect(ImVec2(p.x, p.y + h - 5), ImVec2(p.x + w, p.y + h + 1))) ui::Tooltip(roomops::roomName(s, r).c_str());
}

void drawMixer(App& a) {
  if (!a.showMixer) {
    drawRoutingOverview(a);
    return;
  }
  if (!ui::BeginDockWindow("Mixer", &a.showMixer, ImVec2(1000, 400))) {
    ui::EndDockWindow();
    drawRoutingOverview(a);
    return;
  }
  if (trackerpages::active(a) && !a.showStage) {  // K-106: the Tracker's Mix page (the same tracks, its own look)
    trackerpages::mixer(a);
    ui::EndDockWindow();
    drawRoutingOverview(a);
    return;
  }
  const auto& P = pal();
  const Song& s = a.doc.song();
  MixerViewState& v = a.mixerView;
  if (!s.mixerTrack(a.selMixer) && !s.mixer.empty()) a.selMixer = s.masterId();
  for (auto it = v.sel.begin(); it != v.sel.end();) it = s.mixerTrack(*it) ? std::next(it) : v.sel.erase(it);
  if (layoutui::active() == layout::Preset::Logic && layoutui::shellBuilt(a, layout::Preset::Logic) && !a.showStage) {  // K-112b
    if (!a.settings.getBool("ui.logicMixerDetail")) {
      layoutparts::logicMixer(a);
      ui::EndDockWindow();
      drawRoutingOverview(a);
      return;
    }
    if (ui::TextButton("Channel strips", false, 0, "Back to the channel strips with a legend")) a.settings.set("ui.logicMixerDetail", false);
    ImGui::SameLine(0, 6);
  }
  if (layoutui::active() == layout::Preset::Live && layoutui::shellBuilt(a, layout::Preset::Live) && !a.showStage) {
    // K-112c (round 38): the Clips mixer band shows the session strips under the arrangement (357),
    // the same controls as the clip grid's foot; the Stage view stays as it is.
    livelook::drawMixerBand(a);
    ui::EndDockWindow();
    drawRoutingOverview(a);
    return;
  }
  if (a.showStage) {  // the Stage view: the same tracks on a stage (app/StageView.h)
    stageui::drawBody(a);
    ui::EndDockWindow();
    drawRoutingOverview(a);
    return;
  }
  if (!v.layoutOverride) v.layout = std::clamp(static_cast<int>(a.settings.getNumber("ui.mixerLayout")), 0, 2);  // View > Mixer layout
  const MixerTrack* sel = s.mixerTrack(a.selMixer);
  // Mixer shortcuts while the window has focus.
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput) {
    if (keys::pressed("mixer.renderArmed")) renderMixerStems(a, armedTracks(s));
    if (keys::pressed("mixer.renderSelected")) renderMixerStems(a, mixerSelection(a));
    if (keys::pressed("mixer.waveforms")) v.waveforms = !v.waveforms;
  }
  mixerToolbar(a);
  sel = s.mixerTrack(a.selMixer);  // the toolbar's menus may have replaced the mixer
  const float W = ImGui::GetContentRegionAvail().x, Hm = ImGui::GetContentRegionAvail().y;
  // J-28: docked as a thin column (the default workspace) the mixer stacks:
  // compact strips wrap into as many rows as needed (vertical scrolling, every
  // strip whole and readable) and the inspector sits below them when the
  // column is tall enough.
  // J-38: the thin layout comes from mixlayout::compute (core/MixerLayout.h):
  // strips flow into rows that fill the width (master included), rows keep a
  // usable fader height (scrolling rather than squashing), the inspector stacks
  // below when there is room for it.
  const bool column = W < mixlayout::kColumnBelow;
  const bool groups = !mixops::groupNames(s).empty();
  // K-224: with the room filter applied. GitHub #58: hidden tracks left out, a folded group as one
  // slim strip where its first member stands, narrow tracks slim.
  std::vector<mixhide::Entry> entries = mixhide::arrange(s, visibleOrder(a));
  // Group bus members are nested under their bus; visible only when the bus is expanded.
  v.nestedTracks.clear();
  {
    std::set<ObjectId> nestedIds;
    for (size_t i = 1; i < s.mixer.size(); ++i) {
      const ObjectId bid = s.mixer[i].id;
      const int g = groupBus::groupForBus(s, bid);
      if (g < 0) continue;
      for (ObjectId m : groupBus::memberTracks(s, g)) if (m != bid) nestedIds.insert(m);
    }
    std::vector<mixhide::Entry> withNested;
    for (const mixhide::Entry& e : entries) {
      if (e.index != 0 && nestedIds.count(s.mixer[e.index].id)) continue;
      withNested.push_back(e);
      if (e.index == 0) continue;
      const ObjectId bid = s.mixer[e.index].id;
      const int g = groupBus::groupForBus(s, bid);
      if (g < 0) continue;
      if (!a.mixerView.expandedBuses.count(bid)) continue;
      for (ObjectId m : groupBus::memberTracks(s, g)) {
        if (m == bid) continue;
        const int mi = s.mixerIndex(m);
        if (mi <= 0 || mixhide::trackHidden(s, static_cast<size_t>(mi))) continue;
        withNested.push_back(mixhide::Entry{static_cast<size_t>(mi), mixhide::Show::Strip, {}, 0});
        v.nestedTracks.insert(static_cast<size_t>(mi));
      }
    }
    entries = std::move(withNested);
  }
  std::vector<size_t> order;
  std::map<size_t, mixhide::Entry> slim;  // mixer index -> its slim strip
  for (const mixhide::Entry& e : entries) {
    order.push_back(e.index);
    if (e.show != mixhide::Show::Strip) slim[e.index] = e;
  }
  auto widthOf = [&slim](size_t i, float normal) { return slim.count(i) ? mixhideui::kSlimW : normal; };
  const bool rooms = roomops::roomCount(s) > 1;
  // The thin mixer's flow: the left dock first (the master leads), then the others.
  std::vector<size_t> flow;
  for (size_t i : order)
    if (i == 0 || std::clamp(s.mixer[i].dock, -1, 1) < 0) flow.push_back(i);
  for (size_t i : order)
    if (i != 0 && std::clamp(s.mixer[i].dock, -1, 1) >= 0) flow.push_back(i);
  mixlayout::Layout ml;
  if (column) {
    mixlayout::Input in;
    in.width = W, in.height = Hm;
    in.strips = static_cast<int>(order.size());
    for (size_t i : flow) in.widths.push_back(slim.count(i) ? mixhideui::kSlimW : 0.0f);
    in.masterScaleW = v.masterScale ? 16.0f : 0.0f;
    in.masterExtra = 8.0f + in.masterScaleW;
    in.minStripH = minStripHeight(v);
    in.bandH = groups ? 14.0f : 0.0f;
    in.padding = theme::kS2;
    ml = mixlayout::compute(in);
  }
  // J-83: the thin mixer scrolls with the wheel; its faders, knobs and slots
  // take the wheel only after a click or with Ctrl (Settings > Interface).
  // Read every frame: resizing across the breakpoint flips it at once.
  const bool wheelScrolls = wheelroute::paneScrolls(wheelroute::modeFromSetting(a.settings.getNumber("ui.mixerWheel")), column);
  gMixerWheelScrolls = wheelScrolls;
  ui::WheelPolicyScope wheelScope(wheelScrolls);
  const bool showInspector = !column || ml.showInspector;
  // K-338: side by side, the strips zone keeps to its content and the inspector takes the rest;
  // the line between them drags to give the inspector a width of its own (0: automatic).
  float inspectorW = 0;
  if (!column) {
    mixlayout::WideInput wi;
    wi.left = wi.middle = wi.right = 0;
    wi.stripW = stripDims(v.layout).w;
    for (size_t i : order) {
      const int dock = i == 0 ? -1 : std::clamp(s.mixer[i].dock, -1, 1);
      ++(dock < 0 ? wi.left : dock > 0 ? wi.right : wi.middle);
      const float saved = wi.stripW - widthOf(i, wi.stripW);  // GitHub #58: slim strips
      if (dock < 0) wi.leftSaved += saved;
      else if (dock > 0) wi.rightSaved += saved;
      else wi.middleW.push_back(widthOf(i, wi.stripW));
    }
    wi.rows = v.rows;
    wi.masterW = wi.stripW + 8 + (v.masterScale ? 16.0f : 0.0f);
    wi.dividerW = theme::kS3;
    wi.padding = theme::kS2;
    inspectorW = mixlayout::wideInspectorW(W, mixlayout::wideContentW(wi), static_cast<float>(a.settings.getNumber("ui.mixerInspectorW")));
  }
  const float inspectorH = column ? ml.inspectorH : 0.0f;

  // ---------------- strips ----------------
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS2, theme::kS2));
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 8.0f);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.dark ? P.well : P.surface900));
  ImGui::BeginChild("##strips", ImVec2(showInspector && !column ? -inspectorW : 0, showInspector && column ? -inspectorH : 0),
                    ImGuiChildFlags_AlwaysUseWindowPadding, column ? 0 : ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse);  // the wide mixer routes the wheel itself (wheelScrollStrips)
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);
  gMixerStripsScroll = ImGui::GetScrollY();
  gMixerStripsScrollX = ImGui::GetScrollX();
  gStripRects.clear();
  {
    StripCtx ctx;
    ctx.focus = sel;
    ctx.dims = stripDims(column ? static_cast<int>(ml.stripW >= 66.0f ? MixerViewState::Wide : MixerViewState::Compact) : v.layout);
    ctx.masterScale = !column || ml.masterScale;
    const float stripW = ctx.dims.w, masterW = stripW + 8 + (v.masterScale ? 16.0f : 0.0f), gap = 2.0f;
    const float bandH = groups ? 14.0f : 0.0f;
    const int rows = std::clamp(v.rows, 1, 4);
    // GitHub #58: a slim strip for a narrow track or a folded group, else the full strip.
    auto drawAny = [&](size_t i, ImVec2 p, float w, float h) {
      if (const auto it = slim.find(i); it != slim.end()) drawSlimStrip(a, it->second, p, w, h);
      else drawStrip(a, i, p, w, h, ctx);
    };
    if (column) {  // J-38: flowed rows (see above)
      const ImVec2 o = ImGui::GetCursorScreenPos();
      const bool cull = !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && !ImGui::GetDragDropPayload();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      for (size_t k = 0; k < flow.size() && k < ml.cells.size(); ++k) {
        const mixlayout::Cell& c = ml.cells[k];
        const ImVec2 p(o.x + c.x, o.y + static_cast<float>(c.row) * ml.rowPitch + bandH);
        const MixerTrack& t = s.mixer[flow[k]];
        if (groups && !t.group.empty()) {  // group band: a rule above the strip, the label where a run starts
          const ImU32 gc = theme::mix(P.textDim, theme::rgb(t.color), 0.5f);
          dl->AddRectFilled(ImVec2(p.x, p.y - bandH + 9), ImVec2(p.x + c.w + gap, p.y - bandH + 11), gc);
          const bool startRun = k == 0 || s.mixer[flow[k - 1]].group != t.group || ml.cells[k - 1].row != c.row;
          if (startRun) {
            const ImVec2 ts = a.fontMono->CalcTextSizeA(9.0f, 1e9f, 0, t.group.c_str());
            dl->AddRectFilled(ImVec2(p.x, p.y - bandH), ImVec2(p.x + std::min(ts.x + 8, c.w), p.y - bandH + 11), P.surface800, 2);
            dl->PushClipRect(ImVec2(p.x, p.y - bandH), ImVec2(p.x + c.w, p.y), true);
            dl->AddText(a.fontMono, 9.0f, ImVec2(p.x + 4, p.y - bandH), t.groupLink ? P.hot : P.text, t.group.c_str());  // K-238: lit when linked
            dl->PopClipRect();
          }
        }
        if (!cull || ImGui::IsRectVisible(p, ImVec2(p.x + c.w, p.y + ml.rowH))) drawAny(flow[k], p, c.w, ml.rowH);
        if (rooms && flow[k] != 0) roomLine(a, flow[k], p, c.w, ml.rowH);
      }
      ImGui::SetCursorScreenPos(ImVec2(o.x + ml.addX + 4, o.y + static_cast<float>(ml.addRow) * ml.rowPitch + bandH));
      if (ui::IconButton("addtrack", ui::Icon::Plus, false, 28, "Add a mixer track"))
        a.later([&a] {  // next frame: the inspector still holds the selected track
          ObjectId id = a.doc.addMixerTrack();
          if (id) a.selMixer = id;
        });
      ImGui::SetCursorScreenPos(o);
      const int rowsAll = std::max(ml.rows, ml.addRow + 1);
      ImGui::Dummy(ImVec2(ml.contentW, static_cast<float>(rowsAll) * ml.rowPitch - mixlayout::kRowGap));
    } else {
    const float avail = ImGui::GetContentRegionAvail().y - (ImGui::GetScrollMaxX() > 0 ? 8.0f : 0.0f);
    const float rowH = column ? minStripHeight(v)
                              : std::max(minStripHeight(v), (avail - static_cast<float>(rows) * bandH - static_cast<float>(rows - 1) * 6.0f) / static_cast<float>(rows));
    const ImVec2 o = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // Sections: left dock (master first), middle (wraps into rows), right dock.
    std::vector<size_t> left, middle, right;
    for (size_t i : order) {
      const int dock = i == 0 ? -1 : std::clamp(s.mixer[i].dock, -1, 1);
      (dock < 0 ? left : dock > 0 && !column ? right : middle).push_back(i);
    }
    struct Placed {
      size_t i;
      ImVec2 p;
      float w;
    };
    std::vector<Placed> placed;
    // K-338: the master zone (the left dock) spans every row, so nothing is left empty under it.
    const float zoneH = mixlayout::masterZoneH(rows, rowH, bandH, 6.0f);
    float x = o.x;
    for (size_t k = 0; k < left.size(); ++k) {
      const size_t i = left[k];
      const float w = i == 0 ? masterW : widthOf(i, stripW);
      placed.push_back({i, ImVec2(x, o.y + bandH), w});
      x += w + gap;
    }
    if (!left.empty()) {  // divider after the left dock
      x += theme::kS3 - gap;
      dl->AddLine(ImVec2(x - theme::kS3 * 0.5f - 0.5f, o.y + bandH + 8), ImVec2(x - theme::kS3 * 0.5f - 0.5f, o.y + bandH + zoneH - 8), P.line);
    }
    const size_t leftCount = placed.size();
    const size_t perRow = (middle.size() + static_cast<size_t>(rows) - 1) / static_cast<size_t>(rows);
    const float midX = x;
    float midEnd = midX;
    float rowX = midX;
    for (size_t k = 0; k < middle.size(); ++k) {
      const size_t row = perRow ? k / perRow : 0, col = perRow ? k % perRow : 0;
      if (col == 0) rowX = midX;
      const float w = widthOf(middle[k], stripW);  // GitHub #58: slim strips
      ImVec2 p(rowX, o.y + static_cast<float>(row) * (rowH + bandH + 6.0f) + bandH);
      placed.push_back({middle[k], p, w});
      rowX += w + gap;
      midEnd = std::max(midEnd, p.x + w);
    }

    x = midEnd + gap;
    // Add-track button after the middle section.
    ImGui::SetCursorScreenPos(ImVec2(x + theme::kS1, o.y + bandH));
    if (ui::IconButton("addtrack", ui::Icon::Plus, false, 28, "Add a mixer track"))
      a.later([&a] {  // next frame: the strips and the inspector still hold the mixer's tracks
        ObjectId id = a.doc.addMixerTrack();
        if (id) a.selMixer = id;
      });
    x += 40;
    if (!right.empty()) {
      dl->AddLine(ImVec2(x - 6.5f, o.y + bandH + 8), ImVec2(x - 6.5f, o.y + bandH + rowH - 8), P.line);
      for (size_t i : right) {
        const float w = widthOf(i, stripW);  // GitHub #58: slim strips
        placed.push_back({i, ImVec2(x, o.y + bandH), w});
        x += w + gap;
      }
    }
    // The master stays docked at the pane's left edge: the other strips scroll under it. It keeps
    // its place in the flow (nothing moves at scroll 0) but is drawn last, at the content origin,
    // and the strips it covers are clipped to its right so its controls keep the clicks.
    const float pinX = o.x + ImGui::GetScrollX();
    const Placed* masterPl = nullptr;
    for (const Placed& pl : placed)
      if (pl.i == 0) masterPl = &pl;
    const float pinRight = masterPl ? pinX + masterPl->w + gap : 0.0f;
    const ImVec2 winPos = ImGui::GetWindowPos(), winSize = ImGui::GetWindowSize();
    auto underMaster = [&](const ImVec2& p, float w) {
      return masterPl && p.x < pinRight && p.x + w > pinX;
    };
    auto pushUnderMasterClip = [&] {
      ImGui::PushClipRect(ImVec2(pinRight, winPos.y), ImVec2(winPos.x + winSize.x, winPos.y + winSize.y), true);
    };
    // Group bands above the strips: one label per run of neighbours.
    if (groups)
      for (size_t k = 0; k < placed.size(); ++k) {
        const MixerTrack& t = s.mixer[placed[k].i];
        if (t.group.empty()) continue;
        const bool clipped = placed[k].i != 0 && underMaster(placed[k].p, placed[k].w);
        if (clipped) dl->PushClipRect(ImVec2(pinRight, placed[k].p.y - bandH), ImVec2(winPos.x + winSize.x, placed[k].p.y), true);
        const bool startRun = k == 0 || s.mixer[placed[k - 1].i].group != t.group || placed[k - 1].p.y != placed[k].p.y;
        const ImVec2 p(placed[k].p.x, placed[k].p.y - bandH);
        const ImU32 gc = theme::mix(P.textDim, theme::rgb(t.color), 0.5f);
        dl->AddRectFilled(ImVec2(p.x, p.y + 9), ImVec2(p.x + placed[k].w + gap, p.y + 11), gc);
        if (startRun) {
          // GitHub #58: the label kept to its run (a folded group's run is one slim strip)
          float runW = placed[k].w;
          for (size_t j = k + 1; j < placed.size() && s.mixer[placed[j].i].group == t.group && placed[j].p.y == placed[k].p.y; ++j)
            runW = placed[j].p.x + placed[j].w - placed[k].p.x;
          ImVec2 ts = a.fontMono->CalcTextSizeA(9.0f, 1e9f, 0, t.group.c_str());
          dl->AddRectFilled(ImVec2(p.x, p.y), ImVec2(p.x + std::min(ts.x + 8, runW), p.y + 11), P.surface800, 2);
          dl->PushClipRect(ImVec2(p.x, p.y), ImVec2(p.x + runW, p.y + bandH), true);
          dl->AddText(a.fontMono, 9.0f, ImVec2(p.x + 4, p.y), t.groupLink ? P.hot : P.text, t.group.c_str());  // K-238: lit when linked
          dl->PopClipRect();
        }
        if (clipped) dl->PopClipRect();
      }
    // Strips scrolled out of view are skipped (hundreds of inserts: J-25) unless
    // a menu is open (it may belong to one of them) or a drag is under way.
    const bool cull = !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && !ImGui::GetDragDropPayload();
    for (size_t k = 0; k < placed.size(); ++k) {
      const auto& pl = placed[k];
      if (pl.i == 0 && masterPl) continue;  // the master, pinned, drawn last
      const float h = k < leftCount ? zoneH : rowH;
      const bool clipped = underMaster(pl.p, pl.w);
      if (clipped) pushUnderMasterClip();
      if (!cull || ImGui::IsRectVisible(pl.p, ImVec2(pl.p.x + pl.w, pl.p.y + h))) {
        drawAny(pl.i, pl.p, pl.w, h);

        if (rooms) roomLine(a, pl.i, pl.p, pl.w, h);
      }
      if (clipped) ImGui::PopClipRect();
    }
    if (masterPl)  // on top of the strips that scrolled under it
      drawAny(masterPl->i, ImVec2(pinX, masterPl->p.y), masterPl->w, zoneH);
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(x - o.x + 8, static_cast<float>(rows) * (rowH + bandH + 6.0f) - 6.0f));
    }
  }
  updateStripDrag(a, column);
  sel = s.mixerTrack(a.selMixer);  // a strip dropped in a new place is a whole-song edit that replaces the mixer
  if (!column && ImGui::IsWindowHovered()) wheelScrollStrips();
  ImGui::EndChild();

  // ---------------- inspector ----------------
  if (showInspector) {
    if (!column) ImGui::SameLine(0, 0);
    ImVec2 ip = ImGui::GetCursorScreenPos();
    if (column) {
      ImGui::GetWindowDrawList()->AddLine(ip, ImVec2(ip.x + ImGui::GetContentRegionAvail().x, ip.y), P.line);
    } else {
      ImGui::GetWindowDrawList()->AddLine(ip, ImVec2(ip.x, ip.y + ImGui::GetContentRegionAvail().y), P.line);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS3, theme::kS3));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(theme::kS1, theme::kS1));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.surface900));
    ImGui::BeginChild("##inspector", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleColor();
    if (!column) {
      // K-338: the inspector's left edge drags (inside the inspector, which sits over the mixer
      // window); a double-click goes back to the automatic width.
      // Read by hand rather than as an item, so the inspector's scroll range stays its own.
      static bool dragging = false;
      const ImVec2 wp = ImGui::GetWindowPos(), m = ImGui::GetIO().MousePos;
      const float wh = ImGui::GetWindowHeight(), right = wp.x + ImGui::GetWindowWidth();
      devNoteRectAt("mixsplit", wp.x, wp.y, wp.x + 6, wp.y + wh);
      const bool hov = ImGui::IsWindowHovered() && !ImGui::IsAnyItemActive() && m.x >= wp.x && m.x < wp.x + 6 && m.y >= wp.y && m.y < wp.y + wh;
      if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) dragging = true;
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) dragging = false;
      if (hov || dragging) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
      if (hov && !dragging) a.setHint(i18n::tr("Drag to resize the inspector (double-click: automatic)"));
      if (dragging && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f))
        a.settings.set("ui.mixerInspectorW", static_cast<double>(std::round(std::clamp(right - m.x, mixlayout::kInspectorMinW,
                                                                                        std::max(mixlayout::kInspectorMinW, W - mixlayout::kStripsMinW)))));
      if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) a.settings.set("ui.mixerInspectorW", 0), dragging = false;
      if (hov || dragging) ImGui::GetWindowDrawList()->AddLine(ImVec2(wp.x + 1, wp.y), ImVec2(wp.x + 1, wp.y + wh), P.hot, 2.0f);
    }
    if (sel) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      size_t si = static_cast<size_t>(s.mixerIndex(sel->id));
      const float iw = ImGui::GetContentRegionAvail().x;
      // Header: colour, icon, name, role.
      {
        ImVec2 p = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(ImVec2(p.x, p.y + 2), ImVec2(p.x + 4, p.y + 20), theme::rgb(sel->color), 2);
        float nx = p.x + 12;
        if (sel->icon) {
          trackicons::draw(dl, sel->icon, ImVec2(p.x + 21, p.y + 11), 16, P.text);
          nx += 22;
        }
        std::string role = si == 0 ? "Master" : "Insert " + std::to_string(si);
        if (role == mixerTrackName(s, si)) role.clear();  // don't repeat the default name
        float rw = role.empty() ? 0.0f : a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, role.c_str()).x;
        theme::textEllipsis(dl, a.fontBold, theme::kFontTitle, ImVec2(nx, p.y + 2), iw - rw - (nx - p.x) - 12, P.text, mixerTrackName(s, si).c_str());
        if (!role.empty()) dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(p.x + iw - rw, p.y + 6), P.textFaint, role.c_str());
        ImGui::Dummy(ImVec2(iw, 22));
      }
      // Latency (own effects, manual offset, input) and CPU.
      const ProgMixer* pm = progMixer(a, sel->id);
      {
        const double sr = a.engine.sampleRate();
        std::string line;
        if (pm && pm->latOwn > 0)
          line = "Latency " + std::to_string(pm->latOwn) + " smp (" + latencyLabel(pm->latOwn, sr) + ")";
        else
          line = "No latency";
        if (pm && pm->latIn > 0) line += " \xC2\xB7 input " + latencyLabel(pm->latIn, sr);
        if (pm && !a.builder.pdc()) line += " \xC2\xB7 compensation off";
        if (a.engine.profiling()) {
          char b[32];
          std::snprintf(b, sizeof b, " \xC2\xB7 CPU %.1f%%", a.perf.insertTotal(sel->id) * 100.0f);
          line += b;
        }
        ImGui::PushFont(a.fontMono, theme::kFontLabel);
        ImGui::TextColored(theme::vec(P.textDim), "%s", line.c_str());
        ImGui::PopFont();
        ui::Hint("Latency this track's effects (and its manual setting) add, and how late its input arrives (delay compensation lines up every path)");
      }
      ImGui::Dummy(ImVec2(0, theme::kS1));
      mixerInputPanel(a, *sel, iw);  // J-8: audio input, monitoring, arm
      ui::Label("EFFECTS");
      const float rowH = 24.0f;
      // Q-8: the mouse wheel over an effect's slot moves the effect up / down
      // (the reference: plain wheel, the pointer then follows the effect, so
      // the next notches keep moving it; here the moved effect stays the
      // wheel's target while the pointer rests). Rows glide to their new place.
      ImGuiIO& wio = ImGui::GetIO();
      // J-83: in a scrolling mixer the slot list scrolls with the plain wheel;
      // a slot moves only after a click on it (wheel focus) or with Ctrl, and
      // a running pane scroll never moves one (see core/WheelRoute.h).
      const bool thinWheel = ui::wheelPaneScrolls();
      const bool wheelMove = wio.MouseWheel != 0 && (thinWheel ? !ui::wheelScrolling() : keys::modifierExact("mixer.slotWheelMove"));
      bool wheelDone = false;
      if (wheelMove && (!thinWheel || ui::wheelModifierHeld() || ui::wheelFocusActive()) && slotWheel.track == sel->id && slotWheel.slot >= 0 && ImGui::GetTime() - slotWheel.time < 2.0 &&
          std::fabs(wio.MousePos.x - slotWheel.at.x) + std::fabs(wio.MousePos.y - slotWheel.at.y) < 3.0f &&
          ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
        wheelSlot(a, sel->id, slotWheel.slot, wio);
        wheelDone = true;
        if (thinWheel) ui::wheelClaim();
      }
      for (int k = 0; k < kEffectSlots; ++k) {
        const EffectSlot& es = sel->slots[static_cast<size_t>(k)];
        ImGui::PushID(k);
        const PluginInfo* info = findPlugin(es.plugin.type);
        const ImVec2 rowBase = ImGui::GetCursorScreenPos();
        ImVec2 q(rowBase.x, rowBase.y + slotGlideOffset(sel->id, k) * (rowH + 2));
        const bool missingHosted = !info && isHostedType(es.plugin.type);
        const bool occupied = info != nullptr || missingHosted;
        std::string slotDisplayName;
        host::MissingStatus missStatus = host::MissingStatus::Installed;
        if (missingHosted) {
          const host::ident::Identity sid = host::xformat::savedIdentity(es.plugin);
          slotDisplayName = !sid.name.empty() ? sid.name : es.plugin.type;
          missStatus = host::missingStatus(es.plugin.type);
        }
        ImGui::SetCursorScreenPos(q);
        // Slot number + enable LED.
        char nb[4];
        std::snprintf(nb, sizeof nb, "%d", k + 1);
        dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(q.x, std::round(rowBase.y + (rowH - theme::kFontLabel) * 0.5f)), occupied ? P.textDim : P.textFaint,
                    nb);  // the slot number stays: only the effect glides
        ImGui::SetCursorScreenPos(ImVec2(q.x + 12, q.y));
        if (ImGui::InvisibleButton("en", ImVec2(16, rowH)) && occupied) ops::setSlotEnabled(a.doc, sel->id, k, !es.enabled);
        if (occupied && ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##enmenu");
        if (ImGui::BeginPopup("##enmenu")) {  // the slot's on/off switch: automation and remote links
          knobContextMenu(a, slotEnableParam(sel->id, k));
          ImGui::EndPopup();
        }
        ui::Hint(occupied ? (es.enabled ? "Bypass this effect (right-click: link the switch to a controller)" : "Enable this effect") : "Empty slot");
        ui::Led(dl, ImVec2(q.x + 20, q.y + rowH * 0.5f), 4.0f, info && es.enabled);
        // Slot button: opens the effect list.
        const float tail = occupied ? 20 + 4 + 22 + 4 : 0;
        const float bw = iw - 32 - tail;
        ImVec2 b0(q.x + 32, q.y + 1);
        ImGui::SetCursorScreenPos(b0);
        ImGui::InvisibleButton("slot", ImVec2(bw, rowH - 2));
        if (static int noted = -1; !occupied && noted != ImGui::GetFrameCount()) {
          noted = ImGui::GetFrameCount();
          devNoteRect("fxslotempty");  // (dev: an "sdlat" target, the inspector's first free slot)
        }
        bool hov = ImGui::IsItemHovered(), open = ImGui::IsPopupOpen("##fxlist");
        const ui::WheelGate wg = ui::wheelGate(thinWheel || keys::modifierExact("mixer.slotWheelMove"));
        if (wg.scale > 0) {
          if (!thinWheel) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);  // the panel does not scroll under a slot (the gate claims it when thin)
          if (wheelMove && !wheelDone && occupied) {
            wheelSlot(a, sel->id, k, wio);
            wheelDone = true;
          }
        }
        if (ImGui::IsItemClicked()) ImGui::OpenPopup("##fxlist");
        if (occupied && hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) a.fxEditor = {sel->id, k};
        const ImU32 slotBg = occupied ? theme::mix(P.field, P.surface800, 0.35f) : P.field;
        dl->AddRectFilled(b0, ImVec2(b0.x + bw, b0.y + rowH - 2), open || hov ? theme::mix(slotBg, P.surface700, 0.6f) : slotBg, theme::kRadiusSm);
        dl->AddRect(b0, ImVec2(b0.x + bw, b0.y + rowH - 2), theme::withAlpha(P.ink, 0.35f), theme::kRadiusSm);
        // Latency this slot adds, right-aligned before the chevron.
        float latW = 0;
        if (info && pm && static_cast<size_t>(k) < pm->slots.size() && pm->slots[static_cast<size_t>(k)].latency > 0) {
          std::string ls = latencyLabel(pm->slots[static_cast<size_t>(k)].latency, a.engine.sampleRate());
          latW = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, ls.c_str()).x + 6;
          dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(b0.x + bw - 20 - latW + 6, std::round(b0.y + (rowH - 2 - theme::kFontLabel) * 0.5f)),
                      P.accent, ls.c_str());
        }
        // J-132: a stand-in for a plugin that is not installed carries a lit marker before the chevron.
        const bool standIn = info && !es.plugin.original.empty();
        // 0.7.8 (user report: "couldn't load" showed while a plugin loaded): an installed plugin on its
        // way is dimmed with a small spinner; it never reads as failed.
        const bool loading = (info && isHostedType(info->type) && hostedLoading(a, PluginTarget{sel->id, k})) ||
                             (missingHosted && missStatus == host::MissingStatus::Scanning);
        const float markW = standIn ? 10.0f : loading ? 16.0f : missingHosted ? 10.0f : 0.0f;
        const char* labelTxt = info ? info->name.c_str() : missingHosted ? slotDisplayName.c_str() : i18n::tr("Empty slot");
        const ImU32 labelCol = info && !loading ? (es.enabled ? P.text : P.textFaint) : missingHosted ? P.textDim : P.textFaint;
        // K-450: a built-in effect's own icon before its name.
        float nx = b0.x + 8;
        if (info && ui::drawPluginIcon(dl, info->type, ImVec2(b0.x + 13, std::round(b0.y + (rowH - 2) * 0.5f)), 14, ui::PluginIconSurface::MixerSlot,
                                       es.enabled ? 1.0f : 0.4f))
          nx = b0.x + 28;
        else if (info)
          ui::notePluginIconFallback(info->type, ui::PluginIconSurface::MixerSlot);
        theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption + 1, ImVec2(nx, std::round(b0.y + (rowH - 2 - 13) * 0.5f) - 1), bw - 26 - latW - markW - (nx - b0.x - 8),
                            labelCol, labelTxt);
        if (loading) ui::Spinner(dl, ImVec2(std::round(b0.x + bw - 26 - latW), std::round(b0.y + (rowH - 2) * 0.5f)), 4.0f, P.textDim);
        if (standIn || (missingHosted && !loading)) {
          const ImU32 dotCol = standIn ? P.hot
                                       : missStatus == host::MissingStatus::NotScannedYet ? P.accent
                                       : missStatus == host::MissingStatus::FormatDisabled ? P.hot
                                                                                           : P.danger;
          const ImVec2 c(std::round(b0.x + bw - 20 - latW - 2), std::round(b0.y + (rowH - 2) * 0.5f));
          dl->AddCircle(c, 3.5f, dotCol, 12, 1.5f);
          dl->AddCircleFilled(c, 1.5f, dotCol, 8);
        }
        ui::drawIcon(dl, ui::Icon::ChevronDown, ImVec2(b0.x + bw - 11, b0.y + (rowH - 2) * 0.5f), 10, P.textFaint);
        if (float pr = 0; info && collabui::fileLoading(a, es.plugin.data, &pr))  // J-111: an impulse response still arriving
          collabui::drawLoading(dl, ImVec2(b0.x + 2, b0.y + rowH - 6), ImVec2(b0.x + bw - 2, b0.y + rowH - 3), pr, true);
        if (ImU32 fc = 0; const float fl = collabui::hasFlash(a) ? collabui::flash(a, collabchat::slotFlashKey(sel->id, k), &fc) : 0.0f) {
          dl->AddRectFilled(b0, ImVec2(b0.x + bw, b0.y + rowH - 2), theme::withAlpha(fc, 0.25f * fl), theme::kRadiusSm);
          dl->AddRect(b0, ImVec2(b0.x + bw, b0.y + rowH - 2), theme::withAlpha(fc, 0.95f * fl), theme::kRadiusSm, 0, 2.0f);
        }
        ui::Hint(occupied ? "Click to replace \xC2\xB7 double-click to open \xC2\xB7 right-click for options \xC2\xB7 wheel moves it up / down \xC2\xB7 drag to reorder or onto another track (Ctrl copies)"
                          : "Click to insert an effect (or drop one from the browser)");
        if (standIn && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", standin::describe(es.plugin).c_str());  // what plays instead
        else if (missingHosted && ImGui::IsItemHovered()) {
          const char* why = missStatus == host::MissingStatus::NotScannedYet ? i18n::tr("Not scanned yet: double-click to scan")
                            : missStatus == host::MissingStatus::Scanning    ? i18n::tr("Scanning for plugins...")
                            : missStatus == host::MissingStatus::FormatDisabled ? i18n::tr("Format disabled in Plugin Manager")
                                                                                : i18n::tr("Not installed: double-click for details");
          ImGui::SetTooltip("%s: %s", slotDisplayName.c_str(), why);
        }
        pickerPopup(a, "##fxlist", b0, ImVec2(b0.x + bw, b0.y + rowH - 2), sel->id, k, es.plugin.type);
        if (ImGui::BeginPopupContextItem("##slotmenu")) {
          mixerSlotMenu(a, sel->id, k);
          ImGui::EndPopup();
        }
        if (ImGui::BeginDragDropTarget()) {
          if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_SLOT")) dropSlot(a, *static_cast<const SlotDrag*>(pl->Data), sel->id, k);
          {  // browser files (J-16); plugins: effects only (J-97)
            browserui::DropPlace place;
            place.mixer = sel->id;
            place.slot = k;
            browserui::acceptPluginDrop(a, browse::DropTarget::MixerSlot, place);
            browserui::acceptFileDrop(a, browse::DropTarget::MixerSlot, place);
          }
          ImGui::EndDragDropTarget();
        }
        if (occupied && ImGui::BeginDragDropSource()) {
          SlotDrag sd{sel->id, k};
          ImGui::SetDragDropPayload("GL_SLOT", &sd, sizeof sd);
          ui::DragPreview(ui::Icon::Mixer, ("Move " + std::string(labelTxt) + " (Ctrl: copy)").c_str(), 0, info ? info->type.c_str() : nullptr);
          ImGui::EndDragDropSource();
        }
        if (occupied) {
          ImGui::SetCursorScreenPos(ImVec2(b0.x + bw + 4, q.y + (rowH - 20) * 0.5f));
          ui::ParamKnob("mix", slotMixParam(sel->id, k), 10.0f);
          ImGui::SetCursorScreenPos(ImVec2(b0.x + bw + 4 + 20 + 4, q.y + (rowH - 22) * 0.5f));  // J-128: on the row's centre line
          bool editing = pluginWindowShown(a, PluginTarget{sel->id, k});
          if (ui::EyeToggle("edit", editing, 22)) togglePluginWindow(a, PluginTarget{sel->id, k});  // Q-6
        }
        ImGui::SetCursorScreenPos(ImVec2(rowBase.x, rowBase.y + rowH + 2));
        ImGui::Dummy(ImVec2(iw, 0));
        ImGui::PopID();
      }
      if (si > 0) {
        ImGui::Dummy(ImVec2(0, theme::kS2));
        ui::Label("SENDS");
        const std::vector<Send> sends = sel->sends;  // a copy: "Remove send" shrinks the track's list mid-loop
        for (const auto& sd : sends) {
          int ti = s.mixerIndex(sd.to);
          if (ti < 0) continue;
          ImGui::PushID(static_cast<int>(sd.to));
          ImGui::AlignTextToFramePadding();
          std::string nm = mixerTrackName(s, static_cast<size_t>(ti));
          ImGui::TextUnformatted(theme::fitText(nm.c_str(), 80));
          ImGui::SameLine(92);
          float lvl = sd.level;
          ImGui::SetNextItemWidth(std::max(50.0f, iw - 92 - 24 - 2 * 32));
          if (ImGui::DragFloat("##lvl", &lvl, 0.005f, 0.0f, 1.25f, "%.2f", ImGuiSliderFlags_AlwaysClamp)) a.doc.setSend(sel->id, sd.to, std::max(lvl, 0.0001f));
          if (ImGui::IsItemDeactivated()) a.doc.endGesture();
          ImGui::SameLine(0, theme::kS1);
          if (ui::TextButton("Pre", sd.preFader, 28, "Pre-fader send: taps the track before its volume and pan"))
            mixops::setSendPreFader(a.doc, sel->id, sd.to, !sd.preFader);
          ImGui::SameLine(0, 2);
          if (ui::TextButton("SC", sd.sidechain, 28, "Sidechain only: feeds the destination's sidechain input, no audio"))
            a.doc.setSendSidechain(sel->id, sd.to, !sd.sidechain);
          ImGui::SameLine(0, 2);
          if (ui::IconButton("x", ui::Icon::Close, false, 20, "Remove send")) a.doc.setSend(sel->id, sd.to, 0.0f);
          ImGui::PopID();
        }
        if (sel->sends.empty()) ImGui::TextColored(theme::vec(P.danger), "%s", i18n::tr("Not routed: this track is silent"));
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("Use the arrows under the strips to add sends (right-click an arrow for route-only, sidechain and pre-fader)."));
        ImGui::PopTextWrapPos();
        if (!a.selChannels.empty()) {
          ImGui::Dummy(ImVec2(0, theme::kS1));
          if (ui::TextButton("Route selected channels here")) {
            a.doc.beginGroup("route channels to mixer track");
            for (ObjectId c : a.selChannels) a.doc.routeChannel(c, sel->id);
            a.doc.endGroup();
          }
        }
      }
      ImGui::Dummy(ImVec2(0, theme::kS2));
      ui::Label("STRIP");
      const std::vector<ObjectId> ids = mixerSelection(a);
      if (ui::TextButton("Polarity", sel->invertPolarity, 0, "Reverse polarity (selected tracks)")) mixops::setPolarity(a.doc, ids, !sel->invertPolarity);
      ImGui::SameLine(0, theme::kS1);
      if (ui::TextButton("Swap L/R", sel->swapLR, 0, "Swap left and right (selected tracks)")) mixops::setSwap(a.doc, ids, !sel->swapLR);
      ImGui::SameLine(0, theme::kS1);
      if (ui::TextButton("Mono", mixops::isMono(*sel), 0, "Make the track mono (stereo separation fully merged) or stereo again"))
        mixops::setMono(a.doc, ids, !mixops::isMono(*sel));
      if (ui::TextButton("Disable", sel->disabled, 0, "Disable: the input passes straight through (no effects, EQ, fader) and costs no CPU"))
        mixops::setDisabled(a.doc, ids, !sel->disabled);
      ImGui::SameLine(0, theme::kS1);
      if (ui::TextButton("Threaded", sel->threaded, 0, "Allow threaded processing (off: the track always runs on the audio thread)"))
        mixops::setThreaded(a.doc, ids, !sel->threaded);
      // Manual track latency.
      {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Latency"));
        ImGui::SameLine(92);
        int lat = sel->latencyOffset;
        ImGui::SetNextItemWidth(std::max(60.0f, iw - 92 - 80));
        if (ImGui::DragInt("##lat", &lat, 4.0f, 0, kMaxManualLatency, "%d smp"))
          a.doc.editMixerTrack(sel->id, "set track latency", [lat](MixerTrack& m) { m.latencyOffset = std::clamp(lat, 0, kMaxManualLatency); },
                               (static_cast<uint64_t>(sel->id) << 8) | 0xA7);
        if (ImGui::IsItemDeactivated()) a.doc.endGesture();
        ui::Hint("Manual latency: tells delay compensation this track is late by this much (e.g. external hardware)");
        ImGui::SameLine(0, theme::kS1);
        ImGui::PushFont(a.fontMono, theme::kFontLabel);
        ImGui::TextColored(theme::vec(P.textFaint), "%s", latencyLabel(sel->latencyOffset, a.engine.sampleRate()).c_str());
        ImGui::PopFont();
        ImGui::SameLine(0, theme::kS1);
        menuButton("latmenu", "Track latency: reset, set in ms / samples / beats", [&a, id = sel->id]() { mixerLatencyMenu(a, id); });
      }
      stripEqPanel(a, *sel, iw);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
  }
  ui::EndDockWindow();
  drawRoutingOverview(a);
}

void mixerLatencyMenu(App& a, ObjectId id) {
  const MixerTrack* t = a.doc.song().mixerTrack(id);
  if (!t) return;
  const double sr = a.engine.sampleRate();
  if (ImGui::MenuItem(i18n::tr("Reset"), nullptr, false, t->latencyOffset != 0)) mixops::setLatencyOffset(a.doc, id, 0);
  if (ImGui::MenuItem(i18n::tr("Set in ms..."))) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", 1000.0 * t->latencyOffset / sr);
    menus::openPrompt("Track latency (ms)", b, [&a, id, sr](const std::string& v) {
      mixops::setLatencyOffset(a.doc, id, mixops::latencyFromMs(std::atof(v.c_str()), sr));
    });
  }
  if (ImGui::MenuItem(i18n::tr("Set in samples...")))
    menus::openPrompt("Track latency (samples)", std::to_string(t->latencyOffset),
                      [&a, id](const std::string& v) { mixops::setLatencyOffset(a.doc, id, std::atoi(v.c_str())); });
  if (ImGui::MenuItem(i18n::tr("Set in beats..."))) {
    menus::openPrompt("Track latency (beats)", "0.25", [&a, id, sr](const std::string& v) {
      mixops::setLatencyOffset(a.doc, id, mixops::latencyFromBeats(std::atof(v.c_str()), a.doc.song().tempo, sr));
    });
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Reset manual latency on all tracks"))) mixops::resetManualLatency(a.doc);
}

// K-112 (R3): one effect slot's menu, header and editor, drawn by the effect editor window or by
// a layout part's own frame (a device chain, a lower frame).
void effectPickerList(App& a, ObjectId track, int slot, const std::string& current) { effectList(a, track, slot, current); }
void effectPickerPopup(App& a, const char* id, ImVec2 slotMin, ImVec2 slotMax, ObjectId track, int slot, const std::string& current) {
  pickerPopup(a, id, slotMin, slotMax, track, slot, current);
}
std::string devSlotPickReport() { return slotPickReport(); }

void drawEffectEditorBody(App& a, ObjectId mixerTrack, int slot, const BodyFrame& f) {
  const layoutui::BaseBorderScope border;  // K-112b: plugin windows keep their outlined controls
  const Song& s = a.doc.song();
  const MixerTrack* t = s.mixerTrack(mixerTrack);
  if (!t || slot < 0 || slot >= kEffectSlots) return;
  const PluginState& slotSt = t->slots[static_cast<size_t>(slot)].plugin;
  const PluginInfo* info = findPlugin(slotSt.type);
  const bool missingHosted = !info && isHostedType(slotSt.type);
  if (!info && !missingHosted) return;
  hostbody::drawn(hostbody::Body::EffectEditor, t->id, slot);
  const PluginTarget target{t->id, slot};
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || ImGui::IsWindowAppearing()) {
    a.focusPluginOwner = target.owner;  // controller template knobs follow the focused plugin
    a.focusPluginSlot = target.slot;
  }
  {  // B2: menu | name | presets | compare ... the plugin's switches | On, mix
    PluginHeaderOptions ho;
    ho.menuHint = "Effect menu: presets, state, slot";
    ho.menu = [&a, target]() { pluginWindowMenu(a, target.owner, target.slot); };
    drawPluginHeader(a, target, ho);
  }
  // K-245: the track's macro knobs under the editor, in the effect windows (not in a layout's device chain)
  const bool macros = f.host == nullptr || f.host[0] == 0;
  if (info && logicplug::controlsView(a, slotSt.type)) {  // K-112b: the plain controls list
    logicplug::drawControls(a, target, std::floor(f.width));
    if (macros) macroui::drawEffectStrip(a, t->id, std::floor(f.width));
    return;
  }
  if (f.zoom && !missingHosted) edzoomui::begin(a, f.zoomKey);  // K-210b: only the editor zooms, its header row keeps the interface size
  drawPluginBody(a, target, std::floor(f.width));
  float shownW = std::floor(f.width);
  if (f.zoom && !missingHosted) {
    edzoomui::end(a, f.zoomKey);
    // cleanup-079: the macro strip under the editor is as wide as the editor shows (its zoomed region): at the
    // design width it ran past a reduced editor's window, which then scrolled sideways
    shownW = std::max(1.0f, std::floor(f.width * edzoomui::zoomOf(f.zoomKey) + 0.01f));
  }
  if (macros) macroui::drawEffectStrip(a, t->id, shownW);
}

void drawEffectEditor(App& a) {
  logicplug::frame(a);    // K-112b: linked windows follow the selected track; hidden windows
  routePluginWindows(a);  // installed plugins open as themselves
  logicplug::drawMoreFx(a);  // K-112b: Off keeps earlier built-in effects open in their own windows
  if (a.fxEditor.first == kNoId) {
    logicplug::drawEmptyRow(a);  // K-112b: a followed row with nothing on the selected strip
    return;
  }
  const Song& s = a.doc.song();
  const MixerTrack* t = s.mixerTrack(a.fxEditor.first);
  int k = a.fxEditor.second;
  if (!t || k < 0 || k >= kEffectSlots) {
    a.fxEditor = {kNoId, -1};
    return;
  }
  const PluginState& slotSt = t->slots[static_cast<size_t>(k)].plugin;
  const PluginInfo* info = findPlugin(slotSt.type);
  const bool missingHosted = !info && isHostedType(slotSt.type);
  if (!info && !missingHosted) {
    a.fxEditor = {kNoId, -1};
    return;
  }
  PluginTarget target{t->id, k};
  if (packs::claimEffectEditor(a, target)) return;  // K-15: Loupe pinned into the layout shows it there
  if (hostbody::claimed(hostbody::Body::EffectEditor)) return;  // K-112: a layout part draws it in its own frame
  if (logicplug::hidden()) return;  // K-112b: hidden (V), still open
  std::string dispName = info ? info->name : host::xformat::savedIdentity(slotSt).name;
  if (dispName.empty()) dispName = slotSt.type;
  std::string title = logicplug::active(a) ? logicplug::fxWindowTitle(s, *t)
                                           : dispName + "  \u00b7  " + mixerTrackName(s, static_cast<size_t>(s.mixerIndex(t->id))) + "  \u00b7  slot " +
                                                 std::to_string(k + 1) + "###fxeditor";
  if (info) title = ui::pluginWindowTitle(info->type, title);  // K-450: its icon before the name
  float width = info ? (info->editorWidth > 0 ? info->editorWidth : (info->type == "gl.eq" ? 780.0f : 600.0f)) : 580.0f;
  if (info && isHostedType(info->type)) width = hostedui::dockedWidth(a, target, width);  // 0.7.8: its own interface inside
  if (info && info->editorMinWidth > 0) {  // J-158: reflowing editors narrow to fit the main window first
    const ImVec2 area = ui::EditorArea();
    width = std::floor(place::fitEditor(width, info->editorMinWidth, 24.0f + ImGui::GetStyle().ScrollbarSize, area.x, area.y).content);
  }
  bool open = true;
  {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.42f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  }
  // K-19: the editor's own size on top of the interface scale (installed plugins keep theirs).
  // K-147: the window is exactly the editor's width at its size (plus the padding).
  // K-421: Loupe (gl.edison) resizes freely and scales natively, remembering its window size & scale.
  // (info is null for an installed plugin not scanned yet: its placeholder editor)
  const bool gameDock = info && !isHostedType(slotSt.type) && !logicplug::active(a) && gamepadui::dockPlugins(a);
  const bool loupeFree = slotSt.type == "gl.edison" && !gameDock && !logicplug::active(a);
  const bool zoomable = info && !isHostedType(slotSt.type) && !loupeFree;
  int fitFlags = 0;
  if (loupeFree) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    float lw = 0.0f, lh = 0.0f;
    bool forceSz = false;
    packs::loupePreferredWindowSize(a, 16.0f, 92.0f, vp->WorkSize.x, vp->WorkSize.y, lw, lh, forceSz);
    ImGui::SetNextWindowSize(ImVec2(lw, lh), forceSz ? ImGuiCond_Always : ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(480.0f, 360.0f),
                                        ImVec2(std::max(480.0f, vp->WorkSize.x - 16.0f), std::max(360.0f, vp->WorkSize.y - 16.0f)));
  } else {
    edzoomui::prepare(a, "fxeditor", slotSt.type, width, zoomable);  // K-210b: the header row keeps the interface size (the window holds it)
    fitFlags =  // J-158: capped to the work area, the rest scrolls
        gameDock ? 0 : zoomable ? edzoomui::nextWindowSize("fxeditor") : ui::NextFloatingWindowSize(width + 24);
  }
  if (gameDock) gamepadui::nextPluginWindowDocked(a);
  viewports::openAttached(title.c_str());  // opens inside the main window, never popped out by itself
  // K-112b: the title bar's underline (drawn by Begin from the frame outline) stays as in every layout
  bool vis = false;
  {
    const layoutui::BaseBorderScope border;
    const ImGuiWindowFlags winFlags = loupeFree ? (ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
                                                : (gameDock ? ImGuiWindowFlags_HorizontalScrollbar
                                                            : (ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking | fitFlags));
    vis = ImGui::Begin(title.c_str(), &open, winFlags);
  }
  if (info) ui::drawPluginWindowTitleIcon(info->type);  // K-450: also on its tab when docked behind another
  if (vis) {
    ui::KeepWindowInViewport();
    ui::MarkDetachable();  // J-114: pops out / docks back like the panels
    if (loupeFree) {
      drawEffectEditorBody(a, target.owner, target.slot, BodyFrame{std::floor(ImGui::GetContentRegionAvail().x), false, ""});
      if (!ImGui::IsWindowAppearing() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const ImVec2 ws = ImGui::GetWindowSize();
        packs::rememberLoupeWindowSize(a, ws.x, ws.y);
      }
    } else {
      edzoomui::markRows("fxeditor");  // K-216: the header row (fit report)
      drawEffectEditorBody(a, target.owner, target.slot, BodyFrame{width, true, ""});
    }
    if (ImU32 fc = 0; const float fl = collabui::flash(a, collabchat::pluginFlashKey(target.owner, target.slot), &fc)) {
      const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
      ImGui::GetForegroundDrawList()->AddRect(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), theme::withAlpha(fc, 0.90f * fl), theme::kRadius, 0, 3.0f);
    }
  }
  ImGui::End();
  if (!open) a.fxEditor = {kNoId, -1};
}

}  // namespace gl
