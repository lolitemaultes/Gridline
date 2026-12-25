// Gridline — K-479: everything played, kept for a while (the one log behind Capture what I just played and the
// score logger).
//
// A fixed ring of raw input events, sized once at startup and never grown, so a MIDI driver thread can append
// to it without allocating (its owner keeps it under the lock the driver path already takes: MidiManager's
// mu_). The interface (UI) thread adds the notes it plays itself (the typing keys, the on-screen keys, pads,
// OSC, a gamepad) on the same clock, and notes for each event what it did with it (the rack channel it played,
// where the transport heard it, whether a recording took it) in a parallel array of marks: an event without a
// mark (played while a project loaded) falls back to the selected channel, heard while stopped.
//
// Kept: notes, the sustain pedal and other controllers, pitch bend, channel and poly pressure, program changes,
// MIDI 2.0 per-note data. Bend, pressure and CC 74 are thinned per stream to one value per 4 ms (the last value
// before a pause or a note-off is always kept); notes, the pedal and program changes never are. Clock, active
// sensing, time code and sysex never get here. Older events are skipped at read time (keepSeconds). Nothing is
// written to disk, saved with a project or synced.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "Mpe.h"
#include "Types.h"

namespace gl {

class Settings;

// One input event (32 bytes).
struct PlayedEvent {
  enum Flag : uint8_t { kUmp = 1, kInternal = 2, kSurfacePad = 4, kPerNote = 8, kHeldBack = 16 };
  double t = 0;           // seconds (MidiManager::clockNow)
  uint32_t seq = 0;       // order of arrival (the mark's key)
  uint16_t port = 0;      // the input (PlayedLog::portName), 0 = played inside Gridline
  uint8_t status = 0, d1 = 0, d2 = 0;
  uint8_t flags = 0;
  uint32_t hi = 0;        // MIDI 2.0: the 16-bit velocity or the 32-bit value
  uint8_t umpKind = 0;    // midi2::HighResMidiEvent::Kind of a UMP event
  uint8_t umpIndex = 0;   // its per-note controller index
  uint8_t reserved[6] = {};
  int kind() const { return status & 0xF0; }
  int channel() const { return status & 0x0F; }
  bool noteOn() const { return kind() == 0x90 && d2 > 0; }
  bool noteOff() const { return kind() == 0x80 || (kind() == 0x90 && d2 == 0); }
};
static_assert(sizeof(PlayedEvent) == 32, "a played event is 32 bytes");

// What the interface did with an event (written as it handles it; UI thread only).
struct PlayedMark {
  enum Mode : uint8_t { Stopped = 0, Pattern, Song };  // as CaptureTime (MidiRecord.h)
  uint32_t seq = UINT32_MAX;  // the event it belongs to (another seq: the slot holds an older event's mark)
  ObjectId channel = kNoId;   // the rack channel it played (after routing, arming, the scale snap)
  double tick = -1;           // where the transport heard it (pattern or song ticks), -1 stopped
  ObjectId pattern = kNoId;   // pattern mode: the pattern playing
  int16_t pitch = -1;         // the pitch it played (after the scale snap), -1 = as sent
  uint8_t mode = Stopped;
  uint8_t recording = 0;      // a recording (or step entry, a loop pass, the Tracker's edit mode) took it
  uint8_t consumed = 0;       // a note used as a control (a link, a template button): not a played note
  uint8_t link = 0;           // P6: a linked control moved a parameter: `channel` and `pattern` hold its ParamId
                              // (owner, index) and `pitch` the normalized value it set (0..kLinkScale)
  uint16_t tempoHash = 0;     // played::tempoHash of the song when heard (R6: a tick heard under another map is not used)
};
static_assert(sizeof(PlayedMark) == 32, "a mark is 32 bytes");
inline constexpr int kLinkScale = 32767;  // P6: PlayedMark::pitch of a link mark: the normalized value * kLinkScale

// A note made from the log (a note-on and the note-off that ended it).
struct PlayedNote {
  ObjectId channel = kNoId;
  int pitch = 60, velocity = 100;
  double on = 0, off = 0;  // seconds; a note still held ends at `now`
  bool held = false;       // still held at `now`
  uint16_t port = 0;
  int midiChannel = 0;
  PlayedMark at;           // the note-on's mark (where it was heard)
  bool marked = false;     // the note-on had a mark (else: the fallback channel, heard while stopped)
  uint32_t seqOn = 0, seqOff = 0;
};

class PlayedLog {
 public:
  static constexpr size_t kDefaultCapacity = 262144;  // 8 MiB of events and 8 MiB of marks
  static constexpr size_t kMinCapacity = 65536;
  static constexpr double kThinSeconds = 0.004;
  static constexpr size_t kMaxPorts = 64;   // input names (port 0 = inside Gridline; past the table: the last)
  static constexpr size_t kStreams = 1024;  // thinned streams (bend / pressure / CC 74 per input, channel, note)
  static constexpr uint32_t kNoSeq = UINT32_MAX;

