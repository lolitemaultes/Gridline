// Gridline - K-321h: Heard. The maths (windows, the floor, mapping heard windows back onto the file
// through the segments, the heard-only report and a licence based on what is heard), and the renders
// on real projects: a clip played loud is heard as far as it is read, the same clip at -80 dB is read
// but not heard, a song of two files hears only the loud one, the mix nulls against itself, the
// figures do not depend on how many songs render at once, the silent twin is seen by its own
// thread only, a project of patterns is left alone, the progress moves evenly and a cancelled run
// leaves what was heard before.
#include <atomic>
#include <thread>
#include "../../src/core/ReceiptHeard.h"
#include "../../src/core/ReceiptSnapshot.h"
#include "../../src/core/WorkerWatch.h"
#include "../../src/engine/Sample.h"
#include "../../src/engine/TrackReceiptHeard.h"
#include "track_receipt_projects.h"

using namespace gl;
using namespace gl::receipt;
using namespace prj;

namespace {

void check(bool ok, const char* name) { expect(ok, name); }

void testMaths() {
  Saved s;
  check(heardFloorDb(s) == -60.0, "floor: -60 dBFS by default");
  s.heardFloor = "-50 dB";
  const double f50 = heardFloorDb(s);
  s.heardFloor = "-200";
  const double fLow = heardFloorDb(s);
  s.heardFloor = "loud";
  check(f50 == -50.0 && fLow == -90.0 && heardFloorDb(s) == -60.0, "floor: as typed, within -90..-20, else the default");
  // Two stereo buffers of 0.1 s at 1000 Hz: equal but for 0.03-0.05 s (a 0.1 difference: -20 dB).
  const size_t n = 100;
  std::vector<float> a(2 * n, 0.25f), b = a;
  for (size_t i = 30; i < 50; ++i) b[i] = b[n + i] = 0.15f;
  const std::vector<float> db = diffWindowsDb(a, n, b, n, 2, 1000);
  check(db.size() == 10 && db[2] == -200.0f && std::fabs(db[3] + 20.0f) < 0.01f && std::fabs(db[4] + 20.0f) < 0.01f && db[5] == -200.0f,
        "windows: 10 ms each, the RMS of the difference in dBFS, silence -200");
  const std::vector<char> h = heardWindows(db, -60);
  check(h[3] && h[4] && !h[2] && !h[5] && loudestDb(db) > -20.5f, "windows at or over the floor are heard");
  // A segment playing song 0.02-0.06 s from file 5.00-5.04 s: heard 0.03-0.05 -> file 5.01-5.03.
  const Ranges hs = heardSource({{0.02, 0.06, 5.00, 5.04}}, h, 0.01);
  check(hs.size() == 1 && std::fabs(hs[0].a - 5.01) < 1e-9 && std::fabs(hs[0].b - 5.03) < 1e-9, "heard windows map onto the file through a segment");
  const Ranges back = heardSource({{0.02, 0.06, 5.04, 5.00}}, h, 0.01);
  check(back.size() == 1 && std::fabs(back[0].a - 5.01) < 1e-9 && std::fabs(back[0].b - 5.03) < 1e-9, "and through a backwards segment");
  check(heardSource({{0.06, 0.09, 1, 2}}, h, 0.01).empty(), "a read where nothing is heard maps to nothing (a tail adds nothing)");
  // heardOnly: what is heard, never more than what is read; uses not known keep what they read.
  Measurement m;
  Use u;
  u.file = "/x.wav", u.measured = true, u.ranges = {{0, 4}}, u.heard = {{1, 2}, {3.5, 9}}, u.heardKnown = true;
  Use v = u;
  v.heardKnown = false;
  m.uses = {u, v};
  const Measurement ho = heardOnly(m);
  check(ho.uses[0].ranges == Ranges{{1, 2}, {3.5, 4}} && ho.uses[1].ranges == Ranges{{0, 4}}, "heard only: heard within read; unknown uses keep what they read");
}

// One song: its Drums read 1-5 s at song 0-4 s (`drumsGain`), its Master 6-9 s at song 5-8 s (`masterGain`) (stems of one
// original: 7 s of it read).
Song twoFiles(const std::string& dir, float drumsGain, float masterGain) {
  Song s = base();
  const ObjectId d = audioChannel(s, writeFile(dir, nameA("Drums")), "Drums");
  addClip(s, d, 1.0, 5.0, 0.0, 0);
  chan(s, d).gain = drumsGain;
  const ObjectId m = audioChannel(s, writeFile(dir, nameA("Master")), "Master");
  addClip(s, m, 6.0, 9.0, 5.0, 1);  // (after the Drums: Heard is per song, so a stem under a loud one is heard with it)
  chan(s, m).gain = masterGain;
  return s;
}

struct Heard {
  Report r;
  Measurement m;
  bool ran = false;
};
Heard runHeard(const Song& s, const Saved& saved = {}, int threads = 0) {
  Heard h;
  PassOptions po;
  po.sampleRate = kRate;
  h.m = measure(s, po);
  const Report read = build(h.m, saved, "test");
  HeardOptions ho;
  ho.sampleRate = kRate;
  ho.floorDb = heardFloorDb(saved);
  ho.threads = threads;
  h.ran = measureHeard(s, h.m, read, ho);
  h.r = build(h.m, saved, "test");
  return h;
}

void testRenders(const std::string& dir) {
  {  // both loud: heard as far as read
    const Heard h = runHeard(twoFiles(dir + "/loud", 1.0f, 1.0f));
    const SongRow* s = songOf(h.r, kSongA);
    check(h.ran && s && s->heardSeconds >= 0, "Heard ran on the song");
    check(s && within(s->heardSeconds, s->seconds, 0.05), "a loud song is heard as far as it is read");
    check(h.m.heard.nullDb <= -120 && !h.m.heard.raised && h.m.heard.floorDb == -60, "the mix nulls against itself: the floor stays");
    check(s && !s->heardBasis && s->heardUnsure == false, "the licence stays on what is read unless asked");
    for (const Timeline& t : s ? s->timelines : std::vector<Timeline>{})
      check(t.heardKnown && total(t.heard) <= total(t.used) + 1e-9, "heard is part of what is read, on each timeline");
  }
  {  // Master at -80 dB: read, but not heard
    const Heard h = runHeard(twoFiles(dir + "/quiet", 1.0f, 0.0001f));
    const SongRow* s = songOf(h.r, kSongA);
    double read = 0, heard = 0;
    for (const Timeline& t : s ? s->timelines : std::vector<Timeline>{}) read += t.seconds, heard += t.heardSeconds;
    std::printf("# quiet: read %.2f s, heard %.2f s (song %.1f / heard %.1f) unsilenced %zu null %.1f floor %.1f\n", read, heard, s ? s->seconds : -1.0, s ? s->heardSeconds : -1.0, h.m.heard.unsilenced.size(), h.m.heard.nullDb, h.m.heard.floorDb);
    check(s && within(read, 7.0, 0.05) && within(heard, 4.0, 0.05), "a part played at -80 dB is read (7 s of the original) but not heard (4 s are)");
    Saved sv;
    sv.songs[kSongA].basis = "heard";
    const Heard hb = runHeard(twoFiles(dir + "/quiet", 1.0f, 0.0001f), sv);
    const SongRow* sb = songOf(hb.r, kSongA);
    check(sb && sb->heardBasis && within(sb->seconds, 4.0, 0.05) && sb->tier == 15 && within(sb->readSeconds, 7.0, 0.05),
          "a licence based on what is heard counts the heard seconds (and keeps what is read beside it)");
    // The same with every song at once or one at a time.
    const Heard h1 = runHeard(twoFiles(dir + "/quiet", 1.0f, 0.0001f), {}, 1), h3 = runHeard(twoFiles(dir + "/quiet", 1.0f, 0.0001f), {}, 3);
    const SongRow* s1 = songOf(h1.r, kSongA);
    const SongRow* s3 = songOf(h3.r, kSongA);
    check(s1 && s3 && s1->heardSeconds == s3->heardSeconds && s1->heardSeconds == s->heardSeconds, "the same heard seconds for any number of renders at once");
  }
  {  // a sampler channel playing notes: its twin silences it too
    Song s = base();
    const ObjectId k = addChannel(s, "gl.sampler", writeFile(dir + "/notes", nameA("Keys")), "Keys");
    addNotes(s, k, {{0.0, 1.0}, {2.0, 1.0}});
    const Heard h = runHeard(s);
    const SongRow* r = songOf(h.r, kSongA);
    std::printf("# notes: read %.2f s, heard %.2f s, unsure %d\n", r ? r->seconds : -1.0, r ? r->heardSeconds : -1.0, r ? r->heardUnsure : -1);
    check(h.ran && r && !r->heardUnsure && r->heardSeconds > 0.5 && r->heardSeconds <= r->seconds + 0.05,
          "a sampler channel's notes are silenced by the twin: heard, and within what is read");
  }
  {  // patterns only: nothing to hear
    Song s = base();
    const ObjectId k = addChannel(s, "gl.sampler", writeFile(dir + "/pat", nameA("Keys")), "Keys");
    addNotes(s, k, {{0.0, 1.0}});
    s.playlist.clear();
    const Heard h = runHeard(s);
    check(!h.ran && !h.m.heard.ran, "a project of patterns is not measured for Heard");
  }
}

// The progress of a long run: every render tells how far it is, not only that it is done (the bar and the time
// left move evenly, and the watch for hanging workers hears from it). A run that is cancelled leaves what was heard before.
void testProgress(const std::string& dir) {
  Song s = twoFiles(dir + "/progress", 1.0f, 1.0f);
  addClip(s, audioChannel(s, writeFile(dir + "/progress", "Artist-Two-Master--120.00bpm-Am-[Clearance Required].wav"), "Two"), 2.0, 6.0, 12.0, 2);
  PassOptions po;
  po.sampleRate = kRate;
  Measurement m = measure(s, po);
  const Report read = build(m, {}, "test");
  std::vector<double> seen;
  HeardOptions ho;
  ho.sampleRate = kRate;
  ho.progress = [&](double f) { seen.push_back(f); };  // (one call at a time)
  for (const HeardWindows w : {HeardWindows::Full, HeardWindows::Windows, HeardWindows::Auto})
    for (const int threads : {1, 2}) {
      seen.clear();
      ho.windows = w, ho.threads = threads;
      const bool ran = measureHeard(s, m, read, ho);
      double at = 0, gap = 0;
      bool up = true;
      for (const double f : seen) up = up && f >= at, gap = std::max(gap, f - at), at = f;
      std::printf("# progress (%d, %d threads): %zu calls, longest step %.3f, last %.3f\n", static_cast<int>(w), threads, seen.size(), gap, at);
      check(ran && up && at == 1.0, "Heard's progress only goes up, to 1");
      check(gap <= 0.05, "it moves in small steps while a render runs");
    }
  {  // the watch for hanging workers, on a song whose Heard takes 25 minutes: it hears from the renders in time
    StallWatch watch;
    WorkerBeat beat;
    watch.start(0, beat.count());
    int stalls = 0;
    double from = 0;
    for (const double f : seen) {
      for (double t = from; t < f; t += 0.001) stalls += watch.update(static_cast<int64_t>(t * 1500e3), beat.count()) == StallWatch::Event::Stalled;
      from = f;
      beat.beat();
    }
    check(watch.limitMs() == 90000 && stalls == 0, "a long run is not reported as hanging");
  }
  const Measurement before = m;
  std::atomic<bool> cancel{false};
  ho.cancel = &cancel;
  ho.progress = [&](double f) { cancel = cancel || f >= 0.3; };
  check(!measureHeard(s, m, read, ho), "a cancelled run did not run");
  check(before.heard.ran && m.heard.ran && m.heard.songs == before.heard.songs && m.heard.floorDb == before.heard.floorDb &&
            toJson(snapshotOf(build(m, {}, "test"), ""), true) == toJson(snapshotOf(build(before, {}, "test"), ""), true),
        "what was heard before a cancelled run stays");
}

// K-602: when reads still hold for a song.
void testSameToRead(const std::string& dir) {
  const Song s = twoFiles(dir + "/same", 1.0f, 1.0f);
  Song told = s, later = s, louder = s;
  told.trackReceipt = "{}", told.info.title = "Another title", told.nextId += 5;
  later.playlist.front().start += 960;
  louder.channels.front().gain *= 0.5f;
  check(sameToRead(s, s) && sameToRead(s, told), "what is written about a song changes no reads");
  check(!sameToRead(s, later) && !sameToRead(s, louder), "a moved clip or a gain does");
}

void testOverride(const std::string& dir) {
  const std::string p = writeFile(dir + "/ov", "x.wav", 1.0);
  SamplePtr real = sampleCache().get(p);
  auto twin = std::make_shared<Sample>(*real);
  std::fill(twin->left.begin(), twin->left.end(), 0.0f);
  const std::map<std::string, SamplePtr> m{{p, twin}};
  SamplePtr seenHere, seenThere;
  {
    const SampleCache::Override ov(&m);
    seenHere = sampleCache().get(p);
    std::thread t([&] { seenThere = sampleCache().get(p); });
    t.join();
  }
  check(seenHere == twin && seenThere == real && sampleCache().get(p) == real, "the twin is seen on its own thread, inside its scope only");
  Song s = base();
  check(heardSilences(s, kNoId) == false, "an owner Heard cannot silence keeps what it reads");
}

}  // namespace

int main() {
  const std::string dir = (std::filesystem::temp_directory_path() / "gl_receipt_heard").string();
  std::filesystem::remove_all(dir);
  testMaths();
  testRenders(dir);
  testProgress(dir);
  testSameToRead(dir);
  testOverride(dir);
  std::filesystem::remove_all(dir);
  return finish();
}
