// Gridline - Scribe is public in 0.8.0 (user 2026-12-08; core/HeldFeatures.h kScribeReleased): it is
// offered everywhere a built-in instrument is (the plugin catalogue and its Pitch category, the
// instrument guide, the engine, the MCP scribe_notes tool and plugin list, the Lua project API), with
// no developer switch. A project saved with a Scribe channel and a clip with note edits (also one
// saved by 0.7.9, which held Scribe back) loads and saves again with that state untouched.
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
#include "../../src/packs/scribe/scribe.h"
#include "../Check.h"

using namespace gl;
namespace sc = gl::pitch::scribe;
namespace lk = gl::pitch::link;

namespace {

void testOffered() {
  expect(held::kScribeReleased && held::scribe(), "the switch is on in this build (no GRIDLINE_DEV_SCRIBE needed)");
  bool inCatalogue = false;
  for (const PluginInfo& p : pluginCatalog()) inCatalogue = inCatalogue || (p.type == "gl.scribe" && p.name == "Scribe");
  expect(inCatalogue && findPlugin("gl.scribe") != nullptr, "in the plugin catalogue (browser, pickers, Add menus, CLI, Suite)");
  bool pitchGroup = false, inGroups = false;
  for (int k = 0; k < 3; ++k)
    for (const CatalogGroup& g : catalogGroups(static_cast<PluginKind>(k))) {
      if (static_cast<PluginKind>(k) == PluginKind::Generator && g.category == "Pitch") pitchGroup = true;
      for (const PluginInfo* p : g.items) inGroups = inGroups || p->type == "gl.scribe";
    }
  expect(inGroups, "in a category group of the instrument pickers");
  expect(pitchGroup, "the Pitch instrument category is back (the Clips browser's Pitch chip)");
  expect(guide::find("gl.scribe") != nullptr && !guide::shortLine("gl.scribe").empty(), "in the instrument guide, with its short line");
  expect(packs::createGenerator("gl.scribe") != nullptr, "its engine makes an instance");
  expect(mcp::findTool("scribe_notes") != nullptr, "MCP: the scribe_notes tool");
  expect(mcp::findTool("scribe_load_audio") != nullptr && mcp::findTool("scribe_record") != nullptr &&
             mcp::findTool("scribe_render") != nullptr,
         "MCP: the scribe_load_audio, scribe_record and scribe_render tools");
  const std::string catJson = mcp::dump(mcp::pluginCatalogJson("", "", true));
  expect(catJson.find("gl.scribe") != std::string::npos, "MCP: in list_plugin_catalog");
  Document d;
  d.reset(makeEmptySong());
  script::SimpleProjectHost host{d};
  script::Vm vm;
  script::openProjectApi(vm, host);
  const script::ProjectRunResult r = script::runProject(vm, host, "assert(project.scribe ~= nil)", "test", "script: released");
  expect(r.ok, ("Lua: project.scribe (" + r.error + ")").c_str());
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
  // a whole saved state as 0.8.0 writes it, every setting away from its default
  sb.plugin = defaultPluginState("gl.scribe");
  sb.plugin.params.resize(gl::packs::scribe::PCount);
  sb.plugin.params[gl::packs::scribe::PBypass] = 1.f;
  sb.plugin.params[gl::packs::scribe::PFollow] = 0.f;
  sb.plugin.params[gl::packs::scribe::PLevel] = -6.f;
  sb.plugin.params[gl::packs::scribe::PStartBeat] = 4.f;
  sb.plugin.params[gl::packs::scribe::POffset] = 1.5f;
  sb.plugin.params[gl::packs::scribe::PEnd] = 7.25f;
  sb.plugin.params[gl::packs::scribe::PFadeIn] = 12.f;
  sb.plugin.params[gl::packs::scribe::PFadeOut] = 40.f;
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
  expect(loadProjectText(text, "/nowhere/scribe.gridline", loaded, &err), ("a project with Scribe loads (" + err + ")").c_str());
  const Channel* lc = loaded.channel(ch);
  expect(lc != nullptr, "the Scribe channel is kept");
  if (lc) {
    const Channel* oc = s.channel(ch);
    expect(lc->plugin.type == "gl.scribe" && lc->name == "Scribe", "its type and name are kept");
    expect(lc->plugin.params == oc->plugin.params, "its settings are kept untouched (not trimmed or reset)");
    expect(lc->plugin.data == oc->plugin.data && lc->plugin.model == oc->plugin.model, "its audio and its notes are kept");
  }
  const Clip* lclip = loaded.clip(clip);
  expect(lclip && lclip->scribe == s.clip(clip)->scribe, "the clip's note edits are kept");
  expect(projectToText(loaded) == text, "saved again, the project is the same text");
  PluginState st = lc ? lc->plugin : PluginState{};
  normalizePluginState(st);
  expect(lc && st == lc->plugin, "normalizing leaves its state alone");
  // in a document (undo, edits elsewhere) it stays as it was
  Document d;
  d.reset(loaded);
  d.editSong("rename", [](Song& x) { x.channels[0].name = "lead voice"; });
  expect(d.song().channel(ch) && d.song().channel(ch)->plugin == lc->plugin && d.song().clip(clip)->scribe == lclip->scribe,
         "an edit elsewhere leaves it untouched");
}

}  // namespace

// A Scribe state saved before 0.8.0 (five settings, no end or fades) keeps its five values and gets
// the new ones at their defaults: the fades start off, so the take plays as it did.
void testOldStateLoads() {
  namespace sp = gl::packs::scribe;
  PluginState st;
  st.type = "gl.scribe";
  st.params = {1.f, 0.f, -6.f, 4.f, 1.5f};
  normalizePluginState(st);
  const PluginState d = defaultPluginState("gl.scribe");
  expect(static_cast<int>(st.params.size()) == sp::PCount && static_cast<int>(d.params.size()) == sp::PCount,
         "an old state gets every setting");
  if (static_cast<int>(st.params.size()) == sp::PCount) {
    expect(st.params[sp::PBypass] == 1.f && st.params[sp::PFollow] == 0.f && st.params[sp::PLevel] == -6.f &&
               st.params[sp::PStartBeat] == 4.f && st.params[sp::POffset] == 1.5f,
           "its five saved values are kept");
    expect(st.params[sp::PEnd] == d.params[sp::PEnd] && st.params[sp::PFadeIn] == 0.f && st.params[sp::PFadeOut] == 0.f,
           "the end and the fades start at their defaults (no fade)");
  }
}

int main() {
  testOffered();
  testProjectKeepsState();
  testOldStateLoads();
  return finish();
}
