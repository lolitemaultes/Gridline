// Gridline - assistant tools reach everything (MCP, part two).
//
// Coverage guard: every keyboard command of the registry is listed by list_commands, every plugin
// type is listed by the catalogue and can be put on a channel or a mixer slot and have a parameter
// set through the tools, every setting is listed by get_settings with its access (and every access
// rule still names a setting), every field the project file writes for a channel, pattern, mixer
// track, playlist track, clip, automation clip, marker, Stage room or the song is described for
// inspect / patch, and every tool is described with a schema. A feature that adds a command, plugin,
// setting or project field without that fails here.
//
// Tool families against a real in-process project: create, edit, undo, query for inspect / patch,
// batch, parameter paths, find, duplicate, notes, automation, mixer tracks and sends, Stage rooms,
// arrangements, transport and selection, the app's commands (with a stand-in app), settings, help.
#include <cstring>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include "Check.h"
#include "core/Document.h"
#include "core/HeldFeatures.h"
#include "core/Harmony.h"
#include "core/Keymap.h"
#include "core/Mcp.h"
#include "core/McpInternal.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/NoteSpelling.h"
#include "core/ProjectScript.h"
#include "core/ReceiptSnapshot.h"
#include "core/Settings.h"
#include "core/StageRoomOps.h"
#include "core/SurroundOps.h"
#include "fixtures/TestSong.h"

using namespace gl;
using namespace gl::mcp;
namespace fs = std::filesystem;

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
  double fakeNow = 1000.0;

  explicit Fixture(Song s = makeTestSong()) {
    doc.reset(std::move(s));
    env.now = [this] { return fakeNow += 0.5; };
    rpc("initialize", jobj({{"protocolVersion", jstr("2025-06-18")}, {"clientInfo", jobj({{"name", jstr("k281")}})}}));
  }
  Json rpc(const std::string& method, Json params = Json::makeObject()) {
    Json m = jobj({{"jsonrpc", jstr("2.0")}, {"id", jnum(nextId++)}, {"method", jstr(method)}, {"params", params}});
    return parseJ(session.handle(dump(m)));
  }
  Json call(const std::string& tool, Json args = Json::makeObject()) {
    Json r = rpc("tools/call", jobj({{"name", jstr(tool)}, {"arguments", args}}));
    if (const Json* res = r.find("result")) return *res;
    return r;
  }
  Json callJ(const std::string& tool, const std::string& args) { return call(tool, parseJ(args)); }
  static bool isError(const Json& res) { return !res.find("result") && (res.find("error") || (res.find("isError") && res.find("isError")->boolean)); }
  static Json data(const Json& res) { return res.find("structuredContent") ? *res.find("structuredContent") : Json(); }
  static std::string text(const Json& res) {
    if (const Json* e = res.find("error")) return e->text("message");
    const Json* c = res.find("content");
    return c && !c->array.empty() ? c->array[0].text("text") : std::string();
  }
  // An edit that must succeed as one undo step.
  Json edit(const std::string& tool, const std::string& args, const std::string& what) {
    const size_t before = doc.history().position();
    Json r = callJ(tool, args);
    const bool ok = !isError(r);
    if (!ok) std::printf("# %s: %s\n", what.c_str(), text(r).c_str());
    expect(ok, what.c_str());
    expect(doc.history().position() == before + 1 && doc.history().undoLabel().rfind("AI: ", 0) == 0, (what + ": one undo step").c_str());
    return data(r);
  }
  // A call that must fail, change nothing and say something.
  std::string refused(const std::string& tool, const std::string& args, const std::string& what) {
    const Song before = doc.song();
    const size_t pos = doc.history().position();
    Json r = callJ(tool, args);
    expect(isError(r), what.c_str());
    expect(doc.song() == before && doc.history().position() == pos, (what + ": nothing changed").c_str());
    return text(r);
  }
};

bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// ================================================================ coverage ====
void commandCoverage() {
  Fixture f;
  Json r = Fixture::data(f.callJ("list_commands", "{\"limit\": 500}"));
  std::set<std::string> ids;
  const size_t total = static_cast<size_t>(r.num("total"));
  for (size_t off = 0; off < total; off += 500) {
    Json page = Fixture::data(f.callJ("list_commands", "{\"limit\": 500, \"offset\": " + std::to_string(off) + "}"));
    for (const auto& c : page.find("commands")->array) ids.insert(c.text("id"));
  }
  size_t missing = 0;
  for (const auto& c : keys::commands())
    if (!ids.count(std::string("cmd:") + c.id)) {
      if (missing++ < 5) std::printf("# keyboard command not listed: %s\n", c.id);
    }
  expect(missing == 0 && !keys::commands().empty(), "coverage: every keyboard command is listed by list_commands");
  expect(contains(dump(r), "needs the Gridline app"), "coverage: headless list_commands says the app runs them");
}

void pluginCoverage() {
  Fixture f;
  Json cat = Fixture::data(f.callJ("list_plugin_catalog", "{}"));
  std::set<std::string> listed;
  for (const auto& p : cat.find("plugins")->array) listed.insert(p.text("type"));
  size_t missing = 0, failed = 0, tried = 0;
  for (const auto& p : pluginCatalog()) {
    if (p.hidden) continue;
    if (!listed.count(p.type)) {
      ++missing;
      std::printf("# plugin not in the catalogue: %s\n", p.type.c_str());
    }
    ++tried;
    std::string ok1, path;
    if (p.kind == PluginKind::Generator) {
      Json r = f.call("add_channel", jobj({{"plugin", jstr(p.type)}}));
      if (Fixture::isError(r)) {
        ++failed;
        std::printf("# add_channel %s: %s\n", p.type.c_str(), Fixture::text(r).c_str());
        continue;
      }
      path = "channel/" + std::to_string(f.doc.song().channels.size()) + "/1";
    } else if (p.kind == PluginKind::Effect) {
      Json r = f.call("add_plugin", jobj({{"mixer", jnum(1)}, {"slot", jnum(1)}, {"plugin", jstr(p.type)}}));
      if (Fixture::isError(r)) {
        ++failed;
        std::printf("# add_plugin %s: %s\n", p.type.c_str(), Fixture::text(r).c_str());
        continue;
      }
      path = "mixer/1/slot/1/1";
    } else {  // note processors: the channel's noteFx list, through patch
      Json fx = jarr({jobj({{"type", jstr(p.type)}})});
      Json r = f.call("patch", jobj({{"path", jstr("channel/1")}, {"set", jobj({{"noteFx", fx}})}}));
      const Channel& c = f.doc.song().channels[0];
      if (Fixture::isError(r) || c.noteFx.empty() || c.noteFx[0].type != p.type) {
        ++failed;
        std::printf("# note processor %s: %s\n", p.type.c_str(), Fixture::text(r).c_str());
      }
      continue;
    }
    if (p.params.empty()) continue;
    Json r = f.call("set_parameters", jobj({{"changes", jarr({jobj({{"path", jstr(path)}, {"value", jnum(0.5)}, {"normalized", jbool(true)}})})}}));
    if (Fixture::isError(r)) {
      ++failed;
      std::printf("# set_parameters %s (%s): %s\n", path.c_str(), p.type.c_str(), Fixture::text(r).c_str());
    }
  }
  expect(missing == 0, "coverage: every plugin type is in list_plugin_catalog");
  expect(failed == 0 && tried > 50, "coverage: every plugin type can be placed and have a parameter set through the tools");
}

void settingsCoverage() {
  Fixture f;
  Settings st;
  int saved = 0;
  f.env.app.settings = &st;
  f.env.app.settingsChanged = [&saved] { ++saved; };
  Json r = Fixture::data(f.callJ("get_settings", "{\"limit\": 2000}"));
  std::set<std::string> listed;
  for (const auto& s : r.find("settings")->array) listed.insert(s.text("key"));
  size_t missing = 0;
  for (const auto& k : st.keys())
    if (!listed.count(k)) ++missing;
  expect(missing == 0 && listed.size() == st.keys().size(), "coverage: every setting is listed by get_settings");
  for (const auto& rule : settingAccessRules()) {
    bool used = false;
    for (const auto& k : st.keys()) used = used || k.compare(0, rule.size(), rule) == 0;
    if (!used) std::printf("# access rule names no setting: %s\n", rule.c_str());
    expect(used, ("coverage: the access rule \"" + rule + "\" still names a setting").c_str());
  }
  bool hiddenShown = false;
  for (const auto& s : r.find("settings")->array)
    if (s.text("access") == "hidden" && s.find("value")) hiddenShown = true;
  expect(!hiddenShown, "settings: hidden settings (tokens) show no value");
  expect(settingAccess("mcp.allowEdits") == SettingAccess::ReadOnly && settingAccess("mcp.token") == SettingAccess::Hidden &&
             settingAccess("scripts.enabled") == SettingAccess::ReadOnly && settingAccess("osc.network") == SettingAccess::ReadOnly,
         "settings: the assistant, script and network switches stay with the user");
  // K-483: which folders and files Gridline reads and writes is the user's choice, wherever the setting is kept.
  for (const char* k : {"export.clipsDir", "tracker.diskFolder", "receipt.licensedFolder", "midiImport.sf2", "patchplayer.files"})
    expect(settingAccess(k) == SettingAccess::ReadOnly, (std::string("settings: a folder or file stays with the user: ") + k).c_str());
  for (const auto& k : st.keys())
    for (const char* e : {"Dir", "Folder", "Folders", ".folder", "File", "Files", ".files", "Path", ".sf2"})
      if (k.size() > std::strlen(e) && k.compare(k.size() - std::strlen(e), std::string::npos, e) == 0 && st.defaultValue(k)->is(Json::Type::String))
        expect(settingAccess(k) != SettingAccess::ReadWrite, ("settings: a folder or file stays with the user: " + k).c_str());
  std::string why = Fixture::text(f.callJ("set_setting", "{\"key\": \"mcp.allowEdits\", \"value\": true}"));
  expect(contains(why, "user") && !st.getBool("mcp.allowEdits"), "settings: an assistant cannot allow itself more");
  Json ok = f.callJ("set_setting", "{\"key\": \"ui.smoothScroll\", \"value\": false}");
  expect(!Fixture::isError(ok) && !st.getBool("ui.smoothScroll") && saved == 1, "settings: set_setting changes and saves a setting");
  why = Fixture::text(f.callJ("set_setting", "{\"key\": \"ui.smoothScroll\", \"value\": 3}"));
  expect(contains(why, "bool"), "settings: a wrong value type says the type");
  why = Fixture::text(f.callJ("set_setting", "{\"key\": \"ui.nothing\", \"value\": 3}"));
  expect(contains(why, "get_settings"), "settings: an unknown key points at get_settings");
}

