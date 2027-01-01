// Gridline - 0.8.0: a song that uses what only 0.8.0 knows is saved as format 11, so 0.7.9 and older say that they cannot open
// it instead of dropping that part without a word. Every other song keeps its number (8, 9 or 10) and its bytes.
//   1. One song per such thing: format 11; the same song without it: the number it had. It opens again and saves the same.
//      A new row of src/core/ProjectNeeds.cpp needs a trigger(...) line here: copy "comp versions" in testNewParts.
//   2. What an older Gridline drops but nobody would miss (record setups, marker lengths, a record group): no new number.
//   3. Every built-in plugin as 0.7.9 made it (its own values, cut to what 0.7.9 knew) and every song in the repository: not 11.
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include "../Check.h"
#include "../Hermetic.h"
#include "core/Demo.h"
#include "core/FlexStandin.h"
#include "core/Params.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/Song.h"
#include "packs/modulation/junction.h"
using namespace gl;
using namespace gl::test;

namespace {

namespace md = gl::packs::modulation;
void expect(bool ok, const std::string& what) { ::expect(ok, what.c_str()); }

int savedAs(const Song& s) { return static_cast<int>(songToJson(s).num("version", 0)); }

Song base() {
  Song s = makeEmptySong();
  Channel c;
  c.id = s.allocateId();
  c.name = "Synth";
  c.plugin = defaultPluginState("gl.synth");
  s.channels.push_back(c);
  return s;
}

// `s` without the new thing saves as `was`; with it (put in by `put`) as 11, comes back whole and is `was` again once `s` is back.
void trigger(const std::string& what, const Song& s, int was, const std::function<void(Song&)>& put) {
  Song n = s;
  put(n);
  expect(savedAs(n) == 11, what + ": saved as format 11 (" + std::to_string(savedAs(n)) + ")");
  expect(projectSchemaFor(n) == savedAs(n), what + ": the number told is the number saved");
  expect(savedAs(s) == was, what + ": without it, format " + std::to_string(was) + " (" + std::to_string(savedAs(s)) + ")");
  Song back;
  std::string err;
  expect(songFromJson(songToJson(n), back, &err), what + ": opens here " + err);
  const Json again = songToJson(back);
  Song twice;
  expect(savedAs(back) == 11 && songFromJson(again, twice, &err) && jsonStringify(songToJson(twice), 0) == jsonStringify(again, 0),
         what + ": still there after opening, and saves the same again");
}

void onSlot(Song& s, const PluginState& p, size_t slot = 0) {
  if (s.mixer[1].slots.size() <= slot) s.mixer[1].slots.resize(slot + 1);
  s.mixer[1].slots[slot].plugin = p;
}
void junctionWith(PluginState& host, const char* inner) {
  md::JGraph g = md::junctionOf(host);
  md::JNode n;
  n.id = g.next++;
  n.plugin = defaultPluginState(inner);
  g.nodes.push_back(n);
  host.data = md::serializeJunction(g);
}

void testNewParts() {
  const Song s = base();
  trigger("Furrow", s, 8, [](Song& n) { onSlot(n, defaultPluginState("gl.furrow")); });
  trigger("Furrow switched off", s, 8, [](Song& n) {
    onSlot(n, defaultPluginState("gl.furrow"));
    n.mixer[1].slots[0].enabled = false;
  });
  trigger("Furrow on a frozen track", s, 8, [](Song& n) {
    onSlot(n, defaultPluginState("gl.furrow"));
    n.mixer[1].freeze.render = defaultPluginState("gl.sampler");
    n.mixer[1].freeze.render.data = "Frozen/a.wav";
  });
  trigger("an effect in slot 11", s, 8, [](Song& n) { onSlot(n, defaultPluginState("gl.reverb"), 10); });
  Song j = s;
  onSlot(j, defaultPluginState("gl.patcherfx"));
  junctionWith(j.mixer[1].slots[0].plugin, "gl.reverb");
  trigger("Furrow in a Junction FX", j, 8, [](Song& n) { junctionWith(n.mixer[1].slots[0].plugin, "gl.furrow"); });
  Song ji = s;
  ji.channels[0].plugin = defaultPluginState("gl.patcher");
  trigger("Furrow in a Junction instrument", ji, 8, [](Song& n) { junctionWith(n.channels[0].plugin, "gl.furrow"); });

  trigger("5.1", s, 8, [](Song& n) { n.surround.layout = SurroundLayout::S51; });
  trigger("a file folded to stereo", s, 8, [](Song& n) { n.surround.foldFiles = {"a.wav"}; });
  trigger("a track's place", s, 8, [](Song& n) { n.mixer[1].az = 30.0f, n.mixer[1].placed = true; });
  trigger("a track's width round the circle", s, 8, [](Song& n) { n.mixer[1].spread = 0.8f; });
  trigger("a Sub send", s, 8, [](Song& n) { n.mixer[1].sub = 0.5f; });
  trigger("a surround bus", s, 8, [](Song& n) { n.mixer[1].sbus = true; });

  Song l = s;
  SongLfo src;
  src.id = l.allocateId();
  l.lfos.push_back(src);
  trigger("a note envelope", l, 8, [](Song& n) { n.lfos[0].kind = LfoKind::Envelope, n.lfos[0].unipolar = true; });
  trigger("comp versions", s, 8, [](Song& n) {
    TakeComps t;
    t.group = 5;
    t.versions = {{"A", {{0, 0, 96}}}, {"B", {{1, 0, 96}}}};
    n.takeComps.push_back(t);
  });
  Song w = s;
  Pattern p;
  p.id = w.allocateId();
  Note note;
  note.length = 96;
  p.notes[w.channels[0].id] = {note};
  w.patterns.push_back(p);
  trigger("a word on a note", w, 8, [](Song& n) { n.patterns.back().notes.begin()->second[0].word.text = "la"; });
  trigger("how the song says a word", w, 8, [](Song& n) { n.ownWords.push_back({"gridline", "grid-line", ""}); });
  trigger("a MIDI controller of a channel", s, 8, [](Song& n) { ensureChannelCc(n.channels[0], 1, 64); });
  Song fx = s;
  fx.channels[0].noteFx = {defaultPluginState("gl.arp"), defaultPluginState("gl.chord")};
  trigger("a note effect that is switched off", fx, 8, [](Song& n) { n.channels[0].noteFxOff = 2; });
  trigger("a video", s, 8, [](Song& n) {
    VideoSource v;
    v.path = "/film.mp4", v.name = "film.mp4";
    v.width = 1920, v.height = 1080, v.frames = 240;
    n.video.sources.push_back(v);
  });
  Song g = s;
  g.live.areaEnd = 1536;
  trigger("a clip grid that stays out of the Playlist", g, 10, [](Song& n) { n.live.gridOnly = true; });
  Song r = s;
  r.stageRooms = {r.stage};
  r.stageRooms[0].id = r.allocateId();
  trigger("Furrow with two Stage rooms", r, 9, [](Song& n) { onSlot(n, defaultPluginState("gl.furrow")); });
}

// Controls 0.7.9 does not have, moved from the value that sounds as in 0.7.9.
void testNewControls() {
  struct Row {
    const char* type;
    const char* param;
    float value;
  };
  static const Row kRows[] = {{"gl.fmduo", "Level", 0.5f},        {"gl.plucker", "Level", 0.5f},         {"gl.pocketsynth", "Level", 0.5f},
                              {"gl.sweepkick", "Level", 0.5f},    {"gl.plasma", "Key from", 1.0f},       {"gl.autox", "Key from", 1.0f},
                              {"gl.patchplayer", "Reverb amount", 0.4f}, {"gl.timegate", "Follow Kerf", 1.0f}, {"gl.arp", "Notes from", 1.0f},
                              {"gl.keymap", "Key from", 1.0f},    {"gl.chord", "Chord", 18.0f}};
  for (const Row& row : kRows) {
    const PluginInfo* info = findPlugin(row.type);
    expect(info != nullptr, std::string(row.type) + " exists");
    if (!info) continue;
    int at = -1;
    for (size_t i = 0; i < info->params.size(); ++i)
      if (info->params[i].name == row.param) at = static_cast<int>(i);
    expect(at >= 0, info->name + " has " + row.param);
    if (at < 0) continue;
    auto put = [&](Song& n, const PluginState& p) {
      if (info->kind == PluginKind::Generator) n.channels[0].plugin = p;
      else if (info->kind == PluginKind::NoteFx) n.channels[0].noteFx = {p};
      else onSlot(n, p);
    };
    // The state as 0.7.9 saved it: without the new controls (they load as they sounded there).
    PluginState old = defaultPluginState(row.type);
    if (std::string(row.type) != "gl.chord") {
      size_t known = static_cast<size_t>(at);
      if (std::string(row.type) == "gl.patchplayer") known = 30;
      old.params.resize(known);
    }
    normalizePluginState(old);
    Song s = base();
    put(s, old);
    trigger(info->name + ": " + row.param, s, 8, [&](Song& n) {
      PluginState p = old;
      p.params[static_cast<size_t>(at)] = row.value;
      put(n, p);
    });
  }
}

// A hidden parameter keeps the old sound of songs from 0.7.9. A plugin added now sounds as designed; 0.7.9 cuts the parameter
// off and would play it otherwise (DCO Synth: 10 dB softer), so the song needs this version.
void testNewSound() {
  struct Row {
    const char* type;
    size_t known;
    int engine;  // the parameter that must be 0 for the difference (-1: always there)
  };
  static const Row kRows[] = {{"gl.dcosynth", 174, -1}, {"gl.twinstring", 115, 114}};
  for (const Row& row : kRows) {
    const PluginInfo* info = findPlugin(row.type);
    expect(info && info->kind == PluginKind::Generator && info->params.size() == row.known + 1 && info->params.back().hidden,
           std::string(row.type) + ": its last parameter is hidden and new since 0.7.9");
    if (!info) continue;
    PluginState now = defaultPluginState(row.type);
    if (row.engine >= 0) {  // as it comes it sounds the same in both
      Song same = base();
      same.channels[0].plugin = now;
      expect(savedAs(same) == 8, "a new " + info->name + " as it comes keeps format 8 (" + std::to_string(savedAs(same)) + ")");
      now.params[static_cast<size_t>(row.engine)] = 0;
    }
    PluginState old = now;
    old.params.resize(row.known);
    normalizePluginState(old);
    if (row.engine >= 0) old.params[static_cast<size_t>(row.engine)] = 0;
    Song s = base();
    s.channels[0].plugin = old;
    trigger("a new " + info->name, s, 8, [&](Song& n) { n.channels[0].plugin = now; });
  }
}

// Preset Stand-in: only with an effect heard whose Mod or Tone 0.7.9 kept without playing it.
void testStandIn() {
  using namespace gl::flex;
  PluginState p = defaultPluginState(kType);
  expect(p.params.size() == 50 && findPlugin(kType)->params.back().hidden, "Preset Stand-in: 50 parameters, the last one hidden (0.7.9: 49)");
  const auto heard = [&](float delay, float reverb) {
    PluginState q = p;
    q.params[DlyOn] = delay, q.params[RevOn] = reverb, q.params[Macro8] = 0;
    q.params[DlyMix] = q.params[RevMix] = 0.6f, q.params[DlyMod] = q.params[RevMod] = 0.7f;
    return q;
  };
  Song s = base();
  s.channels[0].plugin = heard(0, 0);
  trigger("a new Preset Stand-in with its delay", s, 8, [&](Song& n) { n.channels[0].plugin = heard(1, 0); });
  trigger("a new Preset Stand-in with its reverb", s, 8, [&](Song& n) { n.channels[0].plugin = heard(0, 1); });
  PluginState old = heard(1, 1);  // as a song of 0.7.9 holds it
  old.params.resize(49);
  normalizePluginState(old);
  s.channels[0].plugin = old;
  expect(savedAs(s) == 8, "a Preset Stand-in from 0.7.9 with both effects keeps format 8 (" + std::to_string(savedAs(s)) + ")");
}

// A control 0.7.9 cuts off, left where it is but moved by a link, automation or a pattern's automation.
void testMovedControls() {
  Song s = base();
  s.channels[0].plugin = defaultPluginState("gl.fmduo");
  const uint32_t level = kChannelPluginBase + 22;
  Pattern p;
  p.id = s.allocateId();
  s.patterns.push_back(p);
  AutomationClip a;
  a.id = s.allocateId();
  a.owner = s.channels[0].id;
  a.points = {{0, 0.2f}, {96, 0.8f}};
  a.index = kChannelPluginBase + 21;
  Song old = s;
  old.automations.push_back(a);
  trigger("automation of a new control", old, 8, [&](Song& n) { n.automations[0].index = level; });
  old = s;
  old.patterns.back().automation.push_back(a);
  trigger("a pattern's automation of a new control", old, 8, [&](Song& n) { n.patterns.back().automation[0].index = level; });
  old = s;
  old.mixer[1].slots[0].plugin = defaultPluginState("gl.xyctl");
  ModLink l;
  l.sourceOwner = old.mixer[1].id, l.sourceSlot = 0;
  l.owner = a.owner, l.index = a.index;
  old.modLinks.push_back(l);
  trigger("a link to a new control", old, 8, [&](Song& n) { n.modLinks[0].index = level; });
}

void testShifter() {
  Song s = base();
  s.channels[0].plugin = defaultPluginState("gl.plasma");
  s.channels[0].plugin.data = R"({"plasma":1})";
  trigger("Plasma's clean frequency shifter", s, 8, [](Song& n) { n.channels[0].plugin.data = R"({"fxExtra":{"3":{"v":2}},"plasma":1})"; });
}

void testScribe() {
  Song s = base();
  s.channels[0].plugin = defaultPluginState("gl.scribe");
  s.channels[0].plugin.data = "voice.wav";
  s.channels[0].plugin.model = R"({"ana":{"key":"a","ver":1}})";
  trigger("a Scribe take of 0.8.0", s, 8, [](Song& n) { n.channels[0].plugin.model = R"({"ana":{"key":"a","ver":1,"renderer":2}})"; });
  trigger("a Scribe that follows the song's key", s, 8, [](Song& n) { n.channels[0].plugin.model = R"({"ana":{"key":"a","ver":1},"g":{"fromSong":1}})"; });
}

void testSmallParts() {
  Song s = base();
  RecSet set;
  set.name = "Band";
  set.tracks.resize(1);
  set.tracks[0].track = s.mixer[1].id;
  s.recordSetups.push_back(set);
  Marker m;
  m.name = "Verse";
  m.pos = 384, m.rangeLen = 384, m.location = 3;
  s.markers.push_back(m);
  s.mixer[1].group = "Drums", s.mixer[1].groupArm = true;
  expect(savedAs(s) == 8, "record setups, a marker's length and number and a record group do not need format 11 (" + std::to_string(savedAs(s)) + ")");
}

void testOldSongs() {
  int plugins = 0;
  for (const PluginInfo& info : pluginCatalog()) {
    if (info.type == "gl.furrow" || info.type == "gl.scribe") continue;
    PluginState p = defaultPluginState(info.type);
    // (New ones of these sound otherwise than 0.7.9 would play them, see testNewSound: here as a song of 0.7.9 holds them.)
    if (info.type == "gl.patchplayer") p.params.resize(30), normalizePluginState(p);
    if (info.type == "gl.dcosynth") p.params.resize(174), normalizePluginState(p);
    if (info.type == "gl.flex") p.params.resize(49), normalizePluginState(p);
    Song s = base();
    if (info.kind == PluginKind::Generator) s.channels[0].plugin = p;
    else if (info.kind == PluginKind::NoteFx) s.channels[0].noteFx = {p};
    else onSlot(s, p);
    ++plugins;
    if (savedAs(s) != 8) expect(false, info.name + " as it comes: format 8 (" + std::to_string(savedAs(s)) + ")");
  }
  expect(plugins > 170, "every other plugin as it comes keeps format 8 (" + std::to_string(plugins) + ")");
  expect(savedAs(makeDemoTrack()) < 11, "the demo song is no format 11");
  int files = 0;
  for (const char* dir : {"assets/templates", "assets/demo", "assets/sounds/src", "tests/fixtures"})
    for (const auto& e : std::filesystem::recursive_directory_iterator(std::filesystem::path(dir))) {
      const std::string name = e.path().filename().u8string();
      if (name.find(".gridline") == std::string::npos || !e.is_regular_file()) continue;
      Song s;
      if (!loadProject(e.path().u8string(), s)) continue;
      ++files;
      // Two fixtures use something new themselves: 14 effects on a track, and a Scribe take of 0.8.0.
      const int want = name == "k525_fx14.gridline.json" || name == "k538_scribe_song.gridline.json" ? 11 : 10;
      if (want == 11 ? savedAs(s) != 11 : savedAs(s) > 10) expect(false, name + ": as " + (want == 11 ? "format 11" : "0.7.9 opens it") + " (" + std::to_string(savedAs(s)) + ")");
    }
  expect(files >= 60, "the repository's songs keep a number 0.7.9 opens (" + std::to_string(files) + ")");
}

// This version opens a format 11 file, keeps the number while the song needs it, and goes back once it does not: the number is
// worked out at every save from what the song holds, never remembered. Files, packed projects and templates alike.
void testStaysAndGoesBack() {
  const std::string dir = (std::filesystem::temp_directory_path() / "gl_c080_format11").u8string();
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  for (const int was : {8, 9, 10}) {
    Song s = base();
    if (was == 9) s.stageRooms = {s.stage}, s.stageRooms[0].id = s.allocateId();
    if (was == 10) s.live.areaEnd = 1536;
    const std::string plain = dir + "/plain.gridline", path = dir + "/song.gridline";
    std::string err;
    expect(saveProject(plain, s, &err), "a song is saved " + err);
    onSlot(s, defaultPluginState("gl.furrow"));
    expect(saveProject(path, s, &err), "with Furrow it is saved " + err);
    Song open;
    expect(loadProject(path, open, &err), "the format 11 file opens " + err);
    expect(open.mixer[1].slots[0].plugin.type == "gl.furrow", "with Furrow in it");
    expect(saveProject(path, open, &err) && savedAs(open) == 11, "saved again it stays format 11");
    open.mixer[1].slots[0] = EffectSlot();
    expect(saveProject(path, open, &err), "saved without Furrow " + err);
    Song before;
    expect(loadProject(plain, before, &err) && savedAs(open) == was, "it goes back to format " + std::to_string(was) + " (" + std::to_string(savedAs(open)) + ")");
    expect(jsonStringify(songToJson(open), 0) == jsonStringify(songToJson(before), 0), "and is the song it was before");
  }
  std::filesystem::remove_all(dir);
}

void testRefused() {
  Song s = base(), back;
  Json j = songToJson(s);
  expect(kProjectSchemaVersion == 11, "this version reads up to format 11");
  j.object["version"] = Json::makeNumber(kProjectSchemaVersion + 1);
  std::string err;
  expect(!songFromJson(j, back, &err) && err.find("newer Gridline") != std::string::npos, "a newer format still is refused by name: " + err);
}

}  // namespace

int main() {
  hermeticTestEnv();
  testNewParts();
  testNewControls();
  testMovedControls();
  testShifter();
  testScribe();
  testSmallParts();
  testNewSound();
  testStandIn();
  testOldSongs();
  testStaysAndGoesBack();
  testRefused();
  return finish();
}
