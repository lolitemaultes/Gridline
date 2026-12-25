// Gridline — K-477 H1: the chord lane in the engine is realtime-safe and deterministic.
//  1. playing a song across chord and key changes (a synth with an arpeggiator note effect, song mode)
//     allocates nothing on the audio thread; the lookups a plugin makes (harmonySpanAt,
//     harmonyNextChord, hostChordOf, ProcessContext::harmonyAt) allocate nothing either;
//  2. the counter catches an allocating harmony lookup (building the timeline inside the counted
//     section counts), so check 1 would fail if the lookup allocated;
//  3. a song with chords renders identically at blocks of 64, 256 and 1024 frames;
//  4. an empty chord lane and a filled one render the same samples while nothing follows the lane
//     (the chord lane alone changes no sound).
// (The allocation counter is J-109's, tests/test_j109.cpp.)
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/Harmony.h"
#include "core/SongTools.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"

// ---- allocation counter (realtime-safety checks) ----
// The stack of the first counted allocation is kept (where CMake found a
// linkable backtrace(): glibc, macOS, libexecinfo on the BSDs) and printed when
// a no-allocation check fails, so a failure on a CI machine says where it came from.
#if defined(GL_HAVE_BACKTRACE) && !defined(_WIN32)
#include <execinfo.h>
#define GL_J109_BACKTRACE 1
#endif
namespace {
thread_local bool gCount = false;
std::atomic<long> gAllocs{0};
#ifdef GL_J109_BACKTRACE
void* gFrames[48];
int gFrameCount = -1;  // -1: armed, nothing captured yet
#endif
void counted(std::size_t n) {
  gAllocs.fetch_add(1, std::memory_order_relaxed);
#ifdef GL_J109_BACKTRACE
  if (gFrameCount < 0) {
    gCount = false;  // (backtrace may allocate the first time)
    gFrameCount = backtrace(gFrames, 48);
    gCount = true;
  }
#endif
  (void)n;
}
void armTrace() {
#ifdef GL_J109_BACKTRACE
  gFrameCount = -1;
#endif
}
void printTrace() {
#ifdef GL_J109_BACKTRACE
  if (gFrameCount <= 0) return;
  std::fprintf(stderr, "# first allocation on the audio thread:\n");
  std::fflush(stderr);
  backtrace_symbols_fd(gFrames, gFrameCount, 2);
#endif
}
}  // namespace
void* operator new(std::size_t n) {
  if (gCount) counted(n);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (gCount) counted(n);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11  // (GCC 11 added this warning)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"  // the replaced operator new is malloc
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;

namespace {

constexpr double kSr = 48000.0;

// C | Am | F | G (key C major, G major from bar 3), a synth playing a held chord through an arpeggiator.
Song makeSong(bool chords) {
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  const ObjectId ch = d.addChannel("synth", "gl.synth");
  d.addNoteFx(ch, "gl.arp");
  const ObjectId pat = d.song().patterns[0].id;
  for (int p : {60, 64, 67}) d.addNote(pat, ch, Note(0, 4 * bar, p, 100));
  d.addClip(pat, 0, 0, 4 * bar);
  if (chords)
    d.editHarmony("chords", [&](Harmony& h, Song& ids) {
      harmony::typeChords(h, ids, 0, bar, "C Am F G");
      harmony::setKey(h, ids, 0, 0, 1);
      harmony::setKey(h, ids, 2 * bar, 7, 1);
    });
  return d.song();
}

std::vector<float> render(const Song& s, int block, int frames, long* allocs) {
  ProgramBuilder b;
  b.setSampleRate(kSr);
  AudioEngine e(kSr);
  e.setProgram(b.build(s));
  e.setLooping(false);
  e.setMode(PlayMode::Song);
  e.play();
  std::vector<float> L(static_cast<size_t>(block)), R(static_cast<size_t>(block)), out;
  out.reserve(static_cast<size_t>(frames) * 2);
  if (allocs) *allocs = 0;
  armTrace();
  for (int at = 0; at < frames; at += block) {
    gAllocs = 0;
    gCount = true;
    e.process(L.data(), R.data(), block);
    gCount = false;
    if (allocs) *allocs += gAllocs.load();
    for (int i = 0; i < block; ++i) out.push_back(L[static_cast<size_t>(i)]), out.push_back(R[static_cast<size_t>(i)]);
  }
  return out;
}

void testNoAllocation() {
  const Song s = makeSong(true);
  const Tick bar = s.barTicks();
  const double secs = 4.0 * static_cast<double>(bar) / s.ppq * 60.0 / s.tempo;
  const int frames = static_cast<int>(secs * kSr) + 4096;
  render(s, 256, 1024, nullptr);  // (first-use setup outside the count)
  long allocs = -1;
  const std::vector<float> out = render(s, 256, frames, &allocs);
  float peak = 0;
  for (float v : out) peak = std::max(peak, std::fabs(v));
  expect(peak > 1e-3f, "1: the arpeggiated synth sounds across the four chords");
  if (allocs != 0) printTrace();
  expect(allocs == 0, "1: playing across chord and key changes allocates nothing on the audio thread");

  const std::vector<HarmonySpan> t = ops::harmonyTimeline(s, 4 * bar);
  ProcessContext ctx;
  ctx.harmony = t.data();
  ctx.harmonyCount = static_cast<int>(t.size());
  armTrace();
  gAllocs = 0;
  gCount = true;
  int found = 0;
  for (Tick k = 0; k < 4 * bar; k += 7) {
    const HarmonySpan* sp = ctx.harmonyAt(static_cast<double>(k));
    found += sp && sp->hasChord();
    found += harmonyNextChord(t.data(), ctx.harmonyCount, static_cast<double>(k)) != nullptr;
    found += hostChordOf(sp).valid;
    found += fitsKey(sp ? sp->keyMask : 0, sp ? sp->pcMask : 0);
  }
  gCount = false;
  const long lookups = gAllocs.load();
  if (lookups != 0) printTrace();
  expect(found > 0 && lookups == 0, "1: the lookups a plugin makes allocate nothing");

  // 2. the counter sees an allocating lookup
  gAllocs = 0;
  gCount = true;
  const std::vector<HarmonySpan> again = ops::harmonyTimeline(s, 4 * bar);
  gCount = false;
  expect(gAllocs.load() > 0 && again.size() == t.size(), "2: an allocating harmony call is counted (the check above would fail)");
}

void testDeterminism() {
  const Song s = makeSong(true);
  const int frames = 3 * 48000;
  const std::vector<float> a = render(s, 64, frames, nullptr), b = render(s, 256, frames, nullptr), c = render(s, 1024, frames, nullptr);
  auto same = [](const std::vector<float>& x, const std::vector<float>& y) {
    const size_t n = std::min(x.size(), y.size());
    for (size_t i = 0; i < n; ++i)
      if (x[i] != y[i]) return false;
    return n > 0;
  };
  expect(same(a, b) && same(b, c), "3: a song with chords renders identically at blocks of 64, 256 and 1024");
  const std::vector<float> none = render(makeSong(false), 256, frames, nullptr);
  expect(same(none, b), "4: with nothing following the lane, the chord lane changes no sample");
}

}  // namespace

int main() {
  testNoAllocation();
  testDeterminism();
  return finish();
}
