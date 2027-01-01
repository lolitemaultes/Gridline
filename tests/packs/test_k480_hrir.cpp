// K-480 S3: the HRIR set format (engine/HrirSet.h, written by tools/hrir_pack.py), on made-up sets:
// a valid one reads back exactly; every malformed one is refused with a reason.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>
#include "../Check.h"
#include "engine/HrirSet.h"

using namespace gl;
using namespace gl::spatial;

namespace {

void put32(std::vector<uint8_t>& b, uint32_t v) {
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
void putF(std::vector<uint8_t>& b, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  put32(b, v);
}

// count directions of `taps`, tap value = d * 1000 + ear * 100 + i (scaled down).
std::vector<uint8_t> blob(uint32_t version, uint32_t rate, uint32_t taps, uint32_t count, float step) {
  std::vector<uint8_t> b = {'G', 'L', 'H', 'R', 'I', 'R', 0, 0};
  put32(b, version), put32(b, rate), put32(b, taps), put32(b, count), putF(b, step), put32(b, 0);
  for (uint32_t d = 0; d < count; ++d)
    for (uint32_t e = 0; e < 2; ++e)
      for (uint32_t i = 0; i < taps; ++i) putF(b, static_cast<float>(d * 1000 + e * 100 + i) * 1e-4f);
  return b;
}

void testValid() {
  const std::vector<uint8_t> b = blob(1, 48000, 32, 8, 45.0f);
  HrirSet s;
  std::string err;
  const bool ok = parseHrirSet(b.data(), b.size(), s, &err);
  expect(ok && s.rate == 48000 && s.taps == 32 && s.count == 8 && s.step == 45.0f, "a valid set: its header");
  expect(ok && s.ear(2, 1)[3] == static_cast<float>(2 * 1000 + 100 + 3) * 1e-4f && s.ear(7, 0)[31] == static_cast<float>(7031) * 1e-4f,
         "a valid set: each direction's ears in order");
  expect(ok && s.angle(0) == 0 && s.angle(2) == 90 && s.angle(4) == 180 && s.angle(5) == -135, "directions: clockwise from the front");
}

void testRefused() {
  auto refused = [](std::vector<uint8_t> b) {
    HrirSet s;
    std::string err;
    return !parseHrirSet(b.data(), b.size(), s, &err) && !err.empty() && s.empty();
  };
  std::vector<uint8_t> b = blob(1, 48000, 32, 8, 45.0f);
  b[0] = 'X';
  expect(refused(b), "refused: wrong magic");
  expect(refused(blob(2, 48000, 32, 8, 45.0f)), "refused: unknown version");
  expect(refused(blob(1, 1000, 32, 8, 45.0f)), "refused: sample rate out of range");
  expect(refused(blob(1, 48000, 8, 8, 45.0f)), "refused: too few taps");
  expect(refused(blob(1, 48000, 32, 8, 40.0f)), "refused: directions not covering the circle");
  b = blob(1, 48000, 32, 8, 45.0f);
  b.pop_back();
  expect(refused(b), "refused: one byte short");
  b = blob(1, 48000, 32, 8, 45.0f);
  b.push_back(0);
  expect(refused(b), "refused: one byte long");
  b = blob(1, 48000, 32, 8, 45.0f);
  const float nan = std::numeric_limits<float>::quiet_NaN();
  std::memcpy(b.data() + 32 + 4 * 40, &nan, 4);
  expect(refused(b), "refused: a tap that is not finite");
  expect(refused({}), "refused: empty");
  HrirSet s;
  expect(!loadHrirSet("no/such/dir/x.bin", s), "a missing file: not loaded");
}

}  // namespace

int main() {
  testValid();
  testRefused();
  return finish();
}
