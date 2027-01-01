// Gridline — K-560: written music as a MusicXML file, the format that notation programs exchange: out from the pages the
// sheet music is made from (SheetSong.h), and in as a song's notes, words, chords, keys and metres.
#pragma once
#include <string>
#include <vector>
#include "SheetSong.h"

namespace gl::musicxml {

struct About {
  std::string title, composer;
  std::string part;  // one part: its name, in place of the channel's
  bool tempo = true, chords = true, words = true;
};

// The whole sheet: notes with their names, values, ties and voices, words, chords, keys, metres and the first tempo. Played
// starts and ends are written as on the page, at the finest value shown there.
std::string write(const sheet::Sheet& sheet, const About& about);

// ---- in ----

struct PieceNote {
  Tick start = 0, length = 0;
  int pitch = 60;  // as it sounds
  int velocity = 100;
  uint8_t writtenAs = 0;  // its name, where it is another one than Gridline would write (NoteSpelling.h)
  NoteWord word;
};
struct PiecePart {
  std::string name;
  bool drums = false;
  int clef = -1;    // smoothscore::ClefMode; -1: none is said
  int written = 0;  // semitones higher than it sounds
  std::vector<PieceNote> notes;
};
// What a file has that Gridline does not take over.
enum class LeftOut : uint8_t { GraceNotes = 0, Repeats, Verses, TempoChanges, Signs, Quarters, Count };
struct Piece {
  int ppq = 96;
  std::string title, composer;
  double bpm = 0;  // 0: none is said
  Tick length = 0;
  std::vector<PiecePart> parts;
  struct Meter {
    Tick start;
    int num, den;
  };
  struct Key {
    Tick start;
    int root, scale;
  };
  std::vector<Meter> meters;
  std::vector<Key> keys;
  struct Chord {
    Tick start, end;
    harmony::ChordSpell spell;
  };
  std::vector<Chord> chords;
  bool leftOut[static_cast<size_t>(LeftOut::Count)] = {};
  size_t notes() const;
};

// Why a file cannot be read.
enum class Fault : uint8_t { None = 0, Closed, Damaged, NotMusic, ByTime, TooBig, Empty };
constexpr size_t kMostBytes = size_t{64} << 20;  // of text
constexpr size_t kMostNotes = 500000;
// Far more than any music has: they keep a file made to do so from holding the program up.
constexpr size_t kMostParts = 500, kMostBars = 50000, kMostChords = 5000, kMostChanges = 2000;

Fault read(const std::string& text, int ppq, Piece& out);
// The song file inside a compressed one (.mxl): its name, from the text of its META-INF/container.xml; empty: none.
std::string mainFile(const std::string& container);

// A .musicxml, .xml or .mxl file. `err`: what the system says of a file that cannot be opened.
Fault load(const std::string& path, int ppq, Piece& out, std::string* err = nullptr);

// Puts it into the song: a channel for each part, their notes in one pattern (one for each metre), a clip at the song's
// start; with `all` its tempo, metres, keys and chords too (else the song keeps its own). The new channels.
std::vector<ObjectId> addToSong(Song& song, const Piece& piece, const std::string& name, bool all = true);
// Nothing is in the song yet that a piece's tempo, metres and chords would disturb.
bool blank(const Song& song);

}  // namespace gl::musicxml
