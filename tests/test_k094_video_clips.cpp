// K-94 V7b: what "Separate audio" stands on. Clips separated from the video stay with their picture through tempo changes and
// when the video moves; whoever counts tracks by number follows an insert; long sounds load without a second copy.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <vector>
#include "../src/collab/LocalState.h"
#include "../src/core/HeldFeatures.h"
#include "../src/core/Arrangements.h"
#include "../src/core/Automation.h"
#include "../src/core/Document.h"
#include "../src/core/PluginParams.h"
#include "../src/core/Project.h"
#include "../src/core/Song.h"
#include "../src/core/TrackModes.h"
#include "../src/core/TrackOrder.h"
#include "../src/engine/AudioEngine.h"
#include "../src/engine/ClipOps.h"
#include "../src/engine/Program.h"
#include "../src/engine/Render.h"
#include "../src/engine/Sample.h"
#include "Check.h"

// How much memory is held, and the most there was at once.
static std::atomic<int64_t> gHeld{0}, gPeak{0};
static constexpr std::size_t kHead = 16;
#if defined(_MSC_VER)
#define GL_ALLOC_FN __declspec(noinline)
#else
#define GL_ALLOC_FN __attribute__((noinline))
#endif
GL_ALLOC_FN void* operator new(std::size_t n) {
  auto* p = static_cast<unsigned char*>(std::malloc(n + kHead));
  if (!p) throw std::bad_alloc();
  *reinterpret_cast<std::size_t*>(p) = n;
  const int64_t now = gHeld.fetch_add(static_cast<int64_t>(n)) + static_cast<int64_t>(n);
  for (int64_t was = gPeak.load(); now > was && !gPeak.compare_exchange_weak(was, now);) {
  }
  return p + kHead;
}
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {  // (std::stable_partition asks this way)
  try {
    return operator new(n);
  } catch (...) {
    return nullptr;
  }
}
GL_ALLOC_FN void operator delete(void* q) noexcept {
  if (!q) return;
  unsigned char* p = static_cast<unsigned char*>(q) - kHead;
  gHeld.fetch_sub(static_cast<int64_t>(*reinterpret_cast<std::size_t*>(p)));
  std::free(p);
}
GL_ALLOC_FN void operator delete(void* q, std::size_t) noexcept { operator delete(q); }

using namespace gl;
namespace fs = std::filesystem;
static void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }
static constexpr int kRate = 48000;

// A click (one full frame) at `click` frames in silence; `channels` alike unless `wide`.
static void writeWav(const fs::path& path, int64_t frames, int channels, int64_t click, int bits = 16, bool wide = false) {
  std::string d;
  const auto le = [&d](uint64_t v, int n) {
    for (int i = 0; i < n; ++i) d.push_back(static_cast<char>(v >> (8 * i) & 0xFF));
  };
  const int frame = channels * bits / 8;
  const uint64_t data = static_cast<uint64_t>(frames) * static_cast<uint64_t>(frame);
  d.reserve(static_cast<size_t>(data) + 64);
  d += "RIFF", le(data + 36, 4), d += "WAVEfmt ", le(16, 4), le(1, 2), le(static_cast<uint64_t>(channels), 2), le(kRate, 4), le(static_cast<uint64_t>(kRate * frame), 4);
  le(static_cast<uint64_t>(frame), 2), le(static_cast<uint64_t>(bits), 2), d += "data", le(data, 4);
  for (int64_t i = 0; i < frames; ++i)
    for (int c = 0; c < channels; ++c) {
      const int64_t v = i == click ? 16384 : wide ? (i * 7 + c * 1000) % 8000 - 4000 : 0;
      le(static_cast<uint64_t>(v) << (bits - 16), bits / 8);
    }
  if (std::FILE* o = std::fopen(path.string().c_str(), "wb")) std::fwrite(d.data(), 1, d.size(), o), std::fclose(o);
}