  // `capacity` is rounded up to a power of two (at least kMinCapacity). Allocates everything here.
  explicit PlayedLog(size_t capacity = kDefaultCapacity);
  ~PlayedLog();
  PlayedLog(const PlayedLog&) = delete;
  PlayedLog& operator=(const PlayedLog&) = delete;

  // An MPE setup (Settings > MIDI) in force from `t` on (R8: replay reads a member channel's bend, pressure and
  // CC 74 as the setup then said). Kept apart from the ring (the last kMpeSetups changes), so an old one is not lost.
  struct MpeSetup {
    double t = 0;
    MpeZoneConfig zones;
    float bendRange = 48.0f;
  };
  static constexpr size_t kMpeSetups = 32;
  void mpeSetup(double t, const MpeZoneConfig& zones, float bendRange);  // (no-op when it equals the newest)
  std::vector<MpeSetup> mpeSetups() const;  // oldest first

  size_t capacity() const { return cap_; }
  bool enabled = true;          // "Listen to what I play" (capture.enabled)
  double keepSeconds = 600;     // capture.keepMinutes
  bool keepExpression = true;   // bend, pressure and controllers are kept (else notes, pedal, programs only)

  // ---- writers (one at a time: the owner's lock). No allocation. ----
  // The input `name`'s number (1..kMaxPorts-1), added on first use; "" = 0.
  uint16_t port(const char* name);
  // Appends a MIDI 1.0 message from input `port` at `t`; returns its seq (a value the thinning holds back has one
  // too: it is written later, or dropped for a newer one), or kNoSeq when it is not kept (listening off, a
  // message that is never kept, expression while keepExpression is off).
  uint32_t append(double t, uint16_t port, uint8_t status, uint8_t d1, uint8_t d2, uint8_t flags = 0);
  // A MIDI 2.0 event (`umpKind` a midi2::HighResMidiEvent::Kind) on MIDI `channel`: `status`, `d1`, `d2` its
  // MIDI 1.0 equivalent; a per-note kind has none (`perNote`: `d1` is its note, `index` its controller), and is
  // kept with kind 0. `hi` is the full value (the 16-bit velocity or the 32-bit value).
  uint32_t appendUmp(double t, uint16_t port, uint8_t umpKind, uint8_t channel, uint8_t status, uint8_t d1, uint8_t d2, uint32_t hi,
                     uint8_t index, bool perNote);
  void clear();  // "Forget what I played"

  // ---- the interface thread ----
  void mark(uint32_t seq, const PlayedMark& m);  // (m.seq is set to seq)
  // A note the interface played (App::playedNoteOn / Off): from an input (`driverSeq`, the seq its driver thread
  // logged it under) it is only marked, so nothing is kept twice; played inside Gridline (kNoSeq: the typing
  // keys, the on-screen keys, pads, OSC, a gamepad) it is appended as port 0 at `t` (the drivers' clock) and
  // marked. `velocity` 0 = a note-off. Returns the event's seq (kNoSeq: not kept). (Appending: the owner's lock.)
  uint32_t interfaceNote(double t, uint32_t driverSeq, int pitch, int velocity, const PlayedMark& m);
  const PlayedMark* markOf(uint32_t seq) const;  // nullptr: never marked (or overwritten since)

