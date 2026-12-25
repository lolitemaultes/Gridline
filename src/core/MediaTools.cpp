// Gridline - J-192: yt-dlp and ffmpeg for Import from URL (see MediaTools.h).
#include "MediaTools.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include "Platform.h"
#include "UrlImport.h"
#include "Zip.h"
#include "SafeFs.h"
#include "ThreadName.h"
#if defined(__APPLE__)
#include <sys/xattr.h>
#endif

namespace fs = std::filesystem;

namespace gl::mediatools {

namespace {

std::string envStr(const char* name) {
  const char* v = std::getenv(name);
  return v ? std::string(v) : std::string();
}

bool runnable(const fs::path& p) {
  std::error_code ec;
  if (!fs::is_regular_file(p, ec)) return false;
#if defined(_WIN32)
  return true;
#else
  const fs::perms pr = fs::status(p, ec).permissions();
  return !ec && (pr & (fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec)) != fs::perms::none;
#endif
}

void makeRunnable(const fs::path& p) {
  std::error_code ec;
  fs::permissions(p, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read | fs::perms::others_exec,
                  fs::perm_options::replace, ec);
#if defined(__APPLE__)
  removexattr(p.u8string().c_str(), "com.apple.quarantine", 0);  // fetched by Gridline itself, checked against its checksum
#endif
}

bool isBsd(const update::Target& t) { return t.os == "freebsd" || t.os == "openbsd" || t.os == "netbsd"; }

const update::Asset* assetNamed(const update::Release& r, const std::string& name) {
  for (const auto& a : r.assets)
    if (a.name == name) return &a;
  return nullptr;
}

// Downloads `a` into `part`, checks its size (at most `maxBytes`, and the size the release lists)
// and its SHA-256 (`want`), and leaves it there (true) or removes it.
bool fetchChecked(const Net& net, const update::Asset& a, const std::string& want, const fs::path& part, const Progress& progress,
                  const std::atomic<bool>* cancel, int64_t maxBytes, std::string& err) {
  std::error_code ec;
  fs::remove(part, ec);
  if (a.size > maxBytes) {
    err = a.name + " is larger than expected (" + std::to_string(a.size / (1024 * 1024)) + " MB) and was not downloaded";
    return false;
  }
  // The download stops as soon as it grows past the limit (the caller's cancel still counts).
  std::atomic<bool> stop{cancel && cancel->load()};
  bool tooBig = false;
  auto watch = [&](int64_t got, int64_t total) {
    if (cancel && cancel->load()) stop = true;
    if (got > maxBytes) tooBig = true, stop = true;
    if (progress) progress(got, total);
  };
  std::string e;
  const bool ok = !stop && net.download(a.url, part.u8string(), watch, &stop, &e);
  if (!ok || tooBig || (cancel && cancel->load())) {
    fs::remove(part, ec);
    err = tooBig ? a.name + " is larger than expected and was not used"
          : cancel && cancel->load() ? "cancelled"
          : e.empty() ? "the download of " + a.name + " failed"
                      : e;
    return false;
  }
  const auto size = fs::file_size(part, ec);
  if (ec || static_cast<int64_t>(size) > maxBytes || (a.size > 0 && static_cast<int64_t>(size) != a.size)) {
    fs::remove(part, ec);
    err = a.name + " does not have the size its release lists";
    return false;
  }
  if (update::sha256File(part.u8string()) != want) {
    fs::remove(part, ec);
    err = a.name + " does not match its published SHA-256 checksum";
    return false;
  }
  return true;
}

std::string httpError(const update::HttpResult& r, const std::string& what) {
  if (r.offline || r.status == 0) return "could not reach GitHub (" + what + ")";
  if (r.status == 403 || r.status == 429) return "GitHub is limiting requests right now (" + what + ")";
  return "could not read " + what + " (HTTP " + std::to_string(r.status) + ")";
}

bool latestRelease(const Net& net, const std::string& url, update::Release& out, std::string& err) {
  const update::HttpResult r = net.fetch(url);
  if (r.status != 200) {
    err = httpError(r, "the newest yt-dlp release");
    return false;
  }
  std::vector<update::Release> rel;
  std::string e;
  if (!update::parseReleases(r.body, rel, &e) || rel.empty()) {
    err = "the release information could not be read";
    return false;
  }
  out = rel.front();
  return true;
}

// Puts `fresh` in place of `target`: the old file goes to `previous` first and comes back on failure.
bool swapIn(const fs::path& fresh, const fs::path& target, const fs::path& previous, std::string& err) {
  std::error_code ec;
  const bool had = fs::exists(target, ec);
  if (had) {
    fs::remove(previous, ec);
    fs::rename(target, previous, ec);
    if (ec) {
      err = "could not move the old copy aside (" + ec.message() + ")";
      return false;
    }
  }
  fs::rename(fresh, target, ec);
  if (ec) {
    err = "could not put the new copy in place (" + ec.message() + ")";
    if (had) fs::rename(previous, target, ec);
    return false;
  }
  return true;
}

void writeText(const fs::path& p, const std::string& text) {
  std::ofstream f(p, std::ios::binary);
  f << text << "\n";
}

}  // namespace

const char* fromName(From f) {
  switch (f) {
    case From::None: return "none";
    case From::Override: return "override";
    case From::Installed: return "installed";
    case From::Bundled: return "bundled";
    case From::System: return "system";
  }
  return "?";
}

std::vector<std::string> Tool::argv() const {
  std::vector<std::string> a = prefix;
  a.push_back(path);
  return a;
}

std::string exeName(const std::string& base) {
#if defined(_WIN32)
  return base + ".exe";
#else
  return base;
#endif
}

std::string bundledDir() {
  const std::string exe = platform::executablePath();
  if (exe.empty()) return "";
  const fs::path dir = fs::u8path(exe).parent_path();
  std::error_code ec;
  for (const fs::path& c : {dir.parent_path() / "Resources" / "tools", dir / "tools", dir.parent_path() / "share" / "gridline" / "tools"})
    if (fs::is_directory(c, ec)) return c.u8string();
  return "";
}

std::string installDir() { return (fs::u8path(platform::dataRoot()) / "gridline" / "tools").u8string(); }

std::string findOnSystem(const std::string& name) {
  std::vector<fs::path> dirs;
#if defined(_WIN32)
  const char sep = ';';
#else
  const char sep = ':';
#endif
  const std::string path = envStr("PATH");
  std::stringstream ss(path);
  for (std::string d; std::getline(ss, d, sep);)
    if (!d.empty()) dirs.push_back(fs::u8path(d));
#if defined(_WIN32)
  if (const std::string la = envStr("LOCALAPPDATA"); !la.empty()) dirs.push_back(fs::u8path(la) / "Microsoft" / "WinGet" / "Links");
  if (const std::string up = envStr("USERPROFILE"); !up.empty()) dirs.push_back(fs::u8path(up) / "scoop" / "shims");
  if (const std::string pd = envStr("ProgramData"); !pd.empty()) dirs.push_back(fs::u8path(pd) / "chocolatey" / "bin");
#else
  for (const char* d : {"/opt/homebrew/bin", "/usr/local/bin", "/usr/bin", "/usr/pkg/bin", "/opt/local/bin", "/snap/bin"}) dirs.push_back(d);
#endif
  for (const fs::path& d : dirs) {
    if (runnable(d / exeName(name))) return (d / exeName(name)).u8string();
  }
  return "";
}

Tool locateYtdlp(const Search& s) {
  Tool t;
  if (const std::string o = envStr("GRIDLINE_YTDLP"); !o.empty()) {
    if (runnable(fs::u8path(o))) t.from = From::Override, t.path = o;
    return t;  // a set override never falls back (tests, a deliberate choice)
  }
  if (!s.installed.empty()) {
    const fs::path p = fs::u8path(s.installed) / exeName("yt-dlp");
    if (runnable(p)) return Tool{From::Installed, p.u8string(), {}};
    const fs::path pyz = fs::u8path(s.installed) / "yt-dlp.pyz";  // BSD: the zipapp and the system's python3
    std::error_code ec;
    if (fs::is_regular_file(pyz, ec)) {
      const std::string py = s.system ? findOnSystem("python3") : std::string();
      if (!py.empty()) return Tool{From::Installed, pyz.u8string(), {py}};
    }
  }
  if (!s.bundled.empty()) {
    const fs::path p = fs::u8path(s.bundled) / exeName("yt-dlp");
    if (runnable(p)) return Tool{From::Bundled, p.u8string(), {}};
  }
  if (s.system) {
    const std::string p = findOnSystem("yt-dlp");
    if (!p.empty()) return Tool{From::System, p, {}};
  }
  return t;
}

Tool locateFfmpeg(const Search& s) {
  Tool t;
  if (const std::string o = envStr("GRIDLINE_FFMPEG"); !o.empty()) {
    if (runnable(fs::u8path(o))) t.from = From::Override, t.path = o;
    return t;
  }
  const fs::path inst = s.installed.empty() ? fs::path() : fs::u8path(s.installed) / exeName("ffmpeg");
  const fs::path own = s.bundled.empty() ? fs::path() : fs::u8path(s.bundled) / exeName("ffmpeg");
  const bool haveInst = !inst.empty() && runnable(inst), haveOwn = !own.empty() && runnable(own);
  // An updated copy (it has a version record) wins, unless the app carries a newer ffmpeg.
  if (haveInst) {
    const std::string vi = readFfmpegRecord(s.installed).version;
    if (!vi.empty()) {
      const update::Version a = update::parseVersion(vi);
      const update::Version b = haveOwn ? update::parseVersion(readFfmpegRecord(s.bundled).version) : update::Version{};
      if (!haveOwn || !b.valid || !a.valid || update::compare(a, b) >= 0) return Tool{From::Installed, inst.u8string(), {}};
    }
  }
  if (haveOwn) return Tool{From::Bundled, own.u8string(), {}};
  if (haveInst) return Tool{From::Installed, inst.u8string(), {}};
  if (s.system) {
    const std::string p = findOnSystem("ffmpeg");
    if (!p.empty()) return Tool{From::System, p, {}};
  }
  return t;
}

std::string ytdlpAsset(const update::Target& t) {
  const bool arm = t.arch == "aarch64";
  if (t.os == "macos") return "yt-dlp_macos";  // universal (arm64 + x86_64)
  if (t.os == "windows") return arm ? "yt-dlp_arm64.exe" : "yt-dlp.exe";
  if (t.os == "linux" && t.musl) return "";  // the system's own packages (apk add yt-dlp ffmpeg)
  if (t.os == "linux") return arm ? "yt-dlp_linux_aarch64" : "yt-dlp_linux";
  if (isBsd(t)) return "yt-dlp";  // the zipapp (python3)
  return "";
}

std::string mediaToolsAsset(const std::string& version, const update::Target& t) {
  std::string arch;
  if (t.os == "macos") arch = "universal";
  else if (t.os == "windows") arch = t.arch == "aarch64" ? "arm64" : "x64";
  else if (t.os == "linux" && !t.musl) arch = t.arch;
  else return "";
  return "Gridline-" + version + "-media-tools-" + t.os + "-" + arch + ".zip";
}

namespace {
std::atomic<int> versionRuns{0};  // each run its own output files (set-up and update can run at once)
}

std::string runVersion(const std::vector<std::string>& argv, double seconds) {
  if (argv.empty()) return "";
#if defined(_WIN32)
  // A Windows program is a PE image ("MZ" first). A file named .exe that is not one (a broken or
  // cut-short download) is refused here instead of being handed to the system to start.
  {
    std::error_code fec;
    const fs::path exe = fs::u8path(argv[0]);
    std::string ext = exe.extension().u8string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".exe" && fs::is_regular_file(exe, fec)) {
      std::ifstream f(exe, std::ios::binary);
      char m[2] = {0, 0};
      f.read(m, 2);
      if (!f || m[0] != 'M' || m[1] != 'Z') return "";
    }
  }
#endif
  std::vector<std::string> a = argv;
  a.push_back(argv.back().find("ffmpeg") != std::string::npos ? "-version" : "--version");
  std::error_code ec;
  const fs::path tmp = fs::temp_directory_path(ec);
  const urlimport::RunResult r =
      urlimport::run(a, (tmp / ("gridline-ver-" + std::to_string(platform::processId()) + "-" + std::to_string(++versionRuns))).u8string(), nullptr,
                     seconds, 0, "", nullptr);
  if (!r.ok) return "";
  const std::string first = r.out.substr(0, r.out.find_first_of("\r\n"));
  return first;
}

