// Gridline - K-559: files dragged out of Gridline on X11 (app/DragOutX11.cpp), received by windows of this test that
// answer as other programs and plugins do: a drop, a refusal, a target that wants to move the file, one that never
// answers, one that goes away, an interface docked inside a window of Gridline's own, Escape, several files.
#include "app/DragOut.h"  // before Xlib, whose macros (None, ...) break Gridline's headers
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "Check.h"
#include "Hermetic.h"

namespace {

using gl::dragout::Source;
using Clock = std::chrono::steady_clock;
double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }
void ms(int n) { std::this_thread::sleep_for(std::chrono::milliseconds(n)); }
int ignore(Display*, XErrorEvent*) { return 0; }

// A window that takes drags, on a connection and a thread of its own (another program).
struct Receiver {
  enum How { Takes, Refuses, Moves, Silent, AsksDelete };
  Display* d;
  Window w;
  How how;
  std::mutex m;
  std::string log, data;  // "EPLD": enter, position, leave, drop; the list received
  int x = 0, y = 0;
  bool copyOffered = true, refusedDelete = false;
  std::atomic<bool> stop{false};
  std::thread t;
  Atom a(const char* n) const { return XInternAtom(d, n, False); }
  Receiver(How h, int px, int py, unsigned sz, Window parent = 0) : d(XOpenDisplay(nullptr)), how(h) {
    XSetWindowAttributes at{};
    at.override_redirect = True, at.background_pixel = 0x5A6470;
    w = XCreateWindow(d, parent ? parent : DefaultRootWindow(d), px, py, sz, sz, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixel, &at);
    const long v = 5;
    XChangeProperty(d, w, a("XdndAware"), XA_ATOM, 32, PropModeReplace, reinterpret_cast<const unsigned char*>(&v), 1);
    XMapRaised(d, w);
    XSync(d, False);
    t = std::thread([this] { run(); });
  }
  void end() {
    stop = true;
    if (t.joinable()) t.join();
    if (d) XDestroyWindow(d, w), XCloseDisplay(d), d = nullptr;
  }
  ~Receiver() { end(); }
  std::string got() {
    std::lock_guard<std::mutex> lock(m);
    std::string s;
    for (char c : log)
      if (s.empty() || s.back() != c) s += c;  // (one P for any number of positions)
    return s;
  }
  std::string list() {
    std::lock_guard<std::mutex> lock(m);
    return data;
  }
  void reply(Window to, const char* type, long l1, long l4) {
    XEvent e{};
    e.xclient.type = ClientMessage, e.xclient.window = to, e.xclient.message_type = a(type), e.xclient.format = 32;
    e.xclient.data.l[0] = static_cast<long>(w), e.xclient.data.l[1] = l1, e.xclient.data.l[4] = l4;
    if (!std::strcmp(type, "XdndFinished")) e.xclient.data.l[2] = l4;
    XSendEvent(d, to, False, NoEventMask, &e);
    XFlush(d);
  }
  void run() {
    Window from = 0;
    while (!stop) {
      while (XPending(d)) {
        XEvent e;
        XNextEvent(d, &e);
        std::lock_guard<std::mutex> lock(m);
        const Atom act = a(how == Moves ? "XdndActionMove" : "XdndActionCopy");
        if (e.type == ClientMessage) {
          const Atom ty = e.xclient.message_type;
          from = static_cast<Window>(e.xclient.data.l[0]);
          if (ty == a("XdndEnter")) log += 'E';
          if (ty == a("XdndLeave")) log += 'L';
          if (ty == a("XdndPosition")) {
            log += 'P';
            x = static_cast<int>(e.xclient.data.l[2] >> 16 & 0xFFFF), y = static_cast<int>(e.xclient.data.l[2] & 0xFFFF);
            copyOffered = copyOffered && static_cast<Atom>(e.xclient.data.l[4]) == a("XdndActionCopy");
            if (how != Silent) reply(from, "XdndStatus", how == Refuses ? 0 : 1, how == Refuses ? 0 : static_cast<long>(act));
          }
          if (ty == a("XdndDrop")) {
            log += 'D';
            XConvertSelection(d, a("XdndSelection"), a(how == AsksDelete ? "DELETE" : "text/uri-list"), a("K559"), w, CurrentTime);
          }
        } else if (e.type == SelectionNotify) {
          Atom type = 0;
          int format = 0;
          unsigned long n = 0, left = 0;
          unsigned char* p = nullptr;
          if (e.xselection.property) {
            XGetWindowProperty(d, w, a("K559"), 0, 65536, True, AnyPropertyType, &type, &format, &n, &left, &p);
            if (p) data.assign(reinterpret_cast<char*>(p), n), XFree(p);
          } else {
            refusedDelete = true;
          }
          reply(from, "XdndFinished", 1, static_cast<long>(act));
        }
      }
      ms(1);
    }
  }
};

