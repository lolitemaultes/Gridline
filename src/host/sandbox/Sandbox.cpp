#include "Sandbox.h"
#include "../../core/RealtimeThread.h"
#include "../../core/ThreadJoin.h"
#include "../../core/ThreadName.h"
#include "../../engine/Denormals.h"
#include "../../engine/WaitClock.h"
#include "../EditorSize.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <deque>
#include <functional>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <map>
#include <mutex>
#include <new>
#include <thread>
#include <vector>
#if defined(_WIN32)
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#else
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <sys/event.h>
#endif
#endif
#include "../Dylib.h"
#include "../PluginPrefs.h"
#include "../PluginScan.h"
#include "../ui/NativeView.h"
#include "NetBlock.h"
#if !defined(__APPLE__) && !defined(_WIN32)
#include "../vst3/Vst3Editor.h"
#endif
#include "../../core/Platform.h"

namespace gl::host {

namespace {
// The CPU time the calling thread has had (no allocation, no lock). Windows counts it in clock ticks of about 15 ms,
// too coarse here: 0, so all of a wake-up counts as waiting there.
int64_t threadRanNs() noexcept {
#if defined(_WIN32)
  return 0;
#else
  timespec t{};
  return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) == 0 ? static_cast<int64_t>(t.tv_sec) * 1000000000 + t.tv_nsec : 0;
#endif
}

// ---------------------------------------------------------------- shared memory

using shm::kBlock;
using shm::kMaxEvents;
using shm::kMaxMidiOut;
using shm::kMaxParams;
using shm::kOutBuses;
using shm::kShmMagic;
using shm::kShmVersion;
using ParamChange = shm::ShmParamChange;
using Shm = shm::ShmBlock;
std::atomic<bool> gTestWaitForAnswers{false};  // sandboxTestWaitForAnswers
std::atomic<bool> gTestSpinAlways{false};      // sandboxTestSpinAlways
std::atomic<uint64_t> gLooks{0};               // sandboxTestLooks

// K-830: how late a poll() time-out may end here, in ms; 0 where it ends on time. NetBSD's and OpenBSD's kernels end every
// time-out on a 10 ms tick (their kqueue timers too), so a wait of 4 ms takes up to 21. Measured there only, once, when the
// first plugin process is made (never on the audio thread): the least late of up to five waits decides, so a busy computer
// is not taken for a slow tick. Elsewhere nothing is measured (tests: sandboxTestMeasureWaits).
std::atomic<bool> gTestMeasureWaits{false};
std::atomic<int> gTestProcessors{0};  // sandboxTestProcessors
int coarseWaitMs() {
#if defined(_WIN32)
  return 0;  // (waitDone has a precise timer)
#else
#if !defined(__NetBSD__) && !defined(__OpenBSD__)
  if (!gTestMeasureWaits.load(std::memory_order_relaxed)) return 0;
#endif
  static const int late = [] {
    double most = 0;
    for (int k = 0; k < 5; ++k) {
      const auto t0 = std::chrono::steady_clock::now();
      ::poll(nullptr, 0, 1);
      const double over = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() - 1.0;
      if (over < 3.0) return 0;
      most = std::max(most, over);
    }
    return static_cast<int>(most) + 3;
  }();
  return late;
#endif
}
void relaxCpu() {
#if defined(__x86_64__) || defined(__i386__)
  __builtin_ia32_pause();
#elif defined(__aarch64__)
  __asm__ __volatile__("yield");
#endif
}
int processorCount() {
  const int n = gTestProcessors.load(std::memory_order_relaxed);
  return n > 0 ? n : std::max(1, static_cast<int>(std::thread::hardware_concurrency()));
}
// Threads that look for a late plugin's answer now instead of sleeping (see collect): never one for every processor, the
// plugins' processes need one.
std::atomic<int> gWatching{0};
std::atomic<uint64_t> gWatched{0};  // sandboxTestWatched: blocks watched for
#if !defined(_WIN32)
constexpr int kRpcFd = 3, kWakeFd = 4;  // descriptors in the child
constexpr int kDoneFd = 5;  // K-277: the child's "block done" byte (the parent sleeps on it instead of spinning)
#endif

// ---------------------------------------------------------------- messages

enum Op : uint8_t {
  OpCreate = 1,
  OpPrepare,
  OpRestart,
  OpGetState,
  OpSetState,
  OpGetValues,
  OpSetValue,
  OpParamText,
  OpIdle,         // u8: the typing keyboard is on (K-558)
  OpSelectProgram,
  OpOpenEditor,
  OpCloseEditor,
  OpSetOffline,
  OpSetBypass,
  OpDiscoverPresets,
  OpLoadPreset,
  // The interface inside a window of Gridline's (Linux): see embedsEditors.
  OpEditorCreate,
  OpEditorAttach,
  OpEditorSize,
  OpEditorConstrain,
  OpEditorSetSize,
  OpEditorHostKey,
  OpSetRealtime,  // K-473 S3: run the audio thread with real-time scheduling (u8 on); appended, so older numbers stay
  OpSetValues,    // K-546 (protocol 5): u32 count, then count x (u32 id, f64 normalized value); one answer (u8 1)
  OpRestTail,     // K-546 (protocol 5): Backend::restTail of the plugin (i32)
};

// K-31: Linux. A window of one process can hold a window of another, so the sandboxed interface attaches
// directly to the container of Gridline's own plugin window, the same window, bar and input handling as an
// interface in Gridline's process. macOS has no such thing: the sandbox opens its own window there
// (SandboxWindow.mm), with Gridline's bar docked under it. The BSDs and Windows show Gridline's
// panel. GRIDLINE_DEV_SANDBOX_EMBED: the message path of this mode on any system, for tests.
bool embedsEditors() {
#if defined(__linux__)
  return true;
#else
  static const bool dev = std::getenv("GRIDLINE_DEV_SANDBOX_EMBED") != nullptr;
  return dev;
#endif
}

struct Wr {
  std::string b;
  void u8(uint8_t v) { b += static_cast<char>(v); }
  void u32(uint32_t v) { b.append(reinterpret_cast<const char*>(&v), 4); }
  void i32(int32_t v) { b.append(reinterpret_cast<const char*>(&v), 4); }
  void f64(double v) { b.append(reinterpret_cast<const char*>(&v), 8); }
  void str(const std::string& s) {
    u32(static_cast<uint32_t>(s.size()));
    b += s;
  }
};

struct Rd {
  const std::string& b;
  size_t p = 0;
  bool ok = true;
  explicit Rd(const std::string& s) : b(s) {}
  bool need(size_t n) {
    if (p + n > b.size()) ok = false;
    return ok;
  }
  uint8_t u8() { return need(1) ? static_cast<uint8_t>(b[p++]) : 0; }
  uint32_t u32() {
    uint32_t v = 0;
    if (need(4)) std::memcpy(&v, b.data() + p, 4), p += 4;
    return v;
  }
  int32_t i32() { return static_cast<int32_t>(u32()); }
  double f64() {
    double v = 0;
    if (need(8)) std::memcpy(&v, b.data() + p, 8), p += 8;
    return v;
  }
  std::string str() {
    uint32_t n = u32();
    if (!need(n)) return {};
    std::string s = b.substr(p, n);
    p += n;
    return s;
  }
};

// A byte stream between the processes. POSIX: one socket (r == w) or a pipe end;
// Windows: anonymous pipe handles (one pipe per direction).
struct Chan {
  std::intptr_t r = -1, w = -1;
  bool valid() const { return r != -1 || w != -1; }
};

#if defined(_WIN32)
HANDLE handleOf(std::intptr_t h) { return reinterpret_cast<HANDLE>(h); }

// K-770 (UI thread): the system's clock steps of 1 ms, asked for and given back in pairs; false when Windows says no.
bool fineClock(bool on) {
  using Fn = UINT(WINAPI*)(UINT);
  static const HMODULE winmm = LoadLibraryExW(L"winmm.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  void* f = winmm ? dl::sym(reinterpret_cast<void*>(winmm), on ? "timeBeginPeriod" : "timeEndPeriod") : nullptr;
  return f && toFunction<Fn>(f)(1) == 0;
}

bool writeAll(const Chan& c, const char* p, size_t n) {
  while (n > 0) {
    DWORD done = 0;
    if (!WriteFile(handleOf(c.w), p, static_cast<DWORD>(std::min<size_t>(n, 1u << 20)), &done, nullptr) || done == 0) return false;
    p += done;
    n -= done;
  }
  return true;
}

// Bytes waiting in the pipe; -1 when the other end is gone.
long pipeAvailable(const Chan& c) {
  DWORD avail = 0;
  if (!PeekNamedPipe(handleOf(c.r), nullptr, 0, nullptr, &avail, nullptr)) return -1;
  return static_cast<long>(avail);
}

bool waitReadable(const Chan& c, int timeoutMs) {
  const auto start = std::chrono::steady_clock::now();
  for (;;) {
    const long a = pipeAvailable(c);
    if (a != 0) return true;  // data, or a closed pipe (the read reports it)
    if (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() >= timeoutMs) return false;
    Sleep(1);
  }
}

// Reads exactly n bytes; timeoutMs < 0 waits forever.
bool readAll(const Chan& c, char* p, size_t n, int timeoutMs) {
  auto start = std::chrono::steady_clock::now();
  while (n > 0) {
    if (timeoutMs >= 0) {
      int left = timeoutMs - static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
      if (left <= 0 || !waitReadable(c, left)) return false;
    }
    DWORD got = 0;
    if (!ReadFile(handleOf(c.r), p, static_cast<DWORD>(std::min<size_t>(n, 1u << 20)), &got, nullptr) || got == 0) return false;
    p += got;
    n -= got;
  }
  return true;
}

void closeChan(Chan& c) {
  if (c.r != -1) CloseHandle(handleOf(c.r));
  if (c.w != -1 && c.w != c.r) CloseHandle(handleOf(c.w));
  c = Chan{};
}
#else
bool writeAll(const Chan& c, const char* p, size_t n) {
  const int fd = static_cast<int>(c.w);
  while (n > 0) {
    auto w = ::write(fd, p, n);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) return false;
    p += w;
    n -= static_cast<size_t>(w);
  }
  return true;
}

bool waitReadable(const Chan& c, int timeoutMs) {
  pollfd pf{static_cast<int>(c.r), POLLIN, 0};
  return ::poll(&pf, 1, timeoutMs) > 0;
}

// Reads exactly n bytes; timeoutMs < 0 waits forever.
bool readAll(const Chan& c, char* p, size_t n, int timeoutMs) {
  const int fd = static_cast<int>(c.r);
  auto start = std::chrono::steady_clock::now();
  while (n > 0) {
    if (timeoutMs >= 0) {
      int left = timeoutMs - static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
      if (left <= 0) return false;
      pollfd pf{fd, POLLIN, 0};
      int r = ::poll(&pf, 1, left);
      if (r < 0 && errno == EINTR) continue;
      if (r <= 0) return false;
    }
    auto got = ::read(fd, p, n);
    if (got < 0 && errno == EINTR) continue;
    if (got <= 0) return false;
    p += got;
    n -= static_cast<size_t>(got);
  }
  return true;
}

void closeChan(Chan& c) {
  if (c.r >= 0) ::close(static_cast<int>(c.r));
  if (c.w >= 0 && c.w != c.r) ::close(static_cast<int>(c.w));
  c = Chan{};
}
#endif

bool sendMsg(const Chan& c, const std::string& payload) {
  uint32_t n = static_cast<uint32_t>(payload.size());
  return writeAll(c, reinterpret_cast<const char*>(&n), 4) && writeAll(c, payload.data(), payload.size());
}

bool recvMsg(const Chan& c, std::string& payload, int timeoutMs) {
  uint32_t n = 0;
  if (!readAll(c, reinterpret_cast<char*>(&n), 4, timeoutMs)) return false;
  if (n > (256u << 20)) return false;
  payload.resize(n);
  return n == 0 || readAll(c, payload.data(), n, timeoutMs < 0 ? -1 : std::max(timeoutMs, 2000));
}

// ---------------------------------------------------------------- shared block

// Creates (parent) or opens (child) the named audio block. POSIX: shm_open; the parent unlinks
// the name once the child has it. Windows: a named file mapping in the session namespace,
// gone when both processes closed it.
struct ShmMap {
  void* mem = nullptr;
#if defined(_WIN32)
  HANDLE mapping = nullptr;
#endif
  // `taken`: there is a block of this name already.
  bool create(const std::string& name, size_t size, bool& taken, std::string* err) {
    taken = false;
#if defined(_WIN32)
    std::wstring w(name.begin(), name.end());  // ASCII
    mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, static_cast<DWORD>(size), w.c_str());
    if (!mapping || GetLastError() == ERROR_ALREADY_EXISTS) {
      taken = mapping != nullptr;
      if (mapping) CloseHandle(mapping);
      mapping = nullptr;
      if (err) *err = "cannot create shared memory";
      return false;
    }
    mem = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, size);
    if (!mem) {
      if (err) *err = "cannot map shared memory";
      return false;
    }
    return true;
#else
    int fd = ::shm_open(name.c_str(), O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd < 0) {
      taken = errno == EEXIST;
      if (err) *err = "cannot create shared memory";
      return false;
    }
    if (::ftruncate(fd, static_cast<off_t>(size)) != 0) {
      ::close(fd);
      ::shm_unlink(name.c_str());
      if (err) *err = "cannot size shared memory";
      return false;
    }
    void* m = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    if (m == MAP_FAILED) {
      ::shm_unlink(name.c_str());
      if (err) *err = "cannot map shared memory";
      return false;
    }
    mem = m;
    return true;
#endif
  }
  bool open(const std::string& name, size_t size) {
#if defined(_WIN32)
    std::wstring w(name.begin(), name.end());
    mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, w.c_str());
    if (!mapping) return false;
    mem = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, size);
    return mem != nullptr;
