// Gridline - K-321k: byte goldens for the Track Receipt exports. One fixed report (synthetic, made-up
// artist / title names) at a fixed date, written as the spreadsheet, the PDF and the CSV, each without
// and with "Include how each sample is used" (the detail ones with an open comparison), and as the JSON
// version. Each must be the same bytes as its file in tests/fixtures/k321_exports/.
//
// The goldens were written once by this test (GRIDLINE_UPDATE_GOLDENS=1). Writing them again changes
// what the test accepts: only with the user's OK.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include "../../src/core/ReceiptEntered.h"
#include "../../src/core/ReceiptSnapshot.h"
#include "../../src/core/TrackReceipt.h"
#include "../Check.h"

using namespace gl;
using namespace gl::receipt;

namespace {

const char* kDir = "tests/fixtures/k321_exports/";
const char* kDate = "2026-12-18";
const char* kA = "Neon Harbor-Paper Lanterns-Drums_separated--130.00bpm-Am-[Clearance Required].wav";
const char* kB = "Neon Harbor-Paper Lanterns-Master--130.00bpm-Am-[Clearance Required].wav";
const char* kC = "Velvet Static-Glass Orchard-Keys--96.00bpm-C-[Clearance Required].wav";
const char* kD = "Copper Lane-Night Ferry-Vocals--88.00bpm-Dm-[Clearance Required].wav";

Use measured(const std::string& file, const std::string& where, Ranges r, int64_t plays, double playSeconds) {
  Use u;
  u.file = file, u.where = where, u.ranges = std::move(r), u.plays = plays, u.playSeconds = playSeconds;
  u.measured = true, u.bar0 = 1, u.bar1 = 9;
  return u;
}

// `later`: the project after a change (a longer chop of Paper Lanterns, Night Ferry added).
Report report(bool later) {
  Measurement m;
  m.mode = "song";
  m.files = {{std::string("/s/") + kA, 180, true, false, {}},
             {std::string("/s/") + kB, 180, true, false, {}},
             {std::string("/s/") + kC, 120, true, false, {}},
             {std::string("/s/") + kD, 60, true, false, {}},
             {"/s/Royalty free kick.wav", 0.4, true, false, {}}};
  Use a = measured(m.files[0].path, "Playlist track 2, audio clip", {{10, later ? 14.5 : 12}}, 16, 32);
  a.detail.pitched = 16, a.detail.semisMin = -2, a.detail.semisMax = 3, a.detail.speedMin = 0.9, a.detail.speedMax = 1.1;
  a.detail.reversed = 0.25, a.detail.chops = 6, a.detail.avgRead = 0.4, a.detail.effects = {"Reverb", "Filter"};
  m.uses.push_back(a);
  Use b = measured(m.files[1].path, "Channel 3 'Chops' (Sampler)", {{11, 13}, {40, 44}}, 12, 18);
  b.detail.pitched = 12, b.detail.speedMin = b.detail.speedMax = 1;
  m.uses.push_back(b);
  Use c;
  c.file = m.files[2].path, c.owner = 9, c.slot = -1, c.where = "Channel 4 'Keys' (a VST3 instrument)", c.plays = 5, c.estimated = true;
  c.hint.notes = 5, c.hint.noteSeconds = 2.5, c.hint.upperBound = 2.5, c.hint.standIn = "Plasma";
  m.uses.push_back(c);
  if (later) m.uses.push_back(measured(m.files[3].path, "Playlist track 5, audio clip", {{20, 26}}, 2, 12));
  m.uses.push_back(measured(m.files[4].path, "Channel 1 'Kick' (Sampler)", {{0, 0.4}}, 200, 40));
  Area intro, drop;
  intro.name = "Intro", intro.a = 0, intro.b = 16, intro.bar0 = 1, intro.bar1 = 9;
  drop.name = "Drop", drop.a = 16, drop.b = 48, drop.bar0 = 9, drop.bar1 = 25;
  m.areas = {intro, drop};
  Saved sv;
  SongFields& pl = sv.songs["Neon Harbor-Paper Lanterns"];
  pl.category = "B", pl.fee = "250 EUR", pl.holders = "Harbor Records (master), Lantern Songs (publishing)";
  sv.songs["Copper Lane-Night Ferry"].share = "5";
  sv.files[m.files[2].path].uses[useKey(9, -1)] = "0:04-0:06";
  sv.release.title = "Late Signals", sv.release.performer = "The Example Duo", sv.release.date = "2027-03-01";
  sv.writers.push_back({"A. Writer", "Composer", "PRS", "00000000000", "50"});
  sv.writers.push_back({"B. Writer", "Lyricist", "GEMA", "", "50"});
  Report r = build(m, sv, "Golden Project");
  for (SongRow& s : r.songs)
    if (s.title == "Paper Lanterns") s.heardSeconds = later ? 3.1 : 2.4;  // as after "Measure what is heard"
  return r;
}

std::string readFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream s;
  s << in.rdbuf();
  return in ? s.str() : std::string("(missing)");
}

// The first byte where two outputs differ, with a little of each around it.
std::string firstDiff(const std::string& a, const std::string& b) {
  size_t i = 0;
  while (i < a.size() && i < b.size() && a[i] == b[i]) ++i;
  const size_t from = i > 40 ? i - 40 : 0;
  return "at byte " + std::to_string(i) + " of " + std::to_string(a.size()) + "/" + std::to_string(b.size()) + ": golden \"" +
         a.substr(from, 80) + "\" now \"" + b.substr(from, 80) + "\"";
}

}  // namespace

int main() {
  const Report before = report(false), now = report(true);
  const Diff d = diff(snapshotOf(before, "2026-12-17T10:00:00", "0.8.0"), snapshotOf(now, "2026-12-18T15:30:00", "0.8.0"));
  ExportOptions off, on;
  off.date = on.date = kDate;
  on.detail = true, on.changes = &d, on.changesFrom = "2026-12-17 10:00";
  const std::pair<std::string, std::string> outputs[] = {
      {"receipt.xml", spreadsheetXml(now, off)},        {"receipt_detail.xml", spreadsheetXml(now, on)},
      {"receipt.pdf", resultsPdf(now, off)},            {"receipt_detail.pdf", resultsPdf(now, on)},
      {"receipt.csv", receiptCsv(now, off)},            {"receipt_detail.csv", receiptCsv(now, on)},
      {"receipt.json", toJson(snapshotOf(now, "2026-12-18T15:30:00", "0.8.0"), true)},
  };
  expect(!d.empty(), "the comparison has changes to show");
  expect(spreadsheetXml(now, off) == spreadsheetXml(now) && receiptCsv(now, off) == receiptCsv(now), "off: the one-argument writers' bytes");
  const bool update = std::getenv("GRIDLINE_UPDATE_GOLDENS") != nullptr;
  if (update) std::filesystem::create_directories(kDir);
  for (const auto& [name, bytes] : outputs) {
    const std::string path = std::string(kDir) + name;
    if (update) {
      std::ofstream(path, std::ios::binary) << bytes;
      std::printf("# wrote %s (%zu bytes)\n", path.c_str(), bytes.size());
    }
    const std::string golden = readFile(path);
    const bool same = golden == bytes;
    expect(same, (name + ": the same bytes as the golden").c_str());
    if (!same) std::printf("#   %s %s\n", name.c_str(), firstDiff(golden, bytes).c_str());
  }
  return finish();
}
