// K-94 V7a: the reader that plays a video's sound copy from disk (engine/VideoSound.h): every frame in its place, stereo
// and folded, at any pair of rates, over jumps and loops, with nothing done on the audio thread that could block it.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <new>
#include <string>
#include <thread>
#include <vector>
#include "../src/engine/VideoSound.h"
#include "Check.h"

namespace {
std::atomic<bool> gCount{false};
std::atomic<int> gAllocs{0};
}  // namespace
void* operator new(std::size_t n) {
  if (gCount.load(std::memory_order_relaxed)) gAllocs.fetch_add(1);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) { return ::operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "AllocCounter.h"

using namespace gl;
namespace fs = std::filesystem;

static fs::path gDir;
static void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }

// frame(i, c) as 24 bit samples in [-1, 1).
template <class F>
static video::SoundFile wav(const std::string& name, int rate, int channels, int64_t frames, F frame, bool rf64 = false) {
  std::string d;
  const auto le = [&d](uint64_t v, int n) {
    for (int i = 0; i < n; ++i) d.push_back(static_cast<char>(v >> (8 * i) & 0xFF));
  };
  const uint64_t data = static_cast<uint64_t>(frames) * static_cast<uint64_t>(channels) * 3;
  d += rf64 ? "RF64" : "RIFF";
  le(rf64 ? 0xFFFFFFFFu : data + 36, 4);
  d += "WAVE";
  if (rf64) d += "ds64", le(28, 4), le(data + 72, 8), le(data, 8), le(static_cast<uint64_t>(frames), 8), le(0, 4);
  d += "fmt ";
  le(16, 4), le(1, 2), le(static_cast<uint64_t>(channels), 2), le(static_cast<uint64_t>(rate), 4);
  le(static_cast<uint64_t>(rate * channels * 3), 4), le(static_cast<uint64_t>(channels * 3), 2), le(24, 2);
  d += "data";
  le(rf64 ? 0xFFFFFFFFu : data, 4);
  for (int64_t i = 0; i < frames; ++i)
    for (int c = 0; c < channels; ++c) le(static_cast<uint64_t>(static_cast<uint32_t>(std::lround(frame(i, c) * 8388608.0))), 3);
  video::SoundFile f;
  f.path = (gDir / name).string();
  f.rate = rate, f.channels = channels, f.frames = f.ready = frames;
  if (std::FILE* o = std::fopen(f.path.c_str(), "wb")) std::fwrite(d.data(), 1, d.size(), o), std::fclose(o);
  return f;
}

// A value that says which frame it is (24 bits hold it exactly).
static double stamp(int64_t i, int c) { return static_cast<double>((i * 7 + c * 3) % 8000000 - 4000000) / 8388608.0; }
static float stampF(int64_t i, int c) { return static_cast<float>(stamp(i, c)); }

