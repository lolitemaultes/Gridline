// Gridline — K-546: what hosting a third-party plugin costs, measured (not a pass/fail test: a tool the
// findings report and the fix benchmarks use). Linux: CPU time comes from /proc/<pid>/task/*/schedstat
// (nanoseconds, every thread), so a sandboxed plugin's own process is counted too.
//   gridline_k546_cost formats  [seconds]   per block, each format (built-in, CLAP, VST3, VST2, heavy CLAP),
//                                           inside Gridline and in its own process, at 64/128/256/512 frames,
//                                           paced in real time: Gridline's CPU and the plugin process's CPU.
//   gridline_k546_cost params               the heavy effect with 4..8192 parameters: CPU of a block (all
//                                           values steady, and 8 automated), and of one UI frame (pumpUi),
//                                           inside and in its own process.
//   gridline_k546_cost denormal [seconds]   the heavy effect's filter tail after the sound stops: CPU of a
//                                           block inside (the engine's FTZ) and in its own process.
//   gridline_k546_cost rest     [seconds]   the engine playing a silent song with an idle-heavy plugin (300 us
//                                           a block): process calls and CPU, stopped and playing, effect and
//                                           instrument, with and without the plugin's CLAP sleep answer.
//   gridline_k546_cost threads  [seconds]   the engine with 1..8 threads and sandboxed / inside plugins: CPU of
//                                           the whole process (spinning workers) against the plugins' work.
//   gridline_k546_cost wake     [seconds]   K-546 fix 1: four tracks, 4 threads, 64 and 128 frames: CPU, xruns,
//                                           block p99 and the parked threads' wake latency (K546_SPIN=1: as before).
//   gridline_k546_cost all
// --json <file> appends one JSON object per measurement.
#include <dirent.h>
#include <dlfcn.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "Hermetic.h"
#include "clap/HeavyProbe.h"
#include "core/Document.h"
#include "core/PluginParams.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Denormals.h"
#include "engine/Effects.h"
#include "engine/Program.h"
#include "host/Backend.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/PluginScan.h"

using namespace gl;

