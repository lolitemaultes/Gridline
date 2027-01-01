// K-483 / K-94: the song's video for assistants (core/McpVideo.cpp): set_video and separate_video_audio over a real session.
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include "../src/core/HeldFeatures.h"
#include "../src/core/Document.h"
#include "../src/core/Mcp.h"
#include "../src/core/Song.h"
#include "../src/core/Timecode.h"
#include "../src/core/VideoSoundFile.h"
#include "Check.h"
#include "Hermetic.h"

using namespace gl;
using namespace gl::mcp;
namespace fs = std::filesystem;

namespace {

Json parseJ(const std::string& s) {
  Json j;
  parse(s, j);
  return j;
}

struct Files : video::SoundFiles {
  video::SoundFile file;
  video::SoundFile find(const std::string& fingerprint, int) override { return fingerprint == "film" ? file : video::SoundFile{}; }
};

Song filmSong(bool withVideo = true) {
  Song s = makeEmptySong();
  VideoSource v;
  v.name = "Night train.mov", v.fingerprint = "film", v.rate = {25, 1, false}, v.frames = 50, v.sounds = {{"Dialogue", 2, 48000}, {"Music", 2, 48000}};
  if (withVideo) s.video.sources = {v};
  return s;
}

struct Fixture {
  Document doc;
  script::SimpleProjectHost host{doc};
  Environment env{doc, host};
  Session session{env};
  int nextId = 1;
  explicit Fixture(const fs::path& dir, bool withVideo = true) {
    doc.reset(filmSong(withVideo));
    env.projectPath = (dir / "song.gridline").string();
    rpc("initialize", R"({"protocolVersion":"2025-06-18","clientInfo":{"name":"k483"}})");
  }
  Json rpc(const std::string& method, const std::string& params) {
    return parseJ(session.handle("{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(nextId++) + ",\"method\":\"" + method + "\",\"params\":" + params + "}"));
  }
  Json call(const std::string& tool, const std::string& args) {
    const Json r = rpc("tools/call", "{\"name\":\"" + tool + "\",\"arguments\":" + args + "}");
    return r.find("result") ? *r.find("result") : r;
  }
  static bool failed(const Json& r) { return r.find("error") || (r.find("isError") && r.find("isError")->boolean); }
  static std::string text(const Json& r) {
    const Json* c = r.find("content");
    return c && !c->array.empty() ? c->array[0].text("text") : r.find("error") ? r.find("error")->text("message") : std::string();
  }
  void refused(const std::string& tool, const std::string& args, const std::string& say, const char* what) {
    const Song before = doc.song();
    const size_t at = doc.history().position();
    const Json r = call(tool, args);
    const bool good = failed(r) && text(r).find(say) != std::string::npos && doc.song() == before && doc.history().position() == at;
    if (!good) std::printf("# %s: %s\n", what, text(r).c_str());
    expect(good, what);
  }
};

}  // namespace

