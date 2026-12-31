// Gridline - K-474 (0.8.0): the paced engine driver. One thread acts as a sound card: every buffer's
// worth of time (frames / sample rate) it asks the engine for a buffer (processInterleaved), on an
// absolute deadline (a sleep, then a short spin), and throws the sound away. No device opens and
// nothing is heard. The engine runs in realtime mode (gate, rest and heavy-task estimate as in the
// app), so the per-callback times, deadline misses and core spread it reports are what a device
// would see, minus the driver's own buffering.
//
// fastForward: no waiting between callbacks (tests: the realtime path as fast as it goes; the
// timing numbers then mean nothing, the output hash does).
//
// Used by `gridline bench --realtime` (src/cli/Bench.cpp) and the K-474 tests. Never in the app.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gl {

class AudioEngine;

struct PacedOptions {
  int frames = 256;            // device buffer
  double sampleRate = 48000;   // must match the engine's
  double seconds = 60;         // measured time after the warm-up
  double warmup = 5;           // callbacks not measured (caches, the gate settling)
  bool fastForward = false;    // no pacing (see above)
  bool realtimePolicy = true;  // the driver thread asks for real-time scheduling, as a device thread has
};

struct PacedResult {
  int frames = 0;
  double sampleRate = 0;
  double periodMs = 0;
  uint64_t callbacks = 0;  // measured (after the warm-up)
  uint64_t misses = 0;     // took longer than the period (a dropout on a device)
  uint64_t nearMisses = 0; // over 80 % of the period (misses not included)
  // Callback time as a share of the period.
  double p50 = 0, p99 = 0, p999 = 0, max = 0, mean = 0;
  // How late the driver woke against its deadline (microseconds): the system's noise, not the engine's.
  double wakeP50Us = 0, wakeP99Us = 0, wakeMaxUs = 0;
  uint64_t serialBlocks = 0, parallelBlocks = 0, workerWakeups = 0;
  double blocksPerCallback = 0;  // engine blocks (a buffer splits at barriers)
  int threads = 0, workers = 0, realtimeWorkers = 0;
  bool driverRealtime = false;
  double audioCpuMs = 0;    // the driver (audio) thread's processor time inside the callbacks (the engine's share on it)
  double driverCpuMs = 0;   // the driver thread's processor time in all (its waiting spin included)
  double processCpuMs = 0;  // the whole process's (driver + workers + the rest)
  double otherCpuMs = 0;    // the process's minus the driver thread's: the pool's workers and the rest
  double wallSec = 0;
  uint64_t hash = 0;        // FNV-1a over every output sample's bits, warm-up included
  std::vector<uint32_t> histogram;  // callback time in 5 % steps of the period, the last bucket >= 200 %
};

// Runs `engine` (program set, transport playing, threads set) on a paced driver thread and waits for
// it. Blocks the calling thread for warmup + seconds.
PacedResult runPaced(AudioEngine& engine, const PacedOptions& o);

// The calling thread's processor time so far, in nanoseconds (0 where unknown).
long long threadCpuNs() noexcept;

}  // namespace gl