// Top-level keys of every element the project file writes, in several projects, against the
// fields help describes (inspect / patch reach every key anyway; the description must keep up).
void fieldCoverage() {
  Fixture f;
  Json objects = Fixture::data(f.callJ("help", "{\"topic\": \"objects\"}"));
  std::map<std::string, std::set<std::string>> documented;
  for (const auto& o : objects.find("objects")->array)
    for (const auto& [k, v] : o.find("fields")->object) documented[o.text("kind")].insert(k);
  std::vector<Song> songs;
  songs.push_back(makeTestSong());
  for (const char* dir : {"assets/demo", "assets/templates"}) {
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
      const std::string p = it->path().string();
      if (p.find(".gridline") == std::string::npos || it->is_directory()) continue;
      Song s;
      if (loadProject(p, s)) songs.push_back(std::move(s));
    }
  }
  {  // a song using the less common fields
    Document d(makeTestSong());
    d.editChannel(d.song().channels[0].id, "", [](Channel& c) {
      c.echo.count = 2, c.mono = true, c.porta = true, c.cutGroup = 1, c.cutBy = 2, c.keyLo = 10, c.hibernate = true, c.keepRunning = true;
      c.midiOutPort = 3, c.midiInPort = 4, c.polyphony = 2, c.swingTruncate = true, c.timeShift = 0.1f, c.fine = 5, c.icon = 2;
      c.layer = {c.id + 1000}, c.layerMode = 2;
    });
    d.editMixerTrack(d.song().mixer[1].id, "", [](MixerTrack& m) {
      m.depth = 0.3f, m.focus = 0.2f, m.disabled = true, m.dock = 1, m.group = "Drums", m.input = 0, m.armed = true, m.separator = true;
      m.locked = true, m.soloAlone = true, m.invertPolarity = true, m.swapLR = true, m.latencyOffset = 5, m.threaded = false, m.icon = 3;
    });
    d.editPlaylistTrack(0, "", [](PlaylistTrack& t) { t.locked = true, t.groupSize = 1, t.folded = true, t.icon = 1, t.height = 2, t.pad = PadMode::Gate; });
    roomops::addRoom(d, 0, nullptr, "Hall", 0);
    songs.push_back(d.song());
  }
  static const std::set<std::string> managed = {"id", "format", "version", "nextId", "clipLoops", "currentArrangement"};
  std::map<std::string, std::set<std::string>> undocumented;
  auto scan = [&](const std::string& kind, const Json* arr) {
    if (!arr || !arr->is(Json::Type::Array)) return;
    for (const auto& o : arr->array)
      for (const auto& [k, v] : o.object)
        if (!documented[kind].count(k) && !managed.count(k)) undocumented[kind].insert(k);
  };
  for (const Song& s : songs) {
    const Json j = songToJson(s, false);
    for (const auto& [k, v] : j.object) {
      static const std::set<std::string> collections = {"channels", "patterns", "playlist", "tracks", "mixer", "automations", "markers", "links", "modLinks", "stageRooms", "arrangements"};
      if (!documented["song"].count(k) && !managed.count(k) && !collections.count(k)) undocumented["song"].insert(k);
    }
    scan("channel", j.find("channels"));
    scan("pattern", j.find("patterns"));
    scan("mixer", j.find("mixer"));
    scan("track", j.find("tracks"));
    scan("clip", j.find("playlist"));
    scan("automation", j.find("automations"));
    scan("marker", j.find("markers"));
    scan("room", j.find("stageRooms"));
    scan("link", j.find("links"));
    scan("modlink", j.find("modLinks"));
  }
  std::string list;
  for (const auto& [kind, keys] : undocumented)
    for (const auto& k : keys) list += " " + kind + "." + k;
  if (!list.empty()) std::printf("# project fields help does not describe:%s\n", list.c_str());
  expect(list.empty() && songs.size() >= 2, "coverage: every project field is described for inspect / patch");
}

// K-483: fields written only when they differ from their default never show in the test songs above,
// so the project writer itself is read: every key a writer puts into an object (Project.cpp: the
// song, channel, pattern, mixer track, playlist track, clip, automation clip, marker, Stage room,
// controller and modulation link, LFO, scene and plugin state writers) must be described for help /
// inspect / patch. A new field in any of them fails here until it is described.
std::string readText(const std::string& path) {
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return {};
  std::string s;
  char buf[65536];
  for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
  std::fclose(f);
  return s;
}

void writerCoverage() {
  Fixture f;
  Json objects = Fixture::data(f.callJ("help", "{\"topic\": \"objects\"}"));
  std::map<std::string, std::set<std::string>> documented;
  for (const auto& o : objects.find("objects")->array)
    for (const auto& [k, v] : o.find("fields")->object) documented[o.text("kind")].insert(k);
  const std::string src = readText("src/core/Project.cpp");
  expect(src.size() > 100000, "writer scan: the project writer source is readable");
  // A function body from its signature to the first closing brace at the line start, or a stretch
  // between two anchors.
  auto body = [&](const std::string& sig) -> std::string {
    const size_t a = src.find(sig);
    if (a == std::string::npos) return {};
    const size_t b = src.find("\n}\n", a);
    return b == std::string::npos ? std::string() : src.substr(a, b - a);
  };
  auto stretch = [&](const std::string& from, const std::string& to) -> std::string {
    const size_t a = src.find(from);
    if (a == std::string::npos) return {};
    const size_t b = src.find(to, a);
    return b == std::string::npos ? std::string() : src.substr(a, b - a);
  };
  auto keysOf = [](const std::string& text, const std::string& var) {
    std::set<std::string> out;
    const std::string pat = var + ".object[\"";
    for (size_t at = text.find(pat); at != std::string::npos; at = text.find(pat, at + 1)) {
      if (at > 0 && (std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == '_')) continue;
      const size_t k0 = at + pat.size(), k1 = text.find('"', k0);
      if (k1 != std::string::npos) out.insert(text.substr(k0, k1 - k0));
    }
    return out;
  };
  struct Part {
    std::string text, var;
  };
  const std::string curve = body("void curveShapeToJson(");
  const std::vector<std::pair<std::string, std::vector<Part>>> table = {
      {"song", {{body("Json songToJson("), "j"}, {body("void songExtrasToJson("), "j"}, {body("void arrangementToJson("), "j"}}},
      {"channel", {{body("Json channelToJson("), "jc"}, {body("void channelExtrasToJson("), "jc"}}},
      {"pattern", {{stretch("for (const auto& p : s.patterns) {", "j.object[\"patterns\"]"), "jp"}, {body("void patternExtrasToJson("), "jp"}, {body("void stepPropsToJson("), "jp"}}},
      {"mixer", {{body("Json mixerTrackToJson("), "jm"}}},
      {"track", {{stretch("for (size_t ti = 0; ti < trackCount", "j.object[\"tracks\"]"), "jt"}, {body("void trackExtrasToJson("), "jt"}}},
      {"clip", {{body("Json clipToJson("), "jc"}, {body("void clipArrangementToJson("), "jc"}}},
      {"automation", {{body("void arrangementToJson("), "ja"}}},
      {"marker", {{body("void arrangementToJson("), "jm"}}},
      {"room", {{body("Json stageToJson("), "st"}}},
      {"link", {{stretch("for (const auto& l : s.links) {", "j.object[\"links\"]"), "jl"}, {curve, "o"}}},
      {"modlink", {{stretch("for (const auto& l : s.modLinks) {", "j.object[\"modLinks\"]"), "jl"}, {curve, "o"}}},
      {"lfo", {{body("Json lfoToJson("), "jl"}}},
      {"scene", {{body("Json scenesToJson("), "e"}}},
      {"plugin", {{body("Json pluginToJson("), "j"}}},
  };
  // Kept by Gridline itself (ids, the file's own bookkeeping) or a collection with paths of its own.
  static const std::set<std::string> managed = {"id", "format", "version", "nextId", "clipLoops", "currentArrangement", "flOrigin", "channels", "patterns",
                                                "playlist", "tracks", "mixer", "automations", "markers", "links", "modLinks", "stageRooms", "arrangements"};
  std::string missing;
  for (const auto& [kind, parts] : table) {
    std::set<std::string> keys;
    for (const Part& p : parts) {
      if (p.text.empty()) std::printf("# writer scan: a writer of %s was not found in Project.cpp (renamed? update this table)\n", kind.c_str());
      expect(!p.text.empty(), ("writer scan: the " + kind + " writer is found").c_str());
      for (const auto& k : keysOf(p.text, p.var)) keys.insert(k);
    }
    expect(keys.size() >= 3, ("writer scan: the " + kind + " writer writes fields").c_str());
    for (const auto& k : keys)
      if (!documented[kind].count(k) && !managed.count(k)) missing += " " + kind + "." + k;
  }
  if (!missing.empty()) std::printf("# fields the project file writes that help / inspect do not describe:%s\n", missing.c_str());
  expect(missing.empty(), "coverage: every field any project writer can write is described for inspect / patch");
}

void noteFieldRoundTrip() {
  // Every field of Note, by name. A new one stops this from compiling: give it a row below, or a reason to be left out.
  const Note plain;
  const auto& [start, length, pitch, velocity, pan, fine, release, modX, modY, color, slide, porta, muted, group, program, articulation, frac, endFrac, bend, pressure, timbre,
               vib, step, tracker, writtenAs, word] = plain;
  // Both ways or not at all. Left out: tracker (a module's own cells, meant for the Tracker Sampler, not for an assistant).
  (void)start, (void)length, (void)pitch, (void)velocity, (void)pan, (void)fine, (void)release, (void)modX, (void)modY, (void)color, (void)slide, (void)porta;
  (void)muted, (void)group, (void)program, (void)articulation, (void)frac, (void)endFrac, (void)bend, (void)pressure, (void)timbre, (void)vib, (void)step, (void)tracker, (void)writtenAs, (void)word;
  const std::vector<std::pair<const char*, std::function<void(Note&)>>> fields = {
      {"start", [](Note& n) { n.start = 24; }},
      {"length", [](Note& n) { n.length = 48; }},
      {"pitch", [](Note& n) { n.pitch = 71; }},
      {"velocity", [](Note& n) { n.velocity = 33; }},
      {"pan", [](Note& n) { n.pan = -20; }},
      {"fine", [](Note& n) { n.fine = 35; }},
      {"release", [](Note& n) { n.release = 12; }},
      {"modX", [](Note& n) { n.modX = 200; }},
      {"modY", [](Note& n) { n.modY = 3; }},
      {"color", [](Note& n) { n.color = 5; }},
      {"slide", [](Note& n) { n.slide = true; }},
      {"porta", [](Note& n) { n.porta = true; }},
      {"muted", [](Note& n) { n.muted = true; }},
      {"group", [](Note& n) { n.group = 7; }},
      {"program", [](Note& n) { n.program = 40; }},
      {"articulation", [](Note& n) { n.articulation = 3; }},
      {"frac", [](Note& n) { n.frac = 0.25f; }},
      {"endFrac", [](Note& n) { n.endFrac = -0.5f; }},
      {"bend", [](Note& n) { n.bend = {BendPoint(0, 0), BendPoint(48, 2, 1, 0.5f)}; }},
      {"pressure", [](Note& n) { n.pressure = {BendPoint(0, 0.25f), BendPoint(48, 1)}; }},
      {"timbre", [](Note& n) { n.timbre = {BendPoint(0, -0.5f), BendPoint(48, 0.25f)}; }},
      {"vib", [](Note& n) { n.vib.depth = 50; }},
      {"vib, every value", [](Note& n) {
         n.vib.depth = 80, n.vib.rate = 0.5f, n.vib.sync = true, n.vib.delay = 0.125f, n.vib.fadeIn = 0.5f, n.vib.fadeOut = 0.25f, n.vib.fadeInCurve = -0.5f;
         n.vib.fadeOutCurve = 0.75f, n.vib.shape = 4, n.vib.phase = 0.25f, n.vib.rateEnd = 2, n.vib.centre = 1;
       }},
      {"step", [](Note& n) { n.step = true; }},
      {"writtenAs", [](Note& n) { n.pitch = 61, n.writtenAs = spelling::code({1, -1}); }},
      {"word", [](Note& n) { n.word = {"ri", "R IH1", true}; }},
  };
  Fixture f;
  const ObjectId pat = f.doc.song().patterns[0].id, ch = f.doc.song().channels[5].id;
  auto there = [&](const std::vector<Note>& notes, const std::string& what) {
    f.doc.setNotes(pat, ch, notes, "test");
    const std::vector<Note> had = f.doc.song().pattern(pat)->notes.at(ch);
    const Json got = Fixture::data(f.callJ("get_pattern", "{\"pattern\": 1, \"channel\": 6}"));
    const Json* chans = got.find("channels");
    const Json* list = chans && !chans->array.empty() ? chans->array[0].find("notes") : nullptr;
    expect(list && !list->array.empty(), ("(" + what + ": get_pattern gives the notes)").c_str());
    if (!list) return;
    const Json r = f.call("set_notes", jobj({{"pattern", jnum(1)}, {"channel", jnum(6)}, {"notes", *list}}));
    if (Fixture::isError(r)) std::printf("# %s: %s\n", what.c_str(), Fixture::text(r).c_str());
    expect(!Fixture::isError(r) && f.doc.song().pattern(pat)->notes.at(ch) == had, ("note field " + what + ": what get_pattern gives, set_notes takes back").c_str());
  };
  std::vector<Note> each;
  for (const auto& [name, set] : fields) {
    Note n(0, 96, 60, 100);
    set(n);
    expect(!(n == Note(0, 96, 60, 100)), (std::string("(") + name + " is set)").c_str());
    there({n}, name);
    each.push_back(n);
  }
  there(each, "all, a note for each");
}

