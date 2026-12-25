// Gridline - K-321g (0.8.0): transformation detail and the "recognisable" rule of thumb (ReceiptDetail.h).
#include "ReceiptDetail.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include "I18n.h"
#include "PluginInfo.h"

namespace gl::receipt {

namespace {
constexpr int kPitchBig = 25, kPitchSome = 15, kSpeed = 15, kReversed = 20, kReadShort = 20, kReadSome = 10, kEffect = 10, kEffectsMax = 30;
bool contains(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }
}  // namespace

const std::vector<Deduction>& deductionTable() {
  static const std::vector<Deduction> t = {
      {i18n::N_("pitch moved 7 semitones or more"), kPitchBig},
      {i18n::N_("pitch moved 3 semitones or more"), kPitchSome},
      {i18n::N_("played slower than 0.8 or faster than 1.25 times"), kSpeed},
      {i18n::N_("more than half played backwards"), kReversed},
      {i18n::N_("chopped: reads shorter than 0.25 s on average"), kReadShort},
      {i18n::N_("chopped: reads shorter than 1 s on average"), kReadSome},
      {i18n::N_("each distortion, filter or pitch effect on the way (30 at most)"), kEffect},
  };
  return t;
}

std::string effectCategory(const std::string& type) {
  // Gridline Suite Mini: one role each (by what it does).
  static const std::map<std::string, const char*> mini = {
      {"gl.minishear", "distortion"}, {"gl.minicrumble", "distortion"}, {"gl.miniburn", "distortion"},
      {"gl.miniwarp", "distortion"},  {"gl.minibend", "distortion"},    {"gl.miniscorch", "filter"},
      {"gl.minisieve", "filter"},     {"gl.minirungs", "filter"},       {"gl.minitines", "filter"},
      {"gl.minivowel", "filter"},     {"gl.minichime", "filter"},       {"gl.minibands", "eq"},
      {"gl.minipack", "dynamics"},    {"gl.minipress", "dynamics"},     {"gl.minilatch", "dynamics"},
      {"gl.miniceiling", "dynamics"}, {"gl.minispan", "dynamics"},      {"gl.minipunch", "dynamics"},
      {"gl.minidouble", "modulation"}, {"gl.minijet", "modulation"},    {"gl.miniorbit", "modulation"},
      {"gl.miniclang", "modulation"}, {"gl.minicrowd", "modulation"},   {"gl.minipulse", "modulation"},
      {"gl.minivolley", "delay"},     {"gl.miniecho", "delay"},         {"gl.minivault", "reverb"},
      {"gl.minislide", "pitch"},      {"gl.miniinterval", "pitch"},     {"gl.minihalt", "pitch"},
      {"gl.minirewind", "other"},     {"gl.minitrim", "other"},         {"gl.miniweave", "other"},
      {"gl.miniskew", "other"},       {"gl.minibreadth", "other"},
  };
  if (auto it = mini.find(type); it != mini.end()) return it->second;
  const PluginInfo* p = findPlugin(type);
  if (!p) return "";
  const std::string& c = p->category;
  if (c == "Distortion") return "distortion";
  if (c == "Dynamics") return "dynamics";
  if (c == "Filter") return contains(type, "eq") ? "eq" : "filter";
  if (c == "Modulation") return "modulation";
  if (c == "Pitch") return "pitch";
  if (c == "Delay & reverb") return contains(type, "reverb") || contains(type, "hall") || contains(type, "convolver") ? "reverb" : "delay";
  return "other";
}

void score(Use::Detail& d, double playSeconds) {
  d.reasons.clear();
  d.reasonPoints.clear();
  d.recognisable = -1;
  if (playSeconds <= 0) return;
  int s = 100;
  auto off = [&](int points, const char* why) {
    s -= points;
    d.reasons.push_back(why);
    d.reasonPoints.push_back(points);
  };
  if (d.pitched > 0) {
    const double st = std::max(std::fabs(d.semisMin), std::fabs(d.semisMax));
    if (st >= 7 - 1e-9) off(kPitchBig, deductionTable()[0].what);
    else if (st >= 3 - 1e-9) off(kPitchSome, deductionTable()[1].what);
  }
  if ((d.speedMin > 0 && d.speedMin < 0.8 - 1e-9) || d.speedMax > 1.25 + 1e-9) off(kSpeed, deductionTable()[2].what);
  if (d.reversed > 0.5) off(kReversed, deductionTable()[3].what);
  if (d.avgRead > 0 && d.avgRead < 0.25) off(kReadShort, deductionTable()[4].what);
  else if (d.avgRead > 0 && d.avgRead < 1.0) off(kReadSome, deductionTable()[5].what);
  int fx = 0;
  for (const std::string& e : d.effects)
    if (e == "distortion" || e == "filter" || e == "pitch") ++fx;
  if (fx > 0) {
    const int pts = std::min(kEffectsMax, fx * kEffect);
    off(pts, deductionTable()[6].what);
  }
  d.recognisable = std::max(0, s);
}

const char* level(int r) {
  if (r < 0) return "";
  return r >= 70 ? "high" : r >= 40 ? "medium" : "low";
}

void mergeDetail(Use::Detail& a, double playA, int64_t playsA, const Use::Detail& b, double playB, int64_t playsB) {
  if (b.pitched > 0) {
    a.semisMin = a.pitched > 0 ? std::min(a.semisMin, b.semisMin) : b.semisMin;
    a.semisMax = a.pitched > 0 ? std::max(a.semisMax, b.semisMax) : b.semisMax;
    a.pitched += b.pitched;
  }
  if (b.speedMax > 0) {
    a.speedMin = a.speedMax > 0 ? std::min(a.speedMin, b.speedMin) : b.speedMin;
    a.speedMax = std::max(a.speedMax, b.speedMax);
  }
  const double play = playA + playB;
  a.reversed = play > 0 ? (a.reversed * playA + b.reversed * playB) / play : 0.0;
  a.chops += b.chops;
  const double reads = static_cast<double>(a.chops) + static_cast<double>(playsA + playsB);
  a.avgRead = reads > 0 && play > 0 ? play / reads : 0.0;
  for (const std::string& e : b.effects)
    if (std::find(a.effects.begin(), a.effects.end(), e) == a.effects.end()) a.effects.push_back(e);
}

double overlapSeconds(const std::vector<const Use*>& uses) {
  // Per file the united song seconds it sounds, then a sweep over all files' edges.
  std::map<std::string, Ranges> per;
  for (const Use* u : uses)
    for (const Use::Timed& t : u->timed)
      if (t.b > t.a) per[u->file].push_back(Range{t.a, t.b});
  std::vector<std::pair<double, int>> edges;
  for (auto& [f, r] : per)
    for (const Range& x : unite(r)) edges.push_back({x.a, 1}), edges.push_back({x.b, -1});
  std::sort(edges.begin(), edges.end());  // (an end before a start at the same time: no overlap there)
  double out = 0, at = 0;
  int n = 0;
  for (const auto& [t, d] : edges) {
    if (n >= 2) out += t - at;
    n += d;
    at = t;
  }
  return out;
}

}  // namespace gl::receipt
