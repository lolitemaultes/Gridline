// Gridline - K-321o acceptance (plan 4.13): what the Track Receipt keeps in the project names files,
// never where they are on this computer. After Calculate (the project's table: names and origins), a
// match proposed and used (K-321i) and a kept version (K-321j), the saved receipt holds no text of the
// folders the files are in: a shared project or a collab peer learns file names and hashes only.
// (The network side of 4.13 is k321_fingerprint_offline: the fingerprint code calls nothing that
// reaches the network.)
#include <cstdio>
#include "../../src/core/ReceiptHashes.h"
#include "../../src/core/ReceiptMatch.h"
#include "../../src/core/ReceiptOrigin.h"
#include "../../src/core/ReceiptSnapshot.h"
#include "../../src/core/Update.h"
#include "track_receipt_projects.h"

namespace {

using namespace prj;

SourceMap mapOf(const std::string& source, std::vector<Seg> segs) {
  SourceMap m;
  m.source = source, m.sourceName = fs::path(source).filename().string(), m.sourceLength = 10.0;
  m.segs = std::move(segs);
  return m;
}

// The folders of `folders` the text holds.
std::vector<std::string> leaks(const std::string& saved, const std::vector<std::string>& folders) {
  std::vector<std::string> out;
  for (const std::string& f : folders)
    if (saved.find(f) != std::string::npos) out.push_back(f);
  return out;
}

void testSavedHasNoPaths(const std::string& dir) {
  const std::string mine = dir + "/my private folder", lib = dir + "/licensed library", other = dir + "/elsewhere";
  const std::string master = writeFile(lib, nameA("Master"));
  const std::string outside = writeFile(other, nameA("Drums"));  // a source the project does not use
  const std::string mix = writeFile(mine, "bounce.wav", 4.0), loop = writeFile(mine, "loop.wav", 2.0);
  OriginV2 o;
  o.version = 2, o.length = 4, o.v1.kind = "render";
  o.maps = {mapOf(master, {{0, 2, 1, 3}}), mapOf(outside, {{2, 4, 4, 6}})};
  expect(writeOriginV2(mix, o), "setup: a render of a used and an unused original");
  Song s = base();
  addClip(s, audioChannel(s, mix, "bounce"), 0.0, 4.0, 0.0);
  addClip(s, audioChannel(s, loop, "loop"), 0.0, 2.0, 6.0);
  addClip(s, audioChannel(s, master, "master"), 8.0, 9.0, 10.0);

  // Calculate: the table learns names and origins.
  HashCache cache("");
  PassOptions po;
  po.sampleRate = kRate, po.hashes = &cache;
  Measurement m = measure(s, po);
  Saved sv;
  rememberOrigins(sv, m);
  // A match the listening found, as its worker hands it over: the licensed file as the index has it.
  MatchRec mr;
  mr.licensed = update::sha256File(master), mr.name = master;  // (a caller passing the whole path)
  mr.a = 6, mr.b = 8, mr.qa = 0, mr.qb = 2, mr.score = 0.9, mr.date = "2026-12-12T10:00:00";
  const std::string loopHash = update::sha256File(loop);
  proposeMatch(sv, loopHash, mr);
  useMatch(sv, loopHash);
  // A kept version.
  const Report r = build(m, sv, "private");
  keepSnapshot(sv, snapshotOf(r, "2026-12-12T11:00:00"));
  const std::string saved = savedToJson(sv);

  const std::vector<std::string> folders = {mine, lib, other, dir};
  const auto found = leaks(saved, folders);
  for (const std::string& f : found) std::printf("# the saved receipt holds the folder \"%s\"\n", f.c_str());
  expect(!sv.names.empty() && !sv.origins.empty() && sv.matches.size() == 1 && sv.snapshots.size() == 1,
         "(the saved receipt holds names, origins, a match and a version)");
  MatchRec back;
  expect(matchOf(sv, loopHash, back) && back.name == fs::path(master).filename().string(),
         "a match keeps the licensed file's name only, whatever the caller passed");
  expect(found.empty(), "the saved receipt holds no folder of this computer (names, origins, matches, versions)");
  // And the receipt still reads the match and the render as before.
  const Report again = build(measure(s, po), sv, "private");
  expect(within(secondsOf(again, kSongA), 2.0 + 2.0 + 2.0 + 1.0, 0.05), "and it still counts song A: render 2 + 2 s, the matched loop 2 s, itself 1 s");
}

// A file the user counts on its own has a song key made of its path ("file:<path>"). A version (kept in
// the project, saved as JSON, handed to an assistant) names it by the file's hash instead, so it holds no
// folder, tells two such files of one name apart, and is the same song when the project's files move.
Snapshot ownVersion(const std::string& folder, std::string* saved = nullptr) {
  const std::string a = writeFile(folder + "/one", "loop.wav", 2.0), b = writeFile(folder + "/two", "loop.wav", 3.0);
  Song s = base();
  addClip(s, audioChannel(s, a, "a"), 0.0, 2.0, 0.0);
  addClip(s, audioChannel(s, b, "b"), 0.0, 3.0, 6.0);
  Saved sv;
  for (const std::string& f : {a, b}) sv.files[f].ticked = 1, sv.files[f].song = ownSongKey(f);
  HashCache cache("");
  PassOptions po;
  po.sampleRate = kRate, po.hashes = &cache;
  const Snapshot v = snapshotOf(build(measure(s, po), sv, "own"), "2026-12-12T11:00:00", "0.8.0");
  if (saved) {
    Saved kept;
    keepSnapshot(kept, v);
    *saved = savedToJson(kept);
  }
  return v;
}

void testOwnSongVersion(const std::string& dir) {
  std::string saved;
  const Snapshot here = ownVersion(dir + "/here", &saved), there = ownVersion(dir + "/there");
  expect(here.songs.size() == 2 && here.songs[0].key != here.songs[1].key, "two files of one name counted on their own are two songs of a version");
  const auto found = leaks(saved + toJson(here, true), {dir});
  expect(found.empty(), "a version with files counted on their own holds no folder of this computer");
  expect(diff(here, there).empty(), "the same project in another folder has no changes against that version");
  // A version made before this (0.8.0 development builds): read without its folders, and still the same songs.
  std::string old = toJson(here);
  Snapshot was;
  for (const SnapFile& f : here.files) {
    const std::string path = "file:" + dir + "/here/" + (f.sha256 == here.files[0].sha256 ? "one" : "two") + "/loop.wav", now = f.song;
    for (size_t at = 0; !now.empty() && (at = old.find("\"" + now + "\"", at)) != std::string::npos; at += path.size()) old.replace(at + 1, now.size(), path);
  }
  expect(old.find(dir) != std::string::npos && fromJson(old, was) && leaks(toJson(was), {dir}).empty() && diff(was, here).empty(),
         "a version that still holds paths is read without them, with no changes against the same figures");
}

// A sidecar (written by any program) whose source name is a whole path: the project's table keeps the file name.
void testSidecarNamePath(const std::string& dir) {
  const std::string master = dir + "/lib/" + nameA("Master"), mix = writeFile(dir + "/work", "side.wav", 2.0);
  OriginV2 o;
  o.version = 2, o.length = 2, o.v1.kind = "render";
  o.maps = {mapOf(master, {{0, 2, 1, 3}})};
  o.maps[0].sourceName = master;
  expect(writeOriginV2(mix, o), "setup: a render note naming its source by path");
  Song s = base();
  addClip(s, audioChannel(s, mix, "side"), 0.0, 2.0, 0.0);
  HashCache cache("");
  PassOptions po;
  po.sampleRate = kRate, po.hashes = &cache;
  Saved sv;
  rememberOrigins(sv, measure(s, po));
  expect(sv.origins.size() == 1 && leaks(savedToJson(sv), {dir}).empty(), "a source name that is a path is kept as the file's name");
}

}  // namespace

int main() {
  const fs::path dir = fs::temp_directory_path() / "gridline_k321o_privacy";
  fs::remove_all(dir);
  testSavedHasNoPaths(dir.string());
  testOwnSongVersion(dir.string() + "/own");
  testSidecarNamePath(dir.string() + "/sidecar");
  fs::remove_all(dir);
  return finish();
}
