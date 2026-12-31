// Gridline - K-541 Furrow (gl.furrow): the sections of its window as Random and the locks see them, and Random itself.
//
// A lock keeps a section's values, its kept shapes and the links to its knobs. The locks are the instance's own: they
// are saved with the song (the data's "keep"), a preset neither has nor changes them. The trigger is not a sound of
// its own and stays as it is.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "../../core/ClampSafe.h"
#include "furrow_mod.h"

namespace gl::packs::furrow {

enum Section { SecMotion = 0, SecNotches, SecComb, SecFeedback, SecBands, SecOutput, SecFilter, SecDrive, SecSpan, SecEq, SecLfos, kSections, SecNone = kSections };
inline constexpr const char* kSectionIds[kSections] = {"motion", "notches", "comb", "feedback", "bands", "output", "filter", "drive", "span", "eq", "lfos"};

constexpr int sectionOf(int p) {
  return p < 0 || p >= FwParamCount ? SecNone
         : p <= FwStereo            ? SecMotion
         : p <= FwSkew              ? SecNotches
         : p <= FwSpread            ? SecComb
         : p <= FwFbDc              ? SecFeedback
         : p <= FwSlope             ? SecBands
         : p <= FwOut               ? SecOutput
         : p == FwOrder             ? SecNone  // (of all four effects: it stays while one of them is locked)
         : p <= FwFiMix             ? SecFilter
         : p <= FwDrMix             ? SecDrive
         : p <= FwSpMix             ? SecSpan
         : p <= FwEqOut             ? SecEq
         : p <= FwTrFollow          ? SecNone
                                    : SecLfos;
}

inline bool locked(const ModData& m, int section) {
  return section >= 0 && section < kSections && std::find(m.keep.begin(), m.keep.end(), kSectionIds[section]) != m.keep.end();
}
inline void setLocked(ModData& m, int section, bool on) {
  if (section < 0 || section >= kSections || locked(m, section) == on) return;
  if (on) m.keep.push_back(kSectionIds[section]);
  else m.keep.erase(std::remove(m.keep.begin(), m.keep.end(), kSectionIds[section]), m.keep.end());
}
inline bool allLocked(const ModData& m) {
  for (int s = 0; s < kSections; ++s)
    if (!locked(m, s)) return false;
  return true;
}

class Dice {
 public:
  explicit Dice(uint32_t seed) : x_(seed * 0x9E3779B97F4A7C15ull + 0x2545F4914F6CDD1Dull) {}
  double roll() {  // 0 .. 1
    x_ ^= x_ >> 12, x_ ^= x_ << 25, x_ ^= x_ >> 27;
    return static_cast<double>((x_ * 0x2545F4914F6CDD1Dull) >> 11) / 9007199254740992.0;
  }
  bool one(double odds) { return roll() < odds; }
  double in(double a, double b) { return a + (b - a) * roll(); }
  double log(double a, double b) { return a * std::pow(b / a, roll()); }
  int pick(int n) { return std::min(static_cast<int>(roll() * n), n - 1); }
  double sign() { return one(0.5) ? 1 : -1; }

