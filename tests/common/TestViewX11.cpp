// Gridline tests - the test plugins' interface view on Linux (see TestView.h): a plain X11 window inside the host's,
// filled with a colour, with its label. It keeps a connection and a thread of its own, so it needs nothing from the host
// (no timers, no file descriptors), and speaks XCB: a window the host already destroyed is an ignored answer there, where
// Xlib's default handler would end the whole program.
#include <poll.h>
#include <xcb/xcb.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include "TestView.h"

namespace {

struct View {
  xcb_connection_t* c = nullptr;
  xcb_window_t w = 0;
  xcb_gcontext_t gc = 0;
  std::string label;
  std::atomic<int> height{0};
  std::atomic<bool> stop{false};
  std::thread events;
  int down = 0, dragged = 0, up = 0;
  // GRIDLINE_TEST_LOG_WINDOW: what the window it stands in was like while it was on the screen.
  xcb_atom_t opacity = 0;
  bool manager = false;  // a window manager runs (without one SDL gives a shown window the keyboard itself)
  int looks = 0, focused = 0;
  bool touched = false;  // somebody set its opacity
  double opaque = 0;
};

// GRIDLINE_TEST_LOG_MOUSE: the mouse as the interface gets it (the same lines as on macOS).
bool logMouse() { return std::getenv("GRIDLINE_TEST_LOG_MOUSE") != nullptr; }

void handle(View& v, const xcb_generic_event_t& e) {
  switch (e.response_type & 0x7f) {
    case XCB_EXPOSE:
      xcb_image_text_8(v.c, static_cast<uint8_t>(std::min<size_t>(v.label.size(), 255)), v.w, v.gc, 16, static_cast<int16_t>(v.height.load() / 2), v.label.c_str());
      xcb_flush(v.c);
      break;
    case XCB_BUTTON_PRESS:
      if (reinterpret_cast<const xcb_button_press_event_t&>(e).detail != 1) break;
      v.dragged = 0;
      ++v.down;
      if (logMouse()) std::fprintf(stderr, "testview mouse down %d\n", v.down);
      break;
    case XCB_MOTION_NOTIFY: ++v.dragged; break;  // (sent while the left button is held)
    case XCB_BUTTON_RELEASE:
      if (reinterpret_cast<const xcb_button_release_event_t&>(e).detail != 1) break;
      ++v.up;
      if (logMouse()) std::fprintf(stderr, "testview mouse up %d after %d drags\n", v.up, v.dragged);
      break;
    default: break;
  }
}

bool logWindow() { return std::getenv("GRIDLINE_TEST_LOG_WINDOW") != nullptr; }

template <class T>
struct Reply {  // an answer, freed (null: the window is gone)
  T* p;
  ~Reply() { std::free(p); }
};

// Looks at the window the view stands in (the last one before the root): its opacity, and whether it or anything in it has
// the keyboard.
void lookAtWindow(View& v) {
  const Reply<xcb_get_window_attributes_reply_t> at{xcb_get_window_attributes_reply(v.c, xcb_get_window_attributes(v.c, v.w), nullptr)};
  if (!at.p || at.p->map_state != XCB_MAP_STATE_VIEWABLE) return;
  const auto topOf = [&](xcb_window_t w) -> xcb_window_t {
    for (int depth = 0; w > 1 && depth < 32; ++depth) {
      const Reply<xcb_query_tree_reply_t> t{xcb_query_tree_reply(v.c, xcb_query_tree(v.c, w), nullptr)};
      if (!t.p || t.p->parent == 0) return 0;
      if (t.p->parent == t.p->root) return w;
      w = t.p->parent;
    }
    return 0;
  };
  const xcb_window_t top = topOf(v.w);
  if (!top) return;
  double o = 1;  // (without the property a window is opaque)
  const Reply<xcb_get_property_reply_t> pr{xcb_get_property_reply(v.c, xcb_get_property(v.c, 0, top, v.opacity, XCB_ATOM_CARDINAL, 0, 1), nullptr)};
  if (pr.p && pr.p->format == 32 && xcb_get_property_value_length(pr.p) == 4) {
    uint32_t n = 0;
    std::memcpy(&n, xcb_get_property_value(pr.p), 4);
    o = static_cast<double>(n) / 4294967295.0;
    v.touched = true;
  }
  const Reply<xcb_get_input_focus_reply_t> f{xcb_get_input_focus_reply(v.c, xcb_get_input_focus(v.c), nullptr)};
  ++v.looks;
  v.opaque = std::max(v.opaque, o);
  if (f.p && f.p->focus > 1 && topOf(f.p->focus) == top) ++v.focused;
}

void run(View& v) {
  const bool look = logWindow();
  while (!v.stop && !xcb_connection_has_error(v.c)) {
    while (xcb_generic_event_t* e = xcb_poll_for_event(v.c)) {
      handle(v, *e);
      std::free(e);
    }
    if (look) lookAtWindow(v);
    pollfd p{xcb_get_file_descriptor(v.c), POLLIN, 0};
    (void)poll(&p, 1, look && v.looks < 50 ? 0 : 20);  // (watched without a pause until well after it came up: a flash is short)
  }
}

}  // namespace

