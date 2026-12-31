// Gridline - K-472 V3: the live copy's view sidecar (core/SessionView.h): a full round trip, a damaged or future
// sidecar is refused (the view then stays as the project opens), an undo position past the list is held to it,
// and the checked write (temp file, read back, rename) leaves the old sidecar when the write fails.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include "../Check.h"
#include "core/Project.h"
#include "core/SessionView.h"

using namespace gl;
namespace sv = gl::sessionview;
namespace fs = std::filesystem;

namespace {
sv::SessionView sample() {
  sv::SessionView v;
  v.written = 1765881125;
  v.layout = "tracker";
  v.windows = {"Playlist", "Mixer", "Piano roll"};
  v.curPattern = 19, v.selChannel = 7, v.selMixer = 8;
  v.selChannels = {7, 9};
  v.clips = {47, 48};
  v.plPxPerTick = 0.375, v.plTrackHeight = 44, v.plScrollX = 1536.5, v.plScrollY = 88, v.plSelStart = 1536, v.plSelEnd = 2304;
  v.prPxPerTick = 0.75, v.prRowHeight = 14, v.prScrollX = 96, v.prScrollY = 410.25, v.prPattern = 19, v.prChannel = 7;
  v.prNotes = {0, 3, 4};
  v.trackerPage = "Pattern editor", v.trackerTrack = 2, v.trackerRow = 17;
  v.playMode = 1, v.position = 3072.5, v.looping = true, v.loopStart = 768, v.loopEnd = 1536;
  v.steps = {{"add note", 1765881000}, {"move clip", 1765881060}, {"tempo", 1765881120}};
  v.undoPos = 2;
  return v;
}
std::string slurp(const std::string& p) {
  std::ifstream in(fs::u8path(p), std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}
}  // namespace

int main() {
  const sv::SessionView v = sample();
  sv::SessionView back;
  expect(sv::fromJson(sv::toJson(v), back), "a sidecar reads back");
  expect(sv::toJson(back) == sv::toJson(v), "every field round-trips");
  expect(back.layout == "tracker" && back.windows.size() == 3 && back.windows[2] == "Piano roll", "layout and windows");
  expect(back.curPattern == 19 && back.selChannel == 7 && back.selMixer == 8 && back.selChannels.size() == 2 && back.clips[1] == 48,
         "pattern, channel, mixer track and selections");
  expect(back.plScrollX == 1536.5 && back.plSelEnd == 2304 && back.prScrollY == 410.25 && back.prNotes.size() == 3, "scroll, zoom, notes");
  expect(back.trackerPage == "Pattern editor" && back.trackerRow == 17, "the Tracker page and cursor");
  expect(back.playMode == 1 && back.position == 3072.5 && back.looping && back.loopEnd == 1536, "the transport");
  expect(back.steps.size() == 3 && back.steps[1].label == "move clip" && back.steps[2].time == 1765881120 && back.undoPos == 2, "the edit list");

  sv::SessionView keep = v;
  expect(!sv::fromJson("{not json", keep) && keep.layout == "tracker", "a damaged sidecar is refused, the view untouched");
  expect(!sv::fromJson(R"({"format":2,"layout":"studio"})", keep) && keep.layout == "tracker", "a sidecar from a newer build is refused");
  expect(!sv::fromJson("{}", keep), "an empty object is no sidecar");
  sv::SessionView past;
  expect(sv::fromJson(R"({"format":1,"history":{"steps":[{"label":"a","time":1}],"position":9}})", past) && past.undoPos == 1,
         "an undo position past the list is held to its end");

  // The checked write, as the fork rescue does it.
  const fs::path dir = fs::temp_directory_path() / "gl_k538_session_view";
  fs::remove_all(dir);
  fs::create_directories(dir);
  const std::string path = sv::sidecarPath(dir.u8string(), "1765881125-4242");
  expect(fs::u8path(path).filename().u8string() == "1765881125-4242.session.json", "<sid>.session.json beside the copy");
  expect(sv::writeChecked(path, v), "the checked write succeeds");
  sv::SessionView disk;
  expect(sv::fromJson(slurp(path), disk) && sv::toJson(disk) == sv::toJson(v), "what is on disk reads back whole");
  sv::SessionView changed = v;
  changed.layout = "studio";
  setWriteFaultForTests(28 /* ENOSPC */, 1, 1);
  expect(!sv::writeChecked(path, changed), "a failing write reports it");
  setWriteFaultForTests(0);
  expect(sv::fromJson(slurp(path), disk) && disk.layout == "tracker", "a failing write leaves the old sidecar");
  int leftovers = 0;
  for (const auto& e : fs::directory_iterator(dir)) leftovers += e.path().filename() != fs::u8path(path).filename();
  expect(leftovers == 0, "no temp file left behind");
  fs::remove_all(dir);
  return finish();
}
