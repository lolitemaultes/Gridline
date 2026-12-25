// Gridline tests: K-475 A5, the grid editors' keyboard cursors (core/A11yGrid.h).
//  * arrows between controls: the nearest one that way, in line first; none past the edge;
//  * piano roll: arrows move the cell on the snap grid (Up/Down a semitone), clamped to the pattern and to
//    0..127; Enter places a note of the current length (or selects the note under the cursor); Shift+Left/Right
//    shortens and lengthens it (never below one snap step); Ctrl+arrows move it (and the cursor with it), Shift
//    an octave; Delete removes it; nothing changes on an empty cell;
//  * the spoken summary: pitch (the app's own names: 72 is C5), bar and beat, note or empty, length in words, velocity;
//  * playlist: the cursor moves by bars and tracks within the arrangement; its summary.
#include <string>
#include <vector>
#include "Check.h"
#include "core/A11yGrid.h"

using namespace gl;
using a11y::FocusItem;
using a11y::GridKey;

namespace {

void arrows() {
  // a rack row of steps (y 0..20) and the next row (y 30..50); a pad far right on the first row's line
  std::vector<FocusItem> it = {{1, 0, 0, 20, 20}, {2, 24, 0, 44, 20}, {3, 48, 0, 68, 20}, {4, 0, 30, 20, 50}, {5, 24, 30, 44, 50}, {6, 300, 2, 320, 18}};
  using D = a11y::Dir;
  expect(a11y::nearestInDirection(it, 2, D::Right) == 3, "A5: Right goes to the next step in the row");
  expect(a11y::nearestInDirection(it, 2, D::Left) == 1, "A5: Left goes to the previous step");
  expect(a11y::nearestInDirection(it, 2, D::Down) == 5, "A5: Down goes to the step below");
  expect(a11y::nearestInDirection(it, 4, D::Up) == 1, "A5: Up goes to the step above");
  expect(a11y::nearestInDirection(it, 1, D::Left) == 0, "A5: nothing past the left edge");
  expect(a11y::nearestInDirection(it, 3, D::Right) == 6, "A5: past the row's end, the next control in line");
  expect(a11y::nearestInDirection(it, 99, D::Right) == 0, "A5: an unknown current control: nothing");
}

void piano() {
  std::vector<Note> notes;
  a11y::NoteCursor c{0, 60};
  const Tick q = 96, snap = 24, end = 4 * 4 * q;
  auto k = [&](GridKey key) { return a11y::pianoKey(notes, c, key, snap, q, 100, end); };
  a11y::GridEdit e = k(GridKey::Right);
  expect(e.moved && !e.changed && c.tick == 24, "A5: Right moves a snap step");
  k(GridKey::Left);
  e = k(GridKey::Left);
  expect(c.tick == 0 && !e.moved, "A5: the cursor stops at the pattern's start");
  e = k(GridKey::Up);
  expect(c.pitch == 61, "A5: Up is a semitone");
  c.pitch = 127;
  k(GridKey::Up);
  expect(c.pitch == 127, "A5: pitch stays within 0..127");
  c = {end - snap, 60};
  k(GridKey::Right);
  expect(c.tick == end - snap, "A5: the cursor stays before the pattern's end");
  c = {96, 60};
  e = k(GridKey::Delete);
  expect(!e.changed, "A5: Delete on an empty cell changes nothing");
  e = k(GridKey::Enter);
  expect(e.changed && notes.size() == 1 && notes[0].start == 96 && notes[0].length == q && notes[0].pitch == 60 && notes[0].velocity == 100 &&
             e.label == "add note",
         "A5: Enter places a note of the current length");
  e = k(GridKey::Enter);
  expect(!e.changed && e.select == 0 && notes.size() == 1, "A5: Enter on a note selects it (no second note)");
  e = k(GridKey::Longer);
  expect(e.changed && notes[0].length == q + snap, "A5: Shift+Right lengthens by a snap step");
  for (int i = 0; i < 10; ++i) k(GridKey::Shorter);
  expect(notes[0].length == snap, "A5: Shift+Left never shortens below one snap step");
  e = k(GridKey::MoveRight);
  expect(e.changed && notes[0].start == 120 && c.tick == 120, "A5: Ctrl+Right moves the note and the cursor with it");
  e = k(GridKey::MoveUp);
  expect(notes[0].pitch == 61 && c.pitch == 61, "A5: Ctrl+Up moves it a semitone");
  e = k(GridKey::OctaveUp);
  expect(notes[0].pitch == 73 && c.pitch == 73, "A5: Ctrl+Shift+Up moves it an octave");
  const std::string said = a11y::describeNote(notes, c, q, 4);
  expect(said == "C#5, bar 1 beat 2, note, length 1/16, velocity 100", ("A5: summary on a note (" + said + ")").c_str());
  c.pitch = 72;
  expect(a11y::describeNote(notes, c, q, 4) == "C5, bar 1 beat 2, empty", "A5: summary on an empty cell");
  c.pitch = 73;
  e = k(GridKey::Delete);
  expect(e.changed && notes.empty() && e.label == "delete note", "A5: Delete removes the note under the cursor");
  expect(a11y::lengthWords(96, 96, 4) == "1/4" && a11y::lengthWords(384, 96, 4) == "1 bar" && a11y::lengthWords(768, 96, 4) == "2 bars" &&
             a11y::lengthWords(144, 96, 4) == "3/8",
         "A5: lengths in words");
}

void playlist() {
  a11y::ClipCell c{0, 0, 0};
  expect(a11y::playlistMove(c, GridKey::Down, 3, 8) && c.track == 1, "A5: Down moves a track");
  expect(a11y::playlistMove(c, GridKey::Right, 3, 8) && c.bar == 1, "A5: Right moves a bar");
  c = {2, 7, 0};
  expect(!a11y::playlistMove(c, GridKey::Down, 3, 8) && !a11y::playlistMove(c, GridKey::Right, 3, 8) && c.track == 2 && c.bar == 7,
         "A5: the cursor stays inside the arrangement");
  c = {1, 4, 0};
  expect(a11y::describeClip(c, "") == "Track 2, bar 5, empty", "A5: playlist summary, empty");
  c.id = 9;
  expect(a11y::describeClip(c, "Beat") == "Track 2, bar 5, Beat", "A5: playlist summary on a clip");
}

}  // namespace

int main() {
  arrows();
  piano();
  playlist();
  return finish();
}
