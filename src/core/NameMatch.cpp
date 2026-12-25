// Gridline - K-645: finding things by name (see NameMatch.h).
#include "NameMatch.h"
#include <algorithm>
#include <cstdint>

namespace gl::namematch {

namespace {

// The plain letter of U+00C0..U+00FF and U+0100..U+017F ('.': the character stays as it is).
const char kLatin1[] =
    "aaaaaaaceeeeiiii"
    "dnooooo.ouuuuy.s"
    "aaaaaaaceeeeiiii"
    "dnooooo.ouuuuy.y";
const char kLatinA[] =
    "aaaaaaccccccccdd"
    "ddeeeeeeeeeegggg"
    "gggghhhhiiiiiiii"
    "iiiijjkkklllllll"
    "lllnnnnnnnnnoooo"
    "oooorrrrrrssssss"
    "ssttttttuuuuuuuu"
    "uuuuwwyyyzzzzzzs";
static_assert(sizeof kLatin1 == 65 && sizeof kLatinA == 129, "one letter for each character");

void put(std::string& out, uint32_t c) {
  if (c < 0x80) {
    out += static_cast<char>(c);
  } else if (c < 0x800) {
    out += static_cast<char>(0xC0 | (c >> 6));
    out += static_cast<char>(0x80 | (c & 0x3F));
  }
}

}  // namespace

std::string fold(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    const unsigned char b = static_cast<unsigned char>(s[i]);
    if (b < 0x80) {
      out += static_cast<char>(b >= 'A' && b <= 'Z' ? b + 32 : b);
      continue;
    }
    const bool two = (b & 0xE0) == 0xC0 && i + 1 < s.size() && (static_cast<unsigned char>(s[i + 1]) & 0xC0) == 0x80;
    if (!two) {  // longer characters (and bytes that are no UTF-8) stay as they are
      out += s[i];
      continue;
    }
    uint32_t c = (static_cast<uint32_t>(b & 0x1F) << 6) | (static_cast<unsigned char>(s[++i]) & 0x3Fu);
    if (c >= 0x300 && c <= 0x36F) continue;  // an accent written on its own
    if (c >= 0xC0 && c <= 0xFF && kLatin1[c - 0xC0] != '.') c = static_cast<unsigned char>(kLatin1[c - 0xC0]);
    else if (c >= 0x100 && c <= 0x17F) c = static_cast<unsigned char>(kLatinA[c - 0x100]);
    else if (c >= 0x391 && c <= 0x3A9) c += 0x20;
    else if (c >= 0x410 && c <= 0x42F) c += 0x20;
    else if (c >= 0x400 && c <= 0x40F) c += 0x50;
    put(out, c);
  }
  return out;
}

bool hasWords(const std::string& name, const std::string& query) {
  const std::string n = fold(name), q = fold(query);
  size_t at = 0;
  while ((at = q.find_first_not_of(" \t", at)) != std::string::npos) {
    const size_t end = std::min(q.find_first_of(" \t", at), q.size());
    if (n.find(q.data() + at, 0, end - at) == std::string::npos) return false;
    at = end;
  }
  return true;
}

}  // namespace gl::namematch
