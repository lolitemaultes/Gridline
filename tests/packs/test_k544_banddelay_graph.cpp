// K-544 (sweep batch 3 review, coordinator 12-17): Band Delay's graph: the "0 ms" axis label touched the first bar.
#include <string>
#include "../Check.h"
#include "../../src/packs/spacefx/banddelay_layout.h"

int main() {
  using namespace gl::packs::spacefx;
  for (float d : {1.0f, 2.0f}) {
    const float w0 = 12.0f * d, w1 = (780.0f - 12.0f) * d;  // the well: the canvas less its 12 px pads
    const BdGraphX g = bdGraphX(w0, w1, d);
    for (int n : {16, 32}) {
      const float firstBarLeft = g.g0 - bdBarHalf(g.g1 - g.g0, n, d);
      expect(firstBarLeft - g.labelRight >= 6.0f * d - 0.01f, std::string("the axis labels end 6 px before the first bar (" + std::to_string(n) + " bars)").c_str());
    }
    expect(g.labelRight - 40.0f * d >= w0 + 2.0f * d, "the widest axis label (\"2000 ms\", 40 px) fits inside the well");
  }
  return finish();
}
