// K-544 (sweep batch 3 review, coordinator 12-17): a value field's bottom accent bar has no stub at zero.
#include "../Check.h"
#include "../../src/packs/synths/bar_span.h"

int main() {
  using gl::packs::synths::barSpan;
  float a = 0, b = 0;
  expect(!barSpan(50.0f, 50.0f, &a, &b), "a bipolar field at zero draws no bar (no stub under the value text)");
  expect(!barSpan(50.0f, 50.3f, &a, &b), "under half a pixel from zero draws no bar");
  expect(barSpan(50.0f, 60.0f, &a, &b) && a == 50.0f && b == 60.0f, "a positive value: the bar runs from zero to the value");
  expect(barSpan(50.0f, 40.0f, &a, &b) && a == 40.0f && b == 50.0f, "a negative value: the bar runs from the value to zero");
  expect(barSpan(0.0f, 0.6f, &a, &b) && b > a, "a value just past zero still shows a bar");
  return finish();
}
