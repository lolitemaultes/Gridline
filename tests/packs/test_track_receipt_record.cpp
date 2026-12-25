// Gridline - K-321 n: recordings keep the Track Receipt's trail.
// A mixer track that records its own output (post fader) while a clip plays a file through it: with
// the session's live pass bound to the playing engine (AudioEngine::setLiveTapPass), the take's file
// names exactly the seconds of the original it holds ("derive, then measure = measure the
// original"), also when the take starts before the clip (its leading part plays nothing). The
// audio thread allocates nothing with the pass bound; the pass is let go after two blocks. A take
// recorded without a live pass names nothing. Take flatten (TakeLanes) gives the comp the parts of
// its takes' trails. An audio log leaves no trail (coordinator 12-18, choice C): a Master log and an
// armed-input log are files of their own.
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <new>
#include "../../src/core/ReceiptHashes.h"
#include "../../src/core/ReceiptOrigin.h"
#include "../../src/engine/AudioEngine.h"
#include "../../src/engine/AudioLogger.h"
#include "../../src/engine/AudioRecord.h"
#include "../../src/engine/Program.h"
#include "../../src/engine/ProvenanceRender.h"
#include "../../src/engine/TakeLanes.h"
#include "../../src/packs/edison/edison.h"
#include "track_receipt_projects.h"