struct Out {
  std::vector<float> l, r;
};
// Plays [from, from + n) in blocks, as one callback each.
static void play(VideoSoundPlayer& p, int64_t from, int64_t n, int block, Out& o, int64_t pinA = -1, int64_t pinB = -1) {
  const size_t at = o.l.size();
  o.l.resize(at + static_cast<size_t>(n));
  o.r.resize(at + static_cast<size_t>(n));
  for (int64_t i = 0; i < n; i += block) {
    const int k = static_cast<int>(std::min<int64_t>(block, n - i));
    p.render(from + i, k, o.l.data() + at + i, o.r.data() + at + i);
    p.endBlock(from + i + k, pinA, pinB);
  }
}
static void settle(VideoSoundPlayer& p, uint64_t blocks) {  // until the reader has read so many
  for (int i = 0; i < 4000 && p.blocksRead() < blocks; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

int main() {
  gDir = fs::temp_directory_path() / ("gl-k094-sound-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directories(gDir);
  constexpr int64_t N = VideoSoundPlayer::kBlockFrames;

  const video::SoundFile st = wav("stereo.wav", 48000, 2, 600000, stamp);
  {  // offline: every frame exactly, over its two ends, whatever the block size
    for (int block : {64, 511, 4096, 5000}) {
      VideoSoundPlayer p(st, 48000, true);
      expect(p.ok() && p.frames() == 600000, "the copy opens");
      Out o;
      play(p, -1000, 602000, block, o);
      bool same = true;
      for (int64_t i = 0; i < 602000; ++i) {
        const int64_t f = i - 1000;
        const bool in = f >= 0 && f < 600000;
        same = same && o.l[static_cast<size_t>(i)] == (in ? stampF(f, 0) : 0.0f) && o.r[static_cast<size_t>(i)] == (in ? stampF(f, 1) : 0.0f);
      }
      check(same, "a render gives every frame of the file, silence before and after (block " + std::to_string(block) + ")");
      expect(p.gapFrames() == 0 && !p.failed(), "and has no hole");
    }
  }
  {  // RF64 reads the same
    const video::SoundFile f = wav("long.wav", 48000, 2, 20000, stamp, true);
    VideoSoundPlayer p(f, 48000, true);
    Out o;
    play(p, 0, 20000, 512, o);
    expect(p.ok() && o.l[12345] == stampF(12345, 0) && o.r[19999] == stampF(19999, 1), "RF64: the same frames");
  }
  {  // mono, 5.1 and 7.1
    const video::SoundFile m = wav("mono.wav", 48000, 1, 9000, [](int64_t, int) { return 0.25; });
    VideoSoundPlayer p(m, 48000, true);
    Out o;
    play(p, 0, 9000, 512, o);
    expect(o.l[5000] == 0.25f && o.r[5000] == 0.25f, "mono: on both sides");
    const video::SoundFile s = wav("51.wav", 48000, 6, 9000, [](int64_t, int c) { return c == 2 ? 0.5 : c == 3 ? 0.9 : 0.0; });
    VideoSoundPlayer q(s, 48000, true);
    Out t;
    play(q, 0, 9000, 512, t);
    expect(std::fabs(t.l[5000] - 0.5f * 0.70710678f) < 1e-4f && t.l[5000] == t.r[5000], "5.1: the centre at -3 dB on both sides, the LFE left out");
  }
  {  // other rates: the right place after a long time (no drift), the right pitch, no loss of level
    for (const auto& [from, to] : {std::pair{44100, 48000}, std::pair{48000, 44100}, std::pair{48000, 96000}, std::pair{96000, 44100}}) {
      const double hz = 997.0;
      const int rate = from;  // (C++17: a lambda takes no structured binding)
      const video::SoundFile f = wav("rate.wav", from, 2, from * 6LL, [&](int64_t i, int c) {
        return (c ? 0.25 : 0.5) * std::sin(2 * 3.14159265358979323846 * hz * static_cast<double>(i) / rate);
      });
      VideoSoundPlayer p(f, to, true);
      Out o;
      play(p, 0, to * 6LL, 480, o);
      double worst = 0;
      for (int64_t i = to; i < to * 5LL; ++i)
        worst = std::max(worst, std::fabs(o.l[static_cast<size_t>(i)] - 0.5 * std::sin(2 * 3.14159265358979323846 * hz * static_cast<double>(i) / to)));
      check(worst < 2e-4, std::to_string(from) + " to " + std::to_string(to) + ": every frame where it belongs (worst " + std::to_string(worst) + ")");
    }
  }
  {  // live: what is parked is there when Play is pressed; playing on is without a hole and the audio thread allocates nothing
    VideoSoundPlayer p(st, 48000, false);
    p.endBlock(0, -1, -1);
    settle(p, VideoSoundPlayer::kAhead);
    Out o;
    o.l.reserve(400000), o.r.reserve(400000);
    std::vector<float> l(256), r(256);
    gAllocs = 0;
    bool same = true;
    for (int64_t i = 0; i < 300000 / 256; ++i) {
      std::fill(l.begin(), l.end(), 0.0f), std::fill(r.begin(), r.end(), 0.0f);
      p.render(i * 256, 256, l.data(), r.data());
      p.endBlock((i + 1) * 256, 0, -1);
      for (int k = 0; k < 256; ++k) same = same && l[static_cast<size_t>(k)] == stampF(i * 256 + k, 0);
      if (i % 40 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    check(same && p.gapFrames() == 0, "live: 300000 frames, none missing (" + std::to_string(p.gapFrames()) + ")");
  }
  {  // counted alone: the reader rests, so only the audio side's own allocations are seen
    VideoSoundPlayer p(st, 48000, false);
    p.endBlock(0, -1, -1);
    settle(p, VideoSoundPlayer::kAhead);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::vector<float> l(512), r(512);
    gAllocs = 0, gCount = true;
    for (int i = 0; i < 6; ++i) p.render(i * 512, 512, l.data(), r.data());
    p.rest(512, l.data(), r.data());
    gCount = false;
    expect(gAllocs == 0, "the audio side allocates nothing");
  }
  {  // a loop: its start is kept ready, so going round has no hole
    VideoSoundPlayer p(st, 48000, false);
    const int64_t a = 100000, b = 420000;
    p.endBlock(b - 2000, a, -1);
    settle(p, VideoSoundPlayer::kAhead + VideoSoundPlayer::kPinBlocks);
    Out o;
    play(p, b - 2000, 2000, 500, o, a);
    play(p, a, 20000, 500, o, a);
    expect(p.gapFrames() == 0, "a loop goes round without a hole");
    expect(o.l[2000 + 1000] == stampF(a + 1000, 0), "and is exact again after the fade");
  }
  {  // jumps, stops and mutes do not click: a steady tone never steps by more than the tone itself and the fade
    const double w = 2 * 3.14159265358979323846 * 100.0 / 48000;
    const video::SoundFile f = wav("tone.wav", 48000, 2, 400000, [&](int64_t i, int) { return 0.8 * std::sin(w * static_cast<double>(i)); });
    VideoSoundPlayer p(f, 48000, true);
    Out o;
    play(p, 1000, 4096, 256, o);
    play(p, 200120, 4096, 256, o);          // a jump
    play(p, 100360, 100, 50, o);            // two within one fade
    play(p, 300240, 4096, 256, o);
    p.setGain(0);
    play(p, 304336, 4096, 256, o);
    const float muted = o.l.back();
    p.setGain(1);
    play(p, 308432, 4096, 256, o);
    const size_t at = o.l.size();
    o.l.resize(at + 1024), o.r.resize(at + 1024);
    for (int i = 0; i < 4; ++i) p.rest(256, o.l.data() + at + i * 256, o.r.data() + at + i * 256);
    double step = 0;
    for (size_t i = 1; i < o.l.size(); ++i) step = std::max(step, std::fabs(static_cast<double>(o.l[i]) - o.l[i - 1]));
    check(step < 0.8 * w * 2 + 3 * 0.8 / 240, "no click at a jump, a stop or a mute (largest step " + std::to_string(step) + ")");
    expect(muted == 0.0f && o.l.back() == 0.0f, "muted and stopped are silence");
  }
  {  // a copy still being made plays up to where it is written, and goes on when there is more
    video::SoundFile f = st;
    f.ready = 10 * N + 5;
    VideoSoundPlayer p(f, 48000, false);
    p.endBlock(0, -1, -1);
    settle(p, 10);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    expect(p.blocksRead() == 10, "an unfinished copy: only whole blocks that are written");
    Out o;
    play(p, 9 * N, 2 * N, 512, o);
    expect(o.l[static_cast<size_t>(N) - 1] == stampF(10 * N - 1, 0) && p.lateFrames() == static_cast<uint64_t>(N), "past them it is silent, and counted");
    p.setReady(600000);
    p.endBlock(11 * N, -1, -1);
    settle(p, 15);
    Out q;
    play(p, 11 * N, N, 512, q);
    expect(q.l[3000] == stampF(11 * N + 3000, 0), "more is written: it plays on");
  }
  {  // a render that cannot have a block says so and does not hang; Cancel stops the wait at once
    video::SoundFile f = st;
    f.ready = 0;
    VideoSoundPlayer p(f, 48000, true);
    std::atomic<bool> cancel{false};
    p.setCancelled([&] { return cancel.load(); });
    std::thread t([&] { std::this_thread::sleep_for(std::chrono::milliseconds(100)), cancel = true; });
    const auto t0 = std::chrono::steady_clock::now();
    Out o;
    play(p, 0, 512, 512, o);
    t.join();
    expect(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5) && !p.failed(), "Cancel ends the wait of a render");
    p.setCancelled({});
    play(p, 512, 512, 512, o);
    expect(p.failed(), "a block that never comes makes the render fail");
  }
  {  // what is not a sound copy
    video::SoundFile f = st;
    f.path = (gDir / "none.wav").string();
    expect(!VideoSoundPlayer(f, 48000, false).ok(), "no file: not ok");
    f = st, f.channels = 6;
    expect(!VideoSoundPlayer(f, 48000, false).ok(), "another number of channels than said: not ok");
    std::vector<float> l(64), r(64);
    VideoSoundPlayer p(f, 48000, false);
    p.render(0, 64, l.data(), r.data()), p.endBlock(64, -1, -1), p.rest(64, l.data(), r.data());
    expect(l[5] == 0, "and playing it is silence");
  }
  std::error_code ec;
  fs::remove_all(gDir, ec);
  return finish();
}
