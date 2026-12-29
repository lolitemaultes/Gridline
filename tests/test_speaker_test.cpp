// GitHub #114: the speaker test's tone: channels, length, stopping and switching without a click, no allocation.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <new>
#include <vector>
#include "Check.h"
#include "engine/SpeakerTest.h"

#define CHECK(...) expect((__VA_ARGS__), #__VA_ARGS__)

static std::atomic<bool> gCount{false};
static std::atomic<int> gAllocs{0};
void* operator new(std::size_t n) {
  if (gCount.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

using namespace gl;
using Side = SpeakerTest::Side;

namespace {
constexpr double kRate = 48000;

std::vector<float> render(SpeakerTest& t, double seconds, int block = 256, float under = 0.0f) {
  std::vector<float> out(2 * static_cast<size_t>(seconds * kRate), under);
  const size_t frames = out.size() / 2;
  for (size_t at = 0; at < frames; at += static_cast<size_t>(block))
    t.mix(out.data() + 2 * at, static_cast<int>(std::min(frames - at, static_cast<size_t>(block))), kRate);
  return out;
}
float peak(const std::vector<float>& v, int ch, double from = 0, double to = 1e9) {
  float p = 0;
  const size_t end = std::min(v.size() / 2, static_cast<size_t>(std::min(to * kRate, 1e12)));
  for (size_t i = static_cast<size_t>(from * kRate); i < end; ++i) p = std::max(p, std::fabs(v[2 * i + static_cast<size_t>(ch)]));
  return p;
}
float jump(const std::vector<float>& v, int ch) {
  float j = 0;
  for (size_t i = 1; i < v.size() / 2; ++i) j = std::max(j, std::fabs(v[2 * i + static_cast<size_t>(ch)] - v[2 * i - 2 + static_cast<size_t>(ch)]));
  return j;
}
void append(std::vector<float>& a, const std::vector<float>& b) { a.insert(a.end(), b.begin(), b.end()); }
}  // namespace

int main() {
  const float steady = static_cast<float>(SpeakerTest::kLevel * 2 * 3.14159265 * SpeakerTest::kHz / kRate) * 1.1f;
  {
    SpeakerTest t;
    const auto v = render(t, 0.1, 256, 0.25f);
    CHECK(t.playing() == Side::Off);
    CHECK(std::all_of(v.begin(), v.end(), [](float x) { return x == 0.25f; }));
  }
  for (const Side side : {Side::Left, Side::Right, Side::Both}) {
    SpeakerTest t;
    t.start(side);
    CHECK(t.playing() == side);
    const auto v = render(t, 1.0);
    const bool l = side != Side::Right, r = side != Side::Left;
    CHECK(l ? peak(v, 0) > 0.9f * SpeakerTest::kLevel : peak(v, 0) == 0.0f);
    CHECK(r ? peak(v, 1) > 0.9f * SpeakerTest::kLevel : peak(v, 1) == 0.0f);
    CHECK(peak(v, 0) <= SpeakerTest::kLevel && peak(v, 1) <= SpeakerTest::kLevel);
    CHECK(jump(v, 0) < steady && jump(v, 1) < steady);
  }
  {  // ends by itself
    SpeakerTest t;
    t.start(Side::Both);
    const auto v = render(t, 7.0);
    CHECK(t.playing() == Side::Off);
    CHECK(peak(v, 0, 5.8, 5.95) > 0.9f * SpeakerTest::kLevel);
    CHECK(peak(v, 0, 6.1) == 0.0f);
    CHECK(jump(v, 0) < steady);
    t.start(Side::Left);
    CHECK(peak(render(t, 0.5), 0) > 0.9f * SpeakerTest::kLevel);
  }
  {  // stop, and start again at once
    SpeakerTest t;
    t.start(Side::Left);
    auto v = render(t, 0.5);
    t.stop();
    CHECK(t.playing() == Side::Off);
    append(v, render(t, 0.5));
    CHECK(peak(v, 0, 0.6) == 0.0f);
    t.start(Side::Left);
    append(v, render(t, 0.105));
    t.stop();
    t.start(Side::Left);
    append(v, render(t, 5.95));
    CHECK(t.playing() == Side::Left);
    CHECK(jump(v, 0) < steady);
  }
  {  // another side takes over, with a full length of its own
    SpeakerTest t;
    t.start(Side::Left);
    auto v = render(t, 3.0);
    t.start(Side::Right);
    append(v, render(t, 5.9));
    CHECK(t.playing() == Side::Right);
    CHECK(peak(v, 0, 3.1) == 0.0f && peak(v, 1, 0, 3.0) == 0.0f && peak(v, 1, 3.1) > 0.9f * SpeakerTest::kLevel);
    CHECK(jump(v, 0) < steady && jump(v, 1) < steady);
  }
  {  // the length is seconds at any rate, and the audio thread never allocates
    SpeakerTest t;
    std::vector<float> b(2 * 512);
    t.start(Side::Both);
    gCount = true;
    for (int i = 0; i < 96000 * 59 / 10 / 512; ++i) t.mix(b.data(), 512, 96000);
    gCount = false;
    CHECK(gAllocs == 0);
    CHECK(t.playing() == Side::Both);
    for (int i = 0; i < 96000 / 512; ++i) t.mix(b.data(), 512, 96000);
    CHECK(t.playing() == Side::Off);
  }
  return finish();
}
