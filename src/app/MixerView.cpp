// Gridline — mixer: toolbar (layout, rows, meters, views), strips (master,
// docked and wrapped inserts, groups, extended slot lists, waveforms,
// routing arrows with send knobs), selected-track inspector with effect
// slots, sends and strip switches, routing overview and the effect editor.
#include "A11yTree.h"  // K-475 A8b
#include "../core/KeyCaps.h"  // K-475: keycaps::fill
#include <algorithm>
#include <array>
#include <optional>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include "OnOffPair.h"
#include "HelpCard.h"
#include "MeterScale.h"
#include "PluginIcons.h"
#include "MacroUi.h"
#include "LayoutStyleUi.h"
#include "EditorZoomUi.h"
#include "../packs/PacksUi.h"
#include "CollabUi.h"
#include "CollabChatUi.h"
#include "CursorAnchor.h"
#include "../core/EffectSlots.h"
#include "NameFit.h"
#include "EdgeFade.h"
#include "../core/I18n.h"
#include "../core/Platform.h"
#include "ExportUi.h"
#include "GamepadUi.h"
#include "Keys.h"
#include "MixerMeters.h"
#include "StageView.h"
#include "../core/StageRoomOps.h"
#include "Look.h"
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "FreezeUi.h"
#include "AlignAudit.h"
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
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "../core/LevelMeter.h"
#include "../core/MixerOps.h"
#include "../core/SurroundOps.h"
#include "../core/ClampSafe.h"
#include "../engine/Spatial.h"
#include "../engine/Binaural.h"
#include "../core/MixerHide.h"
#include "MixerHideUi.h"
#include "KnobKinds.h"
#include "LookPaint.h"
#include "MixerKnobs.h"
#include "StripEqGraph.h"
#include "MixerKnobWords.h"
#include "../core/TrackOrder.h"
#include "../core/WindowPlacement.h"
#include "../core/PluginStandIn.h"
#include "../core/WheelRoute.h"
#include "../core/WavWriter.h"
#include "../engine/ProvenanceRender.h"
#include "../engine/Render.h"
#include "BrowserUi.h"
#include "../engine/StripEq.h"
#include "../core/SmoothSnap.h"
#include "SmoothScrollUi.h"
#include "Viewports.h"
#include "HostedBodies.h"
#include "NoteRefs.h"
#include "GsfLive.h"
#include "../core/ClampSafe.h"
#include "../core/KeyCaps.h"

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
std::string gSlotDev, gSlotDevPrev;  // K-525 ("mixer" dev dump): the Slots lists' rows drawn this frame / last frame, and their ink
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
std::vector<float> gStripStops;  // side by side: the scroll places where a strip starts at the pane's edge (K-629)
// The toolbar's counts that did not fit (K-629): the menu says them, its button carries a dot.
std::string gHiddenArmed, gHiddenSelected;
std::string gToolbarShown;  // the toolbar groups shown (dev dump)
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
  out += "\n  mtool" + gToolbarShown;
  std::snprintf(b, sizeof b, "\n  mscroll %.0f stops", static_cast<double>(gMixerStripsScrollX));
  out += b;
  for (float stop : gStripStops) out += " " + std::to_string(static_cast<int>(stop));
  for (const char* pane : {"mixstrips", "mixinspector", "mixinsp"}) {  // K-629: the panes and the toolbar's last button
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (!topBarButtonRect(pane, x0, y0, x1, y1)) continue;
    std::snprintf(b, sizeof b, "\n  mrect %s %.0f %.0f %.0f %.0f", pane, static_cast<double>(x0), static_cast<double>(y0), static_cast<double>(x1), static_cast<double>(y1));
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
  std::printf("%s", gSlotDevPrev.c_str());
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
    if (!d.listed()) continue;  // K-535: no control (A10: nor the editor's own view)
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
// `spoken` (K-475): its name for a screen reader (what it switches and whose).
bool stripToggle(const char* id, const char* label, bool on, ImU32 onCol, ImVec2 size, const char* hint, const std::string& spoken) {
  const auto& P = pal();
  ImVec2 p = ImGui::GetCursorScreenPos();
  bool r = ImGui::InvisibleButton(id, size);
  if (a11ytree::collecting()) {
    a11ytree::node(a11y::Role::Toggle, spoken);
    if (on) a11ytree::states(a11y::state::Pressed);
  }
  bool hov = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ui::letterFace(dl, p, ImVec2(p.x + size.x, p.y + size.y), on, onCol, hov);  // K-626: the power switch's box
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
  ImGui::Spacing();
  if (favui::emptyRow(current.empty())) a.doc.setSlotPlugin(track, slot, "");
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
    ui::Label(i18n::tr(g.category.c_str()));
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
  const float need = favui::rowListWidth(PluginKind::Effect);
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
  x = gl::clampSafe(x, b0.x, std::max(b0.x, b1.x - w));
  ImGui::SetNextWindowPos(ImVec2(std::round(x), std::round(up ? a0.y : a1.y)), ImGuiCond_Always, ImVec2(0.0f, up ? 1.0f : 0.0f));
  static float rowsH = 0.0f;  // K-551: ends at a whole row
  ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0), ImVec2(w, rowsH > 0.0f && side.frame == now ? std::min(maxH, rowsH) : maxH));
  if (!ImGui::BeginPopup(id)) return;
  effectList(a, track, slot, current);
  rowsH = favui::wholeRowsHeight(maxH);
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

// "2.9 ms" / "12 ms" for a latency in samples.
std::string latencyLabel(int samples, double sr) {
  char b[24];
  const double ms = 1000.0 * samples / std::max(1.0, sr);
  std::snprintf(b, sizeof b, ms < 9.95 ? "%.1f ms" : "%.0f ms", ms);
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

// `list`: the effect list (Slots view): a notch moves the effect past its neighbouring effect.
void wheelSlot(App& a, ObjectId track, int slot, const ImGuiIO& io, bool list = false) {
  if (slotWheel.track != track || slotWheel.slot != slot) slotWheel.acc = 0;
  slotWheel.acc += io.MouseWheel;
  const int notches = static_cast<int>(slotWheel.acc);
  if (notches == 0) {
    slotWheel.track = track, slotWheel.slot = slot, slotWheel.at = io.MousePos, slotWheel.time = ImGui::GetTime();
    return;
  }
  slotWheel.acc -= static_cast<float>(notches);
  const int to = list ? mixops::stepEffect(a.doc, track, slot, -notches) : mixops::stepSlot(a.doc, track, slot, -notches);  // wheel up = up the chain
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

// First free slot of a track; a full track grows (K-525, up to 50; -1 = all 50 taken).
int freeSlot(const MixerTrack& t) { return fxslots::firstFree(t, true); }

// Strip geometry per mixer layout.
struct StripDims {
  float w, knobR, meterW, faderW;
};
// K-629: for any insert width. The meter and fader widen with the strip, through the sizes they have in
// a 54, 66 and 96 px strip, in whole pixels. From 96 px on they stay: the well is as wide as the two knobs (K-626).
// GitHub #91: pan and separation are the app's smallest knob at every width.
StripDims stripDims(float w) {
  auto between = [w](float at54, float at66, float at96) {
    return std::round(w < 66.0f ? at54 + (at66 - at54) * (std::max(w, 54.0f) - 54.0f) / 12.0f : at66 + (at96 - at66) * (std::min(w, 96.0f) - 66.0f) / 30.0f);
  };
  return {w, ui::kKnobMinRadius, between(9.0f, 11.0f, 14.0f), between(18.0f, 22.0f, 26.0f)};
}
// The slot lists show mix knobs on strips of this width (the inserts' width, so the master's
// list has the same rows as the inserts beside it): Wide only (Normal stretches to 84 px at most, K-629). A 22 px knob in a Normal strip would leave
// its effect names three letters; there the mix knob is in the side panel and the Device chain.
bool extSlotKnobs(float stripW) { return stripW - 6.0f >= 80.0f; }
constexpr float kWaveH = 24.0f;
constexpr float kStripRowGap = 5.0f;  // K-626: plate, lamp and S, the knobs, the effect list and the fader's well: the same distance
constexpr float kMeterInset = 2.0f;   // the meter ends this far inside the fader, so the Master's "+6" stands 3 px under the well's edge
constexpr float kKnobInk = 19.0f;     // a 22 px knob's drawn height: its ring is open at the bottom

// K-626: every knob of the Mixer is a flat kind of ui::Knob (KnobKinds.h) and says its name and value while the pointer
// rests on it, as ui::Knob does while it is dragged.
void knobTip(const ui::KnobWords& words, const ParamDesc& d, double value) {
  if (!ImGui::IsItemActive() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay))
    ImGui::SetTooltip("%s", ui::knobWordsText(words, i18n::tr(words.name), words.value ? words.value(value) : d.format(value)).c_str());  // (not ui::Tooltip: a moving value is no help text)
}
bool mixerKnob(const char* id, ParamId pid, ui::KnobKind kind, const ui::KnobWords& words, bool bipolar = false, const char* icon = nullptr, const theme::KnobSeat& seat = {}) {
  ui::SetNextKnobKind(kind, icon, seat);
  ui::SetNextKnobWords(words);
  const bool ch = ui::ParamKnob(id, pid, ui::kKnobMinRadius, nullptr, bipolar);
  if (ImGui::IsItemHovered()) {
    const Song& s = app().doc.song();
    const auto d = describeParam(s, pid);
    if (const auto v = getParam(s, pid); d && v) knobTip(words, *d, pui::shownValue(app(), pid, *v));
  }
  return ch;
}

// Meter with peak / RMS / both modes, optional peak hold and a dB scale.
void stripMeter(ImGuiID key, float pl, float pr, float rl, float rr, ImVec2 size, const MixerViewState& v, bool scale, const std::string& track) {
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
  // K-475 A2: an over is a shape in the Classic meter too (the styles draw it in look::meter), and the meter is a node of
  // the accessibility tree that says it.
  const bool over = mp.peak.clipping();
  if (over && !look::styled()) look::clipMark(dl, p, ImVec2(p.x + size.x, p.y + size.y), true, P.danger);
  if (a11ytree::collecting())
    a11ytree::nodeAt(ImGui::GetID("meter"), p, ImVec2(p.x + size.x, p.y + size.y), a11y::Role::Progress, ui::meterName(track),
                     over ? i18n::tr("over 0 dB") : "");  // the over is its value: the name stays the same while it plays
  if (scale) {  // master: dB ticks on the right
    App& a = app();
    static const float dense[] = {6, 0, -6, -12, -18, -24, -36, -48}, sparse[] = {0, -12, -24, -48};
    const bool roomy = size.y >= 200 - 2 * kMeterInset;
    float lastY = -1e9f;
    for (float db : roomy ? std::vector<float>(dense, dense + 8) : std::vector<float>(sparse, sparse + 4)) {
      const float f = std::clamp((db + 60.0f) / 66.0f, 0.0f, 1.0f);
      const float y = std::round(p.y + size.y - f * size.y);
      if (y - lastY < 11.0f) continue;  // J-38: labels never overlap on short meters
      lastY = y;
      const meterscale::Geometry g = meterscale::geometry(p.x + size.x);  // K-475 A3b (logical px, as the strip)
      dl->AddLine(ImVec2(g.tickX0, y), ImVec2(g.tickX1, y), P.textFaint);
      char b[16];
      meterscale::label(b, sizeof b, static_cast<int>(db));  // "+6", never "6" after a tick
      dl->AddText(a.fontMono, 9.0f, ImVec2(g.labelX, y - 5), db == 0.0f ? P.textDim : P.textFaint, b);
    }
  }
}

// Post-fader waveform (scope tap) in a small sunken box.
void stripWave(App& a, ObjectId id, ImVec2 p, ImVec2 size) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), P.field, theme::radiusSm());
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

// Effect slot list on a strip (the "Slots" view, K-525 redesign, the effect list): one calm row per
// effect at the app's small text size, in their order, no empty rows; the box is as tall as the busiest
// strip shown needs (the same for every strip, so the faders line up), at most kSlotRowsMax rows, and a
// longer list scrolls inside it (the wheel). The add row under the effects (a "+" while the pointer is
// near) takes a click (pick an effect) or a drop, and puts the effect after the last one; it is the
// list's last row, so a scrolling list reaches it too, until the track holds 50. The wheel with the
// "Effect slot" modifier over an effect moves it past its neighbour (mixops::stepEffect).
// Each effect row: the effect's icon (an installed plugin: the on / off LED), the name fitted (namefit:
// whole name, whole words, or a soft fade); a bypassed effect has a faded icon or dark LED and dimmed
// text. Wide strips have taller rows with the effect's wet / dry mix knob at the end.
constexpr int kSlotRowsMax = 10;
constexpr float kSlotRowH = 18.0f;  // 11 px text with 3.5 px above and below
constexpr float kSlotKnobRowH = 24.0f;  // Wide strips: a row holds the effect's mix knob (22 px)
float gSlotRowH = kSlotRowH;  // this frame's row height (stripSlotRows)
constexpr float kSlotBoxPad = 3.0f;
int gSlotRows = 1;     // rows of every strip's box this frame (stripSlotRows)
bool gStripWave = false;  // the strips' waveform shows this frame (on, and the strips are high enough: K-629)
std::map<ObjectId, float> gSlotScroll;  // first shown row per track

// Rows a track's list needs: one per effect (the add row shows below them where the box has room).
int slotRowsNeeded(const MixerTrack& t) {
  int n = 0;
  for (const EffectSlot& e : t.slots) n += e.plugin.empty() ? 0 : 1;
  return n;
}
float slotBoxH(int rows) { return gSlotRowH * static_cast<float>(std::max(1, rows)) + 2 * kSlotBoxPad; }

// The list's well and its text: the field role in Dark, the recessed well role in Light (a white field
// stood out stark against the grey strip); names at 4.5:1 or more on it, bypassed ones too.
struct SlotInk {
  ImU32 well, on, off;
};
SlotInk slotInk(const theme::Palette& P) {
  const ImU32 well = P.dark ? P.field : P.well;
  return {well, theme::readableOn(P.text, well, 4.5f), theme::readableOn(P.textDim, well, 4.5f)};
}
constexpr float kSlotBarW = 2.0f, kSlotBarGap = 4.0f;  // the scroll bar and the gutter before it
constexpr int kSlotMinLetters = 4;  // fewer letters than this: no name stub (Compact shows the LED and the icon)

