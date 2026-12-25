// Gridline CLI — `gridline bench`: load / save / render timings of a project (J-25), and the 0.8.0
// speed baselines (K-471 P0, K-474 M1).
//   gridline bench <project.gridline|.flp|@name> [--threads 1,4] [--repeat 5] [--render-seconds S] [--no-render] [--json out.json]
//     Medians of every stage plus a hash of the rendered audio (bit-exact checks of optimisations:
//     equal hashes = identical output). K-471 stages: a copy of the song, a whole-song edit and a
//     channel edit (time and undo bytes each), a first and a repeated program build, 100 undos and
//     100 redos.
//   gridline bench --make-project <M|L|XL|light|wide|deep|bus> <out> [--samples DIR] [--seed N]
//     Writes a benchmark project (engine/BenchSongs.h) to a file.
//   gridline bench --realtime <project|@name>... [--buffers 64,256] [--threads 1,4,auto,max] [--rates 48000]
//                  [--seconds S] [--warmup S] [--no-rt-policy] [--plugin <GridlineTest.clap>] [--slow-us N] [--json out]
//     @name: @light @wide @deep @bus (engine/BenchSongs.h), @demo (the demo song), @testsong (the engine
//     tests' song), @sandbox (@light with the CLAP test gain in its own process on its tracks; needs
//     --plugin) and @sandbox-slow (the same, each of its blocks taking --slow-us, default 2000); M9: @sandbox-synth(-slow), the test synth in its own process on every instrument channel.
//     K-474 B-1: each project played by the paced driver (engine/PacedDriver.h) for every buffer, thread
//     count and sample rate: callback time against the deadline, misses, core spread. Silent.
//   gridline bench --micro [--plugin <GridlineTest.clap>] [--json out]
//   gridline bench --mod [--repeat N] [--json out]   (K-476 M0, BenchMod.cpp: what modulation costs)
//     K-474 B-3: pool wake latency, task claim cost, delay-line cost.
#include "../core/Platform.h"
#if defined(__APPLE__)
#include <malloc/malloc.h>
#elif defined(__GLIBC__)
#include <malloc.h>
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "core/Json.h"
#include "core/Project.h"
#include "core/Undo.h"
#include "core/Document.h"
#include "core/flp/Flp.h"
#include "engine/AudioEngine.h"
#include "engine/BenchSongs.h"
#include "engine/PacedDriver.h"
#include "engine/Pdc.h"
#include "engine/Program.h"
#include "engine/Render.h"
#include "engine/Sample.h"
#include "engine/WorkerPool.h"
#include "core/Demo.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/PluginScan.h"
#include "../../tests/fixtures/TestSong.h"  // K-474 P-demo: the test song the engine tests play

namespace {

double nowSec() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
double cpuSec() { return gl::platform::cpuSeconds(); }  // whole process (all threads)
double peakRssMb() { return gl::platform::peakRssMb(); }
// Bytes currently allocated on the heap (0 where unsupported).
size_t heapInUse() {
#if defined(__APPLE__)
  malloc_statistics_t st{};
  malloc_zone_statistics(nullptr, &st);
  return st.size_in_use;
#elif defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 33))
  return mallinfo2().uordblks;
#else
  return 0;
#endif
}
long long heapDelta(size_t before) { return static_cast<long long>(heapInUse()) - static_cast<long long>(before); }
double median(std::vector<double> v) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  size_t n = v.size();
  return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}
uint64_t hashAudio(const gl::AudioBuffer& b) {  // FNV-1a over the float bits
  uint64_t h = 1469598103934665603ull;
  for (float v : b.data) {
    uint32_t u;
    std::memcpy(&u, &v, 4);
    for (int k = 0; k < 4; ++k) h = (h ^ ((u >> (8 * k)) & 0xFF)) * 1099511628211ull;
  }
  return h;
}
std::string jsonEscape(const std::string& s) {
  std::string out;
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out;
}
void writeOut(const std::string& path, const std::string& text) {
  std::fputs(text.c_str(), stdout);
  if (path.empty()) return;
  std::ofstream os(path, std::ios::app);
  os << text;
}
bool isFlpPath(const std::string& path) {
  return path.size() > 4 && (path.compare(path.size() - 4, 4, ".flp") == 0 || path.compare(path.size() - 4, 4, ".FLP") == 0);
}
// K-474 P-sandbox: the CLAP test plugin bundle (--plugin) and the slow variant's time per block (--slow-us).
std::string gSandboxPlugin;
int gSlowUs = 2000;
constexpr const char* kSandboxGain = "clap:org.gridline.test.gain";
constexpr const char* kSandboxSynth = "clap:org.gridline.test.synth";

