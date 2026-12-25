// Gridline - K-94 V7a: plays the sound copy of a video (core/VideoSoundFile.h) from disk, at the song's position.
//
// A film's sound is far too large to hold in memory, so one thread reads ahead and the audio thread only takes what is
// there. Everything is counted in frames of the engine's rate from the video's first picture. The sound is cut into
// blocks of kBlockFrames, block b always holding frames [b, b + 1) * kBlockFrames, already in stereo and at the engine's
// rate. A block belongs to exactly one side at a time and goes over through two single-writer queues:
//
//   reader: free block -> read, fold to stereo, convert the rate -> filled queue -> audio thread plays, keeps, gives back
//
// The audio thread says where it is (and which other places it may jump to: the loop's start, where Play starts); it never
// waits, allocates or locks. What is not there in time is silence, counted in lateFrames(). Every break (a jump, a stop,
// a late block) is faded over 5 ms. A render (offline) waits for its blocks instead: it never leaves a hole in a file.
#pragma once
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "../core/Automation.h"
#include "../core/Types.h"
#include "../core/VideoSoundFile.h"
#include "WorkerPool.h"

namespace gl {

// The id of the channel a build adds for it (no channel of a song has it).
inline constexpr ObjectId kVideoSoundChannel = 0xFFFFFF01u;

// The song sample (from song time 0) that is `clock` samples after the tick `anchor`: what the sound and the picture both
// ask, so they agree also while the song follows an outside tempo.
inline int64_t songSample(const TempoMap& map, double anchor, int64_t clock, double sampleRate) {
  return std::llround(map.samplesBetween(0.0, anchor, sampleRate)) + clock;
}

class VideoSoundPlayer {
 public:
  static constexpr int kBlockFrames = 4096;
  static constexpr int kBlocks = 64;    // 2 MB
  static constexpr int kAhead = 40;     // kept from the position on (3.4 s at 48 kHz)
  static constexpr int kPins = 2;       // other places kept ready
  static constexpr int kPinBlocks = 8;  // each this long

  // Opens the copy and starts the reader. `offline`: a render's own player (waits, better rate conversion).
  VideoSoundPlayer(const video::SoundFile& file, double sampleRate, bool offline);
  ~VideoSoundPlayer();
  VideoSoundPlayer(const VideoSoundPlayer&) = delete;
  VideoSoundPlayer& operator=(const VideoSoundPlayer&) = delete;

  // --- any thread but the audio thread ---
  bool ok() const { return ok_; }
  // The same copy at the same rate: a new build goes on with this player.
  bool plays(const video::SoundFile& file, double sampleRate) const;
  void setReady(int64_t sourceFrames);  // a copy still being made has grown
  void setGain(float gain);             // reached over 5 ms (0: muted)
  void setCancelled(std::function<bool()> cancelled);  // a render's Cancel, before it starts
  int64_t frames() const { return frames_; }           // whole length at the engine's rate
  bool failed() const { return failed_.load(std::memory_order_acquire); }  // a render could not have a block
  // Frames that were not there: while it was playing (a dropout), and all of them (also right after a jump).
  uint64_t lateFrames() const { return late_.load(std::memory_order_relaxed); }
  uint64_t gapFrames() const { return gaps_.load(std::memory_order_relaxed); }
  uint64_t blocksRead() const { return reads_.load(std::memory_order_relaxed); }

  // --- audio thread ---
  // Adds n frames from `first` (negative: before the video) to L / R. One callback may ask for several stretches.
  void render(int64_t first, int n, float* L, float* R);
  // Nothing plays in these n frames: only the end of the last fade.
  void rest(int n, float* L, float* R);
  bool fading() const { return rolling_ || tail_ >= 0 || restEnv_ > 0; }  // rest() still has something to give
  // The callback is over: the position is `next` now, and these places are kept ready too (< 0: none).
  void endBlock(int64_t next, int64_t pinA, int64_t pinB);

 private:
  struct Block {
    std::array<float, kBlockFrames> l{}, r{};
  };
  struct Filled {
    int block = -1;
    int64_t index = -1;
  };
  // One writer, one reader, never full: it has room for every block there is.
  template <class T>
  struct Queue {
    std::array<T, kBlocks * 2> v{};
    std::atomic<uint32_t> head{0}, tail{0};
    void push(const T& x) {
      const uint32_t t = tail.load(std::memory_order_relaxed);
      v[t % v.size()] = x;
      tail.store(t + 1, std::memory_order_release);
    }
    bool pop(T& x) {
      const uint32_t h = head.load(std::memory_order_relaxed);
      if (h == tail.load(std::memory_order_acquire)) return false;
      x = v[h % v.size()];
      head.store(h + 1, std::memory_order_release);
      return true;
    }
  };

  void readLoop();
  bool openFile();
  bool readSource(int64_t first, int64_t n);  // into src_[0 .. 2) (stereo), silence outside the file
  bool fill(int64_t index, Block& b);
  bool written(int64_t index) const;  // the copy has all of this block's sound

  void take();  // blocks the reader finished
  const Block* held(int64_t index) const;
  const Block* wait(int64_t index);  // (offline)
  void publish(int64_t want, int64_t pinA, int64_t pinB);
  void breakAt(int64_t next);  // the sound does not go on where it was
  void letGo(float l, float r);
  void fades(float& l, float& r);

  video::SoundFile file_;
  double sampleRate_ = 0;
  int64_t rate_ = 0;    // the engine's, whole
  int64_t frames_ = 0;
  bool offline_ = false, ok_ = false;
  std::function<bool()> cancelled_;

  // reader's own
  std::FILE* f_ = nullptr;
  uint64_t dataAt_ = 0;
  int bytes_ = 0;      // of one sample
  bool float_ = false;
  std::vector<unsigned char> raw_;
  std::vector<float> planes_;
  std::vector<float> src_[2];
  std::vector<int> free_;
  std::array<int64_t, kBlocks> given_{};  // which index each block holds while the audio thread has it
  std::thread thread_;

  // between the two
  std::unique_ptr<std::array<Block, kBlocks>> blocks_;
  Queue<Filled> filled_;
  Queue<int> back_;
  Parking parking_;
  std::atomic<uint64_t> asked_{0};  // counts what the audio thread changed
  std::atomic<int64_t> want_{0};
  std::atomic<int64_t> pin_[kPins];
  std::atomic<int64_t> ready_{0};
  std::atomic<float> gain_{1.0f};
  std::atomic<bool> quit_{false}, failed_{false};
  std::atomic<uint64_t> late_{0}, gaps_{0}, reads_{0};

  // audio thread's own
  std::array<int64_t, kBlocks> heldIndex_{};
  int64_t next_ = -1;      // the frame that would go on without a break
  bool rolling_ = false;
  float env_ = 0, step_ = 0;  // the fade in
  float level_ = 1;           // the gain now
  int64_t tail_ = -1;         // the fade out of the place it left
  float tailEnv_ = 0, tailL_ = 0, tailR_ = 0;
  bool dropout_ = false;      // it was playing when a block did not come
  float lastL_ = 0, lastR_ = 0;            // the last frame played
  float restL_ = 0, restR_ = 0, restEnv_ = 0;  // a fade out with nothing to read
};

}  // namespace gl
