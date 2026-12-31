// Gridline - Scribe on several threads: the Scribe pool, and the same notes and the same sound whatever the
// number of threads.
//   1. the pool: every task runs once, slots are unique per job, cancel skips the rest, jobs inside jobs finish,
//      quiet (the transport playing) leaves one thread
//   2. the analysis is handed to the pool (its frames in chunks) and its file is byte for byte the same with 1, 2, 4
//      and 16 threads, and equal to the frozen single-thread analyser of the same version
//   3. the render is handed to the pool (its segments) and the take is the same with 1, 2, 4 and 8 threads, from any
//      focus, and after a cancelled render that is finished later (one thread, four, before the start, part way, too late)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "../../src/engine/pitch/AnalysisFile.h"
#include "../../src/engine/pitch/CurveRender.h"
#include "../../src/engine/pitch/FrozenEngines.h"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/ScribeModel.h"
#include "../../src/engine/pitch/ScribePool.h"
#include "../Check.h"
#include "scribe_synth.h"

namespace gp = gl::pitch;
namespace sc = gl::pitch::scribe;

namespace {

scribe_synth::Voice voice(uint64_t seed, double seconds, double sr) {
  scribe_synth::Opts o;
  o.seed = seed, o.seconds = seconds, o.sr = sr, o.lo = 52, o.hi = 72, o.root = 7;
  return scribe_synth::sing(o);
}

std::vector<uint8_t> analysedWith(int threads, const std::vector<float>& x, double sr, gp::MelodicAnalysis* keep = nullptr) {
  gp::ScribePool::get().setThreads(threads);
  gp::MelodicAnalysis a;
  if (!gp::analyseMelodic(x.data(), static_cast<int64_t>(x.size()), sr, gp::MelodicSettings{}, a)) return {};
  if (keep) *keep = a;
  return gp::encodeAnalysis(a, "threads");
}

// Every thread the pool has started, held in one job of its own until release() (or the end of the scope). A thread
// comes to this job only after it has left its earlier ones, so once the constructor returns no other job has a thread
// still working for it, and a job started now is run by its caller alone.
class HoldPool {
 public:
  explicit HoldPool(gp::ScribePool& pool) {
    const int all = pool.started() + 1;  // the pool's threads and the one that waits here
    const int before = pool.threads();
    pool.setThreads(gp::ScribePool::kMaxThreads);
    held_ = all <= pool.threads();
    if (held_) {
      caller_ = std::thread([this, &pool, all] {
        pool.run(all, [this](int, int) {
          in_.fetch_add(1);
          while (!go_.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        });
      });
      while (in_.load() < all) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    pool.setThreads(before);
  }
  ~HoldPool() {
    release();
    if (caller_.joinable()) caller_.join();
  }
  HoldPool(const HoldPool&) = delete;
  HoldPool& operator=(const HoldPool&) = delete;
  bool held() const { return held_; }
  void release() { go_.store(true); }

 private:
  std::atomic<int> in_{0};
  std::atomic<bool> go_{false};
  bool held_ = false;
  std::thread caller_;
};

}  // namespace

int main() {
  gp::ScribePool& pool = gp::ScribePool::get();

  // ---- 1. the pool
  {
    pool.setThreads(4);
    expect(pool.threads() == 4, "pool: the configured thread count");
    std::vector<std::atomic<int>> hits(1000);
    std::mutex mu;
    std::set<std::pair<std::thread::id, int>> seen;
    std::atomic<int> badSlot{0};
    const bool ok = pool.run(1000, [&](int i, int slot) {
      hits[static_cast<size_t>(i)].fetch_add(1);
      if (slot < 0 || slot >= 4) badSlot.fetch_add(1);
      std::lock_guard<std::mutex> lk(mu);
      seen.insert({std::this_thread::get_id(), slot});
    });
    bool once = ok;
    for (auto& h : hits) once = once && h.load() == 1;
    expect(once, "pool: every task runs exactly once");
    expect(badSlot.load() == 0, "pool: slots stay within the job's threads");
    std::set<int> slotsOf;
    std::set<std::thread::id> threadsOf;
    bool oneSlotPerThread = true;
    for (const auto& [t, s] : seen) oneSlotPerThread = oneSlotPerThread && !threadsOf.count(t), threadsOf.insert(t), slotsOf.insert(s);
    expect(oneSlotPerThread && slotsOf.size() == threadsOf.size(), "pool: one slot per thread within a job");

    std::atomic<bool> stop{false};
    std::atomic<int> ran{0};
    const bool all = pool.run(400, [&](int i, int) {
      if (i == 20) stop.store(true);
      ran.fetch_add(1);
    }, &stop);
    expect(!all && ran.load() < 400, "pool: a cancel skips the tasks not yet claimed");

    std::atomic<int> inner{0};
    pool.run(8, [&](int, int) { pool.run(50, [&](int, int) { inner.fetch_add(1); }); });
    expect(inner.load() == 400, "pool: jobs started inside jobs finish");

    pool.setQuiet(true);
    expect(pool.threads() == 1, "pool: one thread while the transport plays");
    const uint64_t before = pool.parallelJobs();
    pool.run(100, [](int, int) {});
    expect(pool.parallelJobs() == before, "pool: a quiet job runs on the calling thread alone");
    pool.setQuiet(false);
    pool.setThreads(0);
    const int cores = static_cast<int>(std::thread::hardware_concurrency());
    expect(pool.threads() == std::clamp(cores / 2, 1, 4), "pool: by default min(4, cores / 2) threads");
  }

  // ---- 2. analysis
  {
    const double sr = 48000;
    const scribe_synth::Voice v = voice(4701, 24, sr);
    gp::MelodicAnalysis a1;
    const std::vector<uint8_t> b1 = analysedWith(1, v.x, sr, &a1);
    expect(!b1.empty() && a1.notes.size() > 10, "analysis: one thread finds the notes");
    const uint64_t jobs = pool.parallelJobs();
    const std::vector<uint8_t> b2 = analysedWith(2, v.x, sr);
    expect(pool.parallelJobs() > jobs, "analysis: its frames are handed to the pool when more threads are allowed");
    const std::vector<uint8_t> b4 = analysedWith(4, v.x, sr);
    const std::vector<uint8_t> b16 = analysedWith(16, v.x, sr);
    expect(b1 == b2 && b1 == b4 && b1 == b16, "analysis: the same file with 1, 2, 4 and 16 threads");
    if (gp::kMelodicAnalyserVersion == 2) {  // (while the live analyser is still version 2)
      gp::MelodicAnalysis f;
      gp::frozen::analyseMelodicV2(v.x.data(), static_cast<int64_t>(v.x.size()), sr, gp::MelodicSettings{}, f);
      expect(gp::encodeAnalysis(f, "threads") == b4, "analysis: four threads equal the frozen single-thread analyser");
    }
    // 44.1 kHz and a low range (other decimation, other window)
    const scribe_synth::Voice w = voice(4702, 12, 44100);
    gp::ScribePool::get().setThreads(1);
    gp::MelodicSettings lo;
    lo.fminHz = 55;
    gp::MelodicAnalysis c1, c4;
    gp::analyseMelodic(w.x.data(), static_cast<int64_t>(w.x.size()), 44100, lo, c1);
    gp::ScribePool::get().setThreads(4);
    gp::analyseMelodic(w.x.data(), static_cast<int64_t>(w.x.size()), 44100, lo, c4);
    expect(gp::encodeAnalysis(c1, "x") == gp::encodeAnalysis(c4, "x"), "analysis: the same at 44.1 kHz with a low range");
    std::atomic<bool> cancel{true};
    gp::MelodicAnalysis cx;
    expect(!gp::analyseMelodic(w.x.data(), static_cast<int64_t>(w.x.size()), 44100, lo, cx, {}, &cancel) && cx.notes.empty(),
           "analysis: a cancelled run returns nothing");
  }

  // ---- 3. render
  {
    const double sr = 48000;
    const scribe_synth::Voice v = voice(4703, 20, sr);
    auto an = std::make_shared<gp::MelodicAnalysis>();
    pool.setThreads(4);
    gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), sr, gp::MelodicSettings{}, *an);
    std::vector<float> right(v.x);
    for (float& s : right) s *= 0.7f;
    auto audio = std::make_shared<const std::vector<std::vector<float>>>(std::vector<std::vector<float>>{v.x, right});
    sc::SourceRef src{"threads", sr, static_cast<int64_t>(v.x.size()), 2};
    sc::Model m = sc::seedFromAnalysis(*an, src, sc::AnalysisRef{});
    expect(m.notes.size() > 8, "render: a seeded model");
    for (size_t i = 0; i < m.notes.size(); ++i) {
      sc::NoteEdit& n = m.notes[i];
      n.pitch = n.orig + static_cast<float>(static_cast<int>(i % 5) - 2);
      if (i % 4 == 1) n.formant = 1.5f;
      if (i % 6 == 3) n.o1 = static_cast<int64_t>(0.04 * sr);
      if (i % 7 == 2) n.gainDb = -4;
    }
    m.notes[1].pitch = m.notes[1].orig + 0.3f;  // a low-confidence note may take the spectral path
    gp::RenderOptions ro;
    ro.fallbackConfidence = 0.95;  // several notes on the spectral fallback too
    auto takeWith = [&](int threads, int64_t focus) {
      pool.setThreads(threads);
      gp::CurveRenderer r;
      r.prepare(audio, sr, an, ro);
      r.setModel(m);
      const uint64_t jobs = pool.parallelJobs();
      r.render(focus);
      return std::make_pair(r.take(), pool.parallelJobs() > jobs);
    };
    const auto [t1, p1] = takeWith(1, 0);
    const auto [t2, p2] = takeWith(2, 0);
    const auto [t4, p4] = takeWith(4, static_cast<int64_t>(9 * sr));
    const auto [t8, p8] = takeWith(8, static_cast<int64_t>(19 * sr));
    expect(!p1 && p2 && p4 && p8, "render: its segments are handed to the pool when more threads are allowed");
    expect(t1 == t2 && t1 == t4 && t1 == t8, "render: the same take with 1, 2, 4 and 8 threads, from any focus");
    bool moved = false;
    for (size_t k = 0; k < v.x.size() && !moved; ++k) moved = t1[0][k] != v.x[k];
    expect(moved, "render: the edits are heard");