std::string recordedVersion(const std::string& dir) {
  std::ifstream f(fs::u8path(dir) / "yt-dlp.version", std::ios::binary);
  std::string v;
  std::getline(f, v);
  while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
  return v;
}

InstallResult installYtdlp(const Net& net, const std::string& dir, const Progress& progress, const std::atomic<bool>* cancel,
                           const std::string& assetName) {
  InstallResult out;
  const update::Target target = update::currentTarget();
  const std::string name = assetName.empty() ? ytdlpAsset(target) : assetName;
  if (name.empty()) {
    out.error = "yt-dlp has no download for this system; " + systemPackagesHint();
    return out;
  }
  const bool zipapp = name == "yt-dlp";
  std::string py;
  if (zipapp) {
    py = findOnSystem("python3");
    if (py.empty()) {
      out.error = "python3 is needed to run yt-dlp here; " + systemPackagesHint();
      return out;
    }
  }
  update::Release rel;
  if (!latestRelease(net, kYtdlpLatest, rel, out.error)) return out;
  const update::Asset* a = assetNamed(rel, name);
  const update::Asset* sums = assetNamed(rel, "SHA2-256SUMS");
  if (!a || !sums) {
    out.error = "the newest yt-dlp release has no " + std::string(!a ? name : "SHA2-256SUMS");
    return out;
  }
  const update::HttpResult sr = net.fetch(sums->url);
  if (sr.status != 200) {
    out.error = httpError(sr, "yt-dlp's checksums");
    return out;
  }
  const std::string want = update::checksumFor(sr.body, name);
  if (want.empty()) {
    out.error = name + " is not listed in yt-dlp's SHA2-256SUMS";
    return out;
  }
  std::error_code ec;
  const fs::path d = fs::u8path(dir);
  fs::create_directories(d, ec);
  const fs::path target_ = d / (zipapp ? std::string("yt-dlp.pyz") : exeName("yt-dlp"));
  // The new copy keeps its extension (Windows runs .exe files only) until it has run once.
  const fs::path part = d / (zipapp ? std::string("yt-dlp.new.pyz") : exeName("yt-dlp.new"));
  if (!fetchChecked(net, *a, want, part, progress, cancel, kMaxYtdlpBytes, out.error)) return out;
  makeRunnable(part);
  // It must run before it replaces anything.
  std::vector<std::string> argv;
  if (zipapp) argv.push_back(py);
  argv.push_back(part.u8string());
  const std::string v = runVersion(argv);
  if (v.empty()) {
    fs::remove(part, ec);
    out.error = "the downloaded yt-dlp does not run on this computer";
    return out;
  }
  if (!swapIn(part, target_, fs::u8path(target_.u8string() + ".previous"), out.error)) {
    fs::remove(part, ec);
    return out;
  }
  writeText(d / "yt-dlp.version", rel.tag.empty() ? v : rel.tag);
  out.ok = true;
  out.path = target_.u8string();
  out.version = rel.tag.empty() ? v : rel.tag;
  return out;
}

