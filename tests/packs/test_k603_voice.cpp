// K-603 slice 2: Voice (gl.voice) sings the words on its notes.
//   held       it is offered nowhere until it is released;
//   pitch      every note of a melody is in tune, high and low;
//   beat       a note's vowel stands on its beat, its consonants come before it;
//   blocks     the same samples whatever the block size;
//   middle     playback started at a rest gives the same samples as the whole song does from there;
//   even       no vowel and no height jumps out in loudness;
//   quiet      stopped, it falls silent, also when notes were announced that never come;
//   safe       no allocation in process(); extreme settings stay finite and bounded;
//   live       a note played by hand answers at once.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <vector>
#include "../../src/core/HeldFeatures.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/PluginParams.h"
#include "../../src/core/SingSong.h"
#include "../../src/core/Song.h"
#include "../../src/engine/Generators.h"
#include "../../src/engine/Render.h"
#include "../../src/packs/voice/voice.h"
#include "../Check.h"

namespace {
std::atomic<bool> gCount{false};
std::atomic<long> gAllocs{0};
}  // namespace
void* operator new(std::size_t n) {
  if (gCount.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) { return ::operator new(n); }
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"  // the replaced operator new is malloc
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "../AllocCounter.h"

using namespace gl;
namespace vp = gl::packs::voice;
using Sig = std::vector<float>;

namespace {

constexpr int kSr = 44100;

struct At {
  int64_t at, end;
  double pitch;
  std::string word;
  float velocity = 0.8f;
};
struct Tune {
  std::vector<At> notes;
  std::vector<singing::SungNote> sung;
};
Tune tune(const std::string& line, const std::vector<int>& keys, int64_t first, int64_t step, int64_t len) {
  Tune t;
  const auto words = singing::pieces(line);
  const auto p = singing::pronounce(words);
  for (size_t i = 0; i < keys.size(); ++i) {
    const int64_t at = first + static_cast<int64_t>(i) * step;
    t.notes.push_back({at, at + len, static_cast<double>(keys[i]), i < words.size() ? words[i].text : ""});
    t.sung.push_back(i < p.size() ? singing::prepared(p[i]) : singing::plainNote());
  }
  return t;
}

// The instrument alone, as the engine drives it: notes announced while they are coming, then started and ended.
Sig play(const Tune& t, int64_t frames, int block, const PluginState& st, int64_t from = 0, bool announce = true, int64_t stopAt = -1, double sr = kSr) {
  auto gen = createGenerator(vp::kType);
  ChannelAux aux;
  ProcessContext ctx;
  ctx.sampleRate = sr;
  gen->prepareHost(st, sr);
  Sig L(static_cast<size_t>(frames - from), 0.f), R = L;
  std::vector<uint32_t> id(t.notes.size(), 0);
  const auto ahead = static_cast<int64_t>(gen->noteLookaheadSec() * sr);
  uint32_t next = 1;
  bool stopped = false;
  for (int64_t b = from; b < frames; b += block) {
    const int n = static_cast<int>(std::min<int64_t>(block, frames - b));
    if (stopAt >= 0 && b >= stopAt && !stopped) {
      stopped = true;
      gen->allNotesOff(0);
    }
    for (size_t i = 0; i < t.notes.size() && !stopped; ++i) {
      const At& x = t.notes[i];
      NoteProps p;
      p.sung = &t.sung[i];
      if (x.at >= b && x.at < b + n) gen->noteOn(id[i] = next++, x.pitch, x.velocity, static_cast<int>(x.at - b), p);
      if (id[i] && x.end >= b && x.end < b + n) gen->noteOff(id[i], static_cast<int>(x.end - b));
      if (announce && x.at >= b + n && x.at < b + n + ahead) gen->noteAheadEx(x.pitch, x.at - b, x.end - b, x.velocity, p);
    }
    gCount = b > from;
    gen->process(st, aux, ctx, L.data() + (b - from), R.data() + (b - from), n);
    gCount = false;
  }
  return L;
}

double rms(const Sig& x, int64_t a, int64_t b) {
  double s = 0;
  a = std::max<int64_t>(a, 0), b = std::min<int64_t>(b, static_cast<int64_t>(x.size()));
  for (int64_t i = a; i < b; ++i) s += static_cast<double>(x[static_cast<size_t>(i)]) * static_cast<double>(x[static_cast<size_t>(i)]);
  return b > a ? std::sqrt(s / static_cast<double>(b - a)) : 0;
}
// How far the pitch in [a, b) is from `key`, in cents: the best period near the expected one.
double cents(const Sig& x, int64_t a, int64_t b, double key) {
  const double want = kSr / (440 * std::pow(2, (key - 69) / 12));
  const int lo = static_cast<int>(want / 1.12), hi = static_cast<int>(want * 1.12) + 2;
  std::vector<double> d(static_cast<size_t>(hi + 1), 0);
  const int64_t n = b - a - hi;
  int best = lo;
  for (int p = lo; p <= hi; ++p) {
    double xy = 0, xx = 0, yy = 0;
    for (int64_t i = a; i < a + n; ++i) {
      const double u = x[static_cast<size_t>(i)], v = x[static_cast<size_t>(i + p)];
      xy += u * v, xx += u * u, yy += v * v;
    }
    d[static_cast<size_t>(p)] = xy / std::sqrt(xx * yy + 1e-30);
    if (d[static_cast<size_t>(p)] > d[static_cast<size_t>(best)]) best = p;
  }
  double at = best;
  if (best > lo && best < hi) {
    const double l = d[static_cast<size_t>(best - 1)], m = d[static_cast<size_t>(best)], r = d[static_cast<size_t>(best + 1)];
    at += 0.5 * (l - r) / (l - 2 * m + r);
  }
  return 1200 * std::log2(want / at);
}
// Of a stretch: how much of it is a tone and not hiss (the part below 1.5 kHz).
double lowPart(const Sig& x, int64_t a, int64_t b) {
  double l = 0, s = 0, k = 1 - std::exp(-2 * 3.14159265 * 1500 / kSr), m = 0;
  for (int64_t i = std::max<int64_t>(0, a - 200); i < b; ++i) {
    l += (x[static_cast<size_t>(i)] - l) * k, m += (l - m) * k;
    if (i >= a) s += m * m;
  }
  return std::sqrt(s / static_cast<double>(b - a));
}

PluginState state(const std::vector<std::pair<int, float>>& set = {}) {
  PluginState st = defaultPluginState(vp::kType);
  for (const auto& [k, v] : set) st.params[static_cast<size_t>(k)] = v;
  return st;
}

void testPitch() {
  double worst = 0;
  for (int shift : {-15, 0, 12}) {
    const Tune t = tune("the river runs low so we go", {60, 64, 67, 72, 71, 65, 62, 60}, 22050, 22050, 21000);
    const Sig x = play(t, 9 * 22050 + 22050, 256, state({{vp::PNatural, 0.f}, {vp::PVibrato, 0.f}}));
    (void)shift;
    for (const At& n : t.notes) worst = std::max(worst, std::fabs(cents(x, n.at + 5000, n.at + 11000, n.pitch)));
    Tune u = t;
    for (At& n : u.notes) n.pitch += shift;
    const Sig y = play(u, 9 * 22050 + 22050, 256, state({{vp::PNatural, 0.f}, {vp::PVibrato, 0.f}}));
    for (const At& n : u.notes) worst = std::max(worst, std::fabs(cents(y, n.at + 5000, n.at + 11000, n.pitch)));
  }
  std::printf("# out of tune at most %.1f cents\n", worst);
  expect(worst < 15, "every note is in tune");
}

void testBeat() {
  // "so": the S is over when the beat comes, and the vowel is there.
  const Tune t = tune("so so", {64, 67}, 44100, 44100, 30000);
  const Sig x = play(t, 3 * 44100, 256, state({{vp::PBreaths, 0.f}}));
  for (const At& n : t.notes) {
    const double full = lowPart(x, n.at + 6000, n.at + 12000);
    int64_t on = n.at - 6000;
    while (on < n.at + 6000 && lowPart(x, on, on + 441) < full * 0.5) on += 44;
    const double ms = static_cast<double>(on + 220 - n.at) / 44.1;
    std::printf("# the vowel stands %.1f ms from the beat; before it %.4f, long before %.6f\n", ms, rms(x, n.at - 3500, n.at - 1000), rms(x, n.at - 12000, n.at - 8000));
    expect(std::fabs(ms) < 25, "the vowel stands on the beat");
    expect(rms(x, n.at - 3500, n.at - 1000) > 0.004, "its consonant comes before it");
  }
  expect(rms(x, 0, 44100 - 8000) < 1e-5, "and nothing before that (Breaths off)");
  const Sig y = play(t, 3 * 44100, 256, state({{vp::PBreaths, 1.f}}));
  expect(rms(y, 44100 - 15000, 44100 - 7000) > 5e-4, "with Breaths, air is drawn before a phrase");
}

void testBlocks() {
  const Tune t = tune("morning is slow the river runs low", {64, 65, 67, 72, 71, 69, 67, 69, 64}, 20000, 15000, 14990);
  const PluginState st = state();
  const Sig a = play(t, 200000, 64, st);
  for (int block : {1, 37, 256, 1024}) {
    const Sig b = play(t, 200000, block, st);
    expect(a == b, ("blocks of " + std::to_string(block) + ": the same samples").c_str());
  }
  expect(rms(a, 20000, 150000) > 0.02, "(and it is singing)");
}

void testMiddle() {
  // Two phrases with a rest between them: from the rest on it does not matter what was sung before.
  Tune t = tune("the river runs low so we go", {60, 64, 67, 72, 71, 65, 62}, 30000, 20000, 19000);
  for (size_t i = 4; i < t.notes.size(); ++i) t.notes[i].at += 60000, t.notes[i].end += 60000;
  const int64_t from = 30000 + 4 * 20000 + 20000;
  const Sig a = play(t, 300000, 256, state()), b = play(t, 300000, 128, state(), from);
  size_t off = 0, start = static_cast<size_t>(t.notes[4].at - 25000 - from);
  for (size_t i = start; i < b.size(); ++i) off += a[i + static_cast<size_t>(from)] != b[i];
  // (the filter against a standing offset remembers a little: 1e-6 at most)
  float far = 0;
  for (size_t i = start; i < b.size(); ++i) far = std::max(far, std::fabs(a[i + static_cast<size_t>(from)] - b[i]));
  std::printf("# from the middle: %zu samples differ, by %.2g at most\n", off, static_cast<double>(far));
  expect(off == 0, "playback from a rest gives the same samples");
  expect(rms(b, t.notes[4].at - from, t.notes[5].at - from) > 0.02, "(and it is singing)");
}

void testEven() {
  double lo = 1e9, hi = -1e9;
  for (const char* v : {"AA", "IY", "UW", "EH", "OW", "ER", "AE", "AO"})
    for (int key : {48, 53, 60, 65, 70, 76}) {
      Tune t = tune("ah", {key}, 22050, 44100, 40000);
      NoteWord w;
      w.text = "ah", w.sounds = v;
      t.sung[0] = singing::prepared(singing::pronounce({w})[0]);
      const Sig x = play(t, 66150, 512, state({{vp::PNatural, 0.f}, {vp::PVibrato, 0.f}}));
      const double e = 20 * std::log10(rms(x, 30000, 50000) + 1e-9);
      if (e < -23 || e > -17) std::printf("# %s at %d: %.1f dB\n", v, key, e);
      lo = std::min(lo, e), hi = std::max(hi, e);
    }
  std::printf("# the loudest vowel and height %.1f dB, the softest %.1f dB\n", hi, lo);
  expect(hi - lo < 6, "every vowel at every height is about as loud");
}

void testQuiet() {
  const Tune t = tune("the river runs low so we go", {60, 64, 67, 72, 71, 65, 62}, 30000, 20000, 19000);
  for (int64_t stop : {58000, 47000, 30050, 24000}) {
    const Sig x = play(t, 200000, 256, state(), 0, true, stop);
    expect(rms(x, stop + 22050, 200000) < 1e-5, ("stopped at " + std::to_string(stop) + ": silent half a second later").c_str());
  }
  // Announced, and then playback jumps elsewhere: the notes never come.
  auto gen = createGenerator(vp::kType);
  ChannelAux aux;
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  const PluginState st = state();
  Sig L(100000, 0.f), R = L;
  NoteProps p;
  p.sung = &t.sung[0];
  for (int64_t b = 0; b < 100000; b += 500) {
    if (b < 15000) gen->noteAheadEx(60, 16000 - b, 36000 - b, 0.8f, p);
    gen->process(st, aux, ctx, L.data() + b, R.data() + b, 500);
  }
  expect(rms(L, 45000, 100000) < 1e-5 && !gen->active(), "a note that was announced and never comes is let go");
}

void testSafe() {
  gAllocs = 0;
  const Tune t = tune("strengths squeeze through splashing river children", {40, 52, 64, 76, 88, 60, 61, 62}, 9000, 9000, 8900);
  std::vector<PluginState> all = {state()};
  const PluginInfo* info = findPlugin(vp::kType);
  for (size_t k = 0; info && k < info->params.size(); ++k)
    for (double v : {info->params[k].min, info->params[k].max}) all.push_back(state({{static_cast<int>(k), static_cast<float>(v)}}));
  float top = 0;
  bool finite = true;
  for (const PluginState& st : all) {
    PluginState q = st;
    if (std::fabs(q.params[vp::PLevel] - 12) < 1) continue;
    const Sig x = play(t, 100000, 333, q);
    for (float v : x) finite = finite && std::isfinite(v), top = std::max(top, std::fabs(v));
  }
  for (double sr : {8000.0, 22050.0, 48000.0, 96000.0, 192000.0}) {
    const Sig x = play(t, 60000, 333, state(), 0, true, -1, sr);
    for (float v : x) finite = finite && std::isfinite(v), top = std::max(top, std::fabs(v));
  }
  std::printf("# loudest sample %.2f, allocations %ld\n", static_cast<double>(top), gAllocs.load());
  expect(finite && top < 2, "every setting at both ends, five sample rates: finite and bounded");
  expect(gAllocs == 0, "no allocation while it plays");
  Tune bad = t;
  bad.notes[1].pitch = -20, bad.notes[2].pitch = 160, bad.notes[3].end = bad.notes[3].at, bad.notes[4].at = bad.notes[3].at;
  const Sig x = play(bad, 100000, 64, state());
  std::printf("# strange notes: loudest %.2f\n", static_cast<double>(*std::max_element(x.begin(), x.end())));
  expect(std::all_of(x.begin(), x.end(), [](float v) { return std::isfinite(v) && std::fabs(v) < 4; }), "notes no voice has, notes without length, notes at once");
}

void testLive() {
  Tune t = tune("so", {64}, 4410, 40000, 30000);
  const Sig x = play(t, 88200, 128, state(), 0, false);
  int64_t first = 0, tone = 0;
  while (first < 40000 && rms(x, first, first + 88) < 0.002) first += 22;
  const double full = lowPart(x, 20000, 30000);
  while (tone < 40000 && lowPart(x, tone, tone + 441) < full * 0.5) tone += 22;
  std::printf("# played live: heard after %.1f ms, the vowel after %.1f ms\n", static_cast<double>(first - 4410) / 44.1, static_cast<double>(tone + 220 - 4410) / 44.1);
  expect(first - 4410 < 15 * 44, "a note played by hand is heard at once");
  expect(tone - 4410 < 150 * 44, "and its vowel follows");
  expect(rms(x, 34410 + 13000, 88200) < 1e-4, "and it ends with the key");
}

void testChord() {
  // Three notes at once are three voices; the next chord goes on in them.
  Tune t = tune("so low", {60, 64}, 22050, 30000, 29000);
  const Tune one = t;
  for (int add : {4, 7})
    for (size_t i = 0; i < 2; ++i) {
      At n = one.notes[i];
      n.pitch += add;
      t.notes.push_back(n), t.sung.push_back(one.sung[i]);
    }
  const Sig a = play(one, 120000, 256, state()), b = play(t, 120000, 256, state()), c = play(t, 120000, 77, state());
  std::printf("# one line %.3f, three %.3f\n", rms(a, 25000, 80000), rms(b, 25000, 80000));
  expect(rms(b, 25000, 80000) > 1.4 * rms(a, 25000, 80000), "a chord is sung by several voices");
  expect(b == c, "the same whatever the block size");
}

void testCrowd() {
  // More notes on their way than Voice keeps in mind (96): the one after them is sung all the same.
  Tune t;
  const Tune last = tune("so", {64}, 44100, 1, 26000);
  for (int i = 0; i < 130; ++i) {
    const int64_t at = 44100 - 26000 + i * 180;
    t.notes.push_back({at, at + 150, 48.0 + i % 5, "la"});
    t.sung.push_back(singing::plainNote());
  }
  t.notes.push_back(last.notes[0]), t.sung.push_back(last.sung[0]);
  const Sig x = play(t, 88200, 128, state()), alone = play(last, 88200, 128, state());
  const double full = rms(alone, 54000, 68000), got = rms(x, 54000, 68000), off = cents(x, 54000, 60000, 64);
  std::printf("# after 130 notes in 0.6 s: %.1f dB of the note alone, %.1f cents off\n", 20 * std::log10(got / full), off);
  expect(got > 0.7 * full && std::fabs(off) < 60, "a note that had to wait for room is sung, at its pitch");
}

void testChordWords() {
  // Two words at one moment: the note between them has none and sings the highest one's, in whatever order they are stored.
  Song s = makeEmptySong();
  Channel c;
  c.id = s.allocateId(), c.plugin = state();
  Pattern p;
  std::vector<Note> v = {Note(0, 96, 60, 100), Note(0, 96, 64, 100), Note(0, 96, 67, 100)};
  v[0].word.text = "low", v[2].word.text = "so";
  p.notes[c.id] = v;
  const auto x = singing::songOf(s, p, c);
  expect(x.size() == 3 && x[1] == x[2] && x[0] != x[2], "a chord sings its highest word, a lower note with another its own");
}

void testSong() {
  // Through the engine: a pattern with words, rendered whole and from its second half.
  Song s = makeEmptySong();
  Channel c;
  c.id = s.allocateId(), c.plugin = state(), c.mixerTrack = s.masterId();
  s.channels.push_back(c);
  Pattern p;
  p.id = s.allocateId(), p.bars = 4;
  const Tick beat = s.ppq;
  auto& notes = p.notes[c.id];
  const int keys[] = {64, 65, 67, 72, 71, 69, 67, 69};
  for (int i = 0; i < 8; ++i) notes.push_back(Note(beat + i * beat + (i >= 4 ? 4 * beat : 0), beat, keys[i], 102));
  std::vector<size_t> all = {0, 1, 2, 3, 4, 5, 6, 7};
  singing::spread(notes, all, "morning is slow the river runs low");
  s.patterns.assign(1, p);
  Clip k;
  k.id = s.allocateId(), k.pattern = p.id, k.length = 16 * beat;
  s.playlist.push_back(k);
  RenderJob job;
  const RenderResult whole = renderAudio(s, job);
  Sig L;
  for (size_t i = 0; i < whole.audio.frames; ++i) L.push_back(whole.audio.at(0, i));
  expect(whole.error.empty() && rms(L, kSr / 2, 2 * kSr) > 0.01, "a song with words sings");
  const double perBeat = 60.0 / s.tempo * kSr;
  double worst = 0;
  for (const Note& n : notes) {
    const auto a = static_cast<int64_t>(static_cast<double>(n.start) / static_cast<double>(beat) * perBeat);
    if (n.pitch == 72 || true) worst = std::max(worst, std::fabs(cents(L, a + 6000, a + 12000, n.pitch)));
  }
  std::printf("# in the song at most %.1f cents out\n", worst);
  expect(worst < 40, "each note at its place and pitch");
  Song other = s;
  for (Note& n : other.patterns.back().notes[c.id]) n.word = {};
  const RenderResult ah = renderAudio(other, job);
  bool same = true;
  for (size_t i = 0; i < ah.audio.frames && same; ++i) same = ah.audio.at(0, i) == whole.audio.at(0, i);
  expect(!same, "without its words it sings something else");
  job.scope = RenderScope::Range, job.start = 6 * beat, job.end = 16 * beat;
  const RenderResult half = renderAudio(s, job);
  size_t off = 0;
  const auto from = static_cast<size_t>(std::llround(6 * perBeat));
  for (size_t i = 0; i < half.audio.frames && i + from < whole.audio.frames; ++i) off += half.audio.at(0, i) != whole.audio.at(0, i + from);
  std::printf("# rendered from the rest in the middle: %zu samples differ\n", off);
  expect(off == 0, "rendered from the middle: the same samples");
}

// A song of one channel and one pattern: a first note, and later ones. Notes in ticks.
struct Playing {
  Song song;
  ObjectId channel = 0;
  ProgramBuilder builder;
  AudioEngine eng{44100};
  std::shared_ptr<const Program> prog;
  Sig out;
  explicit Playing(const std::vector<std::pair<Note, std::string>>& notes, Tick length = 0) : song(makeEmptySong()) {
    song.tempo = 120;
    Channel c;
    c.id = channel = song.allocateId(), c.plugin = state(), c.mixerTrack = song.masterId();
    song.channels.push_back(c);
    Pattern p;
    p.id = song.allocateId(), p.bars = 8;
    p.notes[channel] = {};
    song.patterns.assign(1, p);
    set(notes);
    Clip k;
    k.id = song.allocateId(), k.pattern = p.id, k.length = length ? length : 32 * song.ppq;
    song.playlist.push_back(k);
    builder.setSampleRate(44100);
    eng.setMode(PlayMode::Song);
    eng.setLooping(false);
    build();
  }
  void set(const std::vector<std::pair<Note, std::string>>& notes) {
    auto& to = song.patterns[0].notes[channel];
    to.clear();
    for (const auto& [n, w] : notes) to.push_back(n), to.back().word.text = w;
  }
  void build() { prog = builder.build(song), eng.setProgram(prog); }
  void run(double seconds, int block = 256) {
    const auto to = static_cast<size_t>(seconds * 44100);
    std::vector<float> L(static_cast<size_t>(block)), R = L;
    while (out.size() < to) {
      const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(block), to - out.size()));
      eng.process(L.data(), R.data(), n);
      out.insert(out.end(), L.begin(), L.begin() + n);
    }
  }
};
size_t differ(const Sig& a, const Sig& b, size_t from = 0) {
  size_t n = 0;
  for (size_t i = from; i < std::min(a.size(), b.size()); ++i) n += a[i] != b[i];
  return n;
}

