// Gridline — a complete export ("render to file", RN-01..05, RN-07): one
// render (or one per mixer insert / playlist track) written to every chosen
// format, plus MIDI. Shared by the export dialog (worker thread) and the CLI.
#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <vector>
#include "../core/MidiFile.h"
#include "../core/Song.h"
#include "Export.h"
#include "Render.h"

namespace gl {

struct ExportSettings {
  RenderJob render;                  // scope, loops, tail, switches, quality, sample rate
  std::vector<ExportFormat> formats = {ExportFormat::Wav};
  bool midi = false;                 // also write a .mid of the scope
  int wavBits = 24;                  // 16 / 24 / 32 (float)
  int flacBits = 24;                 // 16 / 24
  DitherMode dither = DitherMode::Tpdf;
  int mp3Bitrate = 320, oggBitrate = 256, m4aBitrate = 256, opusBitrate = 192;
  ChannelMode channels = ChannelMode::Stereo;
  bool normalize = false;
  double normalizeDb = 0.0;          // peak target (dBFS); with normalizeLoudness: the peak ceiling
  // RN-09: normalise to an integrated loudness target (LUFS) instead of the peak.
  bool normalizeLoudness = false;
  double normalizeLufs = -14.0;
  bool tempoInfo = true;             // WAV: tempo / beats ('acid')
  bool markers = true;               // WAV: song markers inside the scope as cue points
  // Splitting (both off: one mix).
  bool splitMixer = false;           // one file per insert ("split mixer tracks")
  bool stemsMasterFx = false;        // stems go through the master effects
  bool stemsIncludeMaster = true;    // with split: also the full mix (the master's own file)
  std::vector<ObjectId> stemTracks;  // inserts to split (empty = every insert that carries sound)
  bool splitPlaylist = false;        // one file per playlist track
  bool splitPlaylistGroups = false;  // J-31: one file per playlist track group
  // Files: <folder>/<baseName>.<ext>; split parts use `partPattern` (see expandNamePattern).
  // With more than one kind of split on, each kind writes into its own subfolder of `folder`
  // (named below), so the sets never share a name; one kind alone writes into `folder` itself.
  // A name that would still repeat inside one folder gets " 2", " 3"... (never overwritten).
  std::string folder;
  std::string baseName = "Untitled";
  std::string partPattern = "%P - %N %T";
  std::string projectTitle;
  std::string mixerFolder = "Mixer tracks";
  std::string playlistFolder = "Playlist tracks";
  std::string groupsFolder = "Track groups";
  // K-406: which arrangement to export (-1 = current, >= 0 = arrangement index, -2 = all arrangements).
  int arrangement = -1;
  // K-475: off (the command line), a file that is there already is replaced. On (the app), it is kept: the new files of that
  // name take the next free number ("Song 2.wav" and "Song 2.flac"), but for the paths in `mayReplace`, which the user was
  // asked about. Looked up when a file is about to be written, so one that appeared meanwhile is kept too.
  bool keepExisting = false;
  std::vector<std::string> mayReplace;
  std::function<bool(const std::string&)> onDisk;  // tests: another kind of disk (empty: this one)
};

struct ExportOutcome {
  std::vector<std::string> files;   // written
  std::vector<std::string> errors;
  bool cancelled = false;
  int64_t frames = 0;               // frames of the (first) mix
  float peak = 0;                   // before normalising (first mix)
  double lufs = -144.0;             // RN-09: integrated loudness of the (first) mix as written
  bool ceilingLimited = false;      // loudness normalising stopped at the peak ceiling
};

// Writes everything. `progress` gets 0..1 and a short status line.
ExportOutcome runExport(const Song& song, const ExportSettings& s,
                        const std::function<void(double, const std::string&)>& progress = {},
                        const std::atomic<bool>* cancel = nullptr);

// K-475: the files runExport writes with these settings, in its order, if the disk stays as it is.
std::vector<std::string> plannedExportFiles(const Song& song, const ExportSettings& s);
// One export of several parts (arrangements, marker areas): `files`, written by the parts before, count as there and are
// never replaced.
void afterThese(ExportSettings& s, const std::vector<std::string>& files);
// Something is at this path (as the disk sees it: "song.wav" is "Song.wav" on macOS and Windows).
bool exportFileExists(const ExportSettings& s, const std::string& path);

// MIDI for an export scope (song / pattern / range).
MidiFileData exportScopeMidi(const Song& song, const RenderJob& job);
// WAV markers of the song markers inside the render scope (frame positions).
std::vector<WavMarker> scopeMarkers(const Song& song, const RenderJob& job, Tick start, Tick end);

}  // namespace gl