namespace {

// The newest release (betas too) that has the media-tools archive for `target` and a checksum list.
bool pickMediaRelease(const Net& net, const update::Target& target, update::Release& rel, update::Asset& asset, std::string& err) {
  const update::HttpResult r = net.fetch(update::kListUrl);
  if (r.status != 200) {
    err = httpError(r, "Gridline's releases");
    return false;
  }
  std::vector<update::Release> rels;
  std::string e;
  if (!update::parseReleases(r.body, rels, &e)) {
    err = "Gridline's release list could not be read";
    return false;
  }
  const update::Release* pick = nullptr;
  const update::Asset* found = nullptr;
  for (const auto& x : rels) {
    if (x.draft || !x.version.valid) continue;
    const update::Asset* a = assetNamed(x, mediaToolsAsset(update::toString(x.version), target));
    if (!a || !update::checksumAsset(x)) continue;
    if (!pick || update::compare(x.version, pick->version) > 0) pick = &x, found = a;
  }
  if (!pick) {
    err = "no Gridline release has ffmpeg for this computer yet; " + systemPackagesHint();
    return false;
  }
  rel = *pick;
  asset = *found;
  return true;
}

// a < 0, == 0, > 0 b, as versions; invalid ones (unknown) compare as equal.
int compareVersions(const std::string& a, const std::string& b) {
  const update::Version x = update::parseVersion(a), y = update::parseVersion(b);
  if (!x.valid || !y.valid) return 0;
  return update::compare(x, y);
}

struct FfmpegInstall {
  InstallResult r;
  bool notNewer = false;  // checked and ran, but not newer than `current`: nothing was changed
};

// The archive `asset` of `rel` into `dir`: checksum list (signed when net.keys is set), download
// with size limits, unpack, run the new ffmpeg, then swap it in (the old copy as ffmpeg.previous,
// put back when the new one does not run from its place). `onlyNewer`: keep the current copy when
// the new ffmpeg is not newer than `current.version`.
FfmpegInstall installFfmpegFrom(const Net& net, const std::string& dir, const update::Release& rel, const update::Asset& asset,
                                const Progress& progress, const std::atomic<bool>* cancel, bool onlyNewer, const FfmpegRecord& current) {
  FfmpegInstall res;
  InstallResult& out = res.r;
  const update::Asset* sums = update::checksumAsset(rel);
  if (!sums) {
    out.error = "the release has no checksum list";
    return res;
  }
  const update::HttpResult sr = net.fetch(sums->url);
  if (sr.status != 200) {
    out.error = httpError(sr, "Gridline's checksums");
    return res;
  }
  if (!net.keys.empty()) {  // this build carries a release key: the checksum list must be signed with it
    const update::Asset* sig = assetNamed(rel, sums->name + ".minisig");
    if (!sig) {
      out.error = sums->name + " is not signed";
      return res;
    }
    const update::HttpResult sg = net.fetch(sig->url);
    if (sg.status != 200) {
      out.error = httpError(sg, "the release signature");
      return res;
    }
    const update::SigResult v = update::verifyMinisign(sg.body, sr.body, net.keys, sums->name);
    if (v != update::SigResult::Ok) {
      out.error = std::string("the signature of ") + sums->name + " does not check out (" + update::describe(v) + ")";
      return res;
    }
  }
  const std::string want = update::checksumFor(sr.body, asset.name);
  if (want.empty()) {
    out.error = asset.name + " is not listed in " + sums->name;
    return res;
  }
  std::error_code ec;
  const fs::path d = fs::u8path(dir);
  fs::create_directories(d, ec);
  const fs::path part = d / (asset.name + ".part");
  if (!fetchChecked(net, asset, want, part, progress, cancel, kMaxMediaToolsBytes, out.error)) return res;
  const fs::path unpack = d / ".media-tools-new";
  fs::remove_all(unpack, ec);
  std::string ze;
  if (!extractZip(part.u8string(), unpack.u8string(), nullptr, &ze)) {
    fs::remove(part, ec);
    fs::remove_all(unpack, ec);
    out.error = "the ffmpeg archive could not be unpacked: " + ze;
    return res;
  }
  fs::remove(part, ec);
  // The archive holds ffmpeg[.exe], ffprobe[.exe] and LICENSES/ (at the top or in one folder).
  fs::path root = unpack;
  if (!fs::exists(root / exeName("ffmpeg"), ec))
    for (fs::directory_iterator it(unpack, ec), end; !ec && it != end; it.increment(ec))
      if (safefs::isDirAt(it->path()) && safefs::existsAt(it->path() / exeName("ffmpeg"))) root = it->path();
  const fs::path fresh = root / exeName("ffmpeg");
  if (!fs::is_regular_file(fresh, ec)) {
    fs::remove_all(unpack, ec);
    out.error = "the archive has no ffmpeg";
    return res;
  }
  makeRunnable(fresh);
  // It must run before it replaces anything.
  const std::string v = runVersion({fresh.u8string()});
  if (v.empty()) {
    fs::remove_all(unpack, ec);
    out.error = "the downloaded ffmpeg does not run on this computer";
    return res;
  }
  const std::string newVersion = ffmpegVersionOf(v);
  if (onlyNewer && !current.version.empty() && !newVersion.empty() && compareVersions(newVersion, current.version) <= 0) {
    fs::remove_all(unpack, ec);
    res.notNewer = true;
    out.ok = true;
    out.version = current.version;
    return res;
  }
  const fs::path target = d / exeName("ffmpeg"), previous = d / (exeName("ffmpeg") + ".previous");
  const bool had = fs::exists(target, ec);
  if (!swapIn(fresh, target, previous, out.error)) {
    fs::remove_all(unpack, ec);
    return res;
  }
  // And from its place (a moved program that the system stops there goes back at once).
  if (runVersion({target.u8string()}).empty()) {
    fs::remove(target, ec);
    if (had) fs::rename(previous, target, ec);
    fs::remove_all(unpack, ec);
    out.error = "the downloaded ffmpeg does not run on this computer";
    return res;
  }
  if (fs::is_regular_file(root / exeName("ffprobe"), ec)) {
    makeRunnable(root / exeName("ffprobe"));
    std::string pe;
    swapIn(root / exeName("ffprobe"), d / exeName("ffprobe"), d / (exeName("ffprobe") + ".previous"), pe);
  }
  if (fs::is_directory(root / "LICENSES", ec)) {
    fs::remove_all(d / "LICENSES-ffmpeg", ec);
    fs::rename(root / "LICENSES", d / "LICENSES-ffmpeg", ec);
  }
  fs::remove_all(unpack, ec);
  const std::string relVersion = update::toString(rel.version);
  FfmpegRecord rec;
  rec.version = newVersion;
  rec.release = relVersion;
  rec.checked = relVersion;
  writeFfmpegRecord(dir, rec);
  out.ok = true;
  out.path = target.u8string();
  out.version = newVersion.empty() ? v : newVersion;
  return res;
}

}  // namespace

