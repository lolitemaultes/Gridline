// Gridline: Options > Plugin manager (J-147 redesign). One row per plugin
// with the formats it is installed in (host/PluginGroups.h), the preferred
// format the browser lists, favourites, clean categories and failed plugins
// with retry. Left: scan status, formats and search folders. Right: view
// tabs with counts, search, the sortable plugin table and the details of the
// selected plugin (a side panel, or below the table in a narrow window).
// Gridline's own Suite builds sit in a collapsed group: the native plugins
// are built in, so the browser never lists them.
#include "A11yTree.h"  // K-475 A8b
#include <algorithm>
#include <cctype>
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "Keys.h"
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <map>
#include <set>
#include "../core/EffectSlots.h"
#include "../core/I18n.h"
#include "../core/Platform.h"
#include "../host/HostedPlugins.h"
#include "../host/PluginGroups.h"
#include "../host/PluginHealth.h"
#include "../host/PluginFolders.h"
#include "../host/PluginPrefs.h"
#include "../host/PluginScan.h"
#include "App.h"
#include "PluginFoldersUi.h"
#include "BrowserUi.h"
#include "ButtonFace.h"
#include "CollabUi.h"
#include "HostedUi.h"
#include "PluginUI.h"
#include "Theme.h"
#include "Widgets.h"
#include "Windows.h"
#include "../core/ClampSafe.h"

namespace fs = std::filesystem;

