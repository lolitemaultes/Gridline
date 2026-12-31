// Gridline - K-541 Furrow (gl.furrow): the four LFOs and their links. The data (PluginState::data, JSON) and its reader
// and writer for the UI thread; what the audio thread gets of it (ModAux, read-only); and the modulator that turns the
// parameters into this tick's values. (While K-476's shared layer is not in plugins, the fields are those of SongLfo.)
//
// {"v":1, "lfo":[{"pts":[[x, y, curve, kind], ..], "grid":[columns, rows]}, ..4], "links":[{"id", "lfo", "param", "amount",
// "up"}, ..], "keep":[section, ..]}. No points: a sine. Unknown keys stay as they are.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "../../core/Json.h"
#include "../../core/Lfo.h"
#include "../../core/PluginInfo.h"
#include "../../engine/Generators.h"
#include "furrow.h"

namespace gl::packs::furrow {

inline constexpr int kMaxLinks = 32;

// The parameters an LFO can move. (An LFO can move another one's rate, phase and offset, not its own.)
constexpr bool canModulate(int p) {
  switch (p) {
    case FwRate: case FwPhase: case FwStereo: case FwCount: case FwFocus: case FwPinch: case FwSharp: case FwSpacing: case FwSkew:
    case FwOffset: case FwSpread: case FwFbAmount: case FwFbTime: case FwFbDamp: case FwLowFreq: case FwHighFreq: case FwWet: case FwMix: case FwOut:
    case FwFiCutoff: case FwFiReso: case FwFiDrive: case FwFiTrack: case FwFiSpread: case FwFiMix: case FwDrDrive: case FwDrTone: case FwDrBias:
    case FwDrOut: case FwDrMix: case FwSpDepth: case FwSpLift: case FwSpTame: case FwSpOut: case FwSpMix: case FwEqLoFreq: case FwEqLoGain:
    case FwEqBellFreq: case FwEqBellGain: case FwEqBellQ: case FwEqHiFreq: case FwEqHiGain: case FwEqOut: return true;
    default: break;
  }
  if (p < FwLfo0 || p >= FwParamCount) return false;
  const int f = (p - FwLfo0) % FwLfoStride;
  return f == LfRate || f == LfPhase || f == LfOffset;
}
constexpr bool canLink(int lfo, int p) { return lfo >= 0 && lfo < kLfos && canModulate(p) && !(p >= FwLfo0 && (p - FwLfo0) / FwLfoStride == lfo); }

struct ModLink {
  int id = 0;           // stays with the link; > 0, never used twice in a plugin's data while the link exists
  int lfo = 0, param = 0;
  float amount = 0.25f; // -1..1 of the knob's whole way
  bool up = false;      // the knob's value is the bottom of the swing, not its middle
};
struct ModData {
  std::array<std::vector<LfoPoint>, kLfos> points;       // empty: a sine
  std::array<std::array<int, 2>, kLfos> grid{};          // columns, rows of the drawing; 0: as it opens
  std::vector<ModLink> links;
  std::vector<std::string> keep;                         // the sections Random leaves alone
  Json rest = Json::makeObject();                        // what this version does not know
};

inline ModData readMod(const std::string& data) {
  ModData m;
  Json j;
  if (data.empty() || !jsonParse(data, j) || !j.is(Json::Type::Object)) return m;
  if (const Json* a = j.find("lfo"); a && a->is(Json::Type::Array))
    for (size_t i = 0; i < std::min<size_t>(kLfos, a->array.size()); ++i) {
      const Json& l = a->array[i];
      if (const Json* pts = l.find("pts"); pts && pts->is(Json::Type::Array))
        for (const Json& p : pts->array) {
          if (m.points[i].size() >= static_cast<size_t>(kLfoMaxPoints)) break;
          auto at = [&](size_t k, double lo, double hi) {
            const double v = p.array.size() > k && p.array[k].is(Json::Type::Number) ? p.array[k].number : 0;
            return v >= lo ? std::min(v, hi) : lo;  // (NaN: lo)
          };
          m.points[i].push_back({static_cast<float>(at(0, 0, 1)), static_cast<float>(at(1, -1, 1)), static_cast<float>(at(2, -1, 1)), static_cast<uint8_t>(at(3, 0, kLfoPointStep))});
        }
      if (const Json* g = l.find("grid"); g && g->array.size() >= 2)
        for (size_t k = 0; k < 2; ++k) m.grid[i][k] = std::clamp(jsonInt<int>(g->array[k].number), 0, 64);
    }
  int top = 0;
  if (const Json* a = j.find("links"); a && a->is(Json::Type::Array)) {
    for (const Json& l : a->array) {
      ModLink k;
      k.lfo = jsonInt<int>(l.num("lfo", -1)), k.param = jsonInt<int>(l.num("param", -1));
      if (m.links.size() >= static_cast<size_t>(kMaxLinks) || !canLink(k.lfo, k.param)) continue;
      const double amount = l.num("amount", 0.25);
      k.amount = amount >= -1 ? static_cast<float>(std::min(amount, 1.0)) : -1;
      const Json* up = l.find("up");
      k.up = up && up->is(Json::Type::Bool) && up->boolean;
      k.id = std::clamp(jsonInt<int>(l.num("id")), 0, 1 << 30);
      for (const ModLink& o : m.links)
        if (o.id == k.id) k.id = 0;
      top = std::max(top, k.id);
      m.links.push_back(k);
    }
    for (ModLink& k : m.links)
      if (k.id == 0) k.id = ++top;
  }
  if (const Json* a = j.find("keep"); a && a->is(Json::Type::Array))
    for (const Json& k : a->array)
      if (k.is(Json::Type::String)) m.keep.push_back(k.str);
  m.rest = std::move(j);
  return m;
}

inline std::string writeMod(const ModData& m) {
  Json j = m.rest;
  j.object["v"] = Json::makeNumber(1);
  Json lfos = Json::makeArray();
  const Json* old = m.rest.find("lfo");
  for (size_t i = 0; i < static_cast<size_t>(kLfos); ++i) {
    Json l = old && i < old->array.size() && old->array[i].is(Json::Type::Object) ? old->array[i] : Json::makeObject();
    Json pts = Json::makeArray(), grid = Json::makeArray();
    for (const LfoPoint& p : m.points[i]) {
      Json q = Json::makeArray();
      for (double v : {static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(p.curve), static_cast<double>(p.kind)}) q.array.push_back(Json::makeNumber(v));
      pts.array.push_back(std::move(q));
    }
    for (int v : m.grid[i]) grid.array.push_back(Json::makeNumber(v));
    l.object["pts"] = std::move(pts), l.object["grid"] = std::move(grid);
    lfos.array.push_back(std::move(l));
  }
  j.object["lfo"] = std::move(lfos);
  Json links = Json::makeArray();
  for (const ModLink& k : m.links) {
    Json l = Json::makeObject();
    for (auto [key, v] : {std::pair<const char*, double>{"id", k.id}, {"lfo", k.lfo}, {"param", k.param}, {"amount", static_cast<double>(k.amount)}}) l.object[key] = Json::makeNumber(v);
    l.object["up"].type = Json::Type::Bool, l.object["up"].boolean = k.up;
    links.array.push_back(std::move(l));
  }
  j.object["links"] = std::move(links);
  Json keep = Json::makeArray();
  for (const std::string& k : m.keep) keep.array.push_back(Json::makeString(k));
  if (m.keep.empty()) j.object.erase("keep");
  else j.object["keep"] = std::move(keep);
  return jsonCompact(j);
}

// ---- what the audio thread gets ----
struct ModAux final : AuxData {
  std::array<lfo::DrawnTable, kLfos> table{};
  std::array<bool, kLfos> drawn{}, used{};  // used: it moves something
  struct Link {
    int lfo = 0, param = 0;
    double amount = 0;
    bool up = false;
  };
  std::array<Link, kMaxLinks> links{};
  int count = 0;
  std::array<int, kMaxLinks> target{};      // every linked parameter once
  std::array<const ParamDesc*, kMaxLinks> desc{};  // (the catalogue's, which lives as long as the program)
  int targets = 0;
};
inline std::shared_ptr<const ModAux> buildModAux(const std::string& data) {
  auto a = std::make_shared<ModAux>();
  const ModData m = readMod(data);
  const PluginInfo* info = findPlugin("gl.furrow");
  for (size_t i = 0; i < static_cast<size_t>(kLfos); ++i)
    if (!m.points[i].empty()) {
      SongLfo l;
      l.shape = LfoShape::Drawn, l.points = m.points[i];
      lfo::buildTable(l, a->table[i]);
      a->drawn[i] = true;
    }
  if (info && info->params.size() == static_cast<size_t>(FwParamCount))
    for (const ModLink& k : m.links) {
      a->links[static_cast<size_t>(a->count++)] = {k.lfo, k.param, static_cast<double>(k.amount), k.up};
      a->used[static_cast<size_t>(k.lfo)] = true;
      const auto end = a->target.begin() + a->targets;
      if (std::find(a->target.begin(), end, k.param) != end) continue;
      a->desc[static_cast<size_t>(a->targets)] = &info->params[static_cast<size_t>(k.param)];
      a->target[static_cast<size_t>(a->targets++)] = k.param;
    }
  return a;
}

// ---- the modulator ----
class Modulator {
 public:
  void reset() {
    lfos_ = {};
    was_.fill(false), before_.fill(false);
    playing_ = false;
    first_ = true;
  }
  // The values of this tick: v (all parameters, as set) with the links added, as they are at the tick's end. `song`: where the
  // song is then, in beats and seconds (playing only). Linked parameters glide here, not in the engine.
  void tick(const ModAux* a, std::array<double, FwParamCount>& v, double seconds, double tempo, bool playing, double beats, double songSeconds, bool hit, bool note) {
    if (!a || a->count == 0) {
      reset();
      first_ = false;  // (a link that comes later glides in)
      return;
    }
    // Which parameters are linked now; one that was not starts from where it stands.
    std::array<bool, FwParamCount> now{};
    const double glide = 1 - std::exp(-seconds / 0.020), quick = 1 - std::exp(-seconds / 0.002), calm = 1 - std::exp(-seconds / 0.015);
    auto move = [&](bool lfos) {
      for (int i = 0; i < a->targets; ++i) {
        const auto p = static_cast<size_t>(a->target[static_cast<size_t>(i)]);
        if ((p >= static_cast<size_t>(FwLfo0)) != lfos) continue;
        double sum = 0;
        for (int k = 0; k < a->count; ++k) {
          const ModAux::Link& l = a->links[static_cast<size_t>(k)];
          if (l.param != static_cast<int>(p) || !on(v, l.lfo)) continue;
          const double out = lfos_[static_cast<size_t>(l.lfo)].out;
          sum += l.amount * (l.up ? 0.5 * (out + 1) : out);
        }
        const ParamDesc& d = *a->desc[static_cast<size_t>(i)];
        const double at = d.toNormalized(v[p]);
        if (!was_[p]) base_[p] = at, moved_[p] = first_ ? sum : 0;
        base_[p] += (at - base_[p]) * glide;
        if (std::fabs(at - base_[p]) < 1e-7) base_[p] = at;
        moved_[p] += (sum - moved_[p]) * (p == FwFbTime || p == FwOffset || p == FwCount ? calm : quick);  // (a time that jumps squeals)
        now[p] = true;
        v[p] = d.fromNormalized(std::clamp(base_[p] + moved_[p], 0.0, 1.0));
      }
    };
    move(true);  // (an LFO that moves another is heard there one tick later)
    was_ = now;
    for (int i = 0; i < kLfos; ++i)
      if (a->used[static_cast<size_t>(i)]) advance(*a, i, v, seconds, tempo, playing, beats, songSeconds, hit, note);
      else lfos_[static_cast<size_t>(i)].at = -1;
    now.fill(false);
    std::copy(was_.begin() + FwLfo0, was_.end(), now.begin() + FwLfo0);
    was_ = before_;
    move(false);
    was_ = before_ = now;
    playing_ = playing;
    first_ = false;
  }
  bool moves(int p) const { return was_[static_cast<size_t>(p)]; }
  double out(int i) const { return lfos_[static_cast<size_t>(i)].out; }
  double at(int i) const { return lfos_[static_cast<size_t>(i)].at; }

