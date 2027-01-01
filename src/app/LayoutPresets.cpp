// Gridline - window layout presets in the interface (K-79). See LayoutPresets.h.
#include "LayoutPresets.h"
#include "../core/Motion.h"  // K-475 A1
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/Keymap.h"
#include "../core/LayoutShell.h"
#include "../core/Log.h"
#include "../core/Settings.h"
#include "App.h"
#include "Keys.h"
#include "LayoutShellUi.h"
#include "Theme.h"
#include "ThemeSettings.h"
#include "Widgets.h"

namespace gl::layoutui {

using layout::Preset;
using theme::pal;

namespace {
Preset gActive = Preset::Studio;
bool gHasOverride = false;
Preset gOverride = Preset::Studio;
bool gSwitchPending = false;
Preset gSwitchTo = Preset::Studio;

keys::Profile toProfile(Preset p) {
  switch (p) {
    case Preset::Tracker: return keys::Profile::Tracker;  // K-112: F1 to F8 pick the typing octave
    default: return keys::Profile::Studio;
  }
}

ImGuiWindow* findWindow(const char* stable) {
  for (ImGuiWindow* w : GImGui->Windows)
    if (std::strcmp(ui::stableWindowName(w->Name), stable) == 0) return w;
  return nullptr;
}
}  // namespace

Preset active() { return gActive; }
void setActive(Preset p) { gActive = p; }

void setDevOverride(Preset p) {
  gHasOverride = true;
  gOverride = p;
}
bool hasDevOverride() { return gHasOverride; }

Preset menuStyle(const App& a) { return gHasOverride ? gOverride : layout::menuStyle(a.settings); }

void applyKeyProfile(App& a) {
  const Preset p = gHasOverride ? gOverride : layout::keyProfile(a.settings);
  keys::keymap().setProfile(toProfile(p));
  std::string err;
  // A dev run with --layout keeps the user's overrides out (they belong to the set in the settings).
  const std::string own = gHasOverride ? std::string() : a.settings.getString(layout::bindingsKey(p));
  if (!keys::keymap().load(own, &err)) logging::warning("app", err);
}

void saveKeymap(App& a) {
  if (gHasOverride) return;
  a.settings.set(layout::bindingsKey(layout::keyProfile(a.settings)), keys::keymap().serialize());
}

void choose(App& a, Preset p, const layout::Linked& linked) {
  if (gHasOverride) {  // a dev run: this run only
    gOverride = p;
  } else {
    layout::choose(a.settings, p, linked);
    a.settings.set("ui.layoutChosen", true);
  }
  applyKeyProfile(a);
  if (p != gActive) {
    gSwitchPending = true;
    gSwitchTo = p;
  }
}

bool switchPending() { return gSwitchPending; }

bool takeSwitch(Preset* out) {
  if (!gSwitchPending) return false;
  gSwitchPending = false;
  *out = gSwitchTo;
  return true;
}

void layoutItems(App& a) {
  const layout::Linked linked = layout::linkedFromSettings(a.settings);
  // Each item leads with the layout's glyph, drawn in the menu's icon column (widened for it past the
  // check mark's gutter). K-297: the room was spaces before the name, which the system menu bar, the
  // command palette and the menu tree showed as part of the label.
  const float glyphW = std::round(ImGui::GetFontSize() * 1.15f);
  const float spaceW = std::max(1.0f, ImGui::CalcTextSize(" ").x);
  const float gutterW = std::trunc(ImGui::GetFontSize() * 1.35f);  // the check mark's column (MenuItemEx)
  const std::string room(static_cast<size_t>(std::ceil((gutterW + glyphW + 8.0f) / spaceW)), ' ');
  for (int i = 0; i < layout::kPresetCount; ++i) {
    const Preset p = static_cast<Preset>(i);
    const bool on = gActive == p;
    if (ImGui::MenuItemEx(i18n::tr(layout::displayName(p)), room.c_str(), nullptr, on))
      choose(a, p, linked);
    const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
    const float x = r0.x + GImGui->CurrentWindow->DC.MenuColumns.OffsetLabel - 8.0f - glyphW * 0.5f;
    drawGlyph(ImGui::GetWindowDrawList(), ImVec2(x, std::round((r0.y + r1.y) * 0.5f)), glyphW, p,
              ImGui::GetColorU32(on ? ImGuiCol_Text : ImGuiCol_TextDisabled));
    if (ImGui::IsItemHovered())
      ui::Hint(std::string(i18n::tr(layout::blurb(p))));
  }
  ImGui::Separator();
}

void layoutSettingsItem(App& a) {
  if (ImGui::MenuItem(i18n::tr("Layout settings..."))) {
    a.showSettings = true;
    a.settingsTab = 4;
    a.focusWindow = "Settings";
  }
}

void viewLayoutMenu(App& a) { layoutItems(a), layoutSettingsItem(a); }

void showPresetWindows(App& a, Preset) { a.showBrowser = a.showRack = a.showPiano = a.showPlaylist = a.showMixer = true; }

namespace {
double gSwitchedAt = -1.0;
constexpr double kFade = 0.16;  // seconds
}  // namespace

void noteSwitched(double now) { gSwitchedAt = now; }

void drawSwitchFade(double now) {
  if (gSwitchedAt < 0) return;
  const double t = motion::animationsOn() ? (now - gSwitchedAt) / kFade : 1.0;  // K-475 A1: no fade under reduced motion
  if (t >= 1.0 || t < 0.0) {
    gSwitchedAt = -1.0;
    return;
  }
  const float k = static_cast<float>(1.0 - t);
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::GetForegroundDrawList(vp)->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y),
                                                  theme::withAlpha(pal().surface950, 0.45f * k * k));
}

