// Gridline - K-475 A7: the accessibility tree flattened for a platform adapter (see A11yPlatform.h).
#include "A11yPlatform.h"

#include <cmath>
#include <cstring>
#include <unordered_set>

namespace gl::a11y::platform {
namespace {

struct Fnv {
  uint64_t h = 14695981039346656037ull;
  void bytes(const void* p, size_t n) {
    const auto* b = static_cast<const unsigned char*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  }
  template <class T>
  void pod(T v) { bytes(&v, sizeof v); }
  void str(const std::string& s) {
    pod(static_cast<uint64_t>(s.size()));
    bytes(s.data(), s.size());
  }
};

uint64_t usable(uint64_t h) { return h > 1 ? h : h + 0x9e3779b97f4a7c15ull; }

}  // namespace

uint8_t actionsFor(const Node& n) {
  if (n.states & state::Disabled) return 0;
  if (!n.imId) return n.role == Role::MenuItem && n.menuRef >= 0 ? action::Click : 0;  // a menu-tree row: pressed by running it
  if (!interactive(n.role)) return 0;
  uint8_t a = action::Focus | action::Scroll;
  switch (n.role) {
    case Role::Button: case Role::Toggle: case Role::Checkbox: case Role::Radio: case Role::ComboBox: case Role::MenuItem:
    case Role::Tab: case Role::ListItem: case Role::TreeItem: case Role::GridCell:
    case Role::Grid:  // K-475 sweep: Enter at its keyboard cursor (a11ykeys::gridKeys)
      a |= action::Click;
      break;
    default:
      break;
  }
  if (n.adjustable && n.hasNow && n.hasRange) a |= action::Step | action::SetValue;
  return a;
}

uint64_t hashId(const std::string& stableId) {
  Fnv f;
  f.bytes(stableId.data(), stableId.size());
  return usable(f.h);
}

std::vector<Announcement> recentAnnouncements(const Announcer& a, size_t keep) {
  std::vector<Announcement> all = a.since(0);
  if (all.size() > keep) all.erase(all.begin(), all.end() - static_cast<std::ptrdiff_t>(keep));
  return all;
}

void Exporter::reset() { sent_.clear(); }

const Frame& Exporter::build(const Tree& t, const std::vector<Announcement>& said, double now, double ox, double oy, double scale) {
  return build(t, said, now, ox, oy, scale, Part{});
}

const Frame& Exporter::build(const Tree& t, const std::vector<Announcement>& said, double now, double ox, double oy, double scale,
                             const Part& part) {
  Frame& f = frame_;
  f.nodes.clear();
  f.focus = 1;
  f.changed = 0;
  if (t.nodes.empty()) return f;
  const size_t n = t.nodes.size();
  f.nodes.reserve(n + said.size());
  std::unordered_set<uint64_t> used;
  used.reserve(n + said.size() + 1);
  auto unique = [&](uint64_t id) {  // a collision takes the next free value (in tree order: stable from frame to frame)
    while (!used.insert(id).second) id = usable(id + 0x9e3779b97f4a7c15ull);
    return id;
  };
  // K-475 A7d: which nodes are this window's: a top-level node by its viewport, the rest with their parent
  auto mine = [&](uint32_t vp) {
    if (!part.main) return vp == part.viewport;
    for (uint32_t d : part.detached)
      if (d == vp) return false;
    return true;
  };
  std::vector<int> pos(n, -1);  // a tree node's place in f.nodes (-1: not this window's)
  int live = -1;
  for (size_t i = 0; i < n; ++i) {
    const Node& src = t.nodes[i];
    const int p = src.parent;
    if (i > 0 && !(p <= 0 ? mine(src.viewport) : static_cast<size_t>(p) < n && pos[static_cast<size_t>(p)] >= 0)) continue;
    FlatNode fn;
    fn.index = static_cast<int>(i);
    if (i == 0) {
      fn.id = unique(part.main ? 1 : hashId(part.rootId));
      f.focus = fn.id;  // nothing focused here: this window's own root (a focus outside its nodes stops the adapter)
      if (!part.main) fn.text = part.rootName;
    } else {
      fn.id = unique(hashId(src.id));
    }
    if (i > 0 || part.main)  // (a detached window's root has no place of its own: its window says where it is)
      fn.x0 = (src.x0 - ox) * scale, fn.y0 = (src.y0 - oy) * scale, fn.x1 = (src.x1 - ox) * scale, fn.y1 = (src.y1 - oy) * scale;
    if (src.id == "announcements" && part.main) live = static_cast<int>(f.nodes.size());
    fn.imId = src.imId;
    fn.menuRef = src.menuRef;
    fn.actions = i == 0 ? 0 : actionsFor(src);
    if (i > 0 && (src.states & state::Focused)) f.focus = fn.id;  // the deepest: a control inside its focused pane
    pos[i] = static_cast<int>(f.nodes.size());
    f.nodes.push_back(std::move(fn));
  }
  for (size_t i = 1; i < n; ++i) {
    if (pos[i] < 0) continue;
    const int p = t.nodes[i].parent;
    const int at = p >= 0 && static_cast<size_t>(p) < n && pos[static_cast<size_t>(p)] >= 0 ? pos[static_cast<size_t>(p)] : 0;
    f.nodes[static_cast<size_t>(at)].children.push_back(f.nodes[static_cast<size_t>(pos[i])].id);
  }
  if (live >= 0)
    for (const Announcement& a : said) {
      FlatNode fn;
      fn.id = unique(hashId("announcements/#" + std::to_string(a.seq)));
      fn.live = a.assertive ? Live::Assertive : Live::Polite;
      fn.text = a.text;
      const FlatNode& host = f.nodes[static_cast<size_t>(live)];
      fn.x0 = host.x0, fn.y0 = host.y0, fn.x1 = host.x1, fn.y1 = host.y1;
      f.nodes[static_cast<size_t>(live)].children.push_back(fn.id);
      f.nodes.push_back(std::move(fn));
    }

  std::unordered_set<uint64_t> here;
  here.reserve(f.nodes.size());
  for (FlatNode& fn : f.nodes) {
    here.insert(fn.id);
    Fnv shape, value;
    shape.pod(static_cast<uint8_t>(fn.live));
    shape.str(fn.text);
    for (double v : {fn.x0, fn.y0, fn.x1, fn.y1}) shape.pod(static_cast<int64_t>(std::lround(v)));
    for (uint64_t c : fn.children) shape.pod(c);
    bool focused = false;
    if (fn.index >= 0) {
      const Node& src = t.nodes[static_cast<size_t>(fn.index)];
      shape.pod(static_cast<uint8_t>(src.role));
      shape.pod(src.states);
      shape.str(src.name);
      shape.str(src.desc);
      shape.str(src.shortcut);
      shape.pod(src.hasRange);
      if (src.hasRange) shape.pod(src.min), shape.pod(src.max), shape.pod(src.step);
      value.str(src.value);
      value.pod(src.hasNow);
      if (src.hasNow) value.pod(src.now);
      focused = (src.states & state::Focused) != 0;
    }
    auto it = sent_.find(fn.id);
    if (it == sent_.end()) {
      fn.changed = true;
    } else if (it->second.shape != shape.h) {
      fn.changed = true;
    } else if (it->second.value != value.h) {
      fn.changed = focused || now - it->second.at >= 0.25;  // moving values: at most 4 a second (the focused one at once)
    }
    if (fn.changed) {
      sent_[fn.id] = Sent{shape.h, value.h, now};
      ++f.changed;
    }
  }
  for (auto it = sent_.begin(); it != sent_.end();)  // gone: sent again in full if it comes back
    it = here.count(it->first) ? std::next(it) : sent_.erase(it);
  return f;
}

}  // namespace gl::a11y::platform