struct Film {
  Document doc;
  ObjectId clip = kNoId, channel = kNoId;
  static constexpr ObjectId kChannel = 9100, kClip = 9101;
  explicit Film(const std::string& wav, int64_t startFrame = 0) : doc(makeEmptySong()) {
    Song s = doc.song();
    s.tempo = 120;
    VideoSource v;
    v.name = "Film.mov", v.fingerprint = "film", v.rate = {24, 1, false}, v.frames = 240, v.sounds = {{"", 2, kRate}};
    s.video.sources = {v};
    s.video.startFrame = startFrame;
    Channel ch;
    ch.id = kChannel, ch.name = "Film", ch.plugin = defaultPluginState("gl.sampler"), ch.plugin.data = wav, ch.audioClip = true, ch.mixerTrack = s.masterId();
    s.channels.push_back(ch);
    Clip c;
    c.id = kClip, c.kind = ClipKind::Audio, c.source = kChannel, c.track = 0, c.withVideo = true;
    TempoMap m;
    m.build(s);
    c.start = std::llround(m.tickAtSeconds(startFrame / 24.0)), c.length = std::llround(m.tickAtSeconds(startFrame / 24.0 + 8.0)) - c.start;
    s.playlist.push_back(c);
    s.nextId = 9200;
    doc.reset(s);
    clip = kClip, channel = kChannel;
  }
  const Clip& c() const { return *doc.song().clip(kClip); }
  // Where the clip's sound second 0 is in the song.
  double zero() const {
    TempoMap m;
    m.build(doc.song());
    return m.secondsAt(static_cast<double>(c().start)) - c().audioStart;
  }
  double tail() const {  // the sound's second the clip plays to
    TempoMap m;
    m.build(doc.song());
    return std::min(8.0, m.secondsAt(static_cast<double>(c().start + c().length)) - zero());
  }
  void tempo(double bpm) {
    doc.editSong("tempo", [&](Song& s) { s.tempo = bpm; });
  }
  void move(int64_t frame) {
    doc.editSong("move video", [&](Song& s) { s.video.startFrame = frame; });
  }
  bool at(double sec) const { return c().withVideo && std::fabs(zero() - sec) < 1e-6; }
};

// The sample the loudest frame of a render is on.
static int64_t clickAt(const Song& s, Tick end) {
  RenderJob j;
  j.sampleRate = kRate, j.scope = RenderScope::Range, j.start = 0, j.end = end;
  const RenderResult r = renderAudio(s, j);
  int64_t at = -1;
  float p = 0.05f;
  for (size_t i = 0; i < r.audio.frames; ++i)
    if (std::fabs(r.audio.data[i]) > p) p = std::fabs(r.audio.data[i]), at = static_cast<int64_t>(i);
  return at;
}

