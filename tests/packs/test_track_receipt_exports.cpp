// Gridline - K-321k: Track Receipt exports. The CSV (RFC 4180, UTF-8 with a byte order mark,
// CRLF), and the spreadsheet's format cell: the columns and cells of today's spreadsheet stay where
// they are, so a reader that addresses them by position is not shifted.
// Synthetic, made-up artist / title names only.
#include <cctype>
#include <cstdio>
#include <string>
#include <vector>
#include "../../src/core/TrackReceipt.h"
#include "../Check.h"

using namespace gl;
using namespace gl::receipt;

namespace {

void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }

const char* kA = "Neon Harbor-Paper Lanterns-Drums_separated--130.00bpm-Am-[Clearance Required].wav";
const char* kB = "Neon Harbor-Paper Lanterns-Master--130.00bpm-Am-[Clearance Required].wav";
const char* kC = "Jean-Luc Ferro-World-Wide Sunday-Master--109.00bpm--[Clearance Required] - Part_2.wav";
// A name that a spreadsheet would run as a formula, with a comma, a quote and a line break in it.
const char* kD = "=HYPERLINK(\"x\",\"y\")-Bad, \"Name\"-Master--90.00bpm--[Clearance Required].wav";

Use use(const std::string& file, const std::string& where, Ranges r, int64_t plays = 1) {
  Use u;
  u.file = file;
  u.where = where;
  u.ranges = std::move(r);
  u.plays = plays;
  u.bar0 = 1, u.bar1 = 8;
  return u;
}

Measurement sample(bool odd = true) {
  Measurement m;
  m.mode = "song";
  m.files = {{std::string("/s/") + kA, 180, true, false, {}}, {std::string("/s/") + kB, 180, true, false, {}},
             {std::string("/s/") + kC, 95, true, false, {}}, {"/s/Royalty free kick.wav", 0.4, true, false, {}},
             {std::string("/s/") + kD, 30, true, false, {}}};
  m.uses.push_back(use(m.files[0].path, "Playlist track 2, audio clip", {{10, 12}}, 64));
  m.uses.push_back(use(m.files[1].path, "Channel 3 'Chops' (Sampler)", {{11, 13}, {40, 44}}, 12));
  m.uses.push_back(use(m.files[2].path, "Channel 4 'Keys' (Seltmann)", {{1, 1.5}, {2, 2.25}}, 30));
  m.uses.push_back(use(m.files[3].path, "Channel 1 'Kick' (Sampler)", {{0, 0.4}}, 200));
  if (odd) m.uses.push_back(use(m.files[4].path, "Channel 5 'Odd'\nsecond line (Sampler)", {{3, 4.5}}, 2));
  else m.files.pop_back();
  Use muted = use(m.files[1].path, "Playlist track 9, audio clip", {{100, 110}});
  muted.muted = true;
  muted.note = "muted clip";
  m.uses.push_back(muted);
  return m;
}

// RFC 4180 reader: rows of fields; false on a malformed quote or a bare line feed.
bool parseCsv(const std::string& t, std::vector<std::vector<std::string>>& rows, std::string& why) {
  rows.assign(1, {});
  std::string f;
  bool quoted = false, wasQuoted = false;
  size_t i = 0;
  for (; i < t.size(); ++i) {
    const char c = t[i];
    if (quoted) {
      if (c == '"') {
        if (i + 1 < t.size() && t[i + 1] == '"') f += '"', ++i;
        else quoted = false;
      } else {
        f += c;
      }
      continue;
    }
    if (c == '"') {
      if (!f.empty() || wasQuoted) return why = "a quote inside an unquoted field at " + std::to_string(i), false;
      quoted = wasQuoted = true;
    } else if (c == ',') {
      rows.back().push_back(f), f.clear(), wasQuoted = false;
    } else if (c == '\r') {
      if (i + 1 >= t.size() || t[i + 1] != '\n') return why = "a CR without LF at " + std::to_string(i), false;
      rows.back().push_back(f), f.clear(), wasQuoted = false, ++i;
      rows.emplace_back();
    } else if (c == '\n') {
      return why = "a line feed without CR at " + std::to_string(i), false;
    } else {
      if (wasQuoted) return why = "text after a closing quote at " + std::to_string(i), false;
      f += c;
    }
  }
  if (quoted) return why = "an open quote at the end", false;
  if (!f.empty() || !rows.back().empty()) return why = "the last row has no CRLF", false;
  rows.pop_back();
  return true;
}

