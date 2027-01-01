// K-480 S9: the surround CPU bench (k480_bench, plan §5). The audio thread's cost of surround over the same
// project in stereo, at 48 kHz in 128-frame blocks on one thread, as a share of one core:
//   0, 16 and 64 placed tracks (each a steady test tone), surround off / 5.1 / 7.1, heard on
//   Speakers (an 8-channel device: the bed out), Speakers on a stereo device (the fold-down),
//   Headphones (the Light ears) and Stereo fold-down; and the Master's bed effects (limiter, EQ, compressor).
// Each figure is the best of several runs of 10 s of audio (thread CPU time), less the same project with
// surround off, so the tones themselves cancel out.
//
// Budgets (plan §5, an M-series Mac; this box gets x3 as the plan's "CI box x3"):
//   a placed track's panner <= 0.02 % of a core; 64 placed tracks + the 7.1 bed <= 1.5 % over stereo;
//   the Light ears <= 0.6 %; the fold-down negligible (reported). The budgets are checked only with
// GRIDLINE_BENCH_STRICT=1 on a quiet machine (timings swing by about 1 % of a core under a parallel ctest, so
// a plain ctest run only reports them); sanitizer builds never check them.
// GRIDLINE_BENCH_TSV=<file> also writes the table.
#include <time.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Effects.h"
#include "engine/Program.h"
#include "engine/Spatial.h"
#include "core/StageMap.h"

using namespace gl;

namespace {

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr bool kSanitized = true;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(undefined_behavior_sanitizer)
constexpr bool kSanitized = true;
#else
constexpr bool kSanitized = false;
#endif
#else
constexpr bool kSanitized = false;
#endif

constexpr int kRate = 48000, kBlock = 128, kSeconds = 10, kReps = 5;
constexpr double kSlack = 3.0;  // this box against the plan's M-series figures

class TestTone final : public Effect {
 public:
  void process(const PluginState& s, const ProcessContext&, float* L, float* R, int n) override {
    const double f = s.params.empty() ? 200.0 : s.params[0];
    for (int i = 0; i < n; ++i, ++t_) L[i] = R[i] = static_cast<float>(0.05 * std::sin(6.283185307179586 * f * static_cast<double>(t_) / kRate));
  }
  void reset() override { t_ = 0; }

