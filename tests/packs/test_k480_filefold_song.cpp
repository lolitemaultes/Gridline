// K-480 Q6, step 2: the project's choice to play a 5.1 / 7.1 file folded to stereo (SurroundSettings::foldFiles).
// Default OFF (user decision 12-18): a project without the choice loads, saves and sounds exactly as before.
//  - saved only when used; old projects (no key) load with nothing folded; it round-trips;
//  - the engine plays a chosen file folded (identical to a stereo file of the fold-down) and the others
//    as their first two channels; changing the choice is heard at the next build (the decoded file is
//    dropped from the cache, not kept);
//  - one undo step each way (surround::setFileFolded), none when nothing changes;
//  - moving or relinking a file keeps its choice; the list never counts as a file reference;
//  - collaboration: the choice reaches the other side and the replicas converge.
// Silent; no audio device.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include "../Check.h"
#include "../collab/CollabSim.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/PluginParams.h"
#include "core/Project.h"
#include "core/ProjectInterop.h"
#include "core/flp/FlpExport.h"
#include "core/XmExport.h"
#include "core/Song.h"
#include "core/SurroundOps.h"
#include "engine/Export.h"
#include "engine/Freeze.h"
#include "engine/Render.h"
#include "engine/SampledInstrument.h"
#include "engine/Sample.h"
#include "engine/ProvenanceRender.h"
#include "engine/Spatial.h"
#include "engine/Program.h"
#include "engine/TrackReceiptPass.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

constexpr int kRate = 44100;
constexpr size_t kFrames = kRate / 2;

std::string tmp(const std::string& name) { return (fs::temp_directory_path() / ("gl_k480_fold2_" + name)).string(); }

AudioBuffer tones(int channels) {
  AudioBuffer b(static_cast<size_t>(channels), kFrames);
  for (size_t i = 0; i < kFrames; ++i)
    for (int c = 0; c < channels; ++c)
      b.at(static_cast<size_t>(c), i) =
          static_cast<float>(0.3 * std::sin(6.283185307179586 * (200.0 + 150.0 * c) * static_cast<double>(i) / kRate));
  return b;
}

// The 5.1 file, a stereo file of its fold-down, and a stereo file of its first two channels (32-bit float: exact).
struct Files {
  std::string surround, folded, front;
};
Files writeFiles() {
  Files f{tmp("s51.wav"), tmp("folded.wav"), tmp("front.wav")};
  const AudioBuffer src = tones(6);
  writeWavFile(f.surround, src, kRate, 32);
  writeWavFile(f.folded, foldForFormat(src, ExportFormat::Mp3), kRate, 32);
  AudioBuffer front(2, kFrames);
  std::copy(src.data.begin(), src.data.begin() + 2 * kFrames, front.data.begin());
  writeWavFile(f.front, front, kRate, 32);
  return f;
}

// One sampler channel holding `sample`, one audio clip of it, straight to the Master.
Song fileSong(const std::string& sample) {
  Song s = makeEmptySong();
  Channel ch;
  ch.id = s.allocateId();
  ch.name = "File";
  ch.plugin = defaultPluginState("gl.sampler");
  ch.plugin.data = sample;
  ch.mixerTrack = s.masterId();
  s.channels.push_back(ch);
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Audio;
  c.source = ch.id;
  c.start = 0;
  c.length = s.barTicks();
  s.playlist.push_back(c);
  return s;
}

AudioBuffer render(const Song& s, bool clearCache = true) {
  if (clearCache) sampleCache().clear();
  RenderOptions o;
  o.sampleRate = kRate;
  o.tail = 0;
  return renderSong(s, o);
}

double peak(const AudioBuffer& b) {
  double p = 0;
  for (float v : b.data) p = std::max(p, static_cast<double>(std::fabs(v)));
  return p;
}

