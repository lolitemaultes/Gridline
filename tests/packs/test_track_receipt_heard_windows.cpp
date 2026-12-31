// Gridline - K-321o: Heard in windows. A song whose files play in parts is measured from windows
// around its reads (engine/TrackReceiptHeard.h HeardWindows) instead of a full render without it.
// The windows must give exactly what the full renders give: which songs are heard, where and how
// much (every use's heard seconds), with the same floor. Cases: a file read where it is silent while
// the delay of an earlier read still rings (a short and a long tail: the window must reach the next
// read), a file in many short parts, and the demo song with 3 licensed songs.
// (Tails that go quiet and come back: test_track_receipt_heard_tails.cpp.)
#include <algorithm>
#include <thread>
#include "heard_windows_common.h"

int main() {
  const fs::path dir = fs::temp_directory_path() / "gridline_k321o_heard_windows";
  fs::remove_all(dir);
  {
    // A small song. Each echo file: one loud second, then silence; the second clip reads silence while
    // the delay of the first still rings (heard in the full renders: the windows must reach it).
    Song s = base();
    const std::string shortTail = loudThenSilent(dir.string(), "Short Echo-Test Song--120.00bpm-Am-[Clearance Required].wav", 1.0, 6.0);
    const std::string longTail = loudThenSilent(dir.string(), "Long Echo-Test Song--120.00bpm-Am-[Clearance Required].wav", 1.0, 6.0);
    const std::string parts = writeFile(dir.string(), "Parts Test-Many Parts--120.00bpm-Am-[Clearance Required].wav", 10.0);
    const ObjectId c1 = audioChannel(s, shortTail, "short tail"), c2 = audioChannel(s, longTail, "long tail"), c3 = audioChannel(s, parts, "parts");
    const size_t m1 = newInsert(s), m2 = newInsert(s), m3 = newInsert(s);
    route(s, c1, m1), route(s, c2, m2), route(s, c3, m3);
    delayOn(s, m1, 0.85f);  // still rings 4 s later
    delayOn(s, m2, 0.97f);  // still rings 13 s later, past any fixed tail of a few seconds
    addClip(s, c1, 0, 1, 1.0, 0), addClip(s, c1, 2, 3, 6.0, 0);   // the gap: 4 s
    addClip(s, c2, 0, 1, 2.0, 1), addClip(s, c2, 2, 3, 16.0, 1);  // the gap: 13 s, longer than a fixed 2-4 s tail
    for (int k = 0; k < 6; ++k) addClip(s, c3, k + 0.5, k + 0.8, 20.0 + 5.0 * k, 2);  // 0.3 s parts, 5 s apart
    for (double t = 52.0; t < 55.0; t += 0.8) addClip(s, c3, 1.0, 1.25, t, 2);                       // and some 0.8 s apart
    const Result full = heardOf(s, HeardWindows::Full), win = heardOf(s, HeardWindows::Windows);
    expect(full.ran && win.ran && full.stats.fullSongs == 3 && win.stats.windowSongs == 3, "a small song: 3 songs measured in full renders and in windows");
    const double shortHeard = heardSeconds(full.m, "Short Echo", 2.0), longHeard = heardSeconds(full.m, "Long Echo", 2.0);
    std::printf("# full renders: the silent reads heard through the delay: %.3f s (short tail), %.3f s (long tail)\n", shortHeard, longHeard);
    expect(shortHeard > 0.5 && longHeard > 0.5, "the delay's tails carry the files to their next (silent) reads, 4 s and 13 s later");
    expect(same("a small song", full, win), "the windows give what the full renders give: who is heard, where, how much (tails, many short parts)");
    expect(win.stats.merges >= 2 && win.stats.windows >= 8, "the tails that reach the next read join their windows; the short parts stay apart");
  }
  {
    // The demo song with 3 licensed songs in sections. (That Auto picks the windows, with this same result:
    // test_track_receipt_heard_auto.cpp.)
    const Song s = demoWithParts(dir);
    // Five renders of the whole song on every core (this test runs alone, see CMakeLists.txt): with half of them, and other tests
    // beside it, they took nearly all of the time limit on a slow computer.
    const int threads = static_cast<int>(std::min(4u, std::max(1u, std::thread::hardware_concurrency())));
    const Result full = heardOf(s, HeardWindows::Full, threads), win = heardOf(s, HeardWindows::Windows, threads);
    expect(full.ran && win.ran && full.m.heard.songs.size() == 3 && win.stats.windowSongs == 3, "the demo song with 3 licensed songs: measured both ways");
    const double songSec = static_cast<double>(s.lengthTicks()) / static_cast<double>(ticksPerSecond(s));
    const double silentRead = heardSeconds(full.m, "Song 2-Stem0", 2.0);
    std::printf("# demo (%.1f song seconds at 120 bpm, tempo %.1f): the silent read heard through the reverb and delay: %.3f s\n", songSec, s.tempo, silentRead);
    expect(silentRead > 0.5, "the demo song: the reverb and delay carry a file to its next (silent) read");
    expect(same("the demo song", full, win), "the demo song with 3 licensed songs: the windows give what the full renders give");
    expect(win.stats.merges >= 1 && win.stats.windowSeconds < 0.25 * songSec * 120.0 / s.tempo, "the demo song: the windows join over the tail, and render a small part of the song");
  }
  fs::remove_all(dir);
  return finish();
}
