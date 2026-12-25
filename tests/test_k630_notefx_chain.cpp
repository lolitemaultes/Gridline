// Gridline - K-630: the note effect chain's arrangement, places and moves (core/NoteFxChain.h).
#include <vector>
#include "Check.h"
#include "core/NoteFxChain.h"

using namespace gl::nfchain;

int main() {
  constexpr float kWide = 170;
  const float need = rowMinW(kWide);
  expect(pick(need, kWide, Arrange::None, false) == Arrange::Row && pick(need - 1, kWide, Arrange::None, false) == Arrange::List, "first shown: a row where two blocks fit");
  expect(pick(need - 1, kWide, Arrange::Row, false) == Arrange::List, "a row that no longer fits becomes a list");
  expect(pick(need + kSpare - 1, kWide, Arrange::List, false) == Arrange::List && pick(need + kSpare, kWide, Arrange::List, false) == Arrange::Row, "back to a row 16 px later");
  expect(pick(need + 100, kWide, Arrange::List, true) == Arrange::List, "not while a block is dragged");
  {  // every width: inside, in order, nothing on top of another, one switch each way
    Arrange a = Arrange::None;
    int changes = 0;
    bool ok = true;
    for (int w = 180; w <= 1600; ++w) {
      const Arrange b = pick(static_cast<float>(w), kWide, a, false);
      changes += a != Arrange::None && a != b;
      a = b;
      const Parts p{{140, 170, 120, 165, 150, 130, 170, 110}, 60, 90, 120};
      const Layout L = layout(a, p, static_cast<float>(w));
      std::vector<Box> all = L.blocks;
      if (L.lead.w > 0) all.insert(all.begin(), L.lead);
      all.push_back(L.add);
      if (L.tail.w > 0) all.push_back(L.tail);
      for (size_t i = 0; i < all.size(); ++i) {
        ok = ok && all[i].x >= 0 && all[i].right() <= static_cast<float>(w) + 0.5f && all[i].y + all[i].h <= L.height + 0.5f;
        if (i > 0) {
          const Box &q = all[i - 1], &r = all[i];
          ok = ok && (r.y >= q.y + q.h + 4 - 0.5f || (r.y == q.y && r.x >= q.right() + kArrowW - 0.5f));
        }
      }
      for (const Box& r : L.arrows) ok = ok && r.right() <= static_cast<float>(w) + 0.5f;
      ok = ok && L.blocks.size() == 8 && L.line.size() == 8;
    }
    expect(ok, "180 to 1600 px: all inside, in order, none on another");
    expect(changes == 1, "one change of arrangement on the way");
  }
  {
    const Layout L = layout(Arrange::Row, {{100, 100, 100}, 60, 80, 100}, 460);  // lead, 3 blocks on the first line; + and the name on the next
    expect(L.lines == 2 && L.line[2] == 0 && L.add.y > 0, "the row goes on in a next line");
    expect(insertAt(L, 0, 10) == 0 && insertAt(L, L.blocks[0].cx() + 1, 10) == 1 && insertAt(L, L.blocks[2].cx() - 1, 10) == 2 && insertAt(L, 900, 10) == 3, "a drop goes in front of the block whose middle it has not passed");
    const Layout M = layout(Arrange::Row, {{100, 100, 100, 100}, 0, 80, 0}, 250);
    expect(M.line[1] == 0 && M.line[2] == 1, "two lines of two");
    expect(insertAt(M, 0, M.blocks[2].cy()) == 2 && insertAt(M, 240, M.blocks[0].cy()) == 2 && insertAt(M, 240, M.blocks[2].cy()) == 4, "the line under the pointer counts");
    expect(dropMark(M, 2).y == M.blocks[2].y && dropMark(M, 4).x > M.blocks[3].right() && dropMark(M, 0).x >= 0, "the mark stands at that place");
  }
  {
    const Layout L = layout(Arrange::List, {{100, 100}, 60, 80, 100}, 200);
    expect(L.blocks[0].w == 200 && L.blocks[1].y >= L.blocks[0].y + kBlockH && L.add.y > L.blocks[1].y && L.lead.w == 0 && L.tail.w == 0, "a list: whole lines, the add button under them");
    expect(insertAt(L, 5, 0) == 0 && insertAt(L, 5, L.blocks[0].cy() + 1) == 1 && insertAt(L, 5, 500) == 2, "a drop in a list");
    expect(dropMark(L, 1).h == 2 && dropMark(L, 1).w == 200, "a flat mark between two lines");
    const Layout R = layout(Arrange::List, {{100, 100}, 0, 0, 0}, 180);
    expect(R.height == 2 * kBlockH + 4 && R.lines == 2 && R.add.w == 0, "a list without its button ends at its last line");
    const Layout E = layout(Arrange::Row, {{}, 60, 80, 100}, 600);
    expect(insertAt(E, 300, 10) == 0 && E.lines == 1, "an empty chain: place 0");
  }
  {
    const Layout L = layout(Arrange::Row, {{100, 100, 100}, 60, 80, 26}, 900);
    int hidden = 0;
    for (const Box& b : L.arrows) hidden += covers(b, dropMark(L, 1));
    expect(hidden == 1 && covers(L.arrows[1], dropMark(L, 1)), "the drop's line takes the place of the one arrow it stands on");
  }
  expect(moveTo(1, 1) == 1 && moveTo(1, 2) == 1 && moveTo(1, 3) == 2 && moveTo(1, 0) == 0, "dropping beside itself moves nothing");
  expect(stepTo(0, -1, 3) == 0 && stepTo(0, 1, 3) == 1 && stepTo(2, 1, 3) == 2, "steps end at the ends");
  return finish();
}
