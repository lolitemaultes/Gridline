// Gridline - K-489: everything that reads or writes song positions treats a clip grid made from the song as
// apart from it. The grid's storage sits before the arrangement; every position a person or another program
// sees, gives or gets counts from the arrangement's start, exactly as before the grid was made:
//   - DAWproject export (clips, automation points, markers), the chord track's MIDI export;
//   - the song time text (bars : beats : ticks, minutes and seconds, timecode) across meter changes and tempo
//     automation, as the transport, Smooth's display and the Tracker show it;
//   - MCP (get_song, get_playlist, add_marker, add_clip, chord_lane, the time selection) and Lua project scripts
//     (clips, markers, length, bars, meters, the transport), whose positions count from the song's start;
//   - MIDI import into the song (the clip, the tempo clip, markers and meter changes at the song's start);
//   - renders (stems, freeze, Track Receipt, the command line): a grid only is never rendered;
//   - the piano roll's place of a pattern in the song (chords over the score, its key), the Tracker's order list
//     (a new first entry keeps the song's first meter where it is).
#include <algorithm>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/DawProject.h"
#include "core/Document.h"
#include "core/Harmony.h"
#include "core/Json.h"
#include "core/Mcp.h"
#include "core/MenuParity.h"
#include "core/MidiFile.h"
#include "core/MidiImport.h"
#include "core/Perform.h"
#include "core/ProjectScript.h"
#include "core/SongTools.h"
#include "core/TrackerGrid.h"
#include "core/XmlDom.h"
#include "engine/LiveRender.h"
#include "engine/Render.h"

using namespace gl;
using gl::mcp::dump;
using gl::mcp::jnum;
using gl::mcp::jobj;
using gl::mcp::jstr;

