// Gridline: crash reports (handler, watchdog, recoverable failures, the copyable code).
//
// What happens when something goes wrong:
//  - A fatal signal or unhandled exception: a report is written with signal-safe code only, a
//    forked child tries to save a fresh recovery copy (POSIX), and the process ends. A small
//    separate process (the sentinel) then shows the pop-up; if it could not run, the next start does.
//  - A frozen interface: the watchdog thread writes the same report and the sentinel shows a
//    pop-up beside the frozen window. Nothing is killed unless the user asks; the report is
//    dropped when the interface comes back.
//  - A caught exception: reportRecoverable writes a report and the app shows the pop-up and goes on.
//
// Nothing is ever uploaded. Reports hold file names of modules only, never folders; text from
// exceptions is scrubbed of paths and the user name.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gl::crash {

// ---- breadcrumbs: any thread, the audio thread too (no allocation, no lock, no I/O) ----
void crumb(const char* what) noexcept;
void crumb(const char* what, const char* detail) noexcept;
// A plugin library was just loaded: the crash path learns its name at once (no-op until installed).
void modulesChanged() noexcept;
// Inside a catch block of code linked into everything, plugin bundles too (no-op until installed):
// the same as reportCurrentException.
void caught(const char* where) noexcept;

// ---- installing ----
struct Config {
  std::string configDir;      // reports go in <configDir>/crash-reports, copies in <configDir>/recovery
  std::string selfPath;       // this program; "" asks the system
  bool sentinel = true;       // start the separate process that shows the pop-up
  bool watchdog = true;
  bool devBacktrace = false;  // GRIDLINE_DEV_BACKTRACE owns SIGUSR2 and std::terminate
  int frozenAfterSeconds = 30;
};
void install(const Config& c);
bool installed();
// The run ended as it should: the sentinel shows nothing. Call when the main loop has ended.
void markCleanExit();
// Text of OpenGL's vendor, renderer and version, once a context exists.
void setGpu(const char* vendor, const char* renderer, const char* version);

// ---- watchdog ----
// UI thread, once per frame. Also fine from a worker doing the UI thread's work while it waits.
void uiHeartbeat() noexcept;
// How long a silent UI thread may stay silent before it counts as frozen (a sleeping one beats sooner).
double frozenAfterSeconds() noexcept;
// From here on a silent UI thread counts as frozen (startup work is not watched).
void armWatchdog() noexcept;
void noteAudioThread() noexcept;  // audio callback: a relaxed store of the thread id
// Long legitimate work on the UI thread: not frozen while one is alive, up to `maxSeconds`.
class BusyScope {
 public:
  explicit BusyScope(const char* what, int maxSeconds = 600) noexcept;
  ~BusyScope();
  BusyScope(const BusyScope&) = delete;
  BusyScope& operator=(const BusyScope&) = delete;

 private:
  int64_t previous_ = 0;
};
// What the UI thread is inside right now: a call into a plugin, a file on a drive, a wait for the
// audio thread. A freeze report names the innermost few, with how long each has lasted, so a hang
// inside a plugin or on a network drive says so even when the stack is not readable. Cheap (two
// fixed copies of short text); only the UI thread records, other threads pass through. `detail`:
// a plugin's or a file's name, never a folder.
class InsideScope {
 public:
  explicit InsideScope(const char* what, const char* detail = nullptr) noexcept;
  InsideScope(const char* what, const std::string& detail) noexcept : InsideScope(what, detail.c_str()) {}
  ~InsideScope();
  InsideScope(const InsideScope&) = delete;
  InsideScope& operator=(const InsideScope&) = delete;

 private:
  int slot_ = -1;
};
// K-473: which installed plugin a thread is calling right now. A crash or freeze report of that
// thread says so in a "plugin: <type> (<name>) during <what>" line, so the next start knows which
// plugin brought Gridline down. Any thread, the audio thread too: no allocation, no lock, a few
// relaxed stores into a fixed table (a thread holds a slot only while it is inside a plugin call).
// `type` nullptr: nothing is recorded (a plugin that runs in its own process cannot crash this one).
enum class PluginCall : uint32_t {
  None = 0,
  Load,        // made: its library loaded, the instance created
  Process,     // processing audio
  SetState,    // taking its saved settings
  GetState,    // giving its settings
  EditorOpen,  // opening its interface
  EditorIdle,  // its interface's idle and size calls
  Frame,       // the interface thread's per-frame calls (edits, values)
  Param,       // a parameter's text
  Program,     // selecting a program
  Preset,      // loading a preset
  Close,       // being closed
};
// The word the report uses ("process", "editor-open", ...); PluginCall::None for an unknown word.
const char* pluginCallWord(PluginCall c) noexcept;
PluginCall pluginCallFromWord(const std::string& word);
class PluginScope {
 public:
  PluginScope(const char* type, const char* name, PluginCall what, bool ara = false) noexcept;
  ~PluginScope();
  PluginScope(const PluginScope&) = delete;
  PluginScope& operator=(const PluginScope&) = delete;

