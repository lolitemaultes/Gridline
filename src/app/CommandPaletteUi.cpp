// Gridline - K-93 command palette (see CommandPaletteUi.h).
#include "PluginIcons.h"
#include "CommandPaletteUi.h"
#include "MenuTreeUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/LayoutHomes.h"
#include "../core/Keymap.h"
#include "../core/MenuStyle.h"
#include "../core/PluginInfo.h"
#include "../core/Secrets.h"
#include "App.h"
#include "FocusGuard.h"
#include "HostedUi.h"
#include "AutomationEditor.h"
#include "BrowserUi.h"
#include "Keys.h"
#include "LayoutPresets.h"
#include "SettingsPages.h"
#include "Theme.h"
#include "TrackerView.h"
#include "ToolbarUi.h"
#include "Widgets.h"
#include "Windows.h"
#include "imgui_hooks/ImGuiItemHook.h"

namespace gl::cmdpalette {

namespace {

using cmdpal::Entry;
using cmdpal::Kind;
using theme::pal;

int gSkip = 0;  // SkipRows depth

constexpr const char* kSep = " > ";
constexpr int kCategories = 5;  // All, then one per Kind

// --------------------------------------------------------------- unseen ----
// Draws `f` into a window nobody sees: fully clipped (nothing reaches the screen), no
// inputs, no saved settings, inside the main viewport (never a window of its own).
template <class F>
void unseen(const char* id, F&& f) {
  focusguard::Keep keep;  // 0.7.8: what the pages' code asks of the focus is put back (FocusGuard.h)
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->Pos);
  ImGui::SetNextWindowSize(ImVec2(820, 600));
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::SetNextWindowBgAlpha(0.0f);
  const ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                              ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                              ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoDocking;
  ImGui::Begin(id, nullptr, fl);
  ImGui::PushClipRect(ImVec2(-8, -8), ImVec2(-8, -8), false);
  f();
  ImGui::PopClipRect();
  ImGui::End();
}

std::string join(const std::vector<std::string>& v, const char* sep, size_t from = 0) {
  std::string out;
  for (size_t i = from; i < v.size(); ++i) {
    if (i > from) out += sep;
    out += v[i];
  }
  return out;
}

// ---------------------------------------------------------- menu walk ----
struct MenuRec {
  int root = 0;
  std::vector<std::string> raw;        // submenu labels as the menu code passes them (the root excluded)
  std::vector<std::string> shown, en;  // the path as shown and in English (root included)
  std::string label;                   // as passed
  std::string labelShown, labelEn;
  std::string shortcut;
  const char* cmd = nullptr;
  bool selected = false, enabled = true;
  std::string hint;
  int occ = 0;
  std::string rowId;  // the palette row it became
};

// K-112: the palette reads the menu tree (MenuTreeUi.h), the same one the system menu bars use.
void walkMenus(App& a, std::vector<MenuRec>& out) {
  const menutree::Tree t = menutreeui::build(a);
  for (const menutree::Ref& ref : menutree::items(t)) {
    const menutree::Node& n = *ref.item;
    if (n.shown.empty() || n.paletteSkip) continue;  // plugin lists: the plugins are rows of their own
    MenuRec r;
    r.root = ref.root;
    for (size_t i = 0; i < ref.path.size(); ++i) {
      if (i > 0) r.raw.push_back(ref.path[i]->raw);
      r.shown.push_back(ref.path[i]->shown);
      r.en.push_back(ref.path[i]->en);
    }
    r.label = n.raw;
    r.labelShown = n.shown;
    r.labelEn = n.en;
    r.shortcut = n.shortcut;
    if (const keys::Command* c = n.command.empty() ? nullptr : keys::findCommand(n.command)) r.cmd = c->id;  // the tree's command
    r.selected = n.checked;
    r.enabled = n.enabled;
    r.hint = n.hint;
    r.occ = n.occ;
    out.push_back(std::move(r));
  }
}

// --------------------------------------------------------- settings walk ----
struct SetRec {
  int page = 0;
  std::string label, labelEn, sectionEn;
};
struct SettingsWalk {
  bool on = false;
  int page = 0;
  std::string section;
  std::vector<SetRec>* out = nullptr;
  std::set<std::string> seen;
};
SettingsWalk gSet;

void addSetting(const char* shown) {
  if (!shown || !*shown || !gSet.out) return;
  SetRec r;
  r.page = gSet.page;
  r.label = cmdpal::stripId(shown);
  const char* en = i18n::source(shown);
  r.labelEn = cmdpal::stripId(en ? en : shown);
  // Trim the trailing colon some form labels carry.
  while (!r.label.empty() && (r.label.back() == ' ' || r.label.back() == ':')) r.label.pop_back();
  while (!r.labelEn.empty() && (r.labelEn.back() == ' ' || r.labelEn.back() == ':')) r.labelEn.pop_back();
  if (r.label.empty()) return;
  r.sectionEn = gSet.section;
  if (!gSet.seen.insert(std::to_string(r.page) + "/" + r.labelEn).second) return;
  gSet.out->push_back(std::move(r));
}

// The settings row the palette opened, lit for a moment in the settings window.
struct Highlight {
  std::string label;  // as shown (no "##")
  int page = -1;
  double until = 0;
  bool scrolled = false;
  const App* owner = nullptr;  // plugin instances in one host each have their own Settings window
};
Highlight gHi;
bool gDrawn = false;

bool isLit() { return gHi.owner == &app() && !gHi.label.empty() && ImGui::GetTime() < gHi.until; }

bool inSettingsWindow() {
  const ImGuiWindow* w = ImGui::GetCurrentWindow();
  return w && w->RootWindow && std::strcmp(ui::stableWindowName(w->RootWindow->Name), "Settings") == 0;
}

void lightRow(ImVec2 a, ImVec2 b) {
  const double left = gHi.until - ImGui::GetTime();
  const float k = static_cast<float>(std::clamp(left / 0.8, 0.0, 1.0));
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(a, b, theme::withAlpha(P.accent, 0.16f * k), theme::kRadiusLg);
  dl->AddRect(a, b, theme::withAlpha(P.accent, 0.75f * k), theme::kRadiusLg, 0, 1.5f);
  if (!gHi.scrolled) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    ImGui::SetScrollFromPosY(a.y - w->Pos.y, 0.35f);
    gHi.scrolled = true;
  }
}

void infoHook(ImGuiID, const char* label, int flags) {
  if (!label || !(flags & ImGuiItemStatusFlags_Checkable)) return;
  if (gSet.on) {
    addSetting(label);
    return;
  }
  if (isLit() && cmdpal::stripId(label) == gHi.label && inSettingsWindow()) {
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    lightRow(ImVec2(mn.x - 6, mn.y - 3), ImVec2(mx.x + 6, mx.y + 3));
  }
}

void walkSettings(App& a, std::vector<SetRec>& out) {
  // K-327: the pages are drawn unseen only to note their rows: none may read a secret (the
  // Keychain can wait on a macOS password prompt and freeze the palette) or change anything.
  secrets::NoAccess noSecrets;
  gSet = SettingsWalk{};
  gSet.on = true;
  gSet.out = &out;
  detail::noting = true;
  imhook::setInfoHook(infoHook);
  unseen("##cmdpalette_settings", [&] {
    for (int p = 0; p < settingsPageCount(); ++p) {
      if (std::strcmp(settingsPageNameEn(p), "Shortcuts") == 0) continue;  // its rows are the keymap, listed as commands
      gSet.page = p;
      gSet.section.clear();
      ImGui::PushID(p);
      drawSettingsPage(a, p, 320.0f);
      ImGui::PopID();
    }
  });
  gSet.on = false;
  gSet.out = nullptr;
  imhook::setInfoHook(nullptr);
}

Entry settingEntry(const SetRec& r) {
  const char* pageEn = settingsPageNameEn(r.page);
  Entry e;
  e.id = std::string("set:") + pageEn + "/" + r.labelEn;
  e.kind = Kind::Setting;
  e.label = r.label;
  e.labelEn = r.labelEn;
  e.path = i18n::tr(pageEn);
  e.pathEn = pageEn;
  if (!r.sectionEn.empty()) {
    e.alias = i18n::tr(r.sectionEn.c_str());
    e.aliasEn = r.sectionEn;
  }
  return e;
}

