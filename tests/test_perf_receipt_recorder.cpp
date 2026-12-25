// Gridline - K-321 (0.8.0) speed gate: an export with the Track Receipt's recorder is at most 3 %
// slower than without it, on the worst case: 16 files chopped into 3,840 quarter-second clips.
// What the recorder adds is the whole of it: setting up the pass, the render with the tap on, reading the
// origin out.
// Judged by a count, not a clock (user 12-22): this program runs itself under valgrind's callgrind, which counts what the export
// executes; the count hardly changes from run to run, on a busy machine too, where a clock's 5 pairs were off by more than the
// limit (on a 4-core VM). The one number is callgrind's cycle estimate: instructions + 10 x level 1 misses + 100 x last level misses
// (instructions and data). With one render thread and with the app's automatic count, the sources' hashes known (every export of a
// file after its first).
//  - The caches are a desktop's, fixed (kCaches), not this machine's: callgrind would take a server's 260 MB last level, which
//    nothing here misses.
//  - Instructions alone understate the cost: +0.58 % where the clock's best figure is +2.2 % (0.7 to 3.5; handoff/k321-recorder-cost.md).
//    The estimate still cannot see waiting, locks, wrongly predicted branches or page faults.
//  - Two exports slowed on purpose by about 5 % are counted with it, one by work, one by cache misses alone (few instructions):
//    were either not over the limit, the count could not fail.
//  - Without valgrind (it is optional), on macOS and Windows, and in a sanitizer build: skipped (exit 77), with the reason.
// The clock is still run and printed first (the median of 5 pairs, the order turning, after a warm-up; "first export":
// the files are hashed during the render), as a report without a verdict.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "../src/core/ReceiptHashes.h"
#include "../src/engine/ProvenanceRender.h"
#include "../src/engine/Render.h"
#include "packs/track_receipt_projects.h"

// Each call starts a new part of the count (callgrind --dump-before): never inlined, and not empty.
extern "C" {
void gridlineCountMark(int part);
extern volatile int gridlineCountPart;
volatile int gridlineCountPart = 0;
#if defined(__GNUC__)
__attribute__((noinline))
#endif
void gridlineCountMark(int part) { gridlineCountPart = part; }
}

using namespace gl;
using namespace prj;
using Clock = std::chrono::steady_clock;

