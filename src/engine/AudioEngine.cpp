#include "AudioEngine.h"
#include "core/ClampSafe.h"
#include "ArmedRing.h"
#include "DeadlineCounter.h"
#include "Denormals.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include "Dsp.h"
#include "Resample.h"
#include "SampleTap.h"
#include "../core/Lfo.h"
#include "../core/Perform.h"
#include "../core/SurroundOps.h"
#include "pitch/Kernel.h"
#include "../packs/edison/edison.h"
#include "../core/ClampSafe.h"

namespace gl {

namespace {
constexpr uint32_t kLiveNoteBit = 0x80000000u;

inline float peakOf(const float* x, int n) {
  float p = 0;
  for (int i = 0; i < n; ++i) p = std::max(p, std::fabs(x[i]));
  return p;
}
inline void storeMax(std::atomic<float>& a, float v) {
  float cur = a.load(std::memory_order_relaxed);
  while (v > cur && !a.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {
  }
}

// 0.7.9: live song-parameter swing & groove accent evaluation (audio thread, zero allocation).
// `swing`: the live swing amount to place the note with (< 0: the Program's live value now).
inline double liveNoteOnTick(const Program* p, const ProgChannel& ch, const NoteEv& e, float swing = -1.0f) {
  const double raw = noteOnTick(e);
  if (p->swingLinked && (e.flags & kNoteSwingTiming) && p->liveGroove.active) {
    const double eff = std::clamp(static_cast<double>(swing >= 0.0f ? swing : p->modSwing) * static_cast<double>(ch.swingMix), 0.0, 1.0);
    if (eff > 0.0) return std::max(0.0, raw + eff * (p->liveGroove.map(raw) - raw));
  }
  return raw;
}
inline double liveNoteOffTick(const Program* p, const ProgChannel& ch, const NoteEv& e) {
  const double rawOff = noteOffTick(e);
  if (p->swingLinked && (e.flags & kNoteSwingTiming) && p->liveGroove.active) {
    const double rawOn = noteOnTick(e);
    const double on = liveNoteOnTick(p, ch, e);
    const double shift = on - rawOn;
    if (shift != 0.0) return ch.swingTruncate ? std::max(on + 1.0, rawOff) : std::max(on + 1.0, rawOff + shift);
  }
  return rawOff;
}
// The song's master pitch plus the channel's fine tune (ProgChannel::masterPitch), or with a live
// internal link on the master pitch, its live value plus the fine tune.
inline float channelMaster(const Program* p, const ProgChannel& c) {
  return p->masterPitchLinked ? p->modMasterPitch + c.finePitch : c.masterPitch;
}
inline float liveNoteVelocity(const Program* p, const ProgChannel& ch, const NoteEv& e) {
  if (p->grooveAccentLinked && (e.flags & kNoteSwingAccent) && p->liveGroove.accents) {
    const float eff = std::clamp(p->modGrooveAccent * ch.swingMix, 0.0f, 1.0f);
    const float f = 1.0f + eff * (p->liveGroove.velocityAt(noteOnTick(e)) - 1.0f);
    return std::clamp(e.velocity * f, 0.0f, 1.0f);
  }
  return e.velocity;
}
}  // namespace

AudioEngine::AudioEngine(double sampleRate) : sr_(sampleRate), queue_(kQueue) {
  tap::touchThread();  // OpenBSD: no lock on the audio thread for a first touch
  modTempoMap_.setConstant(140.0, kDefaultPpq);  // pre-allocate 1-seg storage for audio-thread updates
  for (auto& row : inSnap_) std::fill(std::begin(row), std::end(row), static_cast<int8_t>(-1));  // K-477 H2
  // Pre-allocate every bus the mixer can have, so the audio thread never allocates.
  size_t buses = static_cast<size_t>(kMaxMixerInserts) + 2;
  busL_.assign(buses, std::vector<float>(kMaxBlock, 0.f));
  busR_.assign(buses, std::vector<float>(kMaxBlock, 0.f));
  scL_.assign(buses, std::vector<float>(kMaxBlock, 0.f));
  scR_.assign(buses, std::vector<float>(kMaxBlock, 0.f));
  preL_.assign(buses, std::vector<float>(kMaxBlock, 0.f));
  preR_.assign(buses, std::vector<float>(kMaxBlock, 0.f));
  busZeroLen_.assign(buses, kMaxBlock);  // (K-142: they start silent)
  busSilentNow_.assign(buses, 0);
  for (auto* v : {&tmpL_, &tmpR_}) v->assign(kMaxBlock, 0.f);
  for (auto* v : {&devTapL_, &devTapR_}) v->assign(static_cast<size_t>(kMaxDevicePairs) * kMaxBlock, 0.f);
  devBed_.assign(static_cast<size_t>(spatial::kMaxBed) * kMaxBlock, 0.f);  // K-480
  earBed_.assign(static_cast<size_t>(spatial::kMaxBed) * kMaxBlock, 0.f);  // K-480
  earOut_.assign(2 * static_cast<size_t>(kMaxBlock), 0.f);
  scratch_.resize(WorkerPool::kMaxThreads);
  for (auto& r : bendRange_) r.store(2.0f);
  for (auto& m : macro_) m.store(-1.f);
  for (auto& m : hostParam_) m.store(-1.f);
  for (auto& d : hostDirty_) d.store(0);
  clockOut_.out = &syncRing_;
  inQueue_.assign(kInputQueueFrames * kMaxInputChannels, 0.f);
  inBuf_.assign(kMaxInputChannels, std::vector<float>(kMaxBlock, 0.f));
  for (int c = 0; c < kMaxInputChannels; ++c) inPtrs_[c] = inBuf_[static_cast<size_t>(c)].data();  // K-170
  silence_.assign(kMaxBlock, 0.f);
  tickHist_.assign(kTickHistory, -1.0);
  recTick_.assign(kMaxBlock, -1.0);
  rawTick_.assign(kMaxBlock, -1.0);   // K-123 (0.7.7)
  recHist_.assign(kTickHistory, 0);
  // K-407 / K-417: pre-allocate browser preview stretch voice and scratch buffers (zero RT allocs).
  pvOutL_.assign(kMaxBlock, 0.f);
  pvOutR_.assign(kMaxBlock, 0.f);
  for (PvVoice& v : pvVoice_) v.voice.prepare(2, sr_, 4.0, 4.0, true, stretch::Engine::Stretch, 0, 0, true);
}

// ---- audio input & recording (J-8, K-430) ------------------------------------

void AudioEngine::setInputChannels(int channels) {
  inChannels_.store(std::clamp(channels, 0, kMaxInputChannels), std::memory_order_relaxed);
  clearInput();
}

void AudioEngine::setInputSampleRate(double sr) {
  inRate_.store(sr > 0.0 && std::isfinite(sr) ? sr : 0.0, std::memory_order_relaxed);
  clearInput();
}

void AudioEngine::setInputPrefill(int frames) {
  const int p = std::max(0, frames);
  inPrefill_.store(p, std::memory_order_relaxed);
  inEffPrefill_.store(p, std::memory_order_relaxed);
  inResetGen_.fetch_add(1, std::memory_order_release);
}

void AudioEngine::clearInput() {
  inTail_.store(inHead_.load(std::memory_order_acquire), std::memory_order_release);
  inUnderruns_.store(0, std::memory_order_relaxed);
  inFramesPushed_.store(0, std::memory_order_relaxed);
  inObservedBurst_.store(0, std::memory_order_relaxed);
  inEffPrefill_.store(inPrefill_.load(std::memory_order_relaxed), std::memory_order_relaxed);
  inStatusPeakL_.store(0.f, std::memory_order_relaxed);
  inStatusPeakR_.store(0.f, std::memory_order_relaxed);
  inResetGen_.fetch_add(1, std::memory_order_release);
}

void AudioEngine::pushInput(const float* x, int frames) {
  const int ch = inChannels_.load(std::memory_order_relaxed);
  pushInput(x, frames, ch);
}

void AudioEngine::pushInput(const float* x, int frames, int stride) {
  const int ch = inChannels_.load(std::memory_order_relaxed);
  if (!x || frames <= 0 || ch <= 0 || stride <= 0) return;
  const int copyCh = std::min(ch, stride);
  size_t head = inHead_.load(std::memory_order_relaxed);
  const size_t tail = inTail_.load(std::memory_order_acquire);
  int pushed = 0;
  for (int i = 0; i < frames; ++i) {
    if (head - tail >= kInputQueueFrames) break;  // full: the newest frames are dropped
    float* dst = &inQueue_[(head % kInputQueueFrames) * kMaxInputChannels];
    const float* src = x + static_cast<size_t>(i) * static_cast<size_t>(stride);
    for (int c = 0; c < copyCh; ++c) dst[c] = std::isfinite(src[c]) ? src[c] : 0.f;
    for (int c = copyCh; c < ch; ++c) dst[c] = copyCh > 0 ? dst[0] : 0.f;  // mono hardware -> duplicate cleanly
    ++head;
    ++pushed;
  }
  inHead_.store(head, std::memory_order_release);
  if (pushed > 0) inFramesPushed_.fetch_add(static_cast<uint64_t>(pushed), std::memory_order_relaxed);
}

float AudioEngine::takeInputPeak(int channel) {
  if (channel < 0 || channel >= kMaxInputChannels) return 0.f;
  return inPeak_[channel].exchange(0.f, std::memory_order_relaxed);
}

void AudioEngine::takeInputStatusPeaks(float& l, float& r) {
  l = inStatusPeakL_.exchange(0.f, std::memory_order_relaxed);
  r = inStatusPeakR_.exchange(0.f, std::memory_order_relaxed);
}

const packs::edison::CaptureRing& AudioEngine::inputTap() {
  if (!tapOwn_) {
    tapOwn_ = std::make_shared<packs::edison::CaptureRing>();
    tap_.store(tapOwn_.get(), std::memory_order_release);
  }
  return *tapOwn_;
}

void AudioEngine::setInputTap(int first, bool stereo) {
  if (first >= 0) inputTap();
  tapStereo_.store(stereo, std::memory_order_relaxed);
  tapFirst_.store(first < 0 ? -1 : std::min(first, kMaxInputChannels - 1), std::memory_order_release);
}

void AudioEngine::setRecordLatency(int samples) {
  recLatency_.store(std::clamp(samples, 0, static_cast<int>(kTickHistory) - kMaxBlock - 1));
}

void AudioEngine::pushRecEvent(const RecEvent& e) {
  const size_t h = reHead_.load(std::memory_order_relaxed);
  if (h - reTail_.load(std::memory_order_acquire) >= kRecEvents) return;  // UI stalled: drop
  recEvents_[h % kRecEvents] = e;
  reHead_.store(h + 1, std::memory_order_release);
}

bool AudioEngine::popRecEvent(RecEvent& e) {
  const size_t t = reTail_.load(std::memory_order_relaxed);
  if (t == reHead_.load(std::memory_order_acquire)) return false;
  e = recEvents_[t % kRecEvents];
  reTail_.store(t + 1, std::memory_order_release);
  return true;
}

void AudioEngine::readDeviceInput(int n) {
  const int ch = inChannels_.load(std::memory_order_relaxed);
  const size_t head = inHead_.load(std::memory_order_acquire);
  size_t tail = inTail_.load(std::memory_order_relaxed);
  // K-430: reset audio-thread state safely whenever input config/prefill/clear changed.
  const uint32_t gen = inResetGen_.load(std::memory_order_acquire);
  if (gen != inSeenResetGen_) {
    inSeenResetGen_ = gen;
    inPrimed_ = false;
    inWasUnderrun_ = false;
    inFadeIn_ = 0;
    inLastHead_ = tail;
    inWaveFrames_ = 0;
    inGapFrames_ = 0;
    inBurstEst_ = 0;
    inMaxGap_ = 0;
    inAdaptPrefill_ = 0;
    inWinMinAvail_ = ~size_t{0};
    inWinFrames_ = 0;
    inSrcPhase_ = 0.0;
    inLpPos_ = tail;
    inLpRatio_ = 1.0;
    for (int c = 0; c < kMaxInputChannels; ++c) inHist_[c] = inLpZ1_[c] = inLpZ2_[c] = 0.f;
  }
  size_t avail = head - tail;
  const size_t basePrefill = static_cast<size_t>(inPrefill_.load(std::memory_order_relaxed));
  const size_t un = static_cast<size_t>(std::max(0, n));
  const double inRate = inRate_.load(std::memory_order_relaxed);
  const bool resample = inRate > 0.0 && sr_ > 0.0 && std::fabs(inRate - sr_) >= 0.5;
  const double ratio = resample ? std::clamp(inRate / sr_, 0.125, 8.0) : 1.0;

  // Input frames required to produce `n` output frames at `ratio`.
  size_t adv = un;
  size_t needIn = un;
  if (resample && un > 0) {
    const double lastPos = inSrcPhase_ + static_cast<double>(un - 1) * ratio;
    const auto kLast = static_cast<size_t>(lastPos);
    const double nextPos = inSrcPhase_ + static_cast<double>(un) * ratio;
    adv = static_cast<size_t>(nextPos);
    // Async streams hold prefill so 4-point Hermite has full lookahead (kLast + 2);
    // synchronous lockstep callers (basePrefill == 0) need only `adv` frames.
    needIn = basePrefill > 0 ? std::max(adv, kLast + 3) : std::max<size_t>(1, adv);
  }

  static constexpr size_t kMaxAdaptiveIn = kInputQueueFrames / 3;
  static constexpr int kDeclickFrames = 32;
  const size_t basePrefillIn = resample ? static_cast<size_t>(std::ceil(static_cast<double>(basePrefill) * ratio)) : basePrefill;

  // Track capture arrival bursts and silent inter-arrival gaps (async capture devices only).
  if (basePrefill > 0) {
    const size_t arrived = head >= inLastHead_ ? (head - inLastHead_) : 0;
    inLastHead_ = head;
    if (arrived > 0) {
      inWaveFrames_ = std::min(inWaveFrames_ + arrived, kMaxAdaptiveIn);
      if (inGapFrames_ > 0) {
        inMaxGap_ = std::min(std::max(inMaxGap_, inGapFrames_), kMaxAdaptiveIn);
        inGapFrames_ = 0;
      }
      if (inWaveFrames_ > inBurstEst_) inBurstEst_ = inWaveFrames_;
    } else {
      if (inWaveFrames_ > 0) {
        inBurstEst_ = std::min(std::max(inBurstEst_, inWaveFrames_), kMaxAdaptiveIn);
        inWaveFrames_ = 0;
      }
      if (head > 0) inGapFrames_ = std::min(inGapFrames_ + std::max<size_t>(1, adv), kMaxAdaptiveIn);
    }
  } else {
    inLastHead_ = head;
  }

  const size_t targetPrefillIn = basePrefill > 0 ? std::max(basePrefillIn, inAdaptPrefill_) : 0;

  // Hard overflow guard: only immediately trim when close to overflowing the ring capacity
  // (never chop normal PulseAudio / PipeWire capture bursts of 4096..10000+ frames).
  const size_t hardMax = kInputQueueFrames - std::max<size_t>(needIn * 4, 4096);
  if (avail > hardMax) {
    const size_t keep = std::min(avail, needIn + targetPrefillIn + std::max(inBurstEst_, basePrefillIn));
    tail = head - keep;
    avail = keep;
    inSrcPhase_ = 0.0;
    if (inLpPos_ < tail) inLpPos_ = tail;
    if (tail > 0) {
      const size_t prevIdx = ((tail - 1) % kInputQueueFrames) * kMaxInputChannels;
      for (int c = 0; c < ch; ++c) inHist_[c] = inQueue_[prevIdx + static_cast<size_t>(c)];
    }
    if (inPrimed_ && basePrefill > 0) inFadeIn_ = kDeclickFrames;
  }

  // Prime once enough frames have accumulated for this block plus the jitter buffer.
  if (!inPrimed_ && avail >= needIn + targetPrefillIn && avail > 0) {
    inPrimed_ = true;
    if (inWasUnderrun_ && basePrefill > 0) inFadeIn_ = kDeclickFrames;
    inWinMinAvail_ = avail;
    inWinFrames_ = 0;
  }

  // Sustained-backlog guard (async capture): only trim excess steady-state latency if the
  // minimum queue depth stayed persistently high across a full observation window.
  if (inPrimed_ && basePrefill > 0 && un > 0) {
    inWinMinAvail_ = std::min(inWinMinAvail_, avail);
    inWinFrames_ += std::max<size_t>(1, adv);
    const size_t burstSpan = std::max(inBurstEst_, inMaxGap_);
    const size_t winLen = std::max<size_t>(static_cast<size_t>(std::max(1.0, sr_ * 0.5) * ratio), 2 * std::max(burstSpan, basePrefillIn) + 1024);
    if (inWinFrames_ >= winLen) {
      const size_t highMargin = targetPrefillIn + std::max<size_t>(burstSpan, 2048);
      if (inWinMinAvail_ > highMargin && avail > targetPrefillIn + needIn) {
        const size_t drop = std::min(inWinMinAvail_ - targetPrefillIn, avail - (targetPrefillIn + needIn));
        if (drop > 0) {
          tail += drop;
          avail -= drop;
          if (inLpPos_ < tail) inLpPos_ = tail;
          if (tail > 0) {
            const size_t prevIdx = ((tail - 1) % kInputQueueFrames) * kMaxInputChannels;
            for (int c = 0; c < ch; ++c) inHist_[c] = inQueue_[prevIdx + static_cast<size_t>(c)];
          }
          inFadeIn_ = kDeclickFrames;
        }
      }
      inWinMinAvail_ = ~size_t{0};
      inWinFrames_ = 0;
    }
  }

  // Anti-aliasing 2-pole Butterworth low-pass prefilter on newly arrived input frames when
  // downsampling significantly (e.g. 96 kHz -> 44.1 kHz, ratio > 1.15). Zero allocations.
  if (resample && ratio > 1.15 && ch > 0) {
    if (std::fabs(ratio - inLpRatio_) > 1e-6) {
      inLpRatio_ = ratio;
      const double fc = std::clamp(0.45 / ratio, 0.02, 0.45);
      const double K = std::tan(3.14159265358979323846 * fc);
      const double norm = 1.0 / (1.0 + 1.4142135623730951 * K + K * K);
      inLpB0_ = static_cast<float>(K * K * norm);
      inLpB1_ = static_cast<float>(2.0 * inLpB0_);
      inLpB2_ = inLpB0_;
      inLpA1_ = static_cast<float>(2.0 * (K * K - 1.0) * norm);
      inLpA2_ = static_cast<float>((1.0 - 1.4142135623730951 * K + K * K) * norm);
      for (int c = 0; c < kMaxInputChannels; ++c) inLpZ1_[c] = inLpZ2_[c] = 0.f;
      inLpPos_ = tail;
    }
    if (inLpPos_ < tail) inLpPos_ = tail;
    while (inLpPos_ < head) {
      float* frame = &inQueue_[(inLpPos_ % kInputQueueFrames) * kMaxInputChannels];
      for (int c = 0; c < ch; ++c) {
        const float x0 = frame[c];
        const float y0 = inLpB0_ * x0 + inLpZ1_[c];
        inLpZ1_[c] = inLpB1_ * x0 - inLpA1_ * y0 + inLpZ2_[c];
        inLpZ2_[c] = inLpB2_ * x0 - inLpA2_ * y0;
        frame[c] = y0;
      }
      ++inLpPos_;
    }
  } else {
    inLpPos_ = head;
  }

  size_t outProduced = 0;
  size_t inConsumed = 0;
  bool underran = false;

  if (inPrimed_) {
    if (!resample) {
      outProduced = std::min(avail, un);
      inConsumed = outProduced;
      underran = outProduced < un;
    } else if (avail >= needIn) {
      outProduced = un;
      inConsumed = adv;
    } else {
      // Partial resampled block on underrun: emit as many valid output frames as available.
      underran = true;
      if (avail > 0) {
        const size_t maxOut = static_cast<size_t>(std::floor(std::max(0.0, static_cast<double>(avail) - inSrcPhase_) / ratio));
        outProduced = std::min(un, maxOut);
        inConsumed = std::min(avail, static_cast<size_t>(std::floor(inSrcPhase_ + static_cast<double>(outProduced) * ratio)));
      }
    }
  }

  if (underran) {
    inPrimed_ = false;
    inWasUnderrun_ = true;
    if (avail > 0 || head > 0) inUnderruns_.fetch_add(1, std::memory_order_relaxed);
    if (basePrefill > 0) {
      // Expand adaptive jitter prefill to absorb the observed burst + jitter margin.
      const size_t span = std::max(inBurstEst_, inMaxGap_);
      const size_t cur = std::max(basePrefillIn, inAdaptPrefill_);
      const size_t step = std::max<size_t>(needIn * 2, std::min<size_t>(span / 2, 2048));
      size_t next = cur + step;
      if (span > 0) {
        const size_t burstNeed = span + std::max<size_t>(basePrefillIn, std::min<size_t>(span / 4, 2048));
        next = std::max(next, burstNeed);
      }
      inAdaptPrefill_ = std::min(next, kMaxAdaptiveIn);
    }
  }

  const int fadeInStart = inFadeIn_;
  const size_t fadeOutLen = (underran && basePrefill > 0 && outProduced > 0) ? std::min<size_t>(outProduced, kDeclickFrames) : 0;

  for (int c = 0; c < kMaxInputChannels; ++c) {
    float* dst = inBuf_[static_cast<size_t>(c)].data();
    if (c >= ch) {
      if (inDirty_[c]) {  // K-142 (0.7.8): cleared once, not in every block
        std::fill(inBuf_[static_cast<size_t>(c)].begin(), inBuf_[static_cast<size_t>(c)].end(), 0.f);
        inDirty_[c] = false;
      }
      continue;
    }
    if (outProduced == 0) {  // nothing arrived for this channel: its buffer holds exact silence
      // (Cleared whole, not just n frames, when it goes quiet: a later, longer block skips it too.)
      if (inDirty_[c]) {
        std::fill(inBuf_[static_cast<size_t>(c)].begin(), inBuf_[static_cast<size_t>(c)].end(), 0.f);
        inDirty_[c] = false;
      }
      if (underran) inHist_[c] = 0.f;
      continue;
    }
    inDirty_[c] = true;
    if (!resample) {
      for (size_t i = 0; i < outProduced; ++i)
        dst[i] = inQueue_[((tail + i) % kInputQueueFrames) * kMaxInputChannels + static_cast<size_t>(c)];
    } else if (outProduced > 0) {
      const size_t maxIdx = avail > 0 ? avail - 1 : 0;
      auto sampleAt = [&](size_t idx) -> float {
        return inQueue_[((tail + std::min(idx, maxIdx)) % kInputQueueFrames) * kMaxInputChannels + static_cast<size_t>(c)];
      };
      for (size_t i = 0; i < outProduced; ++i) {
        const double pos = inSrcPhase_ + static_cast<double>(i) * ratio;
        const auto k = static_cast<size_t>(pos);
        const auto frac = static_cast<float>(pos - static_cast<double>(k));
        const float xm1 = k == 0 ? inHist_[c] : sampleAt(k - 1);
        const float x0 = sampleAt(k);
        const float x1 = sampleAt(k + 1);
        const float x2 = sampleAt(k + 2);
        const float c0 = x0;
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        dst[i] = ((c3 * frac + c2) * frac + c1) * frac + c0;
      }
    }
    for (size_t i = outProduced; i < un; ++i) dst[i] = 0.f;
    // Short declick ramp on recovery after underrun/trim or on partial starved tail.
    if (fadeInStart > 0 && outProduced > 0) {
      const size_t fn = std::min<size_t>(outProduced, static_cast<size_t>(fadeInStart));
      for (size_t i = 0; i < fn; ++i) {
        const float g = static_cast<float>(kDeclickFrames - fadeInStart + static_cast<int>(i) + 1) / static_cast<float>(kDeclickFrames);
        dst[i] *= std::clamp(g, 0.f, 1.f);
      }
    }
    if (fadeOutLen > 0) {
      const size_t start = outProduced - fadeOutLen;
      for (size_t i = 0; i < fadeOutLen; ++i) {
        const float g = static_cast<float>(fadeOutLen - 1 - i) / static_cast<float>(fadeOutLen);
        dst[start + i] *= g;
      }
    }
    if (inConsumed > 0)
      inHist_[c] = inQueue_[((tail + inConsumed - 1) % kInputQueueFrames) * kMaxInputChannels + static_cast<size_t>(c)];
    else if (underran)
      inHist_[c] = 0.f;
    const float pk = peakOf(dst, n);
    storeMax(inPeak_[c], pk);
    if (c == 0) storeMax(inStatusPeakL_, pk);
    if (c == 1) storeMax(inStatusPeakR_, pk);
  }
  if (ch == 1) storeMax(inStatusPeakR_, inStatusPeakL_.load(std::memory_order_relaxed));

  if (fadeInStart > 0 && outProduced > 0)
    inFadeIn_ = std::max(0, fadeInStart - static_cast<int>(outProduced));
  if (resample) {
    if (outProduced == un && !underran) {
      const double nextPos = inSrcPhase_ + static_cast<double>(un) * ratio;
      inSrcPhase_ = nextPos - static_cast<double>(inConsumed);
    } else if (underran) {
      inSrcPhase_ = 0.0;
    }
  }
  inTail_.store(tail + inConsumed, std::memory_order_release);

  if (basePrefill > 0) {
    const size_t effIn = std::max(basePrefillIn, inAdaptPrefill_);
    inEffPrefill_.store(static_cast<int>(std::llround(static_cast<double>(effIn) / ratio)), std::memory_order_relaxed);
    inObservedBurst_.store(static_cast<int>(std::max(inBurstEst_, inMaxGap_)), std::memory_order_relaxed);
  } else {
    inEffPrefill_.store(0, std::memory_order_relaxed);
  }

  // J-218: the input tap (an instrument recording from its own editor).
  const int tf = tapFirst_.load(std::memory_order_acquire);
  if (tf >= 0)
    if (packs::edison::CaptureRing* ring = tap_.load(std::memory_order_acquire)) {
      const float* L = tf < ch ? inBuf_[static_cast<size_t>(tf)].data() : silence_.data();
      const float* R = tapStereo_.load(std::memory_order_relaxed) && tf + 1 < ch ? inBuf_[static_cast<size_t>(tf + 1)].data() : L;
      ring->write(L, R, n, false);
    }
}

bool AudioEngine::hearsInput(uint8_t monitor, bool armed, bool playing, double tick) const {
  switch (static_cast<InputMonitor>(monitor)) {
    case InputMonitor::On: return true;
    case InputMonitor::Off: return false;
    default: break;
  }
  if (!playing) return true;
  if (!armed) return false;
  if (monInputOnly_.load(std::memory_order_relaxed)) return true;
  const double pa = punchA_.load(std::memory_order_relaxed), pb = punchB_.load(std::memory_order_relaxed);
  if (recordOn_.load(std::memory_order_relaxed) && pb > pa && (tick < pa || tick >= pb)) return false;  // tape style
  return true;
}

// K-123: each track's input with its trim and polarity, once per block (before the meters, the
// monitoring and the capture read it).
void AudioEngine::trimInputs(const Program* p, int n) {
  if (!p) return;
  const int ch = inChannels_.load(std::memory_order_relaxed);
  for (const ProgMixer& m : p->mixer) {
    if (!m.inProcessed || !m.rt || m.rt->inL.size() < static_cast<size_t>(n)) continue;
    const float* sl = m.inFirst < ch ? inBuf_[static_cast<size_t>(m.inFirst)].data() : silence_.data();
    const float* sr = m.inStereo && m.inFirst + 1 < ch ? inBuf_[static_cast<size_t>(m.inFirst + 1)].data() : sl;
    float* dl = m.rt->inL.data();
    float* dr = m.rt->inR.data();
    for (int i = 0; i < n; ++i) {
      dl[i] = sl[i] * m.inGain;
      dr[i] = sr[i] * m.inGain;
    }
  }
}

const float* AudioEngine::inputL(const ProgMixer& m) const {
  const int ch = inChannels_.load(std::memory_order_relaxed);
  if (m.inProcessed && m.inFirst >= 0 && m.rt && !m.rt->inL.empty()) return m.rt->inL.data();
  return m.inFirst >= 0 && m.inFirst < ch ? inBuf_[static_cast<size_t>(m.inFirst)].data() : silence_.data();
}

const float* AudioEngine::inputR(const ProgMixer& m) const {
  const int ch = inChannels_.load(std::memory_order_relaxed);
  if (m.inProcessed && m.inFirst >= 0 && m.rt && !m.rt->inR.empty()) return m.rt->inR.data();
  if (m.inStereo && m.inFirst >= 0 && m.inFirst + 1 < ch) return inBuf_[static_cast<size_t>(m.inFirst + 1)].data();
  return inputL(m);
}

void AudioEngine::captureRecording(const Program* p, int n, bool post) {
  // K-142 (0.7.8 close): with no track armed in this Program, a pass ends any take still open (from
  // the Program before) and leaves every track's capture off; after one such pass there is nothing
  // left for one to do.
  if (p == recIdleProg_) return;
  recIdleProg_ = nullptr;  // (so a later Program that happens to get a freed one's address is never taken for it)
  bool anyArmed = false;
  const double pa = punchA_.load(std::memory_order_relaxed), pb = punchB_.load(std::memory_order_relaxed);
  const bool punch = pb > pa;
  for (size_t mi = 0; mi < p->mixer.size(); ++mi) {
    const ProgMixer& m = p->mixer[mi];
    MixerRuntime* rt = m.rt.get();
    if (!rt) continue;
    // J-31: tracks recording their output are captured after the graph.
    anyArmed = anyArmed || m.armed;
    const bool tapsOutput = m.armed && m.recPoint != static_cast<uint8_t>(RecordPoint::Input);
    if (tapsOutput != post && m.armed) continue;
    if (post && !m.armed) continue;
    packs::edison::CaptureRing* ring = rt->rec.get();
    if (!m.armed || !ring) {
      if (rt->recActive && ring) pushRecEvent({RecEvent::End, m.id, ring->written(), 0});
      rt->recActive = false;
      continue;
    }
    const bool preFader = m.recPoint == static_cast<uint8_t>(RecordPoint::PostEffects) && mi < preL_.size();
    const float* L = !post ? inputL(m) : preFader ? preL_[mi].data() : mi < busL_.size() ? busL_[mi].data() : silence_.data();
    const float* R = !post ? inputR(m) : preFader ? preR_[mi].data() : mi < busR_.size() ? busR_[mi].data() : silence_.data();
    int runFrom = rt->recActive ? 0 : -1;
    // Output taps hear the music late by the track's delay compensation, not the input latency.
    const size_t lat = static_cast<size_t>(std::max(0, m.latOut()));
    const size_t base = tickHistPos_ - static_cast<size_t>(n);
    // K-123 (0.7.7): the capture-while-armed ring (inputs only) and the punch marks of the boundaries.
    ArmedRing* arm = !post ? m.armRing.get() : nullptr;
    const size_t armBase = arm ? arm->written() : 0;
    auto rawAt = [&](int i) { return i >= 0 ? rawTick_[static_cast<size_t>(i)] : lastRaw_; };
    auto onwards = [&](int i) {  // the transport played on into frame i (no start, stop or jump)
      const double a = rawAt(i - 1), b = rawAt(i);
      return !post && a >= 0 && b >= 0 && b >= a - 1e-6 && b <= a + 4.0;
    };
    for (int i = 0; i < n; ++i) {
      const size_t hi = (base + static_cast<size_t>(i) - lat) & (kTickHistory - 1);
      const double t = !post ? recTick_[static_cast<size_t>(i)] : (recHist_[hi] ? tickHist_[hi] : -1.0);
      const bool in = t >= 0 && (!punch || (t >= pa && t < pb));
      // A jump of the position (loop wrap, seek) starts a new take.
      const bool jump = in && rt->recActive && (t < rt->recLastTick - 1e-6 || t > rt->recLastTick + 4.0);
      if (rt->recActive && (!in || jump)) {
        if (runFrom >= 0 && i > runFrom) ring->write(L + runFrom, R + runFrom, i - runFrom, true);
        runFrom = -1;
        RecEvent e{RecEvent::End, m.id, ring->written(), 0};
        e.armPos = armBase + static_cast<size_t>(i);
        e.clock = absClock_ + i - (post ? static_cast<int64_t>(lat) : 0);
        e.punch = (!jump && onwards(i)) || (punch && rt->recLastTick + 1.0 >= pb);
        pushRecEvent(e);
        rt->recActive = false;
      }
      if (in && !rt->recActive) {
        RecEvent e{RecEvent::Start, m.id, ring->written(), t};
        e.armPos = armBase + static_cast<size_t>(i);
        e.clock = absClock_ + i - (post ? static_cast<int64_t>(lat) : 0);
        e.punch = (!jump && onwards(i)) || (punch && t <= pa + 1.0);
        pushRecEvent(e);
        rt->recActive = true;
        runFrom = i;
      }
      if (in) rt->recLastTick = t;
    }
    if (runFrom >= 0 && n > runFrom) ring->write(L + runFrom, R + runFrom, n - runFrom, true);
    if (arm && (tPlaying_ || rawAt(n - 1) >= 0 || rawAt(0) >= 0)) arm->write(L, R, rawTick_.data(), n);
  }
  if (!post && !anyArmed) recIdleProg_ = p;  // (the pass before the graph is the one that closes them)
}

// ---- K-123 (0.7.7): start on the first sound, the loopback latency check ----

void AudioEngine::armStartOnInput(float level) {
  if (level > 0) startSerial_.store(playSerial_.fetch_add(1, std::memory_order_relaxed) + 1, std::memory_order_relaxed);
  startLevel_.store(std::max(0.0f, level), std::memory_order_release);
}

void AudioEngine::startOnInput(const Program* p, int n) {
  const float level = startLevel_.load(std::memory_order_acquire);
  if (level <= 0 || tPlaying_) return;
  bool loud = false;
  for (const ProgMixer& m : p->mixer) {
    if (!m.armed || m.inFirst < 0 || m.recPoint != static_cast<uint8_t>(RecordPoint::Input)) continue;
    loud = loud || peakOf(inputL(m), n) >= level || peakOf(inputR(m), n) >= level;
  }
  if (!loud) return;
  // As a Play request (without the count-in), from this block on, and recording from its first frame.
  heardRun_ = startSerial_.load(std::memory_order_relaxed);
  startTick_ = tickAt(p, anchorTick_, static_cast<double>(clock_));
  {
    double pa = 0, pb = 0;
    const double pre = preRoll_.load(std::memory_order_relaxed);
    if (pre > 0 && rollPunch(pa, pb)) startTick_ = std::max(0.0, pa - pre);
  }
  anchorTick_ = startTick_;
  clock_ = 0;
  tPlaying_ = true;
  countInLeft_ = 0;
  countingIn_.store(false);
  recordOn_.store(true);
  playing_.store(true);
  startLevel_.store(0.0f, std::memory_order_relaxed);
  inputStarts_.fetch_add(1, std::memory_order_relaxed);
}

bool AudioEngine::startLatencyProbe(int channel, const std::vector<float>& burst, size_t listen) {
  const int st = probeState_.load(std::memory_order_acquire);
  if (st == 1 || st == 2 || burst.empty() || listen < burst.size()) return false;
  probeBurst_ = burst;  // (the audio thread does not look at these until the request below)
  probeCap_.assign(listen, 0.f);
  probeCh_ = std::clamp(channel, 0, kMaxInputChannels - 1);
  probeState_.store(1, std::memory_order_release);
  return true;
}

void AudioEngine::cancelLatencyProbe() {
  int st = 1;
  if (!probeState_.compare_exchange_strong(st, 0)) {
    st = 3;
    probeState_.compare_exchange_strong(st, 0);
  }
  // A running check (2) ends on its own; its result is simply not read.
}

void AudioEngine::latencyProbe(float* L, float* R, int n) {
  int st = probeState_.load(std::memory_order_acquire);
  if (st == 1) {
    probeStart_ = absClock_;
    probeState_.store(2, std::memory_order_relaxed);
    st = 2;
  }
  if (st != 2) return;
  const float* in = probeCh_ < inChannels_.load(std::memory_order_relaxed) ? inBuf_[static_cast<size_t>(probeCh_)].data() : silence_.data();
  const size_t cap = probeCap_.size(), len = probeBurst_.size();
  for (int i = 0; i < n; ++i) {
    const auto k = static_cast<size_t>(absClock_ + i - probeStart_);
    const float v = k < len ? probeBurst_[k] : 0.0f;
    L[i] = v;  // only the burst plays while the check runs (no feedback through monitored inputs)
    R[i] = v;
    if (k < cap) probeCap_[k] = in[i];
  }
  if (static_cast<size_t>(absClock_ + n - probeStart_) >= cap) probeState_.store(3, std::memory_order_release);
}

void AudioEngine::playWithCountIn(double ticks) {
  Cmd c{Cmd::Play};
  c.tick2 = std::max(0.0, ticks);
  c.pitch = static_cast<int>(playSerial_.fetch_add(1, std::memory_order_relaxed) + 1);  // K-226
  send(c);
  playing_ = true;
  if (ticks > 0) countingIn_ = true;
}

AudioEngine::~AudioEngine() { leaveDeepSleep(); }

void AudioEngine::setSampleRate(double sr) {
  sr_ = sr;
  for (PvVoice& v : pvVoice_) v.voice.prepare(2, sr_, 4.0, 4.0, true, stretch::Engine::Stretch, 0, 0, true);
}

void AudioEngine::setProgram(std::shared_ptr<const Program> p) {
  std::shared_ptr<const Program> old = std::move(current_);
  current_ = std::move(p);
  live_.store(current_.get());
  // Counted after the new one is published: a block that took the old one has started by now, however
  // long this thread was held up before the store, and the next block to start takes the new one.
  if (old) retired_.push_back({std::move(old), blocks_.load() + 2});
  collectGarbage();
}

bool AudioEngine::patchProgram(const Program* prog, const std::vector<ProgramBuilder::ParamWrite>& writes) {
  if (!prog || prog != current_.get() || writes.empty()) return false;
  const size_t head = patchHead_.load(std::memory_order_relaxed);
  if (head - patchTail_.load(std::memory_order_acquire) + writes.size() > kPatchRing) return false;
  for (size_t i = 0; i < writes.size(); ++i) {
    PatchOp& op = patchRing_[(head + i) % kPatchRing];
    op.serial = prog->serial;
    op.at = writes[i].at;
    op.value = writes[i].value;
    op.wake = writes[i].wakeChannel;
    op.last = i + 1 == writes.size();
  }
  patchHead_.store(head + writes.size(), std::memory_order_release);
  return true;
}

// K-471 P2 (audio thread, start of a block): the parameter writes queued for the Program this block plays.
// Writes for an older Program are dropped (a newer one was built from a song that has them); writes for a
// newer one wait for the block that takes it. A patched Program counts as a new one for what the engine
// keeps per Program about resting (the values the rest was judged with have changed).
void AudioEngine::applyPatches(const Program* p) {
  size_t tail = patchTail_.load(std::memory_order_relaxed);
  const size_t head = patchHead_.load(std::memory_order_acquire);
  if (tail == head || !p) return;
  bool any = false;
  for (; tail != head; ++tail) {
    const PatchOp& op = patchRing_[tail % kPatchRing];
    if (op.serial > p->serial) break;
    if (op.serial != p->serial) continue;
    *op.at = op.value;
    if (op.wake >= 0 && static_cast<size_t>(op.wake) < p->channels.size()) p->channels[static_cast<size_t>(op.wake)].liveMoved = true;
    if (op.last) patchesApplied_.fetch_add(1, std::memory_order_relaxed);
    any = true;
  }
  patchTail_.store(tail, std::memory_order_release);
  if (!any) return;
  ++linkChanges_;
  restProg_ = nullptr;
  linkSkipProg_ = nullptr;
  if (deepSleepProg_) leaveDeepSleep();
}

void AudioEngine::jumpTo(Tick tick, Tick grid) {
  Cmd c{Cmd::Jump};
  c.tick = static_cast<double>(std::max<Tick>(0, tick));
  c.tick2 = static_cast<double>(std::max<Tick>(0, grid));
  const bool lands = !playing_.load() || grid <= 0;
  if (lands)
    sendPosition(c);  // K-529
  else
    send(c);
  seekTick_.store(c.tick, std::memory_order_relaxed);  // J-49: a jump sets the song position marker
  if (!lands) jumpPendingUi_.store(true);
}

int AudioEngine::snapToScaleMask(int pitch, int root, uint16_t mask) {
  if ((mask & 0xFFF) == 0) return pitch;
  auto in = [&](int p) { return p >= 0 && p <= 127 && (mask >> (((p - root) % 12 + 12) % 12) & 1u); };
  for (int d = 0; d <= 6; ++d) {
    if (in(pitch - d)) return pitch - d;
    if (in(pitch + d)) return pitch + d;
  }
  return pitch;
}

int AudioEngine::snapInput(const Program* p, int mch, int raw, bool on, bool shared, bool& keep) {
  raw &= 0x7F;
  mch &= 0x0F;
  keep = false;
  if (!on) {
    const int was = inSnap_[mch][raw];
    inSnap_[mch][raw] = -1;
    const int sounded = was >= 0 ? was : snapInput(p, mch, raw, true, false, keep);
    if (was < 0) inSnap_[mch][raw] = -1;  // (the lookup above recorded it: a key never seen going down)
    if (shared) {
      if (heldKeys_[sounded] > 1) {
        --heldKeys_[sounded];
        keep = true;  // another key still holds this pitch
      } else {
        heldKeys_[sounded] = 0;
      }
    }
    return sounded;
  }
  const bool again = inSnap_[mch][raw] >= 0;  // a second note-on of a held key (no off between)
  int pitch = raw;
  bool chorded = false;
  if (midiChordSnap_.load(std::memory_order_relaxed) && p && !p->harmony.empty() && tMode_ == PlayMode::Song) {
    const HarmonySpan* sp = harmonySpanAt(p->harmony.data(), static_cast<int>(p->harmony.size()), curTick_);
    if (sp && sp->hasChord()) pitch = snapToPcMask(raw, sp->pcMask), chorded = true;
  }
  if (!chorded) {
    const uint32_t sn = midiSnap_.load(std::memory_order_relaxed);
    if (sn & 0xFFF) pitch = snapToScaleMask(raw, static_cast<int>(sn >> 12), static_cast<uint16_t>(sn & 0xFFF));
  }
  if (again && inSnap_[mch][raw] != pitch && shared && heldKeys_[inSnap_[mch][raw]] > 0) --heldKeys_[inSnap_[mch][raw]];
  if (shared && (!again || inSnap_[mch][raw] != pitch))
    heldKeys_[pitch] = midiNoteCh_[pitch] == kNoId ? 1 : static_cast<uint8_t>(std::min(255, heldKeys_[pitch] + 1));
  inSnap_[mch][raw] = static_cast<int8_t>(pitch);
  return pitch;
}

void AudioEngine::setLogger(std::shared_ptr<AudioLogger> logger) {
  if (loggerOwner_) retiredLoggers_.push_back({loggerOwner_, blocks_.load() + 2});
  loggerOwner_ = std::move(logger);
  logger_.store(loggerOwner_.get());
  collectGarbage();
}

void AudioEngine::logAudio(const Program* p, const float* mL, const float* mR, int n) {
  AudioLogger* lg = logger_.load(std::memory_order_acquire);
  if (!lg || n <= 0) return;
  if (lg->source() == AudioLogger::Source::Master) {
    lg->write(mL, mR, n);
    return;
  }
  // The inputs of the armed tracks, summed.
  const int k = std::min(n, kEngineMaxBlock);
  std::fill(logL_, logL_ + k, 0.0f);
  std::fill(logR_, logR_ + k, 0.0f);
  for (const ProgMixer& m : p->mixer) {
    if (!m.armed || m.inFirst < 0) continue;
    const float* iL = inputL(m);
    const float* iR = inputR(m);
    for (int i = 0; i < k; ++i) {
      logL_[i] += iL[i];
      logR_[i] += iR[i];
    }
  }
  lg->write(logL_, logR_, k);
}

uint64_t AudioEngine::setLiveTapPass(const tap::Pass* p, std::shared_ptr<const void> keep) {
  liveTap_.store(p, std::memory_order_release);
  const uint64_t done = blocks_.load() + 2;  // the audio thread has finished a block that took the new one up
  if (liveTapKeep_) retiredTaps_.push_back({std::move(liveTapKeep_), done});
  liveTapKeep_ = std::move(keep);
  return done;
}

void AudioEngine::collectGarbage() {
  uint64_t b = blocks_.load();
  retiredTaps_.erase(std::remove_if(retiredTaps_.begin(), retiredTaps_.end(), [&](const auto& r) { return b >= r.second; }), retiredTaps_.end());
  // The Program of a block in progress stays whatever the count says: a block can take long (a plugin
  // that stops answering, a machine under load) while edits keep arriving. See processDirect.
  const Program* running = running_.load();
  const Program* deepSleep = deepSleepProgUi_.load(std::memory_order_acquire);  // K-142e: pinned while attached to sleepLedger_
  // K-288: an instrument holds pointers into the aux of the Program it last ran in (an instrument at
  // rest is not run, yet the engine still asks it things: supportsGlide, active, ...). That Program
  // stays until the instrument runs in a newer one. Read after `running`: a block that ran an
  // instrument wrote it before it ended.
  pinned_.clear();
  if (current_)
    for (const auto& ch : current_->channels)
      if (ch.rt)
        if (const Program* q = ch.rt->configuredIn.load(); q && q != current_.get() && std::find(pinned_.begin(), pinned_.end(), q) == pinned_.end())
          pinned_.push_back(q);  // (UI thread: may allocate)
  // K-674: a note waiting for its instrument to load points into the Program it came from. Why no Program slips through:
  // it is freed only when `running` above is not it. A retired Program is never taken up again (processDirect looks at
  // live_ twice), so then its last block is over; that block stored the place before running_.store(nullptr), and having
  // read that store or a later one, this thread reads the place as well (all sequentially consistent; a release store
  // read by an acquire load would do). The place is emptied only when no note uses it, at the end of a block.
  for (const auto& h : heldFrom_)
    if (const Program* q = h.load(); q && std::find(pinned_.begin(), pinned_.end(), q) == pinned_.end()) pinned_.push_back(q);
  const auto keep = [&](const Program* q) { return q == running || q == deepSleep || std::find(pinned_.begin(), pinned_.end(), q) != pinned_.end(); };
  retiredLoggers_.erase(std::remove_if(retiredLoggers_.begin(), retiredLoggers_.end(), [&](const auto& r) { return b >= r.second; }),
                        retiredLoggers_.end());
  retired_.erase(std::remove_if(retired_.begin(), retired_.end(), [&](const auto& r) { return b >= r.second && !keep(r.first.get()); }),
                 retired_.end());
  retiredSamples_.erase(std::remove_if(retiredSamples_.begin(), retiredSamples_.end(),
                                      [&](const auto& r) { return b >= r.second; }),
                       retiredSamples_.end());
  // If the audio thread is not running, its count stands still and nothing is in flight: the newest few are
  // enough. The list never holds on to more, apart from the one a running block may be using and those an
  // instrument at rest still holds (K-288).
  if (retired_.size() > 64) {
    size_t drop = retired_.size() - 64;
    retired_.erase(std::remove_if(retired_.begin(), retired_.end(),
                                  [&](const auto& r) {
                                    if (drop == 0 || keep(r.first.get())) return false;
                                    --drop;
                                    return true;
                                  }),
                   retired_.end());
  }
}

bool AudioEngine::send(const Cmd& c) {
  size_t h = qHead_.load(std::memory_order_relaxed);
  if (h - qTail_.load(std::memory_order_acquire) >= kQueue) return false;  // full: drop (UI retries naturally)
  queue_[h % kQueue] = c;
  qHead_.store(h + 1, std::memory_order_release);
  return true;
}
void AudioEngine::sendPosition(Cmd& c) {
  // K-529: shown from now (position() reads it) until a block that applied it is published: a block already
  // under way, its commands read before this one, publishes the spot it left, which must not show
  c.seq = uiPosSeq_.load(std::memory_order_relaxed) + 1;
  uiPosTick_.store(c.tick, std::memory_order_relaxed);
  if (send(c)) uiPosSeq_.store(c.seq, std::memory_order_release);
}

void AudioEngine::setInterpolation(int quality) {
  interp_ = std::clamp(quality, 0, 7);
  if (interp_ >= 2) sincKernel(samplerSincPoints(interp_));
}
void AudioEngine::play() {
  Cmd c{Cmd::Play};
  c.pitch = static_cast<int>(playSerial_.fetch_add(1, std::memory_order_relaxed) + 1);  // K-226
  send(c);
  playing_ = true;
  activity_.fetch_add(1, std::memory_order_relaxed);
}
double AudioEngine::stopTarget() const {
  if (returnToSeek_.load(std::memory_order_relaxed)) return seekTick_.load(std::memory_order_relaxed);
  return mode_.load() == PlayMode::Song && uiLoopB_ > uiLoopA_ ? uiLoopA_ : 0.0;
}
void AudioEngine::stop() {
  Cmd c{Cmd::Stop};
  c.tick = stopTarget();
  sendPosition(c);  // K-529: shown at once (was posTick_, which a block under way overwrote)
  playing_ = false;
}
void AudioEngine::stopToStart() {
  seekTick_.store(0, std::memory_order_relaxed);
  Cmd c{Cmd::Stop};
  sendPosition(c);  // K-529
  playing_ = false;
}
void AudioEngine::pause() { send({Cmd::Pause}); playing_ = false; }
void AudioEngine::togglePlay() {
  if (playing_.load()) stop(); else play();
}
void AudioEngine::setMode(PlayMode m) {
  Cmd c{Cmd::Mode};
  c.value = m == PlayMode::Song ? 1.f : m == PlayMode::Live ? 2.f : 0.f;
  send(c);
  if (mode_.load() != m) seekTick_.store(0, std::memory_order_relaxed);  // the new mode starts over at 0
  mode_ = m;
}
void AudioEngine::setPattern(ObjectId pattern) {
  Cmd c{Cmd::Pattern};
  c.id = pattern;
  send(c);
  pattern_ = pattern;
}
void AudioEngine::setPosition(Tick tick, bool seek) {
  Cmd c{Cmd::Position};
  c.tick = static_cast<double>(std::max<Tick>(0, tick));
  sendPosition(c);  // K-529
  if (seek) seekTick_.store(c.tick, std::memory_order_relaxed);
}
void AudioEngine::setLoopRange(Tick start, Tick end) {
  Cmd c{Cmd::LoopRange};
  c.tick = static_cast<double>(std::max<Tick>(0, start));
  c.tick2 = static_cast<double>(std::max<Tick>(0, end));
  send(c);
  uiLoopA_ = c.tick;
  uiLoopB_ = c.tick2;
}
void AudioEngine::setLooping(bool loop) {
  Cmd c{Cmd::Loop};
  c.value = loop ? 1.f : 0.f;
  send(c);
}
void AudioEngine::noteOn(ObjectId channel, int pitch, float velocity) {
  Cmd c{Cmd::NoteOn};
  c.id = channel;
  c.pitch = pitch;
  c.value = velocity;
  send(c);
  activity_.fetch_add(1, std::memory_order_relaxed);
  lastLiveChannel_.store(channel, std::memory_order_relaxed);
  liveNotes_.fetch_add(1, std::memory_order_relaxed);
}
void AudioEngine::ownNoteOn(ObjectId channel, int pitch, float velocity, OwnPlay source) {
  lastLiveChannel_.store(channel, std::memory_order_relaxed);
  liveNotes_.fetch_add(1, std::memory_order_relaxed);
  Cmd c{Cmd::NoteOn};
  c.id = channel;
  c.pitch = pitch;
  c.value = velocity;
  c.tick2 = static_cast<double>(source);  // J-112: an editor's own Play holds it
  send(c);
  activity_.fetch_add(1, std::memory_order_relaxed);
}
AudioEngine::OwnPlayback AudioEngine::pluginPlayback() const {
  OwnPlayback o;
  // A stop on its way: nothing (the next Play plays; the audio thread
  // republishes after it ran the stop).
  if (ownStopDone_.load(std::memory_order_acquire) != ownStopReq_.load(std::memory_order_acquire)) return o;
  const uint64_t v = ownPlay_.load(std::memory_order_acquire);
  if (v != 0) {
    o.kind = static_cast<OwnPlay>((v >> 40) & 0xFF);
    o.slot = static_cast<int>((v >> 32) & 0xFF);
    o.id = static_cast<ObjectId>(v & 0xFFFFFFFFu);
  } else if (previewOwn_.load(std::memory_order_relaxed) && previewing_.load()) {
    o.kind = OwnPlay::EditorPreview;
  }
  return o;
}
void AudioEngine::stopPluginPlayback() {
  if (previewOwn_.load(std::memory_order_relaxed) && previewOwner_) preview(nullptr);
  Cmd c{Cmd::StopOwn};
  c.pitch = static_cast<int>(ownStopReq_.fetch_add(1, std::memory_order_acq_rel) + 1);
  send(c);
  stopEpoch_.fetch_add(1, std::memory_order_acq_rel);  // J-110: the editors' Play buttons show stopped
}
void AudioEngine::noteOff(ObjectId channel, int pitch) {
  Cmd c{Cmd::NoteOff};
  c.id = channel;
  c.pitch = pitch;
  send(c);
  liveNoteOffs_.fetch_add(1, std::memory_order_relaxed);  // GitHub #88: the checks count them
}
void AudioEngine::panic(bool declick) {
  panicUi_.store(true, std::memory_order_relaxed);  // (before the command: the audio thread clears it)
  stopEpoch_.fetch_add(1, std::memory_order_acq_rel);
  Cmd c{Cmd::Panic};
  c.value = declick ? 1.f : 0.f;
  send(c);
  askPreview();  // K-612: nor what is still loading
  if (previewOwner_) preview(nullptr);
}
void AudioEngine::releaseAllNotes() {
  send({Cmd::ReleaseAll});
  stopEpoch_.fetch_add(1, std::memory_order_acq_rel);
}
void AudioEngine::releaseLiveNotes() {
  send({Cmd::ReleaseLive});
  stopEpoch_.fetch_add(1, std::memory_order_acq_rel);
}
bool AudioEngine::stopPressed() {
  const uint32_t act = activity_.load(std::memory_order_relaxed);
  if (!playing_.load() && stopArmed_ && act == stopActivity_) {
    panic();  // the second Stop: silence, whatever is still ringing
    return true;
  }
  stop();
  releaseAllNotes();
  askPreview();  // K-612: nor what is still loading
  if (previewOwner_) preview(nullptr);  // (it fades out in 5 ms: no click)
  stopArmed_ = true;
  stopActivity_ = activity_.load(std::memory_order_relaxed);
  return false;
}

void AudioEngine::launchClip(ObjectId clip, bool legato) {
  Cmd c{Cmd::Launch};
  c.id = clip;
  c.value = legato ? 1.0f : 0.0f;
  send(c);
  playing_ = true;
  activity_.fetch_add(1, std::memory_order_relaxed);
}
void AudioEngine::releaseClip(ObjectId clip) {
  Cmd c{Cmd::Release};
  c.id = clip;
  send(c);
}
void AudioEngine::stopLiveTrack(int track) {
  Cmd c{Cmd::LiveStop};
  c.pitch = track;
  send(c);
}
void AudioEngine::stopAllLive() { send({Cmd::LiveStopAll}); }
void AudioEngine::launchScene(int scene) {
  Cmd c{Cmd::LaunchScene};
  c.pitch = scene;
  send(c);
  playing_ = true;
  activity_.fetch_add(1, std::memory_order_relaxed);
}
void AudioEngine::backToArrangement(int track) {
  Cmd c{Cmd::BackToArrangement};
  c.pitch = track;
  send(c);
}
ObjectId AudioEngine::liveActive(int track) const {
  return track >= 0 && track < kMaxPlaylistTracks ? liveActiveUi_[track].load(std::memory_order_relaxed) : kNoId;
}
ObjectId AudioEngine::liveQueued(int track) const {
  return track >= 0 && track < kMaxPlaylistTracks ? liveQueuedUi_[track].load(std::memory_order_relaxed) : kNoId;
}
Tick AudioEngine::liveOrigin(int track) const {
  return track >= 0 && track < kMaxPlaylistTracks ? liveOriginUi_[track].load(std::memory_order_relaxed) : 0;
}

void AudioEngine::midiEvent(uint8_t status, uint8_t d1, uint8_t d2) {
  if (status == kEndChoke || status == kEndLetGo) return;  // (undefined in MIDI: endMidiNotes only)
  size_t h = mHead_.load(std::memory_order_relaxed);
  if (h - mTail_.load(std::memory_order_acquire) >= kMidiQueue) return;  // full: drop
  mqueue_[h % kMidiQueue] = {status, d1, d2};
  mHead_.store(h + 1, std::memory_order_release);
  if ((status & 0xF0) == 0x90 && d2 > 0) activity_.fetch_add(1, std::memory_order_relaxed);
}

void AudioEngine::endMidiNotes(int channel, int key, bool choke) {
  size_t h = mHead_.load(std::memory_order_relaxed);
  if (h - mTail_.load(std::memory_order_acquire) >= kMidiQueue) return;  // full: drop
  mqueue_[h % kMidiQueue] = {choke ? kEndChoke : kEndLetGo, static_cast<uint8_t>(key < 0 ? 0xFF : key & 0x7F), static_cast<uint8_t>(channel < 0 ? 0xFF : channel & 0x0F)};
  mHead_.store(h + 1, std::memory_order_release);
}

void AudioEngine::midi2Event(const midi2::UmpPacket& pkt) {
  size_t h = m2Head_.load(std::memory_order_relaxed);
  if (h - m2Tail_.load(std::memory_order_acquire) >= kMidiQueue) return;  // full: drop
  m2queue_[h % kMidiQueue] = pkt;
  m2Head_.store(h + 1, std::memory_order_release);
  const auto mt = pkt.messageType();
  if ((mt == midi2::MessageType::Midi2Channel && pkt.opcode() == static_cast<uint8_t>(midi2::Midi2Opcode::NoteOn)) ||
      (mt == midi2::MessageType::Midi1Channel && pkt.opcode() == 0x9u && (pkt.words[0] & 0x7Fu) > 0)) {
    activity_.fetch_add(1, std::memory_order_relaxed);
  }
}

void AudioEngine::drainMidi(const Program* p) {
  size_t t = mTail_.load(std::memory_order_relaxed), h = mHead_.load(std::memory_order_acquire);
  constexpr uint32_t kMidiBit = 0x40000000u;
  constexpr uint32_t kMidiGenMask = 0x1FFFFFu;  // (21 bits above the key: other id bits stay clear)
  auto midiId = [&](int pitch) { return kMidiBit | (midiNoteGen_[pitch] & kMidiGenMask) << 7 | static_cast<uint32_t>(pitch); };
  auto chan = [&](ObjectId ch) -> const ProgChannel* {
    if (!p) return nullptr;
    int ci = p->channelIndex(ch);
    if (ci < 0) return nullptr;
    const ProgChannel& c = p->channels[static_cast<size_t>(ci)];
    return c.rt && (c.rt->gen || !c.layer.empty()) ? &c : nullptr;
  };
  auto release = [&](int pitch) {
    if (const ProgChannel* c = chan(midiNoteCh_[pitch])) liveOff(p, *c, midiId(pitch));
    midiNoteCh_[pitch] = kNoId;
    sustained_[pitch] = false;
    sostenutoHeld_[pitch] = false;
    sostenutoOff_[pitch] = false;
  };
  // Channel a MIDI channel's notes and controllers go to.
  auto routed = [&](int midiCh) {
    ObjectId r = midiRoute_[midiCh & 15].load(std::memory_order_relaxed);
    return r != kNoId ? r : midiTarget_.load();
  };
  // Built-in instruments follow pitch bend by gliding their MIDI notes
  // (hosted plugins read the raw message instead).
  auto bendable = [&](const ProgChannel* c) {
    // K-144: instruments that apply the wheel themselves (their own bend range) read the raw
    // message only, so the bend is not applied twice.
    if (!c || !c->rt->gen || !c->rt->gen->supportsGlide() || c->rt->gen->handlesPitchBend() || isHostedType(c->plugin.type)) return false;
    for (const auto& nf : c->noteFx)
      if (nf.rt) return false;
    return true;
  };
  // K-144 / K-99: Full MPE decoder (Lower/Upper/Both zones, MCM RPN 0x0006, RPN 0x0000).
  // Strictly allocation-free on the audio thread.
  if (mpeConfigDirty_.exchange(false, std::memory_order_acquire)) {
    MpeZoneConfig cfg;
    cfg.enabled = mpeInput_.load(std::memory_order_relaxed);
    cfg.mode = static_cast<MpeZoneMode>(mpeZoneMode_.load(std::memory_order_relaxed));
    cfg.lowerMembers = mpeLowerMembers_.load(std::memory_order_relaxed);
    cfg.upperMembers = mpeUpperMembers_.load(std::memory_order_relaxed);
    cfg.lowerBendRange = mpeBendRange_.load(std::memory_order_relaxed);
    cfg.upperBendRange = mpeUpperBendRange_.load(std::memory_order_relaxed);
    cfg.masterBendRange = mpeMasterBendRange_.load(std::memory_order_relaxed);
    cfg.rawPassthrough = mpeRawPassthrough_.load(std::memory_order_relaxed);
    mpeDecoder_.setConfig(cfg);
  }
  auto expressive = [&](const ProgChannel* c, bool rawPass) {
    if (!c || !c->rt->gen || !c->layer.empty()) return false;
    if (isHostedType(c->plugin.type) && rawPass) return false;
    for (const auto& nf : c->noteFx)
      if (nf.rt) return false;
    return true;
  };
  auto releaseMpe = [&](int mch) {
    if (mch < 0 || mch >= 16) return;
    if (mpeNoteCh_[mch] != kNoId && mpeNoteId_[mch] != 0) {
      if (const ProgChannel* c = chan(mpeNoteCh_[mch])) liveOff(p, *c, mpeNoteId_[mch]);
    }
    mpeNoteCh_[mch] = kNoId;
    mpeNoteId_[mch] = 0;
    mpeNoteKey_[mch] = -1;
    mpeSustained_[mch] = false;
    mpeSostenutoHeld_[mch] = false;
    mpeSostenutoOff_[mch] = false;
  };
  constexpr uint32_t kMpeNoteBit = 0x20000000u;
  // K-567 b (endMidiNotes): a key's notes or all of them, of one MIDI channel or all.
  auto endMidi = [&](const MidiMsg& m) {
    const bool choke = m.s == kEndChoke, all = m.a > 127;
    auto onChannel = [&](int mch) { return m.b > 15 || m.b == mch; };
    bool hit[128] = {};
    if (all) {
      for (int n = 0; n < 128; ++n) hit[n] = onChannel(midiNoteSrc_[n]);
    } else {
      for (int mch = 0; mch < 16; ++mch) {
        if (!onChannel(mch)) continue;
        bool keep = false;
        const int n = snapInput(p, mch, m.a, false, true, keep);  // the pitch its note-on sounded
        hit[n] = hit[n] || onChannel(midiNoteSrc_[n]);
      }
    }
    for (int mch = 0; mch < 16; ++mch)
      if (const ProgChannel* rc = onChannel(mch) ? chan(routed(mch)) : nullptr; rc && rc->rt->gen && rc->rt->gen->rawMidi()) {  // J-150
        for (int n = 0; n < 128; ++n)
          if (all ? inSnap_[mch][n] >= 0 : n == m.a) rc->rt->gen->midi(static_cast<uint8_t>(0x80 | mch), static_cast<uint8_t>(n), 0, 0);
      }
    for (int mch = 0; all && mch < 16; ++mch)
      if (onChannel(mch)) std::fill(std::begin(inSnap_[mch]), std::end(inSnap_[mch]), static_cast<int8_t>(-1));
    uint16_t mpe = 0;
    for (int mch = 0; mch < 16; ++mch)
      if (mpeNoteCh_[mch] != kNoId && onChannel(mch) && (all || mpeNoteKey_[mch] == m.a)) mpe = static_cast<uint16_t>(mpe | 1u << mch);
    for (int n = 0; n < 128; ++n) {
      if (!hit[n]) continue;
      heldKeys_[n] = 0;
      if (midiNoteCh_[n] == kNoId) continue;
      if (choke) release(n);  // (its sound is ended below, with the notes let go before)
      else if (sostenutoHeld_[n]) sostenutoOff_[n] = true;
      else if (sustain_) sustained_[n] = true;
      else release(n);
    }
    uint32_t mpeId[16] = {};
    for (int mch = 0; mch < 16; ++mch) {
      if (!(mpe >> mch & 1u)) continue;
      mpeId[mch] = mpeNoteId_[mch];
      if (choke) releaseMpe(mch);
      else if (mpeSostenutoHeld_[mch]) mpeSostenutoOff_[mch] = true;
      else if (sustain_) mpeSustained_[mch] = true;
      else releaseMpe(mch);
    }
    if (!choke || !p) return;
    auto choked = [&](uint32_t id) {
      if ((id & 0xE0000000u) == kMidiBit) return hit[id & 0x7Fu];
      if ((id & 0xE0000000u) != kMpeNoteBit) return false;
      const int mch = static_cast<int>(id >> 16 & 15u);
      return all ? onChannel(mch) : mpeId[mch] == id;
    };
    for (const ProgChannel& c : p->channels) {
      ChannelRuntime* rt = c.rt.get();
      if (!rt || !rt->gen) continue;
      int mine = 0;
      for (int i = 0; i < rt->goneCount; ++i) mine += choked(rt->gone[i]) ? 1 : 0;
      bool target = mine > 0;
      for (int mch = 0; all && !target && mch < 16; ++mch) target = onChannel(mch) && routed(mch) == c.id;
      if (!target) continue;
      bool chain = false;
      for (const auto& nf : c.noteFx) chain = chain || nf.rt;
      const bool alone = rt->pendingCount == 0 && rt->liveCount == 0 && mine == rt->goneCount;
      if (alone && (all || (mine > 0 && !chain))) {
        for (const auto& nf : c.noteFx)
          if (nf.rt) nf.rt->fx->reset();  // (its echoes and held notes)
        if (rt->gen->chokesWhole()) {
          rt->gen->chokeAll(0);
          rt->goneCount = 0;
          continue;
        }
        if (rt->gen->cutAllMatters(rt->resting)) rt->gen->cutAll(0);
      }
      int k = 0;
      for (int i = 0; i < rt->goneCount; ++i) {
        if (choked(rt->gone[i])) rt->gen->chokeNote(rt->gone[i], 0);
        else rt->gone[k++] = rt->gone[i];
      }
      rt->goneCount = k;
    }
    for (int n = 0; n < 128; ++n)
      if (hit[n]) ++midiNoteGen_[n];
  };
  while (t != h) {
    MidiMsg m = mqueue_[t % kMidiQueue];
    ++t;
    if (m.s == kEndChoke || m.s == kEndLetGo) {
      endMidi(m);
      continue;
    }
    int kind = m.s & 0xF0;
    int mch = m.s & 0x0F;
    int pitch = m.a & 0x7F;
    // K-99: with MPE on, a controller can set the zones itself (MCM, RPN 6) and the member
    // channels' bend range (RPN 0). Off, these controllers are ordinary messages.
    const bool mpeOn = mpeInput_.load(std::memory_order_relaxed);
    if (mpeOn && kind == 0xB0 && (m.a == 101 || m.a == 100 || m.a == 6 || m.a == 38)) {
      MpeEvent rpnEvs[2];
      const int rn = mpeDecoder_.processMessage(m.s, m.a, m.b, rpnEvs, 2);
      if (rn > 0 && rpnEvs[0].type == MpeEvent::Type::ZoneChanged) {
        for (int chIdx = 0; chIdx < 16; ++chIdx)
          if (!mpeDecoder_.config().isMember(chIdx) && mpeNoteCh_[chIdx] != kNoId) releaseMpe(chIdx);
        if (const ProgChannel* c = chan(routed(mch)); c && c->rt->gen && isHostedType(c->plugin.type))
          c->rt->gen->midi(m.s, m.a, m.b, 0);
        continue;
      }
    }
    const MpeZoneConfig& mpeCfg = mpeDecoder_.config();
    const bool member = mpeOn && mpeCfg.enabled && mpeCfg.isMember(mch);
    const bool rawPass = mpeCfg.rawPassthrough;
    // A member channel's notes, bend, pressure and CC 74 belong to its one note; its other
    // messages (mod wheel, pedals, program change) take the ordinary path below.
    const bool memberNote = kind == 0x90 || kind == 0x80;
    const bool memberExpr = kind == 0xE0 || kind == 0xD0 || (kind == 0xB0 && m.a == 74);
    if (member && (memberNote || memberExpr)) {
      bool keep = false;  // (member notes are one per channel: no shared pitch)
      if (memberNote) pitch = snapInput(p, mch, pitch, kind == 0x90 && m.b > 0, false, keep);  // J-31 scale / K-477 H2 chord snap
      if (kind == 0x90 && m.b > 0) hits_.add(routed(mch), 0, pitch, -1, NoteHitBus::Input);
      const ProgChannel* rc = chan(routed(mch));
      if (memberNote && rc && rc->rt->gen && rc->rt->gen->rawMidi()) {  // J-150
        rc->rt->gen->midi(m.s, static_cast<uint8_t>(pitch), m.b, 0);
        continue;
      }
      // Hosted plugins read MPE themselves: the member channel's bend, pressure and CC 74 reach
      // them raw (their notes arrive on the member channel below). With raw passthrough off they
      // get the note's pressure and timbre as note expressions instead.
      if (memberExpr && rc && rc->rt->gen && isHostedType(rc->plugin.type) && rawPass) rc->rt->gen->midi(m.s, m.a, m.b, 0);
      MpeEvent evs[6];
      const uint8_t d1 = memberNote ? static_cast<uint8_t>(pitch) : m.a;
      const int en = mpeDecoder_.processMessage(m.s, d1, m.b, evs, 6);
      for (int ei = 0; ei < en; ++ei) {
        const MpeEvent& ev = evs[ei];
        switch (ev.type) {
          case MpeEvent::Type::NoteOff: {
            if (mpeNoteCh_[mch] == kNoId) break;
            if (mpeSostenutoHeld_[mch])
              mpeSostenutoOff_[mch] = true;
            else if (sustain_)
              mpeSustained_[mch] = true;
            else
              releaseMpe(mch);
            break;
          }
          case MpeEvent::Type::NoteOn: {
            if (mpeNoteCh_[mch] != kNoId) releaseMpe(mch);
            ObjectId ch = routed(mch);
            lastLiveChannel_.store(ch, std::memory_order_relaxed);
            liveNotes_.fetch_add(1, std::memory_order_relaxed);
            if (const ProgChannel* c = chan(ch)) {
              float vel = ev.value;
              if (soft_ && softOn_.load(std::memory_order_relaxed)) vel *= softFactor_.load(std::memory_order_relaxed);
              const uint32_t nid = kMpeNoteBit | (static_cast<uint32_t>(mch & 15) << 16) | (ev.noteId & 0xFFFFu);
              liveOn(p, *c, nid, static_cast<float>(ev.key), vel, mch);
              mpeNoteCh_[mch] = ch;
              mpeNoteId_[mch] = nid;
              mpeNoteKey_[mch] = ev.key;
            }
            break;
          }
          case MpeEvent::Type::PitchBend:
          case MpeEvent::Type::Pressure:
          case MpeEvent::Type::Timbre: {
            if (mpeNoteCh_[mch] == kNoId || mpeNoteId_[mch] == 0) break;
            const ProgChannel* nc = chan(mpeNoteCh_[mch]);
            if (expressive(nc, rawPass)) {
              const ExprDim dim = ev.type == MpeEvent::Type::PitchBend ? ExprDim::Pitch
                                  : ev.type == MpeEvent::Type::Pressure ? ExprDim::Pressure
                                                                        : ExprDim::Timbre;
              nc->rt->gen->expr(mpeNoteId_[mch], dim, ev.value, 0);
            }
            break;
          }
          default: break;
        }
      }
      continue;
    }
    bool keepSounding = false;  // K-477 H2: another key still holds this pitch
    if (kind == 0x90 || kind == 0x80) pitch = snapInput(p, mch, pitch, kind == 0x90 && m.b > 0, true, keepSounding);  // J-31 scale / K-477 H2 chord snap
    if (kind == 0x90 && m.b > 0) hits_.add(routed(mch), 0, pitch, -1, NoteHitBus::Input);  // J-165: MIDI input notes
    if (kind == 0x90 || kind == 0x80) {  // J-150: instruments that decode notes themselves
      const ProgChannel* rc = chan(routed(mch));
      if (rc && rc->rt->gen && rc->rt->gen->rawMidi()) {
        rc->rt->gen->midi(m.s, m.a, m.b, 0);
        continue;
      }
    }
    if (kind == 0x90 && m.b > 0) {
      if (midiNoteCh_[pitch] != kNoId) release(pitch);  // retrigger
      ObjectId ch = routed(mch);
      lastLiveChannel_.store(ch, std::memory_order_relaxed);  // K-87: the app wakes what a controller plays
      liveNotes_.fetch_add(1, std::memory_order_relaxed);
      if (const ProgChannel* c = chan(ch)) {
        float vel = m.b / 127.0f;
        if (soft_ && softOn_.load(std::memory_order_relaxed)) vel *= softFactor_.load(std::memory_order_relaxed);
        float bend = bendable(c) ? bend_[mch] : 0.0f;
        liveOn(p, *c, midiId(pitch), static_cast<float>(pitch) + bend, vel, mch);
        midiNoteCh_[pitch] = ch;
        midiNoteSrc_[pitch] = static_cast<uint8_t>(mch);
      }
    } else if (kind == 0x80 || (kind == 0x90 && m.b == 0)) {
      if (midiNoteCh_[pitch] == kNoId || keepSounding) continue;
      if (sostenutoHeld_[pitch])
        sostenutoOff_[pitch] = true;
      else if (sustain_)
        sustained_[pitch] = true;
      else
        release(pitch);
    } else if (kind == 0xE0) {  // pitch bend
      const ProgChannel* c = chan(routed(mch));
      if (c && c->rt->gen) c->rt->gen->midi(m.s, m.a, m.b, 0);
      const int raw = ((m.b & 0x7F) << 7) | (m.a & 0x7F);
      bend_[mch] = static_cast<float>(raw - 8192) / 8192.0f * bendRange_[mch].load(std::memory_order_relaxed);
      for (int n = 0; n < 128; ++n) {
        if (midiNoteCh_[n] == kNoId || midiNoteSrc_[n] != mch) continue;
        const ProgChannel* nc = chan(midiNoteCh_[n]);
        if (bendable(nc)) nc->rt->gen->glide(midiId(n), n + nc->pitchOffset + bend_[mch], 0.004, 0);
      }
    } else if (kind == 0xA0 || kind == 0xD0 || kind == 0xC0) {  // pressure, program change (K-333): to the instrument
      if (const ProgChannel* c = chan(routed(mch)); c && c->rt->gen) c->rt->gen->midi(m.s, m.a, m.b, 0);
    } else if (kind == 0xB0) {
      if (const ProgChannel* c = chan(routed(mch)); c && c->rt->gen) c->rt->gen->midi(m.s, m.a, m.b, 0);
      if (m.a == 64) {  // sustain pedal (the instrument has it above; Gridline holds the notes when set to)
        sustain_ = m.b >= 64 && sustainOn_.load(std::memory_order_relaxed);
        if (!sustain_) {
          for (int n = 0; n < 128; ++n)
            if (sustained_[n] && !sostenutoHeld_[n]) release(n);
          for (int chIdx = 0; chIdx < 16; ++chIdx)
            if (mpeSustained_[chIdx] && !mpeSostenutoHeld_[chIdx]) releaseMpe(chIdx);
        }
      } else if (m.a == 66 && sostenutoOn_.load(std::memory_order_relaxed)) {  // sostenuto: holds the notes down now
        bool down = m.b >= 64;
        if (down && !sostenuto_) {
          for (int n = 0; n < 128; ++n) sostenutoHeld_[n] = midiNoteCh_[n] != kNoId && !sustained_[n];
          for (int chIdx = 0; chIdx < 16; ++chIdx) mpeSostenutoHeld_[chIdx] = mpeNoteCh_[chIdx] != kNoId && !mpeSustained_[chIdx];
        } else if (!down && sostenuto_) {
          for (int n = 0; n < 128; ++n) {
            if (!sostenutoHeld_[n]) continue;
            sostenutoHeld_[n] = false;
            if (sostenutoOff_[n]) {
              sostenutoOff_[n] = false;
              if (sustain_)
                sustained_[n] = true;
              else
                release(n);
            }
          }
          for (int chIdx = 0; chIdx < 16; ++chIdx) {
            if (!mpeSostenutoHeld_[chIdx]) continue;
            mpeSostenutoHeld_[chIdx] = false;
            if (mpeSostenutoOff_[chIdx]) {
              mpeSostenutoOff_[chIdx] = false;
              if (sustain_)
                mpeSustained_[chIdx] = true;
              else
                releaseMpe(chIdx);
            }
          }
        }
        sostenuto_ = down;
      } else if (m.a == 67) {  // soft pedal
        soft_ = m.b >= 64;
      } else if (m.a == 120 || m.a == 123) {  // all sound / all notes off
        for (int n = 0; n < 128; ++n)
          if (midiNoteCh_[n] != kNoId) release(n);
        for (int chIdx = 0; chIdx < 16; ++chIdx)  // K-99: and the MPE notes
          if (mpeNoteCh_[chIdx] != kNoId) releaseMpe(chIdx);
        sustain_ = sostenuto_ = soft_ = false;
      }
    }
  }
  mTail_.store(t, std::memory_order_release);

  // K-215: drain MIDI 2.0 UMP high-resolution packets (zero allocation, full 16-bit / 32-bit precision).
  size_t t2 = m2Tail_.load(std::memory_order_relaxed), h2 = m2Head_.load(std::memory_order_acquire);
  while (t2 != h2) {
    const midi2::UmpPacket pkt = m2queue_[t2 % kMidiQueue];
    ++t2;
    midi2::HighResMidiEvent ev;
    if (!midi2::decodePacket(pkt, ev)) continue;
    const int mch = ev.channel & 0x0F;
    switch (ev.kind) {
      case midi2::HighResMidiEvent::Kind::NoteOn: {
        bool keep = false;
        const int pitch = snapInput(p, mch, ev.note & 0x7F, true, true, keep);  // J-31 scale / K-477 H2 chord snap
        hits_.add(routed(mch), 0, pitch, -1, NoteHitBus::Input);
        if (midiNoteCh_[pitch] != kNoId) release(pitch);
        const ObjectId ch = routed(mch);
        lastLiveChannel_.store(ch, std::memory_order_relaxed);
        liveNotes_.fetch_add(1, std::memory_order_relaxed);
        float vel = static_cast<float>(ev.normalized);  // exact 16-bit velocity (no 7-bit quantization loss)
        if (soft_ && softOn_.load(std::memory_order_relaxed)) vel *= softFactor_.load(std::memory_order_relaxed);
        m2LastVel_.store(vel, std::memory_order_relaxed);
        if (const ProgChannel* c = chan(ch)) {
          const float bend = bendable(c) ? bend_[mch] : 0.0f;
          liveOn(p, *c, midiId(pitch), static_cast<float>(pitch) + bend, vel, mch);
          midiNoteCh_[pitch] = ch;
          midiNoteSrc_[pitch] = static_cast<uint8_t>(mch);
        }
        break;
      }
      case midi2::HighResMidiEvent::Kind::NoteOff: {
        bool keep = false;
        const int pitch = snapInput(p, mch, ev.note & 0x7F, false, true, keep);  // the pitch its note-on sounded
        if (midiNoteCh_[pitch] == kNoId || keep) break;
        if (sostenutoHeld_[pitch])
          sostenutoOff_[pitch] = true;
        else if (sustain_)
          sustained_[pitch] = true;
        else
          release(pitch);
        break;
      }
      case midi2::HighResMidiEvent::Kind::PitchBend: {
        const ProgChannel* c = chan(routed(mch));
        if (c && c->rt->gen && ev.status7) c->rt->gen->midi(ev.status7, ev.data1_7, ev.data2_7, 0);
        bend_[mch] = static_cast<float>(ev.normalized) * bendRange_[mch].load(std::memory_order_relaxed);
        for (int n = 0; n < 128; ++n) {
          if (midiNoteCh_[n] == kNoId || midiNoteSrc_[n] != mch) continue;
          const ProgChannel* nc = chan(midiNoteCh_[n]);
          if (bendable(nc)) nc->rt->gen->glide(midiId(n), n + nc->pitchOffset + bend_[mch], 0.004, 0);
        }
        break;
      }
      case midi2::HighResMidiEvent::Kind::PerNotePitchBend: {
        const int pitch = ev.note & 0x7F;
        const float range = mpeInput_.load(std::memory_order_relaxed) ? mpeDecoder_.config().lowerBendRange : bendRange_[mch].load(std::memory_order_relaxed);
        const float bendSt = static_cast<float>(ev.normalized) * range;
        m2LastPnBend_.store(bendSt, std::memory_order_relaxed);
        if (midiNoteCh_[pitch] != kNoId) {
          const ProgChannel* nc = chan(midiNoteCh_[pitch]);
          if (expressive(nc, false)) nc->rt->gen->expr(midiId(pitch), ExprDim::Pitch, bendSt, 0);
        }
        break;
      }
      case midi2::HighResMidiEvent::Kind::PolyPressure: {
        const int pitch = ev.note & 0x7F;
        if (midiNoteCh_[pitch] != kNoId) {
          const ProgChannel* nc = chan(midiNoteCh_[pitch]);
          if (expressive(nc, false)) nc->rt->gen->expr(midiId(pitch), ExprDim::Pressure, static_cast<float>(ev.normalized), 0);
        }
        if (const ProgChannel* c = chan(routed(mch)); c && c->rt->gen && ev.status7)
          c->rt->gen->midi(ev.status7, ev.data1_7, ev.data2_7, 0);
        break;
      }
      case midi2::HighResMidiEvent::Kind::RegisteredPerNoteCtrl:
      case midi2::HighResMidiEvent::Kind::AssignablePerNoteCtrl: {
        const int pitch = ev.note & 0x7F;
        if (midiNoteCh_[pitch] != kNoId) {
          const ProgChannel* nc = chan(midiNoteCh_[pitch]);
          if (expressive(nc, false)) {
            const ExprDim dim = (ev.controller == 70) ? ExprDim::Pressure : ExprDim::Timbre;
            nc->rt->gen->expr(midiId(pitch), dim, static_cast<float>(ev.normalized), 0);
          }
        }
        break;
      }
      case midi2::HighResMidiEvent::Kind::ControlChange: {
        m2LastCc_.store(ev.normalized, std::memory_order_relaxed);
        if (const ProgChannel* c = chan(routed(mch)); c && c->rt->gen && ev.status7)
          c->rt->gen->midi(ev.status7, ev.data1_7, ev.data2_7, 0);
        if (ev.controller == 64) {
          sustain_ = ev.normalized >= 0.5 && sustainOn_.load(std::memory_order_relaxed);
          if (!sustain_)
            for (int n = 0; n < 128; ++n)
              if (sustained_[n] && !sostenutoHeld_[n]) release(n);
        } else if (ev.controller == 67) {
          soft_ = ev.normalized >= 0.5;
        } else if (ev.controller == 120 || ev.controller == 123) {
          for (int n = 0; n < 128; ++n)
            if (midiNoteCh_[n] != kNoId) release(n);
          sustain_ = sostenuto_ = soft_ = false;
        }
        break;
      }
      case midi2::HighResMidiEvent::Kind::ChannelPressure:
      case midi2::HighResMidiEvent::Kind::ProgramChange: {
        if (const ProgChannel* c = chan(routed(mch)); c && c->rt->gen && ev.status7)
          c->rt->gen->midi(ev.status7, ev.data1_7, ev.data2_7, 0);
        break;
      }
      case midi2::HighResMidiEvent::Kind::PerNoteManagement: {
        const int pitch = ev.note & 0x7F;
        if (ev.resetNote && midiNoteCh_[pitch] != kNoId) {
          const ProgChannel* nc = chan(midiNoteCh_[pitch]);
          if (expressive(nc, false)) {
            nc->rt->gen->expr(midiId(pitch), ExprDim::Pitch, 0.0f, 0);
            nc->rt->gen->expr(midiId(pitch), ExprDim::Pressure, 0.0f, 0);
            nc->rt->gen->expr(midiId(pitch), ExprDim::Timbre, 0.5f, 0);
          }
        }
        break;
      }
      default: break;
    }
  }
  m2Tail_.store(t2, std::memory_order_release);
}

void AudioEngine::preview(SamplePtr sample, bool own, int64_t loopFrom, const PreviewInfo& info) {
  PreviewOptions opt;
  opt.own = own;
  opt.loopFrom = loopFrom;
  opt.live = false;
  preview(std::move(sample), opt, info);
}

const PreviewInfo& AudioEngine::previewInfo() const {
  static const PreviewInfo none;
  return previewing() ? previewInfo_ : none;
}

void AudioEngine::preview(SamplePtr sample, const PreviewOptions& opt, const PreviewInfo& info) {
  askPreview();
  (void)pitch::table(pitch::Quality::Realtime);  // J-140: built here (UI thread), read by the preview
  if (previewOwner_) retiredSamples_.push_back({previewOwner_, blocks_.load() + 2});
  previewOwner_ = std::move(sample);
  previewLive_ = opt.live && !opt.own;
  previewInfo_ = previewOwner_ ? info : PreviewInfo{};
  previewOwn_.store(opt.own && previewOwner_ != nullptr, std::memory_order_relaxed);
  Cmd c{Cmd::Preview};
  c.sample = previewOwner_.get();
  c.tick = previewOwner_ && opt.loopFrom >= 0 && static_cast<size_t>(opt.loopFrom) + 1 < previewOwner_->frames() ? static_cast<double>(opt.loopFrom) : -1.0;
  c.pvOpt = opt;
  send(c);
  previewing_ = previewOwner_ != nullptr;
  if (!previewOwner_) {
    pvPendingUi_.store(false, std::memory_order_relaxed);
    pvNormPos_.store(-1.0f, std::memory_order_relaxed);
  } else {
    activity_.fetch_add(1, std::memory_order_relaxed);
  }
  collectGarbage();
}

void AudioEngine::jumpPreview(double frame, bool exact) {
  Cmd c{Cmd::PreviewJump};
  c.tick = std::max(0.0, frame);
  c.value = exact ? 1.0f : 0.0f;
  send(c);
}

void AudioEngine::cancelPreviewJump() {
  Cmd c{Cmd::PreviewJump};
  c.tick = -1.0;
  send(c);
}

AudioEngine::PreviewQueue AudioEngine::previewQueue() const {
  PreviewQueue q;
  for (int tries = 0; tries < 64; ++tries) {
    const uint32_t s0 = pvqSeq_.load(std::memory_order_acquire);
    q.queued = pvqOn_.load(std::memory_order_relaxed);
    q.pos = pvqPos_.load(std::memory_order_relaxed);
    q.at = pvqAt_.load(std::memory_order_relaxed);
    q.fill = pvqFill_.load(std::memory_order_relaxed);
    q.beats = {pvqBeat_.load(std::memory_order_relaxed), pvqBeats_.load(std::memory_order_relaxed)};
    std::atomic_thread_fence(std::memory_order_acquire);
    if (!(s0 & 1u) && pvqSeq_.load(std::memory_order_relaxed) == s0) break;
  }
  return q;
}

PreviewBeats previewBeats(double frames, double sampleRate, double sampleBpm, double songBpm, double statedBeats) {
  PreviewBeats b;
  if (!(frames > 0) || !(sampleRate > 0) || !(sampleBpm > 0) || !(songBpm > 0)) return b;
  double bpm = sampleBpm;
  while (songBpm / bpm > 1.4142135623730951) bpm *= 2.0;
  while (songBpm / bpm < 0.7071067811865476) bpm *= 0.5;
  b.beatFrames = 60.0 / bpm * sampleRate;
  const double beats = frames / b.beatFrames;
  if (statedBeats > 0) {
    b.loopBeats = statedBeats * bpm / sampleBpm;
    return b;
  }
  b.loopBeats = beats >= 0.75 ? std::max(1.0, std::round(beats)) : std::max(0.0625, beats);
  return b;
}

double previewSnap(const PreviewBeats& b, double frame, bool eighths, bool exact) {
  const double end = b.beatFrames * b.loopBeats, step = eighths ? b.beatFrames * 0.5 : b.beatFrames;
  if (!(end > 0)) return std::max(0.0, frame);
  if (exact || step >= end) return exact ? clampSafe(frame, 0.0, end - 1.0) : 0.0;
  return clampSafe(std::round(frame / step), 0.0, std::ceil(end / step - 1e-9) - 1.0) * step;
}

void AudioEngine::setPreviewPitch(double semitones) {
  if (!previewLive_) return;
  pvPitchSt_.store(static_cast<float>(std::clamp(semitones, -24.0, 24.0)), std::memory_order_relaxed);
}

void AudioEngine::setPreviewSpeed(double speedMult) {
  if (!previewLive_) return;
  pvSpeedMult_.store(static_cast<float>(std::clamp(speedMult, 0.25, 4.0)), std::memory_order_relaxed);
}

void AudioEngine::setPreviewVolume(double gain) { pvVolume_.store(static_cast<float>(std::clamp(gain, 0.0, 1.0)), std::memory_order_relaxed); }

void AudioEngine::setPreviewQuant(PreviewQuant q) {
  if (!previewLive_) return;
  pvQuant_.store(std::clamp(static_cast<int>(q), 0, static_cast<int>(PreviewQuant::Count) - 1), std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
// Audio thread

double AudioEngine::loopStart(const Program* p) const {
  if (tMode_ != PlayMode::Song || hostFollow_) return 0.0;
  if (loopB_ > loopA_) return loopA_;  // an explicit time selection wins over the song loop marker
  // K-112c (N55-02): never into the clip grid's storage before the Clips Arrangement's start.
  return std::max(markerActions(p) && p->songLoopStart > 0 ? p->songLoopStart : 0.0, arrStart_.load(std::memory_order_relaxed));
}

bool AudioEngine::stopsAtEnd() const {
  if (tMode_ != PlayMode::Song || hostFollow_ || offline_ || (loopB_ > loopA_) || pendJump_) return false;
  if (arrStart_.load(std::memory_order_relaxed) > 0) return arrStop_.load(std::memory_order_relaxed);
  return stopAtEnd_.load(std::memory_order_relaxed);
}

// J-85: marker actions on the audio thread, at the exact sample. Song mode
// only; off while a time selection loops (it takes precedence), while
// following a host transport, and in offline renders (an export plays the
// song once, start to end, like FL's).
bool AudioEngine::markerActions(const Program* p) const {
  return p && tMode_ == PlayMode::Song && !offline_ && !hostFollow_ && !(loopB_ > loopA_);
}

const ProgMarkerEvent* AudioEngine::nextMarkerEvent(const Program* p, double tick) const {
  for (const auto& e : p->markerEvents) {
    if (e.tick <= tick + 1e-9) continue;
    if (e.kind == ProgMarkerEvent::LoopBack && tick < e.from - 1e-6) continue;  // not inside its loop
    return &e;
  }
  return nullptr;
}

bool AudioEngine::fireMarker(const Program* p, const ProgMarkerEvent& e, int at) {
  switch (e.kind) {
    case ProgMarkerEvent::Skip:
    case ProgMarkerEvent::LoopBack:
      releaseAll(p, at);
      landAt(e.target);
      return true;
    case ProgMarkerEvent::Pause:
    case ProgMarkerEvent::Stop:
      releaseAll(p, at, true);
      pendJump_ = false;
      tPlaying_ = false;
      // Pause holds at the marker; Stop returns where the Stop button does.
      landAt(e.kind == ProgMarkerEvent::Pause ? e.tick : returnToSeek_.load(std::memory_order_relaxed) ? seekTick_.load(std::memory_order_relaxed) : 0.0);
      return false;
  }
  return true;
}

double AudioEngine::transportEnd(const Program* p) const {
  if (pastLoop_ && tMode_ == PlayMode::Song && loopB_ > loopA_ && !hostFollow_) {
    const double arr = arrStart_.load(std::memory_order_relaxed);
    if (arr > 0) {
      const double arrEnd = arrEnd_.load(std::memory_order_relaxed);
      return arrEnd > arr ? arrEnd : 1e12;
    }
    return static_cast<double>(p->songLoopEnd);
  }
  return loopEnd(p);
}

void AudioEngine::landAt(double tick) {
  anchorTick_ = tick;
  clock_ = 0;
  pastLoop_ = tMode_ == PlayMode::Song && loopB_ > loopA_ && tick >= loopB_;
}

namespace {
enum class JumpLevel { Bars, Beat, Ticks };
double clickFreqFor(int accent) { return accent >= 2 ? 1600.0 : accent == 1 ? 1300.0 : 1000.0; }
}  // namespace

bool AudioEngine::rollPunch(double& pa, double& pb) const {
  if (tMode_ != PlayMode::Song || !rollArmed_.load(std::memory_order_relaxed) || hostFollow_ || offline_) return false;
  pa = punchA_.load(std::memory_order_relaxed);
  pb = punchB_.load(std::memory_order_relaxed);
  return pb > pa;
}

double AudioEngine::loopEnd(const Program* p) const {
  if (tMode_ == PlayMode::Song) {  // K-123 post-roll: no loop wrap; the transport stops after the punch out
    double pa = 0, pb = 0;
    if (postRoll_.load(std::memory_order_relaxed) > 0 && rollPunch(pa, pb)) return std::max(1e12, pb);
  }
  if (tMode_ == PlayMode::Song) {
    if (loopB_ > loopA_ && !hostFollow_) return loopB_;
    // K-415: Clips Arrangement wraps back to arrangement start (or stops when stopAtEnd is on) once
    // past its end instead of playing infinite silence; an empty arrangement (session-only) stays free.
    const double arr = arrStart_.load(std::memory_order_relaxed);
    if (arr > 0 && !hostFollow_) {
      const double arrEnd = arrEnd_.load(std::memory_order_relaxed);
      return arrEnd <= arr ? 1e12 : arrEnd;
    }
    return static_cast<double>(p->songLoopEnd);
  }
  if (tMode_ == PlayMode::Live) return 1e12;  // free-running transport
  const ProgPattern* pat = p->pattern(tPattern_);
  return static_cast<double>(pat ? pat->length : p->barTicks);
}

// Before a note that starts while the transport is stopped: the instrument no longer waits with the values it played with.
void AudioEngine::ccForKey(ChannelRuntime& rt) {
  if (tPlaying_ || !rt.ccPlayed) return;
  rt.ccPlayed = false;
  for (size_t cc = 0; cc < 128; ++cc) {
    const int16_t v = rt.ccStopped[cc];
    if (v < 0 || v == rt.ccSent[cc]) continue;
    if (rt.gen->byHand(static_cast<int>(cc))) {  // (a wheel moved since the stop: its value stays)
      rt.ccSent[cc] = v;
      continue;
    }
    rt.ccSent[cc] = rt.gen->controllerFirst(static_cast<uint8_t>(cc), static_cast<uint8_t>(v), 0) ? v : static_cast<int16_t>(-1);
  }
}

void AudioEngine::sendOn(const ProgChannel& ch, uint32_t id, float pitch, float velocity, int offset, int color,
                         const NoteProps* props) {
  if (!ch.rt || !ch.rt->gen) return;
  forgetGone(*ch.rt, id);  // K-165: the id sounds again (live keys reuse theirs)
  bool chain = false;
  for (const auto& nf : ch.noteFx) chain = chain || nf.rt != nullptr;
  if (!chain) {
    ccForKey(*ch.rt);
    // J-180: the channel / master pitch tunes the note without moving its key (slices, pads).
    NoteProps np = props ? *props : NoteProps{};
    np.detune += ch.pitchOffset;
    if (!np.neutral())
      ch.rt->gen->noteOn(id, pitch + ch.pitchOffset, velocity, offset, np);
    else
      ch.rt->gen->noteOn(id, pitch + ch.pitchOffset, velocity, offset);
    const float key = pitch - (props ? props->detune : 0.0f);  // J-180: the written key lights up
    ch.rt->keys.on(id, key, velocity);  // J-77
    hits_.add(ch.id, offset, static_cast<int>(std::lround(key)), ch.midiPort, NoteHitBus::Note);  // J-165
    return;
  }
  NoteMsg m;
  m.kind = NoteMsg::On;
  m.offset = offset;
  m.id = id;
  m.pitch = pitch;
  m.velocity = velocity;
  m.color = static_cast<int16_t>(props ? props->color : color);
  if (props) {
    m.pan = props->pan;
    m.release = props->release;
    m.modX = props->modX;
    m.modY = props->modY;
    m.detune = props->detune;
  }
  ch.rt->inbox.push(m);
}

// MIDI hosted instruments sent during the previous block (their MIDI output
// port) plays on the channels listening on that port, one block later at
// the same offsets. MIDI Out channels deliver theirs in the same block
// (runMidiOut).
void AudioEngine::routePluginMidi(const Program* p, int n) {
  const ObjectId cap = capChannel_.load(std::memory_order_acquire);
  for (size_t ci = 0; ci < p->channels.size(); ++ci) {
    const ProgChannel& src = p->channels[ci];
    const bool captured = cap != kNoId && src.id == cap;  // K-438: also read when nothing listens
    if ((src.midiTargets.empty() && !captured) || src.midiFirst || !src.rt || !src.rt->gen) continue;
    Generator::MidiOutEvent ev[256];
    const int count = src.rt->gen->takeMidiOut(ev, 256);
    if (captured) captureMidi(p, ev, count, true);
    if (!src.midiTargets.empty()) deliverMidi(p, ci, ev, count, n);
  }
}

// K-438: the captured channel's messages, with the transport tick of their offset (in the previous
// block for output read one block late). Only notes and controllers sent while the transport played.
void AudioEngine::captureMidi(const Program* p, const Generator::MidiOutEvent* ev, int count, bool previousBlock) {
  if (count <= 0) return;
  if (previousBlock ? !capPlaying_ : !tPlaying_) return;
  for (int k = 0; k < count; ++k) {
    if (ev[k].s == Generator::MidiOutEvent::kGlide || ev[k].s < 0x80 || ev[k].s >= 0xF0) continue;
    const int f = std::max(0, ev[k].offset);
    double tick = 0;
    bool found = false;
    const int segN = previousBlock ? capSegCount_ : segCount_;
    for (int i = 0; i < segN && !found; ++i) {
      const int from = previousBlock ? capSegs_[i].from : segs_[i].from;
      const int len = previousBlock ? capSegs_[i].len : segs_[i].len;
      if (f < from || (f >= from + len && i + 1 < segN)) continue;
      const double anchor = previousBlock ? capSegs_[i].anchor : segs_[i].anchor;
      const int64_t clk = previousBlock ? capSegs_[i].clock : segs_[i].clock;
      tick = tickAt(p, anchor, static_cast<double>(clk + std::min(f, from + std::max(0, len - 1)) - from));
      found = true;
    }
    if (!found) continue;
    if (tick < capLastTick_ - 0.5) ++capPass_;  // the transport wrapped (loop) or started again
    capLastTick_ = tick;
    const size_t h = capHead_.load(std::memory_order_relaxed);
    if (h - capTail_.load(std::memory_order_acquire) >= kCapRing) {
      capDropped_.fetch_add(1, std::memory_order_relaxed);
      continue;
    }
    CapturedMidi& c = capRing_[h % kCapRing];
    c.tick = tick;
    c.pass = capPass_;
    c.s = ev[k].s, c.a = ev[k].a, c.b = ev[k].b;
    capHead_.store(h + 1, std::memory_order_release);
  }
}

void AudioEngine::keepCaptureBlock() {
  capPlaying_ = tPlaying_;
  capSegCount_ = std::min(segCount_, 72);
  for (int i = 0; i < capSegCount_; ++i) capSegs_[i] = {segs_[i].from, segs_[i].len, segs_[i].anchor, segs_[i].clock};
}

// Note ids are derived from the source channel, MIDI channel and key, so the
// matching note-off finds its note.
void AudioEngine::deliverMidi(const Program* p, size_t ci, const Generator::MidiOutEvent* ev, int count, int n) {
  const ProgChannel& src = p->channels[ci];
  for (int k = 0; k < count; ++k) {
    const uint8_t st = ev[k].s & 0xF0, mch = ev[k].s & 0x0F;
    const int off = gl::clampSafe(ev[k].offset, 0, std::max(0, n - 1));
    const uint32_t id = 0xE0000000u | ((static_cast<uint32_t>(ci) & 0x1FFFu) << 11) | (static_cast<uint32_t>(mch) << 7) | (ev[k].a & 0x7Fu);
    for (int t : src.midiTargets) {
      if (t < 0 || static_cast<size_t>(t) >= p->channels.size()) continue;
      const ProgChannel& dst = p->channels[static_cast<size_t>(t)];
      if (!dst.rt || !dst.rt->gen || dst.frozen || dst.unloaded) continue;  // (a frozen render has these notes)
      if (ev[k].s == Generator::MidiOutEvent::kGlide) {  // K-170: a held note moves to a new pitch
        glideRouted(dst, id, ev[k].a & 0x7F, ev[k].b & 0x7F, ev[k].pitch, ev[k].time, off, mch);
      } else if (st == 0x90 && ev[k].b > 0) {
        ChannelRuntime& rt = *dst.rt;
        for (int h = 0; h < rt.pedalHeldCount; ++h)  // a retrigger ends the previous note of that key, held or not
          if (rt.pedalHeld[h] == id) {
            rt.pedalHeld[h] = rt.pedalHeld[--rt.pedalHeldCount];
            break;
          }
        sendOff(dst, id, off);
        float pitch = static_cast<float>(ev[k].a & 0x7F);
        const float vel = static_cast<float>(ev[k].b & 0x7F) / 127.0f;
        if (src.midiFirst) {
          // A MIDI Out channel's note plays as if it were written on the listener: the song's
          // master pitch is in it already (the listener adds it again), its fine pitch is exact,
          // and key-mapped instruments keep the key it was written on (NoteProps::detune).
          const float mp = p->masterPitchLinked ? p->modMasterPitch : p->masterPitch;
          const float full = ev[k].pitch >= 0.0f ? ev[k].pitch : pitch;
          const float shift = src.pitchOffset - mp;  // the MIDI Out channel's own pitch
          NoteProps np;
          np.color = mch;
          np.detune = (ev[k].detune - src.pitchOffset) + (shift - std::round(shift));
          pitch = full - mp;
          if (std::fabs(pitch - std::round(pitch)) > 1e-5f) pitch = routedPitch(dst, pitch, off, mch);
          sendOn(dst, id, pitch, vel, off, mch, np.detune != 0.0f ? &np : nullptr);
          continue;
        }
        if (ev[k].pitch >= 0.0f) pitch = routedPitch(dst, ev[k].pitch, off, mch);  // K-170: fractional pitch
        sendOn(dst, id, pitch, vel, off, mch);
      } else if (st == 0x80 || st == 0x90) {
        if (!holdForPedal(dst, id)) sendOff(dst, id, off);
      } else if (st == 0xB0 || st == 0xC0 || st == 0xD0 || st == 0xE0 || st == 0xA0) {
        dst.rt->gen->midi(ev[k].s, ev[k].a, ev[k].b, off);
        if (st == 0xB0 && ev[k].a == 64) setChannelPedal(dst, false, ev[k].b >= 64, off);
        else if (st == 0xB0 && (ev[k].a == 120 || ev[k].a == 123)) setChannelPedal(dst, false, false, off);
      }
    }
  }
}

// MIDI Out channels that feed other channels play first: each one's messages reach its
// listeners at their offsets in this block, before those run (a listener's note processors
// run once everything feeding it has arrived). Program::midiOrder has no loops.
void AudioEngine::runMidiOut(const Program* p, int n) {
  for (int ci : p->midiOrder) {
    if (ci < 0 || static_cast<size_t>(ci) >= p->channels.size()) continue;
    const ProgChannel& ch = p->channels[static_cast<size_t>(ci)];
    if (ch.midiFed) runNoteFxOf(p, static_cast<size_t>(ci), n);
    if (!ch.midiFirst || !ch.rt || !ch.rt->gen) continue;
    float* L = scratch_[0].chL;  // (MIDI Out makes no sound)
    float* R = scratch_[0].chR;
    std::memset(L, 0, sizeof(float) * static_cast<size_t>(n));
    std::memset(R, 0, sizeof(float) * static_cast<size_t>(n));
    ch.rt->configuredIn.store(p);  // K-288
    if (bc_.count) ch.rt->dspCalls.fetch_add(1, std::memory_order_relaxed);  // K-142
    ProcessContext ctx = bc_.ctx;
    ParamStep steps[kMaxSteps];
    ctx.steps = steps;
    ctx.stepCount = stepsOf(ci, -1, steps);
    ch.rt->gen->process(ch.modded ? ch.live : ch.plugin, ch.aux, ctx, L, R, n);
    Generator::MidiOutEvent ev[1024];
    const int count = ch.rt->gen->takeMidiOut(ev, 1024);
    if (ch.id == capChannel_.load(std::memory_order_acquire)) captureMidi(p, ev, count, false);  // K-438
    deliverMidi(p, static_cast<size_t>(ci), ev, count, n);
  }
}

// ---- the sustain pedal of a channel (audio thread)

bool AudioEngine::holdForPedal(const ProgChannel& ch, uint32_t id) {
  ChannelRuntime* rt = ch.rt.get();
  if (!rt || !(rt->pedalParam || rt->pedalMidi) || !sustainOn_.load(std::memory_order_relaxed)) return false;
  for (int h = 0; h < rt->pedalHeldCount; ++h)
    if (rt->pedalHeld[h] == id) return true;
  if (rt->pedalHeldCount >= ChannelRuntime::kPedalHeld) return false;  // full: this one ends now
  rt->pedalHeld[rt->pedalHeldCount++] = id;
  return true;
}

void AudioEngine::setChannelPedal(const ProgChannel& ch, bool fromParam, bool down, int offset) {
  ChannelRuntime* rt = ch.rt.get();
  if (!rt) return;
  bool& state = fromParam ? rt->pedalParam : rt->pedalMidi;
  if (state == down) return;
  state = down;
  if (fromParam && rt->gen) rt->gen->midi(0xB0, 64, down ? 127 : 0, offset);  // the instrument gets the pedal
  if (rt->pedalParam || rt->pedalMidi) return;
  for (int h = 0; h < rt->pedalHeldCount; ++h) sendOff(ch, rt->pedalHeld[h], offset);
  rt->pedalHeldCount = 0;
}

// The Sustain parameter (its value, automation, links) moves the pedal at the control block.
// Stopped, the pedal is where the parameter is set (automation moves it while playing).
void AudioEngine::applySustainParams(const Program* p) {
  for (const ProgChannel& ch : p->channels)
    if (ch.rt && (ch.sustainMoves || ch.sustain || ch.rt->pedalParam))
      setChannelPedal(ch, true, tPlaying_ && ch.sustainMoves ? ch.sustainLive : ch.sustain, 0);
}

// The channels' MIDI controllers (Channel::midiCc) to their instruments, ahead of this block's notes: each when its
// value changes, all of them after a start, a jump or a loop's wrap (ccAgain_). One that nothing moves any more goes back
// to its own value once (or, taken out of the channel, to its usual one), and is then left alone. `offset`: the frame of
// the block they change at (stepCc). `between`: between two control blocks (evaluateCc).
void AudioEngine::applyChannelCc(const Program* p, int offset, bool between) {
  const bool changed = ccProg_ != p;
  for (const ProgChannel& ch : p->channels) {
    ChannelRuntime* rt = ch.rt.get();
    if (!rt || !rt->gen || (ch.cc.empty() && !rt->ccUsed)) continue;
    if (ch.frozen || ch.unloaded) {  // a frozen render has them; an instrument that loads later gets them then
      rt->ccSent.fill(-1);
      rt->ccUsed = false;
      continue;
    }
    if (rt->gen->takeControllersLost())
      for (const ProgChannel::Cc& c : ch.cc)
        if (c.moves) rt->ccSent[c.cc] = -1;
    // Stopped, what still sounds keeps the values it played with, until it has ended or a key is pressed.
    // (A controller can make it silent too: an instrument that tells whether it sounds is asked, another one is listened to.)
    const bool heard = rt->peak.load(std::memory_order_relaxed) > (rt->gen->tailKnown() ? kRestFloor : kRestFaint);
    if (tPlaying_ || heard) rt->ccHeard = absClock_;
    if (tPlaying_) {
      rt->ccPlayed = true;
      rt->ccStopped.fill(-1);
      rt->gen->handsOff();
    } else if (rt->liveCount > 0 || rt->gen->noteWaits() ||
               (!heard && (rt->gen->tailKnown() ? !rt->gen->active() : static_cast<double>(absClock_ - rt->ccHeard) >= kCcTail * sr_))) {
      rt->ccPlayed = false;
    }
    const bool owed = rt->ccOwed && !between;
    if (owed) rt->ccOwed = false;
    auto send = [&](int cc, float value, bool keeps = true) {
      const int v = std::clamp(static_cast<int>(std::lround(value)), 0, 127);
      int16_t& sent = rt->ccSent[static_cast<size_t>(cc)];
      if (keeps && !tPlaying_ && rt->ccPlayed) {
        int16_t& stopped = rt->ccStopped[static_cast<size_t>(cc)];
        if (stopped == -1) stopped = static_cast<int16_t>(v);
        if (stopped == v && sent >= 0) return;
        if (stopped != v) stopped = -2;  // (a knob moves it: heard, there and back)
      }
      if (keeps && !tPlaying_ && sent >= 0 && rt->ccStopped[static_cast<size_t>(cc)] == v && rt->gen->byHand(cc)) sent = static_cast<int16_t>(v);
      if (sent == v && !ccAgain_ && !owed) return;
      sent = rt->gen->controllerFirst(static_cast<uint8_t>(cc), static_cast<uint8_t>(v), offset) ? static_cast<int16_t>(v) : static_cast<int16_t>(-1);
      rt->ccUsed = true;
    };
    for (const ProgChannel::Cc& c : ch.cc) {
      if (!c.moves) continue;
      if (between && c.onGrid && rt->ccSent[c.cc] >= 0) {
        rt->ccOwed = rt->ccOwed || ccAgain_;
        continue;
      }
      send(c.cc, c.from >= 0 ? p->channels[static_cast<size_t>(c.from)].cc[static_cast<size_t>(c.fromCc)].live : c.live);
    }
    if (!changed || !rt->ccUsed) continue;
    for (int cc = 0; cc < 128; ++cc) {
      if (rt->ccSent[static_cast<size_t>(cc)] < 0) continue;
      const auto it = std::find_if(ch.cc.begin(), ch.cc.end(), [cc](const ProgChannel::Cc& x) { return x.cc == cc; });
      if (it != ch.cc.end() && it->moves) continue;
      send(cc, it != ch.cc.end() ? it->base : channelCcRest(cc), false);
      rt->ccSent[static_cast<size_t>(cc)] = -1;
    }
  }
  ccAgain_ = false;
  ccProg_ = p;
}

// The song position whose controller values this control block sends: its end, so that a value that changes on a note's
// sample is there before the note. From the last stretch of the block, over a loop's wrap when that comes first.
double AudioEngine::ccTick(const Program* p, int gpos, double blockTick) const {
  const int ahead = kControlBlock - gpos;
  int k = -1;
  for (int i = 0; i < segCount_; ++i)
    if (segs_[i].from < ahead) k = i;
  if (!tPlaying_ || segsFree_ || k < 0) return blockTick;
  double anchor = segs_[k].anchor;
  int64_t clock = segs_[k].clock;
  int left = ahead - segs_[k].from;
  if (tLoop_ && !stopsAtEnd()) {
    const int64_t end = sampleAt(p, anchor, transportEnd(p)) - clock;
    if (end > 0 && end < left) {
      anchor = pendJump_ ? pendJumpTo_ : loopStart(p);
      clock = 0;
      left -= static_cast<int>(end);
    }
  }
  return tickAt(p, anchor, static_cast<double>(clock) + static_cast<double>(left) - 0.5);
}

void AudioEngine::releasePedals(const Program* p, int offset, bool hard) {
  for (const ProgChannel& ch : p->channels) {
    ChannelRuntime* rt = ch.rt.get();
    if (!rt) continue;
    for (int h = 0; h < rt->pedalHeldCount; ++h) sendOff(ch, rt->pedalHeld[h], offset);
    rt->pedalHeldCount = 0;
    if (!hard) continue;
    if (rt->pedalParam && rt->gen) rt->gen->midi(0xB0, 64, 0, offset);
    rt->pedalParam = rt->pedalMidi = false;
  }
}

// K-170: the pitch a routed note-on plays at. Instruments that tune each note (built-in ones, hosted
// plugins with per-note tuning) take the fraction as it is; other hosted plugins play the nearest key
// with the rest sent as channel pitch bend over their bend range.
float AudioEngine::routedPitch(const ProgChannel& dst, float pitch, int offset, int mch) {
  pitch = std::clamp(pitch, 0.0f, 127.0f);
  if (!isHostedType(dst.plugin.type) || dst.rt->gen->supportsGlide()) return pitch;
  const float key = std::round(pitch);
  const float range = std::max(0.5f, dst.rt->gen->noteBendRange());
  const int v14 = std::clamp(8192 + static_cast<int>(std::lround((pitch - key) / range * 8192.0f)), 0, 16383);
  dst.rt->gen->midi(static_cast<uint8_t>(0xE0 | (mch & 15)), static_cast<uint8_t>(v14 & 0x7F), static_cast<uint8_t>(v14 >> 7), offset);
  return key;
}

// K-170: a routed glide (Voltage In legato): the sounding note `id` (started on `key`) moves to `pitch`.
// Hosted plugins without glides get channel pitch bend from the key; built-in instruments without
// glides play the new pitch as a new note (velocity 1..127).
void AudioEngine::glideRouted(const ProgChannel& dst, uint32_t id, int key, int velocity, float pitch, float seconds, int offset, int mch) {
  pitch = std::clamp(pitch, 0.0f, 127.0f);
  if (dst.rt->gen->supportsGlide()) {
    dst.rt->gen->glide(id, pitch, std::max(0.0f, seconds), offset);
    return;
  }
  if (!isHostedType(dst.plugin.type)) {
    sendOff(dst, id, offset);
    sendOn(dst, id, pitch, static_cast<float>(std::clamp(velocity, 1, 127)) / 127.0f, offset, mch);
    return;
  }
  const float range = std::max(0.5f, dst.rt->gen->noteBendRange());
  const int v14 = std::clamp(8192 + static_cast<int>(std::lround((pitch - static_cast<float>(key)) / range * 8192.0f)), 0, 16383);
  dst.rt->gen->midi(static_cast<uint8_t>(0xE0 | (mch & 15)), static_cast<uint8_t>(v14 & 0x7F), static_cast<uint8_t>(v14 >> 7), offset);
}

// ---- Note dispatch: live notes through layers, sequenced notes with the
// channel note settings (cut groups, mono, porta, polyphony, slide notes).

void AudioEngine::liveOn(const Program* p, const ProgChannel& ch, uint32_t id, float pitch, float velocity, int color) {
  if (ch.unloaded) {  // K-87: the instrument loads in a moment (the app wakes it): the note waits for it
    HeldNote n;
    n.ch = ch.id;
    n.id = id;
    n.pitch = pitch;
    n.velocity = velocity;
    n.color = color;
    n.live = true;
    holdNote(n);
    return;
  }
  // J-31: a channel's key range limits the notes it plays (layer splits).
  auto inRange = [](const ProgChannel& c, float pt) { return pt > c.keyLo - 0.5f && pt < c.keyHi + 0.5f; };
  if (inRange(ch, pitch)) liveStart(p, ch, id, pitch, velocity, color);
  if (ch.layer.empty()) return;
  if (ch.layerRack) {  // K-169: zones, fades, transpose, layer solo, cycle / no-repeat modes
    const int n = static_cast<int>(std::min<size_t>(ch.layer.size(), 32));
    const int key = static_cast<int>(std::lround(pitch));
    const int vel = static_cast<int>(std::lround(std::clamp(velocity, 0.0f, 1.0f) * 127.0f));
    float w[32];
    for (int k = 0; k < n; ++k) {
      w[k] = 0;
      const size_t ci = static_cast<size_t>(ch.layer[static_cast<size_t>(k)]);
      const LayerZone& z = ch.layerZones[static_cast<size_t>(k)];
      if (ci >= p->channels.size() || (ch.layerSolo && !z.solo)) continue;
      const ProgChannel& c = p->channels[ci];
      if (c.muted || !inRange(c, pitch + static_cast<float>(z.transpose))) continue;
      w[k] = layerZoneWeight(z, key, vel);
    }
    uint32_t h = id * 2654435761u;
    h ^= h >> 15;
    ChannelRuntime* lrt = ch.rt.get();
    layer::PickState scratch;
    const uint32_t mask = layer::pick(ch.layerMode, w, n, h >> 7, lrt ? lrt->layerPick : scratch);
    for (int k = 0; k < n; ++k)
      if (mask & (1u << k)) {
        const ProgChannel& c = p->channels[static_cast<size_t>(ch.layer[static_cast<size_t>(k)])];
        liveStart(p, c, id, pitch + static_cast<float>(ch.layerZones[static_cast<size_t>(k)].transpose), velocity * w[k], color);
      }
    return;
  }
  // Layer: the children play too (random layers pick one child per note).
  const size_t pick = ch.layerMode == 1 ? ((id * 2654435761u) >> 7) % ch.layer.size() : 0;
  for (size_t k = 0; k < ch.layer.size(); ++k) {
    if (ch.layerMode == 1 && k != pick) continue;
    const size_t ci = static_cast<size_t>(ch.layer[k]);
    if (ci < p->channels.size() && inRange(p->channels[ci], pitch)) liveStart(p, p->channels[ci], id, pitch, velocity, color);
  }
}

// K-165: a live note on one channel, with the channel's note settings as sequenced notes have
// them: its cut group cuts the channels it cuts, mono ends the channel's other notes (with
// porta the new note glides in from the last pitch), the voice limit cuts the oldest notes.
void AudioEngine::liveStart(const Program* p, const ProgChannel& ch, uint32_t id, float pitch, float velocity, int color) {
  ChannelRuntime* rt = ch.rt.get();
  if (!rt || !rt->gen) return;
  restartNoteLfos(p, ch);  // K-247
  const int64_t at = absClock_;
  for (int i = 0; i < rt->liveCount;)  // pressed again before its release: the new press replaces it
    if (rt->live[i].id == id) {
      cutLive(ch, i, 0);
    } else {
      ++i;
    }
  cutGroupsOf(p, ch, at, 0);
  if (ch.mono) chokeChannel(ch, std::numeric_limits<int64_t>::max(), 0);
  limitVoices(ch, 0);
  bool chain = false;
  for (const auto& nf : ch.noteFx) chain = chain || nf.rt != nullptr;
  const bool porta = ch.porta && rt->gen->supportsGlide() && !chain && rt->lastPitch >= 0 &&
                     std::fabs(rt->lastPitch - pitch) > 1e-4f;
  if (porta) {
    sendOn(ch, id, rt->lastPitch, velocity, 0, color);
    rt->gen->glide(id, pitch + ch.pitchOffset, ch.portaTime, 0);
    rt->keys.retarget(id, pitch);
  } else {
    sendOn(ch, id, pitch, velocity, 0, color);
  }
  rt->lastPitch = pitch;
  if (rt->liveCount == ChannelRuntime::kLiveHeld) cutLive(ch, 0, 0);  // full: the oldest held note ends
  rt->live[rt->liveCount++] = {id, at};
}

void AudioEngine::liveOff(const Program* p, const ProgChannel& ch, uint32_t id) {
  if (ch.unloaded) {  // K-87
    releaseHeld(ch.id, id);
    return;
  }
  auto off = [&](const ProgChannel& c) {
    if (ChannelRuntime* rt = c.rt.get())
      for (int i = 0; i < rt->liveCount; ++i)
        if (rt->live[i].id == id) {
          for (int k = i + 1; k < rt->liveCount; ++k) rt->live[k - 1] = rt->live[k];
          --rt->liveCount;
          break;
        }
    sendOff(c, id, 0);
  };
  off(ch);
  for (int k : ch.layer)
    if (static_cast<size_t>(k) < p->channels.size()) off(p->channels[static_cast<size_t>(k)]);
}

// ---- K-165: what cut groups, mono and the voice limit cut

void AudioEngine::forgetGone(ChannelRuntime& rt, uint32_t id) {
  for (int i = 0; i < rt.goneCount;)
    if (rt.gone[i] == id) {
      for (int k = i + 1; k < rt.goneCount; ++k) rt.gone[k - 1] = rt.gone[k];
      --rt.goneCount;
    } else {
      ++i;
    }
}

void AudioEngine::addGone(ChannelRuntime& rt, uint32_t id) {
  forgetGone(rt, id);
  if (rt.goneCount == ChannelRuntime::kGoneNotes) {  // full: the oldest is forgotten (long finished)
    for (int k = 1; k < rt.goneCount; ++k) rt.gone[k - 1] = rt.gone[k];
    --rt.goneCount;
  }
  rt.gone[rt.goneCount++] = id;
}

void AudioEngine::cutLive(const ProgChannel& ch, int index, int offset) {
  ChannelRuntime* rt = ch.rt.get();
  if (!rt || index < 0 || index >= rt->liveCount) return;
  const uint32_t id = rt->live[index].id;
  bool chain = false;
  for (const auto& nf : ch.noteFx) chain = chain || nf.rt != nullptr;
  if (chain)
    sendOff(ch, id, offset);
  else if (rt->gen)
    rt->gen->cut(id, offset), rt->keys.off(id);
  for (int k = index + 1; k < rt->liveCount; ++k) rt->live[k - 1] = rt->live[k];
  --rt->liveCount;
}

void AudioEngine::chokeChannel(const ProgChannel& ch, int64_t before, int offset) {
  ChannelRuntime* rt = ch.rt.get();
  if (!rt) return;
  for (int i = 0; i < rt->pendingCount;)
    if (rt->pending[i].at < before)
      cutPending(ch, i, offset);
    else
      ++i;
  for (int i = 0; i < rt->liveCount;)
    if (rt->live[i].at < before)
      cutLive(ch, i, offset);
    else
      ++i;
  // Notes already let go: their one-shot sound or release tail ends now as well.
  if (rt->gen)
    for (int i = 0; i < rt->goneCount; ++i) rt->gen->cut(rt->gone[i], offset);
  rt->goneCount = 0;
}

void AudioEngine::cutGroupsOf(const Program* p, const ProgChannel& ch, int64_t at, int offset) {
  if (ch.cutGroup <= 0) return;
  for (const auto& other : p->channels)
    if (other.cutBy == ch.cutGroup && other.rt) {
      // K-567: an installed plugin's own sound (tails, latched notes) too; its notes that start right now stay.
      if (Generator* g = other.rt->gen.get(); g && g->cutAllMatters(other.rt->resting)) g->cutAll(offset);
      chokeChannel(other, at, offset);
    }
}

void AudioEngine::limitVoices(const ProgChannel& ch, int offset) {
  ChannelRuntime* rt = ch.rt.get();
  if (!rt || ch.polyphony <= 0) return;
  while (rt->pendingCount + rt->liveCount + rt->goneCount >= ch.polyphony) {
    if (rt->goneCount > 0) {  // the oldest note let go first
      if (rt->gen) rt->gen->cut(rt->gone[0], offset);
      for (int k = 1; k < rt->goneCount; ++k) rt->gone[k - 1] = rt->gone[k];
      --rt->goneCount;
      continue;
    }
    int old = -1;
    bool isLive = false;
    int64_t oldAt = std::numeric_limits<int64_t>::max();
    for (int i = 0; i < rt->pendingCount; ++i)
      if (rt->pending[i].at < oldAt) old = i, oldAt = rt->pending[i].at, isLive = false;
    for (int i = 0; i < rt->liveCount; ++i)
      if (rt->live[i].at < oldAt) old = i, oldAt = rt->live[i].at, isLive = true;
    if (old < 0) break;
    if (isLive)
      cutLive(ch, old, offset);
    else
      cutPending(ch, old, offset);
  }
}

void AudioEngine::cutPending(const ProgChannel& ch, int index, int offset) {
  ChannelRuntime* rt = ch.rt.get();
  if (!rt || index < 0 || index >= rt->pendingCount) return;
  const uint32_t id = rt->pending[index].id;
  bool chain = false;
  for (const auto& nf : ch.noteFx) chain = chain || nf.rt != nullptr;
  if (chain)
    sendOff(ch, id, offset);
  else if (rt->gen)
    rt->gen->cut(id, offset), rt->keys.off(id);
  rt->pending[index] = rt->pending[--rt->pendingCount];
}

namespace {
// K-25: a free bend slot of `rt` (no sounding note owns its id) holding `pts` for note `id`; -1 = none free.
int takeBendSlot(ChannelRuntime& rt, uint32_t id, const BendPoint* pts, int count) {
  for (int k = 0; k < ChannelRuntime::kBendSlots; ++k) {
    ChannelRuntime::BendSlot& s = rt.bendSlots[k];
    bool owned = false;
    for (int i = 0; i < rt.pendingCount && s.id != 0 && !owned; ++i) owned = rt.pending[i].bendSlot == k && rt.pending[i].id == s.id;
    if (owned) continue;
    s.id = id;
    s.count = pts ? std::clamp(count, 0, bend::kMaxPoints) : 0;
    if (s.count > 0) std::copy(pts, pts + s.count, s.pts);
    s.sent = 0;
    s.vib = NoteVibrato{};
    s.len = 0;
    return k;
  }
  return -1;
}
int takeBendSlot(ChannelRuntime& rt, uint32_t id, const std::vector<BendPoint>& pts) {
  return takeBendSlot(rt, id, pts.data(), static_cast<int>(pts.size()));
}
// K-25, K-262: the slot of a starting note: its bend line (if any) and its vibrato (if any).
int takeNoteSlot(ChannelRuntime& rt, uint32_t id, const NoteEv& e, double lenTicks) {
  const int k = e.bend && !e.bend->empty() ? takeBendSlot(rt, id, *e.bend) : takeBendSlot(rt, id, nullptr, 0);
  if (k >= 0 && e.vib.active()) {
    rt.bendSlots[k].vib = e.vib;
    rt.bendSlots[k].len = std::max(1e-3, lenTicks);
  }
  return k;
}
// K-144: a free slot for the note's pressure (d = 0) or timbre (d = 1) lane; -1 = none free.
int takeExprSlot(ChannelRuntime& rt, int d, uint32_t id, const std::vector<BendPoint>& pts) {
  for (int k = 0; k < ChannelRuntime::kExprSlots; ++k) {
    ChannelRuntime::BendSlot& s = rt.exprSlots[d][k];
    bool owned = false;
    for (int i = 0; i < rt.pendingCount && s.id != 0 && !owned; ++i) owned = rt.pending[i].exprSlot[d] == k && rt.pending[i].id == s.id;
    if (owned) continue;
    s.id = id;
    s.count = std::clamp(static_cast<int>(pts.size()), 0, bend::kMaxPoints);
    std::copy(pts.data(), pts.data() + s.count, s.pts);
    s.sent = bend::value(s.pts, s.count, 0.0);  // the note-on carried the first value
    return k;
  }
  return -1;
}
}  // namespace

void AudioEngine::startNote(const Program* p, const ProgChannel& ch, const NoteEv& e, int offset, int64_t at, double spt, Tick shift) {
  restartNoteLfos(p, ch);  // K-247
  ChannelRuntime* rt = ch.rt.get();
  Generator* gen = rt->gen.get();
  // K-348: the note's program change reaches the instrument first (at the same sample), so the
  // note and those after it play the new program.
  if (e.program >= 0 && e.program <= 127) gen->midi(0xC0, static_cast<uint8_t>(e.program), 0, offset);
  bool chain = false;
  for (const auto& nf : ch.noteFx) chain = chain || nf.rt != nullptr;
  const bool glides = gen->supportsGlide() && !chain;
  // K-25: the note's bend line (note processors make new notes of it: none there).
  const bool bent = ((e.bend && !e.bend->empty()) || e.vib.active()) && !chain && !(e.flags & kNoteSlide);  // K-262: or its vibrato
  const auto portaSamples = static_cast<int64_t>(std::llround(static_cast<double>(ch.portaTime) * sr_));
  // Slide note: no new note; the channel's sounding notes of the slide's
  // colour group glide by the interval from the last started note of that
  // colour to the slide note, over its length (K-5, as in FL: other colours
  // keep their pitch; projects saved before that slide every colour).
  // (Instruments that cannot glide play it as an ordinary note.)
  const int color = e.props.color & 15;
  if (e.flags & kNoteSlide) {
    // K-144: a slide never starts a note. Instruments that tune each note glide; the others
    // (hosted plugins without note tuning, MIDI Out) get the glide as a ramp of their colour
    // channel's pitch bend (a bend line on the slid notes, played by applyBends); instruments that
    // can neither (hi-hats, decks) let it pass. Behind note processors it is dropped.
    if (chain) return;
    const bool any = p->slidesAnyColour;
    const float from = any ? rt->lastPitch : rt->lastPitchColor[color];
    if (rt->pendingCount == 0 || from < 0) return;
    const float semis = e.pitch - from;
    const double secs = std::max(1.0, noteOffTick(e) - noteOnTick(e)) * spt / sr_;
    // GitHub #87: the slide also glides the velocity of the notes it slides, from where they are to
    // its own, over the same length (a slide at the velocity they have sends nothing: as before).
    const bool velSlide = p->slidesVelocity;
    const float vt = std::clamp(liveNoteVelocity(p, ch, e), 0.0f, 1.0f);
    if (ch.asleep)  // K-87: notes waiting for a hibernating instrument slide once it has loaded
      for (int k = 0; k < heldCount_; ++k) {
        HeldNote& n = held_[k];
        if (n.ch != ch.id || n.live || (!any && n.color != color)) continue;
        n.slideTo = n.pd.pitch + semis;
        n.slideEnd = absClock_ + offset + static_cast<int64_t>(secs * sr_);
        if (velSlide && n.pd.vel != vt) {
          n.slideVel = vt;
          n.slideVelEnd = n.slideEnd;
          n.pd.vel = vt;
        }
      }
    if (velSlide)
      for (int i = 0; i < rt->pendingCount; ++i) {
        ChannelRuntime::Pending& pd = rt->pending[i];
        if ((!any && pd.color != color) || pd.vel == vt) continue;
        gen->glideVelocity(pd.id, vt, secs, offset);
        pd.vel = vt;
      }
    if (glides) {
      for (int i = 0; i < rt->pendingCount; ++i)
        if (any || rt->pending[i].color == color) {
          gen->glide(rt->pending[i].id, rt->pending[i].pitch + semis + ch.pitchOffset, secs, offset);
          rt->pending[i].bendSlot = -1;  // K-25: the slide takes over the note's pitch
        }
      return;
    }
    const double t0 = noteOnTick(e) + static_cast<double>(shift), t1 = std::max(t0 + 1.0, noteOffTick(e) + static_cast<double>(shift));
    for (int i = 0; i < rt->pendingCount; ++i) {
      ChannelRuntime::Pending& pd = rt->pending[i];
      if (!any && pd.color != color) continue;
      double now = 0;  // the note's bend where the slide starts
      if (pd.bendSlot >= 0 && rt->bendSlots[pd.bendSlot].id == pd.id) {
        const ChannelRuntime::BendSlot& sl = rt->bendSlots[pd.bendSlot];
        now = bend::value(sl.pts, sl.count, t0 - pd.on);
      }
      const BendPoint ramp[2] = {BendPoint(static_cast<float>(t0 - pd.on), static_cast<float>(now)),
                                 BendPoint(static_cast<float>(t1 - pd.on), semis)};
      int k = pd.bendSlot >= 0 && rt->bendSlots[pd.bendSlot].id == pd.id ? pd.bendSlot : takeBendSlot(*rt, pd.id, ramp, 0);
      if (k < 0) continue;
      ChannelRuntime::BendSlot& sl = rt->bendSlots[k];
      sl.count = 2;
      std::copy(ramp, ramp + 2, sl.pts);
      pd.bendSlot = k;
    }
    return;
  }
  if (rt->pendingCount >= kMaxPendingNotes) return;
  // Cut groups: this note cuts the notes of channels "cut by" its group that
  // started earlier (notes starting together, e.g. a chord, survive), held,
  // live or already let go (K-165: a one-shot sample rings on after its note).
  cutGroupsOf(p, ch, at, offset);
  const double evOn = liveNoteOnTick(p, ch, e);
  const double evOff = liveNoteOffTick(p, ch, e);
  const float evVel = liveNoteVelocity(p, ch, e);
  const bool porta = (ch.porta || (e.flags & kNotePorta)) && glides && rt->lastPitch >= 0;
  if (ch.mono && porta && rt->pendingCount > 0) {  // legato: the sounding note glides to the new pitch and takes over its length
    int keep = 0;
    for (int i = 1; i < rt->pendingCount; ++i)
      if (rt->pending[i].at > rt->pending[keep].at) keep = i;
    ChannelRuntime::Pending kept = rt->pending[keep];
    for (int i = rt->pendingCount - 1; i >= 0; --i)
      if (i != keep) {
        gen->cut(rt->pending[i].id, offset);
        rt->keys.off(rt->pending[i].id);
      }
    rt->pendingCount = 0;
    chokeChannel(ch, std::numeric_limits<int64_t>::max(), offset);  // K-165: live notes, notes let go
    gen->glide(kept.id, e.pitch + ch.pitchOffset, ch.portaTime, offset);
    rt->keys.retarget(kept.id, e.pitch);
    kept.off = evOff + static_cast<double>(shift);
    kept.pitch = e.pitch;
    kept.at = at;
    kept.color = color;
    kept.on = evOn + static_cast<double>(shift);  // K-25: the new note's line, after the glide
    kept.bendFrom = at + portaSamples;
    rt->pending[0] = kept;
    rt->pendingCount = 1;
    rt->pending[0].bendSlot = bent ? takeNoteSlot(*rt, kept.id, e, kept.off - kept.on) : -1;
    rt->pending[0].exprSlot[0] = e.pressure && !chain ? takeExprSlot(*rt, 0, kept.id, *e.pressure) : -1;  // K-144
    rt->pending[0].exprSlot[1] = e.timbre && !chain ? takeExprSlot(*rt, 1, kept.id, *e.timbre) : -1;
    rt->lastPitch = e.pitch;
    rt->lastPitchColor[color] = e.pitch;
    return;
  }
  // Mono: every other note of the channel ends (K-165: also one that was let go and rings on).
  if (ch.mono) chokeChannel(ch, std::numeric_limits<int64_t>::max(), offset);
  limitVoices(ch, offset);  // voice limit: the oldest notes are cut
  // Ids come from the channel's own counter (J-30): instruments seed their
  // randomness with them, and a global counter numbered notes in a different
  // order for every block size. Range 1 .. 0x10000000 (below note processor ids).
  const uint32_t id = 1u + (((rt->noteSeq++ & 0x1FFFFu) << 11) | (static_cast<uint32_t>(&ch - p->channels.data()) & 0x7FFu));
  const NoteProps* props = e.props.neutral() ? nullptr : &e.props;
  const bool portaGlide = porta && std::fabs(rt->lastPitch - e.pitch) > 1e-4f;
  // GitHub #87: a 0% note that slides fade in starts at the loudest velocity they take it to,
  // silenced at once, so the slides have a level to raise (a 0% note alone plays at 0%).
  const bool silenced = p->slidesVelocity && !chain && evVel <= 0.0f && e.slideVelRef > 0.0f;
  const float startVel = silenced ? e.slideVelRef : evVel;
  if (portaGlide) {
    sendOn(ch, id, rt->lastPitch, startVel, offset, 0, props);
    gen->glide(id, e.pitch + ch.pitchOffset, ch.portaTime, offset);
    rt->keys.retarget(id, e.pitch);
  } else {
    sendOn(ch, id, e.pitch, startVel, offset, 0, props);
  }
  if (silenced) gen->glideVelocity(id, 0.0f, 0.0, offset);
  ChannelRuntime::Pending pd;
  pd.id = id;
  pd.off = evOff + static_cast<double>(shift);
  pd.at = at;
  pd.pitch = e.pitch;
  pd.color = color;
  pd.on = evOn + static_cast<double>(shift);
  pd.bendFrom = portaGlide ? at + portaSamples : at;
  pd.bendSlot = bent ? takeNoteSlot(*rt, id, e, pd.off - pd.on) : -1;
  pd.exprSlot[0] = e.pressure && !chain ? takeExprSlot(*rt, 0, id, *e.pressure) : -1;  // K-144
  pd.exprSlot[1] = e.timbre && !chain ? takeExprSlot(*rt, 1, id, *e.timbre) : -1;
  pd.vel = evVel;  // GitHub #87
  if (pd.bendSlot >= 0 && glides && !portaGlide) {  // K-25: a line that starts off the note's pitch starts there
    ChannelRuntime::BendSlot& sl = rt->bendSlots[pd.bendSlot];
    const double v0 = bend::value(sl.pts, sl.count, 0.0);
    if (std::fabs(v0) > 1e-6) {
      gen->glide(id, e.pitch + v0 + ch.pitchOffset, 1.0 / sr_, offset);
      sl.sent = v0;
    }
  }
  rt->pending[rt->pendingCount++] = pd;
  rt->lastPitch = e.pitch;
  rt->lastPitchColor[color] = e.pitch;
  if (ch.asleep) {  // K-87: a hibernating instrument: the note also waits for it to load
    HeldNote n;
    n.ch = ch.id;
    n.id = id;
    n.pitch = e.pitch;
    n.velocity = startVel;
    n.silenced = silenced;  // GitHub #87
    n.color = color;
    n.pd = pd;
    n.pd.bendSlot = -1;
    n.pd.exprSlot[0] = n.pd.exprSlot[1] = -1;  // K-144: it starts with its first values only
    n.hasProps = props != nullptr;
    if (props) n.props = *props;
    keepHeldFrom(p, n);  // K-674
    holdNote(n);
  }
}

// ---- K-87: notes held for an unloaded instrument

void AudioEngine::holdNote(const HeldNote& n) {
  HeldNote h = n;
  h.at = absClock_;
  if (heldCount_ == kMaxHeld) {  // full: the oldest goes
    for (int k = 1; k < heldCount_; ++k) held_[k - 1] = held_[k];
    --heldCount_;
  }
  held_[heldCount_++] = h;
}

void AudioEngine::keepHeldFrom(const Program* p, HeldNote& n) {
  if (!n.hasProps) return;  // (nothing in it points into the Program)
  int at = -1;
  for (int k = 0; k < static_cast<int>(heldFrom_.size()); ++k) {
    const Program* q = heldFrom_[static_cast<size_t>(k)].load(std::memory_order_relaxed);
    if (q == p) {
      at = k;
      break;
    }
    if (!q && at < 0) at = k;
  }
  if (at < 0) {  // (does not happen: see heldFrom_)
    n.hasProps = false;
    return;
  }
  heldFrom_[static_cast<size_t>(at)].store(p);  // before this block's running_.store(nullptr): see collectGarbage
  heldFromUsed_ = true;
  n.from = at;
}

// At the end of a block: the notes it delivered have started, and what their instruments need later they copied.
void AudioEngine::releaseHeldFrom() {
  if (!heldFromUsed_) return;
  heldFromUsed_ = false;
  for (int k = 0; k < static_cast<int>(heldFrom_.size()); ++k) {
    std::atomic<const Program*>& h = heldFrom_[static_cast<size_t>(k)];
    if (!h.load(std::memory_order_relaxed)) continue;
    bool used = false;
    for (int i = 0; i < heldCount_ && !used; ++i) used = held_[i].from == k;
    if (used) heldFromUsed_ = true;
    else h.store(nullptr);
  }
}

void AudioEngine::releaseHeld(ObjectId ch, uint32_t id) {
  for (int k = 0; k < heldCount_; ++k)
    if (held_[k].ch == ch && held_[k].id == id && held_[k].live) held_[k].released = true;
}

void AudioEngine::deliverHeld(const Program* p) {
  // Short notes whose key came up before their instrument loaded end a moment after they start.
  for (int k = 0; k < heldOffCount_;) {
    if (absClock_ < heldOffs_[k].due) {
      ++k;
      continue;
    }
    if (p) {
      const int ci = p->channelIndex(heldOffs_[k].ch);
      if (ci >= 0) liveOff(p, p->channels[static_cast<size_t>(ci)], heldOffs_[k].id);
    }
    heldOffs_[k] = heldOffs_[--heldOffCount_];
  }
  if (p == heldProg_ || heldCount_ == 0) {
    heldProg_ = p;
    return;
  }
  heldProg_ = p;
  if (!p) return;
  const int64_t maxAge = static_cast<int64_t>(sr_ * 2.0);  // waited longer than 2 s: too late to play
  int keep = 0;
  for (int k = 0; k < heldCount_; ++k) {
    const HeldNote& n = held_[k];
    const int ci = p->channelIndex(n.ch);
    if (ci < 0) continue;  // the channel is gone
    const ProgChannel& ch = p->channels[static_cast<size_t>(ci)];
    if (ch.unloaded || !ch.rt || !ch.rt->gen) {  // not loaded yet: keep waiting
      if (absClock_ - n.at < maxAge || (n.live && !n.released)) held_[keep++] = n;
      continue;
    }
    if (absClock_ - n.at >= maxAge && (!n.live || n.released)) continue;
    if (n.live) {
      liveOn(p, ch, n.id, n.pitch, n.velocity, n.color);
      if (n.released && heldOffCount_ < kMaxHeld) heldOffs_[heldOffCount_++] = {n.ch, n.id, absClock_ + static_cast<int64_t>(sr_ * 0.15)};
    } else {
      ChannelRuntime* rt = ch.rt.get();
      if (rt->pendingCount >= kMaxPendingNotes) continue;
      // K-144: a slide that came while it waited: the rest of it glides, or the note starts where
      // the slide took it (instruments that cannot glide start there too).
      Generator* g = rt->gen.get();
      const int64_t left = n.slideTo >= 0 ? n.slideEnd - absClock_ : 0;
      const bool glideOn = n.slideTo >= 0 && left > 0 && g->supportsGlide();
      sendOn(ch, n.id, n.slideTo >= 0 && !glideOn ? n.slideTo : n.pitch, n.velocity, 0, n.color, n.hasProps ? &n.props : nullptr);
      if (glideOn) g->glide(n.id, n.slideTo + ch.pitchOffset, static_cast<double>(left) / sr_, 0);
      // GitHub #87: a 0% note starts silenced; the velocity glide a slide began goes on (or is done).
      if (n.silenced) g->glideVelocity(n.id, 0.0f, 0.0, 0);
      if (n.slideVel >= 0) {
        const int64_t velLeft = n.slideVelEnd - absClock_;
        g->glideVelocity(n.id, n.slideVel, velLeft > 0 ? static_cast<double>(velLeft) / sr_ : 0.0, 0);
      }
      rt->pending[rt->pendingCount++] = n.pd;  // it ends where the song ends it
    }
    heldDelivered_.fetch_add(1, std::memory_order_relaxed);
  }
  heldCount_ = keep;
}

// K-25: bend lines. Every sounding note that has one glides, over this block's part of the note,
// along its line. Instruments that tune each note (built-ins, hosted plugins with note tuning)
// follow per note; the others get channel pitch bend on the note's MIDI channel, scaled by their
// bend range: overlapping bent notes on one MIDI channel share it (the newest note's line wins),
// and it is centred again once no bent note sounds there.
// K-29: played as drawn: a straight glide is one ramp to the block's end, a curved one ramps in
// pieces of at most `curvePiece` samples (64 in a 512-sample block), a point inside the block (a
// corner) ends a ramp exactly there and a step jumps on its own sample (not a block early). The
// channel bend is sent every `chanPiece` samples with the line's value half way through the piece.
void AudioEngine::applyBends(const Program* p, int from, int to) {
  if (to <= from) return;
  const int curvePiece = std::max(64, (to - from + 7) / 8), chanPiece = curvePiece;
  const int64_t b0 = absClock_ + from, b1 = absClock_ + to;
  auto tickOf = [&](double off) { return tickAt(p, anchorTick_, static_cast<double>(clock_) + (off - from)); };
  auto offOf = [&](double tick) { return from + static_cast<int>(sampleAt(p, anchorTick_, tick) - clock_); };
  // K-262: a note's vibrato `t` ticks after its start (semitones), in seconds through the tempo map;
  // synced rates follow the tempo at the note's start.
  constexpr int kVibPiece = 64;
  auto vibAt = [&](const ChannelRuntime::BendSlot& sl, double on, double t) {
    if (!sl.vib.active()) return 0.0;
    const auto& cm = clockMap(p);
    const double ts = cm.samplesBetween(on, on + std::max(0.0, t), sr_) / sr_, len = cm.samplesBetween(on, on + sl.len, sr_) / sr_;
    const double beat = 60.0 / std::max(1.0, cm.bpmAt(on));
    return vib::value(sl.vib, ts, len, beat);
  };
  for (const ProgChannel& ch : p->channels) {
    ChannelRuntime* rt = ch.rt.get();
    if (!rt || !rt->gen) continue;
    bool chain = false;
    for (const auto& nf : ch.noteFx) chain = chain || nf.rt != nullptr;
    if (chain) continue;
    Generator* gen = rt->gen.get();
    // K-144: the notes' pressure and timbre lanes, in pieces of curvePiece samples (built-in
    // instruments; hosted plugins keep their own MPE input).
    if (!isHostedType(ch.plugin.type))
      for (int i = 0; i < rt->pendingCount; ++i) {
        ChannelRuntime::Pending& pd = rt->pending[i];
        for (int d = 0; d < 2; ++d) {
          if (pd.exprSlot[d] < 0) continue;
          ChannelRuntime::BendSlot& sl = rt->exprSlots[d][pd.exprSlot[d]];
          if (sl.id != pd.id) {
            pd.exprSlot[d] = -1;
            continue;
          }
          const int64_t s0 = std::max(pd.at, b0);
          for (int off = static_cast<int>(s0 - absClock_); off < to; off += curvePiece) {
            const double v = bend::value(sl.pts, sl.count, std::max(0.0, tickOf(off) - pd.on));
            if (std::fabs(v - sl.sent) < 1e-4) continue;
            sl.sent = v;
            gen->expr(pd.id, d == 0 ? ExprDim::Pressure : ExprDim::Timbre, static_cast<float>(d == 0 ? v : 0.5 + v), off);
          }
        }
      }
    const bool glides = gen->supportsGlide();
    if (glides) {
      for (int i = 0; i < rt->pendingCount; ++i) {
        ChannelRuntime::Pending& pd = rt->pending[i];
        if (pd.bendSlot < 0) continue;
        ChannelRuntime::BendSlot& sl = rt->bendSlots[pd.bendSlot];
        if (sl.id != pd.id) {
          pd.bendSlot = -1;
          continue;
        }
        const int64_t s0 = std::max(pd.bendFrom, b0);
        if (s0 >= b1) continue;  // a porta glide still running
        int off = static_cast<int>(s0 - absClock_);
        if (sl.vib.active()) {  // K-262: the line plus the vibrato, glided in pieces of kVibPiece samples
          for (; off < to; off += kVibPiece) {
            const int end = std::min(to, off + kVibPiece);
            const double tz = tickOf(end) - pd.on;
            const double v = bend::value(sl.pts, sl.count, tz) + vibAt(sl, pd.on, tz);
            if (std::fabs(v - sl.sent) > 1e-6) {
              gen->glide(pd.id, pd.pitch + v + ch.pitchOffset, static_cast<double>(end - off) / sr_, off);
              sl.sent = v;
            }
          }
          continue;
        }
        for (int guard = 0; off < to && guard < 96; ++guard) {
          const double ta = tickOf(off) - pd.on, va = bend::value(sl.pts, sl.count, ta);
          if (std::fabs(va - sl.sent) > 0.01) {  // the line jumped (a step passed): at once, on this sample
            gen->glide(pd.id, pd.pitch + va + ch.pitchOffset, 1.0 / sr_, off);
            sl.sent = va;
            ++off;
            continue;
          }
          double tz = tickOf(to) - pd.on;
          int end = to;
          int k = 0;  // the segment the piece starts in (the glide into point k)
          while (k < sl.count && sl.pts[k].tick <= ta) ++k;
          bool step = false;
          if (k < sl.count && sl.pts[k].tick <= tz) {  // its point is in this block: the piece ends there
            step = sl.pts[k].curve == bend::Step;
            const int e = gl::clampSafe(offOf(sl.pts[k].tick + pd.on), off + 1, to);
            if (e < to || step) end = e, tz = sl.pts[k].tick;
          }
          if (!step && k < sl.count && bend::curved(sl.pts[k]) && end - off > curvePiece) end = off + curvePiece, tz = tickOf(end) - pd.on;
          // A step holds up to its point (the jump follows on the next piece's first sample).
          const double v = step ? (k > 0 ? sl.pts[k - 1].semis : 0.0) : bend::value(sl.pts, sl.count, tz);
          if (std::fabs(v - sl.sent) > 1e-5) {
            gen->glide(pd.id, pd.pitch + v + ch.pitchOffset, static_cast<double>(end - off) / sr_, off);
            sl.sent = v;
          }
          off = end;
        }
      }
      continue;
    }
    // Channel pitch bend: each MIDI channel follows its newest bent note.
    const float range = std::max(0.5f, gen->noteBendRange());
    int piece = chanPiece;  // K-262: notes with vibrato update every kVibPiece samples
    for (int i = 0; i < rt->pendingCount && piece > kVibPiece; ++i) {
      const int k = rt->pending[i].bendSlot;
      if (k >= 0 && rt->bendSlots[k].id == rt->pending[i].id && rt->bendSlots[k].vib.active()) piece = kVibPiece;
    }
    for (int off = from; off < to; off += piece) {
      const int end = std::min(to, off + piece);
      const double tm = tickOf(0.5 * (off + end));
      float want[16] = {};
      int64_t newest[16];
      for (auto& v : newest) v = -1;
      for (int i = 0; i < rt->pendingCount; ++i) {
        ChannelRuntime::Pending& pd = rt->pending[i];
        if (pd.bendSlot < 0) continue;
        ChannelRuntime::BendSlot& sl = rt->bendSlots[pd.bendSlot];
        if (sl.id != pd.id) {
          pd.bendSlot = -1;
          continue;
        }
        if (pd.bendFrom >= absClock_ + end) continue;  // not started yet in this block, or a porta glide still running
        if (pd.at > newest[pd.color & 15]) {
          newest[pd.color & 15] = pd.at;
          const double t = std::max(0.0, tm - pd.on);
          want[pd.color & 15] = static_cast<float>(bend::value(sl.pts, sl.count, t) + vibAt(sl, pd.on, t));
        }
      }
      for (int c = 0; c < 16; ++c) {
        if (std::fabs(want[c] - rt->chanBend[c]) < 1e-4f) continue;
        rt->chanBend[c] = want[c];
        const int v14 = std::clamp(8192 + static_cast<int>(std::lround(want[c] / range * 8192.0f)), 0, 16383);
        gen->midi(static_cast<uint8_t>(0xE0 | c), static_cast<uint8_t>(v14 & 0x7F), static_cast<uint8_t>(v14 >> 7), off);
      }
    }
  }
}

void AudioEngine::sendOff(const ProgChannel& ch, uint32_t id, int offset) {
  if (!ch.rt || !ch.rt->gen) return;
  bool chain = false;
  for (const auto& nf : ch.noteFx) chain = chain || nf.rt != nullptr;
  if (!chain) {
    ch.rt->gen->noteOff(id, offset);
    ch.rt->keys.off(id);  // J-77
    addGone(*ch.rt, id);  // K-165: its sound may ring on (one-shot, release): cuts still reach it
    return;
  }
  NoteMsg m;
  m.kind = NoteMsg::Off;
  m.offset = offset;
  m.id = id;
  ch.rt->inbox.push(m);
}

void AudioEngine::releaseAll(const Program* p, int offset, bool hard) {
  // K-674: song notes that still wait for their instrument end here too: they would start with playback stopped or elsewhere.
  int keep = 0;
  for (int k = 0; k < heldCount_; ++k)
    if (held_[k].live) held_[keep++] = held_[k];
  heldCount_ = keep;
  for (const auto& c : p->channels) {
    if (!c.rt) continue;
    if (c.rt->gen)
      for (int i = 0; i < c.rt->pendingCount; ++i) sendOff(c, c.rt->pending[i].id, offset);
    c.rt->pendingCount = 0;
    for (int m = 0; m < 16; ++m)  // K-25: channel pitch bend left by bent notes: centred
      if (c.rt->chanBend[m] != 0.0f) {
        c.rt->chanBend[m] = 0.0f;
        if (c.rt->gen) c.rt->gen->midi(static_cast<uint8_t>(0xE0 | m), 0, 64, offset);
      }
    if (hard) c.rt->keys.clear();
    if (hard && !c.noteFx.empty() && c.rt->gen) {
      NoteMsg m;
      m.kind = NoteMsg::AllOff;
      m.offset = offset;
      c.rt->inbox.push(m);
    }
  }
  releasePedals(p, offset, hard);  // notes the sustain pedal held end too
  ccAgain_ = true;
}

void AudioEngine::drain(const Program* p) {
  size_t t = qTail_.load(std::memory_order_relaxed);
  size_t h = qHead_.load(std::memory_order_acquire);
  if (p) rehomeLive(p);  // K-94: before anything of this block reads it
  if (p) {  // grid2-1118: the Clips Arrangement moved (a scene inserted or deleted): the transport moves with it
    if (p->originEpoch != 0 && p->originEpoch == originEpoch_ && p->liveOrigin != originTick_ && tMode_ == PlayMode::Song &&
        sessionOver_.load(std::memory_order_relaxed) && !hostFollow_) {
      shiftTransport(static_cast<double>(p->liveOrigin - originTick_));
    }
    originEpoch_ = p->originEpoch;
    originTick_ = p->liveOrigin;
    // grid2-1118: the song's tempo is the scene's now (the app wrote it): the song's map takes over.
    if (sceneBpm_ > 0 && p->tempoMap.constant() && std::fabs(p->tempo - sceneBpm_) < 1e-9) {
      sceneBpm_ = 0;
    }
  }
  if (p) {  // 0.7.9: sync live modulated tempo map before re-anchoring (zero allocation)
    if (p->tempoLinked && p->modTempo > 0.0 && std::isfinite(p->modTempo)) {
      const double bpm = std::clamp(p->modTempo, 10.0, 522.0);
      if (bpm != modTempoBpm_ || modTempoMap_.ppq() != std::max(1, p->ppq)) {
        modTempoBpm_ = bpm;
        modTempoMap_.setConstant(bpm, p->ppq);
      }
    } else {
      modTempoBpm_ = 0.0;
    }
    // a new tempo map (tempo edit, tempo automation, live tempo link): continue from the current position
    uint64_t sig = clockMap(p).signature();
    if (sig != lastMapSig_ && lastMapSig_ != 0 && clock_ != 0) {
      anchorTick_ = curTick_;
      clock_ = 0;
    }
    lastMapSig_ = sig;
  }
  auto here = [&]() { return p ? tickAt(p, anchorTick_, static_cast<double>(clock_)) : anchorTick_; };
  while (t != h) {
    const Cmd c = queue_[t % kQueue];
    if (c.seq != 0) rtPosSeq_ = c.seq;  // K-529: a position the UI set, applied from this block on
    ++t;
    switch (c.kind) {
      case Cmd::Play:
        heardRun_ = static_cast<uint32_t>(c.pitch);  // K-226: what is rendered from now on is this request's playback
        if (!tPlaying_) {
          startTick_ = here();
          ccAgain_ = true;
          {  // K-123 pre-roll: from before the punch in
            double pa = 0, pb = 0;
            const double pre = preRoll_.load(std::memory_order_relaxed);
            if (pre > 0 && rollPunch(pa, pb)) startTick_ = std::max(0.0, pa - pre);
          }
          anchorTick_ = startTick_;
          clock_ = 0;
          tPlaying_ = true;
          countInLeft_ = 0;
          if (c.tick2 > 0 && p) {  // count-in: clicks while the transport waits
            countInTotal_ = std::max<int64_t>(1, static_cast<int64_t>(p->flatMap.samplesBetween(0, c.tick2, sr_)));
            // K-179: the count-in clicks the meter in effect where playback starts.
            Tick ciBeat = std::max<Tick>(1, p->beatTicks), ciBar = std::max<Tick>(1, p->barTicks);
            if (tMode_ != PlayMode::Pattern) {  // K-193: live mode too
              const MeterSeg& g = p->meter.segAt(static_cast<Tick>(std::max(0.0, startTick_)));
              ciBeat = g.beat, ciBar = g.bar;
            } else if (const ProgPattern* cp = tMode_ == PlayMode::Pattern ? p->pattern(tPattern_) : nullptr) {
              ciBeat = cp->beat, ciBar = cp->bar;
            }
            countInBeats_ = static_cast<int>(std::max<Tick>(1, ciBar / ciBeat));
            countInGroup_ = meterGroup(countInBeats_, static_cast<int>(static_cast<Tick>(p->ppq) * 4 / ciBeat));
            countInBeat_ = std::max<int64_t>(1, static_cast<int64_t>(p->flatMap.samplesBetween(0, static_cast<double>(ciBeat), sr_)));
            countInLeft_ = countInTotal_;
            countInTps_ = c.tick2 * sr_ / static_cast<double>(countInTotal_);
          }
          countingIn_.store(countInLeft_ > 0);
        }
        break;
      case Cmd::Stop:
        pendJump_ = false;
        jumpPendingUi_.store(false);
        countInLeft_ = 0;
        countingIn_.store(false);
        if (p) releaseAll(p, 0, true);
        clearLive();
        tPlaying_ = false;
        if (pvSynced_ && pvStopOnTransportStop_) {
          pvCut(nullptr, nullptr, 0);
          stopPreviewRt();
        }
        landAt(c.tick);  // J-49: the seek position (0 by default); past a selection stays past it (J-40)
        break;
      case Cmd::Pause:
        countInLeft_ = 0;
        countingIn_.store(false);
        if (p) releaseAll(p, 0, true);
        anchorTick_ = here();
        clock_ = 0;
        tPlaying_ = false;
        if (pvSynced_ && pvStopOnTransportStop_) {
          pvCut(nullptr, nullptr, 0);
          stopPreviewRt();
        }
        break;
      case Cmd::Mode:
        if (p) releaseAll(p, 0);
        tMode_ = c.value > 1.5f ? PlayMode::Live : c.value > 0.5f ? PlayMode::Song : PlayMode::Pattern;
        clearLive();
        std::fill(std::begin(arrOff_), std::end(arrOff_), uint8_t{0});  // grid-1118
        publishArrangementOff();
        anchorTick_ = 0;
        clock_ = 0;
        pastLoop_ = false;
        break;
      case Cmd::Pattern:
        if (tPattern_ != c.id && p && tMode_ == PlayMode::Pattern) releaseAll(p, 0);
        tPattern_ = c.id;
        break;
      case Cmd::Position:
        if (p) releaseAll(p, 0);
        landAt(c.tick);
        pendJump_ = false;
        jumpPendingUi_.store(false);
        break;
      case Cmd::Jump:  // J-31: quantized song position jump
        if (!tPlaying_ || c.tick2 <= 0 || !p) {
          if (p) releaseAll(p, 0);
          landAt(c.tick);
          pendJump_ = false;
          jumpPendingUi_.store(false);
        } else {
          const double cur = here();
          pendJumpAt_ = std::ceil(cur / c.tick2 - 1e-9) * c.tick2;
          if (pendJumpAt_ < cur) pendJumpAt_ += c.tick2;
          if (tMode_ == PlayMode::Song && !p->meter.constant()) {  // K-179: beats and bars of the meter map
            const MeterMap& mm = p->meter;
            const Tick g = static_cast<Tick>(c.tick2), ct = static_cast<Tick>(std::ceil(cur - 1e-9));
            const JumpLevel lv = g == p->beatTicks ? JumpLevel::Beat : g % std::max<Tick>(1, p->barTicks) == 0 ? JumpLevel::Bars : JumpLevel::Ticks;
            if (lv == JumpLevel::Beat) {
              pendJumpAt_ = static_cast<double>(mm.beatStartAt(ct) == ct ? ct : mm.nextBeat(ct));
            } else if (lv == JumpLevel::Bars) {
              const int64_t k = std::max<int64_t>(1, g / std::max<Tick>(1, p->barTicks));
              int64_t b = mm.barIndex(ct);
              if (mm.barStart(b) < ct) ++b;
              b = (b + k - 1) / k * k;
              pendJumpAt_ = static_cast<double>(mm.barStart(b));
            }
          }
          pendJumpTo_ = c.tick;
          pendJump_ = true;
          jumpPendingUi_.store(true);
        }
        break;
      case Cmd::Loop: tLoop_ = c.value > 0.5f; break;
      case Cmd::LoopRange: {
        loopA_ = c.tick;
        loopB_ = c.tick2;
        const double at = here();
        pastLoop_ = tMode_ == PlayMode::Song && loopB_ > loopA_ && at >= loopB_ && pastLoop_;  // stays past a moved selection
        break;
      }
      case Cmd::Preview: {
        pvCut(nullptr, nullptr, 0);  // K-627: what sounded fades out
        if (!c.sample || c.sample->frames() == 0) {
          stopPreviewRt();
          break;
        }
        pvReset();
        pvSample_ = c.sample;
        const double len = static_cast<double>(pvSample_->frames());
        pvLoop_ = c.tick;
        pvSynced_ = c.pvOpt.synced && c.pvOpt.sampleBpm > 0.0 && pvSample_->sampleRate > 0.0;
        if (pvSynced_) pvBeats_ = previewBeats(len, pvSample_->sampleRate, c.pvOpt.sampleBpm, p ? std::max(1.0, clockMap(p).bpmAt(here())) : c.pvOpt.sampleBpm,
                                                 c.pvOpt.loopBeats);
        pvPitchSt_.store(static_cast<float>(std::clamp(c.pvOpt.pitchSemitones, -24.0, 24.0)), std::memory_order_relaxed);
        pvSpeedMult_.store(static_cast<float>(std::clamp(c.pvOpt.speedMult, 0.25, 4.0)), std::memory_order_relaxed);
        pvQuant_.store(std::clamp(static_cast<int>(c.pvOpt.quant), 0, static_cast<int>(PreviewQuant::Count) - 1), std::memory_order_relaxed);
        pvStopOnTransportStop_ = pvSynced_ && tPlaying_;
        if (pvSynced_) pvLoop_ = 0.0;
        const double at = c.pvOpt.startNorm < 0.0 ? 0.0 : std::clamp(c.pvOpt.startNorm, 0.0, 0.9999) * len;
        if (pvSynced_ && tPlaying_) {
          pvPendingLaunch_ = true;
          pvJump_ = c.pvOpt.startNorm >= 0.0;
          pvJumpFrame_ = at, pvJumpExact_ = c.pvOpt.exact;
          pvPendingUi_.store(true, std::memory_order_relaxed);
          pvNormPos_.store(0.0f, std::memory_order_relaxed);
        } else {
          pvPos_ = at;
          if (at > 0.0) pvFadeIn_ = -1;
          pvPendingUi_.store(false, std::memory_order_relaxed);
          pvNormPos_.store(static_cast<float>(at / len), std::memory_order_relaxed);
        }
        previewing_.store(true, std::memory_order_relaxed);
        break;
      }
      case Cmd::PreviewJump: {  // K-627
        if (!pvSample_) break;
        if (c.tick < 0.0) {
          pvJump_ = false;
          break;
        }
        const double len = static_cast<double>(pvSample_->frames()), at = std::min(c.tick, len - 1.0);
        if (pvSynced_ && tPlaying_) {
          pvJump_ = true;
          pvJumpFrame_ = at, pvJumpExact_ = c.value > 0.5f;
          pvWaitAll_ = 0.0;
          break;
        }
        if (pvStretchActive_) {  // the other voice needs a moment; the sound goes on meanwhile
          pvSoon_ = std::max(1, static_cast<int>(sr_ * kPvSoon));
          pvSoonFrame_ = at;
          break;
        }
        pvCut(nullptr, nullptr, 0);
        pvPos_ = at;
        pvNormPos_.store(static_cast<float>(at / len), std::memory_order_relaxed);
        break;
      }
      case Cmd::NoteOn:
      case Cmd::NoteOff: {
        if (!p) break;
        int ci = p->channelIndex(c.id);
        if (ci < 0) break;
        const ProgChannel& ch = p->channels[static_cast<size_t>(ci)];
        if (!ch.rt || (!ch.rt->gen && ch.layer.empty())) break;
        uint32_t id = kLiveNoteBit | static_cast<uint32_t>(c.pitch & 0x7F);
        const int16_t key = static_cast<int16_t>(c.pitch & 0x7F);
        int k = 0;
        while (k < liveKeyCount_ && !(liveKeys_[k].ch == c.id && liveKeys_[k].pitch == key)) ++k;
        if (c.kind == Cmd::NoteOn) {
          liveOn(p, ch, id, static_cast<float>(c.pitch), c.value, 0);
          const OwnPlay own = static_cast<OwnPlay>(static_cast<int>(c.tick2));  // J-112 (ownNoteOn)
          if (k == liveKeyCount_ && liveKeyCount_ < kMaxLiveKeys) liveKeys_[liveKeyCount_++] = {c.id, key, own};
          else if (k < liveKeyCount_) liveKeys_[k].own = own;  // (pressed again: the newest press says whose it is)
        } else {
          liveOff(p, ch, id);
          if (k < liveKeyCount_) liveKeys_[k] = liveKeys_[--liveKeyCount_];
        }
        liveHeldUi_.store(liveKeyCount_, std::memory_order_relaxed);
        break;
      }
      case Cmd::ReleaseAll:
        if (p) releaseEverything(p);
        break;
      case Cmd::ReleaseLive:
        if (p) releaseLive(p);
        break;
      case Cmd::StopOwn:
        if (p) stopOwn(p);
        ownPlay_.store(0, std::memory_order_relaxed);  // (republished after this block)
        ownStopDone_.store(static_cast<uint32_t>(c.pitch), std::memory_order_release);
        break;
      case Cmd::BackToArrangement:  // grid-1118: launched clips stop now, the arrangement plays again
        if (c.pitch < 0) {
          clearLive();
          std::fill(std::begin(arrOff_), std::end(arrOff_), uint8_t{0});
        } else if (c.pitch < kMaxPlaylistTracks) {
          liveTracks_[c.pitch] = LiveTrack{};
          liveActiveUi_[c.pitch].store(kNoId, std::memory_order_relaxed);
          liveQueuedUi_[c.pitch].store(kNoId, std::memory_order_relaxed);
          arrOff_[c.pitch] = 0;
        }
        publishArrangementOff();
        break;
      case Cmd::Launch:
      case Cmd::Release:
      case Cmd::LiveStop:
      case Cmd::LiveStopAll:
      case Cmd::LaunchScene:
        if (p) {
          if ((c.kind == Cmd::Launch || c.kind == Cmd::LaunchScene) && !tPlaying_) {  // a launch starts the transport
            startTick_ = here();
            anchorTick_ = startTick_;
            clock_ = 0;
            tPlaying_ = true;
          }
          liveCommand(p, c);
        }
        break;
      case Cmd::Panic:
        if (c.value > 0.5f)
          beginPanic();
        else
          killEverything(p);
        break;
    }
  }
  qTail_.store(t, std::memory_order_release);
}

void AudioEngine::dispatch(const Program* p, int from, int to) {
  const int len = to - from;
  if (len <= 0) return;
  auto sampleOf = [&](double tick) { return sampleAt(p, anchorTick_, tick); };
  const int64_t c0 = clock_, c1 = clock_ + len;
  const double tLo = tickAt(p, anchorTick_, static_cast<double>(c0 - 1));
  const double tHi = tickAt(p, anchorTick_, static_cast<double>(c1)) + 1.0;
  const ProgPattern* pat = tMode_ == PlayMode::Pattern ? p->pattern(tPattern_) : nullptr;
  if (liveOn()) dispatchLive(p, from, to);  // launched clips (note-offs below)
  const bool overSong = tMode_ == PlayMode::Song && sessionOver_.load(std::memory_order_relaxed);  // grid-1118
  // Live swing (an internal link on the song's swing): the amount the previous block placed notes
  // with, when this block follows it on the same timeline (< 0: none, notes are placed as compiled).
  const bool swingLive = p->swingLinked && p->liveGroove.active;
  const float swingPrev = swingLive && swingSeenEnd_ == c0 && swingSeenAnchor_ == anchorTick_ ? swingSeen_ : -1.0f;
  if (swingLive) swingSeen_ = p->modSwing, swingSeenEnd_ = c1, swingSeenAnchor_ = anchorTick_;

  // J-30: notes start in time order across all channels (then channel order),
  // and note-offs due before a start are sent before it. Handling channel by
  // channel made the result depend on where block boundaries fall (cut
  // groups, mono / polyphony limits saw notes that had already ended).
  int nStarts = 0;
  for (size_t ci = 0; ci < p->channels.size(); ++ci) {
    const ProgChannel& ch = p->channels[ci];
    ChannelRuntime* rt = ch.rt.get();
    if (!rt || !rt->gen) continue;
    const std::vector<NoteEv>* evs = nullptr;
    if (tMode_ == PlayMode::Live)
      evs = nullptr;
    else if (tMode_ == PlayMode::Song)
      evs = &ch.song;
    else if (pat && ci < pat->perChannel.size())
      evs = &pat->perChannel[ci];
    if (tMode_ == PlayMode::Song && !ch.audio.empty()) {  // J-165: audio clip starts (note triggers)
      auto ac = std::lower_bound(ch.audio.begin(), ch.audio.end(), static_cast<Tick>(std::floor(tLo)),
                                 [](const ProgAudioClip& c, Tick t) { return c.start < t; });
      for (; ac != ch.audio.end() && static_cast<double>(ac->start) <= tHi; ++ac) {
        const int64_t s = sampleOf(static_cast<double>(ac->start));
        if (s >= c0 && s < c1) hits_.add(ch.id, from + static_cast<int>(s - c0), 0, -1, NoteHitBus::ClipStart);
      }
    }
    if (!evs || evs->empty()) continue;
    const double swingMargin = (p->swingLinked && p->liveGroove.active) ? p->liveGroove.cell : 0.0;
    auto it = std::lower_bound(evs->begin(), evs->end(), static_cast<Tick>(std::floor(tLo - swingMargin)),
                               [](const NoteEv& e, Tick t) { return e.on < t; });
    for (; it != evs->end() && static_cast<double>(it->on) <= tHi + swingMargin; ++it) {
      int64_t s = sampleOf(liveNoteOnTick(p, ch, *it));
      if (swingPrev >= 0.0f && (it->flags & kNoteSwingTiming)) {
        // Live swing moves between blocks: a note belongs to the first block that reaches it. Placed
        // with the previous block's swing it was due before this block: it has started already.
        // Placed with this block's it is due before it: it starts now (never dropped, never twice).
        if (sampleOf(liveNoteOnTick(p, ch, *it, swingPrev)) < c0) continue;
        s = std::max(s, c0);
      }
      if (s < c0 || s >= c1) continue;
      if (overSong && it->track >= 0 && it->track < kMaxPlaylistTracks && arrOff_[it->track]) continue;  // grid-1118: the clip grid has the track
      if (nStarts >= kMaxBlockStarts) break;
      starts_[static_cast<size_t>(nStarts++)] = {s, static_cast<int>(ci), &*it};
    }
  }
  std::sort(starts_.begin(), starts_.begin() + nStarts, [](const BlockStart& a, const BlockStart& b) {
    return a.at != b.at ? a.at < b.at : (a.ch != b.ch ? a.ch < b.ch : a.ev < b.ev);
  });
  // Note-offs due before clock sample `lim` (notes started just now included).
  auto offsBefore = [&](int64_t lim) {
    for (const ProgChannel& ch : p->channels) {
      ChannelRuntime* rt = ch.rt.get();
      if (!rt || !rt->gen) continue;
      for (int i = 0; i < rt->pendingCount;) {
        int64_t s = sampleOf(rt->pending[i].off);
        if (s < lim) {
          int off = s < c0 ? from : from + static_cast<int>(s - c0);
          if (!holdForPedal(ch, rt->pending[i].id)) sendOff(ch, rt->pending[i].id, off);
          rt->pending[i] = rt->pending[--rt->pendingCount];
        } else {
          ++i;
        }
      }
    }
  };
  for (int k = 0; k < nStarts; ++k) {
    const BlockStart& b = starts_[static_cast<size_t>(k)];
    if (k == 0 || starts_[static_cast<size_t>(k - 1)].at != b.at) offsBefore(b.at);
    const ProgChannel& ch = p->channels[static_cast<size_t>(b.ch)];
    if (ch.rt->pendingCount >= kMaxPendingNotes) continue;
    startNote(p, ch, *b.ev, from + static_cast<int>(b.at - c0), absClock_ + from + (b.at - c0),
              sr_ * 60.0 / (clockMap(p).bpmAt(static_cast<double>(b.ev->on)) * p->ppq));  // local tempo (tempo map)
  }
  offsBefore(c1);
  applyBends(p, from, to);  // K-25
  if (tMode_ == PlayMode::Song || tMode_ == PlayMode::Pattern) announceAhead(p, from, c0, c1, pat);
}

void AudioEngine::announceAhead(const Program* p, int from, int64_t c0, int64_t c1, const ProgPattern* pat) {
  // Up to the loop end in this pass and, when the transport loops (and no
  // jump is pending), on from the loop start after the wrap. A marker or a
  // seek can still move playback: notes announced for frames that then play
  // something else are never started and the instrument lets them go.
  const int64_t endS = tLoop_ ? sampleAt(p, anchorTick_, transportEnd(p)) : std::numeric_limits<int64_t>::max();
  for (size_t ci = 0; ci < p->channels.size(); ++ci) {
    const ProgChannel& ch = p->channels[ci];
    ChannelRuntime* rt = ch.rt.get();
    if (!rt || !rt->gen || !rt->gen->wantsNoteLookahead()) continue;
    bool chain = false;
    for (const auto& nf : ch.noteFx) chain = chain || nf.rt != nullptr;
    if (chain) continue;  // (note processors change the notes it is given)
    const std::vector<NoteEv>* evs = tMode_ == PlayMode::Song ? &ch.song : pat && ci < pat->perChannel.size() ? &pat->perChannel[ci] : nullptr;
    if (!evs || evs->empty()) continue;
    const auto ahead = static_cast<int64_t>(std::llround(rt->gen->noteLookaheadSec() * sr_));  // (K-603: each instrument its own)
    // K-603: an instrument with a look-ahead of its own lets the coming notes be heard before they start, so it is told exactly:
    // up to a jump that waits and on from where it lands, without the tracks the clip grid has, and with live swing.
    const bool exact = rt->gen->noteLookaheadSec() != Generator::kNoteLookaheadSec;
    int64_t turnS = endS;
    double ls = 0.0;
    bool wraps = tLoop_ && !pendJump_ && c1 + ahead > endS && endS >= c1 && !(exact && stopsAtEnd());
    const int64_t last = exact ? nothingAfter_ - absClock_ : std::numeric_limits<int64_t>::max();  // counted from this block's start
    if (wraps) ls = loopStart(p);
    if (exact && pendJump_) {
      const int64_t js = sampleAt(p, anchorTick_, pendJumpAt_);
      turnS = std::min(endS, std::max(js, c1)), ls = pendJumpTo_, wraps = c1 + ahead > turnS;
    }
    const int64_t hi1 = std::min(c1 + ahead, turnS);
    const bool gridOver = exact && tMode_ == PlayMode::Song && sessionOver_.load(std::memory_order_relaxed);
    const double margin = exact && p->swingLinked && p->liveGroove.active ? p->liveGroove.cell : 0.0;
    // Notes starting on samples [lo, hi) counted from `anchor` (clock 0 there), `base` frames ahead of sample 0.
    auto scan = [&](double anchor, int64_t lo, int64_t hi, int64_t base) {
      if (hi <= lo) return;
      const double tLo = tickAt(p, anchor, static_cast<double>(lo - 1)), tHi = tickAt(p, anchor, static_cast<double>(hi)) + 1.0;
      auto it = std::lower_bound(evs->begin(), evs->end(), static_cast<Tick>(std::floor(tLo - margin)), [](const NoteEv& e, Tick t) { return e.on < t; });
      for (; it != evs->end() && static_cast<double>(it->on) <= tHi + margin; ++it) {
        if (it->flags & kNoteSlide) continue;
        if (gridOver && it->track >= 0 && it->track < kMaxPlaylistTracks && arrOff_[it->track]) continue;
        const int64_t s = sampleAt(p, anchor, exact ? liveNoteOnTick(p, ch, *it) : noteOnTick(*it));
        if (s >= lo && s < hi && base + s < last) rt->gen->noteAheadEx(it->pitch + ch.pitchOffset, base + s, base + sampleAt(p, anchor, noteOffTick(*it)), it->velocity, it->props);
      }
    };
    scan(anchorTick_, exact ? c0 : c1, hi1, from - c0);  // (`exact`: those that start now as well: it learns where they end)
    if (wraps) scan(ls, 0, c1 + ahead - turnS, from + (turnS - c0));
  }
}

void AudioEngine::processBlock(const Program* p, float* L, float* R, int n) {
  bedQuiet_ = true;  // K-480 (set where the Master's bus is read)
  std::memset(L, 0, sizeof(float) * static_cast<size_t>(n));
  std::memset(R, 0, sizeof(float) * static_cast<size_t>(n));
  readDeviceInput(n);
  trimInputs(p, n);  // K-123
  if (!p) {
    if (panicLeft_ > 0) killEverything(nullptr);
    publishOwn(nullptr);
    return;
  }
  startOnInput(p, n);  // K-123 (0.7.7): start on the first sound

  // --- transport & sequencing ---
  const double blockTick = tickAt(p, anchorTick_, static_cast<double>(clock_));
  const double blockAnchor = anchorTick_;  // K-317: a stepped block's control blocks are timed from here
  const int64_t blockClock = clock_;
  const bool stepped = stepNext_ && tPlaying_ && p->controlGrid() && absClock_ % kControlBlock == 0;
  stepNext_ = false;
  paramStepCount_ = 0;
  segCount_ = 0;
  livePieceCount_ = 0;
  // MIDI sync output: mode changes, stops.
  const SyncOut syncMode = static_cast<SyncOut>(syncMode_.load(std::memory_order_relaxed));
  if (syncMode != clockOut_.mode()) {
    clockOut_.stop(absClock_);
    clockOut_.setMode(syncMode);
  }
  if (p->mtc != clockOut_.song()) {  // K-94: another song timecode: a full frame says where it goes on
    if (syncMode != SyncOut::Clock) clockOut_.stop(absClock_);
    clockOut_.setSong(p->mtc);
  }
  clockOut_.setPpq(p->ppq);
  clockOut_.setSampleRate(sr_);
  if (!tPlaying_ && clockOut_.running()) clockOut_.stop(absClock_);
  if (tPlaying_) {
    int s = 0, guard = 0;
    if (countInLeft_ > 0) {  // count-in: clicks on the beats, the transport waits
      const int k = static_cast<int>(std::min<int64_t>(n, countInLeft_));
      const int64_t e0 = countInTotal_ - countInLeft_;
      const int64_t b = (e0 + countInBeat_ - 1) / countInBeat_;
      const int64_t at = b * countInBeat_ - e0;
      if (at >= 0 && at < k) {
        const int64_t beatsPerBar = std::max(1, countInBeats_);
        clickStart_ = static_cast<int>(at);
        clickLeft_ = static_cast<int>(sr_ * 0.03);
        clickPhase_ = 0;
        clickFreq_ = clickFreqFor(b % beatsPerBar == 0 ? 2 : countInGroup_ > 0 && (b % beatsPerBar) % countInGroup_ == 0 ? 1 : 0);
      }
      // K-226: the count-in heard as the ticks before the start (pickups played in it are kept).
      heard_.push(blockWall_, anchorTick_ - static_cast<double>(countInLeft_) * countInTps_ / sr_, countInTps_, static_cast<double>(k) / sr_, heardRun_);
      countInLeft_ -= k;
      s = k;
      if (countInLeft_ <= 0) countingIn_.store(false), ccAgain_ = true;
    }
    while (s < n && guard++ < 64) {
      const double end = transportEnd(p);
      int seg = n - s;
      bool wrap = false, jump = false;
      if (tLoop_) {
        int64_t endSample = sampleAt(p, anchorTick_, end);
        if (endSample <= clock_ && stopsAtEnd()) {  // K-415 / K-112c: reached/past song end with stop-at-end on
          releaseAll(p, s, true);
          tPlaying_ = false;
          const double base = arrStart_.load(std::memory_order_relaxed);
          const double seek = seekTick_.load(std::memory_order_relaxed);
          landAt(returnToSeek_.load(std::memory_order_relaxed) && seek >= base && seek < end ? seek : base);
          break;
        }
        if (endSample <= clock_) {  // already past the end (e.g. a shorter pattern was selected)
          releaseAll(p, s);
          landAt(pendJump_ ? pendJumpTo_ : loopStart(p));
          pendJump_ = false;
          continue;
        }
        if (endSample < clock_ + seg) {
          seg = static_cast<int>(endSample - clock_);
          wrap = true;
        }
      }
      if (pendJump_) {  // J-31: a quantized jump lands on its grid line
        const int64_t js = sampleAt(p, anchorTick_, pendJumpAt_);
        if (js <= clock_) {
          releaseAll(p, s);
          landAt(pendJumpTo_);
          pendJump_ = false;
          continue;
        }
        if (js < clock_ + seg) {
          seg = static_cast<int>(js - clock_);
          wrap = false;
          jump = true;
        }
      }
      // J-85: a marker action inside this stretch ends it on its sample.
      const ProgMarkerEvent* mev = nullptr;
      if (markerActions(p)) {
        mev = nextMarkerEvent(p, tickAt(p, anchorTick_, static_cast<double>(clock_)));
        if (mev) {
          const int64_t ms = sampleAt(p, anchorTick_, mev->tick);
          if (ms <= clock_) {
            if (!fireMarker(p, *mev, std::min(s, n - 1))) break;
            continue;
          }
          if (ms <= clock_ + seg) {  // on this stretch's last edge too (the next block would start past it)
            seg = static_cast<int>(ms - clock_);
            wrap = jump = false;
          } else {
            mev = nullptr;
          }
        }
      }
      if (segCount_ < kMaxSegments) segs_[segCount_++] = {s, seg, anchorTick_, clock_};
      if (seg > 0) {  // K-226: this stretch, for the tick heard when a key was played
        const double h0 = tickAt(p, anchorTick_, static_cast<double>(clock_));
        const double h1 = tickAt(p, anchorTick_, static_cast<double>(clock_ + seg));
        const double secs = static_cast<double>(seg) / sr_;
        heard_.push(blockWall_ + static_cast<double>(s) / sr_, h0, (h1 - h0) / secs, secs, heardRun_);
      }
      if (syncMode != SyncOut::Off) {  // clock / MTC for this stretch, at exact sample positions
        const TempoMap& map = clockMap(p);
        const double t0 = tickAt(p, anchorTick_, static_cast<double>(clock_));
        const double t1 = tickAt(p, anchorTick_, static_cast<double>(clock_ + seg));
        if (!clockOut_.running()) clockOut_.start(t0, map.secondsAt(t0), absClock_ + s);
        const double anchor = anchorTick_;
        const int64_t c0 = clock_;
        clockOut_.segment(t0, t1, map.secondsAt(t0), map.secondsAt(t1), absClock_ + s, seg, [&](double tk) {
          return map.samplesBetween(anchor, tk, sr_) - static_cast<double>(c0);
        });
      }
      dispatch(p, s, s + seg);
      if (metronome_.load(std::memory_order_relaxed)) {  // click on each beat in this segment
        double t0 = tickAt(p, anchorTick_, static_cast<double>(clock_));
        double t1 = tickAt(p, anchorTick_, static_cast<double>(clock_ + seg));
        Tick first = static_cast<Tick>(std::ceil(t0 - 1e-9));
        // K-179: beats and accents of the meter in effect (song meter changes, or the pattern's meter).
        const MetronomeBeat bl = metronomeBeat(p, tMode_ == PlayMode::Pattern ? p->pattern(tPattern_) : nullptr, tMode_ != PlayMode::Pattern, first);
        const Tick b0 = bl.tick;
        if (b0 < t1) {
          int64_t smp = sampleAt(p, anchorTick_, static_cast<double>(b0)) - clock_;
          if (smp >= 0 && smp < seg) {
            clickStart_ = s + static_cast<int>(smp);
            clickLeft_ = static_cast<int>(sr_ * 0.03);
            clickPhase_ = 0;
            clickFreq_ = clickFreqFor(bl.accent);
          }
        }
      }
      clock_ += seg;
      s += seg;
      if (mev) {
        if (!fireMarker(p, *mev, std::min(s, n - 1))) break;
        continue;
      }
      if (wrap && !jump && stopsAtEnd()) {  // K-415 / K-112c: stop at end of song / Arrangement
        releaseAll(p, std::min(s, n - 1), true);
        tPlaying_ = false;
        const double base = arrStart_.load(std::memory_order_relaxed);
        const double seek = seekTick_.load(std::memory_order_relaxed);
        landAt(returnToSeek_.load(std::memory_order_relaxed) && seek >= base && seek < end ? seek : base);
        break;
      }
      if (wrap || jump) {
        releaseAll(p, std::min(s, n - 1));
        landAt(pendJump_ ? pendJumpTo_ : loopStart(p));  // a pending jump replaces the loop wrap
        pendJump_ = false;
      }
    }
    if (!pendJump_) jumpPendingUi_.store(false, std::memory_order_relaxed);
    curTick_ = tickAt(p, anchorTick_, static_cast<double>(clock_));
    publishPos();
  }
  if (tPlaying_ && p) {  // K-123 post-roll: stop that long after the punch out
    double pa = 0, pb = 0;
    const double post = postRoll_.load(std::memory_order_relaxed);
    if (post > 0 && rollPunch(pa, pb) && curTick_ >= pb + post) {
      releaseAll(p, n - 1, true);
      pendJump_ = false;
      tPlaying_ = false;
      const double back = returnToSeek_.load(std::memory_order_relaxed) ? seekTick_.load(std::memory_order_relaxed) : loopB_ > loopA_ ? loopA_ : 0.0;
      landAt(back);
      curTick_ = back;
      publishPos();
      rollStops_.fetch_add(1, std::memory_order_relaxed);
    }
  }
  playing_.store(tPlaying_);
  // --- recording: the position of every frame, delayed by the input latency
  // (the music the performer heard when the input frame was played) ---
  const bool recOn = recordOn_.load(std::memory_order_relaxed);
  {
    // K-123 (0.7.7): the position is followed whenever the transport plays (capture while armed);
    // recHist_ says which frames were recording, so takes come out exactly as before.
    double* cur = recTick_.data();
    double* raw = rawTick_.data();
    for (int i = 0; i < n; ++i) cur[i] = -1.0;
    // K-142 (0.7.8 close): stopped and not recording, every frame writes "no position, not recording"
    // into the history; once the whole history holds only that, every frame reads it back too, so the
    // block only moves the position on (the same history, the same frames read).
    const bool histStill = !tPlaying_ && !recOn && histStill_ >= kTickHistory;
    if (histStill) {
      for (int i = 0; i < n; ++i) raw[i] = -1.0;
      tickHistLat_ = static_cast<size_t>(recLatency_.load(std::memory_order_relaxed));
      tickHistPos_ += static_cast<size_t>(n);
    }
    if (tPlaying_) {
      for (int k = 0; k < segCount_; ++k) {
        const Segment& sg = segs_[k];
        const double t0 = tickAt(p, sg.anchor, static_cast<double>(sg.clock));
        const double t1 = tickAt(p, sg.anchor, static_cast<double>(sg.clock + sg.len));
        for (int i = 0; i < sg.len && sg.from + i < n; ++i) {
          cur[sg.from + i] = t0 + (t1 - t0) * static_cast<double>(i) / static_cast<double>(std::max(1, sg.len));
        }
      }
    }
    if (!histStill) {
    const size_t lat = static_cast<size_t>(recLatency_.load(std::memory_order_relaxed));
    const size_t mask = kTickHistory - 1;
    // A longer latency reaches further back than any frame read so far: those
    // entries are positions of an earlier (finished) pass, which would replay
    // as a ghost take. Forget them; the new latency starts from silence.
    if (lat > tickHistLat_) {
      for (size_t i = tickHistLat_ + 1; i <= lat; ++i) {
        tickHist_[(tickHistPos_ - i) & mask] = -1.0;
        recHist_[(tickHistPos_ - i) & mask] = 0;
      }
    }
    tickHistLat_ = lat;
    const uint8_t recNow = recOn ? 1 : 0;
    for (int i = 0; i < n; ++i) {
      tickHist_[tickHistPos_ & mask] = cur[i];
      recHist_[tickHistPos_ & mask] = recNow;
      const size_t d = (tickHistPos_ - lat) & mask;
      raw[i] = tickHist_[d];
      cur[i] = recHist_[d] ? tickHist_[d] : -1.0;
      ++tickHistPos_;
    }
    histStill_ = !tPlaying_ && !recOn ? std::min(histStill_ + static_cast<size_t>(n), kTickHistory) : 0;
    }  // (histStill)
    captureRecording(p, n);
    lastRaw_ = n > 0 ? raw[n - 1] : lastRaw_;
  }
  segsFree_ = segCount_ == 0;
  if (segCount_ == 0) segs_[segCount_++] = {0, n, 0.0, absClock_};  // stopped: free-running clock

  // --- internal controller links, then note processors ---
  // Links are evaluated at the start of each control block of the absolute
  // sample grid; strip gains then ramp across the whole control block, so the
  // result does not depend on how the host splits its buffers.
  const bool grid = p->controlGrid();
  const int gpos = grid ? static_cast<int>(absClock_ % kControlBlock) : 0;
  // J-210: lanes of recorded events read at the block's first frame (after a loop
  // wrap that happened at its start, the new pass's).
  const double eventTick = segCount_ > 0 && segs_[0].from == 0 ? tickAt(p, segs_[0].anchor, static_cast<double>(segs_[0].clock)) : blockTick;
  if (grid && gpos == 0) {
    lastGridTick_ = tPlaying_ ? blockTick : -1;  // R08-01: a stopped transport is never treated as settled
    // K-142 (0.7.8 close): stopped, the graph at rest since, nothing taken in this block (no command,
    // MIDI message, held note, host change or hand hold), a Program with nothing that moves by itself
    // (longRestProgram), and the last evaluation, at this same position and mode, changed nothing: this
    // one would read the same and set the same, so it is left out.
    const uint64_t holds = automationHoldChanges().load(std::memory_order_acquire);
    const bool linksSame = !tPlaying_ && !offline_ && !blockInput_ && linksStill_ && linkSkipProg_ == p && restProg_ == p && linkSkipTick_ == blockTick &&
                           linkSkipMode_ == tMode_ && linkSkipPattern_ == tPattern_ && linkSkipHolds_ == holds && longRestProgram(p);
    if (!linksSame) {
      linkSkipProg_ = p, linkSkipTick_ = blockTick, linkSkipMode_ = tMode_, linkSkipPattern_ = tPattern_, linkSkipHolds_ = holds;
      evaluateLinks(p, kControlBlock, blockTick, eventTick);
    }
    if (stepped) {
      stepGains(p, blockAnchor, blockClock, n);  // K-317
      stepParams(p, blockAnchor, blockClock, n);
    }
    applyChannelCc(p);
    if (stepped && p->movesCc) stepCc(p, blockAnchor, blockClock, n);
  } else {
    if (p->hasEventLanes) {  // J-210: a block that starts on a step of recorded events
      applyAutomation(p, blockTick, eventTick, true);
      updateStripGains(p);
    }
    if (!grid && (ccProg_ != p || ccAgain_)) {  // the last controller lane is gone
      applyChannelCc(p);
    } else if (tPlaying_ && (ccAgain_ || ccProg_ != p)) {  // a start, a jump, a wrap or a new Program between two control blocks
      if (p->movesCc) evaluateCc(p, ccTick(p, gpos, blockTick), blockTick);
      applyChannelCc(p, 0, true);
    }
  }
  applySustainParams(p);
  routePluginMidi(p, n);
  runNoteFx(p, n);

  // --- generators → mixer graph (serial or on the worker pool) ---
  // K-203: plugins read the position, tempo and meter at the block's first frame: after a loop
  // wrap at the block's start, the new pass's (equal to blockTick in every other block).
  const double frameTick = tPlaying_ && segCount_ > 0 && segs_[0].from == 0 ? tickAt(p, segs_[0].anchor, static_cast<double>(segs_[0].clock)) : blockTick;
  bc_.p = p;
  bc_.n = n;
  bc_.grid = grid;
  bc_.gpos = gpos;
  bc_.steps = stepped ? std::min(kMaxGainSteps, (n + kControlBlock - 1) / kControlBlock) : 1;
  bc_.nb = std::min(p->mixer.size(), busL_.size());
  bc_.outFrame = absClock_;  // K-321
  tapPass_ = fixedTap_ ? fixedTap_ : liveTap_.load(std::memory_order_acquire);  // K-321n: a recording's live pass (none: null)
  bc_.ctx.sampleRate = sr_;
  bc_.ctx.tempo = clockMap(p).bpmAt(frameTick);
  bc_.ctx.ppq = p->ppq;
  bc_.ctx.tick = frameTick;
  bc_.ctx.songMap = tMode_ == PlayMode::Song ? &clockMap(p) : nullptr;  // 0.8.0: song time for Scribe
  bc_.ctx.harmony = tMode_ == PlayMode::Song && !p->harmony.empty() ? p->harmony.data() : nullptr;  // K-477 H1
  bc_.ctx.harmonyCount = bc_.ctx.harmony ? static_cast<int>(p->harmony.size()) : 0;
  bc_.ctx.playing = tPlaying_;
  bc_.ctx.recording = recOn && tPlaying_ && countInLeft_ <= 0;
  bc_.ctx.punchIn = punchA_.load(std::memory_order_relaxed);
  bc_.ctx.punchOut = punchB_.load(std::memory_order_relaxed);
  bc_.ctx.ports = &ports_;
  bc_.ctx.hits = &hits_;
  {  // K-170: this block's device input for generators that read it (Voltage In); none offline
    const int inCh = offline_ ? 0 : inChannels_.load(std::memory_order_relaxed);
    bc_.ctx.deviceIn = inCh > 0 ? inPtrs_ : nullptr;
    bc_.ctx.deviceInCount = inCh;
    bc_.ctx.directOutPairs = taps_ && !offline_ ? taps_->count : 0;
  }
  ports_.beginBlock();
  {
    // K-179: the meter at the block start (song meter changes, or the playing pattern's meter) and
    // the bar it is in, for hosted plugins' bar positions.
    Tick beat = std::max<Tick>(1, p->beatTicks), bar = std::max<Tick>(1, p->barTicks);
    const Tick bt = static_cast<Tick>(std::floor(std::max(0.0, frameTick) + 1e-6));  // (K-193: a block split at a change starts on it)
    bc_.ctx.barStart = -1;
    bc_.ctx.barIndex = 0;
    if (tMode_ != PlayMode::Pattern) {  // K-193: live mode too
      const MeterMap& mm = p->meter;
      const MeterSeg& g = mm.segAt(bt);
      beat = g.beat, bar = g.bar;
      if (!mm.constant()) {
        bc_.ctx.barIndex = mm.barIndex(bt);
        bc_.ctx.barStart = static_cast<double>(mm.barStart(bc_.ctx.barIndex));
      }
    } else if (const ProgPattern* cp = tMode_ == PlayMode::Pattern ? p->pattern(tPattern_) : nullptr) {
      beat = cp->beat, bar = cp->bar;
    }
    bc_.ctx.tsDen = std::max(1, static_cast<int>(static_cast<Tick>(p->ppq) * 4 / beat));
    bc_.ctx.tsNum = std::max(1, static_cast<int>(bar / beat));
    bc_.ctx.looping = tPlaying_ && tLoop_ && tMode_ != PlayMode::Live;
    bc_.ctx.loopStart = loopStart(p);
    bc_.ctx.loopEnd = tMode_ == PlayMode::Live ? 0.0 : loopEnd(p);
    bc_.ctx.offline = offline_;
    bc_.ctx.interp = interp_;
    bc_.ctx.jumped = tPlaying_ != ctxWasPlaying_ || std::fabs(frameTick - ctxNextTick_) > 1e-6 * std::max(1.0, frameTick);
    ctxWasPlaying_ = tPlaying_;
    ctxNextTick_ = curTick_;
    bc_.meterMoved = bc_.ctx.tsNum != ctxTsNum_ || bc_.ctx.tsDen != ctxTsDen_;
    ctxTsNum_ = bc_.ctx.tsNum, ctxTsDen_ = bc_.ctx.tsDen;
  }
  bc_.profile = profiling_.load(std::memory_order_relaxed);
  bc_.count = countCalls_.load(std::memory_order_relaxed);  // K-142
  if (bc_.count) countedBlocks_.fetch_add(1, std::memory_order_relaxed);
  bc_.rest = !offline_;
  bc_.restInstruments = restInstruments_.load(std::memory_order_relaxed);
  if (bc_.rest && tPlaying_ && tMode_ == PlayMode::Song) {
    const TempoMap& map = songMap(p);
    const double ahead = audioClipLookahead() * sr_;
    for (int k = 0; k < segCount_; ++k) {
      segT0_[k] = map.tickAfterSamples(segs_[k].anchor, static_cast<double>(segs_[k].clock), sr_);
      segTA_[k] = map.tickAfterSamples(segs_[k].anchor, static_cast<double>(segs_[k].clock + segs_[k].len) + ahead, sr_);
    }
  }
  if (!p->midiOrder.empty()) runMidiOut(p, n);  // MIDI Out channels reach their listeners in this block
  keepCaptureBlock();  // K-438: output read next block is placed on this block's transport
  // K-142 (0.7.8 follow-up): with the whole graph at rest and nothing to wake it, one pass of rest
  // bookkeeping instead of the graph (AudioEngineGraph.cpp).
  const bool slept = graphSleeps(p, n);
  if (slept) {
    sleepGraph(p, n);
  } else {
    runGraph(p, n);
    noteGraphRest(p);
  }
  keepSteps(p);
  captureRecording(p, n, true);  // J-31: tracks recording their output (closes their takes too)
  const float* mL = busL_[static_cast<size_t>(p->master)].data();
  const float* mR = busR_[static_cast<size_t>(p->master)].data();
  logAudio(p, mL, mR, n);
  // K-142 (follow-up): a master track left out holds exact silence (its bus, at least n frames):
  // L and R already hold it, its peaks are 0.
  const size_t mi = static_cast<size_t>(p->master);
  const bool masterSilent = bc_.rest && mi < bc_.nb && busSilentNow_[mi] != 0 && busZeroLen_[mi] >= n;
  bool bad = false;
  if (!masterSilent)
    for (int i = 0; i < n; ++i) {
      L[i] = mL[i];
      R[i] = mR[i];
      bad = bad || !std::isfinite(L[i]) || !std::isfinite(R[i]);
    }
  bedQuiet_ = masterSilent || bad;  // K-480: the Master's bed is not this block's sound
  if (!bad && !masterSilent) {  // J-143: the OUT meter reads the master bus (no metronome click, no browser preview)
    storeMax(outPeakL_, peakOf(mL, n));
    storeMax(outPeakR_, peakOf(mR, n));
  }
  if (bad) {  // never send NaN/inf to the speakers; reset the DSP that produced it
    std::memset(L, 0, sizeof(float) * static_cast<size_t>(n));
    std::memset(R, 0, sizeof(float) * static_cast<size_t>(n));
    for (const auto& ch : p->channels)
      if (ch.rt && ch.rt->gen) {
        ch.rt->gen->kill();
        for (const auto& nf : ch.noteFx)
          if (nf.rt) nf.rt->fx->reset();
      }
    for (const auto& m : p->mixer)
      for (const auto& s : m.slots)
        if (s.rt && s.rt->fx) {
          s.rt->fx->reset();
          for (auto& cp : s.rt->bedCopy)  // K-480 S6a
            if (cp) cp->reset();
          if (BedDelay* d = s.bedDelay.get()) std::fill(d->buf.begin(), d->buf.end(), 0.0f), d->pos = 0;
        }
  }
  const bool clickWas = clickLeft_ > 0, pvWas = pvSample_ != nullptr || pvTailLeft_ > 0;
  if (clickLeft_ > 0) {  // metronome click
    int from = std::max(0, clickStart_);
    int total = static_cast<int>(sr_ * 0.03);
    for (int i = from; i < n && clickLeft_ > 0; ++i, --clickLeft_) {
      float env = static_cast<float>(clickLeft_) / static_cast<float>(total);
      float v = 0.35f * env * env * static_cast<float>(std::sin(clickPhase_));
      clickPhase_ += 6.283185307179586 * clickFreq_ / sr_;
      L[i] += v;
      R[i] += v;
    }
    clickStart_ = 0;
  }
  if (pvWas) {  // browser preview, straight to the output (K-407 / K-416 / K-417)
    renderPreview(p, L, R, n);
  }
  const bool added = clickWas || pvWas || panicLeft_ > 0;  // K-142 (follow-up): anything added to the silent master
  applyPanicFade(p, L, R, n);
  publishOwn(p);  // J-112
  if (masterSilent && !added) {  // (the peak of silence: 0)
    if (slept) tryEnterDeepSleep(p, n);  // K-142e: enter true O(1) whole-graph deep sleep once settled
    return;
  }
  const float outPeak = std::max(peakOf(L, n), peakOf(R, n));
  storeMax(outPeakRecent_, outPeak);
  if (outPeak > 1e-5f) audibleBlocks_.fetch_add(1, std::memory_order_relaxed);  // K-277
}

void AudioEngine::pvReset() {
  pvSample_ = nullptr;
  pvPos_ = 0.0;
  pvLoop_ = -1.0;
  pvStretchActive_ = false;
  pvSynced_ = false;
  pvPendingLaunch_ = false;
  pvStopOnTransportStop_ = false;
  pvBeats_ = {};
  pvFrom_ = pvAt_ = 0.0;
  pvJump_ = false;
  pvWaitAll_ = 0.0;
  pvSounded_ = false;
  pvFadeIn_ = 0;
  pvSoon_ = 0;
  for (PvVoice& v : pvVoice_) v.on = false, v.smp = nullptr;
}

void AudioEngine::stopPreviewRt() {
  pvReset();
  pvPublish();
  previewing_.store(false, std::memory_order_relaxed);
  pvPendingUi_.store(false, std::memory_order_relaxed);
  pvNormPos_.store(-1.0f, std::memory_order_relaxed);
}

void AudioEngine::pvPublish() {
  const bool on = pvSample_ && pvJump_;
  const bool half = pvQuant_.load(std::memory_order_relaxed) == static_cast<int>(PreviewQuant::Eighth);
  const uint32_t s = pvqSeq_.load(std::memory_order_relaxed);
  pvqSeq_.store(s + 1, std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_release);
  pvqOn_.store(on, std::memory_order_relaxed);
  pvqPos_.store(on ? previewSnap(pvBeats_, pvJumpFrame_, half, pvJumpExact_) : 0.0, std::memory_order_relaxed);
  pvqAt_.store(on ? pvWaitAt_ : 0.0, std::memory_order_relaxed);
  pvqFill_.store(on && pvWaitAll_ > 0.0 ? std::clamp(1.0 - pvWaitLeft_ / pvWaitAll_, 0.0, 1.0) : 0.0, std::memory_order_relaxed);
  pvqBeat_.store(pvBeats_.beatFrames, std::memory_order_relaxed);
  pvqBeats_.store(pvBeats_.loopBeats, std::memory_order_relaxed);
  pvqSeq_.store(s + 2, std::memory_order_release);
}

void AudioEngine::pvStretchReader(void* ctx, float* const* dst, int frames) {
  PvVoice& v = *static_cast<PvVoice*>(ctx);
  const int64_t len = v.smp ? static_cast<int64_t>(v.smp->frames()) : 0;
  for (int i = 0; i < frames; ++i, ++v.cursor) {
    int64_t idx = v.cursor;
    if (v.loopFrames > 0) {
      idx %= v.loopFrames;
      if (idx < 0) idx += v.loopFrames;
    }
    const bool in = idx >= 0 && idx < len;
    float l = in ? v.smp->left[static_cast<size_t>(idx)] : 0.0f, r = in ? v.smp->right[static_cast<size_t>(idx)] : 0.0f;
    if (v.loopFrames > 0 && v.loopFrames != len && len > 0) {  // the loop's length is not the sound's: no click where it repeats
      const int64_t gap = v.loopFrames - len;
      auto rise = [](int64_t k, int of) { return 0.5f - 0.5f * std::cos(3.14159265f * (static_cast<float>(k) + 0.5f) / static_cast<float>(of)); };
      if (gap > 0 && v.fadeOut == 0) {  // a frame or few: a straight line over them
        if (idx >= len) {
          const float g = static_cast<float>(idx - len + 1) / static_cast<float>(gap + 1);
          const size_t end = static_cast<size_t>(len - 1);
          l = v.smp->left[end] + (v.smp->left[0] - v.smp->left[end]) * g, r = v.smp->right[end] + (v.smp->right[0] - v.smp->right[end]) * g;
        }
      } else if (gap > 0 && idx < len && idx >= len - v.fadeOut) {
        const float g = rise(len - 1 - idx, v.fadeOut);
        l *= g, r *= g;
      }
      if (v.cursor >= v.loopFrames) {  // (a repeat, not the sound's first beginning)
        if (idx < v.fadeIn) l *= rise(idx, v.fadeIn), r *= rise(idx, v.fadeIn);
        if (idx < v.seam) {
          const float g = 1.0f - rise(idx, v.seam);
          const size_t next = static_cast<size_t>(v.loopFrames + idx);
          l += g * v.smp->left[next], r += g * v.smp->right[next];
        }
      }
    }
    dst[0][i] = l;
    dst[1][i] = r;
  }
}

void AudioEngine::pvPrepare(PvVoice& v, double frame, double speed, bool loop) {
  const double len = static_cast<double>(pvSample_->frames());
  v.smp = pvSample_;
  v.loopFrames = !loop ? 0 : pvSynced_ ? std::max<int64_t>(1, std::llround(pvBeats_.beatFrames * pvBeats_.loopBeats)) : static_cast<int64_t>(pvSample_->frames());
  v.seam = v.fadeOut = v.fadeIn = 0;
  if (const int64_t gap = loop ? v.loopFrames - static_cast<int64_t>(pvSample_->frames()) : 0; gap != 0) {
    const int most = static_cast<int>(std::min<double>(pvSample_->sampleRate * 0.005, 0.25 * std::min(len, static_cast<double>(v.loopFrames))));
    const bool loud = std::max(std::fabs(pvSample_->left[0]), std::fabs(pvSample_->right[0])) > 0.01f;  // (a quiet beginning keeps its attack whole)
    if (gap < 0) v.seam = static_cast<int>(std::min<int64_t>(most, -gap)), v.fadeIn = loud ? v.seam : 0;
    else if (static_cast<double>(gap) > pvSample_->sampleRate * 0.001) v.fadeOut = most, v.fadeIn = loud ? most : 0;
  }
  if (loop) {
    const double wrap = static_cast<double>(v.loopFrames);
    frame = std::fmod(frame, wrap);
    if (frame < 0.0) frame += wrap;
  } else {
    frame = gl::clampSafe(frame, 0.0, std::max(0.0, len - 1.0));
  }
  v.pos = frame;
  v.speed = speed;
  v.credit = 0.0;
  const int pre = v.voice.prerollFor(speed);
  v.cursor = std::llround(frame) - pre;
  v.voice.startLater(&AudioEngine::pvStretchReader, &v, speed, pvVoicePitch(), pre);
  v.on = true;
}

// Whether a voice stands ready at that place, within the frame or two that the line's own sample may lie after the line.
bool AudioEngine::pvReady(const PvVoice& v, double frame, double speed, bool loop) const {
  if (!v.on || v.smp != pvSample_ || loop != (v.loopFrames > 0) || std::fabs(v.speed - speed) > 0.015 * speed) return false;
  double d = std::fabs(v.pos - frame);
  if (loop) d = std::fmod(d, static_cast<double>(v.loopFrames)), d = std::min(d, static_cast<double>(v.loopFrames) - d);
  return d <= std::max(1.0, speed) + 1e-6;
}

void AudioEngine::pvStart(double frame, double speed, bool loop) {
  PvVoice& v = pvNextVoice();
  if (!pvReady(v, frame, speed, loop)) pvPrepare(v, frame, speed, loop);
  while (!v.voice.prime(&AudioEngine::pvStretchReader, &v, v.speed, pvVoicePitch(), 1 << 30)) {}
  pvCur().on = false;
  pvNow_ ^= 1;
  pvPos_ = v.pos;
  pvLastSpeed_ = speed;
  pvStretchActive_ = true;
}

double AudioEngine::previewSpeed() const {
  return previewOwn_.load(std::memory_order_relaxed) ? 1.0 : std::clamp(static_cast<double>(pvSpeedMult_.load(std::memory_order_relaxed)), 0.25, 4.0);
}

void AudioEngine::pvPlan(double frame, double speed, bool loop, double framesLeft, int n) {
  PvVoice& v = pvNextVoice();
  if (!pvReady(v, frame, speed, loop)) pvPrepare(v, frame, speed, loop);
  const int left = v.voice.primeLeft(v.speed);
  if (left <= 0) return;
  v.credit += framesLeft <= 2.0 * n ? 1e9 : static_cast<double>(left) * n / std::min(framesLeft - n, std::max(2.0 * n, sr_ * 0.05));
  if (v.credit < std::min(256.0, static_cast<double>(left))) return;  // (whole engine steps)
  const int64_t f0 = v.voice.fedFrames();
  v.voice.prime(&AudioEngine::pvStretchReader, &v, v.speed, pvVoicePitch(), static_cast<int>(std::min(v.credit, 1e9)));
  v.credit -= static_cast<double>(v.voice.fedFrames() - f0);
}

// The stretch voice runs at the engine rate: a file at another rate is read faster or slower (the speed carries the ratio of
// the rates) and its pitch is put back by the same ratio.
double AudioEngine::pvVoicePitch() const {
  const double st = previewOwn_.load(std::memory_order_relaxed) ? 0.0 : std::clamp(static_cast<double>(pvPitchSt_.load(std::memory_order_relaxed)), -24.0, 24.0);
  return std::clamp(std::clamp(std::pow(2.0, st / 12.0), 0.25, 4.0) * pvSample_->sampleRate / sr_, 0.25, 4.0);
}

int AudioEngine::pvNext(int count) {
  const Sample& smp = *pvSample_;
  const double len = static_cast<double>(smp.frames());
  if (pvStretchActive_) {
    float* out[2] = {pvOutL_.data(), pvOutR_.data()};
    PvVoice& v = pvCur();
    v.voice.render(out, count, pvLastSpeed_, pvVoicePitch(), &AudioEngine::pvStretchReader, &v);
    pvPos_ += static_cast<double>(count) * pvLastSpeed_;
    if (v.loopFrames == 0) return pvPos_ >= len ? count - 1 : count;  // (its last frame is silence)
    pvPos_ = std::fmod(pvPos_, static_cast<double>(v.loopFrames));
    if (pvPos_ < 0.0) pvPos_ += static_cast<double>(v.loopFrames);
    return count;
  }
  // Plain, no pitch, no tempo (J-140 band-limited reader; exact when the sample rates match).
  const double rate = smp.sampleRate / sr_;
  const size_t lenU = smp.frames();
  const pitch::SincTable& tab = pitch::table(pitch::Quality::Realtime);
  for (int i = 0; i < count; ++i) {
    if (pvLoop_ >= 0.0)
      while (pvPos_ >= len) pvPos_ -= len - pvLoop_;
    const size_t p0 = static_cast<size_t>(pvPos_);
    if (p0 >= lenU || (pvLoop_ < 0.0 && p0 + 1 >= lenU)) return i;
    float& l = pvOutL_[static_cast<size_t>(i)];
    float& r = pvOutR_[static_cast<size_t>(i)];
    if (pitch::exactFrame(pvPos_, rate)) l = smp.left[p0], r = smp.right[p0];
    else pitch::read2(smp.left.data(), smp.right.data(), static_cast<int64_t>(lenU), pvPos_, rate, tab, l, r);
    pvPos_ += rate;
  }
  return count;
}

bool AudioEngine::pvMix(float* L, float* R, int at, int count) {
  const int fade = std::max(1, static_cast<int>(sr_ * 0.002));
  while (count > 0) {
    const int k = std::min(count, static_cast<int>(pvOutL_.size()));
    const int got = pvNext(k);
    // After a cut: 2 ms of fade in, unless it begins quiet anyway (the attack on a beat stays whole).
    if (pvFadeIn_ < 0 && got > 0) pvFadeIn_ = std::max(std::fabs(pvOutL_[0]), std::fabs(pvOutR_[0])) > 0.01f ? fade : 0;
    for (int i = 0; i < got; ++i) {
      float g = 0.8f * (pvGain_ + pvGainStep_ * static_cast<float>(at + i));
      if (pvFadeIn_ > 0) g *= 0.5f - 0.5f * std::cos(3.14159265f * static_cast<float>(fade - pvFadeIn_--) / static_cast<float>(fade));
      L[at + i] += g * pvOutL_[static_cast<size_t>(i)];
      R[at + i] += g * pvOutR_[static_cast<size_t>(i)];
    }
    pvSounded_ = pvSounded_ || got > 0;
    if (got < k) return false;
    at += k, count -= k;
  }
  return true;
}

void AudioEngine::pvMixTail(float* L, float* R, int to) {
  for (; pvTailLeft_ > 0 && pvTailFrom_ < to; ++pvTailFrom_, ++pvTailPos_, --pvTailLeft_) {
    const float g = pvGain_ + pvGainStep_ * static_cast<float>(pvTailFrom_);
    L[pvTailFrom_] += g * pvTailL_[static_cast<size_t>(pvTailPos_)];
    R[pvTailFrom_] += g * pvTailR_[static_cast<size_t>(pvTailPos_)];
  }
}

// K-627: the sound is cut at frame `at` of the block (0 with no output: before the block): its next 5 ms are kept, fading out,
// together with what is still left of an earlier cut. The sound itself is not needed after this.
void AudioEngine::pvCut(float* L, float* R, int at) {
  if (!pvSample_ || !pvSounded_) return;
  if (L) pvMixTail(L, R, at);
  const int n = clampSafe(static_cast<int>(sr_ * 0.005), 1, std::min(kPvTail, static_cast<int>(pvOutL_.size())));
  for (int i = 0; i < n; ++i) {  // what is left of an earlier one moves to the front
    const size_t from = static_cast<size_t>(pvTailPos_ + i), to = static_cast<size_t>(i);
    pvTailL_[to] = i < pvTailLeft_ ? pvTailL_[from] : 0.0f;
    pvTailR_[to] = i < pvTailLeft_ ? pvTailR_[from] : 0.0f;
  }
  const int got = pvNext(n), fade = std::max(1, static_cast<int>(sr_ * 0.002));
  const float now = pvFadeIn_ > 0 ? 0.5f - 0.5f * std::cos(3.14159265f * static_cast<float>(fade - pvFadeIn_) / static_cast<float>(fade)) : 1.0f;  // cut while it fades in: from there
  for (int i = 0; i < got; ++i) {
    const float g = 0.8f * now * (0.5f + 0.5f * std::cos(3.14159265f * static_cast<float>(i) / static_cast<float>(n)));
    pvTailL_[static_cast<size_t>(i)] += g * pvOutL_[static_cast<size_t>(i)];
    pvTailR_[static_cast<size_t>(i)] += g * pvOutR_[static_cast<size_t>(i)];
  }
  pvTailLeft_ = n, pvTailPos_ = 0, pvTailFrom_ = at;
  pvFadeIn_ = -1;
  pvSounded_ = false;
}

// K-627: the lines a synced sound starts and jumps on: whole bars, or 1/2, 1/4 and 1/8 notes from where the time signature in
// force begins (a new one is a line of its own), as the clip launcher counts them.
void AudioEngine::pvLines(const Program* p, double tick, double& down, double& up) const {
  double q = p->ppq, start = 0.0, bar = static_cast<double>(p->barTicks), next = 1e300;
  if (tMode_ == PlayMode::Pattern) {
    if (const ProgPattern* pat = p->pattern(tPattern_)) bar = static_cast<double>(pat->bar);
  } else {
    const size_t si = p->meter.segIndex(static_cast<Tick>(std::floor(tick + 1e-6)));
    const MeterSeg& m = p->meter.segments()[si];
    start = static_cast<double>(m.start), bar = static_cast<double>(m.bar);
    if (si + 1 < p->meter.segments().size()) next = static_cast<double>(p->meter.segments()[si + 1].start);
  }
  switch (static_cast<PreviewQuant>(pvQuant_.load(std::memory_order_relaxed))) {
    case PreviewQuant::Eighth: q *= 0.5; break;
    case PreviewQuant::Quarter: break;
    case PreviewQuant::Half: q *= 2.0; break;
    default: q = bar; break;
  }
  q = std::max(1.0, q);
  down = start + std::floor((tick - start) / q + 1e-9) * q;
  up = std::min(down + q, next);
}

// Where in this stretch, from its frame `off` on, what waits comes: the first line at or after it; or, at the return of the song's
// loop, when the loop's end is a line or there is none inside the loop at all.
int AudioEngine::pvLineIn(const Program* p, const Segment& seg, int off, double& line) {
  const double t = tickAt(p, seg.anchor, static_cast<double>(seg.clock + off));
  double down = 0.0, up = 0.0;
  pvLines(p, t, down, up);
  if (sampleAt(p, seg.anchor, down) >= seg.clock + off) {
    line = down;
    return off;
  }
  double at = up, left = up - t;
  const double from = loopStart(p), to = transportEnd(p);
  if (tLoop_ && t < to && up > to - 1e-6 && to > from) {
    double d0 = 0.0, u0 = 0.0;
    pvLines(p, from, d0, u0);
    const bool ret = d0 > from - 1e-6 || std::fabs(up - to) < 1e-6 || u0 > to - 1e-6;  // the return itself
    at = ret ? from : u0;
    left = to - t + at - from;
  }
  if (tLoop_ && off == 0 && t - from < tickAt(p, from, 1.0) - from - 1e-9 && t > from - 1e-6 && to > from) {
    double d1 = 0.0, u1 = 0.0;
    pvLines(p, to - 1e-3, d1, u1);
    if (d1 < from || std::fabs(u1 - to) < 1e-6) {
      line = from;
      return 0;
    }
  }
  const int64_t s = sampleAt(p, seg.anchor, up);
  if (s < seg.clock + seg.len) {
    line = up;
    return static_cast<int>(s - seg.clock);
  }
  pvWaitAt_ = at, pvWaitLeft_ = left - (tickAt(p, seg.anchor, static_cast<double>(seg.clock + seg.len)) - t);
  if (left > pvWaitAll_) pvWaitAll_ = left;
  return -1;
}

double AudioEngine::pvFrameAt(double songBeat) const {
  const double speed = previewSpeed();
  double beat = std::fmod(pvAt_ + (songBeat - pvFrom_) * speed, pvBeats_.loopBeats);
  if (beat < 0.0) beat += pvBeats_.loopBeats;
  return beat * pvBeats_.beatFrames;
}

void AudioEngine::renderPreview(const Program* p, float* L, float* R, int n) {
  const float volume = pvVolume_.load(std::memory_order_relaxed);
  pvGainStep_ = volume == pvGain_ ? 0.0f : (volume - pvGain_) / static_cast<float>(n);  // a move of it takes the block: no step
  auto finishBlock = [&] {
    pvMixTail(L, R, n);
    pvTailFrom_ = 0;
    pvGain_ = volume;
    if (pvSample_ && !pvPendingLaunch_)
      pvNormPos_.store(static_cast<float>(std::clamp(pvPos_ / static_cast<double>(pvSample_->frames()), 0.0, 1.0)), std::memory_order_relaxed);
    pvPublish();
  };
  if (pvSample_ && pvSynced_) {
    if (tPlaying_) {
      pvStopOnTransportStop_ = true;
    } else if (pvStopOnTransportStop_) {
      pvCut(L, R, 0);
      stopPreviewRt();
    }
  }
  if (!pvSample_) {
    finishBlock();
    return;
  }
  const Sample& smp = *pvSample_;
  const double baseRate = smp.sampleRate / sr_;
  const int soon = std::max(1, static_cast<int>(sr_ * kPvSoon));

  // Out of time, on a voice: from frame `at` of the block; false: the sound has ended.
  auto freeRun = [&](int at, int count, double speed, bool loop) {
    if (!pvStretchActive_ && pvSoon_ == 0) {  // the voice's first use: the plain sound goes on until it is ready
      pvSoon_ = soon;
      pvSoonFrame_ = pvPos_ + (pvSounded_ ? soon * baseRate : 0.0);
    }
    if (pvStretchActive_) pvLastSpeed_ = speed;
    while (count > 0) {
      const int k = pvSoon_ > 0 ? std::min(count, pvSoon_) : count;
      if ((pvStretchActive_ || pvSounded_) && !pvMix(L, R, at, k)) {
        if (pvSoon_ == 0) return false;
        pvSounded_ = false;
      }
      at += k, count -= k;
      if (pvSoon_ > 0 && (pvSoon_ -= k) == 0) {
        pvCut(L, R, at);
        pvStart(pvSoonFrame_, speed, loop);
      }
    }
    if (pvSoon_ > 0) pvPlan(pvSoonFrame_, speed, loop, pvSoon_, n);
    return true;
  };

  if (!pvSynced_) {  // one-shot, Sync off, or an editor's preview
    const double mult = previewSpeed();  // K-554: Speed works here too, the pitch kept
    const bool shifted = std::fabs(mult - 1.0) > 1e-3 || (!previewOwn_.load(std::memory_order_relaxed) && std::fabs(pvPitchSt_.load(std::memory_order_relaxed)) > 1e-3f);
    if (!shifted && (pvStretchActive_ || pvSoon_ > 0)) {
      pvCut(L, R, 0);
      if (pvSoon_ > 0 && pvStretchActive_) pvPos_ = pvSoonFrame_;
      pvSoon_ = 0;
      pvStretchActive_ = false;
    }
    if (!(shifted ? freeRun(0, n, std::clamp(baseRate * mult, 0.25, 4.0), pvLoop_ >= 0.0) : pvMix(L, R, 0, n))) stopPreviewRt();
    finishBlock();
    return;
  }

  const double effBpm = 60.0 * smp.sampleRate / pvBeats_.beatFrames;
  const double speedMult = previewSpeed();
  const bool half = pvQuant_.load(std::memory_order_relaxed) == static_cast<int>(PreviewQuant::Eighth);
  auto speedAt = [&](double tick) { return std::clamp((p ? std::max(1.0, clockMap(p).bpmAt(tick)) / effBpm : 1.0) * speedMult * baseRate, 0.25, 4.0); };
  const double ppq = p ? std::max<double>(1.0, p->ppq) : 96.0;
  auto apart = [&](double a, double b) {  // from place a to place b, the short way round
    const double wrap = pvBeats_.beatFrames * pvBeats_.loopBeats, d = std::fmod(b - a, wrap);
    return d > 0.5 * wrap ? d - wrap : d < -0.5 * wrap ? d + wrap : d;
  };
  // What comes at song tick `at`, `left` ticks after this block, stands ready then.
  auto plan = [&](double at, double left, bool jump) {
    const double frame = jump ? previewSnap(pvBeats_, pvJumpFrame_, half, pvJumpExact_) : pvFrameAt(at / ppq);
    pvPlan(frame, speedAt(at), true, left * sr_ * 60.0 / (std::max(1.0, clockMap(p).bpmAt(at)) * ppq), n);
  };
  const bool counting = tPlaying_ && p && segsFree_;
  if (!tPlaying_ || !p || segsFree_) {  // the song stands still: at its tempo
    if (!pvPendingLaunch_) freeRun(0, n, speedAt(curTick_), true);
    if (counting) {
      const double ticks = static_cast<double>(countInLeft_) * std::max(1.0, clockMap(p).bpmAt(curTick_)) * ppq / (60.0 * sr_);
      double down = curTick_, up = curTick_;
      if (pvPendingLaunch_ || pvJump_) {
        pvLines(p, curTick_, down, up);
        pvWaitAt_ = curTick_ - down < 1e-6 ? down : up;
        pvWaitLeft_ = ticks + pvWaitAt_ - curTick_;
        pvWaitAll_ = std::max(pvWaitAll_, pvWaitLeft_);
        up = pvWaitAt_;
      }
      if (pvSoon_ == 0) plan(up, ticks + up - curTick_, pvJump_);
    }
    finishBlock();
    return;
  }
  if (pvSoonFrame_ >= 0.0) pvSoon_ = 0, pvSoonFrame_ = -1.0;  // (from when the song stood still: its place is the song's now)
  if (segs_[0].from > 0 && !pvPendingLaunch_ && pvStretchActive_) freeRun(0, segs_[0].from, speedAt(curTick_), true);  // a count-in's end
  for (int si = 0; si < segCount_; ++si) {
    const Segment& seg = segs_[si];
    auto tickOf = [&](int off) { return tickAt(p, seg.anchor, static_cast<double>(seg.clock + off)); };
    int off = 0;
    while (off < seg.len) {
      double line = 0.0;
      const int come = pvPendingLaunch_ || pvJump_ ? pvLineIn(p, seg, off, line) : -1;
      int to = come >= 0 ? come : seg.len;
      if (to > off && !pvPendingLaunch_) {
        const double tick = tickOf(off), nominal = speedAt(tick), want = pvFrameAt(tick / ppq), diff = apart(pvPos_, want);
        double speed = nominal;
        if (!pvStretchActive_ || std::fabs(diff) > smp.sampleRate * 0.002) {
          pvCut(L, R, seg.from + off);
          pvStart(want, speed, true);
          pvSoon_ = 0;
        } else {
          // A tempo step: the voice plays on at the new tempo, but what it had read ahead was for the old one; it starts afresh.
          if (std::fabs(speed - pvLastSpeed_) > 0.015 * pvLastSpeed_ && pvSoon_ == 0) pvSoon_ = soon;
          if (std::fabs(diff) > 0.25) speed = std::clamp(speed * std::clamp(1.0 + diff / std::max(64.0, static_cast<double>(to - off) * speed), 0.98, 1.02), 0.25, 4.0);
        }
        if (pvSoon_ > 0) to = std::min(to, off + pvSoon_);
        pvLastSpeed_ = speed;
        pvMix(L, R, seg.from + off, to - off);
        pvLastSpeed_ = nominal;  // (a drift correction is not a tempo step)
        if (pvSoon_ > 0) pvSoon_ = std::max(pvSoon_ - (to - off), to == seg.len ? 1 : 0);
      }
      off = to;
      if (off >= seg.len) break;
      if (off == come) {
        if (pvJump_) pvFrom_ = line / ppq, pvAt_ = previewSnap(pvBeats_, pvJumpFrame_, half, pvJumpExact_) / pvBeats_.beatFrames;
        pvPendingLaunch_ = pvJump_ = false;
        pvWaitAll_ = 0.0;
        pvPendingUi_.store(false, std::memory_order_relaxed);
      }
      pvCut(L, R, seg.from + off);
      pvStart(pvFrameAt(tickOf(off) / ppq), speedAt(tickOf(off)), true);
      pvSoon_ = 0;
    }
  }
  // What comes next: a queued place, a fresh start, or the return of the song's loop where the sound does not run on over it.
  const Segment& last = segs_[segCount_ - 1];
  const double now = tickAt(p, last.anchor, static_cast<double>(last.clock + last.len));
  const bool waits = pvPendingLaunch_ || pvJump_;
  const double from = loopStart(p), end = transportEnd(p), soonTicks = pvSoon_ * std::max(1.0, clockMap(p).bpmAt(now)) * ppq / (60.0 * sr_);
  if (pvSoon_ > 0 && !(waits && pvWaitLeft_ < soonTicks)) plan(now + soonTicks, soonTicks, false);
  else if (tLoop_ && !pvPendingLaunch_ && now < end && end - now < 0.5 * ppq && !(waits && pvWaitLeft_ < end - now + 1e-6) &&
           std::fabs(apart(pvFrameAt(end / ppq), pvFrameAt(from / ppq))) > smp.sampleRate * 0.002)
    plan(from, end - now, false);
  else if (waits) plan(pvWaitAt_, pvWaitLeft_, pvJump_);
  finishBlock();
}

// ---- J-109: Stop releases everything; the second Stop (panic) silences ------

void AudioEngine::resetMidiState() {
  for (int n = 0; n < 128; ++n) {
    midiNoteCh_[n] = kNoId;
    sustained_[n] = sostenutoHeld_[n] = sostenutoOff_[n] = false;
  }
  for (int c = 0; c < 16; ++c) {  // K-99: the MPE notes (their voices end with the rest)
    mpeNoteCh_[c] = kNoId;
    mpeNoteId_[c] = 0;
    mpeNoteKey_[c] = -1;
    mpeSustained_[c] = mpeSostenutoHeld_[c] = mpeSostenutoOff_[c] = false;
  }
  mpeDecoder_.reset();
  sustain_ = sostenuto_ = soft_ = false;
}

void AudioEngine::releaseLive(const Program* p) {
  for (int k = 0; k < liveKeyCount_; ++k) {
    const int ci = p->channelIndex(liveKeys_[k].ch);
    if (ci < 0) continue;
    const ProgChannel& ch = p->channels[static_cast<size_t>(ci)];
    if (ch.rt && (ch.rt->gen || !ch.layer.empty())) liveOff(p, ch, kLiveNoteBit | static_cast<uint32_t>(liveKeys_[k].pitch));
  }
  liveKeyCount_ = 0;
  liveHeldUi_.store(0, std::memory_order_relaxed);
}

void AudioEngine::releaseEverything(const Program* p) {
  heldCount_ = 0;  // K-87: nothing waits for an instrument any more
  heldOffCount_ = 0;
  releaseLive(p);
  releaseAll(p, 0, true);  // sequenced notes; note processors drop what they latch / hold
  for (const auto& ch : p->channels) {
    if (!ch.rt || !ch.rt->gen) continue;
    // Every voice of the instrument, whoever started it (MIDI input, layers,
    // note processor output, hosted MIDI routing): a normal release.
    ch.rt->gen->allNotesOff(0);
    ch.rt->keys.clear();
  }
  // J-110: playback the mixer's effects started themselves (an audio editor's
  // Play in a slot, a free-running bar repeat) ends too; their tails ring on.
  for (const auto& m : p->mixer)
    for (const auto& sl : m.slots)
      if (sl.rt && sl.rt->fx) sl.rt->fx->stopSound();
  resetMidiState();
}

// ---- J-112: plugin playback (Play while the transport is stopped stops it) --

void AudioEngine::stopOwn(const Program* p) {
  // Instruments running their own sequence: their live keys go too (the key
  // that latched it, an audition held on it: the editor forgets them when
  // its RunLatch sees the stop epoch move).
  auto ownGen = [p](ObjectId id) {
    const int ci = p->channelIndex(id);
    if (ci < 0) return false;
    const ProgChannel& ch = p->channels[static_cast<size_t>(ci)];
    return ch.rt && ch.rt->gen && ch.rt->gen->ownPlayback();
  };
  for (int k = 0; k < liveKeyCount_;) {
    const LiveKey key = liveKeys_[k];
    if (key.own == OwnPlay::None && !ownGen(key.ch)) {
      ++k;
      continue;
    }
    const int ci = p->channelIndex(key.ch);
    if (ci >= 0) {
      const ProgChannel& ch = p->channels[static_cast<size_t>(ci)];
      if (ch.rt && (ch.rt->gen || !ch.layer.empty())) liveOff(p, ch, kLiveNoteBit | static_cast<uint32_t>(key.pitch));
    }
    liveKeys_[k] = liveKeys_[--liveKeyCount_];
  }
  liveHeldUi_.store(liveKeyCount_, std::memory_order_relaxed);
  for (const auto& ch : p->channels)
    if (ch.rt && ch.rt->gen && ch.rt->gen->ownPlayback()) ch.rt->gen->stopOwnPlayback();  // (a MIDI key latched it)
  for (const auto& m : p->mixer)
    for (const auto& sl : m.slots)
      if (sl.rt && sl.rt->fx && sl.rt->fx->ownPlayback()) sl.rt->fx->stopSound();  // J-110's Stop: tails ring on
}

void AudioEngine::publishOwn(const Program* p) {
  auto pack = [](OwnPlay kind, ObjectId id, int slot) {
    return static_cast<uint64_t>(kind) << 40 | static_cast<uint64_t>(slot & 0xFF) << 32 | static_cast<uint64_t>(id);
  };
  uint64_t v = 0;
  if (p) {
    for (size_t ci = 0; ci < p->channels.size() && !v; ++ci) {
      const ProgChannel& ch = p->channels[ci];
      if (ch.rt && ch.rt->gen && ch.rt->gen->ownPlayback()) v = pack(OwnPlay::Instrument, ch.id, 0);
    }
    for (int k = 0; k < liveKeyCount_ && !v; ++k) {
      if (liveKeys_[k].own == OwnPlay::None) continue;
      const int ci = p->channelIndex(liveKeys_[k].ch);
      if (ci < 0) continue;
      const ProgChannel& ch = p->channels[static_cast<size_t>(ci)];
      if (ch.rt && ch.rt->sounding.load(std::memory_order_relaxed)) v = pack(liveKeys_[k].own, ch.id, 0);
    }
    for (const auto& m : p->mixer) {
      if (v) break;
      for (size_t si = 0; si < m.slots.size(); ++si)
        if (m.slots[si].rt && m.slots[si].rt->fx && m.slots[si].rt->fx->ownPlayback()) {
          v = pack(OwnPlay::Effect, m.id, static_cast<int>(si));
          break;
        }
    }
  }
  ownPlay_.store(v, std::memory_order_release);
}

void AudioEngine::beginPanic() {
  if (panicLeft_ > 0) return;
  panicTotal_ = panicLeft_ = std::max(1, static_cast<int>(sr_ * 0.005));  // 5 ms declick
  panicUi_.store(true, std::memory_order_relaxed);
}

void AudioEngine::applyPanicFade(const Program* p, float* L, float* R, int n) {
  if (panicLeft_ <= 0) return;
  for (int i = 0; i < n; ++i) {
    const float g = panicLeft_ > 0 ? static_cast<float>(panicLeft_) / static_cast<float>(panicTotal_) : 0.f;
    L[i] *= g * g;
    R[i] *= g * g;
    if (panicLeft_ > 0) --panicLeft_;
  }
  if (panicLeft_ == 0) killEverything(p);
}

void AudioEngine::killEverything(const Program* p) {
  heldCount_ = 0;  // K-87: nothing waits for an instrument any more
  heldOffCount_ = 0;
  panicLeft_ = 0;
  ccAgain_ = true;
  if (p) {
    for (const auto& ch : p->channels) {
      if (!ch.rt || !ch.rt->gen) continue;
      ch.rt->gen->kill();  // hosted instruments: note-offs, All Notes Off, All Sound Off
      ch.rt->keys.clear();
      ch.rt->pendingCount = 0;
      ch.rt->goneCount = ch.rt->liveCount = 0;  // K-165
      ch.rt->inbox.clear();
      ch.rt->pedalHeldCount = 0;
      ch.rt->pedalParam = ch.rt->pedalMidi = false;
      for (const auto& nf : ch.noteFx)
        if (nf.rt) nf.rt->fx->reset();
    }
    for (const auto& m : p->mixer)  // delay / reverb tails, every track
      for (const auto& sl : m.slots)
        if (sl.rt && sl.rt->fx) {
          sl.rt->fx->reset();
          for (auto& cp : sl.rt->bedCopy)  // K-480 S6a
            if (cp) cp->reset();
          if (BedDelay* d = sl.bedDelay.get()) std::fill(d->buf.begin(), d->buf.end(), 0.0f), d->pos = 0;
        }
  }
  liveKeyCount_ = 0;
  liveHeldUi_.store(0, std::memory_order_relaxed);
  resetMidiState();
  stopPreviewRt();
  pvTailLeft_ = 0;
  clickLeft_ = 0;
  panicUi_.store(false, std::memory_order_relaxed);
  panicsDone_.fetch_add(1, std::memory_order_relaxed);
}

// ---- Live mode: clip launching ----------------------------------------------

namespace {
// Launch grid in ticks for a beat of `beat` ticks (0 = immediately); see launchGridTicks
// (core/Arrangements).
Tick liveGrid(Tick beat, LaunchGrid g, Tick clipLength, Tick bar) {
  beat = std::max<Tick>(1, beat);
  bar = std::max<Tick>(1, bar);
  switch (g) {
    case LaunchGrid::Bar: return bar;  // grid-1118: whole bars of the meter in force
    case LaunchGrid::TwoBars: return bar * 2;
    case LaunchGrid::FourBars: return bar * 4;
    case LaunchGrid::EightBars: return bar * 8;
    case LaunchGrid::Now: return 0;
    case LaunchGrid::Step: return std::max<Tick>(1, beat / 4);
    case LaunchGrid::HalfBeat: return std::max<Tick>(1, beat / 2);
    case LaunchGrid::Beat: return beat;
    case LaunchGrid::TwoBeats: return beat * 2;
    case LaunchGrid::ClipLength: return std::max<Tick>(1, clipLength);
    case LaunchGrid::ThirtySecond: return std::max<Tick>(1, beat / 8);  // grid2-1118
    case LaunchGrid::SixteenthT: return std::max<Tick>(1, beat / 6);
    case LaunchGrid::EighthT: return std::max<Tick>(1, beat / 3);
    case LaunchGrid::QuarterT: return std::max<Tick>(1, beat * 2 / 3);
    case LaunchGrid::HalfT: return std::max<Tick>(1, beat * 4 / 3);
    default: return beat * 4;
  }
}
// K-193: the launch grid line at or after t (`up`), or at or before it, in the meter in force at t
// (the song's meter map: the live transport counts song ticks from the song start). Beat grids
// count from the start of t's meter section and never step past the next section's start (a bar
// line, on every beat grid); a clip-length grid counts from the start.
// grid2-1118: a launched scene's time signature in force from `at` (bars of `bar`, beats of `beat`).
struct MeterOv {
  bool on = false;
  Tick at = 0, bar = 384, beat = 96;
};
Tick liveGridLine(const Program* p, LaunchGrid g, Tick clipLength, Tick t, bool up, const MeterOv& ov = MeterOv{}) {
  if (g == LaunchGrid::Now) return t;
  if (ov.on && t >= ov.at && g != LaunchGrid::ClipLength) {  // grid2-1118: the scene's meter, counted from its launch
    const Tick q = liveGrid(ov.beat, g, clipLength, ov.bar);
    const Tick down = ov.at + (t - ov.at) / q * q;
    return !up || down == t ? down : down + q;
  }
  const MeterMap& mm = p->meter;
  const size_t si = g == LaunchGrid::ClipLength ? 0 : mm.segIndex(t);
  const MeterSeg& seg = mm.segments()[si];
  const Tick q = liveGrid(g == LaunchGrid::ClipLength ? p->beatTicks : seg.beat, g, clipLength, seg.bar);
  const Tick t0 = g == LaunchGrid::ClipLength ? 0 : std::min(seg.start, t);
  const Tick down = t0 + (t - t0) / q * q;
  if (!up || down == t) return down;
  Tick next = down + q;
  if (g != LaunchGrid::ClipLength && si + 1 < mm.segments().size()) next = std::min(next, mm.segments()[si + 1].start);
  return next;
}
LaunchGrid gridOf(const ProgLiveClip& lc, const ProgLiveTrack& lt) {
  return lc.quant >= 0 && lc.quant < static_cast<int>(LaunchGrid::Count) ? static_cast<LaunchGrid>(lc.quant) : lt.launch;
}
PadMode padOf(const ProgLiveClip& lc, const ProgLiveTrack& lt) {
  return lc.pad >= 0 && lc.pad < static_cast<int>(PadMode::Count) ? static_cast<PadMode>(lc.pad) : lt.pad;
}
}  // namespace

void AudioEngine::publishArrangementOff() {
  bool any = false;
  for (int t = 0; t < kMaxPlaylistTracks; ++t) {
    arrOffUi_[t].store(arrOff_[t], std::memory_order_relaxed);
    any = any || arrOff_[t];
  }
  arrOffAny_.store(any, std::memory_order_relaxed);
}

void AudioEngine::clearLive() {
  liveLastTick_ = -1.0;
  sceneBpm_ = 0;  // grid2-1118: the scene's tempo and time signature end with the grid's playback
  meterOv_ = false;
  scenePendAt_ = -1;
  sceneFollowAt_ = -1;
  sceneCur_ = -1;
  liveSceneUi_.store(-1, std::memory_order_relaxed);
  scenePendUi_.store(-1, std::memory_order_relaxed);
  for (int t = 0; t < kMaxPlaylistTracks; ++t) {
    liveTracks_[t] = LiveTrack{};
    liveActiveUi_[t].store(kNoId, std::memory_order_relaxed);
    liveQueuedUi_[t].store(kNoId, std::memory_order_relaxed);
    liveOriginUi_[t].store(0, std::memory_order_relaxed);
    liveStopUi_[t].store(0, std::memory_order_relaxed);
  }
}

Tick AudioEngine::barAt(const Program* p, Tick t) const {
  if (meterOv_ && t >= meterOvAt_) {
    return std::max<Tick>(1, meterOvBar_);
  }
  const MeterMap& mm = p->meter;
  return std::max<Tick>(1, mm.segments()[mm.segIndex(std::max<Tick>(0, t))].bar);
}

Tick AudioEngine::followTick(const Program* p, const ProgLiveClip& lc, Tick at) const {
  if (!lc.follow.on || !followOn_.load(std::memory_order_relaxed)) {
    return -1;
  }
  if (lc.follow.linked) {
    return at + std::max<Tick>(1, lc.length) * std::max(1, lc.follow.loops);
  }
  return at + (lc.follow.time > 0 ? lc.follow.time : barAt(p, at));
}

FollowAction AudioEngine::pickFollow(const FollowSpec& f, int* jump) {
  const int total = static_cast<int>(f.chanceA) + static_cast<int>(f.chanceB);
  if (total <= 0) {
    return FollowAction::None;
  }
  liveRng_ = liveRng_ * 1664525u + 1013904223u;
  const int r = static_cast<int>((liveRng_ >> 8) % static_cast<uint32_t>(total));
  const bool a = r < static_cast<int>(f.chanceA);
  if (jump) {
    *jump = a ? f.jumpA : f.jumpB;
  }
  return a ? f.a : f.b;
}

int AudioEngine::followTarget(const Program* p, const ProgLiveTrack& lt, int li, FollowAction a, int jump) {
  const ProgLiveClip& cur = p->liveClips[static_cast<size_t>(li)];
  if (a == FollowAction::Jump) {
    for (int x : lt.clips) {
      if (p->liveClips[static_cast<size_t>(x)].scene == jump) {
        return x;
      }
    }
    return -1;
  }
  // The group: the run of filled slots around the clip in its column (lt.clips are in scene order).
  int at = -1;
  for (int k = 0; k < static_cast<int>(lt.clips.size()); ++k) {
    if (lt.clips[static_cast<size_t>(k)] == li) {
      at = k;
    }
  }
  if (at < 0) {
    return li;
  }
  int g0 = at, g1 = at;
  auto sceneAt = [&](int k) { return p->liveClips[static_cast<size_t>(lt.clips[static_cast<size_t>(k)])].scene; };
  while (g0 > 0 && sceneAt(g0 - 1) >= sceneAt(g0) - 1) {
    --g0;
  }
  while (g1 + 1 < static_cast<int>(lt.clips.size()) && sceneAt(g1 + 1) <= sceneAt(g1) + 1) {
    ++g1;
  }
  const int n = g1 - g0 + 1;
  int pick = at;
  switch (a) {
    case FollowAction::Previous: pick = at == g0 ? g1 : at - 1; break;
    case FollowAction::Next: pick = at == g1 ? g0 : at + 1; break;
    case FollowAction::First: pick = g0; break;
    case FollowAction::Last: pick = g1; break;
    case FollowAction::Any:
    case FollowAction::Other:
      liveRng_ = liveRng_ * 1664525u + 1013904223u;
      if (a == FollowAction::Other && n > 1) {
        pick = g0 + static_cast<int>((liveRng_ >> 8) % static_cast<uint32_t>(n - 1));
        if (pick >= at) {
          ++pick;
        }
      } else {
        pick = g0 + static_cast<int>((liveRng_ >> 8) % static_cast<uint32_t>(n));
      }
      break;
    default: break;
  }
  (void)cur;
  return lt.clips[static_cast<size_t>(pick)];
}

Tick AudioEngine::queueLaunch(const Program* p, const ProgLiveClip& lc, const ProgLiveTrack& lt, Tick now, bool legato, Tick fixed) {
  LiveTrack& st = liveTracks_[lc.track];
  const MeterOv ov{meterOv_, meterOvAt_, meterOvBar_, meterOvBeat_};
  // One clip per track: the new clip replaces the playing one at the launch time.
  Tick at = fixed >= 0 ? fixed : liveGridLine(p, gridOf(lc, lt), lc.length, now, true, ov);
  Tick origin = at;
  if (lt.syncStart != LaunchGrid::Now) {  // content in phase with the song position
    origin = liveGridLine(p, lt.syncStart, lc.length, at, false, ov);
  }
  if ((legato || lc.legato) && st.active != kNoId && !st.stopQueued) {  // grid-1118: legato, where the playing clip is
    if (legato) {
      at = now;  // (a captured scene: at once)
    }
    if (fixed >= 0) {
      at = fixed;
    }
    origin = st.origin;  // grid2-1118: a legato clip on its own grid takes over the playing position there
  }
  st.queued = lc.clip;
  st.queuedAt = at;
  st.queuedOrigin = origin;
  st.stopQueued = false;
  st.repeat = padOf(lc, lt) == PadMode::Repeat && fixed < 0 ? lc.clip : kNoId;
  return at;
}

void AudioEngine::queueStopTrack(const Program* p, int track, Tick now, Tick fixed) {
  if (track < 0 || track >= kMaxPlaylistTracks) {
    return;
  }
  const bool overSong = tMode_ == PlayMode::Song && sessionOver_.load(std::memory_order_relaxed);
  const MeterOv ov{meterOv_, meterOvAt_, meterOvBar_, meterOvBeat_};
  const int ti = p->liveTrackIndex(track);
  if (ti < 0) {
    if (overSong && !arrOff_[track]) {
      arrOff_[track] = 1;  // grid-1118: a track with no grid clips: its arrangement stops now
      publishArrangementOff();
    }
    return;
  }
  const ProgLiveTrack& lt = p->liveTracks[static_cast<size_t>(ti)];
  LiveTrack& st = liveTracks_[lt.track];
  st.queued = kNoId;
  st.repeat = kNoId;
  if (st.active == kNoId) {
    // grid-1118: a stop on a track playing its arrangement silences it there too (on its launch grid).
    if (overSong && tPlaying_ && !arrOff_[lt.track]) {
      st.stopAt = fixed >= 0 ? fixed : liveGridLine(p, lt.launch, p->barTicks, now, true, ov);
      st.stopQueued = true;
    }
    return;
  }
  const int li = p->liveClipIndex(st.active);
  const LaunchGrid g = li >= 0 ? gridOf(p->liveClips[static_cast<size_t>(li)], lt) : lt.launch;
  st.stopAt = fixed >= 0 ? fixed : liveGridLine(p, g, li >= 0 ? p->liveClips[static_cast<size_t>(li)].length : 1, now, true, ov);
  st.stopQueued = true;
}

void AudioEngine::launchSceneNow(const Program* p, int k, Tick now, Tick fixed) {
  if (k < 0 || k >= static_cast<int>(p->scenes.size())) {
    return;
  }
  const ProgScene& sc = p->scenes[static_cast<size_t>(k)];
  Tick first = -1;
  for (size_t t = 0; t < sc.clips.size(); ++t) {
    const ObjectId id = sc.clips[t];
    if (id == kNoId) {
      if (sc.stop[t]) {
        queueStopTrack(p, static_cast<int>(t), now, fixed);
      }
      continue;
    }
    const int li = p->liveClipIndex(id);
    const int ti = li >= 0 ? p->liveTrackIndex(p->liveClips[static_cast<size_t>(li)].track) : -1;
    if (ti < 0) {
      continue;
    }
    const Tick at = queueLaunch(p, p->liveClips[static_cast<size_t>(li)], p->liveTracks[static_cast<size_t>(ti)], now, false, fixed);
    first = first < 0 ? at : std::min(first, at);
  }
  const MeterOv ov{meterOv_, meterOvAt_, meterOvBar_, meterOvBeat_};
  const Tick launchAt = first >= 0 ? first : fixed >= 0 ? fixed : liveGridLine(p, LaunchGrid::Bar, 1, now, true, ov);
  if (sc.tempo > 0 || (sc.sigNum > 0 && sc.sigDen > 0)) {
    scenePendAt_ = launchAt;
    pendBpm_ = sc.tempo;
    pendNum_ = sc.sigNum;
    pendDen_ = sc.sigDen;
    scenePendUi_.store(static_cast<double>(launchAt), std::memory_order_relaxed);
  }
  sceneCur_ = k;
  liveSceneUi_.store(k, std::memory_order_relaxed);
  sceneFollowAt_ = -1;
  if (sc.follow.on && followOn_.load(std::memory_order_relaxed)) {
    Tick len = sc.follow.time;
    if (len <= 0) {  // one bar: of the scene's own time signature when it has one
      len = sc.sigNum > 0 && sc.sigDen > 0 ? static_cast<Tick>(sc.sigNum) * (static_cast<Tick>(p->ppq) * 4 / sc.sigDen) : barAt(p, launchAt);
    }
    sceneFollowAt_ = launchAt + std::max<Tick>(1, len);
  }
}

void AudioEngine::sceneStep(const Program* p) {
  if (!tPlaying_ || countInLeft_ > 0 || tMode_ != PlayMode::Song || !liveOn()) {
    return;
  }
  const double here = tickAt(p, anchorTick_, static_cast<double>(clock_));
  if (sceneFollowAt_ >= 0 && here >= static_cast<double>(sceneFollowAt_) - 1e-6) {
    const Tick at = sceneFollowAt_;
    sceneFollowAt_ = -1;
    const int k = sceneCur_;
    // The scenes in use: up to the last one with a clip.
    int n = 0;
    for (int j = 0; j < static_cast<int>(p->scenes.size()); ++j) {
      for (ObjectId id : p->scenes[static_cast<size_t>(j)].clips) {
        if (id != kNoId) {
          n = j + 1;
        }
      }
    }
    if (k >= 0 && k < static_cast<int>(p->scenes.size()) && n > 0) {
      int jump = 0;
      const FollowAction act = pickFollow(p->scenes[static_cast<size_t>(k)].follow, &jump);
      int to = -2;
      switch (act) {
        case FollowAction::None: break;
        case FollowAction::Stop: to = -1; break;
        case FollowAction::PlayAgain: to = k; break;
        case FollowAction::Previous: to = k <= 0 ? n - 1 : k - 1; break;
        case FollowAction::Next: to = k + 1 >= n ? 0 : k + 1; break;
        case FollowAction::First: to = 0; break;
        case FollowAction::Last: to = n - 1; break;
        case FollowAction::Any:
        case FollowAction::Other:
          liveRng_ = liveRng_ * 1664525u + 1013904223u;
          if (act == FollowAction::Other && n > 1) {
            to = static_cast<int>((liveRng_ >> 8) % static_cast<uint32_t>(n - 1));
            if (to >= k) {
              ++to;
            }
          } else {
            to = static_cast<int>((liveRng_ >> 8) % static_cast<uint32_t>(n));
          }
          break;
        case FollowAction::Jump: to = gl::clampSafe(jump, 0, static_cast<int>(p->scenes.size()) - 1); break;
        default: break;
      }
      if (to == -1) {
        for (const ProgLiveTrack& lt : p->liveTracks) {
          queueStopTrack(p, lt.track, at, at);
        }
      } else if (to >= 0) {
        launchSceneNow(p, to, at, at);
      }
    }
  }
  if (scenePendAt_ >= 0 && here >= static_cast<double>(scenePendAt_) - 1e-6) {
    const Tick at = scenePendAt_;
    scenePendAt_ = -1;
    scenePendUi_.store(-1, std::memory_order_relaxed);
    if (pendBpm_ > 0 && !hostTempo()) {  // the scene's tempo from here on (the clock counts again from here)
      anchorTick_ = here;
      clock_ = 0;
      sceneBpm_ = pendBpm_;
      sceneMap_.setConstant(sceneBpm_, p->ppq);
      lastMapSig_ = clockMap(p).signature();
    }
    if (pendNum_ > 0 && pendDen_ > 0) {  // its time signature: launch grids count its bars from here
      meterOv_ = true;
      meterOvAt_ = at;
      meterOvBeat_ = std::max<Tick>(1, static_cast<Tick>(p->ppq) * 4 / pendDen_);
      meterOvBar_ = meterOvBeat_ * pendNum_;
    }
    sceneBpmUi_.store(pendBpm_, std::memory_order_relaxed);
    sceneNumUi_.store(pendNum_, std::memory_order_relaxed);
    sceneDenUi_.store(pendDen_, std::memory_order_relaxed);
    sceneSerialUi_.fetch_add(1, std::memory_order_release);
  }
}

int AudioEngine::untilSceneEvent(const Program* p, int n) const {
  if (!tPlaying_ || countInLeft_ > 0 || tMode_ != PlayMode::Song || !liveOn() || (scenePendAt_ < 0 && sceneFollowAt_ < 0)) {
    return n;
  }
  const double here = tickAt(p, anchorTick_, static_cast<double>(clock_));
  double next = std::numeric_limits<double>::infinity();
  for (const Tick t : {scenePendAt_, sceneFollowAt_}) {
    if (t >= 0 && static_cast<double>(t) > here + 1e-6) {
      next = std::min(next, static_cast<double>(t));
    }
  }
  if (!std::isfinite(next)) {
    return n;
  }
  const int64_t s = sampleAt(p, anchorTick_, next) - clock_;
  return s >= 1 && s < n ? static_cast<int>(s) : n;
}

// The launched clips' times (and the scene's pending events) move by d ticks with the song position.
void AudioEngine::shiftLive(Tick d) {
  for (LiveTrack& st : liveTracks_) {
    st.origin += d, st.queuedAt += d, st.queuedOrigin += d, st.stopAt += d;
    if (st.followAt >= 0) {  // grid2-1118
      st.followAt += d;
    }
  }
  if (scenePendAt_ >= 0) {  // grid2-1118: the scene's events and meter move with it
    scenePendAt_ += d;
  }
  if (sceneFollowAt_ >= 0) {
    sceneFollowAt_ += d;
  }
  if (meterOv_) {
    meterOvAt_ += d;
  }
}

bool AudioEngine::rehomeTracks(const Program* p) {
  const int n = static_cast<int>(std::min<size_t>(p->trackKeys.size(), static_cast<size_t>(kMaxPlaylistTracks))), was = trackKeyCount_;
  const uint32_t* now = p->trackKeys.data();
  if (n == was && std::equal(trackKeys_, trackKeys_ + n, now)) return false;
  int to[kMaxPlaylistTracks];
  int shift = 0, found = 0;
  bool moved = false;
  for (int t = 0; t < was; ++t) {
    int at = t + shift;  // (mostly as far as the track above it)
    if (at < 0 || at >= n || now[at] != trackKeys_[t]) at = static_cast<int>(std::find(now, now + n, trackKeys_[t]) - now);
    to[t] = at < n ? at : -1;
    if (at < n) shift = at - t, ++found;
    moved = moved || to[t] != t;
  }
  std::copy(now, now + n, trackKeys_);
  trackKeyCount_ = n;
  if (!moved || found == 0) return false;  // (none of them: another song)
  uint8_t off[kMaxPlaylistTracks];
  std::copy(std::begin(liveTracks_), std::end(liveTracks_), std::begin(liveScratch_));
  std::copy(std::begin(arrOff_), std::end(arrOff_), std::begin(off));
  for (int t = 0; t < std::max(was, n); ++t) liveTracks_[t] = LiveTrack{}, arrOff_[t] = 0;
  for (int t = 0; t < was; ++t)
    if (to[t] >= 0) liveTracks_[to[t]] = liveScratch_[t], arrOff_[to[t]] = off[t];
  return true;
}

void AudioEngine::rehomeLive(const Program* p) {
  if (p->serial == liveSerial_) return;
  liveSerial_ = p->serial;
  const bool tracksMoved = rehomeTracks(p);
  const auto home = [&](int t) {  // where track t's launched (else queued) clip is now
    const LiveTrack& st = liveTracks_[t];
    for (ObjectId id : {st.active, st.queued}) {
      const int li = id != kNoId ? p->liveClipIndex(id) : -1;
      if (li < 0) continue;
      const int at = p->liveClips[static_cast<size_t>(li)].track;
      return at >= 0 && at < kMaxPlaylistTracks ? at : t;
    }
    return t;
  };
  bool any = tracksMoved;
  for (int t = 0; t < kMaxPlaylistTracks && !any; ++t) any = home(t) != t;
  if (!any) return;
  uint8_t off[kMaxPlaylistTracks];
  std::copy(std::begin(liveTracks_), std::end(liveTracks_), std::begin(liveScratch_));
  std::copy(std::begin(arrOff_), std::end(arrOff_), std::begin(off));
  int to[kMaxPlaylistTracks];
  for (int t = 0; t < kMaxPlaylistTracks; ++t) to[t] = home(t);
  const auto used = [&](int t) { return liveTracks_[t].active != kNoId || liveTracks_[t].queued != kNoId; };
  for (bool again = true; again;) {  // a track plays one clip: one moved onto a track that has its own stays where it was
    again = false;
    bool taken[kMaxPlaylistTracks] = {};
    for (int t = 0; t < kMaxPlaylistTracks; ++t)
      if (to[t] == t && used(t)) taken[t] = true;
    for (int t = 0; t < kMaxPlaylistTracks; ++t) {
      if (to[t] == t) continue;
      if (taken[to[t]]) to[t] = t, again = true;
      else taken[to[t]] = true;
    }
  }
  for (int t = 0; t < kMaxPlaylistTracks; ++t)
    if (to[t] != t) liveTracks_[t] = LiveTrack{}, arrOff_[t] = 0;
  for (int t = 0; t < kMaxPlaylistTracks; ++t)
    if (to[t] != t) liveTracks_[to[t]] = liveScratch_[t], arrOff_[to[t]] = off[t];
  for (int t = 0; t < kMaxPlaylistTracks; ++t) {  // (a track without live clips now is not told of below)
    liveActiveUi_[t].store(liveTracks_[t].active, std::memory_order_relaxed);
    liveQueuedUi_[t].store(liveTracks_[t].queued, std::memory_order_relaxed);
    liveOriginUi_[t].store(liveTracks_[t].origin, std::memory_order_relaxed);
    liveStopUi_[t].store(liveTracks_[t].stopQueued ? 1 : 0, std::memory_order_relaxed);
  }
  publishArrangementOff();
}

void AudioEngine::shiftTransport(double d) {
  if (d == 0) {
    return;
  }
  // fix-1119: the launched clips move with it now, and the next block does not take the shift for a jump of
  // the position (a launch handled in this drain, after the shift, already counts from the moved position:
  // it was moved a second time, a captured scene's copies queued a scene late instead of taking over at once).
  if (liveLastTick_ >= 0.0) {
    shiftLive(static_cast<Tick>(std::llround(d)));
    liveLastTick_ = std::max(0.0, liveLastTick_ + d);
  }
  anchorTick_ = std::max(0.0, anchorTick_ + d);
  curTick_ = std::max(0.0, curTick_ + d);
  startTick_ = std::max(0.0, startTick_ + d);
  if (pendJump_) {
    pendJumpTo_ = std::max(0.0, pendJumpTo_ + d);
  }
  if (loopB_ > loopA_) {
    loopA_ = std::max(0.0, loopA_ + d), loopB_ = std::max(0.0, loopB_ + d);
  }
  const double seek = seekTick_.load(std::memory_order_relaxed);
  if (seek > 0) {
    seekTick_.store(std::max(0.0, seek + d), std::memory_order_relaxed);
  }
  publishPos();
}

void AudioEngine::liveCommand(const Program* p, const Cmd& c) {
  if (p) rehomeLive(p);  // K-94
  const double here = tPlaying_ ? tickAt(p, anchorTick_, static_cast<double>(clock_)) : anchorTick_;
  const Tick now = std::max<Tick>(0, static_cast<Tick>(std::ceil(here - 1e-6)));
  if (c.kind == Cmd::LaunchScene) {  // grid2-1118
    launchSceneNow(p, c.pitch, now, -1);
    return;
  }
  if (c.kind == Cmd::LiveStopAll) {
    for (const auto& lt : p->liveTracks) {
      queueStopTrack(p, lt.track, now, -1);
    }
    return;
  }
  if (c.kind == Cmd::LiveStop) {
    queueStopTrack(p, c.pitch, now, -1);
    return;
  }
  const int li = p->liveClipIndex(c.id);
  if (li < 0) return;
  const ProgLiveClip& lc = p->liveClips[static_cast<size_t>(li)];
  const int ti = p->liveTrackIndex(lc.track);
  if (ti < 0 || lc.track < 0 || lc.track >= kMaxPlaylistTracks) return;
  const ProgLiveTrack& lt = p->liveTracks[static_cast<size_t>(ti)];
  LiveTrack& st = liveTracks_[lc.track];
  const PadMode pad = padOf(lc, lt);  // grid2-1118: the clip's own launch mode over the track's
  if (c.kind == Cmd::Release) {  // gate pads stop when released
    if (pad == PadMode::Gate && (st.active == lc.clip || st.queued == lc.clip)) {
      queueStopTrack(p, lc.track, now, -1);
    }
    if (pad == PadMode::Repeat && st.repeat == lc.clip) {  // grid-1118: Repeat stops repeating; the clip plays on
      st.repeat = kNoId;
      if (st.queued == lc.clip && st.active == lc.clip) st.queued = kNoId;
    }
    return;
  }
  if (pad == PadMode::Toggle) {
    if (st.queued == lc.clip) {  // second press before it started: cancel
      st.queued = kNoId;
      return;
    }
    if (st.active == lc.clip && !st.stopQueued) {
      queueStopTrack(p, lc.track, now, -1);
      return;
    }
  }
  queueLaunch(p, lc, lt, now, c.value > 0.5f, -1);
}

void AudioEngine::dispatchLive(const Program* p, int from, int to) {
  if (p) rehomeLive(p);  // K-94
  const int len = to - from;
  if (len <= 0) return;
  const int64_t c0 = clock_, c1 = clock_ + len;
  const double t0 = tickAt(p, anchorTick_, static_cast<double>(c0));
  const double t1 = tickAt(p, anchorTick_, static_cast<double>(c1));
  // grid-1118: the song position jumped (a loop wrap, a seek) while launched clips play over the arrangement:
  // their times move with it, so they play on in their own phase.
  if (tMode_ == PlayMode::Song && liveLastTick_ >= 0.0 && std::fabs(t0 - liveLastTick_) > 0.5) {
    shiftLive(static_cast<Tick>(std::llround(t0 - liveLastTick_)));
  }
  liveLastTick_ = t1;
  bool offChanged = false;
  // Live swing: as in dispatch (the previous block's amount, when this block follows it).
  const bool swingLive = p->swingLinked && p->liveGroove.active;
  const float swingPrev = swingLive && liveSwingSeenEnd_ == c0 && liveSwingSeenAnchor_ == anchorTick_ ? liveSwingSeen_ : -1.0f;
  if (swingLive) liveSwingSeen_ = p->modSwing, liveSwingSeenEnd_ = c1, liveSwingSeenAnchor_ = anchorTick_;
  const double spt = sr_ * 60.0 / (flatBpm(p) * p->ppq);
  auto sampleOf = [&](double tick) { return sampleAt(p, anchorTick_, tick); };
  // Plays content ticks of one clip between transport ticks [a, b).
  auto playPiece = [&](int li, Tick origin, double a, double b) {
    const ProgLiveClip& lc = p->liveClips[static_cast<size_t>(li)];
    const int64_t sa = std::max(c0, sampleOf(a)), sb = std::min(c1, sampleOf(b));
    if (sb <= sa) return;
    const double ca = a - static_cast<double>(origin), cb = b - static_cast<double>(origin);
    const double swingMargin = (p->swingLinked && p->liveGroove.active) ? p->liveGroove.cell : 0.0;
    auto it = std::lower_bound(lc.notes.begin(), lc.notes.end(), static_cast<Tick>(std::floor(ca - swingMargin)) - 1,
                               [](const ProgLiveClip::Ev& e, Tick t) { return e.e.on < t; });
    for (; it != lc.notes.end() && static_cast<double>(it->e.on) < cb + swingMargin + 1.0; ++it) {
      if (it->channel < 0 || static_cast<size_t>(it->channel) >= p->channels.size()) continue;
      const ProgChannel& ch = p->channels[static_cast<size_t>(it->channel)];
      int64_t s = sampleOf(static_cast<double>(origin) + liveNoteOnTick(p, ch, it->e));
      if (swingPrev >= 0.0f && (it->e.flags & kNoteSwingTiming) && sampleOf(a) < c0) {  // (the piece goes on from the block before)
        if (sampleOf(static_cast<double>(origin) + liveNoteOnTick(p, ch, it->e, swingPrev)) < sa) continue;
        s = std::max(s, sa);
      }
      if (s < sa || s >= sb) continue;
      if (!ch.rt || !ch.rt->gen || ch.rt->pendingCount >= kMaxPendingNotes) continue;
      // (the event as compiled, times shifted by `origin`: the audio thread never copies a NoteEv)
      startNote(p, ch, it->e, from + static_cast<int>(s - c0), absClock_ + from + (s - c0), spt, origin);
    }
    if ((!lc.audio.empty() || !lc.layerAudio.empty()) && livePieceCount_ < kMaxLivePieces)  // K-100: audio layers too
      livePieces_[livePieceCount_++] = {li, from + static_cast<int>(sa - c0), static_cast<int>(sb - sa),
                                        anchorTick_ - static_cast<double>(origin), sa};
  };
  for (const ProgLiveTrack& lt : p->liveTracks) {
    if (lt.track < 0 || lt.track >= kMaxPlaylistTracks || lt.clips.empty()) continue;
    LiveTrack& st = liveTracks_[lt.track];
    double cur = t0;
    for (int guard = 0; guard < 64 && (st.active != kNoId || st.queued != kNoId || st.stopQueued); ++guard) {
      int li = st.active != kNoId ? p->liveClipIndex(st.active) : -1;
      if (st.active != kNoId && li < 0) st.active = kNoId;  // the clip was deleted
      double next = t1;
      if (st.queued != kNoId) next = std::min(next, std::max(cur, static_cast<double>(st.queuedAt)));
      if (st.stopQueued) next = std::min(next, std::max(cur, static_cast<double>(st.stopAt)));
      const bool follows = li >= 0 && st.followAt >= 0;  // grid2-1118: the clip's follow action
      if (follows) {
        next = std::min(next, std::max(cur, static_cast<double>(st.followAt)));
      }
      Tick endT = 0;
      if (li >= 0) {
        endT = st.origin + p->liveClips[static_cast<size_t>(li)].length;
        next = std::min(next, std::max(cur, static_cast<double>(endT)));
      }
      if (li >= 0 && next > cur) playPiece(li, st.origin, cur, next);
      cur = next;
      if (cur >= t1) break;  // transitions at t1 happen in the next segment
      // Transitions due at `cur`.
      if (st.stopQueued && static_cast<double>(st.stopAt) <= cur + 1e-9) {
        st.active = kNoId;
        st.stopQueued = false;
        st.followAt = -1;
        if (tMode_ == PlayMode::Song && !arrOff_[lt.track]) arrOff_[lt.track] = 1, offChanged = true;  // grid-1118: silent until Back to arrangement
      }
      if (st.queued != kNoId && static_cast<double>(st.queuedAt) <= cur + 1e-9) {
        st.active = st.queued;
        st.origin = st.queuedOrigin;
        st.queued = kNoId;
        {  // grid2-1118: its follow action time counts from now; a legato clip past its end goes on in its loop
          const int ni = p->liveClipIndex(st.active);
          st.followAt = ni >= 0 ? followTick(p, p->liveClips[static_cast<size_t>(ni)], static_cast<Tick>(std::llround(cur))) : -1;
          if (ni >= 0) {
            const Tick len = std::max<Tick>(1, p->liveClips[static_cast<size_t>(ni)].length);
            const Tick behind = static_cast<Tick>(std::floor(cur)) - st.origin;
            if (behind >= len && !p->liveClips[static_cast<size_t>(ni)].once) {
              st.origin += behind / len * len;
            }
          }
        }
        if (!arrOff_[lt.track]) arrOff_[lt.track] = 1, offChanged = true;  // grid-1118: the clip grid has the track now
        if (st.repeat != kNoId && st.repeat == st.active) {  // grid-1118: Repeat held: again on the next grid line
          const int ri = p->liveClipIndex(st.repeat);
          const Tick len = ri >= 0 ? p->liveClips[static_cast<size_t>(ri)].length : 1;
          const LaunchGrid g0 = ri >= 0 ? gridOf(p->liveClips[static_cast<size_t>(ri)], lt) : lt.launch;  // grid2-1118: the clip's own
          const LaunchGrid g = g0 == LaunchGrid::Now ? LaunchGrid::Step : g0;
          st.queued = st.repeat;
          st.queuedAt = liveGridLine(p, g, len, st.queuedAt + 1, true);
          st.queuedOrigin = st.queuedAt;
        }
      } else if (follows && st.active == p->liveClips[static_cast<size_t>(li)].clip && cur >= static_cast<double>(st.followAt) - 1e-9) {
        // grid2-1118: the clip's follow action, A or B by their chances (at its time: no launch grid).
        const Tick at = st.followAt;
        st.followAt = -1;
        int jump = 0;
        const FollowAction act = pickFollow(p->liveClips[static_cast<size_t>(li)].follow, &jump);
        int to = -2;
        if (act == FollowAction::Stop) {
          to = -1;
        } else if (act == FollowAction::PlayAgain) {
          to = li;
        } else if (act != FollowAction::None) {
          to = followTarget(p, lt, li, act, jump);
        }
        if (to == -1) {
          st.active = kNoId;
          if (tMode_ == PlayMode::Song && !arrOff_[lt.track]) {
            arrOff_[lt.track] = 1, offChanged = true;
          }
        } else if (to >= 0) {
          const ProgLiveClip& nc = p->liveClips[static_cast<size_t>(to)];
          st.active = nc.clip;
          if (!nc.legato || to == li) {  // (a legato clip takes over the play position)
            st.origin = at;
          }
          const Tick nlen = std::max<Tick>(1, nc.length);
          if (at - st.origin >= nlen) {  // (past its end: on in its loop)
            st.origin += (at - st.origin) / nlen * nlen;
          }
          st.followAt = followTick(p, nc, at);
        }
      } else if (li >= 0 && st.active == p->liveClips[static_cast<size_t>(li)].clip && cur >= static_cast<double>(endT) - 1e-9) {
        // Follow action at the clip end (grid2-1118: a clip with its own follow actions loops on to them).
        const int n = static_cast<int>(lt.clips.size());
        int pos = 0;
        for (int k = 0; k < n; ++k)
          if (lt.clips[static_cast<size_t>(k)] == li) pos = k;
        int nextPos = -1;
        const FollowMode fm = p->liveClips[static_cast<size_t>(li)].once ? FollowMode::Once
                              : p->liveClips[static_cast<size_t>(li)].follow.on && followOn_.load(std::memory_order_relaxed) ? FollowMode::Loop
                                                                                                                              : lt.follow;
        switch (fm) {  // (a one-shot stops)
          case FollowMode::Loop: nextPos = pos; break;
          case FollowMode::Once: nextPos = -1; break;
          case FollowMode::Next: nextPos = (pos + 1) % n; break;
          case FollowMode::NextHold: nextPos = std::min(pos + 1, n - 1); break;
          case FollowMode::NextStop: nextPos = pos + 1 < n ? pos + 1 : -1; break;
          case FollowMode::Random:
          case FollowMode::Shuffle:
            liveRng_ = liveRng_ * 1664525u + 1013904223u;
            nextPos = static_cast<int>((liveRng_ >> 8) % static_cast<uint32_t>(n));
            if (lt.follow == FollowMode::Shuffle && n > 1 && nextPos == pos) nextPos = (nextPos + 1) % n;
            break;
          default: nextPos = pos; break;
        }
        if (nextPos < 0) {
          st.active = kNoId;
          st.followAt = -1;
        } else {
          const int ni = lt.clips[static_cast<size_t>(nextPos)];
          st.active = p->liveClips[static_cast<size_t>(ni)].clip;
          st.origin = endT;
          if (ni != li) {  // grid2-1118
            st.followAt = followTick(p, p->liveClips[static_cast<size_t>(ni)], endT);
          }
        }
      }
    }
  }
  for (const ProgLiveTrack& lt : p->liveTracks)
    if (lt.track >= 0 && lt.track < kMaxPlaylistTracks) {
      liveOriginUi_[lt.track].store(liveTracks_[lt.track].origin, std::memory_order_relaxed);
      liveActiveUi_[lt.track].store(liveTracks_[lt.track].active, std::memory_order_relaxed);
      liveQueuedUi_[lt.track].store(liveTracks_[lt.track].queued, std::memory_order_relaxed);
      liveStopUi_[lt.track].store(liveTracks_[lt.track].stopQueued ? 1 : 0, std::memory_order_relaxed);
    }
  if (offChanged) publishArrangementOff();
}

void AudioEngine::evaluateLink(const Program* p, const ProgLink& l, int n, double* vars) {
  float src = 0;
  if (l.srcMacro >= 0) {  // K-169: a channel's macro; K-245: or a mixer track's; K-100: or a performance macro
    src = l.srcChannel >= 0 ? p->channels[static_cast<size_t>(l.srcChannel)].macroLive[static_cast<size_t>(l.srcMacro)]
          : l.srcMixer >= 0 ? p->mixer[static_cast<size_t>(l.srcMixer)].macroLive[static_cast<size_t>(l.srcMacro)]
                            : p->perfMacroLive[static_cast<size_t>(std::min(l.srcMacro, kPerfMacros - 1))];
  } else if (l.srcChannel >= 0) {
    const ChannelRuntime* r = p->channels[static_cast<size_t>(l.srcChannel)].rt.get();
    if (!r) return;
    src = r->ctl[l.output];
  } else {
    const EffectRuntime* r = p->mixer[static_cast<size_t>(l.srcMixer)].slots[static_cast<size_t>(l.srcSlot)].rt.get();
    if (!r) return;
    src = r->ctl[l.output];
  }
  LinkRuntime& lr = *l.rt;
  const double in = l.invert ? 1.0 - std::clamp(static_cast<double>(src), 0.0, 1.0) : static_cast<double>(src);
  double y;
  if (l.curve == ModCurve::Formula) {
    vars[0] = in;
    vars[1] = l.base;
    y = l.formula.eval(vars, &lr.rng);
  } else {
    y = applyModCurve(l.curve, in, l.curveSteps, l.curveBend, nullptr, 0, l.curveTable.get());
  }
  y = y < 0 ? 0 : (y > 1 ? 1 : y);
  double target = l.min + y * (l.max - l.min);
  const double was = lr.value;
  if (lr.value < 0 || l.smoothMs <= 0) {
    lr.value = target;
  } else {
    double coef = 1.0 - std::exp(-static_cast<double>(n) / (l.smoothMs * 0.001 * sr_));
    lr.value += (target - lr.value) * coef;
  }
  if (lr.value != was) linkLinkMoved_ = true;  // K-142 (0.7.8 close)
  applyLinkValue(p, l, lr.value);
}

// K-142 (0.7.8 follow-up): whether a stopped block at rest may be longer than a control block. Not with
// what moves by itself from one control block to the next whatever the values: the LFO board, formula
// links (the time, their random numbers), the host's macros and parameters, recorded event lanes.
bool AudioEngine::longRestProgram(const Program* p) {
  if (p == longProg_) return longOk_;
  longProg_ = p;
  longOk_ = p->lfoOps.empty() && !p->hasMacros && !p->hasHostBank && !p->hasEventLanes && p->midiOrder.empty();
  for (const ProgLink& l : p->links)
    if (l.curve == ModCurve::Formula) longOk_ = false;
  return longOk_;
}

void AudioEngine::evaluateLinks(const Program* p, int n, double blockTick, double eventTick) {
  const uint64_t changesBefore = linkChanges_;  // K-142 (follow-up)
  linkLinkMoved_ = false;
  struct Settled {
    AudioEngine& e;
    uint64_t before;
    ~Settled() {
      e.linksSettled_ = e.linkChanges_ == before;
      e.linksStill_ = e.linksSettled_ && !e.linkLinkMoved_;  // K-142 (0.7.8 close)
    }
  } settled{*this, changesBefore};
  ++ctlStamp_;  // K-247
  double vars[4] = {0, 0, static_cast<double>(absClock_) / sr_, blockTick / std::max(1, p->ppq)};
  if (p->movesCc)  // what nothing moves in this block rests at the channel's own value
    for (const ProgChannel& c : p->channels)
      for (const ProgChannel::Cc& x : c.cc) x.live = x.base;
  for (const ProgLink& l : p->links)
    if (!l.late) evaluateLink(p, l, n, vars);  // (K-247: late links run in the LFO pass)
  if (p->hasHostBank) applyHostBank(p);  // J-131
  // PH-09: host macros (the plugin's host parameters), before automation clips.
  if (p->hasMacros)
    for (size_t k = 0; k < p->macros.size(); ++k) {
      const float v = macro_[k].load(std::memory_order_relaxed);
      if (p->macros[k].valid && v >= 0.f) applyLinkValue(p, p->macros[k].target, v > 1.f ? 1.0 : static_cast<double>(v));
    }
  applyAutomation(p, blockTick, eventTick, false);
  if (p->movesCc) applyCcLanes(p, ccTick(p, 0, blockTick), blockTick);
  if (!p->lfoOps.empty()) runLfoPass(p, n, blockTick, vars);  // K-247: the board's LFOs, around what the above set
  updateStripGains(p);
}

// --- K-247: the LFO board ------------------------------------------------------

void AudioEngine::runLfoPass(const Program* p, int n, double blockTick, double* vars) {
  for (const ProgLfoOp& op : p->lfoOps) {
    switch (op.kind) {
      case ProgLfoOp::Eval: evaluateLfo(p, p->lfos[static_cast<size_t>(op.index)], n, blockTick); break;
      case ProgLfoOp::Target: applyLfoTarget(p, p->lfoTargets[static_cast<size_t>(op.index)], n); break;
      case ProgLfoOp::Late: evaluateLink(p, p->links[static_cast<size_t>(op.index)], n, vars); break;
    }
  }
}

void AudioEngine::evaluateLfo(const Program* p, const ProgLfo& f, int n, double blockTick) {
  LfoRuntime& r = *f.rt;
  const uint32_t pending = r.restartPending.exchange(0, std::memory_order_relaxed);
  const bool restart = pending != 0;
  if (f.kind == LfoKind::Envelope) {  // K-476 M2
    evaluateEnvelope(p, f, n, pending);
    return;
  }
  const double depth = std::clamp(static_cast<double>(f.live[0]), 0.0, 1.0);
  const double offset = std::clamp(static_cast<double>(f.live[1]), -1.0, 1.0);
  const double phase0 = std::clamp(static_cast<double>(f.live[2]), 0.0, 360.0) / 360.0;
  const double smoothMs = std::clamp(static_cast<double>(f.live[3]), 0.0, 500.0);
  const int note = std::clamp(static_cast<int>(std::lround(f.live[5])), 0, lfo::kRateCount - 1);
  const double beats = lfo::rateBeats(note, f.rateKind);
  const double bpm = std::max(1.0, flatBpm(p));
  const double hz = f.tempoSync ? bpm / 60.0 / beats : std::clamp(static_cast<double>(f.live[4]), static_cast<double>(lfo::kMinHz), static_cast<double>(lfo::kMaxHz));
  const double secs = static_cast<double>(n) / sr_;
  const bool playing = tPlaying_ && countInLeft_ <= 0;
  double ph = 0;
  uint64_t cyc = 0;
  double x = 0;  // 0.7.8: the whole position in cycles (Chaos's walk, Random's trigger number)
  // A Random source on the Note trigger counts the notes (every one a new value, never restarted).
  const bool noteSteps = f.kind == LfoKind::Random && f.trigger == RandomTrigger::Note;
  if (noteSteps) r.notes += pending;
  if ((f.restart == LfoRestart::OnPlay || f.restart == LfoRestart::EachBar) && playing) {
    // Locked to the song position: the same movement on every play, loop, export and computer.
    // (0.7.8: Each bar: the same, from the start of every bar.)
    const double ppq = std::max(1, p->ppq);
    double tick = blockTick;
    if (f.restart == LfoRestart::EachBar) {
      const double bar = std::max<double>(1.0, static_cast<double>(p->barTicks));
      tick = blockTick - std::floor(blockTick / bar) * bar;
    }
    double cycles = f.tempoSync ? tick / ppq / beats : tick / ppq * 60.0 / bpm * hz;
    cycles += phase0;
    if (cycles < 0) cycles = 0;
    cyc = static_cast<uint64_t>(cycles);
    ph = cycles - static_cast<double>(cyc);
    x = cycles;
    r.phase = ph - phase0 - std::floor(ph - phase0);
    r.cycle = cyc;
    if (!r.wasPlaying || blockTick < r.lastTick) r.fadeStart = blockTick;  // a new play or a loop back
    r.fade = f.tempoSync ? (blockTick - r.fadeStart) / (ppq * 4.0) : (blockTick - r.fadeStart) / ppq * 60.0 / bpm;
    r.wasPlaying = true;
  } else {
    // Free, Each note, and On play while stopped: its own clock from where it was.
    if ((restart && !noteSteps) || !r.started) {
      r.phase = 0;
      r.cycle = 0;
      r.fade = 0;
    } else {
      r.phase += secs * hz;
      if (r.phase >= 1.0) {
        const double w = std::floor(r.phase);
        r.cycle += static_cast<uint64_t>(w);
        r.phase -= w;
      }
      r.fade += f.tempoSync ? secs * bpm / 60.0 / 4.0 : secs;
    }
    const double total = r.phase + phase0;
    cyc = r.cycle + static_cast<uint64_t>(total);
    ph = total - std::floor(total);
    x = static_cast<double>(r.cycle) + total;
    r.wasPlaying = false;
  }
  r.lastTick = blockTick;
  float raw;
  if (f.kind == LfoKind::Chaos) {
    raw = lfo::chaosValue(f.seed, x, std::clamp(f.live[6], 0.0f, 1.0f));
  } else if (f.kind == LfoKind::Random) {
    // The trigger number: steps of the clock (Tempo, Hz), notes counted (Note) or Roll presses (Roll).
    const uint64_t step = noteSteps ? r.notes : f.trigger == RandomTrigger::Roll ? f.roll : cyc;
    raw = lfo::randomSample(f.seed, step, f.centred, f.quantise);
    x = static_cast<double>(step) + (noteSteps || f.trigger == RandomTrigger::Roll ? 0.0 : ph);
  } else {
    raw = lfo::shapeValue(f.shape, ph, cyc, f.pulseWidth, f.randomSteps, f.seed, f.table.get());
  }
  const float fade = f.fadeIn > 0 ? static_cast<float>(std::min(1.0, r.fade / static_cast<double>(f.fadeIn))) : 1.0f;
  const double v = lfo::shapeOutput(raw, static_cast<float>(depth), static_cast<float>(offset), f.unipolar, fade);
  if (!r.started || smoothMs <= 0) {
    r.smooth = v;
  } else {
    r.smooth += (v - r.smooth) * (1.0 - std::exp(-static_cast<double>(n) / (smoothMs * 0.001 * sr_)));
  }
  r.started = true;
  f.value = static_cast<float>(r.smooth);
  r.display.store(f.value, std::memory_order_relaxed);
  r.phaseUi.store(static_cast<float>(ph), std::memory_order_relaxed);
  r.xUi.store(x, std::memory_order_relaxed);
  r.running.store(true, std::memory_order_relaxed);
}

// K-476 M2: an Envelope. Its gate is open while a note of its channel (any channel: noteChannel -1) is
// held: the held-key set every note path keeps (NoteActivity: note-ons, releases, cuts, pedal, stop);
// each note start (restartNoteLfos) triggers it, with that channel's latest velocity. Allocation-free.
void AudioEngine::evaluateEnvelope(const Program* p, const ProgLfo& f, int n, uint32_t triggers) {
  LfoRuntime& r = *f.rt;
  bool gate = false;
  float vel = 0;
  auto look = [&](const ProgChannel& ch) {
    if (!ch.rt) return;
    if ((ch.rt->keys.bits(0) | ch.rt->keys.bits(1)) == 0) return;
    gate = true;
    vel = std::max(vel, ch.rt->keys.lastVelocity());
  };
  if (f.noteChannel >= 0) {
    if (static_cast<size_t>(f.noteChannel) < p->channels.size()) look(p->channels[static_cast<size_t>(f.noteChannel)]);
  } else {
    for (const ProgChannel& ch : p->channels) look(ch);
  }
  lfo::EnvSettings es;
  es.attackMs = f.live[7], es.decayMs = f.live[8], es.sustain = f.live[9], es.releaseMs = f.live[10];
  es.legato = f.legato, es.velAmount = f.velAmount;
  const double level = lfo::envAdvance(r.env, es, gate, triggers != 0 && gate, vel, static_cast<double>(n) / sr_);
  const double depth = std::clamp(static_cast<double>(f.live[0]), 0.0, 1.0);
  const double offset = std::clamp(static_cast<double>(f.live[1]), -1.0, 1.0);
  const double v = std::clamp(level * depth + offset, 0.0, 1.0);
  const double smoothMs = std::clamp(static_cast<double>(f.live[3]), 0.0, 500.0);
  if (!r.started || smoothMs <= 0) r.smooth = v;
  else r.smooth += (v - r.smooth) * (1.0 - std::exp(-static_cast<double>(n) / (smoothMs * 0.001 * sr_)));
  r.started = true;
  f.value = static_cast<float>(r.smooth);
  r.display.store(f.value, std::memory_order_relaxed);
  r.phaseUi.store(static_cast<float>(static_cast<int>(r.env.stage)), std::memory_order_relaxed);  // (the card: the stage)
  r.xUi.store(level, std::memory_order_relaxed);
  r.running.store(true, std::memory_order_relaxed);
}

void AudioEngine::applyLfoTarget(const Program* p, const ProgLfoTarget& t, int n) {
  LinkRuntime& rt = *t.target.rt;
  // The value the LFOs move around: what a link or automation set in this block, else the knob's own.
  double base = rt.appliedStamp == ctlStamp_ ? rt.appliedNorm : t.target.base;
  double add = 0;
  bool any = false, absolute = false;
  double absValue = 0;
  for (const ProgLfoLink& k : t.links) {
    const ProgLfo& f = p->lfos[static_cast<size_t>(k.lfo)];
    if (!f.on) continue;  // an LFO switched off leaves its targets alone
    lfo::LinkShape s;
    s.amount = k.amount, s.min = k.min, s.max = k.max, s.mode = k.mode, s.direction = k.direction;
    s.invert = k.invert, s.unipolar = f.unipolar, s.curve = k.curve;
    s.steps = k.curveSteps, s.bend = k.curveBend, s.table = k.curveTable.get();
    const double y = lfo::linkValue(s, f.value);
    LfoLinkRuntime& lr = *k.rt;
    if (!lr.started || k.smoothMs <= 0) lr.value = y;
    else lr.value += (y - lr.value) * (1.0 - std::exp(-static_cast<double>(n) / (k.smoothMs * 0.001 * sr_)));
    lr.started = true;
    any = true;
    if (k.mode == kModAbsolute) absolute = true, absValue = lr.value;
    else add += lr.value;
  }
  if (!any) {
    rt.lfoMoved.store(false, std::memory_order_relaxed);  // K-476 M3: (its knob no longer shows a board source)
    return;
  }
  const double soft = std::clamp(rt.appliedStamp == ctlStamp_ ? rt.appliedNorm : t.target.base, 0.0, 1.0);  // (without the board)
  if (absolute) base = absValue;
  const double out = std::clamp(base + add, 0.0, 1.0);
  rt.baseDisplay.store(static_cast<float>(t.target.desc.fromNormalized(std::clamp(base, 0.0, 1.0))), std::memory_order_relaxed);
  rt.lfoMoved.store(true, std::memory_order_relaxed);
  applyLinkValue(p, t.target, out);
  // K-476 M3: an installed plugin's parameter: the plugin hears the value without the board's sources
  // as its own (Generator / Effect::linkBase), when it takes the rest as modulation.
  const ProgLink& l = t.target;
  if (l.kind == ProgLink::ChanPlugin) {
    const ProgChannel& c = p->channels[static_cast<size_t>(l.chan)];
    if (c.rt && c.rt->gen) c.rt->gen->linkBase(l.param, static_cast<float>(l.desc.fromNormalized(soft)));
  } else if (l.kind == ProgLink::SlotParam) {
    const ProgSlot& sl = p->mixer[static_cast<size_t>(l.mixer)].slots[static_cast<size_t>(l.slot)];
    if (sl.rt && sl.rt->fx) sl.rt->fx->linkBase(l.param, static_cast<float>(l.desc.fromNormalized(soft)));
  }
}

void AudioEngine::restartNoteLfos(const Program* p, const ProgChannel& ch) {
  if (p->lfos.empty() || p->channels.empty()) return;
  const int ci = static_cast<int>(&ch - p->channels.data());
  for (const ProgLfo& f : p->lfos)
    if (f.restart == LfoRestart::EachNote && (f.noteChannel < 0 || f.noteChannel == ci) && f.rt)  // (-1: every channel)
      f.rt->restartPending.fetch_add(1, std::memory_order_relaxed);
}

namespace {
// J-210: a step of recorded events lands on the first sample at or after its
// tick; the tick of that sample may fall a rounding error short of the step.
constexpr double kEventTickEps = 1e-6;
}  // namespace

void AudioEngine::applyAutomation(const Program* p, double blockTick, double eventTick, bool eventsOnly) {
  auto apply = [&](const ProgAutoLane& a, double t) {
    if (a.target.kind == ProgLink::ChanCc) return;  // applyCcLanes
    if (a.target.rt && a.target.rt->held.load(std::memory_order_relaxed)) {  // N59-01: held by hand (the live builder's override)
      if (!eventsOnly) applyLinkValue(p, a.target, static_cast<double>(a.target.rt->heldValue.load(std::memory_order_relaxed)));
      return;
    }
    if (!a.events) {
      if (!eventsOnly) applyLinkValue(p, a.target, a.lane.valueAt(t));
      return;
    }
    t += eventTick - blockTick + kEventTickEps;
    if (a.lane.sendsAt(t)) applyLinkValue(p, a.target, a.lane.valueAt(t));  // else the parameter keeps its value
  };
  // Automation clips (arrangement): the value at this control block's song
  // position; applied after the controller links, so automation wins.
  if (tMode_ == PlayMode::Song)
    for (const ProgAutoLane& a : p->autos) apply(a, blockTick);
  // Pattern automation: the selected pattern (pattern mode) or the launched
  // clips (live mode), at their content position.
  if (tMode_ == PlayMode::Pattern) {
    if (const ProgPattern* pat = p->pattern(tPattern_))
      for (const ProgAutoLane& a : pat->autos) apply(a, blockTick);
  }
  if (liveOn() && tPlaying_) {  // grid-1118: under the clip grid in song mode too
    for (const ProgLiveTrack& lt : p->liveTracks) {
      const LiveTrack& st = liveTracks_[lt.track];
      if (st.active == kNoId) continue;
      int li = p->liveClipIndex(st.active);
      if (li < 0) continue;
      const double rel = blockTick - static_cast<double>(st.origin);
      if (rel < 0) continue;
      for (const ProgAutoLane& a : p->liveClips[static_cast<size_t>(li)].autos) apply(a, rel);
    }
  }
}

// The lanes and clips of the channels' MIDI controllers, at `tick` (ccTick). Stopped, they rest at the channel's own
// values, as the sustain pedal does: a song that stops in a quiet passage leaves no silent instrument under the keys.
void AudioEngine::applyCcLanes(const Program* p, double tick, double blockTick) {
  auto apply = [&](const ProgAutoLane& a, double t) {
    if (a.target.kind != ProgLink::ChanCc) return;
    const bool held = a.target.rt && a.target.rt->held.load(std::memory_order_relaxed);  // N59-01
    if (held) applyLinkValue(p, a.target, static_cast<double>(a.target.rt->heldValue.load(std::memory_order_relaxed)));
    else if (tPlaying_) applyLinkValue(p, a.target, a.lane.valueAt(t));
  };
  if (tMode_ == PlayMode::Song) {
    for (const ProgAutoLane& a : p->autos) apply(a, tick);
  } else if (tMode_ == PlayMode::Pattern) {
    if (const ProgPattern* pat = p->pattern(tPattern_))
      for (const ProgAutoLane& a : pat->autos) apply(a, tick);
  }
  if (!liveOn() || !tPlaying_) return;
  for (const ProgLiveTrack& lt : p->liveTracks) {
    const LiveTrack& st = liveTracks_[lt.track];
    const int li = st.active == kNoId ? -1 : p->liveClipIndex(st.active);
    const double rel = std::max(tick, tMode_ == PlayMode::Live ? tick : blockTick) - static_cast<double>(st.origin);  // (song mode: over a wrap too)
    if (li < 0 || rel < 0) continue;
    for (const ProgAutoLane& a : p->liveClips[static_cast<size_t>(li)].autos) apply(a, rel);
  }
}

// The controllers between two control blocks: their own values, what the links last gave them, then the lanes. One that
// something else moves waits for the next control block (Cc::onGrid).
void AudioEngine::evaluateCc(const Program* p, double tick, double blockTick) {
  for (const ProgChannel& c : p->channels)
    for (const ProgChannel::Cc& x : c.cc) x.live = x.base;
  for (const ProgLink& l : p->links)
    if (l.kind == ProgLink::ChanCc && !l.late && l.rt && l.rt->value >= 0) applyLinkValue(p, l, l.rt->value);
  applyCcLanes(p, tick, blockTick);
}

int AudioEngine::untilEventStep(const Program* p, int n) const {
  if (!tPlaying_ || countInLeft_ > 0 || (tMode_ != PlayMode::Song && tMode_ != PlayMode::Pattern)) return n;
  double anchor = anchorTick_;
  int64_t clock = clock_;
  if (tLoop_ && sampleAt(p, anchor, transportEnd(p)) <= clock) {  // the block starts with the loop wrap
    anchor = pendJump_ ? pendJumpTo_ : loopStart(p);
    clock = 0;
  }
  const double t0 = tickAt(p, anchor, static_cast<double>(clock)) + kEventTickEps;
  double next = std::numeric_limits<double>::infinity();
  auto scan = [&](const std::vector<ProgAutoLane>& v) {
    for (const ProgAutoLane& a : v)
      if (a.events) next = std::min(next, a.lane.nextEventStep(t0));
  };
  if (tMode_ == PlayMode::Song) {
    scan(p->autos);
  } else if (const ProgPattern* pat = p->pattern(tPattern_)) {
    scan(pat->autos);
  }
  if (tLoop_) next = std::min(next, transportEnd(p));  // the next pass starts on its own block
  if (!std::isfinite(next)) return n;
  const int64_t s = sampleAt(p, anchor, next) - clock;
  return s >= 1 && s < n ? static_cast<int>(s) : n;
}

bool AudioEngine::gainOnlyLane(const Program* p, const ProgAutoLane& a) {
  if (a.events) {
    return false;
  }
  switch (a.target.kind) {
    case ProgLink::ChanVolume:
    case ProgLink::ChanPan:
    case ProgLink::MixVolume: return true;
    case ProgLink::MixPan: return !p->roomOf(p->mixer[static_cast<size_t>(a.target.mixer)]).on;  // (the Stage room's reflections read the pan)
    default: return false;
  }
}

bool AudioEngine::stepLane(const Program* p, const ProgAutoLane& a) {
  if (a.events) return false;
  if (a.target.kind == ProgLink::ChanPlugin) {
    const auto& rt = p->channels[static_cast<size_t>(a.target.chan)].rt;
    return rt && rt->gen && rt->gen->takesParamSteps();
  }
  if (a.target.kind == ProgLink::SlotParam) {
    const auto& rt = p->mixer[static_cast<size_t>(a.target.mixer)].slots[static_cast<size_t>(a.target.slot)].rt;
    return rt && rt->fx && rt->fx->takesParamSteps();
  }
  return false;
}

bool AudioEngine::ccLane(const Program* p, const ProgAutoLane& a) {
  return !a.events && a.target.kind == ProgLink::ChanCc && !p->manyCc;
}

int AudioEngine::settledGridBlock(const Program* p, int n, bool& stepped) const {
  const int grid = kControlBlock;
  stepped = false;
  if (!tPlaying_ || countInLeft_ > 0 || tMode_ != PlayMode::Song || lastGridTick_ < 0) return grid;
  if (!p->links.empty() || p->hasMacros || p->hasHostBank || p->hasEventLanes || !p->lfoOps.empty()) return grid;
  // K-684: under the clip grid a launched clip's automation moves too, and a launch can come at any point of the block.
  if (liveOn() && std::any_of(p->liveClips.begin(), p->liveClips.end(), [](const ProgLiveClip& c) { return !c.autos.empty(); })) return grid;
  double anchor = anchorTick_;
  int64_t clock = clock_;
  if (tLoop_ && sampleAt(p, anchor, transportEnd(p)) <= clock) return grid;  // the block starts with the loop wrap
  int len = std::min(n, kMaxGainSteps * grid) / grid * grid;
  const double t0 = tickAt(p, anchor, static_cast<double>(clock));
  double t1 = tickAt(p, anchor, static_cast<double>(clock + len));
  const double lo = std::min(lastGridTick_, t0);
  double hi = std::max(t1, lastGridTick_);
  // (ends on multiples of kStepBlock from where playback started, so that buffer sizes share them)
  const int toStep = kStepBlock - static_cast<int>((clock % grid == 0 ? clock : absClock_) % kStepBlock);
  if (len > toStep && std::any_of(p->autos.begin(), p->autos.end(), [&](const ProgAutoLane& a) { return !a.lane.constantBetween(lo, hi) && (stepLane(p, a) || ccLane(p, a)); })) {
    len = toStep;
    t1 = tickAt(p, anchor, static_cast<double>(clock + len));
    hi = std::max(t1, lastGridTick_);
  }
  if (tLoop_ && t1 >= transportEnd(p)) return grid;  // a wrap inside: as before
  // A lane that holds still here may hold another value where a jump lands, and the block's ticks follow from its start
  // only while nothing jumps inside it.
  if (pendJump_) return grid;
  if (markerActions(p)) {
    const ProgMarkerEvent* e = nextMarkerEvent(p, t0 - 1e-6);
    if (e && e->tick <= t1 + 1e-6) return grid;
  }
  bool moving = false;
  int stepLanes = 0;
  for (const ProgAutoLane& a : p->autos) {
    if (a.lane.constantBetween(lo, hi)) {
      continue;
    }
    if (stepLane(p, a) && ++stepLanes <= kMaxStepLanes) {
      moving = true;
      continue;
    }
    // K-317: a lane that moves only a strip gain is evaluated per control block inside the block.
    if (!gainOnlyLane(p, a) && !ccLane(p, a)) {
      return grid;
    }
    moving = true;
  }
  stepped = moving;
  return len;
}

void AudioEngine::stepGains(const Program* p, double anchor, int64_t clock, int n) {
  auto keep = [p](int j) {
    for (const ProgChannel& c : p->channels) {
      if (c.stripLinked) {
        c.steps.l[j] = c.gainL;
        c.steps.r[j] = c.gainR;
      }
    }
    for (const ProgMixer& m : p->mixer) {
      if (m.stripLinked) {
        m.steps.l[j] = m.gainL;
        m.steps.r[j] = m.gainR;
        m.steps.xl[j] = m.xlr;
        m.steps.xr[j] = m.xrl;
      }
    }
  };
  keep(0);  // the grid evaluation at the block's start
  for (int j = 1; j * kControlBlock < n && j < kMaxGainSteps; ++j) {
    // The other lanes hold their values (settledGridBlock): the gain lanes alone, as evaluateLinks would.
    const double t = tickAt(p, anchor, static_cast<double>(clock + static_cast<int64_t>(j) * kControlBlock));
    for (const ProgAutoLane& a : p->autos) {
      if (gainOnlyLane(p, a)) {
        const bool held = a.target.rt && a.target.rt->held.load(std::memory_order_relaxed);  // N59-01
        applyLinkValue(p, a.target, held ? static_cast<double>(a.target.rt->heldValue.load(std::memory_order_relaxed)) : a.lane.valueAt(t));
      }
    }
    updateStripGains(p);
    keep(j);
    lastGridTick_ = t;
  }
}

std::vector<float>& AudioEngine::stepTarget(const Program* p, int node, int slot) {
  return slot < 0 ? p->channels[static_cast<size_t>(node)].live.params : p->mixer[static_cast<size_t>(node)].slots[static_cast<size_t>(slot)].live.params;
}

void AudioEngine::stepParams(const Program* p, double anchor, int64_t clock, int n) {
  for (const ProgAutoLane& a : p->autos) {
    if (a.covered || !stepLane(p, a)) continue;
    const ProgLink& l = a.target;
    const bool channel = l.kind == ProgLink::ChanPlugin;
    const int node = channel ? l.chan : l.mixer, slot = channel ? -1 : l.slot;
    const std::vector<float>& live = stepTarget(p, node, slot);
    if (static_cast<size_t>(l.param) >= live.size()) continue;
    float last = live[static_cast<size_t>(l.param)];
    for (int at = kControlBlock; at < n && paramStepCount_ < kMaxSteps; at += kControlBlock) {
      const bool held = l.rt && l.rt->held.load(std::memory_order_relaxed);
      const float v = linkValue(l, held ? static_cast<double>(l.rt->heldValue.load(std::memory_order_relaxed)) : a.lane.valueAt(tickAt(p, anchor, static_cast<double>(clock + at))));
      if (v == last) continue;
      paramSteps_[static_cast<size_t>(paramStepCount_++)] = {node, slot, {l.param, at, v}};
      last = v;
      ++linkChanges_;
      if (channel) p->channels[static_cast<size_t>(node)].liveMoved = true;  // a resting instrument wakes for it
    }
  }
}

void AudioEngine::stepCc(const Program* p, double anchor, int64_t clock, int n) {
  for (int at = kControlBlock; at < n; at += kControlBlock) {
    const double end = static_cast<double>(clock + at + kControlBlock) - 0.5;  // (ccTick)
    applyCcLanes(p, tickAt(p, anchor, end), tickAt(p, anchor, static_cast<double>(clock + at)));
    applyChannelCc(p, at);
  }
}

void AudioEngine::keepSteps(const Program* p) {
  for (int i = 0; i < paramStepCount_; ++i) {
    const NodeStep& s = paramSteps_[static_cast<size_t>(i)];
    stepTarget(p, s.node, s.slot)[static_cast<size_t>(s.step.param)] = s.step.value;
  }
}

int AudioEngine::stepsOf(int node, int slot, ParamStep* out) const {
  int count = 0;
  for (int i = 0; i < paramStepCount_; ++i) {
    const NodeStep& s = paramSteps_[static_cast<size_t>(i)];
    if (s.node == node && s.slot == slot) out[count++] = s.step;
  }
  return count;
}

int AudioEngine::untilMeterChange(const Program* p, int n) const {
  if (!tPlaying_ || countInLeft_ > 0 || tMode_ == PlayMode::Pattern || p->meter.constant()) return n;
  double anchor = anchorTick_;
  int64_t clock = clock_;
  // K-203: a block that starts with the loop wrap plays from where the wrap lands (as untilEventStep).
  const bool loops = tLoop_ && tMode_ == PlayMode::Song;
  if (loops && sampleAt(p, anchor, transportEnd(p)) <= clock) {
    anchor = pendJump_ ? pendJumpTo_ : loopStart(p);
    clock = 0;
  }
  const double t0 = tickAt(p, anchor, static_cast<double>(clock)) + kEventTickEps;
  const auto& segs = p->meter.segments();
  const size_t i = p->meter.segIndex(static_cast<Tick>(std::floor(std::max(0.0, t0))));
  double next = i + 1 < segs.size() ? static_cast<double>(segs[i + 1].start) : std::numeric_limits<double>::infinity();
  // K-203: a loop wrap ends the block too, so the next pass starts on a block of its own and
  // plugins see the meter where the wrap lands from its first sample.
  if (loops) next = std::min(next, transportEnd(p));
  if (!std::isfinite(next)) return n;
  const int64_t s = sampleAt(p, anchor, next) - clock;
  return s >= 1 && s < n ? static_cast<int>(s) : n;
}

void AudioEngine::updateStripGains(const Program* p) {
  // Strip gains from the (possibly linked) volume / pan / mute.
  for (const auto& c : p->channels) {
    if (!c.stripLinked) continue;
    double g = c.modMuted ? 0.0 : dsp::faderGain(c.modVolume, 0.78), lg, rg;
    dsp::panGains(c.modPan, lg, rg);
    c.gainL = static_cast<float>(g * lg);
    c.gainR = static_cast<float>(g * rg);
  }
  for (const auto& m : p->mixer) {
    if (!m.stripLinked) continue;
    double g = dsp::faderGain(m.modVolume, 0.8);
    if (m.xfSide != 0) g *= perform::xfadeGain(p->xfadeLive, p->xfadeCurve, m.xfSide);  // K-100: the crossfader
    const ProgRoom& room = p->roomOf(m);
    if (room.on && m.depth > 0) g *= depth::gain(m.depth, room.depthK);  // Stage distance (a space chosen)
    if (m.placed) {  // K-480: a placed track's strip is the fader alone (its place is the panners')
      m.gainL = m.gainR = static_cast<float>(g);
      m.xlr = m.xrl = 0;
      continue;
    }
    const depth::PanGains pg = depth::panGains(p->panLaw, g, roomPan(m.modPan, m.roomW), roomSep(m.sep, m.roomW));
    m.gainL = static_cast<float>(pg.gl);
    m.gainR = static_cast<float>(pg.gr);
    m.xlr = static_cast<float>(pg.xlr);
    m.xrl = static_cast<float>(pg.xrl);
  }
}

// The channel pitch: each instrument is told when its channel's pitch moves (the knob, its
// automation and links, the fine tune, the master pitch), at the start of a block and before that
// block's notes, which add the same value (ProgChannel::pitchOffset). Held notes follow it.
void AudioEngine::syncChannelPitch(const Program* p) {
  if (!p) return;
  for (const ProgChannel& ch : p->channels) {
    if (!ch.rt || !ch.rt->gen) continue;
    Generator& g = *ch.rt->gen;
    g.setChannelBendRange(ch.bendRange);
    // K-411: continuous pitch (pitch knob + fine + master) plus whole-semitone channel transpose.
    const float cont = ch.pitchCentsLive / 100.0f + channelMaster(p, ch);
    const float tr = static_cast<float>(ch.transposeLive);
    float target = tr + cont;
    // (A hosted plugin's sent bend leaves the transpose out: it travels on the note key, so add it back.)
    if (ch.pitchMoves && !ch.pitchLinked && !ch.transposeLinked && tPlaying_)
      target = static_cast<float>(g.channelPitchSent()) + (ch.hosted ? tr : 0.0f);
    ch.pitchOffset = target;
    // Hosted plugins receive whole-semitone transpose directly on their MIDI NoteOn key (tracked
    // per note-id for stuck-free NoteOff), so only the continuous pitch/fine/master portion drives
    // channel pitch bend (avoiding bend-wheel saturation if transpose changes mid-note).
    const double bendTarget = ch.hosted ? static_cast<double>(cont) : static_cast<double>(target);
    if (bendTarget != g.channelPitchSent()) g.channelPitch(bendTarget, kChannelPitchGlide, 0);
  }
}

// Writes a link / automation value (normalized) into the program's live state.
float AudioEngine::linkValue(const ProgLink& l, double normalized) {
  const double v = l.desc.fromNormalized(std::isfinite(normalized) ? std::clamp(normalized, 0.0, 1.0) : 0.0);
  return static_cast<float>(std::isfinite(v) ? v : l.desc.def);
}

void AudioEngine::applyLinkValue(const Program* p, const ProgLink& l, double normalized) {
  {
    if (!std::isfinite(normalized)) normalized = 0.0;
    normalized = std::clamp(normalized, 0.0, 1.0);
    double v = l.desc.fromNormalized(normalized);
    if (!std::isfinite(v)) v = l.desc.def;
    // K-142 (0.7.8 follow-up): a value that changed (or one with nothing to compare it with) may wake
    // a node at rest (AudioEngine::nodesStayAtRest) and keeps blocks on the control grid.
    if (!l.rt || l.rt->appliedNorm != normalized) ++linkChanges_;
    if (l.rt) {
      l.rt->display.store(static_cast<float>(v), std::memory_order_relaxed);
      l.rt->active.store(true, std::memory_order_relaxed);
      l.rt->appliedNorm = normalized;  // K-247: what the board's LFOs move around in this block
      l.rt->appliedStamp = ctlStamp_;
    }
    float fv = static_cast<float>(v);
    switch (l.kind) {
      case ProgLink::ChanPlugin: {
        const ProgChannel& c = p->channels[static_cast<size_t>(l.chan)];
        if (static_cast<size_t>(l.param) < c.live.params.size()) {
          float& slot = c.live.params[static_cast<size_t>(l.param)];
          if (slot != fv) c.liveMoved = true;  // K-142: a resting instrument wakes for it
          slot = fv;
        }
        break;
      }
      case ProgLink::ChanNoteFx: {
        const ProgNoteFx& f = p->channels[static_cast<size_t>(l.chan)].noteFx[static_cast<size_t>(l.fx)];
        if (static_cast<size_t>(l.param) < f.live.params.size()) f.live.params[static_cast<size_t>(l.param)] = fv;
        break;
      }
      case ProgLink::ChanVolume: p->channels[static_cast<size_t>(l.chan)].modVolume = fv; break;
      case ProgLink::ChanPan: p->channels[static_cast<size_t>(l.chan)].modPan = fv; break;
      case ProgLink::ChanMute: p->channels[static_cast<size_t>(l.chan)].modMuted = v >= 0.5; break;
      case ProgLink::ChanSustain: p->channels[static_cast<size_t>(l.chan)].sustainLive = v >= 0.5; break;
      case ProgLink::ChanCc: p->channels[static_cast<size_t>(l.chan)].cc[static_cast<size_t>(l.param)].live = fv; break;
      case ProgLink::ChanPitch: {
        const ProgChannel& c = p->channels[static_cast<size_t>(l.chan)];
        // The knob in cents (smooth, no whole-semitone steps); the instrument follows it from the
        // next block on (syncChannelPitch).
        c.pitchCentsLive = fv;
        c.pitchTarget = static_cast<float>(c.transposeLive) + static_cast<float>(v / 100.0) + channelMaster(p, c);
        c.pitchLinked = true;
        break;
      }
      case ProgLink::ChanTranspose: {
        const ProgChannel& c = p->channels[static_cast<size_t>(l.chan)];
        c.transposeLive = std::clamp(static_cast<int>(std::lround(v)), -kChannelTransposeMax, kChannelTransposeMax);
        c.pitchTarget = static_cast<float>(c.transposeLive) + c.pitchCentsLive / 100.0f + channelMaster(p, c);
        c.transposeLinked = true;
        break;
      }
      case ProgLink::MixVolume: p->mixer[static_cast<size_t>(l.mixer)].modVolume = fv; break;
      case ProgLink::MixPan: p->mixer[static_cast<size_t>(l.mixer)].modPan = fv; break;
      case ProgLink::MixSep: p->mixer[static_cast<size_t>(l.mixer)].sep = fv; break;
      case ProgLink::MixDepth: p->mixer[static_cast<size_t>(l.mixer)].depth = p->roomOf(p->mixer[static_cast<size_t>(l.mixer)]).on ? fv : 0.0f; break;
      case ProgLink::MixFocus: p->mixer[static_cast<size_t>(l.mixer)].focus = p->roomOf(p->mixer[static_cast<size_t>(l.mixer)]).on ? fv : 0.0f; break;
      case ProgLink::MixMute: p->mixer[static_cast<size_t>(l.mixer)].muteMod = v >= 0.5; break;
      case ProgLink::MixAzimuth: p->mixer[static_cast<size_t>(l.mixer)].az = static_cast<float>(surround::wrapDeg(v)); break;  // K-480
      case ProgLink::MixSpread: p->mixer[static_cast<size_t>(l.mixer)].spread = std::clamp(fv, 0.0f, 1.0f); break;
      case ProgLink::MixSubSend: p->mixer[static_cast<size_t>(l.mixer)].sub = std::clamp(fv, 0.0f, 1.0f); break;
      case ProgLink::SlotParam: {
        const ProgSlot& s = p->mixer[static_cast<size_t>(l.mixer)].slots[static_cast<size_t>(l.slot)];
        if (static_cast<size_t>(l.param) < s.live.params.size()) s.live.params[static_cast<size_t>(l.param)] = fv;
        break;
      }
      case ProgLink::SlotMix: p->mixer[static_cast<size_t>(l.mixer)].slots[static_cast<size_t>(l.slot)].mix = fv; break;
      case ProgLink::SlotEnable: p->mixer[static_cast<size_t>(l.mixer)].slots[static_cast<size_t>(l.slot)].enabled = v >= 0.5; break;
      case ProgLink::MixEqGain: p->mixer[static_cast<size_t>(l.mixer)].eq.gain[static_cast<size_t>(l.param)] = fv; break;
      case ProgLink::MixEqFreq: p->mixer[static_cast<size_t>(l.mixer)].eq.freq[static_cast<size_t>(l.param)] = fv; break;
      case ProgLink::MixEqQ: p->mixer[static_cast<size_t>(l.mixer)].eq.q[static_cast<size_t>(l.param)] = fv; break;
      case ProgLink::MixSend: p->mixer[static_cast<size_t>(l.mixer)].sends[static_cast<size_t>(l.param)].second = fv; break;
      case ProgLink::ChanMacro:  // K-169: a layer's macro (its own links read it in the next control block)
        p->channels[static_cast<size_t>(l.chan)].macroLive[static_cast<size_t>(l.param)] = fv;
        break;
      case ProgLink::MixMacro:  // K-245: a mixer track's macro
        p->mixer[static_cast<size_t>(l.mixer)].macroLive[static_cast<size_t>(l.param)] = fv;
        break;
      case ProgLink::LfoSetting:  // K-247: a board LFO's own setting (read when it runs next)
        if (static_cast<size_t>(l.fx) < p->lfos.size() && l.param >= 0 && l.param < lfo::kLfoLiveParams) p->lfos[static_cast<size_t>(l.fx)].live[l.param] = fv;
        break;
      case ProgLink::SongTempo:  // 0.7.9: live internal-controller link on song tempo (BPM)
        p->modTempo = std::clamp(v, 10.0, 522.0);
        break;
      case ProgLink::SongXfade:  // K-100: the crossfader (the strip gains follow in updateStripGains)
        p->xfadeLive = static_cast<float>(std::clamp(v, 0.0, 1.0));
        break;
      case ProgLink::SongMacro:  // K-100: a performance macro (its links read it in the next control block)
        if (l.param >= 0 && l.param < kPerfMacros) p->perfMacroLive[l.param] = fv;
        break;
      case ProgLink::SongSwing:  // 0.7.9: live internal-controller link on global swing (0..1)
        p->modSwing = static_cast<float>(std::clamp(v, 0.0, 1.0));
        break;
      case ProgLink::SongMasterPitch: {  // 0.7.9: live internal-controller link on master pitch (-12..12 st)
        const float mp = static_cast<float>(std::clamp(v, -12.0, 12.0));
        p->modMasterPitch = mp;
        for (const ProgChannel& c : p->channels) {
          if (c.frozen) continue;
          c.pitchTarget = static_cast<float>(c.transposeLive) + c.pitchCentsLive / 100.0f + channelMaster(p, c);
          c.pitchLinked = true;  // (syncChannelPitch takes the live values, not what automation last sent)
        }
        break;
      }
      case ProgLink::SongGrooveAccent:  // 0.7.9: live internal-controller link on groove accents (0..1)
        p->modGrooveAccent = static_cast<float>(std::clamp(v, 0.0, 1.0));
        break;
    }
  }
}

// J-131: changed host parameters (all set ones when the Program is new) into
// the bank plugin's live parameters.
void AudioEngine::applyHostBank(const Program* p) {
  const ProgLink& b = p->hostBank;
  std::vector<float>* params = nullptr;
  if (b.kind == ProgLink::ChanPlugin)
    params = &p->channels[static_cast<size_t>(b.chan)].live.params;
  else
    params = &p->mixer[static_cast<size_t>(b.mixer)].slots[static_cast<size_t>(b.slot)].live.params;
  const std::vector<ParamDesc>& descs = p->hostBankInfo->params;
  const size_t n = std::min({params->size(), descs.size(), static_cast<size_t>(kMaxHostParams)});
  const bool all = p != bankProg_;
  bankProg_ = p;
  for (size_t w = 0; w * 64 < n; ++w) {
    uint64_t bits = hostDirty_[w].exchange(0, std::memory_order_acquire);
    if (all) bits = ~uint64_t{0};
    for (size_t bit = 0; bits; ++bit, bits >>= 1) {
      if (!(bits & 1)) continue;
      const size_t k = w * 64 + bit;
      if (k >= n) break;
      const float v = hostParam_[k].load(std::memory_order_relaxed);
      if (v < 0.f) continue;
      const ParamDesc& d = descs[k];
      const float nv = static_cast<float>(d.clamp(d.fromNormalized(v > 1.f ? 1.0 : static_cast<double>(v))));
      if ((*params)[k] != nv && b.kind == ProgLink::ChanPlugin) p->channels[static_cast<size_t>(b.chan)].liveMoved = true;  // K-142
      (*params)[k] = nv;
    }
  }
}

void AudioEngine::runNoteFx(const Program* p, int n) {
  for (size_t ci = 0; ci < p->channels.size(); ++ci)
    if (!p->channels[ci].midiFed) runNoteFxOf(p, ci, n);  // (channels fed by MIDI Out: in runMidiOut)
}

void AudioEngine::runNoteFxOf(const Program* p, size_t ci, int n) {
  const ProgChannel& ch = p->channels[ci];
  ChannelRuntime* rt = ch.rt.get();
  if (!rt || !rt->gen) return;
  uintptr_t sig = 0;
  for (const auto& nf : ch.noteFx) sig = sig * 31u + reinterpret_cast<uintptr_t>(nf.rt.get());
  if (sig != rt->chainSig) {  // chain added, removed or rebuilt: release what it was holding
    // K-630: also when the first effect is added or switched on over a note played straight (its note-off
    // goes into the new chain, which never knew the note).
    if (rt->chainSig != 0 || rt->keys.holding()) rt->gen->allNotesOff(0), rt->keys.clear();
    for (int i = 0; i < rt->routedCount; ++i)  // K-630: and what it plays on other channels
      for (const ProgChannel& tc : p->channels)
        if (tc.id == rt->routed[i].channel && tc.rt && tc.rt->gen) tc.rt->gen->noteOff(rt->routed[i].note, 0), tc.rt->keys.off(rt->routed[i].note);
    rt->routedCount = 0;
    for (const auto& nf : ch.noteFx)
      if (nf.rt) nf.rt->fx->reset();
    rt->chainSig = sig;
  }
  if (sig == 0) {
    rt->inbox.clear();
    return;
  }
  const double spt = sr_ * 60.0 / (flatBpm(p) * p->ppq);
  for (int sgi = 0; sgi < segCount_; ++sgi) {
    const Segment& sg = segs_[sgi];
    bool last = sgi == segCount_ - 1;
    NoteBuffer* in = &fxA_;
    NoteBuffer* out = &fxB_;
    in->clear();
    for (int e = 0; e < rt->inbox.count; ++e) {
      const NoteMsg& m = rt->inbox.ev[e];
      if (m.offset >= sg.from && (last || m.offset < sg.from + sg.len)) {
        NoteMsg x = m;
        x.offset = gl::clampSafe(x.offset, sg.from, std::max(sg.from, sg.from + sg.len - 1));
        in->push(x);
      }
    }
    in->sort();
    NoteFxContext ctx;
    ctx.sampleRate = sr_;
    ctx.tempo = flatBpm(p);
    ctx.ppq = p->ppq;
    ctx.from = sg.from;
    ctx.len = sg.len;
    ctx.anchorTick = sg.anchor;
    ctx.clock = sg.clock;
    ctx.spt = spt;
    if (!clockMap(p).constant()) {  // tempo map: the processors see the local tempo of this segment
      ctx.anchorTick = tickAt(p, sg.anchor, static_cast<double>(sg.clock));
      ctx.clock = 0;
      ctx.tempo = clockMap(p).bpmAt(ctx.anchorTick);
      ctx.spt = sr_ * 60.0 / (ctx.tempo * p->ppq);
    }
    ctx.playing = tPlaying_;
    if (tMode_ == PlayMode::Song && !p->harmony.empty()) {  // K-477 H1: the chord lane in song time
      ctx.harmony = p->harmony.data();
      ctx.harmonyCount = static_cast<int>(p->harmony.size());
    }
    // Per-channel id range (J-30): 1M ids per channel before ranges meet.
    if (rt->fxIdSeq == 0) rt->fxIdSeq = ((static_cast<uint32_t>(ci) & 0xFFu) << 20) | 1u;
    ctx.idCounter = &rt->fxIdSeq;
    for (const auto& nf : ch.noteFx) {
      if (!nf.rt) continue;
      out->clear();
      nf.rt->fx->process(nf.modded ? nf.live : nf.state, nf.aux, ctx, *in, *out);
      out->sort();
      nf.rt->position.store(nf.rt->fx->position(), std::memory_order_relaxed);
      std::swap(in, out);
    }
    for (int e = 0; e < in->count; ++e) {
      const NoteMsg& m = in->ev[e];
      const ProgChannel* tc = &ch;
      if (m.target >= 0 && static_cast<size_t>(m.target) < p->channels.size()) tc = &p->channels[static_cast<size_t>(m.target)];
      Generator* g = tc->rt && tc->rt->gen ? tc->rt->gen.get() : nullptr;
      if (!g) continue;
      int off = gl::clampSafe(m.offset, 0, n - 1);
      if (m.kind == NoteMsg::On) {
        NoteProps np;
        np.pan = m.pan;
        np.release = m.release;
        np.modX = m.modX;
        np.modY = m.modY;
        np.color = m.color;
        np.detune = m.detune + tc->pitchOffset;  // J-180
        ccForKey(*tc->rt);
        if (np.neutral())
          g->noteOn(m.id, m.pitch + tc->pitchOffset, m.velocity, off);
        else
          g->noteOn(m.id, m.pitch + tc->pitchOffset, m.velocity, off, np);
        tc->rt->keys.on(m.id, m.pitch - m.detune, m.velocity);  // J-77: the notes the chain plays light up
        if (tc != &ch && rt->routedCount < ChannelRuntime::kRouted) rt->routed[rt->routedCount++] = {tc->id, m.id};
        hits_.add(tc->id, off, static_cast<int>(std::lround(m.pitch - m.detune)), tc->midiPort, NoteHitBus::Note);  // J-165
      }
      else if (m.kind == NoteMsg::Off) {
        g->noteOff(m.id, off), tc->rt->keys.off(m.id);
        if (tc != &ch)
          for (int i = 0; i < rt->routedCount; ++i)
            if (rt->routed[i].channel == tc->id && rt->routed[i].note == m.id) {
              rt->routed[i] = rt->routed[--rt->routedCount];
              break;
            }
      }
      else
        g->allNotesOff(off), tc->rt->keys.clear();
    }
  }
  rt->inbox.clear();
}

void AudioEngine::setFixedBlock(int frames) {
  fixed_ = std::clamp(frames, 0, kMaxBlock);
  fifoL_.assign(static_cast<size_t>(std::max(1, fixed_)), 0.f);
  fifoR_.assign(static_cast<size_t>(std::max(1, fixed_)), 0.f);
  fifoBed_.assign(static_cast<size_t>(spatial::kMaxBed) * static_cast<size_t>(std::max(1, fixed_)), 0.f);  // K-480
  fifoPos_ = fifoLen_ = 0;
}

void AudioEngine::addBlockBarrier(int64_t sample) {
  if (barrierCount_ < kMaxBarriers) barriers_[barrierCount_++] = sample;
}

void AudioEngine::process(float* L, float* R, int frames, const OutputTaps* taps) { process(L, R, frames, taps, nullptr); }

// K-480: the channels of the Master's bed (2 with no surround layout).
int AudioEngine::bedChannels() const {
  const Program* p = live_.load();
  return p ? spatial::channels(p->layout) : 2;
}

// K-480: Listen on Headphones: the Master's bed in blocks of up to kMaxBlock, each through the binaural
// renderer onto L and R. The renderer starts fresh when the ears come back on, and follows the layout,
// rate and Sub crossover of the live program (configure is free when nothing changed).
void AudioEngine::process(float* L, float* R, int frames, const OutputTaps* taps, float* const* bed) {
  const Program* p = live_.load();
  const bool ears = !bed && p && p->layout != spatial::Layout::Stereo && listenOn() == spatial::ListenOn::Headphones;
  if (!ears) {
    earsOn_ = false;
    processBed(L, R, frames, taps, bed);
    return;
  }
  const spatial::MeasuredHead* head = earHead_.load(std::memory_order_acquire);
  if (head && head->rate != sr_) head = nullptr;
  if (earsOn_ && head != ears_[earNow_].head()) {  // the other head: the one heard now fades out as it comes in (after a fade that runs)
    if (earFade_ > 0) head = ears_[earNow_].head();
    else earNow_ ^= 1, earFade_ = kEarWarm + kEarFade, ears_[earNow_].configure(p->layout, sr_, spatial::Listener{}, p->lfeHz, head), ears_[earNow_].reset();
  }
  const bool changed = ears_[earNow_].configure(p->layout, sr_, spatial::Listener{}, p->lfeHz, head);
  if (!earsOn_ && !changed) ears_[earNow_].reset();
  if (!earsOn_ || changed) earFade_ = 0;
  earsOn_ = true;
  float* eb[spatial::kMaxBed];
  for (int c = 0; c < spatial::kMaxBed; ++c) eb[c] = earBed_.data() + static_cast<size_t>(c) * kMaxBlock;
  float* tl[kMaxDevicePairs];
  float* tr[kMaxDevicePairs];
  OutputTaps sub;
  if (taps) sub = *taps, sub.count = std::min(taps->count, kMaxDevicePairs), sub.L = tl, sub.R = tr;
  for (int done = 0; done < frames;) {
    const int n = std::min(kMaxBlock, frames - done);
    for (int k = 0; taps && k < sub.count; ++k) tl[k] = taps->L[k] + done, tr[k] = taps->R[k] + done;
    processBed(L + done, R + done, n, taps ? &sub : nullptr, eb);
    ears_[earNow_].process(eb, L + done, R + done, n);
    if (earFade_ > 0) {
      float* ol = earOut_.data();
      float* orr = ol + kMaxBlock;
      ears_[earNow_ ^ 1].process(eb, ol, orr, n);
      for (int i = 0; i < n; ++i) {
        const float t = 1.0f - static_cast<float>(std::clamp(earFade_ - i, 0, kEarFade)) / kEarFade;
        const float in = t * t * (3.0f - 2.0f * t);
        L[done + i] = ol[i] + in * (L[done + i] - ol[i]), R[done + i] = orr[i] + in * (R[done + i] - orr[i]);
      }
      earFade_ = std::max(0, earFade_ - n);
    }
    done += n;
  }
}

void AudioEngine::processBed(float* L, float* R, int frames, const OutputTaps* taps, float* const* bed) {
  if (fixed_ <= 0) {
    taps_ = taps;
    bedDst_ = bed;
    processDirect(L, R, frames);
    taps_ = nullptr;
    bedDst_ = nullptr;
    return;
  }
  if (taps)
    for (int k = 0; k < taps->count; ++k) {
      std::memset(taps->L[k], 0, sizeof(float) * static_cast<size_t>(frames));
      std::memset(taps->R[k], 0, sizeof(float) * static_cast<size_t>(frames));
    }
  // K-480: the fixed blocks keep their bed too (always, so a caller that asks later finds it).
  const size_t stride = fifoL_.size();
  float* fb[spatial::kMaxBed];
  for (int c = 0; c < spatial::kMaxBed; ++c) fb[c] = fifoBed_.data() + static_cast<size_t>(c) * stride;
  // J-30: render whole blocks on the engine's own grid and hand them out in the
  // caller's chunk sizes. Every internal block boundary is then a function of
  // the absolute sample position alone (plus the barriers), so per-block state
  // in instruments, effects and hosted plugins sees the same blocks for any
  // caller block size.
  int done = 0;
  while (done < frames) {
    if (fifoPos_ == fifoLen_) {
      int len = fixed_ - static_cast<int>(absClock_ % fixed_);
      for (int b = 0; b < barrierCount_; ++b)
        if (barriers_[b] > absClock_ && barriers_[b] < absClock_ + len) len = static_cast<int>(barriers_[b] - absClock_);
      bedDst_ = fb;
      processDirect(fifoL_.data(), fifoR_.data(), len);
      bedDst_ = nullptr;
      fifoPos_ = 0;
      fifoLen_ = len;
    }
    const int k = std::min(fifoLen_ - fifoPos_, frames - done);
    std::memcpy(L + done, fifoL_.data() + fifoPos_, sizeof(float) * static_cast<size_t>(k));
    std::memcpy(R + done, fifoR_.data() + fifoPos_, sizeof(float) * static_cast<size_t>(k));
    if (bed)
      for (int c = 0; c < spatial::kMaxBed; ++c) std::memcpy(bed[c] + done, fb[c] + fifoPos_, sizeof(float) * static_cast<size_t>(k));
    fifoPos_ += k;
    done += k;
  }
}

void AudioEngine::processDirect(float* L, float* R, int frames) {
  const ScopedFlushDenormals ftz;  // J-25: denormal tails cost ~100x on x86
  auto t0 = std::chrono::steady_clock::now();
  blockSampleUi_.store(absClock_, std::memory_order_relaxed);
  const double testWall = testWall_.load(std::memory_order_relaxed);
  const double wall0 = testWall >= 0 ? testWall : std::chrono::duration<double>(t0.time_since_epoch()).count();
  blockTimeUi_.store(wall0, std::memory_order_relaxed);
  directFrames_ = frames;
  int done = 0;
  bool allSilent = true;
  while (done < frames) {
    int n = std::min(kMaxBlock, frames - done);
    const int room = n;
    bool longAsk = false;  // K-142 (follow-up): see below
    // Tell the interface thread which Program this block uses (collectGarbage), then look again: if a
    // newer one arrived in between, that thread may not have seen this one in time, so take the newer.
    const Program* p = live_.load();
    for (;;) {
      running_.store(p);
      const Program* again = live_.load();
      if (again == p) break;
      p = again;
    }
    applyPatches(p);  // K-471 P2: parameter values for this Program, where a new Program would arrive
    // K-142e: true O(1) whole-graph deep sleep fast path — zero node traversal, zero virtual calls,
    // zero worker wakeups. Leaves deep sleep immediately BEFORE draining/rendering if anything arrives.
    if (deepSleepProg_) {
      if (canStayDeepAsleep(p, n)) {
        std::memset(L + done, 0, sizeof(float) * static_cast<size_t>(n));
        std::memset(R + done, 0, sizeof(float) * static_cast<size_t>(n));
        if (bedDst_)  // K-480
          for (int c = 0; c < spatial::kMaxBed; ++c) std::memset(bedDst_[c] + done, 0, sizeof(float) * static_cast<size_t>(n));
        tickHistPos_ += static_cast<size_t>(n);
        deepSleepFrames_ += n;
        sleepLedger_.blocks.fetch_add(1, std::memory_order_relaxed);
        serialBlocks_.fetch_add(1, std::memory_order_relaxed);
        sleptBlocks_.fetch_add(1, std::memory_order_relaxed);
        deepSleptBlocks_.fetch_add(1, std::memory_order_relaxed);
        if (p->controlGrid() && n >= 2 * kControlBlock) longRestBlocks_.fetch_add(1, std::memory_order_relaxed);
        hushedTracks_.fetch_add(deepSleepNb_, std::memory_order_relaxed);
        if (countCalls_.load(std::memory_order_relaxed)) countedBlocks_.fetch_add(1, std::memory_order_relaxed);
        absClock_ += n;
        running_.store(nullptr);
        blocks_.fetch_add(1);
        done += n;
        continue;
      }
      leaveDeepSleep();
    }
    allSilent = false;
    // With controller links, render on a fixed grid so link evaluation (once
    // per control block) is independent of the audio buffer size.
    if (p && p->controlGrid()) {
      const int toGrid = kControlBlock - static_cast<int>(absClock_ % kControlBlock);
      // R08-01: automation that holds its value needs no 64-frame blocks (they made a bounce with
      // one short lane several times slower, more so with several processing threads).
      bool stepped = false;
      n = toGrid == kControlBlock && n > kControlBlock ? settledGridBlock(p, n, stepped) : std::min(n, toGrid);
      stepNext_ = stepped;
      // K-142 (0.7.8 follow-up): stopped with the whole graph at rest and every link and automation
      // value holding still (the control blocks of a longer block would all set what the first sets),
      // one block for the whole buffer instead of one per control block, unless something arrives
      // for it below.
      longAsk = !stepped && n == kControlBlock && toGrid == kControlBlock && room >= 2 * kControlBlock && !tPlaying_ && countInLeft_ <= 0 &&
                !offline_ && restProg_ == p && linksSettled_ && graphSleep_.load(std::memory_order_relaxed) && longRestProgram(p);
    } else {
      stepNext_ = false;
    }
    hits_.clear();  // J-165: filled by the commands, MIDI and sequencing below
    syncChannelPitch(p);  // before any note of this block: notes include the pitch the instrument has
    const size_t cmdsBefore = qTail_.load(std::memory_order_relaxed), midiBefore = mTail_.load(std::memory_order_relaxed),
                 midi2Before = m2Tail_.load(std::memory_order_relaxed);
    const bool heldBefore = heldCount_ > 0 || heldOffCount_ > 0;
    deliverHeld(p);  // K-87: notes that waited for an instrument to load
    drain(p);
    if (AfterDrainHook h = afterDrainHook_.load(std::memory_order_acquire)) h(afterDrainCtx_.load(std::memory_order_acquire));  // K-529 (tests)
    drainMidi(p);
    if (longAsk && !heldBefore && !tPlaying_ && !(done == 0 && hostNew_) && qTail_.load(std::memory_order_relaxed) == cmdsBefore &&
        mTail_.load(std::memory_order_relaxed) == midiBefore && m2Tail_.load(std::memory_order_relaxed) == midi2Before) {
      // (Whether every node stays at rest is looked at before the graph, graphSleeps: should one
      // wake meanwhile from outside, an editor opened or an event from a plugin's own window in this
      // very buffer, the graph runs on the longer block, its event at the block's start as before.)
      const int len = room / kControlBlock * kControlBlock;
      {
        // The tracks left out hold silence on their buses for as long as the block (as a block of
        // that length that found them silent would leave them).
        for (size_t idx = 0; idx < std::min(p->mixer.size(), busL_.size()); ++idx) {
          const int z = busZeroLen_[idx];
          if (z >= len) continue;
          std::memset(busL_[idx].data() + z, 0, sizeof(float) * static_cast<size_t>(len - z));
          std::memset(busR_[idx].data() + z, 0, sizeof(float) * static_cast<size_t>(len - z));
          busZeroLen_[idx] = len;
        }
        n = len;
        longRestBlocks_.fetch_add(1, std::memory_order_relaxed);
      }
    }
    blockInput_ = heldBefore || (done == 0 && hostNew_) || qTail_.load(std::memory_order_relaxed) != cmdsBefore ||
                  mTail_.load(std::memory_order_relaxed) != midiBefore || m2Tail_.load(std::memory_order_relaxed) != midi2Before;  // K-142 (0.7.8 close)
    if (done == 0 && hostNew_) followHost(p);
    if (blockInput_ && n > kControlBlock && p && p->controlGrid() && (stepNext_ || tPlaying_)) {
      // A command can have moved the song, or changed its mode or loop: the length was chosen before it.
      bool still = false;
      n = std::min(n, settledGridBlock(p, n, still));
      stepNext_ = still;
    }
    if (p) {  // grid2-1118: a scene follow action or a scene's tempo due now; the block ends at the next one
      sceneStep(p);
      n = untilSceneEvent(p, n);
    }
    if (p && p->hasEventLanes) n = untilEventStep(p, n);  // J-210: recorded events step on their samples
    if (p && p->meterReaders) n = untilMeterChange(p, n);  // K-193: plugins see a meter change on its sample
    blockWall_ = wall0 + static_cast<double>(done) / sr_;
    processBlock(p, L + done, R + done, n);
    if (probeState_.load(std::memory_order_acquire) != 0) latencyProbe(L + done, R + done, n);  // K-123 (0.7.7)
    if (taps_) copyTaps(p, done, n);
    if (bedDst_) {  // K-480
      bedOff_ = done;
      writeBed(p, L + done, R + done, n, bedQuiet_);
    }
    absClock_ += n;
    releaseHeldFrom();  // K-674
    running_.store(nullptr);
    blocks_.fetch_add(1);
    done += n;
  }
  lastDirectSilent_ = allSilent && frames > 0;
  double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  double avail = frames / sr_;
  storeMax(cpuPeak_, cpuMeter_.add(el, avail));
  if (cpuMeter_.seeded()) cpu_.store(cpuMeter_.load(), std::memory_order_relaxed);
}

// K-480: the Master's bed for one block. With a surround layout: its bed, plus on L and R what was
// added after the Master (the click, a preview: the output's L/R less the Master's fold-down). With
// none (or no bed this block): L and R, the other channels silent.
void AudioEngine::writeBed(const Program* p, const float* L, const float* R, int n, bool silent) {
  const size_t bytes = sizeof(float) * static_cast<size_t>(n);
  const size_t mi = p ? static_cast<size_t>(p->master) : 0;
  const ProgMixer* m = p && p->layout != spatial::Layout::Stereo && mi < p->mixer.size() && mi < busL_.size() ? &p->mixer[mi] : nullptr;
  const SurroundState* s = m && m->bed && m->surr ? m->surr.get() : nullptr;
  const int nc = s ? spatial::channels(p->layout) : 2;
  const bool held = s && !silent && s->stamp == absClock_;
  for (int c = 0; c < spatial::kMaxBed; ++c) {
    float* d = bedDst_[c] + bedOff_;
    if (c >= nc || (s && c >= 2 && !held)) {
      std::memset(d, 0, bytes);
    } else if (!s || (c < 2 && !held)) {
      std::memcpy(d, c ? R : L, bytes);
    } else if (c >= 2) {
      std::memcpy(d, s->bed[c], bytes);
    } else {
      const float* o = c ? R : L;
      const float* mo = (c ? busR_ : busL_)[mi].data();
      for (int i = 0; i < n; ++i) d[i] = s->bed[c][i] + (o[i] - mo[i]);
    }
  }
}

void AudioEngine::copyTaps(const Program* p, int offset, int n) {
  const size_t bytes = sizeof(float) * static_cast<size_t>(n);
  for (int k = 0; k < taps_->count; ++k) {
    float* l = taps_->L[k] + offset;
    float* r = taps_->R[k] + offset;
    const int mi = taps_->mixer ? taps_->mixer[k] : -1;
    if (p && mi >= 0 && static_cast<size_t>(mi) < p->mixer.size() && static_cast<size_t>(mi) < busL_.size()) {
      std::memcpy(l, busL_[static_cast<size_t>(mi)].data(), bytes);
      std::memcpy(r, busR_[static_cast<size_t>(mi)].data(), bytes);
    } else {
      std::memset(l, 0, bytes);
      std::memset(r, 0, bytes);
    }
  }
  if (!p) return;
  for (const ProgChannel& c : p->channels) {  // K-170: generators writing straight to a pair (Voltage Out)
    if (!c.rt || !c.rt->gen) continue;
    int pair = -1;
    const float* gl = nullptr;
    const float* gr = nullptr;
    if (!c.rt->gen->directOutput(pair, gl, gr) || pair < 0 || pair >= taps_->count || !gl || !gr) continue;
    float* l = taps_->L[pair] + offset;
    float* r = taps_->R[pair] + offset;
    for (int i = 0; i < n; ++i) {
      l[i] += gl[i];
      r[i] += gr[i];
    }
  }
  for (const ProgMixer& m : p->mixer)  // K-101: mixer effects sending to a pair (Hardware Insert)
    for (const ProgSlot& s : m.slots) {
      if (!s.rt || !s.rt->fx) continue;
      int pair = -1;
      const float* fl = nullptr;
      const float* fr = nullptr;
      if (!s.rt->fx->directOutput(pair, fl, fr) || pair < 0 || pair >= taps_->count || !fl || !fr) continue;
      float* l = taps_->L[pair] + offset;
      float* r = taps_->R[pair] + offset;
      for (int i = 0; i < n; ++i) {
        l[i] += fl[i];
        r[i] += fr[i];
      }
    }
}

// PH-09: the transport follows the host (see HostTransport).
void AudioEngine::followHost(const Program* p) {
  hostNew_ = false;
  const HostTransport h = hostIn_;
  hostFollow_ = h.follow && p;
  hostFollowUi_.store(hostFollow_, std::memory_order_relaxed);
  if (!hostFollow_) return;
  if (h.bpm > 0 && (h.bpm != hostBpm_ || hostMap_.ppq() != std::max(1, p->ppq))) {
    hostBpm_ = std::clamp(h.bpm, 1.0, 1000.0);
    hostMap_.setConstant(hostBpm_, p->ppq);
  }
  // A new tempo continues from the current position (as drain does for tempo edits).
  const uint64_t sig = clockMap(p).signature();
  if (sig != lastMapSig_) {
    if (lastMapSig_ != 0 && clock_ != 0) {
      anchorTick_ = curTick_;
      clock_ = 0;
    }
    lastMapSig_ = sig;
  }
  const double here = tickAt(p, anchorTick_, static_cast<double>(clock_));
  double target = here;
  double wrap = 0;  // length the transport wraps at (0 = none)
  if (h.hasPosition && tMode_ != PlayMode::Live) {
    target = h.beats * static_cast<double>(p->ppq);
    if (tLoop_) wrap = transportEnd(p);
    if (wrap > 0) {
      target = std::fmod(target, wrap);
      if (target < 0) target += wrap;
    }
  }
  const double bpm = clockMap(p).bpmAt(here);
  const double tol = 2.0 * bpm * p->ppq / (60.0 * sr_) + 1e-6;  // two samples
  if (h.playing && !tPlaying_) {
    releaseAll(p, 0, true);
    landAt(target);
    startTick_ = target;
    tPlaying_ = true;
    heardRun_ = playSerial_.load(std::memory_order_relaxed);  // K-226: (a host's start: the newest request)
    countInLeft_ = 0;
    countingIn_.store(false);
    pendJump_ = false;
  } else if (!h.playing && tPlaying_) {
    releaseAll(p, 0, true);
    releaseEverything(p);  // J-109: the host's Stop silences live / MIDI notes too
    stopEpoch_.fetch_add(1, std::memory_order_acq_rel);  // J-110: editors' own Play buttons show stopped
    tPlaying_ = false;
    landAt(target);
    pendJump_ = false;
  } else if (h.hasPosition && tMode_ != PlayMode::Live) {
    double d = here - target;
    if (wrap > 0) d = std::remainder(d, wrap);  // the same place one loop apart
    if (std::fabs(d) > tol) {
      if (tPlaying_) releaseAll(p, 0);
      landAt(target);
      pendJump_ = false;
    }
  }
  if (!tPlaying_) {
    curTick_ = tickAt(p, anchorTick_, static_cast<double>(clock_));
    publishPos();
  }
}

AudioEngine::CallbackClock::CallbackClock(AudioEngine& e, int frames) noexcept
    : e_(e), frames_(frames), t0_(frames > 0 ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}) {
  // K-474 I-3: the device's real buffer length for the workers' scheduling (atomics only; a change only).
  if (frames > 0 && e.sr_ > 0) e.pool_.setPeriod(static_cast<uint64_t>(1e9 * frames / e.sr_));
}

AudioEngine::CallbackClock::~CallbackClock() {
  if (frames_ <= 0) return;
  const double busy = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0_).count();
  e_.callbacks_.fetch_add(1, std::memory_order_relaxed);
  switch (DeadlineCounter::judge(busy, static_cast<double>(frames_) / std::max(1.0, e_.sr_))) {
    case DeadlineCounter::Missed: e_.deadlineMisses_.fetch_add(1, std::memory_order_relaxed); break;
    case DeadlineCounter::Near: e_.deadlineNear_.fetch_add(1, std::memory_order_relaxed); break;
    default: break;
  }
}

void AudioEngine::processInterleaved(float* out, int frames) {
  const CallbackClock clock(*this, frames);  // K-474: one device callback against its deadline
  int done = 0;
  while (done < frames) {
    int n = std::min(kMaxBlock, frames - done);
    process(tmpL_.data(), tmpR_.data(), n);
    if (fixed_ <= 0 && lastDirectSilent_) {
      std::memset(out + 2 * done, 0, sizeof(float) * 2 * static_cast<size_t>(n));
    } else {
      for (int i = 0; i < n; ++i) {
        out[2 * (done + i)] = tmpL_[static_cast<size_t>(i)];
        out[2 * (done + i) + 1] = tmpR_[static_cast<size_t>(i)];
      }
    }
    done += n;
  }
}

void AudioEngine::processInterleaved(float* out, int frames, int channels) {
  if (channels <= 2) {
    processInterleaved(out, frames);
    return;
  }
  const CallbackClock clock(*this, frames);  // K-474
  const int pairs = std::min(kMaxDevicePairs, (channels - 2) / 2);
  static constexpr int kNoMixer[kMaxDevicePairs] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
  float* tl[kMaxDevicePairs];
  float* tr[kMaxDevicePairs];
  for (int k = 0; k < pairs; ++k) {
    tl[k] = devTapL_.data() + static_cast<size_t>(k) * kMaxBlock;
    tr[k] = devTapR_.data() + static_cast<size_t>(k) * kMaxBlock;
  }
  OutputTaps taps;
  taps.count = pairs;
  taps.mixer = kNoMixer;
  taps.L = tl;
  taps.R = tr;
  const auto ch = static_cast<size_t>(channels);
  // K-480: a surround layout's bed takes the device's first channels (in the layout's order) when the
  // device has them; the direct pairs follow it.
  const int bedCh = bedChannels();
  if (bedCh > 2 && channels >= bedCh && listenOn() == spatial::ListenOn::Speakers) {
    const int bp = std::min(kMaxDevicePairs, (channels - bedCh) / 2);
    taps.count = bp;
    float* bed[spatial::kMaxBed];
    for (int c = 0; c < spatial::kMaxBed; ++c) bed[c] = devBed_.data() + static_cast<size_t>(c) * kMaxBlock;
    int done = 0;
    while (done < frames) {
      const int n = std::min(kMaxBlock, frames - done);
      process(tmpL_.data(), tmpR_.data(), n, bp > 0 ? &taps : nullptr, bed);
      for (int i = 0; i < n; ++i) {
        float* f = out + static_cast<size_t>(done + i) * ch;
        for (int c = 0; c < bedCh; ++c) f[c] = bed[c][i];
        for (int k = 0; k < bp; ++k) {
          f[bedCh + 2 * k] = tl[k][i];
          f[bedCh + 1 + 2 * k] = tr[k][i];
        }
        for (size_t c = static_cast<size_t>(bedCh + 2 * bp); c < ch; ++c) f[c] = 0.f;
      }
      done += n;
    }
    return;
  }
  int done = 0;
  while (done < frames) {
    const int n = std::min(kMaxBlock, frames - done);
    process(tmpL_.data(), tmpR_.data(), n, pairs > 0 ? &taps : nullptr);
    for (int i = 0; i < n; ++i) {
      float* f = out + static_cast<size_t>(done + i) * ch;
      const auto si = static_cast<size_t>(i);
      f[0] = tmpL_[si];
      f[1] = tmpR_[si];
      for (int k = 0; k < pairs; ++k) {
        f[2 + 2 * k] = tl[k][i];
        f[3 + 2 * k] = tr[k][i];
      }
      for (size_t c = 2 + 2 * static_cast<size_t>(pairs); c < ch; ++c) f[c] = 0.f;
    }
    done += n;
  }
}

}  // namespace gl
