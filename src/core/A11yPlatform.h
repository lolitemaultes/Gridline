// Gridline - K-475 A7: the accessibility tree as a platform screen-reader adapter takes it.
// The tree (core/A11y.h) is flattened into nodes with 64-bit ids (a hash of each node's stable id) and their
// children's ids; each frame's nodes are compared with what was sent, so an update carries only what changed:
// a node whose content, place or children changed. Values that move on their own (meters, the playhead) go
// at most 4 times a second unless the node has the keyboard focus. Announcements (a11y::announcer()) become
// live nodes under the "announcements" status node, one per announcement, so the same words said twice are
// said twice. Nothing here knows the adapter: host/a11y (the app only) hands these nodes to it.
#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include "A11y.h"

namespace gl::a11y::platform {

uint64_t hashId(const std::string& stableId);  // FNV-1a 64; never 0 or 1 (1 is kept for the root)

enum class Live : uint8_t { Off, Polite, Assertive };

inline bool bridgeBuiltIn = false;  // K-763: this program has the bridge (set by host/a11y/ScreenReader.cpp; About names it)

// K-475 A7b: what a screen reader may ask of a node (gl_a11y_node.actions; the bridge advertises them).
namespace action {
enum : uint8_t {
  Focus = 1u << 0,   // a control drawn this frame: keyboard focus to it
  Click = 1u << 1,   // pressed as a click or Enter would (buttons, toggles, boxes, tabs, rows, combos)
  Step = 1u << 2,    // increment / decrement (a knob or fader of Gridline's own)
  SetValue = 1u << 3,
  Scroll = 1u << 4,  // scrolled into view
};
}
uint8_t actionsFor(const Node& n);

struct FlatNode {
  uint64_t id = 0;
  int index = -1;             // into the tree's nodes (-1: an announcement)
  uint32_t imId = 0;          // the control's ImGui id (0: none; no action)
  uint8_t actions = 0;        // action:: bits
  int menuRef = -1;           // a menu row's entry (Node::menuRef): pressed by running it
  std::vector<uint64_t> children;
  bool changed = false;       // differs from what was sent (an update carries it)
  Live live = Live::Off;
  std::string text;           // an announcement's words (index -1); a detached window's root: its name
  double x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // in window pixels
};

struct Frame {
  std::vector<FlatNode> nodes;  // the root first, parents before their children
  uint64_t focus = 1;           // the focused node (the last in tree order: the control, not its pane), else the root
  size_t changed = 0;
};

// K-475 A7d: one OS window's share of the tree. The main window takes every window whose viewport has no adapter of
// its own (popups, menus, the announcements); a detached window takes the windows in its viewport and gets its own
// root (its id from `rootId`, its name `rootName`).
struct Part {
  bool main = true;
  uint32_t viewport = 0;                 // a detached window's viewport
  std::vector<uint32_t> detached;        // the main window's: the viewports that have their own adapter
  std::string rootId, rootName;          // a detached window's root
};

class Exporter {
 public:
  // `ox`, `oy`: the window's origin in the tree's coordinates; `scale`: window pixels per tree unit.
  // `said`: the announcements to show (the last few, oldest first). `now`: seconds (the 4 Hz value pacing).
  const Frame& build(const Tree& t, const std::vector<Announcement>& said, double now, double ox = 0, double oy = 0,
                     double scale = 1);
  // K-475 A7d: one OS window's share (see Part); the whole tree is Part{} (the main window, nothing detached).
  const Frame& build(const Tree& t, const std::vector<Announcement>& said, double now, double ox, double oy, double scale,
                     const Part& part);
  void reset();  // forget what was sent: the next frame is sent whole
  const Frame& frame() const { return frame_; }

 private:
  struct Sent {
    uint64_t shape = 0;  // role, name, states, place, children
    uint64_t value = 0;  // the value text and number
    double at = -1e9;
  };
  std::unordered_map<uint64_t, Sent> sent_;
  Frame frame_;
};

// The announcements to keep under the live node: the last `keep` (oldest first).
std::vector<Announcement> recentAnnouncements(const Announcer& a, size_t keep = 3);

}  // namespace gl::a11y::platform
