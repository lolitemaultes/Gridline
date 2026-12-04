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
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include "Check.h"
#include "core/Document.h"
#include "core/HeldFeatures.h"
#include "core/Harmony.h"
#include "core/Keymap.h"
#include "core/Mcp.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/ProjectScript.h"
#include "core/Settings.h"
#include "core/StageRoomOps.h"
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
      s.trackReceipt = "{\"note\":\"x\"}";
      s.flExportGridline = "render";
      s.panLaw = PanLaw::Stage;
      s.autoCrossfades = false;
    });
    d.editHarmony("", [](Harmony& h, Song& ids) {
      harmony::setKey(h, ids, 0, 9, 2);
      harmony::typeChords(h, ids, 0, 4 * kDefaultPpq, "Am F C G");
    });
    rich = d.song();
  }
  const Json rj = songToJson(rich, false);
  Fixture probe;
  Json objects = Fixture::data(probe.callJ("help", "{\"topic\": \"song\"}"));
  std::set<std::string> documented;
  for (const auto& o : objects.find("objects")->array)
    for (const auto& [k, v] : o.find("fields")->object) documented.insert(k);
  static const std::set<std::string> readOnly = {"ara", "historyCheckpoints", "pluginWindows", "workspaces", "portLinks", "collabChat"};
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
}

// K-483: Scribe is held for 0.8.0 (core/HeldFeatures.h): no tool, no catalogue entry, nothing found.
void scribeHidden() {
  if (held::scribe()) {
    std::printf("# Scribe is offered in this run (GRIDLINE_DEV_SCRIBE): hiding not checked\n");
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
      "menu:File/Revert to last backup", "menu:File/New collaborative project...", "menu:File/Open collaborative project...",
      "menu:File/Join collaborative project...", "menu:Help/Load demo song", "menu:File/Import/DAWproject file...",
      "menu:File/Other imports and exports/DAWproject file...", "menu:File/Close project", "menu:Gridline/Welcome screen", "menu:Gridline/Quit Gridline",
      "menu:File/Quit"};
  for (const char* id : refused) expect(refusedCommand(id), (std::string("refused in every layout: ") + id).c_str());
  static const char* allowed[] = {"cmd:file.save", "cmd:file.saveNewVersion", "menu:File/Save as template...", "menu:File/Export/DAWproject (.dawproject)...",
                                  "menu:View/Workspaces/New workspace", "menu:Options/Arrangements/New arrangement", "menu:Track/New track",
                                  "menu:View/Open plugin window", "menu:Tools/Loop starter...", "menu:Patterns/Render and replace...",
                                  "menu:Options/Recording options/Recover what I just played", "cmd:pattern.new", "menu:Gridline/Options/Arrangements/New arrangement"};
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
  f.refused("add_channel", "{\"sample\": \"" + (out / "far.wav").string() + "\"}", "add_channel: a file outside the allowed folders");
  f.refused("add_channel", "{\"sample\": \"../elsewhere/far.wav\"}", "add_channel: no way out with ..");
  f.refused("add_channel", "{\"sample\": \"notes.txt\"}", "add_channel: not audio");
  f.refused("add_channel", "{\"sample\": \"Samples/Big Kick.wav\", \"plugin\": \"gl.kick\"}", "add_channel: Kick plays no sample");
  fs::remove_all(dir, ec);

  // layouts: headless lists them; the app switches
  r = Fixture::data(f.callJ("layout", "{}"));
  expect(r.find("layouts") && r.find("layouts")->array.size() == 4 && contains(dump(r), "\"beta\":true"), "layout: four layouts with Beta marks");
  f.refused("layout", "{\"switch\": \"tracker\"}", "layout: headless cannot switch");
  std::string active = "studio";
  f.env.app.layout = [&] { return active; };
  f.env.app.setLayout = [&](const std::string& id, std::string&) { active = id; return true; };
  r = Fixture::data(f.callJ("layout", "{\"switch\": \"Clips\"}"));
  expect(active == "live" && r.text("active") == "live", "layout: switch by display name");
  f.refused("layout", "{\"switch\": \"cubist\"}", "layout: no such layout");
  f.env.allowEdits = false;
  f.refused("layout", "{\"switch\": \"studio\"}", "layout: no switching while changes are off");
  f.env.allowEdits = true;
  f.env.app.layout = nullptr, f.env.app.setLayout = nullptr;
  expect(Fixture::isError(f.callJ("browse", "{\"query\": \"kick\"}")), "browse: headless says it needs the app");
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
  f.edit("edit_notes", "{\"pattern\": 1, \"channel\": 6, \"op\": \"quantize\", \"amount\": 0.25}", "edit_notes: quantize");
  const auto& ns = f.doc.song().patterns[0].notes.at(f.doc.song().channels[5].id);
  bool onGrid = true;
  for (const auto& n : ns) onGrid = onGrid && n.start % (f.doc.song().ppq / 4) == 0;
  expect(onGrid, "edit_notes: notes on the grid");
  f.edit("edit_notes", "{\"pattern\": 1, \"channel\": 6, \"op\": \"transpose\", \"amount\": 12}", "edit_notes: transpose");
  f.refused("edit_notes", "{\"pattern\": 1, \"channel\": 6, \"op\": \"transpose\", \"lowestPitch\": 127}", "edit_notes: nothing matches");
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
}

}  // namespace

int main() {
  commandCoverage();
  pluginCoverage();
  settingsCoverage();
  fieldCoverage();
  writerCoverage();
  songFieldCoverage();
  scribeHidden();
  refusalCoverage();
  songToolTests();
  toolCoverage();
  inspectPatchTests();
  batchTests();
  parameterTests();
  familyTests();
  appTests();
  return finish();
}
