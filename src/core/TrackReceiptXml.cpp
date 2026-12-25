// Gridline - J-219: the Track Receipt spreadsheet (SpreadsheetML 2003: Excel
// and LibreOffice open it). Sheets: Licences, Usage, Areas (with markers), Release, Splits.
#include <cmath>
#include <cstdio>
#include "ReceiptSnapshot.h"
#include "TrackReceipt.h"

namespace gl::receipt {

namespace {
// The first sheet; the Splits formulas address it by this name (a test checks every reference).
constexpr const char* kLicencesSheet = "Licences";

std::string esc(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); ++i) {
    const auto c = static_cast<unsigned char>(s[i]);
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      case '\n': o += "&#10;"; break;
      default:
        if (c < 0x20 && c != '\t') break;  // not allowed in XML 1.0
        o += static_cast<char>(c);
    }
  }
  return o;
}

std::string numText(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.10g", v);
  return b;
}

struct Sheet {
  std::string xml;
  int at = 0;  // K-321k: the next cell's column (1-based; 0 = after the last)
  std::string index() {
    const std::string i = at > 0 ? " ss:Index=\"" + std::to_string(at) + "\"" : std::string();
    at = 0;
    return i;
  }
  void begin(const std::string& name, const std::vector<int>& widths) {
    xml += " <Worksheet ss:Name=\"" + esc(name) + "\">\n  <Table>\n";
    for (int w : widths) xml += "   <Column ss:Width=\"" + std::to_string(w) + "\"/>\n";
  }
  void row() { xml += "   <Row>\n"; }
  void endRow() { xml += "   </Row>\n"; }
  void str(const std::string& v, const char* style = nullptr) {
    xml += "    <Cell" + index() + std::string(style ? std::string(" ss:StyleID=\"") + style + "\"" : "") + "><Data ss:Type=\"String\">" + esc(v) +
           "</Data></Cell>\n";
  }
  void num(double v, const char* style = "n1") {
    xml += "    <Cell" + index() + " ss:StyleID=\"" + std::string(style) + "\"><Data ss:Type=\"Number\">" + numText(v) + "</Data></Cell>\n";
  }
  void formula(const std::string& f, double cached, const char* style = "n1") {
    xml += "    <Cell ss:StyleID=\"" + std::string(style) + "\" ss:Formula=\"" + esc(f) + "\"><Data ss:Type=\"Number\">" + numText(cached) +
           "</Data></Cell>\n";
  }
  void empty(const char* style = "fill") { xml += "    <Cell" + index() + " ss:StyleID=\"" + std::string(style) + "\"/>\n"; }
  void end() { xml += "  </Table>\n </Worksheet>\n"; }
};

std::string originalText(const SongRow& s) {
  std::string t;
  for (const Timeline& tl : s.timelines) {
    std::string p;
    for (const RangeFrom& rf : tl.parts) {
      p += (p.empty() ? "" : ", ") + timeText(rf.r.a) + "-" + timeText(rf.r.b) + " (" + secondsText(rf.r.b - rf.r.a) + " s";
      if (rf.estimated) p += ", not measured";
      p += ")";
    }
    if (p.empty()) continue;
    if (tl.part > 0) p = "Part " + std::to_string(tl.part) + ": " + p;
    if (tl.part < 0) p = "Derived, part unknown: " + p;
    t += (t.empty() ? "" : "; ") + p;
  }
  return t;
}

}  // namespace

std::string areaName(const Area& a, size_t index) {
  if (!a.name.empty()) return a.name;
  return a.beforeFirst ? std::string("Before the first marker") : "Area " + std::to_string(index + 1);
}

std::string areaBars(const Area& a) {
  return a.bar1 > a.bar0 ? "bars " + std::to_string(a.bar0) + "-" + std::to_string(a.bar1) : "bar " + std::to_string(a.bar0);
}

