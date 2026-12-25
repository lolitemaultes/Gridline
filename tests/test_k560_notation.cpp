// Gridline — K-560 S1: rhythm as it is written (core/Notation.h). Notes in, values, rests, ties and beams out.
//  1. the plain values, dots and rests of 4/4;  2. ties over the bar line and the middle of the bar;
//  3. what may cross a beat and what may not, in 4/4, 3/4, 6/8, 9/8, 7/8 and 5/4;  4. beams by the meter;
//  5. played starts and ends: small gaps and overlaps;  6. notes held past the next one;
//  7. rules over random patterns in twelve meters: every bar is full, every note is written once as one tied chain at its
//     rounded place, no value hides a much stronger place, rests start no weaker than what they hide, same input same output.
#include <algorithm>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Notation.h"

using namespace gl;
namespace nt = gl::notation;

namespace {

constexpr int kPpq = 96;
constexpr Tick kE = 48, kS = 24, kQ = 96, kH = 192, kW = 384;

// One bar a word group: "q" "e" "s" "h" "w" "t"(32nd), "." dot, "r" before = rest, "~" after = tied on, "R" = a bar's rest.
std::string text(const nt::Score& sc) {
  std::string out;
  static const char* const v = "whqest";
  for (const nt::Bar& b : sc.bars) {
    if (!out.empty()) out += " | ";
    bool first = true;
    for (const nt::Event& e : b.events) {
      if (!first) out += " ";
      first = false;
      if (e.barRest) {
        out += "R";
        continue;
      }
      if (e.rest()) out += "r";
      out += v[static_cast<int>(e.value)];
      if (e.dots) out += ".";
      if (std::any_of(e.heads.begin(), e.heads.end(), [](const nt::Head& h) { return h.tieTo; })) out += "~";
    }
  }
  return out;
}
std::vector<Note> seq(std::vector<std::pair<Tick, Tick>> v) {
  std::vector<Note> n;
  for (auto [a, l] : v) n.emplace_back(a, l, 72, 100);
  return n;
}
void is(const std::vector<Note>& n, nt::Meter m, const char* want, const char* what, nt::Options o = {}) {
  const std::string got = text(nt::write(n, m, kPpq, 0, o));
  if (got != want) std::printf("#   got  %s\n#   want %s\n", got.c_str(), want);
  expect(got == want, what);
}
std::string beams(const nt::Score& sc) {  // sizes of the beams, in order
  std::map<int, int> n;
  for (const auto& b : sc.bars)
    for (const auto& e : b.events)
      if (e.beam >= 0) ++n[e.beam];
  std::string s;
  for (const auto& [id, k] : n) s += (s.empty() ? "" : " ") + std::to_string(k);
  return s;
}

void testPlain() {
  is({}, {4, 4}, "R", "1: an empty bar: one bar's rest");
  is(seq({{0, kW}}), {4, 4}, "w", "1: a whole note");
  is(seq({{0, kQ}, {kQ, kQ}, {kH, kH}}), {4, 4}, "q q h", "1: two quarters and a half");
  is(seq({{0, 3 * kE}, {3 * kE, kE}, {kH, 3 * kQ - kQ}}), {4, 4}, "q. e h", "1: a dotted quarter and an eighth");
  is(seq({{0, 3 * kS}, {3 * kS, kS}}), {4, 4}, "e. s rq rh", "1: a dotted eighth and a sixteenth, then rests");
  is(seq({{0, 3 * kQ}}), {4, 4}, "h. rq", "1: a dotted half and a quarter rest");
  is(seq({{kQ, kQ}}), {4, 4}, "rq q rh", "1: rests around a quarter on beat 2");
  is(seq({{0, kE}, {kQ, kE}}), {4, 4}, "e re e re rh", "1: eighths with eighth rests stay so");
  is(seq({{0, kQ}, {kQ, 3 * kQ}}), {3, 4}, "q h~ | q rq rq", "1: 3/4: a length over the bar line");
}

void testTies() {
  is(seq({{3 * kQ, kH}}), {4, 4}, "rh rq q~ | q rq rh", "2: a half over the bar line: two tied quarters");
  is(seq({{0, 5 * kS}}), {4, 4}, "q~ s rs re rh", "2: a quarter and a sixteenth tied", {nt::Value::Sixteenth, true});
  is(seq({{3 * kE, kQ}}), {4, 4}, "rq re e~ e re rq", "2: a quarter over the middle of the bar is split there");
  is(seq({{0, 2 * kW + kH}}), {4, 4}, "w~ | w~ | h rh", "2: two and a half bars");
  const nt::Score sc = nt::write(seq({{3 * kQ, kH}}), {4, 4}, kPpq, 0);
  const nt::Head &a = sc.bars[0].events.back().heads[0], &b = sc.bars[1].events[0].heads[0];
  expect(a.tieTo && !a.tieFrom && b.tieFrom && !b.tieTo && a.note == 0 && b.note == 0, "2: both heads are the one note, tied");
}

void testMeters() {
  is(seq({{0, kE}, {kE, kQ}, {3 * kE, kE}, {kH, kH}}), {4, 4}, "e q e h", "3: 4/4: a quarter over beat 2 stays one note");
  is(seq({{0, kQ}, {kQ, kH}, {3 * kQ, kQ}}), {4, 4}, "q h q", "3: 4/4: a half from beat 2 stays one note");
  is(seq({{0, kQ}, {kQ, 3 * kE}, {5 * kE, 3 * kE}}), {4, 4}, "q q~ e q.", "3: 4/4: a dotted quarter over the middle is split, one over beat 4 is not");
  is(seq({{0, 3 * kS}, {3 * kS, kE}, {5 * kS, 3 * kS}}), {4, 4}, "e. s~ s e. rh", "3: 4/4: an eighth over beat 2 is split");
  is(seq({{0, 3 * kE}, {3 * kE, 3 * kE}}), {6, 8}, "q. q.", "3: 6/8: two dotted quarters");
  is(seq({{0, 6 * kE}}), {6, 8}, "h.", "3: 6/8: a full bar is a dotted half");
  is(seq({{0, 4 * kE}, {4 * kE, 2 * kE}}), {6, 8}, "q.~ e q", "3: 6/8: a length over the middle is split there");
  is(seq({{0, 3 * kE}}), {6, 8}, "q. rq.", "3: 6/8: a dotted quarter's rest");
  is(seq({{0, kE}}), {6, 8}, "e re re rq.", "3: 6/8: the rest of a beat, then a beat");
  is(seq({{2 * kE, 2 * kE}}), {9, 8}, "rq e~ e re re rq.", "3: 9/8: a quarter over a group's edge is split", {nt::Value::Sixteenth, true});
  is(seq({{0, 2 * kE}, {2 * kE, 2 * kE}, {4 * kE, 3 * kE}}), {7, 8}, "q q q.", "3: 7/8 as 2 + 2 + 3");
  is(seq({{0, 5 * kQ}}), {5, 4}, "h.~ h", "3: 5/4: a full bar as 3 + 2");
  is(seq({{0, kQ}}), {3, 4}, "q rq rq", "3: 3/4: beats 2 and 3 rest one by one");
}

void testBeams() {
  std::vector<std::pair<Tick, Tick>> e8, s16;
  for (Tick t = 0; t < kW; t += kE) e8.push_back({t, kE});
  for (Tick t = 0; t < kQ; t += kS) s16.push_back({t, kS});
  expect(beams(nt::write(seq(e8), {4, 4}, kPpq, 0)) == "2 2 2 2", "4: 4/4: eighths beam by the beat");
  expect(beams(nt::write(seq({{0, kE}, {kE, kE}, {2 * kE, kE}, {3 * kE, kE}, {4 * kE, kE}, {5 * kE, kE}}), {6, 8}, kPpq, 0)) == "3 3",
         "4: 6/8: eighths beam in threes");
  expect(beams(nt::write(seq({{0, kE}, {kE, kE}, {2 * kE, kE}, {3 * kE, kE}, {4 * kE, kE}, {5 * kE, kE}, {6 * kE, kE}}), {7, 8}, kPpq, 0)) == "2 2 3",
         "4: 7/8: 2 + 2 + 3");
  expect(beams(nt::write(seq(s16), {4, 4}, kPpq, 0)) == "4", "4: four sixteenths beam together");
  expect(beams(nt::write(seq({{0, kS}, {2 * kS, kS}}), {4, 4}, kPpq, 0)).empty(), "4: a rest between: no beam");
  expect(beams(nt::write(seq({{kE, kE}, {kQ, kE}}), {4, 4}, kPpq, 0)).empty(), "4: no beam over a beat");
}

void testPlayed() {
  is(seq({{0, 80}, {kQ, 85}, {kH, 180}}), {4, 4}, "q q h", "5: notes let go a little early are full values");
  is(seq({{0, 80}, {kQ, 85}, {kH, 180}}), {4, 4}, "e. rs q h", "5: with Exact lengths they are as played (rounded)", {nt::Value::Sixteenth, true});
  is(seq({{3, 110}, {99, 90}, {190, 194}}), {4, 4}, "q q h", "5: loose starts and a legato overlap");
  is(seq({{0, 3 * kQ - kQ}, {3 * kQ, kQ}}), {4, 4}, "h rq q", "5: a whole beat of silence stays a rest");
  is(seq({{0, 10}, {kQ, 10}}), {4, 4}, "s rs re s rs re rh", "5: very short notes keep their rests");
}

void testHeld() {
  std::vector<Note> n = {Note(0, kW, 48, 100), Note(0, kQ, 72, 100), Note(kQ, 3 * kQ, 74, 100)};
  const nt::Score sc = nt::write(n, {4, 4}, kPpq, 0);
  const auto& ev = sc.bars[0].events;
  expect(ev.size() == 2 && ev[0].heads.size() == 2 && ev[0].heads[0].note == 0 && ev[0].heads[0].tieTo && !ev[0].heads[1].tieTo,
         "6: a held bass under a melody is tied, the melody's first note is not");
  expect(ev.size() == 2 && ev[1].dots == 1 && ev[1].heads.size() == 2 && ev[1].heads[0].tieFrom && !ev[1].heads[1].tieFrom, "6: and goes on under the second");
}

// ---- 7: rules ----
int place(const nt::Meter& m, Tick at) {  // the test's own table: 7 bar line .. 0 finest
  const Tick beat = kPpq * 4 / m.den, bar = beat * m.num;
  if (at % bar == 0) return 7;
  std::vector<int> g;
  switch (m.num * 100 + m.den) {
    case 608: g = {3, 3}; break;
    case 308: g = {3}; break;
    case 908: g = {3, 3, 3}; break;
    case 1208: g = {3, 3, 3, 3}; break;
    case 708: g = {2, 2, 3}; break;
    case 508: case 504: g = {3, 2}; break;
    default: break;
  }
  Tick p = 0;
  for (int k : g)
    if ((p += k * beat) == at) return m.num == 12 && at * 2 == bar ? 5 : 4;
  if (at % beat == 0) return !g.empty() ? 2 : m.num == 4 && at * 2 == bar ? 4 : 3;
  int s = g.empty() ? 2 : 1;
  for (Tick d = beat / 2; at % d != 0; d /= 2) --s;
  return s;
}

void testRules() {
  std::mt19937 rng(560);
  auto pick = [&](int a, int b) { return a + static_cast<int>(rng() % static_cast<unsigned>(b - a + 1)); };
  const nt::Meter meters[] = {{4, 4}, {3, 4}, {2, 4}, {6, 8}, {9, 8}, {12, 8}, {7, 8}, {5, 4}, {5, 8}, {2, 2}, {3, 8}, {1, 4}};
  bool full = true, once = true, hidden = true, rests = true, same = true, untouched = true, placed = true;
  int patterns = 0, events = 0;
  for (const nt::Meter& m : meters)
    for (int round = 0; round < 60; ++round, ++patterns) {
      nt::Options o;
      o.finest = static_cast<nt::Value>(pick(3, 5));
      o.exactLengths = round % 2 == 0;
      o.triplets = false;  // (test_k560_played has the rules with triplets)
      const Tick unit = 384 >> static_cast<int>(o.finest);
      std::vector<Note> n;
      for (int i = pick(0, 30); i > 0; --i) {  // (one draw at a time: the order inside one argument list is each compiler's own)
        const Tick at = pick(0, 1500), len = pick(1, 500);
        n.emplace_back(at, len, pick(20, 108), 100);
      }
      const std::vector<Note> before = n;
      const nt::Score sc = nt::write(n, m, kPpq, 768, o);
      untouched = untouched && n == before;
      const Tick bar = kPpq * 4 * m.num / m.den;
      std::map<size_t, std::vector<std::pair<Tick, Tick>>> chain;
      std::map<size_t, std::vector<std::pair<bool, bool>>> ties;
      Tick at = 0;
      for (const auto& b : sc.bars) {
        full = full && b.start == at && b.length == bar;
        for (const auto& e : b.events) {
          ++events;
          full = full && e.start == at && (e.barRest ? e.length == bar : e.length == nt::ticksOf(e.value, e.dots, kPpq));
          for (const auto& h : e.heads) chain[h.note].push_back({e.start, e.start + e.length}), ties[h.note].push_back({h.tieFrom, h.tieTo});
          const Tick a = e.start - b.start, z = a + e.length;
          for (Tick p = a + unit; p < z && !e.barRest; p += unit) {
            if (e.rest()) rests = rests && place(m, p) < place(m, a);
            else hidden = hidden && place(m, p) < std::min(place(m, a), place(m, z)) + 2;
          }
          at += e.length;
        }
      }
      once = once && chain.size() == n.size();
      for (const auto& [i, c] : chain) {
        for (size_t k = 0; k < c.size(); ++k) {
          once = once && (k == 0 || c[k].first == c[k - 1].second);
          once = once && ties[i][k].first == (k > 0) && ties[i][k].second == (k + 1 < c.size());
        }
        const Tick a = (n[i].start + unit / 2) / unit * unit, z = std::max(a + unit, (n[i].start + n[i].length + unit / 2) / unit * unit);
        placed = placed && c.front().first == a && (!o.exactLengths || c.back().second == z);
      }
      same = same && text(nt::write(n, m, kPpq, 768, o)) == text(sc);
    }
  std::printf("# %d patterns, %d events\n", patterns, events);
  expect(full, "7: every bar is full: its values add up to it");
  expect(once, "7: every note is written once, as one tied chain");
  expect(placed, "7: at its rounded start, and with Exact lengths to its rounded end");
  expect(hidden, "7: no note hides a place two steps stronger than its weaker end");
  expect(rests, "7: no rest hides a place as strong as its start");
  expect(same && untouched, "7: the same notes give the same score, and are not changed");
}

}  // namespace

int main() {
  testPlain();
  testTies();
  testMeters();
  testBeams();
  testPlayed();
  testHeld();
  testRules();
  return finish();
}