// ------------------------------------------------------------- actions ----
enum class Act { Menu, Key, Window, Picker, Channel, Effect, Setting, Plugin };
struct Action {
  Act act = Act::Menu;
  int root = 0;  // Menu
  std::vector<std::string> raw;
  std::string label;
  int occ = 0;
  std::string cmd;  // Key
  keys::Context ctx = keys::Context::Global;
  std::string window;  // Window: stable name, and its flag
  bool App::*flag = nullptr;
  ObjectId obj = kNoId;  // Channel / Effect
  int slot = -1;
  int page = 0;  // Setting
  std::string type;  // Plugin
};

struct WinDef {
  const char* name;    // stable window name
  const char* menuEn;  // the menu item that opens it (English)
  bool App::*flag;     // nullptr: the plugin picker
  const char* cmd;     // keymap command that shows it, or nullptr
};
const WinDef kWindows[] = {
    {"Playlist", "Playlist", &App::showPlaylist, "view.playlist"},
    {"Channel rack", "Channel rack", &App::showRack, "view.channelRack"},
    {"Piano roll", "Piano roll", &App::showPiano, "view.pianoRoll"},
    {"Mixer", "Mixer", &App::showMixer, "view.mixer"},
    {"LFO board", "LFO board", &App::showLfoBoard, "view.lfoBoard"},  // K-247
    {"Browser", "Browser", &App::showBrowser, "view.browser"},
    {"Plugin picker", "Plugin picker", nullptr, "view.pluginPicker"},
    {"Master chain", "Master chain", &App::showMaster, nullptr},
    {"Live pads", "Pads", &App::showLivePads, nullptr},
    {"Undo history", "Undo history", &App::showHistory, "edit.history"},
    {"Project history timeline", "History timeline", &App::showHistoryTimeline, nullptr},  // K-98
    {"Performance", "Performance", &App::showPerformance, nullptr},
    {"Groove editor", "Groove editor", &App::showGroove, nullptr},  // K-151
    {"Mixer", "Stage", &App::showStage, "view.stage"},  // the mixer window's Stage view
    {"Settings", "Settings...", &App::showSettings, nullptr},
    {"Plugin manager", "Plugin manager...", &App::showPluginManager, nullptr},
    {"Keyboard shortcuts", "Keyboard shortcuts", &App::showShortcuts, "help.shortcuts"},
    {"Project info", "Project info...", &App::showInfo, "file.projectInfo"},
    {"About Gridline", "About Gridline", &App::showAbout, nullptr},
};
constexpr int kWindowCount = static_cast<int>(sizeof kWindows / sizeof kWindows[0]);
// A window's row: its name, or for a view of a shared window (the mixer's Stage) the view's own name.
const char* rowName(const WinDef& w) { return w.flag == &App::showStage ? w.menuEn : w.name; }
// The row's shown name: the menu item's for a window whose stable name reads differently (the pads).
// clips-audit (F3): in Clips the piano roll is its clip band's notes editor.
const char* rowLabel(const WinDef& w) {
  if (w.flag == &App::showPiano && layoutui::active() == layout::Preset::Live) return i18n::N_("Notes editor");
  return w.flag == &App::showLivePads ? w.menuEn : rowName(w);
}

// Where a keymap command without a menu item lives.
const char* commandHomeEn(const keys::Command& c) {
  if (layoutui::active() == layout::Preset::Live) {  // clips-audit (F3): Clips' names for the editors
    if (c.context == keys::Context::PianoRoll) return i18n::N_("Notes editor");
    if (c.context == keys::Context::Playlist) return i18n::N_("Arrangement");
  }
  if (c.context != keys::Context::Global) return keys::contextName(c.context);
  const std::string id = c.id;
  static const std::pair<const char*, const char*> kHomes[] = {
      {"file.", i18n::N_("File")},       {"edit.", i18n::N_("Edit")},       {"transport.", i18n::N_("Transport")},
      {"pattern.", i18n::N_("Patterns")}, {"view.", i18n::N_("View")},       {"options.", i18n::N_("Options")},
      {"tools.", i18n::N_("Tools")},     {"help.", i18n::N_("Help")},
  };
  for (const auto& [prefix, name] : kHomes)
    if (id.compare(0, std::strlen(prefix), prefix) == 0) return name;
  return keys::contextName(c.context);
}

const char* contextWindow(keys::Context c) {
  switch (c) {
    case keys::Context::Playlist: return "Playlist";
    case keys::Context::PianoRoll: return "Piano roll";
    case keys::Context::ChannelRack: return "Channel rack";
    case keys::Context::Mixer: return "Mixer";
    case keys::Context::Automation: return "autoedit";
    case keys::Context::Stage: return "Mixer";
    default: return nullptr;
  }
}

bool App::*contextFlag(keys::Context c) {
  switch (c) {
    case keys::Context::Playlist: return &App::showPlaylist;
    case keys::Context::PianoRoll: return &App::showPiano;
    case keys::Context::ChannelRack: return &App::showRack;
    case keys::Context::Mixer: return &App::showMixer;
    case keys::Context::Stage: return &App::showStage;
    default: return nullptr;
  }
}

// ------------------------------------------------------------- state ----
struct State {
  bool open = false, wantFocus = false, needBuild = false, built = false;
  int openFrame = -10;
  char query[192] = "";
  int cat = 0;
  int sel = 0;
  bool scrollToSel = false;
  std::string rankedQuery = "\x01";
  int rankedCat = -1;
  std::vector<std::string> rankedPins;  // K-256: the pinned commands the list was ranked with
  std::string devPin;                   // K-256 dev: pin or unpin this row (or the selected one: "-")
  std::vector<Entry> rows;
  std::vector<Action> acts;
  std::vector<MenuRec> menuRecs;  // for the dev dump
  std::vector<cmdpal::Ranked> ranked;
  std::vector<std::string> recent;
  int counts[kCategories] = {};
  std::string prevFocus;  // the window to give the focus back to
  // A row chosen: run at the start of the next draw (the palette is gone by then).
  bool pending = false;
  Action pendingAct;
  // A keymap command waiting for its editor's focus.
  std::string injectCmd;
  keys::Context injectCtx = keys::Context::Global;
  int injectWait = 0;
  // Dev requests (handled inside a frame).
  bool devDump = false, devState = false;
  std::string devRun;
  int devFrame = 0;
};
State S;

void addRow(std::vector<Entry>& rows, std::vector<Action>& acts, Entry e, Action act) {
  e.order = static_cast<int>(rows.size());
  rows.push_back(std::move(e));
  acts.push_back(std::move(act));
}

// N46-09: the Tracker's own screens and help are not Clips commands (the pattern editor would
// dock in the clip band).
// N47-13: nor Studio's song / pattern switch, its Back to the playlist, its playlist tools and the
// window keys of the windows above.
bool notClipsCommand(const char* id) {
  return std::strcmp(id, "view.patternEditor") == 0 || std::strcmp(id, "help.trackerKeys") == 0 || std::strcmp(id, "transport.songMode") == 0 ||
         std::strcmp(id, "view.backToPlaylist") == 0 || std::strcmp(id, "view.playlist") == 0 || std::strcmp(id, "view.channelRack") == 0 ||
         (std::strncmp(id, "playlist.tool", 13) == 0 && std::strcmp(id, "playlist.toolDraw") != 0) ||
         std::strncmp(id, "pattern.", 8) == 0;  // clips-audit (F3): Clips has clips, not patterns
}

