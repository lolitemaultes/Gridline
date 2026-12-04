// Gridline tests - c080: the Tracer (gl.delay) "Echo stage" editor's echo picture (core/TracerEcho.h).
//  * the picture is the engine's own response to one hit: the first echo at the delay time, the
//    decay per echo from the feedback, for every engine a state can be saved with;
//  * it renders on the calling (UI) thread only, never on the audio thread, at most `budget` samples
//    per call (the cost cap), and the live instance's audio is sample for sample the same with or
//    without a picture rendering beside it;
//  * old states (every factory preset, a state of each engine) are never rewritten by the editor's
//    picture and load back bit-identical.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/PluginParams.h"
#include "../../src/core/Project.h"
#include "../../src/core/Song.h"
#include "../../src/core/TracerEcho.h"
#include "../../src/engine/Effects.h"

using namespace gl;
using namespace gl::pp;

namespace {
constexpr double kSr = 48000;
struct Buf {
  std::vector<float> L, R;
};
Buf burst() {
  Buf b;
  const size_t n = static_cast<size_t>(kSr * 1.5);
  b.L.assign(n, 0.f), b.R.assign(n, 0.f);
  uint32_t seed = 11;
  for (size_t i = 0; i < static_cast<size_t>(kSr * 0.05); ++i) {
    seed = seed * 1664525u + 1013904223u;
    b.L[i] = static_cast<float>(0.5 * ((seed >> 8) / 8388608.0 - 1.0));
    seed = seed * 1664525u + 1013904223u;
    b.R[i] = static_cast<float>(0.5 * ((seed >> 8) / 8388608.0 - 1.0));
  }
  return b;
}
// The live instance as the mixer runs it (256-sample blocks).
Buf live(const PluginState& s) {
  Buf b = burst();
  auto fx = createEffect(s.type);
  ProcessContext ctx;
  ctx.sampleRate = kSr, ctx.tempo = 120, ctx.playing = true;
  for (size_t i = 0; i < b.L.size(); i += 256) {
    const int n = static_cast<int>(std::min<size_t>(256, b.L.size() - i));
    fx->process(s, ctx, b.L.data() + i, b.R.data() + i, n);
  }
  return b;
}
bool same(const Buf& a, const Buf& b) {
  return a.L.size() == b.L.size() && std::memcmp(a.L.data(), b.L.data(), a.L.size() * sizeof(float)) == 0 &&
         std::memcmp(a.R.data(), b.R.data(), a.R.size() * sizeof(float)) == 0;
}
PluginState engineState(int engine) {
  PluginState s = defaultPluginState("gl.delay");
  s.params[DlyModel] = static_cast<float>(engine);
  s.params[DlyWet] = 0.8f, s.params[DlyFeedback] = 0.5f;
  return s;
}
// Renders a whole picture of `st` (UI side), counting the update() calls.
const tracer::EchoShape& picture(tracer::EchoPicture& p, const PluginState& st, int* calls = nullptr, size_t budget = tracer::EchoPicture::kDefaultBudget) {
  int n = 0;
  while (!p.update(st, kSr, 120, budget) && p.busy() && n < 100000) ++n;
  if (calls) *calls = n + 1;
  return p.shown();
}
}  // namespace

