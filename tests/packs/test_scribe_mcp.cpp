// Gridline - Scribe over MCP, the K-470 K6 tools (k470-scribe-engine/PLAN.md 3.8), on a Scribe channel of generated
// chords, driven as the app's tick drives it:
//   1. scribe_status: phase and percent, mode melody, the analyser and renderer, the chords hint (it reads as chords)
//   2. scribe_notes list: each note's confidence; the Scribe's mode and versions
//   3. scribe_analyse chords: one undo step, the notes found again as chords and parts; list gives voice and doubled;
//      undo brings the melody back; asking for the mode it already has changes nothing
//   4. scribe_update_engine: refused on the newest engine; on an older one the first call starts it, later calls say
//      it is on its way, the call that finds it done applies it as one undo step
//   5. the tools are there only while Scribe is offered (test_scribe_release checks they are offered in the release)
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>
#include "../../src/core/HeldFeatures.h"
#include "../../src/core/Mcp.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/ProjectScript.h"
#include "../../src/engine/Export.h"
#include "../../src/engine/Render.h"
#include "../../src/engine/Sample.h"
#include "../../src/engine/pitch/ScribeLink.h"
#include "../Check.h"
#include "scribe_poly_synth.h"

namespace fs = std::filesystem;
namespace lk = gl::pitch::link;
namespace sc = gl::pitch::scribe;
namespace sp = scribe_poly;
using namespace gl;