// K-483: every song field help describes either changes through patch (a song using all of them,
// copied field by field onto a plain one, reads back the same) or is refused as read only with a reason.
// patch used to drop the Pads crossfader and macros, the rack's song lanes and the kept sends silently.
void songFieldCoverage() {
  Song rich = makeTestSong();
  {
    Document d(rich);
    d.editSong("", [](Song& s) {
      s.perform.xfade = 0.25f, s.perform.xfadeCurve = 1, s.perform.macros[0].name = "Rise", s.perform.macros[0].value = 0.75f;
      s.cycleStart = s.ppq * 4, s.cycleEnd = s.ppq * 12, s.cycleOn = true;
      s.projectEnd = s.ppq * 64;
      SongLfo l;
      l.id = s.allocateId(), l.name = "Wobble", l.shape = LfoShape::Square, l.rateNote = 3, l.depth = 0.5f;
      s.lfos.push_back(l);
      s.smooth.controls.push_back(SmartControlMap{s.mixer[1].id, 0, s.channels[0].id, 0});
      s.tempo = 133, s.timeSigNum = 3, s.timeSigDen = 8, s.swing = 0.4f, s.swingNotes = false, s.masterPitch = 2;
      s.slidesAnyColour = true, s.slidesVelocity = false;
      s.info.title = "Rich";
      s.channelGroups = {"Drums", "Keys"};
      s.patternGroups.push_back(PatternGroup{"Verse", {s.patterns[0].id}});
      s.strictXm = true, s.xmChannels = 12;
      s.live.areaEnd = s.ppq * 32, s.live.sceneLen = s.ppq * 8;
      SceneInfo sc;
      sc.name = "Intro", sc.color = 0x406080, sc.tempo = 110;
      s.live.scenes.push_back(sc);
      s.keptSends.push_back(KeptSend{s.mixer[1].id, s.mixer[2].id, 0.5f, true, 0});
      s.rackAutoLanes.push_back(SongAutoLane{s.masterId(), 0, "Master", 0x7A8696});
      s.groove.preset = "Shuffle";
      {  // K-321: the receipt's own keys (typed fields, per-use entries, Heard floor, a kept version, the trail tables)
        receipt::Saved sv;
        receipt::SongFields& sf = sv.songs["Test Artist-Made Up Song"];
        sf.category = "B", sf.share = "12.5", sf.fee = "150", sf.basis = "heard", sf.holders = "Rights";
        receipt::FileFields& ff = sv.files["/samples/a.wav"];
        ff.ticked = 1, ff.seconds = "4.5", ff.uses["7:0"] = "0:01.0-0:03.0";
        sv.merges["Other-Song"] = "Test Artist-Made Up Song";
        sv.heardFloor = "-50";
        sv.names["ab12"] = "a.wav";
        receipt::Report kept;
        kept.project = "Rich", kept.mode = "song";
        receipt::keepSnapshot(sv, receipt::snapshotOf(kept, "2026-12-01T10:00:00"));
        s.trackReceipt = receipt::savedToJson(sv);
      }
      s.flExportGridline = "render";
      s.panLaw = PanLaw::Stage;
      s.autoCrossfades = false;
      s.surround.layout = SurroundLayout::S51, s.surround.lfeLowpass = 100.0f;  // K-480
      s.surround.foldFiles = {"/music/room51.wav"};
      s.ownWords.push_back({"river", "riv-er", ""});  // K-603
    });
    d.editHarmony("", [](Harmony& h, Song& ids) {
      harmony::setKey(h, ids, 0, 9, 2);
      harmony::typeChords(h, ids, 0, 4 * kDefaultPpq, "Am F C G");
    });
    d.editSong("video", [](Song& x) {  // K-94: the song's video and timecode
      VideoSource v;
      v.path = "/videos/train.mov", v.name = "train.mov", v.size = 9, v.fingerprint = "ab", v.width = 1920, v.height = 1080, v.rate = {30000, 1001, true}, v.frames = 900, v.tcStart = 60;
      x.video.sources = {v, v};
      x.video.active = 1, x.video.startFrame = -4, x.video.locked = true, x.video.muted = true;
      x.timecode.set = true, x.timecode.rate = {30000, 1001, true}, x.timecode.startFrame = 107892;
    });
    rich = d.song();
  }
  const Json rj = songToJson(rich, false);
  Fixture probe;
  Json objects = Fixture::data(probe.callJ("help", "{\"topic\": \"song\"}"));
  std::set<std::string> documented;
  for (const auto& o : objects.find("objects")->array)
    for (const auto& [k, v] : o.find("fields")->object) documented.insert(k);
  expect(contains(dump(objects), "foldFiles"), "song fields: surround says how a 5.1 / 7.1 file is played folded (foldFiles)");
  static const std::set<std::string> readOnly = {"ara", "historyCheckpoints", "uses", "pluginWindows", "workspaces", "portLinks", "recordSetups", "takeComps", "collabChat", "flOriginElsewhere",
                                                 "video", "videoRow", "timecode"};  // (K-94: read only until video_track is there)
  static const std::set<std::string> elsewhere = {"stage", "ppq"};  // room/1; ppq rescales the song (its own test)
  size_t tried = 0;
  for (const auto& k : documented) {
    if (elsewhere.count(k)) continue;
    Fixture f;
    if (readOnly.count(k)) {
      const std::string why = f.refused("patch", "{\"path\": \"song\", \"set\": {\"" + k + "\": []}}", "song field " + k + ": read only");
      expect(contains(why, "read only"), ("song field " + k + ": the refusal says it is read only").c_str());
      continue;
    }
    const Json* v = rj.find(k);
    if (!v) {
      std::printf("# song field %s: the rich song does not write it (give it a value in songFieldCoverage)\n", k.c_str());
      expect(false, ("song field " + k + ": exercised").c_str());
      continue;
    }
    ++tried;
    Json args = jobj({{"path", jstr("song")}, {"set", jobj({{k, *v}})}});
    const size_t before = f.doc.history().position();
    Json r = f.call("patch", args);
    const bool ok = !Fixture::isError(r) && !contains(dump(Fixture::data(r)), "ignored");
    if (!ok) std::printf("# patch song %s: %s\n", k.c_str(), Fixture::isError(r) ? Fixture::text(r).c_str() : dump(Fixture::data(r)).c_str());
    expect(ok && f.doc.history().position() == before + 1, ("song field " + k + ": patch changes it in one step").c_str());
    const Json back = songToJson(f.doc.song(), false);
    const bool same = back.find(k) && dump(*back.find(k)) == dump(*v);
    if (!same) std::printf("# song field %s: wrote %s, reads %s\n", k.c_str(), dump(*v).c_str(), back.find(k) ? dump(*back.find(k)).c_str() : "(absent)");
    expect(same, ("song field " + k + ": reads back as written").c_str());
  }
  expect(tried >= 20, "song fields: the rich song exercises them");
  {  // K-566: inspect shows the marker, and a patch leaves it as it is
    Fixture f;
    f.doc.editSong("", [](Song& s) { s.flOrigin.elsewhere = true; });
    expect(contains(dump(Fixture::data(f.callJ("inspect", "{\"path\": \"song\"}"))), "\"flOriginElsewhere\":true"), "song field flOriginElsewhere: inspect shows it");
    f.callJ("patch", "{\"path\": \"song\", \"set\": {\"tempo\": 91}}");
    expect(f.doc.song().tempo == 91.0 && f.doc.song().flOrigin.elsewhere, "song field flOriginElsewhere: a patch of another field keeps it");
  }
}

// K-483: while Scribe is held (core/HeldFeatures.h, public since 0.8.0): no tool, no catalogue entry, nothing
// found. With Scribe offered, test_scribe_release checks the tools and the catalogue instead.
void scribeHidden() {
  if (held::scribe()) {
    std::printf("# Scribe is offered in this build (released, or GRIDLINE_DEV_SCRIBE): hiding not checked\n");
    return;
  }
  Fixture f;
  expect(!findTool("scribe_notes") && !contains(dump(f.rpc("tools/list")), "scribe_notes"), "held: no Scribe tool while Scribe is held");
  expect(!contains(dump(Fixture::data(f.callJ("list_plugin_catalog", "{}"))), "gl.scribe"), "held: Scribe is not in the plugin catalogue");
  expect(!contains(dump(Fixture::data(f.callJ("find", "{\"query\": \"scribe\"}"))), "gl.scribe"), "held: find does not offer Scribe");
  expect(Fixture::isError(f.callJ("help", "{\"topic\": \"scribe_notes\"}")), "held: no help topic for the Scribe tool");
}

// K-483 (decision 2026-11-15): run_command refuses what closes, replaces or reopens the project in every
// layout's menus (ids from each layout's palette, 0.7.9), and still runs the harmless neighbours.
void refusalCoverage() {
  static const char* refused[] = {
      "cmd:file.new", "cmd:file.open", "cmd:file.quit", "menu:File/New from template/Empty project", "menu:File/New from template/Demo song",
      "menu:File/New from loop starter...", "menu:File/Open...", "menu:File/Open recent/Song.gridline", "menu:File/Welcome screen",
      "menu:File/Revert to last backup", "menu:File/Revert to last version", "menu:File/New collaborative project...", "menu:File/Open collaborative project...",
      "menu:File/Join collaborative project...", "menu:Help/Load demo song", "menu:File/Import/DAWproject file...",
      "menu:File/Other imports and exports/DAWproject file...", "menu:File/Close project", "menu:Gridline/Welcome screen", "menu:Gridline/Quit Gridline",
      "menu:File/Quit",
      // K-483 for 0.8.0: a restart closes the running Gridline (and its assistant's connection) as well
      "menu:Help/Restart in safe mode...", "menu:Help/Restart normally"};
  for (const char* id : refused) expect(refusedCommand(id), (std::string("refused in every layout: ") + id).c_str());
  static const char* allowed[] = {"cmd:file.save", "cmd:file.saveNewVersion", "menu:File/Save as template...", "menu:File/Export/DAWproject (.dawproject)...",
                                  "menu:View/Workspaces/New workspace", "menu:Options/Arrangements/New arrangement", "menu:Track/New track",
                                  "menu:View/Open plugin window", "menu:Tools/Loop starter...", "menu:Patterns/Render and replace...",
                                  "menu:Options/Recording options/Capture what I just played", "cmd:pattern.new", "menu:Gridline/Options/Arrangements/New arrangement"};
  for (const char* id : allowed) expect(!refusedCommand(id), (std::string("not refused: ") + id).c_str());
}

// K-483: the chord lane, notes, layouts, LFO and scene paths, a Sampler from a file.
void writeWav(const std::filesystem::path& p) {
  FILE* f = std::fopen(p.string().c_str(), "wb");
  if (!f) return;
  const uint32_t rate = 44100, frames = 4410, bytes = frames * 2;
  auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
  auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
  std::fwrite("RIFF", 1, 4, f), u32(36 + bytes), std::fwrite("WAVEfmt ", 1, 8, f), u32(16), u16(1), u16(1), u32(rate), u32(rate * 2), u16(2), u16(16);
  std::fwrite("data", 1, 4, f), u32(bytes);
  for (uint32_t i = 0; i < frames; ++i) u16(static_cast<uint16_t>(static_cast<int16_t>(8000.0 * std::sin(i * 0.06))));
  std::fclose(f);
}