int main() {
  const PluginInfo* info = findPlugin("gl.delay");
  expect(info != nullptr, "Tracer is registered");
  if (!info) return finish();
  expect(info->editorWidth == 960, "the Echo stage editor is 960 design px wide");

  // 1. the picture is the engine's response: a quarter note at 120 BPM, 62.5 % feedback (the default)
  {
    tracer::EchoPicture p;
    expect(!p.shown().valid, "no picture before the first render");
    const tracer::EchoShape& e = picture(p, defaultPluginState("gl.delay"));
    expect(e.valid, "the default state's picture finishes");
    expect(std::fabs(e.tap - 0.5) < 0.003, "its first echo is at the delay time (1/4 at 120 BPM: 0.5 s)");
    expect(e.perEcho < -2 && e.perEcho > -9, "each echo is quieter than the one before (62.5 % feedback)");
    const double def = e.perEcho;
    tracer::EchoPicture q;
    PluginState low = defaultPluginState("gl.delay");
    low.params[DlyFeedback] = 0.3f;
    expect(picture(q, low).perEcho < def - 3, "less feedback: a steeper decay per echo");
    expect(e.span > e.tap * 3 && e.span <= tracer::EchoPicture::kMaxSeconds, "the picture spans several echoes, within the cap");
    expect(tracer::echoNote(e, "1/4").find("every 1/4") == 0, "the card note names the time");
    expect(!p.update(defaultPluginState("gl.delay"), kSr, 120), "an unchanged state renders nothing more");
  }
  // every engine a state can be saved with draws its echoes
  for (int engine : {0, 1, 2, 3}) {
    tracer::EchoPicture p;
    const tracer::EchoShape& e = picture(p, engineState(engine));
    expect(e.valid && e.tap > 0.05, ("engine " + std::to_string(engine) + ": the picture shows its echoes").c_str());
  }

  // 2. cost cap: at most `budget` samples per call, and the whole render is bounded
  {
    tracer::EchoPicture p;
    PluginState st = defaultPluginState("gl.delay");
    st.params[DlyFeedback] = 1.0f;  // never dies away: the render stops at the cap
    bool capped = true;
    int calls = 0;
    while (calls < 100000) {
      const uint64_t before = tracer::EchoPicture::renderedSamples();
      const bool done = p.update(st, kSr, 120, 1000);
      capped = capped && tracer::EchoPicture::renderedSamples() - before <= 1000;
      ++calls;
      if (done || !p.busy()) break;
    }
    expect(capped, "one update() renders at most its budget");
    expect(p.shown().valid && static_cast<double>(calls) * 1000 <= kSr * tracer::EchoPicture::kMaxSeconds + 1000,
           "a picture that never dies away stops at the length cap");
  }

  // 3. never on the audio thread: the mixer's own processing renders no picture, and a picture
  //    rendering on the UI thread beside a running audio thread is rendered by the UI thread only
  {
    const uint64_t before = tracer::EchoPicture::renderedSamples();
    (void)live(defaultPluginState("gl.delay"));
    expect(tracer::EchoPicture::renderedSamples() == before, "the audio path (Effect::process) renders no echo picture");

    const PluginState st = engineState(1);
    std::atomic<bool> stop{false};
    std::thread::id audioId;
    Buf withPicture;
    std::thread audio([&] {
      audioId = std::this_thread::get_id();
      withPicture = live(st);
      while (!stop.load()) std::this_thread::yield();
    });
    tracer::EchoPicture p;
    PluginState edited = st;
    for (int i = 0; i < 6; ++i) {  // the editor moving the feedback knob while the audio runs
      edited.params[DlyFeedback] = 0.2f + 0.1f * static_cast<float>(i);
      picture(p, edited);
    }
    stop.store(true);
    audio.join();
    expect(tracer::EchoPicture::lastRenderThread() == std::this_thread::get_id(), "the picture is rendered on the UI thread");
    expect(tracer::EchoPicture::lastRenderThread() != audioId, "and never on the audio thread");
    expect(same(withPicture, live(st)), "the live instance sounds sample for sample the same while a picture renders");
  }

  // 4. old states: every factory preset and a state of each engine, never rewritten, load back identical
  {
    std::vector<PluginState> states;
    for (size_t k = 0; k < info->presets.size(); ++k) states.push_back(presetState(*info, k));
    for (int engine : {0, 1, 2, 3}) states.push_back(engineState(engine));
    PluginState shortOld = engineState(0);  // an old project's shorter parameter list
    shortOld.params.resize(static_cast<size_t>(DlyModel) + 1);
    normalizePluginState(shortOld);
    states.push_back(shortOld);
    bool untouched = true, loads = true, sound = true;
    for (const PluginState& st : states) {
      const PluginState copy = st;
      tracer::EchoPicture p;
      picture(p, st);
      untouched = untouched && copy.params.size() == st.params.size() &&
                  std::memcmp(copy.params.data(), st.params.data(), st.params.size() * sizeof(st.params[0])) == 0 && copy.data == st.data;
      Song s = makeEmptySong();
      s.mixer[1].slots[0].plugin = st;
      Song back;
      std::string err;
      if (!songFromJson(songToJson(s), back, &err)) {
        loads = false;
        continue;
      }
      const PluginState& got = back.mixer[1].slots[0].plugin;
      loads = loads && got.type == st.type && got.params.size() == st.params.size() &&
              std::memcmp(got.params.data(), st.params.data(), st.params.size() * sizeof(st.params[0])) == 0;
      sound = sound && same(live(st), live(got));
    }
    expect(untouched, "the echo picture never writes the state it shows (every preset, every engine)");
    expect(loads, "every old state loads back bit-identical");
    expect(sound, "and renders sample for sample the same");
  }
  return finish();
}