void testSave() {
  Song plain = makeEmptySong();
  const std::string plainText = projectToText(plain);
  expect(plainText.find("foldFiles") == std::string::npos && plainText.find("\"surround\"") == std::string::npos,
         "save: a project that never folded a file writes no surround key (as before)");
  Song s = makeEmptySong();
  s.surround.foldFiles = {"/music/a.wav", "/music/b.wav"};  // (kept sorted)
  expect(!s.surround.isDefault(), "save: a folded file makes the surround settings non-default");
  expect(!(s.surround == plain.surround), "save: and they compare different");
  const std::string text = projectToText(s);
  expect(text.find("\"foldFiles\"") != std::string::npos, "save: the list is written");
  Song back;
  std::string err;
  expect(loadProjectText(text, "", back, &err), "load: reads back");
  expect(back.surround.foldFiles == s.surround.foldFiles && back.surround == s.surround, "load: the list round-trips");
  expect(back.surround.folds("/music/a.wav") && !back.surround.folds("/music/c.wav"), "load: folds() answers per file");
  Song old;
  expect(loadProjectText(plainText, "", old, &err) && old.surround.foldFiles.empty(), "load: an old project folds nothing");
  // Junk: a non-array, non-string entries and empty strings are ignored.
  Json j;
  jsonParse(text, j);
  if (auto it = j.object.find("surround"); it != j.object.end()) {
    Json* su = &it->second;
    Json arr = Json::makeArray();
    arr.array.push_back(Json::makeNumber(3));
    arr.array.push_back(Json::makeString(""));
    arr.array.push_back(Json::makeString("/x.wav"));
    su->object["foldFiles"] = arr;
  }
  Song junk;
  expect(loadProjectText(jsonStringify(j), "", junk, &err) && junk.surround.foldFiles == std::vector<std::string>{"/x.wav"},
         "load: junk entries are dropped");
}

void testEngine(const Files& f) {
  const AudioBuffer plain = render(fileSong(f.surround));
  const AudioBuffer front = render(fileSong(f.front));
  expect(peak(plain) > 0.05 && plain.data == front.data, "engine: by default a 5.1 file plays its first two channels (as before)");
  Song s = fileSong(f.surround);
  s.surround.foldFiles = {f.surround};
  const AudioBuffer folded = render(s);
  const AudioBuffer ref = render(fileSong(f.folded));
  expect(peak(folded) > 0.05 && folded.data == ref.data, "engine: a chosen file plays folded, the same as a stereo file of its fold-down");
  expect(folded.data != plain.data, "engine: and differs from the front pair");
  // Changing the choice is heard at the next build, with the decoded file still in the cache.
  Song off = s;
  off.surround.foldFiles.clear();
  const AudioBuffer again = render(off, false);
  expect(again.data == plain.data, "engine: taking the choice back plays the front pair again (the cache does not keep the fold)");
  const AudioBuffer on2 = render(s, false);
  expect(on2.data == folded.data, "engine: and choosing it again plays the fold again");
  // A choice for another file changes nothing here.
  Song other = fileSong(f.surround);
  other.surround.foldFiles = {tmp("elsewhere.wav")};
  expect(render(other, false).data == plain.data, "engine: a choice for another file leaves this one alone");
  // The surround layout does not matter: the fold is about the file.
  Song on = s, onRef = fileSong(f.folded);
  on.surround.layout = onRef.surround.layout = SurroundLayout::S51;
  const AudioBuffer bed = render(on, false);
  expect(peak(bed) > 0.05 && bed.data == render(onRef, false).data, "engine: the fold plays the same with the project's surround on");
  sampleCache().setFolded({});
}


