// Gridline — K-465: ARA 2 against a real, installed ARA plug-in (Celemony Melodyne 5: VST3, and the Audio
// Unit on macOS), when one is installed on this computer. Skips (exit 77) when it is not: CI covers ARA
// with the ARA SDK's test plug-in (test_k91_ara.cpp). Only the bundle named by GL_ARA_REAL_VST3 (default:
// the standard Melodyne location) is loaded, through a symlink in this run's scratch folder, and the Audio
// Unit named by GL_ARA_REAL_AU (default: Melodyne's component key). No other plug-in is scanned or loaded.
//
// Every fixture is generated here (a synthetic sung phrase, tests/packs/scribe_synth.h); nothing the
// plug-in writes is kept: its archives live in this run's scratch folder, which goes at the end.
//
//   gridline_tests_k465_ara_real                          the checks
//   gridline_tests_k465_ara_real --write-voice <wav> <s>  the phrase as a stereo 48 kHz file (app checks)
//   gridline_tests_k465_ara_real --check-edit <vst3|au> <before.gridline.json> <edited.gridline.json>
//       a real edit made in the plug-in's window (the app's edit run): heard, pitch moved, export, reopen,
//       undo / redo, collab, Print and Remove
//   gridline_tests_k465_ara_real --write-cache <cache.json> <plugin folder>
//       scans the real plug-in through a symlink made in <plugin folder> into a plugin cache that holds only
//       it (app checks: the app then knows that one plug-in and scans nothing)
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "collab/CollabSim.h"  // tests/collab
#include "core/Automation.h"
#include "core/Document.h"
#include "core/Harmony.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "core/Project.h"
#include "core/Song.h"
#include "engine/ClipRender.h"
#include "engine/ClipSource.h"
#include "engine/Render.h"
#include "host/HostedPlugins.h"
#include "host/PluginScan.h"
#include "host/ara/AraHost.h"
#include "host/ara/AraSession.h"
#include "engine/pitch/MelodicAnalysis.h"
#include "packs/edison/edison.h"
#include "packs/scribe_synth.h"

using namespace gl;
using namespace gl::host;
namespace ara = gl::host::ara;
namespace fs = std::filesystem;

