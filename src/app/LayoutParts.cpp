// Gridline - the layout parts (K-112 R4). See LayoutParts.h.
#include "PluginIcons.h"
#include "LayoutParts.h"
#include "MixerKnobWords.h"
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/EffectSlots.h"
#include "EdgeFade.h"
#include "../core/I18n.h"
#include "../core/LayoutHomes.h"
#include "../core/MenuOpsExtra.h"
#include "../core/MixerOps.h"
#include "../core/MixerHide.h"
#include "../core/Automation.h"
#include "../core/Params.h"
#include "../core/PluginInfo.h"
#include "../core/PluginParams.h"
#include "../core/Project.h"
#include "../core/TrackModes.h"
#include "../engine/ClipOps.h"
#include "../engine/Dsp.h"
#include "../engine/EqDesign.h"
#include "../packs/PacksUi.h"
#include "App.h"
#include "BrowserUi.h"
#include "ContextMenus.h"
#include "BraidUi.h"
#include "DeviceChainUi.h"
#include "FrameProfile.h"
#include "HostedBodies.h"
#include "HostedUi.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "ClipGridView.h"
#include "LayoutStyleUi.h"
#include "LookGeom.h"
#include "MenuParityUi.h"
#include "../core/Meter.h"
#include "../core/LevelMeter.h"
#include "MixerMeters.h"
#include "MixerHideUi.h"
#include "NotesPanel.h"
#include "ScorePanel.h"
#include "Theme.h"
#include "TrackIcons.h"
#include "TrackerEditors.h"
#include "TrackerView.h"
#include "Widgets.h"
#include "Windows.h"
#include "../core/Meter.h"
#include "core/GsfPath.h"
#include "../packs/samplers/patchplayer.h"
#include "GsfLive.h"
#include "../core/ClampSafe.h"

namespace gl::layoutparts {

namespace fs = std::filesystem;
using theme::pal;

namespace {

// K-112D: the instrument's green, as the reference's strips (134, 158, 233).
// K-452: no longer drawn (Studio's slots, slotFace); the callers' fills are kept for a later choice.
constexpr uint32_t kSlotGreen = 0x2F8A47;

// K-452: a strip's slots are Studio's mixer slots (it was a blue pill for an effect, green for the
// instrument): a field-toned face, a quiet outline, the name in the text colour, the plugin's own icon.
void slotFace(ImDrawList* dl, ImVec2 p0, ImVec2 p1, bool occupied, bool hov) {
  const auto& P = pal();
  const ImU32 bg = occupied ? theme::mix(P.field, P.surface800, 0.35f) : P.field;
  dl->AddRectFilled(p0, p1, hov ? theme::mix(bg, P.surface700, 0.6f) : bg, theme::radiusSm());
  dl->AddRect(p0, p1, theme::withAlpha(P.ink, 0.35f), theme::radiusSm());
}

bool* flag(App& a, const char* window) { return layoutui::windowOpenFlag(a, window); }

// True while the part draws in a region without a tab bar (its window shows no name): it titles itself.
bool gOwnTitle = false;
bool ownTitle() { return gOwnTitle; }

// One part's window: docked in its region (the shell docks it), floating where it has none.
template <class F>
void part(App& a, const char* window, int index, ImVec2 firstSize, F&& body) {
  bool* open = flag(a, window);
  if (!open || !*open) return;
  const layout::Preset p = layoutui::active();
  // A part homed in a bar has no window there: the bar draws it (the Info box: the status line).
  if (layoutui::shellBuilt(a, p) && layout::windowHome(window, p).kind == layout::HomeKind::Bar) return;
  // A floating home in a region shell: along the centre region's lower edge, tiled with the others.
  ImVec2 fpos, fsize;
  bool retile = false;
  const bool floatHome = layoutui::floatHome(a, window, firstSize, &fpos, &fsize, &retile);
  if (!floatHome) {
    // Floating the first time: cascaded from the main window's upper left, so panels opened together
    // do not cover each other's title bars (a docked panel ignores it).
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float step = ImGui::GetFrameHeight() + theme::kS2;
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.18f + step * static_cast<float>(index),
                                   vp->WorkPos.y + vp->WorkSize.y * 0.12f + step * static_cast<float>(index)),
                            ImGuiCond_FirstUseEver);
    // K-615: no larger than the room between the bars (a plugin's window can be 640 x 400).
    ImVec2 r0, r1;
    ui::WorkArea(r0, r1);
    const ImVec2 room(std::max(160.0f, r1.x - r0.x), std::max(120.0f, r1.y - r0.y));
    firstSize = ImVec2(std::min(firstSize.x, room.x), std::min(firstSize.y, room.y));
    // Nor when it is remembered from a larger plugin window (in the application it can stand outside the main window).
    if (a.embedded) ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), room);
  }
  const bool vis = ui::BeginDockWindow(window, open, floatHome ? fsize : firstSize);
  // At its home each time it opens, and kept there while the floating parts are tiled again (the
  // centre changed size, a side region opened, another floating part opened or closed), until the
  // person moves or resizes it: then it stays where they put it until it is closed.
  if (floatHome && !ImGui::IsWindowDocked()) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    // Moved means the window itself left the place given to it last (its title bar or empty space
    // dragged, an edge or corner pulled); working a control inside it (a slider dragged) is not.
    struct Placed {
      bool moved = false;
      ImVec2 pos, size;
    };
    static std::map<std::string, Placed> placed;
    Placed& pl = placed[window];
    const auto differs = [](ImVec2 a, ImVec2 b) { return std::fabs(a.x - b.x) > 0.5f || std::fabs(a.y - b.y) > 0.5f; };
    if (ImGui::IsWindowAppearing()) pl.moved = false;
    // Only with the mouse held: the window settling its own size the frames after it appears is not a move.
    else if (!pl.moved && ImGui::IsMouseDown(ImGuiMouseButton_Left) && (differs(w->Pos, pl.pos) || differs(w->SizeFull, pl.size)))
      pl.moved = true;
    const bool off = differs(w->Pos, fpos) || differs(w->SizeFull, fsize);
    if (ImGui::IsWindowAppearing() || (!pl.moved && (retile || off))) {
      ImGui::SetWindowPos(fpos);
      ImGui::SetWindowSize(fsize);
    }
    pl.pos = w->Pos;
    pl.size = w->SizeFull;
  }
  if (vis) {
    const ImGuiWindow* pw = ImGui::GetCurrentWindow();
    gOwnTitle = pw->DockIsActive && pw->DockNode && (pw->DockNode->LocalFlags & ImGuiDockNodeFlags_NoTabBar) != 0;
    // K-106: the tracker parts draw edge to edge (their own frames and boxes).
    // (cp24: the lower band too, the Device chain in the Tracker: its screens draw their own boxes; its
    // 8 px padding left a 16 px strip of empty band round the Channel frame.)
    const bool edge = std::strcmp(window, "Pattern editor") == 0 || std::strcmp(window, "Order list") == 0 ||
                      ((p == layout::Preset::Tracker || p == layout::Preset::Studio) && std::strcmp(window, "Device chain") == 0);
    const float padPart = edge ? 2.0f : theme::kS2;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padPart, padPart));
    ImGui::BeginChild("##part", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    body();
    ImGui::EndChild();
  }
  ui::EndDockWindow();
}

std::string tickText(App& a, Tick t) {
  const Tick org = livelook::arrangementOrigin(a);  // K-489: from the arrangement's start where the clip grid is hidden
  return menuparity::positionText(a, static_cast<double>(t), org);
}

const MixerTrack* chainTrack(App& a, ObjectId channel) {
  const Song& s = a.doc.song();
  if (a.fxEditor.first != kNoId)
    if (const MixerTrack* t = s.mixerTrack(a.fxEditor.first)) return t;
  if (const Channel* c = s.channel(channel)) {
    if (const MixerTrack* t = s.mixerTrack(c->mixerTrack)) return t;
    return s.mixer.empty() ? nullptr : &s.mixer[0];  // routed to the master
  }
  if (const MixerTrack* t = s.mixerTrack(a.selMixer)) return t;
  return nullptr;
}

// ---------------------------------------------------------------- Inspector ----
// Cards (K-112b): the selected region (clip), its track and the track's chain, then two channel
// strips at the bottom: the sound's mixer track and where it goes. A linked track (an instrument
// or audio track) shows its own chain; a free track shows the chain of the selected region's
// sound, with a chooser when the region's pattern plays several channels (as in Studio, nothing
// is linked or split by looking).

// A card's heading (bold, the panel's own title when the window draws no tab).
void cardHeading(const std::string& text) {
  App& a = app();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x, h = 22;
  theme::textEllipsis(ImGui::GetWindowDrawList(), a.fontBold, ImGui::GetFontSize(), ImVec2(p.x + 2, std::round(p.y + (h - ImGui::GetFontSize()) * 0.5f)), w - 4,
                      pal().text, text.c_str());
  ImGui::Dummy(ImVec2(w, h));
}

// A card row: the label dim on the left, the value on the right. A clickable row returns its click.
bool cardRow(const char* id, const char* label, const std::string& value, const char* hint, bool clickable = false) {
  App& a = app();
  const auto& P = pal();
  const float rowH = std::max(18.0f, layoutui::style().inspectorRowH);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  bool click = false, hov = false;
  if (clickable) {
    click = ImGui::InvisibleButton(id, ImVec2(w, rowH));
    hov = ImGui::IsItemHovered();
  } else {
    ImGui::Dummy(ImVec2(w, rowH));
    hov = ImGui::IsItemHovered();
  }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (clickable && hov) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + rowH), theme::withAlpha(P.paper, 0.05f), theme::radiusSm());
  const float fs = ImGui::GetFontSize(), ty = std::round(p.y + (rowH - fs) * 0.5f);
  ImFont* vf = a.fontMono;
  const float vw = std::min(vf->CalcTextSizeA(fs, 1e9f, 0, value.c_str()).x, w * 0.6f);
  theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(p.x + 2, ty), w - vw - 10, P.textDim, i18n::tr(label));
  theme::textEllipsis(dl, vf, fs, ImVec2(p.x + w - vw - 2, ty), vw, clickable && hov ? P.hot : P.text, value.c_str());
  if (hint && hov) ui::Hint(hint);
  return click;
}

std::string clipTitle(const Song& s, const Clip& c) {
  if (c.kind == ClipKind::Pattern) {
    const Pattern* p = s.pattern(c.pattern);
    return p ? p->name : i18n::tr("Pattern");
  }
  if (c.kind == ClipKind::Audio) {
    const Channel* ch = s.channel(c.source);
    return ch ? ch->name : i18n::tr("Audio");
  }
  const AutomationClip* au = s.automation(c.source);
  return au ? au->name : i18n::tr("Automation");
}

std::string dbText(float gain) {
  if (gain <= 0.00001f) return "-inf";
  char b[24];
  double db = 20.0 * std::log10(static_cast<double>(gain));
  if (std::fabs(db) < 0.05) db = 0.0;  // R09-08: a level that rounds to zero reads "0.0", never "-0.0"
  std::snprintf(b, sizeof b, "%.1f", db);
  return b;
}

// A card's foldable heading: a disclosure arrow and the bold title; a click folds or unfolds it.
bool cardFold(const char* id, const std::string& text, bool* open) {
  App& a = app();
  const auto& P = pal();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x, h = 22.0f;
  if (ImGui::InvisibleButton(id, ImVec2(w, h))) *open = !*open;
  const bool hov = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float cy = std::round(p.y + h * 0.5f);
  if (*open) ui::drawIconFit(dl, ui::Icon::Down, ImVec2(p.x + 3, cy - 2), ImVec2(p.x + 10, cy + 3), hov ? P.text : P.textDim);
  else ui::drawIconFit(dl, ui::Icon::Right, ImVec2(p.x + 4, cy - 4), ImVec2(p.x + 9, cy + 4), hov ? P.text : P.textDim);
  theme::textEllipsis(dl, a.fontBold, ImGui::GetFontSize(), ImVec2(p.x + 15, std::round(p.y + (h - ImGui::GetFontSize()) * 0.5f)), w - 17, P.text,
                      text.c_str());
  return *open;
}

