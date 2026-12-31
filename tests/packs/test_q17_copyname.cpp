// Gridline - Q-17: Time Gate slot names are copied with tg::copyName (the sanitizer build warned on strncpy):
// a name shorter than the buffer is kept whole, one of exactly N - 1 bytes too, a longer one is cut at N - 1,
// the buffer is always terminated and the rest is zero, and a null name is empty.
#include <cstring>
#include <string>
#include "../Check.h"
#include "../../src/engine/TimeGateSlots.h"

using namespace gl;

int main() {
  char b[8];
  std::memset(b, 'x', sizeof b);
  tg::copyName(b, "abc");
  bool restZero = true;
  for (size_t i = 3; i < sizeof b; ++i) restZero = restZero && b[i] == 0;
  expect(std::string(b) == "abc" && restZero, "a short name is kept whole and the rest of the buffer is zero");
  tg::copyName(b, "1234567");
  expect(std::string(b) == "1234567" && b[7] == 0, "a name of exactly N - 1 bytes is kept whole");
  tg::copyName(b, "123456789");
  expect(std::string(b) == "1234567" && b[7] == 0, "a longer name is cut at N - 1 bytes, terminated");
  tg::copyName(b, nullptr);
  expect(b[0] == 0, "a null name is empty");
  tg::legacy::Slot ls;
  ls.setName("A name longer than twenty-three bytes");
  expect(std::strlen(ls.name) == sizeof ls.name - 1, "a 0.5-format slot's name is cut at its buffer");
  tg::Slot s;
  s.setName("Swing pump");
  expect(std::string(s.name) == "Swing pump", "a slot's name is kept");
  return finish();
}
