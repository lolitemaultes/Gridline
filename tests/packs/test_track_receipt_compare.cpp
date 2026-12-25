// Gridline - K-321j (0.8.0): Track Receipt versions. A snapshot reads back as written and is the same
// bytes every time; the comparison of two finds songs and files added and removed, a changed figure,
// a tier crossed, changed fields, a file renamed (same hash) and parts of the original added and no
// longer used; the project keeps the last 20 versions, at most 256 KB, each once; versions kept on two
// computers at once (collab appends both) read back once each, in date order; the saved receipt with
// versions reads and writes back byte for byte. Synthetic, made-up names only.
#include <string>
#include <vector>
#include "../../src/core/Json.h"
#include "../../src/core/ReceiptSnapshot.h"
#include "../Check.h"

using namespace gl;
using namespace gl::receipt;

namespace {

void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }

const std::string kA = "/s/Neon Harbor-Paper Lanterns-Drums--130.00bpm-Am-[Clearance Required].wav";
const std::string kB = "/s/Neon Harbor-Paper Lanterns-Master--130.00bpm-Am-[Clearance Required].wav";
const std::string kC = "/s/Jean-Luc Ferro-World-Wide Sunday-Master--109.00bpm--[Clearance Required].wav";
const std::string kSongA = "Neon Harbor-Paper Lanterns", kSongC = "Jean-Luc Ferro-World-Wide Sunday";

Use use(const std::string& file, Ranges r) {
  Use u;
  u.file = file, u.where = "Playlist track 1, audio clip", u.ranges = std::move(r), u.plays = 1, u.measured = true;
  return u;
}
FileIn file(const std::string& path, const std::string& hash) {
  FileIn f;
  f.path = path, f.seconds = 180, f.hash = hash;
  return f;
}

// Song A uses 10-22 s (12 s: tier 15); song C 5-6 s.
Measurement before() {
  Measurement m;
  m.mode = "song";
  m.files = {file(kA, std::string(64, 'a')), file(kB, std::string(64, 'b')), file(kC, std::string(64, 'c'))};
  m.uses = {use(kA, {{10, 16}}), use(kB, {{16, 22}}), use(kC, {{5, 6}})};
  return m;
}
const SnapSong* song(const Snapshot& s, const std::string& key) {
  for (const SnapSong& g : s.songs)
    if (g.key == key) return &g;
  return nullptr;
}
const SongDiff* songDiff(const Diff& d, const std::string& key) {
  for (const SongDiff& g : d.songs)
    if (g.key == key) return &g;
  return nullptr;
}

void testRoundTrip() {
  const Report r = build(before(), {}, "Night Drive");
  const Snapshot s = snapshotOf(r, "2026-12-18T15:30:00", "0.8.0");
  const std::string j = toJson(s);
  Snapshot back;
  std::string err;
  check(fromJson(j, back, &err) && back == s, "round trip: the snapshot reads back as written (" + err + ")");
  check(toJson(back) == j && toJson(snapshotOf(r, "2026-12-18T15:30:00", "0.8.0")) == j, "round trip: the same bytes every time");
  check(toJson(s, true).back() == '\n' && fromJson(toJson(s, true), back) && back == s, "round trip: the indented export reads back too");
  Json tree;
  check(jsonParse(j, tree) && jsonCompact(tree) == j, "round trip: kept as the canonical compact JSON");
  check(s.id.size() == 16 && s.project == "Night Drive" && s.app == "0.8.0" && s.mode == "song", "round trip: id, project, version, mode");
  const SnapSong* a = song(s, kSongA);
  check(a && a->usedMs == 12000 && a->tier == 15 && a->timelines.size() == 1 && a->timelines[0].ranges.size() == 1 &&
            a->timelines[0].ranges[0] == std::pair<int64_t, int64_t>(10000, 22000) && a->heardMs == -1,
        "round trip: the song's figure, tier and range in milliseconds, heard not measured");
  bool paths = false;
  for (const SnapFile& f : s.files) paths = paths || f.name.find('/') != std::string::npos || f.name.find('\\') != std::string::npos;
  check(s.files.size() == 3 && !paths && s.files[0].sha256 == std::string(64, 'a') && s.files[0].measured == 1,
        "round trip: files by name and hash, no paths, uses by how they are known");
  check(j.find("/s/") == std::string::npos, "round trip: no path anywhere in the JSON");
  check(snapshotOf(r, "2026-12-18T15:31:00", "0.8.0").id != s.id, "round trip: another date, another id");
  check(!fromJson("{\"receiptSnapshot\":2}", back, &err) && err == "made by a newer Gridline", "round trip: a newer version is not read");
  check(!fromJson("[1,2]", back) && !fromJson("{\"v\":1}", back) && !fromJson("not json", back), "round trip: other text is not read");
  check(jsonFileName("Night Drive") == "Night Drive_trackreceipt.json", "round trip: the export's file name");
}