void stripSlots(App& a, const MixerTrack& t, ImVec2 p, float w, bool wide) {
  gsf::live::Scope gsfSlots("slots");  // K-482 H1
  const auto& P = pal();
  const SlotInk ink = slotInk(P);
  if (gSlotDev.empty()) {
    char ib[200];
    std::snprintf(ib, sizeof ib, "  slotink well %08x field %08x on %.2f off %.2f fade %.0f\n", ink.well, P.field,
                  static_cast<double>(theme::contrastRatio(ink.on, ink.well)), static_cast<double>(theme::contrastRatio(ink.off, ink.well)),
                  static_cast<double>(namefit::kFadeW));
    gSlotDev += ib;
  }
  const float rowH = gSlotRowH;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // The rows of this track: the slot indices of its effects, in order.
  std::vector<int> rows;
  for (int k = 0; k < static_cast<int>(t.slots.size()); ++k)
    if (!t.slots[static_cast<size_t>(k)].plugin.empty()) rows.push_back(k);
  const int addSlot = fxslots::endSlot(t);  // where the add row puts an effect (-1: all 50 taken)
  const int shown = std::max(1, gSlotRows);
  const float boxH = slotBoxH(shown);
  const ImVec2 b0 = p, b1(p.x + w, p.y + boxH);
  dl->AddRectFilled(b0, b1, ink.well, theme::radiusSm());
  dl->AddRect(b0, b1, theme::withAlpha(P.ink, P.dark ? 0.25f : 0.12f), theme::radiusSm());
  devNoteRectAt(("slotbox" + std::to_string(std::max(0, a.doc.song().mixerIndex(t.id)))).c_str(), b0.x, b0.y, b1.x, b1.y);
  const bool boxHov = ImGui::IsMouseHoveringRect(b0, b1) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  // Scrolling: more rows than the box shows.
  const int nRows = static_cast<int>(rows.size());
  const int total = nRows + (addSlot >= 0 ? 1 : 0);  // the add row: the list's last row (scrolled to when the list is long)
  const int maxOff = std::max(0, total - shown);
  float& off = gSlotScroll[t.id];
  if (const char* e = std::getenv("GL_K525_STRIPSCROLL")) off = static_cast<float>(std::atoi(e));  // (dev: mockups)
  if (boxHov && maxOff > 0 && ImGui::GetIO().MouseWheel != 0 && !keys::modifierExact("mixer.slotListWheelMove") && !ui::wheelShiftSideways()) {
    off -= ImGui::GetIO().MouseWheel;
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    ui::wheelClaim();  // the list scrolls, not the mixer under it
  }
  off = gl::clampSafe(std::round(off), 0.0f, static_cast<float>(maxOff));
  const int first = static_cast<int>(off);
  // K-525 review: a scrolling list keeps a gutter for its bar (the bar's width plus 4 px): no name runs
  // under it.
  const float barW = maxOff > 0 ? kSlotBarW + kSlotBarGap + 2.0f : 0.0f;
  if (maxOff > 0) {
    const float trackH = boxH - 2 * kSlotBoxPad - 2;
    const float th = std::max(12.0f, trackH * static_cast<float>(shown) / static_cast<float>(total));
    const float ty = b0.y + kSlotBoxPad + 1 + (trackH - th) * static_cast<float>(first) / static_cast<float>(maxOff);
    const float bx1 = b1.x - 2, bx0 = bx1 - kSlotBarW;
    dl->AddRectFilled(ImVec2(bx0, ty), ImVec2(bx1, ty + th), theme::withAlpha(P.textFaint, 0.6f), 1.0f);
    devNoteRectAt(("slotbar" + std::to_string(std::max(0, a.doc.song().mixerIndex(t.id)))).c_str(), bx0, b0.y, bx1, b1.y);
  }
  dl->PushClipRect(b0, b1, true);
  const float fs = theme::kFontLabel;
  const float x0 = b0.x + 3, x1 = b1.x - 3 - barW;
  // One rule per list: when a name in it would be a stub (fewer than kSlotMinLetters letters), every row
  // shows its icon only (the name is in the row's hint), so a list never mixes names and bare icons.
  bool names = true;
  for (int k : rows) {
    const PluginInfo* in = findPlugin(t.slots[static_cast<size_t>(k)].plugin.type);
    const bool icon = in && ui::hasPluginIcon(in->type);
    const float lead = icon ? 15.0f : 9.0f;
    const float kw = wide && in && rowH >= ui::KnobMinSize() ? ui::KnobMinSize() + 3.0f : 0.0f;
    const std::string nm = in ? in->name : t.slots[static_cast<size_t>(k)].plugin.type;
    if (!nm.empty() && !namefit::shows(a.fontRegular, fs, x1 - x0 - lead - kw, nm.c_str(), true, kSlotMinLetters)) names = false;
  }
  for (int r = first; r < first + shown && r < total; ++r) {
    const float y = b0.y + kSlotBoxPad + rowH * static_cast<float>(r - first);
    const bool freeRow = r >= static_cast<int>(rows.size());
    const int k = freeRow ? addSlot : rows[static_cast<size_t>(r)];
    if (k < 0) continue;
    const EffectSlot* es = static_cast<size_t>(k) < t.slots.size() ? &t.slots[static_cast<size_t>(k)] : nullptr;
    const PluginInfo* info = es ? findPlugin(es->plugin.type) : nullptr;
    const bool hosted = es && !info && isHostedType(es->plugin.type);
    const bool filled = info || hosted;
    ImGui::PushID(1000 + k);
    gsf::live::Scope gsfSlot("slot", "#slot:" + std::to_string(k + 1));  // K-482 H1: …/strip[#mixer:id]/slots/slot[#slot:n]/…
    // Wide strips: the effect's wet / dry mix as a knob at the row's end (GitHub #91), outside the row's button.
    const bool knob = wide && info && rowH >= ui::KnobMinSize();
    const float knobW = knob ? ui::KnobMinSize() + 3.0f : 0.0f;
    ImGui::SetCursorScreenPos(ImVec2(b0.x + 1, y));
    ImGui::InvisibleButton("xs", ImVec2(w - 2 - barW - knobW, rowH));
    gsf::live::item("effect");
    const ImGuiID rowItem = ImGui::GetItemID();  // K-475 A2: named below, once the effect and its state are known
    if (!filled && a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Add an effect"));  // (it read its id, "xs")
    const bool hov = ImGui::IsItemHovered();
    if (filled && keys::modifierExact("mixer.slotListWheelMove") && hov && ImGui::GetIO().MouseWheel != 0) {
      ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
      ui::wheelClaim();
      wheelSlot(a, t.id, k, ImGui::GetIO(), true);
    }
    if (hov) dl->AddRectFilled(ImVec2(b0.x + 2, y + 1), ImVec2(b1.x - 2 - barW, y + rowH - 1), theme::withAlpha(P.surface700, 0.8f), 2.0f);
    if (ImGui::IsItemClicked()) {
      a.selMixer = t.id;
      if (filled) a.fxEditor = {t.id, k};
      else ImGui::OpenPopup("##xpick");
    }
    if (ImGui::BeginPopup("##xpick")) {
      menus::effectItems([&a, id = t.id, k](const std::string& type) {
        a.later([&a, id, k, type] {
          if (!a.doc.setSlotPlugin(id, k, type)) return;
          a.fxEditor = {id, k};
          gSlotScroll[id] = 1e6f;  // the list shows its end: the new effect and the add row (clamped when drawn)
        });
      });
      ImGui::EndPopup();
    }
    if (filled && ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##xslot");
    if (ImGui::BeginPopup("##xslot")) {
      mixerSlotMenu(a, t.id, k);
      ImGui::EndPopup();
    }
    const std::string name = info ? info->name : hosted ? es->plugin.type : std::string();
    if (filled) {
      ui::Hint(name + "   (click: open \xC2\xB7 right-click: slot menu \xC2\xB7 drag: move, Ctrl copies)");
      if (ImGui::BeginDragDropSource()) {
        SlotDrag sd{t.id, k};
        ImGui::SetDragDropPayload("GL_SLOT", &sd, sizeof sd);
        ui::DragPreview(ui::Icon::Mixer, ("Move " + name).c_str(), 0, info ? info->type.c_str() : nullptr);
        ImGui::EndDragDropSource();
      }
    } else {
      ui::Hint("Click: add an effect after the last one (or drop one here)");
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
    const float cy = std::round(y + rowH * 0.5f);
    const float ty = theme::textTop(a.fontRegular, fs, y, rowH);
    float nx = x0;
    if (filled) {
      const bool on = es->enabled;
      const bool loading = hosted || (info && isHostedType(info->type) && hostedLoading(a, PluginTarget{t.id, k}));
      // K-450 in every strip size: a built-in effect leads with its own icon, faded when bypassed; an
      // installed plugin (no icon of ours) with the on / off LED (bypassed: dark).
      if (info && ui::drawPluginIcon(dl, info->type, ImVec2(nx + 6, cy), 12, ui::PluginIconSurface::MixerSlot, on ? 1.0f : 0.4f)) {
        nx += 15;
      } else {
        if (info) ui::notePluginIconFallback(info->type, ui::PluginIconSurface::MixerSlot);
        ui::Led(dl, ImVec2(nx + 3, cy), 2.5f, on);
        nx += 9;
      }
      // K-475 A2: where a strip shows no names, the bypassed effect's mark has a line across it (it was only fainter)
      if (!on && !names) {
        const float mid = x0 + (nx - 3.0f - x0) * 0.5f;  // the icon's or the lamp's middle; the ends stay inside its rounded corners
        dl->AddLine(ImVec2(mid - 4.0f, cy + 4.0f), ImVec2(mid + 4.0f, cy - 4.0f), ink.off, 1.5f);
      }
      const ImU32 col = on && !loading ? ink.on : ink.off;
      const float nx1 = x1 - knobW;
      // K-475 A2: a bypassed effect's name is struck through too (not only dimmed), the line fading with the name
      const float drawn = names ? namefit::draw(dl, a.fontRegular, fs, ImVec2(nx, ty), nx1 - nx, col, name.c_str(), true, kSlotMinLetters, !on) : 0.0f;
      if (a11ytree::collecting())  // K-475 A2: the row says its effect, and "bypassed" when it is (it was "xs", no state)
        a11ytree::nodeFor(rowItem, a11y::Role::Button, name, on ? std::string() : std::string(i18n::tr("bypassed")));
      char db[200];
      std::snprintf(db, sizeof db, "  row track %d slot %d x %.1f..%.1f y %.1f name %s\n", a.doc.song().mixerIndex(t.id), k, static_cast<double>(nx),
                    static_cast<double>(nx + drawn), static_cast<double>(y), name.c_str());
      gSlotDev += db;
      std::snprintf(db, sizeof db, "  rowfade track %d slot %d faded %d bypassed %d\n", a.doc.song().mixerIndex(t.id), k,
                    names && namefit::fades(a.fontRegular, fs, nx1 - nx, name.c_str(), true) ? 1 : 0, on ? 0 : 1);  // K-475 A2
      gSlotDev += db;
      if (knob) {
        ImGui::SetCursorScreenPos(ImVec2(x1 - 1 - ui::KnobMinSize(), std::round(y + (rowH - ui::KnobMinSize()) * 0.5f)));
        mixerKnob("xm", slotMixParam(t.id, k), ui::KnobKind::FlatWell, {i18n::N_("Mix")});
        gsf::live::item("mix", slotMixParam(t.id, k));
      }
    } else {  // the add row: a quiet "+" while the pointer is near
      char db[120];
      std::snprintf(db, sizeof db, "  addrow track %d slot %d y %.1f\n", a.doc.song().mixerIndex(t.id), k, static_cast<double>(y));
      gSlotDev += db;
    }
    if (!filled && (hov || boxHov)) {
      ui::drawIcon(dl, ui::Icon::Plus, ImVec2(std::round((x0 + x1) * 0.5f), cy), 9, hov ? P.text : P.textFaint);
    }
    // row separators: a hairline between effect rows
    if (r + 1 < first + shown && r + 1 < static_cast<int>(rows.size()))
      dl->AddLine(ImVec2(x0, y + rowH - 0.5f), ImVec2(knob ? x1 - ui::KnobMinSize() - 5 : x1, y + rowH - 0.5f), theme::withAlpha(P.line, 0.35f));  // K-626: clear of the knob's ring
    ImGui::PopID();
  }
  dl->PopClipRect();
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


// ---------------------------------------------------------------- K-480 S5: surround on the strips
// Dev (mixsurround): what the strips drew last frame, in window pixels.
std::vector<std::string> gSurrRows;
int gSurrFrame = -1;
void surrRow(const std::string& row) {
  const int f = ImGui::GetFrameCount();
  if (f != gSurrFrame) gSurrFrame = f, gSurrRows.clear();
  gSurrRows.push_back(row);
}
std::string surrRect(ImVec2 a, ImVec2 b) {
  const ImVec2 o = ImGui::GetMainViewport()->Pos;
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.0f %.0f %.0f %.0f", static_cast<double>(a.x - o.x), static_cast<double>(a.y - o.y), static_cast<double>(b.x - o.x),
                static_cast<double>(b.y - o.y));
  return buf;
}

// K-480 S5b: the chip's line against the number's ("base" = the text baselines, "mid" = the line centres;
// a glyph chip is checked by its centre) and the name's ink under it, for k480_mixer_app.
std::string chipAlignRow(App& a, float chipFont, bool glyph, ImVec2 c0, ImVec2 c1, ImVec2 t0, ImVec2 num, ImVec2 name, float nameW,
                         const std::string& nameText) {
  const float numAsc = a.fontMono->GetFontBaked(theme::kFontLabel)->Ascent;
  const float numH = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, "M").y;
  const float chipBase = glyph ? 0.0f : t0.y + a.fontMono->GetFontBaked(chipFont)->Ascent;
  const ImVec2 nm = a.fontBold->CalcTextSizeA(theme::kFontCaption, 1e9f, 0, nameText.c_str());
  char buf[160];
  std::snprintf(buf, sizeof buf, " base %.1f %.1f mid %.1f %.1f name %s", static_cast<double>(chipBase), static_cast<double>(num.y + numAsc),
                static_cast<double>((c0.y + c1.y) * 0.5f), static_cast<double>(num.y + numH * 0.5f),
                surrRect(name, ImVec2(name.x + std::min(nm.x, nameW), name.y + nm.y)).c_str());
  return buf;
}
constexpr float kPuckIn = 0.3f;  // the front row's ring (distance 0), as a fraction of the puck's radius
void setIfDiff(App& a, ParamId pid, double v) {
  const auto cur = getParam(a.doc.song(), pid);
  if (cur && std::fabs(*cur - v) > 1e-9) a.doc.setParam(pid, v, true);  // the drag is one gesture: one undo step
}

// The position puck in the pan knob's cell: the listener in the middle, the front up, a dot at the
// track's angle and distance. Drag: move it round; double-click: back to its place from pan; right-click: more.
void stripPuck(App& a, const MixerTrack& t, size_t i, ImVec2 p, float r, bool selected) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton("puck", ImVec2(r * 2, r * 2));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  gsf::live::item("position", mixerParam(t.id, MixerParam::Azimuth));
  const ImVec2 c(p.x + r, p.y + r);
  if (act && (ImGui::IsItemActivated() || ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0))) {
    const ImVec2 m = ImGui::GetIO().MousePos;
    const float dx = m.x - c.x, dy = m.y - c.y, len = std::sqrt(dx * dx + dy * dy);
    if (len > 2.0f) {  // on the listener: the angle stays
      setIfDiff(a, mixerParam(t.id, MixerParam::Azimuth), std::atan2(static_cast<double>(dx), static_cast<double>(-dy)) * 180.0 / 3.14159265358979323846);
      setIfDiff(a, mixerParam(t.id, MixerParam::Depth), clampSafe((static_cast<double>(len / r) - kPuckIn) / (1.0 - kPuckIn), 0.0, 1.0));
    }
  }
  if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    surround::place(a.doc, t.id, clampSafe(static_cast<double>(t.pan), -1.0, 1.0) * surround::kSeedDegPerPan, t.depth);
  if (hov && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) ImGui::OpenPopup("puckmenu");
  if (ImGui::BeginPopup("puckmenu")) {
    const struct {
      const char* name;
      double az;
    } spots[] = {{i18n::N_("Front"), 0}, {i18n::N_("Left"), -90}, {i18n::N_("Right"), 90}, {i18n::N_("Behind"), 180}};
    for (const auto& sp : spots)
      if (ImGui::MenuItem(i18n::tr(sp.name))) surround::place(a.doc, t.id, sp.az, t.depth);
    ImGui::Separator();
    if (ImGui::BeginMenu(i18n::tr("Sub send"))) {
      const struct {
        const char* name;
        double v;
      } subs[] = {{i18n::N_("Off"), 0.0}, {"-12 dB", 0.25}, {"-6 dB", 0.5}, {"0 dB", 1.0}};
      for (const auto& sb : subs)
        if (ImGui::MenuItem(i18n::tr(sb.name), nullptr, std::fabs(t.sub - sb.v) < 1e-3)) surround::setSubSend(a.doc, t.id, sb.v);
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(i18n::tr("Surround bus"), nullptr, t.sbus)) surround::setSurroundBus(a.doc, t.id, !t.sbus);
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Show on Stage"))) stageui::showTracks(a, {t.id});  // K-480 S6a
    surrRow("puckmenu showonstage " + surrRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
    ImGui::EndPopup();
  }
  ui::DrawKnobDisc(dl, c, r, hov, act, selected);  // K-626
  dl->AddCircle(c, r * kPuckIn, theme::withAlpha(P.textFaint, 0.5f), 16, 1.0f);   // the front row
  dl->AddLine(ImVec2(c.x, p.y + 1), ImVec2(c.x, p.y + 4), P.textDim, 1.0f);       // the front
  dl->AddCircleFilled(c, 1.5f, P.textFaint, 8);                                   // the listener
  const double rad = static_cast<double>(t.az) * 3.14159265358979323846 / 180.0;
  const float rr = (r - 3.0f) * (kPuckIn + (1.0f - kPuckIn) * std::clamp(t.depth, 0.0f, 1.0f));  // K-626: the dot stays inside the disc's edge
  const ImVec2 dot(c.x + rr * static_cast<float>(std::sin(rad)), c.y - rr * static_cast<float>(std::cos(rad)));
  dl->AddCircleFilled(dot, 3.0f, P.hot, 12);
  ui::Hint("Position round the listener: drag to move it \xC2\xB7 double-click: back to its place from pan \xC2\xB7 right-click: more");
  const std::string where = std::string(i18n::tr("Position")) + ": " + surround::angleCode(t.az) + " \xC2\xB7 " + surround::directionWords(t.az);
  if (act) ImGui::SetTooltip("%s", where.c_str());
  else if (hov) ui::Tooltip(where.c_str());
  char buf[64];
  std::snprintf(buf, sizeof buf, " az %.1f depth %.3f", static_cast<double>(t.az), static_cast<double>(t.depth));
  surrRow("strip " + std::to_string(i) + " puck " + surrRect(p, ImVec2(p.x + r * 2, p.y + r * 2)) + buf);
}

// A bed track's channel meter: one thin bar per channel (the layout's order), labelled in its tooltip.
void channelMeter(App& a, const MixerTrack& t, size_t i, spatial::Layout lay, ImVec2 size, const MixerViewState& v, bool scale) {
  const auto& P = pal();
  const int nc = spatial::channels(lay);
  float pk[8];
  mixmeters::bedPeaks(a, t.id, pk);
  static std::map<ImGuiID, std::array<LevelMeter, 4>> meters;
  std::array<LevelMeter, 4>& lm = meters[ImGui::GetID("chmeter")];
  const float dt = ImGui::GetIO().DeltaTime;
  for (int k = 0; k < 4; ++k) lm[static_cast<size_t>(k)].update(pk[2 * k], pk[2 * k + 1], dt);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::Dummy(size);
  const bool hov = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  auto toPos = [](float g) {
    const float db = g > 1e-6f ? 20.0f * std::log10(g) : -100.0f;
    return std::clamp((db + 60.0f) / 66.0f, 0.0f, 1.0f);
  };
  const float zero = toPos(1.0f), warn = toPos(0.5f);
  const float bw = std::floor((size.x + 1) / static_cast<float>(nc)) - 1;
  std::string labels, tip;
  for (int ch = 0; ch < nc; ++ch) {
    const LevelMeter& m = lm[static_cast<size_t>(ch / 2)];
    const float val = toPos(m.level(ch % 2)), hold = toPos(m.hold(ch % 2));
    const float x0 = std::round(p.x + static_cast<float>(ch) * (bw + 1)), x1 = x0 + bw, y1 = p.y + size.y;
    auto yAt = [&](float f) { return y1 - f * size.y; };
    dl->AddRectFilled(ImVec2(x0, p.y), ImVec2(x1, y1), P.surface950, 1);
    dl->AddRectFilled(ImVec2(x0, std::max(yAt(val), yAt(warn))), ImVec2(x1, y1), P.meterLow);
    if (val > warn) dl->AddRectFilled(ImVec2(x0, std::max(yAt(val), yAt(zero))), ImVec2(x1, yAt(warn)), P.meterMid);
    if (val > zero) dl->AddRectFilled(ImVec2(x0, yAt(val)), ImVec2(x1, yAt(zero)), P.meterHigh);
    if (v.peakHold && hold > 0.01f) {
      const float hy = std::round(yAt(hold));
      dl->AddLine(ImVec2(x0, hy), ImVec2(x1, hy), hold > zero ? P.danger : P.text, 1);
    }
    const char* nm = spatial::channelName(lay, ch);
    labels += std::string(ch ? "," : "") + nm;
    char b[48];
    const float g = m.hold(ch % 2);
    if (g > 1e-6f)
      std::snprintf(b, sizeof b, "%s%-4s %+.1f dB", ch ? "\n" : "", nm, static_cast<double>(20.0f * std::log10(g)));
    else
      std::snprintf(b, sizeof b, "%s%-4s -inf", ch ? "\n" : "", nm);
    tip += b;
  }
  const float zy = std::round(p.y + size.y - zero * size.y);
  dl->AddLine(ImVec2(p.x - 2, zy), ImVec2(p.x, zy), P.textFaint);
  if (scale) {  // the Master: dB ticks on the right, as its stereo meter
    static const float dense[] = {6, 0, -6, -12, -18, -24, -36, -48}, sparse[] = {0, -12, -24, -48};
    const bool roomy = size.y >= 200 - 2 * kMeterInset;
    float lastY = -1e9f;
    for (float db : roomy ? std::vector<float>(dense, dense + 8) : std::vector<float>(sparse, sparse + 4)) {
      const float y = std::round(p.y + size.y - toPos(std::pow(10.0f, db / 20.0f)) * size.y);
      if (y - lastY < 11.0f) continue;
      lastY = y;
      const meterscale::Geometry g = meterscale::geometry(p.x + size.x);
      dl->AddLine(ImVec2(g.tickX0, y), ImVec2(g.tickX1, y), P.textFaint);
      char b[16];
      meterscale::label(b, sizeof b, static_cast<int>(db));
      dl->AddText(a.fontMono, 9.0f, ImVec2(g.labelX, y - 5), db == 0.0f ? P.textDim : P.textFaint, b);
    }
  }
  if (hov) ui::Tooltip(tip.c_str());
  surrRow("strip " + std::to_string(i) + " meter bars " + std::to_string(nc) + " labels " + labels + " " + surrRect(p, ImVec2(p.x + size.x, p.y + size.y)));
}
// The channel meter's width for a layout: one bar of 2 or 3 px per channel, 1 px apart.
float channelMeterW(spatial::Layout lay, float stripW) {
  const int nc = spatial::channels(lay);
  return static_cast<float>(nc) * (stripW >= 60 ? 4.0f : 3.0f) - 1.0f;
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
  gsf::live::Scope gsfStrip("strip", "#mixer:" + std::to_string(t.id));  // K-482 H1: mixer/strips/strip[#mixer:id]/…
  canchor::publishRect(canchor::MixerStrip, t.id, 0, p, ImVec2(p.x + stripW, p.y + stripH));  // J-111d: collaborators' pointers
  const bool isSel = t.id == a.selMixer;
  const bool inSel = isSel || v.sel.count(t.id);
  const float cx = p.x + stripW * 0.5f;
  const ImU32 tc = theme::content(t.color);
  // Insert strip: slate body (lighter when selected) with a darker rim, a
  // colour-tinted name plate on top and a sunken meter / fader well.
  const ImU32 bodyC = inSel ? theme::selectedStrip(P) : P.surface800;
  dl->AddRectFilled(p, ImVec2(p.x + stripW, p.y + stripH), theme::mix(bodyC, P.ink, 0.35f), theme::radius());
  dl->AddRectFilled(p, ImVec2(p.x + stripW, p.y + stripH - 1), bodyC, theme::radius());
  // J-137: outlines lie inside the strip (the first strip touches the pane's clip edge, which cut half of them).
  if (isSel)
    dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(p.x + stripW - 0.5f, p.y + stripH - 0.5f), theme::withAlpha(P.hot, 0.55f), theme::radius());
  else if (inSel)
    dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(p.x + stripW - 0.5f, p.y + stripH - 0.5f), theme::withAlpha(P.hot, 0.3f), theme::radius());
  if (ImU32 fc = 0; const float fl = collabui::flash(a, "mixer/#" + std::to_string(t.id), &fc))  // J-111: a collaborator's change
    dl->AddRect(ImVec2(p.x + 1, p.y + 1), ImVec2(p.x + stripW - 1, p.y + stripH - 1), theme::withAlpha(fc, fl), theme::radius(), 0, 2.0f);
  const float plateH = 36.0f;
  dl->AddRectFilled(ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + stripW - 2, p.y + plateH), theme::mix(P.field, tc, 0.22f), theme::radiusSm());
  dl->AddRectFilled(ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + stripW - 2, p.y + 4), tc, theme::radiusSm(), ImDrawFlags_RoundCornersTop);

  // Header (click: select, Ctrl/Shift: multi-select, right-click: menu, drop target for effects).
  ImGui::SetCursorScreenPos(p);
  gStripRects.push_back({i, p, ImVec2(p.x + stripW, p.y + stripH)});
  // (a release that ends a drag is not a click: the selection that moved stays selected)
  alignaudit::nextGridCell();  // K-544: a strip's plate is a grid cell, not a button in a row
  if (ImGui::InvisibleButton("hdr", ImVec2(stripW, plateH)) && !gStripDrag.active) selectTrack(a, t.id);
  gsf::live::item("plate");  // K-482 H1: number, name, selection, drag to move
  if (a11ytree::collecting()) {  // K-475: the track's name, selected or not (it read its id, "hdr")
    a11ytree::node(a11y::Role::Button, mixerTrackName(s, i));
    if (inSel) a11ytree::states(a11y::state::Selected);
  }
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
    helpcard::noteMenuOwner(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());  // K-482 H5: the plate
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
    if (s.surround.on() && t.sbus && i > 0) h += std::string("   surround bus ") + (s.surround.layout == SurroundLayout::S71 ? "7.1" : "5.1");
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
    helpcard::menuRow(i18n::tr("Mixer track"));  // K-482 H5: last, "Help: Mixer track   F1"
    ImGui::EndPopup();
  }
  std::string num = i == 0 ? "M" : std::to_string(i);
  const float numW = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, num.c_str()).x;
  // K-636 (user 12-22): the icon stands first, right above the name on the same left edge; the number is in the top
  // right corner. What else the first row shows goes between the two. (The Master without an icon keeps its M first.)
  constexpr float kRowY = 7, kIconBox = 14, kNameY = 20;  // the first row's text (the icon is centred on it), the name
  const bool numFirst = i == 0 && t.icon <= 0;
  const float numX = numFirst ? p.x + 6 : std::round(p.x + stripW - 6 - numW);
  dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(numX, p.y + kRowY), isSel ? P.hot : P.textFaint, num.c_str());
  std::array<ImVec2, 5> head;  // Dev: what stands in this row (from, to): number, icon, frozen sign, layout, input
  size_t headN = 0;
  const auto took = [&](float from, float to) { head[headN++] = ImVec2(from - p.x, to - p.x); };
  took(numX, numX + numW);
  float leftX = numFirst ? numX + numW + 4 : p.x + 6;  // the row's free part
  float rightX = numFirst ? p.x + stripW - 6 : numX - 3;
  if (t.icon > 0) {
    // (one pixel to the left: a picture has 1 px of air in its box, so its ink starts with the name)
    trackicons::draw(dl, t.icon, ImVec2(p.x + 5 + kIconBox * 0.5f, p.y + kRowY - 1 + kIconBox * 0.5f), kIconBox, isSel ? P.hot : P.textDim);
    leftX = p.x + 5 + kIconBox + 5;
    took(p.x + 5, p.x + 5 + kIconBox);
  }
  bool marked = false;
  if (const freeze::Unit fu = freeze::mixerUnit(t.id); i > 0 && freezeui::hasMarker(a, fu)) {  // K-87: frozen / hibernating
    const float box = 12.0f;
    marked = true;
    freezeui::drawMarker(a, dl, fu, ImVec2(std::round(rightX - box * 0.5f), p.y + kRowY - 1 + kIconBox * 0.5f), box);
    took(rightX - box, rightX);
    rightX -= box + 3;
    if (ImGui::IsMouseHoveringRect(ImVec2(rightX + 3, p.y + kRowY), ImVec2(rightX + 3 + box, p.y + kRowY + box))) ui::Tooltip(freezeui::statusText(a, fu).c_str());
  }
  if (i > 0) freezeui::drawShade(a, dl, freeze::mixerUnit(t.id), ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + stripW - 2, p.y + plateH));  // K-87: covered
  // K-525 polish: the plate keeps the number and the name. The effect count and the latency tags that
  // crowded the name are folded away: the latency is in the strip's hint and the inspector, the effects
  // in the Slots view and the inspector.
  if (s.surround.on() && t.sbus && i > 0) {  // K-480 S5: a surround bus says its layout, before the number
    const char* lay = s.surround.layout == SurroundLayout::S71 ? "7.1" : "5.1";
    const float w = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, lay).x;
    const float x = std::floor(rightX - (marked ? 0.0f : 2.0f) - w);  // 5 px before the number, 3 before the frozen sign
    if (x >= leftX - 2) {  // a narrow strip that is frozen as well has no room: its channel meter and its hint tell
      dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(x, p.y + kRowY), P.textDim, lay);
      surrRow("strip " + std::to_string(i) + " buslabel " + lay);
      took(x, x + w);
      rightX = x - 3;
    }
  }
  if (i > 0 && t.input >= 0) {  // J-8: the track's audio input, after the icon (when it fits)
    std::string in = "in" + (t.inputStereo ? std::to_string(t.input + 1) + "-" + std::to_string(t.input + 2) : std::to_string(t.input + 1));
    const float x0 = leftX;
    const float w = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, in.c_str()).x;
    if (x0 + w <= rightX) {
      dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(x0, p.y + kRowY), t.armed ? P.danger : P.textDim, in.c_str());
      took(x0, x0 + w);
    }
  }
  {  // Dev (mixsurround): the parts of the first row from the strip's left edge, number first, then the name's edge
    std::string row = "strip " + std::to_string(i) + " head w " + std::to_string(static_cast<int>(stripW)) + " icon " + (t.icon > 0 ? "1" : "0");
    char part[48];
    for (size_t k = 0; k < headN; ++k) {
      std::snprintf(part, sizeof part, " %.1f-%.1f", static_cast<double>(head[k].x), static_cast<double>(head[k].y));
      row += part;
    }
    surrRow(row + " name 6.0");
  }
  namefit::draw(dl, a.fontBold, theme::kFontCaption, ImVec2(p.x + 6, p.y + kNameY), stripW - 12, isSel && P.dark ? P.paper : P.text,
                mixerTrackName(s, i).c_str(), false);  // K-525 polish: a long name fades out (no "Vocal do...")
  if (s.surround.on() && i == 0) {  // K-480 S5: the Master's Listen on chip, top right (Speakers / Headphones / Fold-down)
    const spatial::ListenOn hear = spatial::listenOnFromName(a.settings.getString("audio.listenOn"));
    const char* word = hear == spatial::ListenOn::Headphones ? i18n::tr("Headphones") : hear == spatial::ListenOn::StereoFold ? i18n::tr("Fold-down") : i18n::tr("Speakers");
    // The chip holds the word's whole line (ascent and descent) with 3 px each side and 2 px above and
    // below; where the plate is too narrow for it (between the number and the icons) it holds a glyph.
    constexpr float kChipFont = theme::kFontLabel - 1, kPadX = 3, kPadY = 2;
    const ImVec2 ts = a.fontMono->CalcTextSizeA(kChipFont, 1e9f, 0, word);
    const float lineH = std::ceil(ts.y), chipH = lineH + 2 * kPadY;
    const float room = rightX - leftX;  // 4 px clear of the number or the icon
    // A glyph where the word would not fit, or where the longest of the three words would take over 70% of
    // the plate (a narrow, Compact strip): one form per strip size, whichever mode is on.
    float longest = 0;
    for (const char* w : {i18n::tr("Speakers"), i18n::tr("Headphones"), i18n::tr("Fold-down")})
      longest = std::max(longest, std::ceil(a.fontMono->CalcTextSizeA(kChipFont, 1e9f, 0, w).x));
    const bool glyph = std::ceil(ts.x) + 2 * kPadX > room || longest + 2 * kPadX > (stripW - 12) * 0.7f;
    const float chipW = glyph ? chipH : std::ceil(ts.x) + 2 * kPadX;
    // S5b: the chip sits on the number's line: the word's baseline on the "M"'s, a glyph centred on its line.
    const float numTop = p.y + kRowY, numBase = numTop + a.fontMono->GetFontBaked(theme::kFontLabel)->Ascent;
    const float numMid = numTop + a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, "M").y * 0.5f;
    const float chipY = glyph ? std::round(numMid - chipH * 0.5f) : std::round(numBase - a.fontMono->GetFontBaked(kChipFont)->Ascent - kPadY);
    const ImVec2 c0(std::round(rightX - chipW), chipY), c1(std::round(rightX), chipY + chipH);
    ImGui::SetCursorScreenPos(c0);
    ImGui::InvisibleButton("listenon", ImVec2(c1.x - c0.x, c1.y - c0.y));
    const bool hov = ImGui::IsItemHovered();
    const ImU32 ink = hov ? P.text : P.textDim;
    dl->AddRect(c0, c1, hov ? P.text : P.lineStrong, theme::radiusSm());
    ImVec2 t0, t1;  // what is drawn inside (the text's full line, or the glyph's box)
    if (!glyph) {
      t0 = ImVec2(c0.x + kPadX, c0.y + kPadY), t1 = ImVec2(t0.x + std::ceil(ts.x), t0.y + lineH);
      dl->AddText(a.fontMono, kChipFont, t0, ink, word);
    } else {  // a vector glyph: a speaker, headphones, or two bars folding into one
      t0 = ImVec2(c0.x + kPadX, c0.y + kPadY), t1 = ImVec2(c1.x - kPadX, c1.y - kPadY);
      const float gw = t1.x - t0.x, gh = t1.y - t0.y, gx = t0.x, gy = t0.y;
      if (hear == spatial::ListenOn::Headphones) {
        dl->PathArcTo(ImVec2(gx + gw * 0.5f, gy + gh * 0.55f), gw * 0.42f, 3.14159265f, 2 * 3.14159265f, 10);
        dl->PathStroke(ink, 0, 1.2f);
        dl->AddRectFilled(ImVec2(gx, gy + gh * 0.5f), ImVec2(gx + gw * 0.25f, gy + gh), ink, 1);
        dl->AddRectFilled(ImVec2(gx + gw * 0.75f, gy + gh * 0.5f), ImVec2(gx + gw, gy + gh), ink, 1);
      } else if (hear == spatial::ListenOn::StereoFold) {
        dl->AddLine(ImVec2(gx + gw * 0.15f, gy), ImVec2(gx + gw * 0.4f, gy + gh * 0.55f), ink, 1.2f);
        dl->AddLine(ImVec2(gx + gw * 0.85f, gy), ImVec2(gx + gw * 0.6f, gy + gh * 0.55f), ink, 1.2f);
        dl->AddRectFilled(ImVec2(gx + gw * 0.25f, gy + gh * 0.65f), ImVec2(gx + gw * 0.45f, gy + gh), ink);
        dl->AddRectFilled(ImVec2(gx + gw * 0.55f, gy + gh * 0.65f), ImVec2(gx + gw * 0.75f, gy + gh), ink);
      } else {
        dl->AddRectFilled(ImVec2(gx, gy + gh * 0.33f), ImVec2(gx + gw * 0.35f, gy + gh * 0.67f), ink);
        dl->AddTriangleFilled(ImVec2(gx + gw * 0.35f, gy + gh * 0.33f), ImVec2(gx + gw, gy), ImVec2(gx + gw, gy + gh), ink);
        dl->AddTriangleFilled(ImVec2(gx + gw * 0.35f, gy + gh * 0.33f), ImVec2(gx + gw, gy + gh), ImVec2(gx + gw * 0.35f, gy + gh * 0.67f), ink);
      }
    }
    if (hov) ui::Tooltip((std::string(i18n::tr("Listen on:")) + " " + word).c_str());
    ui::Hint("Listen on: how you hear the surround mix here (exports keep every channel)");
    if (ImGui::IsItemClicked()) ImGui::OpenPopup("listenmenu");
    if (ImGui::BeginPopup("listenmenu")) {
      const spatial::ListenOn modes[] = {spatial::ListenOn::Speakers, spatial::ListenOn::Headphones, spatial::ListenOn::StereoFold};
      const char* labels[] = {i18n::N_("Speakers"), i18n::N_("Headphones (3D)"), i18n::N_("Stereo fold-down")};
      for (int k = 0; k < 3; ++k)
        if (ImGui::MenuItem(i18n::tr(labels[k]), nullptr, hear == modes[k])) a.settings.set("audio.listenOn", std::string(spatial::listenOnName(modes[k])));
      ImGui::EndPopup();
    }
    surrRow(std::string("strip 0 listen ") + spatial::listenOnName(hear) + " " + surrRect(c0, c1) + " ink " + surrRect(t0, t1) + (glyph ? " glyph" : " text") +
            " number " + surrRect(ImVec2(numX, p.y + kRowY), ImVec2(numX + numW, p.y + kRowY + theme::kFontLabel)) + " strip " +
            surrRect(p, ImVec2(p.x + stripW, p.y + stripH)) + chipAlignRow(a, kChipFont, glyph, c0, c1, t0, ImVec2(numX, p.y + kRowY), ImVec2(p.x + 6, p.y + kNameY),
                                                                      stripW - 12, mixerTrackName(s, i)));
  }
  // CPU line on the plate's lower edge (insert + its effects), only from 2 % of a core on: below that it was an
  // unexplained speck under every name (K-636; the exact figure is in the strip's hint). Square-root scale, full at 10 %.
  if (a.engine.profiling() && cpu >= 0.02f) {
    const float x0 = p.x + 6, x1 = p.x + stripW - 6, y = p.y + plateH - 2;
    dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + (x1 - x0) * std::sqrt(std::min(1.0f, cpu / 0.10f)), y + 2), cpu >= 0.10f ? P.danger : P.textDim, 1);
  }

  // Mute lamp (green = on), disable switch (master too) and solo.
  // (user 12-17: the lamp and S stand over the two knobs under them, one column each, with room above the knobs)
  // K-626: two columns for everything over and under the fader (lamp and pan, S and separation, arrow and
  // send level), the fader's well as wide as the two, and the same 5 px between the rows.
  const bool scale = i == 0 && v.masterScale && cx0.masterScale;  // (the Master's fader stands left of its dB scale)
  const float kr = D.knobR;
  // Under what is drawn: the knobs' open rings end sooner than the closed position disc (one line for all strips).
  const float knobH = s.surround.on() ? kr * 2 : kKnobInk;
  const mixknob::Columns col = mixknob::columns(cx, D.w, kr);
  const float lampY = p.y + plateH + kStripRowGap + 7;
  // (the Master has no S: its switch stands between its two knobs)
  const float panX = col.x0, sepX = col.x1, lampX = i > 0 ? col.c0 : std::round((col.c0 + col.c1) * 0.5f), soloCx = col.c1;
  // K-542 option A (user 12-17): the on/off is a power switch the size of S, on S's top and bottom edges
  const ImVec2 bs(stripW >= 60 ? 20.0f : 16.0f, 14);
  {
    const ImVec2 pw0(std::round(lampX - bs.x * 0.5f), std::round(lampY - bs.y * 0.5f));
    if (ui::powerSwitch(dl, "m", pw0, ImVec2(pw0.x + bs.x, pw0.y + bs.y), !t.muted, ui::onOffName(t.name.c_str()), "mixer::strip"))
      a.doc.setParam(mixerParam(t.id, MixerParam::Mute), t.muted ? 0 : 1, false);
    gsf::live::item("mute", mixerParam(t.id, MixerParam::Mute));
    if (static int noted = -1; noted != ImGui::GetFrameCount()) noted = ImGui::GetFrameCount(), devNoteRect("mixpower");  // (dev: the first drawn this frame)
    ui::Hint(t.muted ? "Track is off: click to turn it on" : "Track is on: click to turn it off");
    ui::Tooltip(t.muted ? "Turn on" : "Turn off");
  }
  if (i > 0) {
    ImGui::SetCursorScreenPos(ImVec2(std::round(soloCx - bs.x * 0.5f), std::round(lampY - bs.y * 0.5f)));
    if (stripToggle("s", "S", t.solo, P.hot, bs, "Plays only this track and the tracks routed to and from it",
                    keycaps::fill(i18n::N_("Solo %s"), {mixerTrackName(s, i)})))
      mixops::toggleSolo(a.doc, t.id);  // K-238: a linked group solos together
    gsf::live::item("solo");
    if (static int noted = -1; noted != ImGui::GetFrameCount()) noted = ImGui::GetFrameCount(), devNoteRect("mixsolo");  // (dev: the first drawn this frame)
  }
  // Pan & stereo separation, under the lamp row (14 px high).
  const float knobY = lampY + 7 + kStripRowGap;
  // K-480 S5: in surround a placed track has the position puck in the pan knob's cell and Spread in the
  // separation knob's (the same cells: rows stay aligned).
  const bool puck = s.surround.on() && i > 0 && t.placed && !t.sbus;  // (a surround bus's bed goes to the Master as it is)
  if (puck) {
    stripPuck(a, t, i, ImVec2(panX, knobY), kr, inSel);
  } else {
    ImGui::SetCursorScreenPos(ImVec2(panX, knobY));
    mixerKnob("pan", mixerParam(t.id, MixerParam::Pan), ui::KnobKind::Flat, {i18n::N_("Pan")}, true, mixknob::kPanGlyph, inSel);
    gsf::live::item("pan", mixerParam(t.id, MixerParam::Pan));
    surrRow("strip " + std::to_string(i) + " pan " + surrRect(ImVec2(panX, knobY), ImVec2(panX + kr * 2, knobY + kr * 2)));
  }
  ImGui::SetCursorScreenPos(ImVec2(sepX, knobY));
  if (puck) {
    mixerKnob("spread", mixerParam(t.id, MixerParam::Spread), ui::KnobKind::Flat, {i18n::N_("Spread")}, false, mixknob::kWidthGlyph, inSel);
    gsf::live::item("spread", mixerParam(t.id, MixerParam::Spread));
    ui::Hint("Spread: how wide the sound is round the circle");
  } else {
    mixerKnob("sep", mixerParam(t.id, MixerParam::StereoSep), ui::KnobKind::Flat, mixknob::widthWords(), true, mixknob::kWidthGlyph, inSel);
    gsf::live::item("separation", mixerParam(t.id, MixerParam::StereoSep));
  }
  surrRow("strip " + std::to_string(i) + (puck ? " spread " : " sep ") + surrRect(ImVec2(sepX, knobY), ImVec2(sepX + kr * 2, knobY + kr * 2)));
  float y = knobY + knobH + kStripRowGap;
  const float underY = y;  // (what follows the knobs: the effect list, the waveform or the fader's well)
  // Extended view: effect slot list; waveform view.
  if (v.extended) {
    stripSlots(a, t, ImVec2(p.x + 3, y), stripW - 6, extSlotKnobs(D.w));
    y += slotBoxH(gSlotRows) + kStripRowGap;
  }
  if (gStripWave) {
    stripWave(a, t.id, ImVec2(p.x + 3, y), ImVec2(stripW - 6, kWaveH));
    y += kWaveH + kStripRowGap;
  }

  // Meter pair + fader in a sunken well.
  const float fy = y + 4, bottomH = 44;
  const float fh = std::max(40.0f, p.y + stripH - fy - bottomH);
  const mixmeters::Reading mr = mixmeters::get(a, t.id);
  const float pl = mr.peakL, pr = mr.peakR, rl = mr.rmsL, rr = mr.rmsR;
  // K-480 S5: the Master and a surround bus in surround: a channel meter (one bar per bed channel).
  const spatial::Layout bedLay = s.surround.layout == SurroundLayout::S71 ? spatial::Layout::S71 : spatial::Layout::S51;
  const bool chMeter = s.surround.on() && (i == 0 || t.sbus);
  const float meterW = chMeter ? channelMeterW(bedLay, stripW) : D.meterW, faderW = D.faderW, groupW = meterW + 5 + faderW;
  // K-626: the Master's scale (its labels end 19 px after the meter) is part of what stands in the strip's middle.
  const float gx = std::round(cx - (groupW + (scale ? 19.0f : 0.0f)) * 0.5f);
  const ImVec2 w0(std::min(gx - 3, col.x0), fy - 4), w1(std::max(gx + groupW + (scale ? 22.0f : 3.0f), col.right), fy + fh + 4);
  dl->AddRectFilled(w0, w1, P.dark ? P.field : theme::mix(P.surface600, P.lineStrong, 0.4f), theme::radiusSm());
  const float my = fy + kMeterInset, mh = fh - 2 * kMeterInset;  // the meter; the fader keeps its travel
  if (scale) {  // master: fader left, meter right with its scale
    ImGui::SetCursorScreenPos(ImVec2(gx, fy));
    ui::ParamFader("fader", mixerParam(t.id, MixerParam::Volume), ImVec2(faderW, fh));
    gsf::live::item("volume", mixerParam(t.id, MixerParam::Volume));
    ImGui::SetCursorScreenPos(ImVec2(gx + faderW + 5, my));
    if (chMeter)
      channelMeter(a, t, i, bedLay, ImVec2(meterW, mh), v, true);
    else
      stripMeter(ImGui::GetID("meter"), pl, pr, rl, rr, ImVec2(meterW, mh), v, true, mixerTrackName(s, i));
  } else {
    ImGui::SetCursorScreenPos(ImVec2(gx, my));
    if (chMeter)
      channelMeter(a, t, i, bedLay, ImVec2(meterW, mh), v, false);
    else
      stripMeter(ImGui::GetID("meter"), pl, pr, rl, rr, ImVec2(meterW, mh), v, false, mixerTrackName(s, i));
    ImGui::SetCursorScreenPos(ImVec2(gx + meterW + 5, fy));
    ui::ParamFader("fader", mixerParam(t.id, MixerParam::Volume), ImVec2(faderW, fh));
    gsf::live::item("volume", mixerParam(t.id, MixerParam::Volume));
  }
  ImVec2 lv0, lv1, send0(-1, -1), tag0(-1, -1), tagW, arrowAt;  // the level text, the send level knob, the send's tag (and its ink's ends), its arrow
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
    lv0 = ImVec2(vx, fy + fh + 5), lv1 = ImVec2(vx + ts.x, lv0.y + 10);  // (10: where the digits end)
    dl->AddText(a.fontMono, theme::kFontLabel, lv0, P.textDim, buf);
    if (armRow) stripArmButton(a, t, ImVec2(p.x + 3, fy + fh + 5));  // J-8: disk record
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
    const float ry = p.y + stripH - 4 - kr - 8;  // K-626: the row's centre line is the level knob's, which ends 4 px over the strip's edge
    ImVec2 q(p.x + 4, ry);
    const float arrowW = routed ? col.x1 - 2 - q.x : stripW - 8;
    ImGui::SetCursorScreenPos(q);
    const bool routeHit = ImGui::InvisibleButton("route", ImVec2(arrowW, 16));
    gsf::live::item("route");  // K-482 H1: send from the selected track to this one
    if (a11ytree::collecting()) {  // K-475: a toggle, on while the send is there (it read its id)
      a11ytree::node(a11y::Role::Toggle, keycaps::fill(i18n::N_("Send to %s"), {mixerTrackName(s, i)}));
      a11ytree::states(static_cast<uint16_t>((routed ? a11y::state::Pressed : 0) | (possible ? 0 : a11y::state::Disabled)));
    }
    if (routeHit) {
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
    const char* tag = routed && sc ? "SC" : routed && send->preFader ? "PRE" : nullptr;
    // K-626: the arrow on the lamp's and pan's centre line; SC or PRE over it, and the two together on the level knob's
    arrowAt = ImVec2(routed ? col.c0 : cx, q.y + (tag ? 13.0f : 8.0f));
    if (routed || stripHov) ui::drawIcon(dl, ui::Icon::Up, arrowAt, 11, c);
    if (tag) {
      float ix0 = 0, ix1 = 0;
      theme::inkX(a.fontMono, 9.0f, tag, &ix0, &ix1);
      tag0 = ImVec2(std::round(col.c0 - (ix0 + ix1) * 0.5f), q.y - 3);
      tagW = ImVec2(ix0, ix1);
      dl->AddText(a.fontMono, 9.0f, tag0, sc ? P.accent : P.textDim, tag);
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
      // (GitHub #91: the app's smallest knob, in the separation's column)
      const float sr = ui::kKnobMinRadius;
      send0 = ImVec2(col.x1, ry + 8 - sr);
      ImGui::SetCursorScreenPos(send0);
      if (const int di = s.mixerIndex(t.id); di >= 0) ui::SetNextKnobParam(sendParam(sel->id, di));  // K-446: moves with its automation
      const ui::KnobWords words{d.name.c_str()};
      ui::SetNextKnobKind(ui::KnobKind::Flat, nullptr, inSel);  // K-626
      ui::SetNextKnobWords(words);
      const bool sendCh = ui::Knob("sendlvl", &val, d, sr, nullptr, false, &released);
      gsf::live::item("sendLevel");
      knobTip(words, d, val);
      if (sendCh) a.doc.setSend(sel->id, t.id, std::max(0.0001f, static_cast<float>(val)));
      if (released) a.doc.endGesture();
    }
  }
  if (ui::devKnobsEnabled()) {  // K-626 (dev, with mixsurround): the strip's grid, for k626_mixer_knobs_app
    auto box = [&p](float x0, float y0, float x1, float y1) {
      char b[96];
      std::snprintf(b, sizeof b, "%.2f %.2f %.2f %.2f", static_cast<double>(x0 - p.x), static_cast<double>(y0 - p.y), static_cast<double>(x1 - p.x), static_cast<double>(y1 - p.y));
      return std::string(b);
    };
    std::string row = "strip " + std::to_string(i) + " grid strip=" + box(p.x, p.y, p.x + stripW, p.y + stripH) + " plate=" + box(p.x + plateH, p.y, p.x, p.y) +
                      " lamp=" + box(lampX - bs.x * 0.5f, lampY - bs.y * 0.5f, lampX + bs.x * 0.5f, lampY + bs.y * 0.5f) + " a=" + box(panX, knobY, panX + kr * 2, knobY + kr * 2) +
                      " b=" + box(sepX, knobY, sepX + kr * 2, knobY + kr * 2) + " under=" + box(p.x, underY, p.x, underY) + " well=" + box(w0.x, w0.y, w1.x, w1.y) +
                      " fader=" + box(p.x, fy, p.x, fy + fh) + " level=" + box(lv0.x, lv0.y, lv1.x, lv1.y) +
                      " at=";
    char at[48];
    const ImVec2 o = ImGui::GetMainViewport()->Pos;
    std::snprintf(at, sizeof at, "%.2f %.2f", static_cast<double>(p.x - o.x), static_cast<double>(p.y - o.y));
    row += at;
    if (i > 0) row += " solo=" + box(soloCx - bs.x * 0.5f, lampY - bs.y * 0.5f, soloCx + bs.x * 0.5f, lampY + bs.y * 0.5f);
    if (send0.x >= 0) row += " send=" + box(send0.x, send0.y, send0.x + kr * 2, send0.y + kr * 2);
    if (send0.x >= 0) row += " arrow=" + box(arrowAt.x, arrowAt.y, arrowAt.x, arrowAt.y);
    if (tag0.x >= 0) row += " tag=" + box(tag0.x + tagW.x, tag0.y + 3, tag0.x + tagW.y, tag0.y + 9);  // (3..9: the capitals)
    surrRow(row);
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
  const ImU32 bodyC = inSel ? theme::selectedStrip(P) : P.surface800;
  if (group) {  // a folded group: a second edge behind it, as a stack of strips
    dl->AddRectFilled(ImVec2(p.x + 3, p.y + 3), ImVec2(p.x + stripW, p.y + stripH), theme::mix(bodyC, P.ink, 0.5f), theme::radius());
    dl->AddRectFilled(p, ImVec2(p.x + stripW - 3, p.y + stripH - 3), theme::mix(bodyC, P.ink, 0.35f), theme::radius());
    dl->AddRectFilled(p, ImVec2(p.x + stripW - 3, p.y + stripH - 4), bodyC, theme::radius());
  } else {
    dl->AddRectFilled(p, ImVec2(p.x + stripW, p.y + stripH), theme::mix(bodyC, P.ink, 0.35f), theme::radius());
    dl->AddRectFilled(p, ImVec2(p.x + stripW, p.y + stripH - 1), bodyC, theme::radius());
  }
  const float bw = group ? stripW - 3 : stripW;  // the face's width
  if (isSel || inSel)
    dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(p.x + bw - 0.5f, p.y + stripH - (group ? 3.5f : 0.5f)), theme::withAlpha(P.hot, isSel ? 0.55f : 0.3f),
                theme::radius());
  if (ImU32 fc = 0; !group)
    if (const float fl = collabui::flash(a, "mixer/#" + std::to_string(t.id), &fc))
      dl->AddRect(ImVec2(p.x + 1, p.y + 1), ImVec2(p.x + bw - 1, p.y + stripH - 1), theme::withAlpha(fc, fl), theme::radius(), 0, 2.0f);
  // The plate: the colour along its top, the number (a group: its arrow, which expands it).
  const float plateH = 22.0f;
  dl->AddRectFilled(ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + bw - 2, p.y + plateH), theme::mix(P.field, tc, 0.22f), theme::radiusSm());
  dl->AddRectFilled(ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + bw - 2, p.y + 4), tc, theme::radiusSm(), ImDrawFlags_RoundCornersTop);
  ImGui::SetCursorScreenPos(p);
  gStripRects.push_back({e.index, p, ImVec2(p.x + stripW, p.y + stripH)});
  alignaudit::nextGridCell();  // K-544: a strip's plate is a grid cell, not a button in a row
  const bool plateClick = ImGui::InvisibleButton("hdr", ImVec2(bw, plateH));
  if (a11ytree::collecting()) {  // K-475: as a full strip's plate; a folded group opens
    a11ytree::node(a11y::Role::Button, group ? e.group : mixerTrackName(s, e.index));
    a11ytree::states(static_cast<uint16_t>(group ? a11y::state::Collapsed : isSel ? a11y::state::Selected : 0));
  }
  const bool plateHov = ImGui::IsItemHovered();
  devMenuItem((group ? "group " + e.group : "strip " + std::to_string(e.index)));
  const float bcx = std::round(p.x + bw * 0.5f);
  if (group) {
    ui::drawIcon(dl, ui::Icon::Chevron, ImVec2(bcx, std::round(p.y + 2 + (plateH - 2) * 0.5f)), 10, plateHov ? P.text : P.hot);
    if (plateClick || (plateHov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))) mixhide::setGroupFolded(a.doc, e.group, false);
    if (plateHov)  // K-545g: one counted sentence with its click help (was the help joined on)
      a.setHint(i18n::plural(e.members, "Collapsed group %s: %d track   (click: expand \xC2\xB7 right-click: group menu)",
                             "Collapsed group %s: %d tracks   (click: expand \xC2\xB7 right-click: group menu)", e.group));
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
  // K-542 option A: the on/off is a power switch the size of S, over it (3 px apart), on the same column
  const ImVec2 bs(std::min(20.0f, bw - 8), 14);
  {
    const ImVec2 pw0(std::round(bcx - bs.x * 0.5f), std::round(lampY - 8));
    if (ui::powerSwitch(dl, "m", pw0, ImVec2(pw0.x + bs.x, pw0.y + bs.y), !muted, ui::onOffName(group ? e.group.c_str() : t.name.c_str()), "mixer::slim")) {
      if (group) mixhide::setGroupMute(a.doc, e.group, !muted);
      else a.doc.setParam(mixerParam(t.id, MixerParam::Mute), t.muted ? 0 : 1, false);
    }
  }
  if (group) ui::Hint(muted ? "Every track in the group is off: click to turn them on" : "Click to turn off every track in the group");
  else ui::Hint(muted ? "Track is off: click to turn it on" : "Track is on: click to turn it off");
  ImGui::SetCursorScreenPos(ImVec2(std::round(bcx - bs.x * 0.5f), std::round(lampY - 8) + bs.y + 3));
  if (stripToggle("s", "S", soloed, P.hot, bs, group ? i18n::N_("Solo every track in the group") : i18n::N_("Plays only this track and the tracks routed to and from it"),
                  keycaps::fill(i18n::N_("Solo %s"), {group ? e.group : mixerTrackName(s, e.index)}))) {
    if (group) mixhide::setGroupSolo(a.doc, e.group, !soloed);
    else mixops::toggleSolo(a.doc, t.id);
  }
  if (group && mixops::groupArmed(s, e.group))  // K-358 R2: a record group's one arm button, under S
    groupArmButton(a, e.group, ImVec2(std::round(bcx - 8), std::round(lampY - 8) + 2 * bs.y + 6));
  // The meter along the foot, the name reading upwards above it.
  const float meterH = std::round(std::clamp(stripH * 0.36f, 40.0f, 150.0f));
  const float my1 = p.y + stripH - (group ? 12.0f : 9.0f), my0 = my1 - meterH;
  dl->AddRectFilled(ImVec2(bcx - 7, my0 - 3), ImVec2(bcx + 7, my1 + 3), P.dark ? P.field : theme::mix(P.surface600, P.lineStrong, 0.4f), theme::radiusSm());
  ImGui::SetCursorScreenPos(ImVec2(bcx - 5, my0));
  ui::Meter(ImGui::GetID("meter"), pl, pr, ImVec2(10, meterH), true, ui::meterName(group ? e.group : mixerTrackName(s, e.index)));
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
constexpr float kStripFixedH = 140.0f;  // a strip less its fader, effect list and waveform
float minStripHeight(const MixerViewState& v) {
  // (GitHub #91: 180 with the pan and separation knobs at the app's smallest size, 4 px more than before)
  return kStripFixedH + mixlayout::kFaderMin + (v.extended ? slotBoxH(gSlotRows) + 6 : 0.0f) + (gStripWave ? kWaveH + 4 : 0.0f);
}
// What fits in `height` pixels per strip (mixlayout::stripHeight): sets this frame's effect rows and
// whether the waveform shows, and returns the strip's height.
float fitStripHeight(const MixerViewState& v, float height, int slotRows) {
  mixlayout::HeightInput in;
  in.height = height, in.fixedH = kStripFixedH;
  in.slotRows = v.extended ? std::max(1, slotRows) : 0, in.slotRowsMax = kSlotRowsMax;
  in.slotRowH = gSlotRowH, in.slotBoxPad = 2 * kSlotBoxPad + 6;
  in.waveH = v.waveforms ? kWaveH + 4 : 0.0f;
  const mixlayout::Height h = mixlayout::stripHeight(in);
  gSlotRows = std::max(1, h.slotRows), gStripWave = h.wave;
  return h.stripH;
}