int main() {
  held::offerVideoForDevelopment();  // held back from 0.8.0 (core/HeldFeatures.h): this test checks it
  const fs::path dir = fs::path(gl::test::hermeticTestEnv("k483v")) / "songs";
  fs::create_directories(dir);
  const auto files = std::make_shared<Files>();
  video::setSoundFiles(files);
  {  // set_video
    Fixture f(dir);
    const Song before = f.doc.song();
    const size_t at = f.doc.history().position();
    const Json r = f.call("set_video", R"({"mute": false, "volume_db": -6, "sound": 2, "in_exports": true, "start_frame": -12, "lock": true})");
    const SongVideo& v = f.doc.song().video;
    expect(!Fixture::failed(r) && !v.muted && v.gainDb == -6.0f && v.sound == 1 && v.inExports && v.startFrame == -12 && v.locked, "sound, place and lock in one call");
    expect(f.doc.history().position() == at + 1, "one undo step");
    f.refused("set_video", R"({"start_frame": 0})", "locked", "a locked video stays where it is");
    expect(!Fixture::failed(f.call("set_video", R"({"start_frame": 0, "lock": false})")) && v.startFrame == 0 && !v.locked, "unlocked in the same call it moves");
    f.doc.undo(), f.doc.undo();
    expect(f.doc.song() == before, "undone");
    f.call("set_video", R"({"mute": true})");
    f.refused("set_video", R"({"in_exports": true})", "muted", "a muted video is in no export");
    f.refused("set_video", R"({"sound": 3})", "2 sounds", "a sound it does not have");
    f.refused("set_video", "{}", "nothing to change", "nothing given");
  }
  expect(findTool("set_video") && findTool("inspect") && findTool("set_video")->description.find("get_object") == std::string::npos, "its text points at a tool that is there");
  {  // the song's own timecode
    Fixture f(dir);
    expect(!Fixture::failed(f.call("set_video", R"({"timecode": "01:00:00:00"})")) && f.doc.song().timecode.set && f.doc.song().timecode.rate.num == 25 && f.doc.song().timecode.startFrame == 90000,
           "a start timecode, at the video's rate");
    expect(!Fixture::failed(f.call("set_video", R"({"timecode": "01:00:00;00", "fps": "29.97 drop"})")) && f.doc.song().timecode.rate.drop && f.doc.song().timecode.startFrame == 107892, "at another rate");
    f.refused("set_video", R"({"timecode": "01:01:00;00"})", "no such timecode", "a label drop frame skips");
    f.refused("set_video", R"({"timecode": "25"})", "no such timecode", "not a timecode");
    expect(!Fixture::failed(f.call("set_video", R"({"timecode": ""})")) && !f.doc.song().timecode.set, "and none again");
    Fixture n(dir, false);
    expect(!Fixture::failed(n.call("set_video", R"({"timecode": "10:00:00:00", "fps": "24"})")) && n.doc.song().timecode.startFrame == 864000, "a song without a video can have one");
    n.refused("set_video", R"({"mute": true})", "no video", "but no video settings");
    n.refused("separate_video_audio", "{}", "no video", "nor a sound to separate");
  }
  {  // separate_video_audio
    Fixture f(dir);
    f.refused("separate_video_audio", "{}", "not on this computer", "no copy of the sound yet");
    const fs::path wav = dir / "copy.wav";
    std::string d;
    const auto le = [&d](uint64_t v, int n) {
      for (int i = 0; i < n; ++i) d.push_back(static_cast<char>(v >> (8 * i) & 0xFF));
    };
    const uint64_t frames = 96000, data = frames * 4;
    d += "RIFF", le(data + 36, 4), d += "WAVEfmt ", le(16, 4), le(1, 2), le(2, 2), le(48000, 4), le(192000, 4), le(4, 2), le(16, 2), d += "data", le(data, 4);
    d.append(static_cast<size_t>(data), '\1');
    std::ofstream(wav, std::ios::binary) << d;
    files->file.path = wav.string(), files->file.rate = 48000, files->file.channels = 2, files->file.frames = 96000, files->file.ready = 48000;
    f.refused("separate_video_audio", "{}", "still being made", "a copy still being made");
    files->file.ready = 96000;
    const Song before = f.doc.song();
    f.env.propose = true;
    f.refused("separate_video_audio", "{}", "proposed", "while changes are only proposed");
    f.env.propose = false;
    files->file.frames = files->file.ready = 80LL << 20;
    f.refused("separate_video_audio", "{}", "memory", "a very long one asks first");
    files->file.frames = files->file.ready = 96000;
    expect(!fs::exists(dir / "Edited audio"), "none of them wrote a file");
    const size_t at = f.doc.history().position();
    const Json r = f.call("separate_video_audio", R"({"sounds": [1, 2]})");
    const Song& s = f.doc.song();
    if (Fixture::failed(r)) std::printf("# %s\n", Fixture::text(r).c_str());
    expect(!Fixture::failed(r) && s.playlist.size() == 2 && s.tracks[0].name == "Night train - Dialogue" && s.tracks[1].name == "Night train - Music" && s.video.muted, "two sounds on two tracks, the video muted");
    expect(fs::exists(dir / "Edited audio" / "Night train - Dialogue.wav"), "the files beside the project");
    expect(f.doc.history().position() == at + 1, "one undo step");
    f.doc.undo();
    expect(f.doc.song() == before, "undone");
  }
  video::setSoundFiles(nullptr);
  return finish();
}
