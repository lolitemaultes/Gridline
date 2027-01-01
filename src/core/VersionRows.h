// Gridline - K-472 V4: the History window's Versions section, its data (core/Versions.h holds the store):
// which icon a version's row shows, where the versions of this session sit on the timeline's scrubber, and the
// "what differs from now" summaries, worked out on a worker thread and kept by version id.
#pragma once
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "Song.h"
#include "Versions.h"

namespace gl::versions {

// Why the version was written (whether it is kept is the row's own toggle, a lock): clock: while you worked (timed,
// autosave); save: saved (or a copied project); shield: before a change (a big change, a restore, a format upgrade);
// flag: by hand; warning: found after a crash.
enum class RowIcon { Clock, Save, Shield, Flag, Warning };

inline RowIcon iconFor(const Version& v, int64_t now) {
  (void)now;
  if (v.reason == kRecovered) return RowIcon::Warning;
  if (v.reason == kManual) return RowIcon::Flag;
  if (v.reason == kBefore || v.reason == kPreRestore || v.reason == kPreUpgrade || v.reason == kCollabLeave) return RowIcon::Shield;
  if (v.reason == kSave || v.reason == kCopied) return RowIcon::Save;
  return RowIcon::Clock;
}

// A version of this session (written at or after `sessionStart`) at its undo position, for the scrubber.
struct Mark {
  size_t undoPos = 0;
  RowIcon icon = RowIcon::Clock;
  std::string id;
};
inline std::vector<Mark> sessionMarks(const std::vector<Version>& v, int64_t sessionStart, size_t historySize, int64_t now) {
  std::vector<Mark> out;
  for (const Version& x : v)
    if (x.good && x.time >= sessionStart && x.undoPos >= 0 && static_cast<size_t>(x.undoPos) <= historySize)
      out.push_back({static_cast<size_t>(x.undoPos), iconFor(x, now), x.id});
  return out;
}

// K-538: what a version's row shows as its last edit: the edit's label, or why the version was kept when there is none
// or it only says the same in other letters ("kept by hand" under "Kept by hand").
inline std::string lastEditText(const std::string& why, const std::string& label) {
  auto lower = [](std::string x) {
    for (char& ch : x) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return x;
  };
  return label.empty() || lower(label) == lower(why) ? why : label;
}

// K-472 V4: one version as a line of words (Settings' recent list, the Tracker's Files list): why it was kept, the last
// edit unless it says the same, and `keptTag` when it is kept (pinned), unless kept by hand already says so.
inline std::string summaryLine(const std::string& why, const std::string& label, bool kept, bool byHand, const std::string& keptTag) {
  auto lower = [](std::string x) {
    for (char& ch : x) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return x;
  };
  std::string out = why;
  if (!label.empty() && lower(label) != lower(why)) out += " \xC2\xB7 " + label;
  if (kept && !byHand) out += " \xC2\xB7 " + keptTag;
  return out;
}

// K-472 V4: the protection glyph (a shield left of the changed dot in Studio's status line, beside the song name in the
// Tracker's header band). Hidden while the project is untouched this session (nothing to protect yet); Failed when the
// last version or recovery copy could not be written; else Protected.
enum class Guard { Hidden, Protected, Failed };
inline Guard guardState(bool touched, int versionFailures, const std::string& liveError) {
  if (versionFailures > 0 || !liveError.empty()) return Guard::Failed;
  return touched ? Guard::Protected : Guard::Hidden;
}

// K-472 V4: the collaborators a restore for everyone replaces the project for, in words: "Sam", "Sam and Kai",
// "Sam, Kai and Ana"; past `most` names the rest are counted ("Sam, Kai, Ana and 2 others"; `others` holds one %d).
inline std::string nameList(const std::vector<std::string>& names, const std::string& andWord, const std::string& others, size_t most = 4) {
  if (names.empty()) return std::string();
  const size_t shown = names.size() > most ? most - 1 : names.size();
  std::string out;
  for (size_t i = 0; i < shown; ++i) {
    if (i > 0) out += i + 1 == names.size() ? " " + andWord + " " : ", ";
    out += names[i];
  }
  if (shown < names.size()) {
    char b[96];
    std::snprintf(b, sizeof b, others.c_str(), static_cast<int>(names.size() - shown));
    out += " " + andWord + " " + b;
  }
  return out;
}

// "What differs from the project now" for each version, computed off the interface thread by `compute`
// (reads the version, history::diffSummary against `current`) and kept by version id. A summary made against an
// older revision is shown until the new one is ready.
class DiffCache {
 public:
  using Compute = std::function<std::string(const std::string& id, const Song& current)>;
  explicit DiffCache(Compute c) : compute_(std::move(c)), worker_([this] { run(); }) {}
  ~DiffCache() {
    {
      std::lock_guard<std::mutex> l(m_);
      stop_ = true;
    }
    cv_.notify_all();
    worker_.join();
  }
  DiffCache(const DiffCache&) = delete;
  DiffCache& operator=(const DiffCache&) = delete;

  // The summary for `id` (empty until the first one is ready). When the one kept is for another revision (or none
  // is), a new one is asked for against `current()` (called only then, for the song copy).
  std::string get(const std::string& id, uint64_t revision, const std::function<std::shared_ptr<const Song>()>& current) {
    std::lock_guard<std::mutex> l(m_);
    Entry& e = cache_[id];
    if (e.revision != revision && e.asked != revision) {
      e.asked = revision;
      if (!snapshot_ || snapRevision_ != revision) snapshot_ = current(), snapRevision_ = revision;
      queue_.push_back({id, revision, snapshot_});
      cv_.notify_one();
    }
    return e.text;
  }
  bool ready(const std::string& id, uint64_t revision) const {
    std::lock_guard<std::mutex> l(m_);
    auto it = cache_.find(id);
    return it != cache_.end() && it->second.revision == revision;
  }
  // Waits at most `ms` for the queue to empty (tests, dev prints).
  void drain(int ms) {
    std::unique_lock<std::mutex> l(m_);
    idle_.wait_for(l, std::chrono::milliseconds(ms), [this] { return queue_.empty() && !busy_; });
  }
  void forget(const std::string& id) {
    std::lock_guard<std::mutex> l(m_);
    cache_.erase(id);
  }

 private:
  struct Entry {
    uint64_t revision = ~uint64_t{0}, asked = ~uint64_t{0};
    std::string text;
  };
  struct Job {
    std::string id;
    uint64_t revision;
    std::shared_ptr<const Song> song;
  };
  void run() {
    std::unique_lock<std::mutex> l(m_);
    for (;;) {
      cv_.wait(l, [this] { return stop_ || !queue_.empty(); });
      if (stop_) return;
      Job j = std::move(queue_.front());
      queue_.pop_front();
      busy_ = true;
      l.unlock();
      std::string text = j.song ? compute_(j.id, *j.song) : std::string();
      l.lock();
      busy_ = false;
      Entry& e = cache_[j.id];
      if (e.revision == ~uint64_t{0} || j.revision >= e.revision) e.revision = j.revision, e.text = std::move(text);  // (never an older answer over a newer one)
      if (queue_.empty()) idle_.notify_all();
    }
  }
  Compute compute_;
  mutable std::mutex m_;
  std::condition_variable cv_, idle_;
  std::deque<Job> queue_;
  std::map<std::string, Entry> cache_;
  std::shared_ptr<const Song> snapshot_;
  uint64_t snapRevision_ = ~uint64_t{0};
  bool stop_ = false, busy_ = false;
  std::thread worker_;  // (last: started once the rest is ready)
};

}  // namespace gl::versions
