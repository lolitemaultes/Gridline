// Gridline: K-472 "Never lose work", slice V1: the versions store.
//
// Every project has one store: copies of the project kept automatically and thinned out over time.
// By default the stores live in Gridline's settings folder (`<config>/versions/<uid>/`), or next to
// the project (`<project dir>/<name> Versions/`) when the person chose that. A store is keyed by the
// project's own id (SongInfo::uid), never by its file name.
//
//   <store>/manifest.json               what the store is (uid, title, last path, origin, parent): a cache,
//                                       rebuilt when missing or damaged
//   <store>/v/<id>.gridline             a complete, plain project file (File > Open can open it)
//   <store>/v/<id>.meta.json            reason, last edit, undo position, size, sha256, pin, app version
//   <store>/v/<id>.gridline.bad         a version that no longer matches its meta (never offered)
//   <store>/blobs/<sha256>              K-472 V8: a large string of the versions (a plugin state, FL import data, a
//                                       checkpoint snapshot), kept once for every version that holds it (VersionBlobs.h)
//
// The crash copy of a running session (the "live copy") stays in the crash code's recovery folder for
// now (core/Crash.h; the unpack cache protects what it points at); writeLiveCopy writes it safely.
//
// <id> is "<UTC stamp>-<sequence>-<pid>" ("20261202T143205Z-000042-1234"): the sequence decides the
// order (a clock moved back never reorders or overwrites), the time is only shown.
//
// Writing is crash and power-loss safe: a version is written to a temp file, synced, read back and
// compared byte for byte, and only then renamed into place (writeFileSyncedChecked); nothing older is
// thinned before that. A failed or damaged write never replaces or removes a good version.
//
// K-472 V8: a version's strings of blobs::kMinBytes or more are written to blobs/ first, each synced, read back,
// checked against its hash and renamed into place, and only then the version file that refers to them: a write cut
// off at any point leaves at most a blob no version uses (removed by the next clean-up), never a version pointing at
// a missing or half blob. Versions written before V8 stay whole files and are read as before.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gl::versions {

inline constexpr int64_t kMB = 1024 * 1024;
inline constexpr int64_t kGB = 1024 * kMB;

// The disk rules (user answers 2026-12-06): per project max(500 MB, 20 x its size), 5 GB for all the
// stores in the settings folder together, and never a version while the disk has under 5 GB free.
struct Limits {
  int64_t perProjectBytes = 500 * kMB;
  int perProjectFactor = 20;
  int64_t totalBytes = 5 * kGB;
  int64_t freeFloorBytes = 5 * kGB;
  // K-472 V8: strings of this many bytes or more are kept once in blobs/ (0: every version is written whole, as
  // before V8; the bench's "before" numbers).
  size_t blobMinBytes = 64 * 1024;
};
int64_t projectBudget(const Limits& l, int64_t projectSize);

// Why a version was written.
inline constexpr const char* kTimed = "timed";          // every few minutes while the project changes
inline constexpr const char* kBefore = "before";        // right before an edit that replaces much of the project
inline constexpr const char* kSave = "save";            // exactly what a Save wrote
inline constexpr const char* kAutosave = "autosave";    // what an autosave wrote over the project file
inline constexpr const char* kPreUpgrade = "pre-upgrade";  // the file as it was before a Save changed its format (pinned 90 days)
inline constexpr const char* kPreRestore = "pre-restore";  // the project right before a restore
inline constexpr const char* kRecovered = "recovered";  // the state found after a crash
inline constexpr const char* kManual = "manual";        // kept by hand (pinned)
inline constexpr const char* kCopied = "copied";        // the first version of a copied project
inline constexpr const char* kCollabLeave = "collab-leave";  // K-472 V5: a shared project right before leaving it or ending the sharing
// Reasons kept for 7 days whatever the thinning tiers say.
bool keptAWeek(const std::string& reason);

// K-472 V3: a hosted plugin whose stored state was older than its last change when a version was written.
struct StalePlugin {
  std::string name;
  int64_t since = 0;  // UTC seconds: its stored state is from before this
};

