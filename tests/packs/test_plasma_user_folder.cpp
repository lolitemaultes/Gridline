// Gridline tests — K-397: Plasma user preset folder (per-OS path & config isolation,
// Show preset folder quiet guard, auto-rescan on disk changes, subfolder banks,
// file & folder import copying with validation and dedup).
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "core/Json.h"
#include "core/Platform.h"
#include "core/PluginInfo.h"
#include "core/Presets.h"
#include "host/ui/QuietWindows.h"
#include "host/net/Http.h"
#include "packs/plasma/plasma.h"

namespace fs = std::filesystem;
using namespace gl;
namespace pl = gl::packs::plasma;

namespace {

void writeBytes(const fs::path& p, const std::vector<uint8_t>& b) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

void writeText(const fs::path& p, const std::string& s) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out << s;
}

// Synthetic CBOR + zstd raw block for a valid Serum 2 XferJson preset.
struct Cbor {
  std::vector<uint8_t> b;
  void head(int mt, uint64_t v) {
    if (v < 24) b.push_back(static_cast<uint8_t>(mt << 5 | v));
    else if (v < 256) b.push_back(static_cast<uint8_t>(mt << 5 | 24)), b.push_back(static_cast<uint8_t>(v));
    else b.push_back(static_cast<uint8_t>(mt << 5 | 25)), b.push_back(static_cast<uint8_t>(v >> 8)), b.push_back(static_cast<uint8_t>(v));
  }
  void str(const std::string& s) {
    head(3, s.size());
    b.insert(b.end(), s.begin(), s.end());
  }
};

std::vector<uint8_t> syntheticSerum2Preset(const std::string& name) {
  // Minimal valid CBOR object: {"Oscillator0":{"plainParams":{"kParamEnable":1,"kParamVolume":0.5}}}
  Cbor c;
  c.head(5, 1);
  c.str("Oscillator0");
  c.head(5, 1);
  c.str("plainParams");
  c.head(5, 2);
  c.str("kParamEnable");
  c.head(0, 1);
  c.str("kParamVolume");
  c.b.push_back(0xFB);
  double v = 0.5;
  uint64_t u = 0;
  std::memcpy(&u, &v, 8);
  for (int s = 56; s >= 0; s -= 8) c.b.push_back(static_cast<uint8_t>(u >> s));
  std::vector<uint8_t> z = {0x28, 0xB5, 0x2F, 0xFD, 0xA0};
  const uint32_t n = static_cast<uint32_t>(c.b.size());
  for (int s = 0; s < 32; s += 8) z.push_back(static_cast<uint8_t>(n >> s));
  const uint32_t hdr = (n << 3) | 1u;
  z.push_back(static_cast<uint8_t>(hdr));
  z.push_back(static_cast<uint8_t>(hdr >> 8));
  z.push_back(static_cast<uint8_t>(hdr >> 16));
  z.insert(z.end(), c.b.begin(), c.b.end());
  const std::string meta = "{\"fileType\":\"SerumPreset\",\"presetName\":\"" + name + "\",\"product\":\"Serum2\",\"version\":1}";
  std::vector<uint8_t> out = {'X', 'f', 'e', 'r', 'J', 's', 'o', 'n', 0};
  const uint64_t ml = meta.size();
  for (int s = 0; s < 64; s += 8) out.push_back(static_cast<uint8_t>(ml >> s));
  out.insert(out.end(), meta.begin(), meta.end());
  for (int s = 0; s < 32; s += 8) out.push_back(static_cast<uint8_t>(n >> s));
  for (int s = 0; s < 32; s += 8) out.push_back(static_cast<uint8_t>(2u >> s));
  out.insert(out.end(), z.begin(), z.end());
  return out;
}

