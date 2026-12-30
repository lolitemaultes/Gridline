// Gridline — browser: current project, recent files, plugin database, preset
// libraries (plugin / channel / mixer), FL Studio's shipped content read in
// place (packs, impulses, scores, demo projects), Gridline's own content
// folders and user folders. Smart search over everything (type: tag: bpm:
// key: len:), sample preview with tempo sync, waveform + file info panel,
// tags, drag & drop to every window (BrowserUi.h).
#include <algorithm>
#include <iterator>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "GrooveUi.h"
#include "LfoUi.h"
#include "StageView.h"
#include "../core/Macros.h"
#include "../core/MixerOps.h"
#include "../core/StageRoomOps.h"
#include "ContextMenus.h"
#include <functional>
#include "CollabUi.h"
#include "DrumKitUi.h"
#include "../core/HydrogenKit.h"
#include "../core/I18n.h"
#include "../core/PatternAutomation.h"
#include "Keys.h"
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/Presets.h"
#include "../core/FileOps.h"
#include "../core/ProjectInterop.h"
#include "../host/HostedPlugins.h"
#include "../host/PluginGroups.h"
#include "../host/PluginPrefs.h"
#include "../host/PluginScan.h"
#include "App.h"
#include "AudioRecordUi.h"
#include "AutomationEditor.h"
#include "BrowserUi.h"
#include "PluginIcons.h"
#include "../core/RemoteFs.h"
#include "StemsUi.h"
#include "ExternalDragUi.h"
#include "HostedUi.h"
#include "LiveLook.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "Theme.h"
#include "TrackerLook.h"
#include "TrackerPages.h"
#include "TrackerView.h"
#include "UrlImportUi.h"
#include "Widgets.h"
#include "Windows.h"
#include "../core/Platform.h"
#include "../packs/PacksUi.h"
#include "../packs/samplers/patchplayer.h"
#include "../core/SafeFs.h"
#include "../core/TrackModes.h"
#include "../core/BrowserTabs.h"
#include "../core/BrowserHidden.h"

namespace gl {

using theme::pal;
namespace fs = std::filesystem;
namespace role = theme::role;
using browse::Kind;

namespace {

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

// ------------------------------------------------------------ directories

struct DirCache {
  std::vector<fs::path> dirs, files;
  double stamp = -1;
  std::shared_ptr<const remotefs::Listing> from;  // K-42: on a web drive: the listing this was made from
  bool pending = false;                           // and none has arrived yet
};
std::map<std::string, DirCache> dirCache;

const DirCache& listDir(const fs::path& dir, double now) {
  DirCache& d = dirCache[dir.string()];
  auto byNameOf = [](const fs::path& a, const fs::path& b) { return lower(a.filename().string()) < lower(b.filename().string()); };
  if (remotefs::isRemote(dir.string())) {  // K-42: a folder on a web drive is read off the interface thread
    const remotefs::DirState st = remotefs::listAsync(dir.string(), 30.0);
    d.pending = st.pending && !st.listing;
    if (st.listing && st.listing != d.from) {
      d = DirCache{};
      d.from = st.listing;
      d.stamp = now;
      for (const auto& e : st.listing->entries) {
        if (e.isDir) d.dirs.push_back(dir / fs::u8path(e.name));
        else if (browse::listable(browse::kindOf(e.name))) d.files.push_back(dir / fs::u8path(e.name));
      }
      std::sort(d.dirs.begin(), d.dirs.end(), byNameOf);
      std::sort(d.files.begin(), d.files.end(), byNameOf);
    }
    return d;
  }
  if (d.stamp >= 0 && now - d.stamp < 3.0) return d;
  d = DirCache{};
  d.stamp = now;
  std::error_code ec;
  for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
    std::string name = it->path().filename().string();
    if (name.empty() || name[0] == '.') continue;
    std::error_code e2;
    if (it->is_directory(e2))
      d.dirs.push_back(it->path());
    else if (browse::listable(browse::kindOf(it->path().string())))
      d.files.push_back(it->path());
  }
  auto byName = [](const fs::path& a, const fs::path& b) { return lower(a.filename().string()) < lower(b.filename().string()); };
  std::sort(d.dirs.begin(), d.dirs.end(), byName);
  std::sort(d.files.begin(), d.files.end(), byName);
  return d;
}

// fs::is_directory for paths the browser checks every frame (one stat call
// each): cached for a few seconds like the listings (J-25).
struct DirFlag {
  bool dir = false;
  double stamp = -1;
};
std::map<std::string, DirFlag> dirFlags;

bool isDirCached(const fs::path& dir, double now) {
  if (remotefs::isRemote(dir.string())) {  // K-42: asked off the interface thread; a folder until it says otherwise
    const remotefs::Probe p = remotefs::probe(dir.string(), 30.0);
    return !p.known || p.isDir;
  }
  DirFlag& e = dirFlags[dir.string()];
  if (e.stamp < 0 || now - e.stamp >= 3.0) {
    std::error_code ec;
    e.dir = fs::is_directory(dir, ec);
    e.stamp = now;
  }
  return e.dir;
}

std::vector<std::string> folders;
bool foldersLoaded = false;

void loadFolders(App& a) {
  if (foldersLoaded) return;
  foldersLoaded = true;
  std::ifstream in(fs::path(a.configDir()) / "browser-folders.txt");
  for (std::string l; std::getline(in, l);)
    if (!l.empty()) folders.push_back(l);
  if (folders.empty()) {
    const char* h = gl::platform::homeEnv();
    std::string home = h ? h : ".";
    for (const char* sub : {"Music", "Documents", "Downloads"})
      if (safefs::isDirAt(fs::path(home) / sub)) folders.push_back((fs::path(home) / sub).string());
  }
}
void saveFolders(App& a) {
  std::error_code ec;
  fs::create_directories(a.configDir(), ec);
  std::ofstream out(fs::path(a.configDir()) / "browser-folders.txt");
  for (const auto& f : folders) out << f << "\n";
}

// GitHub #58: folders the user hid (core/BrowserHidden.h), saved per user in
// <config>/browser-hidden.txt. With Show hidden (the eye in the header) they show dimmed with an
// eye-off mark, and are shown again from their menu or with a click on the mark.
browse::HiddenFolders hiddenDirs;
bool hiddenLoaded = false;
bool showHidden = false;  // this session only: hidden folders stay hidden at the next start
fs::path hiddenFile(App& a) { return fs::path(a.configDir()) / "browser-hidden.txt"; }
void loadHidden(App& a) {
  if (hiddenLoaded) return;
  hiddenLoaded = true;
  std::ifstream in(hiddenFile(a), std::ios::binary);
  if (!in) return;
  hiddenDirs = browse::HiddenFolders::fromText(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
}
void saveHidden(App& a) {
  std::error_code ec;
  fs::create_directories(a.configDir(), ec);
  std::ofstream out(hiddenFile(a), std::ios::binary | std::ios::trunc);
  out << hiddenDirs.toText();
}
void hideFolder(App& a, const std::string& dir) {
  loadHidden(a);
  if (!hiddenDirs.hide(dir)) return;
  saveHidden(a);
  if (!showHidden)
    a.notify(std::string(i18n::tr("Folder hidden")) + ": " + fs::path(dir).filename().string() + "  \xC2\xB7  " +
             i18n::tr("the eye in the browser's header shows hidden folders"));
}
void showFolder(App& a, const std::string& dir) {
  loadHidden(a);
  if (!hiddenDirs.show(dir)) return;
  saveHidden(a);
  if (hiddenDirs.empty()) showHidden = false;  // nothing left to show: the eye goes away
}
// K-445: "Show in Finder / Explorer / Files": a folder (or the folder holding a file) in the
// system's file manager; its hint says where it is.
void revealItem(App& a, const std::string& path) {
  if (remotefs::isRemote(path)) return;
  const bool picked = ImGui::MenuItem(i18n::tr(browserui::revealText()));
  devNoteRect("brreveal");
  if (picked) browserui::revealInFileManager(a, path);
  std::error_code ec;
  const std::string where = fs::is_regular_file(fs::u8path(path), ec) ? fs::u8path(path).parent_path().u8string() : path;
  if (ImGui::IsItemHovered()) a.setHint(where);
}
// The Hide folder / Show folder item of a folder's menu.
void hideMenuItem(App& a, const std::string& dir) {
  const bool hid = hiddenDirs.isHidden(dir);
  const bool picked = ImGui::MenuItem(hid ? i18n::tr("Show folder") : i18n::tr("Hide folder"));
  devNoteRect(hid ? "brshowfolder" : "brhidefolder");
  if (picked) {
    if (hid) showFolder(a, dir);
    else hideFolder(a, dir);
  }
  ui::Hint(hid ? "Show this folder in the browser again"
               : "Leave this folder and what is in it out of the browser and its search (the eye in the header shows hidden folders)");
}
// While Show hidden is on, what a hidden folder draws (its row and its open contents) is dimmed.
// Nested scopes dim once.
int dimDepth = 0;
struct DimScope {
  ImDrawList* dl = nullptr;
  int v0 = 0;
  bool counted = false;
  explicit DimScope(bool on) {
    if (!on) return;
    counted = true;
    if (dimDepth++ > 0) return;
    dl = ImGui::GetWindowDrawList();
    v0 = dl->VtxBuffer.Size;
  }
  ~DimScope() {
    if (counted) --dimDepth;
    if (!dl) return;
    for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
      ImU32& c = dl->VtxBuffer[i].col;
      const ImU32 al = (c >> IM_COL32_A_SHIFT) & 0xFF;
      c = (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(static_cast<float>(al) * 0.45f) << IM_COL32_A_SHIFT);
    }
  }
  DimScope(const DimScope&) = delete;
  DimScope& operator=(const DimScope&) = delete;
};
// The row or header drawn next carries the eye-off mark (a hidden folder while Show hidden is on);
// a click on the mark is reported in `eyeHit` (the row's own click is not).
bool eyeMark = false, eyeHit = false;
constexpr float kEyeMarkW = 22.0f;
void drawEyeMark(ImDrawList* dl, ImVec2 q, float w, float h, bool hov) {
  const auto& P = pal();
  const ImVec2 c(std::round(q.x + w - 11), std::round(q.y + h * 0.5f));
  if (hov) dl->AddCircleFilled(c, 8.0f, theme::withAlpha(P.surface950, 0.55f), 16);
  ui::drawIcon(dl, ui::Icon::EyeOff, c, 12, hov ? P.text : P.textDim);
  if (hov) app().setHint(i18n::tr("Hidden folder: click the eye to show it again (or right-click: Show folder)"));
}
// Takes the mark for the row about to be drawn (true when it has one).
bool takeEyeMark() {
  const bool on = eyeMark;
  eyeMark = false;
  eyeHit = false;
  return on;
}

// ------------------------------------------------------------- state

enum Tab { TabAll, TabProject, TabPlugins, TabSounds, TabStarred, TabCount };
constexpr int TabFolder = TabCount;  // a folder tab is shown (`curTab` says which)
int tab = TabAll;  // what the tree shows: a built-in tab's contents, or TabFolder

// GitHub #74: the tabs the user keeps (core/BrowserTabs.h): the built-in ones and folders added as
// tabs, closed, renamed and reordered at will, saved per user in <config>/browser-tabs.txt. The Clips
// and Smooth layouts list the folder tabs among their places.
std::vector<browse::TabEntry> tabs = browse::defaultTabs();
bool tabsLoaded = false;
int curTab = 0;  // the shown tab's index; -1: a built-in view whose tab is closed (View > Project picker)
fs::path tabsFile(App& a) { return fs::path(a.configDir()) / "browser-tabs.txt"; }
void loadTabs(App& a) {
  if (tabsLoaded) return;
  tabsLoaded = true;
  std::ifstream in(tabsFile(a), std::ios::binary);
  if (!in) return;
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  tabs = browse::tabsFromText(text);
  curTab = 0;
  tab = tabs[0].kind == browse::TabKind::Folder ? TabFolder : static_cast<int>(tabs[0].kind);
}
void saveTabs(App& a) {
  std::error_code ec;
  fs::create_directories(a.configDir(), ec);
  std::ofstream out(tabsFile(a), std::ios::binary | std::ios::trunc);
  out << browse::tabsToText(tabs);
}
void showTabAt(int i) {
  if (i < 0 || i >= static_cast<int>(tabs.size())) return;
  curTab = i;
  const browse::TabKind k = tabs[static_cast<size_t>(i)].kind;
  tab = k == browse::TabKind::Folder ? TabFolder : static_cast<int>(k);
}
// A built-in view (the dev command, View > Project picker): its tab when it has one, else the view
// alone with no tab lit.
void showKind(int k) {
  k = std::clamp(k, 0, TabCount - 1);
  const int i = browse::findTab(tabs, static_cast<browse::TabKind>(k));
  if (i >= 0) showTabAt(i);
  else curTab = -1, tab = k;
}
const browse::TabEntry* shownFolderTab() {
  if (tab != TabFolder || curTab < 0 || curTab >= static_cast<int>(tabs.size())) return nullptr;
  const browse::TabEntry& t = tabs[static_cast<size_t>(curTab)];
  return t.kind == browse::TabKind::Folder ? &t : nullptr;
}
// The k-th folder tab's index in `tabs` (the Clips and Smooth places), or -1.
int folderTabIndex(int k) {
  for (size_t i = 0; i < tabs.size(); ++i)
    if (tabs[i].kind == browse::TabKind::Folder && k-- == 0) return static_cast<int>(i);
  return -1;
}
int folderTabCount() { return static_cast<int>(browse::folderTabPaths(tabs).size()); }
// Adds `path` as a folder tab and shows it.
void addFolderTabNow(App& a, const std::string& path) {
  loadTabs(a);
  const size_t before = tabs.size();
  const int i = browse::addFolderTab(tabs, path);
  if (i < 0) return;
  showTabAt(i);
  if (tabs.size() != before) {
    saveTabs(a);
    browserui::refreshIndex(a);
  }
}
void closeTabNow(App& a, size_t i) {
  if (!browse::closeTab(tabs, i)) return;
  if (curTab >= 0) showTabAt(static_cast<int>(browse::shownAfterClose(static_cast<size_t>(curTab), i, tabs.size())));
  saveTabs(a);
}
void askFolderTab(App& a) {
  a.fileDialog = {};
  a.fileDialog.open = true;
  a.fileDialog.title = i18n::N_("Add a folder as a tab");
  const char* h = gl::platform::homeEnv();
  a.fileDialog.dir = h ? h : ".";
  a.fileDialog.exts = {"/"};  // folder mode
  a.fileDialog.onOk = [&a](const std::string& path) { addFolderTabNow(a, path); };
}
std::string selPath;  // file shown in the info panel
char filterBuf[128] = "";  // the search field's text

// Collapse all folders (the toolbar button, the tree's right-click menu). Every open state the tree
// uses lives in its window's storage, kept for the session like any fold made by hand: every id a
// section or folder has used is noted here, so Collapse all can close them all, nested ones and
// sections on other tabs included. Search result sections open again for each search.
std::set<ImGuiID> openIds;    // every section / folder open state the tree has used
std::set<ImGuiID> resultIds;  // the search result sections among them
bool collapseAsked = false;
bool collapsedDefaults = false;  // after a Collapse all, sections first drawn later start closed too

// A list row's height. K-112c (round 28): 20 in Live, the same pitch as the places beside the list,
// as the refs' browser rows (211, 094); 24 elsewhere. Set at the top of each browser frame.
float gRowH = 24.0f;

// Dev (screenshots): GRIDLINE_BROWSER_EXPAND="Packs,Drums" opens nodes with
// those labels; GRIDLINE_BROWSER_SELECT=<path> shows a file's info panel.
bool devOpen(const std::string& label) {
  static const std::string list = [] {
    const char* e = std::getenv("GRIDLINE_BROWSER_EXPAND");
    return e ? "," + std::string(e) + "," : std::string();
  }();
  return !list.empty() && list.find("," + label + ",") != std::string::npos;
}
constexpr const char* kStarTag = "starred";
std::string devSection;  // dev: the section the rows drawn belong to (K-18 "browser rows")

// K-177: white with the white text option. K-112c (round 19): Live draws the browser's glyphs in one
// quiet ink, as every ref's browser does (211, 094, 329); the role colours stay Studio's.
// K-112D: the Smooth layout's browser (its shell built).
bool lgFindLook(const App& a) { return layoutui::active() == layout::Preset::Logic && layoutui::shellBuilt(a, layout::Preset::Logic); }
ImU32 roleCol(uint32_t r, float a = 0.9f) { return livelook::active(app()) || lgFindLook(app()) ? theme::withAlpha(pal().textDim, a) : theme::tintRole(r, a); }

// The Tracker's browser: drawn with the header band's pieces (TrackerLook.h). Raised bevel boxes on
// the band's face, the tree in a sunken well with the band's bevel scroll bar, square row highlights,
// bevel buttons and tabs (the shown one lit, as the band's page tabs), numbers in the monospaced face.
// The other layouts are unchanged; every row, key, drag, drop and menu is the same code in all four.
bool trkLook(const App& a) { return layoutui::active() == layout::Preset::Tracker && layoutui::shellBuilt(a, layout::Preset::Tracker); }
bool trkLook() { return trkLook(app()); }
namespace sp = trackerview::space;
// A bevel button over p0..p1 that keeps the keys in the browser (the band's own buttons hand them back
// to the pattern).
bool trkButton(App& a, const char* id, const char* label, ImVec2 p0, ImVec2 p1, bool on = false, const char* hint = nullptr) {
  const bool r = trackerview::bevelButton(a, id, label, p0, p1, on, hint);
  if (r) trackerview::keepKeysHere();
  return r;
}
// A square bevel button with a glyph, at the cursor (moved past it as an ImGui button does).
bool trkIconButton(App& a, const char* id, ui::Icon icon, bool on, float size, const char* hint) {
  const auto& P = pal();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::PushID(id);
  const bool r = trkButton(a, "##tib", "", p, ImVec2(p.x + size, p.y + size), on, hint);
  const bool held = ImGui::IsItemActive();
  ImGui::PopID();
  const float d = held ? 1.0f : 0.0f;
  ui::drawIcon(ImGui::GetWindowDrawList(), icon, ImVec2(std::round(p.x + size * 0.5f) + d, std::round(p.y + size * 0.5f) + d), std::round(size * 0.5f),
               on ? theme::contrastText(P.hot) : P.text);
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(size, size));
  return r;
}
// A bevel text button at the cursor, as wide as its label (`w` 0) and a field high.
float trkTextButtonWidth(const char* label) { return std::ceil(ImGui::CalcTextSize(i18n::tr(label)).x) + 2 * (sp::kPad + sp::kGroup); }
bool trkTextButton(App& a, const char* label, bool on, const char* hint, float w = 0) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  if (w <= 0) w = trkTextButtonWidth(label);
  const float h = ImGui::GetFrameHeight();
  ImGui::PushID(label);
  const bool r = trkButton(a, "##ttb", label, p, ImVec2(p.x + w, p.y + h), on, hint);
  ImGui::PopID();
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(w, h));
  return r;
}
// A sunken bevel well round the one-line field about to be drawn at the cursor (`w` wide).
void trkFieldWell(float w) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  trackerview::bevelBox(ImGui::GetWindowDrawList(), ImVec2(p.x - 1, p.y - 1), ImVec2(p.x + w + 1, p.y + ImGui::GetFrameHeight() + 1), true);
}
// A chip or tab face: raised, pressed while held, lit (the hot colour) when on; the hover face lighter.
// Returns the ink for its label.
ImU32 trkFace(ImDrawList* dl, ImVec2 p0, ImVec2 p1, bool on, bool hov, bool held) {
  const auto& P = pal();
  trackerview::bevelBox(dl, p0, p1, on || held);
  if (on) dl->AddRectFilled(ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x - 1, p1.y - 1), theme::withAlpha(P.hot, 0.85f));
  else if (hov && !held) dl->AddRectFilled(ImVec2(p0.x + 2, p0.y + 2), ImVec2(p1.x - 2, p1.y - 2), theme::withAlpha(P.surface600, 0.6f));
  return on ? theme::contrastText(P.hot) : hov ? P.text : P.textDim;
}

// K-160: browsing with the keyboard. Every row the tree draws (section headers, folders, files,
// plugins, the project's items) is noted in drawing order; the next frame's keys move a cursor
// through last frame's rows. Moving onto a file selects it as a click does (a sample previews);
// other rows only take the cursor, so browsing never changes the pattern or channel. Enter is a
// double-click (a sample loads into a new sampler channel), Left / Right fold and unfold.
// The keys only act while the browser has keyboard focus and nothing is being typed; W and S
// also move while the typing keyboard is off (while it is on, they play notes).
struct NavRow {
  ImGuiID id = 0;
  ImGuiID openId = 0;  // a folder or section: its open state's storage id (0: a plain row)
  bool open = false;
  float indent = 0;    // section headers -1; the parent of a row is the nearest folder above with less
  std::string path;    // a file row's path ("" otherwise)
  std::string item;    // K-112c: the file or folder on disk the row shows (the Delete key's), "" for other rows
};
struct Nav {
  std::vector<NavRow> now, last;
  bool recording = false;  // between the tree's BeginChild and EndChild
  bool focused = false;    // the browser has keyboard focus this frame
  ImGuiID cursor = 0;
  enum Act { None, Select, Activate } act = None;
  ImGuiID actOn = 0;
  bool synth = false;      // the row being drawn got its click from the keys
  bool repeat = false;     // ... from a held key repeating
  bool scroll = false;     // bring the cursor row into view when it is drawn
  std::string deferred;    // a sample passed over by a held key: previewed when the key is let go
  std::string previewed;   // the last sample the keys previewed (dev checks)
  int moves = 0;           // cursor moves made by the keys (dev checks)
} nav;

// Notes the item just drawn (the row's button) as a row the keys can move to.
// `id` 0: the item's own id (a row out of sight drawn as a gap passes the id its row would have).
void navNote(float indent, ImGuiID openId = 0, bool open = false, const std::string& path = {}, ImGuiID id = 0) {
  if (!nav.recording) return;
  if (!id) id = ImGui::GetItemID();
  nav.now.push_back(NavRow{id, openId, open, indent, path, path});
  if (nav.scroll && id == nav.cursor) {
    ImGui::ScrollToRect(ImGui::GetCurrentWindow(), ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()), ImGuiScrollFlags_KeepVisibleEdgeY);
    nav.scroll = false;
  }
}

// The keyboard cursor's outline on a row that does not show a selection of its own.
void navOutline(ImDrawList* dl, ImVec2 q, float w, float h, bool selected) {
  if (!nav.focused || selected || ImGui::GetItemID() != nav.cursor) return;
  dl->AddRect(ImVec2(q.x + 0.5f, q.y + 0.5f), ImVec2(q.x + w - 0.5f, q.y + h - 0.5f), theme::withAlpha(pal().hot, 0.6f), trkLook() ? 0.0f : theme::kRadiusSm);
}

// A row's click and double-click from the keys (the row just drawn). A file takes the move as a
// click; Enter on a row that is not a file is the click and the double-click a mouse would make.
// (Folders and sections are folded by the key handler, never through here.)
void navClicks(bool& clicked, bool* dbl, bool file) {
  nav.synth = false;
  if (nav.act == Nav::None || ImGui::GetItemID() != nav.actOn) return;
  if (nav.act == Nav::Select && file) clicked = true, nav.synth = true;
  if (nav.act == Nav::Activate) {
    nav.synth = true;
    if (dbl) *dbl = true;
    if (!file) clicked = true;
  }
  nav.act = Nav::None;
}

// One browser row: icon, name (ellipsised), optional right-aligned detail.
// Returns true when clicked; `dbl` reports a double-click.
// K-16: `starHit` (plugin rows): hovering shows the star, a click on it is reported there
// (the row's own click is not).
// K-160: `openId` / `open` (folder rows): the row is a folder the keys fold and unfold; `path`: a file row.
struct RowNav {
  ImGuiID openId = 0;
  bool open = false;
  const char* path = nullptr;
  const char* pluginType = nullptr;  // K-450: a plugin row: the plugin's own icon instead of `icon`
};
bool browserRow(const char* id, ui::Icon icon, const char* name, const char* detail, float indent, bool* dbl, ImU32 iconCol = 0,
                bool selected = false, bool star = false, bool* starHit = nullptr, RowNav rn = {}) {
  const auto& P = pal();
  App& a = app();
  ImGui::PushID(id);
  ImVec2 q = ImGui::GetCursorScreenPos();
  float w = ImGui::GetContentRegionAvail().x;
  bool clicked = ImGui::InvisibleButton("##row", ImVec2(std::max(w, 1.0f), gRowH));
  bool hov = ImGui::IsItemHovered();
  if (dbl) *dbl = hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
  if (clicked) nav.cursor = ImGui::GetItemID();  // K-160: the keys go on from the row clicked
  navNote(indent, rn.openId, rn.open, rn.path ? rn.path : "");
  if (!rn.openId) navClicks(clicked, dbl, rn.path != nullptr);
  else nav.synth = false;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // Checkpoint 31 (Smooth layout): a list as 158 and 111 draw it: the chosen row a grey band (no
  // orange edge), a folder row led by its disclosure chevron instead of a coloured folder.
  // K-452: Smooth's list is Studio's (its own grey glyphs, blue folders, chevron folders and no tree guides
  // are gone with the rest of Smooth's look).
  const bool lg = false;
  const bool trk = trkLook(a);
  if (trk) {  // the Tracker: square highlights, as its Files page and file lists
    if (selected) dl->AddRectFilled(q, ImVec2(q.x + w, q.y + gRowH), theme::withAlpha(P.surface600, 0.95f));
    else if (hov || ImGui::IsItemActive()) dl->AddRectFilled(q, ImVec2(q.x + w, q.y + gRowH), theme::withAlpha(P.surface700, ImGui::IsItemActive() ? 0.9f : 0.6f));
  } else {  // (K-452: Smooth's list too: it had a grey band for the chosen row)
    if (selected) dl->AddRectFilled(q, ImVec2(q.x + w, q.y + gRowH), theme::withAlpha(P.hot, 0.16f), theme::kRadiusSm);
    if (hov || ImGui::IsItemActive()) dl->AddRectFilled(q, ImVec2(q.x + w, q.y + gRowH), ImGui::IsItemActive() ? P.surface700 : P.surface800, theme::kRadiusSm);
    if (selected) dl->AddRectFilled(q, ImVec2(q.x + 2, q.y + gRowH), P.hot);
  }
  navOutline(dl, q, w, gRowH, selected);
  float x = q.x + indent;
  // Tree guide: dotted stem down the indent with a tick into the row (the Smooth layout's list has none, 158;
  // nor Clips: the refs' lists have no guides, 211, 094, 329).
  if (indent > 0 && !lg && !livelook::active(a)) {
    const trackerview::Aliased hard(trk ? dl : nullptr);  // the Tracker: hard pixel dots
    const ImU32 gc = theme::withAlpha(P.lineStrong, 0.7f);
    const float gx = std::round(x - 3);
    for (float y = q.y; y < q.y + gRowH; y += 3) dl->AddLine(ImVec2(gx, y), ImVec2(gx, y + 1), gc);
    for (float xx = gx + 2; xx < x + 2; xx += 3) dl->AddLine(ImVec2(xx, q.y + gRowH * 0.5f), ImVec2(xx + 1, q.y + gRowH * 0.5f), gc);
  }
  // K-112c (round 32): in the Clips layout a folder that opens shows a disclosure arrow in its indent,
  // as the refs' lists (211, 094, 093); the indent was left blank.
  if (rn.openId && indent >= 12 && livelook::active(a))
    ui::drawIcon(dl, rn.open ? ui::Icon::ChevronDown : ui::Icon::Chevron, ImVec2(std::round(x - 5), q.y + gRowH * 0.5f), 8, hov ? P.text : P.textDim);
  // Icons are tinted by kind (instruments, effects, note effects, folders, audio).
  ImU32 ic = iconCol ? iconCol : P.textFaint;
  if (!iconCol && lg) {  // R09-09: Smooth's list glyphs are grey, folders in its blue, as 111 and 252 draw them
    ic = icon == ui::Icon::Folder ? theme::mix(P.accent, P.text, 0.25f) : P.textDim;
  } else if (!iconCol) switch (icon) {
      case ui::Icon::Plug: ic = theme::tintRole(role::kDraw, 0.85f); break;
      case ui::Icon::Mixer: ic = theme::tintRole(role::kSlice, 0.85f); break;
      case ui::Icon::Piano: ic = theme::tintRole(role::kSnap, 0.85f); break;
      case ui::Icon::Folder: ic = theme::tintRole(role::kView, 0.85f); break;
      case ui::Icon::Wave: ic = theme::tintRole(role::kPaint, 0.85f); break;
      default: break;
    }
  if (lg && icon == ui::Icon::Folder && rn.openId)
    ui::drawIcon(dl, rn.open ? ui::Icon::ChevronDown : ui::Icon::Chevron, ImVec2(x + 8, q.y + gRowH * 0.5f), 9, hov ? P.text : P.textDim);
  else if (!rn.pluginType || !ui::drawPluginIcon(dl, rn.pluginType, ImVec2(x + 7, q.y + gRowH * 0.5f), 14, ui::PluginIconSurface::Browser)) {
    if (rn.pluginType) ui::notePluginIconFallback(rn.pluginType, ui::PluginIconSurface::Browser);
    ui::drawIcon(dl, icon, ImVec2(x + 8, q.y + gRowH * 0.5f), 12, hov ? P.text : ic);
  }
  float detailW = 0;
  if (takeEyeMark()) {  // GitHub #58: a hidden folder (Show hidden): the eye-off mark at the row's end, a click on it shows the folder
    const bool eh = hov && ImGui::GetIO().MousePos.x >= q.x + w - kEyeMarkW;
    eyeHit = clicked && eh && !nav.synth;
    if (eyeHit) clicked = false;
    drawEyeMark(dl, q, w, gRowH, eh);
    detailW += kEyeMarkW;
  }
  if (starHit) {
    const bool sh = hov && ImGui::GetIO().MousePos.x >= q.x + w - 20;
    *starHit = clicked && sh && !nav.synth;  // K-160: Enter with the pointer resting on the star is not a click on it
    if (*starHit) clicked = false;
    if (star || hov) {
      if (sh) dl->AddCircleFilled(ImVec2(q.x + w - 10, q.y + gRowH * 0.5f), 8.0f, theme::withAlpha(P.surface950, 0.55f), 16);
      browserui::drawStar(dl, ImVec2(q.x + w - 10, q.y + gRowH * 0.5f), 4.5f, star ? P.hot : sh ? P.text : P.textFaint, star);
    }
    detailW += 16;
  } else if (star) {
    browserui::drawStar(dl, ImVec2(q.x + w - 10, q.y + gRowH * 0.5f), 4.5f, P.hot, true);
    detailW += 16;
  }
  if (detail && *detail && w - indent > 150) {
    float dw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, detail).x;
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(q.x + w - dw - 8 - detailW, std::round(q.y + (gRowH - theme::kFontLabel) * 0.5f)),
                trk && selected ? trackerview::valueInk() : P.textFaint, detail);
    detailW += dw + 12;
  }
  theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption + 1, ImVec2(x + 22, std::round(q.y + (gRowH - 13) * 0.5f) - 1),
                      w - indent - 30 - detailW, selected ? P.text : P.text, name);
  ImGui::PopID();
  return clicked;
}