namespace {

Document* gDoc = nullptr;
ObjectId gChan = kNoId;
std::string gPath;

const Channel& chan() { return *gDoc->song().channel(gChan); }

sc::Model model() {
  sc::Model m;
  Json j;
  if (!chan().plugin.model.empty() && jsonParse(chan().plugin.model, j)) sc::fromJson(j, m);
  return m;
}

// One app tick for the Scribe channel: the link reads its sound and writes a seeded model back (not an undo step).
void tick() {
  sc::Model m = model(), wb;
  if (lk::Service::get().update(lk::pluginOwner(gPath, gChan), sampleCache().request(gPath), m, &wb)) {
    const std::string out = jsonCompact(sc::toJson(wb));
    gDoc->patchSong([&](Song& s) {
      if (Channel* c = s.channel(gChan)) c->plugin.model = out;
    });
  }
}

mcp::ToolResult call(mcp::Environment& env, const char* tool, const std::string& args) {
  const mcp::Tool* t = mcp::findTool(tool);
  if (!t) return {Json::makeObject(), std::string("no tool ") + tool, false, {}};
  Json a;
  jsonParse(args, a);
  return t->run(env, a);
}

template <class F>
bool until(F done, int ms = 120000) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (std::chrono::steady_clock::now() < end) {
    tick();
    if (done()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return false;
}

const Json* field(const Json& o, const char* k) { return o.find(k); }
std::string text(const Json& o, const char* k) { return o.text(k, ""); }
double num(const Json& o, const char* k) { return o.num(k, -999); }
bool flag(const Json* o, const char* k) {
  const Json* v = o ? o->find(k) : nullptr;
  return v && v->is(Json::Type::Bool) && v->boolean;
}

}  // namespace

int main() {
  held::offerScribeForDevelopment();  // Scribe is held for 0.8.0: this test checks its tools
  expect(mcp::findTool("scribe_analyse") && mcp::findTool("scribe_update_engine") && mcp::findTool("scribe_status"), "the three tools are offered");
  expect(mcp::findTool("scribe_status") && mcp::findTool("scribe_status")->readOnly, "scribe_status only reads");
  expect(mcp::findTool("scribe_analyse") && !mcp::findTool("scribe_analyse")->readOnly && !mcp::findTool("scribe_update_engine")->readOnly,
         "scribe_analyse and scribe_update_engine edit");

  const std::string dir = (fs::temp_directory_path() / "gl_scribe_mcp").string();
  fs::remove_all(dir);
  lk::Service::get().setFolders(dir + "/proj", dir + "/cache");
  sp::Opts o;
  o.seed = 9600, o.kind = sp::Kind::Keys, o.seconds = 5;
  const sp::Piece p = sp::make(o);
  gPath = dir + "/src/chords.wav";
  {
    AudioBuffer b(1, p.x.size());
    for (size_t i = 0; i < p.x.size(); ++i) b.data[i] = p.x[i];
    fs::create_directories(fs::path(gPath).parent_path());
    writeWavFile(gPath, b, static_cast<int>(p.sr), 32);
  }
  Document d;
  d.reset(makeEmptySong());
  gDoc = &d;
  d.patchSong([&](Song& s) {
    Channel c;
    c.id = s.allocateId();
    c.name = "chords";
    c.plugin = defaultPluginState("gl.scribe");
    c.plugin.data = gPath;
    c.mixerTrack = s.masterId();
    s.channels.push_back(c);
    gChan = c.id;
  });
  const std::string ch = "{\"channel\": " + std::to_string(d.song().channels.size()) + "}";
  auto withCh = [&](const std::string& extra) { return "{\"channel\": " + std::to_string(d.song().channels.size()) + ", " + extra + "}"; };
  script::SimpleProjectHost host{d};
  mcp::Environment env{d, host};
  expect(until([] { return !model().notes.empty(); }), "the Scribe channel is seeded (melody)");

  // ---- 1. status
  const size_t steps0 = d.history().position();
  mcp::ToolResult st;
  expect(until([&] {
           st = call(env, "scribe_status", ch);
           const Json* h = field(st.data, "chords_hint");
           return st.error.empty() && flag(h, "ready");
         }),
         "scribe_status: the chords hint is ready");
  std::printf("status: %s\n", jsonCompact(st.data).c_str());
  expect(st.error.empty() && text(st.data, "mode") == "melody" && num(st.data, "analyser") == 3 && num(st.data, "renderer") == 1,
         "scribe_status: melody, analyser 3, renderer 1");
  expect(!text(st.data, "phase").empty() && num(st.data, "percent") >= 0 && num(st.data, "notes") > 0, "scribe_status: phase, percent, notes");
  {
    const Json* h = field(st.data, "chords_hint");
    expect(flag(h, "sounds_like_chords"), "scribe_status: chords read as chords");
  }
  expect(steps0 == d.history().position(), "scribe_status is no undo step");

  // ---- 2. list
  {
    const mcp::ToolResult r = call(env, "scribe_notes", withCh("\"op\": \"list\""));
    const Json* ns = field(r.data, "notes");
    bool conf = ns && !ns->array.empty();
    if (ns)
      for (const Json& n : ns->array) conf = conf && n.find("confidence") && !n.find("voice");
    expect(r.error.empty() && conf, "scribe_notes list: each note's confidence (no voice in a melody)");
    expect(text(r.data, "mode") == "melody" && num(r.data, "analyser") == 3 && field(r.data, "engine_outdated"), "scribe_notes list: mode and versions");
  }

  // ---- 3. analyse as chords
  const sc::Model melodic = model();
  {
    const mcp::ToolResult r = call(env, "scribe_analyse", withCh("\"mode\": \"chords\""));
    expect(r.error.empty() && num(r.data, "changed") == 1 && text(r.data, "mode") == "chords", "scribe_analyse chords");
    expect(d.history().position() == steps0 + 1, "one undo step");
    expect(model().ana.mode == "polyphonic" && model().notes.empty(), "the notes go, to be found again as chords");
  }
  expect(until([] { return !model().notes.empty(); }), "seeded again as chords and parts");
  {
    const mcp::ToolResult r = call(env, "scribe_notes", withCh("\"op\": \"list\""));
    const Json* ns = field(r.data, "notes");
    bool voices = ns && !ns->array.empty(), deep = false;
    if (ns)
      for (const Json& n : ns->array) {
        voices = voices && n.find("voice") && n.find("doubled") && n.find("confidence");
        deep = deep || n.num("voice", 0) >= 1;
      }
    std::printf("chords: %zu notes, analyser %g\n", ns ? ns->array.size() : 0, num(r.data, "analyser"));
    expect(r.error.empty() && voices && deep, "scribe_notes list in chords and parts: voice, doubled, confidence per note (voices above 0)");
    expect(text(r.data, "mode") == "chords" && num(r.data, "analyser") == 1, "the polyphonic analyser's version");
  }
  {
    const mcp::ToolResult r = call(env, "scribe_analyse", withCh("\"mode\": \"chords\""));
    expect(r.error.empty() && num(r.data, "changed") == 0 && d.history().position() == steps0 + 1, "asking for chords again changes nothing");
    expect(!call(env, "scribe_analyse", withCh("\"mode\": \"loud\"")).error.empty(), "an unknown mode is refused");
  }
  {
    const mcp::ToolResult r = call(env, "scribe_status", ch);
    expect(r.error.empty() && text(r.data, "mode") == "chords" && !field(r.data, "chords_hint"), "status in chords and parts: no hint");
  }
  d.undo();
  expect(model().ana.mode == "melodic" && model().notes.size() == melodic.notes.size() && model().ana.file == melodic.ana.file, "undo: the melody back");

  // ---- 4. update the note engine
  expect(!call(env, "scribe_update_engine", ch).error.empty(), "scribe_update_engine: refused on the newest engine");
  {
    sc::Model old = model();
    old.ana.version = 2;  // (made with the analyser before this one)
    old.notes[0].pitch += 1;  // an edit to carry over
    const std::string text2 = jsonCompact(sc::toJson(old));
    d.editChannel(gChan, "an older Scribe", [&](Channel& c) { c.plugin.model = text2; });
  }
  const size_t steps1 = d.history().position();
  mcp::ToolResult u = call(env, "scribe_update_engine", ch);
  expect(u.error.empty() && text(u.data, "state") == "analysing" && d.history().position() == steps1, "the first call starts it (no step yet)");
  expect(until([&] {
           u = call(env, "scribe_update_engine", ch);
           return !u.error.empty() || text(u.data, "state") == "done";
         }),
         "a later call finds it done");
  std::printf("update: %s %s\n", u.error.c_str(), jsonCompact(u.data).c_str());
  expect(u.error.empty() && text(u.data, "state") == "done" && num(u.data, "analyser") == 3 && d.history().position() == steps1 + 1,
         "applied as one undo step, on analyser 3");
  expect(model().ana.version == 3 && num(u.data, "mapped") >= 1, "the edit carried over");

  lk::Service::get().reset();
  fs::remove_all(dir);
  return finish();
}