int main() {
  held::offerVideoForDevelopment();  // held back from 0.8.0 (core/HeldFeatures.h): this test checks it
  const fs::path dir = fs::temp_directory_path() / ("gl-k094-clips-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directories(dir);
  const std::string wav = (dir / "film.wav").string();
  writeWav(wav, 8 * kRate, 2, 5 * kRate);  // a clap at second 5

  // ---- with the picture ----
  {
    Film f(wav, 24);  // from second 1: the clap is at second 6
    expect(f.at(1.0) && clickAt(f.doc.song(), 384 * 4) == 6 * kRate, "in its place to begin with");
    f.tempo(97.3);
    check(f.at(1.0) && std::fabs(f.tail() - 8.0) < 0.01, "a new tempo: the clip stays with its picture, to its end (zero " + std::to_string(f.zero()) + ")");
    check(clickAt(f.doc.song(), 384 * 4) == 6 * kRate, "the clap is heard on the same sample (" + std::to_string(clickAt(f.doc.song(), 384 * 4)) + ")");
    expect(f.doc.undo() && f.doc.song().tempo == 120 && f.c().audioStart == 0 && f.at(1.0), "one undo takes tempo and clip back");
    expect(f.doc.redo() && f.at(1.0), "and redo");
    for (int i = 0; i < 200; ++i) f.tempo(60 + (i * 37) % 141 + 0.37);
    f.tempo(120);
    check(f.at(1.0) && f.c().audioStart == 0 && f.c().start == Film(wav, 24).c().start && std::fabs(f.tail() - 8.0) < 0.01,
          "two hundred tempos later nothing has worn off (audioStart " + std::to_string(f.c().audioStart) + ")");
    f.move(53);
    expect(f.at(53 / 24.0) && std::fabs(f.tail() - 8.0) < 0.01, "the video moved: the clip goes along");
    f.doc.undo();
    expect(f.at(1.0) && f.doc.song().video.startFrame == 24, "in one step");
    f.move(-48);
    expect(f.at(-2.0) && f.c().start == 0 && std::fabs(f.c().audioStart - 2.0) < 1e-6 && std::fabs(f.tail() - 8.0) < 0.01, "before the song's start: it begins in the middle");
    f.move(-24 * 20);
    expect(f.c().withVideo && f.c().start == 0 && clickAt(f.doc.song(), 384 * 4) == -1, "all of it before the song's start: silent");
    f.move(24);
    expect(f.at(1.0) && f.c().audioStart == 0 && std::fabs(f.tail() - 8.0) < 0.01, "and whole again when it comes back");
  }
  {  // a clip grid before the song (K-489): the video counts from the grid's end
    Film f(wav, 24);
    const auto grid = [&](Tick more) {
      f.doc.editSong("clip grid", [&](Song& s) {
        s.live.areaEnd += more, s.live.gridOnly = true;
        for (Clip& c : s.playlist) c.start += more;
      });
    };
    const auto zero = [&] {
      TempoMap m;
      m.build(f.doc.song());
      return m.secondsAt(static_cast<double>(f.doc.song().live.areaEnd));
    };
    grid(384 * 4);
    expect(f.at(zero() + 1.0), "a clip grid made: the song and its video move together");
    f.tempo(97.3);
    expect(f.at(zero() + 1.0) && std::fabs(f.tail() - 8.0) < 0.01, "a new tempo behind a clip grid: with its picture");
    grid(384 * 4);
    expect(f.at(zero() + 1.0), "the grid grown");
    f.move(-48);
    expect(f.at(zero() - 2.0) && f.c().start == f.doc.song().live.areaEnd && std::fabs(f.c().audioStart - 2.0) < 1e-6, "before the song's start: cut there, not inside the grid");
  }
  {  // tempo automation
    Film f(wav, 24);
    f.doc.editSong("tempo lane", [](Song& s) {
      auto td = describeParam(s, songParam(SongParam::Tempo));
      AutomationClip a;
      a.id = s.allocateId(), a.owner = kSongId, a.index = static_cast<uint32_t>(SongParam::Tempo);
      a.points = {{0, static_cast<float>(td->toNormalized(90))}, {300, static_cast<float>(td->toNormalized(151))}};
      s.automations.push_back(a);
      Clip c;
      c.id = s.allocateId(), c.kind = ClipKind::Automation, c.source = a.id, c.track = 1, c.length = 3072;
      s.playlist.push_back(c);
    });
    expect(f.at(1.0) && std::llabs(clickAt(f.doc.song(), 384 * 5) - 6 * kRate) <= 1, "a tempo curve drawn: still on its picture");
  }
  {  // cut in two, trimmed
    Film f(wav, 24);
    ObjectId right = kNoId;
    f.doc.editSong("split", [&](Song& s) { right = splitClipAt(s, Film::kClip, 500); });
    const Clip* r = f.doc.song().clip(right);
    expect(r && r->withVideo && f.c().withVideo, "both halves of a cut stay with the picture");
    const double cut = r ? r->audioStart : 0;
    f.tempo(83);
    TempoMap m;
    m.build(f.doc.song());
    r = f.doc.song().clip(right);
    expect(r && f.at(1.0) && std::fabs(m.secondsAt(static_cast<double>(r->start)) - r->audioStart - 1.0) < 1e-6 && std::fabs(f.tail() - cut) < 0.01 && r->videoEdge == cut,
           "through a new tempo too, and the cut stays at its picture");
    f.doc.editSong("trim", [&](Song& s) {
      Clip& c = *s.clip(Film::kClip);
      TempoMap map;
      map.build(s);
      const double z = map.secondsAt(static_cast<double>(c.start)) - c.audioStart;
      c.start += 96, c.length -= 96, c.audioStart = map.secondsAt(static_cast<double>(c.start)) - z;
    });
    const double from = f.c().audioStart;
    f.tempo(120);
    TempoMap m2;
    m2.build(f.doc.song());
    expect(f.at(1.0) && f.c().audioStart >= from - 1e-9 && f.c().audioStart - from < 0.006, "trimmed on the left: the new edge is kept");
  }
  {  // no longer with it
    Film f(wav, 24);
    f.doc.editSong("move clip", [](Song& s) { s.clip(Film::kClip)->start += 24; });
    expect(!f.c().withVideo, "moved by hand: an ordinary clip from then on");
    f.doc.undo();
    expect(f.c().withVideo, "undone: with the picture again");
    f.doc.editSong("move track", [](Song& s) { s.clip(Film::kClip)->track = 3, s.clip(Film::kClip)->gain = 0.5f; });
    expect(f.c().withVideo, "another track or another level: still with it");
    ObjectId copy = kNoId;
    f.doc.editSong("paste", [&](Song& s) {
      Clip c = *s.clip(Film::kClip);
      c.id = copy = s.allocateId(), c.start += 768;
      s.playlist.push_back(c);
    });
    expect(!f.doc.song().clip(copy)->withVideo && f.c().withVideo, "a copy pasted elsewhere is an ordinary clip, the original is not");
    f.doc.editChannel(Film::kChannel, "stretch", [](Channel& c) { c.plugin.params[pp::SmpTimeStretch] = 1.5f; });
    expect(!f.c().withVideo && f.c().videoEdge == 0, "given another speed: an ordinary clip");
    f.doc.undo();
    expect(f.c().withVideo, "undone");
    f.doc.editSong("remove video", [](Song& s) { s.video = SongVideo{}; });
    expect(!f.c().withVideo && f.c().start == Film(wav, 24).c().start, "the video removed: the clip stays, as an ordinary one");
  }
  {  // another arrangement, saved and read
    Film f(wav, 24);
    f.doc.editSong("two arrangements", [](Song& s) {
      s.arrangements.resize(2);
      s.arrangements[1] = s.arrangements[0];
      s.arrangements[1].playlist = s.playlist, s.arrangements[1].tracks = s.tracks;
      s.playlist[0].id = s.allocateId();
    });
    f.move(48);
    f.doc.editSong("switch", [](Song& s) { selectArrangement(s, 1); });
    expect(f.doc.song().currentArrangement == 1 && f.at(2.0), "an arrangement that is opened: its clips go to where the video is now");
    f.tempo(101);
    std::string err;
    Song back = makeEmptySong();
    expect(loadProjectText(projectToText(f.doc.song()), "", back, &err) && back.playlist == f.doc.song().playlist, "saved and read alike");
    // An older Gridline skips what it does not know: without the two words the same song opens, with the same clip.
    std::string old = projectToText(f.doc.song());
    for (const std::string word : {"\"withVideo\"", "\"videoEdge\""})
      for (size_t at = 0; (at = old.find(word, at)) != std::string::npos; at += word.size()) old.replace(at, word.size(), "\"unknown" + word.substr(8));
    Song before = makeEmptySong(), same = f.doc.song();
    same.playlist[0].withVideo = false, same.playlist[0].videoEdge = 0;
    expect(f.c().videoEdge != f.c().audioStart && loadProjectText(old, "", before, &err) && before.playlist == same.playlist && before.video == same.video,
           "an older Gridline opens it and plays the same clip");
  }

  // ---- track numbers ----
  {
    Song s = makeEmptySong();
    s.tracks.assign(6, PlaylistTrack{});
    s.tracks[1].name = "Drums", s.tracks[1].color = 0x112233, s.tracks[4].color = 0x445566;
    Clip c;
    c.id = 9001, c.track = 4, c.length = 96;
    s.playlist.push_back(c);
    Document d(s);
    std::vector<std::vector<int>> told;
    d.tracksMoved = [&](const std::vector<int>& to) { told.push_back(to); };
    d.reset(s);
    d.editSong("insert", [](Song& x) { trackmodes::insertTrackAt(x, 0), trackmodes::makeAudioTrack(x, 0); });
    expect(told.size() == 1 && told[0][1] == 2 && told[0][4] == 5 && d.song().clip(9001)->track == 5, "a track put on top: everyone is told who is where now");
    d.undo();
    expect(told.size() == 2 && told[1][0] == -1 && told[1][2] == 1 && told[1][5] == 4, "and when it is undone");
    d.redo();
    d.editSong("name", [](Song& x) { x.tracks[2].name = "Kit", x.tracks[2].height = 2; });
    d.editSong("clip", [](Song& x) { x.playlist[0].start = 96; });
    expect(told.size() == 3, "nothing is said when no track moves");
    Song in = d.song(), cur = d.song();  // a collaborator puts one more in the middle
    cur.tracks[5].height = 3, cur.tracks[5].folded = true, cur.tracks[2].height = 2;
    trackmodes::insertTrackAt(in, 3), trackmodes::makeAudioTrack(in, 3);
    collab::keepSessionState(in, cur);
    expect(in.tracks[6].height == 3 && in.tracks[6].folded && in.tracks[5].height == 1 && in.tracks[2].height == 2 && in.tracks[3].height == 1,
           "after a collaborator's insert every track keeps the height and fold it has here");
    Song full = makeEmptySong();  // every row there is
    full.tracks.assign(static_cast<size_t>(kMaxPlaylistTracks), PlaylistTrack{});
    full.tracks[7].color = 0x778899;
    Song more = full;
    expect(trackmodes::insertTrackAt(more, 0) && trackmodes::makeAudioTrack(more, 0) && more.tracks.size() == full.tracks.size(), "with all rows shown an unused one makes the room");
    const auto to = trackorder::trackMoves(trackorder::trackTrace(full.tracks, full.playlist), trackorder::trackTrace(more.tracks, more.playlist));
    expect(to.size() == full.tracks.size() && to[7] == 8, "and that is seen too");
  }
  {  // a launched clip plays on, on the track it is on now
    const std::string loud = (dir / "loud.wav").string();
    writeWav(loud, 4 * kRate, 2, -1, 16, true);
    Song s = makeEmptySong();
    s.tracks.assign(4, PlaylistTrack{});
    Channel ch;
    ch.id = 9100, ch.name = "Film", ch.plugin = defaultPluginState("gl.sampler"), ch.plugin.data = loud, ch.audioClip = true, ch.mixerTrack = s.masterId();
    s.channels.push_back(ch);
    s.live.areaEnd = 4 * s.barTicks();
    Clip c;
    c.id = 9101, c.kind = ClipKind::Audio, c.source = 9100, c.track = 1, c.length = s.barTicks();
    s.playlist.push_back(c);
    ProgramBuilder b;
    b.setSampleRate(kRate);
    AudioEngine eng(kRate);
    std::vector<float> L(512), R(512);
    const auto run = [&](int blocks) {  // returns how loud the last block was
      for (int i = 0; i < blocks; ++i) eng.process(L.data(), R.data(), 512);
      float p = 0;
      for (float x : L) p = std::max(p, std::fabs(x));
      return p;
    };
    eng.setProgram(b.build(s));
    eng.setMode(PlayMode::Live);
    run(2);
    eng.launchClip(9101);
    eng.play();
    expect(run(8) > 0.01f && eng.liveActive(1) == 9101, "a clip is launched");
    trackmodes::insertTrackAt(s, 0);
    eng.setProgram(b.build(s));
    expect(run(4) > 0.01f && eng.liveActive(2) == 9101 && eng.liveActive(1) == kNoId, "a track put above it: it plays on, on its own track");
    eng.stopLiveTrack(2);
    expect(run(600) == 0.0f && eng.liveActive(2) == kNoId, "and stops with that track");
  }

  // ---- long sounds ----
  {
    const std::string big = (dir / "big.wav").string();
    const int64_t frames = 6'000'000;
    writeWav(big, frames, 2, 77, 24, true);
    const int64_t before = gHeld.load(), need = frames * 2 * static_cast<int64_t>(sizeof(float));
    gPeak = before;
    SamplePtr s = loadSample(big);
    const int64_t most = gPeak.load() - before;
    check(s && most < need + need / 20, "a long WAV needs its own size to load, not twice that (" + std::to_string(most / 1000000) + " of " + std::to_string(need / 1000000) + " MB)");
    bool same = s && s->frames() == static_cast<size_t>(frames) && s->sampleRate == kRate && !s->mono() && s->fileChannels == 2;
    for (int64_t i = 0; same && i < frames; i += 997)
      for (int c = 0; c < 2; ++c) {
        const float want = static_cast<float>((i * 7 + c * 1000) % 8000 - 4000) / 32768.0f;
        same = i == 77 || (c ? s->right : s->left)[static_cast<size_t>(i)] == want;
      }
    expect(same, "with every sample as it was written");
    s.reset();
    for (int ch : {1, 2, 6}) {
      const std::string p = (dir / ("c" + std::to_string(ch) + ".wav")).string();
      writeWav(p, 200'000, ch, 150'000, 16);
      const SamplePtr a = loadSample(p);
      check(a && a->mono() && a->fileChannels == ch && a->frames() == 200'000 && a->left[150'000] == 0.5f, std::to_string(ch) + " channel(s) alike: one copy");
    }
    SampleLoadOptions fold;
    fold.foldSurround = true;
    const SamplePtr whole = loadSample((dir / "c6.wav").string(), fold);
    expect(whole && whole->frames() == 200'000 && whole->left[150'000] > 0.5f, "5.1 folded: the centre is in it");
    // cut off in the middle: what the reader made of it before
    fs::resize_file(big, 3'000'000);
    (void)loadSample(big);
    expect(true, "a file that breaks off is no crash");
  }
  std::error_code ec;
  fs::remove_all(dir, ec);
  return finish();
}