void build(App& a) {
  std::vector<Entry> rows;
  std::vector<Action> acts;
  std::map<std::string, size_t> at;  // row id -> index
  std::set<std::string> usedCmds;
  std::vector<int> winRow(kWindowCount, -1);
  std::map<std::string, int> sameName;  // items of one menu that read the same ("Empty project" twice: a template of that name)
  std::vector<std::pair<size_t, std::string>> winCmds;  // window rows whose menu item runs a keymap command

  // 1. The menus, as drawn.
  std::vector<MenuRec> recs;
  walkMenus(a, recs);
  for (MenuRec& r : recs) {
    // A window's own menu item: the window row.
    int win = -1;
    for (int k = 0; k < kWindowCount && win < 0; ++k)
      if (r.labelEn == kWindows[k].menuEn || (r.cmd && kWindows[k].cmd && std::strcmp(r.cmd, kWindows[k].cmd) == 0)) win = k;
    if (win >= 0) {
      const WinDef& w = kWindows[win];
      const std::string id = std::string("win:") + rowName(w);
      if (winRow[static_cast<size_t>(win)] < 0) {
        Entry e;
        e.id = id;
        e.kind = Kind::Window;
        e.label = i18n::tr(rowLabel(w));
        e.labelEn = rowLabel(w);
        e.path = join(r.shown, kSep);
        e.pathEn = join(r.en, kSep);
        if (w.cmd) {
          e.commandId = w.cmd;
          if (const char* l = keys::label(w.cmd)) e.shortcut = l;
        } else if (w.flag == &App::showSettings) {  // K-314 (C-09): the key its menu item shows, else the Settings key
          const char* l = keys::label("view.settings");
          e.shortcut = !r.shortcut.empty() ? r.shortcut : l ? l : "";
        }
        e.alias = r.labelShown;
        e.aliasEn = r.labelEn;
        e.hint = r.hint;
        Action act;
        act.act = w.flag ? Act::Window : Act::Picker;
        act.window = w.name;
        act.flag = w.flag;
        winRow[static_cast<size_t>(win)] = static_cast<int>(rows.size());
        at[id] = rows.size();
        addRow(rows, acts, std::move(e), std::move(act));
      }
      if (w.cmd) usedCmds.insert(w.cmd);
      if (r.cmd) usedCmds.insert(r.cmd);
      if (!w.cmd && r.cmd) {
        winCmds.push_back({static_cast<size_t>(winRow[static_cast<size_t>(win)]), r.cmd});
      }
      r.rowId = id;
      continue;
    }
    std::string id;
    if (r.cmd) {
      id = std::string("cmd:") + r.cmd;
    } else {
      id = "menu:" + join(r.en, "/") + "/" + r.labelEn;
      if (const int n = sameName[id]++; n > 0) id += "#" + std::to_string(n);
    }
    r.rowId = id;
    if (at.count(id)) continue;  // the same command in another menu: one row, where it is first found
    Entry e;
    e.id = id;
    e.kind = Kind::Command;
    e.label = r.labelShown;
    e.labelEn = r.labelEn;
    e.path = join(r.shown, kSep);
    e.pathEn = join(r.en, kSep);
    e.shortcut = r.shortcut;
    e.enabled = r.enabled;
    e.checked = r.selected;
    e.checkable = r.selected;
    e.hint = r.hint;
    if (r.cmd) {
      e.commandId = r.cmd;
      usedCmds.insert(r.cmd);
      if (const keys::Command* c = keys::findCommand(r.cmd)) {
        e.alias = i18n::tr(c->label);
        e.aliasEn = c->label;
      }
    }
    Action act;
    act.act = Act::Menu;
    act.root = r.root;
    act.raw = r.raw;
    act.label = r.label;
    act.occ = r.occ;
    at[id] = rows.size();
    addRow(rows, acts, std::move(e), std::move(act));
  }

  // CI-1118: a window's own item that runs a keymap command no other item runs (Smooth's and the
  // Tracker's Settings... on Cmd+,, where MIDI settings shows no key): the window row is the command's.
  std::set<std::string> winCmdTaken;
  for (const auto& [row, cmd] : winCmds) {
    if (!at.count("cmd:" + cmd) && rows[row].commandId.empty() && winCmdTaken.insert(cmd).second) {
      rows[row].commandId = cmd;
    }
  }

  // 2. The windows no menu item opened.
  // N47-13: Clips has no playlist, channel rack, pads or groove windows of Studio's (its grid and
  // arrangement are the main view; the clip band shows the notes): the palette doesn't offer them.
  const bool clips = layoutui::active() == layout::Preset::Live;
  for (int k = 0; k < kWindowCount; ++k) {
    if (winRow[static_cast<size_t>(k)] >= 0) continue;
    const WinDef& w = kWindows[k];
    if (clips && (std::strcmp(w.name, "Playlist") == 0 || std::strcmp(w.name, "Channel rack") == 0 || std::strcmp(w.name, "Live pads") == 0 ||
                  std::strcmp(w.name, "Groove editor") == 0))
      continue;
    Entry e;
    e.id = std::string("win:") + rowName(w);
    e.kind = Kind::Window;
    e.label = i18n::tr(rowLabel(w));
    e.labelEn = rowLabel(w);
    e.path = i18n::tr("Window");
    e.pathEn = "Window";
    if (w.cmd) {
      e.commandId = w.cmd;
      usedCmds.insert(w.cmd);
      if (const char* l = keys::label(w.cmd)) e.shortcut = l;
    } else if (w.flag == &App::showSettings) {
      // K-314 (C-09): the Settings key shows on its row (the key's own row stays the command's)
      if (const char* l = keys::label("view.settings")) {
        e.shortcut = l;
      }
    }
    Action act;
    act.act = w.flag ? Act::Window : Act::Picker;
    act.window = w.name;
    act.flag = w.flag;
    addRow(rows, acts, std::move(e), std::move(act));
  }
  // Each channel's instrument window and each effect's window.
  const Song& s = a.doc.song();
  for (const auto& c : s.channels) {
    const PluginInfo* p = findPlugin(c.plugin.type);
    Entry e;
    e.id = "win:chan:" + std::to_string(c.id);
    e.kind = Kind::Window;
    e.label = c.name;
    const char* home = clips ? i18n::N_("Tracks") : i18n::N_("Channel rack");  // clips-audit (F3): no rack in Clips
    e.path = std::string(i18n::tr(home)) + kSep + (p ? p->name : c.plugin.type);
    e.pathEn = std::string(home) + kSep + (p ? p->name : c.plugin.type);
    Action act;
    act.act = Act::Channel;
    act.obj = c.id;
    addRow(rows, acts, std::move(e), std::move(act));
  }
  for (size_t t = 0; t < s.mixer.size(); ++t)
    for (int k = 0; k < kEffectSlots; ++k) {
      const EffectSlot& slot = s.mixer[t].slots[static_cast<size_t>(k)];
      if (slot.plugin.empty()) continue;
      const PluginInfo* p = findPlugin(slot.plugin.type);
      Entry e;
      e.id = "win:fx:" + std::to_string(s.mixer[t].id) + ":" + std::to_string(k);
      e.kind = Kind::Window;
      e.label = p ? p->name : slot.plugin.type;
      e.path = std::string(i18n::tr("Mixer")) + kSep + mixerTrackName(s, t);
      e.pathEn = std::string("Mixer") + kSep + mixerTrackName(s, t);
      Action act;
      act.act = Act::Effect;
      act.obj = s.mixer[t].id;
      act.slot = k;
      addRow(rows, acts, std::move(e), std::move(act));
    }

  // 0.7.8: the Settings key shows on one row. A menu item that runs it (Studio's MIDI settings...,
  // Clips' General settings...) keeps it, as the menu shows it; else the Settings window's row has
  // it, and the keymap's own row for it (Tracker) is not listed beside.
  int settingsRow = -1;
  for (int k = 0; k < kWindowCount; ++k)
    if (kWindows[k].flag == &App::showSettings) settingsRow = winRow[static_cast<size_t>(k)];
  if (settingsRow < 0)
    for (size_t i = 0; i < rows.size(); ++i)
      if (rows[i].kind == Kind::Window && acts[i].flag == &App::showSettings) settingsRow = static_cast<int>(i);
  if (settingsRow >= 0) {
    Entry& w = rows[static_cast<size_t>(settingsRow)];
    if (auto it = at.find("cmd:view.settings"); it != at.end() && it->second != static_cast<size_t>(settingsRow) && !rows[it->second].shortcut.empty() &&
                                                rows[it->second].shortcut == w.shortcut)
      w.shortcut.clear();
  }
  auto settingsKeyShown = [&](const char* id) {
    if (settingsRow < 0 || std::strcmp(id, "view.settings") != 0) return false;
    const char* l = keys::label(id);
    return l && rows[static_cast<size_t>(settingsRow)].shortcut == l;
  };

  // 3. Keymap commands no menu item runs.
  ObjectId autoClip = kNoId, autoPattern = kNoId;
  ParamId autoTarget{};
  const bool autoOpen = automationEditorTarget(&autoClip, &autoPattern, &autoTarget);
  for (const keys::Command& c : keys::commands()) {
    if (usedCmds.count(c.id)) continue;
    if (clips && notClipsCommand(c.id)) continue;
    if (settingsKeyShown(c.id)) {  // the Settings window's row has its key (above), and is the command's row
      if (rows[static_cast<size_t>(settingsRow)].commandId.empty()) rows[static_cast<size_t>(settingsRow)].commandId = c.id;
      continue;
    }
    Entry e;
    e.id = std::string("cmd:") + c.id;
    e.kind = Kind::Command;
    e.label = i18n::tr(c.label);
    e.labelEn = c.label;
    const char* home = commandHomeEn(c);
    e.path = i18n::tr(home);
    e.pathEn = home;
    if (const char* l = keys::label(c.id)) e.shortcut = l;
    e.commandId = c.id;
    const std::string id = c.id;
    if (id == "playlist.uniqueCopy" || id == "playlist.cancelDrag" || id == "piano.cancelDrag") {
      e.enabled = false;
      e.hint = i18n::tr("Works while dragging");
    } else if (id == "rack.insertStep" || id == "rack.deleteStep") {
      e.enabled = false;
      e.hint = i18n::tr("Works with the pointer over a step");
    } else if (c.context == keys::Context::Automation && !autoOpen) {
      e.enabled = false;
      e.hint = i18n::tr("Open an automation clip first");
    }
    Action act;
    act.act = Act::Key;
    act.cmd = c.id;
    act.ctx = c.context;
    addRow(rows, acts, std::move(e), std::move(act));
  }

  // 4. Settings.
  std::vector<SetRec> sets;
  walkSettings(a, sets);
  for (const SetRec& r : sets) {
    Entry e = settingEntry(r);
    e.path = std::string(i18n::tr("Settings")) + kSep + e.path;
    e.pathEn = std::string("Settings") + kSep + e.pathEn;
    Action act;
    act.act = Act::Setting;
    act.page = r.page;
    act.label = r.label;
    if (at.count(e.id)) continue;
    at[e.id] = rows.size();
    addRow(rows, acts, std::move(e), std::move(act));
  }

  // 5. Plugins, as the plugin picker lists them.
  for (const PluginInfo* p : browserui::pickerPlugins(a)) {
    Entry e;
    e.id = "plug:" + p->type;
    if (at.count(e.id)) continue;
    e.kind = Kind::Plugin;
    e.label = p->name;
    const char* kindEn = p->kind == PluginKind::Generator ? i18n::N_("Instruments") : p->kind == PluginKind::Effect ? i18n::N_("Effects") : i18n::N_("Note effects");
    const std::string cat = p->category.empty() ? std::string("Other") : p->category;
    e.path = std::string(i18n::tr(kindEn)) + kSep + i18n::tr(cat.c_str());
    e.pathEn = std::string(kindEn) + kSep + cat;
    Action act;
    act.act = Act::Plugin;
    act.type = p->type;
    at[e.id] = rows.size();
    addRow(rows, acts, std::move(e), std::move(act));
  }

  S.rows = std::move(rows);
  S.acts = std::move(acts);
  S.menuRecs = std::move(recs);
  S.built = true;
  S.rankedQuery = "\x01";  // re-rank
}