// K-289: a click that is the second of a double-click on a folder: the first click already opened
// (or folded) it, so the pair folds it once, not open then shut again.
bool secondOfDouble() {
  return ImGui::GetIO().MouseClickedLastCount[ImGuiMouseButton_Left] >= 2;
}

// Collapsible section header (top level): chevron, coloured folder, title, count.
// `title` is English (and the open state's id); it is shown translated unless
// it is a name from disk (`translate` false).
// K-18: the last section header drawn (its rect), for root folder menus and drops.
struct HeaderHit {
  ImGuiID id = 0;
  ImVec2 min, max;
};
HeaderHit lastHeader;

bool sectionHeader(const char* title, int count, bool defaultOpen, uint32_t roleColour = role::kView, ui::Icon icon = ui::Icon::Folder,
                   bool translate = true) {
  const auto& P = pal();
  App& a = app();
  ImGuiStorage* st = ImGui::GetStateStorage();
  ImGuiID id = ImGui::GetID(title);
  const bool result = std::strstr(title, "##res") != nullptr;
  if (result) resultIds.insert(id);
  if (openIds.insert(id).second && collapsedDefaults && !result && st->GetInt(id, -1) == -1) st->SetBool(id, false);
  bool open = st->GetBool(id, defaultOpen || devOpen(title));
  ImVec2 q = ImGui::GetCursorScreenPos();
  float w = ImGui::GetContentRegionAvail().x;
  ImGui::PushID(title);
  const bool mark = takeEyeMark();  // GitHub #58: a hidden folder's section (Show hidden): the eye-off mark
  const bool markHov = mark && ImGui::IsMouseHoveringRect(ImVec2(q.x + w - kEyeMarkW, q.y), ImVec2(q.x + w, q.y + 26)) &&
                       ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  if (ImGui::InvisibleButton("##hdr", ImVec2(std::max(w, 1.0f), 26)) && !secondOfDouble()) {
    if (markHov) {
      eyeHit = true;
    } else {
      open = !open;
      st->SetBool(id, open);
    }
    nav.cursor = ImGui::GetItemID();  // K-160
  }
  bool hov = ImGui::IsItemHovered();
  lastHeader = HeaderHit{ImGui::GetItemID(), q, ImVec2(q.x + w, q.y + 26)};
  devSection = title;
  navNote(-1, id, open);  // K-160
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const bool liveRow = livelook::active(a);  // K-112c (round 19): a flat list row, as the refs' browser lists (211, 094)
  // Checkpoint 31 (Smooth layout): a flat heading row and a quiet chevron, as the list rows below it (158).
  const bool lgRow = layoutui::active() == layout::Preset::Logic && layoutui::shellBuilt(a, layout::Preset::Logic);
  const bool trk = trkLook(a);
  if (trk) {  // the Tracker: a raised bevel strip, as the band's list headings (pressed while held)
    trackerview::bevelBox(dl, ImVec2(q.x, q.y + 1), ImVec2(q.x + w, q.y + 25), ImGui::IsItemActive());
    if (hov && !ImGui::IsItemActive()) dl->AddRectFilled(ImVec2(q.x + 2, q.y + 3), ImVec2(q.x + w - 2, q.y + 23), theme::withAlpha(P.surface600, 0.6f));
  } else if (!liveRow && !lgRow) {
    dl->AddRectFilled(q, ImVec2(q.x + w, q.y + 26), hov ? P.surface700 : theme::withAlpha(P.surface800, 0.6f), theme::kRadiusSm);
  } else if (hov) {
    dl->AddRectFilled(q, ImVec2(q.x + w, q.y + 26), P.surface700, 0.0f);
  }
  navOutline(dl, q, w, 26, false);
  ImGui::PopID();
  if (trk) {  // a hard-edged arrow, as the band's arrow buttons draw theirs
    const trackerview::Aliased hard(dl);
    const float cx = q.x + 9, cy = q.y + 13, r = 3.5f;
    if (open) dl->AddTriangleFilled(ImVec2(cx - r - 1, cy - r * 0.6f), ImVec2(cx + r + 1, cy - r * 0.6f), ImVec2(cx, cy + r * 0.9f), P.hot);
    else dl->AddTriangleFilled(ImVec2(cx - r * 0.6f, cy - r - 1), ImVec2(cx - r * 0.6f, cy + r + 1), ImVec2(cx + r * 0.9f, cy), P.textDim);
  } else {
    ui::drawIcon(dl, open ? ui::Icon::ChevronDown : ui::Icon::Chevron, ImVec2(q.x + 9, q.y + 13), 10, open && !lgRow ? P.hot : P.textDim);
  }
  ui::drawIcon(dl, icon, ImVec2(q.x + 25, q.y + 13), 12, lgRow ? (hov ? P.text : P.textDim) : roleCol(roleColour));  // checkpoint 32: one quiet colour (111)
  if (icon == ui::Icon::Folder) theme::devNote("folder", roleCol(roleColour));  // K-177 dev: the folder glyph colour
  const std::string label = translate ? i18n::tr(title) : title;  // J-61: tree roots are translated
  const std::string shown = label.substr(0, label.find("##"));     // "##" suffix: id only
  if (liveRow || lgRow)
    theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption + 1, ImVec2(q.x + 37, theme::textTop(a.fontRegular, theme::kFontCaption + 1, q.y, 26)), w - 37 - 30, P.text,
                        shown.c_str());
  else
    theme::textEllipsis(dl, a.fontBold, theme::kFontCaption + 1, ImVec2(q.x + 37, q.y + 6), w - 37 - 30, P.text, shown.c_str());
  if (mark) drawEyeMark(dl, q, w, 26, markHov);
  if (count >= 0) {
    std::string c = std::to_string(count);
    float cw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, c.c_str()).x;
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(q.x + w - cw - 8 - (mark ? kEyeMarkW : 0.0f), q.y + 7), trk ? P.textDim : P.textFaint, c.c_str());
  }
  ImGui::Dummy(ImVec2(0, 1));
  return open;
}

// Expandable folder row inside a section (state kept per key).
std::set<std::string> forceOpen;  // K-18: folders to open (a new folder made in them)

bool treeNode(const std::string& key, const char* label, int count, float indent, uint32_t roleColour = role::kView, bool defaultOpen = false) {
  ImGuiStorage* st = ImGui::GetStateStorage();
  ImGuiID id = ImGui::GetID(key.c_str());
  openIds.insert(id);
  if (forceOpen.erase(key)) st->SetBool(id, true);
  bool open = st->GetBool(id, defaultOpen || devOpen(label));
  std::string c = count >= 0 ? std::to_string(count) : "";
  if (browserRow(key.c_str(), ui::Icon::Folder, label, c.c_str(), indent, nullptr, roleCol(roleColour, open ? 1.0f : 0.8f), false, false, nullptr,
                 RowNav{id, open, nullptr}) &&
      !secondOfDouble()) {
    open = !open;
    st->SetBool(id, open);
  }
  return open;
}

// Collapse all: runs inside the tree's window, before its rows are drawn. The keyboard cursor (and
// the selection) on a row that folds away moves to the section that held it.
void collapseAll(bool searching) {
  ImGuiStorage* st = ImGui::GetStateStorage();
  for (ImGuiID id : openIds)
    if (searching || !resultIds.count(id)) st->SetBool(id, false);
  forceOpen.clear();
  collapsedDefaults = true;
  const std::vector<NavRow>& rows = nav.last;
  int at = -1;
  for (size_t i = 0; i < rows.size() && at < 0; ++i) at = nav.cursor != 0 && rows[i].id == nav.cursor ? static_cast<int>(i) : -1;
  for (size_t i = 0; i < rows.size() && at < 0; ++i) at = !selPath.empty() && rows[i].path == selPath ? static_cast<int>(i) : -1;
  if (at < 0 || rows[static_cast<size_t>(at)].indent < 0) return;  // nothing selected, or a section header (stays shown)
  for (int i = at - 1; i >= 0; --i) {
    const NavRow& h = rows[static_cast<size_t>(i)];
    if (h.indent >= 0) continue;
    if (!selPath.empty() && rows[static_cast<size_t>(at)].path == selPath) selPath.clear();  // the file is hidden now
    nav.cursor = h.id;
    nav.deferred.clear();
    break;
  }
}
void collapseAllItem() {
  if (ImGui::MenuItem(i18n::tr("Collapse all folders"))) collapseAsked = true;
}

void emptyLine(const char* text, float indent = 20) {
  ImGui::Dummy(ImVec2(0, 2));
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent);
  ImGui::TextColored(theme::vec(pal().textFaint), "%s", i18n::tr(text));
  ImGui::Dummy(ImVec2(0, 4));
}

std::string fmtSeconds(double s) {
  char b[32];
  if (s >= 60) std::snprintf(b, sizeof b, "%d:%02d", static_cast<int>(s) / 60, static_cast<int>(s) % 60);
  else std::snprintf(b, sizeof b, s < 10 ? "%.2fs" : "%.1fs", s);
  return b;
}

ui::Icon iconOf(Kind k) {
  switch (k) {
    case Kind::Audio: return ui::Icon::Wave;
    case Kind::Midi:
    case Kind::Score: return ui::Icon::Piano;
    case Kind::Project:
    case Kind::Flp: return ui::Icon::Song;
    case Kind::Chain: return ui::Icon::Mixer;
    case Kind::Layer: return ui::Icon::Rack;  // K-169: layer presets
    case Kind::Preset:
    case Kind::Fst: return ui::Icon::Settings;
    case Kind::Image: return ui::Icon::Paint;  // J-184: pictures (Pixel Tone)
    case Kind::DrumKit: return ui::Icon::CatDrums;  // K-162: drum kits
    case Kind::Instrument: return ui::Icon::CatSampler;  // K-144: .sfz / .sf2
    default: return ui::Icon::File;
  }
}

ImU32 iconColOf(Kind k) {
  switch (k) {
    case Kind::Audio: return roleCol(role::kPaint, 0.85f);
    case Kind::Midi:
    case Kind::Score: return roleCol(role::kSnap, 0.85f);
    case Kind::Project:
    case Kind::Flp: return roleCol(role::kPlay, 0.85f);
    case Kind::Chain: return roleCol(role::kSlice, 0.85f);
    case Kind::Layer: return roleCol(role::kStamp, 0.85f);
    case Kind::Preset:
    case Kind::Fst: return roleCol(role::kStamp, 0.85f);
    case Kind::Image: return roleCol(role::kDraw, 0.85f);
    case Kind::DrumKit:
    case Kind::Instrument: return roleCol(role::kPaint, 0.85f);
    default: return pal().textFaint;
  }
}

// Right-aligned detail of a file row: length / tempo for audio, kind otherwise.
std::string fileDetail(const fs::path& p, Kind k) {
  if (k == Kind::Audio) {
    browse::FileMeta m;
    if (browserui::index().lookup(p.string(), m)) {
      if (m.bpm > 0) return std::to_string(static_cast<int>(std::lround(m.bpm))) + "bpm";
      if (m.seconds > 0) return fmtSeconds(m.seconds);
    }
    return "";
  }
  switch (k) {
    case Kind::Flp: return "FLP";
    case Kind::Fst: return "FST";
    case Kind::Midi: return "MIDI";
    case Kind::DrumKit: return i18n::tr("KIT");
    default: return "";
  }
}

bool isStarred(const std::string& path) {
  auto t = browserui::index().tagsOf(path);
  return std::find(t.begin(), t.end(), kStarTag) != t.end();
}

void toggleStar(const std::string& path) {
  auto t = browserui::index().tagsOf(path);
  auto it = std::find(t.begin(), t.end(), kStarTag);
  if (it == t.end()) t.push_back(kStarTag);
  else t.erase(it);
  browserui::index().setTags(path, t);
}

// ------------------------------------------------------ K-18: file operations
// Rename (inline field in the tree), New folder, move by dragging onto a
// folder, Move to the trash (asked first). Only inside the user's folders and
// Gridline's own folders; the open project's references follow (one undo step
// that also moves the files back), as do the index, tags and recent files.

// Dev (--dev-input "browser rows"): the file and folder rows drawn last frame, by section.
struct DevRow {
  std::string section, path;
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};
bool devRowsOn = false;
std::vector<DevRow> devRowsNow, devRowsLast;
void devRow(const std::string& path) {
  if (!devRowsOn) return;
  const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  devRowsNow.push_back(DevRow{devSection, path, a.x, a.y, b.x, b.y});
}

struct FileOpsState {
  std::string renaming;     // the row showing the name field
  bool focus = false;       // focus the field next frame
  char buf[256] = "";
  std::string error;        // shown under the field
  std::string trashAsk;     // asked about in the trash dialog
  bool trashFiles = false;  // K-106: asked from the Tracker's Files screen (its own rule, filesLockedWhy)
  bool trashOpen = false;
  std::string browserDrag;  // the browser file row being dragged (moves inside the browser)
} fops;

// The file operations run from inside the tree (Enter in a name field, a drop on a folder, a
// row's menu), while dirTree is walking the very listing they make stale: the listings are
// only forgotten at the start of the next browser frame, when nothing walks them.
bool listingsStale = false;
void clearListings() { listingsStale = true; }
void forgetStaleListings() {
  if (!listingsStale) return;
  listingsStale = false;
  dirCache.clear();
  dirFlags.clear();
}

// The project's referenced files (channels, note effects, mixer slots), listed again
// only when the song changes.
const std::vector<std::string>& projectFiles(App& a) {
  static std::vector<std::string> files;
  static uint64_t rev = ~0ull;
  static const Song* song = nullptr;
  if (rev != a.doc.revision() || song != &a.doc.song()) {
    rev = a.doc.revision();
    song = &a.doc.song();
    files = referencedFiles(a.doc.song());
  }
  return files;
}

int refsTo(App& a, const std::string& path) {
  int n = 0;
  for (const auto& f : projectFiles(a)) n += fileops::isInside(f, path) ? 1 : 0;
  return n;
}

// Folders whose contents may be renamed, moved and deleted: the user's browser
// folders and Gridline's own folders.
std::vector<std::string> editableRoots(App& a) {
  std::vector<std::string> r(folders.begin(), folders.end());
  for (const std::string& f : browse::folderTabPaths(tabs)) r.push_back(f);  // GitHub #74: folders the user keeps as tabs
  for (const char* n : {"Clipboard files", "Sliced audio"}) r.push_back(browserui::contentDir(a, n));
  r.push_back(recordedDir(a));
  r.push_back(renderedDir(a));
  r.push_back(urlimportui::importedDir(a));
  r.push_back(stemsDir(a));
  r.push_back(editedDir(a));
  r.push_back(seltmannLoopsDir(a));
  if (!a.projectPath.empty()) r.push_back((fs::path(a.projectPath).parent_path() / "Audio").string());
  return r;
}

// Why `path` cannot be renamed, moved or deleted ("" when it can). `asParent`: the
// folder receives a new folder or a moved item instead (a browser root may).
// R7-02, R7-16: the Tracker's Files screen lists any folder, so its rule is its own: a file or
// folder may change wherever the user may write, except shipped content, the file system's root and
// the home folder themselves, the open project (Save as moves it) and what a shared project uses.
// Neutral wording (no other program named).
std::string filesLockedWhy(App& a, const std::string& path, bool asParent) {
  const std::string fl = browserui::flDataDir();
  if (!fl.empty() && fileops::isInside(path, fl)) return i18n::N_("This folder is read-only");
  if (!asParent) {
    const fs::path p = fs::path(path).lexically_normal();
    const char* h = std::getenv("HOME");
    if (p == p.root_path() || (h && *h && fileops::isInside(std::string(h), path))) return i18n::N_("Your home folder and the folders above it stay as they are");
    if (!a.projectPath.empty() && fileops::isInside(a.projectPath, path))
      return i18n::N_("The open project is saved here: use File > Save as to move it");
  }
  if (collabui::active(a)) {
    const std::string shared = a.projectPath.empty() ? std::string() : fs::path(a.projectPath).parent_path().string();
    if ((!shared.empty() && fileops::isInside(path, shared)) || (!asParent && refsTo(a, path) > 0))
      return i18n::N_("Shared with the collaborative project: the others refer to it by this name");
  }
  const std::string dir = asParent ? path : fs::path(path).parent_path().string();
  if (!platform::writable(dir)) return i18n::N_("This folder is read-only");
  return "";
}

// `files`: asked from the Tracker's Files screen (filesLockedWhy's rule instead).
std::string lockedWhy(App& a, const std::string& path, bool asParent = false, bool files = false) {
  if (files) return filesLockedWhy(a, path, asParent);
  const std::string fl = browserui::flDataDir();
  if (!fl.empty() && fileops::isInside(path, fl)) return i18n::N_("FL Studio's shipped content is read-only");
  bool inRoot = false, isRoot = false;
  for (const auto& r : editableRoots(a)) {
    if (!fileops::isInside(path, r)) continue;
    inRoot = true;
    isRoot = isRoot || fileops::isInside(r, path);
  }
  if (!inRoot) return i18n::N_("Read-only here: files can be changed in your own folders and Gridline's folders");
  if (isRoot && !asParent) return i18n::N_("This folder is one of the browser's own folders");
  if (!asParent && !a.projectPath.empty() && fileops::isInside(a.projectPath, path))
    return i18n::N_("The open project is saved here: use File > Save as to move it");
  if (collabui::active(a)) {
    const std::string shared = a.projectPath.empty() ? std::string() : fs::path(a.projectPath).parent_path().string();
    if ((!shared.empty() && fileops::isInside(path, shared)) || (!asParent && refsTo(a, path) > 0))
      return i18n::N_("Shared with the collaborative project: the others refer to it by this name");
  }
  const std::string dir = asParent ? path : fs::path(path).parent_path().string();
  if (!platform::writable(dir)) return i18n::N_("The folder is read-only");
  return "";
}

// A menu item that is disabled (with the reason as a tooltip) when `why` is set.
bool opItem(const char* label, const std::string& why, const char* shortcut = nullptr) {
  const bool ok = why.empty();
  const bool hit = ImGui::MenuItem(i18n::tr(label), shortcut, false, ok);
  if (!ok && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", i18n::tr(why.c_str()));
  return hit && ok;
}

void startRename(const std::string& path) {
  std::error_code ec;
  const fs::path p(path);
  const bool folder = fs::is_directory(p, ec);
  const std::string shown = folder || p.extension().empty() ? p.filename().string() : p.stem().string();
  std::snprintf(fops.buf, sizeof fops.buf, "%s", shown.c_str());
  fops.renaming = path;
  fops.focus = true;
  fops.error.clear();
}

// After a rename or move on disk: the index, the user folders, the selection, the
// recent files and (one undo step) the open project's references follow.
void afterMoves(App& a, const fileops::Result& r, const std::string& label) {
  if (r.moves.empty()) return;
  const fileops::Move top = r.moves.front();
  const int refs = refsTo(a, top.first);
  for (const auto& m : r.moves) browserui::index().movePath(m.first, m.second);
  bool foldersChanged = false;
  for (auto& f : folders) foldersChanged = fileops::retargetPath(f, top.first, top.second) || foldersChanged;
  if (foldersChanged) saveFolders(a);
  if (hiddenDirs.moved(top.first, top.second)) saveHidden(a);  // GitHub #58: a hidden folder renamed or moved stays hidden
  fileops::retargetPath(selPath, top.first, top.second);
  std::vector<fileops::Move> recents;
  for (const auto& rf : a.recentFiles) {
    std::string p = rf;
    if (fileops::retargetPath(p, top.first, top.second)) recents.emplace_back(rf, p);
  }
  for (const auto& [from, to] : recents) a.moveRecent(from, to);
  clearListings();
  if (refs > 0)
    a.doc.execute(std::make_unique<fileops::FileMoveCommand>(label, r.moves, std::vector<fileops::Move>{top},
                                                              [](const std::string& from, const std::string& to) {
                                                                browserui::index().movePath(from, to);
                                                                fileops::retargetPath(selPath, from, to);
                                                                clearListings();
                                                              }));
  std::string msg = label + ": " + fs::path(top.second).filename().string();
  if (refs > 0) msg += "  \xC2\xB7  " + std::to_string(refs) + " " + (refs == 1 ? i18n::tr("project reference updated") : i18n::tr("project references updated"));
  a.notify(msg);
}

// Renames `path` to the name typed (a file keeps its extension when none is typed).
// Returns the error to show ("" when done).
std::string commitRename(App& a, const std::string& path, std::string name, bool files = false) {
  while (!name.empty() && name.back() == ' ') name.pop_back();
  std::error_code ec;
  const fs::path p(path);
  const bool folder = fs::is_directory(p, ec);
  const std::string ext = folder ? std::string() : p.extension().string();
  if (!ext.empty() && (name.size() < ext.size() || lower(name.substr(name.size() - ext.size())) != lower(ext))) name += ext;
  if (name == p.filename().string()) return "";
  if (std::string why = lockedWhy(a, path, false, files); !why.empty()) return i18n::tr(why.c_str());
  const fileops::Result r = fileops::rename(path, name);
  if (!r.ok) return i18n::tr(r.error.c_str());
  afterMoves(a, r, i18n::tr("Renamed"));
  return "";
}

void moveIntoFolder(App& a, const std::string& src, const std::string& dir) {
  std::string why = lockedWhy(a, src);
  if (why.empty()) why = lockedWhy(a, dir, true);
  if (!why.empty()) {
    a.notify(i18n::tr(why.c_str()), true);
    return;
  }
  const fileops::Result r = fileops::moveInto(src, dir);
  if (!r.ok) {
    a.notify(i18n::tr(r.error.c_str()), true);
    return;
  }
  forceOpen.insert(dir);
  afterMoves(a, r, i18n::tr("Moved"));
}

void newFolderIn(App& a, const std::string& dir) {
  if (std::string why = lockedWhy(a, dir, true); !why.empty()) {
    a.notify(i18n::tr(why.c_str()), true);
    return;
  }
  const fileops::Result r = fileops::makeFolder(dir, i18n::tr("New folder"));
  if (!r.ok) {
    a.notify(i18n::tr(r.error.c_str()), true);
    return;
  }
  clearListings();
  forceOpen.insert(dir);
  startRename(r.path);
}

// The name field of the row being renamed, drawn instead of its name. True when drawn.
bool renameRow(App& a, const fs::path& p, float indent, ui::Icon icon, ImU32 iconCol) {
  if (fops.renaming.empty() || fops.renaming != p.string()) return false;
  const auto& P = pal();
  ImGui::PushID("##renaming");
  const ImVec2 q = ImGui::GetCursorScreenPos();
  const float w = std::max(1.0f, ImGui::GetContentRegionAvail().x);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const bool trk = trkLook(a);
  if (trk) {
    dl->AddRectFilled(q, ImVec2(q.x + w, q.y + gRowH), theme::withAlpha(P.surface600, 0.95f));
  } else {
    dl->AddRectFilled(q, ImVec2(q.x + w, q.y + gRowH), P.surface800, theme::kRadiusSm);
    dl->AddRectFilled(q, ImVec2(q.x + 2, q.y + gRowH), P.hot);
  }
  const float x = q.x + indent;
  ui::drawIcon(dl, icon, ImVec2(x + 8, q.y + gRowH * 0.5f), 12, iconCol);
  std::error_code ec;
  const bool folder = fs::is_directory(p, ec);
  const std::string ext = folder ? std::string() : p.extension().string();
  const float extW = ext.empty() ? 0.0f : std::round(a.fontRegular->CalcTextSizeA(theme::kFontCaption + 1, 1e9f, 0, ext.c_str()).x) + theme::kS1;
  const float fieldH = gRowH - 4;
  ImGui::SetCursorScreenPos(ImVec2(x + 18, q.y + 2));
  ImGui::SetNextItemWidth(std::max(40.0f, w - indent - 22 - extW - theme::kS1));
  if (fops.focus) {
    ImGui::SetKeyboardFocusHere();
    fops.focus = false;
  }
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(theme::kS1, std::max(0.0f, std::floor((fieldH - ImGui::GetFontSize()) * 0.5f))));
  if (trk) trkFieldWell(std::max(40.0f, w - indent - 22 - extW - theme::kS1));
  const bool enter = ImGui::InputText("##name", fops.buf, sizeof fops.buf, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
  const bool escape = ::gl::keys::escapePressed(false);
  const bool left = ImGui::IsItemDeactivated();
  ImGui::PopStyleVar();
  ui::FocusRing();
  ui::Hint(folder ? "Type the new name \xC2\xB7 Enter: rename \xC2\xB7 Esc: cancel"
                  : "Type the new name (the extension stays) \xC2\xB7 Enter: rename \xC2\xB7 Esc: cancel");
  const ImVec2 f1 = ImGui::GetItemRectMax();
  if (!ext.empty())
    dl->AddText(a.fontRegular, theme::kFontCaption + 1, ImVec2(f1.x + theme::kS1, std::round(q.y + (gRowH - 13) * 0.5f) - 1), P.textFaint, ext.c_str());
  float h = gRowH;
  if (!fops.error.empty()) {
    theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption, ImVec2(x + 18, q.y + gRowH + 2), w - indent - 22, theme::lit(P.danger), fops.error.c_str());
    h += 18;
  }
  ImGui::SetCursorScreenPos(ImVec2(q.x, q.y + h));
  ImGui::Dummy(ImVec2(0, 0));
  ImGui::PopID();
  const std::string path = p.string();
  if (escape) {
    fops.renaming.clear();
    fops.error.clear();
  } else if (enter || left) {
    const std::string err = commitRename(a, path, fops.buf);
    if (err.empty()) {
      fops.renaming.clear();
    } else if (enter) {
      fops.error = err;
      fops.focus = true;
    } else {
      fops.renaming.clear();  // clicked away: the name stays as it was, the reason as a notification
      a.notify(err, true);
    }
  }
  return true;
}

// The item a drag inside the browser carries: a browser file row or folder ("" otherwise).
std::string browserDragItem(const ImGuiPayload* pl) {
  if (!pl || !pl->Data) return "";
  const std::string v(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize));
  if (pl->IsDataType("GL_BFOLDER")) return v;
  if ((pl->IsDataType("GL_FILE") || pl->IsDataType("GL_ITEM")) && v == fops.browserDrag) return v;
  return "";
}

