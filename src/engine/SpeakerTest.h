// Gridline - the tone of Settings > Audio > Test speakers (GitHub #114): start() and stop() on the UI thread, mix() on the audio thread.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace gl {

class SpeakerTest {
 public:
  enum class Side : uint32_t { Off, Left, Right, Both };
  static constexpr double kSeconds = 6.0, kFadeSeconds = 0.02, kHz = 440.0;
  static constexpr float kLevel = 0.2f;

  void start(Side side) { state_.store((++serial_ << 2) | static_cast<uint32_t>(side), std::memory_order_release); }
  void stop() { start(Side::Off); }
  Side playing() const { return sideOf(state_.load(std::memory_order_acquire)); }

  void mix(float* interleaved, int frames, double rate) noexcept {
    uint32_t s = state_.load(std::memory_order_acquire);
    if (s != seen_) seen_ = s, left_ = kSeconds;
    if (rate <= 0 || (sideOf(s) == Side::Off && gain_[0] <= 0 && gain_[1] <= 0)) return;
    const auto fade = static_cast<float>(kLevel / (kFadeSeconds * rate));
    const double step = 2 * 3.14159265358979323846 * kHz / rate;
    for (int i = 0; i < frames; ++i) {
      if (left_ <= 0 && sideOf(s) != Side::Off) {
        const uint32_t ended = s & ~3u;
        if (state_.compare_exchange_strong(s, ended, std::memory_order_acq_rel)) s = ended;
        else left_ = kSeconds;
        seen_ = s;
      }
      left_ -= 1.0 / rate;
      const Side side = sideOf(s);
      const bool on[2] = {side == Side::Left || side == Side::Both, side == Side::Right || side == Side::Both};
      const auto tone = static_cast<float>(std::sin(phase_));
      if ((phase_ += step) > 6.28318530717958647692) phase_ -= 6.28318530717958647692;
      for (int c = 0; c < 2; ++c) {
        gain_[c] = on[c] ? std::min(kLevel, gain_[c] + fade) : std::max(0.0f, gain_[c] - fade);
        interleaved[2 * i + c] += tone * gain_[c];
      }
    }
  }

 private:
  static Side sideOf(uint32_t s) { return static_cast<Side>(s & 3u); }

  std::atomic<uint32_t> state_{0};
  uint32_t serial_ = 0;  // UI thread
  uint32_t seen_ = 0;    // audio thread, as the rest
  double left_ = 0, phase_ = 0;
  float gain_[2] = {0, 0};
};

}  // namespace gl
