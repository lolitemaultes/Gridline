// Gridline — K-477 H5 (R13): the per-plugin "Send song chords" switch (plugin window > Settings, HostOptions):
//  1. on by default: the test plugin (GridlineTest.vst3, tests/vst3/Probe.h) gets the chord lane's chord;
//  2. off for its type: no kChordValid, the rest of the context unchanged;
//  3. the switch is saved only when off, and reads back.
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Document.h"
#include "core/Harmony.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"
#include "host/Dylib.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/vst3/Vst3Module.h"
#include "host/vst3/Vst3Scan.h"
#include "vst3/Probe.h"

using namespace gl;
namespace sv = Steinberg::Vst;

namespace {

std::string gDir;  // the test's own config folder
const std::string kBundle = GRIDLINE_TESTPLUG_BUNDLE;
const std::string kGain = "vst3:47524944" "4C494E45" "54535931" "00000003";

GridlineVst3Probe* probe() {
  const std::string bin = vst3::bundleBinaryPath(kBundle);
  void* h = host::dl::loaded(bin);
  if (!h) h = host::dl::open(bin, nullptr, true);
  void* f = h ? host::dl::sym(h, "gridline_vst3_probe") : nullptr;
  return f ? host::toFunction<GridlineVst3Probe* (*)()>(f)() : nullptr;
}

// Plays `s` (48 kHz, blocks of 256) from `from` and returns the chord context the effect saw in the block
// at `at` ticks (a few blocks in, so the hosted instance has started).
sv::ProcessContext seen(GridlineVst3Probe* pr, const Song& s, PlayMode mode, Tick at) {
  ProgramBuilder b;
  b.setSampleRate(48000);
  AudioEngine e(48000);
  e.setRestInstruments(false);
  e.setProgram(b.build(s));
  e.setLooping(false);
  e.setMode(mode);
  if (mode == PlayMode::Pattern) e.setPattern(s.patterns[0].id);
  e.setPosition(at);
  std::vector<float> L(256), R(256);
  e.play();
  for (int k = 0; k < 4; ++k) {
    e.setPosition(at);
    e.process(L.data(), R.data(), 256);
  }
  return pr->gainContext;
}

void testSwitch() {
  GridlineVst3Probe* pr = probe();
  expect(pr != nullptr, "the test plugin's probe loads");
  if (!pr) return;
  expect(host::HostOptions{}.sendChords, "1: Send song chords is on by default");
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  d.setSlotPlugin(d.song().mixer[1].id, 0, kGain);
  d.editHarmony("chords", [&](Harmony& h, Song& ids) { harmony::typeChords(h, ids, 0, bar, "C Am"); });
  const sv::ProcessContext on = seen(pr, d.song(), PlayMode::Song, bar / 2);
  expect((on.state & sv::ProcessContext::kChordValid) && on.chord.chordMask == 0x48, "1: on: the plugin gets C major");
  host::HostOptions o = host::hostOptions(kGain);
  o.sendChords = false;
  host::setHostOptions(kGain, o);
  const sv::ProcessContext off = seen(pr, d.song(), PlayMode::Song, bar / 2);
  expect(!(off.state & sv::ProcessContext::kChordValid) && (off.state & sv::ProcessContext::kTempoValid), "2: off: no chord sent (tempo still sent)");
  expect(!host::hostOptions(kGain).sendChords && host::HostOptions{} != o, "3: the switch is kept per plugin type and differs from the defaults");
  // the settings file: read back into a cleared store, then on again leaves no key
  const std::string file = host::pluginPrefsFile();
  auto text = [&] {
    std::ifstream in(file);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
  };
  expect(text().find("\"sendChords\"") != std::string::npos, "3: off is written to the plugin settings file");
  host::loadPluginPrefs(gDir);
  expect(!host::hostOptions(kGain).sendChords, "3: and reads back off");
  o.sendChords = true;
  host::setHostOptions(kGain, o);
  expect(text().find("\"sendChords\"") == std::string::npos, "3: on (the default) is not written");
  const sv::ProcessContext back = seen(pr, d.song(), PlayMode::Song, bar + bar / 2);
  expect((back.state & sv::ProcessContext::kChordValid) && back.chord.keyNote == 9, "3: on again: A minor in bar 2");
}

}  // namespace

int main() {
  gDir = gl::test::hermeticTestEnv("k477_r13");
  host::loadPluginPrefs(gDir);
  vst3::ScanResult r = vst3::scanBundleInProcess(kBundle);
  expect(r.ok, "the test bundle scans");
  host::registerScanResult(r);
  testSwitch();
  return finish();
}
