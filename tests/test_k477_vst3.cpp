// Gridline — K-477 H1: a hosted VST3 plug-in gets the song's chord lane in ProcessContext::chord
// (Steinberg::Vst::Chord, flag kChordValid). Uses only the in-tree test plugin (GridlineTest.vst3,
// tests/vst3/TestPlugin.cpp), whose effect records the last ProcessContext it was given (tests/vst3/Probe.h).
//  1. a song without chords: no kChordValid;
//  2. song mode over C | Am | F/A: the field follows the chord at the block (C 0x48, Am 0x44, F/A with A as
//     the lowest note);
//  3. pattern mode: no kChordValid (the pattern has no place in the song);
//  4. a stretch of the song with no chord (a gap): no kChordValid.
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
#include "host/vst3/Vst3Module.h"
#include "host/vst3/Vst3Scan.h"
#include "vst3/Probe.h"

using namespace gl;
namespace sv = Steinberg::Vst;

namespace {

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

void testChordField() {
  GridlineVst3Probe* pr = probe();
  expect(pr != nullptr, "the test plugin's probe loads");
  if (!pr) return;
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  d.setSlotPlugin(d.song().mixer[1].id, 0, kGain);

  const sv::ProcessContext none = seen(pr, d.song(), PlayMode::Song, bar);
  expect(pr->gainBlocks > 0, "the effect runs");
  expect(!(none.state & sv::ProcessContext::kChordValid), "1: no chords in the song: no chord sent");

  d.editHarmony("chords", [&](Harmony& h, Song& ids) {
    harmony::typeChords(h, ids, 0, bar, "C Am F/A");
    harmony::typeChords(h, ids, 5 * bar, bar, "G");  // bar 4 has no chord
  });
  const Song& s = d.song();
  const sv::ProcessContext c = seen(pr, s, PlayMode::Song, bar / 2);
  expect((c.state & sv::ProcessContext::kChordValid) && c.chord.keyNote == 0 && c.chord.rootNote == 0 && c.chord.chordMask == 0x48,
         "2: bar 1: C major (key note C, lowest C, mask 0x48)");
  const sv::ProcessContext a = seen(pr, s, PlayMode::Song, bar + bar / 2);
  expect((a.state & sv::ProcessContext::kChordValid) && a.chord.keyNote == 9 && a.chord.rootNote == 9 && a.chord.chordMask == 0x44,
         "2: bar 2: A minor (mask 0x44)");
  const sv::ProcessContext f = seen(pr, s, PlayMode::Song, 2 * bar + bar / 2);
  expect((f.state & sv::ProcessContext::kChordValid) && f.chord.keyNote == 5 && f.chord.rootNote == 9 && f.chord.chordMask == 0x48,
         "2: bar 3: F/A (key note F, lowest note A)");
  const sv::ProcessContext p = seen(pr, s, PlayMode::Pattern, bar / 2);
  expect(!(p.state & sv::ProcessContext::kChordValid), "3: pattern mode: no chord sent");
  const sv::ProcessContext gap = seen(pr, s, PlayMode::Song, 4 * bar + bar / 2);
  expect(!(gap.state & sv::ProcessContext::kChordValid), "4: a stretch with no chord: no chord sent");
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k477_vst3");
  vst3::ScanResult r = vst3::scanBundleInProcess(kBundle);
  expect(r.ok, "the test bundle scans");
  host::registerScanResult(r);
  testChordField();
  return finish();
}