 private:
  struct State {
    double phase = 0, out = 0;  // phase: cycles since the last restart
    double at = -1;             // the place in the drawing, 0 .. 1; -1: moves nothing
    bool begun = false;
  };
  static double get(const std::array<double, FwParamCount>& v, int i, LfoField f) { return v[static_cast<size_t>(lfoParam(i, f))]; }
  static bool on(const std::array<double, FwParamCount>& v, int i) { return get(v, i, LfOn) >= 0.5; }

  void advance(const ModAux& a, int i, const std::array<double, FwParamCount>& v, double seconds, double tempo, bool playing, double beats, double songSeconds, bool hit, bool note) {
    State& s = lfos_[static_cast<size_t>(i)];
    const bool sync = get(v, i, LfClock) >= 0.5;
    const double cycle = lfo::rateBeats(static_cast<int>(get(v, i, LfNote)), static_cast<int>(get(v, i, LfFeel)));
    const double hz = sync ? tempo / 60.0 / cycle : get(v, i, LfRate);
    const int restart = static_cast<int>(get(v, i, LfRestart));
    s.phase += hz * seconds;
    if (restart == RestartSong && playing && (sync || !playing_ || !moves(lfoParam(i, LfRate)))) s.phase = sync ? beats / cycle : songSeconds * hz;  // (a rate that moves has no place of its own in the song)
    if ((restart == RestartHits && hit) || (restart == RestartNotes && note)) s.phase = 0;
    const bool once = get(v, i, LfPlay) >= 0.5;
    if (!once && s.phase >= 1024) s.phase -= 1024;
    double x = s.phase;
    if (once) x = std::clamp(x, 0.0, 1 - 1.0 / lfo::kTableSize);
    x += get(v, i, LfPhase) / 360.0;
    s.at = x - std::floor(x);
    const float raw = lfo::shapeValue(a.drawn[static_cast<size_t>(i)] ? LfoShape::Drawn : LfoShape::Sine, x, 0, 0.5f, 1, 1, &a.table[static_cast<size_t>(i)]);
    const double out = std::clamp(static_cast<double>(raw) + get(v, i, LfOffset), -1.0, 1.0), ms = get(v, i, LfSmooth);
    s.out = !s.begun || ms < 0.01 ? out : s.out + (out - s.out) * (1 - std::exp(-seconds * 1000 / ms));
    s.begun = true;
  }

  std::array<State, kLfos> lfos_{};
  std::array<bool, FwParamCount> was_{}, before_{};
  std::array<double, FwParamCount> base_{}, moved_{};
  bool first_ = true, playing_ = false;
};

}  // namespace gl::packs::furrow