// Routing overview: every track as a node, columns by route depth (master on
// the right), curves for sends (dashed: sidechain, dot: pre-fader).
void drawRoutingOverview(App& a) {
  MixerViewState& v = a.mixerView;
  if (!v.showRouting) return;
  const auto& P = pal();
  const Song& s = a.doc.song();
  ImGui::SetNextWindowSize(ImVec2(760, 420), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin(i18n::tr("Mixer routing###mixrouting"), &v.showRouting, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {  // K-537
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
    dl->AddRectFilled(q, ImVec2(q.x + nodeW, q.y + nodeH), selT ? P.surface600 : hov ? P.surface700 : P.surface800, theme::radius());
    dl->AddRectFilled(q, ImVec2(q.x + 4, q.y + nodeH), theme::rgb(t.color), theme::radius(), ImDrawFlags_RoundCornersLeft);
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

// K-480 S5 dev: a row for the mixsurround dump (the Tracker Mix page's cells add theirs).
void mixerSurroundDevRow(const std::string& row) { surrRow(row); }
// The rows the strips and the Tracker Mix page drew last frame, and every track's place.
std::string mixerSurroundDev(App& a, int frame) {
  const Song& s = a.doc.song();
  char b[160];
  std::snprintf(b, sizeof b, "mixsurround frame %d: layout %s undo %zu\n", frame, surround::layoutKey(s.surround.layout), a.doc.history().position());
  std::string out = b;
  if (gSurrFrame >= frame - 1)
    for (const std::string& r : gSurrRows) out += "  " + r + "\n";
  for (size_t i = 0; i < s.mixer.size(); ++i) {
    const MixerTrack& m = s.mixer[i];
    std::snprintf(b, sizeof b, "  track %zu az %.1f depth %.3f spread %.3f placed %d sbus %d sub %.3f\n", i, static_cast<double>(m.az), static_cast<double>(m.depth),
                  static_cast<double>(m.spread), m.placed ? 1 : 0, m.sbus ? 1 : 0, static_cast<double>(m.sub));
    out += b;
  }
  return out;
}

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
  if (ImGui::MenuItem(i18n::tr("Volume, pan and width"))) mixops::resetParams(a.doc, tracks, {P::Volume, P::Pan, P::StereoSep});
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Volume"))) mixops::resetParams(a.doc, tracks, {P::Volume});
  if (ImGui::MenuItem(i18n::tr("Pan"))) mixops::resetParams(a.doc, tracks, {P::Pan});
  if (ImGui::MenuItem(i18n::tr("Width"))) mixops::resetParams(a.doc, tracks, {P::StereoSep});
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
                          const Song stem = mixops::stemSong(song, job.track);
                          const prov::Recorder rec(stem);  // K-321 c: the track file's exact trail
                          RenderOptions o;
                          o.sampleRate = sr;
                          o.tail = song.barTicks();
                          o.cancel = control.cancel;
                          o.tapPass = rec.pass();
                          const double part = 1.0 / static_cast<double>(jobs.size());
                          o.progress = [&control, k, part](double p) { control.progress((static_cast<double>(k) + p) * part, i18n::N_("Rendering tracks to wave files")); };
                          AudioBuffer buf = renderSong(stem, o);
                          if (control.cancelled() || buf.frames == 0) continue;
                          const std::string tmp = job.file + ".part.wav";  // whole or not at all under the real name
                          if (writeWav(tmp, buf, sr, 24) && platform::replaceFile(tmp, job.file)) {  // origin: prov
                            prov::write(job.file, rec.origin(static_cast<double>(buf.frames) / sr));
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
                          else app.notify(files ? i18n::plural(files, "Rendered %d track to %s", "Rendered %d tracks to %s", dir) : std::string("Nothing rendered: the song is empty"), files == 0);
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
  if (!gHiddenArmed.empty()) ImGui::TextColored(theme::vec(pal().danger), "%s", gHiddenArmed.c_str());  // K-629: counts the toolbar had no room for
  if (!gHiddenSelected.empty()) ImGui::TextColored(theme::vec(pal().textDim), "%s", gHiddenSelected.c_str());
  if (!gHiddenArmed.empty() || !gHiddenSelected.empty()) ImGui::Separator();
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
      a.notify(n ? i18n::plural(n, "Reset manual latency on %d track", "Reset manual latency on %d tracks") : std::string("No track has a manual latency"));
    }
    ImGui::EndMenu();
  }
  const bool viewOpen = ImGui::BeginMenu(i18n::tr("View"));
  devNoteRect("mixmenu.view");
  if (viewOpen) {
    // (dev dump: every toolbar group's entry with its state, so a test sees that nothing is lost where the toolbar is short)
    auto dev = [](const char* name, bool on) { devMenuItem(std::string("menu.") + name + (on ? "=1" : "=0")); };
    ImGui::MenuItem(i18n::tr("Waveforms"), keys::label("mixer.waveforms"), &v.waveforms), dev("wave", v.waveforms);
    ImGui::MenuItem(i18n::tr("Routing overview"), nullptr, &v.showRouting), dev("routing", v.showRouting);
    ImGui::MenuItem(i18n::tr("Effect slots on strips (extended)"), nullptr, &v.extended), dev("slots", v.extended);
    if (ImGui::MenuItem(i18n::tr("Inspector"), keys::label("mixer.inspector"), a.settings.getBool("ui.mixerInspector")))  // GitHub #93 item 2
      a.settings.set("ui.mixerInspector", !a.settings.getBool("ui.mixerInspector"));
    ImGui::Separator();
    static const char* layouts[] = {i18n::N_("Compact strips"), i18n::N_("Normal strips"), i18n::N_("Wide strips")};
    for (int k = 0; k < 3; ++k) {
      if (ImGui::MenuItem(i18n::tr(layouts[k]), nullptr, v.layout == k)) a.settings.set("ui.mixerLayout", k);
      dev(k == 0 ? "size0" : k == 1 ? "size1" : "size2", v.layout == k);
    }
    const bool rowsOpen = ImGui::BeginMenu(i18n::tr("Rows of tracks"));
    dev("rows", v.rows > 1);
    if (rowsOpen) {
      for (int r = 1; r <= 4; ++r)
        if (ImGui::MenuItem(i18n::plural(r, "%d row", "%d rows").c_str(), nullptr, v.rows == r)) v.rows = r;
      ImGui::EndMenu();
    }
    ImGui::Separator();
    static const char* meters[] = {i18n::N_("Peak meters"), i18n::N_("RMS meters"), i18n::N_("Peak + RMS meters")};
    for (int k = 0; k < 3; ++k) {
      if (ImGui::MenuItem(i18n::tr(meters[k]), nullptr, v.meterMode == k)) v.meterMode = k;
      dev(k == 0 ? "meter0" : k == 1 ? "meter1" : "meter2", v.meterMode == k);
    }
    ImGui::MenuItem(i18n::tr("Peak hold"), nullptr, &v.peakHold), dev("hold", v.peakHold);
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
        a.notify(added ? i18n::plural(added, "Added %d track", "Added %d tracks") : std::string("The mixer already has that many tracks"));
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
      a.notify(n ? i18n::plural(n, "Removed %d unused track", "Removed %d unused tracks") : std::string("No unused tracks at the end"));
    });
}

// GitHub #93 item 3: an inspector section's fold header: a chevron and the caption, the whole line a
// button; folded, a one-line summary at its right end. The choice is per person
// ("ui.mixer.fold.<section>"); until one is made the section follows `autoFolded`. True: open.
static bool mixerFoldHeader(App& a, const char* caption, const char* section, bool autoFolded, const std::string& summary, float iw) {
  const theme::Palette& P = pal();
  const std::string key = std::string("ui.mixer.fold.") + section;
  bool folded = mixlayout::sectionFolded(a.settings.getNumber(key), autoFolded);
  ImGui::PushID(section);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = 16.0f;
  const bool foldHit = ImGui::InvisibleButton("##fold", ImVec2(std::max(1.0f, iw), h));
  gsf::live::item((std::string(section) + "/header").c_str());  // K-482 H1: mixer/inspector/<section>/header (fold / open)
  if (foldHit) {
    folded = !folded;
    a.settings.set(key, folded ? 1 : 0);
  }
  const bool hov = ImGui::IsItemHovered();
  ui::Tooltip("Folds or opens this section");  // K-482 H7: one wording for the toggle
  devNoteRect(("mixfold." + std::string(section)).c_str());
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (hov) dl->AddRectFilled(p, ImVec2(p.x + iw, p.y + h), theme::withAlpha(P.text, 0.05f), theme::radiusSm());
  const ImU32 ink = hov ? P.text : P.textDim;
  ui::drawIcon(dl, folded ? ui::Icon::Chevron : ui::Icon::ChevronDown, ImVec2(std::round(p.x + 5), std::round(p.y + h * 0.5f)), 8, ink);
  ImFont* mono = a.fontMono ? a.fontMono : ImGui::GetFont();
  const float fs = theme::kFontLabel;
  const char* cap = i18n::tr(caption);
  const float ty = std::round(p.y + (h - fs) * 0.5f);
  const float capW = mono->CalcTextSizeA(fs, 1e9f, 0, cap).x;
  dl->AddText(mono, fs, ImVec2(p.x + 14, ty), ink, cap);
  if (folded && !summary.empty()) {  // right-aligned; shortened with an ellipsis rather than over the caption
    const float sx0 = p.x + 14 + capW + 10, room = p.x + iw - 2 - sx0;
    const float sw = mono->CalcTextSizeA(fs, 1e9f, 0, summary.c_str()).x;
    // (the caption's ink, K-518: read, not disabled)
    if (room > 12) theme::textEllipsis(dl, mono, fs, ImVec2(std::round(std::max(sx0, p.x + iw - 2 - sw)), ty), room, P.textDim, summary.c_str());
    devNoteRectAt(("mixfoldsum." + std::string(section)).c_str(), std::max(sx0, p.x + iw - 2 - sw), p.y, p.x + iw - 2, p.y + h);
  }
  ImGui::PopID();
  return !folded;
}

// Strip EQ at the bottom of the inspector, laid out after the reference
// mixer's EQ block: a band view (response curve + band handles) beside three
// vertical gain sliders, with frequency and bandwidth wheels under them.
static void stripEqPanel(App& a, const MixerTrack& t, float iw) {
  const theme::Palette& P = pal();
  ImGui::Dummy(ImVec2(0, theme::kS2));
  {  // GitHub #93 item 3: folded at first while the EQ is flat; folded, its summary ("Flat", "+3.0 dB at 2.4k")
    // K-629: open while the inspector has the room for it (the cursor counts from the content's top, so scrolling does not matter)
    constexpr float kEqOpenH = 16.0f + 158.0f;
    const bool room = ImGui::GetCursorPosY() + kEqOpenH <= ImGui::GetWindowHeight();
    if (!mixerFoldHeader(a, i18n::N_("EQUALIZER"), "eq", !t.eqActive() && !room, mixlayout::eqSummary(t.eqGain.data(), t.eqFreq.data(), i18n::tr("Flat"), i18n::tr("more")), iw)) return;
  }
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
  // GitHub #91: the frequency and bandwidth knobs are the app's smallest (22 px), one row under the other.
  const float colW = 26.0f, slidersW = colW * 3, h = 88.0f, kEqKnobRow = ui::KnobMinSize() + 4;
  const float gw = std::max(80.0f, iw - slidersW - theme::kS2);
  ImVec2 p = ImGui::GetCursorScreenPos();
  // Band view.
  {
    ImVec2 q(p.x + gw, p.y + h);
    dl->AddRectFilled(p, q, P.field, theme::radiusSm());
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
    const stripeq::Graph graph{p, gw, h};
    const std::vector<ImVec2> line = stripeq::curve(graph, st);
    const int n = static_cast<int>(line.size());
    dl->PushClipRect(p, q, true);
    look::fillUnder(dl, line.data(), n, mid, theme::withAlpha(P.knobFill, 0.10f), theme::withAlpha(P.knobFill, 0.10f));  // between the curve and 0 dB, without seams
    dl->AddPolyline(line.data(), n, st.active() ? P.knobFill : P.textFaint, 0, 1.5f);
    for (size_t b = 0; b < 3; ++b) {  // K-644: each band's mark on the curve, as beside the values below (nothing to drag here)
      const float x = graph.x(t.eqFreq[b]);
      dl->AddCircleFilled(ImVec2(x, stripeq::yOn(line, x)), 2.5f, theme::rgb(bandCol[b]), 12);
    }
    dl->PopClipRect();
    dl->AddRect(p, q, theme::withAlpha(P.ink, 0.4f), theme::radiusSm());
  }
  // Gain sliders (centre-zero rails, band-coloured fill), one per band.
  for (int b = 0; b < 3; ++b) {
    const size_t bi = static_cast<size_t>(b);
    ImGui::PushID(b);
    gsf::live::Scope gsfEq("eq"), gsfBand("band", "#band:" + std::to_string(b + 1));  // K-482 H1: …/strip/eq/band[#band:n]/…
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
    if (hov || act) a.setHint(keycaps::fill(i18n::N_("%s   (drag \xC2\xB7 Shift fine \xC2\xB7 double-click reset)"), {buf}));
    if (act) ImGui::SetTooltip(i18n::tr("%+.1f dB"), static_cast<double>(g));
    ImGui::PopID();
  }
  // Frequency and bandwidth wheels under the sliders; values under the band view.
  const float wy = p.y + h + 6;
  for (int b = 0; b < 3; ++b) {
    const size_t bi = static_cast<size_t>(b);
    ImGui::PushID(b);
    gsf::live::Scope gsfEq("eq"), gsfBand("band", "#band:" + std::to_string(b + 1));  // K-482 H1: …/strip/eq/band[#band:n]/…
    const float kx = p.x + gw + theme::kS2 + colW * static_cast<float>(b) + std::round((colW - ui::KnobMinSize()) * 0.5f);
    auto knob = [&](const char* id, const ParamDesc& d, float cur, float y, int field) {
      ImGui::SetCursorScreenPos(ImVec2(kx, y));
      double v = cur;
      bool released = false;
      const MixerParam base = field == 1 ? MixerParam::EqLowFreq : MixerParam::EqLowQ;
      const ParamId pid = mixerParam(t.id, static_cast<MixerParam>(static_cast<uint32_t>(base) + static_cast<uint32_t>(bi)));
      ui::SetNextKnobParam(pid);
      const ui::KnobWords words{d.name.c_str()};
      ui::SetNextKnobKind(ui::KnobKind::Flat, nullptr, {false, P.surface900});  // K-626
      ui::SetNextKnobWords(words);
      if (ui::Knob(id, &v, d, ui::kKnobMinRadius, nullptr, false, &released) && !(ui::LastKnobWasReset() && mixerResetSelected(a, pid)))
        edit(bi, field, static_cast<float>(d.clamp(v)));
      knobTip(words, d, v);
      if (released) a.doc.endGesture();
    };
    ParamDesc fd = freqD;
    fd.def = kStripEqDefFreq[bi];
    fd.name = std::string(bandNames[b]) + " frequency";
    ParamDesc bd = qD;
    bd.name = std::string(bandNames[b]) + " bandwidth (Q)";
    knob("f", fd, t.eqFreq[bi], wy, 1);
    knob("q", bd, t.eqQ[bi], wy + kEqKnobRow, 2);
    ImGui::PopID();
  }
  for (const auto& [name, row] : {std::pair<const char*, float>{"FREQ", 0.0f}, {"BW", kEqKnobRow}}) {  // K-626: 8 px before the knobs, on their centre line
    const float tw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, name).x;
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(std::round(p.x + gw + 2 - tw), std::round(theme::textTop(a.fontMono, theme::kFontLabel, wy + row, ui::KnobMinSize()))), P.textFaint, name);
  }
  for (int b = 0; b < 3; ++b) {
    const size_t bi = static_cast<size_t>(b);
    char gain[16], freq[16];
    const float fz = t.eqFreq[bi];
    std::snprintf(gain, sizeof gain, "%+.1f", static_cast<double>(t.eqGain[bi]));
    if (fz >= 1000.0f) std::snprintf(freq, sizeof freq, "%.1fk", static_cast<double>(fz) / 1000.0);
    else std::snprintf(freq, sizeof freq, "%.0f", static_cast<double>(fz));
    const float ly = wy + static_cast<float>(b) * 14.0f;
    dl->AddCircleFilled(ImVec2(p.x + 4, ly + 6), 2.5f, theme::rgb(bandCol[b]), 8);
    // K-644: the gain, and the frequency ending on one line for all three bands: two spaces after the longest gain, or 6 px
    // before FREQ in a narrow panel (one space there).
    auto width = [&](const char* t2) { return a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, t2).x; };
    const float right = std::floor(p.x + 11 + std::min(gw + 2 - width("FREQ") - 6 - 11, width("-18.0  20.0k")));
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(p.x + 11, ly), P.textDim, gain);
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(right - width(freq), ly), P.textDim, freq);
  }
  ImGui::SetCursorScreenPos(ImVec2(p.x, wy + kEqKnobRow + ui::KnobMinSize() + 2));
  ImGui::Dummy(ImVec2(iw, 0));
}

