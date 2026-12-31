// Gridline - K-535 (Scribe follow-up): the channel rack's drop badge on a Scribe row split in two sides. The badge
// (a pill) sits inside its own side's outline box with room on both sides; when it is wider than its side, the lit
// box grows into the other side (which shrinks), box and pill together inside the row; short badges keep their place.
#include <string>
#include "Check.h"
#include "app/ScribeDropBadge.h"

using gl::scribedrop::sideBoxes;
using gl::scribedrop::SideBoxes;

int main() {
  const float inset = 8.0f;
  for (const float rowW : {300.f, 544.f}) {
    const float rowX = 100;
    for (const float pillW : {60.f, 140.f, 200.f, 260.f}) {
      for (const bool newSide : {false, true}) {
        const SideBoxes s = sideBoxes(rowX, rowW, pillW, newSide, 40, inset);
        const std::string tag = "row " + std::to_string(static_cast<int>(rowW)) + ", badge " + std::to_string(static_cast<int>(pillW)) +
                                (newSide ? ", new side" : ", replace side");
        const bool fits = pillW + 2 * inset <= rowW - 2;
        expect(s.lit0 >= rowX && s.lit1 <= rowX + rowW, ("the lit box is inside the row (" + tag + ")").c_str());
        if (fits) {
          expect(s.pillX >= s.lit0 + inset - 1e-3f && s.pillX + pillW <= s.lit1 - inset + 1e-3f,
                 ("the badge is inside its box with room on both sides (" + tag + ")").c_str());
        }
        const bool otherShown = s.other1 > s.other0;
        expect(!otherShown || (s.other0 >= rowX && s.other1 <= rowX + rowW), ("the other box is inside the row (" + tag + ")").c_str());
        expect(!otherShown || s.other1 <= s.lit0 || s.other0 >= s.lit1, ("the boxes do not overlap (" + tag + ")").c_str());
      }
    }
  }
  // Short badges keep their place: just right of the middle on the new side, at the pointer's column on the other;
  // each side's box is its half of the row.
  const SideBoxes n = sideBoxes(100, 300, 60, true, 40);
  expect(n.pillX == 100 + 149 + 10 && n.lit0 == 250 && n.lit1 == 399, "a short badge on the new side: its place and its half");
  const SideBoxes r = sideBoxes(100, 300, 60, false, 40);
  expect(r.pillX == 140 && r.lit0 == 101 && r.lit1 == 248, "a short badge on the replace side: the pointer's column, its half");
  return finish();
}
