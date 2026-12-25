// Gridline: K-472 V1 (versions store) and the core half of V2. Checks:
//  * names: UTC stamp + sequence + pid, parsed back; a clock moved back never reorders;
//  * the project id: written and read with the project, a bad one ignored, templates drop it; the
//    paths index for projects without one (same-named projects apart, non-ASCII folders); a copied
//    project forks its id, a moved one keeps it;
//  * crash and power-loss safety of the store: a failing write (full disk, I/O error) leaves no
//    file and no temp and every older version intact; a full disk is thinned once and tried once
//    more; a written copy that does not read back never replaces anything; a version cut short
//    afterwards is never offered (quarantined ".bad"), refused by read(), and the good one before it
//    stays protected; a rebuilt manifest; old temp files swept;
//  * thinning over a simulated year (fake clock), pins, the week-kept reasons, the per-project
//    budget (500 MB or 20 x the project) and the 5 GB total across stores; the free-space floor;
//  * the live copy replaced only by a whole, checked copy;
//  * the store is excluded from backups;
//  * the worker: versions written off the calling thread, failures back off 1, 2, 5, 10 minutes;
//  * settings migration: backup.frequency -> versions.minutes, autosave left as it was;
//  * the crash report finds the live copy through the session's meta.
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Crash.h"
#include "core/Project.h"
#include "core/Settings.h"
#include "core/Song.h"
#include "core/Templates.h"
#include "core/VersionKeeper.h"
#include "core/Versions.h"

using namespace gl;
using namespace gl::versions;
namespace fs = std::filesystem;

namespace {

void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }

std::string readAll(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

void writeAll(const fs::path& p, const std::string& s) {
  fs::create_directories(p.parent_path());
  std::ofstream f(p, std::ios::binary);
  f << s;
}

std::vector<std::string> namesIn(const fs::path& dir) {
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(dir, ec)) out.push_back(e.path().filename().u8string());
  std::sort(out.begin(), out.end());
  return out;
}

bool anyTemp(const fs::path& dir) {
  std::error_code ec;
  for (const auto& e : fs::recursive_directory_iterator(dir, ec))
    if (e.path().filename().u8string().find(".tmp.") != std::string::npos) return true;
  return false;
}