#else
    int fd = ::shm_open(name.c_str(), O_RDWR, 0600);
    if (fd < 0) return false;
    void* m = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    if (m == MAP_FAILED) return false;
    mem = m;
    return true;
#endif
  }
  static void unlinkName(const std::string& name) {
#if defined(_WIN32)
    (void)name;
#else
    ::shm_unlink(name.c_str());
#endif
  }
  void close(size_t size) {
#if defined(_WIN32)
    (void)size;
    if (mem) UnmapViewOfFile(mem);
    if (mapping) CloseHandle(mapping);
    mapping = nullptr;
#else
    if (mem) ::munmap(mem, size);
#endif
    mem = nullptr;
  }
};

// Description of the child's instance (create / prepare / restart replies).
struct Desc {
  std::string format;
  std::vector<ParamInfo> params;
  bool eventInput = false, tuning = false, choke = false, tuningFromKey = false, pitchBend = true, editor = false, eventOutput = false, bypass = false,
       notePan = false, noteVolume = false;
  int mainIn = 0, mainOut = 0, sc = 0;
  std::vector<std::string> auxNames;
  std::vector<int> outCh;
  std::vector<std::string> programs;
  int latency = 0, tail = 0;
  double sampleRate = 0;
  int maxBlock = 0;
  bool active = false;
  int netGuard = 0;  // K-437: how the child is kept off the internet (NetBlock.h)
};

void putDesc(Wr& w, Backend& b) {
  w.str(b.format());
  w.u32(static_cast<uint32_t>(b.params().size()));
  for (const auto& p : b.params()) {
    w.u32(p.id);
    w.str(p.title);
    w.str(p.units);
    w.i32(p.stepCount);
    w.f64(p.def);
    w.i32(p.flags);
  }
  w.u8(b.hasEventInput());
  w.u8(b.supportsTuning());
  w.u8(b.takesChoke());  // K-567
  w.u8(b.tuningRelativeToKey());
  w.u8(b.supportsPitchBend());
  w.u8(b.hasEditor());
  w.u8(b.hasEventOutput());
  w.u8(b.hasBypass());
  w.u8(b.handlesNotePan());
  w.u8(b.supportsNoteVolume());  // GitHub #87
  w.i32(b.mainInputChannels());
  w.i32(b.mainOutputChannels());
  w.i32(b.sidechainChannels());
  const int aux = std::min(b.auxOutputCount(), kOutBuses - 1);
  w.i32(aux);
  for (int k = 0; k < aux; ++k) w.str(b.auxOutputName(k));
  for (int k = 0; k <= aux; ++k) w.i32(std::min(2, b.outputChannels(k)));
  w.i32(b.programCount());
  for (int k = 0; k < b.programCount(); ++k) w.str(b.programName(k));
  w.i32(b.latency());
  w.i32(b.tailSamples());
  w.f64(b.sampleRate());
  w.i32(b.maxBlock());
  w.u8(b.active());
  w.i32(networkGuard());  // K-437 (this child process's)
}

bool getDesc(Rd& r, Desc& d) {
  d = Desc{};
  d.format = r.str();
  uint32_t n = r.u32();
  for (uint32_t i = 0; i < n && r.ok; ++i) {
    ParamInfo p;
    p.id = r.u32();
    p.title = r.str();
    p.units = r.str();
    p.stepCount = r.i32();
    p.def = r.f64();
    p.flags = r.i32();
    d.params.push_back(std::move(p));
  }
  d.eventInput = r.u8();
  d.tuning = r.u8();
  d.choke = r.u8();
  d.tuningFromKey = r.u8();
  d.pitchBend = r.u8();
  d.editor = r.u8();
  d.eventOutput = r.u8();
  d.bypass = r.u8();
  d.notePan = r.u8();
  d.noteVolume = r.u8();
  d.mainIn = std::min(2, r.i32());
  d.mainOut = std::min(2, r.i32());
  d.sc = std::min(2, r.i32());
  int aux = r.i32();
  for (int k = 0; k < aux && r.ok; ++k) d.auxNames.push_back(r.str());
  for (int k = 0; k <= aux && r.ok; ++k) d.outCh.push_back(r.i32());
  int np = r.i32();
  for (int k = 0; k < np && r.ok; ++k) d.programs.push_back(r.str());
  d.latency = r.i32();
  d.tail = r.i32();
  d.sampleRate = r.f64();
  d.maxBlock = r.i32();
  d.active = r.u8();
  d.netGuard = r.i32();
  return r.ok;
}

// ---------------------------------------------------------------- parent side

class SandboxBackend;

class RemoteEditor final : public Editor {
 public:
  explicit RemoteEditor(SandboxBackend* b) : b_(b) {}
  ~RemoteEditor() override;
  bool size(int& w, int& h) override;
  bool canResize() const override { return resizable; }
  void constrain(int& w, int& h) override;
  bool attach(void* parent) override;
  void setSize(int w, int h) override;
  void idle() override;
  void setContentScale(double s) override { scale = s; }
  bool hostKey(bool down, int usage, uint32_t ch, uint32_t mods) override;
  bool external() const override { return !embedsEditors(); }
  bool isOpen() const override;
  bool opening() const override;
  bool windowFrame(int& x, int& y, int& w, int& h) const override;
  int externalInUse() const override;
  bool popKey(KeyEvent& e) override;
  SandboxBackend* b_;
  bool resizable = false;
  double scale = 0;
};

class SandboxBackend final : public Backend {
 public:
  static std::unique_ptr<SandboxBackend> create(const std::string& exe, const std::string& format, const std::string& entry,
                                                const std::string& uid, std::string* err, const std::string& name, bool blockNetwork) {
    std::unique_ptr<SandboxBackend> s(new SandboxBackend);
    if (!s->spawn(exe, err, blockNetwork)) return nullptr;
    Wr w;
    w.u8(OpCreate);
    w.str(format);
    w.str(entry);
    w.str(uid);
    w.str(name);
    std::string reply;
    if (!s->call(w.b, reply, 60000)) {
      // K-546: the process may be on its way out with its reason (a helper of another protocol version
      // exits at once): wait a moment for it, so that reason is the one given, not "stopped responding".
      for (int k = 0; k < 100 && !s->exited_.load(); ++k) std::this_thread::sleep_for(std::chrono::milliseconds(10));
      if (err) *err = "the sandbox process did not start the plugin (" + s->crashReason() + ")";
      return nullptr;
    }
    Rd r(reply);
    if (!r.u8()) {
      if (err) *err = r.str();
      return nullptr;
    }
    if (!getDesc(r, s->desc_)) {
      if (err) *err = "bad reply from the sandbox process";
      return nullptr;
    }
    s->indexParams();
    s->label_ = s->desc_.format + " (sandbox)";
    return s;
  }

