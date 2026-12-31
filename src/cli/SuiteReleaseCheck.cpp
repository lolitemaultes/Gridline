// Gridline - command line: do the plugin downloads of a release install? (K-484, K-792)
//   gridline suite check-release <folder>
// <folder> holds a release's files as they are uploaded: the all-plugins zips, Gridline-<v>-downloads.json and
// Gridline-<v>-SHA256SUMS. For every system the zips are for, the largest and the smallest plugin of each
// suite are installed in each format, together, by the installer the app uses (core/SuiteDownload.h), into a
// folder that is deleted again; every other plugin must be on the list. Reads files only, no network. The
// release job runs it on the real files, tests/k792_release_downloads.py on what the release tool makes of stand-ins.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>
#include "core/PluginSuite.h"
#include "core/Singles.h"
#include "core/SuiteDownload.h"

namespace fs = std::filesystem;
namespace dl = gl::suite::download;

namespace {

gl::update::HttpResult fileText(const std::string& path) {
  gl::update::HttpResult r;
  std::ifstream f(fs::u8path(path), std::ios::binary);
  if (!f) return r;
  r.body.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  r.status = 200;
  return r;
}

dl::RangeAnswer fileRange(const std::string& path, uint64_t offset, uint64_t length) {
  dl::RangeAnswer a;
  std::error_code ec;
  a.total = fs::file_size(fs::u8path(path), ec);
  std::ifstream f(fs::u8path(path), std::ios::binary);
  if (ec || !f || offset >= a.total) {
    a.status = 416;
    return a;
  }
  a.first = offset;
  a.body.resize(static_cast<size_t>(std::min(length, a.total - offset)));
  f.seekg(static_cast<std::streamoff>(offset));
  f.read(reinterpret_cast<char*>(a.body.data()), static_cast<std::streamsize>(a.body.size()));
  a.status = f ? 206 : 500;
  return a;
}

// Every system a release has plugin downloads for (RELEASE_LABELS in tools/release/suite-release.py): one
// without its zips is a failure, never a shorter check.
struct System {
  const char *name, *os, *arch;
};
constexpr System kSystems[] = {{"macos", "macos", "aarch64"},          {"windows-x64", "windows", "x86_64"},
                               {"windows-arm64", "windows", "aarch64"}, {"linux-x86_64", "linux", "x86_64"},
                               {"linux-aarch64", "linux", "aarch64"},   {"freebsd-x86_64", "freebsd", "x86_64"},
                               {"openbsd-x86_64", "openbsd", "x86_64"}, {"netbsd-x86_64", "netbsd", "x86_64"}};

}  // namespace

int suiteReleaseCheck(const std::string& folder) {
  int bad = 0;
  const auto fail = [&](const std::string& what) {
    std::printf("FAIL %s\n", what.c_str());
    ++bad;
  };
  gl::update::Release rel;
  std::error_code ec;
  for (fs::directory_iterator it(fs::u8path(folder), ec), end; !ec && it != end; it.increment(ec)) {
    gl::update::Asset a;
    a.name = it->path().filename().u8string();
    a.url = it->path().u8string();
    rel.assets.push_back(a);
  }
  const dl::ListResult list = dl::fetchList(fileText, rel, {});
  if (!list.ok) {
    fail(folder + ": " + list.error);
    return 1;
  }
  const fs::path work = fs::temp_directory_path(ec) / "gridline-release-check";
  for (const System& sys : kSystems) {
    const std::string system = sys.name;
    const int before = bad;
    const dl::Machine m = dl::machineFor(gl::update::Target(sys.os, sys.arch));
    std::vector<dl::Pick> picks;
    std::string names;
    for (const gl::suite::Suite& su : gl::suite::suites()) {
      const std::string product = dl::productOf(su.id);
      for (const std::string& f : dl::formatsFor(m)) {
        struct Ends {
          const gl::suite::Member *large = nullptr, *small = nullptr;
          uint64_t most = 0, least = 0;
        };
        std::map<std::string, Ends> zips;  // (a format can come in two zips: the largest and smallest plugin of each)
        for (const gl::suite::Member& mem : gl::suite::members(su.id)) {
          const std::string root = dl::pluginRoot(su.name, m, f, gl::singles::fileName(mem.name));
          const dl::Archive* a = dl::archiveFor(list.archives, product, m, f, root);
          if (!a) break;
          uint64_t size = 0;
          for (const dl::Member* file : dl::pluginMembers(*a, root, m)) size += file->size;
          if (size == 0) fail(system + ": " + a->name + " has no " + mem.name);
          Ends& e = zips[a->name];
          if (!e.large || size > e.most) e.large = &mem, e.most = size;
          if (!e.small || size < e.least) e.small = &mem, e.least = size;
        }
        if (zips.empty()) fail(system + ": no " + f + " download of " + su.name);
        for (const auto& [zip, e] : zips)
          for (const gl::suite::Member* mem : {e.large, e.small == e.large ? nullptr : e.small}) {
            if (!mem) continue;
            picks.push_back({product, su.name, mem->type, mem->name, gl::singles::fileName(mem->name), f});
            char mb[32];
            std::snprintf(mb, sizeof mb, " %.1f MB", static_cast<double>(mem == e.large ? e.most : e.least) / 1e6);
            names += (names.empty() ? "" : ", ") + mem->name + " " + f + mb;
          }
      }
    }
    if (picks.empty()) continue;  // (said above)
    fs::remove_all(work, ec);
    dl::Folders to;
    to.vst3 = (work / "vst3").u8string();
    to.clap = (work / "clap").u8string();
    to.au = (work / "au").u8string();
    to.temp = (work / "tmp").u8string();
    double last = 0;
    bool steady = true;
    dl::Options opt;
    opt.progress = [&](const dl::Progress& p) {
      const double at = p.total > 0 ? static_cast<double>(p.done) / static_cast<double>(p.total) : 0;
      steady = steady && at >= last && at <= 1;
      last = at;
    };
    const dl::Result r = dl::install(list.archives, picks, m, to, fileRange, opt);
    if (!r.ok) fail(system + ": " + r.error);
    else if (r.installed.size() != picks.size()) fail(system + ": " + std::to_string(r.installed.size()) + " of " + std::to_string(picks.size()) + " installed");
    if (!steady) fail(system + ": the progress went back or over its total");
    std::printf("%s %s: %s\n", bad == before ? "ok  " : "    ", system.c_str(), names.c_str());
  }
  fs::remove_all(work, ec);
  std::printf("plugin downloads: %s\n", bad ? "they do not install" : "ok");
  return bad ? 1 : 0;
}
