// K-529 (found by the K-528 full ctest): Stop that returns to the set position showed the stopped spot. stop()
// puts the position back at once on the UI side, but an audio block already under way (its commands read before
// the Stop arrived) then published its own playhead over it, and that stood until the next block ran the Stop.
// Under load the next block came late and gh92_stop_return_app read the stopped spot (1002, not the set 768).
// Here a test hook holds an audio block right after it has read its commands; Stop is pressed then, the block
// is let go: from the moment stop() returns, the position must read the set position, never the stopped spot.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/Project.h"
#include "engine/AudioEngine.h"
#include "engine/Render.h"

namespace {

gl::Document makeDoc() {
  gl::Document d(gl::makeEmptySong());
  d.setParam(gl::songParam(gl::SongParam::Tempo), 120.0, false);
  const gl::Song& s = d.song();
  const gl::ObjectId pat = s.patterns[0].id;
  const gl::ObjectId kick = d.addChannel("kick", "gl.kick");
  for (int st = 0; st < 16; st += 4) d.setStep(pat, kick, st, 127);
  d.addClip(pat, 0, 7 * d.song().barTicks());  // 8 bars
  return d;
}

struct Hold {  // the audio block held after it read its commands
  std::atomic<bool> armed{false}, reached{false}, release{false};
};
void holdHook(void* ctx) {
  Hold& h = *static_cast<Hold*>(ctx);
  if (!h.armed.exchange(false)) return;
  h.reached.store(true);
  const auto t0 = std::chrono::steady_clock::now();
  while (!h.release.load() && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5)) std::this_thread::yield();
}

template <class F>
bool waitFor(F f) {
  const auto t0 = std::chrono::steady_clock::now();
  while (!f())
    if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(5)) return false;
  return true;
}

void testStopDuringABlock(bool viaStopPressed) {
  gl::Document doc = makeDoc();
  gl::ProgramBuilder builder;
  gl::AudioEngine eng(44100);
  eng.setProgram(builder.build(doc.song()));
  eng.setMode(gl::PlayMode::Song);
  eng.setReturnToSeek(true);
  const double bar = static_cast<double>(doc.song().barTicks());
  const double seek = 2 * bar;
  eng.setPosition(static_cast<gl::Tick>(seek));  // the set position (a ruler click)
  Hold hold;
  eng.setAfterDrainHookForTest(&holdHook, &hold);

  std::atomic<bool> done{false};
  std::thread audio([&] {  // the audio thread: one block after another
    std::vector<float> L(256), R(256);
    while (!done.load(std::memory_order_relaxed)) eng.process(L.data(), R.data(), 256);
  });

  int cycles = 0, stale = 0, broken = 0;
  double worst = 0;
  for (int c = 0; c < 50; ++c) {
    eng.play();
    if (!waitFor([&] { return eng.position() > seek + 0.05 * bar; })) {
      ++broken;
      break;
    }
    hold.reached.store(false);
    hold.release.store(false);
    hold.armed.store(true);
    if (!waitFor([&] { return hold.reached.load(); })) {  // a block is under way: its commands are read
      ++broken;
      break;
    }
    if (viaStopPressed) eng.stopPressed();
    else eng.stop();
    const double first = eng.position();
    hold.release.store(true);  // the block finishes and publishes
    bool bad = first != seek;
    double off = std::fabs(first - seek);
    const auto s0 = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - s0 < std::chrono::milliseconds(5)) {
      const double p = eng.position();
      if (p != seek) bad = true, off = std::max(off, std::fabs(p - seek));
    }
    stale += bad ? 1 : 0;
    worst = std::max(worst, off);
    ++cycles;
    if (!waitFor([&] { return !eng.playing() && eng.position() == seek; })) ++broken;  // the Stop lands
  }
  done.store(true);
  audio.join();
  eng.setAfterDrainHookForTest(nullptr, nullptr);  // after the last block: one under way still reads the hook's context
  std::printf("k529 %s: %d cycles, %d showed the stopped spot (worst %.0f ticks off the set position), %d broken\n",
              viaStopPressed ? "stopPressed" : "stop", cycles, stale, worst, broken);
  expect(broken == 0 && cycles == 50, viaStopPressed ? "Stop button: every cycle played, held a block and stopped"
                                                     : "stop(): every cycle played, held a block and stopped");
  expect(stale == 0, viaStopPressed ? "Stop button: from the moment Stop returns, the position reads the set position (never the stopped spot)"
                                    : "stop(): from the moment Stop returns, the position reads the set position (never the stopped spot)");
}

}  // namespace

int main() {
  testStopDuringABlock(false);
  testStopDuringABlock(true);
  return finish();
}
