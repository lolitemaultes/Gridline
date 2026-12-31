// Gridline — K-477 H3: the MCP tool fit_to_chords.
//  1. fits a pattern's notes to the chord lane and returns {moved, total}; one undo step ("AI: fit to chords");
//     the modes nearest, keep_passing (default) and follow_root;
//  2. only some notes (channel + 1-based note numbers); the placement (`at`, song beats) the chords are read at;
//     make_copy on a reused pattern fits a copy for that clip, still one undo step;
//  3. errors: no chords, an unknown pattern, an unknown mode, notes without a channel.
//  4. (H7) chord_lane next / context: the chord after a position and the chord, tones and key at one, by song
//     beat or by a pattern's placement; read-only (no undo step); an empty lane answers null, not an error.
#include <string>
#include "Check.h"
#include "core/Document.h"
#include "core/Harmony.h"
#include "core/Mcp.h"
#include "core/ProjectScript.h"

using namespace gl;
using namespace gl::mcp;

namespace {

Json parseJ(const std::string& s) {
  Json j;
  parse(s, j);
  return j;
}

struct Fixture {
  Document doc;
  script::SimpleProjectHost host{doc};
  Environment env{doc, host};
  Session session{env};
  int nextId = 1;
  ObjectId pat = kNoId, ch = kNoId;
  Fixture() {
    doc.reset(makeEmptySong());
    pat = doc.song().patterns[0].id;
    ch = doc.addChannel("lead", "gl.synth");
    // D on the beat, F# off the beat, E on the beat
    doc.setNotes(pat, ch, {Note(0, 24, 62, 100), Note(48, 24, 66, 100), Note(192, 24, 64, 100)});
    rpc("initialize", jobj({{"protocolVersion", jstr("2025-06-18")}, {"clientInfo", jobj({{"name", jstr("k477")}})}}));
  }
  Json rpc(const std::string& method, Json params = Json::makeObject()) {
    Json m = jobj({{"jsonrpc", jstr("2.0")}, {"id", jnum(nextId++)}, {"method", jstr(method)}, {"params", params}});
    return parseJ(session.handle(dump(m)));
  }
  Json call(const std::string& tool, const std::string& args) {
    Json r = rpc("tools/call", jobj({{"name", jstr(tool)}, {"arguments", parseJ(args)}}));
    if (const Json* res = r.find("result")) return *res;
    return r;
  }
  static bool isError(const Json& res) { return res.find("error") || (res.find("isError") && res.find("isError")->boolean); }
  static Json data(const Json& res) { return res.find("structuredContent") ? *res.find("structuredContent") : Json(); }
  int pitch(size_t i) const { return doc.song().pattern(pat)->notes.at(ch)[i].pitch; }
  void chords(const char* text) {
    doc.editHarmony("chords", [&](Harmony& h, Song& ids) { harmony::typeChords(h, ids, 0, doc.song().barTicks(), text); });
  }
};

void testModes() {
  Fixture f;
  expect(Fixture::isError(f.call("fit_to_chords", "{\"pattern\": 1}")), "3: no chords: an error");
  f.chords("C F");
  f.doc.editHarmony("key", [&](Harmony& h, Song& ids) { harmony::setKey(h, ids, 0, 0, 1); });
  const Song before = f.doc.song();
  const size_t pos = f.doc.history().position();
  const Json r = f.call("fit_to_chords", "{\"pattern\": 1, \"mode\": \"nearest\"}");
  const Json d = Fixture::data(r);
  expect(!Fixture::isError(r) && d.num("moved") == 2 && d.num("total") == 3 && f.pitch(0) == 60 && f.pitch(1) == 67 && f.pitch(2) == 64,
         "1: nearest: D->C, F#->G, E stays (2 of 3)");
  expect(f.doc.history().position() == pos + 1 && f.doc.history().undoLabel() == "AI: fit to chords", "1: one undo step (named as every assistant edit: AI: fit to chords)");
  f.doc.undo();
  expect(f.doc.song() == before, "1: undo restores the notes");
  const Json k = Fixture::data(f.call("fit_to_chords", "{\"pattern\": 1}"));
  expect(k.num("moved") == 2 && f.pitch(0) == 60 && f.pitch(1) == 65 && k.text("mode") == "keep_passing",
         "1: keep_passing is the default: the off-beat F# goes to F (the key)");
  f.doc.undo();
  const Json fr = Fixture::data(f.call("fit_to_chords", "{\"pattern\": 1, \"mode\": \"follow_root\"}"));
  expect(fr.num("moved") == 0, "1: follow_root: every note is over C, the first chord: nothing moves");
}

void testSelectionPlacementCopy() {
  Fixture f;
  f.chords("C F");
  const Json one = Fixture::data(f.call("fit_to_chords", "{\"pattern\": 1, \"channel\": 1, \"notes\": [2], \"mode\": \"nearest\"}"));
  expect(one.num("total") == 1 && one.num("moved") == 1 && f.pitch(0) == 62 && f.pitch(1) == 67, "2: only note 2 of channel 1");
  f.doc.undo();
  // placed at beat 4 (bar 2, over F): E -> F, D -> C, F# -> F
  const Json at = Fixture::data(f.call("fit_to_chords", "{\"pattern\": 1, \"at\": 4, \"mode\": \"nearest\"}"));
  expect(at.num("moved") == 3 && f.pitch(0) == 60 && f.pitch(1) == 65 && f.pitch(2) == 65, "2: at beat 4 the chords of bar 2 (F) are read");
  f.doc.undo();
  // reused: the pattern at bar 1 (C) and bar 2 (F); a copy for the bar-2 clip
  const Tick bar = f.doc.song().barTicks();
  f.doc.addClip(f.pat, 0, 0, bar);
  const ObjectId c2 = f.doc.addClip(f.pat, 1, bar, bar);
  const size_t pos = f.doc.history().position();
  const Json cp = Fixture::data(f.call("fit_to_chords", "{\"pattern\": 1, \"at\": 4, \"make_copy\": true, \"mode\": \"nearest\"}"));
  const Song& s = f.doc.song();
  const ObjectId np = s.clip(c2)->pattern;
  expect(np != f.pat && cp.num("pattern") == 2 && s.pattern(np)->notes.at(f.ch)[2].pitch == 65 && f.pitch(2) == 64,
         "2: make_copy: the bar-2 clip gets a fitted copy (pattern 2); pattern 1 is unchanged");
  expect(f.doc.history().position() == pos + 1, "2: the copy and the fit are one undo step");
}

void testErrors() {
  Fixture f;
  f.chords("C");
  expect(Fixture::isError(f.call("fit_to_chords", "{\"pattern\": 9}")), "3: an unknown pattern: an error");
  expect(Fixture::isError(f.call("fit_to_chords", "{\"pattern\": 1, \"mode\": \"loudest\"}")), "3: an unknown mode: an error");
  expect(Fixture::isError(f.call("fit_to_chords", "{\"pattern\": 1, \"notes\": [1]}")), "3: notes without a channel: an error");
}

const Json* field(const Json& j, const char* k) { return j.find(k); }
std::string str(const Json& j, const char* k) {
  const Json* v = j.find(k);
  return v && v->is(Json::Type::String) ? v->str : std::string();
}
bool isNull(const Json& j, const char* k) {
  const Json* v = j.find(k);
  return v && v->is(Json::Type::Null);
}

void testNextContext() {
  Fixture f;
  expect(isNull(Fixture::data(f.call("chord_lane", "{\"action\": \"next\"}")), "chord"), "4: next on an empty lane: chord null");
  expect(isNull(Fixture::data(f.call("chord_lane", "{\"action\": \"context\", \"position\": 2}")), "chord"), "4: context on an empty lane: chord null");
  f.chords("C F G");  // a bar each: beats 0, 4, 8
  const size_t pos = f.doc.history().position();
  const Json n0 = Fixture::data(f.call("chord_lane", "{\"action\": \"next\", \"position\": 0}"));
  const Json* c0 = field(n0, "chord");
  expect(c0 && str(*c0, "symbol") == "F" && c0->num("start") == 4 && n0.num("in") == 4, "4: next after beat 0: F at beat 4, in 4 beats");
  const Json n5 = Fixture::data(f.call("chord_lane", "{\"action\": \"next\", \"position\": 5}"));
  expect(field(n5, "chord") && str(*field(n5, "chord"), "symbol") == "G" && n5.num("in") == 3, "4: next after beat 5: G, in 3 beats");
  expect(isNull(Fixture::data(f.call("chord_lane", "{\"action\": \"next\", \"position\": 9}")), "chord"), "4: after the last chord: null");
  const Json x5 = Fixture::data(f.call("chord_lane", "{\"action\": \"context\", \"position\": 5}"));
  const Json* t5 = field(x5, "tones");
  expect(field(x5, "chord") && str(*field(x5, "chord"), "symbol") == "F" && t5 && t5->array.size() == 3 && t5->array[0].str == "F" &&
             t5->array[1].str == "A" && t5->array[2].str == "C" && isNull(x5, "key"),
         "4: context at beat 5: F, tones F A C from the root, no key");
  f.call("chord_lane", "{\"action\": \"set_key\", \"key\": \"C major\"}");
  const size_t pos2 = f.doc.history().position();
  const Json xk = Fixture::data(f.call("chord_lane", "{\"action\": \"context\", \"position\": 4}"));
  expect(str(xk, "key") == "C major" && field(xk, "chord") && str(*field(xk, "chord"), "numeral") == "IV", "4: with a key: C major, F is IV");
  // by placement: the pattern at bar 1 and bar 3 (G)
  const Tick bar = f.doc.song().barTicks();
  f.doc.addClip(f.pat, 0, 0, bar);
  f.doc.addClip(f.pat, 1, 2 * bar, bar);
  const size_t pos3 = f.doc.history().position();
  const Json p1 = Fixture::data(f.call("chord_lane", "{\"action\": \"context\", \"pattern\": 1, \"offset\": 1}"));
  expect(field(p1, "chord") && str(*field(p1, "chord"), "symbol") == "C" && p1.num("position") == 1, "4: pattern 1, first placement + 1 beat: C");
  const Json p3 = Fixture::data(f.call("chord_lane", "{\"action\": \"context\", \"pattern\": 1, \"at\": 9, \"offset\": 1}"));
  expect(field(p3, "chord") && str(*field(p3, "chord"), "symbol") == "G" && p3.num("position") == 9, "4: the placement under beat 9: G");
  const Json pn = Fixture::data(f.call("chord_lane", "{\"action\": \"next\", \"pattern\": 1}"));
  expect(field(pn, "chord") && str(*field(pn, "chord"), "symbol") == "F", "4: next from pattern 1's first placement: F");
  expect(Fixture::isError(f.call("chord_lane", "{\"action\": \"context\", \"pattern\": 9}")), "4: an unknown pattern: an error");
  expect(f.doc.history().position() == pos3 && pos2 == pos + 1, "4: next and context add no undo step");
}

}  // namespace

int main() {
  testModes();
  testSelectionPlacementCopy();
  testErrors();
  testNextContext();
  return finish();
}
