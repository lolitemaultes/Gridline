// Gridline: K-472 V2, versions in the app (see VersionsUi.h).
#include "VersionsUi.h"
#include <algorithm>
#include <cstdlib>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <sstream>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../collab/Session.h"
#include "../core/AgeText.h"
#include "../core/Backup.h"
#include "../core/Crash.h"
#include "../core/Platform.h"
#include "../core/HistoryTimeline.h"
#include "../core/I18n.h"
#include "../core/Log.h"
#include "../core/Project.h"
#include "../core/ProjectInterop.h"
#include "../core/ProjectArchive.h"
#include "../core/RemoteFs.h"
#include "../core/VersionKeeper.h"
#include "A11yTree.h"  // K-475
#include "App.h"
#include "CollabUi.h"
#include "ExportUi.h"
#include "HistoryTimelineUi.h"
#include "HostedUi.h"
#include "Theme.h"
#include "Widgets.h"
#include "../core/ClampSafe.h"

namespace fs = std::filesystem;

namespace gl::versionsui {

using i18n::tr;
using theme::pal;

namespace {

constexpr int64_t kRiskyGap = 30;           // at most one "before" version per 30 s
constexpr int64_t kPreUpgradeDays = 90;     // the file before a format upgrade stays pinned this long
constexpr int64_t kGestureGrace = 30;       // a timed version waits for a drag to end, at most this long

struct State {
  std::unique_ptr<versions::Keeper> keeper;
  uint64_t epoch = ~uint64_t{0};
  std::string file;           // the project's file when its store was chosen
  bool side = false;          // the store next to the project
  std::string uid;            // the store's id (adopted from the worker after a fork)
  std::string collabKey;      // K-472 V5: the shared project's store key while in a session
  std::string storeDir;       // K-472 V7: the store identify() chose (the recording spill goes in it)
  std::string leftKey;        // ... of the shared project this computer is leaving (kept for the project left behind)
  std::future<versions::FileChanges> fileCheck;  // K-472 V6: a restored or previewed version's files against the disk
  uint64_t fileCheckEpoch = 0;
  // K-472 V6: a version of a zipped project whose unpacked copy is gone: the zip unpacked again on a worker, then the
  // restore or preview goes on (frame()).
  struct ZipDone {
    Song song;
    bool unpacked = false;
    std::string error;
  };
  std::future<ZipDone> zipJob;
  std::string zipJobId, zipJobZip;
  // K-561: Revert to last version: the version it is restoring, the one it restored last (or the old backup's path) and
  // the document's revision right after.
  std::string revertGoal, revertedTo;
  uint64_t revertedRev = 0;
  bool zipJobPreview = false, zipJobKeep = true;
  uint64_t zipJobEpoch = 0;
  uint64_t project = 0;       // Keeper::setProject's serial for it
  uint64_t postedRev = ~uint64_t{0};
  int64_t changedSince = 0;   // when the project first changed after the last timed version
  int64_t lastTimed = 0;
  int64_t lastRisky = 0;
  int64_t sessionStart = 0;
  bool toldFailure = false;
  bool recoveredPending = false;
  std::string preUpgradeDone; // "<epoch>|<path>" of the last checked save target
  int pickOld = 0;
  std::string armed;          // a two-click action waiting for its second click
  std::string hpick;          // K-472 V4: the History window's picked version (its id)
  uint64_t openRev = ~uint64_t{0};  // the project's revision when it was opened (touched: changed since)
  float guardRect[4] = {0, 0, 0, 0};  // the protection glyph as last drawn (screen x y w h; dev prints)
  std::unique_ptr<versions::DiffCache> diffs;  // "what differs from now", by version file
};
State g;

int64_t unixNow() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

versions::Limits limitsOf(const Settings& st) {
  versions::Limits l;
  l.perProjectBytes = static_cast<int64_t>(std::clamp(st.getNumber("versions.projectMB"), 50.0, 100000.0)) * versions::kMB;
  l.perProjectFactor = static_cast<int>(std::clamp(st.getNumber("versions.projectFactor"), 1.0, 1000.0));
  l.totalBytes = static_cast<int64_t>(std::clamp(st.getNumber("versions.totalGB"), 1.0, 10000.0) * static_cast<double>(versions::kGB));
  l.freeFloorBytes = static_cast<int64_t>(std::clamp(st.getNumber("versions.freeFloorGB"), 0.0, 10000.0) * static_cast<double>(versions::kGB));
  // (dev, the K-472 V8 bench's "before" numbers: every version written whole, as before shared blobs)
  if (const char* w = std::getenv("GRIDLINE_DEV_VERSIONS_WHOLE"); w && *w == '1') l.blobMinBytes = 0;
  return l;
}

std::string stemOf(const std::string& path) {
  std::string n = fs::u8path(path).filename().u8string();
  for (const char* ext : {".gridline.json", ".gridline", ".json", ".zip", ".flp"})
    if (n.size() > std::strlen(ext) && n.compare(n.size() - std::strlen(ext), std::strlen(ext), ext) == 0) {
      n.resize(n.size() - std::strlen(ext));
      break;
    }
  return n;
}

std::string titleOf(App& a) {
  const std::string& t = a.doc.song().info.title;
  if (!t.empty() && t != "Untitled") return t;
  return a.projectFile().empty() ? std::string("Untitled") : stemOf(a.projectFile());
}

std::string originOf(App& a) {
  if (collabui::active(a)) return "collab";
  if (!a.projectPath.empty()) return "gridline";
  if (a.openedFrom.empty()) return "unsaved";
  std::string ext = fs::u8path(a.openedFrom).extension().u8string();
  for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return ext == ".zip" ? "zip" : ext == ".flp" ? "flp" : "import";
}

// K-472 V5: the store key of the shared project open now ("" outside a session): the collaboration's id, 16 hex.
std::string collabKeyOf(App& a) {
  if (!collabui::active(a)) return std::string();
  collab::Session* s = collabui::session(a);
  if (!s || s->projectId().size() < 16) return std::string();
  std::string k = s->projectId().substr(0, 16);
  for (char& ch : k) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return versions::validUid(k) ? k : std::string();
}

// Which store this project's versions go to; called every frame, works only when something changed.
void identify(App& a) {
  const versions::Keeper::Status st = g.keeper->status();
  if (st.project == g.project && !st.uid.empty() && st.uid != g.uid) g.uid = st.uid;  // forked or found by its path
  const bool side = a.settings.getString("backup.location") == "project" && !a.projectPath.empty() && !remotefs::isRemote(a.projectPath);
  const std::string& file = a.projectFile();
  const bool sameProject = g.epoch == a.doc.projectEpoch();
  // K-472 V5: a shared project's versions go to a store keyed by the collaboration's id (origin "collab"), never the
  // song's own id, which the shared song carries from the file it was shared from (its local versions stay apart).
  const std::string collabKey = collabKeyOf(a);
  if (sameProject && file == g.file && side == g.side && collabKey == g.collabKey) return;
  const std::string& songUid = a.doc.song().info.uid;
  std::string uid;
  bool fromIndex = false;
  if (!collabKey.empty()) {
    uid = collabKey;
  } else if (versions::validUid(songUid)) {
    uid = songUid;
  } else if (sameProject && versions::validUid(g.uid)) {
    uid = g.uid;  // Save as of the same project: its versions go on
  } else {
    uid = versions::newUid();
    fromIndex = !file.empty();  // an older project: its id may be known by its path
  }
  versions::Manifest m;
  m.uid = uid;
  m.title = titleOf(a);
  m.lastPath = file;
  m.origin = collabKey.empty() ? originOf(a) : std::string("collab");
  if (!collabKey.empty()) {
    if (collab::Session* cs = collabui::session(a)) m.originRef = cs->projectId();
  } else if (!a.openedFrom.empty()) {
    m.originRef = a.openedFrom;
  }
  bool sideHere = side && collabKey.empty();  // (a shared project's versions stay in the settings folder)
  // K-472 V9: Windows without long paths: a store whose paths would pass 259 characters stays in the settings folder.
  if (sideHere && !versions::storeDirFits(versions::sideStoreDir(a.projectPath), !platform::longPathsOn())) {
    sideHere = false;
    std::fprintf(stderr, "versions: the folder next to the project is too deep for this system's paths; versions kept in the settings folder\n");
  }
  const std::string dir = sideHere ? versions::sideStoreDir(a.projectPath) : versions::storeDirFor(g.keeper->root(), uid);
  const std::string claimPath = !sideHere && collabKey.empty() && versions::validUid(songUid) ? file : std::string();
  g.project = g.keeper->setProject(dir, m, claimPath, fromIndex ? file : std::string());
  g.storeDir = dir;
  if (sideHere) {  // K-472 V6: its versions keep their cache copies too
    std::string why;
    if (!versions::recordSideStore(g.keeper->root(), dir, &why)) std::fprintf(stderr, "versions: side store not listed: %s\n", why.c_str());
  }
  if (!sameProject) {
    g.openRev = a.doc.revision();
    g.postedRev = a.doc.revision();
    g.changedSince = 0;
    g.lastTimed = unixNow();
    g.pickOld = 0;
    g.armed.clear();
  }
  g.epoch = a.doc.projectEpoch();
  g.file = file;
  g.side = side;
  g.uid = uid;
  g.collabKey = collabKey;
}

// Work a version would keep: unsaved changes, or in a shared project (always marked saved) any edit
// since the last version.
bool changedSinceVersion(App& a) {
  if (a.doc.revision() == g.postedRev) return false;
  return a.doc.modified() || collabui::active(a);
}

void post(App& a, const char* reason, const std::string& label, bool pin = false, int64_t pinUntil = 0, const SavedState* as = nullptr) {
  if (!g.keeper) return;
  identify(a);
  hostedui::flushDueStates(a);  // plugin states the debounce would read soon (never a slow plugin)
  // K-471 P2: `as`: the state a background save wrote (the project may have changed since it began).
  const Song& song = as ? *as->song : a.doc.song();
  versions::WriteRequest r;
  r.reason = reason;
  r.label = label.empty() ? (as ? as->label : a.doc.history().undoLabel()) : label;
  r.title = titleOf(a);
  r.revision = as ? as->revision : a.doc.revision();
  r.undoPos = as ? as->undoPos : static_cast<int64_t>(a.doc.history().position());
  r.schema = projectSchemaFor(song);
  r.pin = pin;
  r.pinUntil = pinUntil;
  for (const StaleState& s : staleHostedStates(a)) r.stalePlugins.push_back({s.name, s.since});  // K-472 V3
  g.keeper->post(song, std::move(r), unixNow());  // a copy: the text is made on the worker
  g.postedRev = r.revision;
}

std::string fmt1(const char* f, const std::string& x) {
  char buf[512];
  std::snprintf(buf, sizeof buf, f, x.c_str());
  return buf;
}

std::string localTime(int64_t t, bool withDate) {
  std::time_t tt = static_cast<std::time_t>(t);
  std::tm tm{};
#if defined(_WIN32)
  localtime_s(&tm, &tt);
#else
  localtime_r(&tt, &tm);
#endif
  char b[64];
  std::strftime(b, sizeof b, withDate ? "%Y-%m-%d %H:%M" : "%H:%M", &tm);
  return b;
}

bool today(int64_t t) { return localTime(t, true).substr(0, 10) == localTime(unixNow(), true).substr(0, 10); }

const char* reasonText(const std::string& r) {
  if (r == versions::kTimed) return i18n::N_("While you worked");
  if (r == versions::kBefore) return i18n::N_("Before a big change");
  if (r == versions::kSave) return i18n::N_("Saved");
  if (r == versions::kAutosave) return i18n::N_("Autosaved");
  if (r == versions::kPreUpgrade) return i18n::N_("Before the format upgrade");
  if (r == versions::kPreRestore) return i18n::N_("Before a restore");
  if (r == versions::kRecovered) return i18n::N_("Recovered after a crash");
  if (r == versions::kManual) return i18n::N_("Kept by hand");
  if (r == versions::kCopied) return i18n::N_("Copied project");
  if (r == versions::kCollabLeave) return i18n::N_("Before leaving the shared project");
  return i18n::N_("Version");
}

std::string sizeText(int64_t b) {
  char s[32];
  if (b >= versions::kGB) std::snprintf(s, sizeof s, "%.1f GB", static_cast<double>(b) / static_cast<double>(versions::kGB));
  else if (b >= versions::kMB) std::snprintf(s, sizeof s, "%.1f MB", static_cast<double>(b) / static_cast<double>(versions::kMB));
  else std::snprintf(s, sizeof s, "%.0f KB", std::max(1.0, static_cast<double>(b) / 1024.0));
  return s;
}

void openFolder(const std::string& path) {
  std::error_code ec;
  fs::create_directories(fs::u8path(path), ec);
  std::string url = "file://";
  for (unsigned char ch : fs::absolute(fs::u8path(path)).generic_u8string()) {
    if (std::isalnum(ch) || ch == '/' || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
      url += static_cast<char>(ch);
    } else {
      char b[4];
      std::snprintf(b, sizeof b, "%%%02X", ch);
      url += b;
    }
  }
  collabui::openUrl(url);
}

bool readVersion(App& a, const std::string& id, Song& out, std::string* err, std::string* badBlob = nullptr) {
  const std::string dir = g.keeper ? g.keeper->status().storeDir : std::string();
  std::string text, e;
  const versions::Store st(dir);
  if (dir.empty() || !st.read(id, text, &e, badBlob)) {
    if (err) *err = e.empty() ? "no such version" : e;
    return false;
  }
  if (!loadProjectText(text, (fs::u8path(st.versionsDir()) / fs::u8path(id + ".gridline")).u8string(), out, &e)) {
    if (err) *err = e;  // a newer Gridline's version: the schema error says so
    return false;
  }
  (void)a;
  return true;
}

// The diff worker's reader: the version file at `path` (its store is two folders up) against `current`.
std::string diffOf(const std::string& path, const Song& current) {
  const fs::path p = fs::u8path(path);
  const versions::Store st(p.parent_path().parent_path().u8string());
  std::string text, e;
  Song s;
  if (!st.read(p.stem().u8string(), text, &e) || !loadProjectText(text, path, s, &e)) return "Version unreadable";
  std::string d = history::diffSummary(s, current);
  for (size_t at = d.find("->"); at != std::string::npos; at = d.find("->", at)) d.replace(at, 2, "\xE2\x86\x92"), at += 3;  // →
  return d;
}

// K-472 V6: after a restore or a preview, the version's files are compared with the disk off the interface thread (a
// sample folder on a network drive is never read here); frame() shows what changed or went missing.
void startFileCheck(App& a, const versions::Version& v) {
  if (!v.hasFiles || v.files.empty()) return;
  g.fileCheckEpoch = a.doc.projectEpoch();
  g.fileCheck = std::async(std::launch::async, [files = v.files]() mutable {
    // A file of an unpacked zip copy made again under another name (relinkGridlineFiles moved the song there): compared
    // there, by its size (unpacking gives its files new times).
    const std::vector<std::string> roots{archive::defaultCacheRoot()};
    for (versions::FileStamp& f : files) {
      std::error_code ec;
      if (f.size < 0 || fs::exists(fs::u8path(f.path), ec)) continue;
      const std::string moved = relinkGridlineFile(f.path, roots);
      if (moved.empty()) continue;
      f.path = moved;
      const auto t = fs::last_write_time(fs::u8path(moved), ec);
      if (!ec) f.mtime = static_cast<int64_t>(std::chrono::duration_cast<std::chrono::microseconds>(t.time_since_epoch()).count());
    }
    return versions::compareFiles(files);
  });
}

std::string namesOf(const std::vector<std::string>& paths) {
  constexpr size_t kNamed = 3;  // the first few by name, the rest counted
  std::string out;
  for (size_t i = 0; i < paths.size() && i < kNamed; ++i) out += (out.empty() ? "" : ", ") + fs::u8path(paths[i]).filename().u8string();
  if (paths.size() > kNamed) out += " " + fmt1(tr("and %s more"), std::to_string(paths.size() - kNamed));
  return out;
}

void fileCheckDone(App& a) {
  if (!g.fileCheck.valid() || g.fileCheck.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
  const versions::FileChanges c = g.fileCheck.get();
  std::fprintf(stderr, "versions files: %zu missing %zu changed ui-stats %llu\n", c.missing.size(), c.changed.size(),
               static_cast<unsigned long long>(versions::interfaceThreadStamps()));  // (tests read it)
  if (c.empty() || g.fileCheckEpoch != a.doc.projectEpoch()) return;
  std::string text = i18n::plural(static_cast<long>(c.missing.size() + c.changed.size()), "%d sample changed or missing since this version.",
                                  "%d samples changed or missing since this version.");
  if (!c.missing.empty()) text += " " + fmt1(tr("Missing: %s."), namesOf(c.missing));
  if (!c.changed.empty()) text += " " + fmt1(tr("Changed: %s."), namesOf(c.changed));
  std::vector<Toast::Action> actions;
  if (!c.missing.empty()) actions.push_back({"Locate missing samples...", [&a, missing = c.missing] { exportui::openMissingSamples(a, missing); }});
  a.notifyAction(text, std::move(actions), 30.0);
  if (!a.toasts.empty()) a.toasts.back().lead = true, a.toasts.back().warning = true, a.toasts.back().fullText = true;
}

versions::Version versionById(App& a, const std::string& id) {
  for (const versions::Version& v : list(a))
    if (v.id == id) return v;
  return {};
}

// The zip a version's project was opened from ("" for any other origin): the store's manifest says.
std::string zipOfStore() {
  const std::string dir = g.keeper ? g.keeper->status().storeDir : std::string();
  if (dir.empty()) return std::string();
  const versions::Manifest m = versions::Store(dir).manifest();
  return m.origin == "zip" ? m.originRef : std::string();
}

void restoreSong(App& a, const std::string& id, Song s, bool keepCurrent);
bool restoreRead(App& a, const std::string& id, Song s, bool keepCurrent);
void previewSong(App& a, const std::string& id, Song s);
void offerGoodVersion(App& a, const std::string& id, const std::string& badBlob, bool preview);

// A version of a zipped project: its samples are in the unpacked copy. When that copy is gone (Clear cache), the zip is
// unpacked again (the same copy, or a new one the references are moved to) on a worker; when the zip is gone too, the
// version opens as it is and the file check lists what is missing. Returns false for a version of any other project.
bool startZipJob(App& a, const std::string& id, const Song& s, bool preview, bool keepCurrent) {
  const std::string zip = zipOfStore();
  if (zip.empty()) return false;
  g.zipJobId = id, g.zipJobZip = zip, g.zipJobPreview = preview, g.zipJobKeep = keepCurrent, g.zipJobEpoch = a.doc.projectEpoch();
  g.zipJob = std::async(std::launch::async, [song = s, zip]() mutable {
    State::ZipDone d;
    const std::string root = archive::defaultCacheRoot();
    bool gone = false;
    for (const std::string& p : referencedFiles(song)) {
      std::error_code ec;
      if (p.rfind(root, 0) == 0 && !fs::exists(fs::u8path(p), ec)) {
        gone = true;
        break;
      }
    }
    std::error_code ec;
    if (gone && fs::exists(fs::u8path(zip), ec)) {
      archive::UnpackRequest u;
      u.zipPath = zip;
      archive::UnpackResult r;
      if (archive::unpackForOpening(u, r, &d.error)) {
        relinkGridlineFiles(song, {root});
        d.unpacked = true;
      }
    }
    d.song = std::move(song);
    return d;
  });
  a.notify(fmt1(tr("Getting the samples of %s..."), fs::u8path(zip).filename().u8string()));
  return true;
}

void zipJobDone(App& a) {
  if (!g.zipJob.valid() || g.zipJob.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
  State::ZipDone d = g.zipJob.get();
  std::fprintf(stderr, "versions zip: %s%s\n", d.unpacked ? "unpacked again" : "as it was", d.error.empty() ? "" : (" (" + d.error + ")").c_str());  // (tests)
  if (g.zipJobEpoch != a.doc.projectEpoch()) return;  // another project meanwhile
  if (d.unpacked) a.notify(fmt1(tr("Unpacked %s again for this version's samples"), fs::u8path(g.zipJobZip).filename().u8string()));
  else if (!d.error.empty()) a.notify("Could not unpack the zip again: " + d.error, true);
  if (g.zipJobPreview) previewSong(a, g.zipJobId, std::move(d.song));
  else restoreSong(a, g.zipJobId, std::move(d.song), g.zipJobKeep);
}

}  // namespace

std::string root(App& a) { return versions::defaultRoot(a.configDir()); }

void startup(App& a) {
  if (g.keeper || a.embedded) return;
  versions::markInterfaceThread();  // K-472 V6 (dev): stampFiles counts any call made here
  g.keeper = std::make_unique<versions::Keeper>(root(a), limitsOf(a.settings));
  g.diffs = std::make_unique<versions::DiffCache>(diffOf);
  g.sessionStart = unixNow();
}

void shutdown(App& a) {
  (void)a;
  if (g.fileCheck.valid()) g.fileCheck.wait();
  if (g.zipJob.valid()) g.zipJob.wait();
  g.diffs.reset();
  g.keeper.reset();  // drains: what was posted is written before the app goes
}

bool postLive(App& a, const std::string& path, std::function<void(bool)> done) {
  if (!g.keeper || a.embedded) return false;
  identify(a);
  return g.keeper->postLive(a.doc.song(), path, a.doc.revision(), unixNow(), std::move(done));
}

bool liveBusy() { return g.keeper && g.keeper->liveBusy(); }

std::string storeDir(App& a) {
  if (!g.keeper) return std::string();
  identify(a);
  return g.storeDir;
}

void drain(int ms) {
  if (g.keeper) g.keeper->drain(ms);
}

void frame(App& a) {
  if (!g.keeper || a.embedded) return;
  fileCheckDone(a);
  zipJobDone(a);
  g.keeper->setLimits(limitsOf(a.settings));
  identify(a);
  const int64_t wall = unixNow();
  const versions::Keeper::Status st = g.keeper->status();
  if (st.failures > 0 && !g.toldFailure) {  // one card until versions are written again
    g.toldFailure = true;
    if (st.lowDisk) a.notify(st.error, true);
    else a.notify("Versions paused: " + st.error, true);
  } else if (st.failures == 0) {
    g.toldFailure = false;
  }
  if (g.recoveredPending) {
    g.recoveredPending = false;
    post(a, versions::kRecovered, "recovered after a crash");
  }
  // Timed: every N minutes while the project has changed since the last version. A shared project is
  // marked saved every frame (its op log keeps it), so there a change is a new revision.
  const double minutes = a.settings.getNumber("versions.minutes");
  const bool changed = changedSinceVersion(a);
  if (!(minutes > 0) || !changed) {
    if (!changed) g.changedSince = 0;
    return;
  }
  if (g.changedSince == 0) g.changedSince = wall;
  const int64_t every = static_cast<int64_t>(std::clamp(minutes, 0.25, 240.0) * 60.0);
  const int64_t from = std::max(g.lastTimed, g.changedSince);
  if (wall - from < every || !g.keeper->mayTry(wall)) return;
  if (ImGui::GetCurrentContext() && ImGui::IsAnyItemActive() && wall - from < every + kGestureGrace) return;  // not mid-drag
  g.lastTimed = wall;
  g.changedSince = 0;
  post(a, versions::kTimed, "");
}

void beforeRisky(App& a, const std::string& label) {
  if (!g.keeper || a.embedded || !changedSinceVersion(a)) return;  // saved work is in its file and its save version
  const int64_t wall = unixNow();
  if (g.lastRisky != 0 && wall - g.lastRisky < kRiskyGap) return;
  g.lastRisky = wall;
  post(a, versions::kBefore, label);
}

void beforeSave(App& a, const std::string& path) {
  if (!g.keeper || a.embedded) return;
  const std::string key = std::to_string(a.doc.projectEpoch()) + "|" + path;
  if (g.preUpgradeDone == key) return;  // once per project and file
  g.preUpgradeDone = key;
  std::error_code ec;
  if (!fs::is_regular_file(fs::u8path(path), ec)) return;
  std::ifstream f(fs::u8path(path), std::ios::binary);
  std::ostringstream ss;
  ss << f.rdbuf();
  std::string text = ss.str();
  // The file's own format version: the top-level "version" key (the project's text is indented by two).
  const size_t at = text.rfind("\n  \"version\": ");
  if (at == std::string::npos) return;
  const int was = std::atoi(text.c_str() + at + 14);
  if (was <= 0 || was >= projectSchemaFor(a.doc.song())) return;
  identify(a);
  versions::WriteRequest r;
  r.text = std::move(text);
  r.reason = versions::kPreUpgrade;
  r.label = "the file as it was before saving in the new format";
  r.title = titleOf(a);
  r.schema = was;
  r.pin = true;
  r.pinUntil = unixNow() + kPreUpgradeDays * 86400;
  g.keeper->postText(std::move(r), unixNow());
}

void saved(App& a, bool autosave, const SavedState* as) {
  if (!g.keeper || a.embedded || collabui::active(a)) return;
  post(a, autosave ? versions::kAutosave : versions::kSave, "", false, 0, as);
}

SavedState savedState(App& a, std::shared_ptr<const Song> song) {
  SavedState s;
  s.song = std::move(song);
  s.revision = a.doc.revision();
  s.undoPos = static_cast<int64_t>(a.doc.history().position());
  s.label = a.doc.history().undoLabel();
  return s;
}

void beforeLeave(App& a) {
  if (!g.keeper || a.embedded || !collabui::active(a)) return;
  post(a, versions::kCollabLeave, "");  // (a copy now: the worker writes it while the session closes)
  g.leftKey = g.collabKey;
}

void keptAfterLeave(App& a) {
  if (!versions::validUid(g.leftKey) || collabui::active(a)) return;
  const std::string key = g.leftKey;
  g.leftKey.clear();
  a.doc.patchSong([&key](Song& s) { s.info.uid = key; });
}

void recovered(App& a) {
  (void)a;
  g.recoveredPending = true;  // written next frame, once the project's store is known
}

std::string projectUid(App& a) {
  if (!g.keeper) return a.doc.song().info.uid;
  identify(a);
  return g.side ? (versions::validUid(a.doc.song().info.uid) ? a.doc.song().info.uid : g.uid) : g.uid;
}

std::vector<versions::Version> list(App& a) {
  (void)a;
  return g.keeper ? g.keeper->versions() : std::vector<versions::Version>{};
}

bool mayRestore(App& a, std::string* why) {
  if (!collabui::active(a)) return true;
  collab::Session* s = collabui::session(a);
  if (s && s->isAdmin()) return true;
  if (why) *why = "In a shared project only its admin can restore a version for everyone. Open it as a separate project instead.";
  return false;
}

bool restore(App& a, const std::string& id, std::string* err, bool keepCurrent) {
  std::string why;
  if (!mayRestore(a, &why)) {
    if (err) *err = why;
    return false;
  }
  Song s;
  std::string bad;
  if (!readVersion(a, id, s, &why, &bad)) {
    if (!bad.empty()) {  // K-472 V8: the card says so and offers the nearest good version
      offerGoodVersion(a, id, bad, false);
      if (err) err->clear();
      return false;
    }
    if (err) *err = "Could not read the version: " + why;
    return false;
  }
  return restoreRead(a, id, std::move(s), keepCurrent);
}

namespace {
bool restoreRead(App& a, const std::string& id, Song s, bool keepCurrent) {
  if (!startZipJob(a, id, s, false, keepCurrent)) restoreSong(a, id, std::move(s), keepCurrent);  // K-472 V6: else it finishes once the zip is unpacked again
  return true;
}

void restoreSong(App& a, const std::string& id, Song s, bool keepCurrent) {
  crash::crumb("restore version");
  if (keepCurrent) post(a, versions::kPreRestore, "before restoring a version");  // a restore can always be undone, even after a restart
  int64_t t = 0;
  uint64_t seq = 0;
  versions::parseVersionId(id, t, seq);
  const std::string when = localTime(t, id == g.revertGoal || !today(t));  // (Revert names the day too: K-561)
  a.engine.stopToStart();
  const Song& cur = a.doc.song();
  s.info.uid = cur.info.uid;  // the project stays itself
  s.historyCheckpoints = cur.historyCheckpoints;  // as a checkpoint restore: the named checkpoints stay
  const Document::PastLocks whole(a.doc);  // K-581
  a.doc.editSong("Restore version of " + when, [&s](Song& x) { x = s; });
  if (id == g.revertGoal) g.revertedTo = id, g.revertedRev = a.doc.revision();  // K-561: another Revert goes further back
  g.revertGoal.clear();
  a.notify("Restored the version of " + when + " (Undo brings the project back)");
  startFileCheck(a, versionById(a, id));  // K-472 V6
  if (collab::Session* cs = keepCurrent && collabui::active(a) ? collabui::session(a) : nullptr) {  // K-472 V4: everyone is told
    std::string chatErr;
    if (!cs->sendChatMessage(fmt1(tr("Restored the version of %s for everyone (Undo brings the project back)"), when), {}, &chatErr))
      logging::warning("versions", "the restore's chat line was not posted: " + chatErr);
  }
}

void previewSong(App& a, const std::string& id, Song s) {
  s.info.uid.clear();  // a separate project, with versions of its own
  const versions::Version v = versionById(a, id);
  a.guardUnsaved([&a, s, v]() mutable {
    // K-472 V4: only once the open project is really left (Don't save): its unsaved work becomes a version first.
    if (a.doc.modified()) post(a, versions::kPreRestore, "before opening a version");
    a.startProject(std::move(s));
    startFileCheck(a, v);  // K-472 V6
  });
}
}  // namespace

void openAsNew(App& a, const std::string& id) {
  Song s;
  std::string err, bad;
  if (!readVersion(a, id, s, &err, &bad)) {
    if (!bad.empty()) offerGoodVersion(a, id, bad, true);  // K-472 V8
    else a.notify("Could not read the version: " + err, true);
    return;
  }
  if (startZipJob(a, id, s, true, true)) return;  // K-472 V6: finishes once the zip is unpacked again
  previewSong(a, id, std::move(s));
}

namespace {
// Whether `s`, read from this project's version or backup, is what is open now (its id and named checkpoints apart,
// which a restore leaves alone).
bool isOpenNow(App& a, Song& s) {
  const Song& cur = a.doc.song();
  s.info.uid = cur.info.uid;
  s.historyCheckpoints = cur.historyCheckpoints;
  return s == cur;
}
}  // namespace

bool revertToLast(App& a) {
  crash::crumb("revert to last version");
  drain(2000);  // a version still being written counts (a save a moment ago)
  // K-561: again with nothing changed since the last Revert goes one version further back (it restored the same one).
  const std::string from = !g.revertedTo.empty() && g.revertedRev == a.doc.revision() ? g.revertedTo : std::string();
  std::string why;
  const auto v = list(a);
  size_t end = v.size();
  for (size_t k = 0; k < v.size(); ++k)
    if (v[k].id == from) end = k;
  const bool stepping = end < v.size();
  for (size_t k = end; k-- > 0;) {
    if (!v[k].good || v[k].reason == versions::kPreRestore) continue;
    if (v[k].time >= g.sessionStart && v[k].revision == a.doc.revision()) continue;  // what is open now
    Song s;
    const bool may = mayRestore(a);
    const bool read = may && readVersion(a, v[k].id, s, &why);
    if (read && isOpenNow(a, s)) continue;
    g.revertGoal = v[k].id;
    std::string err;
    // (Stepping back, what is open is a version already: no other copy of it, except where a shared project's people
    // are told.)
    const bool ok = read ? restoreRead(a, v[k].id, std::move(s), !stepping || collabui::active(a)) : restore(a, v[k].id, &err);
    if (ok) return true;
    g.revertGoal.clear();
    if (!err.empty()) a.notify(err, true);  // (K-472 V8: a damaged version has its own card)
    return false;
  }
  // Before versions: the newest timed backup of this project. An unsaved project has none it could know as its own
  // (K-561: they were all named "Untitled"); Settings lists those.
  const auto old = a.backups && !a.projectPath.empty() && !stepping ? a.backups->list(a.projectPath) : std::vector<std::string>{};
  end = old.size();
  for (size_t k = 0; k < old.size(); ++k)
    if (old[k] == from) end = k;
  if (end > 0 && !mayRestore(a, &why)) {
    a.notify(why, true);
    return false;
  }
  for (size_t k = end; k-- > 0;) {
    Song s;
    std::string err;
    if (!loadProject(old[k], s, &err)) {
      a.notify("Could not read the backup: " + err, true);
      return false;
    }
    if (isOpenNow(a, s)) continue;
    if (end == old.size()) post(a, versions::kPreRestore, "before restoring a backup");
    a.engine.stopToStart();
    s.info.uid = a.doc.song().info.uid;
    const Document::PastLocks whole(a.doc);  // K-581
    a.doc.editSong("revert to last backup", [&s](Song& x) { x = s; });
    g.revertedTo = old[k];
    g.revertedRev = a.doc.revision();
    a.notify("Reverted to " + fs::u8path(old[k]).filename().u8string());
    return true;
  }
  a.notify("No earlier version of this project", true);
  return false;
}

Json listJson(App& a) {
  Json arr = Json::makeArray();
  drain(2000);
  const auto v = list(a);
  for (size_t k = v.size(); k-- > 0;) {
    const auto& x = v[k];
    Json j = Json::makeObject();
    j.object["id"] = Json::makeString(x.id);
    j.object["time"] = Json::makeString(localTime(x.time, true));
    j.object["reason"] = Json::makeString(x.reason.empty() ? "version" : x.reason);
    j.object["lastEdit"] = Json::makeString(x.label);
    j.object["bytes"] = Json::makeNumber(static_cast<double>(x.size));
    Json p;
    p.type = Json::Type::Bool;
    p.boolean = x.pinActive(unixNow());
    j.object["pinned"] = p;
    arr.array.push_back(std::move(j));
  }
  return arr;
}

// ---- K-472 V4: the History window's Versions section ---------------------------------------------

namespace {

constexpr int kFewRows = 5;  // the All chip shows the newest few; the Versions chip shows them all

ui::Icon rowIcon(versions::RowIcon i) {
  switch (i) {
    case versions::RowIcon::Save: return ui::Icon::Save;
    case versions::RowIcon::Shield: return ui::Icon::Shield;
    case versions::RowIcon::Flag: return ui::Icon::Flag;
    case versions::RowIcon::Warning: return ui::Icon::Warning;
    case versions::RowIcon::Clock: break;
  }
  return ui::Icon::Clock;
}

const char* rowIconName(versions::RowIcon i) {
  switch (i) {
    case versions::RowIcon::Save: return "save";
    case versions::RowIcon::Shield: return "shield";
    case versions::RowIcon::Flag: return "flag";
    case versions::RowIcon::Warning: return "warning";
    case versions::RowIcon::Clock: break;
  }
  return "clock";
}

std::string whenOf(const versions::Version& v) { return localTime(v.time, !today(v.time)); }

// K-472 V8: a version whose shared part (blob) is missing or no longer matches what was kept is never used: every
// version holding that blob is marked damaged (on the worker), and the card offers the nearest good version that
// does not hold it (an older one first: the one just before the damage).
void offerGoodVersion(App& a, const std::string& id, const std::string& badBlob, bool preview) {
  crash::crumb("damaged version");
  if (g.keeper) g.keeper->markDamaged(badBlob);
  const std::vector<versions::Version> v = list(a);  // oldest first
  const auto usable = [&](const versions::Version& x) {
    if (!x.good || x.id == id) return false;
    for (const versions::Version::Blob& b : x.blobs)
      if (b.sha == badBlob) return false;
    return true;
  };
  size_t at = v.size();
  for (size_t k = 0; k < v.size(); ++k)
    if (v[k].id == id) at = k;
  const versions::Version* pick = nullptr;
  for (size_t k = at < v.size() ? at : v.size(); k-- > 0 && !pick;)
    if (usable(v[k])) pick = &v[k];
  for (size_t k = at < v.size() ? at + 1 : v.size(); k < v.size() && !pick; ++k)
    if (usable(v[k])) pick = &v[k];
  std::string text = preview ? tr("This version is damaged: part of it no longer matches what was kept, so it was not opened.")
                             : tr("This version is damaged: part of it no longer matches what was kept, so nothing was restored.");
  std::vector<Toast::Action> actions;
  if (pick) {
    text += " " + fmt1(tr("The nearest good version is from %s."), whenOf(*pick));
    const std::string good = pick->id;
    if (preview)
      actions.push_back({"Open that version", [&a, good] { openAsNew(a, good); }});
    else
      actions.push_back({"Restore that version", [&a, good] {
                           std::string err;
                           if (!restore(a, good, &err) && !err.empty()) a.notify(err, true);
                         }});
  } else {
    text += " " + std::string(tr("No other version of this project is good."));
  }
  std::fprintf(stderr, "versions damaged: %s blob %s offer %s\n", id.c_str(), badBlob.c_str(), pick ? pick->id.c_str() : "-");  // (tests)
  a.notifyAction(text, std::move(actions), 30.0);
  if (!a.toasts.empty()) a.toasts.back().lead = true, a.toasts.back().warning = true, a.toasts.back().fullText = true;
}

// What differs from the project now ("" until the worker has it).
std::string diffText(App& a, const versions::Version& v) {
  if (!g.diffs || !v.good) return std::string();
  return g.diffs->get(v.path, a.doc.revision(), [&a] { return std::make_shared<const Song>(a.doc.song()); });
}

void confirmDelete(App& a, const versions::Version& v) {
  a.confirm = {};
  a.confirm.open = true;
  a.confirm.title = fmt1(tr("Delete the version of %s?"), whenOf(v));
  a.confirm.subtitle = tr("It is removed from this computer. The project and its other versions stay.");
  a.confirm.okLabel = i18n::N_("Delete");
  const std::string id = v.id, path = v.path;
  a.confirm.action = [&a, id, path] {
    if (!g.keeper) return;
    g.keeper->remove(id);
    if (g.diffs) g.diffs->forget(path);
    if (g.hpick == id) g.hpick.clear();
    a.notify("Deleted the version");
  };
}

// The other active members of the shared project, by their profile names (as the collaborators list shows them).
std::vector<std::string> collaborators(App& a) {
  std::vector<std::string> out;
  collab::Session* s = collabui::session(a);
  if (!s) return out;
  for (const collab::Member& m : s->activeMembers()) {
    if (m.site == s->site()) continue;
    const auto it = s->peers().find(m.site);
    const std::string name = it != s->peers().end() && !it->second.profile.name.empty() ? it->second.profile.name : m.name;
    out.push_back(name.empty() ? std::string(tr("a collaborator")) : name);
  }
  return out;
}

void restoreFromHistory(App& a, const versions::Version& v) {
  if (!collabui::active(a)) {
    std::string err;
    if (!restore(a, v.id, &err) && !err.empty()) a.notify(err, true);
    return;
  }
  a.confirm = {};
  a.confirm.open = true;
  a.confirm.title = fmt1(tr("Restore the version of %s for everyone?"), whenOf(v));
  const std::string names = versions::nameList(collaborators(a), tr("and"), tr("%d others"));  // count-ok: nameList counts 2 or more
  a.confirm.subtitle = names.empty() ? std::string(tr("No one else has joined yet: the shared project is replaced for whoever joins. Undo brings it back."))
                                     : fmt1(tr("The shared project is replaced for you and %s. Undo brings it back, and a line in the chat tells them."), names);
  a.confirm.okLabel = i18n::N_("Restore for everyone");
  const std::string id = v.id;
  a.confirm.action = [&a, id] {
    std::string err;
    if (!restore(a, id, &err) && !err.empty()) a.notify(err, true);
  };
}

}  // namespace

std::vector<versions::Mark> scrubberMarks(App& a) {
  return versions::sessionMarks(list(a), g.sessionStart, a.doc.history().size(), unixNow());
}

std::string markText(App& a, const std::string& id) {
  for (const versions::Version& v : list(a))
    if (v.id == id) return std::string(tr("Version")) + " " + whenOf(v) + " · " + tr(reasonText(v.reason)) + (v.label.empty() ? "" : " · " + v.label);
  return std::string();
}

void historySection(App& a, float width, bool all) {
  const auto& P = pal();
  width = std::min(width, ImGui::GetContentRegionAvail().x);  // (narrower once the body's scrollbar shows)
  auto v = list(a);
  std::reverse(v.begin(), v.end());  // newest first
  const int64_t now = unixNow();
  const versions::Version* sel = nullptr;
  for (const versions::Version& x : v)
    if (x.id == g.hpick) sel = &x;

  // Header line: the caption, then the picked row's actions on the right (on the rows' grid).
  ImGui::AlignTextToFramePadding();
  ui::Label(i18n::N_("VERSIONS"));
  {
    std::string why;
    const bool may = mayRestore(a, &why);
    const bool newest = sel && !v.empty() && sel->id == v.front().id;
    const char* restoreLabel = collabui::active(a) && may ? i18n::N_("Restore for everyone") : i18n::N_("Restore");
    const float gap = theme::kS2;
    const float wPrev = ImGui::CalcTextSize(tr(C_("look at", "Preview"))).x, wRest = ImGui::CalcTextSize(tr(restoreLabel)).x,
                wShow = ImGui::CalcTextSize(tr("Show in folder")).x, wDel = ImGui::CalcTextSize(tr("Delete")).x;
    const float pad = ImGui::GetStyle().FramePadding.x * 2.0f;
    const float total = wPrev + wRest + wShow + wDel + pad * 4.0f + gap * 3.0f;
    const float x0 = ImGui::GetCursorPosX();
    const float labelEnd = x0 + ImGui::CalcTextSize(tr("VERSIONS")).x + theme::kS4;
    if (labelEnd + total <= x0 + width) ImGui::SameLine(x0 + width - total);  // else on a line of their own, at the left

    ImGui::BeginDisabled(!sel || !sel->good);
    if (ui::TextButton(tr(C_("look at", "Preview")), false, 0, "Opens this version as a separate, unsaved project to look at; the open project stays as it is") && sel)
      openAsNew(a, sel->id);
    ImGui::EndDisabled();
    ImGui::SameLine(0, gap);
    ImGui::BeginDisabled(!sel || !sel->good || !may);
    if (ui::TextButton(tr(restoreLabel), false, 0, may ? "Replaces the project with this version as one step (Undo brings it back)" : why.c_str()) && sel)
      restoreFromHistory(a, *sel);
    ImGui::EndDisabled();
    ImGui::SameLine(0, gap);
    ImGui::BeginDisabled(!g.keeper);
    if (ui::TextButton(tr("Show in folder"), false, 0, "Opens the folder this project's versions are kept in") && g.keeper) {
      const std::string dir = g.keeper->status().storeDir;
      openFolder(dir.empty() ? root(a) : versions::Store(dir).versionsDir());
    }
    ImGui::EndDisabled();
    ImGui::SameLine(0, gap);
    ImGui::BeginDisabled(!sel || newest);
    if (ui::TextButton(tr("Delete"), false, 0, newest ? "The newest version is always kept" : "Removes this version from this computer") && sel && !newest)
      confirmDelete(a, *sel);
    ImGui::EndDisabled();
  }

  if (v.empty()) {
    ImGui::TextColored(theme::vec(P.textFaint), "%s", tr("No versions yet: they are kept while you work."));
    ImGui::Dummy(ImVec2(0, theme::kS2));
    return;
  }
  const int shown = all ? static_cast<int>(v.size()) : std::min(kFewRows, static_cast<int>(v.size()));
  const float rowH = ImGui::GetFontSize() + 12.0f;  // a one-line row, as the session's edit rows
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImFont* body = ImGui::GetFont();
  const float bodySize = ImGui::GetFontSize();
  const float timeW = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, "0000-00-00 00:00").x;
  const float sizeW = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, "000.0 MB").x;
  const float pinW = rowH;
  // Columns (on the session rows' grid: the icon where their current-step dot is, the time where their step number
  // is, the last edit where their label is), then what differs from now, the size, the keep toggle at the right edge.
  // The last edit and the difference wrap: a row is as tall as its longest column (no text is ever cut).
  const float iconX = 10.0f, timeX = 20.0f;
  const float lblX = std::max(146.0f, timeX + timeW + theme::kS3);
  const float sizeX = width - pinW - theme::kS2 - sizeW;
  const float flex = std::max(80.0f, sizeX - theme::kS3 - lblX);
  const float lblW = std::round(flex * 0.45f) - theme::kS2, diffX = lblX + std::round(flex * 0.45f), diffW = flex - std::round(flex * 0.45f);
  // The differences in the accent colour, moved only as far as needed to read at 4.5:1 on every row face (plain,
  // striped, picked): the Light theme's orange is too pale on its panels as it is.
  const ImU32 panel = ImGui::GetColorU32(ImGuiCol_WindowBg) | IM_COL32_A_MASK;
  const ImU32 diffCol = theme::readableOnEach(P.accent, {panel, theme::mix(panel, P.text, 0.03f), theme::mix(panel, P.accent, 0.22f)});
  std::string togglePin;
  bool pinOn = false;
  for (int i = 0; i < shown; ++i) {
    const versions::Version& x = v[static_cast<size_t>(i)];
    const std::string lbl = x.good ? versions::lastEditText(tr(reasonText(x.reason)), x.label) : std::string(tr("Damaged: it no longer matches what was written"));
    const std::string diff = diffText(a, x);
    const bool same = diff == "No differences";
    const std::string diffShown = diff.empty() ? std::string(x.good ? tr("Comparing...") : "") : same ? std::string(tr("Same as now")) : diff;
    const float lblH = body->CalcTextSizeA(bodySize, 1e9f, lblW, lbl.c_str()).y;
    const float diffH = body->CalcTextSizeA(theme::kFontCaption, 1e9f, diffW, diffShown.c_str()).y;
    const float h = std::max(rowH, std::ceil(std::max(lblH, diffH)) + 12.0f);
    const ImVec2 q = ImGui::GetCursorScreenPos();
    const float w = width;
    if (!ImGui::IsRectVisible(ImVec2(w, h))) {  // out of view: only its room
      ImGui::Dummy(ImVec2(w, h));
      continue;
    }
    const bool picked = sel == &x;
    if (picked) dl->AddRectFilled(q, ImVec2(q.x + w, q.y + h), theme::withAlpha(P.accent, 0.22f), theme::radiusSm());
    else if (i % 2 == 1) dl->AddRectFilled(q, ImVec2(q.x + w, q.y + h), theme::withAlpha(P.text, 0.03f), theme::radiusSm());
    ImGui::PushID(i + 20000);
    if (ImGui::Selectable("##ver", picked, ImGuiSelectableFlags_AllowOverlap, ImVec2(w, h))) g.hpick = x.id;  // (the keep toggle on top)
    const bool rowHover = ImGui::IsItemHovered();
    const float cy = std::round(q.y + rowH * 0.5f);  // the first line's middle
    const float ty = std::round(q.y + 6.0f);
    const versions::RowIcon ic = versions::iconFor(x, now);
    const ImU32 icCol = ic == versions::RowIcon::Warning ? P.hot : ic == versions::RowIcon::Flag ? P.text : P.textDim;
    ui::drawIcon(dl, rowIcon(ic), ImVec2(std::round(q.x + iconX), cy), 12.0f, x.good ? icCol : P.textFaint);
    const std::string when = whenOf(x);
    const float monoY = std::round(q.y + (rowH - theme::kFontLabel) * 0.5f);
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(q.x + timeX, monoY), x.good ? P.text : P.textDim, when.c_str());
    const std::string sz = sizeText(x.size);
    const float szw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, sz.c_str()).x;
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(q.x + sizeX + sizeW - szw, monoY), P.textDim, sz.c_str());
    dl->AddText(body, bodySize, ImVec2(q.x + lblX, ty), x.good ? P.text : P.hot, lbl.c_str(), nullptr, lblW);
    dl->AddText(body, theme::kFontCaption, ImVec2(q.x + diffX, std::round(q.y + (rowH - theme::kFontCaption) * 0.5f)), same || diff.empty() ? P.textDim : diffCol,
                diffShown.c_str(), nullptr, diffW);
    if (rowHover) {
      ImGui::BeginTooltip();
      ImGui::TextUnformatted((when + "  " + tr(reasonText(x.reason))).c_str());
      if (x.pinActive(now)) ImGui::TextColored(theme::vec(P.textDim), "%s", tr("Kept: never thinned out"));
      ImGui::EndTooltip();
    }
    // Keep toggle (a lock: "kept" is its own state, apart from why the version was written).
    ImGui::SameLine(0, 0);
    ImGui::SetCursorScreenPos(ImVec2(q.x + w - pinW, q.y));
    const bool pinned = x.pinActive(now);
    if (ui::ToggleIcon("##keep", ui::Icon::Lock, pinned, pinW, pinned ? "Kept: never thinned out. Click to stop keeping it" : "Keep this version: it is never thinned out"))
      togglePin = x.id, pinOn = !pinned;
    ImGui::PopID();
    ImGui::SetCursorScreenPos(ImVec2(q.x, q.y + h));
    ImGui::Dummy(ImVec2(0, 0));
  }
  if (!togglePin.empty() && g.keeper) g.keeper->pin(togglePin, pinOn);
  if (shown < static_cast<int>(v.size())) {
    char more[96];
    std::snprintf(more, sizeof more, "%s", i18n::plural(static_cast<long>(v.size()), "Show all %d version", "Show all %d versions").c_str());
    if (ui::TextButton(more, false, 0, "Shows every version of this project (the Versions filter)")) historyui::openVersions(a);
  }
  ImGui::Dummy(ImVec2(0, theme::kS2));
}