InstallResult installFfmpeg(const Net& net, const std::string& dir, const Progress& progress, const std::atomic<bool>* cancel,
                            const update::Target& target) {
  InstallResult out;
  if (mediaToolsAsset("0", target).empty()) {
    out.error = "Gridline has no ffmpeg download for this system; " + systemPackagesHint();
    return out;
  }
  update::Release rel;
  update::Asset asset;
  if (!pickMediaRelease(net, target, rel, asset, out.error)) return out;
  return installFfmpegFrom(net, dir, rel, asset, progress, cancel, false, FfmpegRecord{}).r;
}

bool updateDue(bool on, int64_t lastCheck, int64_t now) {
  if (!on) return false;
  return lastCheck <= 0 || now < lastCheck || now - lastCheck >= 24 * 3600;
}

bool startupDue(bool updateAuto, bool toolsAuto, int64_t lastCheck, int64_t now, bool disabled) {
  return !disabled && updateAuto && updateDue(toolsAuto, lastCheck, now);
}

UpdateResult updateYtdlp(const Net& net, const std::string& dir, const std::string& currentVersion, const std::atomic<bool>* cancel,
                         const std::string& asset, const Progress& progress) {
  UpdateResult u;
  update::Release rel;
  if (!latestRelease(net, kYtdlpLatest, rel, u.error)) return u;
  u.checked = true;
  u.version = currentVersion;
  if (!rel.tag.empty() && rel.tag == currentVersion) return u;  // current
  const InstallResult r = installYtdlp(net, dir, progress, cancel, asset);
  if (!r.ok) {
    u.error = r.error;
    return u;
  }
  u.updated = true;
  u.version = r.version;
  return u;
}

