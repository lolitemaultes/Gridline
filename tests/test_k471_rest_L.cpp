// Gridline - K-471 (0.8.0): after a stop, every effect of the big benchmark project L comes to rest within
// 40 seconds of the project's own time.
//
// k471_idle_budget_L looks at the running app 40 clock seconds after it opened L. A computer that needs
// longer than real time for L while every effect still rings fails that, however well the effects behave.
// This one plays L offline, stopped, and counts engine seconds, so the machine's speed does not matter.
//   gridline_tests_k471_rest_L [limit seconds, default 40]
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "Check.h"
#include "engine/AudioEngine.h"
#include "engine/BenchSongs.h"
#include "engine/Program.h"

using namespace gl;

int main(int argc, char** argv) {
  const double limit = argc > 1 ? std::atof(argv[1]) : 40.0;
  Song s;
  std::string err;
  expect(benchsongs::make("L", s, &err), ("L is made: " + err).c_str());
  constexpr int kRate = 48000, kBlock = 256;
  constexpr int kLook = kRate / kBlock / 10;  // the effects are looked at about every 0.1 s
  ProgramBuilder b;
  b.setSampleRate(kRate);
  AudioEngine e(kRate);
  e.setThreads(1);
  e.setProgram(b.build(s));
  e.setCallCounting(true);
  e.setMode(PlayMode::Song);
  const auto prog = e.program();
  struct Fx {
    std::string name;
    EffectRuntime* rt;
    uint64_t calls = 0;
    double at = 0;  // when it last ran, engine seconds
  };
  std::vector<Fx> fx;
  for (size_t m = 0; m < prog->mixer.size(); ++m)
    for (const auto& sl : prog->mixer[m].slots)
      if (sl.rt) fx.push_back({"track " + std::to_string(m) + " " + sl.rt->type, sl.rt.get()});
  std::vector<float> l(kBlock), r(kBlock);
  double t = 0, last = 0;
  int ran = 0;
  while (t < limit + 5 && t < last + 5) {  // (all resting for 5 s: nothing wakes them while stopped)
    for (int i = 0; i < kLook; ++i) e.process(l.data(), r.data(), kBlock);
    t += static_cast<double>(kLook) * kBlock / kRate;
    for (Fx& f : fx)
      if (const uint64_t c = f.rt->dspCalls.load(); c != f.calls) {
        ran += f.calls == 0 ? 1 : 0;
        f.calls = c, f.at = last = t;
      }
  }
  const Fx* late = nullptr;
  int after = 0;
  for (const Fx& f : fx) {
    if (!late || f.at > late->at) late = &f;
    after += f.at > limit ? 1 : 0;
  }
  std::printf("# %zu effects, %d ran; the last to rest: %s after %.1f s of engine time; %d after %.0f s\n", fx.size(), ran,
              late ? late->name.c_str() : "none", late ? late->at : 0.0, after, limit);
  expect(fx.size() > 300 && ran > 300, "L's effects ran at first (they are counted)");
  expect(after == 0 && last <= limit, "every effect rests within the limit, in engine seconds");
  return finish();
}
