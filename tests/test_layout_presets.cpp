// Gridline - K-79 window layout presets: the per-user setting and its round
// trip, one layout file per preset with Studio unchanged, the menu bar styles
// reaching every studio menu, the shortcut sets without clashes, short or
// foreign settings normalised, and the preset geometry at every window size.
// K-122: a preset never changes the theme or any colour setting, and an older
// settings file that still links the palette loads with the user's own look.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include "Check.h"
#include "core/Keymap.h"
#include "core/LayoutPreset.h"
#include "core/MenuStyle.h"
#include "core/Json.h"
#include "core/Settings.h"

using namespace gl;
namespace fs = std::filesystem;
using layout::Preset;

namespace {

const Preset kAll[] = {Preset::Studio, Preset::Tracker};  // (K-534: Clips and Smooth went)

std::string tempDir(const char* name) {
  const fs::path d = fs::temp_directory_path() / name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d, ec);
  return d.string();
}

void testSettingRoundTrip() {
  Settings st;
  expect(layout::current(st) == Preset::Studio, "default: the studio layout");
  expect(layout::keyProfile(st) == Preset::Studio && layout::menuStyle(st) == Preset::Studio, "default: studio shortcuts and menus");
  layout::Linked all;
  layout::choose(st, Preset::Tracker, all);
  expect(layout::current(st) == Preset::Tracker && layout::keyProfile(st) == Preset::Tracker && layout::menuStyle(st) == Preset::Tracker,
         "choosing a preset with every tick switches the shortcuts and menus too");
  expect(st.getString("theme.controls") == "slate", "the control style stays the user's in the tracker layout");
  const std::string dir = tempDir("gridline_k79_settings");
  const std::string path = (fs::path(dir) / "settings.json").string();
  expect(st.save(path), "settings saved");
  Settings back;
  expect(back.load(path), "settings loaded");
  expect(layout::current(back) == Preset::Tracker && back.getString("ui.layout") == "tracker", "the preset is kept across a restart");
  expect(layout::keyProfile(back) == Preset::Tracker && layout::menuStyle(back) == Preset::Tracker, "the linked items are kept too");
  // Opting out: only the window layout changes.
  layout::Linked none;
  none.keys = none.menus = false;
  layout::choose(back, Preset::Studio, none);
  expect(layout::current(back) == Preset::Studio && layout::keyProfile(back) == Preset::Tracker && layout::menuStyle(back) == Preset::Tracker,
         "with the ticks cleared only the layout changes");
  expect(!layout::linkedFromSettings(back).keys && !layout::linkedFromSettings(back).menus, "the cleared ticks are remembered");
  layout::choose(back, Preset::Studio, all);
  expect(layout::current(back) == Preset::Studio && layout::keyProfile(back) == Preset::Studio, "back to studio");
}

void testLayoutFiles() {
  expect(layout::iniFileName(Preset::Studio) == "layout.ini", "studio keeps layout.ini (no migration for current users)");
  expect(layout::versionKey(Preset::Studio) == "ui.layoutVersion", "studio keeps its version key");
  expect(layout::bindingsKey(Preset::Studio) == "keys.bindings", "studio keeps its shortcut overrides key");
  std::set<std::string> files, versions, bindings;
  Settings st;
  for (Preset p : kAll) {
    files.insert(layout::iniFileName(p));
    versions.insert(layout::versionKey(p));
    bindings.insert(layout::bindingsKey(p));
    expect(st.set(layout::versionKey(p), 1) && st.set(layout::bindingsKey(p), std::string()), (std::string("settings keys registered: ") + layout::id(p)).c_str());
    expect(layout::fromId(layout::id(p)) == p, (std::string("id round trip: ") + layout::id(p)).c_str());
    expect(layout::displayName(p) && *layout::displayName(p) && layout::blurb(p) && *layout::blurb(p), "every preset has a name and a line");
  }
  expect(files.size() == 2 && versions.size() == 2 && bindings.size() == 2, "each preset has its own layout file, version and overrides");
  expect(std::string(layout::displayName(Preset::Studio)) == "Studio" && std::string(layout::displayName(Preset::Tracker)) == "Tracker",
         "display names");
  expect(std::string(layout::betaTag()) == "Beta" && layout::betaHint() && *layout::betaHint(), "Beta: the tag and its tooltip");
}