// Between Begin/EndDragDropTarget of a folder: files and folders dragged inside the
// browser move into it (the reason shows when they cannot).
void acceptMoveInto(App& a, const std::string& dir) {
  const ImGuiPayload* pl = ImGui::GetDragDropPayload();
  const std::string src = browserDragItem(pl);
  if (src.empty() || fileops::isInside(dir, src) || fileops::isInside(fs::path(src).parent_path().string(), dir)) return;
  std::string why = lockedWhy(a, src);
  if (why.empty()) why = lockedWhy(a, dir, true);
  if (!why.empty()) {
    a.setHint(i18n::tr(why.c_str()));
    return;
  }
  a.setHint(std::string(i18n::tr("Drop to move it into ")) + fs::path(dir).filename().string());
  if (ImGui::AcceptDragDropPayload(pl->DataType)) moveIntoFolder(a, src, dir);
}

// A folder row (in a tree): drag source, drop target, its menu.
void folderRowExtras(App& a, const fs::path& dir) {
  const std::string d = dir.string();
  if (ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload("GL_BFOLDER", d.data(), d.size());
    ui::DragPreview(ui::Icon::Folder, dir.filename().string().c_str());
    ImGui::EndDragDropSource();
  }
  if (ImGui::BeginDragDropTarget()) {
    acceptMoveInto(a, d);
    ImGui::EndDragDropTarget();
  }
  ImGui::PushID(d.c_str());
  if (ImGui::BeginPopupContextItem("##dctx")) {
    const std::string why = lockedWhy(a, d);
    const bool live = livelook::active(a);
    if (live) {  // K-112 (Live): delete, rename, the folder's own rows, new folder, view. No title row.
      if (opItem("Move to the trash...", why, "Del")) fops.trashAsk = d, fops.trashOpen = true;
      ImGui::Separator();
      if (opItem("Rename", why)) startRename(d);
      ImGui::Separator();
    } else {
      ImGui::TextDisabled("%s", theme::fitText(dir.filename().string().c_str(), 260));
    }
    if (hydrogen::isKitFolder(d)) {  // K-162: a drum kit's folder (checked only while the menu is open)
      if (ImGui::MenuItem(i18n::tr("Load drum kit"))) drumkitui::load(a, d);
      ImGui::Separator();
    }
    if (live) {
      if (opItem("New folder", lockedWhy(a, d, true))) newFolderIn(a, d);
      if (opItem(i18n::N_("Paste a link to download audio..."), lockedWhy(a, d, true))) urlimportui::downloadLinkToFolder(a, d);
      if (ImGui::MenuItem(i18n::tr("Add as a place"))) addFolderTabNow(a, d);  // GitHub #74: the folder among the places
      revealItem(a, d);  // K-445
      hideMenuItem(a, d);  // GitHub #58
      collapseAllItem();
      ImGui::EndPopup();
      ImGui::PopID();
      return;
    }
    if (opItem("New folder", lockedWhy(a, d, true))) newFolderIn(a, d);
    if (opItem(i18n::N_("Paste a link to download audio..."), lockedWhy(a, d, true))) urlimportui::downloadLinkToFolder(a, d);
    if (opItem("Rename", why)) startRename(d);
    if (opItem("Move to the trash...", why)) fops.trashAsk = d, fops.trashOpen = true;
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Open as a tab"))) addFolderTabNow(a, d);  // GitHub #74
    revealItem(a, d);  // K-445
    hideMenuItem(a, d);  // GitHub #58
    collapseAllItem();
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

// A browser root's section header (just drawn): drops move into it, right-click: New folder.
void rootHeaderExtras(App& a, const std::string& dir, const HeaderHit& h) {
  if (h.id != 0 && ImGui::GetDragDropPayload() && ImGui::BeginDragDropTargetCustom(ImRect(h.min, h.max), h.id)) {
    acceptMoveInto(a, dir);
    ImGui::EndDragDropTarget();
  }
}
bool rootHeaderMenu(const HeaderHit& h, const char* id) {
  if (ImGui::IsMouseReleased(ImGuiMouseButton_Right) && ImGui::IsMouseHoveringRect(h.min, h.max) &&
      ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup))
    ImGui::OpenPopup(id);
  return ImGui::BeginPopup(id);
}

// The trash dialog's action: `fops.trashAsk` to the system trash.
void trashNow(App& a) {
  const std::string path = fops.trashAsk;
  const bool files = fops.trashFiles;
  fops.trashAsk.clear();
  fops.trashFiles = false;
  if (path.empty()) return;
  const std::string why = lockedWhy(a, path, false, files);
  if (!why.empty()) {
    a.notify(i18n::tr(why.c_str()), true);
    return;
  }
  const char* testTrash = std::getenv("GRIDLINE_TRASH_DIR");  // tests: a trash folder of their own
  const fileops::Result r = fileops::moveToTrash(path, testTrash ? testTrash : "");
  if (!r.ok) {
    a.notify(i18n::tr(r.error.c_str()), true);
    return;
  }
  for (const auto& m : r.moves) browserui::index().movePath(m.first, "");
  if (fileops::isInside(selPath, path)) selPath.clear();
  clearListings();
  a.notify(std::string(i18n::tr("Moved to the trash: ")) + fs::path(path).filename().string());
}

// "Move to the trash?" (asked first; the trash keeps the item, the project's
// references to it go missing).
void trashDialog(App& a) {
  if (fops.trashOpen) {
    ImGui::OpenPopup("##trashask");
    fops.trashOpen = false;
  }
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.35f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  const bool trk = trkLook(a);  // the Tracker: the classic dialog (a raised frame round a sunken well, bevel buttons)
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS4, theme::kS4));
  if (trk) ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f), ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  const bool open = ImGui::BeginPopupModal("##trashask", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
  ImGui::PopStyleVar(trk ? 3 : 1);
  if (!open) return;
  if (trk) trackerview::dialogFrame();
  const auto& P = pal();
  constexpr float kW = 340.0f, kButtonW = 112.0f;
  const fs::path p(fops.trashAsk);
  std::error_code ec;
  const bool folder = fs::is_directory(p, ec);
  ImGui::PushFont(a.fontBold, 0.0f);
  ImGui::TextUnformatted(i18n::tr("Move to the trash?"));
  ImGui::PopFont();
  ImGui::Dummy(ImVec2(0, theme::kS1));
  ImGui::TextUnformatted(theme::fitText(p.filename().string().c_str(), kW));
  if (folder) {
    static std::string counted;
    static size_t files = 0;
    if (counted != fops.trashAsk) {
      counted = fops.trashAsk;
      files = 0;
      for (fs::recursive_directory_iterator it(p, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && files < 100000;
           it.increment(ec))
        files += it->is_regular_file(ec) ? 1 : 0;
    }
    ImGui::TextColored(theme::vec(P.textDim), i18n::tr("A folder with %zu files"), files);
  }
  const int refs = refsTo(a, fops.trashAsk);
  if (refs > 0) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + kW);
    ImGui::TextColored(theme::vec(theme::lit(P.danger)), i18n::tr("The open project uses it (%d references): they will be missing until it is put back."), refs);
    ImGui::PopTextWrapPos();
  }
  ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("It can be restored from the system trash."));
  ImGui::Dummy(ImVec2(kW, theme::kS2));
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + kW - ui::ButtonRowWidth(2, kButtonW));
  const bool cancel = (trk ? trackerview::dialogButton(a, "Cancel", kButtonW) : ui::TextButton("Cancel", false, kButtonW)) || ::gl::keys::escapePressed();
  ImGui::SameLine(0, theme::kS2);
  if ((trk ? trackerview::dialogButton(a, "Move to trash", kButtonW, true) : ui::DangerButton("Move to trash", true, kButtonW)) || ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) {  // R7-07: Enter, as the other prompts
    trashNow(a);
    ImGui::CloseCurrentPopup();
  } else if (cancel) {
    fops.trashAsk.clear();
    fops.trashFiles = false;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void fileContextMenu(App& a, const std::string& ps) {
  if (!ImGui::BeginPopupContextItem("##fctx")) return;
  const std::string why = lockedWhy(a, ps);
  const std::string parent = fs::path(ps).parent_path().string();
  if (livelook::active(a)) {
    // K-112 (Live): the object menu skeleton: delete, rename, the item's own rows, star and the
    // folder last. No title row.
    if (opItem("Move to the trash...", why, "Del")) fops.trashAsk = ps, fops.trashOpen = true;
    ImGui::Separator();
    if (opItem("Rename", why)) startRename(ps);
    ImGui::Separator();
  } else {
    ImGui::TextDisabled("%s", theme::fitText(fs::path(ps).filename().string().c_str(), 260));
    if (ImGui::MenuItem(isStarred(ps) ? i18n::tr("Remove star") : i18n::tr("Star"))) toggleStar(ps);
  }
  if (ImGui::MenuItem(i18n::tr("Open / add"))) browserui::openFile(a, ps);
  devNoteRect("brfilemenu");
  if (browse::kindOf(ps) == Kind::Audio) {
    if (ImGui::MenuItem(i18n::tr("Preview"))) browserui::previewFile(a, ps);
    if (ImGui::MenuItem(i18n::tr("Edit in Loupe"))) packs::openFileInLoupe(a, ps);  // the file opens on its own; it is never changed
    if (ImGui::MenuItem(i18n::tr("Open in Seltmann"))) {  // J-107: a new Seltmann channel analyses and chops it
      a.openChannelWindow(a.addInstrument("gl.seltmann", ps));  // K-289: the command names opening it
    }
    if (ImGui::MenuItem(i18n::tr("Add to playlist as audio clip"))) {
      browserui::DropPlace pl;
      pl.tick = a.engine.position() > 0 ? static_cast<Tick>(a.engine.position()) : 0;
      browserui::performDrop(a, ps, browse::DropTarget::Playlist, pl);
    }
    if (ImGui::MenuItem(i18n::tr("Load as impulse on the selected insert"))) browserui::performDrop(a, ps, browse::DropTarget::MixerTrack, {});
    if (ImGui::MenuItem(i18n::tr("Split stems..."))) stemsui::openForFile(a, ps);  // J-191
  }
  // K-18: rename, new folder beside it, the trash (only in writable user / Gridline folders).
  ImGui::Separator();
  if (livelook::active(a)) {
    if (ImGui::MenuItem(isStarred(ps) ? i18n::tr("Remove star") : i18n::tr("Star"))) toggleStar(ps);
    if (opItem("New folder", lockedWhy(a, parent, true))) newFolderIn(a, parent);
    revealItem(a, ps);  // K-445: the folder holding it
    ImGui::EndPopup();
    return;
  }
  if (opItem("Rename", why)) startRename(ps);
  if (opItem("New folder", lockedWhy(a, parent, true))) newFolderIn(a, parent);
  if (opItem("Move to the trash...", why)) fops.trashAsk = ps, fops.trashOpen = true;
  ImGui::Separator();
  revealItem(a, ps);  // K-445: the folder holding it
  ImGui::EndPopup();
}

// K-333: one patch of an SF2 file: a click plays it, a double-click or a drag makes a Patch Player
// channel playing it (dropped on a Patch Player channel, it changes that channel's patch).
void patchRow(App& a, const std::string& file, const packs::samplers::Sf2Preset& pr, float indent) {
  const std::string item = browse::patchItemPath(file, pr.bank, pr.program);
  char num[16];
  std::snprintf(num, sizeof num, "%03d:%03d", pr.bank, pr.program);
  bool dbl = false;
  const bool clicked = browserRow(item.c_str(), ui::Icon::Piano, pr.name.c_str(), num, indent, &dbl, iconColOf(Kind::Instrument), item == selPath, false,
                                  nullptr, RowNav{0, false, item.c_str()});
  if (clicked) {
    selPath = item;
    nav.deferred.clear();
    if (nav.synth && nav.repeat) nav.deferred = item;  // a held key previews where it stops
    else browserui::previewFile(a, item);
    if (nav.synth && !nav.repeat) nav.previewed = item;
  }
  if (dbl) browserui::openFile(a, item);
  ui::Hint("Click: hear the patch \xC2\xB7 double-click: new Patch Player channel \xC2\xB7 drag onto the rack, or onto a Patch Player channel to change its patch");
  devRow(item);
  browserui::fileDragSource(item, pr.name.c_str());
}

// K-333: an SF2 / SF3 file opens like a folder: its patches by family (Piano, Organ, ..., Drum kits).
void patchFileNode(App& a, const fs::path& p, float indent) {
  namespace sm = packs::samplers;
  const std::string ps = p.string();
  const bool open = treeNode(ps + "#patches", p.filename().string().c_str(), -1, indent, role::kPaint);
  devRow(ps);
  ImGui::PushID(ps.c_str());
  fileContextMenu(a, ps);
  ImGui::PopID();
  browserui::fileDragSource(ps);
  if (!open) return;
  bool failed = false;
  auto f = sm::requestSf2(ps, &failed);
  if (!f) {
    emptyLine(failed ? "Cannot read this file" : "Reading this file", indent + 20.0f);
    return;
  }
  std::vector<std::vector<size_t>> byFamily(sm::patchFamilies().size());
  for (size_t i = 0; i < f->presets.size(); ++i) {
    const auto& fams = sm::patchFamilies();
    const auto it = std::find(fams.begin(), fams.end(), std::string(sm::patchFamily(f->presets[i].bank, f->presets[i].program)));
    if (it != fams.end()) byFamily[static_cast<size_t>(it - fams.begin())].push_back(i);
  }
  for (size_t k = 0; k < byFamily.size(); ++k) {
    if (byFamily[k].empty()) continue;
    const std::string& fam = sm::patchFamilies()[k];
    if (treeNode(ps + "#family/" + fam, i18n::tr(fam.c_str()), static_cast<int>(byFamily[k].size()), indent + 14.0f, role::kPaint))
      for (size_t i : byFamily[k]) patchRow(a, ps, f->presets[i], indent + 28.0f);
  }
}

void fileRow(App& a, const fs::path& p, float indent) {
  const std::string ps = p.string();
  if (packs::samplers::isSoundFontPath(ps)) {
    patchFileNode(a, p, indent);
    return;
  }
  const Kind k = browse::kindOf(ps);
  // Presets show their names; files keep their extension.
  const bool named = k == Kind::Preset || k == Kind::Chain || k == Kind::Shape || k == Kind::Fst || k == Kind::Layer;
  std::string name = named ? p.stem().string() : p.filename().string();
  if (renameRow(a, p, indent, iconOf(k), iconColOf(k))) return;  // K-18
  bool dbl = false;
  const std::string det = fileDetail(p, k);
  const bool sel = ps == selPath;
  bool clicked = browserRow(ps.c_str(), iconOf(k), name.c_str(), det.c_str(), indent, &dbl, iconColOf(k), sel, isStarred(ps), nullptr,
                            RowNav{0, false, ps.c_str()});
  const bool fromKeys = nav.synth;
  if (clicked) {
    selPath = ps;
    nav.deferred.clear();
    if ((k == Kind::Audio || k == Kind::Instrument) && fromKeys && nav.repeat) nav.deferred = ps;  // K-160: a held key previews where it stops
    else if (k == Kind::Audio || k == Kind::Instrument) browserui::previewFile(a, ps);  // K-144: an instrument plays a note
    if ((k == Kind::Audio || k == Kind::Instrument) && fromKeys && !nav.repeat) nav.previewed = ps;
  }
  if (dbl) browserui::openFile(a, ps);
  switch (k) {
    case Kind::Audio:
      ui::Hint("Click or Up / Down: preview \xC2\xB7 double-click or Enter: new sampler channel \xC2\xB7 drag onto the rack, playlist (audio clip), a mixer slot (impulse) or a sampler");
      break;
    case Kind::Midi: ui::Hint("Double-click or drag onto the rack: import \xC2\xB7 drag onto the piano roll: add the notes to the pattern"); break;
    case Kind::Flp: ui::Hint("Double-click to open this FL Studio project"); break;
    case Kind::Project: ui::Hint("Double-click to open this project"); break;
    case Kind::Fst:
    case Kind::Preset:
      ui::Hint("Double-click: load into the open plugin window (or a new channel / the selected insert) \xC2\xB7 drag onto a plugin window, the rack or a mixer slot");
      break;
    case Kind::Chain: ui::Hint("Double-click: load on the selected mixer track \xC2\xB7 drag onto a mixer strip"); break;
    case Kind::Layer: ui::Hint("Double-click or drag onto the rack: add this layer with its channels"); break;
    case Kind::DrumKit:
      ui::Hint("Click: show the kit's instruments below, each one plays with a click \xC2\xB7 double-click or drag onto the rack: load the kit on drum pads");
      break;
    case Kind::Image: ui::Hint("Drag onto a Pixel Tone editor or channel to play this picture \xC2\xB7 double-click: load into the open Pixel Tone"); break;
    case Kind::Instrument:
      ui::Hint("Click: hear a note \xC2\xB7 double-click: new Multisampler channel \xC2\xB7 drag onto the rack, a channel or the Multisampler window");
      break;
    default: break;
  }
  devRow(ps);
  ImGui::PushID(ps.c_str());
  fileContextMenu(a, ps);
  ImGui::PopID();
  browserui::fileDragSource(ps);
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) fops.browserDrag = ps;  // K-18: a move inside the browser
}

void dirTree(App& a, const fs::path& dir, int depth, float baseIndent = 12.0f) {
  if (depth > 12) return;
  const DirCache& d = listDir(dir, a.now);
  const float indent = baseIndent + depth * 14.0f;
  if (d.pending) emptyLine("Reading this folder", indent + 20.0f);
  for (const auto& sub : d.dirs) {
    std::string key = sub.string();
    // GitHub #58: a hidden folder is left out, or (Show hidden) drawn dimmed with its eye-off mark
    const bool hid = hiddenDirs.isHidden(key);
    if (hid && !showHidden) continue;
    const DimScope dim(hid);
    if (renameRow(a, sub, indent, ui::Icon::Folder, roleCol(role::kView))) continue;  // K-18
    eyeMark = hid;
    const bool open = treeNode(key, sub.filename().string().c_str(), -1, indent);
    if (hid && eyeHit) showFolder(a, key);
    if (nav.recording && !nav.now.empty()) nav.now.back().item = key;  // K-112c: the Delete key's folder
    devRow(key);
    folderRowExtras(a, sub);  // K-18: drag, drop into, menu
    if (open) dirTree(a, sub, depth + 1, baseIndent);
  }
  for (const auto& f : d.files) fileRow(a, f, indent);
}

// Folder of FL Studio's shipped content (read in place) as a tree node.
void flFolderNode(App& a, const char* label, const fs::path& dir, float indent, uint32_t roleColour) {
  if (!isDirCached(dir, a.now)) return;
  const std::string d = dir.string();
  const bool hid = hiddenDirs.isHidden(d);  // GitHub #58
  if (hid && !showHidden) return;
  const DimScope dim(hid);
  eyeMark = hid;
  const bool open = treeNode(d, label, -1, indent, roleColour);
  if (hid && eyeHit) showFolder(a, d);
  ImGui::PushID(d.c_str());
  if (ImGui::BeginPopupContextItem("##flctx")) {
    hideMenuItem(a, d);
    collapseAllItem();
    ImGui::EndPopup();
  }
  ImGui::PopID();
  if (open) dirTree(a, dir, 0, indent + 14);
}

// --------------------------------------------------------------- presets

struct PresetCache {
  std::map<std::string, std::vector<PresetEntry>> byType;
  std::vector<std::string> types;
  std::vector<PresetEntry> chains;
  double stamp = -100;
};
PresetCache& presets(App& a) {
  static PresetCache c;
  if (a.now - c.stamp > 5.0) {
    c = PresetCache{};
    c.stamp = a.now;
    const std::string root = presetRoot(a.configDir());
    c.types = browse::libraryTypes(root);
    for (const auto& t : c.types) c.byType[t] = listPresets(root, t);
    c.chains = listChains(root);
  }
  return c;
}

void presetTreeRows(App& a, const std::vector<PresetEntry>& entries, const browse::PresetNode& node, const std::string& key, float indent) {
  for (const auto& f : node.folders) {
    const std::string k = key + "/" + f.name;
    if (treeNode(k, f.name.c_str(), static_cast<int>(f.count()), indent)) presetTreeRows(a, entries, f, k, indent + 14);
  }
  for (size_t i : node.presets) fileRow(a, entries[i].file, indent);
}

// Library presets of the plugin types that pass `want`, one node per plugin.
int presetLibrary(App& a, const std::function<bool(const PluginInfo&)>& want, float indent, const char* keyBase) {
  PresetCache& pc = presets(a);
  int shown = 0;
  for (const auto& type : pc.types) {
    const PluginInfo* info = findPlugin(type);
    if (!info || !want(*info)) continue;
    const auto& entries = pc.byType[type];
    if (entries.empty()) continue;
    ++shown;
    const std::string key = std::string(keyBase) + type;
    if (treeNode(key, info->name.c_str(), static_cast<int>(entries.size()), indent, info->kind == PluginKind::Generator ? role::kDraw : role::kSlice)) {
      static std::map<std::string, std::pair<size_t, browse::PresetNode>> trees;
      auto& t = trees[type];
      if (t.first != entries.size() || t.second.count() != entries.size()) t = {entries.size(), browse::buildPresetTree(entries)};
      presetTreeRows(a, entries, t.second, key, indent + 14);
    }
  }
  return shown;
}

// ---------------------------------------------------------------- plugins

void pluginRow(App& a, const PluginInfo& p, float indent, const char* detail, bool fav) {
  bool dbl = false;
  ui::Icon icon = p.kind == PluginKind::Generator ? ui::Icon::Plug : p.kind == PluginKind::Effect ? ui::Icon::Mixer : ui::Icon::Piano;
  bool starHit = false;
  RowNav rn;
  rn.pluginType = p.type.c_str();
  browserRow(p.type.c_str(), icon, p.name.c_str(), detail, indent, &dbl, 0, false, fav, &starHit, rn);
  if (starHit) host::setFavourite(p.type, !fav);  // K-16: the star toggles the favourite
  if (starHit) dbl = false;
  if (ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload("GL_PLUGIN", p.type.data(), p.type.size());
    ui::DragPreview(icon, p.name.c_str(), 0, p.type.c_str());
    ImGui::EndDragDropSource();
  }
  ImGui::PushID(p.type.c_str());
  if (ImGui::BeginPopupContextItem("##pctx")) {
    if (ImGui::MenuItem(fav ? i18n::tr("Remove from favourites") : i18n::tr("Add to favourites"))) host::setFavourite(p.type, !fav);
    if (ImGui::MenuItem(i18n::tr("Plugin picker"), keys::label("view.pluginPicker"))) browserui::togglePluginPicker();
    ImGui::EndPopup();
  }
  ImGui::PopID();
  ObjectId target = a.settingsChannel != kNoId ? a.settingsChannel : a.selChannel;
  if (dbl) {
    if (p.kind == PluginKind::Generator && livelook::active(a)) {
      // hunt-clips4-1119: in Clips an instrument goes onto the selected MIDI track (replacing its
      // instrument), as a drop on it does; with an audio or group track (or none) selected, onto a
      // new MIDI track. It made a channel of its own, shown as a new track, with its editor open.
      const Song& s = a.doc.song();
      const int used = trackmodes::usedTrackCount(s);
      int t = livelook::selectedTrack(a);
      if (t < 0 || t >= used || trackmodes::modeOf(s, t) == TrackMode::Audio) {
        t = used;
      }
      browserui::DropPlace place;
      place.track = t;
      browserui::performPluginDrop(a, p.type, browse::DropTarget::Playlist, place);
    } else if (p.kind == PluginKind::Generator) {
      a.showNewInstrument(a.addInstrument(p.type));
    } else if (p.kind == PluginKind::Effect && livelook::active(a)) {
      // hunt-clips4-1119: in Clips an effect goes onto the selected track (as a drop on its title), or
      // Main or a return when that is chosen, and shows in the device band. Opening it as the effect
      // window pinned the band to that mixer track whatever was selected next.
      const Song& s = a.doc.song();
      const int t = livelook::selectedTrack(a);
      const MixerTrack* bus = livelook::chosenBus(a);
      browserui::DropPlace place;
      if (!bus && t >= 0 && t < trackmodes::usedTrackCount(s)) {
        place.track = t;
        browserui::performPluginDrop(a, p.type, browse::DropTarget::Playlist, place);
      } else {
        const ObjectId to = bus ? bus->id : a.selMixer;
        place.mixer = to;
        if (browserui::performPluginDrop(a, p.type, browse::DropTarget::MixerTrack, place) && bus) {
          livelook::busEffectAdded(a, to);
        }
      }
    } else if (p.kind == PluginKind::Effect) {
      if (const MixerTrack* t = a.doc.song().mixerTrack(a.selMixer))
        for (int k = 0; k < kEffectSlots; ++k)
          if (t->slots[static_cast<size_t>(k)].plugin.empty()) {
            a.doc.setSlotPlugin(t->id, k, p.type);
            a.fxEditor = {t->id, k};
            break;
          }
    } else if (target != kNoId) {
      a.doc.addNoteFx(target, p.type);
      a.settingsChannel = target;
    }
  }
  ui::Hint(p.name + " \xC2\xB7 " + p.category + "   " +
           (p.kind == PluginKind::Generator && livelook::active(a) ? "(double-click: onto the selected MIDI track, or a new one \xC2\xB7 drag onto a track \xC2\xB7 star: favourite)"
            : p.kind == PluginKind::Generator ? "(double-click or drag onto the channel rack to add \xC2\xB7 star: favourite)"
            : p.kind == PluginKind::Effect  ? "(double-click to insert on the selected mixer track, or drag onto a strip or slot)"
                                            : "(double-click to add to the selected channel's note effects)"));
}

// Built-in plugins of one kind, by category (collapsible).
// K-112c (checkpoint 48): `only` (non-empty): that category's plugins alone, as one flat list (the
// Clips browser's filter chips).
// N48-16: `flat` (Clips, no kind chip lit): one list of every device, by name, as the reference's
// browser, whose tags filter one result list (the chips above are the kinds, so no folders repeat them).
void builtinPlugins(App& a, PluginKind kind, float indent, const char* keyBase, const std::string& only = std::string(), bool flat = false) {
  const host::PluginPrefs prefs = host::pluginPrefs();
  if (flat && only.empty()) {
    std::vector<const PluginInfo*> all;
    for (const auto& p : pluginCatalog())
      if (p.kind == kind && !p.hidden) all.push_back(&p);
    std::sort(all.begin(), all.end(), [](const PluginInfo* x, const PluginInfo* y) { return x->name < y->name; });
    for (const PluginInfo* p : all) pluginRow(a, *p, indent, nullptr, prefs.favourites.count(p->type) > 0);
    return;
  }
  std::map<std::string, std::vector<const PluginInfo*>> byCat;
  for (const auto& p : pluginCatalog())
    if (p.kind == kind && !p.hidden) byCat[p.category.empty() ? "Other" : p.category].push_back(&p);
  for (auto& [cat, list] : byCat) {
    std::sort(list.begin(), list.end(), [](const PluginInfo* x, const PluginInfo* y) { return x->name < y->name; });
    if (!only.empty()) {
      if (cat == only)
        for (const PluginInfo* p : list) pluginRow(a, *p, indent, nullptr, prefs.favourites.count(p->type) > 0);
      continue;
    }
    const std::string key = std::string(keyBase) + cat;
    if (!treeNode(key, cat.c_str(), static_cast<int>(list.size()), indent, browserui::categoryRole(cat, static_cast<int>(kind)))) continue;
    for (const PluginInfo* p : list) pluginRow(a, *p, indent + 14, nullptr, prefs.favourites.count(p->type) > 0);
  }
}

// K-73: the installed plugins the browser lists, by group and sorted. Worked out again only when the
// plugins, their grouping or the plugin settings change: with a few thousand plugins, doing it every
// frame (and drawing every row of an open group) held each frame up.
struct InstalledList {
  size_t count = ~size_t(0);
  const void* groups = nullptr;
  uint64_t prefsGen = ~uint64_t(0);
  std::shared_ptr<const host::GroupSnapshot> keep;  // the grouping the key points at, alive
  int total = 0;
  struct Group {
    std::string key, title;
    std::vector<std::pair<const PluginInfo*, const char*>> plugins;  // plugin, format label
  };
  std::vector<Group> byGroup;
};

void buildInstalled(App& a, InstalledList& out, const std::vector<const PluginInfo*>& all) {
  std::vector<const PluginInfo*> list;
  for (const PluginInfo* p : all) {
    std::string fmt, uid;
    if (host::splitType(p->type, fmt, uid) && !host::formatEnabled(fmt)) continue;
    if (!host::listedInBrowser(p->type)) continue;  // J-147: one format per plugin, no Gridline Suite builds
    if (!collabui::pluginAllowed(a, p->type)) continue;  // J-111: not in a collaborative project
    list.push_back(p);
  }
  const host::PluginPrefs prefs = host::pluginPrefs();
  auto group = [&prefs](const PluginInfo* p) {
    auto it = prefs.categories.find(p->type);
    return it == prefs.categories.end() ? p->category : it->second;
  };
  std::map<std::string, std::vector<const PluginInfo*>> byGroup;
  for (const PluginInfo* p : list)
    byGroup[(p->kind == PluginKind::Generator ? "Instruments \xC2\xB7 " : "Effects \xC2\xB7 ") + group(p)].push_back(p);
  out.total = static_cast<int>(list.size());
  out.byGroup.clear();
  for (auto& [g, ps] : byGroup) {
    std::sort(ps.begin(), ps.end(), [](const PluginInfo* x, const PluginInfo* y) { return x->name < y->name; });
    InstalledList::Group grp{"##inst" + g, g, {}};
    for (const PluginInfo* p : ps) {
      std::string fmtId, fmtUid;
      const host::Format* fmt = host::splitType(p->type, fmtId, fmtUid) ? host::findFormat(fmtId) : nullptr;
      grp.plugins.push_back({p, fmt ? fmt->label : ""});
    }
    out.byGroup.push_back(std::move(grp));
  }
}

