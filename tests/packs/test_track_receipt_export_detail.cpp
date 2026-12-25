// Gridline - K-321k: "Include how each sample is used" in the Track Receipt exports (ExportOptions::detail).
// Off, every export is the same bytes as before (the one-argument writers). On, the spreadsheet and the CSV
// append the detail columns after the old ones (no old cell moves, the Splits formulas still find the
// shares), add the Not measured sheet / section and, with an open comparison, the Changes sheet; the PDF
// says the same in words. Synthetic, made-up artist / title names only.
#include <cstdio>
#include <string>
#include <vector>
#include "../../src/core/ReceiptEntered.h"
#include "../../src/core/ReceiptSnapshot.h"
#include "../../src/core/TrackReceipt.h"
#include "../Check.h"

using namespace gl;
using namespace gl::receipt;

namespace {

void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }

const char* kA = "Neon Harbor-Paper Lanterns-Drums_separated--130.00bpm-Am-[Clearance Required].wav";
const char* kB = "Velvet Static-Glass Orchard-Master--96.00bpm-C-[Clearance Required].wav";

constexpr ObjectId kHosted = 7;

// Two songs: A measured with its detail (pitch, speed, reversed, chops, an effect whose name a spreadsheet
// would run as a formula), B played by a third-party plugin (not measured, 3 notes of 0.5 s, a stand-in).
Report sample(const std::string& entry = {}) {
  Measurement m;
  m.mode = "song";
  m.files = {{std::string("/s/") + kA, 180, true, false, {}}, {std::string("/s/") + kB, 120, true, false, {}}};
  Use a;
  a.file = m.files[0].path, a.where = "Playlist track 2, audio clip", a.ranges = {{10, 12}}, a.plays = 4, a.bar0 = 1, a.bar1 = 8;
  a.measured = true, a.playSeconds = 8;
  a.detail.pitched = 4, a.detail.semisMin = a.detail.semisMax = 2;
  a.detail.speedMin = a.detail.speedMax = 1.25;
  a.detail.reversed = 0.5, a.detail.chops = 3, a.detail.avgRead = 0.5;
  a.detail.effects = {"=Reverb", "Delay"};
  m.uses.push_back(a);
  Use b;
  b.file = m.files[1].path, b.owner = kHosted, b.slot = -1, b.where = "Channel 4 'Pad' (a VST3 instrument)", b.plays = 3;
  b.estimated = true;
  b.hint.notes = 3, b.hint.noteSeconds = 1.5, b.hint.upperBound = 1.5, b.hint.standIn = "Plasma";
  m.uses.push_back(b);
  Saved sv;
  if (!entry.empty()) sv.files[m.files[1].path].uses[useKey(kHosted, -1)] = entry;
  Report r = build(m, sv, "Detail test");
  for (SongRow& s : r.songs)
    if (s.title.find("Paper") != std::string::npos) s.heardSeconds = 1.5;  // as after "Measure what is heard"
  return r;
}

const SongRow* songA(const Report& r) {
  for (const SongRow& s : r.songs)
    if (s.title.find("Paper") != std::string::npos) return &s;
  return nullptr;
}

ExportOptions on(const std::string& date = "2026-12-18") {
  ExportOptions o;
  o.detail = true, o.date = date;
  return o;
}

size_t count(const std::string& t, const std::string& what) {
  size_t n = 0;
  for (size_t p = t.find(what); p != std::string::npos; p = t.find(what, p + what.size())) ++n;
  return n;
}

// The string cells of the n-th <Row> (0-based) of a worksheet, with each cell's column (ss:Index honoured).
std::vector<std::pair<int, std::string>> xmlRow(const std::string& xml, const std::string& sheet, int n) {
  std::vector<std::pair<int, std::string>> out;
  size_t p = xml.find("<Worksheet ss:Name=\"" + sheet + "\">");
  if (p == std::string::npos) return out;
  const size_t endSheet = xml.find("</Worksheet>", p);
  for (int i = 0; i <= n; ++i) {
    p = xml.find("<Row>", p + 1);
    if (p == std::string::npos || p > endSheet) return out;
  }
  const size_t e = xml.find("</Row>", p);
  int col = 0;
  for (size_t c = xml.find("<Cell", p); c != std::string::npos && c < e; c = xml.find("<Cell", c + 5)) {
    const size_t close = xml.find('>', c);
    const std::string tag = xml.substr(c, close - c);
    if (const size_t ix = tag.find("ss:Index=\""); ix != std::string::npos) col = std::stoi(tag.substr(ix + 10)) - 1;
    ++col;
    std::string v;
    if (tag.back() != '/') {
      const size_t d = xml.find("<Data", c), d1 = xml.find('>', d) + 1, d2 = xml.find("</Data>", d1);
      if (d != std::string::npos && d < e) v = xml.substr(d1, d2 - d1);
    }
    out.push_back({col, v});
  }
  return out;
}