std::vector<UsageLine> usageLines(const Report& r) {
  std::vector<UsageLine> out;
  for (const FileRow& f : r.files) {
    std::string songTitle = "-";
    for (const SongRow& s : r.songs)
      if (s.key == f.song && f.ticked) songTitle = s.title;
    auto useRow = [&](const Use* u) {
      UsageLine l;
      l.song = songTitle;
      l.file = f.name;
      l.stem = f.info.stem;
      l.where = u ? u->where : "-";
      if (u && u->bar0 > 0) l.bars = std::to_string(static_cast<int>(u->bar0)) + "-" + std::to_string(static_cast<int>(u->bar1));
      Ranges fr = u ? unite(u->ranges) : Ranges{};
      const bool est = u && u->estimated && !f.manual;
      l.filePart = u && u->muted ? "" : est ? "whole file (not measured)" : rangesText(fr);
      if (f.derived && !(u && u->muted)) {
        // FileIn chains are not in the report: the mapped part is in the Licences sheet.
        l.originalPart = f.unknownRange ? "unknown (" + f.originNote + ")" : f.originNote;
      } else if (!(u && u->muted) && !est) {
        l.originalPart = rangesText(fr);
      }
      l.starts = u ? u->plays : 0;
      l.counted = !f.ticked ? "no (not ticked)" : !u ? "no (never plays)" : u->muted ? "no (" + (u->note.empty() ? std::string("muted") : u->note) + ")"
                  : est ? "yes, estimated: edit in Track Receipt" : "yes";
      out.push_back(std::move(l));
    };
    for (const Use& u : f.uses) useRow(&u);
    for (const Use& u : f.muted) useRow(&u);
    if (f.uses.empty() && f.muted.empty()) useRow(nullptr);
  }
  return out;
}

std::string spreadsheetXml(const Report& r) { return spreadsheetXml(r, ExportOptions{}); }

