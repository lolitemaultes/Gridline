// Gridline — K-560 S9: the drum staff's table. See DrumStaff.h.
#include "DrumStaff.h"
#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <set>
#include "ClampSafe.h"
#include "I18n.h"

namespace gl::notation {
namespace {
struct Row {
  int pitch, step;
  DrumHead head;
  const char* name;
  bool foot = false;
};
constexpr DrumHead R = DrumHead::Round, X = DrumHead::Cross, O = DrumHead::RingedCross, T = DrumHead::Triangle, D = DrumHead::Diamond;
// Bottom to top; on one step the most used drum first.
constexpr Row kRows[] = {
    {44, 29, X, i18n::N_("Pedal hat"), true},
    {35, 30, R, i18n::N_("Second kick"), true},
    {36, 31, R, i18n::N_("Kick"), true},
    {41, 32, R, i18n::N_("Low floor tom")},
    {78, 32, T, i18n::N_("Muted cuica")},
    {79, 32, D, i18n::N_("Open cuica")},
    {43, 33, R, i18n::N_("High floor tom")},
    {70, 33, X, i18n::N_("Maracas")},
    {73, 33, T, i18n::N_("Short guiro")},
    {74, 33, D, i18n::N_("Long guiro")},
    {45, 34, R, i18n::N_("Low tom")},
    {69, 34, X, i18n::N_("Cabasa")},
    {66, 34, T, i18n::N_("Low timbale")},
    {77, 34, D, i18n::N_("Low wood block")},
    {38, 35, R, i18n::N_("Snare")},
    {37, 35, X, i18n::N_("Side stick")},
    {39, 35, T, i18n::N_("Clap")},
    {40, 35, D, i18n::N_("Second snare")},
    {47, 36, R, i18n::N_("Low mid tom")},
    {58, 36, X, i18n::N_("Rattle")},
    {65, 36, T, i18n::N_("High timbale")},
    {64, 36, D, i18n::N_("Low conga")},
    {48, 37, R, i18n::N_("High mid tom")},
    {54, 37, X, i18n::N_("Tambourine")},
    {56, 37, T, i18n::N_("Cowbell")},
    {63, 37, D, i18n::N_("High conga")},
    {51, 38, X, i18n::N_("Ride")},
    {50, 38, R, i18n::N_("High tom")},
    {59, 38, O, i18n::N_("Second ride")},
    {53, 38, D, i18n::N_("Ride bell")},
    {62, 38, T, i18n::N_("Muted conga")},
    {42, 39, X, i18n::N_("Closed hat")},
    {46, 39, O, i18n::N_("Open hat")},
    {61, 39, R, i18n::N_("Low bongo")},
    {68, 39, T, i18n::N_("Low agogo")},
    {76, 39, D, i18n::N_("High wood block")},
    {49, 40, X, i18n::N_("Crash")},
    {52, 40, O, i18n::N_("China")},
    {60, 40, R, i18n::N_("High bongo")},
    {67, 40, T, i18n::N_("High agogo")},
    {75, 40, D, i18n::N_("Claves")},
    {57, 41, X, i18n::N_("Second crash")},
    {55, 41, O, i18n::N_("Splash")},
    {71, 41, T, i18n::N_("Short whistle")},
    {72, 41, D, i18n::N_("Long whistle")},
    {80, 42, T, i18n::N_("Muted triangle")},
    {81, 42, D, i18n::N_("Open triangle")},
};

const Row* rowOf(int drum) {
  for (const Row& r : kRows)
    if (r.pitch == drum) return &r;
  return nullptr;
}
int rank(int drum) {  // bottom to top
  const Row* r = rowOf(drum);
  return r ? static_cast<int>(r - kRows) : drum < 35 ? -1 : static_cast<int>(std::size(kRows));
}
}  // namespace

DrumPlace drumPlace(int drum) {
  if (const Row* r = rowOf(drum)) return {r->step, r->head, r->foot};
  return drum < 35 ? DrumPlace{30, DrumHead::Diamond, false} : DrumPlace{42, DrumHead::Round, false};
}

const char* drumName(int drum) {
  const Row* r = rowOf(drum);
  return r ? r->name : nullptr;
}

int drumOfName(const std::string& name) {
  std::string n;
  for (const char c : name) n += static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c == '-' || c == '_' ? ' ' : c);
  auto has = [&](const char* w) { return n.find(w) != std::string::npos; };
  const bool low = has("low") || n.rfind("lo ", 0) == 0, high = has("high") || n.rfind("hi ", 0) == 0;
  if (has("hat") && !has("what") && !has("that")) return has("open") ? 46 : has("pedal") || has("foot") ? 44 : 42;
  if (has("kick") || has("bass drum")) return 36;
  if (has("rim") || has("stick")) return 37;
  if (has("snare")) return 38;
  if (has("clap")) return 39;
  if (has("crash")) return 49;
  if (has("ride")) return has("bell") ? 53 : 51;
  if (has("splash")) return 55;
  if (has("china")) return 52;
  if (has("cowbell")) return 56;
  if (has("tambourine")) return 54;
  if (has("clave")) return 75;
  if (has("conga")) return low ? 64 : 63;
  if (has("bongo")) return low ? 61 : 60;
  if (has("maraca") || has("shaker")) return 70;
  if (has("triangle")) return 81;
  if (has("block")) return low ? 77 : 76;
  if (has("timpani") || has("floor tom")) return 41;
  if (has("tom") && !has("custom") && !has("atom") && !has("bottom")) return low ? 45 : high ? 50 : 47;
  return -1;
}

