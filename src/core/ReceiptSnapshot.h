// Gridline - K-321j (0.8.0): a Track Receipt version, to keep, save and compare. A snapshot is the
// receipt's figures in a canonical form ("receiptSnapshot": 1): the songs (names, the licence figure,
// plays, heard, tier, share, category, fee, basis, the ranges of each timeline), the files (names and
// SHA-256 only, never paths; their song, tick and how their uses are known) and the project's name.
// Times are whole milliseconds, so the JSON is the same bytes on every computer. It is also the JSON
// export ("<project>_trackreceipt.json").
//
// Kept versions live in the project (Saved::snapshots, compact JSON, oldest first): the last 20, at
// most 256 KB in all; past either, the oldest go. Two people keeping a version at the same time both
// append (collab merges the array): versions are told apart by id, and read back deduplicated and in
// date order.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "TrackReceipt.h"

namespace gl::receipt {

struct SnapTimeline {
  int part = 0;                                     // as Timeline::part
  int64_t usedMs = 0;                               // seconds of the original used
  std::vector<std::pair<int64_t, int64_t>> ranges;  // [a, b) in ms of the original
  bool operator==(const SnapTimeline& o) const { return part == o.part && usedMs == o.usedMs && ranges == o.ranges; }
};
struct SnapSong {
  std::string key, artist, title;  // (a file on its own: "file:sha256:<hash>", never its path)
  int64_t usedMs = 0;    // the licence figure (SongRow::seconds)
  int64_t playsMs = 0;   // plays in the song
  int64_t heardMs = -1;  // what is heard (-1: not measured)
  int tier = 0;          // 2 / 15 / 60; 0 = over the limit
  bool over = false;
  std::string share;     // the share in force, "12.5" ("" = none)
  std::string category, fee, basis;
  std::vector<SnapTimeline> timelines;
  bool operator==(const SnapSong& o) const {
    return key == o.key && artist == o.artist && title == o.title && usedMs == o.usedMs && playsMs == o.playsMs && heardMs == o.heardMs &&
           tier == o.tier && over == o.over && share == o.share && category == o.category && fee == o.fee && basis == o.basis &&
           timelines == o.timelines;
  }
};
struct SnapFile {
  std::string name, sha256, song;  // file name, hash ("" = not hashed), song key ("" = none)
  bool ticked = false, derived = false;
  int measured = 0, notMeasured = 0, entered = 0;  // its uses by how they are known
  bool operator==(const SnapFile& o) const {
    return name == o.name && sha256 == o.sha256 && song == o.song && ticked == o.ticked && derived == o.derived && measured == o.measured &&
           notMeasured == o.notMeasured && entered == o.entered;
  }
};
struct Snapshot {
  std::string id;       // 16 hex digits from the content and the date
  std::string date;     // local time, "2026-12-18T15:30:00"
  std::string app;      // the Gridline version that made it
  std::string project;  // the project's name
  std::string mode;     // "song", "patterns"
  std::vector<SnapSong> songs;
  std::vector<SnapFile> files;
  bool operator==(const Snapshot& o) const {
    return id == o.id && date == o.date && app == o.app && project == o.project && mode == o.mode && songs == o.songs && files == o.files;
  }
};

constexpr int kSnapshotVersion = 1;
constexpr size_t kKeepCount = 20;              // versions kept in a project
constexpr size_t kKeepBytes = 256 * 1024;      // their compact JSON in all

// The snapshot of a report, made at `date` by version `app` (empty: this build's).
Snapshot snapshotOf(const Report& r, const std::string& date, const std::string& app = {});
// Compact (as kept in the project) or indented with a final newline (the export); the same snapshot
// always gives the same bytes.
std::string toJson(const Snapshot& s, bool indented = false);
// false (and `err`) when the text is not a snapshot of a version this build reads.
bool fromJson(const std::string& json, Snapshot& out, std::string* err = nullptr);
// "<projectname>_trackreceipt.json"
std::string jsonFileName(const std::string& projectName);
// The local time now as a snapshot date.
std::string nowDate();

// The same figures (songs, files, project, mode), whenever and by whichever version made.
inline bool sameFigures(const Snapshot& a, const Snapshot& b) { return a.songs == b.songs && a.files == b.files && a.project == b.project && a.mode == b.mode; }

// Keeps a version in the project: appended, then the oldest dropped past kKeepCount or kKeepBytes
// (a version that is already kept, by id, is not added twice). Returns how many were dropped.
int keepSnapshot(Saved& s, const Snapshot& snap);
// The kept versions, each once (by id), oldest first (by date, then id); unreadable ones left out.
std::vector<Snapshot> keptSnapshots(const Saved& s);

// What changed from `a` (before) to `b` (after).
enum class Change { Added, Removed, Changed };
struct SongDiff {
  Change change = Change::Changed;
  std::string key, title;  // title as in `b` (as in `a` when removed)
  SnapSong a, b;           // (an empty one on the side it is missing from)
  bool figure = false, tier = false, share = false, category = false, fee = false, basis = false;
  // Parts of the original that are new in `b`, and that `b` no longer uses, per timeline part.
  struct Ranges {
    int part = 0;
    std::vector<std::pair<int64_t, int64_t>> added, removed;
  };
  std::vector<Ranges> ranges;
};
struct FileDiff {
  Change change = Change::Changed;  // Changed: the same file (by hash) under a new name, or moved to another song
  std::string name, before;         // its name now; its name (or song) before
  std::string sha256;
  bool renamed = false, moved = false;
};
struct Diff {
  std::vector<SongDiff> songs;  // in `b`'s order, then the removed ones
  std::vector<FileDiff> files;
  bool empty() const { return songs.empty() && files.empty(); }
};
Diff diff(const Snapshot& a, const Snapshot& b);
// A song's tier crossing (shown in words, not colour only): Up "now over <over> s: tier <tier>",
// Down "now <over> s or less: tier <tier>", Over "now over 60 s: not licensable"; None when the tier
// is the same or the song is added or removed.
struct TierCross {
  enum Kind { None, Up, Down, Over } kind = None;
  int over = 0, tier = 0;
};
TierCross tierCross(const SongDiff& d);
// Ranges in `x` that are not in `y` (both sorted, non-overlapping).
std::vector<std::pair<int64_t, int64_t>> minus(const std::vector<std::pair<int64_t, int64_t>>& x,
                                               const std::vector<std::pair<int64_t, int64_t>>& y);

}  // namespace gl::receipt