// K-472 V6: a file a version's project refers to (a sample, a cabinet, ...) as it was when the version was kept. Audio is
// never copied into versions: a restore compares these with the disk ("changed or missing since this version").
struct FileStamp {
  std::string path;
  int64_t size = -1;   // -1: missing then
  int64_t mtime = 0;   // the file system's modification time, microseconds (this computer's file clock; compared, never shown)
  bool operator==(const FileStamp& o) const { return path == o.path && size == o.size && mtime == o.mtime; }
};

struct Version {
  std::string id;           // file stem in v/
  std::string path;         // the .gridline file
  int64_t time = 0;         // UTC seconds
  uint64_t seq = 0;
  std::string reason;       // "" = no meta (written by a session that ended before the meta)
  std::string label;        // the last edit's label
  std::string title;        // the project's title then
  int64_t size = 0;
  std::string sha256;
  bool pinned = false;
  int64_t pinUntil = 0;     // 0 = for ever (when pinned)
  uint64_t revision = 0;
  int64_t undoPos = -1;
  int schema = 0;           // the project format version inside
  std::string app;          // Gridline version that wrote it
  bool hasMeta = false;
  bool good = true;         // false: the file does not match its meta (cut short, changed)
  std::vector<StalePlugin> stalePlugins;  // K-472 V3 (meta "stalePlugins"; none in older metas)
  std::vector<FileStamp> files;  // K-472 V6 (meta "files"); hasFiles: the list was written (older metas have none)
  bool hasFiles = false;
  // K-472 V8: a version that refers to blobs: `size` and `sha256` stay the version file's own (what is on the disk,
  // as before V8: a Gridline from before V8 checks them, finds the file intact and refuses its format, never marks it
  // bad), `whole` is the project text's size once joined, and `blobs` the blobs it refers to (each checked against
  // its own sha256 when it is read: the file's hash and theirs cover the whole text). damaged: a blob it needs went
  // missing or no longer matches its hash.
  int64_t whole = -1;  // -1: a whole file (`size` is the text's size)
  struct Blob {
    std::string sha;
    int64_t size = 0;
  };
  std::vector<Blob> blobs;
  bool damaged = false;
  bool shared() const { return whole >= 0; }
  int64_t diskBytes() const { return size; }  // the version file itself (blobs not counted)
  int64_t textBytes() const { return whole >= 0 ? whole : size; }  // the project text it holds
  bool pinActive(int64_t now) const { return pinned && (pinUntil == 0 || now < pinUntil); }
};

struct Manifest {
  std::string uid, title, lastPath, origin, originRef, parent, app;
};

// ---- the files a version refers to (K-472 V6) ----------------------------------------------------
// Each path's size and modification time now (size -1 when missing). Reads the disk: never on the interface thread.
std::vector<FileStamp> stampFiles(const std::vector<std::string>& paths);
// What changed since `then` (a version's list) on the disk now: missing (gone) and changed (other size or time).
struct FileChanges {
  std::vector<std::string> missing, changed;
  bool empty() const { return missing.empty() && changed.empty(); }
};
FileChanges compareFiles(const std::vector<FileStamp>& then);
// The same with the disk's state given (`now`: one stamp for each of `then`).
FileChanges compareStamps(const std::vector<FileStamp>& then, const std::vector<FileStamp>& now);
// (dev, tests) The interface thread is marked at start; stampFiles counts the times it was called there (it never is:
// the version's files are read on the versions worker and the restore's check runs off it, network drives included).
void markInterfaceThread();
uint64_t interfaceThreadStamps();

