// Gridline - K-606: a graph's line drawn from points that may lie on each other. An envelope whose stage takes no time
// gives the same point twice, and there ImGui's line comes out twice as wide (the point has no direction of its own).
// plotLine leaves such points out, so the line keeps one width. Lines sampled a pixel apart are drawn as they always were.
// A peak that turns back on itself has the opposite trouble: the joint reaches along the line instead of across it, so the
// stroke thins out towards the tip and spikes stand beside it. Such a tip is cut off flat, half a line width down.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "../../third_party/imgui/imgui.h"

namespace gl::ui {

inline constexpr float kPlotMinStep = 0.25f;  // px: points closer than this are one

// The points of `pts` worth drawing; the first and the last one stay where they are.
inline void plotPoints(const ImVec2* pts, int n, std::vector<ImVec2>& out) {
  out.clear();
  auto same = [](ImVec2 a, ImVec2 b) { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) < kPlotMinStep * kPlotMinStep; };
  for (int i = 0; i < n; ++i)
    if (out.empty() || !same(out.back(), pts[i])) out.push_back(pts[i]);
  if (n > 1 && out.size() > 1) out.back() = pts[n - 1];
}

// A turn sharper than a right angle becomes two gentler ones, half of `thick` along the line before and behind the point:
// as far on both sides, whatever points lie in between (from uneven cuts the short piece would turn back again). Two such
// turns close together share what lies between them.
inline void plotBlunt(std::vector<ImVec2>& pts, float thick) {
  struct Turn {
    size_t at = 0;
    float s = 0;  // along the line
  };
  static thread_local std::vector<ImVec2> in;
  static thread_local std::vector<float> along;
  static thread_local std::vector<Turn> turns;
  turns.clear();
  if (pts.size() < 3) return;
  auto len = [](ImVec2 a, ImVec2 b) { return std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y)); };
  along.assign(1, 0.0f);
  for (size_t i = 1; i < pts.size(); ++i) {
    along.push_back(along.back() + len(pts[i - 1], pts[i]));
    if (i + 1 == pts.size()) break;
    const ImVec2 a(pts[i - 1].x - pts[i].x, pts[i - 1].y - pts[i].y), b(pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y);
    if (a.x * b.x + a.y * b.y > 0.05f * len(pts[i - 1], pts[i]) * len(pts[i], pts[i + 1])) turns.push_back({i, along.back()});
  }
  if (turns.empty()) return;
  in.assign(pts.begin(), pts.end());
  pts.clear();
  size_t next = 0;  // the first point not yet taken
  for (size_t k = 0; k < turns.size(); ++k) {
    const float s = turns[k].s, before = s - (k ? turns[k - 1].s : 0.0f), after = (k + 1 < turns.size() ? turns[k + 1].s : along.back()) - s;
    const float cut = std::min({thick * 0.5f, before * 0.45f, after * 0.45f});
    size_t lo = turns[k].at - 1, hi = turns[k].at + 1;  // the last point before the cut, the first behind it
    while (lo > 0 && along[lo] > s - cut) --lo;
    while (hi + 1 < in.size() && along[hi] < s + cut) ++hi;
    auto on = [&](size_t i, float at) {
      const float f = (at - along[i]) / std::max(along[i + 1] - along[i], 1e-6f);
      return ImVec2(in[i].x + (in[i + 1].x - in[i].x) * f, in[i].y + (in[i + 1].y - in[i].y) * f);
    };
    for (; next <= lo; ++next) pts.push_back(in[next]);
    pts.push_back(on(lo, s - cut));
    pts.push_back(on(hi - 1, s + cut));
    next = hi;
  }
  for (; next < in.size(); ++next) pts.push_back(in[next]);
}

inline void plotLine(ImDrawList* dl, const ImVec2* pts, int n, ImU32 col, float thick) {
  static thread_local std::vector<ImVec2> kept;
  plotPoints(pts, n, kept);
  plotBlunt(kept, thick);
  dl->AddPolyline(kept.data(), static_cast<int>(kept.size()), col, ImDrawFlags_None, thick);
}

// The same line for a pale colour over other drawing: at a turn sharper than a right angle it ends flat and starts again.
// plotLine's cut tip lies over itself there; in a full colour that does not show, in a pale one it is a bright foot beside
// the tip (Clipper's grey input over its rose bars).
inline void plotLegs(ImDrawList* dl, const ImVec2* pts, int n, ImU32 col, float thick) {
  static thread_local std::vector<ImVec2> kept;
  plotPoints(pts, n, kept);
  size_t from = 0;
  for (size_t i = 1; i < kept.size(); ++i) {
    if (i + 1 < kept.size()) {
      const ImVec2 a(kept[i - 1].x - kept[i].x, kept[i - 1].y - kept[i].y), b(kept[i + 1].x - kept[i].x, kept[i + 1].y - kept[i].y);
      if (a.x * b.x + a.y * b.y <= 0.0f) continue;
    }
    dl->AddPolyline(kept.data() + from, static_cast<int>(i - from + 1), col, ImDrawFlags_None, thick);
    from = i;
  }
}

}  // namespace gl::ui