// ---- ffmpeg's version ----

FfmpegRecord readFfmpegRecord(const std::string& dir) {
  FfmpegRecord r;
  if (dir.empty()) return r;
  {
    std::ifstream f(fs::u8path(dir) / "ffmpeg.version", std::ios::binary);
    for (std::string line; std::getline(f, line);) {
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
      const size_t sp = line.find(' ');
      if (sp == std::string::npos) continue;
      const std::string k = line.substr(0, sp), v = line.substr(sp + 1);
      if (k == "ffmpeg") r.version = v;
      else if (k == "release") r.release = v;
      else if (k == "checked") r.checked = v;
    }
  }
  if (r.version.empty()) {  // the app's own folder: "FFmpeg 9.0.2 (LGPL-2.1-or-later ...)" in SOURCES.txt
    std::ifstream f(fs::u8path(dir) / "SOURCES.txt", std::ios::binary);
    for (std::string line; std::getline(f, line);)
      if (line.rfind("FFmpeg ", 0) == 0) {
        std::string v = line.substr(7);
        v = v.substr(0, v.find(' '));
        if (update::parseVersion(v).valid) r.version = v;
        break;
      }
  }
  return r;
}

void writeFfmpegRecord(const std::string& dir, const FfmpegRecord& r) {
  std::error_code ec;
  fs::create_directories(fs::u8path(dir), ec);
  const fs::path p = fs::u8path(dir) / "ffmpeg.version", tmp = fs::u8path(dir) / "ffmpeg.version.new";
  {
    std::ofstream f(tmp, std::ios::binary);
    if (!r.version.empty()) f << "ffmpeg " << r.version << "\n";
    if (!r.release.empty()) f << "release " << r.release << "\n";
    if (!r.checked.empty()) f << "checked " << r.checked << "\n";
  }
  fs::rename(tmp, p, ec);
  if (ec) fs::remove(tmp, ec);
}

std::string ffmpegVersionOf(const std::string& line) {
  const std::string key = "version ";
  const size_t at = line.find(key);
  if (at == std::string::npos) return "";
  std::string v = line.substr(at + key.size());
  v = v.substr(0, v.find(' '));
  if (!v.empty() && (v[0] == 'n' || v[0] == 'N')) v.erase(0, 1);
  // "9.0.2", "9.0.2-static", "7.1.1-3ubuntu1": the numbers before the first character that is not
  // a digit or a dot.
  size_t end = 0;
  while (end < v.size() && (std::isdigit(static_cast<unsigned char>(v[end])) || v[end] == '.')) ++end;
  v = v.substr(0, end);
  while (!v.empty() && v.back() == '.') v.pop_back();
  return update::parseVersion(v).valid ? v : std::string();
}

FfmpegRecord currentFfmpeg(const Tool& ff, const std::string& installDir, const std::string& appVersion) {
  FfmpegRecord r;
  if (ff.found() && (ff.from == From::Installed || ff.from == From::Bundled)) {
    const std::string folder = fs::u8path(ff.path).parent_path().u8string();
    r = readFfmpegRecord(folder);
    if (ff.from == From::Bundled) {
      r.release = appVersion;
    } else if (r.release.empty() && !r.version.empty()) {
      // A copy of the app's own ffmpeg (macOS: made where the app's flag could not be removed).
      const FfmpegRecord own = readFfmpegRecord(bundledDir());
      if (own.version == r.version) r.release = appVersion;
    }
  }
  r.checked = readFfmpegRecord(installDir).checked;
  return r;
}

UpdateResult updateFfmpeg(const Net& net, const std::string& dir, const FfmpegRecord& current, const std::atomic<bool>* cancel,
                          const update::Target& target, const Progress& progress) {
  UpdateResult u;
  if (mediaToolsAsset("0", target).empty()) {
    u.error = "Gridline has no ffmpeg download for this system";
    return u;
  }
  update::Release rel;
  update::Asset asset;
  if (!pickMediaRelease(net, target, rel, asset, u.error)) return u;
  u.checked = true;
  u.version = current.version;
  // Nothing new since the release this ffmpeg came with, or since the last one looked at.
  const std::string newest = update::toString(rel.version);
  for (const std::string& seen : {current.release, current.checked}) {
    const update::Version s = update::parseVersion(seen);
    if (s.valid && update::compare(rel.version, s) <= 0) return u;
  }
  const FfmpegInstall r = installFfmpegFrom(net, dir, rel, asset, progress, cancel, true, current);
  if (!r.r.ok) {
    u.error = r.r.error;
    return u;
  }
  if (r.notNewer) {  // the same ffmpeg in a newer release: noted, so it is not downloaded again
    FfmpegRecord rec = readFfmpegRecord(dir);
    std::error_code ec;
    if (!fs::is_regular_file(fs::u8path(dir) / exeName("ffmpeg"), ec)) rec.version.clear(), rec.release.clear();
    rec.checked = newest;
    writeFfmpegRecord(dir, rec);
    return u;
  }
  u.updated = true;
  u.version = r.r.version;
  return u;
}

// ---- both at once ----

ToolsPlan planToolsUpdate(const Tool& yt, const Tool& ff, const std::string& installDir, const std::string& appVersion,
                          const update::Target& target, bool setupMissing) {
  ToolsPlan p;
  p.dir = installDir;
  p.target = target;
  const auto own = [](const Tool& t) { return t.found() && (t.from == From::Installed || t.from == From::Bundled); };
  if (own(yt) && !ytdlpAsset(target).empty()) {
    p.ytdlp = true;
    p.ytdlpVersion = recordedVersion(fs::u8path(yt.path).parent_path().u8string());
  }
  if (own(ff) && !mediaToolsAsset("0", target).empty()) {
    p.ffmpeg = true;
    p.ffmpegNow = currentFfmpeg(ff, installDir, appVersion);
  }
  // K-498: on the systems Gridline has the downloads for, a tool found nowhere is set up (the newest
  // release into `installDir`, through the same checks as an update; no version known, so any is new).
  if (setupMissing && !mediaToolsAsset("0", target).empty()) {
    if (!yt.found() && !ytdlpAsset(target).empty()) p.ytdlp = p.setupYtdlp = true;
    if (!ff.found()) p.ffmpeg = p.setupFfmpeg = true, p.ffmpegNow = FfmpegRecord{};
  }
  return p;
}

