// Gridline — K-560 S3: the written page (core/Engrave.h).
//  1. voices: a melody over a held bass is two, chords that follow on are one, no voice doubles back;
//  2. stems;  3. seconds, touching voices, accidental columns;  4. staves and 8va;
//  5. rules over random patterns: each voice fills its bars, every note is on one staff in one voice, a drawn page
//     reads back as the pitches given, and accidentals in a column never touch;
//  6. alto and tenor staves; the drum staff: its table, voices by hand and foot, lengths to the next hit, no ties.
#include <algorithm>
#include <map>
#include <random>
#include <set>
#include <vector>
#include "Check.h"
#include "core/Engrave.h"
#include "core/SmoothScore.h"

using namespace gl;
namespace nt = gl::notation;

namespace {
constexpr int kPpq = 96;
constexpr Tick kE = 48, kQ = 96, kH = 192, kW = 384;

nt::Layout treble() {
  nt::Layout l;
  l.staves = {nt::Clef::Treble};
  return l;
}
nt::Page page(const std::vector<Note>& n, const nt::Layout& l = treble(), nt::Meter m = {4, 4}) { return nt::engrave(n, m, kPpq, 0, l); }
Note N(Tick a, Tick len, int p) { return Note(a, len, p, 100); }

void testVoices() {
  const nt::PageBar b = page({N(0, kW, 60), N(0, kQ, 72), N(kQ, kQ, 74), N(kH, kH, 76)}).staves[0].bars[0];
  int up = 0, down = 0, ties = 0;
  for (const auto& e : b.events) {
    (e.voice == 0 ? up : down) += 1;
    for (const auto& h : e.heads) ties += h.tieTo;
  }
  expect(b.twoVoices && up == 3 && down == 1 && ties == 0, "1: a melody over a held note: two voices, no ties");
  bool stems = true;
  for (const auto& e : b.events) stems = stems && e.stemUp == (e.voice == 0) && e.heads[0].pitch == (e.voice ? 60 : e.heads[0].pitch);
  expect(stems, "1: the melody's stems up, the held note's down");
  const nt::PageBar c = page({N(0, kH, 60), N(0, kH, 64), N(0, kH, 67), N(kH, kH, 62), N(kH, kH, 65)}).staves[0].bars[0];
  expect(!c.twoVoices && c.events.size() == 2 && c.events[0].heads.size() == 3, "1: chords that follow on: one voice");
  const nt::PageBar d = page({N(0, kH, 72), N(0, kQ, 60), N(kQ, kQ, 62)}).staves[0].bars[0];
  bool right = d.twoVoices;
  for (const auto& e : d.events)
    for (const auto& h : e.heads) right = right && (h.pitch == 72) == (e.voice == 0);
  expect(right, "1: a held note over a moving line: the held one is the upper voice");
  nt::Layout one = treble();
  one.twoVoices = false;
  expect(!page({N(0, kW, 60), N(0, kQ, 72), N(kQ, kQ, 74), N(kH, kH, 76)}, one).staves[0].bars[0].twoVoices, "1: one voice when asked");
  const auto two = page({N(0, kW, 60), N(0, kQ, 72), N(kQ, 3 * kQ, 74), N(kW, kW, 76)}).staves[0].bars;
  expect(two.size() == 2 && two[0].twoVoices && !two[1].twoVoices && two[1].events.size() == 1, "1: the second voice ends with its bar, no rests of its own");
}

bool up(std::vector<int> pitches) {
  std::vector<Note> n;
  for (int p : pitches) n.push_back(N(0, kQ, p));
  return page(n).staves[0].bars[0].events[0].stemUp;
}

void testStems() {
  expect(up({69}) && !up({71}) && !up({72}), "2: below the middle line up, on it and above down");
  expect(up({60, 72}) && !up({69, 81}), "2: a chord's stem by its furthest head");
  const auto e = page({N(0, kE, 67), N(kE, kE, 81)}).staves[0].bars[0].events;
  expect(e[0].beam >= 0 && e[0].beam == e[1].beam && !e[0].stemUp && !e[1].stemUp, "2: a beam's stems go one way, by its furthest head");
}

void testHeads() {
  auto asides = [](std::vector<int> ps) {
    std::vector<Note> n;
    for (int p : ps) n.push_back(N(0, kQ, p));
    std::vector<int> a;
    const nt::Page pg = page(n);
    for (const auto& h : pg.staves[0].bars[0].events[0].heads) a.push_back(h.aside);
    return a;
  };
  expect(asides({60, 62}) == (std::vector<int>{0, 1}), "3: a second, stem up: the upper head to the right");
  expect(asides({79, 81}) == (std::vector<int>{-1, 0}), "3: stem down: the lower head to the left");
  expect(asides({60, 62, 64}) == (std::vector<int>{0, 1, 0}), "3: three in a row alternate");
  expect(asides({60, 64, 67}) == (std::vector<int>{0, 0, 0}), "3: thirds stay in line");
  const auto two = page({N(0, kH, 72), N(0, kQ, 71), N(kQ, kQ, 65)}).staves[0].bars[0].events;
  bool moved = false;
  for (const auto& e : two) moved = moved || (e.voice == 1 && e.start == 0 && e.moved);
  expect(moved, "3: voices a second apart: the lower one's head is set right");
  std::vector<int> col;
  const nt::Page pg = page({N(0, kQ, 61), N(0, kQ, 66), N(0, kQ, 73)});
  for (const auto& h : pg.staves[0].bars[0].events[0].heads) col.push_back(h.accidentalColumn);
  expect(col == (std::vector<int>{0, 1, 0}), "3: accidentals: an octave apart share a column, one between has its own");
  const auto tied = page({N(3 * kQ, kH, 66), N(kW + kQ, kQ, 66)}).staves[0].bars;
  expect(tied[0].events.back().heads[0].accidental == 1 && tied[1].events[0].heads[0].accidental == nt::kNoAccidental &&
             tied[1].events[1].heads[0].accidental == 1,
         "3: a note tied over the bar line does not repeat its accidental; the next one is marked");
}

void testStaves() {
  const nt::Page g = page({N(0, kQ, 48), N(0, kQ, 72)}, nt::Layout{});
  expect(g.staves.size() == 2 && g.staves[0].bars[0].events[0].heads[0].pitch == 72 && g.staves[1].bars[0].events[0].heads[0].pitch == 48,
         "4: two staves split at middle C");
  const nt::Page e = page({N(0, kQ, 72), N(kW, kQ, 48)}, nt::Layout{});
  expect(e.staves[0].bars.size() == 2 && e.staves[1].bars.size() == 2 && e.staves[1].bars[0].events.size() == 1 && e.staves[1].bars[0].events[0].barRest,
         "4: both as long, an empty bar rests");
  const nt::PageBar hi = page({N(0, kQ, 98), N(kQ, kQ, 96)}).staves[0].bars[0];
  expect(hi.octave == 1 && hi.events[0].heads[0].written.step == nt::spell(98, 0).step - 7, "4: a bar far above the staff is written an octave down, 8va");
  // The line covers whole bars. It begins with a bar that has a note with four or more short lines, and ends after the first
  // whole bar without one.
  const auto lines = [](const std::vector<Note>& n, const nt::Layout& l) {
    std::vector<int> o;
    const nt::Page whole = page(n, l);
    for (const auto& b : whole.staves[0].bars) o.push_back(b.octave);
    return o;
  };
  nt::Layout bass = treble();
  bass.staves = {nt::Clef::Bass};
  const auto bar = [](int k, std::vector<int> p) {
    std::vector<Note> n;
    for (size_t i = 0; i < p.size(); ++i) n.push_back(N(k * kW + static_cast<Tick>(i) * kQ, kQ, p[i]));
    return n;
  };
  const auto bars = [&](const std::vector<std::vector<int>>& all) {
    std::vector<Note> n;
    for (size_t k = 0; k < all.size(); ++k)
      for (const Note& x : bar(static_cast<int>(k), all[k])) n.push_back(x);
    return n;
  };
  expect(lines(bar(0, {98, 77}), treble()) == std::vector<int>({1}), "4: a far note takes its whole bar under the line");
  expect(lines(bar(0, {36, 43, 29, 36}), bass) == std::vector<int>({-1}), "4: in the bass too, not two notes in the middle of a bar");
  expect(lines(bar(0, {36, 33, 36, 31}), bass) == std::vector<int>({0}), "4: three short lines are read without it");
  expect(lines(bars({{36, 33}, {29, 36}, {31, 38}, {31, 38}}), bass) == std::vector<int>({0, -1, -1, 0}), "4: it ends after the first whole bar without a far note");
  expect(lines(bars({{29, 36}, {48, 50}}), bass) == std::vector<int>({-1, 0}), "4: before it, where that bar is on the staff");
  expect(lines(bar(0, {98, 64}), treble()) == std::vector<int>({0}), "4: not where the other notes would leave the staff on its far side");
  expect(page({N(0, kQ, 40), N(kQ, kQ, 41)}).staves[0].bars[0].octave == -1, "4: far below: 8vb");
  expect(page({N(0, kQ, 108), N(kQ, kQ, 110)}).staves[0].bars[0].octave == 2, "4: more than three ledger lines left under 8va: 15ma");
  expect(page({N(0, kQ, 28), N(kQ, kQ, 29)}).staves[0].bars[0].octave == -2, "4: and below, 15mb");
}

void testRules() {
  std::mt19937 rng(5603);
  auto pick = [&](int a, int b) { return a + static_cast<int>(rng() % static_cast<unsigned>(b - a + 1)); };
  const nt::Meter meters[] = {{4, 4}, {3, 4}, {6, 8}, {7, 8}, {5, 4}, {12, 8}};
  bool full = true, once = true, reads = true, columns = true, order = true;
  int two = 0, far = 0, under = 0;
  for (const nt::Meter& m : meters)
    for (int round = 0; round < 150; ++round) {
      std::vector<Note> n;
      for (int i = pick(0, 40); i > 0; --i) {  // (one draw at a time: the order inside one argument list is each compiler's own)
        const Tick at = pick(0, 1500), len = pick(1, 500);
        n.push_back(N(at, len, pick(20, 110)));
      }
      nt::Layout l;
      if (round % 3 == 0) l = treble();
      l.fifths = pick(-7, 7);
      l.reading.finest = static_cast<nt::Value>(pick(3, 5));
      const nt::Page pg = nt::engrave(n, m, kPpq, 768, l);
      std::map<size_t, std::set<int>> where;
      for (size_t st = 0; st < pg.staves.size(); ++st)
        for (const auto& b : pg.staves[st].bars) {
          two += b.twoVoices;
          int low = 99, high = -99;
          for (const auto& e : b.events)
            for (const auto& h : e.heads) low = std::min(low, h.written.step - nt::middleLine(pg.staves[st].clef)), high = std::max(high, h.written.step - nt::middleLine(pg.staves[st].clef));
          far += b.octave == 0 && low < 99 && ((high >= 12 && low >= 0) || (low <= -12 && high <= 0));
          under += b.octave != 0;
          Tick at[2] = {b.start, b.start};
          bool used[2] = {false, false};
          std::map<int, int> now;  // step as sounding -> accidental in force
          Tick group = -1;
          std::map<int, std::vector<int>> col;
          for (const auto& e : b.events) {
            const size_t v = static_cast<size_t>(e.voice);
            full = full && e.start == at[v];
            at[v] += e.length, used[v] = true;
            if (e.start != group) group = e.start, col.clear();
            for (const auto& h : e.heads) {
              where[h.note].insert(static_cast<int>(st) * 2 + e.voice);
              const int step = h.written.step + 7 * (b.octave);
              if (h.accidental != nt::kNoAccidental) {
                now[step] = h.accidental;
                for (int other : col[h.accidentalColumn]) columns = columns && std::abs(other - h.written.step) >= 6;
                col[h.accidentalColumn].push_back(h.written.step);
              }
              if (!h.tieFrom && step >= 0) reads = reads && nt::pitchOf(step, now.count(step) ? now[step] : nt::signatureOn(step, l.fifths)) == n[h.note].pitch;
            }
            for (size_t k = 1; k < e.heads.size(); ++k) order = order && e.heads[k].written.step >= e.heads[k - 1].written.step;
          }
          for (int v = 0; v < 2; ++v) full = full && (!used[v] || at[v] == b.start + b.length);
          full = full && (used[0] || used[1]);
        }
      once = once && where.size() == n.size();
      for (const auto& [i, w] : where) once = once && w.size() == 1;
    }
  std::printf("# %d bars with two voices\n", two);
  expect(full && two > 100, "5: every voice fills its bar");
  expect(once, "5: every note is on one staff, in one voice");
  expect(reads, "5: read back with the signature and the accidentals, every head is its pitch");
  expect(far == 0 && under > 100, "5: a bar with a far note is under a line, unless its other notes would leave the staff on its far side");
  if (far) std::printf("# %d far, %d under a line\n", far, under);
  expect(columns && order, "5: accidentals in a column stay apart; heads go up");
}

void testClefs() {
  nt::Layout l = treble();
  l.staves = {nt::Clef::Alto};
  expect(nt::middleLine(nt::Clef::Alto) == 28 && nt::middleLine(nt::Clef::Tenor) == 26, "6: middle C on the alto staff's middle line, A3 on the tenor staff's");
  const nt::PageBar b = page({N(0, kQ, 58), N(kQ, kQ, 62)}, l).staves[0].bars[0];
  bool sign = nt::signatureSteps(nt::Clef::Drums, 3).empty();
  for (int f = -7; f <= 7; ++f) {
    sign = sign && nt::signatureSteps(nt::Clef::Treble, f) == smoothscore::keySigSteps(f, true) && nt::signatureSteps(nt::Clef::Bass, f) == smoothscore::keySigSteps(f, false);
    for (const nt::Clef c : {nt::Clef::Alto, nt::Clef::Tenor})
      for (const int s : nt::signatureSteps(c, f)) sign = sign && std::abs(s - nt::middleLine(c)) <= 5 && nt::signatureOn(s, f) != 0;
  }
  expect(sign, "6: key signatures: as before on treble and bass, on the staff on alto and tenor, none for drums");
  expect(b.events[0].stemUp && !b.events[1].stemUp, "6: stems turn at the staff's own middle line");
}

void testDrums() {
  std::set<std::pair<int, int>> looks;
  const nt::DrumKit gm;
  bool there = true, ladder = true;
  for (int p = 35; p <= 81; ++p) {
    const nt::DrumPlace at = gm.place(p);
    there = there && nt::drumName(p) && looks.insert({at.step, static_cast<int>(at.head)}).second;
    ladder = ladder && (p == 81 || gm.moved(gm.moved(p, 1), -1) == p) && (p == 44 || gm.moved(gm.moved(p, -1), 1) == p);
  }
  expect(there, "6: no two drums look the same, each has a name");
  expect(ladder && gm.moved(44, -1) == 44 && gm.moved(81, 5) == 81, "6: from one drum to the next and back, up to the ends");
  expect(gm.keyOn(31) == 36 && gm.keyOn(35) == 38 && gm.keyOn(39) == 42 && gm.keyOn(10) == 44, "6: a place's drum: kick, snare, closed hat; off the staff the nearest");
  bool names = true;
  for (int p = 35; p <= 81; ++p)
    if (const int d = nt::drumOfName(nt::drumName(p)); d >= 0) names = names && nt::drumPlace(d).foot == nt::drumPlace(p).foot;
  expect(names && nt::drumOfName("Open Hat") == 46 && nt::drumOfName("808 kick_long") == 36 && nt::drumOfName("Custom") == -1, "6: a pad's name says its drum");
  const nt::DrumKit pads({{60, "Kick"}, {61, "Snare"}, {62, "Closed Hat"}, {63, ""}, {64, "Zap"}, {65, "Boing"}, {60, "Clap"}});
  expect(pads.place(60).step == 31 && pads.place(60).foot && pads.place(62).head == nt::DrumHead::Cross && pads.keys() == 5, "6: a kit's own pads stand where their names say");
  const nt::DrumPlace zap = pads.place(64), boing = pads.place(65);
  expect((zap.step != boing.step || zap.head != boing.head) && pads.keyOn(31) == 60 && pads.keyOn(35) == 61 && pads.ownName(64) == "Zap", "6: pads with other names each get a place of their own");

  nt::Layout l = treble();
  l.staves = {nt::Clef::Drums};
  l.fifths = 3;
  std::vector<Note> n;  // a beat of rock: short hits, eighth hats, kick on 1 and 3, snare on 2 and 4
  for (int k = 0; k < 8; ++k) n.push_back(N(k * kE, 10, 42));
  for (int k : {0, 2}) n.push_back(N(k * kQ, 10, 36));
  for (int k : {1, 3}) n.push_back(N(k * kQ, 10, 38));
  const nt::PageBar b = page(n, l).staves[0].bars[0];
  int up = 0, down = 0, rests = 0;
  bool plain = b.twoVoices, lengths = true;
  for (const auto& e : b.events) {
    if (e.heads.empty()) {
      ++rests;
      lengths = lengths && e.voice == 1 && e.value == nt::Value::Quarter;
      continue;
    }
    (e.voice == 0 ? up : down) += 1;
    lengths = lengths && e.value == (e.voice ? nt::Value::Quarter : nt::Value::Eighth);
    plain = plain && e.stemUp == (e.voice == 0);
    for (const auto& h : e.heads) plain = plain && h.accidental == nt::kNoAccidental && !h.tieTo && !h.tieFrom;
  }
  expect(plain && up == 8 && down == 2, "6: hands up, feet down, no accidentals or ties");
  expect(lengths && rests == 2, "6: hats are eighths, kicks quarters with a rest up to the next");
  const nt::PageBar k = page({N(0, 10, 36), N(kQ, 10, 36)}, l).staves[0].bars[0];
  expect(!k.twoVoices && !k.events[0].stemUp && !k.events[1].stemUp, "6: only feet: their stems are still down");

  std::mt19937 rng(9);
  bool whole = true;
  for (int i = 0; i < 400; ++i) {
    std::vector<Note> r;
    for (int j = 0, c = 1 + static_cast<int>(rng() % 24); j < c; ++j) {
      const Tick at = static_cast<Tick>(rng() % 96) * 12, len = 1 + static_cast<Tick>(rng() % 400);
      r.push_back(N(at, len, 30 + static_cast<int>(rng() % 60)));
    }
    l.reading.finest = i % 2 ? nt::Value::Sixteenth : nt::Value::ThirtySecond;
    const nt::Page p = page(r, l, i % 3 ? nt::Meter{4, 4} : nt::Meter{6, 8});
    size_t heads = 0;
    for (const auto& bar : p.staves[0].bars)
      for (int v = 0; v < 2; ++v) {
        Tick at = bar.start;
        bool any = false;
        for (const auto& e : bar.events) {
          if (e.voice != v) continue;
          any = true;
          whole = whole && e.start == at;
          at += e.length;
          heads += e.heads.size();
          for (const auto& h : e.heads) whole = whole && !h.tieTo && !h.tieFrom;
        }
        whole = whole && (!any || at == bar.start + bar.length);
      }
    whole = whole && heads == r.size();
  }
  expect(whole, "6: any beat: each hit one head, each voice fills its bars");
}
}  // namespace

int main() {
  testVoices();
  testStems();
  testHeads();
  testStaves();
  testRules();
  testClefs();
  testDrums();
  return finish();
}