 private:
  int slot_ = -1;
};
// The calling thread's "plugin:" line as a report would write it ("" when it calls no plugin). Tests.
std::string pluginNow();
// A plugin library loaded in this process for `type`: every module inside `bundle` (a folder or the
// file itself) is that plugin's from now on, and a report whose stack starts in one names it
// ("plugin module: <type> (<module>)"). Normal code (UI thread).
void notePluginBundle(const std::string& bundle, const std::string& type);
// What a report says about plugins (normal code).
struct PluginBlame {
  std::string type, name;       // from the "plugin:" line ("" none)
  PluginCall what = PluginCall::None;
  bool ara = false;
  std::vector<std::string> moduleTypes;  // from "plugin module:" lines: the types of the module the stack starts in
  std::string module;                    // that module's file name
};
PluginBlame readPluginBlame(const std::string& reportText);
// K-495: long work the end of a session may be explained by (an export rendering or writing its
// file). Kept in the session's mapped block, so the report written after the process was killed from
// outside or by the system for want of memory still says what Gridline was doing, and with how much
// memory. Any thread but the audio thread: no allocation, no lock (a few stores and one getrusage).
// `file`: a file name, never a folder (only the name part of what is given is kept). `audioSeconds`:
// the length of the audio the work is about (0 unknown).
enum class Stage : uint32_t { None = 0, ExportRender, ExportWrite };
const char* stageWord(Stage s) noexcept;  // "export-render", "export-write", "" for None
Stage stageFromWord(const std::string& word);
void setStage(Stage s, const char* file = nullptr, double audioSeconds = 0) noexcept;
Stage stageNow() noexcept;
// Sets a stage for its lifetime, then puts back the one before.
class StageScope {
 public:
  StageScope(Stage s, const char* file, double audioSeconds) noexcept;
  StageScope(Stage s, const std::string& file, double audioSeconds) noexcept : StageScope(s, file.c_str(), audioSeconds) {}
  ~StageScope();
  StageScope(const StageScope&) = delete;
  StageScope& operator=(const StageScope&) = delete;

 private:
  Stage previous_ = Stage::None;
  char file_[96] = {};
  double seconds_ = 0;
};
// K-495: what a report says about the end of its session ("ended" reports, and the others too).
struct EndContext {
  Stage stage = Stage::None;
  std::string file;            // the stage's file name ("" none)
  double audioSeconds = 0;     // its audio's length (0 unknown)
  double stageForSeconds = 0;  // how long the stage had run when the session ended (0 unknown)
  double peakMb = 0;           // the most memory the session had (resident), 0 unknown
  double totalMb = 0;          // the computer's physical memory, 0 unknown
  double availableMb = -1;     // memory still free for new use at the last look before the end, -1 unknown
  std::string kernel;          // what the kernel log said: "out of memory", "nothing", "not readable", "" not checked
  // The computer had little memory left, the session took most of it, or the kernel says so.
  bool likelyOutOfMemory() const;
};
EndContext readEndContext(const std::string& reportText);
// Tests: the file the kernel log is read from in place of /dev/kmsg ("" the real one).
void setKernelLogForTest(const std::string& path);
// The caller is the thread that runs the interface (the one that installed the crash handlers);
// false before install. Cheap.
bool onUiThread() noexcept;
// The text a freeze report gives for the scopes alive now ("" when none). Tests.
std::string insideNow();
// #37 (K-482): the interface element in play, by its GSF path (mixer/strips/strip[#mixer:4]/pan), for every report
// (crash, freeze, recoverable failure): "ui window:", "ui held:", "ui last pressed: … (N s ago)" and "ui drawing:"
// lines. The UI thread records (other threads pass through); a path equal to the one kept is a compare, a new one a
// short copy into fixed memory the crash handler can read. nullptr or "" clears the role. Paths name elements by
// their keys (track ids, slots), never a folder.
enum class UiRole { Window, Held, LastPressed, Drawing };
void setUiPath(UiRole role, const char* path) noexcept;
// The "ui …:" lines a report gives now ("" when no role is set). Tests.
std::string uiNow();
// The path a role holds now ("" when none): the error log names the element (App::notify).
std::string uiPath(UiRole role);
// K-132: how many BusyScopes have started in this process, and whether one is alive now (tests).
uint64_t busyScopesStarted() noexcept;
bool busyNow() noexcept;

