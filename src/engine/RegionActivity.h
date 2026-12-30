// Gridline - J-186: which regions of a slicing instrument are sounding, for its
// editor (Kerf lights the region, its flag and its pad, and draws the read position).
//
// One slot per voice of the instrument (fixed, kSlots). Written on the audio
// thread only (after each rendered block, and when a voice starts), read by
// the UI: relaxed atomics, no locks, no allocation. A slot holds the region
// it plays (-1: silent), the source frame it reads (-1: not shown), its level
// and whether its note is still held. Each start also bumps the slot's start
// counter after storing the region it started (release), so a region that
// starts and ends between two UI frames still flashes.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <climits>

namespace gl {

class RegionActivity {
 public:
  static constexpr int kSlots = 32;

  // ---- audio thread
  void started(int slot, int region) {
    if (slot < 0 || slot >= kSlots) return;
    Slot& s = s_[slot];
    s.startedRegion.store(region, std::memory_order_relaxed);
    s.starts.fetch_add(1, std::memory_order_release);
  }
  void set(int slot, int region, int64_t frame, float level, bool held) {
    if (slot < 0 || slot >= kSlots) return;
    Slot& s = s_[slot];
    s.region.store(region, std::memory_order_relaxed);
    s.frame.store(frame < 0 || frame > INT32_MAX ? -1 : static_cast<int32_t>(frame), std::memory_order_relaxed);
    s.level.store(level, std::memory_order_relaxed);
    s.held.store(held, std::memory_order_relaxed);
  }
  void off(int slot) { set(slot, -1, -1, 0.0f, false); }

  // ---- any thread
  int region(int slot) const { return ok(slot) ? s_[slot].region.load(std::memory_order_relaxed) : -1; }
  int64_t frame(int slot) const { return ok(slot) ? s_[slot].frame.load(std::memory_order_relaxed) : -1; }
  float level(int slot) const { return ok(slot) ? s_[slot].level.load(std::memory_order_relaxed) : 0.0f; }
  bool held(int slot) const { return ok(slot) && s_[slot].held.load(std::memory_order_relaxed); }
  uint32_t starts(int slot) const { return ok(slot) ? s_[slot].starts.load(std::memory_order_acquire) : 0u; }
  int startedRegion(int slot) const { return ok(slot) ? s_[slot].startedRegion.load(std::memory_order_relaxed) : -1; }

 private:
  static bool ok(int slot) { return slot >= 0 && slot < kSlots; }
  struct Slot {
    std::atomic<int32_t> region{-1};
    std::atomic<int32_t> frame{-1};  // (32 bits: lock-free everywhere; 13 hours at 44.1 kHz)
    std::atomic<float> level{0};
    std::atomic<bool> held{false};
    std::atomic<uint32_t> starts{0};
    std::atomic<int32_t> startedRegion{-1};
  };
  Slot s_[kSlots];
};

// Granular cloud activity (Kerf): the grains sounding now, for the Gran page's
// realtime cloud view. Audio thread writes one frame's grains after rendering
// (begin / push / finish), the UI reads them as relaxed atomics: the sample
// frame each grain reads, its window phase (0..1), stereo pan (-1 left ..
// 1 right), level and length. No locks, no allocation.
class GrainActivity {
 public:
  static constexpr int kSlots = 128;

  // ---- audio thread
  void clear() {
    for (int i = 0; i < kSlots; ++i) slots_[i].frame.store(-1, std::memory_order_relaxed);
    used_ = 0;
    count_.store(0, std::memory_order_release);
  }
  void begin() { used_ = 0; }
  void push(int64_t frame, float phase, float pan, float level, int64_t len) {
    if (used_ < 0 || used_ >= kSlots) return;
    Slot& s = slots_[used_++];
    s.phase.store(phase, std::memory_order_relaxed);
    s.pan.store(pan, std::memory_order_relaxed);
    s.level.store(level, std::memory_order_relaxed);
    s.len.store(len < 0 || len > INT32_MAX ? 0 : static_cast<int32_t>(len), std::memory_order_relaxed);
    s.frame.store(frame < 0 || frame > INT32_MAX ? -1 : static_cast<int32_t>(frame), std::memory_order_relaxed);
  }
  void finish() {
    for (int i = used_; i < kSlots; ++i) slots_[i].frame.store(-1, std::memory_order_relaxed);
    count_.store(used_, std::memory_order_release);
  }

  // ---- any thread
  int count() const { return std::clamp(count_.load(std::memory_order_acquire), 0, kSlots); }
  int64_t frame(int i) const { return okSlot(i) ? slots_[i].frame.load(std::memory_order_relaxed) : -1; }
  float phase(int i) const { return okSlot(i) ? slots_[i].phase.load(std::memory_order_relaxed) : 0.0f; }
  float pan(int i) const { return okSlot(i) ? slots_[i].pan.load(std::memory_order_relaxed) : 0.0f; }
  float level(int i) const { return okSlot(i) ? slots_[i].level.load(std::memory_order_relaxed) : 0.0f; }
  int64_t len(int i) const { return okSlot(i) ? static_cast<int64_t>(slots_[i].len.load(std::memory_order_relaxed)) : 0; }

 private:
  static bool okSlot(int i) { return i >= 0 && i < kSlots; }
  struct Slot {
    std::atomic<int32_t> frame{-1};
    std::atomic<float> phase{0};
    std::atomic<float> pan{0};
    std::atomic<float> level{0};
    std::atomic<int32_t> len{0};
  };
  Slot slots_[kSlots];
  int used_ = 0;  // audio thread
  std::atomic<int32_t> count_{0};
};

}  // namespace gl
