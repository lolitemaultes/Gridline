// Gridline - K-559: the source side of an X11 file drag (the XDND protocol, version 5), DragOut.h.
//
// Two connections of its own, so nothing here takes an event from SDL or a plugin. The interface thread asks where the
// pointer is and tells the window there; a thread answers the target (its status, the file list it asks for) and carries
// out the drop, so a plugin that waits for the files inside its own window code never waits for Gridline's next frame.
// Every wait has a limit: a target that says nothing gets no drop and holds nothing up.
#include "DragOut.h"
#if !defined(_WIN32) && !defined(__APPLE__) && __has_include(<X11/Xlib.h>)
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <dlfcn.h>
#include <poll.h>
#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <utility>
#include "../core/ThreadName.h"

namespace gl::dragout {
namespace {

#define GL_XLIB(X)                                                                                                        \
  X(XOpenDisplay) X(XCloseDisplay) X(XInternAtom) X(XCreateSimpleWindow) X(XDestroyWindow) X(XQueryPointer) X(XSendEvent) \
  X(XFlush) X(XSync) X(XGetWindowProperty) X(XChangeProperty) X(XSetSelectionOwner) X(XPending) X(XNextEvent) X(XFree)    \
  X(XGetWindowAttributes) X(XChangeActivePointerGrab)
struct Xl {
#define X(f) decltype(&::f) f = nullptr;
  GL_XLIB(X)
#undef X
  bool ok = false;
};
const Xl& xl() {
  static const Xl x = [] {
    Xl r;
    void* h = nullptr;
    for (const char* name : {"libX11.so.6", "libX11.so"})
      if (!h) h = dlopen(name, RTLD_LAZY | RTLD_LOCAL);
    if (!h) return r;
    r.ok = true;
#define X(f) r.f = reinterpret_cast<decltype(r.f)>(dlsym(h, #f)), r.ok = r.ok && r.f;
    GL_XLIB(X)
#undef X
    return r;
  }();
  return x;
}

using Clock = std::chrono::steady_clock;
constexpr auto kAnswer = std::chrono::milliseconds(700);  // no answer to "may I drop here": no drop
constexpr auto kFinish = std::chrono::seconds(10);        // a plugin reading long files: the list stays there meanwhile
constexpr long kVersion = 5;

struct Atoms {
  Atom aware, proxy, selection, enter, position, status, leave, drop, finished, copy, uriList, targets;
  explicit Atoms(Display* d) {
    auto a = [&](const char* n) { return xl().XInternAtom(d, n, False); };
    aware = a("XdndAware"), proxy = a("XdndProxy"), selection = a("XdndSelection"), enter = a("XdndEnter"), position = a("XdndPosition");
    status = a("XdndStatus"), leave = a("XdndLeave"), drop = a("XdndDrop"), finished = a("XdndFinished"), copy = a("XdndActionCopy");
    uriList = a("text/uri-list"), targets = a("TARGETS");
  }
};

// A window that takes file drags: messages go to `to` (its proxy, or itself).
struct Target {
  Window window = 0, to = 0;
  long version = 0;
};

void send(Display* d, const Target& t, Atom type, long source, long l1, long l2, long l3, long l4) {
  XEvent e{};
  e.xclient.type = ClientMessage;
  e.xclient.display = d;
  e.xclient.window = t.window;
  e.xclient.message_type = type;
  e.xclient.format = 32;
  e.xclient.data.l[0] = source, e.xclient.data.l[1] = l1, e.xclient.data.l[2] = l2, e.xclient.data.l[3] = l3, e.xclient.data.l[4] = l4;
  xl().XSendEvent(d, t.to, False, NoEventMask, &e);
}

class X11Source : public Source {
 public:
  explicit X11Source(bool (*isOurs)(unsigned long)) : isOurs_(isOurs) {
    if (!xl().ok) return;
    ui_ = xl().XOpenDisplay(nullptr);
    bg_ = ui_ ? xl().XOpenDisplay(nullptr) : nullptr;
    if (!bg_) return;
    atoms_ = std::make_unique<Atoms>(ui_);
    window_ = xl().XCreateSimpleWindow(bg_, DefaultRootWindow(bg_), -10, -10, 1, 1, 0, 0, 0);
    xl().XSync(bg_, False);
    thread_ = std::thread([this] { run(); });
  }
  ~X11Source() override {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    if (bg_) xl().XDestroyWindow(bg_, window_), xl().XCloseDisplay(bg_);
    if (ui_) xl().XCloseDisplay(ui_);
  }
  bool ok() const { return bg_ != nullptr; }