// A freeze is out of date when its own file's choice changes, not when another file's does; a choice kept for a file
// nothing uses any more, with this computer's folder in it, plays no part either.
void testFreeze(const Files& f) {
  Song s = fileSong(f.surround);
  Channel ch = s.channels[0];
  ch.id = s.allocateId();
  ch.plugin.data = f.front;
  s.channels.push_back(ch);
  const auto a = freeze::channelUnit(s.channels[0].id), b = freeze::channelUnit(s.channels[1].id);
  const std::string a0 = freeze::fingerprint(s, a), b0 = freeze::fingerprint(s, b);
  s.surround.foldFiles = {f.surround};
  expect(freeze::fingerprint(s, a) != a0, "freeze: folding the channel's own file makes its freeze out of date");
  expect(freeze::fingerprint(s, b) == b0, "freeze: folding one file leaves the other channels' freezes up to date");
  s.surround.foldFiles = {"/elsewhere/unused.wav"};
  expect(freeze::fingerprint(s, a) == a0, "freeze: a choice for a file the channel does not play changes nothing");
}

// Sampling a channel (Make a sampled instrument): its helper song plays the file as the project does.
void testSampled(const Files& f) {
  Song s = fileSong(f.surround);
  s.surround.foldFiles = {f.surround};
  const Song h = sampled::sourceSong(s, s.channels[0].id);
  expect(h.surround.folds(f.surround), "sampled instrument: a folded file is sampled folded");
  expect(h.surround.layout == SurroundLayout::Off, "sampled instrument: and in plain stereo");
}

// The cache itself: one path, plain then folded then plain, never sharing an entry across a change of choice;
// and a background read queued before the choice changed reads with the new choice.
void testCache(const Files& f) {
  SampleCache& c = sampleCache();
  c.clear();
  c.setFolded({});
  SamplePtr a = c.get(f.surround);
  c.setFolded({f.surround});
  expect(c.folded(f.surround), "cache: the choice is known");
  SamplePtr b = c.get(f.surround);
  c.setFolded({});
  SamplePtr d = c.get(f.surround);
  SamplePtr fold = loadSample(f.surround, SampleLoadOptions{true});
  SamplePtr plain = loadSample(f.surround);
  expect(a && b && d && fold && plain, "cache: all loaded");
  if (a && b && d && fold && plain) {
    expect(a->left == plain->left && a->right.vec() == plain->right.vec(), "cache: plain first: the front pair");
    expect(b != a && b->left == fold->left && b->right.vec() == fold->right.vec(), "cache: folded next: a new entry, the fold");
    expect(d != b && d->left == plain->left && d->right.vec() == plain->right.vec(), "cache: plain again: the front pair again");
  }
  // Queued for a background reader, then the choice changes before it runs.
  c.clear();
  c.pauseBackground(true);
  c.request(f.surround);
  c.setFolded({f.surround});
  c.pauseBackground(false);
  c.waitIdle();
  SamplePtr q = c.get(f.surround);
  expect(q && fold && q->left == fold->left, "cache: a queued read uses the choice made while it waited");
  c.setFolded({});
  c.clear();
}

// Every song reads its own choice: building or rendering another one while a project is open changes nothing for the
// open project, and a choice switched in the open project never reaches a build that is under way.
void testOwnChoice(const Files& f) {
  SampleCache& c = sampleCache();
  c.clear();
  c.setFolded({f.surround});  // the open project folds the file
  const SamplePtr open = c.get(f.surround);
  const uint64_t gen = c.generation();
  Song other = fileSong(f.surround);
  const AudioBuffer plain = render(other, false);
  expect(plain.data == render(fileSong(f.front), false).data, "own choice: a song that does not fold the file renders its front pair");
  expect(c.folded(f.surround) && c.get(f.surround) == open, "own choice: the open project still reads it folded, from the same entry");
  expect(c.generation() == gen + 2, "own choice: only the two files read count as news (no rebuild for a changed choice)");
  c.clear();
  c.setFolded({});  // the open project does not fold it; another song does
  other.surround.foldFiles = {f.surround};
  expect(render(other, false).data == render(fileSong(f.folded), false).data, "own choice: a song that folds it renders the fold");
  expect(!c.folded(f.surround), "own choice: and the open project still plays the front pair");
  // The open project switches while the other song reads.
  const SamplePtr fold = loadSample(f.surround, SampleLoadOptions{true});
  {
    const SampleCache::FoldScope scope({f.surround});
    c.setFolded({f.surround});
    c.setFolded({});
    c.clear();
    c.prefetch({f.surround, f.front, f.folded}, 3);
    size_t n = 0;
    c.bytes(&n);
    const SamplePtr got = c.get(f.surround);
    size_t after = 0;
    c.bytes(&after);
    expect(got && fold && got->left == fold->left && n == 3 && after == 3, "own choice: a switch in the open project does not reach the scope, nor its helpers");
    {
      const SampleCache::FoldScope inner({});
      expect(!c.folded(f.surround), "own choice: scopes nest");
    }
    expect(c.folded(f.surround), "own choice: and end");
  }
  expect(!c.folded(f.surround), "own choice: outside the scope the open project's choice counts again");
  c.clear();
}