// K-474 P-sandbox: "light" with the CLAP test gain (tests/clap) in its own process on every track that
// has effects (slot 3); "sandbox-slow": each of its blocks takes --slow-us microseconds.
// K-474 M9 P-sandbox-synth: "light" with every instrument channel played by the CLAP test synth in
// its own process instead ("-slow": each of its blocks takes --slow-us microseconds).
bool makeSandboxSong(bool slow, gl::Song& s, std::string& err, bool synth = false) {
  if (gSandboxPlugin.empty()) {
    err = "@sandbox needs --plugin <GridlineTest.clap> (the CLAP test plugin of a build with tests)";
    return false;
  }
  if (!gl::benchsongs::make("light", s, &err)) return false;
  const gl::host::Format* f = gl::host::findFormat("clap");
  const gl::host::ScanResult r = f ? f->scanInProcess(gSandboxPlugin) : gl::host::ScanResult{};
  if (!r.ok) {
    err = "cannot load the test plugin " + gSandboxPlugin;
    return false;
  }
  gl::host::registerScanResult(r);
  gl::host::setChildExecutable(gl::host::selfExecutablePath());
  gl::host::setRunInSandbox(synth ? kSandboxSynth : kSandboxGain, true);
  if (slow) {
    const std::string fault = (synth ? "synth-slow:" : "slow:") + std::to_string(gSlowUs);
#if defined(_WIN32)
    _putenv_s("GRIDLINE_TEST_PLUGIN_FAULT", fault.c_str());
#else
    setenv("GRIDLINE_TEST_PLUGIN_FAULT", fault.c_str(), 1);  // (the plugin's process inherits it)
#endif
  }
  int added = 0;
  if (synth) {
    for (gl::Channel& c : s.channels) {
      if (c.plugin.type.empty()) continue;
      c.plugin = gl::defaultPluginState(kSandboxSynth);
      ++added;
    }
    if (!added) err = "no channel to put the test synth on";
    return added > 0;
  }
  for (size_t i = 1; i < s.mixer.size(); ++i) {
    gl::MixerTrack& t = s.mixer[i];
    if (t.id == s.masterId() || t.slots.size() < 3 || t.slots[0].plugin.type.empty()) continue;
    t.slots[2] = gl::EffectSlot{};
    t.slots[2].plugin = gl::defaultPluginState(kSandboxGain);
    ++added;
  }
  if (!added) err = "no track to put the test plugin on";
  return added > 0;
}

// "@name": a benchmark song made in memory (K-474 also: @sandbox, @sandbox-slow, @demo, @testsong);
// .flp: imported; else a project file.
bool loadAny(const std::string& path, gl::Song& s, std::string& err) {
  if (path == "@sandbox" || path == "@sandbox-slow") return makeSandboxSong(path == "@sandbox-slow", s, err);
  if (path == "@sandbox-synth" || path == "@sandbox-synth-slow") return makeSandboxSong(path == "@sandbox-synth-slow", s, err, true);
  if (path == "@demo") return gl::loadDemoTrack(s, &err);
  if (path == "@testsong") {
    s = gl::makeTestSong();
    return true;
  }
  if (!path.empty() && path[0] == '@') return gl::benchsongs::make(path.substr(1), s, &err);
  if (isFlpPath(path)) {
    gl::flp::Report rep;
    return gl::importFlp(path, s, rep, &err);
  }
  return gl::loadProject(path, s, &err);
}

struct Stage {
  const char* name;
  std::vector<double> wall, cpu;
};

// ---------------------------------------------------------------- --make-project