// A stepper row: the label dim on the left, the value on the right with up / down arrows. Drag the
// value up or down, click an arrow for one step, double-click for the default. True when changed.
bool cardStepper(const char* id, const char* label, int* v, int lo, int hi, int dflt, const std::string& shown, const char* hint) {
  App& a = app();
  const auto& P = pal();
  const float rowH = std::max(18.0f, layoutui::style().inspectorRowH);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  ImGui::PushID(id);
  const float arrowW = 12;
  ImGui::InvisibleButton("##v", ImVec2(w - arrowW, rowH));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();  // the drag's edits are one undo step
  const int before = *v;
  static float acc = 0;
  if (ImGui::IsItemActivated()) acc = 0;
  if (act && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
    acc -= ImGui::GetIO().MouseDelta.y / 4.0f;
    const int steps = static_cast<int>(acc);
    if (steps != 0) *v = gl::clampSafe(*v + steps, lo, hi), acc -= static_cast<float>(steps);
  }
  if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) *v = dflt, a.doc.endGesture();
  ImGui::SameLine(0, 0);
  const ImVec2 ap = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##up", ImVec2(arrowW, rowH * 0.5f));
  if (ImGui::IsItemClicked()) *v = std::min(hi, *v + 1), a.doc.endGesture();
  const bool hovUp = ImGui::IsItemHovered();
  ImGui::SetCursorScreenPos(ImVec2(ap.x, ap.y + rowH * 0.5f));
  ImGui::InvisibleButton("##dn", ImVec2(arrowW, rowH * 0.5f));
  if (ImGui::IsItemClicked()) *v = std::max(lo, *v - 1), a.doc.endGesture();
  const bool hovDn = ImGui::IsItemHovered();
  ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rowH));
  ImGui::Dummy(ImVec2(0, 0));
  ImGui::PopID();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (hov || act) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + rowH), theme::withAlpha(P.paper, 0.05f), theme::radiusSm());
  const float fs = ImGui::GetFontSize(), ty = std::round(p.y + (rowH - fs) * 0.5f);
  ImFont* vf = a.fontMono;
  const float vw = std::min(vf->CalcTextSizeA(fs, 1e9f, 0, shown.c_str()).x, w * 0.55f);
  theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(p.x + 2, ty), w - vw - arrowW - 10, P.textDim, i18n::tr(label));
  theme::textEllipsis(dl, vf, fs, ImVec2(p.x + w - arrowW - vw - 3, ty), vw, act ? P.hot : *v != dflt ? P.text : P.textDim, shown.c_str());
  const float ax = ap.x + arrowW * 0.5f, cy = p.y + rowH * 0.5f;
  ui::drawIconFit(dl, ui::Icon::Up, ImVec2(ax - 3, cy - 6), ImVec2(ax + 3, cy - 2), hovUp ? P.hot : P.textFaint);
  ui::drawIconFit(dl, ui::Icon::Down, ImVec2(ax - 3, cy + 2), ImVec2(ax + 3, cy + 6), hovDn ? P.hot : P.textFaint);
  if (hint && (hov || hovUp || hovDn)) ui::Hint(hint);
  return *v != before;
}

std::string signedText(long long v, const char* unit) {
  std::string t = v > 0 ? "+" + std::to_string(v) : std::to_string(v);
  if (unit && *unit) t += std::string(" ") + unit;
  return t;
}

// A strip slot: a small rounded bar with a device's name (empty: a faint bar); a click opens it.
// fill: a coloured slot (the instrument, as the reference strips colour it apart from the effects).
// The x where a slot's name starts: centred in [x, x + room] (every reference strip centres its
// slot names), or at x when it does not fit (then it is cut with an ellipsis).
float centredX(ImFont* f, float fs, const char* text, float x, float room) {
  const float tw = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, text).x;
  return tw < room ? std::round(x + (room - tw) * 0.5f) : x;
}

// D8: an empty slot's face. In Smooth a light veil over whatever is under it, so an empty slot shows the
// same on the selected strip (a step lighter) as on the others; the old fill (the slots' grey at 40 %)
// matched the selected strip's face and vanished there. Elsewhere the grey as before.

// K-450: the surface a strip's plugin icon counts on: the mixer slots.
ui::PluginIconSurface stripIconSurface() {
  return ui::PluginIconSurface::MixerSlot;
}

// K-534: how a strip slot shows its plugin's name in a pill `w` wide. A name that fits beside the hover icons
// (the bypass switch and the menu arrow: 16 + 14 px) is one line, the plugin's icon at its left as before. A
// built-in plugin's longer name takes the pill's whole width instead (no icon, no hover icons), on two lines in a
// taller pill when one is not enough: every built-in name shows in full on the Inspector's strips. Another
// vendor's name (any length) is cut with an ellipsis and shown whole in the hint.
struct PillText {
  std::vector<std::string> lines;
  bool full = false;  // the whole width: no icons
  bool cut = false;   // one line cut with an ellipsis
  float h = 17;
};
PillText pillText(const std::string& name, float w, bool builtIn) {
  App& a = app();
  const float fs = theme::kFontLabel;
  auto width = [&](const std::string& t) { return a.fontRegular->CalcTextSizeA(fs, FLT_MAX, 0.0f, t.c_str()).x; };
  PillText pt;
  if (width(name) <= w - 30 || !builtIn) {
    pt.lines.push_back(name);
    pt.cut = width(name) > w - 30;
    return pt;
  }
  pt.full = true;
  const float room = w - 4;
  if (width(name) <= room) {
    pt.lines.push_back(name);
    return pt;
  }
  // two lines, broken at the space that leaves the longer line shortest
  size_t best = std::string::npos;
  float bestW = FLT_MAX;
  for (size_t i = name.find(' '); i != std::string::npos; i = name.find(' ', i + 1)) {
    const float m = std::max(width(name.substr(0, i)), width(name.substr(i + 1)));
    if (m < bestW) bestW = m, best = i;
  }
  if (best == std::string::npos) {
    pt.lines.push_back(name);
    pt.cut = width(name) > room;
    return pt;
  }
  pt.lines = {name.substr(0, best), name.substr(best + 1)};
  pt.cut = bestW > room;
  pt.h = 2 * fs + 8;
  return pt;
}

// The pill's name, centred in the room it has (one or two lines).
void drawPillText(ImDrawList* dl, const PillText& pt, ImVec2 p, float h, float tx, float tw, ImU32 col) {
  App& a = app();
  const float fs = theme::kFontLabel, lineH = fs + 2;
  float y = std::round(p.y + (h - lineH * static_cast<float>(pt.lines.size()) + 2) * 0.5f) - 1;
  for (const std::string& l : pt.lines) {
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(centredX(a.fontRegular, fs, l.c_str(), tx, tw), y), tw, col, l.c_str());
    y += lineH;
  }
}

// The instrument slot's name: its plugin's (K-333: the patch a patch player plays).
std::string instSlotName(const Channel& ch) {
  const PluginInfo* info = findPlugin(ch.plugin.type);
  std::string name = info ? info->name : (ch.isLayer() ? i18n::tr("Layer") : i18n::tr("No instrument"));
  if (ch.plugin.type == packs::samplers::kPatchPlayerType) {
    const std::string patch = packs::samplers::parsePatchRef(ch.plugin.data).name;
    if (!patch.empty()) name = patch;
  }
  return name;
}

bool stripSlot(const char* id, const std::string& name, bool lit, bool empty, float w, const char* hint, ImU32 fill = 0, const char* pluginType = nullptr,
               float h = 17) {
  const auto& P = pal();
  // K-534: a built-in instrument's name shows whole (two lines in a taller slot when it must)
  const bool builtIn = pluginType && std::strncmp(pluginType, "gl.", 3) == 0;
  const PillText pt = pluginType && !empty ? pillText(name, w, builtIn) : PillText{{name}, false, false, 17};
  if (pt.h > h) h = pt.h;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const bool click = ImGui::InvisibleButton(id, ImVec2(w, h));
  const bool hov = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  (void)fill;
  slotFace(dl, p, ImVec2(p.x + w, p.y + h), !empty, hov);
  if (lit) dl->AddRect(p, ImVec2(p.x + w, p.y + h), P.hot, theme::radiusSm());
  // K-450: an instrument slot shows its plugin's icon at the left (in the slot's text colour, the
  // pictogram cut through to the pill), the name centred in the rest.
  float tx = p.x + 5, tw = w - 10;
  if (pt.full) {
    tx = p.x + 2, tw = w - 4;
  } else if (pluginType && !empty && w >= 48) {
    if (ui::drawPluginIcon(dl, pluginType, ImVec2(p.x + 9, p.y + h * 0.5f), 12, stripIconSurface(), 1.0f))
      tx = p.x + 17, tw = w - 20;
    else
      ui::notePluginIconFallback(pluginType, stripIconSurface());
  }
  drawPillText(dl, pt, p, h, tx, tw, empty ? P.textFaint : P.text);
  if (hint && hov) ui::Hint(pt.cut ? name + ": " + i18n::tr(hint) : std::string(hint));
  return click;
}

// K-112b: the strip's effect slots behave as the reference strips do. A click on a pill opens its
// window (again: closes it). Hovering shows a bypass switch at the left and a menu arrow at the
// right. Alt-click bypasses; a press on the bypass switch dragged across other pills sets them all
// the same. Dragging a pill moves the effect, onto another slot or strip; Alt (or Ctrl) copies.
// An empty slot offers the effect list.
struct StripSlotDrag {  // the mixer's slot payload ("GL_SLOT"), the same layout
  ObjectId track;
  int slot;
};
int gBypassPaint = -1;        // while a bypass press drags across pills: the state they all get
int gBypassPaintEnd = -1;     // the frame that press ended (its release opens nothing)

void openSlot(App& a, ObjectId track, int k) {
  if (a.fxEditor == std::make_pair(track, k)) {
    a.fxEditor = {kNoId, -1};
    return;
  }
  togglePluginWindow(a, PluginTarget{track, k});
}

void slotDrop(App& a, ObjectId track, int k) {
  if (!ImGui::BeginDragDropTarget()) return;
  if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_SLOT")) {
    const StripSlotDrag from = *static_cast<const StripSlotDrag*>(pl->Data);
    const bool copy = ImGui::GetIO().KeyAlt || ImGui::GetIO().KeyCtrl;
    if (!(from.track == track && from.slot == k) && !mixops::moveSlotTo(a.doc, from.track, from.slot, track, k, copy))
      a.notify("No room: every effect slot below that one is taken", true);
  }
  ImGui::EndDragDropTarget();
}

// The Inspector's strips (K-534): one under the other on a narrow column, kStackGap apart with a rule between;
// their tops (each one's rule, in the window's content coordinates) for the dev commands "parts strips|strip <n>".
constexpr float kStackGap = 24;
struct StripsDev {
  bool stacked = false;
  float tops[2] = {-1, -1};
  int scrollTo = -1;
  float scrollY = -1;           // dev "parts scroll <y>"
  float view[4] = {0, 0, 0, 0};  // scroll, max scroll, visible top and bottom (screen)
} gStrips;

float gPillW = 0;  // the last strip pill's width (dev: "parts pills")

void fxPill(App& a, const MixerTrack& t, int k, float w) {
  gPillW = w;
  const auto& P = pal();
  const EffectSlot& e = t.slots[static_cast<size_t>(k)];
  const PluginInfo* info = findPlugin(e.plugin.type);
  const std::string name = info ? info->name : e.plugin.type;
  const ImGuiIO& io = ImGui::GetIO();
  if (gBypassPaint >= 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) gBypassPaint = -1, gBypassPaintEnd = ImGui::GetFrameCount();
  ImGui::PushID(k);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  // K-534: a built-in effect's name shows whole (two lines in a taller pill when it must)
  const PillText pt = pillText(name, w, info && e.plugin.type.rfind("gl.", 0) == 0);
  const float h = pt.h;
  const bool click = ImGui::InvisibleButton("##fx", ImVec2(w, h));
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##slotmenu");  // R03-07: a right-click gives the slot's menu
  const bool hov = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  const bool inBypass = hov && io.MousePos.x < p.x + 15, inMenu = hov && io.MousePos.x > p.x + w - 13;
  const ParamId en = slotEnableParam(t.id, k);
  if (ImGui::IsItemActivated() && inBypass) {  // the bypass switch: and every pill the drag crosses
    gBypassPaint = e.enabled ? 0 : 1;
    a.doc.setParam(en, gBypassPaint, false);
  } else if (gBypassPaint >= 0 && hov && (e.enabled ? 1 : 0) != gBypassPaint) {
    a.doc.setParam(en, gBypassPaint, false);
  }
  if (click && gBypassPaintEnd != ImGui::GetFrameCount() && !inBypass) {
    if (io.KeyAlt) a.doc.setParam(en, e.enabled ? 0 : 1, false);
    else if (inMenu) ImGui::OpenPopup("##slotmenu");
    else openSlot(a, t.id, k);
  }
  if (gBypassPaint < 0 && ImGui::BeginDragDropSource()) {
    const StripSlotDrag sd{t.id, k};
    ImGui::SetDragDropPayload("GL_SLOT", &sd, sizeof sd);
    ui::DragPreview(ui::Icon::Mixer, (name + "  (Alt: copy)").c_str(), 0, e.plugin.type.c_str());
    ImGui::EndDragDropSource();
  }
  slotDrop(a, t.id, k);
  if (ImGui::BeginPopup("##slotmenu")) {
    if (ImGui::BeginMenu(i18n::tr("Replace"))) {
      effectPickerList(a, t.id, k, e.plugin.type);
      ImGui::EndMenu();
    }
    ImGui::Separator();
    mixerSlotMenu(a, t.id, k);
    ImGui::EndPopup();
  }
  const bool lit = a.fxEditor == std::make_pair(t.id, k) || hostedEditorOpen(PluginTarget{t.id, k});
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // K-452: Studio's mixer slot (a filled one a shade off the field; bypassed, its name and icon faint).
  slotFace(dl, p, ImVec2(p.x + w, p.y + h), true, hov);
  if (lit) dl->AddRect(p, ImVec2(p.x + w, p.y + h), P.hot, theme::radiusSm());
  // D7 (R13-07): the name has the pill's full width (a 2 px inset each side), so "Parametric EQ" reads
  // whole on a 74 px strip; the hover icons take their room only while shown (K-534: and only while the name
  // leaves them room: a long built-in name keeps the whole width, the switch and the menu stay where they are).
  float tx = p.x + 2, tw = w - 4;
  // K-450: a built-in effect's icon at the left of its pill (in the pill's text colour, the pictogram
  // cut through to the pill); the hover icons take that place while shown.
  if (!hov && info && w >= 48 && !pt.full) {
    if (ui::drawPluginIcon(dl, info->type, ImVec2(p.x + 9, p.y + h * 0.5f), 12, stripIconSurface(), e.enabled ? 1.0f : 0.4f))
      tx = p.x + 17, tw = w - 20;
    else
      ui::notePluginIconFallback(info->type, stripIconSurface());
  }
  if (hov && !pt.full) {
    const ImU32 on = P.text, dim = P.textDim;
    ui::drawIcon(dl, ui::Icon::Power, ImVec2(p.x + 8, p.y + h * 0.5f), 10, e.enabled ? (inBypass ? on : dim) : (inBypass ? P.text : P.textFaint));
    ui::drawIcon(dl, ui::Icon::ChevronDown, ImVec2(p.x + w - 7, p.y + h * 0.5f), 9, e.enabled ? (inMenu ? on : dim) : (inMenu ? P.text : P.textDim));
    tx = p.x + 16, tw = w - 30;
  }
  drawPillText(dl, pt, p, h, tx, tw, e.enabled ? P.text : P.textFaint);
  if (hov) {
    const char* what = inBypass ? (e.enabled ? i18n::N_("Bypass (drag across slots to set them all)") : i18n::N_("Turn on (drag across slots to set them all)"))
                       : inMenu ? i18n::N_("Replace, remove and the slot's options")
                                : i18n::N_("Click: open or close its window · Alt-click: bypass · drag: move (Alt: copy)");
    if (pt.cut) ui::Hint(name + ": " + i18n::tr(what));  // (another vendor's long name: whole here)
    else ui::Hint(what);
  }
  ImGui::PopID();
}

