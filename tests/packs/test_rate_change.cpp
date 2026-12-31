// Gridline - every built-in instrument and effect (defaults and factory presets) while the sound device changes its
// rate: it runs on at the new rate at once (the engine takes the device's rate before the project is prepared again
// for it), then is prepared for it. Nothing is written outside a buffer (every block of memory in this test has guard
// bytes round it, checked when it is freed) and the output stays finite.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Effects.h"
#include "../../src/engine/Generators.h"
#include "../../src/engine/Program.h"
#include "../../src/packs/Packs.h"
#include "../Check.h"
#include "../GuardedNew.h"

using namespace gl;

namespace {

struct Found {
  long damaged = 0;
  bool finite = true;
  double at = 0;  // where it first was not: the rate, the block after the change
  int block = 0;
};

Found run(const PluginInfo& info, const PluginState& st) {
  Found f;
  const long before = tDamaged;
  {
    std::unique_ptr<Generator> g;
    std::unique_ptr<Effect> fx;
    ChannelAux aux;
    if (info.kind == PluginKind::Generator) {
      g = createGenerator(st.type);
      prepareChannelAux(st, aux);
    } else {
      fx = createEffect(st.type);
      packs::prepareAux(st, aux);
    }
    constexpr int kMost = 1024;
    std::vector<float> L(kMost), R(kMost);
    ProcessContext c;
    c.tempo = 128, c.ppq = 96, c.playing = true, c.offline = false;
    uint32_t id = 0, noise = 4711;
    bool first = true;
    const char* fixed = std::getenv("GL_RATE_FIXED");  // debugging aid: the same rate throughout
    struct Device {
      double rate;
      int block;
    };
    // (a device brings its own block size with its rate; notes and tails sound on through every change)
    for (const Device d : {Device{192000, 480}, {44100, 256}, {96000, 1024}, {16000, 160}, {48000, 512}, {22050, 333}, {44100, 480}}) {
      const double sr = fixed ? std::atof(fixed) : d.rate;
      const int kBlock = d.block;
      const int blocks = static_cast<int>(0.12 * sr / kBlock) + 2;
      if (first && g) g->prepareHost(st, sr);
      if (first && fx) fx->prepareHost(st, sr);
      first = false;
      c.sampleRate = sr;
      for (int k = 0; k < blocks; ++k) {
        if (k == 3 && g) g->prepareHost(st, sr);  // the project, prepared for the new rate
        if (k == 3 && fx) fx->prepareHost(st, sr);
        if (g) {
          if (k == 1) ++id, g->noteOn(id, 48 + 7 * (id % 4), 0.8f, 5);
          if (k == 4 && id > 1) g->noteOff(id - 1, kBlock / 3);  // (one note always sounds through a change)
          std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
          g->process(st, aux, c, L.data(), R.data(), kBlock);
        } else if (fx) {
          for (int i = 0; i < kBlock; ++i) {
            noise ^= noise << 13, noise ^= noise >> 17, noise ^= noise << 5;
            L[static_cast<size_t>(i)] = static_cast<float>(static_cast<int32_t>(noise)) * (0.3f / 2147483648.0f);
            R[static_cast<size_t>(i)] = -0.7f * L[static_cast<size_t>(i)];
          }
          fx->processAux(st, aux, c, L.data(), R.data(), kBlock);
        }
        const bool was = f.finite;
        for (int i = 0; i < kBlock; ++i) f.finite = f.finite && std::isfinite(L[static_cast<size_t>(i)]) && std::isfinite(R[static_cast<size_t>(i)]);
        if (was && !f.finite) f.at = sr, f.block = k;
        c.tick += kBlock * (c.tempo * c.ppq / 60.0) / sr;
      }
    }
  }
  f.damaged = tDamaged - before;
  return f;
}

}  // namespace

int main() {
  {  // the guards themselves
    auto* p = new char[100];
    volatile char* q = p;
    q[100] = 1;
    delete[] p;
    expect(gDamaged.load() == 1, "a write one byte past the end is found");
    gDamaged = 0, tDamaged = 0;
    // (the no-throw forms are guarded too, and give null when there is no memory: a C++ library's own forms are neither)
    auto* one = new (std::nothrow) char;
    auto* many = new (std::nothrow) char[100];
    q = one, q[1] = 1;
    q = many, q[100] = 1;
    delete one;
    delete[] many;
    expect(gDamaged.load() == 2, "a write one byte past the end of memory asked for without exceptions is found");
    gDamaged = 0, tDamaged = 0;
    volatile size_t tooMuch = SIZE_MAX / 2;
    void* none = ::operator new(tooMuch, std::nothrow);
    void* nones = ::operator new[](tooMuch, std::nothrow);
    void* aligned = ::operator new(tooMuch, std::align_val_t(64), std::nothrow);
    expect(!none && !nones && !aligned, "with no memory left, the forms without exceptions give null");
    ::operator delete(none), ::operator delete[](nones), ::operator delete(aligned, std::align_val_t(64));
  }
  struct Job {
    const PluginInfo* info;
    PluginState st;
    std::string name;
    Found found;
  };
  std::vector<Job> jobs;
  const char* only = std::getenv("GL_RATE_TYPE");  // debugging aid
  for (const PluginInfo& info : pluginCatalog()) {
    if (info.kind == PluginKind::NoteFx || isHostedType(info.type) || (only && info.type != only)) continue;
    for (size_t p = 0; p <= info.presets.size(); ++p) {
      Job j{&info, p == 0 ? defaultPluginState(info.type) : presetState(info, p - 1), info.type, {}};
      if (p) j.name += " / " + info.presets[p - 1].name;
      if (info.usesSample && j.st.data.empty()) j.st.data = "builtin:snare";
      jobs.push_back(std::move(j));
    }
  }
  std::atomic<size_t> next{0};
  std::vector<std::thread> ts;
  for (unsigned k = 0; k < std::min(4u, std::max(1u, std::thread::hardware_concurrency())); ++k)
    ts.emplace_back([&] {
      for (size_t i; (i = next.fetch_add(1)) < jobs.size();) jobs[i].found = run(*jobs[i].info, jobs[i].st);
    });
  for (std::thread& t : ts) t.join();
  std::set<std::string> bad, wild;
  for (const Job& j : jobs) {
    if (j.found.damaged) bad.insert(j.info->type), std::printf("# %s: %ld blocks of memory written past their ends\n", j.name.c_str(), j.found.damaged);
    if (!j.found.finite) wild.insert(j.info->type), std::printf("# %s: output not finite, first at %.0f Hz, block %d\n", j.name.c_str(), j.found.at, j.found.block);
  }
  std::printf("# %zu states of the built-in instruments and effects through seven rates\n", jobs.size());
  expect(!jobs.empty() && (only || jobs.size() > 200), "every built-in instrument and effect with its presets");
  expect(bad.empty(), "no write outside a buffer, whatever the device's rate changes to (a headset's 16 kHz too)");
  expect(wild.empty(), "the output stays finite");
  expect(gDamaged.load() == 0, "... nor in what they share");
  return finish();
}
