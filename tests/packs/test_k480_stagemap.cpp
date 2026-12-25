// K-480 S4: the round (360 degree) stage's maths (core/StageMap.h RoundGeo, layoutRound and the words).
//  - polar <-> screen round trips: every angle (0 front at the top, + right, clockwise) and distance;
//  - behind the listener is +-180, the sides +-90, front 0;
//  - snapping (Ctrl: 15 degrees), turning with the keys (wraps through 180);
//  - hit testing: a point on the listener is not a place; no token at any angle or distance covers the
//    listener; tokens stay inside the circle;
//  - the angle words (C, L30, R110, Behind) the panel and the Tracker show;
//  - Spread out round the circle (the front half first, the order kept) and Arrange by sound round it
//    (drums and bass in front at the centre, effects behind, pads round the sides, never two on one point).
#include <cmath>
#include <string>
#include "../Check.h"
#include <algorithm>
#include <vector>
#include "core/StageArrange.h"
#include "core/StageMap.h"

using namespace gl;
using namespace gl::stage;

namespace {

void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }

double angleGap(double a, double b) {
  double d = std::fmod(std::fabs(a - b), 360.0);
  return d > 180.0 ? 360.0 - d : d;
}

void testLayout() {
  const RoundGeo g = layoutRound(0, 40, 1200, 840, 1.0f, 8);
  check(g.radius > 300 && g.radius <= 400, "the circle fills the body's height (radius " + std::to_string(g.radius) + ")");
  check(std::fabs(g.cx - 600) < 1 && std::fabs(g.cy - 440) < 1, "the listener at the body's centre");
  const RoundGeo wide = layoutRound(0, 0, 500, 2000, 1.0f, 8);
  check(wide.radius <= 250, "a tall narrow body: the circle fits its width");
  const RoundGeo hi = layoutRound(0, 40, 2400, 1640, 2.0f, 8);
  check(std::fabs(hi.radius - 2 * g.radius) < 2.0f && std::fabs(hi.token(0, 0).w() - 2 * g.token(0, 0).w()) < 0.5f, "200 %: twice the size");
}

void testRoundTrip() {
  const RoundGeo g = layoutRound(0, 40, 1200, 840, 1.0f, 8);
  double worstA = 0, worstD = 0;
  for (int k = -180; k < 180; k += 5)
    for (double d : {0.0, 0.25, 0.5, 0.75, 1.0}) {
      const Pt p = g.at(k, d);
      double az = 0, dd = 0;
      g.polarOf(p.x, p.y, az, dd);
      worstA = std::max(worstA, angleGap(az, k));
      worstD = std::max(worstD, std::fabs(dd - d));
    }
  check(worstA < 0.05 && worstD < 1e-3, "polar -> screen -> polar: every angle and distance (worst " + std::to_string(worstA) + " deg)");
  const Pt front = g.at(0, 0.5), right = g.at(90, 0.5), behind = g.at(180, 0.5), left = g.at(-90, 0.5);
  check(front.y < g.cy && std::fabs(front.x - g.cx) < 0.5f, "0: straight up (front)");
  check(right.x > g.cx && std::fabs(right.y - g.cy) < 0.5f, "+90: right");
  check(left.x < g.cx && behind.y > g.cy, "-90 left, 180 below (behind)");
  check(g.at(0, 1).y < g.at(0, 0).y, "further is further from the listener");
}

void testBehind() {
  const RoundGeo g = layoutRound(0, 40, 1200, 840, 1.0f, 8);
  double az = 0, d = 0;
  g.polarOf(g.cx, g.cy + g.radius * 0.7f, az, d);
  check(angleGap(az, 180) < 0.01 && az >= -180 && az <= 180, "a drop straight below the listener: 180 (behind)");
  g.polarOf(g.cx - 1.0f, g.cy + g.radius * 0.7f, az, d);
  check(az < -179 && az >= -180, "just left of behind: -179.x");
  g.polarOf(g.cx + g.radius * 5, g.cy, az, d);
  check(d == 1.0 && angleGap(az, 90) < 0.01, "outside the circle: the far ring, same angle");
  g.polarOf(g.cx, g.cy - 2.0f, az, d);
  check(d == 0.0, "on the listener: the nearest distance");
}

void testSnap() {
  check(snapAzimuth(7.4, 15) == 0 && snapAzimuth(8, 15) == 15 && snapAzimuth(-172, 15) == -165 && snapAzimuth(173, 15) == 180, "Ctrl: 15 degree steps");
  check(snapAzimuth(-178, 15) == 180, "-180 is shown as 180");
  check(turnAzimuth(178, 5) == -177 && turnAzimuth(-178, -5) == 177 && turnAzimuth(10, -5) == 5, "keys turn through behind");
}

