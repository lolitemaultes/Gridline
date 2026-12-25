// Gridline: K-472 V1, the versions worker. The interface thread only copies the song and posts it;
// one background thread ("gl-versions") turns it into text, writes it into the project's store
// (Versions.h), verifies it, thins the store and keeps the global budget. Nothing here ever runs a
// serialization or a disk write on the interface thread.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "SerialWorker.h"
#include "Song.h"
#include "Versions.h"

namespace gl::versions {

class Keeper {
 public:
  struct Status {
    uint64_t project = 0;       // setProject's serial: which project the rest is about
    std::string storeDir;       // the store versions go to now
    std::string uid;            // its id (changes when a copied project forks)
    std::string parent;         // set once a fork happened
    uint64_t forks = 0;         // counts forks (the app adopts the new id)
    int failures = 0;           // failed version writes in a row (0 after a success)
    int64_t lastFailure = 0;    // UTC seconds
    std::string error;          // the last failure, in words
    bool lowDisk = false;       // the last failure was the free-space floor
    int64_t lastVersionTime = 0;
    std::string lastVersionId;
    uint64_t lastVersionRevision = 0;
    std::string lastLivePath;   // the live copy of this session, once written
    int64_t lastLiveTime = 0;
    uint64_t lastLiveRevision = 0;
    std::string liveError;      // "" while the live copy is written fine
    int64_t storeBytes = -1;    // -1: not measured yet
    int64_t rootBytes = -1;
    uint64_t serial = 0;        // increments on every change (the interface redraws its lists)
  };

  Keeper(std::string root, Limits limits);
  ~Keeper();
  Keeper(const Keeper&) = delete;
  Keeper& operator=(const Keeper&) = delete;

  const std::string& root() const { return root_; }
  void setLimits(const Limits& l);
  Limits limits() const;
  // The project the next versions belong to: its store folder (storeDirFor or sideStoreDir), the
  // manifest facts, its file for the copy check (claimPath, "" = none), and for a project file that
  // carries no id yet its path (indexPath): the id it had before is found by that path (paths.json),
  // else m.uid is recorded for it. A copied project (claim) gets a new id and store. Both happen on
  // the worker; status() then reports the store and id. Returns the serial status().project carries.
  uint64_t setProject(const std::string& storeDir, const Manifest& m, const std::string& claimPath, const std::string& indexPath = {});

  // A version of `song` (copied by the caller) for `r` (r.text is filled from the song on the
  // worker, with the store's id written into it). With `text` given, that text is written as is
  // (the pre-upgrade copy of a file).
  void post(Song song, WriteRequest r, int64_t now);
  void postText(WriteRequest r, int64_t now);
  // The live (crash recovery) copy, written to `path` by writeLiveCopy; `done(ok)` runs on the worker
  // after it. Skipped (false) while the previous one is still being written.
  bool postLive(Song song, std::string path, uint64_t revision, int64_t now, std::function<void(bool ok)> done = nullptr);
  bool liveBusy() const { return s_->liveBusy.load(); }

  // Pin, delete, delete the whole store, and a fresh look at the disk (on the worker).
  void pin(const std::string& id, bool on, int64_t until = 0);
  void remove(const std::string& id);
  // K-472 V8: every version that uses blob `sha` is marked damaged (a read found it missing or changed).
  void markDamaged(const std::string& sha);
  void removeStore();
  void refresh();

  Status status() const;
  std::vector<Version> versions() const;  // the store's versions, oldest first (as last listed)
  // Timed versions may be tried at `now` (UTC seconds): after failures they wait 1, 2, 5, 10 min.
  bool mayTry(int64_t now) const;
  // Waits at most `ms` for every job posted so far.
  bool drain(int ms) { return worker_.drain(ms); }
  size_t pending() const { return worker_.pending(); }

 private:
  // Everything the jobs touch: a job left running on a stuck drive at exit keeps it alive (SerialWorker).
  struct Shared {
    std::string root;
    mutable std::mutex mu;
    Limits limits;
    Status st;
    Manifest man;  // the project's facts, written with the store's first version
    std::vector<Version> list;
    int64_t lastThinAll = 0;
    std::atomic<bool> liveBusy{false};
  };
  static void relist(Shared& s, int64_t now, bool measureRoot);
  static void write(Shared& s, WriteRequest r, int64_t now);
  std::string root_;
  std::shared_ptr<Shared> s_;
  SerialWorker worker_;  // last: destroyed (drained) first
};

}  // namespace gl::versions
