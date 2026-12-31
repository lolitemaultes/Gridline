// Gridline - K-536: the plugin editor guideline (docs/design/plugin-ui-guideline.md) as an automatic check. Pure
// geometry and text (no ImGui), shared by the editor audit (--layout-audit, look_lint.tsv) and its unit test
// (tests/test_k536_look_lint.cpp).
//
// Input: what one editor drew at rest, in logical px: the audit's scene (AlignCheck.h) with each text run's face and
// colour, the graph frames, the ink drawn in them, the knobs' ticks, and the plugin header's items.
// Output: findings, each named by its guideline rule:
//   H1 the header's name is a wordmark, not the display name in the title type     H2 on/off is not the power button
//   H3 a header knob has no name                                                   H4 uneven gaps in the header
//   T1 a second text on a section's title line     T2 words inside a graph         T3 a known short form
//   T6 a knob's value repeated in its section      Y1 mono type outside a display
//   K1 more than two knob sizes, ticks on some     K2 a knob's name or value lit at rest
//   Y3 a text size that is not the theme's (16, 14, 12, 11 design px), or smaller than 11
//   S1 two controls that touch or nearly touch without being one switch
//   K6 a row that starts on no column of the row above it
//   L1 a name, value or sentence beside a strip, button, list or tick box, off its line (offLines: every state of the
//      editor, not only its first page)
//   G1 the drawing leaves part of its graph empty  G3 a graph without a name       G6 ink outside its graph
//   S2 an empty strip in a section                 S3 an empty strip at the window's bottom
// The rules a picture decides (T4, T5, G2, G4, S4) are not here.
#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <set>
#include <string>
#include <vector>
#include "AlignCheck.h"

namespace gl::look {

using align::Box;

enum class Face : uint8_t { Sans, SansBold, Mono };

struct Run {  // one text run as drawn
  Box r;
  std::string str;
  float size = 0;
  Face face = Face::Sans;
  uint32_t rgb = 0;  // 0xRRGGBB
};
struct Graph {  // a graph frame and the box of the coloured ink drawn in it (empty: none)
  Box r;
  Box ink;
};
struct Item {  // one item of the plugin header, left to right
  std::string name;
  Box r;
};
struct Header {
  std::vector<Item> items;
  bool drawn = false;
  bool nameAsText = false;   // the display name in the title type (false: the wordmark picture)
  bool mixNamed = false;     // the mix knob has its name beside it or shows it when pointed at
};
struct Input {
  Box editor;                   // the editor's area
  std::vector<Box> sections;    // cards
  std::vector<Graph> graphs;
  std::vector<Box> knobs;       // dials
  std::vector<Box> controls;    // every other control
  std::vector<Box> ticked;      // dials with ticks around them
  std::vector<Box> tracks;      // painted tracks: the controls in one are one switch
  std::vector<Box> cells;       // cells of a grid, and names joined to the switch beside them (no gap rule)
  std::vector<Run> texts;
  std::vector<Box> legends;     // legend entries in graphs
  std::vector<std::string> graphText;  // reviewed words that may stand in this editor's graphs
  Header header;
};
struct Finding {
  std::string rule, detail;
  Box at;
};

namespace detail {
inline bool inside(const Box& o, const Box& i, float slack = 1.0f) {
  return i.cx() >= o.x0 - slack && i.cx() <= o.x1 + slack && i.cy() >= o.y0 - slack && i.cy() <= o.y1 + slack;
}
inline std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
// Colourfulness 0..255: the spread of the channels (the slate greys stay under 40).
inline int chroma(uint32_t rgb) {
  const int r = static_cast<int>((rgb >> 16) & 0xFF), g = static_cast<int>((rgb >> 8) & 0xFF), b = static_cast<int>(rgb & 0xFF);
  return std::max({r, g, b}) - std::min({r, g, b});
}
// An axis number: a sign, digits, a decimal point and at most one short unit ("-12", "10k", "4f", "24 dB").
inline bool axisNumber(const std::string& s) {
  size_t i = 0;
  if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
  size_t digits = 0;
  while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '.')) digits += s[i] != '.', ++i;
  if (!digits) return false;
  if (i < s.size() && s[i] == ' ') ++i;
  const std::string unit = s.substr(i);
  static const std::set<std::string> kUnits = {"", "k", "f", "%", "s", "ms", "dB", "Hz", "kHz", "st", "ct", "x"};
  return kUnits.count(unit) != 0;
}
// A piano key's name ("C4", "F#3").
inline bool keyName(const std::string& s) {
  if (s.size() < 2 || s.size() > 4 || s[0] < 'A' || s[0] > 'G') return false;
  size_t i = 1;
  if (s[i] == '#') ++i;
  if (i < s.size() && s[i] == '-') ++i;
  return i + 1 == s.size() && std::isdigit(static_cast<unsigned char>(s[i])) != 0;
}
// Letters or digits in it (a lone dot or dash is a mark, not a word).
inline bool isWord(const std::string& s) {
  return std::any_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) != 0; });
}
inline bool nonZero(const std::string& s) {
  return std::any_of(s.begin(), s.end(), [](unsigned char c) { return c >= '1' && c <= '9'; });
}
// The short forms the editors use for words that fit in full ("Vel": T3).
inline bool shortForm(const std::string& s) {
  static const std::set<std::string> kShort = {"fdbk", "fb",       "p. env", "vel",      "key scl", "init lvl", "lvl",    "idx",   "lfo\xE2\x86\x92idx",
                                               "carr", "atk",      "att",    "dec",      "sus",     "rel",      "freq",   "reso",  "res",
                                               "thresh", "pre-dly", "predly", "sens",    "amt",     "mod amt",  "env amt", "det",   "sprd",
                                               "cut",  "flt",      "pwm amt", "trans",   "vib",     "trem",     "wid",    "spd",   "smth"};
  return kShort.count(lower(s)) != 0;
}
}  // namespace detail