namespace {

constexpr double kSr = 48000;
FILE* gJson = nullptr;

const std::string kHeavyFx = "clap:org.gridline.heavy.fx";
const std::string kHeavySynth = "clap:org.gridline.heavy.synth";

// ---------------------------------------------------------------- CPU clocks
uint64_t readSchedstat(const std::string& path) {
  std::ifstream f(path);
  unsigned long long ns = 0;
  f >> ns;
  return ns;
}
// CPU time of every thread of a process (ns).
uint64_t processCpu(int pid) {
  const std::string dir = "/proc/" + std::to_string(pid) + "/task";
  uint64_t sum = 0;
  if (DIR* d = opendir(dir.c_str())) {
    while (dirent* e = readdir(d))
      if (e->d_name[0] != '.') sum += readSchedstat(dir + "/" + e->d_name + "/schedstat");
    closedir(d);
  }
  return sum;
}
// This process's children (sandboxed plugin processes).
std::vector<int> children() {
  std::vector<int> out;
  const int self = getpid();
  if (DIR* d = opendir("/proc")) {
    while (dirent* e = readdir(d)) {
      if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
      std::ifstream f(std::string("/proc/") + e->d_name + "/stat");
      std::string line;
      std::getline(f, line);
      const size_t rp = line.rfind(')');
      if (rp == std::string::npos) continue;
      char st = 0;
      int ppid = 0;
      if (std::sscanf(line.c_str() + rp + 1, " %c %d", &st, &ppid) == 2 && ppid == self) out.push_back(std::atoi(e->d_name));
    }
    closedir(d);
  }
  return out;
}
uint64_t childrenCpu() {
  uint64_t s = 0;
  for (int p : children()) s += processCpu(p);
  return s;
}
uint64_t threadCpu() {
  timespec ts{};
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
  return static_cast<uint64_t>(ts.tv_sec) * 1000000000ull + static_cast<uint64_t>(ts.tv_nsec);
}

GridlineHeavyProbe* heavyProbe() {
  static GridlineHeavyProbe* p = [] {
    void* h = dlopen(GRIDLINE_CLAP_HEAVYPLUG, RTLD_NOW);  // (also keeps it loaded)
    return h ? reinterpret_cast<GridlineHeavyProbe* (*)()>(dlsym(h, "gridline_heavy_probe"))() : nullptr;
  }();
  return p;
}

bool registerBundle(const char* format, const std::string& bundle) {
  const host::Format* f = host::findFormat(format);
  host::ScanResult r = f ? f->scanInProcess(bundle) : host::ScanResult{};
  if (r.ok) host::registerScanResult(r);
  if (!r.ok) std::fprintf(stderr, "could not register %s %s\n", format, bundle.c_str());
  return r.ok;
}

void setEnv(const char* n, const std::string& v) { setenv(n, v.c_str(), 1); }

struct Measure {
  double selfUs = 0;   // this process, per block (the calling thread for unpaced runs)
  double childUs = 0;  // plugin processes, per block
  double corePct = 0;  // (self + child) as a share of one core, real time
  double wallUs = 0;   // per block
  int blocks = 0;
};

void json(const char* kind, const std::string& fields) {
  if (!gJson) return;
  std::fprintf(gJson, "{\"kind\":\"%s\",%s}\n", kind, fields.c_str());
  std::fflush(gJson);
}

// An effect run on this thread, paced in real time (each block waits for its moment, as a device would
// ask): what this process and the plugin's process spend per block.
Measure runEffectPaced(Effect& fx, PluginState& st, int frames, double seconds, bool signal) {
  ProcessContext c;
  c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = false;
  std::vector<float> L(static_cast<size_t>(frames)), R(static_cast<size_t>(frames));
  std::mt19937 rng(7);
  std::uniform_real_distribution<float> nd(-0.1f, 0.1f);
  auto fill = [&] {
    for (int i = 0; i < frames; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = signal ? nd(rng) : 0.0f;
  };
  const ScopedFlushDenormals ftz;  // as the engine's threads run
  for (int k = 0; k < 50; ++k) fill(), fx.processAux(st, ChannelAux{}, c, L.data(), R.data(), frames);
  const int blocks = std::max(10, static_cast<int>(seconds * kSr / frames));
  const auto period = std::chrono::nanoseconds(static_cast<int64_t>(1e9 * frames / kSr));
  const uint64_t s0 = processCpu(getpid()), c0 = childrenCpu();
  const auto t0 = std::chrono::steady_clock::now();
  for (int k = 0; k < blocks; ++k) {
    fill();
    fx.processAux(st, ChannelAux{}, c, L.data(), R.data(), frames);
    std::this_thread::sleep_until(t0 + period * (k + 1));
  }
  const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  Measure m;
  m.blocks = blocks;
  m.selfUs = static_cast<double>(processCpu(getpid()) - s0) / 1e3 / blocks;
  m.childUs = static_cast<double>(childrenCpu() - c0) / 1e3 / blocks;
  m.corePct = 100.0 * (m.selfUs + m.childUs) * blocks / 1e6 / wall;
  m.wallUs = wall * 1e6 / blocks;
  return m;
}

// ---------------------------------------------------------------- formats
void formats(double seconds) {
  struct Spec {
    const char* label;
    std::string type;
    bool canSandbox;
  };
  const Spec specs[] = {
      {"built-in (gl.stereo)", "gl.stereo", false},
      {"CLAP test gain", "clap:org.gridline.test.gain", true},
      {"VST3 test gain", "vst3:47524944" "4C494E45" "54535931" "00000003", true},
      {"VST2 test fx", "vst2:476C5433", true},
      {"CLAP heavy fx (256 params)", kHeavyFx, true},
  };
  std::printf("\n== formats: CPU per block, paced in real time (%.0f s each), %g Hz; idle loop baseline subtracted\n", seconds, kSr);
  std::printf("%-28s %-8s %6s %10s %10s %10s %8s\n", "plugin", "where", "frames", "gridline", "plugin-pr", "total", "%core");
  // The measuring loop alone (sleeping between blocks).
  double base[4] = {};
  const int frameSet[] = {64, 128, 256, 512};
  for (int fi = 0; fi < 4; ++fi) {
    struct Null final : Effect {
      void process(const PluginState&, const ProcessContext&, float*, float*, int) override {}
      void reset() override {}
    } nul;
    PluginState st;
    base[fi] = runEffectPaced(nul, st, frameSet[fi], seconds / 2, true).selfUs;
  }
  for (const Spec& sp : specs)
    for (int sb = 0; sb < (sp.canSandbox ? 2 : 1); ++sb) {
      if (sp.canSandbox) host::setRunInSandbox(sp.type, sb == 1);
      for (int fi = 0; fi < 4; ++fi) {
        const int frames = frameSet[fi];
        auto fx = createEffect(sp.type);
        if (!fx) {
          std::printf("%-28s cannot create\n", sp.label);
          break;
        }
        PluginState st = defaultPluginState(sp.type);
        fx->prepareHost(st, kSr);
        Measure m = runEffectPaced(*fx, st, frames, seconds, true);
        m.selfUs -= base[fi];
        m.corePct = 100.0 * (m.selfUs + m.childUs) / (1e6 * frames / kSr);
        std::printf("%-28s %-8s %6d %8.1fus %8.1fus %8.1fus %7.2f%%\n", sp.label, sb ? "sandbox" : "inside", frames, m.selfUs, m.childUs,
                    m.selfUs + m.childUs, m.corePct);
        char j[400];
        std::snprintf(j, sizeof j, "\"plugin\":\"%s\",\"where\":\"%s\",\"frames\":%d,\"selfUs\":%.2f,\"childUs\":%.2f,\"corePct\":%.3f", sp.label,
                      sb ? "sandbox" : "inside", frames, m.selfUs, m.childUs, m.corePct);
        json("formats", j);
      }
      if (sp.canSandbox) host::setRunInSandbox(sp.type, false);
    }
}

// ---------------------------------------------------------------- params
void params() {
  std::printf("\n== params: heavy effect, 128 frames; block CPU (this thread) and one UI frame (pumpUi)\n");
  std::printf("%-8s %-8s %12s %14s %14s %16s %10s\n", "params", "where", "block", "block (8 aut.)", "pumpUi", "pumpUi (8 aut.)", "values/fr");
  for (int sb = 0; sb < 2; ++sb)
    for (int n : {4, 256, 2048, 8192}) {
      setEnv("GRIDLINE_HEAVY_PARAMS", std::to_string(n));
      host::setRunInSandbox(kHeavyFx, sb == 1);
      // The class lists the parameter count it was scanned with: scan again for this count.
      registerBundle("clap", GRIDLINE_CLAP_HEAVYPLUG);
      auto fx = createEffect(kHeavyFx);
      host::HostedInstance* hi = fx ? host::hostedInstance(fx.get()) : nullptr;
      if (!hi) {
        std::printf("%-8d cannot create\n", n);
        continue;
      }
      PluginState st = defaultPluginState(kHeavyFx);
      fx->prepareHost(st, kSr);
      ProcessContext c;
      c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true;
      std::vector<float> L(128, 0.01f), R(128, 0.01f);
      const ScopedFlushDenormals ftz;
      for (int k = 0; k < 50; ++k) fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 128);
      auto blockCost = [&](bool automate, int blocks) {
        const uint64_t t0 = threadCpu();
        for (int k = 0; k < blocks; ++k) {
          if (automate)
            for (int a = 0; a < 8 && a < static_cast<int>(st.params.size()); ++a) st.params[static_cast<size_t>(a)] = 0.5f + 0.4f * std::sin(0.01f * k + a);
          fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 128);
        }
        return static_cast<double>(threadCpu() - t0) / 1e3 / blocks;
      };
      auto* probe = heavyProbe();
      auto pumpCost = [&](bool automate, int frames, double& valuesPerFrame) {
        const uint64_t v0 = probe ? probe->paramValue.load() : 0;
        const auto w0 = std::chrono::steady_clock::now();
        const uint64_t t0 = threadCpu();
        double ui = 0;
        for (int k = 0; k < frames; ++k) {
          if (automate) {  // the engine moved 8 values since the last frame
            for (int a = 0; a < 8 && a < static_cast<int>(st.params.size()); ++a) st.params[static_cast<size_t>(a)] = 0.5f + 0.4f * std::sin(0.3f * k + a);
            for (int b = 0; b < 3; ++b) fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 128);
          }
          const uint64_t u0 = threadCpu();
          host::UiUpdate u;
          hi->pumpUi(u);
          ui += static_cast<double>(threadCpu() - u0);
        }
        (void)t0;
        (void)w0;
        valuesPerFrame = probe && !sb ? static_cast<double>(probe->paramValue.load() - v0) / frames : -1;
        return ui / 1e3 / frames;
      };
      const double b0 = blockCost(false, 4000), b1 = blockCost(true, 4000);
      double vpf = 0, vpf2 = 0;
      // UI frames: sandboxed ones also wait for the plugin process (the wall time is what the UI loses).
      const auto pw0 = std::chrono::steady_clock::now();
      const double p0 = pumpCost(false, 120, vpf);
      const double pWall0 = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - pw0).count() / 120;
      const auto pw1 = std::chrono::steady_clock::now();
      const double p1 = pumpCost(true, 120, vpf2);
      const double pWall1 = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - pw1).count() / 120;
      std::printf("%-8d %-8s %10.2fus %12.2fus %8.1fus/%5.0f %9.1fus/%5.0f %10.0f\n", n, sb ? "sandbox" : "inside", b0, b1, p0, pWall0, p1, pWall1, vpf);
      char j[400];
      std::snprintf(j, sizeof j,
                    "\"params\":%d,\"where\":\"%s\",\"blockUs\":%.3f,\"blockAutoUs\":%.3f,\"pumpUs\":%.2f,\"pumpWallUs\":%.1f,\"pumpAutoUs\":%.2f,\"pumpAutoWallUs\":%.1f",
                    n, sb ? "sandbox" : "inside", b0, b1, p0, pWall0, p1, pWall1);
      json("params", j);
      host::setRunInSandbox(kHeavyFx, false);
    }
  unsetenv("GRIDLINE_HEAVY_PARAMS");
  registerBundle("clap", GRIDLINE_CLAP_HEAVYPLUG);
}