// ---- recoverable failures (never the audio thread) ----
struct Recoverable {
  std::string where;       // what Gridline was doing, plain words ("Opening a project")
  std::string reportPath;
  std::string code;
  std::string id;
};
// Writes a report for a caught exception and queues it for the pop-up, unless the same failure
// was reported within the last minute. Returns the report's id.
std::string reportRecoverable(const char* where, const char* typeName, const std::string& what);
// Inside a catch block: the current exception's type and text.
std::string reportCurrentException(const char* where);
// The queue the pop-up drains (UI thread).
bool takeRecoverable(Recoverable& out);

// K-47: the graphics driver went and Gridline could not get it back. Nothing is wrong with the memory,
// so a report and a fresh recovery copy are written here and now, and the app ends: the pop-up process
// shows the report with the copy, in a process of its own. UI thread. (Not installed: it just ends.)
// `note`: what failed (default: no new context could be made; K-511: or the display kept being lost).
[[noreturn]] void endAfterGraphicsLoss(const char* why, const char* note = nullptr);

// ---- recovery copies ----
// A fresher copy saved from the crash path, in a forked child: `save(path)` runs on a copy of the
// process's memory. Its failure costs nothing; the last periodic copy stays.
using RescueFn = bool (*)(const char* path);
void setRescue(RescueFn fn) noexcept;
void setUnsavedWork(bool unsaved) noexcept;
std::string recoveryDir(const std::string& configDir);
std::string sessionId();  // this run's name: <unix time>-<pid>

// ---- reports on disk (normal code: UI thread, sentinel, dialog) ----
struct PendingReport {
  std::string path;
  std::string kind;        // crash, freeze, exception, ended, graphics
  std::string id;
  std::string text;        // the whole code
  std::string sessionId;   // whose recovery copy belongs to it ("" none)
  std::string recoveryFile;
  std::string originalProject;   // where that project lived ("" never saved)
  int64_t recoverySaved = 0;     // unix time of that copy (0 none)
  bool recoveryRescued = false;  // saved at the moment of the crash
  // K-472 V3 (plan issue 3): the session had a shared project open (meta "collab=1"): its op log keeps every
  // flushed edit, so reopening it is the recovery; the copy (if any) is only a local fallback.
  bool collab = false;
  int64_t crashTime = 0;
  int64_t incidentTime = 0;  // when it happened: the report's own time line, else crashTime (unix time)
  // K-472 V7: a recording in progress spilled its takes here (core/RecordSpill.h); "" none.
  std::string recordingDir;
  int recordingTakes = 0;
};
// The id is the crash's signature: the same id is the same bug. Separate incidents of one bug are told
// apart by when they happened, shown with the id: "GL-0FEC20EE · 12-08 07:00" (local time).
// "YYYY-MM-DDTHH:MM:SSZ" (a report's time line) as unix time; 0 when it is not one.
int64_t parseUtc(const std::string& text);
// "MM-DD HH:MM" of a unix time in local time; "" for 0.
std::string incidentLabel(int64_t unixTime);
// The id with its incident's label, or the id alone when the time is unknown.
std::string shownId(const std::string& id, int64_t unixTime);
std::string reportsDir(const std::string& configDir);
// Sessions that died without ending (no process left) get what they lack, a report included.
// Returns the reports not yet seen, oldest first.
std::vector<PendingReport> collectPending(const std::string& configDir);
PendingReport readReport(const std::string& configDir, const std::string& path);
void markSeen(const std::string& path);
// Deletes the copy of a session (it was recovered, or the user does not want it). A recording it spilled stays
// (pendingSpills below).
void discardRecovery(const std::string& configDir, const std::string& sessionId);
// Trims old reports (the newest 30, 30 days) and recovery copies. K-597: a session whose report was not answered (seen)
// keeps its copy, view, live copy, recording and report whatever their age; an answered one's go 30 days after the
// answer; files without any report 30 days after their last write. A running session's are never touched.
void sweep(const std::string& configDir);
// K-472 V7 follow-up: recordings that spilled in a session that did not end them (a crash, a failed commit) and are
// still on the disk, oldest first: offered by Recover recording (Record menu, File > Versions) until recovered and
// saved, discarded, or 30 days old (sweep). Never `ownSession`'s, nor one of another Gridline still running.
struct PendingSpill {
  std::string sessionId;
  std::string pointer;  // <config>/recovery/<session>.recording
  std::string dir;      // the spill folder
  int takes = 0;
  int64_t time = 0;     // when its recording started (unix time, from the session id; 0 unknown)
};
std::vector<PendingSpill> pendingSpills(const std::string& configDir, const std::string& ownSession = sessionId());

