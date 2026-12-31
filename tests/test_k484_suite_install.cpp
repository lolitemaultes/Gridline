// Gridline - K-484: the plugins for other programs that Gridline installs for this user
// (core/SuiteInstall.h), end to end against a local stand-in for the release (POSIX): the release of
// this version, its SHA256SUMS and file list, and a plugin zip; real HTTP byte ranges (curl).
//   - install puts exactly the ticked plugin files in the suite's folder and records them;
//   - an older one-file copy of the suite is set aside as .gridline-old and listed, never deleted;
//   - another version's file is Outdated and update brings it to this one; a file deleted by hand counts
//     as removed: never downloaded again by itself, there again when ticked again;
//   - a suite a package put in the system folders is SystemInstalled and never touched;
//   - a "yes" with nothing installed starts no download (status and start-up make no request);
//   - remove deletes exactly what was installed: a file whose place and fingerprint the receipt proves,
//     nothing with a damaged or missing receipt;
//   - an install that fails part-way records the plugins it had already placed.
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Platform.h"
#include "core/PluginSuite.h"
#include "core/Sha256.h"
#include "core/Singles.h"
#include "core/SuiteInstall.h"
#include "core/Update.h"
#include "core/Zip.h"
#include "host/net/Http.h"
#if !defined(_WIN32)
#include "update_fake_server.h"
#endif

namespace fs = std::filesystem;
using namespace gl;

#if defined(GRIDLINE_TEST_AS_MACOS)
// A Mac's plugins on Linux (k484_suite_install_bundles): the linker sends every call of update::currentTarget() here.
extern "C" update::Target __wrap__ZN2gl6update13currentTargetEv();
extern "C" update::Target __wrap__ZN2gl6update13currentTargetEv() {
  update::Target t;
  t.os = "macos", t.arch = "aarch64";
  return t;
}
#endif

namespace {

void expect(bool ok, const std::string& name) { expect(ok, name.c_str()); }

std::string read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
void write(const fs::path& p, const std::string& s) {
  fs::create_directories(p.parent_path());
  std::ofstream f(p, std::ios::binary);
  f << s;
}
std::vector<std::string> tree(const fs::path& root) {
  std::vector<std::string> out;
  std::error_code ec;
  if (!fs::exists(root, ec)) return out;
  for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
    if (it->is_regular_file()) out.push_back(fs::relative(it->path(), root).generic_string());
  std::sort(out.begin(), out.end());
  return out;
}
// On a Mac a plugin is a folder (<Name>.clap/Contents/MacOS/<Name>), elsewhere a CLAP is one file. What "the file" of Plasma's
// CLAP is, at its own name or set aside under another; and taking either form away whole.
bool gBundles = false;
fs::path code(const fs::path& plugin) { return gBundles ? plugin / "Contents" / "MacOS" / "Plasma.so" : plugin; }
void drop(const fs::path& p) {
  std::error_code ec;
  fs::remove_all(p, ec);
}
// What is at a place, for a failure's message.
std::string found(const fs::path& p) {
  std::error_code ec;
  const fs::file_status st = fs::symlink_status(p, ec);
  if (!fs::exists(st)) return "nothing there";
  if (fs::is_symlink(st)) return "a link to " + fs::read_symlink(p, ec).u8string();
  if (!fs::is_directory(st)) return "a file: \"" + read(p).substr(0, 40) + "\"";
  std::string s = "a folder:";
  for (const std::string& f : tree(p)) s += " " + f + " \"" + read(p / f).substr(0, 40) + "\"";
  return s;
}
std::string hex(const std::string& s) { return sha256Hex(s.data(), s.size()); }

}  // namespace

