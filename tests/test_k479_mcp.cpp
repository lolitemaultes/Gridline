// Gridline - K-479 P6b: the Capture tools for assistants (McpCapture.cpp), in the k281 style: a real MCP session on a
// song, the app's capture (AppBridge::capture) stood in for by the same core calls the app makes (played::snapshot,
// prepare, apply on the session's Document and a played log of its own). Checks:
//   - the four tools are listed, described, with a help topic; headless each says it needs the running app;
//   - capture_played: the notes played, one undo step "AI: ..."; take bars / all, quantise_starts reach the capture;
//   - capture_state: counts, the time, the channels and inputs, the tempo played; never the notes or the events;
//   - edits off: capture_played, capture_use_tempo and capture_forget are refused and nothing changes; capture_state
//     still reads, but its settings are refused;
//   - listen true is refused (the user's to switch on), listen false is taken; keep_minutes takes only the choices;
//   - the Propose level: capture_played becomes a proposal (nothing changed), capture_forget is refused (it cannot be
//     undone, so the user confirms it in the app).
#include <cmath>
#include <cstdio>
#include <string>
#include "Check.h"
#include "core/Document.h"
#include "core/Mcp.h"
#include "core/PlayedCapture.h"
#include "core/PlayedLog.h"
#include "core/ProjectScript.h"
#include "core/Settings.h"
#include "fixtures/TestSong.h"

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
  Settings settings;
  PlayedLog log;
  uint16_t in = 0;
  double clock = 100.0;
  int nextId = 1;
  played::CaptureResult last;
  bool withApp = true;

  Fixture() {
    doc.reset(makeTestSong());
    env.now = [this] { return clock; };
    in = log.port("K479 Keys");
    if (withApp) attach();
    rpc("initialize", jobj({{"protocolVersion", jstr("2025-06-18")}, {"clientInfo", jobj({{"name", jstr("k479")}})}}));
  }
  // The app's side, as CaptureUi's mcpCall does it (the core calls; the tests of the app check the app's own)
  void attach() {
    env.app.settings = &settings;
    env.app.capture = [this](const std::string& action, const Json& a, std::string& err) -> Json {
      if (action == "capture") {
        played::CaptureOptions o;
        if (a.text("take") == "all") o.what = played::What::All;
        if (a.text("take") == "bars") o.what = played::What::Bars, o.bars = static_cast<int>(a.num("bars", 4));
        if (const Json* q = a.find("quantise_starts"); q && q->is(Json::Type::Bool)) o.quantize = q->boolean;
        played::CaptureContext c;
        c.pattern = doc.song().patterns[0].id;
        c.fallbackChannel = doc.song().channels[0].id;
        c.now = clock;
        c.tempoHash = played::tempoHash(doc.song());
        c.capturedUpTo = played::capturedUpTo(doc, PlayedLog::kNoSeq);
        last = played::apply(doc, played::prepare(played::snapshot(log, clock), c, o), c, o);
        return jobj({{"notes", jnum(last.notes)}, {"quantised", jbool(o.quantize)}});
      }
      if (action == "state") {
        if (const Json* l = a.find("listen"); l && l->is(Json::Type::Bool)) settings.set("capture.enabled", l->boolean);
        if (const Json* k = a.find("keep_minutes"); k && k->is(Json::Type::Number)) {
          const int m = static_cast<int>(k->number);
          if (m != 2 && m != 5 && m != 10 && m != 20 && m != 30 && m != 60) {
            err = "keep_minutes is 2, 5, 10, 20, 30 or 60";
            return Json();
          }
          settings.set("capture.keepMinutes", m);
        }
        const auto notes = played::notesOf(log, log.events(0, clock), doc.song().channels[0].id, clock);
        return jobj({{"keptNotes", jnum(static_cast<double>(notes.size()))}, {"listening", jbool(settings.getBool("capture.enabled"))},
                     {"channels", jarr({jstr(doc.song().channels[0].name)})}, {"inputs", jarr({jstr("K479 Keys")})}});
      }
      if (action == "use_tempo") {
        played::useTempo(doc, 96.0);
        return jobj({{"tempo", jnum(doc.song().tempo)}});
      }
      if (action == "forget") {
        log.clear();
        return jobj({{"forgotten", jbool(true)}});
      }
      err = "unknown";
      return Json();
    };
  }
  void play(double on, double off, int pitch) {
    log.append(on, in, 0x90, static_cast<uint8_t>(pitch), 100);
    log.append(off, in, 0x80, static_cast<uint8_t>(pitch), 0);
  }
  Json rpc(const std::string& method, Json params = Json::makeObject()) {
    Json m = jobj({{"jsonrpc", jstr("2.0")}, {"id", jnum(nextId++)}, {"method", jstr(method)}, {"params", params}});
    return parseJ(session.handle(dump(m)));
  }
  Json callJ(const std::string& tool, const std::string& args) {
    Json r = rpc("tools/call", jobj({{"name", jstr(tool)}, {"arguments", parseJ(args)}}));
    if (const Json* res = r.find("result")) return *res;
    return r;
  }
  static bool isError(const Json& res) { return !res.find("result") && (res.find("error") || (res.find("isError") && res.find("isError")->boolean)); }
  static Json data(const Json& res) { return res.find("structuredContent") ? *res.find("structuredContent") : Json(); }
  static std::string text(const Json& res) {
    if (const Json* e = res.find("error")) return e->text("message");
    const Json* c = res.find("content");
    return c && !c->array.empty() ? c->array[0].text("text") : std::string();
  }
  std::string refused(const std::string& tool, const std::string& args, const std::string& what) {
    const Song before = doc.song();
    const size_t pos = doc.history().position();
    const uint64_t written = log.written();
    Json r = callJ(tool, args);
    expect(isError(r), what.c_str());
    expect(doc.song() == before && doc.history().position() == pos && log.written() == written, (what + ": nothing changed").c_str());
    return text(r);
  }
};

bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

void listed() {
  Fixture f;
  Json list = f.rpc("tools/list");
  int found = 0;
  for (const auto& t : list.find("result")->find("tools")->array) {
    const std::string n = t.text("name");
    if (n != "capture_played" && n != "capture_state" && n != "capture_use_tempo" && n != "capture_forget") continue;
    ++found;
    Json h = f.rpc("tools/call", jobj({{"name", jstr("help")}, {"arguments", jobj({{"topic", jstr(n)}})}}));
    expect(t.text("description").size() > 60 && !Fixture::isError(*h.find("result")), (n + ": described, with a help topic").c_str());
  }
  expect(found == 4, "listed: capture_played, capture_state, capture_use_tempo, capture_forget");
  f.env.app.capture = nullptr;
  for (const char* t : {"capture_played", "capture_state", "capture_use_tempo", "capture_forget"})
    expect(contains(f.refused(t, "{}", std::string("headless: ") + t + " refused"), "running Gridline app"), (std::string("headless: ") + t + " says it needs the app").c_str());
}

void captures() {
  Fixture f;
  f.play(10.0, 10.4, 60);
  f.play(10.5, 10.9, 64);
  f.clock = 12.0;
  const size_t before = f.doc.history().position();
  Json r = f.callJ("capture_played", "{}");
  expect(!Fixture::isError(r) && Fixture::data(r).num("notes") == 2, ("capture_played: the two notes (" + Fixture::text(r) + ")").c_str());
  expect(f.doc.history().position() == before + 1 && f.doc.history().undoLabel().rfind("AI: ", 0) == 0, "capture_played: one undo step \"AI: ...\"");
  f.play(13.0, 13.2, 67);
  f.clock = 14.0;
  Json q = f.callJ("capture_played", "{\"take\": \"bars\", \"bars\": 8, \"quantise_starts\": true}");
  expect(!Fixture::isError(q) && Fixture::data(q).find("quantised") && Fixture::data(q).find("quantised")->boolean && f.last.notes == 1,
         ("capture_played: take bars 8, quantise_starts reach the capture (" + Fixture::text(q) + ", " + std::to_string(f.last.notes) + ")").c_str());
  expect(Fixture::isError(f.callJ("capture_played", "{\"take\": \"verse\"}")), "capture_played: an unknown take is refused");
  // capture_state reads counts, never notes
  Json s = f.callJ("capture_state", "{}");
  const Json d = Fixture::data(s);
  expect(!Fixture::isError(s) && d.num("keptNotes") == 3 && d.find("channels") && d.find("inputs"), "capture_state: counts, channels and inputs");
  const std::string all = dump(d);
  expect(!contains(all, "\"pitch\"") && !contains(all, "\"events\"") && !contains(all, "\"notes\":["), "capture_state: never the notes or events themselves");
  Json t = f.callJ("capture_use_tempo", "{}");
  expect(!Fixture::isError(t) && std::fabs(f.doc.song().tempo - 96.0) < 0.01 && f.doc.history().undoLabel().rfind("AI: ", 0) == 0, "capture_use_tempo: the tempo, one undo step");
}

