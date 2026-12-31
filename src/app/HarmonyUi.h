// Gridline — K-102: the song's chord lane in the interface (Song::harmony, core/Harmony.h).
//
// The lane is one strip under the playlist's ruler in Studio, Smooth and Clips' arrangement (the same
// component in each; the Tracker draws its own chord column, TrackerView). It shows once the song has a
// chord (or when View > Chord lane is ticked), 20 px at 100 %:
//   - at rest: quiet chord pills (the symbol in the dim text colour), a key change as a faint tag;
//   - hover: the pill lights, its edge handles and its numeral in the key show;
//   - select: the select role and a popover inspector (root, quality, bass, extensions, alternatives).
// Every gesture is one undo step (Document::editHarmony): a move, a resize, a typed progression, a
// field in the inspector. Collaborators' pointers over the lane outline the chord they are on.
#pragma once
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/Harmony.h"

namespace gl {

class App;

namespace harmonyui {

// Height of the lane (0 when hidden: no chord and not asked for; a folded lane is a thin strip).
constexpr float kLaneH = 20.0f, kFoldedH = 6.0f;
float laneHeight(const App& a, const Song& s);
bool folded(const App& a);

// Draws the lane in [p0, p1] (tick 0 at x = `originX`) and handles its pointer. `hovered`: the canvas
// is hovered. `snapTicks`: the playlist's snap grid (the lane snaps to beats or that grid when finer;
// 0 = beats). Returns true while the pointer is in the lane.
bool lane(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, float originX, float pxPerTick, bool hovered, Tick snapTicks);
// The lane's name in the track header column (the fold chevron); [p0, p1] is the header cell.
void header(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, bool hovered);
// Keys while the lane has the focus and a selection (Delete, Up / Down transpose, Shift respells,
// copy / paste / duplicate, Escape). True: the lane took the keyboard this frame (the playlist's own
// shortcuts are skipped).
bool handleKeys(App& a);
// The lane took a click this frame (the playlist leaves its clip selection alone / clears it).
bool tookClick();
// Floating parts: the chord popover, the typing field, the key editor (from the dialogs pass).
void drawWindows(App& a);

// Menus.
void rulerItems(App& a, Tick at);   // the ruler's menu: chords and key here
void contextMenu(App& a, Tick at);  // the lane's right-click menu at a tick (the chord there, else the empty lane's): other views' chord cells
// The piano roll's followers: the pitch classes of the chord sounding at a song tick (false: none), and
// a pitch moved to the nearest of them (unchanged where no chord sounds; ties go down).
bool chordTonesAt(const Song& s, Tick songTick, bool tones[12]);
// K-477 H6: the chord that starts within the beat after the playhead (song mode, playing, View > Chord lane >
// Show next chord on); id kNoId: none. progress: 0 at the start of that beat, 1 at the change.
struct NextChord {
  ObjectId id = kNoId;
  Tick start = 0;
  float progress = 0;
};
NextChord nextChord(App& a);
int readFromSelection(App& a);  // the selected clips' chords into the lane (one undo step); the chords written
int snapToChordTone(const Song& s, Tick songTick, int pitch);
// K-477 H0 (A9): where an editor of `pattern` reads the song's chords and key: the clip it was opened from,
// else the placement under the playhead, else the earliest placement (ops::patternSongPosition).
Tick patternAt(App& a, ObjectId pattern);
// K-574: where that pattern would begin: its tick t is heard at patternOrigin + t (before patternAt when the clip is
// trimmed on its left side).
Tick patternOrigin(App& a, ObjectId pattern);
// The piano roll's View menu harmony group: Show chord tones, Snap to chord tones, Melody...
void pianoItems(App& a);
void viewItems(App& a);             // View: the chord lane shown / folded
void keyMarkerItems(App& a, Tick at);  // Time markers: the key track (replaces "Add key marker" once it exists)
void exportItems(App& a);           // File > Export: the chord track as MIDI

// Opens the typing field at song tick `at` (each chord one bar from the bar at `at`).
void openTyping(App& a, Tick at, Tick each = 0, const std::string& text = "");
// Opens the key editor for the key at `at`.
void openKeyEditor(App& a, Tick at);

// The local selection (chord ids) and the chord shown in the inspector.
const std::vector<ObjectId>& selection();
void select(const std::vector<ObjectId>& ids);
void clearSelection();

// Edits (one undo step each) used by the lane, the inspector cards and the chord tool.
void transpose(App& a, const std::vector<ObjectId>& ids, int semitones);
void respell(App& a, const std::vector<ObjectId>& ids);
void setSpell(App& a, ObjectId id, const harmony::ChordSpell& sp, const char* label);
void removeChords(App& a, const std::vector<ObjectId>& ids);

// Text helpers.
std::string numeral(const Song& s, const HarmonyChord& c);  // "vi7" in the key at the chord ("" without a key)
std::string keyText(const Song& s, Tick at);                // "A minor" ("" when the song has no key there)

// The quality presets the inspector and menus offer (group, label, template symbol on C).
struct Quality {
  const char* group;
  const char* label;
  const char* symbol;
};
const std::vector<Quality>& qualities();
// Index into qualities() matching a spelling's triad / seventh / top / alterations (-1 = none).
int qualityIndex(const harmony::ChordSpell& s);
// The spelling with quality `q` applied (root, bass, adds, omissions and spelling kept).
harmony::ChordSpell withQuality(const harmony::ChordSpell& s, int q);

// Menu bodies (inside an open menu) for one chord: root, quality, bass, extensions.
void rootMenu(App& a, ObjectId id);
void qualityMenu(App& a, ObjectId id);
void bassMenu(App& a, ObjectId id);
void extensionMenu(App& a, ObjectId id);
// Alternatives for a chord of the lane (by shared notes), as spellings.
std::vector<harmony::ChordSpell> alternatives(const Song& s, ObjectId id, size_t max = 4);

// Dev / tests: the lane's state and every drawn pill ("harmony" dev-input command).
std::string devReport(App& a);
// The centre of the drawn pill of chord `index` (song order) last frame; false when not drawn.
bool pillCentre(int index, ImVec2& out, ImVec2* size = nullptr);
bool plusCentre(ImVec2& out);                 // K-477 H6 (dev): the "+" after the last chord (shown on hover)
bool suggestRowCentre(int i, ImVec2& out);    // K-477 H6 (dev): suggestion i (1-based) while the list is open
bool popRootCentre(int pc, ImVec2& out);
// (dev) the Tracker's chord column as drawn this frame, and the keys its order list shows; the centre
// of a pattern row in the column
void devTrackerNext(int row);  // K-477 H6: the Tracker row outlined as the next chord (-1: none)
void devTrackerColumn(float x0, float x1, float body0, float rowH, int firstRow, int chords, int cut = 0, const std::string& head = {});
void devOrderKey(const std::string& key);
bool trackerChordPoint(int row, ImVec2& out);  // (dev) the popover's root button for that pitch class
bool laneRect(ImVec2& p0, ImVec2& p1);
// The point over the lane at song tick `tick` (last frame); false when the lane is not shown there.
bool lanePoint(double tick, ImVec2& out);

}  // namespace harmonyui
}  // namespace gl
