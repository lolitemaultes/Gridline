// Gridline - automation of a hosted plugin's parameter: long blocks with the changes inside them.
// A moving lane on a hosted parameter used to render the whole song in 64-frame control blocks, so
// every plugin in it was called for each of them.
//   - Formats that take a change at a frame (CLAP, VST3; an effect and an instrument, as modulation,
//     with fixed size buffers): the same samples as in control blocks, in blocks of 256.
//   - A plugin that reads only the last change of a block: playback at any usual buffer size gives
//     what the export gives.
//   - VST2 has no place for a frame: control blocks, as before.
//   - A loop, a jump, and a lane held by hand play the same as in control blocks.
//   - A value that is back where it was at the next block's start is sent again.
//   - A surround song's Master effect and a plugin in its own process, whose block is handed over early,
//     get the changes too; one that answers late ends on the lane's last value.
//   - An automation clip over a placed pattern's automation is the one heard.
//   - A block that ends off the control grid (a meter change) keeps the value it reached.
//   - Pattern mode, a jump and a loop range set while playing move the lanes at once, inside no long block.
//   - A change that is over before the next block still wakes a resting instrument.
//   - A channel's MIDI controller that moves reaches its instrument at its frames, in order with the notes.
//   - A VST3 plugin that ramps from point to point jumps where the lane jumps.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Lfo.h"
#include "core/Automation.h"
#include "core/Document.h"
#include "core/Params.h"
#include "core/Platform.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"
#include "engine/Render.h"
#include "clap/Probe.h"
#include "host/Backend.h"
#include "host/Dylib.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/PluginScan.h"
#include "host/sandbox/Sandbox.h"
#include "host/vst3/Vst3Scan.h"

using namespace gl;