// One copy of a file nobody folds; both readings while both are played; back to one when a choice is taken back.
void testBounded(const Files& f) {
  SampleCache& c = sampleCache();
  auto held = [&] {
    size_t n = 0;
    c.bytes(&n);
    return n;
  };
  c.setFolded({});
  c.clear();
  Song one = fileSong(f.surround), two = fileSong(f.surround);
  ProgramBuilder a, b;
  auto pa = a.build(one), pb = b.build(two);
  expect(held() == 1, "bounded: two songs that do not fold the file share one copy");
  two.surround.foldFiles = {f.surround};
  expect(c.setFolded({f.surround}) && !c.setFolded({f.surround}), "bounded: a changed choice is told once");
  pb = b.build(two);
  c.trim();
  expect(held() == 2, "bounded: with one of them folding it, one copy for each reading");
  two.surround.foldFiles.clear();
  c.setFolded({});
  pb = b.build(two);
  for (int i = 0; i < 4; ++i) pb = b.build(two);  // (the builder lets the last program's samples go)
  c.trim();
  expect(held() == 1, "bounded: the choice taken back, the folded copy leaves");
  pa.reset(), pb.reset();
  c.clear();
}

// An .xm and an .fl export, an audio export and the sample report of a song, each made on its own thread while the
// open project folds and unfolds the same file all the time: every one comes out as it does alone.
void testDuringToggle(const Files& f) {
  SampleCache& c = sampleCache();
  for (const bool folds : {false, true}) {
    Song s = fileSong(f.surround);
    if (folds) s.surround.foldFiles = {f.surround};
    const std::string t = folds ? "toggled meanwhile, a song that folds: " : "toggled meanwhile, a song that does not fold: ";
    auto xmOf = [&] {
      std::vector<uint8_t> out;
      xm::ExportReport r;
      std::string err;
      xm::exportXmBytes(s, out, r, {}, &err);
      return out;
    };
    auto fl = [&] {
      flp::ExportReport r;
      flp::Bytes out;
      flp::exportFlp(s, out, r, flp::ExportOptions{});
      return out;
    };
    auto report = [&] {
      std::vector<tap::Use> uses;
      receipt::PassOptions o;
      o.tapUses = &uses;
      const receipt::Measurement m = receipt::measure(s, o);
      std::string text = std::to_string(m.files.size());
      for (const auto& x : m.files) text += "|" + x.path + " " + std::to_string(x.seconds);
      return text + "|" + std::to_string(uses.size());
    };
    c.setFolded({});
    c.clear();
    const auto xm0 = xmOf();
    const auto fl0 = fl();
    const AudioBuffer audio0 = render(s, false);
    const std::string report0 = report();
    // Each reads the file as its song plays it: no other copy is made (the open project folds nothing here).
    auto oneCopy = [&](const char* what, const std::function<void()>& run) {
      c.clear();
      run();
      size_t n = 0;
      {
        const SampleCache::FoldScope own(s.surround.foldFiles);
        c.get(f.surround);
      }
      c.bytes(&n);
      expect(n == 1, (t + what + " makes one copy of the file (" + std::to_string(n) + ")").c_str());
    };
    oneCopy("the .xm export", [&] { xmOf(); });
    oneCopy("the .flp export", [&] { fl(); });
    oneCopy("the audio export", [&] { render(s, false); });
    oneCopy("the sample report", [&] { report(); });
    oneCopy("the export's recorder", [&] { prov::Recorder rec(s); });
    std::atomic<bool> stop{false};
    std::atomic<int> toggles{0};
    std::thread open([&] {
      for (bool on = false; !stop; on = !on) {
        c.setFolded(on ? std::vector<std::string>{f.surround} : std::vector<std::string>{});
        c.trim();
        c.get(f.surround);
        ++toggles;
      }
    });
    bool sameXm = true, sameFl = true, sameAudio = true, sameReport = true;
    for (int i = 0; i < 6 || toggles < 20; ++i) {
      sameXm = xmOf() == xm0 && sameXm, sameFl = fl() == fl0 && sameFl;
      sameAudio = render(s, false).data == audio0.data && sameAudio, sameReport = report() == report0 && sameReport;
    }
    stop = true;
    open.join();
    c.setFolded({});
    expect(xm0.size() > 1000 && sameXm, (t + "the .xm export is the same").c_str());
    expect(!fl0.empty() && sameFl, (t + "the .flp export is the same").c_str());
    expect(audio0.data == render(fileSong(folds ? f.folded : f.front), false).data && sameAudio, (t + "the audio export plays its own choice").c_str());
    expect(sameReport, (t + "the sample report is the same").c_str());
  }
  // The .xm file holds the samples themselves: the two songs' files differ.
  Song s = fileSong(f.surround);
  std::vector<uint8_t> plain, folded;
  xm::ExportReport r;
  xm::exportXmBytes(s, plain, r);
  s.surround.foldFiles = {f.surround};
  xm::exportXmBytes(s, folded, r);
  expect(plain != folded, "the .xm export holds the file as its song plays it");
  c.clear();
}

