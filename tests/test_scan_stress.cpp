// K-73: plugin scans of a big collection (a report: Windows 10, 1836 plugins in VST2, VST3 and CLAP).
// Fake plugin files in temp folders and a stand-in scanner child (fake_plugin_scanner, argv[1]); the
// computer's own plugins are never scanned. Runs on every system (the scanner is a program, not a script).
//   1. a shell (a plugin file holding many plugins) that takes longer than the timeout is still scanned,
//      since it shows progress; a hung plugin is given up after the timeout;
//   2. VST3 folders are searched like the others: each real folder once (symlink loops), names in any
//      case, and the search stops on quit;
//   3. Windows DLLs that cannot be plugins (32-bit in a 64-bit Gridline, the DLLs plugins need) are told
//      without loading them (the PE check, tested on built files everywhere);
//   4. a first scan of 1836 plugins across the three formats ends by itself, with the hung, crashed and
//      broken ones blacklisted, while what the interface reads every frame stays quick.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <time.h>
#endif

#include "Check.h"
#include "Hermetic.h"
#include "core/Platform.h"
#include "host/HostedPlugins.h"
#include "host/PluginGroups.h"
#include "host/PluginPrefs.h"
#include "host/PluginScan.h"
#include "host/vst3/Vst3Module.h"

using namespace gl;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

std::string gScanner;

double since(Clock::time_point t0) { return std::chrono::duration<double>(Clock::now() - t0).count(); }

// The CPU time this thread has used, in seconds: the work it did, not the time the system kept it
// waiting (a busy machine launching hundreds of scanner processes stops the reading thread now and then).
double threadCpu() {
#if defined(_WIN32)
  FILETIME c, e, k, u;
  if (!GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u)) return 0;
  auto sec = [](const FILETIME& t) { return static_cast<double>((static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime) * 1e-7; };
  return sec(k) + sec(u);
#else
  timespec ts{};
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return 0;
  return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
#endif
}

void touch(const fs::path& p) {
  fs::create_directories(p.parent_path());
  std::ofstream(p) << "fake";
}

#if defined(_WIN32)
// A minimal 64-bit DLL exporting `entry` (writePe, below).
void writeDll(const fs::path& p, const char* entry);
#endif

// A plugin of `format` as its search finds it: a bundle folder (VST3 everywhere; CLAP and VST2 on
// macOS) or a file.
fs::path fakePlugin(const fs::path& dir, const std::string& name, const std::string& format) {
#if defined(__APPLE__)
  const bool bundle = true;
  const std::string vst2 = ".vst";
#elif defined(_WIN32)
  const bool bundle = format == "vst3";
  const std::string vst2 = ".dll";
#else
  const bool bundle = format == "vst3";
  const std::string vst2 = ".so";
#endif
  const fs::path p = dir / (name + (format == "vst3" ? ".vst3" : format == "clap" ? ".clap" : vst2));
  if (bundle) fs::create_directories(p / "Contents");
#if defined(_WIN32)
  else writeDll(p, format == "vst2" ? "VSTPluginMain" : "clap_entry");  // passes the DLL check, then the stand-in scanner answers
#else
  else touch(p);
#endif
  return p;
}

// ---- 1. shells and hung plugins
void testShellAndHang(const std::string& dir) {
  const fs::path d = fs::path(dir) / "shell";
  const fs::path shell = fakePlugin(d, "bigshell", "clap"), hang = fakePlugin(d, "hangs", "clap");
  auto t0 = Clock::now();
  const host::ScanResult r = host::scanIsolated(gScanner, "clap", shell.generic_string(), 2.0);
  const double took = since(t0);
  std::printf("shell: ok %d, %zu plugins in %.1f s (timeout 2 s), error '%s'\n", r.ok ? 1 : 0, r.classes.size(), took, r.error.c_str());
  expect(r.ok && r.classes.size() == 120, "shell: a plugin file of 120 plugins that takes longer than the timeout is scanned (it shows progress)");
  expect(took > 2.0, "shell: (the shell did take longer than the timeout)");
  t0 = Clock::now();
  const host::ScanResult h = host::scanIsolated(gScanner, "clap", hang.generic_string(), 2.0);
  const double hungFor = since(t0);
  std::printf("hang: ok %d after %.1f s, error '%s'\n", h.ok ? 1 : 0, hungFor, h.error.c_str());
  expect(!h.ok && h.error.find("timed out") != std::string::npos && hungFor < 6, "hang: a plugin that never answers is given up after the timeout");
  std::error_code ec;
  int left = 0;
  for (fs::directory_iterator it(fs::temp_directory_path(ec), ec), end; !ec && it != end; it.increment(ec))
    left += it->path().filename().string().rfind("gridline-plugin-scan-", 0) == 0 ? 1 : 0;
  expect(left == 0, "shell: the scanner's result and progress files are removed");
}