  Over hover(const std::vector<std::string>& files, bool& buttonDown, Write write) override {
    if (!ok()) return Over::Gridline;
    Target t;
    int x = 0, y = 0;
    const Over o = find(t, x, y, buttonDown);
    if (o == Over::Target && t.window == now_.window && !buttonDown) return o;  // let go: drop() at the place last told
    if (t.window != now_.window) {
      leave();
      if (o == Over::Target) {
        {
          std::lock_guard<std::mutex> lock(m_);
          list_ = uriList(files);
          answered_ = accepts_ = false;
          phase_ = Phase::Over;
          told_ = t;
        }
        wake();
        send(ui_, t, atoms_->enter, static_cast<long>(window_), std::min(kVersion, t.version) << 24, static_cast<long>(atoms_->uriList), 0, 0);
        now_ = t, write_ = write;
        waiting_ = false, lastX_ = lastY_ = -1;
      }
    }
    if (o == Over::Target && (x != lastX_ || y != lastY_)) {
      std::lock_guard<std::mutex> lock(m_);
      // (one question at a time, as the protocol asks; a target that leaves one unanswered is asked again)
      if (!waiting_ || answered_ || Clock::now() - asked_ > kAnswer) {
        answered_ = false, waiting_ = true, asked_ = Clock::now();
        lastX_ = x, lastY_ = y;
        send(ui_, now_, atoms_->position, static_cast<long>(window_), 0, static_cast<long>(static_cast<unsigned long>(x) << 16 | static_cast<unsigned long>(y & 0xFFFF)),
             CurrentTime, static_cast<long>(atoms_->copy));
      }
    }
    xl().XFlush(ui_);
    return o;
  }
  bool accepted() const override {
    std::lock_guard<std::mutex> lock(m_);
    return now_.window && accepts_;
  }
  void drop() override {
    if (!now_.window) return;
    const Ready ready = write_ ? write_() : nullptr;  // (only now: a drag that is cancelled writes nothing)
    xl().XSync(ui_, False);  // (all told so far is with the server before the thread goes on)
    std::lock_guard<std::mutex> lock(m_);
    phase_ = Phase::Dropping, since_ = Clock::now(), ready_ = ready;
    now_ = Target{};
    wake();
  }
  void cancel() override { leave(), xl().XFlush(ui_); }

 private:
  enum class Phase { Idle, Over, Dropping, Dropped };

  // The thread looks again; it owns the file list (the server asks the connection that took the selection).
  void wake() {
    send(ui_, Target{window_, window_, kVersion}, atoms_->selection, 0, 0, 0, 0, 0);
    xl().XFlush(ui_);
  }
  void leave() {
    if (!now_.window) return;
    {
      std::lock_guard<std::mutex> lock(m_);
      if (phase_ == Phase::Over) phase_ = Phase::Idle;
      accepts_ = false;
    }
    send(ui_, now_, atoms_->leave, static_cast<long>(window_), 0, 0, 0, 0);
    now_ = Target{};
  }

  // 32-bit property `a` of `w` (0: none).
  unsigned long value(Window w, Atom a, Atom type) const {
    Atom got = 0;
    int format = 0;
    unsigned long n = 0, left = 0, v = 0;
    unsigned char* data = nullptr;
    if (xl().XGetWindowProperty(ui_, w, a, 0, 1, False, type, &got, &format, &n, &left, &data) == Success && data && n > 0 && format == 32)
      v = *reinterpret_cast<unsigned long*>(data);
    if (data) xl().XFree(data);
    return v;
  }
  // The innermost window under the pointer that takes file drags: an interface docked inside Gridline comes before
  // Gridline's window around it.
  Over find(Target& t, int& x, int& y, bool& down) const {
    Window w = DefaultRootWindow(ui_);
    bool inside = false;
    for (int depth = 0; depth < 32; ++depth) {
      Window root = 0, child = 0;
      int wx = 0, wy = 0;
      unsigned mask = 0;
      if (!xl().XQueryPointer(ui_, w, &root, &child, &x, &y, &wx, &wy, &mask)) break;
      down = (mask & Button1Mask) != 0;
      const bool ours = depth > 0 && isOurs_ && isOurs_(w);
      if (ours && depth <= 2) {  // the drag's own label under the pointer: as before
        XWindowAttributes at{};
        if (xl().XGetWindowAttributes(ui_, w, &at) && at.override_redirect) {
          t = now_;
          return now_.window ? Over::Target : Over::Gridline;
        }
      }
      inside = inside || ours;
      if (ours) {
        t = Target{};
      } else if (const Window p = static_cast<Window>(value(w, atoms_->proxy, XA_WINDOW)); p && value(p, atoms_->proxy, XA_WINDOW) == p) {
        if (const long v = static_cast<long>(value(p, atoms_->aware, XA_ATOM)); v >= 3) t = Target{w, p, v};
      } else if (const long v = static_cast<long>(value(w, atoms_->aware, XA_ATOM)); v >= 3) {
        t = Target{w, w, v};
      }
      if (!child) break;
      w = child;
    }
    return t.window ? Over::Target : inside ? Over::Gridline : Over::Nothing;
  }