// ---------------------------------------------------------------- denormal
void denormal(double seconds) {
  std::printf("\n== denormal: heavy effect with 32 feedback filters a channel, 256 frames; CPU per block while sounding\n"
              "   and %.0f s after the sound stopped (the tail runs down into denormal numbers)\n", seconds);
  std::printf("%-8s %14s %14s %14s\n", "where", "sounding", "tail (late)", "ratio");
  setEnv("GRIDLINE_HEAVY_IIR", "32");
  setEnv("GRIDLINE_HEAVY_PARAMS", "4");
  registerBundle("clap", GRIDLINE_CLAP_HEAVYPLUG);
  for (int sb = 0; sb < 2; ++sb) {
    host::setRunInSandbox(kHeavyFx, sb == 1);
    auto fx = createEffect(kHeavyFx);
    if (!fx) continue;
    PluginState st = defaultPluginState(kHeavyFx);
    fx->prepareHost(st, kSr);
    const Measure on = runEffectPaced(*fx, st, 256, 1.0, true);
    (void)runEffectPaced(*fx, st, 256, seconds, false);  // the tail runs down
    const Measure late = runEffectPaced(*fx, st, 256, 2.0, false);
    const double a = on.selfUs + on.childUs, b = late.selfUs + late.childUs;
    std::printf("%-8s %12.1fus %12.1fus %13.1fx\n", sb ? "sandbox" : "inside", a, b, b / std::max(1e-9, a));
    char j[200];
    std::snprintf(j, sizeof j, "\"where\":\"%s\",\"soundingUs\":%.2f,\"tailUs\":%.2f", sb ? "sandbox" : "inside", a, b);
    json("denormal", j);
    host::setRunInSandbox(kHeavyFx, false);
  }
  unsetenv("GRIDLINE_HEAVY_IIR");
  unsetenv("GRIDLINE_HEAVY_PARAMS");
  registerBundle("clap", GRIDLINE_CLAP_HEAVYPLUG);
}

