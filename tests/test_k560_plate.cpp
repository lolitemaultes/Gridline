// Gridline — K-560 S5: places on the written page (core/Plate.h).
//  1. room: a head stands clear of its bar line, longer values take more room, staves share a moment's place;
//  5. the marks' texts at every zoom;
//  2. stems, beams, dots, ties, tuplets and rests of small examples;
//  3. a place and its moment: there and back;
//  4. rules over random patterns: every written head once, nothing of two moments of a staff touches, stems end at
//     their beam and are long enough, the bars follow each other.
//  7. the drum staff's stems.
//  6. rows: a wrapped page's rows are full, keep every bar and note, and ties go on in the next row.
#include <algorithm>
#include <cmath>
#include <map>
#include <random>
#include <set>
#include <vector>
#include "Check.h"
#include "core/Plate.h"

using namespace gl;
namespace nt = gl::notation;

namespace {
constexpr int kPpq = 96;
constexpr Tick kS = 24, kE = 48, kQ = 96, kH = 192, kW = 384;

Note N(Tick a, Tick len, int p) { return Note(a, len, p, 100); }
nt::Layout treble() {
  nt::Layout l;
  l.staves = {nt::Clef::Treble};
  return l;
}
nt::Plate plateOf(const std::vector<Note>& n, const nt::Layout& l = treble(), nt::Meter m = {4, 4}, Tick len = 0) {
  return nt::plate(nt::engrave(n, m, kPpq, len, l), kPpq);
}
bool near(float a, float b, float by = 0.01f) { return std::fabs(a - b) <= by; }

void testRoom() {
  const auto p = plateOf({N(0, kH, 67), N(kH, kQ, 69), N(kH + kQ, kE, 71), N(kH + kQ + kE, kE, 72)});
  const auto& h = p.bars[0].staves[0].heads;
  expect(h.size() == 4 && h[0].x - nt::kHeadHalf >= 1.4f, "1: the first head stands clear of the bar line");
  expect(h[1].x - h[0].x > h[2].x - h[1].x && h[2].x - h[1].x > h[3].x - h[2].x, "1: longer values take more room");
  expect(h[1].x - h[0].x < 4 * (h[3].x - h[2].x), "1: but not in proportion");
  const auto s = plateOf({N(0, kQ, 66)});  // F sharp in C: its accidental
  const auto& f = s.bars[0].staves[0].heads[0];
  expect(f.accidental == 1 && f.accidentalX - 0.5f >= 0.9f, "1: an accidental stands clear of the bar line");
  expect(s.lineOf(0) >= 0.2f && f.accidentalX - 0.5f - s.lineOf(0) >= 1.0f, "1: the play line stands clear of the accidental the pattern starts with");
  const auto c = plateOf({N(0, kH, 61), N(0, kH, 66), N(0, kH, 70)});  // C, F and A sharp
  float least = 9;
  for (const auto& m : c.bars[0].staves[0].heads)
    for (const auto& o : c.bars[0].staves[0].heads)
      if (&m != &o && std::fabs(m.y - o.y) < 2.8f && m.accidental != nt::kNoAccidental && o.accidental != nt::kNoAccidental) least = std::min(least, std::fabs(m.accidentalX - o.accidentalX));
  expect(least >= 1.15f, "1: the accidentals of a chord stand clear of each other");
  nt::Layout two;
  const auto g = plateOf({N(0, kH, 72), N(kH, kH, 74), N(0, kW, 48), N(kH, kE, 50)}, two);
  float up = -1, low = -2;
  for (const auto& m : g.bars[0].staves[0].heads) if (m.start == kH) up = m.x;
  for (const auto& m : g.bars[0].staves[1].heads) if (m.start == kH && m.voice == 0) low = m.x;
  expect(near(up, low, 1.4f) && g.bars[0].places.size() >= 2, "1: both staves have one place for a moment");
  const auto e = plateOf({}, treble(), {4, 4}, kW * 2);
  expect(e.bars.size() == 2 && e.bars[0].staves[0].rests.size() == 1 && near(e.bars[0].staves[0].rests[0].x, e.bars[0].width / 2),
         "1: an empty bar's rest stands in its middle");
}

void testMarks() {
  const auto p = plateOf({N(0, kQ, 64), N(kQ, kQ, 77)});
  const auto& st = p.bars[0].staves[0];
  expect(st.stems.size() == 2 && st.stems[0].up && near(st.stems[0].y1, 0.5f) && !st.stems[1].up && near(st.stems[1].y1, 3.5f), "2: a stem is an octave long");
  for (const Tick len : {kQ / 2, kQ / 4, kQ / 8}) {  // a flag is 3.25 spaces long and hangs back to the head's side
    const auto down = plateOf({N(0, len, 77)});
    const auto& ds = down.bars[0].staves[0];
    expect(ds.stems.size() == 1 && ds.stems[0].flags > 0 && !ds.stems[0].up && ds.stems[0].y1 - ds.stems[0].y0 > 3.25f + 0.5f + 0.08f, "2: a flag under a head stays clear of it");
  }
  expect(st.stems[0].x - st.heads[0].x < nt::kHeadHalf && st.stems[0].x - st.heads[0].x > nt::kHeadHalf - 0.1f, "2: a stem stands on its head's edge, not beside it");
  const auto far = plateOf({N(0, kQ, 88)});
  expect(near(far.bars[0].staves[0].stems[0].y1, 2.0f) && far.bars[0].staves[0].heads[0].y < -2.0f, "2: a head far above: its stem comes to the middle line");
  const auto b = plateOf({N(0, kE, 64), N(kE, kS, 65), N(kE + kS, kS, 67)});
  const auto& bs = b.bars[0].staves[0];
  expect(bs.beams.size() == 2 && bs.stems.size() == 3 && bs.stems[0].flags == 0, "2: an eighth and two sixteenths: a beam and half of a second");
  const auto d = plateOf({N(0, kE + kS, 64), N(kE + kS, kS, 65)});
  const auto& ds = d.bars[0].staves[0];
  expect(ds.beams.size() == 2 && near(ds.beams[1].x1, ds.stems[1].x) && ds.beams[1].x0 < ds.beams[1].x1, "2: a single sixteenth's half beam points back");
  expect(ds.heads[0].dots == 1 && near(ds.heads[0].dotY, ds.heads[0].y - 0.5f), "2: a dot of a head on a line stands in the space above");
  const auto t = plateOf({N(kH, kW, 71)});
  const auto& ts = t.bars[0].staves[0];
  expect(ts.ties.size() == 1 && ts.ties[0].over && ts.ties[0].x1 > t.bars[0].width && ts.ties[0].up, "2: a tie over the bar line ends at the next bar's head");
  const auto u = plateOf({N(0, 32, 64), N(32, 32, 65), N(64, 32, 67)});
  const auto& us = u.bars[0].staves[0];
  expect(us.tuplets.size() == 1 && us.tuplets[0].number == 3 && !us.tuplets[0].bracket && us.tuplets[0].y < us.stems[1].y1, "2: a beamed triplet: its number over the beam, no bracket");
  const auto v = plateOf({N(0, 32, 64), N(32, 64, 65)});
  expect(v.bars[0].staves[0].tuplets.size() == 1 && v.bars[0].staves[0].tuplets[0].bracket, "2: an unbeamed triplet has a bracket");
  const auto w = plateOf({N(0, kQ, 60), N(0, kQ, 64), N(0, kQ, 96)});
  const auto& ws = w.bars[0].staves[0];
  expect(ws.stems.size() == 2 && !ws.stems[0].up && ws.stems[0].heads == 2 && ws.stems[1].up && ws.stems[1].head == 2 && ws.stems[1].heads == 1 &&
             ws.stems[1].y1 < ws.heads[2].y && near(ws.stems[1].y0, ws.heads[2].y),
         "2: a head octaves over the others: its own stem, none through the staff");
  const auto x = plateOf({N(0, kQ, 60), N(0, kQ, 72), N(0, kQ, 76)});
  expect(x.bars[0].staves[0].stems.size() == 1, "2: an octave in a chord: one stem");
}

void testBack() {
  const auto p = plateOf({N(0, kQ, 64), N(kQ, kE, 65), N(kH + kE, kQ, 69), N(kW + kQ, kH, 71), N(3 * kW, kQ, 60)});
  bool back = true, order = true;
  float last = -1;
  for (Tick t = 0; t < 4 * kW; t += 6) {
    const float x = p.xOf(static_cast<double>(t));
    order = order && x > last;
    last = x;
    back = back && std::fabs(p.tickAt(x) - static_cast<double>(t)) < 0.6;
  }
  expect(order, "3: later stands further right");
  expect(back, "3: a place gives its moment back");
  bool heads = true;
  for (const auto& b : p.bars)
    for (const auto& h : b.staves[0].heads) heads = heads && near(p.xOf(static_cast<double>(h.start)), b.x + h.x);
  expect(heads, "3: a moment's place is its heads'");
}

// 5: at any zoom a tuplet's number is clear of its beam over its whole width, and an octave bracket of the number.
void testMarkText() {
  // One level line over the bars it goes over, past the furthest of them.
  std::vector<Note> run;
  for (const auto& [at, p] : std::vector<std::pair<int, int>>{{0, 72}, {1, 91}, {2, 88}, {3, 98}, {4, 84}, {5, 72}})
    for (int k = 0; k < 4; ++k) run.push_back(N(at * kW + k * kQ, kQ, p));
  const auto g = plateOf(run);
  auto sameLine = [&](size_t from, size_t to, size_t first, size_t last) {
    bool ok = true;
    const nt::OctaveLine l = nt::octaveLine(g, 0, first, from, to, {});
    for (size_t b = first; b <= last; ++b) {
      const nt::OctaveLine o = nt::octaveLine(g, 0, b, from, to, {});
      ok = ok && o.first == first && o.last == last && o.octaves == 1 && near(o.y, l.y) && o.y <= g.bars[b].staves[0].top - 1.0f;
    }
    return ok;
  };
  expect(sameLine(0, 6, 1, 4), "5: an octave line over several bars is one level line");
  expect(sameLine(0, 3, 1, 2) && sameLine(3, 6, 3, 4), "5: in the page view one in each row");
  int beam = 0, staff = 0, octave = 0, seenLine = 0, seenUp = 0, seenDown = 0;
  for (int up = 0; up < 2; ++up)
    for (int lean = -7; lean <= 7; ++lean)
      for (int far = 0; far < 2; ++far) {
        const int base = far ? (up ? 79 : 62) : (up ? 62 : 78);
        std::vector<Note> n = {N(0, 32, base), N(32, 32, base + lean / 2), N(64, 32, base + lean)};
        if (far) n.push_back(N(kQ, kQ, up ? 98 : 43));  // (it puts the bar under an octave line)
        const auto p = plateOf(n);
        const auto& st = p.bars[0].staves[0];
        for (const auto& t : st.tuplets) {
          if (t.bracket || st.beams.empty()) continue;
          (t.up ? seenUp : seenDown)++;
          for (float sp = 5.0f; sp <= 16.0f; sp += 0.5f) {  // the window's zooms
            nt::MarkText m;
            const float fs = std::max(12.0f, sp * 1.45f);
            m.digit = 0.31f * fs / sp, m.number = 0.364f * fs / sp, m.octave = 0.364f * 11.0f / sp, m.gap = std::max(0.25f, 2.6f / sp);
            const float mid = (t.x0 + t.x1) * 0.5f, s = t.up ? 1.0f : -1.0f, y = nt::tupletY(t, m);
            staff += t.up ? y + m.number > -m.gap + 0.01f : y - m.number < 4.0f + m.gap - 0.01f;
            for (const auto& b : st.beams)
              for (float x = mid - m.digit; x <= mid + m.digit + 0.001f; x += m.digit) {
                const float line = b.y0 + (b.y1 - b.y0) * (x - b.x0) / (b.x1 - b.x0);
                beam += s * (line - y) - m.number < m.gap - 0.01f;
              }
            if (st.octave == 0 || (st.octave > 0) != t.up) continue;
            ++seenLine;
            octave += s * (y - nt::octaveLine(p, 0, 0, 0, p.bars.size(), m).y) < m.number + m.octave + m.gap - 0.01f;
          }
        }
      }
  if (beam || staff || octave) std::printf("  beam %d staff %d octave %d\n", beam, staff, octave);
  expect(seenUp && seenDown && beam == 0, "5: a tuplet's number is clear of its beam at every zoom");
  expect(staff == 0, "5: no staff line runs through it");
  expect(octave == 0 && seenLine > 0, "5: an octave bracket is clear of a tuplet's number at every zoom");
}

// The marks' texts at the window's zooms, and on paper.
std::vector<nt::MarkText> markTexts() {
  std::vector<nt::MarkText> all = {{0.31f * 1.55f, 0.364f * 1.55f, 0.364f * 1.75f, 0.3f}};
  for (float sp = 4.0f; sp <= 24.0f; sp += 1.0f) {
    const float fs = std::max(12.0f, std::round(sp * 1.45f)) / sp;
    all.push_back({0.31f * fs, 0.364f * fs, 0.364f * 11.0f / sp, std::max(0.25f, 2.6f / sp)});
  }
  return all;
}
// A tuplet's mark as it is drawn (its number; without a beam over all its notes a bracket too: a line at each side of the
// number, both ends turned to the notes), against every head, accidental, dot, stem, rest and beam of the staff: true
// when it touches one at any size. (A number and its own beam: test 5.)
bool markTouches(const nt::PlateStaff& st, const nt::TupletMark& m) {
  static const std::vector<nt::MarkText> texts = markTexts();
  const float mid = (m.x0 + m.x1) * 0.5f;
  for (const nt::MarkText& t : texts) {
    const float wide = t.digit * (m.number > 9 ? 2.0f : 1.0f), y = nt::tupletY(m, t);
    auto on = [&](float x0, float y0, float x1, float y1) {
      auto meets = [&](float a0, float b0, float a1, float b1) { return x0 < a1 && x1 > a0 && y0 < b1 && y1 > b0; };
      if (meets(mid - wide, y - t.number, mid + wide, y + t.number)) return true;
      if (!m.bracket) return false;
      const float end = m.up ? y + 0.6f : y - 0.6f;
      return (x0 < mid - wide && meets(m.x0, y - 0.06f, mid - wide, y + 0.06f)) || (x1 > mid + wide && meets(mid + wide, y - 0.06f, m.x1, y + 0.06f)) ||
             meets(m.x0, std::min(y, end), m.x0 + 0.12f, std::max(y, end)) || meets(m.x1 - 0.12f, std::min(y, end), m.x1, std::max(y, end));
    };
    for (const auto& h : st.heads) {
      const float half = h.value == nt::Value::Whole ? nt::kWholeHalf : nt::kHeadHalf;
      if (on(h.x - half, h.y - 0.5f, h.x + half, h.y + 0.5f)) return true;
      if (h.accidental != nt::kNoAccidental && on(h.accidentalX - 0.5f, h.y - (h.accidental < 0 ? 1.75f : 1.4f), h.accidentalX + 0.5f, h.y + (h.accidental < 0 ? 0.7f : 1.4f))) return true;
      for (int d = 0; d < h.dots; ++d)
        if (on(h.dotX + 0.5f * static_cast<float>(d) - 0.2f, h.dotY - 0.2f, h.dotX + 0.5f * static_cast<float>(d) + 0.2f, h.dotY + 0.2f)) return true;
    }
    for (const auto& s : st.stems)
      if (on(s.x - 0.06f, std::min(s.y0, s.y1), s.x + 0.06f, std::max(s.y0, s.y1))) return true;
    for (const auto& r : st.rests) {
      const float up = r.value == nt::Value::Quarter ? 1.5f : r.value >= nt::Value::Eighth ? 0.75f : r.value == nt::Value::Half ? 0.5f : 1.0f;
      const float down = r.value == nt::Value::Quarter ? 1.5f : r.value == nt::Value::Eighth ? 1.0f : r.value >= nt::Value::Sixteenth ? 2.0f : 0.0f;
      if (on(r.x - 0.55f, r.y - up, r.x + 0.55f, r.y + down)) return true;
    }
    for (const auto& b : st.beams) {
      const float half = m.bracket ? std::max(wide, (m.x1 - m.x0) * 0.5f) : wide, x0 = std::max(b.x0, mid - half), x1 = std::min(b.x1, mid + half), lean = (b.y1 - b.y0) / std::max(0.01f, b.x1 - b.x0);
      const float ya = b.y0 + lean * (x0 - b.x0), yb = b.y0 + lean * (x1 - b.x0), thick = b.up ? nt::kBeamThick : -nt::kBeamThick;
      if (x0 < x1 && on(x0, std::min({ya, yb, ya + thick, yb + thick}), x1, std::max({ya, yb, ya + thick, yb + thick}))) return true;
    }
  }
  return false;
}

void testRules() {
  std::mt19937 rng(560);
  int bad[12] = {};
  int lineOver = 0, lineBack = 0, dotOn = 0, restOn = 0, numbers = 0, brackets = 0, bracketOn = 0;
  for (int round = 0; round < 4000; ++round) {
    std::vector<Note> n;
    const int count = 1 + static_cast<int>(rng() % 40);
    const Tick grid = round % 5 == 0 ? 32 : kS;
    for (int i = 0; i < count; ++i) {  // (one draw at a time: in one argument list each compiler takes them in an order of its own)
      const Tick at = static_cast<Tick>(rng() % 48) * grid;
      const Tick len = static_cast<Tick>(1 + rng() % 12) * grid;
      const int pitch = (round % 4 ? 36 : 24) + static_cast<int>(rng() % (round % 4 ? 60 : 88));
      n.push_back(N(at, len, pitch));
    }
    const nt::Meter meters[] = {{4, 4}, {3, 4}, {6, 8}, {7, 8}};
    nt::Layout l;
    l.fifths = static_cast<int>(rng() % 15) - 7;
    if (round % 2) l.staves = {nt::Clef::Treble};
    const nt::Page page = nt::engrave(n, meters[round % 4], kPpq, 0, l);
    const nt::Plate p = nt::plate(page, kPpq);
    float x = 0;
    for (size_t b = 0; b < p.bars.size(); ++b) {
      const auto& bar = p.bars[b];
      bad[0] += !near(bar.x, x);
      x += bar.width;
      for (size_t s = 0; s < bar.staves.size(); ++s) {
        const auto& st = bar.staves[s];
        std::multiset<std::pair<size_t, Tick>> want, have;
        for (const auto& e : page.staves[s].bars[b].events)
          for (const auto& h : e.heads) want.insert({h.note, e.start});
        std::map<Tick, std::pair<float, float>> reach;
        std::set<Tick> signs;  // moments with an accidental
        auto grow = [&](Tick t, float lo, float hi) {
          auto& r = reach.emplace(t, std::make_pair(lo, hi)).first->second;
          r.first = std::min(r.first, lo), r.second = std::max(r.second, hi);
        };
        for (const auto& h : st.heads) {
          have.insert({h.note, h.start});
          grow(h.start, h.x - nt::kHeadHalf, h.x + nt::kHeadHalf);
          if (h.accidental != nt::kNoAccidental) grow(h.start, h.accidentalX - 0.45f, h.x), signs.insert(h.start);
          if (h.dots) grow(h.start, h.x, h.dotX + 0.2f);
          bad[1] += h.dots && h.dotX < h.x + nt::kHeadHalf;
          for (const auto& o : st.heads) dotOn += h.dots && o.start == h.start && std::fabs(o.y - h.dotY) < 0.7f && h.dotX - 0.2f < o.x + nt::kHeadHalf;
        }
        bad[2] += want != have;
        float edge = 0.5f;
        for (const auto& r : reach) {
          bad[3] += r.second.first < edge + 0.2f;
          lineOver += p.lineOf(static_cast<double>(r.first)) > bar.x + r.second.first - 0.15f;
          lineBack += std::fabs(p.tickAtLine(p.lineOf(static_cast<double>(r.first))) - static_cast<double>(r.first)) > 0.6;
          bad[10] += edge > 0.5f && signs.count(r.first) && r.second.first < edge + 0.75f;
          edge = r.second.second;
        }
        bad[4] += edge > bar.width;
        for (const auto& m : st.stems) {
          float lo = 1e9f, hi = -1e9f;
          for (size_t k = m.head; k < m.head + m.heads; ++k) lo = std::min(lo, st.heads[k].y), hi = std::max(hi, st.heads[k].y);
          bad[5] += m.up ? lo - m.y1 < 2.9f || !near(m.y0, hi) : m.y1 - hi < 2.9f || !near(m.y0, lo);
          bad[7] += m.y1 < st.top - 0.01f || m.y1 > st.bottom + 0.01f;
        }
        for (const auto& r : st.rests)
          for (const auto& h : st.heads) bad[8] += h.start == r.start && std::fabs(h.y - r.y) < 1.9f;
        for (const auto& r : st.rests) {  // (a quarter rest reaches 1.5 up and down, a sixteenth's 0.7 up and 2 down)
          const float up = r.value == nt::Value::Quarter ? 1.5f : 0.75f, down = r.value == nt::Value::Quarter ? 1.5f : r.value == nt::Value::Sixteenth ? 2.0f : 1.0f;
          if (r.value >= nt::Value::Quarter && r.value <= nt::Value::Sixteenth)
            for (const auto& h : st.heads) restOn += h.start == r.start && (h.y > r.y ? h.y - 0.5f - (r.y + down) < 0.2f : r.y - up - (h.y + 0.5f) < 0.2f);
        }
        for (const auto& m : st.tuplets) {  // (over a beam nothing but the number is drawn, a bracket is over all its notes)
          (m.bracket ? brackets : numbers)++, (m.bracket ? bracketOn : bad[9]) += markTouches(st, m);
          for (const auto& r : st.rests) bad[9] += m.bracket && r.x > m.x0 && r.x < m.x1 && std::fabs(m.y - r.y) < 1.9f;
          for (const auto& h : st.heads) bad[9] += m.bracket && h.x > m.x0 && h.x < m.x1 && std::fabs(m.y - h.y) < 0.9f;
        }
        for (const auto& bm : st.beams) {
          bool first = false;
          for (size_t k = bm.stem; k < st.stems.size(); ++k) first = first || near(st.stems[k].x, bm.x0) || near(st.stems[k].x, bm.x1);
          bad[6] += !first || bm.x1 <= bm.x0;
        }
      }
    }
  }
  expect(bad[0] == 0, "4: the bars follow each other");
  expect(bad[1] == 0, "4: dots stand right of their heads");
  expect(bad[2] == 0, "4: every written head has one place");
  expect(bad[3] == 0, "4: nothing of two moments touches");
  expect(bad[4] == 0, "4: nothing reaches past the bar line");
  expect(bad[5] == 0, "4: stems start at their far head and are long enough");
  expect(bad[6] == 0, "4: beams start and end at stems");
  expect(restOn == 0, "4: a rest does not touch the other voice's heads");
  expect(dotOn == 0, "4: no dot stands on a head of the other voice");
  expect(lineOver == 0, "4: the play line at a moment stands before all its signs");
  expect(lineBack == 0, "4: and a click there finds the moment");
  expect(bad[7] == 0, "4: a staff's reach holds its stems");
  expect(bad[8] == 0, "4: a rest stands clear of the other voice's heads");
  std::printf("  %d numbers over beams, %d brackets, %d of them touch something\n", numbers, brackets, bracketOn);
  expect(brackets > 4000 && bracketOn == 0, "4: a tuplet's bracket, its number and its ends touch nothing");
  expect(numbers > 500 && bad[9] == 0, "4: a tuplet's mark stands clear of heads and rests");
  expect(bad[10] == 0, "4: an accidental stands clearly further from the note before than from its own");
  for (int i = 0; i < 12; ++i)
    if (bad[i]) std::printf("  rule %d: %d\n", i, bad[i]);
}

// A beamed tuplet's number and the other voice: a note in the number's place moves it, one out of its way does not.
void testNumbers() {
  auto bar = [](std::vector<Note> run, const std::vector<Note>& other) {
    run.insert(run.end(), other.begin(), other.end());
    return plateOf(run).bars[0].staves[0];
  };
  auto over = [](const nt::PlateStaff& st, bool above = true) {
    for (const auto& m : st.tuplets)
      if (!m.bracket && m.up == above) return m;
    return nt::TupletMark{};
  };
  const nt::MarkText paper = markTexts()[0];
  const auto up = bar({N(192, 32, 76), N(224, 32, 78), N(256, 32, 77)}, {N(240, 48, 94), N(120, 120, 53)});
  const auto down = bar({N(288, 32, 72), N(320, 32, 72), N(352, 32, 72)}, {N(336, 336, 89), N(120, 216, 55)});
  expect(over(up).x1 > 0 && !markTouches(up, over(up)) && nt::tupletY(over(up), paper) < over(up).y - 0.5f, "4: a tuplet's number goes over a high note of the other voice");
  expect(over(down, false).x1 > 0 && !markTouches(down, over(down, false)) && nt::tupletY(over(down, false), paper) > over(down, false).y + 0.5f, "4: and under a low one");
  expect(up.top <= nt::tupletY(over(up), paper) - 0.5f && down.bottom >= nt::tupletY(over(down, false), paper) + 0.5f, "4: and the staff's reach holds it there");
  const auto clear = bar({N(192, 32, 76), N(224, 32, 78), N(256, 32, 77)}, {N(120, 120, 53)});
  expect(over(clear).x1 > 0 && near(nt::tupletY(over(clear), paper), over(clear).y, 0.2f), "4: with nothing in its way it stands at its beam");
  // A bracket: over a flat that is higher than its note, and as close as before over a plain note.
  const auto flat = bar({N(0, 32, 72), N(32, 64, 75)}, {}), plain = bar({N(0, 32, 72), N(32, 64, 76)}, {});
  expect(flat.tuplets.size() == 1 && flat.tuplets[0].bracket && !markTouches(flat, flat.tuplets[0]) && nt::tupletY(flat.tuplets[0], paper) < flat.tuplets[0].y - 0.3f, "4: a tuplet's bracket goes over a flat");
  expect(plain.tuplets.size() == 1 && plain.tuplets[0].bracket && near(nt::tupletY(plain.tuplets[0], paper), plain.tuplets[0].y, 0.01f), "4: with nothing in its way it stands where it was");
}

void testRows() {
  std::mt19937 rng(8);
  int bad[8] = {};
  for (int round = 0; round < 300; ++round) {
    std::vector<Note> n;
    const int bars = 1 + static_cast<int>(rng() % 24);
    for (Tick t = 0; t < kW * bars;) {
      const Tick len = std::vector<Tick>{kS, kE, kQ, kH, kW}[rng() % 5];
      if (rng() % 4) n.push_back(N(t, len, 55 + static_cast<int>(rng() % 30)));
      t += len;
    }
    const nt::Page page = nt::engrave(n, {4, 4}, kPpq, kW * bars, round % 2 ? treble() : nt::Layout{});
    const nt::Plate one = nt::plate(page, kPpq);
    const float width = std::max(nt::widestBar(one), 40.0f + static_cast<float>(rng() % 90)), first = width - (width - nt::widestBar(one) > 3 ? 3.0f : 0.0f);
    const nt::Plate p = nt::plateRows(page, kPpq, first, width);
    if (one.rows != std::vector<size_t>{0} || p.rows.empty() || p.rows[0] != 0 || p.bars.size() != one.bars.size()) ++bad[0];
    float x = 0;
    for (size_t r = 0; r < p.rows.size(); ++r) {
      const float room = r ? width : first, w = p.rowWidth(r);
      const bool last = r + 1 == p.rows.size();
      if (w > room + 0.05f || (!last && w < room - 0.05f) || p.rowEnd(r) <= p.rows[r]) ++bad[1];
      if (!last && one.bars[p.rowEnd(r)].x + one.bars[p.rowEnd(r)].width - one.bars[p.rows[r]].x <= room - 0.05f) ++bad[2];  // (one more bar would have fitted)
      if (!near(p.rowX(r), x, 0.05f)) ++bad[1];
      x += w;
    }
    for (size_t b = 0; b < p.bars.size(); ++b) {
      if (p.bars[b].width < one.bars[b].width - 0.01f || p.rowOf(b) >= p.rows.size() || b < p.rows[p.rowOf(b)] || b >= p.rowEnd(p.rowOf(b))) ++bad[3];
      for (size_t st = 0; st < p.bars[b].staves.size(); ++st) {
        const auto &s = p.bars[b].staves[st], &o = one.bars[b].staves[st];
        if (s.heads.size() != o.heads.size() || s.stems.size() != o.stems.size() || s.beams.size() != o.beams.size()) { ++bad[4]; continue; }
        for (size_t k = 0; k < s.heads.size(); ++k)
          if (s.heads[k].note != o.heads[k].note || !near(s.heads[k].y, o.heads[k].y) || (k && s.heads[k].start > s.heads[k - 1].start && s.heads[k].x - s.heads[k - 1].x < o.heads[k].x - o.heads[k - 1].x - 0.01f)) ++bad[4];
        for (const auto& t : s.ties)
          if (t.x1 - t.x0 < 0.2f || p.bars[b].x + t.x1 > p.rowX(p.rowOf(b)) + p.rowWidth(p.rowOf(b)) + 0.01f) ++bad[5];
      }
      for (Tick t = p.bars[b].start; t < p.bars[b].start + p.bars[b].length; t += kS)
        if (std::fabs(p.tickAt(p.xOf(static_cast<double>(t))) - static_cast<double>(t)) > 1.0) ++bad[6];
    }
  }
  expect(bad[0] == 0, "6: a page not wrapped is one row, a wrapped one has every bar");
  expect(bad[1] == 0, "6: every row but the last is full, none is too wide");
  expect(bad[2] == 0, "6: a row takes every bar that fits");
  expect(bad[3] == 0, "6: no bar is squeezed, each is in one row");
  expect(bad[4] == 0, "6: the bars hold the same notes, no closer together");
  expect(bad[5] == 0, "6: no tie reaches past its row");
  expect(bad[6] == 0, "6: a moment's place and back");
  for (int i = 0; i < 7; ++i)
    if (bad[i]) std::printf("  rows %d: %d\n", i, bad[i]);
  // A note held over the row's end: a tie to the end, one from the next row's start.
  const nt::Page held = nt::engrave({N(0, kW * 2, 72)}, {4, 4}, kPpq, kW * 2, treble());
  const nt::Plate h = nt::plateRows(held, kPpq, 14, 14);
  const auto &a = h.bars[0].staves[0].ties, &b = h.bars[1].staves[0].ties;
  expect(h.rows.size() == 2 && a.size() == 1 && b.size() == 1 && !a[0].over && a[0].x1 <= h.bars[0].width && b[0].x0 >= 0 && b[0].x1 < h.bars[1].staves[0].heads[0].x && a[0].up == b[0].up,
         "6: a tie over the row's end is drawn in both rows");
}

// 7. The drum staff's heads: a stem touches a cross at its arm's end, a triangle at its corner, a ring and a diamond.
void testDrums() {
  nt::Layout l;
  l.staves = {nt::Clef::Drums};
  auto stem = [&](std::vector<int> drums, float& x, float& y) {
    std::vector<Note> n;
    for (const int d : drums) n.push_back(N(0, 10, d));
    const auto st = plateOf(n, l).bars[0].staves[0];
    float low = -99.0f;
    for (const auto& h : st.heads) low = std::max(low, h.y);
    x = std::fabs(st.stems[0].x - st.heads[0].x), y = st.stems[0].y0 - (st.stems[0].up ? low : st.heads.back().y);
  };
  float x = 0, y = 0;
  stem({42}, x, y);
  expect(near(x, 0.52f) && near(y, -0.30f), "7: a cross's stem starts at the end of its arm");
  stem({44}, x, y);
  expect(near(x, 0.52f) && near(y, 0.30f), "7: and downwards at the lower one");
  stem({39}, x, y);
  expect(near(x, 0.52f) && near(y, 0.46f), "7: a triangle's at its corner");
  stem({46}, x, y);
  const float ring = x;
  stem({53}, x, y);
  expect(ring < 0.49f && x < 0.49f && near(y, 0.0f), "7: a ring's and a diamond's touch them");
  stem({42, 38}, x, y);
  expect(near(x, 0.52f) && near(y, 0.0f), "7: a snare under a hat: the snare's stem");
}
}  // namespace