void installedPlugins(App& a, float indent) {
  const auto& P = pal();
  const host::ScanStatus ss = host::scanStatus();
  static InstalledList cached;
  {
    const std::vector<const PluginInfo*> all = dynamicPlugins();
    std::shared_ptr<const host::GroupSnapshot> groups = host::pluginGroups();
    const uint64_t pg = host::pluginPrefsGeneration();
    if (cached.count != all.size() || cached.groups != groups.get() || cached.prefsGen != pg) {
      buildInstalled(a, cached, all);
      cached.count = all.size();
      cached.groups = groups.get();
      cached.keep = std::move(groups);
      cached.prefsGen = pg;
    }
  }
  const host::PluginPrefs prefs = host::pluginPrefs();
  if (!treeNode("##installed", "Installed", cached.total, indent, role::kMenu)) return;
  ImGui::Dummy(ImVec2(0, 2));
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent + 14);
  if (ss.running && !ss.searching.empty()) {  // K-71: a big folder takes a while to search
    ui::Label("Looking for plugins");
  } else if (ss.running) {
    const std::string cur = host::scanCurrentLabel(ss);
    ui::Label(("Scanning " + std::to_string(std::min(ss.done + 1, std::max(1, ss.total))) + "/" + std::to_string(ss.total) + "  " + cur).c_str());
  } else {
    if (ui::TextButton("Rescan", false, 0, "Look for new or updated plugins (right-click: rescan everything, including failed ones)"))
      { host::startScan(host::selfExecutablePath(), false); a.scanByUser = true; }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) { host::startScan(host::selfExecutablePath(), true); a.scanByUser = true; }
    ImGui::SameLine(0, 6);
    if (ui::TextButton("Manage", false, 0, "Plugin manager: folders, formats, failed plugins, sandbox, favourites")) a.showPluginManager = true;
    if (ss.failed > 0) {
      ImGui::SameLine(0, 8);
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 3);
      ImGui::TextColored(theme::vec(P.textFaint), i18n::tr("%d failed"), ss.failed);
      if (ImGui::IsItemHovered()) {
        std::string tip = "Blacklisted (crashed, hung or failed to load; rescanned when updated):";
        for (const auto& [b, why] : host::blacklist()) tip += "\n" + fs::path(b).filename().string() + ": " + why;
        ui::Tooltip(tip.c_str());
      }
    }
  }
  if (cached.byGroup.empty()) {
    emptyLine("No plugins found", indent + 20);
    return;
  }
  for (const InstalledList::Group& g : cached.byGroup) {
    if (!treeNode(g.key, g.title.c_str(), static_cast<int>(g.plugins.size()), indent + 14, role::kMenu)) continue;
    for (const auto& [p, label] : g.plugins) {
      // K-73: a row out of sight takes its place without being drawn (an open group of hundreds).
      if (!ImGui::IsRectVisible(ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x), gRowH))) {
        ImGui::Dummy(ImVec2(1, gRowH));
        ImGui::PushID(p->type.c_str());
        const ImGuiID rowId = ImGui::GetID("##row");  // K-160: the keys can move onto it (it is then scrolled into view)
        ImGui::PopID();
        navNote(indent + 28, 0, false, {}, rowId);
        continue;
      }
      pluginRow(a, *p, indent + 28, label, prefs.favourites.count(p->type) > 0);
    }
  }
}

// ---------------------------------------------------------- the sections

void sectionCurrentProject(App& a) {
  const Song& s = a.doc.song();
  if (!sectionHeader("Current project", -1, true, role::kPlay, ui::Icon::Song)) return;
  const float in = 12;
  if (treeNode("##cp.pat", "Patterns", static_cast<int>(s.patterns.size()), in, role::kPlay)) {
    bool firstPat = true;
    for (const auto& p : s.patterns) {
      const ObjectId pid = p.id;
      const Rgb color = p.color;
      const std::string name = p.name;
      bool dbl = false;
      const std::string id = "##pat" + std::to_string(pid);
      if (browserRow(id.c_str(), ui::Icon::Pattern, name.c_str(), nullptr, in + 14, &dbl, theme::rgb(color), pid == a.curPattern))
        a.selectPattern(pid);
      if (firstPat) devNoteRect("brpat0"), firstPat = false;
      if (ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload("GL_PATTERN", &pid, sizeof pid);
        ui::DragPreview(ui::Icon::Pattern, name.c_str(), theme::rgb(color));
        ImGui::EndDragDropSource();
      }
      const uint64_t rev = a.doc.revision();
      if (ImGui::BeginPopupContextItem((id + "menu").c_str())) {
        patternContextMenu(a, pid);
        ImGui::EndPopup();
      }
      ui::Hint("Click: select the pattern \xC2\xB7 drag onto the playlist to place it \xC2\xB7 right-click: rename & options");
      if (a.doc.revision() != rev) break;
    }
  }
  if (treeNode("##cp.ch", "Channels", static_cast<int>(s.channels.size()), in, role::kDraw)) {
    for (const auto& c : s.channels) {
      bool dbl = false;
      const PluginInfo* info = findPlugin(c.plugin.type);
      const std::string id = "##ch" + std::to_string(c.id);
      RowNav rn;
      rn.pluginType = c.plugin.type.c_str();
      if (browserRow(id.c_str(), ui::Icon::Plug, c.name.c_str(), info ? info->name.c_str() : "", in + 14, &dbl, theme::rgb(c.color),
                     c.id == a.selChannel, false, nullptr, rn))
        a.selectChannel(c.id);
      if (dbl) a.settingsChannel = c.id;
      ui::Hint("Click: select \xC2\xB7 double-click: open the channel");
    }
  }
  int fx = 0;
  for (const auto& m : s.mixer)
    for (const auto& sl : m.slots) fx += !sl.plugin.empty();
  if (treeNode("##cp.fx", "Effects", fx, in, role::kSlice)) {
    for (size_t i = 0; i < s.mixer.size(); ++i)
      for (int k = 0; k < kEffectSlots; ++k) {
        const auto& sl = s.mixer[i].slots[static_cast<size_t>(k)];
        const PluginInfo* info = sl.plugin.empty() ? nullptr : findPlugin(sl.plugin.type);
        if (!info) continue;
        bool dbl = false;
        const std::string id = "##fx" + std::to_string(s.mixer[i].id) + "." + std::to_string(k);
        const std::string where = mixerTrackName(s, i);
        RowNav rn;
        rn.pluginType = sl.plugin.type.c_str();
        if (browserRow(id.c_str(), ui::Icon::Mixer, info->name.c_str(), where.c_str(), in + 14, &dbl, 0,
                       a.fxEditor == std::make_pair(s.mixer[i].id, k), false, nullptr, rn))
          a.selMixer = s.mixer[i].id;
        if (dbl) a.fxEditor = {s.mixer[i].id, k};
        ui::Hint("Click: select the mixer track \xC2\xB7 double-click: open the effect");
      }
  }
  size_t inPatterns = 0;  // J-173: pattern automation clips are listed too ("in <pattern>")
  for (const auto& p : s.patterns) inPatterns += p.automation.size();
  const std::vector<ParamId> macros = macro::assignedMacros(s);  // K-246: the assigned macros, ready to automate
  if (treeNode("##cp.auto", "Automation", static_cast<int>(s.automations.size() + inPatterns + macros.size()), in, role::kGraph)) {
    for (const auto& ac : s.automations) {
      bool dbl = false;
      const std::string id = "##ac" + std::to_string(ac.id);
      browserRow(id.c_str(), ui::Icon::Draw, ac.name.c_str(), nullptr, in + 14, &dbl, theme::rgb(ac.color));
      if (dbl) openAutomationEditor(a, ac.id);
      ui::Hint("Double-click: edit the automation clip");
    }
    ObjectId openPat = kNoId;
    ParamId openTgt{};
    for (const auto& p : s.patterns)
      for (const auto& ac : p.automation) {
        bool dbl = false;
        const std::string id = "##pa" + std::to_string(p.id) + "." + std::to_string(ac.owner) + "." + std::to_string(ac.index);
        const std::string name = patternAutoName(s, ac), where = std::string(i18n::tr("in")) + " " + p.name;
        browserRow(id.c_str(), ui::Icon::Draw, name.c_str(), where.c_str(), in + 14, &dbl,
                   theme::rgb(ac.color == AutomationClip{}.color ? p.color : ac.color));
        if (dbl) openPat = p.id, openTgt = ParamId{ac.owner, ac.index};
        ui::Hint("Automation in a pattern \xC2\xB7 double-click: edit it");
      }
    if (openPat != kNoId) openPatternAutomation(a, openPat, openTgt);
    ParamId automate{kNoId, 0};
    for (ParamId pid : macros) {  // K-246
      bool dbl = false;
      const std::string id = "##mac" + std::to_string(pid.packed());
      const std::string name = paramDisplayName(s, pid);
      const size_t n = macro::links(s, pid.owner, static_cast<int>(pid.index - kLayerMacroBase)).size();
      const std::string where = std::to_string(n) + " " + (n == 1 ? i18n::tr("control") : i18n::tr("controls"));
      browserRow(id.c_str(), ui::Icon::Plug, name.c_str(), where.c_str(), in + 14, &dbl);
      if (dbl) automate = pid;
      if (ImGui::BeginPopupContextItem((id + "menu").c_str())) {
        knobContextMenu(a, pid);
        ImGui::EndPopup();
      }
      ui::Hint("Macro Â· double-click: a new automation clip for it Â· right-click: automation and links");
    }
    if (automate.owner != kNoId) createAutomationClip(a, automate);
  }
  // Samples used by the project's channels (preview, drag elsewhere), listed
  // again only when the project changes.
  // K-17: every audio file the project refers to (channel samples, audio clips' channels,
  // the audio editor's edited takes, impulse responses, recordings, renders, stems, slices).
  std::vector<std::string> used;
  for (const auto& f : projectFiles(a))
    if (browse::kindOf(f) == Kind::Audio) used.push_back(f);
  if (treeNode("##cp.smp", "Samples used", static_cast<int>(used.size()), in, role::kPaint))
    for (const auto& u : used) fileRow(a, u, in + 14);
  // Audio saved with the project (recordings, audio editor renders).
  if (!a.projectPath.empty()) {
    const fs::path audio = fs::path(a.projectPath).parent_path() / "Audio";
    if (isDirCached(audio, a.now) && treeNode("##cp.audio", "Project audio", -1, in, role::kDelete)) dirTree(a, audio, 0, in + 14);
  }
  ImGui::Dummy(ImVec2(0, 4));
}

void sectionRecent(App& a) {
  if (!sectionHeader("Recent files", static_cast<int>(a.recentFiles.size()), false, role::kView)) return;
  for (const auto& r : a.recentFiles) fileRow(a, fs::path(r), 12);
  if (a.recentFiles.empty()) emptyLine("No recent projects");
}

void sectionPluginDatabase(App& a) {
  if (!sectionHeader("Plugin database", -1, true, role::kDraw, ui::Icon::Plug)) return;
  {  // K-16: the starred plugins (built-in and installed) first, draggable like the others
    const host::PluginPrefs prefs = host::pluginPrefs();
    std::vector<const PluginInfo*> favs;
    for (const auto& t : prefs.favourites)
      if (const PluginInfo* p = findPlugin(t); p && collabui::pluginAllowed(a, p->type)) favs.push_back(p);
    std::sort(favs.begin(), favs.end(), [](const PluginInfo* x, const PluginInfo* y) { return x->name < y->name; });
    if (treeNode("##pdb.fav", "Favourites", static_cast<int>(favs.size()), 12, role::kStamp)) {
      for (const PluginInfo* p : favs) pluginRow(a, *p, 26, nullptr, true);
      if (favs.empty()) emptyLine("Click a plugin's star (or right-click: Add to favourites)", 40);
    }
  }
  installedPlugins(a, 12);
  if (treeNode("##pdb.gen", "Generators", -1, 12, role::kDraw)) builtinPlugins(a, PluginKind::Generator, 26, "##pdb.g.");
  if (treeNode("##pdb.fx", "Effects", -1, 12, role::kSlice)) builtinPlugins(a, PluginKind::Effect, 26, "##pdb.e.");
  if (treeNode("##pdb.nfx", "Note effects", -1, 12, role::kSnap)) builtinPlugins(a, PluginKind::NoteFx, 26, "##pdb.n.");
  ImGui::Dummy(ImVec2(0, 4));
}

// K-112b: the Logic layout's Library (the plugin database, out of the browser there): every
// instrument and effect, built-in and installed, with the favourites first; `filter` lists the
// plugins that match it instead. The rows are the browser's (drag, double-click, star, menu).
void libraryTree(App& a, const std::string& filter) {
  const host::PluginPrefs prefs = host::pluginPrefs();
  if (filter.find_first_not_of(' ') != std::string::npos) {
    const browse::Query q = browse::parseQuery(filter);
    std::vector<const PluginInfo*> plugs;
    for (const auto& p : pluginCatalog())
      if (!p.hidden && browse::matchesPlugin(p, q, prefs.favourites.count(p.type) > 0)) plugs.push_back(&p);
    for (const PluginInfo* p : dynamicPlugins()) {
      std::string fmt, uid;
      if (host::splitType(p->type, fmt, uid) && !host::formatEnabled(fmt)) continue;
      if (!host::listedInBrowser(p->type) || !collabui::pluginAllowed(a, p->type)) continue;
      if (browse::matchesPlugin(*p, q, prefs.favourites.count(p->type) > 0)) plugs.push_back(p);
    }
    for (const PluginInfo* p : plugs) pluginRow(a, *p, 4, p->category.c_str(), prefs.favourites.count(p->type) > 0);
    if (plugs.empty()) emptyLine("No instrument or effect has that name", 8);
    return;
  }
  std::vector<const PluginInfo*> favs;
  for (const auto& t : prefs.favourites)
    if (const PluginInfo* p = findPlugin(t); p && collabui::pluginAllowed(a, p->type)) favs.push_back(p);
  std::sort(favs.begin(), favs.end(), [](const PluginInfo* x, const PluginInfo* y) { return x->name < y->name; });
  if (!favs.empty() && treeNode("##lib.fav", "Favourites", static_cast<int>(favs.size()), 0, role::kStamp))
    for (const PluginInfo* p : favs) pluginRow(a, *p, 14, nullptr, true);
  if (treeNode("##lib.gen", "Instruments", -1, 0, role::kDraw)) builtinPlugins(a, PluginKind::Generator, 14, "##lib.g.");
  if (treeNode("##lib.fx", "Audio effects", -1, 0, role::kSlice)) builtinPlugins(a, PluginKind::Effect, 14, "##lib.e.");
  if (treeNode("##lib.nfx", "Note effects", -1, 0, role::kSnap)) builtinPlugins(a, PluginKind::NoteFx, 14, "##lib.n.");
  installedPlugins(a, 0);
}

void sectionPluginPresets(App& a) {
  if (!sectionHeader("Plugin presets", -1, false, role::kStamp)) return;
  int n = presetLibrary(a, [](const PluginInfo& p) { return p.kind != PluginKind::Generator; }, 12, "##pp.");
  const std::string fl = browserui::flDataDir();
  if (!fl.empty()) flFolderNode(a, "FL Studio originals (.fst)", fs::path(fl) / "Patches" / "Plugin presets", 12, role::kMenu);
  if (n == 0 && fl.empty()) emptyLine("Save presets from a plugin window");
  ImGui::Dummy(ImVec2(0, 4));
}

void sectionChannelPresets(App& a) {
  if (!sectionHeader("Channel presets", -1, false, role::kSnap)) return;
  int n = presetLibrary(a, [](const PluginInfo& p) { return p.kind == PluginKind::Generator; }, 12, "##chp.");
  const std::string fl = browserui::flDataDir();
  if (!fl.empty()) flFolderNode(a, "FL Studio channel presets", fs::path(fl) / "Patches" / "Channel presets", 12, role::kMenu);
  if (n == 0 && fl.empty()) emptyLine("Save instrument presets from a channel");
  ImGui::Dummy(ImVec2(0, 4));
}

void sectionMixerPresets(App& a) {
  if (!sectionHeader("Mixer presets", -1, false, role::kSlice, ui::Icon::Mixer)) return;
  PresetCache& pc = presets(a);
  if (!pc.chains.empty() && treeNode("##mp.chains", "Effect chains", static_cast<int>(pc.chains.size()), 12, role::kSlice)) {
    static std::pair<size_t, browse::PresetNode> tree;
    if (tree.first != pc.chains.size() || tree.second.count() != pc.chains.size()) tree = {pc.chains.size(), browse::buildPresetTree(pc.chains)};
    presetTreeRows(a, pc.chains, tree.second, "##mp.chains", 26);
  }
  const std::string fl = browserui::flDataDir();
  if (!fl.empty()) flFolderNode(a, "FL Studio mixer presets", fs::path(fl) / "Patches" / "Mixer presets", 12, role::kMenu);
  if (pc.chains.empty() && fl.empty()) emptyLine("Save chains from a mixer track's menu");
  ImGui::Dummy(ImVec2(0, 4));
}

