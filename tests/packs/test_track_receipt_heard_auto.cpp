// Gridline - K-321o: Heard in windows, how the way is chosen. Auto picks the windows for the demo song's 3 licensed songs, which
// play in parts, and gives what the windows give. Together with test_track_receipt_heard_windows (the windows give what the full
// renders of the same song give) Auto gives what the full renders give. Two programs, because the full renders alone take most of
// a slow computer's time limit.
#include "heard_windows_common.h"

int main() {
  const fs::path dir = fs::temp_directory_path() / "gridline_k321o_heard_auto";
  fs::remove_all(dir);
  {
    const Song s = demoWithParts(dir);
    const Result win = heardOf(s, HeardWindows::Windows), autoMode = heardOf(s, HeardWindows::Auto);
    expect(win.ran && win.stats.windowSongs == 3 && win.m.heard.songs.size() == 3, "the demo song with 3 licensed songs: measured in windows");
    expect(autoMode.ran && autoMode.stats.windowSongs == 3 && autoMode.stats.fullSongs == 0, "Auto picks windows for songs in parts");
    expect(same("Auto", win, autoMode), "Auto gives what the windows give");
  }
  fs::remove_all(dir);
  return finish();
}