void emptyPill(App& a, const MixerTrack& t, int k, float w) {
  const auto& P = pal();
  ImGui::PushID(1000 + k);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = 17;
  if (ImGui::InvisibleButton("##fxadd", ImVec2(w, h)) && k >= 0) ImGui::OpenPopup("##fxpick");
  if (k >= 0 && ImGui::GetCurrentWindow()->ClipRect.Contains(ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax())))
    devNoteRect("fxslotempty");  // (dev: an "sdlat" target, the last free slot drawn whole)
  const bool hov = ImGui::IsItemHovered();
  slotDrop(a, t.id, k);
  effectPickerPopup(a, "##fxpick", p, ImVec2(p.x + w, p.y + h), t.id, k, "");
  ImDrawList* dl = ImGui::GetWindowDrawList();
  slotFace(dl, p, ImVec2(p.x + w, p.y + h), false, hov);
  if (hov) {
    const float fs = theme::kFontLabel;
    const char* t = k >= 0 ? i18n::tr("Add an effect") : i18n::tr("No free slot");
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(centredX(a.fontRegular, fs, t, p.x + 5, w - 10), std::round(p.y + (h - fs) * 0.5f) - 1), w - 10, P.textFaint, t);
    ui::Hint(k >= 0 ? "Click: pick an effect for this slot (or drop one here)" : "Every effect slot of this track is taken");
  }
  ImGui::PopID();
}

int firstFree(const MixerTrack& t) { return fxslots::firstFree(t, true); }  // K-525: a full track grows (up to 50)

// K-112b: the EQ area at the top of a strip: the curve of the track's first EQ effect. A click opens
// it; with none, a click puts one in the first slot when that is free (Alt-click: at the top, the
// others move down); a double-click puts one in the first free slot.
void eqThumb(App& a, const MixerTrack& t, float w) {
  const auto& P = pal();
  int eq = -1;
  for (int k = 0; k < static_cast<int>(t.slots.size()) && eq < 0; ++k)
    if (t.slots[static_cast<size_t>(k)].plugin.type == "gl.eq") eq = k;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = 24;
  const bool click = ImGui::InvisibleButton("##eqthumb", ImVec2(w, h));
  const bool hov = ImGui::IsItemHovered(), dbl = hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
  auto insertAt = [&](int k, bool top) {
    const int free = firstFree(t);
    if (free < 0) {
      a.notify("No free effect slot for an EQ", true);
      return;
    }
    a.doc.beginGroup("insert EQ");
    bool ok = a.doc.setSlotPlugin(t.id, k >= 0 ? k : free, "gl.eq");
    const int at = k >= 0 ? k : free;
    if (ok && top && at != 0) ok = mixops::moveSlotTo(a.doc, t.id, at, t.id, 0, false);
    a.doc.endGroup();
    if (ok) a.fxEditor = {t.id, top ? 0 : at};
  };
  if (eq >= 0) {
    if (click) openSlot(a, t.id, eq);
  } else if (click && ImGui::GetIO().KeyAlt) {
    insertAt(-1, true);
  } else if (click && t.slots[0].plugin.type.empty()) {
    insertAt(0, false);
  } else if (dbl) {
    insertAt(-1, false);
  }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float mid = std::round(p.y + h * 0.5f);
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), hov ? theme::mix(P.field, P.surface700, 0.5f) : P.field, 3.0f);
  const ImU32 flat = theme::withAlpha(P.line, 0.8f);
  if (eq >= 0) {
    dl->AddLine(ImVec2(p.x + 2, mid), ImVec2(p.x + w - 2, mid), flat);
    const EffectSlot& e = t.slots[static_cast<size_t>(eq)];
    // D5 (CPU): the curve (each band designed, then measured at every point) is worked out again only
    // when its EQ or the width changes, not every frame; kept as offsets from the thumbnail's corner.
    struct EqCurve {
      std::vector<float> params;
      float w = 0;
      int slot = -1;
      std::vector<ImVec2> pts;
    };
    static std::map<ObjectId, EqCurve> curves;
    EqCurve& cv = curves[t.id];
    if (cv.w != w || cv.slot != eq || cv.params != e.plugin.params) {
      cv.w = w, cv.slot = eq, cv.params = e.plugin.params;
      const double sr = 48000.0;
      EqBandFilters f[pp::kEqBands];
      for (int b = 0; b < pp::kEqBands; ++b) designEqBand(e.plugin, b, sr, f[b]);
      const int n = std::max(8, static_cast<int>(w / 3));
      cv.pts.assign(static_cast<size_t>(n), ImVec2(0, 0));
      for (int i = 0; i < n; ++i) {
        const double hz = 20.0 * std::pow(1000.0, static_cast<double>(i) / (n - 1));
        double db = 0;
        for (int b = 0; b < pp::kEqBands; ++b)
          if (f[b].count > 0) db += dsp::gainToDb(eqBandMagnitude(f[b], hz, sr));
        cv.pts[static_cast<size_t>(i)] = ImVec2(2 + (w - 4) * static_cast<float>(i) / static_cast<float>(n - 1),
                                                h * 0.5f - static_cast<float>(std::clamp(db, -18.0, 18.0) / 18.0) * (h * 0.5f - 2));
      }
    }
    ImVec2 pts[512];
    const int n = std::min(512, static_cast<int>(cv.pts.size()));
    const float top = mid - h * 0.5f;
    for (int i = 0; i < n; ++i) pts[i] = ImVec2(p.x + cv.pts[static_cast<size_t>(i)].x, top + cv.pts[static_cast<size_t>(i)].y);
    dl->AddPolyline(pts, n, e.enabled ? theme::rgb(theme::role::kGraph) : P.textFaint, 0, 1.5f);
    if (hov) ui::Hint("The track's EQ: click to open it");
  } else {
    const float fs = theme::kFontLabel;
    const char* l = i18n::tr("EQ");
    const float tw = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, l).x;
    const float lx = std::round(p.x + (w - tw) * 0.5f);
    dl->AddLine(ImVec2(p.x + 2, mid), ImVec2(lx - 5, mid), flat);  // the flat curve, open around its word
    dl->AddLine(ImVec2(lx + tw + 5, mid), ImVec2(p.x + w - 2, mid), flat);
    dl->AddText(a.fontRegular, fs, ImVec2(lx, std::round(mid - fs * 0.5f) - 1), P.textFaint, l);
    if (hov) ui::Hint("No EQ yet: click to put one in the first slot (Alt-click: at the top; double-click: the first free slot)");
  }
}

// One channel strip, top to bottom as the inspector's strips read: the EQ area, the instrument slot
// (a channel's strip), its effects and an empty slot, sends and output, the pan knob, the level, the
// fader with its meter, mute and solo, and the name plate in the track's colour.
// The rows of a strip (screen y), for the mixer's legend column.
// K-112b (checkpoint 26): the mixer's fader keeps at least this height before the level, pan and a 32 px
// fader give way; the optional rows (icon, setting, EQ, sends) and spare effect rows step out first, so the
// fader stays the strip's main control, as in 134 and 043 (it was 48, about 55 px at 1440x900).
constexpr float kMixFaderMin = 88.0f;
constexpr float kMarkGap = theme::kFontLabel + 4;  // the least room between two fader marks

// D4 (R10-04): one set of fader marks for the strips and the legend. The marks are taken by rank (0 dB
// first, then the top and bottom, then the round steps between) and a mark too close to one already
// taken is left out, so 0 always shows and the strips and the legend show the same marks.
// Returns how many, in `db` and `ys` from the top down.
int faderMarks(const ParamDesc& d, ImVec2 pos, ImVec2 size, float minGap, int* db, float* ys, int cap) {
  static constexpr int kRank[] = {0, 6, -60, -20, -10, -40, -6, -30, 3, -3, -15};
  // D5 (CPU): every strip asks for the same marks (one row, one height): the last answer is kept.
  static struct {
    float y = -1, h = -1, gap = -1;
    double max = 0;
    int cap = -1, n = 0;
    int db[16];
    float ys[16];
  } memo;
  if (memo.y == pos.y && memo.h == size.y && memo.gap == minGap && memo.max == d.max && memo.cap == cap && cap <= 16) {
    for (int k = 0; k < memo.n; ++k) db[k] = memo.db[k], ys[k] = memo.ys[k];
    return memo.n;
  }
  int n = 0;
  for (int v : kRank) {
    if (n >= cap) break;
    if (dsp::faderValueForDb(v, 0.8) > d.max + 1e-9) continue;
    const float y = std::round(ui::FaderCapY(pos, size, ui::FaderNormForDb(d, v, 0.8)));
    bool room = true;
    for (int k = 0; k < n && room; ++k) room = std::fabs(ys[k] - y) >= minGap;
    if (!room) continue;
    db[n] = v, ys[n] = y, ++n;
  }
  for (int i = 1; i < n; ++i)  // top down
    for (int j = i; j > 0 && ys[j] < ys[j - 1]; --j) std::swap(ys[j], ys[j - 1]), std::swap(db[j], db[j - 1]);
  if (cap <= 16) {
    memo.y = pos.y, memo.h = size.y, memo.gap = minGap, memo.max = d.max, memo.cap = cap, memo.n = n;
    for (int k = 0; k < n; ++k) memo.db[k] = db[k], memo.ys[k] = ys[k];
  }
  return n;
}
enum StripRow { RowSetting, RowEq, RowInst, RowFx, RowSends, RowOut, RowGroup, RowAuto, RowPan, RowLevel, RowFader, RowMuteSolo, RowName, RowCount };
// K-112b (checkpoint 20): rows the Tracks layout's mixer leaves out when its pane is short, so the
// strips fit without scrolling (dropped in this order: the icon, the settings slot, the EQ thumbnail,
// the sends slot).
// Checkpoint 22: on the smallest panes (150 % at 1440x900) the level readouts, then the pan knob go
// too, and the fader may shorten to 32 px; the effect rows are capped first (see logicMixer).
enum StripHide { HideIcon = 1, HideSetting = 2, HideEq = 4, HideSends = 8, HideLevel = 16, HidePan = 32, HideShort = 64, HideMid = 128, HideGroupAuto = 256,
                 HideSendAdd = 512, IconSmall = 1024, PanSmall = 2048,
                 IconInline = 4096 };  // D6 (900 px pane): the icon beside the pan knob, on its row  // D5 (R11-08): the compact rows of a short pane  // HideMid: the fader down to 48 px (checkpoint 26)