// Texts on one line never touch each other or a bar line; where there is room nothing moves.
void testTexts() {
  using namespace gl::notation;
  std::vector<Note> notes;
  for (int i = 0; i < 16; ++i) notes.push_back({i * 96, 96, 60 + i % 5, 100});
  Layout l;
  Page page = engrave(notes, Meter{4, 4}, 96, 4 * 384, l);
  const Plate bare = plate(page, 96);
  auto same = [](const Plate& a, const Plate& b) {
    bool ok = a.bars.size() == b.bars.size();
    for (size_t i = 0; ok && i < a.bars.size(); ++i) ok = a.bars[i].x == b.bars[i].x && a.bars[i].width == b.bars[i].width && a.bars[i].places == b.bars[i].places;
    return ok;
  };
  for (int i = 0; i < 16; ++i) page.texts.push_back({i * 96, 0, 0.5f, 0.5f});
  expect(same(plate(page, 96), bare), "texts: short ones move nothing");
  page.texts.clear();
  for (int i = 0; i < 16; i += 4) page.texts.push_back({i * 96, 0, 0.59f, 6.0f}), page.texts.push_back({i * 96 + 48, 1, 1.0f, 1.0f});
  expect(same(plate(page, 96), bare), "texts: nor two lines over each other");
  page.texts.clear();
  for (int i = 0; i < 32; ++i) page.texts.push_back({i * 48, 0, 1.0f + static_cast<float>(i % 3), 2.0f + static_cast<float>(i % 5)});  // (every other one between two notes)
  for (const bool rows : {false, true}) {
    const Plate p = rows ? plateRows(page, 96, 60.0f, 70.0f) : plate(page, 96);
    bool clear = true, line = true;
    for (size_t i = 0; i < page.texts.size(); ++i) {
      const PageText& t = page.texts[i];
      const PlateBar& b = p.bars[p.barAt(t.at)];
      const float x = p.xOf(static_cast<double>(t.at));
      line = line && x - t.left >= b.x + kTextClear - 0.01f && x + t.right <= b.x + b.width - kTextClear + 0.01f;
      if (i > 0) clear = clear && x - t.left >= p.xOf(static_cast<double>(page.texts[i - 1].at)) + page.texts[i - 1].right + kTextApart - 0.01f;
    }
    expect(clear, rows ? "texts: long ones stay apart in rows" : "texts: long ones stay apart");
    expect(line, rows ? "texts: and off the bar lines in rows" : "texts: and off the bar lines");
    bool notesApart = true;
    for (int i = 1; i < 16; ++i) notesApart = notesApart && p.xOf(i * 96) - p.xOf((i - 1) * 96) >= bare.xOf(i * 96) - bare.xOf((i - 1) * 96) - 0.01f;
    expect(notesApart, "texts: no note comes nearer to the next");
    // The play line rests at a bar's start: before a long first text too, not through it, and clear of the bar line.
    bool before = true, off = true;
    for (const auto& b : p.bars)
      for (const PageText& t : page.texts)
        if (t.at == b.start) before = before && b.lines.front().second <= b.places.front().second - t.left - 0.3f, off = off && (b.start == 0 || b.lines.front().second >= 0.45f);
    expect(before, rows ? "texts: the play line stands before a bar's first one in rows" : "texts: the play line stands before a bar's first one");
    expect(off, rows ? "texts: and off the bar line in rows" : "texts: and off the bar line");
  }
}

int main() {
  testTexts();
  testDrums();
  testRows();
  testRoom();
  testMarks();
  testBack();
  testRules();
  testNumbers();
  testMarkText();
  return finish();
}