  ~SandboxBackend() override {
    if (editor_) editor_->b_ = nullptr;
    dropPendingValues();  // K-546: on purpose (see dropPendingValues): the process goes with this instance
    closeChan(rpc_);
    closeChan(wake_);
    closeChan(done_);
#if defined(_WIN32)
    if (waitTimer_ != -1) CloseHandle(handleOf(waitTimer_));
    if (fineClock_) fineClock(false);
#elif defined(__APPLE__)
    if (waitQueue_ != -1) ::close(waitQueue_);
#endif
    // The child exits on EOF; give it a moment, then make sure.
    for (int i = 0; i < 100 && !exited_.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (!exited_.load()) proc_.kill();
    gl::threads::safeJoin(watcher_);
    runAnswered();
    if (!unlinked_ && !shmName_.empty()) ShmMap::unlinkName(shmName_);  // K-703: its process never answered
    if (shm_) {
      shm_->~Shm();
      map_.close(sizeof(Shm));
    }
  }

  // ---- description ----
  const char* format() const override { return label_.c_str(); }
  int networkGuard() const override { return desc_.netGuard; }
  const std::vector<ParamInfo>& params() const override { return desc_.params; }
  bool hasEventInput() const override { return desc_.eventInput; }
  int mainInputChannels() const override { return desc_.mainIn; }
  int mainOutputChannels() const override { return desc_.mainOut; }
  int sidechainChannels() const override { return desc_.sc; }
  int auxOutputCount() const override { return static_cast<int>(desc_.auxNames.size()); }
  std::string auxOutputName(int k) const override {
    return k >= 0 && static_cast<size_t>(k) < desc_.auxNames.size() ? desc_.auxNames[static_cast<size_t>(k)] : Backend::auxOutputName(k);
  }
  bool supportsTuning() const override { return desc_.tuning; }
  bool takesChoke() const override { return desc_.choke; }
  bool tuningRelativeToKey() const override { return desc_.tuningFromKey; }
  bool supportsPitchBend() const override { return desc_.pitchBend; }
  bool hasEventOutput() const override { return desc_.eventOutput; }
  bool supportsParamMod(uint32_t id) const override {
    const int i = paramIndex(id);
    return i >= 0 && (desc_.params[static_cast<size_t>(i)].flags & kParamModulatable) != 0;
  }
  bool hasBypass() const override { return desc_.bypass; }
  bool handlesNotePan() const override { return desc_.notePan; }
  bool supportsNoteVolume() const override { return desc_.noteVolume; }
  void setRenderingOffline(bool offline) override { offline_.store(offline, std::memory_order_relaxed); }
  bool setOffline(bool offline) override {
    Wr w;
    w.u8(OpSetOffline);
    w.u8(offline);
    std::string reply;
    return call(w.b, reply, 10000) && !reply.empty() && reply[0];
  }
  bool setBypass(bool on) override {
    Wr w;
    w.u8(OpSetBypass);
    w.u8(on);
    std::string reply;
    return call(w.b, reply, 10000) && !reply.empty() && reply[0];
  }
  std::vector<PresetRef> discoverPresets() override {
    std::vector<PresetRef> out;
    Wr w;
    w.u8(OpDiscoverPresets);
    std::string reply;
    if (!call(w.b, reply, 60000)) return out;
    Rd r(reply);
    const uint32_t n = r.u32();
    for (uint32_t i = 0; i < n && r.ok; ++i) {
      PresetRef p;
      p.name = r.str();
      p.category = r.str();
      p.creator = r.str();
      p.location = r.str();
      p.key = r.str();
      p.locationKind = r.u32();
      out.push_back(std::move(p));
    }
    return out;
  }
  bool loadPreset(const PresetRef& p) override {
    Wr w;
    w.u8(OpLoadPreset);
    w.str(p.location);
    w.str(p.key);
    w.u32(p.locationKind);
    std::string reply;
    values_.clear();
    texts_.clear();
    return call(w.b, reply, 20000) && !reply.empty() && reply[0];
  }

  // ---- UI thread ----
  bool prepare(double sr, int maxBlock) override {
    tailAsked_ = false;  // K-546 (restTail: asked again once after this)
    Wr w;
    w.u8(OpPrepare);
    w.f64(sr);
    w.i32(std::min(maxBlock, kBlock));
    if (!descCall(w, 30000)) return false;
    // K-546: room for a frame in which every parameter changes, so the queue does not grow while it plays.
    pendingValues_.reserve(desc_.params.size());
    if (pendingValues_.empty()) pendingSlot_.assign(desc_.params.size(), -1);
    // K-473 S3: the plugin's audio thread gets the same scheduling as Gridline's own audio threads
    // (core/RealtimeThread.h) while it plays in real time. Asked over the pipe, not shared memory, so the
    // block layout (and the 32-bit bridge's ABI) stays as it was.
    Wr rt;
    rt.u8(OpSetRealtime);
    rt.u8(offline_.load(std::memory_order_relaxed) ? 0 : 1);
    std::string reply;
    if (call(rt.b, reply, 10000) && !reply.empty() && reply[0]) stRealtime_.store(!offline_.load(std::memory_order_relaxed), std::memory_order_relaxed);
    return true;
  }
  double sampleRate() const override { return desc_.sampleRate; }
  int maxBlock() const override { return desc_.maxBlock; }
  bool active() const override { return desc_.active && !crashed_.load(); }
  void restart(int32_t flags) override {
    tailAsked_ = false;  // K-546
    Wr w;
    w.u8(OpRestart);
    w.i32(flags);
    descCall(w, 30000);
    values_.clear();
  }
  int latency() const override { return desc_.latency; }
  int tailSamples() const override { return desc_.tail; }
  bool getState(std::string& data) override {
    Wr w;
    w.u8(OpGetState);
    std::string reply;
    if (!call(w.b, reply, 20000)) return false;
    Rd r(reply);
    if (!r.u8()) return false;
    data = r.str();
    return r.ok;
  }
  bool setState(const std::string& data) override {
    Wr w;
    w.u8(OpSetState);
    w.str(data);
    std::string reply;
    values_.clear();
    texts_.clear();
    return call(w.b, reply, 20000) && !reply.empty() && reply[0];
  }
  double paramNormalized(uint32_t id) const override {
    auto* self = const_cast<SandboxBackend*>(this);
    // K-476 report: the values the plugin has. Parameter changes the engine sends with its blocks reach the
    // plugin's process with the audio, not through here, so once a block that carried some has been
    // answered (paramsApplied_), the cached values are fetched again.
    const uint32_t applied = paramsApplied_.load(std::memory_order_acquire);
    if (self->values_.empty() || applied != valuesAt_) {
      self->fetchValues();
      self->valuesAt_ = applied;
    }
    int i = paramIndex(id);
    return i >= 0 && static_cast<size_t>(i) < values_.size() ? values_[static_cast<size_t>(i)] : 0.0;
  }
  // K-546: the values wait for the end of the UI frame (flushParamValues), or for the next call that is not
  // one of them: one message for all of them instead of a waited-for call each (an automated parameter
  // cost a round trip per frame each). A later value for the same id replaces the waiting one.
  void setParamNormalized(uint32_t id, double v) override {
    const int i = paramIndex(id);
    if (i >= 0 && static_cast<size_t>(i) < values_.size()) values_[static_cast<size_t>(i)] = v;
    if (pendingSlot_.size() != desc_.params.size()) {  // (sized in prepare; a changed parameter list: again)
      pendingSlot_.assign(desc_.params.size(), -1);
      for (size_t k = 0; k < pendingValues_.size(); ++k)
        if (const int j = paramIndex(pendingValues_[k].first); j >= 0 && static_cast<size_t>(j) < pendingSlot_.size())
          pendingSlot_[static_cast<size_t>(j)] = static_cast<int32_t>(k);
    }
    if (i >= 0 && static_cast<size_t>(i) < pendingSlot_.size()) {  // a later value for the same id replaces the waiting one
      int32_t& slot = pendingSlot_[static_cast<size_t>(i)];
      if (slot >= 0) {
        pendingValues_[static_cast<size_t>(slot)].second = v;
        return;
      }
      slot = static_cast<int32_t>(pendingValues_.size());
    }
    pendingValues_.emplace_back(id, v);  // (an id the list does not know goes as it is, in its order)
  }
  // Values waiting are dropped, on purpose, when the process is gone or going (crashed, or this instance
  // closes): never written to a dead process. Nothing is lost: Gridline's own state holds them and gives
  // them to the plugin again when it is created again, and whatever reads the plugin's state first (a
  // save, a preset, getState) goes through call(), which sends them first.
  void dropPendingValues() {
    for (const auto& pv : pendingValues_)
      if (const int j = paramIndex(pv.first); j >= 0 && static_cast<size_t>(j) < pendingSlot_.size()) pendingSlot_[static_cast<size_t>(j)] = -1;
    pendingValues_.clear();
  }
  void flushParamValues() override {
    if (pendingValues_.empty() || flushing_) return;
    if (crashed_.load() || !rpc_.valid()) {
      dropPendingValues();
      return;
    }
    flushing_ = true;
    Wr w;
    w.u8(OpSetValues);
    w.u32(static_cast<uint32_t>(pendingValues_.size()));
    for (const auto& [id, v] : pendingValues_) {
      w.u32(id);
      w.f64(v);
    }
    dropPendingValues();  // (sent: the message holds them)
    std::string reply;
    call(w.b, reply, 5000);
    flushing_ = false;
  }
  // K-546: the plugin's tail as its format tells it, asked in its process once after it is prepared or
  // restarted (the UI asks every few frames: an idle plugin must cost no calls).
  int restTail() override {
    if (tailAsked_) return tailCached_;
    Wr w;
    w.u8(OpRestTail);
    std::string reply;
    if (!call(w.b, reply, 2000)) return -1;
    Rd r(reply);
    const int t = r.i32();
    tailCached_ = r.ok ? t : -1;
    tailAsked_ = r.ok;
    return tailCached_;
  }
  std::string paramText(uint32_t id, double n) const override {
    auto* self = const_cast<SandboxBackend*>(this);
    auto key = std::make_pair(id, n);
    if (auto it = texts_.find(key); it != texts_.end()) return it->second;
    if (crashed_.load()) return {};
    Wr w;
    w.u8(OpParamText);
    w.u32(id);
    w.f64(n);
    std::string reply;
    if (!self->call(w.b, reply, 5000)) return {};
    Rd r(reply);
    std::string t = r.str();
    if (self->texts_.size() > 8192) self->texts_.clear();
    self->texts_[key] = t;
    return t;
  }
  void drainHostEvents(std::vector<HostEvent>& out) override {
    HostEvent e;
    while (pending_.pop(e)) out.push_back(e);
  }
  bool popOutputValue(OutputValue& v) override {
    if (outVals_.empty()) return false;
    v = outVals_.back();
    outVals_.pop_back();
    return true;
  }
  int programCount() const override { return static_cast<int>(desc_.programs.size()); }
  std::string programName(int i) const override {
    return i >= 0 && static_cast<size_t>(i) < desc_.programs.size() ? desc_.programs[static_cast<size_t>(i)] : std::string();
  }
  bool selectProgram(int i) override {
    Wr w;
    w.u8(OpSelectProgram);
    w.i32(i);
    std::string reply;
    values_.clear();
    texts_.clear();
    return call(w.b, reply, 20000) && !reply.empty() && reply[0];
  }
  bool hasEditor() const override {
#if defined(__APPLE__)
    return desc_.editor;
#else
    return desc_.editor && embedsEditors();  // the BSDs and Windows: Gridline's own panel
#endif
  }
  std::unique_ptr<Editor> createEditor() override {
    if (!hasEditor() || editor_ || crashed_.load()) return nullptr;
    auto e = std::make_unique<RemoteEditor>(this);
    editor_ = e.get();
    if (embedsEditors()) {  // (its answer may come with a later frame: then it counts as opening)
      Wr w;
      w.u8(OpEditorCreate);
      if (!openAsync(w.b, OpEditorCreate)) {
        editor_ = nullptr;
        e->b_ = nullptr;
        return nullptr;
      }
    }
    return e;
  }
  // Polls the child: its host events, processor output values, editor state.
  void idle() override {
    if (crashed_.load()) return;
    // An answer still to come (its interface thread is busy): read it if it is there, never wait.
    if (!awaited_.empty()) {
      takeAnswers(0);
      if (!awaited_.empty()) {
        giveUpWhenLost();
        return;
      }
      sendHeldSize();
      return;  // (the next frame polls again)
    }
    sendHeldSize();
    // K-142: with no interface open, a plugin whose processor ran no block since the last poll
    // (it rests, or nothing plays) and that was asked nothing meanwhile has nothing new for the
    // host but what its own threads did: it is polled once a second instead of every frame, so a
    // resting sandboxed plugin costs no calls. A block, any other call or an open interface makes
    // the next frame poll again.
    const uint32_t sent = stSent_.load(std::memory_order_relaxed);
    const auto now = std::chrono::steady_clock::now();
    if (!editor_ && !editorOpen_ && !idleDue_.load(std::memory_order_relaxed) && sent == idleSeq_ && now - idleAt_ < kIdleQuiet) return;
    // K-546: with no interface open, a plugin that keeps playing (blocks run) is polled at most 10 times a
    // second, not every frame: what it reports by itself (values its processor changed, a restart, a
    // latency) waits at most that long. The first block after a pause is still polled at once, and a call
    // made meanwhile still makes the next frame poll (idleDue_).
    if (!editor_ && !editorOpen_ && !idleDue_.load(std::memory_order_relaxed) && sent != idleSeq_ && now - blockPollAt_ < kIdleNoEditor) return;
    if (sent != idleSeq_) blockPollAt_ = now;  // (the first block after a pause is polled at once, as before)
    // 0.7.9 E3: when an open external sandbox window reports idle via the shared-memory flag
    // (neither focused nor under the mouse pointer) and no audio/RPC activity occurred, pace down
    // the RPC poll so an idle open sandbox window lets the host rest; the instant the child sets
    // editorInUse = Active (2), the very next frame resumes full-rate polling with zero wake delay.
    const bool typing = typingKeysOn();  // K-558: a switch reaches an open interface's process at once
    if (editorOpen_ && typing == sentTyping_ && !embedsEditors() && shm_ && shm_->editorInUse.load(std::memory_order_acquire) == kSandboxInUseIdle &&
        !idleDue_.load(std::memory_order_relaxed) && sent == idleSeq_ && now - idleAt_ < kIdleEditorQuiet)
      return;
    sentTyping_ = typing;
    flushParamValues();  // K-546: the plugin has the values set before the poll (it reports back from them)
    idleSeq_ = sent;
    idleAt_ = now;
    idleDue_.store(false, std::memory_order_relaxed);
    stIdle_.fetch_add(1, std::memory_order_relaxed);
    Wr w;
    w.u8(OpIdle);
    w.u8(typing);
    stCalls_.fetch_add(1, std::memory_order_relaxed);
    if (!sendMsg(rpc_, w.b)) {
      if (!crashed_.load()) hang();
      return;
    }
    awaited_.push_back({OpIdle, now});
    takeAnswers(kIdleWaitMs);  // (it answers at once unless its interface thread is busy: then a later frame reads it)
  }
  // The idle poll's answer.
  void readIdle(const std::string& reply) {
    Rd r(reply);
    editorOpen_ = r.u8() && editor_;  // (an answer from before its window closed here: closed)
    hasFrame_ = r.u8();
    for (int& v : frame_) v = r.i32();
    uint32_t n = r.u32();
    bool changed = false;
    for (uint32_t i = 0; i < n && r.ok; ++i) {
      HostEvent e;
      e.kind = static_cast<HostEvent::Kind>(r.u8());
      e.id = r.u32();
      e.value = r.f64();
      e.flags = r.i32();
      pending_.push(e);
      changed = true;
    }
    uint32_t nv = r.u32();
    for (uint32_t i = 0; i < nv && r.ok; ++i) {
      OutputValue v;
      v.id = r.u32();
      v.value = r.f64();
      outVals_.insert(outVals_.begin(), v);
      changed = true;
    }
    // Keys the interface did not use, typed in the sandbox window (J-66).
    uint32_t nk = r.u32();
    for (uint32_t i = 0; i < nk && r.ok && i < 256; ++i) {
      KeyEvent k;
      const uint8_t f = r.u8();
      k.down = (f & 1) != 0;
      k.repeat = (f & 2) != 0;
      k.code = static_cast<uint16_t>(r.u32());
      k.mods = r.u32();
      if (r.ok) keys_.push_back(k);
    }
    const int askedW = r.i32(), askedH = r.i32();  // the interface asked for a new size
    if (r.ok && askedW > 0 && askedH > 0) askedW_ = askedW, askedH_ = askedH;
    if (changed || nk > 0 || askedW > 0) idleDue_.store(true, std::memory_order_relaxed);  // K-142: it had something: ask again next frame
    if (changed) {
      values_.clear();
      texts_.clear();
    }
  }
  bool crashed() const override { return crashed_.load(); }
  std::string crashReason() const override {
    std::lock_guard<std::mutex> g(reasonLock_);
    return reason_;
  }
  bool sandboxStats(SandboxStats& out) const override {
    out.blocks = stSent_.load(std::memory_order_relaxed);
    out.missed = stMissed_.load(std::memory_order_relaxed);
    out.worstWaitUs = stWorstUs_.load(std::memory_order_relaxed);
    out.budgetUs = stBudgetUs_.load(std::memory_order_relaxed);
    out.realtimeAsked = stRealtime_.load(std::memory_order_relaxed);
    out.calls = stCalls_.load(std::memory_order_relaxed);
    out.idles = stIdle_.load(std::memory_order_relaxed);
    return true;
  }
  std::string diagnostics() const override {
    char b[400];
    std::snprintf(b, sizeof b, "sandbox: calls %u, idle polls %u, blocks sent %u, answered %u, budget missed %u, in flight %d, last wait %.2f ms of %.2f ms (%s), crashed %d",
                  stCalls_.load(std::memory_order_relaxed), stIdle_.load(std::memory_order_relaxed),
                  stSent_.load(std::memory_order_relaxed), shm_ ? shm_->done.load(std::memory_order_relaxed) : 0u,
                  stMissed_.load(std::memory_order_relaxed), stInflight_.load(std::memory_order_relaxed) ? 1 : 0,
                  stWaitUs_.load(std::memory_order_relaxed) / 1000.0, stBudgetUs_.load(std::memory_order_relaxed) / 1000.0,
                  offline_.load(std::memory_order_relaxed) ? "offline" : "real time", crashed_.load() ? 1 : 0);
    return b;
  }

  bool attachEditor(void* parent, double scale) {
    Wr w;
    w.u8(OpEditorAttach);
    w.u32(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(parent) >> 32));
    w.u32(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(parent) & 0xFFFFFFFFu));
    w.f64(scale);
    return openAsync(w.b, OpEditorAttach);
  }
  // An interface opening (attach, or the sandbox's own window): sent without waiting long. One that
  // opens slowly counts as open meanwhile (opening_), the UI thread goes on, and its answer is read by
  // a later frame: a refusal then closes its window, as one that closes itself.
  bool openAsync(const std::string& req, uint8_t op) {
    if (crashed_.load() || !rpc_.valid()) return false;
    flushParamValues();  // K-546: values set before it reach the plugin before it (its interface opens with them)
    if (!awaited_.empty()) takeAnswers(0);  // (busy: it goes behind what is awaited; the order is kept)
    stCalls_.fetch_add(1, std::memory_order_relaxed);
    if (!sendMsg(rpc_, req)) {
      if (!crashed_.load()) hang();
      return false;
    }
    opening_ = true;
    editorOpen_ = false;
    awaited_.push_back({op, std::chrono::steady_clock::now()});
    takeAnswers(kOpenWaitMs);
    return opening_ || editorOpen_;
  }
  bool editorSize(int& w, int& h) {
    if (!awaited_.empty()) return false;  // (opening, or busy: its size comes with a later frame)
    Wr m;
    m.u8(OpEditorSize);
    std::string reply;
    if (!call(m.b, reply, 5000)) return false;
    Rd r(reply);
    if (!r.u8()) return false;
    w = r.i32();
    h = r.i32();
    return r.ok;
  }
  void editorConstrain(int& w, int& h) {
    if (!awaited_.empty()) return;
    Wr m;
    m.u8(OpEditorConstrain);
    m.i32(w);
    m.i32(h);
    std::string reply;
    if (!call(m.b, reply, 5000)) return;
    Rd r(reply);
    const int nw = r.i32(), nh = r.i32();
    if (r.ok) w = nw, h = nh;
  }
  void editorSetSize(int w, int h) {
    if (!awaited_.empty() || opening_) {  // sent once it answers again (sendHeldSize)
      heldW_ = w, heldH_ = h;
      return;
    }
    heldW_ = heldH_ = 0;
    Wr m;
    m.u8(OpEditorSetSize);
    m.i32(w);
    m.i32(h);
    std::string reply;
    call(m.b, reply, 5000);
  }
  bool editorHostKey(bool down, int usage, uint32_t ch, uint32_t mods) {
    if (!awaited_.empty()) return false;  // (a busy interface: the key is Gridline's)
    Wr m;
    m.u8(OpEditorHostKey);
    m.u8(down);
    m.i32(usage);
    m.u32(ch);
    m.u32(mods);
    std::string reply;
    return call(m.b, reply, 2000) && !reply.empty() && reply[0];
  }
  bool popAskedSize(int& w, int& h) {
    if (askedW_ <= 0) return false;
    w = askedW_, h = askedH_;
    askedW_ = askedH_ = 0;
    return true;
  }
  bool openEditor(int x, int y) {
    Wr w;
    w.u8(OpOpenEditor);
    w.i32(x);
    w.i32(y);
    return openAsync(w.b, OpOpenEditor);
  }
  void closeEditor() {
    editor_ = nullptr;
    heldW_ = heldH_ = 0;
    if (!editorOpen_ && !opening_) return;
    editorOpen_ = false;
    opening_ = false;  // (an answer to the opening still to come is read and dropped)
    Wr w;
    w.u8(OpCloseEditor);
    if (awaited_.empty()) {
      std::string reply;
      call(w.b, reply, 5000);
      return;
    }
    // Busy: the window goes now; the plugin's process closes its interface once it gets to it.
    if (crashed_.load() || !rpc_.valid()) return;
    flushParamValues();  // K-546: values first, in their order
    if (!sendMsg(rpc_, w.b)) {
      if (!crashed_.load()) hang();
      return;
    }
    awaited_.push_back({OpCloseEditor, std::chrono::steady_clock::now()});
  }
  bool editorOpen() const { return (editorOpen_ || opening_) && !crashed_.load(); }
  bool editorOpening() const { return opening_ && !crashed_.load(); }
  int editorExternalInUse() const {
    if (!shm_ || crashed_.load()) return -1;
    const uint32_t v = shm_->editorInUse.load(std::memory_order_acquire);
    if (v == kSandboxInUseActive) return 1;
    if (v == kSandboxInUseIdle) return 0;
    return -1;
  }
  bool editorFrame(int& x, int& y, int& w, int& h) const {
    if (!editorOpen() || !hasFrame_) return false;
    x = frame_[0], y = frame_[1], w = frame_[2], h = frame_[3];
    return true;
  }
  bool popKey(KeyEvent& k) {
    if (keys_.empty()) return false;
    k = keys_.front();
    keys_.erase(keys_.begin());
    return true;
  }
  std::vector<KeyEvent> keys_;
  bool sentTyping_ = false;  // the typing keyboard's state the plugin's process has
  RemoteEditor* editor_ = nullptr;
  bool hasFrame_ = false;
  int frame_[4] = {0, 0, 0, 0};
  int askedW_ = 0, askedH_ = 0;
  static constexpr int kEditorOpenMs = 60000;  // an interface behind a bridge opens slowly

  // ---- audio thread ----
  float* inputChannel(int ch) override { return ch >= 0 && ch < desc_.mainIn && shm_ ? shm_->in[ch] : nullptr; }
  float* sidechainChannel(int ch) override { return ch >= 0 && ch < desc_.sc && shm_ ? shm_->sc[ch] : nullptr; }
  int outputChannels(int bus) const override {
    return bus >= 0 && static_cast<size_t>(bus) < desc_.outCh.size() ? desc_.outCh[static_cast<size_t>(bus)] : 0;
  }
  const float* outputChannel(int bus, int ch) override {
    if (ch < 0 || ch >= outputChannels(bus)) return nullptr;
    return silentOut_ ? silence_.data() : shm_->out[bus][ch];
  }
  bool addParamChange(uint32_t id, double v, int offset) override {
    if (nParams_ >= kMaxParams) return false;
    params_[nParams_++] = ParamChange{id, static_cast<int32_t>(offset), v, 0, static_cast<uint32_t>(nEvents_)};
    return true;
  }
  bool addParamHold(uint32_t id, double v, int offset) override {
    if (nParams_ >= kMaxParams) return false;
    params_[nParams_++] = ParamChange{id, static_cast<int32_t>(offset), v, 2, static_cast<uint32_t>(nEvents_)};
    return true;
  }
  bool addParamMod(uint32_t id, double amount, int offset) override {
    if (nParams_ >= kMaxParams || !supportsParamMod(id)) return false;
    params_[nParams_++] = ParamChange{id, static_cast<int32_t>(offset), amount, 1, static_cast<uint32_t>(nEvents_)};
    return true;
  }
  bool popMidiOut(MidiOut& m) override {
    if (midiRead_ >= midiCount_) return false;
    m = midiBuf_[midiRead_++];
    return true;
  }
  void addEvent(const NoteEvent& e) override {
    if (nEvents_ < kMaxEvents) events_[nEvents_++] = e;
  }
  void clearInput() override {
    nParams_ = 0;
    nEvents_ = 0;
  }
  // K-474 M9: process() is a submit() and its collect(); the engine may submit a block early (a sandboxed
  // instrument at the start of the graph) and collect it when the channel's task runs.
  bool process(int n, const Transport& t) override {
    submit(n, t);
    return collect();
  }
  bool canSubmitEarly() const override { return true; }
  void engineBlock(int frames) override {
    engineFrames_ = frames;
    engineStart_ = {};
  }
  void submit(int n, const Transport& t) override {
    subDone_ = true, subOk_ = false;  // (an answer known at once: nothing sent)
    silentOut_ = true;
    midiCount_ = midiRead_ = 0;
    if (crashed_.load() || !shm_ || n <= 0 || n > kBlock) {
      clearInput();
      return;
    }
    subStart_ = std::chrono::steady_clock::now();
    // Budget (K-473 S3): in real time, at most 0.8 of the block's own length, so a plugin that comes
    // back late is silent for that block instead of making the whole mix miss the sound card. (The old
    // budget, max(4 ms, 4 blocks), stays the upper bound.) Offline (export) nothing waits for the sound
    // card: every block is waited for, however slow the machine. (K-474 M9: from the submit, so a block
    // submitted early has the same budget, counted from when the plugin got it.)
    const double blockSeconds = static_cast<double>(n) / std::max(8000.0, t.sampleRate);
    subBudget_ = offline_.load(std::memory_order_relaxed) ? 30.0 : std::min(std::max(0.004, 4.0 * blockSeconds), 0.8 * blockSeconds);
    // K-474 M9: a piece of an engine block (split at a note) shares the whole block's budget with the
    // other pieces: what is left of 0.8 of the engine block since its first piece.
    if (!offline_.load(std::memory_order_relaxed) && engineFrames_ > n) {
      if (engineStart_ == std::chrono::steady_clock::time_point{}) engineStart_ = subStart_;
      const double whole = 0.8 * static_cast<double>(engineFrames_) / std::max(8000.0, t.sampleRate);
      const double left = whole - std::chrono::duration<double>(subStart_ - engineStart_).count();
      subBudget_ = std::max(subBudget_, left);
    }
    if (inflight_) {  // the previous block came back late
      if (shm_->done.load(std::memory_order_acquire) != seq_) {
        lateSeconds_ += static_cast<double>(n) / std::max(8000.0, t.sampleRate);
        if (lateSeconds_ > 3.0) hang();
        for (int i = 0; i < nParams_; ++i) params_[i].offset = 0;  // kept for a later block: ahead of its own changes
        for (int i = 0; i < nEvents_; ++i)  // (a controller too, not the pedal: notes keep their length and their order with it)
          if (events_[i].type == NoteEvent::Midi && (events_[i].midi[0] & 0xF0) == 0xB0 && events_[i].midi[1] != 64 && events_[i].midi[1] < 120) events_[i].offset = 0;
        return;
      }
      inflight_ = false;
      stInflight_.store(false, std::memory_order_relaxed);
      if (subParams_) paramsApplied_.fetch_add(1, std::memory_order_release);  // (the late block's changes are in)
    }
    lateSeconds_ = 0;
    shm_->frames = static_cast<int32_t>(n);
    shm_->transport = shm::toShm(t);
    shm_->nParams = static_cast<int32_t>(nParams_);
    std::memcpy(shm_->params, params_.get(), sizeof(ParamChange) * static_cast<size_t>(nParams_));
    shm_->nEvents = static_cast<int32_t>(nEvents_);
    for (int i = 0; i < nEvents_; ++i) shm_->events[i] = shm::toShm(events_[i]);
    subParams_ = nParams_ > 0;
    nParams_ = nEvents_ = 0;
    drainDone();
    const uint32_t seq = ++seq_;
    stSent_.store(seq, std::memory_order_relaxed);
    stBudgetUs_.store(static_cast<uint32_t>(subBudget_ * 1e6), std::memory_order_relaxed);
    shm_->request.store(seq, std::memory_order_release);
    // K-474 M9: the wake-up can hand this core to the plugin's process, which is then done before the call is back:
    // the time this thread did not run in it is waiting too, not work (WaitClock.h).
    const auto wake0 = std::chrono::steady_clock::now();
    const int64_t ran0 = threadRanNs();
    const char byte = 1;
#if defined(_WIN32)
    DWORD wr = 0;
    WriteFile(handleOf(wake_.w), &byte, 1, &wr, nullptr);  // PIPE_NOWAIT: never blocks
#else
    auto wr = ::write(static_cast<int>(wake_.w), &byte, 1);  // non-blocking
#endif
    (void)wr;
    const int64_t ran = threadRanNs() - ran0;
    const int64_t took = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - wake0).count();
    if (took > ran) waits::add(static_cast<uint64_t>(took - ran));
    subSeq_ = seq;
    subDone_ = false;
  }
  bool collect() override {
    if (subDone_) return subOk_;
    subDone_ = true;
    const uint32_t seq = subSeq_;
    const auto start = subStart_;
    const double budget = subBudget_;
    // K-474 M9: from here on the thread waits for the plugin's process: waiting, not working
    // (engine/WaitClock.h; the graph takes it out of the task's work for its parallel gate).
    struct WaitTally {
      std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
      ~WaitTally() { waits::add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count())); }
    } tally;
    // K-546: spinning pays only when the answer usually comes within the spin; a plugin process that
    // takes longer (most do: a wake-up through the pipe alone takes tens of microseconds) is waited for
    // asleep from the start. Before, every block spun the whole 50 us first: about 60 us of the audio
    // thread's time per sandboxed plugin per block, whatever the plugin did.
    const bool spinFirst = answerAvgUs_ < kSpinFirstUs || gTestSpinAlways.load(std::memory_order_relaxed);
    // K-830: where time-outs end on a slow tick (coarseMs_), a sleep towards the budget ends 10 to 20 ms late and holds the
    // whole mix up, not only the late plugin. An answer ends the sleep at once, so a plugin that keeps time costs nothing
    // more; one that missed a budget is not slept for past the last safe moment for the next kWatchFor: this thread looks
    // until the budget ends. (Only while another processor is left for the plugin.)
    struct Watch {
      bool on = false;
      ~Watch() {
        if (on) gWatching.fetch_sub(1, std::memory_order_relaxed);
      }
    } watch;
    if (coarseMs_ > 0 && start < watchUntil_ && !offline_.load(std::memory_order_relaxed)) {
      watch.on = true;
      if (gWatching.fetch_add(1, std::memory_order_relaxed) + 1 >= processors_)
        watch.on = false, gWatching.fetch_sub(1, std::memory_order_relaxed);
      else
        gWatched.fetch_add(1, std::memory_order_relaxed);
    }
    for (uint32_t spin = 0;; ++spin) {
      if (shm_->done.load(std::memory_order_acquire) == seq) {
        const auto waitUs = static_cast<uint32_t>(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
        // (how long answers take, from the hand-over: a running average, a late block counted as the budget)
        answerAvgUs_ += 0.125 * (static_cast<double>(waitUs) - answerAvgUs_);
        stWaitUs_.store(waitUs, std::memory_order_relaxed);
        if (!offline_.load(std::memory_order_relaxed) && waitUs > stWorstUs_.load(std::memory_order_relaxed)) stWorstUs_.store(waitUs, std::memory_order_relaxed);
        stInflight_.store(false, std::memory_order_relaxed);
        if (subParams_) paramsApplied_.fetch_add(1, std::memory_order_release);  // (the cached values are behind)
        gLooks.fetch_add(spin + 1, std::memory_order_relaxed);
        silentOut_ = !shm_->ok;
        midiCount_ = std::clamp(static_cast<int>(shm_->nMidiOut), 0, static_cast<int>(kMaxMidiOut));
        for (int i = 0; i < midiCount_; ++i) midiBuf_[i] = shm::fromShm(shm_->midiOut[i]);
        return shm_->ok != 0;
      }
      if (crashed_.load()) return false;
      if ((spin & 63) == 63 || !spinFirst) {
        const double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        // (tests only, sandboxTestWaitForAnswers: a block past its budget is waited for up to 30 s instead of
        // dropped; one relaxed load, on this path alone)
        if (waited > budget && waited < 30.0 && gTestWaitForAnswers.load(std::memory_order_relaxed)) {
#if defined(_WIN32)
          if (done_.r != -1) WaitForSingleObject(handleOf(done_.r), 1);
#else
          pollfd pf{static_cast<int>(done_.r), POLLIN, 0};
          if (done_.r != -1) ::poll(&pf, 1, 1);
          drainDone();
#endif
          continue;
        }
        if (waited > budget) {
          answerAvgUs_ += 0.125 * (budget * 1e6 - answerAvgUs_);
          inflight_ = true;  // keep waiting next block; output silence now
          if (coarseMs_ > 0) watchUntil_ = start + kWatchFor;
          stWaitUs_.store(static_cast<uint32_t>(budget * 1e6), std::memory_order_relaxed);
          stMissed_.fetch_add(1, std::memory_order_relaxed);
          if (static_cast<uint32_t>(budget * 1e6) > stWorstUs_.load(std::memory_order_relaxed)) stWorstUs_.store(static_cast<uint32_t>(budget * 1e6), std::memory_order_relaxed);
          stInflight_.store(true, std::memory_order_relaxed);
          return false;
        }
        // K-277: past a short spin, sleep until the child's "done" byte (Windows: its "done" event)
        // or the budget instead of spinning for the whole time the plugin computes: that doubled a
        // sandboxed plugin's cost. (Whole milliseconds only: with less than one left it goes on
        // spinning to the budget.)
        const int leftMs = static_cast<int>((budget - waited) * 1000.0) - (watch.on ? coarseMs_ : 0);
        if ((waited > kSpinSeconds || !spinFirst) && leftMs >= 1 && done_.r != -1) {
#if defined(_WIN32)
          waitDone(leftMs);
#else
          waitDone(leftMs);
          drainDone();
#endif
          continue;
        }
        // (K-830: watched for, without yielding: with the plugin's process on this very processor a yield hands it over for
        // as long as the plugin computes, 20 ms were measured. The system moves the process to a free one.)
        if (watch.on)
          for (int k = 0; k < 16; ++k) relaxCpu();
        else
          std::this_thread::yield();
      }
    }
  }

 private:
  SandboxBackend() : silence_(kBlock, 0.0f), params_(new ParamChange[kMaxParams]), events_(new NoteEvent[kMaxEvents]), midiBuf_(new MidiOut[kMaxMidiOut]) {}

  // K-277: how long the audio thread spins for the child's answer before it sleeps on the pipe
  // (Windows: on the "done" event).
  static constexpr double kSpinSeconds = 50e-6;
  // K-546 (UI thread): values waiting for the end of the frame (setParamNormalized / flushParamValues).
  std::vector<std::pair<uint32_t, double>> pendingValues_;
  std::vector<int32_t> pendingSlot_;  // per parameter index: its place in pendingValues_, -1 when none waits
  bool flushing_ = false;
  bool tailAsked_ = false;  // K-546: restTail's answer since the last prepare / restart
  int tailCached_ = -1;
  static constexpr auto kIdleNoEditor = std::chrono::milliseconds(100);
  std::chrono::steady_clock::time_point blockPollAt_{};  // K-546: the last poll a block made due
  // K-546 (audio thread): the running average of how long the plugin process takes to answer a block,
  // from the hand-over (collect spins first only while it is below kSpinFirstUs).
  double answerAvgUs_ = 0;
  // ... spinning first pays only for answers well inside the spin: a sleep and wake-up costs a few
  // microseconds of CPU, a spin to a 40 us answer costs all 40.
  static constexpr double kSpinFirstUs = 10;
