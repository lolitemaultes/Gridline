// Gridline - K-703 (Linux): the shared memory of a killed Gridline (/dev/shm/glsb.<process>.<number>).
//   1. leftovers with this process's own number stop no plugin, and are not touched while they are new;
//   2. a plugin whose process refuses to start, or that is closed, leaves nothing behind;
//   3. the sweep takes only old regular files of that name whose process is gone.
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "Check.h"
#include "Hermetic.h"
#include "host/Backend.h"
#include "host/PluginScan.h"
#include "host/sandbox/Sandbox.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {
const std::string kShm = "/dev/shm", kOwn = "glsb." + std::to_string(::getpid()) + ".";

std::set<std::string> own() {
  std::set<std::string> v;
  for (const auto& e : fs::directory_iterator(kShm))
    if (const std::string n = e.path().filename().string(); n.rfind(kOwn, 0) == 0) v.insert(n);
  return v;
}
void file(const std::string& path, int secondsOld) {
  std::ofstream(path) << "x";
  timespec t[2] = {{::time(nullptr) - secondsOld, 0}, {::time(nullptr) - secondsOld, 0}};
  ::utimensat(AT_FDCWD, path.c_str(), t, 0);
}
}  // namespace

int main() {
  gl::test::hermeticTestEnv("k703");
  const host::Format* f = host::findFormat("clap");
  const host::ScanResult r = f ? f->scanInProcess(GRIDLINE_CLAP_HEAVYPLUG) : host::ScanResult{};
  expect(r.ok && !r.classes.empty(), "the CLAP test plugin is found");
  if (!r.ok || r.classes.empty()) return finish();
  const auto start = [&](std::string& err) {
    return host::createSandboxBackend(GRIDLINE_CLI_EXE, "clap", GRIDLINE_CLAP_HEAVYPLUG, r.classes[0].uid, &err, "test");
  };

  // ---- 1
  const std::set<std::string> left = {kOwn + "0", kOwn + "1", kOwn + "2"};
  for (const std::string& n : left) file(kShm + "/" + n, 0);
  std::string err;
  {
    const auto b = start(err);
    expect(b != nullptr, (std::string("leftovers with this process's number do not stop the first plugin (") + err + ")").c_str());
    const auto second = start(err);
    expect(second != nullptr && own() == left, "nor the next one, and running plugins keep no name");
  }
  expect(own() == left, "closed: the leftovers are as they were (new ones may belong to someone)");
  for (const std::string& n : left) ::unlink((kShm + "/" + n).c_str());

  // ---- 2
  ::setenv("GRIDLINE_SANDBOX_TEST_PROTOCOL", "4", 1);
  err.clear();
  const bool refused = !start(err);
  ::unsetenv("GRIDLINE_SANDBOX_TEST_PROTOCOL");
  expect(refused && own().empty(), (std::string("a plugin process that refuses to start leaves nothing behind (") + err + ")").c_str());

  // ---- 3
  const std::string dir = (fs::temp_directory_path() / ("k703_" + std::to_string(::getpid()))).string();
  fs::create_directories(dir);
  const pid_t gone = ::fork();
  if (gone == 0) ::_exit(0);
  ::waitpid(gone, nullptr, 0);
  const pid_t runs = ::fork();
  if (runs == 0) {
    ::pause();
    ::_exit(0);
  }
  const std::string g = std::to_string(gone), here = std::to_string(::getpid());
  const std::set<std::string> take = {"glsb." + g + ".0", "glsb." + g + ".12", "glsb." + here + ".7"};
  const std::set<std::string> keep = {"glsb." + std::to_string(runs) + ".0", "glsb.1.0", "glsb." + g + ".x", "glsb." + g, "glsb.." + g, "glsb.0.1", "glsb.-1.1",
                                      "glsb." + g + ".1.2", "glsb.99999999999.0", "xglsb." + g + ".0", "other"};
  for (const std::string& n : take) file(dir + "/" + n, 120);
  for (const std::string& n : keep) file(dir + "/" + n, 120);
  file(dir + "/glsb." + g + ".5", 5);
  fs::create_directory(dir + "/glsb." + g + ".6");
  fs::create_symlink(dir + "/other", dir + "/glsb." + g + ".7");
  expect(host::sandboxSweepBlocks(dir + "/none") == 0, "a folder that is not there is no error");
  const size_t n = host::sandboxSweepBlocks(dir);
  bool right = n == take.size();
  for (const std::string& t : take) right = right && !fs::exists(dir + "/" + t);
  expect(right, "old ones whose process is gone are taken away, and those with this process's number");
  bool kept = fs::exists(dir + "/glsb." + g + ".5") && fs::is_directory(dir + "/glsb." + g + ".6") && fs::is_symlink(dir + "/glsb." + g + ".7");
  for (const std::string& t : keep) kept = kept && fs::exists(dir + "/" + t);
  expect(kept, "a running process's, a new one, a folder, a link and any other name stay");
  ::kill(runs, SIGKILL);
  ::waitpid(runs, nullptr, 0);
  fs::remove_all(dir);
  return finish();
}
