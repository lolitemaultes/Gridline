// Gridline: c080 safety fixes (K-472 slice V0). Checks:
//  * a write that fails part way (the file size limit stands in for a full disk) returns false,
//    keeps the old file byte for byte and leaves no temp file, for writeFileSynced, saveProject and
//    a backup;
//  * two projects with the same name in different folders keep separate backups (listed, pruned and
//    restored apart), older backups without a key stay listed and are never pruned, and a project
//    renamed from ".gridline.json" to ".gridline" keeps its backups;
//  * a failing backup is retried after 5 s, 30 s, 2 min, then every 10 min, and a success resets it;
//  * a durable save loads back and leaves nothing beside it.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#if !defined(_WIN32)
#include <csignal>
#include <sys/resource.h>
#endif
#include "Check.h"
#include "core/Backup.h"
#include "core/Project.h"
#include "core/Song.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }

std::string readAll(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

std::vector<std::string> namesIn(const fs::path& dir) {
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(dir, ec)) out.push_back(e.path().filename().u8string());
  std::sort(out.begin(), out.end());
  return out;
}

fs::path scratchDir() {
  fs::path d = fs::current_path() / "c080_safety_scratch";  // ctest runs in the build folder
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d);
  return d;
}

Song songWithTempo(double bpm) {
  Song s = makeEmptySong();
  s.tempo = bpm;
  return s;
}

#if !defined(_WIN32)
// Every write past `bytes` fails (EFBIG), as writes fail on a full disk.
struct FileSizeLimit {
  rlimit old{};
  bool on = false;
  explicit FileSizeLimit(rlim_t bytes) {
    std::signal(SIGXFSZ, SIG_IGN);
    if (getrlimit(RLIMIT_FSIZE, &old) != 0) return;
    rlimit lim = old;
    lim.rlim_cur = bytes;
    on = setrlimit(RLIMIT_FSIZE, &lim) == 0;
  }
  ~FileSizeLimit() {
    if (on) setrlimit(RLIMIT_FSIZE, &old);
  }
};

void testFailedWrites(const fs::path& root) {
  const fs::path dir = root / "fail";
  fs::create_directories(dir);
  const fs::path file = dir / "copy.gridline";
  const std::string good = projectToText(songWithTempo(123.0));
  std::string err;
  check(writeFileSynced(file.u8string(), good, &err), "the good copy is written");
  std::string big = projectToText(songWithTempo(99.0));
  big.append(256 * 1024, ' ');  // far past the limit below
  {
    FileSizeLimit limit(8 * 1024);
    check(limit.on, "the file size limit is set (the failure is injected)");
    err.clear();
    check(!writeFileSynced(file.u8string(), big, &err) && !err.empty(), "a write cut short fails: " + err);
    check(readAll(file) == good, "the old copy stays byte for byte after the failed write");
    check(namesIn(dir) == std::vector<std::string>{"copy.gridline"}, "no temp file is left behind");
    err.clear();
    check(!writeFileAtomic(file.u8string(), big, &err) && readAll(file) == good, "writeFileAtomic keeps the old copy too");
    Song bigSong = songWithTempo(98.0);
    bigSong.trackReceipt.assign(64 * 1024, 'x');
    err.clear();
    check(!saveProject(file.u8string(), bigSong, &err) && readAll(file) == good, "a failed project save keeps the old file");
    // A backup that fails: no file, a failure counted, and the old backups stay.
    BackupPolicy pol;
    pol.globalFolder = (dir / "backups").u8string();
    BackupManager bm(pol);
    const std::string proj = (dir / "Song.gridline").u8string();
    check(bm.write(bigSong, proj, 1700000000, &err).empty() && bm.failures() == 1, "a failed backup counts one failure");
    check(bm.list(proj).empty(), "a failed backup leaves no cut-short file");
  }
  Song back;
  check(loadProject(file.u8string(), back) && back.tempo == 123.0, "the kept copy still loads");
  check(writeFileSynced(file.u8string(), big, &err) && readAll(file) == big, "with room again the write goes through");
}
#endif