// ---- the test's own X server
pid_t gXvfb = -1;
std::string startXvfb() {
  int fds[2];
  if (pipe(fds) != 0) return {};
  gXvfb = fork();
  if (gXvfb == 0) {
    close(fds[0]);
    const int null = open("/dev/null", O_WRONLY);
    if (null >= 0) dup2(null, 2);  // its notes on display numbers already in use
    const std::string fd = std::to_string(fds[1]);
    execlp("Xvfb", "Xvfb", "-displayfd", fd.c_str(), "-screen", "0", "2560x1440x24", "-nolisten", "tcp", static_cast<char*>(nullptr));
    _exit(127);
  }
  close(fds[1]);
  if (gXvfb < 0) {
    close(fds[0]);
    return {};
  }
  std::string num;
  pollfd p{fds[0], POLLIN, 0};
  for (int waited = 0; waited < 10000;) {
    if (poll(&p, 1, 200) > 0) {
      char c = 0;
      if (read(fds[0], &c, 1) != 1) break;
      if (c == '\n') break;
      num += c;
    } else {
      waited += 200;
    }
  }
  close(fds[0]);
  return num.empty() ? std::string() : ":" + num;
}
void stopXvfb() {
  if (gXvfb > 0) {
    kill(gXvfb, SIGTERM);
    waitpid(gXvfb, nullptr, 0);
    gXvfb = -1;
  }
}

Display* gD = nullptr;
Window gOurs = 0;
bool ours(unsigned long w) { return w == gOurs; }
void point(int x, int y) {
  XWarpPointer(gD, 0, DefaultRootWindow(gD), 0, 0, 0, 0, x, y);
  XSync(gD, False);
}

}  // namespace

// --receive <x> <y> <size> <t|r|m|s> <window id of the parent, 0: none>: a receiving window for k559_drag_out_app.py; what
// it hears and gets goes to stdout, until stdin ends.
int receive(char** v) {
  const std::string hows = "trms";
  Receiver r(static_cast<Receiver::How>(hows.find(v[3][0])), std::atoi(v[0]), std::atoi(v[1]), static_cast<unsigned>(std::atoi(v[2])), std::strtoul(v[4], nullptr, 0));
  std::string was;
  for (pollfd p{0, POLLIN, 0}; poll(&p, 1, 5) == 0;) {
    const std::string now = r.got() + " " + r.list();
    if (now != was) std::printf("%s\n", now.substr(0, now.find('\r')).c_str()), std::fflush(stdout);
    was = now;
  }
  return 0;
}

