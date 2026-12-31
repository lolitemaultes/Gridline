// Gridline - K-475 A5: the keyboard cursors of the grid editors, with no interface code (test_k475_grid).
//
// - nearestInDirection: the arrow keys between the controls of a pane (rack steps, pads, mixer strip buttons):
//   the nearest control whose centre lies that way, preferring ones in line with the current one.
// - The piano roll's note cursor: a cell (time x pitch, on the snap grid). Arrows move it; Enter places a note of
//   the current length there or, on a note, selects it; Shift+Left/Right shortens or lengthens the note under it;
//   Ctrl/Cmd+arrows move that note (a snap step or a semitone; Shift with Up/Down: an octave); Delete removes it.
// - The playlist's cursor: a cell (track x bar). Arrows move it; Enter places the chosen pattern there; Delete
//   removes the clip under it; Ctrl/Cmd+Left/Right moves that clip a bar.
// - describe*: what a screen reader says for the cursor (K-475 A6 uses it as the grid node's value).
// Nothing here is saved; every change goes through the caller as one ordinary, undoable edit.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "A11yFocus.h"
#include "Types.h"

namespace gl::a11y {

enum class Dir : uint8_t { Left, Right, Up, Down };
// The id of the nearest item from `current` in `dir` (0: none that way). Items whose centre is not strictly that
// way are skipped; the score favours items in line (the cross-axis distance counts double).
uint32_t nearestInDirection(const std::vector<FocusItem>& items, uint32_t current, Dir dir);

enum class GridKey : uint8_t { Left, Right, Up, Down, Enter, Delete, Shorter, Longer, MoveLeft, MoveRight, MoveUp, MoveDown, OctaveUp, OctaveDown };

struct NoteCursor {
  Tick tick = 0;
  int pitch = 60;
};
struct GridEdit {
  bool moved = false;    // the cursor moved
  bool changed = false;  // the notes (clips) changed: commit them as one edit named `label`
  int select = -1;       // the note (clip) to select, or -1
  std::string label;
};
// The note at the cursor (it holds the cursor's tick and pitch), or -1.
int noteAt(const std::vector<Note>& notes, const NoteCursor& c);
// One key on the piano roll's cursor. `snap` is the grid step (ticks, >= 1), `length` and `velocity` a new note's,
// `end` the pattern's end (the cursor stays before it; 0 = no end).
GridEdit pianoKey(std::vector<Note>& notes, NoteCursor& c, GridKey k, Tick snap, Tick length, int velocity, Tick end);
// "C4, bar 3 beat 2, note, length 1/4, velocity 100" or "C4, bar 3 beat 2, empty" (tools::pitchName).
std::string describeNote(const std::vector<Note>& notes, const NoteCursor& c, int ppq, int beatsPerBar);
// A length in words: "1/4", "1/16", "3/8", "1 bar", "2 bars", or ticks.
std::string lengthWords(Tick t, int ppq, int beatsPerBar);

// ---- the playlist ----
struct ClipCell {
  int track = 0;
  int bar = 0;
  uint32_t id = 0;  // a clip covering the cell (0: none), filled in by the caller
};
// Moves the playlist cursor: Left/Right a bar, Up/Down a track, within `tracks` x `bars` (bars 0: no end).
bool playlistMove(ClipCell& c, GridKey k, int tracks, int bars);
// "Track 2, bar 5, Beat" or "Track 2, bar 5, empty".
std::string describeClip(const ClipCell& c, const std::string& clipName);

}  // namespace gl::a11y
