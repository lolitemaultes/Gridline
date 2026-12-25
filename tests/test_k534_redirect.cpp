// Gridline - K-534 R1 / R4 / R7: Clips and Smooth are not in 0.8.0. Every way in lands in Studio:
//  * a saved ui.layout of live / logic (and the old working names performance / tracks) becomes studio
//    when the settings are read, with the card once (ui.notice.k534); ui.layoutChosen stays as it was;
//  * the layouts' own keys stay in the settings file untouched (pass-through);
//  * the shortcut set and menu style keys are not touched here (the user decides those separately);
//  * choosing Clips or Smooth chooses Studio; Studio and the Tracker are not affected at all;
//  * the ids the command line and the assistant may name are recognised (clips, smooth, ...).
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include "Check.h"
#include "core/Json.h"
#include "core/LayoutPreset.h"
#include "core/Settings.h"

using namespace gl;
using layout::Preset;

static void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }

int main() {
  // (the enum step: Clips and Smooth are no values of Preset; every guarantee is checked by their ids)
  check(layout::retiredId("live") && layout::retiredId("logic"), "Clips and Smooth are retired");
  check(!layout::retiredId(layout::id(Preset::Studio)) && !layout::retiredId(layout::id(Preset::Tracker)), "Studio and the Tracker are not");
  check(layout::fromId("live") == Preset::Studio && layout::fromId("logic") == Preset::Studio, "Clips and Smooth open Studio");
  check(layout::fromId("tracker") == Preset::Tracker && layout::fromId("studio") == Preset::Studio, "Studio and the Tracker stay");
  {
    Settings s;
    check(layout::available(Preset::Studio, s) && layout::available(Preset::Tracker, s), "Studio and the Tracker can be chosen");
    bool none = true;
    for (int i = 0; i < layout::kPresetCount; ++i) none &= !layout::retiredId(layout::id(static_cast<Preset>(i)));
    check(none, "Clips and Smooth cannot");
  }
  for (const char* id : {"live", "logic", "clips", "smooth", "performance", "tracks", "Clips", "SMOOTH"})
    check(layout::retiredId(id), std::string("'") + id + "' names a retired layout");
  for (const char* id : {"studio", "tracker", "", "cubist"}) check(!layout::retiredId(id), std::string("'") + id + "' does not");
  check(std::string(layout::retiredNote()) ==
             "Clips and Smooth are being rebuilt. Your projects and their clips are untouched. Gridline opens in Studio for now; "
             "both layouts return in a later version.",
         "the shared wording");

  // R1: the saved choice.
  for (const char* old : {"live", "logic", "performance", "tracks"}) {
    Settings s;
    s.set("ui.layoutChosen", true);
    s.set("ui.layout", std::string(old));
    s.set("keys.profile", std::string("live"));
    s.set("ui.menuStyle", std::string("logic"));
    s.set("clips.tileSize", 2.0);
    const std::string tag = std::string("ui.layout=") + old + ": ";
    check(layout::normalize(s), tag + "normalize changes something");
    check(s.getString("ui.layout") == "studio" && layout::shown(s) == Preset::Studio, tag + "Studio");
    check(s.getBool("ui.notice.k534"), tag + "the card is due");
    check(s.getBool("ui.layoutChosen"), tag + "the first-run picker stays away");
    check(s.getString("keys.profile") == "live" && s.getString("ui.menuStyle") == "logic", tag + "shortcut set and menu style untouched");
    check(s.getNumber("clips.tileSize") == 2.0, tag + "the layouts' own keys stay");
    s.set("ui.notice.k534", false);  // the card was shown
    check(!layout::normalize(s) && !s.getBool("ui.notice.k534"), tag + "the next start: nothing more, no card");
    check(s.getString("ui.layoutBefore") == old, tag + "ui.layoutBefore remembers it (K-616)");
  }
  for (const char* keep : {"studio", "tracker"}) {
    Settings s;
    s.set("ui.layout", std::string(keep));
    layout::normalize(s);
    check(s.getString("ui.layout") == keep && !s.getBool("ui.notice.k534"), std::string("ui.layout=") + keep + ": unchanged, no card");
    check(s.getString("ui.layoutBefore").empty(), std::string("ui.layout=") + keep + ": nothing to remember");
  }
  {  // choosing (View > Window layout, the chooser, Settings, the palette, MCP go through this)
    Settings s;
    s.set("ui.layout", std::string("tracker"));
    layout::choose(s, layout::fromId("live"), layout::Linked{true, true});
    check(s.getString("ui.layout") == "studio" && s.getString("keys.profile") == "studio" && s.getString("ui.menuStyle") == "studio",
           "choosing Clips (linked) chooses Studio");
    layout::choose(s, layout::fromId("logic"), layout::Linked{false, false});
    check(s.getString("ui.layout") == "studio", "choosing Smooth chooses Studio");
    layout::choose(s, Preset::Tracker, layout::Linked{false, false});
    check(s.getString("ui.layout") == "tracker" && !s.getBool("ui.notice.k534"), "choosing the Tracker still works, no card");
  }
  // R2 (user 2026-12-12): a saved Clips/Smooth shortcut set or menu style resolves to the layout's own; the
  // stored values stay as they are.
  for (const char* lay : {"studio", "tracker"}) {
    for (const char* old : {"live", "logic"}) {
      Settings s;
      s.set("ui.layout", std::string(lay));
      s.set("keys.profile", std::string(old));
      s.set("ui.menuStyle", std::string(old));
      layout::normalize(s);
      const Preset want = layout::fromId(lay);
      const std::string tag = std::string(lay) + " with " + old + "'s keys and menus: ";
      check(layout::keyProfile(s) == want && layout::menuStyle(s) == want, tag + "the layout's own");
      check(s.getString("keys.profile") == old && s.getString("ui.menuStyle") == old, tag + "the stored values stay");
      check(layout::bindingsKey(layout::keyProfile(s)) == (want == Preset::Studio ? "keys.bindings" : "keys.bindings.tracker"),
            tag + "the layout's own custom shortcuts are used");
    }
  }
  {
    Settings s;
    s.set("ui.layout", std::string("studio"));
    s.set("keys.profile", std::string("tracker"));
    s.set("ui.menuStyle", std::string("tracker"));
    check(layout::keyProfile(s) == Preset::Tracker && layout::menuStyle(s) == Preset::Tracker, "Studio with the Tracker's keys and menus: unchanged");
  }

  // K-616: a settings file of 0.7.9 with each old id, read, repaired, saved and read again, twice, with a later choice
  // of Studio and the Tracker between: Gridline opens Studio and the old id stays, for when both layouts return. Only
  // the keys the redirect owns change; the file keeps its version, and the new value is text (0.7.9 skips a key it does
  // not know, and reads every value here by the types it has).
  {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "gridline_k616_before";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const std::string file = (dir / "settings.json").string();
    for (const std::string old : {"live", "logic"}) {
      {
        std::ofstream out(file, std::ios::binary);
        out << "{\"format\": \"gridline-settings\", \"version\": 1, \"values\": {\"ui.layout\": \"" << old
            << "\", \"ui.layoutChosen\": true, \"keys.profile\": \"" << old << "\", \"ui.menuStyle\": \"" << old << "\", \"ui.layoutVersion." << old << "\": 3}}\n";
      }
      const std::string tag = "a 0.7.9 file with " + old + ": ";
      bool studio = true, kept = true;
      for (int start = 0; start < 3; ++start) {
        Settings s;
        check(s.load(file), tag + "read, start " + std::to_string(start + 1));
        layout::normalize(s);
        studio = studio && layout::shown(s) == (start == 2 ? Preset::Tracker : Preset::Studio);
        if (start) layout::choose(s, start == 1 ? Preset::Tracker : Preset::Studio, layout::Linked{false, false});
        layout::normalize(s);
        kept = kept && s.getString("ui.layoutBefore") == old;
        check(s.save(file), tag + "saved");
      }
      check(studio, tag + "opens Studio, then what is chosen");
      check(kept, tag + "ui.layoutBefore keeps the old id through saves and later choices");
      std::ifstream in(file, std::ios::binary);
      const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
      Json j;
      check(jsonParse(text, j) && j.num("version", 0) == 1, tag + "the file keeps its version");
      const Json* v = j.find("values");
      const Json* was = v ? v->find("ui.layoutBefore") : nullptr;
      check(was && was->is(Json::Type::String), tag + "the new value is text");
      auto textIs = [&](const char* key, const std::string& want) {
        const Json* x = v ? v->find(key) : nullptr;
        return x && x->is(Json::Type::String) && x->str == want;
      };
      check(textIs("keys.profile", old) && textIs("ui.menuStyle", old) && v->find("ui.layoutVersion." + old), tag + "no other key is touched");
    }
    // The same with whole files: tests/fixtures/k616_settings_079_*.json were written by 0.7.9's own settings code
    // (Settings.cpp and LayoutPreset.cpp of the release commit, compiled alone; choose(), then save()): every setting of
    // that version, with what choosing the layout set beside it. Only the keys the redirect owns may change.
    for (const auto& [name, old] : {std::pair<const char*, const char*>{"clips", "live"}, {"smooth", "logic"}}) {
      const std::string from = std::string(GL_SOURCE_DIR) + "/tests/fixtures/k616_settings_079_" + name + ".json", tag = std::string("the 0.7.9 file ") + name + ": ";
      Settings s;
      check(s.load(from) && s.getString("ui.layout") == old, tag + "read, with the old layout");
      layout::normalize(s);
      check(layout::shown(s) == Preset::Studio && s.getString("ui.layoutBefore") == old && s.getBool("ui.notice.k534"), tag + "Studio, the card, the old id kept");
      check(s.save(file), tag + "saved");
      Json was, now;
      auto parse = [](const std::string& path, Json& j) {
        std::ifstream in(path, std::ios::binary);
        return jsonParse(std::string{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()}, j);
      };
      check(parse(from, was) && parse(file, now), tag + "both files are well formed");
      const Json *a = was.find("values"), *b = now.find("values");
      std::string changed;
      size_t compared = 0;
      if (a && b)
        for (const auto& [key, v] : a->object) {
          const Json* w = b->find(key);
          ++compared;
          if (!w || jsonCompact(*w) != jsonCompact(v)) changed += key + " ";
        }
      check(compared > 300, tag + "every setting compared (" + std::to_string(compared) + ")");
      check(changed == "ui.layout ", tag + "only the layout changed (" + changed + ")");
    }
    fs::remove_all(dir, ec);
  }

  // The Clips and Smooth settings that left the settings table (no longer registered) pass through a
  // load and a save untouched, so a computer that gets those layouts back finds a person's values as they
  // were. (Written after the removal: it cannot fail first, as these keys were registered before.)
  {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "gridline_k534_passthrough";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const std::string values =
        R"({"layout.logic.toolbar":"{\"parts\":[\"cycle\",\"click\"]}","ui.cbar.nav":false,"ui.logicDragMode":0,)"
        R"("clips.midiMonitor":"set\tpiano\tin","keys.bindings.logic":"{\"view.mixer\":[\"F3\"]}",)"
        R"("ui.layoutVersion.live":7,"piano.smoothNoteColour":"region","live.pluginWindowsSeveral":false,)"
        R"("layout.live.workspaces":"","ui.logicControlsTypes":"gl.eq\ngl.delay"})";
    const fs::path in = dir / "in.json", out = dir / "out.json", again = dir / "again.json";
    std::ofstream(in) << R"({"format":"gridline-settings","version":1,"values":)" << values << "}";
    Json want;
    check(jsonParse(values, want) && want.object.size() == 10, "the removed keys' file is well formed");
    Settings s;
    check(s.load(in.string()), "a settings file with removed keys loads");
    layout::normalize(s);  // as at every start
    check(!s.set("ui.cbar.nav", true) && !s.set("layout.logic.toolbar", std::string()), "the removed keys are no settings any more");
    check(s.save(out.string()), "and saves");
    auto read = [](const fs::path& p) {
      std::ifstream f(p);
      std::stringstream b;
      b << f.rdbuf();
      return b.str();
    };
    Json saved;
    const Json* got = jsonParse(read(out), saved) ? saved.find("values") : nullptr;
    for (const auto& [k, v] : want.object)
      check(got && got->find(k) && jsonCompact(*got->find(k)) == jsonCompact(v), k + " is saved back untouched");
    Settings t;
    check(t.load(out.string()) && t.save(again.string()) && read(out) == read(again), "a second load and save writes the same bytes");
  }

  return finish();
}