// K-151: swing presets (factory and the user's); double-click or drag onto the channel rack applies one.
void swingPresetRow(App& a, const groove::Preset& p, float indent) {
  const std::string full = p.folder.empty() ? p.name : p.folder + "/" + p.name;
  const std::string id = (p.factory ? "##swf." : "##swu.") + full;
  const Song& s = a.doc.song();
  const bool on = s.groove.preset == full && groove::matches(s, p);
  bool dbl = false;
  const std::string feel = groove::feelText(p.shape, p.amount);
  browserRow(id.c_str(), ui::Icon::Groove, p.name.c_str(), "", indent, &dbl, roleCol(role::kGraph), on);
  ui::Hint(feel + " \xC2\xB7 double-click or drag onto the channel rack to use it");
  if (ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload("GL_SWING", full.data(), full.size());
    ui::DragPreview(ui::Icon::Groove, p.name.c_str());
    ImGui::EndDragDropSource();
  }
  ImGui::PushID(id.c_str());
  if (ImGui::BeginPopupContextItem("##swctx")) {
    if (ImGui::MenuItem(i18n::tr("Use it"))) grooveui::apply(a, p);
    if (ImGui::MenuItem(i18n::tr("Groove editor..."))) grooveui::apply(a, p), a.showGroove = true;
    if (!p.factory) {
      if (ImGui::MenuItem(i18n::tr("Export..."))) {
        groove::Preset copy = p;
        menus::fileDialog(a, i18n::tr("Export the swing preset"), true, {".json"}, safePresetName(p.name) + ".json", [&a, copy](const std::string& path) {
          std::string err;
          if (groove::savePresetFile(path, copy, &err)) a.notify("Exported swing preset " + fs::u8path(path).filename().u8string());
          else a.notify("Could not export the swing preset", true, err);
        });
      }
      if (ImGui::MenuItem(i18n::tr("Delete"))) {
        groove::deleteUserPreset(p);
        grooveui::refresh();
      }
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  if (dbl) grooveui::apply(a, p);
}

void sectionSwingPresets(App& a) {
  const auto& list = grooveui::presets(a);
  if (!sectionHeader("Swing presets", static_cast<int>(list.size()), false, role::kGraph, ui::Icon::Groove)) return;
  if (treeNode("##sw.factory", "Factory", -1, 12, role::kGraph))
    for (const groove::Preset& p : list)
      if (p.factory) swingPresetRow(a, p, 26);
  std::vector<PresetEntry> user;
  for (const groove::Preset& p : list)
    if (!p.factory) user.push_back({p.name, p.folder, p.file});
  if (!user.empty() && treeNode("##sw.user", "My presets", static_cast<int>(user.size()), 12, role::kGraph)) {
    static std::pair<size_t, browse::PresetNode> tree;
    if (tree.first != user.size() || tree.second.count() != user.size()) tree = {user.size(), browse::buildPresetTree(user)};
    std::function<void(const browse::PresetNode&, const std::string&, float)> rows = [&](const browse::PresetNode& node, const std::string& key,
                                                                                        float indent) {
      for (const auto& f : node.folders) {
        const std::string k = key + "/" + f.name;
        if (treeNode(k, f.name.c_str(), static_cast<int>(f.count()), indent)) rows(f, k, indent + 14);
      }
      for (size_t i : node.presets)
        for (const groove::Preset& p : list)
          if (!p.factory && p.file == user[i].file) swingPresetRow(a, p, indent);
    };
    rows(tree.second, "##sw.user", 26);
  }
  if (user.empty()) emptyLine("Save your own from the swing preset menu beside the rack's Swing knob");
  ImGui::Dummy(ImVec2(0, 4));
}

// 0.7.9: LFO presets (a whole source's shape, rate, restart and knobs; never its targets).
// Double-click loads one into the selected source (or makes a new one when none is selected).
void lfoPresetRow(App& a, const lfo::Preset& p, float indent) {
  const std::string full = p.folder.empty() ? p.name : p.folder + "/" + p.name;
  const std::string id = (p.factory ? "##lff." : "##lfu.") + full + p.file;
  bool dbl = false;
  const char* name = p.factory ? i18n::tr(p.name.c_str()) : p.name.c_str();
  browserRow(id.c_str(), ui::Icon::Sine, name, "", indent, &dbl, roleCol(role::kGraph), false);
  {
    const std::string what = std::string(i18n::tr(lfo::shapeName(p.lfo.shape))) + " " + lfo::rateLabel(p.lfo);
    std::vector<char> b(what.size() + 256);
    std::snprintf(b.data(), b.size(), i18n::tr("%s \xC2\xB7 double-click: load it into the selected LFO (or a new one)"), what.c_str());
    ui::Hint(std::string(b.data()));
  }
  const Song& s = a.doc.song();
  const ObjectId sel = s.lfo(lfoui::selected()) && s.lfo(lfoui::selected())->kind == LfoKind::Lfo ? lfoui::selected() : kNoId;
  ImGui::PushID(id.c_str());
  if (ImGui::BeginPopupContextItem("##lfctx")) {
    if (ImGui::MenuItem(i18n::tr("New LFO from it"))) lfoui::usePreset(a, p, kNoId), lfoui::toggleOpen(a);
    if (ImGui::MenuItem(i18n::tr("Load into the selected LFO"), nullptr, false, sel != kNoId)) lfoui::usePreset(a, p, sel);
    if (!p.factory) {
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Delete"))) {
        lfo::deleteUserPreset(p);
        lfoui::refreshPresets();
      }
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  if (dbl) {
    lfoui::usePreset(a, p, sel);
    lfoui::toggleOpen(a);
  }
}

void sectionLfoPresets(App& a) {
  const auto& factory = lfo::presets();
  const auto& mine = lfoui::userPresets(a);
  if (!sectionHeader("LFO presets", static_cast<int>(factory.size() + mine.size()), false, role::kGraph, ui::Icon::Sine)) return;
  if (treeNode("##lf.factory", "Factory", -1, 12, role::kGraph))
    for (const lfo::Preset& p : factory) lfoPresetRow(a, p, 26);
  if (!mine.empty() && treeNode("##lf.user", "My presets", static_cast<int>(mine.size()), 12, role::kGraph)) {
    std::vector<PresetEntry> user;
    for (const lfo::Preset& p : mine) user.push_back({p.name, p.folder, p.file});
    const browse::PresetNode tree = browse::buildPresetTree(user);
    std::function<void(const browse::PresetNode&, const std::string&, float)> rows = [&](const browse::PresetNode& node, const std::string& key,
                                                                                        float indent) {
      for (const auto& f : node.folders) {
        const std::string k = key + "/" + f.name;
        if (treeNode(k, f.name.c_str(), static_cast<int>(f.count()), indent)) rows(f, k, indent + 14);
      }
      for (size_t i : node.presets) lfoPresetRow(a, mine[i], indent);
    };
    rows(tree, "##lf.user", 26);
  }
  if (mine.empty()) emptyLine("Save yours from an LFO's menu");
  ImGui::Dummy(ImVec2(0, 4));
}

// K-224: Stage room templates (factory and the user's own): double-click applies one to the room the
// Stage shows; the menu also starts a new room from it.
void stageRoomRow(App& a, const roomops::RoomTemplate& t, float indent) {
  const std::string id = (t.factory ? "##srf." : "##sru.") + t.folder + "/" + t.name;
  bool dbl = false;
  const char* name = t.factory ? i18n::tr(t.name.c_str()) : t.name.c_str();
  browserRow(id.c_str(), ui::Icon::Stage, name, "", indent, &dbl, roleCol(role::kGraph), false);
  {
    const std::string what = t.hint.empty() ? std::string(i18n::tr(mixops::roomTypeName(t.roomType))) : std::string(i18n::tr(t.hint.c_str()));
    std::vector<char> b(what.size() + 256);
    std::snprintf(b.data(), b.size(), i18n::tr("%s \xC2\xB7 double-click: apply it to the room the Stage shows"), what.c_str());
    ui::Hint(std::string(b.data()));
  }
  ImGui::PushID(id.c_str());
  if (ImGui::BeginPopupContextItem("##srctx")) {
    if (ImGui::MenuItem(i18n::tr("Apply to the room shown"))) stageui::applyRoomTemplate(a, t);
    if (ImGui::MenuItem(i18n::tr("New room from it"))) stageui::newRoomFrom(a, t);
    if (!t.factory && ImGui::MenuItem(i18n::tr("Delete..."))) stageui::confirmDeleteTemplate(a, t);
    ImGui::EndPopup();
  }
  ImGui::PopID();
  if (dbl) stageui::applyRoomTemplate(a, t);
}

void sectionStageRooms(App& a) {
  static std::vector<roomops::RoomTemplate> mine;
  static double listed = -10;
  if (a.now - listed > 2.0) mine = roomops::listUserTemplates(presetRoot(a.configDir())), listed = a.now;
  const auto& f = roomops::factoryTemplates();
  if (!sectionHeader("Stage rooms", static_cast<int>(f.size() + mine.size()), false, role::kGraph, ui::Icon::Stage)) return;
  if (treeNode("##sr.factory", "Factory", -1, 12, role::kGraph))
    for (const auto& t : f) stageRoomRow(a, t, 26);
  if (!mine.empty() && treeNode("##sr.user", "My templates", static_cast<int>(mine.size()), 12, role::kGraph))
    for (const auto& t : mine) stageRoomRow(a, t, 26);
  if (mine.empty()) emptyLine("Save your own from the Stage's rooms list (Templates)");
  ImGui::Dummy(ImVec2(0, 4));
}

// A folder section (FL content or Gridline's own folders).
void folderSection(App& a, const char* title, const fs::path& dir, uint32_t roleColour, const char* emptyText, bool create = false) {
  if (!isDirCached(dir, a.now)) {
    if (!create) return;
  }
  {
    ImGuiStorage* st = ImGui::GetStateStorage();
    if (forceOpen.erase(dir.string())) st->SetBool(ImGui::GetID(title), true);
  }
  const bool hid = hiddenDirs.isHidden(dir.string());  // GitHub #58
  if (hid && !showHidden) return;
  const DimScope dim(hid);
  eyeMark = hid;
  const bool open = sectionHeader(title, -1, false, roleColour);
  if (hid && eyeHit) showFolder(a, dir.string());
  const HeaderHit hh = lastHeader;
  if (ImGui::IsMouseHoveringRect(hh.min, hh.max) && ImGui::IsWindowHovered()) a.setHint(dir.string() + "   (right-click: new folder)");
  rootHeaderExtras(a, dir.string(), hh);  // K-18: drops move into it
  ImGui::PushID(title);
  if (rootHeaderMenu(hh, "##rootctx")) {
    ImGui::TextDisabled("%s", theme::fitText(dir.string().c_str(), 300));
    if (opItem("New folder", lockedWhy(a, dir.string(), true))) newFolderIn(a, dir.string());
    if (opItem(i18n::N_("Paste a link to download audio..."), lockedWhy(a, dir.string(), true))) urlimportui::downloadLinkToFolder(a, dir.string());
    revealItem(a, dir.string());  // K-445: where Gridline keeps it, in the system's file manager
    ImGui::Separator();
    hideMenuItem(a, dir.string());  // GitHub #58
    collapseAllItem();
    ImGui::EndPopup();
  }
  ImGui::PopID();
  if (!open) return;
  std::error_code ec;
  if (create && !isDirCached(dir, a.now)) fs::create_directories(dir, ec);
  const DirCache& d = listDir(dir, a.now);
  if (d.dirs.empty() && d.files.empty()) emptyLine(d.pending ? "Reading this folder" : emptyText);
  else dirTree(a, dir, 0);
  ImGui::Dummy(ImVec2(0, 4));
}

void sectionProjects(App& a) {
  const std::string fl = browserui::flDataDir();
  if (fl.empty()) return;
  if (!sectionHeader("Projects", -1, false, role::kLoop, ui::Icon::Song)) return;
  flFolderNode(a, "Demo projects", fs::path(fl) / "Demo projects", 12, role::kLoop);
  flFolderNode(a, "Templates", fs::path(fl) / "Templates", 12, role::kLoop);
  ImGui::Dummy(ImVec2(0, 4));
}

void sectionUserFolders(App& a) {
  for (size_t i = 0; i < folders.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    fs::path f(folders[i]);
    const bool hid = hiddenDirs.isHidden(folders[i]);  // GitHub #58
    if (hid && !showHidden) {
      ImGui::PopID();
      continue;
    }
    const DimScope dim(hid);
    if (forceOpen.erase(folders[i])) ImGui::GetStateStorage()->SetBool(ImGui::GetID(f.filename().string().c_str()), true);
    eyeMark = hid;
    bool open = sectionHeader(f.filename().string().c_str(), -1, false, role::kView, ui::Icon::Folder, false);
    if (hid && eyeHit) showFolder(a, folders[i]);
    const HeaderHit hh = lastHeader;
    if (ImGui::IsMouseHoveringRect(hh.min, hh.max) && ImGui::IsWindowHovered())
      a.setHint(folders[i] + "   " + i18n::tr("(right-click: new folder, refresh, remove from the browser)"));
    rootHeaderExtras(a, folders[i], hh);  // K-18: drops move into it
    if (rootHeaderMenu(hh, "##fmenu")) {
      ImGui::TextDisabled("%s", folders[i].c_str());
      if (opItem("New folder", lockedWhy(a, folders[i], true))) newFolderIn(a, folders[i]);
      if (opItem(i18n::N_("Paste a link to download audio..."), lockedWhy(a, folders[i], true))) urlimportui::downloadLinkToFolder(a, folders[i]);
      revealItem(a, folders[i]);  // K-445
      if (ImGui::MenuItem(i18n::tr("Refresh"))) {
        browserui::refreshFolderListings(a);
      }
      if (ImGui::MenuItem(i18n::tr("Remove from browser"))) {
        folders.erase(folders.begin() + static_cast<long>(i));
        saveFolders(a);
        ImGui::EndPopup();
        ImGui::PopID();
        break;
      }
      ImGui::Separator();
      hideMenuItem(a, folders[i]);  // GitHub #58
      collapseAllItem();
      ImGui::EndPopup();
    }
    if (open) dirTree(a, f, 0);
    ImGui::PopID();
  }
}

// GitHub #74: a folder tab (or a Clips / Smooth place) shows its folder's contents at the top level.
void folderTabContent(App& a, const std::string path) {
  const fs::path dir(path);
  if (!isDirCached(dir, a.now)) {
    emptyLine("This folder is not there any more (right-click its tab to close it)", 12);
    return;
  }
  const DirCache& d = listDir(dir, a.now);
  if (d.dirs.empty() && d.files.empty()) emptyLine(d.pending ? "Reading this folder" : "This folder is empty", 12);
  else dirTree(a, dir, 0, 4.0f);
  ImGui::Dummy(ImVec2(0, 4));
}

void sectionStarred(App& a) {
  const host::PluginPrefs prefs = host::pluginPrefs();
  std::vector<const PluginInfo*> favs;
  for (const auto& t : prefs.favourites)
    if (const PluginInfo* p = findPlugin(t)) favs.push_back(p);
  std::sort(favs.begin(), favs.end(), [](const PluginInfo* x, const PluginInfo* y) { return x->name < y->name; });
  if (sectionHeader("Favourite plugins", static_cast<int>(favs.size()), true, role::kDraw, ui::Icon::Plug)) {
    for (const PluginInfo* p : favs) pluginRow(a, *p, 12, nullptr, true);
    if (favs.empty()) emptyLine("Click a plugin's star (or right-click: Add to favourites)");
  }
  browse::Query q;
  q.tags = {kStarTag};
  auto files = browserui::index().search(q, 400);
  if (!showHidden && !hiddenDirs.empty())  // GitHub #58: starred files in hidden folders stay out too
    files.erase(std::remove_if(files.begin(), files.end(), [](const browse::FileMeta& m) { return hiddenDirs.covers(m.path); }), files.end());
  if (sectionHeader("Starred files", static_cast<int>(files.size()), true, role::kMenu)) {
    for (const auto& m : files) fileRow(a, m.path, 12);
    if (files.empty()) emptyLine("Right-click a file: Star");
  }
}

// ---------------------------------------------------------------- search

struct Results {
  std::string text;
  uint64_t gen = ~0ull;
  double stamp = -1;
  std::vector<browse::FileMeta> files;
};

int searchResults(App& a, const std::string& text) {
  static Results r;
  const uint64_t gen = browserui::index().generation();
  if (r.text != text || (r.gen != gen && a.now - r.stamp > 0.6)) {
    r.text = text;
    r.gen = gen;
    r.stamp = a.now;
    r.files = browserui::index().search(browse::parseQuery(text), 300);
  }
  const browse::Query q = browse::parseQuery(text);
  const host::PluginPrefs prefs = host::pluginPrefs();
  int shown = 0;
  // Plugins (built-in, then hosted).
  std::vector<const PluginInfo*> plugs;
  for (const auto& p : pluginCatalog())
    if (!p.hidden && browse::matchesPlugin(p, q, prefs.favourites.count(p.type) > 0)) plugs.push_back(&p);
  for (const PluginInfo* p : dynamicPlugins()) {
    std::string fmt, uid;
    if (host::splitType(p->type, fmt, uid) && !host::formatEnabled(fmt)) continue;
    if (!host::listedInBrowser(p->type)) continue;  // J-147
    if (!collabui::pluginAllowed(a, p->type)) continue;  // J-111
    if (browse::matchesPlugin(*p, q, prefs.favourites.count(p->type) > 0)) plugs.push_back(p);
  }
  if (!plugs.empty() && sectionHeader("Plugins##res", static_cast<int>(plugs.size()), true, role::kDraw, ui::Icon::Plug)) {
    for (const PluginInfo* p : plugs) pluginRow(a, *p, 12, p->category.c_str(), prefs.favourites.count(p->type) > 0);
    ImGui::Dummy(ImVec2(0, 4));
  }
  shown += static_cast<int>(plugs.size());
  // Files grouped by kind.
  static const std::pair<Kind, const char*> groups[] = {
      {Kind::Audio, i18n::N_("Samples")}, {Kind::Preset, i18n::N_("Presets")}, {Kind::Fst, i18n::N_("FL Studio presets")},
      {Kind::Chain, i18n::N_("Effect chains")}, {Kind::Midi, i18n::N_("MIDI files")}, {Kind::Score, i18n::N_("Scores")},
      {Kind::Project, i18n::N_("Projects")}, {Kind::Flp, i18n::N_("FL Studio projects")},
      {Kind::Shape, i18n::N_("Automation shapes")}, {Kind::Image, i18n::N_("Pictures")}, {Kind::Layer, i18n::N_("Layers")},
      {Kind::Instrument, i18n::N_("Multisample instruments")}, {Kind::DrumKit, i18n::N_("Drum kits")},
  };
  // GitHub #58: files in hidden folders are left out unless Show hidden is on
  auto listed = [](const browse::FileMeta& m) { return showHidden || !hiddenDirs.covers(m.path); };
  for (const auto& [kind, title] : groups) {
    int n = 0;
    for (const auto& m : r.files) n += m.kind == kind && listed(m);
    if (!n) continue;
    shown += n;
    if (!sectionHeader((std::string(title) + "##res").c_str(), n, true, kind == Kind::Audio ? role::kPaint : role::kStamp)) continue;
    for (const auto& m : r.files)
      if (m.kind == kind && listed(m)) fileRow(a, m.path, 12);
    ImGui::Dummy(ImVec2(0, 4));
  }
  return shown;
}

// ------------------------------------------------------------ info panel

constexpr float kInfoH = 128.0f;
constexpr float kInfoAudioH = 160.0f;

float currentInfoH() {
  if (selPath.empty()) return 0.0f;
  return browse::kindOf(selPath) == Kind::Audio ? kInfoAudioH : kInfoH;
}

// K-162: a drum kit's instruments in the info panel's preview box, two rows of pads; a click plays
// the instrument's loudest sample, a drag takes the whole kit.
void kitPreview(App& a, ImDrawList* dl, ImVec2 w0, ImVec2 w1, const drumkitui::Summary* kit) {
  const auto& P = pal();
  auto centred = [&](const char* t, ImU32 col) {
    const char* f = theme::fitText(t, w1.x - w0.x - 8);
    const float tw = a.fontRegular->CalcTextSizeA(theme::kFontCaption, 1e9f, 0, f).x;
    dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2((w0.x + w1.x - tw) * 0.5f, (w0.y + w1.y - theme::kFontCaption) * 0.5f), col, f);
  };
  if (!kit) return centred(i18n::tr("Reading the kit..."), P.textFaint);
  if (!kit->ok) return centred((std::string(i18n::tr("Cannot read this kit")) + ": " + kit->error).c_str(), theme::lit(P.danger));
  constexpr float kGap = 3.0f, kMinW = 62.0f;
  const float W = w1.x - w0.x, H = (w1.y - w0.y - kGap) * 0.5f;
  const int cols = std::max(2, static_cast<int>((W + kGap) / (kMinW + kGap)));
  const float cw = (W - kGap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
  const int n = static_cast<int>(kit->instruments.size());
  const int room = cols * 2;
  const int shown = n > room ? room - 1 : n;
  const ImU32 tint = theme::rgb(role::kPaint, 1.0f);
  for (int i = 0; i <= shown && i < room; ++i) {
    const bool more = i == shown;
    if (more && n <= room) break;
    const float x = w0.x + static_cast<float>(i % cols) * (cw + kGap), y = w0.y + static_cast<float>(i / cols) * (H + kGap);
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::PushID(i);
    const bool click = ImGui::InvisibleButton("##kitpad", ImVec2(cw, H));
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    browserui::fileDragSource(selPath);
    ImGui::PopID();
    if (trkLook(a)) {  // the Tracker: bevel pads (pressed while held)
      trackerview::bevelBox(dl, ImVec2(x, y), ImVec2(x + cw, y + H), held);
      if (hov && !held) dl->AddRectFilled(ImVec2(x + 2, y + 2), ImVec2(x + cw - 2, y + H - 2), theme::withAlpha(P.surface600, 0.6f));
    } else {
      dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cw, y + H), held ? theme::withAlpha(tint, 0.45f) : hov ? theme::withAlpha(tint, 0.28f) : theme::withAlpha(tint, 0.14f),
                        theme::kRadiusSm);
    }
    std::string label;
    if (more) {
      label = "+" + std::to_string(n - shown);
      if (hov) ui::Tooltip(i18n::tr("More instruments: load the kit to see them all"));
    } else {
      label = kit->instruments[static_cast<size_t>(i)];
      const std::string& smp = kit->previews[static_cast<size_t>(i)];
      if (click && !smp.empty()) browserui::previewFile(a, smp);
      if (hov) ui::Hint("Click: play this instrument \xC2\xB7 drag: the whole kit");
    }
    const char* f = theme::fitText(label.c_str(), cw - 8);
    const float tw = a.fontRegular->CalcTextSizeA(theme::kFontCaption, 1e9f, 0, f).x;
    dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(x + (cw - tw) * 0.5f, y + (H - theme::kFontCaption) * 0.5f), hov ? P.text : P.textDim, f);
  }
}

void infoPanel(App& a) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 p0 = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  const bool trk = trkLook(a);
  browse::FileMeta m;
  const bool known = browserui::index().lookup(selPath, m);
  if (!known) m = browse::Index::describe(selPath, false);
  const bool isAudio = m.kind == Kind::Audio;
  const float infoH = isAudio ? kInfoAudioH : kInfoH;
  if (trk) {  // the Tracker: a raised box on the band's face, a gap above it
    trackerview::bevelBox(dl, ImVec2(p0.x + sp::kPad, p0.y + sp::kGap), ImVec2(p0.x + w - sp::kPad, p0.y + infoH - sp::kGap));
  } else {
    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + infoH), P.surface900);
    dl->AddLine(p0, ImVec2(p0.x + w, p0.y), P.line);
  }
  const float pad = trk ? sp::kPad + sp::kGroup : theme::kS2;
  // Title + star + close (title is also draggable so file drag works alongside waveform scrubbing).
  const drumkitui::Summary* kit = m.kind == Kind::DrumKit ? drumkitui::summary(selPath) : nullptr;  // K-162: read on a worker
  const std::string name = kit && kit->ok && !kit->name.empty() ? kit->name : fs::path(selPath).filename().string();
  const float titleW = std::max(24.0f, w - 2 * pad - 48);
  ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, p0.y + 4));
  ImGui::InvisibleButton("##infotitle", ImVec2(titleW, 18));
  browserui::fileDragSource(selPath);
  if (ImGui::IsItemHovered()) ui::Hint("Drag into the playlist, channel rack, or a sampler");
  theme::textEllipsis(dl, a.fontBold, theme::kFontCaption + 1, ImVec2(p0.x + pad, p0.y + 6), titleW, P.text, name.c_str());
  ImGui::SetCursorScreenPos(ImVec2(p0.x + w - (trk ? pad + 42 : 46), p0.y + 3));
  {
    const bool st = std::find(m.tags.begin(), m.tags.end(), kStarTag) != m.tags.end();
    ImVec2 sp = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("##star", ImVec2(20, 20))) toggleStar(selPath);
    browserui::drawStar(dl, ImVec2(sp.x + 10, sp.y + 10), 6, st ? P.hot : P.textFaint, st);
    ui::Hint(st ? "Starred (click to remove the star)" : "Star this file (Starred tab)");
  }
  if (trk) {
    ImGui::SetCursorScreenPos(ImVec2(p0.x + w - pad - 18, p0.y + 5));
    if (trkIconButton(a, "closeinfo", ui::Icon::Close, false, 18, "Close the file info")) selPath.clear();
  } else {
    ImGui::SetCursorScreenPos(ImVec2(p0.x + w - 24, p0.y + 3));
    if (ui::IconButton("closeinfo", ui::Icon::Close, false, 20, "Close the file info")) selPath.clear();
  }
  // Waveform mini-view with live playhead and click/right-click/drag scrubbing (K-416).
  const ImVec2 w0(p0.x + pad, p0.y + 26), w1(p0.x + w - pad, p0.y + 26 + 40);
  if (trk) trackerview::bevelBox(dl, ImVec2(w0.x - 2, w0.y - 2), ImVec2(w1.x + 2, w1.y + 2), true);  // a sunken well, as the band's scopes
  else dl->AddRectFilled(w0, w1, P.well, theme::kRadiusSm);
  const std::vector<float> peaks = browse::decodePeaks(m.peaks);
  if (m.kind == Kind::DrumKit) {
    kitPreview(a, dl, w0, w1, kit);
  } else if (!peaks.empty()) {
    const float mid = (w0.y + w1.y) * 0.5f, hh = (w1.y - w0.y) * 0.5f - 2;
    const float bw = (w1.x - w0.x) / static_cast<float>(peaks.size());
    const ImU32 wc = theme::rgb(role::kPaint, 0.9f);
    const trackerview::Aliased hard(trk ? dl : nullptr);
    for (size_t i = 0; i < peaks.size(); ++i) {
      float x = w0.x + bw * static_cast<float>(i);
      float h = std::max(0.5f, peaks[i] * hh);
      dl->AddRectFilled(ImVec2(x + 0.5f, mid - h), ImVec2(x + std::max(1.0f, bw - 0.5f), mid + h), wc);
    }
    dl->AddLine(ImVec2(w0.x, mid), ImVec2(w1.x, mid), theme::withAlpha(wc, 0.5f));
  } else {
    const char* t = isAudio ? i18n::tr("Click to preview and analyse") : browse::kindName(m.kind);
    float tw = a.fontRegular->CalcTextSizeA(theme::kFontCaption, 1e9f, 0, t).x;
    dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2((w0.x + w1.x - tw) * 0.5f, (w0.y + w1.y - theme::kFontCaption) * 0.5f), P.textFaint, t);
  }
  const bool playingSel = isAudio && a.engine.previewing() && browserui::previewActivePath() == selPath;
  const bool pendingSel = playingSel && a.engine.previewPending();
  const float playNorm = playingSel && !pendingSel ? a.engine.previewPosition() : -1.0f;
  if (playingSel && playNorm >= 0.0f) {
    const float px = std::round(w0.x + std::clamp(playNorm, 0.0f, 1.0f) * (w1.x - w0.x));
    dl->AddRectFilled(w0, ImVec2(px, w1.y), theme::withAlpha(P.hot, 0.14f), trk ? 0.0f : theme::kRadiusSm);
    dl->AddLine(ImVec2(px, w0.y + 1), ImVec2(px, w1.y - 1), P.hot, 1.5f);
    dl->AddTriangleFilled(ImVec2(px - 3.5f, w0.y), ImVec2(px + 3.5f, w0.y), ImVec2(px, w0.y + 4.5f), P.hot);
  } else if (pendingSel) {
    dl->AddRect(w0, w1, theme::withAlpha(P.accent, 0.75f), trk ? 0.0f : theme::kRadiusSm, 0, 1.5f);
    const char* badge = i18n::tr("Sync...");
    const float btw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, badge).x;
    dl->AddRectFilled(ImVec2(w1.x - btw - 10, w0.y + 3), ImVec2(w1.x - 3, w0.y + 17), theme::withAlpha(P.surface950, 0.85f), 3.0f);
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(w1.x - btw - 6, w0.y + 4), P.accent, badge);
  }
  if (m.kind != Kind::DrumKit) {  // (a kit's instruments are buttons of their own)
    ImGui::SetCursorScreenPos(w0);
    const float waveW = std::max(1.0f, w1.x - w0.x);
    ImGui::InvisibleButton("##wave", ImVec2(waveW, w1.y - w0.y), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool wHov = ImGui::IsItemHovered();
    const bool wAct = ImGui::IsItemActive();
    static bool scrubbing = false;
    static float lastScrubX = -1e9f;
    if (isAudio) {
      const bool lDown = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && wHov;
      const bool rDown = ImGui::IsMouseClicked(ImGuiMouseButton_Right) && wHov;
      if (lDown || rDown) {
        const float mx = ImGui::GetIO().MousePos.x;
        const double norm = std::clamp(static_cast<double>(mx - w0.x) / static_cast<double>(waveW), 0.0, 0.999);
        browserui::scrubPreview(a, selPath, norm);
        scrubbing = true;
        lastScrubX = mx;
      } else if (scrubbing && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Right))) {
        const float mx = ImGui::GetIO().MousePos.x;
        if (std::fabs(mx - lastScrubX) >= 2.0f) {
          const double norm = std::clamp(static_cast<double>(mx - w0.x) / static_cast<double>(waveW), 0.0, 0.999);
          browserui::scrubPreview(a, selPath, norm);
          lastScrubX = mx;
        }
      } else if (scrubbing) {
        scrubbing = false;
      }
      if (wHov || wAct) ui::Hint("Click or right-click to play from here \xC2\xB7 drag to scrub");
    } else {
      browserui::fileDragSource(selPath);
      if (wHov) ui::Hint("Drag into the project");
    }
  }
  // K-407 + K-417: inline preview controls strip (Pitch transpose knob + Carry-on-drop + Start on + Speed).
  float factsY = w1.y + 5;
  if (isAudio) {
    const float sy = w1.y + 4;
    const float sh = 24.0f;
    const float cy = std::round(sy + sh * 0.5f);
    float lx = p0.x + pad;
    // 1. Pitch transpose knob (-12..+12 st, double-click resets to 0 st, right-click for carry-on-drop).
    float& pitchSt = browserui::previewPitchSt();
    const float kr = 9.0f;
    ImGui::SetCursorScreenPos(ImVec2(lx, cy - kr));
    ImGui::InvisibleButton("##pvpitch", ImVec2(kr * 2.0f, kr * 2.0f));
    const bool pHov = ImGui::IsItemHovered(), pAct = ImGui::IsItemActive();
    static float pitchDragStart = 0.0f;
    static float pitchDragY0 = 0.0f;
    if (ImGui::IsItemActivated()) {
      pitchDragStart = pitchSt;
      pitchDragY0 = ImGui::GetIO().MousePos.y;
    }
    if (pAct && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
      const float dy = pitchDragY0 - ImGui::GetIO().MousePos.y;
      const float next = std::clamp(std::round(pitchDragStart + dy / 6.0f), -12.0f, 12.0f);
      if (next != pitchSt) {
        pitchSt = next;
        browserui::syncPreviewControls(a);
      }
    }
    if (pHov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      pitchSt = 0.0f;
      browserui::syncPreviewControls(a);
    }
    if (pHov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##pvpitchctx");
    ui::DrawKnob(dl, ImVec2(std::round(lx + kr), cy), kr, (pitchSt + 12.0f) / 24.0f, true, pHov, pAct);
    if (pHov || pAct) ui::Hint("Preview pitch transpose (semitones) \xC2\xB7 drag up/down, double-click resets to 0 st, right-click for drop option");
    lx += kr * 2.0f + 4.0f;
    char pbuf[20];
    const int stInt = static_cast<int>(std::lround(pitchSt));
    if (stInt > 0) std::snprintf(pbuf, sizeof pbuf, "+%d st", stInt);
    else std::snprintf(pbuf, sizeof pbuf, "%d st", stInt);
    const float ptw = std::max(32.0f, a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, pbuf).x + 2.0f);
    ImGui::SetCursorScreenPos(ImVec2(lx, sy + 3));
    ImGui::InvisibleButton("##pvpitchlbl", ImVec2(ptw, sh - 6));
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      pitchSt = 0.0f;
      browserui::syncPreviewControls(a);
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##pvpitchctx");
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(lx, std::round(cy - theme::kFontLabel * 0.5f)),
                stInt != 0 ? P.hot : P.textDim, pbuf);
    lx += ptw + 4.0f;
    if (ImGui::BeginPopup("##pvpitchctx")) {
      if (ImGui::MenuItem(i18n::tr("Reset pitch (0 st)"), nullptr, false, stInt != 0)) {
        pitchSt = 0.0f;
        browserui::syncPreviewControls(a);
      }
      bool carry = browserui::previewCarryPitch();
      if (ImGui::MenuItem(i18n::tr("Carry pitch when dragging into project"), nullptr, carry)) {
        browserui::previewCarryPitch() = !carry;
      }
      ImGui::EndPopup();
    }
    // Right-aligned: Start on (1/8, 1/4, 1/2, 1 bar) and Speed (x1/2, x1, x2) pills.
    static const char* const kQuantLabels[4] = {"1/8", "1/4", "1/2", "1 bar"};
    static const char* const kSpeedLabels[3] = {"\xC3\x97" "1/2", "\xC3\x97" "1", "\xC3\x97" "2"};
    const bool syncOn = browserui::previewSync();
    int& qIdx = browserui::previewQuant();
    int& sIdx = browserui::previewSpeedIdx();
    qIdx = std::clamp(qIdx, 0, 3);
    sIdx = std::clamp(sIdx, 0, 2);
    const float pillH = 20.0f;
    const float pillY = std::round(cy - pillH * 0.5f);
    auto miniPill = [&](const char* id, float px, float pw, const char* text, bool lit, const char* hint) {
      ImGui::SetCursorScreenPos(ImVec2(px, pillY));
      const bool click = ImGui::InvisibleButton(id, ImVec2(pw, pillH));
      const bool hov = ImGui::IsItemHovered();
      const ImVec2 b0(px, pillY), b1(px + pw, pillY + pillH);
      if (trk) {
        trackerview::bevelBox(dl, b0, b1, lit && hov);
        if (lit) dl->AddRectFilled(ImVec2(b0.x + 1, b0.y + 1), ImVec2(b1.x - 1, b1.y - 1), theme::withAlpha(P.accent, hov ? 0.25f : 0.14f));
      } else {
        const ImU32 bg = lit ? (hov ? theme::mix(P.surface700, P.accent, 0.22f) : theme::mix(P.surface800, P.accent, 0.14f))
                             : (hov ? P.surface700 : P.surface800);
        dl->AddRectFilled(b0, b1, bg, 3.0f);
        dl->AddRect(b0, b1, lit ? theme::withAlpha(P.accent, 0.55f) : P.line, 3.0f);
      }
      const float tw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, text).x;
      dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(std::round(px + (pw - tw) * 0.5f), std::round(pillY + (pillH - theme::kFontLabel) * 0.5f)),
                  lit ? P.text : P.textFaint, text);
      if (hov) ui::Hint(hint);
      return click;
    };
    const float spdW = 36.0f, qW = 44.0f;
    const float spdX = p0.x + w - pad - spdW;
    const float qX = spdX - 4.0f - qW;
    // Optional Carry-pitch badge if pitch != 0 and space allows.
    const float carryW = 36.0f;
    if (stInt != 0 && lx + carryW + 4.0f <= qX) {
      if (miniPill("##pvcarry", lx, carryW, i18n::tr("Drop"), browserui::previewCarryPitch(),
                   browserui::previewCarryPitch() ? "Carry pitch on: dragging this file into the project applies the preview pitch (click to turn off)"
                                                  : "Carry pitch off: dragging this file into the project keeps its original pitch (click to turn on)")) {
        browserui::previewCarryPitch() = !browserui::previewCarryPitch();
      }
    }
    if (qX >= lx) {
      if (miniPill("##pvquant", qX, qW, kQuantLabels[qIdx], syncOn,
                   "Start on: quantise synced loop preview to the next 1/8, 1/4, 1/2, or 1 bar (click to choose)")) {
        ImGui::OpenPopup("##pvquantpop");
      }
      if (ImGui::BeginPopup("##pvquantpop")) {
        ImGui::TextDisabled("%s", i18n::tr("Start on"));
        for (int k = 0; k < 4; ++k) {
          if (ImGui::MenuItem(kQuantLabels[k], nullptr, qIdx == k)) {
            qIdx = k;
            browserui::previewSync() = true;
            browserui::syncPreviewControls(a);
          }
        }
        ImGui::EndPopup();
      }
      if (miniPill("##pvspeed", spdX, spdW, kSpeedLabels[sIdx], syncOn,
                   "Speed: half-time, normal, or double-time synced loop preview (click to choose)")) {
        ImGui::OpenPopup("##pvspeedpop");
      }
      if (ImGui::BeginPopup("##pvspeedpop")) {
        ImGui::TextDisabled("%s", i18n::tr("Speed"));
        for (int k = 0; k < 3; ++k) {
          if (ImGui::MenuItem(kSpeedLabels[k], nullptr, sIdx == k)) {
            sIdx = k;
            browserui::previewSync() = true;
            browserui::syncPreviewControls(a);
          }
        }
        ImGui::EndPopup();
      }
    }
    factsY = sy + sh + 4;
  }
  // Facts line.
  std::string facts;
  auto add = [&facts](const std::string& s) {
    if (s.empty()) return;
    if (!facts.empty()) facts += "  \xC2\xB7  ";
    facts += s;
  };
  if (m.seconds > 0) add(fmtSeconds(m.seconds));
  if (m.bpm > 0) {
    char b[24];
    std::snprintf(b, sizeof b, m.bpm == std::round(m.bpm) ? "%.0f BPM" : "%.1f BPM", m.bpm);
    add(b);
  }
  if (m.key >= 0) add(browse::keyName(m.key, m.minor));
  if (m.slices > 0) {  // K-161: a sliced loop
    char b[32];
    std::snprintf(b, sizeof b, m.slices == 1 ? i18n::tr("%d slice") : i18n::tr("%d slices"), m.slices);
    add(b);
  }
  if (m.rate > 0) {
    char b[24];
    std::snprintf(b, sizeof b, "%.1f kHz", m.rate / 1000.0);
    add(b);
  }
  if (m.channels > 0) add(m.channels == 1 ? "mono" : "stereo");
  if (kit && kit->ok) {  // K-162: the kit's own facts
    char b[48];
    std::snprintf(b, sizeof b, i18n::tr("%d instruments"), static_cast<int>(kit->instruments.size()));
    add(b);
    add(kit->license);
    add(kit->author);
  } else if (m.kind != Kind::Audio) {
    add(browse::kindName(m.kind));
  }
  if (m.size > 0) {
    char b[24];
    std::snprintf(b, sizeof b, m.size >= (1u << 20) ? "%.1f MB" : "%.0f KB", m.size >= (1u << 20) ? m.size / 1048576.0 : m.size / 1024.0);
    add(b);
  }
  dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(p0.x + pad, factsY), P.textDim, theme::fitText(facts.c_str(), w - 2 * pad));
  // Tags: user tags as removable chips, then automatic ones (faint), then the add field.
  float x = p0.x + pad, y = factsY + 19;
  int removeAt = -1;
  for (size_t i = 0; i < m.tags.size(); ++i) {
    if (m.tags[i] == kStarTag) continue;
    const std::string t = "#" + m.tags[i];
    float tw = a.fontRegular->CalcTextSizeA(theme::kFontCaption, 1e9f, 0, t.c_str()).x + 12;
    if (x + tw > p0.x + w - pad - 70) break;
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::InvisibleButton("##tag", ImVec2(tw, 18))) removeAt = static_cast<int>(i);
    const bool hov = ImGui::IsItemHovered();
    ImGui::PopID();
    if (trk) {  // a raised bevel chip; red under the pointer (a click removes it)
      trackerview::bevelBox(dl, ImVec2(x, y), ImVec2(x + tw, y + 18));
      if (hov) dl->AddRectFilled(ImVec2(x + 2, y + 2), ImVec2(x + tw - 2, y + 16), theme::withAlpha(P.danger, 0.35f));
    } else {
      dl->AddRectFilled(ImVec2(x, y), ImVec2(x + tw, y + 18), hov ? theme::withAlpha(P.danger, 0.35f) : theme::withAlpha(P.hot, 0.22f), 9);
    }
    dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(x + 6, y + 2), P.text, t.c_str());
    if (hov) ui::Hint("Click to remove this tag");
    x += tw + 4;
  }
  // K-161: the file's own tags (loop files) come first among the automatic ones.
  std::vector<std::string> autos = m.fileTags;
  for (const auto& t : browse::autoTags(selPath))
    if (std::find(autos.begin(), autos.end(), t) == autos.end()) autos.push_back(t);
  for (const auto& t : autos) {
    const std::string s = "#" + t;
    float tw = a.fontRegular->CalcTextSizeA(theme::kFontCaption, 1e9f, 0, s.c_str()).x + 12;
    if (x + tw > p0.x + w - pad - 70) break;
    if (trk) trackerview::bevelBox(dl, ImVec2(x, y), ImVec2(x + tw, y + 18), true);  // automatic tags: sunken, faint
    else dl->AddRect(ImVec2(x, y), ImVec2(x + tw, y + 18), P.line, 9);
    dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(x + 6, y + 2), P.textFaint, s.c_str());
    x += tw + 4;
  }
  if (removeAt >= 0) {
    auto t = m.tags;
    t.erase(t.begin() + removeAt);
    browserui::index().setTags(selPath, t);
  }
  static char tagBuf[48] = "";
  ImGui::SetCursorScreenPos(ImVec2(p0.x + w - pad - 66, y - 2));
  ImGui::SetNextItemWidth(66);
  if (trk) trkFieldWell(66);
  if (ImGui::InputTextWithHint("##addtag", i18n::tr("+ tag"), tagBuf, sizeof tagBuf, ImGuiInputTextFlags_EnterReturnsTrue) && tagBuf[0]) {
    auto t = m.tags;
    t.push_back(tagBuf);
    browserui::index().setTags(selPath, t);
    tagBuf[0] = 0;
  }
  ui::Hint("Add a tag (Enter) \xC2\xB7 search with tag:<name>");
  ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + infoH));
}