void strip(App& a, const MixerTrack& t, const Channel* ch, ImVec2 p, ImVec2 size, int fxRows = -1, float* rowY = nullptr, int hide = 0, int padRows = 0) {
  const Song& s = a.doc.song();
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const size_t index = static_cast<size_t>(std::max(0, s.mixerIndex(t.id)));
  const float w = size.x - 6;
  ImGui::PushID(static_cast<int>(t.id));
  ImGui::SetCursorScreenPos(p);
  ImGui::BeginGroup();
  // K-112b (second pass): the slots stack at a 2 px gap, a 19 px pitch for the 17 px pills, as the
  // references' mixer and inspector strips do (134, 046, 216); the fader gets the height saved.
  // The cursor steps back instead of a pushed spacing, so the slots' menus keep their own.
  auto gap = [] { ImGui::SetCursorPosY(ImGui::GetCursorPosY() - std::max(0.0f, ImGui::GetStyle().ItemSpacing.y - 2.0f)); };
  auto mark = [&](int row) {
    if (rowY) rowY[row] = ImGui::GetCursorScreenPos().y;
  };
  if (!(hide & HideSetting)) {
    mark(RowSetting);  // the track's settings: its menu (the effect chain: copy, paste, save; options)
    if (stripSlot("##setting", i18n::tr("Setting"), false, true, w, "The track's settings: its effect chain (copy, paste, save) and options"))
      ImGui::OpenPopup("##stripset");
    gap();
  }
  if (devMenuTake("strip")) ImGui::OpenPopup("##stripset");  // dev: "menu open strip"
  if (ImGui::BeginPopup("##stripset")) {
    if (const int mi = a.doc.song().mixerIndex(t.id); mi >= 0) mixerTrackMenu(a, static_cast<size_t>(mi));
    ImGui::EndPopup();
  }
  if (!(hide & HideEq)) {
    mark(RowEq);
    eqThumb(a, t, w);
    gap();
  }
  mark(RowInst);
  if (ch) {
    const PluginInfo* info = findPlugin(ch->plugin.type);
    const std::string name = instSlotName(*ch);
    if (stripSlot("##inst", name, a.settingsChannel == ch->id, !info && !ch->isLayer(), w, "The channel's instrument: click to open it", theme::rgb(kSlotGreen),
                  ch->plugin.type.c_str()))
      a.settingsChannel = ch->id;
    gap();
  } else if (fxRows >= 0 || padRows > 0) {
    ImGui::Dummy(ImVec2(w, 17));
    gap();
  }
  mark(RowFx);
  int shown = 0;
  int fxCount = 0;
  for (const EffectSlot& e : t.slots) fxCount += e.plugin.type.empty() ? 0 : 1;
  // Checkpoint 28: a single effect row shows a lone effect itself (no free slot under it).
  const bool lone = fxRows == 1 && fxCount == 1;
  // D9 (R14-11): effects that fill every row show whole, with no free slot under them (it was the last
  // effect folded into a "+1": the same row, less said). The other strips keep their free slot.
  const bool full = fxRows > 1 && fxCount == fxRows;
  const int fxMax = fxRows >= 0 ? (lone || full ? fxRows : fxRows - 1) : 6;
  // K-112b (checkpoint 22): when the mixer caps its effect rows, the last row says how many more there
  // are (a click shows them in the detailed mixer) instead of leaving them out unseen.
  const bool more = fxRows >= 0 && fxCount > fxMax;
  // D6 (R12-09): with a count row, every row above it holds an effect (no free slot is shown then).
  for (int k = 0; k < static_cast<int>(t.slots.size()) && shown < (more ? fxRows - 1 : fxMax); ++k) {
    if (t.slots[static_cast<size_t>(k)].plugin.type.empty()) continue;
    fxPill(a, t, k, w);
    gap();
    ++shown;
  }
  if (more) {
    const std::string label = "+" + std::to_string(fxCount - shown);
    if (stripSlot("##morefx", label, false, false, w, "More effects: click to show them all in the detailed mixer")) {
      a.selMixer = t.id;
    }
  } else if (!lone && !full) {
    emptyPill(a, t, firstFree(t), w);
  }
  if (!lone && !full) {
    gap();
  }
  // The count row stands where the free slot would: both take the row after the effects shown.
  for (int k = shown + 1; k < (fxRows >= 0 ? fxRows : padRows); ++k) {
    ImGui::Dummy(ImVec2(w, 17));
    gap();
  }
  {
    if (!(hide & HideSends)) {
      mark(RowSends);
      std::string sends = t.sends.empty() ? std::string(i18n::tr("Sends")) : std::string(i18n::tr("Sends")) + " " + std::to_string(t.sends.size());
      if (stripSlot("##sends", sends, false, t.sends.empty(), w, "The track's sends: shows it in the mixer")) {
        a.selMixer = t.id;
        a.showMixer = true;
      }
      gap();
    }
    mark(RowOut);
    const MixerTrack* out = nullptr;
    for (const Send& sd : t.sends)
      if (!sd.sidechain && !out) out = s.mixerTrack(sd.to);
    const std::string outName = index == 0 ? std::string(i18n::tr("Device")) : out ? busName(s, static_cast<size_t>(std::max(0, s.mixerIndex(out->id)))) : std::string(i18n::tr("Master"));
    if (stripSlot("##out", outName, false, false, w, "Where the track goes: shows it in the mixer")) {
      a.selMixer = t.id;
      a.showMixer = true;
    }
  }
  ImGui::EndGroup();
  const float topH = ImGui::GetItemRectSize().y + 6;
  // Pan, level, fader and meter, mute and solo, name.
  const bool mixStrip = fxRows >= 0;  // K-112b: the mixer (strips in columns)
  const float knobR = 11.0f, plateH = 18, msH = 18.0f, dbH = 16;
  // D8: every control centres on the slots' own column (p.x .. p.x + w); the centre was the strip's
  // box, 3 px right of the slots (the pan knob, the icon, the fader and meter sat off their axis).
  const float cx = std::round(p.x + w * 0.5f);
  float y = p.y + topH;
  // D6: in the shortest panes (900 px window) the icon sits left of the pan knob, on the pan's row, so
  // the fader keeps those 22 px.
  const bool inlineIcon = fxRows >= 0 && (hide & IconInline) && !(hide & HideIcon) && !(hide & HidePan);
  const float panX = inlineIcon ? cx + 9 : cx;
  if (fxRows >= 0 && !(hide & HideIcon)) {  // the mixer: the track's icon above its pan knob
    const int ic = t.icon > 0 ? t.icon : ch && ch->icon > 0 ? ch->icon : trackicons::guess(t.name, ch ? "Synth" : "Bus");
    // In the track's colour (dimmed toward the text colour so a dark colour still reads).
    const bool small = hide & IconSmall;  // D5 (R11-08)
    if (ic > 0)
      trackicons::draw(ImGui::GetWindowDrawList(), ic, inlineIcon ? ImVec2(cx - 17, std::round(y + knobR)) : ImVec2(cx, std::round(y + (small ? 10 : 13))),
                       inlineIcon ? 16 : small ? 18 : 24, theme::mix(theme::content(t.color), pal().text, 0.25f));
    if (!inlineIcon) y += small ? 22 : 30;
  }
  if (!(hide & HidePan)) {
    if (rowY) rowY[RowPan] = y;
    ImGui::SetCursorScreenPos(ImVec2(panX - knobR, y));
    ui::SetNextKnobKind(ui::KnobKind::Flat, mixknob::kPanGlyph);  // K-626: as the Mixer's strips
    ui::ParamKnob("##pan", mixerParam(t.id, MixerParam::Pan), knobR, nullptr, true);
    y += knobR * 2 + 4;
  }
  if (rowY && !(hide & HideLevel)) rowY[RowLevel] = y;
  // Two value boxes: the level set by the fader, and the loudest peak since it was reset (a click).
  const float fs = theme::kFontLabel;
  const mixmeters::Reading r = mixmeters::get(a, t.id);
  if (!(hide & HideLevel)) {
    static std::map<ObjectId, float> held;  // the peak hold per track, this run
    float& hp = held[t.id];
    hp = std::max(hp, std::max(r.peakL, r.peakR));
    // D8: the two boxes span the slots' width exactly (they sat 2 px in on the left, 1 px on the right), 4 px apart
    const float bw = std::floor((w - 4) * 0.5f), bh = dbH;
    const ImVec2 b0(p.x, y), b1(p.x + w - bw, y);
    // R04-03: the fader in dB by the mixer's own law (the lane and the engine read it so).
    double shownVol = t.volume;  // R07-08: in Read, the curve's value, as the fader shows it
    if (double lv = 0; ui::shownParamValue(mixerParam(t.id, MixerParam::Volume), lv)) shownVol = lv;
    const std::string db = dbText(static_cast<float>(dsp::faderGain(shownVol, 0.8))), pk = hp > 0.00001f ? dbText(hp) : std::string("-inf");
    ImFont* nf = a.fontMono;
    for (int k = 0; k < 2; ++k) {
      const ImVec2 q = k == 0 ? b0 : b1;
      dl->AddRectFilled(q, ImVec2(q.x + bw, q.y + bh), P.field, 3.0f);
      const std::string& v = k == 0 ? db : pk;
      const ImU32 col = k == 1 && hp >= 1.0f ? P.danger : k == 1 ? theme::readableOn(theme::rgb(theme::role::kPlay), P.field) : P.text;
      const float tw = nf->CalcTextSizeA(fs, 1e9f, 0, v.c_str()).x;
      dl->AddText(nf, fs, ImVec2(std::round(q.x + (bw - tw) * 0.5f), std::round(q.y + (bh - fs) * 0.5f) - 1), col, v.c_str());
    }
    ImGui::SetCursorScreenPos(b1);
    if (ImGui::InvisibleButton("##peak", ImVec2(bw, bh))) hp = 0;
    if (ImGui::IsItemHovered()) ui::Hint("The loudest peak since it was reset: click to reset");
    y += dbH + 6;
  }
  if (rowY) rowY[RowFader] = y;
  const float fh = std::max(mixStrip ? (hide & HideShort ? 32.0f : hide & HideMid ? 48.0f : kMixFaderMin) : 40.0f, p.y + size.y - y - msH - plateH - 8);
  // K-112b (checkpoint 24): the mixer's strips carry their own dB scale between the fader and the
  // meter, as every reference strip does (110, 134, 216, 043); it needs a fader of some height.
  const float faderW = 20, meterW = 12;
  const bool scaleCol = mixStrip && fh >= 64 && size.x >= 64.0f;
  const float scaleW = scaleCol ? 16.0f : 0.0f, fg = scaleCol ? 3.0f : 5.0f;
  const float x0 = std::round(cx - (faderW + fg * (scaleCol ? 2 : 1) + scaleW + meterW) * 0.5f);
  const ParamId volPid = mixerParam(t.id, MixerParam::Volume);
  // The fader's ruler ticks on the same marks as the scale's labels (checkpoint 25).
  // R09-03: one law for the cap and the scale (the fader's dB, unity 0.8), marks from +6 to -60 as the
  // reference's fader scale; a mark above the fader's top is left out.
  // D4: the ruler ticks on the labelled marks only (faderMarks), so every tick has its number.
  float tickN[12];
  int tickCount = 0;
  if (scaleCol)
    if (const auto d = describeParam(s, volPid)) {
      int mdb[12];
      float mys[12];
      tickCount = faderMarks(*d, ImVec2(x0, y), ImVec2(faderW, fh), kMarkGap, mdb, mys, 12);
      for (int k = 0; k < tickCount; ++k) tickN[k] = ui::FaderNormForDb(*d, mdb[k], 0.8);
    }
  ImGui::SetCursorScreenPos(ImVec2(x0, y));
  ui::setFaderTicks(tickN, tickCount);
  ui::ParamFader("##f", volPid, ImVec2(faderW, fh));
  ui::setFaderTicks(nullptr, 0);
  const float meterX = x0 + faderW + fg + (scaleCol ? scaleW + fg : 0.0f);
  if (scaleCol) {
    if (const auto d = describeParam(s, volPid)) {
      const float sfs = theme::kFontLabel - 2, sx1 = x0 + faderW + fg + scaleW;
      // R09-03: each mark on the cap's own row for that level (the same law and geometry the fader draws
      // with). D4 (R10-04): taken by rank, so 0 always shows, and the same marks as the legend's.
      int mdb[12];
      float mys[12];
      const int mn = faderMarks(*d, ImVec2(x0, y), ImVec2(faderW, fh), kMarkGap, mdb, mys, 12);
      for (int mk = 0; mk < mn; ++mk) {
        const int db = mdb[mk];
        const float yy = mys[mk];
        char tx[8];
        std::snprintf(tx, sizeof tx, db > 0 ? "+%d" : "%d", db);  // R09-03: signed, as the reference's fader scale
        ImFont* const sf = a.fontMono;
        const float tw = sf->CalcTextSizeA(sfs, 1e9f, 0, tx).x;
        dl->AddText(sf, sfs, ImVec2(std::round(sx1 - tw), std::round(yy - sfs * 0.5f) - 1), P.textDim, tx);
      }
    }
  }
  ImGui::SetCursorScreenPos(ImVec2(meterX, y));
  ui::Meter(ImGui::GetID("m"), r.peakL, r.peakR, ImVec2(meterW, fh), true, ui::meterName(mixerTrackName(s, static_cast<size_t>(std::max(0, s.mixerIndex(t.id))))));
  y += fh + 4;
  if (rowY) rowY[RowMuteSolo] = y;
  {  // mute and solo (the master has no solo)
    // K-112b (close-range pass): in the mixer the two fill the strip's width, 4 px apart, as 043 and
    // 134 have them (the master's one takes the left half).
    const float bw = mixStrip ? std::floor((w - 4) * 0.5f) : 22.0f, bh = msH;  // D8: the slots' width
    auto btn = [&](const char* bid, const char* label, bool on, ImU32 lit, float bx) {
      ImGui::SetCursorScreenPos(ImVec2(bx, y));
      const bool c = ImGui::InvisibleButton(bid, ImVec2(bw, bh));
      const bool hv = ImGui::IsItemHovered();
      // K-452: Studio's strip toggle (the mixer's M / S), in every layout: the dark face with its outline at
      // rest, filled with its colour while on (Smooth's raised buttons and Clips' flat ones are gone).
      const ImVec2 ts = a.fontBold->CalcTextSizeA(fs, 1e9f, 0, label);
      dl->AddRectFilled(ImVec2(bx, y), ImVec2(bx + bw, y + bh), on ? lit : hv ? P.surface600 : P.surface900, theme::radiusSm());
      if (!on) dl->AddRect(ImVec2(bx, y), ImVec2(bx + bw, y + bh), P.line, theme::radiusSm());
      dl->AddText(a.fontBold, fs, ImVec2(std::round(bx + (bw - ts.x) * 0.5f), std::round(y + (bh - ts.y) * 0.5f)),
                  on ? theme::contrastText(lit) : hv ? P.text : P.textDim, label);
      return c;
    };
    const bool twoBtn = index > 0;
    const float bx = mixStrip ? p.x : twoBtn ? std::round(cx - bw - 2) : std::round(cx - bw * 0.5f);
    // (Smooth's hot is its blue, as the reference's lit mute and the track headers')
    // D8: the click mutes again (a comment from D5 had swallowed the call, so M did nothing in Smooth's strips)
    if (btn("##m", "M", t.muted, theme::rgb(theme::role::kMute), bx)) {  // K-452: the mute role (solo is lit, as Studio's)
      a.doc.setParam(mixerParam(t.id, MixerParam::Mute), t.muted ? 0 : 1, false);
    }
    if (ImGui::IsItemHovered()) ui::Hint(t.muted ? "Track is muted: click to unmute" : "Track is on: click to mute");
    if (twoBtn) {
      if (btn("##s", "S", t.solo, P.hot, mixStrip ? p.x + w - bw : bx + bw + 4))  // mixer: on the slots' right edge (D8); K-452: lit as Studio's solo
        mixops::toggleSolo(a.doc, t.id);  // K-238: a linked group solos together
      if (ImGui::IsItemHovered()) ui::Hint("Plays only this track and the tracks routed to and from it");
    }
    y += bh + 4;
  }
  const std::string name = index == 0 ? std::string(i18n::tr("Master")) : mixerTrackName(s, index);
  if (rowY) rowY[RowName] = y;
  // K-112b (close-range pass): in the mixer the name bar spans the strip's column edge to edge and
  // runs down to its foot, square, as 043, 134 and 133 draw it (it was an inset plate with corners).
  // The column is the strip's area plus the mixer's 4 px margin left, 2 px right and 2 px below.
  const ImVec2 n0(mixStrip ? p.x - 4 : p.x, y), n1(mixStrip ? p.x + w + 4 : p.x + w, y + plateH + (mixStrip ? 2.0f : 0.0f));  // D8: on the slots' column
  const ImU32 plate = theme::mix(P.surface700, theme::content(t.color), 0.85f);  // the track colour, near full (as every reference mixer)
  dl->AddRectFilled(n0, n1, plate, mixStrip ? 0.0f : 3.0f);
  // D9 (R14-11): a right-click on the name gives the track's settings menu (the Setting row's), which a
  // tall mixer may fold away for its fader
  if (mixStrip && ImGui::IsMouseHoveringRect(n0, n1) && ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    ImGui::OpenPopup("##stripset");
  }
  const float nw = std::min(a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, name.c_str()).x, n1.x - n0.x - 8);
  const float nameY = mixStrip ? std::round(n0.y + (n1.y - n0.y - fs) * 0.5f) - 1 : std::round(n0.y + (plateH - fs) * 0.5f) - 1;
  theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(std::round((n0.x + n1.x - nw) * 0.5f), nameY), n1.x - n0.x - 8,
                      theme::contrastText(plate), name.c_str());
  ImGui::PopID();
}