// K-483: a plugin's own data names files. What patch puts there stays inside the folders assistants may read (as add_channel's
// sample does), whichever plugin, field and spelling; what the project already plays stays free to use.
void pluginFileTests() {
  namespace fs = std::filesystem;
  Fixture f;
  const Song& s = f.doc.song();
  const fs::path dir = fs::weakly_canonical(fs::temp_directory_path()) / "gl_k483_files", proj = dir / "proj", out = dir / "private", lib = dir / "library";
  std::error_code ec;
  fs::remove_all(dir, ec);
  for (const fs::path& d : {proj / "Samples", out / "folder", lib}) fs::create_directories(d);
  writeWav(proj / "Samples" / "a.wav"), writeWav(lib / "b.wav"), writeWav(out / "memo.wav"), writeWav(out / "mine.wav");
  { FILE* t = std::fopen((out / "letter.txt").string().c_str(), "wb"); if (t) std::fputs("private", t), std::fclose(t); }
  fs::create_symlink(out / "memo.wav", proj / "Samples" / "link.wav", ec);
  f.env.projectPath = (proj / "song.gridline").string();
  f.env.app.libraryRoots = [&] { return std::vector<std::string>{lib.string()}; };
  auto esc = [](const std::string& t) { return dump(jstr(t)); };
  auto plugin = [&](const std::string& type, const std::string& data) {
    return "{\"path\": \"channel/1\", \"set\": {\"plugin\": {\"type\": \"" + type + "\", \"data\": " + esc(data) + "}}}";
  };
  const std::string memo = (out / "memo.wav").generic_string(), letter = (out / "letter.txt").generic_string();

  // Normal use: the project's folder (relative too), the library, no file at all, a state copied inside the project.
  f.edit("patch", plugin("gl.sampler", (proj / "Samples" / "a.wav").generic_string()), "plugin files: a sound of the project's folder");
  f.edit("patch", plugin("gl.sampler", (lib / "b.wav").generic_string()), "plugin files: a sound of the library");
  f.edit("patch", plugin("gl.sampler", "Samples/a.wav"), "plugin files: named from the project's folder");
  expect(s.channels[0].plugin.data == (proj / "Samples" / "a.wav").generic_string(), "plugin files: ... and kept with its full path");
  f.edit("patch", plugin("gl.sampler", ""), "plugin files: none");
  f.doc.editChannel(s.channels[1].id, "the user's sound", [&](Channel& c) { c.plugin.type = "gl.sampler", c.plugin.data = (out / "mine.wav").generic_string(); });
  f.edit("patch", plugin("gl.sampler", (out / "mine.wav").generic_string()), "plugin files: a sound the project already plays, from anywhere");
  f.edit("patch", "{\"path\": \"channel/2\", \"set\": {\"name\": \"Mine\"}}", "plugin files: a channel with the user's own file is still patched");
  f.edit("patch", "{\"path\": \"channel/1\", \"set\": {\"notes\": " + esc("see " + letter) + "}}", "plugin files: a text that names a file is a text");

  // Out of bounds, in every place and spelling.
  const std::string why = f.refused("patch", plugin("gl.sampler", memo), "plugin files: a sound outside the allowed folders");
  expect(contains(why, "outside the folders"), "plugin files: ... the reason says so");
  f.refused("patch", plugin("gl.sampler", letter), "plugin files: any other file");
  f.refused("patch", plugin("gl.sampler", "../private/memo.wav"), "plugin files: no way out with ..");
  if (fs::is_symlink(fs::symlink_status(proj / "Samples" / "link.wav", ec)))
    f.refused("patch", plugin("gl.sampler", "Samples/link.wav"), "plugin files: nor through a link");
  f.refused("patch", plugin("gl.sampler", (out / "none.wav").generic_string()), "plugin files: a missing file there says nothing about the disk");
  f.refused("patch", "{\"path\": \"channel/1/plugin/data\", \"value\": " + esc(memo) + "}", "plugin files: one field by its path");
  f.refused("batch", "{\"calls\": [{\"tool\": \"patch\", \"arguments\": " + plugin("gl.sampler", memo) + "}]}", "plugin files: inside a batch");
  f.refused("patch", plugin("gl.pads", "\n\n" + memo), "plugin files: a pad's sound");
  f.refused("patch", plugin("gl.multisampler", "sf2:" + memo + "#3"), "plugin files: a sound bank");
  f.refused("patch", plugin("gl.plasma", "{\"v\": 1, \"osc\": [{\"sample\": " + esc(memo) + "}]}"), "plugin files: inside a patch");
  f.refused("patch", plugin("gl.plasma", " {\"v\": 1, \"osc\": [{\"sample\": " + esc(memo) + "}]}"), "plugin files: ... with a space before it");
  f.refused("patch", plugin("gl.kick", "x " + letter), "plugin files: where no file is expected");
  f.refused("patch", plugin("gl.kick", (out / "folder").generic_string()), "plugin files: a folder");
  f.refused("patch", "{\"path\": \"channel/1\", \"set\": {\"noteFx\": [{\"type\": \"gl.sampler\", \"data\": " + esc(memo) + "}]}}", "plugin files: a note effect");
  f.refused("patch", "{\"path\": \"mixer/1\", \"set\": {\"slots\": [{\"plugin\": {\"type\": \"gl.amprack\", \"data\": " + esc("cabdir=" + (out / "folder").generic_string()) + "}}]}}",
            "plugin files: a cabinet folder of an effect");
  f.refused("patch", "{\"path\": \"mixer/1\", \"set\": {\"slots\": [{\"plugin\": {\"type\": \"gl.reverb\", \"model\": {\"file\": " + esc(letter) + "}}}]}}",
            "plugin files: a plugin's document");
  fs::remove_all(dir, ec);
}

// K-483: at the Propose level no tool writes a file: renders and exports (jobs) and what Scribe writes included.
void proposeWritesNothing() {
  namespace fs = std::filesystem;
  Fixture f;
  std::error_code ec;
  const fs::path dir = fs::weakly_canonical(fs::temp_directory_path()) / "gl_k483_propose";
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  const auto put = [&](const char* name) { std::ofstream(dir / name, std::ios::binary) << "mine"; };
  const auto still = [&](const char* name) {
    std::string s;
    std::ifstream(dir / name, std::ios::binary) >> s;
    return s == "mine";
  };
  const char* own[] = {"a.wav", "a.mid", "a.flp", "b.gridline", "s.wav"};  // files of these names are there already
  for (const char* n : own) put(n);
  f.env.projectPath = (dir / "song.gridline").string();
  f.env.propose = true;
  const std::pair<const char*, const char*> calls[] = {{"render_audio", "{\"path\": \"a.wav\", \"maxSeconds\": 4}"},
                                                       {"export_project", "{\"format\": \"midi\", \"path\": \"a.mid\"}"},
                                                       {"export_project", "{\"format\": \"flp\", \"path\": \"a.flp\"}"},
                                                       {"save_project", "{\"path\": \"b.gridline\"}"},
                                                       {"render_in_place", "{\"tracks\": [1]}"},
                                                       {"scribe_export_audio", "{\"channel\": 1, \"path\": \"s.wav\"}"},
                                                       {"scribe_render", "{\"channel\": 1}"}};
  for (const auto& [tool, args] : calls) {
    const std::string why = f.refused(tool, args, std::string("propose: ") + tool + " is refused");
    expect(contains(why, "Files are not written while changes are proposed"), (std::string("propose: ") + tool + " says why (" + why + ")").c_str());
  }
  for (const char* n : own) expect(still(n), (std::string("propose: ") + n + " is as it was").c_str());
  expect(std::distance(fs::directory_iterator(dir, ec), fs::directory_iterator()) == 5, "propose: nothing new is in the project's folder");
  expect(!Fixture::isError(f.callJ("analyze_loudness", "{}")), "propose: loudness is still measured");
  f.env.propose = false;
  expect(!Fixture::isError(f.callJ("export_project", "{\"format\": \"midi\", \"path\": \"a.mid\"}")) && !still("a.mid"), "allowed: the export is written");
  fs::remove_all(dir, ec);
}

// K-483: a file on another computer (a network share by its name) is refused before anything looks at it: on Windows a look alone
// signs in there. A project that lies on a share itself keeps its own server.
void otherComputers() {
  namespace fs = std::filesystem;
  const std::vector<std::string> here = {"/home/u/song"}, nas = {"\\\\NAS\\music\\song"};
  for (const char* p : {"\\\\evil\\x\\a.wav", "//evil/x/a.wav", "\\\\evil", "/\\evil/x", "\\\\?\\UNC\\evil\\x\\a.wav"}) {
    expect(detail::onOtherComputer(p, here), (std::string("another computer: ") + p).c_str());
    expect(detail::onOtherComputer(p, nas), (std::string("another computer than the project's: ") + p).c_str());
  }
  for (const char* p : {"/home/u/song/a.wav", "C:\\a.wav", "Samples/a.wav", "\\a.wav", ""}) expect(!detail::onOtherComputer(p, here), (std::string("not another computer: ") + p).c_str());
  expect(!detail::onOtherComputer("\\\\nas\\music\\song\\a.wav", nas) && !detail::onOtherComputer("//Nas/music/b.wav", nas), "the project's own server");
  Fixture f;
  std::error_code ec;
  const fs::path dir = fs::weakly_canonical(fs::temp_directory_path()) / "gl_k483_unc";
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  f.env.projectPath = (dir / "song.gridline").string();
  const std::string share = "\\\\\\\\evil\\\\x\\\\a.wav", slashes = "//evil/x/a.wav";  // (as JSON)
  for (const std::string& p : {share, slashes}) {
    const std::string sample = f.refused("add_channel", "{\"sample\": \"" + p + "\"}", "another computer: add_channel's sample " + p);
    expect(contains(sample, "outside the folders"), ("another computer: add_channel never looked (" + sample + ")").c_str());
    f.refused("patch", "{\"path\": \"channel/1\", \"set\": {\"plugin\": {\"type\": \"gl.sampler\", \"data\": \"" + p + "\"}}}", "another computer: a sampler's sound " + p);
    f.refused("patch", "{\"path\": \"channel/1\", \"set\": {\"plugin\": {\"type\": \"gl.kick\", \"data\": \"x " + p + "\"}}}", "another computer: any plugin's data " + p);
  }
  f.refused("render_audio", "{\"path\": \"" + slashes + "\", \"maxSeconds\": 4}", "another computer: a render");
  const std::string written = f.refused("render_audio", "{\"path\": \"" + share + "\", \"maxSeconds\": 4}", "another computer: a render by its share");
  expect(fs::is_empty(dir, ec), ("another computer: nothing is written (" + written + ")").c_str());
  f.edit("patch", "{\"path\": \"channel/1\", \"set\": {\"plugin\": {\"type\": \"gl.kick\", \"data\": \"see http://example.org/a.html\"}}}", "a web address is a text");
  fs::remove_all(dir, ec);
}

// K-483: docs/mcp.md names every tool.
void docsCoverage() {
  std::ifstream in("docs/mcp.md", std::ios::binary);
  std::ostringstream o;
  o << in.rdbuf();
  const std::string doc = o.str();
  expect(doc.size() > 10000, "docs/mcp.md is readable");
  for (const Tool& t : tools()) expect(contains(doc, ("`" + t.name + "`").c_str()), ("docs/mcp.md names the tool " + t.name).c_str());
  for (const Tool& t : tools())  // a text that points at a tool points at one that is there
    for (const char* gone : {"get_object", "set_object"}) expect(!contains(t.description, gone), (t.name + "'s text names no tool that is not there").c_str());
}