// Index of the row whose first field is `s` (-1 = none).
int rowOf(const std::vector<std::vector<std::string>>& rows, const std::string& s) {
  for (size_t i = 0; i < rows.size(); ++i)
    if (!rows[i].empty() && rows[i][0] == s) return static_cast<int>(i);
  return -1;
}

void testCsv() {
  Saved sv;
  sv.songs["Neon Harbor-Paper Lanterns"].share = "10";
  sv.songs["Neon Harbor-Paper Lanterns"].category = "C";
  const Report r = build(sample(), sv, "Night Drive, \"live\"");
  const std::string csv = receiptCsv(r);
  check(csv.size() > 3 && csv.compare(0, 3, "\xEF\xBB\xBF") == 0, "csv: starts with the UTF-8 byte order mark (Excel)");
  std::vector<std::vector<std::string>> rows;
  std::string why;
  const bool ok = parseCsv(csv.size() > 3 ? csv.substr(3) : std::string(), rows, why);
  check(ok, "csv: RFC 4180 (quoted fields, doubled quotes, CRLF rows) " + why);
  if (!ok) return;
  check(!rows.empty() && rows[0].size() == 2 && rows[0][0] == "Track Receipt" && rows[0][1] == "Night Drive, \"live\"",
        "csv: the title row names the project (a comma and quotes kept)");
  const int fmt = rowOf(rows, "Format");
  check(fmt > 0 && rows[static_cast<size_t>(fmt)].size() == 2 && rows[static_cast<size_t>(fmt)][1] == "2", "csv: says its format");
  const int songs = rowOf(rows, "Artist");
  check(songs > 0, "csv: a song section with a header row");
  if (songs < 0) return;
  const std::vector<std::string> songHead = {"Artist", "Title", "Part", "From (s)", "To (s)", "Range (s)", "Seconds used", "Tier to choose (s)",
                                             "Over 60 s", "Measured"};
  check(rows[static_cast<size_t>(songs)] == songHead, "csv: song columns");
  // One row per song and range of its original: Neon Harbor uses 10-13 and 40-44 (stem and master share
  // a timeline), World-Wide Sunday part 2 1-1.5 and 2-2.25, and the formula-like name 3-4.5.
  int neon = 0, sunday = 0, odd = 0;
  size_t i = static_cast<size_t>(songs) + 1;
  for (; i < rows.size() && !rows[i].empty() && !rows[i][0].empty(); ++i) {
    const auto& w = rows[i];
    check(w.size() == songHead.size(), "csv: every song row has every column (row " + std::to_string(i) + ")");
    if (w.size() != songHead.size()) continue;
    if (w[1] == "Paper Lanterns") {
      ++neon;
      check(w[0] == "Neon Harbor" && w[6] == "7.0" && w[7] == "15" && w[8] == "no" && w[9] == "yes", "csv: the song's totals on each of its rows");
      check((w[3] == "10.000" && w[4] == "13.000" && w[5] == "3.000") || (w[3] == "40.000" && w[4] == "44.000" && w[5] == "4.000"),
            "csv: ranges of the original in seconds");
    }
    if (w[1].find("Sunday") != std::string::npos) ++sunday, check(w[2] == "2", "csv: the part of the original");
    if (w[0].find("HYPERLINK") != std::string::npos) {
      ++odd;
      check(w[0][0] == '\'', "csv: a cell that starts like a formula is kept as text");
    }
  }
  check(neon == 2 && sunday == 2 && odd == 1, "csv: one row per song and range (" + std::to_string(neon) + ", " + std::to_string(sunday) + ", " +
                                                  std::to_string(odd) + ")");
  const int files = rowOf(rows, "File");
  check(files > songs, "csv: a file section after the songs");
  if (files < 0) return;
  const std::vector<std::string> fileHead = {"File", "Song", "Stem", "Where in the project", "Bars", "Part of the file", "Part of the original",
                                             "Starts", "Counted"};
  check(rows[static_cast<size_t>(files)] == fileHead, "csv: file columns (as the spreadsheet's Usage sheet)");
  bool mutedRow = false, multiLine = false, kick = false;
  for (size_t k = static_cast<size_t>(files) + 1; k < rows.size(); ++k) {
    const auto& w = rows[k];
    check(w.size() == fileHead.size(), "csv: every file row has every column (row " + std::to_string(k) + ")");
    if (w.size() != fileHead.size()) continue;
    if (w[3] == "Playlist track 9, audio clip") mutedRow = w[8] == "no (muted clip)";
    if (w[3] == "Channel 5 'Odd'\nsecond line (Sampler)") multiLine = true;
    if (w[0] == "Royalty free kick.wav") kick = w[8] == "no (not ticked)" && w[7] == "200";
  }
  check(mutedRow, "csv: a muted use is listed as not counted");
  check(multiLine, "csv: a line break inside a field survives");
  check(kick, "csv: an unticked file is listed as not counted, with its starts");
  check(csvFileName("Night Drive") == "Night Drive_trackreceipt.csv" && csvFileName("") == "Untitled_trackreceipt.csv", "csv: file name");
  // Deterministic: the same report gives the same bytes.
  check(receiptCsv(r) == csv, "csv: the same report writes the same bytes");
  // K-565: one spelling for the reader in all three files: "licence", as in the PDF, the spreadsheet and the window.
  check(csv.find("Check the figures against your licence on Tracklib.") != std::string::npos, "csv: the note says licence");
  check(csv.find("license") == std::string::npos && csv.find("License") == std::string::npos, "csv: no other spelling");
}

