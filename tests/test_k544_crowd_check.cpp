// Gridline - K-544 tests: the crowding / centre-line check (CrowdCheck.h). Separate boxes butted close together fail
// (gap above 0, under the 8 px group gap); joined segments (gap 0) and buttons a group gap apart pass; neighbours whose
// centre lines differ by more than 1 px fail; knobs, sliders, tall panels and far-apart items are left alone.
#include <string>
#include <vector>
#include "../src/app/CrowdCheck.h"
#include "Check.h"

using namespace gl;
using align::Box;

namespace {
align::Ctl btn(float x, float y, float w, float h = 22) { return align::Ctl{Box{x, y, x + w, y + h}, Box{}, align::kButton, "item"}; }
int count(const std::vector<crowd::Finding>& fs, const std::string& rule) {
  int n = 0;
  for (const auto& f : fs) n += rule == f.rule;
  return n;
}
}  // namespace

int main() {
  // Old choice row: Low | Mid | High as three boxes 4 px apart -> two crowd findings
  {
    std::vector<align::Ctl> c{btn(0, 0, 40), btn(44, 0, 40), btn(88, 0, 40)};
    const auto f = crowd::check(c);
    expect(count(f, "crowd") == 2, "three boxes 4 px apart: two crowd findings");
    expect(count(f, "centre") == 0, "same row: no centre finding");
  }
  // One segmented control: segments touch (gap 0)
  {
    std::vector<align::Ctl> c{btn(0, 0, 40), btn(40, 0, 40), btn(80, 0, 40)};
    expect(crowd::check(c).empty(), "joined segments pass");
  }
  // Unrelated switches a group gap apart
  {
    std::vector<align::Ctl> c{btn(0, 0, 40), btn(48, 0, 40), btn(100, 0, 40)};
    expect(crowd::check(c).empty(), "group gap (8 px) and more pass");
  }
  // 7.5 px is still crowded; 1.5 px is crowded; 1 px counts as touching (pixel-snapped halves of one pair)
  {
    expect(count(crowd::check({btn(0, 0, 40), btn(47.5f, 0, 40)}), "crowd") == 1, "7.5 px gap is crowded");
    expect(count(crowd::check({btn(0, 0, 40), btn(41.5f, 0, 40)}), "crowd") == 1, "1.5 px gap is crowded");
    expect(crowd::check({btn(0, 0, 40), btn(40.4f, 0, 40)}).empty(), "0.4 px gap counts as joined");
    expect(crowd::check({btn(0, 0, 30), btn(31, 0, 31)}).empty(), "1 px gap (a pair's snapped halves) counts as joined");
  }
  // Centre lines: 2 px off fails, 1 px passes, different heights on one centre pass
  {
    expect(count(crowd::check({btn(0, 0, 40), btn(50, 2, 40)}), "centre") == 1, "2 px off the centre line fails");
    expect(crowd::check({btn(0, 0, 40), btn(50, 1, 40)}).empty(), "1 px off passes");
    expect(crowd::check({btn(0, 0, 40, 22), btn(50, 3, 40, 16)}).empty(), "a 16 px item centred on a 22 px one passes");
    expect(crowd::check({btn(0, 0, 40), btn(80, 3, 40)}).empty(), "neighbours two group gaps apart: centre not compared");
  }
  // Not button-like: knobs, sliders, tall panels, tiny items
  {
    std::vector<align::Ctl> c{btn(0, 0, 40), btn(44, 0, 40)};
    c[1].kind = align::kKnob;
    expect(crowd::check(c).empty(), "a knob beside a button is not this check's");
    c[1].kind = align::kSlider;
    expect(crowd::check(c).empty(), "a slider beside a button is not this check's");
    expect(crowd::check({btn(0, 0, 40), btn(44, 0, 40, 120)}).empty(), "a tall panel item is not a button");
    expect(crowd::check({btn(0, 0, 40), btn(44, 0, 4)}).empty(), "a 4 px sliver is not a button");
  }
  // Different rows do not interact
  {
    expect(crowd::check({btn(0, 0, 40), btn(44, 30, 40)}).empty(), "a button on the next row is not a neighbour");
  }
  // Duplicates (helper + its ImGui item) and an item holding another
  {
    expect(crowd::check({btn(0, 0, 40), btn(0, 0, 40), btn(40, 0, 40)}).empty(), "a duplicate box is counted once");
    expect(count(crowd::check({btn(0, 0, 120, 30), btn(4, 4, 40, 22), btn(48, 4, 40, 22)}), "crowd") == 1,
           "a box holding two crowded buttons: the two are found, the holder is dropped");
  }
  // Cell grids: marked cells (steps, strip plates) are not compared; the same row unmarked is still flagged
  {
    std::vector<align::Ctl> steps{btn(0, 0, 22, 20), btn(24, 0, 22, 20), btn(48, 0, 22, 20), btn(72, 0, 22, 20)};
    std::vector<align::Box> cells;
    for (const auto& c : steps) cells.push_back(c.r);
    expect(crowd::check(steps, cells).empty(), "a registered step grid (cells 2 px apart) is skipped");
    expect(count(crowd::check(steps), "crowd") == 3, "the same geometry unregistered is still flagged (3 crowded)");
    std::vector<align::Box> some{steps[0].r, steps[1].r};
    expect(count(crowd::check(steps, some), "crowd") == 2, "only pairs of two marked cells are skipped");
  }
  // A name marked as part of its pair (audit::nextJoined) is not compared with the pair; unmarked it is
  {
    std::vector<align::Ctl> row{btn(0, 0, 128, 20), btn(132, 0, 30, 20), btn(163, 0, 31, 20)};
    expect(count(crowd::check(row), "crowd") == 1, "an unmarked name 4 px from its pair is flagged");
    expect(crowd::check(row, {}, {row[0].r}).empty(), "a name marked joined to its pair is not");
    std::vector<align::Ctl> two{btn(0, 0, 128, 20), btn(132, 0, 30, 20), btn(163, 0, 31, 20), btn(198, 0, 40, 20)};
    expect(count(crowd::check(two, {}, {two[0].r}), "crowd") == 1, "the pair's right neighbour 4 px away is still flagged");
  }
  // Fields (design owner 12-17): an even 4 px field grid passes; an uneven gap in a run is "grid"; a button beside a field
  // still needs the group gap
  {
    std::vector<align::Ctl> row{btn(0, 0, 76), btn(80, 0, 76), btn(160, 0, 76), btn(240, 0, 76)};
    std::vector<align::Box> f;
    for (const auto& c : row) f.push_back(c.r);
    expect(crowd::check(row, {}, {}, f).empty(), "four fields on an even 4 px grid pass");
    expect(count(crowd::check(row), "crowd") == 3, "the same row as buttons is crowded");
    std::vector<align::Ctl> odd{btn(0, 0, 76), btn(80, 0, 76), btn(162, 0, 74), btn(240, 0, 76)};
    std::vector<align::Box> f2;
    for (const auto& c : odd) f2.push_back(c.r);
    expect(count(crowd::check(odd, {}, {}, f2), "grid") == 1, "a run with one 6 px gap among 4 px ones: that gap is found");
    std::vector<align::Ctl> mix{btn(0, 0, 76), btn(80, 0, 76)};
    expect(count(crowd::check(mix, {}, {}, {mix[0].r}), "crowd") == 1, "a button 4 px from a field is crowded");
  }
  // A row tab over a two-line stack (design owner 12-17): its centre is the stack's; a 24 px switch on the box is still compared
  {
    expect(crowd::check({btn(0, 4, 24, 40), btn(32, 4, 96, 20)}).empty(), "a 40 px row tab spanning a 20 px box: centre not compared");
    expect(count(crowd::check({btn(0, 12, 24, 24), btn(32, 4, 96, 20)}), "centre") == 1, "a 24 px switch 10 px off the box's centre still fails");
    expect(count(crowd::check({btn(0, 4, 24, 40), btn(28, 4, 96, 20)}), "crowd") == 1, "a row tab 4 px from the box is still crowded");
    // the strict side (coordinator 12-17): only a tall control that spans its neighbour is skipped
    expect(count(crowd::check({btn(0, 10, 24, 40), btn(32, 4, 96, 20)}), "centre") == 1,
           "a 40 px tab that does not span the box (starts below its top) is still compared");
    expect(count(crowd::check({btn(0, 8, 24, 20), btn(32, 4, 96, 20)}), "centre") == 1, "a same-height control 4 px off centre still fails");
    expect(count(crowd::check({btn(0, 2, 24, 28), btn(32, 4, 96, 20)}), "centre") == 1,
           "a 28 px tab spanning a 20 px box (under 1.5x) is still compared");
  }
  // A mark (a status dot) and its name in each cell of a row are one group (coordinator 12-17, DCO effect tabs): the gap
  // from the mark to its name is the same in every cell; a dot pinned to the cell's left edge with the name centred
  // made it 32 px in one tab and 6 px in the next
  {
    auto txt = [](float x0, float w) {
      align::Text t;
      t.r = t.ink = Box{x0, 6, x0 + w, 16};
      t.str = "w";
      return t;
    };
    std::vector<align::Ctl> cells;
    std::vector<align::Box> marks;
    std::vector<align::Text> centred, grouped;
    const float ws[5] = {14, 38, 12, 24, 30};
    for (int i = 0; i < 5; ++i) {
      const float x = 55.0f * static_cast<float>(i);
      cells.push_back(btn(x, 0, 55));
      marks.push_back(Box{x + 4, 9, x + 9, 14});
      centred.push_back(txt(x + 7 + (48 - ws[i]) * 0.5f, ws[i]));  // centred in the cell after the dot
      grouped.push_back(txt(x + 13, ws[i]));                       // 4 px after the dot
    }
    const auto bad = crowd::groupGaps(cells, centred, marks);
    expect(count(bad, "centre") >= 2, "a dot at the cell's edge with its name centred: the dot-to-name gap varies");
    expect(crowd::groupGaps(cells, grouped, marks).empty(), "the dot and its name one group, a fixed gap: passes");
    expect(crowd::groupGaps({cells[0]}, {centred[0]}, {marks[0]}).empty(), "one cell alone has nothing to compare");
  }
  // Column edges (coordinator 12-17): controls stacked in one column share their left and their right edge; 1 to 4 px
  // off is an accident (Pitcher's Port 2 px past Harmony above it); a clearly different width is a choice
  {
    expect(count(crowd::edges({btn(176, 34, 74), btn(176, 60, 76)}), "edge") == 1, "a field 2 px past the button above it: right edge off");
    expect(count(crowd::edges({btn(178, 34, 74), btn(176, 60, 76)}), "edge") == 1, "left edges 2 px apart: one finding");
    expect(crowd::edges({btn(176, 34, 74), btn(176, 60, 74)}).empty(), "the same edges: passes");
    expect(crowd::edges({btn(176, 34, 74), btn(176, 60, 40)}).empty(), "a much narrower control below: a choice, not checked");
    expect(crowd::edges({btn(176, 34, 74), btn(176, 90, 76)}).empty(), "far apart vertically: not one column");
    expect(crowd::edges({btn(0, 0, 74), btn(80, 0, 76)}).empty(), "side by side: not a column");
    expect(crowd::edges({btn(123, 274, 50), btn(132, 302, 38)}).empty(), "a tab above a narrower field, right edges close by chance: not one column");
  }
  // Joined (design owner 12-18): items that touch pass as one control only when one painted track holds them both
  // (ui::face::track / a pack's segment track notes its box with audit::track). Plasma's old Poly | Mono | Legato row
  // was three raised boxes butted together with no track: it passed the crowd rule and must be a "joined" finding.
  {
    const std::vector<align::Ctl> row{btn(24, 400, 64, 24), btn(88, 400, 64, 24), btn(152, 400, 64, 24)};
    expect(count(crowd::joined(row, {}), "joined") == 2, "three touching boxes, no track: two joined findings");
    expect(crowd::joined(row, {Box{23, 399, 217, 425}}).empty(), "the same three in one track: one control, passes");
    expect(count(crowd::joined(row, {Box{23, 399, 153, 425}}), "joined") == 1, "a track holding only the first two: the third is a finding");
    expect(count(crowd::joined({btn(0, 0, 30), btn(31, 0, 31)}, {}), "joined") == 1, "1 px apart counts as touching");
    expect(crowd::joined({btn(0, 0, 30), btn(38, 0, 30)}, {}).empty(), "a group gap apart: not joined (the crowd rule's business)");
    expect(crowd::joined({btn(0, 0, 30), btn(30, 0, 30)}, {}, {Box{0, 0, 30, 22}, Box{30, 0, 60, 22}}).empty(), "grid cells: skipped");
    expect(crowd::joined({btn(0, 0, 30), btn(30, 0, 30)}, {}, {}, {Box{0, 0, 30, 22}}).empty(), "a name joined to its pair: skipped");
    expect(crowd::joined({btn(0, 0, 30), btn(30, 0, 30, 60)}, {}).empty(), "a 60 px tall panel is not button-like");
  }
  return finish();
}