// ---- K-472 V4: rows and actions for other views ---------------------------------------------------

std::vector<RowView> rows(App& a) {
  auto v = list(a);
  std::reverse(v.begin(), v.end());
  const int64_t now = unixNow();
  std::vector<RowView> out;
  out.reserve(v.size());
  for (size_t k = 0; k < v.size(); ++k) {
    const versions::Version& x = v[k];
    RowView r;
    r.id = x.id;
    r.when = whenOf(x);
    r.why = tr(reasonText(x.reason));
    r.label = x.good ? x.label : std::string(tr("Damaged: it no longer matches what was written"));
    r.size = sizeText(x.size);
    const std::string d = diffText(a, x);
    r.diff = d == "No differences" ? std::string(tr("Same as now")) : d;
    r.icon = versions::iconFor(x, now);
    r.kept = x.pinActive(now);
    r.byHand = x.reason == versions::kManual;
    r.good = x.good;
    r.newest = k == 0;
    out.push_back(std::move(r));
  }
  return out;
}

std::string storeFolder(App& a) {
  (void)a;
  const std::string dir = g.keeper ? g.keeper->status().storeDir : std::string();
  return dir.empty() ? dir : versions::Store(dir).versionsDir();
}

void requestRestore(App& a, const std::string& id) {
  for (const versions::Version& x : list(a))
    if (x.id == id) restoreFromHistory(a, x);
}

