// Gridline — K-567: the output of an installed plugin after a cut group cut its channel.
//
// A plugin keeps its voices to itself: it may ring on after every "sound off" message. So the
// plugin's own output (not what else is in the channel's buffer) fades to silence over 4 ms at the cut
// and opens again
//   - at the next note: at once when the plugin is silent by then, else over 4 ms (its old tail);
//   - when it has been silent (every output under -100 dBFS) for a second;
//   - when it is not a tail that dies away but a sound of its own (a drone, its own sequencer), no
//     sooner than 1 s after the cut, over 20 ms.
// "Not dying away" is measured on the energy of 100 ms steps from the cut on: the last half second,
// second or two seconds equal the same length before them, step by step (together within 10%, and no
// more than 4% lower in all); or, for a sound that repeats at no such length, after 8 s the last 4 s
// hold at least 70% of the energy of the 4 s before. A slow tremolo on a dying tail repeats at no length,
// and a tail of a minute loses more than that.
// Everything counts samples, so an export and every block size give the same result.
// Audio thread only: fixed size, no allocation, no lock.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gl::host {

class CutGate {
 public:
  static constexpr double kFadeSeconds = 0.004, kOwnFadeSeconds = 0.020, kSilenceSeconds = 1.0;
  static constexpr float kSilence = 1e-5f;  // -100 dBFS
  static constexpr float kHushed = 1e-4f;   // -80 dBFS: opening on this is no click

  void configure(double sampleRate) {
    if (!(sampleRate > 0) || sampleRate == rate_) return;
    rate_ = sampleRate;
    fade_ = std::max<int64_t>(1, std::llround(kFadeSeconds * rate_));
    step_ = std::max<int64_t>(1, std::llround(0.1 * rate_));
    silence_ = std::max<int64_t>(1, std::llround(kSilenceSeconds * rate_));
  }
  int fadeSamples() const { return static_cast<int>(fade_); }
  // Open, and nothing waits: process() would change nothing.
  bool idle() const { return !closed_ && g_ >= 1.0f && count_ == 0; }
  // Whether it last opened because the plugin had gone silent by itself (cleared by the next cut).
  bool openedInSilence() const { return openedInSilence_; }

  // The cut / the next note, at output sample `at` (positions never go back).
  void close(int64_t at) {
    if (count_ < kOps) push(at, true);
  }
  void open(int64_t at) {
    if (count_ > 0 && back().close && back().at >= at) --count_;  // the note is on the cut's own sample
    if (!(count_ > 0 ? back().close : closed_)) return;
    if (count_ == kOps) --count_;
    push(at, false);
  }

  // n samples of `channels` outputs from output sample `start` on.
  void process(int64_t start, int n, float* const* out, int channels) {
    for (int i = 0; i < n; ++i) {
      while (count_ > 0 && ops_[head_].at <= start + i) {
        const bool close = ops_[head_].close;
        head_ = (head_ + 1) % kOps;
        --count_;
        if (close) shut();
        else if (closed_) reopen(hushed_ >= std::min(fade_, since_) && hushed_ >= kFewSamples ? 0 : fade_);
      }
      float peak = 0;
      double energy = 0;
      for (int c = 0; c < channels; ++c) {
        const float x = out[c][i];
        peak = std::max(peak, std::fabs(x));
        energy += static_cast<double>(x) * static_cast<double>(x);
      }
      quiet_ = peak < kSilence ? quiet_ + 1 : 0;
      hushed_ = peak < kHushed ? hushed_ + 1 : 0;
      if (closed_) {
        ++since_;
        sum_ += std::isfinite(energy) ? energy : 0.0;
        if (++inStep_ == step_) {
          steps_[done_ % kSteps] = sum_;
          ++done_;
          sum_ = 0;
          inStep_ = 0;
          if (ownSound()) reopen(std::max<int64_t>(1, std::llround(kOwnFadeSeconds * rate_)));
        }
        if (closed_ && quiet_ >= silence_) {
          reopen(0);
          openedInSilence_ = true;
        }
      }
      if (closed_) g_ = std::max(0.0f, g_ - 1.0f / static_cast<float>(fade_));
      else if (g_ < 1.0f) g_ = std::min(1.0f, g_ + rise_);
      if (g_ < 1.0f)
        for (int c = 0; c < channels; ++c) out[c][i] *= g_;
    }
  }

 private:
  static constexpr int kOps = 128, kSteps = 80;
  static constexpr int64_t kFewSamples = 16;
  struct Op {
    int64_t at = 0;
    bool close = false;
  };
  const Op& back() const { return ops_[(head_ + count_ - 1) % kOps]; }
  void push(int64_t at, bool close) { ops_[(head_ + count_++) % kOps] = Op{at, close}; }
  void shut() {
    if (!closed_) quiet_ = hushed_ = 0;
    closed_ = true;
    openedInSilence_ = false;
    since_ = inStep_ = 0;
    done_ = 0;
    sum_ = 0;
  }
  void reopen(int64_t fade) {
    closed_ = false;
    if (fade <= 0) g_ = 1.0f;
    rise_ = 1.0f / static_cast<float>(std::max<int64_t>(1, fade));
  }
  double step(int back) const { return steps_[(done_ - 1 - back) % kSteps]; }  // 0: the last one
  bool ownSound() const {
    if (done_ < 10) return false;
    for (int h : {5, 10, 20}) {
      if (done_ < 2 * h) break;
      double now = 0, before = 0, apart = 0;
      for (int k = 0; k < h; ++k) {
        now += step(k);
        before += step(k + h);
        apart += std::fabs(step(k) - step(k + h));
      }
      if (before > 0 && apart <= 0.10 * before && now >= 0.96 * before) return true;
    }
    if (done_ < kSteps) return false;
    double now = 0, before = 0;
    for (int k = 0; k < kSteps / 2; ++k) now += step(k), before += step(k + kSteps / 2);
    return before > 0 && now >= 0.7 * before;
  }

  double rate_ = 0;
  int64_t fade_ = 192, step_ = 4800, silence_ = 24000;
  Op ops_[kOps];
  int head_ = 0, count_ = 0;
  bool closed_ = false, openedInSilence_ = false;
  float g_ = 1.0f, rise_ = 1.0f;
  int64_t quiet_ = 0, hushed_ = 0, since_ = 0, inStep_ = 0;  // samples: silent (hushed) in a row, since the cut, in this step
  int done_ = 0;                                // steps since the cut
  double sum_ = 0, steps_[kSteps] = {};
};

}  // namespace gl::host
