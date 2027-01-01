// Gridline - K-535: the Clock worked out song seconds and bars at the current tempo and the base meter, so
// once the tempo changed in the song both were wrong (a song 10 s at 120 BPM then 20 s at 60 BPM read 40 s at
// its end), and "Since play" bars were played seconds x the current tempo. The song position now goes through
// the song's tempo and meter maps, and since play counts the ticks actually played, each block at its tempo.
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Effects.h"
#include "packs/utility/utility_rt.h"

using namespace gl;
namespace ut = gl::packs::utility;

int main() {
  // 1. Song position: 20 beats at 120 BPM (10 s), then 60 BPM; 4/4 at 96 ppq.
  TempoMap tm;
  tm.setSegments({{0.0, 120.0}, {1920.0, 60.0}}, 96);
  MeterMap mm;
  mm.setConstant(4, 4, 96);
  const ut::ClockPos p = ut::clockSongPos(3840, tm, mm);
  const double atCurrent = 3840.0 / 96 * 60.0 / 60.0;  // the old law at the tempo there (60 BPM)
  std::printf("# tick 3840: %.3f s (the old law at the current tempo: %.3f s), bar %lld beat %lld tick %lld\n", p.seconds, atCurrent,
              static_cast<long long>(p.bar), static_cast<long long>(p.beat), static_cast<long long>(p.tick));
  expect(std::fabs(p.seconds - 30.0) < 1e-9, "clock: seconds follow the tempo map (10 s + 20 s)");
  expect(p.bar == 11 && p.beat == 1 && p.tick == 0, "clock: bar 11 beat 1 at tick 3840 in 4/4");
  // 2. Since play: 1 s at 120 BPM, then 1 s at 60 BPM = 2 + 1 beats = 288 ticks.
  auto fx = createEffect("gl.clock");
  auto* u = dynamic_cast<ut::UtilityFx*>(fx.get());
  expect(u != nullptr, "clock: created");
  if (!u) return finish();
  PluginState st = defaultPluginState("gl.clock");
  ProcessContext ctx;
  ctx.sampleRate = 48000, ctx.ppq = 96, ctx.playing = true;
  std::vector<float> L(480), R(480);
  for (int b = 0; b < 200; ++b) {
    ctx.tempo = b < 100 ? 120 : 60;
    fx->process(st, ctx, L.data(), R.data(), 480);
  }
  const ut::TransportState* ts = u->transport();
  const double ticks = ts ? ts->playedTicks.load() : -1;
  const double oldLaw = ts ? static_cast<double>(ts->playedSamples.load()) / 48000.0 * 60.0 / 60.0 * 96 : -1;
  std::printf("# since play: %.2f ticks played (seconds x the current tempo: %.2f)\n", ticks, oldLaw);
  expect(std::fabs(ticks - 288.0) < 1e-6, "clock: since play counts the ticks played at each tempo");
  return finish();
}