std::string switchCheck(App& a) {
  struct W {
    bool open;
    const char* name;
  };
  const W ws[] = {{a.showPlaylist, "Playlist"}, {a.showMixer, "Mixer"},          {a.showBrowser, "Browser"},
                  {a.showPiano, "Piano roll"},  {a.showRack, "Channel rack"},    {a.showLivePads, "Live pads"},
                  {a.showHistory, "Undo history"}};
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  std::string bad;
  for (const W& w : ws) {
    if (!w.open) continue;
    ImGuiWindow* win = findWindow(w.name);
    if (!win) {
      bad += std::string(" missing:") + w.name;
      continue;
    }
    const bool tabBehind = win->DockNode && win->DockNode->TabBar && win->DockNode->VisibleWindow && win->DockNode->VisibleWindow != win;
    if (!win->Active && !tabBehind) {
      bad += std::string(" not-drawn:") + w.name;
      continue;
    }
    if (!win->Active || win->Viewport != vp) continue;
    if (win->Size.x < 40 || win->Size.y < 40) bad += std::string(" tiny:") + w.name;
    if (win->Pos.x + win->Size.x < vp->Pos.x + 8 || win->Pos.y + win->Size.y < vp->Pos.y + 8 || win->Pos.x > vp->Pos.x + vp->Size.x - 8 ||
        win->Pos.y > vp->Pos.y + vp->Size.y - 8)
      bad += std::string(" off-screen:") + w.name;
  }
  return bad;
}

std::string openWindows(App& a) {
  const std::pair<bool, const char*> ws[] = {{a.showPlaylist, "playlist"}, {a.showMixer, "mixer"},  {a.showBrowser, "browser"},
                                             {a.showPiano, "piano"},       {a.showRack, "rack"},    {a.showHistory, "history"}};
  std::string out;
  for (const auto& [open, id] : ws)
    if (open) out += (out.empty() ? "" : ",") + std::string(id);
  return out;
}

namespace {
int gLastEditor = 1;  // piano roll
}  // namespace

void toggleEditors(App& a) {
  if (a.showPiano || a.showRack) {
    gLastEditor = a.showRack ? 2 : 1;
    a.showPiano = a.showRack = false;
    return;
  }
  if (gLastEditor == 2) {
    a.showRack = true;
    a.focusWindow = "Channel rack";
  } else {
    a.showPiano = true;
    a.focusWindow = "Piano roll";
  }
}

void bringDocked(ImGuiWindow* w) {
  if (!w || !w->DockIsActive || !w->DockNode) return;
  ImGuiDockNode* n = w->DockNode;
  if (n->IsNoTabBar() || n->IsHiddenTabBar()) {
    // c080-pads-dock: a node without a tab bar (Smooth's centre) shows its first window: that one goes first,
    // as the Tracker brings its pages.
    if (ImGuiWindow** f = n->Windows.find(w); f != n->Windows.end() && f != n->Windows.begin()) n->Windows.erase(f), n->Windows.push_front(w);
  } else if (n->TabBar) {
    n->TabBar->NextSelectedTabId = w->TabId;
  }
}

void toggleMainView(App& a) {
  // c080-pads-dock (user 2026-11-30): the pads take the main area in turns with the playlist (the dock layout
  // brings the one in front back).
  ImGuiWindow* pads = findWindow("Live pads");
  ImGuiWindow* list = findWindow("Playlist");
  if (!a.showLivePads || !pads) {
    a.showLivePads = true;
    a.showPlaylist = true;
    a.focusWindow = "Live pads";
    return;
  }
  const bool padsFront = padsInFront(a);
  ImGuiWindow* to = padsFront ? list : pads;
  if (!to) {
    a.showPlaylist = true;
    return;
  }
  bringDocked(to);
  a.focusWindow = padsFront ? "Playlist" : "Live pads";
}

bool padsInFront(App& a) {
  ImGuiWindow* pads = findWindow("Live pads");
  if (!a.showLivePads || !pads || !pads->WasActive) return false;
  // (the node's shown window: Smooth's centre hides its tab bar, so its selected tab says nothing)
  return pads->DockIsActive && pads->DockNode ? pads->DockNode->VisibleWindow == pads : GImGui->NavWindow == pads;
}

void showPlaylist(App& a) {
  a.showPlaylist = true;
  if (ImGuiWindow* list = findWindow("Playlist")) bringDocked(list);
  a.focusWindow = "Playlist";
}

void showPads(App& a) {
  if (!padsInFront(a)) toggleMainView(a);
  else a.focusWindow = "Live pads";
}

}  // namespace gl::layoutui