std::vector<uint8_t> zlibStored(const std::vector<uint8_t>& data) {
  std::vector<uint8_t> z = {0x78, 0x01};
  size_t pos = 0;
  do {
    const size_t len = std::min<size_t>(data.size() - pos, 65535);
    z.push_back(pos + len >= data.size() ? 1 : 0);
    z.push_back(static_cast<uint8_t>(len));
    z.push_back(static_cast<uint8_t>(len >> 8));
    z.push_back(static_cast<uint8_t>(~len));
    z.push_back(static_cast<uint8_t>(~len >> 8));
    z.insert(z.end(), data.begin() + static_cast<std::ptrdiff_t>(pos), data.begin() + static_cast<std::ptrdiff_t>(pos + len));
    pos += len;
  } while (pos < data.size());
  uint32_t a = 1, b = 0;
  for (uint8_t v : data) a = (a + v) % 65521, b = (b + a) % 65521;
  const uint32_t ad = (b << 16) | a;
  for (int s = 24; s >= 0; s -= 8) z.push_back(static_cast<uint8_t>(ad >> s));
  return z;
}

std::vector<uint8_t> syntheticSerum1Fxp(const std::string& name) {
  std::vector<uint8_t> st(20704, 0);
  std::memcpy(st.data() + 0x4972, name.data(), std::min<size_t>(name.size(), 31));
  const auto chunk = zlibStored(st);
  std::vector<uint8_t> f = {'C', 'c', 'n', 'K', 0, 0, 0, 0, 'F', 'P', 'C', 'h', 0, 0, 0, 1, 'X', 'f', 's', 'X', 0, 0, 0, 1, 0, 0, 0, 1};
  f.resize(0x38, 0);
  std::memcpy(f.data() + 0x1C, name.data(), std::min<size_t>(name.size(), 27));
  const uint32_t n = static_cast<uint32_t>(chunk.size());
  for (int s = 24; s >= 0; s -= 8) f.push_back(static_cast<uint8_t>(n >> s));
  f.insert(f.end(), chunk.begin(), chunk.end());
  const uint32_t total = static_cast<uint32_t>(f.size() - 8);
  for (int k = 0; k < 4; ++k) f[4 + static_cast<size_t>(k)] = static_cast<uint8_t>(total >> (24 - 8 * k));
  return f;
}