bool startupDue(bool updateAuto, bool toolsAuto, int64_t lastCheck, int64_t now, bool disabled, bool setsUp) {
  if (setsUp && updateAuto && toolsAuto && !disabled) return true;
  return startupDue(updateAuto, toolsAuto, lastCheck, now, disabled);
}

bool ToolsResult::complete() const {
  if (cancelled || timedOut) return false;
  const auto done = [](bool ran, const UpdateResult& u) { return !ran || (u.checked && u.error.empty()); };
  return done(ranYtdlp, ytdlp) && done(ranFfmpeg, ffmpeg);
}

std::string ToolsResult::summary() const {
  const auto line = [](const char* name, const UpdateResult& u, bool setup) {
    const std::string n = name;
    if (setup) {  // K-498: it was not there before
      if (u.updated) return n + " set up (" + u.version + ").";
      return n + " could not be set up: " + (u.error.empty() ? std::string("no newer download") : u.error) + ".";
    }
    if (u.updated) return n + " updated to " + u.version + ".";
    if (u.checked && u.error.empty()) return n + " is up to date" + (u.version.empty() ? std::string() : " (" + u.version + ")") + ".";
    if (u.checked) return n + " could not be updated: " + u.error + ".";
    return "Could not check " + n + ": " + u.error + ".";
  };
  std::string s;
  if (ranYtdlp) s += line("yt-dlp", ytdlp, setupYtdlp);
  if (ranFfmpeg) s += (s.empty() ? "" : " ") + line("FFmpeg", ffmpeg, setupFfmpeg);
  if (timedOut) s += (s.empty() ? "" : " ") + std::string("The check took too long and stopped; it runs again at the next start.");
  else if (cancelled) s += (s.empty() ? "" : " ") + std::string("Stopped.");
  if (s.empty()) s = "Nothing to update: the programs are not set up yet, or they are this computer's own.";
  return s;
}

ToolsResult updateTools(const Net& net, const ToolsPlan& plan, const std::atomic<bool>* cancel, const ToolsProgress& progress) {
  ToolsResult r;
  const auto stopped = [cancel] { return cancel && cancel->load(); };
  r.setupYtdlp = plan.setupYtdlp, r.setupFfmpeg = plan.setupFfmpeg;
  if (plan.ytdlp && !stopped()) {
    r.ranYtdlp = true;
    r.ytdlp = updateYtdlp(net, plan.dir, plan.ytdlpVersion, cancel, plan.ytdlpAsset, [&](int64_t g, int64_t t) {
      if (progress) progress(0, g, t);
    });
  }
  if (plan.ffmpeg && !stopped()) {
    r.ranFfmpeg = true;
    if (progress) progress(1, 0, -1);
    r.ffmpeg = updateFfmpeg(net, plan.dir, plan.ffmpegNow, cancel, plan.target, [&](int64_t g, int64_t t) {
      if (progress) progress(1, g, t);
    });
  }
  r.cancelled = stopped();
  return r;
}

// ---- in the background ----

struct ToolsUpdater::Shared {
  std::atomic<bool> cancel{false}, done{false}, timedOut{false};
  std::atomic<int> step{0};
  std::atomic<int64_t> got{0}, total{-1};
  std::mutex mu;
  ToolsResult result;
};

void ToolsUpdater::start(const Net& net, const ToolsPlan& plan, double timeoutSeconds) {
  auto s = std::make_shared<Shared>();
  s_ = s;
  using Clock = std::chrono::steady_clock;
  const Clock::time_point deadline =
      Clock::now() + std::chrono::milliseconds(static_cast<int64_t>(std::max(0.0, timeoutSeconds) * 1000.0));
  const bool limited = timeoutSeconds > 0;
  // Past the time limit: no new request, and the download in progress stops at its next piece.
  const auto late = [s, deadline, limited] {
    if (limited && Clock::now() >= deadline) {
      s->timedOut = true;
      s->cancel = true;
    }
    return s->cancel.load();
  };
  Net n = net;
  const update::Fetcher realFetch = net.fetch;
  n.fetch = [realFetch, late](const std::string& url) {
    if (late()) {
      update::HttpResult h;
      h.offline = true;
      h.error = "stopped";
      return h;
    }
    return realFetch(url);
  };
  std::thread([s, n, plan, late] {
    threads::setName("gl-mediatools");
    ToolsResult r = updateTools(n, plan, &s->cancel, [s, late](int step, int64_t g, int64_t t) {
      s->step = step;
      s->got = g;
      s->total = t;
      late();
    });
    r.timedOut = s->timedOut.load();
    r.cancelled = r.cancelled || s->cancel.load();
    {
      std::lock_guard<std::mutex> lk(s->mu);
      s->result = std::move(r);
    }
    s->done = true;
  }).detach();
}

ToolsUpdater::~ToolsUpdater() {
  if (!s_ || s_->done) return;
  s_->cancel = true;
  waitFor(2.0);  // then it ends by itself (it holds its own share of the state)
}

bool ToolsUpdater::finished() const { return s_ && s_->done.load(); }

bool ToolsUpdater::waitFor(double seconds) const {
  if (!s_) return true;
  const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int64_t>(std::max(0.0, seconds) * 1000.0));
  while (!s_->done) {
    if (std::chrono::steady_clock::now() >= until) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return true;
}

void ToolsUpdater::cancel() {
  if (s_) s_->cancel = true;
}

int ToolsUpdater::step() const { return s_ ? s_->step.load() : 0; }
int64_t ToolsUpdater::got() const { return s_ ? s_->got.load() : 0; }
int64_t ToolsUpdater::total() const { return s_ ? s_->total.load() : -1; }