bool gRegionOpen = false;
void inspectorBody(App& a) {
  const Song& s = a.doc.song();
  // The region: the first selected clip (in song order); edits apply to every selected one.
  const Clip* clip = nullptr;
  std::vector<ObjectId> selIds;
  for (const Clip& c : s.playlist)
    if (a.playlist.selected.count(c.id)) {
      if (!clip) clip = &c;
      selIds.push_back(c.id);
    }
  int track = clip ? clip->track : (!a.playlist.trackSel.empty() ? *a.playlist.trackSel.begin() : -1);
  if (track >= static_cast<int>(s.tracks.size())) track = -1;
  const int nSel = static_cast<int>(selIds.size());
  // Every selected region at once, one undo step (a drag on a value folds into one by its key).
  auto editSel = [&](const char* label, const std::function<void(Clip&)>& fn, uint64_t mergeKey = 0) {
    a.doc.editClips(label, [&selIds, &fn](std::vector<Clip>& cs) {
      for (Clip& k : cs)
        if (std::find(selIds.begin(), selIds.end(), k.id) != selIds.end()) fn(k);
    }, mergeKey);
  };
  bool& regionOpen = gRegionOpen;
  static bool trackOpen = false;  // both cards start folded: the strips below take the column
  // ---- Region card ----
  if (clip) {
    char many[96];
    std::snprintf(many, sizeof many, i18n::tr("Clips: %d selected"), nSel);  // count-ok: more than one
    const std::string head = nSel > 1 ? std::string(many) : std::string(i18n::tr("Clip")) + ": " + clipTitle(s, *clip);
    if (cardFold("##rfold", head, &regionOpen)) {
      if (cardRow("##rmute", "Mute", clip->muted ? i18n::tr("on") : i18n::tr("off"), "Click: mute or unmute the clip", true)) {
        const bool to = !clip->muted;
        editSel(to ? "mute clip" : "unmute clip", [to](Clip& k) { k.muted = to; });
      }
      if (cardRow("##rloop", "Loop", clip->loop ? i18n::tr("on") : i18n::tr("off"), "Click: the clip repeats its content past its end, or plays it once", true)) {
        // PL-1118: the regions loop on to the next region, as the reference's Loop (it only set the
        // flag: nothing repeated, and an audio region's loop window was left unset).
        const bool to = !clip->loop;
        const std::set<ObjectId> lsel(selIds.begin(), selIds.end());
        a.doc.editSong(to ? "loop clip" : "stop looping clip", [&](Song& x) { loopClipsToNext(x, lsel, to); });
      }
      if (clip->kind == ClipKind::Pattern) {
        // Playback settings: the pattern stays as written, the region plays it changed.
        const Tick q = std::max<Tick>(1, s.ppq);
        struct QChoice {
          const char* name;
          Tick ticks;
        };
        const QChoice qs[] = {{i18n::N_("off"), 0},          {"1/4", q},           {"1/8", q / 2},  {"1/16", q / 4},
                              {"1/32", q / 8},               {"1/8 T", q / 3},     {"1/16 T", q / 6}};
        std::string qName = clip->playQuantize ? std::to_string(clip->playQuantize) + " t" : std::string(i18n::tr("off"));  // count-ok: "t", the tick unit
        for (const QChoice& c : qs)
          if (c.ticks == clip->playQuantize) qName = i18n::tr(c.name);
        if (cardRow("##rquant", "Quantize", qName, "Click: snap the clip's notes to a grid as it plays (the pattern stays as written)", true))
          ImGui::OpenPopup("##rquantmenu");
        if (ImGui::BeginPopup("##rquantmenu")) {
          for (const QChoice& c : qs)
            if (ImGui::MenuItem(i18n::tr(c.name), nullptr, c.ticks == clip->playQuantize)) {
              const Tick to = c.ticks;
              editSel("clip playback quantise", [to](Clip& k) { k.playQuantize = to; });
            }
          ImGui::EndPopup();
        }
        int tr = clip->playTranspose;
        if (cardStepper("##rtrans", "Transpose", &tr, -48, 48, 0, signedText(tr, "st"), "Plays the clip's notes higher or lower, in semitones (double-click: 0)"))
          editSel("clip transpose", [tr](Clip& k) { k.playTranspose = tr; }, 0x112B0301);
        int vel = clip->playVelocity;
        if (cardStepper("##rvel", "Velocity", &vel, -127, 127, 0, signedText(vel, ""), "Plays the clip's notes louder or softer (double-click: 0)"))
          editSel("clip velocity", [vel](Clip& k) { k.playVelocity = vel; }, 0x112B0302);
        int del = static_cast<int>(clip->playDelay);
        if (cardStepper("##rdelay", "Delay", &del, -static_cast<int>(q) * 4, static_cast<int>(q) * 4, 0, signedText(del, "t"),
                        "Plays the clip earlier or later, in ticks (double-click: 0)"))
          editSel("clip delay", [del](Clip& k) { k.playDelay = del; }, 0x112B0303);
      }
      cardRow("##rstart", "Position", tickText(a, clip->start), nullptr);
      char len[32];
      const Tick clen = clip->length > 0 ? clip->length : (clip->kind == ClipKind::Pattern && s.pattern(clip->pattern) ? s.patternLength(*s.pattern(clip->pattern)) : 0);
      std::snprintf(len, sizeof len, "%.2f", static_cast<double>(clen) / static_cast<double>(std::max<Tick>(1, s.barTicks())));
      cardRow("##rlen", "Length (bars)", len, nullptr);
      if (clip->kind == ClipKind::Audio) {
        // Gain in whole dB, the pitch as semitones and cents (the region's own, added to its channel's).
        int gdb = clip->gain > 0.00001f ? static_cast<int>(std::lround(20.0 * std::log10(static_cast<double>(clip->gain)))) : -60;
        if (cardStepper("##rgain", "Gain", &gdb, -60, 24, 0, dbText(clip->gain), "The clip's level, in dB (double-click: 0 dB)")) {
          const float g = gdb <= -60 ? 0.0f : static_cast<float>(std::pow(10.0, gdb / 20.0));
          editSel("clip gain", [g](Clip& k) { k.gain = g; }, 0x112B0304);
        }
        const int cents = static_cast<int>(std::lround(clip->pitch));
        int semis = cents / 100, fine = cents % 100;
        if (cardStepper("##rpitch", "Transpose", &semis, -24, 24, 0, signedText(semis, "st"), "Plays the clip higher or lower, in semitones (double-click: 0)")) {
          const float to = static_cast<float>(semis * 100 + fine);
          editSel("clip pitch", [to](Clip& k) { k.pitch = to; }, 0x112B0305);
        }
        if (cardStepper("##rfine", "Fine tune", &fine, -99, 99, 0, signedText(fine, "ct"), "Fine tuning, in cents (double-click: 0)")) {
          const float to = static_cast<float>(semis * 100 + fine);
          editSel("clip pitch", [to](Clip& k) { k.pitch = to; }, 0x112B0305);
        }
        // R01-13: the fades, as the reference's Region inspector lists them (062): each edge's length
        // and type. Stored on the clip as every layout stores them (Clip::fadeIn / fadeOut, seconds,
        // set by hand; the shape smooth or straight), so the other layouts show the same fades.
        auto msText = [](int ms) { return ms <= 0 ? std::string(i18n::tr("off")) : std::to_string(ms) + " ms"; };
        int fin = static_cast<int>(std::lround(clip->fadeIn * 1000.0)), fout = static_cast<int>(std::lround(clip->fadeOut * 1000.0));
        if (cardStepper("##rfadein", "Fade in", &fin, 0, 20000, 0, msText(fin), "The fade in's length, in milliseconds (double-click: off)")) {
          const double to = std::max(0, fin) / 1000.0;
          editSel("fade in", [to](Clip& k) { k.fadeIn = to, k.fadeInManual = true; }, 0x112B0306);
        }
        const char* shapes[2] = {C_("curve shape", "Smooth"), i18n::N_("Straight")};
        if (cardRow("##rfadeinty", "Fade in type", i18n::tr(shapes[clip->fadeInShape ? 1 : 0]), "Click: a smooth or a straight fade in", true)) {
          const uint8_t to = clip->fadeInShape ? 0 : 1;
          editSel("fade in type", [to](Clip& k) { k.fadeInShape = to; });
        }
        if (cardStepper("##rfadeout", "Fade out", &fout, 0, 20000, 0, msText(fout), "The fade out's length, in milliseconds (double-click: off)")) {
          const double to = std::max(0, fout) / 1000.0;
          editSel("fade out", [to](Clip& k) { k.fadeOut = to, k.fadeOutManual = true; }, 0x112B0307);
        }
        if (cardRow("##rfadeoutty", "Fade out type", i18n::tr(shapes[clip->fadeOutShape ? 1 : 0]), "Click: a smooth or a straight fade out", true)) {
          const uint8_t to = clip->fadeOutShape ? 0 : 1;
          editSel("fade out type", [to](Clip& k) { k.fadeOutShape = to; });
        }
      }
    }
    ImGui::Dummy(ImVec2(0, 4));
  }
  // ---- Track card ----
  const Channel* ch = nullptr;
  const MixerTrack* mt = nullptr;
  if (track >= 0) {
    ch = trackmodes::linkedChannel(s, track);
    mt = trackmodes::linkedMixer(s, track);
    const bool linked = ch || mt;
    if (!linked && clip) {  // a free track: the region's sound
      if (clip->kind == ClipKind::Audio) ch = s.channel(clip->source);
      else if (clip->kind == ClipKind::Pattern)
        if (const Pattern* pat = s.pattern(clip->pattern)) {
          std::vector<const Channel*> chans;
          for (const Channel& c : s.channels)
            if (pat->notes.count(c.id) || pat->steps.count(c.id)) chans.push_back(&c);
          static ObjectId chosen = kNoId;
          for (const Channel* c : chans)
            if (c->id == chosen) ch = c;
          if (!ch && !chans.empty()) ch = chans.front();
          if (chans.size() > 1) {
            if (ui::BeginCombo("##rchan", ch ? ch->name.c_str() : "", ImGui::GetContentRegionAvail().x)) {
              for (const Channel* c : chans)
                if (ImGui::Selectable(c->name.c_str(), c == ch)) chosen = c->id;
              ImGui::EndCombo();
            }
            ui::Hint("The clip plays several channels: pick the one whose strip shows here");
          }
        }
    }
    if (cardFold("##tfold", std::string(i18n::tr("Track")) + ": " + playlistTrackName(s, static_cast<size_t>(track)), &trackOpen)) {
      const TrackMode mode = trackmodes::modeOf(s, track);
      cardRow("##tkind", "Kind", mode == TrackMode::Instrument ? i18n::tr("Instrument") : mode == TrackMode::Audio ? i18n::tr("Audio") : i18n::tr("Free"),
              linked ? nullptr : "A free track holds any clip; drag an instrument or a sound onto it to link it");
      if (ch && cardRow("##tchan", "Channel", ch->name, "Click: show the channel", true)) a.selectChannel(ch->id);
      if (cardRow("##tlock", "Locked", s.tracks[static_cast<size_t>(track)].locked ? i18n::tr("on") : i18n::tr("off"), "Click: lock or unlock the track's clips", true)) {
        const bool to = !s.tracks[static_cast<size_t>(track)].locked;
        a.doc.editPlaylistTrack(track, "lock playlist track", [to](PlaylistTrack& t) { t.locked = to; });
      }
    }
    ImGui::Dummy(ImVec2(0, 4));
  } else if (const Channel* c = s.channel(a.selChannel)) {
    cardFold("##cfold", std::string(i18n::tr("Channel")) + ": " + c->name, &trackOpen);
    ch = c;
  }
  if (ch && !mt) mt = s.mixerTrack(ch->mixerTrack);
  if (!mt && ch && !s.mixer.empty()) mt = &s.mixer[0];  // routed to the master
  if (!clip && track < 0 && !ch && !mt) {
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    ui::EmptyState(ImGui::GetWindowDrawList(), p0, ImVec2(p0.x + av.x, p0.y + std::max(av.y, 90.0f)), "Nothing selected",
                   "Select a clip, a track or a channel: its settings show here");
    ImGui::Dummy(ImVec2(av.x, std::max(av.y, 90.0f)));
    return;
  }
  // ---- the two strips: the sound's mixer track and where it goes ----
  // Right under the cards, down to the column's foot (the fader takes what is left); a short
  // column scrolls rather than squeezing them.
  if (mt) {
    const ImVec2 av = ImGui::GetContentRegionAvail();
    // K-112b (checkpoint 24): the strips end 2 px above the column's foot; ending on it (and a 1 px
    // item after) overflowed the column by a pixel, so a full-height scrollbar showed beside them.
    const float sh = std::max(av.y - 8, 330.0f);
    {
      const MixerTrack* dest = nullptr;
      if (s.mixerIndex(mt->id) != 0) {
        for (const Send& sd : mt->sends)
          if (!sd.sidechain && !dest) dest = s.mixerTrack(sd.to);
        if (!dest && !s.mixer.empty()) dest = &s.mixer[0];
      }
      const ImVec2 base = ImGui::GetCursorScreenPos();
      const float y = base.y + 6;
      // D8: the pair spans the column exactly, from the cards' left edge to their right edge, 8 px apart
      // (the right strip ended 3 px short of the cards above it). A strip's slots are its size less 6.
      const Channel* own = ch && s.mixerIndex(mt->id) != 0 ? ch : nullptr;
      // K-534: side by side while every built-in plugin's name on them shows whole in a half-width pill; on a
      // narrower column one under the other, each the column's width (the column scrolls).
      // (measured advance-only: the check bakes no glyphs into the font atlas ahead of the strips, which draw
      // pixel for pixel as before)
      auto namesFit = [&](const MixerTrack& t, const Channel* c, float w) {
        if (c && c->plugin.type.rfind("gl.", 0) == 0 && findPlugin(c->plugin.type) && pillText(instSlotName(*c), w, true).cut) return false;
        for (const EffectSlot& e : t.slots) {
          const PluginInfo* in = e.plugin.type.empty() ? nullptr : findPlugin(e.plugin.type);
          if (in && e.plugin.type.rfind("gl.", 0) == 0 && pillText(in->name, w, true).cut) return false;
        }
        return true;
      };
      const float half = std::floor((av.x - 8) * 0.5f);
      ImFontBaked* baked = a.fontRegular->GetFontBaked(theme::kFontLabel);
      const bool noRender = baked->LoadNoRenderOnLayout;
      baked->LoadNoRenderOnLayout = true;
      const bool stacked = !namesFit(*mt, own, half) || (dest && !namesFit(*dest, nullptr, half));
      baked->LoadNoRenderOnLayout = noRender;
      const float cw = stacked ? av.x : half, sw = cw + 6;
      ImGui::GetWindowDrawList()->AddLine(ImVec2(base.x, y - 4), ImVec2(base.x + av.x, y - 4), pal().line);
      const int pad = 0;
      strip(a, *mt, own, ImVec2(base.x, y), ImVec2(sw, sh), -1, nullptr, 0, pad);
      float end = y + sh;
      const float toContent = ImGui::GetScrollY() - ImGui::GetWindowPos().y;  // screen y -> the window's content y
      gStrips.stacked = stacked && dest;
      gStrips.tops[0] = y - 4 + toContent, gStrips.tops[1] = -1;
      if (dest) {
        if (stacked) {
          // a clear break between the two (the track's name button ends the first strip; the second starts under
          // the rule, as the first starts under the one above it)
          const float rule = end + kStackGap * 0.5f;
          ImGui::GetWindowDrawList()->AddLine(ImVec2(base.x, rule), ImVec2(base.x + av.x, rule), pal().line);
          strip(a, *dest, nullptr, ImVec2(base.x, end + kStackGap), ImVec2(sw, sh), -1, nullptr, 0, pad);
          gStrips.tops[1] = rule + toContent;
          end += kStackGap + sh;
        } else {
          strip(a, *dest, nullptr, ImVec2(base.x + av.x - cw, y), ImVec2(sw, sh), -1, nullptr, 0, pad);
        }
      }
      ImGui::SetCursorScreenPos(ImVec2(base.x, end - 1));
      ImGui::Dummy(ImVec2(1, 1));
      const ImRect clip = ImGui::GetCurrentWindow()->InnerClipRect;
      if (gStrips.stacked) {  // room under the second strip, so it scrolls up to its rule (no strip is seen cut through)
        const float room = gStrips.tops[1] - 2 + clip.GetHeight() - (end + toContent);
        if (room > 0) ImGui::Dummy(ImVec2(1, room));
      }
      if (gStrips.scrollTo >= 0) {  // dev "parts strip <n>": strip n's top (its rule) at the view's top
        const float top = gStrips.tops[std::min(gStrips.scrollTo, 1)];
        if (top >= 0) ImGui::SetScrollY(std::max(0.0f, top - 2));
        gStrips.scrollTo = -1;
      }
      if (gStrips.scrollY >= 0) ImGui::SetScrollY(gStrips.scrollY), gStrips.scrollY = -1;
      gStrips.view[0] = ImGui::GetScrollY(), gStrips.view[1] = ImGui::GetScrollMaxY(), gStrips.view[2] = clip.Min.y, gStrips.view[3] = clip.Max.y;
    }
  }
}

