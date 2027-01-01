// Gridline - K-321k: the Track Receipt as CSV (RFC 4180). UTF-8 with a byte order mark, so Excel
// reads the names right; CRLF rows; a field with a comma, quote or line break is quoted, quotes doubled.
// Sections: the title and format, one row per song and range of its original, then one row per file
// use (the spreadsheet's Usage sheet, from the same usageLines()). Columns are only ever appended.
#include <cstdio>
#include <cstdlib>
#include "ReceiptSnapshot.h"
#include "TrackReceipt.h"

namespace gl::receipt {

namespace {

// A number cell? (so "-3" is a value, "-M-" is text)
bool numeric(const std::string& v) {
  if (v.size() < 2) return false;
  char* end = nullptr;
  std::strtod(v.c_str(), &end);
  return end == v.c_str() + v.size();
}

struct Csv {
  std::string out = "\xEF\xBB\xBF";
  bool first = true;
  void cell(std::string v) {
    // A spreadsheet runs a cell that starts with = + - @ (or a tab / CR) as a formula: keep it text.
    if (!v.empty() && (v[0] == '=' || v[0] == '+' || v[0] == '@' || v[0] == '\t' || v[0] == '\r' || (v[0] == '-' && v.size() > 1 && !numeric(v))))
      v.insert(v.begin(), '\'');
    if (!first) out += ',';
    first = false;
    if (v.find_first_of(",\"\r\n") == std::string::npos) {
      out += v;
      return;
    }
    out += '"';
    for (char c : v) {
      if (c == '"') out += '"';
      out += c;
    }
    out += '"';
  }
  void num(double v, const char* fmt = "%.3f") {
    char b[40];
    std::snprintf(b, sizeof b, fmt, v);
    cell(b);
  }
  void end() { out += "\r\n", first = true; }
};

}  // namespace

std::string csvFileName(const std::string& projectName) {
  return (projectName.empty() ? std::string("Untitled") : projectName) + "_trackreceipt.csv";
}

std::string receiptCsv(const Report& r) { return receiptCsv(r, ExportOptions{}); }

std::string receiptCsv(const Report& r, const ExportOptions& o) {
  Csv c;
  c.cell("Track Receipt"), c.cell(r.project.empty() ? std::string("Untitled") : r.project), c.end();
  c.cell("Format"), c.cell(std::to_string(kReceiptFormat)), c.end();
  c.cell("A helper, not legal advice. Check the figures against your licence on Tracklib."), c.end();
  c.end();
  for (const char* h : {"Artist", "Title", "Part", "From (s)", "To (s)", "Range (s)", "Seconds used", "Tier to choose (s)", "Over 60 s", "Measured"})
    c.cell(h);
  if (o.detail)  // K-321k: appended
    for (const char* h : {"Plays in song (s)", "Heard (s)", "Licence based on", "Source", "Pitch", "Speed", "Reversed %", "Chops", "Effects",
                          "Recognisable"})
      c.cell(h);
  c.end();
  for (const SongRow& s : r.songs) {
    const DetailCells dc = o.detail ? detailCells(r, s) : DetailCells{};
    auto songCells = [&](bool estimated) {
      s.seconds > 0 ? c.num(s.seconds, "%.1f") : c.cell("0.0");
      c.cell(s.seconds <= 0 ? std::string("not played") : s.over ? std::string("none") : std::to_string(s.tier));
      c.cell(s.over ? "yes" : "no");
      c.cell(estimated ? "no" : "yes");
      if (!o.detail) return;
      dc.plays >= 0 ? c.num(dc.plays, "%.1f") : c.cell("");
      dc.heard >= 0 ? c.num(dc.heard, "%.1f") : c.cell("");
      c.cell(dc.basis), c.cell(dc.source), c.cell(dc.pitch), c.cell(dc.speed);
      dc.reversed >= 0 ? c.num(dc.reversed, "%.0f") : c.cell("");
      c.cell(dc.chops >= 0 ? std::to_string(dc.chops) : std::string());
      c.cell(dc.effects);
      c.cell(dc.recognisable >= 0 ? std::to_string(dc.recognisable) : std::string());
    };
    bool any = false;
    for (const Timeline& tl : s.timelines)
      for (const RangeFrom& rf : tl.parts) {
        c.cell(s.artist), c.cell(s.title);
        c.cell(tl.part > 0 ? std::to_string(tl.part) : tl.part < 0 ? std::string("unknown") : std::string());
        c.num(rf.r.a), c.num(rf.r.b), c.num(rf.r.b - rf.r.a);
        songCells(rf.estimated);
        c.end();
        any = true;
      }
    if (!any) {
      c.cell(s.artist), c.cell(s.title), c.cell(""), c.cell(""), c.cell(""), c.cell("");
      songCells(true);  // no part on its timeline: nothing of it is measured
      c.end();
    }
  }
  c.end();
  for (const char* h : {"File", "Song", "Stem", "Where in the project", "Bars", "Part of the file", "Part of the original", "Starts", "Counted"})
    c.cell(h);
  c.end();
  for (const UsageLine& l : usageLines(r)) {
    c.cell(l.file), c.cell(l.song), c.cell(l.stem), c.cell(l.where), c.cell(l.bars), c.cell(l.filePart), c.cell(l.originalPart);
    c.cell(l.starts > 0 ? std::to_string(l.starts) : std::string());
    c.cell(l.counted);
    c.end();
  }
  if (o.detail) {  // K-321k: after the file section, so it stays as it was
    c.end();
    c.cell("Not measured"), c.cell("Uses inside a plugin Gridline cannot measure: each counts as the whole file until the parts or the length are entered."),
        c.end();
    for (const char* h : {"Song", "File", "Where in the project", "Notes played", "Note seconds", "At most (s)", "Stand-in for", "Entered"}) c.cell(h);
    c.end();
    for (const NotMeasuredLine& l : notMeasuredLines(r)) {
      c.cell(l.song), c.cell(l.file), c.cell(l.where), c.cell(std::to_string(l.notes)), c.num(l.noteSeconds, "%.1f");
      l.atMost > 0 ? c.num(l.atMost, "%.1f") : c.cell("");
      c.cell(l.standIn), c.cell(l.entered);
      c.end();
    }
    if (o.changes) {
      c.end();
      c.cell("Changes since " + (o.changesFrom.empty() ? std::string("the version compared with") : o.changesFrom)), c.end();
      for (const char* h : {"Change", "Song or file", "What", "Before", "After"}) c.cell(h);
      c.end();
      for (const ChangeLine& l : changeLines(*o.changes)) c.cell(l.change), c.cell(l.item), c.cell(l.what), c.cell(l.before), c.cell(l.after), c.end();
    }
  }
  return c.out;
}

}  // namespace gl::receipt
