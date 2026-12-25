// Gridline: operating-system services used across the code base (folders, process id,
// environment, executable path, locale-independent numbers, child processes).
//
// Folders per system (the Gridline folder is created below these):
//   config  $GRIDLINE_CONFIG_HOME, else $XDG_CONFIG_HOME, else
//           Windows %APPDATA%, macOS and Linux / BSD ~/.config
//           (macOS has always used ~/.config/gridline; it stays there so existing settings,
//           presets and the plugin cache keep working)
//   cache   $XDG_CACHE_HOME, else Windows %LOCALAPPDATA%, else ~/.cache
//   data    $XDG_DATA_HOME, else Windows %APPDATA%, else ~/.local/share
#pragma once
// printf-style format checking where the compiler has it.
#if defined(__GNUC__) || defined(__clang__)
#define GL_PRINTF_FORMAT(fmtIndex, firstArg) __attribute__((format(printf, fmtIndex, firstArg)))
#else
#define GL_PRINTF_FORMAT(fmtIndex, firstArg)
#endif
// Exported from a shared library / plugin binary.
#if defined(_WIN32)
#define GL_EXPORT __declspec(dllexport)
#else
#define GL_EXPORT __attribute__((visibility("default")))
#endif
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include "DataFolder.h"

namespace gl::platform {

// The user's home folder ($HOME; Windows: %USERPROFILE%), nullptr when unknown. The pointer stays
// valid for the life of the process (drop-in for std::getenv("HOME")).
const char* homeEnv();
std::string homeDir();  // homeEnv() or "."
std::string configRoot();
// K-265: the config root without the data folder setting or GRIDLINE_CONFIG_HOME (where the data
// folder pointer lives), and the data folder this run uses (core/DataFolder.h; read once).
std::string defaultConfigRoot();
const datafolder::Info& dataFolder();
// K-327: the config root for an environment, pure (configRoot() is this for the process's own
// environment and data folder): $GRIDLINE_CONFIG_HOME, else $XDG_CONFIG_HOME, else <dataFolder>/config,
// else (Windows) %APPDATA%, else $HOME/.config (Windows: %USERPROFILE% when HOME is unset). HOME is
// taken from the environment, never from the account database, so a run with HOME pointed at a
// scratch folder keeps its settings there. `env` returns "" for an unset variable.
std::string configRootFor(const std::function<std::string(const char*)>& env, bool windows, const std::string& dataFolder = {});
// K-64: the calling background worker runs below normal priority, so it never competes with the
// audio thread or the interface for a core.
void lowerThisThreadPriority();
// 0.7.8: the same for a worker whose short timed waits must wake on time (Seltmann's live renders
// while the tempo moves): on macOS the default class at its lowest relative priority, below every
// normal thread (the utility class would delay its wakeups: timer coalescing); elsewhere as
// lowerThisThreadPriority (Windows below normal, Linux nice 10 for this thread).
void lowerThisThreadPriorityOnTime();
// GitHub #66: the calling thread as a background job (work nobody waits for, such as indexing):
// macOS background QoS (its CPU and disk use throttled), Linux nice 19 for this thread, Windows the
// lowest priority of the normal class (Windows background mode is left out: only the thread itself
// can end it, so a stop could not lift it; see ThreadLift). True when the system took it.
bool backgroundThisThread();
// The calling thread back to normal scheduling after backgroundThisThread (macOS, Windows; Linux /
// BSD: nothing, a nice value is not raised again without a privilege). For a background job that finds
// its stop already asked for: the stop's lift may have come before the job lowered itself.
void normalThisThread();
// A stop that waits for a background job (cancels, then joins it) lifts the job's thread to normal
// scheduling for the wait: on a busy machine a background thread may otherwise not run again for
// seconds (Windows runs a starved low priority thread only after about 4 s), so it could not see the
// cancel. Make one before the join; the lift ends with it (after the join). Linux / BSD: nothing (a
// nice 19 thread still gets its share of a busy core; raising it back needs a privilege).
class ThreadLift {
 public:
  explicit ThreadLift(std::thread& t);
  ~ThreadLift();
  ThreadLift(const ThreadLift&) = delete;
  ThreadLift& operator=(const ThreadLift&) = delete;
  bool lifted() const { return lifted_; }  // the system took it (tests)