int makeProjectMain(int argc, char** argv) {
  if (argc < 5) {
    std::fprintf(stderr, "usage: gridline bench --make-project <M|L|XL|light|wide|deep|bus> <out> [--samples DIR] [--seed N]\n");
    return 2;
  }
  const std::string name = argv[3], out = argv[4];
  std::string samples;
  uint32_t seed = 1;
  for (int i = 5; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--samples") && i + 1 < argc) samples = argv[++i];
    else if (!std::strcmp(argv[i], "--seed") && i + 1 < argc) seed = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
  }
  gl::Song s;
  std::string err;
  if (!gl::benchsongs::make(name, s, &err, samples, seed)) {
    std::fprintf(stderr, "error: %s\n", err.c_str());
    return 1;
  }
  if (!gl::saveProject(out, s, &err)) {
    std::fprintf(stderr, "error: %s\n", err.c_str());
    return 1;
  }
  std::printf("{\"project\": \"%s\", \"name\": \"%s\", \"seed\": %u, \"channels\": %zu, \"patterns\": %zu, \"clips\": %zu, "
              "\"notes\": %zu, \"mixer\": %zu, \"automations\": %zu}\n",
              jsonEscape(out).c_str(), name.c_str(), seed, s.channels.size(), s.patterns.size(), s.playlist.size(),
              gl::benchsongs::noteCount(s), s.mixer.size(), s.automations.size());
  return 0;
}

// ---------------------------------------------------------------- --realtime

std::vector<std::string> splitList(const char* v) {
  std::vector<std::string> out;
  std::stringstream ss(v);
  for (std::string t; std::getline(ss, t, ',');)
    if (!t.empty()) out.push_back(t);
  return out;
}

int threadCount(const std::string& t) {
  const int hw = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
  if (t == "auto") return std::clamp(hw / 2, 1, 8);  // App::processingThreads' automatic choice
  if (t == "max") return std::clamp(hw, 1, gl::WorkerPool::kMaxThreads);
  return std::clamp(std::atoi(t.c_str()), 1, gl::WorkerPool::kMaxThreads);
}