namespace gl {

using theme::pal;

namespace {

// Category names as host::normaliseCategory returns them (English), marked
// for the translation template; drawn through i18n::tr.
[[maybe_unused]] const char* const kCategoryText[] = {
    i18n::N_("Drums"),    i18n::N_("Keys"),        i18n::N_("Sampler"),  i18n::N_("Synth"),    i18n::N_("Instrument"),
    i18n::N_("Analyzer"), i18n::N_("Restoration"), i18n::N_("Reverb"),   i18n::N_("Delay"),    i18n::N_("EQ"),
    i18n::N_("Filter"),   i18n::N_("Dynamics"),    i18n::N_("Distortion"), i18n::N_("Modulation"), i18n::N_("Pitch"),
    i18n::N_("Spatial"),  i18n::N_("Spectral"),    i18n::N_("MIDI"),     i18n::N_("Mastering"), i18n::N_("Utility"),
    i18n::N_("Effect"),   i18n::N_("Delay & reverb"), i18n::N_("Misc"),   i18n::N_("Multi FX"), i18n::N_("Visual"), i18n::N_("Note FX")};

enum View { kAll, kInstruments, kEffects, kFavourites, kOffline, kFailed, kViewCount };  // K-437: Offline (internet blocked)

struct ManagerState {
  char search[96] = "";
  char folder[512] = "";
  char category[64] = "";
  int view = kAll;
  std::string selected;     // group key of the selected plugin
  std::set<std::string> multi;  // K-437: group keys picked together (Ctrl / Cmd / Shift + click) for the bulk actions
  std::string selectedFail;  // "<format>\n<entry>" of the selected failed entry
  std::string categoryFor;   // group key the category field was filled for
  bool suiteOpen = false;    // the Gridline Suite group is expanded
  bool focusSearch = false;
  bool scrollToSelection = false;
  int sortColumn = 1;  // table column the rows are sorted by
  bool sortAscending = true;
};
ManagerState& state() {
  static ManagerState s;
  return s;
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

constexpr float kSlotW = 38;  // one format tag in the table

std::string groupKey(const host::PluginGroup& g) { return host::groupNameKey(g.name) + "|" + host::groupVendorKey(g.vendor) + (g.ownSuite ? "|suite" : ""); }

// "~/Library/..." for paths below the home folder.
std::string tildePath(const std::string& p) {
  const std::string home = platform::homeDir();
  if (home.size() > 1 && p.size() > home.size() && p.compare(0, home.size(), home) == 0 && (p[home.size()] == '/' || p[home.size()] == '\\'))
    return "~" + p.substr(home.size());
  return p;
}

const char* formatLabel(const std::string& id) {
  const host::Format* f = host::findFormat(id);
  return f ? f->label : id.c_str();
}

// ---------------------------------------------------------------- colours

struct Colors {
  ImU32 panel, panelLine, rowHover, rowSel, selBar, badgeLine, field;
};
Colors colors() {
  const auto& P = pal();
  Colors c;
  c.panel = P.dark ? theme::mix(P.surface900, P.surface800, 0.30f) : theme::mix(P.surface800, P.paper, 0.55f);
  c.panelLine = P.dark ? theme::mix(P.line, P.surface800, 0.35f) : P.line;
  c.rowHover = theme::withAlpha(P.text, P.dark ? 0.05f : 0.06f);
  c.rowSel = theme::withAlpha(P.accent, P.dark ? 0.20f : 0.14f);
  c.selBar = P.accent;
  c.badgeLine = theme::withAlpha(P.textFaint, 0.55f);
  c.field = P.field;
  return c;
}

// Text that fits `maxW` at a font / size, the ellipsis in the middle (paths).
std::string fitMiddle(ImFont* font, float size, const std::string& s, float maxW) {
  if (font->CalcTextSizeA(size, 1e9f, 0, s.c_str()).x <= maxW) return s;
  const std::string dots = "\xE2\x80\xA6";
  size_t keep = s.size();
  while (keep > 2) {
    --keep;
    const size_t head = keep / 3, tail = keep - head;
    std::string t = s.substr(0, head) + dots + s.substr(s.size() - tail);
    if (font->CalcTextSizeA(size, 1e9f, 0, t.c_str()).x <= maxW) return t;
  }
  return dots;
}

void text(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* s, float maxW = 0) {
  if (maxW > 0) theme::textEllipsis(dl, font, size, ImVec2(std::round(pos.x), std::round(pos.y)), maxW, col, s);
  else dl->AddText(font, size, ImVec2(std::round(pos.x), std::round(pos.y)), col, s);
}
float textW(ImFont* font, float size, const char* s) { return font->CalcTextSizeA(size, 1e9f, 0, s).x; }

// Format tag: a small pill. `preferred`: filled with the lit colour.
float badge(ImDrawList* dl, ImFont* mono, ImVec2 pos, float h, const char* label, bool preferred, bool faint = false, float minW = 0) {
  const auto& P = pal();
  const Colors C = colors();
  const float fs = 10.0f;
  const float w = std::max(minW, std::round(textW(mono, fs, label) + 10));
  const ImVec2 a(std::round(pos.x), std::round(pos.y)), b(a.x + w, a.y + h);
  if (preferred) {
    dl->AddRectFilled(a, b, theme::withAlpha(P.hot, P.dark ? 0.20f : 0.16f), theme::radius());
    dl->AddRect(a, b, theme::withAlpha(P.hot, 0.55f), theme::radius());
  } else {
    dl->AddRect(a, b, faint ? theme::withAlpha(C.badgeLine, 0.5f) : C.badgeLine, theme::radius());
  }
  const ImU32 tc = preferred ? theme::lit(P.hot) : faint ? P.textFaint : P.textDim;
  text(dl, mono, fs, ImVec2(a.x + (w - textW(mono, fs, label)) * 0.5f, a.y + (h - fs) * 0.5f - 0.5f), tc, label);
  return w;
}

// Section caption with an optional right-aligned note.
void caption(App& a, const char* label, const char* note = nullptr) {
  const auto& P = pal();
  ImGui::Dummy(ImVec2(0, theme::kS1));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  const char* t = i18n::tr(label);
  const float fs = theme::kFontLabel;
  text(dl, a.fontBold, fs, p, P.textDim, t);
  if (note) {
    const float nw = textW(a.fontMono, 10.5f, note);
    text(dl, a.fontMono, 10.5f, ImVec2(p.x + w - nw, p.y + 0.5f), P.textFaint, note);
  }
  ImGui::Dummy(ImVec2(w, fs + theme::kS2));
}

// Translated "%d" text.
std::string fmtCount(const char* english, int n) {
  char b[160];
  std::snprintf(b, sizeof b, i18n::tr(english), n);
  return b;
}

// ---------------------------------------------------------------- view rows

struct Row {
  const host::PluginGroup* g = nullptr;  // nullptr: the Gridline Suite group header
  std::string key, category;             // group key, shown category
  std::string sortName, sortColumn;      // K-73: lower-case name, and the sorted column's text
  bool fav = false;
  int sandbox = 0;  // members in the sandbox: 0 none, 1 some, 2 all
  host::NetAccess net = host::NetAccess::Allowed;  // K-437: internet access of the preferred format
  bool netAny = false;  // some format of it is kept off the internet (saved as blocked)
};

struct Model {
  std::shared_ptr<const host::GroupSnapshot> snap;
  std::vector<Row> rows;       // visible rows (suite header and its rows at the end)
  int counts[kViewCount] = {};  // per view (Suite builds not counted)
  int suiteCount = 0;
  std::vector<host::CacheEntry> failed;
  // K-73: worked out with the rows, not every frame (thousands of plugins).
  std::map<std::string, const host::PluginGroup*> byKey;  // every group by its key (the details of the selected one)
  std::map<std::string, int> perFormat;                   // plugins scanned per format
  float slotsWidth = 0;                                   // width of the formats column
  float categoryWidth = 0;  // K-437: the longest category shown (the names take the rest of the room)
};

std::string shownCategory(const host::GroupSnapshot& s, const host::PluginGroup& g, const host::PluginPrefs& prefs) {
  for (size_t m : g.members)
    if (auto it = prefs.categories.find(s.items[m].type); it != prefs.categories.end()) return it->second;
  return g.category;
}

bool groupFav(const host::GroupSnapshot& s, const host::PluginGroup& g, const host::PluginPrefs& prefs) {
  for (size_t m : g.members)
    if (prefs.favourites.count(s.items[m].type)) return true;
  return false;
}

// K-473: why the plugin runs in its own process or is turned off, with the way back.
void safetyHistory(App& a, const host::GroupSnapshot& s, const host::PluginGroup& g, const host::PluginPrefs& prefs, float w) {
  const auto& P = theme::pal();
  std::vector<std::string> moved, off;
  int64_t since = 0;
  std::string what;
  size_t crashes = 0;
  int64_t last = 0;
  for (size_t m : g.members) {
    const std::string& t = s.items[m].type;
    const host::health::Record r = host::health::record(t);
    for (const auto& e : r.events)
      if (e.kind == "crash") ++crashes, last = std::max(last, e.time);
    if (prefs.autoSandbox.count(t)) {
      moved.push_back(t);
      if (r.movedSince > since) since = r.movedSince, what = r.movedWhat;
    }
    if (prefs.disabled.count(t)) off.push_back(t);
  }
  if (moved.empty() && off.empty() && crashes == 0) return;
  ImGui::Dummy(ImVec2(0, theme::kS1));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
  char buf[400];
  if (!moved.empty()) {
    char date[32] = "";
    if (since > 0) {
      const std::time_t tt = static_cast<std::time_t>(since);
      if (const std::tm* lt = std::localtime(&tt)) std::strftime(date, sizeof date, "%Y-%m-%d", lt);
    }
    const char* doing = host::health::doingWords(crash::pluginCallFromWord(what));
    if (*doing)
      std::snprintf(buf, sizeof buf, i18n::tr("Moved to its own process on %s, after it closed Gridline while %s."), date, i18n::tr(doing));
    else
      std::snprintf(buf, sizeof buf, i18n::tr("Moved to its own process on %s, after it closed Gridline."), date);
    ImGui::TextColored(theme::vec(P.text), "%s", buf);
    if (ui::TextButton("Run inside Gridline", false, 0, "Runs it inside Gridline again. If it closes Gridline again, Gridline asks first."))
      for (const std::string& t : moved)
        changeHostedPlacement(a, t, [&] {
          host::setAutoSandbox(t, false);
          host::health::clearMoved(t);
        });
  }
  if (!off.empty()) {
    ImGui::TextColored(theme::vec(P.text), "%s", i18n::tr("Turned off after a crash: Gridline does not load it. Projects keep its settings."));
    if (ui::TextButton("Turn it back on", false, 0, "Loads it again wherever a project uses it"))
      for (const std::string& t : off) changeHostedPlacement(a, t, [&] { host::setPluginDisabled(t, false); });
  }
  if (crashes > 0) {  // the crash history (this computer's, the last 90 days)
    char date[32] = "";
    const std::time_t tt = static_cast<std::time_t>(last);
    if (const std::tm* lt = last > 0 ? std::localtime(&tt) : nullptr) std::strftime(date, sizeof date, "%Y-%m-%d", lt);
    if (crashes == 1) std::snprintf(buf, sizeof buf, i18n::tr("Closed Gridline once in the last 90 days, on %s."), date);
    else std::snprintf(buf, sizeof buf, "%s", i18n::pluralf(static_cast<long>(crashes), "Closed Gridline %d time in the last 90 days, last on %s.", "Closed Gridline %d times in the last 90 days, last on %s.", static_cast<int>(crashes), date).c_str());
    ImGui::TextColored(theme::vec(P.textFaint), "%s", buf);
  }
  ImGui::PopTextWrapPos();
}

int groupSandbox(const host::GroupSnapshot& s, const host::PluginGroup& g, const host::PluginPrefs& prefs) {
  size_t n = 0;
  for (size_t m : g.members)  // K-437: blocked ones run there; K-473: so do ones moved there after a crash
    n += prefs.sandbox.count(s.items[m].type) || prefs.autoSandbox.count(s.items[m].type) || host::blocksNetwork(s.items[m].type);
  return n == 0 ? 0 : n == g.members.size() ? 2 : 1;
}

// K-437: every format of the group (the plugin's internet access is set for all of them).
std::vector<std::string> groupTypes(const host::GroupSnapshot& s, const host::PluginGroup& g) {
  std::vector<std::string> out;
  for (size_t m : g.members) out.push_back(s.items[m].type);
  return out;
}

bool matches(const host::GroupSnapshot& s, const host::PluginGroup& g, const std::string& cat, const std::string& q) {
  if (q.empty()) return true;
  if (lower(g.name).find(q) != std::string::npos || lower(g.vendor).find(q) != std::string::npos || lower(cat).find(q) != std::string::npos ||
      lower(i18n::tr(cat.c_str())).find(q) != std::string::npos)
    return true;
  for (size_t m : g.members)
    if (lower(formatLabel(s.items[m].format)) == q) return true;
  return false;
}

Model buildModel(const host::PluginPrefs& prefs, const std::string& q) {
  ManagerState& ms = state();
  Model md;
  md.snap = host::pluginGroups();
  const host::GroupSnapshot& s = *md.snap;
  for (const auto& e : host::cacheEntries()) {
    if (!e.ok && !prefs.disabledFormats.count(e.format)) md.failed.push_back(e);
    if (e.ok) md.perFormat[e.format] += std::max(0, e.classes);
  }
  md.counts[kFailed] = static_cast<int>(md.failed.size());
  std::vector<Row> main, suite;
  for (const host::PluginGroup& g : s.groups) {
    const std::string key = groupKey(g);
    md.byKey[key] = &g;  // the last group of a key, as the details always showed
    Row r;
    r.g = &g;
    r.category = shownCategory(s, g, prefs);
    r.fav = groupFav(s, g, prefs);
    r.sandbox = groupSandbox(s, g, prefs);
    r.net = host::netAccess(s.items[g.preferred].type);
    for (size_t m : g.members) r.netAny = r.netAny || prefs.netBlock.count(s.items[m].type) > 0;
    if (g.ownSuite) {
      ++md.suiteCount;
    } else {
      ++md.counts[kAll];
      ++md.counts[g.instrument ? kInstruments : kEffects];
      if (r.fav) ++md.counts[kFavourites];
      if (r.netAny) ++md.counts[kOffline];
    }
    if (ms.view == kInstruments && !g.instrument) continue;
    if (ms.view == kEffects && g.instrument) continue;
    if (ms.view == kFavourites && (!r.fav || g.ownSuite)) continue;
    if (ms.view == kOffline && (!r.netAny || g.ownSuite)) continue;
    if (!matches(s, g, r.category, q)) continue;
    r.key = key;
    // K-73: the sort keys once per row, not twice per comparison.
    r.sortName = lower(g.name);
    r.sortColumn = ms.sortColumn == 3 ? lower(r.category) : ms.sortColumn == 4 ? lower(g.vendor) : std::string();
    (g.ownSuite ? suite : main).push_back(std::move(r));
  }
  auto cmp = [&](const Row& x, const Row& y) {
    const std::string* a1 = &x.sortColumn;
    const std::string* b1 = &y.sortColumn;
    if (*a1 == *b1) a1 = &x.sortName, b1 = &y.sortName;
    if (*a1 == *b1) return false;
    return ms.sortAscending ? *a1 < *b1 : *a1 > *b1;
  };
  std::stable_sort(main.begin(), main.end(), cmp);
  std::stable_sort(suite.begin(), suite.end(), cmp);
  md.rows = std::move(main);
  if (!suite.empty()) {
    Row h;
    h.key = "##suite";
    md.rows.push_back(h);
    if (ms.suiteOpen)
      for (auto& r : suite) md.rows.push_back(std::move(r));
  }
  // The formats column: the most formats any plugin comes in.
  size_t slots = 1;
  for (const Row& r : md.rows)
    if (r.g) {
      std::set<std::string> f;
      for (size_t m : r.g->members) f.insert(s.items[m].format);
      slots = std::max(slots, f.size());
    }
  md.slotsWidth = static_cast<float>(slots) * kSlotW - 4;
  {  // K-437: once per category, not per row (thousands of plugins share a few dozen categories)
    std::set<std::string> cats;
    for (const Row& r : md.rows) cats.insert(r.category);
    for (const std::string& c : cats) md.categoryWidth = std::max(md.categoryWidth, ImGui::CalcTextSize(c.c_str()).x * theme::kFontLabel / ImGui::GetFontSize());
  }
  return md;
}

// K-73: the model of the last frame while nothing it shows has changed. With a big collection
// (thousands of plugins) building it took longer than drawing the window.
Model& currentModel(const host::PluginPrefs& prefs, const std::string& q) {
  struct Key {
    const host::GroupSnapshot* snap = nullptr;
    uint64_t prefsGen = 0, cacheChanges = 0;
    int view = 0, sortColumn = 0;
    bool sortAscending = false, suiteOpen = false;
    std::string q;
    bool operator==(const Key& o) const {
      return snap == o.snap && prefsGen == o.prefsGen && cacheChanges == o.cacheChanges && view == o.view && sortColumn == o.sortColumn &&
             sortAscending == o.sortAscending && suiteOpen == o.suiteOpen && q == o.q;
    }
  };
  static Model md;
  static Key last;
  static bool built = false;
  const ManagerState& ms = state();
  Key k{host::pluginGroups().get(), host::pluginPrefsGeneration(), host::scanStatus().cacheChanges, ms.view, ms.sortColumn, ms.sortAscending, ms.suiteOpen, q};
  if (!built || !(k == last)) {
    md = buildModel(prefs, q);
    k.snap = md.snap.get();  // the snapshot the rows point into
    last = k;
    built = true;
  }
  return md;
}

// ---------------------------------------------------------------- actions

void setFavourite(const host::GroupSnapshot& s, const host::PluginGroup& g, host::PluginPrefs& prefs, bool on) {
  for (size_t m : g.members) prefs.favourites.erase(s.items[m].type);
  if (on) prefs.favourites.insert(s.items[g.preferred].type);
}

void setSandbox(App& a, const host::GroupSnapshot& s, const host::PluginGroup& g, bool on) {
  for (size_t m : g.members) setHostedSandbox(a, s.items[m].type, on);  // saves the setting itself
}

// The browser lists `type` for this plugin from now on.
void setPreferred(const host::GroupSnapshot& s, const host::PluginGroup& g, host::PluginPrefs& prefs, size_t member) {
  const bool fav = groupFav(s, g, prefs);
  for (size_t m : g.members) prefs.preferTypes.erase(s.items[m].type);
  // Only a pick that differs from the global order is stored.
  const std::vector<std::string> order = host::formatOrder(prefs.preferredFormat);
  size_t auto_ = g.members.front();
  int best = 1 << 20;
  for (size_t m : g.members) {
    const int r = static_cast<int>(std::find(order.begin(), order.end(), s.items[m].format) - order.begin());
    if (r < best) best = r, auto_ = m;
  }
  if (member != auto_) prefs.preferTypes.insert(s.items[member].type);
  if (fav) {  // the favourite follows the listed format
    for (size_t m : g.members) prefs.favourites.erase(s.items[m].type);
    prefs.favourites.insert(s.items[member].type);
  }
}

void addToProject(App& a, const std::string& type, bool instrument) {
  if (instrument) {
    a.showNewInstrument(a.addInstrument(type));
    return;
  }
  const Song& s = a.doc.song();
  ObjectId mid = a.selMixer != kNoId ? a.selMixer : (s.mixer.size() > 1 ? s.mixer[1].id : kNoId);
  if (const MixerTrack* t = s.mixerTrack(mid)) {
    if (const int k = fxslots::firstFree(*t, true); k >= 0) {  // K-525: a full track grows (up to 50)
      a.doc.setSlotPlugin(t->id, k, type);
      a.fxEditor = {t->id, k};
      a.selMixer = t->id;
      return;
    }
    a.notify("No free effect slot on the selected mixer track", true);
  }
}

void chooseFolder(App& a) {
  a.fileDialog = {};
  a.fileDialog.open = true;
  a.fileDialog.title = i18n::N_("Add a plugin folder");
  a.fileDialog.dir = platform::homeDir();
  a.fileDialog.exts = {"/"};  // folder mode
  a.fileDialog.onOk = [](const std::string& dir) {
    host::PluginPrefs p = host::pluginPrefs();
    if (std::find(p.extraFolders.begin(), p.extraFolders.end(), dir) == p.extraFolders.end()) {
      p.extraFolders.push_back(dir);
      host::setPluginPrefs(p);
    }
  };
}

// ---------------------------------------------------------------- left column

void scanCard(App& a, const Model& md) {
  const auto& P = pal();
  ManagerState& ms = state();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const host::ScanStatus ss = host::scanStatus();
  const float w = ImGui::GetContentRegionAvail().x;
  ImVec2 p = ImGui::GetCursorScreenPos();
  char num[32];
  std::snprintf(num, sizeof num, "%d", md.counts[kAll]);
  text(dl, a.fontBold, 24.0f, ImVec2(p.x, p.y - 2), P.text, num);
  const float nw = textW(a.fontBold, 24.0f, num);
  const std::string unit = i18n::plural(md.counts[kAll], "plugin", "plugins");  // (the number is drawn on its own, larger)
  text(dl, a.fontRegular, theme::kFontBody, ImVec2(p.x + nw + 6, p.y + 7), P.textDim, unit.c_str());
  ImGui::Dummy(ImVec2(w, 28));
  // Status line: scanning progress, failed plugins, or all clear.
  p = ImGui::GetCursorScreenPos();
  if (ss.running) {
    const float frac = ss.total > 0 ? std::clamp(static_cast<float>(ss.done) / static_cast<float>(ss.total), 0.0f, 1.0f) : 0.0f;
    dl->AddRectFilled(ImVec2(p.x, p.y + 4), ImVec2(p.x + w, p.y + 8), colors().field, 2.0f);
    dl->AddRectFilled(ImVec2(p.x, p.y + 4), ImVec2(p.x + std::max(4.0f, w * frac), p.y + 8), P.accent, 2.0f);
    char b[96];
    if (!ss.searching.empty()) std::snprintf(b, sizeof b, "%s", i18n::tr("Looking for plugins"));  // K-71: a big folder takes a while
    else std::snprintf(b, sizeof b, i18n::tr("Scanning %d / %d"), std::min(ss.done + 1, std::max(1, ss.total)), ss.total);
    text(dl, a.fontRegular, theme::kFontCaption, ImVec2(p.x, p.y + 13), P.text, b);
    const std::string cur = !ss.searching.empty() ? ss.searching : host::scanCurrentLabel(ss);
    // 0.7.8: the plugin's name starts where the widest count ends ("Scanning 120 / 120"), not
    // where this one does: it never moves while the count goes up.
    char widest[96];
    if (!ss.searching.empty()) std::snprintf(widest, sizeof widest, "%s", b);
    else std::snprintf(widest, sizeof widest, i18n::tr("Scanning %d / %d"), std::max(1, ss.total), std::max(1, ss.total));
    const float bw = textW(a.fontRegular, theme::kFontCaption, widest) + 8;
    text(dl, a.fontMono, 10.5f, ImVec2(p.x + bw, p.y + 14), P.textFaint, cur.c_str(), w - bw);
    ImGui::Dummy(ImVec2(w, 32));
  } else {
    if (md.counts[kFailed] > 0) {
      const std::string t = i18n::plural(md.counts[kFailed], "%d plugin failed to scan", "%d plugins failed to scan");
      ImGui::SetNextItemAllowOverlap();
      const bool click = ImGui::InvisibleButton("##failedlink", ImVec2(w, 18));
      const bool hov = ImGui::IsItemHovered();
      ui::drawIcon(dl, ui::Icon::Info, ImVec2(p.x + 6, p.y + 9), 12, P.danger);
      text(dl, a.fontRegular, theme::kFontCaption, ImVec2(p.x + 17, p.y + 2), hov ? P.text : P.danger, t.c_str(), w - 17);
      if (hov) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ui::Tooltip("Show the plugins that crashed, hung or failed to load");
      }
      if (click) ms.view = kFailed;
    } else {
      ui::drawIcon(dl, ui::Icon::Check, ImVec2(p.x + 6, p.y + 9), 12, theme::lit(P.led));
      text(dl, a.fontRegular, theme::kFontCaption, ImVec2(p.x + 17, p.y + 2), P.textDim, i18n::tr("Every plugin scanned cleanly"), w - 17);
      ImGui::Dummy(ImVec2(w, 18));
    }
    ImGui::Dummy(ImVec2(0, 4));
  }
  // Halves, unless a translated name needs more than its half: then the other button gives it the room.
  const float half = std::floor((w - 6) * 0.5f);
  const float needFind = std::ceil(ui::TextButtonWidth("Find plugins")), needAll = std::ceil(ui::TextButtonWidth("Rescan all"));
  const float findW = needFind > half ? std::min(needFind, w - 6 - std::min(needAll, half))
                      : needAll > half ? std::max(needFind, w - 6 - needAll)
                                       : half;
  ImGui::BeginDisabled(ss.running);
  if (ui::PrimaryButton("Find plugins", findW, "Scans new and updated plugins in the folders below (each in its own process)")) {
    host::startScan(host::selfExecutablePath(), false);
    a.scanByUser = true;
  }
  ImGui::SameLine(0, 6);
  if (ui::TextButton("Rescan all", false, w - 6 - findW, "Scans every plugin again, including failed ones")) {
    host::startScan(host::selfExecutablePath(), true);
    a.scanByUser = true;
  }
  ImGui::EndDisabled();
}

void formatChips(App& a, const Model& md, host::PluginPrefs& prefs, bool& changed) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const std::map<std::string, int>& perFormat = md.perFormat;  // K-73: counted with the model
  const auto& fmts = host::formats();
  const float w = ImGui::GetContentRegionAvail().x, gap = 6, h = 26;
  const int cols = w >= 3 * 72 + 2 * gap ? 3 : 2;
  const float cw = std::floor((w - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols));
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  for (size_t i = 0; i < fmts.size(); ++i) {
    const host::Format& f = fmts[i];
    const bool on = !prefs.disabledFormats.count(f.id);
    const ImVec2 q(origin.x + static_cast<float>(static_cast<int>(i) % cols) * (cw + gap), origin.y + static_cast<float>(static_cast<int>(i) / cols) * (h + gap));
    ImGui::SetCursorScreenPos(q);
    ImGui::PushID(f.id);
    const bool chipHit = ImGui::InvisibleButton("##chip", ImVec2(cw, h));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Toggle, f.label), a11ytree::states(on ? a11y::state::Pressed : 0);  // K-475 A8b: a format on or off
    if (chipHit) {
      if (on) prefs.disabledFormats.insert(f.id);
      else prefs.disabledFormats.erase(f.id);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered();
    ui::FocusRing();
    if (hov) ui::Tooltip(on ? "On: scanned and listed (click to switch off)" : "Off: not scanned, hidden everywhere (click to switch on)");
    const ImVec2 b(q.x + cw, q.y + h);
    const theme::FaceLook look = ui::face::button(dl, q, b, theme::radius(), on, hov, ImGui::IsItemActive(), false, 0, "plugins.format");  // K-628
    const ImU32 quiet = theme::readableOn(P.textDim, look.face, 4.5f);
    if (on) ui::drawIcon(dl, ui::Icon::Check, ImVec2(q.x + 12, q.y + h * 0.5f), 11, look.text);
    else dl->AddCircle(ImVec2(q.x + 12, q.y + h * 0.5f), 4.5f, quiet, 0, 1.2f);
    text(dl, a.fontBold, theme::kFontCaption, ImVec2(q.x + 22, q.y + (h - theme::kFontCaption) * 0.5f - 1), look.text, f.label);
    const auto it = perFormat.find(f.id);
    char n[16];
    std::snprintf(n, sizeof n, "%d", it == perFormat.end() ? 0 : it->second);
    const float nw = textW(a.fontMono, 10.5f, n);
    text(dl, a.fontMono, 10.5f, ImVec2(b.x - nw - 7, q.y + (h - 10.5f) * 0.5f - 0.5f), quiet, on ? n : i18n::tr("off"));
    ImGui::PopID();
  }
  const int rowsN = (static_cast<int>(fmts.size()) + cols - 1) / cols;
  ImGui::SetCursorScreenPos(origin);
  ImGui::Dummy(ImVec2(w, static_cast<float>(rowsN) * (h + gap) - gap));