// K-525 polish: the panel's content that runs on past its bottom fades into the edge (the chain list
// was cut through a row with no sign that it scrolls).
void inspector(App& a) {
  inspectorBody(a);
  edgefade::vertical(ImGui::GetColorU32(ImGuiCol_WindowBg));
}

// ------------------------------------------------------------------ Library ----
// Sounds first (the built-in instruments' presets by kind of sound: bass, drum kit, keys, ...),
// then every instrument and effect, built-in and installed (the browser's plugin rows: drag one
// onto a track or a slot, double-click to add it), with a search field over both.
void library(App& a) {
  static char filter[64] = "";
  if (ownTitle()) cardHeading(i18n::tr("Library"));
  ImGui::SetNextItemWidth(-1);
  // Checkpoint 28: a short placeholder, as 111 and 158 have it (the long one was cut off in the column).
  ImGui::InputTextWithHint("##libfind", i18n::tr("Search"), filter, sizeof filter);
  ui::Hint("Search sounds, instruments and effects: type part of a name to narrow the list");
  ImGui::Dummy(ImVec2(0, 2));
  ImGui::BeginChild("##liblist", ImVec2(0, 0), ImGuiChildFlags_None);
  browserui::drawSounds(a, filter);
  browserui::drawLibrary(a, filter);
  ImGui::EndChild();
}

// -------------------------------------------------------------------- Lists ----
void lists(App& a) {
  const Song& s = a.doc.song();
  static int tab = 0;
  const char* tabs[] = {"Markers", "Tempo and meter"};
  ui::TabStrip("##liststabs", tabs, 2, &tab);
  if (tab == 1) {
    ImGui::Text("%s %.2f", i18n::tr("Tempo"), s.tempo);
    ImGui::Text("%s %d/%d", i18n::tr(C_("time signature", "Meter")), s.timeSigNum, s.timeSigDen);
    for (const Marker& m : s.markers)
      if (m.isMeter()) ImGui::Text("%s  %d/%d", tickText(a, m.pos).c_str(), m.timeSigNum, m.timeSigDen);
    return;
  }
  if (s.markers.empty()) {
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    ui::EmptyState(ImGui::GetWindowDrawList(), p0, ImVec2(p0.x + av.x, p0.y + std::max(av.y, 90.0f)), "No markers",
                   "Add markers in the playlist's time ruler: they list here");
    ImGui::Dummy(ImVec2(av.x, std::max(av.y, 90.0f)));
    return;
  }
  if (!ui::BeginRowTable("##markers", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp)) return;
  ImGui::TableSetupColumn(i18n::tr("Position"));
  ImGui::TableSetupColumn(i18n::tr("Name"));
  ImGui::TableSetupColumn(i18n::tr("Kind"));
  ImGui::TableHeadersRow();
  for (size_t i = 0; i < s.markers.size(); ++i) {
    const Marker& m = s.markers[i];
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::Selectable(tickText(a, m.pos).c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) a.engine.setPosition(m.pos);
    ui::Hint("Click: move the song position to this marker");
    ImGui::PopID();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(m.name.c_str());
    ImGui::TableNextColumn();
    ImGui::TextColored(theme::vec(pal().textDim), "%s", i18n::tr(m.isMeter() ? C_("time signature", "Meter") : m.isKey() ? "Key" : "Marker"));
  }
  ImGui::EndTable();
}

// ------------------------------------------------------------- Device chain ----
// Which device the chain shows: the instrument, an effect slot or the master chain.
struct ChainPick {
  int kind = 0;  // 0 instrument, 1 effect slot, 2 master chain
  int slot = -1;
  ObjectId fxTrack = kNoId;  // the effect's mixer track (kind 1)
  ObjectId fxSeen = kNoId;
  int fxSlotSeen = -1;
  ObjectId settingsSeen = kNoId;
  bool masterSeen = false;
};
ChainPick gPick;
struct ChainDev {  // dev ("parts chain ..."): a chip click
  int kind = -1, slot = -1;
};
ChainDev gChainDev;

