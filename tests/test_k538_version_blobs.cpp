// Gridline - K-472 V8: shared blobs. A version's large strings (a hosted plugin's state, FL Studio import data, a named
// checkpoint's snapshot) are kept once per store in blobs/<sha256>: 100 versions of a project with a 5 MB plugin
// state take about 5 MB, not 500. Each blob is in place (synced, read back, hash checked) before the version that
// refers to it, so a write killed at any point never leaves a version pointing at a missing or half blob. A version
// stays openable where it is (the project loader joins it from the store's blobs folder) and a Gridline from before
// V8 refuses it instead of loading wrong data. Clean-up removes the blobs no version uses (never one a write is
// using), the budget counts each blob once, Delete all versions clears them (a recording stays), a damaged blob makes
// its versions damaged (never wrong data), and stores written before V8 work unchanged (fixture written by the V7
// code: tests/fixtures/k538_v7_store).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include "Check.h"
#include "core/Platform.h"
#include "core/Json.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/Sha256.h"
#include "core/VersionBlobs.h"
#include "core/Versions.h"
#if !defined(_WIN32)
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace gl;
namespace fs = std::filesystem;

#ifndef GL_TEST_SOURCE_DIR
#define GL_TEST_SOURCE_DIR "."
#endif

namespace {

std::string randomText(size_t n, uint32_t seed) {  // base64-like, as a plugin state is saved
  static const char kAlpha[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::mt19937 rng(seed);
  std::string s(n, 'A');
  for (char& c : s) c = kAlpha[rng() & 63];
  return s;
}

bool readFile(const fs::path& p, std::string& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return true;
}

void writeFile(const fs::path& p, const std::string& s) {
  fs::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out << s;
}

int64_t folderBytes(const fs::path& d) {
  int64_t n = 0;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec))
    if (it->is_regular_file()) n += static_cast<int64_t>(it->file_size());
  return n;
}

int countFiles(const fs::path& d) {
  int n = 0;
  std::error_code ec;
  for (fs::directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec))
    if (it->is_regular_file()) ++n;
  return n;
}

// A project with one third-party synth holding a `stateBytes` state, and optionally FL import data and a checkpoint.
Song bigSong(size_t stateBytes, uint32_t seed, bool flAndCheckpoint) {
  Song song = makeEmptySong();
  Channel c;
  c.id = song.allocateId();
  c.name = "Big synth";
  c.plugin.type = "clap:com.example.bigstate";
  c.plugin.data = randomText(stateBytes, seed);
  c.mixerTrack = song.masterId();
  song.channels.push_back(c);
  if (flAndCheckpoint) {
    song.flOrigin.blobs["channel0"] = randomText(100 * 1024, seed + 1);
    HistoryCheckpoint cp;
    cp.id = "cp1";
    cp.name = "Verse idea";
    cp.timestampIso = "2026-12-17T05:00:00Z";
    cp.snapshot = std::make_shared<const std::string>(projectToText(song));
    song.historyCheckpoints.push_back(cp);
  }
  return song;
}

versions::WriteRequest req(const std::string& text, const std::string& reason = versions::kTimed) {
  versions::WriteRequest r;
  r.text = text;
  r.reason = reason;
  r.title = "Blobs";
  return r;
}

versions::Limits limits() {
  versions::Limits l;
  l.freeFloorBytes = 0;
  return l;
}

bool allRead(const versions::Store& st, std::string* firstBad = nullptr) {
  for (const versions::Version& v : st.list()) {
    std::string t, e;
    if (!v.good || !st.read(v.id, t, &e)) {
      if (firstBad) *firstBad = v.id + ": " + e;
      return false;
    }
  }
  return true;
}

}  // namespace