// ------------------------------------------------------------- running ----
void runMenu(App& a, const Action& act) {
  const menutreeui::RunResult r = menutreeui::run(a, layoutui::menuStyle(a), act.root, act.raw, act.label, act.occ);
  if (r == menutreeui::RunResult::Gone) a.notify(i18n::trMessage("That menu item is no longer there"), true);
  else if (r == menutreeui::RunResult::Disabled) a.notify(i18n::trMessage("That menu item cannot run right now"), true);
}

void showWindow(App& a, bool App::*flag, const char* name) {
  // K-297 (round 8): in the Tracker a window that is one of the centre's pages comes to the front as
  // its page strip shows it (the pages are tabs without a tab bar: focus alone left it behind).
  if (name && layoutui::active() == layout::Preset::Tracker && std::strcmp(layout::windowHome(name, layout::Preset::Tracker).region, "tracker.pages") == 0 &&
      layout::windowHome(name, layout::Preset::Tracker).kind == layout::HomeKind::Dock) {
    trackerview::showPage(a, name);
    return;
  }
  if (flag) a.*flag = true;
  if (name) a.focusWindow = name;
}

void perform(App& a, const Action& act) {
  switch (act.act) {
    case Act::Menu: runMenu(a, act); break;
    case Act::Key: {
      if (act.ctx == keys::Context::Global) {
        keys::inject(act.cmd.c_str(), ImGui::GetFrameCount() + 1);
        break;
      }
      showWindow(a, contextFlag(act.ctx), contextWindow(act.ctx));
      S.injectCmd = act.cmd;
      S.injectCtx = act.ctx;
      S.injectWait = 8;
      break;
    }
    case Act::Window:
      if (act.flag == &App::showAbout) {
        trackerview::openAbout(a);  // K-329: the Tracker's own About there
      } else {
        showWindow(a, act.flag, act.window.c_str());
      }
      break;
    case Act::Picker:
      if (!browserui::pluginPickerOpen()) browserui::togglePluginPicker();
      break;
    case Act::Channel:
      // K-297 (round 8): an instrument window already open behind others comes to the front with the
      // keys (it stayed where it was, the keys in the main view).
      if (a.doc.song().channel(act.obj)) a.openChannelWindow(act.obj);
      break;
    case Act::Effect:
      if (a.doc.song().mixerTrack(act.obj)) {
        a.selMixer = act.obj;
        a.fxEditor = {act.obj, act.slot};
        if (layout::windowHome("###fxeditor", layoutui::active()).kind != layout::HomeKind::Host) a.focusWindow = "###fxeditor";  // K-297 (round 8): as above
      }
      break;
    case Act::Setting:
      openSetting(a, act.page, act.label);
      break;
    case Act::Plugin: browserui::pickerAdd(a, act.type); break;
  }
}

void closeNow() {
  if (!S.open) return;
  S.open = false;
  if (!S.prevFocus.empty()) ImGui::SetWindowFocus(S.prevFocus.c_str());
}

// K-256: pins (or unpins) a row: a command, a menu item or a window; it then shows on the bar and leads
// the empty list. Its English name is kept, so the pin reads right in any language.
void togglePinRow(App& a, int row) {
  if (row < 0 || row >= static_cast<int>(S.rows.size())) return;
  const Entry& e = S.rows[static_cast<size_t>(row)];
  if (!cmdpal::pinnableRow(e)) {
    a.notify(i18n::trMessage("Settings and plugins cannot be pinned"));
    return;
  }
  const bool was = toolbarui::isPinned(a, e.id);
  if (!toolbarui::togglePin(a, e.id, e.labelEn.empty() ? e.label : e.labelEn)) {
    a.notify(i18n::trMessage("The pinned list is full"), true);
    return;
  }
  S.rankedQuery = "\x01";  // re-rank with the new pins
  std::printf("palette pin %s %s\n", e.id.c_str(), was ? "off" : "on");
  std::fflush(stdout);
}

bool choose(App& a, int row) {
  if (row < 0 || row >= static_cast<int>(S.rows.size())) return false;
  const Entry& e = S.rows[static_cast<size_t>(row)];
  if (!e.enabled) return false;
  cmdpal::pushRecent(S.recent, e.id);
  a.settings.set("ui.paletteRecent", cmdpal::serializeRecent(S.recent));
  S.pending = true;
  S.pendingAct = S.acts[static_cast<size_t>(row)];
  closeNow();
  return true;
}

void tickInject() {
  if (S.injectCmd.empty()) return;
  if (keys::focusContext() == S.injectCtx || --S.injectWait <= 0) {
    keys::inject(S.injectCmd.c_str(), ImGui::GetFrameCount() + 1);
    S.injectCmd.clear();
  }
}

// ------------------------------------------------------------- ranking ----
void rerank() {
  const std::string q = S.query;
  // K-256: the pinned commands lead the empty list (Ctrl+Enter pins and unpins the selected row).
  const std::vector<std::string> pins = toolbarui::paletteFirst(app());
  if (q == S.rankedQuery && S.cat == S.rankedCat && pins == S.rankedPins) return;
  S.ranked = cmdpal::rank(S.rows, q, S.recent, S.cat == 0 ? -1 : S.cat - 1, pins);
  S.rankedPins = pins;
  // Counts per category for the tabs.
  std::fill(S.counts, S.counts + kCategories, 0);
  for (const auto& r : (S.cat == 0 ? S.ranked : cmdpal::rank(S.rows, q, S.recent, -1, pins))) {
    ++S.counts[0];
    ++S.counts[1 + static_cast<int>(S.rows[static_cast<size_t>(r.index)].kind)];
  }
  S.rankedQuery = q;
  S.rankedCat = S.cat;
  S.sel = 0;
  S.scrollToSel = true;
}