  // Preferred format: what the browser lists when a plugin comes in several.
  ImGui::Dummy(ImVec2(0, 4));
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Preferred format"));
  ui::Hint("The browser lists each plugin once, in this format when it is installed in several (each plugin can override it)");
  ImGui::SameLine();
  const float cbw = std::max(80.0f, ImGui::GetContentRegionAvail().x);
  std::string preview = prefs.preferredFormat.empty() ? std::string(i18n::tr("Automatic")) : std::string(formatLabel(prefs.preferredFormat));
  const bool formats = ui::BeginCombo("##prefFormat", preview.c_str(), cbw);
  if (!formats && a11ytree::collecting()) a11ytree::node(a11y::Role::ComboBox, i18n::tr("Preferred format"), preview);  // K-475
  if (formats) {
    if (ImGui::Selectable(i18n::tr("Automatic (VST3, CLAP, AU, LV2, VST2)"), prefs.preferredFormat.empty())) {
      prefs.preferredFormat.clear();
      changed = true;
    }
    for (const host::Format& f : fmts) {
      if (ImGui::Selectable(f.label, prefs.preferredFormat == f.id)) {
        prefs.preferredFormat = f.id;
        changed = true;
      }
    }
    ImGui::EndCombo();
  }
  bool all = prefs.browserAllFormats;
  if (ImGui::Checkbox(i18n::tr("List every format in the browser"), &all)) {
    prefs.browserAllFormats = all;
    changed = true;
  }
  ui::Hint("Off: one entry per plugin in the browser and the plugin picker");
}

struct FolderRow {
  std::string tag, path;
  bool user = false, exists = true;
  size_t index = 0;    // user folder index (every format)
  std::string format;  // K-13: a format's own folder ("" = every format / default)
  bool searched = true;  // K-13: off, missing or listed twice: not searched
};

void folderList(App& a, host::PluginPrefs& prefs, bool& changed, float height) {
  const auto& P = pal();
  const Colors C = colors();
  std::vector<FolderRow> rows;
  std::map<std::string, bool> everyExists;  // K-73: the folders for every format as the rows found them
  // K-13: each format's folders as Settings > Plugins sets them (host/PluginFolders.h).
  for (const host::Format& f : host::formats()) {
    if (prefs.disabledFormats.count(f.id)) continue;
    for (const auto& r : host::folderRowsForDisplay(f, prefs)) {  // K-73: no disk look per frame
      if (r.source == host::FolderSource::Every) {  // listed once, below
        everyExists.emplace(r.path, r.exists);
        continue;
      }
      FolderRow row{f.label, r.path, false, r.exists, 0, {}, r.searched() || !host::folderSearchApplies(f.id)};
      if (r.source == host::FolderSource::User) row.format = f.id;
      rows.push_back(row);
    }
  }
  for (size_t i = 0; i < prefs.extraFolders.size(); ++i) {
    std::error_code ec;
    const bool on = !prefs.disabledFolders.count(host::folderKey("*", prefs.extraFolders[i]));
    const auto known = everyExists.find(prefs.extraFolders[i]);
    const bool exists = known != everyExists.end() ? known->second : fs::is_directory(prefs.extraFolders[i], ec);
    rows.push_back(FolderRow{"", prefs.extraFolders[i], true, exists, i, {}, on});
  }
  std::string removeFormat, removePath;
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(C.field));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, theme::radiusLg());
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4, 4));
  ImGui::BeginChild("##folders", ImVec2(0, height), ImGuiChildFlags_None);
  ImGui::PopStyleVar(2);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float rowH = 22, tagW = 38;
  int removeAt = -1;
  for (size_t i = 0; i < rows.size(); ++i) {
    const FolderRow& r = rows[i];
    ImGui::PushID(static_cast<int>(i));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##row", ImVec2(w, rowH));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::ListItem, r.path, r.tag);  // K-475 A8b: a plugin folder, its format as value
    const bool hov = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem);
    if (hov) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + rowH), C.rowHover, theme::radius());
    const bool removable = r.user || !r.format.empty();
    if (r.user) badge(dl, a.fontMono, ImVec2(p.x + 2, p.y + 3), rowH - 6, i18n::tr("USER"), false, !r.searched, tagW);
    else badge(dl, a.fontMono, ImVec2(p.x + 2, p.y + 3), rowH - 6, r.tag.c_str(), false, !r.exists || !r.searched, tagW);
    const float x0 = p.x + tagW + 9;
    float right = p.x + w - 4;
    if (removable) right -= 20;
    if (!r.exists || !r.searched) {
      const char* miss = !r.exists ? i18n::tr("missing") : i18n::tr("off");
      const float mw = textW(a.fontRegular, theme::kFontLabel, miss);
      text(dl, a.fontRegular, theme::kFontLabel, ImVec2(right - mw, p.y + (rowH - theme::kFontLabel) * 0.5f - 1),
           removable && !r.exists ? P.danger : P.textFaint, miss);
      right -= mw + 8;
    }
    const std::string shown = fitMiddle(a.fontMono, 10.5f, tildePath(r.path), right - x0);
    text(dl, a.fontMono, 10.5f, ImVec2(x0, p.y + (rowH - 10.5f) * 0.5f - 0.5f), r.exists && r.searched ? P.text : P.textFaint, shown.c_str());
    if (hov && !ImGui::IsAnyItemActive()) {
      std::string tip = r.path + "\n";
      if (r.user) tip += i18n::tr("Your folder: searched for every format");
      else if (!r.format.empty()) tip += std::string(i18n::tr("Your folder for ")) + r.tag;
      else tip += std::string(i18n::tr("Default folder for ")) + r.tag;
      if (!r.exists) tip += std::string("\n") + i18n::tr("Not found on this computer: nothing to scan here");
      else if (!r.searched) tip += std::string("\n") + i18n::tr("Not searched: switched off or listed twice (Settings > Plugins)");
      ImGui::SetTooltip("%s", tip.c_str());
    }
    if (removable) {
      ImGui::SetCursorScreenPos(ImVec2(p.x + w - 21, p.y + 2));
      if (ui::IconButton("##rm", ui::Icon::Trash, false, 18, "Remove this folder")) {
        if (r.user) removeAt = static_cast<int>(r.index);
        else removeFormat = r.format, removePath = r.path;
      }
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rowH));
    ImGui::PopID();
  }
  ImGui::Dummy(ImVec2(0, 0));
  ImGui::EndChild();
  ImGui::PopStyleColor();
  if (removeAt >= 0) {
    prefs.disabledFolders.erase(host::folderKey("*", prefs.extraFolders[static_cast<size_t>(removeAt)]));
    prefs.extraFolders.erase(prefs.extraFolders.begin() + removeAt);
    changed = true;
  }
  if (!removeFormat.empty()) {  // K-13: one format's own folder
    auto& list = prefs.formatFolders[removeFormat];
    list.erase(std::remove(list.begin(), list.end(), removePath), list.end());
    if (list.empty()) prefs.formatFolders.erase(removeFormat);
    prefs.disabledFolders.erase(host::folderKey(removeFormat, removePath));
    changed = true;
  }
  // Add: a typed / pasted path, or the folder chooser.
  ManagerState& ms = state();
  const float bw = ui::TextButtonWidth("Add");
  ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - bw - 26 - 8));
  const bool enter = ImGui::InputTextWithHint("##addfolder", i18n::tr("Paste a folder path"), ms.folder, sizeof ms.folder, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SameLine(0, 4);
  if (ui::IconButton("##pick", ui::Icon::Folder, false, ImGui::GetFrameHeight(), "Choose a folder to search for plugins")) chooseFolder(a);
  ImGui::SameLine(0, 4);
  if ((ui::TextButton("Add", false, bw, "Also search this folder for plugins of every format") || enter) && ms.folder[0]) {
    std::string f = ms.folder;
    if (f.size() > 1 && f[0] == '~' && (f[1] == '/' || f[1] == '\\')) f = platform::homeDir() + f.substr(1);
    std::error_code ec;
    if (!fs::is_directory(f, ec)) {
      a.notify("Not a folder: " + f, true);
    } else if (std::find(prefs.extraFolders.begin(), prefs.extraFolders.end(), f) == prefs.extraFolders.end()) {
      prefs.extraFolders.push_back(f);
      changed = true;
      ms.folder[0] = 0;
    }
  }
}

