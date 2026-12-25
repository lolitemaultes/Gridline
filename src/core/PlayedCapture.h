// Gridline — K-479: Capture what I just played. The played log's notes (core/PlayedLog) become notes in the project,
// as a recording would have made them: every capture replays the kept events (notes, the pedal, MPE expression,
// MIDI 2.0 per-note data) through one NoteRecorder (overdub, takes off unless asked), in one undo step.
//
//   snapshot (under the log's owner's lock: a copy) -> prepare (pure; a worker may run it) -> apply (the Document)
//
// Where it goes (placement): notes the transport heard while it played, in one play mode, with the pattern still
// there and the tempo map unchanged since (R6) go where they were heard: pattern mode into the pattern that played,
// song mode into a new take clip at the bar heard. Notes played while stopped go from bar 1 of the current pattern
// when it is empty, else of a new pattern "Captured N" (Studio), or from the cursor row of the current pattern (the
// Tracker). Looping, the last pass is taken by default (the latest complete pass and the current one when it holds
// notes); all passes merged, or each pass as a take, on request.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "Document.h"
#include "PlayedLog.h"
#include "PlayedTempo.h"
#include "Undo.h"

namespace gl {
struct Song;

namespace played {

enum class What : uint8_t { Phrase = 0, Bars, All };
enum class Passes : uint8_t { Last = 0, Merged, Takes };

struct CaptureOptions {
  What what = What::Phrase;
  int bars = 4;              // What::Bars: the last 4, 8 or 16 bars
  bool quantize = false;     // note starts snap to `grid`
  bool includeRecorded = false;  // P6: also notes an undone recording took (CaptureContext::includeRecorded)
  Tick grid = 24;
  Passes passes = Passes::Last;
  bool punchOnly = false;    // song mode: only notes inside the punch range
  double gapSeconds = 4.0;   // a pause longer than this ends a phrase
  uint16_t onlyPort = 0;     // several inputs: only this one (0: every input that played)
  bool guessTempo = true;    // P4: played while stopped: placed at the tempo played (else the song's, from the first note)
  int startsOnBeat = 1;      // P4: the first note on a beat is this beat of bar 1 (2..4: a pickup before it)
};

// The app's state now (what the placement needs).
struct CaptureContext {
  bool tracker = false;            // the Tracker layout
  ObjectId pattern = kNoId;        // the current pattern
  ObjectId fallbackChannel = kNoId;  // an unmarked note's channel (the selected one)
  int trackerRow = 0;              // the Tracker, stopped: notes start at this row ...
  Tick rowTicks = 24;              // ... of this many ticks (trk::gridOf)
  Tick punchIn = 0, punchOut = 0;  // song mode (out <= in: none)
  Tick loopStart = 0, loopEnd = 0;  // song mode: the range the transport loops over (end <= start: none)
  double now = 0;                  // MidiManager::clockNow
  uint16_t tempoHash = 0;          // tempoHash(song) now
  uint32_t capturedUpTo = PlayedLog::kNoSeq;  // the newest seq an earlier capture took (kNoSeq: none)
  bool includeRecorded = false;    // P6: take notes a recording took whose recording was undone (never one still in effect)
  std::vector<std::pair<double, double>> recordings;  // P6: the clock windows of the recordings in effect (recordingsInEffect)
};

// 16 bits that change with the song's tempo map (a mark heard under another map is not placed by its tick).
uint16_t tempoHash(const Song& s);

// The log's events of the last `seconds` (or the whole keep) with their marks, and the MPE setups in force.
struct Snapshot {
  std::vector<PlayedEvent> events;
  std::vector<PlayedMark> marks;  // marks[i] belongs to events[i] (seq kNoSeq: unmarked)
  std::vector<PlayedLog::MpeSetup> mpe;
  std::vector<std::string> ports;  // ports[i] = the name of input i
  double now = 0;
};
Snapshot snapshot(const PlayedLog& log, double now);  // (under the owner's lock)

// What a capture would take, worked out from a snapshot (pure).
struct Prepared {
  std::vector<PlayedNote> notes;   // the notes taken, oldest first
  std::vector<PlayedEvent> events;  // the events replayed (the notes', the pedal's, expression), oldest first
  std::vector<PlayedMark> marks;    // parallel to events
  std::vector<PlayedLog::MpeSetup> mpe;
  bool already = false;  // there was something to take, and an earlier capture took it
  uint32_t newestSeq = PlayedLog::kNoSeq;  // the newest seq taken (the next capturedUpTo)
  int inputs = 0;  // inputs that played the notes taken
  double now = 0;
};
Prepared prepare(const Snapshot& snap, const CaptureContext& ctx, const CaptureOptions& opt);

struct CaptureResult {
  enum class Where : uint8_t { Nothing = 0, Already, Pattern, SongTake, NewPattern, CurrentPattern };
  Where where = Where::Nothing;
  int notes = 0;
  ObjectId pattern = kNoId;  // where the notes went (song mode: the take's pattern)
  ObjectId clip = kNoId;     // song mode: the take's clip (several channels: the first channel's)
  std::vector<ObjectId> clips;  // P6: song mode: every take's clip (one per channel, placed together)
  bool timed = false;        // placed where it was heard
  bool fellBack = false;     // heard while playing, but placed as played while stopped (R6 / R12)
  int unusedPerNote = 0;     // MIDI 2.0 per-note controls with no use here
  int controls = 0;          // P6: linked control moves replayed (as automation, as a recording records them)
  TempoGuess guess;          // P4: played while stopped: the tempo guessed (guess.ok: one was found)
  bool tempoSet = false;     // P4: an empty project took that tempo (in the same undo step)
  std::string label;         // the undo step's
};
// One undo step (labelled "Capture N notes"); the step gets a CaptureNote (NoteSlot::Capture) with the seqs.
CaptureResult apply(Document& doc, const Prepared& p, const CaptureContext& ctx, const CaptureOptions& opt);

// What a capture step took: the history step's note. capturedUpTo() is the newest applied step's `upTo`
// (`base` when no applied step has one).
struct CaptureNote : StepNote {
  uint32_t upTo = PlayedLog::kNoSeq, before = PlayedLog::kNoSeq;
};
uint32_t capturedUpTo(const Document& doc, uint32_t base);
// P6: a recording's steps (labelled "record", from history position `from` up to now) get a RecordingNote: the clock
// window its notes were heard in. recordingsInEffect lists the windows of the applied steps (an undone recording's
// steps are past the history's position, or gone).
struct RecordingNote : StepNote {
  double from = 0, to = 0;
};
void noteRecording(Document& doc, size_t from, double t0, double t1);
std::vector<std::pair<double, double>> recordingsInEffect(const Document& doc);
// Whether a recording took this note and that recording is still in effect (Q7: such notes are never captured).
bool recordedInEffect(const PlayedNote& n, const CaptureContext& ctx);
// Whether a capture may take this note: not a recording's, or its recording was undone and the person asked for it.
inline bool takable(const PlayedNote& n, const CaptureContext& ctx) {
  return !n.at.recording || (ctx.includeRecorded && !recordedInEffect(n, ctx));
}
// P4: "Use 92 BPM for the song" (one undo step).
void useTempo(Document& doc, double bpm);
// Whether `seq` is newer than `upTo` (kNoSeq: nothing taken yet).
inline bool newerThan(uint32_t seq, uint32_t upTo) { return seq != PlayedLog::kNoSeq && (upTo == PlayedLog::kNoSeq || seq > upTo); }

}  // namespace played
}  // namespace gl