void requestDelete(App& a, const std::string& id) {
  const auto v = list(a);
  if (v.empty() || v.back().id == id) return;  // never the newest
  for (const versions::Version& x : v)
    if (x.id == id) confirmDelete(a, x);
}

void setKept(App& a, const std::string& id, bool kept) {
  (void)a;
  if (g.keeper) g.keeper->pin(id, kept);
}

std::string keepNow(App& a, const std::string& label, std::string& err) {
  if (!g.keeper || a.embedded) {
    err = "this project keeps no versions";
    return {};
  }
  const auto newest = [&a] {
    const auto v = list(a);
    return v.empty() ? versions::Version{} : v.back();
  };
  drain(2000);
  const std::string before = newest().id;
  post(a, versions::kManual, label, true);
  drain(5000);
  const versions::Version v = newest();
  if (v.id == before || !v.pinActive(unixNow())) {
    const std::string why = g.keeper->status().error;
    err = "the version could not be written" + (why.empty() ? std::string() : ": " + why);
    return {};
  }
  return v.id;
}

void showFolder(App& a) {
  const std::string dir = storeFolder(a);
  openFolder(dir.empty() ? root(a) : dir);
}

// ---- K-472 V4: the protection glyph ----------------------------------------------------------------

namespace {

versions::Guard guardNow(App& a, const versions::Keeper::Status& st) {
  return versions::guardState(a.doc.revision() != g.openRev, st.failures, st.liveError);
}

std::string guardTip(const versions::Keeper::Status& st, versions::Guard k) {
  if (k == versions::Guard::Failed) {
    std::string why = st.failures > 0 ? st.error : std::string(tr("The recovery copy was not written: ")) + st.liveError;
    return why + "\n" + tr("Click to open Settings > Versions and recovery");
  }
  const int64_t now = unixNow();
  std::string t = st.lastVersionTime > 0 ? fmt1(tr("Last version %s"), localTime(st.lastVersionTime, !today(st.lastVersionTime)))
                                         : std::string(tr("No version yet"));
  if (st.lastLiveTime > 0) t += ", " + fmt1(tr("recovery copy %s ago"), ageText(now - st.lastLiveTime));
  return t + "\n" + tr("Click to see this project's versions");
}

const char* guardName(versions::Guard k) { return k == versions::Guard::Hidden ? "hidden" : k == versions::Guard::Failed ? "failed" : "protected"; }

}  // namespace

