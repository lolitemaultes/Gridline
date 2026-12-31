// Gridline — project interop (PJ-04, FI): the files a project refers to
// (samples, impulse responses, images, audio editor takes), collecting them
// into a project folder ("export project data files"), project bones,
// zipped projects, relative paths, and finding / relinking missing files.
//
// File references live in plugin states, each plugin type in its own format
// (a bare path, a text model with paths on some of its lines, a JSON document,
// patches holding other plugin states). The walk in ProjectInterop.cpp knows
// them all and every function here goes through it, so they all agree on what
// a reference is: a callback sees a plain path ("sf2:<bank>#<n>" and
// "file:<path>" arrive as the file) and never sees a value that names no file
// ("tone:", "builtin:", "media:", "factory:", "none").
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "Song.h"

namespace gl {

// True for strings that name a media / data file by extension (audio, MIDI,
// images, sound fonts, impulse responses, …).
bool looksLikeFilePath(const std::string& s);

// Calls `fn` for every file reference in the song (channels, note
// processors, mixer slots, all arrangements). `fn` may change the path; the
// state is rewritten when it does. Returns the number of references changed.
int forEachFileRef(Song& song, const std::function<void(std::string& path)>& fn);
// R9-05: the files `song` refers to inside `cacheRoot` (an imported module's or archive's unpacked
// samples) copied into `folder` and `song` pointed at the copies, so a saved project does not depend
// on a cache that may be cleared. Copies with the same content are reused. Returns how many
// references moved (0: none in the cache); `err` gets the first copy that failed.
// R10-01: with `relativeTo` (the project's folder) the song names the copies relative to it, so the
// project and its folder can move together (loadProject resolves them against the project).
int adoptCacheFiles(Song& song, const std::string& cacheRoot, const std::string& folder, std::string* err = nullptr, const std::string& relativeTo = "");
// R11-02: the folders Gridline makes beside a project ("Edited audio", "<name> Samples") travel
// with it. Each pair is a source folder and the name it takes inside `projectDir`; a file the song
// refers to inside a source folder is copied to that name in `projectDir` (unless the same file or
// the same content is there already: a save in place copies nothing) and named relative to
// `projectDir`. Returns how many references changed; `err` gets the first copy that failed.
int adoptProjectFolders(Song& song, const std::vector<std::pair<std::string, std::string>>& folders, const std::string& projectDir,
                        std::string* err = nullptr);
// R12-01: the Gridline-made folders the song's files live in, wherever that is (a project saved two
// "Save as" steps ago still holds them): an "Edited audio" folder or a "<name> Samples" folder that
// sits beside a Gridline project file (<name>.gridline or .gridline.json; for "Edited audio" any
// Gridline project file there). Pairs for adoptProjectFolders: "Edited audio" keeps its name, a
// samples folder takes `newStem` + " Samples". Folders that are not Gridline's (a sample library
// named "Drum Samples" with no project beside it) are never listed.
std::vector<std::pair<std::string, std::string>> gridlineMadeFolders(Song& song, const std::string& newStem);
// ---- files Gridline made itself (presets that keep their sound) ----
// The folders whose audio Gridline writes and may remove again on this computer: the unpack cache
// (an imported module's samples, an opened archive's files: removed when their project closes or
// the cache is cleared) and the settings folder (edited and drawn audio of a project not saved yet,
// dropped and imported files).
std::vector<std::string> gridlineFileRoots();
// `path` is a file Gridline made: inside one of `roots` (but not its rendered instruments, which are
// kept for good), or in an "Edited audio" or "<name> Samples" folder beside
// a Gridline project. A preset carries such files with it (bundleStateFiles); files from the
// person's own folders are only referred to.
bool isGridlineMadeFile(const std::string& path, const std::vector<std::string>& roots);
// The files `st` refers to that Gridline made (isGridlineMadeFile) copied into `folder` and named
// relative to `relativeTo` ("<preset> samples/x.wav"), so the state keeps its sound wherever the
// originals go. A copy with the same name and content is reused; another file of the same name is
// numbered. Returns how many references changed; `err` gets the first copy that failed.
int bundleStateFiles(PluginState& st, const std::string& folder, const std::string& relativeTo, const std::vector<std::string>& roots,
                     std::string* err = nullptr);
// The other way, for a state read from a file in `baseDir` (a preset): relative names found there
// become absolute; an absolute name whose file is gone is looked for where Gridline's folders are
// now (relinkGridlineFile). Returns how many references changed.
int resolveStateFiles(PluginState& st, const std::string& baseDir, const std::vector<std::string>& roots);
// A file in Gridline's own folders that is not where a saved name says (the settings or cache folder
// moved: another HOME, a data folder, another user name; an unpacked copy made again under another
// version's name): its place under the matching root of `roots` now. "" when it is not found there.
std::string relinkGridlineFile(const std::string& path, const std::vector<std::string>& roots);
// The same for every reference of `song` whose file is missing. Returns how many changed.
int relinkGridlineFiles(Song& song, const std::vector<std::string>& roots);

// The file references of one plugin state (same rules as forEachFileRef).
// Returns true when `fn` changed one.
bool forEachStateFileRef(PluginState& state, const std::function<void(std::string& path)>& fn);
// The same with folder references too (a cabinet folder): `folder` tells them apart. For code that
// moves references as they are; a folder in a shared project is a manifest file (see below).
int forEachRef(Song& song, const std::function<void(std::string& path, bool folder)>& fn);
bool forEachStateRef(PluginState& state, const std::function<void(std::string& path, bool folder)>& fn);
// A path that says where a file is on some computer: from a root ("/..."), a drive ("C:\..."; also on another
// system) or a network share. And the name at its end ("a/b/" -> "b").
bool isFullPath(const std::string& path);
std::string nameInPath(const std::string& path);
// Unique referenced paths, in first-seen order.
std::vector<std::string> referencedFiles(const Song& song);
// Referenced files that do not exist (relative paths count as missing).
std::vector<std::string> missingFiles(const Song& song);
std::vector<std::string> missingAmong(const std::vector<std::string>& refs);  // the same over a list (from any thread)

// Relative references (e.g. "Samples/kick.wav" in a zipped project) become
// absolute against `baseDir` when the file exists there. So do full paths saved on
// the other kind of system ("C:\..." on Linux and macOS, "/home/me" on Windows)
// when the file lies beside the project. Returns how many.
int resolveRelativePaths(Song& song, const std::string& baseDir);

// A multisample map (.sfz) refers to more files, by paths of any shape: relative through folders,
// through default_path, absolute, through #define, in #include files. A packed map is one flat text
// that names its samples directly, so it plays wherever it is put with its samples beside it.
struct SfzBundle {
  std::string text;                                          // the map, naming its members
  std::vector<std::pair<std::string, std::string>> members;  // source file -> name in the map
  std::vector<std::string> missing;                          // samples and includes that are not there
  bool ok = false;
};
// `memberName` chooses each sample's name (default: its file name, made unique).
SfzBundle sfzBundle(const std::string& path, const std::function<std::string(const std::string& source)>& memberName = {});

// A folder reference in a project whose files are stored by content (shared projects): a small file
// with this extension lists each file's real name and its stored name beside the manifest.
inline constexpr const char* kFolderManifestExt = ".cabinet";
bool isFolderManifest(const std::string& path);
std::string folderManifestText(const std::vector<std::pair<std::string, std::string>>& files);  // real name, stored name
// The files of a folder reference, a folder or a manifest: path, real name.
std::vector<std::pair<std::string, std::string>> folderRefFiles(const std::string& ref);
// File names a map or a manifest needs beside it. Empty for any other file.
std::vector<std::string> bundleMembers(const std::string& path);

// The sidecars of files that travel ("<file>.origin.json", "<file>.source.json"): target name ->
// text. `files` maps source -> target. An origin's sources follow: relative to the file when they
// travel too, else a bare name, and an unpacked link of a chain keeps its own sidecar under `freeName`.
std::map<std::string, std::string> sidecarsFor(const std::map<std::string, std::string>& files,
                                               const std::function<std::string(const std::string& fileName)>& freeName);

// K-47: progress and Cancel for the exports that can take long. Called from whichever thread runs
// the export. Without one an export runs to its end, as before.
struct ExportControl {
  std::function<void(double done, const std::string& status)> progress;  // 0..1, a short status line
  const std::atomic<bool>* cancel = nullptr;
  bool cancelled() const { return cancel && cancel->load(std::memory_order_relaxed); }
};

struct CollectReport {
  int copied = 0;                       // files copied
  int reused = 0;                       // identical file already in the folder
  std::vector<std::string> missing;     // references whose file does not exist
  // Files third-party plugins name inside their own saved state. They are packed too, but only the
  // plugin can change where it looks, so the person has to be told.
  std::vector<std::string> insidePlugins;
  // Paths to real files still in the written project: the check after every package. Empty unless a
  // state holds a reference in a form the walk does not know.
  std::vector<std::string> unpacked;
  std::map<std::string, std::string> moved;  // old path → new path
  std::string error;
  bool cancelled = false;               // stopped by ExportControl; what it had written is gone again
  std::vector<std::string> created;     // files this run added to a folder (not ones that were there)
};
// Copies every existing referenced file into `folder` (unique names; a file
// already there with the same content is reused) and points the references
// at the copies: absolute paths, or paths relative to `relativeTo` when given.
// A multisample map (.sfz) gets a folder of its own, with its samples beside it
// and the map rewritten to name them; a folder reference is copied as a folder.
// With a control the copies go through a temporary name, so a stopped copy leaves no cut-off file,
// and whatever this run added is removed again after a failure or a Cancel (undoCollect).
CollectReport collectFiles(Song& song, const std::string& folder, const std::string& relativeTo = "", const ExportControl* control = nullptr);
// Removes the files a collect added and the folders that leaves empty, up to `folder` itself.
void undoCollect(const CollectReport& report, const std::string& folder);

// "Export project data files": `<folder>/<name>.gridline` + `<folder>/Samples/…`
// with relative references. The song in memory is not changed. K-47: a failure or a Cancel takes away
// what this run added (the whole folder when it made it); `error` or `cancelled` says so.
CollectReport exportProjectDataFiles(const Song& song, const std::string& folder, const std::string& name, const ExportControl* control = nullptr);
// "Export project bones": data files + one MIDI file per pattern and for the
// song (MIDI/), every channel's instrument state (Presets/) and every mixer
// track's effect chain (Presets/chains/). K-133: over an earlier export, its files are replaced
// only when every new one was written; a failure or a Cancel leaves the earlier export as it was.
struct BonesReport {
  CollectReport files;
  int midiFiles = 0, presets = 0, chains = 0;
};
BonesReport exportProjectBones(const Song& song, const std::string& folder, const std::string& name, const ExportControl* control = nullptr);
// Zipped project: the project (relative references) + its files in one .zip. A failure or a Cancel
// leaves the target as it was (ZipWriter). The song's video (K-94) stays out, named but not where it is, unless
// `withVideo` asks for it.
CollectReport exportZippedProject(const Song& song, const std::string& zipPath, const std::string& name, const ExportControl* control = nullptr,
                                  bool withVideo = false);
// Absolute paths to files that exist on this computer, found anywhere in a project's text.
std::vector<std::string> absolutePathsInProject(const std::string& projectText);
// Extracts a zipped project into `dir` and returns the project file inside it
// (.gridline / .gridline.json, or an FL Studio .flp) in `projectFile`.
bool unpackZippedProject(const std::string& zipPath, const std::string& dir, std::string& projectFile, std::string* err = nullptr);

// ---- missing files ----
struct RelinkOptions {
  bool matchStem = true;      // "kick.wav" may be found as "kick.flac"
  bool recursive = true;
  size_t maxFiles = 200000;   // stop indexing after this many files
  const std::atomic<bool>* cancel = nullptr;  // K-42: stops the walk
  std::map<std::string, uintmax_t> sizeHints;  // missing path → expected size (tie-break)
};
struct RelinkReport {
  std::map<std::string, std::string> found;  // missing path → replacement
  std::vector<std::string> notFound;
  size_t indexed = 0;
  bool shallow = false;  // K-42: `folder` is on a web or network drive: only that folder was searched
};
// Searches `folder` for each missing file by name (then by name without the
// extension); several candidates are ranked by matching parent folders, then
// by size hint. Does not change the song.
RelinkReport findReplacements(const std::vector<std::string>& missing, const std::string& folder, const RelinkOptions& o = {});
// Points every reference to a key of `map` at its value. Returns how many changed.
int relinkFiles(Song& song, const std::map<std::string, std::string>& map);

}  // namespace gl