// ---------------------------------------------------------------- engine songs
// A song with nothing to play (an empty pattern clip), `fx` on mixer insert 1 and / or `synth` on a channel.
// K546_TEMPO: the song's tempo (default 120: its one-bar pattern loops every 2 s).
Song silentSong(const std::string& fx, const std::string& synth) {
  Document d(makeEmptySong());
  const char* tempo = std::getenv("K546_TEMPO");
  d.setParam(songParam(SongParam::Tempo), tempo && *tempo ? std::atof(tempo) : 120.0, false);
  const Song& s = d.song();
  ObjectId pat = s.patterns[0].id;
  ObjectId a = d.addChannel("a", "gl.kick");
  d.routeChannel(a, s.mixer[1].id);
  d.addClip(pat, 0, 0);
  Song out = d.song();
  if (!fx.empty()) out.mixer[1].slots[0].plugin = defaultPluginState(fx);
  if (!synth.empty()) out.channels[0].plugin = defaultPluginState(synth);
  return out;
}

struct EngineRun {
  double selfPct = 0, childPct = 0;  // share of one core, real time
  double calls = 0;                  // the heavy plugin's process calls a second
  int blocks = 0, misses = 0;        // blocks measured, blocks that took longer than they play (xruns)
  double p99BlockUs = 0;             // 99th percentile of a block's time
  uint64_t parks = 0, wakes = 0, timeouts = 0;
  double wakeP50Us = -1, wakeP99Us = -1;  // parked threads: from the post to running (bucket's low edge)
};
// K546_SPIN=1: the engine's threads spin as before K-546 (no parking).
bool spinAsBefore() {
  const char* e = std::getenv("K546_SPIN");
  return e && *e == '1';
}
EngineRun runEngine(const Song& s, bool playing, int frames, int threads, double seconds) {
  ProgramBuilder b;
  b.setSampleRate(kSr);
  b.setPdc(true);
  AudioEngine e(kSr);
  e.setThreads(threads);
  if (spinAsBefore()) e.setWorkerParking(false);
  if (const char* w = std::getenv("K546_PARK_SPIN")) {  // "<worker us>:<audio us>" (tuning)
    const char* c = std::strchr(w, ':');
    e.setParkSpin(static_cast<uint64_t>(std::atof(w) * 1e3), static_cast<uint64_t>((c ? std::atof(c + 1) : std::atof(w)) * 1e3));
  }
  e.setProgram(b.build(s));
  e.setMode(PlayMode::Pattern);
  e.setPattern(s.patterns[0].id);
  if (playing) e.play();
  std::vector<float> out(static_cast<size_t>(frames) * 2);
  const auto period = std::chrono::nanoseconds(static_cast<int64_t>(1e9 * frames / kSr));
  auto pace = [&](double secs) {
    const int blocks = static_cast<int>(secs * kSr / frames);
    const auto t0 = std::chrono::steady_clock::now();
    for (int k = 0; k < blocks; ++k) {
      e.processInterleaved(out.data(), frames);
      std::this_thread::sleep_until(t0 + period * (k + 1));
    }
  };
  pace(3.0);  // settle: hosted instruments rest after 2 s of quiet
  auto* probe = heavyProbe();
  const uint64_t n0 = probe ? probe->process.load() : 0;
  const Parking& tp = e.taskParking();
  const Parking& dp = e.doneParking();
  const uint64_t pk0 = tp.parks() + dp.parks(), wk0 = tp.wakes() + dp.wakes(), to0 = tp.timeouts() + dp.timeouts();
  uint64_t lat0[Parking::kBuckets];
  for (int k = 0; k < Parking::kBuckets; ++k) lat0[k] = tp.latencyBucket(k) + dp.latencyBucket(k);
  std::vector<double> times;
  times.reserve(static_cast<size_t>(seconds * kSr / frames) + 16);
  int misses = 0;
  const double periodUs = 1e6 * frames / kSr;
  const uint64_t s0 = processCpu(getpid()), c0 = childrenCpu();
  const auto w0 = std::chrono::steady_clock::now();
  {
    const int blocks = static_cast<int>(seconds * kSr / frames);
    const auto t0 = std::chrono::steady_clock::now();
    for (int k = 0; k < blocks; ++k) {
      const auto b0 = std::chrono::steady_clock::now();
      e.processInterleaved(out.data(), frames);
      const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - b0).count();
      times.push_back(us);
      if (us > periodUs) ++misses;
      std::this_thread::sleep_until(t0 + period * (k + 1));
    }
  }
  const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - w0).count();
  EngineRun r;
  r.selfPct = 100.0 * static_cast<double>(processCpu(getpid()) - s0) / 1e9 / wall;
  r.childPct = 100.0 * static_cast<double>(childrenCpu() - c0) / 1e9 / wall;
  r.calls = probe ? static_cast<double>(probe->process.load() - n0) / wall : -1;
  r.blocks = static_cast<int>(times.size());
  r.misses = misses;
  if (!times.empty()) {
    std::sort(times.begin(), times.end());
    r.p99BlockUs = times[std::min(times.size() - 1, times.size() * 99 / 100)];
  }
  r.parks = tp.parks() + dp.parks() - pk0;
  r.wakes = tp.wakes() + dp.wakes() - wk0;
  r.timeouts = tp.timeouts() + dp.timeouts() - to0;
  uint64_t lat[Parking::kBuckets], n = 0;
  for (int k = 0; k < Parking::kBuckets; ++k) n += (lat[k] = tp.latencyBucket(k) + dp.latencyBucket(k) - lat0[k]);
  auto pct = [&](double q) {
    uint64_t acc = 0;
    for (int k = 0; k < Parking::kBuckets; ++k)
      if ((acc += lat[k]) >= static_cast<uint64_t>(std::ceil(q * static_cast<double>(n)))) return static_cast<double>(Parking::bucketLowUs(k));
    return -1.0;
  };
  if (n > 0) r.wakeP50Us = pct(0.5), r.wakeP99Us = pct(0.99);
  return r;
}

