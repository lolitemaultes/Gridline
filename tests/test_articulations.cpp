// Gridline - articulation maps: a channel names its instrument's articulations and what switches to
// each (a key, a controller, a program), and every note carries the one it plays.
//   - The switch reaches the instrument just before the note, at its sample, only when it changes.
//   - After start, stop and a jump the first note sends it again; no key stays held.
//   - Note effects, transpose and mono leave it alone; a channel without a map sends nothing.
//   - Projects keep the map and the notes; MIDI files get the switches as events.
#include <algorithm>
#include <cmath>
#include <fstream>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "clap/Probe.h"
#include "core/Articulations.h"
#include "core/Document.h"
#include "core/MidiFile.h"
#include "core/Presets.h"
#include "core/Project.h"
#include "core/SfzMap.h"
#include "core/Song.h"
#include "core/TrackerGrid.h"
#include "engine/AudioEngine.h"
#include "engine/Freeze.h"
#include "engine/NoteFxBurn.h"
#include "engine/Program.h"
#include "engine/Render.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/PluginScan.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

using namespace gl;

namespace {
const std::string kSynth = "clap:org.gridline.test.synth";
constexpr int kRate = 48000;

GridlineClapProbe& probe() {
  static GridlineClapProbe* p = [] {
#ifdef _WIN32
    HMODULE m = LoadLibraryA(GRIDLINE_CLAP_TESTPLUG);
    return reinterpret_cast<GridlineClapProbe* (*)()>(reinterpret_cast<void*>(GetProcAddress(m, "gridline_clap_probe")))();
#else
    void* m = dlopen(GRIDLINE_CLAP_TESTPLUG, RTLD_NOW | RTLD_LOCAL);
    return reinterpret_cast<GridlineClapProbe* (*)()>(dlsym(m, "gridline_clap_probe"))();
#endif
  }();
  return *p;
}
void clearLog() {
  probe().notes = {};
  probe().all = {};
  probe().noteChannels = 0;
}
// "+60@0" note on, "-60@100" note off, "c32=56@0" controller, "p5@0" program.
std::string logText(bool offs = true, bool times = true) {
  std::string o;
  const GridlineNoteLog& l = probe().all;
  for (int i = 0; i < l.count; ++i) {
    const auto& e = l.ev[i];
    if (e.key >= 1000 && e.key < 100000) {
      const int cc = (e.key - 1000) / 128;
      if (cc != 32) continue;
    }
    if (!e.on && !offs) continue;
    if (!o.empty()) o += ' ';
    if (e.key >= 100000) o += "p" + std::to_string(e.key - 100000);
    else if (e.key >= 1000) o += "c32=" + std::to_string((e.key - 1000) % 128);
    else o += (e.on ? "+" : "-") + std::to_string(e.key);
    if (times) o += "@" + std::to_string(e.at);
  }
  return o;
}
void is(const std::string& got, const std::string& want, const std::string& name) {
  if (got != want) std::printf("# got  %s\n# want %s\n", got.c_str(), want.c_str());
  expect(got == want, name.c_str());
}

Articulation art(int id, const char* name, ArtSwitch kind, int number, int value = 127) {
  Articulation a;
  a.id = id, a.name = name, a.kind = kind, a.number = number, a.value = value;
  return a;
}
struct N {
  Tick start;
  int pitch, art;
};
// 120 BPM, 96 ticks a beat (24000 frames); notes of 24 ticks.
Song song(const std::vector<Articulation>& map, const std::vector<N>& notes) {
  Document d(makeEmptySong());
  d.setParam(songParam(SongParam::Tempo), 120.0, false);
  const ObjectId pat = d.song().patterns[0].id;
  const ObjectId ch = d.addChannel("strings", kSynth);
  for (const N& n : notes) {
    Note k(n.start, 24, n.pitch, 100);
    k.articulation = n.art;
    d.addNote(pat, ch, k);
  }
  d.addClip(pat, 0, 0);
  Song s = d.song();
  s.channel(ch)->articulations = map;
  return s;
}
Channel& strings(Song& s) { return s.channels.back(); }
const std::vector<Articulation> kKeys = {art(7, "Long", ArtSwitch::Key, 24), art(3, "Spiccato", ArtSwitch::Key, 25)};

struct Player {
  AudioEngine e{kRate};
  ProgramBuilder b;
  explicit Player(const Song& s) {
    b.setSampleRate(kRate);
    e.setThreads(1);
    e.setProgram(b.build(s));
    e.setMode(PlayMode::Song);
    clearLog();
  }
  void run(int frames, int host = 512) {
    std::vector<float> l(static_cast<size_t>(host)), r(static_cast<size_t>(host));
    for (int i = 0; i < frames; i += host) e.process(l.data(), r.data(), host);
  }
};
std::string rendered(const Song& s) {
  clearLog();
  RenderOptions o;
  o.sampleRate = kRate;
  renderSong(s, o);
  return logText();
}

void playback() {
  is(rendered(song(kKeys, {{0, 60, 7}, {48, 62, 7}, {96, 64, 3}, {144, 65, 0}})),
     "+24@0 +60@0 -60@6000 +62@12000 -62@18000 -24@24000 +25@24000 +64@24000 -64@30000 -25@36000 +24@36000 +65@36000 -65@42000",
     "keys: before the note, at its sample, only when they change");
  is(rendered(song({}, {{0, 60, 0}, {96, 64, 3}})), "+60@0 -60@6000 +64@24000 -64@30000", "no map: no switch");
  is(rendered(song({art(1, "A", ArtSwitch::Controller, 32, 20), art(2, "B", ArtSwitch::Controller, 32, 56), art(3, "C", ArtSwitch::Program, 5)},
                   {{0, 60, 1}, {96, 62, 2}, {192, 64, 3}, {240, 65, 3}})),
     "c32=20@0 +60@0 -60@6000 c32=56@24000 +62@24000 -62@30000 p5@48000 +64@48000 -64@54000 +65@60000 -65@66000", "controllers and programs");
  is(rendered(song(kKeys, {{0, 60, 99}})).substr(0, 11), "+24@0 +60@0", "an unknown articulation plays the first");
  rendered(song(kKeys, {{0, 60, 7}, {0, 64, 3}}));
  is(logText(false), "+24@0 +60@0 +25@0 +64@0", "a chord of two articulations: each note after its switch");
  {
    Song s = song(kKeys, {{0, 60, 7}, {96, 64, 3}});
    strings(s).transpose = 5;
    strings(s).mono = true;
    rendered(s);
    is(logText(false), "+24@0 +65@0 +25@24000 +69@24000", "transpose and mono leave the switch alone");
  }
  {
    Song s = song(kKeys, {{0, 60, 7}, {96, 64, 3}});
    s.patterns[0].notes.begin()->second[1].slide = true;
    rendered(s);
    is(logText(false), "+24@0 +60@0", "a slide note sends no switch");
  }
  {
    Song s = song(kKeys, {{0, 60, 7}});
    s.patterns[0].notes.begin()->second[0].color = 3;
    rendered(s);
    expect(probe().noteChannels == 1u << 3, "a coloured note's switch goes to the note's MIDI channel");
  }
  {
    Song s = song(kKeys, {{0, 60, 7}});
    s.patterns[0].notes.begin()->second[0].program = 9;
    rendered(s);
    is(logText(false), "p9@0 +24@0 +60@0", "a note's own program comes first");
    const std::vector<Articulation> programs = {art(1, "A", ArtSwitch::Program, 5)};
    Song t = song(programs, {{0, 60, 1}, {96, 62, 1}, {192, 64, 1}});
    t.patterns[0].notes.begin()->second[1].program = 9;
    rendered(t);
    is(logText(false), "p5@0 +60@0 p9@24000 p5@24000 +62@24000 +64@48000", "... and a program switch goes again after it");
  }
}

void transport() {
  {
    Player p(song(kKeys, {{0, 60, 7}, {48, 62, 7}, {96, 64, 3}, {144, 65, 3}}));
    p.e.play();
    p.run(8000);
    p.e.stop();
    p.run(4000);
    is(logText(true, false), "+24 +60 -60 -24", "stop lets the key go");
    clearLog();
    p.e.play();
    p.run(8000);
    is(logText(false, false), "+24 +60", "play sends the switch again");
    clearLog();
    p.e.setPosition(144);
    p.run(4000);
    is(logText(true, false), "-24 +25 +65", "a jump: the note there gets its own switch");
  }
  {
    Song s = song(kKeys, {{0, 60, 7}, {384 - 48, 64, 3}});
    Player p(s);
    p.e.setLooping(true);
    p.e.play();
    p.run(kRate * 2 + 4000);
    is(logText(false, false), "+24 +60 +25 +64 +24 +60", "a loop");
  }
  {
    Song s = song(kKeys, {{0, 60, 7}, {96, 64, 7}});
    Player p(s);
    p.e.play();
    p.run(8000);
    strings(s).articulations.clear();
    p.e.setProgram(p.b.build(s));
    p.run(4000);
    is(logText(true, false), "+24 +60 -60 -24", "the map removed while playing lets the key go");
    p.run(16000);
    is(logText(false, false), "+24 +60 +64", "and sends no more switches");
  }
  {
    Song s = song(kKeys, {{0, 60, 7}, {96, 64, 7}});
    Player p(s);
    p.e.play();
    p.run(8000);
    strings(s).articulations[0].number = 30;
    p.e.setProgram(p.b.build(s));
    p.run(18000);
    is(logText(true, false), "+24 +60 -60 -24 +30 +64", "a map changed while playing");
  }
  {  // silent for long enough to rest: the switch of the notes nobody hears never reaches the plugin
    Song s = song(kKeys, {{0, 60, 7}, {96 * 6, 62, 3}, {96 * 8, 64, 3}});
    Player p(s);
    p.e.play();
    p.run(8000);
    const auto volume = strings(s).gain;
    strings(s).gain = 0;
    p.e.setProgram(p.b.build(s));
    p.run(24000 * 7 - 8000);
    clearLog();
    strings(s).gain = volume;
    p.e.setProgram(p.b.build(s));
    p.run(24000 * 2);
    is(logText(false, false), "+25 +64", "heard again: the next note's switch is sent");
  }
  {
    Song s = song(kKeys, {{0, 60, 3}, {48, 62, 3}, {96, 64, 3}, {96, 67, 3}});
    strings(s).cutBy = strings(s).cutGroup = 3;
    rendered(s);
    is(logText(false, false), "+25 +60 +25 +62 +25 +64 +67", "a channel that cuts itself: the switch goes again after each cut, once for a chord");
  }
}

void audition() {
  Player p(song(kKeys, {{0, 60, 7}}));
  const ObjectId ch = p.b.build(song(kKeys, {}))->channels.back().id;
  p.e.auditionNote(ch, 62, 0.8f, 1);
  p.run(2000);
  p.e.noteOff(ch, 62);
  p.run(2000);
  is(logText(true, false), "+25 +62 -62 -25", "a note tried in the editor: its switch, let go with it");
  clearLog();
  p.e.noteOn(ch, 62, 0.8f);
  p.run(2000);
  p.e.noteOff(ch, 62);
  p.run(2000);
  is(logText(true, false), "+62 -62", "a key played by hand sends no switch");
}

void resting() {
  uint64_t rested[2] = {};
  for (int k = 0; k < 2; ++k) {
    Song s = song(k ? kKeys : std::vector<Articulation>{}, {{0, 60, 7}, {96 * 30, 60, 7}});
    ProgramBuilder b;
    b.setSampleRate(kRate);
    AudioEngine e(kRate);
    e.setThreads(1);
    auto prog = b.build(s);
    e.setProgram(prog);
    e.setMode(PlayMode::Song);
    e.play();
    std::vector<float> l(512), r(512);
    for (int i = 0; i < kRate * 12; i += 512) e.process(l.data(), r.data(), 512);
    rested[k] = prog->channels.back().rt->restBlocks.load();
  }
  std::printf("# rested blocks: %llu, with a held switch %llu\n", static_cast<unsigned long long>(rested[0]), static_cast<unsigned long long>(rested[1]));
  expect(rested[0] > 0 && rested[1] == rested[0], "a held switch key lets a silent instrument rest");
}

void projects() {
  Song s = song({art(7, "Long", ArtSwitch::Key, 24), art(3, "Pizz", ArtSwitch::Controller, 32, 56)}, {{0, 60, 7}, {96, 64, 3}});
  strings(s).articulations[1].color = 0x123456;
  const std::string file = "articulations_test.gridline";
  Song back;
  expect(saveProject(file, s) && loadProject(file, back), "a project with a map saves and loads");
  expect(back.channels.back().articulations == strings(s).articulations, "the map comes back");
  expect(back.patterns[0].notes == s.patterns[0].notes, "the notes keep their articulations");
  strings(s).articulations[1].number = 123;
  expect(saveProject(file, s) && loadProject(file, back) && back.channels.back().articulations[1].number == 119, "a controller stays below the channel mode messages");
}

void midiFiles() {
  auto text = [](const Song& s) {
    MidiFileData d;
    std::string err, o;
    if (!writeMidiFile("articulations_test.mid", songToMidi(s), &err) || !readMidiFile("articulations_test.mid", d, &err)) return err;
    for (const auto& t : d.tracks) {
      for (const auto& c : t.ctls)
        if (c.controller == 32) o += "c" + std::to_string(c.value) + "@" + std::to_string(c.tick) + " ";
      for (const auto& c : t.programs) o += "p" + std::to_string(c.value) + "@" + std::to_string(c.tick) + " ";
      for (const auto& n : t.notes) o += std::to_string(n.pitch) + "@" + std::to_string(n.start) + "+" + std::to_string(n.length) + " ";
    }
    return o;
  };
  is(text(song(kKeys, {{0, 60, 7}, {48, 62, 7}, {96, 64, 3}})), "24@0+96 60@0+24 62@48+24 25@96+24 64@96+24 ", "MIDI: keys held to the next switch");
  is(text(song({art(1, "A", ArtSwitch::Controller, 32, 20), art(2, "B", ArtSwitch::Program, 5)}, {{0, 60, 1}, {48, 62, 1}, {96, 64, 2}})),
     "c20@0 p5@96 60@0+24 62@48+24 64@96+24 ", "MIDI: controllers and programs");
  is(text(song({}, {{0, 60, 3}})), "60@0+24 ", "MIDI: no map, no switches");
  {
    Song s = song({art(1, "A", ArtSwitch::Program, 5)}, {{0, 60, 1}, {96, 62, 1}, {96, 64, 1}, {192, 65, 1}});
    s.patterns[0].notes.begin()->second[1].program = 9;
    is(text(s), "p5@0 p9@96 p5@96 60@0+24 62@96+24 64@96+24 65@192+24 ", "MIDI: a program switch again after a note's own program");
  }
  {
    Song s = song(kKeys, {{0, 60, 7}, {96, 64, 3}});
    s.patterns[0].notes.begin()->second[0].pressure = {BendPoint(0, 0.25f), BendPoint(20, 1)};
    is(text(s), "24@0+96 60@0+24 25@96+24 64@96+24 ", "MIDI: an MPE track has them too");
    for (const auto& t : songToMidi(s).tracks)
      for (const auto& n : t.notes) expect((n.channel == 0) == (n.pitch < 60), "MIDI: ... on its master channel");
  }
}

void noteFx() {
  Document d(song(kKeys, {{0, 60, 3}, {96, 64, 7}}));
  const ObjectId ch = d.song().channels.back().id;
  d.addNoteFx(ch, "gl.arp");
  const auto out = burnNoteFx(d.song(), ch, d.song().patterns[0].notes.at(ch), 384);
  bool right = !out.empty();
  for (const Note& n : out) right = right && n.articulation == (n.start < 96 ? 3 : 7);
  expect(right, "note effects baked: each note has the articulation it played with");
}

void sampler() {
  std::ofstream("articulations_first.sfz") << "<global> sw_lokey=24 sw_hikey=25 sw_default=24\n<region> sw_last=24 sample=*sine key=60 trigger=first\n"
                                              "<region> sw_last=25 sample=*sine key=62 trigger=first\n";
  Song s = song({}, {{0, 60, 1}, {96, 62, 2}});
  strings(s).plugin = defaultPluginState("gl.multisampler");
  strings(s).plugin.data = "articulations_first.sfz";
  strings(s).articulations = {art(1, "A", ArtSwitch::Key, 24), art(2, "B", ArtSwitch::Key, 25)};
  RenderOptions o;
  o.sampleRate = kRate;
  const AudioBuffer b = renderSong(s, o);
  float first = 0, second = 0;
  for (int i = 0; i < 6000; ++i) first = std::max(first, std::fabs(b.plane(0)[i])), second = std::max(second, std::fabs(b.plane(0)[24000 + i]));
  expect(first > 0.001f && second > 0.001f, "SFZ: a switch key held is no note held (trigger=first)");

  // The second articulation all along: what its notes sound like while the instrument is choked or loaded anew.
  for (const char* file : {"articulations_a.sfz", "articulations_b.sfz"})
    std::ofstream(file) << "<global> sw_lokey=24 sw_hikey=25 sw_default=24\n<region> sw_last=25 sample=*sine\n";
  Song k = song({}, {{0, 60, 2}, {96, 62, 2}, {192, 64, 2}});
  strings(k).plugin = defaultPluginState("gl.multisampler");
  strings(k).plugin.data = "articulations_a.sfz";
  strings(k).articulations = {art(1, "A", ArtSwitch::Key, 24), art(2, "B", ArtSwitch::Key, 25)};
  for (const bool choke : {true, false}) {
    AudioEngine e(kRate);
    ProgramBuilder pb;
    pb.setSampleRate(kRate);
    e.setThreads(1);
    e.setProgram(pb.build(k));
    e.setMode(PlayMode::Song);
    e.setMidiTarget(strings(k).id);
    e.play();
    std::vector<float> L(480), R(480);
    float heard[2] = {};
    for (int i = 0; i < 150; ++i) {
      if (i == 35 && choke) e.endMidiNotes(-1, -1, true);
      if (i == 35 && !choke) {
        strings(k).plugin.data = "articulations_b.sfz";
        e.setProgram(pb.build(k));
      }
      e.process(L.data(), R.data(), 480);
      for (float x : L) heard[i >= 50 ? 1 : 0] = std::max(heard[i >= 50 ? 1 : 0], std::fabs(x));
    }
    expect(heard[0] > 0.001f && heard[1] > 0.001f, choke ? "SFZ: the switch goes again after the host chokes the notes" : "SFZ: ... and after the instrument loads another file");
  }
}

void unloaded() {
  Song s = song(kKeys, {});
  const ObjectId ch = strings(s).id;
  AudioEngine e(kRate);
  ProgramBuilder b;
  b.setSampleRate(kRate);
  b.setUnloaded({ch}, {});
  e.setThreads(1);
  e.setProgram(b.build(s));
  std::vector<float> L(512), R(512);
  clearLog();
  e.auditionNote(ch, 62, 0.8f, 1);
  e.process(L.data(), R.data(), 512);
  is(logText(false, false), "", "a key played on an unloaded instrument waits");
  b.setUnloaded({}, {});
  e.setProgram(b.build(s));
  for (int i = 0; i < 4; ++i) e.process(L.data(), R.data(), 512);
  is(logText(false, false), "+25 +62", "... and starts with its articulation");
}

void clipboards() {
  const arts::Map from = {art(1, "Long", ArtSwitch::Key, 24), art(2, "Short", ArtSwitch::Key, 25)};
  auto carried = [&](const arts::Map& a, const arts::Map& b, int id) {
    Note n(0, 24, 60, 100);
    n.articulation = id;
    std::vector<Note> ns = {n};
    arts::carry(ns, a, b);
    return ns[0].articulation;
  };
  arts::Map renamed = from;
  renamed[1].name = "Spiccato";
  expect(carried(from, renamed, 2) == 2, "an articulation renamed after the copy is kept");
  arts::Map unnamed = {art(1, "", ArtSwitch::Key, 24), art(2, "", ArtSwitch::Key, 25)}, coloured = unnamed;
  coloured[0].color = 0x123456;
  expect(carried(unnamed, coloured, 2) == 2, "entries without names stay apart");

  trk::Grid g;
  g.rows = 16, g.rowTicks = 24;
  trk::Block block;
  block.rows = 1;
  Note n(0, 24, 60, 100);
  n.articulation = 2;
  block.tracks = {{n}};
  block.maps = {from};
  const arts::Map violas = {art(1, "Pizz", ArtSwitch::Key, 30), art(5, "Short", ArtSwitch::Key, 31)};
  const auto ns = block.notesFor(0, violas);
  expect(ns.size() == 1 && ns[0].articulation == 5, "the Tracker's block: pasted into another channel by the name");
  trk::Masks masks;
  std::vector<Note> into;
  std::vector<uint8_t> steps;
  trk::pasteRowsMasked(into, steps, g, 0, 1, ns, block.carried, masks);
  expect(into.size() == 1 && into[0].articulation == 5, "... with the masks on too");

  Song s = song(kKeys, {{0, 60, 3}});
  const freeze::Unit u = freeze::channelUnit(strings(s).id);
  const std::string was = freeze::fingerprint(s, u);
  strings(s).articulations[1].name = "Other", strings(s).articulations[1].color = 0x123456;
  expect(freeze::fingerprint(s, u) == was, "a name or a colour leaves a freeze up to date");
  strings(s).articulations[1].number = 26;
  expect(freeze::fingerprint(s, u) != was, "... another switch does not");
}

void maps() {
  Document d(song(kKeys, {{0, 60, 7}, {48, 62, 3}, {96, 64, 0}}));
  const ObjectId ch = d.song().channels.back().id;
  auto notes = [&]() -> const std::vector<Note>& { return d.song().patterns[0].notes.begin()->second; };
  const Articulation a = arts::fresh(d.song(), ch);
  expect(a.id == 8 && a.kind == ArtSwitch::Key && a.number == 26, "a new entry: a new id, the next key");
  arts::Map m = d.song().channel(ch)->articulations;
  m.erase(m.begin() + 1);
  const Song before = d.song();
  expect(arts::edit(d, ch, "remove articulation", m) && notes()[1].articulation == 0 && notes()[0].articulation == 7,
         "removing an articulation: its notes play the first again");
  expect(arts::fresh(d.song(), ch).id == 8, "ids of notes are not given out again");
  d.undo();
  expect(d.song().channel(ch)->articulations == before.channel(ch)->articulations && notes()[1].articulation == 3, "in one undo step");

  std::vector<Note> ns = notes();
  arts::carry(ns, kKeys, {art(1, "Pizz", ArtSwitch::Key, 0), art(2, "Spiccato", ArtSwitch::Key, 9)});
  expect(ns[0].articulation == 0 && ns[1].articulation == 2 && ns[2].articulation == 0, "notes copied to another map go by the name");
  arts::carry(ns, kKeys, {});
  expect(ns[1].articulation == 0, "notes copied to a channel without a map");

  const std::string root = "articulations_presets";
  arts::Map back;
  expect(arts::saveMap(root, kKeys, "Test/Strings"), "a map is saved by name");
  const auto list = listArticulationMaps(root);
  expect(list.size() == 1 && list[0].name == "Strings" && arts::loadMap(list[0].file, back) && back == kKeys, "listed and read back");
  expect(!arts::loadMap("articulations_test.gridline", back), "another file is not a map");
  const arts::Map on = arts::adopt({art(1, "Spiccato", ArtSwitch::Key, 1), art(2, "Pizz", ArtSwitch::Key, 2)}, kKeys);
  expect(on[0].id == 3 && on[0].number == 1 && on[1].id == 8, "a loaded map: names the channel has keep their notes");

  expect(arts::switchTaken({art(1, "A", ArtSwitch::Key, 1), art(2, "B", ArtSwitch::Key, 1)}, 0) && !arts::switchTaken(kKeys, 0), "two entries with one switch");
  is(arts::switchText(kKeys[0]) + ", " + arts::switchText(art(1, "", ArtSwitch::Controller, 32, 56)), "Key C1 (24), CC 32 = 56", "switches as text");

  sfz::Instrument ins;
  sfz::loadText("<global> sw_lokey=24 sw_hikey=26 sw_default=25\n<group> sw_last=24 sw_label=Long\n<region> sample=*sine\n"
                "<group> sw_last=25 sw_label=Pizz\n<region> sample=*sine\n<group> sw_last=26\n<region> sample=*sine\n", "x.sfz", ins);
  std::string got;
  for (const auto& x : arts::fromSfz(ins)) got += x.name + "=" + std::to_string(x.number) + " ";
  is(got, "Pizz=25 Long=24 Key D1 (26)=26 ", "the map of an SFZ instrument, its default first");
  sfz::Instrument plain;
  sfz::loadText("<region> sample=*sine\n", "x.sfz", plain);
  expect(arts::fromSfz(plain).empty(), "an SFZ without keyswitches has none");
}
}  // namespace

int main() {
  gl::test::hermeticTestEnv("articulations");
  host::registerScanResult(host::findFormat("clap")->scanInProcess(GRIDLINE_CLAP_TESTPLUG));
  playback();
  transport();
  audition();
  resting();
  projects();
  noteFx();
  sampler();
  unloaded();
  clipboards();
  midiFiles();
  maps();
  return finish();
}
