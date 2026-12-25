// Gridline: K-472 V1, the versions store (see Versions.h).
#include "Versions.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <thread>
#include "Json.h"
#include "Platform.h"
#include "Project.h"
#include "Sha256.h"
#include "VersionBlobs.h"
#include "GridlineVersion.h"
#if defined(__APPLE__)
#include <sys/xattr.h>
#endif

namespace gl::versions {

namespace fs = std::filesystem;

namespace {

// K-472 V9: creates a folder and the missing ones above it, each new folder's entry synced in its parent (POSIX: a
// power cut cannot drop a store a version was just written into; Windows: platform::syncFolder does nothing).
void makeDirs(const fs::path& d, std::error_code& ec) {
  std::vector<fs::path> missing;
  std::error_code e2;
  for (fs::path p = d; !p.empty() && !fs::exists(p, e2); p = p.parent_path()) {
    missing.push_back(p);
    if (p.parent_path() == p) break;
  }
  fs::create_directories(d, ec);
  for (auto it = missing.rbegin(); it != missing.rend(); ++it) {
    const fs::path parent = it->parent_path();
    platform::syncFolder(parent.empty() ? std::string(".") : parent.u8string());
  }
}


constexpr const char* kVersionExt = ".gridline";
constexpr const char* kMetaExt = ".meta.json";
constexpr const char* kBadExt = ".gridline.bad";
constexpr int64_t kHour = 3600, kDay = 24 * kHour;

bool endsWith(const std::string& s, const std::string& e) {
  return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0;
}

bool readFile(const fs::path& p, std::string& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return static_cast<bool>(f) || f.eof();
}

std::string canonicalKey(const std::string& path) {
  std::error_code ec;
  fs::path p = fs::u8path(path);
  fs::path c = fs::weakly_canonical(p, ec);
  if (ec) c = fs::absolute(p, ec);
  std::string k = c.generic_u8string();
#if defined(_WIN32)
  for (char& ch : k)
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
#endif
  return k;
}

std::mutex& pathsMutex() {
  static std::mutex m;
  return m;
}

std::mutex& probeMutex() {
  static std::mutex m;
  return m;
}
std::function<int64_t(const std::string&)>& probeFn() {
  static std::function<int64_t(const std::string&)> f;
  return f;
}

Json jbool(bool b) {
  Json j;
  j.type = Json::Type::Bool;
  j.boolean = b;
  return j;
}

Json metaToJson(const Version& v) {
  Json j = Json::makeObject();
  j.object["format"] = Json::makeString("gridline-version");
  j.object["id"] = Json::makeString(v.id);
  j.object["time"] = Json::makeNumber(static_cast<double>(v.time));
  j.object["seq"] = Json::makeNumber(static_cast<double>(v.seq));
  j.object["reason"] = Json::makeString(v.reason);
  j.object["label"] = Json::makeString(v.label);
  j.object["title"] = Json::makeString(v.title);
  j.object["size"] = Json::makeNumber(static_cast<double>(v.size));
  j.object["sha256"] = Json::makeString(v.sha256);
  j.object["pinned"] = jbool(v.pinned);
  if (v.pinUntil) j.object["pinUntil"] = Json::makeNumber(static_cast<double>(v.pinUntil));
  j.object["revision"] = Json::makeNumber(static_cast<double>(v.revision));
  j.object["undoPos"] = Json::makeNumber(static_cast<double>(v.undoPos));
  j.object["schema"] = Json::makeNumber(v.schema);
  j.object["app"] = Json::makeString(v.app);
  if (!v.stalePlugins.empty()) {  // K-472 V3 (absent: none, or a meta from before V3)
    Json a = Json::makeArray();
    for (const StalePlugin& s : v.stalePlugins) {
      Json o = Json::makeObject();
      o.object["name"] = Json::makeString(s.name);
      o.object["since"] = Json::makeNumber(static_cast<double>(s.since));
      a.array.push_back(std::move(o));
    }
    j.object["stalePlugins"] = std::move(a);
  }
  if (v.whole >= 0) {  // K-472 V8: the file refers to blobs (size and sha256 above are the file's, as before V8)
    j.object["whole"] = Json::makeNumber(static_cast<double>(v.whole));
    Json a = Json::makeArray();
    for (const Version::Blob& b : v.blobs) {
      Json o = Json::makeObject();
      o.object["sha256"] = Json::makeString(b.sha);
      o.object["size"] = Json::makeNumber(static_cast<double>(b.size));
      a.array.push_back(std::move(o));
    }
    j.object["blobs"] = std::move(a);
  }
  if (v.damaged) j.object["damaged"] = jbool(true);
  if (v.hasFiles) {
    Json a = Json::makeArray();
    for (const FileStamp& f : v.files) {
      Json o = Json::makeObject();
      o.object["path"] = Json::makeString(f.path);
      o.object["size"] = Json::makeNumber(static_cast<double>(f.size));
      o.object["mtime"] = Json::makeNumber(static_cast<double>(f.mtime));
      a.array.push_back(std::move(o));
    }
    j.object["files"] = std::move(a);
  }
#if defined(_WIN32)
  j.object["platform"] = Json::makeString("windows");
#elif defined(__APPLE__)
  j.object["platform"] = Json::makeString("macos");
#else
  j.object["platform"] = Json::makeString("linux");
#endif
  return j;
}

void metaFromJson(const Json& j, Version& v) {
  v.reason = j.text("reason");
  v.label = j.text("label");
  v.title = j.text("title");
  v.size = jsonInt<int64_t>(j.num("size", 0));
  v.sha256 = j.text("sha256");
  if (const Json* p = j.find("pinned"); p && p->is(Json::Type::Bool)) v.pinned = p->boolean;
  v.pinUntil = jsonInt<int64_t>(j.num("pinUntil", 0));
  v.revision = jsonInt<uint64_t>(std::max(0.0, j.num("revision", 0)));
  v.undoPos = jsonInt<int64_t>(j.num("undoPos", -1));
  v.schema = jsonInt<int>(j.num("schema", 0));
  v.app = j.text("app");
  v.stalePlugins.clear();
  if (const Json* a = j.find("stalePlugins"); a && a->is(Json::Type::Array))
    for (const Json& o : a->array)
      if (o.is(Json::Type::Object)) v.stalePlugins.push_back({o.text("name"), jsonInt<int64_t>(o.num("since", 0))});
  v.whole = jsonInt<int64_t>(j.num("whole", -1));
  v.blobs.clear();
  if (const Json* a = j.find("blobs"); a && a->is(Json::Type::Array))
    for (const Json& o : a->array)
      if (o.is(Json::Type::Object) && blobs::validSha(o.text("sha256")))
        v.blobs.push_back({o.text("sha256"), jsonInt<int64_t>(o.num("size", 0))});
  if (const Json* d = j.find("damaged"); d && d->is(Json::Type::Bool)) v.damaged = d->boolean;
  v.files.clear();
  v.hasFiles = false;
  if (const Json* a = j.find("files"); a && a->is(Json::Type::Array)) {
    v.hasFiles = true;
    for (const Json& o : a->array)
      if (o.is(Json::Type::Object) && !o.text("path").empty())
        v.files.push_back({o.text("path"), jsonInt<int64_t>(o.num("size", -1)), jsonInt<int64_t>(o.num("mtime", 0))});
  }
}

bool writeMeta(const fs::path& vdir, const Version& v, std::string* err) {
  return writeFileSynced((vdir / fs::u8path(v.id + kMetaExt)).u8string(), jsonStringify(metaToJson(v)) + "\n", err);
}

void removeQuietly(const fs::path& p) {
  std::error_code ec;
  fs::remove(p, ec);
}

void removeVersionFiles(const fs::path& vdir, const std::string& id) {
  removeQuietly(vdir / fs::u8path(id + kVersionExt));
  removeQuietly(vdir / fs::u8path(id + kMetaExt));
}

bool diskFull(int e, const std::string& err) {
  if (e == ENOSPC) return true;
#ifdef EDQUOT
  if (e == EDQUOT) return true;
#endif
  return err.find("disk is full") != std::string::npos;
}

// Whether toThin may never remove `i` (pinned, newest 3, newest good) and whether it is kept a week.
struct Guard {
  std::vector<bool> always, week;
};
Guard guardsOf(const std::vector<Version>& v, const std::vector<size_t>& order, int64_t now) {
  Guard g;
  g.always.assign(v.size(), false);
  g.week.assign(v.size(), false);
  for (size_t k = 0; k < order.size() && k < 3; ++k) g.always[order[order.size() - 1 - k]] = true;
  for (size_t k = order.size(); k-- > 0;)
    if (v[order[k]].good) {
      g.always[order[k]] = true;
      break;
    }
  for (size_t i = 0; i < v.size(); ++i) {
    if (v[i].pinActive(now)) g.always[i] = true;
    const int64_t age = std::max<int64_t>(0, now - v[i].time);
    if (keptAWeek(v[i].reason) && age < 7 * kDay) g.week[i] = true;
  }
  return g;
}

std::vector<size_t> bySequence(const std::vector<Version>& v) {
  std::vector<size_t> order(v.size());
  for (size_t i = 0; i < v.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    return v[a].seq != v[b].seq ? v[a].seq < v[b].seq : v[a].time < v[b].time;
  });
  return order;
}

int64_t floorDiv(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

int64_t fileSize(const fs::path& p) {
  std::error_code ec;
  const auto s = fs::file_size(p, ec);
  return ec ? 0 : static_cast<int64_t>(s);
}

// ---- K-472 V8: blobs ------------------------------------------------------------------------------------
static_assert(Limits{}.blobMinBytes == blobs::kMinBytes, "the default threshold is VersionBlobs' constant");

// The blobs a write in this process is using (by their file's path), the ones it has checked against their hash
// since it started, and the test hooks. collectBlobs never removes a blob in use, and runs under the same lock.
struct BlobState {
  std::mutex mu;
  std::map<std::string, int> inUse;
  std::set<std::string> checked;
  int stopAt = 0;
};
BlobState& blobState() {
  static BlobState s;
  return s;
}

void stopHere(int point) {
  if (blobState().stopAt == point) std::_Exit(77);  // (tests: a write killed at this point)
}

class BlobUse {
 public:
  explicit BlobUse(std::vector<std::string> paths) : paths_(std::move(paths)) {
    std::lock_guard<std::mutex> lk(blobState().mu);
    for (const std::string& p : paths_) ++blobState().inUse[p];
  }
  ~BlobUse() {
    std::lock_guard<std::mutex> lk(blobState().mu);
    for (const std::string& p : paths_)
      if (--blobState().inUse[p] <= 0) blobState().inUse.erase(p);
  }
  BlobUse(const BlobUse&) = delete;
  BlobUse& operator=(const BlobUse&) = delete;

 private:
  std::vector<std::string> paths_;
};

// Whether the blob at `path` is there and holds `bytes` (checked against its hash once per process; a younger copy
// of this process's own write needs no second look). Its time is renewed: another Gridline's clean-up leaves a blob
// alone for a while after a version started using it.
bool blobGood(const fs::path& path, const blobs::Part& part) {
  std::error_code ec;
  if (fileSize(path) != static_cast<int64_t>(part.bytes.size()) || !fs::is_regular_file(path, ec)) return false;
  const std::string key = path.u8string();
  {
    std::lock_guard<std::mutex> lk(blobState().mu);
    if (!blobState().checked.count(key)) {
      std::string back;
      if (!readFile(path, back) || sha256Hex(back.data(), back.size()) != part.sha) return false;
      blobState().checked.insert(key);
    }
  }
  fs::last_write_time(path, fs::file_time_type::clock::now(), ec);
  return true;
}

// Writes a blob durably: temp, sync, read back and checked against its hash, renamed into place, folder synced.
bool writeBlob(const fs::path& path, const blobs::Part& part, std::string* err) {
  bool first = true;
  const bool ok = writeFileSyncedChecked(path.u8string(), part.bytes, [&](const std::string& tmp) {
    std::string back;
    const bool same = readFile(fs::u8path(tmp), back) && back.size() == part.bytes.size() && sha256Hex(back.data(), back.size()) == part.sha;
    if (first) stopHere(1);  // (tests: killed with the blob's temp written, before its rename)
    first = false;
    return same;
  }, err);
  if (ok) {
    std::lock_guard<std::mutex> lk(blobState().mu);
    blobState().checked.insert(path.u8string());
  }
  return ok;
}

}  // namespace

void setBlobStopForTests(int point) { blobState().stopAt = point; }

int64_t projectBudget(const Limits& l, int64_t projectSize) {
  return std::max(l.perProjectBytes, static_cast<int64_t>(std::max(1, l.perProjectFactor)) * std::max<int64_t>(0, projectSize));
}

bool keptAWeek(const std::string& r) {
  return r == kSave || r == kAutosave || r == kBefore || r == kPreRestore || r == kRecovered || r == kCopied || r == kPreUpgrade;
}

int64_t retryDelaySeconds(int failures) {
  static const int64_t kDelays[] = {60, 120, 300, 600};
  if (failures <= 0) return 0;
  return kDelays[std::min(failures, 4) - 1];
}

// ---- names ----------------------------------------------------------------------------------------

std::string newUid() {
  static std::mutex m;
  static std::mt19937_64 rng([] {
    std::random_device rd;
    const uint64_t t = static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
    return (static_cast<uint64_t>(rd()) << 32) ^ rd() ^ t ^ (static_cast<uint64_t>(platform::processId()) << 17);
  }());
  std::lock_guard<std::mutex> lk(m);
  char hex[17];
  std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(rng()));
  return hex;
}