namespace {

double secondsSince(Clock::time_point t0) { return std::chrono::duration<double>(Clock::now() - t0).count(); }

double median(std::vector<double> v) {
  std::sort(v.begin(), v.end());
  return v[v.size() / 2];
}

struct Run {
  double total = 0, setup = 0, render = 0, readout = 0;
};

// callgrind's caches: size, ways, line. 32 KB each at level 1, 8 MB at the last level.
constexpr const char* kCaches = "--cache-sim=yes --I1=32768,8,64 --D1=32768,8,64 --LL=8388608,16,64";

// The slowdowns planted in two counted exports. Work that keeps no memory busy:
volatile double gSink = 0;
void burn(long n) {
  double x = 1.0;
  for (long i = 0; i < n; ++i) x = x * 1.0000001 + 1e-9;
  gSink = x;
}
constexpr long kPlanted = 41000;  // per progress call: about 5 % of the export, in the cycles that are judged
// And reads that miss every cache, with next to no work: one per line, round and round a block four times the last level.
struct FarReads {
  std::vector<unsigned char> block = std::vector<unsigned char>(32u << 20, 1);
  size_t at = 0;
  void read(long n) {
    unsigned sum = 0;
    for (long i = 0; i < n; ++i) sum += block[at], at = (at + 64) & (block.size() - 1);
    gSink = sum;
  }
};
constexpr long kPlantedReads = 1140;  // per progress call: about 5 % of the export
enum class Slow { No, Work, Misses };

Run once(const Song& s, int threads, receipt::HashCache* hashes, Slow slow = Slow::No, FarReads* far = nullptr) {
  RenderJob j;
  if (slow == Slow::Work) j.progress = [](double) { burn(kPlanted); };
  if (slow == Slow::Misses) j.progress = [far](double) { far->read(kPlantedReads); };
  j.sampleRate = kRate;
  j.threads = threads;
  Run r;
  const auto t0 = Clock::now();
  std::unique_ptr<prov::Recorder> rec;
  if (hashes) {
    prov::Options po;
    po.hashes = hashes;
    rec = std::make_unique<prov::Recorder>(s, po);
    j.tapPass = rec->pass();
  }
  r.setup = secondsSince(t0);
  const auto t1 = Clock::now();
  const RenderResult out = renderAudio(s, j);
  r.render = secondsSince(t1);
  const auto t2 = Clock::now();
  if (rec) {
    const receipt::OriginV2 o = prov::originOf(*rec, out, j);
    expect(!o.maps.empty(), "the recorder traces the render");
  }
  r.readout = secondsSince(t2);
  r.total = secondsSince(t0);
  return r;
}

Song choppedSong(const std::string& dir, int clips = 240) {
  Song s = base();
  for (int c = 0; c < 16; ++c) {
    const std::string f = writeFile(dir, "Artist" + std::to_string(c) + "-Song-Master--120.00bpm-Am-[Clearance Required].wav", 20.0);
    const ObjectId ch = audioChannel(s, f, "c" + std::to_string(c));
    for (int i = 0; i < clips; ++i) addClip(s, ch, (i * 7 % 76) * 0.25, (i * 7 % 76) * 0.25 + 0.25, i * 0.25, c % 8);
  }
  return s;
}

// The counted song: half the clock's (valgrind is slow). The recorder's share is the same within 0.11 points at 120, 240 and
// 480 clips per file.
constexpr int kCountedClips = 120;

// The exports callgrind counts, each in its own part (this program under valgrind: --count <threads> <dir> [clips per file]).
int counted(int threads, const std::string& dir, int clips) {
  const Song s = choppedSong(dir, clips);
  FarReads far;
  receipt::HashCache warm("");
  once(s, threads, &warm);  // warm-up: samples loaded, hashes known
  gridlineCountMark(1);
  once(s, threads, nullptr);
  gridlineCountMark(2);
  once(s, threads, &warm);
  gridlineCountMark(3);
  once(s, threads, &warm, Slow::Work);
  gridlineCountMark(4);
  once(s, threads, &warm, Slow::Misses, &far);
  gridlineCountMark(5);
  return failures ? 1 : 0;
}

// Why the count cannot run here; empty when it can.
std::string noCount() {
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
  return "a sanitizer build does not run under valgrind";
#elif !defined(__linux__)
  return "instructions are counted on Linux only";
#else
  if (std::system("valgrind --version >/dev/null 2>&1") != 0) return "valgrind is not installed";
  return {};
#endif
}

// The count's parts: part k is what ran before the k-th mark (callgrind's file <out>.k, its "events:" and "totals:" lines).
struct Part {
  double instructions = 0, cycles = 0;  // (cycles 0: not counted)
};
std::vector<Part> parts(const std::string& out, int n) {
  std::vector<Part> v;
  for (int k = 1; k <= n; ++k) {
    std::ifstream in(out + "." + std::to_string(k));
    std::vector<std::string> events;
    std::map<std::string, double> t;
    for (std::string line; std::getline(in, line);) {
      std::istringstream words(line);
      std::string w;
      words >> w;
      if (w == "events:") for (events.clear(); words >> w;) events.push_back(w);
      if (w == "totals:") for (const std::string& e : events) words >> t[e];
    }
    Part p;
    p.instructions = t["Ir"];
    if (t.count("I1mr") && t.count("D1mr") && t.count("D1mw") && t.count("ILmr") && t.count("DLmr") && t.count("DLmw"))
      p.cycles = t["Ir"] + 10 * (t["I1mr"] + t["D1mr"] + t["D1mw"]) + 100 * (t["ILmr"] + t["DLmr"] + t["DLmw"]);
    v.push_back(p);
  }
  return v;
}

struct Count {
  int threads = 1;
  std::string work;  // its folder
  bool ran = false;
};
void count(Count& c, const std::string& self) {
  std::filesystem::create_directories(c.work);
  const std::string cmd = std::string("valgrind --tool=callgrind ") + kCaches + " --dump-before=gridlineCountMark --callgrind-out-file='" + c.work + "/callgrind' '" + self + "' --count " +
                          std::to_string(c.threads) + " '" + c.work + "/song' " + std::to_string(kCountedClips) + " > '" + c.work + "/log.txt' 2>&1";
  c.ran = std::system(cmd.c_str()) == 0;
}

void judge(const Count& c) {
  const int threads = c.threads;
  char name[200];
  std::snprintf(name, sizeof name, "%d thread(s): the exports run under valgrind", threads);
  expect(c.ran, name);
  if (!c.ran) {
    std::ifstream log(c.work + "/log.txt");
    for (std::string line; std::getline(log, line);) std::printf("#   %s\n", line.c_str());
  }
  const std::vector<Part> p = parts(c.work + "/callgrind", 5);  // the warm-up, alone, with the recorder, that and planted work, that and misses
  const Part& alone = p[1];
  const auto more = [&](const Part& x) { return alone.cycles > 0 ? 100.0 * (x.cycles / alone.cycles - 1.0) : 0; };
  const auto moreWork = [&](const Part& x) { return alone.instructions > 0 ? 100.0 * (x.instructions / alone.instructions - 1.0) : 0; };
  const double over = more(p[2]), worked = more(p[3]), missed = more(p[4]);
  std::printf("# %d thread%s: export alone %.0f million cycles (estimate), with the recorder %+.3f %%, with planted work %+.3f %%, with planted misses %+.3f %%\n"
              "#   instructions alone: %.0f million, %+.3f %%, %+.3f %%, %+.3f %%\n",
              threads, threads == 1 ? "" : "s", alone.cycles * 1e-6, over, worked, missed, alone.instructions * 1e-6, moreWork(p[2]), moreWork(p[3]), moreWork(p[4]));
  std::snprintf(name, sizeof name, "%d thread(s): an export was counted, with its cache misses", threads);
  expect(alone.instructions > 1e9 && alone.cycles > alone.instructions && p[2].instructions > alone.instructions, name);  // (the recorder does something)
  std::snprintf(name, sizeof name, "%d thread(s): the recorder adds at most 3 %% to an export (counted: %+.2f %%)", threads, over);
  expect(alone.cycles > 0 && p[2].cycles > 0 && over <= 3.0, name);
  std::snprintf(name, sizeof name, "%d thread(s): the count finds the work planted in an export (%+.2f %%, over the limit)", threads, worked);
  expect(worked > 3.0 && worked - over > 4.0 && worked - over < 7.0, name);
  std::snprintf(name, sizeof name, "%d thread(s): and the cache misses planted in one (%+.2f %%, over the limit; instructions alone %+.2f %%, under it)", threads, missed,
                moreWork(p[4]));
  expect(missed > 3.0 && missed - over > 4.0 && missed - over < 7.0 && moreWork(p[4]) < 3.0, name);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 3 && std::string(argv[1]) == "--count") return counted(std::atoi(argv[2]), argv[3], argc > 4 ? std::atoi(argv[4]) : kCountedClips);
  const std::string dir = (std::filesystem::temp_directory_path() / "gridline_perf_receipt_recorder").string();
  std::filesystem::remove_all(dir);
  const Song s = choppedSong(dir);
  // The thread counts: one, the app's automatic count (App::processingThreads: half the hardware
  // threads, at most 8; what an export uses) and every hardware thread (reported only: the render
  // then competes with the rest of the machine).
  const int hw = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
  const int app = std::clamp(hw / 2, 1, 8);
  std::vector<int> counts{1};
  if (app > 1) counts.push_back(app);
  if (hw > app) counts.push_back(hw);
  receipt::HashCache warm("");
  for (const int threads : counts) {
    once(s, threads, &warm);  // warm-up: samples loaded, hashes known
    // Each run is a pair, back to back (the order turning each time), so a machine that speeds up or
    // slows down between runs doesn't count: the median of the 5 pairs' ratios.
    std::vector<double> alone, warmT, warmRatio, coldRatio, setup, render, readout;
    for (int k = 0; k < 5; ++k) {
      double a = 0;
      Run w;
      if (k % 2 == 0) a = once(s, threads, nullptr).total, w = once(s, threads, &warm);
      else w = once(s, threads, &warm), a = once(s, threads, nullptr).total;
      receipt::HashCache fresh("");
      const Run c = once(s, threads, &fresh);
      alone.push_back(a), warmT.push_back(w.total), setup.push_back(w.setup), render.push_back(w.render), readout.push_back(w.readout);
      warmRatio.push_back(w.total / a), coldRatio.push_back(c.total / a);
    }
    const double a = median(alone), w = median(warmT), c = a * median(coldRatio);
    const double over = 100.0 * (median(warmRatio) - 1.0), cold = 100.0 * (median(coldRatio) - 1.0);
    std::printf("# clock, %d thread%s: export alone %.3f s, with the recorder %.3f s (%+.2f %%; setup %.1f ms, render %.3f s, readout %.1f ms); "
                "first export of the files %.3f s (%+.2f %%)\n",
                threads, threads == 1 ? "" : "s", a, w, over, 1e3 * median(setup), median(render), 1e3 * median(readout), c, cold);
  }
  const std::string why = noCount();
  if (!why.empty()) {
    std::filesystem::remove_all(dir);
    std::printf("SKIP: %s: the recorder's cost was not judged\n", why.c_str());
    return failures ? finish() : 77;
  }
  std::error_code ec;
  std::string self = std::filesystem::read_symlink("/proc/self/exe", ec).string();
  if (ec) self = argv[0];
  Count one{1, dir + "/count1"}, more{app, dir + "/count" + std::to_string(app)};
  {  // side by side: a count does not depend on what else the machine does, and valgrind is slow
    std::thread other;
    if (app > 1) other = std::thread([&] { count(more, self); });
    count(one, self);
    if (other.joinable()) other.join();
  }
  judge(one);
  if (app > 1) judge(more);
  std::filesystem::remove_all(dir);
  return finish();
}
