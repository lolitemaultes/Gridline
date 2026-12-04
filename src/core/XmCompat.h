// Gridline - K-433 (GitHub #81): Strict FastTracker II (.xm) compatibility mode,
// real-time validator, guards, and FT2 cell authoring helpers.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include "Song.h"
#include "TrackerGrid.h"

namespace gl {
class Document;
}

namespace gl::xm {

// ---- FastTracker II (.xm v0x0104) specification limits ----
inline constexpr int kMinChannels = 4;            // configurable minimum in Strict .xm mode (binary format allows 2..32 even)
inline constexpr int kMaxChannels = 32;           // FT2 maximum channels (even)
inline constexpr int kDefaultChannels = 8;        // default channel count when enabling Strict .xm mode
inline constexpr int kMaxInstruments = 128;       // FT2 maximum instruments
inline constexpr int kMaxSamplesPerInstrument = 16;
inline constexpr int kMaxPatterns = 256;
inline constexpr int kMaxRows = 256;
inline constexpr int kMaxOrders = 256;
inline constexpr int kMaxEnvPoints = 12;
inline constexpr int kMinMidiPitch = 12;          // C-0 (FT2 note 1)
inline constexpr int kMaxMidiPitch = 107;         // B-7 (FT2 note 96)
inline constexpr int kMinBpm = 32;
inline constexpr int kMaxBpm = 255;
inline constexpr int kMinSpeed = 1;
inline constexpr int kMaxSpeed = 31;

// Clamps a channel count to an even value in [kMinChannels, kMaxChannels].
int clampChannelLimit(int channels);
// Active channel limit for `song` (4..32 even). Uses `song.xmChannels` if set, else a default >= 8.
int channelLimit(const Song& song);
// True when the song contains imported multi-channel tracker streams (with kHasState lanes).
bool hasImportedLanes(const Song& song);
// Minimum even FT2 pattern channel count needed to represent `song` (at least 2, may exceed 32 if invalid).
// The same count the exporter lays the song out in (laneLayout().total).
int usedChannels(const Song& song);

// Where each instrument's notes go in the .xm pattern: imported tracker voices keep their own channel
// (0..importedLanes-1); a Gridline channel with drawn notes or steps takes `span` channels from `base`
// on, as many as the Tracker shows it with in its busiest pattern. One layout for the validator's
// channel count and the exporter, so the two cannot disagree.
// A channel's drawn notes and steps in one pattern, in the columns the Tracker shows them in
// (note[i]: the column of the pattern's i-th note of the channel, -1 for an imported voice;
// steps: {step index, column}). `count`: columns used.
struct ChannelColumns {
  std::vector<int> note;
  std::vector<std::pair<int, int>> steps;
  int count = 0;
  bool imported = false;
};
ChannelColumns channelColumns(const Song& song, const Pattern& p, ObjectId channel);

struct LaneLayout {
  int importedLanes = 0;
  std::map<ObjectId, int> base, span;
  int total = 0;
};
LaneLayout laneLayout(const Song& song);

// ---- Instrument & effect rules ----
bool isXmInstrumentType(const std::string& pluginType);
bool isConvertibleSamplerType(const std::string& pluginType);
bool isValidXmEffect(uint8_t efx, uint8_t param);
bool isValidXmVolCol(uint8_t vol);
// Maps a typed character ('0'..'9', 'A'..'F', G/H/K/L/P/R/T/X) to its FT2 effect code.
bool parseXmEffectLetter(int ch, uint8_t& efx);
// Human-readable description of an FT2 effect for the status bar.
std::string effectHelp(uint8_t efx, uint8_t param);
// Default FT2 timing (speed, bpm, rowsPerBeat) derived from `song`.
void deriveSongTiming(const Song& song, int& speed, int& bpm, int& rowsPerBeat);

// ---- Song toggles & guards (1-step undoable) ----
void setStrictXm(Document& doc, bool enabled, int channels = 0);
void setStrictXmChannels(Document& doc, int channels);

// Guard helpers called by UI actions when `song.strictXm` is true.
// Return true if allowed; when false, `reason` holds a short user-facing explanation.
bool canAddChannel(const Song& song, std::string* reason = nullptr);
bool canUseInstrument(const Song& song, const std::string& pluginType, std::string* reason = nullptr);
bool canAddMixerEffect(const Song& song, std::string* reason = nullptr);
bool canCreateAutomation(const Song& song, std::string* reason = nullptr);
bool canAddOrderEntry(const Song& song, int currentOrderCount, std::string* reason = nullptr);
bool canAddPattern(const Song& song, std::string* reason = nullptr);
bool canSetPatternRows(const Song& song, int rows, std::string* reason = nullptr);
bool canUseNotePitch(const Song& song, int midiPitch, std::string* reason = nullptr);

// ---- Real-time compatibility validator ----
enum class Severity : uint8_t { Error = 0, Warning };

enum class Code : uint8_t {
  TooManyChannels = 0,
  TooManyInstruments,
  HostedPlugin,
  UnsupportedPlugin,
  SamplerConvertible,
  TooManySamples,
  EnvelopePoints,
  SampleReverse,
  PatternTooLong,
  TooManyPatterns,
  TooManyOrders,
  LayeredOrder,
  AudioClips,
  NoteOutOfRange,
  InvalidXmEffect,
  InvalidXmVolCol,
  UnsupportedNoteProps,
  OffGridNotes,
  MixerEffects,
  MixerRouting,
  MixerStripEq,
  AutomationClips,
  SongLfos,
  ModLinks,
  TempoRange,
  SwingGroove,
  ChordTrack,  // K-102: the song's chords and key changes (kept in the project, not in the .xm)
  NoteFx,           // channel note effects
  LayerChannel,     // layer channels
  ChannelEcho,      // channel echo
  ChannelPitch,     // channel transpose / pitch: whole semitones go into the notes, cents are left out
  PlaylistTiming,   // a clip or gap that does not end on a pattern row
  Count
};

// One rule per code: how serious it is and, for what the export leaves out, what the export does
// about it (nullptr: the exporter handles it itself and says so in its own notes). The validator's
// issues and the exporter's warnings both come from this table.
struct Rule {
  Code code;
  Severity severity;
  const char* exportEffect;
};
const Rule& rule(Code c);

enum class FixKind : uint8_t {
  None = 0,
  JumpChannel,
  JumpPatternRow,
  JumpMixer,
  JumpSong,
  RaiseChannelLimit,
  ConvertSampler,
  ClampPatternRows,
  ClearMixerFx,
  ClearAutomations,
  ResetSwing,
};

struct Issue {
  Severity severity = Severity::Error;
  Code code = Code::TooManyChannels;
  std::string title;
  std::string detail;
  FixKind fix = FixKind::None;
  ObjectId channelId = kNoId;
  ObjectId patternId = kNoId;
  ObjectId mixerId = kNoId;
  int row = -1;
  int slot = -1;
  int targetValue = 0;
};

struct ValidationReport {
  int usedChannels = 0;
  int channelLimit = kDefaultChannels;
  int instruments = 0;
  int patterns = 0;
  int orders = 0;
  int errors = 0;
  int warnings = 0;
  std::vector<Issue> issues;

