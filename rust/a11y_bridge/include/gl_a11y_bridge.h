/* Gridline - K-475 A7: the C interface of the screen-reader bridge (rust/a11y_bridge, AccessKit).
 * Linked into the Gridline app only (GRIDLINE_A11Y), never into a plugin; host/a11y is its one caller.
 * Every call comes from the interface thread. The bridge calls back into nothing: it keeps the platform's
 * requests (activation; A7b: actions) for the app to read each frame. */
#ifndef GL_A11Y_BRIDGE_H
#define GL_A11Y_BRIDGE_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GL_A11Y_BRIDGE_ABI 2u

/* One node. `role` is gl::a11y::Role, `states` gl::a11y::state bits (core/A11y.h); strings are UTF-8 and
 * may be NULL. `changed`: the node goes in a partial update; a full update sends every node.
 * `live`: 0 off, 1 polite, 2 assertive (an announcement: `name` is what is said). Bounds in window pixels. */
typedef struct gl_a11y_node {
  uint64_t id;
  const uint64_t* children;
  uint32_t child_count;
  uint16_t states;
  uint8_t role;
  uint8_t live;
  uint8_t changed;
  uint8_t has_range;
  uint8_t has_now;
  uint8_t actions; /* K-475 A7b: 1 focus, 2 click, 4 increment and decrement, 8 set value, 16 scroll into view */
  const char* name;
  const char* value;
  const char* description;
  const char* shortcut;
  double min, max, step, now;
  double x0, y0, x1, y1;
} gl_a11y_node;

typedef struct gl_a11y_bridge gl_a11y_bridge;

uint32_t gl_a11y_bridge_abi(void);
/* "accesskit_unix", "accesskit_windows", "accesskit_macos" or "none" (no adapter on this system). */
const char* gl_a11y_bridge_platform(void);
/* `window`: the platform window (HWND, NSView*; unused on Linux). NULL when no adapter can start. */
gl_a11y_bridge* gl_a11y_bridge_create(void* window, const char* app_version);
void gl_a11y_bridge_destroy(gl_a11y_bridge* b);
/* 1 while an assistive client (a screen reader) is listening: only then is the tree collected. */
int gl_a11y_bridge_active(const gl_a11y_bridge* b);
/* nodes[0] is the root. Returns 0 (no client: nothing sent), 1 (the changed nodes sent) or 2 (every node sent:
 * the first update after a client started listening). */
int gl_a11y_bridge_update(gl_a11y_bridge* b, const gl_a11y_node* nodes, size_t count, uint64_t focus);
/* K-475 A7b: a screen reader's request, taken on the interface thread (the platform's thread only queues it).
 * kind: 1 focus, 2 click, 3 increment, 4 decrement, 5 set value (`value`), 6 scroll into view. */
typedef struct gl_a11y_action {
  uint64_t target;
  double value;
  uint8_t kind;
} gl_a11y_action;
/* 1 and the oldest request in *out, or 0 when none waits (at most 32 wait; more are dropped). */
int gl_a11y_bridge_next_action(gl_a11y_bridge* b, gl_a11y_action* out);
void gl_a11y_bridge_window_focus(gl_a11y_bridge* b, int focused);
/* The window's outer (with its frame) and inner rectangles on the screen (X11: where a reader points). */
void gl_a11y_bridge_window_bounds(gl_a11y_bridge* b, double ox, double oy, double ow, double oh, double ix, double iy, double iw,
                                  double ih);

#ifdef __cplusplus
}
#endif
#endif