void testHits() {
  for (float s : {1.0f, 2.0f}) {
    const RoundGeo g = layoutRound(0, 40, 1200 * s, 40 + 800 * s, s, 30);
    const Rect lis = g.listener();
    bool clear = true, insideAll = true;
    for (int k = -180; k < 180; k += 3)
      for (double d = 0; d <= 1.0001; d += 0.125) {
        const Rect t = g.token(k, d);
        clear = clear && overlapArea(t, lis) == 0.0f;
        for (Pt c : {Pt{t.x0, t.y0}, Pt{t.x1, t.y0}, Pt{t.x0, t.y1}, Pt{t.x1, t.y1}})
          insideAll = insideAll && std::hypot(c.x - g.cx, c.y - g.cy) <= g.radius + 1.0f;
      }
    check(clear, "no token at any angle or distance covers the listener (" + std::to_string(s) + "x)");
    check(insideAll, "tokens stay inside the circle (" + std::to_string(s) + "x)");
    check(g.onListener(g.cx, g.cy) && !g.onListener(g.at(180, 0.5).x, g.at(180, 0.5).y), "the listener is hit, the floor behind it is not");
    check(g.inside(g.at(135, 1).x, g.at(135, 1).y) && !g.inside(g.cx + g.radius + 3 * s, g.cy), "inside: the circle");
  }
}

void testSeparate() {
  const RoundGeo g = layoutRound(0, 112, 1440, 700, 1.0f, 8);
  std::vector<double> az, d;
  for (int k = 0; k < 8; ++k) az.push_back(-150 + 30 * k), d.push_back(0);
  az.push_back(az[3]), d.push_back(0);  // two tracks on one spot
  const std::vector<double> out = separateRound(g, az, d, 4.0f);
  bool apart = out.size() == az.size(), near = apart;
  for (size_t i = 0; apart && i < out.size(); ++i) {
    near = near && angleGap(out[i], az[i]) <= 45.0;
    for (size_t j = i + 1; j < out.size(); ++j) apart = apart && overlapArea(g.token(out[i], d[i]).grown(1.0f), g.token(out[j], d[j])) == 0.0f;
  }
  check(apart, "the nearest ring, eight tracks 30 degrees apart and two on one spot: shown without overlapping");
  check(near, "each shown within 45 degrees of its place");
  const std::vector<double> wide = {-120, 0, 120}, dw = {0.5, 0.5, 0.5};
  check(separateRound(g, wide, dw, 4.0f) == wide, "tracks already apart: shown where they are");
  check(g.rNear >= g.radius * 0.35f, "the nearest ring a third of the way out (room round the listener)");
}

// Coordinator zoom check (12-18): in a narrow mixer (800x700, radius 179) eight tracks round the nearest
// ring came out closer than 4 px (one under the selected ring). fitRound turns them apart and, where the
// ring is too small, shrinks the tokens until every face is gap apart; the places are untouched.
void testFit() {
  RoundGeo g = layoutRound(337, 116, 727, 506, 1.0f, 8);
  check(g.radius > 170 && g.radius < 190, "the narrow circle (radius " + std::to_string(g.radius) + ")");
  std::vector<double> az, d;
  for (int k = 0; k < 8; ++k) az.push_back(-150 + 30 * k), d.push_back(0);
  const std::vector<double> az0 = az;
  const float gap = 8.0f;  // 4 px, and 4 px for a selection ring
  check(roundClashes(g, separateRound(g, az, d, gap), d, gap) > 0, "turning apart alone leaves tokens closer than the gap there");
  const std::vector<double> out = fitRound(g, az, d, gap);
  check(roundClashes(g, out, d, gap) == 0, "fitted: every face at least the gap from every other");
  check(g.tokenScale < 1.0f && g.tokenScale >= 0.6f, "the tokens shrank to fit (scale " + std::to_string(g.tokenScale) + ")");
  check(az == az0, "the places are untouched (display only)");
  bool order = true;
  for (size_t i = 1; i < out.size(); ++i) order = order && wrapAzimuth(out[i] - out[i - 1]) > 0;
  check(order, "the order round the circle is kept");
  RoundGeo wide = layoutRound(0, 112, 1440, 700, 1.0f, 3);
  const std::vector<double> w3 = {-120, 0, 120}, d3 = {0.5, 0.5, 0.5};
  check(fitRound(wide, w3, d3, gap) == w3 && wide.tokenScale == 1.0f, "room to spare: as placed, full size");
}

