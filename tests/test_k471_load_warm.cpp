// Gridline - K-471 P7: opening a project warms its built-in effects up on the loader's warm threads.
// An effect whose first block allocates (a Delay's lines, a reverb's, an EQ's designs) used to be warmed
// up on the interface thread: in the frame that swaps the project in, then in the loader's own slices,
// one per unit. Now the loader hands those warm-ups to threads of its own while the interface draws.
// - Ordering: the load stays Preparing while any warm-up is unfinished, so the prepared runtimes reach
//   adoptPreloaded() and a build (and through it the audio thread) only fully warmed; the build after
//   the swap warms up none, and the interface thread warmed none either.
// - Cancel in the middle of the warm-ups returns at once, the open project untouched.
// - A device rate that changed between the load and the swap: the first build warms them up again.
// - Every listed type warmed on one thread and then played on another (an audio thread), the warmed
//   instance sounding as a fresh one warmed in place (run under TSan and ASan: no race, no misuse).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <thread>
#include <vector>
#include "../src/core/PluginInfo.h"
#include "../src/core/Project.h"
#include "../src/core/Song.h"
#include "../src/engine/Effects.h"
#include "../src/engine/Program.h"
#include "../src/engine/ProjectLoad.h"
#include "Check.h"

using namespace gl;
using projload::Loader;
using projload::Phase;
namespace fs = std::filesystem;

// Allocations of this thread while gCount is set.
static thread_local bool gCount = false;
static thread_local size_t gAllocs = 0;
void* operator new(std::size_t n) {
  if (gCount) ++gAllocs;
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) { return ::operator new(n); }
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11  // (GCC 11 added this warning)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"  // the replaced operator new is malloc
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

namespace {

// Built-in effects whose first block allocates (Program.cpp allocatesInFirstBlock), the ones the loader
// warms up on its threads.
const char* const kListed[] = {"gl.chorus", "gl.delay", "gl.eq", "gl.geq", "gl.reverb", "gl.timegate", "gl.vocoder"};

Song project(int& listed) {
  Song s;
  s.mixer.clear();
  MixerTrack master;
  master.id = s.allocateId();
  master.name = "Master";
  master.slots.resize(kDefaultEffectSlots);
  master.slots[0].plugin = defaultPluginState("gl.delay");
  s.mixer.push_back(master);
  listed = 1;
  for (int t = 0; t < 4; ++t) {
    MixerTrack m;
    m.id = s.allocateId();
    m.name = "Insert " + std::to_string(t + 1);
    m.slots.resize(kDefaultEffectSlots);
    int k = 0;
    for (const char* ty : kListed) {
      if (k >= static_cast<int>(m.slots.size())) break;
      m.slots[static_cast<size_t>(k++)].plugin = defaultPluginState(ty);
      ++listed;
    }
    s.mixer.push_back(m);
  }
  Channel c;
  c.id = s.allocateId();
  c.name = "Lead";
  c.plugin = defaultPluginState("gl.synth");
  c.mixerTrack = master.id;
  s.channels.push_back(c);
  return s;
}

std::vector<float> play(Effect& fx, const PluginState& s) {
  ProcessContext ctx;
  ctx.sampleRate = 48000.0;
  ctx.tempo = 120.0;
  std::vector<float> out, l(256), r(256);
  for (int b = 0; b < 40; ++b) {
    for (int i = 0; i < 256; ++i) l[static_cast<size_t>(i)] = r[static_cast<size_t>(i)] = b < 4 ? 0.5f * std::sin(0.05f * static_cast<float>(b * 256 + i)) : 0.f;
    fx.process(s, ctx, l.data(), r.data(), 256);
    out.insert(out.end(), l.begin(), l.end());
    out.insert(out.end(), r.begin(), r.end());
  }
  return out;
}

}  // namespace