void onlyFolders(const std::map<std::string, std::vector<std::string>>& folders);

// ---- K-267: plugins that misbehave after their scan is done, and the retry of a failed one
void testAfterResult(const std::string& dir) {
  const fs::path d = fs::path(dir) / "after";
  const fs::path linger = fakePlugin(d, "linger", "clap"), crash = fakePlugin(d, "exitcrash", "clap");
  auto t0 = Clock::now();
  host::ScanReport rep;
  host::ScanResult r = host::scanIsolated(gScanner, "clap", linger.generic_string(), 20.0, nullptr, &rep);
  double took = since(t0);
  std::printf("linger: ok %d after %.1f s, note '%s'\n", r.ok ? 1 : 0, took, rep.note.c_str());
  expect(r.ok && r.classes.size() == 1 && took < 10, "after result: a plugin that never lets its scan end is listed (its result counts)");
  expect(!rep.note.empty(), "after result: the scan report says the process did not end");
  r = host::scanIsolated(gScanner, "clap", crash.generic_string(), 20.0, nullptr, &rep);
  std::printf("exitcrash: ok %d, exit '%s', note '%s'\n", r.ok ? 1 : 0, rep.exit.c_str(), rep.note.c_str());
  expect(r.ok && r.classes.size() == 1 && rep.note.find("crashed") != std::string::npos,
         "after result: a plugin that crashes while its process ends is listed, the crash noted");
}

void testRetry(const std::string& dir) {
  const fs::path root = fs::path(dir) / "retry";
  for (int i = 0; i < 6; ++i) fakePlugin(root / "plugins", "plug" + std::to_string(i), "clap");
  const fs::path once = fakePlugin(root / "plugins", "once", "clap");
  fakePlugin(root / "plugins", "crash", "clap");
  host::initHosting((root / "config").string());
  onlyFolders({{"clap", {(root / "plugins").string()}}});
  platform::setEnv("GRIDLINE_SCAN_TIMEOUT", "3");
  platform::unsetEnv("GRIDLINE_SCAN_RETRY");
  host::startScan(gScanner, true);
  const auto t0 = Clock::now();
  while (host::scanStatus().running && since(t0) < 60) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  const host::ScanStatus st = host::scanStatus();
  bool onceOk = false, crashFailed = false;
  for (const auto& e : host::cacheEntries()) {
    if (e.entry.find("once") != std::string::npos) onceOk = e.ok;
    if (e.entry.find("crash") != std::string::npos) crashFailed = !e.ok;
  }
  std::printf("retry: done %d of %d, failed %d, once listed %d\n", st.done, st.total, st.failed, onceOk ? 1 : 0);
  expect(!st.running && st.done == st.total && st.total == 8, "retry: the scan ends, each plugin counted once");
  expect(onceOk, "retry: a plugin that crashed the first time is tried again alone, and listed");
  expect(crashFailed && st.failed == 1, "retry: a plugin that crashes every time stays failed");
  // The scan log: written whatever the debug log setting, with the scan's header and each failure.
  std::ifstream lf(host::scanLogFile());
  std::stringstream ss;
  ss << lf.rdbuf();
  const std::string log = ss.str();
  std::printf("retry: scan log %s (%zu bytes)\n%s", host::scanLogFile().c_str(), log.size(), log.c_str());
  expect(log.find("== ") == 0 && log.find("scan of 8 plugin files") != std::string::npos, "scan log: the scan's header comes first");
  expect(log.find(once.generic_string()) != std::string::npos && log.find("tried once more, alone") != std::string::npos,
         "scan log: the first failure of the plugin that was retried is logged, saying so");
  expect(log.find("(retried alone)") != std::string::npos, "scan log: the crash on the retry is logged");
  expect(log.find("scanner: crashed") != std::string::npos, "scan log: how the scanner ended");
  // Its plugins leave the class list again (an empty folder list: a pass forgets them).
  onlyFolders({});
  host::startScan(gScanner, false);
  const auto t1 = Clock::now();
  while (host::scanStatus().running && since(t1) < 60) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  expect(host::scanStatus().classes == 0, "retry: (its plugins are forgotten before the next test)");
}

