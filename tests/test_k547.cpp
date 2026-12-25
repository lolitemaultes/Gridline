// Gridline - K-547: what freezing, hibernating and rendering do with installed plugins (a tester on an
// 8 GB Mac with 16 live sampler instruments: rendering kept them loaded).
//
//   unload  U-1 hibernating four channels of a plugin that holds 64 MB each (every page written)
//               destroys their instances (live count to 0, in Gridline and in the plugin) and gives the
//               memory back (Linux: RSS); U-2 the same for freezing them; U-3 waking or unfreezing
//               makes the instances again with their state byte-equal; U-4 in their own process too.
//   each    E-1 selected rack rows rendered one each into audio clips, one undo step (K-547 a).
//   batch   B-1 mixer tracks rendered one each (a2): each the Export window's stem of that track, sample for
//               sample; placed as audio clips at the song start, played where the track sent its sound,
//               the tracks muted when they are replaced; the master is left out; one undo step.
//           B-2 playlist tracks one each: each its clips' sound (the other tracks muted), from its first clip;
//               placed below it; an empty track is left out.
//   rendermem  RM-1 one row rendered: one instance more while it renders, none after, the memory back;
//               RM-2 mixer tracks rendered one each: the instruments that cannot be heard are not loaded a second
//               time (their live instances report no delay), the audio byte-equal to the render that loads them all;
//               RM-3 one that something still needs (it drives a link, or its delay is not known) is loaded.
//   rate    RT-1 a render made at 44.1, 48 or 192 kHz and played at any of them: the clip's length in the song is the
//               same, its hits lie on the grid and are heard there (to a sample), and at one rate it is the original.
//   label   L-1 a stereo file with identical sides is "stereo" (the inspector notes it); mono files "mono".
//   mono    M-1 a hosted instrument whose main output is one channel is reported (plugin report row,
//               health text, JSON, the render note's list); a stereo one and a built-in are not;
//               M-2 the same in its own process (K-547 c-ii).
//
// The heavy CLAP test plugin (tests/clap/HeavyPlugin.cpp) with GRIDLINE_HEAVY_ALLOC_MB.
#include <atomic>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <thread>
#include <vector>
#if defined(__linux__)
#include <unistd.h>
#include <fstream>
#endif
#if !defined(_WIN32)
#include <dlfcn.h>
#endif
#include "Check.h"
#include "clap/HeavyProbe.h"
#include "Hermetic.h"
#include "core/AudioBuffer.h"
#include "core/Document.h"
#include "core/I18n.h"
#include "core/Json.h"
#include "core/Platform.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Export.h"
#include "engine/Freeze.h"
#include "engine/Program.h"
#include "engine/Render.h"
#include "engine/Sample.h"
#include "engine/SourceRender.h"
#include "host/Dylib.h"
#include "host/HostedPlugins.h"
#include "host/PluginReport.h"
#include "host/PluginPrefs.h"
#include "host/PluginScan.h"
#include "host/sandbox/Sandbox.h"

#ifdef _WIN32
namespace {
int setenv(const char* n, const char* v, int) { return _putenv_s(n, v); }
int unsetenv(const char* n) { return _putenv_s(n, ""); }
}  // namespace
#endif

using namespace gl;