// Tab strip under the search field (All / Project / Plugins / Sounds / Starred).
void tabStrip(App& a) {
  const auto& P = pal();
  static const char* labels[TabCount] = {i18n::N_("All"), i18n::N_("Project"), i18n::N_("Plugins"), i18n::N_("Sounds"), i18n::N_("Starred")};
  static const char* hints[TabCount] = {i18n::N_("Everything"), i18n::N_("Current project, recent files, projects"), i18n::N_("Plugin database and presets"),
                                        i18n::N_("Packs, impulses, scores, recordings and your folders"), i18n::N_("Favourite plugins and starred files")};
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 p0 = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x, h = 24;
  if (layoutui::active() == layout::Preset::Logic && layoutui::shellBuilt(a, layout::Preset::Logic)) {
    // Checkpoint 28 (Tracks layout): the tabs as one centred segmented control, the shown one raised,
    // as 111 and 121 set the browser's filter (and as the layout's pane titles are drawn).
    const float fs = theme::kFontCaption, sh = 22, starW = 30;
    float segW[TabCount], total = 0;
    for (int i = 0; i < TabCount; ++i) {
      segW[i] = i == TabStarred ? starW : std::ceil(a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, i18n::tr(labels[i])).x) + 20;
      total += segW[i];
    }
    if (total > w - 8) {  // a narrow pane: the segments share the width
      for (float& v : segW) v = std::floor(v * (w - 8) / total);
      total = 0;
      for (float v : segW) total += v;
    }
    const float y0 = std::round(p0.y + (h + 6 - sh) * 0.5f);
    float x = std::round(p0.x + (w - total) * 0.5f);
    dl->AddRectFilled(ImVec2(x - 2, y0 - 2), ImVec2(x + total + 2, y0 + sh + 2), P.surface900, 7.0f);
    for (int i = 0; i < TabCount; ++i) {
      ImGui::SetCursorScreenPos(ImVec2(x, y0));
      ImGui::PushID(i);
      if (ImGui::InvisibleButton("##tab", ImVec2(segW[i], sh))) showKind(i);
      const bool hov = ImGui::IsItemHovered(), on = tab == i;
      ImGui::PopID();
      if (hov) ui::Hint(hints[i]);
      if (on) dl->AddRectFilled(ImVec2(x, y0), ImVec2(x + segW[i], y0 + sh), P.surface600, 5.0f);
      else if (hov) dl->AddRectFilled(ImVec2(x, y0), ImVec2(x + segW[i], y0 + sh), theme::withAlpha(P.surface600, 0.5f), 5.0f);
      if (i == TabStarred) {
        browserui::drawStar(dl, ImVec2(std::round(x + segW[i] * 0.5f), std::round(y0 + sh * 0.5f)), 5.5f, on ? P.hot : hov ? P.text : P.textDim, on);
      } else {
        theme::centreText(dl, a.fontRegular, fs, ImVec2(x, y0), ImVec2(x + segW[i], y0 + sh), on || hov ? P.text : P.textDim, i18n::tr(labels[i]));
      }
      x += segW[i];
    }
    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + h + 6));
    return;
  }
  // GitHub #74: the user's tabs (built-in and folder tabs), then a + button that adds one. Tabs share
  // the width evenly while every label fits; else each takes its label's width (shrunk to fit, the
  // label shortened). Click: show it; drag: reorder; middle-click or the menu: close; right-click:
  // its menu (rename a folder tab, move, close).
  loadTabs(a);
  // The Tracker: each tab a bevel button on the band's face, the shown one lit (as the band's page
  // tabs), a gap between them; the strip sits inside the panel's edge.
  const bool trk = trkLook(a);
  if (trk) {
    p0.x += sp::kPad, p0.y += sp::kGap;
  } else {
    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + h), P.surface900);
    dl->AddLine(ImVec2(p0.x, p0.y + h - 1), ImVec2(p0.x + w, p0.y + h - 1), P.line);
  }
  const float tw0 = trk ? w - 2 * sp::kPad : w;  // the strip's width
  const float plusW = trk ? 22 : 20, fs = theme::kFontCaption, iconW = 16;
  const size_t n = tabs.size();
  auto label = [](const browse::TabEntry& t) -> std::string {
    return t.kind == browse::TabKind::Folder ? browse::folderTabLabel(t) : std::string(i18n::tr(labels[static_cast<int>(t.kind)]));
  };
  // Each tab's content (its label, a folder tab's icon; the star), then the padding the width allows:
  // 20 px when it fits, down to 6 px (a narrow browser keeps whole words), else the labels shorten.
  std::vector<float> base(n), tw(n);
  float content = 0;
  for (size_t i = 0; i < n; ++i) {
    const browse::TabEntry& t = tabs[i];
    base[i] = t.kind == browse::TabKind::Starred ? 12.0f
                                                 : std::ceil(a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, label(t).c_str()).x) +
                                                       (t.kind == browse::TabKind::Folder ? iconW : 0.0f);
    content += base[i];
  }
  const float avail = std::max(1.0f, tw0 - plusW - (trk ? sp::kGap : 0.0f)), nf = static_cast<float>(n), equal = std::floor(avail / nf);
  float widest = 0;
  for (float b : base) widest = std::max(widest, b + 20);
  if (widest <= equal) {
    for (float& v : tw) v = equal;
  } else if (content + 6 * nf <= avail) {
    const float pad = std::floor((avail - content) / nf);
    for (size_t i = 0; i < n; ++i) tw[i] = base[i] + pad;
  } else {
    for (size_t i = 0; i < n; ++i) tw[i] = std::max(18.0f, std::floor((base[i] + 6) * avail / (content + 6 * nf)));
  }
  // Where each tab sits. The Tracker never shortens a label: a tab is at least its label and the
  // band's padding, and when the tabs at that width do not fit in one row they wrap into more rows
  // (the + stays at the first row's end), each row's tabs sharing its width.
  std::vector<float> tx(n, p0.x), ty(n, p0.y);
  std::vector<bool> rowEnd(n, false);
  int rows = 1;
  {
    float x = p0.x;
    for (size_t i = 0; i < n; ++i) tx[i] = x, x += tw[i];
    if (n) rowEnd[n - 1] = true;
  }
  if (trk && n) {
    const float least = 2 * sp::kGroup + sp::kGap;
    float need = 0;
    for (float b : base) need += b + least;
    if (need > avail) {
      size_t start = 0;
      int row = 0;
      auto layRow = [&](size_t from, size_t to, float width) {  // tabs [from, to) across `width`
        float sum = 0;
        for (size_t k = from; k < to; ++k) sum += std::min(base[k] + least, tw0);
        const float extra = std::max(0.0f, (width - sum) / static_cast<float>(to - from));
        float x = p0.x;
        for (size_t k = from; k < to; ++k) {
          tw[k] = k + 1 == to ? p0.x + width - x : std::floor(std::min(base[k] + least, tw0) + extra);
          tx[k] = x, ty[k] = p0.y + static_cast<float>(row) * (h + sp::kGap);
          rowEnd[k] = k + 1 == to;
          x += tw[k];
        }
      };
      float used = 0;
      for (size_t i = 0; i < n; ++i) {
        const float wi = std::min(base[i] + least, tw0);
        const float width = row == 0 ? avail : tw0;
        if (i > start && used + wi > width) {
          layRow(start, i, width);
          ++row, start = i, used = 0;
        }
        used += wi;
      }
      layRow(start, n, row == 0 ? avail : tw0);
      rows = row + 1;
    }
  }
  static int ctxTab = -1;      // the tab whose menu is open
  static int renaming = -1;    // the folder tab being renamed
  static char renameBuf[128] = "";
  static bool renameOpen = false;  // open the name field next frame (the menu that asked has closed)
  static bool dragged = false;  // a drag moved a tab (its release is not a click)
  int closeAsk = -1;
  std::vector<float> xs(n + 1, p0.x);
  for (size_t i = 0; i < n; ++i) xs[i + 1] = xs[i] + tw[i];
  for (size_t i = 0; i < n; ++i) {
    const browse::TabEntry t = tabs[i];  // (a copy: a move below changes the list)
    const ImVec2 q(tx[i], ty[i]);
    ImGui::SetCursorScreenPos(q);
    ImGui::PushID(t.kind == browse::TabKind::Folder ? ("f:" + t.path).c_str() : browse::tabId(t.kind));  // follows the tab when it moves
    const bool clicked = ImGui::InvisibleButton("##tab", ImVec2(tw[i], h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hov = ImGui::IsItemHovered();
    devNoteRect(("brtab" + std::to_string(i)).c_str());
    if (ImGui::IsItemActivated()) dragged = false;
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0f)) {  // drag: the tab goes where the pointer is
      const float mx = ImGui::GetIO().MousePos.x;
      size_t to = i;
      if (rows > 1) {  // wrapped (the Tracker): the tab under the pointer's place
        const ImVec2 mp = ImGui::GetIO().MousePos;
        for (size_t k = 0; k < n; ++k)
          if (mp.x >= tx[k] && mp.x < tx[k] + tw[k] && mp.y >= ty[k] && mp.y < ty[k] + h) to = k;
      } else {
        while (to + 1 < n && mx > xs[to + 1] + tw[to + 1] * 0.5f && mx > xs[i + 1]) ++to;
        while (to > 0 && mx < xs[to - 1] + tw[to - 1] * 0.5f && mx < xs[i]) --to;
      }
      if (to != i && browse::moveTab(tabs, i, to)) {
        const bool wasShown = curTab == static_cast<int>(i);
        if (wasShown) curTab = static_cast<int>(to);
        else if (curTab >= 0) {
          if (static_cast<int>(i) < curTab && static_cast<int>(to) >= curTab) --curTab;
          else if (static_cast<int>(i) > curTab && static_cast<int>(to) <= curTab) ++curTab;
        }
        dragged = true;
        saveTabs(a);
      }
    }
    if (clicked && ImGui::IsMouseReleased(ImGuiMouseButton_Middle)) closeAsk = static_cast<int>(i);
    else if (clicked && !dragged) showTabAt(static_cast<int>(i));
    const bool menu = ImGui::IsItemClicked(ImGuiMouseButton_Right);
    ImGui::PopID();
    if (menu) ctxTab = static_cast<int>(i), ImGui::OpenPopup("##tabctx");  // (outside the tab's ID, where the menu is drawn)
    if (hov) {
      if (t.kind == browse::TabKind::Folder) ui::Hint(t.path + "   " + i18n::tr("(right-click: rename, move or close this tab)"));
      else ui::Hint(std::string(i18n::tr(hints[static_cast<int>(t.kind)])) + "   " + i18n::tr("(right-click: move or close this tab)"));
    }
    const bool on = curTab == static_cast<int>(i);
    ImU32 trkInk = 0;
    if (trk) {
      // (the gap between tabs: each face a pixel or two short of the next tab)
      trkInk = trkFace(dl, q, ImVec2(q.x + tw[i] - (!rowEnd[i] ? sp::kGap : 0.0f), q.y + h), on, hov, ImGui::IsItemActive() && !dragged);
    } else if (on) {
      dl->AddRectFilled(q, ImVec2(q.x + tw[i], q.y + h - 1), P.surface800);
      dl->AddRectFilled(ImVec2(q.x + 4, q.y + h - 3), ImVec2(q.x + tw[i] - 4, q.y + h - 1), P.hot);
    }
    if (!trk && i > 0 && !on && curTab != static_cast<int>(i) - 1 && n > static_cast<size_t>(browse::kBuiltInTabs))  // a faint rule between tabs once there are more than the usual five
      dl->AddLine(ImVec2(std::round(q.x) + 0.5f, q.y + 6), ImVec2(std::round(q.x) + 0.5f, q.y + h - 7), theme::withAlpha(P.line, 0.7f));
    const ImU32 col = trk ? trkInk : on || hov ? P.text : P.textDim;
    if (t.kind == browse::TabKind::Starred) {
      browserui::drawStar(dl, ImVec2(q.x + tw[i] * 0.5f, q.y + h * 0.5f - 1), 5.5f, on && !trk ? P.hot : col, on);
      continue;
    }
    const std::string lb = label(t);
    const float lw = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, lb.c_str()).x;
    const float icon = t.kind == browse::TabKind::Folder ? iconW : 0.0f;
    const float room = tw[i] - 4 - icon;
    if (trk) trackerview::watchLabel("tab", lb.c_str(), lw, tw[i] - (rowEnd[i] ? 0.0f : sp::kGap) - 2 - icon);  // (the face's room)
    float x = lw <= room ? std::round(q.x + (tw[i] - lw - icon) * 0.5f) : q.x + 2;
    if (icon > 0) {
      ui::drawIconFit(dl, ui::Icon::Folder, ImVec2(x, q.y + h * 0.5f - 6), ImVec2(x + 12, q.y + h * 0.5f + 5), on && !trk ? roleCol(role::kView) : col);
      x += icon;
    }
    if (room > 8) theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(x, q.y + 5), room, col, lb.c_str());
  }
  // The + button: add a folder tab, one of the browser's folders, or a closed built-in tab again.
  {
    const float bx = trk ? p0.x + tw0 - plusW : std::min(xs[n], p0.x + w - plusW);
    ImGui::SetCursorScreenPos(ImVec2(bx, p0.y));
    if (ImGui::InvisibleButton("##addtab", ImVec2(plusW, h))) ImGui::OpenPopup("##addtabmenu");
    const bool hov = ImGui::IsItemHovered();
    devNoteRect("braddtab");
    if (hov) ui::Hint("Add a tab: a folder, or a tab you closed");
    ImU32 ink = hov ? P.text : P.textDim;
    if (trk) ink = trkFace(dl, ImVec2(bx, p0.y), ImVec2(bx + plusW, p0.y + h), ImGui::IsPopupOpen("##addtabmenu"), hov, ImGui::IsItemActive());
    else if (hov) dl->AddRectFilled(ImVec2(bx, p0.y), ImVec2(bx + plusW, p0.y + h - 1), P.surface800);
    ui::drawIconFit(dl, ui::Icon::Plus, ImVec2(bx + plusW * 0.5f - 5, p0.y + h * 0.5f - 5), ImVec2(bx + plusW * 0.5f + 5, p0.y + h * 0.5f + 5), ink);
  }
  if (ImGui::BeginPopup("##addtabmenu")) {
    if (ImGui::MenuItem(i18n::tr("Folder as a tab..."))) askFolderTab(a);
    devNoteRect("braddfolder");
    bool head = false;
    for (const std::string& f : folders) {
      if (browse::findTab(tabs, browse::TabKind::Folder, f) >= 0) continue;
      if (!head) ImGui::SeparatorText(i18n::tr("Your browser folders")), head = true;
      ImGui::PushID(f.c_str());
      if (ImGui::MenuItem(browse::folderTabLabel(browse::TabEntry{browse::TabKind::Folder, f, {}}).c_str())) addFolderTabNow(a, f);
      ui::Hint(f);
      ImGui::PopID();
    }
    const std::vector<browse::TabKind> closed = browse::closedBuiltIns(tabs);
    if (!closed.empty()) {
      ImGui::SeparatorText(i18n::tr("Closed tabs"));
      for (browse::TabKind k : closed) {
        if (ImGui::MenuItem(i18n::tr(labels[static_cast<int>(k)]))) {
          showTabAt(browse::reopenBuiltIn(tabs, k));
          saveTabs(a);
        }
        devNoteRect((std::string("brreopen") + browse::tabId(k)).c_str());
      }
    }
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##tabctx")) {
    if (ctxTab >= 0 && ctxTab < static_cast<int>(tabs.size())) {
      const browse::TabEntry& t = tabs[static_cast<size_t>(ctxTab)];
      const size_t ci = static_cast<size_t>(ctxTab);
      if (t.kind == browse::TabKind::Folder) {
        ImGui::TextDisabled("%s", theme::fitText(t.path.c_str(), 300));
        if (ImGui::MenuItem(i18n::tr("Rename tab..."))) {
          renaming = ctxTab, renameOpen = true;
          std::snprintf(renameBuf, sizeof renameBuf, "%s", browse::folderTabLabel(t).c_str());
        }
        devNoteRect("brtabmrename");
      }
      if (ImGui::MenuItem(i18n::tr("Move left"), nullptr, false, ci > 0)) {
        browse::moveTab(tabs, ci, ci - 1);
        if (curTab == ctxTab) --curTab;
        else if (curTab == ctxTab - 1) ++curTab;
        saveTabs(a);
      }
      if (ImGui::MenuItem(i18n::tr("Move right"), nullptr, false, ci + 1 < tabs.size())) {
        browse::moveTab(tabs, ci, ci + 1);
        if (curTab == ctxTab) ++curTab;
        else if (curTab == ctxTab + 1) --curTab;
        saveTabs(a);
      }
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Close tab"), nullptr, false, tabs.size() > 1)) closeAsk = ctxTab;
      devNoteRect("brtabmclose");
      if (tabs.size() <= 1) ui::Hint("The browser keeps at least one tab");
    }
    ImGui::EndPopup();
  }
  if (renaming >= 0) {
    if (renameOpen) ImGui::OpenPopup("##tabrename"), renameOpen = false;
    if (ImGui::BeginPopup("##tabrename")) {
      ImGui::TextUnformatted(i18n::tr("Tab name"));
      ImGui::SetNextItemWidth(220);
      if (trk) trkFieldWell(220);
      if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
      const bool enter = ImGui::InputText("##tabname", renameBuf, sizeof renameBuf, ImGuiInputTextFlags_EnterReturnsTrue);
      devNoteRect("brtabname");
      if (enter || (trk ? trkTextButton(a, "Rename", false, nullptr) : ImGui::Button(i18n::tr("Rename")))) {
        if (browse::renameTab(tabs, static_cast<size_t>(renaming), renameBuf)) saveTabs(a);
        renaming = -1;
        ImGui::CloseCurrentPopup();
      }
      ImGui::SameLine();
      if ((trk ? trkTextButton(a, "Cancel", false, nullptr) : ImGui::Button(i18n::tr("Cancel"))) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        renaming = -1;
        ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    } else {
      renaming = -1;  // clicked away
    }
  }
  if (closeAsk >= 0) closeTabNow(a, static_cast<size_t>(closeAsk));
  if (trk) ImGui::SetCursorScreenPos(ImVec2(p0.x - sp::kPad, p0.y + static_cast<float>(rows) * (h + sp::kGap)));
  else ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + h));
}

// K-112c: the Live layout's browser: a flat list of categories (and places) in place of the tabs;
// the chosen one's contents show under it, drawn by the same sections as everywhere else.
enum LiveCat { LcStarred, LcSounds, LcDrums, LcInstruments, LcAudioFx, LcNoteFx, LcPlugins, LcClips, LcSamples, LcGrooves,
               LcLfos, LcRecent, LcProjects, LcFolders, LcCount };
int liveCat = LcInstruments;

// The places: three headed groups (what you starred, the content, places on this computer), each
// row with its icon. Two panes where the browser is wide enough (the list beside them), else the
// rows sit above the list.
void liveSidebar(App& a, bool twoPane) {
  const auto& P = pal();
  struct Row {
    int cat;  // -1: a group heading
    const char* label;
    const char* hint;
    ui::Icon icon;
  };
  static const Row rows[] = {
      {-1, i18n::N_("Favourites"), nullptr, ui::Icon::Star},
      {LcStarred, i18n::N_("Starred"), i18n::N_("Favourite plugins and starred files"), ui::Icon::Star},
      {-1, i18n::N_("Content"), nullptr, ui::Icon::Star},
      {LcSounds, i18n::N_("Sounds"), i18n::N_("Instrument and channel presets"), ui::Icon::Speaker},
      {LcDrums, i18n::N_("Drums"), i18n::N_("Drum sounds and kits"), ui::Icon::CatDrums},
      {LcInstruments, i18n::N_("Instruments"), i18n::N_("Built-in and installed instruments"), ui::Icon::CatSynth},
      {LcAudioFx, i18n::N_("Audio effects"), i18n::N_("Built-in effects"), ui::Icon::TrackEffects},
      {LcNoteFx, i18n::N_("Note effects"), i18n::N_("Effects that change the notes before the instrument"), ui::Icon::CatMidi},
      {LcPlugins, i18n::N_("Plugins"), i18n::N_("The plugin database: favourites, installed plugins, built-in plugins"), ui::Icon::Plug},
      {LcClips, i18n::N_("Clips"), i18n::N_("The current project's patterns, audio and automation"), ui::Icon::ClipPattern},
      {LcSamples, i18n::N_("Samples"), i18n::N_("Recorded, rendered, imported and edited audio, and your folders"), ui::Icon::Wave},
      {LcGrooves, i18n::N_("Grooves"), i18n::N_("Swing and groove presets"), ui::Icon::Groove},
      {LcLfos, i18n::N_("LFO presets"), i18n::N_("Shapes, rates and settings for the LFO board"), ui::Icon::Sine},
      {-1, i18n::N_("On this computer"), nullptr, ui::Icon::Star},
      {LcRecent, i18n::N_("Recent"), i18n::N_("Recently opened files"), ui::Icon::Clock},
      {LcProjects, i18n::N_("Projects"), i18n::N_("Your projects"), ui::Icon::ProjectFile},
      {LcFolders, i18n::N_("Folders"), i18n::N_("The folders you added to the browser"), ui::Icon::Folder}};
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x, rh = 20, headH = 20;
  const float fs = theme::kFontBody - 1;
  // Checkpoint 58 (N57-12): a narrow browser (1024 wide) keeps its places as a column of icons (their
  // names in the hints), so the list beside them reads names in full.
  const bool icons = twoPane && w < 60.0f;
  float y = p0.y + 4;
  for (const Row& r : rows) {
    if (r.cat < 0 && icons) {  // a group heading: a short rule between the groups
      if (y > p0.y + 8) {
        dl->AddLine(ImVec2(p0.x + 8, std::round(y + 5) + 0.5f), ImVec2(p0.x + w - 8, std::round(y + 5) + 0.5f), P.line);
        y += 10;
      }
      continue;
    }
    if (r.cat < 0) {  // a group heading
      if (y > p0.y + 8) y += 6;
      // K-112c (round 28): the group's name in the rows' own size and weight, dimmed (211, 094, 329).
      dl->AddText(a.fontRegular, fs, ImVec2(p0.x + 10, theme::textTop(a.fontRegular, fs, y, headH)), P.textFaint, i18n::tr(r.label));
      y += headH;
      continue;
    }
    const ImVec2 q(p0.x, y);
    ImGui::SetCursorScreenPos(q);
    ImGui::PushID(r.cat);
    if (ImGui::InvisibleButton("##cat", ImVec2(w, rh))) liveCat = r.cat;
    const bool hov = ImGui::IsItemHovered();
    if (ImGui::BeginPopupContextItem("##catctx")) {  // GitHub #74: a folder of the user's own among the places
      if (ImGui::MenuItem(i18n::tr("Add a folder as a place..."))) askFolderTab(a);
      ImGui::EndPopup();
    }
    ImGui::PopID();
    if (hov) {
      ui::Hint(icons ? std::string(i18n::tr(r.label)) + ": " + i18n::tr(r.hint) : std::string(r.hint));
    }
    const bool on = liveCat == r.cat;
    if (on || hov) dl->AddRectFilled(q, ImVec2(q.x + w, q.y + rh), on ? P.surface700 : P.surface800);
    const float cy = q.y + rh * 0.5f;
    if (icons) {
      const float cx = std::round(q.x + w * 0.5f);
      ui::drawIconFit(dl, r.icon, ImVec2(cx - 6, cy - 6), ImVec2(cx + 6, cy + 6), on ? P.text : P.textDim);
      y += rh;
      continue;
    }
    ui::drawIconFit(dl, r.icon, ImVec2(q.x + 12, cy - 6), ImVec2(q.x + 24, cy + 6), on ? P.text : P.textDim);
    const ImVec4 clip(q.x, q.y, q.x + w - 4, q.y + rh);
    dl->AddText(a.fontRegular, fs, ImVec2(q.x + 31, std::round(q.y + (rh - fs) * 0.5f)), P.text, i18n::tr(r.label), nullptr, 0, &clip);
    y += rh;
  }
  // GitHub #74: the folders the user keeps as tabs, as places of their own under "On this computer"
  // (the same list the Studio browser shows as tabs; right-click: rename or remove).
  loadTabs(a);
  static int placeRename = -1;
  static bool placeRenameOpen = false;
  static char placeBuf[128] = "";
  int removeAsk = -1;
  for (int k = 0, nf = folderTabCount(); k < nf; ++k) {
    const int ti = folderTabIndex(k);
    const browse::TabEntry t = tabs[static_cast<size_t>(ti)];
    const std::string lb = browse::folderTabLabel(t);
    const int cat = LcCount + k;
    const ImVec2 q(p0.x, y);
    ImGui::SetCursorScreenPos(q);
    ImGui::PushID(("place:" + t.path).c_str());
    if (ImGui::InvisibleButton("##cat", ImVec2(w, rh))) liveCat = cat;
    const bool hov = ImGui::IsItemHovered();
    devNoteRect(("brplace" + std::to_string(k)).c_str());
    if (ImGui::BeginPopupContextItem("##placectx")) {
      ImGui::TextDisabled("%s", theme::fitText(t.path.c_str(), 300));
      if (ImGui::MenuItem(i18n::tr("Rename place..."))) {
        placeRename = ti, placeRenameOpen = true;
        std::snprintf(placeBuf, sizeof placeBuf, "%s", lb.c_str());
      }
      if (ImGui::MenuItem(i18n::tr("Remove from places"))) removeAsk = ti;
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Add a folder as a place..."))) askFolderTab(a);
      if (opItem(i18n::N_("Paste a link to download audio..."), lockedWhy(a, t.path, true))) urlimportui::downloadLinkToFolder(a, t.path);
      ImGui::EndPopup();
    }
    ImGui::PopID();
    if (hov) ui::Hint(icons ? lb + ": " + t.path : t.path + "   " + i18n::tr("(right-click: rename or remove this place)"));
    const bool on = liveCat == cat;
    if (on || hov) dl->AddRectFilled(q, ImVec2(q.x + w, q.y + rh), on ? P.surface700 : P.surface800);
    const float cy = q.y + rh * 0.5f;
    if (icons) {
      const float cx = std::round(q.x + w * 0.5f);
      ui::drawIconFit(dl, ui::Icon::Folder, ImVec2(cx - 6, cy - 6), ImVec2(cx + 6, cy + 6), on ? P.text : P.textDim);
    } else {
      ui::drawIconFit(dl, ui::Icon::Folder, ImVec2(q.x + 12, cy - 6), ImVec2(q.x + 24, cy + 6), on ? P.text : P.textDim);
      const ImVec4 clip(q.x, q.y, q.x + w - 4, q.y + rh);
      dl->AddText(a.fontRegular, fs, ImVec2(q.x + 31, std::round(q.y + (rh - fs) * 0.5f)), P.text, lb.c_str(), nullptr, 0, &clip);
    }
    y += rh;
  }
  if (removeAsk >= 0) {
    const int shown = liveCat - LcCount;  // the place shown keeps showing (or Folders when it goes)
    int removedK = -1;
    for (int k = 0; k < folderTabCount(); ++k)
      if (folderTabIndex(k) == removeAsk) removedK = k;
    if (tabs.size() <= 1) {  // the only tab left (the Studio tabs all closed): All comes back so it can go
      browse::reopenBuiltIn(tabs, browse::TabKind::All);
      ++removeAsk;
      if (curTab >= 0) ++curTab;
    }
    if (browse::closeTab(tabs, static_cast<size_t>(removeAsk))) {
      if (curTab == removeAsk) showTabAt(static_cast<int>(browse::shownAfterClose(static_cast<size_t>(curTab), static_cast<size_t>(removeAsk), tabs.size())));
      else if (curTab > removeAsk) --curTab;
      if (shown == removedK) liveCat = LcFolders;
      else if (shown > removedK && shown >= 0) --liveCat;
      saveTabs(a);
    }
  }
  if (placeRename >= 0) {
    if (placeRenameOpen) ImGui::OpenPopup("##placerename"), placeRenameOpen = false;
    if (ImGui::BeginPopup("##placerename")) {
      ImGui::TextUnformatted(i18n::tr("Place name"));
      ImGui::SetNextItemWidth(220);
      if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
      const bool enter = ImGui::InputText("##placename", placeBuf, sizeof placeBuf, ImGuiInputTextFlags_EnterReturnsTrue);
      if (enter || ImGui::Button(i18n::tr("Rename"))) {
        if (browse::renameTab(tabs, static_cast<size_t>(placeRename), placeBuf)) saveTabs(a);
        placeRename = -1;
        ImGui::CloseCurrentPopup();
      }
      ImGui::SameLine();
      if (ImGui::Button(i18n::tr("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        placeRename = -1;
        ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    } else {
      placeRename = -1;
    }
  }
  if (twoPane) {
    ImGui::SetCursorScreenPos(ImVec2(p0.x, y + 4));
    ImGui::Dummy(ImVec2(w, 1));
  } else {
    dl->AddLine(ImVec2(p0.x, y + 3.5f), ImVec2(p0.x + w, y + 3.5f), P.lineStrong);
    ImGui::SetCursorScreenPos(ImVec2(p0.x, y + 4));
  }
}

// The list pane's heading: the chosen category, as a column head.
// K-112c: the filter rows under the list's head: the tags the browser's files carry most (the
// index's tag counts), as chips that wrap onto two rows at most. A chip searches for its tag
// (tag:<name>); the lit one clears the search again. Only for the places that list files.
std::vector<std::pair<std::string, int>> filterTags;
uint64_t filterTagsGen = ~0ull;
int devFilterChips = 0;  // chips drawn last frame (dev checks)
// K-112c (checkpoint 48): the device places filter by kind too, as ref 487's Devices tags: one chip
// per category of the place's plugins; a chip shows that category's plugins alone (a flat list), the
// lit one shows them all again. Cleared when another place is chosen.
std::string liveKindCat;
int liveKindCatFor = -1;
void liveKindChips(App& a, float w) {
  const auto& P = pal();
  const PluginKind kind = liveCat == LcInstruments ? PluginKind::Generator : liveCat == LcAudioFx ? PluginKind::Effect : PluginKind::NoteFx;
  std::vector<std::string> cats;
  for (const auto& p : pluginCatalog())
    if (p.kind == kind && !p.hidden) {
      const std::string c = p.category.empty() ? "Other" : p.category;
      if (std::find(cats.begin(), cats.end(), c) == cats.end()) cats.push_back(c);
    }
  std::sort(cats.begin(), cats.end());
  if (cats.size() < 2) return;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 o = ImGui::GetCursorScreenPos();
  const float fs = theme::kFontLabel, ch = 16, gap = 4, pad = 6;
  std::vector<float> cws;
  for (const std::string& t : cats) {
    cws.push_back(std::ceil(a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, t.c_str()).x) + pad * 2);
  }
  // Checkpoint 58 (N57-12): the chips wrap onto as few rows as the width needs, filled evenly (a last
  // row of one chip, "Utility" alone, read as ragged): the narrowest wrap width that keeps that count.
  auto rowsAt = [&](float ww) {
    int n = 1;
    float xx = 0;
    for (float cw : cws) {
      if (xx > 0 && xx + cw > ww) {
        ++n, xx = 0;
      }
      xx += cw + gap;
    }
    return n;
  };
  const float full = w - 12;
  const int rowsN = rowsAt(full);
  float wrapW = full;
  for (float ww = *std::max_element(cws.begin(), cws.end()); ww < full; ww += 4.0f) {
    if (rowsAt(ww) <= rowsN) {
      wrapW = ww;
      break;
    }
  }
  float x = o.x + 6, y = o.y + 1;
  for (size_t i = 0; i < cats.size(); ++i) {
    const std::string& t = cats[i];
    const float cw = cws[i];
    if (x > o.x + 6 && x + cw > o.x + 6 + wrapW) x = o.x + 6, y += ch + gap;
    const bool on = t == liveKindCat;
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::PushID(static_cast<int>(i) + 500);
    if (ImGui::InvisibleButton("##kchip", ImVec2(cw, ch))) liveKindCat = on ? std::string() : t;
    const bool hov = ImGui::IsItemHovered();
    if (i == 0) devNoteRect("brkchip");
    ImGui::PopID();
    ui::Hint(on ? i18n::tr("Click to show every kind again") : i18n::tr("Click to show only this kind"));
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cw, y + ch), on ? P.hot : hov ? P.surface600 : P.surface700, 1.0f);
    theme::centreText(dl, a.fontRegular, fs, ImVec2(x, y), ImVec2(x + cw, y + ch), on ? theme::contrastText(P.hot) : hov ? P.text : theme::mix(P.textDim, P.text, 0.5f), t.c_str());
    x += cw + gap;
    ++devFilterChips;
  }
  ImGui::SetCursorScreenPos(ImVec2(o.x, o.y));
  ImGui::Dummy(ImVec2(w, y + ch + 3 - o.y));
  dl->AddLine(ImVec2(o.x, y + ch + 2.5f), ImVec2(o.x + w, y + ch + 2.5f), P.line);
}

