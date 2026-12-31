// Gridline — K-657: how a person chose a note to be written (Note::writtenAs, core/NoteSpelling.h).
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include "../src/collab/Crdt.h"
#include "../src/core/Document.h"
#include "../src/core/Engrave.h"
#include "../src/core/Json.h"
#include "../src/core/Mcp.h"
#include "../src/core/McpInternal.h"
#include "../src/core/NoteSpelling.h"
#include "../src/core/PianoRollScript.h"
#include "../src/core/Project.h"
#include "../src/core/ProjectScript.h"
#include "../src/engine/Freeze.h"
#include "../src/engine/Render.h"
#include "Check.h"
#include "collab/CollabSim.h"
#include "../third_party/lua/src/lauxlib.h"
#include "../third_party/lua/src/lua.h"

using namespace gl;

namespace {

Note named(int pitch, const char* as, Tick start = 0) {
  Note n(start, 96, pitch, 100);
  n.writtenAs = spelling::parse(as);
  return n;
}

void testNames() {
  bool round = true, classes = true;
  int names = 0;
  for (int l = 0; l < 7; ++l)
    for (int a = -2; a <= 2; ++a) {
      const uint8_t c = spelling::code({l, a});
      ++names;
      round = round && spelling::valid(c) && spelling::parse(spelling::text(c)) == c && spelling::name(c).letter == l && spelling::name(c).accidental == a;
      int fits = 0;
      for (int p = 0; p < 12; ++p) fits += spelling::counts(c, p) ? 1 : 0;
      classes = classes && fits == 1;
    }
  expect(names == 35 && round, "all 35 names are read back as written");
  expect(classes, "each names exactly one of the twelve pitches");
  bool none = true;
  for (const char* bad : {"", "H", "d", "D###", "D#b", "Dbbb", "b", "#", "D ", "Db4", "D\xE2\x99\xAD"}) none = none && spelling::parse(bad) == 0;
  expect(none && spelling::code({7, 0}) == 0 && spelling::code({0, 3}) == 0 && !spelling::counts(uint8_t{36}, 0) && !spelling::counts(uint8_t{255}, 0),
         "anything else is no name");
  Note n = named(61, "Db");
  expect(spelling::counts(n), "Db counts for 61");
  n.pitch += 12;
  expect(spelling::counts(n), "an octave up it still does");
  n.pitch -= 36;
  expect(spelling::counts(n), "and three down");
  n.pitch += 1;
  expect(!spelling::counts(n), "a semitone up it does not");
}

// The first head of a one-note bar.
notation::Written written(const Note& n, int fifths = 0, int by = 0, int to = 0) {
  Note w = n;
  w.pitch += by;
  notation::Layout l;
  l.staves = {notation::Clef::Treble};
  l.fifths = by ? to : fifths, l.by = by, l.soundingFifths = fifths;
  const notation::Page p = notation::engrave({w}, notation::Meter{}, 96, 384, l);
  return p.staves[0].bars[0].events[0].heads[0].written;
}
bool is(const notation::Written& w, int step, int accidental) { return w.step == step && w.accidental == accidental; }

void testPage() {
  expect(is(written(Note(0, 96, 61, 100)), 28, 1), "61 in C is C#");
  expect(is(written(named(61, "Db")), 29, -1), "chosen as Db it is D flat");
  expect(is(written(named(73, "Db")), 36, -1), "an octave up on the D there");
  expect(is(written(named(62, "Db")), 29, 0), "moved to D it is an ordinary D");
  // The octave's ends: Cb is the B below, B# the C above, each on its own letter's line.
  expect(is(written(named(59, "Cb")), 28, -1), "59 as Cb: middle C's line");
  expect(is(written(named(71, "Cb")), 35, -1), "71 as Cb: the C above");
  expect(is(written(named(60, "B#")), 27, 1), "60 as B#: the B below middle C");
  expect(is(written(named(72, "B#")), 34, 1), "72 as B#: the B under it");
  expect(is(written(named(58, "Cbb")), 28, -2) && is(written(named(61, "B##")), 27, 2), "two signs too");
  // For an instrument written a tone higher: letter and sign move with the key.
  expect(is(written(named(61, "Db"), 0, 2, 2), 30, -1), "Db is Eb a tone higher");
  expect(is(written(named(61, "C#"), 0, 2, 2), 29, 1), "and C# is D#");
  bool all = true, back = true;
  for (int by : {-12, -9, -7, -3, 0, 2, 5, 9, 12, 14})
    for (int from = -7; from <= 7; ++from) {
      int to = by % 12 == 0 ? from : from + ((by * 7 % 12) + 12) % 12;
      while (to > 7) to -= 12;
      while (to < -7) to += 12;
      for (int c = 1; c <= 35; ++c) {
        Note n(0, 96, 60 + spelling::pitchClass(static_cast<uint8_t>(c)), 100);
        n.writtenAs = static_cast<uint8_t>(c);
        const spelling::Name own = spelling::name(n.writtenAs);
        const notation::Written w = notation::spellAs(n.pitch + by, own.letter, own.accidental, from, by, to);
        all = all && notation::pitchOf(w.step, w.accidental) == n.pitch + by && std::abs(w.accidental) <= 2;
        spelling::Name got;
        if (notation::soundingName(w, from, by, to, got.letter, got.accidental)) back = back && spelling::counts(spelling::code(got), n.pitch);
      }
    }
  expect(all, "in every part and key every name is the right pitch, with two signs at most");
  expect(back, "a name taken from the page is the note's own pitch");
}

struct Fixture {
  Document doc;
  ObjectId pat = kNoId, ch = kNoId;
  explicit Fixture(std::vector<Note> notes = {Note(0, 96, 61, 100), Note(96, 96, 64, 90)}) {
    doc.reset(makeEmptySong());
    pat = doc.song().patterns[0].id;
    ch = doc.addChannel("lead", "gl.synth");
    doc.setNotes(pat, ch, std::move(notes));
  }
  const std::vector<Note>& notes() const { return doc.song().pattern(pat)->notes.at(ch); }
};

std::string text(const Song& s) { return jsonCompact(songToJson(s)); }
Song opened(const std::string& json, bool* ok = nullptr) {
  Json j;
  Song s;
  std::string err;
  const bool good = jsonParse(json, j) && songFromJson(j, s, &err);
  if (ok) *ok = good;
  return s;
}
std::string replaced(std::string s, const std::string& a, const std::string& b) {
  const size_t at = s.find(a);
  return at == std::string::npos ? s : s.replace(at, a.size(), b);
}

void testProject() {
  Fixture f;
  const std::string plain = text(f.doc.song());
  expect(plain.find("writtenAs") == std::string::npos, "a song without a chosen name has no such field");
  const size_t undo = f.doc.history().position();
  std::vector<Note> list = f.notes();
  list[0].writtenAs = spelling::parse("Db");
  f.doc.setNotes(f.pat, f.ch, list, "change accidental");
  const std::string chosen = text(f.doc.song());
  expect(chosen.find("\"writtenAs\":\"Db\"") != std::string::npos, "a chosen one is saved as text");
  expect(f.doc.history().position() == undo + 1, "choosing it is one undo step");
  f.doc.undo();
  expect(text(f.doc.song()) == plain, "undone, the song is the same to the byte");
  f.doc.redo();
  bool ok = false;
  const Song back = opened(chosen, &ok);
  const Note& n = back.pattern(f.pat)->notes.at(f.ch)[0];
  expect(ok && n.writtenAs == spelling::parse("Db"), "it is read back");
  bool ignored = true;
  for (const char* bad : {"\"\"", "\"H\"", "\"D###\"", "\"D\"", "\"C\"", "7", "null", "{}", "[\"Db\"]", "\"Dbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\""}) {
    const Song s = opened(replaced(chosen, "\"writtenAs\":\"Db\"", std::string("\"writtenAs\":") + bad), &ok);
    ignored = ignored && ok && s.pattern(f.pat)->notes.at(f.ch)[0].writtenAs == 0 && text(s) == text(opened(plain));
  }
  expect(ignored, "a damaged one, or another pitch's, is ignored and the project opens");
  list = f.notes();
  list[0].pitch += 1;
  f.doc.setNotes(f.pat, f.ch, list);
  expect(text(f.doc.song()).find("writtenAs") == std::string::npos, "moved a semitone it is not saved");
  list[0].pitch += 11;
  f.doc.setNotes(f.pat, f.ch, list);
  expect(text(f.doc.song()).find("\"writtenAs\":\"Db\"") != std::string::npos, "an octave from where it was it is");
}

void testSound() {
  Fixture f;
  f.doc.addClip(f.pat, 0, 0);
  const freeze::Unit unit = freeze::channelUnit(f.ch);
  const std::string before = freeze::fingerprint(f.doc.song(), unit);
  RenderOptions o;
  const auto a = renderSong(f.doc.song(), o);
  std::vector<Note> list = f.notes();
  list[0].writtenAs = spelling::parse("Db");
  f.doc.setNotes(f.pat, f.ch, list);
  expect(f.notes()[0].writtenAs != 0 && freeze::fingerprint(f.doc.song(), unit) == before, "a freeze stays up to date");
  expect(!list[0].hasProps(), "it is no property that plays");
  const auto b = renderSong(f.doc.song(), o);
  float peak = 0;
  for (float x : a.data) peak = std::max(peak, std::fabs(x));
  expect(peak > 0.001f && a.data.size() == b.data.size() && std::memcmp(a.data.data(), b.data.data(), a.data.size() * sizeof(float)) == 0,
         "the song sounds the same to the bit");
  list[0].pitch += 12;
  f.doc.setNotes(f.pat, f.ch, list);
  expect(freeze::fingerprint(f.doc.song(), unit) != before, "a move does not");
}

void testScript() {
  lua_State* L = luaL_newstate();
  auto through = [&](const Note& n, const char* change) {
    script::pushNote(L, n, false);
    lua_setglobal(L, "n");
    const bool ran = luaL_dostring(L, change) == LUA_OK;
    lua_getglobal(L, "n");
    Note out;
    bool selected = false;
    std::string err;
    const bool read = script::readNote(L, -1, out, selected, &err);
    lua_settop(L, 0);
    return ran && read ? out : Note(0, 1, 0, 1);
  };
  const Note db = named(61, "Db");
  expect(through(db, "") == db, "a script hands it back");
  expect(through(db, "n.pitch = n.pitch + 12").writtenAs == db.writtenAs, "an octave up it stays");
  expect(through(db, "n.pitch = n.pitch + 1").writtenAs == 0, "any other move drops it");
  expect(through(db, "if n.written == 'Db' then n.written = 'C#' end").writtenAs == spelling::parse("C#"), "a script can choose it");
  expect(through(db, "n.written = 5").writtenAs == 0 && through(db, "n.written = 'E'").writtenAs == 0, "not a wrong one");
  expect(through(Note(0, 96, 61, 100), "if n.written ~= nil then n.pitch = 0 end") == Note(0, 96, 61, 100), "an ordinary note has none");
  lua_close(L);
}

void testShared() {
  using namespace collab;
  Fixture f;
  auto song = [&](const char* as, int velocity) {
    std::vector<Note> list = f.notes();
    list[0].writtenAs = spelling::parse(as), list[0].velocity = velocity;
    f.doc.setNotes(f.pat, f.ch, list);
    return songToJson(f.doc.song(), false);
  };
  Op ins;
  ins.kind = OpKind::Ins;
  ins.t = 1000;
  ins.path = {"song"};
  ins.value = song("", 100);
  Replica a, b;
  a.apply(ins, 1), b.apply(ins, 1);
  uint64_t t = 5000;
  std::vector<Op> oa, ob;
  a.diff({"song"}, song("Db", 100), 1, [&] { return t += 3; }, oa);
  b.diff({"song"}, song("", 55), 2, [&] { return t += 3; }, ob);
  expect(oa.size() == 1, "choosing a name is one small change for the others");
  for (const Op& o : oa) a.apply(o, 1), b.apply(o, 1);
  for (const Op& o : ob) a.apply(o, 2), b.apply(o, 2);
  Song s;
  std::string err;
  const Json j = a.materialize({"song"});
  const bool ok = songFromJson(j, s, &err);
  const Note& n = s.pattern(f.pat)->notes.at(f.ch)[0];
  expect(ok && n.velocity == 55 && n.writtenAs == spelling::parse("Db") && jsonCompact(j) == jsonCompact(b.materialize({"song"})),
         "a name and another's velocity at the same moment: both stay");
}

// Two computers (members connect only on the same version, so everyone in a session knows the field).
void testPartners() {
  sim::Clock clock;
  sim::Net net(657);
  sim::Peer a, b;
  a.label = "Alex", b.label = "Sam";
  for (sim::Peer* p : {&a, &b}) p->id = collab::crypto::Identity::generate(), p->folder = sim::tmpDir("k657_" + p->label);
  const uint8_t db = spelling::parse("Db"), cs = spelling::parse("C#");
  Fixture f;
  a.doc.reset(f.doc.song());
  std::string err;
  a.s = collab::Session::create(a.doc, sim::config(a.folder, a.id, a.label, &clock), &err);
  expect(a.s != nullptr, "shared: a session");
  if (!a.s) return;
  net.add(&a);
  b.s = collab::Session::join(b.doc, sim::config(b.folder, b.id, b.label, &clock), sim::ticketOf(*a.s), &err);
  a.s->admitMember(sim::memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  auto settle = [&] { sim::settle(net, {&a, &b}, clock); };
  settle();
  auto notes = [&](const sim::Peer& p) { return p.doc.song().pattern(f.pat)->notes.at(f.ch); };
  auto edit = [&](sim::Peer& p, const std::function<void(std::vector<Note>&)>& fn) {
    std::vector<Note> list = notes(p);
    fn(list);
    p.doc.setNotes(f.pat, f.ch, list, "edit");
  };
  std::vector<Note> want = notes(a);
  auto same = [&](const char* what) {
    settle();
    expect(notes(a) == want && notes(b) == want, what);
  };
  const freeze::Unit unit = freeze::channelUnit(f.ch);
  const std::string frozen = freeze::fingerprint(a.doc.song(), unit);
  edit(a, [&](auto& l) { l[0].writtenAs = want[0].writtenAs = db; });
  same("shared: the name arrives");
  expect(freeze::fingerprint(a.doc.song(), unit) == frozen && freeze::fingerprint(b.doc.song(), unit) == frozen, "shared: and a freeze stays up to date for both");
  edit(b, [&](auto& l) { l[0].velocity = want[0].velocity = 33; });
  same("shared: another's velocity leaves it");
  edit(a, [&](auto& l) { l[0].writtenAs = want[0].writtenAs = cs; });
  edit(b, [&](auto& l) { l[1].pitch = want[1].pitch = 66; });
  same("shared: two edits at the same moment: both count");
  a.doc.undo();
  want[0].writtenAs = db;
  same("shared: undone, only one's own choice goes back");
  a.doc.redo();
  want[0].writtenAs = cs;
  same("shared: and done again");
  edit(b, [&](auto& l) { l[0].writtenAs = want[0].writtenAs = 0; });
  same("shared: taken away it is gone for both");
  expect(text(b.doc.song()).find("writtenAs") == std::string::npos, "shared: and the saved song has no trace of it");
  a.s.reset(), b.s.reset();
}

void testTools() {
  using namespace mcp;
  using namespace mcp::detail;
  Fixture f;
  script::SimpleProjectHost host{f.doc};
  Environment env{f.doc, host};
  Session session{env};
  int id = 1;
  auto rpc = [&](const char* method, const std::string& params) {
    Json p, r;
    jsonParse(params, p);
    jsonParse(session.handle(jsonCompact(jobj({{"jsonrpc", jstr("2.0")}, {"id", jnum(id++)}, {"method", jstr(method)}, {"params", p}}))), r);
    return jsonCompact(r);
  };
  rpc("initialize", R"({"protocolVersion":"2025-06-18","clientInfo":{"name":"k657"}})");
  auto set = [&](const std::string& note) { return rpc("tools/call", R"({"name":"set_notes","arguments":{"pattern":1,"channel":1,"notes":[)" + note + "]}}"); };
  set(R"({"start":0,"pitch":61,"writtenAs":"Db"})");
  expect(f.notes().size() == 1 && f.notes()[0].writtenAs == spelling::parse("Db"), "an assistant can set it");
  expect(rpc("tools/call", R"({"name":"get_pattern","arguments":{"pattern":1}})").find("writtenAs") != std::string::npos, "and reads it");
  for (const char* bad : {R"("D")", R"("H")", R"("")", R"("D###")"}) {
    const std::string r = set(std::string(R"({"start":0,"pitch":61,"velocity":3,"writtenAs":)") + bad + "}");
    expect((r.find("\"isError\":true") != std::string::npos || r.find("\"error\":") != std::string::npos) && r.find("writtenAs") != std::string::npos && f.notes()[0].velocity != 3,
           (std::string("a wrong one is refused and says why: ") + bad).c_str());
  }
}

}  // namespace

int main() {
  testNames();
  testPage();
  testProject();
  testSound();
  testScript();
  testShared();
  testPartners();
  testTools();
  return finish();
}