// --------------------------------------------------------------- drawing ----
ui::Icon iconFor(const Entry& e, const Action& act) {
  switch (e.kind) {
    case Kind::Window: return ui::Icon::WindowPopout;
    case Kind::Setting: return ui::Icon::Settings;
    case Kind::Plugin: return ui::Icon::Plug;
    default: return act.act == Act::Key ? ui::Icon::Keyboard : ui::Icon::ListBullets;
  }
}

// Keycaps of a shortcut, right-aligned at `right`; returns the left edge used.
float drawKeycaps(ImDrawList* dl, App& a, const std::string& shortcut, float right, float cy, bool dim) {
  if (shortcut.empty()) return right;
  const auto& P = pal();
  std::vector<std::string> parts;
  const keys::Chord c = keys::parse(shortcut);
  if (c.valid()) {
    if (c.mods & keys::kCtrl) parts.push_back("Ctrl");
    if (c.mods & keys::kCmd) parts.push_back("Cmd");
    if (c.mods & keys::kAlt) parts.push_back("Alt");
    if (c.mods & keys::kShift) parts.push_back("Shift");
    parts.push_back(keys::keyName(c.key));
  } else {
    // GitHub #79: a shortcut named as the keys say ("Ctrl+Ö", "Ctrl+/ (no key)"): its modifiers, then the rest.
    std::string rest = shortcut;
    for (bool more = true; more;) {
      more = false;
      for (const char* m : {"Ctrl+", "Cmd+", "Alt+", "Shift+"})
        if (rest.size() > std::strlen(m) && rest.compare(0, std::strlen(m), m) == 0) {
          parts.emplace_back(m, std::strlen(m) - 1);
          rest.erase(0, std::strlen(m));
          more = true;
        }
    }
    parts.push_back(rest);
  }
  const float fs = theme::kFontLabel, h = 18.0f, padX = 5.0f, gap = 3.0f;
  float x = right;
  for (size_t i = parts.size(); i-- > 0;) {
    const ImVec2 ts = a.fontMono->CalcTextSizeA(fs, 1e9f, 0.0f, parts[i].c_str());
    const float w = std::max(h, std::ceil(ts.x) + 2 * padX);
    const ImVec2 p0(std::round(x - w), std::round(cy - h * 0.5f)), p1(std::round(x), std::round(cy + h * 0.5f));
    dl->AddRectFilled(p0, p1, P.field, theme::kRadius);
    dl->AddRect(p0, p1, P.line, theme::kRadius);
    dl->AddText(a.fontMono, fs, ImVec2(std::round(p0.x + (w - ts.x) * 0.5f), std::round(cy - ts.y * 0.5f)), dim ? P.textFaint : P.textDim, parts[i].c_str());
    x = p0.x - gap;
  }
  return x + gap;
}

constexpr float kRowH = 32.0f, kHeadH = 26.0f, kPadX = 8.0f;

struct VItem {
  int ranked = -1;          // -1: a heading
  const char* head = nullptr;
  float y = 0, h = 0;
};