// R3, one host per body. Where the layout homes the instrument and effect windows in the chain
// (Host: Live, Tracker), the chain draws the device it shows and those windows stay closed.
// Elsewhere (Studio, Logic) the windows are the devices' home: the chain lists the devices and
// its chips open their windows, it never draws a second copy. The master chain always has its own
// window (its home), so its chip opens it. A Loupe effect shown in the pinned Loupe panel is
// drawn by the chain (the panel steps aside) where the chain hosts effects.
void deviceChain(App& a) {
  ChainPick& pick = gPick;
  const Song& s = a.doc.song();
  const layout::Preset p = layoutui::active();
  const bool hostsIns = layout::windowHome("###channelsettings", p).kind == layout::HomeKind::Host;
  const bool hostsFx = layout::windowHome("###fxeditor", p).kind == layout::HomeKind::Host;
  // A device opened elsewhere (the mixer, the rack, View) shows here.
  if (a.fxEditor.first != kNoId && (a.fxEditor.first != pick.fxSeen || a.fxEditor.second != pick.fxSlotSeen))
    pick.kind = 1, pick.slot = a.fxEditor.second, pick.fxTrack = a.fxEditor.first;
  if (a.settingsChannel != kNoId && a.settingsChannel != pick.settingsSeen) pick.kind = 0;
  if (a.showMaster && !pick.masterSeen) pick.kind = 2;
  pick.fxSeen = a.fxEditor.first, pick.fxSlotSeen = a.fxEditor.second, pick.settingsSeen = a.settingsChannel, pick.masterSeen = a.showMaster;

  const ObjectId channel = a.settingsChannel != kNoId ? a.settingsChannel : a.selChannel;
  const Channel* c = s.channel(channel);
  const MixerTrack* t = pick.kind == 1 && s.mixerTrack(pick.fxTrack) ? s.mixerTrack(pick.fxTrack) : chainTrack(a, channel);
  const bool onMaster = t && !s.mixer.empty() && t->id == s.mixer[0].id;
  // A chip click (or the dev command): the chain shows that device, or opens its window.
  auto choose = [&](int kind, int slot) {
    pick.kind = kind, pick.slot = slot;
    if (kind == 0 && c) {
      if (!hostsIns) a.settingsChannel = c->id, a.focusWindow = "###channelsettings";
    } else if (kind == 1 && t) {
      pick.fxTrack = t->id;
      if (!hostsFx) a.fxEditor = {t->id, slot}, a.focusWindow = "###fxeditor";
      pick.fxSeen = a.fxEditor.first, pick.fxSlotSeen = a.fxEditor.second;
    } else if (kind == 2) {
      a.showMaster = true, a.focusWindow = "Master chain";
      pick.masterSeen = true;
    }
  };
  if (gChainDev.kind >= 0) choose(std::exchange(gChainDev.kind, -1), gChainDev.slot);
  // K-405: Braid, the graph view of the same chain (Studio's chain draws its own switch and board).
  if (p != layout::Preset::Studio && (c || t)) {
    if (braidui::enabled(a)) {
      braidui::draw(a, c ? c->id : kNoId, t ? t->id : kNoId);
      return;
    }
    // Row view: the Row | Braid switch on a slim strip above the layout's own device row.
    const bool tracker = p == layout::Preset::Tracker;
    if (!tracker || trackereditors::shown(a)) {
      const ImVec2 sp = ImGui::GetCursorScreenPos();
      braidui::drawSwitch(a, ImGui::GetWindowDrawList(), ImVec2(sp.x + 4, sp.y + 2), 20);
      ImGui::SetCursorScreenPos(ImVec2(sp.x, sp.y + 26));
    }
  }
  // K-106 cp18: the Tracker's own screens for the instrument (the Sample and Instrument editors,
  // Seltmann's). K-391: only those: every plugin's editor and settings float in their windows, so
  // the band never draws a device; with none of its screens asked for it closes.
  if (p == layout::Preset::Tracker) {
    if (!c || !trackereditors::host(a, c->id))
      if (bool* f = flag(a, "Device chain")) *f = false;
    return;
  }
  // K-404: Studio's inline Device chain: the selected channel's instrument followed by its mixer
  // track's effect slots (including Junction FX) in a horizontal, height-snapped row.
  if (p == layout::Preset::Studio) {
    devchainui::draw(a);
    return;
  }
  // The chips: one per device, in signal order.
  if (c && ui::pluginTextButton(c->plugin.type, findPlugin(c->plugin.type) ? findPlugin(c->plugin.type)->name : c->name, "##devins", pick.kind == 0,
                                hostsIns ? i18n::N_("The channel's instrument") : i18n::N_("The channel's instrument: opens its window"), ui::PluginIconSurface::DeviceBand))
    choose(0, -1);
  if (t)
    for (int k = 0; k < static_cast<int>(t->slots.size()); ++k) {
      const PluginInfo* fx = findPlugin(t->slots[static_cast<size_t>(k)].plugin.type);
      if (!fx) continue;
      ImGui::SameLine(0, 4);
      if (ui::pluginTextButton(fx->type, fx->name, ("##devfx" + std::to_string(k)).c_str(), pick.kind == 1 && pick.slot == k,
                               hostsFx ? i18n::N_("An effect on the track") : i18n::N_("An effect on the track: opens its window"), ui::PluginIconSurface::DeviceBand))
        choose(1, k);
    }
  if (onMaster) {
    ImGui::SameLine(0, 4);
    if (ui::TextButton(i18n::tr("Master chain"), pick.kind == 2, 0, "The master chain's macros and effects: opens its window")) choose(2, -1);
  }
  ImGui::Separator();
  ImGui::BeginChild("##devbody", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
  const float w = std::max(320.0f, ImGui::GetContentRegionAvail().x);
  // Where the device lives in its own window: the chain says so and offers to bring it up.
  auto elsewhere = [&](const std::string& name, const char* where, int kind, int slot) {
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    const float h = std::max(av.y, 60.0f);
    ui::EmptyState(ImGui::GetWindowDrawList(), p0, ImVec2(p0.x + av.x, p0.y + h - ImGui::GetFrameHeight() - theme::kS2), name.c_str(), where);
    ImGui::Dummy(ImVec2(av.x, h - ImGui::GetFrameHeight() - theme::kS2));
    if (ui::TextButton((std::string(i18n::tr("Show its window")) + "##devshow").c_str(), false, 0, "Brings the device's window to the front"))
      choose(kind, slot);
  };
  const PluginInfo* fxInfo = pick.kind == 1 && t && pick.slot >= 0 && pick.slot < static_cast<int>(t->slots.size()) ? findPlugin(t->slots[static_cast<size_t>(pick.slot)].plugin.type) : nullptr;
  if (pick.kind == 2 && onMaster) {
    elsewhere(i18n::tr("Master chain"), "The master chain has its own window", 2, -1);
  } else if (fxInfo && !hostsFx) {
    elsewhere(fxInfo->name, "This effect opens in its own window", 1, pick.slot);
  } else if (fxInfo) {
    const PluginTarget target{t->id, pick.slot};
    if (packs::showInLoupePanel(a, target)) {  // the pinned Loupe panel's session: the chain draws the panel's body
      drawLoupeBody(a, w, std::max(ImGui::GetContentRegionAvail().y, 200.0f));
      hostbody::claim(hostbody::Body::Loupe, "Device chain");
    } else {
      drawEffectEditorBody(a, t->id, pick.slot, BodyFrame{fxInfo->editorWidth > 0 ? fxInfo->editorWidth : 600.0f, false, "Device chain"});
    }
  } else if (c && !hostsIns) {
    const PluginInfo* info = findPlugin(c->plugin.type);
    elsewhere(info ? info->name : c->name, "The instrument opens in its own window", 0, -1);
  } else if (c) {
    const PluginInfo* info = findPlugin(c->plugin.type);
    drawChannelSettingsBody(a, c->id, BodyFrame{info && info->editorWidth > 0 ? info->editorWidth : 600.0f, false, "Device chain"});
  } else {
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    ui::EmptyState(ImGui::GetWindowDrawList(), p0, ImVec2(p0.x + av.x, p0.y + std::max(av.y, 60.0f)), "No device",
                   "Select a channel or a mixer track: its instrument and effects show here");
    ImGui::Dummy(ImVec2(av.x, std::max(av.y, 60.0f)));
  }
  ImGui::EndChild();
  // Where this layout homes the instrument and effect windows in the chain, the chain is their
  // home while it is open: the windows stay closed (the chips pick which device shows).
  if (hostsIns) hostbody::claim(hostbody::Body::ChannelSettings, "Device chain");
  if (hostsFx) hostbody::claim(hostbody::Body::EffectEditor, "Device chain");
}

// --------------------------------------------------------------- Clip panel ----
void clipPanel(App& a) {
  const Song& s = a.doc.song();
  std::vector<const Clip*> sel;
  for (const Clip& c : s.playlist)
    if (a.playlist.selected.count(c.id)) sel.push_back(&c);
  if (sel.empty()) {
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    ui::EmptyState(ImGui::GetWindowDrawList(), p0, ImVec2(p0.x + av.x, p0.y + std::max(av.y, 90.0f)), "No clip selected",
                   "Select clips in the playlist: their properties show here");
    ImGui::Dummy(ImVec2(av.x, std::max(av.y, 90.0f)));
    return;
  }
  for (const Clip* c : sel) {
    ImGui::PushID(static_cast<int>(c->id));
    std::string src;
    if (c->kind == ClipKind::Pattern) {
      const Pattern* p = s.pattern(c->pattern);
      src = p ? p->name : i18n::tr("Pattern");
    } else if (c->kind == ClipKind::Audio) {
      const Channel* ch = s.channel(c->source);
      src = ch ? ch->name : i18n::tr("Audio");
    } else {
      const AutomationClip* au = s.automation(c->source);
      src = au ? au->name : i18n::tr("Automation");
    }
    if (ImGui::CollapsingHeader((src + "##clip").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::Text("%s %d", i18n::tr("Track"), c->track + 1);
      ImGui::Text("%s %s", i18n::tr(C_("start position", "Start")), tickText(a, c->start).c_str());
      ImGui::Text("%s %.2f %s", i18n::tr("Length"), static_cast<double>(s.clipLength(*c)) / std::max<Tick>(1, s.barTicks()), i18n::tr("bars"));
      const ObjectId cid = c->id;
      bool loop = c->loop, muted = c->muted;
      if (ImGui::Checkbox(i18n::tr("Loop"), &loop))
        a.doc.editSong("loop clip", [cid, loop](Song& x) {
          for (Clip& k : x.playlist)
            if (k.id == cid) k.loop = loop;
        });
      ImGui::SameLine();
      if (ImGui::Checkbox(i18n::tr("Mute"), &muted))
        a.doc.editSong("mute clip", [cid, muted](Song& x) {
          for (Clip& k : x.playlist)
            if (k.id == cid) k.muted = muted;
        });
      if (c->kind == ClipKind::Pattern) {  // K-112b3: how the clip plays its pattern (the pattern stays as written)
        auto drag = [&](const char* id, const char* label, int v, int lo, int hi, const char* fmt, uint64_t key, auto set) {
          ImGui::SetNextItemWidth(std::min(160.0f, ImGui::GetContentRegionAvail().x));  // the whole column when narrow: its text fits
          if (ImGui::DragInt(id, &v, 0.25f, lo, hi, fmt, ImGuiSliderFlags_AlwaysClamp))
            a.doc.editClip(cid, label, [v, set](Clip& k) { set(k, v); }, key);
          if (ImGui::IsItemDeactivated()) a.doc.endGesture();
        };
        drag("##ptrans", "clip transpose", c->playTranspose, -48, 48, i18n::tr("Transpose %+d st"), 0x112B0311, [](Clip& k, int v) { k.playTranspose = v; });
        ui::Hint("Plays the clip's notes higher or lower, in semitones");
        drag("##pvel", "clip velocity", c->playVelocity, -127, 127, i18n::tr("Velocity %+d"), 0x112B0312, [](Clip& k, int v) { k.playVelocity = v; });
        ui::Hint("Plays the clip's notes louder or softer");
        const int q = static_cast<int>(std::max<Tick>(1, s.ppq));
        drag("##pdelay", "clip delay", static_cast<int>(c->playDelay), -q * 4, q * 4, i18n::pluralForm(c->playDelay, "Delay %+d tick", "Delay %+d ticks"), 0x112B0313,
             [](Clip& k, int v) { k.playDelay = v; });
        ui::Hint("Plays the clip earlier or later, in ticks");
        const Tick qs[] = {0, q, q / 2, q / 4, q / 8, q / 3, q / 6};
        const char* qn[] = {i18n::N_("Quantize: off"), "1/4", "1/8", "1/16", "1/32", "1/8 T", "1/16 T"};
        int cur = 0;
        for (int i = 0; i < 7; ++i)
          if (qs[i] == c->playQuantize) cur = i;
        ImGui::SetNextItemWidth(std::min(160.0f, ImGui::GetContentRegionAvail().x));  // the whole column when narrow: its text fits
        if (ui::FitBeginCombo("##pquant", i18n::tr(qn[cur]))) {
          for (int i = 0; i < 7; ++i)
            if (ImGui::Selectable(i18n::tr(qn[i]), i == cur)) {
              const Tick to = qs[i];
              a.doc.editClip(cid, "clip playback quantise", [to](Clip& k) { k.playQuantize = to; });
            }
          ImGui::EndCombo();
        }
        ui::Hint("Snaps the clip's notes to a grid as it plays");
      }
    }
    ImGui::PopID();
  }
}

// ------------------------------------------------------------- Track scopes ----
void trackScopes(App& a) {
  const Song& s = a.doc.song();
  ImGui::BeginChild("##scopes", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
  constexpr float kOver = 8.0f;  // look::clipMark stands 6 px above a meter
  const float h = std::max(40.0f, ImGui::GetContentRegionAvail().y - kOver - ImGui::GetTextLineHeightWithSpacing() - 4);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // The columns stand at even distances: as wide as the widest number of two digits, from track 100 on of three, and
  // when they do not all fit as far apart as makes a whole number of them fill the view (none is cut at its edge).
  const float meterW = 12.0f, gap = 4.0f, left = ImGui::GetCursorPosX(), view = ImGui::GetWindowWidth() + gap;  // (not the room left: that grows with the scroll)
  const float px = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);
  float colW[2] = {meterW, meterW};
  for (size_t i = 0; i < s.mixer.size(); ++i)
    colW[i >= 100] = std::max(colW[i >= 100], std::ceil(ImGui::CalcTextSize(i == 0 ? "M" : std::to_string(i).c_str()).x));
  float pitch[2] = {colW[0] + gap, colW[1] + gap};
  if (pitch[0] * static_cast<float>(s.mixer.size()) > view)
    for (float& p : pitch) p = view / std::max(1.0f, std::floor(view / p));
  for (size_t i = 0; i < s.mixer.size(); ++i) {
    const mixmeters::Reading r = mixmeters::get(a, s.mixer[i].id);
    const std::string number = i == 0 ? "M" : std::to_string(i);
    const float col = colW[i >= 100];
    const float at = i < 100 ? pitch[0] * static_cast<float>(i) : pitch[0] * 100 + pitch[1] * static_cast<float>(i - 100);
    const float x = left + std::floor(at * px + 0.01f) / px;
    ImGui::SetCursorPosX(x);
    ImGui::BeginGroup();
    ImGui::PushID(static_cast<int>(i));
    const float top = ImGui::GetCursorPosY() + kOver;  // room for the clip mark (the pane's edge cut it off)
    ImGui::Dummy(ImVec2(pitch[i >= 100] - gap, 0));  // (the whole column counts: scrolled to the end, whole columns fill the view too)
    ImGui::SameLine();
    ImGui::SetCursorPos(ImVec2(x + std::floor((col - meterW) * 0.5f), top));  // (set here: SameLine goes back to the line's own top)
    const float mid = ImGui::GetCursorScreenPos().x + meterW * 0.5f;
    ui::Meter(ImGui::GetID("m"), r.peakL, r.peakR, ImVec2(meterW, h), true, ui::meterName(mixerTrackName(s, i)));
    // the number: its ink's middle under the meter's, to the nearest screen pixel
    float x0 = 0, x1 = 0;
    theme::inkX(nullptr, 0, number.c_str(), &x0, &x1);
    ImGui::SetCursorPosX(x);
    const float ny = std::round(ImGui::GetCursorScreenPos().y);
    const ImDrawListFlags flags = dl->Flags;
    dl->Flags |= ImDrawListFlags_TextNoPixelSnap;
    dl->AddText(ImVec2(std::round((mid - (x0 + x1) * 0.5f) * px) / px, ny), pal().textFaint, number.c_str());
    dl->Flags = flags;
    ImGui::Dummy(ImVec2(col, ImGui::GetTextLineHeight()));
    ImGui::PopID();
    ImGui::EndGroup();
    ui::Hint(i == 0 ? std::string(i18n::tr("Master")) : mixerTrackName(s, i));
    if (i + 1 < s.mixer.size()) ImGui::SameLine(0, gap);  // (no gap after the last: it would count as its width)
  }
  ImGui::EndChild();
}

// ----------------------------------------------------------------- Info box ----
void infoBox(App& a) {
  static std::string last;
  if (!a.hint.empty()) last = a.hint;
  if (ownTitle()) cardHeading(i18n::tr("Quick help"));
  ImGui::PushTextWrapPos(0);
  if (last.empty()) ImGui::TextColored(theme::vec(pal().textDim), "%s", i18n::tr("Point at anything: what it does shows here"));
  else ImGui::TextUnformatted(last.c_str());
  ImGui::PopTextWrapPos();
}

// -------------------------------------------------------------------- Files ----
struct FileRow {
  std::string path, owner;
  bool missing = false;
};

void files(App& a) {
  const Song& s = a.doc.song();
  // The list is rebuilt when the project's files change (existence is checked then, not every frame).
  static std::vector<FileRow> rows;
  static std::string key;
  std::string now;
  std::vector<FileRow> fresh;
  for (const Channel& c : s.channels)
    if (!c.plugin.data.empty() && c.plugin.type == "gl.sampler") {
      now += c.plugin.data + "\n";
      fresh.push_back({c.plugin.data, c.name, false});
    }
  if (now != key) {
    key = now;
    std::error_code ec;
    for (FileRow& r : fresh) r.missing = !fs::exists(fs::path(r.path), ec);
    rows = std::move(fresh);
  }
  if (rows.empty()) {
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    ui::EmptyState(ImGui::GetWindowDrawList(), p0, ImVec2(p0.x + av.x, p0.y + std::max(av.y, 90.0f)), "No audio files",
                   "Samples the project uses list here");
    ImGui::Dummy(ImVec2(av.x, std::max(av.y, 90.0f)));
    return;
  }
  if (!ui::BeginRowTable("##files", 2, ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp)) return;
  ImGui::TableSetupColumn(i18n::tr("File"));
  ImGui::TableSetupColumn(i18n::tr("Used by"));
  ImGui::TableHeadersRow();
  for (const FileRow& r : rows) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    const std::string name = fs::path(r.path).filename().string();
    if (r.missing) ImGui::TextColored(theme::vec(pal().danger), "%s (%s)", name.c_str(), i18n::tr("missing"));
    else ImGui::TextUnformatted(name.c_str());
    ui::Hint(r.path);
    ImGui::TableNextColumn();
    ImGui::TextColored(theme::vec(pal().textDim), "%s", r.owner.c_str());
  }
  ImGui::EndTable();
}

// -------------------------------------------------------------------- Notes ----
// The project's and the selected track's notes (app/NotesPanel.cpp).

void notes(App& a) {
  notespanel::drawNotes(a);
}

struct PartDef {
  const char* window;
  ImVec2 size;
  void (*draw)(App&);
};
const PartDef kParts[] = {
    {"Inspector", {280, 520}, inspector}, {"Library", {280, 560}, library},       {"Lists", {420, 360}, lists},
    {"Device chain", {900, 260}, deviceChain}, {"Clip panel", {320, 360}, clipPanel}, {"Track scopes", {520, 200}, trackScopes},
    {"Info box", {280, 120}, infoBox},    {"Files", {420, 360}, files},             {"Notes", {420, 320}, notes},
    {"Score", {900, 320}, scorepanel::drawScore},
    {"Pattern editor", {960, 560}, trackerview::patternEditor}, {"Order list", {300, 360}, trackerview::orderList},
    {"Seltmann", {1200, 420}, packs::seltmannPane},
    {"Chop", {1200, 640}, packs::seltmannChopPage},  // K-347: Seltmann's page in the Tracker
};
// Whether the active layout's Panels menu lists the part.
bool partListed(const char* window) {
  // 0.7.8: Seltmann's editor is the instrument window or the device band
  if (std::strcmp(window, "Seltmann") == 0) return false;
  // K-560: a main editor: it stands under Piano roll in the View menu, not here (held::score() offers it)
  if (std::strcmp(window, "Score") == 0) return false;
  // K-347: the Chop page is the Tracker's (a page beside its others while the project has a Seltmann)
  if (std::strcmp(window, "Chop") == 0) return layoutui::active() == layout::Preset::Tracker;
  return true;
}

}  // namespace