static std::atomic<size_t> g_allocs{0};
static std::atomic<bool> g_counting{false};
void* operator new(std::size_t n) {
  if (g_counting.load(std::memory_order_relaxed)) g_allocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (g_counting.load(std::memory_order_relaxed)) g_allocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace {

using namespace prj;
namespace ed = gl::packs::edison;

void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }

HashCache& hashes() {
  static HashCache h("");
  return h;
}

struct Fig {
  double seconds = -1;
  Ranges used;
};
Fig figure(const Song& s) {
  PassOptions o;
  o.sampleRate = kRate;
  o.hashes = &hashes();
  const Report r = build(measure(s, o), savedFromJson(s.trackReceipt), "test");
  Fig f;
  if (const SongRow* row = songOf(r, kSongA)) {
    f.seconds = row->seconds;
    for (const Timeline& t : row->timelines)
      for (const Range& x : t.used) f.used.push_back(x);
    f.used = unite(f.used, 0.002);
  }
  return f;
}
Fig figureOfFile(const std::string& file) {
  SamplePtr sp = sampleCache().get(file);
  const double len = sp ? sp->seconds() : 0.0;
  Song s = base();
  addClip(s, audioChannel(s, file, "take"), 0.0, len, 0.0);
  return figure(s);
}
bool sameFig(const Fig& got, double seconds, const Ranges& used, const std::string& what) {
  bool ok = std::fabs(got.seconds - seconds) <= 0.05 && got.used.size() == used.size();
  for (size_t i = 0; ok && i < used.size(); ++i) ok = std::fabs(got.used[i].a - used[i].a) <= 0.02 && std::fabs(got.used[i].b - used[i].b) <= 0.02;
  if (!ok) std::printf("  %s: want %.3f s [%s], got %.3f s [%s]\n", what.c_str(), seconds, rangesText(used).c_str(), got.seconds, rangesText(got.used).c_str());
  return ok;
}

// A song whose mixer track 1 plays `file` (2 .. 5 s of it, from song second `at`) and records its
// own output.
Song recordingSong(const std::string& file, double at) {
  Song s = base();
  const ObjectId c = audioChannel(s, file, "clip");
  chan(s, c).mixerTrack = s.mixer[1].id;
  addClip(s, c, 2.0, 5.0, at);
  s.mixer[1].input = -1;
  s.mixer[1].armed = true;
  s.mixer[1].recPoint = static_cast<uint8_t>(RecordPoint::PostFader);
  return s;
}

struct Take {
  std::string path;
  size_t allocs = 0;
  bool released = false;
};
// Records `seconds` of the song from its start, with a live pass when `live`; commits the take.
Take record(const Song& song, double seconds, const std::string& dir, bool live) {
  Take out;
  ProgramBuilder builder;
  builder.setSampleRate(kRate);
  AudioEngine eng(kRate);
  eng.setInputChannels(2);
  eng.setMode(PlayMode::Song);
  eng.setLooping(false);
  const std::shared_ptr<const Program> prog = builder.build(song);
  eng.setProgram(prog);
  prov::Options po = prov::liveRecordingOptions();  // the app's recording uses the same (AudioRecordUi)
  po.hashes = &hashes();
  auto rec = std::make_shared<prov::Recorder>(song, po);
  if (live) eng.setLiveTapPass(rec->pass(), rec);
  AudioRecorder ar;
  ar.begin();
  std::vector<float> L(256), R(256);
  const auto run = [&](int64_t frames, bool count) {
    for (int64_t done = 0; done < frames; done += 256) {
      if (count) g_counting.store(true);
      eng.process(L.data(), R.data(), 256);
      if (count) g_counting.store(false);
      ar.pump(eng, ringsOf(*prog));
      eng.collectGarbage();
    }
  };
  eng.setRecording(true);
  eng.play();
  run(static_cast<int64_t>(0.5 * kRate), false);  // (warm up)
  g_allocs.store(0);
  run(static_cast<int64_t>((seconds - 0.5) * kRate), true);
  out.allocs = g_allocs.load();
  eng.setRecording(false);
  eng.stop();
  run(4096, false);
  const uint64_t done = live ? eng.setLiveTapPass(nullptr, nullptr) : 0;
  run(512, false);
  out.released = !live || eng.liveTapDone(done);
  std::vector<RecordedTake> takes = ar.release();
  if (takes.empty()) return out;
  Song s = song;
  TakeCommitOptions o;
  o.dir = dir;
  o.sampleRate = kRate;
  o.trail = live ? rec.get() : nullptr;
  const TakeCommitResult r = commitTakes(s, takes, o);
  if (!r.files.empty()) out.path = r.files.front();
  return out;
}

void testRecording(const std::string& dir) {
  const std::string master = writeFile(dir, nameA("Master"));
  {  // the clip from song second 1: the take holds 2 .. 5 s of the file
    const Take t = record(recordingSong(master, 1.0), 6.0, dir + "/a", true);
    check(!t.path.empty(), "record: a take was written");
    check(t.released, "record: the live pass is let go after two blocks");
    check(t.allocs == 0, "record: the audio thread allocates nothing with the live pass bound (" + std::to_string(t.allocs) + ")");
    OriginV2 o;
    check(receipt::readOriginV2(t.path, o) && o.version >= 2 && o.complete, "record: the take has an exact trail beside it");
    check(sameFig(figureOfFile(t.path), 3.0, Ranges{{2, 5}}, "record"), "record: derive, then measure = measure the original");
    // where in the take: the clip starts 1 s into it
    bool at1 = false;
    for (const SourceMap& m : o.maps)
      for (const Seg& g : receipt::expand(m)) at1 = at1 || (std::fabs(g[0] - 1.0) < 0.01 && std::fabs(g[2] - 2.0) < 0.01);
    check(at1, "record: the original's second 2 sits 1 s into the take");
  }
  {  // without a live pass: no trail (the take counts as a file of its own)
    const Take t = record(recordingSong(master, 1.0), 6.0, dir + "/b", false);
    OriginV2 o;
    check(!t.path.empty() && !receipt::readOriginV2(t.path, o), "record: no live pass, no trail");
  }
}

void testFlatten(const std::string& dir) {
  const std::string master = writeFile(dir, nameA("Master"));
  // two takes made from the master (their own trails: 0 .. 4 s and 4 .. 8 s of it)
  ed::Content c;
  ed::loadContent(master, c);
  const auto part = [&](double a, double b, const std::string& stem) {
    ed::Content p = ed::cropTo(c, {static_cast<int64_t>(a * kRate), static_cast<int64_t>(b * kRate)});
    ed::setProv(p, ed::sliceProv(c, {static_cast<int64_t>(a * kRate), static_cast<int64_t>(b * kRate)}));
    const std::string path = dir + "/" + nameA(stem);
    ed::writeWavFile(path, p, 24);
    return path;
  };
  const std::string t1 = part(0, 4, "Take1"), t2 = part(4, 8, "Take2");
  Song s = base();
  const ObjectId c1 = audioChannel(s, t1, "Vox take 1"), c2 = audioChannel(s, t2, "Vox take 2");
  const ObjectId k1 = addClip(s, c1, 0.0, 2.0, 0.0), k2 = addClip(s, c2, 2.0, 4.0, 2.0);
  const ObjectId group = s.allocateId();
  for (Clip& k : s.playlist)
    if (k.id == k1 || k.id == k2) k.takeGroup = group;
  std::string err;
  const ObjectId flat = gl::takes::flatten(s, group, dir + "/comp", &err);
  check(flat != kNoId, "flatten: the comp is made (" + err + ")");
  const Clip* fc = s.clip(flat);
  const Channel* ch = fc ? s.channel(fc->source) : nullptr;
  const std::string comp = ch ? ch->plugin.data : "";
  // the comp plays 0 .. 2 s of take 1 (master 0 .. 2) and 2 .. 4 s of take 2 (master 6 .. 8)
  check(sameFig(figureOfFile(comp), 4.0, Ranges{{0, 2.005}, {5.995, 8}}, "flatten"), "flatten: the comp names the takes' seconds of the original");
}

void testAudioLog(const std::string& dir) {
  for (const AudioLogger::Source src : {AudioLogger::Source::Master, AudioLogger::Source::ArmedInputs}) {
    AudioLogger lg(kRate, 10.0, src);
    std::vector<float> L(4800, 0.25f), R(4800, -0.25f);
    for (int i = 0; i < 10; ++i) lg.write(L.data(), R.data(), 4800);
    const bool master = src == AudioLogger::Source::Master;
    std::string err;
    const std::string path = lg.saveFile(0.5, dir, master ? "Audio log master" : "Audio log inputs", &err);
    SamplePtr sp = path.empty() ? nullptr : sampleCache().get(path);
    OriginV2 o;
    check(sp && std::fabs(sp->seconds() - 0.5) < 0.01, std::string("audio log: ") + (master ? "a Master" : "an armed-input") + " log is saved (" + err + ")");
    check(!receipt::readOriginV2(path, o), std::string("audio log: ") + (master ? "a Master" : "an armed-input") + " log has no trail");
  }
}

}  // namespace

int main() {
  const std::string dir = (fs::temp_directory_path() / "gl_k321n_record").string();
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  testRecording(dir + "/rec");
  testFlatten(dir + "/flat");
  testAudioLog(dir + "/log");
  fs::remove_all(dir, ec);
  return finish();
}
