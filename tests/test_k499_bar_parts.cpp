// Gridline - K-499 batch 3 (GitHub #93 items 6 and 7):
//  - the control bar's chord readout (core/BarChord.h): held notes first, else the chord lane at the play
//    position, else the notes sounding there while playing (song clips, looping passes, a pattern), "-";
//  - the Corners setting (core/LayoutStyle.h): Square / Default / Round as x0 / x1 / x2 of each layout's
//    corners in Studio, Clips and Smooth; the Tracker keeps its own look in all three; other values read as Default.
#include <string>
#include "Check.h"
#include "core/BarChord.h"
#include "core/Harmony.h"
#include "core/LayoutStyle.h"

using namespace gl;
using layout::Preset;

namespace {

ObjectId addPattern(Song& s, int bars) {
  Pattern p;
  p.id = s.allocateId();
  p.name = "P";
  p.bars = bars;
  p.stepsPerBar = 16;
  s.patterns.push_back(p);
  return p.id;
}

void addNote(Song& s, ObjectId pat, ObjectId channel, Tick start, Tick length, int pitch) {
  for (Pattern& p : s.patterns)
    if (p.id == pat) {
      Note n;
      n.start = start, n.length = length, n.pitch = pitch;
      p.notes[channel].push_back(n);
    }
}

Clip& addClip(Song& s, ObjectId pat, Tick start, Tick length) {
  Clip c;
  c.id = s.allocateId();
  c.pattern = pat;
  c.start = start;
  c.length = length;
  s.playlist.push_back(c);
  return s.playlist.back();
}

}  // namespace

int main() {
  // ---- the chord's name ----
  expect(barchord::nameOf({60, 64, 67}) == "C", "C E G: C");
  expect(barchord::nameOf({57, 60, 64, 67}) == "Am7", ("A C E G: Am7 (" + barchord::nameOf({57, 60, 64, 67}) + ")").c_str());
  expect(barchord::nameOf({64, 67, 72}) == "C/E", ("E G C: C over E (" + barchord::nameOf({64, 67, 72}) + ")").c_str());
  expect(barchord::nameOf({60}).empty() && barchord::nameOf({60, 72}).empty() && barchord::nameOf({}).empty(), "one pitch class is no chord");
  expect(barchord::nameOf({60, 61, 62, 63}).empty(), "a cluster the vocabulary does not know is no chord");

  Song s;
  const Tick bar = s.barTicks();
  const ObjectId pat = addPattern(s, 1);
  const ObjectId ch = 7;
  addNote(s, pat, ch, 0, bar / 2, 62);           // D F A in the first half of the bar
  addNote(s, pat, ch, 0, bar / 2, 65);
  addNote(s, pat, ch, 0, bar / 2, 69);
  addNote(s, pat, ch, bar / 2, bar / 2, 67);     // G B D in the second half
  addNote(s, pat, ch, bar / 2, bar / 2, 71);
  addNote(s, pat, ch, bar / 2, bar / 2, 74);
  Clip& c = addClip(s, pat, 4 * bar, 2 * bar);
  c.loop = true;  // plays the one-bar pattern twice

  // ---- the notes sounding in the song ----
  expect(barchord::songPitchesAt(s, 4 * bar) == std::vector<int>({62, 65, 69}), "the clip's notes at its start");
  expect(barchord::songPitchesAt(s, 5 * bar + bar / 2 + 1) == std::vector<int>({67, 71, 74}), "its second pass");
  expect(barchord::songPitchesAt(s, 3 * bar).empty() && barchord::songPitchesAt(s, 6 * bar).empty(), "nothing before or after it");
  barchord::Input in;
  in.playing = true;
  in.at = 4 * bar + 1;
  expect(barchord::readout(s, in) == "Dm", "playing: the chord the sounding notes make");
  in.at = 5 * bar + bar / 2;
  expect(barchord::readout(s, in) == "G", "playing: the next chord, on the loop's second pass");
  in.playing = false;
  expect(barchord::readout(s, in) == "-", "stopped, no chord lane and nothing held: -");
  // ---- held notes come first ----
  in.held = {60, 64, 67};
  expect(barchord::readout(s, in) == "C", "a held chord");
  in.playing = true;
  expect(barchord::readout(s, in) == "C", "a held chord wins over the song's");
  in.held = {60};
  expect(barchord::readout(s, in) == "G", "one held key is no chord: the song's chord shows");
  in.held.clear();
  // ---- the chord lane at the play position ----
  harmony::ChordSpell spell;
  expect(harmony::parse("Fmaj7", spell), "parse Fmaj7");
  placeChord(s.harmony, s, 5 * bar, bar, spell);
  expect(barchord::readout(s, in) == harmony::format(spell), ("the chord lane's chord at the position (" + barchord::readout(s, in) + ")").c_str());
  in.playing = false;
  expect(barchord::readout(s, in) == harmony::format(spell), "the chord lane shows while stopped too");
  in.at = 4 * bar;
  expect(barchord::readout(s, in) == "-", "stopped, before the lane's chord: -");
  // ---- muted clips and notes, pattern mode ----
  c.muted = true;
  in.playing = true;
  expect(barchord::readout(s, in) == "-", "a muted clip sounds no chord");
  c.muted = false;
  in.songTime = false;
  in.pattern = pat;
  in.at = 3 * bar + bar / 2 + 2;  // (wrapped into the pattern's bar)
  expect(barchord::readout(s, in) == "G", "pattern mode: the pattern's notes at its own position");
  in.pattern = kNoId;
  expect(barchord::readout(s, in) == "-", "pattern mode: no pattern, no chord");

  // ---- the Corners setting: x0 / x1 / x2 of each layout's own corners ----
  expect(layout::cornerScale(0) == 0.0f && layout::cornerScale(1) == 1.0f && layout::cornerScale(2) == 2.0f, "Square, Default, Round");
  expect(layout::cornerScale(-1) == 1.0f && layout::cornerScale(3) == 1.0f && layout::cornerScale(0.5) == 1.0f, "any other value reads as Default");
  for (Preset p : {Preset::Studio}) {  // (K-534: Clips and Smooth had Studio's style; the Tracker keeps its own corners)
    const layout::Style& st = layout::style(p);
    const std::string n = layout::id(p);
    expect(layout::cornerFactor(st, 1) == 1.0f, (n + ": Default keeps the corners as they are").c_str());
    expect(layout::cornerFactor(st, 0) == 0.0f, (n + ": Square").c_str());
    expect(layout::cornerFactor(st, 2) == 2.0f, (n + ": Round doubles them").c_str());
  }
  for (double v : {0.0, 1.0, 2.0, 7.0})
    expect(layout::cornerFactor(layout::style(Preset::Tracker), v) == 1.0f, "the Tracker keeps its own look in all three settings");
  return finish();
}
