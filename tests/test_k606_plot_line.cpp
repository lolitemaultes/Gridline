// Gridline - K-606: a graph's line keeps one width where two of its points lie on each other (src/app/PlotLine.h).
// The line's triangles are filled into a picture here, as the screen does it, and the widest spot is measured.
//   gridline_tests_k606_plot_line                         the checks
//   gridline_tests_k606_plot_line <ppm> <x0> <y0> <x1> <y1>   a screenshot's graph: "line <usual width> widest <width> at x y"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>
#include "../third_party/imgui/imgui.h"
#include "../third_party/imgui/imgui_internal.h"
#include "Check.h"
#include "app/PlotLine.h"

namespace {

struct Ink {
  int w = 0, h = 0;
  std::vector<char> on;
  bool at(int x, int y) const { return on[static_cast<size_t>(y * w + x)] != 0; }
};
struct Width {
  int usual = 0, widest = 0, x = 0, y = 0;  // px
};

// Usual: the line's height in the middle one of its columns. Widest: the side of the largest square that is all line.
Width widthOf(const Ink& p) {
  Width r;
  std::vector<int> heights;
  for (int x = 0; x < p.w; ++x) {
    int n = 0;
    for (int y = 0; y < p.h; ++y) n += p.at(x, y);
    if (n > 0) heights.push_back(n);
  }
  if (heights.empty()) return r;
  std::sort(heights.begin(), heights.end());
  r.usual = heights[heights.size() / 4];
  std::vector<int> side(p.on.size(), 0);
  for (int y = 0; y < p.h; ++y)
    for (int x = 0; x < p.w; ++x) {
      if (!p.at(x, y)) continue;
      int s = 1;
      if (x > 0 && y > 0) s = 1 + std::min({side[static_cast<size_t>((y - 1) * p.w + x)], side[static_cast<size_t>(y * p.w + x - 1)], side[static_cast<size_t>((y - 1) * p.w + x - 1)]});
      side[static_cast<size_t>(y * p.w + x)] = s;
      if (s > r.widest) r.widest = s, r.x = x, r.y = y;
    }
  return r;
}

// The draw list's triangles, as covered pixels (at least half of the colour).
Ink fill(const ImDrawList& dl, int w, int h) {
  Ink p{w, h, std::vector<char>(static_cast<size_t>(w * h), 0)};
  for (int i = 0; i + 2 < dl.IdxBuffer.Size; i += 3) {
    const ImDrawVert v[3] = {dl.VtxBuffer[static_cast<int>(dl.IdxBuffer[i])], dl.VtxBuffer[static_cast<int>(dl.IdxBuffer[i + 1])], dl.VtxBuffer[static_cast<int>(dl.IdxBuffer[i + 2])]};
    const float area = (v[1].pos.x - v[0].pos.x) * (v[2].pos.y - v[0].pos.y) - (v[2].pos.x - v[0].pos.x) * (v[1].pos.y - v[0].pos.y);
    if (std::fabs(area) < 1e-9f) continue;
    const int x0 = std::max(0, static_cast<int>(std::min({v[0].pos.x, v[1].pos.x, v[2].pos.x}))), x1 = std::min(w - 1, static_cast<int>(std::max({v[0].pos.x, v[1].pos.x, v[2].pos.x})) + 1);
    const int y0 = std::max(0, static_cast<int>(std::min({v[0].pos.y, v[1].pos.y, v[2].pos.y}))), y1 = std::min(h - 1, static_cast<int>(std::max({v[0].pos.y, v[1].pos.y, v[2].pos.y})) + 1);
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x) {
        const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
        float b[3];
        for (int k = 0; k < 3; ++k) {
          const ImVec2 a = v[(k + 1) % 3].pos, c = v[(k + 2) % 3].pos;
          b[k] = ((c.x - a.x) * (py - a.y) - (px - a.x) * (c.y - a.y)) / area;
        }
        if (b[0] < 0 || b[1] < 0 || b[2] < 0) continue;
        float alpha = 0;
        for (int k = 0; k < 3; ++k) alpha += b[k] * static_cast<float>(v[k].col >> IM_COL32_A_SHIFT & 0xFF);
        if (alpha >= 127.5f) p.on[static_cast<size_t>(y * w + x)] = 1;
      }
  }
  return p;
}

using Points = std::vector<ImVec2>;
Width drawn(const Points& pts, float thick, bool plain) {
  ImDrawListSharedData shared;
  shared.InitialFlags = ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedFill;  // (not the lines' texture)
  shared.InitialFringeScale = 1.0f;
  ImDrawList dl(&shared);
  dl._ResetForNewFrame();
  dl.PushClipRect(ImVec2(0, 0), ImVec2(900, 300));
  if (plain) dl.AddPolyline(pts.data(), static_cast<int>(pts.size()), IM_COL32_WHITE, 0, thick);
  else gl::ui::plotLine(&dl, pts.data(), static_cast<int>(pts.size()), IM_COL32_WHITE, thick);
  return widthOf(fill(dl, 900, 300));
}