bool validUid(const std::string& uid) {
  return uid.size() == 16 && uid.find_first_not_of("0123456789abcdef") == std::string::npos;
}

namespace {
std::atomic<std::thread::id> gInterfaceThread{};
std::atomic<uint64_t> gInterfaceStamps{0};
}  // namespace

void markInterfaceThread() { gInterfaceThread.store(std::this_thread::get_id()); }
uint64_t interfaceThreadStamps() { return gInterfaceStamps.load(); }

std::vector<FileStamp> stampFiles(const std::vector<std::string>& paths) {
  if (std::this_thread::get_id() == gInterfaceThread.load()) gInterfaceStamps.fetch_add(paths.size());
  std::vector<FileStamp> out;
  out.reserve(paths.size());
  for (const std::string& p : paths) {
    FileStamp f;
    f.path = p;
    std::error_code ec;
    const fs::path fp = fs::u8path(p);
    if (fs::is_regular_file(fp, ec)) {
      const auto sz = fs::file_size(fp, ec);
      if (!ec) f.size = static_cast<int64_t>(sz);
      const auto t = fs::last_write_time(fp, ec);
      // (microseconds: nanoseconds would not fit the 53 bits of a JSON number by far; see sameStoredTime)
      if (!ec) f.mtime = static_cast<int64_t>(std::chrono::duration_cast<std::chrono::microseconds>(t.time_since_epoch()).count());
    }
    out.push_back(std::move(f));
  }
  return out;
}