void leftColumn(App& a, const Model& md, host::PluginPrefs& prefs, bool& changed) {
  caption(a, i18n::N_("SCAN"));
  scanCard(a, md);
  ImGui::Dummy(ImVec2(0, theme::kS2));
  caption(a, i18n::N_("FORMATS"));
  formatChips(a, md, prefs, changed);
  ImGui::Dummy(ImVec2(0, theme::kS2));
  caption(a, i18n::N_("SEARCH FOLDERS"));
  const float addH = 2 * (ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y) + 2;
  folderList(a, prefs, changed, std::max(110.0f, ImGui::GetContentRegionAvail().y - addH - ImGui::GetStyle().ItemSpacing.y));
  // K-13: per-format folders, the Default switch and rescanning one folder live in Settings > Plugins.
  if (ui::TextButton("Folders per format...", false, ImGui::GetContentRegionAvail().x, "Settings > Plugins: each format's folders, switch folders on and off, rescan one folder"))
    openPluginFolderSettings(a);
}

// ---------------------------------------------------------------- right column

// View tabs with counts (the segmented control's look).
void viewTabs(App& a, const Model& md, float maxW) {
  const auto& P = pal();
  ManagerState& ms = state();
  static const char* const labels[kViewCount] = {i18n::N_("All"),        i18n::N_("Instruments"), i18n::N_("Effects"),
                                                 i18n::N_("Favourites"), i18n::N_("Offline"),     i18n::N_("Failed")};
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float h = ImGui::GetFrameHeight() + 4;
  const float pad = 10, gapN = 6;
  float ws[kViewCount], total = 4;
  char nums[kViewCount][16];
  for (int i = 0; i < kViewCount; ++i) {
    std::snprintf(nums[i], sizeof nums[i], "%d", md.counts[i]);
    ws[i] = textW(a.fontRegular, ImGui::GetFontSize(), i18n::tr(labels[i])) + gapN + textW(a.fontMono, 10.5f, nums[i]) + pad * 2;
    total += ws[i];
  }
  const bool compact = total > maxW;  // narrow: counts hidden
  if (compact) {
    total = 4;
    for (int i = 0; i < kViewCount; ++i) total += (ws[i] = textW(a.fontRegular, ImGui::GetFontSize(), i18n::tr(labels[i])) + 14);
  }
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float r = std::min(theme::radius(), ImGui::GetStyle().FrameRounding);  // K-628: the shared joined switch
  ui::face::track(dl, p, ImVec2(p.x + total, p.y + h), r);
  float x = p.x + 2;
  for (int i = 0; i < kViewCount; ++i) {
    ImGui::PushID(i);
    const ImVec2 q(x, p.y + 2), q1(x + ws[i], p.y + h - 2);
    ImGui::SetCursorScreenPos(q);
    if (ImGui::InvisibleButton("##tab", ImVec2(ws[i], h - 4)) && ms.view != i) ms.view = i;
    if (a11ytree::collecting())  // K-475 A8b: a view tab named by its text, its count as value; the shown one selected
      a11ytree::node(a11y::Role::Tab, i18n::tr(labels[i]), nums[i]), a11ytree::states(ms.view == i ? a11y::state::Selected : 0);
    const bool hov = ImGui::IsItemHovered(), on = ms.view == i;
    ui::FocusRing();
    const theme::FaceLook look = ui::face::segment(dl, q, q1, std::max(0.0f, r - 1.0f), on, hov, ImGui::IsItemActive(), false, 0, "plugins.view");
    const char* l = i18n::tr(labels[i]);
    const float fs = ImGui::GetFontSize();
    const ImU32 tc = look.text, under = on ? look.face : theme::trackFill(P);
    const bool danger = i == kFailed && md.counts[i] > 0;
    if (compact) {
      text(dl, a.fontRegular, fs, ImVec2(q.x + 7, q.y + (h - 4 - fs) * 0.5f), tc, l);
    } else {
      const float lw = textW(a.fontRegular, fs, l);
      text(dl, a.fontRegular, fs, ImVec2(q.x + pad, q.y + (h - 4 - fs) * 0.5f), tc, l);
      text(dl, a.fontMono, 10.5f, ImVec2(q.x + pad + lw + gapN, q.y + (h - 4 - 10.5f) * 0.5f), theme::readableOn(danger ? P.danger : on ? tc : P.textDim, under, 4.5f), nums[i]);
    }
    x += ws[i];
    ImGui::PopID();
  }
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(total, h));
}

void searchBox(App& a, float w) {
  const auto& P = pal();
  ManagerState& ms = state();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = ImGui::GetFrameHeight() + 4;
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(28, ImGui::GetStyle().FramePadding.y + 2));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, theme::radiusLg());
  ImGui::SetNextItemWidth(w);
  if (ms.focusSearch) {
    ImGui::SetKeyboardFocusHere();
    ms.focusSearch = false;
  }
  ImGui::InputTextWithHint("##search", w >= 240 ? i18n::tr("Search name, vendor, category, format") : i18n::tr("Search plugins"), ms.search,
                           sizeof ms.search);
  const bool active = ImGui::IsItemActive();
  ImGui::PopStyleVar(2);
  ui::FocusRing();
  if (active && ::gl::keys::escapePressed(false)) ms.search[0] = 0;
  ui::drawIcon(dl, ui::Icon::Search, ImVec2(p.x + 14, p.y + h * 0.5f), 12, P.textFaint);
  if (ms.search[0]) {
    ImGui::SetCursorScreenPos(ImVec2(p.x + w - h + 2, p.y + 2));
    if (ui::IconButton("##clear", ui::Icon::Close, false, h - 4, "Clear the search (Esc)")) ms.search[0] = 0;
  }
  (void)a;
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(w, h));
}

// Table header row, taller than ImGui's default and on the panel colour.
void headersRow(int columns) {
  const float h = 26;
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers, h);
  for (int c = 0; c < columns; ++c) {
    if (!ImGui::TableSetColumnIndex(c)) continue;
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (h - ImGui::GetFontSize()) * 0.5f - 1);
    ImGui::PushID(c);
    ImGui::TableHeader(ImGui::TableGetColumnName(c));
    ImGui::PopID();
  }
}

// Format tags of a row in the platform's format order; the listed one lit.
void formatSlots(App& a, ImDrawList* dl, ImVec2 p, float rowH, const host::GroupSnapshot& s, const host::PluginGroup& g, bool dim) {
  const float h = 17;
  float x = p.x;
  for (const host::Format& f : host::formats()) {
    bool has = false, pref = false;
    for (size_t m : g.members)
      if (s.items[m].format == f.id) {
        has = true;
        pref = pref || m == g.preferred;
      }
    if (!has) continue;
    badge(dl, a.fontMono, ImVec2(x, p.y + (rowH - h) * 0.5f), h, f.label, pref && !dim && g.members.size() > 1, dim, kSlotW - 4);
    x += kSlotW;
  }
}

// Width of the formats column (worked out with the model, K-73).
float formatSlotsWidth(const Model& md) { return md.slotsWidth; }

// K-437: a click on a row. Ctrl / Cmd adds or removes it from the picked rows, Shift picks the rows
// from the selected one to it; a plain click picks only it. The bulk bar acts on the picked rows.
void pickRow(const Model& md, const std::string& key) {
  ManagerState& ms = state();
  const ImGuiIO& io = ImGui::GetIO();
  if (io.KeyShift && !ms.selected.empty()) {
    int from = -1, to = -1;
    for (size_t i = 0; i < md.rows.size(); ++i) {
      if (md.rows[i].key == ms.selected) from = static_cast<int>(i);
      if (md.rows[i].key == key) to = static_cast<int>(i);
    }
    if (from >= 0 && to >= 0) {
      if (from > to) std::swap(from, to);
      for (int i = from; i <= to; ++i)
        if (md.rows[static_cast<size_t>(i)].g && !md.rows[static_cast<size_t>(i)].g->ownSuite) ms.multi.insert(md.rows[static_cast<size_t>(i)].key);
    }
  } else if (io.KeyCtrl || io.KeySuper) {
    if (ms.multi.empty() && !ms.selected.empty()) ms.multi.insert(ms.selected);
    if (!ms.multi.erase(key)) ms.multi.insert(key);
  } else {
    ms.multi.clear();
  }
  ms.selected = key;
}

