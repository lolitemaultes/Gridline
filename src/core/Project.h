// Gridline — project file (JSON) <-> Song (PJ-01, PJ-02).
//
// Schema history (older files are migrated on load; saves always write the latest):
//   v1  index-based references, fixed 96 PPQ, title only           (Gridline 0.1)
//   v2  stable object IDs, per-project PPQ, song info, nextId       (Gridline 0.2)
//   v3  plugin states, mixer (slots, sends), playlist tracks, colours (Gridline 0.3)
//   v4  MIDI controller links                                       (Gridline 0.4)
//   v5  internal controller links, channel note processors, sidechain sends (Gridline 0.5)
#pragma once
#include <functional>
#include <cstdint>
#include <string>
#include "Json.h"
#include "Song.h"

namespace gl {

inline constexpr int kProjectSchemaVersion = 11;  // v11 (0.8.0): what 0.7.9 would drop without a word (core/ProjectNeeds.h; only songs that use it)  // v10 (grid2-1118): one clip a grid slot, clip / scene launch settings  // v9 (K-224): Stage rooms (only projects with 2+ rooms); v7 (J-98): gl.bitcrush Bits law; v8 (J-104): Downsample -> Rate (Hz)
inline constexpr const char* kProjectFormatTag = "gridline-project";

bool loadProject(const std::string& path, Song& out, std::string* err = nullptr);
// The same from the file's text, already read (K-42); `path` places its relative references.
bool loadProjectText(const std::string& text, const std::string& path, Song& out, std::string* err = nullptr);
// Atomic: writes `<path>.tmp` then renames over `path`, so a crash never
// leaves a half-written project.
bool saveProject(const std::string& path, const Song& song, std::string* err = nullptr);
std::string projectToText(const Song& song);
// withFlOrigin = false leaves out Song::flOrigin (J-111: collaboration syncs it separately).
Json songToJson(const Song& song, bool withFlOrigin = true);
// K-471 P2 (tests): songToJson calls made on the thread that called markInterfaceThread() (the app's
// interface thread), which background duties (recovery copy, versions, autosave) must never make.
void markInterfaceThread();
uint64_t interfaceThreadSerializations();
// Accepts any known schema version (migrating it) and validates references.
bool songFromJson(const Json& j, Song& out, std::string* err = nullptr);
// While one lives (this thread), songFromJson builds the rack's automation lanes only from what the
// document says: a project saved without them gets none derived from its patterns. Collaboration
// builds each computer's song from the shared document; deriving them there differed per computer.
struct NoRackLaneMigration {
  NoRackLaneMigration();
  ~NoRackLaneMigration();
  NoRackLaneMigration(const NoRackLaneMigration&) = delete;
  NoRackLaneMigration& operator=(const NoRackLaneMigration&) = delete;
};
// Upgrades a parsed project document to the latest schema in place.
bool migrateProjectJson(Json& j, std::string* err = nullptr);
// K-5: some pattern holds, for one channel, a slide note and notes of more than one colour
// (a project saved before slides kept to their colour loads with Song::slidesAnyColour then).
bool slidesMeetOtherColours(const Song& s);
// GitHub #87: some slide note would change the velocity of a note it slides (a project saved
// before slides glided velocity loads with Song::slidesVelocity off then, so it sounds the same).
bool slidesChangeVelocity(const Song& s);

// J-111: one element of a project document, its references checked against
// `s` (collaboration applies remote edits element by element). The same code
// a whole-project load uses. patternFromJson: false for bad dimensions.
// clipFromJson: 0 ok, 1 dropped (its audio / automation source is missing),
// -2 its pattern is missing, -3 bad position.
void channelFromJson(const Json& jc, Channel& c, const Song& s);
// 0.7.9: one board source as the project writes it (no id; each field only when not the default), and
// back (fields clamped; false: a kind this version does not know). LFO presets use the same object.
Json lfoToJson(const SongLfo& l);
bool lfoFromJson(const Json& jl, SongLfo& l);
// 0.7.9: a mapping curve's settings in a link object ("curveSteps", "curveBend", "curvePoints"), each
// only when not the default (an older link writes and reads as before); read back clamped.
void curveShapeToJson(const CurveShape& c, Json& o);
void curveShapeFromJson(const Json& o, CurveShape& c);
Json articulationsToJson(const std::vector<Articulation>& map);
std::vector<Articulation> articulationsFromJson(const Json* arr);  // null or not a map: empty
Json channelToJson(const Channel& c);  // the project document's channel object (K-169: layer presets)
bool patternFromJson(const Json& jp, Pattern& p, const Song& s);
int clipFromJson(const Json& jc, Clip& c, const Song& s);
void automationClipFromJson(const Json& ja, AutomationClip& a);

// A note's properties beyond start / length / pitch / velocity, as the project document stores them
// (K-281: the assistant tools read and write notes with every property the file knows).
void noteExtrasToJson(const Note& n, Json& jn);
void noteExtrasFromJson(const Json& jn, Note& n);

// The format version songToJson writes for `s` (8 to kProjectSchemaVersion: the oldest that holds it).
int projectSchemaFor(const Song& s);
// One plugin state as the project document stores it ("plugin" objects).
Json pluginStateToJson(const PluginState& p);
PluginState pluginStateFromJson(const Json& j);

// One mixer track (mixer track state files, J-12). FromJson fills everything
// but the id; sends keep the ids found in the JSON (callers remap them).
Json mixerTrackToJson(const MixerTrack& m);
void mixerTrackFromJson(const Json& j, MixerTrack& m);

// Writes `text` to `path` atomically (temp file + rename). Nothing is left
// behind on failure, and an existing read-only file is not replaced.
bool writeFileAtomic(const std::string& path, const std::string& text, std::string* err = nullptr);
// K-472 V0: writeFileAtomic that also forces the bytes to the disk before the rename and syncs the
// folder after it (projects, backups, the recovery copy): after a power cut the file is either the
// old one or the new one, never empty or cut short. A failed write leaves the old file untouched.
bool writeFileSynced(const std::string& path, const std::string& text, std::string* err = nullptr);
// K-472 V1: writeFileSynced that hands the synced temp file to `check` before the rename; when it
// returns false the temp is removed, the old file stays and the call fails (errno EIO). Versions and
// the live copy read their bytes back here, so a damaged write never replaces a good one.
bool writeFileSyncedChecked(const std::string& path, const std::string& text, const std::function<bool(const std::string& tmp)>& check,
                            std::string* err = nullptr);
// K-472 V1 (tests; GRIDLINE_DEV_WRITE_FAIL=enospc@<n>[x<count>] in the app): `count` synced writes,
// starting with the `nth` from now on, fail part way with `errnum` (ENOSPC, EIO, EACCES). errnum 0
// turns it off.
void setWriteFaultForTests(int errnum, int nth = 1, int count = 1);
// K-472 V7: a synced write done elsewhere (the recording spill's appends) takes its turn of the fault switch above:
// the errno this write must fail with, else 0.
int takeSyncedWriteFault();
// J-78: why writing `path` failed (errno), in words the user can act on:
// "cannot write Song.flp: no permission to write in /x (read-only folder or
// disk). Choose another folder."
std::string fileWriteError(const std::string& path, int errnum);
// False (with the reason) when `path` is a folder or an existing read-only file.
bool checkWritableTarget(const std::string& path, std::string* err = nullptr);

}  // namespace gl