// The section a box lies in (the smallest), or the editor's own area.
inline const Box& sectionOf(const Input& in, const Box& b) {
  const Box* best = &in.editor;
  for (const Box& s : in.sections)
    if (detail::inside(s, b) && s.area() < best->area()) best = &s;
  return *best;
}
inline const Graph* graphOf(const Input& in, const Box& b) {
  for (const Graph& g : in.graphs)
    if (detail::inside(g.r, b)) return &g;
  return nullptr;
}
// The name and value under a dial: the one or two runs centred below it, within 40 px.
inline std::vector<const Run*> wordsOf(const Input& in, const Box& dial) {
  std::vector<const Run*> out;
  for (const Run& t : in.texts)
    if (std::fabs(t.r.cx() - dial.cx()) < 3.0f && t.r.y0 >= dial.y1 - 2.0f && t.r.y1 <= dial.y1 + 40.0f) out.push_back(&t);
  std::sort(out.begin(), out.end(), [](const Run* a, const Run* b) { return a->r.y0 < b->r.y0; });
  if (out.size() > 2) out.resize(2);
  return out;
}
// Boxes grouped into rows by their centre line, top to bottom, each left to right.
inline std::vector<std::vector<Box>> rowsOf(std::vector<Box> v, float tol = 3.0f) {
  std::sort(v.begin(), v.end(), [](const Box& a, const Box& b) { return a.cy() < b.cy(); });
  std::vector<std::vector<Box>> rows;
  for (const Box& b : v) {
    if (rows.empty() || std::fabs(rows.back().front().cy() - b.cy()) > tol) rows.emplace_back();
    rows.back().push_back(b);
  }
  for (auto& r : rows) std::sort(r.begin(), r.end(), [](const Box& a, const Box& b) { return a.x0 < b.x0; });
  return rows;
}