void testNormalise() {
  const std::string dir = tempDir("gridline_k79_short");
  const std::string path = (fs::path(dir) / "settings.json").string();
  {
    std::ofstream f(path);
    f << R"({"format":"gridline-settings","version":1,"values":{"ui.layout":"TRACKER","keys.profile":"nonsense","ui.menuStyle":"Studio"}})";
  }
  Settings st;
  expect(st.load(path), "a short settings file loads");
  expect(layout::normalize(st), "normalising repairs it");
  expect(st.getString("ui.layout") == "tracker", "case is repaired ('TRACKER' -> tracker)");
  expect(st.getString("keys.profile") == "studio", "an unknown shortcut set falls back to studio");
  expect(st.getString("ui.menuStyle") == "studio", "case is repaired ('Studio' -> studio)");
  expect(st.getBool("ui.layoutLinkKeys") && st.getBool("ui.layoutLinkMenus"), "missing ticks default to on");
  expect(!layout::normalize(st), "a normal file is left alone");
  Settings fresh;
  expect(!layout::normalize(fresh), "defaults need no repair");
}

// The layout names people see are Studio and Tracker; the saved ids stay "studio" and "tracker", so a
// layout chosen under an earlier name loads as the same layout under its new one. (K-534: Clips and
// Smooth, "live" and "logic", are not in 0.8.0.)
void testLayoutNames() {
  const char* const want[] = {"Studio", "Tracker"};
  expect(layout::kLayoutCount == 2, "two layouts");
  std::string listed;
  for (int i = 0; i < layout::kLayoutCount; ++i) {
    const std::string name = layout::displayName(static_cast<Preset>(i));
    listed += (i ? ", " : "") + name;
    expect(name == want[i], (std::string("layout ") + std::to_string(i) + " is named " + want[i] + " (got " + name + ")").c_str());
    expect(name != "Live" && name != "Logic" && name != "Tracks", "no layout keeps an earlier name");
  }
  expect(listed == "Studio, Tracker", ("the layouts in order: " + listed).c_str());
  // The chooser cards, View > Window layout and the shortcut set list show every layout, with no
  // development setting (K-329: both are complete, none is tagged a preview).
  expect(layout::kPresetCount == 2, "the chooser shows Studio and Tracker");
  Settings plain;
  for (Preset p : {Preset::Studio, Preset::Tracker})
    expect(layout::available(p, plain), (std::string(want[static_cast<int>(p)]) + " can be chosen").c_str());

  // An earlier saved value for each layout (and the research notes' working names) loads that layout.
  struct Old {
    const char* saved;
    Preset p;
    const char* name;
    const char* id;
  };
  // (K-534: the Clips and Smooth ids open Studio; tests/test_k534_redirect.cpp.)
  const Old olds[] = {{"studio", Preset::Studio, "Studio", "studio"}, {"tracker", Preset::Tracker, "Tracker", "tracker"}};
  const std::string dir = tempDir("gridline_k283_names");
  const std::string path = (fs::path(dir) / "settings.json").string();
  for (const Old& o : olds) {
    {
      std::ofstream f(path);
      f << R"({"format":"gridline-settings","version":1,"values":{"ui.layout":")" << o.saved << R"(","keys.profile":")" << o.saved
        << R"(","ui.menuStyle":")" << o.saved << R"("}})";
    }
    Settings st;
    const std::string what = std::string("saved '") + o.saved + "': ";
    expect(st.load(path), (what + "loads").c_str());
    layout::normalize(st);
    expect(layout::current(st) == o.p && layout::keyProfile(st) == o.p && layout::menuStyle(st) == o.p,
           (what + "the same layout, shortcut set and menus").c_str());
    expect(std::string(layout::displayName(layout::current(st))) == o.name, (what + "shown as " + o.name).c_str());
    expect(st.getString("ui.layout") == o.id && st.getString("keys.profile") == o.id && st.getString("ui.menuStyle") == o.id,
           (what + "stored under the unchanged id " + o.id).c_str());
    const std::string keys = o.p == Preset::Studio ? std::string("keys.bindings") : std::string("keys.bindings.") + o.id;
    expect(layout::bindingsKey(o.p) == keys, (what + "its shortcut changes keep their key").c_str());
  }
}

