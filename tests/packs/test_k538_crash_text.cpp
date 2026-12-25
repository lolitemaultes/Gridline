// Gridline - K-538: the crash pop-up's text. (1) The code box: every line of a crash code laid out for a box of N
// columns fits in it (long lines wrapped, continuations indented), nothing is lost, and short lines stay as they
// are. (2) "from N seconds / minutes before": singular and plural forms.
#include <string>
#include "../Check.h"
#include "core/AgeText.h"
#include "core/TextWrap.h"

using namespace gl;

int main() {
  const std::string code =
      "GRIDLINE CRASH CODE 1\nid: GL-B380F90F\nkind: crash\n"
      "gpu: llvmpipe (LLVM 20.1.2, 256 bits) / Mesa / 4.5 (Compatibility Profile) Mesa 25.2.8-0ubuntu0.24.04.1\n"
      "stack: 0x00000000004a5b6c0x00000000004a5b6c0x00000000004a5b6c0x00000000004a5b6c0x00000000004a5b6c\n"
      "unsaved work: yes";
  for (size_t cols : {40, 60, 80, 120}) {
    const std::string w = textwrap::wrapMono(code, cols);
    size_t widest = 0, start = 0;
    while (start <= w.size()) {
      size_t end = w.find('\n', start);
      if (end == std::string::npos) end = w.size();
      widest = std::max(widest, textwrap::columns(w.substr(start, end - start)));
      if (end >= w.size()) break;
      start = end + 1;
    }
    expect(widest <= cols, ("no line wider than a box of " + std::to_string(cols) + " columns (widest " + std::to_string(widest) + ")").c_str());
    std::string a, b;  // nothing lost: the same characters, spaces aside
    for (char c : code)
      if (c != ' ' && c != '\n') a += c;
    for (char c : w)
      if (c != ' ' && c != '\n') b += c;
    expect(a == b, ("every character kept at " + std::to_string(cols) + " columns").c_str());
  }
  const std::string w = textwrap::wrapMono(code, 60);
  expect(w.find("GRIDLINE CRASH CODE 1\nid: GL-B380F90F\nkind: crash\n") == 0, "short lines stay as they are");
  expect(w.find("\n  ") != std::string::npos, "continuation lines are indented");
  expect(textwrap::wrapMono("a\n\nb", 40) == "a\n\nb", "empty lines kept");

  expect(ageText(1) == "1 second", "1 second");
  expect(ageText(0) == "1 second", "0 reads as 1 second");
  expect(ageText(45) == "45 seconds", "45 seconds");
  expect(ageText(95) == "1 minute", "95 s: 1 minute (not '1 minutes')");
  expect(ageText(600) == "10 minutes", "10 minutes");
  return finish();
}