inline void checkHeader(const Input& in, std::vector<Finding>& out) {
  const Header& h = in.header;
  if (!h.drawn) return;
  const Item* prev = nullptr;
  for (const Item& it : h.items) {
    if (it.name == "wordmark" && !h.nameAsText) out.push_back({"H1", "the name is a wordmark picture", it.r});
    if (it.name == "on" && it.r.w() > it.r.h() + 2.0f) out.push_back({"H2", "a block with a word, not the power button", it.r});
    if (it.name == "mix" && !h.mixNamed) out.push_back({"H3", "the mix knob has no name", it.r});
    if (prev) {
      const float g = it.r.x0 - prev->r.x1;
      if (g < 3.5f) out.push_back({"H4", prev->name + " and " + it.name + " sit " + std::to_string(static_cast<int>(std::lround(g))) + " px apart", it.r});
    }
    prev = &it;
  }
}

inline void checkText(const Input& in, std::vector<Finding>& out) {
  std::set<int> sizes;  // Y3: one finding per odd size
  for (const Run& t : in.texts) {
    const float px = std::round(t.size * 2.0f) * 0.5f;
    if (detail::isWord(t.str) && px != 16.0f && px != 14.0f && px != 12.0f && px != 11.0f && sizes.insert(static_cast<int>(px * 2.0f)).second)
      out.push_back({"Y3", std::to_string(px).substr(0, 4) + " px: " + t.str, t.r});
    const Graph* g = graphOf(in, t.r);
    // the key names on a keyboard (no scale of numbers in the same frame) belong to it
    const bool key = g && detail::keyName(t.str) && std::none_of(in.texts.begin(), in.texts.end(), [&](const Run& o) {
                       return graphOf(in, o.r) == g && detail::axisNumber(o.str);
                     });
    const bool legend = std::any_of(in.legends.begin(), in.legends.end(), [&](const Box& l) { return detail::inside(l, t.r); });
    if (g && (key || legend || !detail::isWord(t.str))) continue;
    if (g) {
      const bool reviewed = std::find(in.graphText.begin(), in.graphText.end(), t.str) != in.graphText.end();
      if (!detail::axisNumber(t.str) && !reviewed) out.push_back({"T2", t.str, t.r});
    } else if (t.face == Face::Mono) {
      out.push_back({"Y1", t.str, t.r});
    }
    if (detail::shortForm(t.str)) out.push_back({"T3", t.str, t.r});
  }
  // T1: a second text on a section's title line that belongs to no control.
  for (const Box& s : in.sections) {
    const Run* title = nullptr;
    for (const Run& t : in.texts)
      if (t.r.x0 >= s.x0 && t.r.x0 < s.x0 + 32.0f && t.r.y0 >= s.y0 && t.r.y1 <= s.y0 + 34.0f && &sectionOf(in, t.r) == &s && (!title || t.r.y0 < title->r.y0)) title = &t;
    if (!title) continue;
    for (const Run& t : in.texts) {
      if (&t == title || std::fabs(t.r.cy() - title->r.cy()) > 4.0f || &sectionOf(in, t.r) != &s || t.r.x1 < s.x1 - 24.0f || t.r.x1 > s.x1) continue;
      const bool onControl = std::any_of(in.controls.begin(), in.controls.end(), [&](const Box& c) { return detail::inside(c, t.r); });
      if (!onControl) out.push_back({"T1", title->str + " | " + t.str, t.r});
    }
  }
  // T6: a knob's value once more in the same section, away from the knob.
  for (const Box& k : in.knobs) {
    const auto w = wordsOf(in, k);
    if (w.size() < 2 || !detail::nonZero(w[1]->str) || w[1]->str.size() < 3) continue;  // (two zeros are alike by chance)
    for (const Run& t : in.texts) {
      if (&t == w[1] || &sectionOf(in, t.r) != &sectionOf(in, k) || t.str.find(w[1]->str) == std::string::npos) continue;
      const bool ofKnob = std::any_of(in.knobs.begin(), in.knobs.end(), [&](const Box& o) {
        const auto ow = wordsOf(in, o);
        return std::find(ow.begin(), ow.end(), &t) != ow.end();
      });
      if (!ofKnob && !graphOf(in, t.r)) out.push_back({"T6", w[0]->str + " " + w[1]->str + " again in \"" + t.str + "\"", t.r});
    }
  }
}

