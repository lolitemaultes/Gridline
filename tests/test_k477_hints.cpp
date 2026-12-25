// Gridline — K-477 H6: suggestions for the next chord (writing, not playing): ops::suggestNextChords.
//  1. after C F G in C major: three suggestions at the end of the lane (bar 4, one bar long), "Back home" is C,
//     "Lifts toward the chorus" is a IV or V, "Darker turn" a minor or borrowed chord; three different chords;
//  2. the same lane gives the same suggestions (nothing random from run to run);
//  3. in A minor (key track) "Back home" is Am;
//  4. an empty lane: no suggestions.
#include <cstdio>
#include <set>
#include <string>
#include "Check.h"
#include "core/Document.h"
#include "core/Harmony.h"
#include "core/SongTools.h"

using namespace gl;

namespace {

Document song(const char* chords, int keyRoot, int keyScale) {
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  d.editHarmony("chords", [&](Harmony& h, Song& ids) {
    harmony::typeChords(h, ids, 0, bar, chords);
    if (keyRoot >= 0) harmony::setKey(h, ids, 0, keyRoot, keyScale);
  });
  return d;
}

void testMajor() {
  Document d = song("C F G", 0, 1);
  const Tick bar = d.song().barTicks();
  Tick at = -1, len = -1;
  const auto s = ops::suggestNextChords(d.song(), &at, &len);
  expect(s.size() == 3 && at == 3 * bar && len == bar, "1: three suggestions at the lane's end (bar 4), a bar long");
  if (s.size() != 3) return;
  std::set<std::string> lines, syms;
  for (const auto& x : s) {
    lines.insert(x.line);
    syms.insert(harmony::format(x.spell));
    std::printf("# %s: %s\n", harmony::format(x.spell).c_str(), x.line);
  }
  expect(std::string(s[0].line) == "Back home" && harmony::format(s[0].spell) == "C", "1: Back home is C");
  const int r1 = ((s[1].spell.root % 12) + 12) % 12;
  expect(std::string(s[1].line) == "Lifts toward the chorus" && (r1 == 5 || r1 == 7), "1: Lifts toward the chorus is a IV or V (F or G)");
  const bool minorOrBorrowed = s[2].spell.triad != harmony::Triad::Major || !((ops::keyMask(0, 1) >> (((s[2].spell.root % 12) + 12) % 12)) & 1u);
  expect(std::string(s[2].line) == "Darker turn" && minorOrBorrowed, "1: Darker turn is minor or borrowed");
  expect(lines.size() == 3 && syms.size() == 3, "1: three different chords, three different lines");
  const auto again = ops::suggestNextChords(d.song());
  bool same = again.size() == s.size();
  for (size_t i = 0; same && i < s.size(); ++i) same = harmony::format(again[i].spell) == harmony::format(s[i].spell);
  expect(same, "2: the same lane gives the same suggestions");
}

void testMinorAndEmpty() {
  Document d = song("Am Dm E", 9, 2);
  const auto s = ops::suggestNextChords(d.song());
  expect(!s.empty() && harmony::format(s[0].spell) == "Am", "3: in A minor, Back home is Am");
  Document e(makeEmptySong());
  expect(ops::suggestNextChords(e.song()).empty(), "4: an empty lane: no suggestions");
}

}  // namespace

int main() {
  testMajor();
  testMinorAndEmpty();
  return finish();
}
