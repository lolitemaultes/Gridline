// Gridline — K-560 S2: played timing read as written rhythm (core/Notation.h): triplets, swing, loose playing.
//  1. exact triplets of eighths, quarter + eighth, a rest inside, sixteenths in six; tied into and out of a triplet;
//  2. swung eighths are written straight, the same places among real triplets are triplets;
//  3. loose straight eighths and sixteenths never become triplets, loose triplets stay triplets (fixed seeds);
//  4. no triplets in 6/8, nor with the switch off;  5. rules over random patterns with triplets.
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
constexpr Tick kT = 32, kQ = 96, kH = 192, kW = 384;

std::string text(const nt::Score& sc) {  // as test_k560_notation; "3(" .. ")" around a tuplet
  std::string out;
  static const char* const v = "whqest";
  for (const nt::Bar& b : sc.bars) {
    if (!out.empty()) out += " | ";
    int in = -1;
    bool first = true;
    for (const nt::Event& e : b.events) {
      if (in >= 0 && e.tuplet != in) out += ")";
      if (!first) out += " ";
      if (e.tuplet >= 0 && e.tuplet != in) out += std::to_string(sc.tuplets[static_cast<size_t>(e.tuplet)].number) + "(";
      in = e.tuplet, first = false;
      if (e.barRest) {
        out += "R";
        continue;
      }
      if (e.rest()) out += "r";
      out += v[static_cast<int>(e.value)];
      if (e.dots) out += ".";
      if (std::any_of(e.heads.begin(), e.heads.end(), [](const nt::Head& h) { return h.tieTo; })) out += "~";
    }
    if (in >= 0) out += ")";
  }
  return out;
}
std::vector<Note> seq(std::vector<std::pair<Tick, Tick>> v) {
  std::vector<Note> n;
  for (auto [a, l] : v) n.emplace_back(a, l, 72, 100);
  return n;
}
void is(const std::vector<Note>& n, const char* want, const char* what, nt::Meter m = {4, 4}, nt::Options o = {}) {
  const std::string got = text(nt::write(n, m, kPpq, 0, o));
  if (got != want) std::printf("#   got  %s\n#   want %s\n", got.c_str(), want);
  expect(got == want, what);
}
bool any(const nt::Score& sc) { return !sc.tuplets.empty(); }

void testExact() {
  is(seq({{0, kT}, {kT, kT}, {2 * kT, kT}, {kQ, kQ}, {kH, kH}}), "3(e e e) q h", "1: three eighths in a beat");
  is(seq({{0, 2 * kT}, {2 * kT, kT}, {kQ, kT}, {kQ + kT, 2 * kT}, {kH, kH}}), "3(q e) 3(e q) h", "1: quarter + eighth, both ways");
  is(seq({{0, kT}, {2 * kT, kT}, {kQ, kT}, {kQ + kT, kT}, {kQ + 2 * kT, kT}, {kH, kH}}), "3(e re e) 3(e e e) h", "1: a rest in the middle");
  is(seq({{0, 16}, {16, 16}, {32, 16}, {48, 16}, {64, 16}, {80, 16}, {kQ, kQ}, {kH, kH}}), "6(s s s s s s) q h", "1: six sixteenths");
  is(seq({{0, kT}, {kT, kT}, {2 * kT, kT + kQ}, {kH, kH}}), "3(e e e~) q h", "1: the last one held over the next beat");
  is(seq({{0, kQ + kT}, {kQ + kT, kT}, {kQ + 2 * kT, kT}, {kH, kH}}), "q~ 3(e e e) h", "1: tied into a triplet");
  const nt::Score sc = nt::write(seq({{0, kT}, {kT, kT}, {2 * kT, kT}}), {4, 4}, kPpq, 0);
  expect(sc.tuplets.size() == 1 && sc.tuplets[0].start == 0 && sc.tuplets[0].length == kQ && sc.bars[0].events[0].beam >= 0 &&
             sc.bars[0].events[0].beam == sc.bars[0].events[2].beam && sc.bars[0].events[1].length == kT,
         "1: the triplet covers its beat, is one beam, and its notes last a third");
}

void testSwing() {
  std::vector<std::pair<Tick, Tick>> sw;
  for (Tick b = 0; b < kW; b += kQ) sw.push_back({b, 64}), sw.push_back({b + 64, 32});
  is(seq(sw), "e e e e e e e e", "2: swung eighths are written straight");
  std::vector<std::pair<Tick, Tick>> loose;
  for (Tick b = 0; b < kW; b += kQ) loose.push_back({b, 60}), loose.push_back({b + 60, 36});
  is(seq(loose), "e e e e e e e e", "2: a lighter swing too");
  sw.push_back({32, 32});
  sw[0].second = 32;
  is(seq(sw), "3(e e e) 3(q e) 3(q e) 3(q e)", "2: with a real triplet in the part, the same places are triplets");
}