FileChanges compareFiles(const std::vector<FileStamp>& then) {
  std::vector<std::string> paths;
  paths.reserve(then.size());
  for (const FileStamp& f : then) paths.push_back(f.path);
  return compareStamps(then, stampFiles(paths));
}

FileChanges compareStamps(const std::vector<FileStamp>& then, const std::vector<FileStamp>& now) {
  // K-772: the list's times went through a JSON number. Windows counts file time from 1601: its microseconds are above
  // 2^53, where a JSON number holds only every second one. Both sides are compared as that number.
  const auto sameStoredTime = [](int64_t a, int64_t b) { return jsonInt<int64_t>(static_cast<double>(a)) == jsonInt<int64_t>(static_cast<double>(b)); };
  FileChanges c;
  for (size_t i = 0; i < then.size() && i < now.size(); ++i) {
    if (now[i].size < 0) c.missing.push_back(then[i].path);  // (missing then and now: still missing)
    else if (then[i].size < 0 || now[i].size != then[i].size || !sameStoredTime(now[i].mtime, then[i].mtime)) c.changed.push_back(then[i].path);
  }
  return c;
}

std::string defaultRoot(const std::string& configDir) { return (fs::u8path(configDir) / "versions").u8string(); }

namespace {
std::vector<std::string> sideStores(const fs::path& root) {
  std::vector<std::string> out;
  std::ifstream in(root / "sides.json", std::ios::binary);
  if (!in) return out;
  std::stringstream ss;
  ss << in.rdbuf();
  Json j;
  if (!jsonParse(ss.str(), j) || !j.is(Json::Type::Array)) return out;
  for (const Json& e : j.array)
    if (e.is(Json::Type::String) && !e.str.empty()) out.push_back(e.str);
  return out;
}
}  // namespace

std::vector<std::string> versionFolders(const std::string& rootIn) {
  std::vector<std::string> out;
  if (rootIn.empty()) return out;
  const fs::path root = fs::u8path(rootIn);
  std::error_code ec;
  for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code e2;
    if (!it->is_directory(e2) || !validUid(it->path().filename().u8string())) continue;
    const fs::path v = it->path() / "v", b = it->path() / blobs::kFolder;
    if (fs::is_directory(v, e2)) out.push_back(v.u8string());
    if (fs::is_directory(b, e2)) out.push_back(b.u8string());  // K-472 V8: a checkpoint snapshot kept as a blob names files too
  }
  for (const std::string& side : sideStores(root)) {
    std::error_code e2;
    const fs::path v = fs::u8path(side) / "v", b = fs::u8path(side) / blobs::kFolder;
    if (fs::is_directory(v, e2)) out.push_back(v.u8string());
    if (fs::is_directory(b, e2)) out.push_back(b.u8string());
  }
  return out;
}

bool recordSideStore(const std::string& rootIn, const std::string& storeDir, std::string* err) {
  if (rootIn.empty() || storeDir.empty()) return true;
  const fs::path root = fs::u8path(rootIn);
  std::vector<std::string> sides = sideStores(root);
  if (std::find(sides.begin(), sides.end(), storeDir) != sides.end()) return true;
  sides.push_back(storeDir);
  Json arr = Json::makeArray();
  for (const std::string& d : sides) arr.array.push_back(Json::makeString(d));
  std::error_code ec;
  makeDirs(root, ec);
  // K-472 V9: synced and checked (a power cut or a full disk leaves the old list whole)
  return writeFileSynced((root / "sides.json").u8string(), jsonStringify(arr, 2) + "\n", err);
}

