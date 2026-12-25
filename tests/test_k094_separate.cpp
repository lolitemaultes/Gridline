// K-94 V7b-2: "Separate audio" without its menu: the files beside the project, the tracks right under the video, and the song
// sounding as it did before. One undo step back to the same bytes; a failure or a cancel changes nothing and leaves no file.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#include "../src/core/HeldFeatures.h"
#include "../src/core/Document.h"
#include "../src/core/Project.h"
#include "../src/core/Song.h"
#include "../src/core/TrackModes.h"
#include "../src/core/Versions.h"
#include "../src/core/VideoSoundFile.h"
#include "../src/engine/Render.h"
#include "../src/engine/VideoSeparate.h"
#include "Check.h"
#include "Hermetic.h"

using namespace gl;
using namespace gl::video;
namespace fs = std::filesystem;
static constexpr int kRate = 48000;

static SoundFile writeWav(const fs::path& path, int64_t frames, int channels, int only = -1) {
  std::string d;
  const auto le = [&d](uint64_t v, int n) {
    for (int i = 0; i < n; ++i) d.push_back(static_cast<char>(v >> (8 * i) & 0xFF));
  };
  const uint64_t data = static_cast<uint64_t>(frames) * static_cast<uint64_t>(channels) * 2;
  d += "RIFF", le(data + 36, 4), d += "WAVEfmt ", le(16, 4), le(1, 2), le(static_cast<uint64_t>(channels), 2), le(kRate, 4), le(static_cast<uint64_t>(kRate) * channels * 2, 4),
      le(static_cast<uint64_t>(channels) * 2, 2), le(16, 2), d += "data", le(data, 4);
  for (int64_t i = 0; i < frames; ++i)
    for (int c = 0; c < channels; ++c)
      le(static_cast<uint16_t>(static_cast<int16_t>(only < 0 || only == c ? std::lround(12000 * std::sin(static_cast<double>(i) * 0.031 + c)) : 0)), 2);
  std::ofstream(path, std::ios::binary) << d;
  SoundFile f;
  f.path = path.string(), f.rate = kRate, f.channels = channels, f.frames = f.ready = frames;
  return f;
}

struct Files : SoundFiles {
  std::vector<SoundFile> file;
  SoundFile find(const std::string& fingerprint, int sound) override {
    return fingerprint == "film" && sound >= 0 && sound < static_cast<int>(file.size()) ? file[static_cast<size_t>(sound)] : SoundFile{};
  }
};

static Song filmSong(std::vector<VideoSound> sounds, int64_t start = 0) {
  Song s = makeEmptySong();
  s.tempo = 97.3;
  VideoSource v;
  v.name = "Night train.mov", v.fingerprint = "film", v.rate = {24, 1, false}, v.frames = 24 * 4, v.sounds = std::move(sounds);
  s.video.sources = {v};
  s.video.startFrame = start;
  Clip c;  // some music on the first track
  c.id = s.allocateId(), c.pattern = s.patterns.front().id, c.track = 0, c.length = s.barTicks();
  s.playlist.push_back(c);
  s.tracks[0].name = "Drums";
  return s;
}

