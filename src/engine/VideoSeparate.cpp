#include "VideoSeparate.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include "../core/TrackModes.h"
#include "../core/UrlImport.h"
#include "../core/Versions.h"
#include "ClipOps.h"
#include "ClipRender.h"

namespace fs = std::filesystem;

namespace gl::video {

std::string separatedName(const SongVideo& v, int sound) {
  const VideoSource* s = v.shown();
  if (!s) return "Video";
  const std::string stem = fs::u8path(s->name).stem().u8string();
  const std::string base = stem.empty() ? "Video" : cleanFileName(stem);
  if (s->sounds.size() < 2 || sound < 0 || sound >= static_cast<int>(s->sounds.size())) return base;
  const std::string& own = s->sounds[static_cast<size_t>(sound)].name;
  // Two sounds may have the same name (a language): then the number tells them apart.
  const bool alone = !own.empty() && std::count_if(s->sounds.begin(), s->sounds.end(), [&](const VideoSound& o) { return cleanFileName(o.name) == cleanFileName(own); }) == 1;
  return base + " - " + (own.empty() ? "Sound" : cleanFileName(own)) + (alone ? "" : " " + std::to_string(sound + 1));
}

int64_t separatedMemory(const std::vector<SeparateSound>& sounds) {
  int64_t n = 0;
  for (const SeparateSound& s : sounds) n += s.from.frames * std::max(1, s.from.channels) * static_cast<int64_t>(sizeof(float));
  return n;
}

SoundCopier::SoundCopier(std::vector<SeparateSound> sounds, std::string dir) : sounds_(std::move(sounds)) {
  thread_ = std::thread([this, dir = std::move(dir)] {
    run(dir);
    done_.store(true);
  });
}

SoundCopier::~SoundCopier() {
  cancel_.store(true);
  if (thread_.joinable()) thread_.join();
}

void SoundCopier::run(const std::string& dir) {
  std::vector<fs::path> made;
  const auto giveUp = [&](std::string why) {
    std::error_code ec;
    for (const fs::path& p : made) fs::remove(p, ec);
    sounds_.clear();
    error_ = std::move(why);
  };
  try {
    std::error_code ec;
    int64_t total = 0, written = 0;
    for (const SeparateSound& s : sounds_) {
      const auto n = fs::file_size(fs::u8path(s.from.path), ec);
      if (ec || !s.from.ok() || s.from.ready < s.from.frames) return giveUp("The video's sound is not ready yet.");
      total += static_cast<int64_t>(n);
    }
    fs::create_directories(fs::u8path(dir), ec);
    if (const int64_t room = versions::freeSpace(dir); room >= 0 && room < total + (64LL << 20)) return giveUp("There is not enough room on the disk for the video's sound.");
    std::vector<char> buf(1u << 20);
    for (SeparateSound& s : sounds_) {
      const std::string to = urlimport::uniquePath(dir, s.name, ".wav");
      std::ifstream in(fs::u8path(s.from.path), std::ios::binary);
      made.push_back(fs::u8path(to));
      std::ofstream out(made.back(), std::ios::binary | std::ios::trunc);
      while (in && out) {
        if (cancel_.load()) {
          out.close();
          return giveUp("");
        }
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const std::streamsize got = in.gcount();
        if (got <= 0) break;
        out.write(buf.data(), got);
        written += got;
        progress_.store(total > 0 ? std::min(1.0, static_cast<double>(written) / static_cast<double>(total)) : 1.0);
      }
      out.close();
      if (!in.eof() || !out || fs::file_size(made.back(), ec) != fs::file_size(fs::u8path(s.from.path), ec) || ec)
        return giveUp("The video's sound could not be written to " + dir + ".");
      s.file = to;
    }
    progress_.store(1.0);
  } catch (const std::exception&) {
    giveUp("The video's sound could not be written to " + dir + ".");
  }
}

std::string cannotSeparate(const Song& s, int count) {
  if (!s.video.heard()) return "The video has no sound of its own.";
  // Tracks at the very end that nothing uses make room.
  int unused = 0;
  for (int i = static_cast<int>(s.tracks.size()) - 1; i >= 0; --i) {
    const PlaylistTrack& t = s.tracks[static_cast<size_t>(i)];
    if (t.mode != TrackMode::Unassigned || !t.name.empty() || std::any_of(s.playlist.begin(), s.playlist.end(), [i](const Clip& c) { return c.track == i; })) break;
    ++unused;
  }
  if (static_cast<int>(s.tracks.size()) - unused + count > kMaxPlaylistTracks) return "Every Playlist track is in use.";
  return "";
}

std::vector<ObjectId> separateVideoSounds(Song& s, const std::vector<SeparateSound>& sounds) {
  if (sounds.empty() || !cannotSeparate(s, static_cast<int>(sounds.size())).empty()) return {};
  const Song before = s;
  std::vector<ObjectId> made;
  for (size_t k = sounds.size(); k-- > 0;) {  // each on top of the one after it
    const SeparateSound& x = sounds[k];
    if (x.file.empty() || !x.from.ok() || !trackmodes::insertTrackAt(s, 0)) return s = before, std::vector<ObjectId>{};
    s.tracks[0].name = x.name;
    if (!trackmodes::makeAudioTrack(s, 0)) return s = before, std::vector<ObjectId>{};
    Channel ch;
    ch.id = s.allocateId(), ch.name = x.name, ch.audioClip = true;
    ch.plugin = defaultPluginState("gl.sampler"), ch.plugin.data = x.file;
    ch.color = s.tracks[0].color, ch.mixerTrack = s.masterId();
    s.channels.push_back(ch);
    Clip c;
    c.id = s.allocateId(), c.kind = ClipKind::Audio, c.source = ch.id;
    c.track = trackmodes::placeAudioClip(s, 0, ch.id);
    placeWithVideo(s, c, x.seconds());
    c.gain = s.video.gainDb <= kMinGainDb ? 0.0f : std::pow(10.0f, s.video.gainDb / 20.0f);
    s.playlist.push_back(c);
    made.insert(made.begin(), c.id);
    if (x.from.channels > 2 && s.surround.layout == SurroundLayout::Off && !s.surround.folds(x.file)) {  // the dialogue is in the centre
      auto& v = s.surround.foldFiles;
      v.insert(std::lower_bound(v.begin(), v.end(), x.file), x.file);
    }
  }
  s.video.muted = true;
  return made;
}

}  // namespace gl::video