#if defined(_WIN32)
  // K-770 (audio thread): asleep until the child's "done" event, at most `ms`. A wait with a time-out of its own ends on
  // Windows' clock step, up to 15.6 ms later: a plugin that was late then held up the whole mix, not only itself. The
  // precise timer (made with the connection) ends it on time. Without one (Windows before 10 1803) the connection asked
  // for clock steps of 1 ms, and the wait ends at most one of them later: no spinning either way.
  void waitDone(int ms) {
    if (waitTimer_ != -1) {
      LARGE_INTEGER due;
      due.QuadPart = -10000LL * ms;  // (relative, in 100 ns)
      if (SetWaitableTimer(handleOf(waitTimer_), &due, 0, nullptr, nullptr, FALSE)) {
        const HANDLE both[2] = {handleOf(done_.r), handleOf(waitTimer_)};
        WaitForMultipleObjects(2, both, FALSE, INFINITE);
        return;
      }
    }
    WaitForSingleObject(handleOf(done_.r), static_cast<DWORD>(ms));
  }
#else
  // (audio thread) Asleep until the child's "done" byte, at most `ms`.
  void waitDone(int ms) {
#if defined(__APPLE__)
    // macOS may end a time-out late to join it with others (timer coalescing), poll()'s too; how late depends on the
    // thread, and the audio thread here is not always a real-time one. A timer marked critical is kept on time, so the
    // queue waits for that one and the byte. (Taken away when the byte came first, or it would end the next wait early.)
    if (waitQueue_ != -1) {
      struct kevent set, got[2];
      EV_SET(&set, 1, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_CRITICAL, ms, nullptr);
      const int n = ::kevent(waitQueue_, &set, 1, got, 2, nullptr);
      if (n > 0 && (got[0].flags & EV_ERROR) == 0) {
        if (n == 1 && got[0].filter == EVFILT_READ) {
          EV_SET(&set, 1, EVFILT_TIMER, EV_DELETE, 0, 0, nullptr);
          ::kevent(waitQueue_, &set, 1, nullptr, 0, nullptr);
        }
        return;
      }
    }
#endif
    pollfd pf{static_cast<int>(done_.r), POLLIN, 0};
    ::poll(&pf, 1, ms);
  }