void rest(double seconds) {
  std::printf("\n== rest: a silent song (nothing plays), the plugin 300 us a block (idle-heavy DSP), 256 frames, one thread\n");
  std::printf("%-16s %-6s %-8s %-9s %10s %10s %12s\n", "plugin", "sleep", "where", "transport", "gridline", "plugin-pr", "calls/s");
  setEnv("GRIDLINE_HEAVY_DSP_US", "300");
  setEnv("GRIDLINE_HEAVY_PARAMS", "16");
  for (int sl = 0; sl < 2; ++sl) {
    setEnv("GRIDLINE_HEAVY_SLEEP", sl ? "1" : "0");
    registerBundle("clap", GRIDLINE_CLAP_HEAVYPLUG);
    for (int which = 0; which < 2; ++which)
      for (int sb = 0; sb < 2; ++sb)
        for (int pl = 0; pl < 2; ++pl) {
          const std::string& type = which == 0 ? kHeavyFx : kHeavySynth;
          host::setRunInSandbox(type, sb == 1);
          const Song s = which == 0 ? silentSong(kHeavyFx, "") : silentSong("", kHeavySynth);
          const EngineRun r = runEngine(s, pl == 1, 256, 1, seconds);
          std::printf("%-16s %-6s %-8s %-9s %9.2f%% %9.2f%% %12.0f\n", which ? "heavy synth" : "heavy fx", sl ? "yes" : "no", sb ? "sandbox" : "inside",
                      pl ? "playing" : "stopped", r.selfPct, r.childPct, r.calls);
          char j[300];
          std::snprintf(j, sizeof j, "\"plugin\":\"%s\",\"sleep\":%d,\"where\":\"%s\",\"playing\":%d,\"selfPct\":%.3f,\"childPct\":%.3f,\"calls\":%.1f",
                        which ? "synth" : "fx", sl, sb ? "sandbox" : "inside", pl, r.selfPct, r.childPct, r.calls);
          json("rest", j);
          host::setRunInSandbox(type, false);
        }
  }
  unsetenv("GRIDLINE_HEAVY_DSP_US");
  unsetenv("GRIDLINE_HEAVY_SLEEP");
  unsetenv("GRIDLINE_HEAVY_PARAMS");
  registerBundle("clap", GRIDLINE_CLAP_HEAVYPLUG);
}

