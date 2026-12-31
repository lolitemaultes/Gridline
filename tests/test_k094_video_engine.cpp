// K-94 V7a: a video's own sound in the engine: exactly in its place through tempo changes, jumps and loops, its mute, volume
// and what a solo does to it, only in Song mode, to the video's end; and out of every render that did not ask for it.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <new>
#include <string>
#include <mutex>
#include <thread>
#include <vector>
#include "../src/core/HeldFeatures.h"
#include "../src/core/Automation.h"
#include "../src/core/MixerOps.h"
#include "../src/core/Song.h"
#include "../src/core/VideoSoundFile.h"
#include "../src/engine/AudioEngine.h"
#include "../src/engine/ClipRender.h"
#include "../src/engine/ExportJob.h"
#include "../src/engine/Freeze.h"
#include "../src/engine/Program.h"
#include "../src/engine/Render.h"
#include "Check.h"

// Memory asked for while an audio block is made (on its own thread).
static thread_local bool tInBlock = false;
static std::atomic<int> gInBlock{0};
#if defined(_MSC_VER)
#define GL_ALLOC_FN __declspec(noinline)
#else
#define GL_ALLOC_FN __attribute__((noinline))
#endif
GL_ALLOC_FN void* operator new(std::size_t n) {
  if (tInBlock) gInBlock.fetch_add(1);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {  // (std::stable_partition asks this way)
  try {
    return operator new(n);
  } catch (...) {
    return nullptr;
  }
}
GL_ALLOC_FN void operator delete(void* p) noexcept { std::free(p); }
GL_ALLOC_FN void operator delete(void* p, std::size_t) noexcept { std::free(p); }

using namespace gl;
namespace fs = std::filesystem;

static void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }
static constexpr int kRate = 48000;
static constexpr int kFade = 240;  // a start in the middle of the sound fades in over 5 ms: no click

// One copy under one fingerprint.
struct Files : video::SoundFiles {
  video::SoundFile file;
  bool busy = false;  // somebody makes it
  std::mutex mu;
  void set(const video::SoundFile& f, int64_t ready, bool making) {
    std::lock_guard<std::mutex> lock(mu);
    file = f, file.ready = ready, busy = making;
  }
  bool making(const std::string&, int) override {
    std::lock_guard<std::mutex> lock(mu);
    return busy;
  }
  video::SoundFile find(const std::string& fingerprint, int sound) override {
    std::lock_guard<std::mutex> lock(mu);
    return fingerprint == "film" && sound == 0 ? file : video::SoundFile{};
  }
};

static float stamp(int64_t i, int c) { return static_cast<float>(static_cast<double>((i * 7 + c * 3) % 4000 - 2000) / 32768.0); }

static video::SoundFile writeWav(const fs::path& path, int64_t frames) {
  std::string d;
  const auto le = [&d](uint64_t v, int n) {
    for (int i = 0; i < n; ++i) d.push_back(static_cast<char>(v >> (8 * i) & 0xFF));
  };
  const uint64_t data = static_cast<uint64_t>(frames) * 4;
  d += "RIFF", le(data + 36, 4), d += "WAVEfmt ", le(16, 4), le(1, 2), le(2, 2), le(kRate, 4), le(kRate * 4, 4), le(4, 2), le(16, 2), d += "data", le(data, 4);
  for (int64_t i = 0; i < frames; ++i)
    for (int c = 0; c < 2; ++c) le(static_cast<uint64_t>(static_cast<uint16_t>(static_cast<int16_t>(std::lround(stamp(i, c) * 32768.0f)))), 2);
  if (std::FILE* o = std::fopen(path.string().c_str(), "wb")) std::fwrite(d.data(), 1, d.size(), o), std::fclose(o);
  video::SoundFile f;
  f.path = path.string(), f.rate = kRate, f.channels = 2, f.frames = f.ready = frames;
  return f;
}