// The picked rows still shown (a search or another view may hide some).
std::vector<const host::PluginGroup*> pickedGroups(const Model& md) {
  std::vector<const host::PluginGroup*> out;
  for (const Row& r : md.rows)
    if (r.g && !r.g->ownSuite && state().multi.count(r.key)) out.push_back(r.g);
  return out;
}

// K-437: the Internet cell: a globe, crossed out and lit while the plugin is kept off the internet,
// in the hot colour while it is allowed until Gridline closes, faint (on hover) while allowed.
void netCell(App& a, const host::GroupSnapshot& s, const host::PluginGroup& g, const Row& row, float rowH, bool rowHot) {
  const auto& P = pal();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float cw = ImGui::GetContentRegionAvail().x;
  const char* unavailable = netBlockUnavailableReason();
  const bool blocked = row.net == host::NetAccess::Blocked, session = row.net == host::NetAccess::AllowedUntilClose;
  ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + (rowH - 22) * 0.5f));
  const bool clicked = ImGui::InvisibleButton("##net", ImVec2(std::max(22.0f, cw), 22));
  const bool hov = ImGui::IsItemHovered();
  if (hov) {
    if (unavailable && !blocked && !session) ui::Tooltip(unavailable);
    else ui::Tooltip(blocked   ? "Internet access blocked (click to allow it)"
                     : session ? "Allowed until Gridline closes (click to block it again now)"
                               : "Internet access allowed (click to block it)");
  }
  const ImVec2 c(std::round(p.x + std::max(22.0f, cw) * 0.5f), std::round(p.y + rowH * 0.5f));
  if (blocked) ui::drawIcon(ImGui::GetWindowDrawList(), ui::Icon::GlobeOff, c, 14, theme::lit(P.led));
  else if (session) ui::drawIcon(ImGui::GetWindowDrawList(), ui::Icon::Globe, c, 14, theme::lit(P.hot));
  else if (hov || rowHot) ui::drawIcon(ImGui::GetWindowDrawList(), ui::Icon::Globe, c, 14, hov ? P.text : P.textFaint);
  if (clicked && !(unavailable && !blocked && !session))
    setHostedNetAccess(a, groupTypes(s, g), blocked ? host::NetAccess::Allowed : host::NetAccess::Blocked);
}

// K-437: the bulk bar under the table while several rows are picked.
constexpr float kBulkBarH = 40;
void bulkBar(App& a, const Model& md, float width) {
  const auto& P = pal();
  const Colors C = colors();
  ManagerState& ms = state();
  const std::vector<const host::PluginGroup*> picked = pickedGroups(md);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  dl->AddRectFilled(p, ImVec2(p.x + width, p.y + kBulkBarH), theme::mix(C.panel, P.accent, P.dark ? 0.12f : 0.08f), theme::radiusLg());
  dl->AddRect(p, ImVec2(p.x + width, p.y + kBulkBarH), theme::withAlpha(P.accent, 0.45f), theme::radiusLg());
  const std::string n = i18n::plural(static_cast<long>(picked.size()), "%d selected", "%d selected");
  const float fs = ImGui::GetFontSize();
  text(dl, a.fontBold, fs, ImVec2(p.x + 12, p.y + (kBulkBarH - fs) * 0.5f - 1), P.text, n.c_str());
  std::vector<std::string> types;
  for (const host::PluginGroup* g : picked)
    for (const std::string& t : groupTypes(*md.snap, *g)) types.push_back(t);
  const char* unavailable = netBlockUnavailableReason();
  float x = p.x + 12 + textW(a.fontBold, fs, n.c_str()) + 14;
  const float by = p.y + (kBulkBarH - ImGui::GetFrameHeight()) * 0.5f;
  const float closeW = ImGui::GetFrameHeight();
  const float right = p.x + width - 8 - closeW - 8;
  auto button = [&](const char* label, const char* hint, bool primary, bool enabled) {
    const float bw = ui::TextButtonWidth(label);
    if (x + bw > right) return false;  // a narrow table: the buttons that fit
    ImGui::SetCursorScreenPos(ImVec2(x, by));
    x += bw + 8;
    return primary ? ui::PrimaryButton(label, bw, hint, enabled) : (ImGui::BeginDisabled(!enabled), [&] {
      const bool hit = ui::TextButton(label, false, bw, hint);
      ImGui::EndDisabled();
      return hit;
    }());
  };
  if (button("Block internet access", unavailable ? unavailable : "The picked plugins run in a sandbox that cannot connect to the internet", true,
             unavailable == nullptr))
    setHostedNetAccess(a, types, host::NetAccess::Blocked);
  if (button("Allow", "The picked plugins may connect to the internet", false, true)) setHostedNetAccess(a, types, host::NetAccess::Allowed);
  if (button("Allow until Gridline closes", "The picked plugins may connect until Gridline closes, then they are blocked again", false,
             unavailable == nullptr))
    setHostedNetAccess(a, types, host::NetAccess::AllowedUntilClose);
  ImGui::SetCursorScreenPos(ImVec2(p.x + width - 8 - closeW, by));
  if (ui::IconButton("##clearpick", ui::Icon::Close, false, closeW, "Clear the selection")) ms.multi.clear();
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(width, kBulkBarH));
}

void pluginTable(App& a, Model& md, host::PluginPrefs& prefs, bool& changed, ImVec2 size) {
  const auto& P = pal();
  const Colors C = colors();
  ManagerState& ms = state();
  const host::GroupSnapshot& s = *md.snap;
  if (md.rows.empty()) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), C.panel, theme::radiusLg());
    const bool searching = ms.search[0] != 0;
    const char* title = searching ? "No plugins match your search"
                        : ms.view == kFavourites ? "No favourites yet"
                        : ms.view == kOffline    ? "No plugin is kept off the internet"
                                                 : "No plugins found";
    const char* body = searching ? "Try another word, or clear the search."
                       : ms.view == kFavourites ? "Click the star of a plugin to keep it at hand."
                       : ms.view == kOffline    ? "Block a plugin's internet access with the globe in its row, or in its details."
                                                : "Click Find plugins, or add the folder your plugins are in.";
    ui::EmptyState(ImGui::GetWindowDrawList(), p, ImVec2(p.x + size.x, p.y + size.y - (searching ? 40 : 0)), title, body);
    if (searching) {
      const float bw = ui::TextButtonWidth("Clear search");
      ImGui::SetCursorScreenPos(ImVec2(std::round(p.x + (size.x - bw) * 0.5f), p.y + size.y * 0.5f + 34));
      if (ui::TextButton("Clear search", false, bw)) ms.search[0] = 0;
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(size);
    return;
  }
  const float rowH = 30;
  ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, theme::vec(C.panel));
  ImGui::PushStyleColor(ImGuiCol_TableBorderLight, theme::vec(theme::withAlpha(C.panelLine, 0.6f)));
  ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(8, 0));
  const ImGuiTableFlags tf = ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable |
                             ImGuiTableFlags_PadOuterX;
  const bool narrow = size.x < 560;
  if (ImGui::BeginTable("##plugins", 7, tf, size)) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("##fav", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_NoResize, 18);
    ImGui::TableSetupColumn(i18n::tr("Name"), ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_DefaultSort, 3.0f);  // K-437: names win the room
    ImGui::TableSetupColumn(i18n::tr("Formats"), ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_NoResize,
                            std::max(formatSlotsWidth(md), textW(a.fontRegular, ImGui::GetFontSize(), i18n::tr("Formats")) + 10));
    ImGui::TableSetupColumn(i18n::tr("Category"), ImGuiTableColumnFlags_WidthFixed,
                            gl::clampSafe(std::max(md.categoryWidth, textW(a.fontRegular, ImGui::GetFontSize(), i18n::tr("Category")) + 14) + 2, 56.0f,
                                       narrow ? 76.0f : 96.0f));
    ImGui::TableSetupColumn(i18n::tr("Vendor"), ImGuiTableColumnFlags_WidthStretch | (narrow ? ImGuiTableColumnFlags_DefaultHide : 0), 1.0f);  // (weights: names 3 to 1)
    // K-437: internet access (click the globe to block or allow every format of the plugin).
    ImGui::TableSetupColumn(i18n::tr("Internet"), ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_NoResize,
                            std::max(30.0f, textW(a.fontRegular, ImGui::GetFontSize(), i18n::tr("Internet")) + 4));
    ImGui::TableSetupColumn("##sb", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_NoResize, 18);
    headersRow(7);
    if (ImGuiTableSortSpecs* sp = ImGui::TableGetSortSpecs(); sp && sp->SpecsCount > 0) {
      const int col = sp->Specs[0].ColumnIndex;
      const bool asc = sp->Specs[0].SortDirection != ImGuiSortDirection_Descending;
      if (sp->SpecsDirty || col != ms.sortColumn || asc != ms.sortAscending) {
        ms.sortColumn = col;
        ms.sortAscending = asc;
        sp->SpecsDirty = false;
      }
    }
    int selIndex = -1;
    for (size_t i = 0; i < md.rows.size(); ++i)
      if (md.rows[i].g && md.rows[i].key == ms.selected) selIndex = static_cast<int>(i);
    ImGuiListClipper clip;
    clip.Begin(static_cast<int>(md.rows.size()), rowH);
    if (ms.scrollToSelection && selIndex >= 0) clip.IncludeItemByIndex(selIndex);
    while (clip.Step())
      for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
        Row& row = md.rows[static_cast<size_t>(r)];
        ImGui::TableNextRow(ImGuiTableRowFlags_None, rowH);
        ImGui::PushID(row.key.c_str());
        ImGui::TableSetColumnIndex(0);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (!row.g) {  // Gridline Suite group header
          ImVec2 p0 = ImGui::GetCursorScreenPos();
          if (ImGui::Selectable("##suitehdr", false, ImGuiSelectableFlags_SpanAllColumns, ImVec2(0, rowH))) ms.suiteOpen = !ms.suiteOpen;
          const bool hov = ImGui::IsItemHovered();
          ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, hov ? theme::mix(C.panel, P.text, 0.05f) : C.panel);
          if (hov) ui::Tooltip("Gridline's own plugins as VST3 / CLAP / AU builds for other applications. Gridline uses the built-in versions, so the browser does not list these.");
          ui::drawIcon(dl, ms.suiteOpen ? ui::Icon::ChevronDown : ui::Icon::Chevron, ImVec2(p0.x + 8, p0.y + rowH * 0.5f), 10, P.textDim);
          ImGui::TableSetColumnIndex(1);
          const ImVec2 p1 = ImGui::GetCursorScreenPos();
          const std::string t = fmtCount(i18n::N_("Gridline Suite builds (%d)"), md.suiteCount);
          text(dl, a.fontBold, theme::kFontCaption, ImVec2(p1.x, p1.y + (rowH - theme::kFontCaption) * 0.5f - 1), P.textDim, t.c_str());
          ImGui::TableSetColumnIndex(3);
          const ImVec2 p3 = ImGui::GetCursorScreenPos();
          text(dl, a.fontRegular, theme::kFontLabel, ImVec2(p3.x, p3.y + (rowH - theme::kFontLabel) * 0.5f - 1), P.textFaint, i18n::tr("Built in"),
               ImGui::GetContentRegionAvail().x);
          if (ImGui::TableSetColumnIndex(4)) {
            const ImVec2 p4 = ImGui::GetCursorScreenPos();
            text(dl, a.fontRegular, theme::kFontLabel, ImVec2(p4.x, p4.y + (rowH - theme::kFontLabel) * 0.5f - 1), P.textFaint,
                 i18n::tr("Not listed in the browser"), ImGui::GetContentRegionAvail().x);
          }
          ImGui::PopID();
          continue;
        }
        const host::PluginGroup& g = *row.g;
        const bool sel = row.key == ms.selected || ms.multi.count(row.key) > 0;
        const ImVec2 c0 = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable("##row", sel, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2(0, rowH))) {
          pickRow(md, row.key);
        }
        const bool hov = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem);
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) addToProject(a, s.items[g.preferred].type, g.instrument);
        if (ImGui::BeginDragDropSource()) {
          const std::string& type = s.items[g.preferred].type;
          ImGui::SetDragDropPayload("GL_PLUGIN", type.data(), type.size());
          ui::DragPreview(g.instrument ? ui::Icon::Plug : ui::Icon::Mixer, g.name.c_str());
          ImGui::EndDragDropSource();
        }
        if (sel) {
          ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, C.rowSel);
          dl->AddRectFilled(ImVec2(c0.x - 8, c0.y + 5), ImVec2(c0.x - 6, c0.y + rowH - 5), C.selBar, 1.0f);
        } else if (hov) {
          ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, C.rowHover);
        }
        if (sel && ms.scrollToSelection) {
          ImGui::SetScrollHereY(0.5f);
          ms.scrollToSelection = false;
        }
        const bool dim = g.ownSuite;
        // star (Suite builds are not offered as favourites: Gridline uses the built-in plugins)
        if (!g.ownSuite) {
          ImGui::SetCursorScreenPos(ImVec2(c0.x - 2, c0.y + (rowH - 20) * 0.5f));
          if (ImGui::InvisibleButton("##fav", ImVec2(22, 20))) {
            setFavourite(s, g, prefs, !row.fav);
            row.fav = !row.fav;
            changed = true;
          }
          const bool starHov = ImGui::IsItemHovered();
          if (starHov) ui::Tooltip(row.fav ? "Favourite: listed first in the browser (click to remove)" : "Add to favourites");
          const ImVec2 sc(c0.x + 8, c0.y + rowH * 0.5f);
          if (row.fav) ui::drawIcon(dl, ui::Icon::StarFilled, sc, 13, theme::lit(P.hot));
          else if (hov || starHov || sel) ui::drawIcon(dl, ui::Icon::Star, sc, 13, starHov ? P.text : P.textFaint);
        }
        // name with the category glyph
        ImGui::TableSetColumnIndex(1);
        const ImVec2 n0 = ImGui::GetCursorScreenPos();
        const float nw = ImGui::GetContentRegionAvail().x;
        const ImU32 role = theme::litRole(browserui::categoryRole(row.category, static_cast<int>(g.instrument ? PluginKind::Generator : PluginKind::Effect)));
        browserui::drawCategoryGlyph(dl, row.category, static_cast<int>(g.instrument ? PluginKind::Generator : PluginKind::Effect),
                                     ImVec2(n0.x + 8, n0.y + rowH * 0.5f), 14, dim ? P.textFaint : role);
        text(dl, a.fontRegular, ImGui::GetFontSize(), ImVec2(n0.x + 22, n0.y + (rowH - ImGui::GetFontSize()) * 0.5f - 1), dim ? P.textDim : P.text,
             g.name.c_str(), nw - 24);
        // formats
        ImGui::TableSetColumnIndex(2);
        formatSlots(a, dl, ImGui::GetCursorScreenPos(), rowH, s, g, dim);
        // category
        ImGui::TableSetColumnIndex(3);
        {
          const ImVec2 p = ImGui::GetCursorScreenPos();
          const bool generic = host::isGenericCategory(row.category);
          text(dl, a.fontRegular, theme::kFontCaption, ImVec2(p.x, p.y + (rowH - theme::kFontCaption) * 0.5f - 1), generic || dim ? P.textFaint : P.textDim,
               i18n::tr(row.category.c_str()), ImGui::GetContentRegionAvail().x);
        }
        // vendor
        if (ImGui::TableSetColumnIndex(4)) {
          const ImVec2 p = ImGui::GetCursorScreenPos();
          text(dl, a.fontRegular, theme::kFontCaption, ImVec2(p.x, p.y + (rowH - theme::kFontCaption) * 0.5f - 1), dim ? P.textFaint : P.textDim,
               g.vendor.empty() ? i18n::tr("Unknown vendor") : g.vendor.c_str(), ImGui::GetContentRegionAvail().x);
        }
        // K-437: internet access
        ImGui::TableSetColumnIndex(5);
        if (!g.ownSuite) netCell(a, s, g, row, rowH, hov || sel);
        // sandbox state (switched in the details)
        ImGui::TableSetColumnIndex(6);
        if (row.sandbox) {
          const ImVec2 p = ImGui::GetCursorScreenPos();
          ImGui::Dummy(ImVec2(16, rowH));
          ui::drawIcon(dl, ui::Icon::Lock, ImVec2(p.x + 7, p.y + rowH * 0.5f), 12, row.sandbox == 2 ? theme::lit(P.led) : P.textDim);
          if (ImGui::IsItemHovered())
            ui::Tooltip(row.sandbox == 2 && row.netAny ? "Runs in a sandbox: needed while its internet access is blocked"
                        : row.sandbox == 2             ? "Runs in a sandbox: its own process, so a crash cannot close Gridline"
                                                       : "Some formats of this plugin run in a sandbox");
        }
        ImGui::PopID();
      }
    if (selIndex < 0) ms.scrollToSelection = false;
    ImGui::EndTable();
  }
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(5);
}