// K-480 S9: separateRound keeps each token's point instead of working every pair out afresh (128 tokens
// cost 66 ms a frame before). The answer must not move by a bit: the reference below is the first version,
// word for word, and both must agree exactly on crowded and sparse rings, at both scales and several gaps.
std::vector<double> separateRef(const RoundGeo& g, const std::vector<double>& az, const std::vector<double>& depth, float gap) {
  std::vector<double> out = az;
  const size_t n = std::min(az.size(), depth.size());
  const float side = g.side() + gap;
  for (int pass = 0; pass < 24; ++pass) {
    bool moved = false;
    for (size_t i = 0; i < n; ++i)
      for (size_t j = i + 1; j < n; ++j) {
        const Pt a = g.at(out[i], depth[i]), b = g.at(out[j], depth[j]);
        if (std::fabs(a.x - b.x) >= side || std::fabs(a.y - b.y) >= side) continue;
        const double r = std::max(1.0f, (g.rOf(depth[i]) + g.rOf(depth[j])) * 0.5f);
        double d = wrapAzimuth(out[j] - out[i]);
        if (d == 0) d = j > i ? 1e-6 : -1e-6;
        const double step = (static_cast<double>(side) / r) * 180.0 / 3.14159265358979323846 * 0.25;
        out[i] = wrapAzimuth(out[i] - (d > 0 ? step : -step));
        out[j] = wrapAzimuth(out[j] + (d > 0 ? step : -step));
        moved = true;
      }
    if (!moved) break;
  }
  return out;
}
void testSeparateSame() {
  unsigned seed = 12345;
  auto rnd = [&seed] {
    seed = seed * 1664525u + 1013904223u;
    return static_cast<double>(seed >> 8) / static_cast<double>(1u << 24);
  };
  int same = 0, cases = 0;
  for (int n : {2, 8, 24, 64, 128})
    for (float scale : {1.0f, 2.0f})
      for (float gap : {0.0f, 4.0f, 8.0f})
        for (int k = 0; k < 3; ++k) {
          RoundGeo g = layoutRound(0, 0, 600.0f * scale, 400.0f * scale, scale, n);
          std::vector<double> az(static_cast<size_t>(n)), d(static_cast<size_t>(n));
          for (int i = 0; i < n; ++i) {
            az[static_cast<size_t>(i)] = k == 2 ? 30.0 : -180.0 + 360.0 * rnd();  // k 2: every token on one spot
            d[static_cast<size_t>(i)] = std::round(rnd() * 4.0) / 4.0;
          }
          ++cases;
          if (separateRound(g, az, d, gap) == separateRef(g, az, d, gap)) ++same;
        }
  check(same == cases, ("separateRound gives exactly the first version's places (" + std::to_string(same) + " of " + std::to_string(cases) + ")").c_str());
}

void testWords() {
  check(aroundShort(0) == "C" && aroundShort(2) == "C" && aroundShort(-30) == "L30" && aroundShort(110) == "R110" && aroundShort(180) == "B" &&
             aroundShort(-179.6) == "B",
         "short angle words: C, L30, R110, B");
  check(aroundWords(0) == "Front" && aroundWords(180) == "Behind" && aroundWords(90) == "Right" && aroundWords(-90) == "Left" &&
             aroundWords(30) == "Front right" && aroundWords(-135) == "Behind left",
         "plain angle words");
}

void testSpreadRound() {
  // One alone goes in front; a pair splits the front half; seven share it evenly.
  const std::vector<double> one = spreadRound({120.0});
  check(one.size() == 1 && std::fabs(one[0]) < 1e-9, "spread: one track goes in front");
  const std::vector<double> two = spreadRound({10.0, -170.0});
  check(two.size() == 2 && std::fabs(two[0] - 45.0) < 1e-9 && std::fabs(two[1] + 45.0) < 1e-9,
        "spread: two split the front half, the one further left (from behind, clockwise) on the left");
  std::vector<double> seven = {170, -100, 30, 0, -20, 95, 60};
  const std::vector<double> s7 = spreadRound(seven);
  bool front = true, even = true;
  std::vector<double> sorted = s7;
  std::sort(sorted.begin(), sorted.end());
  for (double a : s7) front = front && a > -90.0 && a < 90.0;
  for (size_t k = 1; k < sorted.size(); ++k) even = even && std::fabs((sorted[k] - sorted[k - 1]) - 180.0 / 7.0) < 1e-9;
  check(front && even, "spread: seven share the front half evenly");
  // The order round the circle is kept: -100 is leftmost, 170 (just short of behind, right) rightmost.
  check(s7[1] == sorted.front() && s7[0] == sorted.back(), "spread: the order round the circle is kept");
  // More than seven: evenly all the way round, gaps of 360/n.
  std::vector<double> nine;
  for (int k = 0; k < 9; ++k) nine.push_back(-170.0 + 37.0 * k);
  std::vector<double> s9 = spreadRound(nine);
  std::sort(s9.begin(), s9.end());
  bool round = s9.size() == 9;
  for (size_t k = 1; k < s9.size(); ++k) round = round && std::fabs((s9[k] - s9[k - 1]) - 40.0) < 1e-9;
  check(round && s9.front() > -180.0 && s9.back() <= 180.0, "spread: nine go evenly all the way round");
  check(spreadRound({}).empty(), "spread: none, nothing");
}