// Mixer toolbar: options menu, layout, rows, extended view, waveforms,
// meter mode, peak hold, routing overview, selection summary.
// The width under which the strips stack over the inspector (mixlayout::stackBelow).
static float mixerStackBelow(App& a) {
  return mixlayout::stackBelow(a.mixerView.layout, a.settings.getBool("ui.mixerInspector"), 8.0f + (a.mixerView.masterScale ? 16.0f : 0.0f));
}
static void mixerToolbar(App& a, float mixerW) {
  MixerViewState& v = a.mixerView;
  const auto& P = pal();
  ui::BeginToolbar("##mixtb");
  gsf::live::Scope gsfBar("toolbar");  // K-482 H1: mixer/toolbar/…
  const float tbY0 = ImGui::GetCursorPosY();
  const ImVec2 menuAt = ImGui::GetCursorScreenPos();
  menuButton("mixmenu", "Mixer menu: disk recording, delay compensation, view, tracks", [&a]() { mixerOptionsMenu(a); });
  gsf::live::item("menu");
  devNoteRectAt("mixmenu", menuAt.x, menuAt.y, menuAt.x + ImGui::GetFrameHeight(), menuAt.y + ImGui::GetFrameHeight());
  ImGui::SameLine(0, 6);
  stageui::viewSwitch(a, ImGui::GetFrameHeight() + 6);  // Mix | Stage (behind it at least the inspector's button)
  ImGui::SameLine(0, 6);
  if (roomops::roomCount(a.doc.song()) > 1) {  // K-224: only the Stage's shown room
    const bool on = a.settings.getNumber("ui.mix.roomFilter") >= 0.5;
    const std::string label = on ? roomops::roomName(a.doc.song(), stageui::currentRoom(a)) : std::string(i18n::tr("All rooms"));
    const bool roomHit = ui::TextButton((label + "##room").c_str(), on, 0, "Show every room's tracks, or only the room the Stage shows (pick it on the Stage)");
    gsf::live::item("room");
    if (roomHit)
      a.settings.set("ui.mix.roomFilter", on ? 0 : 1);
    ImGui::SameLine(0, 6);
  }
  // GitHub #93 item 2: the inspector's button keeps the toolbar's right end, so the groups before it
  // fit in what is left of the line.
  const float inspBtnW = ImGui::GetFrameHeight();
  auto room = [inspBtnW] { return ImGui::GetWindowContentRegionMax().x - inspBtnW - 6 - ImGui::GetCursorPosX(); };
  // K-629: the groups that fit, decided once from the room at the first one and their widths in the
  // current language (mixlayout::toolbarFit); at every width the same order gives way first: the
  // status texts, Routing, Hold, the rows, the strip size, the meters, the waveforms, Slots. All of
  // them are in the mixer menu (the status texts are for reading only).
  const ImGuiStyle& sty = ImGui::GetStyle();
  auto textW = [](const char* t) { return ImGui::CalcTextSize(t).x; };
  auto segW = [&](const char* const* labels, int n) {  // every segment is as wide as the widest (translated) label
    float w = 0;
    for (int i = 0; i < n; ++i) w = std::max(w, textW(i18n::tr(labels[i])) + sty.FramePadding.x * 2);
    return w * static_cast<float>(n) + 4;
  };
  auto buttonW = [&](const char* t) { return textW(i18n::tr(t)) + sty.FramePadding.x * 2; };
  static const char* layouts[] = {i18n::N_("Compact"), i18n::N_("Normal"), i18n::N_("Wide")};
  static const char* layoutHints[] = {"Compact strips", "Normal strips", "Wide strips"};
  static const char* rowNames[] = {"1", "2", "3", "4"};
  static const char* meters[] = {i18n::N_("Peak"), i18n::N_("RMS"), i18n::N_("Both")};
  enum { TbLayout, TbRows, TbSlots, TbWave, TbMeters, TbHold, TbRouting, TbSelected, TbArmed, TbCount };
  const float divW = theme::kS2 + 1 + 6;  // a divider with its margins (its own SameLine replaces the one before it)
  // Strip size and rows belong to the side-by-side mixer; a mixer that stacks at every size has no use for them.
  const bool sizes = mixerW >= mixlayout::kColumnBelow;
  const std::string hidden = mixhideui::hiddenLabel(a.doc.song());
  const size_t selected = mixerSelection(a).size(), armed = armedTracks(a.doc.song()).size();
  const std::string selText = selected > 1 ? i18n::plural(static_cast<long>(selected), "%d track selected", "%d tracks selected") : std::string();
  const std::string armText = armed ? i18n::plural(static_cast<long>(armed), "%d armed", "%d armed") : std::string();
  std::vector<mixlayout::ToolbarItem> items(TbCount);
  items[TbSlots] = {buttonW("Slots"), 0};
  items[TbWave] = {4 + ImGui::GetFrameHeight(), 1};
  items[TbMeters] = {6 + segW(meters, 3), 2};
  items[TbLayout] = {segW(layouts, 3) + 6, 3};
  items[TbRows] = {22 * 4 + 4 + divW, 4};
  items[TbHold] = {4 + buttonW("Hold"), 5};
  items[TbRouting] = {divW + buttonW("Routing"), 6};
  items[TbArmed] = {armText.empty() ? 0.0f : 10 + textW(armText.c_str()), 7};
  items[TbSelected] = {selText.empty() ? 0.0f : 10 + textW(selText.c_str()), 8};
  // (Where `sizes` is off the two are not drawn, but their room still counts: else a group after them would show in the
  // narrow mixer and go away again when it gets wider.)
  // The hidden tracks' button always shows: whole when every group before it fits as well, else the eye alone.
  const float eyeW = 6 + 22.0f, hiddenW = hidden.empty() ? 0.0f : 6 + textW(hidden.c_str()) + sty.FramePadding.x * 2;
  float all = hiddenW;
  for (const mixlayout::ToolbarItem& it : items) all += it.w;
  const float free = room();
  const bool hiddenWhole = !hidden.empty() && all <= free;
  std::vector<bool> fit = mixlayout::toolbarFit(free - (hidden.empty() ? 0.0f : hiddenWhole ? hiddenW : eyeW), items);
  gHiddenArmed = fit[TbArmed] ? std::string() : armText, gHiddenSelected = fit[TbSelected] ? std::string() : selText;
  if (!gHiddenArmed.empty() || !gHiddenSelected.empty()) {  // tracks armed or several selected, and no room to say so: a dot on the menu's button
    const float r = 3.0f;
    const ImVec2 c(menuAt.x + ImGui::GetFrameHeight() - r - 1, menuAt.y + r + 1);
    ImGui::GetWindowDrawList()->AddCircleFilled(c, r, gHiddenArmed.empty() ? P.accent : P.danger, 12);
  }
  gToolbarShown.clear();
  static const char* const devNames[TbCount] = {"size", "rows", "slots", "wave", "meter", "hold", "routing", "selected", "armed"};
  for (size_t i = 0; i < TbCount; ++i)
    if (fit[i] && items[i].w > 0 && (sizes || (i != TbLayout && i != TbRows))) gToolbarShown += std::string(" ") + devNames[i];
  if (!gHiddenArmed.empty() || !gHiddenSelected.empty()) gToolbarShown += " dot";
  if (sizes && fit[TbLayout]) {
    if (ui::Segmented("##layout", layouts, 3, &v.layout, 0, 0, layoutHints)) a.settings.set("ui.mixerLayout", v.layout);
    ui::Hint("Strip width: compact, wide or extra large");
    ImGui::SameLine(0, 6);
  }
  if (sizes && fit[TbRows]) {
    int r = v.rows - 1;
    if (ui::Segmented("##rows", rowNames, 4, &r, 22)) v.rows = r + 1;
    ui::Hint("Wraps the inserts into this many rows");
    ImGui::SameLine(0, 6);
    ui::ToolbarDivider();
    ImGui::SameLine(0, 6);
  }
  if (fit[TbSlots]) {
    if (ui::TextButton(i18n::N_("Slots"), v.extended, 0, i18n::N_("Show each strip's effects on the strip (name and on / off)"))) v.extended = !v.extended;
  }
  if (fit[TbWave]) {
    ImGui::SameLine(0, 4);
    const bool waveHit = ui::ToggleIcon("wave", ui::Icon::Wave, v.waveforms, ImGui::GetFrameHeight(), keys::withKeys(i18n::N_("Waveforms on the strips (%s)"), {keys::cmdKey("mixer.waveforms", "Alt+W")}));
    gsf::live::item("waveforms");
    if (waveHit) v.waveforms = !v.waveforms;
  }
  if (fit[TbMeters]) {
    ImGui::SameLine(0, 6);
    ui::Segmented("##meter", meters, 3, &v.meterMode, 0, 0, nullptr);
    ui::Hint("Shows peak, RMS (average level) or both");
  }
  if (fit[TbHold]) {
    ImGui::SameLine(0, 4);
    if (ui::TextButton("Hold", v.peakHold, 0, "Meters hold their peaks for a moment")) v.peakHold = !v.peakHold;
  }
  if (fit[TbRouting]) {
    ImGui::SameLine(0, 6);
    ui::ToolbarDivider();
    ImGui::SameLine(0, 6);
    if (ui::TextButton("Routing", v.showRouting, 0, "Routing overview: every route between the tracks")) v.showRouting = !v.showRouting;
  }
  // GitHub #58: how many tracks have no strip of their own; the button lists them (a click shows one)
  // with Show all at the end.
  if (!hidden.empty()) {
    ImGui::SameLine(0, 6);
    bool hiddenHit = false;
    if (hiddenWhole) {
      hiddenHit = ui::TextButton(hidden.c_str(), false, 0, "Tracks hidden from the mixer (they still play): click to show them");
    } else {  // the eye alone (its hint has the count)
      const std::string hint = hidden + ": " + i18n::tr("Tracks hidden from the mixer (they still play): click to show them");
      hiddenHit = ui::IconButton("##mixhiddenicon", ui::Icon::EyeOff, false, 22.0f, hint.c_str());
    }
    gsf::live::item("hidden");
    if (hiddenHit) ImGui::OpenPopup("##mixhidden");
    devMenuItem("mixer hidden"), devNoteRect("mixhidden");
    if (ImGui::BeginPopup("##mixhidden")) {
      mixhideui::hiddenMenu(a);
      ImGui::EndPopup();
    }
  }
  auto status = [&](ImU32 col, const std::string& t) {  // texts after the buttons
    ImGui::SameLine(0, 10);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(col), "%s", t.c_str());
  };
  if (!selText.empty() && fit[TbSelected]) status(P.textDim, selText);
  if (!armText.empty() && fit[TbArmed]) status(P.danger, armText);
  {  // GitHub #93 item 2: the inspector shown or hidden, at the toolbar's right end (also the View menu, Ctrl+I)
    ImGui::SameLine(0, 6);
    const float rx = ImGui::GetWindowContentRegionMax().x - inspBtnW;
    ImGui::SetCursorPos(ImVec2(std::max(ImGui::GetCursorPosX(), rx), tbY0));
    const bool on = a.settings.getBool("ui.mixerInspector");
    if (ui::ToggleIcon("inspector", ui::Icon::InspectorSwitches, on, inspBtnW,
                       keys::withKeys(i18n::N_("Inspector: show or hide the selected track's effects, sends and EQ (%s)"), {keys::cmdKey("mixer.inspector", "Ctrl+I")})))
      a.settings.set("ui.mixerInspector", !on);
    devNoteRect("mixinsp");
  }
  ui::EndToolbar();
}

