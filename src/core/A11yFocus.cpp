// Gridline - K-475 A4: reading order, pane order and key steps (see A11yFocus.h).
#include "A11yFocus.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace gl::a11y {

std::vector<size_t> focusOrder(const std::vector<FocusItem>& items) {
  std::vector<size_t> byTop(items.size());
  std::iota(byTop.begin(), byTop.end(), size_t{0});
  auto layer = [&](size_t i) { return items[i].layer; };
  auto top = [&](size_t i) { return std::min(items[i].y0, items[i].y1); };
  auto left = [&](size_t i) { return std::min(items[i].x0, items[i].x1); };
  auto mid = [&](size_t i) { return (items[i].y0 + items[i].y1) * 0.5f; };
  std::stable_sort(byTop.begin(), byTop.end(), [&](size_t a, size_t b) { return layer(a) != layer(b) ? layer(a) > layer(b) : top(a) < top(b); });
  std::vector<size_t> out;
  out.reserve(items.size());
  size_t i = 0;
  while (i < byTop.size()) {
    const float rowMid = std::max(top(byTop[i]), mid(byTop[i]));
    size_t j = i + 1;
    while (j < byTop.size() && layer(byTop[j]) == layer(byTop[i]) && top(byTop[j]) <= rowMid) ++j;  // starts above the first item's middle: same row
    std::vector<size_t> row(byTop.begin() + static_cast<std::ptrdiff_t>(i), byTop.begin() + static_cast<std::ptrdiff_t>(j));
    std::stable_sort(row.begin(), row.end(), [&](size_t a, size_t b) {
      if (left(a) != left(b)) return left(a) < left(b);
      return a < b;  // drawing order
    });
    out.insert(out.end(), row.begin(), row.end());
    i = j;
  }
  return out;
}

std::vector<size_t> targetOrder(const std::vector<FocusItem>& items) {
  std::vector<size_t> all = focusOrder(items), out;
  for (size_t i : all)
    if (items[i].targetable) out.push_back(i);
  return out;
}

uint32_t nextInOrder(const std::vector<FocusItem>& items, const std::vector<size_t>& order, uint32_t current, int dir) {
  if (order.empty()) return 0;
  const int n = static_cast<int>(order.size());
  int at = -1;
  for (int k = 0; k < n; ++k)
    if (items[order[static_cast<size_t>(k)]].id == current) at = k;
  int next;
  if (at < 0) next = dir < 0 ? n - 1 : 0;
  else next = ((at + (dir < 0 ? -1 : 1)) % n + n) % n;
  return items[order[static_cast<size_t>(next)]].id;
}

namespace {
bool starts(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }
}  // namespace

int paneRank(bool tracker, const std::string& name, const std::string& region) {
  if (name.empty()) return -1;
  if (name == "##topbar") return 0;  // the top bar (menus and transport) first, in both layouts
  if (starts(name, "##") || starts(name, "WindowOverViewport") || starts(name, "Debug##")) return -1;  // hosts, popups, overlays
  if (tracker) {
    if (region == "tracker.header") return 10;
    if (region == "tracker.pages") return 20;
    if (region == "tracker.side") return 30;
    if (region == "tracker.lower") return 40;
    return region.empty() ? 90 : 80;
  }
  if (name == "Browser" || region == "studio.browser") return 10;
  if (name == "Channel rack") return 20;
  if (name == "Playlist") return 30;
  if (name == "Piano roll") return 40;
  if (region == "studio.main") return 50;
  if (name == "Mixer" || starts(region, "studio.mixer")) return 60;
  if (!region.empty()) return 70;
  return 90;  // floating windows: plugin editors and the rest
}

int nextPane(const std::vector<int>& ranks, int current, int dir) {
  std::vector<int> idx;
  for (int i = 0; i < static_cast<int>(ranks.size()); ++i)
    if (ranks[static_cast<size_t>(i)] >= 0) idx.push_back(i);
  if (idx.empty()) return -1;
  std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return ranks[static_cast<size_t>(a)] < ranks[static_cast<size_t>(b)]; });
  const int n = static_cast<int>(idx.size());
  int at = -1;
  for (int k = 0; k < n; ++k)
    if (idx[static_cast<size_t>(k)] == current) at = k;
  if (at < 0) return idx[dir < 0 ? static_cast<size_t>(n - 1) : 0];
  return idx[static_cast<size_t>(((at + (dir < 0 ? -1 : 1)) % n + n) % n)];
}

