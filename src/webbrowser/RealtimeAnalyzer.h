// Gridline: consumes a copy of the browser's audio and periodically estimates
// its tempo and key for the panel's readout. The audio thread only writes into
// the shared ring; this class runs on its own thread and never touches the
// audio callback. Ported from BrowserVST3 (Source/Plugin/RealtimeAnalyzer).
#pragma once

#include "MusicAnalysis.h"
#include "common/SharedAudio.h"

#include <atomic>
#include <mutex>
#include <thread>

namespace gl::web {

class RealtimeAnalyzer {
 public:
  explicit RealtimeAnalyzer(SharedAudio& ring);
  ~RealtimeAnalyzer();
  RealtimeAnalyzer(const RealtimeAnalyzer&) = delete;
  RealtimeAnalyzer& operator=(const RealtimeAnalyzer&) = delete;

  void start();
  void stop();

  void setSampleRate(double sampleRate) noexcept;
  MusicAnalysisResult getLatest() const;

 private:
  void run();

  AudioRingConsumer consumer_;
  std::atomic<double> sampleRate_{48000.0};
  std::atomic<bool> running_{false};
  std::thread thread_;

  mutable std::mutex resultMutex_;
  MusicAnalysisResult latest_;
};

}  // namespace gl::web