#endif
  // K-830: see collect. The first miss in kWatchFor still ends on the tick.
  static constexpr auto kWatchFor = std::chrono::seconds(30);
  const int coarseMs_ = coarseWaitMs();
  const int processors_ = processorCount();
  std::chrono::steady_clock::time_point watchUntil_{};
  // K-277 (audio thread): the "done" bytes waiting (non-blocking reads); Windows: the event reset.
  void drainDone() {
#if defined(_WIN32)
    if (done_.r != -1) ResetEvent(handleOf(done_.r));
#else
    if (done_.r < 0) return;
    char buf[64];
    while (::read(static_cast<int>(done_.r), buf, sizeof buf) > 0) {
    }
#endif
  }

  bool spawn(const std::string& exe, std::string* err, bool blockNetwork) {
    static std::atomic<int> serial{0};
#if defined(_WIN32)
    const std::string name = "Local\\glsb." + std::to_string(platform::processId()) + ".";
#else
    // Writing to a dead child's pipe / socket must fail with EPIPE, not kill us.
    static const bool sigpipeIgnored = [] {
      ::signal(SIGPIPE, SIG_IGN);
      return true;
    }();
    (void)sigpipeIgnored;
    const std::string name = "/glsb." + std::to_string(platform::processId()) + ".";
#if defined(__linux__)
    static const size_t swept = sandboxSweepBlocks("/dev/shm");  // K-703: once a run, before the first block
    (void)swept;
#endif
#endif
    // K-703: a name can be taken: by what a killed Gridline with this process number left (an own block never has it).
    bool taken = true;
    for (int tries = 0; taken && tries < 1000; ++tries) {
      const std::string next = name + std::to_string(serial++);
      if (map_.create(next, sizeof(Shm), taken, err)) {
        shmName_ = next;  // (only what this instance made is ever removed)
        break;
      }
    }
    if (!map_.mem) return false;
    shm_ = new (map_.mem) Shm;
    shm_->magic = kShmMagic;
    // (tests: GRIDLINE_SANDBOX_TEST_PROTOCOL=<n> writes another protocol version, as a Gridline of another
    // version would: the helper must refuse it with a clear reason)
    const char* testProto = std::getenv("GRIDLINE_SANDBOX_TEST_PROTOCOL");
    shm_->version = testProto && *testProto ? static_cast<uint32_t>(std::atoi(testProto)) : kShmVersion;
    shm_->request.store(0);
    shm_->done.store(0);
    shm_->editorInUse.store(kSandboxInUseUnknown);

    std::vector<std::string> args = {exe, "--plugin-sandbox", shmName_};
    std::vector<std::intptr_t> inherit;
    Chan childRpc, childWake, childDone;
#if defined(_WIN32)
    // Three anonymous pipes (requests, replies, wake-ups); the child's ends are passed on its
    // command line with the block's name, and only they are inherited.
    HANDLE toChildR = nullptr, toChildW = nullptr, fromChildR = nullptr, fromChildW = nullptr, wakeR = nullptr, wakeW = nullptr;
    // The child sets the "done" event after each block, so the audio thread can sleep on it rather
    // than spin while the plugin computes (an auto-reset event; the start reflects only this block).
    HANDLE doneEv = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!doneEv || !CreatePipe(&toChildR, &toChildW, nullptr, 1 << 16) || !CreatePipe(&fromChildR, &fromChildW, nullptr, 1 << 16) ||
        !CreatePipe(&wakeR, &wakeW, nullptr, 4096)) {
      if (doneEv) CloseHandle(doneEv);
      if (err) *err = "cannot create the sandbox channels";
      return false;
    }
    if (HANDLE t = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS))
      waitTimer_ = reinterpret_cast<std::intptr_t>(t);
    else
      fineClock_ = fineClock(true);
    DWORD mode = PIPE_READMODE_BYTE | PIPE_NOWAIT;  // the audio thread's wake-up never blocks
    SetNamedPipeHandleState(wakeW, &mode, nullptr, nullptr);
    rpc_ = Chan{reinterpret_cast<std::intptr_t>(fromChildR), reinterpret_cast<std::intptr_t>(toChildW)};
    wake_ = Chan{-1, reinterpret_cast<std::intptr_t>(wakeW)};
    childRpc = Chan{reinterpret_cast<std::intptr_t>(toChildR), reinterpret_cast<std::intptr_t>(fromChildW)};
    childWake = Chan{reinterpret_cast<std::intptr_t>(wakeR), -1};
    done_ = Chan{reinterpret_cast<std::intptr_t>(doneEv), -1};  // (the child gets the same event)
    inherit = {childRpc.r, childRpc.w, childWake.r, done_.r};
    args[2] += "|" + std::to_string(static_cast<uint64_t>(static_cast<uintptr_t>(childRpc.r))) + "|" +
               std::to_string(static_cast<uint64_t>(static_cast<uintptr_t>(childRpc.w))) + "|" +
               std::to_string(static_cast<uint64_t>(static_cast<uintptr_t>(childWake.r))) + "|" +
               std::to_string(static_cast<uint64_t>(platform::processId())) + "|" +
               std::to_string(static_cast<uint64_t>(static_cast<uintptr_t>(done_.r)));
    // K-154: a job: whatever the plugin starts (a bridge's host process) ends with the sandbox.
    const unsigned flags = platform::Process::kInheritStderr | platform::Process::kTree;