fs::path scratch() {
  fs::path d = fs::current_path() / "versions_store_scratch";  // ctest runs in the build folder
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

WriteRequest req(const std::string& text, const char* reason = kTimed) {
  WriteRequest r;
  r.text = text;
  r.reason = reason;
  r.title = "Song";
  return r;
}

constexpr int64_t kT0 = 1796000000;  // 2026-11-30, UTC seconds
const int64_t kPlenty = int64_t(500) * kGB;

void names() {
  const std::string id = versionId(kT0, 42, 1234);
  int64_t t = 0;
  uint64_t seq = 0;
  check(parseVersionId(id, t, seq) && t == kT0 && seq == 42, "a version id names its UTC time and sequence: " + id);
  check(id.find('Z') == 15 && id.find("-000042-1234") != std::string::npos, "the id is a UTC stamp, a 6-digit sequence and the pid");
  check(!parseVersionId("notes", t, seq) && !parseVersionId("20261130T000000Z-", t, seq), "other names are not versions");
  // A clock moved back: the later write has the earlier time, and the sequence still puts it last.
  const fs::path root = scratch() / "clock";
  Store st((root / "s").u8string());
  check(st.write(req("{\"a\":1}\n"), kT0 + 600, Limits{}).ok, "a version written at 10:10");
  check(st.write(req("{\"a\":2}\n"), kT0, Limits{}).ok, "a version written after the clock went back to 10:00");
  const auto v = st.list();
  check(v.size() == 2 && v.back().seq > v.front().seq && v.back().time < v.front().time,
        "the sequence decides the order, not the clock");
  std::string text;
  check(st.read(v.back().id, text) && text == "{\"a\":2}\n", "the newest by sequence is the last one written");
}

void projectId() {
  Song s = songWithTempo(128);
  s.info.uid = newUid();
  check(validUid(s.info.uid) && newUid() != newUid(), "ids are 16 hex digits, different each time");
  Song back;
  check(loadProjectText(projectToText(s), "", back) && back.info.uid == s.info.uid, "the project file carries its id");
  Song plain = songWithTempo(128);
  check(projectToText(plain).find("\"uid\"") == std::string::npos, "a project without an id writes none (older files stay as they were)");
  std::string t = projectToText(s);
  const size_t at = t.find(s.info.uid);
  t.replace(at, 16, "NOT-AN-ID-AT-ALL");
  Song bad;
  check(loadProjectText(t, "", bad) && bad.info.uid.empty(), "a malformed id is ignored");
  const fs::path d = scratch() / "tmpl";
  const fs::path f = d / "t.gridline";
  fs::create_directories(d);
  check(saveProject(f.u8string(), s), "a template saved from a project with an id");
  Song fromTemplate;
  check(loadTemplate(f.u8string(), fromTemplate) && fromTemplate.info.uid.empty(), "a project made from a template gets an id of its own");
}

void pathsIndex() {
  const fs::path root = scratch() / "paths";
  const fs::path a = root / "A" / "Song.gridline", b = root / "B" / "Song.gridline";
  const std::string ua = uidForPath(root.u8string(), a.u8string(), true);
  const std::string ub = uidForPath(root.u8string(), b.u8string(), true);
  check(validUid(ua) && validUid(ub) && ua != ub, "two projects called Song in different folders get different ids (P3)");
  check(uidForPath(root.u8string(), a.u8string(), false) == ua, "an old project finds its id again by its path");
  check(uidForPath(root.u8string(), (root / "C" / "x.gridline").u8string(), false).empty(), "an unknown path has no id until one is made");
  const fs::path j = root / fs::u8path(u8"音楽 été \U0001F3B5") / fs::u8path(u8"曲.gridline");
  const std::string uj = uidForPath(root.u8string(), j.u8string(), true);
  check(validUid(uj) && uidForPath(root.u8string(), j.u8string(), false) == uj, "Japanese, accented and emoji folder names work");
  check(fs::u8path(sideStoreDir(j.u8string())).filename().u8string() == u8"曲 Versions", "the store next to a project is \"<name> Versions\"");
  check(sideStoreDir("").empty(), "an unsaved project has no store next to it");
  Store st(sideStoreDir(j.u8string()));
  check(st.write(req("{\"x\":1}\n"), kT0, Limits{}).ok && st.list().size() == 1, "a store in a non-ASCII folder holds versions");
}

void copies() {
  const fs::path root = scratch() / "copies";
  const fs::path orig = root / "work" / "Song.gridline", copy = root / "work" / "Song copy.gridline", moved = root / "elsewhere" / "Song.gridline";
  Song s = songWithTempo(120);
  s.info.uid = newUid();
  fs::create_directories(orig.parent_path());
  check(saveProject(orig.u8string(), s), "the original saved");
  Store st(storeDirFor(root.u8string(), s.info.uid));
  Manifest m;
  m.uid = s.info.uid;
  m.lastPath = orig.u8string();
  check(st.saveManifest(m), "its store remembers where it lives");
  check(!claim(root.u8string(), s.info.uid, orig.u8string()).forked, "the project at its own path is itself");
  fs::copy_file(orig, copy);
  const Claim c = claim(root.u8string(), s.info.uid, copy.u8string());
  check(c.forked && validUid(c.uid) && c.uid != s.info.uid && c.parent == s.info.uid, "a copy (the original still there) gets its own id");
  fs::create_directories(moved.parent_path());
  fs::rename(orig, moved);
  check(!claim(root.u8string(), s.info.uid, moved.u8string()).forked, "a moved project keeps its id and its versions");
  st.saveManifest(m);
  fs::remove(fs::path(m.lastPath));
  check(st.manifest().uid == s.info.uid, "the manifest reads back");
  fs::remove(fs::u8path(st.dir()) / "manifest.json");
  check(st.write(req("{\"x\":1}\n"), kT0, Limits{}).ok, "a version into a store whose manifest is gone");
  check(st.manifest().uid == s.info.uid && st.manifest().title == "Song", "the manifest is rebuilt from the folder name and the versions");
}

void durability() {
  const fs::path root = scratch() / "safe";
  Store st((root / "s").u8string());
  const Limits lim;
  const std::string good1 = projectToText(songWithTempo(100)), good2 = projectToText(songWithTempo(101));
  check(st.write(req(good1, kSave), kT0, lim).ok && st.write(req(good2), kT0 + 120, lim).ok, "two good versions");
  const auto before = namesIn(st.versionsDir());

  setWriteFaultForTests(EIO, 1, 1);
  WriteResult r = st.write(req(projectToText(songWithTempo(102))), kT0 + 240, lim);
  check(!r.ok && r.errnum == EIO && !r.error.empty(), "an I/O error fails the version, with the reason");
  check(namesIn(st.versionsDir()) == before && !anyTemp(root), "nothing half-written is left, and the good versions are untouched");

  setWriteFaultForTests(ENOSPC, 1, 1);
  r = st.write(req(projectToText(songWithTempo(103))), kT0 + 360, lim);
  check(r.ok, "a full disk: the store is thinned once and the write tried once more");
  setWriteFaultForTests(ENOSPC, 1, 2);
  const auto mid = namesIn(st.versionsDir());
  r = st.write(req(projectToText(songWithTempo(104))), kT0 + 480, lim);
  check(!r.ok && r.errnum == ENOSPC && r.error.find("disk is full") != std::string::npos, "still full after one retry: the write fails, said in words");
  check(namesIn(st.versionsDir()) == mid && !anyTemp(root), "and leaves every version as it was, with no temp file");
  setWriteFaultForTests(0);

  // A copy that does not read back intact never replaces the file.
  const fs::path f = root / "plain.txt";
  check(writeFileSynced(f.u8string(), "old"), "a file");
  check(!writeFileSyncedChecked(f.u8string(), "new", [](const std::string&) { return false; }) && readAll(f) == "old" && !anyTemp(root),
        "a write whose read-back fails keeps the old file and no temp");
  check(writeFileSyncedChecked(f.u8string(), "new", [](const std::string& tmp) { return readAll(fs::u8path(tmp)) == "new"; }) && readAll(f) == "new",
        "a write that reads back whole replaces it");

  // Cut short after it was written (a drive that lied about the sync, a person's tool): never offered.
  auto v = st.list();
  const Version newest = v.back();
  std::string text;
  check(st.read(newest.id, text) && text.size() == static_cast<size_t>(newest.size), "the newest version reads back");
  writeAll(fs::u8path(newest.path), text.substr(0, text.size() / 3));
  check(!st.read(newest.id, text), "a version cut short is refused when read");
  v = st.list();
  check(!v.back().good, "and listed as damaged");
  const auto gone = toThin(v, kT0 + 600, kPlenty);
  bool keptGood = true;
  for (size_t i : gone)
    if (v[i].good && v[i].id == v[v.size() - 2].id) keptGood = false;
  check(keptGood, "the good version before it stays (it is the newest good one)");
  check(st.quarantine() == 1, "the damaged one is quarantined");
  check(fs::exists(fs::u8path(st.versionsDir()) / fs::u8path(newest.id + ".gridline.bad")), "as <id>.gridline.bad, never offered");
  v = st.list();
  bool listed = false;
  for (const auto& x : v) listed = listed || x.id == newest.id;
  check(!listed && !v.empty() && v.back().good, "the list offers only good versions");
  check(st.write(req(good1), kT0 + 700, lim).ok && st.list().back().seq > newest.seq, "the next version takes a sequence after the bad one");

  // A temp file left by a write that was cut off is swept once it is old.
  const fs::path stale = fs::u8path(st.versionsDir()) / "x.gridline.tmp.1.0", fresh = fs::u8path(st.versionsDir()) / "y.gridline.tmp.1.1";
  writeAll(stale, "half");
  writeAll(fresh, "half");
  fs::last_write_time(stale, fs::file_time_type::clock::now() - std::chrono::hours(2));
  check(st.sweepTemps() == 1 && !fs::exists(stale) && fs::exists(fresh), "temp files older than an hour are swept, newer ones stay");
  fs::remove(fresh);

  // Meta goes with its version: a failing meta write removes the version too.
  setWriteFaultForTests(EIO, 2, 1);  // the version's write passes, its meta fails
  const auto pre = namesIn(st.versionsDir());
  r = st.write(req(good2), kT0 + 800, lim);
  setWriteFaultForTests(0);
  check(!r.ok && namesIn(st.versionsDir()) == pre, "a version whose meta cannot be written is not kept half");

  check(excludedFromBackups(st.dir()), "the store is excluded from backups (Time Machine / CACHEDIR.TAG)");
}

void live() {
  const fs::path root = scratch() / "live";
  const fs::path f = root / "recovery" / "123-4.gridline";
  check(writeLiveCopy(f.u8string(), "first") && readAll(f) == "first", "the live copy is written");
  setWriteFaultForTests(ENOSPC, 1, 1);
  check(!writeLiveCopy(f.u8string(), "second, never whole"), "a live copy that fails part way reports it");
  setWriteFaultForTests(0);
  check(readAll(f) == "first" && !anyTemp(root), "and the previous live copy stays whole");
  check(writeLiveCopy(f.u8string(), "third") && readAll(f) == "third", "the next one replaces it");
  setFreeSpaceProbeForTests([](const std::string&) { return int64_t(9); });
  check(!writeLiveCopy(f.u8string(), "no room for this") && readAll(f) == "third", "no room for a copy: the old one stays");
  setFreeSpaceProbeForTests([](const std::string&) { return kPlenty; });
}

Version mk(int64_t t, uint64_t seq, const char* reason = kTimed, int64_t size = 1000) {
  Version v;
  v.id = versionId(t, seq, 1);
  v.time = t;
  v.seq = seq;
  v.reason = reason;
  v.size = size;
  v.hasMeta = true;
  return v;
}

void thinning() {
  // A year of work: 6 hours a day, a timed version every 2 minutes, a save every hour, a pinned one
  // on day 3, thinned after every write as the store does.
  std::vector<Version> v;
  uint64_t seq = 0;
  size_t most = 0;
  bool pinKept = true, newestKept = true, savesKeptAWeek = true;
  int64_t pinnedId = -1;
  for (int day = 0; day < 365; ++day)
    for (int m = 0; m < 6 * 60; m += 2) {
      const int64_t now = kT0 + day * 86400LL + 9 * 3600 + m * 60;
      Version x = mk(now, ++seq, m % 60 == 0 ? kSave : kTimed);
      if (day == 3 && m == 0) {
        x.pinned = true;
        pinnedId = static_cast<int64_t>(x.seq);
      }
      v.push_back(x);
      const auto gone = toThin(v, now, kPlenty);
      for (size_t i : gone) {
        if (static_cast<int64_t>(v[i].seq) == pinnedId) pinKept = false;
        if (v[i].seq + 3 > seq) newestKept = false;
        if (v[i].reason == std::string(kSave) && now - v[i].time < 7 * 86400) savesKeptAWeek = false;
      }
      std::vector<Version> next;
      std::set<size_t> g(gone.begin(), gone.end());
      for (size_t i = 0; i < v.size(); ++i)
        if (!g.count(i)) next.push_back(v[i]);
      v.swap(next);
      most = std::max(most, v.size());
    }
  const int64_t end = v.back().time;
  check(most < 400, "a year of work never holds more than a few hundred versions (" + std::to_string(most) + ")");
  check(pinKept, "a pinned version is kept for ever");
  check(newestKept, "the newest 3 are always kept");
  check(savesKeptAWeek, "saves are kept for 7 days");
  bool tooOld = false;
  for (const auto& x : v)
    if (!x.pinned && end - x.time > 61 * 86400LL) tooOld = true;
  check(!tooOld, "nothing older than 60 days is kept unless pinned");
  std::set<int64_t> days;
  for (const auto& x : v)
    if (end - x.time < 59 * 86400LL) days.insert((x.time - kT0) / 86400);
  check(days.size() >= 58, "one version a day at least for the last 60 days (" + std::to_string(days.size()) + ")");
  int lastHour = 0;
  for (const auto& x : v)
    if (end - x.time < 3600) ++lastHour;
  check(lastHour >= 25 && lastHour <= 31, "the last hour keeps one every 2 minutes (" + std::to_string(lastHour) + ")");

  // A future time (the clock moved back since) counts as brand new; a far-past timed one goes.
  std::vector<Version> w = {mk(kT0 - 100 * 86400LL, 1), mk(kT0 + 86400, 2), mk(kT0, 3), mk(kT0 + 1, 4), mk(kT0 + 2, 5)};
  const auto g2 = toThin(w, kT0, kPlenty);
  check(g2.size() == 1 && g2[0] == 0, "a version from the future is kept; one 100 days old goes");

  // Budget: 10 MB versions, 500 MB per project: the oldest go first; protected ones never.
  std::vector<Version> b;
  for (int i = 0; i < 80; ++i) b.push_back(mk(kT0 + i * 10, static_cast<uint64_t>(i + 1), i == 5 ? kManual : kTimed, 10 * kMB));
  b[5].pinned = true;
  for (int i = 0; i < 80; ++i) b[static_cast<size_t>(i)].time = kT0 - (80 - i) * 86400LL / 4;  // one every 6 hours, spread over days
  const Limits lim;
  const int64_t budget = projectBudget(lim, 10 * kMB);
  check(budget == 500 * kMB, "a small project's budget is 500 MB");
  check(projectBudget(lim, 100 * kMB) == 2000 * kMB, "a 100 MB project's budget is 20 x its size");
  const auto g3 = toThin(b, kT0, 300 * kMB);
  int64_t left = 0;
  bool pinGone = false;
  for (size_t i = 0; i < b.size(); ++i)
    if (std::find(g3.begin(), g3.end(), i) == g3.end()) left += b[i].size;
    else if (i == 5) pinGone = true;
  check(left <= 300 * kMB && !pinGone, "over budget the oldest go, never a pinned one");
  bool newestGone = false;
  for (size_t i : g3) newestGone = newestGone || i + 3 >= b.size();
  check(!newestGone, "and never the newest 3");
}

void budgets() {
  const fs::path root = scratch() / "root";
  Limits lim;
  lim.perProjectBytes = 1000000;
  lim.perProjectFactor = 1;
  lim.totalBytes = 30000;
  lim.freeFloorBytes = 0;
  const std::string big(4000, 'x');
  const std::string a = storeDirFor(root.u8string(), newUid()), b = storeDirFor(root.u8string(), newUid());
  for (int i = 0; i < 6; ++i) {
    Store(a).write(req(big), kT0 - 30 * 86400LL + i * 86400LL, lim);  // one a day: the tiers keep them all
    Store(b).write(req(big), kT0 - 30 * 86400LL + i * 86400LL + 3600, lim);
  }
  check(Store(a).list().size() == 6 && Store(b).list().size() == 6, "two stores of 6 versions each");
  check(rootBytes(root.u8string()) > lim.totalBytes, "together over the total budget");
  const int n = thinAll(root.u8string(), kT0, lim);
  check(n > 0 && rootBytes(root.u8string()) <= lim.totalBytes, "the total budget removes the oldest anywhere (" + std::to_string(n) + ")");
  check(Store(a).list().size() >= 3 && Store(b).list().size() >= 3, "each store keeps its newest 3");

  // The free-space floor: under it, no version and nothing thrown away beyond the usual thinning.
  Store st((scratch() / "floor").u8string());
  const Limits real;
  check(st.write(req(big), kT0, real).ok, "a version with room to spare");
  setFreeSpaceProbeForTests([](const std::string&) { return int64_t(4) * kGB; });
  const WriteResult r = st.write(req(big), kT0 + 120, real);
  check(!r.ok && r.lowDisk && r.error.find("5 GB") != std::string::npos, "under 5 GB free: no version, and it says why");
  check(st.list().size() == 1, "the version already there is kept");
  setFreeSpaceProbeForTests([](const std::string&) { return int64_t(5) * kGB + 10000; });
  check(st.write(req(big), kT0 + 240, real).ok, "just over 5 GB (plus room for the copy): written again");
  setFreeSpaceProbeForTests(nullptr);
  check(freeSpace(st.dir()) > 0, "the real probe reads this disk's free space");
  setFreeSpaceProbeForTests([](const std::string&) { return kPlenty; });

  // Pins and deletes.
  const auto v = st.list();
  check(st.setPinned(v.front().id, true) && st.list().front().pinned, "a version is pinned");
  std::string err;
  check(!st.remove(v.back().id, &err) && !err.empty(), "the newest version cannot be deleted");
  check(st.remove(v.front().id) && st.list().size() == 1, "an older one can");
  check(st.removeAll() && !fs::exists(fs::u8path(st.dir())), "Delete all versions of this project removes its store");
}

void keeper() {
  const fs::path root = scratch() / "keeper";
  Keeper k(root.u8string(), Limits{});
  Manifest m;
  m.uid = newUid();
  m.title = "Song";
  k.setProject(storeDirFor(root.u8string(), m.uid), m, "");
  WriteRequest r;
  r.reason = kTimed;
  r.label = "add note";
  r.title = "Song";
  k.post(songWithTempo(133), r, kT0);
  check(k.drain(10000), "the worker finishes");
  auto st = k.status();
  auto v = k.versions();
  check(v.size() == 1 && st.failures == 0 && st.lastVersionId == v[0].id && v[0].label == "add note", "a version written on the worker, listed");
  std::string text;
  Song back;
  check(Store(st.storeDir).read(v[0].id, text) && loadProjectText(text, "", back) && back.tempo == 133 && back.info.uid == m.uid,
        "it is the song, carrying its store's id");
  setWriteFaultForTests(EIO, 1, 1);
  k.post(songWithTempo(134), r, kT0 + 60);
  k.drain(10000);
  st = k.status();
  check(st.failures == 1 && !st.error.empty() && k.versions().size() == 1, "a failed write is counted and said once");
  check(!k.mayTry(kT0 + 60 + 59) && k.mayTry(kT0 + 60 + 60), "the next timed try waits a minute");
  check(retryDelaySeconds(2) == 120 && retryDelaySeconds(3) == 300 && retryDelaySeconds(9) == 600, "then 2, 5, then 10 minutes");
  k.post(songWithTempo(135), r, kT0 + 200);
  k.drain(10000);
  check(k.status().failures == 0 && k.versions().size() == 2, "a success ends the failed state");
  const fs::path livePath = root / "recovery" / "77-1.gridline";
  bool doneOk = false;
  check(k.postLive(songWithTempo(136), livePath.u8string(), 9, kT0 + 201, [&doneOk](bool ok) { doneOk = ok; }), "a live copy posted");
  k.drain(10000);
  st = k.status();
  Song lv;
  check(doneOk && st.lastLivePath == livePath.u8string() && st.lastLiveRevision == 9 && loadProject(livePath.u8string(), lv) && lv.tempo == 136,
        "and written on the worker, whole");

  // A copy: the worker forks the id and the next versions go to the new store.
  const fs::path orig = root / "p" / "Song.gridline", copy = root / "p" / "Song 2.gridline";
  Song s = songWithTempo(90);
  s.info.uid = m.uid;
  fs::create_directories(orig.parent_path());
  saveProject(orig.u8string(), s);
  Manifest mm = m;
  mm.lastPath = orig.u8string();
  Store(st.storeDir).saveManifest(mm);
  fs::copy_file(orig, copy);
  k.setProject(storeDirFor(root.u8string(), m.uid), mm, copy.u8string());
  k.post(songWithTempo(91), r, kT0 + 300);
  k.drain(10000);
  st = k.status();
  check(st.forks == 1 && st.uid != m.uid && st.parent == m.uid && k.versions().size() == 1, "a copied project forks to a store of its own");
  check(Store(storeDirFor(root.u8string(), m.uid)).list().size() == 2, "the original's versions stay with the original");
}

void settingsMigration() {
  const fs::path d = scratch() / "settings";
  Settings fresh;
  check(fresh.getNumber("versions.minutes") == 2 && !fresh.getBool("backup.autosave"),
        "a new install: a version every 2 minutes, and autosave does not write over the project file");
  auto load = [&](const std::string& values) {
    writeAll(d / "settings.json", "{\"format\":\"gridline-settings\",\"version\":1,\"values\":{" + values + "}}\n");
    Settings s;
    s.load((d / "settings.json").u8string());
    return s;
  };
  check(load("\"backup.frequency\":0").getNumber("versions.minutes") == 0, "backups set to Never: no timed versions");
  check(load("\"backup.frequency\":1").getNumber("versions.minutes") == 15, "Rarely: every 15 minutes");
  check(load("\"backup.frequency\":3").getNumber("versions.minutes") == 2, "the old default: the new one (2 minutes)");
  check(load("\"backup.frequency\":5").getNumber("versions.minutes") == 1, "Very frequently: every minute");
  check(load("\"backup.frequency\":0,\"versions.minutes\":7").getNumber("versions.minutes") == 7, "a choice made since stays");
  check(load("\"backup.autosave\":true").getBool("backup.autosave"), "someone who had autosave on keeps it");
}

void crashFindsLiveCopy() {
  const fs::path cfg = scratch() / "cfg";
  const fs::path rec = fs::u8path(crash::recoveryDir(cfg.u8string()));
  const fs::path rep = fs::u8path(crash::reportsDir(cfg.u8string()));
  const std::string sid = "1796000000-4242";
  const fs::path live = cfg / "versions" / "0123456789abcdef" / "live" / fs::u8path(sid + ".gridline");
  writeAll(live, projectToText(songWithTempo(150)));
  writeAll(rec / (sid + ".meta"), "original=/x/Song.gridline\nsaved=1796000100\ncopy=" + live.u8string() + "\n");
  writeAll(rep / "crash-1.txt", "kind: crash\nsession: " + sid + "\n");
  crash::PendingReport r = crash::readReport(cfg.u8string(), (rep / "crash-1.txt").u8string());
  check(r.recoveryFile == live.u8string() && r.originalProject == "/x/Song.gridline" && r.recoverySaved == 1796000100,
        "the crash report offers the live copy in the versions store");
  writeAll(rec / (sid + ".gridline"), projectToText(songWithTempo(151)));
  writeAll(rec / (sid + ".rescued"), "1796000200");
  r = crash::readReport(cfg.u8string(), (rep / "crash-1.txt").u8string());
  check(r.recoveryFile == (rec / (sid + ".gridline")).u8string() && r.recoveryRescued, "a copy rescued at the moment of the crash is fresher and wins");
  fs::remove(rec / (sid + ".rescued"));
  writeAll(rec / (sid + ".meta"), "original=/x/Song.gridline\nsaved=1\ncopy=" + (cfg / "settings.json").u8string() + "\n");
  writeAll(cfg / "settings.json", "{}");
  crash::discardRecovery(cfg.u8string(), sid);
  check(fs::exists(cfg / "settings.json"), "a copy= line naming another file is never removed");
  writeAll(rec / (sid + ".meta"), "original=/x/Song.gridline\nsaved=1\ncopy=" + live.u8string() + "\n");
  crash::discardRecovery(cfg.u8string(), sid);
  check(!fs::exists(live) && !fs::exists(rec / (sid + ".meta")), "discarding the session's copy removes the live copy too");
}

}  // namespace

int main() {
  // The disk rules are tested with a stand-in probe; everything else must not depend on this
  // machine's free space.
  setFreeSpaceProbeForTests([](const std::string&) { return kPlenty; });
  names();
  projectId();
  pathsIndex();
  copies();
  durability();
  live();
  thinning();
  budgets();
  keeper();
  settingsMigration();
  crashFindsLiveCopy();
  setWriteFaultForTests(0);
  const int rc = finish();
  if (rc == 0) {  // passing output is deleted at once (the disk is tight)
    std::error_code ec;
    fs::remove_all(fs::current_path() / "versions_store_scratch", ec);
  }
  return rc;
}
