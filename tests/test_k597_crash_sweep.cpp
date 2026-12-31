// Gridline - K-597: the start's clean-up (crash::sweep) and the recovery copies. A copy whose report the user has not
// answered is never deleted by its age or by the count of thirty reports: it stays with its report, view, meta, its
// live copy in a versions store and its recording. An answered one goes 30 days after the answer, all of it together.
// A copy without any report is offered with one of its own; the sweep alone keeps it 30 days.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include "Check.h"
#include "OtherProcess.h"
#include "core/Crash.h"
#include "core/Platform.h"
#include "core/RecordSpill.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {
void expect(bool ok, const std::string& name) { ::expect(ok, name.c_str()); }

fs::path cfg, base;

void write(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << text;
}
void age(const fs::path& p, int days) {
  std::error_code ec;
  fs::last_write_time(p, fs::file_time_type::clock::now() - std::chrono::hours(24 * days), ec);
  if (ec) expect(false, "aged " + p.u8string());
}
fs::path rec() { return fs::u8path(crash::recoveryDir(cfg.u8string())); }
fs::path reports() { return fs::u8path(crash::reportsDir(cfg.u8string())); }

// (pids above the largest one a Linux gives: no process has them)
struct Session {
  std::string sid;
  fs::path report, live, spill;
};
Session session(int n, int daysOld, bool withRecording = false) {
  Session s;
  s.sid = "17000000" + std::to_string(10 + n) + "-201900" + std::to_string(10 + n);
  s.report = reports() / ("crash-" + std::to_string(n) + ".txt");
  s.live = base / ("store" + std::to_string(n)) / (s.sid + ".gridline");
  write(s.live, "live " + s.sid);
  write(rec() / (s.sid + ".gridline"), "copy " + s.sid);
  write(rec() / (s.sid + ".session.json"), "{}");
  write(rec() / (s.sid + ".meta"), "original=/songs/" + s.sid + ".gridline\nsaved=1700000000\ncopy=" + s.live.u8string() + "\n");
  write(s.report, "id: GL-0000000" + std::to_string(n % 10) + "\nkind: crash\nsession: " + s.sid + "\n");
  if (withRecording) {
    s.spill = base / ("store" + std::to_string(n)) / "recording" / s.sid;
    write(s.spill / "keep.txt", "take");
    write(rec() / (s.sid + ".recording"), recspill::pointerText({s.spill.u8string(), ""}));
    age(rec() / (s.sid + ".recording"), daysOld);
  }
  for (const char* e : {".gridline", ".session.json", ".meta"}) age(rec() / (s.sid + e), daysOld);
  age(s.live, daysOld);
  age(s.report, daysOld);
  return s;
}
bool whole(const Session& s) {
  bool ok = fs::exists(s.report) && fs::exists(s.live);
  for (const char* e : {".gridline", ".session.json", ".meta"}) ok = ok && fs::exists(rec() / (s.sid + e));
  if (!s.spill.empty()) ok = ok && fs::exists(s.spill / "keep.txt") && fs::exists(rec() / (s.sid + ".recording"));
  return ok;
}
bool gone(const Session& s) {
  bool any = fs::exists(s.live);
  for (const char* e : {".gridline", ".session.json", ".meta", ".recording"}) any = any || fs::exists(rec() / (s.sid + e));
  if (!s.spill.empty()) any = any || fs::exists(s.spill);
  return !any;
}
bool offered(const Session& s) {
  for (const auto& p : crash::collectPending(cfg.u8string()))
    if (p.sessionId == s.sid && !p.recoveryFile.empty() && fs::exists(fs::u8path(p.recoveryFile))) return true;
  return false;
}
void fresh() {
  std::error_code ec;
  fs::remove_all(base, ec);
  fs::create_directories(rec());
  fs::create_directories(reports());
}
}  // namespace