// A failed row's key ("<format>\n<entry>", "\n<plugin>" for one plugin of an entry, K-180) and the
// name it shows (the plugin, or the entry's file name).
std::string failKey(const host::CacheEntry& e) { return e.format + "\n" + e.entry + (e.plugin.empty() ? "" : "\n" + e.plugin); }
std::string failName(const host::CacheEntry& e) {
  if (!e.plugin.empty()) return e.plugin;
  return e.format == "au" ? e.entry : fs::path(e.entry).stem().string();
}

// Failed plugins whose file name looks like this plugin (another format of it).
std::vector<const host::CacheEntry*> failedFor(const Model& md, const host::PluginGroup& g) {
  std::vector<const host::CacheEntry*> out;
  const std::string key = host::groupNameKey(g.name);
  for (const auto& e : md.failed)
    if (host::groupNameKey(e.plugin.empty() ? fs::path(e.entry).stem().string() : e.plugin) == key) out.push_back(&e);
  return out;
}

void detailRow(App& a, const char* label, const std::string& value, float w) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float lw = std::min(96.0f, w * 0.38f);
  text(dl, a.fontRegular, theme::kFontCaption, p, P.textFaint, i18n::tr(label), lw - 6);
  text(dl, a.fontRegular, theme::kFontCaption, ImVec2(p.x + lw, p.y), P.text, value.c_str(), w - lw);
  ImGui::Dummy(ImVec2(w, theme::kFontCaption + 6));
}

