// Gridline — K-560: a song as written music: what the sheet music and the MusicXML file are made from (no drawing code).
//
// The arrangement's notes as they play (clips, their repeats, cuts, transposes and delays), each channel with its own
// clef; its keys and metres, each from the bar line it starts at; the chords and the words. Song time counts from where
// the music begins.
#pragma once
#include <string>
#include <vector>
#include "Engrave.h"
#include "Harmony.h"
#include "ScoreWords.h"
#include "Song.h"

namespace gl::sheet {

struct Choice {
  ObjectId channel = kNoId;  // that part alone; none: every channel with notes
  int written = -1000;       // the part's instrument, as Channel::scoreWritten; else the channel's own
  ObjectId pattern = kNoId;  // while the arrangement has no notes: this pattern
  Tick patternAt = 0;        // where in the song it stands, for its chords and its key
  int keyRoot = 0, keyScale = 0;  // while the song says no key: the piano roll's
};

struct Part {
  ObjectId ch = kNoId;
  std::string name;
  int clef = 0;               // smoothscore::ClefMode
  int written = 0;            // semitones it is written higher than it sounds
  size_t first = 0, count = 1;  // its staves
  std::vector<Note> notes;    // as they sound; its heads' numbers less `offset` are places in here
  size_t offset = 0;
  std::vector<notation::WordPlace> places;
  std::vector<notation::WordMark> marks;
};
// A stretch in one metre and one key.
struct Section {
  Tick start = 0, length = 0;
  notation::Meter meter;
  int keyRoot = 0, keyScale = 0;
  std::vector<int> fifths;  // each part's key as written
  bool newMeter = false, newKey = false;  // other than the one before
};
struct Chord {
  Tick start = 0, end = 0;
  harmony::ChordSpell spell;  // as written on the staff they stand over: the first part's
};
struct Sheet {
  int ppq = kDefaultPpq;
  double bpm = 120;
  Tick length = 0;             // whole bars, up to the last note
  std::vector<Part> parts;
  std::vector<Section> sections;
  std::vector<Chord> chords;
  notation::Page page;         // all its staves; its texts and rooms are the paper's (SheetPaper.h)
  bool empty() const { return parts.empty(); }
  size_t sectionAt(Tick t) const;
};

// A channel's notes over the arrangement, without the muted ones. `from`: where the music begins (0).
std::vector<Note> arrangedNotes(const Song& s, ObjectId channel, Tick from);
// The channels that have something to write, in the Channel rack's order.
std::vector<ObjectId> channelsWithNotes(const Song& s, ObjectId pattern);
// How often a song's lanes were written out as notes so far (tests: once a call, however many channels).
int songsBurnt();

Sheet write(const Song& s, const Choice& c);

}  // namespace gl::sheet