int realtimeMain(int argc, char** argv) {
  std::vector<std::string> projects;
  std::vector<int> buffers{64, 256};
  std::vector<std::string> threadNames{"1", "4"};
  std::vector<double> rates{48000};
  double seconds = 60, warmup = 5;  // K-474 M1: 60 s per point after a 5 s warm-up (--seconds, --warmup)
  bool rtPolicy = true;
  int engineMode = 0;  // K-474 M9: 1 before (gate before M6, no early dispatch), 2 M6 lines, 0 M9
  std::string jsonOut;
  for (int i = 3; i < argc; ++i) {
    const char* a = argv[i];
    if (!std::strcmp(a, "--buffers") && i + 1 < argc) {
      buffers.clear();
      for (const auto& b : splitList(argv[++i])) buffers.push_back(std::clamp(std::atoi(b.c_str()), 16, 8192));
    } else if (!std::strcmp(a, "--threads") && i + 1 < argc) {
      threadNames = splitList(argv[++i]);
    } else if (!std::strcmp(a, "--rates") && i + 1 < argc) {
      rates.clear();
      for (const auto& r : splitList(argv[++i])) rates.push_back(std::clamp(std::atof(r.c_str()), 8000.0, 384000.0));
    } else if (!std::strcmp(a, "--seconds") && i + 1 < argc) {
      seconds = std::max(0.1, std::atof(argv[++i]));
    } else if (!std::strcmp(a, "--warmup") && i + 1 < argc) {
      warmup = std::max(0.0, std::atof(argv[++i]));
    } else if (!std::strcmp(a, "--no-rt-policy")) {
      rtPolicy = false;
    } else if (!std::strcmp(a, "--engine") && i + 1 < argc) {  // K-474 M9 A/B: before | m6 | m9 (default)
      const std::string m = argv[++i];
      engineMode = m == "before" ? 1 : m == "m6" ? 2 : 0;
    } else if (!std::strcmp(a, "--plugin") && i + 1 < argc) {  // K-474 P-sandbox
      gSandboxPlugin = argv[++i];
    } else if (!std::strcmp(a, "--slow-us") && i + 1 < argc) {
      gSlowUs = std::clamp(std::atoi(argv[++i]), 0, 1000000);
    } else if (!std::strcmp(a, "--json") && i + 1 < argc) {
      jsonOut = argv[++i];
    } else if (a[0] != '-') {
      projects.push_back(a);
    }
  }
  if (projects.empty()) {
    std::fprintf(stderr, "usage: gridline bench --realtime <project|@light|@wide|@deep|@bus|@demo|@testsong|@sandbox|@sandbox-slow|@sandbox-synth|@sandbox-synth-slow>... "
                         "[--buffers 64,256] [--threads 1,4,auto,max] [--rates 48000] [--seconds S] [--warmup S] [--no-rt-policy] [--engine before|m6|m9] "
                         "[--plugin <GridlineTest.clap>] [--slow-us N] [--json out]\n");
    return 2;
  }
  std::fprintf(stderr, "%-14s %6s %6s %3s %7s %7s %7s %7s %6s %6s %8s %8s\n", "project", "rate", "buffer", "thr", "p50%", "p99%",
               "p99.9%", "max%", "miss", "near", "parallel", "wakeUs99");
  std::string out = "{\"realtime\": [";
  bool first = true;
  int failures = 0;
  for (const auto& path : projects) {
    gl::Song song;
    std::string err;
    if (!loadAny(path, song, err)) {
      std::fprintf(stderr, "error: %s: %s\n", path.c_str(), err.empty() ? "cannot load" : err.c_str());
      ++failures;
      continue;
    }
    const bool patternMode = path[0] == '@' && (gl::benchsongs::isEngineSet(path.substr(1)) || path == "@sandbox" || path == "@sandbox-slow" ||
                                               path == "@sandbox-synth" || path == "@sandbox-synth-slow");
    for (double sr : rates) {
      for (const auto& tn : threadNames) {
        const int th = threadCount(tn);
        for (int frames : buffers) {
          // A fresh Program and engine per point: no state (voices, tails, rest, gate, caches) carried from
          // the point before. The instruments and effects live in the Program, so a shared one would start
          // each point from the last one's sound and the output hashes would not compare.
          gl::ProgramBuilder builder;
          builder.setSampleRate(sr);
          builder.setPdc(true);
          const std::shared_ptr<const gl::Program> prog = builder.build(song);
          auto eng = std::make_unique<gl::AudioEngine>(sr);
          eng->setProgram(prog);
          eng->setLooping(true);
          if (patternMode) {
            eng->setMode(gl::PlayMode::Pattern);
            eng->setPattern(song.patterns.empty() ? gl::kNoId : song.patterns[0].id);
          } else {
            eng->setMode(gl::PlayMode::Song);
          }
          eng->setThreads(th);
          eng->setGateMode(engineMode);
          eng->setEarlyDispatch(engineMode == 0);
          eng->play();
          gl::PacedOptions o;
          o.frames = frames;
          o.sampleRate = sr;
          o.seconds = seconds;
          o.warmup = warmup;
          o.realtimePolicy = rtPolicy;
          const gl::PacedResult r = gl::runPaced(*eng, o);
          const uint64_t blocks = r.serialBlocks + r.parallelBlocks;
          std::fprintf(stderr, "%-14s %6.0f %6d %3d %7.1f %7.1f %7.1f %7.1f %6llu %6llu %7.0f%% %8.0f\n", path.c_str(), sr, frames, th,
                       r.p50 * 100, r.p99 * 100, r.p999 * 100, r.max * 100, static_cast<unsigned long long>(r.misses),
                       static_cast<unsigned long long>(r.nearMisses), blocks ? 100.0 * static_cast<double>(r.parallelBlocks) / static_cast<double>(blocks) : 0.0,
                       r.wakeP99Us);
          char b[2600];
          std::snprintf(b, sizeof b,
                        "%s{\"project\": \"%s\", \"rate\": %.0f, \"buffer\": %d, \"threads_arg\": \"%s\", \"threads\": %d, \"period_ms\": %.4f, "
                        "\"callbacks\": %llu, \"misses\": %llu, \"near_misses\": %llu, \"engine_misses\": %llu, \"p50\": %.4f, \"p99\": %.4f, "
                        "\"p999\": %.4f, \"max\": %.4f, \"mean\": %.4f, \"wake_p50_us\": %.1f, \"wake_p99_us\": %.1f, \"wake_max_us\": %.1f, "
                        "\"serial_blocks\": %llu, \"parallel_blocks\": %llu, \"worker_wakeups\": %llu, \"blocks_per_callback\": %.3f, "
                        "\"workers\": %d, \"realtime_workers\": %d, \"driver_realtime\": %s, \"audio_cpu_ms\": %.1f, \"driver_cpu_ms\": %.1f, \"process_cpu_ms\": %.1f, \"other_cpu_ms\": %.1f, "
                        "\"wall_s\": %.3f, \"stable\": %s, \"hash\": \"%016llx\", \"engine\": \"%s\", \"early_blocks\": %llu, \"histogram\": [",
                        first ? "" : ", ", jsonEscape(path).c_str(), sr, frames, tn.c_str(), th, r.periodMs,
                        static_cast<unsigned long long>(r.callbacks), static_cast<unsigned long long>(r.misses),
                        static_cast<unsigned long long>(r.nearMisses), static_cast<unsigned long long>(eng->deadlineMisses()), r.p50, r.p99,
                        r.p999, r.max, r.mean, r.wakeP50Us, r.wakeP99Us, r.wakeMaxUs, static_cast<unsigned long long>(r.serialBlocks),
                        static_cast<unsigned long long>(r.parallelBlocks), static_cast<unsigned long long>(r.workerWakeups),
                        r.blocksPerCallback, r.workers, r.realtimeWorkers, r.driverRealtime ? "true" : "false", r.audioCpuMs, r.driverCpuMs,
                        r.processCpuMs, r.otherCpuMs, r.wallSec, r.misses == 0 && r.p999 < 0.7 ? "true" : "false",
                        static_cast<unsigned long long>(r.hash), engineMode == 1 ? "before" : engineMode == 2 ? "m6" : "m9",
                        static_cast<unsigned long long>(eng->earlyBlocks()));
          out += b;
          for (size_t k = 0; k < r.histogram.size(); ++k) out += (k ? "," : "") + std::to_string(r.histogram[k]);
          out += "]}";
          first = false;
        }
      }
    }
  }
  char tail[200];
  std::snprintf(tail, sizeof tail, "], \"hardware_threads\": %u, \"seconds\": %.2f, \"warmup\": %.2f}\n", std::thread::hardware_concurrency(),
                seconds, warmup);
  out += tail;
  writeOut(jsonOut, out);
  return failures ? 1 : 0;
}