namespace {
const std::string kClapSynth = "clap:org.gridline.test.synth", kClapGain = "clap:org.gridline.test.gain";
const std::string kVst2Level = "vst2:476C5433";
const std::string kVst3Synth = "vst3:47524944" "4C494E45" "54535931" "00000001";
const std::string kVst3Gain = "vst3:47524944" "4C494E45" "54535931" "00000003";
constexpr int kRate = 48000;

void expect(bool ok, const std::string& name) { ::expect(ok, name.c_str()); }

void addLane(Song& s, ParamId target, std::vector<AutoPoint> pts, Tick length, Tick loop) {
  AutomationClip a;
  a.id = s.allocateId();
  a.owner = target.owner;
  a.index = target.index;
  a.points = std::move(pts);
  a.loop = loop;
  s.automations.push_back(a);
  Clip c;
  c.id = s.allocateId(), c.kind = ClipKind::Automation, c.source = a.id, c.start = 0, c.length = length, c.track = 1;
  c.loop = loop > 0;
  s.playlist.push_back(c);
}

// One held note for two bars; its instrument, or an effect after it, has its first parameter automated.
Song song(const std::string& instrument, const std::string& effect) {
  Document d(makeEmptySong());
  d.setParam(songParam(SongParam::Tempo), 120.0, false);
  const ObjectId pat = d.song().patterns[0].id;
  const ObjectId ch = d.addChannel("src", instrument);
  d.addNote(pat, ch, {0, 380, 57, 127});
  d.addClip(pat, 0, 0);
  d.addClip(pat, 0, 384);
  const ObjectId t = d.song().mixer[1].id;
  d.routeChannel(ch, t);
  if (!effect.empty()) d.setSlotPlugin(t, 0, effect);
  Song s = d.song();
  std::vector<AutoPoint> pts;
  for (Tick k = 0; k <= 768; k += 5) pts.push_back({k, static_cast<float>(0.5 + 0.4 * std::sin(static_cast<double>(k) * 0.13))});
  addLane(s, effect.empty() ? channelPluginParam(ch, 0) : slotParam(t, 0, 0), std::move(pts), 768, 0);
  return s;
}

// A looping lane that changes nothing: the song renders in control blocks throughout.
Song inControlBlocks(Song s) {
  addLane(s, mixerParam(s.masterId(), MixerParam::StereoSep), {{0, 0.5f}, {48, 0.5f}}, 768, 96);
  return s;
}

struct Played {
  std::vector<float> left;
  uint64_t blocks = 0, early = 0;
};
using Step = std::function<void(AudioEngine&, int)>;
Played play(const Song& s, int host, const Step& at = {}, bool loop = false) {
  ProgramBuilder b;
  b.setSampleRate(kRate);
  AudioEngine e(kRate);
  e.setThreads(1);
  e.setProgram(b.build(s));
  e.setMode(PlayMode::Song);
  e.setLooping(loop);
  e.play();
  Played out;
  std::vector<float> L(static_cast<size_t>(host)), R(static_cast<size_t>(host));
  const int frames = loop ? kRate * 6 : kRate * 3;
  for (int i = 0; i + host <= frames; i += host) {
    if (at) at(e, i);
    e.process(L.data(), R.data(), host);
    out.left.insert(out.left.end(), L.begin(), L.end());
  }
  out.blocks = e.serialBlocks() + e.parallelBlocks(), out.early = e.earlyBlocks();
  return out;
}

bool same(const std::vector<float>& a, const std::vector<float>& b) {
  const size_t n = std::min(a.size(), b.size());
  for (size_t i = 0; i < n; ++i) {
    if (a[i] == b[i]) continue;
    std::printf("# first difference at frame %zu: %g, %g\n", i, static_cast<double>(a[i]), static_cast<double>(b[i]));
    return false;
  }
  return n > 0;
}
float peak(const std::vector<float>& v) {
  float p = 0;
  for (float x : v) p = std::max(p, std::fabs(x));
  return p;
}

std::vector<float> render(const Song& s, int block) {
  RenderOptions o;
  o.sampleRate = kRate;
  o.blockSize = block;
  const AudioBuffer b = renderSong(s, o);
  return std::vector<float>(b.plane(0), b.plane(0) + b.frames);
}

void sampleAccurate(const std::string& name, const std::string& instrument, const std::string& effect) {
  const Song s = song(instrument, effect), grid = inControlBlocks(s);
  const Played a = play(s, 1024), g = play(grid, 1024);
  expect(peak(g.left) > 0.05f, name + ": heard");
  expect(same(a.left, g.left), name + ": playback has the samples of control blocks");
  expect(same(render(s, 512), render(grid, 512)), name + ": the export has the samples of control blocks");
  expect(a.blocks <= kRate * 3 / 256 + 8 && g.blocks >= kRate * 3 / 1024 * 16, name + ": blocks of 256 (" + std::to_string(a.blocks) + ", control blocks " + std::to_string(g.blocks) + ")");
}
// A channel's MIDI controller (CC 11) that moves all the time, with notes on and between its changes.
Song controllerSong(const std::string& instrument, const std::string& data, int cc = 11, int more = 0) {
  Document d(makeEmptySong());
  d.setParam(songParam(SongParam::Tempo), 120.0, false);
  const ObjectId pat = d.song().patterns[0].id, ch = d.addChannel("strings", instrument);
  d.editChannel(ch, "controller", [&](Channel& c) {
    c.plugin.data = data;
    ensureChannelCc(c, cc, -1);
    for (int k = 1; k < 120 && static_cast<int>(c.midiCc.size()) <= more; ++k) ensureChannelCc(c, k, -1);
  });
  for (const auto& [at, key] : {std::pair<Tick, int>{0, 57}, {50, 60}, {101, 64}, {250, 62}}) d.addNote(pat, ch, {at, 90, key, 110});
  d.addClip(pat, 0, 0);
  d.addClip(pat, 0, 384);
  d.routeChannel(ch, d.song().mixer[1].id);
  Song s = d.song();
  std::vector<AutoPoint> pts;
  for (Tick k = 0; k <= 768; k += 5) pts.push_back({k, static_cast<float>(0.5 + 0.4 * std::sin(static_cast<double>(k) * 0.13))});
  for (const ChannelCc& x : s.channels[0].midiCc) addLane(s, channelCcParam(ch, x.cc), pts, 768, 0);
  return s;
}

// What a MIDI Out channel sends: what an instrument in its place hears, in order.
std::vector<std::array<int, 3>> messages(const Song& s, int host, bool loop = false, const Step& at = {}) {
  ProgramBuilder b;
  b.setSampleRate(kRate);
  AudioEngine e(kRate);
  e.setThreads(1);
  e.setProgram(b.build(s));
  e.setMode(PlayMode::Song);
  e.setLooping(loop);
  e.play();
  const auto rt = b.channelRuntime(s.channels.back().id);
  std::vector<float> L(static_cast<size_t>(host)), R(static_cast<size_t>(host));
  std::vector<std::array<int, 3>> out;
  for (int i = 0; i + host <= kRate * (loop ? 9 : 3); i += host) {
    if (at) at(e, i);
    e.process(L.data(), R.data(), host);
    MidiOutRing::Msg m{};
    while (rt->midiOut.pop(m)) out.push_back({m.s, m.a, m.b});
  }
  return out;
}

GridlineClapProbe* clapProbe() {
#if defined(__APPLE__)
  const std::string binary = std::string(GRIDLINE_CLAP_TESTPLUG) + "/Contents/MacOS/GridlineTest";
#else
  const std::string binary = GRIDLINE_CLAP_TESTPLUG;
#endif
  void* h = host::dl::loaded(binary);
  if (!h) h = host::dl::open(binary, nullptr, true);
  void* f = h ? host::dl::sym(h, "gridline_clap_probe") : nullptr;
  return f ? host::toFunction<GridlineClapProbe* (*)()>(f)() : nullptr;
}

void controllers() {
  const std::filesystem::path file = std::filesystem::temp_directory_path() / "gridline_test_ccblocks.sfz";
  std::ofstream(file) << "<region> sample=*sine amp_veltrack=0 amplitude=1 amplitude_oncc11=99\n";
  const Song s = controllerSong("gl.multisampler", file.string()), grid = inControlBlocks(s);
  const Played a = play(s, 1024), g = play(grid, 1024);
  expect(peak(g.left) > 0.05f, "MIDI controller: heard");
  expect(same(a.left, g.left), "MIDI controller: playback has the samples of control blocks");
  expect(same(render(s, 512), render(grid, 512)), "MIDI controller: the export has the samples of control blocks");
  expect(a.blocks <= kRate * 3 / 256 + 8, "MIDI controller: blocks of 256 (" + std::to_string(a.blocks) + ", control blocks " + std::to_string(g.blocks) + ")");

  const Song out = controllerSong("gl.midiout", ""), outGrid = inControlBlocks(out);
  const auto sent = messages(out, 1024), usual = messages(outGrid, 1024);
  expect(sent.size() > 200 && sent == usual, "MIDI controller: every value, in the same order with the notes (" + std::to_string(sent.size()) + ", " + std::to_string(usual.size()) + ")");
  for (int host : {100, 441, 512, 2048})
    expect(messages(out, host) == messages(outGrid, host), "MIDI controller: the same in buffers of " + std::to_string(host));
  expect(messages(out, 1024, true) == messages(outGrid, 1024, true), "MIDI controller: the same over the song loop");
  const Step jump = [](AudioEngine& e, int i) {
    if (i == 20480) e.setPosition(300);
  };
  expect(messages(out, 1024, false, jump) == messages(outGrid, 1024, false, jump), "MIDI controller: the same after a jump");
  const Song three = controllerSong("gl.midiout", "", 11, 2);
  expect(messages(three, 1024) == messages(inControlBlocks(three), 1024), "MIDI controller: three on a channel keep their order");

  Song layered = controllerSong("gl.midiout", "");
  Channel child = layered.channels[0];
  child.id = layered.allocateId(), child.midiCc.clear();
  layered.channels[0].layer = {child.id};
  layered.channels.push_back(child);
  const auto under = messages(layered, 1024);
  expect(under.size() > 200 && under == messages(inControlBlocks(layered), 1024), "MIDI controller: a layer's reaches the channel it plays (" + std::to_string(under.size()) + ")");

  const Song fits = controllerSong("gl.multisampler", file.string(), 11, 31), many = controllerSong("gl.multisampler", file.string(), 11, 32);
  expect(fits.channels[0].midiCc.size() == 32 && play(fits, 1024).blocks <= kRate * 3 / 256 + 8, "MIDI controller: 32 on a channel in blocks of 256");
  expect(many.channels[0].midiCc.size() == 33 && play(many, 1024).blocks >= kRate * 3 / 1024 * 16, "MIDI controller: more on a channel than fit beside its notes play in control blocks");

  // (the test synth's Gain parameter answers CC 7; it reads only the last value of a block)
  const Song hosted = controllerSong(kVst3Synth, "", 7);
  const Played h = play(hosted, 1024);
  expect(peak(h.left) > 0.05f && h.blocks <= kRate * 3 / 256 + 8, "MIDI controller to a VST3 instrument: heard, in blocks of 256");
  expect(same(h.left, play(hosted, 512).left) && same(h.left, play(hosted, 2048).left), "MIDI controller to a VST3 instrument: the same in every buffer size");
  expect(same(render(hosted, 512), render(hosted, 1024)), "MIDI controller to a VST3 instrument: the export too");

  platform::setEnv("GRIDLINE_TEST_VST3_RAMP", "1");
  Song jumps = hosted;
  jumps.automations[0].points.clear();
  for (int k = 0; k < 24; ++k) {
    AutoPoint q{static_cast<Tick>(k * 31), k % 2 ? 0.8f : 0.2f};
    q.shape = AutoShape::Hold;
    jumps.automations[0].points.push_back(q);
  }
  const Played r = play(jumps, 1024);
  expect(peak(r.left) > 0.05f && same(r.left, play(inControlBlocks(jumps), 1024).left), "MIDI controller to a VST3 that ramps between points: a jump stays a jump");
  // ... and where the parameter has a lane of its own too, the newer of the two values holds up to the next.
  Song both = jumps;
  std::vector<AutoPoint> own;
  both.automations[0].points.clear();
  for (int k = 0; k < 500; ++k)  // (the controller's change before the lane's in each block of 256)
    for (const int frame : {k * 256 + 64, k * 256 + 192}) {
      const double tick = frame / 250.0;
      AutoPoint q{static_cast<Tick>(tick), frame % 256 == 64 ? (k % 2 ? 0.8f : 0.2f) : (k % 2 ? 0.35f : 0.95f)};
      q.frac = static_cast<float>(tick - std::floor(tick)), q.shape = AutoShape::Hold;
      (frame % 256 == 64 ? both.automations[0].points : own).push_back(q);
    }
  addLane(both, channelPluginParam(both.channels[0].id, 0), std::move(own), 768, 0);
  expect(same(play(both, 1024).left, play(inControlBlocks(both), 1024).left), "MIDI controller and automation on one VST3 parameter: the samples of control blocks");
  host::setChildExecutable(GRIDLINE_CLI_EXE);
  host::sandboxTestWaitForAnswers(true);
  host::setRunInSandbox(kVst3Synth, true);
  const Played apart = play(both, 1024), apartGrid = play(inControlBlocks(both), 1024);
  host::setRunInSandbox(kVst3Synth, false);
  host::sandboxTestWaitForAnswers(false);
  expect(same(apart.left, apartGrid.left) && peak(apart.left) > 0.05f, "... and in a process of its own");
  platform::unsetEnv("GRIDLINE_TEST_VST3_RAMP");

  {  // the Modulation board gives one value a control block: a ramp up to it, in one call
    platform::setEnv("GRIDLINE_TEST_VST3_RAMP", "1");
    Document d{song(kClapSynth, kVst3Gain)};
    const ParamId gain = slotParam(d.song().mixer[1].id, 0, 0);
    d.editSong("no lane", [](Song& s) { s.automations.clear(), s.playlist.erase(std::remove_if(s.playlist.begin(), s.playlist.end(), [](const Clip& c) { return c.kind == ClipKind::Automation; }), s.playlist.end()); });
    Song flat = d.song();
    SongLfo l;
    expect(lfo::link(d, d.addLfo(l), gain, 0.4f), "an LFO on a VST3 parameter");
    const std::vector<float> dry = play(flat, 512).left, wet = play(d.song(), 512).left;
    platform::unsetEnv("GRIDLINE_TEST_VST3_RAMP");
    double step = 0, block = 0;
    for (size_t i = kRate / 2; i + 64 < wet.size() && i < static_cast<size_t>(kRate * 3 / 2); ++i) {
      auto at = [&](size_t k) { return static_cast<double>(wet[k]) / static_cast<double>(dry[k]); };
      if (std::fabs(dry[i]) < 0.05f) continue;
      if (std::fabs(dry[i + 1]) > 0.05f) step = std::max(step, std::fabs(at(i + 1) - at(i)));
      if (std::fabs(dry[i + 64]) > 0.05f) block = std::max(block, std::fabs(at(i + 64) - at(i)));
    }
    expect(block > 0.001 && step < 0.2 * block, "an LFO moves a VST3 parameter in a line, not in steps (" + std::to_string(step) + " of " + std::to_string(block) + ")");
  }

  {  // the first change of a parameter since the plugin was made holds what it had too
    platform::setEnv("GRIDLINE_TEST_VST3_RAMP", "1");
    host::HostOptions o;
    o.fixedBuffers = true, o.fixedSize = 512;
    host::setHostOptions(kVst3Gain, o);
    const auto made = createEffect(kVst3Gain);  // (a saved project: the plugin comes with its state)
    made->prepareHost(defaultPluginState(kVst3Gain), kRate);
    std::string state;
    expect(host::hostedInstance(made.get()) && host::hostedInstance(made.get())->captureState(state), "its state");
    auto at = [&](float value) {
      Song s = song(kClapSynth, kVst3Gain);
      s.mixer[1].slots[0].plugin.data = state;
      const float own = s.mixer[1].slots[0].plugin.params[0];
      const auto d = describeParam(s, slotParam(s.mixer[1].id, 0, 0));
      const float was = static_cast<float>(d->toNormalized(own));
      AutoPoint step{20, value < 0 ? was : value};
      step.shape = AutoShape::Hold;
      s.automations[0].points = {{0, was}, step};
      return play(s, 1024).left;
    };
    const std::vector<float> flat = at(-1), stepped = at(0.05f);
    host::setHostOptions(kVst3Gain, host::HostOptions{});
    platform::unsetEnv("GRIDLINE_TEST_VST3_RAMP");
    size_t first = 0;
    while (first < flat.size() && flat[first] == stepped[first]) ++first;
    expect(first >= 20 * 250 + 512 - 64 && first < flat.size(), "a VST3 parameter's first step is a step (" + std::to_string(first) + ")");
  }

  {  // more changes in a block than a VST3 parameter's queue holds: the last one counts
    Song dense = hosted;
    dense.automations.clear(), dense.playlist.pop_back();
    ProgramBuilder b;
    b.setSampleRate(kRate);
    AudioEngine e(kRate);
    e.setThreads(1);
    e.setProgram(b.build(dense));
    e.setMode(PlayMode::Song);
    e.play();
    std::vector<float> L(1024), R(1024);
    e.process(L.data(), R.data(), 1024);
    const auto rt = b.channelRuntime(dense.channels[0].id);
    for (int k = 0; k < 40; ++k) rt->gen->midi(0xB0, 7, static_cast<uint8_t>(k == 39 ? 0 : 60 + k % 7), k * 25);
    e.process(L.data(), R.data(), 1024);
    e.process(L.data(), R.data(), 1024);
    expect(peak(L) == 0.0f, "a VST3 parameter ends a block on the last of many controller changes (" + std::to_string(peak(L)) + ")");
  }

  {  // a layer's controllers count where they arrive
    Song sum = controllerSong("gl.midiout", "", 11, 31);
    Channel child = sum.channels[0], second = sum.channels[0];
    child.id = sum.allocateId(), child.midiCc = {{100 + 2, 0}};
    second.id = sum.allocateId(), second.midiCc.clear();
    sum.channels[0].layer = {child.id};
    addLane(sum, channelCcParam(child.id, 102), {{0, 0.1f}, {760, 0.9f}}, 768, 0);
    sum.channels.push_back(child);
    expect(play(sum, 1024).blocks >= kRate * 3 / 1024 * 16, "MIDI controller: more than fit on a channel with its layer's play in control blocks");
  }

  {  // the plugin takes another state (a preset) while the lane holds still: it gets the controller again
    Song still = hosted;
    still.automations[0].points = {{0, 0.0f}, {768, 0.0f}};
    const auto fresh = createGenerator(kVst3Synth);
    fresh->prepareHost(still.channels[0].plugin, kRate);
    Song loaded = still;
    const bool have = host::hostedInstance(fresh.get()) && host::hostedInstance(fresh.get())->captureState(loaded.channels[0].plugin.data);
    ProgramBuilder b;
    b.setSampleRate(kRate);
    AudioEngine e(kRate);
    e.setThreads(1);
    e.setProgram(b.build(still));
    e.setMode(PlayMode::Song);
    e.play();
    std::vector<float> L(512), R(512);
    float before = 0, after = 0;
    for (int k = 0; k < 120; ++k) {
      if (k == 20) e.setProgram(b.build(loaded));
      e.process(L.data(), R.data(), 512);
      if (k > 1) (k < 20 ? before : after) = std::max(k < 20 ? before : after, peak(L));
    }
    expect(have && before == 0.0f && after == 0.0f, "MIDI controller: sent again to a plugin that took another state (" + std::to_string(before) + ", " + std::to_string(after) + ")");
  }

  {  // a plugin played on several MIDI channels (the notes' colours) gets them on each
    Song colours = controllerSong(kClapSynth, "", 74);
    for (auto& [id, notes] : colours.patterns[0].notes)
      for (Note& x : notes) x.color = 3;
    GridlineClapProbe* cp = clapProbe();
    cp->exprChannel = -1;
    play(colours, 1024);
    expect(cp->exprChannel == 3, "MIDI controller: also on the MIDI channel its notes play on (" + std::to_string(cp->exprChannel) + ")");
  }

  {  // ... but not over one that came from the keyboard on that channel
    const auto gen = createGenerator(kClapSynth);
    const PluginState st = defaultPluginState(kClapSynth);
    gen->prepareHost(st, kRate);
    ChannelAux aux;
    ProcessContext ctx;
    ctx.sampleRate = kRate, ctx.tempo = 120, ctx.ppq = 96;
    std::vector<float> L(256), R(256);
    auto block = [&] { gen->process(st, aux, ctx, L.data(), R.data(), 256); };
    gen->controllerFirst(74, 5, 0);
    block();
    gen->midi(0xB3, 74, 100, 0);
    block();
    NoteProps np;
    np.color = 3;
    gen->noteOn(1, 60, 1.0f, 0, np);
    block(), block();
    expect(clapProbe()->cc74 == 100, "MIDI controller: a channel's first note keeps what the keyboard set there (" + std::to_string(clapProbe()->cc74) + ")");
  }

  {  // Stopped, a plugin whose own noise never ends goes back to the usual value all the same.
    platform::setEnv("GRIDLINE_TEST_CHIP", "-100:0");
    const Song noisy = controllerSong(kVst3Synth, "");
    ProgramBuilder b;
    b.setSampleRate(kRate);
    AudioEngine e(kRate);
    e.setThreads(1);
    e.setProgram(b.build(noisy));
    e.setMode(PlayMode::Song);
    e.play();
    std::vector<float> L(512), R(512);
    for (int k = 0; k < 60; ++k) e.process(L.data(), R.data(), 512);
    e.stop();
    for (int k = 0; k < kRate * 12 / 512; ++k) e.process(L.data(), R.data(), 512);
    platform::unsetEnv("GRIDLINE_TEST_CHIP");
    const int sent = b.channelRuntime(noisy.channels[0].id)->ccSent[11];
    expect(peak(L) > 0 && sent == 127, "MIDI controller: the usual value after the stop, over the plugin's own noise (" + std::to_string(sent) + ", " + std::to_string(peak(L)) + ")");
  }

  {  // A late process: a lane's newer value, and a note, after a controller that had to wait for it.
    platform::setEnv("GRIDLINE_TEST_PLUGIN_FAULT", "synth-slow:30000");
    host::setChildExecutable(GRIDLINE_CLI_EXE);
    host::setRunInSandbox(kClapSynth, true);
    const auto gen = createGenerator(kClapSynth);
    gen->prepareHost(defaultPluginState(kClapSynth), kRate);
    host::HostedInstance* hi = host::hostedInstance(gen.get());
    host::Backend* p = hi && hi->sandboxed() ? hi->backend() : nullptr;
    expect(p != nullptr, "late process: runs on its own");
    float loud = 0;
    if (p) {
      host::Transport t{};
      t.sampleRate = kRate;
      p->process(256, t);
      host::NoteEvent cc;
      cc.type = host::NoteEvent::Midi;
      cc.midi[0] = 0xB0, cc.midi[1] = 20, cc.midi[2] = 0;
      p->addEvent(cc);
      p->process(256, t);  // (the first block is still with the plugin: the controller waits)
      std::this_thread::sleep_for(std::chrono::milliseconds(80));
      host::sandboxTestWaitForAnswers(true);
      p->addParamChange(hi->hostedClass().params[0].id, 0.8, 0);
      host::NoteEvent on;
      on.velocity = 1;
      p->addEvent(on);
      for (int k = 0; k < 2; ++k) {
        p->process(256, t);
        for (int i = 0; i < 256; ++i) loud = std::max(loud, std::fabs(p->outputChannel(0, 0)[i]));
      }
      host::sandboxTestWaitForAnswers(false);
    }
    host::setRunInSandbox(kClapSynth, false);
    platform::unsetEnv("GRIDLINE_TEST_PLUGIN_FAULT");
    expect(loud > 0.05f, "late process: a lane's newer value is not undone by a controller that waited (" + std::to_string(loud) + ")");
  }

  // The synth's process is busy while the lane ends: the newest value is its last one (CC 20 sets its Gain).
  Song late = controllerSong(kClapSynth, "", 20);
  late.automations[0].points.clear();
  for (const auto& [frame, value] : {std::pair<int, float>{0, 0.4f}, {20 * 256 + 200, 0.9f}, {39 * 256 + 10, 0.2f}}) {
    const double tick = frame / 250.0;
    AutoPoint q{static_cast<Tick>(tick), value};
    q.frac = static_cast<float>(tick - std::floor(tick)), q.shape = AutoShape::Hold;
    late.automations[0].points.push_back(q);
  }
  late.playlist.back().length = 700;
  platform::setEnv("GRIDLINE_TEST_PLUGIN_FAULT", "synth-slow:30000");
  host::setChildExecutable(GRIDLINE_CLI_EXE);
  host::setRunInSandbox(kClapSynth, true);
  ProgramBuilder b;
  b.setSampleRate(kRate);
  AudioEngine e(kRate);
  e.setThreads(1);
  e.setProgram(b.build(late));
  e.setMode(PlayMode::Song);
  e.play();
  const auto rt = b.channelRuntime(late.channels[0].id);
  host::HostedInstance* hi = rt && rt->gen ? host::hostedInstance(rt->gen.get()) : nullptr;
  std::vector<float> L(256), R(256);
  for (int k = 0; k < 60; ++k) {
    if (k >= 45) std::this_thread::sleep_for(std::chrono::milliseconds(60));
    e.process(L.data(), R.data(), 256);
    host::UiUpdate u;
    if (hi) hi->pumpUi(u);
  }
  const double level = hi && hi->sandboxed() ? hi->backend()->paramNormalized(hi->hostedClass().params[0].id) : -1;
  host::setRunInSandbox(kClapSynth, false);
  platform::unsetEnv("GRIDLINE_TEST_PLUGIN_FAULT");
  std::printf("# late process: the synth's Gain %g, the controller ends on %g\n", level, 25 / 127.0);
  expect(std::fabs(level - 25 / 127.0) < 1e-4, "MIDI controller, own process, late: ends on the lane's last value");
}
}  // namespace