  bool clean() const { return errors == 0 && warnings == 0; }
  bool hasErrors() const { return errors > 0; }
  bool hasCode(Code c) const {
    for (const auto& i : issues)
      if (i.code == c) return true;
    return false;
  }
};

// Validates `song` against FastTracker II (.xm) constraints.
// If `overrideChannelLimit` > 0, checks channel capacity against that limit (otherwise channelLimit(song) when
// strictXm is on, or kMaxChannels when strictXm is off).
ValidationReport validateSong(const Song& song, int overrideChannelLimit = 0);

// ---- Strict .xm pattern cell authoring helpers ----
// Writes any valid FT2 effect (`0..F, G/H/K/L/P/R/T/X`; `efx < 0` clears) onto the note sounding at (row, column),
// creating an authored Note::tracker stream if the note doesn't already carry one.
trk::Result setXmEffect(std::vector<Note>& notes, const trk::Track& t, const trk::Grid& g, int row, int column, int lane, int efx, int param);
// Writes any valid FT2 volume column byte (`0`, `0x10..0x50`, `0x60..0xFF`; `volByte < 0` clears).
trk::Result setXmVolume(std::vector<Note>& notes, const trk::Track& t, const trk::Grid& g, int row, int column, int lane, int volByte);

}  // namespace gl::xm