void permissions() {
  Fixture f;
  f.play(10.0, 10.4, 60);
  f.clock = 12.0;
  // edits off
  f.env.allowEdits = false;
  f.refused("capture_played", "{}", "edits off: capture_played refused");
  f.refused("capture_use_tempo", "{}", "edits off: capture_use_tempo refused");
  f.refused("capture_forget", "{}", "edits off: capture_forget refused");
  expect(!Fixture::isError(f.callJ("capture_state", "{}")), "edits off: capture_state still reads");
  f.refused("capture_state", "{\"keep_minutes\": 20}", "edits off: capture_state's settings refused");
  expect(static_cast<int>(f.settings.getNumber("capture.keepMinutes")) == 10, "edits off: keep stays 10");
  f.env.allowEdits = true;
  // listening: only the user switches it on
  f.settings.set("capture.enabled", false);
  expect(contains(f.refused("capture_state", "{\"listen\": true}", "listen true refused"), "user's to switch on") && !f.settings.getBool("capture.enabled"),
         "listen true: the user's to switch on");
  f.settings.set("capture.enabled", true);
  expect(!Fixture::isError(f.callJ("capture_state", "{\"listen\": false}")) && !f.settings.getBool("capture.enabled"), "listen false: taken");
  expect(Fixture::isError(f.callJ("capture_state", "{\"keep_minutes\": 7}")) && static_cast<int>(f.settings.getNumber("capture.keepMinutes")) == 10, "keep_minutes: only the choices");
  expect(!Fixture::isError(f.callJ("capture_state", "{\"keep_minutes\": 30}")) && static_cast<int>(f.settings.getNumber("capture.keepMinutes")) == 30, "keep_minutes 30: taken");
  // the Propose level
  f.env.propose = true;
  const size_t pos = f.doc.history().position();
  Json p = f.callJ("capture_played", "{}");
  expect(!Fixture::isError(p) && f.doc.history().position() == pos && f.env.proposals.size() == 1, "propose: capture_played waits as a proposal (nothing changed)");
  const std::string fr = f.refused("capture_forget", "{}", "propose: capture_forget refused");
  expect(contains(fr, "cannot be proposed") || contains(fr, "confirms it in the app"), ("propose: forgetting is the user's to confirm (" + fr + ")").c_str());
  f.refused("capture_state", "{\"keep_minutes\": 60}", "propose: capture_state's settings refused");
  f.env.propose = false;
  // forget
  Json g = f.callJ("capture_forget", "{}");
  expect(!Fixture::isError(g) && f.log.written() == 0, "capture_forget: the log emptied");
}

}  // namespace

int main() {
  listed();
  captures();
  permissions();
  return finish();
}
