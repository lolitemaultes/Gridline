// Gridline - K-532 (e, f): two settings faults found by the Clips and Smooth audit.
//   (e) clips.clipViewSets and clips.deviceViewSets (the Sets last saved with Clips' clip view / device view in
//       the detail spot) were never registered, so Settings::set refused them and they were never saved. They
//       are registered now: set, save and load keep them across a restart; an old file with or without them
//       loads unchanged; the settings version stays 1.
//   (f) a damaged settings.json (not valid JSON) was silently replaced by the defaults at the next save (the
//       app saves at quit). Now load keeps the damaged file as settings.json.damaged-<timestamp> (byte for byte)
//       and a save over settings.json is refused until the person has been told (damageNoticeShown()); a later
//       load of the same damage reuses the copy it already made.
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Settings.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

std::string readAll(const fs::path& p) {
  std::ifstream is(p, std::ios::binary);
  std::stringstream ss;
  ss << is.rdbuf();
  return ss.str();
}

void writeAll(const fs::path& p, const std::string& s) {
  std::ofstream os(p, std::ios::binary | std::ios::trunc);
  os << s;
}

std::vector<fs::path> damagedCopies(const fs::path& dir) {
  std::vector<fs::path> out;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(dir, ec))
    if (e.path().filename().string().rfind("settings.json.damaged-", 0) == 0) out.push_back(e.path());
  return out;
}

}  // namespace

int main() {
  const fs::path root = gl::test::hermeticTestEnv("k532_settings");
  expect(Settings::kVersion == 1, "the settings version is still 1");

  // ---- (e) the Clips view lists are Clips' own (K-534): not registered, a saved file's lists pass through ----
  {
    const fs::path dir = root / "e";
    fs::create_directories(dir);
    const std::string path = (dir / "settings.json").string();
    Settings s;
    expect(s.defaultValue("clips.clipViewSets") == nullptr, "clips.clipViewSets is not registered");
    expect(s.defaultValue("clips.deviceViewSets") == nullptr, "clips.deviceViewSets is not registered");
    expect(s.getString("clips.clipViewSets").empty() && s.getString("clips.deviceViewSets").empty(), "both read empty");
    expect(!s.set("clips.clipViewSets", std::string("/sets/a.gridline")), "clips.clipViewSets is not set from here");
    expect(!s.set("clips.deviceViewSets", std::string("/sets/c.gridline")), "clips.deviceViewSets is not set from here");
    expect(s.save(path), "saved");
    Settings r;  // the next start
    expect(r.load(path), "loaded again");
    expect(r.getString("clips.clipViewSets").empty() && r.getString("clips.deviceViewSets").empty(), "nothing was written for them");
  }
  {  // an old file that holds them (written by a build with Clips) keeps them unchanged through a load and a save
    const fs::path dir = root / "e_old";
    fs::create_directories(dir);
    const fs::path p = dir / "settings.json";
    writeAll(p, "{\"format\": \"gridline-settings\", \"version\": 1, \"values\": {\"clips.clipViewSets\": \"/x.gridline\", "
                "\"clips.deviceViewSets\": \"/y.gridline\", \"clips.tileSize\": 2, \"some.unknown\": \"kept\"}}\n");
    Settings s;
    expect(s.load(p.string()), "an old file with the lists loads");
    expect(s.getString("clips.clipViewSets") == "/x.gridline" && s.getString("clips.deviceViewSets") == "/y.gridline",
           "an old file's lists load as they were");
    expect(s.getNumber("clips.tileSize") == 2, "the old file's other values load as they were");
    expect(s.value("clips.clipViewSets") == nullptr, "value() gives nothing for a key that is not registered");
    const fs::path again = dir / "settings_again.json";
    expect(s.save(again.string()), "saved again");
    Settings r;
    expect(r.load(again.string()), "loaded after the save");
    expect(r.getString("clips.clipViewSets") == "/x.gridline" && r.getString("clips.deviceViewSets") == "/y.gridline" &&
               r.getString("some.unknown") == "kept",
           "the lists pass through the save unchanged");
  }
  {  // an old file without them loads as before (empty lists, nothing else changes)
    const fs::path dir = root / "e_none";
    fs::create_directories(dir);
    const fs::path p = dir / "settings.json";
    writeAll(p, "{\"format\": \"gridline-settings\", \"version\": 1, \"values\": {\"clips.tileSize\": 0}}\n");
    Settings s;
    expect(s.load(p.string()), "an old file without the lists loads");
    expect(s.getString("clips.clipViewSets").empty() && s.getString("clips.deviceViewSets").empty(), "the lists are empty");
    expect(s.getNumber("clips.tileSize") == 0, "its value is kept");
  }

  // ---- (f) a damaged settings file is never lost ----
  const std::string damaged = "{\"format\": \"gridline-settings\", \"version\": 1, \"values\": {\"ui.scale\": 1.25, \"general.language\": \"de\"";
  {
    const fs::path dir = root / "f";
    fs::create_directories(dir);
    const fs::path p = dir / "settings.json";
    writeAll(p, damaged);
    Settings s;
    std::string err;
    expect(!s.load(p.string(), &err), "a damaged file does not load");
    expect(!err.empty(), "the load says why");
    const auto copies = damagedCopies(dir);
    expect(copies.size() == 1, "the damaged file is kept as settings.json.damaged-<timestamp>");
    expect(!copies.empty() && readAll(copies[0]) == damaged, "the kept copy is the damaged file, byte for byte");
    // The app saves at quit (and on many setting changes): the damaged file is not overwritten.
    s.save(p.string());
    expect(readAll(p) == damaged, "settings.json is not overwritten before the person is told");
    expect(fs::exists(p), "settings.json is still there");
  }
  return finish();
}
