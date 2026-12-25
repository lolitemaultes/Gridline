// Gridline - window layout presets (K-79). See LayoutPreset.h.
#include "LayoutPreset.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include "I18n.h"
#include "Settings.h"

namespace gl::layout {

namespace {
std::string lower(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
}  // namespace

const char* id(Preset p) {
  switch (p) {
    case Preset::Tracker: return "tracker";
    default: return "studio";
  }
}

Preset fromId(const std::string& text) {
  const std::string t = lower(text);
  if (t == "tracker") return Preset::Tracker;
  return Preset::Studio;
}

// The display names: change them here only.
const char* displayName(Preset p) {
  switch (p) {
    case Preset::Tracker: return i18n::N_("Tracker");
    default: return i18n::N_("Studio");
  }
}

const char* blurb(Preset p) {
  switch (p) {
    case Preset::Tracker: return i18n::N_("Rows of notes and effects in pages, a header of song boxes above");
    default: return i18n::N_("Channel rack floating over the playlist, mixer on the right");
  }
}

const char* betaTag() { return i18n::N_("Beta"); }
const char* betaHint() { return i18n::N_("Still being finished. Try it and tell us what you find."); }

#ifdef GRIDLINE_DEV_LAYOUTS
namespace {
bool gDevRun = false;  // --layout-dev this run
}
void setDevRun(bool on) { gDevRun = on; }
#else
void setDevRun(bool) {}
#endif

bool devSetting(const Settings& s) {
#ifdef GRIDLINE_DEV_LAYOUTS
  return gDevRun || s.getBool("ui.layoutDev");
#else
  (void)s;
  return false;
#endif
}

bool retiredId(const std::string& text) {
  const std::string t = lower(text);
  return t == "live" || t == "logic" || t == "clips" || t == "smooth" || t == "performance" || t == "tracks";
}

const char* retiredNote() {
  return i18n::N_("Clips and Smooth are being rebuilt. Your projects and their clips are untouched. Gridline opens in Studio for now; "
                  "both layouts return in a later version.");
}

bool available(Preset p, const Settings&) {
  return p >= Preset::Studio && p < Preset::Count;
}

Preset shown(const Settings& s) {
  const Preset p = current(s);
  return available(p, s) ? p : Preset::Studio;
}

std::string iniFileName(Preset p) { return p == Preset::Studio ? std::string("layout.ini") : std::string("layout-") + id(p) + ".ini"; }

std::string versionKey(Preset p) { return p == Preset::Studio ? std::string("ui.layoutVersion") : std::string("ui.layoutVersion.") + id(p); }

int defaultVersion(Preset p) { return p == Preset::Studio ? workspace::kLayoutVersion : 1; }

std::string bindingsKey(Preset p) { return p == Preset::Studio ? std::string("keys.bindings") : std::string("keys.bindings.") + id(p); }

Linked linkedFromSettings(const Settings& s) {
  Linked l;
  l.keys = s.getBool("ui.layoutLinkKeys");
  l.menus = s.getBool("ui.layoutLinkMenus");
  return l;
}

Preset current(const Settings& s) { return fromId(s.getString("ui.layout")); }
// K-534 (user 2026-12-12): a saved Clips or Smooth shortcut set or menu style resolves to the layout's own
// (Studio's or the Tracker's); the stored value stays in the file untouched.
Preset keyProfile(const Settings& s) {
  const std::string v = s.getString("keys.profile");
  return retiredId(v) ? shown(s) : fromId(v);
}
Preset menuStyle(const Settings& s) {
  const std::string v = s.getString("ui.menuStyle");
  return retiredId(v) ? shown(s) : fromId(v);
}

void choose(Settings& s, Preset p, const Linked& linked) {
  s.set("ui.layout", id(p));
  s.set("ui.layoutLinkKeys", linked.keys);
  s.set("ui.layoutLinkMenus", linked.menus);
  if (linked.keys) s.set("keys.profile", id(p));
  if (linked.menus) s.set("ui.menuStyle", id(p));
}

bool normalize(Settings& s) {
  bool changed = false;
  // K-534: a saved Clips or Smooth choice opens Studio, with the card once (ui.notice.k534). The first-run
  // picker stays away (ui.layoutChosen is left as it is); the layouts' own keys stay in the file.
  if (const std::string before = s.getString("ui.layout"); retiredId(before)) {
    changed |= s.set("ui.layoutBefore", lower(before));  // K-616: for when both layouts return; nothing else writes it
    changed |= s.set("ui.layout", std::string("studio"));
    changed |= s.set("ui.notice.k534", true);
  }
  for (const char* key : {"ui.layout", "keys.profile", "ui.menuStyle"}) {
    const std::string v = s.getString(key);
    if (retiredId(v)) continue;  // K-534: a Clips or Smooth shortcut set or menu style stays as saved
    const std::string want = id(fromId(v));
    if (v != want) changed |= s.set(key, want);
  }
  return changed;
}

}  // namespace gl::layout
