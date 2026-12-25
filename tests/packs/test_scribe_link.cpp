// Gridline - Scribe in the song (K-84 phase 5): the structured model in projects and collaboration,
// the clip link (plays the take, bypass, bounce, pitched / reversed / warped clips), undo per op,
// the shared-analysis seeding rule, the plugin gl.scribe, rendering under an audio thread that never
// waits or allocates, and MIDI export. Silent: offline renders only.
//   gridline_test_scribe_link                    the tests
//   gridline_test_scribe_link --write-voice <wav>  writes the synthetic sung phrase the app tests use
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <new>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "../../src/core/HeldFeatures.h"
#include "../../src/collab/Crdt.cpp"
#include "../../src/core/Automation.h"
#include "../../src/core/Document.h"
#include "../../src/core/MidiFile.h"
#include "../../src/core/Platform.h"
#include "../../src/core/Project.h"
#include "../../src/engine/Export.h"
#include "../../src/engine/Render.h"
#include "../../src/engine/pitch/AnalysisFile.h"
#include "../../src/engine/pitch/ScribeLink.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/scribe/scribe.h"
#include "../Check.h"
#include "scribe_synth.h"

// ---- allocations made on the audio thread (counted while tAudio is set on that thread) ----
namespace {
thread_local bool tAudio = false;
std::atomic<long> gAudioAllocs{0};
}  // namespace
void* operator new(size_t n) {
  if (tAudio) gAudioAllocs.fetch_add(1);
  void* p = std::malloc(n ? n : 1);
  if (!p) throw std::bad_alloc();
  return p;
}
void* operator new[](size_t n) {
  if (tAudio) gAudioAllocs.fetch_add(1);
  void* p = std::malloc(n ? n : 1);
  if (!p) throw std::bad_alloc();
  return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
void operator delete[](void* p, size_t) noexcept { std::free(p); }
#include "../AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

namespace fs = std::filesystem;
namespace lk = gl::pitch::link;
namespace sc = gl::pitch::scribe;
namespace gc = gl::collab;
using namespace gl;

namespace {

std::string gDir;
constexpr double kSr = 48000;

std::string writeVoice(const std::string& path, double seconds, uint64_t seed, bool stereo, double detune = 0) {
  scribe_synth::Opts o;
  o.seed = seed;
  o.seconds = seconds;
  o.detune = detune;  // the singer's own tuning, semitones off A4 = 440
  o.sr = kSr;
  const scribe_synth::Voice v = scribe_synth::sing(o);
  AudioBuffer b(stereo ? 2 : 1, v.x.size());
  for (size_t c = 0; c < b.channels; ++c)
    for (size_t i = 0; i < v.x.size(); ++i) b.data[c * b.frames + i] = v.x[i] * (c ? 0.8f : 1.0f);
  fs::create_directories(fs::path(path).parent_path());
  writeWavFile(path, b, static_cast<int>(kSr), 32);
  return path;
}

ObjectId addAudioClip(Song& s, const std::string& path, double secs) {
  Channel ch;
  ch.id = s.allocateId();
  ch.name = fs::path(path).stem().string();
  ch.plugin = defaultPluginState("gl.sampler");
  ch.plugin.data = path;
  ch.mixerTrack = s.masterId();
  ch.audioClip = true;
  s.channels.push_back(ch);
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Audio;
  c.source = ch.id;
  c.start = 0;
  c.length = static_cast<Tick>(std::llround(secs * s.tempo / 60.0 * s.ppq));
  s.playlist.push_back(c);
  return c.id;
}

// Drives the service for one owner as the app's tick does, until `done(model, status)` or the time is up.
template <class F>
bool pump(const std::string& owner, const SamplePtr& src, sc::Model& m, F done, int ms = 120000) {
  lk::Service& svc = lk::Service::get();
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (std::chrono::steady_clock::now() < end) {
    sc::Model wb;
    if (svc.update(owner, src, m, &wb)) m = wb;
    if (done(m, svc.status(owner))) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
  }
  return false;
}

bool seeded(const sc::Model& m, const lk::Status&) { return !m.notes.empty(); }
bool takeReady(const sc::Model& m, const lk::Status& st) { return !m.notes.empty() && (st.takeReady || !st.edited) && st.phase == lk::Phase::Ready; }

double maxDiff(const AudioBuffer& a, const AudioBuffer& b) {
  if (a.frames != b.frames || a.channels != b.channels) return 1e9;
  double d = 0;
  for (size_t i = 0; i < a.data.size(); ++i) d = std::max(d, static_cast<double>(std::fabs(a.data[i] - b.data[i])));
  return d;
}
double rms(const AudioBuffer& a) {
  double e = 0;
  for (float v : a.data) e += static_cast<double>(v) * v;
  return a.data.empty() ? 0 : std::sqrt(e / static_cast<double>(a.data.size()));
}
double rmsDiff(const AudioBuffer& a, const AudioBuffer& b) {
  double e = 0;
  const size_t n = std::min(a.data.size(), b.data.size());
  for (size_t i = 0; i < n; ++i) e += (static_cast<double>(a.data[i]) - b.data[i]) * (static_cast<double>(a.data[i]) - b.data[i]);
  return n ? std::sqrt(e / static_cast<double>(n)) : 0;
}

AudioBuffer render(const Song& s) {
  RenderOptions ro;
  ro.sampleRate = static_cast<int>(kSr);
  return renderSong(s, ro);
}

std::string readText(const std::string& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

// ---------------------------------------------------------------- 1. old projects ----
void testOldProjects() {
  int files = 0;
  for (const char* name : {"tests/fixtures/k255_lanes.gridline.json", "tests/fixtures/k446_automated.gridline.json", "tests/fixtures/k460_old_links.gridline.json",
                           "tests/fixtures/terrace_v077.gridline.json"}) {
    Song s;
    std::string err;
    if (!loadProject(name, s, &err)) {
      std::printf("  (could not load %s: %s)\n", name, err.c_str());
      continue;
    }
    ++files;
    const std::string a = projectToText(s);
    Song s2;
    loadProjectText(a, name, s2);
    const std::string b = projectToText(s2);
    expect(a == b, (std::string("old project saves the same bytes twice: ") + name).c_str());
    expect(a.find("\"scribe\"") == std::string::npos && a.find("\"model\"") == std::string::npos,
           (std::string("old project: no Scribe keys appear: ") + name).c_str());
    // a link added and removed again leaves the project byte for byte as it was
    for (Clip& c : s2.playlist)
      if (c.kind == ClipKind::Audio) c.scribe = lk::newClipLinkText();
    for (Channel& ch : s2.channels) ch.plugin.model = "{\"v\":1}";
    const std::string withLinks = projectToText(s2);
    for (Clip& c : s2.playlist) c.scribe.clear();
    for (Channel& ch : s2.channels) ch.plugin.model.clear();
    expect(projectToText(s2) == a, (std::string("a link added and removed leaves the bytes as they were: ") + name).c_str());
    if (!s2.channels.empty()) expect(withLinks != a, (std::string("the links themselves are saved: ") + name).c_str());
  }
  expect(files >= 3, "old project fixtures read");
  Song e = makeEmptySong();
  addAudioClip(e, "/nowhere/x.wav", 1.0);
  const std::string et = projectToText(e);
  expect(et.find("\"model\"") == std::string::npos && et.find("\"scribe\"") == std::string::npos, "a plugin without a model and a clip without a link write no keys");
}

// ---------------------------------------------------------------- 2. project round trip ----
sc::Model smallModel(int n) {
  sc::Model m;
  m.src = {"abcdef0123456789", kSr, 480000, 1};
  m.ana.key = "0011223344556677";
  m.ana.file = "Audio/" + std::string(64, 'a') + ".glpitch";
  for (int i = 0; i < n; ++i) {
    sc::NoteEdit e;
    e.id = "a." + sc::idBase36(static_cast<uint64_t>(i));
    e.t0 = i * 20000, e.t1 = i * 20000 + 15000;
    e.orig = e.pitch = 60.25f + static_cast<float>(i % 5);
    m.notes.push_back(e);
  }
  return m;
}

void testRoundTrip() {
  Song s = makeEmptySong();
  const std::string wav = writeVoice(gDir + "/rt/voice.wav", 2.0, 3, false);
  const ObjectId clip = addAudioClip(s, wav, 2.0);
  sc::Model m = smallModel(12);
  m.notes[3].pitch += 2;
  m.notes[5].gainDb = -4.5f;
  m.notes[7].curve = {{0, 0.1f}, {300, -0.25f}};
  lk::ClipLink l;
  l.bypass = true;
  s.clip(clip)->scribe = lk::clipLinkText(l, m);
  Channel sch;
  sch.id = s.allocateId();
  sch.name = "Scribe";
  sch.plugin = defaultPluginState(packs::scribe::kType);
  sch.plugin.data = wav;
  sch.plugin.model = jsonCompact(sc::toJson(m));
  sch.mixerTrack = s.masterId();
  s.channels.push_back(sch);
  const std::string text = projectToText(s);
  expect(text.find("\"scribe\":") != std::string::npos || text.find("\"scribe\": {") != std::string::npos, "the clip link is saved");
  Song r;
  expect(loadProjectText(text, gDir + "/rt/p.gridline", r), "the project loads back");
  const Clip* rc = r.clip(clip);
  const Channel* rch = r.channel(sch.id);
  expect(rc && rc->scribe == s.clip(clip)->scribe, "clip link: the same compact text after a save and a load");
  expect(rch && rch->plugin.model == sch.plugin.model, "plugin model: the same compact text after a save and a load");
  expect(rch && rch->plugin == sch.plugin && rc && *rc == *s.clip(clip), "plugin state and clip compare equal after the round trip");
  expect(projectToText(r) == text, "the project saves the same bytes again");
  sc::Model back;
  bool by = false;
  expect(rc && lk::clipModel(rc->scribe, back, &by) && by && back.notes.size() == 12 && back.notes[3].pitch == m.notes[3].pitch &&
             back.notes[7].curve.size() == 2 && back.ana.file == m.ana.file,
         "the model reads back with its edits, bypass and shared analysis name");
  // the model is an object in the file (not a string)
  Json j;
  jsonParse(text, j);
  bool objectModel = false, objectLink = false;
  if (const Json* chs = j.find("channels"))
    for (const Json& c : chs->array)
      if (const Json* p = c.find("plugin"); p && p->text("type") == packs::scribe::kType) objectModel = p->find("model") && p->find("model")->is(Json::Type::Object);
  if (const Json* pl = j.find("playlist"))
    for (const Json& c : pl->array)
      if (const Json* o = c.find("scribe")) objectLink = o->is(Json::Type::Object) && o->find("model") && o->find("model")->is(Json::Type::Object);
  expect(objectModel && objectLink, "model and link are JSON objects in the project file");
}

// ---------------------------------------------------------------- 3. collaboration ----
struct Peer {
  gc::Replica r;
  gc::SiteId site;
  uint64_t t;
  Peer(gc::SiteId s, uint64_t t0) : site(s), t(t0) {}
  std::vector<gc::Op> edit(const Song& s) {
    std::vector<gc::Op> ops;
    r.diff({"song"}, songToJson(s), site, [&] { return ++t; }, ops);
    return ops;
  }
  void apply(const std::vector<gc::Op>& ops, gc::SiteId s) {
    for (const gc::Op& op : ops) r.apply(op, s);
  }
  Song song() const {
    Song s;
    songFromJson(r.materialize({"song"}), s);
    return s;
  }
};

void testCollab() {
  Song s = makeEmptySong();
  const std::string wav = writeVoice(gDir + "/co/voice.wav", 2.0, 4, false);
  const ObjectId clip = addAudioClip(s, wav, 2.0);
  const sc::Model m = smallModel(8);
  s.clip(clip)->scribe = lk::clipLinkText(lk::ClipLink{}, m);
  Channel sch;
  sch.id = s.allocateId();
  sch.name = "Scribe";
  sch.plugin = defaultPluginState(packs::scribe::kType);
  sch.plugin.data = wav;
  sch.plugin.model = jsonCompact(sc::toJson(m));
  sch.mixerTrack = s.masterId();
  s.channels.push_back(sch);
  Peer A(2, 1000), B(3, 1000), C(1, 10);
  {
    std::vector<gc::Op> base;
    C.r.diff({"song"}, songToJson(s), C.site, [&] { return ++C.t; }, base);
    for (const auto& op : base) C.r.apply(op, C.site);
    A.apply(base, C.site);
    B.apply(base, C.site);
  }
  // inline: the model's notes are nodes of the shared document (never one string, never a .glstate file)
  const gc::Node* deepClip = A.r.find({"song", "playlist", "#" + std::to_string(clip), "scribe", "model", "notes", "a.3", "orig"});
  const gc::Node* deepPlug = A.r.find({"song", "channels", "#" + std::to_string(sch.id), "plugin", "model", "notes", "a.3", "orig"});
  expect(deepClip && deepPlug, "clip link and plugin model are inline objects in the shared document, note by note");
  auto clipModelOf = [&](const Song& x) {
    sc::Model k;
    lk::clipModel(x.clip(clip)->scribe, k);
    return k;
  };
  auto plugModelOf = [&](const Song& x) {
    sc::Model k;
    Json j;
    jsonParse(x.channel(sch.id)->plugin.model, j);
    sc::fromJson(j, k);
    return k;
  };
  auto setClip = [&](Song& x, const sc::Model& k) {
    lk::ClipLink l;
    lk::parseClipLink(x.clip(clip)->scribe, l);
    x.clip(clip)->scribe = lk::clipLinkText(l, k);
  };
  // two peers edit different notes (and on the plugin, different fields of one note) at once
  Song sa = A.song(), sb = B.song();
  sc::Model ma = clipModelOf(sa), mb = clipModelOf(sb);
  ma.notes[1].pitch += 2;
  mb.notes[4].gainDb = -6;
  setClip(sa, ma), setClip(sb, mb);
  sc::Model pa = plugModelOf(sa), pb = plugModelOf(sb);
  pa.notes[2].formant = 1.5f;
  pb.notes[2].drift = 0.25f;
  sa.channel(sch.id)->plugin.model = jsonCompact(sc::toJson(pa));
  sb.channel(sch.id)->plugin.model = jsonCompact(sc::toJson(pb));
  const auto oa = A.edit(sa), ob = B.edit(sb);
  A.apply(oa, A.site), A.apply(ob, B.site);
  B.apply(ob, B.site), B.apply(oa, A.site);
  const Song ra = A.song(), rb = B.song();
  const sc::Model ca = clipModelOf(ra), cb = clipModelOf(rb);
  expect(ra.clip(clip)->scribe == rb.clip(clip)->scribe, "collab: both peers end with the same clip link");
  expect(std::fabs(ca.notes[1].pitch - m.notes[1].pitch - 2) < 1e-3 && ca.notes[4].gainDb == -6, "collab: different notes edited at once are both kept");
  const sc::Model qa = plugModelOf(ra);
  expect(qa.notes[2].formant == 1.5f && qa.notes[2].drift == 0.25f && ra.channel(sch.id)->plugin.model == rb.channel(sch.id)->plugin.model,
         "collab: one note of the plugin's model, different fields: both kept");
  // the same note and field: the later writer wins on both
  Song fa = ra, fb = rb;
  sc::Model xa = clipModelOf(fa), xb = clipModelOf(fb);
  xa.notes[1].pitch = 70, xb.notes[1].pitch = 72;
  setClip(fa, xa), setClip(fb, xb);
  const auto ga = A.edit(fa);
  B.t = A.t + 10;
  const auto gb = B.edit(fb);
  A.apply(ga, A.site), A.apply(gb, B.site);
  B.apply(gb, B.site), B.apply(ga, A.site);
  expect(clipModelOf(A.song()).notes[1].pitch == 72 && clipModelOf(B.song()).notes[1].pitch == 72, "collab: the same note and field: the later write wins");
  // the bypass switch and the model are separate registers
  Song ba = A.song(), bb = B.song();
  {
    lk::ClipLink l;
    lk::parseClipLink(ba.clip(clip)->scribe, l);
    l.bypass = true;
    ba.clip(clip)->scribe = lk::clipLinkText(l);
  }
  sc::Model yb = clipModelOf(bb);
  yb.notes[0].gainDb = 3;
  setClip(bb, yb);
  const auto ha = A.edit(ba), hb = B.edit(bb);
  A.apply(ha, A.site), A.apply(hb, B.site);
  B.apply(hb, B.site), B.apply(ha, A.site);
  bool byA = false;
  sc::Model za;
  lk::clipModel(A.song().clip(clip)->scribe, za, &byA);
  expect(byA && za.notes[0].gainDb == 3 && A.song().clip(clip)->scribe == B.song().clip(clip)->scribe, "collab: bypass on one computer and a note edit on another: both kept");
}

// ---------------------------------------------------------------- 4. undo per op ----
void testUndo() {
  Song s = makeEmptySong();
  const std::string wav = writeVoice(gDir + "/un/voice.wav", 1.0, 5, false);
  const ObjectId clip = addAudioClip(s, wav, 1.0);
  Document d(s);
  const size_t p0 = d.history().position();
  const sc::Model m = smallModel(6);
  d.editClip(clip, "edit notes", [&](Clip& c) { c.scribe = lk::clipLinkText(lk::ClipLink{}, m); });
  const std::string t1 = d.song().clip(clip)->scribe;
  // a drag: three moves with one merge key are one step
  const uint64_t key = lk::ops::mergeKey("p", {"a.1"});
  for (int k = 0; k < 3; ++k) {
    sc::Model x;
    lk::clipModel(d.song().clip(clip)->scribe, x);
    lk::ops::movePitch(x, {"a.1"}, 0.25);
    d.editClip(clip, "move pitch", [&](Clip& c) { c.scribe = lk::clipLinkText(lk::ClipLink{}, x); }, key);
  }
  d.endGesture();
  const std::string t2 = d.song().clip(clip)->scribe;
  sc::Model x2;
  lk::clipModel(t2, x2);
  expect(std::fabs(x2.notes[1].pitch - m.notes[1].pitch - 0.75f) < 1e-4, "undo: the drag moved the note three times");
  sc::Model x3 = x2;
  lk::ops::setGain(x3, "a.2", -9);
  d.editClip(clip, "note level", [&](Clip& c) { c.scribe = lk::clipLinkText(lk::ClipLink{}, x3); });
  const std::string t3 = d.song().clip(clip)->scribe;
  lk::ClipLink l;
  lk::parseClipLink(t3, l);
  l.bypass = true;
  d.editClip(clip, "bypass note edits", [&](Clip& c) { c.scribe = lk::clipLinkText(l); });
  expect(d.history().position() == p0 + 4, "undo: link, drag, level and bypass are four steps");
  d.undo();
  expect(d.song().clip(clip)->scribe == t3, "undo: bypass undone alone");
  d.undo();
  expect(d.song().clip(clip)->scribe == t2, "undo: the level undone alone");
  d.undo();
  expect(d.song().clip(clip)->scribe == t1, "undo: the whole drag undone in one step");
  d.undo();
  expect(d.song().clip(clip)->scribe.empty(), "undo: the link itself undone (the clip plays as before)");
  d.redo();
  d.redo();
  expect(d.song().clip(clip)->scribe == t2, "redo: the steps come back in order");
  // the plugin form: setPluginState-like edits of PluginState::model, one step each
  Song s2 = makeEmptySong();
  Channel ch;
  ch.id = s2.allocateId();
  ch.plugin = defaultPluginState(packs::scribe::kType);
  ch.plugin.data = wav;
  ch.mixerTrack = s2.masterId();
  s2.channels.push_back(ch);
  Document d2(s2);
  const size_t q0 = d2.history().position();
  d2.editChannel(ch.id, "move notes up", [&](Channel& c) { c.plugin.model = jsonCompact(sc::toJson(m)); });
  sc::Model y = m;
  lk::ops::movePitch(y, {}, 1);
  d2.editChannel(ch.id, "move notes up", [&](Channel& c) { c.plugin.model = jsonCompact(sc::toJson(y)); });
  expect(d2.history().position() == q0 + 2, "undo (plugin): one step per edit");
  d2.undo();
  expect(d2.song().channel(ch.id)->plugin.model == jsonCompact(sc::toJson(m)), "undo (plugin): the last edit undone alone");
  // ops at their edges
  sc::Model z = m;
  z.notes[0].locked = true;
  lk::ops::movePitch(z, {}, 200);
  expect(z.notes[0].pitch == m.notes[0].pitch && z.notes[1].pitch == 127, "ops: a locked note stays, pitch clamps at 127");
  lk::ops::resetNotes(z, {});
  expect(z.notes[1].pitch == z.notes[1].orig && lk::modelNeutral(z), "ops: reset gives a neutral model");
}

// ---------------------------------------------------------------- 5. the clip link plays ----
void testClipLink() {
  lk::Service& svc = lk::Service::get();
  const std::string wav = writeVoice(gDir + "/cl/voice.wav", 6.0, 11, true);
  Song s = makeEmptySong();
  s.tempo = 120;
  const ObjectId clip = addAudioClip(s, wav, 6.0);
  const AudioBuffer plain = render(s);
  expect(rms(plain) > 1e-3, "the plain clip plays");
  // a new link (no notes yet) plays exactly as before
  s.clip(clip)->scribe = lk::newClipLinkText();
  expect(maxDiff(render(s), plain) == 0, "a fresh link without notes plays the original bit for bit");
  // analysis and seeding through the service
  const SamplePtr raw = sampleCache().get(wav);
  sc::Model m;
  lk::clipModel(s.clip(clip)->scribe, m);
  const int analysedBefore = svc.analysesDone();
  const bool ok = pump(lk::clipOwner(clip), raw, m, seeded);
  expect(ok && m.notes.size() >= 3, ("the service analyses and seeds the clip's notes (" + std::to_string(m.notes.size()) + ")").c_str());
  expect(svc.analysesDone() == analysedBefore + 1, "one analysis");
  const std::string shared = (fs::path(gDir) / "proj" / m.ana.file).string();
  expect(m.ana.file.rfind("Audio/", 0) == 0 && fs::exists(shared), "the analysis is a shared file in the project's Audio folder");
  expect(m.src.id == lk::soundId(*raw) && m.src.frames == static_cast<int64_t>(raw->frames()), "the model names its sound by content");
  s.clip(clip)->scribe = lk::clipLinkText(lk::ClipLink{}, m);
  expect(maxDiff(render(s), plain) == 0, "a seeded link without edits plays the original bit for bit");
  // an edit: every note up two semitones
  lk::ops::movePitch(m, {}, 2.0);
  s.clip(clip)->scribe = lk::clipLinkText(lk::ClipLink{}, m);
  const auto t0 = std::chrono::steady_clock::now();
  expect(pump(lk::clipOwner(clip), raw, m, takeReady), "the edited take renders on the worker");
  std::printf("  take rendered in %.2f s (6 s stereo)\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
  const SamplePtr take = svc.take(lk::clipOwner(clip), m, raw, true);  // an offline caller waits for the file
  if (!take) {
    expect(false, "the take is a cached file as long as the source");
    return;
  }
  expect(take->frames() == raw->frames() && take->path.rfind(svc.takesDir(), 0) == 0, "the take is a cached file as long as the source");
  const AudioBuffer edited = render(s);
  expect(rmsDiff(edited, plain) > 0.05 * rms(plain), "the linked clip plays the edited take (it differs from the original)");
  // the take played as a plain file sounds the same (that is what Bounce makes)
  auto withFile = [&](Song x, const std::string& file) {
    x.clip(clip)->scribe.clear();
    x.channel(x.clip(clip)->source)->plugin.data = file;
    return x;
  };
  expect(maxDiff(edited, render(withFile(s, take->path))) == 0, "linked clip == the take as the clip's file (bounce plays the same)");
  // bypass: the original, bit for bit
  {
    Song b = s;
    lk::ClipLink l;
    lk::parseClipLink(b.clip(clip)->scribe, l);
    l.bypass = true;
    b.clip(clip)->scribe = lk::clipLinkText(l);
    expect(maxDiff(render(b), plain) == 0, "bypass plays the original bit for bit");
  }
  // reversed, pitched and warped clips play the edited take through the same steps as the file
  struct Variant {
    const char* name;
    std::function<void(Clip&)> f;
  };
  const std::vector<Variant> vars = {
      {"reversed", [](Clip& c) { c.reverse = true; }},
      {"pitched", [](Clip& c) { c.pitch = 300; }},
      {"stretched", [](Clip& c) { c.stretch = 1.25; }},
      {"windowed", [](Clip& c) { c.audioStart = 0.7, c.audioEnd = 4.2; }},
      {"warped", [](Clip& c) {
         c.warp = {WarpMarker{1, 0.0, 0.0}, WarpMarker{2, 2.0, 2.4}, WarpMarker{3, 6.0, 6.0}};
       }},
  };
  for (const Variant& v : vars) {
    Song a = s;
    v.f(*a.clip(clip));
    Song ref = withFile(a, take->path);
    Song orig = a;
    orig.clip(clip)->scribe.clear();
    const AudioBuffer ra = render(a);
    const double d = maxDiff(ra, render(ref));
    expect(d == 0, (std::string(v.name) + " clip: plays the edited take as it would play the file (max diff " + std::to_string(d) + ")").c_str());
    expect(rmsDiff(ra, render(orig)) > 0.02 * rms(ra), (std::string(v.name) + " clip: the edit is heard").c_str());
  }
  // a channel whose file changed: the take no longer fits and the new file plays
  {
    const std::string other = writeVoice(gDir + "/cl/other.wav", 3.0, 12, true);
    Song o = s;
    o.channel(o.clip(clip)->source)->plugin.data = other;
    Song plainOther = o;
    plainOther.clip(clip)->scribe.clear();
    expect(maxDiff(render(o), render(plainOther)) == 0, "another file under the link: the file plays, not a stale take");
  }
}

// ---------------------------------------------------------------- 6. seeding only from the shared file ----
void testSharedSeeding() {
  lk::Service& svc = lk::Service::get();
  const std::string wav = writeVoice(gDir + "/sh/voice.wav", 4.0, 21, false);
  const SamplePtr raw = sampleCache().get(wav);
  // peer A analyses and seeds; its model names the shared file
  sc::Model a;
  expect(pump("clip:9001", raw, a, seeded), "peer A seeds");
  const std::string file = (fs::path(gDir) / "proj" / a.ana.file).string();
  // peer B (another project folder) gets A's model without notes, its file not there yet
  const std::string projB = gDir + "/projB";
  fs::create_directories(projB);
  svc.setFolders(projB, gDir + "/cacheB");
  sc::Model b;
  b.src = a.src;
  b.ana = a.ana;
  const int analysed = svc.analysesDone();
  for (int k = 0; k < 200; ++k) {
    sc::Model wb;
    if (svc.update("clip:9002", raw, b, &wb)) b = wb;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  expect(b.notes.empty() && svc.status("clip:9002").phase == lk::Phase::Waiting, "peer B waits for the shared file (never seeds from its own analysis)");
  expect(svc.analysesDone() == analysed, "peer B analyses nothing itself");
  // the file arrives (as a collaborator's audio does)
  fs::create_directories(fs::path(projB) / "Audio");
  fs::copy_file(file, fs::path(projB) / a.ana.file, fs::copy_options::overwrite_existing);
  expect(pump("clip:9002", raw, b, seeded), "peer B seeds once the file is there");
  expect(jsonCompact(sc::toJson(a)) == jsonCompact(sc::toJson(b)), "both peers seed the same notes from the same file");
  // a damaged file is refused (no seeding from garbage)
  {
    std::ofstream f((fs::path(projB) / "Audio" / (std::string(64, 'b') + ".glpitch")).string(), std::ios::binary);
    f << "not an analysis";
  }
  sc::Model c;
  c.src = a.src;
  c.ana = a.ana;
  c.ana.file = "Audio/" + std::string(64, 'b') + ".glpitch";
  pump("clip:9003", raw, c, [](const sc::Model&, const lk::Status& st) { return st.phase == lk::Phase::Failed; }, 20000);
  expect(c.notes.empty() && svc.status("clip:9003").phase == lk::Phase::Failed, "a damaged shared file is refused");
  // a name that is not a safe shared name is never opened
  sc::Model e;
  e.src = a.src;
  e.ana = a.ana;
  e.ana.file = "Audio/../../etc/passwd";
  pump("clip:9004", raw, e, [](const sc::Model&, const lk::Status&) { return false; }, 200);
  expect(e.notes.empty() && svc.status("clip:9004").phase == lk::Phase::Waiting, "an unsafe shared name is never read");
  svc.setFolders(gDir + "/proj", gDir + "/cache");
}

// ---------------------------------------------------------------- 7. the plugin ----
struct GenRun {
  std::unique_ptr<Generator> g;
  ChannelAux aux;
  PluginState st;
};

std::vector<float> runGen(GenRun& r, double seconds, int block, bool playing, double tempo = 120) {
  const int n = static_cast<int>(seconds * kSr);
  std::vector<float> out(static_cast<size_t>(2 * n), 0.f);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = tempo;
  ctx.ppq = 96;
  ctx.playing = playing;
  TempoMap map;  // song mode, as the engine hands it over (0.8.0: a follow-mode Scribe plays in song mode only)
  map.setConstant(tempo, 96);
  ctx.songMap = &map;
  std::vector<float> L(static_cast<size_t>(block)), R(static_cast<size_t>(block));
  for (int at = 0; at < n; at += block) {
    const int m = std::min(block, n - at);
    std::fill(L.begin(), L.end(), 0.f);
    std::fill(R.begin(), R.end(), 0.f);
    ctx.tick = static_cast<double>(at) / kSr * tempo / 60.0 * 96;
    ctx.jumped = at == 0;
    r.g->process(r.st, r.aux, ctx, L.data(), R.data(), m);
    for (int i = 0; i < m; ++i) out[static_cast<size_t>(2 * (at + i))] = L[static_cast<size_t>(i)], out[static_cast<size_t>(2 * (at + i) + 1)] = R[static_cast<size_t>(i)];
  }
  return out;
}

double peak(const std::vector<float>& v) {
  double p = 0;
  for (float x : v) p = std::max(p, static_cast<double>(std::fabs(x)));
  return p;
}
bool finite(const std::vector<float>& v) {
  for (float x : v)
    if (!std::isfinite(x)) return false;
  return true;
}

void testPlugin() {
  const PluginInfo* pi = findPlugin(packs::scribe::kType);
  expect(pi && pi->kind == PluginKind::Generator && pi->params.size() == packs::scribe::PCount && pi->presets.size() == 8,
         "gl.scribe: a generator with its parameters and 8 presets (K-481 batch 12)");
  GenRun r;
  r.g = packs::createGenerator(packs::scribe::kType);
  expect(r.g != nullptr, "gl.scribe: created");
  r.st = defaultPluginState(packs::scribe::kType);
  packs::prepareAux(r.st, r.aux);
  expect(peak(runGen(r, 0.5, 256, true)) == 0, "gl.scribe: no audio, silence");
  const std::string wav = writeVoice(gDir + "/pl/voice.wav", 3.0, 31, true);
  r.st.data = wav;
  packs::prepareAux(r.st, r.aux);
  const std::vector<float> a = runGen(r, 2.0, 256, true);
  expect(peak(a) > 0.01 && finite(a), "gl.scribe: plays its audio in time with the song");
  {
    GenRun x, y;
    x.g = packs::createGenerator(packs::scribe::kType), y.g = packs::createGenerator(packs::scribe::kType);
    x.st = y.st = r.st;
    packs::prepareAux(x.st, x.aux), packs::prepareAux(y.st, y.aux);
    expect(runGen(x, 2.0, 64, true) == runGen(y, 2.0, 512, true), "gl.scribe: block-size invariant");
  }
  // follows the song position: started at beat 2 it plays the audio from its start there
  {
    GenRun x;
    x.g = packs::createGenerator(packs::scribe::kType);
    x.st = r.st;
    x.st.params[packs::scribe::PStartBeat] = 2;  // 1 s at 120 BPM
    packs::prepareAux(x.st, x.aux);
    const std::vector<float> o = runGen(x, 1.5, 256, true);
    std::vector<float> first(o.begin(), o.begin() + static_cast<long>(2 * 0.99 * kSr));
    expect(peak(first) == 0 && peak(o) > 0.01, "gl.scribe: the start beat places the audio in the song");
  }
  {
    // stopped after playing: a short fade-out (no click), then silence
    const std::vector<float> st = runGen(r, 0.5, 256, false);
    const std::vector<float> after(st.begin() + static_cast<long>(2 * 0.02 * kSr), st.end());
    expect(peak(after) == 0, "gl.scribe: stopped transport, silence after a short fade (follow mode)");
  }
  // note mode: a note plays the audio from its start
  {
    GenRun x;
    x.g = packs::createGenerator(packs::scribe::kType);
    x.st = r.st;
    x.st.params[packs::scribe::PFollow] = 0;
    packs::prepareAux(x.st, x.aux);
    expect(peak(runGen(x, 0.3, 256, true)) == 0, "gl.scribe (notes): silent without a note");
    x.g->noteOn(1, 60, 1.f, 0);
    expect(peak(runGen(x, 0.5, 256, true)) > 0.01, "gl.scribe (notes): a note plays the audio");
  }
  // extremes stay finite
  {
    GenRun x;
    x.g = packs::createGenerator(packs::scribe::kType);
    x.st = r.st;
    for (size_t k = 0; k < x.st.params.size(); ++k) x.st.params[k] = static_cast<float>(pi->params[k].max);
    packs::prepareAux(x.st, x.aux);
    expect(finite(runGen(x, 0.5, 256, true)), "gl.scribe: parameters at their maximum, finite output");
    for (size_t k = 0; k < x.st.params.size(); ++k) x.st.params[k] = static_cast<float>(pi->params[k].min);
    expect(finite(runGen(x, 0.5, 256, true)), "gl.scribe: parameters at their minimum, finite output");
  }
  // an old, short parameter list gets the defaults
  {
    PluginState old;
    old.type = packs::scribe::kType;
    old.params = {0.f};
    normalizePluginState(old);
    expect(old.params.size() == packs::scribe::PCount && old.params[packs::scribe::PFollow] == 1.f, "gl.scribe: a short state is filled with defaults");
  }
  // the plugin with a model: seeded, edited, its take plays; bypass plays the audio
  {
    sc::Model m;
    const SamplePtr raw = sampleCache().get(wav);
    expect(pump(lk::pluginOwner(wav), raw, m, seeded), "gl.scribe: the service seeds the plugin's notes");
    lk::ops::movePitch(m, {}, -3);
    expect(pump(lk::pluginOwner(wav), raw, m, takeReady), "gl.scribe: the edited take renders");
    GenRun x, y;
    x.g = packs::createGenerator(packs::scribe::kType), y.g = packs::createGenerator(packs::scribe::kType);
    x.st = r.st;
    x.st.model = jsonCompact(sc::toJson(m));
    y.st = x.st;
    y.st.params[packs::scribe::PBypass] = 1;
    packs::prepareAux(x.st, x.aux), packs::prepareAux(y.st, y.aux);
    expect(x.aux.sample(0) && x.aux.sample(0) != x.aux.sample(1) && x.aux.sample(0)->path.rfind(lk::Service::get().takesDir(), 0) == 0, "gl.scribe: the program gets the take");
    const std::vector<float> et = runGen(x, 2.0, 256, true), by = runGen(y, 2.0, 256, true);
    double d = 0;
    for (size_t i = 0; i < et.size(); ++i) d = std::max(d, static_cast<double>(std::fabs(et[i] - by[i])));
    expect(d > 0.01 && runGen(y, 2.0, 256, true) == a, "gl.scribe: the take plays; bypassed, the audio itself");
    expect(x.g->latencySamples() == 0, "gl.scribe: no latency");
  }
}

// ---------------------------------------------------------------- 8. rendering under load ----
void testRenderUnderLoad() {
  lk::Service& svc = lk::Service::get();
  const std::string wav = writeVoice(gDir + "/ld/voice.wav", 16.0, 41, true);
  const SamplePtr raw = sampleCache().get(wav);
  sc::Model m;
  expect(pump(lk::pluginOwner(wav), raw, m, seeded), "load: seeded");
  lk::ops::movePitch(m, {}, 1.5);
  PluginState st = defaultPluginState(packs::scribe::kType);
  st.data = wav;
  st.model = jsonCompact(sc::toJson(m));
  // the "programs": one before the take (the source), one after it; the audio thread picks up the newest
  auto first = std::make_shared<ChannelAux>();
  {
    SampleCache::NonBlocking app;  // built as the app builds its programs: never waits for the take
    packs::prepareAux(st, *first);  // nothing rendered yet: the source
  }
  expect(first->sample(0) == first->sample(1), "load: before the render, the program plays the source");
  std::atomic<ChannelAux*> live{first.get()};
  std::atomic<bool> stop{false};
  std::atomic<long> blocks{0}, slow{0}, over{0};
  std::atomic<double> worst{0};
  std::atomic<bool> heardTake{false};
  std::unique_ptr<Generator> g = packs::createGenerator(packs::scribe::kType);
  const int block = 256;
  const double budget = block / kSr;  // seconds of audio per block
  std::thread audio([&] {
    std::vector<float> L(block), R(block);
    ProcessContext ctx;
    ctx.sampleRate = kSr;
    ctx.tempo = 120;
    ctx.ppq = 96;
    ctx.playing = true;
    int64_t at = 0;
    g->process(st, *live.load(), ctx, L.data(), R.data(), block);  // warm up (first-call statics)
    tAudio = true;
    while (!stop.load()) {
      ChannelAux* aux = live.load(std::memory_order_acquire);
      ctx.tick = static_cast<double>(at % static_cast<int64_t>(15 * kSr)) / kSr * 2.0 * 96;
      ctx.jumped = false;
      std::fill(L.begin(), L.end(), 0.f);
      std::fill(R.begin(), R.end(), 0.f);
      const auto t0 = std::chrono::steady_clock::now();
      g->process(st, *aux, ctx, L.data(), R.data(), block);
      const double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      if (dt > worst.load()) worst.store(dt);
      if (dt > budget * 0.5) slow.fetch_add(1);
      if (dt >= budget) over.fetch_add(1);
      if (aux->sample(0) != aux->sample(1)) heardTake.store(true);
      blocks.fetch_add(1);
      at += block;
      std::this_thread::sleep_for(std::chrono::microseconds(static_cast<int>(budget * 1e6 * 0.25)));  // runs faster than real time
    }
    tAudio = false;
  });
  const auto t0 = std::chrono::steady_clock::now();
  const bool done = pump(lk::pluginOwner(wav), raw, m, takeReady);
  const double renderSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  auto second = std::make_shared<ChannelAux>();
  packs::prepareAux(st, *second);  // the next program: the take
  live.store(second.get(), std::memory_order_release);
  std::this_thread::sleep_for(std::chrono::milliseconds(80));
  stop.store(true);
  audio.join();
  std::printf("  render under load: %.2f s for 16 s stereo; %ld blocks on the audio thread, worst %.3f ms (budget %.2f ms), %ld over half the budget, %ld allocations\n",
              renderSec, blocks.load(), worst.load() * 1e3, budget * 1e3, slow.load(), gAudioAllocs.load());
  expect(done, "load: the take finished while the audio thread ran");
  expect(gAudioAllocs.load() == 0, "load: the audio thread never allocated while the take rendered and swapped in");
  expect(heardTake.load(), "load: the audio thread picked up the take from the next program");
#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define GL_SCRIBE_SANITIZED 1
#endif
#endif
#ifndef GL_SCRIBE_SANITIZED
  // (wall-clock time, as a render holding up the audio thread would cost it: one block over its
  // duration is the system stopping the thread once (a NetBSD VM: one of 16 at 10 ms); held up by the
  // render, block after block would be, user decision 0.7.9)
  std::printf("  blocks at or over their duration: %ld\n", over.load());
  expect(over.load() <= 1 && worst.load() < 4 * budget, "load: no audio block held up while rendering (at most one over its duration, none past 4x)");
#endif
}

// ---------------------------------------------------------------- 9. MIDI export ----
void testMidi() {
  sc::Model m;
  m.src = {"x", 48000, 480000, 1};
  auto note = [&](const char* id, double a, double b, float p) {
    sc::NoteEdit n;
    n.id = id;
    n.t0 = static_cast<int64_t>(a * 48000), n.t1 = static_cast<int64_t>(b * 48000);
    n.orig = p, n.pitch = p;
    m.notes.push_back(n);
  };
  note("a.0", 0.5, 1.0, 60.2f);
  note("a.1", 1.0, 1.5, 63.9f);
  note("a.2", 2.0, 3.0, 67.0f);
  note("a.3", 3.0, 3.5, 70.0f);
  m.notes[1].pitch = 62.0f;   // moved
  m.notes[3].on = false;      // deleted: not exported
  m.notes[2].o0 = 24000;      // starts 0.5 s later
  TempoMap map;
  map.setConstant(120, 96);
  const MidiFileData d = lk::modelToMidi(m, map, 96, 0, 0, 1, "Vocal");
  expect(d.tracks.size() == 1 && d.tracks[0].notes.size() == 3, "MIDI: one track, deleted notes left out");
  if (d.tracks.size() == 1 && d.tracks[0].notes.size() == 3) {
    const auto& n = d.tracks[0].notes;
    expect(n[0].start == 96 && n[0].length == 96 && n[0].pitch == 60, "MIDI: a note at its time (0.5 s = beat 1 at 120 BPM), length, key");
    expect(n[1].pitch == 62, "MIDI: a moved note at its target pitch");
    expect(n[2].start == 480 && n[2].length == 96 && n[2].pitch == 67, "MIDI: a note's timing edit moves it");
  }
  const std::vector<uint8_t> bytes = encodeMidi(d);
  MidiFileData back;
  expect(parseMidi(bytes, back) && !back.tracks.empty() && back.tracks[0].notes.size() == 3 && back.tracks[0].notes[2].start == 480,
         "MIDI: the file reads back");
  {
    // with pitch bend: a line sung 20 ct sharp with a 0.5 st vibrato on note 1, flat on the moved note 2
    pitch::MelodicAnalysis an;
    an.sampleRate = 48000, an.hop = 480, an.frames = 480000;
    an.f0.assign(1000, 0.f), an.centre.assign(1000, 0.f);
    for (int i = 50; i < 100; ++i) {
      an.centre[static_cast<size_t>(i)] = 60.2f;
      an.f0[static_cast<size_t>(i)] = 60.2f + 0.5f * static_cast<float>(std::sin(i * 0.6));
    }
    for (int i = 100; i < 150; ++i) an.f0[static_cast<size_t>(i)] = an.centre[static_cast<size_t>(i)] = 63.9f;
    for (int i = 200; i < 350; ++i) an.f0[static_cast<size_t>(i)] = an.centre[static_cast<size_t>(i)] = 67.0f;
    const MidiFileData b = lk::modelToMidi(m, map, 96, 0, 0, 1, "Vocal", &an);
    const auto& cs = b.tracks[0].ctls;
    bool rpn = false;
    int range = 0;
    for (size_t i = 0; i + 2 < cs.size(); ++i)
      if (cs[i].controller == 101 && cs[i].value == 0 && cs[i + 1].controller == 100 && cs[i + 1].value == 0 && cs[i + 2].controller == 6)
        rpn = true, range = cs[i + 2].value;
    expect(rpn && range == 2, "MIDI bends: the bend range (RPN 0) is written, 2 semitones for a line within 1 st");
    // the bend through note 1 (ticks 96..192): it swings round +20 ct; note 2 (192..288): centred
    double lo = 1e9, hi = -1e9, mean = 0;
    int k = 0, flat = 0, n2 = 0;
    for (const MidiCtl& c : cs) {
      if (c.controller != kMidiPitchBend) continue;
      const double semis = (c.value - 8192) / 8192.0 * range;
      if (c.tick >= 96 && c.tick < 190) lo = std::min(lo, semis), hi = std::max(hi, semis), mean += semis, ++k;
      if (c.tick >= 192 && c.tick < 288) ++n2, flat += std::fabs(semis) < 0.01;
    }
    if (k) mean /= k;
    std::printf("  MIDI bends: note 1 %.2f .. %.2f st (mean %+.2f over %d), note 2 %d of %d centred\n", lo, hi, mean, k, flat, n2);
    expect(k > 5 && hi > 0.5 && lo < -0.1 && mean > 0.05 && mean < 0.35, "MIDI bends: note 1 carries its vibrato round its 20 ct");
    expect(n2 <= 1 && flat == n2, "MIDI bends: the moved note (sung flat line) is centred on its key");
    expect(!cs.empty() && cs.back().controller == kMidiPitchBend && cs.back().value == 8192, "MIDI bends: centred again after the last note");
    MidiFileData back2;
    int bendsBack = 0;
    if (parseMidi(encodeMidi(b), back2))
      for (const auto& t : back2.tracks)
        for (const MidiCtl& c : t.ctls) bendsBack += c.controller == kMidiPitchBend;
    expect(bendsBack > 5, "MIDI bends: the file reads back with its bends");
    const MidiFileData plain = lk::modelToMidi(m, map, 96, 0, 0, 1, "Vocal");
    expect(plain.tracks[0].ctls.empty(), "MIDI: no bends unless asked");
  }
  // a clip in the song: placed at the clip, from its window
  Song s = makeEmptySong();
  s.tempo = 120;
  const std::string wav = writeVoice(gDir + "/mi/voice.wav", 1.0, 51, false);
  const ObjectId clip = addAudioClip(s, wav, 1.0);
  Clip* c = s.clip(clip);
  c->start = 384;        // bar 2
  c->audioStart = 0.5;   // from half a second in
  c->scribe = lk::clipLinkText(lk::ClipLink{}, m);
  MidiFileData cd;
  expect(lk::clipNotesToMidi(s, *c, cd) && cd.tracks.size() == 1 && !cd.tracks[0].notes.empty() && cd.tracks[0].notes[0].start == 384,
         "MIDI (clip): notes placed where the clip plays them");
}

}  // namespace

int main(int argc, char** argv) {
  gl::held::offerScribeForDevelopment();  // Scribe is held for 0.8.0: this test checks its engine and editor
  if (argc >= 3 && std::string(argv[1]) == "--write-voice") {
    // --write-voice <wav> [seconds] [detune, semitones off A4 = 440]
    writeVoice(argv[2], argc >= 4 ? std::atof(argv[3]) : 6.0, 7, true, argc >= 5 ? std::atof(argv[4]) : 0.0);
    return fs::exists(argv[2]) ? 0 : 1;
  }
  gDir = (fs::temp_directory_path() / ("gl_scribe_link_" + std::to_string(gl::platform::processId()))).string();
  fs::remove_all(gDir);
  fs::create_directories(gDir + "/proj/Audio");
  lk::Service::get().setFolders(gDir + "/proj", gDir + "/cache");
  testOldProjects();
  testRoundTrip();
  testCollab();
  testUndo();
  testMidi();
  testClipLink();
  testSharedSeeding();
  testPlugin();
  testRenderUnderLoad();
  lk::Service::get().waitIdle(30000);
  std::error_code ec;
  fs::remove_all(gDir, ec);
  return finish();
}
