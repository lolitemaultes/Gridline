// Gridline - K-321k: how each sample is used, as the exports write it (the spreadsheet, the CSV and the
// PDF share these rows, so the three say the same). English, as all of an export's text.
#include <cmath>
#include <cstdio>
#include <set>
#include "ReceiptEntered.h"
#include "ReceiptSnapshot.h"
#include "TrackReceipt.h"

namespace gl::receipt {

namespace {

std::string fmt(const char* f, double a, double b = 0) {
  char t[64];
  std::snprintf(t, sizeof t, f, a, b);
  return t;
}

std::string msSeconds(int64_t ms) { return secondsText(static_cast<double>(ms) / 1000.0) + " s"; }

std::string tierWords(const SnapSong& s) {
  if (s.over) return "Over 60 s: not licensable";
  if (s.usedMs <= 0) return "Not played";
  return "Up to " + std::to_string(s.tier) + " s";
}

}  // namespace

DetailCells detailCells(const Report& r, const SongRow& s) {
  DetailCells c;
  if (s.playSeconds > 0) c.plays = s.playSeconds;
  c.playsPartial = s.playPartial;
  if (s.heardSeconds >= 0) c.heard = s.heardSeconds;
  if (s.heardSeconds >= 0 || s.heardBasis) c.basis = s.heardBasis ? "What is heard" : "What is read";
  // How the counted uses of its files are known, in a fixed order.
  bool measured = false, notMeasured = false, entered = false;
  for (const FileRow& f : r.files) {
    if (!f.ticked || f.song != s.key) continue;
    for (const Use& u : f.uses) {
      if (u.source == Use::Source::Measured) measured = true;
      else if (u.source == Use::Source::NotMeasured) notMeasured = true;
      else entered = true;
    }
  }
  for (const auto& [on, word] : {std::pair<bool, const char*>{measured, "Measured"}, {notMeasured, "Not measured"}, {entered, "Entered"}})
    if (on) c.source += (c.source.empty() ? "" : ", ") + std::string(word);
  const Use::Detail& d = s.detail;
  if (d.pitched > 0 && (std::fabs(d.semisMin) >= 0.05 || std::fabs(d.semisMax) >= 0.05))
    c.pitch = std::fabs(d.semisMax - d.semisMin) < 0.05 ? fmt("%+.1f st", d.semisMin) : fmt("%+.1f to %+.1f st", d.semisMin, d.semisMax);
  if (d.speedMax > 0 && (std::fabs(d.speedMin - 1) >= 0.005 || std::fabs(d.speedMax - 1) >= 0.005))
    c.speed = d.speedMax - d.speedMin < 0.005 ? fmt("x%.2f", d.speedMax) : fmt("x%.2f to x%.2f", d.speedMin, d.speedMax);
  if (d.pitched > 0 || d.speedMax > 0) {
    c.reversed = std::round(d.reversed * 100.0);
    c.chops = d.chops;
  }
  for (const std::string& e : d.effects) c.effects += (c.effects.empty() ? "" : ", ") + e;
  c.recognisable = d.recognisable;
  return c;
}

std::vector<NotMeasuredLine> notMeasuredLines(const Report& r) {
  std::vector<NotMeasuredLine> out;
  for (const FileRow& f : r.files) {
    if (!f.ticked) continue;
    const FileFields ff = fileFields(r.saved, f.path, f.hash);
    for (const Use& u : f.uses) {
      if (u.source == Use::Source::Measured) continue;
      NotMeasuredLine l;
      l.song = f.songTitle, l.file = f.name, l.where = u.where, l.standIn = u.hint.standIn;
      l.notes = u.hint.notes, l.noteSeconds = u.hint.noteSeconds, l.atMost = u.hint.upperBound;
      const auto e = ff.uses.find(useKey(u.owner, u.slot));
      if (e != ff.uses.end()) l.entered = e->second;
      else if (!ff.ranges.empty()) l.entered = ff.ranges + " (the whole file's parts)";
      else if (!ff.seconds.empty()) l.entered = ff.seconds + " s (the whole file's length)";
      out.push_back(std::move(l));
    }
  }
  return out;
}

std::vector<ChangeLine> changeLines(const Diff& d) {
  std::vector<ChangeLine> out;
  for (const SongDiff& s : d.songs) {
    const std::string item = s.title.empty() ? s.key : s.title;
    if (s.change == Change::Added) {
      out.push_back({"Added", item, "Seconds used", "", msSeconds(s.b.usedMs) + ", " + tierWords(s.b)});
      continue;
    }
    if (s.change == Change::Removed) {
      out.push_back({"No longer used", item, "Seconds used", msSeconds(s.a.usedMs), ""});
      continue;
    }
    if (s.figure) out.push_back({"Changed", item, "Seconds used", msSeconds(s.a.usedMs), msSeconds(s.b.usedMs)});
    if (s.tier) out.push_back({"Changed", item, "Tier", tierWords(s.a), tierWords(s.b)});
    if (s.share) out.push_back({"Changed", item, "Share", s.a.share.empty() ? "" : s.a.share + " %", s.b.share.empty() ? "" : s.b.share + " %"});
    if (s.category) out.push_back({"Changed", item, "Category", s.a.category, s.b.category});
    if (s.fee) out.push_back({"Changed", item, "Fee", s.a.fee, s.b.fee});
    if (s.basis) out.push_back({"Changed", item, "Licence based on", s.a.basis, s.b.basis});
    for (const SongDiff::Ranges& rg : s.ranges) {
      const std::string part = s.ranges.size() > 1 ? " (part " + std::to_string(rg.part + 1) + ")" : "";
      auto text = [](const std::vector<std::pair<int64_t, int64_t>>& v) {  // (the exports' own range format)
        Ranges rs;
        for (const auto& [a, b] : v) rs.push_back({static_cast<double>(a) / 1000.0, static_cast<double>(b) / 1000.0});
        return rangesText(rs);
      };
      if (!rg.added.empty()) out.push_back({"Changed", item, "Newly used" + part, "", text(rg.added)});
      if (!rg.removed.empty()) out.push_back({"Changed", item, "No longer used" + part, text(rg.removed), ""});
    }
  }
  for (const FileDiff& f : d.files) {
    const char* what = f.change == Change::Added ? "Added" : f.change == Change::Removed ? "Removed" : f.renamed ? "Renamed" : "Moved";
    out.push_back({what, f.name, "File", f.change == Change::Added ? "" : f.before.empty() ? f.name : f.before,
                   f.change == Change::Removed ? "" : f.name});
  }
  return out;
}

}  // namespace gl::receipt