 private:
  uint64_t x_;
};

// Every section without a lock gets new values; false (and nothing changed) when all are locked.
inline bool randomise(PluginState& st, uint32_t seed) {
  const PluginInfo* info = findPlugin("gl.furrow");
  ModData m = readMod(st.data);
  if (!info || allLocked(m)) return false;
  Dice d(seed);
  std::vector<float> v(static_cast<size_t>(FwParamCount));
  for (size_t k = 0; k < v.size(); ++k) v[k] = static_cast<float>(info->params[k].def);
  auto set = [&](int k, double x) { v[static_cast<size_t>(k)] = static_cast<float>(gl::clampSafe(x, info->params[static_cast<size_t>(k)].min, info->params[static_cast<size_t>(k)].max)); };

  set(FwMode, d.one(0.25));
  if (d.one(0.4)) set(FwClock, 1), set(FwNote, 1 + d.pick(7)), set(FwDirection, d.pick(2));
  set(FwRate, d.log(0.05, 2) * d.sign());
  set(FwStereo, d.in(0, 0.4));

  const double count = d.in(2, 16);
  set(FwCount, d.one(0.8) ? std::round(count) : count);
  set(FwFocus, d.log(150, 5000)), set(FwPinch, d.in(-0.5, 0.7)), set(FwSharp, d.log(0.8, 5));
  if (d.one(0.4)) set(FwSpacing, d.in(0, 0.4)), set(FwPinch, 0.5 * static_cast<double>(v[FwPinch]));  // (both in full stack the notches on one chord)
  if (d.one(0.3)) set(FwSkew, d.in(-400, 400));

  if (d.one(0.4)) set(FwOffset, d.in(-4, 4));
  set(FwLayers, d.one(0.05) ? 3 : d.pick(3)), set(FwSpread, d.in(0, 0.6));

  if (d.one(0.3)) set(FwFbOn, 1);
  set(FwFbAmount, d.in(0.1, 0.75)), set(FwFbTime, d.log(1, 40)), set(FwFbDamp, d.in(0, 0.6)), set(FwFbPolarity, d.pick(2)), set(FwFbCeiling, d.in(-6, -1));

  if (d.one(0.5)) set(FwLowOn, 1), set(FwLowFreq, d.log(60, 200));
  if (d.one(0.15)) set(FwHighOn, 1), set(FwHighFreq, d.log(6000, 12000));

  set(FwMix, d.in(0.6, 1));

  // At most two effects on, and gentle: Random is for finding a movement, not for breaking the sound.
  int on = 0;
  std::array<int, 4> units = {FwFiOn, FwDrOn, FwSpOn, FwEqOn};
  for (int i = 3; i > 0; --i) std::swap(units[static_cast<size_t>(i)], units[static_cast<size_t>(d.pick(i + 1))]);
  for (int u : units)
    if (d.one(0.25) && on < 2) set(u, 1), ++on;
  set(FwOrder, d.pick(24));
  const int type = d.pick(5);
  set(FwFiType, type), set(FwFiCutoff, d.log(300, 8000)), set(FwFiReso, d.in(0, 0.6)), set(FwFiDrive, d.in(0, 9));
  set(FwFiMix, type == 1 || type == 2 ? d.in(0.2, 0.4) : d.in(0.5, 1));  // (Band and High take the lows away: only in part)
  set(FwDrType, d.pick(6)), set(FwDrDrive, d.in(3, 18)), set(FwDrTone, d.in(-3, 3)), set(FwDrMix, d.in(0.4, 1));  // (not Bits: it is no gentle one)
  set(FwSpDepth, d.in(0.2, 0.7)), set(FwSpLift, d.in(0, 0.6)), set(FwSpTame, d.in(0, 0.6)), set(FwSpMix, d.in(0.5, 1));
  set(FwEqLoGain, d.in(-6, 6)), set(FwEqBellFreq, d.log(300, 5000)), set(FwEqBellGain, d.in(-6, 6)), set(FwEqHiGain, d.in(-6, 6));

  std::array<std::vector<LfoPoint>, kLfos> points;
  for (int i = 0; i < kLfos; ++i) {
    set(lfoParam(i, LfNote), 1 + d.pick(6)), set(lfoParam(i, LfPhase), 90 * d.pick(4));
    std::vector<LfoPoint>& p = points[static_cast<size_t>(i)];
    const int shape = d.pick(5);  // a sine (no points), a triangle, a ramp, steps, or drawn at random
    if (shape == 1) p = {{0, -1, 0, 0}, {0.5f, 1, 0, 0}, {1, -1, 0, 0}};
    if (shape == 2) p = {{0, 1, 0, 0}, {1, -1, 0, 0}};
    if (shape == 3 || shape == 4) {
      const int n = 4 + d.pick(5);
      for (int k = 0; k < n; ++k)
        p.push_back({static_cast<float>(k) / static_cast<float>(shape == 3 ? n : n - 1), static_cast<float>(d.in(-1, 1)), shape == 3 ? 0.0f : static_cast<float>(d.in(-0.5, 0.5)),
                     static_cast<uint8_t>(shape == 3 ? kLfoPointStep : 0)});
      if (shape == 3) p.push_back({1, p.front().y, 0, static_cast<uint8_t>(kLfoPointStep)});
      else p.back().y = p.front().y;  // (no jump where the cycle starts again)
    }
  }
  std::vector<ModLink> links;
  std::vector<int> targets = {FwFocus, FwPinch, FwRate, FwOffset, FwMix};
  int top = 0;
  for (const ModLink& k : m.links) top = std::max(top, k.id);
  const auto held = [&](const ModLink& k) { return locked(m, sectionOf(k.param)); };
  for (const ModLink& k : m.links)
    if (held(k)) links.push_back(k);  // a locked knob keeps what moves it
  if ((locked(m, SecFilter) ? st.params[FwFiOn] : v[FwFiOn]) >= 0.5f) targets.push_back(FwFiCutoff);
  for (int i = d.pick(3); i > 0; --i) {
    const size_t at = static_cast<size_t>(d.pick(static_cast<int>(targets.size())));
    const ModLink k{++top, d.pick(kLfos), targets[at], static_cast<float>(d.in(0.1, 0.4) * d.sign()), false};
    targets.erase(targets.begin() + static_cast<long>(at));
    if (!held(k) && links.size() < static_cast<size_t>(kMaxLinks)) links.push_back(k);
  }

  normalizePluginState(st);
  const bool effects = locked(m, SecFilter) || locked(m, SecDrive) || locked(m, SecSpan) || locked(m, SecEq);
  for (int k = 0; k < FwParamCount; ++k) {
    const int s = sectionOf(k);
    if (k == FwOrder ? effects : s == SecNone || locked(m, s)) continue;
    st.params[static_cast<size_t>(k)] = v[static_cast<size_t>(k)];
  }
  m.links = std::move(links);
  if (!locked(m, SecLfos)) m.points = std::move(points), m.grid = {};
  st.data = writeMod(m);
  return true;
}

}  // namespace gl::packs::furrow