int main() {
  if (testproc::waitIfOther()) return 0;
  base = fs::temp_directory_path() / ("gridline_k597_" + std::to_string(platform::processId()));
  cfg = base / "config";

  // 1. A crash 40 days ago, never answered: everything of it is there after the start's sweep, and it is offered.
  fresh();
  {
    const Session s = session(1, 40, true);
    crash::sweep(cfg.u8string());
    expect(whole(s), "unanswered, 40 days old: the copy, its view, meta, live copy, report and recording stay");
    expect(offered(s), "and it is still offered");
    crash::sweep(cfg.u8string());
    expect(whole(s), "a second start changes nothing");
  }
  // 2. Thirty-one newer reports: the older unanswered one with a copy stays; those without a copy are still trimmed.
  fresh();
  {
    const Session s = session(2, 5);
    for (int i = 0; i < 31; ++i) {
      const fs::path p = reports() / ("crash-new" + std::to_string(i) + ".txt");
      write(p, "id: GL-1\nkind: crash\nsession: \n");
      age(p, 1);
    }
    crash::sweep(cfg.u8string());
    expect(whole(s) && offered(s), "31 newer reports: the older unanswered one with a copy stays and is offered");
    int left = 0;
    for (const auto& e : fs::directory_iterator(reports())) left += e.path().extension() == ".txt" ? 1 : 0;
    expect(left == 31, "the reports without a copy are trimmed to thirty (" + std::to_string(left) + " with the kept one)");
  }
  // 3. Answered: 30 days from the answer, not from the crash.
  fresh();
  {
    const Session s = session(3, 60, true), t = session(4, 60, true);
    crash::markSeen(s.report.u8string());
    crash::markSeen(t.report.u8string());
    age(fs::u8path(s.report.u8string() + ".seen"), 40);
    age(fs::u8path(t.report.u8string() + ".seen"), 10);
    crash::sweep(cfg.u8string());
    expect(gone(s), "answered 40 days ago: the copy goes with its view, meta, live copy and recording");
    expect(!fs::exists(s.report) && !fs::exists(fs::u8path(s.report.u8string() + ".seen")), "and its report");
    expect(whole(t), "answered 10 days ago, crashed 60 days ago: all of it stays, the report too");
  }
  // 4. Two reports of one session (an error caught while it ran, answered; then the crash, not): the crash counts.
  fresh();
  {
    const Session s = session(5, 40);
    const fs::path caught = reports() / "exception-5.txt";
    write(caught, "id: GL-2\nkind: exception\nsession: " + s.sid + "\n");
    crash::markSeen(caught.u8string());
    age(caught, 41);
    age(fs::u8path(caught.u8string() + ".seen"), 41);
    crash::sweep(cfg.u8string());
    expect(whole(s) && offered(s), "one of its reports answered, the crash itself not: the copy stays and is offered");
  }
  // 5. No report at all: the sweep alone keeps it 30 days; a start offers it (it gets a report) before the sweep.
  fresh();
  {
    const Session young = session(6, 10), old = session(7, 40), start = session(8, 40);
    fs::remove(young.report);
    fs::remove(old.report);
    crash::sweep(cfg.u8string());
    expect(gone(old), "no report, 40 days old: gone");
    expect(fs::exists(rec() / (young.sid + ".gridline")) && fs::exists(young.live), "no report, 10 days old: kept");
    fresh();
    const Session lost = session(9, 40);
    fs::remove(lost.report);
    expect(offered(lost), "a start offers a copy whose report is lost");
    int64_t when = 0;
    for (const auto& p : crash::collectPending(cfg.u8string())) when = p.incidentTime;
    const int64_t days = (std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count() - when) / 86400;
    expect(days == 40 || days == 39, "dated when the copy was written (" + std::to_string(days) + " days ago)");
    crash::sweep(cfg.u8string());
    expect(fs::exists(rec() / (lost.sid + ".gridline")) && offered(lost), "and the sweep after it keeps it");
    int n = 0;
    for (const auto& e : fs::directory_iterator(reports())) n += e.path().extension() == ".txt" ? 1 : 0;
    expect(n == 1, "with one report, however often it starts (" + std::to_string(n) + ")");
  }
  // 6. The copies of a session still running, this one or a second Gridline (OtherProcess.h stands in), are never
  // swept, nor offered, nor given a report: neither the copy in the recovery folder nor the live file in a store.
  testproc::Other other;
  expect(other.pid() != "0" && crash::processAlive(std::stoll(other.pid())), "a second process runs");
  for (const std::string& pid : {std::to_string(platform::processId()), other.pid()}) {
    fresh();
    const std::string sid = "1700000099-" + pid;
    const fs::path own = rec() / (sid + ".gridline"), meta = rec() / (sid + ".meta"), live = base / "store" / (sid + ".gridline");
    write(live, "x");
    write(own, "x");
    write(meta, "original=/songs/x.gridline\nsaved=1700000000\ncopy=" + live.u8string() + "\n");
    for (const fs::path& p : {own, meta, live}) age(p, 40);
    const std::string who = pid == other.pid() ? "a second running Gridline's" : "a running session's";
    expect(crash::collectPending(cfg.u8string()).empty() && fs::is_empty(reports()), who + " copy is not offered and gets no report");
    fs::remove(own);
    expect(crash::collectPending(cfg.u8string()).empty() && fs::is_empty(reports()), who + " live file alone neither");
    crash::sweep(cfg.u8string());
    expect(fs::exists(live) && fs::exists(meta), who + " files are not swept, however long it runs");
  }
  // (K-772) And once that second process has ended (where it can be ended), its copy is offered.
  if (const std::string pid = other.pid(); other.end()) {
    write(rec() / ("1700000099-" + pid + ".gridline"), "x");
    expect(!crash::processAlive(std::stoll(pid)) && crash::collectPending(cfg.u8string()).size() == 1, "the second process ended: its copy is offered");
  }
  std::error_code ec;
  fs::remove_all(base, ec);
  return finish();
}