// GitHub #92: plugins that loaded only after the Plugin Manager's Retry. A plugin whose first load
// ends with an error (not a crash or a timeout), or lists only some of its plugins, is tried again
// alone in the same scan; one that fails a whole scan is tried again by the next scan pass (an app
// start), and one that fails every time stops being tried after kAutoRescanLimit scans.
void testRetryLater(const std::string& dir) {
  const fs::path root = fs::path(dir) / "retrylater";
  for (int i = 0; i < 4; ++i) fakePlugin(root / "plugins", "plug" + std::to_string(i), "clap");
  fakePlugin(root / "plugins", "firstfail", "clap");
  fakePlugin(root / "plugins", "partial", "clap");
  fakePlugin(root / "plugins", "twice", "clap");
  fakePlugin(root / "plugins", "junk", "clap");
  host::initHosting((root / "config").string());
  onlyFolders({{"clap", {(root / "plugins").string()}}});
  platform::setEnv("GRIDLINE_SCAN_TIMEOUT", "3");
  platform::unsetEnv("GRIDLINE_SCAN_RETRY");
  auto scan = [] {
    host::startScan(gScanner, false);
    const auto t0 = Clock::now();
    while (host::scanStatus().running && since(t0) < 60) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    return host::scanStatus();
  };
  struct Seen {
    bool ok = false;
    std::string error;
  };
  auto entry = [](const char* name) {
    Seen s;
    for (const auto& e : host::cacheEntries())
      if (e.plugin.empty() && fs::path(e.entry).filename().string().find(name) != std::string::npos) {
        s.ok = e.ok;
        s.error = e.error;
      }
    return s;
  };
  host::ScanStatus st = scan();
  const int classesFirst = st.classes;
  std::printf("retry later: first scan done %d of %d, failed %d, %d plugins; firstfail %d partial %d twice %d ('%s') junk %d\n", st.done, st.total,
              st.failed, st.classes, entry("firstfail").ok ? 1 : 0, entry("partial").ok ? 1 : 0, entry("twice").ok ? 1 : 0, entry("twice").error.c_str(),
              entry("junk").ok ? 1 : 0);
  expect(!st.running && st.total == 8 && st.done == 8, "retry later: the first scan ends, each plugin counted once");
  expect(entry("firstfail").ok, "GitHub #92: a plugin whose first load ends with an error is tried again alone, and listed");
  // partial: 4 plain + firstfail + partial's two = 7 plugins.
  expect(classesFirst == 7, "GitHub #92: a plugin file that listed only some of its plugins is tried again, and lists them all");
  expect(!entry("twice").ok && entry("twice").error.find("initialize") != std::string::npos,
         "GitHub #92: a plugin that fails twice in the first scan is listed as failed, with its reason");
  expect(st.failed == 2, "retry later: (twice and junk failed)");
  st = scan();
  std::printf("retry later: next scan scanned %d, failed %d, %d plugins\n", st.total, st.failed, st.classes);
  expect(st.total == 2, "GitHub #92: the next scan (an app start) tries the failed plugins again, nothing else");
  expect(entry("twice").ok && st.failed == 1 && st.classes == 8, "GitHub #92: a plugin that loads on a later start is listed then");
  st = scan();
  std::printf("retry later: third scan scanned %d, failed %d\n", st.total, st.failed);
  expect(st.total == 0 && !entry("junk").ok && st.failed == 1,
         "GitHub #92: a plugin that fails every time is not tried again after two scans (until it changes or Retry)");
  host::ScanCache disk((root / "config" / "plugin-cache.json").string());
  bool kept = false;
  if (disk.load())
    for (const auto& e : disk.entries())
      if (e.bundle.find("junk") != std::string::npos) kept = !e.ok && e.transient && e.failedScans == host::kAutoRescanLimit;
  expect(kept, "GitHub #92: the cache keeps how many scans in a row failed");
  onlyFolders({});
  scan();
  expect(host::scanStatus().classes == 0, "retry later: (its plugins are forgotten before the next test)");
}