void songToolTests() {
  Fixture f;
  const Song& s = f.doc.song();
  // chord lane
  f.edit("chord_lane", "{\"action\": \"set_key\", \"key\": \"A minor\"}", "chord_lane: set the key");
  expect(s.harmony.keys.size() == 1 && s.harmony.keys[0].root == 9 && s.harmony.keys[0].scale == 2, "chord_lane: A minor");
  f.edit("chord_lane", "{\"action\": \"type\", \"text\": \"Am F C G\", \"start\": 0, \"each\": 4}", "chord_lane: type chords");
  expect(s.harmony.chords.size() == 4 && s.harmony.chords[1].start == 4 * s.ppq, "chord_lane: four chords a bar apart");
  Json r = Fixture::data(f.callJ("chord_lane", "{}"));
  expect(contains(dump(r), "\"symbol\":\"F\"") && contains(dump(r), "\"numeral\""), "chord_lane: list shows symbols and numerals");
  f.edit("chord_lane", "{\"action\": \"edit\", \"chord\": 2, \"symbol\": \"Dm7\", \"length\": 2}", "chord_lane: edit a chord");
  expect(s.harmony.chords[1].symbol() == "Dm7" && s.harmony.chords[1].length == 2 * s.ppq, "chord_lane: the chord changed");
  f.edit("chord_lane", "{\"action\": \"remove\", \"chords\": [4]}", "chord_lane: remove a chord");
  expect(s.harmony.chords.size() == 3, "chord_lane: three chords left");
  f.edit("chord_lane", "{\"action\": \"to_pattern\", \"pattern\": 1, \"channel\": 6, \"octave\": 4, \"to\": 12}", "chord_lane: write chords into a pattern");
  const ObjectId c6 = s.channels[5].id;
  const auto& written = s.patterns[0].notes.at(c6);
  expect(written.size() >= 9, "chord_lane: the pattern holds the chord notes");
  f.edit("chord_lane", "{\"action\": \"from_pattern\", \"pattern\": 1, \"channel\": 6, \"start\": 64}", "chord_lane: read chords from a pattern");
  bool readBack = false;
  for (const auto& c : s.harmony.chords) readBack = readBack || (c.start == 64 * s.ppq && c.symbol() == "Am");
  expect(readBack, "chord_lane: the written Am reads back as Am");
  f.edit("chord_lane", "{\"action\": \"generate\", \"count\": 4, \"start\": 128, \"seed\": 7}", "chord_lane: generate");
  f.refused("chord_lane", "{\"action\": \"add\", \"symbol\": \"Q#\", \"start\": 0}", "chord_lane: a bad symbol");
  f.refused("chord_lane", "{\"action\": \"set_key\", \"key\": \"H lydian sharp\"}", "chord_lane: a bad key");
  f.refused("chord_lane", "{\"action\": \"edit\", \"chord\": 99, \"symbol\": \"C\"}", "chord_lane: no such chord");
  r = Fixture::data(f.callJ("find", "{\"query\": \"Dm7\"}"));
  expect(contains(dump(r), "chord/2"), "find: a chord of the lane");
  r = Fixture::data(f.callJ("get_song", "{}"));
  expect(contains(dump(r), "\"chordLane\"") && contains(dump(r), "A minor"), "get_song: the chord lane and key");
  f.edit("chord_lane", "{\"action\": \"clear\", \"keys\": true}", "chord_lane: clear");
  expect(s.harmony.chords.empty() && s.harmony.keys.empty(), "chord_lane: cleared");
  f.doc.undo();
  expect(!s.harmony.chords.empty() && s.harmony.keys.size() == 1, "chord_lane: undo brings the lane back");

  // notes
  f.edit("notes", "{\"action\": \"write\", \"text\": \"# Plan\\n[ ] bass\\n[x] drums\"}", "notes: write the project notes");
  expect(s.info.comments == "# Plan\n[ ] bass\n[x] drums", "notes: project notes written");
  f.edit("notes", "{\"action\": \"append\", \"target\": \"channel/2\", \"text\": \"[ ] tighten\"}", "notes: append to track notes");
  expect(s.channels[1].notes == "[ ] tighten", "notes: track notes written");
  r = Fixture::data(f.callJ("notes", "{\"action\": \"todos\"}"));
  expect(static_cast<int>(r.num("open")) == 2 && r.find("todos")->array.size() == 3, "notes: todos of every note");
  f.edit("notes", "{\"action\": \"check\", \"line\": 2}", "notes: tick a to-do");
  expect(contains(s.info.comments, "[x] bass"), "notes: the to-do is ticked");
  f.refused("notes", "{\"action\": \"check\", \"line\": 1}", "notes: a heading is not a to-do");
  r = Fixture::data(f.callJ("notes", "{\"action\": \"reference\", \"path\": \"channel/2\"}"));
  expect(contains(r.text("markup"), "](gl:ch/" + std::to_string(s.channels[1].id) + ")"), "notes: a channel reference");
  const size_t pos = f.doc.history().position();
  r = Fixture::data(f.callJ("notes", "{\"action\": \"reference\", \"path\": \"track/1\"}"));
  expect(contains(r.text("markup"), "gl:track/") && s.tracks[0].id != kNoId && f.doc.history().position() <= pos + 1, "notes: a track reference gives it an id");
  f.edit("notes", "{\"action\": \"append\", \"text\": \"" + r.text("markup") + "\"}", "notes: put a reference in");
  r = Fixture::data(f.callJ("notes", "{\"action\": \"read\"}"));
  expect(r.find("references") && r.find("references")->array.size() == 1, "notes: read lists the reference");
  f.edit("add_plugin", "{\"mixer\": 1, \"plugin\": \"gl.notes\"}", "notes: a Notes plugin");
  f.edit("notes", "{\"action\": \"write\", \"target\": \"mixer/1/slot/1\", \"page\": 2, \"text\": \"verse idea\"}", "notes: write a Notes page");
  r = Fixture::data(f.callJ("notes", "{\"action\": \"read\", \"target\": \"mixer/1/slot/1\", \"page\": 2}"));
  expect(r.text("text") == "verse idea" && static_cast<int>(r.num("pages")) == 2, "notes: the page reads back");
  f.refused("notes", "{\"action\": \"write\", \"target\": \"mixer/2/slot/1\", \"text\": \"x\"}", "notes: no Notes plugin there");

  // LFO board, clip grid scenes, Pads crossfader
  f.edit("patch", "{\"path\": \"song\", \"set\": {\"lfos\": [{\"name\": \"Wobble\", \"shape\": 3}]}}", "patch: add an LFO");
  expect(s.lfos.size() == 1 && s.lfos[0].id != kNoId && s.lfos[0].name == "Wobble", "patch: the LFO has an id");
  f.edit("patch", "{\"path\": \"lfo/1\", \"set\": {\"depth\": 0.25}}", "patch: an LFO field");
  expect(std::fabs(s.lfos[0].depth - 0.25f) < 1e-6f, "patch: the LFO depth");
  f.edit("patch", "{\"path\": \"song\", \"set\": {\"perform\": {\"xfade\": 0.2}}}", "patch: the Pads crossfader");
  expect(std::fabs(s.perform.xfade - 0.2f) < 1e-6f, "patch: the crossfader moved");
  f.edit("patch", "{\"path\": \"song\", \"set\": {\"live\": {\"areaEnd\": " + std::to_string(8 * 4 * s.ppq) + ", \"sceneLen\": " + std::to_string(4 * 4 * s.ppq) + "}}}",
         "patch: a live area of two scenes");
  expect(s.live.areaEnd == 32 * s.ppq, "patch: the live area is as given");
  f.edit("patch", "{\"path\": \"scene/2\", \"set\": {\"name\": \"Drop\", \"tempo\": 128}}", "patch: a scene");
  expect(s.live.scenes.size() >= 2 && s.live.scenes[1].name == "Drop", "patch: the scene is named");
  r = Fixture::data(f.callJ("find", "{\"query\": \"Drop\"}"));
  expect(contains(dump(r), "scene/2"), "find: a scene");
  r = Fixture::data(f.callJ("find", "{\"query\": \"Wobble\"}"));
  expect(contains(dump(r), "lfo/1"), "find: an LFO");
  f.refused("patch", "{\"path\": \"scene/9\", \"set\": {\"name\": \"x\"}}", "patch: no such scene");
  f.refused("patch", "{\"path\": \"song\", \"set\": {\"collabChat\": []}}", "patch: chat is read only");

  // a Sampler from an audio file, inside the allowed folders only
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "gl_k483_mcp", proj = dir / "proj", out = dir / "elsewhere";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(proj / "Samples"), fs::create_directories(out);
  writeWav(proj / "Samples" / "Big Kick.wav"), writeWav(out / "far.wav");
  { FILE* t = std::fopen((proj / "notes.txt").string().c_str(), "wb"); if (t) std::fputs("x", t), std::fclose(t); }
  f.env.projectPath = (proj / "song.gridline").string();
  const size_t nch = s.channels.size();
  f.edit("add_channel", "{\"sample\": \"Samples/Big Kick.wav\"}", "add_channel: a Sampler from a file");
  expect(s.channels.size() == nch + 1 && s.channels.back().plugin.type == "gl.sampler" && s.channels.back().name == "Big Kick" &&
             fs::path(s.channels.back().plugin.data).filename() == "Big Kick.wav",
         "add_channel: the Sampler plays the file and is named after it");
  f.refused("add_channel", "{\"sample\": \"" + (out / "far.wav").generic_string() + "\"}", "add_channel: a file outside the allowed folders");
  f.refused("add_channel", "{\"sample\": \"../elsewhere/far.wav\"}", "add_channel: no way out with ..");
  f.refused("add_channel", "{\"sample\": \"notes.txt\"}", "add_channel: not audio");
  f.refused("add_channel", "{\"sample\": \"Samples/Big Kick.wav\", \"plugin\": \"gl.kick\"}", "add_channel: Kick plays no sample");
  fs::remove_all(dir, ec);

  // layouts: headless lists them; the app switches
  r = Fixture::data(f.callJ("layout", "{}"));
  // K-534: Clips and Smooth left 0.8.0: two layouts, no Beta marks.
  expect(r.find("layouts") && r.find("layouts")->array.size() == 2 && !contains(dump(r), "\"beta\""), "layout: Studio and Tracker, no Beta marks");
  f.refused("layout", "{\"switch\": \"tracker\"}", "layout: headless cannot switch");
  std::string active = "studio";
  f.env.app.layout = [&] { return active; };
  f.env.app.setLayout = [&](const std::string& id, std::string&) { active = id; return true; };
  r = Fixture::data(f.callJ("layout", "{\"switch\": \"Tracker\"}"));
  expect(active == "tracker" && r.text("active") == "tracker", "layout: switch by display name");
  active = "studio";
  for (const char* gone : {"clips", "Smooth", "live", "logic"}) {  // K-534 R7: an error that names what is there, data kept
    const Json e = f.callJ("layout", std::string("{\"switch\": \"") + gone + "\"}");
    expect(Fixture::isError(e) && contains(dump(e), "Available layouts: Studio, Tracker") && contains(dump(e), "kept") && active == "studio",
           (std::string("layout: ") + gone + " is refused, naming Studio and Tracker").c_str());
  }
  f.refused("layout", "{\"switch\": \"cubist\"}", "layout: no such layout");
  f.env.allowEdits = false;
  f.refused("layout", "{\"switch\": \"studio\"}", "layout: no switching while changes are off");
  f.env.allowEdits = true;
  f.env.app.layout = nullptr, f.env.app.setLayout = nullptr;
  expect(Fixture::isError(f.callJ("browse", "{\"query\": \"kick\"}")), "browse: headless says it needs the app");
  // K-472 V2: versions are kept by the app; headless says so, and restoring is marked destructive.
  expect(Fixture::isError(f.callJ("list_versions", "{}")), "list_versions: headless says it needs the app");
  expect(Fixture::isError(f.callJ("keep_version", "{}")), "keep_version: headless says it needs the app");
  expect(Fixture::isError(f.callJ("restore_version", "{\"id\": \"x\"}")), "restore_version: headless says it needs the app");
}

void toolCoverage() {
  Fixture f;
  Json list = f.rpc("tools/list");
  size_t bad = 0, n = 0;
  std::set<std::string> names;
  for (const auto& t : list.find("result")->find("tools")->array) {
    ++n;
    names.insert(t.text("name"));
    const Json* s = t.find("inputSchema");
    if (t.text("description").size() < 30 || !s || s->text("type") != "object") {
      ++bad;
      std::printf("# tool not described: %s\n", t.text("name").c_str());
    }
    Json h = f.call("help", jobj({{"topic", jstr(t.text("name"))}}));
    if (Fixture::isError(h)) ++bad;
  }
  expect(bad == 0 && n >= 50, "coverage: every tool has a description, a schema and a help topic");
  for (const char* old : {"get_song", "list_channels", "set_notes", "set_parameter", "edit_mixer_track", "add_clip", "run_script", "undo", "render_audio", "save_project"})
    expect(names.count(old) > 0, (std::string("compatibility: ") + old + " still exists").c_str());
  const std::string err = Fixture::text(f.callJ("edit_channel", "{\"channel\": 1, \"volumee\": 1}"));
  expect(contains(err, "it takes:") && contains(err, "volume"), "errors: an unknown argument lists the arguments the tool takes");
}