std::string syntheticPlasmaJson(const std::string& presetName) {
  PluginState st = defaultPluginState(pl::kType);
  pl::Model m = pl::defaultModel();
  m.presetName = presetName;
  st.data = pl::modelToData(m);
  Json j = Json::makeObject();
  j.object["type"] = Json::makeString(pl::kType);
  j.object["data"] = Json::makeString(st.data);
  Json p = Json::makeArray();
  for (float v : st.params) p.array.push_back(Json::makeNumber(v));
  j.object["params"] = std::move(p);
  return jsonCompact(j);
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k397_plasma_user_folder");
  const fs::path root = fs::temp_directory_path() / "gl_test_k397_plasma_user_folder";
  std::error_code ec;
  fs::remove_all(root, ec);
  const fs::path cfgDir = root / "cfg";
  const fs::path srcDir = root / "incoming";
  fs::create_directories(cfgDir, ec);
  fs::create_directories(srcDir, ec);

  // 1. Per-OS user preset directory respects configDir / GRIDLINE_CONFIG_HOME
  const std::string dir = pl::userPresetDir(cfgDir.u8string());
  expect(dir == (cfgDir / "presets" / "gl.plasma").u8string(), "userPresetDir maps to <configDir>/presets/gl.plasma");
  expect(!fs::exists(fs::u8path(dir), ec), "userPresetDir does not eagerly create directory");

  // 2. Show preset folder creates directory and respects quiet mode (never launches Finder/xdg-open)
  gl::quiet::enableForHiddenRun();
  gl::http::lastQuietReveal(true);
  pl::showUserPresetFolder(cfgDir.u8string());
  expect(fs::is_directory(fs::u8path(dir), ec), "showUserPresetFolder ensures folder exists");
  expect(gl::http::lastQuietReveal(true) == dir, "showUserPresetFolder guarded in quiet mode with exact dir");

  // 3. Openable extensions include .plasmapreset, .json, .serumpreset, .fxp
  expect(pl::isOpenableName("Lead.plasmapreset"), "isOpenableName accepts .plasmapreset");
  expect(pl::isOpenableName("Lead.json"), "isOpenableName accepts .json");
  expect(pl::isOpenableName("Lead.SerumPreset"), "isOpenableName accepts .SerumPreset");
  expect(pl::isOpenableName("Lead.fxp"), "isOpenableName accepts .fxp");
  expect(!pl::isOpenableName("Lead.wav"), "isOpenableName rejects .wav");

  // 4. Empty folder scan & folder tree
  pl::userPresetsScanNow(cfgDir.u8string());
  auto snap0 = pl::userPresetsSnapshot();
  expect(snap0->presets.empty(), "empty user folder scans 0 presets");
  expect(pl::userFolderTree(*snap0).empty(), "empty user folder has empty subfolder tree (preserves j178 indices)");

  // 5. Direct disk drops into preset folder trigger auto-rescan + subfolder banks
  const uint64_t stampBefore = pl::userPresetsStamp(dir);
  writeText(fs::u8path(dir) / "TopSound.json", syntheticPlasmaJson("TopSound"));
  writeText(fs::u8path(dir) / "Bass" / "Sub1.plasmapreset", syntheticPlasmaJson("Sub1"));
  writeBytes(fs::u8path(dir) / "Bass" / "Deep" / "Wobble.SerumPreset", syntheticSerum2Preset("Wobble"));
  writeBytes(fs::u8path(dir) / "Leads" / "Classic.fxp", syntheticSerum1Fxp("Classic"));
  writeText(fs::u8path(dir) / "Leads" / "readme.txt", "ignored");
  const uint64_t stampAfter = pl::userPresetsStamp(dir);
  expect(stampAfter != stampBefore, "userPresetsStamp changes when files are dropped into preset folder");

  // Trigger background auto-rescan
  pl::userPresetsRefresh(cfgDir.u8string(), true);
  std::shared_ptr<const pl::UserPresetSnapshot> snap1;
  for (int i = 0; i < 100; ++i) {
    snap1 = pl::userPresetsSnapshot();
    if (snap1->presets.size() == 4) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  expect(snap1 && snap1->presets.size() == 4, "auto-rescan finds all 4 valid presets and ignores readme.txt");

  const auto tree = pl::userFolderTree(*snap1);
  expect(tree.size() == 3, "subfolder banks mapped cleanly (Bass, Bass/Deep, Leads)");
  if (tree.size() == 3) {
    expect(tree[0].label == "Bass" && tree[0].key == "user:Bass" && tree[0].count == 2 && tree[0].hasChildren, "Bass bank node");
    expect(tree[1].label == "Deep" && tree[1].key == "user:Bass/Deep" && tree[1].depth == 1 && tree[1].count == 1, "nested Bass/Deep bank");
    expect(tree[2].label == "Leads" && tree[2].key == "user:Leads" && tree[2].count == 1 && !tree[2].hasChildren, "Leads bank node");
  }
  expect(pl::userPresetsIn(*snap1, "user").size() == 4, "user scope returns all 4 presets");
  expect(pl::userPresetsIn(*snap1, "user:Bass").size() == 2, "user:Bass scope returns Bass + Bass/Deep");
  expect(pl::userPresetsIn(*snap1, "user:Bass/Deep").size() == 1, "user:Bass/Deep scope returns 1 preset");
  expect(pl::userPresetsIn(*snap1, "user:Leads").size() == 1, "user:Leads scope returns 1 preset");

  // 6. Import copies files AND folders into user preset folder, rejects corrupt files, deduplicates identical copies
  writeText(srcDir / "Single.plasmapreset", syntheticPlasmaJson("Single"));
  writeBytes(srcDir / "MyPack" / "Pads" / "Lush.SerumPreset", syntheticSerum2Preset("Lush"));
  writeBytes(srcDir / "MyPack" / "Plucks" / "Snap.fxp", syntheticSerum1Fxp("Snap"));
  writeText(srcDir / "MyPack" / "Broken.fxp", "not a valid fxp");
  writeText(srcDir / "OtherPlugin.json", "{\"type\":\"gl.eq\",\"params\":[0]}");

  const auto imp1 = pl::importIntoUserPresets(
      cfgDir.u8string(), {(srcDir / "Single.plasmapreset").u8string(), (srcDir / "MyPack").u8string(), (srcDir / "OtherPlugin.json").u8string()});
  expect(imp1.imported == 3, "importIntoUserPresets imports 3 valid presets (single + folder tree)");
  expect(imp1.skipped == 2, "importIntoUserPresets skips corrupt .fxp and non-Plasma .json");
  expect(!imp1.firstFile.empty() && fs::exists(fs::u8path(imp1.firstFile), ec), "firstFile points to copied preset in user dir");
  expect(fs::exists(fs::u8path(dir) / "Single.plasmapreset", ec), "single file copied to user folder root");
  expect(fs::exists(fs::u8path(dir) / "MyPack" / "Pads" / "Lush.SerumPreset", ec), "folder import preserves MyPack/Pads bank");
  expect(fs::exists(fs::u8path(dir) / "MyPack" / "Plucks" / "Snap.fxp", ec), "folder import preserves MyPack/Plucks bank");
  expect(!fs::exists(fs::u8path(dir) / "MyPack" / "Broken.fxp", ec), "corrupt preset is NOT copied");

  // Re-importing identical file reuses it without duplicating; different content gets unique name
  const auto impDup = pl::importIntoUserPresets(cfgDir.u8string(), {(srcDir / "Single.plasmapreset").u8string()});
  expect(impDup.imported == 1 && !fs::exists(fs::u8path(dir) / "Single (2).plasmapreset", ec), "identical file is not duplicated");
  writeText(srcDir / "Single.plasmapreset", syntheticPlasmaJson("SingleModified"));
  const auto impCollision = pl::importIntoUserPresets(cfgDir.u8string(), {(srcDir / "Single.plasmapreset").u8string()});
  expect(impCollision.imported == 1 && fs::exists(fs::u8path(dir) / "Single (2).plasmapreset", ec), "colliding modified file gets unique name");

  // Self-drop (importing a file already inside userPresetDir) does not duplicate
  const auto impSelf = pl::importIntoUserPresets(cfgDir.u8string(), {(fs::u8path(dir) / "TopSound.json").u8string()});
  expect(impSelf.imported == 1 && impSelf.firstFile == (fs::u8path(dir) / "TopSound.json").u8string(), "self-drop keeps existing file");

  // Verify every preset in snapshot opens cleanly through openPresetFile
  auto snap2 = pl::userPresetsSnapshot();
  expect(snap2->presets.size() == 8, "snapshot now contains all 8 user presets");
  int openedOk = 0;
  for (const auto& up : snap2->presets) {
    PluginState ps;
    pl::ImportReport rep;
    if (pl::openPresetFile(up.file, ps, rep) && ps.type == pl::kType) ++openedOk;
  }
  expect(openedOk == 8, "every user preset (.json/.plasmapreset/.serumpreset/.fxp) opens cleanly in Plasma");

  // Deleting a file on disk changes stamp and updates snapshot on rescan
  fs::remove(fs::u8path(dir) / "Single (2).plasmapreset", ec);
  expect(pl::userPresetsStamp(dir) != snap2->stamp, "deleting a preset updates stamp");
  pl::userPresetsScanNow(cfgDir.u8string());
  expect(pl::userPresetsSnapshot()->presets.size() == 7, "rescan removes deleted preset");

  fs::remove_all(root, ec);
  return finish();
}