// ---- 2. VST3 discovery
void testVst3Search(const std::string& dir) {
  const fs::path root = fs::path(dir) / "vst3";
  std::set<std::string> want;
  fs::create_directories(root);
  for (int i = 0; i < 300; ++i) fs::create_directories(root / "wide" / ("w" + std::to_string(i)));
  for (int i = 0; i < 40; ++i) want.insert(fakePlugin(root / "Vendor" / ("v" + std::to_string(i % 5)), "plug" + std::to_string(i), "vst3").generic_string());
  const fs::path upper = root / "Old" / "SHOUT.VST3";  // names in any case
  fs::create_directories(upper / "Contents");
  want.insert(upper.generic_string());
  bool links = true;
#if !defined(_WIN32)
  // Links back up on every level (a naive search follows them until its depth limit, 3^7 times).
  std::error_code ec;
  fs::path deep = root / "Vendor";
  for (int lvl = 0; lvl < 6 && links; ++lvl) {
    for (int k = 0; k < 3 && links; ++k) {
      fs::create_directory_symlink(root, deep / ("up" + std::to_string(k)), ec);
      links = !ec;
    }
    deep /= "d";
    fs::create_directories(deep);
  }
#else
  links = false;
#endif
  auto t0 = Clock::now();
  const std::vector<std::string> found = vst3::findBundles({root.string()});
  const double took = since(t0);
  const std::set<std::string> got(found.begin(), found.end());
  std::printf("vst3 search: %zu found (%zu wanted) in %.3f s, links %d\n", found.size(), want.size(), took, links ? 1 : 0);
  expect(got == want && found.size() == want.size(), "vst3 search: every bundle once, in any letter case (none through the links back up)");
  expect(took < 2.0, "vst3 search: a folder with links back up is searched quickly");
  // A quit stops the search.
  std::atomic<bool> cancel{true};
  {
    host::DiscoveryScope scope(&cancel, nullptr);
    t0 = Clock::now();
    const auto cut = vst3::findBundles({root.string()});
    expect(cut.size() < want.size(), "vst3 search: stops at once on quit");
  }
}

// ---- 3. the PE check
struct Pe {
  uint16_t machine = 0x8664;
  std::vector<std::string> exports;
  bool exportTable = true;
};
void put16(std::vector<unsigned char>& b, size_t at, uint32_t v) {
  b[at] = static_cast<unsigned char>(v & 0xFF);
  b[at + 1] = static_cast<unsigned char>((v >> 8) & 0xFF);
}
void put32(std::vector<unsigned char>& b, size_t at, uint32_t v) {
  for (int k = 0; k < 4; ++k) b[at + static_cast<size_t>(k)] = static_cast<unsigned char>((v >> (8 * k)) & 0xFF);
}
// A minimal DLL image: headers, one section at RVA 0x1000 (file 0x400) with the export directory.
fs::path writePe(const fs::path& p, const Pe& pe) {
  std::vector<unsigned char> b(0x1000, 0);
  b[0] = 'M';
  b[1] = 'Z';
  put32(b, 0x3C, 0x80);
  b[0x80] = 'P';
  b[0x81] = 'E';
  const bool plus = pe.machine != 0x14C;
  const uint32_t optSize = plus ? 240 : 224;
  put16(b, 0x84, pe.machine);
  put16(b, 0x86, 1);
  put16(b, 0x94, optSize);
  put16(b, 0x96, 0x2022);
  const size_t opt = 0x98;
  put16(b, opt, plus ? 0x20B : 0x10B);
  put32(b, opt + (plus ? 108 : 92), 16);
  if (pe.exportTable) {
    put32(b, opt + (plus ? 112 : 96), 0x1000);
    put32(b, opt + (plus ? 116 : 100), 0x200);
  }
  const size_t sec = opt + optSize;
  std::memcpy(&b[sec], ".edata", 6);
  put32(b, sec + 8, 0x400);
  put32(b, sec + 12, 0x1000);
  put32(b, sec + 16, 0x400);
  put32(b, sec + 20, 0x400);
  // Export directory at file 0x400: names at RVA 0x1100, name strings from RVA 0x1200.
  put32(b, 0x400 + 24, static_cast<uint32_t>(pe.exports.size()));
  put32(b, 0x400 + 32, 0x1100);
  uint32_t str = 0x1200;
  for (size_t i = 0; i < pe.exports.size(); ++i) {
    put32(b, 0x500 + 4 * i, str);
    std::memcpy(&b[0x400 + (str - 0x1000)], pe.exports[i].c_str(), pe.exports[i].size() + 1);
    str += static_cast<uint32_t>(pe.exports[i].size() + 1);
  }
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
  return p;
}

#if defined(_WIN32)
void writeDll(const fs::path& p, const char* entry) { writePe(p, Pe{0x8664, {entry}}); }
#endif

