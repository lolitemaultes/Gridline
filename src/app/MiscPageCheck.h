// Gridline — K-522: the layout check of the channel window's Misc page. Pure geometry (no ImGui), shared by
// the page's probe (ChannelSettings.cpp, dev command "plugwin miscgeo") and the tests
// (tests/test_k522_misc_check.cpp, tests/k522_misc_page_app.cmake).
//
// Input: what the page drew, in logical px: its items (every interactive ImGui item: knobs, buttons,
// lists), its text runs (read back from the draw lists: box, baseline, size), its section headers (their
// text boxes), the window's clip rectangle and the page's origin. Output: findings, one per problem:
//   head-baseline  section headers side by side whose baselines differ
//   head-gap       a header's distance to its section's first control differs from the others'
//   head-col       headers stacked in one column whose left edges differ
//   grid           a header off the page's 8 px grid (from the page's left edge)
//   row            knobs of one row whose centres differ
//   pitch          knobs of one section's row at uneven distances (or a distance off the 8 px grid)
//   mixed          a button or list wedged into a row of knobs
//   ctl-row        buttons / lists of one row whose centres or heights differ
//   toggle-width   toggles side by side in one section whose widths differ
//   label          a value or name not centred under its knob
//   baseline       text of one size side by side whose baselines differ
//   gap            uneven space between the sections of a row, or between rows of sections
//   crammed        controls closer than 8 px side by side (4 px stacked)
//   overlap        controls over controls, text over text
//   clip           a control or text outside the window, or text cut by its clip rectangle
// A distance of 0.5 logical px or more (1 physical px at 200 %) is a finding.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "AlignCheck.h"

