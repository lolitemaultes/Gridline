// Gridline — K-91: ARA 2 hosting against the ARA SDK's own test plug-in (ARATestPlugIn), as a CLAP
// (the SDK's entry) and as a VST3 (tests/ara/AraTestVst3.cpp). Every step goes through the real ARA
// API, with the plug-in validating each call (ARA_VALIDATE_API_CALLS): misuse shows as an assert count.
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Harmony.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/Song.h"
#include "engine/ClipRender.h"
#include "engine/ClipSource.h"
#include "engine/Render.h"
#include "host/HostedPlugins.h"
#include "host/PluginScan.h"
#include "host/ara/AraHost.h"
#include "host/ara/AraSession.h"
#include "packs/edison/edison.h"

using namespace gl;
using namespace gl::host;
namespace ara = gl::host::ara;

namespace {

constexpr double kRate = 48000;
constexpr int kBlock = 256;

// Two notes of a sine (exact zeros between them: the test plug-in's analysis finds a note per stretch of
// non-zero samples), `seconds` long, stereo with a different level per side.
SamplePtr makeSample(double seconds, double freq, bool stereo = true) {
  auto s = std::make_shared<Sample>();
  s->path = "ara-test.wav";
  s->sampleRate = kRate;
  const size_t n = static_cast<size_t>(seconds * kRate);
  s->left.resize(n);
  std::vector<float> r(n);
  for (size_t i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / kRate;
    const bool on = (t > 0.05 && t < 0.35) || (t > 0.5 && t < 0.9);
    const float v = on ? static_cast<float>(0.3 * std::sin(2 * M_PI * freq * t)) + 0.4f : 0.0f;  // never 0 inside a note
    s->left[i] = v;
    r[i] = v * 0.5f;
  }
  if (stereo)
    s->right = std::move(r);
  else
    s->setMono();
  return s;
}

ara::Model baseModel(const SamplePtr& s) {
  ara::Model m;
  m.documentName = "Test song";
  m.context.name = "Song";
  m.context.tempo = {{0, 0}, {0.5, 1}};  // 120 BPM
  m.context.bars = {{4, 4, 0}};
  m.sequences = {{"track-1", "Track 1", 0, 0x3366CC}};
  m.sources = {{"src-1", "Vocal", s}};
  m.modifications = {{"mod-1", "src-1", "Vocal take", ""}};
  ara::RegionDesc r;
  r.id = "reg-1";
  r.modification = "mod-1";
  r.sequence = "track-1";
  r.playStart = 1.0;  // the clip sits at 1 s and plays 0.2 .. 0.8 s of the source
  r.playDuration = 0.6;
  r.modStart = 0.2;
  r.modDuration = 0.6;
  r.name = "Vocal";
  m.regions = {r};
  return m;
}

// Renders [from, from + seconds) of the song through the instance.
void renderSpan(ara::Instance& inst, double from, double seconds, std::vector<float>& L, std::vector<float>& R) {
  const int total = static_cast<int>(seconds * kRate);
  L.assign(static_cast<size_t>(total), 0.f);
  R.assign(static_cast<size_t>(total), 0.f);
  for (int at = 0; at < total; at += kBlock) {
    const int n = std::min(kBlock, total - at);
    ara::RenderClock c;
    c.songSeconds = from + at / kRate;
    c.playing = true;
    c.tempo = 120;
    c.quarters = c.songSeconds * 2;
    inst.render(n, c, &L[static_cast<size_t>(at)], &R[static_cast<size_t>(at)]);
  }
}

// Largest difference between the render (song time from `from`) and the source as the region places it.
double regionError(const std::vector<float>& L, const std::vector<float>& R, double from, const Sample& s, double playStart, double playDur,
                   double modStart, bool* sawSound) {
  double worst = 0;
  bool sound = false;
  for (size_t i = 0; i < L.size(); ++i) {
    const double t = from + static_cast<double>(i) / kRate;
    float wl = 0, wr = 0;
    if (t >= playStart - 1e-9 && t < playStart + playDur - 1e-9) {
      const auto k = static_cast<size_t>(std::llround((t - playStart + modStart) * kRate));
      if (k < s.frames()) wl = s.left[k], wr = s.right[k];
    }
    const double d = std::max(std::fabs(L[i] - wl), std::fabs(R[i] - wr));
    if (d > worst && d > 1e-6)
      std::printf("# frame %zu (song %.6f s): got %.4f %.4f, want %.4f %.4f\n", i, t, static_cast<double>(L[i]), static_cast<double>(R[i]),
                  static_cast<double>(wl), static_cast<double>(wr));
    worst = std::max(worst, d);
    if (std::fabs(L[i]) > 0.01f) sound = true;
  }
  if (sawSound) *sawSound = sound;
  return worst;
}

bool waitAnalysis(ara::Document& d, const std::string& src) {
  for (int k = 0; k < 400; ++k) {
    d.idle();
    if (!d.analysisIncomplete(src, 10 /* kARAContentTypeNotes */)) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return false;
}

void runFormat(const char* format, const std::string& entry) {
  const std::string F = std::string(format) + ": ";
  auto label = [&](const char* what) {
    static std::string keep[64];
    static int n = 0;
    std::string& s = keep[n++ % 64];
    s = F + what;
    return s.c_str();
  };
  ara::resetAssertCount();
  const Format* fmt = findFormat(format);
  expect(fmt != nullptr, label("the format is available"));
  if (!fmt) return;
  ScanResult scan = fmt->scanInProcess(entry);
  expect(scan.ok && scan.classes.size() == 1, label("the scan lists the test plug-in"));
  if (scan.classes.empty()) return;
  expect(scan.classes[0].ara, label("the scan flags it as ARA capable"));
  const std::string uid = scan.classes[0].uid;

  std::string err;
  auto b1 = createBackend(format, entry, uid, &err);
  expect(b1 != nullptr, label("an instance is created"));
  if (!b1) return;
  const void* factory = b1->araFactory();
  expect(factory != nullptr, label("the instance hands out its ARA factory"));
  if (!factory) return;
  const ara::FactoryInfo fi = ara::describeFactory(factory);
  expect(fi.factoryId == "org.ara-audio.examples.testplugin.arafactory", label("factory id"));
  expect(fi.highestGeneration >= 4, label("the plug-in speaks ARA 2.0 final or newer"));

  // ---- lifecycle and model ----
  auto doc = ara::Document::create(factory, "Test song", &err);
  expect(doc != nullptr, label("an ARA document controller is created"));
  if (!doc) return;
  expect(doc->factory().usedGeneration >= 4, label("Gridline runs it at ARA 2.0 final or newer"));
  SamplePtr sample = makeSample(1.0, 440);
  ara::Model m = baseModel(sample);
  expect(doc->sync(m), label("the model is created in one edit cycle"));
  expect(doc->sync(m), label("syncing the same model again changes nothing"));

  // ---- a playback renderer ----
  auto inst = doc->bind(std::move(b1), ara::Instance::kPlaybackRenderer | ara::Instance::kEditorRenderer | ara::Instance::kEditorView, &err);
  expect(inst != nullptr, label("the instance binds to the document with all three roles"));
  if (!inst) return;
  expect(inst->prepare(kRate, kBlock), label("the bound instance prepares"));
  expect(inst->setRegions({"reg-1"}), label("the region is given to the renderer"));
  std::vector<float> L, R;
  renderSpan(*inst, 0.5, 1.5, L, R);
  bool sound = false;
  double e = regionError(L, R, 0.5, *sample, 1.0, 0.6, 0.2, &sound);
  expect(sound, label("the renderer plays the region"));
  expect(e < 1e-6, label("it plays the source sample-exactly at the region's place (stereo)"));
  std::printf("# %s render error %.3g\n", format, e);

  // ---- an edit cycle: the clip moves and is trimmed ----
  m.regions[0].playStart = 0.75;
  m.regions[0].playDuration = 0.4;
  m.regions[0].modStart = 0.1;
  m.regions[0].modDuration = 0.4;
  expect(doc->sync(m), label("moving and trimming the region syncs"));
  renderSpan(*inst, 0.5, 1.5, L, R);
  e = regionError(L, R, 0.5, *sample, 0.75, 0.4, 0.1, &sound);
  expect(sound && e < 1e-6, label("the render follows the moved region"));

  // A second clip of the same source (its own modification) on another track.
  m.sequences.push_back({"track-2", "Track 2", 1, 0xCC6633});
  m.modifications.push_back({"mod-2", "src-1", "Vocal take 2", "mod-1"});
  ara::RegionDesc r2 = m.regions[0];
  r2.id = "reg-2";
  r2.modification = "mod-2";
  r2.sequence = "track-2";
  r2.playStart = 1.5;
  m.regions.push_back(r2);
  expect(doc->sync(m), label("a cloned modification and a second region are added"));
  expect(inst->setRegions({"reg-1", "reg-2"}), label("the renderer takes both regions"));
  renderSpan(*inst, 0.5, 1.5, L, R);
  double e1 = 0;
  {
    // Expected: both regions summed.
    double worst = 0;
    for (size_t i = 0; i < L.size(); ++i) {
      const double t = 0.5 + static_cast<double>(i) / kRate;
      float w = 0;
      for (const auto& rr : m.regions)
        if (t >= rr.playStart - 1e-9 && t < rr.playStart + rr.playDuration - 1e-9) {
          const auto k = static_cast<size_t>(std::llround((t - rr.playStart + rr.modStart) * kRate));
          if (k < sample->frames()) w += sample->left[k];
        }
      worst = std::max(worst, static_cast<double>(std::fabs(L[i] - w)));
    }
    e1 = worst;
  }
  expect(e1 < 1e-6, label("two regions render together"));

  // Remove the second clip again: the renderer lets go of it first.
  m.regions.pop_back();
  m.modifications.pop_back();
  m.sequences.pop_back();
  expect(doc->sync(m), label("removing a region, its modification and track syncs"));
  expect(inst->regions().size() == 1, label("the renderer no longer holds the removed region"));

  // A tempo change updates the musical context's content.
  m.context.tempo = {{0, 0}, {0.6, 1}};
  expect(doc->sync(m), label("a tempo change updates the musical context"));

  // ---- analysis ----
  doc->requestAnalysis("src-1", {10});
  expect(waitAnalysis(*doc, "src-1"), label("the plug-in analyses the source (reading it through the host's audio reader)"));
  for (int k = 0; k < 5; ++k) doc->idle();
  std::vector<ara::NoteContent> notes = doc->notes("src-1");
  expect(notes.size() == 2, label("it finds the two notes of the source"));
  for (const auto& nt : notes) std::printf("# note at %.4f s for %.4f s\n", nt.start, nt.duration);
  if (notes.size() == 2) {
    expect(std::fabs(notes[0].start - 0.05) < 0.002 && std::fabs(notes[1].start - 0.5) < 0.002, label("at the right times"));
  }
  {  // K-465: the general content reader (every scope and type a plug-in lists) reads the same notes
    const auto c = doc->content(ara::Document::Scope::Source, "src-1", 10);
    expect(c.available && c.notes.size() == notes.size(), label("the content reader of the source gives the same notes"));
    expect(doc->framesRead("src-1") > 0, label("the plug-in's reads of the source are counted"));
    const auto none = doc->content(ara::Document::Scope::Source, "no-such-source", 10);
    expect(!none.available, label("no content for a source the document does not have"));
  }
  // Progress: completed (1) once the plug-in reports it. ARA's progress tracker reports nothing at all
  // when an analysis starts and finishes between two of the host's notifyModelUpdates calls (a fast
  // analysis or a busy machine), so "never reported" is also right, as long as the analysis is done.
  auto st = doc->sourceStatus("src-1");
  for (int k = 0; k < 100 && st.analysing; ++k) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    doc->idle();
    st = doc->sourceStatus("src-1");
  }
  const bool done = !doc->analysisIncomplete("src-1", 10);
  expect(st.known && !st.analysing && done && (st.progress == 1.0f || st.progress == 0.0f),
         label("analysis progress reached completion (or was never reported, the analysis done)"));

  // ---- archive and restore ----
  std::string archive;
  expect(doc->store(archive) && !archive.empty(), label("the document stores its archive"));
  inst.reset();
  doc.reset();
  auto b2 = createBackend(format, entry, uid, &err);
  auto doc2 = b2 ? ara::Document::create(b2->araFactory(), "Test song", &err) : nullptr;
  expect(doc2 != nullptr, label("a fresh document for the reloaded project"));
  if (!doc2) return;
  expect(doc2->restore(archive, m), label("the archive restores into it"));
  expect(!doc2->analysisIncomplete("src-1", 10) && doc2->notes("src-1").size() == 2,
         label("the restored document knows the notes without analysing again"));
  auto inst2 = doc2->bind(std::move(b2), ara::Instance::kPlaybackRenderer, &err);
  expect(inst2 && inst2->prepare(kRate, kBlock) && inst2->setRegions({"reg-1"}), label("a renderer on the restored document"));
  if (inst2) {
    renderSpan(*inst2, 0.5, 1.5, L, R);
    e = regionError(L, R, 0.5, *sample, 0.75, 0.4, 0.1, &sound);
    expect(sound && e < 1e-6, label("the restored document plays the same"));
  }
  // Removing everything, then the document.
  ara::Model none;
  none.documentName = m.documentName;
  none.context = m.context;
  expect(doc2->sync(none), label("removing every object syncs"));
  expect(!inst2 || inst2->regions().empty(), label("the renderer holds nothing afterwards"));
  inst2.reset();
  doc2.reset();
  expect(ara::assertCount() == 0, label("the plug-in reported no ARA API misuse"));
  if (ara::assertCount()) std::printf("# last assert: %s\n", ara::lastAssert().c_str());
}

// ---------------------------------------------------------------- the project's documents (AraSession)

std::string gDir;

std::string writeWav(const std::string& name, double secs) {
  namespace ed = gl::packs::edison;
  ed::Audio a = ed::makeAudio(static_cast<int>(kRate), 2, static_cast<int64_t>(std::llround(secs * kRate)));
  for (int64_t i = 0; i < a.frames(); ++i) {
    const double t = static_cast<double>(i) / kRate;
    a.L[static_cast<size_t>(i)] = static_cast<float>(0.3 * std::sin(2 * M_PI * 220 * t) * std::exp(-0.5 * t));
    a.R[static_cast<size_t>(i)] = static_cast<float>(0.2 * std::sin(2 * M_PI * 330 * t));
  }
  const std::string p = gDir + "/" + name + ".wav";
  ed::writeWavFile(p, ed::makeContent(a), 32);
  return p;
}

struct Fixture {
  Song s;
  ObjectId chan = kNoId, clip = kNoId, other = kNoId;
};

Fixture fixture() {
  Fixture f;
  Song& s = f.s;
  s = makeEmptySong();
  s.tempo = 120;
  Channel smp;
  smp.id = s.allocateId();
  smp.name = "Vocal";
  smp.plugin = defaultPluginState("gl.sampler");
  smp.plugin.data = writeWav("vocal", 4.0);
  smp.mixerTrack = s.masterId();
  s.channels.push_back(smp);
  f.chan = smp.id;
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Audio;
  c.source = smp.id;
  c.track = 1;
  c.start = s.barTicks();
  c.length = 4 * s.beatTicks();
  c.audioStart = 0.5;
  c.gain = 0.7f;
  c.pan = -0.3f;
  c.fadeIn = 0.05;
  c.fadeOut = 0.1;
  s.playlist.push_back(c);
  f.clip = c.id;
  Clip o = c;  // the same audio elsewhere: played by Gridline itself (not edited)
  o.id = s.allocateId();
  o.track = 2;
  o.start = 4 * s.barTicks();
  o.audioStart = 1.0;
  o.gain = 1.0f;
  o.pan = 0;
  o.fadeIn = o.fadeOut = 0;
  s.playlist.push_back(o);
  f.other = o.id;
  return f;
}

RenderResult renderSong(const Song& s) {
  RenderJob j;
  j.sampleRate = static_cast<int>(kRate);
  j.scope = RenderScope::Range;
  j.start = 0;
  j.end = 6 * s.barTicks();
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

// Runs the session's per-frame work until `done` (or about 4 s), handing archive updates to the song.
template <typename Pred>
bool pump(ara::Session& se, Song& s, double& now, Pred done) {
  for (int k = 0; k < 400; ++k) {
    for (auto& u : se.update(s, now))
      for (auto& d : s.ara)
        if (d.type == u.type) d.archive = u.archive;
    now += 0.05;
    if (done()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return false;
}

void runSession(const char* format, const std::string& entry) {
  const std::string F = std::string("session ") + format + ": ";
  auto label = [&](const char* what) {
    static std::string keep[64];
    static int n = 0;
    std::string& v = keep[n++ % 64];
    v = F + what;
    return v.c_str();
  };
  ara::resetAssertCount();
  const Format* fmt = findFormat(format);
  if (!fmt) return;
  ScanResult scan = fmt->scanInProcess(entry);
  if (!scan.ok || scan.classes.empty()) return;
  registerScanResult(scan);
  std::shared_ptr<const HostedClass> cls;
  for (auto& c : ara::araClasses())
    if (c->format == format && c->uid == scan.classes[0].uid) cls = c;
  expect(cls != nullptr, label("the installed ARA class is listed"));
  if (!cls) return;
  expect(ara::classBlocker(cls->type).empty(), label("it can host ARA documents (in process)"));

  Fixture f = fixture();
  (void)clipSource(*f.s.channel(f.chan));  // decoded (the app's builds add a clip once its audio is)
  expect(ara::clipBlocker(f.s, f.clip).empty(), label("the audio clip can be edited"));
  const RenderResult ref = renderSong(f.s);  // Gridline playing every clip itself
  expect(ref.error.empty() && ref.audio.frames > 0, label("the reference render"));

  ara::Session& se = ara::Session::instance();
  se.install();
  Song s = f.s;
  expect(ara::linkClip(s, f.clip, *cls), label("Edit in <plug-in> links the clip"));
  expect(s.ara.size() == 1 && s.ara[0].links.size() == 1 && s.ara[0].type == cls->type, label("the song holds the document"));
  double now = 0;
  (void)se.update(s, now);
  const ara::DocInfo di = se.info(cls->type);
  expect(di.state == ara::DocState::Ready, label("the document is ready"));
  if (di.state != ara::DocState::Ready) std::printf("# %s\n", di.message.c_str());
  ara::Document* doc = se.document(cls->type);
  expect(doc && doc->model().regions.size() == 1 && doc->model().sources.size() == 1, label("the clip is a playback region of its source"));
  if (doc && doc->model().regions.empty()) std::printf("# clip: %s\n", se.clipInfo(s, f.clip).message.c_str());
  if (doc && !doc->model().regions.empty()) {
    const auto& r = doc->model().regions[0];
    expect(std::fabs(r.playStart - 2.0) < 1e-9 && std::fabs(r.playDuration - 2.0) < 1e-9 && std::fabs(r.modStart - 0.5) < 1e-9 &&
               !r.timestretch,
           label("region: the clip's place and audio window (seconds)"));
    expect(doc->model().context.tempo.size() >= 2 && std::fabs(doc->model().context.tempo[1].seconds - 0.5) < 1e-9,
           label("musical context: the song's tempo (120 BPM)"));
    expect(doc->model().context.keys.empty() && !doc->model().context.hasChords, label("no key or chords stated: not available"));
  }

  // Playback through the plug-in: the edited clip sounds exactly as Gridline plays it (the test plug-in
  // renders its source unchanged), with the clip's gain, pan and fades applied by Gridline.
  const int before = se.offlineInstancesMade();
  const RenderResult out = renderSong(s);
  expect(se.offlineInstancesMade() > before, label("the export rendered the clip through the plug-in"));
  double peak = 0;
  const double d = maxDiff(out, ref, &peak);
  std::printf("# %s ARA render vs Gridline: %.3g (peak %.3g)\n", format, d, peak);
  expect(peak > 0.05 && d < 1e-4, label("the export matches the clip's own sound (gain, pan, fades)"));
  // Only the edited clip went through the plug-in: muting the other clip removes the same part from both.
  {
    Song s2 = s;
    Song r2 = f.s;
    for (auto& c : s2.playlist)
      if (c.id == f.other) c.muted = true;
    for (auto& c : r2.playlist)
      if (c.id == f.other) c.muted = true;
    expect(maxDiff(renderSong(s2), renderSong(r2)) < 1e-4, label("the unedited clip still plays through Gridline"));
  }
  // K-465 (found with Melodyne): a clip without fades that cuts into its audio gets the engine's 2 ms edge
  // declick through the plug-in too (it clicked and differed from Gridline's own playback).
  {
    Song s3 = s;
    expect(ara::linkClip(s3, f.other, *cls), label("a second clip, no fades, starting inside its audio, is linked"));
    se.beginBuild(s3, false);
    const double d3 = maxDiff(renderSong(s3), ref);
    std::printf("# %s second clip (edge declick) vs Gridline: %.3g\n", format, d3);
    expect(d3 < 1e-4, label("its edges sound as Gridline plays them (the 2 ms declick)"));
    se.beginBuild(s, false);
  }

  // Edits move the region in one edit cycle.
  for (auto& c : s.playlist)
    if (c.id == f.clip) c.start += s.beatTicks();
  se.beginBuild(s, false);
  doc = se.document(cls->type);
  expect(doc && !doc->model().regions.empty() && std::fabs(doc->model().regions[0].playStart - 2.5) < 1e-9, label("a moved clip moves its region"));

  // K-102: the song's chord track and key track are the musical context's sheet chords and keys; the
  // plug-in reads them through the host's content access (the test plug-in logs and validates them on
  // every harmonic content update: misuse would count as an ARA assert).
  {
    Song hs = s;
    const Tick bar = hs.barTicks();
    harmony::typeChords(hs.harmony, hs, 0, bar, "Am7 Bb7(b9)");
    harmony::ChordSpell f9;
    harmony::parse("F#maj9/A", f9);
    harmony::placeChord(hs.harmony, hs, 3 * bar, bar, f9);  // after a gap of a bar
    harmony::setKey(hs.harmony, hs, 0, 9, 2);
    const int asserts = ara::assertCount();
    se.beginBuild(hs, false);  // the engine's next build syncs the document (the app rebuilds on every song edit)
    doc = se.document(cls->type);
    const auto want = ara::songChords(hs);
    expect(want.size() == 5 && want[2].quarters == 8 && !want[2].intervals[0] && want[4].quarters == 16,
           label("chords: the lane as ARA chords (a gap and the end are undefined chords)"));
    expect(want.size() == 5 && want[1].name == "B\xE2\x99\xAD" "7(\xE2\x99\xAD" "9)" && want[1].root == -2 && want[1].bass == -2 &&
               want[3].root == 6 && want[3].bass == 3 && want[3].intervals[11] && want[3].intervals[2],
           label("chords: roots and basses on the circle of fifths, names with the flat sign"));
    expect(doc && doc->model().context.hasChords && doc->model().context.chords == want, label("chords: the document's musical context has them"));
    bool avail = false;
    const auto read = doc ? doc->hostChords(&avail) : std::vector<ara::ChordEvent>{};
    expect(avail && read == want, label("chords: a plug-in reads exactly them through the host's content reader"));
    expect(doc && !doc->model().context.keys.empty() && doc->model().context.keys[0].root == 3 && doc->model().context.keys[0].quarters == 0,
           label("chords: the key track's A minor is the musical context's key"));
    harmony::setChordSpell(hs.harmony, hs.harmony.chords[0].id, f9);
    se.beginBuild(hs, false);
    doc = se.document(cls->type);
    expect(doc && doc->model().context.chords == ara::songChords(hs) && doc->model().context.chords[0].root == 6,
           label("chords: an edited chord reaches the plug-in"));
    expect(ara::assertCount() == asserts, label("chords: the plug-in validated the chords it read (no misuse)"));
    if (ara::assertCount() != asserts) std::printf("# last assert: %s\n", ara::lastAssert().c_str());
    se.beginBuild(s, false);  // the chords go again
    doc = se.document(cls->type);
    bool still = true;
    if (doc) (void)doc->hostChords(&still);
    expect(doc && !doc->model().context.hasChords && !still, label("chords: a song without chords states none"));
  }

  // Archive: adding the region changed the plug-in's data: the session captures it for the song.
  expect(pump(se, s, now, [&] { return !s.ara.empty() && !s.ara[0].archive.empty(); }), label("the plug-in's archive reaches the song"));
  const std::string saved = s.ara.empty() ? std::string() : s.ara[0].archive;
  expect(saved.rfind("ara1:", 0) == 0, label("kept as ara1:<base64>"));
  if (const char* out = std::getenv("GL_ARA_PROJECT_OUT"); out && std::string(format) == "clap") {  // a project for app / CLI checks
    std::FILE* fp = std::fopen(out, "wb");
    if (fp) {
      const std::string text = jsonStringify(songToJson(s, false), 2);
      std::fwrite(text.data(), 1, text.size(), fp);
      std::fclose(fp);
    }
  }

  // Save and reload: the project file keeps the document; a fresh session restores it.
  const std::string json = jsonCompact(songToJson(s, false));
  Json parsed;
  Song back;
  std::string perr;
  expect(jsonParse(json, parsed) && songFromJson(parsed, back, &perr) && back.ara == s.ara, label("the project file keeps the ARA document"));
  se.reset();
  expect(se.document(cls->type) == nullptr, label("closing drops the document"));
  now = 0;
  (void)se.update(back, now);
  expect(se.info(cls->type).state == ara::DocState::Ready, label("the reloaded project restores the archive"));
  const RenderResult out2 = renderSong(back);
  Song refMoved = f.s;
  for (auto& c : refMoved.playlist)
    if (c.id == f.clip) c.start += s.beatTicks();
  expect(maxDiff(out2, renderSong(refMoved)) < 1e-4, label("the reloaded project plays the same"));

  // Undo: the song's archive goes back: the document is rebuilt from it.
  Song undone = back;
  undone.ara[0].archive.clear();
  for (auto& c : undone.playlist)
    if (c.id == f.clip) c.start -= s.beatTicks();
  const uint64_t g0 = se.generation();
  (void)se.update(undone, now);
  expect(se.generation() != g0 && se.info(cls->type).state == ara::DocState::Ready, label("an undone archive rebuilds the document"));

  // Missing plug-in: the song keeps the document untouched and the clip plays unedited.
  Song missing = back;
  missing.ara[0].type = std::string(format) + ":not-installed-here";
  se.reset();
  (void)se.update(missing, now);
  expect(se.info(missing.ara[0].type).state == ara::DocState::Missing, label("a missing plug-in is reported as missing"));
  expect(!se.rendersClip(missing, f.clip), label("its clip is not played through ARA"));
  expect(maxDiff(renderSong(missing), renderSong(refMoved)) < 1e-4, label("the clip plays unedited, as Gridline plays it"));
  expect(missing.ara[0].archive == saved || !missing.ara[0].archive.empty(), label("its archive stays in the project"));

  // A collaborator's archive still arriving.
  Song waiting = back;
  waiting.ara[0].archive = std::string(kPendingStatePrefix) + "Audio/0123.glstate";
  se.reset();
  (void)se.update(waiting, now);
  expect(se.info(cls->type).state == ara::DocState::Waiting, label("an archive on its way: waiting, the clip unedited"));

  // Unlink: the clip leaves the document; the document goes with its last clip.
  Song un = back;
  expect(ara::unlinkClip(un, f.clip) && un.ara.empty(), label("Remove edits unlinks the clip"));
  (void)se.update(un, now);
  expect(se.infos().empty(), label("no documents left"));
  se.reset();
  se.uninstall();
  expect(ara::assertCount() == 0, label("the plug-in reported no ARA API misuse"));
  if (ara::assertCount()) std::printf("# last assert: %s\n", ara::lastAssert().c_str());
}

}  // namespace

int main() {
  gDir = gl::test::hermeticTestEnv("k91_ara");
  if (const char* out = std::getenv("GL_ARA_PROJECT_OUT"); out && *out) {  // its audio next to it (kept)
    const std::string o = out;
    const auto slash = o.find_last_of('/');
    if (slash != std::string::npos) gDir = o.substr(0, slash);
  }
  expect(ara::tempoEntriesValid({{0, 0}, {0.5, 1}}) && !ara::tempoEntriesValid({{0, 0}}), "tempo map rule");
  runFormat("clap", GRIDLINE_ARA_CLAP);
  runFormat("vst3", GRIDLINE_ARA_VST3);
  runSession("clap", GRIDLINE_ARA_CLAP);
  runSession("vst3", GRIDLINE_ARA_VST3);
  return finish();
}
