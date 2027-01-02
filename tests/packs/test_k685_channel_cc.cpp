// Gridline — K-685 (GitHub #109, #110): a channel's MIDI controllers: when and in what order they reach the instrument
// (starts, jumps, loop wraps, changes on a note's sample, any block size), where they rest, layers, instruments that load
// later, note effects beside them, taking them out again, MIDI import and export, and the assistant.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#include "../Check.h"
#include "core/Document.h"
#include "core/I18n.h"
#include "core/Lfo.h"
#include "core/PluginParams.h"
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

// GitHub #112: the value the instrument has when a note starts, or when playback ends.
void moments() {
  const std::filesystem::path file = std::filesystem::temp_directory_path() / "gridline_test_k685_tail.sfz";
  std::ofstream(file) << "<region> sample=*sine amp_veltrack=0 amplitude=1 amplitude_oncc11=99 ampeg_release=2\n";
  {
    Rig r;
    r.d.setChannelPlugin(r.ch, "gl.multisampler");
    r.d.editChannel(r.ch, "file", [&](Channel& c) { c.plugin.data = file.string(); });
    r.cc(r.ch, 11);
    r.lane(r.ch, 11, {held(0, 0.05f)});
    r.d.addNote(r.pat, r.ch, {0, 380, 60, 100});
    r.start(false);
    r.eng.play();
    auto loudest = [&](long frames) {
      std::vector<float> L(64), R(64);
      float m = 0;
      for (long at = 0; at < frames; at += 64) {
        r.eng.process(L.data(), R.data(), 64);
        for (float v : L) m = std::max(m, std::fabs(v));
      }
      return m;
    };
    loudest(20000);
    const float playing = loudest(4096);
    r.eng.stop();
    const float tail = loudest(8192);
    expect(playing > 1e-4f && tail < 1.2f * playing && tail > 0.2f * playing, ("Stop: what still sounds keeps its expression (" + std::to_string(playing) + ", " + std::to_string(tail) + ")").c_str());
    r.eng.noteOn(r.ch, 72, 1.0f);
    expect(loudest(8192) > 5 * playing, "and a key pressed then plays at the channel's own value");

    Song s = r.d.song();
    Clip c;
    c.id = s.allocateId(), c.pattern = r.pat, c.start = 0, c.length = 96;
    s.playlist = {c};
    RenderOptions o;
    o.tail = 96;
    const AudioBuffer a = renderSong(s, o);
    const size_t end = static_cast<size_t>(96 * kSpt);
    float in = 0, out = 0;
    for (size_t i = end / 2; i < a.frames; ++i) (i < end ? in : out) = std::max(i < end ? in : out, std::fabs(a.at(0, i)));
    expect(in > 1e-4f && out < 1.2f * in, ("an export's tail keeps its expression (" + std::to_string(in) + ", " + std::to_string(out) + ")").c_str());
  }
  {  // silent because of its controller, not because it has ended
    const std::filesystem::path zero = std::filesystem::temp_directory_path() / "gridline_test_k685_zero.sfz";
    std::ofstream(zero) << "<region> sample=*sine amp_veltrack=0 amplitude=0 amplitude_oncc11=100 ampeg_release=2\n";
    Rig r;
    r.d.setChannelPlugin(r.ch, "gl.multisampler");
    r.d.editChannel(r.ch, "file", [&](Channel& c) { c.plugin.data = zero.string(); });
    r.cc(r.ch, 11);
    r.lane(r.ch, 11, {held(0, 0)});
    r.d.addNote(r.pat, r.ch, {0, 380, 60, 100});
    r.start(false);
    r.eng.play();
    r.run(20000, 64);
    r.eng.stop();
    std::vector<float> L(64), R(64);
    float m = 0;
    for (int k = 0; k < 300; ++k) {
      r.eng.process(L.data(), R.data(), 64);
      for (float v : L) m = std::max(m, std::fabs(v));
    }
    expect(m < 0.02f, ("Stop: a tail at zero expression does not burst out (" + std::to_string(m) + ")").c_str());
    std::filesystem::remove(zero);
  }
  {  // stopped, a linked knob turned and turned back while the tail sounds
    Rig r;
    r.d.setChannelPlugin(r.ch, "gl.multisampler");
    r.d.editChannel(r.ch, "file", [&](Channel& c) { c.plugin.data = file.string(); });
    r.cc(r.ch, 11, 20);
    ControllerLink k;
    k.owner = r.ch, k.index = channelCcParam(r.ch, 11).index;
    r.d.editSong("link", [&](Song& s) { s.links.push_back(k); });
    r.d.addNote(r.pat, r.ch, {0, 380, 60, 100});
    r.start(false);
    r.eng.play();
    std::vector<float> L(64), R(64);
    float playing = 0;
    for (int b = 0; b < 300; ++b) {
      r.eng.process(L.data(), R.data(), 64);
      for (float v : L) playing = b < 100 ? 0 : std::max(playing, std::fabs(v));
    }
    expect(playing > 0 && playing < 0.3f, ("no lane, a knob alone: a file that loads after the start gets its value too (" + std::to_string(playing) + ")").c_str());
    r.eng.stop();
    auto knob = [&](float value) {
      r.d.editChannel(r.ch, "knob", [&](Channel& c) { c.midiCc[0].value = value; });
      r.load();
      float m = 0;
      for (int b = 0; b < 60; ++b) {
        r.eng.process(L.data(), R.data(), 64);
        for (float v : L) m = b < 30 ? 0 : std::max(m, std::fabs(v));
      }
      return m;
    };
    const float low = knob(20), high = knob(120), again = knob(20);
    expect(low > 0 && high > 3 * low && again < 1.2f * low, ("Stop: a knob turned back is followed back (" + std::to_string(low) + ", " + std::to_string(high) + ", " + std::to_string(again) + ")").c_str());
    std::vector<ProgramBuilder::ParamWrite> w;
    Song s = r.d.song();
    s.channel(r.ch)->midiCc[0].value = 77;
    expect(!r.b.patchParams(s, {channelCcParam(r.ch, 11)}, w), "a controller that a knob is linked to is sent: a new Program");
    Song bare = s;
    bare.links.clear();
    expect(freeze::fingerprint(s, freeze::channelUnit(r.ch)) != freeze::fingerprint(bare, freeze::channelUnit(r.ch)), "frozen: linking a knob to a controller puts it out of date");
  }
  for (const bool through : {false, true}) {  // stopped, a key while the tail sounds: at the keyboard, or through a channel that plays this one
    Rig r;
    r.d.setChannelPlugin(r.ch, "gl.multisampler");
    r.d.editChannel(r.ch, "file", [&](Channel& c) { c.plugin.data = file.string(), c.midiInPort = 5; });
    r.cc(r.ch, 11);
    r.lane(r.ch, 11, {held(0, 0.05f)});
    const ObjectId out = r.d.addChannel("out", "gl.midiout");
    r.d.setParam(channelPluginParam(out, pp::MoPort), 5, false);
    r.d.addNote(r.pat, r.ch, {0, 380, 60, 100});
    r.start(false);
    r.eng.play();
    r.run(20000, 64);
    r.eng.stop();
    r.run(128 - 20000 % 64, 32);
    while (r.at % 64 != 32) r.run(32, 32);
    r.eng.noteOn(through ? out : r.ch, 84, 1.0f);
    std::vector<float> L(32), R(32);
    r.eng.process(L.data(), R.data(), 32);
    float m = 0;
    for (float v : L) m = std::max(m, std::fabs(v));
    if (through)
      for (int k = 0; k < 20; ++k) {
        r.eng.process(L.data(), R.data(), 32);
        for (float v : L) m = std::max(m, std::fabs(v));
      }
    expect(m > 0.3f, (std::string("Stop: a key pressed ") + (through ? "on a channel that plays this one" : "between two control blocks") + " starts at the usual value (" + std::to_string(m) + ")").c_str());
  }
  {  // stopped, a wheel moved by hand before the key
    Rig r;
    r.d.setChannelPlugin(r.ch, "gl.multisampler");
    r.d.editChannel(r.ch, "file", [&](Channel& c) { c.plugin.data = file.string(); });
    r.cc(r.ch, 11);
    r.lane(r.ch, 11, {held(0, 0.05f)});
    r.d.addNote(r.pat, r.ch, {0, 380, 60, 100});
    r.start(false);
    r.eng.play();
    r.run(20000, 64);
    r.eng.stop();
    r.run(256, 64);
    r.b.channelRuntime(r.ch)->gen->midi(0xB0, 11, 30, 0);
    r.run(256, 64);
    r.eng.noteOn(r.ch, 84, 1.0f);
    std::vector<float> L(64), R(64);
    float m = 0;
    for (int k = 0; k < 20; ++k) {
      r.eng.process(L.data(), R.data(), 64);
      for (float v : L) m = std::max(m, std::fabs(v));
    }
    expect(m > 0.1f && m < 0.5f, ("Stop: a wheel moved by hand keeps its value at the next key (" + std::to_string(m) + ")").c_str());
  }
  {  // a start between two control blocks sends again what the Modulation board holds
    Rig r;
    r.cc(r.ch, 11, 100);
    SongLfo slow;
    expect(lfo::link(r.d, r.d.addLfo(slow), channelCcParam(r.ch, 11), 0.0001f), "an LFO that hardly moves");
    r.start(false);
    r.run(4096 + 37, 37);
    r.eng.play();
    expect(firstOf(r.run(1024, 441), 0xB0, 11, 100) >= 0, "a start between two control blocks sends a controller the LFO holds again");
  }
  {  // another file in the same instrument while the lane holds still
    const std::filesystem::path other = std::filesystem::temp_directory_path() / "gridline_test_k685_other.sfz";
    std::ofstream(other) << "<region> sample=*sine amp_veltrack=0 amplitude=1 amplitude_oncc11=99 pitch_keycenter=48\n";
    Rig r;
    r.d.setChannelPlugin(r.ch, "gl.multisampler");
    r.d.editChannel(r.ch, "file", [&](Channel& c) { c.plugin.data = file.string(); });
    r.cc(r.ch, 11);
    r.lane(r.ch, 11, {held(0, 0.05f)});
    r.d.addNote(r.pat, r.ch, {192, 96, 60, 100});
    r.start(false);
    r.eng.play();
    std::vector<float> L(64), R(64);
    float loud = 0;
    for (long at = 0; at < static_cast<long>(280 * kSpt); at += 64) {
      if (at == 64 * 100) r.d.editChannel(r.ch, "file", [&](Channel& c) { c.plugin.data = other.string(); }), r.load();
      r.eng.process(L.data(), R.data(), 64);
      for (float v : L) loud = std::max(loud, std::fabs(v));
    }
    expect(loud > 1e-4f && loud < 0.1f, ("an instrument that takes another file gets the controller's value again (" + std::to_string(loud) + ")").c_str());
    std::filesystem::remove(other);
  }
  {  // a knob linked to the controller, and no lane: frozen as it stands
    Rig r;
    r.d.setChannelPlugin(r.ch, "gl.multisampler");
    r.d.editChannel(r.ch, "file", [&](Channel& c) { c.plugin.data = file.string(); });
    r.cc(r.ch, 11, 8);
    r.d.addNote(r.pat, r.ch, {0, 96, 60, 100});
    Song f = r.d.song();
    ControllerLink k;
    k.owner = r.ch, k.index = channelCcParam(r.ch, 11).index;
    f.links.push_back(k);
    Clip c;
    c.id = f.allocateId(), c.pattern = r.pat, c.start = 0, c.length = 192;
    f.playlist = {c};
    RenderOptions o;
    const AudioBuffer plain = renderSong(f, o);
    const std::string dir = (std::filesystem::temp_directory_path() / "gridline_test_k685_knob").string();
    FreezeRecord rec;
    std::string err;
    const bool done = freeze::render(f, freeze::channelUnit(r.ch), 44100, dir, rec, &err) && freeze::setRecord(f, freeze::channelUnit(r.ch), rec);
    const AudioBuffer frozen = renderSong(freeze::exportView(f, o.frozen), o);
    float a = 0, b = 0;
    for (size_t i = 0; i < std::min(plain.frames, frozen.frames); ++i) a = std::max(a, std::fabs(plain.at(0, i))), b = std::max(b, std::fabs(frozen.at(0, i)));
    expect(done && a > 1e-4f && std::fabs(a - b) < 0.01f * a, ("frozen, a controller that a knob set stays where it is (" + std::to_string(a) + ", " + std::to_string(b) + ")").c_str());
    std::filesystem::remove_all(dir);
  }
  std::filesystem::remove(file);

  for (int block : {64, 441}) {
    Rig r;
    r.cc(r.ch, 11);
    r.lane(r.ch, 11, {held(0, 0.25f), held(192, 0.75f)});
    r.d.addNote(r.pat, r.ch, {0, 24, 60, 100});
    r.start(false);
    r.run(200000, block);
    r.eng.playWithCountIn(96);
    const auto v = r.run(static_cast<long>(150 * kSpt), block);
    const long note = firstOf(v, 0x90, 60);
    bool good = note >= 0 && firstOf(v, 0xB0, 11, 32) >= 0 && firstOf(v, 0xB0, 11, 32) < note;
    for (long i = 0; i < note; ++i) good = good && !((v[static_cast<size_t>(i)].s & 0xF0) == 0xB0 && v[static_cast<size_t>(i)].b != 32);
    expect(good, ("a count-in waits at the value where playback starts (blocks of " + std::to_string(block) + ")").c_str());
  }

  {
    Rig r;
    r.cc(r.ch, 11);
    r.lane(r.ch, 11, {held(0, 0.1f)});
    const ObjectId b = r.d.addPattern("without");
    r.d.addNote(b, r.ch, {0, 24, 62, 100});
    r.start(false);
    r.eng.play();
    r.run(480 * 20 + 30, 30);
    r.eng.setPattern(b);
    r.eng.setPosition(0);
    const auto v = r.run(4800, 480);
    const long note = firstOf(v, 0x90, 62), full = firstOf(v, 0xB0, 11, 127);
    expect(note >= 0 && full >= 0 && full < note, "a pattern without the lane: its first note comes after the controller's rest");
  }

  {
    Rig r;
    r.cc(r.ch, 11);
    r.lane(r.ch, 11, {held(0, 0.1f)});
    r.d.addNote(r.pat, r.ch, {192, 24, 62, 100});
    r.start(false);
    r.eng.play();
    r.run(441 * 5, 441);
    r.lane(r.ch, 11, {held(0, 0.1f), held(192, 0.5f)});
    r.load();
    r.eng.setPosition(192);
    const auto v = r.run(441 * 4, 441);
    const long note = firstOf(v, 0x90, 62), half = firstOf(v, 0xB0, 11, 64);
    expect(note >= 0 && half >= 0 && half < note, "an edit and a jump in one buffer: the note comes after the new value");
  }

  {  // an edit between two control blocks, while the Modulation board moves the controller
    Rig r;
    r.cc(r.ch, 11, 100);
    SongLfo slow;
    expect(lfo::link(r.d, r.d.addLfo(slow), channelCcParam(r.ch, 11), -0.9f), "an LFO on the controller");
    r.start(false);
    r.eng.play();
    std::vector<Msg> v;
    for (int k = 0; k < 60; ++k) {
      if (k % 7 == 3) r.d.addNote(r.pat, r.ch, {300 + k, 1, 60, 1}), r.load();
      for (const auto& x : r.run(441, 441)) v.push_back(x);
    }
    int last = -1, jump = 0, count = 0;
    for (const auto& x : v)
      if ((x.s & 0xF0) == 0xB0 && x.a == 11) {
        if (last >= 0) jump = std::max(jump, std::abs(x.b - last));
        last = x.b, ++count;
      }
    expect(count > 20 && jump <= 8, ("an edit does not throw a controller the LFO moves back to its own value (" + std::to_string(jump) + ")").c_str());
  }
  {  // a start between two control blocks, while the Modulation board moves another channel's controller
    Rig r;
    r.cc(r.ch, 1, 10);
    r.lane(r.ch, 1, {held(0, 0)});
    r.d.addNote(r.pat, r.ch, {0, 24, 60, 100});
    const ObjectId other = r.d.addChannel("other", "gl.midiout");
    r.cc(other, 11);
    expect(lfo::link(r.d, r.d.addLfo(SongLfo{}), channelCcParam(other, 11), 0.4f), "an LFO on another channel's controller");
    r.start(false);
    r.run(37, 37);
    r.eng.play();
    const auto v = r.run(64 * 8, 64);
    const long note = firstOf(v, 0x90, 60), zero = firstOf(v, 0xB0, 1, 0);
    expect(note >= 0 && zero >= 0 && zero < note, "the first note has its lane's value all the same");
  }

  {
    Rig r;
    r.d.setChannelPlugin(r.ch, "gl.synth");
    r.cc(r.ch, 11);
    r.lane(r.ch, 11, {held(0, 0.5f)});
    r.start(true);
    r.eng.play();
    r.run(44100 * 12, 512);
    auto rt = r.b.channelRuntime(r.ch);
    const uint64_t ran = rt->runBlocks.load();
    r.run(44100 * 2, 512);
    expect(rt->restBlocks.load() > 0 && rt->runBlocks.load() - ran < 200, ("a silent instrument whose controller holds still rests in a loop (" + std::to_string(rt->runBlocks.load() - ran) + ")").c_str());
  }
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

  // An upper zone's first channel is 16.
  for (auto& x : z.notes) x.channel = 14 - x.channel;
  z.ctls = {{0, 101, 0, 15}, {0, 100, 6, 15}, {0, 6, 14, 15}, {0, 11, 70, 15}, {48, 11, 3, 13}, {96, 11, 90, 15}};
  e2.tracks = {z};
  Song hi = makeEmptySong();
  hi.channels.clear(), hi.patterns.clear();
  const MidiImportResult rh = importMidiIntoSong(hi, e2, "song", o);
  const PatternAutomation* upper = !rh.channels.empty() && hi.pattern(rh.pattern) ? findPatternLane(*hi.pattern(rh.pattern), rh.channels[0], channelCcParam(rh.channels[0], 11).index) : nullptr;
  expect(rh.channels.size() == 1 && upper && upper->points.size() == 2 && std::fabs(upper->points[1].value * 127 - 90) < 0.01, "import: an upper MPE zone's expression comes from channel 16");

  // Notes on two MIDI channels in one track, each with an expression of its own; and notes before the first one.
  MidiFileData two = m;
  two.tracks = {t, u};
  two.tracks[0].notes[1].channel = 3;
  two.tracks[0].ctls = {{0, 11, 40, 0}, {96, 11, 80, 3}};
  Song y = makeEmptySong();
  y.channels.clear(), y.patterns.clear();
  const MidiImportResult ry = importMidiIntoSong(y, two, "song", o);
  const Pattern* py = y.pattern(ry.pattern);
  const PatternAutomation* first = py && ry.channels.size() == 3 ? findPatternLane(*py, ry.channels[0], channelCcParam(ry.channels[0], 11).index) : nullptr;
  const PatternAutomation* fourth = py && ry.channels.size() == 3 ? findPatternLane(*py, ry.channels[1], channelCcParam(ry.channels[1], 11).index) : nullptr;
  expect(first && fourth && first->points.size() == 1 && std::fabs(first->points[0].value * 127 - 40) < 0.01 && std::fabs(fourth->points.back().value * 127 - 80) < 0.01 && ry.skippedControllers == 0,
         "import: notes on two MIDI channels in a track keep each channel's controllers");
  two.tracks = {t};
  two.tracks[0].ctls = {{48, 11, 0, 0}, {96, 1, 90, 0}};
  Song v = makeEmptySong();
  v.channels.clear(), v.patterns.clear();
  const MidiImportResult rv = importMidiIntoSong(v, two, "song", o);
  auto begins = [&](int cc) {
    const PatternAutomation* a = rv.channels.empty() ? nullptr : findPatternLane(*v.pattern(rv.pattern), rv.channels[0], channelCcParam(rv.channels[0], cc).index);
    return a && a->points.size() == 2 && a->points[0].pos == 0 ? std::lround(a->points[0].value * 127) : -1L;
  };
  expect(begins(11) == 127 && begins(1) == 0, "import: before a controller's first event its notes have its usual value");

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
  sevens = 0;
  for (const auto& tr : patternToMidi(e, x.pat).tracks)
    for (const auto& k : tr.ctls) sevens += k.controller == 7;
  expect(sevens == 2, "export: a pattern alone has its MIDI volume all the same");

  // An automation clip in the playlist: what playback sends, over the pattern's lane too.
  Song q = e;
  AutomationClip ride;
  ride.id = q.allocateId(), ride.owner = x.ch, ride.index = channelCcParam(x.ch, 11).index;
  ride.points = {held(0, 0.75f), held(48, 0.5f)};
  q.automations.push_back(ride);
  Clip over;
  over.id = q.allocateId(), over.kind = ClipKind::Automation, over.source = ride.id, over.track = 1, over.start = 24, over.length = 72;
  q.playlist.push_back(over);
  std::vector<std::pair<int, int>> rides;
  for (const auto& tr : songToMidi(q).tracks)
    for (const auto& k : tr.ctls)
      if (k.controller == 11) rides.push_back({static_cast<int>(k.tick), k.value});
  const auto lanesNow = automationLanes(q);
  bool asPlayed = !rides.empty() && rides.front().first == 0;
  for (const AutomationLane& l : lanesNow)
    if (l.targets(x.ch, ride.index))
      for (int tick = 0; tick < 96; ++tick) {
        int is = -1;
        for (const auto& k : rides)
          if (k.first <= tick) is = k.second;
        asPlayed = asPlayed && std::abs(is - static_cast<int>(std::lround(l.valueAt(tick) * 127))) <= 0;
      }
  // A short clip that loops, cut at both ends by the range: every pass's pulse; and a long flat one stays one message.
  auto written = [&](const Song& song, Tick from, Tick to) {
    std::vector<std::pair<Tick, int>> out;
    for (const auto& tr : songRangeToMidi(song, from, to).tracks)
      for (const auto& k : tr.ctls)
        if (k.controller == 11) out.push_back({k.tick, k.value});
    return out;
  };
  Song loops = q;
  loops.automations.back().points = {held(0, 0.25f), held(7, 1), held(8, 0.25f)};
  loops.automations.back().loop = 12;
  loops.playlist.back().loop = true, loops.playlist.back().offset = 5, loops.playlist.back().start = 24, loops.playlist.back().length = 48;
  const auto pulses = written(loops, 30, 70);
  bool every = !pulses.empty();
  int ups = 0;
  for (const AutomationLane& l : automationLanes(loops))
    if (l.targets(x.ch, ride.index))
      for (Tick t = 30; t < 70; ++t) {
        int is = -1;
        for (const auto& k : pulses)
          if (k.first <= t - 30) is = k.second;
        every = every && is == static_cast<int>(std::lround(l.valueAt(static_cast<double>(t)) * 127));
      }
  for (const auto& k : pulses) ups += k.second == 127;
  expect(every && ups >= 3, ("export: every pass of a looping controller clip is written (" + std::to_string(ups) + ")").c_str());
  // A clip cut on its left, after another one: the points before its start play no part.
  Song cut = q;
  AutomationClip low = cut.automations.back();
  low.id = cut.allocateId();
  low.points = {held(0, 0.2f)};
  cut.automations.back().points = {held(0, 0.2f), held(12, 0.8f), held(48, 0.2f)};
  cut.playlist.back().start = 96, cut.playlist.back().offset = 24, cut.playlist.back().length = 72;
  cut.automations.push_back(low);
  Clip before = cut.playlist.back();
  before.id = cut.allocateId(), before.source = low.id, before.start = 0, before.offset = 0, before.length = 48;
  cut.playlist.push_back(before);
  const auto cuts = written(cut, 0, 192);
  bool follows = !cuts.empty();
  for (const AutomationLane& l : automationLanes(cut))
    if (l.targets(x.ch, ride.index))
      for (Tick t = 0; t < 192; ++t) {
        int is = -1;
        for (const auto& k : cuts)
          if (k.first <= t) is = k.second;
        follows = follows && is == static_cast<int>(std::lround(l.valueAt(static_cast<double>(t)) * 127));
      }
  expect(follows, "export: a controller clip cut on its left is written as it plays");
  Song flat = q;
  flat.automations.back().points = {held(0, 0.5f)};
  flat.playlist.back().start = 0, flat.playlist.back().length = 96 * 4 * 2000;
  const auto t0 = std::chrono::steady_clock::now();
  const auto one = written(flat, 0, 96 * 4 * 2000);
  std::printf("# flat controller clip over 2000 bars: %.2f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  expect(one.size() == 1, "export: a controller clip that holds still is one message");
  flat.automations.back().loop = 1;
  flat.playlist.back().loop = true, flat.playlist.back().length = 96 * 4 * 50000;
  const auto t1 = std::chrono::steady_clock::now();
  const auto still = written(flat, 0, 96 * 4 * 50000);
  const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
  expect(still.size() == 1 && took < 100, ("export: nor are the passes of one that loops gone through (" + std::to_string(took) + " ms)").c_str());

  expect(asPlayed && rides.size() >= 2, ("export: a controller's automation clip is written as it plays (" + std::to_string(rides.size()) + ")").c_str());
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
  {
    const ObjectId strings = d.song().channels.back().id;
    d.editPattern(d.song().patterns[0].id, "lane", [&](Pattern& x) { setPatternLane(x, strings, channelCcParam(strings, 11).index, {held(0, 0.5f)}); });
    expect(call("patch", R"({"path":"channel/1","set":{"midiCc":[{"cc":1,"value":9}]}})").error.empty() && d.song().channels.back().midiCc == std::vector<ChannelCc>{{1, 9}, {11, 50}},
           "assistant: a list without a controller that automation moves keeps it");
    expect(call("patch", R"({"path":"channel/1","set":{"midiCc":null}})").error.empty() && d.song().channels.back().midiCc == std::vector<ChannelCc>{{11, 50}},
           "assistant: nor does taking the whole list away");
    expect(call("patch", R"({"path":"channel/1","set":{"midiCc":{}}})").error.empty() && d.song().channels.back().midiCc == std::vector<ChannelCc>{{11, 50}},
           "assistant: or something that is no list");
    expect(call("patch", R"({"path":"channel/1","set":{"midiCc":[{"cc":11,"value":50}]}})").error.empty() && d.song().channels.back().midiCc == std::vector<ChannelCc>{{11, 50}},
           "assistant: one that nothing moves goes");
  }
  expect(call("set_parameter", R"({"channel":1,"param":"cc12","value":50})").error.find("midiCc") != std::string::npos, "assistant: one that isn't there says how to add it");
}

// A song that a test build saved with the first version of this import: a MIDI Out channel plays the instrument.
void firstVersion(const char* path) {
  {  // a value that nothing moves, dragged: written into the playing Program, as a knob's
    Rig r;
    r.cc(r.ch, 20, 5);
    r.load();
    Song s = r.d.song();
    s.channel(r.ch)->midiCc[0].value = 77;
    std::vector<ProgramBuilder::ParamWrite> w;
    expect(r.b.patchParams(s, {channelCcParam(r.ch, 20)}, w) && !w.empty() && w[0].value == 77.f, "a controller's own value changes without a new Program");
    r.lane(r.ch, 20, {held(0, 0.5f)});
    r.load();
    expect(!r.b.patchParams(r.d.song(), {channelCcParam(r.ch, 20)}, w), "one that a lane moves is built");
  }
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
  moments();
  beside();
  files();
  assistant();
  swapsWhilePlaying();
  firstVersion(argc > 1 ? argv[1] : "tests/fixtures/k685_first_version.gridline.json");
  return finish();
}