void detailsPanel(App& a, const Model& md, host::PluginPrefs& prefs, bool& changed) {
  const auto& P = pal();
  const Colors C = colors();
  ManagerState& ms = state();
  const host::GroupSnapshot& s = *md.snap;
  const auto found = md.byKey.find(ms.selected);  // K-73: not a key worked out per plugin every frame
  const host::PluginGroup* g = found == md.byKey.end() ? nullptr : found->second;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float w = ImGui::GetContentRegionAvail().x;
  if (!g) {
    const ImVec2 p = ImGui::GetCursorScreenPos(), sz = ImGui::GetContentRegionAvail();
    ui::EmptyState(dl, p, ImVec2(p.x + sz.x, p.y + sz.y), "No plugin selected", "Select a plugin to see its details.");
    return;
  }
  const host::HostedClass& c = *s.classes[g->preferred];
  const int kind = static_cast<int>(g->instrument ? PluginKind::Generator : PluginKind::Effect);
  const std::string cat = shownCategory(s, *g, prefs);
  // ---- header: glyph tile, name, vendor + version
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImU32 role = theme::litRole(browserui::categoryRole(cat, kind));
    dl->AddRectFilled(p, ImVec2(p.x + 40, p.y + 40), theme::withAlpha(role, 0.14f), theme::radiusLg() + 2);
    dl->AddRect(p, ImVec2(p.x + 40, p.y + 40), theme::withAlpha(role, 0.35f), theme::radiusLg() + 2);
    browserui::drawCategoryGlyph(dl, cat, kind, ImVec2(p.x + 20, p.y + 20), 22, role);
    text(dl, a.fontBold, theme::kFontTitle, ImVec2(p.x + 52, p.y + 1), P.text, g->name.c_str(), w - 52);
    std::string sub = g->vendor.empty() ? std::string(i18n::tr("Unknown vendor")) : g->vendor;
    if (!c.version.empty()) sub += "  \xC2\xB7  " + c.version;
    text(dl, a.fontRegular, theme::kFontCaption, ImVec2(p.x + 52, p.y + 22), P.textDim, sub.c_str(), w - 52);
    ImGui::Dummy(ImVec2(w, 44));
  }
  // ---- tags: kind, category, Suite
  {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float x = p.x;
    auto tag = [&](const char* t, bool lit) {
      const float tw = textW(a.fontRegular, theme::kFontLabel, t) + 14;
      if (x + tw > p.x + w) return;
      dl->AddRectFilled(ImVec2(x, p.y), ImVec2(x + tw, p.y + 18), lit ? theme::withAlpha(P.hot, 0.14f) : theme::withAlpha(P.text, 0.06f), 9);
      text(dl, a.fontRegular, theme::kFontLabel, ImVec2(x + 7, p.y + 3), lit ? theme::lit(P.hot) : P.textDim, t);
      x += tw + 4;
    };
    tag(g->instrument ? i18n::tr("Instrument") : i18n::tr("Effect"), false);
    if (!host::isGenericCategory(cat)) tag(i18n::tr(cat.c_str()), false);
    if (g->ownSuite) tag(i18n::tr("Gridline Suite"), true);
    ImGui::Dummy(ImVec2(w, 22));
  }
  // ---- actions (none for a Suite build: Gridline uses the built-in plugin)
  if (!g->ownSuite) {
    const bool fav = groupFav(s, *g, prefs);
    ImGui::Dummy(ImVec2(0, 2));
    const float bw = std::floor((w - 6) * 0.5f);
    if (ui::TextButton(fav ? "Favourite" : "Add to favourites", fav, bw, "Favourites are listed first in the browser")) {
      setFavourite(s, *g, prefs, !fav);
      changed = true;
    }
    ImGui::SameLine(0, 6);
    if (ui::TextButton("Add to project", false, bw, "Instruments: a new channel. Effects: the next free slot of the selected mixer track (double-click a row does the same)"))
      addToProject(a, s.items[g->preferred].type, g->instrument);
  }
  if (g->ownSuite) {
    ImGui::Dummy(ImVec2(0, 4));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    ImGui::PushFont(a.fontRegular, theme::kFontCaption);
    ImGui::TextColored(theme::vec(P.textDim), "%s",
                       i18n::tr("A Gridline Suite build of a plugin that is built into Gridline, made for other applications. Use the built-in version in Gridline; the browser does not list these builds."));
    ImGui::PopFont();
    ImGui::PopTextWrapPos();
  }
  // ---- formats: preferred pick, versions, paths
  const bool pickable = g->members.size() > 1 && !g->ownSuite;
  caption(a, i18n::N_("FORMATS"), pickable ? i18n::tr("browser lists") : nullptr);
  const host::ScanStatus ss = host::scanStatus();
  for (size_t m : g->members) {
    const host::HostedClass& mc = *s.classes[m];
    const bool pref = m == g->preferred;
    ImGui::PushID(mc.type.c_str());
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float rh = 38;
    ImGui::SetNextItemAllowOverlap();
    const bool click = ImGui::InvisibleButton("##fmt", ImVec2(w, rh));
    const bool hov = ImGui::IsItemHovered();
    ui::FocusRing();
    if (click && !pref && pickable) {
      setPreferred(s, *g, prefs, m);
      changed = true;
    }
    if (hov) {
      std::string tip = mc.bundle;
      if (pickable) tip += "\n" + std::string(pref ? i18n::tr("The browser lists this format") : i18n::tr("Click: list this format in the browser"));
      ImGui::SetTooltip("%s", tip.c_str());
    }
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + rh - 4), pref && pickable ? theme::withAlpha(P.hot, 0.07f) : hov ? C.rowHover : theme::withAlpha(C.field, 0.5f),
                      theme::radiusLg());
    if (pref && pickable) dl->AddRect(p, ImVec2(p.x + w, p.y + rh - 4), theme::withAlpha(P.hot, 0.35f), theme::radiusLg());
    // radio
    const ImVec2 rc(p.x + 12, p.y + (rh - 4) * 0.5f);
    if (pickable) {
      dl->AddCircle(rc, 5.5f, pref ? theme::lit(P.hot) : P.textFaint, 0, 1.3f);
      if (pref) dl->AddCircleFilled(rc, 3.0f, theme::lit(P.hot));
    }
    const float bx = p.x + (pickable ? 24 : 8);
    const float bw = badge(dl, a.fontMono, ImVec2(bx, p.y + 4), 16, formatLabel(mc.format), pref && pickable, false, 38);
    std::string ver = mc.version.empty() ? std::string() : "v" + mc.version;
    text(dl, a.fontMono, 10.5f, ImVec2(bx + bw + 8, p.y + 6), P.textDim, ver.c_str());
    const std::string path = mc.format == "au" ? std::string("Audio Unit  ") + mc.bundle : tildePath(mc.bundle);
    const std::string shown = fitMiddle(a.fontMono, 10.0f, path, w - (bx - p.x) - 8);
    text(dl, a.fontMono, 10.0f, ImVec2(bx, p.y + 21), P.textFaint, shown.c_str());
    ImGui::PopID();
  }
  if (pickable) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    ImGui::PushFont(a.fontRegular, theme::kFontLabel);
    ImGui::TextColored(theme::vec(P.textFaint), "%s",
                       g->userPicked ? i18n::tr("Picked for this plugin. Projects keep the format they were made with.")
                                     : i18n::tr("From the preferred format setting. Click a format to pick it for this plugin."));
    ImGui::PopFont();
    ImGui::PopTextWrapPos();
    if (g->userPicked) {
      if (ui::TextButton("Use the preferred format", false, 0, "Forget the pick: the preferred format setting decides")) {
        for (size_t m : g->members) prefs.preferTypes.erase(s.items[m].type);
        changed = true;
      }
    }
  }
  // ---- scan status of every format
  const auto fails = failedFor(md, *g);
  caption(a, i18n::N_("SCAN"));
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool bad = !fails.empty();
    ui::drawIcon(dl, bad ? ui::Icon::Info : ui::Icon::Check, ImVec2(p.x + 6, p.y + 8), 12, bad ? P.danger : theme::lit(P.led));
    const std::string t = bad ? i18n::plural(static_cast<long>(fails.size()), "Scanned; %d other format failed", "Scanned; %d other formats failed")
                              : std::string(i18n::tr("Scanned without problems"));
    text(dl, a.fontRegular, theme::kFontCaption, ImVec2(p.x + 18, p.y + 1), bad ? P.danger : P.textDim, t.c_str(), w - 18);
    ImGui::Dummy(ImVec2(w, 18));
    for (const host::CacheEntry* e : fails) {
      const ImVec2 q = ImGui::GetCursorScreenPos();
      badge(dl, a.fontMono, ImVec2(q.x, q.y + 1), 16, formatLabel(e->format), false, false, 38);
      text(dl, a.fontRegular, theme::kFontLabel, ImVec2(q.x + 44, q.y + 2), P.danger, e->error.c_str(), w - 44);
      ImGui::Dummy(ImVec2(w, 20));
    }
  }
  ImGui::BeginDisabled(ss.running);
  if (ui::TextButton(g->members.size() > 1 ? "Rescan this plugin" : "Rescan", false, 0, "Scans every format of this plugin again")) {
    std::vector<std::pair<std::string, std::string>> todo;
    for (size_t m : g->members) todo.push_back({s.classes[m]->format, s.classes[m]->bundle});
    for (const host::CacheEntry* e : fails) todo.push_back({e->format, e->entry});
    host::rescanEntries(host::selfExecutablePath(), todo);
  }
  ImGui::EndDisabled();
  // ---- sandbox
  caption(a, i18n::N_("SAFETY"));
  {
    const int sb = groupSandbox(s, *g, prefs);
    bool on = sb == 2;
    bool netForced = true;  // K-437: every format kept off the internet: the sandbox is needed
    for (size_t m : g->members) netForced = netForced && host::blocksNetwork(s.items[m].type);
    ImGui::BeginDisabled(netForced);
    if (ImGui::Checkbox(i18n::tr("Run in a sandbox"), &on)) setSandbox(a, s, *g, on || sb == 1);
    ImGui::EndDisabled();
    if (netForced) {
      ImGui::SameLine();
      ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("(needed while its internet access is blocked)"));
    } else if (sb == 1) {
      ImGui::SameLine();
      ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("(some formats)"));
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    ImGui::PushFont(a.fontRegular, theme::kFontLabel);
    ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("Runs the plugin in its own process: if it crashes, it goes silent instead of closing Gridline. Uses a little more CPU."));
    ImGui::PopFont();
    ImGui::PopTextWrapPos();
    safetyHistory(a, s, *g, prefs, w);
  }
  // ---- K-437: internet access (every format of the plugin)
  if (!g->ownSuite) {
    caption(a, i18n::N_("INTERNET ACCESS"));
    const std::vector<std::string> types = groupTypes(s, *g);
    hostedui::internetAccess(a, types, g->name, hostedNetworkGuard(a, types), w);
  }
  // ---- category override
  caption(a, i18n::N_("CATEGORY"));
  {
    const std::string key = groupKey(*g);
    if (ms.categoryFor != key) {
      ms.categoryFor = key;
      std::string own;
      for (size_t m : g->members)
        if (auto it = prefs.categories.find(s.items[m].type); it != prefs.categories.end() && own.empty()) own = it->second;
      std::snprintf(ms.category, sizeof ms.category, "%s", own.c_str());
    }
    ImGui::SetNextItemWidth(w);
    const std::string hint = std::string(i18n::tr(g->category.c_str())) + "  " + i18n::tr("(type to change)");
    if (ImGui::InputTextWithHint("##cat", hint.c_str(), ms.category, sizeof ms.category)) {
      for (size_t m : g->members) {
        if (ms.category[0]) prefs.categories[s.items[m].type] = ms.category;
        else prefs.categories.erase(s.items[m].type);
      }
      changed = true;
    }
  }
  // ---- what the plugin offers
  caption(a, i18n::N_("DETAILS"));
  detailRow(a, i18n::N_("Parameters"), std::to_string(c.params.size()), w);
  if (!c.programs.empty()) detailRow(a, i18n::N_("Presets"), std::to_string(c.programs.size()), w);
  detailRow(a, i18n::N_("Outputs"), c.auxOutputs.empty() ? std::string(i18n::tr("Stereo")) : std::to_string(c.auxOutputs.size() + 1), w);
  if (c.sidechain) detailRow(a, i18n::N_("Sidechain"), i18n::tr("Yes"), w);
  if (c.eventInput || c.eventOutput)
    detailRow(a, i18n::N_("MIDI"), c.eventInput && c.eventOutput ? i18n::tr("In and out") : c.eventInput ? i18n::tr("In") : i18n::tr("Out"), w);
  detailRow(a, i18n::N_("Plugin id"), c.type, w);
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", c.type.c_str());
}

void failedDetails(App& a, const Model& md) {
  const auto& P = pal();
  ManagerState& ms = state();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float w = ImGui::GetContentRegionAvail().x;
  const host::CacheEntry* e = nullptr;
  for (const auto& f : md.failed)
    if (failKey(f) == ms.selectedFail) e = &f;
  if (!e) {
    const ImVec2 p = ImGui::GetCursorScreenPos(), sz = ImGui::GetContentRegionAvail();
    ui::EmptyState(dl, p, ImVec2(p.x + sz.x, p.y + sz.y), "Failed plugins", "Nothing failed to scan.");
    return;
  }
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const std::string name = failName(*e);
  text(dl, a.fontBold, theme::kFontTitle, p, P.text, name.c_str(), w);
  ImGui::Dummy(ImVec2(w, 22));
  const ImVec2 q = ImGui::GetCursorScreenPos();
  badge(dl, a.fontMono, q, 16, formatLabel(e->format), false, false, 38);
  ImGui::Dummy(ImVec2(w, 22));
  caption(a, i18n::N_("REASON"));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
  ImGui::TextColored(theme::vec(P.danger), "%s", e->error.empty() ? i18n::tr("Unknown error") : e->error.c_str());
  ImGui::PopTextWrapPos();
  caption(a, i18n::N_("LOCATION"));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
  ImGui::PushFont(a.fontMono, 10.5f);
  ImGui::TextColored(theme::vec(P.textDim), "%s", tildePath(e->entry).c_str());
  ImGui::PopFont();
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(0, theme::kS2));
  ImGui::BeginDisabled(host::scanStatus().running);
  if (ui::TextButton("Retry", false, 0, "Scan this plugin again")) host::rescanEntry(host::selfExecutablePath(), e->format, e->entry);
  ImGui::EndDisabled();
  ImGui::Dummy(ImVec2(0, theme::kS1));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
  ImGui::PushFont(a.fontRegular, theme::kFontLabel);
  ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("Every scan runs in its own process, so a plugin that crashes here cannot take Gridline down."));
  ImGui::PopFont();
  ImGui::PopTextWrapPos();
  // K-267: the scan log, written for every failed scan whatever the debug log setting.
  const std::string logFile = host::scanLogFile();
  if (logFile.empty()) return;
  caption(a, i18n::N_("SCAN LOG"));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
  ImGui::PushFont(a.fontRegular, theme::kFontLabel);
  ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("What Gridline saw during each failed scan is written to this file. Attach it to a bug report."));
  ImGui::PopFont();
  ImGui::PushFont(a.fontMono, 10.5f);
  ImGui::TextColored(theme::vec(P.textDim), "%s", logFile.c_str());
  ImGui::PopFont();
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(0, theme::kS1));
  if (ui::TextButton("Copy path", false, 0, "Copy the location of the scan log")) ImGui::SetClipboardText(logFile.c_str());
  ImGui::SameLine();
  if (ui::TextButton("Open folder", false, 0, "Open the folder that holds the scan log")) {
    std::string url = "file://";
    for (unsigned char ch : std::filesystem::u8path(logFile).parent_path().generic_u8string()) {
      if (std::isalnum(ch) || ch == '/' || ch == '-' || ch == '_' || ch == '.' || ch == '~' || ch == ':') {
        url += static_cast<char>(ch);
      } else {
        char b[4];
        std::snprintf(b, sizeof b, "%%%02X", ch);
        url += b;
      }
    }
#if defined(_WIN32)
    url.insert(7, "/");  // file:///C:/path/...
#endif
    collabui::openUrl(url);
  }
}

