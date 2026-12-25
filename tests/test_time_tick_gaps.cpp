// Gridline - time knobs' magnet ticks (core/TimeKnob.h): an audit of how close a knob's ticks sit on its ring.
// K-477 found linear knobs in seconds whose ticks bunch near zero (Chord Strum: five in the first 8 % of the ring).
// For every built-in plugin's time control (forParam), the ring positions of its magnets (toPos) and the smallest gap
// between two neighbouring ticks. A gap under 8 % of the ring is listed in tests/time_tick_gaps_baseline.txt, which may
// only shrink: a new knob under 8 % fails, and a listed one that is no longer under it fails until it is taken out.
//   gridline_tests_time_tick_gaps                     the check
//   gridline_tests_time_tick_gaps --report <tsv>      every time knob: plugin, param, unit, range, scale, ticks, gap
//   gridline_tests_time_tick_gaps --write-baseline    rewrites the baseline (after a fix)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include "Check.h"
#include "core/PluginInfo.h"
#include "core/TimeKnob.h"

using namespace gl;

namespace {

constexpr double kMinGap = 0.08;
const char* kBaseline = "tests/time_tick_gaps_baseline.txt";

const char* unitName(timeknob::Unit u) {
  switch (u) {
    case timeknob::Unit::Ticks: return "ticks";
    case timeknob::Unit::Steps: return "steps";
    case timeknob::Unit::Ms: return "ms";
    case timeknob::Unit::Seconds: return "s";
    case timeknob::Unit::Beats: return "beats";
    case timeknob::Unit::Hz: return "Hz";
  }
  return "?";
}

struct Row {
  std::string type, plugin, param, unit, scale;
  int index = 0;
  double lo = 0, hi = 0, gap = 1, at = 0, a = 0, b = 0;  // the closest neighbours' values and the first's position
  size_t ticks = 0;
  bool travel = false;  // the spec has its own (log) travel
};

std::vector<Row> scan() {
  std::vector<Row> out;
  for (const PluginInfo& p : pluginCatalog()) {
    for (size_t k = 0; k < p.params.size(); ++k) {
      const ParamDesc& d = p.params[k];
      const auto s = timeknob::forParam(p.type, static_cast<int>(k), 120.0);
      if (!s) continue;
      std::vector<std::pair<double, double>> pos;  // (ring position, value)
      for (double m : s->magnets)
        if (m >= d.min && m <= d.max) pos.push_back({timeknob::toPos(*s, d, m), m});
      if (pos.size() < 2) continue;
      std::sort(pos.begin(), pos.end());
      Row r;
      r.type = p.type, r.plugin = p.name, r.param = d.name, r.index = static_cast<int>(k), r.unit = unitName(s->unit);
      r.scale = d.scale == ParamScale::Linear ? "linear" : "log";
      r.lo = d.min, r.hi = d.max, r.ticks = pos.size(), r.travel = s->offset > 0;
      for (size_t i = 1; i < pos.size(); ++i)
        if (pos[i].first - pos[i - 1].first < r.gap) r.gap = pos[i].first - pos[i - 1].first, r.at = pos[i - 1].first, r.a = pos[i - 1].second, r.b = pos[i].second;
      out.push_back(r);
    }
  }
  return out;
}

std::string key(const Row& r) { return r.type + "\t" + std::to_string(r.index); }

// The general rule (user decision 2026-12-18): a linear knob in seconds from 0 up spanning at least 0.2 s travels
// by the even log curve with a 5 ms offset, like a wide linear one in milliseconds; a knob with that travel keeps
// only ticks at least 8 % of the ring apart (thinned from the top, so the top value keeps its tick).
bool ruleCovers(const ParamDesc& d, const timeknob::Spec& s) {
  if (s.unit == timeknob::Unit::Ms) return s.offset > 0;
  return s.unit == timeknob::Unit::Seconds && d.scale == ParamScale::Linear && d.min >= 0 && d.max - d.min >= 0.2;
}

void testRule() {
  int covered = 0, noTravel = 0, close = 0, topLost = 0, notExact = 0, tenS = 0, tenSWrong = 0;
  for (const PluginInfo& p : pluginCatalog()) {
    for (size_t k = 0; k < p.params.size(); ++k) {
      const ParamDesc& d = p.params[k];
      const auto s = timeknob::forParam(p.type, static_cast<int>(k), 120.0);
      if (!s || !ruleCovers(d, *s)) continue;
      ++covered;
      const double off = s->unit == timeknob::Unit::Seconds ? 0.005 : 5.0;
      if (!(std::fabs(s->offset - off) < 1e-12)) {
        if (noTravel++ < 5) std::printf("# no log travel: %s %s\n", p.name.c_str(), d.name.c_str());
      }
      std::vector<double> pos;
      double top = d.min;
      for (double m : s->magnets)
        if (m >= d.min && m <= d.max) pos.push_back(timeknob::toPos(*s, d, m)), top = std::max(top, m);
      std::sort(pos.begin(), pos.end());
      for (size_t i = 1; i < pos.size(); ++i)
        if (pos[i] - pos[i - 1] < kMinGap - 1e-9) {
          if (close++ < 5) std::printf("# ticks closer than 8 %%: %s %s\n", p.name.c_str(), d.name.c_str());
          break;
        }
      // the top round value in the range keeps its tick
      const std::vector<double> all = s->unit == timeknob::Unit::Seconds ? [&] {
        std::vector<double> v;
        for (double m : timeknob::roundMs(d.min * 1000, d.max * 1000)) v.push_back(m / 1000);
        return v;
      }()
                                                                     : timeknob::roundMs(std::max(d.min, 1.0), d.max);
      if (!all.empty() && std::fabs(all.back() - top) > 1e-12) ++topLost;
      // a tick's value comes back exactly from its position (a drag onto a tick stores the round value)
      for (double m : s->magnets)
        if (timeknob::toValue(*s, d, timeknob::toPos(*s, d, m), false) != m) ++notExact;
      // the user's example: 1 s on a 0-10 s knob points at about 70 % of the ring (ln 201 / ln 2001)
      if (s->unit == timeknob::Unit::Seconds && d.min == 0 && d.max == 10) {
        ++tenS;
        if (std::fabs(timeknob::toPos(*s, d, 1.0) - std::log(201.0) / std::log(2001.0)) > 1e-9) ++tenSWrong;
      }
    }
  }
  std::printf("# the rule covers %d knobs: %d without the log travel, %d with ticks closer than 8 %%, %d lost their top tick, %d ticks not exact\n",
              covered, noTravel, close, topLost, notExact);
  expect(covered >= 270, "the rule covers the seconds and milliseconds knobs of the audit");
  expect(noTravel == 0, "rule: every covered knob travels by the log curve (5 ms offset)");
  expect(close == 0, "rule: every covered knob's ticks are at least 8 % of the ring apart");
  expect(topLost == 0, "rule: the top round value keeps its tick");
  expect(notExact == 0, "rule: every tick's value comes back exactly from its position");
  expect(tenS > 0 && tenSWrong == 0, "rule: 1 s on a 0-10 s knob points at ln 201 / ln 2001 of the ring (about 70 %)");
}

}  // namespace

