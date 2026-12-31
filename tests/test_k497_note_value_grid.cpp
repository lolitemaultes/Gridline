// Gridline: a lane's grid from a note value (GitHub #94): 1/4, 1/8, 1/16 and 1/32 notes straight, as triplets
// and as quintuplets, in the steps a bar of the pattern holds (its own meter or the song's).
#include <string>
#include "Check.h"
#include "core/Lanes.h"
#include "core/Song.h"

using namespace gl;

namespace {

void grids(const Song& s, const Pattern& p, const char* meter, const int (&want)[3][4]) {
  const int divisions[4] = {4, 8, 16, 32};
  const int tuplets[3] = {1, 3, 5};
  const char* names[3] = {"straight", "triplets", "quintuplets"};
  for (int t = 0; t < 3; ++t)
    for (int d = 0; d < 4; ++d) {
      const int got = lanes::noteValueGrid(s, p, divisions[d], tuplets[t]);
      const std::string what = std::string(meter) + ": 1/" + std::to_string(divisions[d]) + " " + names[t] + " = " +
                               std::to_string(want[t][d]) + " steps a bar (got " + std::to_string(got) + ")";
      expect(got == want[t][d], what.c_str());
    }
}

}  // namespace

int main() {
  Song s = makeEmptySong();
  Pattern p;
  s.timeSigNum = 4, s.timeSigDen = 4;
  // 0: not a whole number of them in a bar, or more than 64 steps.
  grids(s, p, "4/4", {{4, 8, 16, 32}, {6, 12, 24, 48}, {5, 10, 20, 40}});
  s.timeSigNum = 3;
  grids(s, p, "3/4", {{3, 6, 12, 24}, {0, 9, 18, 36}, {0, 0, 15, 30}});
  s.timeSigNum = 7, s.timeSigDen = 8;
  grids(s, p, "7/8", {{0, 7, 14, 28}, {0, 0, 21, 42}, {0, 0, 0, 35}});
  s.timeSigNum = 4, s.timeSigDen = 4;
  p.meterNum = 6, p.meterDen = 8;  // the pattern's own meter counts, not the song's
  grids(s, p, "6/8 (the pattern's own)", {{3, 6, 12, 24}, {0, 9, 18, 36}, {0, 0, 15, 30}});
  p.meterNum = 0, p.meterDen = 0;
  expect(lanes::noteValueGrid(s, p, 64, 1) == 64, "4/4: 1/64 straight = 64 steps a bar (the most a lane has)");
  expect(lanes::noteValueGrid(s, p, 64, 3) == 0, "4/4: 1/64 triplets (96 a bar) are more than a lane has: none");
  expect(lanes::noteValueGrid(s, p, 0, 1) == 0 && lanes::noteValueGrid(s, p, 8, 2) == 0 && lanes::noteValueGrid(s, p, -4, 1) == 0,
         "no grid from a division of 0 or less, or a tuplet other than 1, 3 or 5");
  return finish();
}
