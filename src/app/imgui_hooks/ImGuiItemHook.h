// Gridline — J-92: Dear ImGui's item hooks (built with IMGUI_ENABLE_TEST_ENGINE),
// forwarded to callbacks: the editor audit's (--layout-audit: the binding audit
// clicks every item of an editor to reach its pages and tabs) and, J-111d, the
// collaborator cursors' (CursorAnchor.h: the item under a pointer). Off (the
// normal case) costs one branch per item: ImGuiContext::TestEngineHookItems.
#pragma once
#include "imgui.h"

namespace gl::imhook {

using ItemFn = void (*)(ImGuiID id, ImVec2 min, ImVec2 max);
// Calls `fn` for every item ImGui adds from now on (nullptr = off).
void setItemHook(ItemFn fn);
// J-111d: a second, independent hook (collaborator cursors); both may be on.
void setCursorHook(ItemFn fn);
// K-311: a third (the plugin editors' type-in menu, TypeInMenu.h: on for one frame at a time).
void setTypeInHook(ItemFn fn);

// K-93: every item's label and status flags (ImGuiItemStatusFlags), right after the item
// (ImGui::GetItemRectMin/Max are the item's). nullptr = off.
using InfoFn = void (*)(ImGuiID id, const char* label, int statusFlags);
void setInfoHook(InfoFn fn);
// Scripted runs (--dev-input): a second, independent label hook, so the "atitem" dev command
// finds a menu row by its label while the command palette's own hook is on. nullptr = off.
void setDevLabelHook(InfoFn fn);
// A named part of a control that ImGui itself knows without a name (one choice of a switch): "atitem" finds it too.
void noteDevLabel(const char* label, ImVec2 min, ImVec2 max);
// 0.7.8: the ID-conflict sweep's own pair (IdSweep.h), independent of the others. nullptr = off.
void setSweepHooks(ItemFn item, InfoFn info);
// K-522: the channel window's Misc page geometry probe (ChannelSettings.cpp, "plugwin miscgeo"), independent of the others.
void setProbeHooks(ItemFn item, InfoFn info);

// K-475 A4: the keyboard model's item collection (A11yKeys.h: the focused pane's controls), independent of the
// others; on only while control focus is on. nullptr = off.
void setA11yItemHook(ItemFn fn);
// K-475 A6: the accessibility tree's collection (A11yTree.h: every item, its label and status), independent of the
// others; on only in frames the tree is collected. nullptr = off.
void setA11yTreeHooks(ItemFn item, InfoFn info);

// K-476 M9(5): Pick on screen's neighbours (LfoUi.cpp: every item's rectangle, so a pick ring keeps clear of them),
// independent of the others; on only while a pick waits. nullptr = off.
void setModItemHook(ItemFn fn);

// K-560: a menu button's menu while it is open (its rows' lower edges, so that one that scrolls ends between two rows),
// independent of the others. nullptr = off.
void setMenuRowHook(ItemFn fn);

// K-482 H1: GSF path coverage (GsfLive.h: which items of a frame have a path), independent of the others.
void setGsfHooks(ItemFn item, InfoFn info);

// K-93: the command palette's menu walk. While a walker is set, ImGui::BeginMenu() /
// EndMenu() / MenuItem() call it instead of drawing anything: BeginMenu returns what
// beginMenu returns (true: the caller draws the submenu's items), MenuItem returns what
// menuItem returns (true: the caller runs the item's action), EndMenu closes the submenu.
struct MenuWalker {
  virtual ~MenuWalker() = default;
  virtual bool beginMenu(const char* label, bool enabled) = 0;
  virtual void endMenu() = 0;
  virtual bool menuItem(const char* label, const char* shortcut, bool selected, bool enabled) = 0;
  // K-112: a separator between items (`text` for a titled one, else nullptr); drawn unseen as before.
  virtual void separator(const char*) {}
  // K-314: the keymap command of the next item when its shortcut is not shown (the item still runs it).
  virtual void nextCommand(const char*) {}
};
void setMenuWalker(MenuWalker* w);
MenuWalker* menuWalker();

}  // namespace gl::imhook
