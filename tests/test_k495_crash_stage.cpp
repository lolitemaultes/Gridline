// Gridline: K-495 (GitHub #96). A session killed from outside or by the system for want of memory
// leaves no report of its own; the report written for it afterwards ("ended") says what it was doing
// (an export rendering or writing its file, with the file's name and the audio's length), how much
// memory it had at most, how much the computer had, and, where the kernel log can be read without
// privileges, whether the system ended it for want of memory.
//  * setStage / StageScope: the session block holds the stage, the file's name (never its folder)
//    and the length; a scope puts back the stage before it; an export sets and clears them;
//  * a dead session's block becomes an "ended" report with those lines; readEndContext reads them;
//  * the kernel log (a test file in place of /dev/kmsg): a kill for want of memory of that process
//    is found, another process's is not; an unreadable log says so and never fails;
//  * likelyOutOfMemory: the kernel's word, a peak near the computer's memory, or almost none left.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Crash.h"
#include "core/CrashInternal.h"
#include "core/Platform.h"
#include "core/PluginInfo.h"
#include "core/Song.h"
#include "engine/ExportJob.h"

namespace fs = std::filesystem;
using namespace gl;
namespace det = gl::crash::detail;

namespace {

bool has(const std::string& text, const std::string& what) { return text.find(what) != std::string::npos; }

// A copy of this session's block under the name of a session whose process is gone.
std::string bury(const std::string& cfg, const std::string& sid, int64_t pid) {
  const std::string own = crash::sessionFileOf(cfg, crash::sessionId());
  auto* live = static_cast<det::SessionBlock*>(det::plat::mapFile(own, sizeof(det::SessionBlock), false));
  const std::string file = crash::sessionFileOf(cfg, sid);
  auto* b = static_cast<det::SessionBlock*>(det::plat::mapFile(file, sizeof(det::SessionBlock), true));
  expect(live && b, "bury: both blocks mapped");
  if (live && b) {
    std::memcpy(static_cast<void*>(b), static_cast<const void*>(live), sizeof(det::SessionBlock));
    b->pid = pid;
    b->cleanExit.store(0);
    b->reportReady.store(0);
    b->handled.store(0);
    det::copyText(b->sessionName, sizeof b->sessionName, sid.c_str());
  }
  if (b) det::plat::unmapFile(b, sizeof(det::SessionBlock));
  if (live) det::plat::unmapFile(live, sizeof(det::SessionBlock));
  return file;
}

std::vector<crash::PendingReport> endedOf(const std::string& cfg) {
  std::vector<crash::PendingReport> out;
  for (auto& p : crash::collectPending(cfg))
    if (p.kind == "ended") out.push_back(p);
  for (auto& p : out) crash::markSeen(p.path);
  return out;
}

#if defined(__linux__)
constexpr bool kKernelLog = true;
#else
constexpr bool kKernelLog = false;
#endif

void testStageBlock(const std::string& cfg) {
  const std::string own = crash::sessionFileOf(cfg, crash::sessionId());
  auto* s = static_cast<det::SessionBlock*>(det::plat::mapFile(own, sizeof(det::SessionBlock), false));
  expect(s != nullptr, "block: this session's block is readable");
  if (!s) return;
  expect(crash::stageNow() == crash::Stage::None, "stage: none at the start");
  expect(s->totalRamKb.load() > 0, "memory: the computer's memory is known");
  // FreeBSD counts a process's peak memory on its statistics clock, some milliseconds apart: this test can be here before the first
  // tick, which no session with a window is. Work until it has been counted (as test_portability does); what is expected stays.
  const auto t0 = std::chrono::steady_clock::now();
  volatile double sink = 1;
  while (platform::peakRssMb() <= 0 && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5))
    for (int k = 0; k < 100000; ++k) sink = sink * 1.0000001;
  {
    crash::StageScope a(crash::Stage::ExportRender, "/home/someone/Secret Songs/Night Drive.wav", 15.0);
    expect(crash::stageNow() == crash::Stage::ExportRender, "stage: rendering");
    expect(std::string(s->stageFile) == "Night Drive.wav", "stage: the file's name, never its folder");
    expect(s->stageAudioMs.load() == 15000, "stage: the audio's length");
    expect(s->peakRssKb.load() > 0, "memory: the peak is noted when a stage starts");
    {
      crash::StageScope b(crash::Stage::ExportWrite, "Night Drive.wav", 15.0);
      expect(crash::stageNow() == crash::Stage::ExportWrite, "stage: writing inside rendering");
    }
    expect(crash::stageNow() == crash::Stage::ExportRender && std::string(s->stageFile) == "Night Drive.wav", "stage: a scope puts back the one before");
  }
  expect(crash::stageNow() == crash::Stage::None && s->stageSince.load() == 0, "stage: none after the scopes");
  det::plat::unmapFile(s, sizeof(det::SessionBlock));
  expect(crash::stageFromWord("export-write") == crash::Stage::ExportWrite && crash::stageFromWord("x") == crash::Stage::None, "stage: words");
}

