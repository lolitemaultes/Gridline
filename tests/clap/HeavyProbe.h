// What the K-546 heavy CLAP test plugin (GridlineHeavy.clap) saw the host do, exported as
// gridline_heavy_probe(). Counters only (any thread, relaxed).
#pragma once
#include <atomic>
#include <cstdint>

struct GridlineHeavyProbe {
  std::atomic<uint64_t> instances{0}, activations{0};
  std::atomic<int64_t> live{0};  // K-547: instances made and not yet destroyed
  std::atomic<uint64_t> process{0}, frames{0}, sleeps{0};  // process calls, frames, SLEEP answers
  std::atomic<uint64_t> paramEvents{0};                     // parameter events received (process + flush)
  std::atomic<uint64_t> paramCount{0}, paramInfo{0}, paramValue{0}, paramText{0}, flush{0};  // host calls
  std::atomic<uint64_t> guiCreated{0}, timerTicks{0}, redraws{0};                          // interface
  std::atomic<uint64_t> guiShows{0}, guiHides{0};  // K-546: gui show / hide calls (a minimised window: hide, then show)
};
