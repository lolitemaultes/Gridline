#include "WebAudio.h"

#include "packs/edison/edison.h"

#include <algorithm>
#include <cmath>

namespace gl::web {
namespace {
constexpr int kMaxChunk = 512;  // frames per pull: small enough to stay in cache
}  // namespace

// What the audio thread touches. Made once on the UI thread, published as a
// complete object, and never freed before the process ends.
struct WebAudio::Impl {
  explicit Impl(SharedAudio& ring)
      : consumer(ring),
        analysisRing(std::make_unique<SharedAudio>()),
        analysis(*analysisRing),
        capture(std::make_unique<packs::edison::CaptureRing>()) {}

  AudioRingConsumer consumer;
  std::unique_ptr<SharedAudio> analysisRing;
  AudioRingProducer analysis;
  std::unique_ptr<packs::edison::CaptureRing> capture;
  std::atomic<bool> recording{false};
  std::atomic<bool> muted{false};
  std::atomic<float> peak{0.0f};
};

WebAudio::WebAudio() = default;
WebAudio::~WebAudio() = default;

bool WebAudio::ensure() {
  if (ring_) return true;

  auto ring = std::make_unique<SharedAudioBuffer>();
  if (!ring->create()) return false;

  implOwner_ = std::make_unique<Impl>(*ring->get());
  ring_ = std::move(ring);
  impl_.store(implOwner_.get(), std::memory_order_release);
  return true;
}

const std::string& WebAudio::shmName() const {
  static const std::string empty;
  return ring_ ? ring_->name() : empty;
}

void WebAudio::setTargetSampleRate(double rate) noexcept {
  if (ring_) ring_->setTargetSampleRate(rate);
}

double WebAudio::targetSampleRate() const noexcept { return ring_ ? ring_->getTargetSampleRate() : 0.0; }

void WebAudio::setRecording(bool on) noexcept {
  if (Impl* impl = impl_.load(std::memory_order_acquire)) impl->recording.store(on, std::memory_order_release);
}

bool WebAudio::recording() const noexcept {
  Impl* impl = impl_.load(std::memory_order_acquire);
  return impl && impl->recording.load(std::memory_order_acquire);
}

packs::edison::CaptureRing* WebAudio::captureRing() { return implOwner_ ? implOwner_->capture.get() : nullptr; }

float WebAudio::takePeak() noexcept {
  Impl* impl = impl_.load(std::memory_order_acquire);
  if (!impl) return 0.0f;
  return impl->peak.exchange(0.0f, std::memory_order_acq_rel);
}

SharedAudio* WebAudio::analysisRing() { return implOwner_ ? implOwner_->analysisRing.get() : nullptr; }

void WebAudio::setMuted(bool muted) noexcept {
  if (Impl* impl = impl_.load(std::memory_order_acquire)) impl->muted.store(muted, std::memory_order_release);
}

bool WebAudio::muted() const noexcept {
  Impl* impl = impl_.load(std::memory_order_acquire);
  return impl && impl->muted.load(std::memory_order_acquire);
}

void WebAudio::pullChunk(Impl& impl, float* L, float* R, int n) noexcept {
  if (impl.muted.load(std::memory_order_relaxed)) {
    // The panel is closed: drop whatever the helper left, keep the indices current.
    impl.consumer.discard(static_cast<int>(kAudioRingFrames));
    std::fill(L, L + n, 0.0f);
    std::fill(R, R + n, 0.0f);
    return;
  }

  impl.consumer.pull(L, R, n);
  impl.analysis.pushPlanar(L, R, n);

  float peak = impl.peak.load(std::memory_order_relaxed);
  for (int i = 0; i < n; ++i) peak = std::max(peak, std::max(std::abs(L[i]), std::abs(R[i])));
  impl.peak.store(peak, std::memory_order_relaxed);

  if (impl.recording.load(std::memory_order_relaxed)) impl.capture->write(L, R, n, true);
}

void WebAudio::process(float* L, float* R, int frames) noexcept {
  Impl* impl = impl_.load(std::memory_order_acquire);
  if (!impl || !L || !R || frames <= 0) return;

  float chunkL[kMaxChunk], chunkR[kMaxChunk];
  for (int done = 0; done < frames;) {
    const int n = std::min(kMaxChunk, frames - done);
    pullChunk(*impl, chunkL, chunkR, n);
    for (int i = 0; i < n; ++i) {
      L[done + i] += chunkL[i];
      R[done + i] += chunkR[i];
    }
    done += n;
  }
}

void WebAudio::processInterleaved(float* out, int frames, int channels) noexcept {
  Impl* impl = impl_.load(std::memory_order_acquire);
  if (!impl || !out || channels <= 0 || frames <= 0) return;

  float chunkL[kMaxChunk], chunkR[kMaxChunk];
  for (int done = 0; done < frames;) {
    const int n = std::min(kMaxChunk, frames - done);
    pullChunk(*impl, chunkL, chunkR, n);
    if (channels == 1) {
      for (int i = 0; i < n; ++i) out[done + i] += 0.5f * (chunkL[i] + chunkR[i]);
    } else {
      for (int i = 0; i < n; ++i) {
        float* frame = out + static_cast<std::size_t>(done + i) * static_cast<std::size_t>(channels);
        frame[0] += chunkL[i];
        frame[1] += chunkR[i];
      }
    }
    done += n;
  }
}

}  // namespace gl::web