void testDiff() {
  const Snapshot a = snapshotOf(build(before(), {}, "p"), "2026-12-18T10:00:00", "0.8.0");
  Measurement m = before();
  m.uses[1].ranges = {{16, 30}};                                                  // A: 10-30 s, 20 s: over 15 s
  m.files[0].path = "/s/Neon Harbor-Paper Lanterns-Drums (edit)--130.00bpm-Am-[Clearance Required].wav";  // same hash, new name
  m.uses[0].file = m.files[0].path;
  m.files.erase(m.files.begin() + 2), m.uses.erase(m.uses.begin() + 2);          // C gone
  m.files.push_back(file("/s/Royalty free kick.wav", std::string(64, 'k')));    // a new file
  Saved sv;
  sv.songs[kSongA].category = "B";
  const Snapshot b = snapshotOf(build(m, sv, "p"), "2026-12-18T11:00:00", "0.8.0");
  const Diff d = diff(a, b);
  const SongDiff* sa = songDiff(d, kSongA);
  check(sa && sa->change == Change::Changed && sa->figure && sa->tier && sa->a.tier == 15 && sa->b.tier == 60 && sa->category,
        "diff: the figure, the tier crossing (15 -> 60) and the category of a song");
  check(sa && sa->ranges.size() == 1 && sa->ranges[0].added.size() == 1 && sa->ranges[0].added[0] == std::pair<int64_t, int64_t>(22000, 30000) &&
            sa->ranges[0].removed.empty(),
        "diff: the part of the original newly used (0:22-0:30)");
  const SongDiff* sc = songDiff(d, kSongC);
  check(sc && sc->change == Change::Removed && sc->a.usedMs == 1000, "diff: a song no longer used");
  bool renamed = false, removed = false, added = false;
  for (const FileDiff& f : d.files) {
    renamed = renamed || (f.change == Change::Changed && f.renamed && f.sha256 == std::string(64, 'a') && f.before.find("Drums--") != std::string::npos);
    removed = removed || (f.change == Change::Removed && f.sha256 == std::string(64, 'c'));
    added = added || (f.change == Change::Added && f.name == "Royalty free kick.wav");
  }
  check(renamed, "diff: a file renamed (same hash) is the same file under a new name");
  check(removed && added, "diff: files added and removed");
  check(diff(a, a).empty(), "diff: a version against itself has no changes");
  const Diff back = diff(b, a);
  const SongDiff* ra = songDiff(back, kSongA);
  check(ra && ra->ranges.size() == 1 && ra->ranges[0].removed.size() == 1 && ra->ranges[0].added.empty() && songDiff(back, kSongC) &&
            songDiff(back, kSongC)->change == Change::Added,
        "diff: the other way round, the part is no longer used and the song is added");
  {  // the tier crossing as the window words it
    const TierCross up = sa ? tierCross(*sa) : TierCross{}, down = ra ? tierCross(*ra) : TierCross{};
    check(up.kind == TierCross::Up && up.over == 15 && up.tier == 60 && down.kind == TierCross::Down && down.over == 15 && down.tier == 15,
          "diff: tier crossings: now over 15 s (tier 60); back to 15 s or less (tier 15)");
    SongDiff o = sa ? *sa : SongDiff{};
    o.b.over = true, o.b.tier = 0;
    SongDiff same = o;
    same.tier = false;
    check(tierCross(o).kind == TierCross::Over && tierCross(same).kind == TierCross::None && sc && tierCross(*sc).kind == TierCross::None,
          "diff: over 60 s is its own crossing; none without a tier change or for a removed song");
  }
  check(sameFigures(a, snapshotOf(build(before(), {}, "p"), "2027-01-01T00:00:00", "0.9.0")) && !sameFigures(a, b),
        "the same figures whenever and by whichever version made; not after a change");
  // minus: the pieces of x outside y
  const std::vector<std::pair<int64_t, int64_t>> x{{0, 100}, {200, 300}}, y{{10, 20}, {50, 250}};
  check(minus(x, y) == std::vector<std::pair<int64_t, int64_t>>{{0, 10}, {20, 50}, {250, 300}} && minus(x, {}) == x && minus({}, x).empty(),
        "diff: ranges minus ranges");
}