#else
    int sv[2], pp[2], dp[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0 || ::pipe(pp) != 0 || ::pipe(dp) != 0) {
      if (err) *err = "cannot create the sandbox channels";
      ShmMap::unlinkName(shmName_);
      return false;
    }
#if defined(SO_NOSIGPIPE)
    int one = 1;
    ::setsockopt(sv[0], SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    ::fcntl(pp[1], F_SETFL, ::fcntl(pp[1], F_GETFL) | O_NONBLOCK);
    for (int f : {dp[0], dp[1]}) ::fcntl(f, F_SETFL, ::fcntl(f, F_GETFL) | O_NONBLOCK);  // K-277: neither end ever blocks
    for (int f : {sv[0], pp[1], dp[0]}) ::fcntl(f, F_SETFD, FD_CLOEXEC);
    rpc_ = Chan{sv[0], sv[0]};
    wake_ = Chan{-1, pp[1]};
    done_ = Chan{dp[0], -1};
#if defined(__APPLE__)
    if (const int q = ::kqueue(); q >= 0) {  // see waitDone; without it poll() waits, as elsewhere
      struct kevent byte;
      EV_SET(&byte, static_cast<uintptr_t>(dp[0]), EVFILT_READ, EV_ADD, 0, 0, nullptr);
      if (::kevent(q, &byte, 1, nullptr, 0, nullptr) == 0) waitQueue_ = q;
      else ::close(q);
    }
#endif
    childRpc = Chan{sv[1], sv[1]};
    childWake = Chan{pp[0], -1};
    childDone = Chan{-1, dp[1]};
    inherit = {sv[1], pp[0], dp[1]};  // become descriptors 3 (kRpcFd), 4 (kWakeFd) and 5 (kDoneFd) in the child
    // K-154: its own process group: whatever the plugin starts (a bridge's host process) is ended
    // with the sandbox, never left running. (Standard input is not shared: a process outside the
    // terminal's foreground group must not read it.)
    const unsigned flags = platform::Process::kInheritStderr | platform::Process::kTree;
#endif
    // K-13: the sandbox searches the same plugin folders (LV2 bundles that add to a plugin).
    if (const std::string pf = pluginPrefsFile(); !pf.empty()) args.insert(args.end(), {"--plugin-prefs", pf});
    if (blockNetwork) args.push_back(kNetBlockArg);  // K-437: the child restricts itself before it loads the plugin
    const bool started = proc_.start(exe, args, flags, inherit);
    closeChan(childRpc);
    closeChan(childWake);
    closeChan(childDone);
    if (!started) {
      ShmMap::unlinkName(shmName_);
      exited_.store(true);
      if (err) *err = "cannot start the sandbox process";
      return false;
    }
    // The child opens the block first thing; unlink it once it has.
    watcher_ = std::thread([this]() { gl::threads::setName("gl-sandbox-wait");
      proc_.wait();
      proc_.killTree();  // K-154: helpers the plugin left running
      const platform::ExitStatus& st = proc_.status();
      std::string why = st.crashed ? "the plugin " + st.describe()
                        : st.code == 5 ? "the sandbox helper is from another version of Gridline (its message protocol differs; reinstall Gridline)"  // K-546
                                       : "the sandbox process exited (code " + std::to_string(st.code) + ")";
      if (!st.crashed && st.code == 5) {  // (that is the reason, whatever the waiting side noticed first)
        std::lock_guard<std::mutex> g(reasonLock_);
        reason_ = why;
      }
      markCrashed(why);
      exited_.store(true);  // (after its reason: whoever waits for it reads that reason)
    });
    return true;
  }

  // One request/response on the socket (UI thread).
  bool call(const std::string& req, std::string& reply, int timeoutMs) {
    if (crashed_.load() || !rpc_.valid()) return false;
    if (!flushing_ && !pendingValues_.empty()) flushParamValues();  // K-546: values first, in their order
    // Answers to requests sent without waiting come first. Waited for only until the plugin counts as
    // not responding: then the call fails at once (as for a crashed plugin) and the UI thread goes on.
    if (!awaited_.empty()) {
      const int left = notResponding() ? 0 : std::min(timeoutMs, std::max(0, graceMs(awaited_.front().op) - ageMs(awaited_.front())));
      if (!takeAnswers(left)) {
        giveUpWhenLost();
        return false;
      }
    }
    // K-142: what it answers to may leave host events: the next frame polls. (K-546: not for a frame's
    // values (OpSetValues): what they make the plugin report comes with the next regular poll, 10 a second
    // while it plays with no interface open; otherwise every automated frame polled again.)
    if (req.empty() || (static_cast<uint8_t>(req[0]) != OpIdle && static_cast<uint8_t>(req[0]) != OpSetValues))
      idleDue_.store(true, std::memory_order_relaxed);
    stCalls_.fetch_add(1, std::memory_order_relaxed);
    if (!sendMsg(rpc_, req) || !recvMsg(rpc_, reply, timeoutMs)) {
      if (!crashed_.load()) hang();
      return false;
    }
    if (!unlinked_) {
      ShmMap::unlinkName(shmName_);
      unlinked_ = true;
    }
    return true;
  }
  bool descCall(const Wr& w, int timeoutMs) {
    std::string reply;
    if (!call(w.b, reply, timeoutMs)) return false;
    Rd r(reply);
    bool ok = r.u8();
    Desc d;
    if (getDesc(r, d)) {
      const bool paramsChanged = d.params.size() != desc_.params.size();
      desc_ = std::move(d);
      if (paramsChanged) indexParams();
    }
    values_.clear();
    return ok;
  }
  void fetchValues() {
    values_.assign(desc_.params.size(), 0.0);
    Wr w;
    w.u8(OpGetValues);
    std::string reply;
    if (!call(w.b, reply, 10000)) return;
    Rd r(reply);
    uint32_t n = r.u32();
    for (uint32_t i = 0; i < n && i < values_.size() && r.ok; ++i) values_[i] = r.f64();
  }
  void markCrashed(const std::string& why) {
    {
      std::lock_guard<std::mutex> g(reasonLock_);
      if (reason_.empty()) reason_ = why;
    }
    crashed_.store(true);
  }
  // The child stopped answering: end it.
  void hang() {
    markCrashed("the plugin stopped responding");
    if (!exited_.load()) proc_.kill();
    runAnswered();  // (its process is gone: nothing of Gridline's is in use by it any more)
  }

 public:
  bool awaitingAnswer() const override { return !awaited_.empty() && !crashed_.load(); }
  void whenAnswered(std::function<void()> f) override {
    if (awaited_.empty() || crashed_.load()) f();
    else onAnswered_.push_back(std::move(f));
  }
  bool notResponding() const override {
    return !awaited_.empty() && !crashed_.load() && ageMs(awaited_.front()) >= graceMs(awaited_.front().op);
  }

 private:
  // Requests sent without waiting for their answers (the idle poll of a busy plugin, an interface
  // opening or closing), oldest first. The socket's order is kept: every other call reads them first.
  struct Awaited {
    uint8_t op;
    std::chrono::steady_clock::time_point since;
  };
  std::deque<Awaited> awaited_;
  std::vector<std::function<void()>> onAnswered_;  // whenAnswered: run once none is awaited, or it is stopped
  void runAnswered() {
    std::vector<std::function<void()>> fs;
    fs.swap(onAnswered_);
    for (auto& f : fs) f();
  }
  bool opening_ = false;     // an interface opening: its answer awaited
  int heldW_ = 0, heldH_ = 0;  // a size for the interface, sent once it answers
  static constexpr int kIdleWaitMs = 15;    // the frame's wait for the idle poll's answer
  static constexpr int kOpenWaitMs = 250;   // the frame's wait for an interface to open
  static constexpr int kNotRespondingMs = 1000;  // unanswered this long: not responding (shown so)
  static constexpr int kOpeningGraceMs = 5000;   // ... an interface opening (some take seconds)
  static int ageMs(const Awaited& a) {
    return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - a.since).count());
  }
  static bool opens(uint8_t op) { return op == OpOpenEditor || op == OpEditorAttach || op == OpEditorCreate; }
  static int graceMs(uint8_t op) { return opens(op) ? kOpeningGraceMs : kNotRespondingMs; }
  // How long a plugin may go unanswered before it counts as stopped and its process is ended:
  // GRIDLINE_DEV_SANDBOX_GIVE_UP_MS (tests), else 30 s (an interface opening: kEditorOpenMs).
  static int giveUpMs(uint8_t op) {
    static const int dev = [] {
      const char* e = std::getenv("GRIDLINE_DEV_SANDBOX_GIVE_UP_MS");
      return e ? std::max(1, std::atoi(e)) : 0;
    }();
    if (dev > 0) return dev;
    return opens(op) ? kEditorOpenMs : 30000;
  }
  // Reads the answers that are there (waiting up to waitMs for each); true once none is awaited.
  bool takeAnswers(int waitMs) {
    while (!awaited_.empty()) {
      if (crashed_.load() || !rpc_.valid()) return false;
      if (!waitReadable(rpc_, waitMs)) return false;
      std::string reply;
      if (!recvMsg(rpc_, reply, 5000)) {
        if (!crashed_.load()) hang();
        return false;
      }
      const uint8_t op = awaited_.front().op;
      awaited_.pop_front();
      if (op == OpIdle) {
        readIdle(reply);
      } else if (op == OpEditorCreate) {
        Rd r(reply);
        const bool ok = r.u8() != 0, resizable = r.u8() != 0;
        if (ok && editor_) editor_->resizable = resizable;
        const bool attachNext = std::any_of(awaited_.begin(), awaited_.end(), [](const Awaited& x) { return x.op == OpEditorAttach; });
        if (opening_ && (!ok || !attachNext)) {  // (an attach behind it says whether it opened)
          editorOpen_ = ok;
          opening_ = false;
        }
      } else if (op == OpOpenEditor || op == OpEditorAttach) {
        if (opening_) editorOpen_ = !reply.empty() && reply[0];  // (closed meanwhile: dropped)
        opening_ = false;
      }
    }
    if (!unlinked_) {
      ShmMap::unlinkName(shmName_);
      unlinked_ = true;
    }
    if (!onAnswered_.empty()) runAnswered();
    return true;
  }
  void giveUpWhenLost() {
    if (!awaited_.empty() && ageMs(awaited_.front()) >= giveUpMs(awaited_.front().op)) hang();
  }
  void sendHeldSize() {
    if (heldW_ <= 0 || !awaited_.empty() || opening_ || !editorOpen_) return;
    const int w = heldW_, h = heldH_;
    editorSetSize(w, h);
  }

  Desc desc_;
  std::string label_;
  std::string shmName_;
  bool unlinked_ = false;
  Shm* shm_ = nullptr;
  ShmMap map_;
  Chan rpc_, wake_, done_;  // (done_: the child's "done" pipe, Windows: its "done" event, K-277)
#if defined(_WIN32)
  std::intptr_t waitTimer_ = -1;  // K-770: ends waitDone on time (-1: this Windows has none ...
  bool fineClock_ = false;        // ... and was asked for clock steps of 1 ms instead)
#elif defined(__APPLE__)
  int waitQueue_ = -1;  // ends waitDone on time: a kqueue with the "done" pipe and a timer (-1: poll() waits)
