// Gridline - K-94: the sound copy of a video, the one thing the maker of the working copies (V2, V3) and the engine that
// plays it (V7a) share.
//
// A video's own sound is played from a plain PCM WAV (RF64 when it is over 4 GB) in the working cache on this computer,
// one per sound stream that was asked for. The copy's frame 0 is the moment of the video's first picture: whoever writes
// it has resolved the start times of the streams, the encoder's delay and gaps in the time stamps (silence where there is
// none). Rate and channels are the stream's own; 16 bit when the source has no more, else 24.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace gl::video {

struct SoundFile {
  std::string path;       // the WAV
  int rate = 0;           // frames a second
  int channels = 0;       // in WAV order (foldDown knows the usual layouts)
  int64_t frames = 0;     // whole length; `ready` of them are written
  int64_t ready = 0;      // a copy still being made may be played up to here
  bool ok() const { return !path.empty() && rate > 0 && channels > 0 && frames > 0; }
};

// Who knows the copies on this computer (the working cache; tests put in their own). Asked on the thread that builds the
// engine's program, never on the audio thread. Not ok(): there is none yet, the video is silent until a later build.
class SoundFiles {
 public:
  virtual ~SoundFiles() = default;
  virtual SoundFile find(const std::string& fingerprint, int sound) = 0;
  // It is being made, or waits for its turn: an export waits for it (any thread).
  virtual bool making(const std::string&, int) { return false; }
};
void setSoundFiles(std::shared_ptr<SoundFiles> files);  // null: none
SoundFile soundFile(const std::string& fingerprint, int sound);
bool soundMaking(const std::string& fingerprint, int sound);

// Waits until the whole copy is there. `progress` gets 0..1 of it, a few times a second, also while it does not grow.
// false: cancelled, or nobody makes it and it has not grown for `patience` seconds (one that is not there at all: at once).
bool waitForSound(const std::string& fingerprint, int sound, const std::function<void(double)>& progress,
                  const std::function<bool()>& cancelled, double patience = 10);

}  // namespace gl::video
