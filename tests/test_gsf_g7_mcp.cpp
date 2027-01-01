// Gridline - GSF G7 (K-530): the assistant tools for the controls on screen (McpGsfUi.cpp), in the k479 style: a real
// MCP session on a song, the app's side (AppBridge::ui) stood in for by a bridge over one project parameter (the
// master's volume, "panel/vol") and one view value ("panel/zoom"), as GsfControls' mcpUi treats them. Checks:
//   - ui_controls and ui_set are listed, described, with a help topic; ui_controls is read-only, ui_set is not;
//   - headless both say they need the running app;
//   - ui_controls returns the app's list; ui_set of a project control is one undo step "AI: ...";
//   - edits off: ui_set refused (nothing changes), ui_controls still reads;
//   - the Propose level: a project control's set becomes a proposal (nothing changed); the bridge is told it proposes,
//     so a view control is refused; an error from the app is the tool's error.
#include <cmath>
#include <string>
#include "Check.h"
#include "core/Document.h"
#include "core/Mcp.h"
#include "core/ProjectScript.h"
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
  int nextId = 1;
  double zoom = 1.0;
  bool sawProposing = false;

  Fixture() {
    doc.reset(makeTestSong());
    env.app.ui = [this](const std::string& action, const Json& a, std::string& err) -> Json {
      const ParamId vol = mixerParam(doc.song().mixer[0].id, MixerParam::Volume);
      if (action == "list")
        return jobj({{"controls", jarr({jobj({{"path", jstr("panel/vol")}, {"kind", jstr("knob")}}), jobj({{"path", jstr("panel/zoom")}, {"kind", jstr("knob")}})})},
                     {"total", jnum(2)}});
      const bool proposing = a.find("proposing") && a.find("proposing")->boolean;
      sawProposing = sawProposing || proposing;
      if (a.text("path") == "panel/vol") {
        doc.setParam(vol, a.num("value"), false);
        return jobj({{"path", jstr("panel/vol")}, {"text", jstr("set")}});
      }
      if (a.text("path") == "panel/zoom") {
        if (proposing) {
          err = "panel/zoom changes the view, not the project";
          return Json();
        }
        zoom = a.num("value");
        return jobj({{"path", jstr("panel/zoom")}, {"text", jstr("set")}, {"view", jbool(true)}});
      }
      err = "no control at " + a.text("path");
      return Json();
    };
    rpc("initialize", jobj({{"protocolVersion", jstr("2025-06-18")}, {"clientInfo", jobj({{"name", jstr("g7")}})}}));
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
  static bool isError(const Json& res) { return res.find("error") || (res.find("isError") && res.find("isError")->boolean); }
  static std::string text(const Json& res) {
    if (const Json* e = res.find("error")) return e->text("message");
    const Json* c = res.find("content");
    return c && !c->array.empty() ? c->array[0].text("text") : std::string();
  }
  double vol() const { return doc.song().mixer[0].volume; }
};

bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

void listed() {
  Fixture f;
  Json list = f.rpc("tools/list");
  int found = 0;
  for (const auto& t : list.find("result")->find("tools")->array) {
    const std::string n = t.text("name");
    if (n != "ui_controls" && n != "ui_set") continue;
    ++found;
    Json h = f.rpc("tools/call", jobj({{"name", jstr("help")}, {"arguments", jobj({{"topic", jstr(n)}})}}));
    expect(t.text("description").size() > 60 && !Fixture::isError(*h.find("result")), (n + ": described, with a help topic").c_str());
    const Json* ann = t.find("annotations");
    const bool ro = ann && ann->find("readOnlyHint") && ann->find("readOnlyHint")->boolean;
    expect(ro == (n == "ui_controls"), (n + (n == "ui_controls" ? ": read-only" : ": not read-only")).c_str());
  }
  expect(found == 2, "listed: ui_controls, ui_set");
  f.env.app.ui = nullptr;
  for (const char* t : {"ui_controls", "ui_set"}) {
    const Json r = f.callJ(t, std::string(t) == "ui_set" ? "{\"path\": \"panel/vol\", \"value\": 0.5}" : "{\"path\": \"panel\"}");
    expect(Fixture::isError(r) && contains(Fixture::text(r), "running Gridline app"), (std::string("headless: ") + t + " says it needs the app").c_str());
  }
}

void calls() {
  Fixture f;
  const Json l = f.callJ("ui_controls", "{\"path\": \"panel\"}");
  expect(!Fixture::isError(l) && contains(Fixture::text(l), "panel/zoom"), "ui_controls returns the app's list");
  const size_t pos = f.doc.history().position();
  const Json s = f.callJ("ui_set", "{\"path\": \"panel/vol\", \"value\": 0.25}");
  expect(!Fixture::isError(s) && std::fabs(f.vol() - 0.25) < 1e-9, "ui_set: the project control is set");
  expect(f.doc.history().position() == pos + 1 && f.doc.history().undoLabel().rfind("AI: ", 0) == 0, "ui_set: one undo step \"AI: ...\"");
  const Json z = f.callJ("ui_set", "{\"path\": \"panel/zoom\", \"value\": 2}");
  expect(!Fixture::isError(z) && f.zoom == 2.0 && f.doc.history().position() == pos + 1, "ui_set: a view control changes the view, no undo step");
  const Json bad = f.callJ("ui_set", "{\"path\": \"panel/none\", \"value\": 1}");
  expect(Fixture::isError(bad) && contains(Fixture::text(bad), "no control at panel/none"), "ui_set: the app's refusal is the tool's error");
  expect(f.doc.history().position() == pos + 1, "ui_set: a refusal leaves no undo step");
}

void editsOff() {
  Fixture f;
  f.env.allowEdits = false;
  const double v0 = f.vol();
  const Json s = f.callJ("ui_set", "{\"path\": \"panel/vol\", \"value\": 0.1}");
  expect(Fixture::isError(s) && f.vol() == v0, "edits off: ui_set refused, nothing changes");
  expect(!Fixture::isError(f.callJ("ui_controls", "{}")), "edits off: ui_controls still reads");
}

void proposing() {
  Fixture f;
  f.env.propose = true;
  const double v0 = f.vol();
  const size_t pos = f.doc.history().position();
  const Json s = f.callJ("ui_set", "{\"path\": \"panel/vol\", \"value\": 0.1}");
  expect(!Fixture::isError(s) && f.vol() == v0 && f.doc.history().position() == pos && f.env.proposals.size() == 1,
         "propose: a project control's set waits as a proposal (nothing changed)");
  expect(f.sawProposing, "propose: the app is told the set is proposed");
  const Json z = f.callJ("ui_set", "{\"path\": \"panel/zoom\", \"value\": 3}");
  expect(Fixture::isError(z) && f.zoom == 1.0, "propose: a view control is refused");
}

}  // namespace

int main() {
  listed();
  calls();
  editsOff();
  proposing();
  return finish();
}
