/* Gridline - K-535 A14: libjuice's SHA-256 (picohash, called through a function pointer of another type). A clang
   sanitizer build that checks function types (-fsanitize=function, part of undefined) stopped here in every
   collaboration run; the vendored library is built without that one check (CMakeLists.txt, gridline_juice). The digest
   is checked too, so this runs in every build. */
#include <stdio.h>
#include <string.h>
#include "hash.h"

int main(void) {
  static const unsigned char want[32] = {0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
                                         0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad};
  unsigned char got[32];
  juice_hash_sha256("abc", 3, got);
  const int ok = memcmp(got, want, sizeof want) == 0;
  printf("%s 1 - SHA-256 of \"abc\" through libjuice\n1..1\n", ok ? "ok" : "not ok");
  return ok ? 0 : 1;
}