void drawPanel(App& a) {
  const auto& P = pal();
  ImGuiIO& io = ImGui::GetIO();
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  rerank();

  // Rows and headings (the empty query: Recent, then everything of the category).
  std::vector<VItem> items;
  float y = 0;
  const bool empty = S.query[0] == 0;
  bool anyRecent = false;
  for (size_t i = 0; i < S.ranked.size(); ++i) {
    const bool rec = S.ranked[i].recent;
    const bool pin = empty && S.ranked[i].pinned;  // K-256: the pinned commands, first
    if (pin && i == 0) {
      items.push_back({-1, i18n::tr("PINNED"), y, kHeadH});
      y += kHeadH;
      anyRecent = true;
    }
    if (empty && rec && (i == 0 || !S.ranked[i - 1].recent)) {
      items.push_back({-1, i18n::tr("RECENT"), y, kHeadH});
      y += kHeadH;
      anyRecent = true;
    }
    if (empty && anyRecent && !rec && !pin && i > 0 && (S.ranked[i - 1].recent || S.ranked[i - 1].pinned)) {
      items.push_back({-1, S.cat == 0 ? i18n::tr("EVERYTHING") : i18n::tr(cmdpal::kindName(static_cast<Kind>(S.cat - 1))), y, kHeadH});
      y += kHeadH;
    }
    items.push_back({static_cast<int>(i), nullptr, y, kRowH});
    y += kRowH;
  }
  const float contentH = y;

  // Geometry: 640 wide (less on narrow windows), the list at most 10 rows high.
  const float W = std::floor(std::min(640.0f, vp->WorkSize.x - 2 * theme::kS4));
  const float fieldH = 38.0f, tabsH = 26.0f, footH = 34.0f;
  const float chrome = theme::kS4 + fieldH + theme::kS3 + tabsH + theme::kS2 + 1 + 1 + footH;
  const float maxList = std::max(kRowH * 3, std::min(kRowH * 10 + kHeadH * 2, vp->WorkSize.y * 0.66f - chrome));
  const float listH = std::floor(std::max(kRowH * 3, std::min(maxList, std::max(contentH, kRowH * 3))));
  const float H = chrome + listH;
  const ImVec2 pos(std::floor(vp->WorkPos.x + (vp->WorkSize.x - W) * 0.5f),
                   std::floor(vp->WorkPos.y + std::max(56.0f, std::min((vp->WorkSize.y - H) * 0.24f, vp->WorkSize.y - H - 16))));

  // The scrim: the app dims behind the palette; a click on it closes the palette.
  ImGui::SetNextWindowPos(vp->Pos);
  ImGui::SetNextWindowSize(vp->Size);
  ImGui::SetNextWindowViewport(vp->ID);
  if (S.wantFocus) ImGui::SetNextWindowFocus();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::vec(IM_COL32(0, 0, 0, P.dark ? 92 : 56)));
  ImGui::Begin("##cmdpalette_scrim", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoNav |
                   ImGuiWindowFlags_NoMove);
  {
    // A soft shadow under the panel.
    ImDrawList* sdl = ImGui::GetWindowDrawList();
    for (int k = 1; k <= 6; ++k) {
      const float g = static_cast<float>(k) * 2.0f;
      sdl->AddRectFilled(ImVec2(pos.x - g, pos.y - g + 4), ImVec2(pos.x + W + g, pos.y + H + g + 6), IM_COL32(0, 0, 0, 16 - 2 * k), 10.0f + g);
    }
    if (!S.wantFocus && ImGui::IsWindowHovered() && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) closeNow();
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);
  if (!S.open) return;

  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(ImVec2(W, H));
  ImGui::SetNextWindowViewport(vp->ID);
  if (S.wantFocus) ImGui::SetNextWindowFocus();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::vec(theme::popupBg(P)));
  ImGui::PushStyleColor(ImGuiCol_Border, theme::vec(P.lineStrong));
  ImGui::Begin("##cmdpalette", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoNav |
                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(3);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 wp = ImGui::GetWindowPos();

  // ---- search field ----
  ImGui::SetCursorScreenPos(ImVec2(wp.x + theme::kS4, wp.y + theme::kS4));
  {
    const ImVec2 fp = ImGui::GetCursorScreenPos();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(36.0f, std::floor((fieldH - ImGui::GetFontSize()) * 0.5f)));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
    ImGui::SetNextItemWidth(W - 2 * theme::kS4);
    if (S.wantFocus || (!ImGui::IsAnyItemActive() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))) ImGui::SetKeyboardFocusHere();
    ImGui::InputTextWithHint("##cmdq", i18n::tr("Search commands, menus, windows, settings and plugins"), S.query, sizeof S.query);
    ImGui::PopStyleVar(2);
    ui::drawIcon(dl, ui::Icon::Search, ImVec2(fp.x + 18, fp.y + fieldH * 0.5f), 14, P.textDim);
    // "Esc" at the field's right end.
    drawKeycaps(dl, a, "Esc", fp.x + W - 2 * theme::kS4 - 10, fp.y + fieldH * 0.5f, true);
  }

  // ---- categories ----
  ImGui::SetCursorScreenPos(ImVec2(wp.x + theme::kS4, wp.y + theme::kS4 + fieldH + theme::kS3));
  {
    static std::string labelText[kCategories];
    static const char* labels[kCategories];
    const char* names[kCategories] = {i18n::N_("All"), cmdpal::kindName(Kind::Command), cmdpal::kindName(Kind::Window), cmdpal::kindName(Kind::Setting),
                                      cmdpal::kindName(Kind::Plugin)};
    for (int i = 0; i < kCategories; ++i) {
      labelText[i] = names[i];
      labels[i] = labelText[i].c_str();
    }
    // Matches in each category, right-aligned, when the categories leave room for it (long
    // translations: the categories share the whole width and the count goes).
    char buf[64];
    std::snprintf(buf, sizeof buf, i18n::tr("%d found"), S.counts[S.cat]);
    const ImVec2 ts = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0.0f, buf);
    float segW = 0.0f;
    for (int i = 0; i < kCategories; ++i) segW = std::max(segW, ImGui::CalcTextSize(i18n::tr(labels[i])).x + ImGui::GetStyle().FramePadding.x * 2);
    const float avail = W - theme::kS4 * 2;
    const bool showCount = segW * kCategories + 4 + theme::kS4 + ts.x <= avail;
    if (segW * kCategories + 4 > avail) segW = std::floor((avail - 4) / kCategories);
    int cat = S.cat;
    if (ui::Segmented("##cmdcat", labels, kCategories, &cat, segW, tabsH)) S.cat = cat;
    if (showCount) {
      const float ty = wp.y + theme::kS4 + fieldH + theme::kS3 + (tabsH - ts.y) * 0.5f;
      dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(std::round(wp.x + W - theme::kS4 - ts.x), std::round(ty)), P.textFaint, buf);
    }
  }

  // ---- keys ----
  const int n = static_cast<int>(S.ranked.size());
  const bool typing = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  if (typing && !S.wantFocus) {
    const int page = std::max(1, static_cast<int>(listH / kRowH) - 1);
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) S.sel = std::min(n - 1, S.sel + 1), S.scrollToSel = true;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) S.sel = std::max(0, S.sel - 1), S.scrollToSel = true;
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown, true)) S.sel = std::min(n - 1, S.sel + page), S.scrollToSel = true;
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp, true)) S.sel = std::max(0, S.sel - page), S.scrollToSel = true;
    if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) S.cat = (S.cat + (io.KeyShift ? kCategories - 1 : 1)) % kCategories;
    const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
    if (enter && (io.KeyCtrl || io.KeySuper) && S.sel >= 0 && S.sel < n) {
      togglePinRow(a, S.ranked[static_cast<size_t>(S.sel)].index);  // K-256: Ctrl+Enter pins (or unpins) it
    } else if (enter && S.sel >= 0 && S.sel < n) {
      choose(a, S.ranked[static_cast<size_t>(S.sel)].index);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
      keys::claimEscape();
      closeNow();
    }
    const bool cmd = io.KeyCtrl || io.KeySuper;
    if (S.open && ImGui::GetFrameCount() > S.openFrame + 1 && cmd &&
        (ImGui::IsKeyPressed(ImGuiKey_K, false) || (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_P, false))))
      closeNow();
  }
  if (n > 0) S.sel = std::clamp(S.sel, 0, n - 1);

  // ---- rows ----
  const float listTop = wp.y + theme::kS4 + fieldH + theme::kS3 + tabsH + theme::kS2;
  dl->AddLine(ImVec2(wp.x + 1, listTop), ImVec2(wp.x + W - 1, listTop), P.line);
  ImGui::SetCursorScreenPos(ImVec2(wp.x, listTop + 1));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(0));
  ImGui::BeginChild("##cmdrows", ImVec2(W, listH), ImGuiChildFlags_None, ImGuiWindowFlags_NoNav);
  {
    ImDrawList* rl = ImGui::GetWindowDrawList();
    const ImVec2 cp = ImGui::GetCursorScreenPos();
    const float rowW = W - 2 * kPadX;
    const float scrollY = ImGui::GetScrollY();
    if (S.scrollToSel && S.sel >= 0) {
      for (const VItem& it : items)
        if (it.ranked == S.sel) {
          float top = it.y, bot = it.y + it.h;
          if (S.sel == 0) top = 0;  // the first row shows its heading too
          if (top < scrollY) ImGui::SetScrollY(top);
          else if (bot > scrollY + listH) ImGui::SetScrollY(bot - listH);
        }
      S.scrollToSel = false;
    }
    ImGui::Dummy(ImVec2(W, std::max(contentH, 1.0f)));
    const bool hoverList = ImGui::IsWindowHovered();
    const bool moved = io.MouseDelta.x != 0 || io.MouseDelta.y != 0;
    for (const VItem& it : items) {
      if (it.y + it.h < scrollY || it.y > scrollY + listH) continue;
      const ImVec2 r0(cp.x + kPadX, cp.y + it.y), r1(cp.x + kPadX + rowW, cp.y + it.y + it.h);
      if (it.ranked < 0) {
        rl->AddText(a.fontMono, theme::kFontLabel, ImVec2(r0.x + 10, std::round(r1.y - theme::kFontLabel - 6)), P.textFaint, it.head);
        continue;
      }
      const cmdpal::Ranked& rk = S.ranked[static_cast<size_t>(it.ranked)];
      const Entry& e = S.rows[static_cast<size_t>(rk.index)];
      const bool hov = hoverList && ImGui::IsMouseHoveringRect(r0, r1);
      if (hov && moved) S.sel = it.ranked;
      const bool sel = it.ranked == S.sel;
      if (sel) {
        rl->AddRectFilled(r0, r1, P.surface700, 6.0f);
        rl->AddRectFilled(ImVec2(r0.x, r0.y + 7), ImVec2(r0.x + 2, r1.y - 7), P.accent, 1.0f);
      } else if (hov) {
        rl->AddRectFilled(r0, r1, P.surface800, 6.0f);
      }
      const float cy = std::round((r0.y + r1.y) * 0.5f);
      // K-256: the pin column at the right end: a star, lit while pinned, shown on the hovered or selected
      // row too; a click on it pins or unpins (a click elsewhere runs the row).
      const bool canPin = cmdpal::pinnableRow(e);
      const bool pinnedRow = canPin && toolbarui::isPinned(a, e.id);
      const ImVec2 star(r1.x - 18, cy);
      const bool overStar = canPin && hov && std::fabs(io.MousePos.x - star.x) <= 11;
      if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (overStar) togglePinRow(a, rk.index);
        else choose(a, rk.index);
      }
      if (canPin && (pinnedRow || hov || sel))
        ui::drawIcon(rl, pinnedRow ? ui::Icon::StarFilled : ui::Icon::Star, star, 12, pinnedRow ? P.hot : overStar ? P.text : P.textFaint);
      if (overStar) ImGui::SetTooltip("%s", pinnedRow ? i18n::tr("Unpin (Ctrl+Enter)") : i18n::tr("Pin to the bar and the top of this list (Ctrl+Enter)"));
      const ImU32 main = e.enabled ? P.text : P.textFaint;
      {
        // K-450: a plugin row shows the plugin's own icon (an installed plugin: the plug glyph).
        const Action& act = S.acts[static_cast<size_t>(rk.index)];
        const bool plug = e.kind == Kind::Plugin;
        if (!plug || !ui::drawPluginIcon(rl, act.type, ImVec2(r0.x + 18, cy), 16, ui::PluginIconSurface::Palette, e.enabled ? 1.0f : 0.5f)) {
          if (plug) ui::notePluginIconFallback(act.type, ui::PluginIconSurface::Palette);
          ui::drawIcon(rl, iconFor(e, act), ImVec2(r0.x + 18, cy), 14, e.enabled ? (sel ? P.text : P.textDim) : P.textFaint);
        }
      }
      // Right side: on / off state, then the shortcut.
      float right = r1.x - 10 - (canPin ? 22.0f : 0.0f);
      right = drawKeycaps(rl, a, e.shortcut, right, cy, !e.enabled);
      if (!e.shortcut.empty()) right -= theme::kS2;
      if (e.checked) {
        ui::drawIcon(rl, ui::Icon::Check, ImVec2(right - 8, cy), 12, e.enabled ? P.accent : P.textFaint);
        right -= 16 + theme::kS1;
      }
      // Label, then where it lives (or why it cannot run).
      const float lx = r0.x + 36;
      const float room = std::max(40.0f, right - lx - theme::kS2);
      const float fs = ImGui::GetFontSize();
      const float labelW = std::min(ImGui::CalcTextSize(e.label.c_str()).x, room * (e.path.empty() ? 1.0f : 0.62f));
      drawMatched(rl, ImVec2(lx, std::round(cy - fs * 0.5f) - 1), labelW + 1, e.label, rk.hits, main, e.enabled ? P.accent : P.textDim);
      const std::string sub = !e.enabled && !e.hint.empty() ? e.hint : e.path;
      if (!sub.empty()) {
        const float sx = lx + labelW + theme::kS3;
        const float subW = right - sx - theme::kS2;
        if (subW > 24)
          theme::textEllipsis(rl, ImGui::GetFont(), theme::kFontCaption, ImVec2(sx, std::round(cy - theme::kFontCaption * 0.5f) - 1), subW,
                              e.enabled ? P.textFaint : theme::mix(P.textFaint, P.danger, 0.25f), sub.c_str());
      }
      if (hov && !e.hint.empty() && e.enabled) app().setHint(e.hint);
    }
    if (n == 0) {
      const char* t = i18n::tr("Nothing matches");
      const char* b = i18n::tr("Try fewer letters, or another category (Tab)");
      const ImVec2 ts = ImGui::CalcTextSize(t);
      const float ty = cp.y + listH * 0.5f - 18;
      rl->AddText(ImVec2(std::round(cp.x + (W - ts.x) * 0.5f), std::round(ty)), P.textDim, t);
      const ImVec2 bs = ImGui::GetFont()->CalcTextSizeA(theme::kFontCaption, 1e9f, 0.0f, b);
      rl->AddText(ImGui::GetFont(), theme::kFontCaption, ImVec2(std::round(cp.x + (W - bs.x) * 0.5f), std::round(ty + 24)), P.textFaint, b);
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);

  // ---- footer: the keys ----
  const float footTop = listTop + 1 + listH;
  dl = ImGui::GetWindowDrawList();
  dl->AddLine(ImVec2(wp.x + 1, footTop), ImVec2(wp.x + W - 1, footTop), P.line);
  {
    const float cy = std::round(footTop + footH * 0.5f);
    float x = wp.x + theme::kS4;
    auto hintAt = [&](const char* keysText, const char* what) {
      // keycaps left to right
      std::vector<std::string> caps;
      std::string cur;
      for (const char* c = keysText; *c; ++c) {
        if (*c == ' ') {
          if (!cur.empty()) caps.push_back(cur);
          cur.clear();
        } else {
          cur += *c;
        }
      }
      if (!cur.empty()) caps.push_back(cur);
      for (const std::string& k : caps) {
        const ImVec2 ts = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0.0f, k.c_str());
        const float w = std::max(18.0f, std::ceil(ts.x) + 10);
        drawKeycaps(dl, a, k, x + w, cy, true);
        x += w + 3;
      }
      x += 3;
      const ImVec2 ws = ImGui::GetFont()->CalcTextSizeA(theme::kFontCaption, 1e9f, 0.0f, what);
      dl->AddText(ImGui::GetFont(), theme::kFontCaption, ImVec2(x, std::round(cy - theme::kFontCaption * 0.5f) - 1), P.textFaint, what);
      x += ws.x + theme::kS4;
    };
    hintAt("Up Down", i18n::tr("Move"));
    hintAt("Enter", i18n::tr("Run"));
    hintAt("Tab", i18n::tr("Category"));
    hintAt("Ctrl Enter", i18n::tr("Pin"));  // K-256
    // The selected row's own description, right-aligned when it fits.
    if (S.sel >= 0 && S.sel < n) {
      const Entry& e = S.rows[static_cast<size_t>(S.ranked[static_cast<size_t>(S.sel)].index)];
      const char* what = e.kind == Kind::Window     ? i18n::tr("Opens the window")
                         : e.kind == Kind::Setting  ? i18n::tr("Opens Settings at it")
                         : e.kind == Kind::Plugin   ? i18n::tr("Adds it")
                         : e.enabled                ? i18n::tr("Runs it")
                                                    : i18n::tr("Not available now");
      const ImVec2 ws = ImGui::GetFont()->CalcTextSizeA(theme::kFontCaption, 1e9f, 0.0f, what);
      const float wx = wp.x + W - theme::kS4 - ws.x;
      if (wx > x) dl->AddText(ImGui::GetFont(), theme::kFontCaption, ImVec2(std::round(wx), std::round(cy - theme::kFontCaption * 0.5f) - 1), P.textDim, what);
    }
  }
  // A click elsewhere (another window took the focus): close.
  if (!S.wantFocus && ImGui::GetFrameCount() > S.openFrame + 2 && !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
      ImGui::GetTopMostPopupModal() == nullptr)
    closeNow();
  ImGui::End();
  S.wantFocus = false;
}