// ---- parts with their own tests ----
// Removes folders and the user name from free text. No allocation, always terminates `out`.
void scrubText(const char* in, char* out, size_t cap, const char* homeDir, const char* userName) noexcept;
// The code between its marker lines from pasted text (quote marks and all); "" when none.
std::string extractCode(const std::string& pasted);

// The freeze decision, free of clocks and threads. Update about twice a second.
class FreezeDetector {
 public:
  enum class Action { None, Frozen, Recovered };
  explicit FreezeDetector(int64_t frozenAfterMs, int64_t maxTickGapMs = 5000) : after_(frozenAfterMs), maxGap_(maxTickGapMs) {}
  // busyUntilMs: legitimate work is running until then (0 none). snoozeUntilMs: the user chose to wait.
  Action update(int64_t nowMs, uint64_t heartbeat, bool armed, int64_t busyUntilMs, int64_t snoozeUntilMs) {
    Action out = Action::None;
    // A long gap between two looks: the machine slept, or the process was stopped, or the system
    // is starved. Whatever it was, it says nothing about the UI thread: start counting again.
    const bool gap = hasTick_ && nowMs - lastTick_ > maxGap_;
    const bool beat = hasTick_ && heartbeat != heartbeat_;
    if (!armed || !hasTick_ || gap || beat || nowMs < busyUntilMs || nowMs < snoozeUntilMs) {
      if (frozen_ && beat) {
        frozen_ = false;
        out = Action::Recovered;
      }
      stallStart_ = nowMs;
    }
    heartbeat_ = heartbeat;
    lastTick_ = nowMs;
    hasTick_ = true;
    if (!frozen_ && armed && nowMs - stallStart_ >= after_) {
      frozen_ = true;
      out = Action::Frozen;
    }
    return out;
  }
  bool frozen() const { return frozen_; }
  // "Keep waiting": the pop-up closed; counts from now.
  void rearm(int64_t nowMs) {
    frozen_ = false;
    stallStart_ = nowMs;
  }

 private:
  int64_t after_, maxGap_;
  int64_t lastTick_ = 0, stallStart_ = 0;
  uint64_t heartbeat_ = 0;
  bool hasTick_ = false, frozen_ = false;
};

// ---- the separate process ----
// gridline-app --crash-sentinel <session file> <link>: returns the exit code.
int sentinelMain(int argc, char** argv);

// ---- the session as the pop-up process sees it ----
struct SessionView;
SessionView* openSession(const std::string& sessionFile);
void closeSession(SessionView* s);
std::string sessionFileOf(const std::string& configDir, const std::string& sessionId);
uint64_t sessionHeartbeat(const SessionView* s);
bool sessionFrozen(const SessionView* s);
int64_t sessionPid(const SessionView* s);
void sessionSnooze(SessionView* s);
// Asks the frozen process to save a fresh copy, waits up to `waitMs`, and ends it.
void sessionForceEnd(SessionView* s, int waitMs);
bool processAlive(int64_t pid);
// Starts this program again, on its own, with these arguments. False when it could not.
bool startSelf(const std::vector<std::string>& args);
// The program's path, kept for restarts (the pop-up process asks here too).
std::string selfPath();
int64_t ownPid();

// ---- forced failures for tests ----
// Only with GRIDLINE_CRASH_TEST_FORCE set and a --hidden run (main.cpp decides); never by accident.
// segv, bus, ill, fpe, abort, terminate, overflow, heap, thread, audio, exception, freeze.
void forceForTest(const std::string& kind);
bool audioCrashRequested() noexcept;
[[noreturn]] void crashNowForTest();
// K-495: the process is killed outright (SIGKILL, as the system does for want of memory) the moment
// this stage begins (GRIDLINE_CRASH_TEST_FORCE=kill-at:<stage word>, a --hidden run).
void killAtStageForTest(Stage s) noexcept;
// The calling thread stops answering the signal the watchdog's look at a stack uses (POSIX; a no-op
// on Windows): a thread stuck where signals cannot reach it, for the probe's tests.
void ignoreStackLookForTest();

}  // namespace gl::crash
