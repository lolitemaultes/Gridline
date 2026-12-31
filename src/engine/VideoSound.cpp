// Gridline - K-94 V7a: the sound of a video from disk (see VideoSound.h).
#include "VideoSound.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include "../core/Platform.h"
#include "../core/ThreadJoin.h"
#include "../core/ThreadName.h"
#include "Spatial.h"
#include "pitch/Kernel.h"

namespace gl {
namespace {

constexpr double kFadeSeconds = 0.005;
constexpr int64_t N = VideoSoundPlayer::kBlockFrames;

bool seekTo(std::FILE* f, uint64_t pos) {
#if defined(_WIN32)
  return _fseeki64(f, static_cast<long long>(pos), SEEK_SET) == 0;
#else
  return fseeko(f, static_cast<off_t>(pos), SEEK_SET) == 0;
#endif
}

uint32_t le32(const unsigned char* p) {
  return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}
uint32_t le16(const unsigned char* p) { return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8; }

const pitch::SincTable& kernel(bool offline) { return pitch::table(offline ? pitch::Quality::Offline : pitch::Quality::Realtime); }

}  // namespace

VideoSoundPlayer::VideoSoundPlayer(const video::SoundFile& file, double sampleRate, bool offline)
    : file_(file), sampleRate_(sampleRate), rate_(std::llround(sampleRate)), offline_(offline) {
  for (auto& p : pin_) p.store(-1, std::memory_order_relaxed);
  heldIndex_.fill(-1);
  given_.fill(-1);
  ready_.store(std::min(file.ready, file.frames), std::memory_order_relaxed);
  if (!file.ok() || rate_ <= 0 || !openFile()) return;
  frames_ = file.rate == rate_ ? file.frames
                               : static_cast<int64_t>(static_cast<long double>(file.frames) * static_cast<long double>(rate_) / static_cast<long double>(file.rate));
  step_ = static_cast<float>(1.0 / std::max(1.0, kFadeSeconds * static_cast<double>(rate_)));
  (void)kernel(offline_);  // (its table is built here, not while something waits)
  blocks_ = std::make_unique<std::array<Block, kBlocks>>();
  free_.reserve(kBlocks);
  for (int b = kBlocks; b-- > 0;) free_.push_back(b);
  ok_ = true;
  thread_ = std::thread([this] { readLoop(); });
}

VideoSoundPlayer::~VideoSoundPlayer() {
  quit_.store(true, std::memory_order_release);
  parking_.wakeAll();
  threads::safeJoin(thread_);
  if (f_) std::fclose(f_);
}

bool VideoSoundPlayer::plays(const video::SoundFile& file, double sampleRate) const {
  return ok_ && file.path == file_.path && file.rate == file_.rate && file.channels == file_.channels && file.frames == file_.frames &&
         sampleRate == sampleRate_;
}

void VideoSoundPlayer::setReady(int64_t sourceFrames) {
  const int64_t r = std::min(sourceFrames, file_.frames);
  if (r <= ready_.load(std::memory_order_relaxed)) return;
  ready_.store(r, std::memory_order_release);
  asked_.fetch_add(1, std::memory_order_acq_rel);
  parking_.wakeAll();
}

void VideoSoundPlayer::setGain(float gain) { gain_.store(std::isfinite(gain) ? std::max(0.0f, gain) : 0.0f, std::memory_order_relaxed); }
void VideoSoundPlayer::setCancelled(std::function<bool()> cancelled) { cancelled_ = std::move(cancelled); }

// --- the reader -------------------------------------------------------------------------------------------------------

// The header of a plain WAV or RF64. Its sizes are not read: a copy still being made has not written them yet.
bool VideoSoundPlayer::openFile() {
  f_ = platform::openFile(file_.path, "rb");
  if (!f_) return false;
  unsigned char h[12];
  if (std::fread(h, 1, 12, f_) != 12 || (std::memcmp(h, "RIFF", 4) != 0 && std::memcmp(h, "RF64", 4) != 0) || std::memcmp(h + 8, "WAVE", 4) != 0)
    return false;
  uint64_t at = 12;
  bool known = false;
  for (int chunk = 0; chunk < 64; ++chunk) {
    unsigned char c[8];
    if (!seekTo(f_, at) || std::fread(c, 1, 8, f_) != 8) return false;
    const uint64_t size = le32(c + 4);
    if (std::memcmp(c, "fmt ", 4) == 0) {
      unsigned char m[40] = {};
      const size_t want = static_cast<size_t>(std::min<uint64_t>(size, sizeof m));
      if (want < 16 || std::fread(m, 1, want, f_) != want) return false;
      uint32_t tag = le16(m);
      const uint32_t bits = le16(m + 14);
      if (tag == 0xFFFE && want >= 26) tag = le16(m + 24);  // (extensible: the real tag opens the sub-format)
      float_ = tag == 3;
      bytes_ = static_cast<int>(bits / 8);
      known = (tag == 1 && (bits == 16 || bits == 24 || bits == 32)) || (tag == 3 && bits == 32);
      if (!known || static_cast<int>(le16(m + 2)) != file_.channels || static_cast<int>(le32(m + 4)) != file_.rate) return false;
    } else if (std::memcmp(c, "data", 4) == 0) {
      dataAt_ = at + 8;
      return known;
    }
    at += 8 + size + (size & 1);
  }
  return false;
}

// Source frames [first, first + n) in stereo.
bool VideoSoundPlayer::readSource(int64_t first, int64_t n) {
  const size_t count = static_cast<size_t>(n);
  for (auto& s : src_) s.assign(count, 0.0f);
  const int64_t a = std::max<int64_t>(first, 0), b = std::min(first + n, file_.frames);
  if (b <= a) return true;
  const size_t ch = static_cast<size_t>(file_.channels), got = static_cast<size_t>(b - a), off = static_cast<size_t>(a - first);
  const size_t frameBytes = ch * static_cast<size_t>(bytes_);
  raw_.resize(got * frameBytes);
  std::clearerr(f_);
  if (!seekTo(f_, dataAt_ + static_cast<uint64_t>(a) * frameBytes) || std::fread(raw_.data(), frameBytes, got, f_) != got) return false;
  const auto sample = [this](const unsigned char* p) -> float {
    if (float_) {
      float x;
      const uint32_t u = le32(p);
      std::memcpy(&x, &u, 4);
      return std::isfinite(x) ? x : 0.0f;
    }
    if (bytes_ == 2) return static_cast<float>(static_cast<int16_t>(le16(p))) / 32768.0f;
    if (bytes_ == 3) return static_cast<float>(static_cast<int32_t>(le16(p) << 8 | static_cast<uint32_t>(p[2]) << 24) / 256) / 8388608.0f;
    return static_cast<float>(static_cast<double>(static_cast<int32_t>(le32(p))) / 2147483648.0);
  };
  const spatial::Layout layout = spatial::layoutOfFileChannels(file_.channels);
  if (layout == spatial::Layout::Stereo) {
    const size_t right = ch > 1 ? static_cast<size_t>(bytes_) : 0;
    for (size_t i = 0; i < got; ++i) {
      const unsigned char* p = raw_.data() + i * frameBytes;
      src_[0][off + i] = sample(p);
      src_[1][off + i] = sample(p + right);
    }
    return true;
  }
  planes_.resize(ch * got);
  const float* in[spatial::kMaxBed] = {};
  for (size_t c = 0; c < ch; ++c) {
    float* x = planes_.data() + c * got;
    in[c] = x;
    for (size_t i = 0; i < got; ++i) x[i] = sample(raw_.data() + i * frameBytes + c * static_cast<size_t>(bytes_));
  }
  spatial::foldDown(layout, in, src_[0].data() + off, src_[1].data() + off, static_cast<int>(got));
  return true;
}

namespace {
// Source frames one read reaches past its position, on either side.
int64_t reach(const pitch::SincTable& t0, double ratio) {
  const pitch::SincTable& t = pitch::tableFor(t0, ratio);
  return static_cast<int64_t>(std::ceil(t.zeroCrossings / pitch::cutoffOf(ratio, t))) + 4;
}
}  // namespace

bool VideoSoundPlayer::written(int64_t index) const {
  const int64_t have = ready_.load(std::memory_order_acquire);
  if (have >= file_.frames) return true;
  const int64_t end = (index + 1) * N;
  if (file_.rate == rate_) return end <= have;
  const double ratio = static_cast<double>(file_.rate) / static_cast<double>(rate_);
  return end * file_.rate / rate_ + reach(kernel(offline_), ratio) + 1 <= have;
}

bool VideoSoundPlayer::fill(int64_t index, Block& b) {
  const int64_t first = index * N;
  if (file_.rate == rate_) {
    if (!readSource(first, N)) return false;
    std::copy(src_[0].begin(), src_[0].end(), b.l.begin());
    std::copy(src_[1].begin(), src_[1].end(), b.r.begin());
    return true;
  }
  // The place of every frame is worked out from the start of the video, never added up: hours do not drift.
  const pitch::SincTable& t = kernel(offline_);
  const double ratio = static_cast<double>(file_.rate) / static_cast<double>(rate_);
  const int64_t margin = reach(t, ratio);
  const int64_t s0 = first * file_.rate / rate_ - margin, s1 = (first + N) * file_.rate / rate_ + margin + 1;
  if (!readSource(s0, s1 - s0)) return false;
  for (int64_t i = 0; i < N; ++i) {
    const int64_t num = (first + i) * file_.rate;
    const double pos = static_cast<double>(num / rate_ - s0) + static_cast<double>(num % rate_) / static_cast<double>(rate_);
    pitch::read2(src_[0].data(), src_[1].data(), s1 - s0, pos, ratio, t, b.l[static_cast<size_t>(i)], b.r[static_cast<size_t>(i)]);
  }
  return true;
}

void VideoSoundPlayer::readLoop() {
  threads::setName("gl-video-sound");
  bool trouble = false;
  while (!quit_.load(std::memory_order_acquire)) {
    const uint64_t seen = asked_.load(std::memory_order_acquire);
    for (int b; back_.pop(b);) {
      given_[static_cast<size_t>(b)] = -1;
      free_.push_back(b);
    }
    // The next block to read: the first few from the position on, then the other places, then the rest ahead.
    const int64_t want = want_.load(std::memory_order_acquire);
    const auto missing = [&](int64_t index) {
      return index >= 0 && index * N < frames_ && std::find(given_.begin(), given_.end(), index) == given_.end() && written(index);
    };
    int64_t next = -1;
    for (int64_t i = 0; i < 4 && next < 0; ++i)
      if (missing(want + i)) next = want + i;
    for (int64_t i = 0; i < kPinBlocks && next < 0; ++i)
      for (const auto& p : pin_)
        if (const int64_t at = p.load(std::memory_order_acquire); at >= 0 && next < 0 && missing(at + i)) next = at + i;
    for (int64_t i = 4; i < kAhead && next < 0; ++i)
      if (missing(want + i)) next = want + i;
    if (next >= 0 && !free_.empty()) {
      const int b = free_.back();
      trouble = !fill(next, (*blocks_)[static_cast<size_t>(b)]);
      if (!trouble) {
        free_.pop_back();
        given_[static_cast<size_t>(b)] = next;
        reads_.fetch_add(1, std::memory_order_relaxed);
        filled_.push({b, next});
        continue;
      }
    }
    parking_.park([&] { return asked_.load(std::memory_order_acquire) != seen || quit_.load(std::memory_order_acquire); },
                  trouble ? 250'000'000ull : 2'000'000'000ull);
  }
}

// --- the audio thread ------------------------------------------------------------------------------------------------

void VideoSoundPlayer::take() {
  for (Filled f; filled_.pop(f);) heldIndex_[static_cast<size_t>(f.block)] = f.index;
}

const VideoSoundPlayer::Block* VideoSoundPlayer::held(int64_t index) const {
  for (size_t b = 0; b < heldIndex_.size(); ++b)
    if (heldIndex_[b] == index) return &(*blocks_)[b];
  return nullptr;
}

void VideoSoundPlayer::publish(int64_t want, int64_t pinA, int64_t pinB) {
  bool changed = false;
  const auto set = [&](std::atomic<int64_t>& a, int64_t v) {
    if (a.load(std::memory_order_relaxed) == v) return;
    a.store(v, std::memory_order_release);
    changed = true;
  };
  set(want_, want);
  set(pin_[0], pinA);
  set(pin_[1], pinB);
  const int64_t tail = tail_ >= 0 ? tail_ / N : -1;
  for (size_t b = 0; b < heldIndex_.size(); ++b) {
    const int64_t i = heldIndex_[b];
    if (i < 0) continue;
    const auto within = [i](int64_t from, int64_t n) { return from >= 0 && i >= from && i < from + n; };
    if (within(want, kAhead) || within(pinA, kPinBlocks) || within(pinB, kPinBlocks) || within(tail, 2)) continue;
    heldIndex_[b] = -1;
    back_.push(static_cast<int>(b));
    changed = true;
  }
  if (!changed) return;
  asked_.fetch_add(1, std::memory_order_acq_rel);
  parking_.wakeAll();
}

const VideoSoundPlayer::Block* VideoSoundPlayer::wait(int64_t index) {
  if (failed_.load(std::memory_order_relaxed)) return nullptr;
  publish(index, pin_[0].load(std::memory_order_relaxed), pin_[1].load(std::memory_order_relaxed));
  const auto start = std::chrono::steady_clock::now();
  while (true) {
    take();
    if (const Block* b = held(index)) return b;
    if (cancelled_ && cancelled_()) return nullptr;
    if (std::chrono::steady_clock::now() - start > std::chrono::seconds(10)) {
      failed_.store(true, std::memory_order_release);
      return nullptr;
    }
    std::this_thread::sleep_for(std::chrono::microseconds(200));
  }
}

// A fade out from the last frame heard, where there is nothing to read on from.
void VideoSoundPlayer::letGo(float l, float r) {
  restL_ = restL_ * restEnv_ + l;
  restR_ = restR_ * restEnv_ + r;
  restEnv_ = 1.0f;
}

// What was playing fades out from where it was; the new place fades in, unless it is the sound's very start.
void VideoSoundPlayer::breakAt(int64_t next) {
  const float e = env_ * level_;
  if (rolling_ && e > 0 && next_ > 0 && next_ < frames_) {
    if (tail_ >= 0) letGo(lastL_, lastR_);  // (two breaks within one fade)
    else tail_ = next_, tailEnv_ = e;
  }
  env_ = next <= 0 || next >= frames_ ? 1.0f : 0.0f;
  dropout_ = false;
}

// One frame of the fades that lie over what plays now.
void VideoSoundPlayer::fades(float& l, float& r) {
  if (tail_ >= 0) {
    tailEnv_ -= step_;
    const Block* b = tailEnv_ > 0 && tail_ < frames_ ? held(tail_ / N) : nullptr;
    if (b) {
      const size_t k = static_cast<size_t>(tail_ % N);
      tailL_ = b->l[k] * tailEnv_, tailR_ = b->r[k] * tailEnv_;
      l += tailL_, r += tailR_;
      ++tail_;
    } else {
      if (tailEnv_ > 0 && tail_ < frames_) letGo(tailL_, tailR_);
      tail_ = -1;
      tailL_ = tailR_ = 0;
    }
  }
  if (restEnv_ > 0) {
    restEnv_ = std::max(0.0f, restEnv_ - step_);
    l += restL_ * restEnv_, r += restR_ * restEnv_;
  }
}

void VideoSoundPlayer::render(int64_t first, int n, float* L, float* R) {
  if (!ok_ || n <= 0) return;
  take();
  const float target = gain_.load(std::memory_order_relaxed);
  if (!rolling_ || first != next_) breakAt(first);
  if (!rolling_) level_ = target;
  rolling_ = true;
  int64_t have = -1;
  const Block* b = nullptr;
  for (int i = 0; i < n; ++i) {
    const int64_t at = first + i;
    if (level_ != target) level_ = level_ < target ? std::min(target, level_ + step_) : std::max(target, level_ - step_);
    float l = 0, r = 0;
    if (at < 0 || at >= frames_) {
      env_ = 1.0f;
    } else {
      if (const int64_t index = at / N; index != have) {
        have = index;
        b = held(index);
        if (!b && offline_) b = wait(index);
      }
      if (b) {
        if (env_ < 1.0f) env_ = std::min(1.0f, env_ + step_);
        dropout_ = false;
        const size_t k = static_cast<size_t>(at % N);
        const float g = env_ * level_;
        l = b->l[k] * g, r = b->r[k] * g;
      } else {
        if (env_ > 0) {
          letGo(lastL_, lastR_);
          env_ = 0;
          dropout_ = true;
        }
        gaps_.fetch_add(1, std::memory_order_relaxed);
        if (dropout_) late_.fetch_add(1, std::memory_order_relaxed);
      }
    }
    lastL_ = l, lastR_ = r;
    if (tail_ >= 0 || restEnv_ > 0) fades(l, r);
    L[i] += l, R[i] += r;
  }
  next_ = first + n;
}

void VideoSoundPlayer::rest(int n, float* L, float* R) {
  if (!ok_) return;
  if (rolling_) {
    breakAt(-1);
    rolling_ = false;
    env_ = 0;
    lastL_ = lastR_ = 0;
  }
  for (int i = 0; i < n && (tail_ >= 0 || restEnv_ > 0); ++i) {
    float l = 0, r = 0;
    fades(l, r);
    L[i] += l, R[i] += r;
  }
}

void VideoSoundPlayer::endBlock(int64_t next, int64_t pinA, int64_t pinB) {
  if (!ok_) return;
  take();
  const auto block = [this](int64_t f) { return f < 0 ? int64_t{-1} : f >= frames_ ? int64_t{-1} : f / N; };
  publish(next >= frames_ ? frames_ / N + 1 : std::max<int64_t>(0, next) / N, block(pinA), block(pinB));
}

}  // namespace gl
