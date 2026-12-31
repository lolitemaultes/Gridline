// Gridline - K-535: Loupe's recorder kept its pre-roll history when it was armed again with the same pre-roll
// size, so a re-armed take could start with audio from the earlier arming (seconds or minutes old). Arming now
// starts the pre-roll history afresh (the buffer is kept when its size is unchanged).
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "packs/edison/edison.h"

using namespace gl::packs::edison;

int main() {
  Recorder r;
  Recorder::Config c;
  c.mode = RecOnInput;
  c.rate = 1000;
  c.preRollSec = 0.1;     // 100 frames of history
  c.thresholdDb = -6;     // 0.5: the quiet input below never triggers
  r.arm(c);
  std::vector<float> old(300, 0.25f);  // an earlier arming hears a quiet 0.25 for a while
  r.feed(old.data(), old.data(), nullptr, old.size());
  r.disarm();
  // Later: armed again (same pre-roll), and a loud hit starts the take at once.
  r.arm(c);
  std::vector<float> hit(50, 0.9f);
  r.feed(hit.data(), hit.data(), nullptr, hit.size());
  r.stop();
  const int64_t frames = r.recordedFrames();
  const Audio a = r.take();
  int stale = 0;
  for (size_t i = 0; i < a.L.size() && i < 200; ++i)
    if (a.L[i] == 0.25f) ++stale;
  std::printf("# take: %lld frames, %d of them the earlier arming's audio\n", static_cast<long long>(frames), stale);
  expect(frames >= 50, "loupe: the take holds the hit");
  expect(stale == 0, "loupe: a re-armed take has no pre-roll from the earlier arming");
  return finish();
}