// Package (collect into a folder, named relative to the project): the choice follows the copied file.
void testPackage(const Files& f) {
  Song s = fileSong(f.surround);
  s.surround.foldFiles = {f.surround};
  const std::string dir = tmp("pkg");
  fs::remove_all(dir);
  const CollectReport r = collectFiles(s, dir + "/Samples", dir);
  const std::string now = s.channels[0].plugin.data;
  expect(r.error.empty() && now != f.surround, "package: the file is collected");
  expect(s.surround.folds(now) && s.surround.foldFiles.size() == 1, "package: the choice follows the collected file");
  fs::remove_all(dir);
}

// FL export: FL has no such choice; the report says so (and nothing is said for a project without it).
void testFlReport(const Files& f) {
  Song s = fileSong(f.surround);
  flp::ExportReport plain, folded;
  flp::Bytes out;
  flp::exportFlp(s, out, plain, flp::ExportOptions{});
  s.surround.foldFiles = {f.surround};
  flp::exportFlp(s, out, folded, flp::ExportOptions{});
  auto has = [](const flp::ExportReport& r) {
    for (const auto& [k, n] : r.counts)
      if (k.find("folded to stereo") != std::string::npos) return n;
    return 0;
  };
  expect(has(plain) == 0 && has(folded) == 1, "fl export: the report names the folded file (not exported)");
}

void testUndo(const Files& f) {
  Document d;
  d.reset(fileSong(f.surround));
  const std::string before = projectToText(d.song());
  expect(surround::setFileFolded(d, f.surround, true), "undo: folding is a step");
  expect(d.song().surround.folds(f.surround), "undo: the file is folded");
  expect(!surround::setFileFolded(d, f.surround, true), "undo: folding again is no step");
  expect(!surround::setFileFolded(d, "", true), "undo: an empty path is no step");
  expect(d.undo() && !d.song().surround.folds(f.surround) && projectToText(d.song()) == before,
         "undo: one undo restores the project exactly");
  expect(d.redo() && d.song().surround.folds(f.surround), "undo: redo folds again");
  expect(surround::setFileFolded(d, f.surround, false) && !d.song().surround.folds(f.surround), "undo: unfolding is a step");
  expect(projectToText(d.song()) == before, "undo: unfolding the only file leaves the project as it was saved before");
}