// ---------------------------------------------------------------- threads
// Four tracks, each with a kick and the heavy effect (`us` a block), playing.
Song fourTracks() {
  Document d(makeEmptySong());
  d.setParam(songParam(SongParam::Tempo), 120.0, false);
  const Song& s = d.song();
  ObjectId pat = s.patterns[0].id;
  for (int t = 0; t < 4; ++t) {
    ObjectId a = d.addChannel("k" + std::to_string(t), "gl.kick");
    d.routeChannel(a, s.mixer[static_cast<size_t>(t + 1)].id);
    for (int st = 0; st < 16; st += 4) d.setStep(pat, a, st, 120);
  }
  d.addClip(pat, 0, 0);
  Song out = d.song();
  for (int t = 1; t <= 4; ++t) out.mixer[static_cast<size_t>(t)].slots[0].plugin = defaultPluginState(kHeavyFx);
  return out;
}

void threads(double seconds) {
  std::printf("\n== threads: four tracks each with the heavy effect taking 400 us of a 256-frame block (5.3 ms), playing;\n"
              "   CPU of Gridline's process and of the plugin processes, against the plugins' own work (4 x 400 us = 30%% of a core)\n");
  std::printf("%-8s %-8s %10s %10s %10s\n", "where", "threads", "gridline", "plugin-pr", "total");
  setEnv("GRIDLINE_HEAVY_DSP_US", "400");
  setEnv("GRIDLINE_HEAVY_PARAMS", "16");
  registerBundle("clap", GRIDLINE_CLAP_HEAVYPLUG);
  const Song s = fourTracks();
  for (int sb = 0; sb < 2; ++sb)
    for (int th : {1, 2, 4, 8}) {
      host::setRunInSandbox(kHeavyFx, sb == 1);
      const EngineRun r = runEngine(s, true, 256, th, seconds);
      std::printf("%-8s %-8d %9.1f%% %9.1f%% %9.1f%%\n", sb ? "sandbox" : "inside", th, r.selfPct, r.childPct, r.selfPct + r.childPct);
      char j[200];
      std::snprintf(j, sizeof j, "\"where\":\"%s\",\"threads\":%d,\"selfPct\":%.2f,\"childPct\":%.2f", sb ? "sandbox" : "inside", th, r.selfPct, r.childPct);
      json("threads", j);
      host::setRunInSandbox(kHeavyFx, false);
    }
  unsetenv("GRIDLINE_HEAVY_DSP_US");
  unsetenv("GRIDLINE_HEAVY_PARAMS");
}

