// Gridline - K-94: who knows the sound copies of videos (see VideoSoundFile.h).
#include "VideoSoundFile.h"
#include <algorithm>
#include <chrono>
#include <mutex>
#include <thread>

namespace gl::video {
namespace {
std::mutex gMutex;
std::shared_ptr<SoundFiles> gFiles;
std::shared_ptr<SoundFiles> soundFiles() {
  std::lock_guard<std::mutex> lock(gMutex);
  return gFiles;
}
}  // namespace

void setSoundFiles(std::shared_ptr<SoundFiles> files) {
  std::lock_guard<std::mutex> lock(gMutex);
  gFiles = std::move(files);
}

SoundFile soundFile(const std::string& fingerprint, int sound) {
  const std::shared_ptr<SoundFiles> files = soundFiles();
  return files && !fingerprint.empty() ? files->find(fingerprint, sound) : SoundFile{};
}

bool soundMaking(const std::string& fingerprint, int sound) {
  const std::shared_ptr<SoundFiles> files = soundFiles();
  return files && !fingerprint.empty() && files->making(fingerprint, sound);
}

bool waitForSound(const std::string& fingerprint, int sound, const std::function<void(double)>& progress,
                  const std::function<bool()>& cancelled, double patience) {
  using Clock = std::chrono::steady_clock;
  int64_t had = -1;
  Clock::time_point grew = Clock::now();
  while (true) {
    const bool making = soundMaking(fingerprint, sound);  // (asked first: a copy done in between is seen below)
    const SoundFile f = soundFile(fingerprint, sound);
    if (f.ok() && f.ready >= f.frames) return true;
    if (cancelled && cancelled()) return false;
    const int64_t has = f.ok() ? f.ready : -1;
    if (making || has > had) had = std::max(had, has), grew = Clock::now();
    else if (has < 0 || std::chrono::duration<double>(Clock::now() - grew).count() > patience) return false;
    if (progress) progress(f.ok() ? static_cast<double>(f.ready) / static_cast<double>(f.frames) : 0.0);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

}  // namespace gl::video