int main(int argc, char** argv) {
  const std::vector<Row> rows = scan();
  if (argc > 2 && std::string(argv[1]) == "--report") {
    std::ofstream f(argv[2]);
    f << "type\tplugin\tparam_index\tparam\tunit\tscale\tmin\tmax\tticks\tlog_travel\tmin_gap\tat_pos\tbetween\tand\n";
    for (const Row& r : rows)
      f << r.type << '\t' << r.plugin << '\t' << r.index << '\t' << r.param << '\t' << r.unit << '\t' << r.scale << '\t' << r.lo << '\t' << r.hi << '\t'
        << r.ticks << '\t' << (r.travel ? 1 : 0) << '\t' << r.gap << '\t' << r.at << '\t' << r.a << '\t' << r.b << '\n';
    return 0;
  }
  std::set<std::string> under;
  for (const Row& r : rows)
    if (r.gap < kMinGap) under.insert(key(r));
  if (argc > 1 && std::string(argv[1]) == "--write-baseline") {
    std::ofstream f(kBaseline);
    f << "# time knobs whose magnet ticks sit closer than 8 % of the ring (type<TAB>param index); may only shrink\n";
    for (const std::string& k : under) f << k << '\n';
    return 0;
  }
  std::set<std::string> base;
  std::ifstream f(kBaseline);
  for (std::string line; std::getline(f, line);)
    if (!line.empty() && line[0] != '#') base.insert(line);
  expect(rows.size() > 20, "the scan finds the built-in time knobs");
  int added = 0, gone = 0;
  for (const Row& r : rows)
    if (r.gap < kMinGap && !base.count(key(r))) {
      std::printf("# new: %s %s (%s, %g..%g %s): ticks %.3f apart\n", r.plugin.c_str(), r.param.c_str(), r.scale.c_str(), r.lo, r.hi, r.unit.c_str(), r.gap);
      ++added;
    }
  for (const std::string& k : base)
    if (!under.count(k)) {
      std::printf("# no longer under 8 %%: %s (take it out of %s)\n", k.c_str(), kBaseline);
      ++gone;
    }
  expect(added == 0, "no time knob's ticks newly closer than 8 % of the ring");
  expect(gone == 0, "the baseline lists only knobs still under 8 %");
  std::printf("# %zu time knobs, %zu under 8 %%\n", rows.size(), under.size());
  testRule();
  return finish();
}
