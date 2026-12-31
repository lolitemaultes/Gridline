// Gridline — K-98: Project History Timeline & Named Checkpoints.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "Document.h"
#include "Song.h"

namespace gl::history {

// Edit domain filter categories for the session history timeline.
enum class Domain : uint8_t {
  All = 0,
  Checkpoints,
  Notes,
  Clips,
  Mixer,
  Plugins,
  Project,
  Count
};

const char* domainName(Domain d);
Domain classifyEditLabel(const std::string& label);

struct SongStats {
  int channels = 0;
  int patterns = 0;
  int clips = 0;
  int notes = 0;
  int effects = 0;
  double tempo = 140.0;
};

SongStats songStats(const Song& song);

// Clean human-readable diff between song `a` (baseline) and song `b` (target),
// e.g. "+2 channels, +14 notes, tempo 120 -> 128 BPM, +3 clips".
std::string diffSummary(const Song& a, const Song& b);

// Current UTC timestamp in ISO-8601 format ("YYYY-MM-DDTHH:MM:SSZ").
std::string currentTimestampIso();
// Formats a Unix epoch timestamp into "HH:MM:SS" (local or UTC fallback).
std::string formatTimeShort(int64_t epochSec);
// Formats an ISO-8601 timestamp into a compact display label ("YYYY-MM-DD HH:MM").
std::string formatTimestampDisplay(const std::string& iso);

// Captures a lightweight named checkpoint from `song` (omitting nested checkpoints from snapshotJson).
HistoryCheckpoint captureCheckpoint(const Song& song, const std::string& name, const std::string& timestampIso = "");

// Decodes a checkpoint's snapshotJson back into a Song.
bool decodeCheckpointSong(const HistoryCheckpoint& cp, Song& out, std::string* err = nullptr);

// Records a new named checkpoint into `doc` as a single undoable step.
bool saveCheckpoint(Document& doc, const std::string& name, const std::string& timestampIso = "");

// Restores the song state from the checkpoint with `checkpointId` as a SINGLE undoable step
// while preserving `Song::historyCheckpoints` so no checkpoints or history are destroyed.
// `projectFolder`: files the checkpoint names relative to the project (K-566: one made in, or shared by, a collab
// session: "Audio/<hash>.wav") are found there.
bool restoreCheckpoint(Document& doc, const std::string& checkpointId, std::string* err = nullptr, const std::string& projectFolder = {});

// Deletes a saved checkpoint by id as a single undoable step.
bool deleteCheckpoint(Document& doc, const std::string& checkpointId);

// Unified session timeline item combining live Document undo entries and saved named checkpoints.
struct TimelineEntry {
  bool isCheckpoint = false;
  size_t undoIndex = 0;       // 0 = start of session, 1..N = undo step position
  std::string label;
  std::string timestamp;
  std::string checkpointId;
  Domain domain = Domain::Project;
  bool applied = true;
  bool current = false;
};

// Builds the filtered session timeline from `doc`'s live undo stack and saved checkpoints.
std::vector<TimelineEntry> buildSessionTimeline(const Document& doc, Domain filter = Domain::All);
// K-471 P3 (tests): how many times buildSessionTimeline ran so far.
uint64_t sessionTimelineBuilds();

}  // namespace gl::history