 private:
#if defined(__APPLE__)
  void* override_ = nullptr;  // the QoS override (only macOS has one: elsewhere the field would sit unused)
#endif
  bool lifted_ = false;
};
std::string cacheRoot();
std::string dataRoot();

int processId();
// K-154: whether process `pid` is still running. A zombie (ended, not yet reaped: its parent never
// waits, like a container's first process) counts as ended, unlike kill(pid, 0).
bool processRunning(std::int64_t pid);
// Child processes that load plugins (scanner, sandbox, plugin check): a crash ends the process
// at once instead of opening a system error dialog (Windows) that would hang it until its timeout.
void quietCrashDialogs();
// K-267: a thread that hosts plugins (the interface thread, the scanner and sandbox children's main
// thread) on Windows: a single-threaded COM apartment with OLE (OleInitialize), which plugin
// interfaces, drag and drop, licence and shell helpers expect, as in every VST3 host. True when the
// thread has OLE (or nothing is needed). Elsewhere nothing.
bool initPluginThread();
// K-267: Windows: dispatches the messages waiting for this thread's windows (a plugin's hidden
// windows, timers and posted work), for at most `budgetSeconds`. A child process that loads plugins
// has no other message loop. Elsewhere nothing.
void pumpThreadMessages(double budgetSeconds = 0.05);
// K-267: ends this process at once with `code`. Windows: without the DLL unload notifications a
// normal exit sends to every loaded plugin (plugins that hang or crash while unloading, after their
// work is done). Elsewhere std::_Exit.
[[noreturn]] void exitNow(int code);
// Environment (UTF-8). setEnv with overwrite=false keeps an existing value.
bool setEnv(const char* name, const char* value, bool overwrite = true);
// K-267: a variable's value as UTF-8 ("" when not set). Windows: read as UTF-16, so a folder with
// letters outside the system's code page keeps them.
std::string getEnv(const char* name);
// Windows: the system's own programs (C:\\Windows\\System32), from the system, not from PATH. "" elsewhere.
std::string systemFolder();
bool unsetEnv(const char* name);
// Absolute path of the running executable, empty when unknown.
std::string executablePath();

// Writes a file only the user can read (POSIX 0600; Windows: files in the user's profile are
// private to the user). False on failure.
bool writePrivateFile(const std::string& path, const std::string& data);
// The user may write to this existing file or folder (access(W_OK); Windows: not read-only).
// False with errno set (EACCES, EROFS, ...) otherwise.
bool writable(const std::string& path);
// Moves `from` over `to`, replacing it (atomic on POSIX and NTFS). False on failure, `err` set.
bool replaceFile(const std::string& from, const std::string& to, std::string* err = nullptr);
// K-472 V9: durable files, one place per system.
// Opens a file by its UTF-8 path like fopen (Windows: _wfopen, so a path's letters do not depend on
// the system's code page).
std::FILE* openFile(const std::string& path, const char* mode);
// Forces an open file's written bytes to the disk (macOS F_FULLFSYNC: plain fsync leaves them in the
// drive's cache; other POSIX fsync; Windows FlushFileBuffers). False, errno set, only when the system
// says data was lost (EIO, ENOSPC, EDQUOT); a drive that cannot sync (some network or FUSE drives)
// counts as synced.
bool syncOpenFile(std::FILE* f);
// The same for a file by its path (opened, synced, closed). False also when it cannot be opened.
bool syncFile(const std::string& path);
// Makes a folder's entries durable (a new file, a rename, a new subfolder): POSIX fsync of the
// folder. Windows: nothing to do (renames use MOVEFILE_WRITE_THROUGH; NTFS journals folder entries).
void syncFolder(const std::string& dir);
// Tests: called before every syncOpenFile, syncFile and syncFolder with the path ("" for an open
// file) and whether it is a folder; a nonzero return is the errno that sync then reports as lost
// data. Null: none.
void setSyncHookForTests(std::function<int(const std::string& path, bool folder)> hook);
// Windows: paths of 260 characters or more work in this process (the manifest's longPathAware and the
// system's LongPathsEnabled). Other systems: true.
bool longPathsOn();
constexpr size_t kWindowsMaxPath = 259;  // the longest classic Windows path (MAX_PATH less its terminator)
// A file time as seconds since 1970 (std::filesystem's clock has a different epoch per
// standard library: 1970 in libc++, 2174 in libstdc++, 1601 in MSVC's). Exact and the same on
// every call: a stamp is never moved into a neighbouring second (cached plugin times compare equal).
int64_t fileTimeSeconds(std::filesystem::file_time_type t);
// Processor time of this process (user + system, seconds) and its peak resident memory (MB).
double cpuSeconds();
double peakRssMb();
// K-155: this process's memory in use now (MB): macOS its physical footprint (what Activity
// Monitor shows, graphics memory included), Linux the resident set, Windows the
// private bytes; 0 where the system does not say.
double currentMemoryMb();
// K-302: bytes the C allocator has handed out and not had back (MB): glibc mallinfo, macOS all
// malloc zones. Unlike currentMemoryMb() it does not count freed memory the allocator keeps, nor
// pages the graphics driver maps itself. 0 where the system does not say.
double heapInUseMb();
// K-302: of currentMemoryMb(), the shared memory (Linux RssShmem: among others the window's
// buffers a Wayland compositor reads); 0 elsewhere.
double sharedMemoryMb();
// K-302: hands memory the C allocator keeps free back to the system (glibc malloc_trim, macOS
// zone pressure relief), so currentMemoryMb() after it counts what is in use. Slow: for
// measurements, not for every frame.
void releaseFreeMemory();
// K-154: the computer's physical memory, and how much of it is free for new use now (Linux
// MemAvailable, macOS free + inactive + purgeable, FreeBSD free + inactive, Windows available);
// 0 where the system does not say.
std::uint64_t physicalMemoryBytes();
std::uint64_t availableMemoryBytes();

// An advisory lock on a small file (created when missing), shared or exclusive, between processes
// and between holders in one process. It lives in an open file: the system drops it when the process
// ends, however it ends, so a crash cannot leave it stuck. Never waits.
class FileLock {
 public:
  enum class Mode { Shared, Exclusive };
  FileLock() = default;
  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;
  FileLock(FileLock&& o) noexcept : handle_(o.handle_) { o.handle_ = kNone; }
  FileLock& operator=(FileLock&& o) noexcept;
  ~FileLock() { unlock(); }
  // False when someone holds it in a way that excludes `mode`, or when the file cannot be made.
  bool tryLock(const std::string& path, Mode mode);
  void unlock();
  bool held() const { return handle_ != kNone; }