int main() {
  const fs::path base = fs::temp_directory_path() / ("k538_version_blobs_" + std::to_string(static_cast<long>(platform::processId())));
  std::error_code ec;
  fs::remove_all(base, ec);

  // ---- 1. split and join ----------------------------------------------------------------------------
  {
    const Song s = bigSong(300 * 1024, 1, true);
    const std::string text = projectToText(s);
    std::string compact;
    std::vector<versions::blobs::Part> parts;
    expect(versions::blobs::split(text, versions::blobs::kMinBytes, compact, parts), "a project with large strings is split");
    // the plugin state, the FL data, the checkpoint snapshot (which holds the state and the FL data again, escaped)
    expect(parts.size() == 3, "its three large strings (state, FL import data, checkpoint snapshot) become blobs");
    std::printf("# split: %zu bytes whole, %zu in the version file\n", text.size(), compact.size());
    expect(compact.size() < 32 * 1024, "the version file keeps the rest (a new project's own text, about 21 KB)");
    expect(versions::blobs::isCompact(compact) && !versions::blobs::isCompact(text), "the split text says so in its format tag");
    expect(versions::blobs::refsIn(compact).size() == 3, "its references are found");
    const fs::path bd = base / "split" / "blobs";
    for (const auto& p : parts) writeFile(bd / p.sha, p.bytes);
    std::string back, err;
    expect(versions::blobs::join(compact, bd.u8string(), back, &err) && back == text, "joined, it is the same text byte for byte");
    Json j;
    expect(jsonParse(compact, j) && j.text("format") == versions::blobs::kTag, "the split text is still JSON, tagged as such");
    // a Gridline from before V8 refuses it (its format tag) instead of loading the references as data
    Song old;
    std::string why;
    expect(!songFromJson(j, old, &why) && why.find("format") != std::string::npos, "the project reader without V8 refuses it (bad format tag)");
    // small projects and texts that already read like a reference are kept whole
    const std::string small = projectToText(makeEmptySong());
    expect(!versions::blobs::split(small, versions::blobs::kMinBytes, compact, parts), "a project without large strings is kept whole");
    Song odd = bigSong(100 * 1024, 2, false);
    odd.info.title = "gl-blob:0000";
    expect(!versions::blobs::split(projectToText(odd), versions::blobs::kMinBytes, compact, parts), "a project holding text like a reference is kept whole");
    // where a string ends, against a plain byte by byte reading: escaped quotes and runs of backslashes anywhere, also
    // where the quick search takes over from the byte by byte one (32 bytes), and texts cut inside a string
    std::mt19937 rng(42);
    int wrong = 0, cut = 0;
    const char* const kPieces[] = {"\\\"", "\\\\", "\\n", "a", "bcd", "{", "[", ",", ":"};
    for (int round = 0; round < 4000; ++round) {
      std::string t = "{\"format\":\"gridline-project\",\"d\":[";
      std::vector<std::string> want;
      for (int i = 0; i < 6; ++i) {
        const size_t len = 28 + rng() % (i % 2 ? 10 : 300);
        std::string lit;
        const bool plain = rng() % 2 == 0;  // long stretches without an escape, or escapes everywhere
        while (lit.size() < len) lit += plain && rng() % 40 != 0 ? "xyz" : kPieces[rng() % 9];
        t += (i ? ",\"" : "\"") + lit + "\"";
        if (std::find(want.begin(), want.end(), lit) == want.end()) want.push_back(lit);
      }
      const std::string whole = t + "]}";
      bool same = versions::blobs::split(whole, 24, compact, parts) && parts.size() == want.size();
      for (size_t i = 0; same && i < want.size(); ++i) same = parts[i].bytes == want[i];
      wrong += !same;
      cut += versions::blobs::split(t.substr(0, t.size() - 1 - rng() % 20), 24, compact, parts);  // inside the last string
    }
    expect(wrong == 0, "every string of 4,000 random texts ends where a plain reading ends it");
    expect(cut == 0, "a text that ends inside a string is kept whole");
  }

  // ---- 2. 100 versions of a project with a 5 MB plugin state ------------------------------------------
  const fs::path storeDir = base / "store";
  versions::Store st(storeDir.u8string());
  Song song = bigSong(5 * 1024 * 1024, 7, false);
  std::string lastText;
  {
    const auto t0 = std::chrono::steady_clock::now();
    bool ok = true;
    for (int i = 0; i < 100; ++i) {
      song.channels[0].gain = 0.5f + 0.001f * static_cast<float>(i);  // an edit between two versions
      lastText = projectToText(song);
      ok = st.write(req(lastText, versions::kManual), 1'800'000'000 + i * 3600, limits()).ok && ok;
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("# 100 versions of a 5 MB state: %.1f MB on the disk, %.1f ms a version\n", static_cast<double>(folderBytes(storeDir)) / 1e6, ms / 100);
    expect(ok, "100 versions were written");
    const std::vector<versions::Version> v = st.list();
    expect(v.size() == 100, "all 100 are kept (pinned by hand)");
    // the 5 MB state once, plus each version's own text (about 21 KB here) and meta
    expect(folderBytes(storeDir) < 10 * 1000 * 1000, "they take about 5 MB (+ 100 small version files), not 500 MB");
    expect(st.bytes() == folderBytes(storeDir), "the store's size counts each blob once");
    expect(countFiles(storeDir / "blobs") == 1, "the state is kept once");
    expect(!v.empty() && v.back().shared() && v.back().blobs.size() == 1 && v.back().whole == static_cast<int64_t>(lastText.size()),
           "the meta knows the whole size and the blob it refers to");
    // as a Gridline from before V8 checks a version (its meta's size and sha256 against the file): intact, so it is
    // offered and its format refused when opened, never renamed .bad
    std::string file;
    expect(!v.empty() && readFile(v.back().path, file) && static_cast<int64_t>(file.size()) == v.back().size && sha256Hex(file.data(), file.size()) == v.back().sha256,
           "the meta's size and sha256 are the file's own, as before V8 (an older Gridline finds it intact)");
    std::string t, e;
    expect(!v.empty() && st.read(v.back().id, t, &e) && t == lastText, "the newest reads back as the exact project text");
    expect(allRead(st), "every version reads back");
  }

  // ---- 3. a version opens where it is, from outside the store -----------------------------------------
  {
    const versions::Version nv = st.list().back();
    Song loaded;
    std::string err;
    expect(loadProject(nv.path, loaded, &err) && loaded.channels.size() == 1 && loaded.channels[0].plugin.data == song.channels[0].plugin.data,
           "File > Open of a version file (the plain project loader) gives the project with its whole state");
    const fs::path away = base / "elsewhere" / "copy.gridline";
    fs::create_directories(away.parent_path());
    fs::copy_file(nv.path, away, fs::copy_options::overwrite_existing, ec);
    Song lost;
    err.clear();
    expect(!loadProject(away.u8string(), lost, &err) && err.find("cannot be read") != std::string::npos,
           "copied away from its store, it is refused with a reason (never opened without its state)");
    std::printf("# %s\n", err.c_str());
  }

  // ---- 4. the budget counts each blob once -------------------------------------------------------------
  {
    std::vector<versions::Version> v(10);
    for (int i = 0; i < 10; ++i) {
      v[i].id = versions::versionId(1'800'000'000 + i * 3600, static_cast<uint64_t>(i + 1), 1);
      v[i].seq = static_cast<uint64_t>(i + 1);
      v[i].time = 1'800'000'000 + i * 3600;
      v[i].reason = versions::kTimed;
      v[i].size = 2000;
      v[i].whole = 5 * versions::kMB + 2000;
      v[i].blobs = {{std::string(64, 'a'), 5 * versions::kMB}};
    }
    expect(versions::toThin(v, 1'800'000'000 + 10 * 3600, 6 * versions::kMB).empty(), "10 versions sharing a 5 MB blob fit a 6 MB budget");
    v[9].blobs = {{std::string(64, 'b'), 5 * versions::kMB}};
    const auto gone = versions::toThin(v, 1'800'000'000 + 10 * 3600, 6 * versions::kMB);
    expect(gone.size() == 7, "with a second 5 MB blob the oldest that share the first go, down to the newest 3");
  }

  // ---- 5. clean-up: thinning and Delete remove the blobs no version uses ----------------------------------
  {
    const fs::path d = base / "gc";
    versions::Store g(d.u8string());
    const std::string a = projectToText(bigSong(200 * 1024, 11, false)), b = projectToText(bigSong(200 * 1024, 12, false));
    const auto r1 = g.write(req(a), 1'800'000'000, limits());
    const auto r2 = g.write(req(b), 1'800'000'300, limits());  // (more than 2 minutes apart: none is thinned)
    const auto r3 = g.write(req(b), 1'800'000'600, limits());
    const auto r4 = g.write(req(b), 1'800'000'900, limits());
    expect(r1.ok && r2.ok && r3.ok && r4.ok && g.list().size() == 4 && countFiles(d / "blobs") == 2, "two states, two blobs");
    // the delete's own clean-up leaves a blob alone for a while (another Gridline may be writing a version for it)
    const bool removed = g.remove(r1.id);
    std::printf("# removed %d, blobs %d\n", removed ? 1 : 0, countFiles(d / "blobs"));
    expect(removed && countFiles(d / "blobs") == 2, "deleted: its blob waits out the grace time");
    expect(g.collectBlobs(0) == 1 && countFiles(d / "blobs") == 1, "then the blob only it used is removed");
    expect(g.remove(r2.id) && g.collectBlobs(0) == 0 && countFiles(d / "blobs") == 1, "a blob other versions still use stays");
    expect(allRead(g), "the rest still read");
    // a blob nothing refers to (a write cut off before its version) is removed once it is old enough
    writeFile(d / "blobs" / std::string(64, 'c'), "orphan");
    expect(g.collectBlobs() == 0 && fs::exists(d / "blobs" / std::string(64, 'c')), "a fresh orphan is left for the grace time");
    fs::last_write_time(d / "blobs" / std::string(64, 'c'), fs::file_time_type::clock::now() - std::chrono::hours(1), ec);
    expect(g.collectBlobs() == 1 && !fs::exists(d / "blobs" / std::string(64, 'c')), "an old orphan is removed");
    // the clean-up never removes a blob a write is using: it runs flat out while 30 versions with new states are kept
    std::atomic<bool> stop{false};
    std::thread gc([&] {
      while (!stop.load()) g.collectBlobs(0);
    });
    bool ok = true;
    for (int i = 0; i < 30; ++i) ok = g.write(req(projectToText(bigSong(100 * 1024, 100 + static_cast<uint32_t>(i), false))), 1'800'001'000 + i * 600, limits()).ok && ok;
    stop = true;
    gc.join();
    std::string bad;
    expect(ok && allRead(g, &bad), "with a clean-up running all the time, every version written still reads (no blob taken from under it)");
    if (!bad.empty()) std::printf("# %s\n", bad.c_str());
    // thinning removes versions, and the blobs only they used go with them
    const int before = countFiles(d / "blobs");
    const int thinned = g.thin(1'800'000'000 + 400 * 86400, limits(), 0);
    g.collectBlobs(0);
    std::printf("# thinned %d versions, blobs %d -> %d\n", thinned, before, countFiles(d / "blobs"));
    expect(thinned > 0 && countFiles(d / "blobs") < before, "thinning removes the blobs only the thinned versions used");
    std::set<std::string> used;
    for (const auto& v : g.list())
      for (const auto& bl : v.blobs) used.insert(bl.sha);
    expect(static_cast<int>(used.size()) == countFiles(d / "blobs") && allRead(g), "every blob left is used, every version left reads");
  }

  // ---- 6. Delete all versions clears the blobs, a recording stays ----------------------------------------
  {
    const fs::path d = base / "all";
    versions::Store g(d.u8string());
    g.write(req(projectToText(bigSong(200 * 1024, 21, false))), 1'800'000'000, limits());
    writeFile(d / "recording" / "sess" / "take.wav", std::string(1000, 'r'));
    expect(countFiles(d / "blobs") == 1, "a blob was kept");
    expect(g.removeAll() && !fs::exists(d / "blobs") && !fs::exists(d / "v") && fs::exists(d / "recording" / "sess" / "take.wav"),
           "Delete all versions removes the versions and blobs, and keeps the recording");
  }

  // ---- 7. a damaged blob: its versions are damaged, never wrong data ---------------------------------------
  {
    const fs::path d = base / "damage";
    versions::Store g(d.u8string());
    const std::string a = projectToText(bigSong(200 * 1024, 31, false)), b = projectToText(bigSong(200 * 1024, 32, false));
    const auto r1 = g.write(req(a), 1'800'000'000, limits());
    const auto r2 = g.write(req(b), 1'800'000'300, limits());
    const auto r3 = g.write(req(b), 1'800'000'600, limits());
    std::string shaB;
    for (const auto& v : g.list())
      if (v.id == r2.id && !v.blobs.empty()) shaB = v.blobs[0].sha;
    std::string bytes;
    readFile(d / "blobs" / shaB, bytes);
    bytes[bytes.size() / 2] ^= 1;  // one bit, same size
    writeFile(d / "blobs" / shaB, bytes);
    std::string t, e, badBlob;
    expect(!g.read(r3.id, t, &e, &badBlob) && e.find("damaged") != std::string::npos && badBlob == shaB, "reading a version whose blob changed fails, naming the blob");
    Song s;
    e.clear();
    expect(!loadProject((d / "v" / (r3.id + ".gridline")).u8string(), s, &e), "File > Open refuses it too");
    expect(g.markBlobDamaged(shaB) == 2, "both versions using that blob are marked damaged");
    int good = 0;
    for (const auto& v : g.list()) good += v.good ? 1 : 0;
    expect(good == 1 && g.read(r1.id, t, &e) && t == a, "the other version is still good and reads");
    // a missing blob is seen when listing
    fs::remove(d / "blobs" / shaB, ec);
    const versions::Version* first = nullptr;
    const auto v = g.list();
    for (const auto& x : v)
      if (x.id == r1.id) first = &x;
    expect(first && first->good, "a version whose blobs are all there lists as good");
  }

  // ---- 8. a write killed at any point never leaves a version pointing at a missing or half blob -----------
#if !defined(_WIN32)
  for (int point = 1; point <= 3; ++point) {
    const fs::path d = base / ("kill" + std::to_string(point));
    versions::Store g(d.u8string());
    const std::string keep = projectToText(bigSong(150 * 1024, 41, false));
    g.write(req(keep), 1'800'000'000, limits());
    const std::string next = projectToText(bigSong(150 * 1024, 42 + static_cast<uint32_t>(point), false));
    const pid_t pid = fork();
    if (pid == 0) {
      versions::setBlobStopForTests(point);
      g.write(req(next), 1'800'000'100, limits());
      std::_Exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    char name[160];
    std::snprintf(name, sizeof name, "killed at point %d: the write ended there", point);
    expect(WIFEXITED(status) && WEXITSTATUS(status) == 77, name);
    g.sweepTemps(0);
    const auto v = g.list();
    std::string bad;
    std::snprintf(name, sizeof name, "killed at point %d: every version listed reads back whole", point);
    expect(allRead(g, &bad), name);
    if (!bad.empty()) std::printf("# %s\n", bad.c_str());
    std::snprintf(name, sizeof name, "killed at point %d: the version written before is untouched", point);
    std::string t;
    expect(!v.empty() && g.read(v.front().id, t) && t == keep, name);
    bool temps = false;
    for (const fs::path& f : {d / "blobs", d / "v"})
      for (fs::directory_iterator it(f, ec), end; !ec && it != end; it.increment(ec)) temps = temps || it->path().filename().u8string().find(".tmp.") != std::string::npos;
    std::snprintf(name, sizeof name, "killed at point %d: no half file is left after the temp sweep", point);
    expect(!temps, name);
    if (point == 3) {  // the version file is in place without its meta: it is offered, joined from its blobs
      expect(v.size() == 2 && g.read(v.back().id, t) && t == next, "killed before the meta: the new version reads whole from its blobs");
      expect(g.collectBlobs(0) == 0 && allRead(g), "and the clean-up keeps the blobs it refers to");
    } else {
      expect(v.size() == 1, point == 1 ? "killed inside a blob: no new version" : "killed before the version file: no new version");
      g.collectBlobs(0);
      expect(countFiles(d / "blobs") == 1 && allRead(g), "the clean-up removes the blob no version uses, the old one stays");
    }
  }
#endif

  // ---- 9. a store written before V8 (by the V7 code) opens and works unchanged -----------------------------
  {
    const fs::path fixture = fs::u8path(GL_TEST_SOURCE_DIR) / "tests" / "fixtures" / "k538_v7_store";
    const fs::path d = base / "v7";
    fs::copy(fixture, d, fs::copy_options::recursive, ec);
    expect(!ec && fs::exists(d / "v"), "the V7 store fixture is there");
    versions::Store g(d.u8string());
    std::vector<versions::Version> v = g.list();
    std::map<std::string, std::string> before;
    for (const auto& x : v) readFile(x.path, before[x.id]);
    expect(v.size() == 3 && std::all_of(v.begin(), v.end(), [](const versions::Version& x) { return x.good && !x.shared() && x.blobs.empty(); }),
           "its 3 versions list as good whole files");
    std::string t;
    bool ok = true;
    for (const auto& x : v) ok = g.read(x.id, t) && t == before[x.id] && ok;
    expect(ok, "each reads back as written");
    Song s;
    std::string e;
    expect(!v.empty() && loadProject(v.back().path, s, &e) && s.channels.size() == 1 && s.channels[0].plugin.data.size() == 80 * 1024,
           "File > Open opens one");
    const auto r = g.write(req(projectToText(s)), 1'797'002'000, limits());  // (20 minutes after the fixture's newest)
    v = g.list();
    expect(r.ok && v.size() == 4 && v.back().shared() && countFiles(d / "blobs") == 1, "a new version in it uses a blob");
    ok = true;
    for (const auto& x : v)
      if (before.count(x.id)) {
        std::string now;
        ok = readFile(x.path, now) && now == before[x.id] && ok;
      }
    expect(ok && allRead(g), "the old versions stay whole files, byte for byte; every version reads");
    expect(g.collectBlobs(0) == 0 && countFiles(d / "blobs") == 1, "the clean-up leaves the new version's blob");
    expect(g.remove(v.front().id) && allRead(g), "an old version is deleted as before");
  }

  fs::remove_all(base, ec);
  return finish();
}