void testPeCheck(const std::string& dir) {
  const fs::path d = fs::path(dir) / "pe";
  const std::vector<std::string> vst2 = {"VSTPluginMain", "main"};
  auto check = [&](const char* name, const Pe& pe, uint16_t host = 0x8664) { return host::peDllPrecheck(writePe(d / name, pe).string(), vst2, host); };
  expect(check("ok.dll", Pe{0x8664, {"DllMain", "VSTPluginMain"}}).empty(), "pe: a 64-bit VST 2 plugin may be a plugin");
  expect(check("old.dll", Pe{0x8664, {"main"}}).empty(), "pe: an old one exporting main too");
  const std::string x86 = check("x86.dll", Pe{0x14C, {"VSTPluginMain"}});
  std::printf("pe: 32-bit: '%s'\n", x86.c_str());
  expect(x86.find("32-bit") != std::string::npos, "pe: a 32-bit plugin in a 64-bit Gridline is told without loading it");
  expect(check("x86host.dll", Pe{0x14C, {"VSTPluginMain"}}, 0x14C).empty(), "pe: (a 32-bit plugin suits a 32-bit Gridline)");
  // K-267: the export table is not trusted: protected plugins fill it while they load.
  expect(check("dep.dll", Pe{0x8664, {"qInit", "qRun", "qStop"}}).empty(), "pe: a DLL whose file shows no plugin entry point is left to the scan");
  expect(check("x64onarm.dll", Pe{0x8664, {"VSTPluginMain"}}, 0xAA64).find("x64 plugin") != std::string::npos,
         "pe: an x64 plugin in an ARM64 Gridline is told without loading it");
  expect(check("packed.dll", Pe{0x8664, {}, false}).empty(), "pe: a DLL without a readable export table is left to the scan (packed plugins)");
  expect(check("arm.dll", Pe{0xAA64, {"VSTPluginMain"}}).empty(), "pe: other 64-bit kinds are left to the scan (ARM64X)");
  touch(d / "text.dll");
  expect(host::peDllPrecheck((d / "text.dll").string(), vst2, 0x8664).find("not a Windows DLL") != std::string::npos, "pe: a file that is not a DLL");
  expect(host::peDllPrecheck((d / "missing.dll").string(), vst2, 0x8664).empty(), "pe: an unreadable file is left to the scan");
  std::vector<unsigned char> cut(0x90, 0);
  cut[0] = 'M', cut[1] = 'Z', cut[0x3C] = 0x80, cut[0x80] = 'P', cut[0x81] = 'E';
  std::ofstream(d / "cut.dll", std::ios::binary).write(reinterpret_cast<const char*>(cut.data()), static_cast<std::streamsize>(cut.size()));
  expect(!host::peDllPrecheck((d / "cut.dll").string(), vst2, 0x8664).empty(), "pe: a cut-off DLL is not read past its end");
}

// ---- 4. a collection of 1836
void onlyFolders(const std::map<std::string, std::vector<std::string>>& folders) {
  host::PluginPrefs p = host::pluginPrefs();
  p.disabledFormats = {"au", "lv2"};
  p.noDefaultFolders = {"vst3", "vst2", "clap", "lv2"};
  p.formatFolders.clear();
  for (const auto& [f, v] : folders) p.formatFolders[f] = v;
  p.extraFolders.clear();
  p.disabledFolders.clear();
  host::setPluginPrefs(p);
  for (const char* v : {"VST_PATH", "VST3_PATH", "CLAP_PATH", "LV2_PATH"}) platform::setEnv(v, "");
}

