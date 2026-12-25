// Gridline - K-534: the snapshot tool's two dev-only switches (tools/k534_snapshot.py sets them itself).
//  * Unset (every normal run): i18n::tr() hands back the English text as before and records nothing;
//    AudioEngine::cpuLoad() and takeCpuPeak() report the measured values as before (a new engine: -1, 0).
//  * Set, in a child run of this program: GRIDLINE_DEV_I18N_TRACE writes the msgids asked for at exit,
//    GRIDLINE_DEV_STILL pins the loads at 0.
// Each switch is read once (a static), never per call and never on the audio thread.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <chrono>
#include <thread>
#include "Check.h"
#include "core/I18n.h"
#include "core/Log.h"
#include "engine/AudioEngine.h"

using namespace gl;
namespace fs = std::filesystem;

int main(int argc, char** argv) {
  if (argc > 1 && std::string(argv[1]) == "--child") {  // run with both switches set
    AudioEngine e;
    const char* a = i18n::tr("K-534 trace probe one");
    const char* b = i18n::tr("K-534 trace probe two");
    logging::add(logging::Level::Info, "k534", "Opened x.gridline in 12 ms, 0 warning(s)");
    const std::vector<logging::Entry> es = logging::entries();
    const bool logStill = !es.empty() && es.back().time == 0.0 && es.back().text == "Opened x.gridline in 0 ms, 0 warning(s)";
    std::printf("child still %d log %d load %.3f peak %.3f same %d\n", AudioEngine::devStillCpu() ? 1 : 0, logStill ? 1 : 0, static_cast<double>(e.cpuLoad()),
                static_cast<double>(e.takeCpuPeak()), std::strcmp(a, "K-534 trace probe one") == 0 && std::strcmp(b, "K-534 trace probe two") == 0 ? 1 : 0);
    return 0;
  }
  // ---- unset: exactly as before ----
  expect(std::getenv("GRIDLINE_DEV_STILL") == nullptr && std::getenv("GRIDLINE_DEV_I18N_TRACE") == nullptr, "the test starts with both switches unset");
  {
    AudioEngine e;
    expect(!AudioEngine::devStillCpu(), "unset: still mode off");
    expect(e.cpuLoad() == -1.0f, "unset: a new engine reports its load as before (-1: not measured yet)");
    expect(e.takeCpuPeak() == 0.0f, "unset: the peak as before");
    const char* s = "K-534 plain text";
    expect(i18n::tr(s) == s, "unset: tr() hands back the English text itself");
    logging::add(logging::Level::Error, "k534", "clock start");  // (the log's clock starts with its first entry)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    logging::add(logging::Level::Error, "k534", "clock probe took 12 ms");
    const std::vector<logging::Entry> es = logging::entries();
    expect(!es.empty() && es.back().time > 0.0, "unset: log entries keep their time since the start");
    expect(!es.empty() && es.back().text == "clock probe took 12 ms", "unset: log texts as written");
  }
  // ---- set, in a child process ----
  const fs::path dir = fs::temp_directory_path() / "gridline_k534_switches";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir, ec);
  const fs::path trace = dir / "trace.txt", out = dir / "child.txt";
#ifdef _WIN32  // cmd.exe sets variables with a command of its own; it takes the outermost pair of quotes off
  const std::string cmd = "\"set \"GRIDLINE_DEV_STILL=1\"&& set \"GRIDLINE_DEV_I18N_TRACE=" + trace.string() + "\"&& \"" + std::string(argv[0]) +
                          "\" --child > \"" + out.string() + "\"\"";
#else
  const std::string cmd = "GRIDLINE_DEV_STILL=1 GRIDLINE_DEV_I18N_TRACE=\"" + trace.string() + "\" \"" + std::string(argv[0]) + "\" --child > \"" + out.string() + "\"";
#endif
  expect(std::system(cmd.c_str()) == 0, "the child ran");
  std::ifstream o(out);
  std::string line;
  std::getline(o, line);
  expect(line == "child still 1 log 1 load 0.000 peak 0.000 same 1", ("set: loads pinned at 0, texts unchanged (" + line + ")").c_str());
  std::ifstream t(trace);
  std::string all((std::istreambuf_iterator<char>(t)), std::istreambuf_iterator<char>());
  expect(all == "K-534 trace probe one\nK-534 trace probe two\n", "set: the trace lists the msgids asked for, sorted");
  fs::remove_all(dir, ec);
  return finish();
}
