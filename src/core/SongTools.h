// Gridline — song and piano roll helpers (J-31): key markers, quantized song
// position jumps, incoming MIDI snapped to the scale, editable ghost notes
// and the piano roll's background waveform.
#pragma once
#include "HarmonySpan.h"
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "ChordSymbol.h"
#include "Document.h"

namespace gl::ops {

// ---------------------------------------------------------------- key markers ----
struct KeyAt {
  int root = 0;   // 0..11
  int scale = 0;  // tools::scales() index
  int marker = -1;  // index of the key marker in effect, -1 = none
  ObjectId key = kNoId;  // K-102: the song's key track item in effect (Song::harmony.keys), kNoId = none
  bool found() const { return marker >= 0 || key != kNoId; }
};
// The key in effect at song tick `t`: the last key change at or before it, from the key markers and
// the song's key track (K-102; at the same position the key track's wins).
KeyAt keyAt(const Song& s, Tick t);
std::string keyName(int root, int scale);  // "A Natural minor"
// Adds a key marker (current arrangement); returns its index.
int addKeyMarker(Document& d, Tick pos, int root, int scale);
// Where the piano roll's pattern sits in the song: its first clip's start (0 when not placed). K-489: its first
// clip in the arrangement; a pattern only in the live area (a clip grid's storage) gives its first clip there.
Tick patternSongPosition(const Song& s, ObjectId pattern);
// The key the piano roll highlights for a pattern (key markers at its first placement).
KeyAt patternKey(const Song& s, ObjectId pattern);
// K-477 H0 (A9): the placement an editor reads the chords and the key at. In order: the clip `fromClip`
// (the one the editor was opened from) when it is a clip of this pattern; else the placement under
// `playhead` (< 0: none); else the earliest placement, as above.
Tick patternSongPosition(const Song& s, ObjectId pattern, ObjectId fromClip, Tick playhead);
KeyAt patternKey(const Song& s, ObjectId pattern, ObjectId fromClip, Tick playhead);
// Where that placement's pattern would begin: its clip's start less what is cut off its left side. A pattern tick t is
// heard at patternOrigin + t (negative when the clip starts inside the pattern near the song's start).
Tick patternOrigin(const Song& s, ObjectId pattern, ObjectId fromClip, Tick playhead);
// K-477 H1: the song's chords and keys as the engine reads them (core/HarmonySpan.h): sorted spans that
// change where a chord or the key changes, from the first chord or key change to the last chord's end
// (the last span with a key reaches `until`, at least that far). Empty: no chords and no key.
std::vector<HarmonySpan> harmonyTimeline(const Song& s, Tick until);
// The pitch classes of a key (tools::scales() index; 0 or out of range: none).
uint16_t keyMask(int root, int scale);
// K-477 H6: three next chords for the end of the chord lane (writing, not playing), each with one plain line:
// "Back home" (the key's tonic), "Lifts toward the chorus" (a IV or V that fits, ChordTools::alternatives),
// "Darker turn" (a minor or borrowed chord, ChordTools::alternatives / regenerate at high adventure). The key is
// the one in effect at the lane's end (C major when none). `start`: where they go (the last chord's end),
// `length`: the last chord's length. Empty when the lane has no chord.
struct ChordSuggestion {
  harmony::ChordSpell spell;
  const char* line = "";  // N_ text
};
std::vector<ChordSuggestion> suggestNextChords(const Song& s, Tick* start = nullptr, Tick* length = nullptr);

// K-477 H3: Fit to chords. Moves the pitches of `notes` (only those with sel[i], or all when `sel` is null
// or empty) to the song's chords: each note reads the span at songAt + its start. Only the pitch changes
// (at most 6 semitones, ties down, kept in 0..127).
//   KeepPassing: a note starting on a beat goes to the nearest chord tone; an off-beat note that is not a
//     chord tone goes to the nearest tone of the key (left as it is without a key);
//   Nearest: every note goes to the nearest chord tone;
//   FollowRoot: every note moves with the chord's root from the first chord under the notes (-6..+5).
// Where the song has no chord the key's scale is used (Nearest, KeepPassing); with neither, nothing moves.
enum class FitMode { KeepPassing = 0, Nearest = 1, FollowRoot = 2 };
struct FitResult {
  int moved = 0, total = 0;
  std::map<ObjectId, std::vector<Note>> selected;  // fitPattern: the selected notes of each channel, as they are now
};
FitResult fitToChords(std::vector<Note>& notes, const std::vector<bool>* sel, const std::vector<HarmonySpan>& spans, Tick songAt, FitMode mode,
                      Tick beat);
// The pattern plays at more than one song position and the chords or keys under them differ (Fit to chords
// asks which one to fit: R4). `otherAt` (optional): a placement other than `fromClip`'s whose chords differ.
bool reusedUnderOtherChords(const Song& s, ObjectId pattern, ObjectId fromClip, Tick playhead, Tick* otherAt = nullptr);
// Fit to chords on a pattern as one undo step "Fit to chords": the notes of `channels` (empty: every
// channel with notes), only those selected where `sel` has an entry for the channel. The chords are read
// where the pattern plays (patternSongPosition with fromClip and playhead). makeCopy (with fromClip): that
// clip gets its own copy of the pattern first (MenuOps makeClipUnique), inside the same undo step;
// `copied` receives the new pattern's id.
struct FitRequest {
  ObjectId pattern = kNoId;
  std::vector<ObjectId> channels;
  std::map<ObjectId, std::vector<bool>> sel;
  ObjectId fromClip = kNoId;
  Tick playhead = -1;
  Tick songAt = -1;  // >= 0: read the chords from this song tick (no clip of the pattern there: MCP's `at`)
  bool makeCopy = false;
  // The channels' lists are the piano roll's (stepnotes::view: channel rack steps too) and `sel` counts in them; an
  // edit there takes the steps into the notes, as every piano roll edit. Off: the pattern's notes only.
  bool shownList = false;
};
FitResult fitPattern(Document& d, const FitRequest& rq, FitMode mode, ObjectId* copied = nullptr);

// --------------------------------------------------------- quantized jumps ----
// Grid for a quantized song position jump: 0 off, 1 beat, 2 bar, 3 two bars,
// 4 four bars, 5 eight bars. Returns ticks (0 = jump at once).
inline constexpr int kJumpGridCount = 6;
Tick jumpGrid(const Song& s, int mode);
const char* jumpGridName(int mode);

// ------------------------------------------------------------- MIDI snapping ----
// A played note moved onto the scale when snapping is on (scale 0 = no scale).
int snapIncoming(int pitch, int root, int scale, bool on);

// ------------------------------------------------------------- ghost notes ----
struct GhostHit {
  ObjectId channel = kNoId;
  int index = -1;  // note index in that channel's list
};
// The note of another channel (not `exclude`; only `only` when not empty)
// under song tick `t` and `pitch`; the shortest one wins.
GhostHit ghostNoteAt(const Pattern& p, ObjectId exclude, const std::set<ObjectId>& only, Tick t, int pitch);

// K-198: several channels edited in one piano roll. `edit` holds the channels edited beside the
// target (the channel new notes go to). Making `to` the target keeps the old target editable
// (`from`, when it is a channel) and takes `to` out of the set.
void retarget(std::set<ObjectId>& edit, ObjectId from, ObjectId to);
// The channels with notes in `p`, but `exclude`, in the song's channel order.
std::vector<ObjectId> channelsWithNotes(const Song& s, const Pattern& p, ObjectId exclude);
// Snaps every note start of `notes` to the nearest multiple of `grid` (> 1).
void quantizeStarts(std::vector<Note>& notes, Tick grid);

// ---------------------------------------------------------- background waveform ----
// Peak columns (min, max per column, -1..1) of a sample drawn behind the
// notes: column k covers ticks [t0 + k * ticksPerCol, …). `secPerTick` maps
// pattern ticks to seconds of the sample (tempo); `offsetSec` = sample time at tick 0.
std::vector<std::pair<float, float>> waveformColumns(const float* L, const float* R, size_t frames, double sampleRate,
                                                     double secPerTick, double offsetSec, double t0, double ticksPerCol,
                                                     int cols);

}  // namespace gl::ops