// 24 frames a second, `seconds` long, its first picture on frame `start` of the song; the music: nothing.
static Song filmSong(int seconds, int64_t start = 0) {
  Song s = makeEmptySong();
  s.tempo = 120;
  VideoSource v;
  v.name = "Film.mov", v.fingerprint = "film", v.rate = {24, 1, false}, v.frames = seconds * 24;
  v.sounds = {{"", 2, kRate}};
  s.video.sources = {v};
  s.video.startFrame = start;
  return s;
}

struct Out {
  std::vector<float> l, r;
};
// An engine that plays live, with the reader given time before each block (the disk is not what is tested here).
struct Live {
  ProgramBuilder builder;
  AudioEngine eng{static_cast<double>(kRate)};
  explicit Live(const Song& s) {
    builder.setSampleRate(kRate);
    builder.setVideoSound(true, true);
    set(s);
    eng.setMode(PlayMode::Song);
  }
  void set(const Song& s) { eng.setProgram(builder.build(s)); }
  void run(int64_t frames, Out* out = nullptr, int block = 480) {
    std::vector<float> L(static_cast<size_t>(block)), R(static_cast<size_t>(block));
    for (int64_t i = 0; i < frames; i += block) {
      const int n = static_cast<int>(std::min<int64_t>(block, frames - i));
      tInBlock = true;
      eng.process(L.data(), R.data(), n);
      tInBlock = false;
      if (out) out->l.insert(out->l.end(), L.begin(), L.begin() + n), out->r.insert(out->r.end(), R.begin(), R.begin() + n);
      std::this_thread::sleep_for(std::chrono::microseconds(300));
    }
  }
  void park() {  // a moment before Play, as any person takes
    run(480 * 4);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    run(480);
  }
};

// The level the Master puts on it, from one loud frame.
static float levelOf(const Out& o, size_t at, int64_t frame) { return o.l[at] / stamp(frame, 0); }
// Frames of o from `at` on that are frame `first`, first + 1, ... of the film times `level`.
static int64_t matching(const Out& o, size_t at, int64_t first, int64_t n, float level) {
  int64_t ok = 0;
  for (int64_t i = 0; i < n; ++i) {
    const size_t k = at + static_cast<size_t>(i);
    ok += k < o.l.size() && std::fabs(o.l[k] - stamp(first + i, 0) * level) < 2e-6f && std::fabs(o.r[k] - stamp(first + i, 1) * level) < 2e-6f;
  }
  return ok;
}
static float peak(const std::vector<float>& x, size_t from = 0, size_t to = SIZE_MAX) {
  float p = 0;
  for (size_t i = from; i < std::min(to, x.size()); ++i) p = std::max(p, std::fabs(x[i]));
  return p;
}
static float peak(const AudioBuffer& b) {
  float p = 0;
  for (float x : b.data) p = std::max(p, std::fabs(x));
  return p;
}

