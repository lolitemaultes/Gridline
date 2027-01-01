// Gridline - K-544 (user 2026-12-17): related buttons never sit as separate boxes next to each other, and buttons on
// one row share one centre line. Pure geometry over the controls an audit collected (AlignCheck.h Ctl), used by the
// K-539 editor crawl (Thumbs.cpp) and the window alignment audit (--align-audit, AlignAudit.cpp):
//   crowd   two button-like items side by side on one row, the gap between them above 0 and below the group gap
//           (B2: 8 | rule | 8). Joined segments of one segmented control or On|Off pair touch (gap 0) and pass;
//           unrelated buttons have at least the group gap.
//   centre  two such neighbours (gap under twice the group gap) whose centre lines differ by more than 1 px.
//   grid    (design owner 12-17) fields (value bars, boxes, readouts; audit::nextField) on one row may sit on the section's
//           field grid (any gap under the group gap), but the gaps of one run of fields must be even: a gap more than
//           0.5 px off the run's usual gap is a finding. A button beside a field still needs the group gap.
// Button-like: not a dial, slider or pad, 10..40 px tall, at least 8 px wide, holding no other control.
// Cell grids (the Channel rack's steps, the Mixer's strip plates) are not button rows: their drawers mark each cell
// (alignaudit::nextGridCell) and two neighbouring marked cells are skipped; the same geometry unmarked is still flagged.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "AlignCheck.h"

