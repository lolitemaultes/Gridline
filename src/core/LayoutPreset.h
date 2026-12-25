// Gridline - window layout presets (K-79). A per-user choice (settings.json,
// never a project) of how the main window is arranged: the default studio
// arrangement, a live arrangement (browser left, playlist / live pads
// as one main view with the mixer under it and the editors along the bottom)
// and a logic arrangement (browser left, playlist centre, mixer and editors
// sharing one bottom pane, the undo history on the right, two-row top bar).
//
// Choosing a preset can also switch the shortcut set and the menu bar style to
// the matching ones; each is a tick the user can clear. A preset never changes
// the appearance: the theme, colours, control style, fonts and interface size
// stay what the user chose (K-122). Every preset keeps its own ImGui layout file, so each
// remembers the user's own changes; the studio preset keeps `layout.ini`, so
// existing users see no change at all.
//
// Pure data and geometry (no UI): app/Shell.cpp turns the rectangles into
// dock splits, tests check them for every supported window size.
#pragma once
#include <string>
#include "Workspace.h"

namespace gl {
class Settings;
}

namespace gl::layout {

// K-112: Tracker is the second layout (choosable since 2026-11-16). K-534: Clips ("live") and Smooth
// ("logic") are not in 0.8.0; their saved ids read as Studio. The chooser, View > Window layout and the
// settings list the kPresetCount presets; per-layout tables (homes, regions, styles, key sets) cover kLayoutCount.
enum class Preset : int { Studio = 0, Tracker = 1, Count = 2 };
constexpr int kPresetCount = 2;  // the layouts a person can choose
constexpr int kLayoutCount = static_cast<int>(Preset::Count);

// Stable id stored in the settings: "studio", "tracker".
const char* id(Preset p);
// Unknown or empty text = Studio; so are the retired layouts' ids (see retiredId).
Preset fromId(const std::string& text);
// The name shown in the interface. The ONE place the display names live
// (they are not final yet), every menu, page and card reads them here.
const char* displayName(Preset p);
// One line describing the arrangement (chooser cards and settings).
const char* blurb(Preset p);
// The Beta tag's text and tooltip (ui::BetaBadge; i18n::N_ marked). K-534: no layout carries it now.
const char* betaTag();   // "Beta"
const char* betaHint();  // the badge's tooltip
// K-112: whether the layout may be shown: every preset (Tracker too, since 2026-11-16).
bool available(Preset p, const Settings& s);
// K-112: whether ui.layoutDev counts: only in a development build (GRIDLINE_DEV_LAYOUTS); a release
// build ignores the setting. It switches on developer commands only, never what people see (K-329).
bool devSetting(const Settings& s);
// --layout-dev for this run: counts as ui.layoutDev (development builds only).
void setDevRun(bool on);
// The layout to show for the settings: ui.layout when available, else Studio.
Preset shown(const Settings& s);
// K-534: Clips and Smooth are not in 0.8.0 (they are being rebuilt). Every way in (the saved
// setting, --layout, --switch-layout, MCP) lands in Studio; the project data and the layouts' own
// settings stay as they are. There is no way back to them in this version (tests/k534_switch_gone.py
// guards that). Whether the text names a retired layout ("live", "logic", "clips", "smooth", "performance", "tracks").
bool retiredId(const std::string& text);
// The note the card, the --layout warning and the docs share (English; i18n::N_ marked).
const char* retiredNote();

// ImGui layout file of the preset inside the config folder.
std::string iniFileName(Preset p);
// Settings key of the default-layout version the preset's file was built
// with ("ui.layoutVersion" for Studio, as before), and the current version.
std::string versionKey(Preset p);
int defaultVersion(Preset p);
// Settings key of the user's shortcut overrides for the shortcut set.
std::string bindingsKey(Preset p);

// What choosing a preset also switches (the chooser's ticks).
struct Linked {
  bool keys = true, menus = true;
};
Linked linkedFromSettings(const Settings& s);

Preset current(const Settings& s);      // ui.layout
Preset keyProfile(const Settings& s);   // keys.profile (K-534: a Clips/Smooth set: the layout's own)
Preset menuStyle(const Settings& s);    // ui.menuStyle (K-534: a Clips/Smooth style: the layout's own)

// Sets ui.layout to `p` and, for each ticked item, the matching shortcut
// set and menu style. No theme or colour setting is touched. The ticks are
// remembered for next time.
void choose(Settings& s, Preset p, const Linked& linked);
// Repairs the layout keys of a settings file written by an older or newer
// Gridline (unknown values -> "studio"; working names -> their preset).
// Returns true when something changed.
bool normalize(Settings& s);

}  // namespace gl::layout