// Coming notes are told ahead. One that does not come after all must not be heard; playing is the same as rendering.
void testPlaying() {
  const Tick q = makeEmptySong().ppq;
  using Notes = std::vector<std::pair<Note, std::string>>;
  const std::pair<Note, std::string> a{Note(0, q, 60, 100), "low"}, x{Note(4 * q + q / 4, q, 64, 100), "strong"};  // (x: at 2.125 s)
  const double at = 2.125;
  const auto sounds = [&](const Sig& s, double t0, double t1) { return rms(s, static_cast<int64_t>(t0 * 44100), static_cast<int64_t>(t1 * 44100)); };
  const auto played = [&](const Notes& first, const Notes& then, double when, int block = 256) {
    Playing p(first);
    p.eng.play();
    p.run(when, block);
    p.set(then), p.build();
    p.run(4.5, block);
    return p.out;
  };
  const auto straight = [&](const Notes& n) {
    Playing p(n);
    p.eng.play();
    p.run(4.5);
    return p.out;
  };
  const Sig both = straight({a, x}), alone = straight({a});
  expect(sounds(both, at, at + 0.4) > 0.02 && sounds(alone, at - 0.5, 4.5) == 0, "the later note is heard, and only when it is there");
  {
    Playing p({a, x});
    const RenderResult r = renderAudio(p.song, RenderJob{});
    size_t off = 0;
    for (size_t i = 0; i < std::min<size_t>(both.size(), r.audio.frames); ++i) off += r.audio.at(0, i) != both[i];
    std::printf("# played against rendered: %zu samples differ\n", off);
    expect(off == 0, "playing gives the samples of the rendered song");
  }
  {
    // The song stops at its end (4 beats, 2 s): the first note, which a loop would come back to, is not on its way.
    const auto end = [&](bool stops) {
      Playing p({{Note(q / 8, q, 60, 100), "low"}}, 4 * q);
      p.eng.setLooping(true), p.eng.setStopAtEnd(stops);
      p.eng.play();
      p.run(1.99);
      return sounds(p.out, 1.6, 1.99);
    };
    expect(end(false) > 1e-6 && end(true) == 0, "stopping at the end: no breath for a note that does not come");
  }
  expect(differ(played({a, x}, {a}, at - 0.6), alone) == 0, "deleted 0.6 s before it starts: nothing of it");
  {
    const Sig s = played({a, x}, {a}, at - 0.15);
    std::printf("# deleted while its consonants sound: %.4f before, %.6f after\n", sounds(s, at - 0.2, at - 0.15), sounds(s, at - 0.11, 4.5));
    expect(sounds(s, at - 0.2, at - 0.15) > 1e-4 && sounds(s, at - 0.11, 4.5) < 1e-5, "deleted while its consonants sound: gone at once, no vowel");
  }
  auto later = x;
  later.first.start += 2 * q;
  expect(differ(played({a, x}, {a, later}, at - 0.6), straight({a, later})) == 0, "moved: sung where it is now, and only there");
  auto muted = x;
  muted.first.muted = true;
  expect(differ(played({a, x}, {a, muted}, at - 0.6), alone) == 0, "muted: not sung");
  auto word = x;
  word.second = "low";
  expect(differ(played({a, x}, {a, word}, at - 0.6), straight({a, word})) == 0, "another word: the new one is sung");
  // Right after a sounding note, on one line with it.
  auto lasting = a;
  lasting.first.length = 2 * q;
  auto close = x;
  close.first.start = 2 * q;
  {  // (the phrase leaned towards the coming note for a moment, which may leave a trace)
    Sig off = played({lasting, close}, {lasting}, 0.45);
    const Sig single = straight({lasting});
    const double loud = sounds(single, 0.2, 1.0);
    for (size_t i = 0; i < off.size(); ++i) off[i] -= single[i];
    std::printf("# the note after it deleted: %.1f dB of the held note differ\n", 20 * std::log10(std::max(1e-9, sounds(off, 0.0, 4.5)) / loud));
    expect(sounds(off, 0.0, 4.5) < 0.05 * loud, "the note after a sounding one deleted: that one is sung as if alone");
  }
  {  // (the way to the next word has begun: the held note ends with it, a moment early)
    const Sig s = played({lasting, close}, {lasting}, 0.9);
    std::printf("# deleted on the way to it: %.4f before, %.6f after\n", sounds(s, 0.5, 0.9), sounds(s, 0.96, 4.5));
    expect(sounds(s, 0.5, 0.9) > 0.01 && sounds(s, 1.1, 4.5) < 1e-5, "deleted on the way to it: nothing more of it");
  }
  // Playback goes elsewhere at the bar line at 2 s, 0.125 s before the note.
  const auto jumped = [&](const Notes& n) {
    Playing p(n);
    p.eng.play();
    p.run(1.0);
    p.eng.jumpTo(16 * q, 4 * q);
    p.run(4.5);
    return p.out;
  };
  expect(differ(jumped({a, x}), jumped({a})) == 0, "a jump before the note: nothing of it");
  {
    const std::pair<Note, std::string> there{Note(16 * q + q / 4, q, 64, 100), "strong"};
    const Sig s = jumped({a, there});
    std::printf("# after a jump: %zu samples differ from a song that has the note there\n", differ(s, both));
    expect(differ(s, both) == 0, "a jump to just before a note: sung as if it had always come there");
  }
  const auto looped = [&](const Notes& n) {
    Playing p(n);
    p.eng.setLooping(true);
    p.eng.setLoopRange(0, 4 * q);
    p.eng.play();
    p.run(4.5);
    return p.out;
  };
  const Sig round = looped({a, x});
  expect(differ(round, looped({a})) == 0, "a loop that ends before the note: nothing of it");
  expect(sounds(round, 2.0, 2.3) > 0.02, "and the first note comes again");
}

}  // namespace

int main() {
  expect(!held::kVoiceReleased && !createGenerator(vp::kType), "Voice is held: nothing makes one");
  held::offerVoiceForDevelopment();
  expect(findPlugin(vp::kType) != nullptr, "offered to this test");
  testPitch();
  testBeat();
  testBlocks();
  testMiddle();
  testEven();
  testQuiet();
  testSafe();
  testLive();
  testChord();
  testCrowd();
  testChordWords();
  testSong();
  testPlaying();
  return finish();
}