std::string at(const std::vector<std::pair<int, std::string>>& row, int col) {
  for (const auto& [c, v] : row)
    if (c == col) return v;
  return "(none)";
}

std::vector<std::string> csvRow(const std::string& csv, const std::string& first) {
  std::vector<std::string> cells;
  size_t p = csv.find("\r\n" + first);
  if (p == std::string::npos) return cells;
  p += 2;
  const size_t e = csv.find("\r\n", p);
  std::string line = csv.substr(p, e - p), f;
  bool q = false;
  for (size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (q) {
      if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') f += '"', ++i;
      else if (c == '"') q = false;
      else f += c;
    } else if (c == '"') {
      q = true;
    } else if (c == ',') {
      cells.push_back(f), f.clear();
    } else {
      f += c;
    }
  }
  cells.push_back(f);
  return cells;
}

void testOffIsUnchanged() {
  const Report r = sample();
  ExportOptions off;
  check(spreadsheetXml(r, off) == spreadsheetXml(r), "off: the spreadsheet is the same bytes as before");
  check(receiptCsv(r, off) == receiptCsv(r), "off: the CSV is the same bytes as before");
  ExportOptions dated;
  dated.date = "2026-12-18";
  const std::string pdf = resultsPdf(r, dated);
  check(pdf.size() > 1000 && resultsPdf(r, off).size() == pdf.size(), "off: the PDF as before (a fixed date only)");
  check(spreadsheetXml(r).find("Plays in song") == std::string::npos && receiptCsv(r).find("Plays in song") == std::string::npos,
        "off: no detail column");
  Diff d;
  d.songs.push_back({});
  ExportOptions changesOnly;
  changesOnly.changes = &d;
  check(spreadsheetXml(r, changesOnly) == spreadsheetXml(r), "off: an open comparison alone adds nothing");
}

void testCells() {
  const Report r = sample();
  const SongRow* s = songA(r);
  check(s != nullptr, "cells: song A");
  if (!s) return;
  const DetailCells c = detailCells(r, *s);
  check(c.plays == 8 && c.heard == 1.5 && c.basis == "What is read", "cells: plays, heard and what the licence is based on");
  check(c.source == "Measured", "cells: how the uses are known");
  check(c.pitch == "+2.0 st" && c.speed == "x1.25", "cells: pitch and speed");
  check(c.reversed == 50 && c.chops == 3 && c.effects == "=Reverb, Delay", "cells: reversed, chops, effects");
  check(c.recognisable == s->detail.recognisable && c.recognisable >= 0, "cells: recognisable as the report scores it");
  for (const SongRow& o : r.songs)
    if (&o != s) {
      const DetailCells b = detailCells(r, o);
      check(b.source == "Not measured" && b.plays < 0 && b.playsPartial && b.pitch.empty() && b.recognisable < 0,
            "cells: the hosted song is not measured, nothing more known");
    }
  const auto nm = notMeasuredLines(r);
  check(nm.size() == 1 && nm[0].notes == 3 && nm[0].noteSeconds == 1.5 && nm[0].atMost == 1.5 && nm[0].standIn == "Plasma" &&
            nm[0].entered.empty(),
        "not measured: the hosted use with its hint");
  const auto nm2 = notMeasuredLines(sample("0:01-0:02"));
  check(nm2.size() == 1 && nm2[0].entered == "0:01-0:02", "not measured: with what is entered for it");
  // The entry of a file by its hash (a project from a package or a collab session).
  Report byHash = sample("0:01-0:02");
  std::map<std::string, FileFields> files;
  for (const auto& [k, f] : byHash.saved.files) files["sha256:" + std::string(64, 'e')] = f;
  for (FileRow& f : byHash.files)
    if (byHash.saved.files.count(f.path)) f.hash = std::string(64, 'e');
  byHash.saved.files = files;
  const auto nm3 = notMeasuredLines(byHash);
  check(nm3.size() == 1 && nm3[0].entered == "0:01-0:02", "not measured: what is entered for a file known by its hash");
}

