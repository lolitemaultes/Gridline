// Gridline - K-321o acceptance (plan 4.16): platform paths in the Track Receipt.
//   - The same Tracklib name spelt in NFC (a Linux / Windows download) and NFD (a name a Mac
//     filesystem gave back) is one song.
//   - A sidecar written on Windows names its source with backslashes ("Samples\orig.wav", relative,
//     as a package does): it resolves on this computer.
//   - A project file deep in folders (a path over 300 characters) is measured and does not throw.
#include <cstdio>
#include <fstream>
#include "../../src/core/Json.h"
#include "../../src/core/ReceiptOrigin.h"
#include "track_receipt_projects.h"

namespace {

using namespace prj;

// "Café Nights" by "Zoë": NFC (one code point each) and NFD (letter + combining mark).
const std::string kNfcArtist = "Zo\xC3\xAB", kNfdArtist = "Zoe\xCC\x88";
const std::string kNfcTitle = "Caf\xC3\xA9 Nights", kNfdTitle = "Cafe\xCC\x81 Nights";
std::string tracklib(const std::string& artist, const std::string& title, const std::string& stem) {
  return artist + "-" + title + "-" + stem + "--120.00bpm-Am-[Clearance Required].wav";
}

void testNfdNfc(const std::string& dir) {
  const std::string nfc = writeFile(dir + "/nfc", tracklib(kNfcArtist, kNfcTitle, "Drums"));
  const std::string nfd = writeFile(dir + "/nfd", tracklib(kNfdArtist, kNfdTitle, "Bass"));
  expect(parseName(nfc).tracklib && parseName(nfd).tracklib, "NFC and NFD: both read as Tracklib names");
  Song s = base();
  addClip(s, audioChannel(s, nfc, "drums"), 1.0, 3.0, 0.0);
  addClip(s, audioChannel(s, nfd, "bass"), 4.0, 5.0, 4.0);
  const Report r = run(s);
  for (const SongRow& row : r.songs) std::printf("# song \"%s\" %s s\n", row.key.c_str(), secondsText(row.seconds).c_str());
  expect(r.songs.size() == 1, "NFC and NFD spellings of one song name group as one song");
  expect(r.songs.size() == 1 && within(r.songs[0].seconds, 3.0, 0.05), "and its seconds add up (2 s of drums + 1 s of bass)");
  // A project saved where the names were NFD keeps its typed fields under the NFD key: still found.
  Saved sv;
  sv.songs[kNfdArtist + "-" + kNfdTitle].category = "C";
  sv.songs[kNfdArtist + "-" + kNfdTitle].fee = "300";
  const Report r2 = run(s, sv);
  expect(r2.songs.size() == 1 && r2.songs[0].fields.category == "C" && r2.songs[0].fields.fee == "300",
         "fields typed under the NFD spelling of the song are still found");
}

void testWindowsSidecar(const std::string& dir) {
  const std::string pkg = dir + "/package";
  const std::string orig = writeFile(pkg + "/Samples", nameA("Master"));
  const std::string slice = writeFile(pkg, "slice.wav", 2.0);
  // A sidecar as Gridline on Windows writes it in a package: version 2, the source relative, with backslashes.
  OriginV2 o;
  o.version = 2, o.length = 2, o.v1.kind = "slice";
  SourceMap m;
  m.source = orig, m.sourceName = fs::path(orig).filename().string(), m.sourceLength = 10;
  m.segs = {{0, 2, 3, 5}};
  o.maps = {m};
  Json j = originToJson(o);
  bool rewrote = false;
  if (Json* maps = j.object.count("maps") ? &j.object["maps"] : nullptr)
    for (Json& mj : maps->array)
      if (mj.object.count("source")) mj.object["source"] = Json::makeString("Samples\\" + fs::path(orig).filename().string()), rewrote = true;
  if (j.object.count("source")) j.object["source"] = Json::makeString("Samples\\" + fs::path(orig).filename().string());
  {
    std::ofstream f(fs::path(slice + ".origin.json"), std::ios::binary);
    f << jsonStringify(j, 2) << "\n";
  }
  expect(rewrote, "(the sidecar names its source with backslashes)");
  OriginV2 back;
  const bool read = readOriginV2(slice, back);
  const bool resolves = read && back.maps.size() == 1 && fs::exists(fs::path(back.maps[0].source)) &&
                        fs::equivalent(fs::path(back.maps[0].source), fs::path(orig));
  if (!resolves && read && !back.maps.empty()) std::printf("# the source reads as \"%s\"\n", back.maps[0].source.c_str());
  expect(resolves, "a Windows-style relative source in a sidecar resolves to the file beside it");
  Song s = base();
  addClip(s, audioChannel(s, slice, "slice"), 0.0, 2.0, 0.0);
  const Report r = run(s);
  const SongRow* row = songOf(r, kSongA);
  expect(row && within(row->seconds, 2.0, 0.05) && !row->timelines.empty() && rangesText(row->timelines[0].used) == "0:03.0-0:05.0",
         "the receipt follows it: 2 s of the original, 0:03.0-0:05.0");
}

void testLongPath(const std::string& dir) {
  std::string deep = dir + "/long";
  while (deep.size() < 300) deep += "/a folder with a rather long name for this test";
  std::string file;
  bool threw = false;
  Report r;
  try {
    file = writeFile(deep, nameA("Master"));
    Song s = base();
    addClip(s, audioChannel(s, file, "deep"), 1.0, 3.0, 0.0);
    r = run(s);
  } catch (const std::exception& e) {
    threw = true;
    std::printf("# threw: %s\n", e.what());
  }
  expect(!threw && file.size() > 300, "a file at a path of over 300 characters: no exception");
  expect(within(secondsOf(r, kSongA), 2.0, 0.05), "and it is measured (2 s of the original)");
}

}  // namespace

int main() {
  const fs::path dir = fs::temp_directory_path() / "gridline_k321o_paths";
  fs::remove_all(dir);
  testNfdNfc(dir.string());
  testWindowsSidecar(dir.string());
  testLongPath(dir.string());
  fs::remove_all(dir);
  return finish();
}
