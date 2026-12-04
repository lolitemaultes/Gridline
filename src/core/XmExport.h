// Gridline - K-433 (GitHub #81): Standard-compliant FastTracker II (.xm v0x0104) binary exporter.
// Clean-room writer producing exact Extended Module v0x0104 headers, FT2 RLE 0x80 bitmask-packed
// patterns, instrument headers with 12-point vol/pan envelopes and auto-vibrato, sample headers,
// and delta-encoded 8-bit / 16-bit signed PCM sample data.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "Song.h"
#include "TrackerChannel.h"

namespace gl::xm {

struct ExportOptions {
  // 0 = auto (uses song.xmChannels when strictXm is on, else smallest even count in 2..32 covering song).
  int forceChannels = 0;
  // When true, unsupported built-in synth instruments are bounced offline (single C-4 note) into
  // playable 16-bit samples; when false, they export as named 0-sample placeholders with warnings.
  bool bounceUnsupported = false;
  // Frequency table flag when no gl.tracker channel specifies Amiga periods (true = Linear, standard FT2).
  bool linearFreq = true;
};

struct ExportReport {
  int channels = 0;
  int patterns = 0;
  int orders = 0;
  int instruments = 0;
  int samples = 0;
  int bouncedInstruments = 0;
  int speed = 6;
  int bpm = 125;
  size_t bytes = 0;
  std::vector<std::string> warnings;
  std::vector<std::string> notes;
};

// The song as .xm patterns and an order list, without instruments: what plays in the playlist, slice
// by slice (a clip's offset, length and loop passes, gaps, overlapping clips merged into one
// pattern), with identical slices sharing a pattern. The exporter writes it; the validator checks it.
struct Arrangement {
  int channels = 0;
  int speed = 6, bpm = 125;                         // the module's start speed and BPM
  int restart = 0;                                  // order position the song loops back to
  std::vector<uint8_t> orders;                      // pattern of each order position
  std::vector<int> rows;                            // rows of each pattern
  std::vector<std::vector<tracker::Cell>> cells;    // each pattern's rows x channels
  int layerConflicts = 0;      // cells two overlapping clips wrote to the same channel and row (the top clip's kept)
  int firstConflictOrder = -1;
  int timingSlices = 0;        // clips or gaps that do not end on a row (rounded to whole rows)
  int droppedNotes = 0;        // notes or voices past the channel count
  int clampedNotes = 0;        // notes moved into C-0..B-7
  int invalidEffects = 0;      // non-.xm effects and volume-column values left out
  int tempoEffects = 0;        // Fxx written where an imported voice's speed or BPM changes
  int noteDelays = 0;          // EDx written for notes that start between rows
  int positions = 0;           // order positions the song needs (more than 256: tooManyOrders)
  int uniquePatterns = 0;      // different patterns it needs (more than 256: tooManyPatterns)
  bool tooManyOrders = false, tooManyPatterns = false;
};
// `channels` 0: the song's own count (Strict .xm's limit, else the lanes it needs, 2..32 even).
Arrangement arrange(const Song& song, int channels = 0);

// Serializes `song` to FastTracker II (.xm v0x0104) binary bytes.
bool exportXmBytes(const Song& song, std::vector<uint8_t>& out, ExportReport& report, const ExportOptions& opt = {}, std::string* err = nullptr);

// Writes `song` as a FastTracker II (.xm v0x0104) file to `path`.
bool exportXmFile(const Song& song, const std::string& path, ExportReport& report, const ExportOptions& opt = {}, std::string* err = nullptr);

// Short one-line summary of an export report for UI notifications and CLI output.
std::string exportSummary(const ExportReport& report, const std::string& fileName);

}  // namespace gl::xm