void devDump(App& a, int frame) {
  std::printf("PALETTE BEGIN frame %d layout %s rows %zu\n", frame, layout::id(layoutui::menuStyle(a)), S.rows.size());
  static const char* kinds[] = {"command", "window", "setting", "plugin"};
  for (const Entry& e : S.rows)
    std::printf("ROW\t%s\t%s\t%s\t%d\t%s\t%s\t%s\t%s\n", kinds[static_cast<int>(e.kind)], e.id.c_str(), e.commandId.empty() ? "-" : e.commandId.c_str(),
                e.enabled ? 1 : 0, e.label.c_str(), e.labelEn.empty() ? e.label.c_str() : e.labelEn.c_str(), e.path.c_str(), e.shortcut.c_str());
  for (const MenuRec& r : S.menuRecs) std::printf("MENU\t%s\t%s\t%s\t%d\t%s\n", r.rowId.c_str(), join(r.en, " > ").c_str(), r.labelEn.c_str(), r.occ, r.label.c_str());
  // (the commands the palette lists: Clips leaves out the ones that are not its own, N46-09 / N47-13)
  const bool clips = layoutui::active() == layout::Preset::Live;
  for (const keys::Command& c : keys::commands())
    if (!clips || !notClipsCommand(c.id)) std::printf("KEYCMD\t%s\n", c.id);
  std::printf("PALETTE END\n");
  std::fflush(stdout);
}

void devStateLine(App& a, int frame) {
  std::string top;
  for (size_t i = 0; i < S.ranked.size() && i < 5; ++i) top += (i ? " ;; " : "") + S.rows[static_cast<size_t>(S.ranked[i].index)].id;
  std::string recentLine;  // one per line in the setting, " ;; " between them here
  for (size_t i = 0; i < S.recent.size(); ++i) recentLine += (i ? " ;; " : "") + S.recent[i];
  const std::string sel = S.sel >= 0 && S.sel < static_cast<int>(S.ranked.size()) ? S.rows[static_cast<size_t>(S.ranked[static_cast<size_t>(S.sel)].index)].id : "-";
  std::printf("palette frame %d: open %d cat %d query [%s] sel %s top %s recent %s | metronome %d mixer %d settings %d highlight [%s] position %lld channels %zu\n",
              frame, S.open ? 1 : 0, S.cat, S.query, sel.c_str(), top.empty() ? "-" : top.c_str(),
              S.recent.empty() ? "-" : recentLine.c_str(), a.metronome ? 1 : 0, a.showMixer ? 1 : 0, a.showSettings ? 1 : 0,
              gHi.label.c_str(), static_cast<long long>(a.engine.position()), a.doc.song().channels.size());
  std::fflush(stdout);
}

}  // namespace

// ------------------------------------------------------------- public ----
SkipRows::SkipRows() { ++gSkip; }
SkipRows::~SkipRows() { --gSkip; }
bool skippingRows() { return gSkip > 0; }

namespace {

void takeHint(const char* text) { menutreeui::noteHint(text); }

void takeSection(const char* captionEn) {
  if (gSet.on) gSet.section = captionEn ? captionEn : "";
}

void takeFormLabel(const char* shown) {
  if (gSet.on) {
    addSetting(shown);
    return;
  }
  if (shown && isLit() && cmdpal::stripId(shown) == gHi.label && inSettingsWindow()) {
    const ImVec2 c = ImGui::GetCursorScreenPos();
    const ImGuiWindow* w = ImGui::GetCurrentWindow();
    lightRow(ImVec2(c.x - 8, c.y - 3), ImVec2(w->WorkRect.Max.x + 4, c.y + ImGui::GetFrameHeight() + 3));
  }
}

// The shared widgets reach these through detail:: (header-only, no link to this file).
const struct NoteTakers {
  NoteTakers() {
    detail::hintFn = takeHint;
    detail::sectionFn = takeSection;
    detail::formLabelFn = takeFormLabel;
  }
} gNoteTakers;

}  // namespace