bool storeDirFits(const std::string& dir, bool shortPaths) {
  if (!shortPaths) return true;
  size_t units = 0;  // UTF-16 code units, as Windows counts a path
  for (const unsigned char c : dir) {
    if ((c & 0xC0) == 0x80) continue;  // (a continuation byte)
    units += c >= 0xF0 ? 2 : 1;        // (a character outside the BMP is a surrogate pair)
  }
  return units + 1 + kStorePathTail <= platform::kWindowsMaxPath;
}

std::string storeDirFor(const std::string& root, const std::string& uid) { return (fs::u8path(root) / fs::u8path(uid)).u8string(); }

std::string sideStoreDir(const std::string& projectPath) {
  if (projectPath.empty()) return "";
  const fs::path p = fs::u8path(projectPath);
  std::string name = p.filename().u8string();
  for (const char* ext : {".gridline.json", ".gridline", ".json", ".zip", ".flp"})
    if (endsWith(name, ext) && name.size() > std::strlen(ext)) {
      name.resize(name.size() - std::strlen(ext));
      break;
    }
  return (p.parent_path() / fs::u8path(name + " Versions")).u8string();
}

std::string versionId(int64_t t, uint64_t seq, int pid) {
  std::time_t tt = static_cast<std::time_t>(t);
  std::tm tm{};
#if defined(_WIN32)
  gmtime_s(&tm, &tt);
#else
  gmtime_r(&tt, &tm);
#endif
  char stamp[32];
  std::strftime(stamp, sizeof stamp, "%Y%m%dT%H%M%SZ", &tm);
  char out[80];
  std::snprintf(out, sizeof out, "%s-%06llu-%d", stamp, static_cast<unsigned long long>(seq), pid);
  return out;
}

bool parseVersionId(const std::string& id, int64_t& t, uint64_t& seq) {
  // "YYYYMMDDTHHMMSSZ-<seq>-<pid>"
  if (id.size() < 20 || id[8] != 'T' || id[15] != 'Z' || id[16] != '-') return false;
  for (size_t i : {0, 1, 2, 3, 4, 5, 6, 7, 9, 10, 11, 12, 13, 14})
    if (id[i] < '0' || id[i] > '9') return false;
  const size_t dash = id.find('-', 17);
  if (dash == std::string::npos || dash == 17) return false;
  for (size_t i = 17; i < dash; ++i)
    if (id[i] < '0' || id[i] > '9') return false;
  for (size_t i = dash + 1; i < id.size(); ++i)
    if (id[i] < '0' || id[i] > '9') return false;
  if (dash + 1 >= id.size()) return false;
  std::tm tm{};
  tm.tm_year = std::atoi(id.substr(0, 4).c_str()) - 1900;
  tm.tm_mon = std::atoi(id.substr(4, 2).c_str()) - 1;
  tm.tm_mday = std::atoi(id.substr(6, 2).c_str());
  tm.tm_hour = std::atoi(id.substr(9, 2).c_str());
  tm.tm_min = std::atoi(id.substr(11, 2).c_str());
  tm.tm_sec = std::atoi(id.substr(13, 2).c_str());
#if defined(_WIN32)
  t = static_cast<int64_t>(_mkgmtime(&tm));
#else
  t = static_cast<int64_t>(timegm(&tm));
#endif
  seq = std::strtoull(id.substr(17, dash - 17).c_str(), nullptr, 10);
  return true;
}

// ---- projects without an id -----------------------------------------------------------------------

std::string uidForPath(const std::string& root, const std::string& projectPath, bool create, const std::string& useUid) {
  if (projectPath.empty() || root.empty()) return "";
  const std::string key = canonicalKey(projectPath);
  std::lock_guard<std::mutex> lk(pathsMutex());
  const fs::path file = fs::u8path(root) / "paths.json";
  Json j;
  std::string text;
  if (!readFile(file, text) || !jsonParse(text, j) || !j.is(Json::Type::Object)) j = Json::makeObject();
  Json* paths = nullptr;
  if (auto it = j.object.find("paths"); it != j.object.end() && it->second.is(Json::Type::Object)) paths = &it->second;
  if (paths)
    if (auto it = paths->object.find(key); it != paths->object.end() && it->second.is(Json::Type::String) && validUid(it->second.str))
      return it->second.str;
  if (!create) return "";
  if (!paths) {
    j.object["paths"] = Json::makeObject();
    paths = &j.object["paths"];
  }
  const std::string uid = validUid(useUid) ? useUid : newUid();
  paths->object[key] = Json::makeString(uid);
  j.object["format"] = Json::makeString("gridline-version-paths");
  std::error_code ec;
  makeDirs(fs::u8path(root), ec);
  writeFileSynced(file.u8string(), jsonStringify(j) + "\n");
  return uid;
}

std::string uidInFile(const std::string& projectPath) {
  std::string text;
  if (!readFile(fs::u8path(projectPath), text)) return "";
  Json j;
  if (!jsonParse(text, j) || !j.is(Json::Type::Object)) return "";
  const Json* info = j.find("info");
  if (!info || !info->is(Json::Type::Object)) return "";
  const std::string uid = info->text("uid");
  return validUid(uid) ? uid : "";
}

Claim claim(const std::string& root, const std::string& uid, const std::string& path) {
  Claim c;
  c.uid = uid;
  if (!validUid(uid) || path.empty()) return c;
  Store st(storeDirFor(root, uid));
  Manifest m = st.manifest();
  if (m.lastPath.empty() || canonicalKey(m.lastPath) == canonicalKey(path)) return c;
  std::error_code ec;
  if (!fs::exists(fs::u8path(m.lastPath), ec) || uidInFile(m.lastPath) != uid) return c;  // moved or renamed
  c.forked = true;
  c.parent = uid;
  c.uid = newUid();
  return c;
}

// ---- the disk ---------------------------------------------------------------------------------------

int64_t freeSpace(const std::string& dir) {
  {
    std::lock_guard<std::mutex> lk(probeMutex());
    if (probeFn()) return probeFn()(dir);
  }
  std::error_code ec;
  fs::path p = fs::u8path(dir);
  while (!p.empty() && !fs::exists(p, ec)) {
    const fs::path up = p.parent_path();
    if (up == p) break;
    p = up;
  }
  const fs::space_info si = fs::space(p.empty() ? fs::path(".") : p, ec);
  if (ec) return INT64_MAX;  // cannot tell: never block a version for it
  return static_cast<int64_t>(si.available);
}