// A peak: up along x = 100 and back down, `lean` px to the right over 150 px. How wide the upstroke is just under the tip
// against half way down, and how far ink reaches over the tip. (Drawn pale over white the joint's overlap would show too.)
struct Peak {
  double under = 0, half = 0, over = 0;
};
// `close`: with points right beside the tip, as a curve sampled a pixel apart has them (1: after it, 2: before it, 3: both).
Peak peak(float lean, float thick, bool plain, int close = 0) {
  ImDrawListSharedData shared;
  shared.InitialFlags = ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedFill;
  shared.InitialFringeScale = 1.0f;
  ImDrawList dl(&shared);
  dl._ResetForNewFrame();
  dl.PushClipRect(ImVec2(0, 0), ImVec2(900, 300));
  Points pts = {{98, 200}};
  for (const float d : {3.0f, 2.0f, 0.8f})
    if (close & 2) pts.push_back(ImVec2(100 - d / 75, 50 + d));
  pts.push_back(ImVec2(100, 50));
  for (const float d : {0.8f, 2.0f, 3.0f})
    if (close & 1) pts.push_back(ImVec2(100 + lean * d / 150, 50 + d));
  pts.push_back(ImVec2(100 + lean, 200));
  const int n = static_cast<int>(pts.size());
  if (plain) dl.AddPolyline(pts.data(), n, IM_COL32_WHITE, 0, thick);
  else gl::ui::plotLine(&dl, pts.data(), n, IM_COL32_WHITE, thick);
  Peak r;
  // The left edge of the upstroke against its middle line, from the triangles themselves.
  auto left = [&](float y) {
    float x = 1e9f;
    for (int i = 0; i + 2 < dl.IdxBuffer.Size; i += 3)
      for (int k = 0; k < 3; ++k) {
        const ImVec2 a = dl.VtxBuffer[static_cast<int>(dl.IdxBuffer[i + k])].pos, b = dl.VtxBuffer[static_cast<int>(dl.IdxBuffer[i + (k + 1) % 3])].pos;
        if ((a.y - y) * (b.y - y) > 0 || a.y == b.y) continue;
        x = std::min(x, a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y));
      }
    return static_cast<double>(98.0f + (200 - y) / 150 * 2 - x);
  };
  r.under = left(50 + thick), r.half = left(125);
  float top = 1e9f;
  for (const ImDrawVert& v : dl.VtxBuffer) top = std::min(top, v.pos.y);
  r.over = static_cast<double>(50 - top);
  return r;
}

// Clipper's preview: a pale line (as much of its colour as `kPale`) down to a tip and up again, three points a step apart,
// one point wide and so drawn from the texture of ready lines (its soft edges are played here). How much of the colour each
// pixel of the screen holds; `scale` pixels to a point.
constexpr double kPale = 0.45;
struct Tip {
  float before, at, after;  // points down
};
using Ground = std::vector<std::vector<double>>;
Ground pale(const Tip& tip, float step, int scale, bool legs) {
  constexpr float kThick = 1.0f, kReach = kThick * 0.5f + 1.0f;  // (ImGui draws such a line this far to both sides of its middle)
  ImDrawListSharedData shared;
  shared.InitialFlags = ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedLinesUseTex | ImDrawListFlags_AntiAliasedFill;
  shared.InitialFringeScale = 1.0f;
  std::vector<ImVec4> across(static_cast<size_t>(IM_DRAWLIST_TEX_LINES_WIDTH_MAX) + 1, ImVec4(0, 0, 1, 0));  // u: from one edge to the other
  shared.TexUvLines = across.data();
  ImDrawList dl(&shared);
  dl._ResetForNewFrame();
  dl.PushClipRect(ImVec2(0, 0), ImVec2(900, 300));
  const float y0 = 80 - tip.at;  // the tip at 20, 80
  const ImVec2 pts[3] = {{20 - step, y0 + tip.before}, {20, 80}, {20 + step, y0 + tip.after}};
  if (legs) gl::ui::plotLegs(&dl, pts, 3, IM_COL32_WHITE, kThick);
  else gl::ui::plotLine(&dl, pts, 3, IM_COL32_WHITE, kThick);
  Ground ink(static_cast<size_t>(100 * scale), std::vector<double>(static_cast<size_t>(40 * scale), 0.0));
  for (int y = 0; y < 100 * scale; ++y)
    for (int x = 0; x < 40 * scale; ++x) {
      const float px = (static_cast<float>(x) + 0.5f) / static_cast<float>(scale), py = (static_cast<float>(y) + 0.5f) / static_cast<float>(scale);
      double clear = 1;
      for (int i = 0; i + 2 < dl.IdxBuffer.Size; i += 3) {
        const ImDrawVert &a = dl.VtxBuffer[static_cast<int>(dl.IdxBuffer[i])], &b = dl.VtxBuffer[static_cast<int>(dl.IdxBuffer[i + 1])], &c = dl.VtxBuffer[static_cast<int>(dl.IdxBuffer[i + 2])];
        const float area = (b.pos.x - a.pos.x) * (c.pos.y - a.pos.y) - (c.pos.x - a.pos.x) * (b.pos.y - a.pos.y);
        if (std::fabs(area) < 1e-9f) continue;
        const float u = ((px - a.pos.x) * (c.pos.y - a.pos.y) - (c.pos.x - a.pos.x) * (py - a.pos.y)) / area;
        const float v = ((b.pos.x - a.pos.x) * (py - a.pos.y) - (px - a.pos.x) * (b.pos.y - a.pos.y)) / area;
        if (u < 0 || v < 0 || u + v > 1) continue;
        const float off = std::fabs((a.uv.x * (1 - u - v) + b.uv.x * u + c.uv.x * v) * 2 - 1) * kReach;
        clear *= 1 - kPale * static_cast<double>(std::min(1.0f, std::max(0.0f, kThick * 0.5f + 0.5f - off)));
      }
      ink[static_cast<size_t>(y)][static_cast<size_t>(x)] = 1 - clear;
    }
  return ink;
}

