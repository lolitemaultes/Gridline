// Gridline: records the browser's audio (the capture ring the audio thread
// fills) into a WAV file while it plays, a little every frame. Ported from
// BrowserVST3's SampleRecorder onto Gridline's capture ring and a streaming
// WAV writer (the file can be long; the ring only holds seconds).
#pragma once

#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace gl::packs::edison {
class CaptureRing;
}

namespace gl::web {

class SampleRecorder {
 public:
  static constexpr double kMaxSeconds = 600.0;  // as the reference: ten minutes

  SampleRecorder();
  ~SampleRecorder();
  SampleRecorder(const SampleRecorder&) = delete;
  SampleRecorder& operator=(const SampleRecorder&) = delete;

  // UI thread. Starts a new WAV at `path` (32-bit float stereo); what the
  // capture ring holds from now on is written by pump(). `ring` must outlive
  // the recording.
  bool start(const std::string& path, double sampleRate, packs::edison::CaptureRing& ring);
  // Every frame while recording: drains what the audio thread captured into the file.
  void pump();
  // Writes the header sizes and closes the file.
  void stop();

  bool recording() const { return recording_; }
  double seconds() const { return sampleRate_ > 0 ? static_cast<double>(framesWritten_) / sampleRate_ : 0.0; }
  const std::string& path() const { return path_; }

 private:
  bool writeHeader(std::uint32_t dataBytes);
  void writeFrames(const float* L, const float* R, int n);

  std::ofstream out_;
  std::string path_;
  packs::edison::CaptureRing* ring_ = nullptr;
  std::size_t readPos_ = 0;
  std::uint64_t framesWritten_ = 0;
  double sampleRate_ = 44100.0;
  bool recording_ = false;
  std::vector<float> left_, right_, interleaved_;
};

}  // namespace gl::web
