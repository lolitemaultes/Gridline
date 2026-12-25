// Gridline - K-475 A5: grid cursors (see A11yGrid.h).
#include "A11yGrid.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "ClampSafe.h"
#include "I18n.h"
#include "NoteTools.h"

namespace gl::a11y {

uint32_t nearestInDirection(const std::vector<FocusItem>& items, uint32_t current, Dir dir) {
  const FocusItem* cur = nullptr;
  for (const FocusItem& i : items)
    if (i.id == current) cur = &i;
  if (!cur) return 0;
  const float cx = (cur->x0 + cur->x1) * 0.5f, cy = (cur->y0 + cur->y1) * 0.5f;
  uint32_t best = 0;
  float bestScore = 1e30f;
  for (const FocusItem& i : items) {
    if (i.id == current) continue;
    const float x = (i.x0 + i.x1) * 0.5f, y = (i.y0 + i.y1) * 0.5f, dx = x - cx, dy = y - cy;
    float along = 0, across = 0;
    switch (dir) {
      case Dir::Left: along = -dx, across = std::fabs(dy); break;
      case Dir::Right: along = dx, across = std::fabs(dy); break;
      case Dir::Up: along = -dy, across = std::fabs(dx); break;
      case Dir::Down: along = dy, across = std::fabs(dx); break;
    }
    if (along <= 0.5f) continue;
    // In line (overlapping the current one's band across the move): ranked first, by distance along.
    const bool inLine = (dir == Dir::Left || dir == Dir::Right) ? (i.y0 < cur->y1 && i.y1 > cur->y0) : (i.x0 < cur->x1 && i.x1 > cur->x0);
    const float score = (inLine ? 0.0f : 1e6f) + along + across * 2.0f;
    if (score < bestScore) bestScore = score, best = i.id;
  }
  return best;
}

int noteAt(const std::vector<Note>& notes, const NoteCursor& c) {
  for (size_t i = 0; i < notes.size(); ++i)
    if (notes[i].pitch == c.pitch && c.tick >= notes[i].start && c.tick < notes[i].start + std::max<Tick>(1, notes[i].length))
      return static_cast<int>(i);
  return -1;
}

GridEdit pianoKey(std::vector<Note>& notes, NoteCursor& c, GridKey k, Tick snap, Tick length, int velocity, Tick end) {
  GridEdit e;
  snap = std::max<Tick>(1, snap);
  const Tick lastStart = end > 0 ? std::max<Tick>(0, ((end - 1) / snap) * snap) : static_cast<Tick>(1) << 40;
  auto moveTo = [&](Tick t, int p) {
    t = gl::clampSafe<Tick>(t, 0, lastStart);
    p = std::clamp(p, 0, 127);
    e.moved = t != c.tick || p != c.pitch;
    c.tick = t, c.pitch = p;
  };
  const int at = noteAt(notes, c);
  auto moveNote = [&](Tick dt, int dp, const char* label) {
    if (at < 0) return;
    Note& n = notes[static_cast<size_t>(at)];
    const Tick t = gl::clampSafe<Tick>(n.start + dt, 0, lastStart);
    const int p = std::clamp(n.pitch + dp, 0, 127);
    if (t == n.start && p == n.pitch) return;
    c.tick += t - n.start, c.pitch += p - n.pitch;
    n.start = t, n.pitch = p;
    e.changed = true, e.moved = true, e.select = at, e.label = label;
  };
  switch (k) {
    case GridKey::Left: moveTo(c.tick - snap, c.pitch); break;
    case GridKey::Right: moveTo(c.tick + snap, c.pitch); break;
    case GridKey::Up: moveTo(c.tick, c.pitch + 1); break;
    case GridKey::Down: moveTo(c.tick, c.pitch - 1); break;
    case GridKey::Enter:
      if (at >= 0) {
        e.select = at;
      } else {
        Note n;
        n.start = (c.tick / snap) * snap, n.length = std::max<Tick>(1, length), n.pitch = c.pitch, n.velocity = std::clamp(velocity, 1, 127);
        notes.push_back(n);
        e.changed = true, e.select = static_cast<int>(notes.size()) - 1, e.label = "add note";
      }
      break;
    case GridKey::Delete:
      if (at >= 0) {
        notes.erase(notes.begin() + at);
        e.changed = true, e.label = "delete note";
      }
      break;
    case GridKey::Shorter:
    case GridKey::Longer:
      if (at >= 0) {
        Note& n = notes[static_cast<size_t>(at)];
        const Tick len = std::max<Tick>(snap, n.length + (k == GridKey::Longer ? snap : -snap));
        if (len != n.length) n.length = len, e.changed = true, e.select = at, e.label = "change note length";
      }
      break;
    case GridKey::MoveLeft: moveNote(-snap, 0, "move note"); break;
    case GridKey::MoveRight: moveNote(snap, 0, "move note"); break;
    case GridKey::MoveUp: moveNote(0, 1, "move note"); break;
    case GridKey::MoveDown: moveNote(0, -1, "move note"); break;
    case GridKey::OctaveUp: moveNote(0, 12, "move note"); break;
    case GridKey::OctaveDown: moveNote(0, -12, "move note"); break;
  }
  return e;
}

std::string lengthWords(Tick t, int ppq, int beatsPerBar) {
  if (ppq <= 0 || t <= 0) return std::to_string(t) + " ticks";
  const Tick bar = static_cast<Tick>(ppq) * std::max(1, beatsPerBar);
  if (t % bar == 0) {
    const Tick b = t / bar;
    return i18n::plural(static_cast<long>(b), "%d bar", "%d bars");
  }
  // as a fraction of a whole note (4 beats), reduced: 96 at 96 ppq is 1/4
  Tick num = t, den = static_cast<Tick>(ppq) * 4;
  Tick a = num, b = den;
  while (b) {
    const Tick r = a % b;
    a = b, b = r;
  }
  num /= a, den /= a;
  if (den > 128) return std::to_string(t) + " ticks";
  return std::to_string(num) + "/" + std::to_string(den);
}

std::string describeNote(const std::vector<Note>& notes, const NoteCursor& c, int ppq, int beatsPerBar) {
  ppq = std::max(1, ppq);
  beatsPerBar = std::max(1, beatsPerBar);
  const Tick bar = static_cast<Tick>(ppq) * beatsPerBar;
  char b[128];
  std::snprintf(b, sizeof b, "%s, bar %lld beat %lld", tools::pitchName(c.pitch).c_str(), static_cast<long long>(c.tick / bar + 1),
                static_cast<long long>((c.tick % bar) / ppq + 1));
  std::string s = b;
  const int at = noteAt(notes, c);
  if (at < 0) return s + ", empty";
  const Note& n = notes[static_cast<size_t>(at)];
  return s + ", note, length " + lengthWords(n.length, ppq, beatsPerBar) + ", velocity " + std::to_string(n.velocity);
}

bool playlistMove(ClipCell& c, GridKey k, int tracks, int bars) {
  const ClipCell was = c;
  switch (k) {
    case GridKey::Left: c.bar = std::max(0, c.bar - 1); break;
    case GridKey::Right: c.bar = bars > 0 ? std::min(bars - 1, c.bar + 1) : c.bar + 1; break;
    case GridKey::Up: c.track = std::max(0, c.track - 1); break;
    case GridKey::Down: c.track = std::min(std::max(0, tracks - 1), c.track + 1); break;
    default: break;
  }
  return c.track != was.track || c.bar != was.bar;
}

std::string describeClip(const ClipCell& c, const std::string& clipName) {
  return "Track " + std::to_string(c.track + 1) + ", bar " + std::to_string(c.bar + 1) + ", " + (c.id && !clipName.empty() ? clipName : "empty");
}

}  // namespace gl::a11y