void testSameNamedProjects(const fs::path& root) {
  const fs::path a = root / "a", b = root / "b";
  fs::create_directories(a);
  fs::create_directories(b);
  BackupPolicy pol;
  pol.maxCount = 2;
  pol.globalFolder = (root / "backups").u8string();
  BackupManager bm(pol);
  const std::string pa = (a / "Song.gridline").u8string(), pb = (b / "Song.gridline").u8string();
  check(BackupManager::keyOf(pa) != BackupManager::keyOf(pb) && BackupManager::keyOf(pa).size() == 8, "the two projects have different keys");
  check(BackupManager::keyOf(pa) == BackupManager::keyOf((a / "Song.gridline.json").u8string()), "the older file name has the same key");
  check(BackupManager::keyOf((a / "." / "Song.gridline").u8string()) == BackupManager::keyOf(pa), "however the folder is spelled");
  check(BackupManager::keyOf("").empty(), "an unsaved project has no key");
  // An older backup without a key (written before this fix).
  std::string err;
  fs::create_directories(fs::u8path(pol.globalFolder));
  const std::string legacy = (fs::u8path(pol.globalFolder) / "Song (backup 2020-01-01 10-00-00).gridline").u8string();  // the folder's own separator
  check(saveProject(legacy, songWithTempo(77.0), &err), "an older backup without a key");

  const int64_t t0 = 1700000000;
  const std::string fa = bm.write(songWithTempo(111.0), pa, t0, &err);
  const std::string fb = bm.write(songWithTempo(222.0), pb, t0 + 1, &err);
  check(!fa.empty() && !fb.empty() && fa != fb, "both projects are backed up");
  check(fs::u8path(fa).filename().u8string().rfind("Song (backup ", 0) == 0, "a backup is still named after the project: " + fa);
  auto la = bm.list(pa), lb = bm.list(pb);
  check(la.size() == 2 && lb.size() == 2, "each lists its own backup and the older one");
  check(la.front() == legacy && lb.front() == legacy, "the older backup is listed first (oldest)");
  check(la.back() == fa && lb.back() == fb, "the newest is each project's own");
  Song back;
  check(loadProject(la.back(), back) && back.tempo == 111.0, "revert to the last backup of A loads A");
  check(loadProject(lb.back(), back) && back.tempo == 222.0, "revert to the last backup of B loads B");
  // Pruning A's backups leaves B's and the older one alone.
  for (int i = 1; i <= 3; ++i) bm.write(songWithTempo(111.0 + i), pa, t0 + 10 * i, &err);
  la = bm.list(pa);
  lb = bm.list(pb);
  check(la.size() == 3 && la.front() == legacy, "A keeps maxCount of its own plus the older one");
  check(lb.size() == 2 && lb.back() == fb, "B's backup survives A's pruning");
  check(loadProject(la.back(), back) && back.tempo == 114.0, "A's newest is its last write");
  // Renamed from the older ".gridline.json": still the same backups.
  check(bm.list((a / "Song.gridline.json").u8string()) == la, "the older file name lists the same backups");
}

void testBackoff(const fs::path& root) {
  BackupPolicy pol;  // every 5 minutes
  const fs::path blocker = root / "not-a-folder";
  { std::ofstream(blocker) << "x"; }
  pol.globalFolder = (blocker / "Backup").u8string();  // a folder inside a file: every write fails
  BackupManager bm(pol);
  const std::string proj = (root / "Song.gridline").u8string();
  const Song s = songWithTempo(130.0);
  std::string err;
  int64_t t = 1700000000;
  check(bm.due(t), "the first backup is due");
  check(bm.write(s, proj, t, &err).empty() && !err.empty() && bm.failures() == 1, "the first failure: " + err);
  const int64_t waits[] = {5, 30, 120, 600, 600, 600};
  bool ok = true;
  for (int i = 0; i < 6; ++i) {
    const int64_t w = waits[i];
    ok = ok && BackupManager::retryDelaySeconds(bm.failures()) == w && !bm.due(t + w - 1) && bm.due(t + w);
    t += w;
    if (i < 5) ok = ok && bm.write(s, proj, t, &err).empty() && bm.failures() == i + 2;
  }
  check(ok, "retries wait 5 s, 30 s, 2 min, then 10 min");
  check(BackupManager::retryDelaySeconds(0) == 0 && BackupManager::retryDelaySeconds(50) == 600, "the delay stays at 10 minutes");
  // The folder can be made again: the next try succeeds and the normal interval returns.
  fs::remove(blocker);
  const std::string f = bm.write(s, proj, t, &err);
  check(!f.empty() && bm.failures() == 0, "a success resets the failures");
  check(!bm.due(t + 299) && bm.due(t + 300), "then the normal interval");
  BackupPolicy never;
  never.frequency = BackupFrequency::Never;
  never.globalFolder = pol.globalFolder;
  check(!BackupManager(never).due(t), "no backups at the Never level");
}

void testDurableSave(const fs::path& root) {
  const fs::path dir = root / "save";
  fs::create_directories(dir);
  const fs::path file = dir / "Project.gridline";
  std::string err;
  check(saveProject(file.u8string(), songWithTempo(140.0), &err), "a project is saved");
  check(saveProject(file.u8string(), songWithTempo(141.0), &err), "and saved over");
  Song back;
  check(loadProject(file.u8string(), back) && back.tempo == 141.0, "the saved project loads");
  check(namesIn(dir) == std::vector<std::string>{"Project.gridline"}, "nothing else is left beside it");
}

}  // namespace

int main() {
  const fs::path root = scratchDir();
#if !defined(_WIN32)
  testFailedWrites(root);
#endif
  testSameNamedProjects(root);
  testBackoff(root);
  testDurableSave(root);
  std::error_code ec;
  fs::remove_all(root, ec);
  return finish();
}