void setFreeSpaceProbeForTests(std::function<int64_t(const std::string&)> probe) {
  std::lock_guard<std::mutex> lk(probeMutex());
  probeFn() = std::move(probe);
}

namespace {
#if defined(__APPLE__)
constexpr const char* kTmAttr = "com.apple.metadata:com_apple_backup_excludeItem";
// A binary property list holding the string "com.apple.backupd": the sticky exclusion Time Machine reads.
const unsigned char kTmValue[] = {'b', 'p', 'l', 'i', 's', 't', '0', '0', 0x5F, 0x10, 0x11, 'c', 'o', 'm', '.', 'a', 'p', 'p', 'l', 'e', '.',
                                  'b', 'a', 'c', 'k', 'u', 'p', 'd', 0x08, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0,
                                  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x1C};
#endif
constexpr const char* kCacheTag =
    "Signature: 8a477f597d28d172789f06886806bc55\n"
    "# This folder holds Gridline's automatic project versions. They can be large, and the projects\n"
    "# themselves are backed up, so backup programs may skip it. See https://bford.info/cachedir/\n";
}  // namespace

void excludeFromBackups(const std::string& dir) {
  std::error_code ec;
  makeDirs(fs::u8path(dir), ec);
  const fs::path tag = fs::u8path(dir) / "CACHEDIR.TAG";
  if (!fs::exists(tag, ec)) writeFileAtomic(tag.u8string(), kCacheTag);
#if defined(__APPLE__)
  ::setxattr(dir.c_str(), kTmAttr, kTmValue, sizeof kTmValue, 0, 0);
#endif
}

bool excludedFromBackups(const std::string& dir) {
#if defined(__APPLE__)
  return ::getxattr(dir.c_str(), kTmAttr, nullptr, 0, 0, 0) > 0;
#else
  std::error_code ec;
  return fs::exists(fs::u8path(dir) / "CACHEDIR.TAG", ec);
#endif
}

// ---- thinning ---------------------------------------------------------------------------------------

std::vector<size_t> toThin(const std::vector<Version>& v, int64_t now, int64_t budget) {
  const std::vector<size_t> order = bySequence(v);
  const Guard g = guardsOf(v, order, now);
  std::vector<bool> gone(v.size(), false);
  std::set<std::pair<int, int64_t>> buckets;
  static const int64_t kTierLen[] = {120, 600, kHour, kDay};
  auto tierOf = [&](size_t i) {
    const int64_t age = std::max<int64_t>(0, now - v[i].time);
    return age < kHour ? 0 : age < kDay ? 1 : age < 7 * kDay ? 2 : age < 60 * kDay ? 3 : -1;
  };
  for (size_t k = order.size(); k-- > 0;) {  // newest first: the newest of each slot stays
    const size_t i = order[k];
    const int tier = tierOf(i);
    const bool keep = g.always[i] || (g.week[i] && v[i].good);
    if (!v[i].good && !g.always[i]) {
      gone[i] = true;
      continue;
    }
    std::pair<int, int64_t> slot{tier, tier >= 0 ? floorDiv(v[i].time, kTierLen[tier]) : 0};
    if (keep) {
      if (tier >= 0) buckets.insert(slot);
      continue;
    }
    if (tier < 0 || buckets.count(slot)) {
      gone[i] = true;
      continue;
    }
    buckets.insert(slot);
  }
  // K-472 V8: the bytes on the disk: each kept version's own file, and each blob a kept one refers to, once.
  int64_t total = 0;
  std::map<std::string, int> uses;
  for (size_t i = 0; i < v.size(); ++i)
    if (!gone[i]) {
      total += v[i].diskBytes();
      for (const Version::Blob& b : v[i].blobs)
        if (uses[b.sha]++ == 0) total += b.size;
    }
  for (int phase = 0; phase < 2 && total > budget; ++phase)
    for (size_t i : order) {  // oldest first
      if (total <= budget) break;
      if (gone[i] || g.always[i] || (phase == 0 && g.week[i])) continue;
      gone[i] = true;
      total -= v[i].diskBytes();
      for (const Version::Blob& b : v[i].blobs)
        if (--uses[b.sha] == 0) total -= b.size;
    }
  std::vector<size_t> out;
  for (size_t i = 0; i < v.size(); ++i)
    if (gone[i]) out.push_back(i);
  return out;
}

// ---- one store ----------------------------------------------------------------------------------------

std::string Store::versionsDir() const { return (fs::u8path(dir_) / "v").u8string(); }
std::string Store::blobsDir() const { return (fs::u8path(dir_) / blobs::kFolder).u8string(); }

Manifest Store::manifest() const {
  Manifest m;
  std::string text;
  Json j;
  if (readFile(fs::u8path(dir_) / "manifest.json", text) && jsonParse(text, j) && j.is(Json::Type::Object)) {
    m.uid = j.text("uid");
    m.title = j.text("title");
    m.lastPath = j.text("lastPath");
    m.origin = j.text("origin");
    m.originRef = j.text("originRef");
    m.parent = j.text("parent");
    m.app = j.text("app");
  }
  if (!validUid(m.uid)) {  // rebuilt: the folder's own name is the id in the settings folder's stores
    const std::string name = fs::u8path(dir_).filename().u8string();
    m.uid = validUid(name) ? name : std::string();
  }
  if (m.title.empty()) {
    const std::vector<Version> v = list();
    if (!v.empty()) m.title = v.back().title;
  }
  return m;
}

bool Store::saveManifest(const Manifest& m, std::string* err) const {
  Json j = Json::makeObject();
  j.object["format"] = Json::makeString("gridline-versions");
  j.object["version"] = Json::makeNumber(1);
  j.object["uid"] = Json::makeString(m.uid);
  j.object["title"] = Json::makeString(m.title);
  j.object["lastPath"] = Json::makeString(m.lastPath);
  j.object["origin"] = Json::makeString(m.origin);
  j.object["originRef"] = Json::makeString(m.originRef);
  j.object["parent"] = Json::makeString(m.parent);
  j.object["app"] = Json::makeString(m.app.empty() ? std::string(GRIDLINE_VERSION) : m.app);
  std::error_code ec;
  makeDirs(fs::u8path(dir_), ec);
  return writeFileSynced((fs::u8path(dir_) / "manifest.json").u8string(), jsonStringify(j) + "\n", err);
}

