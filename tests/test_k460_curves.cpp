// 0.7.9: response curves for macro, LFO and controller links.
//  1. The maths of every curve: endpoints, monotonic where it should be, Steps with 2..32 exact even
//     values (8 is the old curve to the bit), Exponential and S curve at every bend (extremes finite,
//     a bend of 0 is a straight line), the drawn curve between and outside its points.
//  2. A drawn curve's baked table matches its points.
//  3. An older project: opens with the default settings, writes the same text back, its links set the
//     same values as before (the old curve formulas, copied here), MIDI links map the same.
//  4. The file: steps, bend and drawn points round trip on every kind of link; defaults are not written.
//  5. The engine plays each new curve on macro, controller-plugin and LFO links, with no allocation.
//  6. Undo: each curve edit is one step; collaboration: the other person sees a drawn curve and its undo.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <new>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "core/Document.h"
#include "core/LayerRack.h"
#include "core/Lfo.h"
#include "core/Macros.h"
#include "core/Params.h"
#include "core/PluginParams.h"
#include "core/Project.h"
#include "core/Remote.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"

namespace {
std::atomic<bool> gCounting{false};
std::atomic<long> gAllocs{0};
}  // namespace
void* operator new(std::size_t n) {
  if (gCounting.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (gCounting.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;

namespace {

constexpr double kSr = 48000;

bool near(double a, double b, double tol = 1e-6) { return std::fabs(a - b) <= tol; }

// The curves as Gridline 0.7.8 computed them (copied from that version's applyModCurve).
double legacyCurve(int c, double x) {
  x = x < 0 ? 0 : (x > 1 ? 1 : x);
  switch (c) {
    case 0: return x;
    case 1: return 1.0 - x;
    case 2: return std::log1p(x * 99.0) / std::log(100.0);
    case 3: return (std::pow(100.0, x) - 1.0) / 99.0;
    case 4: return x >= 0.5 ? 1.0 : 0.0;
    case 5: return std::min(1.0, std::floor(x * 8.0) / 7.0);
    case 6: return std::min(1.0, x * 2.0);
    case 7: return std::max(0.0, x * 2.0 - 1.0);
    case 8: {
      constexpr double z = 0.1;
      if (std::fabs(x - 0.5) < z * 0.5) return 0.5;
      return x < 0.5 ? x / (1.0 - z) : 0.5 + (x - 0.5 - z * 0.5) / (1.0 - z);
    }
    default: return x;
  }
}

CurveShape withBend(float b) {
  CurveShape s;
  s.bend = b;
  return s;
}
CurveShape withSteps(int n) {
  CurveShape s;
  s.steps = n;
  return s;
}

bool monotonic(ModCurve c, const CurveShape& sh, bool rising = true) {
  double prev = applyModCurve(c, 0.0, sh);
  for (int i = 1; i <= 2000; ++i) {
    const double v = applyModCurve(c, i / 2000.0, sh);
    if (rising ? v < prev - 1e-12 : v > prev + 1e-12) return false;
    prev = v;
  }
  return true;
}

// ---------------------------------------------------------------- 1. maths

void testMaths() {
  const CurveShape def;
  // Every curve from 0 to 1 (Inverted the other way), inside 0..1 everywhere.
  for (int c = 0; c < static_cast<int>(ModCurve::Count); ++c) {
    const ModCurve mc = static_cast<ModCurve>(c);
    if (mc == ModCurve::Formula) continue;
    bool inside = true;
    for (int i = 0; i <= 400; ++i) {
      const double v = applyModCurve(mc, i / 400.0, def);
      inside = inside && std::isfinite(v) && v >= 0 && v <= 1;
    }
    char b[96];
    std::snprintf(b, sizeof b, "%s stays inside 0..1", modCurveName(mc));
    expect(inside, b);
    const double y0 = applyModCurve(mc, 0, def), y1 = applyModCurve(mc, 1, def);
    std::snprintf(b, sizeof b, "%s endpoints (%.3f, %.3f)", modCurveName(mc), y0, y1);
    expect(mc == ModCurve::Inverted ? (y0 == 1 && y1 == 0) : (y0 == 0 && y1 == 1), b);
  }
  // Monotonic rise (Inverted falls).
  for (ModCurve c : {ModCurve::Linear, ModCurve::Log, ModCurve::InvLog, ModCurve::Switch, ModCurve::Steps, ModCurve::FirstHalf,
                     ModCurve::LastHalf, ModCurve::DeadZone}) {
    char b[96];
    std::snprintf(b, sizeof b, "%s rises", modCurveName(c));
    expect(monotonic(c, def), b);
  }
  expect(monotonic(ModCurve::Inverted, def, false), "Inverted falls");
  // The old one-argument form and the old curves are what they were.
  bool same = true;
  for (int c = 0; c <= static_cast<int>(ModCurve::DeadZone); ++c)
    for (int i = 0; i <= 1000; ++i) {
      const double x = i / 1000.0;
      same = same && applyModCurve(static_cast<ModCurve>(c), x) == legacyCurve(c, x) &&
             applyModCurve(static_cast<ModCurve>(c), x, def) == legacyCurve(c, x);
    }
  expect(same, "the curves from before give the same values to the bit (default settings)");

  // Steps: N even values, exactly k / (N - 1).
  bool stepsExact = true, stepsCount = true, stepsRise = true;
  for (int n = kCurveMinSteps; n <= kCurveMaxSteps; ++n) {
    const CurveShape sh = withSteps(n);
    std::set<double> seen;
    for (int i = 0; i <= 5000; ++i) {
      const double v = applyModCurve(ModCurve::Steps, i / 5000.0, sh);
      seen.insert(v);
      bool hit = false;
      for (int k = 0; k < n; ++k) hit = hit || v == static_cast<double>(k) / static_cast<double>(n - 1);
      stepsExact = stepsExact && hit;
    }
    stepsCount = stepsCount && static_cast<int>(seen.size()) == n;
    stepsRise = stepsRise && monotonic(ModCurve::Steps, sh);
  }
  expect(stepsExact, "Steps: every output is exactly k / (N - 1), N = 2..32");
  expect(stepsCount, "Steps: exactly N different values over the travel");
  expect(stepsRise, "Steps rise for every N");
  expect(applyModCurve(ModCurve::Steps, 0.5, withSteps(2)) == 1.0 && applyModCurve(ModCurve::Steps, 0.49, withSteps(2)) == 0.0,
         "Steps 2 is a switch at half way");
  {
    bool eight = true;
    for (int i = 0; i <= 1000; ++i) eight = eight && applyModCurve(ModCurve::Steps, i / 1000.0, withSteps(8)) == legacyCurve(5, i / 1000.0);
    expect(eight, "Steps 8 is the old 8 steps curve to the bit");
  }
  expect(applyModCurve(ModCurve::Steps, 0.7, withSteps(1)) == applyModCurve(ModCurve::Steps, 0.7, withSteps(2)) &&
             applyModCurve(ModCurve::Steps, 0.7, withSteps(99)) == applyModCurve(ModCurve::Steps, 0.7, withSteps(32)),
         "a step count outside 2..32 is clamped");

  // Exponential and S curve at every bend.
  bool finite = true, rise = true, ends = true;
  for (ModCurve c : {ModCurve::Exp, ModCurve::SCurve})
    for (float b : {-1.0f, -0.999f, -0.5f, -1e-7f, 0.0f, 1e-7f, 0.25f, 0.5f, 1.0f, -7.0f, 7.0f}) {
      const CurveShape sh = withBend(b);
      for (int i = 0; i <= 400; ++i) {
        const double v = applyModCurve(c, i / 400.0, sh);
        finite = finite && std::isfinite(v) && v >= 0 && v <= 1;
      }
      rise = rise && monotonic(c, sh);
      ends = ends && applyModCurve(c, 0, sh) == 0 && applyModCurve(c, 1, sh) == 1;
    }
  expect(finite, "Exponential and S curve: finite and inside 0..1 at every bend, extremes too");
  expect(rise, "Exponential and S curve rise at every bend");
  expect(ends, "Exponential and S curve run from 0 to 1 at every bend");
  bool straight = true;
  for (int i = 0; i <= 100; ++i)
    straight = straight && near(applyModCurve(ModCurve::Exp, i / 100.0, withBend(0)), i / 100.0, 1e-9) &&
               near(applyModCurve(ModCurve::SCurve, i / 100.0, withBend(0)), i / 100.0, 1e-9);
  expect(straight, "a bend of 0 is a straight line");
  expect(applyModCurve(ModCurve::Exp, 0.5, withBend(0.5f)) < 0.3 && applyModCurve(ModCurve::Exp, 0.5, withBend(-0.5f)) > 0.7,
         "Exponential: a positive bend rises late, a negative one early");
  expect(applyModCurve(ModCurve::Exp, 0.5, withBend(1)) < applyModCurve(ModCurve::Exp, 0.5, withBend(0.5f)), "more bend, later rise");
  expect(near(applyModCurve(ModCurve::SCurve, 0.5, withBend(0.7f)), 0.5, 1e-12) && near(applyModCurve(ModCurve::SCurve, 0.5, withBend(-0.7f)), 0.5, 1e-12),
         "S curve passes the middle");
  expect(applyModCurve(ModCurve::SCurve, 0.25, withBend(0.6f)) < 0.2 && applyModCurve(ModCurve::SCurve, 0.75, withBend(0.6f)) > 0.8,
         "S curve: a positive bend is flat at the ends, steep in the middle");
  expect(applyModCurve(ModCurve::SCurve, 0.25, withBend(-0.6f)) > 0.3 && applyModCurve(ModCurve::SCurve, 0.75, withBend(-0.6f)) < 0.7,
         "S curve: a negative bend is steep at the ends, flat in the middle");
  bool symmetric = true;
  for (int i = 0; i <= 100; ++i) {
    const double x = i / 100.0;
    symmetric = symmetric && near(applyModCurve(ModCurve::SCurve, x, withBend(0.8f)) + applyModCurve(ModCurve::SCurve, 1 - x, withBend(0.8f)), 1.0, 1e-9);
  }
  expect(symmetric, "S curve is symmetric about the middle");
  expect(!std::isnan(applyModCurve(ModCurve::Exp, -3.0, withBend(1))) && applyModCurve(ModCurve::Exp, -3.0, withBend(1)) == 0 &&
             applyModCurve(ModCurve::SCurve, 5.0, withBend(-1)) == 1,
         "inputs outside 0..1 are clamped");

  // The drawn curve between and outside its points.
  CurveShape d;
  d.points = {{0.2f, 0.1f, 0.0f, kLfoPointCurve}, {0.4f, 0.5f, 0.0f, kLfoPointStep}, {0.6f, 0.9f, 0.0f, kLfoPointSmooth}, {0.9f, 0.3f, 0.0f, kLfoPointCurve}};
  expect(near(applyModCurve(ModCurve::Drawn, 0.0, d), 0.1f) && near(applyModCurve(ModCurve::Drawn, 0.1, d), 0.1f), "drawn: before the first point, its value");
  expect(near(applyModCurve(ModCurve::Drawn, 1.0, d), 0.3f) && near(applyModCurve(ModCurve::Drawn, 0.95, d), 0.3f), "drawn: after the last point, its value");
  expect(near(applyModCurve(ModCurve::Drawn, 0.3, d), 0.3, 1e-6), "drawn: a straight line between two points");
  expect(near(applyModCurve(ModCurve::Drawn, 0.45, d), 0.5f) && near(applyModCurve(ModCurve::Drawn, 0.599, d), 0.5f), "drawn: a step holds its value");
  expect(near(applyModCurve(ModCurve::Drawn, 0.75, d), 0.6, 1e-6) && applyModCurve(ModCurve::Drawn, 0.62, d) > 0.89,
         "drawn: a smooth line is flat at both points and half way in the middle");
  CurveShape bent;
  bent.points = {{0.0f, 0.0f, 0.8f, kLfoPointCurve}, {1.0f, 1.0f, 0.0f, kLfoPointCurve}};
  expect(applyModCurve(ModCurve::Drawn, 0.5, bent) < 0.2, "drawn: a bent line rises late");
  expect(near(applyModCurve(ModCurve::Drawn, 0.37, CurveShape{}), 0.37, 1e-9), "drawn with no points: a straight line");
  expect(modCurveLabel(ModCurve::Steps, withSteps(12)) == "Steps (12)" && std::string(modCurveName(ModCurve::Exp)) == "Exponential" &&
             std::string(modCurveName(ModCurve::SCurve)) == "S curve" && std::string(modCurveName(ModCurve::Drawn)) == "Drawn",
         "the curves' names");
}

// ---------------------------------------------------------------- 2. the drawn curve's table

void testTable() {
  std::vector<LfoPoint> pts = {{0.0f, 0.0f, -0.5f, kLfoPointCurve}, {0.25f, 0.75f, 0.0f, kLfoPointSmooth}, {0.5f, 0.25f, 0.0f, kLfoPointStep},
                               {0.75f, 1.0f, 0.4f, kLfoPointCurve}, {1.0f, 0.5f, 0.0f, kLfoPointCurve}};
  CurveTable t{};
  buildCurveTable(pts, t);
  bool match = true;
  for (int i = 0; i <= kCurveTableSize; ++i)
    match = match && t[static_cast<size_t>(i)] == static_cast<float>(drawnCurveAt(pts.data(), static_cast<int>(pts.size()), static_cast<double>(i) / kCurveTableSize));
  expect(match, "every table entry is the curve at its place");
  bool atPoints = true;
  for (const LfoPoint& p : pts) atPoints = atPoints && near(curveTableAt(t, p.x), p.y, 1e-6);
  expect(atPoints, "the table passes through every point");
  double worst = 0;
  CurveShape sh;
  sh.points = pts;
  for (int i = 0; i <= 3000; ++i) {
    const double x = i / 3000.0;
    if (std::fabs(x - 0.75) < 1.0 / kCurveTableSize) continue;  // (the step's edge falls between two entries)
    worst = std::max(worst, std::fabs(applyModCurve(ModCurve::Drawn, x, sh, &t) - applyModCurve(ModCurve::Drawn, x, sh)));
  }
  std::printf("# table against points: worst %.6f\n", worst);
  expect(worst < 0.02, "the engine's table follows the points between its entries");
  CurveTable flat{};
  buildCurveTable({}, flat);
  expect(flat[0] == 0.0f && flat[kCurveTableSize] == 1.0f && near(flat[128], 0.5, 1e-7), "no points: the table is a straight line");
  // normalizeCurveShape: clamped, sorted, at most 32 points, one per place.
  CurveShape n;
  n.steps = 400, n.bend = -9;
  for (int i = 0; i < 50; ++i) n.points.push_back({1.2f - i * 0.03f, i % 2 ? 2.0f : -1.0f, 3.0f, 7});
  n.points.push_back(n.points.back());
  normalizeCurveShape(n);
  bool sorted = true, inside = true;
  for (size_t i = 0; i < n.points.size(); ++i) {
    const LfoPoint& p = n.points[i];
    inside = inside && p.x >= 0 && p.x <= 1 && p.y >= 0 && p.y <= 1 && p.curve >= -1 && p.curve <= 1 && p.kind <= kLfoPointStep;
    if (i) sorted = sorted && n.points[i - 1].x < p.x;
  }
  expect(n.steps == kCurveMaxSteps && n.bend == -1.0f && n.points.size() <= static_cast<size_t>(kCurveMaxPoints) && !n.points.empty() && sorted && inside,
         "normalizeCurveShape clamps the steps, bend and points");
  const std::vector<LfoPoint> fromExp = curvePointsFrom(ModCurve::Exp, withBend(0.5f));
  bool follows = fromExp.size() >= 2 && fromExp.size() <= static_cast<size_t>(kCurveMaxPoints);
  CurveShape fe;
  fe.points = fromExp;
  for (int i = 0; i <= 50 && follows; ++i)
    follows = near(applyModCurve(ModCurve::Drawn, i / 50.0, fe), applyModCurve(ModCurve::Exp, i / 50.0, withBend(0.5f)), 0.03);
  expect(follows, "a new drawn curve starts from the curve it replaces");
}

// ---------------------------------------------------------------- the rig

struct Rig {
  Song s = makeEmptySong();
  ObjectId lead = kNoId, pad = kNoId, track = kNoId;
  Rig() {
    lead = add("Lead", "gl.synth");
    pad = add("Pad", "gl.synth");
    track = s.mixer[1].id;
    s.mixer[1].slots[0].plugin = defaultPluginState("gl.filter");
    s.mixer[1].slots[1].plugin = defaultPluginState("gl.delay");
    s.channel(lead)->mixerTrack = track;
    s.tempo = 120;
  }
  ObjectId add(const std::string& name, const std::string& type) {
    Channel c;
    c.id = s.allocateId();
    c.name = name;
    c.plugin = defaultPluginState(type);
    c.mixerTrack = s.masterId();
    s.channels.push_back(c);
    return c.id;
  }
};

std::shared_ptr<const Program> run(const Song& s, AudioEngine& eng, ProgramBuilder& pb, int blocks = 2) {
  eng.setProgram(pb.build(s));
  std::vector<float> l(512), r(512);
  for (int b = 0; b < blocks; ++b) eng.process(l.data(), r.data(), 512);
  return eng.program();
}

std::string fixturePath() {
  for (const char* p : {"tests/fixtures/k460_old_links.gridline.json", "../tests/fixtures/k460_old_links.gridline.json", "../../tests/fixtures/k460_old_links.gridline.json"})
    if (std::ifstream(p)) return p;
  return std::string(GL_SOURCE_DIR) + "/tests/fixtures/k460_old_links.gridline.json";
}

// ---------------------------------------------------------------- 3. an older project

void testOldProject() {
  std::ifstream f(fixturePath());
  std::stringstream ss;
  ss << f.rdbuf();
  const std::string text = ss.str();
  expect(!text.empty(), "the 0.7.8 project is there (tests/fixtures/k460_old_links.gridline.json)");
  Json j;
  Song s;
  expect(jsonParse(text, j) && songFromJson(j, s), "it opens");
  bool defaults = !s.modLinks.empty() && !s.links.empty();
  for (const auto& l : s.modLinks) defaults = defaults && l.curveShape.isDefault();
  for (const auto& l : s.links) defaults = defaults && l.curveShape.isDefault();
  expect(defaults, "every link opens with the curve settings it always had");
  {
    // Every key the file was saved with comes back as it was (the links among them, which must not
    // gain any curve keys). Later versions may add top-level keys they always write so that older
    // files are told apart (as slidesByColour, clipLoops, slidesVelocity): those are listed, not failed.
    const Json back = songToJson(s);
    bool same = back.is(Json::Type::Object) && j.is(Json::Type::Object);
    for (const auto& [key, v] : j.object) {
      const Json* b = back.find(key);
      if (!b || jsonStringify(*b) != jsonStringify(v)) {
        same = false;
        std::printf("# key %s differs\n", key.c_str());
      }
    }
    for (const auto& [key, v] : back.object)
      if (!j.find(key)) std::printf("# a newer always-written key: %s = %s\n", key.c_str(), jsonStringify(v).c_str());
    expect(same, "every key it was saved with is written back exactly (links and mod links included)");
  }
  // Its links set the same values as before: the old curves with the macros at several places.
  ProgramBuilder pb;
  AudioEngine eng(kSr);
  bool same = true;
  int checked = 0;
  for (double mv : {0.0, 0.13, 0.5, 0.77, 1.0}) {
    Song t = s;
    for (auto& c : t.channels) c.macros[0].value = static_cast<float>(mv);
    for (auto& m : t.mixer) m.macros[0].value = static_cast<float>(mv);
    const auto p = run(t, eng, pb, 3);
    for (const auto& l : t.modLinks) {
      if (l.sourceSlot != kLayerMacroSlot || l.curve == ModCurve::Formula) continue;
      const ParamId pid{l.owner, l.index};
      const auto d = describeParam(t, pid);
      double shown = 0;
      if (!d || !pb.modulatedValue(pid, shown)) {
        same = false;
        continue;
      }
      const double src = static_cast<float>(mv);  // (the macro's value is a float, as the engine reads it)
      const double in = l.invert ? 1.0 - src : src;
      double y = legacyCurve(static_cast<int>(l.curve), in);
      y = y < 0 ? 0 : (y > 1 ? 1 : y);
      const double want = d->fromNormalized(l.min + y * (l.max - l.min));
      if (static_cast<float>(shown) != static_cast<float>(want)) {
        std::printf("# %s at %.2f: %.9f, was %.9f\n", modCurveName(l.curve), mv, shown, want);
        same = false;
      }
      ++checked;
    }
  }
  std::printf("# %d link values compared\n", checked);
  expect(same && checked >= 40, "the old project's links set the same values as before, to the bit");
  // Its MIDI links map the same.
  bool midi = true;
  for (const auto& l : s.links)
    for (int i = 0; i <= 127; ++i) {
      const double u = i / 127.0;
      double want = legacyCurve(static_cast<int>(l.curve), l.invert ? 1.0 - u : u);
      if (l.curve == ModCurve::Formula) continue;
      midi = midi && remoteCurve(l, u) == want;
    }
  expect(midi, "the old project's MIDI links map the same");
}

// ---------------------------------------------------------------- 4. the file

void testFile() {
  Rig r;
  Document d(r.s);
  const ParamId a = channelPluginParam(r.lead, pp::SynOsc1Level), b = slotParam(r.track, 0, 0), c = slotMixParam(r.track, 1);
  expect(macro::link(d, a, r.lead, 0) && macro::link(d, b, r.track, 1), "two macro links");
  CurveShape drawn;
  drawn.points = {{0.0f, 0.2f, 0.3f, kLfoPointCurve}, {0.5f, 0.9f, 0.0f, kLfoPointSmooth}, {0.8f, 0.4f, 0.0f, kLfoPointStep}};
  d.editModLink(a, "curve", [&](ModLink& x) { x.curve = ModCurve::Drawn, x.curveShape = drawn; });
  d.editModLink(b, "curve", [&](ModLink& x) { x.curve = ModCurve::Steps, x.curveShape.steps = 12; });
  const ObjectId lf = lfo::addNew(d);
  expect(lfo::link(d, lf, c, 0.3f), "an LFO link");
  d.editLfoLink(lf, c, "curve", [](ModLink& x) { x.curve = ModCurve::Exp, x.curveShape.bend = -0.35f; });
  Song s = d.song();
  ControllerLink m;
  m.cc = 74, m.owner = a.owner, m.index = a.index, m.curve = ModCurve::SCurve, m.curveShape.bend = 0.9f;
  s.links.push_back(m);
  ControllerLink m2 = m;
  m2.cc = 75, m2.curve = ModCurve::Drawn, m2.curveShape = drawn, m2.owner = b.owner, m2.index = b.index;
  s.links.push_back(m2);
  Song back;
  expect(songFromJson(songToJson(s), back), "save and load");
  const ModLink* la = findModLink(back, a.owner, a.index);
  const ModLink* lb = findModLink(back, b.owner, b.index);
  const ModLink* lc = findLfoLink(back, lf, c.owner, c.index);
  expect(la && la->curve == ModCurve::Drawn && la->curveShape == drawn, "a macro link's drawn curve round trips");
  expect(lb && lb->curve == ModCurve::Steps && lb->curveShape.steps == 12, "a step count round trips");
  expect(lc && lc->curve == ModCurve::Exp && lc->curveShape.bend == -0.35f, "an LFO link's bend round trips");
  expect(back.links.size() == 2 && back.links[0].curve == ModCurve::SCurve && back.links[0].curveShape.bend == 0.9f &&
             back.links[1].curveShape == drawn,
         "MIDI links' curves round trip");
  // Defaults are not written.
  const std::string txt = jsonStringify(songToJson(Rig().s));
  Rig plain;
  Document pd(plain.s);
  macro::link(pd, a, plain.lead, 0);
  const std::string t2 = jsonStringify(songToJson(pd.song()));
  expect(t2.find("curveSteps") == std::string::npos && t2.find("curveBend") == std::string::npos && t2.find("curvePoints") == std::string::npos,
         "a link with the default curve settings writes none of them");
  (void)txt;
}

// ---------------------------------------------------------------- 5. the engine

void testEngine() {
  Rig r;
  Document d(r.s);
  const ParamId a = channelPluginParam(r.lead, pp::SynOsc1Level), b = slotParam(r.track, 0, 0), c = slotMixParam(r.track, 1);
  macro::link(d, a, r.lead, 0);
  macro::link(d, b, r.track, 0);
  d.editModLink(a, "c", [](ModLink& x) { x.min = 0, x.max = 1, x.curve = ModCurve::SCurve, x.curveShape.bend = 0.8f; });
  CurveShape drawn;
  drawn.points = {{0.0f, 0.9f, 0.0f, kLfoPointCurve}, {0.5f, 0.1f, 0.0f, kLfoPointSmooth}, {1.0f, 0.6f, 0.0f, kLfoPointCurve}};
  d.editModLink(b, "c", [&](ModLink& x) { x.min = 0, x.max = 1, x.curve = ModCurve::Drawn, x.curveShape = drawn; });
  SongLfo k;
  k.depth = 0, k.offset = 0.4f;  // a constant 0.4 (bipolar): the unit value 0.7
  const ObjectId lf = d.addLfo(k);
  lfo::link(d, lf, c, 0.3f);
  d.editLfoLink(lf, c, "c", [](ModLink& x) { x.mode = kModAbsolute, x.min = 0, x.max = 1, x.curve = ModCurve::Steps, x.curveShape.steps = 4; });
  ProgramBuilder pb;
  AudioEngine eng(kSr);
  bool okA = true, okB = true;
  for (double mv : {0.0, 0.2, 0.31, 0.5, 0.8, 1.0}) {
    d.setParam(layerMacroParam(r.lead, 0), mv, false);
    d.setParam(layerMacroParam(r.track, 0), mv, false);
    const auto p = run(d.song(), eng, pb, 3);
    const Song& s = d.song();
    const ParamDesc da = *describeParam(s, a), db = *describeParam(s, b);
    const auto& ch = p->channels[static_cast<size_t>(s.channelIndex(r.lead))];
    const auto& mx = p->mixer[static_cast<size_t>(s.mixerIndex(r.track))];
    CurveShape sa;
    sa.bend = 0.8f;
    okA = okA && near(ch.live.params[pp::SynOsc1Level], da.fromNormalized(applyModCurve(ModCurve::SCurve, mv, sa)), 1e-5);
    okB = okB && near(mx.slots[0].live.params[0], db.fromNormalized(applyModCurve(ModCurve::Drawn, mv, drawn)), 0.01);
  }
  expect(okA, "a macro link plays its S curve");
  expect(okB, "a macro link plays its drawn curve");
  const auto p = run(d.song(), eng, pb, 3);
  const auto& mx = p->mixer[static_cast<size_t>(d.song().mixerIndex(r.track))];
  expect(near(mx.slots[1].mix, 2.0 / 3.0, 1e-4), "an LFO link plays its 4 steps (0.7 in: the third of four values)");
}

void testNoAllocation() {
  Rig r;
  Document d(r.s);
  const ParamId a = channelPluginParam(r.lead, pp::SynOsc1Level), b = slotParam(r.track, 0, 0), c = slotMixParam(r.track, 1);
  macro::link(d, a, r.lead, 0);
  macro::link(d, b, r.track, 0);
  CurveShape drawn;
  drawn.points = {{0.0f, 0.9f, 0.0f, kLfoPointCurve}, {0.5f, 0.1f, 0.0f, kLfoPointSmooth}, {1.0f, 0.6f, 0.0f, kLfoPointStep}};
  d.editModLink(a, "c", [&](ModLink& x) { x.curve = ModCurve::Drawn, x.curveShape = drawn; });
  d.editModLink(b, "c", [](ModLink& x) { x.curve = ModCurve::Exp, x.curveShape.bend = -1; });
  for (int k = 0; k < 3; ++k) {
    SongLfo l;
    l.shape = static_cast<LfoShape>(k);
    const ObjectId id = d.addLfo(l);
    lfo::link(d, id, k == 0 ? c : k == 1 ? mixerParam(r.track, MixerParam::Pan) : channelPluginParam(r.pad, pp::SynOsc1Level), 0.2f);
  }
  const auto lfos = d.song().lfos;
  d.editLfoLink(lfos[0].id, c, "c", [&](ModLink& x) { x.curve = ModCurve::Drawn, x.curveShape = drawn; });
  d.editLfoLink(lfos[1].id, mixerParam(r.track, MixerParam::Pan), "c", [](ModLink& x) { x.curve = ModCurve::SCurve; });
  d.editLfoLink(lfos[2].id, channelPluginParam(r.pad, pp::SynOsc1Level), "c", [](ModLink& x) { x.curve = ModCurve::Steps, x.curveShape.steps = 5; });
  ProgramBuilder pb;
  AudioEngine eng(kSr);
  eng.setMode(PlayMode::Song);
  eng.setProgram(pb.build(d.song()));
  eng.play();
  std::vector<float> l(256), rr(256);
  for (int k = 0; k < 8; ++k) eng.process(l.data(), rr.data(), 256);
  gAllocs = 0;
  gCounting = true;
  for (int k = 0; k < 64; ++k) eng.process(l.data(), rr.data(), 256);
  gCounting = false;
  if (gAllocs.load() != 0) std::printf("# %ld allocations while playing\n", gAllocs.load());
  expect(gAllocs.load() == 0, "no allocation while drawn, bent and stepped curves play");
  eng.stop();
}

// ---------------------------------------------------------------- 6. undo, MIDI links, collaboration

void testUndo() {
  Rig r;
  Document d(r.s);
  const ParamId a = channelPluginParam(r.lead, pp::SynOsc1Level);
  macro::link(d, a, r.lead, 0);
  const size_t u0 = d.history().position();
  d.editModLink(a, "change macro curve", [](ModLink& x) { x.curve = ModCurve::Exp; });
  d.editModLink(a, "bend macro curve", [](ModLink& x) { x.curveShape.bend = 0.2f; }, 77);
  d.editModLink(a, "bend macro curve", [](ModLink& x) { x.curveShape.bend = -0.4f; }, 77);
  d.endGesture();
  expect(d.history().position() == u0 + 2, "picking a curve and a bend drag are one step each");
  d.undo();
  const ModLink* l = findModLink(d.song(), a.owner, a.index);
  expect(l && l->curve == ModCurve::Exp && l->curveShape.bend == kCurveDefaultBend, "undo takes the whole bend drag back");
  d.undo();
  l = findModLink(d.song(), a.owner, a.index);
  expect(l && l->curve == ModCurve::Linear, "undo takes the curve back");
  d.editModLink(a, "c", [](ModLink& x) { x.curveShape.steps = 900, x.curveShape.bend = 3; });
  l = findModLink(d.song(), a.owner, a.index);
  expect(l && l->curveShape.steps == kCurveMaxSteps && l->curveShape.bend == 1.0f, "an edit is clamped");
}

void testRemote() {
  ControllerLink l;
  l.curve = ModCurve::Steps;
  l.curveShape.steps = 4;
  bool four = true;
  for (int i = 0; i <= 127; ++i) {
    const double v = remoteCurve(l, i / 127.0);
    four = four && (v == 0 || v == 1.0 / 3.0 || v == 2.0 / 3.0 || v == 1);
  }
  expect(four, "a MIDI link with 4 steps sends four values");
  l.curve = ModCurve::Drawn;
  l.curveShape.points = {{0.0f, 1.0f, 0.0f, kLfoPointCurve}, {1.0f, 0.0f, 0.0f, kLfoPointCurve}};
  expect(near(remoteCurve(l, 0.25), 0.75, 1e-6), "a MIDI link follows its drawn curve");
  RemoteMapper rm;
  MidiMessage msg;
  msg.status = 0xB0, msg.d1 = 1, msg.d2 = 32;
  ControllerLink cc;
  cc.cc = 1, cc.curve = ModCurve::Exp;
  double out = -1;
  rm.process(cc, msg, 0.0, &out);
  const double first = out;
  cc.curveShape.bend = -0.5f;
  rm.process(cc, msg, first, &out);
  expect(out > first + 0.2, "changing the bend changes what the control sends");
  expect(near(rm.lastInput(cc), 32.0 / 127.0, 1e-6), "the mapper keeps the control's last position (for the preview's dot)");
}

void testCollab() {
  using namespace sim;
  Clock clock;
  Net net(460);
  Peer a, b;
  a.label = "Alex";
  b.label = "Sam";
  a.id = crypto::Identity::generate();
  b.id = crypto::Identity::generate();
  Rig r;
  a.doc.reset(r.s);
  a.folder = tmpDir("k460_a");
  b.folder = tmpDir("k460_b");
  std::string err;
  a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
  net.add(&a);
  b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
  a.s->admitMember(memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  settle(net, {&a, &b}, clock);
  expect(b.s && b.s->ready(), "the collaborator joins");
  const ParamId t = channelPluginParam(r.lead, pp::SynOsc1Level);
  macro::link(a.doc, t, r.lead, 0);
  settle(net, {&a, &b}, clock);
  CurveShape drawn;
  drawn.points = {{0.0f, 0.1f, 0.0f, kLfoPointCurve}, {0.3f, 0.8f, -0.4f, kLfoPointSmooth}, {0.7f, 0.5f, 0.0f, kLfoPointStep}, {1.0f, 1.0f, 0.0f, kLfoPointCurve}};
  a.doc.editModLink(t, "draw macro curve", [&](ModLink& x) { x.curve = ModCurve::Drawn, x.curveShape = drawn; });
  settle(net, {&a, &b}, clock);
  const ModLink* lb = findModLink(b.doc.song(), t.owner, t.index);
  expect(lb && lb->curve == ModCurve::Drawn && lb->curveShape.points == drawn.points, "the other person sees the drawn curve, every point");
  a.doc.undo();
  settle(net, {&a, &b}, clock);
  lb = findModLink(b.doc.song(), t.owner, t.index);
  expect(lb && lb->curve == ModCurve::Linear && lb->curveShape.points.empty(), "and its undo");
  b.doc.editModLink(t, "steps", [](ModLink& x) { x.curve = ModCurve::Steps, x.curveShape.steps = 5; });
  settle(net, {&a, &b}, clock);
  const ModLink* la = findModLink(a.doc.song(), t.owner, t.index);
  expect(la && la->curve == ModCurve::Steps && la->curveShape.steps == 5, "a step count goes the other way too");
  expect(songText(a) == songText(b), "both sides end with the same project");
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 2 && std::string(argv[1]) == "--write-old-fixture") {
    // How tests/fixtures/k460_old_links.gridline.json was made (with Gridline 0.7.8's file code): every
    // old curve on a macro link, an inverted one, an LFO link and MIDI links.
    Rig r;
    Document d(r.s);
    for (int c = 0; c <= static_cast<int>(ModCurve::Formula); ++c) {
      const ParamId p = c < 5 ? channelPluginParam(r.lead, static_cast<uint32_t>(c)) : slotParam(r.track, 0, static_cast<uint32_t>(c - 5));
      macro::link(d, p, c < 5 ? r.lead : r.track, 0);
      d.editModLink(p, "c", [c](ModLink& x) {
        x.curve = static_cast<ModCurve>(c), x.min = 0.1f, x.max = 0.85f, x.invert = c == 3;
        if (x.curve == ModCurve::Formula) x.formula = "input^2";
      });
    }
    for (int c = 0; c < 5; ++c) {
      const ParamId p = channelPluginParam(r.pad, static_cast<uint32_t>(c));
      macro::link(d, p, r.pad, 0);
      d.editModLink(p, "c", [c](ModLink& x) { x.curve = static_cast<ModCurve>(c + 4), x.min = 0.9f, x.max = 0.2f; });
    }
    const ObjectId lf = lfo::addNew(d);
    lfo::link(d, lf, slotMixParam(r.track, 1), 0.3f);
    d.editLfoLink(lf, slotMixParam(r.track, 1), "c", [](ModLink& x) { x.curve = ModCurve::Steps; });
    Song s = d.song();
    for (int c = 0; c <= static_cast<int>(ModCurve::DeadZone); ++c) {
      ControllerLink m;
      m.cc = 20 + c, m.owner = r.pad, m.index = channelPluginParam(r.pad, static_cast<uint32_t>(10 + c)).index, m.curve = static_cast<ModCurve>(c), m.invert = c == 2;
      s.links.push_back(m);
    }
    std::ofstream(argv[2]) << jsonStringify(songToJson(s));
    return 0;
  }
  testMaths();
  testTable();
  testOldProject();
  testFile();
  testEngine();
  testNoAllocation();
  testUndo();
  testRemote();
  testCollab();
  return finish();
}
