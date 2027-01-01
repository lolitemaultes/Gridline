// K-94: the song's video is held back from this version (core/HeldFeatures.h, kVideoReleased): a project that has one opens,
// is saved with all of it, and nothing here plays it, shows it or offers it, to the person or to an assistant. This test runs
// without the switch the other video tests set.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include "../src/core/Document.h"
#include "../src/core/HeldFeatures.h"
#include "../src/core/HistoryTimeline.h"
#include "../src/core/Mcp.h"
#include "../src/core/MenuParity.h"
#include "../src/core/MidiSync.h"
#include "../src/core/Project.h"
#include "../src/core/SongDiff.h"
#include "../src/core/VideoSoundFile.h"
#include "../src/engine/Program.h"
#include "Check.h"
#include "Hermetic.h"

using namespace gl;
using namespace gl::mcp;
namespace fs = std::filesystem;

namespace {

std::string read(const char* path) {
  std::ifstream f(path, std::ios::binary);
  std::ostringstream s;
  s << f.rdbuf();
  return s.str();
}
bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

struct Files : video::SoundFiles {
  video::SoundFile file;
  int asked = 0;
  video::SoundFile find(const std::string&, int) override { return ++asked, file; }
};

Song filmSong() {
  Song s = makeEmptySong();
  VideoSource v;
  v.name = "Night train.mov", v.path = "/films/Night train.mov", v.fingerprint = "film", v.rate = {25, 1, false}, v.frames = 25 * 600, v.sounds = {{"Dialogue", 2, 48000}};
  s.video.sources = {v};
  s.video.startFrame = 12, s.video.gainDb = -6, s.video.inExports = true;
  s.timecode.set = true, s.timecode.rate = {25, 1, false}, s.timecode.startFrame = 25 * 3600;
  s.videoRow = true;
  return s;
}

struct Assistant {
  Document doc;
  script::SimpleProjectHost host{doc};
  Environment env{doc, host};
  Session session{env};
  int nextId = 1;
  Assistant() {
    doc.reset(filmSong());
    rpc("initialize", R"({"protocolVersion":"2025-06-18","clientInfo":{"name":"held"}})");
  }
  std::string rpc(const std::string& method, const std::string& params) {
    return session.handle("{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(nextId++) + ",\"method\":\"" + method + "\",\"params\":" + params + "}");
  }
  std::string call(const std::string& tool, const std::string& args) { return rpc("tools/call", "{\"name\":\"" + tool + "\",\"arguments\":" + args + "}"); }
};

}  // namespace

int main() {
  const std::string dir = gl::test::hermeticTestEnv("k094held");
#if defined(_WIN32)
  _putenv_s("GRIDLINE_DEV_VIDEO", "");
#else
  unsetenv("GRIDLINE_DEV_VIDEO");
#endif
  if (held::kVideoReleased) {
    std::printf("# the video is released: nothing is held\n");
    return finish();
  }
  expect(!held::video(), "held in this version");

  {  // the project keeps it
    const Song s = filmSong();
    const std::string text = projectToText(s);
    Song back;
    std::string err;
    expect(loadProjectText(text, "", back, &err), "a project with a video opens");
    expect(back.video == s.video && back.timecode == s.timecode, "with all of it");
    expect(projectToText(back) == text, "and is saved as it was");
  }
  {  // comparing two versions does not speak of it
    Song other = filmSong();
    other.video = SongVideo{}, other.timecode = SongTimecode{};
    for (const std::string& line : songDiff(other, filmSong())) expect(!has(line, "ideo") && !has(line, "imecode"), ("two versions that differ in it: " + line).c_str());
    const std::string sum = history::diffSummary(other, filmSong());
    expect(!has(sum, "ideo") && !has(sum, "imecode"), ("nor in the short form: " + sum).c_str());
  }
  {  // nothing plays it, and the song ends where the music does
    const auto files = std::make_shared<Files>();
    files->file.path = (fs::path(dir) / "none.wav").string(), files->file.rate = 48000, files->file.channels = 2, files->file.frames = files->file.ready = 48000 * 600;
    video::setSoundFiles(files);
    Song none = filmSong();
    none.video = SongVideo{};
    ProgramBuilder b, plain;
    b.setVideoSound(true, true), plain.setVideoSound(true, true);
    b.setSampleRate(48000), plain.setSampleRate(48000);
    const auto p = b.build(filmSong()), q = plain.build(none);
    expect(files->asked == 0, "nobody asks for its sound");
    expect(!b.videoSound() && p->channels.size() == q->channels.size(), "it adds nothing to what plays");
    expect(p->songLoopEnd == q->songLoopEnd, "nor to the song's length");
    video::setSoundFiles(nullptr);
  }
  {  // the timecode is the one the person chose
    Song own = filmSong(), none = own;
    none.timecode = SongTimecode{};
    expect(ops::formatSongTime(own, 0, ops::TimeFormat::Smpte, false, 2) == ops::formatSongTime(none, 0, ops::TimeFormat::Smpte, false, 2), "the time display is as without it");
    expect(!mtcSong(own).on(), "and so is the timecode that is sent");
  }
  {  // assistants
    Assistant a;
    const std::string list = a.rpc("tools/list", "{}");
    expect(has(list, "\"render_audio\""), "the tools are listed");
    for (const char* word : {"set_video", "separate_video_audio", "video_sound", "ideo's"}) expect(!has(list, word), (std::string("no tool's text has ") + word).c_str());
    const Song before = a.doc.song();
    for (const char* tool : {"set_video", "separate_video_audio"}) {
      const std::string direct = a.call(tool, "{}"), batch = a.call("batch", std::string("{\"calls\":[{\"tool\":\"") + tool + "\",\"arguments\":{}}]}");
      expect(has(direct, "does not show a song's video yet"), (std::string(tool) + " says why: " + direct).c_str());
      expect(has(batch, "does not show a song's video yet"), (std::string(tool) + " in a batch too: " + batch).c_str());
      expect(!findTool(tool), (std::string(tool) + " is not there").c_str());
    }
    expect(a.doc.song() == before, "nothing was changed");
    for (const char* topic : {"overview", "tools", "objects", "set_video", "render_audio"}) {
      const std::string text = a.call("help", std::string("{\"topic\":\"") + topic + "\"}");
      expect(!has(text, "separate_video_audio") && !has(text, "set_video changes") && !has(text, "the song's video"), (std::string("help ") + topic + " does not speak of it").c_str());
    }
  }
  // what people read
  for (const char* path : {"docs/mcp.md", "docs/rendering.md", "help/windows/panels.gsfhelp", "help/settings/ui.gsfhelp", "assets/help/help.json"}) {
    const std::string text = read(path);
    expect(text.size() > 1000, (std::string(path) + " is there").c_str());
    for (const char* word : {"set_video", "separate_video_audio", "video's sound", "timecode of its own"})
      expect(!has(text, word), (std::string(path) + " does not speak of " + word).c_str());
  }
  return finish();
}