// ================================================================ families ====
void inspectPatchTests() {
  Fixture f;
  Json r = Fixture::data(f.callJ("inspect", "{\"path\": \"channel/2\", \"fields\": true}"));
  expect(r.find("value") && r.find("value")->text("name") == "Clap" && r.find("fields") && r.find("fields")->find("echo"), "inspect: a channel with its fields");
  r = Fixture::data(f.callJ("inspect", "{\"path\": \"song\"}"));
  expect(r.find("value")->find("counts") && !r.find("value")->find("channels"), "inspect: the song shows counts, not its collections");
  expect(contains(f.refused("inspect", "{\"path\": \"channels\"}", "inspect: a list is refused"), "channel/1"), "inspect: a list points at an element path");
  expect(contains(f.refused("inspect", "{\"path\": \"channel/99\"}", "inspect: a missing channel is refused"), "1..8"), "inspect: the error says the range");

  const Song before = f.doc.song();
  r = f.edit("patch", "{\"path\": \"channel/2\", \"set\": {\"name\": \"Lead\", \"color\": \"#102030\", \"echo\": {\"count\": 3}, \"mono\": true}}", "patch: a channel's fields");
  const Channel& c = f.doc.song().channels[1];
  expect(c.name == "Lead" && c.color == 0x102030 && c.echo.count == 3 && c.mono, "patch: name, colour, nested echo and a note setting changed");
  expect(!r.find("changed")->array[0].find("ignored"), "patch: nothing ignored");
  f.call("undo");
  expect(f.doc.song() == before, "patch: undo restores the channel");
  expect(contains(f.refused("patch", "{\"path\": \"channel/2\", \"set\": {\"nmae\": \"x\"}}", "patch: only unknown fields are refused"), "nmae"),
         "patch: the refusal names the unknown field");
  r = f.edit("patch", "{\"path\": \"channel/2\", \"set\": {\"nmae\": \"x\", \"name\": \"Lead 2\"}}", "patch: an unknown field beside a known one");
  expect(contains(dump(r), "nmae") && contains(dump(r), "ignored") && f.doc.song().channels[1].name == "Lead 2", "patch: an unknown field is reported as ignored");
  f.refused("patch", "{\"path\": \"channel/2\", \"set\": {\"id\": 5}}", "patch: an id cannot change");
  f.refused("patch", "{\"path\": \"song\", \"set\": {\"channels\": []}}", "patch: a collection is refused on the song");
  f.edit("patch", "{\"path\": \"song\", \"set\": {\"tempo\": 101, \"info\": {\"genre\": \"Ambient\"}}}", "patch: song settings");
  expect(f.doc.song().tempo == 101 && f.doc.song().info.genre == "Ambient" && f.doc.song().info.title == "Gridline Demo", "patch: tempo and a nested info field (others kept)");
  f.edit("patch", "{\"path\": \"track/3/name\", \"value\": \"Drums\"}", "patch: one field by its path");
  expect(f.doc.song().tracks[2].name == "Drums", "patch: a playlist track's name");
  f.edit("patch", "{\"patches\": [{\"path\": \"mixer/1\", \"set\": {\"depth\": 0.5, \"stereoSep\": 0.25}}, {\"path\": \"room/1\", \"set\": {\"width\": 1.25}}]}",
         "patch: several objects in one step");
  expect(f.doc.song().mixer[1].depth == 0.5f && f.doc.song().stage.width == 1.25f, "patch: mixer Stage depth and the room's width");
  const ObjectId clip = f.doc.song().playlist.empty() ? kNoId : f.doc.song().playlist[0].id;
  if (clip != kNoId) {
    f.edit("patch", "{\"path\": \"clip/" + std::to_string(clip) + "\", \"set\": {\"muted\": true, \"playTranspose\": 2}}", "patch: a clip by its id");
    expect(f.doc.song().clip(clip)->muted, "patch: the clip is muted");
  }
  r = f.edit("patch", "{\"path\": \"channel/1\", \"set\": {\"pan\": 5}}", "patch: a value out of range");
  expect(contains(dump(r), "adjusted") && f.doc.song().channels[0].pan <= 1.0f, "patch: an out-of-range value is adjusted and reported");
  f.refused("patch", "{\"path\": \"channel/1\", \"set\": {\"freeze\": {}}}", "patch: freeze goes through the app's commands");
}

void batchTests() {
  Fixture f;
  const size_t patterns = f.doc.song().patterns.size();
  Json r = f.edit("batch",
                  "{\"calls\": [{\"tool\": \"add_pattern\", \"arguments\": {\"name\": \"Verse\"}}, {\"tool\": \"set_steps\", \"arguments\": {\"pattern\": " +
                      std::to_string(patterns + 1) + ", \"channel\": 1, \"steps\": [100, 0, 100, 0]}}, {\"tool\": \"get_song\"}]}",
                  "batch: three calls as one step");
  expect(f.doc.song().patterns.size() == patterns + 1 && r.find("results")->array.size() == 3, "batch: the pattern was made and every call answered");
  const std::string err = f.refused("batch", "{\"calls\": [{\"tool\": \"add_pattern\"}, {\"tool\": \"set_steps\", \"arguments\": {\"pattern\": 999, \"channel\": 1, \"steps\": [1]}}]}",
                                    "batch: a failing call undoes the batch");
  expect(contains(err, "call 2") && contains(err, "set_steps"), "batch: the error names the failing call");
  f.refused("batch", "{\"calls\": [{\"tool\": \"save_project\"}]}", "batch: saves run on their own");
  f.env.allowEdits = false;
  expect(!Fixture::isError(f.callJ("batch", "{\"calls\": [{\"tool\": \"get_song\"}, {\"tool\": \"list_channels\"}]}")), "batch: reads run with changes switched off");
  f.refused("batch", "{\"calls\": [{\"tool\": \"add_pattern\"}]}", "batch: edits are refused with changes switched off");
}

void parameterTests() {
  Fixture f;
  f.edit("set_parameters", "{\"changes\": [{\"path\": \"song/tempo\", \"value\": 99}, {\"path\": \"channel/1/volume\", \"value\": 0.5}, {\"path\": \"mixer/2/pan\", \"value\": -0.5}]}",
         "set_parameters: three parameters, one step");
  expect(f.doc.song().tempo == 99 && std::fabs(f.doc.song().channels[0].gain - 0.5f) < 1e-4 && std::fabs(f.doc.song().mixer[2].pan + 0.5f) < 1e-4, "set_parameters: values set");
  Json r = Fixture::data(f.callJ("get_values", "{\"paths\": [\"song/tempo\", \"channel/1/volume\", \"channel/1/nothing\"]}"));
  expect(r.find("params")->array.size() == 3 && r.find("params")->array[0].num("value") == 99 && r.find("params")->array[2].find("error"), "get_values: values and a per-path error");
  const std::string err = f.refused("set_parameters", "{\"changes\": [{\"path\": \"song/tempo\", \"value\": 120}, {\"path\": \"bogus/1\", \"value\": 1}]}", "set_parameters: a bad path changes nothing");
  expect(contains(err, "change 2") && contains(err, "parameter paths"), "set_parameters: the error explains the path syntax");
}

void familyTests() {
  Fixture f;
  // find
  Json r = Fixture::data(f.callJ("find", "{\"query\": \"kick\"}"));
  expect(contains(dump(r), "channel/1") && contains(dump(r), "gl.kick"), "find: a channel and the plugin type");
  // duplicate
  const size_t chans = f.doc.song().channels.size();
  f.edit("duplicate", "{\"channel\": 1}", "duplicate: a channel");
  expect(f.doc.song().channels.size() == chans + 1, "duplicate: one more channel");
  f.edit("duplicate", "{\"pattern\": 1}", "duplicate: a pattern");
  // notes with every property
  f.edit("set_notes", "{\"pattern\": 1, \"channel\": 6, \"notes\": [{\"start\": 0, \"length\": 1, \"pitch\": 48, \"release\": 20, \"color\": 3, \"bend\": [[0, 0], [0.5, 2]]}, {\"start\": 1.03, \"pitch\": 50}]}",
         "set_notes: notes with bend, release and colour");
  r = Fixture::data(f.callJ("get_pattern", "{\"pattern\": 1, \"channel\": 6}"));
  const std::string pd = dump(r);
  expect(contains(pd, "\"release\":20") && contains(pd, "\"bend\"") && contains(pd, "\"color\":3"), "get_pattern: the note properties read back");
  // K-603: notes as get_pattern gives them, words and all, are taken back
  f.edit("set_notes", "{\"pattern\": 1, \"channel\": 6, \"notes\": [{\"start\": 0, \"length\": 1, \"pitch\": 48, \"release\": 20, \"color\": 3, \"word\": \"ri\", \"sounds\": \"R IH1\", \"goesOn\": true}, {\"start\": 1.03, \"pitch\": 50, \"word\": \"ver\"}]}",
         "set_notes: notes with words");
  const auto& sungNotes = f.doc.song().patterns[0].notes.at(f.doc.song().channels[5].id);
  expect(sungNotes.size() == 2 && sungNotes[0].word == NoteWord{"ri", "R IH1", true} && sungNotes[1].word == NoteWord{"ver", "", false}, "set_notes: the words are on the notes");
  r = Fixture::data(f.callJ("get_pattern", "{\"pattern\": 1, \"channel\": 6}"));
  expect(contains(dump(r), "\"word\":\"ri\"") && contains(dump(r), "\"sounds\":\"R IH1\"") && contains(dump(r), "\"goesOn\":true"), "get_pattern: the words read back");
  f.edit("edit_notes", "{\"pattern\": 1, \"channel\": 6, \"op\": \"quantize\", \"amount\": 0.25}", "edit_notes: quantize");
  const auto& ns = f.doc.song().patterns[0].notes.at(f.doc.song().channels[5].id);
  bool onGrid = true;
  for (const auto& n : ns) onGrid = onGrid && n.start % (f.doc.song().ppq / 4) == 0;
  expect(onGrid, "edit_notes: notes on the grid");
  f.edit("edit_notes", "{\"pattern\": 1, \"channel\": 6, \"op\": \"transpose\", \"amount\": 12}", "edit_notes: transpose");
  f.refused("edit_notes", "{\"pattern\": 1, \"channel\": 6, \"op\": \"transpose\", \"lowestPitch\": 127}", "edit_notes: nothing matches");
  {  // K-358: a location number is on one marker; patch moves it as the app does
    Fixture g;
    g.edit("add_marker", "{\"position\": 0, \"name\": \"A\"}", "location: marker A");
    g.edit("add_marker", "{\"position\": 8, \"name\": \"B\"}", "location: marker B");
    auto of = [&](const char* name) {
      for (const Marker& m : g.doc.song().markers)
        if (m.name == name) return m.location;
      return -1;
    };
    g.edit("patch", "{\"path\": \"marker/1\", \"set\": {\"location\": 3}}", "location: 3 on A");
    g.edit("patch", "{\"path\": \"marker/2\", \"set\": {\"location\": 3}}", "location: 3 on B");
    expect(of("A") == 0 && of("B") == 3, "location: a number given to another marker moves there");
    g.edit("patch", "{\"path\": \"marker/1\", \"set\": {\"location\": 4}}", "location: 4 on A");
    g.edit("patch", "{\"path\": \"marker/1\", \"set\": {\"name\": \"C\"}}", "location: a rename");
    expect(of("C") == 4 && of("B") == 3, "location: other numbers and other patches keep theirs");
  }
  {  // K-480: surround switched on by patch places the tracks from their pan, as the app's switch does
    Fixture g, ui;
    for (Fixture* f1 : {&g, &ui}) f1->edit("edit_mixer_track", "{\"mixer\": 1, \"pan\": -0.8}", "surround: a panned track");
    g.edit("patch", "{\"path\": \"song\", \"set\": {\"surround\": {\"layout\": \"5.1\"}}}", "surround: on by patch");
    surround::setLayout(ui.doc, SurroundLayout::S51);
    expect(g.doc.song().mixer[1].placed && g.doc.song().mixer[1].az == -24.0f && g.doc.song().mixer == ui.doc.song().mixer, "surround: patch places the tracks as the app does");
    g.edit("patch", "{\"path\": \"mixer/1\", \"set\": {\"az\": 100}}", "surround: a track moved");
    g.edit("patch", "{\"path\": \"song\", \"set\": {\"surround\": {\"layout\": \"7.1\"}}}", "surround: 7.1");
    expect(g.doc.song().mixer[1].az == 100.0f, "surround: a place already given stays");
  }
  {  // K-499: stretch, as the piano roll's Stretch selection does: starts and lengths around the first chosen note
    Fixture g;
    g.edit("set_notes", "{\"pattern\": 1, \"channel\": 6, \"notes\": [{\"start\": 1, \"length\": 1, \"pitch\": 48}, {\"start\": 2, \"length\": 0.5, \"pitch\": 50}, {\"start\": 3, \"length\": 1, \"pitch\": 90}]}", "stretch: three notes");
    const Tick q = g.doc.song().ppq;
    auto at = [&](size_t i) { return g.doc.song().patterns[0].notes.at(g.doc.song().channels[5].id).at(i); };
    g.edit("edit_notes", "{\"pattern\": 1, \"channel\": 6, \"op\": \"stretch\", \"amount\": 1.5, \"highestPitch\": 60}", "edit_notes: stretch");
    expect(at(0).start == q && at(0).length == q * 3 / 2 && at(1).start == q * 5 / 2 && at(1).length == q * 3 / 4, "edit_notes: stretch: starts and lengths x1.5 from the first note");
    expect(at(2).start == 3 * q && at(2).length == q, "edit_notes: stretch: the note not chosen stays");
    for (const char* bad : {"", ", \"amount\": 0", ", \"amount\": 17"})
      expect(contains(g.refused("edit_notes", std::string("{\"pattern\": 1, \"channel\": 6, \"op\": \"stretch\"") + bad + "}", "edit_notes: stretch without a usable factor"), "0.0625"),
             "edit_notes: stretch names the factors it takes");
  }
  // automation
  f.edit("add_automation", "{\"channel\": 1, \"param\": \"volume\", \"points\": [{\"position\": 0, \"value\": 0}, {\"position\": 4, \"value\": 1, \"shape\": \"s_curve\", \"tension\": 0.3}]}",
         "add_automation: points with shape and tension");
  const size_t na = f.doc.song().automations.size();
  expect(f.doc.song().automations.back().points[1].shape == AutoShape::SCurve, "add_automation: the shape is kept");
  f.edit("edit_automation", "{\"automation\": " + std::to_string(na) + ", \"addPoints\": [{\"position\": 2, \"value\": 0.5, \"shape\": \"hold\"}], \"name\": \"Fade\"}",
         "edit_automation: add a point, rename");
  expect(f.doc.song().automations.back().points.size() == 3 && f.doc.song().automations.back().name == "Fade", "edit_automation: three points");
  f.edit("remove_automation", "{\"automation\": " + std::to_string(na) + "}", "remove_automation");
  expect(f.doc.song().automations.size() == na - 1, "remove_automation: gone");
  // mixer tracks and sends
  const size_t mt = f.doc.song().mixer.size();
  f.edit("add_mixer_track", "{\"name\": \"Bus\"}", "add_mixer_track");
  expect(f.doc.song().mixer.size() == mt + 1 && f.doc.song().mixer.back().name == "Bus", "add_mixer_track: named");
  f.edit("set_send", "{\"mixer\": 1, \"to\": " + std::to_string(mt) + ", \"level\": 0.5}", "set_send: a send");
  bool sent = false;
  for (const auto& s : f.doc.song().mixer[1].sends) sent = sent || (s.to == f.doc.song().mixer.back().id && std::fabs(s.level - 0.5f) < 1e-4);
  expect(sent, "set_send: the send is there");
  f.refused("set_send", "{\"mixer\": " + std::to_string(mt) + ", \"to\": 1, \"level\": 1}", "set_send: a loop is refused");
  f.edit("remove_mixer_track", "{\"mixer\": " + std::to_string(mt) + "}", "remove_mixer_track");
  // Stage rooms
  f.edit("stage_room", "{\"action\": \"add\", \"name\": \"Hall\"}", "stage_room: add a room");
  expect(roomops::roomCount(f.doc.song()) == 2, "stage_room: two rooms");
  f.edit("stage_room", "{\"action\": \"move_tracks\", \"room\": 2, \"tracks\": [3]}", "stage_room: move a track");
  expect(roomops::trackRoom(f.doc.song(), f.doc.song().mixer[3].id) == 1, "stage_room: the track stands in room 2");
  // Tracks from a marker area (core/StagePick.h): listed with find_tracks; a marker that is not there is refused.
  f.refused("stage_room", "{\"action\": \"find_tracks\", \"marker\": 999}", "stage_room: no such marker");
  f.edit("add_marker", "{\"position\": 0, \"name\": \"Drop\"}", "stage_room: a marker to pick from");
  r = Fixture::data(f.callJ("stage_room", "{\"action\": \"find_tracks\", \"marker\": 1}"));
  expect(r.find("tracks") != nullptr, "stage_room: find_tracks lists the marker area's tracks");
  // arrangements
  f.edit("arrangement", "{\"action\": \"add\", \"name\": \"Edit\"}", "arrangement: add");
  r = Fixture::data(f.callJ("arrangement", "{}"));
  expect(r.find("arrangements")->array.size() == 2, "arrangement: two listed");
  // transport and selection
  r = Fixture::data(f.callJ("transport", "{\"action\": \"play\", \"position\": 8}"));
  expect(f.host.playing() && f.host.position() == 8 * f.doc.song().ppq && r.find("playing")->boolean, "transport: plays from beat 8");
  f.callJ("select", "{\"channels\": [2, 3], \"pattern\": 2}");
  expect(f.host.selectedChannels().size() == 2 && f.host.currentPattern() == f.doc.song().patterns[1].id, "select: channels and pattern");
  // help
  r = Fixture::data(f.callJ("help", "{}"));
  expect(contains(r.text("text"), "inspect"), "help: an overview");
  r = Fixture::data(f.callJ("help", "{\"topic\": \"patch\"}"));
  expect(r.find("examples") && !r.find("examples")->array.empty(), "help: a tool's examples");
  expect(Fixture::isError(f.callJ("help", "{\"topic\": \"nothing\"}")), "help: an unknown topic says the topics");
  // summary
  r = Fixture::data(f.call("get_song"));
  expect(r.find("stageRooms") && r.find("arrangements") && r.find("transport"), "get_song: rooms, arrangements and the transport");
}

