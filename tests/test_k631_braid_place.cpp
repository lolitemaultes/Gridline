// Gridline (K-631): the place under the pointer on a Braid board that continues on further lines.
#include "../src/core/BraidPlace.h"

#include <string>

#include "Check.h"

using namespace gl::braidplace;

namespace {
Wrap board(int per, int rows = 1, float z = 1) {
  Wrap w;
  w.ox = 20, w.oy = 40, w.z = z, w.per = per, w.rows = rows;
  return w;
}
// The middle of a place's card.
float midX(const Wrap& w, int place) { return w.x(place) + w.cardW * w.z * 0.5f; }
float midY(const Wrap& w, int place, int row = 0) { return w.y(place, row) + w.cardH * w.z * 0.5f; }
Place under(const Wrap& w, int place, int row, int last) { return placeAt(w, midX(w, place), midY(w, place, row), 0, last, last); }
}  // namespace

int main() {
  // Every place finds itself: one, two and three lines, several rows, zooms, and with an opened card anywhere.
  int wrong = 0, seen = 0;
  for (const int per : {2, 3, 4, 10})
    for (const int rows : {1, 2, 3})
      for (const float z : {0.8f, 1.0f, 1.25f})
        for (int open = -1; open < 9; ++open)
          for (const int span : {1, 3}) {
            Wrap w = board(per, rows, z);
            if (open >= 0) w.openCol = open, w.openRow = 0, w.span = span, w.openH = 174;
            for (int col = 0; col <= 8; ++col)
              for (int row = 0; row < rows; ++row) {
                const Place p = under(w, w.placeOf(col), row, 8);
                ++seen, wrong += p.col != col || p.row != row || p.turn;
              }
          }
  expect(seen > 5000 && wrong == 0, ("the middle of every card finds that card's place (" + std::to_string(wrong) + " of " + std::to_string(seen) + " wrong)").c_str());

  const Wrap w = board(4);  // nine columns on lines of four: 0-3, 4-7, 8
  expect(under(w, 5, 0, 8).col == 5 && under(w, 5, 0, 8).line == 1, "a card on the second line");
  expect(under(w, 8, 0, 8).col == 8 && under(w, 8, 0, 8).line == 2, "a card on the third line");

  // The turn.
  const Place right = placeAt(w, w.x(3) + 148 + 40, midY(w, 3), 0, 8, 8), left = placeAt(w, w.x(4) - 15, midY(w, 4), 0, 8, 8);
  expect(right.col == 4 && right.turn && right.line == 0, "right of a line's last card: the first place of the next line, marked on the line the pointer is on");
  expect(left.col == 4 && !left.turn && left.line == 1, "left of a line's first card: the same place, marked there");
  expect(placeAt(w, w.x(0) + 900, midY(w, 8), 0, 8, 8).col == 8, "right of the last line's last card: the last place");

  // Before Out (column 8), and never on Notes (column 0).
  expect(placeAt(w, midX(w, 8), midY(w, 8), 1, 7, 8).col == 7, "on Out: the last place before it");
  expect(placeAt(w, midX(w, 0), midY(w, 0), 1, 7, 8).col == 1, "on Notes: the first place after it");

  // Border between two lines: the middle of the gap, 4 px of rest, and no flicker.
  const float border = (w.lineBottom(0) + w.lineTop(1)) * 0.5f, x = midX(w, 1);
  expect(placeAt(w, x, border - 1, 0, 8, 8).line == 0 && placeAt(w, x, border + 1, 0, 8, 8).line == 1, "the border is the middle of the gap");
  expect(placeAt(w, x, border + 3, 0, 8, 8, 0).line == 0 && placeAt(w, x, border + 5, 0, 8, 8, 0).line == 1, "going down it changes 4 px past the border");
  expect(placeAt(w, x, border - 3, 0, 8, 8, 1).line == 1 && placeAt(w, x, border - 5, 0, 8, 8, 1).line == 0, "going up as well");
  int changes = 0, was = 0;
  for (int i = 0; i < 40; ++i) {
    const int now = placeAt(w, x, border + (i % 2 ? 2.0f : -2.0f), 0, 8, 8, was).line;
    changes += now != was, was = now;
  }
  expect(changes == 0, "a trembling pointer on the border does not make the outline jump");

  // An opened card: whole on one line, and nothing is drawn under it.
  int split = 0, over = 0;
  for (const int per : {2, 3, 5})
    for (int open = 0; open < 9; ++open) {
      Wrap o = board(per);
      o.openCol = open, o.openRow = 0, o.span = 3, o.openH = 260;
      split += o.lineOf(o.openPlace()) != o.lineOf(o.openPlace() + o.reach() - 1);
      for (int col = 0; col < 9; ++col) {
        if (col == open) continue;
        const int p = o.placeOf(col);
        if (o.lineOf(p) == o.lineOf(o.openPlace())) over += p >= o.openPlace() && p < o.openPlace() + o.reach();
        else if (o.lineOf(p) > o.lineOf(o.openPlace())) over += o.y(p, 0) < o.y(o.openPlace(), 0) + o.openH;
      }
    }
  expect(split == 0, "an opened card is never split over two lines");
  expect(over == 0, "no card lies under an opened card");

  // Arrow keys.
  expect(step(w, 3, 0, 1, 0, 1, 7, 8).col == 4 && step(w, 3, 0, 1, 0, 1, 7, 8).line == 1, "right at a line's end goes on on the next line");
  expect(step(w, 7, 0, 1, 0, 1, 7, 8).col == 7 && step(w, 1, 0, -1, 0, 1, 7, 8).col == 1, "never past Out or Notes");
  expect(step(w, 6, 0, 0, -1, 1, 7, 8).col == 2 && step(w, 2, 0, 0, 1, 1, 7, 8).col == 6, "up and down go through the lines");
  const Wrap r2 = board(4, 2);
  expect(step(r2, 2, 0, 0, 1, 1, 7, 8).col == 2 && step(r2, 2, 0, 0, 1, 1, 7, 8).row == 1, "down goes through a line's rows first");
  return finish();
}
