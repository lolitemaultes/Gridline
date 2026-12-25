// Gridline - K-525: the length of a mixer track's effect slot list. See EffectSlots.h.
#include "EffectSlots.h"
#include <algorithm>

namespace gl::fxslots {

int lastFilled(const MixerTrack& m) {
  for (int k = static_cast<int>(m.slots.size()) - 1; k >= 0; --k)
    if (!m.slots[static_cast<size_t>(k)].plugin.empty()) return k;
  return -1;
}

int keptCount(const MixerTrack& m) { return std::clamp(lastFilled(m) + 1, kDefaultEffectSlots, kMaxEffectSlots); }

void normalize(MixerTrack& m) {
  const size_t n = static_cast<size_t>(keptCount(m));
  if (m.slots.size() != n) m.slots.resize(n);
}

bool reach(MixerTrack& m, int slot) {
  if (!validSlot(slot)) return false;
  if (static_cast<size_t>(slot) >= m.slots.size()) m.slots.resize(static_cast<size_t>(slot) + 1);
  return true;
}

int firstFree(const MixerTrack& m, bool grow) {
  for (size_t k = 0; k < m.slots.size() && k < static_cast<size_t>(kMaxEffectSlots); ++k)
    if (m.slots[k].plugin.empty()) return static_cast<int>(k);
  return grow && m.slots.size() < static_cast<size_t>(kMaxEffectSlots) ? static_cast<int>(m.slots.size()) : -1;
}

int endSlot(const MixerTrack& m) {
  const int next = lastFilled(m) + 1;
  return next < kMaxEffectSlots ? next : firstFree(m, false);
}

bool usesMoreThanDefault(const Song& s) {
  for (const MixerTrack& m : s.mixer)
    if (lastFilled(m) >= kDefaultEffectSlots) return true;
  return false;
}

}  // namespace gl::fxslots