// K-483: what tools and help say is what Gridline has today: names of windows as shown, no layout that is not
// in this version (K-534), the argument's own name.
void wordingTests() {
  Fixture f;
  const std::string said = dump(f.rpc("tools/list")) + dump(Fixture::data(f.callJ("help", "{\"topic\": \"objects\"}"))) +
                           dump(Fixture::data(f.callJ("help", "{\"topic\": \"paths\"}"))) + dump(Fixture::data(f.callJ("help", "{}")));
  for (const char* old : {"LFO board", "Pads, Clips", "paths: song"}) expect(!contains(said, old), (std::string("wording: no \"") + old + "\"").c_str());
  const std::string link = dump(Fixture::data(f.callJ("help", "{\"topic\": \"modlink\"}")));
  expect(contains(link, "-2 a layer macro") && contains(link, "-3 a Modulation board source"), "wording: modlink sourceSlot names every kind of source");
  const std::string smooth = dump(Fixture::data(f.callJ("help", "{\"topic\": \"song\"}")));
  expect(contains(smooth, "not in this version"), "wording: the Smooth layout's data says the layout is not in this version");
  expect(contains(Fixture::text(f.callJ("help", "{\"topic\": \"windows\"}")), "run_command"), "wording: windows says where the other windows open");
}

void appTests() {
  Fixture f;
  expect(contains(Fixture::text(f.callJ("run_command", "{\"id\": \"cmd:file.save\"}")), "needs the Gridline app"), "app: headless run_command says the app is needed");
  // A stand-in app: two rows; running one edits the project.
  std::vector<std::string> ran;
  f.env.app.commands = [] {
    std::vector<AppBridge::Command> v(3);
    v[0].id = "menu:Patterns/Clone", v[0].kind = "command", v[0].label = "Clone pattern";
    v[1].id = "cmd:file.new", v[1].kind = "command", v[1].label = "New";
    v[2].id = "menu:Tools/Off", v[2].kind = "command", v[2].label = "Off", v[2].enabled = false, v[2].hint = "Open a pattern first";
    return v;
  };
  f.env.app.runCommand = [&](const std::string& id, bool& queued, std::string&) {
    ran.push_back(id);
    queued = false;
    f.doc.clonePattern(f.doc.song().patterns[0].id);
    return true;
  };
  Json r = Fixture::data(f.callJ("list_commands", "{\"query\": \"clone\"}"));
  expect(!r.find("commands")->array.empty() && r.find("commands")->array[0].text("id") == "menu:Patterns/Clone", "app: list_commands ranks the rows");
  f.edit("run_command", "{\"id\": \"menu:Patterns/Clone\"}", "app: run_command runs a row as one step");
  expect(ran.size() == 1, "app: the row ran once");
  expect(contains(f.refused("run_command", "{\"id\": \"cmd:file.new\"}", "app: a command replacing the project is refused"), "ask the user"), "app: the refusal says why");
  expect(contains(f.refused("run_command", "{\"id\": \"menu:Tools/Off\"}", "app: a disabled row is refused"), "Open a pattern first"), "app: the refusal gives the row's reason");
  f.refused("run_command", "{\"id\": \"menu:None\"}", "app: an unknown row is refused");
  // K-483: a menu row cannot flip a switch that is the user's (set_setting refuses it too): it is put back and said so.
  Settings mine;
  f.env.app.settings = &mine;
  auto plainRun = f.env.app.runCommand;
  for (const char* key : {"logger.enabled", "capture.enabled"})
    for (bool on : {true, false}) {
      mine.set(key, !on);
      f.env.app.runCommand = [&](const std::string&, bool& queued, std::string&) {
        queued = false;
        mine.set(key, on);
        return true;
      };
      const std::string what = std::string("app: a menu row does not switch ") + key + (on ? " on" : " off");
      expect(contains(f.refused("run_command", "{\"id\": \"menu:Patterns/Clone\"}", what.c_str()), "user's to switch"), (what + ": the refusal says so").c_str());
      expect(mine.getBool(key) == !on, (what + ": the switch is as it was").c_str());
      expect(settingAccess(key) == SettingAccess::ReadOnly, (std::string("settings: user only: ") + key).c_str());
    }
  f.env.app.runCommand = plainRun;
  f.env.app.settings = nullptr;
}

// K-563: a renamed command is still found by the name it had, headless and in the app.
void formerNameTests() {
  const std::pair<const char*, const char*> renamed[] = {
        {"wave.warpMode", "Warp mode (audio clip editor, sampler, Kerf, pads, Loupe)"},
        {"playlist.loopMarkers", "Place loop: around the time selection, else a loop marker at the song position"},
        {"playlist.meterChange", "Add a meter change at the song position"},
        {"playlist.stretchResize", "Resizing audio clips stretches them (on / off)"},
        {"playlist.fades", "Show fade and volume handles on audio clips (on / off)"},
        {"playlist.zeroCross", "Audio clip edits land on zero crossings (on / off)"},
        {"playlist.sliceGrid", "Slice selected clips at the snap grid"},
        {"playlist.insertSpace", "Insert space at the time selection"},
        {"playlist.deleteSpace", "Delete the time selection's space"},
        {"playlist.uniqueCopy", "While Shift+dragging copies: make them unique (new patterns)"},
        {"piano.chordStamp", "Chord stamp: pick a chord to stamp"},
        {"rack.deleteStep", "Remove a step (over a step)"},
        {"rack.insertStep", "Insert a step (over a step)"},
        {"auto.cancel", "Close the tool / clear the selection"},
        {"notes.tick", "Tick or untick the task on the caret line (Notes page)"},
        {"notes.bold", "Bold (Notes page)"},
        {"notes.italic", "Italic (Notes page)"},
        {"notes.strike", "Strikethrough (Notes page)"},
        {"notes.highlight", "Highlight in the last colour (Notes page)"},
        {"notes.code", "Code (Notes page)"},
        {"notes.link", "Link (Notes page)"},
        {"notes.heading", "Heading (Notes page)"},
        {"notes.subheading", "Subheading (Notes page)"},
        {"notes.text", "Plain text line (Notes page)"},
        {"notes.numbered", "Numbered list (Notes page)"},
        {"notes.bullets", "Bullet list (Notes page)"},
        {"notes.checklist", "Checklist (Notes page)"},
        {"notes.insert", "Insert menu (Notes page)"},
        {"notes.time", "Time stamp at the song position (Notes page)"},
        {"notes.clear", "Clear formatting (Notes page)"},
        {"notes.mention", "Mention a track, pattern or marker (Notes page)"},
        {"playlist.cancelDrag", "Cancel the clip drag (copies, moves, resizes)"},
        {"piano.cancelDrag", "Cancel the note drag (copies, moves, resizes)"},
  };
  Fixture f, app;
  app.env.app.runCommand = [](const std::string&, bool&, std::string&) { return true; };
  app.env.app.commands = [] {
    std::vector<AppBridge::Command> v;
    for (const keys::Command& c : keys::commands()) {
      AppBridge::Command r;
      r.id = std::string("cmd:") + c.id, r.kind = "command", r.label = c.label, r.path = keys::contextName(c.context);
      v.push_back(r);
    }
    return v;
  };
  for (const auto& [id, was] : renamed) {
    const std::string want = std::string("cmd:") + id;
    const std::string query = std::string("{\"query\": \"") + was + "\"}";
    const Json r = Fixture::data(f.callJ("list_commands", query.c_str()));
    expect(!r.find("commands")->array.empty() && r.find("commands")->array[0].text("id") == want, ("former name: list_commands finds " + want).c_str());
    const Json h = Fixture::data(app.callJ("find", query.c_str()));
    bool found = false;
    for (const Json& x : h.find("hits")->array) found = found || x.text("path") == want;
    expect(found, ("former name: find finds " + want).c_str());
  }
}

}  // namespace