void filterRows(App& a, float w);
void liveFilterRows(App& a, float w) {
  devFilterChips = 0;
  if (liveKindCatFor != liveCat) liveKindCat.clear(), liveKindCatFor = liveCat;
  if (liveCat == LcInstruments || liveCat == LcAudioFx || liveCat == LcNoteFx) {
    liveKindChips(a, w);
    return;
  }
  const bool files = liveCat == LcSamples || liveCat == LcFolders || liveCat == LcDrums || liveCat == LcRecent || liveCat == LcStarred || liveCat >= LcCount;
  if (!files) return;
  filterRows(a, w);
}
// The chips themselves (every layout's browser): K-218 Studio and Smooth show them on the Sounds
// tab and while a search runs, so the browser's first look is unchanged.
void filterRows(App& a, float w) {
  const auto& P = pal();
  const uint64_t gen = browserui::index().generation();
  static double countedAt = -100;  // recounted at most every 2 s while the index changes (a pass bumps it often)
  // The chips are in order of use, so a recount can reorder them: never under the pointer (last
  // frame's rows), where a click meant for one chip would land on another (the tags of files still
  // being analysed come in while the user reaches for a chip). The rows recount once it leaves.
  static ImVec2 rowsMin, rowsMax;
  static int rowsFrame = -10;
  const bool pointerOnRows = rowsFrame >= ImGui::GetFrameCount() - 1 && ImGui::IsMouseHoveringRect(rowsMin, rowsMax, false);
  if (gen != filterTagsGen && (filterTags.empty() || (a.now - countedAt > 2.0 && !pointerOnRows)))
    filterTags = browserui::index().tagCounts(24), filterTagsGen = gen, countedAt = a.now;
  if (filterTags.empty()) return;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 o = ImGui::GetCursorScreenPos();
  const bool trk = trkLook(a);  // the Tracker: bevel chips, the chosen one lit
  const float fs = theme::kFontLabel, ch = trk ? 18.0f : 16.0f, gap = trk ? sp::kGap : 4.0f, pad = 6;
  const float x0 = trk ? o.x + sp::kPad : o.x + 6;
  float x = x0, y = o.y + 1;
  int rowsUsed = 1;
  for (size_t i = 0; i < filterTags.size(); ++i) {
    const std::string& tag = filterTags[i].first;
    if (liveCat == LcDrums && tag == "drums") continue;  // N48-16: every file here is one
    std::string t = tag;  // N48-16: shown in title case, as the other places' chips
    if (!t.empty()) t[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(t[0])));
    const float cw = std::ceil(a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, t.c_str()).x) + pad * 2;
    if (x + cw > o.x + w - (x0 - o.x)) {
      if (rowsUsed == 2) break;
      ++rowsUsed, x = x0, y += ch + gap;
    }
    const std::string q = "tag:" + tag;
    const bool on = q == filterBuf;
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::InvisibleButton("##chip", ImVec2(cw, ch))) std::snprintf(filterBuf, sizeof filterBuf, "%s", on ? "" : q.c_str());
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    if (i == 0) devNoteRect("brchip");
    ImGui::PopID();
    ui::Hint((std::to_string(filterTags[i].second) + " " + i18n::tr("files") + " \xC2\xB7 " + i18n::tr("click to show only these")).c_str());
    // K-112c (round 19): flat chips, no outline, nearly square, the tag in the text colour (211, 094).
    if (trk) {
      const ImU32 ink = trkFace(dl, ImVec2(x, y), ImVec2(x + cw, y + ch), on, hov, held);
      const float d = held ? 1.0f : 0.0f;
      theme::centreText(dl, a.fontRegular, fs, ImVec2(x + d, y + d), ImVec2(x + cw + d, y + ch + d), ink, t.c_str());
    } else {
      dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cw, y + ch), on ? P.hot : hov ? P.surface600 : P.surface700, 1.0f);
      theme::centreText(dl, a.fontRegular, fs, ImVec2(x, y), ImVec2(x + cw, y + ch), on ? theme::contrastText(P.hot) : hov ? P.text : theme::mix(P.textDim, P.text, 0.5f), t.c_str());
    }
    x += cw + gap;
    ++devFilterChips;
  }
  ImGui::SetCursorScreenPos(ImVec2(o.x, o.y));
  ImGui::Dummy(ImVec2(w, y + ch + 3 - o.y));
  rowsMin = o, rowsMax = ImVec2(o.x + w, y + ch + 3), rowsFrame = ImGui::GetFrameCount();
  if (!trk) dl->AddLine(ImVec2(o.x, y + ch + 2.5f), ImVec2(o.x + w, y + ch + 2.5f), P.line);
}

void liveListHead(App& a) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x, hh = 20;
  dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + hh), P.surface800);
  dl->AddLine(ImVec2(p0.x, p0.y + hh - 0.5f), ImVec2(p0.x + w, p0.y + hh - 0.5f), P.line);
  // K-112c (checkpoint 48): the list's column head (two panes only) says what the column is, Name, as
  // every ref's (487, 564, 457); the place stays lit in the rows beside it.
  const char* n = i18n::tr("Name");
  dl->AddText(a.fontBold, theme::kFontCaption, ImVec2(p0.x + 8, std::round(p0.y + (hh - theme::kFontCaption) * 0.5f)), P.textDim, n);
  ImGui::Dummy(ImVec2(w, hh + 2));
  liveFilterRows(a, w);
}

void liveContent(App& a) {
  const std::string fl = browserui::flDataDir();
  const fs::path patches = fl.empty() ? fs::path() : fs::path(fl) / "Patches";
  switch (liveCat) {
    case LcStarred: sectionStarred(a); break;
    case LcSounds:
      sectionPluginPresets(a);
      sectionChannelPresets(a);
      break;
    case LcDrums:
      if (!fl.empty()) folderSection(a, "Packs", patches / "Packs", role::kMenu, "No packs");
      else emptyLine("No drum folders yet: add one with Add folder below", 12);
      break;
    case LcInstruments:
      builtinPlugins(a, PluginKind::Generator, 12, "##lc.g.", liveKindCat, true);
      if (liveKindCat.empty()) installedPlugins(a, 12);
      break;
    case LcAudioFx: builtinPlugins(a, PluginKind::Effect, 12, "##lc.e.", liveKindCat, true); break;
    case LcNoteFx: builtinPlugins(a, PluginKind::NoteFx, 12, "##lc.n.", liveKindCat, true); break;
    case LcPlugins: sectionPluginDatabase(a); break;
    case LcClips: sectionCurrentProject(a); break;
    case LcSamples:
      folderSection(a, "Recorded", recordedDir(a), role::kDelete, "Nothing recorded yet", true);
      folderSection(a, "Rendered", renderedDir(a), role::kSelect, "Nothing rendered yet", true);
      folderSection(a, "Imported", urlimportui::importedDir(a), role::kLoop, "Nothing imported from links yet", true);
      folderSection(a, "Stems", stemsDir(a), role::kGraph, "No stems yet", true);
      folderSection(a, "Edited audio", editedDir(a), role::kSlip, "No edited audio", true);
      folderSection(a, "Seltmann loops", seltmannLoopsDir(a), role::kSlice, "No loops made yet", true);  // K-445: as in the other layouts
      folderSection(a, "Sliced audio", browserui::contentDir(a, "Sliced audio"), role::kSlip, "No sliced audio", true);
      folderSection(a, "Clipboard files", browserui::contentDir(a, "Clipboard files"), role::kGhost, "Empty", true);
      break;
    case LcGrooves: sectionSwingPresets(a); break;
    case LcLfos: sectionLfoPresets(a); break;
    case LcRecent: sectionRecent(a); break;
    case LcProjects: sectionProjects(a); break;
    case LcFolders: sectionUserFolders(a); break;
    default:  // GitHub #74: a folder the user keeps as a place
      if (const int ti = folderTabIndex(liveCat - LcCount); ti >= 0) folderTabContent(a, tabs[static_cast<size_t>(ti)].path);
      break;
  }
}

// K-160: the browser's keys (see Nav), read inside the tree before its rows are drawn. A key the
// browser uses is locked for the rest of the frame, so no shortcut also acts on it.
void navKeys(App& a) {
  ImGuiIO& io = ImGui::GetIO();
  nav.act = Nav::None;
  nav.focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  const ImGuiKey moveKeys[] = {ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_PageUp, ImGuiKey_PageDown, ImGuiKey_W, ImGuiKey_S};
  if (!nav.deferred.empty()) {  // a held key let go: the sample it stopped on plays
    bool held = false;
    for (ImGuiKey k : moveKeys) held = held || ImGui::IsKeyDown(k);
    if (!held) {
      if (nav.deferred == selPath) browserui::previewFile(a, nav.deferred), nav.previewed = nav.deferred;
      nav.deferred.clear();
    }
  }
  if (!nav.focused || io.WantTextInput || io.KeyCtrl || io.KeyAlt || io.KeySuper || io.KeyShift || keys::capturing() || !fops.renaming.empty() ||
      ImGui::GetActiveID() != 0 || ImGui::GetDragDropPayload() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
    return;
  const std::vector<NavRow>& rows = nav.last;
  const int n = static_cast<int>(rows.size());
  if (n == 0) return;
  const ImGuiID owner = ImGui::GetID("##browserkeys");
  bool repeat = false;
  auto hit = [&](ImGuiKey k) {
    if (!ImGui::IsKeyPressed(k, true)) return false;
    repeat = ImGui::GetKeyData(k)->DownDuration > 0.0f;
    ImGui::SetKeyOwner(k, owner, ImGuiInputFlags_LockThisFrame);
    return true;
  };
  // W and S only while the typing keyboard is off: while it is on they play notes.
  const bool letters = !a.typingKeyboard;
  int cur = -1;
  for (int i = 0; i < n && cur < 0; ++i) cur = rows[static_cast<size_t>(i)].id == nav.cursor ? i : -1;
  if (cur < 0)  // the cursor's row went away (folded, another tab): start from the selected file
    for (int i = 0; i < n && cur < 0; ++i) cur = !selPath.empty() && rows[static_cast<size_t>(i)].path == selPath ? i : -1;
  const int page = std::max(1, static_cast<int>(ImGui::GetWindowHeight() / gRowH) - 1);
  int next = cur;
  auto setOpen = [&](const NavRow& r, bool open) {
    ImGui::GetStateStorage()->SetBool(r.openId, open);
    nav.cursor = r.id;
  };
  if (hit(ImGuiKey_DownArrow) || (letters && hit(ImGuiKey_S))) next = cur < 0 ? 0 : std::min(n - 1, cur + 1);
  else if (hit(ImGuiKey_UpArrow) || (letters && hit(ImGuiKey_W))) next = cur < 0 ? 0 : std::max(0, cur - 1);
  else if (hit(ImGuiKey_PageDown)) next = cur < 0 ? 0 : std::min(n - 1, cur + page);
  else if (hit(ImGuiKey_PageUp)) next = cur < 0 ? 0 : std::max(0, cur - page);
  else if (hit(ImGuiKey_Home)) next = 0;
  else if (hit(ImGuiKey_End)) next = n - 1;
  else if (cur >= 0 && hit(ImGuiKey_RightArrow)) {
    const NavRow& r = rows[static_cast<size_t>(cur)];
    if (r.openId && !r.open) setOpen(r, true);
    else if (r.openId && cur + 1 < n && rows[static_cast<size_t>(cur + 1)].indent > r.indent) next = cur + 1;
  } else if (cur >= 0 && hit(ImGuiKey_LeftArrow)) {
    const NavRow& r = rows[static_cast<size_t>(cur)];
    if (r.openId && r.open) {
      setOpen(r, false);
    } else {
      for (int i = cur - 1; i >= 0; --i) {
        const NavRow& p = rows[static_cast<size_t>(i)];
        if (p.openId && p.indent < r.indent) {
          next = i;
          break;
        }
      }
    }
  } else if (cur >= 0 && (hit(ImGuiKey_Enter) || hit(ImGuiKey_KeypadEnter))) {
    const NavRow& r = rows[static_cast<size_t>(cur)];
    if (r.openId) {
      setOpen(r, !r.open);
    } else {
      nav.cursor = r.id;
      nav.act = Nav::Activate, nav.actOn = r.id;
    }
  } else if (cur >= 0 && livelook::active(a) && !rows[static_cast<size_t>(cur)].item.empty() &&
             (hit(ImGuiKey_Delete) || hit(ImGuiKey_Backspace))) {
    // K-112c (Live): Delete (Backspace on a laptop) moves the file or folder under the cursor to
    // the trash, asked first as the menu's item is; a locked one says why instead.
    const NavRow& r = rows[static_cast<size_t>(cur)];
    nav.cursor = r.id;
    const std::string why = lockedWhy(a, r.item);
    if (why.empty()) fops.trashAsk = r.item, fops.trashOpen = true;
    else a.notify(i18n::tr(why.c_str()));
  }
  if (next != cur && next >= 0) {
    nav.cursor = rows[static_cast<size_t>(next)].id;
    nav.act = Nav::Select, nav.actOn = nav.cursor;
    nav.deferred.clear();  // only the row a held key stops on plays
    nav.repeat = repeat;
    nav.scroll = true;
    ++nav.moves;
  }
}

}  // namespace

// K-106: the recent files and the open project's folder, drawn with the browser's own rows
// (the same listing, filters, preview, double-click open, drag and context menu). The Tracker
// layout's Files screen shows this inside its own box.
void browserProjectFiles(App& a) {
  forgetStaleListings();
  sectionRecent(a);
  if (a.projectPath.empty()) return;
  const fs::path dir = fs::path(a.projectPath).parent_path();
  if (dir.empty()) return;
  if (sectionHeader("Project folder", -1, true, role::kView, ui::Icon::Folder)) {
    rootHeaderExtras(a, dir.string(), lastHeader);  // drops move into it, as the browser's roots
    dirTree(a, dir, 0);
  }
  if (!a.showBrowser) trashDialog(a);  // the browser window runs it while it is open
}

