// Gridline - K-630: a plugin picker opens beside its button and ends under a whole row (core/PickerPlace.h).
#include "Check.h"
#include "core/PickerPlace.h"

using namespace gl::pickplace;

int main() {
  const Box room{0, 0, 1920, 1080};
  const auto boxAt = [](At p, float w, float h) { return Box{p.x, p.y, p.x + w, p.y + h}; };
  const auto inside = [](const Box& a, const Box& r) { return a.x0 >= r.x0 && a.y0 >= r.y0 && a.x1 <= r.x1 && a.y1 <= r.y1; };
  // every place of the button, in rooms from a small own window to a large screen
  int covered = 0, outside = 0, n = 0;
  for (const Box& r : {room, Box{0, 0, 1280, 720}, Box{100, 50, 900, 650}})
    for (float x = r.x0; x + 64 <= r.x1; x += 37)
      for (float y = r.y0; y + 120 <= r.y1; y += 41) {
        const Box b{x, y, x + 64, y + 120};
        const Box p = boxAt(beside(b, 256, 356, r), 256, 356);
        ++n;
        covered += p.meets(b);
        outside += !inside(p, r);
      }
  expect(n > 1000 && covered == 0, "the list never covers its button where a side has room");
  expect(outside == 0, "the list stays inside the room");
  At a = beside({500, 800, 564, 920}, 256, 356, room);
  expect(a.x == 568 && a.y == 564, "right of the button, its foot on the button's");
  a = beside({1840, 800, 1904, 920}, 256, 356, room);
  expect(a.x == 1840 - 4 - 256, "left of it at the right edge");
  a = beside({20, 650, 360, 698}, 256, 356, {0, 0, 380, 760});
  expect(a.y == 650 - 4 - 356, "above it in a narrow window (the stacked chain)");
  a = beside({20, 20, 360, 68}, 256, 356, {0, 0, 380, 760});
  expect(a.y == 72, "below it at a narrow window's top");
  a = beside({20, 100, 280, 200}, 256, 356, {0, 0, 300, 360});
  expect(a.x >= 0 && a.x + 256 <= 300 && a.y == 0, "no side has room: inside the room all the same");
  // a screen larger than Gridline's window: the list stays inside the window, but for one with no room for it
  const Box screen{-800, -400, 2600, 2400}, win{0, 0, 1440, 900};
  a = besideIn({20, 40, 118, 62}, 446, 456, win, screen);
  expect(a.x == 122 && a.y == 0, "a button at the window's top: the list does not leave the window upwards");
  a = besideIn({1300, 400, 1400, 422}, 446, 456, win, screen);
  expect(a.x == 1300 - 4 - 446 && a.y >= 0, "nor at its right edge");
  a = besideIn({20, 100, 280, 122}, 446, 456, {0, 0, 300, 200}, screen);
  expect(a.x == 284 && a.y == 122 - 456, "a small window of its own: the screen's room");
  // K-631: an add list: under its button when 340 px are free there, else beside it, never on it
  Place u = under({900, 200, 990, 222}, 256, 800, room, room);
  expect(u.at.x == 900 && u.at.y == 226 && u.h == 800, "under the button, from its left edge");
  u = under({900, 500, 990, 522}, 256, 800, room, room);
  expect(u.at.y == 526 && u.h == 1080 - 526, "under it, as tall as what is free there");
  u = under({1800, 200, 1890, 222}, 256, 800, room, room);
  expect(u.at.x == 1920 - 256 && u.at.y == 226, "at the right edge it moves left, still under the button");
  u = under({900, 1080 - 344 - 22, 990, 1080 - 344}, 256, 800, room, room);
  expect(u.at.x == 900 && u.h == 340, "340 px free: still under");
  u = under({900, 1080 - 343 - 22, 990, 1080 - 343}, 256, 800, room, room);
  expect(u.at.x == 994 && u.h == 800, "339 px free: beside it, with the whole height");
  u = under({10, 300, 290, 322}, 256, 356, {0, 0, 300, 600}, {0, 0, 300, 600});
  expect(u.at.y == 0 && u.h == 296, "no room beside a wide button: above it, as low as what is free");
  covered = outside = n = 0;
  for (const Box& r : {room, Box{0, 0, 1280, 720}, Box{100, 50, 900, 650}, Box{0, 0, 300, 600}})
    for (float w : {22.0f, 92.0f, 280.0f})
      for (float x = r.x0; x + w <= r.x1; x += 37)
        for (float y = r.y0; y + 22 <= r.y1; y += 41) {
          const Box b{x, y, x + w, y + 22};
          const Place p = under(b, 256, 900, r, r);
          const Box l = boxAt(p.at, 256, p.h);
          ++n, covered += l.meets(b), outside += !inside(l, r);
        }
  expect(n > 1000 && covered == 0 && outside == 0, "an add list never covers its button and never leaves the window");
  // on a screen larger than Gridline's window: in the window as long as it has room, under or beside
  u = under({1300, 100, 1400, 122}, 256, 800, win, screen);
  expect(u.at.x == 1440 - 256 && u.at.y == 126 && u.h == 900 - 126, "under the button down to the window's edge, not the screen's");
  u = under({1300, 700, 1400, 722}, 256, 1200, win, screen);
  expect(u.at.x == 1300 - 4 - 256 && u.at.y == 0 && u.h == 900, "little room under it: beside it, as tall as the window");
  u = under({20, 40, 118, 62}, 256, 800, {0, 0, 1200, 300}, screen);
  expect(u.at.x == 20 && u.at.y == 66 && u.h == 800, "a low window of its own: under the button on the screen");
  expect(wholeRows({20, 40, 60, 80}, 70) == 60 && wholeRows({80, 60, 40, 20}, 80) == 80, "a list ends under a whole row");
  expect(wholeRows({}, 340) == 340 && wholeRows({400}, 340) == 340, "no row inside: the given height");

  // A menu at its button (a menu button): below, else above; with room on neither side as high as the larger one, and it scrolls.
  const Box low{3, 3, 1437, 717};
  Hung m = hang({28, 92, 52, 116}, 214, 418, low, 14);
  expect(m.x == 28 && m.y == 120 && m.w == 214 && m.h == 418 && !m.bar, "a menu below its button, as large as it is");
  m = hang({1400, 92, 1424, 116}, 214, 418, low, 14);
  expect(m.x == 1424 - 214 && m.y == 120 && !m.bar, "their right edges in line where it would leave the window");
  m = hang({28, 600, 52, 624}, 214, 418, low, 14);
  expect(m.x == 28 && m.y == 600 - 4 - 418 && !m.bar, "above it with no room below");
  m = hang({28, 340, 52, 364}, 214, 418, low, 14);
  expect(m.y == 368 && m.h == 717 - 368 && m.w == 214 + 14 && m.bar, "room on neither side: below, where there is more, with a scroll bar beside the rows");
  m = hang({28, 380, 52, 404}, 214, 418, low, 14);
  expect(m.y == 3 && m.h == 380 - 4 - 3 && m.w == 214 + 14 && m.bar, "or above, where there is more");
  m = hang({1412, 340, 1436, 364}, 214, 418, low, 14);
  expect(m.x == 1436 - 228 && m.bar, "the bar counts for the right edge");
  int over = 0, out = 0, cut = 0, wrong = 0, tried = 0;
  for (const Box& r : {low, Box{3, 3, 1437, 397}, Box{100, 50, 900, 650}, Box{-1917, 3, -3, 1077}})
    for (float x = r.x0; x + 24 <= r.x1; x += 31)
      for (float y = r.y0; y + 24 <= r.y1; y += 7)
        for (const float h : {60.0f, 200.0f, 418.0f, 900.0f}) {
          const Box b{x, y, x + 24, y + 24};
          m = hang(b, 214, h, r, 14);
          const Box at = {m.x, m.y, m.x + m.w, m.y + m.h};
          const float below = r.y1 - (b.y1 + 4), above = b.y0 - 4 - r.y0;
          ++tried, over += at.meets(b), out += !inside(at, r);
          cut += m.h < h && !m.bar;
          wrong += m.h != (h <= std::max(below, above) ? h : std::max(below, above)) || m.bar != (h > std::max(below, above)) || (h <= below && m.y != b.y1 + 4);
        }
  expect(tried > 10000 && over == 0 && out == 0, "never over the button, never outside");
  expect(cut == 0 && wrong == 0, "cut only where no side has room, and then it scrolls");
  return finish();
}
