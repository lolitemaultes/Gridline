// Gridline - K-321m (0.8.0): what the receipt window needs to draw a song's timelines over the
// original's waveform and to go to a use from it.
//  - each part of a timeline names the clips / channels its uses come from (RangeFrom::owners);
//  - each timeline names the file whose waveform is drawn under it (its longest original on the
//    computer; none for a missing one);
//  - the exports do not change with them.
#include <cmath>
#include <filesystem>
#include <string>
#include "../../src/core/TrackReceipt.h"
#include "track_receipt_projects.h"

using namespace gl;
using namespace gl::receipt;

namespace {

using namespace prj;
const std::string kSongKey = "Test Artist-Made Up Song";

bool has(const std::vector<ObjectId>& v, ObjectId id) { return std::find(v.begin(), v.end(), id) != v.end(); }

void testOwners(const std::string& dir) {
  Song s = base();
  const std::string m = writeFile(dir, nameA("Master"), 20.0), d = writeFile(dir, nameA("Drums"), 12.0);
  const ObjectId cm = audioChannel(s, m, "Master"), cd = audioChannel(s, d, "Drums");
  const ObjectId k1 = addClip(s, cm, 1.0, 3.0, 0.0, 0);   // 1..3 s of the original
  const ObjectId k2 = addClip(s, cd, 8.0, 10.0, 4.0, 1);  // 8..10 s
  const ObjectId k3 = addClip(s, cm, 2.0, 4.0, 8.0, 2);   // 2..4 s: joins 1..3 into 1..4
  const Report r = run(s);
  const SongRow* sr = songOf(r, kSongKey);
  expect(sr && sr->timelines.size() == 1 && sr->timelines[0].parts.size() == 2, "owners: two parts on the song's timeline");
  if (!sr || sr->timelines.empty() || sr->timelines[0].parts.size() != 2) return;
  const Timeline& t = sr->timelines[0];
  const RangeFrom &a = t.parts[0], &b = t.parts[1];
  expect(has(a.owners, k1) && has(a.owners, k3) && !has(a.owners, k2), "owners: the joined part names both clips it comes from");
  expect(b.owners.size() == 1 && b.owners[0] == k2, "owners: the other part names its own clip");
  expect(t.wave == m, "waveform: the longest original on the timeline");
}

void testMissing(const std::string& dir) {
  Song s = base();
  const std::string m = writeFile(dir, nameA("Master"), 20.0);
  const ObjectId cm = audioChannel(s, m, "Master");
  addClip(s, cm, 1.0, 3.0, 0.0, 0);
  PassOptions o;
  o.sampleRate = kRate;
  Measurement me = measure(s, o);
  for (FileIn& f : me.files) f.exists = false;  // (as on a computer without the file)
  const Report r = build(me, {}, "t");
  const SongRow* sr = songOf(r, kSongKey);
  expect(sr && !sr->timelines.empty() && sr->timelines[0].wave.empty(), "waveform: none for a file not on this computer");
}

void testUnchanged(const std::string& dir) {
  Song s = base();
  const std::string m = writeFile(dir, nameA("Master"), 20.0);
  const ObjectId cm = audioChannel(s, m, "Master");
  for (int i = 0; i < 3; ++i) addClip(s, cm, 1.0 + i, 2.0 + i, 2.0 * i, 0);
  const Report now = run(s);
  Report before = now;
  for (SongRow& sr : before.songs)
    for (Timeline& t : sr.timelines) {
      t.wave.clear();
      for (RangeFrom& rf : t.parts) rf.owners.clear();
    }
  expect(spreadsheetXml(now) == spreadsheetXml(before) && receiptCsv(now) == receiptCsv(before) && resultsPdf(now) == resultsPdf(before),
         "unchanged: the exports byte for byte");
}

}  // namespace

int main() {
  const std::string dir = (std::filesystem::temp_directory_path() / "gridline_test_track_receipt_jump").string();
  std::filesystem::remove_all(dir);
  testOwners(dir + "/o");
  testMissing(dir + "/m");
  testUnchanged(dir + "/u");
  std::filesystem::remove_all(dir);
  return finish();
}