// K-483: whatever a tool does, at the Propose level the song, its undo and redo steps, the user's settings and the project's folder
// stay as they are, and nothing reaches the others in a shared project. Every tool is run (its own examples and one that acts), so a new
// tool is looked at too. run_command: only what is on its list runs, a kind of row nobody knows yet does not.
void proposeHoldsEveryTool() {
  namespace fs = std::filesystem;
  Fixture f;
  std::error_code ec;
  const fs::path dir = fs::weakly_canonical(fs::temp_directory_path()) / "gl_k483_propose_all";
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  f.env.projectPath = (dir / "song.gridline").string();
  f.env.save = [&](const std::string& path, std::string&) { return static_cast<bool>(std::ofstream(path) << "saved"); };
  Settings mine;
  f.env.app.settings = &mine;
  std::vector<std::string> ran;
  std::vector<std::function<void()>> later;  // what a keyboard command does some frames after the call
  const std::pair<const char*, const char*> rows[] = {{"cmd:file.save", "command"}, {"cmd:playlist.marker", "command"}, {"menu:Options/Arrangements/New arrangement", "command"},
                                                      {"gsf:mixer/reset", "command"}, {"plug:gl.synth", "plugin"}, {"win:Mixer", "window"}, {"win:chan:7", "window"},
                                                      {"win:fx:7:0", "window"}, {"set:Audio/Buffer", "setting"}, {"new:thing", "gadget"}};
  f.env.app.commands = [&] {
    std::vector<AppBridge::Command> v;
    for (const auto& [id, kind] : rows) v.emplace_back(), v.back().id = v.back().label = id, v.back().kind = kind;
    return v;
  };
  f.env.app.runCommand = [&](const std::string& id, bool& queued, std::string&) {
    ran.push_back(id);
    queued = id == "cmd:playlist.marker";
    if (queued) later.push_back([&] { f.doc.clonePattern(f.doc.song().patterns[0].id); });
    return true;
  };
  f.env.app.restoreVersion = [&](const std::string&, bool, std::string&) {  // (a zipped project: the version comes in once its files are there)
    later.push_back([&] { f.doc.editSong("Restore version", [](Song& s) { s.tempo = 77; }); });
    return true;
  };
  f.env.app.keepVersion = [&](const std::string&, std::string&) { return ran.push_back("keep_version"), std::string("v"); };
  // What the acting calls below need: notes, chords, an automation clip, a source that modulates and a Scribe.
  const auto make = [&](const char* tool, const char* args) {
    const Json r = f.callJ(tool, args);
    expect(!Fixture::isError(r), (std::string("propose: the song gets what ") + tool + " makes" + (Fixture::isError(r) ? ": " + Fixture::text(r) : std::string())).c_str());
    return Fixture::data(r);
  };
  make("add_marker", "{\"position\": 0, \"name\": \"Start\"}");
  make("set_notes", "{\"pattern\": 1, \"channel\": 7, \"notes\": [{\"start\": 0, \"length\": 1, \"pitch\": 61}, {\"start\": 1, \"length\": 1, \"pitch\": 66}]}");
  make("chord_lane", "{\"action\": \"type\", \"text\": \"Am F C G\", \"start\": 0}");
  const std::string lane = std::to_string(static_cast<int>(make("add_automation", "{\"param\": \"tempo\", \"points\": [{\"position\": 0, \"value\": 0.1}, {\"position\": 4, \"value\": 0.5}]}").num("automation", 1)));
  make("modulate", "{\"source\": \"new lfo\", \"param\": \"volume\", \"channel\": 1, \"amount\": 0.5}");
  make("add_channel", "{\"plugin\": \"gl.scribe\", \"name\": \"Scribe\"}");
  const std::string scribe = std::to_string(f.doc.song().channels.size());
  const Song base = f.doc.song();
  Song song;
  size_t steps = 0;
  int sent = 0;  // what a shared project would send the others for an undo
  std::map<std::string, std::string> set;
  for (const auto& k : mine.keys()) set[k] = dump(*mine.value(k));
  const auto start = [&] {  // a step to undo and one to redo, both the user's
    f.doc.historyHook = nullptr;
    f.doc.reset(base);
    f.doc.editSong("mine 1", [](Song& s) { s.tempo = 121; });
    f.doc.editSong("mine 2", [](Song& s) { s.tempo = 122; });
    f.doc.undo();
    song = f.doc.song(), steps = f.doc.history().position(), sent = 0;
    f.doc.historyHook = [&](int dir) {
      ++sent;
      Document& d = f.doc;
      const auto hook = d.historyHook;
      d.historyHook = nullptr;
      const bool done = dir < 0 ? d.undo() : d.redo();
      d.historyHook = hook;
      return done;
    };
    mine = Settings();
    for (const auto& e : fs::directory_iterator(dir, ec)) fs::remove_all(e.path(), ec);
  };
  start();
  f.env.propose = true;
  const auto held = [&](const std::string& what) {
    for (const auto& go : later) go();
    later.clear();
    bool same = f.doc.song() == song && f.doc.history().position() == steps && f.doc.groupDepth() == 0;
    for (const auto& [k, v] : set) same = same && dump(*mine.value(k)) == v;
    same = same && std::distance(fs::directory_iterator(dir, ec), fs::directory_iterator()) == 0;
    expect(same, ("propose holds the song, its steps, settings and files: " + what).c_str());
    const bool quiet = f.doc.history().canRedo() && sent == 0;
    expect(quiet, ("propose keeps the user's redo and sends nothing: " + what).c_str());
    if (!same || !quiet) start();  // (each tool by itself)
  };
  // A call of each tool that changes this song (or would, if it were not refused).
  const std::string clip = std::to_string(base.playlist.front().id);
  const std::map<std::string, std::string> acts = {
      {"set_song", "{'tempo': 99}"}, {"edit_channel", "{'channel': 1, 'name': 'A'}"}, {"remove_channel", "{'channel': 1}"}, {"edit_pattern", "{'pattern': 1, 'name': 'A'}"},
      {"remove_pattern", "{'pattern': 1}"}, {"set_steps", "{'pattern': 1, 'channel': 1, 'steps': [1, 0, 0, 90]}"}, {"set_lane", "{'pattern': 1, 'channel': 1, 'length': 7}"},
      {"add_clip", "{'pattern': 1, 'track': 9, 'start': 0}"}, {"edit_clip", "{'clip': " + clip + ", 'muted': true}"}, {"remove_clip", "{'clip': " + clip + "}"},
      {"add_automation", "{'param': 'volume', 'channel': 1, 'points': [{'position': 0, 'value': 0.1}, {'position': 4, 'value': 0.5}]}"}, {"add_plugin", "{'mixer': 1, 'plugin': 'gl.reverb'}"}, {"remove_plugin", "{'mixer': 2, 'slot': 1}"},
      {"set_parameter", "{'param': 'tempo', 'value': 99}"}, {"edit_mixer_track", "{'mixer': 1, 'name': 'A'}"}, {"run_script", "{'code': 'project.song.setTempo(99)'}"},
      {"render_audio", "{'path': 'a.wav'}"}, {"export_project", "{'format': 'midi', 'path': 'a.mid'}"}, {"save_project", "{'path': 'a.gridline'}"},
      {"transport", "{'action': 'play'}"}, {"select", "{'channels': [2]}"}, {"duplicate", "{'channel': 1}"}, {"edit_notes", "{'pattern': 1, 'channel': 7, 'op': 'transpose', 'amount': 12}"},
      {"remove_mixer_track", "{'mixer': 8}"}, {"set_setting", "{'key': 'ui.smoothScroll', 'value': false}"}, {"fit_to_chords", "{'pattern': 1, 'channel': 7}"},
      {"modulate", "{'source': 'new lfo', 'param': 'volume', 'channel': 1, 'amount': 0.5}"}, {"windows", "{'open': 'Mixer'}"}, {"run_command", "{'id': 'cmd:playlist.marker'}"},
      {"unmodulate", "{'param': 'volume', 'channel': 1}"}, {"edit_automation", "{'automation': " + lane + ", 'name': 'A'}"}, {"remove_automation", "{'automation': " + lane + "}"},
      {"remove_marker", "{'marker': 1}"}, {"add_marker", "{'position': 4, 'name': 'Here'}"}, {"arrangement", "{'action': 'add', 'name': 'B'}"},
      {"scribe_analyse", "{'channel': " + scribe + ", 'mode': 'chords'}"}, {"scribe_record", "{'channel': " + scribe + "}"},
      {"track_receipt_export", "{'format': 'json', 'path': 'a.json'}"}, {"render_in_place", "{'tracks': [1]}"}};
  size_t proposed = 0;
  for (const Tool& t : tools()) {
    if (t.prepare && t.readOnly) continue;  // (measures: a render in memory)
    const Json h = Fixture::data(f.call("help", jobj({{"topic", jstr(t.name)}})));
    std::vector<Json> calls;
    if (const Json* ex = h.find("examples")) calls = ex->array;
    if (calls.empty()) calls.push_back(Json::makeObject());
    if (const auto it = acts.find(t.name); it != acts.end()) {
      std::string j = it->second;
      std::replace(j.begin(), j.end(), '\'', '"');
      calls.push_back(parseJ(j));
    }
    const size_t was = f.env.proposals.size();
    for (const Json& c : calls) f.call(t.name, c);
    proposed += f.env.proposals.size() - was;
    // Not proposed on purpose, or in need of the app or of a sound (looked at there): everything else that edits makes a proposal.
    static const std::set<std::string> other = {"run_command", "restore_version", "scribe_record", "capture_played", "capture_use_tempo", "ui_set",
                                                "scribe_notes", "scribe_load_audio", "scribe_send_clip", "scribe_render", "scribe_to_pattern", "scribe_update_engine", "scribe_export_audio"};
    if (!t.readOnly && t.grouped && !t.writesFiles && !other.count(t.name))
      expect(f.env.proposals.size() > was, ("propose: " + t.name + " waits as a proposal").c_str());
    held(t.name);
    f.env.proposals.clear();
  }
  expect(proposed >= 15, ("propose: the tools that change the song make proposals (" + std::to_string(proposed) + ")").c_str());
  ran.clear();
  for (const auto& [id, kind] : rows) {
    (void)kind;
    const bool free = std::string(id) == "win:Mixer" || std::string(id) == "set:Audio/Buffer";
    const Json r = f.call("run_command", jobj({{"id", jstr(id)}}));
    expect(Fixture::isError(r) != free && (free || contains(Fixture::text(r), "Allow changes")), (std::string("propose: run_command ") + (free ? "opens " : "refuses, and says what to do: ") + id).c_str());
    held(std::string("run_command ") + id);
  }
  expect(ran == std::vector<std::string>({"win:Mixer", "set:Audio/Buffer"}), "propose: nothing else reached the app");
  for (const char* args : {"{\"channel\": 9}", "{\"channel\": 9, \"arm\": false}"})
    expect(contains(Fixture::text(f.callJ("scribe_record", args)), "cannot be proposed"), "propose: arming a recording is refused");
  expect(contains(Fixture::text(f.callJ("restore_version", "{\"id\": \"x\"}")), "cannot be proposed"), "propose: restoring a version is refused");
  // A proposal keeps the change until it is accepted: then one step.
  const Json p = f.callJ("set_song", "{\"tempo\": 99}");
  expect(!Fixture::isError(p) && f.env.proposals.size() == 1 && f.doc.song().tempo == song.tempo, "propose: a new tempo waits");
  held("set_song");
  f.doc.historyHook = nullptr;
  std::string err;
  expect(!f.env.proposals.empty() && acceptProposal(f.env, f.env.proposals[0].id, err) && f.doc.song().tempo == 99 && f.doc.history().position() == steps + 1, "propose: accepted, it is one step");
  // With changes allowed every row runs.
  f.env.propose = false;
  ran.clear();
  for (const auto& [id, kind] : rows) {
    (void)kind;
    expect(!Fixture::isError(f.call("run_command", jobj({{"id", jstr(id)}}))), (std::string("allowed: run_command runs ") + id).c_str());
  }
  expect(ran.size() == std::size(rows), "allowed: every row reached the app");
  expect(!Fixture::isError(f.callJ("restore_version", "{\"id\": \"x\"}")), "allowed: a version is restored");
  fs::remove_all(dir, ec);
}

int main() {
  held::offerVoiceForDevelopment();  // words on notes are listed only with Voice (test_k603_held: held back); before any tool is read
  commandCoverage();
  pluginCoverage();
  settingsCoverage();
  fieldCoverage();
  writerCoverage();
  songFieldCoverage();
  noteFieldRoundTrip();
  scribeHidden();
  refusalCoverage();
  songToolTests();
  pluginFileTests();
  proposeWritesNothing();
  proposeHoldsEveryTool();
  otherComputers();
  docsCoverage();
  toolCoverage();
  inspectPatchTests();
  batchTests();
  parameterTests();
  familyTests();
  wordingTests();
  appTests();
  formerNameTests();
  return finish();
}