void testCollection(const std::string& dir) {
  const fs::path root = fs::path(dir) / "collection";
  int failing = 0;
  const std::pair<const char*, int> formats[] = {{"vst3", 700}, {"vst2", 600}, {"clap", 536}};
  for (const auto& [fmt, n] : formats)
    for (int i = 0; i < n; ++i) {
      const int k = i % 97;
      std::string name = k == 5 ? "hang" : k == 11 ? "crash" : k == 17 ? "slow" : (k == 29 || k == 31 || k == 37) ? "junk" : "plug";
      failing += (k == 5 || k == 11 || k == 29 || k == 31 || k == 37) ? 1 : 0;
      if (std::string(fmt) == "vst2" && (i == 100 || i == 300)) name = "shell";
      fakePlugin(root / fmt / ("vendor" + std::to_string(i % 23)), name + std::to_string(i), fmt);
    }
  host::initHosting(dir + "/collection-config");
  onlyFolders({{"vst3", {(root / "vst3").string()}}, {"vst2", {(root / "vst2").string()}}, {"clap", {(root / "clap").string()}}});
  platform::setEnv("GRIDLINE_SCAN_TIMEOUT", "3");
  platform::setEnv("GRIDLINE_SCAN_RETRY", "0");  // K-267: dozens of hung plugins: no second try each (testRetry checks it)
  const auto t0 = Clock::now();
  host::scanReadLongestWait(true);
  host::startScan(gScanner, false);
  double worst = 0, worstWall = 0;
  int frames = 0, slow = 0, slowWall = 0;
  for (;;) {
    const auto f0 = Clock::now();
    const double c0 = threadCpu();
    // What a frame of the interface reads (status line, plugin manager, browser).
    const host::ScanStatus st = host::scanStatus();
    const auto entries = host::cacheEntries();
    const auto groups = host::pluginGroups();
    const double t = threadCpu() - c0, tw = since(f0);  // (its own work; and the wall clock's, printed)
    worst = std::max(worst, t);
    slow += t >= 0.25 ? 1 : 0;
    worstWall = std::max(worstWall, tw);
    slowWall += tw >= 0.25 ? 1 : 0;
    ++frames;
    if (!st.running || since(t0) > 400) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(8));
  }
  host::stopScan();
  const double wall = since(t0);
  const host::ScanStatus st = host::scanStatus();
  const double waited = host::scanReadLongestWait();
  std::printf("collection: %d of %d scanned in %.1f s, %d failed (%d expected), %d plugins, %d frames, longest read %.1f ms of CPU "
              "(%.1f ms on the clock), %d of 250 ms or more (%d on the clock), longest wait for the scan %.2f ms\n",
              st.done, st.total, wall, st.failed, failing, st.classes, frames, worst * 1e3, worstWall * 1e3, slow, slowWall, waited * 1e3);
  expect(!st.running && st.total == 1836 && st.done == 1836, "collection: the first scan of 1836 plugins ends by itself");
  // K-150: a failing check names what failed that should not have (and why).
  for (const auto& e : host::cacheEntries()) {
    const std::string name = fs::path(e.entry).filename().string();
    const bool bad = name.find("hang") != std::string::npos || name.find("crash") != std::string::npos || name.find("junk") != std::string::npos;
    if (e.ok == bad) std::printf("collection: %s %s: %s\n", e.ok ? "listed" : "failed", e.entry.c_str(), e.error.c_str());
  }
  expect(st.failed == failing, "collection: the hung, crashed and broken plugins are blacklisted, no others");
  expect(st.classes == 1836 - failing - 2 + 240, "collection: every plugin is listed, the shells' 120 each included");
  // The interface waiting for the scan would wait for seconds (the scan timeout is 3 s) or for the
  // cache being written. K-150: checked by the reads' wait for the scan's lock, strictly. Their own
  // work, as the CPU time the reading thread used: a busy or virtual machine stops the thread now and
  // then (a FreeBSD VM: one read of 1.2 s on the clock among hundreds; Windows launching the scanners:
  // three of 250 to 600 ms), which is not the interface's work; reads that cost the thread a quarter
  // second again and again (the plugin list is also grouped again on it twice a second during the
  // scan) are, and fail.
  expect(waited < 0.1 && slow <= 1 && worst < 2.5, "collection: what the interface reads every frame stays quick during the scan");
  host::ScanCache disk(dir + "/collection-config/plugin-cache.json");
  expect(disk.load() && disk.entries().size() == 1836, "collection: the cache file holds every plugin at the end");
  // An unchanged rescan scans nothing and is quick.
  const auto t1 = Clock::now();
  host::startScan(gScanner, false);
  while (host::scanStatus().running && since(t1) < 60) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  const host::ScanStatus again = host::scanStatus();
  std::printf("collection: unchanged rescan: %d scanned in %.2f s\n", again.total, since(t1));
  expect(!again.running && again.total == 0 && since(t1) < 20, "collection: an unchanged rescan scans nothing");
  host::shutdownScan();
}

}  // namespace

int main(int argc, char** argv) {
  const std::string dir = gl::test::hermeticTestEnv("scan-stress");
  if (argc < 2) {
    std::printf("usage: gridline_tests_scan_stress <fake_plugin_scanner>\n");
    return 2;
  }
  gScanner = argv[1];
  testPeCheck(dir);
  testVst3Search(dir);
  testShellAndHang(dir);
  testAfterResult(dir);
  testRetry(dir);
  testRetryLater(dir);
  testCollection(dir);
  return finish();
}