bool guardGlyph(App& a, ImDrawList* dl, ImVec2 c, float size) {
  if (!g.keeper || a.embedded) return false;
  const versions::Keeper::Status st = g.keeper->status();
  const versions::Guard k = guardNow(a, st);
  if (k == versions::Guard::Hidden) {
    g.guardRect[2] = g.guardRect[3] = 0;
    return false;
  }
  const auto& P = pal();
  const float half = std::round(size * 0.5f) + 2.0f;  // (a little room around the glyph for the pointer)
  const ImVec2 r0(c.x - half, c.y - half), r1(c.x + half, c.y + half);
  g.guardRect[0] = r0.x, g.guardRect[1] = r0.y, g.guardRect[2] = r1.x - r0.x, g.guardRect[3] = r1.y - r0.y;
  const bool free = !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
  const bool hover = free && ImGui::IsMouseHoveringRect(r0, r1, false);
  const bool failed = k == versions::Guard::Failed;
  const ImU32 col = failed ? P.hot : hover ? P.text : P.textDim;
  ui::drawIcon(dl, ui::Icon::Shield, c, size, col);
  if (hover) {
    ImGui::SetTooltip("%s", guardTip(st, k).c_str());
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      if (failed) {
        a.showSettings = true;
        a.settingsTab = 3;  // Versions and recovery
      } else {
        historyui::openVersions(a);
      }
    }
  }
  return true;
}