namespace {
float rectDistance(float px, float py, const FocusItem& r) {
  const float x0 = std::min(r.x0, r.x1), x1 = std::max(r.x0, r.x1), y0 = std::min(r.y0, r.y1), y1 = std::max(r.y0, r.y1);
  const float dx = std::max({x0 - px, 0.0f, px - x1}), dy = std::max({y0 - py, 0.0f, py - y1});
  return std::sqrt(dx * dx + dy * dy);
}
}  // namespace

float ringGap(float cx, float cy, float radius, float thickness, const FocusItem& r) {
  return rectDistance(cx, cy, r) - (radius + thickness * 0.5f);
}

float focusRingRadius(float cx, float cy, float want, float tight, float inset, float thickness, float clearance,
                      const std::vector<FocusItem>& neighbours, const FocusItem& clip) {
  const float half = thickness * 0.5f;
  float r = want;
  // inside the region, `clearance` from its edges
  const float x0 = std::min(clip.x0, clip.x1), x1 = std::max(clip.x0, clip.x1), y0 = std::min(clip.y0, clip.y1), y1 = std::max(clip.y0, clip.y1);
  if (x1 > x0 && y1 > y0) r = std::min(r, std::min({cx - x0, x1 - cx, cy - y0, y1 - cy}) - clearance - half);
  // `clearance` from every neighbour (one that holds the centre is the control itself: not a neighbour)
  for (const FocusItem& n : neighbours) {
    const float d = rectDistance(cx, cy, n);
    if (d <= 0.0f) continue;
    r = std::min(r, d - clearance - half);
  }
  if (!std::isfinite(r)) return inset;
  return r >= tight ? r : inset;  // no room outside the face: an inset ring
}

double stepValue(double norm, StepKey k, double fine, bool coarse, double defNorm) {
  if (!std::isfinite(norm)) norm = 0.0;
  if (!(fine > 0) || !std::isfinite(fine)) fine = 0.01;
  const double step = coarse ? fine * 10.0 : fine;
  double v = norm;
  switch (k) {
    case StepKey::Up: v = norm + step; break;
    case StepKey::Down: v = norm - step; break;
    case StepKey::PageUp: v = norm + 0.1; break;
    case StepKey::PageDown: v = norm - 0.1; break;
    case StepKey::Home: v = 0.0; break;
    case StepKey::End: v = 1.0; break;
    case StepKey::Reset: v = std::isfinite(defNorm) ? defNorm : norm; break;
  }
  return std::clamp(v, 0.0, 1.0);
}

std::string dropHintPart(const std::string& hint) {
  struct Part {
    size_t from, to, next;  // [from, to) its words, `next` where the one after it starts
  };
  std::vector<Part> parts;
  int depth = 0;
  size_t from = 0;
  for (size_t i = 0; i < hint.size(); ++i) {
    if (hint[i] == '(') ++depth;
    else if (hint[i] == ')') --depth;
    if (depth > 0) continue;
    size_t len = 0;
    if (hint.compare(i, 2, ", ") == 0) len = 2;
    else if (hint.compare(i, 3, "\xE3\x80\x81") == 0 || hint.compare(i, 3, "\xEF\xBC\x8C") == 0) len = 3;
    if (!len) continue;
    parts.push_back({from, i, i + len});
    from = i + len, i += len - 1;
  }
  parts.push_back({from, hint.size(), hint.size()});
  const size_t n = parts.size();
  if (n < 2) return {};
  const Part& p = parts[n > 3 ? n - 3 : 1];
  if (p.to == hint.size()) return hint.substr(0, parts[n - 2].to);
  return hint.substr(0, p.from) + hint.substr(p.next);
}

}  // namespace gl::a11y
