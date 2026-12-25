// Gridline - Scribe analysis worker (K-84 phase 1): one background thread that analyses audio in
// the order it was asked for, with progress, cancelling, a small memory cache and an optional disk
// cache of .glpitch files (AnalysisFile.h).
//
// The UI thread calls request() and polls the job (progress, state, result). Asking again for the
// same source and settings returns the job already queued, running or done; a finished analysis
// is kept in memory (the last few) and, with a cache folder, on disk as <key>.glpitch, read back
// by the worker before analysing. Never call any of this from the audio thread.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "MelodicAnalysis.h"

namespace gl {
class SerialWorker;
}

namespace gl::pitch {

class AnalysisJob {
 public:
  enum State : int { Queued = 0, Running, Done, Failed, Cancelled };
  State state() const { return static_cast<State>(state_.load(std::memory_order_acquire)); }
  bool finished() const { return state() >= Done; }
  float progress() const { return progress_.load(std::memory_order_relaxed); }
  void cancel() { cancel_.store(true, std::memory_order_relaxed); }
  // Set once the job is Done.
  std::shared_ptr<const MelodicAnalysis> result() const {
    std::lock_guard<std::mutex> lk(mu_);
    return result_;
  }
  bool fromDisk() const { return fromDisk_.load(std::memory_order_relaxed); }
  const std::string& key() const { return key_; }

 private:
  friend class AnalysisWorker;
  std::string key_, sourceId_;
  std::shared_ptr<const std::vector<float>> mono_;
  double sampleRate_ = 0;
  MelodicSettings settings_;
  uint32_t version_ = kMelodicAnalyserVersion;
  std::atomic<int> state_{Queued};
  std::atomic<float> progress_{0.f};
  std::atomic<bool> cancel_{false}, fromDisk_{false};
  mutable std::mutex mu_;
  std::shared_ptr<const MelodicAnalysis> result_;
};

class AnalysisWorker {
 public:
  // cacheDir: folder for .glpitch files (empty = memory only). memoryEntries: results kept in memory.
  explicit AnalysisWorker(std::string cacheDir = {}, size_t memoryEntries = 8);
  ~AnalysisWorker();
  AnalysisWorker(const AnalysisWorker&) = delete;
  AnalysisWorker& operator=(const AnalysisWorker&) = delete;

  // sourceId: the audio's content hash (or any id that changes when the audio does). version: the analyser
  // (K-470 K1: an old Scribe's analysis is made again with its own version, analyseMelodicVersion); a cached file
  // is used only when that version made it. 0: the newest analyser of the settings' mode (K-470 K6: chords and parts
  // have their own versions, PolyAnalysis.h). A file of the other mode is never used.
  std::shared_ptr<AnalysisJob> request(const std::string& sourceId, std::shared_ptr<const std::vector<float>> mono, double sampleRate,
                                       const MelodicSettings& s, uint32_t version = 0);
  // A finished result in memory, or null. No I/O.
  std::shared_ptr<const MelodicAnalysis> cached(const std::string& sourceId, const MelodicSettings& s, uint32_t version = 0) const;
  void cancelAll();
  // Waits at most ms for every job posted so far.
  bool waitIdle(int ms);
  // Analyses actually computed (not read from a cache): tests.
  int computed() const { return computed_->load(); }
  std::string cachePath(const std::string& key) const;

 private:
  struct Shared;
  std::shared_ptr<Shared> sh_;
  std::shared_ptr<std::atomic<int>> computed_;
  std::unique_ptr<SerialWorker> worker_;
};

}  // namespace gl::pitch
