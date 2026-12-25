// Gridline - K-94 V1: the song's video (music to picture) and the song's own timecode, as project data. No pictures here.
//
// The video is anchored in time, never in bars: a tempo change moves the music against the picture, not the picture.
// Its place is a whole number of its own frames before or after song time 0, so every frame starts on one exact sample
// (core/Timecode.h) and a new start timecode of the song only renames the times.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "Json.h"
#include "Timecode.h"

namespace gl {

// One sound stream of a video file. (Not every video has one; films can have several, dialogue and effects apart.)
struct VideoSound {
  std::string name;         // what the file calls it, or its language; "" when it says nothing
  int channels = 2;
  int rate = 48000;
  bool operator==(const VideoSound& o) const { return name == o.name && channels == o.channels && rate == o.rate; }
};

// One video file. The project names the file, it never holds it.
struct VideoSource {
  std::string path;         // where it is on this computer (never sent to collaborators, never in an exported project)
  std::string name;         // its file name when it was opened (said when the file is missing)
  int64_t size = 0;         // bytes
  std::string fingerprint;  // tells the same video again on another computer or in another folder
  int width = 0, height = 0;  // as shown (rotation and pixel shape applied); 0: unknown
  // Frames a second and length as Gridline counts them: those of the working copy, which has one constant rate also when
  // the file's own frames come unevenly (phone videos). drop: how its own timecode is labelled.
  tc::Rate rate{24, 1, false};
  int64_t frames = 0;
  int64_t tcStart = 0;      // the timecode of its first frame, as a frame number at `rate`
  std::vector<VideoSound> sounds;  // in the file's order; none: a silent video
  bool operator==(const VideoSource& o) const;
  bool operator!=(const VideoSource& o) const { return !(*this == o); }
};

// The song's video. Gridline shows one; the list has room for more (the cut before a replaced one, reels).
struct SongVideo {
  std::vector<VideoSource> sources;
  int active = 0;           // the one shown
  int64_t startFrame = 0;   // where its first frame sits, in its own frames from song time 0 (negative: before it)
  bool locked = false;      // the lane refuses drags
  // Its own sound, heard with the song. (Whether the Playlist shows the video's row is each person's own view: Song::videoRow.)
  bool muted = false;
  float gainDb = 0;         // kMinGainDb (silent) .. kMaxGainDb
  int sound = 0;            // which of the shown source's sounds
  bool inExports = false;   // whole mixes that are exported have it too (off: the music alone)
  bool empty() const { return sources.empty(); }  // (nothing of it is saved then)
  const VideoSource* shown() const { return active >= 0 && active < static_cast<int>(sources.size()) ? &sources[static_cast<size_t>(active)] : nullptr; }
  // The sound that plays: nullptr without one. Muted or not.
  const VideoSound* heard() const;
  bool exportable() const { return heard() && !muted; }  // there is something of it to export
  bool operator==(const SongVideo& o) const;
  bool operator!=(const SongVideo& o) const { return !(*this == o); }
};

// The song's own timecode: the time shown at song time 0 and the frame rate. Not set: the times count from 00:00:00:00.
struct SongTimecode {
  bool set = false;
  tc::Rate rate{24, 1, false};
  int64_t startFrame = 0;   // the timecode of song time 0, as a frame number at `rate`
  bool operator==(const SongTimecode& o) const;
  bool operator!=(const SongTimecode& o) const { return !(*this == o); }
};

namespace video {

inline constexpr size_t kMaxSources = 32;
inline constexpr int kMaxSide = 16384;
inline constexpr size_t kMaxSounds = 64;
inline constexpr int kMaxChannels = 64;
inline constexpr float kMinGainDb = -60.0f, kMaxGainDb = 6.0f;

// The frame of the video that song sample `sample` (from song time 0, at `sampleRate`) shows; -1 before its first and
// after its last frame, or without a video.
int64_t frameAt(const SongVideo& v, int64_t sample, int64_t sampleRate);
// The first song sample of the video's frame `frame`, and where that lies before song time 0 (negative).
int64_t sampleOf(const SongVideo& v, int64_t frame, int64_t sampleRate);

// Project file: values out of range are brought into it; a source without a name and a path is dropped.
Json toJson(const SongVideo& v);
SongVideo fromJson(const Json& j);
Json toJson(const SongTimecode& t);
SongTimecode fromJson(const Json& j, const SongTimecode& unset);

// The place on this computer stays here: a project that leaves it (a shared one, an exported one) names the file only.
void dropFolders(SongVideo& v);
// ... and what comes back keeps this computer's own places, found again by fingerprint.
void keepPlaces(SongVideo& in, const SongVideo& here);

// What differs between two songs' videos, in few words ("video moved by +12 frames"; "" when nothing does).
std::string difference(const SongVideo& a, const SongVideo& b);

}  // namespace video
}  // namespace gl
