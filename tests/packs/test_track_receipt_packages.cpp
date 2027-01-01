// Gridline - K-321o acceptance: the Track Receipt survives packaging. A project whose files are
// derived from licensed originals (a version 2 render of two songs, a version 1 stem) gives the same
// receipt, song by song and range by range, after:
//   - Collect (collectFiles into a folder; the originals left behind, then moved away),
//   - a zipped project, unpacked elsewhere and opened from its file,
//   - "Export project data files", opened from its file.
// (test_k44 checks that each sidecar travels and names its sources; this checks what the receipt makes
// of them.) The originals do not travel: the receipt follows the maps' source names, as on another
// computer.
#include <algorithm>
#include <sstream>
#include "../../src/core/Project.h"
#include "../../src/core/ProjectInterop.h"
#include "../../src/core/ReceiptHashes.h"
#include "../../src/core/ReceiptOrigin.h"
#include "../Hermetic.h"
#include "track_receipt_projects.h"

namespace {

using namespace prj;

std::string songsText(const Report& r) {
  std::ostringstream o;
  for (const SongRow& s : r.songs) {
    o << s.key << " " << secondsText(s.seconds) << " s, tier " << s.tier << ":";
    for (const Timeline& t : s.timelines) o << " part " << t.part << " " << rangesText(t.used);
    o << "\n";
  }
  return o.str();
}

const char* kSongB = "Other Artist-Second Made Up Song";
std::string nameB(const std::string& stem) { return std::string(kSongB) + "-" + stem + "--120.00bpm-Am-[Clearance Required].wav"; }

SourceMap mapOf(const std::string& source, std::vector<Seg> segs) {
  SourceMap m;
  m.source = source, m.sourceName = fs::path(source).filename().string(), m.sourceLength = 10.0;
  m.segs = std::move(segs);
  return m;
}

// The project: a render of two songs (2 s of A's master at 1-3 s, 2 s of B's keys backwards from 7 to 5 s)
// and a stem of A's drums (file seconds 4-6), each played once.
Song project(const std::string& dir) {
  const std::string orig = dir + "/originals", work = dir + "/work";
  const std::string a = writeFile(orig, nameA("Master")), b = writeFile(orig, nameB("Keys")), drums = writeFile(orig, nameA("Drums"));
  const std::string mix = writeFile(work, "my bounce.wav", 4.0), stem = writeFile(work, "drum stem.wav", 2.0);
  OriginV2 o;
  o.version = 2, o.length = 4, o.v1.kind = "render";
  o.maps = {mapOf(a, {{0, 2, 1, 3}}), mapOf(b, {{2, 4, 7, 5}})};
  expect(writeOriginV2(mix, o), "setup: a version 2 render note");
  Origin s1;
  s1.source = drums, s1.start = 4, s1.end = 6, s1.kind = "stem";
  expect(writeOrigin(stem, s1), "setup: a version 1 stem note");
  Song s = base();
  addClip(s, audioChannel(s, mix, "bounce"), 0.0, 4.0, 0.0);
  addClip(s, audioChannel(s, stem, "stem"), 0.0, 2.0, 8.0);
  return s;
}

void testPackages(const std::string& root) {
  const std::string dir = root + "/src";
  Song s = project(dir);
  const Report before = run(s);
  const std::string want = songsText(before);
  std::printf("# before:\n%s", want.c_str());
  expect(before.songs.size() == 2 && within(secondsOf(before, kSongA), 4.0, 0.05) && within(secondsOf(before, kSongB), 2.0, 0.05),
         "before: song A 4 s (2 render + 2 stem), song B 2 s");

  // A zipped project and the data files: written from the project as it is.
  const std::string zip = root + "/song.gridline.zip";
  CollectReport zr = exportZippedProject(s, zip, "song");
  expect(zr.error.empty(), "zip: written");
  const std::string data = root + "/data";
  CollectReport dr = exportProjectDataFiles(s, data, "song");
  expect(dr.error.empty(), "data files: written");
  // Collect: the files into a folder of their own (changes the song's references).
  Song collected = s;
  CollectReport cr = collectFiles(collected, root + "/collected");
  expect(cr.error.empty() && cr.copied == 2, "collect: both files copied");

  // Elsewhere: the source folder is gone (originals and the working files with their sidecars).
  fs::rename(dir, root + "/gone");

  {
    const std::string got = songsText(run(collected));
    if (got != want) std::printf("# collect:\n%s", got.c_str());
    expect(got == want, "collect: the same receipt (songs, seconds, tiers, ranges)");
  }
  {
    std::string file, err;
    Song opened;
    const bool ok = unpackZippedProject(zip, root + "/unzipped", file, &err) && loadProject(file, opened, &err);
    expect(ok, ("zip: unpacked and opened (" + err + ")").c_str());
    const std::string got = ok ? songsText(run(opened)) : std::string();
    if (got != want) std::printf("# zip:\n%s", got.c_str());
    expect(ok && got == want, "zip: the same receipt after unpacking it elsewhere");
  }
  {
    Song opened;
    std::string err;
    std::string file;
    for (const auto& e : fs::directory_iterator(data))
      if (e.path().extension() == ".gridline") file = e.path().string();
    const bool ok = !file.empty() && loadProject(file, opened, &err);
    expect(ok, ("data files: opened (" + err + ")").c_str());
    const std::string got = ok ? songsText(run(opened)) : std::string();
    if (got != want) std::printf("# data files:\n%s", got.c_str());
    expect(ok && got == want, "data files: the same receipt");
  }
}

// What the user typed for a file counted on its own ("Song..." on the files page), and a song counted with
// it: the keys hold the file's path. They follow the file into the package, and the package's project
// holds no folder of this computer in its receipt.
void testOwnSong(const std::string& root) {
  const std::string dir = root + "/own src";
  const std::string loop = writeFile(dir, "loop.wav", 2.0), gone = dir + "/not here.wav";
  const std::string a = writeFile(dir, nameA("Master"));
  Song s = base();
  addClip(s, audioChannel(s, loop, "loop"), 0.0, 2.0, 0.0);
  addClip(s, audioChannel(s, a, "a"), 1.0, 3.0, 6.0);
  Saved sv;
  sv.files[loop].ticked = 1, sv.files[loop].song = ownSongKey(loop);
  sv.files[gone].song = ownSongKey(gone);  // (a file that has left the project)
  sv.songs[ownSongKey(loop)].fee = "250";
  sv.merges[kSongA] = ownSongKey(loop);
  s.trackReceipt = savedToJson(sv);
  const Report before = run(s, sv);
  std::printf("# own song, before:\n%s", songsText(before).c_str());
  expect(before.songs.size() == 1 && before.songs[0].fields.fee == "250" && within(before.songs[0].seconds, 3.0, 0.05),
         "own song, before: the loop and song A counted with it (0-2 and 1-3 s of one timeline), 3 s, fee 250");

  const std::string zip = root + "/own.gridline.zip";
  expect(exportZippedProject(s, zip, "own").error.empty(), "own song: zip written");
  std::string file, err;
  Song opened;
  expect(unpackZippedProject(zip, root + "/own unzipped", file, &err) && loadProject(file, opened, &err), "own song: zip opened");
  HashCache cache("");  // (as Calculate: the package's fields go by the file's hash)
  PassOptions po;
  po.sampleRate = kRate, po.hashes = &cache;
  const Report after = build(measure(opened, po), savedFromJson(opened.trackReceipt), "own");
  std::printf("# own song, zip:\n%s", songsText(after).c_str());
  expect(after.songs.size() == 1 && after.songs[0].fields.fee == "250" && within(after.songs[0].seconds, 3.0, 0.05),
         "own song, zip: the same song, seconds and fee");
  const bool leak = opened.trackReceipt.find(dir) != std::string::npos;
  if (leak) std::printf("# the packaged receipt: %s\n", opened.trackReceipt.c_str());
  expect(!leak, "own song, zip: the packaged receipt holds no folder of this computer");
}

// Two copies of one file at two paths, each a song of its own with its own fee and parts: in the package they
// are two files again, and each keeps what was typed for it.
void testTwoCopies(const std::string& root) {
  const std::string dir = root + "/copies";
  const std::string a = writeFile(dir + "/one", "loop.wav", 4.0), b = writeFile(dir + "/two", "loop.wav", 4.0);
  Song s = base();
  addClip(s, audioChannel(s, a, "a"), 0.0, 2.0, 0.0);
  addClip(s, audioChannel(s, b, "b"), 0.0, 3.0, 6.0);
  Saved sv;
  for (const std::string& f : {a, b}) {
    sv.files[f].ticked = 1, sv.files[f].song = ownSongKey(f);
    sv.songs[ownSongKey(f)].fee = f == a ? "100" : "250";
  }
  s.trackReceipt = savedToJson(sv);
  const auto text = [](const Report& r) {
    std::vector<std::string> v;
    for (const SongRow& g : r.songs) v.push_back(secondsText(g.seconds) + " s fee " + g.fields.fee);
    std::sort(v.begin(), v.end());
    std::string o;
    for (const std::string& x : v) o += x + "; ";
    return o;
  };
  const std::string want = text(run(s, sv));
  expect(want == "2.0 s fee 100; 3.0 s fee 250; ", ("two copies, before: two songs (" + want + ")").c_str());
  std::string file, err;
  Song opened;
  expect(exportZippedProject(s, root + "/copies.gridline.zip", "copies").error.empty() &&
             unpackZippedProject(root + "/copies.gridline.zip", root + "/copies unzipped", file, &err) && loadProject(file, opened, &err),
         "two copies: zip written and opened");
  HashCache cache("");
  PassOptions po;
  po.sampleRate = kRate, po.hashes = &cache;
  const std::string got = text(build(measure(opened, po), savedFromJson(opened.trackReceipt), "copies"));
  expect(got == want, ("two copies, zip: each keeps its song, seconds and fee (" + got + ")").c_str());
  expect(opened.trackReceipt.find(root) == std::string::npos, "two copies, zip: no folder of this computer");
}

}  // namespace

int main() {
  const std::string root = fs::path(gl::test::hermeticTestEnv("k321o_packages")).lexically_normal().string();
  testPackages(root);
  testOwnSong(root);
  testTwoCopies(root);
  return finish();
}