inline void checkKnobs(const Input& in, std::vector<Finding>& out) {
  if (in.knobs.empty()) return;
  std::vector<float> sizes;
  for (const Box& k : in.knobs)
    if (std::none_of(sizes.begin(), sizes.end(), [&](float s) { return std::fabs(s - k.w()) < 0.75f; })) sizes.push_back(k.w());
  std::sort(sizes.begin(), sizes.end());
  if (sizes.size() > 2) {
    std::string d = std::to_string(sizes.size()) + " knob sizes:";
    for (float s : sizes) d += " " + std::to_string(static_cast<int>(std::lround(s)));
    out.push_back({"K1", d, in.knobs.front()});
  }
  if (!in.ticked.empty() && in.ticked.size() < in.knobs.size())
    out.push_back({"K1", std::to_string(in.ticked.size()) + " of " + std::to_string(in.knobs.size()) + " knobs have ticks", in.ticked.front()});
  for (const Box& k : in.knobs)
    for (const Run* t : wordsOf(in, k))
      if (detail::chroma(t->rgb) > 60 || t->face == Face::SansBold) out.push_back({"K2", t->str, t->r});
  // K6: a row of knobs or options under a row of knobs starts on one of that row's columns (its dial or its cell).
  std::vector<const Box*> groups = {&in.editor};
  for (const Box& s : in.sections) groups.push_back(&s);
  for (const Box* s : groups) {
    std::vector<Box> knobs, all;
    for (const Box& k : in.knobs)
      if (&sectionOf(in, k) == s) knobs.push_back(k);
    const auto rows = rowsOf(knobs);
    auto onColumn = [&](const std::vector<Box>& above, float cx, float x0) {
      const float pitch = above.size() > 1 ? (above.back().cx() - above.front().cx()) / static_cast<float>(above.size() - 1) : 0.0f;
      return std::any_of(above.begin(), above.end(), [&](const Box& a) {
        return std::fabs(a.cx() - cx) < 1.0f || std::fabs(a.x0 - x0) < 1.0f || (pitch > 0 && std::fabs(a.cx() - pitch * 0.5f - x0) < 4.0f);
      });
    };
    for (size_t i = 1; i < rows.size(); ++i)
      if (rows[i - 1].size() > 1 && rows[i].front().y0 - rows[i - 1].front().y1 < 60.0f && !onColumn(rows[i - 1], rows[i].front().cx(), rows[i].front().x0))
        out.push_back({"K6", "a knob row starts off the columns above", rows[i].front()});
    if (rows.empty() || rows.back().size() < 2) continue;
    std::vector<Box> below;
    for (const Box& c : in.controls)
      if (&sectionOf(in, c) == s && !graphOf(in, c) && c.y0 > rows.back().front().y1 && c.y0 < rows.back().front().y1 + 80.0f) below.push_back(c);
    const auto opt = rowsOf(below);
    if (opt.empty()) continue;
    Box first = opt.front().front();  // a switch's sides are one control
    for (const Box& tr : in.tracks)
      if (detail::inside(tr, first)) first = tr;
    // or the left edge other controls of the section start at
    const bool edge = std::any_of(in.controls.begin(), in.controls.end(), [&](const Box& c) {
      return &sectionOf(in, c) == s && std::fabs(c.cy() - first.cy()) > 6.0f && std::fabs(c.x0 - first.x0) < 1.5f;
    });
    if (!edge && !onColumn(rows.back(), first.cx(), first.x0)) out.push_back({"K6", "an option row starts off the knobs above", first});
  }
}

