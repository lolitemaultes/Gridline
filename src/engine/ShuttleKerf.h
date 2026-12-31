// Gridline — K-504 (GitHub #49): Shuttle follows Kerf. A Shuttle (gl.timegate) with Follow Kerf on
// gates its volume on a chosen Kerf channel's regions: its follow slot (volume slot 36) gets a
// pattern as long as Kerf's loop (its bars) whose gate opens on every region start (the tick
// Kerf's own "Write the regions to the piano roll" gives that region) and closes after the Open
// share of the region. Everything is worked out here on the interface thread and written into
// the Shuttle's state (its slot text), which the audio thread already reads without allocating;
// so turning Follow Kerf off keeps the last pattern, and undo restores both together.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../core/Types.h"
#include "TimeGateSlots.h"

namespace gl {
class Document;
struct PluginState;
struct Song;

namespace shuttlekerf {

inline constexpr int kFollowSlot = 36;        // the volume slot the link writes (1-based)
inline constexpr double kMaxPatternBeats = 64; // the longest follow pattern (16 bars of 4/4: tg::kMaxLen)

// Kerf's loop as Shuttle follows it, in song ticks.
struct KerfLoop {
  bool ok = false;        // a loaded loop with at least one region
  bool pending = false;   // the sample (or its beat grid) is still being read: ask again later
  std::vector<Tick> starts;  // region starts in the loop (sorted, unique, inside the pattern)
  Tick lengthTicks = 0;   // the pattern: the loop's bars
  int bars = 0, beatsPerBar = 4;
  int ppq = 96;
};

// The regions of a Kerf state (gl.slicer) as Kerf shows and writes them (its editor's law: the
// loop's own speed, or its beats with Fit tempo), at `tempo` BPM and `ppq`. `wait`: wait for the
// sample and its analysis (offline, tests); else a loop not read yet is `pending`.
KerfLoop kerfLoop(const PluginState& kerf, double tempo, int ppq, bool wait);

// The follow slot's pattern: as long as the loop, open from each region start for `open` (0..1)
// of the region, closed until the next. Position locked to the pattern's own length (tg::PosSlot).
tg::Slot followPattern(const KerfLoop& k, double open, const std::string& name);

// The Kerf channel a Shuttle state follows (kNoId: none chosen).
ObjectId kerfOf(const PluginState& shuttle);

// `shuttle` with the pattern of `k` (when ok) in its follow slot; `select`: that slot also becomes
// the volume slot playing (switching the link on, sending). False: no change.
bool applyFollow(const PluginState& shuttle, const KerfLoop& k, const std::string& kerfName, PluginState& out, bool select);

// Every Shuttle with Follow Kerf on, brought up to date with its Kerf channel (tempo and ppq of
// the song). Edits go through `d` as mixer track edits, recorded the usual way (callers fold them
// into the step that caused them: Document::amendStep). `pending` is set when a Kerf loop was
// not read yet (ask again later).
struct RefreshResult {
  int changed = 0;
  bool pending = false;
};
RefreshResult refreshAll(Document& d, bool wait);

// "Send to Shuttle" from Kerf: a Shuttle following `kerf` (one undo step). `track`/`slot`: an
// existing Shuttle to fill (slot >= 0), else a new one in the first free slot of the Kerf
// channel's mixer track. Returns the slot used (-1: nothing done; `why` says why).
int sendToShuttle(Document& d, ObjectId kerf, ObjectId track, int slot, bool wait, std::string* why = nullptr);

// The Shuttles on the mixer, for the Kerf menu's picker: track, slot, a label.
struct ShuttleRef {
  ObjectId track = kNoId;
  int slot = -1;
  std::string label;
};
std::vector<ShuttleRef> shuttles(const Song& s);

}  // namespace shuttlekerf
}  // namespace gl