// ---------------------------------------------------------------- --micro

struct WakeProbe {
  std::atomic<int64_t> entered{0};
};
void wakeJob(void* ctx, int worker) {
  if (worker == 0) {  // the calling thread waits for the pool thread to arrive (as worker 0 waits for tasks)
    auto* p = static_cast<WakeProbe*>(ctx);
    for (int spin = 0; p->entered.load(std::memory_order_acquire) == 0 && spin < 50000000; ++spin) {
    }
    return;
  }
  static_cast<WakeProbe*>(ctx)->entered.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_release);
}

double quantileOf(std::vector<double> v, double q) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[std::min(v.size() - 1, static_cast<size_t>(q * static_cast<double>(v.size() - 1) + 0.5))];
}

// K-474 B-3: a 64-frame block's round trip to the CLAP test gain in its own process (real time; median
// and 99th percentile in microseconds), or "null" without --plugin.
std::string sandboxRoundTrip() {
  if (gSandboxPlugin.empty()) return "null";
  const gl::host::Format* f = gl::host::findFormat("clap");
  const gl::host::ScanResult r = f ? f->scanInProcess(gSandboxPlugin) : gl::host::ScanResult{};
  if (!r.ok) return "null";
  gl::host::registerScanResult(r);
  gl::host::setChildExecutable(gl::host::selfExecutablePath());
  gl::host::setRunInSandbox(kSandboxGain, true);
  auto fx = gl::createEffect(kSandboxGain);
  if (!fx) return "null";
  gl::PluginState st = gl::defaultPluginState(kSandboxGain);
  fx->prepareHost(st, 48000);
  gl::ProcessContext c;
  c.sampleRate = 48000, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = false;
  std::vector<float> L(64, 0.1f), R(64, 0.1f);
  std::vector<double> us;
  for (int k = 0; k < 2200; ++k) {
    const double t0 = nowSec();
    fx->processAux(st, gl::ChannelAux{}, c, L.data(), R.data(), 64);
    if (k >= 200) us.push_back((nowSec() - t0) * 1e6);  // (after the first blocks: caches, the child's first wake)
  }
  gl::host::setRunInSandbox(kSandboxGain, false);
  char b[160];
  std::snprintf(b, sizeof b, "{\"block\": 64, \"median_us\": %.1f, \"p99_us\": %.1f}", quantileOf(us, 0.5), quantileOf(us, 0.99));
  return b;
}