inline void checkGraphs(const Input& in, std::vector<Finding>& out) {
  for (const Graph& g : in.graphs) {
    if (g.ink.w() > 0) {
      const float part = g.ink.w() / std::max(1.0f, g.r.w());
      if (part < 0.75f && part > 0.10f) out.push_back({"G1", "the drawing takes " + std::to_string(static_cast<int>(part * 100.0f)) + " % of the width", g.r});
      if (g.ink.x0 < g.r.x0 - 1.0f || g.ink.x1 > g.r.x1 + 1.0f || g.ink.y0 < g.r.y0 - 1.0f || g.ink.y1 > g.r.y1 + 1.0f)
        out.push_back({"G6", "ink outside the frame", g.ink});
    }
    // G3: alone in its section the title names it; else a word stands in its top corner or right above it.
    const Box& s = sectionOf(in, g.r);
    int inSection = 0;
    for (const Graph& o : in.graphs) inSection += &sectionOf(in, o.r) == &s;
    if (inSection < 2) continue;
    const bool named = std::any_of(in.texts.begin(), in.texts.end(), [&](const Run& t) {
      return !detail::axisNumber(t.str) && t.r.x0 >= g.r.x0 - 2.0f && t.r.x0 < g.r.x0 + g.r.w() * 0.5f && t.r.y0 >= g.r.y0 - 20.0f && t.r.y1 <= g.r.y0 + 20.0f &&
             (t.r.y1 <= g.r.y0 + 2.0f || detail::inside(g.r, t.r));
    });
    if (!named) out.push_back({"G3", "one of " + std::to_string(inSection) + " graphs in its section, without a name", g.r});
  }
}

// S1: neighbours in one row, not one switch, that touch (K-544's crowding check holds the wider gaps).
inline void checkGaps(const Input& in, std::vector<Finding>& out) {
  auto trackOf = [&](const Box& b) -> const Box* {
    for (const Box& t : in.tracks)
      if (detail::inside(t, b)) return &t;
    return nullptr;
  };
  auto cell = [&](const Box& b) {
    return std::any_of(in.cells.begin(), in.cells.end(), [&](const Box& c) { return std::fabs(c.x0 - b.x0) < 1.0f && std::fabs(c.y0 - b.y0) < 1.0f && std::fabs(c.x1 - b.x1) < 1.0f; });
  };
  for (const auto& row : rowsOf(in.controls, 1.5f))
    for (size_t i = 1; i < row.size(); ++i) {
      const Box &a = row[i - 1], &b = row[i];
      if (a.h() < 14.0f || b.h() < 14.0f || std::fabs(a.h() - b.h()) > 0.4f * std::max(a.h(), b.h()) || cell(a) || cell(b) || graphOf(in, a) || graphOf(in, b)) continue;
      const Box *ta = trackOf(a), *tb = trackOf(b);
      if ((ta && ta == tb) || &sectionOf(in, a) != &sectionOf(in, b)) continue;
      const float gap = (tb ? tb->x0 : b.x0) - (ta ? ta->x1 : a.x1);
      if (gap > -2.0f && gap < 1.5f) out.push_back({"S1", "two controls " + std::to_string(static_cast<int>(std::lround(std::max(0.0f, gap)))) + " px apart", b});
    }
}

