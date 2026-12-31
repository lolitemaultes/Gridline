// Gridline: a crash report's id is shown with when that incident happened. The id is the crash's signature
// (the same id is the same bug), so separate incidents of one bug are told apart by their date and time:
// "GL-0FEC20EE · 12-08 07:00" (local time). The time comes from the report's own time line, else from when
// the report file was written. Runs in UTC (TZ set here) so the labels are fixed.
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include "../src/core/Crash.h"
#include "Check.h"

namespace fs = std::filesystem;
using namespace gl;

namespace {
void utcHere() {
#if defined(_WIN32)
  _putenv_s("TZ", "UTC0");
  _tzset();
#else
  setenv("TZ", "UTC", 1);
  tzset();
#endif
}

std::string writeReport(const fs::path& dir, const char* name, const std::string& timeLine) {
  fs::create_directories(dir);
  const fs::path p = dir / name;
  std::ofstream(p, std::ios::binary) << "GRIDLINE CRASH CODE 1\nid: GL-0FEC20EE\nkind: ended\n" << timeLine
                                     << "version: 0.8.0\nEND GRIDLINE CRASH CODE\n";
  return p.u8string();
}
}  // namespace

int main() {
  utcHere();
  // The report's time line.
  expect(crash::parseUtc("2026-12-08T07:00:00Z") == 1796713200, "a report time reads as its unix time");
  expect(crash::parseUtc("2000-02-29T23:59:59Z") == 951868799, "a leap day reads right");
  expect(crash::parseUtc("1970-01-01T00:00:00Z") == 0, "the epoch reads as 0 (unknown)");
  expect(crash::parseUtc("") == 0 && crash::parseUtc("yesterday") == 0 && crash::parseUtc("2026-12-08 07:00:00") == 0 &&
             crash::parseUtc("2026-13-08T07:00:00Z") == 0 && crash::parseUtc("2026-12-08T07:00:00") == 0,
         "anything else reads as 0");
  // The label and the shown id.
  expect(crash::incidentLabel(1796713200) == "12-08 07:00", "the label is month-day hour:minute");
  expect(crash::incidentLabel(1796713200 + 59) == "12-08 07:00" && crash::incidentLabel(1796713200 + 3600 * 17 + 60 * 5) == "12-09 00:05",
         "the label follows the time (minutes, past midnight)");
  expect(crash::incidentLabel(0).empty(), "no time, no label");
  expect(crash::shownId("GL-0FEC20EE", 1796713200) == "GL-0FEC20EE \xC2\xB7 12-08 07:00", "the shown id carries the incident time");
  expect(crash::shownId("GL-0FEC20EE", 0) == "GL-0FEC20EE", "an unknown time shows the id alone");
  expect(crash::shownId("", 1796713200).empty(), "no id, nothing shown");
  // Two incidents of one bug: one id, two labels.
  const fs::path dir = fs::temp_directory_path() / ("gl_k501_incident_" + std::to_string(std::time(nullptr)));
  const std::string a = writeReport(dir, "ended-1.txt", "time: 2026-12-08T07:00:00Z\n");
  const std::string b = writeReport(dir, "ended-2.txt", "time: 2026-12-08T09:30:00Z\n");
  const crash::PendingReport ra = crash::readReport(dir.u8string(), a), rb = crash::readReport(dir.u8string(), b);
  expect(ra.id == rb.id && ra.id == "GL-0FEC20EE", "both incidents keep the bug's id");
  expect(ra.incidentTime == 1796713200 && rb.incidentTime == 1796713200 + 9000, "each incident has its own time (the report's time line)");
  expect(crash::shownId(ra.id, ra.incidentTime) != crash::shownId(rb.id, rb.incidentTime), "the two incidents are told apart");
  // A report without a time line: when its file was written.
  const std::string c = writeReport(dir, "ended-3.txt", "");
  const crash::PendingReport rc = crash::readReport(dir.u8string(), c);
  const int64_t now = static_cast<int64_t>(std::time(nullptr));
  expect(rc.incidentTime > now - 600 && rc.incidentTime < now + 600, "without a time line, the file's time is used");
  std::error_code ec;
  fs::remove_all(dir, ec);
  return finish();
}