void testSpreadsheet() {
  const Report r = sample();
  const std::string before = spreadsheetXml(r), x = spreadsheetXml(r, on());
  const auto h0 = xmlRow(before, "Licences", 3), h1 = xmlRow(x, "Licences", 3);
  bool same = h0.size() == 19;
  for (int c = 1; c <= 19; ++c) same = same && at(h0, c) == at(h1, c);
  check(same, "spreadsheet: the 19 old headers stay where they are");
  const char* added[] = {"Plays in song (s)", "Heard (s)", "Licence based on", "Source", "Pitch", "Speed", "Reversed %", "Chops", "Effects",
                         "Recognisable"};
  bool after = true;
  for (int i = 0; i < 10; ++i) after = after && at(h1, 20 + i) == added[i];
  check(after, "spreadsheet: the detail headers appended from column 20");
  // Song rows: the old cells as before, the detail from column 20 (also when the row ends early).
  int found = 0;
  for (int k = 4; k < 4 + static_cast<int>(r.songs.size()); ++k) {
    const auto o = xmlRow(before, "Licences", k), d = xmlRow(x, "Licences", k);
    bool keep = true;
    for (const auto& [c, v] : o) keep = keep && at(d, c) == v;
    check(keep, "spreadsheet: a song row keeps its old cells");
    if (at(d, 2).find("Paper") != std::string::npos) {
      found = 1;
      check(at(d, 20) == "8" && at(d, 21) == "1.5" && at(d, 22) == "What is read" && at(d, 23) == "Measured", "spreadsheet: plays, heard, basis, source");
      check(at(d, 24) == "+2.0 st" && at(d, 25) == "x1.25" && at(d, 26) == "50" && at(d, 27) == "3" && at(d, 28) == "=Reverb, Delay",
            "spreadsheet: pitch, speed, reversed, chops, effects");
      check(at(d, 29) == std::to_string(songA(r)->detail.recognisable), "spreadsheet: recognisable");
    }
  }
  check(found == 1, "spreadsheet: song A's row");
  check(count(x, "<Worksheet ss:Name=\"Not measured\">") == 1, "spreadsheet: a Not measured sheet");
  const auto nm = xmlRow(x, "Not measured", 4);
  check(at(nm, 3).find("VST3") != std::string::npos && at(nm, 4) == "3" && at(nm, 5) == "1.5" && at(nm, 6) == "1.5" && at(nm, 7) == "Plasma",
        "spreadsheet: the not-measured use with its hint");
  // The Splits formulas still point at the share column (9) of the same rows.
  const size_t f0 = before.find("ss:Formula="), f1 = x.find("ss:Formula=");
  check(f0 != std::string::npos && before.substr(f0, 60) == x.substr(f1, 60) && at(h1, 9) == "Share %", "spreadsheet: the formulas still find the shares");
  check(x.find("<Worksheet ss:Name=\"Changes\">") == std::string::npos, "spreadsheet: no Changes sheet without a comparison");
  Diff d;
  SongDiff sd;
  sd.change = Change::Changed, sd.key = "k", sd.title = "Paper Lanterns", sd.figure = true;
  sd.a.usedMs = 2000, sd.b.usedMs = 4500;
  d.songs.push_back(sd);
  FileDiff fd;
  fd.change = Change::Changed, fd.renamed = true, fd.name = "new.wav", fd.before = "old.wav";
  d.files.push_back(fd);
  ExportOptions oc = on();
  oc.changes = &d, oc.changesFrom = "2026-12-17 10:00";
  const std::string xc = spreadsheetXml(r, oc);
  check(count(xc, "<Worksheet ss:Name=\"Changes\">") == 1 && xc.find("2026-12-17 10:00") != std::string::npos, "spreadsheet: a Changes sheet, since when");
  const auto c0 = xmlRow(xc, "Changes", 4), c1 = xmlRow(xc, "Changes", 5);
  check(at(c0, 1) == "Changed" && at(c0, 2) == "Paper Lanterns" && at(c0, 3) == "Seconds used" && at(c0, 4) == "2.0 s" && at(c0, 5) == "4.5 s",
        "spreadsheet: the changed figure, before and after");
  check(at(c1, 1) == "Renamed" && at(c1, 4) == "old.wav" && at(c1, 5) == "new.wav", "spreadsheet: the renamed file");
}