// The settings file as text without the keys a preset is allowed to change.
std::string appearanceOf(const Settings& s, const std::string& path) {
  if (!s.save(path)) return "<unsaved>";
  std::ifstream f(path, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  Json j;
  if (!jsonParse(ss.str(), j)) return "<unparsed>";
  Json* v = j.find("values") ? &j.object["values"] : nullptr;
  if (!v) return "<no values>";
  for (const char* k : {"ui.layout", "keys.profile", "ui.menuStyle", "ui.layoutLinkKeys", "ui.layoutLinkMenus", "ui.layoutChosen"})
    v->object.erase(k);
  return jsonStringify(*v);
}

// K-122: switching through every layout and back leaves the theme and colour settings exactly
// as they were, with a custom theme too, whatever the ticks say.
void testLayoutsKeepTheme() {
  const std::string dir = tempDir("gridline_k122_keep");
  const std::string path = (fs::path(dir) / "settings.json").string();
  Settings st;
  st.set("theme.mode", "light");
  st.set("ui.darkTheme", false);
  st.set("theme.accent", "#3D63DD");
  st.set("theme.hot", "#12AB34");
  st.set("theme.led", "#4ECCFF");
  st.set("theme.playhead", "#FF00FF");
  st.set("theme.contrast", 0.4);
  st.set("theme.brightness", -0.3);
  st.set("theme.controls", "lumen");
  st.set("ui.scale", 1.25);
  const std::string before = appearanceOf(st, path);
  expect(before.find("#3D63DD") != std::string::npos && before.find("lumen") != std::string::npos, "the custom look is in the snapshot");
  expect(before.find("theme.palette") == std::string::npos && before.find("LinkPalette") == std::string::npos &&
             before.find("controlsFor") == std::string::npos,
         "no layout palette settings are written");
  layout::Linked all, none;
  none.keys = none.menus = false;
  const Preset order[] = {Preset::Tracker, Preset::Studio, Preset::Tracker, Preset::Studio};
  bool same = true;
  for (const layout::Linked& l : {all, none})
    for (Preset p : order) {
      layout::choose(st, p, l);
      same = same && appearanceOf(st, path) == before;
    }
  expect(same, "every layout, with or without the ticks, leaves every theme and colour setting byte-identical");
  layout::choose(st, Preset::Studio, all);
  expect(appearanceOf(st, path) == before, "back in studio: the user's own look, unchanged");
}

// K-122: a settings file from 0.7.4 builds that still has the palette link loads cleanly,
// drops the old keys and gives back the user's own control style.
void testOldPaletteLink() {
  const std::string dir = tempDir("gridline_k122_old");
  const std::string path = (fs::path(dir) / "settings.json").string();
  auto write = [&](const char* values) {
    std::ofstream f(path, std::ios::binary);
    f << R"({"format":"gridline-settings","version":1,"values":{)" << values << "}}";
  };
  write(R"("ui.layout":"tracker","ui.layoutLinkPalette":true,"theme.palette":"logic","theme.controls":"graphite",)"
        R"("theme.controlsFor.studio":"lumen","theme.controlsFor.live":"hairline","theme.controlsFor.logic":"graphite",)"
        R"("theme.accent":"#3D63DD","ui.layoutLinkKeys":false)");
  Settings st;
  std::string err;
  expect(st.load(path, &err) && err.empty(), "an old file with the palette link loads");
  expect(layout::current(st) == Preset::Tracker && !st.getBool("ui.layoutLinkKeys"), "its layout and other ticks are kept");
  expect(st.getString("theme.controls") == "lumen", "left on the logic palette: the user's own control style comes back");
  expect(st.getString("theme.accent") == "#3D63DD", "the user's accent is kept");
  expect(!st.set("ui.layoutLinkPalette", true) && !st.set("theme.palette", "logic"), "the palette keys are no longer settings");
  const std::string saved = appearanceOf(st, (fs::path(dir) / "resaved.json").string());
  expect(saved.find("theme.palette") == std::string::npos && saved.find("LinkPalette") == std::string::npos &&
             saved.find("controlsFor") == std::string::npos,
         "the old keys are dropped on the next save");
  expect(!layout::normalize(st), "the loaded file needs no further repair");

  // A style the user picked while in the layout stays.
  write(R"("theme.palette":"live","theme.controls":"classic","theme.controlsFor.studio":"slate","ui.layoutLinkPalette":false)");
  Settings picked;
  expect(picked.load(path) && picked.getString("theme.controls") == "classic", "a control style picked since stays the user's");
  // On the studio palette nothing about the look changes.
  write(R"("theme.palette":"studio","theme.controls":"hairline","theme.controlsFor.studio":"lumen")");
  Settings studio;
  expect(studio.load(path) && studio.getString("theme.controls") == "hairline", "on the studio palette the control style is untouched");
  // Earlier ids and other case, and a wrong type, load too.
  write(R"("theme.palette":"PERFORMANCE","theme.controls":"hairline","theme.controlsFor.studio":"slate","ui.layoutLinkPalette":"yes")");
  Settings odd;
  expect(odd.load(path) && odd.getString("theme.controls") == "slate", "an earlier palette id reads the same way");
}

void testMenus() {
  // Studio: the bar as it always was.
  const char* studio[] = {"File", "Edit", "Add", "Patterns", "View", "Options", "Tools", "Help"};
  const auto& sm = menustyle::menus(Preset::Studio);
  bool same = sm.size() == 8;
  for (size_t i = 0; same && i < 8; ++i) same = sm[i].name && std::string(sm[i].name) == studio[i] && sm[i].items.size() == 1 && !sm[i].items[0].submenu;
  expect(same, "studio menu bar unchanged: File Edit Add Patterns View Options Tools Help");
  for (Preset p : kAll)
    for (menustyle::Block b : menustyle::studioBlocks()) {
      char name[96];
      std::snprintf(name, sizeof name, "%s style reaches studio menu %d", layout::id(p), static_cast<int>(b));
      expect(menustyle::reaches(p, b), name);
    }
  auto names = [](Preset p) {
    std::string s;
    for (const auto& m : menustyle::menus(p))
      if (m.name) s += std::string(s.empty() ? "" : " ") + m.name;
    return s;
  };
  expect(names(Preset::Tracker) == "File Edit View Pattern Song Options Tools Help", "tracker menu order");
}

std::string first(const keys::Keymap& km, const char* id) {
  const auto& b = km.bindings(id);
  return b.empty() ? std::string() : keys::format(b.front());
}

void testKeys() {
  // Studio: the table itself, nothing moved.
  const auto& studio = keys::profileDefaults(keys::Profile::Studio, false);
  bool same = true;
  for (const auto& c : keys::commands()) same &= studio.at(c.id) == c.defaults;
  expect(same, "studio shortcut set is the default table");
  for (keys::Profile p : {keys::Profile::Studio})
    for (bool sep : {false, true}) {
      keys::Keymap km;
      km.setProfile(p, sep);
      const auto clashes = km.allConflicts();
      for (const auto& c : clashes) std::printf("# %s/%d clash: %s\n", keys::profileId(p), sep ? 1 : 0, c.c_str());
      char name[96];
      std::snprintf(name, sizeof name, "%s set (Cmd %s) has no same-context clashes", keys::profileId(p), sep ? "separate" : "folded");
      expect(clashes.empty(), name);
      expect(keys::profileDefaults(p, sep).size() == keys::commands().size(), "every command has an entry in every set");
      // The mixer track menu's Select items show Alt+L and Ctrl+Alt+L (Cmd+Alt+L where Cmd is its own key):
      // every set keeps both, so the labels never name a key that does nothing.
      std::snprintf(name, sizeof name, "%s set (Cmd %s): Alt+L and Ctrl+Alt+L select what is routed to the mixer track",
                    keys::profileId(p), sep ? "separate" : "folded");
      const bool cmd = false;  // (K-534: Command is folded into Ctrl in every set)
      // (K-534 D1b: the Clips set's Ctrl+Alt+L for the clip and device bands, view.detail, is gone with the
      // command; that set binds the mixer item as the others do.)
      expect(first(km, "mixer.selectRoutedChannels") == "Alt+L" && first(km, "mixer.selectRoutedTo") == (cmd ? "Cmd+Alt+L" : "Ctrl+Alt+L") &&
                 km.lookup(keys::Context::Mixer, keys::parse("Alt+L")).size() == 1 &&
                 km.lookup(keys::Context::Mixer, keys::parse(cmd ? "Cmd+Alt+L" : "Ctrl+Alt+L")).size() == 1u,
             name);
    }
  // K-534: the Clips and Smooth sets' own keys and Smooth's Cmd split went with those layouts.
  // Overrides belong to one set.
  keys::Keymap km;
  km.setProfile(keys::Profile::Tracker, false);
  km.set("view.mixer", {keys::parse("F3")});
  const std::string tracksOverrides = km.serialize();
  expect(tracksOverrides.find("view.mixer") != std::string::npos, "an override in the tracker set");
  km.setProfile(keys::Profile::Studio, false);
  km.load("");  // the studio set's own (none)
  expect(first(km, "view.mixer") == "F9", "the studio set does not see the tracker override");
  km.setProfile(keys::Profile::Tracker, false);
  km.load(tracksOverrides);
  expect(first(km, "view.mixer") == "F3", "the tracker override comes back with its set");
}

// The Tracker's shortcut changes are saved under their own key and come back after a restart
// (keys.bindings.tracker was missing from the registered settings, so they were dropped).
void testTrackerOverridesKept() {
  keys::Keymap km;
  km.setProfile(keys::Profile::Tracker, false);
  km.set("view.mixer", {keys::parse("F3")});
  Settings st;
  expect(st.set(layout::bindingsKey(Preset::Tracker), km.serialize()), "a tracker shortcut change is accepted by the settings");
  const std::string dir = tempDir("gridline_k79_tracker_keys");
  const std::string path = (fs::path(dir) / "settings.json").string();
  expect(st.save(path), "settings with a tracker shortcut change saved");
  Settings back;
  expect(back.load(path), "settings with a tracker shortcut change loaded");
  keys::Keymap again;
  again.setProfile(keys::Profile::Tracker, false);
  again.load(back.getString(layout::bindingsKey(Preset::Tracker)));
  expect(first(again, "view.mixer") == "F3", "the tracker shortcut change is back after a restart");
  expect(back.getString(layout::bindingsKey(Preset::Studio)).empty(), "the studio set's own changes are untouched");
}

}  // namespace

int main() {
  testSettingRoundTrip();
  testLayoutFiles();
  testNormalise();
  testLayoutNames();
  testLayoutsKeepTheme();
  testOldPaletteLink();
  testMenus();
  testKeys();
  testTrackerOverridesKept();
  return finish();
}