namespace gl::crowd {

constexpr float kGroupGap = 8.0f;     // logical px: the B2 group gap
constexpr float kCentreTol = 1.0f;    // logical px
constexpr float kJoinedTol = 1.01f;   // a gap up to 1 px is "touching" (one control: the halves of a pair snap 1 px apart)

struct Finding {
  const char* rule = "";  // "crowd" or "centre"
  align::Box a, b;
  float off = 0;          // the gap (crowd) or the centre difference (centre), logical px
};

inline bool buttonLike(const align::Ctl& c) {
  if (c.kind == align::kKnob || c.kind == align::kSlider || c.kind == align::kPad) return false;
  if (align::detail::isDial(c)) return false;
  const float w = c.r.w(), h = c.r.h();
  return h >= 10.0f && h <= 40.0f && w >= 8.0f;
}

// One row: the two boxes overlap vertically by at least 60 % of the smaller height.
inline bool oneRow(const align::Box& a, const align::Box& b) {
  const float ov = align::overlapLen(a.y0, a.y1, b.y0, b.y1);
  return ov >= 0.6f * std::min(a.h(), b.h());
}

inline bool sameBox(const align::Box& a, const align::Box& b) {
  return std::fabs(a.x0 - b.x0) < 0.5f && std::fabs(a.y0 - b.y0) < 0.5f && std::fabs(a.x1 - b.x1) < 0.5f && std::fabs(a.y1 - b.y1) < 0.5f;
}

// The button-like boxes of a collection, without duplicates (a control registered by a helper and again as its ImGui
// item) and without boxes holding another box.
inline std::vector<align::Box> buttonBoxes(const std::vector<align::Ctl>& ctls) {
  std::vector<align::Box> items;
  for (const align::Ctl& c : ctls)
    if (buttonLike(c)) items.push_back(c.r);
  std::vector<align::Box> keep;
  for (size_t i = 0; i < items.size(); ++i) {
    bool drop = false;
    for (size_t j = 0; j < items.size() && !drop; ++j) {
      if (i == j) continue;
      const align::Box &a = items[i], &b = items[j];
      if (sameBox(a, b)) drop = j < i;
      else if (a.holds(b, 0.5f)) drop = true;
    }
    if (!drop) keep.push_back(items[i]);
  }
  return keep;
}

// `gridCells`: the boxes of marked grid cells (two neighbouring marked cells are not compared). `joinedLeft`: items
// marked as part of the control to their right (audit::nextJoined: a clickable name beside its pair), not compared
// with that neighbour.
inline std::vector<Finding> check(const std::vector<align::Ctl>& ctls, const std::vector<align::Box>& gridCells = {},
                                  const std::vector<align::Box>& joinedLeft = {}, const std::vector<align::Box>& fields = {}) {
  auto isField = [&](const align::Box& b) {
    for (const align::Box& g : fields)
      if (sameBox(g, b)) return true;
    return false;
  };
  auto isCell = [&](const align::Box& b) {
    for (const align::Box& g : gridCells)
      if (sameBox(g, b)) return true;
    return false;
  };
  const std::vector<align::Box> keep = buttonBoxes(ctls);
  struct FieldGap {
    align::Box a, b;
    float gap;
  };
  std::vector<FieldGap> runs;
  std::vector<Finding> out;
  for (size_t i = 0; i < keep.size(); ++i) {
    const align::Box& a = keep[i];
    // the nearest item to the right on the same row
    int best = -1;
    float bestGap = 1e9f;
    for (size_t j = 0; j < keep.size(); ++j) {
      if (i == j) continue;
      const align::Box& b = keep[j];
      if (!oneRow(a, b) || b.cx() <= a.cx()) continue;
      const float gap = b.x0 - a.x1;
      if (gap < -0.5f) continue;  // overlapping: the overlap rule's business
      if (gap < bestGap) bestGap = gap, best = static_cast<int>(j);
    }
    if (best < 0) continue;
    const align::Box& b = keep[static_cast<size_t>(best)];
    if (isCell(a) && isCell(b)) continue;
    if (std::any_of(joinedLeft.begin(), joinedLeft.end(), [&](const align::Box& j) { return sameBox(j, a); })) continue;
    if (isField(a) && isField(b) && bestGap < kGroupGap - 0.01f) {  // the section's field grid: checked for evenness below
      runs.push_back(FieldGap{a, b, bestGap});
      continue;
    }
    if (bestGap > kJoinedTol && bestGap < kGroupGap - 0.01f) out.push_back(Finding{"crowd", a, b, bestGap});
    const float dc = b.cy() - a.cy();
    // a row tab over a stack (at least 1.5x taller than its neighbour and spanning it top to bottom) is not on one line
    // with it: its centre is the stack's, not the neighbour's
    auto spans = [](const align::Box& tall, const align::Box& o) {
      return tall.h() >= 1.5f * o.h() && tall.y0 <= o.y0 + 0.5f && tall.y1 >= o.y1 - 0.5f;
    };
    const bool tab = spans(a, b) || spans(b, a);
    if (!tab && bestGap < 2.0f * kGroupGap && std::fabs(dc) > kCentreTol) out.push_back(Finding{"centre", a, b, dc});
  }
  // grid: chain the field-field gaps into runs (b of one is a of the next) and compare each gap with the run's usual one
  std::vector<bool> used(runs.size(), false);
  for (size_t i = 0; i < runs.size(); ++i) {
    if (used[i]) continue;
    bool head = true;  // a run starts at a gap whose left field is no other gap's right field
    for (const FieldGap& r : runs)
      if (sameBox(r.b, runs[i].a)) head = false;
    if (!head) continue;
    std::vector<size_t> chain{i};
    used[i] = true;
    for (bool more = true; more;) {
      more = false;
      for (size_t j = 0; j < runs.size(); ++j)
        if (!used[j] && sameBox(runs[j].a, runs[chain.back()].b)) chain.push_back(j), used[j] = true, more = true;
    }
    if (chain.size() < 2) continue;
    std::vector<float> g;
    for (size_t k : chain) g.push_back(runs[k].gap);
    std::vector<float> sorted = g;
    std::sort(sorted.begin(), sorted.end());
    const float usual = sorted[sorted.size() / 2];
    for (size_t k = 0; k < chain.size(); ++k)
      if (std::fabs(g[k] - usual) > 0.5f) out.push_back(Finding{"grid", runs[chain[k]].a, runs[chain[k]].b, g[k] - usual});
  }
  return out;
}

// Joined (design owner 12-18): two button-like items on one row that touch (gap up to 1 px) are one control only when
// one painted track holds them both (`tracks`: the boxes ui::face::track and the packs' segment tracks note with
// audit::track). Without a track they read as separate boxes butted together (Plasma's old Poly | Mono | Legato row):
// "joined", off = the gap. Grid cells and items marked joined to their neighbour (audit::nextJoined) are skipped.
inline std::vector<Finding> joined(const std::vector<align::Ctl>& ctls, const std::vector<align::Box>& tracks,
                                   const std::vector<align::Box>& gridCells = {}, const std::vector<align::Box>& joinedLeft = {}) {
  auto in = [](const std::vector<align::Box>& v, const align::Box& b) {
    return std::any_of(v.begin(), v.end(), [&](const align::Box& g) { return sameBox(g, b); });
  };
  const std::vector<align::Box> keep = buttonBoxes(ctls);
  std::vector<Finding> out;
  for (size_t i = 0; i < keep.size(); ++i) {
    const align::Box& a = keep[i];
    int best = -1;
    float bestGap = 1e9f;
    for (size_t j = 0; j < keep.size(); ++j) {
      if (i == j) continue;
      const align::Box& b = keep[j];
      if (!oneRow(a, b) || b.cx() <= a.cx()) continue;
      const float gap = b.x0 - a.x1;
      if (gap < -0.5f) continue;
      if (gap < bestGap) bestGap = gap, best = static_cast<int>(j);
    }
    if (best < 0 || bestGap > kJoinedTol) continue;
    const align::Box& b = keep[static_cast<size_t>(best)];
    if ((in(gridCells, a) && in(gridCells, b)) || in(joinedLeft, a)) continue;
    const bool oneTrack = std::any_of(tracks.begin(), tracks.end(), [&](const align::Box& t) { return t.holds(a, 1.0f) && t.holds(b, 1.0f); });
    if (!oneTrack) out.push_back(Finding{"joined", a, b, bestGap});
  }
  return out;
}

// K-544 (coordinator 12-17): a mark (a small glyph an editor draws in a cell and notes with audit::mark, e.g. a status
// dot) and the name beside it are one group: in a row of cells the gap from each mark to its name is the same.
inline std::vector<Finding> groupGaps(const std::vector<align::Ctl>& ctls, const std::vector<align::Text>& texts, const std::vector<align::Box>& marks) {
  struct G {
    align::Box cell, mark, name;
    float gap;
  };
  std::vector<G> gs;
  for (const align::Box& m : marks) {
    const float mx = m.cx(), my = m.cy();
    const align::Ctl* cell = nullptr;
    for (const align::Ctl& c : ctls)
      if (mx >= c.r.x0 && mx <= c.r.x1 && my >= c.r.y0 && my <= c.r.y1 && (!cell || c.r.w() * c.r.h() < cell->r.w() * cell->r.h())) cell = &c;
    if (!cell) continue;
    const align::Text* name = nullptr;  // the nearest run to the mark's right, in its cell
    for (const align::Text& t : texts) {
      if (t.ink.x0 < m.x1 - 0.5f || t.ink.cx() > cell->r.x1 || t.ink.cy() < cell->r.y0 || t.ink.cy() > cell->r.y1) continue;
      if (!name || t.ink.x0 < name->ink.x0) name = &t;
    }
    if (name) gs.push_back(G{cell->r, m, name->ink, name->ink.x0 - m.x1});
  }
  std::vector<Finding> out;
  std::vector<bool> done(gs.size(), false);
  for (size_t i = 0; i < gs.size(); ++i) {
    if (done[i]) continue;
    std::vector<size_t> row{i};  // cells of one row: the same top and height
    for (size_t j = i + 1; j < gs.size(); ++j)
      if (!done[j] && std::fabs(gs[j].cell.y0 - gs[i].cell.y0) < 1.0f && std::fabs(gs[j].cell.h() - gs[i].cell.h()) < 1.0f) row.push_back(j);
    for (size_t k : row) done[k] = true;
    if (row.size() < 2) continue;
    std::vector<float> g;
    for (size_t k : row) g.push_back(gs[k].gap);
    std::sort(g.begin(), g.end());
    const float usual = g[g.size() / 2];
    for (size_t k : row)
      if (std::fabs(gs[k].gap - usual) > kCentreTol) out.push_back(Finding{"centre", gs[k].mark, gs[k].name, gs[k].gap - usual});
  }
  return out;
}

// K-544 (coordinator 12-17): controls stacked in one column share their left and right edges. Two button-like items
// or fields one above the other (gap 0 .. 16 px, overlapping across at least 60 % of the narrower), both edges within
// 4 px of each other (one column), either off by more than 0.5 px: "edge" (a bigger difference is a deliberate width).
inline std::vector<Finding> edges(const std::vector<align::Ctl>& ctls) {
  std::vector<const align::Ctl*> cs;
  for (const align::Ctl& c : ctls)
    if (buttonLike(c) && std::none_of(cs.begin(), cs.end(), [&](const align::Ctl* o) { return sameBox(o->r, c.r); })) cs.push_back(&c);
  std::vector<Finding> out;
  for (const align::Ctl* a : cs) {
    const align::Ctl* below = nullptr;  // the nearest item under it in its column
    for (const align::Ctl* b : cs) {
      if (b == a) continue;
      const float gap = b->r.y0 - a->r.y1;
      if (gap < -0.5f || gap > 16.0f) continue;
      if (align::overlapLen(a->r.x0, a->r.x1, b->r.x0, b->r.x1) < 0.6f * std::min(a->r.w(), b->r.w())) continue;
      if (!below || b->r.y0 < below->r.y0) below = b;
    }
    if (!below) continue;
    const float dl = below->r.x0 - a->r.x0, dr = below->r.x1 - a->r.x1;
    // one column: both edges within 4 px of the item above (a tab over a narrower field whose right edges happen to
    // come close is not one); a finding when either edge is off by more than half a pixel
    if (std::fabs(dl) > 4.0f || std::fabs(dr) > 4.0f) continue;
    if (std::fabs(dl) > 0.5f || std::fabs(dr) > 0.5f) out.push_back(Finding{"edge", a->r, below->r, std::fabs(dr) > std::fabs(dl) ? dr : dl});
  }
  return out;
}

// "x,y wxh" of a box relative to an origin (reports).
inline std::string at(const align::Box& b, float ox, float oy) {
  char s[64];
  std::snprintf(s, sizeof s, "%.0f,%.0f %.0fx%.0f", static_cast<double>(b.x0 - ox), static_cast<double>(b.y0 - oy), static_cast<double>(b.w()),
                static_cast<double>(b.h()));
  return s;
}

}  // namespace gl::crowd