// ---- names --------------------------------------------------------------------------------------
std::string newUid();                       // 16 random lower-case hex digits
bool validUid(const std::string& uid);
std::string defaultRoot(const std::string& configDir);  // <config>/versions
std::string storeDirFor(const std::string& root, const std::string& uid);
// The store next to a project: "<project dir>/<name> Versions" ("" for an unsaved project).
std::string sideStoreDir(const std::string& projectPath);
// K-472 V9: the longest path a store writes below its folder (blobs/<sha256> temps, v/ metas, recording/ takes).
constexpr size_t kStorePathTail = 120;
// A store fits in `dir`: with only classic Windows paths (`shortPaths`, see platform::longPathsOn), its longest path,
// counted in UTF-16 units as Windows does, stays within platform::kWindowsMaxPath. Without short paths: always.
bool storeDirFits(const std::string& dir, bool shortPaths);
std::string versionId(int64_t utcSeconds, uint64_t seq, int pid);
bool parseVersionId(const std::string& id, int64_t& utcSeconds, uint64_t& seq);

// K-472 V6: every folder that holds version files (<root>/<key>/v of each store under `root`, and the v/ of each store
// next to a project recorded with recordSideStore), for the unpacked cache: a copy a version points at is kept as long
// as that version is (archive::CacheRefs::standard). K-472 V8: each store's blobs/ too.
std::vector<std::string> versionFolders(const std::string& root);
// Records a store next to a project (<root>/sides.json) so versionFolders finds it; once per store is enough.
// K-472 V9: written synced (a power cut leaves the old list or the new one); false (err set) when it is not.
bool recordSideStore(const std::string& root, const std::string& storeDir, std::string* err = nullptr);

// ---- projects without an id ---------------------------------------------------------------------
// The id of a project file that has none yet (an older project, an FL Studio file, a zip): looked up
// in <root>/paths.json by its full path, or recorded there when `create` (`useUid` when it is a valid
// id, else a new one). "" when not found and !create, or for an empty path.
std::string uidForPath(const std::string& root, const std::string& projectPath, bool create, const std::string& useUid = {});
// The id written in a project file ("" when none), read from its text without loading the song.
std::string uidInFile(const std::string& projectPath);

// What a project's store is, when it opens from `path` with id `uid`. A store whose manifest names
// another path that still exists and holds the same id is the original's: this project is a copy,
// so it gets a new id (forked = true, parent = the original's id). When the old path is gone the
// project was moved or renamed, and keeps its id.
struct Claim {
  std::string uid;
  bool forked = false;
  std::string parent;
};
Claim claim(const std::string& root, const std::string& uid, const std::string& path);

// ---- the disk -------------------------------------------------------------------------------------
// Free bytes on the disk holding `dir` (tests replace the probe; nullptr restores the real one).
int64_t freeSpace(const std::string& dir);
void setFreeSpaceProbeForTests(std::function<int64_t(const std::string&)> probe);
// Marks a folder as not to be backed up (Time Machine on macOS, CACHEDIR.TAG elsewhere): the stores
// can be large and the projects themselves stay backed up (user answer 2026-12-06).
void excludeFromBackups(const std::string& dir);
bool excludedFromBackups(const std::string& dir);

// ---- thinning -------------------------------------------------------------------------------------
// The versions (indices into `v`) the tiers and the budget remove at `now`:
//  - the last hour: at most one per 2 minutes; then one per 10 minutes for 24 h, one per hour for 7
//    days, one per day for 60 days, none older;
//  - always kept: pinned ones, the newest 3, the newest good one, and save / before / pre-restore /
//    recovered / copied versions for 7 days (these can still go for the budget, oldest first);
//  - over `budget` bytes: the oldest thinnable ones go first, then the week-kept ones. Never the
//    newest good one, the newest 3 or a pinned one. K-472 V8: the bytes are what is on the disk: each version's
//    own file plus every blob the kept ones refer to, counted once.
// A version whose time is in the future (a clock moved back) counts as brand new.
std::vector<size_t> toThin(const std::vector<Version>& v, int64_t now, int64_t budget);