std::vector<Version> Store::list() const {
  std::vector<Version> out;
  const fs::path vdir = fs::u8path(versionsDir()), bdir = fs::u8path(blobsDir());
  std::map<std::string, int64_t> blobSizes;  // each blob looked at once
  const auto blobsThere = [&](const std::vector<Version::Blob>& bs) {
    bool all = true;
    for (const Version::Blob& b : bs) {
      auto it = blobSizes.find(b.sha);
      if (it == blobSizes.end()) {
        std::error_code e;
        const fs::path f = bdir / fs::u8path(b.sha);
        it = blobSizes.emplace(b.sha, fs::is_regular_file(f, e) ? fileSize(f) : -1).first;
      }
      all = all && it->second == b.size;
    }
    return all;
  };
  std::error_code ec;
  for (fs::directory_iterator it(vdir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().u8string();
    if (!endsWith(name, kVersionExt)) continue;
    Version v;
    v.id = name.substr(0, name.size() - std::strlen(kVersionExt));
    if (!parseVersionId(v.id, v.time, v.seq)) continue;
    v.path = it->path().u8string();
    const int64_t onDisk = fileSize(it->path());
    std::string text;
    Json j;
    if (readFile(vdir / fs::u8path(v.id + kMetaExt), text) && jsonParse(text, j) && j.is(Json::Type::Object)) {
      metaFromJson(j, v);
      v.hasMeta = true;
      // K-472 V8: and every blob it refers to is there, at its size (its hash is checked when it is read)
      v.good = v.size == onDisk && !v.damaged && blobsThere(v.blobs);
    } else {
      v.size = onDisk;  // written whole and checked before its rename: only its meta is missing
      // K-472 V8: a version cut off before its meta may refer to blobs (all written before it)
      std::string body;
      if (readFile(it->path(), body) && blobs::isCompact(body)) {
        v.whole = 0;  // (not known without joining it)
        for (const blobs::Ref& r : blobs::refsIn(body)) v.blobs.push_back({r.sha, r.size});
        v.good = blobsThere(v.blobs);
      }
    }
    out.push_back(std::move(v));
  }
  const std::vector<size_t> order = bySequence(out);
  std::vector<Version> sorted;
  sorted.reserve(out.size());
  for (size_t i : order) sorted.push_back(std::move(out[i]));
  return sorted;
}

int Store::quarantine() const {
  int n = 0;
  const fs::path vdir = fs::u8path(versionsDir());
  for (const Version& v : list())
    if (!v.good) {
      std::error_code ec;
      fs::rename(fs::u8path(v.path), vdir / fs::u8path(v.id + kBadExt), ec);
      if (!ec) ++n;
    }
  return n;
}

WriteResult Store::write(const WriteRequest& r, int64_t now, const Limits& limits) const {
  WriteResult res;
  const fs::path vdir = fs::u8path(versionsDir());
  std::error_code ec;
  const bool fresh = !fs::exists(fs::u8path(dir_), ec);
  makeDirs(vdir, ec);
  if (ec) {
    res.errnum = ec.value();
    res.error = fileWriteError(vdir.u8string(), ec.value());
    return res;
  }
  if (fresh) excludeFromBackups(dir_);
  const int64_t size = static_cast<int64_t>(r.text.size());
  // K-472 V8: the large strings go to blobs/ (each once per store), the version file refers to them.
  std::string compact;
  std::vector<blobs::Part> parts;
  const bool shared = limits.blobMinBytes > 0 && blobs::split(r.text, limits.blobMinBytes, compact, parts);
  const std::string& fileText = shared ? compact : r.text;
  const fs::path bdir = fs::u8path(blobsDir());
  std::vector<std::string> blobPaths;
  for (const blobs::Part& p : parts) blobPaths.push_back((bdir / fs::u8path(p.sha)).u8string());
  const BlobUse inUse(blobPaths);  // no clean-up in this process removes them until the version is written
  int64_t adding = static_cast<int64_t>(fileText.size());
  for (size_t k = 0; k < parts.size(); ++k)
    if (fileSize(fs::u8path(blobPaths[k])) != static_cast<int64_t>(parts[k].bytes.size())) adding += static_cast<int64_t>(parts[k].bytes.size());
  // The free-space floor: the store is thinned first; a disk still under it gets no version.
  const int64_t need = limits.freeFloorBytes + 2 * adding;
  if (freeSpace(dir_) < need) {
    res.thinned += thin(now, limits, size);
    if (freeSpace(dir_) < need) {
      res.lowDisk = true;
      res.errnum = ENOSPC;
      char gb[32];
      std::snprintf(gb, sizeof gb, "%.0f", static_cast<double>(limits.freeFloorBytes) / static_cast<double>(kGB));
      res.error = std::string("Versions paused: the disk has less than ") + gb + " GB free. Free some space to keep versions again.";
      return res;
    }
  }
  uint64_t seq = 0;
  for (fs::directory_iterator it(vdir, ec), end; !ec && it != end; it.increment(ec)) {
    std::string name = it->path().filename().u8string();
    for (const char* ext : {kBadExt, kVersionExt, kMetaExt})
      if (endsWith(name, ext)) {
        name.resize(name.size() - std::strlen(ext));
        int64_t t = 0;
        uint64_t s = 0;
        if (parseVersionId(name, t, s)) seq = std::max(seq, s);
        break;
      }
  }
  Version v;
  v.seq = seq + 1;
  v.time = now;
  v.id = versionId(now, v.seq, platform::processId());
  while (fs::exists(vdir / fs::u8path(v.id + kVersionExt), ec)) v.id = versionId(now, ++v.seq, platform::processId());
  v.path = (vdir / fs::u8path(v.id + kVersionExt)).u8string();
  const auto same = [&fileText](const std::string& tmp) {
    std::string back;
    return readFile(fs::u8path(tmp), back) && back == fileText;
  };
  std::string err;
  // K-472 V8: every blob is in place (synced, read back, checked against its hash) before the version file.
  const auto putBlobs = [&]() {
    std::error_code e2;
    if (!parts.empty()) makeDirs(bdir, e2);
    for (size_t k = 0; k < parts.size(); ++k)
      if (!blobGood(fs::u8path(blobPaths[k]), parts[k]) && !writeBlob(fs::u8path(blobPaths[k]), parts[k], &err)) return false;
    return true;
  };
  bool ok = putBlobs();
  if (ok) stopHere(2);  // (tests: killed with the blobs in place, before the version file)
  if (ok) ok = writeFileSyncedChecked(v.path, fileText, same, &err);
  int e = ok ? 0 : errno;
  if (!ok && diskFull(e, err)) {  // a full disk: thin once, try once more
    res.thinned += thin(now, limits, size);
    err.clear();
    ok = putBlobs() && writeFileSyncedChecked(v.path, fileText, same, &err);
    e = ok ? 0 : errno;
  }
  // Another Gridline's clean-up may have taken a blob that was no one's a moment ago: put it back.
  if (ok) ok = putBlobs();
  if (!ok) {
    if (fs::exists(fs::u8path(v.path), ec)) removeQuietly(fs::u8path(v.path));
    res.errnum = diskFull(e ? e : errno, err) ? ENOSPC : (e ? e : errno);
    res.error = err;
    return res;
  }
  stopHere(3);  // (tests: killed with the version file in place, before its meta)
  v.reason = r.reason;
  v.label = r.label;
  v.title = r.title;
  v.size = static_cast<int64_t>(fileText.size());
  v.sha256 = sha256Hex(fileText.data(), fileText.size());  // (K-472 V8: the file's; each blob is checked by its own)
  v.pinned = r.pin;
  v.pinUntil = r.pinUntil;
  v.revision = r.revision;
  v.undoPos = r.undoPos;
  v.stalePlugins = r.stalePlugins;
  v.files = r.files;
  v.hasFiles = r.listFiles;
  if (shared) {
    v.whole = size;
    for (const blobs::Part& p : parts) v.blobs.push_back({p.sha, static_cast<int64_t>(p.bytes.size())});
  }
  v.schema = r.schema;
  v.app = GRIDLINE_VERSION;
  v.hasMeta = true;
  if (!writeMeta(vdir, v, &err)) {  // no half versions: without its meta the version goes too
    removeQuietly(fs::u8path(v.path));
    res.errnum = diskFull(errno, err) ? ENOSPC : errno;
    res.error = err;
    return res;
  }
  Manifest m = manifest();
  m.title = r.title;
  m.app = GRIDLINE_VERSION;
  saveManifest(m);
  res.ok = true;
  res.id = v.id;
  res.path = v.path;
  res.thinned += thin(now, limits, size);
  return res;
}

bool Store::read(const std::string& id, std::string& text, std::string* err, std::string* badBlob) const {
  const fs::path vdir = fs::u8path(versionsDir());
  if (!readFile(vdir / fs::u8path(id + kVersionExt), text)) {
    if (err) *err = "the version is missing";
    return false;
  }
  std::string mt;
  Json j;
  const bool meta = readFile(vdir / fs::u8path(id + kMetaExt), mt) && jsonParse(mt, j) && j.is(Json::Type::Object);
  Version v;
  if (meta) metaFromJson(j, v);
  if (meta) {  // the file as it was written (K-472 V8: a file that refers to blobs, as a whole one)
    if (static_cast<int64_t>(text.size()) != v.size || (!v.sha256.empty() && sha256Hex(text.data(), text.size()) != v.sha256)) {
      if (err) *err = "the version is damaged (it no longer matches what was written)";
      return false;
    }
  }
  // K-472 V8: a version that refers to blobs is joined, each blob checked against its hash (a whole file from before
  // V8 is read as it is)
  if (meta ? v.shared() : blobs::isCompact(text)) {
    std::string full, why;
    if (!blobs::join(text, blobsDir(), full, &why, badBlob) || (meta && v.whole > 0 && static_cast<int64_t>(full.size()) != v.whole)) {
      if (err) *err = "the version is damaged: " + (why.empty() ? std::string("its parts do not add up to what was written") : why);
      return false;
    }
    text = std::move(full);
  }
  return true;
}

bool Store::setPinned(const std::string& id, bool pinned, int64_t until) const {
  for (Version v : list())
    if (v.id == id) {
      if (!v.hasMeta) {
        std::string text, whole;
        if (!readFile(fs::u8path(v.path), text) || !read(v.id, whole)) return false;  // (K-472 V8: its blobs are checked too)
        v.size = static_cast<int64_t>(text.size());
        v.sha256 = sha256Hex(text.data(), text.size());
        if (v.shared()) v.whole = static_cast<int64_t>(whole.size());
      }
      v.pinned = pinned;
      v.pinUntil = pinned ? until : 0;
      return writeMeta(fs::u8path(versionsDir()), v, nullptr);
    }
  return false;
}

bool Store::remove(const std::string& id, std::string* err) const {
  const std::vector<Version> v = list();
  for (size_t k = v.size(); k-- > 0;)
    if (v[k].good) {
      if (v[k].id == id) {
        if (err) *err = "the newest version is always kept";
        return false;
      }
      break;
    }
  for (const Version& x : v)
    if (x.id == id) {
      removeVersionFiles(fs::u8path(versionsDir()), id);
      if (!x.blobs.empty()) collectBlobs();  // K-472 V8: the blobs only it used
      return true;
    }
  if (err) *err = "no such version";
  return false;
}

int Store::thin(int64_t now, const Limits& limits, int64_t projectSize) const {
  const std::vector<Version> v = list();
  const std::vector<size_t> gone = toThin(v, now, projectBudget(limits, projectSize));
  bool hadBlobs = false;
  for (size_t i : gone) {
    removeVersionFiles(fs::u8path(versionsDir()), v[i].id);
    hadBlobs = hadBlobs || !v[i].blobs.empty();
  }
  if (hadBlobs) collectBlobs();  // K-472 V8: the blobs only they used
  return static_cast<int>(gone.size());
}

int Store::collectBlobs(int64_t graceSeconds) const {
  const fs::path bdir = fs::u8path(blobsDir());
  std::error_code ec;
  if (!fs::is_directory(bdir, ec)) return 0;
  std::lock_guard<std::mutex> lk(blobState().mu);  // (a write in this process marks its blobs in use under it)
  std::set<std::string> used;
  for (const Version& v : list())
    for (const Version::Blob& b : v.blobs) used.insert(b.sha);
  const auto now = fs::file_time_type::clock::now();
  int n = 0;
  std::vector<fs::path> gone;
  for (fs::directory_iterator it(bdir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().u8string();
    if (!blobs::validSha(name) || used.count(name) || blobState().inUse.count(it->path().u8string())) continue;
    std::error_code e2;
    const auto t = fs::last_write_time(it->path(), e2);
    if (e2 || now - t < std::chrono::seconds(graceSeconds)) continue;
    gone.push_back(it->path());
  }
  for (const fs::path& p : gone) {
    std::error_code e2;
    if (fs::remove(p, e2)) ++n;
    blobState().checked.erase(p.u8string());
  }
  return n;
}

int Store::markBlobDamaged(const std::string& sha) const {
  int n = 0;
  for (Version v : list()) {
    if (!v.hasMeta || v.damaged) continue;
    bool uses = false;
    for (const Version::Blob& b : v.blobs) uses = uses || b.sha == sha;
    if (!uses) continue;
    v.damaged = true;
    if (writeMeta(fs::u8path(versionsDir()), v, nullptr)) ++n;
  }
  std::lock_guard<std::mutex> lk(blobState().mu);
  blobState().checked.erase(blobs::pathOf(blobsDir(), sha));
  return n;
}

int Store::sweepTemps(int64_t olderThan) const {
  int n = 0;
  const auto now = fs::file_time_type::clock::now();
  for (const fs::path& d : {fs::u8path(dir_), fs::u8path(versionsDir()), fs::u8path(blobsDir())}) {
    std::error_code ec;
    for (fs::directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec)) {
      if (it->path().filename().u8string().find(".tmp.") == std::string::npos) continue;
      std::error_code e2;
      const auto t = fs::last_write_time(it->path(), e2);
      if (!e2 && now - t > std::chrono::seconds(olderThan)) {
        removeQuietly(it->path());
        ++n;
      }
    }
  }
  return n;
}

int64_t Store::bytes() const {
  int64_t n = 0;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(fs::u8path(dir_), ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code e2;
    // K-472 V7: a recording in progress spills into <store>/recording; it is not a version, and counting it would
    // make the thinning delete versions to make room for a take.
    if (it.depth() == 0 && it->path().filename() == "recording" && it->is_directory(e2)) {
      it.disable_recursion_pending();
      continue;
    }
    if (it->is_regular_file(e2)) n += fileSize(it->path());
  }
  return n;
}

bool Store::removeAll() const {
  std::error_code ec;
  // K-472 V7 follow-up: a recording spilling into <store>/recording (in progress, or kept after a crash until it is
  // recovered or discarded) is not a version: it stays, and so does the store's folder while it holds one.
  const fs::path root = fs::u8path(dir_), keep = root / "recording";
  if (!fs::is_directory(keep, ec) || fs::is_empty(keep, ec)) {
    fs::remove_all(root, ec);
    return !ec;
  }
  bool ok = true;
  std::vector<fs::path> gone;
  for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
    if (it->path().filename() != "recording") gone.push_back(it->path());
  for (const fs::path& p : gone) {
    std::error_code e;
    fs::remove_all(p, e);
    ok = ok && !e;
  }
  return ok && !ec;
}


bool writeLiveCopy(const std::string& path, const std::string& text, std::string* err) {
  std::error_code ec;
  makeDirs(fs::u8path(path).parent_path(), ec);
  if (freeSpace(fs::u8path(path).parent_path().u8string()) < 2 * static_cast<int64_t>(text.size())) {
    if (err) *err = fileWriteError(path, ENOSPC);
    errno = ENOSPC;
    return false;
  }
  return writeFileSyncedChecked(
      path, text,
      [&text](const std::string& tmp) {
        std::string back;
        return readFile(fs::u8path(tmp), back) && back == text;
      },
      err);
}

// ---- the settings folder's stores ----------------------------------------------------------------

std::vector<std::string> storesIn(const std::string& root) {
  std::vector<std::string> out;
  std::error_code ec;
  for (fs::directory_iterator it(fs::u8path(root), ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code e2;
    if (it->is_directory(e2) && validUid(it->path().filename().u8string())) out.push_back(it->path().u8string());
  }
  std::sort(out.begin(), out.end());
  return out;
}

int64_t rootBytes(const std::string& root) {
  int64_t n = 0;
  for (const std::string& d : storesIn(root)) n += Store(d).bytes();
  return n;
}

int thinAll(const std::string& root, int64_t now, const Limits& limits) {
  int64_t total = rootBytes(root);
  if (total <= limits.totalBytes) return 0;
  struct Cand {
    int phase;
    int64_t time;
    uint64_t seq;
    std::string vdir, id;
    int64_t bytes;
    size_t store;
    std::vector<Version::Blob> blobs;
  };
  std::vector<Cand> cands;
  const std::vector<std::string> stores = storesIn(root);
  std::vector<std::map<std::string, int>> uses(stores.size());  // K-472 V8: each store's blobs, by how many versions use them
  for (size_t s = 0; s < stores.size(); ++s) {
    Store st(stores[s]);
    const std::vector<Version> v = st.list();
    const Guard g = guardsOf(v, bySequence(v), now);
    for (size_t i = 0; i < v.size(); ++i) {
      for (const Version::Blob& b : v[i].blobs) ++uses[s][b.sha];
      if (!g.always[i])
        cands.push_back({g.week[i] ? 1 : 0, v[i].time, v[i].seq, st.versionsDir(), v[i].id,
                         v[i].diskBytes() + fileSize(fs::u8path(st.versionsDir()) / fs::u8path(v[i].id + kMetaExt)), s, v[i].blobs});
    }
  }
  std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
    if (a.phase != b.phase) return a.phase < b.phase;
    return a.time != b.time ? a.time < b.time : a.seq < b.seq;
  });
  int n = 0;
  std::set<size_t> collect;
  for (const Cand& c : cands) {
    if (total <= limits.totalBytes) break;
    removeVersionFiles(fs::u8path(c.vdir), c.id);
    total -= c.bytes;
    for (const Version::Blob& b : c.blobs)
      if (--uses[c.store][b.sha] == 0) total -= b.size;  // (removed by the clean-up below: no version uses it now)
    if (!c.blobs.empty()) collect.insert(c.store);
    ++n;
  }
  for (size_t s : collect) Store(stores[s]).collectBlobs();
  return n;
}

}  // namespace gl::versions