  void answer(const XSelectionRequestEvent& r) {
    XEvent e{};
    e.xselection.type = SelectionNotify;
    e.xselection.requestor = r.requestor, e.xselection.selection = r.selection, e.xselection.target = r.target, e.xselection.time = r.time;
    const Atom prop = r.property ? r.property : r.target;
    if (r.selection == atoms_->selection && r.target == atoms_->uriList) {
      std::lock_guard<std::mutex> lock(m_);
      xl().XChangeProperty(bg_, r.requestor, prop, r.target, 8, PropModeReplace, reinterpret_cast<const unsigned char*>(list_.data()), static_cast<int>(list_.size()));
      e.xselection.property = prop;
    } else if (r.selection == atoms_->selection && r.target == atoms_->targets) {
      const Atom v[] = {atoms_->targets, atoms_->uriList};
      xl().XChangeProperty(bg_, r.requestor, prop, XA_ATOM, 32, PropModeReplace, reinterpret_cast<const unsigned char*>(v), 2);
      e.xselection.property = prop;
    }  // (anything else, "delete the original" too: refused)
    xl().XSendEvent(bg_, r.requestor, False, NoEventMask, &e);
    xl().XFlush(bg_);
  }

  void run() {
    threads::setName("gl-drag");
    pollfd pfd{ConnectionNumber(bg_), POLLIN, 0};
    while (!stop_) {
      while (xl().XPending(bg_)) {
        XEvent e;
        xl().XNextEvent(bg_, &e);
        if (e.type == SelectionRequest) {
          answer(e.xselectionrequest);
        } else if (e.type == ClientMessage && e.xclient.message_type == atoms_->selection) {
          xl().XSetSelectionOwner(bg_, atoms_->selection, window_, CurrentTime);
          xl().XFlush(bg_);
        } else if (e.type == ClientMessage) {
          std::lock_guard<std::mutex> lock(m_);
          if (static_cast<Window>(e.xclient.data.l[0]) != told_.window) continue;  // (a window left since)
          if (e.xclient.message_type == atoms_->status) {
            answered_ = true;
            accepts_ = (e.xclient.data.l[1] & 1) && static_cast<Atom>(e.xclient.data.l[4]) == atoms_->copy;
          } else if (e.xclient.message_type == atoms_->finished && phase_ == Phase::Dropped) {
            phase_ = Phase::Idle;
          }
        }
      }
      bool busy = false;
      {
        std::lock_guard<std::mutex> lock(m_);
        const auto dt = Clock::now() - since_;
        const int ready = ready_ ? ready_->load() : 1;
        if (phase_ == Phase::Dropping && ((answered_ && (!accepts_ || ready != 0)) || (!answered_ && dt > kAnswer) || dt > kFinish)) {
          const bool go = answered_ && accepts_ && ready > 0;
          send(bg_, told_, go ? atoms_->drop : atoms_->leave, static_cast<long>(window_), 0, CurrentTime, 0, 0);
          xl().XFlush(bg_);
          phase_ = go ? Phase::Dropped : Phase::Idle, since_ = Clock::now();
        } else if (phase_ == Phase::Dropped && dt > kFinish) {
          phase_ = Phase::Idle;
        }
        busy = phase_ != Phase::Idle;
      }
      poll(&pfd, 1, busy ? 5 : 200);
    }
  }