int main() {
  gl::test::hermeticTestEnv("hostedblocks");
  host::registerScanResult(host::findFormat("clap")->scanInProcess(GRIDLINE_CLAP_TESTPLUG));
  host::registerScanResult(host::findFormat("vst2")->scanInProcess(GRIDLINE_VST2_TESTPLUG));
  host::registerScanResult(vst3::scanBundleInProcess(GRIDLINE_TESTPLUG_BUNDLE));

  sampleAccurate("CLAP effect", kClapSynth, kClapGain);
  sampleAccurate("VST3 effect", kClapSynth, kVst3Gain);
  sampleAccurate("CLAP instrument", kClapSynth, "");
  {
    host::HostOptions o;
    o.modulation = true;
    host::setHostOptions(kClapSynth, o);
    sampleAccurate("CLAP modulation", kClapSynth, "");
    host::setHostOptions(kClapSynth, host::HostOptions{});
  }
  {
    host::HostOptions o;
    o.fixedBuffers = true;
    o.fixedSize = 512;
    host::setHostOptions(kClapGain, o);
    sampleAccurate("fixed size buffers", kClapSynth, kClapGain);
    host::setHostOptions(kClapGain, host::HostOptions{});
  }

  {  // the VST3 test synth reads a block's last gain alone
    const Song s = song(kVst3Synth, "");
    const std::vector<float> file = render(s, 512);
    expect(peak(file) > 0.05f, "last change only: heard");
    for (int host : {64, 100, 128, 256, 441, 512, 1024}) expect(same(play(s, host).left, file), "last change only: playback in buffers of " + std::to_string(host) + " is what the export writes");
    expect(same(render(s, 1024), file), "last change only: the export's block size does not matter");
    host::HostOptions o;  // small buffers: with "Process maximum size buffers" off it gets each change in a block of its own
    o.maxBuffers = false;
    host::setHostOptions(kVst3Synth, o);
    const std::vector<float> cut = render(s, 512);
    bool all = same(cut, render(inControlBlocks(s), 512));
    for (int host : {64, 128, 256, 480, 1024}) all = same(play(s, host).left, cut) && all;
    host::setHostOptions(kVst3Synth, host::HostOptions{});
    expect(all && peak(cut) > 0.05f, "last change only, buffers cut at each change: playback in buffers from 64 up is what the export writes");
  }

  for (const auto& [name, instrument, effect] : {std::array<std::string, 3>{"effect", kClapSynth, kClapGain}, {"instrument", kClapSynth, ""}}) {
    Song s = song(instrument, effect);
    std::vector<AutoPoint> pts{{0, 0.3f}};
    for (int k = 0; k < 700; ++k)
      for (const auto& [frame, value] : {std::pair<int, float>{56, 0.8f}, {248, 0.3f}}) {
        const double tick = (k * 256 + frame) / 250.0;  // 120 BPM at 48 kHz: 250 frames a tick
        AutoPoint q{static_cast<Tick>(tick), value};
        q.frac = static_cast<float>(tick - std::floor(tick)), q.shape = AutoShape::Hold;
        pts.push_back(q);
      }
    s.automations[0].points = std::move(pts);
    const Played a = play(s, 1024), g = play(inControlBlocks(s), 1024);
    expect(same(a.left, g.left) && peak(a.left) > 0.05f, name + ": a value back at each block's start: the samples of control blocks");
    expect(a.blocks < g.blocks / 3, name + ": ... in blocks of 256");
  }

  {
    Song s = song(kClapSynth, "");
    s.surround.layout = SurroundLayout::S51;
    s.mixer[0].slots[0].plugin = defaultPluginState(kClapGain);
    s.automations[0].owner = slotParam(s.masterId(), 0, 0).owner;
    s.automations[0].index = slotParam(s.masterId(), 0, 0).index;
    const Played a = play(s, 1024), g = play(inControlBlocks(s), 1024);
    expect(same(a.left, g.left) && peak(a.left) > 0.05f, "surround Master effect: the samples of control blocks");
    expect(a.blocks < g.blocks / 3, "surround Master effect: in blocks of 256");
  }

  {
    host::setChildExecutable(GRIDLINE_CLI_EXE);
    host::sandboxTestWaitForAnswers(true);
    host::setRunInSandbox(kClapSynth, true);
    const Song s = song(kClapSynth, "");
    const Played a = play(s, 1024), g = play(inControlBlocks(s), 1024);
    host::setRunInSandbox(kClapSynth, false);
    host::sandboxTestWaitForAnswers(false);
    expect(a.early > 0, "own process: blocks handed over early");
    expect(same(a.left, g.left) && peak(a.left) > 0.05f, "own process: the samples of control blocks");
  }

  {
    Song s = song(kClapSynth, kClapGain);
    AutomationClip under = s.automations[0];
    under.id = kNoId, under.loop = 0;
    under.points = {{0, 0.1f}, {90, 0.9f}, {190, 0.2f}, {380, 0.8f}};
    s.patterns[0].automation.push_back(under);
    s.automations[0].points = {{0, 0.4f}, {768, 0.4f}};
    const Played a = play(s, 1024), g = play(inControlBlocks(s), 1024);
    expect(same(a.left, g.left) && peak(a.left) > 0.05f, "a clip over a pattern's automation: the samples of control blocks");
  }

  {
    Song s = song(kClapSynth, kClapGain);
    Marker seven;
    seven.pos = 385, seven.timeSigNum = 7, seven.timeSigDen = 8;
    s.markers = {seven};
    const Played a = play(s, 1024), g = play(inControlBlocks(s), 1024);
    expect(same(a.left, g.left) && peak(a.left) > 0.05f, "a meter change off the control grid: the samples of control blocks");
  }

  {  // commands that move the song arrive at the start of a block already chosen as a long one
    const Song s = song(kClapSynth, kClapGain);
    const ObjectId pat = s.patterns[0].id;
    const std::pair<const char*, Step> moves[] = {
        {"to pattern mode while playing", [pat](AudioEngine& e, int i) { if (i == 51200) e.setPattern(pat), e.setMode(PlayMode::Pattern); }},
        {"a jump on the next beat", [](AudioEngine& e, int i) { if (i == 51200) e.jumpTo(480, 96); }},
        {"a loop range set while playing", [](AudioEngine& e, int i) { if (i == 51200) e.setLoopRange(96, 209), e.setLooping(true); }},
    };
    for (const auto& [name, at] : moves) {
      const Played a = play(s, 1024, at), g = play(inControlBlocks(s), 1024, at);
      expect(same(a.left, g.left) && peak(a.left) > 0.05f, std::string(name) + ": the samples of control blocks");
    }
  }

  {
    platform::setEnv("GRIDLINE_TEST_VST3_RAMP", "1");
    Song s = song(kClapSynth, kVst3Gain);
    std::vector<AutoPoint> pts;
    for (int k = 0; k < 24; ++k) {
      AutoPoint q{static_cast<Tick>(k * 31), k % 2 ? 0.8f : 0.2f};
      q.shape = AutoShape::Hold;
      pts.push_back(q);
    }
    s.automations[0].points = pts;
    const Played a = play(s, 1024), g = play(inControlBlocks(s), 1024);
    expect(same(a.left, g.left) && peak(a.left) > 0.05f, "VST3 that ramps between points: a jump stays a jump");
    platform::unsetEnv("GRIDLINE_TEST_VST3_RAMP");
  }

  {  // nothing plays: the synth rests, and its lane moves only inside one block, six seconds in
    Song s = song(kClapSynth, "");
    s.patterns[0].notes.clear();
    constexpr int kAt = 6 * 187;
    std::vector<AutoPoint> pts{{0, 0.3f}};
    for (const auto& [frame, value] : {std::pair<int, float>{56, 0.8f}, {120, 0.3f}}) {
      const double tick = (kAt * 256 + frame) / 250.0;
      AutoPoint q{static_cast<Tick>(tick), value};
      q.frac = static_cast<float>(tick - std::floor(tick)), q.shape = AutoShape::Hold;
      pts.push_back(q);
    }
    s.automations[0].points = std::move(pts);
    s.playlist.back().length = 2400;
    ProgramBuilder b;
    b.setSampleRate(kRate);
    AudioEngine e(kRate);
    e.setThreads(1);
    const auto prog = b.build(s);
    e.setProgram(prog);
    e.setMode(PlayMode::Song);
    e.play();
    const ChannelRuntime& rt = *prog->channels[0].rt;
    std::vector<float> L(256), R(256);
    for (int k = 0; k < kAt; ++k) e.process(L.data(), R.data(), 256);
    const uint64_t ran = rt.runBlocks.load();
    expect(rt.resting && rt.restBlocks.load() > 0, "a silent instrument rests while its lane holds still");
    for (int k = 0; k < 3; ++k) e.process(L.data(), R.data(), 256);
    expect(rt.runBlocks.load() > ran, "a change inside a block wakes it");
  }

  {  // the gain's process is busy while its lane ends: the changes kept for it go in their order
    platform::setEnv("GRIDLINE_TEST_PLUGIN_FAULT", "slow:30000");
    host::setChildExecutable(GRIDLINE_CLI_EXE);
    host::setRunInSandbox(kClapGain, true);
    Song s = song(kClapSynth, kClapGain);
    s.playlist.erase(s.playlist.begin() + 1);
    s.automations[0].points = {{0, 0.9f}, {40, 0.2f}};
    s.playlist.back().length = 700;
    ProgramBuilder b;
    b.setSampleRate(kRate);
    AudioEngine e(kRate);
    e.setThreads(1);
    e.setProgram(b.build(s));
    e.setMode(PlayMode::Song);
    e.play();
    const auto rt = b.effectRuntime(s.mixer[1].id, 0);
    host::HostedInstance* hi = rt && rt->fx ? host::hostedInstance(rt->fx.get()) : nullptr;
    std::vector<float> L(256), R(256);
    for (int k = 0; k < 60; ++k) {
      if (k >= 45) std::this_thread::sleep_for(std::chrono::milliseconds(60));
      e.process(L.data(), R.data(), 256);
      host::UiUpdate u;
      if (hi) hi->pumpUi(u);
    }
    const double level = hi && hi->sandboxed() ? hi->backend()->paramNormalized(hi->hostedClass().params[0].id) : -1;
    host::setRunInSandbox(kClapGain, false);
    platform::unsetEnv("GRIDLINE_TEST_PLUGIN_FAULT");
    std::printf("# late process: the plugin's level %g, the lane ends on 0.2\n", level);
    expect(std::fabs(level - 0.2) < 1e-4, "own process, late: ends on the lane's last value");
  }

  {
    const Song s = song(kClapSynth, kVst2Level);
    const Played a = play(s, 1024), g = play(inControlBlocks(s), 1024);
    expect(same(a.left, g.left) && peak(a.left) > 0.05f, "VST2: the samples of control blocks");
    expect(a.blocks == g.blocks, "VST2: in control blocks");
  }

  for (const auto& [name, base] : {std::pair<std::string, Song>{"a plugin's parameter", song(kClapSynth, kClapGain)}, {"a MIDI controller", controllerSong(kClapSynth, "", 20)}}) {
    Song s = base;  // a clip whose curve starts again inside long blocks
    s.automations[0].points = {{0, 0.1f}, {95, 0.9f}};
    s.automations[0].loop = 95;
    for (Clip& c : s.playlist)
      if (c.kind == ClipKind::Automation) c.loop = true;
    const Played p = play(s, 1024);
    expect(p.blocks <= kRate * 3 / 256 + 16 && same(p.left, play(inControlBlocks(s), 1024).left), "a looping automation clip on " + name + ": blocks of 256, the samples of control blocks (" + std::to_string(p.blocks) + ")");
  }

  {  // lanes that hold still: a jump inside a long buffer, and the song loop's end
    Song s = song(kClapSynth, kClapGain);
    s.automations[0].points = {{0, 0.2f}, {200, 0.2f}, {200, 0.8f}, {760, 0.8f}};
    const Step jump = [](AudioEngine& e, int i) {
      if (i == 20480) e.jumpTo(384, 96);
    };
    expect(same(play(s, 1024, jump).left, play(inControlBlocks(s), 1024, jump).left), "a jump between two values that hold: the samples of control blocks");
    Song c = controllerSong("gl.midiout", "");
    c.automations[0].points = s.automations[0].points;
    expect(messages(c, 1024, false, jump) == messages(inControlBlocks(c), 1024, false, jump), "MIDI controller: the same after a jump between two values that hold");

    Song l = song(kVst3Synth, "");
    const Step range = [](AudioEngine& e, int i) {
      if (i == 0) e.setLoopRange(0, 380);
    };
    expect(same(play(l, 256, range, true).left, play(l, 1024, range, true).left), "before a loop's end a plugin that reads a block's last value sounds the same in every buffer size");
  }

  controllers();

  {
    const Song s = song(kClapSynth, kClapGain), grid = inControlBlocks(s);
    expect(same(play(s, 1024, {}, true).left, play(grid, 1024, {}, true).left), "a loop plays the same");
    const Step jump = [](AudioEngine& e, int frame) {
      if (frame == 1024 * 40) e.setPosition(500);
    };
    expect(same(play(s, 1024, jump).left, play(grid, 1024, jump).left), "a jump plays the same");
    const Step stop = [](AudioEngine& e, int frame) {
      if (frame == 1024 * 30) e.stop();
      if (frame == 1024 * 50) e.play();
    };
    expect(same(play(s, 1024, stop).left, play(grid, 1024, stop).left), "stop and play again play the same");
    expect(same(play(s, 300).left, play(grid, 300).left), "an odd buffer size plays the same");
  }
  return finish();
}