std::string spreadsheetXml(const Report& r, const ExportOptions& o) {
  std::string x =
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<?mso-application progid=\"Excel.Sheet\"?>\n"
      "<Workbook xmlns=\"urn:schemas-microsoft-com:office:spreadsheet\" xmlns:o=\"urn:schemas-microsoft-com:office:office\" "
      "xmlns:x=\"urn:schemas-microsoft-com:office:excel\" xmlns:ss=\"urn:schemas-microsoft-com:office:spreadsheet\" "
      "xmlns:html=\"http://www.w3.org/TR/REC-html40\">\n"
      " <DocumentProperties xmlns=\"urn:schemas-microsoft-com:office:office\"><Title>" +
      esc((r.project.empty() ? std::string("Untitled") : r.project) + " Track Receipt") +
      "</Title><Author>Gridline</Author></DocumentProperties>\n"
      " <Styles>\n"
      "  <Style ss:ID=\"Default\" ss:Name=\"Normal\"><Font ss:FontName=\"Arial\" ss:Size=\"10\"/></Style>\n"
      "  <Style ss:ID=\"title\"><Font ss:FontName=\"Arial\" ss:Size=\"14\" ss:Bold=\"1\"/></Style>\n"
      "  <Style ss:ID=\"h\"><Font ss:FontName=\"Arial\" ss:Size=\"10\" ss:Bold=\"1\" ss:Color=\"#FFFFFF\"/>"
      "<Interior ss:Color=\"#262C30\" ss:Pattern=\"Solid\"/></Style>\n"
      "  <Style ss:ID=\"note\"><Font ss:FontName=\"Arial\" ss:Size=\"9\" ss:Italic=\"1\" ss:Color=\"#5D676C\"/></Style>\n"
      "  <Style ss:ID=\"warn\"><Font ss:FontName=\"Arial\" ss:Size=\"10\" ss:Bold=\"1\" ss:Color=\"#D9443F\"/></Style>\n"
      "  <Style ss:ID=\"n1\"><NumberFormat ss:Format=\"0.0\"/></Style>\n"
      "  <Style ss:ID=\"n0\"><NumberFormat ss:Format=\"0\"/></Style>\n"
      "  <Style ss:ID=\"pct\"><NumberFormat ss:Format=\"0.00\"/></Style>\n"
      "  <Style ss:ID=\"fill\"><Interior ss:Color=\"#FFF4E8\" ss:Pattern=\"Solid\"/></Style>\n"
      "  <Style ss:ID=\"fillpct\"><Interior ss:Color=\"#FFF4E8\" ss:Pattern=\"Solid\"/><NumberFormat ss:Format=\"0.00\"/></Style>\n"
      " </Styles>\n";
  // ---- Licences
  Sheet L;
  std::vector<int> widths = {130, 170, 150, 70, 80, 60, 300, 70, 70, 70, 160, 220, 90, 300, 70, 140, 90, 120, 110};
  if (o.detail) widths.insert(widths.end(), {80, 70, 100, 130, 110, 110, 70, 50, 200, 80});  // K-321k: appended
  L.begin(kLicencesSheet, widths);
  // K-321k: the format at the end of the title row, so no cell a reader addresses by position moves.
  L.row(), L.str("Track Receipt: " + (r.project.empty() ? std::string("Untitled") : r.project), "title");
  L.str("Format " + std::to_string(kReceiptFormat), "note"), L.endRow();
  L.row(), L.str("A helper, not legal advice. Check the figures against your licence on Tracklib.", "note"), L.endRow();
  L.row(), L.endRow();
  L.row();
  for (const char* h : {"Artist", "Title", "Stems used", "Seconds used", "Tier to choose (s)", "Over 60 s", "Parts used (original)",
                        "Category", "Share %", "Fee", "Rights holders", "Notes", "Licence (song page)", "Song page", "Release year",
                        "Genres", "Key", "Label", "Region"})
    L.str(h, "h");
  if (o.detail)
    for (const char* h : {"Plays in song (s)", "Heard (s)", "Licence based on", "Source", "Pitch", "Speed", "Reversed %", "Chops", "Effects",
                          "Recognisable"})
      L.str(h, "h");
  L.endRow();
  const int firstSongRow = 5;  // 1-based row of the first song
  std::vector<int> songRowOf;
  int rowNo = firstSongRow;
  for (const SongRow& s : r.songs) {
    L.row();
    L.str(s.artist);
    L.str(s.title);
    std::string stems;
    for (const auto& st : s.stems) stems += (stems.empty() ? "" : ", ") + st;
    L.str(stems);
    L.num(s.seconds);
    if (s.seconds > 0 && !s.over) L.num(s.tier, "n0");
    else L.str(s.seconds <= 0 ? "not played" : "none");
    s.over ? L.str("YES", "warn") : L.str("no");
    L.str(originalText(s));
    s.fields.category.empty() ? L.empty() : L.str(s.fields.category, "fill");
    s.share >= 0 ? L.num(s.share, "fillpct") : L.empty();
    s.fields.fee.empty() ? L.empty() : L.str(s.fields.fee, "fill");
    s.fields.holders.empty() ? L.empty() : L.str(s.fields.holders, "fill");
    std::string notes;
    if (s.fields.categoryFrom == "online" && !s.fields.category.empty()) notes = "Category from the Tracklib song page.";
    for (const auto& w : s.warnings) notes += (notes.empty() ? "" : " ") + w;
    L.str(notes);
    // What the song page says (read while calculating; "not found" when there is none).
    const OnlineInfo& on = s.fields.online;
    if (on.state == "found") {
      L.str(on.licence), L.str(on.url), L.str(on.year), L.str(on.genres), L.str(on.key), L.str(on.label), L.str(on.region);
    } else if (on.state == "missing") {
      L.str("not found");
    }
    if (o.detail) {  // K-321k: from column 20, wherever the row's own cells end
      const DetailCells c = detailCells(r, s);
      L.at = 20;
      c.plays >= 0 ? L.num(c.plays) : L.str("");
      c.heard >= 0 ? L.num(c.heard) : L.str("");
      L.str(c.basis), L.str(c.source), L.str(c.pitch), L.str(c.speed);
      c.reversed >= 0 ? L.num(c.reversed, "n0") : L.str("");
      c.chops >= 0 ? L.num(c.chops, "n0") : L.str("");
      L.str(c.effects);
      c.recognisable >= 0 ? L.num(c.recognisable, "n0") : L.str("");
    }
    L.endRow();
    songRowOf.push_back(rowNo++);
  }
  L.end();
  // ---- Usage
  Sheet U;
  U.begin("Usage", {150, 230, 110, 230, 70, 200, 200, 50, 160});
  U.row();
  for (const char* h : {"Song", "File", "Stem", "Where in the project", "Bars", "Part of the file", "Part of the original", "Starts", "Counted"})
    U.str(h, "h");
  U.endRow();
  for (const UsageLine& l : usageLines(r)) {
    U.row();
    U.str(l.song), U.str(l.file), U.str(l.stem), U.str(l.where), U.str(l.bars), U.str(l.filePart), U.str(l.originalPart);
    if (l.starts > 0) U.num(static_cast<double>(l.starts), "n0");
    else U.str("");
    U.str(l.counted);
    U.endRow();
  }
  U.end();
  // ---- K-321k: Not measured, Changes (with the detail only)
  Sheet N, C;
  if (o.detail) {
    N.begin("Not measured", {150, 230, 260, 80, 80, 80, 110, 200});
    N.row(), N.str("Not measured", "title"), N.endRow();
    N.row(), N.str("Uses inside a plugin Gridline cannot measure. Each counts as the whole file until you enter the parts or the length it uses.", "note"),
        N.endRow();
    N.row(), N.endRow();
    N.row();
    for (const char* h : {"Song", "File", "Where in the project", "Notes played", "Note seconds", "At most (s)", "Stand-in for", "Entered"}) N.str(h, "h");
    N.endRow();
    const auto lines = notMeasuredLines(r);
    if (lines.empty()) N.row(), N.str("Every use is measured."), N.endRow();
    for (const NotMeasuredLine& l : lines) {
      N.row(), N.str(l.song), N.str(l.file), N.str(l.where);
      N.num(l.notes, "n0"), N.num(l.noteSeconds);
      l.atMost > 0 ? N.num(l.atMost) : N.str("");
      N.str(l.standIn), N.str(l.entered);
      N.endRow();
    }
    N.end();
    if (o.changes) {
      C.begin("Changes", {110, 220, 150, 200, 200});
      C.row(), C.str("Changes since " + (o.changesFrom.empty() ? std::string("the version compared with") : o.changesFrom), "title"), C.endRow();
      C.row(), C.str("What changed from the version compared with (before) to these figures (after).", "note"), C.endRow();
      C.row(), C.endRow();
      C.row();
      for (const char* h : {"Change", "Song or file", "What", "Before", "After"}) C.str(h, "h");
      C.endRow();
      const auto lines = changeLines(*o.changes);
      if (lines.empty()) C.row(), C.str("Nothing has changed."), C.endRow();
      for (const ChangeLine& l : lines) C.row(), C.str(l.change), C.str(l.item), C.str(l.what), C.str(l.before), C.str(l.after), C.endRow();
      C.end();
    }
  }
  // ---- Areas: each marker area licensed on its own (the same sample in two areas counts in each)
  Sheet A;
  if (!r.areas.empty()) {
    A.begin("Areas", {150, 70, 60, 60, 200, 260, 80, 80, 80, 260});
    A.row(), A.str("By marker area", "title"), A.endRow();
    A.row(), A.str("What each marker area uses of each original, counted as if the area were a song of its own.", "note"), A.endRow();
    A.row(), A.endRow();
    A.row();
    for (const char* h : {"Area", "Bars", "From", "To", "Song", "File", "Seconds used", "Tier to choose (s)", "Sounds for (s)", "Notes"})
      A.str(h, "h");
    A.endRow();
    for (size_t k = 0; k < r.areas.size(); ++k) {
      const AreaRow& ar = r.areas[k];
      const std::string name = areaName(ar.area, k), bars = areaBars(ar.area);
      if (ar.songs.empty()) {
        A.row(), A.str(name), A.str(bars), A.str(timeText(ar.area.a)), A.str(timeText(ar.area.b)), A.str("-"), A.str("");
        A.str(""), A.str(""), A.str(""), A.str("No licensed sample is used here"), A.endRow();
      }
      for (const AreaSong& as : ar.songs) {
        A.row(), A.str(name), A.str(bars), A.str(timeText(ar.area.a)), A.str(timeText(ar.area.b));
        A.str(as.artist.empty() ? as.title : as.artist + " - " + as.title);
        A.str("");
        A.num(as.seconds);
        if (!as.over) A.num(as.tier, "n0");
        else A.str("none");
        A.num(as.playSeconds);
        std::string note = as.over ? "More than 60 s of this song is used in this area." : "";
        if (as.rough) note += std::string(note.empty() ? "" : " ") + "Some of it may play in more than one area: counted in each.";
        if (as.estimated) note += std::string(note.empty() ? "" : " ") + "Not measured: whole file.";
        note.empty() ? A.str("") : A.str(note, as.over ? "warn" : nullptr);
        A.endRow();
        for (const AreaFile& f : as.files) {
          A.row(), A.str(name), A.str(bars), A.str(timeText(ar.area.a)), A.str(timeText(ar.area.b));
          A.str(as.title), A.str(f.name), A.num(f.seconds), A.str(""), A.num(f.playSeconds), A.str("seconds of this file"), A.endRow();
        }
      }
    }
    A.end();
  }
  // ---- Release
  Sheet R;
  R.begin("Release", {170, 320});
  R.row(), R.str("Your release", "title"), R.endRow();
  R.row(), R.str("Field", "h"), R.str("Value", "h"), R.endRow();
  const Release& rel = r.saved.release;
  const std::pair<const char*, std::string> rows[] = {{"Song title", rel.title},     {"Performer / artist", rel.performer},
                                                      {"Licensee", rel.licensee},    {"ISRC", rel.isrc},
                                                      {"Release date", rel.date},    {"Distributor", rel.distributor}};
  for (const auto& [k, v] : rows) {
    R.row(), R.str(k);
    v.empty() ? R.empty() : R.str(v, "fill");
    R.endRow();
  }
  R.row(), R.str("Reference copy"), R.str("MP3, at most 10 MB"), R.endRow();
  R.row(), R.endRow();
  R.row(), R.str("Report master revenue to Tracklib at least every 6 months.", "note"), R.endRow();
  const auto dates = reportDates(rel.date, 6);
  for (size_t i = 0; i < dates.size(); ++i) R.row(), R.str("Report by (" + std::to_string(i + 1) + ")"), R.str(dates[i]), R.endRow();
  R.row(), R.str("Beat sales and leases: each buyer needs a licence of their own.", "note"), R.endRow();
  R.end();
  // ---- Splits
  Sheet S;
  S.begin("Splits", {220, 110, 220});
  S.row(), S.str("Splits (master and publishing)", "title"), S.endRow();
  S.row(), S.str("The share of each licence applies to the master and to the publishing. Type shares in the Licences sheet.", "note"),
      S.endRow();
  S.row(), S.endRow();
  for (int table = 0; table < 2; ++table) {
    S.row(), S.str(table == 0 ? "Master" : "Publishing (PRO registration)", "h"), S.str("Share %", "h"), S.str("Rights holders", "h"), S.endRow();
    // rows referencing Licences!Share% (column 9)
    std::string sum;
    for (size_t i = 0; i < r.songs.size(); ++i) {
      const SongRow& s = r.songs[i];
      if (s.seconds <= 0) continue;
      S.row();
      S.str(s.title + (s.artist.empty() ? "" : " (" + s.artist + ")"));
      const std::string ref = std::string(kLicencesSheet) + "!R" + std::to_string(songRowOf[i]) + "C9";
      S.formula("=" + ref, std::max(0.0, s.share), "pct");
      s.fields.holders.empty() ? S.empty() : S.str(s.fields.holders, "fill");
      S.endRow();
      sum += (sum.empty() ? "" : "+") + ref;
    }
    S.row(), S.str("Total to sample rightsholders");
    S.formula(sum.empty() ? "=0" : "=" + sum, r.totalShare, "pct");
    S.endRow();
    S.row(), S.str(table == 0 ? "Yours (you / your label)" : "Your writers (100 minus the samples)");
    S.formula(sum.empty() ? "=100" : "=100-(" + sum + ")", std::max(0.0, 100.0 - r.totalShare), "pct");
    S.endRow();
    S.row(), S.endRow();
  }
  S.row(), S.str("Your writers and publishers", "h"), S.str("Share of yours %", "h"), S.str("Role / PRO / IPI", "h"), S.endRow();
  const size_t nw = std::max<size_t>(r.saved.writers.size(), 4);
  for (size_t i = 0; i < nw; ++i) {
    S.row();
    if (i < r.saved.writers.size()) {
      const Writer& w = r.saved.writers[i];
      S.str(w.name, "fill");
      const double v = parseShare(w.share);
      v >= 0 ? S.num(v, "fillpct") : S.empty();
      S.str(w.role + (w.pro.empty() ? "" : " / " + w.pro) + (w.ipi.empty() ? "" : " / " + w.ipi), "fill");
    } else {
      S.empty(), S.empty(), S.empty();
    }
    S.endRow();
  }
  S.row(), S.str("Tracklib registers each sample on its side (for example 90 / 10), listing only your writers and publishers.", "note"),
      S.endRow();
  S.end();
  x += L.xml + U.xml + N.xml + C.xml + A.xml + R.xml + S.xml + "</Workbook>\n";
  return x;
}

}  // namespace gl::receipt