// The cells of a <Row>: the text of each <Data>, "" for an empty cell.
std::vector<std::string> cellsOf(const std::string& row) {
  std::vector<std::string> out;
  size_t p = 0;
  while ((p = row.find("<Cell", p)) != std::string::npos) {
    const size_t end = row.find('>', p);
    if (row.compare(end - 1, 1, "/") == 0) {
      out.emplace_back();
      p = end;
      continue;
    }
    const size_t d = row.find("<Data", p), ds = row.find('>', d) + 1, de = row.find("</Data>", ds);
    out.push_back(row.substr(ds, de - ds));
    p = de;
  }
  return out;
}

// The rows of one worksheet.
std::vector<std::vector<std::string>> sheetRows(const std::string& xml, const std::string& name) {
  std::vector<std::vector<std::string>> rows;
  const size_t a = xml.find("<Worksheet ss:Name=\"" + name + "\"");
  if (a == std::string::npos) return rows;
  const size_t b = xml.find("</Worksheet>", a);
  size_t p = a;
  while ((p = xml.find("<Row>", p)) != std::string::npos && p < b) {
    const size_t e = xml.find("</Row>", p);
    rows.push_back(cellsOf(xml.substr(p, e - p)));
    p = e;
  }
  return rows;
}

void testSpreadsheetFormat() {
  const Report r = build(sample(false), Saved{}, "Night Drive");
  const std::string xml = spreadsheetXml(r);
  const auto lic = sheetRows(xml, "Licences");
  check(lic.size() > 4, "xml: a Licences sheet");
  if (lic.size() <= 4) return;
  // Today's places (0.7.9): the title in A1, the note in A2, the headers in row 4, songs from row 5.
  check(!lic[0].empty() && lic[0][0] == "Track Receipt: Night Drive", "xml: the title stays in A1");
  check(lic[0].size() == 2 && lic[0][1] == "Format 2", "xml: the format cell ends the title row (B1)");
  check(lic[1].size() == 1 && lic[1][0].rfind("A helper, not legal advice.", 0) == 0, "xml: the note stays alone in A2");
  const std::vector<std::string> licHead = {"Artist", "Title", "Stems used", "Seconds used", "Tier to choose (s)", "Over 60 s",
                                            "Parts used (original)", "Category", "Share %", "Fee", "Rights holders", "Notes",
                                            "Licence (song page)", "Song page", "Release year", "Genres", "Key", "Label", "Region"};
  check(lic[3].size() >= licHead.size() && std::vector<std::string>(lic[3].begin(), lic[3].begin() + static_cast<long>(licHead.size())) == licHead,
        "xml: the Licences columns stay in place and in order");
  check(!r.songs.empty() && lic[4].size() >= 4 && lic[4][0] == r.songs[0].artist && lic[4][1] == r.songs[0].title, "xml: the first song stays in row 5");
  for (size_t k = 0; k < r.songs.size() && 4 + k < lic.size(); ++k)
    if (r.songs[k].title == "Paper Lanterns") check(lic[4 + k].size() >= 4 && lic[4 + k][3] == "7", "xml: seconds used stay in column D");
  const auto use = sheetRows(xml, "Usage");
  const std::vector<std::string> useHead = {"Song", "File", "Stem", "Where in the project", "Bars", "Part of the file", "Part of the original",
                                            "Starts", "Counted"};
  check(!use.empty() && use[0].size() >= useHead.size() &&
            std::vector<std::string>(use[0].begin(), use[0].begin() + static_cast<long>(useHead.size())) == useHead,
        "xml: the Usage columns stay in place and in order");
  // The Splits formulas address Licences!R<n>C9: the share column did not move.
  check(xml.find("Licences!R5C9") != std::string::npos, "xml: the splits still address the share column of row 5");
}