// The tallest free strip between the things in `area` (from the first one on), and the free strip under the last one.
inline void checkSpace(const Input& in, std::vector<Finding>& out) {
  auto strips = [&](const Box& area, bool section) {
    std::vector<Box> v;
    auto add = [&](const Box& b) {
      if (detail::inside(area, b) && (!section || b.area() < area.area() * 0.95f)) v.push_back(b);  // (not the card itself)
    };
    for (const Run& t : in.texts) add(t.r);
    for (const Graph& g : in.graphs) add(g.r);
    for (const Box& b : in.knobs) add(b);
    for (const Box& b : in.controls) add(b);
    if (!section)
      for (const Box& b : in.sections) add(b);
    if (v.empty()) return;
    std::sort(v.begin(), v.end(), [](const Box& a, const Box& b) { return a.y0 < b.y0; });
    float end = v.front().y1;
    std::vector<float> gaps;
    float worst = 0, at = 0;
    for (const Box& b : v) {
      if (b.y0 > end) {
        gaps.push_back(b.y0 - end);
        if (b.y0 - end > worst) worst = b.y0 - end, at = end;
      }
      end = std::max(end, b.y1);
    }
    if (section) {
      // a row kept level with the card beside it, which uses that strip, is not an empty strip
      const bool level = std::any_of(in.sections.begin(), in.sections.end(), [&](const Box& o) {
        if (&o == &area || o.y0 > at || o.y1 < at + worst || (o.x0 < area.x1 && o.x1 > area.x0)) return false;
        bool row = false, used = false;
        auto look = [&](const Box& b) {
          if (!detail::inside(o, b)) return;
          row = row || std::fabs(b.y0 - (at + worst)) < 2.0f;
          used = used || (b.y0 > at - 2.0f && b.y1 < at + worst - 2.0f);
        };
        for (const Box& b : in.controls) look(b);
        for (const Box& b : in.knobs) look(b);
        for (const Run& t : in.texts) look(t.r);
        return row && used;
      });
      if (!level && worst > 24.0f && worst > 2.0f * align::detail::median(gaps))
        out.push_back({"S2", "a free strip of " + std::to_string(static_cast<int>(worst)) + " px", Box{area.x0, at, area.x1, at + worst}});
    } else if (area.y1 - end > 24.0f && area.y1 - end > v.front().y0 - area.y0 + 24.0f) {  // (a page centred in its window has the same above)
      out.push_back({"S3", std::to_string(static_cast<int>(area.y1 - end)) + " px free at the bottom", Box{area.x0, end, area.x1, area.y1}});
    }
  };
  for (const Box& s : in.sections) strips(s, true);
  strips(in.editor, false);
}