  // ---- readers (under the owner's lock) ----
  // Every kept event with from <= t <= now (and not older than keepSeconds before now), oldest first (by the
  // driver's time, then the order of arrival); values the thinning still holds back are included.
  std::vector<PlayedEvent> events(double from, double now) const;
  size_t noteOns(double from, double now) const;  // the note-ons events() would read (no copy)
  // K-479 P3: note-ons newer than `after` (kNoSeq: all) within the keep before `now`, not taken by a recording
  // nor used as a control (what a capture could still take; no copy).
  size_t freshNotes(uint32_t after, double now) const;
  bool anyFresh(uint32_t after, double now) const;  // freshNotes() > 0, looked for from the newest back (K-573: asked every frame)
  uint32_t newestNoteSeq() const { return newestNote_; }  // the newest note-on's seq (kNoSeq: none since the last clear)
  size_t portCount() const { return portCount_; }
  uint64_t written() const { return written_; }  // events ever appended (since the last clear)
  double oldest() const;                          // the oldest event still in the ring (-1: none)
  // The ring holds less than keepSeconds at the current rate (the popover says so).
  bool shorterThanKeep(double now) const;
  std::string portName(uint16_t port) const;

 private:
  struct Stream;
  uint32_t store(const PlayedEvent& e);
  uint32_t thinned(PlayedEvent e, uint32_t key);
  Stream* stream(uint32_t key, bool create);
  void flushChannel(uint16_t port, int channel);
  size_t cap_ = 0, mask_ = 0;
  std::unique_ptr<PlayedEvent[]> ring_;
  std::unique_ptr<PlayedMark[]> marks_;
  std::unique_ptr<Stream[]> streams_;
  uint32_t seq_ = 0;       // every event taken (also one the thinning holds back): the marks' key
  uint64_t written_ = 0;   // events in the ring since the last clear (the next slot: written_ & mask_)
  char ports_[kMaxPorts][48] = {};
  size_t portCount_ = 1;
  uint32_t newestNote_ = kNoSeq;
  MpeSetup mpe_[kMpeSetups];
  size_t mpeCount_ = 0;  // changes ever (the newest at (mpeCount_ - 1) % kMpeSetups)
};

namespace played {
// Settings (capture.*): the minutes to keep (2, 5, 10, 20, 30 or 60; else 10), whether to listen, the ring's size
// for that keep (from the next start: 2 minutes a quarter of the default ring, 5 a half, 10 or more the default).
int keepMinutesOf(const Settings& s);
inline constexpr int kKeepChoices[] = {2, 5, 10, 20, 30, 60};
size_t capacityFor(int keepMinutes);
void applySettings(PlayedLog& log, const Settings& s);  // enabled, keepSeconds, keepExpression

// Notes from `events` (oldest first): each note-on paired with the note-off that ends it (the same input,
// MIDI channel and key; a note played inside Gridline by its channel), its channel and pitch from the mark,
// else `fallback` and the key as sent. Notes used as controls are left out. Held notes end at `now`.
std::vector<PlayedNote> notesOf(const PlayedLog& log, const std::vector<PlayedEvent>& events, ObjectId fallback, double now);
// The same with the events' marks given (marks[i] for events[i]; seq kNoSeq: unmarked).
std::vector<PlayedNote> notesOf(const std::vector<PlayedEvent>& events, const std::vector<PlayedMark>& marks, ObjectId fallback, double now);
// The last phrase: back from the last note while each note starts no more than `gapSeconds` after the one
// before ended (across channels and inputs). Notes a recording took are left out first.
std::vector<PlayedNote> lastPhrase(const std::vector<PlayedNote>& notes, double now, double gapSeconds = 4.0, bool keepRecorded = false);
}  // namespace played

}  // namespace gl
