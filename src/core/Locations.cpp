// Gridline — K-358 R1: markers as locations. See Locations.h.
#include "Locations.h"
#include <algorithm>
#include <cstdio>
#include "Document.h"
#include "I18n.h"

namespace gl::locations {

namespace {
bool validIndex(const Song& s, int index) { return index >= 0 && index < static_cast<int>(s.markers.size()); }
// "4 bars", "3 beats", else "1.5 beats" (the range's length in the song's meter)
std::string lengthText(const Song& s, Tick len) {
  const Tick bar = std::max<Tick>(1, s.barTicks()), beat = std::max<Tick>(1, s.beatTicks());
  if (len % bar == 0) return i18n::plural(static_cast<long>(len / bar), "%d bar", "%d bars");
  if (len % beat == 0) return i18n::plural(static_cast<long>(len / beat), "%d beat", "%d beats");
  char b[32];
  std::snprintf(b, sizeof b, "%.2f", static_cast<double>(len) / static_cast<double>(beat));
  return std::string(b) + " " + i18n::tr("beats");
}
}  // namespace

int indexOf(const Song& s, int number) {
  if (number <= 0) return -1;
  for (size_t i = 0; i < s.markers.size(); ++i)
    if (s.markers[i].location == number) return static_cast<int>(i);
  return -1;
}

int firstFree(const Song& s) {
  bool used[kMaxLocation + 1] = {};
  for (const Marker& m : s.markers)
    if (m.location >= 1 && m.location <= kMaxLocation) used[m.location] = true;
  for (int k = 1; k <= kMaxLocation; ++k)
    if (!used[k]) return k;
  return 0;
}

void makeUnique(std::vector<Marker>& markers) {
  bool used[kMaxLocation + 1] = {};
  for (Marker& m : markers) {
    if (m.location < 1 || m.location > kMaxLocation) continue;
    if (used[m.location]) m.location = 0;
    else used[m.location] = true;
  }
}

bool setNumber(Document& d, int index, int number) {
  const Song& s0 = d.song();
  if (!validIndex(s0, index) || number < 0 || number > kMaxLocation) return false;
  if (s0.markers[static_cast<size_t>(index)].location == number) return true;
  d.editSong(number ? "set location number" : "remove location number", [&](Song& s) {
    if (number)
      for (Marker& m : s.markers)
        if (m.location == number) m.location = 0;  // the number moves here
    s.markers[static_cast<size_t>(index)].location = number;
  });
  return true;
}

bool setRange(Document& d, int index, Tick end) {
  const Song& s0 = d.song();
  if (!validIndex(s0, index)) return false;
  const Marker& m0 = s0.markers[static_cast<size_t>(index)];
  const Tick len = end > m0.pos ? end - m0.pos : 0;
  if (len == m0.rangeLen) return true;
  d.editSong(len ? "make location range" : "make location a point", [&](Song& s) { s.markers[static_cast<size_t>(index)].rangeLen = len; });
  return true;
}

bool rangeToNext(Document& d, int index) {
  const Song& s = d.song();
  if (!validIndex(s, index)) return false;
  const Tick pos = s.markers[static_cast<size_t>(index)].pos;
  for (const Marker& m : s.markers)
    if (m.pos > pos) return setRange(d, index, m.pos);  // markers are sorted: the first later one
  return false;
}

int store(Document& d, Tick pos, Tick end) {
  const Song& s0 = d.song();
  const int number = firstFree(s0);
  if (number == 0 || pos < 0) return -1;
  int at = -1;
  for (size_t i = 0; i < s0.markers.size() && at < 0; ++i)
    if (s0.markers[i].pos == pos && s0.markers[i].location == 0 && !s0.markers[i].isMeter() && !s0.markers[i].isKey()) at = static_cast<int>(i);
  const Tick len = end > pos ? end - pos : 0;
  d.editSong("store location", [&](Song& s) {
    if (at < 0) {
      Marker m;
      m.pos = pos;
      m.name = "Location " + std::to_string(number);
      auto it = std::upper_bound(s.markers.begin(), s.markers.end(), pos, [](Tick p, const Marker& x) { return p < x.pos; });
      at = static_cast<int>(it - s.markers.begin());
      s.markers.insert(it, m);
    }
    Marker& m = s.markers[static_cast<size_t>(at)];
    m.location = number;
    if (len) m.rangeLen = len;
  });
  return at;
}

Recall recall(const Song& s, int number) {
  Recall r;
  const int i = indexOf(s, number);
  if (i < 0) return r;
  const Marker& m = s.markers[static_cast<size_t>(i)];
  r.found = true;
  r.pos = m.pos;
  if (m.isRange()) r.selStart = m.pos, r.selEnd = m.end();
  return r;
}

std::string label(const Song& s, const Marker& m) {
  std::string t = m.location ? std::to_string(m.location) + " " : std::string();
  t += m.name.empty() ? std::string("Marker") : m.name;
  if (m.isRange()) t += " (" + lengthText(s, m.rangeLen) + ")";
  return t;
}

}  // namespace gl::locations