static AudioBuffer sound(const Song& s, bool video, Tick from = 0) {
  RenderJob j;
  j.sampleRate = kRate, j.scope = RenderScope::Range, j.start = from, j.end = from + s.barTicks() * 2, j.videoSound = video;
  return renderAudio(s, j).audio;
}
static float peak(const AudioBuffer& a) {
  float p = 0;
  for (float x : a.data) p = std::max(p, std::fabs(x));
  return p;
}
// The largest difference between two renders (one channel after the other), leaving out a tick and a short fade where the
// video begins at frame `a` and ends at `b`: a clip starts on a tick, so less than one tick of the first sound is not heard.
static constexpr int64_t kEdge = 700;  // a tick at 97.3 bpm is 308 frames, a fade 240
static float apart(const AudioBuffer& x, const AudioBuffer& y, int64_t a, int64_t b) {
  if (x.data.size() != y.data.size() || x.frames != y.frames) return 9;
  float p = 0;
  for (size_t i = 0; i < x.data.size(); ++i) {
    const auto f = static_cast<int64_t>(i % x.frames);
    if ((f >= a && f < a + kEdge) || (f >= b - kEdge && f < b)) continue;
    p = std::max(p, std::fabs(x.data[i] - y.data[i]));
  }
  return p;
}
static constexpr int64_t kLong = 4 * kRate;
static bool wait(SoundCopier& c) {
  for (int i = 0; i < 4000 && !c.done(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  return c.done();
}
static size_t filesIn(const fs::path& dir) {
  std::error_code ec;
  size_t n = 0;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; ++it) ++n;
  return n;
}

int main() {
  held::offerVideoForDevelopment();  // held back from 0.8.0 (core/HeldFeatures.h): this test checks it
  const fs::path dir = fs::path(gl::test::hermeticTestEnv("k094sep")) / "film", out = dir / "Video audio";
  fs::create_directories(dir);
  const auto files = std::make_shared<Files>();
  setSoundFiles(files);

  // ---- names ----
  {
    SongVideo v = filmSong({{"", 2, kRate}}).video;
    expect(separatedName(v, 0) == "Night train", "one sound: the video's name");
    v.sources[0].sounds = {{"Dialogue", 2, kRate}, {"", 2, kRate}, {"English", 2, kRate}, {"English", 2, kRate}};
    expect(separatedName(v, 0) == "Night train - Dialogue" && separatedName(v, 1) == "Night train - Sound 2" && separatedName(v, 2) == "Night train - English 3" && separatedName(v, 3) == "Night train - English 4",
           "several: each its own");
    v.sources[0].name = ".mov", v.sources[0].sounds[0].name = "A/B: \"x\"";
    expect(separatedName(v, 0).find('/') == std::string::npos && separatedName(v, 0).find('"') == std::string::npos, "never a sign a file name cannot have");
  }
  // ---- one stereo sound ----
  files->file = {writeWav(dir / "copy.wav", 4 * kRate, 2)};
  for (const int64_t start : {0, 7, -30}) {
    const Song song = filmSong({{"", 2, kRate}}, start);
    SoundCopier copier({{0, files->file[0], separatedName(song.video, 0), ""}}, out.string());
    expect(wait(copier) && copier.error().empty() && copier.progress() == 1.0 && copier.sounds().size() == 1 && fs::exists(copier.sounds()[0].file), "the sound is written beside the project");
    Document doc;
    doc.reset(song);
    const std::string text = projectToText(doc.song());
    const AudioBuffer was = sound(doc.song(), true);
    std::vector<ObjectId> made;
    doc.editSong("separate audio", [&](Song& s) { made = separateVideoSounds(s, copier.sounds()); });
    const Song& s = doc.song();
    const Clip* c = made.size() == 1 ? s.clip(made[0]) : nullptr;
    expect(c && c->track == 0 && c->withVideo && s.video.muted && s.tracks[0].name == "Night train" && s.tracks[0].mode == TrackMode::Audio, "a track right under the video, and the video muted");
    expect(s.tracks[1].name == "Drums" && s.playlist[0].track == 1, "everything else one down");
    const Channel* ch = c ? s.channel(c->source) : nullptr;
    expect(ch && ch->mixerTrack == s.tracks[0].mixer && ch->mixerTrack != s.masterId(), "with a mixer track of its own");
    const int64_t a = start * kRate / 24;
    const float d = apart(was, sound(s, true), std::max<int64_t>(0, a), a + kLong), p = peak(was);
    if (d >= 1e-4f) std::printf("# start %lld: apart %g of %g\n", static_cast<long long>(start), static_cast<double>(d), static_cast<double>(p));
    expect(p > 0.1f && d < 1e-4f, "the song sounds as before, on the same samples");
    doc.undo();
    expect(projectToText(doc.song()) == text, "one undo: the same bytes");
    doc.redo();
    doc.editSong("tempo", [](Song& x) { x.tempo = 141; });
    doc.editSong("move video", [](Song& x) { x.video.startFrame += 12; });
    expect(doc.song().clip(made[0])->withVideo, "and it stays with the picture");
  }
  expect(filesIn(out) == 3, "a name in use gets a number");
  {  // the video's volume
    Song s = filmSong({{"", 2, kRate}});
    s.video.gainDb = -6;
    const AudioBuffer was = sound(s, true);
    SoundCopier copier({{0, files->file[0], "Quiet", ""}}, out.string());
    wait(copier);
    separateVideoSounds(s, copier.sounds());
    expect(apart(was, sound(s, false), 0, kLong) < 1e-4f, "at the video's volume");
  }
  // ---- several, one of them surround ----
  {
    files->file.push_back(writeWav(dir / "copy2.wav", 4 * kRate, 6, 2));  // only the centre
    Song s = filmSong({{"Music", 2, kRate}, {"Mix", 6, kRate}});
    SoundCopier copier({{0, files->file[0], separatedName(s.video, 0), ""}, {1, files->file[1], separatedName(s.video, 1), ""}}, out.string());
    wait(copier);
    s.video.sound = 1;
    const AudioBuffer was = sound(s, true);
    const std::vector<ObjectId> made = separateVideoSounds(s, copier.sounds());
    expect(made.size() == 2 && s.clip(made[0])->track == 0 && s.clip(made[1])->track == 1 && s.tracks[0].name == "Night train - Music" && s.tracks[1].name == "Night train - Mix" && s.tracks[2].name == "Drums",
           "two sounds: two tracks, the first on top");
    for (Clip& c : s.playlist)
      if (c.id != made[1]) c.muted = true;
    const AudioBuffer now = sound(s, false);
    expect(peak(was) > 0.05f && apart(was, now, 0, kLong) < 1e-4f, "5.1 keeps its centre");
    expect(separatedMemory(copier.sounds()) == 4LL * kRate * (2 + 6) * 4, "what it takes in memory");
  }
  // ---- behind a clip grid ----
  {
    Song s = filmSong({{"", 2, kRate}}, 12);
    s.live.areaEnd = s.barTicks() * 4, s.live.gridOnly = true;
    const AudioBuffer was = sound(s, true, s.live.areaEnd);
    SoundCopier copier({{0, files->file[0], "Grid", ""}}, out.string());
    wait(copier);
    separateVideoSounds(s, copier.sounds());
    expect(peak(was) > 0.1f && apart(was, sound(s, false, s.live.areaEnd), kRate / 2, kRate / 2 + kLong) < 1e-4f, "behind a clip grid too");
  }
  // ---- what cannot be done ----
  {
    Song s = filmSong({});
    expect(!cannotSeparate(s, 1).empty(), "a silent video");
    s = filmSong({{"", 2, kRate}});
    expect(cannotSeparate(s, 1).empty(), "a video with sound");
    s.tracks.resize(static_cast<size_t>(kMaxPlaylistTracks));
    s.tracks.back().name = "Last";
    const Song full = s;
    SoundCopier copier({{0, files->file[0], "Full", ""}}, out.string());
    wait(copier);
    expect(!cannotSeparate(s, 1).empty() && separateVideoSounds(s, copier.sounds()).empty() && s == full, "every track in use: nothing changes");
    s.tracks.back().name.clear();
    expect(cannotSeparate(s, 1).empty() && separateVideoSounds(s, copier.sounds()).size() == 1 && static_cast<int>(s.tracks.size()) == kMaxPlaylistTracks, "an unused last track makes room");
    const size_t n = filesIn(out);
    SoundFile half = files->file[0];
    half.ready /= 2;
    SoundCopier early({{0, half, "Early", ""}}, out.string());
    expect(wait(early) && !early.error().empty() && early.sounds().empty(), "a sound copy still being made is refused");
    SoundFile gone = files->file[0];
    gone.path += ".gone";
    SoundCopier two({{0, files->file[0], "Two", ""}, {0, gone, "Two", ""}}, out.string());
    expect(wait(two) && !two.error().empty(), "one of two is missing: refused");
    versions::setFreeSpaceProbeForTests([](const std::string&) { return int64_t{1000}; });
    SoundCopier room({{0, files->file[0], "Room", ""}}, out.string());
    expect(wait(room) && !room.error().empty(), "no room on the disk");
    versions::setFreeSpaceProbeForTests(nullptr);
    const SoundFile big = writeWav(dir / "big.wav", 8 << 20, 2);
    {
      SoundCopier c({{0, big, "Big", ""}}, out.string());
      c.cancel();
      expect(wait(c) && c.error().empty() && c.sounds().empty(), "cancelled");
      SoundCopier dropped({{0, big, "Big", ""}}, out.string());
    }
    expect(filesIn(out) == n, "none of them leaves a file");
  }
  setSoundFiles(nullptr);
  return finish();
}