    // A render that is cancelled, then finished: the same take. A render is finished exactly when no segment is dirty.
    const auto dirtyRenderer = [&] {
      auto r = std::make_unique<gp::CurveRenderer>();
      r->prepare(audio, sr, an, ro);
      r->setModel(m);
      return r;
    };
    const auto& whole1 = t1;  // (C++17: a lambda takes no structured binding)
    const auto strict = [&](bool first, size_t left, gp::CurveRenderer& r, const std::string& how) {
      r.render(0);
      expect(!first && left > 0 && r.dirtyCount() == 0, ("render: a cancel leaves segments dirty, the next render finishes them (" + how + ")").c_str());
      expect(r.take() == whole1, ("render: a cancelled render finished later equals a full one (" + how + ")").c_str());
    };
    const size_t whole = dirtyRenderer()->dirtyCount();
    expect(whole > 8, "render: enough dirty segments to cancel part way");
    {  // one thread: cancelled in the 2nd progress call, so two segments are done
      pool.setThreads(1);
      auto r = dirtyRenderer();
      std::atomic<bool> cancel{false};
      int calls = 0;
      const bool first = r->render(0, [&](float) {
        if (++calls == 2) cancel.store(true);
      }, &cancel);
      const size_t left = r->dirtyCount();
      expect(left == whole - 2, "render: one thread stops right after the segment it was cancelled in");
      strict(first, left, *r, "1 thread, part way");
    }
    {  // four threads, cancelled before the start: every thread skips
      pool.setThreads(4);
      auto r = dirtyRenderer();
      const std::atomic<bool> cancel{true};
      const uint64_t jobs = pool.parallelJobs();
      const bool first = r->render(0, {}, &cancel);
      const size_t left = r->dirtyCount();
      expect(pool.parallelJobs() > jobs && left == whole, "render: four threads cancelled before the start render nothing");
      strict(first, left, *r, "4 threads, before the start");
    }
    {  // four threads, cancelled part way: the pool's threads are held until the cancel is set, then they skip the rest
      pool.setThreads(4);
      auto r = dirtyRenderer();
      std::atomic<bool> cancel{false};
      HoldPool hold(pool);
      const uint64_t jobs = pool.parallelJobs();
      int calls = 0;
      const bool first = r->render(0, [&](float) {
        if (++calls != 2) return;
        cancel.store(true);
        hold.release();
      }, &cancel);
      const size_t left = r->dirtyCount();
      expect(hold.held() && pool.parallelJobs() > jobs && left == whole - 2, "render: four threads stop right after the segment they were cancelled in");
      strict(first, left, *r, "4 threads, part way");
    }
    {  // four threads, cancelled when the last segment is done already: the finished render stays finished
      pool.setThreads(4);
      auto r = dirtyRenderer();
      std::atomic<bool> cancel{false};
      bool held = false;
      int calls = 0;
      const bool first = r->render(0, [&](float) {
        if (++calls != 1) return;
        HoldPool hold(pool);  // (its threads have left this render: all the other segments are done)
        held = hold.held();
        cancel.store(true);
      }, &cancel);
      expect(held && first && r->dirtyCount() == 0 && r->take() == t1, "render: a cancel that comes after the last segment keeps the finished take");
    }
    pool.setThreads(4);
    gp::CurveRenderer r;  // four threads, cancelled at a free moment: whatever was done by then, the answer fits it
    r.prepare(audio, sr, an, ro);
    r.setModel(m);
    {
      std::atomic<bool> cancel{false};
      int calls = 0;
      const bool first = r.render(0, [&](float) {
        if (++calls == 2) cancel.store(true);
      }, &cancel);
      const size_t left = r.dirtyCount();
      expect(first == (left == 0), "render: finished exactly when no segment is dirty");
      r.render(0);
      expect(r.dirtyCount() == 0, "render: the next render finishes what a cancel left");
      expect(r.take() == t1, "render: a cancelled render finished later equals a full one (4 threads, at any moment)");
    }

    // An edit after a render on many threads renders only what changed, and equals a fresh render.
    m.notes[m.notes.size() / 2].pitch += 1;
    r.setModel(m);
    r.render(0);
    const int again = r.lastRendered();
    pool.setThreads(1);
    gp::CurveRenderer fresh;
    fresh.prepare(audio, sr, an, ro);
    fresh.setModel(m);
    fresh.render(0);
    expect(again >= 1 && again < static_cast<int>(r.segmentCount()) && r.take() == fresh.take(), "render: an edit renders its own segment and equals a fresh render");
  }
  pool.setThreads(0);
  return finish();
}