void* gridlineTestViewAttach(void* parent, int w, int h, const char* label, float r, float g, float b) {
  if (!parent) return nullptr;
  int number = 0;
  xcb_connection_t* c = xcb_connect(nullptr, &number);
  if (xcb_connection_has_error(c)) {
    xcb_disconnect(c);
    return nullptr;
  }
  xcb_screen_iterator_t it = xcb_setup_roots_iterator(xcb_get_setup(c));
  while (number-- > 0) xcb_screen_next(&it);
  const auto byte = [](float x) { return static_cast<uint32_t>(std::clamp(x, 0.0f, 1.0f) * 255.0f + 0.5f); };
  const uint32_t fill = byte(r) << 16 | byte(g) << 8 | byte(b);
  View* v = new View;
  v->c = c, v->w = xcb_generate_id(c), v->gc = xcb_generate_id(c), v->label = label ? label : "", v->height = h;
  const uint32_t set[] = {fill, XCB_EVENT_MASK_EXPOSURE | XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_BUTTON_1_MOTION};
  xcb_generic_error_t* bad =
      xcb_request_check(c, xcb_create_window_checked(c, XCB_COPY_FROM_PARENT, v->w, static_cast<xcb_window_t>(reinterpret_cast<uintptr_t>(parent)), 0, 0, static_cast<uint16_t>(w),
                                                     static_cast<uint16_t>(h), 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, XCB_COPY_FROM_PARENT, XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK, set));
  if (bad) {
    std::free(bad);
    xcb_disconnect(c);
    delete v;
    return nullptr;
  }
  const uint32_t ink[] = {0xffffff, fill};
  xcb_create_gc(c, v->gc, v->w, XCB_GC_FOREGROUND | XCB_GC_BACKGROUND, ink);
  const Reply<xcb_intern_atom_reply_t> name{xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, 22, "_NET_WM_WINDOW_OPACITY"), nullptr)};
  v->opacity = name.p ? name.p->atom : 0;
  const Reply<xcb_intern_atom_reply_t> wm{xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, 24, "_NET_SUPPORTING_WM_CHECK"), nullptr)};
  if (wm.p) {
    const Reply<xcb_get_property_reply_t> has{xcb_get_property_reply(c, xcb_get_property(c, 0, it.data->root, wm.p->atom, XCB_ATOM_WINDOW, 0, 1), nullptr)};
    v->manager = has.p && xcb_get_property_value_length(has.p) == 4;
  }
  xcb_map_window(c, v->w);
  xcb_flush(c);
  v->events = std::thread([v] { run(*v); });
  return v;
}

void gridlineTestViewResize(void* view, int w, int h) {
  View* v = static_cast<View*>(view);
  if (!v) return;
  v->height = h;
  const uint32_t size[] = {static_cast<uint32_t>(w), static_cast<uint32_t>(h)};
  xcb_configure_window(v->c, v->w, XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, size);
  xcb_flush(v->c);
}

void gridlineTestViewRemove(void* view) {
  View* v = static_cast<View*>(view);
  if (!v) return;
  v->stop = true;
  v->events.join();
  if (logWindow()) std::fprintf(stderr, "testview window looks %d opacity %.3f focused %d manager %d opacity-set %d\n", v->looks, v->opaque, v->focused, v->manager ? 1 : 0, v->touched ? 1 : 0);
  xcb_destroy_window(v->c, v->w);
  xcb_flush(v->c);
  xcb_disconnect(v->c);
  delete v;
}
