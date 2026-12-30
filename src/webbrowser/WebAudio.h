// Gridline: the Web Browser panel's audio into the output.
//
// The CEF helper process is the single producer of a shared-memory audio ring
// (common/SharedAudio.h); this class is the single consumer. It is pulled from
// the audio callback and mixed on top of the finished output, exactly as the
// interface sounds are (main.cpp), so the browser's audio is never recorded,
// rendered or metered as part of the song. The same pulled frames feed two
// taps: a local ring for the live BPM / key readout (RealtimeAnalyzer) and a
// capture ring for the sample recorder.
//
// The mapping (and the consumer reading it) is made once per run and kept
// until the process ends: the audio thread reads it through an atomic pointer
// with no lock, and nothing is freed while it might be in use.
#pragma once

#include "common/SharedAudio.h"

#include <atomic>
#include <memory>
#include <string>

namespace gl::packs::edison {
class CaptureRing;
}

namespace gl::web {

class WebAudio {
 public:
  WebAudio();
  ~WebAudio();
  WebAudio(const WebAudio&) = delete;
  WebAudio& operator=(const WebAudio&) = delete;

  // UI thread, before the helper starts: makes the shared ring (once). False
  // when shared memory could not be made (the panel then says so).
  bool ensure();
  bool ready() const { return ring_ != nullptr; }
  // The shared memory name, for the helper's --audio-shm argument.
  const std::string& shmName() const;
  // The ring mapping (for the browser host that hands its name to the helper).
  SharedAudioBuffer* audioBuffer() { return ring_.get(); }
  // The rate the helper resamples its stream to (the device rate).
  void setTargetSampleRate(double rate) noexcept;
  double targetSampleRate() const noexcept;

  // Audio thread. Mixes the browser's audio into the output and feeds the
  // taps; never allocates, locks or calls into CEF.
  void process(float* L, float* R, int frames) noexcept;
  void processInterleaved(float* out, int frames, int channels) noexcept;

  // While muted (the panel closed) the audio thread throws the browser's
  // frames away instead of mixing them: the ring drains at once. Set from the
  // UI thread, read on the audio thread.
  void setMuted(bool muted) noexcept;
  bool muted() const noexcept;

  // The recording tap: while on, the audio thread writes what it pulls into
  // the capture ring for the recorder to drain on the UI thread.
  void setRecording(bool on) noexcept;
  bool recording() const noexcept;
  packs::edison::CaptureRing* captureRing();  // nullptr until ensure()

  // The loudest browser frame since the last call (Auto recording starts on
  // sound). Audio thread writes, UI thread takes; 0 when the panel never opened.
  float takePeak() noexcept;

  // The analysis tap: the local ring the audio thread writes and the
  // RealtimeAnalyzer reads. nullptr until ensure().
  SharedAudio* analysisRing();

 private:
  struct Impl;
  void pullChunk(Impl& impl, float* L, float* R, int n) noexcept;

  std::unique_ptr<SharedAudioBuffer> ring_;  // UI thread only
  std::unique_ptr<Impl> implOwner_;          // UI thread only; never reset
  std::atomic<Impl*> impl_{nullptr};         // the audio thread reads this
};

}  // namespace gl::web