int microMain(int argc, char** argv) {
  std::string jsonOut;
  for (int i = 2; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--json") && i + 1 < argc) jsonOut = argv[++i];
    else if (!std::strcmp(argv[i], "--plugin") && i + 1 < argc) gSandboxPlugin = argv[++i];  // K-474: the sandbox round trip
  }
  std::string out = "{\"micro\": {";
  char b[600];
  {  // Pool wake: post -> the pool thread inside the job, after it slept on its semaphore.
    gl::WorkerPool pool;
    pool.setRealtime(true);
    pool.ensureThreads(1);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    std::vector<double> us;
    for (int k = 0; k < 2000; ++k) {
      std::this_thread::sleep_for(std::chrono::microseconds(500));
      WakeProbe probe;
      const int64_t t0 = std::chrono::steady_clock::now().time_since_epoch().count();
      pool.run(&wakeJob, &probe, 1);
      const int64_t t1 = probe.entered.load();
      if (t1 > 0) us.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::duration(t1 - t0)).count());
    }
    std::snprintf(b, sizeof b, "\"pool_wake_us\": {\"p50\": %.2f, \"p99\": %.2f, \"max\": %.2f, \"n\": %zu, \"realtime_workers\": %d}",
                  quantileOf(us, 0.5), quantileOf(us, 0.99), us.empty() ? 0.0 : *std::max_element(us.begin(), us.end()), us.size(),
                  pool.realtimeThreads());
    out += b;
  }
  {  // Task claim: a compare-exchange on the shared head, alone and with 4 threads claiming.
    std::atomic<int> head{0};
    const int n = 2000000;
    double t0 = nowSec();
    for (int k = 0; k < n; ++k) {
      int h = head.load(std::memory_order_acquire);
      while (!head.compare_exchange_weak(h, h + 1, std::memory_order_acq_rel)) {
      }
    }
    const double alone = (nowSec() - t0) * 1e9 / n;
    head.store(0);
    std::vector<std::thread> ts;
    t0 = nowSec();
    for (int w = 0; w < 4; ++w)
      ts.emplace_back([&] {
        for (int k = 0; k < n / 4; ++k) {
          int h = head.load(std::memory_order_acquire);
          while (!head.compare_exchange_weak(h, h + 1, std::memory_order_acq_rel)) {
          }
        }
      });
    for (auto& t : ts) t.join();
    const double shared = (nowSec() - t0) * 1e9 / n;
    std::snprintf(b, sizeof b, ", \"claim_ns\": {\"alone\": %.2f, \"four_threads\": %.2f}", alone, shared);
    out += b;
  }
  {  // Delay line: one 256-frame block through a PdcDelay at 0, 64 and 1024 samples.
    std::vector<float> inL(256), inR(256), accL(256), accR(256);
    for (int i = 0; i < 256; ++i) inL[static_cast<size_t>(i)] = inR[static_cast<size_t>(i)] = std::sin(0.01f * static_cast<float>(i));
    out += ", \"pdc_run_ns_256\": {";
    bool firstD = true;
    for (int d : {0, 64, 1024}) {
      gl::PdcDelay line(2048, d);
      const int n = 200000;
      const double t0 = nowSec();
      for (int k = 0; k < n; ++k) line.run(d, inL.data(), inR.data(), 1.0f, accL.data(), accR.data(), 256);
      std::snprintf(b, sizeof b, "%s\"%d\": %.1f", firstD ? "" : ", ", d, (nowSec() - t0) * 1e9 / n);
      out += b;
      firstD = false;
    }
    out += "}";
  }
  // K-474: the sandbox round trip (with --plugin <GridlineTest.clap>; else null). The per-plugin scope's
  // cost is not measured on its own (it is in every hosted call the realtime runs time).
  out += ", \"sandbox_round_trip\": " + sandboxRoundTrip() + ", \"plugin_scope\": null}}\n";
  writeOut(jsonOut, out);
  return 0;
}

}  // namespace

int benchModMain(int argc, char** argv);  // BenchMod.cpp (K-476 M0)

