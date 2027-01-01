// K-789: the step between "downloaded" and "the new version runs". Gridline quits for an update only
// when something runs that starts it again; an update that did not install is a failed attempt and is
// not tried again at every start; and on Windows the watcher really runs: the system's cmd.exe and
// PowerShell, a stand-in setup and a stand-in Gridline (copies of this program), in folders with
// spaces, an apostrophe, an umlaut, &, (, %, ! and ^.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>
#include "Check.h"
#include "core/Platform.h"
#include "core/UpdateApply.h"
#include "core/UpdateFlow.h"
#include "core/UpdateVerify.h"
#if defined(_WIN32)
#include <windows.h>
#endif

using namespace gl::update;
using namespace gl::update::flow;
namespace ap = gl::update::apply;
namespace fs = std::filesystem;

namespace {

constexpr int64_t T0 = 1764300000;
const char* kSetup = "Gridline-0.9.0-windows-x64-installer.exe";
bool isWine() {
#if defined(_WIN32)
  return GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
#else
  return false;
#endif
}
// (Wine's cmd.exe reads a % inside a value as the start of another name; Windows' does not.)
std::string folderName() { return std::string("J\xC3\xBCrgen O'Brien & Co (100") + (isWine() ? "" : "%") + " !new^)"; }

std::string readFile(const fs::path& p) {
  std::error_code ec;
  if (!fs::is_regular_file(p, ec)) return {};
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
void writeFile(const fs::path& p, const std::string& s) {
  fs::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out << s;
}

// What the copies of this program do, by their name; they read what they need from files beside them (a
// program started with raised rights does not get this one's environment).
int standIn(const std::string& self, const std::vector<std::string>& args) {
  const fs::path p = fs::u8path(self), dir = p.parent_path();
  if (p.filename().u8string() == kSetup) {
    std::string s;
    for (const std::string& a : args) s += a + "\n";
    std::error_code ec;
    s += fs::exists(fs::u8path(readFile(dir / "old-lock.txt")), ec) ? "the old version still runs\n" : "alone\n";
    writeFile(dir / "setup-args.txt", s);
    const int code = std::atoi(readFile(dir / "setup-mode.txt").c_str());
    if (code == 0) writeFile(fs::u8path(readFile(dir / "setup-target.txt")) / "version.txt", "0.9.0");
    return code;
  }
  if (p.filename().u8string() == "gridline-app.exe") {
    std::string s = "version " + readFile(dir / "version.txt") + "\n";
    for (const std::string& a : args) s += a + "\n";
    writeFile(dir / "started.tmp", s);
    std::error_code ec;
    fs::rename(dir / "started.tmp", dir / "started.txt", ec);
    return 0;
  }
  if (args.size() == 2 && args[0] == "--old-gridline") {  // runs for a while, like a Gridline that is still closing
    writeFile(fs::u8path(args[1]), "here");
    std::this_thread::sleep_for(std::chrono::seconds(3));
    std::error_code ec;
    fs::remove(fs::u8path(args[1]), ec);
    return 0;
  }
  return -1;
}

struct Rig {
  fs::path root, config, app;
  std::string body = "a setup";
  Env env;
  Rig(const fs::path& base, const std::string& name, InstallKind kind) {
    root = base / fs::u8path(name) / fs::u8path(folderName());
    config = root / "config";
    app = root / "Program Files" / "Gridline";
    fs::create_directories(config);
    fs::create_directories(app);
    writeFile(config / "settings.json", "{}");
    writeFile(app / "version.txt", "0.8.0");
    env.configDir = config.u8string();
    env.settingsPath = (config / "settings.json").u8string();
    env.currentVersion = "0.8.0";
    env.install.kind = kind;
    env.install.target = app.u8string();
    env.target = Target("windows", "x86_64");
    env.now = [] { return T0; };
    env.pid = 999999;
    env.run = [](const std::vector<std::string>&, double, std::string* out) {
      if (out) *out = "Gridline 0.9.0\n";
      return 0;
    };
    env.sleep = [](double) {};
    env.elevate = false;
  }
  std::string updates() const { return ap::updatesDir(config.u8string()); }
  // A release with one file, without a network.
  Snapshot run(const std::string& asset) {
    const std::string sums = "Gridline-0.9.0-SHA256SUMS";
    env.fetch = [this, asset, sums](const std::string& url, const std::string&, int) {
      HttpResult r;
      r.status = 200;
      if (url == "fake://sums") r.body = sha256Hex(body) + "  " + asset + "\n";
      else
        r.body = "{\"tag_name\":\"v0.9.0\",\"name\":\"Gridline 0.9.0\",\"assets\":[{\"name\":\"" + asset +
                 "\",\"browser_download_url\":\"fake://file\",\"size\":" + std::to_string(body.size()) + "},{\"name\":\"" + sums +
                 "\",\"browser_download_url\":\"fake://sums\",\"size\":1}]}";
      return r;
    };
    env.download = [this](const std::string&, const std::string& path, const std::function<void(int64_t, int64_t)>&, const std::atomic<bool>*, int,
                          std::string*) {
      writeFile(fs::u8path(path), body);
      return true;
    };
    Flow f(env);
    f.start();
    f.wait();
    const Snapshot s = f.snapshot();
    std::printf("# %s (%s)\n", outcomeId(s.outcome), s.message.c_str());
    return s;
  }
};

ap::Phase phase(const Rig& g) {
  ap::Journal j;
  return ap::readJournal(g.updates(), j) ? j.phase : ap::Phase::None;
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> args;
  for (int i = 1; i < argc; ++i) args.push_back(argv[i]);
  const std::string self = gl::platform::executablePath();
  if (const int code = standIn(self, args); code != -1) return code;

  const fs::path base = fs::temp_directory_path() / ("gl-k789-" + std::to_string(gl::platform::processId()));
  std::error_code ec;

  // ---- a watcher that cannot start: this version goes on, and the update waits (every system)
  {
    Rig g(base, "no-watcher-setup", InstallKind::WindowsInstaller);
    fs::create_directories(fs::u8path(g.updates()) / "watcher.cmd" / "x");  // a folder where the script belongs
    fs::create_directories(fs::u8path(g.updates()) / "watcher.sh" / "x");
    const Snapshot s = g.run(kSetup);
    expect(s.outcome == Outcome::Failed, "the watcher cannot start: Gridline does not quit for the update (setup)");
    std::string why;
    expect(!ap::mayTry(g.updates(), "0.9.0", T0 + 60, &why) && phase(g) == ap::Phase::None, "... it is a failed attempt, not tried again at the next start");
    ap::Failure f;
    expect(ap::readFailure(g.updates(), f) && f.kind == "install" && !f.noticeShown, "... and the user is told");
    expect(ap::mayTry(g.updates(), "0.9.0", T0 + 2 * 3600), "... it is tried again later");
  }
  {
    Rig g(base, "no-watcher-file", InstallKind::AppImage);
    g.env.target = Target("linux", "x86_64");
    const fs::path image = g.app / "Gridline.AppImage";
    writeFile(image, "the old program");
    g.env.install.target = image.u8string();
    g.body = "the new program";
    fs::create_directories(fs::u8path(g.updates()) / "watcher.cmd" / "x");
    fs::create_directories(fs::u8path(g.updates()) / "watcher.sh" / "x");
    const Snapshot s = g.run("Gridline-0.9.0-linux-x86_64.AppImage");
    expect(s.outcome == Outcome::Failed && readFile(image) == "the old program", "the watcher cannot start: the old program is put back and goes on (one file)");
    expect(!ap::mayTry(g.updates(), "0.9.0", T0 + 60) && phase(g) == ap::Phase::None, "... and it waits like any failed update");
  }
  // ---- the update was handed on, and the old version runs again: a failed attempt, once
  for (const char* code : {"", "5\r\n", "0\r\n", "1223 \r\n"}) {
    Rig g(base, std::string("still-old-") + std::to_string(std::atoi(code)) + (*code ? "" : "none"), InstallKind::WindowsInstaller);
    ap::Journal j;
    j.phase = ap::Phase::Swapped;
    j.from = "0.8.0";
    j.to = "0.9.0";
    j.kind = "windows-setup";
    j.mode = "none";
    ap::writeJournal(g.updates(), j);
    if (*code) writeFile(fs::u8path(g.updates()) / "setup-exit-0.9.0", code);
    ap::recover(g.updates(), "0.8.0", g.env.settingsPath, ap::FileOps{}, T0);
    ap::Failure f;
    const bool have = ap::readFailure(g.updates(), f);
    const bool refused = std::atoi(code) == 1223;
    std::printf("# setup exit '%d': %s, %s\n", std::atoi(code), f.kind.c_str(), f.reason.c_str());
    expect(have && f.version == "0.9.0" && f.kind == (refused ? "cancelled" : "install") && !ap::mayTry(g.updates(), "0.9.0", T0 + 60) && phase(g) == ap::Phase::None,
           "the old version runs after the setup: counted as a failure, the next start does not begin it again");
    if (std::atoi(code) == 5) expect(f.reason.find("exit code 5") != std::string::npos, "... with the setup's exit code");
    const int count = f.count;
    ap::recover(g.updates(), "0.8.0", g.env.settingsPath, ap::FileOps{}, T0 + 10);
    ap::readFailure(g.updates(), f);
    expect(f.count == count, "... and counted once");
    ap::recover(g.updates(), "0.9.0", g.env.settingsPath, ap::FileOps{}, T0 + 20);
    ap::Failure none;
    ap::readFailure(g.updates(), none);
    expect(none.version.empty(), "... and forgotten once the new version runs after all");
  }

#if defined(_WIN32)
  // ---- the real watcher
  gl::platform::Process bare;
  expect(bare.start("cmd.exe", {"cmd.exe", "/c", "exit", "7"}) && bare.wait(30) && bare.status().code == 7, "Windows: a system program starts by its name alone");
  struct Case {
    const char* name;
    int exit;
    bool elevate;
  };
  std::vector<Case> cases = {{"ok", 0, false}, {"fails", 5, false}, {"refused", 1223, false}};
  // The real permission step only on the build servers (their account has raised rights and is not asked).
  if (!isWine() && std::getenv("GITHUB_ACTIONS")) cases.push_back({"raised rights", 0, true});
  for (const Case& c : cases) {
    Rig g(base, std::string("watch ") + c.name, InstallKind::WindowsInstaller);
    const fs::path downloads = fs::u8path(g.updates()) / "downloads", program = g.app / "gridline-app.exe", lock = g.root / "old running";
    fs::create_directories(downloads);
    writeFile(downloads / "setup-mode.txt", std::to_string(c.exit));
    writeFile(downloads / "setup-target.txt", g.app.u8string());
    writeFile(downloads / "old-lock.txt", lock.u8string());
    fs::copy_file(fs::u8path(self), program, ec);
    gl::platform::Process old;
    old.start(self, {self, "--old-gridline", lock.u8string()});
    for (int i = 0; i < 100 && !fs::exists(lock, ec); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    g.env.pid = old.pid();
    g.env.elevate = c.elevate;
    g.body = readFile(fs::u8path(self));
    // The program's own arguments (a project that was double-clicked) reach the new start.
    const std::string song = (g.root / "a song & more.gridline").u8string();
    ap::Journal j;
    j.to = "0.9.0";
    j.from = "0.8.0";
    j.kind = "windows-setup";
    j.mode = "none";
    j.phase = ap::Phase::Swapped;
    j.staged = (downloads / kSetup).u8string();
    writeFile(downloads / kSetup, g.body);
    ap::writeJournal(g.updates(), j);
    std::string err;
    const bool ok = ap::startWatcher(g.updates(), g.env.pid, j, 5, {program.u8string(), song}, &err, c.elevate);
    if (!ok) std::printf("# %s\n", err.c_str());
    expect(ok, (std::string("Windows watcher: it runs (") + c.name + ")").c_str());
    for (int i = 0; i < 1200 && ok && !fs::exists(g.app / "started.txt", ec); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    old.wait(20);
    const std::string setupSaw = readFile(downloads / "setup-args.txt"), started = readFile(g.app / "started.txt");
    std::printf("# setup saw:\n%s# started:\n%s", setupSaw.c_str(), started.c_str());
    expect(setupSaw.find("/VERYSILENT\n") != std::string::npos && setupSaw.find("alone\n") != std::string::npos,
           "Windows watcher: the setup runs silently, once the old version has ended");
    expect(setupSaw.find("/LOG=" + (fs::u8path(g.updates()) / "setup.log").make_preferred().u8string() + "\n") != std::string::npos,
           "Windows watcher: ... and its log goes into the update folder, whatever the folder's name");
    expect(started == std::string("version ") + (c.exit == 0 ? "0.9.0" : "0.8.0") + "\n" + song + "\n",
           "Windows watcher: then Gridline starts, with the song it was opened with");
    expect(std::atoi(readFile(fs::u8path(g.updates()) / "setup-exit-0.9.0").c_str()) == c.exit && fs::exists(fs::u8path(g.updates()) / "setup-exit-0.9.0", ec),
           "Windows watcher: the setup's exit code is kept");
    ap::recover(g.updates(), c.exit == 0 ? "0.9.0" : "0.8.0", g.env.settingsPath, ap::FileOps{}, T0);
    ap::Failure f;
    ap::readFailure(g.updates(), f);
    expect(c.exit == 0 ? phase(g) == ap::Phase::Trial : phase(g) == ap::Phase::None && f.kind == (c.exit == 1223 ? "cancelled" : "install"),
           "Windows watcher: the next start knows how it went");
  }
#endif
  std::this_thread::sleep_for(std::chrono::milliseconds(300));  // (the stand-ins have ended)
  fs::remove_all(base, ec);
  return finish();
}