void testKeep() {
  const Report r = build(before(), {}, "p");
  Saved s;
  int dropped = 0;
  for (int i = 0; i < 25; ++i) {
    char d[32];
    std::snprintf(d, sizeof d, "2026-12-18T10:%02d:00", i);
    dropped += keepSnapshot(s, snapshotOf(r, d, "0.8.0"));
  }
  std::vector<Snapshot> k = keptSnapshots(s);
  check(s.snapshots.size() == kKeepCount && dropped == 5 && k.size() == 20 && k.front().date == "2026-12-18T10:05:00" &&
            k.back().date == "2026-12-18T10:24:00",
        "keep: the last 20, the oldest dropped");
  check(keepSnapshot(s, snapshotOf(r, "2026-12-18T10:24:00", "0.8.0")) == 0 && s.snapshots.size() == 20, "keep: a version kept already is not added twice");
  // 256 KB in all: big versions (many files) push the oldest out sooner.
  Measurement big = before();
  for (int i = 0; i < 400; ++i) big.files.push_back(file("/s/one-shot " + std::to_string(i) + " with a fairly long name for its size.wav", std::string(64, 'f')));
  const Report rb = build(big, {}, "p");
  Saved t;
  for (int i = 0; i < 10; ++i) keepSnapshot(t, snapshotOf(rb, "2026-12-18T11:0" + std::to_string(i) + ":00", "0.8.0"));
  size_t bytes = 0;
  for (const std::string& x : t.snapshots) bytes += x.size();
  check(t.snapshots.size() < 10 && bytes <= kKeepBytes && keptSnapshots(t).back().date == "2026-12-18T11:09:00",
        "keep: at most 256 KB in all (" + std::to_string(t.snapshots.size()) + " versions, " + std::to_string(bytes) + " bytes)");
  // The saved receipt with versions writes and reads back byte for byte.
  const std::string j = savedToJson(s);
  check(!j.empty() && savedToJson(savedFromJson(j)) == j && savedFromJson(j).snapshots == s.snapshots, "keep: the saved receipt reads and writes back");
}

void testTwoComputers() {
  const Report r = build(before(), {}, "p");
  const Snapshot x = snapshotOf(r, "2026-12-18T12:00:00", "0.8.0"), y = snapshotOf(r, "2026-12-18T12:00:05", "0.8.0"),
                 z = snapshotOf(r, "2026-12-18T11:00:00", "0.8.0");
  // Both kept z earlier; one keeps y, the other x; the replica merge appends both arrays.
  Saved merged;
  merged.snapshots = {toJson(z), toJson(y), toJson(z), toJson(x)};
  const std::vector<Snapshot> k = keptSnapshots(merged);
  check(k.size() == 3 && k[0].id == z.id && k[1].id == x.id && k[2].id == y.id, "two computers: each version once, in date order");
  merged.snapshots.push_back("{\"something\":\"else\"}");
  check(keptSnapshots(merged).size() == 3, "two computers: an unreadable entry is left out (and kept in the project)");
  check(savedToJson(savedFromJson(savedToJson(merged))) == savedToJson(merged), "two computers: the merged array is kept as it is");
}

}  // namespace

int main() {
  testRoundTrip();
  testDiff();
  testKeep();
  testTwoComputers();
  return finish();
}