#endif
  platform::Process proc_;
  std::thread watcher_;
  std::atomic<bool> exited_{false}, crashed_{false};
  std::atomic<bool> offline_{false};  // rendering offline: no real-time budget
  // K-474 M9: the block submitted and not collected yet (audio thread).
  bool subDone_ = true, subOk_ = false;
  uint32_t subSeq_ = 0;
  double subBudget_ = 0;
  std::chrono::steady_clock::time_point subStart_{};
  bool subParams_ = false;                   // K-476 report: the block in flight carries parameter changes
  std::atomic<uint32_t> paramsApplied_{0};   // blocks with parameter changes the plugin has answered
  uint32_t valuesAt_ = 0;                    // ... when values_ was fetched (UI thread)
  int engineFrames_ = 0;  // K-474 M9: the engine block the next calls are pieces of (engineBlock)
  std::chrono::steady_clock::time_point engineStart_{};
  mutable std::mutex reasonLock_;
  std::string reason_;
  std::vector<double> values_;  // cached parameter values (UI)
  std::map<std::pair<uint32_t, double>, std::string> texts_;
  std::vector<OutputValue> outVals_;
  HostEventQueue pending_;
  bool editorOpen_ = false;
  // K-142: the idle poll's pace (UI thread; idleDue_ is set by a call from any thread).
  static constexpr std::chrono::milliseconds kIdleQuiet{1000};
  static constexpr std::chrono::milliseconds kIdleEditorQuiet{250};  // 0.7.9 E3: open sandbox window while SHM flag reports idle
  uint32_t idleSeq_ = 0;  // blocks sent at the last poll
  std::chrono::steady_clock::time_point idleAt_{};
  std::atomic<bool> idleDue_{true};
  std::atomic<uint32_t> stIdle_{0}, stCalls_{0};  // idle polls, calls of any kind (diagnostics)
  // audio thread
  std::vector<float> silence_;
  bool silentOut_ = true;
  bool inflight_ = false;
  double lateSeconds_ = 0;
  uint32_t seq_ = 0;
  // audio thread -> diagnostics() (relaxed: counters for messages only)
  std::atomic<uint32_t> stSent_{0}, stMissed_{0}, stWaitUs_{0}, stBudgetUs_{0};
  std::atomic<uint32_t> stWorstUs_{0};      // K-473 S3: the longest real-time wait
  std::atomic<bool> stRealtime_{false};     // K-473 S3: its audio thread was asked to run in real time
  std::atomic<bool> stInflight_{false};
  std::unique_ptr<ParamChange[]> params_;
  int nParams_ = 0;
  std::unique_ptr<NoteEvent[]> events_;
  int nEvents_ = 0;
  std::unique_ptr<MidiOut[]> midiBuf_;  // MIDI out of the last block
  int midiCount_ = 0, midiRead_ = 0;
};

RemoteEditor::~RemoteEditor() {
  if (b_) b_->closeEditor();
}
bool RemoteEditor::attach(void* parent) {
  if (!b_) return false;
  return embedsEditors() ? b_->attachEditor(parent, scale) : b_->openEditor(placeX, placeY);
}
bool RemoteEditor::size(int& w, int& h) {
  if (b_ && embedsEditors()) return b_->editorSize(w, h);
  w = 640;
  h = 420;
  return true;
}
void RemoteEditor::constrain(int& w, int& h) {
  if (b_ && embedsEditors()) b_->editorConstrain(w, h);
}
void RemoteEditor::setSize(int w, int h) {
  if (b_ && embedsEditors()) b_->editorSetSize(w, h);
}
void RemoteEditor::idle() {
  int w = 0, h = 0;
  if (b_ && embedsEditors() && b_->popAskedSize(w, h) && requestResize) requestResize(w, h);
}
bool RemoteEditor::hostKey(bool down, int usage, uint32_t ch, uint32_t mods) {
  return b_ && embedsEditors() && b_->editorHostKey(down, usage, ch, mods);
}
bool RemoteEditor::isOpen() const { return b_ && b_->editorOpen(); }
bool RemoteEditor::opening() const { return b_ && b_->editorOpening(); }
bool RemoteEditor::windowFrame(int& x, int& y, int& w, int& h) const { return b_ && b_->editorFrame(x, y, w, h); }
int RemoteEditor::externalInUse() const { return b_ ? b_->editorExternalInUse() : -1; }
bool RemoteEditor::popKey(KeyEvent& e) { return b_ && b_->popKey(e); }

// ---------------------------------------------------------------- child side

struct Child {
  Shm* shm = nullptr;
  std::unique_ptr<Backend> backend;
  std::mutex lock;  // backend reconfiguration vs. processing
  std::unique_ptr<Editor> editor;
  std::string title;
  int idles = 0;  // idle calls since the editor opened
  bool embedded = false;  // the interface is inside a window of Gridline's (embedsEditors)
  int askedW = 0, askedH = 0;  // size the embedded interface asked for, for the next idle reply
  std::atomic<int> wantRealtime{0};  // K-473 S3: 1 = the audio thread takes real-time scheduling at its next wake

  void run() {
    std::lock_guard<std::mutex> g(lock);
    Backend* b = backend.get();
    const int n = shm->frames;
    if (!b || n <= 0 || n > kBlock || n > b->maxBlock()) {
      shm->ok = 0;
      shm->nMidiOut = 0;
      return;
    }
    const int nEvents = std::min<int>(shm->nEvents, kMaxEvents);
    int e = 0;
    for (int i = 0; i < std::min(shm->nParams, kMaxParams); ++i) {  // in the order they were handed over: a controller may move the same parameter
      const ParamChange& c = shm->params[i];
      for (; e < nEvents && static_cast<uint32_t>(e) < c.after; ++e) b->addEvent(shm::fromShm(shm->events[e]));
      if (c.mod == 2)
        b->addParamHold(c.id, c.value, c.offset);
      else if (c.mod)
        b->addParamMod(c.id, c.value, c.offset);
      else
        b->addParamChange(c.id, c.value, c.offset);
    }
    for (; e < nEvents; ++e) b->addEvent(shm::fromShm(shm->events[e]));
    for (int c = 0; c < 2; ++c) {
      if (float* d = b->inputChannel(c)) std::memcpy(d, shm->in[c], sizeof(float) * static_cast<size_t>(n));
      if (float* d = b->sidechainChannel(c)) std::memcpy(d, shm->sc[c], sizeof(float) * static_cast<size_t>(n));
    }
    const bool ok = b->process(n, shm::fromShm(shm->transport));
    const int buses = std::min<int>(kOutBuses, 1 + b->auxOutputCount());
    for (int k = 0; k < buses; ++k)
      for (int c = 0; c < 2; ++c) {
        const float* s = ok ? b->outputChannel(k, c < b->outputChannels(k) ? c : 0) : nullptr;
        if (s && b->outputChannels(k) > 0)
          std::memcpy(shm->out[k][c], s, sizeof(float) * static_cast<size_t>(n));
        else
          std::memset(shm->out[k][c], 0, sizeof(float) * static_cast<size_t>(n));
      }
    MidiOut m;
    int nm = 0;
    while (b->popMidiOut(m))
      if (nm < kMaxMidiOut) shm->midiOut[nm++] = shm::toShm(m);
    shm->nMidiOut = static_cast<int32_t>(nm);
    shm->ok = ok ? 1 : 0;
  }

  std::string handle(const std::string& msg) {
    Rd r(msg);
    Wr w;
    const uint8_t op = r.u8();
    switch (op) {
      case OpCreate: {
        std::string format = r.str(), entry = r.str(), uid = r.str(), name = r.str(), err;
        std::lock_guard<std::mutex> g(lock);
        if (networkBlockRequested() && networkGuard() == kNetOpen) {  // K-437: fail closed, never loaded with internet access
          w.u8(0);
          w.str("internet access could not be blocked on this system (" + networkBlockError() + ")");
          break;
        }
        backend = createBackend(format, entry, uid, &err);
        w.u8(backend != nullptr);
        if (!backend) {
          w.str(err.empty() ? "cannot load the plugin" : err);
          break;
        }
        title = name.empty() ? uid : name;
        putDesc(w, *backend);
        break;
      }
      case OpPrepare: {
        double sr = r.f64();
        int mb = r.i32();
        std::lock_guard<std::mutex> g(lock);
        w.u8(backend && backend->prepare(sr, mb));
        if (backend) putDesc(w, *backend);
        break;
      }
      case OpRestart: {
        int32_t flags = r.i32();
        std::lock_guard<std::mutex> g(lock);
        if (backend) backend->restart(flags);
        w.u8(backend != nullptr);
        if (backend) putDesc(w, *backend);
        break;
      }
      case OpGetState: {
        std::string data;
        bool ok = backend && backend->getState(data);
        w.u8(ok);
        w.str(data);
        break;
      }
      case OpSetState: {
        std::string data = r.str();
        std::lock_guard<std::mutex> g(lock);
        w.u8(backend && backend->setState(data));
        break;
      }
      case OpGetValues: {
        const auto& ps = backend ? backend->params() : std::vector<ParamInfo>();
        w.u32(static_cast<uint32_t>(ps.size()));
        for (const auto& p : ps) w.f64(backend->paramNormalized(p.id));
        break;
      }
      case OpSetValue: {
        uint32_t id = r.u32();
        double v = r.f64();
        if (backend) backend->setParamNormalized(id, v);
        w.u8(1);
        break;
      }
      case OpSetValues: {  // K-546
        const uint32_t n = r.u32();
        for (uint32_t i = 0; i < n && r.ok; ++i) {
          const uint32_t id = r.u32();
          const double v = r.f64();
          if (r.ok && backend) backend->setParamNormalized(id, v);
        }
        w.u8(1);
        break;
      }
      case OpRestTail: {  // K-546
        w.i32(backend ? backend->restTail() : -1);
        break;
      }
      case OpParamText: {
        uint32_t id = r.u32();
        double v = r.f64();
        w.str(backend ? backend->paramText(id, v) : std::string());
        break;
      }
      case OpIdle: {
        setTypingKeysOn(r.u8() != 0);  // K-558: the keys its window copies for Gridline's typing keyboard
        if (backend) backend->idle();
        if (editor) editor->idle();
        // Dev check (J-66): GRIDLINE_SANDBOX_DEV_KEYS types Space into the interface once.
        if (editor && ++idles % 40 == 0 && (idles == 40 || embedded) && std::getenv("GRIDLINE_SANDBOX_DEV_KEYS")) sandboxDevKeys();
        if (editor) sandboxDevStats(idles);
        w.u8(editor && (embedded || sandboxWindowOpen()));
        {
          int fx = 0, fy = 0, fw = 0, fh = 0;
          const bool hasFrame = editor && sandboxWindowFrame(fx, fy, fw, fh);
          w.u8(hasFrame);
          for (int v : {fx, fy, fw, fh}) w.i32(v);
        }
        std::vector<HostEvent> evs;
        if (backend) backend->drainHostEvents(evs);
        w.u32(static_cast<uint32_t>(evs.size()));
        for (const auto& e : evs) {
          w.u8(static_cast<uint8_t>(e.kind));
          w.u32(e.id);
          w.f64(e.value);
          w.i32(e.flags);
        }
        std::vector<OutputValue> vals;
        OutputValue v;
        while (backend && backend->popOutputValue(v) && vals.size() < 4096) vals.push_back(v);
        w.u32(static_cast<uint32_t>(vals.size()));
        for (const auto& x : vals) {
          w.u32(x.id);
          w.f64(x.value);
        }
        std::vector<KeyEvent> keys;
        KeyEvent k;
        while (keys.size() < 256 && sandboxPopKey(k)) keys.push_back(k);
        w.u32(static_cast<uint32_t>(keys.size()));
        for (const auto& x : keys) {
          w.u8(static_cast<uint8_t>((x.down ? 1 : 0) | (x.repeat ? 2 : 0)));
          w.u32(x.code);
          w.u32(x.mods);
        }
        w.i32(askedW);
        w.i32(askedH);
        askedW = askedH = 0;
        break;
      }
      case OpSelectProgram: {
        int i = r.i32();
        std::lock_guard<std::mutex> g(lock);
        w.u8(backend && backend->selectProgram(i));
        break;
      }
      case OpOpenEditor: {
        bool ok = false;
        const int px = r.i32(), py = r.i32();
        if (backend && !editor) {
          native::installX11SafetyHandlers();
          editor = backend->createEditor();
          native::installX11SafetyHandlers();
          int ew = 640, eh = 420;
          if (editor && editor->size(ew, eh)) {
            void* parent = sandboxOpenWindow(title + "  \xC2\xB7  Gridline sandbox", ew, eh, editor->canResize(), px, py);
            editor->requestResize = [](int nw, int nh) {
              if (!editorSizeAllowed(nw, nh)) return false;  // K-506: no size, or a huge one, never reaches the window
              sandboxResizeWindow(editorSizeLimited(nw), editorSizeLimited(nh));
              return true;
            };
            ok = parent && editor->attach(parent);
            native::installX11SafetyHandlers();
            idles = 0;
          }
          if (!ok) {
            editor.reset();
            sandboxCloseWindow();
          }
        }
        w.u8(ok);
        break;
      }
      case OpSetOffline: {
        const bool off = r.u8();
        std::lock_guard<std::mutex> g(lock);
        w.u8(backend && backend->setOffline(off));
        break;
      }
      case OpSetRealtime: {
        wantRealtime.store(r.u8() ? 1 : 0, std::memory_order_relaxed);
        w.u8(1);
        break;
      }
      case OpSetBypass: {
        const bool on = r.u8();
        w.u8(backend && backend->setBypass(on));
        break;
      }
      case OpDiscoverPresets: {
        std::vector<PresetRef> ps = backend ? backend->discoverPresets() : std::vector<PresetRef>();
        w.u32(static_cast<uint32_t>(ps.size()));
        for (const auto& p : ps) {
          w.str(p.name);
          w.str(p.category);
          w.str(p.creator);
          w.str(p.location);
          w.str(p.key);
          w.u32(p.locationKind);
        }
        break;
      }
      case OpLoadPreset: {
        PresetRef p;
        p.location = r.str();
        p.key = r.str();
        p.locationKind = r.u32();
        std::lock_guard<std::mutex> g(lock);
        w.u8(backend && backend->loadPreset(p));
        break;
      }
      case OpEditorCreate: {
        bool ok = false;
        if (backend && !editor) {
          native::installX11SafetyHandlers();
          editor = backend->createEditor();
          native::installX11SafetyHandlers();
          ok = editor != nullptr;
          embedded = ok;
          idles = 0;
          askedW = askedH = 0;
        }
        w.u8(ok);
        w.u8(ok && editor->canResize());
        break;
      }
      case OpEditorAttach: {
        const uint64_t hi = r.u32(), lo = r.u32();
        const double scale = r.f64();
        bool ok = false;
        if (editor && embedded) {
          native::installX11SafetyHandlers();
          editor->requestResize = [this](int nw, int nh) {
            if (!editorSizeAllowed(nw, nh)) return false;  // K-506 (the host's window limits it too)
            askedW = editorSizeLimited(nw);
            askedH = editorSizeLimited(nh);
            return true;
          };
          if (scale > 0) editor->setContentScale(scale);
          ok = editor->attach(reinterpret_cast<void*>(static_cast<uintptr_t>((hi << 32) | lo)));
          native::installX11SafetyHandlers();
          if (!ok) {
            editor.reset();
            embedded = false;
          }
        }
        w.u8(ok);
        break;
      }
      case OpEditorSize: {
        int ew = 640, eh = 420;
        const bool ok = editor && editor->size(ew, eh);
        w.u8(ok);
        w.i32(ew);
        w.i32(eh);
        break;
      }
      case OpEditorConstrain: {
        int ew = r.i32(), eh = r.i32();
        if (editor) editor->constrain(ew, eh);
        w.i32(ew);
        w.i32(eh);
        break;
      }
      case OpEditorSetSize: {
        const int ew = r.i32(), eh = r.i32();
        if (editor) editor->setSize(ew, eh);
        w.u8(editor != nullptr);
        break;
      }
      case OpEditorHostKey: {
        const bool down = r.u8();
        const int usage = r.i32();
        const uint32_t ch = r.u32(), mods = r.u32();
        w.u8(editor && editor->hostKey(down, usage, ch, mods));
        break;
      }
      case OpCloseEditor:
        editor.reset();
        embedded = false;
        sandboxCloseWindow();
        w.u8(1);
        break;
      default:
        w.u8(0);
        break;
    }
    return w.b;
  }
};

}  // namespace