// K-546 fix 1: the engine's threads park instead of spinning. Four tracks with the heavy effect (`us` a
// block), threads 4, at 64 and 128 frames, inside and sandboxed: CPU, xruns, block p99, wake latency.
void wake(double seconds) {
  std::printf("\n== wake: four tracks, heavy effect 150 us a block each (inside) / in its own process, %d threads; %s\n", 4,
              spinAsBefore() ? "threads SPIN (as before K-546)" : "threads PARK (K-546)");
  std::printf("%-8s %6s %10s %10s %8s %7s %10s %8s %8s %8s %9s %9s\n", "where", "frames", "gridline", "plugin-pr", "blocks", "xruns", "p99 block",
              "parks", "wakes", "timeouts", "wake p50", "wake p99");
  setEnv("GRIDLINE_HEAVY_DSP_US", "150");
  setEnv("GRIDLINE_HEAVY_PARAMS", "16");
  registerBundle("clap", GRIDLINE_CLAP_HEAVYPLUG);
  const Song s = fourTracks();
  for (int sb = 0; sb < 2; ++sb)
    for (int frames : {64, 128}) {
      host::setRunInSandbox(kHeavyFx, sb == 1);
      const EngineRun r = runEngine(s, true, frames, 4, seconds);
      std::printf("%-8s %6d %9.1f%% %9.1f%% %8d %7d %8.0fus %8llu %8llu %8llu %7.0fus %7.0fus\n", sb ? "sandbox" : "inside", frames, r.selfPct, r.childPct,
                  r.blocks, r.misses, r.p99BlockUs, static_cast<unsigned long long>(r.parks), static_cast<unsigned long long>(r.wakes),
                  static_cast<unsigned long long>(r.timeouts), r.wakeP50Us, r.wakeP99Us);
      char j[400];
      std::snprintf(j, sizeof j,
                    "\"where\":\"%s\",\"frames\":%d,\"spin\":%d,\"selfPct\":%.2f,\"childPct\":%.2f,\"blocks\":%d,\"xruns\":%d,\"p99BlockUs\":%.1f,\"parks\":%llu,"
                    "\"wakes\":%llu,\"timeouts\":%llu,\"wakeP50Us\":%.0f,\"wakeP99Us\":%.0f",
                    sb ? "sandbox" : "inside", frames, spinAsBefore() ? 1 : 0, r.selfPct, r.childPct, r.blocks, r.misses, r.p99BlockUs,
                    static_cast<unsigned long long>(r.parks), static_cast<unsigned long long>(r.wakes), static_cast<unsigned long long>(r.timeouts),
                    r.wakeP50Us, r.wakeP99Us);
      json("wake", j);
      host::setRunInSandbox(kHeavyFx, false);
    }
  unsetenv("GRIDLINE_HEAVY_DSP_US");
  unsetenv("GRIDLINE_HEAVY_PARAMS");
}

}  // namespace