DrumKit::DrumKit() {
  for (int k = 0; k < 128; ++k) drum_[static_cast<size_t>(k)] = k;
  for (int k = 35; k <= 81; ++k) order_.push_back(k);
  sort();
}

DrumKit::DrumKit(const std::vector<std::pair<int, std::string>>& pads) {
  for (int k = 0; k < 128; ++k) drum_[static_cast<size_t>(k)] = k;
  std::set<int> used;
  std::vector<int> unknown;
  for (const auto& [key, name] : pads) {
    if (name.empty() || key < 0 || key > 127 || std::find(order_.begin(), order_.end(), key) != order_.end()) continue;
    order_.push_back(key);
    names_[static_cast<size_t>(key)] = name;
    const int d = drumOfName(name);
    if (d < 0) unknown.push_back(key);
    else drum_[static_cast<size_t>(key)] = d, used.insert(d);
  }
  for (const int key : unknown)
    for (const Row& r : kRows) {
      if (r.foot || !used.insert(r.pitch).second) continue;
      drum_[static_cast<size_t>(key)] = r.pitch;
      break;
    }
  if (order_.empty()) *this = DrumKit();
  sort();
}

void DrumKit::sort() {
  std::stable_sort(order_.begin(), order_.end(), [&](int a, int b) { return rank(drum(a)) < rank(drum(b)); });
}

int DrumKit::keyOn(int step) const {
  int best = order_.front(), off = 999;
  for (const int k : order_)
    if (const int d = std::abs(place(k).step - step); d < off) best = k, off = d;
  return best;
}

int DrumKit::position(int pitch) const {
  const auto at = std::find(order_.begin(), order_.end(), pitch);
  if (at != order_.end()) return static_cast<int>(at - order_.begin());
  const int r = rank(drum(pitch));  // (a key that is not the kit's: beside the nearest)
  int p = 0;
  while (p + 1 < keys() && rank(drum(order_[static_cast<size_t>(p)])) < r) ++p;
  return p;
}

int DrumKit::moved(int pitch, int by) const {
  if (by == 0) return pitch;
  return order_[static_cast<size_t>(clampSafe(position(pitch) + by, 0, keys() - 1))];
}

}  // namespace gl::notation