  bool (*isOurs_)(unsigned long);
  Display *ui_ = nullptr, *bg_ = nullptr;  // the interface thread's, the thread's
  std::unique_ptr<Atoms> atoms_;
  Window window_ = 0;
  // Interface thread: the target told of the drag, and the place it was asked about last.
  Target now_;
  Write write_ = nullptr;
  bool waiting_ = false;
  Clock::time_point asked_;
  int lastX_ = -1, lastY_ = -1;
  // Both.
  mutable std::mutex m_;
  Phase phase_ = Phase::Idle;
  Target told_;
  std::string list_;
  bool answered_ = false, accepts_ = false;
  Clock::time_point since_;
  Ready ready_;  // files still being written when the button was let go
  std::atomic<bool> stop_{false};
  std::thread thread_;
};

}  // namespace

std::string uriList(const std::vector<std::string>& files) {
  static const char hex[] = "0123456789ABCDEF";
  std::string out;
  for (const std::string& f : files) {
    out += "file://";
    for (const char ch : f) {
      const auto c = static_cast<unsigned char>(ch);
      const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || std::strchr("/-_.~", c);
      if (plain && c) out += ch;
      else out += '%', out += hex[c >> 4], out += hex[c & 15];
    }
    out += "\r\n";
  }
  return out;
}

namespace {

// The drags of Windows and macOS as SDL sees them (tests): over a target the pointer goes to the system, and the button's
// release with it. "win": back over Gridline the drag ends at once; "mac": it goes on until the button is up.
class StandInSource final : public Source {
 public:
  StandInSource(bool (*isOurs)(unsigned long), Display* d, Window w, bool mac) : x_(isOurs), d_(d), w_(w), mac_(mac) {}
  bool ok() const { return x_.ok(); }
  Over hover(const std::vector<std::string>& files, bool& buttonDown, Write write) override {
    const Over o = x_.hover(files, buttonDown, write);
    if (!running_ && o == Over::Target && buttonDown) {
      hears(0);  // (the button is down: the pointer is SDL's, which now hears neither its moves nor the release)
      running_ = took_ = true;
    } else if (running_ && (!buttonDown || (!mac_ && o == Over::Gridline))) {
      end();
    }
    return o;
  }
  bool accepted() const override { return x_.accepted(); }
  void drop() override { x_.drop(); }
  void cancel() override { x_.cancel(), end(); }
  bool ownsPointer() const override { return mac_ && running_; }
  bool tookPointer() override { return std::exchange(took_, false); }
  bool held() const override {
    int x = 0, y = 0;
    return look(x, y);
  }
  void place(int& x, int& y) const override { look(x, y); }
  void letGo() override {
    XEvent e{};
    e.xbutton.type = ButtonRelease;
    e.xbutton.display = d_, e.xbutton.window = w_, e.xbutton.root = DefaultRootWindow(d_);
    e.xbutton.time = CurrentTime, e.xbutton.button = Button1, e.xbutton.state = Button1Mask, e.xbutton.same_screen = True;
    xl().XSendEvent(d_, w_, False, ButtonReleaseMask, &e);
    xl().XFlush(d_);
  }

 private:
  bool look(int& x, int& y) const {
    Window root = 0, child = 0;
    int wx = 0, wy = 0;
    unsigned mask = 0;
    return xl().XQueryPointer(d_, DefaultRootWindow(d_), &root, &child, &x, &y, &wx, &wy, &mask) && (mask & Button1Mask);
  }
  void end() {
    if (std::exchange(running_, false)) hears(ButtonPressMask | ButtonReleaseMask | PointerMotionMask);
  }
  void hears(unsigned mask) {
    xl().XChangeActivePointerGrab(d_, mask, 0, CurrentTime);
    xl().XSync(d_, False);
  }
  X11Source x_;
  Display* d_;
  Window w_;
  bool mac_, running_ = false, took_ = false;
};

}  // namespace

std::unique_ptr<Source> makeStandInSource(bool (*isOurs)(unsigned long), void* display, unsigned long window, bool mac) {
  auto s = std::make_unique<StandInSource>(isOurs, static_cast<Display*>(display), static_cast<Window>(window), mac);
  return s->ok() ? std::unique_ptr<Source>(std::move(s)) : nullptr;
}

std::unique_ptr<Source> makeX11Source(bool (*isOurs)(unsigned long)) {
  auto s = std::make_unique<X11Source>(isOurs);
  return s->ok() ? std::move(s) : nullptr;
}

}  // namespace gl::dragout
#else
namespace gl::dragout {
std::unique_ptr<Source> makeX11Source(bool (*)(unsigned long)) { return nullptr; }
std::unique_ptr<Source> makeStandInSource(bool (*)(unsigned long), void*, unsigned long, bool) { return nullptr; }
}  // namespace gl::dragout
#endif