int main() {
  const fs::path dir = fs::temp_directory_path() / ("gridline_k471_load_warm_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directories(dir);
  int listed = 0;
  const Song fresh = project(listed);
  const std::string path = (dir / "warm.gridline.json").string();
  expect(saveProject(path, fresh), "fixture project saved");

  // ---- a whole load, each warm-up slowed down: Ready waits for all of them ----
  {
    Loader L;
    projload::Request r;
    r.path = path;
    r.sampleRate = 48000.0;
    r.devWarmDelayMs = 20;
    L.start(r);
    int steps = 0, readyEarly = 0, sawPending = 0, nameless = 0, warming = 0;
    while (L.step(0.004) && steps < 200000) {
      ++steps;
      if (L.warmFinished() < L.warmQueued()) ++sawPending;
      if (L.phase() == Phase::Preparing) {  // what the window says
        const projload::Now n = L.now();
        nameless += n.kind == projload::Now::Kind::Sample && n.name.empty() ? 1 : 0;
        warming += n.kind == projload::Now::Kind::Warming && n.index >= 1 && n.index <= n.count ? 1 : 0;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (L.phase() == Phase::Ready && L.warmFinished() < L.warmQueued()) ++readyEarly;
    std::printf("# %d listed effects; %d warm-ups queued, %d finished; %d steps saw warm-ups pending\n", listed, L.warmQueued(),
                L.warmFinished(), sawPending);
    expect(L.phase() == Phase::Ready, "the load is ready");
    std::printf("# steps saying \"Loading sample\" without a name: %d; saying the effects are being made ready: %d\n", nameless, warming);
    expect(nameless == 0 && warming > 0, "while only effects are left, the window says so, not a sample without a name");
    expect(L.warmQueued() == listed, "every listed built-in effect is warmed up on a warm thread");
    expect(sawPending > 0 && readyEarly == 0 && L.warmFinished() == L.warmQueued(),
           "the load stays Preparing until every warm-up has finished");
    ProgramBuilder& pre = L.prepared();
    expect(pre.preloadFxWarmUps() == 0, "the interface thread warmed up no effect while preparing");
    const Song& s = L.result().song;
    int warmed = 0, total = 0;
    for (const auto& m : s.mixer)
      for (size_t k = 0; k < m.slots.size(); ++k)
        if (!m.slots[k].plugin.empty())
          if (auto rt = pre.effectRuntime(m.id, static_cast<int>(k))) ++total, warmed += rt->warmed ? 1 : 0;
    expect(total == listed && warmed == total, "every prepared effect is warmed when the load is ready");
    ProgramBuilder target;
    target.setSampleRate(r.sampleRate);  // (as the app: the rate the load was started with)
    target.adoptPreloaded(std::move(pre));
    auto prog = target.build(s);
    expect(prog != nullptr && target.buildFxWarmUps() == 0, "the build after the swap warms up none");
  }

  // ---- the device's sample rate changes between the load and the swap ----
  // Warmed for the old rate, an effect would allocate again in its first block, on the audio thread: the
  // first build warms every one up again at its own rate, whichever of the two calls comes first; a
  // later build none (the runtimes are the audio thread's by then).
  for (const bool rateFirst : {true, false}) {
    const std::string tag = rateFirst ? " (rate, then adopt)" : " (adopt, then rate)";
    Loader L;
    projload::Request r;
    r.path = path;
    r.sampleRate = 48000.0;
    L.start(r);
    L.finish();
    ProgramBuilder target;
    if (rateFirst) target.setSampleRate(96000.0);
    target.adoptPreloaded(std::move(L.prepared()));
    if (!rateFirst) target.setSampleRate(96000.0);
    const Song& s = L.result().song;
    auto prog = target.build(s);
    std::printf("# loaded at 48 kHz, built at 96 kHz: %d of %d effects warmed up by the build%s\n", static_cast<int>(target.buildFxWarmUps()), listed, tag.c_str());
    expect(prog != nullptr && target.buildFxWarmUps() == static_cast<uint64_t>(listed), ("the first build warms them all up at the new rate" + tag).c_str());
    const uint64_t before = target.buildFxWarmUps();
    auto again = target.build(s);
    expect(again != nullptr && target.buildFxWarmUps() == before, ("the next build warms up none" + tag).c_str());
  }

  // ... and that second warm-up leaves nothing to allocate in the first block at the new rate.
  {
    size_t once = 0;
    for (const char* ty : kListed) {
      const PluginState st = defaultPluginState(ty);
      size_t made[2] = {0, 0};
      for (const int second : {0, 1}) {
        std::unique_ptr<Effect> fx = createEffect(ty);
        ChannelAux aux;
        warmUpBuiltin(*fx, ty, st, aux, 48000.0);
        if (second) warmUpBuiltin(*fx, ty, st, aux, 96000.0);
        ProcessContext ctx;
        ctx.sampleRate = 96000.0;
        ctx.tempo = 120.0;
        std::vector<float> l(256, 0.1f), rr(256, 0.1f);
        gAllocs = 0;
        gCount = true;
        fx->process(st, ctx, l.data(), rr.data(), 256);
        gCount = false;
        made[second] = gAllocs;
      }
      std::printf("# %s, warmed at 48 kHz, first block at 96 kHz: %zu allocations; warmed again at 96 kHz: %zu\n", ty, made[0], made[1]);
      once += made[0];
      expect(made[1] == 0, (std::string(ty) + ": warmed again at the new rate, its first block allocates nothing").c_str());
    }
    expect(once > 0, "without the second warm-up some do allocate there (the case is real)");
  }

  // ---- an effect that needs no warm-up: preload does not prepare its data (the build does, once) ----
  {
    Song one = fresh;
    for (MixerTrack& m : one.mixer)
      for (EffectSlot& e : m.slots) e.plugin = PluginState{};
    one.mixer[0].slots[0].plugin = defaultPluginState("gl.comp");
    one.mixer[0].slots[1].plugin = defaultPluginState("gl.delay");
    ProgramBuilder b;
    int made = 0;
    for (int slot = 0; slot < 2; ++slot) made += b.preload(one, {true, one.mixer[0].id, slot, one.mixer[0].slots[static_cast<size_t>(slot)].plugin.type}) ? 1 : 0;
    expect(made == 2, "a Compressor and a Delay are preloaded");
    expect(b.preloadFxAux() == 1, "only the Delay, which is warmed up, gets its prepared data early");
  }

  // ---- cancel while warm-ups are running ----
  {
    Loader L;
    projload::Request r;
    r.path = path;
    r.devWarmDelayMs = 200;
    L.start(r);
    int steps = 0;
    while (L.step(0.004) && L.warmQueued() < 3 && steps < 200000) {
      ++steps;
      std::this_thread::sleep_for(std::chrono::milliseconds(1));  // (without it the steps ran out while the file was still being read)
    }
    const bool pending = L.warmFinished() < L.warmQueued();
    std::printf("# before the cancel: phase %d after %d steps, %d warm-ups queued, %d finished\n", static_cast<int>(L.phase()), steps, L.warmQueued(), L.warmFinished());
    const auto t0 = std::chrono::steady_clock::now();
    L.cancel();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("# cancel with warm-ups pending took %.1f ms\n", ms);
    expect(pending && L.phase() == Phase::Cancelled, "a load cancelled during its warm-ups is cancelled");
    expect(ms < 1000.0, "the cancel does not wait for the queued warm-ups (at most the running ones)");
  }

  // ---- every listed type: warmed on one thread, played on another ----
  for (const char* ty : kListed) {
    const PluginState st = defaultPluginState(ty);
    auto rt = std::make_shared<EffectRuntime>();
    rt->type = ty;
    rt->fx = createEffect(ty);
    std::unique_ptr<Effect> ref = createEffect(ty);
    if (!rt->fx || !ref) {
      expect(false, (std::string(ty) + ": made").c_str());
      continue;
    }
    ChannelAux aux;
    std::thread warmer([&] { runWarmJob(rt, st, aux, 48000.0); });
    warmer.join();
    std::vector<float> played;
    std::thread audio([&] { played = play(*rt->fx, st); });
    audio.join();
    warmUpBuiltin(*ref, ty, st, aux, 48000.0);
    const std::vector<float> inPlace = play(*ref, st);
    bool finite = true;
    for (float v : played) finite = finite && std::isfinite(v);
    expect(rt->warmed && finite && played == inPlace,
           (std::string(ty) + ": warmed on a thread, played on another, sample for sample as warmed in place").c_str());
  }

  std::error_code ec;
  fs::remove_all(dir, ec);
  return finish();
}
