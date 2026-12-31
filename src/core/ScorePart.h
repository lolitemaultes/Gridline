// Gridline — K-560: how a channel is written: its clef, its instrument's own pitch, its key, its chords' names (no
// interface code). The Score window and the sheet music use the same.
#pragma once
#include <string>
#include <utility>
#include <vector>
#include "DrumStaff.h"
#include "Harmony.h"
#include "NotationSpell.h"
#include "Song.h"

namespace gl::scorepart {

// What the keys of a channel play: the pads of Gridline's own kits by their names, else the General MIDI drums.
bool ownKit(const Channel& c);
notation::DrumKit kitOf(const Channel& c);
// The clef (smoothscore::ClefMode) a channel is written with: the chosen one, or as its notes ask for.
int clefFor(const Channel* c, const std::vector<Note>& notes);
// Channel::scoreWritten; drums are written as they are.
int writtenOf(const Channel* c, int clef);

// The key a part written `by` semitones higher is written in. A song without a key is written without signs, as C major
// is: the part's is D major.
std::pair<int, int> writtenKey(int root, int scale, int by);
int writtenFifths(int root, int scale, int by);
std::string writtenKeyLabel(int root, int scale, int by);
std::string writtenKeyName(int root, int scale, int by);
inline int soundingFifths(int root, int scale) { return writtenFifths(root, scale, 0); }

notation::ChordNames chordNames(const harmony::ChordSpell& c);
// A chord of the song (in a key of `from` sharps) for such a part (in a key of `to`): letter and sign move together.
harmony::ChordSpell writtenChord(harmony::ChordSpell c, int by, int from, int to);
// A chord's name with real signs, as written music has them (no word in it has a "b" of its own).
std::string withSigns(const std::string& chord);

// The finest value the notes need, as steps under a quarter: 2 (1/16), or 3 (1/32) for music that is drawn on
// thirty-seconds and nowhere else.
int finestOf(const std::vector<Note>& notes, int ppq);

}  // namespace gl::scorepart