 private:
  static constexpr std::intptr_t kNone = -1;
  std::intptr_t handle_ = kNone;
};

// Zeroed memory straight from the system: untouched pages take no physical memory (nullptr on
// failure). For big buffers that are mostly never reached. Release with the same size.
void* zeroedPages(std::size_t bytes);
void releasePages(void* p, std::size_t bytes);

// Locale-independent numbers ('.' as the decimal separator whatever LC_NUMERIC says; hosted
// plugins may change the process locale). parseDouble behaves like strtod.
double parseDouble(const char* s, char** end = nullptr);
// printf-style formatting of one double ("%.17g", "%.3f", ...) with '.' as the separator.
std::string formatDouble(const char* fmt, double v);

// Shell commands (tests, tools): a word quoted for the system's shell (sh: '...';
// Windows cmd: "..."), and std::system that copes with cmd's quote stripping.
std::string shellQuote(const std::string& word);
int runShell(const std::string& command);
// The null device for shell redirections ("/dev/null", "NUL").
const char* nullDevice();

// ---- child processes ----
struct ExitStatus {
  bool exited = false;   // false: still running / unknown
  bool crashed = false;  // ended by a signal (POSIX) or an exception code (Windows)
  int code = 0;          // exit code, or the signal / exception code when crashed
  std::string describe() const;
};

class Process {
 public:
  enum Flags : unsigned {
    kQuiet = 0,            // stdin / stdout / stderr go to the null device
    kInheritStderr = 1,    // stderr shared with the parent
    kInheritStdout = 2,
    kInheritStdin = 4,
    // J-192: the child and everything it starts form one group (POSIX: its own process group;
    // Windows: a job object); kill() ends the whole tree (a downloader and the converter it runs).
    kTree = 8,
  };
  Process() = default;
  Process(const Process&) = delete;
  Process& operator=(const Process&) = delete;
  Process(Process&& o) noexcept;
  Process& operator=(Process&& o) noexcept;
  ~Process();  // does not kill the child; call kill() / wait() first

  // args[0] is the program name passed to the child. `inherit` lists extra descriptors /
  // handles the child receives (POSIX: duplicated to 3, 4, ...; Windows: inheritable handles).
  bool start(const std::string& exe, const std::vector<std::string>& args, unsigned flags = kQuiet,
             const std::vector<std::intptr_t>& inherit = {});
  // J-192: the next start() sends the child's stdout / stderr to these files (created or
  // truncated; "" = as the flags say), which the parent may read while the child writes them.
  void redirectOutput(const std::string& outFile, const std::string& errFile) {
    outFile_ = outFile;
    errFile_ = errFile;
  }
  // K-154: (kTree only) the next start() limits the memory the whole tree may commit (Windows: the
  // job's memory limit, allocations past it fail). POSIX systems have no such limit for a tree that
  // keeps working with Wine and other bridges: the caller watches treeMemoryBytes() instead.
  void setTreeMemoryLimit(std::uint64_t bytes) { memoryLimit_ = bytes; }
  bool running() const { return started_ && !status_.exited; }
  // Waits up to `seconds` (< 0: forever); true when the child has exited.
  bool wait(double seconds = -1);
  void kill();
  // K-154: (kTree) ends what is left of the tree after the child itself has ended: helpers it
  // started (a bridge's host process) that would otherwise run on. Nothing without kTree.
  void killTree();
  // K-154: the memory the child uses now, with everything it started when kTree (its process group:
  // Linux, macOS, FreeBSD, NetBSD, OpenBSD; its job: Windows): resident memory (macOS: the
  // physical footprint, which counts compressed memory too). 0 when unknown or not running.
  std::uint64_t treeMemoryBytes() const;
  // K-154: Windows: the job's memory limit stopped an allocation of the tree (the child then
  // usually crashes); always false elsewhere.
  bool treeMemoryLimitHit() const;
  const ExitStatus& status() const { return status_; }
  int pid() const { return pid_; }

 private:
  bool started_ = false;
  int pid_ = -1;
  std::intptr_t handle_ = 0;  // Windows process handle
  std::intptr_t job_ = 0;     // Windows job object (kTree)
  bool group_ = false;        // POSIX: the child leads its own process group (kTree)
  std::uint64_t memoryLimit_ = 0;  // K-154: Windows job memory limit (0: none)
  std::string outFile_, errFile_;
  ExitStatus status_;
};

}  // namespace gl::platform
