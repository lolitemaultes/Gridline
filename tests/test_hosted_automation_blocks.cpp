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
//   - A VST3 plugin that ramps from point to point jumps where the lane jumps.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Automation.h"
#include "core/Document.h"
#include "core/Params.h"
#include "core/Platform.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"
#include "engine/Render.h"
#include "host/Backend.h"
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
    for (int host : {256, 512, 1024}) expect(same(play(s, host).left, file), "last change only: playback in buffers of " + std::to_string(host) + " is what the export writes");
    expect(same(render(s, 1024), file), "last change only: the export's block size does not matter");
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
