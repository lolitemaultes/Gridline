// Gridline: crash reports, the part common to every system: breadcrumbs, the session block, the
// report text, the watchdog thread, the sentinel process and the reports on disk.
//
// Everything named "signal context" below runs after a fatal fault: only async-signal-safe calls,
// no allocation, no locks, no stdio. See CrashPosix.cpp and CrashWin.cpp for the platform parts.
#include "Crash.h"
#include "RecordSpill.h"
#include "ThreadJoin.h"
#include "ThreadName.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <typeinfo>
#include "CrashInternal.h"
#include "GridlineVersion.h"
#include "Log.h"
#include "Platform.h"

namespace fs = std::filesystem;

namespace gl::crash {

namespace detail {

namespace {

std::atomic<SessionBlock*> gSession{nullptr};
std::atomic<int64_t> gBusyUntilMs{0};
std::atomic<bool> gInstalled{false};
std::atomic<RescueFn> gRescue{nullptr};
std::atomic<int> gAudioCrash{0};

char gReportDir[1024];
char gRecoveryDir[1024];
char gHome[512];
char gUser[128];
char gTerminate[480];
char gSessionId[48];

// The module tables: the crash path reads whichever is finished.
Module gModules[2][kMaxModules];
std::atomic<int> gModuleCount[2];
std::atomic<int> gModuleLive{0};

int64_t steadyMs() noexcept {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// FNV-1a; the id of a report comes from its kind, cause and stack.
struct Fnv {
  uint32_t h = 2166136261u;
  void add(const char* s) noexcept {
    for (; s && *s; ++s) h = (h ^ static_cast<uint8_t>(*s)) * 16777619u;
  }
  void add(uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i, v >>= 8) h = (h ^ static_cast<uint8_t>(v)) * 16777619u;
  }
};

void writeHexId(Writer& w, uint32_t v) noexcept {
  for (int i = 28; i >= 0; i -= 4) w.ch("0123456789ABCDEF"[(v >> i) & 15u]);
}

// Civil date of a unix time (days to y/m/d, Howard Hinnant's method): no localtime in signal context.
void utcParts(int64_t t, int& y, int& mo, int& d, int& h, int& mi, int& s) noexcept {
  const int64_t day = t >= 0 ? t / 86400 : (t - 86399) / 86400;
  const int64_t rem = t - day * 86400;
  h = static_cast<int>(rem / 3600);
  mi = static_cast<int>(rem % 3600 / 60);
  s = static_cast<int>(rem % 60);
  const int64_t z = day + 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const int64_t doe = z - era * 146097;
  const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const int64_t mp = (5 * doy + 2) / 153;
  d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  mo = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  y = static_cast<int>(yoe + era * 400 + (mo <= 2 ? 1 : 0));
}

void pad2(char*& p, int v) noexcept {
  *p++ = static_cast<char>('0' + (v / 10) % 10);
  *p++ = static_cast<char>('0' + v % 10);
}

void writeUtc(Writer& w, int64_t t) noexcept {
  int y, mo, d, h, mi, s;
  utcParts(t, y, mo, d, h, mi, s);
  char b[24];
  char* p = b;
  pad2(p, y / 100);
  pad2(p, y % 100);
  *p++ = '-';
  pad2(p, mo);
  *p++ = '-';
  pad2(p, d);
  *p++ = 'T';
  pad2(p, h);
  *p++ = ':';
  pad2(p, mi);
  *p++ = ':';
  pad2(p, s);
  *p++ = 'Z';
  *p = 0;
  w.str(b);
}

void writeCrumbs(const CrumbRing& r, Writer& w) noexcept {
  const uint64_t end = r.next.load(std::memory_order_acquire);
  const uint64_t begin = end > kCrumbs ? end - kCrumbs : 0;
  for (uint64_t n = begin; n < end; ++n) {
    const CrumbSlot& s = r.slots[n % kCrumbs];
    const uint64_t seq = s.seq.load(std::memory_order_acquire);
    if (seq != n + 1) continue;  // being written
    uint64_t words[7];
    for (int i = 0; i < 7; ++i) words[i] = s.text[i].load(std::memory_order_relaxed);
    char text[sizeof words + 1];
    std::memcpy(text, words, sizeof words);
    text[sizeof words] = 0;
    char clean[sizeof text];
    scrubText(text, clean, sizeof clean, gHome, gUser);
    const uint64_t ms = s.ms.load(std::memory_order_relaxed);
    w.str("  ").udec(ms / 1000).ch('.');
    const uint64_t frac = ms % 1000;
    w.ch(static_cast<char>('0' + frac / 100)).ch(static_cast<char>('0' + frac / 10 % 10)).ch(static_cast<char>('0' + frac % 10));
    w.str(" s ").str(clean);
    const uint64_t rep = s.repeat.load(std::memory_order_relaxed);
    if (rep) w.str(" (x").udec(rep + 1).ch(')');
    w.ch('\n');
  }
}

}  // namespace

SessionBlock* session() noexcept { return gSession.load(std::memory_order_relaxed); }
const char* reportDirC() noexcept { return gReportDir; }
const char* recoveryDirC() noexcept { return gRecoveryDir; }
const char* homeC() noexcept { return gHome; }
const char* userC() noexcept { return gUser; }
const char* terminateText() noexcept { return gTerminate; }
RescueFn rescueFn() noexcept { return gRescue.load(std::memory_order_relaxed); }
bool audioCrashWanted() noexcept { return gAudioCrash.load(std::memory_order_relaxed) != 0; }
char gProgramName[56] = "gridline-app";

void setTerminateText(const char* text) noexcept {
  scrubText(text, gTerminate, sizeof gTerminate, gHome, gUser);
}

void copyText(char* out, size_t cap, const char* in) noexcept {
  size_t n = 0;
  for (; in && *in && n + 1 < cap; ++in) out[n++] = *in;
  out[n] = 0;
}

void joinPath(char* out, size_t cap, const char* dir, const char* name) noexcept {
  size_t n = 0;
  for (; *dir && n + 2 < cap; ++dir) out[n++] = *dir;
#if defined(_WIN32)
  if (n + 1 < cap) out[n++] = '\\';
#else
  if (n + 1 < cap) out[n++] = '/';
#endif
  for (; *name && n + 1 < cap; ++name) out[n++] = *name;
  out[n] = 0;
}

const char* baseName(const char* path) noexcept {
  const char* b = path;
  for (const char* p = path; p && *p; ++p)
    if (*p == '/' || *p == '\\') b = p + 1;
  return b;
}

const Module* findModule(uintptr_t pc) noexcept {
  const int live = gModuleLive.load(std::memory_order_acquire);
  const int count = gModuleCount[live].load(std::memory_order_acquire);
  for (int i = 0; i < count; ++i) {
    const Module& m = gModules[live][i];
    if (pc >= m.execStart && pc < m.execEnd) return &m;
  }
  return nullptr;
}

// K-473: the plugin types of modules, a row per plugin module, in two tables beside the modules'.
constexpr int kPluginRows = 48;
constexpr int kRowTypes = 4;
struct PluginRow {
  char types[kRowTypes][96];
  int count;
};
PluginRow gPluginRows[2][kPluginRows];
int gPluginRowsNext = 0;  // rows used in the table being filled
std::mutex gBundleMu;
std::vector<std::pair<std::string, std::string>> gBundles;  // folder or file -> type

Module* beginModules() noexcept {
  gPluginRowsNext = 0;
  return gModules[1 - gModuleLive.load(std::memory_order_acquire)];
}

namespace {
bool samePathChar(char a, char b) {
#if defined(_WIN32)
  if (a == '\\') a = '/';
  if (b == '\\') b = '/';
  if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
  if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
#endif
  return a == b;
}
// `path` is `bundle` or lies inside it.
bool insideBundle(const char* path, const std::string& bundle) {
  if (bundle.empty()) return false;
  size_t i = 0;
  for (; i < bundle.size(); ++i)
    if (!path[i] || !samePathChar(path[i], bundle[i])) return false;
  return path[i] == 0 || path[i] == '/' || path[i] == '\\' || bundle.back() == '/' || bundle.back() == '\\';
}
}  // namespace

void tagModule(Module& m, const char* fullPath, bool isMain) {
  m.main = isMain ? 1 : 0;
  m.pluginRow = -1;
  if (isMain || !fullPath || !*fullPath) return;
  std::lock_guard<std::mutex> lk(gBundleMu);
  if (gBundles.empty() || gPluginRowsNext >= kPluginRows) return;
  PluginRow& row = gPluginRows[1 - gModuleLive.load(std::memory_order_acquire)][gPluginRowsNext];
  int n = 0;
  for (const auto& [bundle, type] : gBundles) {
    if (n >= kRowTypes || !insideBundle(fullPath, bundle)) continue;
    bool dup = false;
    for (int k = 0; k < n && !dup; ++k) dup = type == row.types[k];
    if (!dup) copyText(row.types[n++], sizeof row.types[0], type.c_str());
  }
  if (n == 0) return;
  row.count = n;
  m.pluginRow = static_cast<int16_t>(gPluginRowsNext++);
}

const char* pluginRowType(int row, int k) noexcept {
  if (row < 0 || row >= kPluginRows || k < 0 || k >= kRowTypes) return "";
  const PluginRow& r = gPluginRows[gModuleLive.load(std::memory_order_acquire)][row];
  return k < r.count ? r.types[k] : "";
}

// ---- K-473: which plugin each thread is calling ----
namespace {
constexpr int kPluginSlots = 32;
constexpr int kPluginDepth = 3;
struct PluginEntry {
  std::atomic<uint32_t> what;  // 0 while written
  uint32_t ara;
  char type[96];
  char name[56];
};
struct PluginSlot {
  std::atomic<uint64_t> owner;  // thread key, 0 free
  std::atomic<uint32_t> depth;
  PluginEntry e[kPluginDepth];
};
PluginSlot gPluginSlots[kPluginSlots];

void copyLine(char* out, size_t cap, const char* in) noexcept {
  size_t n = 0;
  for (; in && *in && n + 1 < cap; ++in) out[n++] = static_cast<unsigned char>(*in) < 0x20 ? ' ' : *in;
  out[n] = 0;
}
}  // namespace

size_t formatPluginLine(uint64_t key, char* out, size_t cap) noexcept {
  if (cap == 0) return 0;
  out[0] = 0;
  if (key == 0) return 0;
  for (const PluginSlot& s : gPluginSlots) {
    if (s.owner.load(std::memory_order_acquire) != key) continue;
    const uint32_t depth = s.depth.load(std::memory_order_acquire);
    for (int d = static_cast<int>(depth < kPluginDepth ? depth : kPluginDepth) - 1; d >= 0; --d) {
      const PluginEntry& e = s.e[d];
      const uint32_t what = e.what.load(std::memory_order_acquire);
      if (what == 0) continue;
      size_t n = 0;
      auto put = [&](const char* t) {
        for (; t && *t && n + 1 < cap; ++t) out[n++] = *t;
      };
      char type[sizeof e.type], name[sizeof e.name];
      copyLine(type, sizeof type, e.type);
      copyLine(name, sizeof name, e.name);
      put("plugin: ");
      put(type);
      put(" (");
      put(name);
      put(") during ");
      put(pluginCallWord(static_cast<PluginCall>(what)));
      if (e.ara) put(" ara");
      put("\n");
      out[n] = 0;
      return n;
    }
    return 0;
  }
  return 0;
}

void endModules(int count) noexcept {
  const int next = 1 - gModuleLive.load(std::memory_order_acquire);
  gModuleCount[next].store(count, std::memory_order_release);
  gModuleLive.store(next, std::memory_order_release);
}

void reportFileName(const char* kind, int64_t t, int64_t pid, char* name, size_t cap) noexcept {
  int y, mo, d, h, mi, s;
  utcParts(t, y, mo, d, h, mi, s);
  char stamp[32];
  char* p = stamp;
  pad2(p, y / 100);
  pad2(p, y % 100);
  pad2(p, mo);
  pad2(p, d);
  *p++ = '-';
  pad2(p, h);
  pad2(p, mi);
  pad2(p, s);
  *p = 0;
  char num[24];
  int k = 0;
  uint64_t v = static_cast<uint64_t>(pid);
  char rev[24];
  do {
    rev[k++] = static_cast<char>('0' + v % 10);
    v /= 10;
  } while (v);
  int m = 0;
  while (k) num[m++] = rev[--k];
  num[m] = 0;
  size_t n = 0;
  auto put = [&](const char* t2) {
    for (; *t2 && n + 1 < cap; ++t2) name[n++] = *t2;
  };
  put(kind);
  put("-");
  put(stamp);
  put("-");
  put(num);
  put(".txt");
  name[n] = 0;
}

// The code, signal context. Its lines are "key: value"; tools/crash_symbolize.py reads them.
void writeReportFor(const SessionBlock* s, const CrumbRing& r, const ReportInfo& info, Writer& w) noexcept {
  Fnv fnv;
  fnv.add(info.kind);
  fnv.add(info.cause);
  fnv.add(info.where);
  for (int i = 0, used = 0; i < info.frames && used < 12; ++i) {
    if (info.scanned[i]) continue;
    const Module* m = findModule(info.pcs[i]);
    fnv.add(m ? m->name : "?");
    fnv.add(static_cast<uint64_t>(m ? info.pcs[i] - m->base : 0));
    ++used;
  }
  w.str("GRIDLINE CRASH CODE 1\nid: GL-");
  writeHexId(w, fnv.h);
  w.str("\nkind: ").str(info.kind).ch('\n');
  if (info.cause) {
    w.str("cause: ").str(info.cause);
    if (info.number) w.str(" (").dec(info.number).ch(')');
    if (info.code) w.str(" code ").dec(info.code);
    if (info.hasAddress) w.str(" address ").hex(info.address);
    w.ch('\n');
  }
  if (info.note) w.str("note: ").str(info.note).ch('\n');
  if (info.where) w.str("doing: ").str(info.where).ch('\n');
  if (info.typeName) w.str("type: ").str(info.typeName).ch('\n');
  if (info.message && *info.message) w.str("message: ").str(info.message).ch('\n');
  if (info.thread) w.str("thread: ").str(info.thread).ch('\n');
  if (info.inside && *info.inside) {
    w.str(info.inside);
  }
  // K-473: the plugin this thread was calling, and the plugin whose module the stack starts in (the
  // first frame in a plugin's module, unless Gridline's own code comes first).
  if (info.ui && *info.ui) w.str(info.ui);  // #37: the interface element in play (not in the id)
  if (info.plugin && *info.plugin) w.str(info.plugin);
  for (int i = 0; i < info.frames; ++i) {
    if (info.scanned[i]) continue;
    const Module* m = findModule(info.pcs[i]);
    if (!m) continue;
    if (m->main) break;
    if (m->pluginRow < 0) continue;
    for (int k = 0;; ++k) {
      const char* t = pluginRowType(m->pluginRow, k);
      if (!*t) break;
      w.str("plugin module: ").str(t).str(" (").str(m->name).str(")\n");
    }
    break;
  }
  const int64_t now = plat::unixTime();
  w.str("time: ");
  writeUtc(w, now);
  w.ch('\n');
  if (s) {
    w.str("uptime: ").dec(now - s->startUnix).str(" s\n");
    w.str("session: ").str(s->sessionName).ch('\n');
    w.str("version: ").str(s->version).ch('\n');
    w.str("build: ").str(s->build).ch('\n');
    w.str("arch: ").str(s->arch).ch('\n');
    w.str("os: ").str(s->os).ch('\n');
    w.str("gpu: ").str(s->gpu[0] ? s->gpu : "not known yet").ch('\n');
    w.str("unsaved work: ").str(s->unsaved.load(std::memory_order_relaxed) ? "yes" : "no").ch('\n');
    // K-495: the long work under way, and the memory (a killed process says nothing else).
    const uint32_t serial = s->stageSerial.load(std::memory_order_acquire);
    const Stage st = static_cast<Stage>(s->stage.load(std::memory_order_relaxed));
    if (st != Stage::None) {
      w.str("stage: ").str(stageWord(st)).ch('\n');
      if (!(serial & 1u) && s->stageFile[0]) {
        char file[sizeof s->stageFile];
        copyText(file, sizeof file, s->stageFile);
        w.str("stage file: ").str(file).ch('\n');
      }
      const uint64_t ms = s->stageAudioMs.load(std::memory_order_relaxed);
      if (ms) w.str("stage audio: ").udec(ms / 1000).ch('.').udec(ms / 100 % 10).str(" s\n");
      const int64_t since = s->stageSince.load(std::memory_order_relaxed);
      if (since > 0) {
        // A killed session's end is not known: the watchdog's last look is the nearest sign of life.
        const int64_t seen = s->memorySeenUnix.load(std::memory_order_relaxed);
        const int64_t end = info.kind && std::strcmp(info.kind, "ended") == 0 ? (seen > 0 ? seen : since) : now;
        w.str("stage for: ").dec(end > since ? end - since : 0).str(" s\n");
      }
    }
    const uint64_t peak = s->peakRssKb.load(std::memory_order_relaxed);
    if (peak) w.str("memory peak: ").udec(peak / 1024).str(" MB\n");
    const uint64_t total = s->totalRamKb.load(std::memory_order_relaxed);
    if (total) w.str("memory total: ").udec(total / 1024).str(" MB\n");
    const uint64_t avail = s->availableKb.load(std::memory_order_relaxed);
    if (avail) w.str("memory free at last look: ").udec((avail - 1) / 1024).str(" MB\n");
  }
  if (info.kernel) w.str("kernel log: ").str(info.kernel).ch('\n');
  w.str("stack:\n");
  for (int i = 0; i < info.frames; ++i) {
    const Module* m = findModule(info.pcs[i]);
    w.str("  ").dec(i).ch(' ');
    if (m) w.str(m->name).ch('+').hex(info.pcs[i] - m->base);
    else w.str("unknown ").hex(info.pcs[i]);
    if (info.scanned[i]) w.str(" ?");
    w.ch('\n');
  }
  if (info.frames == 0) w.str("  (not available)\n");
  w.str("modules:\n");
  for (int i = 0; i < info.frames; ++i) {
    const Module* m = findModule(info.pcs[i]);
    if (!m) continue;
    bool seen = false;
    for (int j = 0; j < i && !seen; ++j) seen = findModule(info.pcs[j]) == m;
    if (seen) continue;
    w.str("  ").str(m->name).str(" id ");
    for (uint32_t b = 0; b < m->idLen; ++b) w.ch("0123456789abcdef"[m->idBytes[b] >> 4]).ch("0123456789abcdef"[m->idBytes[b] & 15]);
    if (m->idLen == 0) w.ch('-');
    w.ch('\n');
  }
  w.str("recent actions:\n");
  writeCrumbs(r, w);
  w.str("END GRIDLINE CRASH CODE\n");
}

void writeReport(const ReportInfo& info, Writer& w) noexcept {
  SessionBlock* s = session();
  writeReportFor(s, s ? s->crumbs : crumbRing(), info, w);
}

bool writeReportToDisk(const ReportInfo& info, char* nameOut, size_t nameCap) noexcept {
  char name[128], tmp[1200], final[1200];
  reportFileName(info.kind, plat::unixTime(), plat::currentPid(), name, sizeof name);
  // Failures in the same second keep their own files (exceptions: the app goes on after them).
  static std::atomic<unsigned> sequence{0};
  if (std::strcmp(info.kind, "exception") == 0) {
    const unsigned k = sequence.fetch_add(1);
    const size_t len = std::strlen(name);
    if (k > 0 && len > 4 && len + 8 < sizeof name) {
      char* p = name + len - 4;
      *p++ = '-';
      *p++ = static_cast<char>('a' + (k / 676) % 26);
      *p++ = static_cast<char>('a' + (k / 26) % 26);
      *p++ = static_cast<char>('a' + k % 26);
      copyText(p, 5, ".txt");
    }
  }
  joinPath(final, sizeof final, gReportDir, name);
  joinPath(tmp, sizeof tmp, gReportDir, ".writing");
  // Two reports in the same second (an exception on top of an exception) share nothing but the name.
  const bool ok = plat::writeFileAtomic(tmp, final, info);
  if (nameOut) copyText(nameOut, nameCap, name);
  return ok;
}

void rescuePaths(char* tmp, size_t tmpCap, char* final, size_t finalCap, char* mark, size_t markCap) noexcept {
  char n[96];
  size_t k = 0;
  auto put = [&](const char* t) {
    for (; *t && k + 1 < sizeof n; ++t) n[k++] = *t;
    n[k] = 0;
  };
  put(gSessionId);
  put(".rescue.tmp.gridline");
  joinPath(tmp, tmpCap, gRecoveryDir, n);
  k = 0;
  put(gSessionId);
  put(".gridline");  // K-121: the new name (copies an earlier version left as .gridline.json still open)
  joinPath(final, finalCap, gRecoveryDir, n);
  k = 0;
  put(gSessionId);
  put(".rescued");
  joinPath(mark, markCap, gRecoveryDir, n);
}

}  // namespace detail

using namespace detail;

// ---- scrubbing: no allocation ----
namespace {

bool pathChar(char c) { return c != 0 && c != '"' && c != '\'' && c != ':' && c != ',' && c != ';' && c != ')' && c != '(' && c != '\n' && c != '\r' && c != '\t' && c != '<' && c != '>'; }

bool startsPath(const char* p, const char* begin) {
  const bool boundary = p == begin || p[-1] == ' ' || p[-1] == '"' || p[-1] == '\'' || p[-1] == '(' || p[-1] == '=' || p[-1] == ':' || p[-1] == '\t' || p[-1] == '\n';
  if (!boundary) return false;
  if (p[0] == '/' && p[1] && p[1] != ' ') return true;                                   // /home/me
  if (p[0] == '~' && (p[1] == '/' || p[1] == '\\')) return true;                         // ~/x
  if (p[0] == '\\' && p[1] == '\\') return true;                                         // \\server\share
  if (((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':' && (p[2] == '/' || p[2] == '\\')) return true;  // C:\x
  if (std::strncmp(p, "file://", 7) == 0) return true;
  return false;
}

// A word after a space still belongs to a path when it holds a folder separator or looks like a file name.
bool wordContinuesPath(const char* p) {
  bool sep = false, dot = false;
  for (; *p && *p != ' ' && pathChar(*p); ++p) {
    if (*p == '/' || *p == '\\') sep = true;
    if (*p == '.' && p[1] && p[1] != ' ') dot = true;
  }
  return sep || dot;
}

bool ieq(char a, char b) {
  if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
  if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
  return a == b;
}

size_t matchAt(const char* p, const char* word) {
  if (!word || !*word) return 0;
  size_t n = 0;
  for (; word[n]; ++n)
    if (!p[n] || !ieq(p[n], word[n])) return 0;
  return n;
}

}  // namespace

void scrubText(const char* in, char* out, size_t cap, const char* homeDir, const char* userName) noexcept {
  if (cap == 0) return;
  size_t n = 0;
  auto put = [&](const char* t) {
    for (; *t && n + 1 < cap; ++t) out[n++] = *t;
  };
  const char* begin = in;
  const bool usableUser = userName && std::strlen(userName) >= 3;
  for (const char* p = in; p && *p && n + 1 < cap;) {
    if (startsPath(p, begin)) {
      const char quote = p > begin && (p[-1] == '"' || p[-1] == '\'') ? p[-1] : 0;
      if (std::strncmp(p, "file://", 7) == 0) p += 7;
      else if (p[1] == ':') p += 2;  // C:
      while (*p) {
        if (quote ? *p == quote : !pathChar(*p)) break;
        if (!quote && *p == ' ' && !wordContinuesPath(p + 1)) break;
        ++p;
      }
      put("<path>");
      continue;
    }
    if (const size_t k = matchAt(p, homeDir)) {
      put("<path>");
      p += k;
      continue;
    }
    if (usableUser) {
      if (const size_t k = matchAt(p, userName)) {
        put("<user>");
        p += k;
        continue;
      }
    }
    if (static_cast<unsigned char>(*p) < 0x20 && *p != ' ') {
      out[n++] = ' ';  // one line per field
      ++p;
      continue;
    }
    out[n++] = *p++;
  }
  out[n] = 0;
}

// ---- heartbeat and friends ----
void uiHeartbeat() noexcept {
  if (SessionBlock* s = session()) s->heartbeat.fetch_add(1, std::memory_order_relaxed);
}
void armWatchdog() noexcept {
  if (SessionBlock* s = session()) s->armed.store(1, std::memory_order_relaxed);
}
void noteAudioThread() noexcept { plat::noteAudioThread(); }
void setRescue(RescueFn fn) noexcept { gRescue.store(fn, std::memory_order_relaxed); }
void setUnsavedWork(bool unsaved) noexcept {
  if (SessionBlock* s = session()) s->unsaved.store(unsaved ? 1 : 0, std::memory_order_relaxed);
}
// ---- K-495: the long work under way and the session's memory ----
namespace {
uint64_t peakRssKbNow() noexcept { return static_cast<uint64_t>(platform::peakRssMb() * 1024.0); }
void notePeak(SessionBlock* s, uint64_t kb) noexcept {
  uint64_t old = s->peakRssKb.load(std::memory_order_relaxed);
  while (kb > old && !s->peakRssKb.compare_exchange_weak(old, kb, std::memory_order_relaxed)) {
  }
}
// The watchdog, every two seconds: the peak, how much the computer still has free, when it looked.
void noteMemory(SessionBlock* s) noexcept {
  notePeak(s, peakRssKbNow());
  const uint64_t avail = platform::availableMemoryBytes();
  s->availableKb.store(avail ? avail / 1024 + 1 : 0, std::memory_order_relaxed);
  s->memorySeenUnix.store(plat::unixTime(), std::memory_order_relaxed);
}
std::mutex gKernelLogMu;
std::string gKernelLogPath;  // tests
std::atomic<uint32_t> gKillAtStage{0};  // tests (killAtStageForTest)
}  // namespace

const char* stageWord(Stage s) noexcept {
  switch (s) {
    case Stage::ExportRender: return "export-render";
    case Stage::ExportWrite: return "export-write";
    default: return "";
  }
}
Stage stageFromWord(const std::string& word) {
  for (Stage s : {Stage::ExportRender, Stage::ExportWrite})
    if (word == stageWord(s)) return s;
  return Stage::None;
}

void setStage(Stage st, const char* file, double audioSeconds) noexcept {
  SessionBlock* s = session();
  if (!s) return;
  s->stageSerial.fetch_add(1, std::memory_order_acq_rel);  // odd: being written
  copyText(s->stageFile, sizeof s->stageFile, file ? baseName(file) : "");
  s->stageAudioMs.store(audioSeconds > 0 ? static_cast<uint64_t>(audioSeconds * 1000.0 + 0.5) : 0, std::memory_order_relaxed);
  s->stageSince.store(st == Stage::None ? 0 : plat::unixTime(), std::memory_order_relaxed);
  s->stage.store(static_cast<uint32_t>(st), std::memory_order_relaxed);
  s->stageSerial.fetch_add(1, std::memory_order_acq_rel);
  notePeak(s, peakRssKbNow());  // the memory a stage starts or ends with
  if (st != Stage::None) crumb("stage", stageWord(st));
  if (st != Stage::None && gKillAtStage.load(std::memory_order_relaxed) == static_cast<uint32_t>(st)) plat::forceCrash("kill");
}
Stage stageNow() noexcept {
  const SessionBlock* s = session();
  return s ? static_cast<Stage>(s->stage.load(std::memory_order_relaxed)) : Stage::None;
}

StageScope::StageScope(Stage st, const char* file, double audioSeconds) noexcept {
  if (const SessionBlock* s = session()) {
    previous_ = static_cast<Stage>(s->stage.load(std::memory_order_relaxed));
    copyText(file_, sizeof file_, s->stageFile);
    seconds_ = static_cast<double>(s->stageAudioMs.load(std::memory_order_relaxed)) / 1000.0;
  }
  setStage(st, file, audioSeconds);
}
StageScope::~StageScope() { setStage(previous_, file_, seconds_); }

void setKernelLogForTest(const std::string& path) {
  std::lock_guard<std::mutex> lk(gKernelLogMu);
  gKernelLogPath = path;
}

bool installed() { return gInstalled.load(); }
std::string sessionId() { return gSessionId; }
bool audioCrashRequested() noexcept { return audioCrashWanted(); }

namespace {
std::atomic<uint64_t> gBusyStarted{0};
std::atomic<int> gBusyAlive{0};
}  // namespace
uint64_t busyScopesStarted() noexcept { return gBusyStarted.load(std::memory_order_relaxed); }
bool busyNow() noexcept { return gBusyAlive.load(std::memory_order_relaxed) > 0; }

// ---- InsideScope: what the UI thread is inside ----
namespace {
struct InsideSlot {
  std::atomic<int64_t> since{0};  // steady ms; 0 while the slot is written
  char what[48];
  char detail[72];
};
constexpr int kInsideSlots = 6;
InsideSlot gInside[kInsideSlots];
std::atomic<int> gInsideDepth{0};  // scopes alive (deeper ones than kInsideSlots are not kept)

void copyShort(char* out, size_t cap, const char* in) noexcept {
  size_t n = 0;
  for (; in && in[n] && n + 1 < cap; ++n) {
    out[n] = in[n];
  }
  out[n] = 0;
}

// "inside: <what> <detail> (<seconds> s)" lines, outermost first.
size_t formatInside(char* out, size_t cap) noexcept {
  size_t n = 0;
  auto put = [&](const char* t) {
    for (; t && *t && n + 1 < cap; ++t) {
      out[n++] = *t;
    }
  };
  const int depth = std::min(gInsideDepth.load(std::memory_order_acquire), kInsideSlots);
  const int64_t now = steadyMs();
  for (int i = 0; i < depth; ++i) {
    const int64_t since = gInside[i].since.load(std::memory_order_acquire);
    if (since == 0) {
      continue;
    }
    put("inside: ");
    put(gInside[i].what);
    if (gInside[i].detail[0]) {
      put(" ");
      put(gInside[i].detail);
    }
    char t[40];
    std::snprintf(t, sizeof t, " (%lld s)\n", static_cast<long long>((now - since) / 1000));
    put(t);
  }
  out[n] = 0;
  return n;
}
char gInsideText[kInsideSlots * 160];  // the watchdog's copy for a report
}  // namespace

InsideScope::InsideScope(const char* what, const char* detail) noexcept {
  if (std::strcmp(plat::threadRole(), "ui") != 0) {
    return;
  }
  const int d = gInsideDepth.fetch_add(1, std::memory_order_acq_rel);
  slot_ = d;
  if (d >= kInsideSlots) {
    return;
  }
  InsideSlot& s = gInside[d];
  s.since.store(0, std::memory_order_release);
  copyShort(s.what, sizeof s.what, what);
  copyShort(s.detail, sizeof s.detail, detail);
  s.since.store(std::max<int64_t>(1, steadyMs()), std::memory_order_release);
}
InsideScope::~InsideScope() {
  if (slot_ < 0) {
    return;
  }
  if (slot_ < kInsideSlots) {
    gInside[slot_].since.store(0, std::memory_order_release);
  }
  gInsideDepth.fetch_sub(1, std::memory_order_acq_rel);
}
// ---- #37 (K-482): the interface element in play, by GSF path ----
namespace {
struct UiSlot {
  std::atomic<uint32_t> seq{0};  // odd while the UI thread writes the path
  std::atomic<int64_t> at{0};    // steady ms it was set (the last pressed one's age)
  char path[200];
};
constexpr int kUiRoles = 4;
constexpr const char* kUiWords[kUiRoles] = {"window", "held", "last pressed", "drawing"};
UiSlot gUi[kUiRoles];
char gUiText[kUiRoles * 240];  // the watchdog's and the recoverable report's copy
}  // namespace

void setUiPath(UiRole role, const char* path) noexcept {
  const int r = static_cast<int>(role);
  if (r < 0 || r >= kUiRoles || !onUiThread()) return;
  UiSlot& s = gUi[r];
  const char* in = path ? path : "";
  if (std::strncmp(s.path, in, sizeof s.path - 1) == 0) return;  // (unchanged: the common case, a compare)
  s.seq.fetch_add(1, std::memory_order_acq_rel);
  copyShort(s.path, sizeof s.path, in);
  s.at.store(steadyMs(), std::memory_order_relaxed);
  s.seq.fetch_add(1, std::memory_order_acq_rel);
}

size_t detail::formatUi(char* out, size_t cap) noexcept {
  size_t n = 0;
  auto put = [&](const char* t) {
    for (; t && *t && n + 1 < cap; ++t) out[n++] = *t;
  };
  const int64_t now = steadyMs();
  for (int r = 0; r < kUiRoles; ++r) {
    const UiSlot& s = gUi[r];
    const uint32_t q = s.seq.load(std::memory_order_acquire);
    if (!s.path[0]) continue;
    put("ui ");
    put(kUiWords[r]);
    put(": ");
    char copy[sizeof s.path];
    copyShort(copy, sizeof copy, s.path);
    put(q & 1u || s.seq.load(std::memory_order_acquire) != q ? "(being written)" : copy);
    if (static_cast<UiRole>(r) == UiRole::LastPressed) {
      char t[40];
      std::snprintf(t, sizeof t, " (%lld s ago)", static_cast<long long>((now - s.at.load(std::memory_order_relaxed)) / 1000));
      put(t);
    }
    put("\n");
  }
  out[n] = 0;
  return n;
}

std::string uiPath(UiRole role) {
  const int r = static_cast<int>(role);
  return r < 0 || r >= kUiRoles ? std::string() : std::string(gUi[r].path);
}

std::string uiNow() {
  char buf[kUiRoles * 240];
  formatUi(buf, sizeof buf);
  return buf;
}

// ---- K-473: PluginScope ----
namespace {
constexpr const char* kCallWords[] = {"",      "load",    "process", "set-state", "get-state", "editor-open",
                                      "editor-idle", "frame", "param", "program", "preset", "close"};
std::atomic<uint64_t> gUiKey{0};
char gPluginText[256];  // the watchdog's copy for a freeze report
}  // namespace

const char* pluginCallWord(PluginCall c) noexcept {
  const auto i = static_cast<uint32_t>(c);
  return i < sizeof kCallWords / sizeof kCallWords[0] ? kCallWords[i] : "";
}

PluginCall pluginCallFromWord(const std::string& word) {
  for (uint32_t i = 1; i < sizeof kCallWords / sizeof kCallWords[0]; ++i)
    if (word == kCallWords[i]) return static_cast<PluginCall>(i);
  return PluginCall::None;
}

PluginScope::PluginScope(const char* type, const char* name, PluginCall what, bool ara) noexcept {
  if (!type || !*type || what == PluginCall::None) return;
  const uint64_t me = plat::threadKey();
  int s = -1;
  for (int i = 0; i < kPluginSlots && s < 0; ++i)
    if (gPluginSlots[i].owner.load(std::memory_order_relaxed) == me) s = i;
  for (int i = 0; i < kPluginSlots && s < 0; ++i) {
    uint64_t free = 0;
    if (gPluginSlots[i].owner.compare_exchange_strong(free, me, std::memory_order_acq_rel)) s = i;
  }
  if (s < 0) return;  // more threads inside plugins than slots: this one is not recorded
  slot_ = s;
  PluginSlot& p = gPluginSlots[s];
  const uint32_t d = p.depth.load(std::memory_order_relaxed);
  p.depth.store(d + 1, std::memory_order_release);
  if (d >= static_cast<uint32_t>(kPluginDepth)) return;
  PluginEntry& e = p.e[d];
  e.what.store(0, std::memory_order_relaxed);
  std::atomic_signal_fence(std::memory_order_seq_cst);
  copyText(e.type, sizeof e.type, type);
  copyText(e.name, sizeof e.name, name ? name : "");
  e.ara = ara ? 1 : 0;
  std::atomic_signal_fence(std::memory_order_seq_cst);
  e.what.store(static_cast<uint32_t>(what), std::memory_order_release);
}

PluginScope::~PluginScope() {
  if (slot_ < 0) return;
  PluginSlot& p = gPluginSlots[slot_];
  const uint32_t d = p.depth.load(std::memory_order_relaxed) - 1;
  if (d < static_cast<uint32_t>(kPluginDepth)) p.e[d].what.store(0, std::memory_order_release);
  p.depth.store(d, std::memory_order_release);
  if (d == 0) p.owner.store(0, std::memory_order_release);
}

std::string pluginNow() {
  char buf[256];
  formatPluginLine(plat::threadKey(), buf, sizeof buf);
  return buf;
}

void notePluginBundle(const std::string& bundle, const std::string& type) {
  if (bundle.empty() || type.empty()) return;
  std::error_code ec;
  const fs::path raw = fs::u8path(bundle);
  if (!raw.is_absolute()) return;  // (an AU's key, not a place on disk)
  std::vector<std::string> forms = {raw.u8string()};
  const fs::path canon = fs::weakly_canonical(raw, ec);
  if (!ec && canon.u8string() != forms[0]) forms.push_back(canon.u8string());
  bool added = false;
  {
    std::lock_guard<std::mutex> lk(gBundleMu);
    for (const std::string& f : forms) {
      const std::pair<std::string, std::string> entry{f, type};
      if (std::find(gBundles.begin(), gBundles.end(), entry) == gBundles.end()) {
        gBundles.push_back(entry);
        added = true;
      }
    }
  }
  if (added) modulesChanged();  // tagged from the next look at the modules on
}

PluginBlame readPluginBlame(const std::string& text) {
  PluginBlame b;
  std::istringstream in(text);
  std::string line;
  bool moduleDone = false;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.rfind("plugin: ", 0) == 0 && b.type.empty()) {
      std::string rest = line.substr(8);
      const size_t during = rest.rfind(") during ");
      const size_t open = rest.find(" (");
      if (during == std::string::npos || open == std::string::npos || open > during) continue;
      std::string what = rest.substr(during + 9);
      if (what.size() > 4 && what.compare(what.size() - 4, 4, " ara") == 0) {
        b.ara = true;
        what.resize(what.size() - 4);
      }
      b.type = rest.substr(0, open);
      b.name = rest.substr(open + 2, during - open - 2);
      b.what = pluginCallFromWord(what);
    } else if (line.rfind("plugin module: ", 0) == 0 && !moduleDone) {
      const std::string rest = line.substr(15);
      const size_t open = rest.rfind(" (");
      if (open == std::string::npos || rest.back() != ')') continue;
      const std::string module = rest.substr(open + 2, rest.size() - open - 3);
      if (!b.module.empty() && module != b.module) {
        moduleDone = true;
        continue;
      }
      b.module = module;
      b.moduleTypes.push_back(rest.substr(0, open));
    } else if (line == "stack:") {
      break;
    }
  }
  return b;
}

bool onUiThread() noexcept { return std::strcmp(plat::threadRole(), "ui") == 0; }
std::string insideNow() {
  char buf[kInsideSlots * 160];
  formatInside(buf, sizeof buf);
  return buf;
}

BusyScope::BusyScope(const char* what, int maxSeconds) noexcept {
  gBusyStarted.fetch_add(1, std::memory_order_relaxed);
  gBusyAlive.fetch_add(1, std::memory_order_relaxed);
  previous_ = gBusyUntilMs.load(std::memory_order_relaxed);
  gBusyUntilMs.store(steadyMs() + int64_t{maxSeconds} * 1000, std::memory_order_relaxed);
  if (what) crumb("busy", what);
}
BusyScope::~BusyScope() {
  gBusyUntilMs.store(previous_, std::memory_order_relaxed);
  gBusyAlive.fetch_sub(1, std::memory_order_relaxed);
  uiHeartbeat();  // the time spent counts from now
}

std::string reportsDir(const std::string& configDir) { return (fs::u8path(configDir) / "crash-reports").u8string(); }
std::string recoveryDir(const std::string& configDir) { return (fs::u8path(configDir) / "recovery").u8string(); }
std::string sessionFileOf(const std::string& configDir, const std::string& sid) {
  return (fs::u8path(reportsDir(configDir)) / ("session-" + sid + ".bin")).u8string();
}

// ---- the watchdog thread ----
namespace {

std::atomic_flag gRefreshing = ATOMIC_FLAG_INIT;
void refreshModulesNow() {
  if (gRefreshing.test_and_set()) return;
  plat::refreshModules();
  gRefreshing.clear();
}

struct Watchdog {
  std::thread thread;
  std::mutex mu;
  std::condition_variable cv;
  bool stop = false;
  ~Watchdog() {
    {
      std::lock_guard<std::mutex> lk(mu);
      stop = true;
    }
    cv.notify_all();
    gl::threads::safeJoin(thread);
  }
};
Watchdog* gWatchdog = nullptr;
int gFrozenAfterMs = 30000;
std::string gFreezeReport;  // watchdog thread, until it was joined

std::string readFile(const std::string& path) {
  std::ifstream f(fs::u8path(path), std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

void watchdogLoop(Watchdog* w) {
  gl::threads::setName("gl-watchdog");
  FreezeDetector det(gFrozenAfterMs);
  int64_t snoozeUntil = 0;
  std::string& freezeReport = gFreezeReport;
  unsigned tick = 0;
  SessionBlock* s = session();
  for (;;) {
    {
      std::unique_lock<std::mutex> lk(w->mu);
      if (w->cv.wait_for(lk, std::chrono::milliseconds(500), [w] { return w->stop; })) return;
    }
    gl::threads::woke();  // K-142: CPU report
    if ((++tick & 3u) == 0) {
      refreshModulesNow();  // plugins come and go; the crash path cannot ask
      noteMemory(s);        // K-495: a session killed for want of memory says how much it had
    }
    if (s->rescueRequest.exchange(0)) {
      plat::rescueNow();
      s->rescueDone.store(1);
    }
    const int64_t now = steadyMs();
    if (s->snooze.exchange(0)) {
      snoozeUntil = now + 120000;  // two more minutes before asking again
      det.rearm(now);
      if (!freezeReport.empty()) {
        std::error_code ec;
        fs::remove(fs::u8path(freezeReport), ec);
        freezeReport.clear();
      }
      s->reportReady.store(0);
      s->frozen.store(0);
    }
    const auto act = det.update(now, s->heartbeat.load(std::memory_order_relaxed), s->armed.load(std::memory_order_relaxed) != 0,
                                gBusyUntilMs.load(std::memory_order_relaxed), snoozeUntil);
    if (act == FreezeDetector::Action::Frozen) {
      ReportInfo info;
      info.kind = "freeze";
      info.cause = "the interface stopped answering";
      info.thread = "ui";
      if (formatInside(gInsideText, sizeof gInsideText) > 0) {
        info.inside = gInsideText;
      }
      if (formatUi(gUiText, sizeof gUiText) > 0) info.ui = gUiText;  // #37
      if (formatPluginLine(gUiKey.load(std::memory_order_relaxed), gPluginText, sizeof gPluginText) > 0) info.plugin = gPluginText;  // K-473
      plat::sampleUiStack(info);
      char name[128];
      if (writeReportToDisk(info, name, sizeof name)) {
        copyText(s->reportName, sizeof s->reportName, name);
        s->reportReady.store(1);
        freezeReport = (fs::u8path(gReportDir) / name).u8string();
      }
      s->frozen.store(1);
      logging::warning("app", "The interface has not answered for a while; a freeze report was written");
    } else if (act == FreezeDetector::Action::Recovered) {
      // It came back: long work, not a hang. No report stays behind and the pop-up closes itself.
      if (!freezeReport.empty()) {
        std::error_code ec;
        fs::remove(fs::u8path(freezeReport), ec);
        freezeReport.clear();
      }
      s->reportReady.store(0);
      s->reportName[0] = 0;
      s->frozen.store(0);
      logging::warning("app", "The interface answers again after a long stall");
      crumb("ui came back after a stall");
    }
  }
}

void fillSession(SessionBlock* s, int64_t startUnix, const std::string& sid) {
  s->size = sizeof(SessionBlock);
  s->pid = plat::currentPid();
  s->startUnix = startUnix;
  copyText(s->sessionName, sizeof s->sessionName, sid.c_str());
  copyText(s->version, sizeof s->version, GRIDLINE_VERSION);
  copyText(s->build, sizeof s->build, GRIDLINE_BUILD_ID);
  copyText(s->os, sizeof s->os, plat::osDescription().c_str());
  copyText(s->arch, sizeof s->arch, plat::archName());
  s->totalRamKb.store(platform::physicalMemoryBytes() / 1024, std::memory_order_relaxed);  // K-495
  s->magic = kSessionMagic;
}

}  // namespace

double frozenAfterSeconds() noexcept { return gFrozenAfterMs / 1000.0; }

void install(const Config& c) {
  if (gInstalled.exchange(true)) return;
  setCrumbClockStart(steadyMs());
  std::error_code ec;
  const std::string reports = reportsDir(c.configDir), recovery = recoveryDir(c.configDir);
  fs::create_directories(fs::u8path(reports), ec);
  fs::create_directories(fs::u8path(recovery), ec);
  copyText(gReportDir, sizeof gReportDir, reports.c_str());
  copyText(gRecoveryDir, sizeof gRecoveryDir, recovery.c_str());
#if defined(_WIN32)
  if (const char* h = std::getenv("USERPROFILE")) copyText(gHome, sizeof gHome, h);
  if (const char* u = std::getenv("USERNAME")) copyText(gUser, sizeof gUser, u);
#else
  if (const char* h = std::getenv("HOME")) copyText(gHome, sizeof gHome, h);
  if (const char* u = std::getenv("USER")) copyText(gUser, sizeof gUser, u);
#endif
  const int64_t start = plat::unixTime();
  const std::string sid = std::to_string(start) + "-" + std::to_string(plat::currentPid());
  copyText(gSessionId, sizeof gSessionId, sid.c_str());
  gUiKey.store(plat::threadKey(), std::memory_order_relaxed);  // K-473: install runs on the interface thread
  gFrozenAfterMs = std::max(1, c.frozenAfterSeconds) * 1000;

  const std::string file = sessionFileOf(c.configDir, sid);
  auto* block = static_cast<SessionBlock*>(plat::mapFile(file, sizeof(SessionBlock), true));
  if (!block) {  // a read-only or full config folder: memory only, the crash path still works
    static SessionBlock fallback{};
    block = &fallback;
  }
  fillSession(block, start, sid);
  setCrumbRing(&block->crumbs);
  gSession.store(block, std::memory_order_release);

  refreshModulesNow();
  plat::installHandlers(c.devBacktrace);
  setHooks(refreshModulesNow, [](const char* where) { reportCurrentException(where); });
  std::atexit([] { markCleanExit(); });  // exit() is a decision, not a failure
  crumb("start");
  if (c.sentinel) {
    const std::string self = c.selfPath.empty() ? plat::selfPath() : c.selfPath;
    std::string test;
    if (const char* t = std::getenv("GRIDLINE_CRASH_TEST_SENTINEL")) test = t;
    if (!self.empty()) plat::spawnSentinel(self, file, test);
  }
  if (c.watchdog) {
    gWatchdog = new Watchdog();
    gWatchdog->thread = std::thread(watchdogLoop, gWatchdog);
  }
}

void markCleanExit() {
  SessionBlock* s = session();
  if (!s) return;
  if (s->cleanExit.exchange(1)) return;
  crumb("clean exit");
  if (Watchdog* w = gWatchdog) {
    gWatchdog = nullptr;
    {
      std::lock_guard<std::mutex> lk(w->mu);
      w->stop = true;
    }
    w->cv.notify_all();
    gl::threads::safeJoin(w->thread);
  }
  // It came back and ended properly before the watchdog looked again: no hang to report.
  if (!gFreezeReport.empty()) {
    std::error_code ec;
    fs::remove(fs::u8path(gFreezeReport), ec);
    gFreezeReport.clear();
    s->reportReady.store(0);
    s->frozen.store(0);
  }
}

void setGpu(const char* vendor, const char* renderer, const char* version) {
  SessionBlock* s = session();
  if (!s) return;
  std::string t = std::string(renderer ? renderer : "?") + " / " + (vendor ? vendor : "?") + " / " + (version ? version : "?");
  copyText(s->gpu, sizeof s->gpu, t.c_str());
}

void endAfterGraphicsLoss(const char* why, const char* note) {
  if (installed()) {
    crumb("graphics lost for good", why);
    char clean[480];
    scrubText(why ? why : "", clean, sizeof clean, gHome, gUser);
    char thread[64];
    plat::currentThreadName(thread, sizeof thread);
    ReportInfo info;
    info.kind = "graphics";
    info.cause = "graphics driver reset";
    info.note = note ? note : "a new OpenGL context could not be made";
    info.message = clean;
    info.thread = thread;
    plat::currentStack(info);
    SessionBlock* s = session();
    char name[128];
    if (writeReportToDisk(info, name, sizeof name) && s) {
      copyText(s->reportName, sizeof s->reportName, name);
      s->reportReady.store(1);
      s->frozen.store(0);
    }
    // This thread is healthy and the song is whole: the copy is a plain save.
    RescueFn fn = rescueFn();
    if (s && fn && s->unsaved.load(std::memory_order_relaxed)) {
      char tmp[1200], final[1200], mark[1200];
      rescuePaths(tmp, sizeof tmp, final, sizeof final, mark, sizeof mark);
      std::error_code ec;
      if (fn(tmp)) {
        fs::rename(fs::u8path(tmp), fs::u8path(final), ec);
        if (!ec) std::ofstream(fs::u8path(mark), std::ios::trunc) << plat::unixTime();
      } else {
        fs::remove(fs::u8path(tmp), ec);
      }
    }
  }
  std::fprintf(stderr, "Gridline lost its graphics driver and could not get it back; a report was written.\n");
  std::fflush(nullptr);
  std::_Exit(3);
}

// ---- recoverable failures ----
namespace {

std::mutex gRecMu;
std::deque<Recoverable> gRecQueue;
std::map<std::string, int64_t> gRecSeen;

std::string idOfText(const std::string& code) {
  const size_t p = code.find("id: ");
  if (p == std::string::npos) return {};
  const size_t e = code.find('\n', p);
  return code.substr(p + 4, e == std::string::npos ? std::string::npos : e - p - 4);
}

}  // namespace

std::string reportRecoverable(const char* where, const char* typeName, const std::string& what) {
  if (!installed()) {
    logging::error("app", std::string(where ? where : "") + ": " + what);
    return {};
  }
  char clean[480];
  scrubText(what.c_str(), clean, sizeof clean, gHome, gUser);
  char thread[64];
  plat::currentThreadName(thread, sizeof thread);
  ReportInfo info;
  info.kind = "exception";
  info.where = where;
  info.typeName = typeName;
  info.message = clean;
  info.thread = thread;
  plat::currentStack(info);
  char ui[sizeof gUiText];
  if (formatUi(ui, sizeof ui) > 0) info.ui = ui;  // #37: the element in play
  crumb("exception in", where);
  char name[128];
  // Reports of different threads must not share the file being written.
  std::lock_guard<std::mutex> lk(gRecMu);
  if (!writeReportToDisk(info, name, sizeof name)) return {};
  const std::string path = (fs::u8path(gReportDir) / name).u8string();
  Recoverable r;
  r.where = where ? where : "";
  r.reportPath = path;
  r.code = readFile(path);
  r.id = idOfText(r.code);
  markSeen(path);  // the pop-up shows it now; the next start has nothing to add
  logging::error("app", std::string("Internal error while: ") + r.where + " (" + r.id + ")");
  const int64_t now = plat::unixTime();
  auto it = gRecSeen.find(r.id);
  if (it != gRecSeen.end() && now - it->second < 60) return r.id;  // no second pop-up for the same failure
  gRecSeen[r.id] = now;
  gRecQueue.push_back(std::move(r));
  return gRecQueue.back().id;
}

std::string reportCurrentException(const char* where) {
  try {
    throw;
  } catch (const std::exception& e) {
    return reportRecoverable(where, typeid(e).name(), e.what());
  } catch (...) {
    return reportRecoverable(where, "unknown", "an exception of an unknown type");
  }
}

bool takeRecoverable(Recoverable& out) {
  std::lock_guard<std::mutex> lk(gRecMu);
  if (gRecQueue.empty()) return false;
  out = std::move(gRecQueue.front());
  gRecQueue.pop_front();
  return true;
}

// ---- reports on disk ----
namespace {

std::string fieldOf(const std::string& text, const char* key) {
  const std::string k = std::string("\n") + key + ": ";
  const size_t p = text.find(k);
  if (p == std::string::npos) return {};
  const size_t b = p + k.size();
  const size_t e = text.find('\n', b);
  return text.substr(b, e == std::string::npos ? std::string::npos : e - b);
}

// Writes the report of a session that ended without one (normal code, another process).
std::string writeEndedReport(const SessionBlock* s, const std::string& configDir) {
  char name[128];
  reportFileName("ended", plat::unixTime(), s->pid, name, sizeof name);
  const std::string path = (fs::u8path(reportsDir(configDir)) / name).u8string();
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return {};
  ReportInfo info;
  info.kind = "ended";
  info.cause = "the process ended without a report";
  const uint32_t code = s->exitCode.load();
  info.code = code;
  info.note = "closed from outside, out of memory, or a failure the handler could not catch";
  // K-495: the kernel log, where it can be read without privileges, may say the system ended it.
  std::string kernelPath;
  {
    std::lock_guard<std::mutex> lk(gKernelLogMu);
    kernelPath = gKernelLogPath;
  }
  const std::string kernel = plat::kernelLogAbout(s->pid, kernelPath);
  if (!kernel.empty()) info.kernel = kernel.c_str();
  Writer w([](void* ctx, const char* d, size_t n) { std::fwrite(d, 1, n, static_cast<std::FILE*>(ctx)); }, f);
  writeReportFor(s, s->crumbs, info, w);
  w.flush();
  std::fclose(f);
  return path;
}

void removeQuietly(const fs::path& p) {
  std::error_code ec;
  fs::remove(p, ec);
}

// A session whose process is gone: its report's path ("" when it ended well or nothing is left to show).
std::string finishSessionFile(const fs::path& file, const std::string& configDir) {
  auto* s = static_cast<SessionBlock*>(plat::mapFile(file.u8string(), sizeof(SessionBlock), false));
  std::string report;
  if (s && s->magic == kSessionMagic && s->size == sizeof(SessionBlock)) {
    if (s->pid == plat::currentPid() || plat::alive(s->pid)) {
      plat::unmapFile(s, sizeof(SessionBlock));
      return {};
    }
    if (s->handled.load()) {
      if (s->reportReady.load()) markSeen((fs::u8path(reportsDir(configDir)) / s->reportName).u8string());
    } else if (s->reportReady.load()) {
      report = (fs::u8path(reportsDir(configDir)) / s->reportName).u8string();
    } else if (!s->cleanExit.load()) {
      report = writeEndedReport(s, configDir);
    }
  }
  if (s) plat::unmapFile(s, sizeof(SessionBlock));
  removeQuietly(file);
  return report;
}

bool isOwnedByLiveProcess(const std::string& name) {
  // freeze-<stamp>-<pid>.txt of another running Gridline: still its own business
  const size_t dash = name.rfind('-'), dot = name.rfind('.');
  if (dash == std::string::npos || dot == std::string::npos || dot <= dash) return false;
  const int64_t pid = std::strtoll(name.substr(dash + 1, dot - dash - 1).c_str(), nullptr, 10);
  return name.rfind("freeze-", 0) == 0 && pid != plat::currentPid() && plat::alive(pid);
}

bool showingElsewhere(const fs::path& report) {
  fs::path mark = report;
  mark += ".showing";
  std::error_code ec;
  if (!fs::exists(mark, ec)) return false;
  const int64_t pid = std::strtoll(readFile(mark.u8string()).c_str(), nullptr, 10);
  if (pid > 0 && plat::alive(pid)) return true;
  removeQuietly(mark);
  return false;
}

}  // namespace

namespace {
// K-472 V2: the "copy=" line of a session's meta: the live copy in a versions store. Only a file named
// after the session itself is ever taken (or removed), whatever the line says.
std::string liveCopyLine(const std::string& path, const std::string& sid) {
  if (path.empty() || sid.empty()) return "";
  const fs::path p = fs::u8path(path);
  return p.filename().u8string() == sid + ".gridline" && p.is_absolute() ? path : std::string();
}

std::string liveCopyOf(const fs::path& rec, const std::string& sid) {
  std::ifstream meta(rec / (sid + ".meta"));
  std::string line;
  while (std::getline(meta, line))
    if (line.rfind("copy=", 0) == 0) return liveCopyLine(line.substr(5), sid);
  return "";
}

// K-597: the session a file of the recovery folder belongs to ("<unix time>-<pid>.session.json": up to the first dot).
std::string sessionOfFile(const fs::path& p) {
  const std::string n = p.filename().u8string();
  return n.substr(0, n.find('.'));
}
int64_t pidOfSession(const std::string& sid) {
  const size_t dash = sid.rfind('-');
  return dash == std::string::npos ? 0 : std::strtoll(sid.c_str() + dash + 1, nullptr, 10);
}
bool sessionRuns(const std::string& sid) {
  const int64_t pid = pidOfSession(sid);
  return sid == gSessionId || (pid > 0 && plat::alive(pid));
}

// K-597: recovery copies whose report is lost (removed by hand, or never written): each gets one, dated when the copy
// was written, so the start offers it like any other. Run after finishSessionFile() has written the ended sessions'.
void reportLostCopies(const std::string& configDir) {
  const fs::path rec = fs::u8path(recoveryDir(configDir));
  std::error_code ec;
  std::map<std::string, fs::path> copies;  // session -> its copy
  for (fs::directory_iterator it(rec, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string sid = sessionOfFile(it->path()), n = it->path().filename().u8string();
    std::error_code e;
    if (sid.empty() || pidOfSession(sid) <= 0) continue;
    if (n == sid + ".gridline" || n == sid + ".gridline.json") copies[sid] = it->path();
    else if (n == sid + ".meta")
      if (const std::string live = liveCopyOf(rec, sid); !live.empty() && fs::exists(fs::u8path(live), e)) copies.emplace(sid, fs::u8path(live));
  }
  if (copies.empty()) return;
  for (fs::directory_iterator it(fs::u8path(reportsDir(configDir)), ec), end; !ec && it != end; it.increment(ec))
    if (it->path().extension() == ".txt") copies.erase(fieldOf(readFile(it->path().u8string()), "session"));
  for (const auto& [sid, copy] : copies) {
    if (sessionRuns(sid)) continue;
    auto block = std::make_unique<SessionBlock>();  // (all zero: nothing else is known of that session)
    block->pid = pidOfSession(sid);
    copyText(block->sessionName, sizeof block->sessionName, sid.c_str());
    const std::string path = writeEndedReport(block.get(), configDir);
    if (path.empty()) continue;
    // Its time line says now: out, so the file's own time (the copy's) is when it happened.
    std::string text = readFile(path);
    if (const size_t b = text.find("\ntime: "); b != std::string::npos) text.erase(b, text.find('\n', b + 1) - b);
    { std::ofstream(fs::u8path(path), std::ios::binary | std::ios::trunc) << text; }
    std::error_code e1, e2;
    if (const auto t = fs::last_write_time(copy, e1); !e1) fs::last_write_time(fs::u8path(path), t, e2);
  }
}
}  // namespace

int64_t parseUtc(const std::string& text) {
  int v[6] = {};
  static const int kLen[6] = {4, 2, 2, 2, 2, 2};
  static const char kSep[6] = {'-', '-', 'T', ':', ':', 'Z'};
  size_t at = 0;
  for (int k = 0; k < 6; ++k) {
    for (int i = 0; i < kLen[k]; ++i, ++at) {
      if (at >= text.size() || text[at] < '0' || text[at] > '9') return 0;
      v[k] = v[k] * 10 + (text[at] - '0');
    }
    if (at >= text.size() || text[at] != kSep[k]) return 0;
    ++at;
  }
  const int y0 = v[0], mo = v[1], d = v[2];
  if (y0 < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31 || v[3] > 23 || v[4] > 59 || v[5] > 60) return 0;
  // Days since 1970-01-01 of a civil date (proleptic Gregorian).
  const int64_t y = y0 - (mo <= 2 ? 1 : 0);
  const int64_t era = y / 400, yoe = y - era * 400;
  const int64_t doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  const int64_t days = era * 146097 + doe - 719468;
  return days * 86400 + v[3] * 3600 + v[4] * 60 + v[5];
}

std::string incidentLabel(int64_t unixTime) {
  if (unixTime <= 0) return {};
  const std::time_t t = static_cast<std::time_t>(unixTime);
  std::tm tm{};
#if defined(_WIN32)
  if (localtime_s(&tm, &t) != 0) return {};
#else
  if (!localtime_r(&t, &tm)) return {};
#endif
  char b[16];
  if (std::strftime(b, sizeof b, "%m-%d %H:%M", &tm) == 0) return {};
  return b;
}

std::string shownId(const std::string& id, int64_t unixTime) {
  const std::string when = incidentLabel(unixTime);
  if (id.empty() || when.empty()) return id;
  return id + " \xC2\xB7 " + when;  // (a middle dot, UTF-8)
}

namespace {
double numberOf(const std::string& text, const char* key, double none) {
  const std::string v = fieldOf(text, key);
  if (v.empty()) return none;
  char* end = nullptr;
  const double d = std::strtod(v.c_str(), &end);
  return end == v.c_str() ? none : d;
}
}  // namespace

EndContext readEndContext(const std::string& text) {
  EndContext c;
  c.stage = stageFromWord(fieldOf(text, "stage"));
  if (c.stage != Stage::None) {
    c.file = fieldOf(text, "stage file");
    c.audioSeconds = numberOf(text, "stage audio", 0);
    c.stageForSeconds = numberOf(text, "stage for", 0);
  }
  c.peakMb = numberOf(text, "memory peak", 0);
  c.totalMb = numberOf(text, "memory total", 0);
  c.availableMb = numberOf(text, "memory free at last look", -1);
  c.kernel = fieldOf(text, "kernel log");
  return c;
}

bool EndContext::likelyOutOfMemory() const {
  if (kernel == "out of memory") return true;
  if (totalMb <= 0) return false;
  // Most of the computer's memory was Gridline's, or the computer had almost none left at the last look.
  return peakMb >= totalMb * 0.7 || (availableMb >= 0 && availableMb <= std::max(256.0, totalMb * 0.05));
}

PendingReport readReport(const std::string& configDir, const std::string& path) {
  PendingReport r;
  r.path = path;
  r.text = readFile(path);
  r.kind = fieldOf(r.text, "kind");
  r.id = fieldOf(r.text, "id");
  if (r.text.find("id: ") == 0) r.id = idOfText(r.text);
  r.sessionId = fieldOf(r.text, "session");
  std::error_code ec;
  const auto t = fs::last_write_time(fs::u8path(path), ec);
  if (!ec) {
    const auto sys = std::chrono::time_point_cast<std::chrono::seconds>(t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    r.crashTime = sys.time_since_epoch().count();
  }
  r.incidentTime = parseUtc(fieldOf(r.text, "time"));
  if (r.incidentTime <= 0) r.incidentTime = r.crashTime;
  if (!r.sessionId.empty()) {
    const fs::path rec = fs::u8path(recoveryDir(configDir));
    fs::path copy = rec / (r.sessionId + ".gridline");
    if (!fs::exists(copy, ec)) copy = rec / (r.sessionId + ".gridline.json");  // K-121: written by an earlier version
    std::string original, live;
    int64_t saved = 0;
    {
      std::ifstream meta(rec / (r.sessionId + ".meta"));
      std::string line;
      while (std::getline(meta, line)) {
        if (line.rfind("original=", 0) == 0) original = line.substr(9);
        if (line.rfind("saved=", 0) == 0) saved = std::strtoll(line.c_str() + 6, nullptr, 10);
        if (line.rfind("copy=", 0) == 0) live = liveCopyLine(line.substr(5), r.sessionId);
        if (line == "collab=1") r.collab = true;  // K-472 V3
      }
    }
    const bool rescued = fs::exists(copy, ec) && fs::exists(rec / (r.sessionId + ".rescued"), ec);
    if (rescued) {  // saved at the moment of the crash: the freshest there is
      r.recoveryFile = copy.u8string();
      r.recoveryRescued = true;
      r.recoverySaved = std::strtoll(readFile((rec / (r.sessionId + ".rescued")).u8string()).c_str(), nullptr, 10);
    } else if (!live.empty() && fs::exists(fs::u8path(live), ec)) {  // K-472 V2: the copy kept on this computer (settings folder on a network drive)
      r.recoveryFile = live;
      r.recoverySaved = saved;
    } else if (fs::exists(copy, ec)) {
      r.recoveryFile = copy.u8string();
      r.recoverySaved = saved;
    }
    if (!r.recoveryFile.empty() || r.collab) r.originalProject = original;  // (a shared project reopens from it)
    // K-472 V7: a recording was in progress: its takes spilled into a versions store (the pointer names the folder).
    recspill::Pointer ptr;
    if (recspill::readPointer((rec / (r.sessionId + ".recording")).u8string(), ptr) && recspill::isSpillFolder(ptr.dir, r.sessionId)) {
      r.recordingTakes = recspill::countTakes(ptr.dir);
      if (r.recordingTakes > 0) r.recordingDir = ptr.dir;
    }
  }
  return r;
}

std::vector<PendingReport> collectPending(const std::string& configDir) {
  std::vector<PendingReport> out;
  const fs::path dir = fs::u8path(reportsDir(configDir));
  std::error_code ec;
  std::vector<fs::path> sessions, reports;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string n = it->path().filename().u8string();
    if (n.rfind("session-", 0) == 0 && it->path().extension() == ".bin") sessions.push_back(it->path());
  }
  for (const fs::path& s : sessions) finishSessionFile(s, configDir);
  reportLostCopies(configDir);
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
    if (it->path().extension() == ".txt") reports.push_back(it->path());
  std::sort(reports.begin(), reports.end(), [](const fs::path& a, const fs::path& b) {
    std::error_code e1, e2;
    return fs::last_write_time(a, e1) < fs::last_write_time(b, e2);
  });
  for (const fs::path& p : reports) {
    fs::path seen = p;
    seen += ".seen";
    std::error_code e;
    if (fs::exists(seen, e) || isOwnedByLiveProcess(p.filename().u8string()) || showingElsewhere(p)) continue;
    out.push_back(readReport(configDir, p.u8string()));
  }
  return out;
}

void markSeen(const std::string& path) {
  std::ofstream(fs::u8path(path + ".seen")) << "seen\n";
}

void discardRecovery(const std::string& configDir, const std::string& sid) {
  if (sid.empty()) return;
  const fs::path rec = fs::u8path(recoveryDir(configDir));
  if (const std::string live = liveCopyOf(rec, sid); !live.empty()) removeQuietly(fs::u8path(live));  // K-472 V2
  for (const char* ext : {".gridline", ".gridline.json", ".meta", ".rescued", ".rescue.tmp.gridline", ".rescue.tmp.gridline.json",
                          ".session.json"})  // K-472 V3: the view sidecar
    removeQuietly(rec / (sid + ext));
  // K-472 V7 follow-up: the recording that spilled in that session is not part of the copy: it stays (its folder and
  // pointer) until it is recovered and saved, discarded on its own (Discard recording) or 30 days old (sweep).
}

void sweep(const std::string& configDir) {
  const auto now = fs::file_time_type::clock::now();
  const auto limit = std::chrono::hours(24 * 30);
  std::error_code ec;
  // K-597: what the reports say of each session: whether one of them is still unanswered, else when the last was.
  struct Report {
    fs::path path;
    fs::file_time_type time;
    std::string sid;
  };
  struct Told {
    bool unseen = false;
    fs::file_time_type seenAt = fs::file_time_type::min();
  };
  std::vector<Report> reports;
  std::map<std::string, Told> told;
  const fs::path dir = fs::u8path(reportsDir(configDir));
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->path().extension() != ".txt") continue;
    std::error_code e1, e2;
    Report r{it->path(), fs::last_write_time(it->path(), e1), fieldOf(readFile(it->path().u8string()), "session")};
    if (!r.sid.empty()) {
      Told& t = told[r.sid];
      fs::path mark = r.path;
      mark += ".seen";
      const auto at = fs::last_write_time(mark, e2);
      if (e2) t.unseen = true;
      else t.seenAt = std::max(t.seenAt, at);
    }
    reports.push_back(std::move(r));
  }
  // The recovery copies, one session's files at a time. A session with an unanswered report keeps all of them,
  // whatever their age; an answered one's go 30 days after the answer; without a report, 30 days after the last write.
  const fs::path rec = fs::u8path(recoveryDir(configDir));
  std::map<std::string, std::vector<fs::path>> kept;
  for (fs::directory_iterator it(rec, ec), end; !ec && it != end; it.increment(ec)) kept[sessionOfFile(it->path())].push_back(it->path());
  for (auto at = kept.begin(); at != kept.end();) {
    const std::string& sid = at->first;
    const auto t = told.find(sid);
    bool stays = sessionRuns(sid) || (t != told.end() && t->second.unseen);
    if (!stays) {
      auto last = t != told.end() ? t->second.seenAt : fs::file_time_type::min();
      if (t == told.end())
        for (const fs::path& p : at->second) {
          std::error_code e;
          const auto w = fs::last_write_time(p, e);
          last = std::max(last, e ? now : w);
        }
      stays = now - last <= limit;
    }
    if (stays) {
      ++at;
      continue;
    }
    if (const std::string live = liveCopyOf(rec, sid); !live.empty()) removeQuietly(fs::u8path(live));  // K-472 V2
    for (const fs::path& p : at->second) {
      if (p.extension() == ".recording") recspill::removeSpill(p.u8string(), sid);  // K-472 V7: its spilled recording too
      else removeQuietly(p);
    }
    at = kept.erase(at);
  }
  // The reports: the newest thirty, 30 days; one whose session still has files above stays with them.
  std::sort(reports.begin(), reports.end(), [](const Report& a, const Report& b) { return a.time > b.time; });
  for (size_t i = 0; i < reports.size(); ++i) {
    if ((i < 30 && now - reports[i].time <= limit) || (!reports[i].sid.empty() && kept.count(reports[i].sid))) continue;
    fs::path seen = reports[i].path;
    seen += ".seen";
    removeQuietly(seen);
    removeQuietly(reports[i].path);
  }
}

std::vector<PendingSpill> pendingSpills(const std::string& configDir, const std::string& ownSession) {
  std::vector<PendingSpill> out;
  const fs::path rec = fs::u8path(recoveryDir(configDir));
  std::error_code ec;
  std::vector<std::pair<fs::file_time_type, fs::path>> ptrs;
  for (fs::directory_iterator it(rec, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->path().extension() != ".recording") continue;
    std::error_code e;
    ptrs.emplace_back(fs::last_write_time(it->path(), e), it->path());
  }
  std::sort(ptrs.begin(), ptrs.end());
  for (const auto& [t, p] : ptrs) {
    PendingSpill s;
    s.sessionId = p.stem().u8string();
    if (s.sessionId.empty() || s.sessionId == ownSession) continue;
    const size_t dash = s.sessionId.rfind('-');
    if (dash != std::string::npos) {
      const int64_t pid = std::strtoll(s.sessionId.c_str() + dash + 1, nullptr, 10);
      if (pid > 0 && pid != plat::currentPid() && plat::alive(pid)) continue;  // another Gridline, still recording
      s.time = std::strtoll(s.sessionId.substr(0, dash).c_str(), nullptr, 10);
    }
    recspill::Pointer ptr;
    if (!recspill::readPointer(p.u8string(), ptr) || !recspill::isSpillFolder(ptr.dir, s.sessionId)) continue;
    s.takes = recspill::countTakes(ptr.dir);
    if (s.takes <= 0) continue;
    s.pointer = p.u8string();
    s.dir = ptr.dir;
    out.push_back(std::move(s));
  }
  return out;
}

std::string extractCode(const std::string& pasted) {
  const size_t a = pasted.find("GRIDLINE CRASH CODE 1");
  if (a == std::string::npos) return {};
  const std::string endMark = "END GRIDLINE CRASH CODE";
  const size_t b = pasted.find(endMark, a);
  std::string body = pasted.substr(a, b == std::string::npos ? std::string::npos : b + endMark.size() - a);
  std::string out;
  std::istringstream in(body);
  std::string line;
  while (std::getline(in, line)) {
    size_t i = 0;
    while (i < line.size() && (line[i] == '>' || line[i] == '`')) ++i;  // a quoted or fenced paste
    if (i && i < line.size() && line[i] == ' ') ++i;
    out += line.substr(i) + "\n";
  }
  return out;
}

// ---- the session seen from the pop-up process ----
struct SessionView {
  SessionBlock* block = nullptr;
};

SessionView* openSession(const std::string& file) {
  auto* b = static_cast<SessionBlock*>(plat::mapFile(file, sizeof(SessionBlock), false));
  if (!b) return nullptr;
  if (b->magic != kSessionMagic || b->size != sizeof(SessionBlock)) {
    plat::unmapFile(b, sizeof(SessionBlock));
    return nullptr;
  }
  auto* v = new SessionView;
  v->block = b;
  return v;
}
void closeSession(SessionView* s) {
  if (!s) return;
  plat::unmapFile(s->block, sizeof(SessionBlock));
  delete s;
}
uint64_t sessionHeartbeat(const SessionView* s) { return s ? s->block->heartbeat.load() : 0; }
bool sessionFrozen(const SessionView* s) { return s && s->block->frozen.load() != 0; }
int64_t sessionPid(const SessionView* s) { return s ? s->block->pid : 0; }
void sessionSnooze(SessionView* s) {
  if (s) s->block->snooze.store(1);
}
void sessionForceEnd(SessionView* s, int waitMs) {
  if (!s) return;
  s->block->rescueRequest.store(1);
  for (int t = 0; t < waitMs && !s->block->rescueDone.load(); t += 50) plat::sleepMs(50);
  s->block->handled.store(1);
  plat::endProcess(s->block->pid);
}
bool processAlive(int64_t pid) { return plat::alive(pid); }
std::string selfPath() { return plat::selfPath(); }
int64_t ownPid() { return plat::currentPid(); }
bool startSelf(const std::vector<std::string>& args) { return plat::spawnDetached(plat::selfPath(), args); }

// ---- the sentinel ----
int sentinelMain(int argc, char** argv) {
  // --crash-sentinel <session file> <link> [test folder]
  if (argc < 4) return 2;
  plat::detachSentinel();
  const std::string file = argv[2];
  const char* link = argv[3];
  const std::string testDir = argc > 4 ? argv[4] : "";
  const fs::path filePath = fs::u8path(file);
  const std::string configDir = filePath.parent_path().parent_path().u8string();
  auto* s = static_cast<SessionBlock*>(plat::mapFile(file, sizeof(SessionBlock), false));
  if (!s || s->magic != kSessionMagic) {
    // No shared block: wait for the end anyway; the next start finds what is left.
    while (!plat::waitParent(link, 1000)) {
    }
    return 0;
  }
  auto showDialog = [&](const std::string& report) {
    std::vector<std::string> args = {"--crash-dialog", report, "--crash-session", file};
    if (!testDir.empty()) {
      args.insert(args.end(), {"--hidden", "--screenshot", (fs::u8path(testDir) / "dialog.ppm").u8string(), "--frames", "6"});
    }
    plat::spawnDetached(plat::selfPath(), args);
  };
  bool freezeShown = false;
  while (!plat::waitParent(link, 500)) {
    const bool frozen = s->frozen.load() != 0 && s->reportReady.load() != 0;
    if (frozen && !freezeShown) {
      freezeShown = true;
      showDialog((fs::u8path(reportsDir(configDir)) / s->reportName).u8string());
    } else if (!frozen) {
      freezeShown = false;
    }
  }
  s->exitCode.store(plat::parentExitCode(link));
  // The process may still be finishing its report through the fork that saves the copy: the link
  // closes only when both have gone, so what is here is final.
  std::string report;
  const bool handled = s->handled.load() != 0;
  if (s->reportReady.load()) report = (fs::u8path(reportsDir(configDir)) / s->reportName).u8string();
  else if (!s->cleanExit.load() && !handled) report = writeEndedReport(s, configDir);
  const bool dialogUp = freezeShown;  // the freeze pop-up sees the end and shows the report itself
  plat::unmapFile(s, sizeof(SessionBlock));
  if (!report.empty() && !handled && !dialogUp) showDialog(report);
  if (!dialogUp) removeQuietly(filePath);
  return 0;
}

// ---- tests ----
void forceForTest(const std::string& kind) {
  if (kind == "audio") {
    gAudioCrash.store(1);
    return;
  }
  if (kind == "exception") throw std::runtime_error("forced failure in /Users/someone/Secret Songs/my song.flp: test");
  plat::forceCrash(kind);
}

void ignoreStackLookForTest() { plat::ignoreStackLookForTest(); }

void killAtStageForTest(Stage st) noexcept { gKillAtStage.store(static_cast<uint32_t>(st), std::memory_order_relaxed); }

void crashNowForTest() {
  plat::forceCrash("segv");
  std::abort();
}

}  // namespace gl::crash
