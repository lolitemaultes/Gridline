// Gridline — K-685 (GitHub #109, #110): a channel's MIDI controllers: when and in what order they reach the instrument
// (starts, jumps, loop wraps, changes on a note's sample, any block size), where they rest, layers, instruments that load
// later, note effects beside them, taking them out again, MIDI import and export, and the assistant.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#include "../Check.h"
#include "core/Document.h"
#include "core/I18n.h"
#include "core/Mcp.h"
#include "core/MidiFile.h"
#include "core/MidiImport.h"
#include "core/Params.h"
#include "core/PatternAutomation.h"
#include "core/Project.h"
#include "core/ProjectScript.h"
#include "engine/AudioEngine.h"
#include "engine/Freeze.h"
#include "engine/Program.h"
#include "engine/Render.h"

using namespace gl;

namespace {

constexpr double kSpt = 44100.0 * 60.0 / (140.0 * 96.0);  // samples per tick at the default tempo

AutoPoint held(Tick pos, float value) {
  AutoPoint p;
  p.pos = pos, p.value = value, p.shape = AutoShape::Hold;
  return p;
}

struct Msg {
  long block;  // the first sample of the call it came in
  uint8_t s, a, b;
};

// A MIDI Out channel with a pattern: what it sends is what any instrument in its place hears.
struct Rig {
  Document d{makeEmptySong()};
  ObjectId ch = d.addChannel("strings", "gl.midiout");
  ObjectId pat = d.song().patterns[0].id;
  ProgramBuilder b;
  AudioEngine eng{44100};
  long at = 0;
  void cc(ObjectId c, int n, float rest = -1) {
    d.editChannel(c, "cc", [&](Channel& x) { ensureChannelCc(x, n, rest); });
  }
  void lane(ObjectId c, int n, std::vector<AutoPoint> pts) {
    d.editPattern(pat, "lane", [&](Pattern& p) { setPatternLane(p, c, channelCcParam(c, n).index, std::move(pts)); });
  }
  void load() { eng.setProgram(b.build(d.song())); }
  void start(bool loop) {
    load();
    eng.setMode(PlayMode::Pattern);
    eng.setPattern(pat);
    eng.setLooping(loop);
  }
  // The messages of the next `frames`, in the order they were sent.
  std::vector<Msg> run(long frames, int block, ObjectId of = kNoId) {
    auto rt = b.channelRuntime(of == kNoId ? ch : of);
    std::vector<float> L(static_cast<size_t>(block)), R(static_cast<size_t>(block));
    std::vector<Msg> out;
    for (long pos = 0; pos < frames; pos += block, at += block) {
      eng.process(L.data(), R.data(), block);
      MidiOutRing::Msg m{};
      while (rt->midiOut.pop(m)) out.push_back({at, m.s, m.a, m.b});
    }
    return out;
  }
};

long firstOf(const std::vector<Msg>& v, int kind, int a, int b = -1, size_t from = 0) {
  for (size_t i = from; i < v.size(); ++i)
    if ((v[i].s & 0xF0) == kind && v[i].a == a && (b < 0 || v[i].b == b)) return static_cast<long>(i);
  return -1;
}
int countCc(const std::vector<Msg>& v) { return static_cast<int>(std::count_if(v.begin(), v.end(), [](const Msg& m) { return (m.s & 0xF0) == 0xB0; })); }

void timing() {
  for (int block : {16, 64, 100, 441, 512}) {
    Rig r;
    r.cc(r.ch, 1, 10);
    r.lane(r.ch, 1, {held(0, 0), held(50, 1)});
    r.d.addNote(r.pat, r.ch, {0, 24, 60, 100});
    r.d.addNote(r.pat, r.ch, {50, 24, 62, 100});  // on the change's own sample
    r.start(false);
    r.run(37, 37);  // the start falls between two control blocks
    r.eng.play();
    const auto v = r.run(static_cast<long>(90 * kSpt), block);
    const std::string n = " (blocks of " + std::to_string(block) + ")";
    const long zero = firstOf(v, 0xB0, 1, 0), first = firstOf(v, 0x90, 60), full = firstOf(v, 0xB0, 1, 127), second = firstOf(v, 0x90, 62);
    expect(zero >= 0 && first >= 0 && zero < first, ("a start between two control blocks: the controller comes before the first note" + n).c_str());
    expect(full >= 0 && second >= 0 && full < second && full > first, ("a change on a note's sample comes before that note" + n).c_str());
  }
  Rig r;
  r.cc(r.ch, 1);
  r.lane(r.ch, 1, {held(0, 0), held(100, 1)});
  r.d.addNote(r.pat, r.ch, {0, 24, 60, 100});
  r.start(true);
  r.eng.play();
  const Tick len = r.d.song().patternContentLength(r.d.song().patterns[0]);
  const auto v = r.run(static_cast<long>(static_cast<double>(len) * kSpt * 3.2), 64);
  int passes = 0;
  bool good = true;
  uint8_t value = 255;
  for (const Msg& m : v) {
    if ((m.s & 0xF0) == 0xB0 && m.a == 1) value = m.b;
    if ((m.s & 0xF0) == 0x90 && m.a == 60) ++passes, good = good && value == 0;
  }
  expect(passes == 4 && good, "a loop's wrap: the first value is there before the first note of every pass");
}

void rests() {
  Rig r;
  r.cc(r.ch, 1), r.cc(r.ch, 11);
  expect(r.d.song().channel(r.ch)->midiCc == std::vector<ChannelCc>{{1, 0}, {11, 127}}, "modulation rests at 0 and expression at 127");
  r.lane(r.ch, 11, {held(0, 0.1f)});
  r.start(false);
  r.eng.play();
  r.run(4096, 64);
  r.eng.stop();
  const auto v = r.run(1024, 64);
  expect(firstOf(v, 0xB0, 11, 127) >= 0 && v.back().b == 127, "Stop: expression rests at the channel's own value, not at the quiet passage's");
  r.eng.play();
  r.run(4096, 64);
  r.lane(r.ch, 11, {});
  r.load();
  const auto gone = r.run(1024, 64);
  expect(firstOf(gone, 0xB0, 11, 127) >= 0 && countCc(gone) == 1, "a lane taken out while it plays: the controller goes back to rest once");
  expect(countCc(r.run(4096, 64)) == 0, "and is then left alone");
}

void layersAndLoading() {
  Rig r;
  const ObjectId layer = r.d.addChannel("layer", "gl.synth"), second = r.d.addChannel("second", "gl.midiout");
  r.d.editChannel(layer, "layer", [&](Channel& c) { c.layer = {r.ch, second}; });
  r.cc(layer, 11), r.cc(second, 11);
  r.lane(layer, 11, {held(0, 0.5f)});
  r.lane(second, 11, {held(0, 1.0f)});
  r.d.addNote(r.pat, layer, {0, 24, 60, 100});
  r.start(false);
  r.eng.play();
  const auto a = r.run(2048, 64);
  expect(firstOf(a, 0xB0, 11, 64) >= 0 && firstOf(a, 0xB0, 11, 64) < firstOf(a, 0x90, 60), "a layer's controller reaches the channels it plays, before the note");
  Rig q;
  q.d = Document{r.d.song()};
  q.ch = second;
  q.start(false);
  q.eng.play();
  const auto b = q.run(2048, 64);
  expect(firstOf(b, 0xB0, 11, 127) >= 0 && firstOf(b, 0xB0, 11, 64) < 0, "a channel's own lane comes before its layer's");

  Rig h;
  h.cc(h.ch, 11);
  h.lane(h.ch, 11, {held(0, 0.5f)});
  h.b.setUnloaded({h.ch}, {});
  h.start(false);
  h.eng.play();
  h.run(4096, 64);
  h.b.setUnloaded({}, {});
  h.load();
  const auto c = h.run(1024, 64);
  expect(firstOf(c, 0xB0, 11, 64) >= 0, "an instrument that loads while the song plays gets the controllers then");

  Rig m;
  m.cc(m.ch, 11);
  m.lane(m.ch, 11, {held(0, 0.25f), held(2400, 0.75f)});
  m.d.addNote(m.pat, m.ch, {0, 24, 60, 100});
  m.d.addNote(m.pat, m.ch, {2496, 24, 60, 100});
  m.d.editChannel(m.ch, "mute", [](Channel& x) { x.muted = true; });
  m.start(false);
  m.eng.play();
  const auto quiet = m.run(static_cast<long>(2450 * kSpt), 64);
  expect(firstOf(quiet, 0xB0, 11, 32) >= 0 && firstOf(quiet, 0xB0, 11, 95) >= 0, "a muted channel, at rest for a long time, still follows the lane: its instrument is right when it comes back");
}

// A sampler whose level follows CC 11: the render's sound, in any block size, is the playback's.
void sound() {
  const std::filesystem::path file = std::filesystem::temp_directory_path() / "gridline_test_k685.sfz";
  std::ofstream(file) << "<region> sample=*sine amp_veltrack=0 amplitude=1 amplitude_oncc11=99\n";
  Rig r;
  r.d.setChannelPlugin(r.ch, "gl.multisampler");
  r.d.editChannel(r.ch, "file", [&](Channel& c) { c.plugin.data = file.string(); });
  r.d.addNote(r.pat, r.ch, {0, 300, 60, 100});
  r.cc(r.ch, 11);
  auto render = [&](const Song& x, int block) {
    RenderOptions o;
    o.blockSize = block;
    o.patternMode = true, o.pattern = r.pat;
    return renderSong(x, o);
  };
  auto same = [](const AudioBuffer& a, const AudioBuffer& b) {
    bool eq = a.frames == b.frames && a.frames > 0;
    for (size_t i = 0; eq && i < a.frames; ++i) eq = a.at(0, i) == b.at(0, i) && a.at(1, i) == b.at(1, i);
    return eq;
  };
  auto level = [](const AudioBuffer& a, double from, double to) {
    float p = 0;
    for (size_t i = static_cast<size_t>(from * kSpt); i < std::min(a.frames, static_cast<size_t>(to * kSpt)); ++i) p = std::max(p, std::fabs(a.at(0, i)));
    return p;
  };
  r.lane(r.ch, 11, {held(0, 0.05f), held(150, 1)});
  const AudioBuffer a = render(r.d.song(), 512), b = render(r.d.song(), 100);
  expect(level(a, 200, 280) > 8 * level(a, 20, 120) && level(a, 20, 120) > 0, "a sampler that follows expression gets louder with the lane");
  expect(same(a, b), "a render sounds the same in every block size");
  AudioEngine eng(44100);
  ProgramBuilder pb;
  eng.setFixedBlock(64);
  eng.setProgram(pb.build(r.d.song()));
  eng.setMode(PlayMode::Pattern), eng.setPattern(r.pat), eng.setLooping(false);
  eng.play();
  AudioBuffer live(2, a.frames);
  for (size_t at = 0; at + 64 <= a.frames; at += 64) eng.process(live.data.data() + at, live.data.data() + live.frames + at, 64);
  bool eq = true;
  for (size_t i = 0; i < static_cast<size_t>(280 * kSpt); ++i) eq = eq && live.at(0, i) == a.at(0, i);
  expect(eq, "and the same as the playback");

  // Frozen, the render has the controller, a layer's too.
  for (const bool layered : {false, true}) {
    Song f = r.d.song();
    ObjectId from = r.ch;
    if (layered) {
      Channel l;
      l.id = from = f.allocateId(), l.name = "layer", l.layer = {r.ch}, l.midiCc = {{11, 127}};
      f.channels.push_back(l);
      Pattern& p = f.patterns[0];
      p.notes[from] = p.notes[r.ch], p.notes.erase(r.ch);
      const auto points = findPatternLane(p, r.ch, channelCcParam(r.ch, 11).index)->points;
      setPatternLane(p, r.ch, channelCcParam(r.ch, 11).index, {});
      setPatternLane(p, from, channelCcParam(from, 11).index, points);
    }
    Clip c;
    c.id = f.allocateId(), c.pattern = r.pat, c.start = 0, c.length = 384;
    f.playlist = {c};
    RenderOptions o;
    const AudioBuffer plain = renderSong(f, o);
    const std::string dir = (std::filesystem::temp_directory_path() / "gridline_test_k685_frozen").string();
    FreezeRecord rec;
    std::string err;
    const bool done = freeze::render(f, freeze::channelUnit(r.ch), 44100, dir, rec, &err) && freeze::setRecord(f, freeze::channelUnit(r.ch), rec);
    const Song view = freeze::exportView(f, o.frozen);
    const AudioBuffer frozen = renderSong(view, o);
    float worst = plain.frames == frozen.frames ? 0.f : 1.f;
    for (size_t i = 0; i < std::min(plain.frames, frozen.frames); ++i) worst = std::max(worst, std::fabs(plain.at(0, i) - frozen.at(0, i)));
    expect(done && !o.frozen.empty() && level(plain, 200, 280) > 8 * level(plain, 20, 120) && worst < 1e-6f,
           (std::string("frozen, a channel sounds as with its ") + (layered ? "layer's" : "own") + " controller lane " + err + std::to_string(worst)).c_str());
    std::filesystem::remove_all(dir);
    Song other = f;
    Channel n;
    n.id = other.allocateId(), n.name = "other";
    other.channels.push_back(n);
    const std::string was = freeze::fingerprint(other, freeze::channelUnit(r.ch));
    other.channels.back().midiCc = {{1, 5}};
    const bool still = freeze::fingerprint(other, freeze::channelUnit(r.ch)) == was;
    other.channel(from)->midiCc = {{11, 3}};
    expect(still && freeze::fingerprint(other, freeze::channelUnit(r.ch)) != was, "frozen: another channel's controllers leave it up to date, its own do not");
  }
  std::filesystem::remove(file);
}

void beside() {
  Rig r;
  r.cc(r.ch, 11);
  r.lane(r.ch, 11, {held(0, 0.5f)});
  const uint32_t index = channelCcParam(r.ch, 11).index;
  const Song before = r.d.song();
  auto kept = [&] { return findPatternLane(r.d.song().patterns[0], r.ch, index) != nullptr; };
  r.d.addNoteFx(r.ch, "gl.arp");
  r.d.addNoteFx(r.ch, "gl.chord", 0);
  r.d.moveNoteFx(r.ch, 0, 1);
  r.d.removeNoteFx(r.ch, 0);
  expect(kept() && paramDisplayName(r.d.song(), {r.ch, index}).find("Expression (CC 11)") != std::string::npos, "note effects put in, moved and taken out leave the controller's lane alone");

  Song s = before;
  expect(!dropUnusedChannelCc(s, {r.ch, index}), "a controller with a lane stays");
  setPatternLane(s.patterns[0], r.ch, index, {});
  expect(dropUnusedChannelCc(s, {r.ch, index}) && s.channel(r.ch)->midiCc.empty(), "without one it goes, and the channel is as before");
  expect(projectToText(s).find("midiCc") == std::string::npos, "nothing of it is saved");
}

void files() {
  // Two MIDI channels in one track: the controllers of the one it plays on.
  MidiFileData m;
  m.division = 96;
  m.format = 1;
  MidiTrack t, u;
  t.name = "Strings", t.channel = 0;
  for (int k = 0; k < 2; ++k) {
    MidiNote n;
    n.start = 96 * k, n.length = 90, n.pitch = 60, n.velocity = 100, n.channel = 0;
    t.notes.push_back(n);
  }
  t.ctls = {{0, 11, 40, 0}, {0, 11, 5, 3}, {96, 11, 80, 0}};
  u = t;
  u.name = "Second", u.ctls.clear();
  m.tracks = {t, u};
  Song s = makeEmptySong();
  s.channels.clear(), s.patterns.clear();
  MidiImportOptions o;
  o.sendControllers = true;
  const MidiImportResult r = importMidiIntoSong(s, m, "song", o);
  const Pattern* p = s.pattern(r.pattern);
  const PatternAutomation* lane = p && !r.channels.empty() ? findPatternLane(*p, r.channels[0], channelCcParam(r.channels[0], 11).index) : nullptr;
  expect(lane && lane->points.size() == 2 && std::fabs(lane->points[0].value * 127 - 40) < 0.01, "import: another MIDI channel's controllers stay out of the lane");

  // A player's MPE track: the first channel's expression belongs to all its notes, the others' to theirs.
  MidiFileData e2 = m;
  MidiTrack z = u;
  z.name = "Expressive";
  for (size_t k = 0; k < z.notes.size(); ++k) z.notes[k].channel = static_cast<int>(k) + 1, z.notes[k].start = 0, z.notes[k].pitch += static_cast<int>(k);
  z.ctls = {{0, 101, 0, 0}, {0, 100, 6, 0}, {0, 6, 15, 0}, {0, 11, 70, 0}, {48, 11, 3, 1}, {96, 11, 90, 0}};
  e2.tracks = {z};
  Song w = makeEmptySong();
  w.channels.clear(), w.patterns.clear();
  const MidiImportResult rz = importMidiIntoSong(w, e2, "song", o);
  const PatternAutomation* zone = !rz.channels.empty() && w.pattern(rz.pattern) ? findPatternLane(*w.pattern(rz.pattern), rz.channels[0], channelCcParam(rz.channels[0], 11).index) : nullptr;
  expect(rz.channels.size() == 1 && zone && zone->points.size() == 2 && std::fabs(zone->points[1].value * 127 - 90) < 0.01, "import: an MPE track's expression comes from its first MIDI channel alone");

  // Export: a clip that begins inside its pattern sends the value it begins with; the channel's own volume is CC 7 alone.
  Rig x;
  x.cc(x.ch, 11), x.cc(x.ch, 7);
  x.lane(x.ch, 11, {held(0, 0.25f), held(300, 1)});
  x.lane(x.ch, 7, {held(0, 0.5f), held(110, 0.25f)});
  x.d.addNote(x.pat, x.ch, {100, 24, 60, 100});
  const ObjectId other = x.d.addPattern("other");
  x.d.editPattern(other, "volume", [&](Pattern& q) { setPatternLane(q, x.ch, static_cast<uint32_t>(ChannelParam::Volume), {held(0, 1)}); });
  Song e = x.d.song();
  Clip c;
  c.id = e.allocateId(), c.pattern = x.pat, c.start = 0, c.offset = 96, c.length = 96;
  e.playlist = {c};
  const MidiFileData f = songToMidi(e);
  int at = -1, value = -1, sevens = 0;
  for (const auto& tr : f.tracks)
    for (const auto& k : tr.ctls) {
      if (k.controller == 11 && at < 0) at = static_cast<int>(k.tick), value = k.value;
      sevens += k.controller == 7 && k.value == 32;
    }
  expect(at == 0 && value == 32, "export: a clip that begins inside its pattern writes the value it begins with");
  expect(sevens == 0, "export: MIDI volume is left out where the channel's own volume moves in another pattern");
}

void assistant() {
  Document d(makeEmptySong());
  d.addChannel("strings", "gl.synth");
  script::SimpleProjectHost host{d};
  mcp::Environment env{d, host};
  auto call = [&](const char* tool, const char* args) {
    Json a;
    mcp::parse(args, a);
    const mcp::Tool* t = mcp::findTool(tool);
    return t ? t->run(env, a) : mcp::ToolResult{};
  };
  auto bad = [&](const char* args, const char* words) {
    const mcp::ToolResult r = call("patch", args);
    return r.error.find(words) != std::string::npos && d.song().channels.back().midiCc.empty();
  };
  expect(bad(R"({"path":"channel/1","set":{"midiCc":[{"cc":64,"value":1}]}})", "Sustain pedal"), "assistant: CC 64 is refused and names the sustain pedal");
  expect(bad(R"({"path":"channel/1","set":{"midiCc":[{"cc":130,"value":1}]}})", "1 to 119"), "assistant: a number that isn't one is refused");
  expect(bad(R"({"path":"channel/1","set":{"midiCc":[{"cc":11,"value":300}]}})", "0 to 127"), "assistant: a value out of range is refused");
  expect(call("get_parameters", R"({"channel":1})").error.empty(), "assistant: the list answers");
  expect(call("patch", R"({"path":"channel/1","set":{"midiCc":[{"cc":11,"value":90}]}})").error.empty() && d.song().channels.back().midiCc == std::vector<ChannelCc>{{11, 90}},
         "assistant: a controller is added");
  expect(call("set_parameter", R"({"channel":1,"param":"cc11","value":50})").error.empty() && d.song().channels.back().midiCc == std::vector<ChannelCc>{{11, 50}},
         "assistant: and set by its name");
  expect(call("set_parameter", R"({"channel":1,"param":"cc12","value":50})").error.find("midiCc") != std::string::npos, "assistant: one that isn't there says how to add it");
}

// A song that a test build saved with the first version of this import: a MIDI Out channel plays the instrument.
void firstVersion(const char* path) {
  Song s;
  std::string err;
  expect(loadProject(path, s, &err) && s.channels.size() == 2 && s.channels[1].plugin.type == "gl.midiout" && s.channels[1].midiCc.empty(), "a song of the first version opens as it was");
  if (s.channels.size() != 2) return;
  ProgramBuilder b;
  AudioEngine eng(44100);
  eng.setProgram(b.build(s));
  eng.setMode(PlayMode::Song);
  eng.play();
  auto rt = b.channelRuntime(s.channels[1].id);
  std::vector<float> L(64), R(64);
  float loud = 0;
  int ccs = 0;
  for (int k = 0; k < 1500; ++k) {
    eng.process(L.data(), R.data(), 64);
    for (float v : L) loud = std::max(loud, std::fabs(v));
    MidiOutRing::Msg m{};
    while (rt->midiOut.pop(m)) ccs += (m.s & 0xF0) == 0xB0 && (m.a == 1 || m.a == 11);
  }
  expect(loud > 0.01f && ccs >= 4, "and plays, with its controllers");
}

// One thread plays while another swaps the Program, over and over: lanes drawn anew, controllers added and taken out, the
// position moved. Written for the thread sanitizer; in every build the messages stay whole and the last drawing wins.
void swapsWhilePlaying() {
  auto at = [](Tick pos, int cc) { return held(pos, static_cast<float>(cc) / 127.0f); };
  Rig r;
  r.cc(r.ch, 1);
  r.lane(r.ch, 1, {at(0, 10)});
  r.start(true);
  r.eng.play();
  std::atomic<bool> stop{false};
  std::atomic<long> blocks{0};
  std::thread audio([&] {
    std::vector<float> L(512), R(512);
    const int sizes[] = {64, 512, 17, 256};
    for (size_t k = 0; !stop.load(); ++k) {
      r.eng.process(L.data(), R.data(), sizes[k % 4]);
      blocks.fetch_add(1);
    }
  });
  auto rt = r.b.channelRuntime(r.ch);
  int ccs = 0, bad = 0, swaps = 0;
  auto drain = [&] {
    MidiOutRing::Msg m{};
    while (rt->midiOut.pop(m))
      if ((m.s & 0xF0) == 0xB0) {
        const bool value = m.a == 1 ? m.b == 0 || (m.b >= 10 && m.b < 110) : m.a == 20 ? m.b == 0 || m.b == 77 : m.a >= 120;
        ++ccs, bad += !value;
      }
  };
  for (int k = 0; k < 400; ++k) {
    r.lane(r.ch, 1, {at(0, 10 + k % 100), at(24, 10 + (k * 7) % 100)});
    if (k % 8 == 0) r.cc(r.ch, 20), r.lane(r.ch, 20, {at(0, 77)});
    if (k % 8 == 4) {
      r.lane(r.ch, 20, {});
      r.d.editChannel(r.ch, "cc", [](Channel& c) { c.midiCc.erase(std::remove_if(c.midiCc.begin(), c.midiCc.end(), [](const auto& x) { return x.cc == 20; }), c.midiCc.end()); });
    }
    r.load();
    if (k % 5 == 0) r.eng.setPosition(static_cast<Tick>(k % 96));
    const long from = blocks.load();
    while (blocks.load() < from + k % 3) std::this_thread::yield();  // some Programs are never played
    drain();
    ++swaps;
  }
  stop = true;
  audio.join();
  drain();
  r.lane(r.ch, 1, {at(0, 119)});
  r.load();
  int last = -1;
  for (const Msg& m : r.run(8192, 256))
    if (m.s == 0xB0 && m.a == 1) last = m.b;
  expect(swaps == 400 && ccs > 200 && bad == 0, "swapped while it plays: every controller message is one that was drawn");
  expect(last == 119, "and what was drawn last is what the instrument has");
}

}  // namespace

int main(int argc, char** argv) {
  timing();
  rests();
  layersAndLoading();
  sound();
  beside();
  files();
  assistant();
  swapsWhilePlaying();
  firstVersion(argc > 1 ? argv[1] : "tests/fixtures/k685_first_version.gridline.json");
  return finish();
}