int main(int argc, char** argv) {
  XInitThreads();
  XSetErrorHandler(ignore);
  if (argc == 7 && !std::strcmp(argv[1], "--receive")) return receive(argv + 2);
  const std::string dir = gl::test::hermeticTestEnv("k559");
  const std::string display = startXvfb();  // never the user's screen: the test moves the pointer
  if (display.empty()) {
    std::printf("# no Xvfb: skipped\n");
    return 77;
  }
  setenv("DISPLAY", display.c_str(), 1);
  struct Server {
    ~Server() { stopXvfb(); }
  } server;
  gD = XOpenDisplay(nullptr);
  expect(gD != nullptr, "the test's own X server");
  if (!gD) return finish();
  const std::string one = dir + "/Kick 100% \xC3\xBC.wav", two = dir + "/b#2;.mid";
  std::ofstream(one) << "x";
  std::ofstream(two) << "y";
  expect(gl::dragout::uriList({"/a b/\xC3\xBC%.wav", "/c.mid"}) == "file:///a%20b/%C3%BC%25.wav\r\nfile:///c.mid\r\n", "names with spaces and accents");

  gOurs = XCreateSimpleWindow(gD, DefaultRootWindow(gD), 0, 0, 400, 400, 0, 0, 0);
  XSetWindowAttributes at{};
  at.override_redirect = False;
  XChangeWindowAttributes(gD, gOurs, CWOverrideRedirect, &at);
  const long v5 = 5;  // (SDL's windows take drags too: never Gridline's own)
  XChangeProperty(gD, gOurs, XInternAtom(gD, "XdndAware", False), XA_ATOM, 32, PropModeReplace, reinterpret_cast<const unsigned char*>(&v5), 1);
  XMapWindow(gD, gOurs);
  XSync(gD, False);
  std::unique_ptr<Source> s = gl::dragout::makeX11Source(ours);
  expect(s != nullptr, "an X11 drag source");
  if (!s) return finish();
  const std::vector<std::string> files{one, two};
  bool down = false;
  double slowest = 0;
  auto over = [&](int x, int y, int frames = 20) {
    Source::Over o = Source::Over::Nothing;
    for (int k = 0; k < frames; ++k) {
      point(x, y + k % 2);
      const auto t = Clock::now();
      o = s->hover(files, down);
      slowest = std::max(slowest, since(t));
      ms(5);
    }
    return o;
  };
  auto gone = [&](Receiver& r, char last, double limit = 3) {
    for (const auto t = Clock::now(); since(t) < limit; ms(5))
      if (const std::string g = r.got(); !g.empty() && g.back() == last) return true;
    return false;
  };
  auto listed = [&](Receiver& r) {
    for (const auto t = Clock::now(); since(t) < 3; ms(5))
      if (!r.list().empty()) return r.list();
    return r.list();
  };

  {
    Receiver r(Receiver::Takes, 600, 100, 200);
    expect(over(200, 200) == Source::Over::Gridline && r.got().empty(), "over Gridline: its own drag, nobody told");
    expect(over(1200, 900) == Source::Over::Nothing, "over the desktop: nothing");
    expect(over(700, 200) == Source::Over::Target && s->accepted(), "over a window that takes files: it says yes");
    expect(r.got() == "EP" && r.x == 700 && (r.y == 200 || r.y == 201) && r.copyOffered, "it hears of the drag and its place; only a copy is offered");
    expect(over(200, 200) == Source::Over::Gridline && gone(r, 'L') && !s->accepted(), "back over Gridline: it hears the drag left");
    over(700, 200);
    s->drop();
    expect(listed(r) == gl::dragout::uriList(files), "dropped: it gets both files");
    expect(r.got() == "EPLEPD", "... once");
    ms(50);
    over(700, 200);
    s->cancel();
    expect(gone(r, 'L') && r.got() == "EPLEPDEPL", "Escape: it hears the drag left, nothing is dropped");
  }
  {
    Receiver r(Receiver::Refuses, 600, 100, 200);
    expect(over(700, 200) == Source::Over::Target && !s->accepted(), "a window that refuses");
    s->drop();
    expect(gone(r, 'L') && r.got() == "EPL", "... gets no drop");
  }
  {
    Receiver r(Receiver::Moves, 600, 100, 200);
    over(700, 200);
    expect(!s->accepted(), "a window that wants to move the file: refused");
    s->drop();
    expect(gone(r, 'L') && r.got() == "EPL" && std::filesystem::exists(one) && std::filesystem::exists(two), "... no drop, and the files stay");
  }
  {
    Receiver r(Receiver::AsksDelete, 600, 100, 200);
    over(700, 200);
    s->drop();
    for (const auto t = Clock::now(); since(t) < 3 && !r.refusedDelete;) ms(5);
    expect(r.refusedDelete && std::filesystem::exists(one), "a request to delete the original is refused, the file stays");
  }
  {
    Receiver r(Receiver::Silent, 600, 100, 200);
    slowest = 0;
    over(700, 200, 60);
    const auto t = Clock::now();
    s->drop();
    const double d = since(t);
    expect(gone(r, 'L') && r.got() == "EPL" && !s->accepted(), "a window that never answers: no drop");
    std::printf("# slowest look %.1f ms, drop %.1f ms\n", slowest * 1000, d * 1000);
    expect(slowest < 0.1 && d < 0.1, "... and nothing waits for it");
  }
  {
    Receiver r(Receiver::Takes, 600, 100, 200);
    over(700, 200);
    r.end();  // the plugin is gone
    s->drop();
    expect(over(700, 200) == Source::Over::Nothing, "a window that went away: nothing is held up");
  }
  {
    Receiver r(Receiver::Takes, 50, 50, 200, gOurs);
    expect(over(300, 300) == Source::Over::Gridline, "beside an interface docked inside Gridline: Gridline's");
    expect(over(150, 150) == Source::Over::Target && s->accepted(), "over the docked interface: the plugin's");
    s->drop();
    expect(listed(r) == gl::dragout::uriList(files) && r.got() == "EPD", "... it gets the files");
  }
  const auto t = Clock::now();
  s.reset();
  expect(since(t) < 1, "the source ends at once");
  return finish();
}