// The wide mixer's strips, after they are drawn (a fader or knob under the
// pointer has had its turn): the wheel scrolls them sideways, at the
// playlist's speed; when they are taller than the pane, the vertical wheel
// scrolls up and down and Shift goes sideways.
// K-629: sideways a wheel step goes from strip to strip (gStripStops), so none is cut at the left edge. A
// trackpad and the scrollbar move freely; when they have been still for kRest, the strips glide to the
// closest whole one. (SDL does not say whether a finger still rests on the pad, so the pause stands for it.)
static void wheelScrollStrips(bool hovered) {
  constexpr float kSidewaysNotch = 80.0f;
  constexpr double kRest = 0.35;
  static float goal = 0;          // where the last wheel step goes
  static double stepAt = -1e9, freeAt = -1;  // when it was made; when a free scroll last moved (-1: at rest)
  static float freeLast = 0;
  const ImGuiIO& io = ImGui::GetIO();
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  const double now = ImGui::GetTime();
  if (ImGui::GetActiveID() == ImGui::GetWindowScrollbarID(w, ImGuiAxis_X)) freeAt = now, freeLast = w->Scroll.x;
  if (freeAt >= 0) {
    if (std::fabs(w->Scroll.x - freeLast) > 0.01f) freeAt = now, freeLast = w->Scroll.x;
    if (now - freeAt > kRest && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !gStripDrag.active) {
      freeAt = -1;
      if (const float to = mixlayout::scrollRest(gStripStops, w->Scroll.x); std::fabs(to - w->Scroll.x) > 0.5f) {
        scrollui::scrollWindow(w, 0, to - w->Scroll.x, true);
        goal = to, stepAt = now;
      }
    }
  }
  if (!hovered || io.KeyCtrl) return;
  const float vertical = ui::wheelTaken() ? 0.0f : io.MouseWheel;
  const bool sidewaysWheel = std::fabs(io.MouseWheelH) >= std::fabs(vertical);
  const float wheel = sidewaysWheel ? io.MouseWheelH : vertical;
  if (wheel == 0) return;
  const bool notch = smoothscroll::isNotch(wheel);
  if (!sidewaysWheel && !io.KeyShift && w->ScrollMax.y > 0) {
    scrollui::scrollWindow(w, 1, -wheel * std::trunc(std::min(5.0f * w->FontRefSize, w->InnerRect.GetHeight() * 0.67f)), notch);
    ui::wheelPaneScrolled();
  } else if (w->ScrollMax.x > 0) {
    if (notch && !gStripStops.empty()) {
      const float from = now - stepAt < 0.25 ? goal : w->Scroll.x;  // (a step while the last one still glides goes on from its end)
      goal = mixlayout::scrollStep(gStripStops, from, -wheel * kSidewaysNotch), stepAt = now, freeAt = -1;
      scrollui::scrollWindow(w, 0, goal - from, true);
    } else {
      scrollui::scrollWindow(w, 0, -wheel * kSidewaysNotch, notch);
      freeAt = now, freeLast = w->Scroll.x;
    }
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
        dl->AddRectFilled(r.a, r.b, theme::withAlpha(P.hot, 0.14f), theme::radius());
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

// K-629: the strips stay where the user left them while the mixer changes its size. The place is taken
// only when the user scrolled (the pane stands elsewhere than this put it) and found again on every
// change of the layout, so pulling an edge out and back ends where it began.
static void keepStripsInView(App& a, bool column, float paneH, float contentH, const mixlayout::WideInput& wi, const mixlayout::Wide& wd,
                             const mixlayout::Layout& ml, const std::vector<size_t>& order, const std::vector<size_t>& flow) {
  struct Kept {
    mixlayout::ScrollPlace at;
    std::vector<float> from, to;
    float scroll = 0, pane = 0, most = 0;
    bool column = false, any = false;
  };
  static Kept k;
  const Song& s = a.doc.song();
  std::vector<float> from(s.mixer.size(), -1.0f), to(s.mixer.size(), -1.0f);  // by mixer index
  constexpr float kEdge = 1.0f;  // a strip at the pane's left edge stands this far in; the gap is 2, so none of the one before shows
  const float pane = column ? paneH - theme::kS2 : wd.stripsW - wi.bar - kEdge;
  float most = 0;
  if (column) {
    for (size_t i = 0; i < flow.size() && i < ml.cells.size(); ++i) {
      const float y = static_cast<float>(ml.cells[i].row) * ml.rowPitch;
      from[flow[i]] = y, to[flow[i]] = y + ml.rowPitch - mixlayout::kRowGap;
    }
    most = std::max(0.0f, contentH + 2 * theme::kS2 - paneH);
  } else {
    int m = 0;
    const float zone = theme::kS2 + wd.masterW + wi.dividerW + wd.lead + mixlayout::leftDockW(wi, wd);
    for (size_t i : order) {
      if (i == 0 || s.mixer[i].dock != 0) continue;
      const float x = zone + mixlayout::middleX(wi, wd, m);
      from[i] = x - kEdge, to[i] = x + (wi.middle[static_cast<size_t>(m)] ? wi.slimW : wd.stripW);
      ++m;
    }
    most = std::max(0.0f, wd.contentW + wi.bar - wd.stripsW);
    const int per = mixlayout::perRow(m, wi.rows);
    gStripStops.assign(1, 0.0f);
    for (int k = 0; k < per; ++k)
      if (const float x = zone + mixlayout::middleX(wi, wd, k) - kEdge; x > 0 && x < most - 0.5f) gStripStops.push_back(x);
    if (most > 0) gStripStops.push_back(most);
  }
  if (column) gStripStops.clear();
  const float now = column ? gMixerStripsScroll : gMixerStripsScrollX;
  const int sel = s.mixerIndex(a.selMixer);
  const bool same = k.any && k.column == column && k.pane == pane && k.most == most && k.from == from;
  if (k.any && k.column == column && std::fabs(now - k.scroll) > 1.0f)  // the user scrolled since
    k.at = mixlayout::scrollPlace(k.from, k.to, now, k.most, k.pane, sel), k.scroll = now;
  else if (k.any && same) {  // (another strip selected)
    const mixlayout::ScrollPlace p = mixlayout::scrollPlace(k.from, k.to, now, k.most, k.pane, sel);
    k.at.selected = p.selected;
  }
  if (!same) {
    if (k.any) {
      if (k.column != column) k.at.into = 0;
      const float want = mixlayout::scrollFor(k.at, from, to, most, pane, sel);
      ImGui::SetNextWindowContentSize(ImVec2(column ? 0.0f : wd.contentW - 2 * theme::kS2, contentH));
      ImGui::SetNextWindowScroll(ImVec2(column ? 0.0f : want, column ? want : -1.0f));
      k.scroll = want;
    }
    k.from = std::move(from), k.to = std::move(to), k.pane = pane, k.most = most, k.column = column, k.any = true;
  }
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
    if (keys::pressed("mixer.inspector")) a.settings.set("ui.mixerInspector", !a.settings.getBool("ui.mixerInspector"));  // GitHub #93 item 2
  }
  mixerToolbar(a, ImGui::GetContentRegionAvail().x);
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
  const bool column = W < mixerStackBelow(a);
  const bool groups = !mixops::groupNames(s).empty();
  // K-224: with the room filter applied. GitHub #58: hidden tracks left out, a folded group as one
  // slim strip where its first member stands, narrow tracks slim.
  const std::vector<mixhide::Entry> entries = mixhide::arrange(s, visibleOrder(a));
  std::vector<size_t> order;
  std::map<size_t, mixhide::Entry> slim;  // mixer index -> its slim strip
  for (const mixhide::Entry& e : entries) {
    order.push_back(e.index);
    if (e.show != mixhide::Show::Strip) slim[e.index] = e;
  }
  if (!gSlotDev.empty()) gSlotDevPrev = std::move(gSlotDev);
  gSlotDev.clear();
  // K-525: the Slots view's box is as tall as the busiest strip shown needs (1..10 rows; K-629: more
  // where the strips have the height, fewer where they have not: fitStripHeight)
  int slotNeed = 1;
  for (size_t i : order)
    if (!slim.count(i)) slotNeed = std::max(slotNeed, slotRowsNeeded(s.mixer[i]));
  gSlotRowH = !column && extSlotKnobs(mixlayout::stripBaseW(v.layout)) ? kSlotKnobRowH : kSlotRowH;
  const float bandH = groups ? 14.0f : 0.0f;
  auto widthOf = [&slim](size_t i, float normal) { return slim.count(i) ? mixhideui::kSlimW : normal; };
  const bool rooms = roomops::roomCount(s) > 1;
  // The thin mixer's flow: the left dock first (the master leads), then the others.
  std::vector<size_t> flow;
  for (size_t i : order)
    if (i == 0 || std::clamp(s.mixer[i].dock, -1, 1) < 0) flow.push_back(i);
  for (size_t i : order)
    if (i != 0 && std::clamp(s.mixer[i].dock, -1, 1) >= 0) flow.push_back(i);
  mixlayout::Layout ml;
  float inspectorMostH = 0;
  if (column) {
    mixlayout::Input in;
    in.width = W, in.height = Hm;
    in.strips = static_cast<int>(order.size());
    for (size_t i : flow) in.widths.push_back(slim.count(i) ? mixhideui::kSlimW : 0.0f);
    in.masterScaleW = v.masterScale ? 16.0f : 0.0f;
    in.below = mixerStackBelow(a);
    in.bandH = bandH;
    in.padding = theme::kS2;
    in.inspectorH = static_cast<float>(a.settings.getNumber("ui.mixerInspectorH"));
    // The rows scroll, so list and waveform only give way where not even one row would fit the pane.
    fitStripHeight(v, std::max(Hm - 2 * in.padding - bandH, 0.0f), slotNeed);
    gSlotRows = std::min(gSlotRows, std::max(1, std::min(slotNeed, kSlotRowsMax)));  // (rows of strips: as many list rows as needed, no more)
    in.minStripH = minStripHeight(v);
    ml = mixlayout::compute(in);
    inspectorMostH = mixlayout::inspectorDragMaxH(in);
  }
  // J-83: the thin mixer scrolls with the wheel; its faders, knobs and slots
  // take the wheel only after a click or with Ctrl (Settings > Interface).
  // Read every frame: resizing across the breakpoint flips it at once.
  const bool wheelScrolls = wheelroute::paneScrolls(wheelroute::modeFromSetting(a.settings.getNumber("ui.mixerWheel")), column);
  gMixerWheelScrolls = wheelScrolls;
  ui::WheelPolicyScope wheelScope(wheelScrolls);
  // GitHub #93 item 2: hidden, the strips take the whole mixer (and a thin column its whole height).
  const bool showInspector = a.settings.getBool("ui.mixerInspector") && (!column || ml.showInspector);
  // K-338, K-629: side by side, the strips share what the inspector leaves, evenly and up to a limit;
  // the inspector takes what they cannot use, up to its own (mixlayout::wide).
  // The line between them drags to give the inspector a width of its own (0: automatic).
  mixlayout::WideInput wi;
  mixlayout::Wide wd;
  if (!column) {
    wi.width = W, wi.size = v.layout, wi.inspector = showInspector;
    wi.preferred = static_cast<float>(a.settings.getNumber(mixlayout::inspectorWidthKey(v.layout)));
    for (size_t i : order) {
      const int dock = i == 0 ? -1 : std::clamp(s.mixer[i].dock, -1, 1);
      const bool narrow = slim.count(i) != 0;  // GitHub #58: slim strips
      if (i == 0) continue;                    // (the master)
      if (dock < 0) ++(narrow ? wi.leftSlim : wi.left);
      else if (dock > 0) ++(narrow ? wi.rightSlim : wi.right);
      else wi.middle.push_back(narrow);
    }
    wi.rows = v.rows;
    wi.slimW = mixhideui::kSlimW;
    wi.masterExtra = 8.0f + (v.masterScale ? 16.0f : 0.0f);
    wi.dividerW = theme::kS3;
    wi.padding = theme::kS2;
    // Strips that stay higher than the pane at their lowest bring a vertical scrollbar: it gets its own room.
    const float rowsH = static_cast<float>(std::clamp(v.rows, 1, 4));
    const float lowest = fitStripHeight(v, 0.0f, slotNeed);
    if (rowsH * (lowest + bandH + 6.0f) - 6.0f + 2 * theme::kS2 + 8.0f > Hm) wi.bar = 8.0f;
    wd = mixlayout::wide(wi);
  }
  const float inspectorH = column ? ml.inspectorH : 0.0f;
  const int rowCount = std::clamp(v.rows, 1, 4);
  float rowH = ml.rowH;
  if (!column) {  // (the pane's height less the scrollbar the layout needs, not the one of the last frame)
    const float avail = Hm - 2 * theme::kS2 - (wd.scrolls ? 8.0f : 0.0f);
    rowH = fitStripHeight(v, std::floor((avail - static_cast<float>(rowCount) * bandH - static_cast<float>(rowCount - 1) * 6.0f) / static_cast<float>(rowCount)), slotNeed);
  }
  const float contentH = column ? static_cast<float>(std::max(ml.rows, ml.addRow + 1)) * ml.rowPitch - mixlayout::kRowGap
                                : static_cast<float>(rowCount) * (rowH + bandH + 6.0f) - 6.0f;
  keepStripsInView(a, column, Hm - inspectorH, contentH, wi, wd, ml, order, flow);

  // ---------------- strips ----------------
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS2, theme::kS2));
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 8.0f);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.dark ? P.well : P.surface900));
  std::optional<gsf::live::Scope> gsfStrips;  // K-482 H1: mixer/strips while the strip pane draws
  gsfStrips.emplace("strips");
  ImGui::BeginChild("##strips", ImVec2(column ? 0.0f : wd.stripsW, showInspector && column ? -inspectorH : 0),
                    ImGuiChildFlags_AlwaysUseWindowPadding, column ? 0 : ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse);  // the wide mixer routes the wheel itself (wheelScrollStrips)
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);
  devNoteRectAt("mixstrips", ImGui::GetWindowPos().x, ImGui::GetWindowPos().y, ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                ImGui::GetWindowPos().y + ImGui::GetWindowHeight());  // (dev: the strips pane, GitHub #93 item 2)
  gMixerStripsScroll = ImGui::GetScrollY();
  gMixerStripsScrollX = ImGui::GetScrollX();
  gStripRects.clear();
  {
    ui::WheelPolicyScope stripsWheel(wheelScrolls, !column);  // K-848: over the wide mixer's strips, Shift + wheel is wheelScrollStrips'
    StripCtx ctx;
    ctx.focus = sel;
    ctx.dims = stripDims(column ? ml.stripW : wd.stripW);  // (the inserts' width; the master draws with it too)
    ctx.masterScale = !column || ml.masterScale;
    const float stripW = ctx.dims.w, masterW = wd.masterW, gap = 2.0f;
    const int rows = rowCount;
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
      ImGui::Dummy(ImVec2(ml.contentW, contentH));
    } else {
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
    const float midX = x + wd.lead;
    float midEnd = midX;
    for (size_t k = 0; k < middle.size(); ++k) {
      const size_t row = perRow ? k / perRow : 0;
      const float w = widthOf(middle[k], stripW);  // GitHub #58: slim strips
      ImVec2 p(midX + mixlayout::middleX(wi, wd, static_cast<int>(k)), o.y + static_cast<float>(row) * (rowH + bandH + 6.0f) + bandH);
      placed.push_back({middle[k], p, w});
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
    // Group bands above the strips: one label per run of neighbours.
    if (groups)
      for (size_t k = 0; k < placed.size(); ++k) {
        const MixerTrack& t = s.mixer[placed[k].i];
        if (t.group.empty()) continue;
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
      }
    // Strips scrolled out of view are skipped (hundreds of inserts: J-25) unless
    // a menu is open (it may belong to one of them) or a drag is under way.
    const bool cull = !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && !ImGui::GetDragDropPayload();
    for (size_t k = 0; k < placed.size(); ++k) {
      const auto& pl = placed[k];
      const float h = k < leftCount ? zoneH : rowH;
      if (!cull || ImGui::IsRectVisible(pl.p, ImVec2(pl.p.x + pl.w, pl.p.y + h))) {
        drawAny(pl.i, pl.p, pl.w, h);

        if (rooms && pl.i != 0) roomLine(a, pl.i, pl.p, pl.w, h);
      }
    }
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(x - o.x + 8, contentH));
    }
  }
  updateStripDrag(a, column);
  sel = s.mixerTrack(a.selMixer);  // a strip dropped in a new place is a whole-song edit that replaces the mixer
  if (!column) wheelScrollStrips(ImGui::IsWindowHovered());
  if (!column) {  // K-525 polish: no strip cut hard by the inspector (K-629: only where one is cut: they mostly end at the edge)
    const float x0 = ImGui::GetWindowPos().x + theme::kS1, x1 = ImGui::GetWindowPos().x + ImGui::GetWindowWidth();
    if (std::any_of(gStripRects.begin(), gStripRects.end(), [&](const StripRect& r) { return (r.a.x < x0 - 1 && r.b.x > x0 + 1) || (r.a.x < x1 - 1 && r.b.x > x1 + 1); }))
      edgefade::horizontal(P.dark ? P.well : P.surface900);
  }
  ImGui::EndChild();
  gsfStrips.reset();
  if (!column) {  // the strips' ground goes on for the gap at the right
    const ImVec2 q0(ImGui::GetItemRectMax().x, ImGui::GetItemRectMin().y);
    ImGui::GetWindowDrawList()->AddRectFilled(q0, ImVec2(q0.x + mixlayout::kPaneGap, ImGui::GetItemRectMax().y), P.dark ? P.well : P.surface900);
  }

  // ---------------- inspector ----------------
  if (showInspector) {
    if (!column) ImGui::SameLine(0, mixlayout::kPaneGap);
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
    std::optional<gsf::live::Scope> gsfInsp;  // K-482 H1: mixer/inspector/…
    gsfInsp.emplace("inspector");
    ImGui::PopStyleColor();
    devNoteRectAt("mixinspector", ImGui::GetWindowPos().x, ImGui::GetWindowPos().y, ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                  ImGui::GetWindowPos().y + ImGui::GetWindowHeight());  // (dev: GitHub #93 item 2)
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
      // GitHub #93 item 2: each strip size keeps its own width (Compact may go down to 200 px).
      const char* wkey = mixlayout::inspectorWidthKey(v.layout);
      if (dragging && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f))
        a.settings.set(wkey, static_cast<double>(std::round(gl::clampSafe(right - m.x, mixlayout::inspectorMinW(v.layout), mixlayout::inspectorDragMaxW(W, v.layout)))));
      if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) a.settings.set(wkey, 0), dragging = false;
      if (hov || dragging) ImGui::GetWindowDrawList()->AddLine(ImVec2(wp.x + 1, wp.y), ImVec2(wp.x + 1, wp.y + wh), P.hot, 2.0f);
    }
    else {  // K-629: under the strips its upper edge drags in the same way (double-click: automatic)
      static bool dragging = false;
      const ImVec2 wp = ImGui::GetWindowPos(), m = ImGui::GetIO().MousePos;
      const float ww = ImGui::GetWindowWidth(), bottom = wp.y + ImGui::GetWindowHeight();
      devNoteRectAt("mixsplit", wp.x, wp.y, wp.x + ww, wp.y + 6);
      const bool hov = ImGui::IsWindowHovered() && !ImGui::IsAnyItemActive() && m.y >= wp.y && m.y < wp.y + 6 && m.x >= wp.x && m.x < wp.x + ww;
      if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) dragging = true;
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) dragging = false;
      if (hov || dragging) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
      if (hov && !dragging) a.setHint(i18n::tr("Drag to resize the inspector (double-click: automatic)"));
      if (dragging && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f))
        a.settings.set("ui.mixerInspectorH", static_cast<double>(std::round(gl::clampSafe(bottom - m.y, mixlayout::kInspectorMinH, inspectorMostH))));
      if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) a.settings.set("ui.mixerInspectorH", 0), dragging = false;
      if (hov || dragging) ImGui::GetWindowDrawList()->AddLine(ImVec2(wp.x, wp.y + 1), ImVec2(wp.x + ww, wp.y + 1), P.hot, 2.0f);
    }
    if (sel) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      size_t si = static_cast<size_t>(s.mixerIndex(sel->id));
      const float iwAll = ImGui::GetContentRegionAvail().x;
      // K-629: a wide inspector's sections stand in two equal columns: input and effects, then sends, strip and EQ.
      const bool twoCols = iwAll >= mixlayout::kInspectorTwoColumns - 2 * theme::kS3;
      const float iw = twoCols ? std::floor((iwAll - theme::kS4) * 0.5f) : iwAll;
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
        theme::textEllipsis(dl, a.fontBold, theme::kFontTitle, ImVec2(nx, p.y + 2), iwAll - rw - (nx - p.x) - 12, P.text, mixerTrackName(s, si).c_str());
        if (!role.empty()) dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(p.x + iwAll - rw, p.y + 6), P.textFaint, role.c_str());
        ImGui::Dummy(ImVec2(iwAll, 22));
      }
      // Latency (own effects, manual offset, input) and CPU.
      const ProgMixer* pm = progMixer(a, sel->id);
      {
        const double sr = a.engine.sampleRate();
        std::string line, brief;  // (brief: without the samples, for a narrow inspector)
        if (pm && pm->latOwn > 0)
          line = "Latency " + std::to_string(pm->latOwn) + " smp (" + latencyLabel(pm->latOwn, sr) + ")", brief = "Latency " + latencyLabel(pm->latOwn, sr);
        else
          line = brief = "No latency";
        const size_t own = line.size();
        if (pm && pm->latIn > 0) line += " \xC2\xB7 input " + latencyLabel(pm->latIn, sr);
        if (pm && !a.builder.pdc()) line += " \xC2\xB7 compensation off";
        if (a.engine.profiling()) {
          char b[32];
          std::snprintf(b, sizeof b, " \xC2\xB7 CPU %.1f%%", a.perf.insertTotal(sel->id) * 100.0f);
          line += b;
        }
        if (a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, line.c_str()).x > iw) line.replace(0, own, brief);
        ImGui::PushFont(a.fontMono, theme::kFontLabel);
        ImGui::TextColored(theme::vec(P.textDim), "%s", line.c_str());
        ImGui::PopFont();
        ui::Hint("Latency this track's effects (and its manual setting) add, and how late its input arrives (delay compensation lines up every path)");
      }
      ImGui::Dummy(ImVec2(0, theme::kS1));
      // GitHub #93: the inspector's label + field rows (Monitor, Trim, the sends, Latency) share one label
      // column: the widest label (a send's name up to 80 px) and 8 px, so no field touches its label.
      float formCol = 0;
      {
        for (const char* l : {"Monitor", C_("input gain", "Trim"), "Latency"}) formCol = std::max(formCol, ImGui::CalcTextSize(i18n::tr(l)).x);
        for (const Send& sd : sel->sends)
          if (const int ti = s.mixerIndex(sd.to); ti >= 0) formCol = std::max(formCol, std::min(80.0f, ImGui::CalcTextSize(mixerTrackName(s, static_cast<size_t>(ti)).c_str()).x));
        formCol = std::ceil(std::min(formCol, 80.0f) + 8.0f);
      }
      const ImVec2 colTop = ImGui::GetCursorScreenPos();
      {
        gsf::live::Scope gsfInput("input");
        mixerInputPanel(a, *sel, iw, formCol);  // J-8: audio input, monitoring, arm
      }
      if (mixerFoldHeader(a, i18n::N_("EFFECTS"), "effects", false, std::string(), iw)) {  // GitHub #93 item 3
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
        for (int k = 0; k < static_cast<int>(sel->slots.size()); ++k) {
          const EffectSlot& es = sel->slots[static_cast<size_t>(k)];
          ImGui::PushID(k);
          gsf::live::Scope gsfFx("effects"), gsfFxSlot("slot", "#slot:" + std::to_string(k + 1));  // K-482 H1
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
          char nb[12];
          std::snprintf(nb, sizeof nb, "%d", k + 1);
          // K-525 polish: numbers right-aligned in their own column (two digits), clear of the LED
          const float numW = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, nb).x;
          // (K-542 option A: centred on the bar's height, the bar being the row less 1 px above and below)
          dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(std::round(q.x + 14 - numW), std::round(theme::textTop(a.fontMono, theme::kFontLabel, rowBase.y + 1, rowH - 2))),
                      occupied ? P.textDim : P.textFaint, nb);  // the slot number stays: only the effect glides
          // K-542 option A (user 12-17): the on/off is a square power switch exactly the bar's height, on the bar's top
          // and bottom edges, 4 px before it
          const float swS = rowH - 2;
          const ImVec2 sw0(q.x + 18, q.y + 1);
          const bool enHit = ui::powerSwitch(dl, "en", sw0, ImVec2(sw0.x + swS, sw0.y + swS), info && es.enabled,
                                             ui::onOffName(info ? info->name.c_str() : nullptr), "mixer::slot");
          if (static int noted = -1; noted != ImGui::GetFrameCount()) noted = ImGui::GetFrameCount(), devNoteRect("slotpower");  // (dev: the first drawn this frame)
          gsf::live::item("enable", slotEnableParam(sel->id, k));
          if (enHit && occupied) ops::setSlotEnabled(a.doc, sel->id, k, !es.enabled);
          if (occupied && ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##enmenu");
          if (ImGui::BeginPopup("##enmenu")) {  // the slot's on/off switch: automation and remote links
            knobContextMenu(a, slotEnableParam(sel->id, k));
            ImGui::EndPopup();
          }
          ui::Hint(occupied ? (es.enabled ? "Bypass this effect (right-click: link the switch to a controller)" : "Enable this effect") : "Empty slot");
          // Slot button: opens the effect list.
          const float tail = occupied ? ui::KnobMinSize() + 4 + 22 + 4 : 0;
          const float bw = iw - (18 + swS + 4) - tail;
          ImVec2 b0(q.x + 18 + swS + 4, q.y + 1);
          ImGui::SetCursorScreenPos(b0);
          ImGui::InvisibleButton("slot", ImVec2(bw, rowH - 2));
          gsf::live::item("effect");  // the effect's name: opens the effect list
          if (a11ytree::collecting())  // K-475: the slot and what is in it (it read its id, "slot")
            a11ytree::node(a11y::Role::Button, keycaps::fill(i18n::N_("Slot %s"), {nb}),
                           info ? info->name : missingHosted ? slotDisplayName : std::string(i18n::tr("Empty")));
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
          dl->AddRectFilled(b0, ImVec2(b0.x + bw, b0.y + rowH - 2), open || hov ? theme::mix(slotBg, P.surface700, 0.6f) : slotBg, theme::radiusSm());
          dl->AddRect(b0, ImVec2(b0.x + bw, b0.y + rowH - 2), theme::withAlpha(P.ink, 0.35f), theme::radiusSm());
          if (static int noted = -1; noted != ImGui::GetFrameCount()) noted = ImGui::GetFrameCount(), devNoteRectAt("slotbarrow", b0.x, b0.y, b0.x + bw, b0.y + rowH - 2);
          // Latency this slot adds, right-aligned before the chevron.
          float latW = 0;
          if (info && pm && static_cast<size_t>(k) < pm->slots.size() && pm->slots[static_cast<size_t>(k)].latency > 0) {
            std::string ls = latencyLabel(pm->slots[static_cast<size_t>(k)].latency, a.engine.sampleRate());
            latW = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, ls.c_str()).x + 6;
            if (bw - 20 - latW + 6 < 20 + 4) {  // a narrow bar: whole milliseconds, 4 px clear of the effect's icon
              ls = std::to_string(std::max(1L, std::lround(1000.0 * pm->slots[static_cast<size_t>(k)].latency / std::max(1.0, a.engine.sampleRate())))) + " ms";
              latW = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, ls.c_str()).x + 6;
            }
            dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(b0.x + bw - 20 - latW + 6, std::round(b0.y + (rowH - 2 - theme::kFontLabel) * 0.5f)),
                        P.accent, ls.c_str());
          }
          // J-132: a stand-in for a plugin that is not installed carries a lit marker before the chevron.
          const bool standIn = info && !es.plugin.original.empty();
          // 0.7.8 (user report: "couldn't load" showed while a plugin loaded): an installed plugin on its
          // way is dimmed with a small spinner; it never reads as failed.
          const bool loading = (info && isHostedType(info->type) && hostedLoading(a, PluginTarget{sel->id, k})) ||
                               (missingHosted && missStatus == host::MissingStatus::Scanning);
          // K-480 S6a: an installed plugin is stereo-only: on the Master or a surround bus of a surround song
          // it is left out (the engine's BedFx::Bypassed); the slot says so ("2.0", dimmed, a tooltip).
          const bool bedBypass = occupied && isHostedType(es.plugin.type) && s.surround.on() && (sel->id == s.masterId() || sel->sbus);
          const char* stereoTag = "2.0";
          const float tagW = bedBypass ? std::ceil(a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, stereoTag).x) + 8 : 0.0f;
          const float markW = (standIn ? 10.0f : loading ? 16.0f : missingHosted ? 10.0f : 0.0f) + tagW;
          const char* labelTxt = info ? info->name.c_str() : missingHosted ? slotDisplayName.c_str() : i18n::tr("Empty slot");
          const ImU32 labelCol = bedBypass ? P.textFaint : info && !loading ? (es.enabled ? P.text : P.textFaint) : missingHosted ? P.textDim : P.textFaint;
          if (bedBypass) {
            const float tx = std::round(b0.x + bw - 20 - latW - (markW - tagW) - tagW + 2);
            const float ty = std::round(theme::textTop(a.fontMono, theme::kFontLabel, b0.y, rowH - 2));
            const ImVec2 t0(tx, b0.y + 3), t1(tx + tagW - 4, b0.y + rowH - 5);
            dl->AddRect(t0, t1, P.textFaint, theme::radiusSm());
            dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(tx + 2, ty), P.textDim, stereoTag);
            surrRow("slot " + std::to_string(k) + " bedfx bypassed " + surrRect(t0, t1));
          }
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
            dl->AddRectFilled(b0, ImVec2(b0.x + bw, b0.y + rowH - 2), theme::withAlpha(fc, 0.25f * fl), theme::radiusSm());
            dl->AddRect(b0, ImVec2(b0.x + bw, b0.y + rowH - 2), theme::withAlpha(fc, 0.95f * fl), theme::radiusSm(), 0, 2.0f);
          }
          ui::Hint(occupied ? "Click to replace \xC2\xB7 double-click to open \xC2\xB7 right-click for options \xC2\xB7 wheel moves it up / down \xC2\xB7 drag to reorder or onto another track (Ctrl copies)"
                            : "Click to insert an effect (or drop one from the browser)");
          if (bedBypass && ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::tr("Stereo only: bypassed in surround (this plugin takes two channels; the Master's surround passes it by)"));
          else if (standIn && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", standin::describe(es.plugin).c_str());  // what plays instead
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
            ImGui::SetCursorScreenPos(ImVec2(b0.x + bw + 4, q.y + (rowH - ui::KnobMinSize()) * 0.5f));
            mixerKnob("mix", slotMixParam(sel->id, k), ui::KnobKind::Flat, {i18n::N_("Mix")}, false, nullptr, {false, P.surface900});  // GitHub #91 (was 20 px)
            gsf::live::item("mix", slotMixParam(sel->id, k));
            ImGui::SetCursorScreenPos(ImVec2(b0.x + bw + 4 + ui::KnobMinSize() + 4, q.y + (rowH - 22) * 0.5f));  // J-128: on the row's centre line
            bool editing = pluginWindowShown(a, PluginTarget{sel->id, k});
            const bool editHit = ui::EyeToggle("edit", editing, 22);
            gsf::live::item("editor");
            if (editHit) togglePluginWindow(a, PluginTarget{sel->id, k});  // Q-6
          }
          ImGui::SetCursorScreenPos(ImVec2(rowBase.x, rowBase.y + rowH + 2));
          ImGui::Dummy(ImVec2(iw, 0));
          ImGui::PopID();
        }
      }
      const float leftEnd = ImGui::GetCursorScreenPos().y;
      if (twoCols) {
        ImGui::SetCursorScreenPos(ImVec2(colTop.x + iw + theme::kS4, colTop.y));
        ImGui::BeginGroup();
      }
      if (si > 0) {
        if (!twoCols) ImGui::Dummy(ImVec2(0, theme::kS2));
        if (mixerFoldHeader(a, i18n::N_("SENDS"), "sends", false, std::string(), iw)) {  // GitHub #93 item 3
          const std::vector<Send> sends = sel->sends;  // a copy: "Remove send" shrinks the track's list mid-loop
          for (const auto& sd : sends) {
            int ti = s.mixerIndex(sd.to);
            if (ti < 0) continue;
            ImGui::PushID(static_cast<int>(sd.to));
            gsf::live::Scope gsfSends("sends"), gsfRow("row", "#mixer:" + std::to_string(sd.to));  // K-482 H1
            const float rowX = ImGui::GetCursorPosX();
            ImGui::AlignTextToFramePadding();
            std::string nm = mixerTrackName(s, static_cast<size_t>(ti));
            // GitHub #93: the name in the shared label column; the level as wide as the room allows but never
            // narrower than its number, else Pre / SC / remove go to the next line.
            const float sendGap = 8.0f;  // K-628: between neighbours
            const float sbW = std::ceil(std::max({32.0f, ui::TextButtonWidth("Pre"), ui::TextButtonWidth("SC")}));
            const float rmGap = 2.0f;  // the cross stands 6 px inside its button: 8 px beside SC
            const float sendsTail = sendGap + 2 * sbW + sendGap + rmGap + 20;
            ImGui::TextUnformatted(theme::fitText(nm.c_str(), formCol - 8));
            devNoteRect("insp.sendlabel");
            ImGui::SameLine(0, 0), ImGui::SetCursorPosX(rowX + formCol);  // (SameLine's own offset counts from the group: the second column)
            float lvl = sd.level;
            const float lvlNeed = ImGui::CalcTextSize("1.00").x + 2 * ImGui::GetStyle().FramePadding.x + 8;
            const bool wrapSend = iw - formCol - sendsTail < lvlNeed;
            ImGui::SetNextItemWidth(wrapSend ? iw - formCol : iw - formCol - sendsTail);
            const bool lvlCh = ImGui::DragFloat("##lvl", &lvl, 0.005f, 0.0f, 1.25f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            gsf::live::item("level");
            if (a11ytree::collecting()) {  // K-475 A8b: the send's level, named after the track it goes to
              char lv[32];
              std::snprintf(lv, sizeof lv, "%.2f", static_cast<double>(lvl));
              a11ytree::node(a11y::Role::Slider, std::string(i18n::tr("Send level")) + ": " + nm, lv);
              a11ytree::range(0.0, 1.25, 0.005, static_cast<double>(lvl));
            }
            if (lvlCh) a.doc.setSend(sel->id, sd.to, std::max(lvl, 0.0001f));
            if (ImGui::IsItemDeactivated()) a.doc.endGesture();
            devNoteRect("insp.sendfield");
            if (wrapSend) ImGui::SetCursorPosX(rowX + formCol);
            else ImGui::SameLine(0, sendGap);
            if (ui::TextButton("Pre", sd.preFader, sbW, "Taps the track before its volume and pan"))
              mixops::setSendPreFader(a.doc, sel->id, sd.to, !sd.preFader);
            ImGui::SameLine(0, sendGap);
            const bool scHit = ui::TextButton("SC", sd.sidechain, sbW, "Feeds only the destination's sidechain input, with no audio");
            gsf::live::item("sidechainOnly");
            if (scHit) a.doc.setSendSidechain(sel->id, sd.to, !sd.sidechain);
            ImGui::SameLine(0, rmGap);
            const bool rmHit = ui::IconButton("x", ui::Icon::Close, false, 20, "Remove send");
            gsf::live::item("remove");
            if (rmHit) a.doc.setSend(sel->id, sd.to, 0.0f);
            ImGui::PopID();
          }
          if (sel->sends.empty()) ImGui::TextColored(theme::vec(P.danger), "%s", i18n::tr("Not routed: this track is silent"));
          ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + iw);
          ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("Use the arrows under the strips to add sends (right-click an arrow for route-only, sidechain and pre-fader)."));
          ImGui::PopTextWrapPos();
          if (!a.selChannels.empty()) {
            ImGui::Dummy(ImVec2(0, theme::kS1));
            gsf::live::Scope gsfSendsPart("sends");
            const bool routeHere = ui::TextButton("Route selected channels here", false, 0);
            gsf::live::item("routeChannelsHere");
            if (routeHere) {
              a.doc.beginGroup("route channels to mixer track");
              for (ObjectId c : a.selChannels) a.doc.routeChannel(c, sel->id);
              a.doc.endGroup();
            }
          }
        }
      }
      if (!twoCols || si > 0) ImGui::Dummy(ImVec2(0, theme::kS2));
      if (mixerFoldHeader(a, i18n::N_("STRIP"), "strip", false, std::string(), iw)) {  // GitHub #93 item 3
        gsf::live::Scope gsfStripPart("strip");  // K-482 H1: mixer/inspector/strip/…
        const std::vector<ObjectId> ids = mixerSelection(a);
        // K-628: one grid, equal widths, 8 px apart, flush with the panel's fields on both sides
        float cell = 0;
        for (const char* w : {"Polarity", "Swap L/R", "Mono", "Disable", "Threaded"}) cell = std::max(cell, ui::TextButtonWidth(w));
        const int cols = std::clamp(static_cast<int>((iw + 8.0f) / (cell + 8.0f)), 1, 3);  // three, or fewer where this language's words need the room
        cell = std::floor((iw - 8.0f * static_cast<float>(cols - 1)) / static_cast<float>(cols));
        const float gridX = ImGui::GetCursorPosX();
        int cellAt = 0;
        auto nextCell = [&] {
          ++cellAt;
          if (const int c = cellAt % cols; c) ImGui::SameLine(gridX + static_cast<float>(c) * (iw + 8.0f) / static_cast<float>(cols));
        };
        if (ui::TextButton("Polarity", sel->invertPolarity, cell, "Reverse polarity (selected tracks)")) mixops::setPolarity(a.doc, ids, !sel->invertPolarity);
        nextCell();
        if (ui::TextButton("Swap L/R", sel->swapLR, cell, "Swap left and right (selected tracks)")) mixops::setSwap(a.doc, ids, !sel->swapLR);
        nextCell();
        if (ui::TextButton("Mono", mixops::isMono(*sel), cell, "Make the track mono (width at 0%) or stereo again"))
          mixops::setMono(a.doc, ids, !mixops::isMono(*sel));
        nextCell();
        if (ui::TextButton("Disable", sel->disabled, cell, "The input passes straight through (no effects, EQ, fader) and costs no CPU"))
          mixops::setDisabled(a.doc, ids, !sel->disabled);
        nextCell();
        if (ui::TextButton("Threaded", sel->threaded, cell, "Allow threaded processing (off: the track always runs on the audio thread)"))
          mixops::setThreaded(a.doc, ids, !sel->threaded);
        // Manual track latency.
        {
          const float rowX = ImGui::GetCursorPosX();
          ImGui::AlignTextToFramePadding();
          ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Latency"));
          devNoteRect("insp.latlabel");
          // GitHub #93: the field in the shared label column, never narrower than its text; when the ms readout
          // and the menu would crush it (a 200 px inspector), they go to the next line.
          ImGui::SameLine(0, 0), ImGui::SetCursorPosX(rowX + formCol);  // (SameLine's own offset counts from the group: the second column)
          int lat = sel->latencyOffset;
          const std::string msText = latencyLabel(sel->latencyOffset, a.engine.sampleRate());
          char latBuf[32];
          std::snprintf(latBuf, sizeof latBuf, "%d smp", lat);
          const float latNeed = ImGui::CalcTextSize(latBuf).x + 2 * ImGui::GetStyle().FramePadding.x + 8;
          const float latTail = theme::kS1 + a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, msText.c_str()).x + theme::kS1 + ImGui::GetFrameHeight();
          const bool wrapLat = iw - formCol - latTail < latNeed;
          ImGui::SetNextItemWidth(wrapLat ? iw - formCol : iw - formCol - latTail);
          const bool latCh = ImGui::DragInt("##lat", &lat, 4.0f, 0, kMaxManualLatency, "%d smp");
          gsf::live::item("latency");  // K-482 H1: the manual latency field (its menu: latencyMenu)
          if (latCh)
            a.doc.editMixerTrack(sel->id, "set track latency", [lat](MixerTrack& m) { m.latencyOffset = std::clamp(lat, 0, kMaxManualLatency); },
                                 (static_cast<uint64_t>(sel->id) << 8) | 0xA7);
          if (ImGui::IsItemDeactivated()) a.doc.endGesture();
          ui::Hint("Manual latency: tells delay compensation this track is late by this much (e.g. external hardware)");
          devNoteRect("insp.latfield");
          if (wrapLat) {
            ImGui::SetCursorPosX(rowX + formCol);
            ImGui::AlignTextToFramePadding();
          } else {
            ImGui::SameLine(0, theme::kS1);
          }
          const float base = ImGui::GetFontBaked()->Ascent;  // K-578: on the word's line, though in smaller type
          ImGui::PushFont(a.fontMono, theme::kFontLabel);
          ImGui::SetCursorPosY(ImGui::GetCursorPosY() + base - ImGui::GetFontBaked()->Ascent);
          ImGui::TextColored(theme::vec(P.textFaint), "%s", msText.c_str());
          ImGui::PopFont();
          ImGui::SameLine(0, theme::kS1);
          menuButton("latmenu", "Track latency: reset, set in ms / samples / beats", [&a, id = sel->id]() { mixerLatencyMenu(a, id); });
          gsf::live::item("latencyMenu");
        }
      }
      stripEqPanel(a, *sel, iw);
      if (twoCols) {
        ImGui::EndGroup();
        const float rightEnd = ImGui::GetCursorScreenPos().y;
        ImGui::SetCursorScreenPos(ImVec2(colTop.x, std::max(leftEnd, rightEnd)));
        ImGui::Dummy(ImVec2(iwAll, 0));
      }
    }
    edgefade::vertical(P.surface900);  // K-525 polish: what runs on past the panel's bottom fades into it
    ImGui::EndChild();
    gsfInsp.reset();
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
  if (!t || slot < 0 || slot >= static_cast<int>(t->slots.size())) return;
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
  routePluginWindows(a);  // installed plugins open as themselves
  if (a.fxEditor.first == kNoId) {
    return;
  }
  const Song& s = a.doc.song();
  const MixerTrack* t = s.mixerTrack(a.fxEditor.first);
  int k = a.fxEditor.second;
  if (!t || k < 0 || k >= static_cast<int>(t->slots.size())) {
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
  std::string dispName = info ? info->name : host::xformat::savedIdentity(slotSt).name;
  if (dispName.empty()) dispName = slotSt.type;
  std::string title = dispName + "  \u00b7  " + mixerTrackName(s, static_cast<size_t>(s.mixerIndex(t->id))) + "  \u00b7  slot " +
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
  const bool gameDock = info && !isHostedType(slotSt.type) && gamepadui::dockPlugins(a);
  const bool loupeFree = slotSt.type == "gl.edison" && !gameDock;
  const bool zoomable = info && !isHostedType(slotSt.type) && !loupeFree;
  int fitFlags = 0;
  if (loupeFree) {
    // K-518: the room between the top bars and the status bar (the viewport's work size also holds the status
    // bar: at 1280 x 720 Loupe ran over it and past the screen, its macro strip cut off).
    ImVec2 r0, r1;
    ui::WorkArea(r0, r1);
    const ImVec2 room(r1.x - r0.x, r1.y - r0.y);
    float lw = 0.0f, lh = 0.0f;
    bool forceSz = false;
    packs::loupePreferredWindowSize(a, 16.0f, 92.0f, room.x, room.y, lw, lh, forceSz);
    ImGui::SetNextWindowSize(ImVec2(std::min(lw, room.x - 16.0f), std::min(lh, room.y - 16.0f)), forceSz ? ImGuiCond_Always : ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(480.0f, 360.0f),
                                        ImVec2(std::max(480.0f, room.x - 16.0f), std::max(360.0f, room.y - 16.0f)));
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
    const ImGuiWindowFlags winFlags = loupeFree ? ImGuiWindowFlags_NoDocking
                                                : (gameDock ? ImGuiWindowFlags_HorizontalScrollbar
                                                            : (ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking | fitFlags));
    vis = ImGui::Begin(title.c_str(), &open, winFlags | ImGuiWindowFlags_NoCollapse);  // K-537: an effect's window never folds to its title bar
  }
  if (info) ui::drawPluginWindowTitleIcon(info->type);  // K-450: also on its tab when docked behind another
  if (vis) {
    ui::KeepWindowInViewport();
    ui::MarkDetachable();  // J-114: pops out / docks back like the panels
    if (loupeFree) {
      {
        gsf::live::Scope gsfFx("fxEditor", "#mixer:" + std::to_string(target.owner) + "/slot:" + std::to_string(target.slot + 1));  // K-482 H1
        drawEffectEditorBody(a, target.owner, target.slot, BodyFrame{std::floor(ImGui::GetContentRegionAvail().x), false, ""});
      }
      if (!ImGui::IsWindowAppearing() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const ImVec2 ws = ImGui::GetWindowSize();
        packs::rememberLoupeWindowSize(a, ws.x, ws.y);
      }
    } else {
      edzoomui::markRows("fxeditor");  // K-216: the header row (fit report)
      {
        gsf::live::Scope gsfFx("fxEditor", "#mixer:" + std::to_string(target.owner) + "/slot:" + std::to_string(target.slot + 1));  // K-482 H1
        drawEffectEditorBody(a, target.owner, target.slot, BodyFrame{width, true, ""});
      }
    }
    if (ImU32 fc = 0; const float fl = collabui::flash(a, collabchat::pluginFlashKey(target.owner, target.slot), &fc)) {
      const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
      ImGui::GetForegroundDrawList()->AddRect(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), theme::withAlpha(fc, 0.90f * fl), theme::radius(), 0, 3.0f);
    }
  }
  ImGui::End();
  if (!open) a.fxEditor = {kNoId, -1};
}

}  // namespace gl