// L1: words standing free beside a control of one row. They are on its line when their baseline is the baseline of the
// words in it, or the middle of their capitals is its middle, within `tol` px; else a finding with the smaller distance
// (below: positive). Lines set close under one another from one left edge are one block: it is on the line with its
// first line or with its middle, and is one finding.
struct OffLine {
  std::string text, beside;
  float off = 0;
  Box at, ctl;
};
inline std::vector<OffLine> offLines(const align::Scene& sc, float tol = 1.0f) {
  auto capMid = [](const align::Text& t) { return t.baseline - 0.364f * t.size; };  // half of Inter's capital height
  std::vector<Box> sections, graphs;
  for (const align::Frame& f : sc.frames) {
    if (f.what == "section" || f.what == "panel") sections.push_back(f.r);
    else if ((f.what == "display" || f.what == "graph" || f.what == "well") && f.r.w() >= 60 && f.r.h() >= 40) graphs.push_back(f.r);
  }
  auto section = [&](const Box& b) {
    const Box* best = nullptr;
    for (const Box& s : sections)
      if (detail::inside(s, b) && s.area() > b.area() * 1.2f && (!best || s.area() < best->area())) best = &s;
    return best;
  };
  auto inAny = [](const std::vector<Box>& v, const Box& b) { return std::any_of(v.begin(), v.end(), [&](const Box& g) { return detail::inside(g, b); }); };
  std::vector<OffLine> out;
  for (const align::Text& t : sc.texts) {
    if (t.alpha < 0.05f || t.size < 7.0f || !detail::isWord(t.str) || inAny(graphs, t.r)) continue;
    if (t.str.size() <= 4 && t.str[0] >= 'A' && t.str[0] <= 'G' && std::isdigit(static_cast<unsigned char>(t.str.back())) &&
        t.str.find_first_not_of("#-0123456789", 1) == std::string::npos)
      continue;  // a key's name on a keyboard
    const align::Text* above = nullptr;
    const align::Text* last = &t;
    for (bool more = true; more;) {
      more = false;
      for (const align::Text& o : sc.texts) {
        if (&o == last || o.alpha < 0.05f || !detail::isWord(o.str) || std::fabs(o.r.x0 - t.r.x0) > 1.5f) continue;
        const float d = o.baseline - last->baseline;
        if (d > 0.5f * o.size && d < 1.5f * o.size) last = &o, more = true;
        if (last == &t && -d > 0.5f * t.size && -d < 1.5f * t.size) above = &o;
        if (more) break;
      }
    }
    if (above) continue;  // counted with the block's first line
    bool free = true, caption = false;
    for (const align::Ctl& c : sc.ctls) {
      if (c.kind == align::kKnob || align::detail::isDial(c)) {  // a dial's own name and value
        if (c.r.w() > 26.0f && std::fabs(t.r.cx() - c.r.cx()) < 4.0f && t.r.y0 >= c.r.y0 - 24.0f && t.r.y1 <= c.r.y1 + 44.0f) free = false;
      }
      if (detail::inside(c.r, t.r, 0.0f) && c.r.h() < 120.0f) free = false;  // the control's own words
      // the caption over a control: right above it, sharing its left edge, its right edge or its middle
      const float up = c.r.y0 - t.baseline;
      if (up > -1.0f && up < 16.0f && c.r.x0 < t.r.x1 && c.r.x1 > t.r.x0 &&
          (std::fabs(c.r.x0 - t.r.x0) < 5.0f || std::fabs(c.r.x1 - t.r.x1) < 5.0f || std::fabs(c.r.cx() - t.r.cx()) < 5.0f))
        caption = true;
    }
    if (!free) continue;
    const align::Ctl* closest = nullptr;
    float gap = 200.0f;
    for (const align::Ctl& c : sc.ctls) {
      if (c.kind == align::kKnob || c.kind == align::kPad || c.r.h() < 10.0f || c.r.h() > 34.0f || c.r.w() < 8.0f) continue;
      const float g = std::max(c.r.x0 - t.r.x1, t.r.x0 - c.r.x1);
      if (g < -1.0f || g >= gap || inAny(graphs, c.r) || section(c.r) != section(t.r)) continue;
      const float m = (capMid(t) + capMid(*last)) * 0.5f;
      if (m < c.r.y0 + 0.1f * c.r.h() || m > c.r.y1 - 0.1f * c.r.h()) continue;  // another row
      gap = g, closest = &c;
    }
    if (!closest || (caption && (closest->r.x0 < t.r.x1 || gap > 70.0f || std::fabs(capMid(t) - closest->r.cy()) > 0.3f * closest->r.h()))) continue;
    float off = capMid(t) - closest->r.cy();
    if (last != &t) {
      if (last->baseline - t.baseline + t.size > 1.6f * closest->r.h()) continue;  // a paragraph beside a control
      const float mid = (capMid(t) + capMid(*last)) * 0.5f - closest->r.cy();
      if (std::fabs(mid) < std::fabs(off)) off = mid;
    }
    std::string words;
    for (const align::Text& o : sc.texts) {
      if (!detail::inside(closest->r, o.r, 0.0f) || !detail::isWord(o.str) || o.alpha < 0.05f) continue;
      if (words.empty()) words = o.str;
      if (std::fabs(t.baseline - o.baseline) < std::fabs(off)) off = t.baseline - o.baseline;
    }
    if (std::fabs(off) > tol) out.push_back({t.str, words.empty() ? closest->what : words, off, t.r, closest->r});
  }
  return out;
}

inline std::vector<Finding> check(const Input& in) {
  std::vector<Finding> out;
  checkHeader(in, out);
  checkText(in, out);
  checkKnobs(in, out);
  checkGraphs(in, out);
  checkGaps(in, out);
  checkSpace(in, out);
  return out;
}

}  // namespace gl::look