// K-472 V2 dev check (--dev-input "versions ..."): keep (a version now, as "Kept by hand") · list (the
// versions to stdout, newest first, and whether restoring is allowed here) · restore <n|reason> (the
// n-th newest, 0 = newest, or the newest kept for that reason, e.g. "manual"; as the page's Restore /
// second click of Restore for everyone) · open <n|reason> (Open as new project) · wait (until what was
// posted is written).
void devCommand(App& a, const std::vector<std::string>& args) {
  const std::string c = args.empty() ? std::string() : args[0];
  const auto nth = [&](size_t at) -> std::string {
    drain(5000);
    const auto v = list(a);
    const std::string a1 = args.size() > at ? args[at] : std::string("0");
    if (!a1.empty() && !std::isdigit(static_cast<unsigned char>(a1[0]))) {  // a reason: the newest kept for it
      for (size_t k = v.size(); k-- > 0;)
        if (v[k].reason == a1) return v[k].id;
      return std::string();
    }
    const int n = std::atoi(a1.c_str());
    return n >= 0 && static_cast<size_t>(n) < v.size() ? v[v.size() - 1 - static_cast<size_t>(n)].id : std::string();
  };
  if (c == "post") {  // K-472 V8: as keep, without waiting for the worker (frame times while it writes)
    if (g.keeper) {
      identify(a);
      post(a, versions::kManual, "kept by hand", true);
    }
    std::printf("versions post: pending %zu\n", g.keeper ? g.keeper->pending() : size_t{0});
  } else if (c == "keep") {
    if (g.keeper) {
      identify(a);
      post(a, versions::kManual, "kept by hand", true);  // kept by hand: kept (never thinned out) until unpinned
    }
    drain(5000);
    std::printf("versions keep: %zu\n", list(a).size());
  } else if (c == "wait") {
    drain(5000);
  } else if (c == "list") {
    drain(5000);
    const auto v = list(a);
    std::string why;
    const bool may = mayRestore(a, &why);
    std::printf("versions list: %zu mayRestore %d everyone %d\n", v.size(), may ? 1 : 0, collabui::active(a) && may ? 1 : 0);
    for (size_t k = v.size(); k-- > 0;) std::printf("  version %s %s %s\n", v[k].id.c_str(), v[k].reason.c_str(), v[k].good ? "good" : "bad");
  } else if (c == "restore") {
    std::string err;
    const bool ok = restore(a, nth(1), &err);
    std::printf("versions restore: %s %s\n", ok ? "ok" : "refused", err.c_str());
  } else if (c == "open") {
    openAsNew(a, nth(1));
    std::printf("versions open: done\n");
  } else if (c == "rows") {  // K-472 V4: the History window's rows, newest first, once their summaries are ready
    drain(5000);
    auto v = list(a);
    std::reverse(v.begin(), v.end());
    const int64_t now = unixNow();
    for (const auto& x : v) diffText(a, x);
    if (g.diffs) g.diffs->drain(5000);
    std::printf("versions rows: %zu picked %s window %d\n", v.size(), g.hpick.empty() ? "-" : g.hpick.c_str(), historyui::onVersions(a) ? 1 : 0);
    for (size_t k = 0; k < v.size(); ++k)
      std::printf("  row %zu %s %s kept %d diff \"%s\" label \"%s\"\n", k, rowIconName(versions::iconFor(v[k], now)), v[k].reason.c_str(),
                  v[k].pinActive(now) ? 1 : 0, diffText(a, v[k]).c_str(), v[k].label.c_str());
    const auto marks = scrubberMarks(a);
    std::printf("versions marks: %zu\n", marks.size());
    for (const auto& m : marks) std::printf("  mark %zu %s\n", m.undoPos, rowIconName(m.icon));
  } else if (c == "pick") {  // as a click on the n-th newest row
    g.hpick = nth(1);
    std::printf("versions pick: %s\n", g.hpick.c_str());
  } else if (c == "pin") {  // as the row's keep toggle
    const std::string id = nth(1);
    for (const auto& x : list(a))
      if (x.id == id && g.keeper) g.keeper->pin(id, !x.pinActive(unixNow()));
    drain(5000);
    std::printf("versions pin: %s\n", id.c_str());
  } else if (c == "delete") {  // as the Delete button on the n-th newest row: the confirmation (never the newest)
    const std::string id = nth(1);
    const auto v = list(a);
    const bool newest = !v.empty() && v.back().id == id;
    for (const auto& x : v)
      if (x.id == id && !newest) confirmDelete(a, x);
    std::printf("versions delete: %s\n", newest ? "refused newest" : a.confirm.open ? "asking" : "none");
  } else if (c == "guard") {  // the protection glyph: its state, where it was last drawn, its tooltip
    drain(5000);
    const versions::Keeper::Status st = g.keeper ? g.keeper->status() : versions::Keeper::Status{};
    const versions::Guard k = g.keeper ? guardNow(a, st) : versions::Guard::Hidden;
    std::string tip = k == versions::Guard::Hidden ? std::string() : guardTip(st, k);
    for (char& ch : tip)
      if (ch == '\n') ch = '|';
    // The last frame's tooltip and notification cards: where they were and which was in front (display order).
    int tipAt = -1, cardsAt = -1, cardsOwn = 0;
    ImRect tipR, cardsR;
    for (int i = 0; ImGui::GetCurrentContext() && i < GImGui->Windows.Size; ++i) {
      const ImGuiWindow* w = GImGui->Windows[i];
      if (!w->WasActive || w->Hidden) continue;
      if (w->Flags & ImGuiWindowFlags_Tooltip) tipAt = i, tipR = w->Rect();
      if (std::strcmp(w->Name, "##notifications") == 0) cardsAt = i, cardsR = w->Rect(), cardsOwn = w->DrawList->VtxBuffer.Size > 0 ? 1 : 0;
    }
    std::printf("versions layers: tip %d %.0f %.0f %.0f %.0f cards %d %.0f %.0f %.0f %.0f overlap %d tipFront %d cardsInWindow %d\n", tipAt, static_cast<double>(tipR.Min.x),
                static_cast<double>(tipR.Min.y), static_cast<double>(tipR.GetWidth()), static_cast<double>(tipR.GetHeight()), cardsAt,
                static_cast<double>(cardsR.Min.x), static_cast<double>(cardsR.Min.y), static_cast<double>(cardsR.GetWidth()), static_cast<double>(cardsR.GetHeight()),
                tipAt >= 0 && cardsAt >= 0 && tipR.Overlaps(cardsR) ? 1 : 0, tipAt > cardsAt ? 1 : 0, cardsOwn);
    std::printf("versions guard: %s at %.0f %.0f %.0f %.0f settings %d tab %d history %d tip \"%s\"\n", guardName(k), static_cast<double>(g.guardRect[0]),
                static_cast<double>(g.guardRect[1]), static_cast<double>(g.guardRect[2]), static_cast<double>(g.guardRect[3]), a.showSettings ? 1 : 0, a.settingsTab,
                historyui::onVersions(a) ? 1 : 0, tip.c_str());
  } else if (c == "ask") {  // as Restore in the History window: the confirmation it asks (in a shared project)
    const std::string id = nth(1);
    for (const auto& x : list(a))
      if (x.id == id) restoreFromHistory(a, x);
    std::printf("versions ask: %s | %s | %s\n", a.confirm.open ? a.confirm.title.c_str() : "-", a.confirm.subtitle.c_str(), a.confirm.okLabel.c_str());
    if (!(args.size() > 2 && args[2] == "show")) a.confirm = {};  // "ask <n> show": left open (shots)
  } else if (c == "chat") {  // the shared project's chat, newest last
    collab::Session* cs = collabui::session(a);
    std::printf("versions chat: %zu\n", cs ? cs->chatMessages().size() : size_t{0});
    if (cs)
      for (const auto& m : cs->chatMessages()) std::printf("  chat %s: %s\n", m.author.c_str(), m.text.c_str());
  } else if (c == "checkpoint") {  // as Save checkpoint... in the History window: "checkpoint <name words>"
    std::string name;
    for (size_t k = 1; k < args.size(); ++k) name += (k > 1 ? " " : "") + args[k];
    history::saveCheckpoint(a.doc, name.empty() ? std::string("Checkpoint") : name);
  } else if (c == "deleteall") {  // as the second click of "Delete all versions of this project" (K-472 V7 follow-up)
    identify(a);
    if (g.keeper) g.keeper->removeStore();
    drain(5000);
    std::printf("versions deleteall: %zu left\n", list(a).size());
  } else if (c == "window") {  // File > Versions... ("window <w> <h>": at that size, e.g. the window's minimum)
    const bool all = args.size() > 1 && args[1] == "all";  // "window all [<w> <h>]": on the All filter
    if (all) historyui::openAll(a);
    else historyui::openVersions(a);
    const size_t at = all ? 2 : 1;
    if (args.size() >= at + 2) historyui::devSize(static_cast<float>(std::atof(args[at].c_str())), static_cast<float>(std::atof(args[at + 1].c_str())));
  }
  std::fflush(stdout);
}

