// Gridline tests - c080: the Graticule (gl.scope) "Tabs and inspector" editor.
//  * the editor reads the live instance's ring the way the display does (readLatest / readAt from the
//    UI thread while the audio runs): the audio passes through sample for sample unchanged;
//  * old states are never rewritten: a pre-J-1 scope (11 parameters) keeps the legacy display engine
//    (so it still opens the legacy editor), and every factory preset, the default and the legacy
//    state load back bit-identical and pass audio through bit-exactly;
//  * the editor is 960 design px wide.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Project.h"
#include "../../src/core/Song.h"
#include "../../src/engine/Effects.h"
#include "../../src/packs/utility/utility.h"
#include "../../src/packs/utility/utility_rt.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::utility;

namespace {
std::vector<float> noise(size_t n, uint32_t seed) {
  std::vector<float> v(n);
  for (auto& x : v) {
    seed = seed * 1664525u + 1013904223u;
    x = static_cast<float>(0.6 * ((seed >> 8) / 8388608.0 - 1.0));
  }
  return v;
}
void run(Effect& fx, const PluginState& s, std::vector<float>& L, std::vector<float>& R) {
  ProcessContext c;
  c.sampleRate = 48000, c.tempo = 120, c.playing = true;
  for (size_t i = 0; i < L.size(); i += 256) {
    const int n = static_cast<int>(std::min<size_t>(256, L.size() - i));
    fx.process(s, c, L.data() + i, R.data() + i, n);
  }
}
bool sameParams(const PluginState& a, const PluginState& b) {
  return a.type == b.type && a.params.size() == b.params.size() && std::memcmp(a.params.data(), b.params.data(), a.params.size() * sizeof(a.params[0])) == 0;
}
}  // namespace

int main() {
  const PluginInfo* info = findPlugin("gl.scope");
  expect(info != nullptr, "Graticule is registered");
  if (!info) return finish();
  expect(info->editorWidth == 960, "the Tabs and inspector editor is 960 design px wide");

  // 1. the display reads the live ring from the UI thread while the audio runs: the audio is untouched
  {
    const PluginState st = defaultPluginState("gl.scope");
    auto fx = createEffect("gl.scope");
    auto* u = dynamic_cast<UtilityFx*>(fx.get());
    expect(u != nullptr, "the scope is a utility effect with a ring");
    const StereoRing* ring = u ? u->ring() : nullptr;
    LevelState* lv = u ? u->levels() : nullptr;
    expect(ring && lv, "the editor finds the ring and the levels");
    auto L = noise(48000, 3), R = noise(48000, 4);
    const auto L0 = L, R0 = R;
    std::atomic<bool> stop{false};
    std::thread ui([&] {  // the editor's reads, as the display makes them every frame
      std::vector<float> l(4096), r(4096);
      while (!stop.load()) {
        if (ring) {
          ring->readLatest(l.data(), r.data(), l.size());
          const uint64_t w = ring->written();
          if (w > 960) (void)ring->readAt(w, l.data(), r.data(), 960);
        }
        std::this_thread::yield();
      }
    });
    if (u) run(*fx, st, L, R);
    stop.store(true);
    ui.join();
    expect(L == L0 && R == R0, "the audio passes through sample for sample while the display reads it");
    expect(ring && ring->written() == 48000, "and the ring saw every frame");
  }

  // 2. old states
  {
    // a pre-J-1 scope: 11 parameters, the legacy display engine
    PluginState old;
    old.type = "gl.scope";
    old.params.assign(static_cast<size_t>(kScLegacyCount), 0.f);
    old.params[ScMode] = static_cast<float>(SvSpectrum);
    normalizePluginState(old);
    expect(old.params.size() > static_cast<size_t>(ScEngine) && old.params[ScEngine] < 0.5f,
           "a pre-J-1 scope keeps the legacy display engine (it opens the legacy editor)");
    expect(std::lround(defaultPluginState("gl.scope").params[ScEngine]) == 1, "a new Graticule uses the reference display (the new editor)");

    std::vector<PluginState> states;
    for (size_t k = 0; k < info->presets.size(); ++k) states.push_back(presetState(*info, k));
    states.push_back(defaultPluginState("gl.scope"));
    states.push_back(old);
    bool loads = true, passes = true;
    for (const PluginState& st : states) {
      Song s = makeEmptySong();
      s.mixer[1].slots[0].plugin = st;
      Song back;
      std::string err;
      if (!songFromJson(songToJson(s), back, &err)) {
        loads = false;
        continue;
      }
      const PluginState& got = back.mixer[1].slots[0].plugin;
      loads = loads && sameParams(got, st) && got.data == st.data;
      auto fx = createEffect("gl.scope");
      auto L = noise(9000, 7), R = noise(9000, 8);
      const auto L0 = L, R0 = R;
      run(*fx, got, L, R);
      passes = passes && L == L0 && R == R0;
    }
    expect(loads, "every factory preset, the default and a legacy state load back bit-identical");
    expect(passes, "and pass audio through bit-exactly");
  }
  return finish();
}
