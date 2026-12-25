// Gridline - K-627: a click in the preview's waveform. Out of time (Sync off, song stopped) the sound jumps at once, with a short
// crossfade; in time with a playing song the jump waits for the next "Start on next" line and lands on a beat of the sound.
//  - on the exact sample at 44.1, 48 and 96 kHz, the same output for blocks of 64 to 1024 frames;
//  - in time with the song for 64 bars after it, across a tempo change, at half and double speed, over the song's loop, with a file
//    a little longer than its beats;
//  - replaced, taken back, cleared by Stop and by another sound; a sound still waiting to start takes the new place;
//  - a song loop with no line in it, a change of the time signature, a moved song position;
//  - during a count-in it goes on freely and is in time from the song's first beat;
//  - no allocation on the audio thread;
//  - a loop repeats after the beats its file states, or the nearest whole ones: cut shorter it crossfades, longer it fades to silence;
//  - out of time, and as a clip in the song, the same file plays to the bit as it is;
//  - jumps closer together than the crossfade, and a jump right before a stop;
//  - no louder step at a jump, a replaced sound or a stop than the sound itself has.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Export.h"
#include "engine/Program.h"
#include "engine/Sample.h"
#include "engine/TimeStretch.h"

// ---- allocation counter: only while the engine renders
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"  // the replaced operator new is malloc
#endif
static thread_local bool gCount = false;
static thread_local int gAllocs = 0;
void* operator new(std::size_t n) {
  if (gCount) ++gAllocs;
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
using Quant = AudioEngine::PreviewQuant;

namespace {

constexpr double kPi = 3.14159265358979323846;

Song silentSong(double bpm, int bars, int num = 4, int den = 4) {
  Song s = makeEmptySong();
  s.tempo = bpm;
  s.timeSigNum = num, s.timeSigDen = den;
  s.patterns[0].bars = 1;
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Pattern;
  c.pattern = s.patterns[0].id;
  c.start = 0;
  c.length = s.barTicks() * bars;
  s.playlist.push_back(c);
  return s;
}

// A loop whose every beat has a pitch of its own (300, 400, 500 ... Hz), so that a moment of the output says which beat it is;
// each beat starts with a quick attack and dies away before the next.
double beatHz(int beat) { return 300.0 + 100.0 * beat; }
SamplePtr beatLoop(double bpm, int beats, double rate, double extraSeconds = 0) {
  const double perBeat = 60.0 / bpm * rate;
  auto s = std::make_shared<Sample>();
  s->path = "beats.wav";
  s->sampleRate = rate;
  const size_t n = static_cast<size_t>(std::llround(perBeat * beats + extraSeconds * rate));
  s->left.assign(n, 0.f);
  for (size_t i = 0; i < n; ++i) {
    const int b = static_cast<int>(static_cast<double>(i) / perBeat);
    if (b >= beats) break;
    const double at = static_cast<double>(i) - b * perBeat, t = at / rate;
    const double env = std::min(1.0, t / 0.001) * std::min(1.0, std::max(0.0, (perBeat - at) / rate - 0.01) / 0.02);
    s->left[i] = static_cast<float>(0.5 * env * std::sin(2 * kPi * beatHz(b) * t));
  }
  s->right = s->left;
  return s;
}
// A 4 ms click centred on every beat.
SamplePtr clickLoop(double bpm, int beats, double rate, double extraSeconds) {
  const double perBeat = 60.0 / bpm * rate;
  auto s = std::make_shared<Sample>();
  s->path = "clicks.wav";
  s->sampleRate = rate;
  s->left.assign(static_cast<size_t>(std::llround(perBeat * beats + extraSeconds * rate)), 0.f);
  const int half = static_cast<int>(0.002 * rate);
  for (int b = 0; b < beats; ++b)
    for (int k = -half; k <= half; ++k) {
      const int64_t i = std::llround(b * perBeat) + k, n = std::llround(perBeat * beats);
      s->left[static_cast<size_t>((i + n) % n)] = static_cast<float>(0.9 * (0.5 + 0.5 * std::cos(kPi * k / half)) * std::cos(2 * kPi * 1500 * k / rate));
    }
  s->right = s->left;
  return s;
}
SamplePtr sine(double hz, double seconds, double rate, double phase = 0) {
  auto s = std::make_shared<Sample>();
  s->path = "sine.wav";
  s->sampleRate = rate;
  s->left.resize(static_cast<size_t>(seconds * rate));
  for (size_t i = 0; i < s->left.size(); ++i) s->left[i] = static_cast<float>(0.5 * std::sin(2 * kPi * hz * static_cast<double>(i) / rate + phase));
  s->right = s->left;
  return s;
}

struct Rig {
  double rate;
  int block;
  ProgramBuilder pb;
  Song song;
  AudioEngine eng;
  std::vector<float> L, R;  // everything rendered so far
  Rig(const Song& s, double sr, int blockFrames, PlayMode mode = PlayMode::Song) : rate(sr), block(blockFrames), song(s), eng(sr) {
    eng.setProgram(pb.build(song));
    eng.setMode(mode);
  }
  size_t at() const { return L.size(); }
  void run(size_t to) {  // up to that frame of the output (the last block may be shorter)
    while (L.size() < to) {
      const int k = static_cast<int>(std::min<size_t>(static_cast<size_t>(block), to - L.size()));
      const size_t o = L.size();
      L.resize(o + static_cast<size_t>(k)), R.resize(L.size());
      gCount = true;
      eng.process(L.data() + o, R.data() + o, k);
      gCount = false;
    }
  }
  size_t beat(double b) const { return static_cast<size_t>(std::llround(b * 60.0 / song.tempo * rate)); }
};

AudioEngine::PreviewOptions synced(double bpm, Quant q = Quant::Bar, double speed = 1.0) {
  AudioEngine::PreviewOptions o;
  o.synced = true;
  o.sampleBpm = bpm;
  o.quant = q;
  o.speedMult = speed;
  return o;
}

// Which beat's pitch sounds in the 60 ms from frame `at` (-1: nothing).
int heardBeat(const std::vector<float>& x, size_t at, double rate, int beats) {
  const size_t n = static_cast<size_t>(0.06 * rate);
  if (at + n > x.size()) return -2;
  double best = 0.02;
  int which = -1;
  for (int b = 0; b < beats; ++b) {
    double re = 0, im = 0;
    for (size_t i = 0; i < n; ++i) {
      const double w = 0.5 - 0.5 * std::cos(2 * kPi * (static_cast<double>(i) + 0.5) / static_cast<double>(n));
      const double ph = 2 * kPi * beatHz(b) * static_cast<double>(i) / rate;
      re += w * static_cast<double>(x[at + i]) * std::cos(ph), im += w * static_cast<double>(x[at + i]) * std::sin(ph);
    }
    const double m = std::hypot(re, im) * 4 / static_cast<double>(n);
    if (m > best) best = m, which = b;
  }
  return which;
}
// The first frame at or after `from` where the sound rises over a tenth of its height, after having been quiet.
int64_t onset(const std::vector<float>& x, size_t from, size_t to) {
  for (size_t i = from; i < std::min(to, x.size()); ++i)
    if (std::fabs(x[i]) > 0.03f) return static_cast<int64_t>(i);
  return -1;
}
float maxStep(const std::vector<float>& x, size_t from, size_t to) {
  float m = 0;
  for (size_t i = std::max<size_t>(1, from); i < std::min(to, x.size()); ++i) m = std::max(m, std::fabs(x[i] - x[i - 1]));
  return m;
}

void testOnTheLine() {
  for (const double rate : {44100.0, 48000.0, 96000.0}) {
    std::vector<float> first;
    for (const int block : {64, 256, 441, 1024}) {
      Rig g(silentSong(120, 16), rate, block);
      SamplePtr s = beatLoop(120, 8, rate);
      g.eng.play();
      g.eng.preview(s, synced(120));
      g.run(g.beat(5));  // it started at 0: beat 5 of the song, beat 5 of the sound
      g.run((g.at() / 1024 + 2) * 1024);  // the click falls on the same frame for every block size
      g.eng.jumpPreview(2.2 * 0.5 * rate);  // near the sound's beat 2
      g.run(g.beat(12));
      char name[160];
      const std::string tag = std::to_string(static_cast<int>(rate)) + " Hz, blocks of " + std::to_string(block);
      const int before = heardBeat(g.L, g.beat(7.2), rate, 8), after = heardBeat(g.L, g.beat(8.2), rate, 8), next = heardBeat(g.L, g.beat(9.2), rate, 8);
      std::snprintf(name, sizeof name, "%s: the sound goes on until the bar line and then plays the clicked beat (7 > 2, 3: %d > %d, %d)", tag.c_str(), before, after, next);
      expect(before == 7 && after == 2 && next == 3, name);
      const int64_t on = onset(g.L, g.beat(8) - static_cast<size_t>(0.004 * rate), g.beat(9)) - static_cast<int64_t>(g.beat(8));
      // The same attack without a jump, for comparison: where the first beat of the sound rises at the very start.
      Rig ref(silentSong(120, 16), rate, block);
      ref.eng.play();
      ref.eng.preview(s, synced(120));
      ref.run(ref.beat(3));
      const int64_t want = onset(ref.L, ref.beat(2) - static_cast<size_t>(0.004 * rate), ref.beat(3)) - static_cast<int64_t>(ref.beat(2));
      std::snprintf(name, sizeof name, "%s: on the line's own sample, its attack whole (%lld against %lld frames)", tag.c_str(), static_cast<long long>(on), static_cast<long long>(want));
      expect(on >= 0 && static_cast<double>(std::llabs(on - want)) <= 0.00005 * rate, name);
      if (first.empty()) first = g.L;
      float diff = 0;
      for (size_t i = 0; i < std::min(first.size(), g.L.size()); ++i) diff = std::max(diff, std::fabs(first[i] - g.L[i]));
      std::snprintf(name, sizeof name, "%s: the same output as with blocks of 64 (largest difference %g)", tag.c_str(), static_cast<double>(diff));
      expect(diff < 1e-4f, name);
    }
  }
}

void testLaunchGrid() {
  const struct { Quant q; double line; const char* name; } cases[] = {
      {Quant::Eighth, 5.5, "1/8"}, {Quant::Quarter, 6, "1/4"}, {Quant::Half, 6, "1/2"}, {Quant::Bar, 8, "1 bar"}};
  for (const auto& c : cases) {
    Rig g(silentSong(120, 16), 48000, 256);
    g.eng.play();
    g.eng.preview(beatLoop(120, 8, 48000), synced(120, c.q));
    g.run(g.beat(5.1));
    g.eng.jumpPreview(1.0 * 24000);
    g.run(g.beat(5.1) + 512);
    const AudioEngine::PreviewQueue q = g.eng.previewQueue();
    char name[160];
    std::snprintf(name, sizeof name, "%s: the queue says where to (beat 1: %.0f) and when (song beat %.2f, expected %.2f)", c.name, q.pos, q.at / g.song.ppq, c.line);
    expect(q.queued && std::fabs(q.pos - 24000) < 1 && std::fabs(q.at / g.song.ppq - c.line) < 1e-6 && q.fill >= 0 && q.fill < 1, name);
    g.run(g.beat(c.line + 1));
    std::snprintf(name, sizeof name, "%s: heard from there on, and the queue is empty", c.name);
    expect(heardBeat(g.L, g.beat(c.line + 0.2), 48000, 8) == 1 && !g.eng.previewQueue().queued, name);
  }
}

void testSnap() {
  // Exact: the clicked frame itself, still on the line. With 1/8 it lands on eighths.
  Rig g(silentSong(120, 16), 48000, 256);
  auto s = sine(440, 4.0, 48000);
  g.eng.play();
  g.eng.preview(s, synced(120, Quant::Eighth));
  g.run(g.beat(1.1));
  g.eng.jumpPreview(1.3 * 24000);
  g.run(g.at() + 256);
  expect(std::fabs(g.eng.previewQueue().pos - 1.5 * 24000) < 1, "with 1/8 a click lands on the sound's eighths");
  g.eng.jumpPreview(1.3 * 24000, true);
  g.run(g.at() + 256);
  expect(std::fabs(g.eng.previewQueue().pos - 1.3 * 24000) < 1, "exact: on the clicked frame");
  const PreviewBeats b = previewBeats(s->frames(), 48000, 120, 120);
  expect(std::fabs(previewSnap(b, 1.3 * 24000, false, false) - 24000) < 1 && std::fabs(previewSnap(b, 7.9 * 24000, false, false) - 7 * 24000) < 1,
         "the landing line's place comes from the same rule; the last beat at the very end");
  const PreviewBeats f = previewBeats(8 * 60.0 / 174 * 48000, 48000, 174, 87);
  expect(std::fabs(f.beatFrames - 60.0 / 87 * 48000) < 1e-6 && f.loopBeats == 4, "a 174 BPM loop in an 87 BPM song has the song's beats");
}

void testStaysInTime() {
  struct Case { const char* name; double speed, extra; bool ramp; };
  for (const Case& c : {Case{"for 64 bars", 1, 0, false}, Case{"at half speed", 0.5, 0, false}, Case{"at double speed", 2, 0, false},
                        Case{"across a tempo change", 1, 0, true}, Case{"with a file 1 % too long", 1, 0.04, false}}) {
    const double rate = 44100;
    for (const bool clicks : {false, true}) {  // which beat it is by its pitch, then its time by a short click on every beat
      Rig g(silentSong(120, 80), rate, 512);
      g.eng.play();
      g.eng.preview(clicks ? clickLoop(120, 8, rate, c.extra) : beatLoop(120, 8, rate, c.extra), synced(120, Quant::Bar, c.speed));
      g.run(g.beat(5.3));
      g.eng.jumpPreview(3 * 0.5 * rate);  // to beat 3 at the song's beat 8
      size_t from = g.beat(8);
      double beat0 = 8;
      if (c.ramp) {
        g.run(g.beat(12));
        g.song.tempo = 132;
        g.eng.setProgram(g.pb.build(g.song));
        from = g.at(), beat0 = 12;
      }
      const double perBeat = 60.0 / g.song.tempo * rate;
      const int song = c.ramp ? 40 : 256;
      g.run(from + static_cast<size_t>((song + 1) * perBeat));
      int wrong = 0, read = 0;
      double worst = 0;
      for (int k = 2; k < song; k += 7) {
        // (at half speed a beat of the sound lasts two of the song's)
        const double soundBeat = 3 + (beat0 - 8 + k) * c.speed;
        if (std::fabs(soundBeat - std::round(soundBeat)) > 1e-9) continue;
        const size_t at = from + static_cast<size_t>(std::llround(k * perBeat));
        ++read;
        if (!clicks && heardBeat(g.L, at + static_cast<size_t>(0.02 * rate), rate, 8) != static_cast<int>(std::llround(soundBeat)) % 8) ++wrong;
        if (!clicks) continue;
        double e = 0, m = 0;  // the click's centre of energy
        const int64_t w = static_cast<int64_t>(0.02 * rate);
        for (int64_t i = -w; i <= w; ++i) {
          const double v = static_cast<double>(g.L[static_cast<size_t>(static_cast<int64_t>(at) + i)]);
          e += v * v, m += v * v * static_cast<double>(i);
        }
        worst = std::max(worst, e > 0.01 ? std::fabs(m / e) / rate : 1.0);
      }
      char name[200];
      if (clicks) std::snprintf(name, sizeof name, "%s: in time with the song (off by at most %.3f ms of 1)", c.name, 1000.0 * worst);
      else std::snprintf(name, sizeof name, "%s: every beat of the sound on its beat of the song (%d of %d wrong)", c.name, wrong, read);
      expect(read > 4 && (clicks ? worst < 0.001 : wrong == 0), name);
    }
  }
}

void testChangeOfMind() {
  const double rate = 48000;
  auto start = [&](Rig& g) {
    g.eng.play();
    g.eng.preview(beatLoop(120, 8, rate), synced(120));
    g.run(g.beat(5));
    g.eng.jumpPreview(2 * 24000);
    g.run(g.beat(5.5));
  };
  {
    Rig g(silentSong(120, 16), rate, 256);
    start(g);
    g.eng.jumpPreview(6 * 24000);
    g.run(g.beat(9));
    expect(heardBeat(g.L, g.beat(8.2), rate, 8) == 6, "a second click replaces the queued place");
  }
  {
    Rig g(silentSong(120, 16), rate, 256);
    start(g);
    g.eng.cancelPreviewJump();
    g.run(g.beat(9));
    expect(!g.eng.previewQueue().queued && heardBeat(g.L, g.beat(8.2), rate, 8) == 0 && g.eng.previewing(), "taken back: the sound goes on as if nothing had been clicked");
  }
  {
    Rig g(silentSong(120, 16), rate, 256);
    start(g);
    g.eng.stop();
    g.run(g.at() + 512);
    expect(!g.eng.previewQueue().queued && !g.eng.previewing(), "stopping the song clears the queue with the sound");
  }
  {
    Rig g(silentSong(120, 16), rate, 256);
    start(g);
    g.eng.preview(beatLoop(120, 8, rate), synced(120));
    g.run(g.beat(9));
    expect(!g.eng.previewQueue().queued && heardBeat(g.L, g.beat(8.2), rate, 8) == 0, "another sound does not take over the queue");
  }
  {
    Rig g(silentSong(120, 16), rate, 256);
    g.eng.play();
    g.run(g.beat(1));
    g.eng.preview(beatLoop(120, 8, rate), synced(120));
    g.run(g.beat(2));
    g.eng.jumpPreview(5 * 24000);
    g.run(g.beat(2) + 512);
    const AudioEngine::PreviewQueue q = g.eng.previewQueue();
    expect(g.eng.previewPending() && q.queued && std::fabs(q.pos - 5 * 24000) < 1 && std::fabs(q.at / g.song.ppq - 4) < 1e-6, "a sound still waiting to start takes the new place and keeps its time");
    g.run(g.beat(6));
    expect(heardBeat(g.L, g.beat(3.2), rate, 8) == -1 && heardBeat(g.L, g.beat(4.2), rate, 8) == 5 && heardBeat(g.L, g.beat(5.2), rate, 8) == 6, "and starts there, on the line");
  }
  {
    Rig g(silentSong(120, 16), rate, 256);
    g.eng.play();
    g.run(g.beat(1.4));
    AudioEngine::PreviewOptions o = synced(120);
    o.startNorm = 2.1 / 8;
    g.eng.preview(beatLoop(120, 8, rate), o);
    g.run(g.beat(6));
    expect(heardBeat(g.L, g.beat(2.2), rate, 8) == -1 && heardBeat(g.L, g.beat(4.2), rate, 8) == 2, "a click while nothing plays starts it at that beat, on the line");
  }
}

void testAwkwardSongs() {
  const double rate = 48000;
  {  // The song loops the stretch from beat 5 to 7: no bar line in it.
    for (const bool waiting : {false, true}) {
      Rig g(silentSong(120, 16), rate, 256);
      g.eng.setLooping(true);
      g.eng.setLoopRange(5.0 * g.song.ppq, 7.0 * g.song.ppq);
      g.eng.setPosition(5.0 * g.song.ppq);
      g.eng.play();
      if (!waiting) g.eng.preview(beatLoop(120, 8, rate), synced(120, Quant::Eighth));
      g.run(g.beat(0.7));
      if (waiting) {
        AudioEngine::PreviewOptions o = synced(120);
        o.startNorm = 2.0 / 8;
        g.eng.preview(beatLoop(120, 8, rate), o);
      } else {
        g.eng.setPreviewQuant(Quant::Bar);
        g.eng.jumpPreview(2 * 24000);
      }
      g.run(g.beat(4));
      expect(heardBeat(g.L, g.beat(2.2), rate, 8) == 2 && heardBeat(g.L, g.beat(3.2), rate, 8) == 3,
             waiting ? "a song loop without a bar line: a waiting sound starts at the loop's return" : "a song loop without a bar line: the jump comes at the loop's return");
    }
  }
  {  // 3/4 then 4/4 from bar 3: lines at 0, 3, 6, 10.
    Song s = silentSong(120, 16, 3, 4);
    Marker m;
    m.pos = 6 * s.ppq;
    m.timeSigNum = 4, m.timeSigDen = 4;
    s.markers.push_back(m);
    Rig g(s, rate, 256);
    g.eng.play();
    g.eng.preview(beatLoop(120, 8, rate), synced(120));
    g.run(g.beat(4));
    g.eng.jumpPreview(1 * 24000);
    g.run(g.beat(7));
    expect(heardBeat(g.L, g.beat(5.2), rate, 8) == 5 && heardBeat(g.L, g.beat(6.2), rate, 8) == 1, "a new time signature is a line, and a bar has three beats before it");
    g.eng.jumpPreview(6 * 24000);
    g.run(g.beat(11));
    expect(heardBeat(g.L, g.beat(9.2), rate, 8) == 4 && heardBeat(g.L, g.beat(10.2), rate, 8) == 6, "and four after it");
  }
  {  // The song position moved while a jump is queued.
    Rig g(silentSong(120, 16), rate, 256);
    g.eng.play();
    g.eng.preview(beatLoop(120, 8, rate), synced(120));
    g.run(g.beat(5));
    g.eng.jumpPreview(2 * 24000);
    g.run(g.beat(6));
    g.eng.setPosition(21.0 * g.song.ppq);
    g.run(g.beat(10));
    expect(heardBeat(g.L, g.beat(9.2), rate, 8) == 2, "the song position moved: the queued jump takes the next line from there");
  }
}

void testCountIn() {
  const double rate = 48000;
  Rig g(silentSong(120, 16), rate, 256);
  g.eng.preview(beatLoop(120, 8, rate), synced(120));
  g.run(g.beat(1));  // it sounds before the song is started: beat 0
  g.eng.playWithCountIn(4.0 * g.song.ppq);
  g.run(g.beat(2));
  g.eng.jumpPreview(6 * 24000);
  g.run(g.beat(4));
  expect(g.eng.countingIn() && g.eng.previewQueue().queued && heardBeat(g.L, g.beat(1.2), rate, 8) == 1 && heardBeat(g.L, g.beat(3.2), rate, 8) == 3,
         "a count-in: the sound plays on through it, a click waits");
  g.run(g.beat(8));
  expect(heardBeat(g.L, g.beat(5.2), rate, 8) == 6 && heardBeat(g.L, g.beat(6.2), rate, 8) == 7, "and jumps on the song's first beat");
}

void testAtOnce() {
  const double rate = 48000;
  for (const bool songPlays : {false, true}) {
    Rig g(silentSong(120, 16), rate, 256);
    if (songPlays) g.eng.play();
    AudioEngine::PreviewOptions o = synced(120);
    if (songPlays) o.synced = false;
    g.eng.preview(beatLoop(120, 8, rate), o);
    g.run(256 * 40);
    g.eng.jumpPreview(5.25 * 24000);
    g.run(g.at() + 24000);
    expect(!g.eng.previewQueue().queued && heardBeat(g.L, 256 * 40 + 512, rate, 8) == 5,
           songPlays ? "Sync off beside a playing song: at once" : "song stopped, Sync on: at once");
    const float p = g.eng.previewPosition() * 8;
    expect(std::fabs(p - 6.25f) < 0.05f, "and from exactly the clicked place");
  }
}

void testNoClick() {
  const double rate = 48000;
  const float own = static_cast<float>(0.8 * 0.5 * 2 * std::sin(kPi * 100 / rate));  // the sine's own steepest step
  auto s = sine(100, 8.0, rate);
  char name[160];
  {
    Rig g(silentSong(120, 16), rate, 256);
    g.eng.preview(s);
    g.run(256 * 20);
    const size_t a = g.at();
    g.eng.jumpPreview(2.0025 * rate);  // a quarter of a wave away
    g.run(a + 4096);
    float m = maxStep(g.L, a - 256, a + 4096);
    std::snprintf(name, sizeof name, "a jump at once: no step beyond the crossfade's (%.4f, the sine's own %.4f)", static_cast<double>(m), static_cast<double>(own));
    expect(m < 3 * own, name);
    const size_t b = g.at();
    g.eng.preview(sine(100, 8.0, rate));
    g.run(b + 4096);
    m = maxStep(g.L, b - 256, b + 4096);
    std::snprintf(name, sizeof name, "another sound in its place: the last one fades out (%.4f)", static_cast<double>(m));
    expect(m < 3 * own, name);
    g.run(b + 4096 + 96);
    const size_t c = g.at();
    g.eng.preview(nullptr);
    g.run(c + 4096);
    m = maxStep(g.L, c - 256, c + 4096);
    std::snprintf(name, sizeof name, "Stop: it fades out (%.4f)", static_cast<double>(m));
    expect(m < 3 * own && std::fabs(g.L.back()) < 1e-9f, name);
  }
  {
    Rig g(silentSong(120, 16), rate, 256);
    g.eng.play();
    g.eng.preview(s, synced(120));
    g.run(g.beat(5));
    g.eng.jumpPreview(3.0 * 24000 + 120, true);
    g.run(g.beat(9));
    const float m = maxStep(g.L, g.beat(7.5), g.beat(8.5));
    std::snprintf(name, sizeof name, "a queued jump: no step beyond the crossfade's (%.4f, the sine's own %.4f)", static_cast<double>(m), static_cast<double>(own));
    expect(m < 3 * own, name);
  }
  // Every way to stop a sound lets it fade: no step, and silence 5 ms later.
  struct How {
    const char* name;
    bool playing;
    void (*stop)(AudioEngine&);
  };
  for (const How h : {How{"the Stop key", false, [](AudioEngine& e) { e.stopPressed(); }}, How{"the Stop key, the song playing", true, [](AudioEngine& e) { e.stopPressed(); }},
                      How{"stopping the song", true, [](AudioEngine& e) { e.stop(); }}, How{"pausing the song", true, [](AudioEngine& e) { e.pause(); }}}) {
    Rig g(silentSong(120, 16), rate, 256);
    if (h.playing) g.eng.play(), g.eng.preview(s, synced(120));
    else g.eng.preview(s);
    g.run(256 * 20 + 96);
    const size_t c = g.at();
    h.stop(g.eng);
    g.run(c + 4096);
    const float m = maxStep(g.L, c - 256, c + 4096);
    float left = 0;
    for (size_t i = c + static_cast<size_t>(rate * 0.005); i < g.L.size(); ++i) left = std::max(left, std::fabs(g.L[i]));
    std::snprintf(name, sizeof name, "%s: the preview fades out (%.4f), silent 5 ms later (%g)", h.name, static_cast<double>(m), static_cast<double>(left));
    expect(m < 3 * own && left < 1e-7f && !g.eng.previewing(), name);
  }
}

// The length a loop repeats after, and the sound at that seam.
void testLoopLength() {
  const double rate = 48000, beat = 24000;
  const double n16 = 16 * beat, tail = 18.4 * beat;
  expect(previewBeats(tail, rate, 120, 120).loopBeats == 18, "16 beats and 2.4 of reverb, nothing stated: 18, the nearest whole beats");
  expect(previewBeats(tail, rate, 120, 120, 16).loopBeats == 16, "the same with 16 beats stated in the file: 16");
  expect(previewBeats(n16 * 0.99, rate, 120, 120).loopBeats == 16 && previewBeats(n16 * 0.99, rate, 120, 120, 16).loopBeats == 16, "a file 1 % short: 16 either way");
  expect(previewBeats(tail, rate, 174, 87, 16).loopBeats == 8, "16 beats at 174 heard at 87 are 8 of them");
  // Heard: which beat sounds when it repeats.
  for (const bool stated : {false, true}) {
    Rig g(silentSong(120, 40), rate, 256);
    g.eng.play();
    AudioEngine::PreviewOptions o = synced(120);
    if (stated) o.loopBeats = 4;
    g.eng.preview(beatLoop(120, 4, rate, 1.2), o);  // four beats and 2.4 of tail
    g.run(g.beat(14));
    const int again = stated ? 4 : 6;
    expect(heardBeat(g.L, g.beat(again + 0.2), rate, 4) == 0 && heardBeat(g.L, g.beat(2 * again + 1.2), rate, 4) == 1, stated ? "it repeats after the four beats the file states" : "without them after six, the nearest whole beats");
  }
  // No click at the seam: a sine that is cut in the middle of a wave, or ends in the middle of one; and one that would go on without a
  // seam (whole waves, from a peak), but for its missing frame.
  const float own = static_cast<float>(0.8 * 0.5 * 2 * std::sin(kPi * 100.7 / rate));
  struct Seam {
    const char* name;
    double seconds, beats, quietFrom, quietTo;  // (in beats of the repeat, 0: never quiet)
  };
  for (const Seam& c : {Seam{"cut shorter than the file", 2.37, 4, 0, 0}, Seam{"a file 1 % short of its beats", 1.98, 0, 3.97, 3.99}, Seam{"a file one frame short", 2.0 - 1 / 48000.0, 0, 0, 0},
                        Seam{"much shorter than the beats stated", 1.63, 4, 3.3, 3.95}}) {
    Rig g(silentSong(120, 40), rate, 256);
    g.eng.play();
    AudioEngine::PreviewOptions o = synced(120);
    o.loopBeats = c.beats;
    const bool whole = c.seconds > 1.99 && c.seconds < 2;
    g.eng.preview(sine(whole ? 101 : 100.7, c.seconds, rate, whole ? kPi / 2 : 0), o);
    g.run(g.beat(17));
    const float m = maxStep(g.L, g.beat(1), g.beat(16.5));
    float quiet = 0, loud = 0;
    for (size_t i = g.beat(4 + c.quietFrom); i < g.beat(4 + c.quietTo); ++i) quiet = std::max(quiet, std::fabs(g.L[i]));
    for (size_t i = g.beat(5); i < g.beat(6); ++i) loud = std::max(loud, std::fabs(g.L[i]));
    char name[200];
    std::snprintf(name, sizeof name, "%s: no click where it repeats (%.4f, the sine's own %.4f), its gap silent (%.5f)", c.name, static_cast<double>(m), static_cast<double>(own), static_cast<double>(quiet));
    expect(m < 3 * own && quiet < 0.01f && loud > 0.35f, name);
  }
}

// The same file out of time, and as a clip in the song: every frame as it is in the file, past its whole beats too.
void testOutOfTimeToTheBit() {
  const double rate = 48000;
  SamplePtr s = sine(101, 2.37, rate);
  {
    Rig g(silentSong(120, 16), rate, 256);
    AudioEngine::PreviewOptions o;
    o.loopBeats = 4, o.sampleBpm = 120;
    g.eng.preview(s, o);
    g.run(s->frames() + 512);
    size_t off = 0;
    for (size_t i = 0; i + 1 < s->frames(); ++i) off += g.L[i] != 0.8f * s->left[i];
    expect(off == 0 && g.L[s->frames() + 100] == 0.f && !g.eng.previewing(), "out of time: every frame of the file, once, then silence");
  }
  {
    const std::string path = "k627_clip.wav";
    AudioBuffer buf(2, s->frames());
    std::copy(s->left.begin(), s->left.end(), buf.data.begin());
    std::copy(s->right.begin(), s->right.end(), buf.data.begin() + static_cast<std::ptrdiff_t>(s->frames()));
    expect(writeWavFile(path, buf, static_cast<int>(rate), 32), "(the clip's file is written)");
    Song song = silentSong(120, 16);
    Channel ch;
    ch.id = song.allocateId();
    ch.name = "loop";
    ch.plugin = defaultPluginState("gl.sampler");
    ch.plugin.data = path;
    ch.mixerTrack = song.masterId();
    ch.audioClip = true;
    song.channels.push_back(ch);
    Clip clip;
    clip.id = song.allocateId(), clip.kind = ClipKind::Audio, clip.source = ch.id, clip.track = 1, clip.length = 2 * song.barTicks();
    song.playlist.push_back(clip);
    Rig g(song, rate, 256);
    g.eng.play();
    g.run(s->frames() + 512);
    // (its level is the clip's and the mixer's: one factor for every frame)
    size_t at = 0;
    for (size_t i = 0; i < 2000; ++i)
      if (std::fabs(s->left[i]) > std::fabs(s->left[at])) at = i;
    const double k = static_cast<double>(g.L[at]) / static_cast<double>(s->left[at]);
    double worst = 0;
    for (size_t i = 1000; i + 1000 < s->frames(); ++i) worst = std::max(worst, std::fabs(static_cast<double>(g.L[i]) - k * static_cast<double>(s->left[i])));
    expect(k > 0.1 && worst < 1e-6, "as a clip in the song: every frame of the file, past its whole beats too");
    std::remove(path.c_str());
  }
}

// K-612: the preview's volume counts for what sounds and what fades out; a move of it is no step.
void testVolume() {
  const double rate = 48000;
  const float own = static_cast<float>(0.8 * 0.5 * 2 * std::sin(kPi * 100 / rate));
  Rig g(silentSong(120, 16), rate, 256);
  g.eng.preview(sine(100, 8.0, rate));
  auto level = [&] {
    const size_t a = g.at();
    g.run(a + 4800);
    float m = 0;
    for (size_t i = a; i < g.at(); ++i) m = std::max(m, std::fabs(g.L[i]));
    return m;
  };
  g.run(4096);
  const float full = level();
  const size_t a = g.at();
  g.eng.setPreviewVolume(0.25);
  g.run(a + 256);
  const float quarter = level(), step = maxStep(g.L, a - 256, g.at());
  g.eng.jumpPreview(3.0025 * rate);
  const float jumped = level();
  g.eng.setPreviewVolume(0);
  g.run(g.at() + 256);
  const float none = level();
  g.eng.setPreviewVolume(1);
  g.run(g.at() + 256);
  char name[200];
  std::snprintf(name, sizeof name, "volume: full %.3f, a quarter %.3f, also over a jump %.3f, none %.3f", static_cast<double>(full), static_cast<double>(quarter), static_cast<double>(jumped), static_cast<double>(none));
  expect(std::fabs(full - 0.4f) < 1e-3f && std::fabs(quarter - 0.1f) < 1e-3f && jumped < 0.13f && none == 0.f && level() == full, name);
  expect(step < 3 * own, "and no step when it is moved");
}

// Jumps while the last crossfade still runs: what is left of it goes on beside the new one.
void testCloseTogether() {
  const double rate = 48000;
  const float own = static_cast<float>(0.8 * 0.5 * 2 * std::sin(kPi * 100 / rate));
  for (const int gap : {16, 64, 128}) {  // frames between them: 0.3, 1.3 and 2.7 ms
    for (const bool stop : {false, true}) {
      Rig g(silentSong(120, 16), rate, gap);
      g.eng.preview(sine(100, 8.0, rate));
      g.run(48000);
      const size_t a = g.at();
      for (int k = 0; k < 4; ++k) {
        g.eng.jumpPreview((2.0025 + 0.5 * k + 0.0025 * k) * rate);
        g.run(g.at() + static_cast<size_t>(gap));
      }
      if (stop) g.eng.preview(nullptr);
      g.run(g.at() + 4096);
      const float m = maxStep(g.L, a - 256, g.at());
      float peak = 0;
      for (size_t i = a; i < g.at(); ++i) peak = std::max(peak, std::fabs(g.L[i]));
      char name[200];
      std::snprintf(name, sizeof name, "four jumps %.1f ms apart%s: no click (%.4f, the sine's own %.4f), never louder than twice (%.2f)", 1000.0 * gap / rate, stop ? " and a stop" : "", static_cast<double>(m),
                    static_cast<double>(own), static_cast<double>(peak));
      expect(m < 3 * own && peak <= 0.8f && (stop ? std::fabs(g.L.back()) < 1e-9f : g.eng.previewing()), name);
    }
  }
}

// The place a jump goes to is got ready over the blocks before it: the block of the jump does no more of the stretch engine's
// work than any other, and none does a quarter of a start's (all of it in one block is several times a small buffer's time: a
// dropout on the beat).
void testReadyBefore() {
  const double rate = 48000;
  Rig g(silentSong(120, 16), rate, 64);
  g.eng.play();
  g.eng.preview(beatLoop(120, 8, rate), synced(120, Quant::Quarter));
  g.run(g.beat(1.4));
  int64_t most = 0, atJump = 0;
  for (int jumps = 0; jumps < 8;) {
    if (!g.eng.previewQueue().queued) g.eng.jumpPreview((jumps * 3 % 8) * 24000.0), g.run(g.at() + 64);
    const int64_t s0 = stretch::spectralStepsRun();
    g.run(g.at() + 64);
    const int64_t d = stretch::spectralStepsRun() - s0;
    if (g.eng.previewQueue().queued) most = std::max(most, d);
    else atJump = std::max(atJump, d), ++jumps;
  }
  stretch::Voice cold;
  cold.prepare(2, rate, 4.0, 4.0, true, stretch::Engine::Stretch, 0, 0, true);
  const int64_t s0 = stretch::spectralStepsRun();
  cold.start(nullptr, nullptr, 1.0, 1.0, cold.prerollFor(1.0));
  const int64_t whole = stretch::spectralStepsRun() - s0;
  char name[200];
  std::snprintf(name, sizeof name, "a jump's own block does no more stretch steps than another (%lld, others up to %lld; a whole start %lld)", static_cast<long long>(atJump), static_cast<long long>(most),
                static_cast<long long>(whole));
  expect(atJump <= most && most * 4 <= whole, name);
}

}  // namespace

int main() {
  testOnTheLine();
  testLaunchGrid();
  testSnap();
  testStaysInTime();
  testChangeOfMind();
  testAwkwardSongs();
  testCountIn();
  testAtOnce();
  testNoClick();
  testLoopLength();
  testOutOfTimeToTheBit();
  testCloseTogether();
  testVolume();
  testReadyBefore();
  expect(gAllocs == 0, "no allocation on the audio thread in any of it");
  return finish();
}