void drawBrowser(App& a) {
  forgetStaleListings();
  if (!a.showBrowser) return;
  if (!ui::BeginDockWindow("Browser", &a.showBrowser, ImVec2(260, 600)) || trackerpages::enteringFrame()) {  // K-106: not docked yet
    ui::EndDockWindow();
    return;
  }
  const auto& P = pal();
  gRowH = livelook::active(a) ? 20.0f : 24.0f;
  // The Tracker: the panel is one raised box on the band's face (TrackerLook.h), its fields square.
  const bool trk = trkLook(a);
  if (trk) {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
    const ImRect r = ImGui::GetCurrentWindow()->InnerRect;
    trackerview::bevelBox(ImGui::GetWindowDrawList(), r.Min, r.Max, false);
  }
  // A glyph button: the shared one, or a bevel button in the Tracker.
  auto iconButton = [&a, trk](const char* id, ui::Icon icon, bool on, float size, const char* hint) {
    return trk ? trkIconButton(a, id, icon, on, size, hint) : ui::IconButton(id, icon, on, size, hint);
  };
  loadFolders(a);
  loadHidden(a);  // GitHub #58
  browserui::ensureIndex(a);
  browserui::tickIndex(a);
  if (!ImGui::GetDragDropPayload()) fops.browserDrag.clear();  // K-18
  if (devRowsOn) devRowsLast = std::move(devRowsNow), devRowsNow.clear();
  if (!a.browserSearch.empty()) {
    std::snprintf(filterBuf, sizeof filterBuf, "%s", a.browserSearch.c_str());
    a.browserSearch.clear();
  }
  static bool devInit = false;
  if (!devInit) {  // dev: screenshots
    devInit = true;
    if (const char* t = std::getenv("GRIDLINE_BROWSER_TAB")) loadTabs(a), showKind(std::atoi(t));
    // GRIDLINE_BROWSER_DROP="playlist=<file>;mixer=<file>;…" runs drops as if
    // dragged there (targets: rack, playlist, piano, mixer, slot, window, open).
    if (const char* d = std::getenv("GRIDLINE_BROWSER_DROP")) {
      std::string all = d;
      for (size_t pos = 0; pos < all.size();) {
        size_t end = all.find(';', pos);
        if (end == std::string::npos) end = all.size();
        const std::string item = all.substr(pos, end - pos);
        pos = end + 1;
        const size_t eq = item.find('=');
        if (eq == std::string::npos) continue;
        const std::string t = item.substr(0, eq), path = item.substr(eq + 1);
        browserui::DropPlace pl;
        const Song& s = a.doc.song();
        if (t == "open") {
          browserui::openFile(a, path);
          continue;
        }
        browse::DropTarget target = browse::DropTarget::Workspace;
        if (t == "rack") target = browse::DropTarget::Rack;
        if (t == "playlist") target = browse::DropTarget::Playlist, pl.track = 1, pl.tick = s.ppq * 4;
        if (t == "piano") target = browse::DropTarget::PianoRoll;
        if (t == "mixer" && s.mixer.size() > 1) target = browse::DropTarget::MixerTrack, pl.mixer = s.mixer[1].id;
        if (t == "slot" && s.mixer.size() > 2) target = browse::DropTarget::MixerSlot, pl.mixer = s.mixer[2].id, pl.slot = 2;
        if (t == "window") {
          target = browse::DropTarget::PluginWindow;
          if (a.fxEditor.first != kNoId) pl.owner = a.fxEditor.first, pl.pluginSlot = a.fxEditor.second;
          else pl.owner = a.settingsChannel;
        }
        browserui::performDrop(a, path, target, pl);
      }
    }
    if (const char* s = std::getenv("GRIDLINE_BROWSER_SELECT")) {
      selPath = s;
      if (browse::kindOf(selPath) == Kind::Audio) {
        browse::FileMeta m;
        if (!browserui::index().lookup(selPath, m) || !m.analysed) browserui::index().analyseNow(selPath);
      }
    }
  }

  // ---- search ----
  const ImVec2 searchAt = ImGui::GetCursorScreenPos();
  if (trk) ImGui::SetCursorScreenPos(ImVec2(searchAt.x + sp::kPad + 1, searchAt.y + sp::kPad + 1));
  else ui::BeginToolbar("##brtb");
  {
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float bw = ImGui::GetFrameHeight() + (trk ? sp::kGap : 4.0f);  // each button right of the field, with its gap
    // GitHub #58: the eye (Show hidden) joins the buttons while some folder is hidden
    const bool eye = !hiddenDirs.empty();
    float w = ImGui::GetContentRegionAvail().x - (trk ? sp::kPad + 1 : 0.0f) - (eye ? 3 : 2) * bw;
    // K-112c (round 20): Live's search field has no glyph, its text at the field's own inset, as every
    // ref's browser search (211, 094, 329, 214, 216).
    const bool searchGlyph = !livelook::active(a);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(searchGlyph ? 28.0f : ImGui::GetStyle().FramePadding.x, ImGui::GetStyle().FramePadding.y));
    // K-112D (audit H4): Smooth's search field is a well-rounded field, as the reference's (252, 111).
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, lgFindLook(a) ? 8.0f : ImGui::GetStyle().FrameRounding);
    ImGui::SetNextItemWidth(w);
    static bool refocus = false;  // after the clear button: typing goes on in the empty field
    if (refocus) ImGui::SetKeyboardFocusHere(), refocus = false;
    ImGui::SetNextItemAllowOverlap();  // the clear button drawn over the field's right end takes its clicks
    if (trk) trkFieldWell(w);
    // Checkpoint 32: the Smooth layout says only "Search" (111, 158); the filters stay in the hint.
    const bool lgFind = layoutui::active() == layout::Preset::Logic && layoutui::shellBuilt(a, layout::Preset::Logic);
    ImGui::InputTextWithHint("##filter", lgFind ? i18n::tr("Search") : i18n::tr("Search  (bpm: key: tag:)"), filterBuf, sizeof filterBuf);
    const ImGuiID filterId = ImGui::GetItemID();
    devNoteRect("brsearch");
    ImGui::PopStyleVar(2);
    ui::FocusRing();
    ui::Hint("Search plugins, presets and files \xC2\xB7 filters: type:audio|midi|preset|project|effect  tag:kick  bpm:120-130  key:Am  len:<2");
    if (searchGlyph) ui::drawIcon(ImGui::GetWindowDrawList(), ui::Icon::Search, ImVec2(p.x + 14, p.y + ImGui::GetFrameHeight() * 0.5f), 12, P.textFaint);
    if (filterBuf[0]) {
      const float cs = trk ? ImGui::GetFrameHeight() - 4 : 20.0f;
      ImGui::SetCursorScreenPos(ImVec2(p.x + w - cs - 2, p.y + 2));
      if (iconButton("clear", ui::Icon::Close, false, cs, i18n::N_("Clear search"))) {
        filterBuf[0] = 0;
        if (ImGui::GetActiveID() == filterId) ImGui::ClearActiveID();  // an active field would write its own copy back
        refocus = true;
      }
      devNoteRect("brclear");
    }
    const float g = trk ? sp::kGap : 4.0f;
    float bx = p.x + w + g;
    if (eye) {
      ImGui::SetCursorScreenPos(ImVec2(bx, p.y));
      if (iconButton("showhidden", ui::eyeIcon(showHidden), showHidden, ImGui::GetFrameHeight(),
                     showHidden ? i18n::N_("Hidden folders are shown, dimmed: click to hide them again")
                                : i18n::N_("Show hidden folders (dimmed, each with an eye to show it again)")))
        showHidden = !showHidden;
      devNoteRect("brshowhidden");
      bx += bw;
    }
    ImGui::SetCursorScreenPos(ImVec2(bx, p.y));
    if (iconButton("collapse", ui::Icon::CollapseAll, false, ImGui::GetFrameHeight(), i18n::N_("Collapse all folders"))) collapseAsked = true;
    devNoteRect("brcollapse");
    ImGui::SetCursorScreenPos(ImVec2(bx + bw, p.y));
    if (iconButton("picker", ui::Icon::Plug, browserui::pluginPickerOpen(), ImGui::GetFrameHeight(), i18n::N_("Plugin picker (F8)")))
      browserui::togglePluginPicker();
  }
  if (trk) ImGui::SetCursorScreenPos(ImVec2(searchAt.x, searchAt.y + ImGui::GetFrameHeight() + 2 * sp::kPad + 2));
  else ui::EndToolbar();
  // K-112c: categories in place of the tabs. K-112D (audit H3): Smooth too: the reference's browser
  // is a short list of kinds of content and places beside a flat list of results (111, 252, 233), not
  // a long folder tree.
  const bool liveLook = livelook::active(a) || lgFindLook(a);
  const float footerH = theme::kToolbarH;
  const bool info = !selPath.empty() && tab != TabPlugins;
  const float curInfoH = info ? currentInfoH() : 0.0f;
  // K-112c: two panes (the places beside the list) once the browser is wide enough for both.
  const float paneW = ImGui::GetContentRegionAvail().x;
  // hunt-clips2-1119: in Clips down to the narrowest browser (236 px at the 960 x 600 least layout, as at 2x
  // on a 1920 x 1200 screen): one pane put the places over the list, which they pushed out of sight.
  const bool twoPane = liveLook && paneW >= (livelook::active(a) ? 160.0f : 250.0f);
  if (twoPane) {
    // Checkpoint 58 (N57-12): under 270 px (1024 wide) the places are icons (36 px), so names read in full beside them.
    const float sideW = paneW < 270 ? 36.0f : std::clamp(std::floor(paneW * 0.42f), 120.0f, 190.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("##lcside", ImVec2(sideW, -footerH - curInfoH), ImGuiChildFlags_None);
    liveSidebar(a, true);
    ImGui::EndChild();
    ImGui::PopStyleVar();
    const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
    ImGui::GetWindowDrawList()->AddLine(ImVec2(r1.x + 0.5f, r0.y), ImVec2(r1.x + 0.5f, r1.y), pal().line);
    ImGui::SameLine(0, 1);
  } else if (liveLook) {
    liveSidebar(a, false);
  } else {
    tabStrip(a);
  }
  const std::string filter = filterBuf;
  const bool searching = filter.find_first_not_of(' ') != std::string::npos;
  if (!liveLook) {  // K-218: the loop and sound filter row, on the Sounds tab and while searching
    devFilterChips = 0;
    if (tab == TabSounds || searching) filterRows(a, ImGui::GetContentRegionAvail().x);
  }

  // ---- tree ----
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS2, theme::kS2));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  if (twoPane) {  // the list's column head, outside its scrolling
    ImGui::BeginGroup();
    liveListHead(a);
  }
  // The Tracker: the tree in a sunken well inside the panel's edge, scrolled with the band's bevel bar
  // (shown from the frame after the rows outgrow the well).
  static bool trkBar = false;
  static ImGuiWindow* trkTreeWin = nullptr;
  static float trkScroll = 0, trkScrollMax = 0, trkView = 1;
  const float trkBarW = std::round(std::max(12.0f, ImGui::GetFontSize() + 1));
  ImRect trkWell;
  if (trk) {
    const ImVec2 t0 = ImGui::GetCursorScreenPos();
    const float W = ImGui::GetContentRegionAvail().x, H = ImGui::GetContentRegionAvail().y - footerH - curInfoH;
    trkWell = ImRect(ImVec2(t0.x + sp::kPad, t0.y), ImVec2(t0.x + W - sp::kPad, t0.y + std::max(4.0f, H)));
    trackerview::bevelBox(ImGui::GetWindowDrawList(), trkWell.Min, trkWell.Max, true);
    ImGui::SetCursorScreenPos(ImVec2(trkWell.Min.x + 1, trkWell.Min.y + 1));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
    ImGui::BeginChild("##tree", ImVec2(std::max(1.0f, trkWell.GetWidth() - 2 - (trkBar ? trkBarW + sp::kLine : 0.0f)), std::max(1.0f, trkWell.GetHeight() - 2)),
                      ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleColor();
  } else {
    ImGui::BeginChild("##tree", ImVec2(0, -footerH - curInfoH), ImGuiChildFlags_AlwaysUseWindowPadding);
  }
  if (collapseAsked) {
    collapseAsked = false;
    collapseAll(searching);
  }
  navKeys(a);  // K-160
  nav.recording = true;
  nav.now.clear();
  if (searching) {
    if (searchResults(a, filter) == 0) {
      ImVec2 mn = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
      ui::EmptyState(ImGui::GetWindowDrawList(), ImVec2(mn.x, mn.y + 30), ImVec2(mn.x + sz.x, mn.y + sz.y), "No matches",
                     browserui::index().busy() ? "Still indexing \xE2\x80\x94 more results may appear" : "Try fewer words or filters");
    }
  } else if (liveLook) {
    liveContent(a);
  } else {
    const std::string fl = browserui::flDataDir();
    const fs::path patches = fl.empty() ? fs::path() : fs::path(fl) / "Patches";
    const bool all = tab == TabAll;
    if (all || tab == TabProject) {
      sectionCurrentProject(a);
      sectionRecent(a);
      sectionProjects(a);
    }
    if (all || tab == TabPlugins) {
      // K-112b: the Logic layout lists the plugin database in its Library (left), not here.
      if (!(layoutui::active() == layout::Preset::Logic && layoutui::shellBuilt(a, layout::Preset::Logic))) sectionPluginDatabase(a);
      sectionPluginPresets(a);
      sectionChannelPresets(a);
      sectionMixerPresets(a);
      sectionSwingPresets(a);  // K-151
      sectionLfoPresets(a);    // 0.7.9
      sectionStageRooms(a);    // K-224
    }
    if (all || tab == TabSounds) {
      if (!fl.empty()) {
        folderSection(a, "Packs", patches / "Packs", role::kMenu, "No packs");
        folderSection(a, "Impulses", patches / "Impulses", role::kGraph, "No impulses");
        folderSection(a, "Scores", patches / "Scores", role::kSnap, "No scores");
        folderSection(a, "Misc", patches / "Misc", role::kGhost, "Empty");
      }
      folderSection(a, "Clipboard files", browserui::contentDir(a, "Clipboard files"), role::kGhost, "Empty", true);
    }
    if (all || tab == TabSounds || tab == TabProject) {
      // Same folders the recorder / renders use ("<project>/Recorded", config folder while unsaved).
      folderSection(a, "Recorded", recordedDir(a), role::kDelete, "Nothing recorded yet", true);
      folderSection(a, "Rendered", renderedDir(a), role::kSelect, "Nothing rendered yet", true);
      folderSection(a, "Imported", urlimportui::importedDir(a), role::kLoop, "Nothing imported from links yet", true);  // J-192
      folderSection(a, "Stems", stemsDir(a), role::kGraph, "No stems yet", true);  // J-191
      folderSection(a, "Edited audio", editedDir(a), role::kSlip, "No edited audio", true);  // K-17: in PROJECT too
      folderSection(a, "Seltmann loops", seltmannLoopsDir(a), role::kSlice, "No loops made yet", true);
    }
    if (all || tab == TabSounds) {
      folderSection(a, "Sliced audio", browserui::contentDir(a, "Sliced audio"), role::kSlip, "No sliced audio", true);
      sectionUserFolders(a);
    }
    if (tab == TabStarred) sectionStarred(a);
    if (const browse::TabEntry* ft = shownFolderTab()) folderTabContent(a, ft->path);  // GitHub #74
  }
  nav.recording = false;
  nav.last.swap(nav.now);
  nav.act = Nav::None;  // a row the keys acted on that was not drawn this frame
  if (ImGui::BeginPopupContextWindow("##treectx", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
    collapseAllItem();  // the tree's empty space
    ImGui::EndPopup();
  }
  if (trk) {
    trkTreeWin = ImGui::GetCurrentWindow();
    trkScroll = ImGui::GetScrollY(), trkScrollMax = ImGui::GetScrollMaxY(), trkView = ImGui::GetWindowHeight();
  }
  ImGui::EndChild();
  if (trk) {
    trkBar = trkScrollMax > 0;
    if (trkBar && trkTreeWin) {
      double at = trkScroll;
      const ImVec2 s0(trkWell.Max.x - 1 - trkBarW, trkWell.Min.y + 1), s1(trkWell.Max.x - 1, trkWell.Max.y - 1);
      if (trackerview::vScrollBar(a, "##treesb", s0, s1, &at, trkView, trkScrollMax + trkView, gRowH * 3))
        ImGui::SetScrollY(trkTreeWin, static_cast<float>(std::clamp(at, 0.0, static_cast<double>(trkScrollMax))));
    }
    ImGui::SetCursorScreenPos(ImVec2(trkWell.Min.x - sp::kPad, trkWell.Max.y));
  }
  if (twoPane) ImGui::EndGroup();
  ImGui::PopStyleVar(2);
  if (info) infoPanel(a);

  // ---- footer ----
  {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    if (!trk) ImGui::GetWindowDrawList()->AddLine(p, ImVec2(p.x + w, p.y), P.line);
    const float fh = ImGui::GetFrameHeight();
    const float gap = trk ? sp::kGap : theme::kS1;
    // The Tracker: bevel buttons (Sync lit while on), as the band's.
    auto textButton = [&a, trk](const char* label, bool on, const char* hint) {
      return trk ? trkTextButton(a, label, on, hint) : ui::TextButton(label, on, 0, hint);
    };
    ImGui::SetCursorScreenPos(ImVec2(p.x + (trk ? sp::kPad + 1 : theme::kS2), p.y + (footerH - fh) * 0.5f));
    if (textButton(i18n::N_("Add folder..."), false, i18n::N_("Add a folder of samples or projects to the browser (it is indexed for search)"))) {
      a.fileDialog = {};
      a.fileDialog.open = true;
      a.fileDialog.title = "Add a folder to the browser";
      const char* h = gl::platform::homeEnv();
      a.fileDialog.dir = h ? h : ".";
      a.fileDialog.exts = {"/"};  // folder mode
      a.fileDialog.onOk = [&a](const std::string& path) { browserui::addBrowserFolder(a, path); };
    }
    ImGui::SameLine(0, gap);
    if (textButton(i18n::N_("Sync"), browserui::previewSync(),
                   i18n::N_("Tempo sync: previews (and audio clips dropped on the playlist) follow the song tempo when the file's tempo is known")))
      browserui::previewSync() = !browserui::previewSync();
    ImGui::SameLine(0, gap);
    if (iconButton("refresh", ui::Icon::Loop, false, fh, i18n::N_("Refresh: re-read folders and index new or changed files"))) {
      browserui::refreshFolderListings(a);
    }
    const browse::Index& ix = browserui::index();
    if (ix.busy()) {
      ImGui::SameLine(0, theme::kS1);
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4);
      char b[48];
      if (ix.pending() > 0) std::snprintf(b, sizeof b, "%zu/%zu", ix.done(), ix.pending());
      else std::snprintf(b, sizeof b, "%zu", ix.size());
      ImGui::PushFont(a.fontMono, theme::kFontLabel);
      ImGui::TextColored(theme::vec(P.textFaint), "%s", b);
      ImGui::PopFont();
      ui::Hint("Indexing sample metadata in the background (length, tempo, key, waveform)");
    }
    if (a.engine.previewing()) {
      ImGui::SameLine(0, theme::kS1);
      ImGui::SetCursorScreenPos(ImVec2(p.x + w - fh - (trk ? sp::kPad + 1 : theme::kS2), p.y + (footerH - fh) * 0.5f));
      if (iconButton("stopprev", ui::Icon::Stop, true, fh, i18n::N_("Stop the preview"))) a.stopPreview();
    }
  }
  browserui::browserDropTarget(a);  // J-75: folders dragged in from other applications
  trashDialog(a);                   // K-18
  if (trk) ImGui::PopStyleVar();
  ui::EndDockWindow();
}

namespace browserui {
// K-112b: the Library's sounds. Gridline's own instruments' factory presets, sorted into kinds
// of sound (bass, drum kit, keys, ...) by the instrument and the preset's name. A double-click
// adds a channel with that instrument set to the preset.
namespace {
const char* soundKind(const PluginInfo& p, const std::string& preset) {
  std::string n = preset;
  for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  auto has = [&n](const char* w) { return n.find(w) != std::string::npos; };
  if (p.type == "gl.pads") return "Drum kit";
  if (p.category == "Drums") return "Drums";
  if (p.type == "gl.acid" || has("bass") || has("808") || has("sub ")) return "Bass";
  if (p.type == "gl.keys" || has("piano") || has("organ") || has("keys") || has("rhodes")) return "Keys";
  if (has("bell") || has("mallet") || has("marimba") || has("vibe")) return "Bells and mallets";
  if (p.type == "gl.pluck" || has("pluck") || has("nylon") || has("harp") || has("guitar")) return "Plucked";
  if (has("pad") || has("strings") || has("choir")) return "Pads and strings";
  if (has("lead")) return "Leads";
  if (p.type == "gl.granular") return "Textures";
  return "Synth";
}
}  // namespace

void drawSounds(App& a, const std::string& filter) {
  struct Sound {
    const PluginInfo* p;
    size_t preset;
  };
  static const char* kOrder[] = {i18n::N_("Bass"), i18n::N_("Drum kit"), i18n::N_("Drums"), i18n::N_("Keys"), i18n::N_("Plucked"), i18n::N_("Bells and mallets"),
                                 i18n::N_("Pads and strings"), i18n::N_("Leads"), i18n::N_("Synth"), i18n::N_("Textures")};
  std::map<std::string, std::vector<Sound>> byKind;
  std::string f = filter;
  for (char& c : f) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  while (!f.empty() && f.back() == ' ') f.pop_back();
  while (!f.empty() && f.front() == ' ') f.erase(f.begin());
  for (const PluginInfo& p : pluginCatalog()) {
    if (p.hidden || p.kind != PluginKind::Generator || p.usesSample || !collabui::pluginAllowed(a, p.type)) continue;
    for (size_t i = 0; i < p.presets.size(); ++i) {
      if (!f.empty()) {
        std::string n = p.presets[i].name + " " + p.name;
        for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (n.find(f) == std::string::npos) continue;
      }
      byKind[soundKind(p, p.presets[i].name)].push_back({&p, i});
    }
  }
  if (byKind.empty()) return;
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  if (!f.empty() || treeNode("##lib.snd", "Sounds", -1, 0, role::kLoop, true))  // open at first: the sounds are what the Library is for
    for (const char* kind : kOrder) {
      auto it = byKind.find(kind);
      if (it == byKind.end()) continue;
      const float indent = f.empty() ? 14.0f : 0.0f;
      if (!f.empty() || treeNode(std::string("##lib.snd.") + kind, kind, static_cast<int>(it->second.size()), indent, role::kLoop))
        for (const Sound& sd : it->second) {
          const PluginInfo::Preset& pr = sd.p->presets[sd.preset];
          bool dbl = false;
          const std::string key = sd.p->type + "/" + pr.name;
          browserRow(key.c_str(), ui::Icon::Wave, pr.name.c_str(), sd.p->name.c_str(), indent + 14, &dbl);
          ui::Hint(pr.name + " \xC2\xB7 " + sd.p->name + "   (double-click: add a channel with this sound)");
          if (dbl) {
            const ObjectId id = a.addInstrument(sd.p->type);
            if (id != kNoId) {
              PluginState ps = presetState(*sd.p, sd.preset);
              const std::string name = pr.name;
              a.doc.editChannel(id, "load preset", [&ps, &name](Channel& c) {
                c.plugin = ps;
                c.name = name;
              });
              a.showNewInstrument(id);
            }
          }
        }
    }
  ImGui::PopStyleVar();
}

void drawLibrary(App& a, const std::string& filter) {
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  libraryTree(a, filter);
  ImGui::PopStyleVar();
}

void addBrowserFolder(App& a, const std::string& dir) {
  loadFolders(a);
  std::error_code ec;
  if (!remotefs::isRemote(dir) && !fs::is_directory(dir, ec)) {
    a.notify(std::string(i18n::tr("Not a folder: ")) + dir, true);
    return;
  }
  if (std::find(folders.begin(), folders.end(), dir) != folders.end()) {
    a.notify(std::string(i18n::tr("Already in the browser: ")) + fs::path(dir).filename().string());
    return;
  }
  folders.push_back(dir);
  saveFolders(a);
  refreshIndex(a);
  a.showBrowser = true;
  a.notify(std::string(i18n::tr("Added to the browser: ")) + fs::path(dir).filename().string());
}

void refreshFolderListings(App& a) {
  dirCache.clear();
  dirFlags.clear();
  refreshIndex(a);
}

void browserDropTarget(App& a) {
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  const ImGuiPayload* pl = ImGui::GetDragDropPayload();
  if (!w || !pl || !xdragui::ownsPayload(pl)) return;  // drags from other applications only
  if (ImGui::BeginDragDropTargetCustom(w->Rect(), w->ID)) {
    acceptFileDrop(a, browse::DropTarget::Browser, DropPlace{});
    ImGui::EndDragDropTarget();
  }
}

// K-17 / K-18 dev checks (--dev-input "browser ..."):
//   browser tab <0..4>                the tab (All, Project, Plugins, Sounds, Starred); a closed one shows with no tab lit
//   browser cat <0..12+>              K-112c: the Live browser's category (12: Folders; 13 on: the folder places)
//   browser rows [on]                 on: record the drawn rows; else print last frame's rows
//   browser select <path>             K-162: selects a file (its info panel)
//   browser drag <item> [channel]     K-333: <item> (a file, or an SF2 patch "<file>#patch=<bank>:<program>") dropped on the rack / that channel row
//   browser rename <path>             the inline name field on that row (type with "text", then "key enter")
//   browser newfolder <dir>           New folder in <dir> (its name field opens)
//   browser move <path> <dir>         a drop of <path> on folder <dir> inside the browser
//   browser trash <path>              the trash dialog for <path>; "browser trashok": its Move to trash
//   browser refs                      the open project's file references (full paths)
//   browser nav                       K-160: the keyboard cursor (row index, folder, open), the selected file, the last key preview
//   browser search [text]             the search field's text (no text: cleared)
//   browser collapse                  Collapse all folders (the toolbar button's action)
//   browser tree                      the rows drawn last frame: folders, how many are open, the cursor, the selection, the search text
//   browser state                     the name field, its error and why <path> is locked ("browser state <path>")
//   browser tabs                      GitHub #74: the tabs (kind, label, path), the one shown, the places shown in Clips / Smooth
//   browser addtab <dir>              a folder as a tab (as the + menu's Folder as a tab); "browser showtab <i>" shows tab i
bool devCommand(App& a, const std::vector<std::string>& args, int frame) {
  if (args.empty()) return false;
  const std::string& op = args[0];
  const std::string p1 = args.size() > 1 ? args[1] : std::string(), p2 = args.size() > 2 ? args[2] : std::string();
  if (op == "tab") {
    loadTabs(a), showKind(std::atoi(p1.c_str()));
  } else if (op == "tabs") {
    loadTabs(a);
    std::printf("browsertabs frame %d: count %zu shown %d view %d cat %d\n", frame, tabs.size(), curTab, tab, liveCat);
    for (size_t i = 0; i < tabs.size(); ++i) {
      const browse::TabEntry& t = tabs[i];
      std::printf("  tab %zu %s \"%s\" %s\n", i, t.kind == browse::TabKind::Folder ? "folder" : browse::tabId(t.kind),
                  t.kind == browse::TabKind::Folder ? browse::folderTabLabel(t).c_str() : "", t.path.c_str());
    }
  } else if (op == "addtab") {
    std::string dir = p1;  // a path with spaces comes as several words
    for (size_t i = 2; i < args.size(); ++i) dir += " " + args[i];
    addFolderTabNow(a, dir);
  } else if (op == "showtab") {
    loadTabs(a), showTabAt(std::atoi(p1.c_str()));
  } else if (op == "chips") {  // K-112c: the Live filter rows: chips drawn last frame, the search text, the top tags
    std::printf("browserchips frame %d: chips %d search \"%s\"", frame, devFilterChips, filterBuf);
    for (size_t i = 0; i < filterTags.size() && i < 6; ++i) std::printf(" %s=%d", filterTags[i].first.c_str(), filterTags[i].second);
    std::printf("\n");
  } else if (op == "cat") {  // K-112c: the Live browser's category: "folders", or a LiveCat index (13 is Folders)
    loadTabs(a);
    liveCat = p1 == "folders" ? static_cast<int>(LcFolders)
                              : std::clamp(std::atoi(p1.c_str()), 0, LcCount - 1 + folderTabCount());  // past Folders: the folder places
  } else if (op == "rows" && p1 == "on") {
    devRowsOn = true;
  } else if (op == "rows") {
    std::printf("browserrows frame %d: %zu\n", frame, devRowsLast.size());
    for (const auto& r : devRowsLast)
      std::printf("  row \"%s\" x %.1f %.1f y %.1f %.1f path %s\n", r.section.c_str(), static_cast<double>(r.x0), static_cast<double>(r.x1),
                  static_cast<double>(r.y0), static_cast<double>(r.y1), r.path.c_str());
  } else if (op == "look") {  // the browser's look (the Tracker's band pieces or the shared ones) and the drag in progress
    const ImGuiPayload* pl = ImGui::GetDragDropPayload();
    const std::string data = pl && pl->Data ? std::string(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize)) : std::string();
    std::printf("browserlook frame %d: tracker %d drag %s \"%s\"\n", frame, trkLook(a) ? 1 : 0, pl ? pl->DataType : "-",
                pl && (pl->IsDataType("GL_FILE") || pl->IsDataType("GL_ITEM")) ? data.c_str() : "");
  } else if (op == "select") {  // K-162: a file selected as a click on its row does (the info panel shows it)
    selPath = p1;
  } else if (op == "drag") {  // K-333: browser drag <item> [channel index]: a row dropped on the rack (on that channel's row)
    browserui::DropPlace pl;
    const auto& chans = a.doc.song().channels;
    if (p2 == "sel") {
      pl.channel = a.selChannel;
    } else if (!p2.empty()) {
      const int ci = std::atoi(p2.c_str());
      if (ci >= 0 && ci < static_cast<int>(chans.size())) pl.channel = chans[static_cast<size_t>(ci)].id;
    }
    const browse::DropAction act = browserui::dropActionFor(a, p1, browse::DropTarget::Rack, pl);
    std::printf("browserdrag frame %d: %s -> %s\n", frame, p1.c_str(), browse::dropActionLabel(act));
    browserui::performDrop(a, p1, browse::DropTarget::Rack, pl);
    a.syncEngine();
  } else if (op == "rename") {
    startRename(p1);
  } else if (op == "newfolder") {
    newFolderIn(a, p1);
  } else if (op == "move") {
    moveIntoFolder(a, p1, p2);
  } else if (op == "trash") {
    fops.trashAsk = p1, fops.trashOpen = true;
  } else if (op == "trashok") {
    trashNow(a);
    ImGui::ClosePopupsExceptModals();
  } else if (op == "refs") {
    std::printf("browserrefs frame %d:\n", frame);
    for (const auto& f : referencedFiles(a.doc.song())) std::printf("  ref %s\n", f.c_str());
  } else if (op == "nav") {  // K-160: the keyboard cursor, the selected file and the last sample the keys previewed
    int at = -1;
    for (size_t i = 0; i < nav.last.size() && at < 0; ++i) at = nav.last[i].id == nav.cursor ? static_cast<int>(i) : -1;
    const NavRow* r = at >= 0 ? &nav.last[static_cast<size_t>(at)] : nullptr;
    std::printf("browsernav frame %d: rows %zu cursor %d folder %d open %d focused %d moves %d sel \"%s\" previewed \"%s\" previewing %d\n", frame,
                nav.last.size(), at, r && r->openId ? 1 : 0, r && r->open ? 1 : 0, nav.focused ? 1 : 0, nav.moves, selPath.c_str(),
                nav.previewed.c_str(), a.engine.previewing() ? 1 : 0);
  } else if (op == "search") {  // browser search [text]: the search field's text (none: cleared)
    std::snprintf(filterBuf, sizeof filterBuf, "%s", p1.c_str());
  } else if (op == "collapse") {  // the Collapse all button's action
    collapseAsked = true;
  } else if (op == "hide" || op == "unhide") {  // GitHub #58: browser hide|unhide <folder> (a path may hold spaces)
    std::string dir = p1;
    for (size_t i = 2; i < args.size(); ++i) dir += " " + args[i];
    if (op == "hide") hideFolder(a, dir);
    else showFolder(a, dir);
  } else if (op == "showhidden") {  // browser showhidden 0|1: the header's eye
    showHidden = p1 == "1";
  } else if (op == "hidden") {  // the hidden folders, Show hidden, and the search results listed last frame
    loadHidden(a);
    std::printf("browserhidden frame %d: count %zu show %d\n", frame, hiddenDirs.folders().size(), showHidden ? 1 : 0);
    for (const std::string& f : hiddenDirs.folders()) std::printf("  hidden %s\n", f.c_str());
  } else if (op == "tree") {  // the rows drawn last frame: how many folders are open, the cursor, the search text
    int open = 0, folders = 0, at = -1;
    for (size_t i = 0; i < nav.last.size(); ++i) {
      const NavRow& r = nav.last[i];
      if (r.openId) ++folders, open += r.open ? 1 : 0;
      if (r.id == nav.cursor) at = static_cast<int>(i);
    }
    std::printf("browsertree frame %d: rows %zu folders %d open %d cursor %d cursor-indent %.0f sel \"%s\" search \"%s\"\n", frame, nav.last.size(),
                folders, open, at, at >= 0 ? static_cast<double>(nav.last[static_cast<size_t>(at)].indent) : -2.0, selPath.c_str(), filterBuf);
    for (const NavRow& r : nav.last)
      std::printf("  treerow indent %.0f folder %d open %d path %s\n", static_cast<double>(r.indent), r.openId ? 1 : 0, r.open ? 1 : 0, r.path.c_str());
  } else if (op == "preview") {  // K-407 / K-416 / K-417: preview sync/pitch/quant/speed/carry/scrub/state
    if (p1 == "sync") browserui::previewSync() = (p2 == "1");
    else if (p1 == "pitch") browserui::previewPitchSt() = std::clamp(std::strtof(p2.c_str(), nullptr), -12.0f, 12.0f), browserui::syncPreviewControls(a);
    else if (p1 == "quant") browserui::previewQuant() = std::clamp(std::atoi(p2.c_str()), 0, 3), browserui::syncPreviewControls(a);
    else if (p1 == "speed") browserui::previewSpeedIdx() = std::clamp(std::atoi(p2.c_str()), 0, 2), browserui::syncPreviewControls(a);
    else if (p1 == "carry") browserui::previewCarryPitch() = (p2 == "1");
    else if (p1 == "scrub" && !selPath.empty()) browserui::scrubPreview(a, selPath, std::strtod(p2.c_str(), nullptr));
    else if (p1 == "play" && !selPath.empty()) browserui::previewFile(a, selPath);
    else if (p1 == "stop") a.stopPreview();
    std::printf("browserpreview frame %d: sync %d pitch %.1f quant %d speed %d carry %d playing %d pending %d pos %.4f sel \"%s\"\n",
                frame, browserui::previewSync() ? 1 : 0, static_cast<double>(browserui::previewPitchSt()),
                browserui::previewQuant(), browserui::previewSpeedIdx(), browserui::previewCarryPitch() ? 1 : 0,
                a.engine.previewing() ? 1 : 0, a.engine.previewPending() ? 1 : 0,
                static_cast<double>(a.engine.previewPosition()), selPath.c_str());
  } else if (op == "state") {
    std::printf("browserstate frame %d: renaming \"%s\" error \"%s\" trash \"%s\" locked \"%s\" undo %zu \"%s\"\n", frame, fops.renaming.c_str(),
                fops.error.c_str(), fops.trashAsk.c_str(), p1.empty() ? "" : lockedWhy(a, p1).c_str(), a.doc.history().position(),
                a.doc.history().undoLabel().c_str());
  } else {
    return false;
  }
  std::fflush(stdout);
  return true;
}

// J-27: View > Project picker — the browser on its current-project tab.
void showProjectTab(App& a) {
  loadTabs(a), showKind(TabProject);
  a.showBrowser = true;
}
}  // namespace browserui

// K-106: the Tracker's Files screen (its own list, the browser's file operations).
std::string filesRename(App& a, const std::string& path, const std::string& name) { return commitRename(a, path, name, true); }
void filesAskTrash(const std::string& path) {
  fops.trashAsk = path;
  fops.trashFiles = true;
  fops.trashOpen = true;
}
std::string filesLocked(App& a, const std::string& path, bool asParent) { return filesLockedWhy(a, path, asParent); }
bool filesTrashMoved() {
  static bool was = false;
  const bool now = !fops.trashAsk.empty() || fops.trashOpen;
  const bool done = was && !now;
  was = now;
  return done;
}
void browserTrashDialog(App& a) {
  if (!a.showBrowser) trashDialog(a);  // (the browser window runs it while it is open)
}

}  // namespace gl