void failedTable(App& a, Model& md, ImVec2 size) {
  const auto& P = pal();
  const Colors C = colors();
  ManagerState& ms = state();
  const std::string q = lower(ms.search);
  std::vector<const host::CacheEntry*> rows;
  for (const auto& e : md.failed)
    if (q.empty() || lower(e.entry).find(q) != std::string::npos || lower(e.error).find(q) != std::string::npos ||
        lower(e.plugin).find(q) != std::string::npos)
      rows.push_back(&e);
  if (rows.empty()) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), C.panel, theme::radiusLg());
    ui::EmptyState(ImGui::GetWindowDrawList(), p, ImVec2(p.x + size.x, p.y + size.y), md.failed.empty() ? "No failed plugins" : "No failed plugins match",
                   md.failed.empty() ? "Every plugin scanned cleanly." : "Try another word, or clear the search.");
    ImGui::Dummy(size);
    return;
  }
  const bool busy = host::scanStatus().running;
  const float rowH = 42;
  ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, theme::vec(C.panel));
  ImGui::PushStyleColor(ImGuiCol_TableBorderLight, theme::vec(theme::withAlpha(C.panelLine, 0.6f)));
  ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(8, 0));
  if (ImGui::BeginTable("##failed", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX, size)) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn(i18n::tr("Format"), ImGuiTableColumnFlags_WidthFixed, 44);
    ImGui::TableSetupColumn(i18n::tr("Plugin and reason"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("##retry", ImGuiTableColumnFlags_WidthFixed, ui::TextButtonWidth("Retry"));
    headersRow(3);
    for (const host::CacheEntry* e : rows) {
      const std::string id = failKey(*e);
      ImGui::TableNextRow(ImGuiTableRowFlags_None, rowH);
      ImGui::PushID(id.c_str());
      ImGui::TableSetColumnIndex(0);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 c0 = ImGui::GetCursorScreenPos();
      const bool sel = ms.selectedFail == id;
      if (ImGui::Selectable("##row", sel, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2(0, rowH))) ms.selectedFail = id;
      const bool hov = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem);
      if (sel) {
        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, C.rowSel);
        dl->AddRectFilled(ImVec2(c0.x - 8, c0.y + 6), ImVec2(c0.x - 6, c0.y + rowH - 6), C.selBar, 1.0f);
      } else if (hov) {
        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, C.rowHover);
      }
      if (sel && ms.scrollToSelection) {
        ImGui::SetScrollHereY(0.5f);
        ms.scrollToSelection = false;
      }
      badge(dl, a.fontMono, ImVec2(c0.x, c0.y + (rowH - 16) * 0.5f), 16, formatLabel(e->format), false, false, 40);
      ImGui::TableSetColumnIndex(1);
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float w = ImGui::GetContentRegionAvail().x;
      const std::string name = failName(*e);
      text(dl, a.fontRegular, ImGui::GetFontSize(), ImVec2(p.x, p.y + 5), P.text, name.c_str(), w);
      text(dl, a.fontRegular, theme::kFontLabel, ImVec2(p.x, p.y + 23), P.danger, e->error.empty() ? i18n::tr("Unknown error") : e->error.c_str(), w);
      ImGui::TableSetColumnIndex(2);
      const ImVec2 bp = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(bp.x, bp.y + (rowH - ImGui::GetFrameHeight()) * 0.5f));
      ImGui::BeginDisabled(busy);
      if (ui::TextButton("Retry", false, 0, "Scan this plugin again")) host::rescanEntry(host::selfExecutablePath(), e->format, e->entry);
      ImGui::EndDisabled();
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(5);
}

// Up / Down / Page / Home / End move the selection when no text field has the keyboard.
void keyboard(Model& md) {
  ManagerState& ms = state();
  if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return;
  const ImGuiIO& io = ImGui::GetIO();
  if ((io.KeyCtrl || io.KeySuper) && ImGui::IsKeyPressed(ImGuiKey_F, false)) ms.focusSearch = true;
  if (io.WantTextInput) return;
  if (ms.search[0] && ::gl::keys::escapePressed(false)) ms.search[0] = 0;  // K-297: an empty search leaves Esc to close the window
  // K-73: the keys are listed only when a key moves the selection (thousands of rows).
  if (!ImGui::IsKeyPressed(ImGuiKey_DownArrow) && !ImGui::IsKeyPressed(ImGuiKey_UpArrow) && !ImGui::IsKeyPressed(ImGuiKey_PageDown) &&
      !ImGui::IsKeyPressed(ImGuiKey_PageUp) && !ImGui::IsKeyPressed(ImGuiKey_Home, false) && !ImGui::IsKeyPressed(ImGuiKey_End, false))
    return;
  // Selectable keys of the current view, in row order.
  std::vector<std::string> keys;
  if (ms.view == kFailed) {
    for (const auto& e : md.failed) keys.push_back(failKey(e));
  } else {
    for (const Row& r : md.rows)
      if (r.g) keys.push_back(r.key);
  }
  if (keys.empty()) return;
  std::string& selected = ms.view == kFailed ? ms.selectedFail : ms.selected;
  int cur = -1;
  for (size_t k = 0; k < keys.size(); ++k)
    if (keys[k] == selected) cur = static_cast<int>(k);
  int next = cur;
  const int n = static_cast<int>(keys.size());
  if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) next = cur < 0 ? 0 : std::min(n - 1, cur + 1);
  if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) next = cur < 0 ? 0 : std::max(0, cur - 1);
  if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) next = std::min(n - 1, std::max(0, cur) + 12);
  if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) next = std::max(0, cur - 12);
  if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) next = 0;
  if (ImGui::IsKeyPressed(ImGuiKey_End, false)) next = n - 1;
  if (next != cur && next >= 0) {
    selected = keys[static_cast<size_t>(next)];
    ms.scrollToSelection = true;
  }
}

}  // namespace

void drawPluginManager(App& a) {
  if (!a.showPluginManager) return;
  ManagerState& ms = state();
  const Colors C = colors();
  ui::PlaceNextDialog(ImVec2(1120, 680), ImGuiCond_Appearing, ImVec2(720, 420));  // J-54: fits short / scaled screens
  if (!ImGui::Begin(ui::windowTitle("Plugin manager").c_str(), &a.showPluginManager, layoutui::dockFlags("Plugin manager", ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse))) {
    ImGui::End();
    return;
  }
  ui::KeepWindowInViewport();
  host::PluginPrefs prefs = host::pluginPrefs();
  bool changed = false;
  const std::string q = lower(ms.search);
  Model& md = currentModel(prefs, q);
  // Keep a selection: the first row when nothing (or something no longer shown) is selected.
  if (ms.view != kFailed) {
    bool shown = false;
    for (const Row& r : md.rows) shown = shown || (r.g && r.key == ms.selected);
    if (!shown) ms.selected = !md.rows.empty() && md.rows.front().g ? md.rows.front().key : std::string();
  } else {
    bool shown = false;
    for (const auto& e : md.failed) shown = shown || failKey(e) == ms.selectedFail;
    if (!shown && !md.failed.empty()) ms.selectedFail = failKey(md.failed.front());
  }
  keyboard(md);

  const float winW = ImGui::GetContentRegionAvail().x;
  const float leftW = winW < 900 ? 228.0f : 256.0f;

  // ---- left: scan, formats, folders (a recessed panel) ----
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(C.panel));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, theme::radiusLg() + 2);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 10));
  ImGui::BeginChild("##left", ImVec2(leftW, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
  leftColumn(a, md, prefs, changed);
  ImGui::EndChild();
  ImGui::SameLine(0, 12);

  // ---- right: tabs + search, table, details ----
  ImGui::BeginChild("##right", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  const float rightW = ImGui::GetContentRegionAvail().x;
  const bool side = rightW >= 760;  // details beside the table; below it in a narrow window
  const float searchW = std::clamp(rightW * 0.3f, 150.0f, 280.0f);
  viewTabs(a, md, rightW - searchW - 10);
  ImGui::SameLine(0, 0);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(10.0f, ImGui::GetContentRegionAvail().x - searchW));
  searchBox(a, searchW);
  ImGui::Dummy(ImVec2(0, 2));
  const float availH = ImGui::GetContentRegionAvail().y;
  const float detW = side ? std::clamp(rightW * 0.32f, 270.0f, 330.0f) : rightW;
  const float detH = side ? availH : std::min(240.0f, std::max(150.0f, availH * 0.42f));
  const ImVec2 tableSize(side ? rightW - detW - 10 : rightW, side ? availH : std::max(120.0f, availH - detH - 8));
  // K-437: the bulk bar under the table while several plugins are picked.
  if (static bool devPick = [] {  // dev check (screenshots): GRIDLINE_DEV_PLUGIN_PICK=all picks every row once
        const char* e = std::getenv("GRIDLINE_DEV_PLUGIN_PICK");
        return e && std::string(e) == "all";
      }();
      devPick) {
    for (const Row& r : md.rows)
      if (r.g && !r.g->ownSuite) ms.multi.insert(r.key);
    devPick = false;
  }
  if (static std::string devSelect = [] {  // dev check (screenshots, K-473): GRIDLINE_DEV_PLUGIN_SELECT=<type> selects its row once
        const char* e = std::getenv("GRIDLINE_DEV_PLUGIN_SELECT");
        return e ? std::string(e) : std::string();
      }();
      !devSelect.empty() && md.snap) {
    for (const Row& r : md.rows)
      if (r.g)
        for (size_t m : r.g->members)
          if (md.snap->items[m].type == devSelect) ms.selected = r.key, devSelect.clear();
  }
  const bool bulk = ms.view != kFailed && pickedGroups(md).size() >= 2;
  ImGui::BeginGroup();
  if (ms.view == kFailed) failedTable(a, md, tableSize);
  else pluginTable(a, md, prefs, changed, bulk ? ImVec2(tableSize.x, tableSize.y - kBulkBarH - 8) : tableSize);
  if (bulk) {
    ImGui::Dummy(ImVec2(0, 2));
    bulkBar(a, md, tableSize.x);
  }
  ImGui::EndGroup();
  if (side) ImGui::SameLine(0, 10);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(C.panel));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, theme::radiusLg() + 2);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 12));
  ImGui::BeginChild("##detail", ImVec2(detW, detH), ImGuiChildFlags_AlwaysUseWindowPadding);
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
  if (ms.view == kFailed) failedDetails(a, md);
  else detailsPanel(a, md, prefs, changed);
  ImGui::EndChild();
  ImGui::EndChild();
  if (changed) {
    // Sandbox switches were saved by setHostedSandbox, internet access by setHostedNetAccess: keep them.
    host::PluginPrefs now = host::pluginPrefs();
    prefs.sandbox = now.sandbox;
    prefs.netBlock = now.netBlock;
    prefs.netBlockNew = now.netBlockNew;
    // K-13: a removed folder's plugins leave the list at once (a scan of what changed).
    const bool folders = prefs.extraFolders.size() < now.extraFolders.size() || prefs.formatFolders != now.formatFolders;
    host::setPluginPrefs(prefs);
    if (folders) host::requestScan(host::selfExecutablePath());
  }
  ImGui::End();
}

}  // namespace gl
