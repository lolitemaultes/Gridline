// Gridline — an installed plugin's own interface inside the Gridline plugin (Linux, X11): the CLAP test
// plugin sits on a mixer track of the project Gridline.clap and Gridline.vst3 load; its interface opens
// in a window beside Gridline's and must get its timer there (K-594: the call that gives a program's
// interfaces their turns had no body in the plugin build, so nothing was drawn there). K-635: closing it, with its
// own window, with its effect or with Gridline's interface, must leave the program running.
// The macOS sister: testNestedInterfaces in test_plugin_build.cpp.
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "clap/Probe.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/Project.h"
#include "engine/Generators.h"
#include "host/Backend.h"
#include "host/Dylib.h"
#include "host/HostedPlugins.h"
#include "host/PluginScan.h"
#include "host/vst3/Vst3Editor.h"
#include <X11/Xlib.h>  // (last: its macros are names of ours)

using namespace gl;
namespace fs = std::filesystem;

namespace {

constexpr double kSr = 48000;
constexpr const char* kGain = "clap:org.gridline.test.gain";
Display* gD = nullptr;

// The test's own X server: no window ever shows on the user's screen.
struct Server {
  pid_t pid = -1;
  std::string display;
  Server() {
    int fds[2];
    if (pipe(fds) != 0) return;
    pid = fork();
    if (pid == 0) {
      close(fds[0]);
      prctl(PR_SET_PDEATHSIG, SIGTERM);  // (a test ended by its time limit leaves no server behind)
      if (const int null = open("/dev/null", O_WRONLY); null >= 0) dup2(null, 1), dup2(null, 2);
      const std::string fd = std::to_string(fds[1]);
      execlp("Xvfb", "Xvfb", "-displayfd", fd.c_str(), "-screen", "0", "1600x1200x24", "-nolisten", "tcp", static_cast<char*>(nullptr));
      _exit(127);
    }
    close(fds[1]);
    std::string num;
    pollfd p{fds[0], POLLIN, 0};
    for (char c = 0; pid > 0 && poll(&p, 1, 10000) > 0 && read(fds[0], &c, 1) == 1 && c != '\n';) num += c;
    close(fds[0]);
    if (!num.empty()) display = ":" + num;
  }
  ~Server() {
    if (pid <= 0) return;
    kill(pid, SIGTERM);
    waitpid(pid, nullptr, 0);
  }
};

// Gridline's plugin state holding a project with the test plugin twice on its first mixer track (or without them).
std::string stateOf(bool gains) {
  Song s = makeEmptySong();
  Document doc(s);
  for (int slot = 0; gains && slot < 2; ++slot) doc.setSlotPlugin(doc.song().mixer[1].id, slot, kGain);
  Json j = Json::makeObject();
  j.object["format"] = Json::makeString("gridline-plugin");
  j.object["version"] = Json::makeNumber(1);
  j.object["project"] = songToJson(doc.song());
  j.object["settings"] = Json::makeObject();
  j.object["macros"] = Json::makeArray();
  return host::base64Encode(jsonStringify(j, 0));
}

GridlineClapProbe* probe() {
  void* h = host::dl::loaded(GRIDLINE_CLAP_TESTPLUG);
  void* f = h ? host::dl::sym(h, "gridline_clap_probe") : nullptr;
  return f ? host::toFunction<GridlineClapProbe* (*)()>(f)() : nullptr;
}

// A window can go between two of the test's own questions about it; every other error ends the program, as in a DAW.
XErrorHandler gOtherErrors = nullptr;
int onError(Display* d, XErrorEvent* e) { return d == gD && e->error_code == BadWindow ? 0 : gOtherErrors(d, e); }

// Windows that belong to `owner` (the plugins' interfaces beside Gridline's), the one opened (and drawn) first in front.
std::vector<Window> windowsOf(Window owner) {
  std::vector<Window> out;
  Window r = 0, parent = 0, *kids = nullptr;
  unsigned n = 0;
  if (!XQueryTree(gD, DefaultRootWindow(gD), &r, &parent, &kids, &n)) return out;
  for (unsigned k = 0; k < n; ++k) {
    Window t = 0;
    if (XGetTransientForHint(gD, kids[k], &t) && t == owner) out.push_back(kids[k]);
  }
  if (kids) XFree(kids);
  std::sort(out.begin(), out.end());
  return out;
}
// Every hosted plugin opens its interface (again): a new value of the check's variable asks for it.
void askOpen() {
  static int n = 0;
  setenv("GRIDLINE_PLUGIN_OPEN_HOSTED", std::to_string(++n).c_str(), 1);
}
// The window's close button, as a window manager tells it.
void closeButton(Window w) {
  XEvent e{};
  e.xclient.type = ClientMessage;
  e.xclient.window = w;
  e.xclient.message_type = XInternAtom(gD, "WM_PROTOCOLS", False);
  e.xclient.format = 32;
  e.xclient.data.l[0] = static_cast<long>(XInternAtom(gD, "WM_DELETE_WINDOW", False));
  XSendEvent(gD, w, False, NoEventMask, &e);
  XFlush(gD);
}

// A block of sound, as a DAW asks for them all the time (a plugin taken out goes once the sound has moved on).
std::function<void()> gSound;

// Turns of the plugin's interface, as a program's frames give them, until `done` (at most `seconds`).
template <class F>
bool turns(host::Editor& e, host::Backend& b, double seconds, F&& done) {
  const auto t0 = std::chrono::steady_clock::now();
  while (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < seconds) {
    if (gSound) gSound();
    e.idle();
    b.idle();
    vst3::runLoop()->pump();  // (a VST3 interface gets its timer from the program's run loop)
    if (done()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(8));
  }
  return false;
}

void testInside(const std::string& what, const std::string& type, const std::string& before, const std::string& after) {
  auto name = [&](const std::string& s) { return what + ": " + s; };
  const std::string data = before + stateOf(true) + after;
  askOpen();
  auto gen = createGenerator(type);
  PluginState st = defaultPluginState(type);
  st.data = data;
  if (gen) gen->prepareHost(st, kSr);
  host::HostedInstance* hi = gen ? host::hostedInstance(gen.get()) : nullptr;
  expect(hi && hi->backend()->hasEditor(), name("Gridline loads, with its interface").c_str());
  if (!hi) return;
  host::Backend& b = *hi->backend();
  gSound = [&gen, &st] {
    ProcessContext ctx;
    ctx.sampleRate = kSr;
    ctx.tempo = 120;
    ctx.ppq = 96;
    ChannelAux none;
    std::vector<float> l(512, 0.f), r(512, 0.f);
    gen->process(st, none, ctx, l.data(), r.data(), 512);
  };
  std::unique_ptr<host::Editor> e = b.createEditor();
  int w = 1280, h = 800;
  if (e) e->size(w, h);
  const Window win = XCreateSimpleWindow(gD, DefaultRootWindow(gD), 0, 0, static_cast<unsigned>(w), static_cast<unsigned>(h), 0, 0, 0);
  XMapWindow(gD, win);
  XSync(gD, False);
  if (e) e->requestResize = [](int, int) { return true; };
  const bool open = e && e->attach(reinterpret_cast<void*>(static_cast<uintptr_t>(win)));
  expect(open, name("its interface opens in the host's window").c_str());
  GridlineClapProbe* p = nullptr;
  auto left = [&](size_t n) { return turns(*e, b, 30, [&] { return windowsOf(win).size() == n; }); };
  auto ticks = [&](int n) {
    const int from = p->uiTicks;
    return turns(*e, b, 30, [&] { return p->uiTicks >= from + n; });
  };
  const bool ready = open && left(2) && (p = probe()) != nullptr;
  expect(ready, name("the two plugins on its mixer track open their own interfaces").c_str());
  if (ready) {
    // (its timer asks for 50 ms: ten calls of each take half a second on a quick machine)
    expect(ticks(20), name("their interfaces get their timer").c_str());
    // Closed with their own buttons, the one drawn first or the one drawn last before the other; six times over.
    for (int round = 0; round < 6; ++round) {
      const bool firstDrawn = round % 2 == 0;
      const std::string how = std::string(firstDrawn ? "the one drawn first" : "the one drawn last") + ", round " + std::to_string(round + 1);
      if (round > 0) askOpen();
      const bool two = left(2) && ticks(2);
      expect(two, name("both are open: " + how).c_str());
      if (!two) break;
      closeButton(windowsOf(win)[firstDrawn ? 0 : 1]);
      expect(left(1) && ticks(3), name("closed, and the other still gets its timer: " + how).c_str());
      closeButton(windowsOf(win)[0]);
      expect(left(0), name("closed as well: " + how).c_str());
    }
    // The plugins go while their windows are open (another project, a deleted effect).
    askOpen();
    expect(left(2) && ticks(2), name("both are open before their effects go").c_str());
    b.setState(before + stateOf(false) + after);
    expect(left(0), name("the effects go, and their windows with them").c_str());
    const int gone = p->uiTicks;
    turns(*e, b, 0.3, [] { return false; });
    expect(p->uiTicks == gone, name("... and nothing calls them any more").c_str());
    b.setState(data);
    askOpen();
    expect(left(2) && ticks(2), name("back in the project, both open again").c_str());
    e.reset();
    XSync(gD, False);
    expect(windowsOf(win).empty(), name("Gridline's interface closes, and both windows with it").c_str());
    const int closed = p->uiTicks;
    for (int k = 0; k < 30; ++k) {
      b.idle();
      vst3::runLoop()->pump();
      std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    expect(p->uiTicks == closed, name("... and their timers have stopped").c_str());
  }
  e.reset();
  gSound = nullptr;
  gen.reset();
  XDestroyWindow(gD, win);
  XSync(gD, False);
}

}  // namespace

int main() {
  XInitThreads();
  test::hermeticTestEnv("nested-interface");
  Server x;
  if (x.display.empty()) {
    std::printf("# no Xvfb: skipped\n");
    return 77;
  }
  setenv("DISPLAY", x.display.c_str(), 1);
  setenv("GRIDLINE_TEST_GAIN_GUI", "1", 1);
  setenv("GRIDLINE_TEST_PLAIN_GUI", "1", 1);
  gD = XOpenDisplay(nullptr);
  expect(gD != nullptr, "the test's own X server");
  if (!gD) return finish();
  gOtherErrors = XSetErrorHandler(onError);
  // The list of installed plugins the Gridline plugin reads (the program's, hermetic here).
  host::ScanCache cache(fs::path(std::getenv("XDG_CONFIG_HOME")).append("gridline").append("plugin-cache.json").string());
  const host::ScanResult gain = host::findFormat("clap")->scanInProcess(GRIDLINE_CLAP_TESTPLUG);
  cache.put(gain);
  fs::create_directories(fs::path(cache.file()).parent_path());
  expect(gain.ok && cache.save(), "the test plugin is on the list of installed plugins");
  const host::ScanResult c = host::findFormat("clap")->scanInProcess(GRIDLINE_PLUGIN_CLAP);
  const host::ScanResult v = host::findFormat("vst3")->scanInProcess(GRIDLINE_PLUGIN_VST3);
  expect(c.ok && v.ok, "Gridline.clap and Gridline.vst3 are plugins");
  host::registerScanResult(gain), host::registerScanResult(c), host::registerScanResult(v);
  testInside("Gridline.clap", "clap:org.gridline.gridline", "clap1:", "");
  testInside("Gridline.vst3", "vst3:47524944" "4C494E45" "504C5547" "00000001", "vst3s1:", ":");
  XCloseDisplay(gD);
  return finish();
}
