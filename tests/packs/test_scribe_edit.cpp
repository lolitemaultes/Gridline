// Gridline - Scribe edit ops (K-84 phase 6, engine/pitch/ScribeOps.h): one check group per op the note
// editor, the MCP tool and Lua use (snap, pitch, correct to scale, fields, time, stretch, split, join,
// delete and restore, reset, scale, ids), each op's result normalized unchanged (every peer derives the
// same model), and two collaborators editing different notes of one clip at once (split on one, a
// pitch move and a delete on others). No audio.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "../../src/core/HeldFeatures.h"
#include "../../src/collab/Crdt.cpp"
#include "../../src/core/Document.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/ProjectScript.h"
#include "../../src/engine/pitch/ScribeCommands.h"
#include "../../src/core/Project.h"
#include "../../src/core/Song.h"
#include "../../src/engine/pitch/ScribeLink.h"
#include "../../src/engine/pitch/ScribeOps.h"
#include "../Check.h"

namespace gc = gl::collab;
using namespace gl;
namespace sc = gl::pitch::scribe;
namespace ed = gl::pitch::scribe::edit;
namespace lk = gl::pitch::link;

namespace {

constexpr double kSr = 48000;

// Notes 15000 samples long every 20000 (5000 apart), pitches 60.25 + i % 5.
sc::Model model(int n) {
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
std::string id(int i) { return "a." + sc::idBase36(static_cast<uint64_t>(i)); }
const sc::NoteEdit& note(const sc::Model& m, const std::string& i) { return m.notes[static_cast<size_t>(m.index(i))]; }
bool near(double a, double b, double e = 1e-4) { return std::fabs(a - b) <= e; }
// The model survives normalize unchanged (an op never leaves work for the peers' normalize).
bool stable(const sc::Model& m) {
  sc::Model k = m;
  sc::normalize(k);
  return jsonCompact(sc::toJson(k)) == jsonCompact(sc::toJson(m));
}

void testSnap() {
  sc::Model m = model(3);
  const sc::NoteEdit& n = m.notes[0];
  expect(near(ed::snapPitch(m, n, 61.4, ed::Snap::Off), 61.4), "snap off keeps the pitch");
  expect(near(ed::snapPitch(m, n, 61.4, ed::Snap::Semitone), 61.0), "snap semitone rounds to the semitone");
  expect(near(ed::snapPitch(m, n, 61.4, ed::Snap::Scale), 62.0) || near(ed::snapPitch(m, n, 61.4, ed::Snap::Scale), 60.0),
         "snap scale lands on C major (C# is not in it)");
  const ed::ChordAt am = [](const sc::NoteEdit&) {
    std::array<bool, 12> p{};
    p[9] = p[0] = p[4] = true;  // A minor
    return p;
  };
  expect(near(ed::snapPitch(m, n, 62.6, ed::Snap::Chord, am), 64.0), "snap chord lands on the chord's tones (E over D)");
  const ed::ChordAt none = [](const sc::NoteEdit&) { return std::array<bool, 12>{}; };
  expect(near(ed::snapPitch(m, n, 61.4, ed::Snap::Chord, none), ed::snapPitch(m, n, 61.4, ed::Snap::Scale)), "snap chord without a chord falls back to the scale");
  ed::Snap s;
  expect(ed::parseSnap("chord", s) && s == ed::Snap::Chord && std::string(ed::snapName(ed::Snap::Semitone)) == "semitone", "snap names parse and print");
  m.g.ref = 442;  // a sharp reference: semitone snap follows it
  const double off = 12 * std::log2(442.0 / 440.0);
  expect(near(ed::snapPitch(m, n, 61.2, ed::Snap::Semitone), 61 + off), "snap semitone follows the reference tuning");
}

void testPitch() {
  sc::Model m = model(4);
  expect(ed::setPitch(m, {id(1)}, 64.0) == 1 && near(note(m, id(1)).pitch, 64.0) && near(note(m, id(0)).pitch, 60.25), "setPitch moves only the note named");
  expect(ed::setPitch(m, {id(1)}, 64.0) == 0, "setPitch to the same pitch changes nothing");
  expect(ed::setPitch(m, {id(2)}, 500.0) == 1 && near(note(m, id(2)).pitch, 127.0), "setPitch clamps to 127");
  m.notes[3].locked = true;
  expect(ed::setPitch(m, {id(3)}, 50.0) == 0, "setPitch skips locked notes");
  sc::Model d = model(4);
  const std::vector<float> from = {d.notes[0].pitch, d.notes[1].pitch};
  // a drag: each frame applies from the start values, so the end equals one move of the total
  for (double semis : {0.4, 1.1, 1.7, 2.0}) ed::dragPitch(d, {id(0), id(1)}, from, semis, ed::Snap::Off);
  expect(near(d.notes[0].pitch, 62.25) && near(d.notes[1].pitch, 63.25), "dragPitch moves from the start values (+2 st, no snap)");
  sc::Model e = model(2);
  ed::dragPitch(e, {id(0)}, {e.notes[0].pitch}, 2.0, ed::Snap::Scale);
  expect(near(e.notes[0].pitch, 62.0), "dragPitch +2 st with scale snap lands on D");
  expect(stable(d) && stable(e), "pitch ops leave a normalized model");
}

void testCorrect() {
  sc::Model m = model(5);  // 60.25 61.25 62.25 63.25 64.25
  sc::Model half = m;
  expect(ed::correctToScale(half, {}, 0.5) == 5, "correct to scale (50 %) changes every note");
  expect(near(half.notes[0].pitch, 60.125), "correct 50 % moves half way (60.25 -> 60.125)");
  sc::Model full = m;
  ed::correctToScale(full, {}, 1.0);
  bool onScale = true;
  for (const sc::NoteEdit& n : full.notes) {
    const int pc = (static_cast<int>(std::lround(n.pitch)) % 12 + 12) % 12;
    onScale = onScale && near(n.pitch, std::round(n.pitch)) && ((0xAB5 >> pc) & 1);
  }
  expect(onScale, "correct 100 % lands every note exactly on C major");
  sc::Model sel = m;
  expect(ed::correctToScale(sel, {id(1)}, 1.0) == 1 && near(sel.notes[0].pitch, 60.25), "correct with a selection changes only it");
  sc::Model del = m;
  del.notes[2].on = false;
  ed::correctToScale(del, {}, 1.0);
  expect(near(del.notes[2].pitch, 62.25), "correct skips deleted notes");
  expect(stable(full), "correct leaves a normalized model");
}

void testFields() {
  sc::Model m = model(3);
  for (int f = 0; f < static_cast<int>(ed::Field::Count); ++f) {
    const ed::Field F = static_cast<ed::Field>(f);
    ed::Field back;
    expect(ed::parseField(ed::fieldName(F), back) && back == F && ed::parseField(ed::fieldKey(F), back) && back == F, "field names and keys parse");
    float lo, hi;
    ed::fieldRange(F, lo, hi);
    sc::Model k = m;
    ed::setField(k, {id(1)}, F, hi + 100);
    const float vhi = ed::fieldValue(note(k, id(1)), F);
    ed::setField(k, {id(1)}, F, lo - 100);
    const float vlo = ed::fieldValue(note(k, id(1)), F);
    expect(vhi <= hi + 1e-6f && vlo >= lo - 1e-6f && near(ed::fieldValue(note(k, id(0)), F), ed::fieldValue(note(m, id(0)), F)),
           "setField clamps to the range and touches only the note named");
  }
  sc::Model k = m;
  expect(ed::setField(k, {}, ed::Field::Level, -6) == 3 && near(k.notes[2].gainDb, -6), "setField with no ids sets every note");
  expect(ed::setField(k, {id(0)}, ed::Field::Drift, 0.25f) == 1 && near(k.notes[0].drift, 0.25), "drift");
  expect(ed::setField(k, {id(0)}, ed::Field::Vibrato, 1.5f) == 1 && near(k.notes[0].vib, 1.5), "vibrato");
  expect(ed::setField(k, {id(0)}, ed::Field::GlideIn, 0.08f) == 1 && near(k.notes[0].glideIn, 0.08), "transition");
  expect(ed::setField(k, {id(0)}, ed::Field::Formant, 3) == 1 && near(k.notes[0].formant, 3), "formant");
  expect(stable(k), "field ops leave a normalized model");
}

void testTime() {
  sc::Model m = model(4);  // gaps of 5000 samples
  sc::Model k = m;
  expect(ed::moveTime(k, {id(1)}, 2000) == 2000 && note(k, id(1)).o0 == 2000 && note(k, id(1)).o1 == 2000, "moveTime moves both edges");
  k = m;
  const int64_t got = ed::moveTime(k, {id(1)}, 20000);
  expect(got > 0 && got <= 5000 && ed::outEnd(note(k, id(1))) <= ed::outStart(note(k, id(2))), "moveTime stops at the next note");
  k = m;
  expect(ed::moveTime(k, {id(1), id(2)}, 4000) == 4000, "moveTime moves a selection together (the selected neighbour does not block)");
  k = m;
  expect(ed::moveTime(k, {id(0)}, -10000) == 0, "moveTime never moves before the take's start");
  k = m;
  const int64_t st = ed::stretch(k, id(1), 1, 3000);
  expect(st == 3000 && note(k, id(1)).o1 == 3000 && note(k, id(1)).o0 == 0, "stretch moves the end edge only");
  k = m;
  const int64_t sq = ed::stretch(k, id(1), 1, -15000);
  expect(sq > -15000 && ed::outEnd(note(k, id(1))) - ed::outStart(note(k, id(1))) >= 15000 / 4 - 1, "stretch keeps at least a quarter of the length");
  k = m;
  expect(ed::stretch(k, id(1), 0, -20000) >= -5000, "stretch's start edge stops at the previous note");
  expect(stable(k), "time ops leave a normalized model");
}

void testSplitJoin() {
  sc::Model m = model(3);
  m.notes[1].pitch = 63.0f;
  m.notes[1].gainDb = -3;
  m.notes[1].curve = {{0, 0.1f}, {6000, 0.3f}, {12000, -0.2f}};
  const std::string nid = ed::mintId(m, 7);
  expect(nid == "7.1" || nid.rfind("7.", 0) == 0, "mintId uses the site");
  sc::Model k = m;
  expect(ed::split(k, id(1), 20000 + 7000, nid), "split");
  expect(k.notes.size() == 4 && k.index(nid) == 2, "split adds the new note after the old one");
  const sc::NoteEdit& a = note(k, id(1));
  const sc::NoteEdit& b = note(k, nid);
  expect(a.t1 == 27000 && b.t0 == 27000 && b.t1 == 35000, "split cuts the source span at the point");
  expect(near(b.pitch, 63.0) && near(b.gainDb, -3) && near(b.orig, a.orig), "the new note keeps the old one's edits");
  expect(!a.curve.empty() && !b.curve.empty() && b.curve.front().t == 0, "split divides the drawn curve");
  expect(stable(k), "split leaves a normalized model");
  sc::Model tooShort = m;
  expect(!ed::split(tooShort, id(1), 20000 + 200, nid) && tooShort.notes.size() == 3, "split refuses a part under 20 ms");
  expect(!ed::split(tooShort, id(1), 27000, id(2)), "split refuses an id already used");
  sc::Model locked = m;
  locked.notes[1].locked = true;
  expect(!ed::split(locked, id(1), 27000, nid), "split refuses a locked note");
  expect(ed::nextNote(k, id(1)) == nid && ed::nextNote(k, id(2)).empty(), "nextNote");
  sc::Model j = k;
  expect(ed::join(j, id(1), nid) && j.notes.size() == 3 && note(j, id(1)).t1 == 35000, "join takes the next note's end");
  expect(near(note(j, id(1)).pitch, 63.0) && stable(j), "join keeps the first note's edits and a normalized model");
  expect(!ed::join(j, id(0), id(2)), "join refuses notes that do not follow each other");
  // split then join gives back the source span
  expect(note(j, id(1)).t0 == m.notes[1].t0 && note(j, id(1)).t1 == m.notes[1].t1, "split then join restores the span");
}

void testDeleteReset() {
  sc::Model m = model(3);
  expect(ed::setOn(m, {id(1)}, false) == 1 && !note(m, id(1)).on && m.notes.size() == 3, "delete keeps the note, silenced");
  expect(ed::noteAtSource(m, 27000, false).empty() && ed::noteAtSource(m, 27000, true) == id(1), "a deleted note is found only with deleted ones");
  expect(ed::setOn(m, {id(1)}, true) == 1 && note(m, id(1)).on, "restore");
  m.notes[0].pitch = 66, m.notes[0].drift = 0.2f, m.notes[0].o1 = 300, m.notes[0].curve = {{0, 1}};
  expect(ed::reset(m, {id(0)}) == 1, "reset changes the edited note");
  const sc::NoteEdit& n = note(m, id(0));
  expect(near(n.pitch, n.orig) && near(n.drift, 1) && n.o1 == 0 && n.curve.empty(), "reset brings every field back");
  expect(ed::reset(m, {}) == 0, "reset of unedited notes changes nothing");
  expect(stable(m), "delete and reset leave a normalized model");
  const std::vector<std::string> ex = ed::existing(m, {id(2), "zz", id(0)});
  expect(ex.size() == 2 && ex[0] == id(0), "existing: the notes that exist, in model order");
}

void testScale() {
  sc::Model m = model(1);
  ed::setScale(m, 9, true, 0x5AD);
  expect(m.g.key == 9 && m.g.minor && m.g.mask == 0x5AD, "setScale");
  expect(ed::scaleIndex(0x5AD) >= 0 && ed::scaleIndex(0x123) == -1 && ed::scales().size() >= 8, "the scales list");
  expect(near(ed::snapPitch(m, m.notes[0], 61.2, ed::Snap::Scale), 62.0) && near(ed::snapPitch(m, m.notes[0], 60.8, ed::Snap::Scale), 60.0), "A minor: C# snaps to the nearer of C and D");
  expect(ed::pitchName(60.0, false) == "C4" && ed::pitchName(69.0 - 0.14, true).find("A4") == 0, "pitch names");
}

// ---- two collaborators on one clip ----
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

// The commands the MCP tool and Lua run (ScribeCommands.h): one undo step each, errors without a change.
Song songWithClip(ObjectId& clip, ObjectId& chan, const sc::Model& m) {
  Song s = makeEmptySong();
  Channel ch;
  ch.id = s.allocateId();
  ch.name = "voice";
  ch.plugin = defaultPluginState("gl.sampler");
  ch.plugin.data = "/nowhere/voice.wav";
  ch.mixerTrack = s.masterId();
  ch.audioClip = true;
  s.channels.push_back(ch);
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Audio;
  c.source = ch.id;
  c.length = s.ppq * 8;
  c.scribe = lk::clipLinkText(lk::ClipLink{}, m);
  s.playlist.push_back(c);
  clip = c.id;
  Channel sch;
  sch.id = s.allocateId();
  sch.name = "Scribe";
  sch.plugin = defaultPluginState("gl.scribe");
  sch.plugin.data = "/nowhere/voice.wav";
  sch.plugin.model = jsonCompact(sc::toJson(m));
  sch.mixerTrack = s.masterId();
  s.channels.push_back(sch);
  chan = sch.id;
  return s;
}

void testCommands() {
  ObjectId clip = 0, chan = 0;
  Document d;
  d.reset(songWithClip(clip, chan, model(5)));
  auto call = [&](const std::string& json) {
    Json a;
    jsonParse(json, a);
    return sc::cmd::run(d, a);
  };
  auto clipModel = [&] {
    sc::Model k;
    lk::clipModel(d.song().clip(clip)->scribe, k);
    return k;
  };
  const std::string c = "{\"clip\": " + std::to_string(clip) + ", ";
  const size_t u0 = d.history().position();
  sc::cmd::Result r = call(c + "\"op\": \"list\"}");
  expect(r.ok && r.data.find("notes") && r.data.find("notes")->array.size() == 5 && d.history().position() == u0, "cmd list: the notes, no undo step");
  r = call(c + "\"op\": \"move_pitch\", \"notes\": [2], \"semitones\": 2}");
  expect(r.ok && near(note(clipModel(), id(1)).pitch, 63.25) && d.history().position() == u0 + 1, "cmd move_pitch: note 2 up 2 st, one undo step");
  r = call(c + "\"op\": \"set\", \"notes\": [1], \"field\": \"level\", \"value\": -6}");
  expect(r.ok && near(note(clipModel(), id(0)).gainDb, -6), "cmd set level");
  r = call(c + "\"op\": \"split\", \"notes\": [3], \"at\": 0.5}");
  expect(r.ok && clipModel().notes.size() == 6, "cmd split");
  r = call(c + "\"op\": \"join\", \"notes\": [3]}");
  expect(r.ok && clipModel().notes.size() == 5, "cmd join");
  r = call(c + "\"op\": \"delete\", \"notes\": [4]}");
  expect(r.ok && !clipModel().notes[3].on, "cmd delete");
  r = call(c + "\"op\": \"restore\", \"notes\": [4]}");
  expect(r.ok && clipModel().notes[3].on, "cmd restore");
  r = call(c + "\"op\": \"set_scale\", \"key\": \"A\", \"scale\": \"minor\"}");
  expect(r.ok && clipModel().g.key == 9 && clipModel().g.mask == 0x5AD, "cmd set_scale");
  r = call(c + "\"op\": \"correct\"}");
  bool onScale = r.ok;
  for (const sc::NoteEdit& n : clipModel().notes) {
    const int pc = ((static_cast<int>(std::lround(n.pitch)) - 9) % 12 + 12) % 12;
    onScale = onScale && near(n.pitch, std::round(n.pitch)) && ((0x5AD >> pc) & 1);
  }
  expect(onScale, "cmd correct: every note on A minor");
  r = call(c + "\"op\": \"reset\"}");
  expect(r.ok && near(clipModel().notes[0].pitch, clipModel().notes[0].orig), "cmd reset");
  const size_t u1 = d.history().position();
  expect(!call(c + "\"op\": \"move_pitch\", \"notes\": [9], \"semitones\": 1}").ok && d.history().position() == u1, "cmd: a missing note is refused, nothing changes");
  expect(!call(c + "\"op\": \"frobnicate\"}").ok && !call("{\"op\": \"list\"}").ok, "cmd: unknown ops and missing targets are refused");
  // a Scribe channel (its rack number)
  int num = 0;
  for (size_t i = 0; i < d.song().channels.size(); ++i)
    if (d.song().channels[i].id == chan) num = static_cast<int>(i) + 1;
  r = call("{\"channel\": " + std::to_string(num) + ", \"op\": \"set_pitch\", \"notes\": [1], \"value\": 65}");
  sc::Model pm;
  Json pj;
  jsonParse(d.song().channel(chan)->plugin.model, pj);
  sc::fromJson(pj, pm);
  expect(r.ok && near(pm.notes[0].pitch, 65), "cmd on a Scribe channel");
  expect(!call("{\"channel\": 1, \"op\": \"list\"}").ok, "cmd: a channel that is not Scribe is refused");
  d.undo();
  expect(d.history().position() == u1, "cmd: undo takes the call back");
  // Lua: project.scribe.run
  script::SimpleProjectHost host{d};
  script::Vm vm;
  script::openProjectApi(vm, host);
  const std::string code = "local r = project.scribe.run{clip = " + std::to_string(clip) +
                           ", op = 'move_pitch', notes = {1}, semitones = -1}\n"
                           "assert(#r.notes == 5 and r.changed == 1)\n"
                           "local l = project.scribe.run{clip = " + std::to_string(clip) + ", op = 'list'}\n"
                           "print(l.notes[1].pitch)";
  const float before = clipModel().notes[0].pitch;
  const script::ProjectRunResult lr = script::runProject(vm, host, code, "test", "script: scribe");
  expect(lr.ok && near(clipModel().notes[0].pitch, before - 1), "lua: project.scribe.run moves a note");
  const script::ProjectRunResult bad = script::runProject(vm, host, "project.scribe.run{op = 'list'}", "test", "script: scribe");
  expect(!bad.ok && bad.error.find("scribe:") != std::string::npos, "lua: a refused call raises an error");
}

void testCollab() {
  Song s = makeEmptySong();
  Channel ch;
  ch.id = s.allocateId();
  ch.name = "voice";
  ch.plugin = defaultPluginState("gl.sampler");
  ch.plugin.data = "/nowhere/voice.wav";
  ch.mixerTrack = s.masterId();
  ch.audioClip = true;
  s.channels.push_back(ch);
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Audio;
  c.source = ch.id;
  c.length = s.ppq * 8;
  s.playlist.push_back(c);
  const ObjectId clip = c.id;
  const sc::Model m = model(8);
  s.clip(clip)->scribe = lk::clipLinkText(lk::ClipLink{}, m);
  Peer A(2, 1000), B(3, 1000), C(1, 10);
  {
    std::vector<gc::Op> base;
    C.r.diff({"song"}, songToJson(s), C.site, [&] { return ++C.t; }, base);
    for (const auto& op : base) C.r.apply(op, C.site);
    A.apply(base, C.site);
    B.apply(base, C.site);
  }
  auto modelOf = [&](const Song& x) {
    sc::Model k;
    lk::clipModel(x.clip(clip)->scribe, k);
    return k;
  };
  auto setModel = [&](Song& x, const sc::Model& k) {
    lk::ClipLink l;
    lk::parseClipLink(x.clip(clip)->scribe, l);
    x.clip(clip)->scribe = lk::clipLinkText(l, k);
  };
  Song sa = A.song(), sb = B.song();
  sc::Model ma = modelOf(sa), mb = modelOf(sb);
  // A splits note 2 and moves note 5 up 2 semitones; B deletes note 6 and lowers note 3's level
  const std::string na = ed::mintId(ma, A.site);
  expect(ed::split(ma, id(2), 2 * 20000 + 7000, na), "collab: A splits a note");
  ed::dragPitch(ma, {id(5)}, {}, 2.0, ed::Snap::Off);
  ed::setOn(mb, {id(6)}, false);
  ed::setField(mb, {id(3)}, ed::Field::Level, -9);
  setModel(sa, ma), setModel(sb, mb);
  const auto oa = A.edit(sa), ob = B.edit(sb);
  A.apply(oa, A.site), A.apply(ob, B.site);
  B.apply(ob, B.site), B.apply(oa, A.site);
  const Song ra = A.song(), rb = B.song();
  expect(ra.clip(clip)->scribe == rb.clip(clip)->scribe, "collab: both peers end with the same notes");
  const sc::Model r = modelOf(ra);
  expect(r.notes.size() == 9 && r.index(na) >= 0, "collab: A's split is kept");
  expect(near(note(r, id(5)).pitch, m.notes[5].pitch + 2), "collab: A's pitch move is kept");
  expect(!note(r, id(6)).on && near(note(r, id(3)).gainDb, -9), "collab: B's delete and level are kept");
  expect(note(r, id(2)).t1 == 2 * 20000 + 7000 && note(r, na).t0 == 2 * 20000 + 7000, "collab: the split note's two halves meet");
  // B, not having seen the split, mints a different id: two splits never collide
  const std::string nb = ed::mintId(mb, B.site);
  expect(nb != na, "collab: ids minted on two sites differ");
}

// The ops added for the touch-up tools (relative drag, centre, Correct with drift, quantize, border,
// transition, even levels, humanize, reset by aspect, copy and paste edits, selection helpers,
// consonant owners, reference).
void testTouchUp() {
  {  // relative semitone drag keeps the note's cents; scale snap lands exactly
    sc::Model m = model(3);
    expect(ed::dragPitch(m, {id(0)}, {60.25f}, 1.3, ed::Snap::Semitone, {}, true) == 1 && near(note(m, id(0)).pitch, 61.25), "relative drag: +1.3 st moves one whole semitone, the 25 ct kept");
    expect(ed::dragPitch(m, {id(0)}, {60.25f}, -0.4, ed::Snap::Semitone, {}, true) == 1 && near(note(m, id(0)).pitch, 60.25), "relative drag: under half a step goes nowhere");
    ed::dragPitch(m, {id(1)}, {61.25f}, 1.3, ed::Snap::Semitone, {}, false);
    expect(near(note(m, id(1)).pitch, 63.0), "absolute drag (relative off) still rounds onto the semitone");
    ed::dragPitch(m, {id(2)}, {62.25f}, 1.0, ed::Snap::Scale, {}, true);
    expect(near(note(m, id(2)).pitch, 64.0) || near(note(m, id(2)).pitch, 62.0), "a scale snap lands exactly even when relative");
    expect(stable(m), "relative drag: the model is stable under normalize");
  }
  {  // centre: the double-click
    sc::Model m = model(3);
    expect(ed::centre(m, {id(0)}, ed::Snap::Off) == 1 && near(note(m, id(0)).pitch, 60.0), "centre: off snaps to the nearest semitone");
    m.g.ref = 444;
    ed::centre(m, {id(1)}, ed::Snap::Semitone);
    expect(near(note(m, id(1)).pitch, 61 + 12 * std::log2(444.0 / 440.0)), "centre: on the semitone of the reference tuning");
    m.notes[2].locked = true;
    expect(ed::centre(m, {id(2)}, ed::Snap::Semitone) == 0, "centre: locked notes stay");
  }
  {  // correct with drift: centres move, drift keep falls, the vibrato stays; skip notes edited by hand
    sc::Model m = model(4);
    ed::CorrectOpts o;
    o.centre = 1, o.drift = 0.6, o.snap = ed::Snap::Semitone;
    m.notes[3].pitch = 64.0f;  // edited by hand
    m.notes[1].vib = 1.4f;
    o.skipEdited = true;
    const int k = ed::correct(m, {}, o);
    expect(k == 2, "correct: two untouched notes changed, the hand-edited ones skipped");
    expect(near(note(m, id(0)).pitch, 60.0) && near(note(m, id(0)).drift, 0.4), "correct: centre on the grid, drift keep 1 - 0.6");
    expect(near(note(m, id(3)).pitch, 64.0) && near(note(m, id(3)).drift, 1.0), "correct: a note edited by hand is left alone");
    expect(near(note(m, id(1)).vib, 1.4), "correct: the vibrato is never touched");
    o.skipEdited = false, o.drift = 0.2;
    ed::correct(m, {id(0)}, o);
    expect(near(note(m, id(0)).drift, 0.4), "correct: a smaller drift amount never gives back drift already taken out");
    expect(ed::handEdited(note(m, id(0))) && !ed::handEdited(model(1).notes[0]), "handEdited: corrected yes, fresh no");
  }
  {  // quantize: starts to the grid by strength, joined notes stay joined, neighbours respected
    sc::Model m = model(4);
    // make notes 1 and 2 touch (1 ends where 2 starts)
    m.notes[1].t1 = 40000;
    auto grid = [](double s) { return std::round(s / 12000.0) * 12000.0; };
    const int k = ed::quantize(m, {}, grid, 1.0, true);
    expect(k == 2, "quantize: the two notes off the grid moved");
    for (const sc::NoteEdit& n : m.notes) expect(std::fmod(ed::outStart(n), 12000.0) == 0, "quantize: every start lands on the grid at 100 %");
    expect(ed::outEnd(note(m, id(1))) == ed::outStart(note(m, id(2))), "quantize: joined notes stay joined");
    expect(stable(m), "quantize: the model is stable under normalize");
    sc::Model h = model(4);
    ed::quantize(h, {id(1)}, grid, 0.5, true);
    expect(near(ed::outStart(note(h, id(1))), 20000 + 0.5 * (24000 - 20000)), "quantize: 50 % goes half the way");
    expect(ed::outEnd(note(h, id(1))) - ed::outStart(note(h, id(1))) == 15000, "quantize: a note not joined keeps its length");
    sc::Model l = model(3);
    l.notes[1].locked = true;
    expect(ed::quantize(l, {id(1)}, grid, 1.0, true) == 0, "quantize: locked notes stay");
  }
  {  // border and transition
    sc::Model m = model(3);
    m.notes[0].t1 = 20000;  // 0 touches 1
    m.notes[1].curve = {{0, 0.5f}, {10000, 0.f}};
    expect(ed::moveBorder(m, id(0), id(1), 24000), "border: moved");
    expect(note(m, id(0)).t1 == 24000 && note(m, id(1)).t0 == 24000, "border: both sides follow");
    expect(note(m, id(1)).curve.size() == 1 && note(m, id(1)).curve[0].t == 6000, "border: drawn offsets keep their time");
    expect(!ed::moveBorder(m, id(1), id(2), 30000), "border: notes that do not touch have no border");
    expect(ed::moveBorder(m, id(0), id(1), 1), "border: clamped, not refused");
    expect(note(m, id(0)).t1 - note(m, id(0)).t0 >= static_cast<int64_t>(ed::kMinNoteSeconds * kSr), "border: each side keeps its minimum length");
    expect(stable(m), "border: stable under normalize");
    expect(ed::setTransition(m, id(0), id(1), 0.12f) == 2 && near(note(m, id(0)).glideOut, 0.12) && near(note(m, id(1)).glideIn, 0.12), "transition: both sides of the join");
  }
  {  // even levels
    sc::Model m = model(3);
    auto lv = [](const sc::NoteEdit& n) { return n.id == id(0) ? -20.0 : n.id == id(1) ? -10.0 : -15.0; };
    expect(ed::evenLevels(m, {}, 1.0, lv) == 2, "even levels: the loud and the quiet note change");
    expect(near(note(m, id(0)).gainDb, 5) && near(note(m, id(1)).gainDb, -5) && near(note(m, id(2)).gainDb, 0), "even levels: 100 % brings every note to the mean");
    sc::Model h = model(3);
    ed::evenLevels(h, {}, 0.5, lv);
    expect(near(note(h, id(0)).gainDb, 2.5), "even levels: 50 % halves the difference");
  }
  {  // humanize: deterministic, bounded
    sc::Model a = model(6), b = model(6);
    ed::humanize(a, {}, 20, 10, 7);
    ed::humanize(b, {}, 20, 10, 7);
    expect(jsonCompact(sc::toJson(a)) == jsonCompact(sc::toJson(b)), "humanize: the same seed gives the same edit on every peer");
    bool bounded = true, moved = false;
    for (size_t i = 0; i < a.notes.size(); ++i) {
      bounded = bounded && std::fabs(a.notes[i].pitch - a.notes[i].orig) <= 0.2001f && std::llabs(a.notes[i].o0) <= static_cast<int64_t>(0.0101 * kSr);
      moved = moved || a.notes[i].pitch != a.notes[i].orig;
    }
    expect(bounded && moved, "humanize: within 20 ct and 10 ms");
    sc::Model c = model(6);
    ed::humanize(c, {}, 20, 10, 8);
    expect(jsonCompact(sc::toJson(a)) != jsonCompact(sc::toJson(c)), "humanize: another seed, another edit");
  }
  {  // reset by aspect
    sc::Model m = model(2);
    sc::NoteEdit& n = m.notes[0];
    n.pitch = 62, n.drift = 0.2f, n.o0 = 500, n.o1 = 500, n.gainDb = -6, n.consDb = -12, n.formant = 3;
    expect(ed::resetAspect(m, {id(0)}, ed::Aspect::Timing) == 1 && m.notes[0].o0 == 0 && near(m.notes[0].pitch, 62), "reset timing: only the time");
    expect(ed::resetAspect(m, {id(0)}, ed::Aspect::Level) == 1 && near(m.notes[0].gainDb, 0) && near(m.notes[0].consDb, 0) && near(m.notes[0].formant, 3), "reset level: gain and consonants");
    expect(ed::resetAspect(m, {id(0)}, ed::Aspect::Pitch) == 1 && near(m.notes[0].pitch, m.notes[0].orig) && near(m.notes[0].drift, 1), "reset pitch: centre and drift");
    expect(ed::resetAspect(m, {id(0)}, ed::Aspect::Formant) == 1 && near(m.notes[0].formant, 0), "reset formant");
    expect(ed::resetAspect(m, {id(0)}, ed::Aspect::Formant) == 0, "reset: nothing left, nothing changed");
    ed::Aspect a;
    expect(ed::parseAspect("timing", a) && a == ed::Aspect::Timing && !ed::parseAspect("tempo", a), "aspect names parse");
  }
  {  // copy and paste edits; the JSON form
    sc::Model m = model(3);
    m.notes[0].drift = 0.3f, m.notes[0].vib = 1.5f, m.notes[0].gainDb = -4, m.notes[0].breathDb = -9, m.notes[0].pitch = 70;
    const ed::EditSet e = ed::copyEdits(m.notes[0]);
    expect(ed::pasteEdits(m, {id(1), id(2)}, e) == 2, "paste edits: two notes");
    expect(near(note(m, id(2)).drift, 0.3) && near(note(m, id(2)).breathDb, -9) && near(note(m, id(2)).pitch, note(m, id(2)).orig), "paste edits: shaping copied, pitch never");
    ed::EditSet back;
    expect(ed::editSetFromJson(ed::editSetToJson(e), back) && std::memcmp(&back, &e, sizeof e) == 0, "edit set JSON round trip");
    expect(stable(m), "paste edits: stable under normalize");
  }
  {  // selection helpers
    sc::Model m = model(10);  // pitches 60.25 + i % 5: notes 0 and 5 share a pitch
    const auto same = ed::samePitch(m, id(0));
    expect(same.size() == 2 && same[1] == id(5), "same pitch: notes 0 and 5");
    expect(ed::notesAfter(m, id(7)).size() == 3 && ed::notesBefore(m, id(2)).size() == 3, "after / before include the note itself");
    m.notes[3].pitch = 63.0f;
    const auto off = ed::offPitch(m, 20, ed::Snap::Semitone);
    expect(off.size() == 9, "off pitch: every note 25 ct off, not the one centred");
  }
  {  // consonant owners match the renderer's rule
    sc::Model m = model(3);  // notes [0,15000) [20000,35000) [40000,55000)
    gl::pitch::ConsonantSpan lead{16000, 19500, gl::pitch::SpanKind::Sibilant, -30};
    expect(ed::spanOwner(m, lead) == id(1), "a span right before a note leads into it");
    gl::pitch::ConsonantSpan tail{15200, 16000, gl::pitch::SpanKind::Plosive, -30};
    expect(ed::spanOwner(m, tail) == id(0), "a span right after a note is its final consonant");
    gl::pitch::ConsonantSpan end{56000, 58000, gl::pitch::SpanKind::Breath, -30};
    expect(ed::spanOwner(m, end) == id(2), "a span after the last note belongs to it");
  }
  {  // reference tuning
    sc::Model m = model(1);
    expect(ed::setReference(m, 444.1) && near(m.g.ref, 444.1) && !ed::setReference(m, 444.1), "reference: set once");
    expect(ed::setReference(m, 999) && near(m.g.ref, 480), "reference: kept to 400..480");
    gl::pitch::MelodicAnalysis a;
    a.tuning = static_cast<float>(12 * std::log2(444.1 / 440.0));
    expect(near(sc::singerA4(a), 444.1, 0.051), "the singer's A4 from the analysis' tuning");
    a.tuning = 0.01f;
    expect(near(sc::singerA4(a), 440.0), "within 2 ct of 440 Hz is 440 Hz");
  }
  {  // the new fields
    ed::Field f;
    expect(ed::parseField("consonants", f) && f == ed::Field::Consonants && ed::parseField("br", f) && f == ed::Field::Breath, "consonants and breath parse");
    sc::Model m = model(1);
    expect(ed::setField(m, {}, ed::Field::Breath, -100) == 1 && near(m.notes[0].breathDb, -60), "breath is clamped to its range");
  }
}

}  // namespace

int main() {
  gl::held::offerScribeForDevelopment();  // Scribe is held for 0.8.0: this test checks its engine and editor
  testTouchUp();
  testSnap();
  testPitch();
  testCorrect();
  testFields();
  testTime();
  testSplitJoin();
  testDeleteReset();
  testScale();
  testCommands();
  testCollab();
  return finish();
}