// ---- one store ------------------------------------------------------------------------------------
struct WriteRequest {
  std::string text;          // the project file's text
  std::string reason = kTimed, label, title;
  uint64_t revision = 0;
  int64_t undoPos = -1;
  int schema = 0;
  bool pin = false;
  int64_t pinUntil = 0;
  std::vector<StalePlugin> stalePlugins;  // K-472 V3
  std::vector<FileStamp> files;  // K-472 V6: the files the project refers to (stampFiles), written when listFiles
  bool listFiles = false;
};
struct WriteResult {
  bool ok = false;
  std::string id, path;
  std::string error;         // in words, for the card
  int errnum = 0;            // ENOSPC etc.
  bool lowDisk = false;      // refused: under the free-space floor
  int thinned = 0;
};

class Store {
 public:
  explicit Store(std::string dir) : dir_(std::move(dir)) {}
  const std::string& dir() const { return dir_; }
  std::string versionsDir() const;

  // The manifest; rebuilt from v/ (uid unknown) when missing or unreadable.
  Manifest manifest() const;
  bool saveManifest(const Manifest& m, std::string* err = nullptr) const;
  // Every version, oldest first (by sequence). Files without a usable name are skipped.
  std::vector<Version> list() const;
  // Versions that no longer match their meta are renamed ".bad" (never offered). Returns how many.
  int quarantine() const;
  // Writes a version (see the file comment) at `now` (UTC seconds), then thins the store.
  WriteResult write(const WriteRequest& r, int64_t now, const Limits& limits) const;
  // Reads a version's text and checks it against its meta (size and sha256). false + err when
  // damaged or missing. K-472 V8: a version that refers to blobs is joined first (each blob checked against its
  // hash); badBlob names a blob that is missing or damaged.
  bool read(const std::string& id, std::string& text, std::string* err = nullptr, std::string* badBlob = nullptr) const;
  bool setPinned(const std::string& id, bool pinned, int64_t until = 0) const;
  // Removes a version; refused for the newest good one.
  bool remove(const std::string& id, std::string* err = nullptr) const;
  // Applies toThin; returns how many versions were removed (and collects the blobs they alone used).
  int thin(int64_t now, const Limits& limits, int64_t projectSize) const;
  // Removes temp files older than `olderThan` seconds (a write that was cut off). Returns how many.
  int sweepTemps(int64_t olderThanSeconds = 3600) const;
  int64_t bytes() const;  // every file in the store but a recording in progress (recording/, K-472 V7)
  bool removeAll() const;  // every version and blob; a recording spilling into recording/ stays (K-472 V7 follow-up)
  // K-472 V8: removes the blobs no version refers to any more (a .bad version holds none) and that are older than
  // `graceSeconds` (a blob another Gridline is writing a version for right now is younger), never one a write in this
  // process is using. Returns how many.
  int collectBlobs(int64_t graceSeconds = kBlobGraceSeconds) const;
  static constexpr int64_t kBlobGraceSeconds = 120;
  // K-472 V8: every version that refers to blob `sha` is marked damaged (its meta says so; never offered again).
  // Returns how many versions.
  int markBlobDamaged(const std::string& sha) const;
  std::string blobsDir() const;

 private:
  std::string dir_;
};

// The live (crash recovery) copy at `path`, replaced only by a whole copy that read back intact
// (writeFileSyncedChecked). It replaces itself, so it needs no free-space floor: only room for itself.
bool writeLiveCopy(const std::string& path, const std::string& text, std::string* err = nullptr);

// Every store under `root` (the settings folder's), and the global budget: while all of them
// together are over limits.totalBytes, the oldest thinnable version anywhere goes first (the same
// never-remove rules as toThin). Returns how many were removed.
std::vector<std::string> storesIn(const std::string& root);
int64_t rootBytes(const std::string& root);
int thinAll(const std::string& root, int64_t now, const Limits& limits);

// (tests) K-472 V8: the process ends (exit code 77) at this point of the next version write: 1 a blob's temp written
// but not renamed, 2 every blob in place but not the version file, 3 the version file in place but not its meta.
// 0: never.
void setBlobStopForTests(int point);

// After `failures` failed writes in a row, the next timed try waits 1, 2, 5, then 10 minutes.
int64_t retryDelaySeconds(int failures);

}  // namespace gl::versions
