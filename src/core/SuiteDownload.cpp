// Gridline - K-484: downloading single Gridline Suite plugins out of the release's zips (SuiteDownload.h).
#include "SuiteDownload.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include "Json.h"
#include "Platform.h"
#include "Sha256.h"
#include "Zip.h"

namespace fs = std::filesystem;

namespace gl::suite::download {

namespace {

bool fail(std::string* err, const std::string& m) {
  if (err) *err = m;
  return false;
}

std::string formatDir(const std::string& fmt) {
  if (fmt == "vst3") return "VST3";
  if (fmt == "clap") return "CLAP";
  return "Components";
}

std::string formatWord(const std::string& fmt) { return fmt == "component" ? "au" : fmt; }

std::string formatTitle(const std::string& fmt) {
  if (fmt == "vst3") return "VST3";
  if (fmt == "clap") return "CLAP";
  return "Audio Unit";
}

bool startsWith(const std::string& s, const std::string& p) { return s.size() >= p.size() && s.compare(0, p.size(), p) == 0; }

// A path inside a zip that stays inside the folder it is unpacked to: relative, '/' separators, no
// empty, "." or ".." part, no drive or stream colon, no control characters.
bool safeMemberPath(const std::string& p) {
  if (p.empty() || p.size() > 1024 || p[0] == '/' || p.find('\\') != std::string::npos || p.find(':') != std::string::npos) return false;
  for (char c : p)
    if (static_cast<unsigned char>(c) < 0x20) return false;
  size_t a = 0;
  while (a <= p.size()) {
    size_t b = p.find('/', a);
    if (b == std::string::npos) b = p.size();
    const std::string part = p.substr(a, b - a);
    if (part.empty() || part == "." || part == "..") return false;
    a = b + 1;
  }
  return true;
}

bool isLink(const ZipEntry& e) { return e.madeBy == 3 && ((e.attr >> 16) & 0170000) == 0120000; }
bool isExecutable(const ZipEntry& e) { return e.madeBy == 3 && ((e.attr >> 16) & 0111) != 0; }

}  // namespace

// ---------------------------------------------------------------- the list

bool parseList(const std::string& json, const update::Release& release, std::vector<Archive>& out, std::string* err) {
  out.clear();
  Json j;
  if (!jsonParse(json, j) || !j.is(Json::Type::Object)) return fail(err, "the release's file list is not readable");
  const Json* files = j.find("files");
  if (!files || !files->is(Json::Type::Array)) return fail(err, "the release's file list has no files");
  for (const Json& f : files->array) {
    if (!f.is(Json::Type::Object)) continue;
    const Json* members = f.find("members");
    const std::string product = f.text("product", ""), kind = f.text("kind", "");
    if (!members || !members->is(Json::Type::Array) || (product != "suite" && product != "mini") || kind != "all") continue;
    Archive a;
    a.name = f.text("name", "");
    a.product = product;
    a.system = f.text("system", "");
    a.format = f.text("format", "");
    a.size = jsonInt<uint64_t>(f.num("size", 0));
    for (const update::Asset& as : release.assets)
      if (as.name == a.name) a.url = as.url;
    if (a.name.empty() || a.url.empty() || a.size == 0) continue;  // not in this release
    for (const Json& m : members->array) {
      Member mm;
      mm.path = m.text("path", "");
      mm.size = jsonInt<uint64_t>(m.num("size", 0));
      mm.sha256 = m.text("sha256", "");
      if (!safeMemberPath(mm.path) || mm.sha256.size() != 64) return fail(err, "the release's file list names an unsafe or unchecked file: " + mm.path);
      a.members.push_back(std::move(mm));
    }
    out.push_back(std::move(a));
  }
  return true;
}

ListResult fetchList(const update::Fetcher& fetch, const update::Release& release, const std::vector<update::MinisignKey>& keys) {
  ListResult r;
  const update::Asset* sums = update::checksumAsset(release);
  if (!sums) {
    r.error = "the release has no checksum list";
    return r;
  }
  const update::HttpResult sr = fetch(sums->url);
  if (sr.status != 200) {
    r.error = sr.offline ? "could not reach GitHub" : "could not read " + sums->name;
    return r;
  }
  if (!keys.empty()) {  // this build carries a release key: the checksum list must be signed with it
    const update::Asset* sig = nullptr;
    for (const update::Asset& a : release.assets)
      if (a.name == sums->name + ".minisig") sig = &a;
    if (!sig) {
      r.error = sums->name + " is not signed";
      return r;
    }
    const update::HttpResult sg = fetch(sig->url);
    const update::SigResult v = sg.status == 200 ? update::verifyMinisign(sg.body, sr.body, keys, sums->name) : update::SigResult::Malformed;
    if (v != update::SigResult::Ok) {
      r.error = "the signature of " + sums->name + " does not check out";
      return r;
    }
  }
  const update::Asset* list = nullptr;
  for (const update::Asset& a : release.assets)
    if (startsWith(a.name, "Gridline-") && a.name.size() > 15 && a.name.compare(a.name.size() - 15, 15, "-downloads.json") == 0) list = &a;
  if (!list) {
    r.error = "the release has no list of its files";
    return r;
  }
  const std::string want = update::checksumFor(sr.body, list->name);
  if (want.empty()) {
    r.error = list->name + " is not listed in " + sums->name;
    return r;
  }
  const update::HttpResult lr = fetch(list->url);
  if (lr.status != 200) {
    r.error = lr.offline ? "could not reach GitHub" : "could not read " + list->name;
    return r;
  }
  if (update::sha256Hex(lr.body) != want) {
    r.error = list->name + " does not match " + sums->name;
    return r;
  }
  if (!parseList(lr.body, release, r.archives, &r.error)) return r;
  r.ok = true;
  return r;
}

// ---------------------------------------------------------------- this computer

Machine machineFor(const update::Target& t) {
  Machine m;
  if (t.os == "macos") {
    m.family = "macos";
    m.binDir = "MacOS";
  } else if (t.os == "windows") {
    m.family = "windows";
    m.label = t.arch == "aarch64" ? "arm64" : "x64";
    m.binDir = t.arch == "aarch64" ? "arm64-win" : "x86_64-win";
  } else if (t.os == "linux") {
    m.family = "linux";
    m.label = t.arch;
    m.binDir = t.arch + "-linux";
  } else {
    m.family = "bsd";
    m.label = t.os + "-" + t.arch;
    m.binDir = t.arch + "-linux";  // the BSDs' bundles use the Linux folder name (CMakeLists.txt, vst3::bundleArchFolder)
  }
  return m;
}

std::vector<std::string> formatsFor(const Machine& m) {
  if (m.family == "macos") return {"vst3", "clap", "component"};
  return {"vst3", "clap"};
}

const Archive* archiveFor(const std::vector<Archive>& list, const std::string& product, const Machine& m, const std::string& fmt,
                          const std::string& root) {
  const std::string system = m.family == "macos" ? "macos" : m.family == "bsd" ? m.label : m.family + "-" + m.label;
  const Archive *family = nullptr, *first = nullptr;
  for (const Archive& a : list) {
    if (a.product != product) continue;
    if (a.format == formatWord(fmt) && a.system == system) {
      if (!pluginMembers(a, root, m).empty()) return &a;
      if (!first) first = &a;
    }
    if (a.format.empty() && (a.system == m.family || a.system == system)) family = &a;
  }
  return first ? first : family;
}

std::string pluginRoot(const std::string& suiteName, const Machine& m, const std::string& fmt, const std::string& file) {
  const std::string name = file + "." + fmt, dir = formatDir(fmt);
  if (m.family == "macos") return suiteName + "/" + dir + "/" + suiteName + "/" + name;
  if (m.family == "bsd") return suiteName + "/" + m.label + "/" + dir + "/" + suiteName + "/" + name;
  if (fmt == "vst3") return suiteName + "/VST3/" + suiteName + "/" + name;
  return suiteName + "/CLAP/" + m.label + "/" + suiteName + "/" + name;
}

std::string placeIn(const std::string& suiteName, const std::string& fmt, const std::string& file) {
  if (fmt == "component") return "Gridline " + file + ".component";
  return suiteName + "/" + file + "." + fmt;
}

std::vector<const Member*> pluginMembers(const Archive& a, const std::string& root, const Machine& m) {
  std::vector<const Member*> out;
  const std::string below = root + "/", contents = root + "/Contents/";
  for (const Member& mm : a.members) {
    if (mm.path != root && !startsWith(mm.path, below)) continue;
    if (startsWith(mm.path, contents)) {  // a VST3 bundle that carries several processors: only this one's binaries
      const std::string rest = mm.path.substr(contents.size());
      const std::string seg = rest.substr(0, rest.find('/'));
      const bool binary = seg.size() > 4 && (seg.find("-win") != std::string::npos || seg.find("-linux") != std::string::npos ||
                                             seg.find("-freebsd") != std::string::npos || seg.find("-openbsd") != std::string::npos ||
                                             seg.find("-netbsd") != std::string::npos);
      if (binary && seg != m.binDir && rest.find('/') != std::string::npos) continue;
    }
    out.push_back(&mm);
  }
  return out;
}

// ---------------------------------------------------------------- byte ranges

RangeSource::RangeSource(std::string url, uint64_t size, RangeFetcher fetch, const std::atomic<bool>* cancel)
    : url_(std::move(url)), size_(size), fetch_(std::move(fetch)), cancel_(cancel) {}

void RangeSource::hint(uint64_t offset, uint64_t length) {
  hintAt_ = std::min(offset, size_);
  hintLen_ = std::min(length, size_ - hintAt_);
}

bool RangeSource::fill(uint64_t offset, uint64_t length, std::string* err) {
  failure_.clear();
  if (request(offset, length, &failure_)) return true;
  return fail(err, failure_);
}

bool RangeSource::request(uint64_t offset, uint64_t length, std::string* err) {
  if (cancel_ && cancel_->load()) return fail(err, remotefs::kCancelled);
  if (fetched_ + length > budget_)
    return fail(err, "the download would need more than the picked plugins (the zip does not match the release's list)");
  RangeAnswer a = fetch_(url_, offset, length);
  ++requests_;
  if (a.status != 206) {
    if (a.status == 200) return fail(err, "the server sent the whole file instead of the part asked for: stopped");
    if (a.status == 0) return fail(err, a.offline ? "could not reach the server" : a.error.empty() ? "the download failed" : a.error);
    return fail(err, "the server answered " + std::to_string(a.status));
  }
  if (a.body.size() != length || a.first != offset || (a.total != 0 && a.total != size_))
    return fail(err, "the server sent another part than the one asked for");
  fetched_ += a.body.size();
  if (onBytes) onBytes(a.body.size());
  cacheAt_ = offset;
  cache_ = std::move(a.body);
  return true;
}

int64_t RangeSource::readAt(uint64_t offset, void* out, size_t n, std::string* err) {
  if (offset >= size_ || n == 0) return 0;
  n = static_cast<size_t>(std::min<uint64_t>(n, size_ - offset));
  // What is left of the last answer goes out first, also when it is less than asked for (the caller reads
  // on): fetching those bytes again would count them twice, and a plugin larger than one request then ran
  // over the limit.
  const bool cached = offset >= cacheAt_ && offset - cacheAt_ < cache_.size();
  if (!cached) {
    uint64_t len = n;
    if (offset >= hintAt_ && offset < hintAt_ + hintLen_)  // inside the region read next: large requests
      len = std::max<uint64_t>(n, std::min<uint64_t>(hintAt_ + hintLen_ - offset, kRangeChunk));
    if (!fill(offset, len, err)) return -1;
  }
  const size_t at = static_cast<size_t>(offset - cacheAt_);
  const size_t take = std::min(n, cache_.size() - at);
  std::memcpy(out, cache_.data() + at, take);
  return static_cast<int64_t>(take);
}

// ---------------------------------------------------------------- installing

namespace {

struct Job {
  const Pick* pick = nullptr;
  const Archive* archive = nullptr;
  std::string root;  // inside the zip
  std::vector<const Member*> members;
  std::vector<ZipEntry> entries;  // matched to members, same order
  std::string dest;               // <folder>/<placeIn>
};

std::string fingerprintText(std::vector<std::pair<std::string, std::string>> files) {
  std::sort(files.begin(), files.end());
  std::string t;
  for (const auto& [path, sha] : files) t += path + " " + sha + "\n";
  return files.empty() ? std::string() : sha256Hex(t.data(), t.size());
}

std::string label(const Pick& p) { return p.name + " (" + formatTitle(p.format) + ")"; }

std::string folderFor(const Folders& to, const std::string& fmt) { return fmt == "vst3" ? to.vst3 : fmt == "clap" ? to.clap : to.au; }

// Beside its place, under a name no music program takes for a plugin (it starts with a dot and has no plugin's ending).
fs::path besideOf(const fs::path& to) {
  std::string name = to.filename().u8string();
  std::replace(name.begin(), name.end(), '.', '-');
  return to.parent_path() / fs::u8path(kNewPrefix + name);
}

// Every file of it written through to the disk; false when the system says some were lost.
bool onDisk(const fs::path& p) {
  std::error_code ec;
  if (fs::is_regular_file(fs::symlink_status(p, ec))) return platform::syncFile(p.u8string());
  for (fs::recursive_directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec))
    if (fs::is_regular_file(it->symlink_status(ec)) && !platform::syncFile(it->path().u8string())) return false;
  return !ec;
}

// Moves a plugin into its place. Only a rename puts it there, so a program ended at any moment leaves no part of a
// plugin under its name: from another file system it is first copied beside its place. An older one is there until
// the new one is whole.
bool moveInto(const fs::path& from, const fs::path& to, std::string* err) {
  std::error_code ec;
  fs::create_directories(to.parent_path(), ec);
  const fs::path fresh = besideOf(to), old = fs::u8path(to.u8string() + kOldSuffix);
  fs::remove_all(fresh, ec);
  settleReplaced(old.u8string());
  fs::rename(from, fresh, ec);
  if (ec) {  // another file system: copy, then remove the source
    ec.clear();
    fs::copy(from, fresh, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
    if (ec) {
      fs::remove_all(fresh, ec);
      return fail(err, "cannot write " + to.u8string());
    }
    fs::remove_all(from, ec);
  }
  if (!onDisk(fresh)) {  // (its bytes before its name: also a power cut leaves the older one or the whole new one)
    fs::remove_all(fresh, ec);
    return fail(err, "cannot write " + to.u8string());
  }
  const bool had = fs::exists(to, ec);
  if (had) {
    fs::rename(to, old, ec);
    if (ec) {
      const std::string why = ec.message();
      fs::remove_all(fresh, ec);
      return fail(err, "cannot replace " + to.u8string() + " (" + why + ")");
    }
  }
  fs::rename(fresh, to, ec);
  if (ec) {
    if (had) fs::rename(old, to, ec);
    fs::remove_all(fresh, ec);
    return fail(err, "cannot write " + to.u8string());
  }
  fs::remove_all(old, ec);
  return true;
}

}  // namespace

void settleReplaced(const std::string& replaced) {
  const std::string suffix = kOldSuffix;
  if (replaced.size() <= suffix.size() || replaced.compare(replaced.size() - suffix.size(), suffix.size(), suffix) != 0) return;
  std::error_code ec;
  const fs::path old = fs::u8path(replaced), place = fs::u8path(replaced.substr(0, replaced.size() - suffix.size()));
  if (!fs::exists(old, ec)) return;
  if (fs::exists(place, ec)) fs::remove_all(old, ec);
  else fs::rename(old, place, ec);
}

std::string fingerprintOf(const std::string& path) {
  std::error_code ec;
  const fs::path p = fs::u8path(path);
  const fs::file_status st = fs::symlink_status(p, ec);
  if (ec) return std::string();
  std::vector<std::pair<std::string, std::string>> files;
  const auto add = [&](const fs::path& f, const std::string& name) {
    const std::string sha = sha256File(f.u8string());
    if (sha.empty()) return false;
    files.emplace_back(name, sha);
    return true;
  };
  if (fs::is_regular_file(st)) return add(p, std::string()) ? fingerprintText(std::move(files)) : std::string();
  if (!fs::is_directory(st)) return std::string();
  for (fs::recursive_directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) {
    const fs::file_status s = it->symlink_status(ec);
    if (ec) return std::string();
    if (fs::is_directory(s) || it->path().filename() == ".DS_Store") continue;
    if (!fs::is_regular_file(s) || !add(it->path(), it->path().lexically_relative(p).generic_u8string())) return std::string();
  }
  return ec ? std::string() : fingerprintText(std::move(files));
}

Result install(const std::vector<Archive>& list, const std::vector<Pick>& picks, const Machine& m, const Folders& to, const RangeFetcher& fetch,
               const Options& opt) {
  Result res;
  std::vector<Job> jobs;
  for (const Pick& p : picks) {
    Job j;
    j.pick = &p;
    j.root = pluginRoot(p.suiteName, m, p.format, p.file);
    j.archive = archiveFor(list, p.product, m, p.format, j.root);
    if (!j.archive) {
      res.error = "this release has no " + formatTitle(p.format) + " download of " + p.name + " for this computer";
      res.failed = label(p);
      return res;
    }
    j.members = pluginMembers(*j.archive, j.root, m);
    if (j.members.empty()) {
      res.error = j.archive->name + " has no " + label(p);
      res.failed = label(p);
      return res;
    }
    const std::string folder = folderFor(to, p.format);
    if (folder.empty()) {
      res.error = "no plug-in folder for " + formatTitle(p.format);
      res.failed = label(p);
      return res;
    }
    j.dest = (fs::u8path(folder) / fs::u8path(placeIn(p.suiteName, p.format, p.file))).u8string();
    jobs.push_back(std::move(j));
  }
  std::error_code ec;
  const fs::path work = fs::u8path(to.temp.empty() ? (fs::temp_directory_path(ec) / "gridline-suite-download").u8string() : to.temp);
  fs::remove_all(work, ec);
  fs::create_directories(work, ec);
  struct Cleanup {
    fs::path p;
    ~Cleanup() {
      std::error_code e;
      fs::remove_all(p, e);
    }
  } cleanup{work};

  // Every zip's directory first (the progress knows the whole size before the first plugin), then the
  // picked plugins' entries only.
  std::map<const Archive*, std::vector<Job*>> byArchive;
  for (Job& j : jobs) byArchive[j.archive].push_back(&j);
  Progress prog;
  uint64_t needAll = 0;
  std::map<const Archive*, std::unique_ptr<RangeSource>> sources;
  for (auto& [archive, js] : byArchive) {
    sources[archive] = std::make_unique<RangeSource>(archive->url, archive->size, fetch, opt.cancel);
    RangeSource& src = *sources[archive];
    src.onBytes = [&](uint64_t n) {
      prog.done += n;
      if (opt.progress) opt.progress(prog);
    };
    // The directory: at most the end record (64 KB) and an entry per listed file and per folder on its
    // way (a VST3 bundle has more folders than files).
    size_t longest = 0;
    std::set<std::string> folders;
    for (const Member& mm : archive->members) {
      longest = std::max(longest, mm.path.size());
      for (size_t s = mm.path.rfind('/'); s != std::string::npos && s > 0; s = mm.path.rfind('/', s - 1))
        if (!folders.insert(mm.path.substr(0, s)).second) break;  // (its own parents are in already)
    }
    const size_t maxEntries = archive->members.size() + folders.size() + 64;
    const uint64_t dirCap = 4096 + static_cast<uint64_t>(maxEntries) * (46 + 64 + longest);
    src.allow(22 + 65535 + 76 + dirCap);
    prog.current = archive->name;
    std::vector<ZipEntry> entries;
    std::string err;
    if (!readZipDirectory(src, entries, &err, true)) {
      if (!src.failure().empty()) err = src.failure();
      res.error = err == remotefs::kCancelled ? "cancelled" : archive->name + ": " + err;
      res.downloaded = prog.done;
      return res;
    }
    if (entries.size() > maxEntries) {
      res.error = archive->name + ": its directory does not match the release's list";
      return res;
    }
    std::map<std::string, const ZipEntry*> byName;
    for (const ZipEntry& e : entries) byName[e.name] = &e;
    uint64_t need = 0;
    for (Job* j : js) {
      for (const Member* mm : j->members) {
        auto it = byName.find(mm->path);
        const ZipEntry* e = it == byName.end() ? nullptr : it->second;
        std::string why;
        if (!e) why = "is missing";
        else if (e->encrypted) why = "is encrypted";
        else if (e->method != 0 && e->method != 8) why = "uses an unsupported compression";
        else if (isLink(*e)) why = "is a link";
        else if (e->size != mm->size) why = "has another size than listed";
        else if (e->packed > e->size + e->size / 64 + 1024 || e->offset >= archive->size) why = "is damaged";
        if (!why.empty()) {
          res.error = label(*j->pick) + ": " + mm->path + " " + why + " in " + archive->name;
          res.failed = label(*j->pick);
          return res;
        }
        j->entries.push_back(*e);
        need += 30 + e->name.size() + 1024 + e->packed;
      }
    }
    needAll += need;
    src.allow(need);
  }
  prog.total = prog.done + needAll;
  for (auto& [archive, js] : byArchive) {
    RangeSource& src = *sources[archive];
    std::string err;
    for (Job* j : js) {
      prog.current = label(*j->pick);
      // Entries in file order, each read in a few large requests.
      std::vector<size_t> order(j->entries.size());
      for (size_t i = 0; i < order.size(); ++i) order[i] = i;
      std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return j->entries[a].offset < j->entries[b].offset; });
      const fs::path into = work / fs::u8path(j->pick->product + "-" + j->pick->format + "-" + j->pick->file);
      for (size_t k : order) {
        const ZipEntry& e = j->entries[k];
        // The entry exactly (a local header with extra fields beyond the directory's name costs one
        // small request more): never a byte of the next entry.
        src.hint(e.offset, 30 + e.name.size() + e.packed);
        std::vector<std::string> files;
        ZipExtractOptions xo;
        xo.watch.cancel = opt.cancel;
        if (!extractZipEntries(src, {e}, into.u8string(), &files, xo, &err) || files.size() != 1) {
          if (!src.failure().empty()) err = src.failure();
          res.error = err == remotefs::kCancelled ? "cancelled" : label(*j->pick) + ": " + err;
          res.failed = err == remotefs::kCancelled ? "" : label(*j->pick);
          res.downloaded = prog.done;
          return res;
        }
        // Checked against the release's list before it goes anywhere near a plug-in folder.
        if (sha256File(files[0]) != j->members[k]->sha256) {
          res.error = label(*j->pick) + ": a downloaded file does not match the release's list (" + j->members[k]->path + ")";
          res.failed = label(*j->pick);
          res.downloaded = prog.done;
          return res;
        }
        fs::permissions(fs::u8path(files[0]),
                        isExecutable(e) ? fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read |
                                              fs::perms::others_exec
                                        : fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read | fs::perms::others_read,
                        ec);
      }
    }
    res.downloaded = prog.done;
    res.requests += src.requests();
  }
  // Every file checked: each plugin moves into place.
  for (Job& j : jobs) {
    const fs::path from = work / fs::u8path(j.pick->product + "-" + j.pick->format + "-" + j.pick->file) / fs::u8path(j.root);
    std::string err;
    const size_t pick = static_cast<size_t>(&j - jobs.data());
    if ((opt.placing && !opt.placing(pick, j.dest, &err)) || !moveInto(from, fs::u8path(j.dest), &err)) {
      if (opt.notPlaced) opt.notPlaced(pick, j.dest);
      res.error = label(*j.pick) + ": " + err;
      res.failed = label(*j.pick);
      return res;
    }
    res.installed.push_back(j.dest);
    if (opt.placed) {
      std::vector<std::pair<std::string, std::string>> files;
      for (const Member* mm : j.members) files.emplace_back(mm->path == j.root ? std::string() : mm->path.substr(j.root.size() + 1), mm->sha256);
      if (!opt.placed(static_cast<size_t>(&j - jobs.data()), j.dest, fingerprintText(std::move(files)), &err)) {
        res.error = label(*j.pick) + ": " + err;
        res.failed = label(*j.pick);
        return res;
      }
    }
  }
  res.ok = true;
  return res;
}

}  // namespace gl::suite::download
