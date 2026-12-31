// Gridline - K-321g (0.8.0): "Used from the original" (the licence figure, unchanged) beside "Plays
// in your song", and how each use is transformed.
//  - a 2 s loop played 32 times: 2.0 s used, 64.0 s played;
//  - two files of one song sounding at once: the overlap;
//  - half speed (a stretch), pitch with speed (resample), pitch without (stretch), reversed;
//  - chops and the average read; effects on the way (mixer route, by category);
//  - the score table (fixed, visible), levels;
//  - fast == reference: play time and reversed share are what the timed reads add up to;
//  - old projects: the exports are byte for byte what they were without the new figures.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include "../../src/core/ReceiptDetail.h"
#include "../../src/core/TrackReceipt.h"
#include "track_receipt_projects.h"

using namespace gl;
using namespace gl::receipt;

namespace {

using namespace prj;

bool near(double v, double want, double tol) { return std::fabs(v - want) <= tol; }
const std::string kSongKey = "Test Artist-Made Up Song";

const Use* useOf(const Measurement& m, const std::string& file) {
  for (const Use& u : m.uses)
    if (u.file == file && u.measured) return &u;
  return nullptr;
}
Measurement measured(const Song& s) {
  PassOptions o;
  o.sampleRate = kRate;
  return measure(s, o);
}
bool hasReason(const Use::Detail& d, const char* w) {
  for (const std::string& r : d.reasons)
    if (r.find(w) != std::string::npos) return true;
  return false;
}

void testLoop(const std::string& dir) {
  Song s = base();
  const std::string f = writeFile(dir, nameA("Master"), 10.0);
  const ObjectId c = audioChannel(s, f, "Loop");
  for (int i = 0; i < 32; ++i) addClip(s, c, 1.0, 3.0, 2.0 * i, 0);  // 2 s of the file, 32 bars of 2 s
  const Measurement m = measured(s);
  const Report r = build(m, {}, "t");
  const SongRow* sr = songOf(r, kSongKey);
  expect(sr && near(sr->seconds, 2.0, 0.051), "loop: used from the original 2.0 s");
  expect(sr && near(sr->playSeconds, 64.0, 0.1), "loop: plays in your song 64.0 s");
  expect(sr && !sr->playPartial && near(sr->overlap, 0, 1e-9), "loop: one file, no overlap, all measured");
  const Use* u = useOf(m, f);
  expect(u && u->plays == 32 && near(u->detail.avgRead, 2.0, 0.05), "loop: 32 plays, reads of 2 s");
  expect(u && u->detail.chops == 0 && near(u->detail.speedMin, 1.0, 0.01) && near(u->detail.speedMax, 1.0, 0.01), "loop: at its own speed, no chops");
  expect(u && u->detail.recognisable == 100 && u->detail.reasons.empty() && std::string(level(u->detail.recognisable)) == "high",
         "loop: untouched is fully recognisable");
  // fast == reference: the play time and the timed reads agree.
  double ref = 0;
  if (u)
    for (const Use::Timed& t : u->timed) ref += t.b - t.a;
  expect(u && near(u->playSeconds, ref, 0.03) && near(ref, 64.0, 0.1), "loop: play time == the timed reads added up");
}

void testOverlap(const std::string& dir) {
  Song s = base();
  const std::string a = writeFile(dir, nameA("Master"), 10.0), b = writeFile(dir, nameA("Drums"), 10.0);
  const ObjectId ca = audioChannel(s, a, "Master"), cb = audioChannel(s, b, "Drums");
  addClip(s, ca, 0.0, 6.0, 0.0, 0);  // 0..6 s
  addClip(s, cb, 0.0, 4.0, 4.0, 1);  // 4..8 s: 2 s together
  const Report r = build(measured(s), {}, "t");
  const SongRow* sr = songOf(r, kSongKey);
  expect(sr && near(sr->playSeconds, 10.0, 0.1), "overlap: plays add up over the files (6 + 4 s)");
  expect(sr && near(sr->overlap, 2.0, 0.05), "overlap: 2 s where both files sound");
}

void testSpeedPitch(const std::string& dir) {
  Song s = base();
  const std::string f = writeFile(dir, nameA("Master"), 10.0), g = writeFile(dir, nameA("Drums"), 10.0),
                    h = writeFile(dir, nameA("Bass"), 10.0), k = writeFile(dir, nameA("Keys"), 10.0);
  // Half speed by a stretch that keeps the pitch (the channel's time mode): 2 s of the file over 4 s.
  const ObjectId cf = audioChannel(s, f, "Slow");
  chan(s, cf).plugin.params[static_cast<size_t>(pp::SmpStretchMode)] = 1.0f;
  const ObjectId slow = addClip(s, cf, 0.0, 2.0, 0.0, 0);
  s.clip(slow)->stretch = 2.0;
  s.clip(slow)->length *= 2;
  // An octave down by resampling (pitch and speed together).
  const ObjectId cg = audioChannel(s, g, "Down");
  const ObjectId down = addClip(s, cg, 0.0, 2.0, 0.0, 1);
  s.clip(down)->pitch = -1200.0f;
  s.clip(down)->speedPitch = -1200.0f;
  s.clip(down)->length *= 2;
  // A fifth up, time kept (stretch).
  const ObjectId ch = audioChannel(s, h, "Up");
  const ObjectId up = addClip(s, ch, 0.0, 2.0, 0.0, 2);
  s.clip(up)->pitch = 700.0f;
  // Reversed.
  const ObjectId ck = audioChannel(s, k, "Back");
  const ObjectId back = addClip(s, ck, 0.0, 2.0, 0.0, 3);
  s.clip(back)->reverse = true;
  const Measurement m = measured(s);
  const Use *uf = useOf(m, f), *ug = useOf(m, g), *uh = useOf(m, h), *uk = useOf(m, k);
  expect(uf && near(uf->detail.speedMax, 0.5, 0.02) && near(uf->playSeconds, 4.0, 0.05), "speed: a half-speed stretch reads 0.5 s a second for 4 s");
  expect(uf && hasReason(uf->detail, "slower") && uf->detail.recognisable == 85, "speed: half speed, pitch kept, takes 15 off");
  expect(ug && near(ug->detail.speedMax, 0.5, 0.02) && ug->detail.pitched > 0 && near(ug->detail.semisMin, -12.0, 0.1),
         "pitch: resampled an octave down plays at half speed, -12 st");
  expect(ug && ug->detail.recognisable == 60 && std::string(level(ug->detail.recognisable)) == "medium", "pitch: an octave and half speed: 100 - 25 - 15");
  expect(uh && uh->detail.pitched > 0 && near(uh->detail.semisMax, 7.0, 0.1) && near(uh->detail.speedMax, 1.0, 0.02),
         "pitch: a fifth up by a stretch keeps its speed");
  expect(uh && uh->detail.recognisable == 75 && hasReason(uh->detail, "7 semitones"), "pitch: 7 st takes 25 off");
  expect(uk && near(uk->detail.reversed, 1.0, 1e-6) && uk->detail.recognisable == 80, "reversed: all of it backwards, 20 off");
}

void testChopsAndEffects(const std::string& dir) {
  Song s = base();
  const std::string f = writeFile(dir, nameA("Master"), 10.0);
  const ObjectId c = audioChannel(s, f, "Chops");
  for (int i = 0; i < 16; ++i) addClip(s, c, 0.2 * i, 0.2 * i + 0.2, 0.25 * i, 0);  // 16 reads of 0.2 s
  MixerTrack t;
  t.id = s.allocateId();
  t.name = "Grit";
  t.slots[0].plugin = defaultPluginState("gl.dist");
  t.slots[1].plugin = defaultPluginState("gl.filter");
  t.slots[2].plugin = defaultPluginState("gl.reverb");
  t.slots[3].plugin = defaultPluginState("gl.filter");
  t.slots[3].enabled = false;  // (off: not on the way)
  s.mixer.push_back(t);
  chan(s, c).mixerTrack = t.id;
  const Measurement m = measured(s);
  const Use* u = useOf(m, f);
  expect(effectCategory("gl.dist") == "distortion" && effectCategory("gl.filter") == "filter" && effectCategory("gl.reverb") == "reverb" &&
             effectCategory("gl.minisieve") == "filter" && effectCategory("vst3:0000").empty(),
         "effects: categories of built-ins; an installed plugin has none");
  expect(u && u->detail.effects.size() == 3, "effects: the enabled slots on the route, each once");
  expect(u && near(u->detail.avgRead, 0.2, 0.02), "chops: reads of 0.2 s on average");
  expect(u && hasReason(u->detail, "0.25 s") && hasReason(u->detail, "distortion, filter or pitch") && !u->detail.reasonPoints.empty() && u->detail.reasonPoints.back() == 20, "chops: short reads and two effects are reasons");
  expect(u && u->detail.recognisable == 100 - 20 - 20, "chops: 100 - 20 (reads) - 20 (two effects)");
}

void testTable() {
  Use::Detail d;
  score(d, 0);
  expect(d.recognisable == -1 && std::string(level(-1)).empty(), "table: nothing played is not scored");
  d = {};
  d.pitched = 1, d.semisMin = d.semisMax = -3;
  score(d, 1);
  expect(d.recognisable == 85, "table: 3 st takes 15");
  d = {};
  d.speedMin = 1.0, d.speedMax = 1.3;
  d.avgRead = 0.5;
  score(d, 1);
  expect(d.recognisable == 75 && d.reasons.size() == 2, "table: fast and reads under 1 s take 15 and 10, two reasons");
  d = {};
  d.effects = {"distortion", "filter", "pitch", "distortion", "reverb"};
  d.reversed = 0.6;
  d.pitched = 1, d.semisMin = 12, d.semisMax = 12;
  d.avgRead = 0.1;
  score(d, 1);
  expect(d.recognisable == 100 - 25 - 20 - 20 - 30 && std::string(level(d.recognisable)) == "low", "table: effects 30 at most; low under 40");
  expect(deductionTable().size() == 7, "table: seven rows, shown as they are");
  // Merge: min / max, weighted reversed share, chops summed, effects once.
  Use::Detail a, b;
  a.pitched = 1, a.semisMin = a.semisMax = 2, a.reversed = 1, a.effects = {"eq"};
  b.pitched = 1, b.semisMin = b.semisMax = -5, b.reversed = 0, b.chops = 3, b.effects = {"eq", "delay"};
  mergeDetail(a, 1.0, 1, b, 3.0, 1);
  expect(near(a.semisMin, -5, 1e-9) && near(a.semisMax, 2, 1e-9) && near(a.reversed, 0.25, 1e-9) && a.chops == 3 && a.effects.size() == 2 &&
             near(a.avgRead, 4.0 / 5.0, 1e-9),
         "merge: min/max, weighted share, chops, effects once, reads again");
}

void testUnchanged(const std::string& dir) {
  Song s = base();
  const std::string a = writeFile(dir, nameA("Master"), 10.0), b = writeFile(dir, nameA("Drums"), 10.0);
  const ObjectId ca = audioChannel(s, a, "Master"), cb = audioChannel(s, b, "Drums");
  for (int i = 0; i < 4; ++i) addClip(s, ca, 1.0, 3.0, 2.0 * i, 0);
  const ObjectId r = addClip(s, cb, 0.0, 2.0, 1.0, 1);
  s.clip(r)->reverse = true;
  const Measurement m = measured(s);
  Measurement old = m;  // what a measurement held before K-321g
  for (Use& u : old.uses) u.playSeconds = 0, u.detail = {};
  const Report now = build(m, {}, "t"), before = build(old, {}, "t");
  expect(spreadsheetXml(now) == spreadsheetXml(before), "unchanged: the spreadsheet byte for byte");
  expect(receiptCsv(now) == receiptCsv(before), "unchanged: the CSV byte for byte");
  expect(resultsPdf(now) == resultsPdf(before), "unchanged: the PDF byte for byte");
  const SongRow *x = songOf(now, kSongKey), *y = songOf(before, kSongKey);
  expect(x && y && x->seconds == y->seconds && x->tier == y->tier && x->timelines == y->timelines, "unchanged: the licence figure and tier");
}

}  // namespace

int main() {
  const std::string dir = (std::filesystem::temp_directory_path() / "gridline_test_track_receipt_detail").string();
  std::filesystem::remove_all(dir);
  testTable();
  testLoop(dir + "/loop");
  testOverlap(dir + "/overlap");
  testSpeedPitch(dir + "/speed");
  testChopsAndEffects(dir + "/fx");
  testUnchanged(dir + "/same");
  std::filesystem::remove_all(dir);
  return finish();
}
