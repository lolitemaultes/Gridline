// Gridline - K-619: margins and sizes inside a plugin editor, measured from what it drew (the audit's scene, AlignCheck.h).
// Pure geometry (no ImGui), shared by --layout-audit (look_margins.tsv) and tests/test_k619_look_margins.cpp.
//   M1 an item too close to its section's edge (12 px, 10 at the top)     M2 one too close to its graph's frame (8 px)
//   M3 an item or a section too close to the editor's edge (12 px)        M4 two neighbours too close (8 px)
//   M5 a text size other than 11 or 12 (one large readout: up to 16)      M6 a knob that is not 26, 30 or 40 px
// One finding per item and rule, with its worst side; half a pixel is forgiven.
#pragma once
#include <cmath>
#include <string>
#include <vector>
#include "LookLint.h"

namespace gl::look {

struct MarginRules {
  float edge = 12, top = 10, graph = 8, window = 12, gap = 8, forgive = 0.5f;
};
struct Margin {
  std::string rule, what, beside;
  float have = 0, need = 0;
  Box at;
  std::string part;  // which part of the editor it is: "title row", "caption" (a dial's name or value, a control's name over it),
                     // "control text", "graph text", "knob", "control", "graph", "section" or "loose text" (placed by the editor itself)
};

namespace detail {
inline float gapOf(const Box& a, const Box& b) {  // the larger of the free width and the free height between two boxes
  return std::max(std::max(a.x0, b.x0) - std::min(a.x1, b.x1), std::max(a.y0, b.y0) - std::min(a.y1, b.y1));
}
}  // namespace detail

inline std::vector<Margin> margins(const align::Scene& sc, const Box& editor, const std::vector<Box>& cells = {}, const MarginRules& R = {}) {
  struct It {
    Box r;
    std::string what;
    bool text = false, dial = false;
    float size = 0;
  };
  std::vector<Margin> out;
  std::vector<Box> sections, graphs;
  for (const align::Frame& f : sc.frames) {
    if (!editor.holds(f.r, 2.0f)) continue;
    std::vector<Box>* to = f.what == "section" || f.what == "panel" ? &sections : (f.what == "display" || f.what == "graph" || f.what == "well") && f.r.w() >= 40 && f.r.h() >= 24 ? &graphs : nullptr;
    if (to && std::none_of(to->begin(), to->end(), [&](const Box& b) { return b.holds(f.r) && f.r.holds(b); })) to->push_back(f.r);
  }
  auto smallest = [](const std::vector<Box>& v, const Box& b) {
    const Box* best = nullptr;
    for (const Box& s : v)
      if (detail::inside(s, b, 0.0f) && s.area() > b.area() * 1.1f && (!best || s.area() < best->area())) best = &s;
    return best;
  };
  auto isFrame = [&](const std::vector<Box>& v, const Box& b) {
    return std::any_of(v.begin(), v.end(), [&](const Box& s) { return s.holds(b, 3.0f) && b.area() > 0.8f * s.area(); });
  };
  auto cell = [&](const Box& b) { return std::any_of(cells.begin(), cells.end(), [&](const Box& c) { return c.holds(b, 1.0f); }); };
  // controls: the sides of one switch (one height, touching) are one item; a graph's own hit area is none
  std::vector<It> items;
  std::vector<const align::Ctl*> cs;
  for (const align::Ctl& c : sc.ctls)
    if (editor.contains(c.r.cx(), c.r.cy()) && c.r.w() >= 6 && c.r.h() >= 6 && c.kind != align::kPad && !isFrame(graphs, c.r) && !isFrame(sections, c.r)) cs.push_back(&c);
  std::sort(cs.begin(), cs.end(), [](const align::Ctl* a, const align::Ctl* b) { return a->r.x0 < b->r.x0; });
  for (const align::Ctl* c : cs) {
    if (std::any_of(cs.begin(), cs.end(), [&](const align::Ctl* o) { return o != c && o->r.holds(c->r) && (o->r.area() > c->r.area() + 1 || o < c); })) continue;  // in a larger control
    const bool dial = align::detail::isDial(*c) && c->kind == align::kKnob;
    It* join = nullptr;
    if (!dial)
      for (It& i : items)
        if (!i.dial && std::fabs(i.r.y0 - c->r.y0) < 1.5f && std::fabs(i.r.y1 - c->r.y1) < 1.5f && std::fabs(c->r.x0 - i.r.x1) < 2.0f) join = &i;
    if (join) join->r.x1 = std::max(join->r.x1, c->r.x1);
    else items.push_back({c->r, c->what, false, dial, 0});
  }
  const size_t nCtl = items.size();
  for (const align::Text& t : sc.texts) {
    if (t.alpha < 0.05f || !detail::isWord(t.str) || std::fabs(t.zs - 1.0f) > 1e-3f || !editor.contains(t.r.cx(), t.r.cy())) continue;
    const Box ink{t.r.x0, t.baseline - 0.728f * t.size, t.r.x1, t.baseline};  // its capitals
    if (t.size < 10.75f || t.size > 16.25f || (t.size > 12.25f && t.size < 14.0f) || (t.size > 11.25f && t.size < 11.75f))
      out.push_back({"M5", t.str, "", t.size, t.size < 10.75f || t.size < 11.75f ? 11.0f : t.size > 16.25f ? 16.0f : 12.0f, ink, ""});
    const bool own = std::any_of(items.begin(), items.begin() + static_cast<std::ptrdiff_t>(nCtl), [&](const It& i) { return detail::inside(i.r, ink, 0.0f) && i.r.h() < 120.0f; });
    if (!own) items.push_back({ink, t.str, true, false, t.size});
  }
  for (size_t i = 0; i < nCtl; ++i) {
    const float d = std::max(items[i].r.w(), items[i].r.h());
    if (items[i].dial && std::fabs(d - 26) > 1 && std::fabs(d - 30) > 1 && std::fabs(d - 40) > 1)
      out.push_back({"M6", items[i].what, "", d, d < 28 ? 26.0f : d < 35 ? 30.0f : 40.0f, items[i].r, ""});
  }
  auto edge = [&](const char* rule, const Box& in, const Box& b, const std::string& what, float side, float top) {
    const float have[4] = {b.x0 - in.x0, in.x1 - b.x1, in.y1 - b.y1, b.y0 - in.y0};
    int worst = -1;
    float miss = R.forgive;
    for (int s = 0; s < 4; ++s) {
      const float m = (s == 3 ? top : side) - have[s];
      if (m > miss) miss = m, worst = s;
    }
    static const char* const kSide[] = {"left", "right", "bottom", "top"};
    if (worst >= 0) out.push_back({rule, what, kSide[worst], have[worst], worst == 3 ? top : side, b, ""});
  };
  auto place = [&](const Box& b, const std::string& what) {
    const Box *g = smallest(graphs, b), *s = smallest(sections, b);
    if (g && (!s || g->area() <= s->area())) edge("M2", *g, b, what, R.graph, R.graph);
    else if (s) edge("M1", *s, b, what, R.edge, R.top);
    else edge("M3", editor, b, what, R.window, R.window);
  };
  for (const It& i : items)
    if (!cell(i.r)) place(i.r, i.what);
  for (const Box& g : graphs)
    if (!smallest(graphs, g) && !isFrame(sections, g)) place(g, "graph");
  for (const Box& s : sections)
    if (!smallest(sections, s) && s.area() < 0.9f * editor.area()) edge("M3", editor, s, "section", R.window, R.window);
  // neighbours of one place; a control with its own caption over or under it, a name with its value and the lines of one
  // text are one block
  for (size_t a = 0; a < items.size(); ++a) {
    const It* closest = nullptr;
    float have = R.gap - R.forgive;
    for (size_t b = 0; b < items.size(); ++b) {
      const It &x = items[a], &y = items[b];
      if (a == b || (x.text == y.text && b < a) || (x.text && !y.text)) continue;
      const float g = detail::gapOf(x.r, y.r);
      if (g >= have || g < -1.0f || (cell(x.r) && cell(y.r)) || smallest(sections, x.r) != smallest(sections, y.r) || smallest(graphs, x.r) != smallest(graphs, y.r)) continue;
      const bool stacked = std::min(x.r.x1, y.r.x1) > std::max(x.r.x0, y.r.x0);
      const bool aligned = std::fabs(x.r.cx() - y.r.cx()) < 4.0f || std::fabs(x.r.x0 - y.r.x0) < 4.0f || std::fabs(x.r.x1 - y.r.x1) < 4.0f;
      const bool dialWord = !x.text && !x.dial && y.text && std::any_of(items.begin(), items.begin() + static_cast<std::ptrdiff_t>(nCtl), [&](const It& d) {
        return d.dial && std::fabs(d.r.cx() - y.r.cx()) < 4.0f && y.r.y0 > d.r.y1 - 2.0f && y.r.y0 < d.r.y1 + 36.0f;  // a dial's name or value
      });
      if (stacked && aligned && y.text && !dialWord) continue;
      have = g, closest = &y;
    }
    if (closest) out.push_back({"M4", items[a].what, closest->what, std::max(0.0f, have), R.gap, items[a].r, ""});
  }
  auto partOf = [&](const Margin& m) -> std::string {
    const Box& b = m.at;
    if (m.what == "graph" || m.what == "section") return m.what;
    for (size_t i = 0; i < nCtl; ++i)
      if (items[i].what == m.what && items[i].r.holds(b, 0.5f) && b.holds(items[i].r, 0.5f)) return items[i].dial ? "knob" : "control";
    const Box *s = smallest(sections, b), *g = smallest(graphs, b);
    const bool inGraph = g && (!s || g->area() <= s->area());
    if (s && !inGraph && b.y0 - s->y0 < 24.0f) return "title row";
    for (size_t i = 0; i < nCtl; ++i) {
      const Box& c = items[i].r;
      if (c.h() < 120.0f && detail::inside(c, b, 0.0f)) return "control text";
      if (items[i].dial && std::fabs(c.cx() - b.cx()) < 6.0f && ((b.y0 > c.y1 - 6.0f && b.y0 < c.y1 + 36.0f) || (b.y1 < c.y0 + 4.0f && b.y1 > c.y0 - 16.0f))) return "caption";
      if (!items[i].dial && c.h() < 40.0f && b.y1 < c.y0 + 1.0f && b.y1 > c.y0 - 16.0f && std::fabs(b.x0 - c.x0) < 6.0f) return "caption";
    }
    return inGraph ? "graph text" : "loose text";
  };
  for (Margin& m : out) m.part = partOf(m);
  return out;
}

}  // namespace gl::look
