// Gridline - J-192: the two programs Import from URL runs (yt-dlp, ffmpeg): where they are,
// installing them on first use and keeping both current.
//
// Where they come from, first match wins:
//   yt-dlp   GRIDLINE_YTDLP > the copy Gridline installed or updated (data folder) > the copy
//            inside the app > the system's (PATH, Homebrew, ...)
//   ffmpeg   GRIDLINE_FFMPEG > the copy Gridline installed or updated (data folder), unless the
//            app carries a newer ffmpeg > the copy inside the app > the system's
// (The updated copies come before the ones inside the app: the app's own folder is read-only and
// signed, so updates go to <data folder>/gridline/tools. An ffmpeg there without a version record,
// such as one installed by an older Gridline, comes after the app's own.)
//
// The copy inside the app (the Flatpak; release packages up to 0.7.9, K-498): a "tools" folder
// (macOS Gridline.app/Contents/Resources/tools, Windows <install folder>/tools, Linux
// share/gridline/tools), made by tools/release/fetch-media-tools.py from pinned, checked sources.
// The automatic install (builds without that folder) and the updates: yt-dlp from yt-dlp's GitHub
// releases, checked against that release's SHA2-256SUMS; ffmpeg from the newest Gridline release's
// "media-tools" archive for this computer, checked against Gridline's SHA256SUMS (and its minisign
// signature when this build carries a release key, as for the app's own updates). Both into
// <data folder>/gridline/tools, with size limits. Nothing is replaced until the new file is
// checked and runs (--version / -version); the old copy is kept as <name>.previous and the new one
// is put in place with a rename.
// BSD systems (no official binaries): the system's programs, else yt-dlp's Python zipapp run by
// the system's python3; ffmpeg from the system's packages. The system's copies and the ones an
// environment variable names are never updated by Gridline.
//
// Updates: at most once a day, at start-up behind the splash screen (Settings > General > Check
// for updates and Settings > Files > Keep yt-dlp and FFmpeg up to date both on; ToolsUpdater, in the
// background with a time limit, never holding up the start) and when Import from URL is used.
// A failed update keeps the copies in use and is tried again at the next start. docs/updates.md.
// K-498 (0.8.0): the release packages no longer carry the tools. On the systems Gridline has
// downloads for (macOS, Windows, Linux with glibc), the same start-up check also sets up a tool that
// is missing (no copy of Gridline's, none the system has, none an environment variable names), with
// the same checks, at every start until it is there; Import from URL still offers the set-up too.
//
// The network is injected (update::Fetcher / update::Downloader), so the tests run offline.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "Update.h"
#include "UpdateVerify.h"