void testLoose() {
  std::mt19937 rng(5602);
  auto jitter = [&](int j) { return static_cast<int>(rng() % static_cast<unsigned>(2 * j + 1)) - j; };
  int straightWrong = 0, tripletWrong = 0, beats = 0;
  for (int round = 0; round < 200; ++round) {
    std::vector<Note> s, t;
    for (int b = 0; b < 4; ++b) {
      const int k = 2 + 2 * static_cast<int>(rng() % 2);  // eighths or sixteenths
      for (int i = 0; i < k; ++i) s.emplace_back(std::max(0, b * 96 + i * 96 / k + jitter(4)), 96 / k - 4, 72, 100);
      for (int i = 0; i < 3; ++i) t.emplace_back(std::max(0, b * 96 + i * 32 + jitter(4)), 28, 72, 100);
      ++beats;
    }
    straightWrong += static_cast<int>(nt::write(s, {4, 4}, kPpq, 0).tuplets.size());
    tripletWrong += 4 - static_cast<int>(nt::write(t, {4, 4}, kPpq, 0).tuplets.size());
  }
  std::printf("# of %d beats each, played up to 21 ms off at 120: %d straight read as triplets, %d triplets missed\n", beats, straightWrong, tripletWrong);
  expect(straightWrong == 0, "3: loose straight playing never becomes a triplet");
  expect(tripletWrong == 0, "3: loose triplets stay triplets");
}

void testOff() {
  const auto tri = seq({{0, kT}, {kT, kT}, {2 * kT, kT}});
  nt::Options off;
  off.triplets = false;
  expect(!any(nt::write(tri, {4, 4}, kPpq, 0, off)), "4: none with the switch off");
  expect(!any(nt::write(tri, {6, 8}, kPpq, 0)), "4: none in 6/8 (its beat is three already)");
  expect(!any(nt::write(tri, {4, 4}, 100, 0)), "4: none where a beat does not divide by three");
}

void testRules() {
  std::mt19937 rng(77);
  auto pick = [&](int a, int b) { return a + static_cast<int>(rng() % static_cast<unsigned>(b - a + 1)); };
  const nt::Meter meters[] = {{4, 4}, {3, 4}, {2, 4}, {5, 4}, {2, 2}, {1, 4}, {6, 4}};
  bool full = true, once = true, inside = true;
  size_t tuplets = 0;
  for (const nt::Meter& m : meters)
    for (int round = 0; round < 120; ++round) {
      std::vector<Note> n;
      for (int i = pick(1, 30); i > 0; --i) {  // (one draw at a time: the order inside one expression is each compiler's own)
        const Tick at = pick(0, 47) * (round % 3 ? 32 : 16), off = pick(-2, 2) + 2, len = pick(1, 400);
        n.emplace_back(at + off, len, pick(20, 108), 100);
      }
      nt::Options o;
      o.finest = static_cast<nt::Value>(pick(3, 5));
      o.exactLengths = round % 2 == 0;
      const nt::Score sc = nt::write(n, m, kPpq, 768, o);
      tuplets += sc.tuplets.size();
      std::map<size_t, std::vector<const nt::Event*>> chain;
      std::map<int, Tick> sum;
      Tick at = 0;
      for (const auto& b : sc.bars) {
        full = full && b.start == at;
        for (const auto& e : b.events) {
          const Tick w = nt::ticksOf(e.value, e.dots, kPpq);
          full = full && e.start == at && (e.barRest || (e.tuplet >= 0 ? e.length * 3 == w * 2 : e.length == w));
          if (e.tuplet >= 0) {
            const nt::Tuplet& t = sc.tuplets[static_cast<size_t>(e.tuplet)];
            sum[e.tuplet] += e.length;
            inside = inside && e.start >= t.start && e.start + e.length <= t.start + t.length;
          }
          for (const auto& h : e.heads) chain[h.note].push_back(&e);
          at += e.length;
        }
        full = full && at == b.start + b.length;
      }
      for (const auto& [i, len] : sum) inside = inside && len == sc.tuplets[static_cast<size_t>(i)].length;
      inside = inside && sum.size() == sc.tuplets.size();
      once = once && chain.size() == n.size();
      for (const auto& [i, c] : chain)
        for (size_t k = 1; k < c.size(); ++k) once = once && c[k]->start == c[k - 1]->start + c[k - 1]->length;
    }
  std::printf("# %zu tuplets\n", tuplets);
  expect(full, "5: every bar is full, triplets counted at two thirds");
  expect(inside && tuplets > 200, "5: every tuplet is filled by its own events");
  expect(once, "5: every note is written once, as one chain");
}
}  // namespace

int main() {
  testExact();
  testSwing();
  testLoose();
  testOff();
  testRules();
  return finish();
}