// ---- Settings > Versions and recovery ------------------------------------------------------------

void settingsPage(App& a, float fieldW) {
  Settings& st = a.settings;
  const auto& P = pal();
  // How often.
  ui::BeginSection(tr("HOW OFTEN"));
  {
    static const double kMinutes[] = {1, 2, 5, 10, 15, 0};
    static const char* kNames[] = {i18n::N_("Every minute"), i18n::N_("Every 2 minutes"), i18n::N_("Every 5 minutes"), i18n::N_("Every 10 minutes"),
                                   i18n::N_("Every 15 minutes"), i18n::N_("Only on saves and big changes")};
    const double cur = st.getNumber("versions.minutes");
    int idx = 1;
    for (int i = 0; i < 6; ++i)
      if (cur == kMinutes[i]) idx = i;
    const char* labels[6];
    for (int i = 0; i < 6; ++i) labels[i] = tr(kNames[i]);
    int picked = -1;
    if (ui::OptionsAsMenus()) {
      ui::FormLabelFit(tr("Versions"), 168.0f, P.textDim);
      int k = idx;
      if (ui::OptionRow("vmin", labels, 6, &k, fieldW)) picked = k;
    } else {
      for (int i = 0; i < 6; ++i)
        if (ImGui::RadioButton(labels[i], idx == i)) picked = i;
    }
    if (picked >= 0) st.set("versions.minutes", kMinutes[picked]);
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::vec(P.textFaint), "%s",
                       tr("While the project changes, a version is kept this often. One is also kept before edits that replace much "
                          "of the project, on every save and before every restore."));
    ImGui::PopTextWrapPos();
  }
  ui::EndSection();

  // Where, and how much disk.
  ui::BeginSection(tr("STORAGE"));
  {
    bool side = st.getString("backup.location") == "project";
    if (ImGui::Checkbox(tr("Keep versions next to the project once it has been saved"), &side)) st.set("backup.location", side ? "project" : "global");
    ui::Hint("Off: in Gridline's settings folder, so project folders stay clean. On: in a \"<name> Versions\" folder beside the project file.");
    auto number = [&](const char* id, const char* key, double lo, double hi, const char* fmt) {
      double v = st.getNumber(key);
      ImGui::SetNextItemWidth(96);
      if (ImGui::InputDouble(id, &v, 0, 0, fmt)) st.set(key, gl::clampSafe(v, lo, hi));
    };
    ui::FormLabelFit(tr("Each project"), 168.0f, P.textDim);
    number("##vproj", "versions.projectMB", 50, 100000, "%.0f MB");
    ImGui::SameLine();
    ImGui::TextColored(theme::vec(P.textDim), "%s", tr("or"));
    ImGui::SameLine();
    a11ytree::formLabel((std::string(tr("Each project")) + ": " + tr("its size, whichever is more")).c_str());
    number("##vfac", "versions.projectFactor", 1, 1000, "%.0f x");
    ImGui::SameLine();
    ImGui::TextColored(theme::vec(P.textDim), "%s", tr("its size, whichever is more"));
    ui::FormLabelFit(tr("All projects"), 168.0f, P.textDim);
    number("##vtot", "versions.totalGB", 1, 10000, "%.0f GB");
    ui::FormLabelFit(tr("Pause below"), 168.0f, P.textDim);
    number("##vfloor", "versions.freeFloorGB", 0, 10000, "%.0f GB");
    ImGui::SameLine();
    ImGui::TextColored(theme::vec(P.textDim), "%s", tr("free on the disk"));
    const versions::Keeper::Status s = g.keeper ? g.keeper->status() : versions::Keeper::Status{};
    ui::FormLabelFit(tr("In use"), 168.0f, P.textDim);
    std::string use = (s.storeBytes >= 0 ? sizeText(s.storeBytes) : std::string("...")) + "  " + tr("this project");
    if (s.rootBytes >= 0) use += "   " + sizeText(s.rootBytes) + "  " + tr("all projects");
    ImGui::TextColored(theme::vec(P.text), "%s", use.c_str());
    if (s.failures > 0) {
      ImGui::PushTextWrapPos(0);
      ImGui::TextColored(theme::vec(P.hot), "%s", s.error.c_str());
      ImGui::PopTextWrapPos();
    }
    if (ui::TextButton(tr("Show folder"), false, 0, "Opens the folder this project's versions are kept in")) openFolder(s.storeDir.empty() ? root(a) : s.storeDir);
    ImGui::SameLine();
    const bool armed = g.armed == "deleteAll";
    if (ui::DangerButton(armed ? i18n::N_("Click again to delete them all") : i18n::N_("Delete all versions of this project"), armed, 0,
                         "Removes every version of this project from this computer (the project file stays)")) {
      if (armed) {
        if (g.keeper) g.keeper->removeStore();
        g.armed.clear();
        a.notify("Deleted all versions of this project");
      } else {
        g.armed = "deleteAll";
      }
    }
  }
  ui::EndSection();

  // Autosave over the project file itself (off for new installs; versions protect the work).
  ui::BeginSection(tr("AUTOSAVE"));
  {
    bool as = st.getBool("backup.autosave");
    if (ImGui::Checkbox(tr("Also save the project file itself every"), &as)) st.set("backup.autosave", as);
    ImGui::SameLine();
    int mins = static_cast<int>(st.getNumber("backup.autosaveMinutes"));
    ImGui::SetNextItemWidth(212);  // K-570 g: the track keeps its old length beside the number
    if (ImGui::SliderInt("##asmin", &mins, 1, 60, i18n::pluralForm(mins, "minute", "%d minutes"))) st.set("backup.autosaveMinutes", mins);
    ui::Hint("Off: the project file changes only when you save; versions keep everything in between. Only projects saved once.");
  }
  ui::EndSection();

  // K-472 V4: the newest few; the History window (its Versions filter) has them all, with their actions.
  ui::BeginSection(tr("RECENT VERSIONS"));
  {
    auto v = list(a);
    std::reverse(v.begin(), v.end());  // newest first
    const std::string what = a.projectFile().empty() ? std::string(tr("this unsaved project")) : fs::u8path(a.projectFile()).filename().u8string();
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::plural(static_cast<long>(v.size()), "%d version of %s", "%d versions of %s", what).c_str());
    ImGui::PopTextWrapPos();
    const int64_t now = unixNow();
    const float colWhen = ImGui::CalcTextSize("0000-00-00 00:00").x + theme::kS4;
    for (size_t k = 0; k < v.size() && k < 3; ++k) {
      const versions::Version& x = v[k];
      const float x0 = ImGui::GetCursorPosX();
      ImGui::TextUnformatted(localTime(x.time, !today(x.time)).c_str());
      ImGui::SameLine(x0 + colWhen);
      const std::string rest = versions::summaryLine(tr(reasonText(x.reason)), x.label, x.pinActive(now), x.reason == versions::kManual, tr("kept"));
      ImGui::PushTextWrapPos(0);
      ImGui::TextColored(theme::vec(x.reason == versions::kRecovered ? P.hot : P.textDim), "%s", rest.c_str());
      ImGui::PopTextWrapPos();
    }
    if (v.empty()) ImGui::TextColored(theme::vec(P.textDim), "%s", tr("No versions yet: they are kept while you work."));
    if (ui::TextButton(tr("Open versions..."), false, 0, "Opens the History window on its Versions filter: preview, restore, keep or delete a version"))
      historyui::openVersions(a);
  }
  ui::EndSection();

  // Backups written before versions existed: read only.
  const auto old = a.backups ? a.backups->list(a.projectPath) : std::vector<std::string>{};
  if (!old.empty()) {
    ui::BeginSection(tr("OLDER BACKUPS"));
    std::vector<std::string> o(old.rbegin(), old.rend());
    g.pickOld = gl::clampSafe(g.pickOld, 0, static_cast<int>(o.size()) - 1);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.surface950));
    const float rowH = ImGui::GetTextLineHeightWithSpacing();
    ImGui::BeginChild("##oldbackups", ImVec2(std::max(fieldW, ImGui::GetContentRegionAvail().x), rowH * 3 + theme::kS2), ImGuiChildFlags_Borders);
    for (size_t i = 0; i < o.size(); ++i) {
      ImGui::PushID(static_cast<int>(i));
      if (ImGui::Selectable(fs::u8path(o[i]).filename().u8string().c_str(), g.pickOld == static_cast<int>(i))) g.pickOld = static_cast<int>(i);
      ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    const std::string path = o[static_cast<size_t>(g.pickOld)];
    if (ui::TextButton(tr("Open as new project"), false, 0, "Opens the backup as a separate, unsaved project")) {
      a.guardUnsaved([&a, path]() {
        Song s;
        std::string err;
        if (loadProject(path, s, &err)) {
          s.info.uid.clear();
          a.startProject(std::move(s));
        } else {
          a.notify("Could not read the backup: " + err, true);
        }
      });
    }
    ImGui::SameLine();
    ImGui::TextColored(theme::vec(P.textFaint), "%s", tr("Written before versions; kept as they are."));
    ui::EndSection();
  }
}

}  // namespace gl::versionsui