std::string bridge32Executable(const std::string& mainExe) {
  if (const std::string env = platform::getEnv("GRIDLINE_BRIDGE32_EXE"); !env.empty()) return env;
  if (mainExe.empty()) return {};
  const std::filesystem::path p = std::filesystem::u8path(mainExe);
  const bool hasWinExt = p.extension() == ".exe" || p.extension() == ".EXE";
#if defined(_WIN32)
  const char* name = "gridline-bridge32.exe";
  (void)hasWinExt;
#else
  const char* name = hasWinExt ? "gridline-bridge32.exe" : "gridline-bridge32";
#endif
  return (p.parent_path() / name).u8string();
}

std::string bridge32UnavailableError(const std::string& bridgePath, bool isMacOs) {
  if (isMacOs) return "32-bit plugins are not supported on macOS 10.15+";
  if (bridgePath.empty()) return "32-bit plugin requires gridline-bridge32.exe beside Gridline (bridge path could not be resolved)";
  return "32-bit plugin requires gridline-bridge32.exe beside Gridline (not found at \"" + bridgePath +
         "\"). Install or build Gridline with 32-bit bridge support.";
}

size_t sandboxSweepBlocks(const std::string& dir) {
#if defined(__linux__)
  size_t removed = 0;
  std::error_code ec;
  const std::string own = std::to_string(platform::processId());
  for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    if (name.compare(0, 5, "glsb.") != 0) continue;
    const size_t dot = name.find('.', 5);
    if (dot == std::string::npos) continue;
    const std::string pid = name.substr(5, dot - 5), serial = name.substr(dot + 1);
    const auto number = [](const std::string& t) { return !t.empty() && t.size() < 10 && t.find_first_not_of("0123456789") == std::string::npos; };
    if (!number(pid) || !number(serial) || pid[0] == '0') continue;
    struct stat st {};
    if (::lstat(it->path().c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != ::geteuid()) continue;
    // A minute old: a block is open in both processes by then and its name is no longer needed. (A process of another
    // container that shares this folder counts as gone here.)
    if (std::time(nullptr) - st.st_mtime < 60) continue;
    // Its process is gone, or it had the number this one has now (this one has made no block yet). Not allowed to ask: it runs.
    if (pid != own && !(::kill(static_cast<pid_t>(std::atoi(pid.c_str())), 0) != 0 && errno == ESRCH)) continue;
    if (::unlink(it->path().c_str()) == 0) ++removed;
  }
  return removed;
#else
  (void)dir;
  return 0;
#endif
}

std::unique_ptr<Backend> createSandboxBackend(const std::string& exe, const std::string& format, const std::string& entry,
                                              const std::string& uid, std::string* err, const std::string& name, bool blockNetwork) {
  if (exe.empty()) {
    if (err) *err = "no executable for the sandbox process";
    return nullptr;
  }
  return SandboxBackend::create(exe, format, entry, uid, err, name.empty() ? uid : name, blockNetwork);
}

int sandboxChildMain(const std::string& arg) {
  native::installX11SafetyHandlers();  // K-432: XInitThreads + non-fatal error handler before any plugin loads
  std::string shmName = arg;
#if defined(_WIN32)
  // "<block name>|<request pipe>|<reply pipe>|<wake pipe>|<parent pid>|<done event>" (see spawn()).
  std::vector<std::string> parts;
  for (size_t a = 0;;) {
    const size_t b = arg.find('|', a);
    parts.push_back(arg.substr(a, b == std::string::npos ? std::string::npos : b - a));
    if (b == std::string::npos) break;
    a = b + 1;
  }
  if (parts.size() < 4) return 4;
  shmName = parts[0];
  auto parseHandle = [](const std::string& s) -> std::intptr_t {
    return static_cast<std::intptr_t>(static_cast<uintptr_t>(std::stoull(s)));
  };
  const Chan rpc{parseHandle(parts[1]), parseHandle(parts[2])};
  const Chan wake{parseHandle(parts[3]), -1};
  const std::intptr_t doneEv = parts.size() >= 6 ? parseHandle(parts[5]) : -1;
#else
  ::signal(SIGPIPE, SIG_IGN);
  const Chan rpc{kRpcFd, kRpcFd};
  const Chan wake{kWakeFd, -1};
#endif
  ShmMap map;
  if (!map.open(shmName, sizeof(Shm))) return 4;
  // Another protocol version: refused before anything is made (K-546: nothing left behind, so the exit code
  // the host reads stays 5 also under a leak checker).
  if (const Shm* shm = static_cast<const Shm*>(map.mem); shm->magic != kShmMagic || shm->version != kShmVersion) return 5;
  auto* child = new Child;  // never destroyed: the process leaves with _exit
  child->shm = static_cast<Shm*>(map.mem);
  sandboxSetInUseFlag(&child->shm->editorInUse);  // 0.7.9 E3: publish live window in-use state lock-free
#if !defined(_WIN32)
  const int doneFd = ::fcntl(kDoneFd, F_GETFD) != -1 ? kDoneFd : -1;  // K-277
#else
  const std::intptr_t doneFd = doneEv;  // Windows: the "done" event
#endif
  (void)gl::threads::realtimeAllowed();  // reads the environment here, not on the audio thread
  std::thread audio([child, wake, doneFd]() { gl::threads::setName("gl-sandbox-aud");
    // K-546: the same float mode as Gridline's own DSP threads (FTZ + DAZ). Without it a plugin's decaying
    // tails (reverbs, filters) ran into denormal numbers here and cost 2-3x what the same plugin costs
    // inside Gridline.
    gl::flushDenormals();
    char buf[64];
    uint32_t last = 0;
    bool realtimeTried = false;  // K-473 S3: real-time scheduling is asked for once (it is not given back)
    for (;;) {
#if defined(_WIN32)
      DWORD got = 0;
      if (!ReadFile(handleOf(wake.r), buf, sizeof buf, &got, nullptr) || got == 0) platform::exitNow(0);  // parent gone
#else
      auto got = ::read(static_cast<int>(wake.r), buf, sizeof buf);
      if (got < 0 && errno == EINTR) continue;
      if (got <= 0) platform::exitNow(0);  // parent gone
#endif
      if (!realtimeTried && child->wantRealtime.load(std::memory_order_relaxed) == 1) {
        realtimeTried = true;
        (void)gl::threads::makeRealtime(0);
      }
      const uint32_t seq = child->shm->request.load(std::memory_order_acquire);
      if (seq == last) continue;
      last = seq;
      child->run();
      child->shm->done.store(seq, std::memory_order_release);
#if defined(_WIN32)
      if (doneFd != -1) SetEvent(handleOf(doneFd));  // wakes the parent waiting on it
#else
      if (doneFd >= 0) {  // K-277: wakes the parent (non-blocking: a full pipe means it is awake anyway)
        const char one = 1;
        (void)!::write(doneFd, &one, 1);
      }
#endif
    }
  });
  audio.detach();
  for (;;) {
    bool ready = false;
#if !defined(_WIN32)
    if (child->editor) {
      // The interface's window is open: wait inside the Cocoa run loop (its
      // timers and redraws run meanwhile, J-66), woken by the parent's calls.
      ready = sandboxWaitEvents(static_cast<int>(rpc.r), 0.05);
    } else
#endif
    {
#if defined(_WIN32)
      ready = waitReadable(rpc, 50);  // (the plugin's posted work is pumped below between waits)
#else
      // K-142: no interface open: nothing runs on this thread but the parent's calls, so it sleeps
      // until one comes (the parent leaving closes the socket, which wakes it to exit).
      ready = waitReadable(rpc, -1);
#endif
    }
    if (ready) {
      std::string msg;
      if (!recvMsg(rpc, msg, 10000)) platform::exitNow(0);
      if (!sendMsg(rpc, child->handle(msg))) platform::exitNow(0);
    }
    // K-267: Windows: the plugin's hidden windows, timers and posted work run on this thread, which
    // has no other message loop (Gridline's own interface thread dispatches them through SDL).
    platform::pumpThreadMessages(0.02);
    if (child->editor) {
      sandboxPumpEvents();
#if !defined(__APPLE__) && !defined(_WIN32)  // the timers and connections of VST3 interfaces on X11
      vst3::runLoop()->pump();
#endif
      if (child->backend) child->backend->idle();
      child->editor->idle();
      if (!child->embedded && !sandboxWindowOpen()) child->editor.reset();
    }
  }
}

#if !defined(__APPLE__)
bool sandboxWaitEvents(int fd, double seconds) {
#if defined(_WIN32)
  (void)fd;
  Sleep(static_cast<DWORD>(seconds * 1000.0));
  return false;
#else
  pollfd pf{fd, POLLIN, 0};
  return ::poll(&pf, 1, static_cast<int>(seconds * 1000.0)) > 0;
#endif
}
namespace {
std::deque<KeyEvent> gDevKeys;
}
bool sandboxPopKey(KeyEvent& e) {
  if (gDevKeys.empty()) return false;
  e = gDevKeys.front();
  gDevKeys.pop_front();
  return true;
}
// Tests: Z pressed in the interface, which keeps every key: Gridline gets it by the macOS rule (KeyForward.h, MacKeys).
void sandboxDevKeys() {
  static MacKeys keys;
  KeyEvent k;
  k.code = 6;
  if (keys.arriving(k.code, 0, false, typingKeysOn())) gDevKeys.push_back(k);
  k.down = false;
  if (keys.up(k.code)) gDevKeys.push_back(k);
}
void sandboxDevStats(int) {}
void* sandboxOpenWindow(const std::string&, int, int, bool, int, int) { return nullptr; }
bool sandboxWindowFrame(int&, int&, int&, int&) { return false; }
void sandboxResizeWindow(int, int) {}
bool sandboxWindowOpen() { return false; }
void sandboxCloseWindow() {}
void sandboxPumpEvents() {}
void sandboxSetInUseFlag(std::atomic<uint32_t>*) {}
bool sandboxWindowInUse() { return false; }
void* offscreenEditorParent(int, int) { return nullptr; }
void closeOffscreenEditorParent() {}
void pumpOffscreenEvents(double) {}
#endif

void sandboxTestSpinAlways(bool on) { gTestSpinAlways.store(on, std::memory_order_relaxed); }
uint64_t sandboxTestLooks() { return gLooks.load(std::memory_order_relaxed); }
uint64_t sandboxTestWatched() { return gWatched.load(std::memory_order_relaxed); }
int sandboxCoarseWaitMs() { return coarseWaitMs(); }
void sandboxTestMeasureWaits() { gTestMeasureWaits.store(true, std::memory_order_relaxed); }
void sandboxTestProcessors(int n) { gTestProcessors.store(n, std::memory_order_relaxed); }
void sandboxTestWaitForAnswers(bool on) { gTestWaitForAnswers.store(on, std::memory_order_relaxed); }

}  // namespace gl::host
