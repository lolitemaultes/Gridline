// Gridline - K-630: where a plugin picker opens and how tall its list is. Pure (no ImGui): app/PluginFavsUi.cpp
// uses it for the "+" lists of the Device chain and Braid, tests/test_k630_picker_place.cpp checks it.
#pragma once
#include <algorithm>
#include <vector>

namespace gl::pickplace {

struct Box {
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  bool meets(const Box& o) const { return x0 < o.x1 && o.x0 < x1 && y0 < o.y1 && o.y0 < y1; }
};
struct At {
  float x = 0, y = 0;
};

// The top-left corner of a `w` x `h` popup that belongs to the button `b`, inside `room`: beside the button
// (right, then left), else above or below it, so the button stays in sight; only where no side has room does it
// lie over the button. `gap` px stay free between the two.
inline At beside(const Box& b, float w, float h, const Box& room, float gap = 4.0f) {
  const auto fit = [](float v, float lo, float hi) { return std::max(lo, std::min(v, hi)); };
  const float y = fit(b.y1 - h, room.y0, room.y1 - h);  // its foot on the button's, as far as it fits
  const float x = fit((b.x0 + b.x1 - w) * 0.5f, room.x0, room.x1 - w);
  if (b.x1 + gap + w <= room.x1) return {b.x1 + gap, y};
  if (b.x0 - gap - w >= room.x0) return {b.x0 - gap - w, y};
  if (b.y0 - gap - h >= room.y0) return {x, b.y0 - gap - h};
  if (b.y1 + gap + h <= room.y1) return {x, b.y1 + gap};
  return {fit(b.x1 + gap, room.x0, room.x1 - w), y};
}

// The same, kept inside the app's own window `win` where it has room for the popup beside, above or below the button:
// `room`, the whole screen, only where it has none (a small window of its own).
inline At besideIn(const Box& b, float w, float h, const Box& win, const Box& room, float gap = 4.0f) {
  const At in = beside(b, w, h, win, gap);
  const Box at{in.x, in.y, in.x + w, in.y + h};
  const bool inside = at.x0 >= win.x0 && at.y0 >= win.y0 && at.x1 <= win.x1 && at.y1 <= win.y1;
  return inside && !at.meets(b) ? in : beside(b, w, h, room, gap);
}

// K-631: an "add" list opens under its button, from the button's left edge, when at least `least` px are free there; else
// beside it. `h`: the height it may have, at most the wanted one. Only where neither side has room: above or below,
// whichever has more, and as low as that, so it never lies on the button. In Gridline's own window `win`; on the
// screen, `room`, where the window has no room for it (a small window of its own).
struct Place {
  At at;
  float h = 0;
};
inline Place under(const Box& b, float w, float h, const Box& win, const Box& room, float gap = 4.0f, float least = 340.0f) {
  const auto x = [&](const Box& r) { return std::max(r.x0, std::min(b.x0, r.x1 - w)); };
  const auto below = [&](const Box& r) { return r.y1 - b.y1 - gap; };
  const auto fits = [&](const Box& r) { return w <= r.x1 - r.x0 && below(r) >= least; };
  if (fits(win)) return {{x(win), b.y1 + gap}, std::min(h, below(win))};
  // (beside it in the window, as tall as the window)
  const float tall = std::min(h, win.y1 - win.y0);
  const At in = besideIn(b, w, tall, win, room, gap);
  const Box at0{in.x, in.y, in.x + w, in.y + tall};
  const bool inside = at0.x0 >= win.x0 && at0.x1 <= win.x1 && at0.y0 >= win.y0 && at0.y1 <= win.y1;
  if (win.y1 - win.y0 >= least && inside && !at0.meets(b)) return {in, tall};
  if (fits(room)) return {{x(room), b.y1 + gap}, std::min(h, below(room))};
  h = std::min(h, room.y1 - room.y0);
  const At at = beside(b, w, h, room, gap);
  if (!Box{at.x, at.y, at.x + w, at.y + h}.meets(b)) return {at, h};
  const float above = b.y0 - gap - room.y0;
  if (below(room) >= above) return {{x(room), b.y1 + gap}, std::min(h, below(room))};
  h = std::min(h, above);
  return {{x(room), b.y0 - gap - h}, h};
}

// Where a menu of `w` x `h` hangs at its button `b`, `gap` px clear of it, and how large it is there: below it, else above
// it, their left edges in line, else their right ones. With too little room on both sides it takes the larger one: as high
// as that, wider by its scroll bar (`barW`), and `bar` says so.
struct Hung {
  float x = 0, y = 0, w = 0, h = 0;
  bool bar = false;
};
inline Hung hang(const Box& b, float w, float h, const Box& room, float barW, float gap = 4.0f) {
  const float below = room.y1 - (b.y1 + gap), above = b.y0 - gap - room.y0;
  Hung at{b.x0, 0, w, h, h > std::max(below, above)};
  if (at.bar) at.w += barW, at.h = std::max(0.0f, std::max(below, above));
  if (at.x < room.x0 || at.x + at.w > room.x1) at.x = std::max(room.x0, std::min(b.x1, room.x1) - at.w);
  at.y = at.h <= below ? b.y1 + gap : b.y0 - gap - at.h;
  return at;
}

// The height of a list that ends under a whole row: the lowest of `bottoms` (the rows' lower edges from the list's
// top, any order) that is not under `maxH`; `maxH` when no row ends inside it.
inline float wholeRows(const std::vector<float>& bottoms, float maxH) {
  float h = 0;
  for (float b : bottoms)
    if (b <= maxH) h = std::max(h, b);
  return h > 0 ? h : maxH;
}

}  // namespace gl::pickplace
