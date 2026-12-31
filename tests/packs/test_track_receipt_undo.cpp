// Gridline - K-321o acceptance (plan section 5, "snapshots within the undo budget"): each "Keep this
// version" is one undo step of the song's Track Receipt text. On a project with a big receipt (30
// songs, each with several parts and many ranges), 20 versions kept one after another:
//   - the kept versions stay within their cap (kKeepBytes, the newest kept);
//   - each step costs at most the receipt before and after it, the 20 at most 5 % of the default
//     undo budget (256 MB), and a small edit after them does not copy the receipt into its step;
//   - undoing all 20 gives the receipt back exactly, redoing all gives the last one.
// Prints the sizes ("# ...").
#include <cstdio>
#include "../../src/core/Document.h"
#include "../../src/core/ReceiptSnapshot.h"
#include "../../src/core/Undo.h"
#include "track_receipt_projects.h"

namespace {

using namespace prj;

// A big report: 30 songs, 3 parts each, 12 ranges per part, typed fields, 40 files.
Report bigReport(int version) {
  Report r;
  r.project = "Big";
  r.mode = "song";
  for (int i = 0; i < 30; ++i) {
    SongRow s;
    s.artist = "Artist " + std::to_string(i), s.title = "A Long Song Title Number " + std::to_string(i);
    s.key = s.artist + "-" + s.title;
    for (int p = 0; p < 3; ++p) {
      Timeline t;
      t.part = p;
      for (int k = 0; k < 12; ++k) {
        const double a = k * 8.0 + (i + version) % 5 * 0.1;
        t.used.push_back({a, a + 1.5});
      }
      t.seconds = total(t.used);
      s.timelines.push_back(t);
      s.seconds += t.seconds;
    }
    s.tier = 60, s.over = s.seconds > 60;
    s.fields.category = "B", s.fields.fee = "120";
    r.songs.push_back(s);
  }
  for (int f = 0; f < 40; ++f) {
    FileRow row;
    row.path = "/samples/file " + std::to_string(f) + ".wav", row.name = "file " + std::to_string(f) + ".wav";
    row.hash = std::string(63, 'a') + static_cast<char>('0' + f % 10);
    row.ticked = true;
    r.files.push_back(row);
  }
  return r;
}

void testKeepTwenty() {
  Song song = base();
  Saved sv;
  for (int i = 0; i < 30; ++i) sv.songs["Artist " + std::to_string(i) + "-A Long Song Title Number " + std::to_string(i)].category = "B";
  song.trackReceipt = savedToJson(sv);
  Document d(song);
  const std::string start = d.song().trackReceipt;
  const size_t oneVersion = toJson(snapshotOf(bigReport(0), "2026-12-01T10:00:00")).size();
  const size_t historyBefore = d.history().bytes();
  std::vector<std::string> texts{start};
  for (int v = 0; v < 20; ++v) {
    Saved next = savedFromJson(d.song().trackReceipt);
    char date[32];
    std::snprintf(date, sizeof date, "2026-12-%02dT10:00:00", v + 1);
    keepSnapshot(next, snapshotOf(bigReport(v), date));
    const std::string text = savedToJson(next);
    d.editSong("Track Receipt: keep this version", [&](Song& s) { s.trackReceipt = text; });
    texts.push_back(text);
  }
  const Saved last = savedFromJson(d.song().trackReceipt);
  size_t keptBytes = 0;
  for (const std::string& s : last.snapshots) keptBytes += s.size();
  const size_t grown = d.history().bytes() - historyBefore;
  std::printf("# one version %zu bytes; kept %zu versions, %zu bytes (cap %zu); the receipt text %zu bytes\n", oneVersion, last.snapshots.size(),
              keptBytes, kKeepBytes, d.song().trackReceipt.size());
  std::printf("# undo history: %zu bytes for 20 keeps (%.1f KB a step)\n", grown, static_cast<double>(grown) / 20.0 / 1024.0);
  expect(keptBytes <= kKeepBytes && !last.snapshots.empty() && last.snapshots.size() <= kKeepCount, "the kept versions stay within their cap");
  expect(keptSnapshots(last).back().date == "2026-12-20T10:00:00", "the newest version is kept");
  const size_t perStepCap = 2 * d.song().trackReceipt.size() + 16 * 1024;  // the receipt before and after, and the step itself
  expect(grown <= 20 * perStepCap, "each keep costs the history at most the receipt before and after it");
  expect(grown <= UndoStack::kDefaultMaxBytes / 20, "20 keeps take at most 5 % of the default undo budget (256 MB)");
  const size_t beforeSmall = d.history().bytes();
  d.editSong("tempo", [](Song& s) { s.tempo = 133; });
  const size_t small = d.history().bytes() - beforeSmall;
  std::printf("# a tempo edit after them: %zu bytes of history\n", small);
  expect(small < d.song().trackReceipt.size() / 2, "a small edit after them does not copy the receipt into its step");
  d.undo();
  bool each = true;
  for (int v = 20; v > 0; --v) {
    each = each && d.song().trackReceipt == texts[static_cast<size_t>(v)];
    d.undo();
  }
  expect(each && d.song().trackReceipt == start, "each undo gives the receipt as it was, back to the start");
  for (int v = 0; v < 20; ++v) d.redo();
  expect(d.song().trackReceipt == texts.back(), "redoing all gives the last version");
}

}  // namespace

int main() {
  testKeepTwenty();
  return finish();
}