namespace gl::miscpage {

using align::Box;
using align::Finding;

enum Kind : int { kKnob = 0, kButton = 1, kList = 2, kGraph = 3 };  // (a graph: no control row, but it overlaps, clips and sits in its card)

struct Item {
  Box r;
  int kind = kButton;
  std::string label;
};
struct Run {
  Box r;  // layout box
  float baseline = 0, size = 0;
  bool clipped = false;
  std::string str;
};
struct Page {
  Box clip;                // the window's visible content rectangle
  float x0 = 0, y0 = 0;    // the page's origin (its first section's top-left)
  float noteEnd = 1e9f;    // the strict rules (rows, pitch, gaps) cover the note settings above this y
  std::vector<Item> items;
  std::vector<Run> texts;
  std::vector<Box> heads;  // section headers (text boxes), in drawing order
  std::vector<Box> cards;  // the sections' cards, when the page draws them (their edges then are the sections')
};

namespace detail {
inline float baselineOf(const Page& p, const Box& h) {  // the run that is the header (its baseline), else -1e9 (not drawn: scrolled out)
  for (const Run& t : p.texts)
    if (std::fabs(t.r.x0 - h.x0) < 1.0f && std::fabs(t.r.y0 - h.y0) < 3.0f) return t.baseline;
  return -1e9f;
}
inline bool vOverlapHalf(const Box& a, const Box& b) {
  return align::overlapLen(a.y0, a.y1, b.y0, b.y1) >= 0.5f * std::min(a.h(), b.h());
}
inline float onGrid(float v) {  // distance to the nearest multiple of 8
  const float m = std::fmod(std::fabs(v), 8.0f);
  return std::min(m, 8.0f - m);
}
inline std::string str(const char* f, double a, double b = 0, double c = 0, double d = 0) {
  char buf[200];
  std::snprintf(buf, sizeof buf, f, a, b, c, d);
  return buf;
}
}  // namespace detail

// The section (header index) that owns a box: the nearest header above it whose column holds its centre
// (a column runs from the header's left edge to the next header's in its row, or the page's right edge).
inline int sectionOf(const Page& p, const Box& r) {
  int best = -1;
  for (size_t i = 0; i < p.heads.size(); ++i) {
    const Box& h = p.heads[i];
    if (h.y0 > r.y0 + 0.5f) continue;
    float right = p.clip.x1;
    for (const Box& o : p.heads)
      if (std::fabs(o.y0 - h.y0) < 16 && o.x0 > h.x0 + 0.5f) right = std::min(right, o.x0);
    if (r.cx() < h.x0 - 0.5f || r.cx() >= right) continue;
    if (best < 0 || h.y0 > p.heads[static_cast<size_t>(best)].y0) best = static_cast<int>(i);
  }
  return best;
}

// A segmented control is one control: its segments ("##seg" items side by side on one line) are merged.
inline Page mergeSegments(const Page& in) {
  Page p = in;
  p.items.clear();
  for (const Item& it : in.items) {
    if (it.label == "##seg" && !p.items.empty()) {
      Item& b = p.items.back();
      if (b.label == "##seg" && std::fabs(b.r.y0 - it.r.y0) < 0.5f && std::fabs(b.r.y1 - it.r.y1) < 0.5f && it.r.x0 - b.r.x1 < 1.5f && it.r.x0 >= b.r.x1 - 0.5f) {
        b.r.x1 = it.r.x1;
        continue;
      }
    }
    p.items.push_back(it);
  }
  return p;
}

inline std::vector<Finding> check(const Page& page) {
  using namespace detail;
  const Page p = mergeSegments(page);
  std::vector<Finding> out;
  const float tol = 0.5f;
  auto add = [&](const char* rule, float off, const Box& a, const Box& b, const std::string& d) {
    Finding f;
    f.rule = rule, f.off = off, f.a = a, f.b = b, f.detail = d;
    out.push_back(f);
  };
  auto strict = [&](const Box& r) { return r.y0 < p.noteEnd; };
  const size_t nh = p.heads.size();
  std::vector<float> base(nh);
  for (size_t i = 0; i < nh; ++i) base[i] = baselineOf(p, p.heads[i]);
  auto seen = [&](size_t i) { return base[i] > -1e8f; };  // (a header scrolled out of the window: its text is not drawn)

  // Headers: one baseline per row, one left edge per column, on the 8 px grid.
  for (size_t i = 0; i < nh; ++i)
    for (size_t j = i + 1; j < nh; ++j) {
      const Box &a = p.heads[i], &b = p.heads[j];
      if (seen(i) && seen(j) && std::fabs(a.y0 - b.y0) < 16 && std::fabs(base[i] - base[j]) >= tol)
        add("head-baseline", base[j] - base[i], a, b, str("header baselines %.1f and %.1f", base[i] - p.y0, base[j] - p.y0));
      if (std::fabs(a.y0 - b.y0) >= 16 && std::fabs(a.x0 - b.x0) < 16 && std::fabs(a.x0 - b.x0) >= tol)
        add("head-col", b.x0 - a.x0, a, b, str("stacked headers start at x %.1f and %.1f", a.x0 - p.x0, b.x0 - p.x0));
    }
  for (size_t i = 0; i < nh; ++i)
    if (strict(p.heads[i]) && onGrid(p.heads[i].x0 - p.x0) >= tol)
      add("grid", onGrid(p.heads[i].x0 - p.x0), p.heads[i], Box{}, str("header at x %.1f, off the 8 px grid", p.heads[i].x0 - p.x0));

  // Each section: its controls and the header's distance to the first of them.
  std::vector<std::vector<size_t>> sec(nh);
  for (size_t k = 0; k < p.items.size(); ++k) {
    const int s = sectionOf(p, p.items[k].r);
    if (s >= 0) sec[static_cast<size_t>(s)].push_back(k);
  }
  std::vector<float> headGap(nh, -1);
  for (size_t i = 0; i < nh; ++i) {
    float top = 1e9f, topY1 = 0;
    for (size_t k : sec[i])
      if (p.items[k].r.y0 < top) top = p.items[k].r.y0, topY1 = p.items[k].r.y1;
    // (a section whose first control the window's bottom edge cuts: its text there is not drawn)
    if (top >= 1e9f || !seen(i) || (p.clip.h() > 0 && topY1 > p.clip.y1)) continue;
    // (text drawn over the first control, e.g. a knob's name over it, counts as the section's top too)
    for (const Run& t : p.texts)
      if (t.r.y0 > p.heads[i].y1 && t.r.y0 < top && sectionOf(p, t.r) == static_cast<int>(i)) top = t.r.y0;
    headGap[i] = top - base[i];
  }
  {
    std::vector<float> g;
    for (size_t i = 0; i < nh; ++i)
      if (headGap[i] >= 0 && strict(p.heads[i])) g.push_back(headGap[i]);
    const float med = align::detail::median(g);
    for (size_t i = 0; i < nh; ++i)
      if (headGap[i] >= 0 && strict(p.heads[i]) && std::fabs(headGap[i] - med) >= tol)
        add("head-gap", headGap[i] - med, p.heads[i], Box{}, str("first control %.1f px under the header's baseline (most: %.1f)", headGap[i], med));
  }

  // Knob rows: one centre line; within a section even distances on the 8 px grid; no button among them.
  std::vector<size_t> knobs, ctls;  // (items under 16 px tall are text hot spots, e.g. a short name's tooltip: no control)
  for (size_t k = 0; k < p.items.size(); ++k)
    if (strict(p.items[k].r) && p.items[k].kind != kGraph && (p.items[k].kind == kKnob || p.items[k].r.h() >= 16))
      (p.items[k].kind == kKnob ? knobs : ctls).push_back(k);
  for (size_t i = 0; i < knobs.size(); ++i)
    for (size_t j = i + 1; j < knobs.size(); ++j) {
      const Box &a = p.items[knobs[i]].r, &b = p.items[knobs[j]].r;
      if (align::detail::sameRow(a, b) && std::fabs(a.cy() - b.cy()) >= tol)
        add("row", b.cy() - a.cy(), a, b, str("knob centres at y %.1f and %.1f", a.cy() - p.y0, b.cy() - p.y0));
    }
  for (size_t s = 0; s < nh; ++s) {
    std::vector<Box> row;
    for (size_t k : sec[s])
      if (p.items[k].kind == kKnob && strict(p.items[k].r)) row.push_back(p.items[k].r);
    std::sort(row.begin(), row.end(), [](const Box& a, const Box& b) { return a.cy() + 0.001f * a.cx() < b.cy() + 0.001f * b.cx(); });
    float pitch = -1;
    for (size_t k = 1; k < row.size(); ++k) {
      if (std::fabs(row[k].cy() - row[k - 1].cy()) > 4) {
        pitch = -1;
        continue;
      }
      const float d = row[k].cx() - row[k - 1].cx();
      if (pitch < 0) {
        pitch = d;
        if (onGrid(d) >= tol) add("pitch", onGrid(d), row[k - 1], row[k], str("knob cells %.1f px apart, off the 8 px grid", d));
      } else if (std::fabs(d - pitch) >= tol) {
        add("pitch", d - pitch, row[k - 1], row[k], str("knob cells %.1f px apart, %.1f before", d, pitch));
      }
    }
  }
  for (size_t c : ctls) {
    const Box& b = p.items[c].r;
    for (size_t k : knobs) {
      const Box& kb = p.items[k].r;
      if (b.cy() > kb.y0 && b.cy() < kb.y1 && align::overlapLen(b.x0, b.x1, kb.x0, kb.x1) < 0 && sectionOf(p, b) == sectionOf(p, kb) &&
          std::min(std::fabs(b.x0 - kb.x1), std::fabs(kb.x0 - b.x1)) < 64) {
        add("mixed", 0, b, kb, "\"" + p.items[c].label + "\" sits in a row of knobs");
        break;
      }
    }
  }
  for (size_t i = 0; i < ctls.size(); ++i)
    for (size_t j = i + 1; j < ctls.size(); ++j) {
      const Item &a = p.items[ctls[i]], &b = p.items[ctls[j]];
      if (!align::detail::sameRow(a.r, b.r)) continue;
      // (a segmented control's segments sit inset in its frame: its centre counts, not its height)
      const bool seg = a.label == "##seg" || b.label == "##seg";
      if (std::fabs(a.r.cy() - b.r.cy()) >= tol || (!seg && std::fabs(a.r.h() - b.r.h()) >= tol))
        add("ctl-row", b.r.cy() - a.r.cy(), a.r, b.r,
            "\"" + a.label + "\" and \"" + b.label + "\": " + str("centres %.1f / %.1f, heights %.1f / %.1f", a.r.cy() - p.y0, b.r.cy() - p.y0, a.r.h(), b.r.h()));
    }

  // Toggles side by side in one section: one width (a segmented control's segments and the lists are no toggles).
  for (size_t i = 0; i < ctls.size(); ++i)
    for (size_t j = i + 1; j < ctls.size(); ++j) {
      const Item &a = p.items[ctls[i]], &b = p.items[ctls[j]];
      if (a.kind != kButton || b.kind != kButton || a.label.rfind("##", 0) == 0 || b.label.rfind("##", 0) == 0) continue;
      if (!align::detail::sameRow(a.r, b.r) || sectionOf(p, a.r) != sectionOf(p, b.r)) continue;
      if (std::fabs(a.r.w() - b.r.w()) >= tol)
        add("toggle-width", b.r.w() - a.r.w(), a.r, b.r, "\"" + a.label + "\" and \"" + b.label + "\" " + str("%.1f and %.1f px wide", a.r.w(), b.r.w()));
    }

  // A knob's value and name: centred under it (a run's centre within 1 px: whole-px text placement).
  for (size_t k : knobs) {
    const Box& kb = p.items[k].r;
    for (const Run& t : p.texts) {
      if (t.r.y0 < kb.y1 - 0.5f || t.r.y0 > kb.y1 + 20 || align::overlapLen(t.r.x0, t.r.x1, kb.x0, kb.x1) <= 0) continue;
      if (std::fabs(t.r.cx() - kb.cx()) >= 1.0f)
        add("label", t.r.cx() - kb.cx(), t.r, kb, "\"" + t.str + "\" " + str("centred %.1f px off its knob", t.r.cx() - kb.cx()));
    }
  }
  // Text of one size side by side: one baseline.
  for (size_t i = 0; i < p.texts.size(); ++i)
    for (size_t j = i + 1; j < p.texts.size(); ++j) {
      const Run &a = p.texts[i], &b = p.texts[j];
      if (!strict(a.r) || !strict(b.r) || std::fabs(a.size - b.size) > 0.01f || !vOverlapHalf(a.r, b.r)) continue;
      if (align::overlapLen(a.r.x0, a.r.x1, b.r.x0, b.r.x1) > 0) continue;
      if (std::fabs(a.baseline - b.baseline) >= tol)
        add("baseline", b.baseline - a.baseline, a.r, b.r, "\"" + a.str + "\" / \"" + b.str + "\" " + str("baselines %.1f / %.1f", a.baseline - p.y0, b.baseline - p.y0));
    }

  // Space between the sections of a row and between the rows: their cards' edges, when the page draws them.
  if (!p.cards.empty()) {
    std::vector<float> hg, vg;
    std::vector<std::pair<Box, Box>> hp, vp;
    for (const Box& a : p.cards) {
      if (!strict(a)) continue;
      int right = -1, below = -1;
      for (size_t j = 0; j < p.cards.size(); ++j) {
        const Box& b = p.cards[j];
        if (std::fabs(b.y0 - a.y0) < 0.5f && b.x0 > a.x0 && (right < 0 || b.x0 < p.cards[static_cast<size_t>(right)].x0)) right = static_cast<int>(j);
        if (b.y0 > a.y1 - 0.5f && strict(b) && (below < 0 || b.y0 < p.cards[static_cast<size_t>(below)].y0)) below = static_cast<int>(j);
      }
      if (right >= 0) hg.push_back(p.cards[static_cast<size_t>(right)].x0 - a.x1), hp.push_back({a, p.cards[static_cast<size_t>(right)]});
      if (below >= 0) vg.push_back(p.cards[static_cast<size_t>(below)].y0 - a.y1), vp.push_back({a, p.cards[static_cast<size_t>(below)]});
    }
    for (const float v : vg) hg.push_back(v);  // (insert: GCC 12.2 warns of a wrong delete that is not there)
    hp.insert(hp.end(), vp.begin(), vp.end());
    const float med = align::detail::median(hg);
    for (size_t k = 0; k < hg.size(); ++k)
      if (std::fabs(hg[k] - med) >= tol || onGrid(hg[k]) >= tol)
        add("gap", hg[k] - med, hp[k].first, hp[k].second, str("%.1f px between two sections' cards (most: %.1f)", hg[k], med));
    // the cards of a row: one top, one bottom; each holds its header and controls
    for (const Box& a : p.cards)
      for (const Box& b : p.cards)
        if (&a < &b && std::fabs(a.y0 - b.y0) < 16 && (std::fabs(a.y0 - b.y0) >= tol || std::fabs(a.y1 - b.y1) >= tol))
          add("gap", b.y1 - a.y1, a, b, "two cards of a row end at different heights");
    for (const Item& it : p.items)
      if (strict(it.r)) {
        bool in = false;
        for (const Box& cd : p.cards) in = in || cd.holds(it.r);
        if (!in) add("clip", 0, it.r, Box{}, "\"" + it.label + "\" outside its section's card");
      }
  } else {
    std::vector<float> extentR(nh, -1), extentB(nh, -1);
    for (size_t i = 0; i < nh; ++i) {
      extentR[i] = p.heads[i].x1, extentB[i] = p.heads[i].y1;
      for (size_t k : sec[i]) extentR[i] = std::max(extentR[i], p.items[k].r.x1), extentB[i] = std::max(extentB[i], p.items[k].r.y1);
      for (const Run& t : p.texts)
        if (sectionOf(p, t.r) == static_cast<int>(i)) extentR[i] = std::max(extentR[i], t.r.x1), extentB[i] = std::max(extentB[i], t.r.y1);
    }
    std::vector<float> hg;
    std::vector<std::pair<size_t, size_t>> hpair;
    for (size_t i = 0; i < nh; ++i) {
      if (!strict(p.heads[i])) continue;
      int nxt = -1;  // the next header right of it in its row
      for (size_t j = 0; j < nh; ++j)
        if (j != i && std::fabs(p.heads[j].y0 - p.heads[i].y0) < 16 && p.heads[j].x0 > p.heads[i].x0 &&
            (nxt < 0 || p.heads[j].x0 < p.heads[static_cast<size_t>(nxt)].x0))
          nxt = static_cast<int>(j);
      if (nxt < 0) continue;
      hg.push_back(p.heads[static_cast<size_t>(nxt)].x0 - extentR[i]);
      hpair.push_back({i, static_cast<size_t>(nxt)});
    }
    const float med = align::detail::median(hg);
    for (size_t k = 0; k < hg.size(); ++k)
      if (std::fabs(hg[k] - med) >= tol || hg[k] < 16 - tol)
        add("gap", hg[k] - med, p.heads[hpair[k].first], p.heads[hpair[k].second], str("%.1f px between two sections of a row (most: %.1f)", hg[k], med));
    // rows: the space from a row's lowest control to the next row's headers
    std::vector<float> rowsY;
    for (size_t i = 0; i < nh; ++i) {
      bool seen = false;
      for (float y : rowsY) seen = seen || std::fabs(y - p.heads[i].y0) < 16;
      if (!seen) rowsY.push_back(p.heads[i].y0);
    }
    std::sort(rowsY.begin(), rowsY.end());
    std::vector<float> vg;
    std::vector<Box> vb;
    for (size_t r = 0; r + 1 < rowsY.size(); ++r) {
      float bottom = -1e9f, nextTop = 1e9f;
      for (size_t i = 0; i < nh; ++i) {
        if (std::fabs(p.heads[i].y0 - rowsY[r]) < 16) bottom = std::max(bottom, extentB[i]);
        if (std::fabs(p.heads[i].y0 - rowsY[r + 1]) < 16) nextTop = std::min(nextTop, p.heads[i].y0);
      }
      if (nextTop > p.noteEnd) continue;
      vg.push_back(nextTop - bottom);
      vb.push_back(Box{p.x0, bottom, p.clip.x1, nextTop});
    }
    const float vmed = align::detail::median(vg);
    for (size_t k = 0; k < vg.size(); ++k)
      if (std::fabs(vg[k] - vmed) >= tol || vg[k] < 8 - tol)
        add("gap", vg[k] - vmed, vb[k], Box{}, str("%.1f px between two rows of sections (most: %.1f)", vg[k], vmed));
  }

  // Crowding and overlaps.
  for (size_t i = 0; i < p.items.size(); ++i)
    for (size_t j = i + 1; j < p.items.size(); ++j) {
      const Item &a = p.items[i], &b = p.items[j];
      const float ox = align::overlapLen(a.r.x0, a.r.x1, b.r.x0, b.r.x1), oy = align::overlapLen(a.r.y0, a.r.y1, b.r.y0, b.r.y1);
      if (ox > 0.5f && oy > 0.5f && !a.r.holds(b.r) && !b.r.holds(a.r)) {
        add("overlap", std::min(ox, oy), a.r, b.r, "\"" + a.label + "\" and \"" + b.label + "\" overlap");
        continue;
      }
      if (!strict(a.r) || !strict(b.r) || a.kind == kKnob || b.kind == kKnob || a.kind == kGraph || b.kind == kGraph || a.r.h() < 16 || b.r.h() < 16) continue;
      if (oy > 0.5f * std::min(a.r.h(), b.r.h()) && ox <= 0 && -ox < 8 - tol)
        add("crammed", -ox, a.r, b.r, "\"" + a.label + "\" and \"" + b.label + "\" " + str("%.1f px apart side by side", -ox));
      else if (ox > 0.5f * std::min(a.r.w(), b.r.w()) && oy <= 0 && -oy < 4 - tol)
        add("crammed", -oy, a.r, b.r, "\"" + a.label + "\" and \"" + b.label + "\" " + str("%.1f px apart stacked", -oy));
    }
  for (size_t i = 0; i < p.texts.size(); ++i)
    for (size_t j = i + 1; j < p.texts.size(); ++j) {
      const Run &a = p.texts[i], &b = p.texts[j];
      const float ox = align::overlapLen(a.r.x0, a.r.x1, b.r.x0, b.r.x1), oy = align::overlapLen(a.r.y0, a.r.y1, b.r.y0, b.r.y1);
      if (ox > 0.5f && oy > 0.5f) add("overlap", std::min(ox, oy), a.r, b.r, "text \"" + a.str + "\" over \"" + b.str + "\"");
    }
  if (p.clip.w() > 0) {  // (sideways only: the page scrolls up and down)
    for (const Item& it : p.items)
      if (it.r.x1 > p.clip.x1 + tol || it.r.x0 < p.clip.x0 - tol)
        add("clip", std::max(it.r.x1 - p.clip.x1, p.clip.x0 - it.r.x0), it.r, p.clip, "\"" + it.label + "\" outside the window");
    for (const Run& t : p.texts) {
      const bool inY = t.r.y0 >= p.clip.y0 && t.r.y1 <= p.clip.y1;
      if (t.r.x1 > p.clip.x1 + 1.0f || t.r.x0 < p.clip.x0 - 1.0f || (t.clipped && inY))
        add("clip", t.r.x1 - p.clip.x1, t.r, p.clip, "text \"" + t.str + "\" cut off");
    }
  }
  return out;
}

}  // namespace gl::miscpage