namespace {

constexpr double kRate = 48000;
constexpr int kBlock = 512;
std::string gDir;

double nowSec() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string realVst3() {
  const char* e = std::getenv("GL_ARA_REAL_VST3");
  return e && *e ? e : "/Library/Audio/Plug-Ins/VST3/Melodyne.vst3";
}
[[maybe_unused]] std::string realAu() {
  const char* e = std::getenv("GL_ARA_REAL_AU");
  return e && *e ? e : "aumf/MPLG/CLMY";
}

// Labels that outlive the call (expect keeps the pointer only for the line it prints).
const char* L(const std::string& s) {
  static std::string keep[128];
  static int n = 0;
  std::string& v = keep[n++ % 128];
  v = s;
  return v.c_str();
}

// ---------------------------------------------------------------- fixtures

scribe_synth::Voice sing(double seconds, uint64_t seed) {
  scribe_synth::Opts o;
  o.seed = seed;
  o.seconds = seconds;
  o.sr = kRate;
  return scribe_synth::sing(o);
}

std::string writeVoice(const std::string& path, double seconds, uint64_t seed) {
  namespace ed = gl::packs::edison;
  const scribe_synth::Voice v = sing(seconds, seed);
  ed::Audio a = ed::makeAudio(static_cast<int>(kRate), 2, static_cast<int64_t>(v.x.size()));
  for (size_t i = 0; i < v.x.size(); ++i) {
    a.L[i] = v.x[i];
    a.R[i] = v.x[i] * 0.8f;
  }
  fs::create_directories(fs::path(path).parent_path());
  ed::writeWavFile(path, ed::makeContent(a), 32);
  return path;
}

struct Fixture {
  Song s;
  ObjectId chan = kNoId, a = kNoId, b = kNoId;
};

// A sampler channel playing the phrase; clip a (track 1, bar 2, gain, pan, fades) and clip b (track 2,
// the same audio from 1 s) at bar 6; a key and chords on the harmony lanes.
Fixture fixture(const std::string& wav) {
  Fixture f;
  Song& s = f.s;
  s = makeEmptySong();
  s.tempo = 120;
  Channel smp;
  smp.id = s.allocateId();
  smp.name = "Voice";
  smp.plugin = defaultPluginState("gl.sampler");
  smp.plugin.data = wav;
  smp.mixerTrack = s.masterId();
  s.channels.push_back(smp);
  f.chan = smp.id;
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Audio;
  c.source = smp.id;
  c.track = 1;
  c.start = s.barTicks();
  c.length = 8 * s.beatTicks();  // 4 s at 120 BPM
  c.audioStart = 0.25;
  c.gain = 0.7f;
  c.pan = -0.3f;
  c.fadeIn = 0.05;
  c.fadeOut = 0.1;
  s.playlist.push_back(c);
  f.a = c.id;
  Clip o = c;
  o.id = s.allocateId();
  o.track = 2;
  o.start = 5 * s.barTicks();
  o.length = 4 * s.beatTicks();
  o.audioStart = 1.0;
  o.gain = 1.0f;
  o.pan = 0.2f;
  o.fadeIn = o.fadeOut = 0;
  s.playlist.push_back(o);
  f.b = o.id;
  const Tick bar = s.barTicks();
  harmony::typeChords(s.harmony, s, 0, bar, "C Am F G");
  harmony::setKey(s.harmony, s, 0, 0, 1);
  return f;
}

RenderResult renderSong(const Song& s, int sr = static_cast<int>(kRate)) {
  RenderJob j;
  j.sampleRate = sr;
  j.scope = RenderScope::Range;
  j.start = 0;
  j.end = 8 * s.barTicks();
  j.tail = TailMode::Cut;
  return renderAudio(s, j);
}

double maxDiff(const RenderResult& a, const RenderResult& b, double* peak = nullptr) {
  if (a.audio.frames != b.audio.frames || a.audio.channels != b.audio.channels) return 1e9;
  double d = 0, pk = 0;
  for (size_t i = 0; i < a.audio.data.size(); ++i) {
    d = std::max(d, static_cast<double>(std::fabs(a.audio.data[i] - b.audio.data[i])));
    pk = std::max(pk, static_cast<double>(std::fabs(a.audio.data[i])));
  }
  if (peak) *peak = pk;
  return d;
}

// Where two renders differ most (seconds, left channel), and their relative rms difference.
double relDiff(const RenderResult& a, const RenderResult& b, double* at = nullptr) {
  if (a.audio.frames != b.audio.frames) return 1e9;
  double e = 0, s = 0, w = 0;
  size_t wi = 0;
  for (size_t i = 0; i < a.audio.frames; ++i) {
    const double d = a.audio.data[i] - b.audio.data[i];
    e += d * d, s += static_cast<double>(b.audio.data[i]) * b.audio.data[i];
    if (std::fabs(d) > w) w = std::fabs(d), wi = i;
  }
  if (at) *at = static_cast<double>(wi) / kRate;
  return s > 0 ? std::sqrt(e / s) : 0;
}

std::string hashOf(const RenderResult& r) {
  uint64_t h = 1469598103934665603ull;
  for (float v : r.audio.data) {
    const auto q = static_cast<int32_t>(std::lround(static_cast<double>(v) * 8388608.0));  // 24-bit steps
    const auto* b = reinterpret_cast<const unsigned char*>(&q);
    for (size_t k = 0; k < sizeof q; ++k) h = (h ^ b[k]) * 1099511628211ull;
  }
  char t[20];
  std::snprintf(t, sizeof t, "%016llx", static_cast<unsigned long long>(h));
  return t;
}

// The session's per-frame work until `done` (or `seconds`), archives into the song.
int gUpdates = 0, gSettling = 0;  // archive updates handed out, of them the plug-in's own analysis
template <typename Pred>
bool pump(ara::Session& se, Song& s, double& now, Pred done, double seconds = 20) {
  const double until = nowSec() + seconds;
  while (nowSec() < until) {
    for (auto& u : se.update(s, now))
      for (auto& d : s.ara)
        if (d.type == u.type) d.archive = u.archive, ++gUpdates, gSettling += u.settling ? 1 : 0;
    now += 0.05;
    if (done()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return false;
}

Clip* clipOf(Song& s, ObjectId id) {
  for (auto& c : s.playlist)
    if (c.id == id) return &c;
  return nullptr;
}

// Renders `seconds` of a clip renderer from song time `from`, as the engine's blocks would.
std::vector<float> renderExternal(ExternalClipRenderer& r, double from, double seconds, int block = kBlock, double sr = kRate) {
  const int total = static_cast<int>(seconds * sr);
  std::vector<float> L(static_cast<size_t>(total), 0.f), R(static_cast<size_t>(total), 0.f);
  for (int at = 0; at < total; at += block) {
    const int n = std::min(block, total - at);
    const double sec = from + at / sr;
    r.render(n, sec, 120, sec * 2, 4, 4, true, false, nullptr, &L[static_cast<size_t>(at)], &R[static_cast<size_t>(at)]);
  }
  std::vector<float> out(L);
  out.insert(out.end(), R.begin(), R.end());
  return out;
}

double vecDiff(const std::vector<float>& a, const std::vector<float>& b, double* peak = nullptr) {
  if (a.size() != b.size()) return 1e9;
  double d = 0, pk = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    d = std::max(d, static_cast<double>(std::fabs(a[i] - b[i])));
    pk = std::max(pk, static_cast<double>(std::fabs(a[i])));
  }
  if (peak) *peak = pk;
  return d;
}

// The lag (frames, |lag| <= maxLag) at which b best matches a (first channel half of each vector).
int bestLag(const std::vector<float>& a, const std::vector<float>& b, int maxLag) {
  const size_t n = std::min(a.size(), b.size()) / 2;
  double best = -1e30;
  int at = 0;
  for (int lag = -maxLag; lag <= maxLag; ++lag) {
    double c = 0;
    for (size_t i = static_cast<size_t>(maxLag); i + static_cast<size_t>(maxLag) < n; ++i)
      c += static_cast<double>(a[i]) * b[static_cast<size_t>(static_cast<int64_t>(i) + lag)];
    if (c > best) best = c, at = lag;
  }
  return at;
}

// ---------------------------------------------------------------- the checks

struct Real {
  std::string format, entry, name;
  std::shared_ptr<const HostedClass> cls;
};

// 1. Scan and detection: the bundle (or component) is scanned on its own and flagged as ARA capable.
bool detect(Real& r) {
  const Format* fmt = findFormat(r.format);
  expect(fmt != nullptr, L(r.name + ": the format is hosted here"));
  if (!fmt) return false;
  const double t0 = nowSec();
  ScanResult scan = fmt->scanInProcess(r.entry);
  std::printf("# %s: scan %.2f s ok %d classes %zu %s\n", r.name.c_str(), nowSec() - t0, scan.ok, scan.classes.size(), scan.error.c_str());
  expect(scan.ok && scan.classes.size() == 1, L(r.name + ": the scan lists the plug-in"));
  if (scan.classes.empty()) return false;
  expect(scan.classes[0].ara, L(r.name + ": the scan flags it as ARA capable"));
  registerScanResult(scan);
  for (auto& c : ara::araClasses())
    if (c->format == r.format && c->uid == scan.classes[0].uid) r.cls = c;
  expect(r.cls != nullptr, L(r.name + ": it is listed among the ARA plug-ins (the clip menu's Edit in ARA plug-in)"));
  if (!r.cls) return false;
  expect(ara::classBlocker(r.cls->type).empty(), L(r.name + ": it can host ARA documents here (in process)"));
  return true;
}

// 2. The ARA host as the plug-in sees it, below the session: factory, document, analysis, content.
void hostLevel(const Real& r, const SamplePtr& voice, const std::vector<scribe_synth::TNote>& truth) {
  std::string err;
  auto b = createBackend(r.format, r.entry, r.cls->uid, &err);
  expect(b != nullptr, L(r.name + ": an instance"));
  if (!b) return;
  const ara::FactoryInfo fi = ara::describeFactory(b->araFactory());
  std::printf("# %s: factory %s, %s %s, ARA generations %d..%d, stretch %d, archive id %s\n", r.name.c_str(), fi.factoryId.c_str(),
              fi.manufacturer.c_str(), fi.version.c_str(), fi.lowestGeneration, fi.highestGeneration, fi.timestretch, fi.documentArchiveId.c_str());
  expect(fi.highestGeneration >= 4 && fi.timestretch, L(r.name + ": an ARA 2 factory that can stretch time"));
  auto doc = ara::Document::create(b->araFactory(), "K-465", &err);
  expect(doc && doc->factory().usedGeneration >= 4, L(r.name + ": a document controller at ARA 2.0 final or newer"));
  if (!doc) return;
  ara::Model m;
  m.documentName = "K-465";
  m.context.name = "Song";
  m.context.tempo = {{0, 0}, {0.5, 1}};
  m.context.bars.assign(1, decltype(m.context.bars)::value_type{3, 4, 0});
  ara::KeySignature k;
  k.root = -1;  // F
  for (int i : {0, 2, 4, 5, 7, 9, 11}) k.intervals[static_cast<size_t>(i)] = true;
  k.name = "F major";
  m.context.keys = {k};
  m.context.hasChords = true;
  ara::ChordEvent ch;
  ch.root = ch.bass = -1;
  for (int i : {0, 4, 7}) ch.intervals[static_cast<size_t>(i)] = true;
  ch.name = "F";
  m.context.chords = {ch};
  m.sequences = {{"track-1", "Track 1", 0, 0x3366CC}};
  m.sources = {{"src-1", "Voice", voice}};
  m.modifications = {{"mod-1", "src-1", "Voice", ""}};
  ara::RegionDesc rg;
  rg.id = "reg-1";
  rg.modification = "mod-1";
  rg.sequence = "track-1";
  rg.playStart = 1.0;
  rg.playDuration = rg.modDuration = static_cast<double>(voice->frames()) / kRate;
  m.regions = {rg};
  expect(doc->sync(m), L(r.name + ": the model (context, track, source, modification, region) in one edit cycle"));
  auto inst = doc->bind(std::move(b), ara::Instance::kPlaybackRenderer | ara::Instance::kEditorRenderer, &err);
  expect(inst && inst->prepare(kRate, kBlock) && inst->setRegions({"reg-1"}), L(r.name + ": a bound playback renderer takes the region"));
  if (!inst) return;
  std::printf("# %s: latency %d frames\n", r.name.c_str(), inst->latency());
  doc->requestAnalysis("src-1", {10, 20, 21, 31, 42, 45});
  const double t0 = nowSec();
  bool done = false;
  while (nowSec() - t0 < 60 && !done) {
    doc->idle();
    const auto st = doc->sourceStatus("src-1");
    done = st.known && !st.analysing && st.progress >= 1.0f;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  std::printf("# %s: analysis complete after %.2f s\n", r.name.c_str(), nowSec() - t0);
  expect(done, L(r.name + ": the plug-in analyses the source (progress reaches completion)"));
  const int64_t frames = static_cast<int64_t>(voice->frames());
  std::printf("# %s: frames read %lld of %lld; context readers: tempo %d bars %d keys %d chords %d\n", r.name.c_str(),
              static_cast<long long>(doc->framesRead("src-1")), static_cast<long long>(frames), doc->contextReads(20), doc->contextReads(21),
              doc->contextReads(42), doc->contextReads(45));
  expect(doc->framesRead("src-1") >= frames, L(r.name + ": it read the whole source through Gridline's audio reader"));
  expect(doc->contextReads(20) > 0 && doc->contextReads(21) > 0, L(r.name + ": it read the song's tempo map and bar signatures"));
  // What it detected, through its content readers (every scope and type it lists).
  using Sc = ara::Document::Scope;
  int offered = 0;
  for (Sc sc : {Sc::Source, Sc::Modification, Sc::Region}) {
    const char* id = sc == Sc::Source ? "src-1" : sc == Sc::Modification ? "mod-1" : "reg-1";
    for (int ty : fi.analyzableContentTypes) {
      const auto c = doc->content(sc, id, ty);
      if (!c.available) continue;
      ++offered;
      std::printf("# %s: scope %d type %d grade %d: notes %zu tempo %zu bars %zu keys %zu chords %zu\n", r.name.c_str(), static_cast<int>(sc), ty,
                  c.grade, c.notes.size(), c.tempo.size(), c.bars.size(), c.keys.size(), c.chords.size());
      for (const auto& n : c.notes) std::printf("#   note %.3f..%.3f pitch %d\n", n.start, n.start + n.duration, n.pitch);
    }
  }
  std::printf("# %s: %d content readers offered (truth: %zu notes)\n", r.name.c_str(), offered, truth.size());
  // K-465 (activated): what it detected against what was sung (the region plays the source from 1.0 s).
  if (const auto nc = doc->content(Sc::Source, "src-1", 10); nc.available) {
    int hit = 0;
    for (const auto& t : truth) {
      bool found = false;
      for (const auto& n : nc.notes)
        found = found || (std::fabs(n.start - t.t0) < 0.08 && n.pitch == static_cast<int>(std::lround(t.midi)));
      hit += found ? 1 : 0;
      std::printf("#   sung %.3f..%.3f midi %.2f: %s\n", t.t0, t.t1, t.midi, found ? "detected" : "not detected");
    }
    std::printf("# %s: %d of %zu sung notes detected with their onset and pitch\n", r.name.c_str(), hit, truth.size());
    expect(hit * 10 >= static_cast<int>(truth.size()) * 7, L(r.name + ": the notes read back match the sung ones (onset within 80 ms, pitch)"));
    const auto tc = doc->content(Sc::Source, "src-1", 20);
    for (const auto& te : tc.tempo) std::printf("#   tempo point %.3f s = %.3f quarters\n", te.seconds, te.quarters);
    expect(tc.available && tc.tempo.size() >= 2, L(r.name + ": a tempo map is read back"));
  } else {
    std::printf("# %s: no note content offered (an unactivated edition)\n", r.name.c_str());
  }
  // Playback through the renderer: the unedited region plays the source in place.
  std::vector<float> Lb(static_cast<size_t>(8 * kRate)), Rb(Lb.size());
  for (size_t at = 0; at < Lb.size(); at += kBlock) {
    const int n = static_cast<int>(std::min<size_t>(kBlock, Lb.size() - at));
    ara::RenderClock c;
    c.songSeconds = static_cast<double>(at) / kRate;
    c.playing = true;
    c.tempo = 120;
    c.quarters = c.songSeconds * 2;
    inst->render(n, c, &Lb[at], &Rb[at]);
  }
  double worst = 0;
  for (size_t i = 0; i < Lb.size(); ++i) {
    const double t = static_cast<double>(i) / kRate - 1.0;
    const auto kk = static_cast<int64_t>(std::llround(t * kRate));
    const float wl = kk >= 0 && kk < frames ? voice->left[static_cast<size_t>(kk)] : 0.f;
    const float wr = kk >= 0 && kk < frames ? voice->right[static_cast<size_t>(kk)] : 0.f;
    worst = std::max({worst, static_cast<double>(std::fabs(Lb[i] - wl)), static_cast<double>(std::fabs(Rb[i] - wr))});
  }
  std::printf("# %s: unedited region vs source: %.3g\n", r.name.c_str(), worst);
  expect(worst < 1e-3, L(r.name + ": the unedited region plays the source sample-aligned (both sides)"));
  // Robustness: bypass while playing; playback start and stop while a fresh analysis runs.
  if (inst->backend()->hasBypass()) {
    inst->backend()->setBypass(true);
    std::vector<float> l2(kBlock), r2(kBlock);
    bool finite = true;
    for (int k = 0; k < 40; ++k) {
      ara::RenderClock c;
      c.songSeconds = 1.0 + k * kBlock / kRate;
      c.playing = true;
      std::fill(l2.begin(), l2.end(), 0.f);
      inst->render(kBlock, c, l2.data(), r2.data());
      for (float v : l2) finite = finite && std::isfinite(v);
    }
    inst->backend()->setBypass(false);
    expect(finite, L(r.name + ": bypassed while playing: finite output, no crash"));
  } else {
    std::printf("# %s: offers no bypass parameter\n", r.name.c_str());
  }
  {
    m.sources.push_back({"src-2", "Voice 2", voice});  // the same audio again: analysed anew
    m.sources.back().id = "src-2";
    SamplePtr v2 = std::make_shared<Sample>(*voice);
    m.sources.back().sample = v2;
    expect(doc->sync(m), L(r.name + ": a second source added while the renderer exists"));
    doc->requestAnalysis("src-2", {10});
    bool finite = true;
    std::vector<float> l2(kBlock), r2(kBlock);
    for (int k = 0; k < 200; ++k) {
      ara::RenderClock c;
      c.songSeconds = 1.0 + (k % 50) * kBlock / kRate;
      c.playing = (k / 10) % 2 == 0;  // start and stop every ten blocks
      inst->render(kBlock, c, l2.data(), r2.data());
      for (float v : l2) finite = finite && std::isfinite(v);
      if (k % 5 == 0) doc->idle();
    }
    expect(finite, L(r.name + ": playback started and stopped while it analyses: finite output, no hang"));
  }
  inst.reset();
  doc.reset();
}

// 3..5: the project's document through the session (what the app runs).
void sessionLevel(const Real& r, const std::string& wav) {
  const std::string N = r.name + " session: ";
  gUpdates = gSettling = 0;
  ara::resetAssertCount();
  Fixture f = fixture(wav);
  (void)clipSource(*f.s.channel(f.chan));
  expect(ara::clipBlocker(f.s, f.a).empty(), L(N + "the audio clip can be edited"));
  const RenderResult ref = renderSong(f.s);
  ara::Session& se = ara::Session::instance();
  se.install();
  se.reset();
  Song s = f.s;
  expect(ara::linkClip(s, f.a, *r.cls), L(N + "Edit in links the clip"));
  double now = 0;
  (void)se.update(s, now);
  expect(se.info(r.cls->type).state == ara::DocState::Ready, L(N + "the document is ready"));
  ara::Document* doc = se.document(r.cls->type);
  if (!doc) {
    std::printf("# %s\n", se.info(r.cls->type).message.c_str());
    return;
  }
  // 2. Binding: the source with its rate and channels, the musical context.
  {
    const auto& md = doc->model();
    expect(md.sources.size() == 1 && md.sources[0].sample && md.sources[0].sample->sampleRate == kRate && !md.sources[0].sample->mono(),
           L(N + "the audio source: the clip's file, 48 kHz, two channels"));
    expect(md.context.tempo.size() >= 2 && std::fabs(md.context.tempo[1].seconds - md.context.tempo[0].seconds - 0.5) < 1e-9,
           L(N + "the musical context: 120 BPM"));
    expect(!md.context.bars.empty() && md.context.bars[0].numerator == 4, L(N + "the musical context: 4/4"));
    expect(!md.context.keys.empty() && md.context.hasChords && md.context.chords.size() >= 4, L(N + "the musical context: key and chords from the lanes"));
    bool avail = false;
    const auto chords = doc->hostChords(&avail);
    expect(avail && chords == ara::songChords(s), L(N + "the chords as the plug-in reads them"));
  }
  pump(se, s, now, [&] {
    const auto st = doc->sourceStatus(doc->model().sources[0].id);
    return st.known && !st.analysing && !s.ara.empty() && !s.ara[0].archive.empty();
  });
  const std::string srcId = doc->model().sources[0].id;
  std::printf("# %s: frames read %lld, context readers tempo %d bars %d keys %d chords %d\n", r.name.c_str(),
              static_cast<long long>(doc->framesRead(srcId)), doc->contextReads(20), doc->contextReads(21), doc->contextReads(42),
              doc->contextReads(45));
  expect(doc->framesRead(srcId) > 0 && doc->contextReads(20) > 0, L(N + "the plug-in read the clip's audio and the song's tempo"));
  {
    const auto nt = doc->notifications();
    std::printf("# %s: notifications: progress %d, source content %d, modification content %d, region content %d, document data %d\n",
                r.name.c_str(), nt.analysisProgress, nt.sourceContent, nt.modificationContent, nt.regionContent, nt.documentData);
  }
  expect(!s.ara.empty() && s.ara[0].archive.rfind("ara1:", 0) == 0, L(N + "its archive reaches the song after the analysis"));
  expect(gUpdates > 0 && gSettling == gUpdates, L(N + "with no editor shown yet, the capture is marked as the plug-in's analysis (no undo step of its own)"));

  // 3. Playback: export = the clip's own sound (unedited audio, gain, pan, fades); live = offline, sample-aligned.
  const RenderResult out = renderSong(s);
  double peak = 0;
  const double d = maxDiff(out, ref, &peak);
  std::printf("# %s: export through the plug-in vs Gridline's own: %.3g (peak %.3g)\n", r.name.c_str(), d, peak);
  expect(peak > 0.05 && d < 1e-3, L(N + "the export plays the clip with its gain, pan and fades"));
  {
    se.beginBuild(s, false);
    auto live = se.rendererFor(s, f.chan, {f.a}, kRate, kBlock, false);
    se.beginBuild(s, true);
    auto off = se.rendererFor(s, f.chan, {f.a}, kRate, kBlock, true);
    expect(live && off, L(N + "a live and an offline renderer for the clip"));
    if (live && off) {
      const auto a = renderExternal(*live, 1.5, 4.0), b = renderExternal(*off, 1.5, 4.0);
      double pk = 0;
      const double dd = vecDiff(a, b, &pk);
      const int lag = bestLag(a, b, 256);
      std::printf("# %s: live vs offline renderer: %.3g (peak %.3g), best lag %d\n", r.name.c_str(), dd, pk, lag);
      expect(pk > 0.05 && dd < 1e-4 && lag == 0, L(N + "playback and export render the same samples, aligned"));
    }
  }

  // 4. Transformations.
  auto refOf = [&](const std::function<void(Song&)>& edit) {
    Song x = f.s;
    edit(x);
    return renderSong(x);
  };
  auto araOf = [&](const std::function<void(Song&)>& edit, Song& keep) {
    keep = s;
    edit(keep);
    se.beginBuild(keep, false);
    return renderSong(keep);
  };
  {  // trimmed and moved
    auto edit = [&](Song& x) {
      Clip* c = clipOf(x, f.a);
      c->start += x.beatTicks();
      c->length -= 2 * x.beatTicks();
      c->audioStart += 0.4;
    };
    Song k;
    const RenderResult a = araOf(edit, k);
    const double dd = maxDiff(a, refOf(edit), &peak);
    std::printf("# %s: trimmed and moved: %.3g\n", r.name.c_str(), dd);
    expect(peak > 0.05 && dd < 1e-3, L(N + "a trimmed and moved clip plays its new window in its new place"));
  }
  auto blockedPlaysOwn = [&](const char* what, const std::function<void(Song&)>& edit, const char* expectWhy) {
    Song k;
    const RenderResult a = araOf(edit, k);
    const ara::DocInfo ci = se.clipInfo(k, f.a);
    std::printf("# %s: %s: %s\n", r.name.c_str(), what, ci.message.c_str());
    expect(!se.rendersClip(k, f.a) && ci.message.find(expectWhy) != std::string::npos,
           L(N + what + ": not played through the plug-in, and the clip says why"));
    expect(maxDiff(a, refOf(edit)) < 1e-4, L(N + what + ": the clip plays as Gridline plays it (unedited, nothing lost)"));
    expect(!k.ara.empty() && k.ara[0].link(f.a) != nullptr, L(N + what + ": the link and archive stay"));
  };
  blockedPlaysOwn("pitched", [&](Song& x) { clipOf(x, f.a)->pitch = 200; }, "pitched");
  blockedPlaysOwn("reversed", [&](Song& x) { clipOf(x, f.a)->reverse = true; }, "reversed");
  blockedPlaysOwn("warped", [&](Song& x) {
    Clip* c = clipOf(x, f.a);
    c->warp = {{1, 0.0, 0.0}, {2, 1.0, 0.5}, {3, 4.0, 4.0}};
  }, "warped");
  {  // time-stretched (keeps its pitch): the plug-in stretches the region
    auto edit = [&](Song& x) {
      Channel* ch = x.channel(f.chan);
      if (ch->plugin.params.size() <= static_cast<size_t>(pp::SmpStretchMode)) ch->plugin.params.resize(static_cast<size_t>(pp::SmpStretchMode) + 1, 0.f);
      ch->plugin.params[static_cast<size_t>(pp::SmpStretchMode)] = 1.f;
      clipOf(x, f.a)->stretch = 1.5;
    };
    Song k;
    const RenderResult a = araOf(edit, k);
    ara::Document* dk = se.document(r.cls->type);
    bool stretched = false;
    if (dk)
      for (const auto& rg : dk->model().regions)
        if (rg.id.rfind("gl-clip-" + std::to_string(f.a) + "-", 0) == 0)
          stretched = rg.timestretch && std::fabs(rg.playDuration / rg.modDuration - 1.5) < 1e-6;
    expect(se.rendersClip(k, f.a) && stretched, L(N + "time-stretched: played through the plug-in as a stretched region (x1.5)"));
    // Energy over the clip's span (2..6 s), silence after the second clip's span (none there).
    const RenderResult own = refOf(edit);
    auto rmsSpan = [](const RenderResult& rr, double t0, double t1) {
      double acc = 0;
      size_t n = 0;
      for (size_t i = static_cast<size_t>(t0 * kRate); i < static_cast<size_t>(t1 * kRate) && i < rr.audio.frames; ++i, ++n)
        acc += static_cast<double>(rr.audio.data[i]) * rr.audio.data[i];
      return n ? std::sqrt(acc / static_cast<double>(n)) : 0.0;
    };
    const double ea = rmsSpan(a, 2.2, 5.8), eo = rmsSpan(own, 2.2, 5.8);
    std::printf("# %s: stretched clip rms through the plug-in %.4f, Gridline's own stretch %.4f\n", r.name.c_str(), ea, eo);
    expect(ea > 0.3 * eo && ea < 3 * eo, L(N + "time-stretched: it sounds over the whole stretched span, at the clip's level"));
  }
  {  // several clips of one file, on two tracks: one source, a modification each, one document
    Song two = s;
    expect(ara::linkClip(two, f.b, *r.cls), L(N + "a second clip of the same file joins the document"));
    se.beginBuild(two, false);
    ara::Document* dk = se.document(r.cls->type);
    expect(dk && dk->model().sources.size() == 1 && dk->model().modifications.size() == 2 && dk->model().regions.size() == 2 &&
               dk->model().sequences.size() == 2,
           L(N + "two clips on two tracks: one audio source, two modifications, two regions, two region sequences"));
    expect(se.infos().size() == 1, L(N + "one document controller for the plug-in"));
    const RenderResult a = renderSong(two);
    const double dd = maxDiff(a, ref, &peak);
    std::printf("# %s: two clips: %.3g, playback renderers %d (one per clip)\n", r.name.c_str(), dd, se.liveInstances());
    auto spanDiff = [&](double t0, double t1) {
      double w = 0, pk = 0;
      for (size_t i = static_cast<size_t>(t0 * kRate); i < static_cast<size_t>(t1 * kRate) && i < a.audio.frames; ++i) {  // left (planar)
        w = std::max(w, static_cast<double>(std::fabs(a.audio.data[i] - ref.audio.data[i])));
        pk = std::max(pk, static_cast<double>(std::fabs(a.audio.data[i])));
      }
      std::printf("#   span %.1f..%.1f s: diff %.3g, peak %.3g\n", t0, t1, w, pk);
    };
    spanDiff(0, 2), spanDiff(2, 6), spanDiff(6, 10), spanDiff(10, 12), spanDiff(12, 16);
    {
      double nn = now;
      pump(se, two, nn, [] { return false; }, 3);
      const RenderResult a2 = renderSong(two);
      double w = 0;
      for (size_t i = static_cast<size_t>(10 * kRate); i < static_cast<size_t>(12 * kRate); ++i)
        w = std::max(w, static_cast<double>(std::fabs(a2.audio.data[i] - ref.audio.data[i])));
      std::printf("#   after 3 s more: span 10..12 diff %.3g; first render vs second there: %.3g\n", w, maxDiff(a, a2));
      // where exactly: the first differing frame of clip b's span
      for (size_t i = static_cast<size_t>(10 * kRate); i < static_cast<size_t>(12 * kRate); ++i)
        if (std::fabs(a.audio.data[i] - ref.audio.data[i]) > 1e-3) {
          std::printf("#   first difference at %.5f s: got %.4f want %.4f\n", static_cast<double>(i) / kRate, static_cast<double>(a.audio.data[i]),
                      static_cast<double>(ref.audio.data[i]));
          break;
        }
    }
    expect(dd < 1e-3, L(N + "both clips play through the plug-in as Gridline would play them"));
  }
  {  // tempo change after binding
    auto edit = [&](Song& x) { x.tempo = 96; };
    Song k;
    const RenderResult a = araOf(edit, k);
    ara::Document* dk = se.document(r.cls->type);
    expect(dk && std::fabs(dk->model().context.tempo[1].seconds - dk->model().context.tempo[0].seconds - 60.0 / 96) < 1e-9,
           L(N + "a tempo change reaches the musical context"));
    const double dd = maxDiff(a, refOf(edit));
    std::printf("# %s: after a tempo change: %.3g\n", r.name.c_str(), dd);
    expect(dd < 1e-3, L(N + "after a tempo change the clip still plays in its (new) place"));
  }
  se.beginBuild(s, false);

  // 5. Save, close, reopen: the archive restores and the render is identical (hash).
  const std::string h0 = hashOf(renderSong(s));
  const std::string json = jsonCompact(songToJson(s, false));
  Json parsed;
  Song back;
  std::string perr;
  expect(jsonParse(json, parsed) && songFromJson(parsed, back, &perr) && back.ara == s.ara, L(N + "the project file keeps the document and its archive"));
  se.reset();
  now = 0;
  (void)se.update(back, now);
  expect(se.info(r.cls->type).state == ara::DocState::Ready, L(N + "reopened: the plug-in restores its archive"));
  const std::string h1 = hashOf(renderSong(back));
  std::printf("# %s: render hash before save %s, after reopening %s\n", r.name.c_str(), h0.c_str(), h1.c_str());
  expect(h0 == h1, L(N + "reopened: the render is identical (hash)"));
  // Undo and redo of Edit in, Print edits to audio and Remove edits (the app's commands, as song edits).
  {
    gl::Document gd(f.s);
    gd.editSong("edit in ARA plug-in", [&](Song& x) { ara::linkClip(x, f.a, *r.cls); });
    (void)se.update(gd.song(), now);
    expect(se.rendersClip(gd.song(), f.a), L(N + "undo: linked, the clip plays through the plug-in"));
    gd.undo();
    (void)se.update(gd.song(), now);
    expect(gd.song().ara.empty() && se.infos().empty() && !se.rendersClip(gd.song(), f.a), L(N + "undo of Edit in: no document, the clip plays itself"));
    gd.redo();
    (void)se.update(gd.song(), now);
    expect(se.rendersClip(gd.song(), f.a), L(N + "redo of Edit in: the clip plays through the plug-in again"));
    const std::string dir = gDir + "/Rendered";
    fs::create_directories(dir);
    const RenderResult before = renderSong(gd.song());
    ObjectId nid = kNoId;
    gd.editSong("print ARA edits", [&](Song& x) {
      nid = renderClipInPlace(x, f.a, dir, static_cast<int>(kRate));
      if (nid != kNoId) ara::unlinkClip(x, f.a);
    });
    (void)se.update(gd.song(), now);
    const double dp = maxDiff(renderSong(gd.song()), before);
    std::printf("# %s: printed clip vs the plug-in's playback: %.3g\n", r.name.c_str(), dp);
    expect(nid != kNoId && gd.song().ara.empty() && dp < 1e-3, L(N + "Print edits to audio: an audio clip of what the plug-in played, in its place"));
    gd.undo();
    (void)se.update(gd.song(), now);
    expect(se.rendersClip(gd.song(), f.a) && gd.song().clip(nid) == nullptr, L(N + "undo of Print: the edited clip is back"));
    gd.redo();
    (void)se.update(gd.song(), now);
    expect(gd.song().clip(nid) != nullptr && gd.song().ara.empty(), L(N + "redo of Print: the printed clip again"));
    gd.undo();
    (void)se.update(gd.song(), now);
    gd.editSong("remove ARA edits", [&](Song& x) { ara::unlinkClip(x, f.a); });
    (void)se.update(gd.song(), now);
    expect(gd.song().ara.empty() && !se.rendersClip(gd.song(), f.a), L(N + "Remove edits: the clip plays its own audio"));
    gd.undo();
    (void)se.update(gd.song(), now);
    expect(se.rendersClip(gd.song(), f.a), L(N + "undo of Remove: the edits play again"));
    gd.redo();
    (void)se.update(gd.song(), now);
    expect(!se.rendersClip(gd.song(), f.a), L(N + "redo of Remove"));
  }
  // Collaboration: a second peer gets the document and the plug-in's archive, and plays the same.
  {
    using namespace gl::collab;
    using namespace ::sim;
    Clock clock;
    Net net{8655};
    Peer pa, pb;
    pa.label = "Alex", pb.label = "Sam";
    pa.id = crypto::Identity::generate();
    pb.id = crypto::Identity::generate();
    pa.doc.reset(back);
    pa.folder = tmpDir("k465_a");
    pb.folder = tmpDir("k465_b");
    pa.s = collab::Session::create(pa.doc, config(pa.folder, pa.id, pa.label, &clock));
    net.add(&pa);
    pb.s = collab::Session::join(pb.doc, config(pb.folder, pb.id, pb.label, &clock), ticketOf(*pa.s));
    pa.s->admitMember(memberOf(pb));
    net.add(&pb);
    net.connect(&pa, &pb);
    settle(net, {&pa, &pb}, clock);
    for (int k = 0; k < 2000 && (pb.doc.song().ara.empty() || isPendingPluginData(pb.doc.song().ara[0].archive)); ++k) run(net, {&pa, &pb}, clock, 0.01);
    const Song& sb = pb.doc.song();
    expect(!sb.ara.empty() && sb.ara[0].archive == back.ara[0].archive && sb.ara[0].links == back.ara[0].links,
           L(N + "collab: the second peer has the document, its links and the plug-in's archive"));
    se.reset();
    if (const Channel* cb = sb.channel(f.chan)) (void)clipSource(*cb);  // its copy of the audio, decoded (the app's next build adds it)
    (void)se.update(sb, now);
    const std::string hb = sb.ara.empty() ? std::string() : hashOf(renderSong(sb));
    {
      const RenderResult rb = renderSong(sb), ra = renderSong(back);
      const ara::DocInfo ci = se.clipInfo(sb, f.a);
      const Channel* cb = sb.channel(f.chan);
      std::printf("# %s: collab peer: state %s (%s), plays through it %d, hash %s vs %s, diff %.3g, frames %zu vs %zu, sample %s\n", r.name.c_str(),
                  ara::docStateName(ci.state), ci.message.c_str(), se.rendersClip(sb, f.a), hb.c_str(), h0.c_str(), maxDiff(rb, ra),
                  rb.audio.frames, ra.audio.frames, cb ? cb->plugin.data.c_str() : "(no channel)");
    }
    expect(se.info(r.cls->type).state == ara::DocState::Ready && hb == h0, L(N + "collab: the second peer's plug-in restores it and plays the same (hash)"));
  }
  // Robustness: an editor instance (no window) while its clip is deleted; another sample rate.
  {
    se.reset();
    (void)se.update(back, now);
    std::string err;
    Backend* ed = se.editorFor(r.cls->type, {f.a}, &err);
    expect(ed != nullptr, L(N + "the editor instance (editor view role) with the clip selected"));
    Song gone = back;
    gone.playlist.erase(std::remove_if(gone.playlist.begin(), gone.playlist.end(), [&](const Clip& c) { return c.id == f.a; }), gone.playlist.end());
    ara::pruneLinks(gone);
    (void)se.update(gone, now);
    (void)se.update(gone, now);
    expect(se.infos().empty(), L(N + "the clip deleted while its editor is up: the document and editor go, no crash"));
    (void)se.update(back, now);
    const RenderResult r44 = renderSong(back, 44100);
    Song own = f.s;
    const double d44 = maxDiff(r44, renderSong(own, 44100), &peak);
    const RenderResult o44 = renderSong(own, 44100);
    std::vector<float> va(r44.audio.data.begin(), r44.audio.data.end()), vb(o44.audio.data.begin(), o44.audio.data.end());
    double e2 = 0, s2 = 0;
    for (size_t i = 0; i < va.size() && i < vb.size(); ++i) e2 += (va[i] - vb[i]) * (va[i] - vb[i]), s2 += vb[i] * vb[i];
    const double rel = s2 > 0 ? std::sqrt(e2 / s2) : 1;
    const int lag = bestLag(va, vb, 64);
    std::printf("# %s: at 44.1 kHz: max %.3g, relative rms error %.4f, best lag %d\n", r.name.c_str(), d44, rel, lag);
    expect(peak > 0.05 && lag == 0 && rel < 0.05, L(N + "another sample rate: renderers at 44.1 kHz play the 48 kHz source in place (resampled)"));
  }
  se.reset();
  se.uninstall();
  std::printf("# %s: ARA asserts %d %s\n", r.name.c_str(), ara::assertCount(), ara::lastAssert().c_str());
  expect(ara::assertCount() == 0, L(N + "no ARA API misuse reported"));
}

// ---------------------------------------------------------------- K-465: a real edit made in the plug-in

// The fundamental (Hz) of x[at .. at + n) by normalised autocorrelation, searched within 5 semitones of
// `near` (the note's own pitch, so harmonics are not taken for it), 0 where it is not voiced.
double pitchAt(const float* x, size_t frames, size_t at, double sr, double near) {
  constexpr size_t n = 2048;
  const int lo = std::max(2, static_cast<int>(sr / (near * std::pow(2.0, 5.0 / 12)))), hi = static_cast<int>(sr / (near * std::pow(2.0, -5.0 / 12))) + 1;
  if (at + n + static_cast<size_t>(hi) + 2 > frames) return 0;
  double e0 = 0;
  for (size_t i = 0; i < n; ++i) e0 += static_cast<double>(x[at + i]) * x[at + i];
  if (e0 < 1e-4) return 0;
  std::vector<double> c(static_cast<size_t>(hi) + 2, 0.0);
  for (int l = lo - 1; l <= hi + 1; ++l) {
    double sm = 0, e1 = 0;
    for (size_t i = 0; i < n; ++i) {
      const double y = x[at + i + static_cast<size_t>(l)];
      sm += static_cast<double>(x[at + i]) * y, e1 += y * y;
    }
    c[static_cast<size_t>(l)] = sm / std::sqrt(e0 * e1 + 1e-12);
  }
  int best = lo;
  for (int l = lo; l <= hi; ++l)
    if (c[static_cast<size_t>(l)] > c[static_cast<size_t>(best)]) best = l;
  if (c[static_cast<size_t>(best)] < 0.35 || best == lo || best == hi) return 0;
  const double a = c[static_cast<size_t>(best - 1)], b = c[static_cast<size_t>(best)], d = c[static_cast<size_t>(best + 1)];
  const double den = a - 2 * b + d;
  const double off = std::fabs(den) > 1e-12 ? 0.5 * (a - d) / den : 0.0;
  return sr / (best + off);
}

RenderResult renderWhole(const Song& s) {
  RenderJob j;
  j.sampleRate = static_cast<int>(kRate);
  j.scope = RenderScope::Range;
  j.start = 0;
  Tick end = 0;
  for (const Clip& c : s.playlist) end = std::max(end, c.start + s.clipLength(c));
  j.end = end + s.barTicks();
  j.tail = TailMode::Cut;
  return renderAudio(s, j);
}

bool loadSong(const std::string& path, Song& out) {
  std::string err;
  if (!loadProject(path, out, &err)) {
    std::printf("# cannot load %s: %s\n", path.c_str(), err.c_str());
    return false;
  }
  for (const Channel& ch : out.channels) (void)clipSource(ch);
  return true;
}

// `before`: the project after Edit in (the plug-in's analysis only); `edited`: the same project after an edit
// made in the plug-in's own window (the app's K-465 edit run). Both name the plug-in of format `format`.
void checkEdit(Real& r, const std::string& beforePath, const std::string& editedPath) {
  const std::string N = r.name + " edit: ";
  Song before, edited;
  if (!loadSong(beforePath, before) || !loadSong(editedPath, edited)) {
    expect(false, L(N + "the two projects load"));
    return;
  }
  expect(!edited.ara.empty() && edited.ara[0].type == r.cls->type && !edited.ara[0].links.empty(), L(N + "the edited project links a clip to the plug-in"));
  if (edited.ara.empty() || edited.ara[0].links.empty()) return;
  const ObjectId clip = edited.ara[0].links[0].clip;
  const Clip* ce = edited.clip(clip);
  const ObjectId chan = ce ? ce->source : kNoId;
  expect(before.ara.size() == 1 && before.ara[0].archive != edited.ara[0].archive, L(N + "the edit changed the plug-in's archive"));
  Song own = edited;
  own.ara.clear();
  const RenderResult ref = renderWhole(own);  // the clip as Gridline plays it, unedited
  ara::Session& se = ara::Session::instance();
  se.install();
  se.reset();
  double now = 0;
  auto settle = [&](const Song& s) {
    (void)se.update(s, now);
    for (int k = 0; k < 40; ++k) {
      (void)se.update(s, now);
      now += 0.05;
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  };
  settle(before);
  const RenderResult rb = renderWhole(before);
  const double db = maxDiff(rb, ref);
  double dbAt = 0;
  const double dbRel = relDiff(rb, ref, &dbAt);
  std::printf("# %s: before the edit vs Gridline's own: %.3g (at %.3f s), relative rms %.4f\n", r.name.c_str(), db, dbAt, dbRel);
  // (Activated, the plug-in plays analysed audio through its own synthesis: close to the source, not bit exact.)
  expect(se.rendersClip(before, clip) && dbRel < 0.01, L(N + "before the edit the clip plays through the plug-in as Gridline plays it (within 1 % rms)"));
  se.reset();
  settle(edited);
  expect(se.info(r.cls->type).state == ara::DocState::Ready && se.rendersClip(edited, clip), L(N + "the edited archive restores and the clip plays through the plug-in"));
  const RenderResult re = renderWhole(edited);
  double peak = 0;
  const double de = maxDiff(re, ref, &peak);
  std::printf("# %s: after the edit vs Gridline's own: %.3g (peak %.3g)\n", r.name.c_str(), de, peak);
  expect(de > 0.05, L(N + "Gridline hears the edit (the render changes)"));
  // What the plug-in reports of the edit: the modification's notes against the source's; then the pitch
  // measured in the render over the note it reports as moved.
  if (ara::Document* d = se.document(r.cls->type); d && !d->model().modifications.empty() && !d->model().regions.empty()) {
    const auto src = d->content(ara::Document::Scope::Source, d->model().sources[0].id, 10);
    const auto mod = d->content(ara::Document::Scope::Modification, d->model().modifications[0].id, 10);
    int moved = 0, same = 0, shifted = 0;
    double n0 = -1, n1 = -1, f0 = 0;  // f0: between the old and the new pitch (both within the search)
    for (const auto& m : mod.notes) {
      const ara::NoteContent* inPlace = nullptr;
      const ara::NoteContent* up2 = nullptr;
      const ara::NoteContent* earlier = nullptr;
      for (const auto& s0 : src.notes) {
        const bool at = std::fabs(s0.start - m.start) < 0.03;
        if (at && s0.pitch == m.pitch) inPlace = &s0;
        if (at && m.pitch - s0.pitch == 2) up2 = &s0;
        bool stays = false;  // the source note is still where it was in the edit: not the one that moved
        for (const auto& m2 : mod.notes) stays = stays || (std::fabs(m2.start - s0.start) < 0.03 && m2.pitch == s0.pitch);
        if (!at && !stays && s0.pitch == m.pitch && std::fabs(s0.start - m.start) < 1.5) earlier = &s0;
      }
      if (inPlace) {
        ++same;
      } else if (up2) {
        ++moved, n0 = m.start, n1 = m.start + m.duration, f0 = 440.0 * std::pow(2.0, (up2->pitch + 1 - 69) / 12.0);
        std::printf("#   note at %.3f..%.3f s: %d -> %d\n", m.start, m.start + m.duration, up2->pitch, m.pitch);
      } else if (earlier) {
        ++shifted;
        std::printf("#   note %d moved in time: %.3f s -> %.3f s\n", m.pitch, earlier->start, m.start);
      } else {
        std::printf("#   note %d at %.3f s: not in the source\n", m.pitch, m.start);
      }
    }
    std::printf("# %s: notes read back: source %zu, edited %zu (%d moved by +2, %d moved in time, %d unchanged)\n", r.name.c_str(), src.notes.size(),
                mod.notes.size(), moved, shifted, same);
    expect(mod.available && moved == 1 && same + moved + shifted == static_cast<int>(mod.notes.size()),
           L(N + "the plug-in's content reader reports the edited note 2 semitones up, the others unchanged"));
    if (std::getenv("GL_ARA_EDIT_TIMING")) expect(shifted == 1, L(N + "the plug-in's content reader reports the note moved in time"));
    if (n0 >= 0) {
      const auto& rg = d->model().regions[0];
      const double a0 = rg.playStart + (n0 - rg.modStart), a1 = rg.playStart + (n1 - rg.modStart);  // song seconds
      std::vector<double> pr, pe;
      for (double t = a0 + 0.2 * (a1 - a0); t < a0 + 0.8 * (a1 - a0); t += 0.01) {
        const size_t at = static_cast<size_t>(t * kRate);
        const double pa = pitchAt(rb.audio.data.data(), rb.audio.frames, at, kRate, f0), pb = pitchAt(re.audio.data.data(), re.audio.frames, at, kRate, f0);
        if (pa > 0) pr.push_back(pa);
        if (std::getenv("K465_PITCH_TRACE")) std::printf("#   t %.3f: %.1f / %.1f\n", t, pa, pb);
        if (pb > 0) pe.push_back(pb);
      }
      std::sort(pr.begin(), pr.end());
      std::sort(pe.begin(), pe.end());
      const double fa = pr.empty() ? 0 : pr[pr.size() / 2], fb = pe.empty() ? 0 : pe[pe.size() / 2];
      const double st = fa > 0 && fb > 0 ? 12.0 * std::log2(fb / fa) : 0;
      std::printf("# %s: the note at %.2f..%.2f s of the song: %.1f Hz before the edit, %.1f Hz after (%zu / %zu frames): %+.2f semitones\n", r.name.c_str(), a0, a1,
                  fa, fb, pr.size(), pe.size(), st);
      // (the sung phrase has an unvoiced stretch inside that note: few frames before the edit, voiced ones on both sides)
      expect(pr.size() >= 3 && pe.size() >= 5 && std::fabs(st - 2.0) < 0.25, L(N + "the pitch measured at that note in the render moved by +2 semitones"));
      // and nothing else moved: the other notes keep their pitch
      std::vector<double> other;
      for (const auto& m : mod.notes) {
        if (m.start >= n0 - 1e-6 && m.start <= n0 + 1e-6) continue;
        bool inPlace = false;  // (a note moved in time is compared nowhere: the audio there changed)
        for (const auto& s0 : src.notes) inPlace = inPlace || (std::fabs(s0.start - m.start) < 0.03 && s0.pitch == m.pitch);
        if (!inPlace) continue;
        const double b0 = rg.playStart + (m.start - rg.modStart), b1 = b0 + m.duration;
        for (double t = b0 + 0.2 * (b1 - b0); t < b0 + 0.8 * (b1 - b0); t += 0.02) {
          const size_t at = static_cast<size_t>(t * kRate);
          const double fm = 440.0 * std::pow(2.0, (m.pitch - 69) / 12.0);
          const double pa = pitchAt(rb.audio.data.data(), rb.audio.frames, at, kRate, fm), pb = pitchAt(re.audio.data.data(), re.audio.frames, at, kRate, fm);
          if (pa > 0 && pb > 0) other.push_back(std::fabs(12.0 * std::log2(pb / pa)));
        }
      }
      std::sort(other.begin(), other.end());
      const double om = other.empty() ? 9 : other[other.size() / 2];
      std::printf("# %s: the other notes: median pitch change %.3f semitones over %zu frames\n", r.name.c_str(), om, other.size());
      expect(other.size() >= 20 && om < 0.1, L(N + "the other notes keep their pitch"));
    }
  }
  // Export = playback, sample-aligned.
  {
    se.beginBuild(edited, false);
    auto live = se.rendererFor(edited, chan, {clip}, kRate, kBlock, false);
    se.beginBuild(edited, true);
    auto off = se.rendererFor(edited, chan, {clip}, kRate, kBlock, true);
    expect(live && off, L(N + "a live and an offline renderer"));
    if (live && off) {
      TempoMap tm;
      tm.build(edited);
      const double from = tm.secondsAt(static_cast<double>(ce->start));
      const auto a = renderExternal(*live, from, 4.0), b = renderExternal(*off, from, 4.0);
      double pk = 0;
      const double dd = vecDiff(a, b, &pk);
      const int lag = bestLag(a, b, 256);
      std::printf("# %s: edited, live vs offline: %.3g (peak %.3g), lag %d\n", r.name.c_str(), dd, pk, lag);
      expect(pk > 0.05 && dd < 1e-4 && lag == 0, L(N + "the export plays the edit as playback does, aligned"));
    }
    se.beginBuild(edited, false);
  }
  // Save, close, reopen.
  const std::string h0 = hashOf(re);
  {
    const std::string file = gDir + "/edited-" + r.format + ".gridline.json";
    std::string err;
    expect(saveProject(file, edited, &err), L(N + "saved"));
    Song back;
    se.reset();
    now = 0;
    expect(loadSong(file, back), L(N + "reopened"));
    settle(back);
    const std::string h1 = hashOf(renderWhole(back));
    std::printf("# %s: edited render hash %s, after save and reopen %s\n", r.name.c_str(), h0.c_str(), h1.c_str());
    expect(h0 == h1, L(N + "save, close, reopen: the render is identical (hash)"));
  }
  // Undo and redo of the edit as Gridline records it (the archive the plug-in hands over).
  {
    gl::Document gd(before);
    settle(gd.song());
    const std::string hb = hashOf(renderWhole(gd.song()));
    gd.editSong("Melodyne edits", [&](Song& x) { x.ara[0].archive = edited.ara[0].archive; });
    settle(gd.song());
    const std::string he = hashOf(renderWhole(gd.song()));
    gd.undo();
    settle(gd.song());
    const std::string hu = hashOf(renderWhole(gd.song()));
    gd.redo();
    settle(gd.song());
    const std::string hr = hashOf(renderWhole(gd.song()));
    std::printf("# %s: hashes before %s, edited %s, undone %s, redone %s\n", r.name.c_str(), hb.c_str(), he.c_str(), hu.c_str(), hr.c_str());
    expect(he == h0 && hu == hb && hr == h0 && hb != h0, L(N + "undo takes the edit away, redo brings it back (hashes)"));
  }
  // Collaboration: the second peer hears the same edit.
  {
    using namespace gl::collab;
    using namespace ::sim;
    Clock clock;
    Net net{8656};
    Peer pa, pb;
    pa.label = "Alex", pb.label = "Sam";
    pa.id = crypto::Identity::generate();
    pb.id = crypto::Identity::generate();
    pa.doc.reset(edited);
    pa.folder = tmpDir("k465e_a_" + r.format);
    pb.folder = tmpDir("k465e_b_" + r.format);
    pa.s = collab::Session::create(pa.doc, config(pa.folder, pa.id, pa.label, &clock));
    net.add(&pa);
    pb.s = collab::Session::join(pb.doc, config(pb.folder, pb.id, pb.label, &clock), ticketOf(*pa.s));
    pa.s->admitMember(memberOf(pb));
    net.add(&pb);
    net.connect(&pa, &pb);
    settle(edited);
    ::sim::settle(net, {&pa, &pb}, clock);
    for (int k = 0; k < 3000 && (pb.doc.song().ara.empty() || isPendingPluginData(pb.doc.song().ara[0].archive)); ++k) run(net, {&pa, &pb}, clock, 0.01);
    Song sb = pb.doc.song();
    for (const Channel& ch : sb.channels) (void)clipSource(ch);
    expect(!sb.ara.empty() && sb.ara[0].archive == edited.ara[0].archive, L(N + "collab: the peer has the edited archive"));
    se.reset();
    settle(sb);
    const std::string hp = hashOf(renderWhole(sb));
    std::printf("# %s: collab peer hash %s (edited %s)\n", r.name.c_str(), hp.c_str(), h0.c_str());
    expect(hp == h0, L(N + "collab: the peer hears the same edit (hash)"));
  }
  // Print edits to audio, then Remove.
  {
    se.reset();
    settle(edited);
    Song p = edited;
    const std::string dir = gDir + "/Rendered-" + r.format;
    fs::create_directories(dir);
    const ObjectId nid = renderClipInPlace(p, clip, dir, static_cast<int>(kRate));
    if (nid != kNoId) ara::unlinkClip(p, clip);
    settle(p);
    for (const Channel& ch : p.channels) (void)clipSource(ch);
    const RenderResult rp = renderWhole(p);
    const double dp = maxDiff(rp, re);
    double dpAt = 0;
    const double dpRel = relDiff(rp, re, &dpAt);
    std::printf("# %s: printed clip vs the edited playback: %.3g (at %.3f s), relative rms %.4f\n", r.name.c_str(), dp, dpAt, dpRel);
    // The plug-in's output depends a little on where playback starts (its synthesis is not start invariant):
    // the print is the clip played from its start, so it is compared with the song played from there.
    RenderJob j;
    j.sampleRate = static_cast<int>(kRate);
    j.scope = RenderScope::Range;
    j.start = ce->start;
    Tick endT = 0;
    for (const Clip& c : edited.playlist) endT = std::max(endT, c.start + edited.clipLength(c));
    j.end = endT + edited.barTicks();
    j.tail = TailMode::Cut;
    se.reset();
    settle(edited);
    const RenderResult fromClip = renderAudio(edited, j);
    settle(p);
    const RenderResult printedFrom = renderAudio(p, j);
    double dsAt = 0;
    const double dsRel = relDiff(fromClip, printedFrom, &dsAt);
    const double ds = maxDiff(fromClip, printedFrom);
    std::printf("# %s: printed vs the edit played from the clip's start: %.3g (at %.3f s), relative rms %.5f\n", r.name.c_str(), ds, dsAt, dsRel);
    expect(nid != kNoId && p.ara.empty() && ds < 1e-3, L(N + "Print edits to audio: a plain audio clip that sounds as the edit played from the clip"));
    expect(dpRel < 0.01, L(N + "Print: within 1 % rms of the whole song's playback"));
    Song rm = edited;
    ara::unlinkClip(rm, clip);
    settle(rm);
    const double dr = maxDiff(renderWhole(rm), ref);
    std::printf("# %s: removed vs Gridline's own: %.3g\n", r.name.c_str(), dr);
    expect(rm.ara.empty() && dr < 1e-4, L(N + "Remove: the clip plays its own audio again"));
  }
  se.reset();
}

// Survey helper (the note editor study, analysis/reports/scribe-pro): the project rendered as Gridline plays it
// (through the plug-in where a clip is linked; "own": with the links dropped) into a WAV, and its pitch track
// (Scribe's melodic analysis of the mono mix) as CSV lines "seconds,midi,levelDb,voicing", plus its notes.
int renderSongFile(const std::string& songPath, const std::string& wavOut, const std::string& csvOut, bool own) {
  Song s;
  if (!loadSong(songPath, s)) return 2;
  if (own) s.ara.clear();
  ara::Session& se = ara::Session::instance();
  se.install();
  se.reset();
  double now = 0;
  for (int k = 0; k < 60; ++k) {
    (void)se.update(s, now);
    now += 0.05;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  const RenderResult r = renderWhole(s);
  const int64_t frames = static_cast<int64_t>(r.audio.frames);
  namespace ed = gl::packs::edison;
  ed::Audio au = ed::makeAudio(static_cast<int>(kRate), 2, frames);
  std::vector<float> mono(static_cast<size_t>(frames));
  for (int64_t i = 0; i < frames; ++i) {
    const float l = r.audio.at(0, static_cast<size_t>(i)), rr = r.audio.at(1, static_cast<size_t>(i));
    au.L[static_cast<size_t>(i)] = l, au.R[static_cast<size_t>(i)] = rr;
    mono[static_cast<size_t>(i)] = 0.5f * (l + rr);
  }
  ed::writeWavFile(wavOut, ed::makeContent(au), 32);
  gl::pitch::MelodicAnalysis an;
  gl::pitch::MelodicSettings st;
  if (!gl::pitch::analyseMelodic(mono.data(), frames, kRate, st, an)) return 3;
  std::FILE* f = std::fopen(csvOut.c_str(), "w");
  if (!f) return 4;
  for (size_t i = 0; i < an.f0.size(); i += 4)
    std::fprintf(f, "%.4f,%.3f,%.2f,%.3f\n", an.frameSeconds(static_cast<int64_t>(i)), static_cast<double>(an.f0[i]),
                 static_cast<double>(i < an.levelDb.size() ? an.levelDb[i] : -120.f), static_cast<double>(i < an.voicing.size() ? an.voicing[i] : 0.f));
  std::fclose(f);
  for (const auto& n : an.notes)
    std::printf("note %.4f %.4f midi %.3f level %.1f vib %.2f Hz %.3f st drift %.3f\n", static_cast<double>(n.start) / kRate, static_cast<double>(n.end) / kRate,
                static_cast<double>(n.pitch), static_cast<double>(n.levelDb), static_cast<double>(n.vibRate), static_cast<double>(n.vibDepth),
                static_cast<double>(n.drift));
  std::printf("rendered %lld frames, %zu notes, plays-ara %d\n", static_cast<long long>(frames), an.notes.size(), s.ara.empty() ? 0 : 1);
  return 0;
}

int writeCache(const std::string& cacheFile, const std::string& pluginDir) {
  const std::string real = realVst3();
  if (!fs::exists(real)) return 77;
  fs::create_directories(pluginDir);
  const std::string entry = pluginDir + "/" + fs::path(real).filename().string();
  std::error_code ec;
  if (!fs::exists(entry)) fs::create_directory_symlink(real, entry, ec);
  ScanResult r = findFormat("vst3")->scanInProcess(entry);
  if (!r.ok) return 2;
  fs::create_directories(fs::path(cacheFile).parent_path());
  ScanCache c(cacheFile);
  c.put(r);
  c.markScanned("vst3");
  std::printf("cache %s: %s %s ara %d\n", cacheFile.c_str(), r.classes[0].name.c_str(), ("vst3:" + r.classes[0].uid).c_str(), r.classes[0].ara);
#if defined(__APPLE__)
  if (std::getenv("GL_ARA_REAL_CACHE_AU")) {  // the Audio Unit too (only Melodyne's component key)
    ScanResult u = findFormat("au")->scanInProcess(realAu());
    if (u.ok && !u.classes.empty()) {
      c.put(u);
      c.markScanned("au");
      std::printf("cache %s: %s %s ara %d\n", cacheFile.c_str(), u.classes[0].name.c_str(), ("au:" + u.classes[0].uid).c_str(), u.classes[0].ara);
    }
  }
#endif
  return c.save() ? 0 : 2;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 4 && std::string(argv[1]) == "--write-voice") return writeVoice(argv[2], std::atof(argv[3]), 7).empty() ? 2 : 0;
  if (argc >= 4 && std::string(argv[1]) == "--write-cache") return writeCache(argv[2], argv[3]);
  gDir = gl::test::hermeticTestEnv("k465_ara_real");
  const std::string realV = realVst3();
  if (!fs::exists(realV)) {
    std::printf("# no real ARA plug-in installed (%s): skipped (CI covers ARA with the SDK's test plug-in, k91_ara)\n", realV.c_str());
    return 77;
  }
  fs::create_directories(gDir + "/plugins");
  Real v3;
  v3.format = "vst3";
  v3.entry = gDir + "/plugins/" + fs::path(realV).filename().string();
  v3.name = "VST3";
  std::error_code ec;
  fs::create_directory_symlink(realV, v3.entry, ec);
  const scribe_synth::Voice voice = sing(6.0, 7);
  auto smp = std::make_shared<Sample>();
  smp->path = "voice.wav";
  smp->sampleRate = kRate;
  smp->left.assign(voice.x.begin(), voice.x.end());
  smp->right.resize(smp->left.size());
  for (size_t i = 0; i < smp->left.size(); ++i) smp->right[i] = smp->left[i] * 0.8f;
  const std::string wav = writeVoice(gDir + "/Voice.wav", 6.0, 7);
  std::vector<Real> all{v3};
#if defined(__APPLE__)
  Real au;
  au.format = "au";
  au.entry = realAu();
  au.name = "AU";
  all.push_back(au);
#endif
  if (argc >= 5 && std::string(argv[1]) == "--check-edit") {  // --check-edit <vst3|au> <before.json> <edited.json>
    for (Real& r : all)
      if (r.format == argv[2] && detect(r)) checkEdit(r, argv[3], argv[4]);
    return finish();
  }
  // --render-song[-own] <song.json> <out.wav> <pitch.csv>: the survey helper (absolute paths)
  if (argc >= 5 && (std::string(argv[1]) == "--render-song" || std::string(argv[1]) == "--render-song-own")) {
    for (Real& r : all)
      if (r.format == "vst3") (void)detect(r);
    return renderSongFile(argv[2], argv[3], argv[4], std::string(argv[1]) == "--render-song-own");
  }
  const char* only = std::getenv("GL_ARA_REAL_ONLY");  // "vst3" or "au": one format (quicker runs)
  for (Real& r : all) {
    if (only && *only && r.format != only) continue;
    if (!detect(r)) continue;
    hostLevel(r, smp, voice.notes);
    sessionLevel(r, wav);
  }
  return finish();
}
