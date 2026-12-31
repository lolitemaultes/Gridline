// Gridline — K-477 H2: the piano roll's chord help.
//  1. snapToPcMask: nearest chord tone within 6 semitones, ties down, unchanged without a chord;
//  2. toneRole: root, 3rd, 5th, 7th, extensions, altered fifths, a slash bass, notes outside the chord;
//  3. voiceFrom: the lane chord stamped from a clicked key (bass at or below it, each tone once above);
//  4. the engine snaps incoming MIDI notes to the chord at the playhead in song mode (a channel that only
//     plays E sounds when F is played over C), falls back to the scale snap where the song has no chord,
//     and a key held across a chord change releases the pitch it sounded (no stuck note);
//  5. (coordinator review of H2) two MIDI channels holding the same key across a chord change each release
//     their own pitch (the snap map is per channel and key); two keys snapped to one pitch (E and F on F
//     over an F chord; D and D# on D with the C major scale snap) keep it sounding until the last key is up;
//     with the sustain pedal (key down, pedal down, key up, pedal up) the snapped pitch sounds while the pedal
//     is down and is released with it (chord snap across a chord change, and two keys on one pitch).
#include <algorithm>
#include <cmath>
#include <vector>
#include "Check.h"
#include "core/ChordSymbol.h"
#include "core/Document.h"
#include "core/Harmony.h"
#include "core/HarmonySpan.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"

using namespace gl;