int main() {
#if defined(_WIN32)
  return finish();
#else
  const fs::path home = fs::u8path(test::hermeticTestEnv("k484-suite-install"));
  testsrv::Server web;
  platform::setEnv("GRIDLINE_UPDATE_TEST_SERVER", web.base().c_str());
  platform::setEnv("GRIDLINE_SUITE_SYSTEM_DIRS", (home / "system").u8string().c_str());
  suite::Places at = suite::places();
  at.vst3 = (home / "user" / "vst3").u8string();
  at.clap = (home / "user" / "clap").u8string();
  at.au = update::currentTarget().os == "macos" ? (home / "user" / "components").u8string() : std::string();
  if (!at.au.empty()) at.systemAu = {(home / "system" / "components").u8string()};  // (places() of a Linux build has none)
  at.temp = (home / "tmp").u8string();
  const std::string v = "0.8.0";

  // The release: one zip per suite holding every format of this computer, and its lists.
  const suite::download::Machine m = suite::download::machineFor(update::currentTarget());
  gBundles = m.family == "macos";
#if defined(GRIDLINE_TEST_AS_MACOS)
  expect(gBundles, "this run stands in for a Mac");
#endif
  const suite::Member* plasma = suite::findMember("gl.plasma");
  const suite::Member* reverb = suite::findMember("gl.reverb");
  const suite::Member* trim = suite::findMember("gl.minitrim");
  expect(plasma && reverb && trim, "the catalogue has Plasma, Reverb and Trim");
  if (!plasma || !reverb || !trim) return finish();

  // ---- what the picker counts is what it lists: every plugin of both suites, each once
  {
    const std::vector<suite::pick::Row> rows = suite::pick::rows();
    size_t members = 0;
    for (const suite::Suite& su : suite::suites()) members += suite::members(su.id).size();
    std::vector<int> listed(rows.size(), 0);
    size_t inGroups = 0;
    for (const suite::pick::Group& g : suite::pick::groups(rows))
      for (size_t i : g.rows) {
        ++inGroups;
        if (i < rows.size()) ++listed[i];
      }
    expect(rows.size() == members, "the picker's total is every plugin of both suites (" + std::to_string(rows.size()) + ")");
    expect(inGroups == rows.size() && std::all_of(listed.begin(), listed.end(), [](int n) { return n == 1; }),
           "the picker lists exactly the rows it counts, each once");
    expect(suite::pick::countLine(4, static_cast<int>(rows.size()), 137000000, true) ==
               "4 of " + std::to_string(rows.size()) + " plugins  \xC2\xB7  137 MB",
           "the running count: N of the total plugins, then the size");
    expect(suite::pick::countLine(0, 10, 0, true) == "0 of 10 plugins", "no size with nothing ticked");
  }
  std::string listFiles;
  std::vector<std::pair<std::string, std::string>> assets;  // name -> bytes
  for (const char* sid : {"gridline", "mini"}) {
    const suite::Suite* su = suite::findSuite(sid);
    const fs::path zp = home / (std::string("zip-") + sid + ".zip");
    ZipWriter w;
    w.open(zp.u8string());
    std::string members;
    for (const suite::Member* mem : {plasma, reverb, trim}) {
      if (mem->suite != sid) continue;
      for (const std::string& f : suite::download::formatsFor(m)) {
        const std::string root = suite::download::pluginRoot(su->name, m, f, singles::fileName(mem->name));
        const std::string path = f == "clap" && m.family != "macos" ? root : root + "/Contents/" + m.binDir + "/" + singles::fileName(mem->name) + ".so";
        const std::string data = "plugin " + mem->type + " " + f + std::string(5000, 'x');
        w.add(path, std::vector<uint8_t>(data.begin(), data.end()));
        members += std::string(members.empty() ? "" : ",") + "{\"path\":\"" + path + "\",\"size\":" + std::to_string(data.size()) +
                   ",\"sha256\":\"" + hex(data) + "\"}";
      }
    }
    w.close();
    const std::string name = std::string(sid == std::string("mini") ? "Gridline-Suite-Mini-" : "Gridline-Suite-") + v + "-" + m.family + "-all.zip";
    const std::string bytes = read(zp);
    assets.push_back({name, bytes});
    listFiles += std::string(listFiles.empty() ? "" : ",") + "{\"name\":\"" + name + "\",\"product\":\"" + (sid == std::string("mini") ? "mini" : "suite") +
                 "\",\"kind\":\"all\",\"system\":\"" + m.family + "\",\"size\":" + std::to_string(bytes.size()) + ",\"members\":[" + members + "]}";
  }
  const std::string list = "{\"version\":\"" + v + "\",\"files\":[" + listFiles + "]}";
  assets.push_back({"Gridline-" + v + "-downloads.json", list});
  std::string sums;
  for (const auto& [n, b] : assets) sums += hex(b) + "  " + n + "\n";
  assets.push_back({"Gridline-" + v + "-SHA256SUMS", sums});
  update::Release rel;
  rel.tag = "v" + v;
  rel.name = "Gridline " + v;
  for (const auto& [n, b] : assets) {
    update::Asset a;
    a.name = n;
    a.url = web.base() + "/dl/" + n;
    a.size = static_cast<int64_t>(b.size());
    rel.assets.push_back(a);
    testsrv::Route r;
    r.body = b;
    web.set("/dl/" + n, r);
  }
  testsrv::Route rr;
  rr.body = update::releaseJson(rel);
  rr.contentType = "application/json";
  web.set("/releases/tags/v" + v, rr);
  suite::Net net;
  net.fetch = http::fetcher();
  net.range = http::rangeFetcher();
  net.keys.clear();

  // ---- (b) nothing installed, a "yes" from an older settings file: no request, no download
  web.forget();
  std::vector<suite::InstallStatus> st = {suite::installStatus("gridline", at, v), suite::installStatus("mini", at, v)};
  expect(st[0].state == suite::InstallState::NotInstalled && st[1].state == suite::InstallState::NotInstalled, "nothing installed yet");
  expect(suite::startupAction(st, "yes") == suite::StartupAction::None && web.seen().empty(), "a yes with nothing installed: no request, no download");

  // ---- (c) an older one-file copy is set aside, never deleted
  write(fs::u8path(at.vst3) / "Gridline Suite.vst3" / "Contents" / "Resources" / "gridline-suite.txt", "Gridline Suite 0.7.9 1\n");
  write(fs::u8path(at.clap) / "Gridline Suite.clap", "old engine");
  write(fs::u8path(at.clap) / "Gridline Suite-assets" / "gridline-suite.txt", "Gridline Suite 0.7.9 1\n");
  expect(suite::installStatus("gridline", at, v).oldBundles.size() == 2, "the older one-file copies are seen");
  suite::Outcome o = suite::install(net, {{"gridline", "gl.plasma", "clap"}, {"gridline", "gl.reverb", "vst3"}}, at, {}, v);
  expect(o.ok && o.installed.size() == 2, "Plasma (CLAP) and Reverb (VST3) install: " + o.error);
  const fs::path pclap = fs::u8path(at.clap) / "Gridline Suite" / "Plasma.clap";
  expect(fs::exists(pclap), "Plasma.clap is in the suite's folder");
  expect(read(fs::u8path(at.clap) / "Gridline Suite.clap.gridline-old") == "old engine" &&
             fs::exists(fs::u8path(at.clap) / "Gridline Suite-assets.gridline-old" / "gridline-suite.txt") &&
             fs::exists(fs::u8path(at.vst3) / "Gridline Suite.vst3.gridline-old" / "Contents" / "Resources" / "gridline-suite.txt"),
         "the older copies are set aside whole as .gridline-old");
  expect(!fs::exists(fs::u8path(at.clap) / "Gridline Suite.clap") && !fs::exists(fs::u8path(at.vst3) / "Gridline Suite.vst3"),
         "and no longer where hosts load them");
  const std::string backups = read(fs::u8path(at.backups));
  expect(backups.find("Gridline Suite.clap.gridline-old") != std::string::npos && backups.find("Gridline Suite.vst3.gridline-old") != std::string::npos &&
             o.setAside.size() == 3,
         "they are listed in the backups list");
  auto rec = suite::readReceipt(at.receipt);
  expect(rec.size() == 2 && rec[0].version == v && rec[0].path == pclap.u8string(), "the receipt records each file with its version");
  expect(suite::installStatus("gridline", at, v).state == suite::InstallState::Installed, "Gridline Suite: installed");
  // Settings counts plugins too (not files): two plugins, one format each.
  {
    const std::string total = std::to_string(suite::members("gridline").size());
    const std::string line = suite::pick::statusText(suite::installStatus("gridline", at, v));
    expect(line == "2 of " + total + " plugins installed (VST3, CLAP)", "Settings: the suite's plugins installed, and their formats: " + line);
    expect(suite::pick::statusText(suite::installStatus("mini", at, v)) == "none installed", "Settings: none installed");
  }

  // ---- another version's files: Outdated; update brings them to this version
  write(code(pclap), "the older version's file");
  // Folders: files only the older version had. The update takes that version away whole, also inside a plugin's folder.
  const fs::path rvst = fs::u8path(at.vst3) / "Gridline Suite" / "Reverb.vst3";
  const fs::path oldIn[] = {rvst / "Contents" / "Resources" / "only in 0.7.9.txt", pclap / "Contents" / "Resources" / "only in 0.7.9.txt"};
  write(oldIn[0], "old");
  if (gBundles) write(oldIn[1], "old");
  {
    auto r2 = rec;
    for (auto& x : r2) {
      x.version = "0.7.9";
      x.fingerprint = suite::download::fingerprintOf(x.path);  // (as that version wrote it)
    }
    suite::writeReceipt(at.receipt, r2);
  }
  st = {suite::installStatus("gridline", at, v), suite::installStatus("mini", at, v)};
  expect(st[0].state == suite::InstallState::Outdated && suite::startupAction(st, "no") == suite::StartupAction::Update,
         "files from another version: Outdated, updated whatever the answer");
  o = suite::update(net, at, {}, v);
  expect(o.ok && o.setAside.empty() && read(code(pclap)).rfind("plugin gl.plasma clap", 0) == 0 && suite::installStatus("gridline", at, v).state == suite::InstallState::Installed,
         "update brings them back at this version: " + o.error + (o.setAside.empty() ? "" : "; set aside " + o.setAside[0]) + "; Plasma.clap is " + found(pclap));
  expect(!fs::exists(oldIn[0]) && !fs::exists(oldIn[1]) && !fs::exists(fs::u8path(rvst.u8string() + ".gridline-replaced")) &&
             !fs::exists(fs::u8path(pclap.u8string() + ".gridline-replaced")),
         "and leaves nothing of the older ones, also inside a plugin's folder: Reverb.vst3 is " + found(rvst));
  rec = suite::readReceipt(at.receipt);
  expect(rec.size() == 2 && std::all_of(rec.begin(), rec.end(), [&](const suite::Placed& x) { return x.version == v; }), "the receipt is at this version");

  // ---- K-838: an install ended half-way: the older plugin was already moved away, a new one not yet in its place
  {
    const fs::path away = fs::u8path(pclap.u8string() + ".gridline-replaced"), dir = pclap.parent_path();
    const fs::path half = dir / ".gridline-new-Plasma-clap", now = dir / ".gridline-new-Reverb-clap", theirs = dir / "Plasma.clap.bak";
    const std::string whole = read(code(pclap));
    std::error_code ec;
    fs::rename(pclap, away, ec);
    write(half, "half a plugin");
    write(now, "being installed");
    write(theirs, "someone's own");
    fs::last_write_time(half, fs::file_time_type::clock::now() - std::chrono::hours(2), ec);
    expect(!ec && suite::installStatus("gridline", at, v).missing == 1, "an install ended half-way: Plasma.clap is not in its place");
    suite::tidy(at);
    expect(read(code(pclap)) == whole && !fs::exists(away) && suite::installStatus("gridline", at, v).missing == 0, "the next start puts it back");
    expect(!fs::exists(half) && fs::exists(now), "and removes an old half copy, not one made a moment ago");
    expect(read(theirs) == "someone's own", "and no file of another name");
    write(away, "the one before");
    suite::tidy(at);
    expect(read(code(pclap)) == whole && !fs::exists(away), "a replaced one that stayed goes when the new one is in its place");
    fs::remove(now, ec);
    fs::remove(theirs, ec);
    if (!at.au.empty()) {  // among other makers' Audio Units
      const fs::path comps = fs::u8path(at.au), ours = comps / "Gridline Reverb.component.gridline-replaced", other = comps / "Reverb.component.gridline-replaced";
      write(ours, "unit");
      write(other, "another maker's");
      suite::tidy(at);
      expect(read(comps / "Gridline Reverb.component") == "unit" && read(other) == "another maker's", "in Components only Gridline's own names are touched");
      fs::remove_all(comps, ec);
    }
  }

  // ---- a file deleted by hand: removed, not brought back by itself
  {
    drop(pclap);
    const suite::InstallStatus one = suite::installStatus("gridline", at, v);
    expect(one.state == suite::InstallState::Installed && one.placed.size() == 1 && one.placed[0].type == "gl.reverb" && one.missing == 1,
           "a plugin deleted by hand is no longer installed; the other one is");
    expect(suite::startupAction({one}, "yes") == suite::StartupAction::None, "the next start does not download it again");
    const std::string line = suite::pick::statusText(one);
    expect(line == "1 of " + std::to_string(suite::members("gridline").size()) + " plugins installed (VST3)", "Settings counts what is there: " + line);
    web.forget();
    o = suite::update(net, at, {}, v);
    expect(o.ok && !fs::exists(pclap) && web.seen().empty(), "Update leaves it deleted, without a request");
    // Another version of Gridline updates the other one only.
    auto older = suite::readReceipt(at.receipt);
    for (auto& x : older) x.version = "0.7.9";
    suite::writeReceipt(at.receipt, older);
    o = suite::update(net, at, {}, v);
    expect(o.ok && o.installed.size() == 1 && !fs::exists(pclap), "a newer Gridline updates the one that is there, not the deleted one: " + o.error);
    // Every one deleted: nothing installed, and still nothing by itself.
    const fs::path pvst3 = fs::u8path(at.vst3) / "Gridline Suite" / "Reverb.vst3";
    fs::rename(pvst3, home / "away.vst3");
    const suite::InstallStatus none = suite::installStatus("gridline", at, v);
    expect(none.state == suite::InstallState::NotInstalled && suite::startupAction({none}, "yes") == suite::StartupAction::None,
           "every plugin deleted: none installed, and nothing is downloaded");
    fs::rename(home / "away.vst3", pvst3);  // (a plug-in folder on a drive that was away)
    expect(suite::installStatus("gridline", at, v).state == suite::InstallState::Installed, "a file that comes back is installed again");
    o = suite::install(net, {{"gridline", "gl.plasma", "clap"}}, at, {}, v);
    expect(o.ok && fs::exists(pclap) && suite::installStatus("gridline", at, v).placed.size() == 2 && suite::installStatus("gridline", at, v).missing == 0,
           "ticked again in the picker, it is installed again: " + o.error);
  }

  // ---- a plugin this version no longer has: it stays as it is, and does not stop the others' update
  {
    auto lines = suite::readReceipt(at.receipt);
    for (auto& x : lines) x.version = "0.7.9";
    const fs::path gone = fs::u8path(at.clap) / "Gridline Suite" / "Retired.clap";
    write(gone, "a plugin of 0.7.9");
    lines.push_back({"0.7.9", "gridline", "gl.retired", "clap", gone.u8string(), suite::download::fingerprintOf(gone.u8string())});
    suite::writeReceipt(at.receipt, lines);
    o = suite::update(net, at, {}, v);
    expect(o.ok && o.installed.size() == 2 && read(gone) == "a plugin of 0.7.9", "the others are updated, the retired one stays: " + o.error);
    const suite::InstallStatus s2 = suite::installStatus("gridline", at, v);
    expect(s2.state == suite::InstallState::Installed && s2.placed.size() == 3 && suite::startupAction({s2}, "yes") == suite::StartupAction::None,
           "nor does every start try again");
    o = suite::remove({{"gridline", "gl.retired", "clap"}}, at);
    expect(o.ok && o.removed.size() == 1 && !fs::exists(gone), "it can still be removed");
  }

  // ---- the picker: new ones are in place before unticked ones go
  {
    const std::vector<suite::Choice> add = {{"gridline", "gl.keys", "clap"}}, drop = {{"gridline", "gl.plasma", "clap"}};
    suite::Net offline = net;
    offline.fetch = [](const std::string&) {
      update::HttpResult r;
      r.error = "no network";
      return r;
    };
    o = suite::change(offline, add, drop, at, {}, v);
    expect(!o.ok && o.removed.empty() && fs::exists(pclap), "a download that fails removes nothing: " + o.error);
    o = suite::change(offline, {}, drop, at, {}, v);
    expect(o.ok && o.removed.size() == 1 && !fs::exists(pclap), "only unticking needs no network: " + o.error);
    o = suite::change(net, {{"gridline", "gl.plasma", "clap"}}, {{"gridline", "gl.reverb", "vst3"}}, at, {}, v);
    expect(o.ok && o.installed.size() == 1 && o.removed.size() == 1 && fs::exists(pclap), "both: one in, one out: " + o.error);
    o = suite::change(net, {{"gridline", "gl.reverb", "vst3"}}, {}, at, {}, v);
    expect(o.ok && suite::readReceipt(at.receipt).size() == 2, "and back as it was");
  }

  // ---- (d) a package's copies in the system folders: SystemInstalled, never touched
  const fs::path sysTrim = home / "system" / "clap" / "Gridline Suite Mini" / "Trim.clap";
  const fs::path sysOld = home / "system" / "vst3" / "Gridline Suite Mini.vst3" / "Contents" / "x.so";
  write(sysTrim, "package's trim");
  write(sysOld, "package's old suite");
  const auto mini = suite::installStatus("mini", at, v);
  expect(mini.state == suite::InstallState::SystemInstalled && mini.system.size() == 2 && mini.oldBundles.empty(),
         "Suite Mini from a package: SystemInstalled (its old one-file suite there too), nothing of this user's");
  o = suite::install(net, {{"mini", "gl.minitrim", "vst3"}}, at, {}, v);
  expect(o.ok && read(sysTrim) == "package's trim" && read(sysOld) == "package's old suite", "installing for this user leaves the system's copies alone: " + o.error);
  o = suite::remove({}, at);
  expect(o.ok && read(sysTrim) == "package's trim" && read(sysOld) == "package's old suite", "removing leaves them alone too");

  // ---- remove: exactly what was installed, the backups stay
  expect(tree(fs::u8path(at.clap)) == std::vector<std::string>{"Gridline Suite-assets.gridline-old/gridline-suite.txt", "Gridline Suite.clap.gridline-old"},
         "remove takes exactly the installed files and the emptied suite folders; the set-aside copies stay");
  expect(suite::readReceipt(at.receipt).empty(), "the receipt is empty");
  // ---- Remove deletes only what the receipt proves to be Gridline's
  // Every line below carries the right fingerprint of what is at its path, so only the place decides.
  const auto lineOf = [&](const char* type, const char* fmt, const fs::path& path) {
    return suite::Placed{v, "gridline", type, fmt, path.u8string(), suite::download::fingerprintOf(path.u8string())};
  };
  const fs::path folder = fs::u8path(at.clap) / "Gridline Suite";
  const fs::path outside = home / "elsewhere" / "keep.clap";
  const fs::path theirs = fs::u8path(at.clap) / "Someone Else.clap";
  const fs::path maker = fs::u8path(at.vst3) / "Another Maker";
  const fs::path nested = maker / "Synth.vst3" / "Contents" / "x.so";
  const fs::path aside = fs::u8path(at.clap) / "Gridline Suite.clap.gridline-old";
  const fs::path notes = folder / "notes.txt";
  const fs::path oneFile = folder / "Gridline Suite.clap";  // (as an older all-plugins zip had it)
  for (const fs::path& f : {outside, theirs, nested, notes, oneFile}) write(f, "keep");
  suite::writeReceipt(at.receipt, {lineOf("gl.plasma", "clap", outside), lineOf("gl.plasma", "clap", theirs), lineOf("gl.reverb", "vst3", maker / "Synth.vst3"),
                                   lineOf("gl.reverb", "vst3", maker), lineOf("gl.plasma", "clap", aside), lineOf("gl.plasma", "clap", folder),
                                   lineOf("gl.plasma", "clap", notes), lineOf("gl.plasma", "clap", oneFile),
                                   lineOf("gl.plasma", "clap", folder / ".." / "Someone Else.clap"),
                                   lineOf("gl.plasma", "clap", folder / ".." / "Gridline Suite" / "Gridline Suite.clap")});
  expect(suite::installStatus("gridline", at, v).placed.empty(), "lines that name no place of Gridline's are not installed plugins");
  o = suite::remove({}, at);
  expect(read(outside) == "keep", "a receipt path outside the plug-in folders is never deleted");
  expect(read(theirs) == "keep", "nor another maker's plugin, also by a path with ..");
  expect(read(nested) == "keep", "nor one in its maker's folder");
  expect(read(aside) == "old engine", "nor a set-aside copy");
  expect(read(notes) == "keep", "nor another file in the suite's folder");
  expect(read(oneFile) == "keep", "nor an older one-file copy there");
  expect(o.removed.empty() && o.kept.size() == 10, "Remove says which it left alone (" + std::to_string(o.kept.size()) + ")");
  fs::remove(notes);
  fs::remove(oneFile);

  // A file with Gridline's name that is not the one Gridline put there: another maker's, or changed since.
  const auto place = [&] { return suite::install(net, {{"gridline", "gl.plasma", "clap"}, {"gridline", "gl.reverb", "vst3"}}, at, {}, v); };
  const fs::path rvst3 = fs::u8path(at.vst3) / "Gridline Suite" / "Reverb.vst3";
  o = place();
  rec = suite::readReceipt(at.receipt);
  expect(o.ok && rec.size() == 2 && !rec[0].fingerprint.empty() && rec[0].fingerprint == suite::download::fingerprintOf(rec[0].path) &&
             rec[1].fingerprint == suite::download::fingerprintOf(rec[1].path) && rec[0].fingerprint != rec[1].fingerprint,
         "the receipt's fingerprints, from the release's list, are the placed files' own");
  write(code(pclap), "another maker's plugin");
  write(rvst3 / "Contents" / "Resources" / "my.preset", "the person's");
  o = suite::remove({}, at);
  expect(read(code(pclap)) == "another maker's plugin", "another maker's file under Gridline's name is left alone");
  expect(read(rvst3 / "Contents" / "Resources" / "my.preset") == "the person's", "a bundle holding a file of the person's is left alone, whole");
  expect(o.kept.size() == 2 && o.removed.empty(), "and Remove says so");
  drop(pclap);
  fs::remove_all(rvst3);

  // Installing where something else already is: only a file the receipt proves is replaced, any other is
  // set aside (numbered, never over an earlier one) and named.
  {
    const auto old = [&](const char* n) { return fs::u8path(pclap.u8string() + ".gridline-old" + n); };
    suite::writeReceipt(at.receipt, {});
    write(code(pclap), "another maker's plugin");
    write(rvst3 / "Contents" / "their.so", "another maker's bundle");
    o = place();
    const auto named = [&](const fs::path& f) { return std::find(o.setAside.begin(), o.setAside.end(), f.u8string()) != o.setAside.end(); };
    expect(o.ok && read(code(old(""))) == "another maker's plugin" && read(code(pclap)).rfind("plugin gl.plasma clap", 0) == 0, "a file no receipt lists is set aside, then Plasma installed: " + o.error);
    expect(read(fs::u8path(rvst3.u8string() + ".gridline-old") / "Contents" / "their.so") == "another maker's bundle" && !fs::exists(rvst3 / "Contents" / "their.so"),
           "a bundle too, whole");
    expect(o.setAside.size() == 2 && named(old("")) && read(fs::u8path(at.backups)).find(old("").u8string()) != std::string::npos, "the result and the backups list name them");
    write(code(pclap), "changed since");
    o = place();
    expect(o.ok && read(code(old("-2"))) == "changed since" && read(code(old(""))) == "another maker's plugin" && o.setAside.size() == 1 && named(old("-2")),
           "one changed since it was placed: set aside under the next number, the earlier copy untouched");
    write(code(pclap), "changed again");
    o = place();
    expect(o.ok && read(code(old("-3"))) == "changed again" && read(code(old("-2"))) == "changed since", "and the next");
    o = place();
    expect(o.ok && o.setAside.empty() && !fs::exists(old("-4")), "Gridline's own file is replaced as before, nothing set aside");
    // The move into place fails (here: the unpacked file is gone): what was there is back under its own
    // name, and neither the result nor the backups list says it was set aside.
    write(code(pclap), "still theirs");
    const std::string listed = read(fs::u8path(at.backups));
    suite::download::Options broken;
    broken.placing = [&](size_t, const std::string&, std::string*) {
      std::error_code e;
      fs::remove_all(fs::u8path(at.temp), e);
      return true;
    };
    o = suite::install(net, {{"gridline", "gl.plasma", "clap"}}, at, broken, v);
    expect(!o.ok && !o.error.empty() && read(code(pclap)) == "still theirs", "a move that fails puts the other plugin back: " + o.error);
    expect(o.setAside.empty() && !fs::exists(old("-4")) && read(fs::u8path(at.backups)) == listed, "and nothing says it was set aside");
    drop(pclap);
    o = place();
    const std::string good = read(code(pclap));
    o = suite::install(net, {{"gridline", "gl.plasma", "clap"}}, at, broken, v);
    expect(!o.ok && read(code(pclap)) == good, "nor does it lose Gridline's own: " + o.error);
    // A link in the plugin's place: the link moves aside, what it leads to stays.
    std::error_code ec;
    drop(pclap);
    write(home / "elsewhere" / "linked.clap", "theirs");
    fs::create_symlink(home / "elsewhere" / "linked.clap", pclap, ec);
    o = place();
    expect(!ec && o.ok && fs::is_symlink(old("-4")) && read(home / "elsewhere" / "linked.clap") == "theirs" && !fs::is_symlink(pclap), "a link there is set aside as a link");
    o = suite::remove({}, at);
    expect(o.ok && o.removed.size() == 2 && fs::exists(old("-3")), "Remove leaves the set-aside copies");
    for (const char* n : {"", "-2", "-3", "-4"}) drop(old(n));
    fs::remove_all(fs::u8path(rvst3.u8string() + ".gridline-old"));
  }

  // Audio Units lie directly in Components ("Gridline Plasma.component"): seen, and only Gridline's own removed.
  {
    suite::Places mac = at;
    mac.au = (home / "user" / "au").u8string();
    mac.systemAu = {(home / "system" / "au").u8string()};
    mac.receipt = (home / "au-receipt.txt").u8string();
    const fs::path dir = fs::u8path(mac.au);
    const auto put = [&](const char* name) {
      write(dir / name / "Contents" / "MacOS" / "x", name);
      return dir / name;
    };
    const fs::path mine = put("Gridline Plasma.component"), older = put("Gridline Suite Mini.component"), app = put("Gridline.component"),
                   other = put("Someone Else.component"), inside = put("Gridline Suite/Plasma.component");
    write(home / "system" / "au" / "Gridline Trim.component" / "Contents" / "x", "package's");
    write(home / "system" / "au" / "Gridline.component" / "Contents" / "x", "the app's");
    expect(suite::installStatus("gridline", mac, v).unlisted == std::vector<std::string>{mine.u8string()}, "Audio Units: a plugin no list knows is seen by its place");
    suite::writeReceipt(mac.receipt, {lineOf("gl.plasma", "component", mine), lineOf("gl.plasma", "component", older), lineOf("gl.plasma", "component", app),
                                      lineOf("gl.plasma", "component", other), lineOf("gl.plasma", "component", inside), lineOf("gl.plasma", "component", dir)});
    expect(suite::installStatus("gridline", mac, v).placed.size() == 2, "Audio Units: two lines name a place of Gridline's (today's, and the suite's folder as earlier builds had it)");
    const suite::InstallStatus sm = suite::installStatus("mini", mac, v);
    expect(std::count(sm.system.begin(), sm.system.end(), (home / "system" / "au" / "Gridline Trim.component").u8string()) == 1 &&
               std::none_of(sm.system.begin(), sm.system.end(), [](const std::string& p) { return p.find("Gridline.component") != std::string::npos; }),
           "Audio Units: a package's plugin for all users is seen, the app's own is none");
    expect(sm.oldBundles.size() == 1 && sm.oldBundles[0] == older.u8string(), "Audio Units: the older one-file suite is still told apart");
    o = suite::remove({}, mac);
    expect(o.removed == std::vector<std::string>{mine.u8string(), inside.u8string()} && !fs::exists(mine) && !fs::exists(inside) && fs::exists(older) && fs::exists(app) && fs::exists(other),
           "Audio Units: Remove takes those two and nothing else");
    // A damaged list with only Audio Units there: Settings' button opens the folder they are in.
    {
      const fs::path alone = put("Gridline Plasma.component");
      suite::Places only = mac;
      only.vst3 = (home / "none" / "vst3").u8string();
      only.clap = (home / "none" / "clap").u8string();
      write(fs::u8path(mac.receipt), "damaged\n");
      std::string shown;
      const std::string says = suite::pick::leftText({suite::installStatus("gridline", only, v)}, only, &shown);
      expect(says.find("damaged") != std::string::npos && shown == dir.u8string(), "Audio Units: a damaged list offers their folder: " + shown);
      fs::remove_all(alone);
    }
    fs::remove_all(home / "system" / "au");
    fs::remove_all(dir);
  }

  // What Settings says about them: the names the files had, at most three, and their folder.
  {
    std::string folder;
    expect(suite::pick::asideText({}, &folder).empty() && folder.empty(), "nothing set aside: nothing said");
    std::string t = suite::pick::asideText({"/p/CLAP/Gridline Suite/Plasma.clap.gridline-old-2"}, &folder);
    expect(t.size() > 13 && t.substr(t.size() - 13) == ": Plasma.clap" && folder == "/p/CLAP/Gridline Suite", "one: its own name, without the ending: " + t);
    expect(t.find("this file, so it kept it ") != std::string::npos, "one: in the singular");
    t = suite::pick::asideText({"/p/A.vst3.gridline-old", "/p/B.vst3.gridline-old", "/p/C.clap.gridline-old", "/p/D.clap.gridline-old", "/p/E.clap.gridline-old"}, nullptr);
    expect(t.find("A.vst3, B.vst3, C.clap and 2 more") != std::string::npos && t.find("D.clap") == std::string::npos, "five: three names and how many more: " + t);
    expect(t.find("these files, so it kept them ") != std::string::npos, "five: in the plural");
  }

  // Links: one leading out of the plug-in folder is not followed; the plug-in folder itself may be reached through one.
  {
    std::error_code ec;
    const fs::path away = home / "away";
    write(away / "Plasma.clap", "keep");
    fs::remove_all(folder, ec);
    fs::create_directory_symlink(away, folder, ec);
    suite::writeReceipt(at.receipt, {lineOf("gl.plasma", "clap", pclap)});
    o = suite::remove({}, at);
    expect(!ec && read(away / "Plasma.clap") == "keep" && o.kept.size() == 1, "a suite folder that is a link out of the plug-in folder: nothing deleted there");
    fs::remove(folder, ec);
    write(theirs, "keep");
    fs::create_directories(folder);
    fs::create_symlink(theirs, pclap, ec);
    auto l = lineOf("gl.plasma", "clap", theirs);
    l.path = pclap.u8string();
    suite::writeReceipt(at.receipt, {l});
    o = suite::remove({}, at);
    expect(!ec && read(theirs) == "keep" && fs::is_symlink(pclap) && o.kept.size() == 1, "a link in the plugin's place is left alone, and what it leads to");
    drop(pclap);
    write(code(pclap), "ours");
    fs::create_directory_symlink(home / "user", home / "linked", ec);
    suite::writeReceipt(at.receipt, {lineOf("gl.plasma", "clap", home / "linked" / "clap" / "Gridline Suite" / "Plasma.clap")});
    o = suite::remove({}, at);
    expect(!ec && o.ok && !fs::exists(pclap), "a receipt path through a link to the same plug-in folder is removed");
    fs::remove(home / "linked", ec);
  }

  // A receipt that is cut off anywhere, changed, or gone: nothing is deleted, and Remove says why.
  {
    o = place();
    const std::string whole = read(fs::u8path(at.receipt));
    bool dmg = true;
    expect(o.ok && suite::readReceipt(at.receipt, &dmg).size() == 2 && !dmg, "a whole receipt is not damaged");
    size_t cuts = 0, told = 0;
    for (size_t n = 0; n < whole.size(); ++n) {
      write(fs::u8path(at.receipt), whole.substr(0, n));
      o = suite::remove({}, at);
      ++cuts;
      if (!o.ok && o.error == suite::kReceiptDamaged && o.removed.empty() && fs::exists(pclap) && fs::exists(rvst3)) ++told;
    }
    expect(cuts > 200 && told == cuts, "cut off after any byte: nothing deleted, and said (" + std::to_string(told) + " of " + std::to_string(cuts) + ")");
    std::string shortLine = whole;
    shortLine.erase(shortLine.find("gl.reverb\t"), 10);
    write(fs::u8path(at.receipt), shortLine);
    o = suite::remove({}, at);
    expect(!o.ok && o.error == suite::kReceiptDamaged && fs::exists(pclap), "a line with a part missing: the same");
    std::string shown;
    const auto note = [&] { shown.clear(); return suite::pick::leftText({suite::installStatus("gridline", at, v), suite::installStatus("mini", at, v)}, at, &shown); };
    expect(suite::installStatus("gridline", at, v).receiptDamaged && note().find("damaged") != std::string::npos && shown == rvst3.parent_path().u8string(),
           "Settings says the list is damaged and offers the folder: " + shown);
    expect(suite::pick::statusText(suite::installStatus("gridline", at, v)) == "not known" && suite::pick::statusText(suite::installStatus("mini", at, v)) == "not known",
           "and does not say how many are installed: that is not known");
    fs::remove(fs::u8path(at.receipt));
    expect(suite::installStatus("gridline", at, v).unlisted.size() == 2 && note().find("no list") != std::string::npos && shown == rvst3.parent_path().u8string(),
           "with no list it says so and offers the folder: " + shown);
    o = suite::remove({}, at);
    expect(!o.ok && o.error == suite::kReceiptMissing && fs::exists(pclap) && fs::exists(rvst3), "no receipt: nothing deleted, and said");
    // The next install makes the receipt whole again; the damaged one is kept beside it.
    write(fs::u8path(at.receipt), shortLine);
    o = place();
    expect(o.ok && suite::readReceipt(at.receipt, &dmg).size() == 2 && !dmg && read(fs::u8path(at.receipt + ".damaged")) == shortLine,
           "installing again writes a whole receipt and keeps the damaged one: " + o.error);
    write(fs::u8path(at.receipt), "damaged again\n");
    o = place();
    expect(o.ok && read(fs::u8path(at.receipt + ".damaged")) == shortLine && read(fs::u8path(at.receipt + ".damaged-2")) == "damaged again\n",
           "a second damaged one does not replace the first");
    // Reverb's line could not be read, and only Plasma was installed again: Settings names the leftover.
    expect(note().empty() && shown.empty(), "with every file on the new list, Settings has nothing to say");
    write(fs::u8path(at.receipt), shortLine);
    o = suite::install(net, {{"gridline", "gl.plasma", "clap"}}, at, {}, v);
    {
      const auto st = suite::installStatus("gridline", at, v);
      expect(o.ok && st.placed.size() == 1 && st.unlisted.size() == 1 && st.unlisted[0] == rvst3.u8string(), "a file whose line was lost is on no list");
      expect(note().find("not on Gridline's list") != std::string::npos && shown == rvst3.parent_path().u8string(), "Settings says so and offers its folder: " + shown);
    }
    o = suite::remove({}, at);
    expect(o.ok && o.removed.size() == 1 && fs::exists(rvst3) && !note().empty(), "Remove leaves it");
    write(fs::u8path(at.receipt), whole);
    write(code(pclap), "gone");  // (its line is there again; only Reverb's file is Gridline's own)
    o = place();
    o = suite::remove({}, at);
    expect(o.ok && o.removed.size() == 2 && !fs::exists(pclap) && !fs::exists(rvst3), "and Remove works again");
    expect(note().empty() && shown.empty(), "then Settings has nothing to say");
    fs::remove(fs::u8path(at.receipt));
    expect(note().empty(), "nor on a computer where nothing was ever installed");
  }

  // ---- a move that fails part-way: the plugins already placed are on the receipt, so Remove finds them
  {
    std::error_code ec;
    fs::remove_all(fs::u8path(at.vst3) / "Gridline Suite", ec);
    write(fs::u8path(at.vst3) / "Gridline Suite", "a file where the suite's folder belongs");
    suite::writeReceipt(at.receipt, {});
    o = place();
    bool dmg = true;
    rec = suite::readReceipt(at.receipt, &dmg);
    expect(!o.ok && fs::exists(pclap), "Plasma is placed, Reverb is not: " + o.error);
    expect(rec.size() == 1 && !dmg && rec[0].type == "gl.plasma" && rec[0].path == pclap.u8string(), "the receipt has the plugin that was placed, and only it");
    expect(o.installed.size() == 1, "and the outcome names it");
    fs::remove(fs::u8path(at.vst3) / "Gridline Suite", ec);
    o = suite::remove({}, at);
    expect(o.ok && !fs::exists(pclap), "Remove takes it away again");
    // A receipt that cannot be written: nothing is placed at all.
    suite::Places no = at;
    no.receipt = (outside / "receipt.txt").u8string();  // (its folder is a file)
    o = suite::install(net, {{"gridline", "gl.plasma", "clap"}}, no, {}, v);
    expect(!o.ok && o.installed.empty() && !fs::exists(pclap), "a receipt that cannot be written stops the install before anything is placed: " + o.error);
  }

  // Both suites' Audio Units share one folder: every name once, in small letters too (a Mac's disk does not tell them apart).
  {
    std::vector<std::string> names;
    for (const suite::Suite& su : suite::suites()) {
      names.push_back(std::string(su.name) + ".component");
      for (const suite::Member& mem : suite::members(su.id)) names.push_back(suite::download::placeIn(su.name, "component", singles::fileName(mem.name)));
    }
    for (std::string& n : names)
      for (char& c : n) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    std::sort(names.begin(), names.end());
    const auto twice = std::adjacent_find(names.begin(), names.end());
    expect(names.size() > 100 && twice == names.end(), "every Audio Unit has a file name of its own (" + std::to_string(names.size()) + "): " + (twice == names.end() ? "" : *twice));
  }
  // ---- Audio Units (a Mac): straight in Components under Gridline's name, beside other makers' files
  if (!at.au.empty()) {
    const fs::path comps = fs::u8path(at.au), unit = comps / "Gridline Plasma.component", inner = unit / "Contents" / "MacOS" / "Plasma.so";
    const fs::path other = comps / "Gridline Helper.component", plain = comps / "Plasma.component";  // (not ours)
    write(other / "Contents" / "x", "keep"), write(plain / "Contents" / "x", "keep");
    suite::writeReceipt(at.receipt, {});
    const std::vector<suite::Choice> pick = {{"gridline", "gl.plasma", "component"}, {"mini", "gl.minitrim", "component"}};
    o = suite::install(net, pick, at, {}, v);
    expect(o.ok && o.setAside.empty() && read(inner).rfind("plugin gl.plasma component", 0) == 0 && fs::exists(comps / "Gridline Trim.component") &&
               !fs::exists(comps / "Gridline Suite") && !fs::exists(comps / "Gridline Suite Mini"),
           "Audio Units go straight into Components as \"Gridline <name>.component\": " + o.error + "; " + found(unit));
    expect(suite::installStatus("gridline", at, v).placed.size() == 1 && suite::installStatus("mini", at, v).placed.size() == 1, "and count as installed");
    // An earlier Gridline had them in the suite's folder: the update moves them.
    const fs::path before = comps / "Gridline Suite" / "Plasma.component";
    fs::create_directories(before.parent_path());
    fs::rename(unit, before);
    auto lines = suite::readReceipt(at.receipt);
    for (auto& x : lines) {
      x.version = "0.7.9";
      if (x.type == "gl.plasma") x.path = before.u8string();
    }
    suite::writeReceipt(at.receipt, lines);
    expect(suite::installStatus("gridline", at, v).state == suite::InstallState::Outdated, "one in the suite's folder is still known as Gridline's");
    o = suite::update(net, at, {}, v);
    expect(o.ok && o.setAside.empty() && fs::exists(inner) && !fs::exists(before) && suite::readReceipt(at.receipt).size() == 2, "and an update leaves only the one straight in Components: " + o.error);
    // Another file under a "Gridline ..." name, a suite's own name, another maker's: no receipt line makes them Gridline's.
    const std::string good = read(fs::u8path(at.receipt));
    write(comps / "Gridline Suite.component" / "Contents" / "x", "keep");
    suite::writeReceipt(at.receipt, {lineOf("gl.plasma", "component", other), lineOf("gl.plasma", "component", plain), lineOf("gl.retired", "component", comps / "Gridline Suite.component"),
                                     lineOf("gl.retired", "component", plain)});
    o = suite::remove({}, at);
    expect(o.removed.empty() && o.kept.size() == 4 && read(other / "Contents" / "x") == "keep" && read(plain / "Contents" / "x") == "keep", "a damaged line does not reach another file there");
    drop(comps / "Gridline Suite.component");
    fs::remove(fs::u8path(at.receipt));
    const auto lost = suite::installStatus("gridline", at, v).unlisted;
    expect(lost.size() == 1 && lost[0] == unit.u8string(), "with no list, Settings still finds them");
    write(fs::u8path(at.receipt), good);
    o = suite::remove({}, at);
    expect(o.ok && o.removed.size() == 2 && !fs::exists(unit) && !fs::exists(comps / "Gridline Trim.component") && !fs::exists(comps / "Gridline Suite") &&
               read(other / "Contents" / "x") == "keep" && read(plain / "Contents" / "x") == "keep",
           "Remove takes exactly them");
    write(home / "system" / "components" / "Gridline Plasma.component" / "Contents" / "x", "the installer's");
    const auto sys = suite::installStatus("gridline", at, v);
    expect(sys.state == suite::InstallState::SystemInstalled && sys.system.size() == 1, "the installer's Audio Units, under the same name, are seen as installed for all users");
  }

  // ---- a version with no release
  testsrv::Route missing;
  missing.status = 404;
  web.set("/releases/tags/v9.9.9", missing);
  update::Release none;
  std::string err;
  expect(!suite::findRelease(net.fetch, "9.9.9", none, &err) && err.find("no release") != std::string::npos, "a version with no release says so: " + err);
  platform::setEnv("GRIDLINE_UPDATE_TEST_SERVER", "");
  platform::setEnv("GRIDLINE_SUITE_SYSTEM_DIRS", "");
  return finish();
#endif
}