ToolsResult ToolsUpdater::result() const {
  if (!s_) return ToolsResult{};
  std::lock_guard<std::mutex> lk(s_->mu);
  return s_->result;
}


Net fakeNet(const std::string& toolPath, int stepMs) {
  const update::Target t = update::currentTarget();
  // The archive: the tool as ffmpeg (and ffprobe), with a licence folder.
  std::string zipBytes;
  {
    std::error_code ec;
    const fs::path zp = fs::temp_directory_path(ec) / ("gridline-fake-media-tools-" + std::to_string(platform::processId()) + ".zip");
    ZipWriter z;
    if (z.open(zp.u8string()) && z.addFile(exeName("ffmpeg"), toolPath) && z.addFile(exeName("ffprobe"), toolPath) &&
        z.add("LICENSES/README.txt", std::vector<uint8_t>{'f', 'a', 'k', 'e', '\n'}) && z.close()) {
      std::ifstream f(zp, std::ios::binary);
      std::stringstream ss;
      ss << f.rdbuf();
      zipBytes = ss.str();
    }
    fs::remove(zp, ec);
  }
  std::string toolBytes;
  {
    std::ifstream f(fs::u8path(toolPath), std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    toolBytes = ss.str();
  }
  const std::string yName = ytdlpAsset(t).empty() ? std::string("yt-dlp") : ytdlpAsset(t);
  update::Release y;
  y.tag = "2099.01.01";
  y.name = "yt-dlp 2099.01.01";
  y.assets = {{yName, "fake://yt-dlp/" + yName, static_cast<int64_t>(toolBytes.size())}, {"SHA2-256SUMS", "fake://yt-dlp/SHA2-256SUMS", 100}};
  const std::string ySums = update::sha256Hex(toolBytes) + "  " + yName + "\n";
  update::Release g;
  g.tag = "v9.9.9";
  g.name = "Gridline 9.9.9";
  const std::string gName = mediaToolsAsset("9.9.9", t);
  g.assets = {{gName.empty() ? std::string("none.zip") : gName, "fake://gridline/" + gName, static_cast<int64_t>(zipBytes.size())},
              {"Gridline-9.9.9-SHA256SUMS", "fake://gridline/SHA256SUMS", 100}};
  const std::string gSums = update::sha256Hex(zipBytes) + "  " + gName + "\n";
  const std::string yJson = update::releaseJson(y), gJson = "[" + update::releaseJson(g) + "]";
  Net n;
  n.keys.clear();  // its checksum list is not signed
  n.fetch = [=](const std::string& url) {
    update::HttpResult r;
    r.status = 200;
    if (url == kYtdlpLatest) r.body = yJson;
    else if (url == update::kListUrl) r.body = gJson;
    else if (url == "fake://yt-dlp/SHA2-256SUMS") r.body = ySums;
    else if (url == "fake://gridline/SHA256SUMS") r.body = gSums;
    else r.status = 404;
    return r;
  };
  n.download = [=](const std::string& url, const std::string& path, const std::function<void(int64_t, int64_t)>& progress,
                   const std::atomic<bool>* cancel, std::string* err) {
    const std::string& bytes = url.rfind("fake://gridline/", 0) == 0 ? zipBytes : toolBytes;
    std::ofstream f(fs::u8path(path), std::ios::binary);
    const size_t step = bytes.size() / 10 + 1;
    for (size_t at = 0; at < bytes.size(); at += step) {
      if (cancel && cancel->load()) {
        if (err) *err = "cancelled";
        return false;
      }
      f.write(bytes.data() + at, static_cast<std::streamsize>(std::min(step, bytes.size() - at)));
      if (progress) progress(static_cast<int64_t>(std::min(at + step, bytes.size())), static_cast<int64_t>(bytes.size()));
      if (stepMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));
    }
    return static_cast<bool>(f);
  };
  return n;
}

std::string setupLead(const std::string& error) {
  std::string yourself = systemPackagesHint();  // "... install them with: <command>"
  const size_t colon = yourself.find(": ");
  yourself = "install yt-dlp and FFmpeg yourself" + (colon == std::string::npos ? std::string() : " (" + yourself.substr(colon + 2) + ")");
  if (error.find("could not reach") != std::string::npos)
    return "The downloads could not start: check the internet connection and try again.";
  if (error.find("limiting requests") != std::string::npos) return "GitHub is busy right now: try again in an hour.";
  if (error.find("checksum") != std::string::npos)
    return "A download did not match its published checksum and was not used. Try again later.";
  if (error.find("does not run") != std::string::npos || error.find("no download") != std::string::npos ||
      error.find("no ffmpeg") != std::string::npos || error.find("python3") != std::string::npos)
    return "Gridline cannot set up the programs on this computer: " + yourself + ".";
  return "Try again with Reinstall the tools in Settings > File > Import from URL, or " + yourself + ".";
}

bool quarantined(const std::string& path) {
#if defined(__APPLE__)
  return getxattr(fs::u8path(path).u8string().c_str(), "com.apple.quarantine", nullptr, 0, 0, 0) >= 0;
#else
  (void)path;
  return false;
#endif
}

bool clearQuarantine(const std::string& path) {
#if defined(__APPLE__)
  if (!quarantined(path)) return true;
  removexattr(fs::u8path(path).u8string().c_str(), "com.apple.quarantine", 0);
  return !quarantined(path);
#else
  (void)path;
  return true;
#endif
}