 private:
  long t_ = 0;
};
std::unique_ptr<Effect> testFactory(const std::string& type) {
  if (type == "test.tone") return std::make_unique<TestTone>();
  return nullptr;
}

bool strict() {
  const char* v = std::getenv("GRIDLINE_BENCH_STRICT");
  return !kSanitized && v && *v == '1';
}

double threadSeconds() {
#ifdef _WIN32
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();  // (Windows reports only: wall time will do)
#else
  timespec ts{};
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
  return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
#endif
}

// `tracks` inserts each play a tone; placed round the circle when surround is on.
Song benchSong(int tracks, SurroundLayout lay, bool bedFx) {
  Song s;
  ensureMixer(s, 64);
  Pattern p;
  p.id = s.allocateId();
  s.patterns.push_back(p);
  s.surround.layout = lay;
  for (int i = 1; i <= tracks; ++i) {
    MixerTrack& m = s.mixer[static_cast<size_t>(i)];
    m.slots[0].plugin.type = "test.tone";
    m.slots[0].plugin.params = {static_cast<float>(110 + 7 * i)};
    m.placed = true;
    m.az = static_cast<float>(-180.0 + 360.0 * (i - 1) / std::max(1, tracks));
  }
  if (bedFx) {
    s.mixer[0].slots[0].plugin = defaultPluginState("gl.limiter");
    s.mixer[0].slots[1].plugin = defaultPluginState("gl.eq");
    s.mixer[0].slots[2].plugin = defaultPluginState("gl.comp");
  }
  return s;
}

enum class Out { Bed, Stereo, Ears, Fold };
const char* outName(Out o) { return o == Out::Bed ? "speakers (bed out)" : o == Out::Stereo ? "speakers (stereo device)" : o == Out::Ears ? "headphones" : "fold-down"; }

// Best-of-kReps share of a core (percent) for kSeconds of audio.
double measure(const Song& s, Out out) {
  ProgramBuilder b;
  b.setSampleRate(kRate);
  AudioEngine e(kRate);
  e.setThreads(1);
  e.setProgram(b.build(s));
  e.setLooping(true);
  e.setMode(PlayMode::Pattern);
  if (!s.patterns.empty()) e.setPattern(s.patterns[0].id);
  e.setListenOn(out == Out::Ears ? spatial::ListenOn::Headphones : out == Out::Fold ? spatial::ListenOn::StereoFold : spatial::ListenOn::Speakers);
  e.play();
  std::vector<float> L(kBlock), R(kBlock);
  std::vector<std::vector<float>> bp(spatial::kMaxBed, std::vector<float>(kBlock));
  float* bed[spatial::kMaxBed];
  for (int c = 0; c < spatial::kMaxBed; ++c) bed[c] = bp[static_cast<size_t>(c)].data();
  float* const* bedOut = out == Out::Bed && s.surround.on() ? bed : nullptr;
  const int blocks = kRate * kSeconds / kBlock;
  for (int i = 0; i < kRate / kBlock; ++i) e.process(L.data(), R.data(), kBlock, nullptr, bedOut);  // warm up 1 s
  double best = 1e9;
  for (int rep = 0; rep < kReps; ++rep) {
    const double t0 = threadSeconds();
    for (int i = 0; i < blocks; ++i) e.process(L.data(), R.data(), kBlock, nullptr, bedOut);
    best = std::min(best, threadSeconds() - t0);
  }
  return 100.0 * best / kSeconds;
}

struct Row {
  std::string what;
  double pct, over;
};

void testBench() {
  expect(benchSong(64, SurroundLayout::S71, false).mixer.size() == 65, "the bench song has 64 inserts to place");
  std::vector<Row> rows;
  double off[65] = {}, bed71[65] = {}, bed51[65] = {};
  for (int n : {0, 16, 64}) {
    off[n] = measure(benchSong(n, SurroundLayout::Off, false), Out::Stereo);
    rows.push_back({"off, " + std::to_string(n) + " tracks", off[n], 0.0});
  }
  for (SurroundLayout lay : {SurroundLayout::S51, SurroundLayout::S71})
    for (int n : {0, 16, 64})
      for (Out o : {Out::Bed, Out::Stereo, Out::Ears, Out::Fold}) {
        const double p = measure(benchSong(n, lay, false), o);
        if (o == Out::Bed) (lay == SurroundLayout::S71 ? bed71 : bed51)[n] = p;
        rows.push_back({std::string(lay == SurroundLayout::S71 ? "7.1" : "5.1") + ", " + std::to_string(n) + " tracks, " + outName(o), p, p - off[n]});
        if (n == 64 && lay == SurroundLayout::S71) {
          if (o == Out::Ears) {
            const double ears = p - bed71[64];
            char w[200];
            std::snprintf(w, sizeof w, "the Light ears: %.3f %% of a core over the bed (budget 0.6 %%, x%.0f here)", ears, kSlack);
            std::printf("# %s\n", w);
            if (strict()) expect(ears <= 0.6 * kSlack, w);
          }
          if (o == Out::Fold) std::printf("# the fold-down: %.3f %% of a core over the bed (negligible)\n", p - bed71[64]);
        }
      }
  {
    const double bedFxOff = measure(benchSong(64, SurroundLayout::Off, true), Out::Stereo);
    const double bedFx71 = measure(benchSong(64, SurroundLayout::S71, true), Out::Bed);
    rows.push_back({"off, 64 tracks, Master limiter + EQ + compressor", bedFxOff, 0.0});
    rows.push_back({"7.1, 64 tracks, Master limiter + EQ + compressor on the bed", bedFx71, bedFx71 - bedFxOff});
    std::printf("# the Master's bed effects on 7.1: %.3f %% of a core over the same effects in stereo (no budget; reported)\n",
                (bedFx71 - bedFxOff) - (bed71[64] - off[64]));
  }
  // A placed track's panner: what 64 placed tracks add over 0, less what 64 stereo tracks add over 0.
  const double perTrack = ((bed71[64] - bed71[0]) - (off[64] - off[0])) / 64.0;
  const double over64 = bed71[64] - off[64];
  char w1[200], w2[200];
  std::snprintf(w1, sizeof w1, "a placed track's panner (7.1): %.4f %% of a core (budget 0.02 %%, x%.0f here)", perTrack, kSlack);
  std::snprintf(w2, sizeof w2, "64 placed tracks + the 7.1 bed: %.3f %% of a core over stereo (budget 1.5 %%, x%.0f here)", over64, kSlack);
  std::printf("# %s\n# %s\n", w1, w2);
  if (strict()) {
    expect(perTrack <= 0.02 * kSlack, w1);
    expect(over64 <= 1.5 * kSlack, w2);
  }
  std::printf("# %-64s %8s %9s\n", "case (48 kHz, 128-frame blocks, one thread)", "% core", "over off");
  for (const Row& r : rows) std::printf("# %-64s %8.3f %+9.3f\n", r.what.c_str(), r.pct, r.over);
  if (const char* tsv = std::getenv("GRIDLINE_BENCH_TSV"))
    if (FILE* f = std::fopen(tsv, "w")) {
      std::fprintf(f, "case\tpct_core\tover_off\n");
      for (const Row& r : rows) std::fprintf(f, "%s\t%.4f\t%.4f\n", r.what.c_str(), r.pct, r.over);
      std::fprintf(f, "panner per placed track (7.1)\t%.5f\t\n64 placed + 7.1 bed over stereo\t%.4f\t\n", perTrack, over64);
      std::fclose(f);
    }
}

// The round stage's fit (stage::fitRound) for 128 tokens, worked out afresh: what a drag frame pays (a frame at
// rest reuses the last answer). Budget: the stage's 1.0 ms a frame (plan §5), x3 here.
void testStageFit() {
  for (float scale : {1.0f, 2.0f}) {
    std::vector<double> az(128), d(128);
    for (int i = 0; i < 128; ++i) az[static_cast<size_t>(i)] = -180.0 + 360.0 * i / 128.0, d[static_cast<size_t>(i)] = (i % 5) / 4.0;
    double best = 1e9;
    for (int rep = 0; rep < 5; ++rep) {
      stage::RoundGeo g = stage::layoutRound(0, 0, 1100.0f * scale, 820.0f * scale, scale, 128);
      const double t0 = threadSeconds();
      const std::vector<double> out = stage::fitRound(g, az, d, 4.0f * scale + 4.0f);
      best = std::min(best, threadSeconds() - t0);
      if (out.size() != az.size()) best = 1e9;
    }
    char w[160];
    std::snprintf(w, sizeof w, "the round stage's fit, 128 tokens afresh at %.0f00 %%: %.3f ms (a drag frame; budget 1.0 ms, x%.0f here)", scale, best * 1e3, kSlack);
    std::printf("# %s\n", w);
    if (strict()) expect(best * 1e3 <= 1.0 * kSlack, w);
  }
}

}  // namespace

int main() {
  setTestEffectFactory(testFactory);
  testStageFit();
  testBench();
  return finish();
}