namespace {

constexpr double kSr = 48000;
const std::string kHeavySynth = "clap:org.gridline.heavy.synth";
constexpr int kMb = 64;
constexpr int kChannels = 4;

bool registerHeavy() {
  const host::Format* f = host::findFormat("clap");
  host::ScanResult r = f ? f->scanInProcess(GRIDLINE_CLAP_HEAVYPLUG) : host::ScanResult{};
  if (r.ok) host::registerScanResult(r);
  return r.ok;
}

GridlineHeavyProbe* heavyProbe() {
  static GridlineHeavyProbe* pr = [] {
#if defined(_WIN32)
    void* h = host::dl::open(GRIDLINE_CLAP_HEAVYPLUG, nullptr, true);
    void* f = h ? host::dl::sym(h, "gridline_heavy_probe") : nullptr;
    return f ? host::toFunction<GridlineHeavyProbe* (*)()>(f)() : nullptr;
#else
    void* h = dlopen(GRIDLINE_CLAP_HEAVYPLUG, RTLD_NOW);
    return h ? reinterpret_cast<GridlineHeavyProbe* (*)()>(dlsym(h, "gridline_heavy_probe"))() : nullptr;
#endif
  }();
  return pr;
}

// Resident memory of this process (MB); -1 where it is not read.
double rssMb() {
#if defined(__linux__)
  std::ifstream f("/proc/self/statm");
  long pages = 0, resident = 0;
  if (!(f >> pages >> resident)) return -1;
  return static_cast<double>(resident) * static_cast<double>(sysconf(_SC_PAGESIZE)) / (1024.0 * 1024.0);
#else
  return -1;
#endif
}

// Four channels of the heavy instrument, each with its own value of parameter 3 (its state tells them apart).
Song fourHeavy() {
  Document d(makeEmptySong());
  for (int k = 0; k < kChannels; ++k) d.addChannel("heavy " + std::to_string(k + 1), "gl.kick");
  Song s = d.song();
  for (int k = 0; k < kChannels; ++k) {
    s.channels[static_cast<size_t>(k)].plugin = defaultPluginState(kHeavySynth);
    s.channels[static_cast<size_t>(k)].plugin.params[3] = 0.1f + 0.2f * static_cast<float>(k);
  }
  return s;
}

// The engine playing `song` through `b`: the program is swapped in, the audio thread takes it, the old one
// is collected (as the app does after every build).
void play(AudioEngine& e, ProgramBuilder& b, const Song& song) {
  e.setProgram(b.build(song));
  std::vector<float> out(256);
  for (int k = 0; k < 4; ++k) e.processInterleaved(out.data(), 128);
  for (int k = 0; k < 4; ++k) {
    e.collectGarbage();
    e.processInterleaved(out.data(), 128);
  }
  e.collectGarbage();
}

void unloadCase(bool sandboxed) {
  const char* how = sandboxed ? " (in their own process)" : "";
  setenv("GRIDLINE_HEAVY_ALLOC_MB", std::to_string(kMb).c_str(), 1);
  registerHeavy();
  host::setRunInSandbox(kHeavySynth, sandboxed);
  GridlineHeavyProbe* pr = heavyProbe();
  for (const bool hibernate : {true, false}) {
    const char* what = hibernate ? "hibernating" : "freezing";
    Song s = fourHeavy();
    ProgramBuilder b;
    b.setSampleRate(kSr);
    AudioEngine e(kSr);
    e.setOffline(true);
    e.setThreads(1);
    const int live0 = host::liveHostedInstances();
    const int64_t plug0 = pr ? pr->live.load() : 0;
    const double rss0 = rssMb();
    play(e, b, s);
    const int live1 = host::liveHostedInstances();
    const int64_t plug1 = pr ? pr->live.load() : 0;
    const double rss1 = rssMb();
    // each instance's state into the song (the project keeps it while the plugin is unloaded)
    std::vector<std::string> before(kChannels);
    if (auto prog = b.build(s)) {
      for (int k = 0; k < kChannels; ++k)
        for (const auto& pc : prog->channels)
          if (pc.id == s.channels[static_cast<size_t>(k)].id && pc.rt && pc.rt->gen)
            if (host::HostedInstance* hi = host::hostedInstance(pc.rt->gen.get())) hi->captureState(before[static_cast<size_t>(k)]);
    }
    for (int k = 0; k < kChannels; ++k) s.channels[static_cast<size_t>(k)].plugin.data = before[static_cast<size_t>(k)];
    Song unloaded = s;
    for (auto& c : unloaded.channels) {
      if (hibernate) {
        c.hibernate = true;
      } else {
        c.freeze.render = defaultPluginState("gl.sampler");
        c.freeze.render.data = "k547-frozen.wav";  // (the plan needs a render; its audio is not played here)
        c.freeze.sampleRate = static_cast<int>(kSr);
      }
    }
    const freeze::Plan plan = freeze::makePlan(unloaded);
    play(e, b, freeze::playView(unloaded, plan));
    const int live2 = host::liveHostedInstances();
    const int64_t plug2 = pr ? pr->live.load() : 0;
    const double rss2 = rssMb();
    // awake / unfrozen: the instances again, each with its state
    play(e, b, s);
    const int live3 = host::liveHostedInstances();
    std::vector<std::string> after(kChannels);
    if (auto prog = b.build(s)) {
      for (int k = 0; k < kChannels; ++k)
        for (const auto& pc : prog->channels)
          if (pc.id == s.channels[static_cast<size_t>(k)].id && pc.rt && pc.rt->gen)
            if (host::HostedInstance* hi = host::hostedInstance(pc.rt->gen.get())) hi->captureState(after[static_cast<size_t>(k)]);
    }
    bool same = true, distinct = before[0] != before[1];
    for (int k = 0; k < kChannels; ++k) same = same && !before[static_cast<size_t>(k)].empty() && after[static_cast<size_t>(k)] == before[static_cast<size_t>(k)];
    char why[400];
    std::snprintf(why, sizeof why, "U-%d%s: %s %d channels of a %d MB plugin: hosted instances %d -> %d -> %d (plugin objects here %lld -> %lld)",
                  hibernate ? 1 : 2, how, what, kChannels, kMb, live1 - live0, live2 - live0, live3 - live0, static_cast<long long>(plug1 - plug0),
                  static_cast<long long>(plug2 - plug0));
    expect(live1 - live0 == kChannels && live2 - live0 == 0 && live3 - live0 == kChannels && (sandboxed || (plug1 - plug0 == kChannels && plug2 - plug0 == 0)), why);
    if (rss0 >= 0 && !sandboxed) {
      const double held = rss1 - rss0, back = rss1 - rss2;
      std::snprintf(why, sizeof why, "U-%d: memory: +%.0f MB while loaded, %.0f MB returned once %s (at least 90%% of %d MB)", hibernate ? 1 : 2, held, back,
                    hibernate ? "hibernating" : "frozen", kChannels * kMb);
      expect(back >= 0.9 * kChannels * kMb, why);
    }
    std::snprintf(why, sizeof why, "U-3%s: after %s, each of the %d instances comes back with its state byte-equal", how, what, kChannels);
    expect(same && distinct, why);
  }
  host::setRunInSandbox(kHeavySynth, false);
  unsetenv("GRIDLINE_HEAVY_ALLOC_MB");
  registerHeavy();
}


// L-1: what a sample is called. A stereo file whose two sides are identical (a rendered instrument that
// plays in the middle) is kept as one copy (J-30) but is a stereo file: "stereo", and the clip inspector
// adds "(both sides identical)". A one-channel file is "mono". The words in all six languages.
void labelCase() {
  const std::string dir = gl::test::hermeticTestEnv("k547");
  auto write = [&](const std::string& name, int ch, bool same) {
    AudioBuffer b(static_cast<size_t>(ch), 4800);
    for (size_t i = 0; i < b.frames; ++i) {
      const float v = 0.3f * static_cast<float>(std::sin(0.05 * static_cast<double>(i)));
      b.at(0, i) = v;
      if (ch > 1) b.at(1, i) = same ? v : -v;
    }
    const std::string path = dir + "/" + name;
    std::string err;
    writeWavFile(path, b, 44100, 24, {}, &err);
    return loadSample(path);
  };
  const SamplePtr dual = write("dual.wav", 2, true), wide = write("wide.wav", 2, false), one = write("one.wav", 1, true);
  const bool loaded = dual && wide && one;
  // (before K-547 the label read mono(): "mono" for the dual file)
  const char* was = dual && dual->mono() ? "mono" : "stereo";
  const char* now = dual && dual->monoFile() ? "mono" : "stereo";
  char why[240];
  std::snprintf(why, sizeof why, "L-1: a stereo file with identical sides is called \"%s\" (before: \"%s\"), kept as one copy (%d), and noted as both sides identical (%d)",
                now, was, dual && dual->mono() ? 1 : 0, dual && dual->identicalSides() ? 1 : 0);
  expect(loaded && !dual->monoFile() && dual->mono() && dual->identicalSides(), why);
  expect(loaded && !wide->monoFile() && !wide->mono() && !wide->identicalSides(), "L-1: a stereo file with different sides: \"stereo\", no note");
  expect(loaded && one->monoFile() && !one->identicalSides(), "L-1: a one-channel file: \"mono\", no note");
  Sample copy = dual ? *dual : Sample{};
  expect(loaded && copy.fileChannels == 2 && copy.identicalSides(), "L-1: a copy of the sample keeps what its file was");
  // the words through tr() in every language
  bool all = true;
  std::string seen;
  for (const char* lang : {"en", "de", "es", "fr", "ja", "pt_BR"}) {
    std::string err;
    const bool ok = i18n::setLanguage(lang, GRIDLINE_I18N_DIR, &err);
    const std::string st = i18n::tr("stereo"), mo = i18n::tr("mono"), id = i18n::tr("(both sides identical)");
    // ("mono" is the word itself in es, fr and pt_BR)
    const bool translated = std::string(lang) == "en" ? (st == "stereo" && mo == "mono" && id == "(both sides identical)")
                                                       : (st != "stereo" && id != "(both sides identical)" && !mo.empty());
    all = all && ok && translated;
    seen += std::string(lang) + ": " + st + " / " + mo + " / " + id + "; ";
  }
  i18n::setLanguage("en", GRIDLINE_I18N_DIR);
  std::printf("# %s\n", seen.c_str());
  expect(all, "L-1: \"stereo\", \"mono\" and \"(both sides identical)\" in all six languages");
}

// E-1: render each selected rack row to its own audio clip (the tester rendered 16 tracks one by one). Three
// rows of a pattern: one render each, placed in one song edit (one undo step), each the same audio as that
// row rendered on its own; a cancelled batch places nothing. (Before K-547 the rack menu rendered the
// selected rows into one mixed clip.)
void eachCase() {
  namespace sr = gl::srcrender;
  const std::string dir = gl::test::hermeticTestEnv("k547") + "/rendered";
  Document d(makeEmptySong());
  const Song& s0 = d.song();
  const ObjectId pat = s0.patterns[0].id;
  std::vector<ObjectId> rows;
  for (const char* t : {"gl.kick", "gl.clap", "gl.hat"}) {
    const ObjectId ch = d.addChannel(t, t);
    for (int st = 0; st < 16; st += 4) d.setStep(pat, ch, st + static_cast<int>(rows.size()), 110);
    rows.push_back(ch);
  }
  d.addClip(pat, 0, 0);
  const sr::Source all = sr::rowsSource(pat, rows);
  sr::Options o = sr::defaultOptions(all);
  o.sampleRate = 48000;
  // before: the rows as one source make one clip
  const sr::Output mixed = sr::render(d.song(), all, o);
  const std::vector<sr::Source> each = sr::eachRow(all);
  std::string err;
  bool cancelled = false;
  const std::vector<sr::Rendered> rs = sr::renderEach(d.song(), each, o, dir, &err, &cancelled);
  bool sameAsSolo = rs.size() == rows.size();
  for (size_t i = 0; sameAsSolo && i < rs.size(); ++i) {
    const sr::Output solo = sr::render(d.song(), sr::channelSource(pat, rows[i]), o);
    sameAsSolo = solo.audio.data == rs[i].out.audio.data && !rs[i].path.empty();
  }
  const size_t chans0 = d.song().channels.size(), clips0 = d.song().playlist.size();
  std::vector<sr::Placed> placed;
  d.editSong("render selected to audio", [&](Song& x) { placed = sr::placeEach(x, rs, sr::PlaceOptions{}); });
  const size_t chans1 = d.song().channels.size(), clips1 = d.song().playlist.size();
  bool allPlaced = placed.size() == rows.size();
  for (const auto& p : placed) allPlaced = allPlaced && p.error.empty() && p.channel != kNoId && p.clip != kNoId;
  d.undo();
  const bool undone = d.song().channels.size() == chans0 && d.song().playlist.size() == clips0;
  char why[300];
  std::snprintf(why, sizeof why, "E-1: %zu selected rows: %zu renders (before: 1 mixed render of %zu frames), %zu channels and %zu clips added, each the row's own render",
                rows.size(), rs.size(), mixed.audio.frames, chans1 - chans0, clips1 - clips0);
  expect(err.empty() && !cancelled && sameAsSolo && allPlaced && chans1 - chans0 == rows.size() && clips1 - clips0 == rows.size(), why);
  expect(undone, "E-1: one undo takes all of them back");
  std::atomic<bool> stop{true};
  sr::Options oc = o;
  oc.cancel = &stop;
  bool c2 = false;
  const std::vector<sr::Rendered> none = sr::renderEach(d.song(), each, oc, dir, nullptr, &c2);
  expect(none.empty() && c2, "E-1: a cancelled batch renders nothing to place");
}
// Three channels on inserts 1, 2 and 3 (insert 3 sends to insert 2, a bus); the pattern plays them on
// playlist track 0 from bar 1 and a hat-only pattern on track 2 from bar 3.
struct BatchSong {
  Document d{makeEmptySong()};
  ObjectId m1 = kNoId, m2 = kNoId, m3 = kNoId;
  Tick track2At = 0;
};
void batchSong(BatchSong& b) {
  Document& d = b.d;
  const ObjectId pat = d.song().patterns[0].id;
  std::vector<ObjectId> chans;
  for (const char* t : {"gl.kick", "gl.clap", "gl.hat"}) {
    const ObjectId ch = d.addChannel(t, t);
    for (int st = 0; st < 16; st += 4) d.setStep(pat, ch, st + static_cast<int>(chans.size()), 110);
    chans.push_back(ch);
  }
  d.addClip(pat, 0, 0);
  d.editSong("batch fixture", [&](Song& x) {
    if (x.mixer.size() < 4) return;
    b.m1 = x.mixer[1].id, b.m2 = x.mixer[2].id, b.m3 = x.mixer[3].id;
    for (size_t k = 0; k < 3; ++k) x.channel(chans[k])->mixerTrack = x.mixer[k + 1].id;
    x.mixer[3].sends.clear();
    Send sd;
    sd.to = b.m2;
    x.mixer[3].sends.push_back(sd);
    x.mixer[1].volume = 0.5f;  // (a fader the stem keeps)
    Pattern hp;
    hp.id = x.allocateId();
    hp.name = "Hats";
    for (int st = 0; st < 16; st += 2) {
      auto& v = hp.steps[chans[2]];
      if (v.size() < 16) v.resize(16, 0);
      v[static_cast<size_t>(st)] = 100;
    }
    x.patterns.push_back(hp);
    Clip c;
    c.id = x.allocateId();
    c.pattern = hp.id;
    c.track = 2;
    c.start = 2 * x.barTicks();
    c.length = x.barTicks();
    b.track2At = c.start;
    if (x.tracks.size() < 3) x.tracks.resize(3);
    x.playlist.push_back(c);
  });
}

void batchCase() {
  namespace sr = gl::srcrender;
  const std::string dir = gl::test::hermeticTestEnv("k547") + "/rendered";
  BatchSong b;
  batchSong(b);
  const Song& s = b.d.song();
  expect(b.m1 != kNoId, "B: the fixture has three inserts");
  if (b.m1 == kNoId) return;
  sr::Options o = sr::defaultOptions(sr::mixerTrackSource(b.m1));
  o.sampleRate = 48000;
  // B-1: mixer tracks (the master left out)
  const std::vector<sr::Source> ms = sr::eachMixerTrack(s, {b.m1, b.m2, s.masterId()});
  std::string err;
  bool cancelled = false;
  const std::vector<sr::Rendered> rs = sr::renderEach(s, ms, o, dir, &err, &cancelled);
  RenderJob songJob;
  songJob.sampleRate = 48000;
  songJob.arrangementOnly = true;
  std::vector<AudioBuffer> stems;
  renderStems(s, songJob, {b.m1, b.m2}, false, [&](const SplitPart&, RenderResult&& r) {
    stems.push_back(std::move(r.audio));
    return true;
  });
  bool same = rs.size() == 2 && stems.size() == 2;
  for (size_t i = 0; same && i < rs.size(); ++i) same = rs[i].out.audio.data == stems[i].data && rs[i].out.audio.frames > 0;
  char why[400];
  std::snprintf(why, sizeof why, "B-1: inserts 1 and 2 and the master, one each: %zu renders (the master left out), each the Export window's stem of its track sample for sample (%zu / %zu frames)%s%s",
                rs.size(), rs.empty() ? size_t(0) : rs[0].out.audio.frames, stems.empty() ? size_t(0) : stems[0].frames, err.empty() ? "" : ", error ", err.c_str());
  expect(err.empty() && !cancelled && same, why);
  const size_t clips0 = s.playlist.size();
  std::vector<sr::Placed> placed;
  sr::PlaceOptions po;
  po.muteSource = true;
  b.d.editSong("render mixer tracks to audio", [&](Song& x) { placed = sr::placeEach(x, rs, po); });
  const Song& s1 = b.d.song();
  bool atStart = placed.size() == 2, routed = placed.size() == 2;
  for (const auto& p : placed) {
    const Clip* c = s1.clip(p.clip);
    const Channel* ch = s1.channel(p.channel);
    atStart = atStart && c && c->start == 0 && c->kind == ClipKind::Audio;
    routed = routed && ch && ch->mixerTrack == s1.masterId();
  }
  const bool muted = s1.mixerTrack(b.m1)->muted && s1.mixerTrack(b.m2)->muted && !s1.mixerTrack(b.m3)->muted;
  expect(atStart && routed && s1.playlist.size() == clips0 + 2, "B-1: two audio clips at the song start, each playing to where its track sent its sound (the master)");
  expect(muted, "B-1: replaced: inserts 1 and 2 muted, insert 3 (feeding 2) left alone");
  {  // a bus send: insert 3's stem plays where insert 3 sends (insert 2)
    std::vector<sr::Rendered> r3 = sr::renderEach(s1, sr::eachMixerTrack(s1, {b.m3}), o, dir);
    Song t = s1;
    const std::vector<sr::Placed> p3 = r3.size() == 1 ? sr::placeEach(t, r3, sr::PlaceOptions{}) : std::vector<sr::Placed>{};
    const Channel* ch = p3.size() == 1 ? t.channel(p3[0].channel) : nullptr;
    expect(ch && ch->mixerTrack == b.m2, "B-1: a track that sends to a bus: its render plays into that bus (insert 2)");
  }
  b.d.undo();
  expect(b.d.song().playlist.size() == clips0 && !b.d.song().mixerTrack(b.m1)->muted, "B-1: one undo takes the clips back and unmutes the tracks");
  // B-2: playlist tracks (track 5 has nothing)
  const Song& s2 = b.d.song();
  const std::vector<sr::Source> ts = sr::eachPlaylistTrack(s2, {0, 2, 5});
  const std::vector<sr::Rendered> rt = sr::renderEach(s2, ts, o, dir, &err, &cancelled);
  bool own = ts.size() == 2 && rt.size() == 2;
  for (size_t i = 0; own && i < rt.size(); ++i) {
    Song y = s2;
    for (size_t t = 0; t < y.tracks.size(); ++t) y.tracks[t].muted = static_cast<int>(t) != ts[i].track;
    y = stemSong(y, y.masterId(), false);
    RenderJob j = songJob;
    j.scope = RenderScope::Range;
    j.start = rt[i].out.start;
    j.end = rt[i].out.start + rt[i].out.length;
    own = rt[i].out.audio.data == renderAudio(y, j).audio.data && rt[i].out.audio.frames > 0;
  }
  const bool starts = rt.size() == 2 && rt[0].out.start == 0 && rt[1].out.start == b.track2At;
  std::snprintf(why, sizeof why, "B-2: playlist tracks 1, 3 and 6 (empty), one each: %zu renders, each its clips' sound with the other tracks muted, from its first clip (%lld, %lld)",
                rt.size(), rt.empty() ? -1LL : static_cast<long long>(rt[0].out.start), rt.size() < 2 ? -1LL : static_cast<long long>(rt[1].out.start));
  expect(err.empty() && own && starts, why);
  std::vector<sr::Placed> pt;
  b.d.editSong("render playlist tracks to audio", [&](Song& x) { pt = sr::placeEach(x, rt, sr::PlaceOptions{}); });
  const Clip* c1 = pt.size() == 2 ? b.d.song().clip(pt[1].clip) : nullptr;
  expect(c1 && c1->start == b.track2At && c1->track > 2, "B-2: placed at its first clip, on a free track below it");
}

// RM: what a render itself loads and leaves behind (a tester on an 8 GB computer: "memory not freed after a
// render"). The song's own instances are live beside it, as in the app.
void renderMemCase() {
  namespace sr = gl::srcrender;
  setenv("GRIDLINE_HEAVY_ALLOC_MB", std::to_string(kMb).c_str(), 1);
  registerHeavy();
  const std::string dir = gl::test::hermeticTestEnv("k547") + "/rendermem";
  Song s = fourHeavy();
  const ObjectId pat = s.patterns[0].id;
  std::vector<ObjectId> inserts;
  std::set<ObjectId> all;
  if (s.mixer.size() < kChannels + 1) s.mixer.resize(kChannels + 1);
  for (int k = 0; k < kChannels; ++k) {
    Channel& c = s.channels[static_cast<size_t>(k)];
    c.mixerTrack = s.mixer[static_cast<size_t>(k) + 1].id;
    inserts.push_back(c.mixerTrack);
    all.insert(c.id);
    auto& v = s.patterns[0].steps[c.id];
    v.assign(16, 0);
    v[static_cast<size_t>(k)] = v[static_cast<size_t>(k) + 8] = 110;
  }
  Clip cl;
  cl.id = s.allocateId();
  cl.pattern = pat;
  cl.length = s.barTicks();
  if (s.tracks.empty()) s.tracks.resize(1);
  s.playlist.push_back(cl);
  ProgramBuilder b;
  b.setSampleRate(kSr);
  AudioEngine e(kSr);
  e.setOffline(true);
  e.setThreads(1);
  play(e, b, s);
  const int live0 = host::liveHostedInstances();
  int peak = 0;
  sr::Options o;
  o.sampleRate = static_cast<int>(kSr);
  o.progress = [&](double) { peak = std::max(peak, host::liveHostedInstances() - live0); };
  char why[400];
  {
    sr::Options oc = o;
    oc.through = sr::Through::ChannelFx;
    sr::render(s, sr::channelSource(pat, s.channels[0].id), oc);  // (first use: caches)
    const double rss0 = rssMb();
    peak = 0;
    for (int k = 0; k < 4; ++k) sr::render(s, sr::channelSource(pat, s.channels[0].id), oc);
    const double rss1 = rssMb();
    const int left = host::liveHostedInstances() - live0;
    std::snprintf(why, sizeof why, "RM-1: one row of %d rendered four times: at most %d instance more while it renders, %d left after, memory %+.0f MB (each instance holds %d MB)", kChannels, peak, left,
                  rss1 - rss0, kMb);
    expect(live0 == kChannels && peak == 1 && left == 0 && rss1 - rss0 < 0.5 * kMb, why);
  }
  o.through = sr::Through::Mixer;
  auto batch = [&](const Song& x, const std::set<ObjectId>& unloadable, std::vector<sr::Rendered>& rs) {
    sr::Options om = o;
    om.unloadSilent = unloadable;
    std::string err;
    peak = 0;
    rs = sr::renderEach(x, sr::eachMixerTrack(x, inserts), om, dir, &err);
    return peak;
  };
  std::vector<sr::Rendered> r0, r1, r2;
  const int peakAll = batch(s, {}, r0), peakOne = batch(s, all, r1);
  const int left = host::liveHostedInstances() - live0;
  bool same = r0.size() == inserts.size() && r1.size() == r0.size();
  double loud = 0;
  for (size_t i = 0; same && i < r0.size(); ++i) {
    same = r0[i].out.audio.data == r1[i].out.audio.data;
    for (float x : r1[i].out.audio.data) loud = std::max(loud, static_cast<double>(std::fabs(x)));
  }
  std::snprintf(why, sizeof why, "RM-2: %zu mixer tracks one each: %d instances more at a time (loading them all: %d), %d left after, the audio byte-equal (%s, peak %.3f)", inserts.size(), peakOne,
                peakAll, left, same ? "yes" : "no", loud);
  expect(peakAll == kChannels && peakOne == 1 && left == 0 && same && loud > 0.001, why);
  {
    Song x = s;  // channel 4 drives a link; channel 3's delay is not known (not in the set)
    ModLink l;
    l.sourceOwner = x.channels[3].id;
    l.owner = x.channels[0].id;
    x.modLinks.push_back(l);
    std::set<ObjectId> known = all;
    known.erase(x.channels[2].id);
    inserts.resize(1);  // (channel 1's track, the link's target)
    const int p = batch(x, known, r2);
    std::snprintf(why, sizeof why, "RM-3: channel 1's track, channel 4 driving a link into it and channel 3's delay not known: only channel 2 is left out, %d instances more (3)", p);
    expect(p == 3, why);
  }
  unsetenv("GRIDLINE_HEAVY_ALLOC_MB");
  registerHeavy();
}

// RT: a render at the sound device's rate, on any device. `made` x `plays`: the rate it was rendered at (a partner's
// device, in a shared song) and the rate it plays at. The clip has the same length in the song every time, its hits
// stay on the original's, and at one rate it is the original itself.
void rateCase() {
  namespace sr = gl::srcrender;
  const std::string dir = gl::test::hermeticTestEnv("k547") + "/rate";
  Document base(makeEmptySong());
  base.setParam(songParam(SongParam::Tempo), 150, false);  // (a step is 0.1 s: a whole number of samples at every rate)
  const ObjectId pat = base.song().patterns[0].id;
  const ObjectId ch = base.addChannel("k", "gl.kick");
  for (int st : {0, 8}) base.setStep(pat, ch, st, 110);
  base.addClip(pat, 0, base.song().barTicks());
  auto live = [](const Song& s, int rate) {
    ProgramBuilder b;
    b.setSampleRate(rate);
    AudioEngine e(rate);
    e.setOffline(true);
    e.setThreads(1);
    e.setMode(PlayMode::Song);
    e.setProgram(b.build(s));
    e.play();
    std::vector<float> out(static_cast<size_t>(rate) * 2 * 4), one;
    for (size_t at = 0; at + 512 <= out.size(); at += 512) e.processInterleaved(out.data() + at, 256);
    for (size_t i = 0; i < out.size(); i += 2) one.push_back(out[i]);
    return one;
  };
  Tick length = -1;
  for (int made : {44100, 48000, 192000})
    for (int plays : {44100, 48000, 192000}) {
      Document d(base.song());
      const sr::Source src = sr::channelSource(pat, ch);
      sr::Options o = sr::defaultOptions(src);
      o.sampleRate = made;
      const sr::Output out = sr::render(d.song(), src, o);
      const std::string path = sr::writeRender(out, dir);
      sr::Placed p;
      sr::PlaceOptions po;
      po.muteSource = true;
      d.editSong("render to audio", [&](Song& x) { p = sr::place(x, src, out, path, po); });
      const Clip* c = d.song().clip(p.clip);
      if (length < 0 && c) length = c->length;
      const std::vector<float> was = live(base.song(), plays), is = live(d.song(), plays);
      // The kick's own wave differs a little from rate to rate, so a render is held against its own file: its hits lie
      // on the grid (0 and 0.8 s), and it is heard where the file has it, the clip starting at 1.6 s (the shift in time
      // that leaves the least difference). At one rate it is the original.
      const bool grid = out.hits.size() == 2 && out.hits[0].frame == 0 && out.hits[1].frame == made * 4 / 5;
      double peak = 0, most = 0, best = 1e30, off = 1;
      for (size_t i = 0; i < static_cast<size_t>(3.2 * plays); ++i) {
        peak = std::max(peak, static_cast<double>(std::fabs(was[i])));
        most = std::max(most, std::fabs(static_cast<double>(was[i]) - static_cast<double>(is[i])));
      }
      for (int us = -300; us <= 300; us += 5) {
        double sum = 0;
        for (double t = 0.002; t < 1.5; t += 1.0 / 8000) {
          const double at = std::round((1.6 + t) * plays), in = (at / plays - 1.6 - us * 1e-6) * made;
          const size_t k = static_cast<size_t>(in);
          const double fr = in - static_cast<double>(k), x = out.audio.at(0, k) * (1 - fr) + out.audio.at(0, k + 1) * fr;
          sum += (x - static_cast<double>(is[static_cast<size_t>(at)])) * (x - static_cast<double>(is[static_cast<size_t>(at)]));
        }
        if (sum < best) best = sum, off = us * 1e-6;
      }
      const double sample = 1.0 / std::min(made, plays);
      char why[300];
      std::snprintf(why, sizeof why, "RT-1: rendered at %d Hz, played at %d: the clip is %ld ticks (%ld), heard %.0f us off its place (one sample: %.1f)%s%s", made, plays,
                    c ? static_cast<long>(c->length) : -1L, static_cast<long>(length), off * 1e6, sample * 1e6, grid ? "" : ", hits off the grid",
                    made != plays ? "" : most < 1e-4 ? ", the same sound" : ", but not the same sound");
      expect(c && c->length == length && c->start == base.song().barTicks() && peak > 0.05 && grid && std::fabs(off) <= sample * 1.001 && (made != plays || most < 1e-4), why);
    }
}

void monoCase(bool sandboxed) {
  namespace rp = gl::host::report;
  const char* how = sandboxed ? " (in its own process)" : "";
  for (const bool mono : {true, false}) {
    if (mono) setenv("GRIDLINE_HEAVY_MONO_OUT", "1", 1);
    else unsetenv("GRIDLINE_HEAVY_MONO_OUT");
    registerHeavy();
    host::setRunInSandbox(kHeavySynth, sandboxed);
    Document d(makeEmptySong());
    const ObjectId heavy = d.addChannel("Pad", "gl.kick");
    const ObjectId kick = d.addChannel("Kick", "gl.kick");
    Song s = d.song();
    s.channel(heavy)->plugin = defaultPluginState(kHeavySynth);
    ProgramBuilder b;
    b.setSampleRate(kSr);
    AudioEngine e(kSr);
    e.setOffline(true);
    play(e, b, s);
    const auto& prog = e.program();
    rp::Report r = prog ? rp::collect(s, *prog, kSr) : rp::Report{};
    const rp::Row* hr = nullptr;
    const rp::Row* kr = nullptr;
    for (const rp::Row& x : r.rows) {
      if (x.channel == heavy) hr = &x;
      if (x.channel == kick) kr = &x;
    }
    const std::string health = hr ? rp::healthText(*hr) : "";
    const std::string json = jsonCompact(rp::toJson(r));
    const std::vector<std::string> names = prog ? rp::monoInstruments(s, *prog, {heavy, kick}) : std::vector<std::string>{};
    char why[400];
    if (mono) {
      std::snprintf(why, sizeof why, "M-%d: an instrument with a one-channel output%s: row outChannels %d, health '%s', render note lists %zu", sandboxed ? 2 : 1, how,
                    hr ? hr->outChannels : -1, health.c_str(), names.size());
      expect(hr && hr->hosted && hr->outChannels == 1 && hr->monoOutput() && health.find("ono") != std::string::npos &&
                 json.find("\"outputChannels\":1") != std::string::npos && names.size() == 1 && names[0] == "Pad",
             why);
      expect(kr && !kr->monoOutput() && rp::healthText(*kr).empty(), sandboxed ? "M-2: a built-in instrument next to it is not reported" : "M-1: a built-in instrument next to it is not reported");
    } else {
      std::snprintf(why, sizeof why, "M-%d: the same instrument with a stereo output%s: outChannels %d, not reported", sandboxed ? 2 : 1, how, hr ? hr->outChannels : -1);
      expect(hr && hr->outChannels == 2 && !hr->monoOutput() && health.empty() && names.empty(), why);
    }
  }
  unsetenv("GRIDLINE_HEAVY_MONO_OUT");
  host::setRunInSandbox(kHeavySynth, false);
  registerHeavy();
}
}  // namespace

int main(int argc, char** argv) {
  gl::test::hermeticTestEnv("k547");
  host::setChildExecutable(GRIDLINE_CLI_EXE);
  expect(registerHeavy(), "the heavy CLAP test plugin registers");
  const std::string part = argc > 1 ? argv[1] : "all";
  if (part == "label" || part == "all") labelCase();
  if (part == "each" || part == "all") eachCase();
  if (part == "batch" || part == "all") batchCase();
  if (part == "rendermem" || part == "all") renderMemCase();
  if (part == "rate" || part == "all") rateCase();
  if (part == "mono" || part == "all") {
    monoCase(false);
    monoCase(true);
  }
  if (part == "unload" || part == "all") {
    unloadCase(false);
    unloadCase(true);
  }
  return finish();
}