int main() {
  held::offerVideoForDevelopment();  // held back from 0.8.0 (core/HeldFeatures.h): this test checks it
  const fs::path dir = fs::temp_directory_path() / ("gl-k094-engine-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directories(dir);
  auto files = std::make_shared<Files>();
  files->file = writeWav(dir / "film.wav", 10 * kRate);
  video::setSoundFiles(files);

  float level = 0;
  {  // from the start, and from half a second in
    const Song s = filmSong(10);
    Live e(s);
    e.park();
    e.eng.play();
    Out o;
    e.run(3 * kRate, &o);
    const size_t lat = static_cast<size_t>(std::max(0, e.builder.build(s)->outputLatency));
    level = levelOf(o, lat + 100, 100);
    check(level > 0.1f && matching(o, lat, 0, 2 * kRate, level) == 2 * kRate, "frame by frame from the song's start (level " + std::to_string(level) + ")");
    Live f(filmSong(10, 12));
    f.park();
    f.eng.play();
    Out q;
    f.run(2 * kRate, &q);
    expect(peak(q.l, 0, lat + kRate / 2) == 0.0f && matching(q, lat + kRate / 2, 0, kRate, level) == kRate, "a video that starts later sounds from its first picture on");
    Live g(filmSong(10, -24));
    g.park();
    g.eng.play();
    Out r;
    g.run(kRate, &r);
    expect(matching(r, lat + kFade, kRate + kFade, kRate / 2, level) == kRate / 2, "one that starts before the song is already running");
  }
  {  // a clip grid lies before the song (K-489): the song and its video start where it ends
    Song s = filmSong(10);
    s.live.areaEnd = s.barTicks() * 4 + 7, s.live.gridOnly = true;
    Live e(s);
    e.eng.setPosition(s.live.areaEnd);
    e.park();
    e.eng.play();
    Out o;
    e.run(2 * kRate, &o);
    const size_t lat = static_cast<size_t>(std::max(0, e.builder.build(s)->outputLatency));
    int64_t best = 0;  // (the grid's end lies between two samples)
    for (int64_t first : {-1, 0, 1}) best = std::max(best, matching(o, lat + kFade, first + kFade, kRate, level));
    check(best == kRate, "with a clip grid before it the song's start is the grid's end: the video's too");
    const Tick bar = s.barTicks(), loop = e.builder.build(s)->songLoopEnd;
    check(loop >= s.live.areaEnd + 5 * bar && loop <= s.live.areaEnd + 6 * bar, "... and its end counts from there");
    s.live.gridOnly = false;  // Studio's own live area is shown: the song starts at bar 1
    Live f(s);
    f.park();
    f.eng.play();
    Out q;
    f.run(kRate, &q);
    check(matching(q, lat, 0, kRate / 2, level) == kRate / 2, "a live area shown in the Playlist changes nothing");
  }
  {  // a tempo change moves the music, not the film
    Song s = filmSong(10);
    auto td = describeParam(s, songParam(SongParam::Tempo));
    AutomationClip a;
    a.id = s.allocateId(), a.owner = kSongId, a.index = static_cast<uint32_t>(SongParam::Tempo);
    a.points = {{0, static_cast<float>(td->toNormalized(120))}, {96, static_cast<float>(td->toNormalized(77)), 0, AutoShape::Hold}, {200, static_cast<float>(td->toNormalized(163)), 0, AutoShape::Hold}};
    s.automations.push_back(a);
    Clip c;
    c.id = s.allocateId(), c.kind = ClipKind::Automation, c.source = a.id, c.length = 3072;
    s.playlist.push_back(c);
    Live e(s);
    e.park();
    e.eng.play();
    Out o;
    e.run(4 * kRate, &o, 333);
    expect(matching(o, 0, 0, 3 * kRate, level) == 3 * kRate, "tempo changes leave it frame exact");
    // from a bar behind them: the same frame the tempo map says
    TempoMap m;
    m.build(s);
    e.eng.stop();
    e.eng.setPosition(384);
    e.park();
    e.eng.play();
    Out q;
    e.run(kRate, &q);
    const int64_t at = std::llround(m.samplesBetween(0, 384, kRate));
    expect(peak(q.l, 0, kFade) > 0.02f && matching(q, kFade, at + kFade, kRate / 2, level) == kRate / 2, "and started behind them it is where the tempo map says, right from Play");
  }
  {  // a loop goes round without a hole
    Live e(filmSong(10));
    e.eng.setLoopRange(384, 768);  // 2 s .. 4 s
    e.eng.setPosition(384);
    e.park();
    e.eng.play();
    Out o;
    e.run(5 * kRate, &o);
    const int64_t a = 2 * kRate;
    expect(matching(o, kFade, a + kFade, kRate, level) == kRate && matching(o, static_cast<size_t>(2 * kRate) + kFade, a + kFade, kRate, level) == kRate &&
               e.builder.videoSound()->lateFrames() == 0,
           "a loop goes round, on its frame, without a dropout");
  }
  {  // mute, volume, solo: moved to, without a break, and nothing is read again
    Song s = filmSong(10);
    Live e(s);
    e.park();
    e.eng.play();
    e.run(kRate / 2);
    const auto player = e.builder.videoSound();
    s.video.muted = true;
    e.set(s);
    Out o;
    e.run(4800, &o);
    expect(peak(o.l, 0, 100) > 0 && peak(o.l, 480) == 0.0f, "muted: silent after a short fade");
    s.video.muted = false, s.video.gainDb = -6.0f;
    e.set(s);
    e.run(480);
    Out q;
    e.run(4800, &q);
    expect(matching(q, 0, kRate / 2 + 5280, 4800, level * std::pow(10.0f, -0.3f)) == 4800, "-6 dB is half as loud, on the same frame");
    s.video.gainDb = 0;
    const ObjectId t = s.mixer.size() > 1 ? s.mixer[1].id : kNoId;
    if (t != kNoId) s.mixer[1].solo = true;
    e.set(s);
    e.run(480);
    Out r;
    e.run(4800, &r);
    expect(t != kNoId && peak(r.l) == 0.0f, "another track's solo silences it");
    expect(e.builder.videoSound() == player && player->lateFrames() == 0, "the same reader all the way, no dropout");
    s.video.gainDb = -60, s.mixer[1].solo = false;
    e.set(s);
    e.run(480);
    Out z;
    e.run(480, &z);
    expect(peak(z.l) == 0.0f, "the lowest volume is silence");
  }
  {  // stopped, another mode
    Live e(filmSong(10));
    e.park();
    e.eng.play();
    e.run(kRate / 2);
    e.eng.stop();
    e.run(480);
    Out o;
    e.run(4800, &o);
    expect(peak(o.l) == 0.0f, "stopped: silent");
    e.eng.setMode(PlayMode::Pattern);
    e.eng.play();
    Out q;
    e.run(4800, &q);
    expect(peak(q.l) == 0.0f, "Pattern mode: silent");
  }
  {  // to its end
    Song s = filmSong(10);
    ProgramBuilder live, plain;
    live.setSampleRate(kRate), plain.setSampleRate(kRate);
    live.setVideoSound(true, true);
    const Tick bar = s.barTicks();
    expect(live.build(s)->songLoopEnd == 5 * bar && plain.build(s)->songLoopEnd == bar, "Song mode goes on to the video's end; a render's program does not");
    s.video.startFrame = 1;
    expect(live.build(s)->songLoopEnd == 6 * bar, "rounded up to a bar");
    s.projectEnd = 2 * bar;
    expect(live.build(s)->songLoopEnd == 2 * bar, "a Project End marker goes first");
  }
  {  // renders
    Song s = filmSong(10);
    RenderJob j;
    j.sampleRate = kRate;
    j.scope = RenderScope::Range, j.start = 0, j.end = 768;
    expect(peak(renderAudio(s, j).audio) == 0.0f, "a render leaves it out");
    j.videoSound = true;
    const RenderResult a = renderAudio(s, j);
    Out o;
    o.l.assign(a.audio.data.begin(), a.audio.data.begin() + static_cast<std::ptrdiff_t>(a.audio.frames));
    o.r.assign(a.audio.data.begin() + static_cast<std::ptrdiff_t>(a.audio.frames), a.audio.data.end());
    expect(a.error.empty() && matching(o, 0, 0, 4 * kRate, level) == 4 * kRate, "asked for, it is in there, frame by frame");
    j.threads = 4;
    const RenderResult b = renderAudio(s, j);
    expect(b.audio.data == a.audio.data, "the same with four threads");
    j.threads = 1, j.sampleRate = 44100, j.oversample = 2;
    const RenderResult c = renderAudio(s, j);
    expect(c.error.empty() && peak(c.audio) > 0.01f, "at another rate, oversampled");
    j.sampleRate = kRate, j.oversample = 1;
    s.video.muted = true;
    expect(peak(renderAudio(s, j).audio) == 0.0f && renderAudio(s, j).error.empty(), "muted stays muted in a render");
    s.video.muted = false;

    {  // a song without a video: the switch changes no bit, in a render or a file
      Song none = s;
      none.video = {};
      Clip clip;
      clip.id = none.nextId++, clip.pattern = none.patterns.front().id, clip.length = 768;
      none.playlist = {clip};
      Channel ch;
      ch.id = none.allocateId(), ch.name = "Lead", ch.plugin = defaultPluginState("gl.synth");
      none.channels.push_back(ch);
      Note n;
      n.length = none.ppq * 2;
      none.patterns.front().notes[ch.id] = {n};
      RenderJob off = j;
      off.videoSound = false;
      RenderJob on = off;
      on.videoSound = true;
      const RenderResult x = renderAudio(none, off), y = renderAudio(none, on);
      expect(peak(x.audio) > 0.01f && x.audio.data == y.audio.data && x.audio.frames == y.audio.frames && y.error.empty(), "without a video the switch changes no bit of a render");
      ExportSettings es;
      es.render.sampleRate = kRate, es.folder = (dir / "plain").string(), es.baseName = "off";
      const ExportOutcome f0 = runExport(none, es);
      es.render.videoSound = true, es.baseName = "on";
      const ExportOutcome f1 = runExport(none, es);
      const auto bytes = [](const ExportOutcome& o) {
        std::ifstream in(o.files.empty() ? std::string() : o.files.front(), std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
      };
      expect(f0.errors.empty() && f1.errors.empty() && bytes(f0).size() > 1000 && bytes(f0) == bytes(f1), "nor of the exported file");
    }

    // the assistants' render (renderSong): the same sound, and nothing without the switch
    {
      Song played = s;
      Clip clip;
      clip.id = played.nextId++, clip.pattern = played.patterns.front().id, clip.length = 768;
      played.playlist = {clip};
      RenderOptions o2;
      o2.sampleRate = kRate;
      std::string why;
      o2.error = &why;
      expect(peak(renderSong(played, o2)) == 0.0f, "an assistant's render leaves it out");
      o2.videoSound = true;
      const AudioBuffer in = renderSong(played, o2);
      Out q;
      q.l.assign(in.data.begin(), in.data.begin() + static_cast<std::ptrdiff_t>(in.frames)), q.r.assign(in.data.begin() + static_cast<std::ptrdiff_t>(in.frames), in.data.end());
      expect(why.empty() && matching(q, 0, 0, 4 * kRate, level) == 4 * kRate, "asked for, it has it, frame by frame");
      const video::SoundFile kept = files->file;
      files->file = {};
      expect(renderSong(played, o2).frames == 0 && why == kNoVideoSound, "a sound that is not there is said, never left out in silence");
      // the export window's job: the file, and what it says when the sound is not there
      ExportSettings es;
      es.render.sampleRate = kRate, es.render.videoSound = true;
      es.folder = (dir / "exports").string(), es.baseName = "with video";
      const ExportOutcome none = runExport(played, es);
      expect(none.files.empty() && none.errors.size() == 1 && none.errors[0] == kNoVideoSound, "an export says it too, and writes no file");
      files->file = kept;
      const ExportOutcome mix = runExport(played, es);
      {  // K-94 V7c: its copy is still being made when the export starts: it waits, says so, and the file is the same
        const auto bytes = [](const ExportOutcome& o) {
          std::ifstream in(o.files.empty() ? std::string() : o.files.front(), std::ios::binary);
          return std::string(std::istreambuf_iterator<char>(in), {});
        };
        ExportSettings late = es;
        late.folder = (dir / "late").string();
        files->file = {}, files->busy = true;
        std::thread maker([&] {  // nothing at first, then a part, then all of it
          std::this_thread::sleep_for(std::chrono::milliseconds(400));
          files->set(kept, kept.frames / 4, true);
          std::this_thread::sleep_for(std::chrono::milliseconds(400));
          files->set(kept, kept.frames, false);
        });
        int waits = 0;
        bool order = true, quarter = false, rendered = false;
        const ExportOutcome w = runExport(played, late, [&](double p, const std::string& what) {
          const bool waiting = what == "Waiting for the video's sound";
          waits += waiting, quarter = quarter || (waiting && p == 0.25);
          order = order && !(waiting && rendered);
          rendered = rendered || !waiting;
        });
        maker.join();
        check(waits >= 4 && quarter && order && rendered, "an export waits for a sound that is being made and says so (" + std::to_string(waits) + " times)");
        expect(w.errors.empty() && bytes(w).size() > 1000 && bytes(w) == bytes(mix), "its file is the one with the sound there from the start");
        // Cancel while it waits
        files->set(kept, kept.frames / 2, true);
        std::atomic<bool> stop{false};
        late.folder = (dir / "stopped").string();
        const ExportOutcome c = runExport(played, late, [&](double, const std::string&) { stop = true; }, &stop);
        expect(c.cancelled && c.files.empty() && c.errors.empty(), "Cancel ends the wait, no file is left");
        // one that nobody makes any more
        files->set(kept, kept.frames / 2, false);
        const auto t0 = std::chrono::steady_clock::now();
        expect(!video::waitForSound("film", 0, {}, {}, 0.5) && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5), "a copy that has stopped growing is given up");
        files->set(kept, kept.frames, false);
        expect(video::waitForSound("film", 0, {}, {}), "a whole one needs no wait");
      }
      expect(mix.errors.empty() && mix.files.size() == 1 && mix.peak > 0.01f, "with the sound there, the file has it");
      es.splitMixer = true, es.stemsIncludeMaster = true, es.baseName = "parts";
      const ExportOutcome split = runExport(played, es);
      expect(split.errors.empty() && split.peak > 0.01f, "the full mix beside the parts has it");
    }

    // no part of a split render has it
    float parts = 0;
    int count = 0;
    std::vector<ObjectId> all;
    for (const auto& m : s.mixer) all.push_back(m.id);
    all.resize(std::min<size_t>(all.size(), 4));
    renderStems(s, j, all, true, [&](const SplitPart&, RenderResult&& r) { return parts = std::max(parts, peak(r.audio)), ++count, true; });
    renderPlaylistTracks(s, j, {0, 1}, [&](const SplitPart&, RenderResult&& r) { return parts = std::max(parts, peak(r.audio)), ++count, true; });
    expect(count == static_cast<int>(all.size()) + 2 && parts == 0.0f, "stems and single tracks never have it");
    expect(peak(renderAudio(mixops::stemSong(s, s.mixer[1].id), j).audio) == 0.0f && peak(renderAudio(playlistTracksSong(s, {0}), j).audio) == 0.0f,
           "their songs carry none of it");

    // a file that breaks off: the render says so, it leaves no hole
    files->file.frames = files->file.ready = 20 * kRate;
    Song longer = filmSong(20);
    j.start = 4 * 768 - 384, j.end = 4 * 768;
    const RenderResult bad = renderAudio(longer, j);
    expect(bad.error == "The video's sound could not be read", "a sound that cannot be read is an error, never a hole");
    files->file = {};
    expect(renderAudio(s, j).error == "The video's sound could not be read", "and so is one that is not there");
    std::atomic<bool> cancel{true};
    j.cancel = &cancel;
    files->file = writeWav(dir / "film.wav", 10 * kRate);
    expect(renderAudio(s, j).cancelled, "Cancel is still Cancel");
  }
  {  // a song without a video, or a video without a sound: as before
    Song s = filmSong(10);
    s.video.sources[0].sounds.clear();
    ProgramBuilder b;
    b.setSampleRate(kRate);
    b.setVideoSound(true, true);
    const auto p = b.build(s);
    expect(!b.videoSound() && p->channels.size() == s.channels.size(), "a silent video adds nothing to the program");
    const auto q = b.build(makeEmptySong());
    expect(!b.videoSound() && q->channels.size() == makeEmptySong().channels.size(), "nor does a song without one");
  }
  expect(gInBlock.load() == 0, "no block asked for memory");
  video::setSoundFiles(nullptr);
  std::error_code ec;
  fs::remove_all(dir, ec);
  return finish();
}