void testCsv() {
  const Report r = sample();
  const std::string before = receiptCsv(r), c = receiptCsv(r, on());
  const auto h0 = csvRow(before, "Artist,"), h1 = csvRow(c, "Artist,");
  bool same = h0.size() == 10 && h1.size() == 20;
  for (size_t i = 0; same && i < h0.size(); ++i) same = h0[i] == h1[i];
  check(same, "csv: the old song columns stay, ten appended");
  check(h1.size() == 20 && h1[10] == "Plays in song (s)" && h1[19] == "Recognisable", "csv: the detail headers");
  const auto a = csvRow(c, "Neon Harbor,");
  check(a.size() == 20 && a[10] == "8.0" && a[11] == "1.5" && a[13] == "Measured" && a[14] == "'+2.0 st" && a[16] == "50",
        "csv: song A's detail (a pitch that starts with + kept as text)");
  check(a.size() == 20 && a[18] == "'=Reverb, Delay", "csv: an effect name that starts like a formula stays text");
  const auto nmh = csvRow(c, "Not measured,");
  check(!nmh.empty(), "csv: a Not measured section");
  const auto nm = csvRow(c, "Velvet Static - Glass Orchard,");
  check(nm.size() >= 7 && nm[3] == "3" && nm[6] == "Plasma", "csv: the not-measured use with its hint");
  // The file section is the same rows as before.
  const size_t u0 = before.find("\r\nFile,"), u1 = c.find("\r\nFile,");
  const size_t e1 = c.find("\r\n\r\n", u1 + 2);
  check(u0 != std::string::npos && u1 != std::string::npos && before.substr(u0) == c.substr(u1, e1 == std::string::npos ? std::string::npos : e1 - u1 + 2),
        "csv: the file section unchanged");
}

void testPdf() {
  const Report r = sample();
  ExportOptions dated;
  dated.date = "2026-12-18";
  const std::string p = resultsPdf(r, on()), off = resultsPdf(r, dated);
  check(p == resultsPdf(r, on()), "pdf: the same bytes every time with a fixed date");
  check(p.find("2026-12-18") != std::string::npos && resultsPdf(r, on("2025-01-02")).find("2025-01-02") != std::string::npos, "pdf: the date given");
  check(p.size() > off.size(), "pdf: longer with the detail");
  for (const char* t : {"How each sample is used", "Plays in the song", "Heard in the mix", "Recognisable", "Not measured"})
    check(p.find(t) != std::string::npos && off.find(std::string("(") + t) == std::string::npos, std::string("pdf: says \"") + t + "\"");
  Diff d;
  SongDiff sd;
  sd.change = Change::Added, sd.key = "k", sd.title = "Paper Lanterns", sd.b.usedMs = 2000, sd.b.tier = 2;
  d.songs.push_back(sd);
  ExportOptions oc = on();
  oc.changes = &d, oc.changesFrom = "2026-12-17 10:00";
  const std::string pc = resultsPdf(r, oc);
  check(pc.find("Changes since 2026-12-17 10:00") != std::string::npos && p.find("Changes since") == std::string::npos, "pdf: a changes page");
}

void testChangeLines() {
  Diff d;
  SongDiff a, b, c;
  a.change = Change::Added, a.title = "One", a.b.usedMs = 1500, a.b.tier = 2;
  b.change = Change::Removed, b.title = "Two", b.a.usedMs = 3000;
  c.change = Change::Changed, c.title = "Three", c.tier = true, c.a.tier = 2, c.a.usedMs = 1000, c.b.tier = 15, c.b.usedMs = 9000;
  c.ranges.push_back({0, {{1000, 2500}}, {}});
  d.songs = {a, b, c};
  const auto l = changeLines(d);
  check(l.size() == 4, "changes: one line each, two for the third");
  if (l.size() != 4) return;
  check(l[0].change == "Added" && l[0].after == "1.5 s, Up to 2 s", "changes: added");
  check(l[1].change == "No longer used" && l[1].before == "3.0 s", "changes: removed");
  check(l[2].what == "Tier" && l[2].before == "Up to 2 s" && l[2].after == "Up to 15 s", "changes: the tier");
  check(l[3].what == "Newly used" && l[3].after == "0:01.0-0:02.5", "changes: newly used parts (in the exports' own range format)");
}

}  // namespace

int main() {
  testOffIsUnchanged();
  testCells();
  testSpreadsheet();
  testCsv();
  testPdf();
  testChangeLines();
  return finish();
}