Tool unblock(const Tool& t, const std::string& installDir, std::string* err) {
  if (!t.found() || (t.from != From::Bundled && t.from != From::Installed)) return t;
  const fs::path p = fs::u8path(t.path);
  const bool isFfmpeg = p.filename().u8string() == exeName("ffmpeg");
  // ffmpeg's companion: yt-dlp runs ffprobe from the same folder.
  std::vector<fs::path> files = {p};
  std::error_code ec;
  if (isFfmpeg && fs::is_regular_file(p.parent_path() / exeName("ffprobe"), ec)) files.push_back(p.parent_path() / exeName("ffprobe"));
  bool flagged = false;
  for (const auto& f : files) flagged = flagged || quarantined(f.u8string());
  if (!flagged) return t;
  bool cleared = true;
  for (const auto& f : files) cleared = clearQuarantine(f.u8string()) && cleared;
  if (cleared) return t;
  // The folder cannot be changed: a copy without the flag in Gridline's own tools folder.
  if (installDir.empty() || fs::u8path(installDir) == p.parent_path()) {
    if (err) *err = "macOS blocks " + p.filename().u8string() + " (downloaded file) and its flag cannot be removed";
    return Tool{};
  }
  const fs::path d = fs::u8path(installDir);
  fs::create_directories(d, ec);
  for (const auto& f : files) {
    const fs::path to = d / f.filename();
    std::error_code e2;
    const bool same = fs::is_regular_file(to, e2) && fs::file_size(to, e2) == fs::file_size(f, e2) && !quarantined(to.u8string());
    if (same) continue;
    const fs::path part = d / (f.filename().u8string() + ".copy");
    fs::remove(part, e2);
    fs::copy_file(f, part, fs::copy_options::overwrite_existing, e2);
    if (e2) {
      if (err) *err = "could not copy " + f.filename().u8string() + " into " + installDir + " (" + e2.message() + ")";
      fs::remove(part, e2);
      return Tool{};
    }
    makeRunnable(part);
    if (!clearQuarantine(part.u8string())) {
      if (err) *err = "could not remove macOS's download flag from " + part.u8string();
      fs::remove(part, e2);
      return Tool{};
    }
    fs::rename(part, to, e2);
    if (e2) {
      if (err) *err = "could not put " + to.u8string() + " in place (" + e2.message() + ")";
      fs::remove(part, e2);
      return Tool{};
    }
  }
  if (!isFfmpeg) {  // the copy keeps its version for the update check
    const std::string v = recordedVersion(p.parent_path().u8string());
    if (!v.empty() && recordedVersion(installDir).empty()) writeText(d / "yt-dlp.version", v);
  } else if (t.from == From::Bundled) {  // the copy is the app's ffmpeg: its version, the day's check kept
    FfmpegRecord rec = readFfmpegRecord(p.parent_path().u8string());
    rec.release.clear();
    rec.checked = readFfmpegRecord(installDir).checked;
    writeFfmpegRecord(installDir, rec);
  }
  return Tool{From::Installed, (d / p.filename()).u8string(), t.prefix};
}

namespace {

// The folders the runtimes' own installers and version managers use in the home folder, which an
// app started from the Finder or a desktop menu does not have on its PATH.
std::vector<fs::path> homeRuntimeDirs(const std::string& name) {
  std::vector<fs::path> d;
  const std::string home = envStr("HOME").empty() ? envStr("USERPROFILE") : envStr("HOME");
  if (home.empty()) return d;
  const fs::path h = fs::u8path(home);
  if (name == "deno") d.push_back(h / ".deno" / "bin");
  if (name == "bun") d.push_back(h / ".bun" / "bin");
  if (name == "node") {
    // nvm: the newest installed version (by its major, minor, patch numbers)
    std::error_code ec;
    fs::path best;
    std::vector<long> bestV;
    for (fs::directory_iterator it(h / ".nvm" / "versions" / "node", ec), end; !ec && it != end; it.increment(ec)) {
      std::string v = it->path().filename().u8string();
      if (!v.empty() && v[0] == 'v') v.erase(0, 1);
      std::vector<long> nums;
      std::stringstream ss(v);
      for (std::string part; std::getline(ss, part, '.');) nums.push_back(std::strtol(part.c_str(), nullptr, 10));
      if (best.empty() || nums > bestV) best = it->path(), bestV = nums;
    }
    if (!best.empty()) d.push_back(best / "bin");
    d.push_back(h / ".volta" / "bin");
    d.push_back(h / ".local" / "share" / "fnm" / "aliases" / "default" / "bin");
  }
  d.push_back(h / ".local" / "bin");
  d.push_back(h / ".local" / "share" / "mise" / "shims");
  d.push_back(h / ".asdf" / "shims");
#if defined(_WIN32)
  if (name == "node")
    if (const std::string pf = envStr("ProgramFiles"); !pf.empty()) d.push_back(fs::u8path(pf) / "nodejs");
#endif
  return d;
}

// `name` on the PATH, then in the home folder's runtime folders, then in the usual system places.
std::string findRuntime(const std::string& name) {
  const std::string path = envStr("PATH");
#if defined(_WIN32)
  const char sep = ';';
#else
  const char sep = ':';
#endif
  std::stringstream ss(path);
  for (std::string d; std::getline(ss, d, sep);)
    if (!d.empty() && runnable(fs::u8path(d) / exeName(name))) return (fs::u8path(d) / exeName(name)).u8string();
  for (const fs::path& d : homeRuntimeDirs(name))
    if (runnable(d / exeName(name))) return (d / exeName(name)).u8string();
  return findOnSystem(name);
}

}  // namespace

std::vector<std::string> jsRuntimeArgs() {
  for (const char* name : {"deno", "node", "bun"}) {
    const std::string p = findRuntime(name);
    if (!p.empty()) return {"--js-runtimes", std::string(name) + ":" + p};
  }
  return {};
}

std::string systemPackagesHint() {
  const update::Target t = update::currentTarget();
  if (t.os == "freebsd") return "install them with: pkg install yt-dlp ffmpeg";
  if (t.os == "openbsd") return "install them with: pkg_add yt-dlp ffmpeg";
  if (t.os == "netbsd") return "install them with: pkgin install yt-dlp ffmpeg";
  if (t.os == "macos") return "or install them with: brew install yt-dlp ffmpeg";
  if (t.os == "windows") return "or install them with: winget install yt-dlp.yt-dlp Gyan.FFmpeg";
  return "or install them with your package manager (yt-dlp, ffmpeg)";
}

}  // namespace gl::mediatools