void testEndedReports(const fs::path& dir, const std::string& cfg) {
  const fs::path kmsg = dir / "kmsg.txt";
  crash::setKernelLogForTest(kmsg.u8string());
  // The system killed it for want of memory while it wrote the export's file.
  {
    std::ofstream(kmsg) << "6,100,5000,-;usb 1-1: new device\n"
                        << "3,101,6000,-;oom-kill:constraint=CONSTRAINT_NONE,nodemask=(null),task=other,pid=4242,uid=1000\n"
                        << "3,102,6001,-;Out of memory: Killed process 77777001 (gridline-app) total-vm:9000000kB, anon-rss:7000000kB\n";
    crash::StageScope st(crash::Stage::ExportWrite, "Night Drive.wav", 15.0);
    bury(cfg, "2000-77777001", 77777001);
  }
  auto ended = endedOf(cfg);
  expect(ended.size() == 1, "ended: one report");
  if (ended.size() == 1) {
    const std::string& t = ended[0].text;
    std::printf("# ended report (kernel):\n%s", t.substr(0, t.find("stack:")).c_str());
    expect(has(t, "\nstage: export-write\n") && has(t, "\nstage file: Night Drive.wav\n") && has(t, "\nstage audio: 15.0 s\n"), "ended: the stage, its file and length");
    expect(has(t, "\nmemory peak: ") && has(t, "\nmemory total: "), "ended: the memory");
    // Only Linux has a kernel log that names such a kill; elsewhere the report has no line about it.
    expect(kKernelLog ? has(t, "\nkernel log: out of memory\n") : !has(t, "\nkernel log: "), "ended: the kernel log names the kill");
    expect(!has(t, "Secret"), "ended: no folder");
    const crash::EndContext c = crash::readEndContext(t);
    expect(c.stage == crash::Stage::ExportWrite && c.file == "Night Drive.wav" && c.audioSeconds == 15.0, "context: the stage read back");
    expect(c.peakMb > 0 && c.totalMb > 0 && (kKernelLog ? c.kernel == "out of memory" && c.likelyOutOfMemory() : c.kernel.empty()), "context: out of memory");
  }
  // Another process's kill is not this one's; no stage.
  {
    std::ofstream(kmsg) << "3,102,6001,-;Out of memory: Killed process 4242 (other) total-vm:1kB\n";
    bury(cfg, "2001-77777002", 77777002);
  }
  ended = endedOf(cfg);
  expect(ended.size() == 1, "ended: one more report");
  if (ended.size() == 1) {
    const crash::EndContext c = crash::readEndContext(ended[0].text);
    expect(c.kernel == (kKernelLog ? "nothing" : "") && c.stage == crash::Stage::None, "context: another process's kill, no stage");
    expect(!has(ended[0].text, "\nstage:"), "ended: no stage line without a stage");
  }
  // A log that cannot be read: said so, nothing fails.
  crash::setKernelLogForTest((dir / "no such log").u8string());
  bury(cfg, "2002-77777003", 77777003);
  ended = endedOf(cfg);
  expect(ended.size() == 1 && crash::readEndContext(ended[0].text).kernel == (kKernelLog ? "not readable" : ""), "context: an unreadable log");
  crash::setKernelLogForTest("");
  // The real kernel log: whatever it is, it answers (never required).
  const std::string real = crash::detail::plat::kernelLogAbout(77777004, "");
  std::printf("# this machine's kernel log: \"%s\"\n", real.c_str());
  expect(real == "nothing" || real == "not readable" || real == "out of memory" || real.empty(), "kernel log: the real one answers");

  // The judgement from the numbers alone.
  auto ctx = [](const char* lines) { return crash::readEndContext(std::string("GRIDLINE CRASH CODE 1\nkind: ended\n") + lines + "END\n"); };
  expect(!ctx("memory peak: 900 MB\nmemory total: 16000 MB\nmemory free at last look: 9000 MB\n").likelyOutOfMemory(), "judge: a small session is not out of memory");
  expect(ctx("memory peak: 6100 MB\nmemory total: 7800 MB\n").likelyOutOfMemory(), "judge: most of the computer's memory");
  expect(ctx("memory peak: 1200 MB\nmemory total: 7800 MB\nmemory free at last look: 120 MB\n").likelyOutOfMemory(), "judge: almost none left");
  expect(!ctx("stage: export-render\n").likelyOutOfMemory(), "judge: nothing known, no guess");
  expect(ctx("stage: export-render\nstage audio: 15.0 s\nstage for: 12 s\n").stageForSeconds == 12, "context: how long the stage ran");
}

void testExportStages(const fs::path& dir) {
  Song s = makeEmptySong();
  Channel c;
  c.id = s.allocateId();
  c.name = "Synth";
  c.plugin = defaultPluginState("gl.synth");
  c.mixerTrack = s.masterId();
  s.channels.push_back(c);
  s.patterns[0].notes[c.id].push_back(Note(0, s.ppq, 60, 100));
  Clip k;
  k.id = s.allocateId();
  k.pattern = s.patterns[0].id;
  s.playlist.push_back(k);
  ExportSettings e;
  e.render.scope = RenderScope::Range;
  e.render.start = 0;
  e.render.end = 4 * s.ppq;
  e.folder = (dir / "export").u8string();
  e.baseName = "Stage test";
  int renderSeen = 0, other = 0;
  const ExportOutcome o = runExport(s, e, [&](double, const std::string&) { ++(crash::stageNow() == crash::Stage::ExportRender ? renderSeen : other); });
  expect(o.errors.empty() && o.files.size() == 1, "export: written");
  expect(renderSeen > 0 && other == 0, "export: the render runs in the render stage");
  expect(crash::stageNow() == crash::Stage::None, "export: no stage after it");
}

}  // namespace

int main() {
  const fs::path dir = fs::u8path(test::hermeticTestEnv("k495")) / "cfg";
  std::error_code ec;
  fs::create_directories(dir, ec);
  const std::string cfg = dir.u8string();
  crash::Config c;
  c.configDir = cfg;
  c.sentinel = false;
  c.frozenAfterSeconds = 3600;
  crash::install(c);
  testStageBlock(cfg);
  testEndedReports(dir, cfg);
  testExportStages(dir);
  crash::markCleanExit();
  return finish();
}