void testRelink() {
  Song s = fileSong("/old/place/s51.wav");
  s.surround.foldFiles = {"/old/place/s51.wav", "/old/place/unused.wav"};
  forEachFileRef(s, [](std::string& p) {
    if (p == "/old/place/s51.wav") p = "/new/place/s51.wav";
  });
  expect(s.surround.folds("/new/place/s51.wav") && !s.surround.folds("/old/place/s51.wav"),
         "relink: a moved file keeps its choice");
  expect(s.surround.folds("/old/place/unused.wav"), "relink: an entry for a file not moved stays");
  const auto refs = referencedFiles(s);
  expect(std::find(refs.begin(), refs.end(), "/old/place/unused.wav") == refs.end(),
         "relink: the list itself is not a file reference (not collected, not reported missing)");
}

// A peer's song text with its own folder masked (each computer keeps the shared files in its own folder), spelled as the
// song's JSON spells it: on Windows with backslashes, each written twice.
std::string sharedText(const sim::Peer& p) {
  std::string t = sim::songText(p);
  const std::string quoted = jsonCompact(Json::makeString(fs::path(p.folder).lexically_normal().string()));
  const std::string dir = quoted.substr(1, quoted.size() - 2);
  for (size_t at = t.find(dir); at != std::string::npos; at = t.find(dir, at)) t.replace(at, dir.size(), "@");
  return t;
}
// The file as this computer names it (its sampler's sample).
std::string fileOn(const sim::Peer& p) { return p.doc.song().channels.empty() ? std::string() : p.doc.song().channels[0].plugin.data; }

void testCollab(const Files& f) {
  sim::Clock clock;
  sim::Net net(481);
  sim::Peer a, b;
  a.label = "Alex";
  b.label = "Sam";
  a.id = collab::crypto::Identity::generate();
  b.id = collab::crypto::Identity::generate();
  a.doc.reset(fileSong(f.surround));
  a.folder = sim::tmpDir("k480f_a");
  b.folder = sim::tmpDir("k480f_b");
  std::string err;
  a.s = collab::Session::create(a.doc, sim::config(a.folder, a.id, a.label, &clock), &err);
  net.add(&a);
  b.s = collab::Session::join(b.doc, sim::config(b.folder, b.id, b.label, &clock), sim::ticketOf(*a.s), &err);
  a.s->admitMember(sim::memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  sim::settle(net, {&a, &b}, clock);
  expect(sharedText(a) == sharedText(b) && !fileOn(b).empty() && fileOn(b) != fileOn(a), "collab: joined (the file in each computer's own folder)");
  expect(surround::setFileFolded(b.doc, fileOn(b), true), "collab: folded on the second computer");
  sim::settle(net, {&a, &b}, clock);
  expect(a.doc.song().surround.folds(fileOn(a)), "collab: the choice reaches the other side, as that computer names the file");
  expect(a.doc.song().surround.foldFiles.size() == 1, "collab: one entry, not the other computer's path");
  expect(sharedText(a) == sharedText(b), "collab: the replicas converge");
  surround::setFileFolded(a.doc, fileOn(a), false);
  sim::settle(net, {&a, &b}, clock);
  expect(!b.doc.song().surround.folds(fileOn(b)) && b.doc.song().surround.foldFiles.empty() && sharedText(a) == sharedText(b),
         "collab: taking it back reaches the other side");
}

}  // namespace

int main() {
  const Files f = writeFiles();
  testSave();
  testEngine(f);
  testCache(f);
  testOwnChoice(f);
  testBounded(f);
  testDuringToggle(f);
  testFreeze(f);
  testSampled(f);
  testUndo(f);
  testPackage(f);
  testFlReport(f);
  testRelink();
  testCollab(f);
  for (const auto& p : {f.surround, f.folded, f.front}) fs::remove(p);
  return finish();
}
