// Gridline - K-94 V7b-2: "Separate audio": the video's own sounds become ordinary audio clips on new tracks right under it.
//
// Two steps. SoundCopier writes each sound beside the project on a worker thread, from the video's sound copy (which is as
// good as the file's own sound and starts at the first picture, core/VideoSoundFile.h); nothing in the song changes until
// that is done. separateVideoSounds then makes the tracks, the clips and their mixer tracks and mutes the video: one edit.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "../core/Song.h"
#include "../core/VideoSoundFile.h"

namespace gl::video {

// "Night train", or with several sounds "Night train - Dialogue" ("... - Sound 2" when the file gives it no name).
std::string separatedName(const SongVideo& v, int sound);

struct SeparateSound {
  int sound = 0;         // of the shown source
  SoundFile from;        // its sound copy, whole
  std::string name;      // separatedName
  std::string file;      // where it was written (SoundCopier fills it)
  double seconds() const { return from.rate > 0 ? static_cast<double>(from.frames) / from.rate : 0; }
};

// What the clips of these sounds take in memory once the song has them (clips are loaded whole).
int64_t separatedMemory(const std::vector<SeparateSound>& sounds);
// From this on the user is told the size and asked first.
inline constexpr int64_t kAskFromBytes = 500LL << 20;

// Writes the files into `dir` (made when it is not there; a name in use gets a number). UI thread; cancel or a destroyed
// copier leaves no file behind.
class SoundCopier {
 public:
  SoundCopier(std::vector<SeparateSound> sounds, std::string dir);
  ~SoundCopier();
  SoundCopier(const SoundCopier&) = delete;
  SoundCopier& operator=(const SoundCopier&) = delete;
  double progress() const { return progress_.load(); }  // 0..1
  bool done() const { return done_.load(); }
  void cancel() { cancel_.store(true); }
  // After done(): "" when every file is there, else one sentence (cancelled: "" too, and no sounds).
  const std::string& error() const { return error_; }
  const std::vector<SeparateSound>& sounds() const { return sounds_; }  // with their files; empty after an error or a cancel

 private:
  void run(const std::string& dir);
  std::vector<SeparateSound> sounds_;
  std::string error_;
  std::atomic<double> progress_{0};
  std::atomic<bool> cancel_{false}, done_{false};
  std::thread thread_;
};

// Why it cannot be done now ("" it can): no video with sound, no room for `count` more tracks.
std::string cannotSeparate(const Song& s, int count);
// The tracks at the top, the first sound on top, each with a mixer track of its own; the clips stay with the picture
// (Clip::withVideo) at the video's volume, sounds with more than two channels folded to stereo unless the song is in
// surround; the video muted. The clips made ({}: the song is as it was).
std::vector<ObjectId> separateVideoSounds(Song& s, const std::vector<SeparateSound>& sounds);

}  // namespace gl::video
