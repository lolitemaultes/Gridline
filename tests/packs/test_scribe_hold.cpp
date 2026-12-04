// Gridline - Scribe held for 0.8.0 (core/HeldFeatures.h): with the switch off, Scribe is offered
// nowhere (the plugin catalogue and its category groups, the instrument guide, the MCP tools and
// plugin list, the Lua project API) and its engine makes nothing, while a project saved with a
// Scribe channel and a clip with note edits loads and saves again with that state untouched.
// (The engine's own checks run with the switch on: test_scribe_edit, test_scribe_link, ...)
#include <cstdio>
#include <string>
#include "../../src/core/HeldFeatures.h"
#include "../../src/core/Document.h"
#include "../../src/core/InstrumentGuide.h"
#include "../../src/core/Json.h"
#include "../../src/core/Mcp.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Project.h"
#include "../../src/core/ProjectScript.h"
#include "../../src/core/Song.h"
#include "../../src/engine/Generators.h"
#include "../../src/engine/pitch/ScribeLink.h"
#include "../../src/engine/pitch/ScribeModel.h"
#include "../../src/packs/Packs.h"
#include "../Check.h"

using namespace gl;
namespace sc = gl::pitch::scribe;
namespace lk = gl::pitch::link;

namespace {

void testNotOffered() {
  expect(!held::kScribeReleased && !held::scribe(), "the switch is off in this build (and GRIDLINE_DEV_SCRIBE is not set)");
  bool inCatalogue = false;
  for (const PluginInfo& p : pluginCatalog()) inCatalogue = inCatalogue || p.type == "gl.scribe" || p.name == "Scribe";
  expect(!inCatalogue && findPlugin("gl.scribe") == nullptr, "not in the plugin catalogue (browser, pickers, Add menus, CLI, Suite)");
  bool pitchGroup = false, inGroups = false;
  for (int k = 0; k < 3; ++k)
    for (const CatalogGroup& g : catalogGroups(static_cast<PluginKind>(k))) {
      if (static_cast<PluginKind>(k) == PluginKind::Generator && g.category == "Pitch") pitchGroup = true;
      for (const PluginInfo* p : g.items) inGroups = inGroups || p->type == "gl.scribe";
    }
  expect(!inGroups, "in no category group of any picker");
  expect(!pitchGroup, "no Pitch instrument category (the Clips browser's Pitch chip was Scribe's)");
  expect(guide::find("gl.scribe") == nullptr && guide::shortLine("gl.scribe").empty(), "not in the instrument guide");
  for (const auto& e : guide::instruments()) expect(std::string(e.type) != "gl.scribe", "guide entries: no Scribe");
  expect(packs::createGenerator("gl.scribe") == nullptr && packs::createEffect("gl.scribe") == nullptr, "its engine makes no instance");
  PluginState st = defaultPluginState("gl.scribe");
  ChannelAux aux;
  expect(!packs::prepareAux(st, aux), "no pack prepares data for it");
  // MCP: no scribe_notes tool, no Scribe in the plugin list
  bool tool = mcp::findTool("scribe_notes") != nullptr;
  for (const mcp::Tool& t : mcp::tools()) tool = tool || t.name.find("scribe") != std::string::npos;
  expect(!tool, "MCP: no Scribe tool");
  const std::string catJson = mcp::dump(mcp::pluginCatalogJson("", "", true));
  expect(catJson.find("gl.scribe") == std::string::npos && catJson.find("Scribe") == std::string::npos, "MCP: not in list_plugin_catalog");
  // Lua: no project.scribe
  Document d;
  d.reset(makeEmptySong());
  script::SimpleProjectHost host{d};
  script::Vm vm;
  script::openProjectApi(vm, host);
  const script::ProjectRunResult r = script::runProject(vm, host, "assert(project.scribe == nil)", "test", "script: held");
  expect(r.ok, ("Lua: no project.scribe (" + r.error + ")").c_str());
}

// A project from a build that had Scribe: a Scribe channel with its audio, settings and notes, and an
// audio clip with note edits.
Song songWithScribe(ObjectId& scribeCh, ObjectId& clipId) {
  Song s = makeEmptySong();
  Channel voice;
  voice.id = s.allocateId();
  voice.name = "voice";
  voice.plugin = defaultPluginState("gl.sampler");
  voice.plugin.data = "/nowhere/voice.wav";
  voice.mixerTrack = s.masterId();
  voice.audioClip = true;
  s.channels.push_back(voice);
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Audio;
  c.source = voice.id;
  c.length = s.ppq * 8;
  sc::Model m;
  m.src = {"abcdef0123456789", 48000, 480000, 1};
  for (int i = 0; i < 3; ++i) {
    sc::NoteEdit e;
    e.id = "a." + sc::idBase36(static_cast<uint64_t>(i));
    e.t0 = i * 20000, e.t1 = i * 20000 + 15000;
    e.orig = 60.25f + static_cast<float>(i);
    e.pitch = e.orig + 1.0f;
    m.notes.push_back(e);
  }
  c.scribe = lk::clipLinkText(lk::ClipLink{}, m);
  s.playlist.push_back(c);
  clipId = c.id;
  Channel sb;
  sb.id = s.allocateId();
  sb.name = "Scribe";
  sb.plugin.type = "gl.scribe";
  sb.plugin.params = {1.f, 0.f, -6.f, 4.f, 1.5f};  // bypass, follow, level, start beat, offset
  sb.plugin.data = "/nowhere/take.wav";
  sb.plugin.model = jsonCompact(sc::toJson(m));
  sb.mixerTrack = s.masterId();
  s.channels.push_back(sb);
  scribeCh = sb.id;
  return s;
}

void testProjectKeepsState() {
  ObjectId ch = kNoId, clip = kNoId;
  const Song s = songWithScribe(ch, clip);
  const std::string text = projectToText(s);
  Song loaded;
  std::string err;
  expect(loadProjectText(text, "/nowhere/held.gridline", loaded, &err), ("a project with Scribe loads (" + err + ")").c_str());
  const Channel* lc = loaded.channel(ch);
  expect(lc != nullptr, "the Scribe channel is kept");
  if (lc) {
    const Channel* oc = s.channel(ch);
    expect(lc->plugin.type == "gl.scribe" && lc->name == "Scribe", "its type and name are kept (shown as a plugin this version does not have)");
    expect(lc->plugin.params == oc->plugin.params, "its settings are kept untouched (not trimmed or reset)");
    expect(lc->plugin.data == oc->plugin.data && lc->plugin.model == oc->plugin.model, "its audio and its notes are kept");
  }
  const Clip* lclip = loaded.clip(clip);
  expect(lclip && lclip->scribe == s.clip(clip)->scribe, "the clip's note edits are kept");
  expect(projectToText(loaded) == text, "saved again, the project is the same text (0.8.0 opens it as it was)");
  PluginState st = lc ? lc->plugin : PluginState{};
  normalizePluginState(st);
  expect(lc && st == lc->plugin, "normalizing leaves the held plugin's state alone");
  // in a document (undo, edits elsewhere) it stays as it was
  Document d;
  d.reset(loaded);
  d.editSong("rename", [](Song& x) { x.channels[0].name = "lead voice"; });
  expect(d.song().channel(ch) && d.song().channel(ch)->plugin == lc->plugin && d.song().clip(clip)->scribe == lclip->scribe,
         "an edit elsewhere leaves it untouched");
}

}  // namespace

int main() {
  testNotOffered();
  testProjectKeepsState();
  return finish();
}