namespace {

harmony::ChordSpell sp(const char* s) {
  harmony::ChordSpell c;
  harmony::parse(s, c);
  return c;
}

uint16_t maskOf(const char* sym) {
  uint16_t m = 0;
  const auto pcs = harmony::pitchClasses(sp(sym));
  for (int k = 0; k < 12; ++k)
    if (pcs[static_cast<size_t>(k)]) m = static_cast<uint16_t>(m | (1u << k));
  return m;
}

void testSnap() {
  const uint16_t c = maskOf("C");  // C E G
  expect(snapToPcMask(61, c) == 60 && snapToPcMask(62, c) == 60 && snapToPcMask(63, c) == 64 && snapToPcMask(66, c) == 67,
         "1: nearest chord tone, ties down (D goes to C)");
  expect(snapToPcMask(64, c) == 64 && snapToPcMask(61, 0) == 61, "1: a chord tone stays; no chord, no change");
  expect(snapToPcMask(0, maskOf("B")) == 3, "1: at the low edge only upward tones are taken (C to D#)");
  expect(snapToPcMask(127, c) == 127 && snapToPcMask(126, c) == 127, "1: the top edge stays in range");
}

void testRoles() {
  expect(harmony::toneRole(sp("C"), 60) == "root" && harmony::toneRole(sp("C"), 64) == "3rd" && harmony::toneRole(sp("C"), 67) == "5th",
         "2: C: root, 3rd, 5th");
  expect(harmony::toneRole(sp("Am"), 72) == "3rd", "2: Am: C is the (minor) 3rd");
  expect(harmony::toneRole(sp("G7"), 65) == "7th" && harmony::toneRole(sp("Cmaj7"), 71) == "7th", "2: sevenths");
  expect(harmony::toneRole(sp("Bdim"), 65) == "flat 5th" && harmony::toneRole(sp("Caug"), 68) == "sharp 5th", "2: altered fifths");
  expect(harmony::toneRole(sp("C9"), 62) == "9th" && harmony::toneRole(sp("C7(b9)"), 61) == "flat 9th", "2: ninths");
  expect(harmony::toneRole(sp("C/Bb"), 58) == "bass", "2: a slash bass outside the chord is the bass");
  expect(harmony::toneRole(sp("C"), 62).empty() && harmony::toneRole(sp("C"), 65).empty(), "2: D and F are outside C");
}

void testVoicing() {
  const std::vector<int> c = harmony::voiceFrom(sp("C"), 62);  // clicked D4 (62): C4 below it is the bass
  expect((c == std::vector<int>{60, 64, 67}), "3: C from a clicked D: C E G from the C at or below");
  expect((harmony::voiceFrom(sp("Am"), 57) == std::vector<int>{57, 60, 64}), "3: Am from a clicked A: A C E");
  expect((harmony::voiceFrom(sp("F/A"), 60) == std::vector<int>{57, 60, 65}), "3: F/A: the bass A is the lowest note, then C F");
  expect((harmony::voiceFrom(sp("G7"), 55) == std::vector<int>{55, 59, 62, 65}), "3: G7: four tones");
  expect(!harmony::voiceFrom(sp("C"), 3).empty() && harmony::voiceFrom(sp("C"), 3).front() == 0, "3: the bottom of the range");
}

// A synth that only plays E (64), song mode at `at`; plays `in` through the MIDI input.
struct Rig {
  Song song;
  ProgramBuilder b;
  AudioEngine eng{48000};
  ObjectId ch = kNoId;
  std::vector<float> L = std::vector<float>(256), R = std::vector<float>(256);
  explicit Rig(bool chords, int lo = 64, int hi = 64) {
    Document d(makeEmptySong());
    const Tick bar = d.song().barTicks();
    if (chords)
      d.editHarmony("chords", [&](Harmony& h, Song& ids) {
        harmony::typeChords(h, ids, 0, bar, "C F");
        harmony::typeChords(h, ids, 3 * bar, bar, "C");
      });
    song = d.song();
    Channel c;
    c.id = song.allocateId();
    c.plugin = defaultPluginState("gl.synth");
    c.mixerTrack = song.masterId();
    c.keyLo = lo;
    c.keyHi = hi;
    song.channels.push_back(c);
    ch = c.id;
    b.setSampleRate(48000);
    eng.setProgram(b.build(song));
    eng.setMidiTarget(ch);
    eng.setMode(PlayMode::Song);
    eng.setLooping(false);
  }
  float run(int blocks) {
    float pk = 0;
    for (int k = 0; k < blocks; ++k) {
      eng.process(L.data(), R.data(), 256);
      for (float v : L) pk = std::max(pk, std::fabs(v));
    }
    return pk;
  }
};

void testEngineChordSnap() {
  {
    Rig r(true);
    r.eng.setPosition(r.song.barTicks() / 4);
    r.eng.play();
    r.run(2);
    r.eng.setMidiChordSnap(false);
    r.eng.midiEvent(0x90, 65, 100);  // F over C, no snap: outside the channel's range
    expect(r.run(20) == 0.0f, "4: snap off: F stays F (silent on an E-only channel)");
    r.eng.midiEvent(0x80, 65, 0);
    r.run(40);
  }
  {
    Rig r(true);
    r.eng.setPosition(r.song.barTicks() / 4);
    r.eng.play();
    r.run(2);
    r.eng.setMidiChordSnap(true);
    r.eng.midiEvent(0x90, 65, 100);  // F over C snaps down to E
    expect(r.run(20) > 0.001f, "4: snap on: F played over C sounds as E");
    // The key is still held when the song reaches F (bar 2); its note-off must release the E it sounded.
    r.eng.setPosition(r.song.barTicks() + r.song.barTicks() / 4);
    r.run(2);
    r.eng.midiEvent(0x80, 65, 0);
    r.run(200);  // the synth's release
    expect(r.run(20) < 1e-4f, "4: a key held across a chord change releases the note it sounded (nothing stuck)");
  }
  {
    Rig r(true);
    r.eng.setPosition(2 * r.song.barTicks() + r.song.barTicks() / 4);  // bar 3: no chord
    r.eng.play();
    r.run(2);
    r.eng.setMidiChordSnap(true);
    r.eng.setMidiScaleSnap(0, 0xAB5);
    r.eng.midiEvent(0x90, 63, 100);  // D# with no chord: the C major scale snap (D# -> D, outside E)...
    const float noChord = r.run(20);
    r.eng.midiEvent(0x80, 63, 0);
    r.run(200);
    expect(noChord == 0.0f, "4: where the song has no chord, the scale snap applies (D# goes to D, not E)");
  }
  {
    Rig r(true);
    r.eng.setMode(PlayMode::Pattern);
    r.eng.setPosition(r.song.barTicks() / 4);
    r.eng.play();
    r.run(2);
    r.eng.setMidiChordSnap(true);
    r.eng.midiEvent(0x90, 65, 100);
    expect(r.run(20) == 0.0f, "4: pattern mode: no chord snap (the pattern has no place in the song)");
  }
}

void testSharedPitches() {
  {  // two channels, one key, a chord change between their note-ons
    Rig r(true, 64, 65);  // the channel plays E and F only
    r.eng.setPosition(r.song.barTicks() / 4);
    r.eng.play();
    r.run(2);
    r.eng.setMidiChordSnap(true);
    r.eng.midiEvent(0x90, 63, 100);  // channel 1: D# over C -> E
    r.run(4);
    r.eng.setPosition(r.song.barTicks() + r.song.barTicks() / 4);  // now over F
    r.run(2);
    r.eng.midiEvent(0x91, 63, 100);  // channel 2: D# over F -> F
    expect(r.run(10) > 0.001f, "5: two channels hold D#: E and F sound");
    r.eng.midiEvent(0x80, 63, 0);  // channel 1 lets go (its E)
    r.eng.midiEvent(0x81, 63, 0);  // channel 2 lets go (its F)
    r.run(200);
    expect(r.run(20) < 1e-4f, "5: both channels release their own pitch: nothing stuck");
  }
  {  // two keys on one pitch: chord snap (E and F both land on F over F)
    Rig r(true, 65, 65);
    r.eng.setPosition(r.song.barTicks() + r.song.barTicks() / 4);
    r.eng.play();
    r.run(2);
    r.eng.setMidiChordSnap(true);
    r.eng.midiEvent(0x90, 64, 100);  // E -> F
    r.eng.midiEvent(0x90, 65, 100);  // F
    r.run(10);
    r.eng.midiEvent(0x80, 64, 0);  // E up: F is still held by the F key
    r.run(200);
    expect(r.run(20) > 0.001f, "5: chord snap: F keeps sounding while its other key is held");
    r.eng.midiEvent(0x80, 65, 0);
    r.run(200);
    expect(r.run(20) < 1e-4f, "5: chord snap: the last key up releases it");
  }
  {  // the same with the scale snap (D and D# both land on D in C major)
    Rig r(false, 62, 62);
    r.eng.play();
    r.run(2);
    r.eng.setMidiScaleSnap(0, 0xAB5);
    r.eng.midiEvent(0x90, 62, 100);
    r.eng.midiEvent(0x90, 63, 100);  // D# -> D
    r.run(10);
    r.eng.midiEvent(0x80, 63, 0);
    r.run(200);
    expect(r.run(20) > 0.001f, "5: scale snap: D keeps sounding while its other key is held");
    r.eng.midiEvent(0x80, 62, 0);
    r.run(200);
    expect(r.run(20) < 1e-4f, "5: scale snap: the last key up releases it");
  }
}

void testSustainPedal() {
  {  // chord snap: D# over C sounds E; the song moves to F; key up under the pedal, then pedal up
    Rig r(true, 64, 64);
    r.eng.setPosition(r.song.barTicks() / 4);
    r.eng.play();
    r.run(2);
    r.eng.setMidiChordSnap(true);
    r.eng.midiEvent(0x90, 63, 100);
    r.run(4);
    r.eng.setPosition(r.song.barTicks() + r.song.barTicks() / 4);
    r.run(2);
    r.eng.midiEvent(0xB0, 64, 127);  // pedal down
    r.eng.midiEvent(0x80, 63, 0);    // key up
    r.run(200);
    expect(r.run(20) > 0.001f, "5: pedal: the snapped E sounds on while the pedal is down (no early cut)");
    r.eng.midiEvent(0xB0, 64, 0);  // pedal up
    r.run(200);
    expect(r.run(20) < 1e-4f, "5: pedal: pedal up releases the E its key sounded (nothing stuck)");
  }
  {  // two keys on one pitch (E and F on F over F) under the pedal
    Rig r(true, 65, 65);
    r.eng.setPosition(r.song.barTicks() + r.song.barTicks() / 4);
    r.eng.play();
    r.run(2);
    r.eng.setMidiChordSnap(true);
    r.eng.midiEvent(0x90, 64, 100);
    r.eng.midiEvent(0x90, 65, 100);
    r.run(4);
    r.eng.midiEvent(0xB0, 64, 127);
    r.eng.midiEvent(0x80, 64, 0);
    r.eng.midiEvent(0x80, 65, 0);
    r.run(200);
    expect(r.run(20) > 0.001f, "5: pedal: F (two keys) sounds on with both keys up while the pedal is down");
    r.eng.midiEvent(0xB0, 64, 0);
    r.run(200);
    expect(r.run(20) < 1e-4f, "5: pedal: pedal up releases it (nothing stuck)");
  }
}

}  // namespace

int main() {
  testSnap();
  testRoles();
  testVoicing();
  testEngineChordSnap();
  testSharedPitches();
  testSustainPedal();
  return finish();
}
