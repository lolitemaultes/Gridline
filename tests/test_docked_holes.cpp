// Gridline — K-667: what Gridline draws in front of a docked plugin interface is cut out of it (Linux, X11: a
// shape on Gridline's own clipping window). Real windows on a server of the test's own: the pixels on the
// screen, real clicks, an interface that draws with OpenGL, a window that is just closing, and the way it was
// before (argument "none", with GRIDLINE_NO_XSHAPE set).
#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "Check.h"
#include "host/EditorLayout.h"
#include "host/ui/NativeView.h"
#include <GL/glx.h>
#include <X11/Xutil.h>
#include <X11/extensions/shape.h>

using gl::host::layout::Rect;
namespace native = gl::host::native;

namespace {
constexpr unsigned long kMain = 0x2040C0, kPlugin = 0xC03020, kGreen = 0x00FF00;
Display* gHost = nullptr;    // Gridline's connection
Display* gPlugin = nullptr;  // the plugin's own, as most toolkits have
Window gMain = 0;

pid_t startServer(std::string& display) {
  int fds[2];
  if (pipe(fds) != 0) return -1;
  const pid_t pid = fork();
  if (pid == 0) {
    close(fds[0]);
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    if (const int null = open("/dev/null", O_WRONLY); null >= 0) dup2(null, 1), dup2(null, 2);
    const std::string fd = std::to_string(fds[1]);
    execlp("Xvfb", "Xvfb", "-displayfd", fd.c_str(), "-screen", "0", "800x600x24", "-nolisten", "tcp", static_cast<char*>(nullptr));
    _exit(127);
  }
  close(fds[1]);
  std::string num;
  pollfd p{fds[0], POLLIN, 0};
  for (char c = 0; pid > 0 && poll(&p, 1, 10000) > 0 && read(fds[0], &c, 1) == 1 && c != '\n';) num += c;
  close(fds[0]);
  if (!num.empty()) display = ":" + num;
  return pid;
}

void settle() {
  XSync(gHost, False);
  XSync(gPlugin, False);
  XSync(gHost, False);
}

// The colour on the screen at a point of the main window (which stands at 0,0).
unsigned long at(int x, int y) {
  settle();
  XImage* i = XGetImage(gHost, DefaultRootWindow(gHost), x, y, 1, 1, AllPlanes, ZPixmap);
  const unsigned long c = i ? XGetPixel(i, 0, 0) & 0xFFFFFF : 0xBAD;
  if (i) XDestroyImage(i);
  return c;
}

int presses(Display* d) {
  int n = 0;
  for (XEvent e; XCheckTypedEvent(d, ButtonPress, &e);) ++n;
  return n;
}

// A real click there; who got it: "main", "plugin", "both", "nobody" ("?" without the test extension).
std::string click(int x, int y) {
  static void* h = dlopen("libXtst.so.6", RTLD_LAZY);
  static auto motion = h ? reinterpret_cast<int (*)(Display*, int, int, int, unsigned long)>(dlsym(h, "XTestFakeMotionEvent")) : nullptr;
  static auto button = h ? reinterpret_cast<int (*)(Display*, unsigned, int, unsigned long)>(dlsym(h, "XTestFakeButtonEvent")) : nullptr;
  if (!motion || !button) return "?";
  settle();
  presses(gHost), presses(gPlugin);
  motion(gHost, -1, x, y, 0);
  button(gHost, 1, 1, 0);
  button(gHost, 1, 0, 0);
  settle();
  const bool m = presses(gHost) > 0, p = presses(gPlugin) > 0;
  return m && p ? "both" : m ? "main" : p ? "plugin" : "nobody";
}

Window pluginView(void* container, unsigned long colour) {
  XSync(gHost, False);
  Window v = XCreateSimpleWindow(gPlugin, reinterpret_cast<Window>(container), 0, 0, 200, 150, 0, 0, colour);
  XSelectInput(gPlugin, v, ButtonPressMask | ExposureMask);
  XMapWindow(gPlugin, v);
  return v;
}

void look(int x, int y, unsigned long want, const char* name) {
  const unsigned long c = at(x, y);
  if (c != want) std::printf("# %06lx instead of %06lx\n", c, want);
  expect(c == want, name);
}
void hit(int x, int y, const char* want, const char* name) {
  const std::string got = click(x, y);
  if (got == "?") {
    std::printf("# not checked - %s (no XTEST library here)\n", name);
    return;
  }
  if (got != want) std::printf("# the click went to: %s\n", got.c_str());
  expect(got == want, name);
}

// An interface that draws with OpenGL: its own window, visual and context, green, twice.
void openGl(const native::Window& w) {
  int attrs[] = {GLX_RGBA, GLX_DOUBLEBUFFER, GLX_RED_SIZE, 8, None};
  XVisualInfo* vi = glXChooseVisual(gPlugin, DefaultScreen(gPlugin), attrs);
  GLXContext ctx = vi ? glXCreateContext(gPlugin, vi, nullptr, True) : nullptr;
  if (!ctx) {
    std::printf("# not checked - an interface drawn with OpenGL (no OpenGL here)\n");
    return;
  }
  const Rect full{50, 40, 200, 150};
  void* c = native::createDockedContainer(w, full);
  XSync(gHost, False);
  XSetWindowAttributes a{};
  a.colormap = XCreateColormap(gPlugin, DefaultRootWindow(gPlugin), vi->visual, AllocNone);
  const Window v = XCreateWindow(gPlugin, reinterpret_cast<Window>(c), 0, 0, 200, 150, 0, vi->depth, InputOutput, vi->visual, CWColormap | CWBorderPixel, &a);
  XMapWindow(gPlugin, v);
  XSync(gPlugin, False);
  glXMakeCurrent(gPlugin, v, ctx);
  const auto draw = [&] {
    glClearColor(0, 1, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glXSwapBuffers(gPlugin, v);
    glXWaitGL();
  };
  draw();
  native::setDockedFrame(w, c, full, full, {{100, 80, 60, 30}});
  draw();
  look(130, 95, kMain, "OpenGL interface: the picture it draws stays out of the hole");
  look(170, 95, kGreen, "OpenGL interface: drawn beside the hole");
  native::setDockedFrame(w, c, full, full, {});
  draw();
  look(130, 95, kGreen, "OpenGL interface: whole again");
  glXMakeCurrent(gPlugin, None, nullptr);
  glXDestroyContext(gPlugin, ctx);
  XFree(vi);
  native::destroyDockedContainer(w, c);
  settle();
}
}  // namespace

int main(int argc, char** argv) {
  const bool none = argc > 1 && !std::strcmp(argv[1], "none");
  if (none) setenv("GRIDLINE_NO_XSHAPE", "1", 1);
  std::string display;
  const pid_t server = startServer(display);
  if (display.empty()) {
    std::printf("no X server here: not checked\n");
    return 77;
  }
  gHost = XOpenDisplay(display.c_str());
  gPlugin = XOpenDisplay(display.c_str());
  if (!gHost || !gPlugin) return 77;
  XSetWindowAttributes a{};
  a.background_pixel = kMain;
  a.event_mask = ButtonPressMask;
  a.override_redirect = True;
  gMain = XCreateWindow(gHost, DefaultRootWindow(gHost), 0, 0, 500, 400, 0, CopyFromParent, InputOutput, CopyFromParent, CWBackPixel | CWEventMask | CWOverrideRedirect, &a);
  XMapWindow(gHost, gMain);
  const native::Window w{gHost, reinterpret_cast<void*>(gMain)};

  const Rect full{50, 40, 200, 150}, hole{100, 80, 60, 30};
  void* c = native::createDockedContainer(w, full);
  expect(c != nullptr, "a docked interface has its container");
  Window view = pluginView(c, kPlugin);
  native::setDockedFrame(w, c, full, full, {});
  look(130, 95, kPlugin, "nothing in front: the interface shows");

  if (none) {
    expect(!native::dockedHolesCut(), "without the shape extension: said so, the interface is hidden as before");
    native::setDockedFrame(w, c, full, full, {hole});
    look(130, 95, kPlugin, "without the shape extension: nothing is cut");
    native::setDockedFrame(w, c, full, {}, {});
    look(130, 95, kMain, "without the shape extension: hidden");
    native::setDockedFrame(w, c, full, full, {});
    look(130, 95, kPlugin, "without the shape extension: whole again");
  } else {
    expect(native::dockedHolesCut(), "with the shape extension: holes are cut");
    // Which window has the shape: Gridline's own, never the plugin's.
    Window root, clip = 0, *kids = nullptr;
    unsigned n = 0;
    XQueryTree(gHost, reinterpret_cast<Window>(c), &root, &clip, &kids, &n);
    if (kids) XFree(kids);
    int shapeEvent = 0, shapeError = 0;
    XShapeQueryExtension(gHost, &shapeEvent, &shapeError);
    XShapeSelectInput(gHost, clip, ShapeNotifyMask);
    const auto changes = [&] {
      settle();
      int k = 0;
      for (XEvent e; XCheckTypedEvent(gHost, shapeEvent + ShapeNotify, &e);) ++k;
      return k;
    };
    const auto shaped = [&](Display* d, Window x) {
      settle();
      int b = 0, ci = 0, i;
      unsigned u;
      XShapeQueryExtents(d, x, &b, &i, &i, &u, &u, &ci, &i, &i, &u, &u);
      return b != 0;
    };

    native::setDockedFrame(w, c, full, full, {hole});
    look(130, 95, kMain, "a hole: the main window shows in it");
    look(100, 80, kMain, "a hole: its first pixel");
    look(159, 109, kMain, "a hole: its last pixel");
    look(99, 95, kPlugin, "a hole: the interface up to its left edge");
    look(160, 95, kPlugin, "a hole: and from its right edge");
    look(130, 79, kPlugin, "a hole: up to its top edge");
    look(130, 110, kPlugin, "a hole: and from its bottom edge");
    hit(130, 95, "main", "a click in the hole reaches Gridline");
    hit(180, 95, "plugin", "a click beside the hole reaches the plugin");
    hit(400, 300, "main", "a click outside the interface reaches Gridline");
    expect(shaped(gHost, clip) && !shaped(gPlugin, view) && !shaped(gHost, reinterpret_cast<Window>(c)), "the shape is on Gridline's clipping window alone");

    expect(changes() > 0, "the hole was a change of the shape");
    for (int i = 0; i < 20; ++i) native::setDockedFrame(w, c, full, full, {hole});
    expect(changes() == 0, "the same hole again: the shape is left alone");

    // The plugin puts another window in the place of its own.
    XDestroyWindow(gPlugin, view);
    view = pluginView(c, kPlugin);
    look(130, 95, kMain, "the plugin replaced its window: the hole is still there");
    look(180, 95, kPlugin, "the plugin replaced its window: shown beside it");

    // Two holes, one over the other and past the edge.
    native::setDockedFrame(w, c, full, full, {{100, 80, 60, 30}, {140, 100, 200, 30}});
    look(130, 95, kMain, "two holes: the first");
    look(240, 120, kMain, "two holes: the second");
    look(110, 120, kPlugin, "two holes: the interface between them");

    // One partly outside the part shown, over its corner.
    native::setDockedFrame(w, c, full, full, {{230, 170, 100, 100}});
    look(240, 180, kMain, "a hole over the corner: the main window shows in it");
    look(229, 180, kPlugin, "a hole over the corner: the interface left of it");
    look(240, 169, kPlugin, "a hole over the corner: the interface above it");
    // Everything covered: by one, and by two together. Nothing shows, and it is not "no shape".
    native::setDockedFrame(w, c, full, full, {{0, 0, 500, 400}});
    look(60, 50, kMain, "covered completely: nothing shows");
    hit(130, 95, "main", "covered completely: a click is Gridline's");
    native::setDockedFrame(w, c, full, full, {{40, 30, 120, 200}, {150, 30, 120, 200}});
    look(155, 95, kMain, "covered by two together: nothing shows");
    look(240, 180, kMain, "covered by two together: nor at the far corner");

    // A tooltip that follows the pointer: each step uncovers a strip and nothing else. A shape set whole first and cut
    // after would show the plugin over the tooltip in between, and make it draw all of the hole again.
    native::setDockedFrame(w, c, full, full, {hole});
    const auto exposed = [&] {
      settle();
      int area = 0;
      for (XEvent e; XCheckTypedWindowEvent(gPlugin, view, Expose, &e);) area += e.xexpose.width * e.xexpose.height;
      return area;
    };
    changes(), exposed();
    int requests = 0, area = 0;
    for (int i = 1; i <= 10; ++i) {
      native::setDockedFrame(w, c, full, full, {{hole.x + i, hole.y, hole.w, hole.h}});
      requests += changes();
      area += exposed();
    }
    if (requests != 10 || area != 10 * hole.h) std::printf("# %d changes of the shape, %d pixels to draw again\n", requests, area);
    expect(requests == 10, "the hole moves ten steps: ten changes of the shape");
    expect(area == 10 * hole.h, "the hole moves: the plugin draws only what came free");

    // A cover with round corners (radius 8): the plugin reaches up to the arc; a pixel the cover fills at least half of is the
    // cover's. In the middle of the first row the arc stands 5.2 in (8 - sqrt(64 - 7.5 * 7.5)), then 3.3, 2.2, 1.4, 0.8, 0.4.
    const std::vector<Rect> soft = gl::host::layout::roundedHoles({hole}, {8.0f}, full);
    native::setDockedFrame(w, c, full, full, soft);
    look(100, 80, kPlugin, "round corners: the corner pixel is the plugin's, top left");
    look(159, 80, kPlugin, "round corners: top right");
    look(100, 109, kPlugin, "round corners: bottom left");
    look(159, 109, kPlugin, "round corners: bottom right");
    look(104, 80, kPlugin, "round corners: the first row up to the arc");
    look(105, 80, kMain, "round corners: the pixel on the arc is the cover's");
    look(154, 109, kMain, "round corners: on the arc at the other end");
    look(155, 109, kPlugin, "round corners: and past it");
    look(102, 81, kPlugin, "round corners: the second row");
    look(103, 81, kMain, "round corners: the second row on the arc");
    look(100, 84, kPlugin, "round corners: the fifth row steps in by one");
    look(100, 85, kMain, "round corners: straight from the sixth row on");
    look(130, 95, kMain, "round corners: the middle");
    expect(gl::host::layout::roundedHoles({hole}, {0.0f}, full) == std::vector<Rect>{hole}, "no rounding: one plain rectangle");
    // Cut by the interface's edge: the corner that is not in it takes nothing from the edge.
    native::setDockedFrame(w, c, full, full, gl::host::layout::roundedHoles({{230, 170, 100, 100}}, {8.0f}, full));
    look(230, 170, kPlugin, "round corners, half outside: the corner inside");
    look(249, 189, kMain, "round corners, half outside: straight at the interface's edge");
    native::setDockedFrame(w, c, full, full, soft);
    changes(), exposed();
    requests = area = 0;
    for (int i = 1; i <= 10; ++i) {
      native::setDockedFrame(w, c, full, full, gl::host::layout::roundedHoles({{hole.x + i, hole.y, hole.w, hole.h}}, {8.0f}, full));
      requests += changes();
      area += exposed();
    }
    if (requests != 10 || area > 10 * hole.h) std::printf("# %d changes of the shape, %d pixels to draw again\n", requests, area);
    expect(requests == 10 && area <= 10 * hole.h, "round corners: moving costs no more than a plain hole");

    native::setDockedFrame(w, c, full, full, {});
    look(130, 95, kPlugin, "the hole goes when nothing is in front");
    hit(130, 95, "plugin", "and clicks there are the plugin's again");
    expect(!shaped(gHost, clip), "no shape is left behind");
    changes();
    for (int i = 0; i < 20; ++i) native::setDockedFrame(w, c, full, full, {});
    expect(changes() == 0, "nothing in front: no shape calls at all");

    // Moved, scrolled and made bigger with a hole: nothing of the old one stays.
    native::setDockedFrame(w, c, full, full, {hole});
    const Rect moved{120, 60, 200, 150};
    native::setDockedFrame(w, c, moved, moved, {{200, 150, 40, 20}});
    look(180, 105, kPlugin, "moved: the old hole went");
    look(210, 160, kMain, "moved: the new one is where it belongs");
    look(60, 50, kMain, "moved: nothing is left at the old place");
    native::setDockedFrame(w, c, {120, 20, 200, 150}, {120, 60, 200, 110}, {{200, 150, 40, 20}});
    look(210, 160, kMain, "scrolled: the hole stays where the cover is");
    look(210, 145, kPlugin, "scrolled: shown above it");
    look(150, 50, kMain, "scrolled: cut at the top");
    native::setDockedFrame(w, c, moved, moved, {});
    look(210, 160, kPlugin, "moved back without a cover: whole");
    look(310, 200, kPlugin, "moved back without a cover: to its last corner");
    // Hidden with a hole, shown without.
    native::setDockedFrame(w, c, full, full, {hole});
    native::setDockedFrame(w, c, full, {}, {});
    look(180, 95, kMain, "hidden");
    native::setDockedFrame(w, c, full, full, {});
    look(130, 95, kPlugin, "shown again: whole");
    native::destroyDockedContainer(w, c);
    settle();
    openGl(w);

    // The main window goes from under it: the errors must not end the program.
    c = native::createDockedContainer(w, full);
    XSync(gHost, False);
    XDestroyWindow(gPlugin, gMain);
    XSync(gPlugin, False);
    native::setDockedFrame(w, c, full, full, {hole});
    native::setDockedFrame(w, c, full, full, {});
    XSync(gHost, False);
    expect(true, "a shape on a window that is just closing: Gridline goes on");
  }
  XCloseDisplay(gPlugin);
  XCloseDisplay(gHost);
  kill(server, SIGTERM);
  waitpid(server, nullptr, 0);
  return finish();
}