int main(int argc, char** argv) {
  gl::test::hermeticTestEnv("k546_cost");
  host::setChildExecutable(GRIDLINE_CLI_EXE);
  std::string part = "all";
  double secs = 0;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--json") && i + 1 < argc) gJson = std::fopen(argv[++i], "a");
    else if (argv[i][0] >= '0' && argv[i][0] <= '9') secs = std::atof(argv[i]);
    else part = argv[i];
  }
  bool ok = registerBundle("clap", GRIDLINE_CLAP_TESTPLUG) && registerBundle("clap", GRIDLINE_CLAP_HEAVYPLUG);
  ok = registerBundle("vst3", GRIDLINE_TESTPLUG_BUNDLE) && ok;
  ok = registerBundle("vst2", GRIDLINE_VST2_TESTPLUG) && ok;
  if (!ok) return 2;
  if (!heavyProbe()) std::fprintf(stderr, "no heavy probe: process call counts are left out\n");
  if (part == "formats" || part == "all") formats(secs > 0 ? secs : 2.0);
  if (part == "params" || part == "all") params();
  if (part == "denormal" || part == "all") denormal(secs > 0 ? secs : 6.0);
  if (part == "rest" || part == "all") rest(secs > 0 ? secs : 3.0);
  if (part == "threads" || part == "all") threads(secs > 0 ? secs : 3.0);
  if (part == "wake" || part == "all") wake(secs > 0 ? secs : 5.0);
  if (gJson) std::fclose(gJson);
  return 0;
}