namespace {

// A song with an arrangement: two tracks of patterns, a marker, a meter change (3/4 from bar 5), a tempo
// change (automation), a key and two chords.
Song songWithArrangement() {
  Document d{makeEmptySong()};
  const ObjectId a = d.addChannel("Keys", "gl.kick"), b = d.addChannel("Bass", "gl.kick");
  Song s = d.song();
  const Tick bar = s.barTicks();
  auto pattern = [&](const char* name, ObjectId ch, int pitch) {
    Pattern p;
    p.id = s.allocateId();
    p.name = name;
    p.bars = 1;
    p.notes[ch].push_back(Note{0, s.ppq, pitch, 100});
    s.patterns.push_back(p);
    return p.id;
  };
  const ObjectId p1 = pattern("Verse", a, 60), p2 = pattern("Chorus", a, 64), p3 = pattern("Bass", b, 36);
  auto clip = [&](ObjectId pat, int track, Tick start) {
    Clip c;
    c.id = s.allocateId();
    c.pattern = pat;
    c.track = track;
    c.start = start;
    s.playlist.push_back(c);
  };
  for (int i = 0; i < 8; ++i) clip(i % 4 == 3 ? p2 : p1, 0, bar * i);
  for (int i = 2; i < 8; ++i) clip(p3, 1, bar * i);
  Marker m;
  m.pos = bar * 2;
  m.name = "Drop";
  s.markers.push_back(m);
  Marker meter;
  meter.pos = bar * 4;
  meter.timeSigNum = 3, meter.timeSigDen = 4;
  s.markers.push_back(meter);
  AutomationClip tempo;
  tempo.id = s.allocateId();
  tempo.owner = kSongId;
  tempo.index = static_cast<uint32_t>(SongParam::Tempo);
  AutoPoint t0, t1;
  t0.pos = 0, t0.value = 0.3f, t0.shape = AutoShape::Hold;
  t1.pos = bar * 3, t1.value = 0.45f, t1.shape = AutoShape::Hold;
  tempo.points = {t0, t1};
  s.automations.push_back(tempo);
  Clip tc;
  tc.id = s.allocateId();
  tc.kind = ClipKind::Automation;
  tc.source = tempo.id;
  tc.track = 2;
  tc.start = 0;
  tc.length = bar * 8;
  s.playlist.push_back(tc);
  if (s.tracks.size() < 3) s.tracks.resize(3);
  HarmonyKey k;
  k.id = s.allocateId();
  k.pos = 0, k.root = 9, k.scale = 2;
  s.harmony.keys.push_back(k);
  for (int i = 0; i < 2; ++i) {
    HarmonyChord ch;
    ch.id = s.allocateId();
    ch.start = bar * (2 + i), ch.length = bar;
    ch.spell.root = i ? 5 : 9;
    s.harmony.chords.push_back(ch);
  }
  return s;
}

// The song with a grid made from it (as Pads' button makes it).
Song withGrid(const Song& orig) {
  Document d{orig};
  perform::makeClipGrid(d);
  return d.song();
}

// Every timed thing of a DAWproject export: "<node>@<time>", sorted.
void timesOf(const xml::Node& n, std::vector<std::string>& out) {
  if (n.name == "Clip" || n.name == "Marker" || n.name == "RealPoint") out.push_back(n.name + "@" + n.get("time"));
  for (const auto& c : n.children) timesOf(c, out);
}
std::vector<std::string> dawTimes(const Song& s) {
  std::vector<std::string> v;
  timesOf(dawproject::toParts(s).project, v);
  std::sort(v.begin(), v.end());
  return v;
}

// ---- MCP, as test_k281_mcp drives it ----
Json parseJ(const std::string& s) {
  Json j;
  mcp::parse(s, j);
  return j;
}
struct Mcp {
  Document doc;
  script::SimpleProjectHost host{doc};
  mcp::Environment env{doc, host};
  mcp::Session session{env};
  int nextId = 1;
  double fakeNow = 1000.0;
  explicit Mcp(Song s) {
    doc.reset(std::move(s));
    env.now = [this] { return fakeNow += 0.5; };
    rpc("initialize", jobj({{"protocolVersion", jstr("2025-06-18")}, {"clientInfo", jobj({{"name", jstr("k489")}})}}));
  }
  Json rpc(const std::string& method, Json params = Json::makeObject()) {
    Json m = jobj({{"jsonrpc", jstr("2.0")}, {"id", jnum(nextId++)}, {"method", jstr(method)}, {"params", params}});
    return parseJ(session.handle(dump(m)));
  }
  Json call(const std::string& tool, const std::string& args) {
    Json r = rpc("tools/call", jobj({{"name", jstr(tool)}, {"arguments", parseJ(args)}}));
    const Json* res = r.find("result");
    const Json* sc = res ? res->find("structuredContent") : nullptr;
    return sc ? *sc : Json();
  }
};

// The song's positions as get_song and get_playlist give them (song clips, the song's length, meters).
std::string mcpView(Mcp& m) {
  const Json song = m.call("get_song", "{}");
  std::string v = "len " + dump(*song.find("lengthBeats")) + " bars " + dump(*song.find("lengthBars")) + " sec " + dump(*song.find("lengthSeconds")) +
                  " meter " + dump(*song.find("timeSignature")) + " changes " + dump(*song.find("meterChanges"));
  std::vector<std::string> starts;
  const Json playlist = m.call("get_playlist", "{\"from\": 0}");  // kept: a loop over a temporary's member reads freed memory
  for (const Json& c : playlist.find("clips")->array) starts.push_back(dump(*c.find("start")) + "/" + dump(*c.find("track")));
  std::sort(starts.begin(), starts.end());
  for (const auto& x : starts) v += " " + x;
  return v;
}

// ---- Lua project scripts ----
struct Lua {
  Document doc;
  script::SimpleProjectHost host{doc};
  script::Vm vm;
  explicit Lua(Song s) : doc(std::move(s)) { script::openProjectApi(vm, host); }
  std::string eval(const std::string& expr) {
    vm.clearLog();
    const script::ProjectRunResult r = script::runProject(vm, host, "print(" + expr + ")", "test", "script: test");
    if (!r.ok) return "ERR " + r.error;
    return vm.log().empty() ? "" : vm.log().back();
  }
  bool run(const std::string& code) { return script::runProject(vm, host, code, "test", "script: test").ok; }
};

}  // namespace