void settingRows(App& a, std::vector<Entry>& rows, std::vector<int>& pages) {
  std::vector<SetRec> sets;
  walkSettings(a, sets);
  noteLitSetting();
  // The Shortcuts page's own rows are commands: one row opens the page.
  for (int p = 0; p < settingsPageCount(); ++p) {
    if (std::strcmp(settingsPageNameEn(p), "Shortcuts") != 0) continue;
    const char* what = i18n::N_("Every keyboard shortcut: search, change, reset");
    sets.push_back({p, i18n::tr(what), what, ""});
  }
  rows.clear();
  pages.clear();
  for (const SetRec& r : sets) {
    rows.push_back(settingEntry(r));
    rows.back().order = static_cast<int>(pages.size());
    pages.push_back(r.page);
  }
}

void openSetting(App& a, int page, const std::string& label) {
  a.showSettings = true;
  a.settingsTab = page;
  a.focusWindow = "Settings";
  gHi = Highlight{label, page, ImGui::GetTime() + 3.2, false, &a};
}

void noteLitSetting() {
  const bool lit = isLit();
  if (!lit && gHi.owner == &app()) gHi.label.clear();
  detail::noting = lit;
  imhook::setInfoHook(lit ? infoHook : nullptr);
}

bool available() { return gDrawn; }

void drawMatched(ImDrawList* dl, ImVec2 pos, float maxW, const std::string& text, const std::vector<int>& hits, unsigned int col, unsigned int hitCol) {
  ImFont* font = ImGui::GetFont();
  const float fs = ImGui::GetFontSize();
  const char* shown = theme::fitText(text.c_str(), maxW);
  const std::string t = shown;
  const bool cut = t != text;
  std::vector<bool> lit(t.size(), false);
  if (!cut)
    for (int h : hits)
      if (h >= 0 && h < static_cast<int>(t.size())) lit[static_cast<size_t>(h)] = true;
  // A UTF-8 character is lit or not as a whole (its lead byte decides).
  for (size_t i = 1; i < t.size(); ++i)
    if ((static_cast<unsigned char>(t[i]) & 0xC0) == 0x80) lit[i] = lit[i - 1];
  float x = pos.x;
  size_t i = 0;
  while (i < t.size()) {
    size_t j = i;
    while (j < t.size() && lit[j] == lit[i]) ++j;
    const char* b = t.c_str() + i;
    const char* e = t.c_str() + j;
    dl->AddText(font, fs, ImVec2(x, pos.y), lit[i] ? hitCol : col, b, e);
    x += font->CalcTextSizeA(fs, 1e9f, 0.0f, b, e).x;
    i = j;
  }
}

void open(App& a) {
  if (S.open) return;
  S.open = true;
  S.wantFocus = true;
  S.needBuild = true;
  S.openFrame = ImGui::GetFrameCount();
  S.query[0] = 0;
  S.cat = 0;
  S.sel = 0;
  S.recent = cmdpal::parseRecent(a.settings.getString("ui.paletteRecent"));
  S.rankedQuery = "\x01";
  S.prevFocus.clear();
  if (ImGuiWindow* nw = GImGui->NavWindow) S.prevFocus = nw->RootWindow ? nw->RootWindow->Name : nw->Name;
  // Opened from a plugin's window (Ctrl+K typed into its interface reaches Gridline as a shortcut): the
  // palette is typed into, so the keyboard comes to the main window with it.
  hostedui::keyboardToMainWindow();
}

void close() { closeNow(); }

void toggle(App& a) {
  if (S.open) closeNow();
  else open(a);
}

bool isOpen() { return S.open; }

std::vector<CommandInfo> commandList(App& a) {
  build(a);
  std::vector<CommandInfo> out;
  out.reserve(S.rows.size());
  for (const Entry& e : S.rows) out.push_back({e.id, e.label, e.path, e.shortcut, e.enabled, e.kind, e.hint, e.checkable, e.checked});
  return out;
}

bool runNow(App& a, const std::string& id, bool& queued, std::string& err) {
  build(a);
  queued = false;
  for (size_t i = 0; i < S.rows.size(); ++i) {
    if (S.rows[i].id != id) continue;
    if (!S.rows[i].enabled) {
      err = "\"" + S.rows[i].labelEn + "\" cannot run now" + (S.rows[i].hint.empty() ? "" : ": " + S.rows[i].hint);
      return false;
    }
    const Action act = S.acts[i];
    queued = act.act == Act::Key;
    perform(a, act);
    return true;
  }
  err = "no command \"" + id + "\"";
  return false;
}

std::vector<WindowState> windowList(App& a) {
  std::vector<WindowState> v;
  for (const WinDef& w : kWindows)
    v.push_back({rowName(w), w.flag ? a.*(w.flag) : browserui::pluginPickerOpen()});
  return v;
}

bool setWindowOpen(App& a, const std::string& name, bool open, std::string& err) {
  for (const WinDef& w : kWindows) {
    if (cmdpal::lower(name) != cmdpal::lower(rowName(w)) && cmdpal::lower(name) != cmdpal::lower(rowLabel(w))) continue;
    if (!w.flag) {
      if (browserui::pluginPickerOpen() != open) browserui::togglePluginPicker();
      return true;
    }
    if (open) showWindow(a, w.flag, w.name);
    else a.*(w.flag) = false;
    return true;
  }
  std::string names;
  for (const WinDef& w : kWindows) names += (names.empty() ? "" : ", ") + std::string(rowName(w));
  err = "no window \"" + name + "\" (" + names + ")";
  return false;
}

bool runFresh(App& a, const std::string& id) {
  build(a);
  return run(a, id);
}

bool run(App& a, const std::string& id) {
  if (!S.built) build(a);
  for (size_t i = 0; i < S.rows.size(); ++i)
    if (S.rows[i].id == id) {
      if (!S.rows[i].enabled) return false;
      S.pending = true;
      S.pendingAct = S.acts[i];
      return true;
    }
  return false;
}

void draw(App& a) {
  // Lit settings rows and walks need the widget notes; nothing else does.
  gDrawn = true;
  noteLitSetting();

  if (S.pending) {
    S.pending = false;
    perform(a, S.pendingAct);
  }
  tickInject();

  if (S.open && S.needBuild) {
    build(a);
    S.needBuild = false;
  }
  if (S.devDump || !S.devRun.empty()) {
    if (!S.built) build(a);
    if (S.devDump) devDump(a, S.devFrame);
    if (!S.devRun.empty() && !run(a, S.devRun)) {
      std::printf("palette frame %d: no row %s to run\n", S.devFrame, S.devRun.c_str());
      std::fflush(stdout);
    }
    S.devDump = false;
    S.devRun.clear();
  }
  if (!S.devPin.empty()) {  // K-256 dev
    if (!S.built) build(a);
    rerank();
    int row = -1;
    if (S.devPin == "-") {
      if (S.sel >= 0 && S.sel < static_cast<int>(S.ranked.size())) row = S.ranked[static_cast<size_t>(S.sel)].index;
    } else {
      for (size_t i = 0; i < S.rows.size(); ++i)
        if (S.rows[i].id == S.devPin) row = static_cast<int>(i);
    }
    if (row >= 0) togglePinRow(a, row);
    else std::printf("palette pin %s missing\n", S.devPin.c_str()), std::fflush(stdout);
    S.devPin.clear();
  }
  noteLitSetting();
  if (S.open) drawPanel(a);
  if (S.devState) {
    rerank();
    devStateLine(a, S.devFrame);
    S.devState = false;
  }
  if (!S.open) S.wantFocus = false;
}

bool devCommand(App& a, const std::vector<std::string>& args, int frame) {
  if (args.empty()) return false;
  const std::string& c = args[0];
  S.devFrame = frame;
  if (c == "open") open(a);
  else if (c == "close") closeNow();
  else if (c == "dump") S.devDump = true;
  else if (c == "state") S.devState = true;
  else if (c == "run" && args.size() > 1) {  // ids may hold spaces
    S.devRun.clear();
    for (size_t i = 1; i < args.size(); ++i) S.devRun += (i > 1 ? " " : "") + args[i];
  }
  else if (c == "cat" && args.size() > 1) S.cat = std::clamp(std::atoi(args[1].c_str()), 0, kCategories - 1);
  else if (c == "pin") {  // K-256: "palette pin" (the selected row, as Ctrl+Enter) or "palette pin <row id>"
    S.devPin = "-";
    if (args.size() > 1) {
      S.devPin.clear();
      for (size_t i = 1; i < args.size(); ++i) S.devPin += (i > 1 ? " " : "") + args[i];
    }
  }
  else return false;
  return true;
}

}  // namespace gl::cmdpalette
