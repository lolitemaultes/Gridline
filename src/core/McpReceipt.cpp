// Gridline - K-321o: Track Receipt for assistants (read-only, plan Q12). The typed fields (category,
// fee, share, entries) stay settable through the song's `trackReceipt` field (patch / set_song).
//   - track_receipt: measures the open project as Calculate does (a job: the song is snapshotted on the
//     calling thread) and returns the receipt as a version (core/ReceiptSnapshot.h: songs, seconds used,
//     plays, heard, tiers, files by name and SHA-256, never paths), its warnings and the kept versions.
//     `heard` also listens to what is heard in the mix (K-321h). Changes nothing.
//   - track_receipt_compare: what changed between two versions (each a kept version's id, or a version as
//     track_receipt returned it). Changes nothing.
//   - track_receipt_export: measures and writes the spreadsheet, the PDF, the CSV or the JSON into the
//     project or export folder; `detail` as "Include how each sample is used", `compare_with` a kept
//     version for the Changes sheet.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include "McpInternal.h"
#include "ReceiptHashes.h"
#include "ReceiptHeard.h"
#include "ReceiptSnapshot.h"
#include "TrackReceipt.h"
#include "engine/TrackReceiptHeard.h"
#include "engine/TrackReceiptPass.h"

namespace gl::mcp::detail {

namespace {

namespace fs = std::filesystem;
using namespace gl::receipt;

std::string projectName(const Environment& env) {
  return env.projectPath.empty() ? std::string("Untitled") : fs::u8path(env.projectPath).stem().u8string();
}

bool wantsHeard(const Saved& sv) {
  for (const auto& [key, f] : sv.songs)
    if (f.basis == "heard") return true;
  return false;
}

// What a job needs: the song as it is now, its saved fields, the project's name.
struct Prepared {
  Song song;
  Saved saved;
  std::string name;
  bool heard = false;
};

std::shared_ptr<Prepared> prepare(Environment& env, const Json& a) {
  auto p = std::make_shared<Prepared>();
  p->song = env.snapshot();
  p->saved = savedFromJson(p->song.trackReceipt);
  p->name = projectName(env);
  p->heard = argBool(a, "heard", false) || wantsHeard(p->saved);
  return p;
}

// Calculate, on the job's thread: what is read, then (with heard) what is heard. "" or why it stopped.
std::string measureReport(const Prepared& p, Job& job, double share, Report& out) {
  PassOptions o;
  o.cancel = &job.cancel;
  o.hashes = &HashCache::shared();  // (files known by their hash, as the window does)
  const double readShare = p.heard ? share * 0.5 : share;
  o.progress = [&job, readShare](double f) { job.progress.store(std::clamp(f, 0.0, 1.0) * readShare); };
  job.setStatus("Measuring which parts of which samples play");
  Measurement m = measure(p.song, o);
  HashCache::shared().save();
  if (m.cancelled || job.cancel.load()) return "cancelled";
  if (p.heard) {
    job.setStatus("Listening to what is heard in the mix");
    HeardOptions ho;
    ho.floorDb = heardFloorDb(p.saved);
    ho.cancel = &job.cancel;
    ho.progress = [&job, readShare, share](double f) { job.progress.store(readShare + std::clamp(f, 0.0, 1.0) * (share - readShare)); };
    measureHeard(p.song, m, build(m, p.saved, p.name), ho);
    if (job.cancel.load()) return "cancelled";
  }
  out = build(m, p.saved, p.name);
  return {};
}

// A string (a kept version's id) or an object (a version).
Json anyP(const std::string& desc) {
  return jobj({{"type", jarr({jstr("string"), jstr("object")})}, {"description", jstr(desc)}});
}

Json parsed(const std::string& text) {
  Json j;
  parse(text, j);
  return j;
}

Json keptJson(const Saved& sv) {
  Json arr = jarr();
  for (const Snapshot& s : keptSnapshots(sv)) arr.array.push_back(jobj({{"id", jstr(s.id)}, {"date", jstr(s.date)}}));
  return arr;
}

// A version from an argument: a kept version's id (16 hex digits) or a version object as track_receipt returns it.
bool versionArg(const Environment& env, const Json& a, const char* k, Snapshot& out, std::string& err) {
  const Json* v = a.find(k);
  if (!v) return err = std::string(k) + ": required", false;
  if (v->is(Json::Type::String)) {
    for (const Snapshot& s : keptSnapshots(savedFromJson(env.snapshot().trackReceipt)))
      if (s.id == v->str) {
        out = s;
        return true;
      }
    err = std::string(k) + ": no kept version has the id \"" + v->str + "\" (track_receipt lists them under kept)";
    return false;
  }
  std::string why;
  if (!v->is(Json::Type::Object) || !fromJson(dump(*v), out, &why))
    return err = std::string(k) + ": not a Track Receipt version" + (why.empty() ? std::string() : " (" + why + ")"), false;
  return true;
}

const char* changeName(Change c) { return c == Change::Added ? "added" : c == Change::Removed ? "removed" : "changed"; }

Json rangesJson(const std::vector<std::pair<int64_t, int64_t>>& v) {
  Json arr = jarr();
  for (const auto& [a, b] : v) arr.array.push_back(jarr({jnum(static_cast<double>(a) / 1000.0), jnum(static_cast<double>(b) / 1000.0)}));
  return arr;
}

Json diffJson(const Diff& d) {
  Json songs = jarr(), files = jarr();
  for (const SongDiff& s : d.songs) {
    Json o = jobj({{"change", jstr(changeName(s.change))}, {"key", jstr(s.key)}, {"title", jstr(s.title)},
                   {"secondsBefore", jnum(static_cast<double>(s.a.usedMs) / 1000.0)}, {"secondsAfter", jnum(static_cast<double>(s.b.usedMs) / 1000.0)},
                   {"tierBefore", jnum(s.a.tier)}, {"tierAfter", jnum(s.b.tier)}});
    Json what = jarr();
    for (const auto& [on, name] : {std::pair<bool, const char*>{s.figure, "seconds"}, {s.tier, "tier"}, {s.share, "share"}, {s.category, "category"},
                                   {s.fee, "fee"}, {s.basis, "basis"}})
      if (on) what.array.push_back(jstr(name));
    o.object["changed"] = what;
    const TierCross t = tierCross(s);
    if (t.kind != TierCross::None)
      o.object["tierCross"] = jstr(t.kind == TierCross::Up     ? "now over " + std::to_string(t.over) + " s: tier " + std::to_string(t.tier)
                                   : t.kind == TierCross::Down ? "now " + std::to_string(t.over) + " s or less: tier " + std::to_string(t.tier)
                                                               : std::string("now over 60 s: not licensable"));
    Json rs = jarr();
    for (const SongDiff::Ranges& r : s.ranges)
      rs.array.push_back(jobj({{"part", jnum(r.part)}, {"newlyUsed", rangesJson(r.added)}, {"noLongerUsed", rangesJson(r.removed)}}));
    o.object["parts"] = rs;
    songs.array.push_back(o);
  }
  for (const FileDiff& f : d.files)
    files.array.push_back(jobj({{"change", jstr(f.change == Change::Changed ? (f.renamed ? "renamed" : "moved") : changeName(f.change))},
                                {"name", jstr(f.name)}, {"before", jstr(f.before)}, {"sha256", jstr(f.sha256)}}));
  return jobj({{"songs", songs}, {"files", files}, {"empty", jbool(d.empty())}});
}

JobWork pReceipt(Environment& env, const Json& a, std::string&) {
  auto p = prepare(env, a);
  return [p](Job& job) {
    Report r;
    const std::string why = measureReport(*p, job, 1.0, r);
    if (!why.empty()) return fail(why);
    const Snapshot snap = snapshotOf(r, nowDate());
    Json warnings = jarr();
    for (const std::string& w : r.warnings) warnings.array.push_back(jstr(w));
    for (const SongRow& s : r.songs)
      for (const std::string& w : s.warnings) warnings.array.push_back(jstr(s.title + ": " + w));
    double secs = 0;
    for (const SongRow& s : r.songs) secs += s.seconds;
    Json data = jobj({{"version", parsed(toJson(snap))}, {"warnings", warnings}, {"kept", keptJson(p->saved)}, {"heard", jbool(p->heard)}});
    return ok(data, std::to_string(r.songs.size()) + " original songs, " + secondsText(secs) + " s used");
  };
}

ToolResult tCompare(Environment& env, const Json& a) {
  Snapshot x, y;
  std::string err;
  if (!versionArg(env, a, "before", x, err) || !versionArg(env, a, "after", y, err)) return fail(err);
  const Diff d = diff(x, y);
  return ok(diffJson(d), d.empty() ? std::string("no changes") : std::to_string(d.songs.size()) + " songs and " + std::to_string(d.files.size()) + " files changed");
}

JobWork pExport(Environment& env, const Json& a, std::string& err) {
  const std::string format = argStr(a, "format");
  const std::string ext = "." + format;
  std::string path;
  auto roots = env.writeRoots();
  if (!env.exportDir.empty() && roots.size() > 1) std::rotate(roots.begin(), roots.begin() + 1, roots.end());  // export folder first
  if (!resolveWritePath(argStr(a, "path"), roots, {ext}, path, err)) return nullptr;
  auto p = prepare(env, a);
  auto base = std::make_shared<Snapshot>();
  const bool compare = has(a, "compare_with");
  if (compare && !versionArg(env, a, "compare_with", *base, err)) return nullptr;
  ExportOptions eo;
  eo.detail = argBool(a, "detail", false);
  if (compare && !eo.detail) {
    err = "compare_with needs detail: true (the Changes sheet comes with the detail)";
    return nullptr;
  }
  return [p, path, format, eo, base, compare](Job& job) {
    Report r;
    const std::string why = measureReport(*p, job, 0.95, r);
    if (!why.empty()) return fail(why);
    job.setStatus("Writing " + fs::u8path(path).filename().u8string());
    ExportOptions o = eo;
    Diff d;
    if (compare) {
      d = diff(*base, snapshotOf(r, nowDate()));
      o.changes = &d, o.changesFrom = base->date;
    }
    const std::string bytes = format == "xml"   ? spreadsheetXml(r, o)
                              : format == "pdf" ? resultsPdf(r, o)
                              : format == "csv" ? receiptCsv(r, o)
                                                : toJson(snapshotOf(r, nowDate()), true);
    std::error_code ec;
    fs::create_directories(fs::u8path(path).parent_path(), ec);
    {
      std::ofstream f(fs::u8path(path), std::ios::binary);
      f << bytes;
      if (!f) return fail("cannot write " + path);
    }
    ToolResult res = ok(jobj({{"path", jstr(path)}, {"format", jstr(format)}, {"detail", jbool(o.detail)}, {"bytes", jnum(static_cast<double>(bytes.size()))}}),
                        "wrote " + fs::u8path(path).filename().u8string());
    res.changed = true;
    return res;
  };
}

}  // namespace

void addReceiptTools(std::vector<Tool>& v) {
  auto add = [&](const char* name, const char* title, const std::string& desc, Json schema, bool readOnly) -> Tool& {
    Tool t;
    t.name = name;
    t.title = title;
    t.description = desc;
    t.inputSchema = std::move(schema);
    t.readOnly = readOnly;
    v.push_back(std::move(t));
    return v.back();
  };
  const Json wait = boolP("Wait for the result (default true). false: return a job number at once and poll get_job");
  const Json heard = boolP("Also listen to what is heard in the mix (slower; on by itself when a song's licence is based on what is heard)");
  add("track_receipt", "Track Receipt: measure",
      "Measures which parts of which original recordings (Tracklib samples) the project uses, as Track Receipt's Calculate does, and "
      "returns it as a version: per song the seconds of the original used (what the licence counts), its tier (2, 15 or 60 s; over 60 s "
      "is not licensable), plays and what is heard, the parts of each timeline, and the files by name and SHA-256. Also its warnings and "
      "the versions kept in the project (ids for track_receipt_compare). Changes nothing. Example: {\"heard\": true}",
      objSchema({{"heard", heard}, {"wait", wait}}), true)
      .prepare = pReceipt;
  add("track_receipt_compare", "Track Receipt: compare versions",
      "What changed between two Track Receipt versions: songs added or no longer used, seconds used, a tier crossed (in words), share, "
      "category, fee and licence basis, the parts of an original newly used or no longer used, and files added, removed, renamed or "
      "moved to another song. Each version is a kept version's id (track_receipt lists them under kept) or a version object as "
      "track_receipt returns it. Changes nothing. Example: {\"before\": \"0123456789abcdef\", \"after\": <track_receipt's version>}",
      objSchema({{"before", anyP("The earlier version: a kept version's id (string) or a version object")},
                 {"after", anyP("The later version: a kept version's id (string) or a version object")}},
                {"before", "after"}),
      true)
      .run = tCompare;
  {
    Tool& t = add("track_receipt_export", "Track Receipt: save as",
                  "Measures and writes the Track Receipt into the export or project folder: the spreadsheet for the licence (xml), the "
                  "results (pdf), a table (csv) or a version to compare with later (json). detail: true adds how each sample is used "
                  "(plays, heard, how each use is known, pitch, speed, effects, uses not measured), as \"Include how each sample is "
                  "used\"; compare_with (a kept version's id) adds what changed since it. Example: "
                  "{\"format\": \"csv\", \"path\": \"receipts/song.csv\", \"detail\": true}",
                  objSchema({{"format", enumP("xml (spreadsheet), pdf, csv or json", {"xml", "pdf", "csv", "json"})},
                             {"path", strP("Output file, relative to the export folder (or the project folder), with the format's extension", 1024)},
                             {"detail", boolP("Include how each sample is used (default false: the licence figures only)")},
                             {"compare_with", strP("With detail: a kept version's id; adds a Changes sheet (page, section)", 64)},
                             {"heard", heard},
                             {"wait", wait}},
                            {"format", "path"}),
                  false);
    t.writesFiles = true;
    t.prepare = pExport;
  }
}

}  // namespace gl::mcp::detail