int benchMain(int argc, char** argv) {
  if (argc >= 3 && !std::strcmp(argv[2], "--mod")) return benchModMain(argc, argv);
  if (argc >= 3 && !std::strcmp(argv[2], "--make-project")) return makeProjectMain(argc, argv);
  if (argc >= 3 && !std::strcmp(argv[2], "--realtime")) return realtimeMain(argc, argv);
  if (argc >= 3 && !std::strcmp(argv[2], "--micro")) return microMain(argc, argv);
  if (argc < 3) {
    std::fprintf(stderr, "usage: gridline bench <project.gridline|.flp|@name> [--threads 1,4] [--repeat N] [--render-seconds S] [--no-render] [--json out]\n");
    return 2;
  }
  std::string path = argv[2], jsonOut;
  std::vector<int> threads{1};
  int repeat = 5;
  double renderSeconds = 0;  // 0 = whole song
  bool noRender = false;
  for (int i = 3; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--threads") && i + 1 < argc) {
      threads.clear();
      std::stringstream ss(argv[++i]);
      for (std::string t; std::getline(ss, t, ',');) threads.push_back(std::max(1, std::atoi(t.c_str())));
    } else if (!std::strcmp(argv[i], "--repeat") && i + 1 < argc) {
      repeat = std::max(1, std::atoi(argv[++i]));
    } else if (!std::strcmp(argv[i], "--render-seconds") && i + 1 < argc) {
      renderSeconds = std::atof(argv[++i]);
    } else if (!std::strcmp(argv[i], "--no-render")) {
      noRender = true;
    } else if (!std::strcmp(argv[i], "--json") && i + 1 < argc) {
      jsonOut = argv[++i];
    }
  }
  const bool isFlp = isFlpPath(path);
  const bool isBench = !path.empty() && path[0] == '@';
  std::vector<Stage> stages;
  auto stage = [&](const char* name) -> Stage& {
    for (auto& s : stages)
      if (!std::strcmp(s.name, name)) return s;
    stages.push_back({name, {}, {}});
    return stages.back();
  };
  auto timed = [&](const char* name, auto&& fn) {
    double w0 = nowSec(), c0 = cpuSec();
    fn();
    Stage& s = stage(name);
    s.wall.push_back((nowSec() - w0) * 1000.0);
    s.cpu.push_back((cpuSec() - c0) * 1000.0);
  };

  gl::Song song;
  std::string err, text;
  size_t jsonBytes = 0;
  for (int r = 0; r < repeat; ++r) {
    gl::Song s;
    bool ok = true;
    if (isBench) {
      timed("make_bench_song", [&] { ok = gl::benchsongs::make(path.substr(1), s, &err); });
    } else if (isFlp) {
      timed("import_flp", [&] {
        gl::flp::Report rep;
        ok = gl::importFlp(path, s, rep, &err);
      });
    } else {
      std::string raw;
      timed("read_file", [&] {
        std::ifstream is(path, std::ios::binary);
        std::stringstream ss;
        ss << is.rdbuf();
        raw = ss.str();
      });
      gl::Json j;
      timed("json_parse", [&] {
        size_t pos = 0;
        ok = gl::jsonParse(raw, j, &pos);
      });
      if (ok) timed("song_from_json", [&] { ok = gl::songFromJson(j, s, &err); });
    }
    if (!ok) {
      std::fprintf(stderr, "error: %s\n", err.empty() ? "cannot load" : err.c_str());
      return 1;
    }
    timed("save_serialize", [&] { text = gl::projectToText(s); });
    jsonBytes = text.size();
    if (r == 0) song = std::move(s);
  }

  // Undo memory: heap growth of 20 whole-song edits (snapshots) and of 20
  // channel edits on this song; and of one copy of the song for scale.
  long long undoSongBytes = 0, undoChannelBytes = 0, songBytes = 0;  // signed: allocator caches can shrink
  {
    size_t h0 = heapInUse();
    gl::Song copy = song;
    songBytes = heapDelta(h0);
    gl::Document doc(std::move(copy));
    h0 = heapInUse();
    for (int k = 0; k < 20; ++k) doc.editSong("bench edit", [k](gl::Song& x) { x.tempo = 100.0 + k; });
    undoSongBytes = heapDelta(h0);
    h0 = heapInUse();
    if (!song.channels.empty())
      for (int k = 0; k < 20; ++k)
        doc.editChannel(song.channels[0].id, "bench edit", [k](gl::Channel& c) { c.gain = 0.01f * static_cast<float>(k + 1); });
    undoChannelBytes = heapDelta(h0);
  }

  // K-471 B0: the costs every edit pays. Times per operation (medians of `repeat` runs).
  size_t historyBytes100 = 0;
  for (int r = 0; r < repeat; ++r) {
    gl::Song copy;
    timed("song_copy", [&] { copy = song; });
    gl::Document doc(std::move(copy));
    timed("edit_song", [&] { doc.editSong("bench edit", [r](gl::Song& x) { x.tempo = 101.0 + r; }); });
    if (!song.channels.empty())
      timed("edit_channel", [&] {
        doc.editChannel(song.channels[0].id, "bench edit", [r](gl::Channel& c) { c.gain = 0.5f + 0.01f * static_cast<float>(r); });
      });
    gl::ProgramBuilder builder;
    builder.setSampleRate(44100);
    timed("program_build_first", [&] { (void)builder.build(doc.song()); });
    timed("program_build_again", [&] { (void)builder.build(doc.song()); });
    // 100 whole-song edits, then all undone and all redone.
    gl::Document d2(song);
    for (int k = 0; k < 100; ++k) d2.editSong("bench edit", [k](gl::Song& x) { x.tempo = 90.0 + 0.5 * k; });
    historyBytes100 = d2.history().bytes();
    timed("undo_100", [&] {
      for (int k = 0; k < 100; ++k) d2.undo();
    });
    timed("redo_100", [&] {
      for (int k = 0; k < 100; ++k) d2.redo();
    });
  }

  // Samples: first decode (cold cache) of every channel sample, as program
  // building does it (parallel prefetch).
  timed("sample_decode_cold", [&] {
    std::vector<std::string> paths;
    for (const auto& c : song.channels)
      if (!c.plugin.data.empty() && gl::isAudioFile(c.plugin.data)) paths.push_back(c.plugin.data);
    gl::sampleCache().prefetch(paths);
  });

  struct RenderRow {
    int threads;
    std::vector<double> wall, cpu;
    uint64_t hash = 0;
    double seconds = 0;
    bool stable = true;
  };
  std::vector<RenderRow> renders;
  if (!noRender) {
    gl::Song rs = song;
    if (renderSeconds > 0) {  // cut the arrangement to the first S seconds (at the start tempo)
      const gl::Tick limit = static_cast<gl::Tick>(renderSeconds * rs.tempo / 60.0 * rs.ppq);
      rs.playlist.erase(std::remove_if(rs.playlist.begin(), rs.playlist.end(), [&](const gl::Clip& c) { return c.start >= limit; }),
                        rs.playlist.end());
      for (auto& c : rs.playlist)
        if (c.start + rs.clipLength(c) > limit) c.length = limit - c.start;
    }
    for (int t : threads) {
      RenderRow row{t, {}, {}, 0, 0, true};
      for (int r = 0; r < repeat; ++r) {
        gl::RenderOptions opt;
        opt.threads = t;
        opt.tail = rs.ppq * 2;
        double w0 = nowSec(), c0 = cpuSec();
        gl::AudioBuffer buf = gl::renderSong(rs, opt);
        row.wall.push_back((nowSec() - w0) * 1000.0);
        row.cpu.push_back((cpuSec() - c0) * 1000.0);
        uint64_t h = hashAudio(buf);
        if (r == 0) row.hash = h;
        else if (h != row.hash) row.stable = false;
        row.seconds = static_cast<double>(buf.frames) / opt.sampleRate;
      }
      renders.push_back(row);
    }
  }

  std::string out = "{\"project\": \"" + jsonEscape(path);
  char buf[640];
  std::snprintf(buf, sizeof buf,
                "\", \"channels\": %zu, \"patterns\": %zu, \"clips\": %zu, \"notes\": %zu, \"automations\": %zu, \"mixer\": %zu, \"json_bytes\": %zu, "
                "\"song_heap_bytes\": %lld, \"undo_20_song_edits_bytes\": %lld, \"undo_20_channel_edits_bytes\": %lld, "
                "\"undo_100_song_edits_history_bytes\": %zu, \"peak_rss_mb\": %.1f, \"repeat\": %d",
                song.channels.size(), song.patterns.size(), song.playlist.size(), gl::benchsongs::noteCount(song), song.automations.size(),
                song.mixer.size(), jsonBytes, songBytes, undoSongBytes, undoChannelBytes, historyBytes100, peakRssMb(), repeat);
  out += buf;
  for (const auto& s : stages) {
    std::snprintf(buf, sizeof buf, ", \"%s_ms\": %.3f, \"%s_cpu_ms\": %.3f", s.name, median(s.wall), s.name, median(s.cpu));
    out += buf;
  }
  out += ", \"render\": [";
  for (size_t i = 0; i < renders.size(); ++i) {
    const auto& r = renders[i];
    std::snprintf(buf, sizeof buf,
                  "%s{\"threads\": %d, \"wall_ms\": %.2f, \"cpu_ms\": %.2f, \"audio_s\": %.3f, \"x_realtime\": %.2f, \"hash\": \"%016llx\", "
                  "\"deterministic\": %s}",
                  i ? ", " : "", r.threads, median(r.wall), median(r.cpu), r.seconds,
                  median(r.wall) > 0 ? r.seconds * 1000.0 / median(r.wall) : 0.0, static_cast<unsigned long long>(r.hash),
                  r.stable ? "true" : "false");
    out += buf;
  }
  out += "]}\n";
  writeOut(jsonOut, out);
  return 0;
}