int measure(char** a) {
  std::ifstream f(a[1], std::ios::binary);
  std::string magic;
  int w = 0, h = 0, top = 0;
  f >> magic >> w >> h >> top;
  f.get();
  if (magic != "P6" || w <= 0 || h <= 0) return 2;
  std::vector<unsigned char> px(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
  f.read(reinterpret_cast<char*>(px.data()), static_cast<std::streamsize>(px.size()));
  const int x0 = std::atoi(a[2]), y0 = std::atoi(a[3]), x1 = std::min(w, std::atoi(a[4])), y1 = std::min(h, std::atoi(a[5]));
  if (!f || x0 < 0 || y0 < 0 || x1 <= x0 || y1 <= y0) return 2;
  // The well's own colour is the commonest one, the line's the one farthest from it.
  auto grey = [&](int x, int y) {
    const size_t i = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 3;
    return px[i] + px[i + 1] + px[i + 2];
  };
  std::vector<int> count(766, 0);
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x) ++count[static_cast<size_t>(grey(x, y))];
  const int well = static_cast<int>(std::max_element(count.begin(), count.end()) - count.begin());
  int far = 0;
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x) far = std::max(far, std::abs(grey(x, y) - well));
  Ink p{x1 - x0, y1 - y0, {}};
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x) p.on.push_back(std::abs(grey(x, y) - well) * 10 > far * 7);
  const Width r = widthOf(p);
  std::printf("line %d widest %d at %d %d\n", r.usual, r.widest, x0 + r.x, y0 + r.y);
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 6) return measure(argv);
  // An envelope's stages: each one with its two ends, so a stage without time gives a point twice or more.
  const Points hold = {{20, 200}, {20, 200}, {120, 20}, {200, 20}, {200, 20}, {400, 120}, {600, 120}, {600, 120}, {700, 200}};
  Points stages = {{20, 200}};
  auto stage = [&](float x0, float x1, float y0, float y1) {
    for (int i = 0; i <= 24; ++i) stages.push_back(ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / 24, y0 + (y1 - y0) * static_cast<float>(i) / 24));
  };
  stage(20, 120, 200, 20), stage(120, 120, 20, 20), stage(120, 300, 20, 120), stage(300, 600, 120, 120), stage(600, 600, 120, 120), stage(600, 800, 120, 200);
  Points nearly = {{20.3f, 200.1f}, {120.7f, 20.4f}, {200.1f, 20.4f}, {200.1001f, 20.4001f}, {200.1002f, 20.4f}, {400, 120}, {600, 120}, {600.0001f, 119.9999f}, {700, 200}};
  for (const float thick : {1.5f, 2.0f, 4.0f}) {
    const int most = static_cast<int>(std::ceil(thick)) + 1;  // (a line's bend may be a little wider than the line)
    const std::string t = " (" + std::to_string(thick).substr(0, 3) + " px)";
    for (const auto& [name, pts] : {std::pair<const char*, const Points*>{"points twice", &hold}, {"stages without time", &stages}, {"points almost twice", &nearly}}) {
      const Width r = drawn(*pts, thick, false);
      std::printf("%s%s: %d px, widest %d at %d,%d; drawn plainly %d\n", name, t.c_str(), r.usual, r.widest, r.x, r.y, drawn(*pts, thick, true).widest);
      expect(r.usual > 0 && r.widest <= most, (std::string(name) + ": one width" + t).c_str());
    }
  }
  expect(drawn(hold, 4.0f, true).widest > 6, "(the plain line does swell there: this test sees it)");
  // A peak: as wide at the tip as below it, and no spike over it.
  double plainWorst = 0;
  for (const float thick : {2.0f, 4.0f, 10.0f})
    for (const float lean : {2.0f, 8.0f, 20.0f, 60.0f, 140.0f}) for (int close = 0; close < 4; ++close) {
      const Peak r = peak(lean, thick, false, close), old = peak(lean, thick, true, close);
      plainWorst = std::max({plainWorst, std::fabs(old.under - old.half) / old.half, old.over / static_cast<double>(thick) - 1});
      const std::string t = " (" + std::to_string(static_cast<int>(thick)) + " px, " + std::to_string(static_cast<int>(lean)) + " aside, close points " + std::to_string(close) + ")";
      std::printf("peak%s: half the width %.2f under the tip, %.2f half way, %.2f over it; drawn plainly %.2f %.2f %.2f\n", t.c_str(), r.under, r.half, r.over, old.under, old.half, old.over);
      expect(std::fabs(r.under - r.half) < 0.12 * r.half, ("a peak's stroke keeps its width up to the tip" + t).c_str());
      expect(r.over <= static_cast<double>(thick) * 0.5 + 1.5, ("no spike over a peak" + t).c_str());
    }
  expect(plainWorst > 0.5, "(the plain line's peak does thin out or spike: this test sees it)");
  // Clipper's grey input over its rose bars, at the preview's own tips: no foot beside a tip, nothing under it.
  double joined = 0;
  const Tip tips[] = {{-9.8f, 65.5f, 50.8f}, {39.1f, 60.7f, 27.9f}, {18.9f, 55.3f, 50.0f}, {36.7f, 51.4f, -17.5f}, {29.4f, 90.1f, 67.1f}, {25.5f, 65.7f, 57.0f}, {-22.2f, 79.9f, 0.4f}, {21.4f, 83.7f, 56.6f}};
  for (const int scale : {1, 2})
    for (const Tip& tip : tips) {
      // More than a point beside the tip's middle, in the last two points above it: the colour there. And under the tip.
      auto beside = [&](const Ground& g) {
        double most = 0;
        for (int y = 78 * scale; y < 82 * scale; ++y)
          for (int x = 0; x < 40 * scale; ++x) {
            const double off = std::fabs((static_cast<double>(x) + 0.5) / scale - 20);
            const double line = std::fabs((static_cast<double>(y) + 0.5) / scale - 80) * 1.52 / 10;  // (how far the flattest of these legs has moved)
            if (y >= 80 * scale + 1 || off > 1.0 + line) most = std::max(most, g[static_cast<size_t>(y)][static_cast<size_t>(x)]);
          }
        return most;
      };
      const double legs = beside(pale(tip, 1.52f, scale, true)), line = beside(pale(tip, 1.52f, scale, false));
      joined = std::max(joined, line);
      const std::string t = " (" + std::to_string(static_cast<int>(tip.at)) + " down, " + std::to_string(scale) + "00 %)";
      std::printf("foot%s: %.2f of the colour beside the tip; joined %.2f\n", t.c_str(), legs, line);
      expect(legs < 0.1, ("no foot beside a tip" + t).c_str());
    }
  expect(joined > 0.3, "(a joined tip does have one: this test sees it)");
  // What the line keeps: both ends, and every point of a curve sampled a pixel apart.
  Points out, curve;
  gl::ui::plotPoints(hold.data(), static_cast<int>(hold.size()), out);
  expect(out.size() == 6 && out.front().x == 20 && out.back().x == 700 && out.back().y == 200, "both ends stay, doubles go");
  for (int i = 0; i < 300; ++i) curve.push_back(ImVec2(static_cast<float>(i), 100 + 50 * std::sin(static_cast<float>(i) * 0.05f)));
  gl::ui::plotPoints(curve.data(), 300, out);
  expect(out.size() == 300, "a curve sampled a pixel apart keeps all its points");
  const ImVec2 same[3] = {{5, 5}, {5, 5}, {5, 5}};
  gl::ui::plotPoints(same, 3, out);
  expect(out.size() == 1, "one spot is one point");
  gl::ui::plotPoints(same, 0, out);
  expect(out.empty(), "nothing stays nothing");
  return finish();
}