namespace gl::mediatools {

enum class From { None, Override, Installed, Bundled, System };
const char* fromName(From f);  // "override", "installed", "bundled", "system", "none"

struct Tool {
  From from = From::None;
  std::string path;                 // the program ("" = not found)
  std::vector<std::string> prefix;  // run as prefix + [path]: {"/usr/bin/python3"} for the zipapp
  std::vector<std::string> argv() const;  // prefix + path
  bool found() const { return !path.empty(); }
};

// Folders. bundledDir: the "tools" folder of the running app ("" when there is none);
// installDir: <data folder>/gridline/tools.
std::string bundledDir();
std::string installDir();
std::string exeName(const std::string& base);  // "yt-dlp" / "yt-dlp.exe"
// The first executable `name` on PATH or in the usual places (/opt/homebrew/bin, /usr/local/bin,
// /usr/bin, /usr/pkg/bin, %LOCALAPPDATA%\Microsoft\WinGet\Links, scoop, chocolatey).
std::string findOnSystem(const std::string& name);

// `installed` / `bundled` default to installDir() / bundledDir(); `system` false skips the search.
// ffmpeg: the installed copy comes first when it has a version record (ffmpeg.version) that is at
// least the version of the app's own copy (or that version is not known); otherwise the app's own.
struct Search {
  std::string installed, bundled;
  bool system = true;
};
Tool locateYtdlp(const Search& s);
Tool locateFfmpeg(const Search& s);
inline Tool locateYtdlp() { return locateYtdlp(Search{installDir(), bundledDir(), true}); }
inline Tool locateFfmpeg() { return locateFfmpeg(Search{installDir(), bundledDir(), true}); }

// ---- downloads for this computer ----
// yt-dlp's release asset: yt-dlp_macos (universal), yt-dlp.exe / yt-dlp_arm64.exe,
// yt-dlp_linux / yt-dlp_linux_aarch64; "" elsewhere (BSD: the zipapp "yt-dlp" needs python3).
std::string ytdlpAsset(const update::Target& t);
// Gridline's archive with ffmpeg and ffprobe: Gridline-<version>-media-tools-<os>-<arch>.zip
// (macOS: "universal"; Windows: x64 / arm64), "" for systems without one.
std::string mediaToolsAsset(const std::string& version, const update::Target& t);
inline constexpr const char* kYtdlpLatest = "https://api.github.com/repos/yt-dlp/yt-dlp/releases/latest";

using Progress = std::function<void(int64_t got, int64_t total)>;
struct Net {
  Net() = default;
  Net(update::Fetcher f, update::Downloader d) : fetch(std::move(f)), download(std::move(d)) {}
  update::Fetcher fetch;
  update::Downloader download;
  // When any is set, Gridline's SHA256SUMS must carry a valid minisign signature by one of these
  // (this build's release keys by default, as for the app's own updates; tests set their own).
  std::vector<update::MinisignKey> keys = update::releaseKeys();
};
// Size limits: a download bigger than this is refused (by its listed size, and while it arrives).
inline constexpr int64_t kMaxYtdlpBytes = 200ll * 1024 * 1024;
inline constexpr int64_t kMaxMediaToolsBytes = 400ll * 1024 * 1024;
// Runs `<tool> --version` (up to `seconds`); its first line, "" when it does not run.
std::string runVersion(const std::vector<std::string>& argv, double seconds = 60);

struct InstallResult {
  bool ok = false;
  std::string path, version, error;  // error: English, one line
};
// The newest yt-dlp for this computer into `dir` (yt-dlp[.exe], yt-dlp.version). `asset` ""
// = ytdlpAsset(currentTarget()). An existing copy is kept as yt-dlp.previous until the new one
// is checked and runs; then it is replaced in one rename.
InstallResult installYtdlp(const Net& net, const std::string& dir, const Progress& progress, const std::atomic<bool>* cancel,
                           const std::string& asset = "");
// ffmpeg (and ffprobe) from the newest Gridline release that has a media-tools archive for
// this computer (`asset` "" = mediaToolsAsset(<that release>, currentTarget())).
InstallResult installFfmpeg(const Net& net, const std::string& dir, const Progress& progress, const std::atomic<bool>* cancel,
                            const update::Target& target);
// Daily update: due when on and the last check is a day old (or the clock went back).
bool updateDue(bool on, int64_t lastCheck, int64_t now);
// The start-up check behind the splash: Check for updates (update.auto) and Keep yt-dlp and FFmpeg
// up to date (import.urlAutoUpdate) both on, not turned off for this run (`disabled`), and a day
// since the last complete check (import.urlLastUpdateCheck).
bool startupDue(bool updateAuto, bool toolsAuto, int64_t lastCheck, int64_t now, bool disabled);
struct UpdateResult {
  bool checked = false, updated = false;
  std::string version, error;
};
// Asks for the newest yt-dlp release; when its tag differs from `currentVersion`, installs it into
// `dir` (installYtdlp). Never touches the copy inside the app.
UpdateResult updateYtdlp(const Net& net, const std::string& dir, const std::string& currentVersion, const std::atomic<bool>* cancel,
                         const std::string& asset = "", const Progress& progress = nullptr);
// The version a folder's yt-dlp.version file names ("" when none).
std::string recordedVersion(const std::string& dir);

// ---- ffmpeg's version ----
// <dir>/ffmpeg.version (written by installFfmpeg / updateFfmpeg), one "key value" per line:
// "ffmpeg 9.0.2", "release 0.7.9" (the Gridline release whose archive it came from), "checked
// 0.8.0" (the newest release already looked at). The app's own folder has no such file: there the
// version comes from its SOURCES.txt ("FFmpeg 9.0.2 (...)").
struct FfmpegRecord {
  std::string version;  // ffmpeg's own ("9.0.2"); "" = not known
  std::string release;  // the Gridline release it came with ("0.7.9"); "" = not known
  std::string checked;  // the newest Gridline release whose archive was looked at ("" = none)
};
FfmpegRecord readFfmpegRecord(const std::string& dir);
void writeFfmpegRecord(const std::string& dir, const FfmpegRecord& r);
// The version in ffmpeg's -version line ("ffmpeg version n9.0.2-static ..." -> "9.0.2"); "" when
// it names no release version (a git build: "N-12345-g...").
std::string ffmpegVersionOf(const std::string& versionLine);
// The ffmpeg in use, for the update check: an installed copy's record; the app's own copy's
// SOURCES.txt version with `appVersion` (the release it came with). `checked` from `installDir`.
FfmpegRecord currentFfmpeg(const Tool& ff, const std::string& installDir, const std::string& appVersion);
// Asks for Gridline's releases. When the newest one with a media-tools archive for `target` is
// newer than the release the current ffmpeg came with (and than the last one checked), downloads
// that archive, checks it, runs the new ffmpeg, and puts it into `dir` when it is newer than
// `current.version` (or no version is known). Otherwise that release is noted as checked and
// nothing changes. The old copy is kept as ffmpeg.previous.
UpdateResult updateFfmpeg(const Net& net, const std::string& dir, const FfmpegRecord& current, const std::atomic<bool>* cancel,
                          const update::Target& target, const Progress& progress = nullptr);

// ---- both at once (the start-up check, Settings > Update now) ----
// Gridline keeps only its own copies current (installed in the data folder, or inside the app);
// never one an environment variable names, never the system's, never a missing one (that one is
// set up on first use).
struct ToolsPlan {
  bool ytdlp = false, ffmpeg = false;
  std::string dir;           // where the updated copies go (installDir())
  std::string ytdlpVersion;  // the version of the yt-dlp in use ("" = unknown)
  FfmpegRecord ffmpegNow;    // the ffmpeg in use
  update::Target target;
  std::string ytdlpAsset;  // "" = ytdlpAsset(target)
  // K-498: the tool is not there yet and is set up (with `ytdlp` / `ffmpeg` on).
  bool setupYtdlp = false, setupFfmpeg = false;
  bool setsUp() const { return setupYtdlp || setupFfmpeg; }
};
// `setupMissing` (K-498, the start-up check): a tool that is found nowhere is set up too, on the
// systems Gridline has downloads for (macOS, Windows, Linux with glibc); off, a missing tool waits
// for Import from URL.
ToolsPlan planToolsUpdate(const Tool& yt, const Tool& ff, const std::string& installDir, const std::string& appVersion,
                          const update::Target& target, bool setupMissing = false);
// The start-up check with tools to set up (K-498): due whenever both switches are on and the run
// may use the network, whatever the day's check did (a set-up that failed is tried at the next start).
bool startupDue(bool updateAuto, bool toolsAuto, int64_t lastCheck, int64_t now, bool disabled, bool setsUp);
struct ToolsResult {
  bool ranYtdlp = false, ranFfmpeg = false;
  bool setupYtdlp = false, setupFfmpeg = false;  // K-498: these were set up (not there before)
  UpdateResult ytdlp, ffmpeg;
  bool cancelled = false, timedOut = false;
  // Every check that ran finished without an error: the day's check is done (else the next
  // start tries again).
  bool complete() const;
  std::string summary() const;  // one plain line: "yt-dlp updated to 2026.11.20. FFmpeg is up to date."
};
using ToolsProgress = std::function<void(int step, int64_t got, int64_t total)>;  // step 0 yt-dlp, 1 ffmpeg
ToolsResult updateTools(const Net& net, const ToolsPlan& plan, const std::atomic<bool>* cancel, const ToolsProgress& progress = nullptr);

// updateTools on a thread of its own. start() returns at once and nobody waits for the job (the
// splash screen goes on). `timeoutSeconds` (> 0) ends a job that runs longer: a download in
// progress is cancelled and nothing is replaced. The destructor cancels and waits up to two
// seconds, then leaves the thread to end by itself (the state it uses is shared, not owned).
class ToolsUpdater {
 public:
  ToolsUpdater() = default;
  ~ToolsUpdater();
  ToolsUpdater(const ToolsUpdater&) = delete;
  ToolsUpdater& operator=(const ToolsUpdater&) = delete;
  void start(const Net& net, const ToolsPlan& plan, double timeoutSeconds);
  bool started() const { return s_ != nullptr; }
  bool finished() const;
  bool waitFor(double seconds) const;  // true when it finished within `seconds`
  void cancel();
  int step() const;  // 0 yt-dlp, 1 ffmpeg
  int64_t got() const;
  int64_t total() const;
  ToolsResult result() const;  // once finished
 private:
  struct Shared;
  std::shared_ptr<Shared> s_;
};

// Tests and screenshots (no network): answers as GitHub does for yt-dlp's newest release and
// Gridline's release list (one release, 9.9.9); every download is `toolPath` (a program that acts as yt-dlp and as
// ffmpeg; the media-tools archive holds it as ffmpeg), written in 10 steps of `stepMs`.
Net fakeNet(const std::string& toolPath, int stepMs = 0);

// One line for systems Gridline cannot install the programs on ("pkg install yt-dlp ffmpeg").
std::string systemPackagesHint();

// What to try after a failed set-up or update (`error`: an InstallResult / UpdateResult error):
// check the connection, wait for GitHub's limit, or install the programs yourself. English.
std::string setupLead(const std::string& error);

// ---- macOS: the download quarantine ----
// Gridline.app dragged out of the downloaded disk image carries the system's quarantine flag on
// every file, and macOS stops a flagged program that is not notarized the moment Gridline starts
// it (the tools are signed ad hoc). Opening the app once clears the flag of the app only, not of
// the tools inside it. Elsewhere these do nothing.
bool quarantined(const std::string& path);
// Removes the flag (true when the file has none afterwards).
bool clearQuarantine(const std::string& path);
// The tool ready to start: a flagged copy inside the app (or a flagged installed copy) gets the
// flag removed, with ffprobe beside ffmpeg; where the app's folder cannot be changed (a read-only
// disk image, another user's app) the program is copied into `installDir` without the flag and
// that copy is used. Other tools come back as they are. `err`: why it could not be done.
Tool unblock(const Tool& t, const std::string& installDir, std::string* err = nullptr);

// ---- JavaScript runtime (YouTube) ----
// yt-dlp needs a JavaScript runtime for YouTube's full format list. Apps started from the Finder
// or a desktop menu do not see the shell's PATH, so the runtime is searched for here (deno, then
// node, then bun, in the usual places) and handed over as "--js-runtimes <name>:<path>"; empty
// when there is none.
std::vector<std::string> jsRuntimeArgs();

}  // namespace gl::mediatools