void draw(App& a) {
  // Where the layout homes the instrument or effect window in the device chain (Host), opening one
  // (from the rack, the mixer, a menu) opens the chain and brings it to the front; closing the
  // chain afterwards is respected until another one is opened.
  static ObjectId lastSettings = kNoId, lastFx = kNoId;
  static int lastSlot = -1;
  const layout::Preset p = layoutui::active();
  if (layoutui::shellBuilt(a, p)) {
    const bool newSettings = a.settingsChannel != kNoId && a.settingsChannel != lastSettings && !trackereditors::pluginWindowOpen(a) &&
                             layout::windowHome("###channelsettings", p).kind == layout::HomeKind::Host;
    const bool newFx = a.fxEditor.first != kNoId && (a.fxEditor.first != lastFx || a.fxEditor.second != lastSlot) &&
                       layout::windowHome("###fxeditor", p).kind == layout::HomeKind::Host;
    if (newSettings || newFx)
      if (bool* f = flag(a, "Device chain")) {
        *f = true;
        a.focusWindow = "Device chain";
      }
  }
  lastSettings = a.settingsChannel, lastFx = a.fxEditor.first, lastSlot = a.fxEditor.second;
  int i = 0;
  for (const PartDef& p : kParts) {
    if (std::strcmp(p.window, "Score") == 0) ++i;  // (the retired Smart controls part's place: the parts after it cascade as before)
    prof::Scope ps(p.window);  // K-142: each part's cost per frame (--profile-frames)
    part(a, p.window, i++, p.size, [&] { p.draw(a); });
  }
}

bool partDrawn(const char* window) {
  for (const PartDef& p : kParts)
    if (std::strcmp(p.window, window) == 0) return true;
  return false;
}

bool infoInBar(App& a) {
  const layout::Preset p = layoutui::active();
  const bool* f = flag(a, "Info box");
  return f && *f && layoutui::shellBuilt(a, p) && layout::windowHome("Info box", p).kind == layout::HomeKind::Bar;
}

void devCommand(App& a, const std::vector<std::string>& args) {
  if (braidui::devCommand(a, args)) return;  // K-405: parts braid ...
  // parts chain instrument | fx <slot> | master (k112_hosts) or K-404 dev commands
  if (args.size() >= 2 && args[0] == "chain") {
    if (args[1] == "instrument") gChainDev = {0, -1};
    else if (args[1] == "fx" && args.size() > 2) gChainDev = {1, std::atoi(args[2].c_str())};
    else if (args[1] == "master") gChainDev = {2, -1};
    else devchainui::devCommand(a, args);
    return;
  }
  // parts pills: every built-in plugin's name laid out in the Inspector strips' last pill width (K-534): one line
  // per plugin, "pill <type> w <width> lines <n> cut <0|1> <name>"
  // parts strips: the Inspector's strips ("strips stacked <0|1> top <y> top <y> scroll <y>", content coordinates);
  // parts strip <n>: scrolls the Inspector so strip n starts at its top (as far as it scrolls); parts scroll <y>
  if (args.size() == 1 && args[0] == "strips") {
    std::printf("strips stacked %d top %.0f top %.0f scroll %.0f max %.0f view %.0f %.0f\n", gStrips.stacked ? 1 : 0, static_cast<double>(gStrips.tops[0]),
                static_cast<double>(gStrips.tops[1]), static_cast<double>(gStrips.view[0]), static_cast<double>(gStrips.view[1]),
                static_cast<double>(gStrips.view[2]), static_cast<double>(gStrips.view[3]));
    std::fflush(stdout);
    return;
  }
  if (args.size() == 2 && args[0] == "scroll") {
    gStrips.scrollY = static_cast<float>(std::atof(args[1].c_str()));
    return;
  }
  if (args.size() == 2 && args[0] == "strip") {
    gStrips.scrollTo = std::atoi(args[1].c_str());
    return;
  }
  if (args.size() == 1 && args[0] == "pills") {
    for (const PluginInfo& in : pluginCatalog()) {
      if (in.type.rfind("gl.", 0) != 0) continue;
      const PillText pt = pillText(in.name, gPillW, true);
      std::printf("pill %s w %.0f lines %d cut %d %s\n", in.type.c_str(), static_cast<double>(gPillW), static_cast<int>(pt.lines.size()), pt.cut ? 1 : 0,
                  in.name.c_str());
    }
    std::fflush(stdout);
    return;
  }
  // parts notes|score ... (K-128, the Notes panel and the Score editor)
  if (notespanel::devCommand(a, args)) return;
  if (scorepanel::devCommand(a, args)) return;
}

void panelsMenu(App& a, bool tracker) {
  static const char* const trackerOwn[] = {"Pattern editor", "Order list", "Track scopes", "Info box", "Files"};
  for (const PartDef& p : kParts)
    if (tracker && std::any_of(std::begin(trackerOwn), std::end(trackerOwn), [&](const char* w) { return std::strcmp(w, p.window) == 0; })) continue;
    else if (bool* f = flag(a, p.window); f && partListed(p.window)) { ImGui::MenuItem(i18n::tr(std::strcmp(p.window, "Notes") == 0 ? C_("text notes", "Notes") : p.window), nullptr, f); gsf::live::item(gsf::camel(p.window).c_str()); }  // K-482 H1: clipPanel, infoBox, trackScopes (the same name the pot texts already get)
}

}  // namespace gl::layoutparts
