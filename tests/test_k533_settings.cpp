// Gridline - K-533: a settings.json written by a newer Gridline (a higher "version") was overwritten by an
// older build: load fell back to the defaults and the save at quit wrote them over the file. Now, as for a
// damaged file (K-532 f), load keeps it as settings.json.newer-<timestamp> (byte for byte; an identical copy
// made before is reused) and a save over settings.json is refused until the person has been told
// (damageNoticeShown()). The newer file's values are not taken over.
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

std::vector<fs::path> copies(const fs::path& dir, const std::string& prefix) {
  std::vector<fs::path> out;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(dir, ec))
    if (e.path().filename().string().rfind(prefix, 0) == 0) out.push_back(e.path());
  return out;
}

}  // namespace

int main() {
  const fs::path root = gl::test::hermeticTestEnv("k533_settings");
  const fs::path dir = root / "newer";
  fs::create_directories(dir);
  const fs::path file = dir / "settings.json";
  const std::string path = file.string();
  // A newer Gridline's file: a later version, a value this build knows and one it does not.
  const std::string newer =
      "{\n  \"format\": \"gridline-settings\",\n  \"version\": " + std::to_string(Settings::kVersion + 1) +
      ",\n  \"values\": {\"ui.scale\": 1.75, \"future.thing\": \"kept\"}\n}\n";
  writeAll(file, newer);

  {
    Settings s;
    std::string err;
    expect(!s.load(path, &err), "a newer settings file does not load");
    expect(!err.empty(), "... with an error");
    expect(s.getNumber("ui.scale") != 1.75, "... and its values are not taken over (defaults)");
    const auto kept = copies(dir, "settings.json.newer-");
    expect(kept.size() == 1, "the newer file is kept as settings.json.newer-<timestamp>");
    if (kept.size() == 1) {
      expect(readAll(kept[0]) == newer, "the kept copy is the newer file, byte for byte");
      const std::string n = kept[0].filename().string();
      const std::string stamp = n.substr(std::string("settings.json.newer-").size());
      bool digits = stamp.size() >= 15 && stamp[8] == '-';
      for (size_t i = 0; i < 15 && digits; ++i)
        if (i != 8 && (stamp[i] < '0' || stamp[i] > '9')) digits = false;
      expect(digits, "the copy's name ends in <YYYYMMDD-HHMMSS>");
    }
    expect(copies(dir, "settings.json.damaged-").empty(), "it is not called damaged");
    std::string serr;
    expect(!s.save(path, &serr), "a save over the newer file is refused before the person is told");
    expect(readAll(file) == newer, "the newer file is still there, unchanged, after that save");

    // A second load of the same file (the next start, not told yet) reuses the copy.
    Settings again;
    expect(!again.load(path), "the next start: still newer");
    expect(copies(dir, "settings.json.newer-").size() == 1, "... and the copy is reused, not made twice");

    s.damageNoticeShown();
    expect(s.save(path, &serr), "once told, settings save again");
    expect(readAll(file) != newer, "... over settings.json (the newer file stays in its copy)");
    const auto after = copies(dir, "settings.json.newer-");
    expect(after.size() == 1 && readAll(after[0]) == newer, "the copy still holds the newer file");
  }

  // A file of this version still loads (no copy).
  {
    const fs::path d2 = root / "current";
    fs::create_directories(d2);
    const fs::path f2 = d2 / "settings.json";
    writeAll(f2, "{\"format\": \"gridline-settings\", \"version\": " + std::to_string(Settings::kVersion) + ", \"values\": {\"ui.scale\": 1.5}}");
    Settings s;
    expect(s.load(f2.string()), "a file of this version loads");
    expect(s.getNumber("ui.scale") == 1.5, "... with its values");
    expect(copies(d2, "settings.json.newer-").empty(), "... and no copy is made");
  }
  return finish();
}