int main() {
  const Song orig = songWithArrangement();
  const Song grid = withGrid(orig);
  const Tick area = grid.live.areaEnd, bar = orig.barTicks();
  expect(area > 0 && grid.live.gridOnly, "the grid is made, a grid only");

  // ---- DAWproject export ----
  expect(dawTimes(grid) == dawTimes(orig), "DAWproject export: every clip, automation point and marker at its place from the song's start");

  // ---- the chord track's MIDI export ----
  expect(encodeMidi(harmony::chordTrackMidi(grid)) == encodeMidi(harmony::chordTrackMidi(orig)), "the chord track's MIDI export is the same");

  // ---- the song time text (transport, Smooth's display, the Tracker) ----
  bool same = true;
  for (Tick t : {Tick{0}, bar * 3 + 17, bar * 4, bar * 5 + 100, bar * 7 + 5})
    for (ops::TimeFormat f : {ops::TimeFormat::BarBeatTick, ops::TimeFormat::MinSecCs, ops::TimeFormat::Smpte})
      for (bool steps : {false, true}) {
        const std::string want = ops::formatSongTime(orig, static_cast<double>(t), f, steps, 2);
        const std::string got = ops::formatSongTime(grid, static_cast<double>(t + area), f, steps, 2, area);
        if (want != got) same = false, std::printf("# time %lld format %d: %s, not %s\n", static_cast<long long>(t), static_cast<int>(f), got.c_str(), want.c_str());
      }
  expect(same, "song time text from the song's start (bars across the 3/4 change, seconds across the tempo change)");
  expect(ops::formatSongTime(grid, 10.0, ops::TimeFormat::BarBeatTick, false, 1, area) == ops::formatSongTime(grid, 10.0, ops::TimeFormat::BarBeatTick),
         "a position inside the grid's storage reads as stored");

  // ---- MCP ----
  {
    Mcp a(orig), b(grid);
    const std::string va = mcpView(a), vb = mcpView(b);
    if (va != vb) std::printf("# mcp before: %s\n# mcp grid:   %s\n", va.c_str(), vb.c_str());
    expect(va == vb, "MCP get_song and get_playlist: the song's clips, length and meters as before the grid");
    a.call("add_marker", "{\"position\": 8, \"name\": \"Here\"}");
    b.call("add_marker", "{\"position\": 8, \"name\": \"Here\"}");
    auto posOf = [](const Song& s, const char* name) {
      for (const Marker& m : s.markers)
        if (m.name == name) return m.pos;
      return Tick{-1};
    };
    expect(posOf(b.doc.song(), "Here") == posOf(a.doc.song(), "Here") + area, "MCP add_marker: beat 8 of the song, not of the grid's storage");
    a.call("transport", "{\"position\": 4}");
    b.call("transport", "{\"position\": 4}");
    expect(b.host.position() == a.host.position() + area, "MCP transport: the position counts from the song's start");
    expect(dump(*a.call("transport", "{}").find("position")) == dump(*b.call("transport", "{}").find("position")), "MCP transport reads it back the same");
    const Json la = a.call("chord_lane", "{}"), lb = b.call("chord_lane", "{}");
    expect(dump(la) == dump(lb), "MCP chord_lane: chords and keys at their song positions");
    b.call("chord_lane", "{\"action\": \"add\", \"symbol\": \"G\", \"start\": 0}");
    bool atStart = false;
    for (const HarmonyChord& c : b.doc.song().harmony.chords) atStart = atStart || (c.symbol() == "G" && c.start == area);
    expect(atStart, "MCP chord_lane add at beat 0: the song's start");
    const Json pa = a.call("add_clip", "{\"pattern\": 1, \"track\": 4, \"start\": 0}"), pb = b.call("add_clip", "{\"pattern\": 1, \"track\": 4, \"start\": 0}");
    const Clip* ca = a.doc.song().clip(static_cast<ObjectId>(pa.num("clip"))), * cb = b.doc.song().clip(static_cast<ObjectId>(pb.num("clip")));
    expect(ca && cb && cb->start == ca->start + area, "MCP add_clip at beat 0: the song's start, never the grid's storage");
  }
  {  // a song with a Studio live area (not a grid only) keeps the stored positions, as before
    Song studio = orig;
    studio.live.areaEnd = bar * 2;
    Mcp m(studio);
    expect(m.call("get_playlist", "{\"from\": 0}").find("clips")->array.front().num("start") == 0, "MCP: a Studio live area reads as stored");
  }

  // ---- Lua project scripts ----
  {
    Lua a(orig), b(grid);
    for (const char* e : {"project.song.length()", "(function() for _, c in ipairs(project.playlist.clips(1)) do if c.start >= 0 then return c end end end)().start", "project.markers.get(1).time", "project.markers.get(2).time",
                          "project.song.tickToBar(project.markers.get(2).time)", "project.song.barToTick(6)", "project.song.meterAt(project.song.barToTick(6))",
                          "project.song.bar(project.song.barToTick(6))"}) {
      const std::string va = a.eval(e), vb = b.eval(e);
      if (va != vb) std::printf("# lua %s: %s, not %s\n", e, vb.c_str(), va.c_str());
      expect(va == vb, (std::string("Lua ") + e + " reads as before the grid").c_str());
    }
    expect(b.run("project.markers.add({time = 0, name = 'Top'})"), "Lua: add a marker at 0");
    a.run("project.markers.add({time = 0, name = 'Top'})");  // (the same marker list on both sides for addMeter's number)
    bool top = false;
    for (const Marker& m : b.doc.song().markers) top = top || (m.name == "Top" && m.pos == area);
    expect(top, "Lua: a marker at 0 is the song's start");
    // (the grid's own clips read as negative times: the first song clip is the first one at 0 or later)
    const std::string firstSongClip = "(function() for _, c in ipairs(project.playlist.clips(1)) do if c.start >= 0 then return c end end end)()";
    expect(b.run("project.playlist.moveClip(" + firstSongClip + ".id, 1, 0)"), "Lua: move a clip to 0");
    expect(b.eval(firstSongClip + ".start") == "0", "Lua: the moved clip reads 0");
    {
      const std::string ma = a.eval("project.song.addMeter(3, 7, 8)"), mb = b.eval("project.song.addMeter(3, 7, 8)");
      if (ma != mb) std::printf("# lua addMeter: %s, not %s\n", mb.c_str(), ma.c_str());
      expect(ma == mb, "Lua: addMeter at bar 3 of the song");
    }
    expect(b.eval("project.song.tickToBar(project.song.barToTick(3))") == "3", "Lua: bars count from the song's start");
  }

  // ---- MIDI import into the song ----
  {
    MidiFileData m;
    m.division = 96;
    m.tempos = {{0, 120.0}, {192, 140.0}};
    m.timeSigs = {{0, 4, 4}, {384, 3, 4}};
    m.markers = {{192, "Verse"}};
    MidiTrack tr;
    tr.name = "Lead";
    tr.channel = 0;
    tr.notes.push_back(MidiNote{0, 96, 60, 100, 0});
    m.tracks.push_back(tr);
    Song a = orig, b = grid;
    const MidiImportResult ra = importMidiIntoSong(a, m, "Imported", {}), rb = importMidiIntoSong(b, m, "Imported", {});
    expect(ra.error.empty() && rb.error.empty(), "MIDI import runs");
    auto clipOf = [](const Song& s, ObjectId pat) {
      for (const Clip& c : s.playlist)
        if (c.pattern == pat) return c.start;
      return Tick{-1};
    };
    expect(clipOf(b, rb.pattern) == clipOf(a, ra.pattern) + area, "MIDI import: its clip at the song's start, not in the grid's storage");
    Tick ma = -1, mb = -1, ta = -1, tb = -1;
    for (const Marker& x : b.markers) {
      if (x.name == "Verse") mb = x.pos;
      if (x.isMeter() && x.timeSigNum == 3 && x.pos != bar * 4 + area) tb = x.pos;
    }
    for (const Marker& x : a.markers) {
      if (x.name == "Verse") ma = x.pos;
      if (x.isMeter() && x.timeSigNum == 3 && x.pos != bar * 4) ta = x.pos;
    }
    expect(ma >= 0 && mb == ma + area && ta >= 0 && tb == ta + area, "MIDI import: markers and meter changes from the song's start");
    Tick autoA = -1, autoB = -1;
    for (const Clip& c : a.playlist)
      if (c.kind == ClipKind::Automation && c.id > orig.nextId) autoA = c.start;
    for (const Clip& c : b.playlist)
      if (c.kind == ClipKind::Automation && c.id > grid.nextId) autoB = c.start;
    expect(autoA >= 0 && autoB == autoA + area, "MIDI import: the tempo changes' clip at the song's start");
  }

  // ---- renders: a grid only is never rendered ----
  {
    Song launched = grid;
    for (Clip& c : launched.playlist)
      if (c.start < area) c.launched = true;  // (as an imported performance area marks its clips)
    RenderJob job;
    Tick s0 = 0, e0 = 0, s1 = 0, e1 = 0;
    renderScopeTicks(orig, job, s0, e0);
    renderScopeTicks(launched, job, s1, e1);
    expect(s1 == area && e1 - s1 == e0 - s0, "a song render (stems, freeze, Track Receipt) covers the song exactly");
    Song x = launched;
    prepareOfflineLive(x, false);
    bool none = true;
    for (const Clip& c : x.playlist) none = none && c.start >= area;
    expect(none && x.playlist.size() == orig.playlist.size(), "a grid only's clips are left out of every render, even launched ones");
  }

  // ---- the piano roll's place of a pattern in the song; the Tracker's order list ----
  {
    ObjectId verse = 0;  // (the empty song's own first pattern has no clips: find the verse by its name)
    for (const Pattern& p : orig.patterns)
      if (p.name == "Verse") verse = p.id;
    expect(ops::patternSongPosition(grid, verse) == ops::patternSongPosition(orig, verse) + area,
           "a pattern's place in the song is its arrangement clip, not the grid's copy");
    expect(ops::patternKey(grid, verse).root == ops::patternKey(orig, verse).root, "so the piano roll's key is the song's");
    Document d{grid};
    trk::orderInsert(d, 0, verse);
    bool meterKept = false;
    for (const Marker& m : d.song().markers) meterKept = meterKept || (m.isMeter() && m.pos == bar * 4 + area + d.song().patternLength(*d.song().pattern(verse)));
    Song g2 = grid;
    Marker first;
    first.pos = area, first.timeSigNum = 6, first.timeSigDen = 8;
    g2.markers.insert(g2.markers.begin(), first);
    Document d2{g2};
    trk::orderInsert(d2, 0, verse);
    bool startKept = false;
    for (const Marker& m : d2.song().markers) startKept = startKept || (m.isMeter() && m.timeSigNum == 6 && m.pos == area);
    expect(meterKept && startKept, "Tracker: a new first order entry keeps the song's first meter at its start, later ones move");
  }
  return finish();
}