// Every formula's sheet reference ("<Sheet>!R5C9") names a sheet the spreadsheet has, so a sheet
// renamed without its formulas (or the other way round) cannot slip through.
void testFormulaSheets() {
  const std::string xml = spreadsheetXml(build(sample(false), Saved{}, "Night Drive"));
  std::vector<std::string> sheets;
  for (size_t p = xml.find("<Worksheet ss:Name=\""); p != std::string::npos; p = xml.find("<Worksheet ss:Name=\"", p + 1)) {
    const size_t a = p + 20, b = xml.find('"', a);
    sheets.push_back(xml.substr(a, b - a));
  }
  int refs = 0;
  std::string bad;
  for (size_t p = xml.find("ss:Formula=\""); p != std::string::npos; p = xml.find("ss:Formula=\"", p + 1)) {
    const size_t a = p + 12, b = xml.find('"', a);
    const std::string f = xml.substr(a, b - a);
    for (size_t q = f.find('!'); q != std::string::npos; q = f.find('!', q + 1)) {
      size_t s0 = q;
      while (s0 > 0 && (std::isalnum(static_cast<unsigned char>(f[s0 - 1])) || f[s0 - 1] == '_')) --s0;
      const std::string name = f.substr(s0, q - s0);
      ++refs;
      bool found = false;
      for (const std::string& n : sheets) found = found || n == name;
      if (!found) bad += name + " ";
    }
  }
  if (!bad.empty()) std::printf("# formulas name sheets that are not there: %s\n", bad.c_str());
  check(refs > 0 && bad.empty(), "xml: every formula's sheet reference names one of the spreadsheet's sheets");
}

// K-321k (coordinator 12-18): a song with no part on its timeline (only a use Gridline cannot measure, nothing
// entered) is not measured: its CSV row says Measured "no". The note spells "licence", as the spreadsheet and PDF.
void testCsvMeasuredAndNote() {
  Measurement m;
  m.mode = "song";
  m.files = {{std::string("/s/") + kA, 180, true, false, {}}};
  Use u;
  u.file = m.files[0].path, u.owner = 7, u.slot = -1, u.where = "Channel 4 'Pad' (a VST3 instrument)", u.plays = 3, u.estimated = true;
  m.uses.push_back(u);
  const Report r = build(m, {}, "p");
  bool noParts = !r.songs.empty();
  for (const SongRow& s : r.songs)
    for (const Timeline& t : s.timelines) noParts = noParts && t.parts.empty();
  check(noParts, "csv measured: the song has no part on its timeline");
  std::vector<std::vector<std::string>> rows;
  std::string why;
  const std::string csv = receiptCsv(r);
  parseCsv(csv.substr(3), rows, why);
  const std::vector<std::string>* row = nullptr;
  for (const auto& w : rows)
    if (w.size() == 10 && w[0] == "Neon Harbor") row = &w;
  check(row && (*row)[9] == "no", "csv measured: \"no\" for a song with no part on its timeline");
  check(csv.find("against your licence on Tracklib.") != std::string::npos && csv.find("license") == std::string::npos,
        "csv: the note spells \"licence\" (as the Licences sheet)");
}

}  // namespace

int main() {
  testCsvMeasuredAndNote();
  testCsv();
  testSpreadsheetFormat();
  testFormulaSheets();
  check(rangeText(1.0, 12.0) == "0:01.0\xE2\x80\x93" "0:12.0", "rangeText: one format for a range, an en dash and no spaces");
  return finish();
}