void testArrangeRound() {
  const std::vector<Role> roles = {Role::Kick, Role::Bass, Role::Snare, Role::Pad, Role::Pad, Role::Fx, Role::LeadVocal, Role::Hats,
                                   Role::Strings, Role::Loop, Role::Unknown, Role::Kick};
  const std::vector<RoundPos> at = arrangeRoundByRole(roles);
  check(at.size() == roles.size(), "arrange: one place per track");
  check(std::fabs(at[0].az) <= 15.0 && std::fabs(at[1].az) <= 15.0, "arrange: kick and bass in front at the centre");
  check(std::fabs(at[2].az) <= 30.0, "arrange: the snare in front");
  check(angleGap(at[5].az, 180.0) <= 40.0, "arrange: effects behind");
  check(std::fabs(at[3].az) >= 60.0 && std::fabs(at[3].az) <= 130.0 && std::fabs(at[4].az) >= 60.0 && std::fabs(at[4].az) <= 130.0 &&
            (at[3].az > 0) != (at[4].az > 0),
        "arrange: two pads round the sides, one each side");
  check(at[6].depth < at[0].depth && std::fabs(at[6].az) <= 10.0, "arrange: the lead vocal nearest, in front");
  check(std::fabs(at[9].az) > 110.0, "arrange: a loop behind the sides");
  bool apart = true, inRange = true;
  for (size_t i = 0; i < at.size(); ++i) {
    inRange = inRange && at[i].az > -180.0 && at[i].az <= 180.0 && at[i].depth >= 0.0 && at[i].depth <= 1.0;
    for (size_t j = i + 1; j < at.size(); ++j) apart = apart && !(angleGap(at[i].az, at[j].az) < 6.0 && std::fabs(at[i].depth - at[j].depth) < 0.05);
  }
  check(apart, "arrange: never two on one point (the second kick steps round)");
  check(inRange, "arrange: every angle in (-180, 180] and every distance in 0..1");
  // Many of one role: all placed, all apart.
  const std::vector<RoundPos> fx = arrangeRoundByRole(std::vector<Role>(14, Role::Fx));
  bool fxApart = fx.size() == 14;
  for (size_t i = 0; i < fx.size(); ++i)
    for (size_t j = i + 1; j < fx.size(); ++j) fxApart = fxApart && !(angleGap(fx[i].az, fx[j].az) < 6.0 && std::fabs(fx[i].depth - fx[j].depth) < 0.05);
  check(fxApart, "arrange: fourteen effects all find their own places");
}

void testSpots() {
  check(sameSpotRound(40.0, 0.3, 40.4, 0.31), "spot: within a degree and a step of distance is one spot");
  check(!sameSpotRound(40.0, 0.3, 42.0, 0.3) && !sameSpotRound(40.0, 0.3, 40.0, 0.4), "spot: two degrees or a distance apart are two");
  check(sameSpotRound(179.8, 0.5, -179.7, 0.5), "spot: behind, either side of 180, is one spot");
  const std::vector<double> az = {30, -90, 30.5, 180, -179.5, 30}, d = {0.2, 0.2, 0.2, 0.9, 0.9, 0.6};
  const std::vector<size_t> m0 = spotMatesRound(az, d, 0), m3 = spotMatesRound(az, d, 3), m1 = spotMatesRound(az, d, 1);
  check(m0 == std::vector<size_t>({0, 2}), "spot mates: the two at 30 degrees near (not the far one at 30)");
  check(m3 == std::vector<size_t>({3, 4}), "spot mates: the two behind");
  check(m1 == std::vector<size_t>({1}), "spot mates: one alone is its own spot");
  check(spotMatesRound(az, d, 9).empty(), "spot mates: out of range, none");
}

}  // namespace

int main() {
  testLayout();
  testRoundTrip();
  testBehind();
  testSnap();
  testHits();
  testSeparate();
  testFit();
  testSeparateSame();
  testWords();
  testSpreadRound();
  testArrangeRound();
  testSpots();
  return finish();
}
